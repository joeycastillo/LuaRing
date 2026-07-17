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
#include <string.h>

#include "adc.h"
#include "arch.h"
#include "arch_api.h"
#include "compiler.h"
#include "gpio.h"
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
static bool             shadow_heart, shadow_shoes;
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

void sr08_icons_write(bool heart, bool shoes)
{
    shadow_heart = heart;
    shadow_shoes = shoes;
    staged[5] = (uint8_t)((heart ? 0x10u : 0u) | (shoes ? 0x40u : 0u));  // Phase 0 bit-walk
    stage_dirty = true;
}

void sr08_display_power(bool on)
{
    want_on = on;
    panel_apply();
}

void sr08_display_read(uint8_t out_seg[5]) { memcpy(out_seg, shadow_seg, 5); }

void sr08_icons_read(bool *out_heart, bool *out_shoes)
{
    *out_heart = shadow_heart;
    *out_shoes = shadow_shoes;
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

#define BREAKER_MAGIC 0x53523038u   // "SR08"

// NOT in retention_mem_area_uninit: that section (top of RAM, 0x07FD476C in
// the 3b map, above __StackLimit) does NOT survive watchdog resets -- proven
// on the bench 2026-07-17: a marked count reverted across every WDG cycle
// while a sentinel in the band below kept its value. The section's design
// purpose is SLEEP survival; reset re-entry clobbers the RAM top (boot-ROM
// workspace, by elimination). The SDK's own reset-survival story is
// STATUS_BASE (nmi_handler.c, 0x07FD0050 on the 585, "always retained RAM"
// -- crash dumps written there are meant to be read AFTER the reset). The
// breaker lives just past that dump area, in the same empirically-proven
// no-man's-land between __HeapLimit and __StackLimit that no linker section
// claims.
#define SR08_BREAKER_ADDR 0x07FD0090u   // STATUS_BASE(585) + 0x40
static struct sr08_breaker {
    uint32_t magic;
    uint32_t count;
} * const breaker = (struct sr08_breaker *)SR08_BREAKER_ADDR;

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

// ------------------------------------------------------------------ init --

void sr08_hal_init(void)
{
    memset((void *)led_buffer, 0, sizeof led_buffer);
    memset(staged, 0, sizeof staged);
    memset(shadow_seg, 0, sizeof shadow_seg);
    shadow_heart = shadow_shoes = false;
    stage_dirty = false;
    current_line = 0;
    display_on = want_on = ota_locked = false;
    tq_head = tq_len = 0;
    phys_down = false;
    mismatch_polls = 0;
    batt_pending = false;
    start_refresh_timer();
}
