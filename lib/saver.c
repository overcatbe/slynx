/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The screensaver as slynxsys → Programs → slynxsaver sets it (~/.config/slynx/saver: kind = clock | analog |
 * logo | pictures | fortune | command, command = a line for sh), started into a window: slynx-power's
 * while the machine is left alone, slynxlock's after it locked (slynxlock --saver).
 *
 * The slynx ones are slynxsaver --window-id ID --mode KIND (it reads the rest itself); a command runs
 * through sh -c with the window in XSCREENSAVER_WINDOW, as XScreenSaver hands it to its hacks.
 * Whatever it does there is its business: no checks, nothing said when it doesn't work. Run
 * with sx_run_async: a process group of its own, so ending it ends whatever it started too. */
#define _GNU_SOURCE
#include "slynx.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>

pid_t sx_saver_start(SxApp *app, Window win)
{
    char id[32], kind[16], cmd[2048], envw[64];
    const char *v = sx_setting_get("saver", "kind");
    snprintf(kind, sizeof kind, "%s", v && *v ? v : "clock");
    v = sx_setting_get("saver", "command");
    snprintf(cmd, sizeof cmd, "%s", v ? v : "");
    snprintf(id, sizeof id, "0x%lx", (unsigned long) win);
    pid_t pid;
    if (!strcmp(kind, "command")) {
        if (!*cmd)
            return 0;
        snprintf(envw, sizeof envw, "XSCREENSAVER_WINDOW=%s", id);
        char *argv[] = { "env", envw, "/bin/sh", "-c", cmd, NULL };
        pid = sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, NULL, NULL);
    } else {
        char *argv[] = { "slynxsaver", "--window-id", id, "--mode", kind, NULL };
        pid = sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, NULL, NULL);
    }
    return pid > 0 ? pid : 0;
}

void sx_saver_stop(pid_t pid)
{
    if (pid > 0)
        kill(-pid, SIGTERM);                    /* it and whatever it started; sx_run_async reaps it */
}
