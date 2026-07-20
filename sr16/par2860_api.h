/*
 * par2860_api.h — typed, callable veneer over par2860_rom.h.
 *
 * par2860_rom.h gives raw addresses + a generic cast macro. This header turns the
 * CONFIRMED ([C]) subset into named static-inline functions so call sites read like a
 * normal HAL instead of restating the ABI (and the Thumb-bit dance) by hand each time.
 *
 * SCOPE — DELIBERATELY NARROW:
 *   • ONLY the [C] confirmed functions are wrapped. Everything tagged [I] inferred or
 *     [?] unknown in par2860_rom.h is intentionally left OUT — a tidy wrapper launders
 *     confidence, making a guess look like a vendor SDK. If you need an [I]/[?] entry,
 *     reach for the raw ROM_CALL() in par2860_rom.h so the uncertainty stays visible.
 *   • FLASH WRITE and ENTER-OTA are excluded on purpose (see the commented block at the
 *     bottom). Per the project's hard rule, nothing that can mutate a ring or drop it
 *     into the bootloader gets a one-line convenience wrapper. See [[no-ring-writes-without-go]].
 *
 * STILL UNVERIFIED ON HARDWARE. Every signature here traces to a call site determined
 * by analysis of firmware, not to a datasheet or a test. Confirm with the supervisor's
 * PEEK/CALL_ROM before trusting any of it.
 *
 * RUNTIME ONLY: these are function pointers to fixed on-die addresses. They are callable
 * only from code running ON the ring (our supervisor firmware) AFTER the ROM boot has
 * populated the SRAM handles — never on the host.
 */
#ifndef PAR2860_API_H
#define PAR2860_API_H
#include <stdint.h>
#include "par2860_rom.h"

/*
 * Thumb-bit normalizer. par2860_rom.h is inconsistent by provenance: ROM entries were
 * lifted from the app's function-pointer TABLES (stored with bit0=1, so already odd),
 * while APP_* entries are raw function addresses (even, bit0=0). Cortex-M has no ARM
 * state — BX/BLX to an even address faults. Forcing bit0=1 here makes the call site
 * correct regardless of which form the underlying #define happens to be in.
 */
#define P2860_FP(addr, ret, ...) ((ret (*)(__VA_ARGS__))(uintptr_t)((addr) | 1u))

/* ===================================================================== *
 *  Flash / NVM — READ ONLY                                              *
 * ===================================================================== */

/* [C] Read `len` bytes from flash/NVM at `addr` into `dst`. ROM masks IRQs internally.
 *     par2860_rom.h ROM_FLASH_READ (30 call sites). */
static inline void p2860_flash_read(uint32_t addr, uint32_t len, void *dst) {
    P2860_FP(ROM_FLASH_READ, void, uint32_t, uint32_t, void *)(addr, len, dst);
}

/* ===================================================================== *
 *  GPIO                                                                 *
 * ===================================================================== */

/* [C] Read one GPIO pin. Returns 0 or 1. app FUN_100163e8 via HDL_GPIO. */
static inline uint32_t p2860_gpio_read(uint32_t pin) {
    return P2860_FP(APP_GPIO_READ, uint32_t, uint32_t)(pin);
}

/* [C] Drive one GPIO pin (val!=0 => high). Also asserts output direction. app FUN_10016414. */
static inline void p2860_gpio_write(uint32_t pin, int val) {
    P2860_FP(APP_GPIO_WRITE, void, uint32_t, int)(pin, val);
}

/* ===================================================================== *
 *  Internal peripheral register bus                                     *
 * ===================================================================== */

/* [C] write_reg(reg,val): one byte to the on-die register bus, slave 0x88. Returns 1.
 *     app FUN_100195c4. NOTE: pokes live peripheral config — know the register first. */
static inline int p2860_reg_bus_write(uint32_t reg, uint32_t val) {
    return P2860_FP(APP_REG_BUS_WRITE, int, uint32_t, uint32_t)(reg, val);
}

/* ===================================================================== *
 *  RTC — read via the confirmed SRAM handle (no ABI-fuzzy call)         *
 * ===================================================================== */

/* [C] Packed BCD wall-clock {sec, min, hour, wday} (byte 0 = sec ... byte 3 = wday).
 *     Read straight through HDL_RTC ([+0x04] -> block, +0x18 = packed word) rather than
 *     calling APP_RTC_READ_BCD, whose exact ABI isn't pinned. Handle layout is [C]. */
static inline uint32_t p2860_rtc_read_packed(void) {
    uint32_t block = *(volatile uint32_t *)(uintptr_t)(HDL_RTC + 0x04u);
    return *(volatile uint32_t *)(uintptr_t)(block + 0x18u);
}

/* ===================================================================== *
 *  BLE transmit — the supervisor's exfil path                          *
 * ===================================================================== */

/* [C] Notify/send a TRANSPORT-FRAMED packet over BLE. app FUN_10013cf8 (APP_BLE_NOTIFY).
 *     CORRECTION (2026-07-20, bench): `buf` is NOT raw bytes — FUN_10013c84 rejects any
 *     buffer whose first byte != 0xAB and silently sends nothing. The required envelope is
 *       [0xAB][0x01][payloadLen:u16 BE][crc16:u16 BE][payload...]
 *     crc16 = CRC-16/ARC over the payload (compute via FUN_1001484C @0x1001484C, or the
 *     verified par2860_frame.py). Our first flash used raw buffers here and was mute; the
 *     explorer firmware now frames replies (sr16/explorer/explorer_handler.c). The RX side
 *     uses the same envelope and passes the inner payload to the handler. */
static inline void p2860_ble_notify(const void *buf, uint32_t len) {
    P2860_FP(APP_BLE_NOTIFY, void, const void *, uint32_t)(buf, len);
}

/* ===================================================================== *
 *  Reset — reproduce the stock 'B'-command reboot directly             *
 * ===================================================================== */

/* [C] Clean self-reset: AIRCR = VECTKEY|SYSRESETREQ, then spin until it lands.
 *     This is exactly what the stock 'B' control command does. We write AIRCR
 *     ourselves rather than jumping into APP_REBOOT_SYSRESET (which is the MIDDLE
 *     of FUN_1000d21c) — same effect, no reliance on an interior entry point.
 *     0xE000ED0C = SCB->AIRCR. */
static inline void p2860_reset(void) {
    __asm volatile ("dsb" ::: "memory");
    *(volatile uint32_t *)(uintptr_t)0xE000ED0Cu = 0x05FA0004u;
    __asm volatile ("dsb" ::: "memory");
    for (;;) { /* unreachable */ }
}

/* ===================================================================== *
 *  INTENTIONALLY NOT WRAPPED — mutate-the-ring surface                  *
 * ===================================================================== *
 *
 * These exist in par2860_rom.h and are reachable via raw ROM_CALL(), but are kept OUT of
 * this convenience header on purpose. Making them one-liners is the one place ergonomics
 * works against us. Gated by [[no-ring-writes-without-go]] — do not add wrappers without
 * an explicit go, and even then behind a loud #ifdef.
 *
 *   ROM_FLASH_WRITE          [C] program/erase flash. A wrong call is how a resin-encased,
 *                                debug-portless ring becomes permanent e-waste.
 *   APP_FLASH_ERASE_GATEWAY  [C] the bounds-checked wrapper over ROM_FLASH_WRITE. Safer
 *                                (partition-bounded) but STILL a flash write — same rule.
 *   APP_OTA_ENTER            [I] the 'U' become-bootloader path. Both inferred AND
 *                                security-relevant: it is the supervisor's SAFE command's
 *                                job, invoked deliberately, not a casual call. Excluded
 *                                twice over (not [C], and go-gated).
 *
 * Example, if you must (raw, uncommented uncertainty stays visible):
 *   // ROM_CALL(APP_OTA_ENTER, uint32_t, uint32_t)(1);   // enters OTA — needs explicit go
 */

#undef P2860_FP
#endif /* PAR2860_API_H */
