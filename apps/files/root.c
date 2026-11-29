/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Open as root… (as millerX has it): a folder in a millerSX of root's, through pkexec and our
 * polkit rule (data/polkit/org.slynx.miller.policy: only this program, the administrator's
 * password every time, the display kept). On the right click on a folder, when we aren't root and
 * ~/.config/slynx/miller "use-pkexec" isn't off (slynxsys → Programs → millerSX).
 *
 * pkexec runs through sx_run_async, which hands back its exit code even though SIGCHLD is ignored
 * here: cancelled, not allowed, no policy, or the root window closed.
 * The root window says "root" in its title (main.c). */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef SLYNX_BINDIR
#define SLYNX_BINDIR "/usr/local/bin"
#endif

int root_offered(void)
{
    return geteuid() != 0 && sx_setting_bool("miller", "use-pkexec", 1);
}

static void finished(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out; (void) data;
    files_message(code == 0 ? _("The root window closed.")
                  : code == 126 ? _("Open as root: cancelled.")
                  : code == 127 ? _("Open as root: not allowed (or no polkit agent is running).")
                  : _("Open as root didn't work."));
}

void root_open(SxApp *app, const char *folder)
{
    char exe[PATH_MAX];
    snprintf(exe, sizeof exe, "%s/millersx", SLYNX_BINDIR);
    if (!sx_in_path("pkexec")) {
        files_message(_("Open as root needs polkit (pkexec), which isn't installed."));
        return;
    }
    if (access("/usr/share/polkit-1/actions/org.slynx.miller.policy", R_OK) != 0) {
        files_message(_("Open as root needs slynx's polkit rule (org.slynx.miller.policy): install slynx."));
        return;
    }
    if (access(exe, X_OK) != 0) {
        files_message(_("Open as root needs millerSX installed (meson install)."));
        return;
    }
    char *argv[] = { "pkexec", exe, (char *) folder, NULL };
    if (sx_run_async(app, argv, NULL, NULL, 0, finished, NULL) < 0)
        return;
    files_message(_("Asking for the administrator's password…"));
}
