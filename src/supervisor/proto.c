// proto.c — device verbs. Includes sr08_hal.h and nothing backend-specific.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hal/sr08_hal.h"
#include "supervisor/clock.h"
#include "supervisor/guest.h"
#include "supervisor/loader.h"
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

    } else if (strcmp(verb, "push") == 0) {
        // push begin <total> | push <hex> | push end <crc>  (Phase 5
        // scaffolding, P5-4: replaced by the binary characteristic in H).
        if (strcmp(a1, "begin") == 0) {
            unsigned long total;
            if (sscanf(a2, "%lu", &total) != 1) {
                snprintf(reply, cap, "ERR push begin needs <total>");
                return;
            }
            // Never restage under a running VM: the staging buffer IS
            // its code. Hand the ring back to the face first.
            if (supervisor_active_guest() == &VM_GUEST)
                supervisor_set_guest(&FACE_GUEST);
            if (!loader_begin((uint32_t)total)) {
                snprintf(reply, cap, "ERR push begin: bad total (max %u)",
                         (unsigned)LOADER_MAX);
            } else {
                snprintf(reply, cap, "OK push begin %lu", total);
            }

        } else if (strcmp(a1, "end") == 0) {
            unsigned long crc;
            const uint8_t *blob;
            size_t len;
            const char *err = "?";
            if (sscanf(a2, "%lu", &crc) != 1) {
                snprintf(reply, cap, "ERR push end needs <crc>");
            } else if (!loader_end((uint32_t)crc, &blob, &len)) {
                snprintf(reply, cap, "ERR push end: transfer failed (length or CRC)");
            } else if (!vm_guest_load(blob, len, &err)) {
                snprintf(reply, cap, "ERR push end: bad blob (%s)", err);
            } else {
                snprintf(reply, cap, "OK push ready %u", (unsigned)len);
            }

        } else {
            // a hex chunk; take it from the raw line (it can be long)
            const char *hex = line + strlen(verb);
            while (*hex == ' ' || *hex == '\t') hex++;
            uint8_t buf[64];
            size_t n = 0;
            bool ok = (*hex != '\0');
            while (ok && *hex != '\0' && *hex != ' ') {
                int hi = hex_nibble(hex[0]);
                int lo = (hex[1] != '\0') ? hex_nibble(hex[1]) : -1;
                if (hi < 0 || lo < 0 || n >= sizeof buf) { ok = false; break; }
                buf[n++] = (uint8_t)((hi << 4) | lo);
                hex += 2;
            }
            if (!ok) {
                snprintf(reply, cap, "ERR push: bad hex (pairs, max %u bytes/line)",
                         (unsigned)sizeof buf);
            } else if (!loader_chunk(buf, n)) {
                snprintf(reply, cap, "ERR push: chunk rejected (no begin, or past total)");
            } else {
                snprintf(reply, cap, "OK push %u", (unsigned)n);
            }
        }

    } else if (strcmp(verb, "run") == 0) {
        if (!vm_guest_ready()) {
            snprintf(reply, cap, "ERR run: no blob staged");
            return;
        }
        sr08_icons_write(false, false);   // fresh run, fresh signals
        supervisor_set_guest(&VM_GUEST);
        if (!supervisor_running()) supervisor_start();
        snprintf(reply, cap, "OK run");

    } else if (strcmp(verb, "status") == 0) {
        if (supervisor_active_guest() != &VM_GUEST) {
            snprintf(reply, cap, "OK status guest=face");
        } else {
            vm_result_t r = vm_guest_last_result();
            static const char *names[] = { "sleep", "slice", "exited", "fault" };
            snprintf(reply, cap, "OK status guest=vm result=%s kind=%d pc=%u",
                     names[r], vm_guest_fault_kind(),
                     (unsigned)vm_guest_fault_pc());
        }

    } else if (strcmp(verb, "clk") == 0) {
        // Clock diagnostics (3b): raw backend slots vs accumulated ms.
        // raw=4294967295 means "no raw clock here" (emulator) or "core
        // asleep" (ring, mid-wake) -- see sr08_platform_raw_slots.
        snprintf(reply, cap, "OK clk raw=%lu ms=%lu",
                 (unsigned long)sr08_platform_raw_slots(),
                 (unsigned long)sr08_now_ms());

    } else {
        snprintf(reply, cap, "ERR unknown verb \"%s\"", verb);
    }
}
