// proto.c — device verbs. Includes sr08_hal.h and nothing backend-specific.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hal/sr08_hal.h"
#include "supervisor/clock.h"
#include "supervisor/guest.h"
#include "supervisor/hid.h"
#include "supervisor/pairing.h"
#include "supervisor/proto.h"
#include "supervisor/script_api_sup.h"
#include "supervisor/supervisor.h"
#include "supervisor/vm_guest.h"

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Exactly 10 hex chars -> 5 bytes.
static bool parse_hex5(const char *s, uint8_t out[5])
{
    for (int i = 0; i < 5; i++) {
        int hi = hex_nibble(s[2 * i]);
        int lo = hex_nibble(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return s[10] == '\0';
}

// One or two hex digits -> a byte.
static bool parse_hex_byte(const char *s, uint8_t *out)
{
    int hi = hex_nibble(s[0]);
    if (hi < 0) return false;
    if (s[1] == '\0') { *out = (uint8_t)hi; return true; }
    int lo = hex_nibble(s[1]);
    if (lo < 0 || s[2] != '\0') return false;
    *out = (uint8_t)((hi << 4) | lo);
    return true;
}

static bool parse_bool01(const char *s, bool *out)
{
    if (strcmp(s, "1") == 0) { *out = true;  return true; }
    if (strcmp(s, "0") == 0) { *out = false; return true; }
    return false;
}

static bool parse_onoff(const char *s, bool *out)
{
    if (strcmp(s, "on") == 0)  { *out = true;  return true; }
    if (strcmp(s, "off") == 0) { *out = false; return true; }
    return false;
}

void sr08_proto_handle_line(const char *line, char *reply, size_t cap)
{
    char verb[24] = "", a1[16] = "", a2[16] = "";
    (void)sscanf(line, "%23s %15s %15s", verb, a1, a2);

    if (strcmp(verb, "display") == 0) {
        uint8_t s[5];
        bool h, sh;
        sr08_display_read(s);
        sr08_icons_read(&h, &sh);
        snprintf(reply, cap,
                 "OK display %02X %02X %02X %02X %02X | fault=%d done=%d | power=%s",
                 s[0], s[1], s[2], s[3], s[4], (int)h, (int)sh,
                 sr08_power_read() ? "on" : "off");

    } else if (strcmp(verb, "assert_display") == 0) {
        uint8_t want[5], got[5];
        if (!parse_hex5(a1, want)) {
            snprintf(reply, cap, "ERR assert_display needs 10 hex chars");
            return;
        }
        sr08_display_read(got);
        if (memcmp(want, got, 5) == 0) {
            snprintf(reply, cap, "OK assert_display");
        } else {
            snprintf(reply, cap,
                     "ERR assert_display expected %02X %02X %02X %02X %02X "
                     "actual %02X %02X %02X %02X %02X",
                     want[0], want[1], want[2], want[3], want[4],
                     got[0], got[1], got[2], got[3], got[4]);
        }

    } else if (strcmp(verb, "assert_icons") == 0) {
        bool wh, ws, h, sh;
        if (!parse_bool01(a1, &wh) || !parse_bool01(a2, &ws)) {
            snprintf(reply, cap, "ERR assert_icons needs <h> <s> as 1|0");
            return;
        }
        sr08_icons_read(&h, &sh);
        if (h == wh && sh == ws) {
            snprintf(reply, cap, "OK assert_icons");
        } else {
            snprintf(reply, cap,
                     "ERR assert_icons expected fault=%d done=%d actual fault=%d done=%d",
                     (int)wh, (int)ws, (int)h, (int)sh);
        }

    } else if (strcmp(verb, "assert_power") == 0) {
        bool want;
        if (!parse_onoff(a1, &want)) {
            snprintf(reply, cap, "ERR assert_power needs on|off");
            return;
        }
        if (sr08_power_read() == want) {
            snprintf(reply, cap, "OK assert_power");
        } else {
            snprintf(reply, cap, "ERR assert_power expected %s actual %s",
                     want ? "on" : "off", sr08_power_read() ? "on" : "off");
        }

    } else if (strcmp(verb, "poke") == 0) {
        uint8_t s[5];
        if (!parse_hex5(a1, s)) {
            snprintf(reply, cap, "ERR poke needs 10 hex chars");
            return;
        }
        sr08_display_write(s);
        snprintf(reply, cap, "OK poke");

    } else if (strcmp(verb, "poke_icons") == 0) {
        bool h, sh;
        if (!parse_bool01(a1, &h) || !parse_bool01(a2, &sh)) {
            snprintf(reply, cap, "ERR poke_icons needs <h> <s> as 1|0");
            return;
        }
        sr08_icons_write(h, sh);
        snprintf(reply, cap, "OK poke_icons");

    } else if (strcmp(verb, "poke_power") == 0) {
        bool on;
        if (!parse_onoff(a1, &on)) {
            snprintf(reply, cap, "ERR poke_power needs on|off");
            return;
        }
        sr08_display_power(on);
        snprintf(reply, cap, "OK poke_power");

    } else if (strcmp(verb, "touch_down") == 0) {
        sr08_touch_inject(true);
        snprintf(reply, cap, "OK touch_down");

    } else if (strcmp(verb, "touch_up") == 0) {
        sr08_touch_inject(false);
        snprintf(reply, cap, "OK touch_up");

    } else if (strcmp(verb, "battery") == 0) {
        uint16_t mv = 0;
        if (sapi_battery_force(&mv)) {
            snprintf(reply, cap, "OK battery %u", (unsigned)mv);
        } else {
            snprintf(reply, cap, "ERR battery timeout");
        }

    } else if (strcmp(verb, "assert_battery") == 0) {
        unsigned long want;
        uint16_t mv = 0;
        if (sscanf(a1, "%lu", &want) != 1 || want > 65535) {
            snprintf(reply, cap, "ERR assert_battery needs <mv>");
            return;
        }
        if (!sapi_battery_force(&mv)) {
            snprintf(reply, cap, "ERR assert_battery timeout");
        } else if (mv == (uint16_t)want) {
            snprintf(reply, cap, "OK assert_battery");
        } else {
            snprintf(reply, cap, "ERR assert_battery expected %lu actual %u",
                     want, (unsigned)mv);
        }

    } else if (strcmp(verb, "set_time") == 0) {
        unsigned long y, mo, d, h, mi, s;
        if (sscanf(line, "%*s %lu %lu %lu %lu %lu %lu",
                   &y, &mo, &d, &h, &mi, &s) == 6
            && y <= 65535u && mo <= 255u && d <= 255u
            && h <= 255u && mi <= 255u && s <= 255u
            && clock_set((uint16_t)y, (uint8_t)mo, (uint8_t)d,
                         (uint8_t)h, (uint8_t)mi, (uint8_t)s)) {
            sapi_raise_event();   // a stale guest deadline must not survive this
            snprintf(reply, cap, "OK set_time");
        } else {
            snprintf(reply, cap, "ERR set_time invalid date/time");
        }

    } else if (strcmp(verb, "text") == 0) {
        const char *arg = line + strlen(verb);  // past the verb token
        while (*arg == ' ' || *arg == '\t') arg++;
        if (*arg == '\0') {
            snprintf(reply, cap, "ERR text needs <string>");
        } else if (strlen(arg) > 32) {
            snprintf(reply, cap, "ERR text too long (max 32)");
        } else if (sapi_push_text(arg)) {
            snprintf(reply, cap, "OK text");
        } else {
            snprintf(reply, cap, "ERR text rejected");
        }

    } else if (strcmp(verb, "stop") == 0) {
        supervisor_stop();
        snprintf(reply, cap, "OK stop");

    } else if (strcmp(verb, "start") == 0) {
        supervisor_start();
        snprintf(reply, cap, "OK start");

    } else if (strcmp(verb, "breaker_clear") == 0) {
        snprintf(reply, cap, sr08_platform_breaker_clear()
                 ? "OK breaker_clear"
                 : "OK breaker_clear (no breaker on this backend)");

    } else if (strcmp(verb, "safe") == 0) {
        // A6: arm SAFE for the next boot. Arm only — the reset comes from
        // the caller (the CLI flashes and lets SUOTA reboot; the carousel
        // commits its own sr08_reboot). Settable only over a channel you
        // already hold: a cold radio can never open the ring.
        sr08_safeboot_arm();
        snprintf(reply, cap, "OK safe armed (next boot is SAFE)");

    } else if (strcmp(verb, "retpaint") == 0) {
        // X0c EXPERIMENT: paint the unclaimed band; then safe + reboot,
        // and retprobe on the next connection reads what survived.
        sr08_persist_paint();
        snprintf(reply, cap, "OK retpaint");

    } else if (strcmp(verb, "retprobe") == 0) {
        sr08_persist_probe(reply, cap);

    } else if (strcmp(verb, "reboot") == 0) {
        // X0c EXPERIMENT: console-driven reset so probe cycles need no
        // finger. On the ring this never returns (the reply is the drop).
        snprintf(reply, cap, "OK reboot");
        sr08_reboot();

    } else if (strcmp(verb, "run") == 0) {
        // Bytecode arrives over the dedicated binary characteristic (ring)
        // or the harness's push_file (emulator); run is control, not bulk.
        if (!vm_guest_ready()) {
            snprintf(reply, cap, "ERR run: no blob staged");
            return;
        }
        supervisor_status_set("run", SR08_LIGHT_NONE);   // fresh run, fresh signals
        supervisor_set_guest(&VM_GUEST);
        if (!supervisor_running()) supervisor_start();
        snprintf(reply, cap, "OK run");

    } else if (strcmp(verb, "status") == 0) {
        static const char *lights[] = { "none", "ok", "fault" };
        if (supervisor_active_guest() != &VM_GUEST) {
            if (supervisor_status_light() == SR08_LIGHT_FAULT) {
                // The fault parked the VM and returned to the shell; the
                // diagnosis must survive the trip (interim §4).
                snprintf(reply, cap,
                         "OK status guest=shell text=%s light=fault kind=%d pc=%u line=%u ble=%d",
                         supervisor_status_text(), vm_guest_fault_kind(),
                         (unsigned)vm_guest_fault_pc(),
                         (unsigned)supervisor_status_line(),
                         (int)sup_hid_ladder());
            } else {
                snprintf(reply, cap, "OK status guest=shell text=%s light=%s ble=%d",
                         supervisor_status_text(), lights[supervisor_status_light()],
                         (int)sup_hid_ladder());
            }
        } else {
            vm_result_t r = vm_guest_last_result();
            static const char *names[] = { "sleep", "slice", "exited", "fault" };
            snprintf(reply, cap,
                     "OK status guest=vm text=%s light=%s result=%s kind=%d pc=%u line=%u ble=%d",
                     supervisor_status_text(), lights[supervisor_status_light()],
                     names[r], vm_guest_fault_kind(),
                     (unsigned)vm_guest_fault_pc(),
                     (unsigned)supervisor_status_line(),
                     (int)sup_hid_ladder());
        }

    } else if (strcmp(verb, "clk") == 0) {
        // Clock diagnostics (3b): raw backend slots vs accumulated ms.
        // raw=4294967295 means "no raw clock here" (emulator) or "core
        // asleep" (ring, mid-wake) -- see sr08_platform_raw_slots.
        snprintf(reply, cap, "OK clk raw=%lu ms=%lu",
                 (unsigned long)sr08_platform_raw_slots(),
                 (unsigned long)sr08_now_ms());

    } else if (strcmp(verb, "i2c") == 0) {
        // Bench bus probe (S10): raw HAL, no recovery policy — the truth.
        // Bus conditions reply OK (they are data, S4); ERR is bad syntax.
        char h3[8] = "";
        (void)sscanf(line, "%*s %*s %*s %*s %7s", h3);
        uint8_t addr, rg, val;
        if (strcmp(a1, "r") == 0 && parse_hex_byte(a2, &addr)) {
            char h2[8] = "";
            (void)sscanf(line, "%*s %*s %*s %7s", h2);
            uint8_t v;
            if (!parse_hex_byte(h2, &rg)) {
                snprintf(reply, cap, "ERR i2c r needs <addr> <reg> (hex)");
                return;
            }
            sr08_i2c_status_t st = sr08_i2c_xfer(addr, &rg, 1, &v, 1);
            if (st == SR08_I2C_OK)        snprintf(reply, cap, "OK i2c %02X", v);
            else if (st == SR08_I2C_NACK) snprintf(reply, cap, "OK i2c NACK");
            else                          snprintf(reply, cap, "OK i2c ERR");
        } else if (strcmp(a1, "w") == 0 && parse_hex_byte(a2, &addr)) {
            char h2[8] = "";
            (void)sscanf(line, "%*s %*s %*s %7s", h2);
            if (!parse_hex_byte(h2, &rg) || !parse_hex_byte(h3, &val)) {
                snprintf(reply, cap, "ERR i2c w needs <addr> <reg> <val> (hex)");
                return;
            }
            uint8_t buf[2] = { rg, val };
            sr08_i2c_status_t st = sr08_i2c_xfer(addr, buf, 2, NULL, 0);
            if (st == SR08_I2C_OK)        snprintf(reply, cap, "OK i2c w");
            else if (st == SR08_I2C_NACK) snprintf(reply, cap, "OK i2c w NACK");
            else                          snprintf(reply, cap, "OK i2c w ERR");
        } else {
            snprintf(reply, cap,
                     "ERR i2c usage: i2c r <addr> <reg> | i2c w <addr> <reg> <val> (hex)");
        }

    } else if (strcmp(verb, "assert_i2c") == 0) {
        // assert_i2c <addr> <reg> <hex2|nack|err>
        char want[8] = "";
        (void)sscanf(line, "%*s %*s %*s %7s", want);
        uint8_t addr, rg, v = 0, wantv = 0;
        if (!parse_hex_byte(a1, &addr) || !parse_hex_byte(a2, &rg) || want[0] == '\0') {
            snprintf(reply, cap, "ERR assert_i2c needs <addr> <reg> <val|nack|err>");
            return;
        }
        sr08_i2c_status_t st = sr08_i2c_xfer(addr, &rg, 1, &v, 1);
        const char *got = (st == SR08_I2C_OK) ? "ok"
                        : (st == SR08_I2C_NACK) ? "nack" : "err";
        if (strcmp(want, "nack") == 0 || strcmp(want, "err") == 0) {
            if (strcmp(got, want) == 0) {
                snprintf(reply, cap, "OK assert_i2c");
            } else {
                snprintf(reply, cap, "ERR assert_i2c expected %s actual %s (val %02X)",
                         want, got, v);
            }
        } else if (!parse_hex_byte(want, &wantv)) {
            snprintf(reply, cap, "ERR assert_i2c needs <addr> <reg> <val|nack|err>");
        } else if (st == SR08_I2C_OK && v == wantv) {
            snprintf(reply, cap, "OK assert_i2c");
        } else {
            snprintf(reply, cap, "ERR assert_i2c expected %02X actual %s %02X",
                     wantv, got, v);
        }

    } else if (strcmp(verb, "assert_hid") == 0) {
        // assert_hid <slot> <hex2> <hex2> — last report handed to the radio
        char b3[8] = "";
        (void)sscanf(line, "%*s %*s %*s %7s", b3);
        uint8_t slot, ea, eb, got[2];
        if (!parse_hex_byte(a1, &slot) || slot >= 2 ||
            !parse_hex_byte(a2, &ea) || !parse_hex_byte(b3, &eb)) {
            snprintf(reply, cap, "ERR assert_hid needs <slot> <hex2> <hex2>");
        } else {
            sup_hid_last(slot, got);
            if (got[0] == ea && got[1] == eb)
                snprintf(reply, cap, "OK assert_hid");
            else
                snprintf(reply, cap, "ERR assert_hid slot %u expected %02X %02X actual %02X %02X",
                         slot, ea, eb, got[0], got[1]);
        }

    } else if (strcmp(verb, "assert_hid_count") == 0) {
        unsigned slot, n;
        if (sscanf(line, "%*s %u %u", &slot, &n) != 2 || slot >= 2) {
            snprintf(reply, cap, "ERR assert_hid_count needs <slot> <n>");
        } else if (sup_hid_count((uint8_t)slot) == n) {
            snprintf(reply, cap, "OK assert_hid_count");
        } else {
            snprintf(reply, cap, "ERR assert_hid_count slot %u expected %u actual %u",
                     slot, n, (unsigned)sup_hid_count((uint8_t)slot));
        }

    } else if (strcmp(verb, "assert_hid_armed") == 0) {
        bool want;
        if (!parse_bool01(a1, &want)) {
            snprintf(reply, cap, "ERR assert_hid_armed needs 0|1");
        } else if (sup_hid_armed() == want) {
            snprintf(reply, cap, "OK assert_hid_armed");
        } else {
            snprintf(reply, cap, "ERR assert_hid_armed expected %d actual %d",
                     (int)want, (int)sup_hid_armed());
        }

    } else if (strcmp(verb, "p30") == 0) {
        snprintf(reply, cap, "OK p30 %d", sr08_p30_read() ? 1 : 0);

    } else if (strcmp(verb, "assert_p30") == 0) {
        bool want;
        if (!parse_bool01(a1, &want)) {
            snprintf(reply, cap, "ERR assert_p30 needs 0|1");
            return;
        }
        if (sr08_p30_read() == want) {
            snprintf(reply, cap, "OK assert_p30");
        } else {
            snprintf(reply, cap, "ERR assert_p30 expected %d actual %d",
                     (int)want, (int)sr08_p30_read());
        }

    } else if (strcmp(verb, "pair") == 0) {
        // B7: open the pairing window from the console (the bench door).
        sup_pair_open();
        supervisor_status_set("PAIr", SR08_LIGHT_OK);
        sapi_raise_event();
        snprintf(reply, cap, "OK pair");

    } else {
        snprintf(reply, cap, "ERR unknown verb \"%s\"", verb);
    }
}
