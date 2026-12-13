/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper xkb-layout put|remove NAME: your own keyboard layout in X's own folder
 * (/usr/share/X11/xkb/symbols), where setxkbmap finds it (slynxsys → Input: Save, Delete). X looks
 * nowhere else, so a layout only in ~/.config/xkb is listed but never loaded.
 *
 *   put NAME      the layout's text on stdin (at most 256 KB, an xkb_symbols in it) written as
 *                 NAME, our line on top ("// slynx: your own layout")
 *   remove NAME   that file away
 *
 * Only slynx's own files are touched: a name X's list knows (us, de, rs …) is refused, and so is a
 * file already there without our line on top (X's own, apl, pc, level3 …, or one put there by hand),
 * a link or anything that isn't a plain file. Names: small letters, digits, _ and -. */
#include "roothelper.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SYMBOLS "/usr/share/X11/xkb/symbols"
#define LIST "/usr/share/X11/xkb/rules/evdev.lst"
#define MARK "// slynx: your own layout"
#define MAX_TEXT (256 * 1024)

static int valid_name(const char *s)
{
    if (!*s || strlen(s) > 31 || s[0] == '-')
        return 0;
    for (const char *p = s; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-'))
            return 0;
    return 1;
}

/* a layout X's own list names ("! layout" in evdev.lst) */
static int xs_own(const char *name)
{
    FILE *f = fopen(LIST, "r");
    if (!f)
        return 1;                       /* can't tell: refused, to be safe */
    char line[512], a[64];
    int in = 0, found = 0;
    while (!found && fgets(line, sizeof line, f)) {
        if (line[0] == '!') {
            char sec[32] = "";
            sscanf(line, "! %31s", sec);
            in = !strcmp(sec, "layout");
        } else if (in && sscanf(line, " %63s", a) == 1 && !strcmp(a, name))
            found = 1;
    }
    fclose(f);
    return found;
}

/* 1 ours, 0 none there, -1 someone else's (or a link, or unreadable) */
static int whose(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode))
        return -1;
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    char l[256] = "";
    int ours = fgets(l, sizeof l, f) && !strncmp(l, MARK, strlen(MARK));
    fclose(f);
    return ours ? 1 : -1;
}

int xkb_layout(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[2], "put") && strcmp(argv[2], "remove"))) {
        fprintf(stderr, "use: slynx-roothelper xkb-layout put|remove NAME (put: the text on stdin)\n");
        return 2;
    }
    const char *name = argv[3];
    if (!valid_name(name)) {
        fprintf(stderr, "slynx-roothelper: not a layout name (small letters, digits, _ and -)\n");
        return 2;
    }
    if (xs_own(name)) {
        fprintf(stderr, "slynx-roothelper: %s is one of X's own layouts; pick another name\n", name);
        return 3;
    }
    char path[256];
    snprintf(path, sizeof path, SYMBOLS "/%s", name);
    int w = whose(path);
    if (w < 0) {
        fprintf(stderr, "slynx-roothelper: %s is already in X's folder and isn't slynx's; left alone\n", name);
        return 3;
    }
    if (!strcmp(argv[2], "remove")) {
        if (w == 1 && unlink(path) != 0) {
            fprintf(stderr, "slynx-roothelper: couldn't remove %s\n", path);
            return 1;
        }
        printf("%s removed from X's folder\n", name);
        return 0;
    }
    /* the text: from stdin, whole, not too big, a layout */
    char *text = malloc(MAX_TEXT + 1);
    if (!text)
        return 1;
    size_t n = fread(text, 1, MAX_TEXT + 1, stdin);
    if (n > MAX_TEXT) {
        fprintf(stderr, "slynx-roothelper: that's too big for a layout\n");
        free(text);
        return 2;
    }
    text[n] = 0;
    if (strlen(text) != n || !strstr(text, "xkb_symbols")) {
        fprintf(stderr, "slynx-roothelper: that isn't a layout (no xkb_symbols in it)\n");
        free(text);
        return 2;
    }
    /* our line on top, once: what makes it ours for the next Save or Delete */
    size_t ml = strlen(MARK);
    int has = !strncmp(text, MARK, ml);
    char *all = malloc(n + ml + 3);
    if (!all) {
        free(text);
        return 1;
    }
    snprintf(all, n + ml + 3, "%s%s%s%s", has ? "" : MARK, has ? "" : "\n", text,
             n && text[n - 1] == '\n' ? "" : "\n");
    free(text);
    int ok = rh_put(path, all, 0644);
    free(all);
    if (!ok) {
        fprintf(stderr, "slynx-roothelper: couldn't write %s\n", path);
        return 1;
    }
    printf("%s saved in X's folder\n", name);
    return 0;
}
