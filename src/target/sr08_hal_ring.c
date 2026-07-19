// sr08_hal_ring.c -- the HAL contract (sr08_hal.h) on the DA14585.
// The fourth backend. The display engine is ATC's proven code (scan tables
// and timer0 ISR from pre-3b user_proxr.c, moved verbatim); state now comes
// from the contract's staged buffer instead of refreshMenu().
//
// SDK facts pinned 2026-07-16 (the provenance rule):
//   __SECTION            compiler.h:79 (GCC: plain section attribute)
//   uninit section name  ldscript_DA14585_586.lds.S:243-248 ("retention_mem_area_uninit")
//   GLOBAL_INT_*         ll.h
//   slot clock           lld_evt_time_get(), 625 us BLE slots (ATC used it too);
//                        BASETIMECNT is 27 BITS (da14585_586.h BLE_BASETIMECNT_REG,
//                        mask 0x7FFFFFF) and is only readable while the BLE core
//                        is powered: arch_main.c:459 ble_is_powered() is the SDK's
//                        own gate for touching it (CLK_RADIO_REG.BLE_ENABLE,
//                        !DEEP_SLEEP_STAT, !RW_WAKE_UP_ONGOING) -- mirrored below
//   battery              battery_get_voltage is DA14531-ONLY (battery.h:97);
//                        the 585 path is adc_get_vbat_sample(false) -- the sum
//                        of two 10-bit VBAT3V samples, attenuated, full scale
//                        3.6 V (adc_58x.c:154-188) -> mV = sample*3600/2048
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "adc.h"
#include "arch.h"
#include "arch_api.h"
#include "compiler.h"
#include "gpio.h"
#include "i2c.h"
#include "ll.h"
#include "lld_evt.h"
#include "rwip.h"
#include "timer0.h"
#include "timer0_2.h"
#include "user_periph_setup.h"
#include "wkupct_quadec.h"

#include "hal/sr08_hal.h"
#include "sr08_hal_ring.h"

// ---------------------------------------------------------------- display --

typedef struct { GPIO_PORT port; GPIO_PIN pin; } led_gpios;

// ATC's scan tables, verbatim. Low = the 7 segment lines (bit order matches
// hardware-reference section 3.1: bit0=A,1=F,2=B,3=G,4=E,5=C,6=D). High = the
// 6 digit/icon commons (index 5 = the icon row).
static const led_gpios theLedGpiosLow[7] = {
    {GPIO_PORT_2, GPIO_PIN_1},
    {GPIO_PORT_1, GPIO_PIN_3},
    {GPIO_PORT_2, GPIO_PIN_0},
    {GPIO_PORT_1, GPIO_PIN_2},
    {GPIO_PORT_1, GPIO_PIN_0},
    {GPIO_PORT_1, GPIO_PIN_1},
    {GPIO_PORT_0, GPIO_PIN_2},
};

static const led_gpios theLedGpiosHigh[6] = {
    {GPIO_PORT_2, GPIO_PIN_8},
    {GPIO_PORT_2, GPIO_PIN_7},
    {GPIO_PORT_2, GPIO_PIN_6},
    {GPIO_PORT_2, GPIO_PIN_5},
    {GPIO_PORT_2, GPIO_PIN_2},
    {GPIO_PORT_2, GPIO_PIN_9},
};

static volatile uint8_t led_buffer[6];   // what the ISR scans out
static uint8_t          staged[6];       // written by the contract, latched per sweep
static volatile bool    stage_dirty;
static uint8_t          shadow_seg[5];   // contract read-back: truth as last written
static bool             shadow_fault, shadow_done;
static volatile uint8_t current_line;
static volatile bool    display_on;      // the panel is scanning right now
static bool             want_on;         // the script's/supervisor's intent
static bool             ota_locked;      // docket #8 latch

// ATC's timer0 ISR, verbatim except: refreshMenu()/counters replaced by the
// staged-buffer latch. Runs only while display_on (timer0 stopped otherwise).
static void scan_isr(void)
{
    if (!display_on) return;
    GPIO_SetActive(theLedGpiosHigh[current_line].port, theLedGpiosHigh[current_line].pin);
    current_line = (uint8_t)((current_line + 1u) % 6u);
    if (current_line == 0u && stage_dirty) {
        for (int i = 0; i < 6; i++) led_buffer[i] = staged[i];
        stage_dirty = false;
    }
    for (int i = 0; i < 7; i++) {
        if ((led_buffer[current_line] >> i) & 1u)
            GPIO_SetActive(theLedGpiosLow[i].port, theLedGpiosLow[i].pin);
        else
            GPIO_SetInactive(theLedGpiosLow[i].port, theLedGpiosLow[i].pin);
    }
    GPIO_SetInactive(theLedGpiosHigh[current_line].port, theLedGpiosHigh[current_line].pin);
}

// ATC's LED_GPIO_mode(1)/(0) bodies, minus printf/menu state.
static void panel_on(void)
{
    if (display_on) return;
    for (unsigned i = 0; i < 7u; i++)
        GPIO_ConfigurePin(theLedGpiosLow[i].port, theLedGpiosLow[i].pin, OUTPUT, PID_GPIO, 0);
    for (unsigned i = 0; i < 6u; i++)
        GPIO_ConfigurePin(theLedGpiosHigh[i].port, theLedGpiosHigh[i].pin, OUTPUT, PID_GPIO, 1);
    display_on = true;
    arch_force_active_mode();
    timer0_enable_irq();
    timer0_start();
}

static void panel_off(void)
{
    if (!display_on) return;
    display_on = false;
    for (unsigned i = 0; i < 7u; i++)
        GPIO_ConfigurePin(theLedGpiosLow[i].port, theLedGpiosLow[i].pin, INPUT_PULLDOWN, PID_GPIO, 0);
    for (unsigned i = 0; i < 6u; i++)
        GPIO_ConfigurePin(theLedGpiosHigh[i].port, theLedGpiosHigh[i].pin, INPUT_PULLDOWN, PID_GPIO, 1);
    timer0_disable_irq();
    timer0_stop();
    arch_restore_sleep_mode();
}

static void panel_apply(void)
{
    if (want_on && !ota_locked) panel_on();
    else                        panel_off();
}

void sr08_display_write(const uint8_t seg[5])
{
    memcpy(shadow_seg, seg, 5);
    for (int i = 0; i < 5; i++) staged[i] = seg[i];
    stage_dirty = true;
}

void sr08_icons_write(bool fault, bool done)
{
    shadow_fault = fault;
    shadow_done = done;
    staged[5] = (uint8_t)((fault ? 0x10u : 0u) | (done ? 0x40u : 0u));  // Phase 0 bit-walk
    stage_dirty = true;
}

void sr08_display_power(bool on)
{
    want_on = on;
    panel_apply();
}

void sr08_display_read(uint8_t out_seg[5]) { memcpy(out_seg, shadow_seg, 5); }

void sr08_icons_read(bool *out_fault, bool *out_done)
{
    *out_fault = shadow_fault;
    *out_done = shadow_done;
}

bool sr08_power_read(void) { return display_on; }   // actual, not intent (OTA lock)

void sr08_ring_ota_lock(bool locked)
{
    ota_locked = locked;
    panel_apply();
}

// ATC's timer0 setup, verbatim (2 MHz /10 = 200 kHz; reload 300 = 1.5 ms/line;
// full sweep 9 ms). periph_init re-runs this after every peripheral power-up.
void start_refresh_timer(void)
{
    static tim0_2_clk_div_config_t clk_div_config = { .clk_div = TIM0_2_CLK_DIV_8 };
    timer0_2_clk_enable();
    timer0_2_clk_div_set(&clk_div_config);
    timer0_set_pwm_high_counter(0);
    timer0_set_pwm_low_counter(0);
    timer0_init(TIM0_CLK_FAST, PWM_MODE_ONE, TIM0_CLK_DIV_BY_10);
    timer0_set_pwm_on_counter(300);
    timer0_register_callback(scan_isr);
}

// ------------------------------------------------------------------ time --

// BLE slot clock -> monotonic ms. 8 slots = 5 ms exactly; the remainder
// carry keeps long-run accuracy. BASETIMECNT is 27-bit, so deltas are taken
// mod 2^27 -- the 23.3 h natural wrap then costs nothing. The clock is
// frozen while the BLE core can't be read and catches up (via the SDK's
// hardware sleep correction) on the first read after it wakes.
static uint32_t last_slots, ms_acc, slot_rem;

#define SLOT_MASK 0x07FFFFFFu   // BASETIMECNT width (da14585_586.h)

// arch_main.c:459 ble_is_powered(), mirrored (it is file-static there).
// Reading BASETIMECNT outside this window returns garbage: one such read
// costs the accumulator exactly 2^32/8 ms = 6 d 5:07:51 -- the bench's
// +5:08 clock jump (2026-07-16, twice diagnosed, this is the real fix).
static bool slot_clock_valid(void)
{
    return (GetBits16(CLK_RADIO_REG, BLE_ENABLE) == 1) &&
           (GetBits32(BLE_DEEPSLCNTL_REG, DEEP_SLEEP_STAT) == 0) &&
           !(rwip_prevent_sleep_get() & RW_WAKE_UP_ONGOING);
}

uint32_t sr08_now_ms(void)
{
    uint32_t ms;
    GLOBAL_INT_DISABLE();
    if (slot_clock_valid()) {
        uint32_t s = lld_evt_time_get();
        uint32_t d = (s - last_slots) & SLOT_MASK;   // 27-bit wrap-safe
        // The BLE core wakes for every advertising/connection event, so a
        // real gap is seconds; half the counter range (~11.6 h) can only be
        // a glitch or backwards step. Swallow it instead of leaping.
        if (d > (SLOT_MASK >> 1)) d = 0;
        last_slots = s;
        uint32_t t = d * 5u + slot_rem;
        ms_acc  += t / 8u;
        slot_rem = t % 8u;
    }
    ms = ms_acc;
    GLOBAL_INT_RESTORE();
    return ms;
}

// ----------------------------------------------------------------- touch --

#define TOUCH_QUEUE_CAP 8u
static bool               tq_down[TOUCH_QUEUE_CAP];   // direction only in the ISR --
static volatile unsigned  tq_head, tq_len;            // NO clock reads at wake time:
                                                      // lld reads from the wkupct ISR
                                                      // mid-wake poison the accumulator
                                                      // (bench 2026-07-16, the +5:08 bug)

// The wkupct is hard one-shot (WKUP_QUADEC_Handler clears WKUP_ENABLE_IRQ
// before our callback runs) and can only watch one polarity, so edges CAN
// be lost: anything that fires between the callback's level read and its
// re-arm leaves the armed polarity pointing the wrong way. ATC never
// noticed -- his callback ignored releases -- but the gesture recognizer
// depends on paired edges: one lost release = a phantom 600 ms long-tap
// and a phantom 5 s abort (bench 2026-07-16). Three defenses:
//   1. direction comes from the polarity we ARMED, never a level read
//      in the ISR (the event that fired is the event we armed for);
//   2. 10 ms hardware debounce (units: ms, max 63 -- wkupct_quadec.h:359);
//   3. the poll path below reconciles the pin level against the last
//      physical edge and synthesizes whatever the wkupct dropped.
static volatile bool armed_release;   // what bootstrap armed for
static volatile bool phys_down;       // last PHYSICAL edge (ISR/reconcile;
                                      // injected events deliberately excluded
                                      // so console touch sim isn't "corrected")
static uint8_t       mismatch_polls;  // pump-side, main context only

static void touch_enqueue(bool down)
{
    if (tq_len == TOUCH_QUEUE_CAP) return;   // full: drop (human-rate input)
    tq_down[(tq_head + tq_len) % TOUCH_QUEUE_CAP] = down;
    tq_len++;
}

bool sr08_poll_touch_event(sr08_touch_event_t *out)
{
    // No dequeue while the clock is frozen (mid-wake): a stamp taken now
    // would be pre-sleep time, and the catch-up leap on the next valid read
    // would turn it into a phantom 600 ms/5 s hold. Edges wait in the queue
    // for the few ms the BLE core needs; they are stamped on the first
    // pump pass after it is up.
    if (!slot_clock_valid()) return false;

    bool got = false;
    GLOBAL_INT_DISABLE();
    if (tq_len != 0) {
        out->down = tq_down[tq_head];
        tq_head = (tq_head + 1u) % TOUCH_QUEUE_CAP;
        tq_len--;
        got = true;
    }
    GLOBAL_INT_RESTORE();
    if (got) {
        out->at_ms = sr08_now_ms();   // stamped at dequeue, in pump context, chip
                                      // fully awake; ~10ms accuracy is plenty for
                                      // the 600/5000ms gesture thresholds
        mismatch_polls = 0;
        return true;
    }

    // Queue empty: reconcile. If the pin level disagrees with the last
    // physical edge for two consecutive polls (~20 ms at pump cadence --
    // a software debounce on top of the hardware one), the wkupct dropped
    // an edge; synthesize it and re-arm from the true level. Bounded: one
    // GPIO read per poll, one synthetic event per settled disagreement.
    // HIGH = touched. Bench-verified 2026-07-16 (icon diagnostic: the line
    // idles LOW on its pulldown and is driven HIGH under a finger). The old
    // "LOW = touched" note was an erratum inferred from ATC's code -- his
    // callback ignores HIGH and acts on LOW, i.e. it acts on RELEASE, which
    // is indistinguishable from acting on press at human speed.
    bool pin_down = GPIO_GetPinStatus(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN);
    if (pin_down == phys_down) {
        mismatch_polls = 0;
        return false;
    }
    if (++mismatch_polls < 2u) return false;
    mismatch_polls = 0;
    GLOBAL_INT_DISABLE();
    phys_down = pin_down;
    sr08_ring_touch_bootstrap();      // heal the armed polarity too
    GLOBAL_INT_RESTORE();
    out->down  = pin_down;
    out->at_ms = sr08_now_ms();
    return true;
}

void sr08_touch_inject(bool down)
{
    GLOBAL_INT_DISABLE();
    touch_enqueue(down);
    GLOBAL_INT_RESTORE();
}

// Ring-only diagnostics for the clk verb (temporary, 3b bench).
// 0xFFFFFFFF = "core asleep, not readable" (raw slots are 27-bit, so the
// sentinel is unambiguous).
uint32_t sr08_ring_raw_slots(void)
{
    return slot_clock_valid() ? lld_evt_time_get() : 0xFFFFFFFFu;
}

// ATC's sleep-resume helper, verbatim (pre-3b user_proxr.c).
static void resume_from_sleep(void)
{
    if (GetBits16(SYS_STAT_REG, PER_IS_DOWN))
    {
        periph_init();
    }

    if (arch_ble_ext_wakeup_get())
    {
        arch_set_sleep_mode(app_default_sleep_mode);
        arch_ble_force_wakeup();
        arch_ble_ext_wakeup_off();
        app_easy_wakeup();
    }
}

// Both-edge capture from a single-edge controller (ATC's pattern, hardened).
// The fired event is the event we armed for -- deriving direction from a
// level read here is what desynced the bench (the level can bounce between
// the hardware edge and this callback).
static void touch_edge_cb(void)
{
    // Direction FIRST: resume_from_sleep() runs periph_init when the chip
    // slept, and periph_init -> app_button_enable -> bootstrap REWRITES
    // armed_release from the pin level -- reading it afterwards inverted
    // the first edge of every wake touch.
    bool down = !armed_release;   // armed for release -> this IS the release
    resume_from_sleep();
    phys_down = down;
    touch_enqueue(down);
    sr08_ring_touch_bootstrap();
}

#define TOUCH_DEBOUNCE_MS 10u   // hw units are ms, max 63 (wkupct_quadec.h:359)

void sr08_ring_touch_bootstrap(void)
{
    wkupct_register_callback(touch_edge_cb);
    if (GPIO_GetPinStatus(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN))
    {
        // touched now (HIGH) -> wake me on release (falling)
        armed_release = true;
        wkupct_enable_irq(WKUPCT_PIN_SELECT(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN),
                          WKUPCT_PIN_POLARITY(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN, WKUPCT_PIN_POLARITY_LOW),
                          1, TOUCH_DEBOUNCE_MS);
    } else {
        // idle now (LOW, pulled down) -> wake me on touch (rising)
        armed_release = false;
        wkupct_enable_irq(WKUPCT_PIN_SELECT(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN),
                          WKUPCT_PIN_POLARITY(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN, WKUPCT_PIN_POLARITY_HIGH),
                          1, TOUCH_DEBOUNCE_MS);
    }
}

// ------------------------------------------------------------------- i2c --
// The bus: SCL P2_3, SDA P2_4, 100 kHz, internal pull-ups (Phase 0a
// proved they suffice). Every transaction is self-contained — pins and
// controller configured on entry, controller disabled on exit — so
// there is no i2c state to lose across sleep. Code lineage: the Phase-0a
// scout (git ba4d613^), byte-proven against both devices on this bus.

static const i2c_cfg_t ring_i2c_cfg = {
    /* Standard mode (100 kHz): 16 MHz APB, DW offsets -8/-1 on a 5 us
       half-period — the scout's proven counts. */
    .clock_cfg = { .ss_hcnt = 0x48, .ss_lcnt = 0x4F,
                   .fs_hcnt = 0x08, .fs_lcnt = 0x17 },
    .restart_en = I2C_RESTART_ENABLE,
    .speed = I2C_SPEED_STANDARD,
    .mode = I2C_MODE_MASTER,
    .addr_mode = I2C_ADDRESSING_7B,
    .address = 0x18,               /* placeholder; TAR is set per transaction */
    .tx_fifo_level = 1,
    .rx_fifo_level = 1,
};

static bool i2c_lines_idle(void)
{
    /* An unpowered or wedged slave clamps a line low; the sync driver
       would spin on it (clock stretching is the one failure the
       controller cannot bound). Sample before every transaction. */
    GPIO_ConfigurePin(I2C_SCL_PORT, I2C_SCL_PIN, INPUT_PULLUP, PID_GPIO, false);
    GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, INPUT_PULLUP, PID_GPIO, false);
    arch_asm_delay_us(50);
    return GPIO_GetPinStatus(I2C_SCL_PORT, I2C_SCL_PIN)
        && GPIO_GetPinStatus(I2C_SDA_PORT, I2C_SDA_PIN);
}

static sr08_i2c_status_t abort_to_status(i2c_abort_t abrt)
{
    if (abrt == I2C_ABORT_NONE) return SR08_I2C_OK;
    if (abrt == I2C_ABORT_7B_ADDR_NO_ACK || abrt == I2C_ABORT_TX_DATA_NO_ACK)
        return SR08_I2C_NACK;
    return SR08_I2C_ERR;
}

sr08_i2c_status_t sr08_i2c_xfer(uint8_t addr, const uint8_t *w, uint8_t wlen,
                                uint8_t *r, uint8_t rlen)
{
    if (wlen > 32 || rlen > 32 || addr > 127) return SR08_I2C_ERR;
    if (!i2c_lines_idle()) return SR08_I2C_ERR;   /* caller runs recover */

    GPIO_ConfigurePin(I2C_SCL_PORT, I2C_SCL_PIN, INPUT_PULLUP, PID_I2C_SCL, false);
    GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, INPUT_PULLUP, PID_I2C_SDA, false);
    i2c_init(&ring_i2c_cfg);

    /* TAR may only change while the controller is disabled (i2c.h) */
    i2c_set_controller_status(I2C_CONTROLLER_DISABLE);
    while (i2c_get_controller_status() != I2C_CONTROLLER_DISABLE);
    i2c_set_target_address(addr);
    i2c_set_controller_status(I2C_CONTROLLER_ENABLE);

    sr08_i2c_status_t st = SR08_I2C_OK;
    i2c_abort_t abrt = I2C_ABORT_NONE;
    if (wlen) {
        /* A pure write must ride the wire out before the disable below:
           the SDK sync call returns on FIFO enqueue, not completion, and
           disabling mid-transfer flushes the FIFO — every write becomes
           an ACKed no-op (bench 2026-07-18). Write+read legs are already
           serialized by the receive poll. A data NACK can latch after
           the SDK's per-byte sampling window: re-sample once idle. */
        i2c_master_transmit_buffer_sync(w, wlen, &abrt,
                                        rlen ? I2C_F_NONE : I2C_F_WAIT_FOR_STOP);
        if (!rlen && abrt == I2C_ABORT_NONE) {
            abrt = i2c_get_abort_source();
            if (abrt != I2C_ABORT_NONE) i2c_reset_int_tx_abort();
        }
        st = abort_to_status(abrt);
    }
    if (st == SR08_I2C_OK && rlen) {
        abrt = I2C_ABORT_NONE;
        i2c_master_receive_buffer_sync(r, rlen, &abrt, I2C_F_NONE);
        st = abort_to_status(abrt);
    }
    i2c_set_controller_status(I2C_CONTROLLER_DISABLE);
    return st;
}

bool sr08_i2c_recover(void)
{
    /* Nine SCL clocks with SDA released, then a STOP: frees a slave
       wedged mid-transaction (I2C spec 3.1.16; the scout's template). */
    GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, INPUT_PULLUP, PID_GPIO, true);
    GPIO_ConfigurePin(I2C_SCL_PORT, I2C_SCL_PIN, OUTPUT, PID_GPIO, true);
    for (int i = 0; i < 9; i++) {
        GPIO_SetInactive(I2C_SCL_PORT, I2C_SCL_PIN);
        arch_asm_delay_us(10);
        GPIO_SetActive(I2C_SCL_PORT, I2C_SCL_PIN);
        arch_asm_delay_us(10);
    }
    GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, OUTPUT, PID_GPIO, false);
    arch_asm_delay_us(10);
    GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, OUTPUT, PID_GPIO, true);
    arch_asm_delay_us(10);
    return i2c_lines_idle();
}

bool sr08_p30_read(void)
{
    /* The one unlabeled wire (hardware-reference §8): observed, never
       driven. Idle-low; interrupt line is the lead hypothesis. */
    GPIO_ConfigurePin(GPIO_PORT_3, GPIO_PIN_0, INPUT, PID_GPIO, false);
    return GPIO_GetPinStatus(GPIO_PORT_3, GPIO_PIN_0);
}

// --------------------------------------------------------------- pairing --
// B7 window gate: Task 9 just latches the flag; Task 10's security
// callbacks read it to accept a pairing request only while it is open.
static bool ring_pair_window;
void sr08_pair_window_set(bool open) { ring_pair_window = open; }
bool sr08_ring_pair_window(void)     { return ring_pair_window; }

// ---------------------------------------------------------------- reboot --
// The carousel's boot? escape. A full reset re-zeroes retention (so the RAM
// bond is cleared) and drops every link -> a clean advertising console.
// boot? is a DELIBERATE reboot and is only reachable once the shell is
// running (a healthy boot), so clear the breaker first -- otherwise
// spamming boot? during testing trips the anti-crash breaker (bench
// 2026-07-18). Crash loops and SUOTA reboots don't come through here, so
// they still strike normally.
void sr08_reboot(void)
{
    sr08_ring_breaker_healthy();   // a hand-driven reboot is not a crash strike
    platform_reset(RESET_NO_ERROR);
}

// --------------------------------------------------------------- battery --

static uint16_t batt_mv;
static bool     batt_pending;

void sr08_request_battery_read(void)
{
    // Synchronous VBAT sample (microseconds, bounded); latched for the
    // request/complete contract. Dissolves docket #1: the force-loop's
    // first poll always completes. Absolute accuracy is a bench question --
    // this feeds a display, not a gauge (calibration like battery_get_lvl's).
    adc_offset_calibrate(ADC_INPUT_MODE_SINGLE_ENDED);
    uint32_t sample = adc_get_vbat_sample(false);
    batt_mv = (uint16_t)((sample * 3600u) / 2048u);
    batt_pending = true;
}

bool sr08_battery_read_complete(uint16_t *out_mv)
{
    if (!batt_pending) return false;
    batt_pending = false;
    *out_mv = batt_mv;
    return true;
}

// --------------------------------------------------------------- breaker --

// The persist marks (breaker + safeboot) live in the empirically-proven
// no-man's-land between __HeapLimit and __StackLimit that no linker section
// claims -- retained across WDG and SW resets, clobbered only by power loss.
// Boot-ROM workspace clobbers the RAM TOP (retention_mem_area_uninit at
// __StackTop and above -- proven 2026-07-17: a count there reverted across
// every WDG cycle), so we anchor to the BOTTOM of the stack, just below
// __StackLimit.
//
// CRITICAL (bench 2026-07-19): these were hardcoded at 0x07FD0090
// (STATUS_BASE+0x40), correct when the image was 55.5 KB -- but the image
// COPIED INTO RAM grows upward from 0x07FC0510, and at 64.9 KB (the
// encrypt-everything build) .data/.bss reached __bss_end__ = 0x07FD16A8,
// engulfing 0x07FD0090. The boot ROM then overwrote both marks with image
// bytes EVERY BOOT: the safeboot mark never survived (SAFE booted to READY)
// and -- silently -- the breaker self-healed to count=1 every boot, DEAD as
// an anti-brick failsafe. The size gate can't catch this (it checks total
// bytes, not that a fixed address stays above the image). Fix: anchor to the
// linker's __StackLimit so image growth can never reach the marks; they now
// ride the top of the no-man's-land, and the only thing that reaches them is
// a stack overflow (a crash we can't survive anyway) or budget exhaustion
// (which the size gate DOES catch).
extern uint32_t __StackLimit;   // linker symbol: bottom of the stack region

#define BREAKER_MAGIC 0x53523038u   // "SR08"  (kept above for context)

static struct sr08_breaker {
    uint32_t magic;
    uint32_t count;
} * const breaker = (struct sr08_breaker *)((uint8_t *)&__StackLimit - 0x20);

// Struck FIRST THING every boot (user_app_on_init), BEFORE the GATT database
// is built -- so a crash loop anywhere in boot (a bad custs1 att_db included)
// counts, not just supervisor wedges. Consumers: the console profile add and
// the supervisor arm both check sr08_ring_breaker_tripped(). Cleared by 60 s
// of clean uptime (healthy timer) or the breaker_clear verb.
void sr08_ring_breaker_boot_strike(void)
{
    if (breaker->magic != BREAKER_MAGIC) {
        breaker->magic = BREAKER_MAGIC;
        breaker->count = 0;
    }
    breaker->count++;
}

bool sr08_ring_breaker_tripped(void)
{
    return breaker->count > 3u;   // 3 strikes -> stable, connectable, SUOTA-able ring
}

void sr08_ring_breaker_healthy(void) { breaker->count = 0; }
bool sr08_ring_breaker_clear(void)   { breaker->count = 0; return true; }

// ------------------------------------------------------- safeboot mark --
// A5: one retained word just above the breaker in the same anchored no-
// man's-land (see the breaker note re: the 2026-07-19 image-growth clobber).
// Survives WDG and SW resets, dies with power -- exactly the contract:
// power loss always exits SAFE. ARM writes the magic; the NEXT boot consumes
// and clears it in sr08_ring_safeboot_latch, so SAFE never survives a
// reboot. Magic deliberately differs from BREAKER_MAGIC.
#define SAFEBOOT_MAGIC     0x53414645u   // "SAFE"
static uint32_t * const safeboot_mark = (uint32_t *)((uint8_t *)&__StackLimit - 0x10);
static bool s_safeboot;                  // latched for this boot

void sr08_safeboot_arm(void)    { *safeboot_mark = SAFEBOOT_MAGIC; }
// EXPERIMENT (X0c): pinned TRUE — every boot is rung 1 (open console, fef5
// identity, no HID) so probe cycles need no pairing. REVERT WITH EXPERIMENT.
bool sr08_safeboot_active(void) { (void)s_safeboot; return true; }

void sr08_ring_safeboot_latch(void)
{
    s_safeboot = (*safeboot_mark == SAFEBOOT_MAGIC);
    *safeboot_mark = 0;   // consume: the boot after this one is normal
}

// ---------------------------------------------- X0c retention probe --
// EXPERIMENT (2026-07-19): two placements of the marks have now failed to
// survive a hand-driven reboot (0x07FD0090: eaten by .bss growth;
// __StackLimit-0x20: eaten by an unidentified boot-time writer, prime
// suspect the app boot stack overshooting its 0x600 reservation). This
// instrument paints the whole unclaimed band [__bss_end__..__StackLimit)
// with a sentinel, and the FIRST act of the next boot (before the strike
// and the latch rewrite the marks) snapshots what survived: the raw mark
// words, the dirty extent of the band, and the contiguous dirty run just
// below __StackLimit (= stack-splash depth). Delete with the experiment.
extern uint32_t __bss_end__;
#define PAINT_WORD 0xA5A5A5A5u

static struct {
    uint32_t brk_magic, brk_count, safe_word;
    uint32_t dirty, lo, hi, splash;
    bool     valid;
} persist_snap;

void sr08_ring_persist_capture(void)
{
    uint32_t *lo = (uint32_t *)&__bss_end__;
    uint32_t *hi = (uint32_t *)&__StackLimit;
    persist_snap.brk_magic = breaker->magic;
    persist_snap.brk_count = breaker->count;
    persist_snap.safe_word = *safeboot_mark;
    persist_snap.dirty = 0; persist_snap.lo = 0; persist_snap.hi = 0;
    for (uint32_t *p = lo; p < hi; p++) {
        if (*p != PAINT_WORD) {
            persist_snap.dirty++;
            if (persist_snap.lo == 0) persist_snap.lo = (uint32_t)p;
            persist_snap.hi = (uint32_t)p;
        }
    }
    uint32_t *p = hi;
    while (p > lo && *(p - 1) != PAINT_WORD) p--;
    persist_snap.splash = (uint32_t)hi - (uint32_t)p;
    persist_snap.valid = true;
}

void sr08_persist_paint(void)
{
    for (uint32_t *p = (uint32_t *)&__bss_end__;
         p < (uint32_t *)&__StackLimit; p++)
        *p = PAINT_WORD;
}

void sr08_persist_probe(char *out, unsigned cap)
{
    if (!persist_snap.valid) { snprintf(out, cap, "ERR probe: no capture"); return; }
    snprintf(out, cap,
        "OK probe brk=%08lx/%lu safe=%08lx dirty=%lu lo=%08lx hi=%08lx splash=%lu",
        (unsigned long)persist_snap.brk_magic, (unsigned long)persist_snap.brk_count,
        (unsigned long)persist_snap.safe_word, (unsigned long)persist_snap.dirty,
        (unsigned long)persist_snap.lo, (unsigned long)persist_snap.hi,
        (unsigned long)persist_snap.splash);
}

// ------------------------------------------------------------------ init --

void sr08_hal_init(void)
{
    memset((void *)led_buffer, 0, sizeof led_buffer);
    memset(staged, 0, sizeof staged);
    memset(shadow_seg, 0, sizeof shadow_seg);
    shadow_fault = shadow_done = false;
    stage_dirty = false;
    current_line = 0;
    display_on = want_on = ota_locked = false;
    tq_head = tq_len = 0;
    phys_down = false;
    mismatch_polls = 0;
    batt_pending = false;
    start_refresh_timer();
}
