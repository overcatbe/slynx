/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Other desktops keep their own look. The bridges write into files every desktop reads; this takes it
 * out again when the slynx session ends (slynxsys --leave, from slynx-session), unless the setting
 * "slynx's colours in other desktops too" is on (~/.config/slynx/session: everywhere = yes).
 *
 *   gtk.css (3.0, 4.0)     our block goes
 *   50-slynx.conf          goes
 *   kdeglobals             our groups and keys go and what was there comes back: the whole file as it was
 *                          lies in ~/.local/state/slynx/theirs while ours is in it. Nothing else in it was
 *                          changed meanwhile: that copy, byte for byte; else only its colours and fonts
 *
 * No logout (a crash, the power): /etc/xdg/autostart/slynx-leave.desktop runs the same when another
 * desktop starts. Nothing of ours there: nothing happens. No X is needed for any of it.
 *
 * Which kdeglobals is ours says "slynx=session" in its [General]: the colour scheme "slynx" can be
 * chosen in KDE's own settings too, that one is theirs. Before 2026-12 there was no such line:
 * ColorScheme=slynx is ours then, as long as theirs/ was never made. */
#define _GNU_SOURCE
#include "bridges.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- files ---- */
char *bridge_read(const char *path)
{
    FILE *f = fopen(path, "re");
    char *s = NULL;
    size_t n = 0;
    if (!f)
        return NULL;
    if (getdelim(&s, &n, 0, f) < 0 && s)
        *s = 0;
    fclose(f);
    return s ? s : strdup("");
}

/* whole or not at all; a link stays a link (its file is written), the file keeps its mode. "" with gone:
 * the file goes */
int bridge_write(const char *path, const char *text, int gone)
{
    char real[PATH_MAX], tmp[PATH_MAX + 8];
    if (!realpath(path, real))
        snprintf(real, sizeof real, "%s", path);
    struct stat st;
    if (gone && !text[strspn(text, " \t\r\n")] && lstat(path, &st) == 0 && !S_ISLNK(st.st_mode))
        return unlink(path) == 0 || errno == ENOENT;
    int had = stat(real, &st) == 0;
    snprintf(tmp, sizeof tmp, "%s.new", real);
    FILE *f = fopen(tmp, "we");
    if (!f)
        return 0;
    int ok = fputs(text, f) >= 0;
    if (had)
        ok = fchmod(fileno(f), st.st_mode & 07777) == 0 && ok;
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, real) == 0)
        return 1;
    unlink(tmp);
    return 0;
}

/* ---- kdeglobals: which of it is ours ---- */
static const char *const OWN_GROUPS[] = {
    "Colors:Window", "Colors:View", "Colors:Button", "Colors:Selection", "Colors:Tooltip", "Colors:Header",
    "Colors:Complementary", "Icons",
};
static const char *const OWN_KEYS[] = {      /* in [General] */
    "ColorScheme", "font", "fixed", "menuFont", "toolBarFont", "smallestReadableFont", "slynx",
};

static int own_group(const char *line)      /* "[Colors:View]", its "[Colors:View][Inactive]" too */
{
    for (size_t i = 0; i < sizeof OWN_GROUPS / sizeof OWN_GROUPS[0]; i++) {
        size_t n = strlen(OWN_GROUPS[i]);
        if (!strncmp(line + 1, OWN_GROUPS[i], n) && line[1 + n] == ']')
            return 1;
    }
    return 0;
}

static int own_key(const char *line)
{
    for (size_t i = 0; i < sizeof OWN_KEYS / sizeof OWN_KEYS[0]; i++) {
        size_t n = strlen(OWN_KEYS[i]);
        if (!strncmp(line, OWN_KEYS[i], n) && (line[n] == '=' || line[n] == '[' || line[n] == ' '))
            return 1;
    }
    return 0;
}

static int general(const char *line)
{
    return !strncmp(line, "[General]", 9);
}

/* the parts of a kdeglobals, each malloc'd: rest without what we own (one empty line between its groups,
 * an empty [General] left out), keys its own [General] lines, groups its own groups */
typedef struct {
    char *rest, *keys, *groups;
} Parts;

static void parts_free(Parts *p)
{
    free(p->rest);
    free(p->keys);
    free(p->groups);
}

static int split(const char *text, Parts *p)
{
    size_t n[3];
    memset(p, 0, sizeof *p);
    FILE *rest = open_memstream(&p->rest, &n[0]), *keys = open_memstream(&p->keys, &n[1]),
         *groups = open_memstream(&p->groups, &n[2]);
    if (!rest || !keys || !groups) {
        if (rest)
            fclose(rest);
        if (keys)
            fclose(keys);
        if (groups)
            fclose(groups);
        return 0;
    }
    int in_own = 0, in_general = 0, blank = 0, any = 0, head = 0;   /* head: [General] waits for a line */
    for (const char *l = text; *l;) {
        size_t len = strcspn(l, "\n");
        int empty = strspn(l, " \t\r") >= len;
        if (*l == '[') {
            in_own = own_group(l);
            in_general = general(l);
            head = in_general;
        }
        if (in_own) {
            if (!empty)
                fprintf(groups, "%s%.*s\n", *l == '[' ? "\n" : "", (int) len, l);
        } else if (empty)
            blank = 1;
        else if (in_general && own_key(l))
            fprintf(keys, "%.*s\n", (int) len, l);
        else if (!(in_general && *l == '[')) {
            if (any && (blank || head))
                fputc('\n', rest);
            if (head)
                fputs("[General]\n", rest);
            fprintf(rest, "%.*s\n", (int) len, l);
            blank = head = 0;
            any = 1;
        }
        l += len + (l[len] == '\n');
    }
    int bad = fclose(rest) != 0;
    bad |= fclose(keys) != 0;
    bad |= fclose(groups) != 0;
    if (bad)
        parts_free(p);
    return !bad;
}

/* a kdeglobals of these parts, malloc'd: keys first in [General] */
static char *join(const char *rest, const char *keys, const char *groups)
{
    char *out = NULL;
    size_t n;
    FILE *f = open_memstream(&out, &n);
    if (!f)
        return NULL;
    const char *g = general(rest) ? rest : strstr(rest, "\n[General]");
    if (g && *keys) {
        g += *g == '\n';
        g += strcspn(g, "\n");
        g += *g == '\n';
        fprintf(f, "%.*s%s%s", (int) (g - rest), rest, keys, g);
    } else if (*keys)
        fprintf(f, "%s%s[General]\n%s", rest, *rest ? "\n" : "", keys);
    else
        fputs(rest, f);
    if (*groups)
        fputs(*rest || *keys ? groups : groups + (*groups == '\n'), f);
    return fclose(f) == 0 ? out : NULL;
}

static void theirs_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_STATE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/theirs", x);
    else
        snprintf(out, n, "%s/.local/state/slynx/theirs", h ? h : "");
}

/* a line "key=value" in its [General]'s keys */
static int has_line(const char *keys, const char *line)
{
    size_t n = strlen(line);
    for (const char *l = keys; *l; l += strcspn(l, "\n"), l += *l == '\n')
        if (!strncmp(l, line, n) && (l[n] == '\n' || !l[n]))
            return 1;
    return 0;
}

static int is_ours(const Parts *p, const char *dir)
{
    return has_line(p->keys, "ColorScheme=slynx") && (has_line(p->keys, "slynx=session") || access(dir, F_OK) != 0);
}

int bridge_kdeglobals(const char *path, const char *keys, const char *groups)
{
    char dir[1100], copy[1200], with[2048];
    theirs_dir(dir, sizeof dir);
    snprintf(copy, sizeof copy, "%s/kdeglobals", dir);
    char *old = bridge_read(path);
    Parts p;
    if (!split(old ? old : "", &p)) {
        free(old);
        return 0;
    }
    int ok = 1;
    if (!is_ours(&p, dir)) {            /* theirs: kept before ours goes in (no file: no copy) */
        ok = sx_mkdirs(dir, 0700) == 0;
        if (old)
            ok = ok && bridge_write(copy, old, 0);
        else
            unlink(copy);
    } else
        sx_mkdirs(dir, 0700);
    snprintf(with, sizeof with, "slynx=session\n%s", keys);
    char *text = ok ? join(p.rest, with, groups) : NULL;
    ok = text && bridge_write(path, text, 0);
    free(text);
    parts_free(&p);
    free(old);
    return ok;
}

static void leave_kdeglobals(void)
{
    char path[1100], dir[1100], copy[1200];
    sx_config_path("kdeglobals", path, sizeof path);
    theirs_dir(dir, sizeof dir);
    snprintf(copy, sizeof copy, "%s/kdeglobals", dir);
    char *now = bridge_read(path), *was = bridge_read(copy), *text = NULL;
    Parts n, w = { 0 };
    if (!now || !split(now, &n)) {
        free(now);
        free(was);
        return;
    }
    if (is_ours(&n, dir)) {
        if (was && split(was, &w)) {
            text = !strcmp(w.rest, n.rest) ? strdup(was) : join(n.rest, w.keys, w.groups);
            parts_free(&w);
        } else if (!was)
            text = strdup(n.rest);
        if (text && bridge_write(path, text, 1)) {
            sx_mkdirs(dir, 0700);       /* from now on only slynx=session is ours */
            unlink(copy);
        }
    }
    free(text);
    parts_free(&n);
    free(now);
    free(was);
}

/* our block and the empty line before it out of a file */
static void leave_block(const char *rel)
{
    char path[1100];
    sx_config_path(rel, path, sizeof path);
    char *old = bridge_read(path);
    char *a = old ? strstr(old, BRIDGE_GTK_START) : NULL, *b = a ? strstr(a, BRIDGE_GTK_END) : NULL;
    if (a && b) {
        while (a > old && a[-1] != '\n')
            a--;
        b += strlen(BRIDGE_GTK_END);
        b += strcspn(b, "\n");
        b += *b == '\n';
        if (a - old >= 2 && a[-1] == '\n' && a[-2] == '\n')
            a--;
        memmove(a, b, strlen(b) + 1);
        bridge_write(path, old, 1);
    }
    free(old);
}

void bridge_leave(void)
{
    if (sx_setting_bool("session", "everywhere", 0))
        return;
    char path[1100];
    leave_block("gtk-3.0/gtk.css");
    leave_block("gtk-4.0/gtk.css");
    sx_config_path("fontconfig/conf.d/50-slynx.conf", path, sizeof path);
    unlink(path);
    leave_kdeglobals();
}
