// main.c — the emulator harness. Owns main(), stdin, the driver verbs.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hal/sr08_hal.h"
#include "hal/sim/sr08_hal_sim.h"
#include "supervisor/proto.h"
#include "supervisor/supervisor.h"
#include "emulator/render.h"

#define REPLY_CAP 128

static bool interactive;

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

        sr08_proto_handle_line(p, reply, sizeof reply);
        supervisor_step();
        render_update();
        reply_out(reply);
    }
    return 0;
}
