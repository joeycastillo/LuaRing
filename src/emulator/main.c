// main.c — the emulator harness. Owns main(), stdin, the driver verbs.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hal/sr08_hal.h"
#include "emulator/sr08_hal_sim.h"
#include "supervisor/hid.h"
#include "supervisor/pairing.h"
#include "supervisor/proto.h"
#include "supervisor/supervisor.h"
#include "emulator/render.h"

#define REPLY_CAP 128

static bool interactive;

// No boot-loop breaker on the sim (proto.h contract).
bool sr08_platform_breaker_clear(void) { return false; }
uint32_t sr08_platform_raw_slots(void) { return 0xFFFFFFFFu; }   // no raw clock in the sim

// Print the reply; under a pipe, the first ERR is fatal (spec P2-8).
static void reply_out(const char *reply)
{
    puts(reply);
    fflush(stdout);
    if (!interactive && strncmp(reply, "ERR", 3) == 0) exit(1);
}

int main(int argc, char **argv)
{
    bool art_on = false, art_off = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--art") == 0)         art_on = true;
        else if (strcmp(argv[i], "--no-art") == 0) art_off = true;
        else {
            fprintf(stderr, "usage: sr08emu [--art|--no-art]\n");
            return 2;
        }
    }
    interactive = isatty(0);

    sr08_hal_init();
    supervisor_init();
    supervisor_step();
    render_init(art_on, art_off);
    render_update();

    char line[256], reply[REPLY_CAP];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0' || *p == '#') continue;   // not an executed line: no step

        char verb[24] = "";
        (void)sscanf(p, "%23s", verb);

        if (strcmp(verb, "wait") == 0) {
            unsigned long ms;
            if (sscanf(p, "wait %lu", &ms) == 1) {
                sim_clock_advance((uint32_t)ms);
                snprintf(reply, sizeof reply, "OK wait");
            } else {
                snprintf(reply, sizeof reply, "ERR wait needs <ms>");
            }

        } else if (strcmp(verb, "touch") == 0) {
            unsigned long ms = 80;                    // default: a tap
            char tmp[REPLY_CAP], arg[16] = "";
            if (sscanf(p, "touch %15s", arg) == 1 && sscanf(arg, "%lu", &ms) != 1) {
                snprintf(reply, sizeof reply, "ERR touch bad <ms>");
            } else {
                sr08_proto_handle_line("touch_down", tmp, sizeof tmp);
                sim_clock_advance((uint32_t)ms);
                sr08_proto_handle_line("touch_up", tmp, sizeof tmp);
                snprintf(reply, sizeof reply, "OK touch");
            }

        } else if (strcmp(verb, "push_file") == 0) {
            // The harness's stand-in for the ring's binary bytecode
            // characteristic: stage a compiled .rbc from disk. On the
            // bench, sr08 run translates this to a real binary push.
            char path[200] = "";
            uint8_t blob[2049];   // LOADER_MAX + 1: oversize must fail, not truncate
            if (sscanf(p, "push_file %199s", path) != 1) {
                snprintf(reply, sizeof reply, "ERR push_file needs <path>");
            } else {
                FILE *f = fopen(path, "rb");
                if (!f) {
                    snprintf(reply, sizeof reply, "ERR push_file cannot open %s", path);
                } else {
                    size_t n = fread(blob, 1, sizeof blob, f);
                    fclose(f);
                    const char *err = "?";
                    if (supervisor_stage_blob(blob, (uint32_t)n, &err)) {
                        snprintf(reply, sizeof reply, "OK push ready %u", (unsigned)n);
                    } else {
                        snprintf(reply, sizeof reply, "ERR push_file %s", err);
                    }
                }
            }

        } else if (strcmp(verb, "set_battery_mv") == 0) {
            unsigned long mv;
            if (sscanf(p, "set_battery_mv %lu", &mv) == 1 && mv <= 65535) {
                sim_set_battery_mv((uint16_t)mv);
                snprintf(reply, sizeof reply, "OK set_battery_mv");
            } else {
                snprintf(reply, sizeof reply, "ERR set_battery_mv needs <mv>");
            }

        } else if (strcmp(verb, "i2c_seed") == 0) {
            unsigned a, rg, v;
            if (sscanf(p, "i2c_seed %x %x %x", &a, &rg, &v) == 3
                && a <= 0x7Fu && rg <= 0xFFu && v <= 0xFFu) {
                sim_i2c_seed((uint8_t)a, (uint8_t)rg, (uint8_t)v);
                snprintf(reply, sizeof reply, "OK i2c_seed");
            } else {
                snprintf(reply, sizeof reply,
                         "ERR i2c_seed needs <addr> <reg> <val> (hex)");
            }

        } else if (strcmp(verb, "i2c_wedge") == 0) {
            char m[8] = "";
            (void)sscanf(p, "i2c_wedge %7s", m);
            if (strcmp(m, "off") == 0)       { sim_i2c_wedge(0); snprintf(reply, sizeof reply, "OK i2c_wedge"); }
            else if (strcmp(m, "on") == 0)   { sim_i2c_wedge(1); snprintf(reply, sizeof reply, "OK i2c_wedge"); }
            else if (strcmp(m, "hard") == 0) { sim_i2c_wedge(2); snprintf(reply, sizeof reply, "OK i2c_wedge"); }
            else snprintf(reply, sizeof reply, "ERR i2c_wedge needs on|hard|off");

        } else if (strcmp(verb, "p30_set") == 0) {
            char m[4] = "";
            (void)sscanf(p, "p30_set %3s", m);
            if (strcmp(m, "0") == 0 || strcmp(m, "1") == 0) {
                sim_p30_set(m[0] == '1');
                snprintf(reply, sizeof reply, "OK p30_set");
            } else {
                snprintf(reply, sizeof reply, "ERR p30_set needs 0|1");
            }

        } else if (strcmp(verb, "ble_set") == 0) {
            int lv;
            if (sscanf(p, "ble_set %d", &lv) == 1 && lv >= 0 && lv <= 3) {
                sup_hid_ladder_set(lv);
                snprintf(reply, sizeof reply, "OK ble_set");
            } else {
                snprintf(reply, sizeof reply, "ERR ble_set needs 0..3");
            }

        } else if (strcmp(verb, "ble_txhold") == 0) {
            char m[4] = "";
            (void)sscanf(p, "ble_txhold %3s", m);
            if (strcmp(m, "on") == 0)       { sim_ble_txhold(true);  snprintf(reply, sizeof reply, "OK ble_txhold"); }
            else if (strcmp(m, "off") == 0) { sim_ble_txhold(false); snprintf(reply, sizeof reply, "OK ble_txhold"); }
            else snprintf(reply, sizeof reply, "ERR ble_txhold needs on|off");

        } else if (strcmp(verb, "ble_passkey") == 0) {
            unsigned k;
            if (sscanf(p, "ble_passkey %u", &k) == 1 && k <= 999999u) {
                sup_pair_passkey(k);
                snprintf(reply, sizeof reply, "OK ble_passkey");
            } else {
                snprintf(reply, sizeof reply, "ERR ble_passkey needs 0..999999");
            }

        } else if (strcmp(verb, "assert_ble_disconnects") == 0) {
            // 9.5: sim-only observable (the ring has no such counter), so
            // this is a harness verb, not shared proto.
            unsigned n;
            if (sscanf(p, "assert_ble_disconnects %u", &n) != 1) {
                snprintf(reply, sizeof reply, "ERR assert_ble_disconnects needs <n>");
            } else if (sim_ble_disconnects() == n) {
                snprintf(reply, sizeof reply, "OK assert_ble_disconnects");
            } else {
                snprintf(reply, sizeof reply, "ERR assert_ble_disconnects expected %u actual %u",
                         n, sim_ble_disconnects());
            }

        } else if (strcmp(verb, "pair_done") == 0) {
            // Mimics the target's pairing-success close (encrypt_ind ->
            // sup_pair_done): the window closes WITHOUT a timeout, and the
            // supervisor must still restore the status off "PAIr".
            sup_pair_done();
            snprintf(reply, sizeof reply, "OK pair_done");

        } else if (strcmp(verb, "assert_reboots") == 0) {
            unsigned n;
            if (sscanf(p, "assert_reboots %u", &n) != 1) {
                snprintf(reply, sizeof reply, "ERR assert_reboots needs <n>");
            } else if (sim_reboots() == n) {
                snprintf(reply, sizeof reply, "OK assert_reboots");
            } else {
                snprintf(reply, sizeof reply, "ERR assert_reboots expected %u actual %u",
                         n, sim_reboots());
            }

        } else if (strcmp(verb, "boot") == 0) {
            sim_boot();          // consume the armed mark, like the ring's latch
            supervisor_init();   // a fresh boot: status word, shell, quiesce
            snprintf(reply, sizeof reply, "OK boot");
        } else if (strcmp(verb, "assert_safeboot_armed") == 0) {
            unsigned n;
            if (sscanf(p, "assert_safeboot_armed %u", &n) != 1) {
                snprintf(reply, sizeof reply, "ERR assert_safeboot_armed needs 0|1");
            } else if ((unsigned)sim_safeboot_armed() == n) {
                snprintf(reply, sizeof reply, "OK assert_safeboot_armed");
            } else {
                snprintf(reply, sizeof reply,
                         "ERR assert_safeboot_armed expected %u actual %u",
                         n, (unsigned)sim_safeboot_armed());
            }

        } else if (strcmp(verb, "assert_hid_present") == 0) {
            // Task 10: sim-only observable of the advertised identity latch
            // (HID vs console) -- harness verb, the ring has no such probe.
            int want;
            if (sscanf(p, "assert_hid_present %d", &want) != 1 || (want != 0 && want != 1)) {
                snprintf(reply, sizeof reply, "ERR assert_hid_present needs 0|1");
            } else if ((int)sim_ble_hid_present() == want) {
                snprintf(reply, sizeof reply, "OK assert_hid_present");
            } else {
                snprintf(reply, sizeof reply, "ERR assert_hid_present expected %d actual %d",
                         want, (int)sim_ble_hid_present());
            }

        } else {
            sr08_proto_handle_line(p, reply, sizeof reply);
        }
        supervisor_step();
        render_update();
        reply_out(reply);
    }
    return 0;
}
