/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper framecap on|off: slynxcap, the frame rate limit's Xorg module, loaded by Xorg or
 * not (slynxsys → System → Frame rate limit). Xorg reads it when it starts, so it counts from the
 * next login.
 *
 *   on    /etc/X11/xorg.conf.d/50-slynxcap.conf written (Section "Module", Load "slynxcap")
 *   off   that file away
 *
 * Only our own file is touched (its first line, as apps/framecap/50-slynxcap.conf has it): a file of
 * that name that isn't ours, or a link, stays as it is and the job says so. */
#include "roothelper.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CONF_DIR "/etc/X11/xorg.conf.d"
#define CONF CONF_DIR "/50-slynxcap.conf"
#define MARK "# slynx: the frame rate limit"

static const char TEXT[] =
    MARK " (slynxsys → System → Frame rate limit switches it; the limit itself:\n"
    "# Appearance → Screen). It only acts on windows slynx-wm gives a budget. Switched off there, this\n"
    "# file goes and Xorg leaves the module out from the next login on.\n"
    "Section \"Module\"\n"
    "    Load \"slynxcap\"\n"
    "EndSection\n";

/* 1 ours, 0 none there, -1 someone else's (or a link, or unreadable) */
static int whose(void)
{
    struct stat st;
    if (lstat(CONF, &st) != 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode))
        return -1;
    FILE *f = fopen(CONF, "r");
    if (!f)
        return -1;
    char l[256] = "";
    int ours = fgets(l, sizeof l, f) && !strncmp(l, MARK, strlen(MARK));
    fclose(f);
    return ours ? 1 : -1;
}

int framecap(int argc, char **argv)
{
    if (argc != 3 || (strcmp(argv[2], "on") && strcmp(argv[2], "off"))) {
        fprintf(stderr, "use: slynx-roothelper framecap on|off\n");
        return 2;
    }
    int on = !strcmp(argv[2], "on"), w = whose();
    if (w < 0) {
        fprintf(stderr, "slynx-roothelper: %s isn't slynx's; left alone\n", CONF);
        return 3;
    }
    if (on) {
        mkdir(CONF_DIR, 0755);
        if (!rh_put(CONF, TEXT, 0644)) {
            fprintf(stderr, "slynx-roothelper: couldn't write %s\n", CONF);
            return 1;
        }
    } else if (w == 1 && unlink(CONF) != 0) {
        fprintf(stderr, "slynx-roothelper: couldn't remove %s\n", CONF);
        return 1;
    }
    printf("frame rate limit module: %s from the next login\n", on ? "on" : "off");
    return 0;
}
