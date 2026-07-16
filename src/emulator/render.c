// render.c — ASCII art for humans. Emulator furniture, not contract.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "hal/sr08_hal.h"
#include "emulator/render.h"

static bool enabled, color;

static struct {
    uint8_t seg[5];
    bool    heart, shoes, power;
    bool    valid;
} last;

void render_init(bool force_on, bool force_off)
{
    bool tty = isatty(2);
    enabled = force_on || (tty && !force_off);
    color   = tty;
    last.valid = false;
}

static void trim_and_put(char *row)
{
    size_t n = strlen(row);
    while (n > 0 && row[n - 1] == ' ') row[--n] = '\0';
    fprintf(stderr, "%s\n", row);
}

static void draw(const uint8_t seg[5], bool heart, bool shoes, bool power)
{
    if (!power) {
        fprintf(stderr, "(display off)\n\n");
        return;
    }

    char r0[64] = "", r1[64] = "", r2[64] = "";
    for (int i = 0; i < 5; i++) {
        uint8_t b = seg[i];
        char cell[5];

        snprintf(cell, sizeof cell, " %c  ", (b & 0x01) ? '_' : ' ');
        strcat(r0, cell);
        snprintf(cell, sizeof cell, "%c%c%c ",
                 (b & 0x02) ? '|' : ' ', (b & 0x08) ? '_' : ' ',
                 (b & 0x04) ? '|' : ' ');
        strcat(r1, cell);
        snprintf(cell, sizeof cell, "%c%c%c ",
                 (b & 0x10) ? '|' : ' ', (b & 0x40) ? '_' : ' ',
                 (b & 0x20) ? '|' : ' ');
        strcat(r2, cell);
    }
    if (heart) strcat(r1, color ? " \x1b[31m\xe2\x99\xa5\x1b[0m" : " \xe2\x99\xa5");
    if (shoes) strcat(r2, color ? " \x1b[32m\xf0\x9f\x91\x9f\x1b[0m" : " \xf0\x9f\x91\x9f");

    trim_and_put(r0);
    trim_and_put(r1);
    trim_and_put(r2);
    fprintf(stderr, "\n");
}

void render_update(void)
{
    uint8_t seg[5];
    bool h, s;

    sr08_display_read(seg);
    sr08_icons_read(&h, &s);
    bool p = sr08_power_read();

    if (!enabled) return;
    if (last.valid && memcmp(seg, last.seg, 5) == 0 &&
        h == last.heart && s == last.shoes && p == last.power)
        return;

    draw(seg, h, s, p);
    memcpy(last.seg, seg, 5);
    last.heart = h;
    last.shoes = s;
    last.power = p;
    last.valid = true;
}
