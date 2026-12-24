/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Keyboard layouts.
 *
 *   X's own        /usr/share/X11/xkb/rules/evdev.lst: "! layout" (name, description) and
 *                  "! variant" ("  name   layout: description")
 *   yours          a symbols file (xkb_symbols "basic" { … }, more sections are its variants) in
 *                  X's own folder, /usr/share/X11/xkb/symbols, with our line on top ("// slynx:
 *                  your own layout"): setxkbmap looks nowhere else. Saved and deleted there through
 *                  slynx-roothelper (root's password). A file only in ~/.config/xkb/symbols (made by
 *                  hand, or before) is listed too, as not in X's folder yet: open it and Save.
 *                  Also a file in X's folder that the list doesn't name (apl, one put there by
 *                  hand): listed as X's.
 *
 * They are set with the plain setxkbmap -layout NAME (../input.c). */
#define _GNU_SOURCE
#include "xkb.h"
#include "slynx.h"
#include <dirent.h>
#include <fcntl.h>                      /* AT_FDCWD, for statx */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define XKB_DIR "/usr/share/X11/xkb"
#define XKB_MARK "// slynx: your own layout"   /* slynx-roothelper puts it on top: ours */
#define LIST XKB_DIR "/rules/evdev.lst"

const char *const XKB_SWITCH[] = { "", "grp:win_space_toggle", "grp:ctrl_shift_toggle", "grp:alt_shift_toggle",
                                   "grp:caps_toggle", "grp:menu_toggle", "grp:rctrl_toggle", "grp:toggle" };
const char *const XKB_SWITCH_NAMES[] = { N_("none"), N_("Win + Space"), N_("Ctrl + Shift"), N_("Alt + Shift"), N_("Caps Lock"),
                                         N_("Menu key"), N_("Right Ctrl"), N_("Right Alt") };
const int XKB_N_SWITCH = (int) (sizeof XKB_SWITCH / sizeof XKB_SWITCH[0]);

const char *xkb_user_dir(void)
{
    static char d[1024];
    sx_config_path("xkb", d, sizeof d);
    return d;
}

/* the lines of one section of evdev.lst: "  name   rest" */
static int section(const char *name, char names[][48], char rests[][128], int max)
{
    FILE *f = fopen(LIST, "r");
    if (!f)
        return 0;
    char line[512];
    int in = 0, n = 0;
    while (fgets(line, sizeof line, f) && n < max) {
        if (line[0] == '!') {
            char sec[32] = "";
            sscanf(line, "! %31s", sec);
            in = !strcmp(sec, name);
            continue;
        }
        if (!in)
            continue;
        char a[48];
        int used = 0;
        if (sscanf(line, " %47s %n", a, &used) != 1)
            continue;
        char *rest = line + used;
        rest[strcspn(rest, "\n")] = 0;
        snprintf(names[n], 48, "%s", a);
        snprintf(rests[n], 128, "%s", rest);
        n++;
    }
    fclose(f);
    return n;
}

static int listed(char names[][48], int n, const char *name)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(names[i], name))
            return 1;
    return 0;
}

/* in X's folder: there at all, and ours (our line on top) */
static int in_x(const char *name)
{
    char p[600];
    snprintf(p, sizeof p, XKB_DIR "/symbols/%s", name);
    return access(p, R_OK) == 0;
}

int xkb_ours(const char *name)
{
    char p[600], l[128] = "";
    snprintf(p, sizeof p, XKB_DIR "/symbols/%s", name);
    FILE *f = fopen(p, "r");
    int ours = f && fgets(l, sizeof l, f) && !strncmp(l, XKB_MARK, strlen(XKB_MARK));
    if (f)
        fclose(f);
    return ours;
}

int xkb_pending(const char *name)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/symbols/%s", xkb_user_dir(), name);
    return access(p, R_OK) == 0 && !in_x(name);
}

static int by_desc(const void *a, const void *b)
{
    const XkbLayout *x = a, *y = b;
    if (x->own != y->own)
        return y->own - x->own;         /* yours first */
    return strcasecmp(x->desc, y->desc);
}

static void add_own_from(const char *dir, char names[][48], int n_listed, XkbLayout *out, int *n, int max)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) && *n < max) {
        if (e->d_name[0] == '.' || e->d_type == DT_DIR || listed(names, n_listed, e->d_name) || in_x(e->d_name))
            continue;                   /* in X's folder: that copy is the one (listed with X's folder) */
        int dup = 0;
        for (int i = 0; i < *n; i++)
            dup |= !strcmp(out[i].name, e->d_name);
        if (dup)
            continue;
        snprintf(out[*n].name, sizeof out[0].name, "%.31s", e->d_name);
        snprintf(out[*n].desc, sizeof out[0].desc, "%.80s", e->d_name);       /* the file's name, as it is */
        out[*n].own = 1;
        out[*n].pending = 1;
        (*n)++;
    }
    closedir(d);
}

int xkb_layouts(XkbLayout *out, int max)
{
    memset(out, 0, sizeof *out * (size_t) max);
    static char names[XKB_MAX_LAYOUTS][48], rests[XKB_MAX_LAYOUTS][128];
    int listed_n = section("layout", names, rests, XKB_MAX_LAYOUTS), n = 0;
    char user[1100];
    snprintf(user, sizeof user, "%s/symbols", xkb_user_dir());
    add_own_from(user, names, listed_n, out, &n, max);
    /* X's symbols folder has many files that aren't layouts (pc, inet, level3 …): only ones that
     * say what their group is called count as a layout */
    DIR *d = opendir(XKB_DIR "/symbols");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && n < max) {
            if (e->d_name[0] == '.' || e->d_type == DT_DIR || listed(names, listed_n, e->d_name))
                continue;
            char p[600], line[256];
            snprintf(p, sizeof p, XKB_DIR "/symbols/%s", e->d_name);
            FILE *f = fopen(p, "r");
            int named = 0;
            while (f && !named && fgets(line, sizeof line, f))
                named = strstr(line, "name[Group1]") != NULL;
            if (f)
                fclose(f);
            int dup = 0;
            for (int i = 0; i < n; i++)
                dup |= !strcmp(out[i].name, e->d_name);
            if (!named || dup)
                continue;
            /* a layout file X's list doesn't name: yours with our line on top, else listed by its
             * name as X's (apl, or one put there by hand) */
            snprintf(out[n].name, sizeof out[0].name, "%.31s", e->d_name);
            snprintf(out[n].desc, sizeof out[0].desc, "%.80s", e->d_name);
            out[n].own = xkb_ours(e->d_name);
            n++;
        }
        closedir(d);
    }
    for (int i = 0; i < listed_n && n < max; i++) {
        snprintf(out[n].name, sizeof out[0].name, "%.31s", names[i]);
        snprintf(out[n].desc, sizeof out[0].desc, "%.95s", rests[i]);
        out[n].own = 0;
        n++;
    }
    /* your own: every part of the file its own entry, "my_keyboard game", as you'd call them */
    int own_n = n;
    for (int i = 0; i < own_n && n < max; i++) {
        if (!out[i].own)
            continue;
        XkbVariant v[XKB_MAX_VARIANTS];
        int nv = xkb_variants(out[i].name, v, XKB_MAX_VARIANTS);
        for (int k = 1; k < nv && n < max; k++) {          /* [0] is the main one */
            out[n] = out[i];
            snprintf(out[n].variant, sizeof out[n].variant, "%s", v[k].name);
            snprintf(out[n].desc, sizeof out[n].desc, "%.40s %.40s", out[i].name, v[k].name);
            n++;
        }
    }
    qsort(out, (size_t) n, sizeof *out, by_desc);
    return n;
}

/* the sections of a symbols file: xkb_symbols "name" */
static int file_variants(const char *path, XkbVariant *out, int n, int max)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return n;
    char line[512];
    while (fgets(line, sizeof line, f) && n < max) {
        char *s = strstr(line, "xkb_symbols \"");
        if (!s || (strstr(line, "//") && strstr(line, "//") < s))
            continue;
        s += 13;
        char *end = strchr(s, '"');
        if (!end)
            continue;
        *end = 0;
        if (!strcmp(s, "basic") || strstr(line, "default"))
            continue;                   /* the layout itself: "" */
        snprintf(out[n].name, sizeof out[0].name, "%s", s);
        snprintf(out[n].desc, sizeof out[0].desc, "%s", s);
        n++;
    }
    fclose(f);
    return n;
}

int xkb_variants(const char *layout, XkbVariant *out, int max)
{
    int n = 0;
    snprintf(out[n].name, sizeof out[0].name, "%s", "");
    snprintf(out[n].desc, sizeof out[0].desc, "%s", N_("as it is"));
    n++;
    char user[1100];
    snprintf(user, sizeof user, "%s/symbols/%s", xkb_user_dir(), layout);
    if (xkb_pending(layout))            /* yours, only in ~/.config/xkb so far: its sections */
        return file_variants(user, out, n, max);
    static char names[1200][48], rests[1200][128];
    static int k = -1;                  /* X's list, read once: it doesn't change under us */
    if (k < 0)
        k = section("variant", names, rests, 1200);
    for (int i = 0; i < k && n < max; i++) {
        size_t l = strlen(layout);
        if (strncmp(rests[i], layout, l) || rests[i][l] != ':')
            continue;
        const char *d = rests[i] + l + 1;
        while (*d == ' ')
            d++;
        snprintf(out[n].name, sizeof out[0].name, "%.31s", names[i]);
        snprintf(out[n].desc, sizeof out[0].desc, "%s", d);
        n++;
    }
    if (n == 1) {                       /* not in the list: a file of yours in X's folder */
        char p[600];
        snprintf(p, sizeof p, XKB_DIR "/symbols/%s", layout);
        n = file_variants(p, out, n, max);
    }
    return n;
}

int xkb_exists(const char *name)
{
    if (!xkb_valid_name(name))
        return 0;
    return in_x(name);                  /* what setxkbmap can load: X's folder only */
}

/* ---- your own layouts ---- */
static void own_path(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s/symbols/%s", xkb_user_dir(), name);
}

/* in the order they were made (a new one last), not by name; a file system that doesn't keep
 * when a file was made: when it was last changed */
static long long made_at(const char *dir, const char *name)
{
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    struct statx sx;
    if (statx(AT_FDCWD, p, 0, STATX_BTIME | STATX_MTIME, &sx) == 0) {
        struct statx_timestamp t = (sx.stx_mask & STATX_BTIME) ? sx.stx_btime : sx.stx_mtime;
        return (long long) t.tv_sec * 1000000000LL + t.tv_nsec;
    }
    return 0;
}

/* yours: ours in X's folder, then the ones only in ~/.config/xkb (not in X's folder yet) */
static int own_add(const char *dir, int x, char names[][32], long long *when, int n, int max)
{
    DIR *d = opendir(dir);
    if (!d)
        return n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max && n < 64) {
        if (e->d_name[0] == '.' || !xkb_valid_name(e->d_name) || (x ? !xkb_ours(e->d_name) : in_x(e->d_name)))
            continue;
        int dup = 0;
        for (int i = 0; i < n; i++)
            dup |= !strcmp(names[i], e->d_name);
        if (dup)
            continue;
        snprintf(names[n], 32, "%.31s", e->d_name);
        when[n] = made_at(dir, e->d_name);
        n++;
    }
    closedir(d);
    return n;
}

int xkb_own(char names[][32], int max)
{
    char dir[1100];
    long long when[64];
    int n = own_add(XKB_DIR "/symbols", 1, names, when, 0, max);
    snprintf(dir, sizeof dir, "%s/symbols", xkb_user_dir());
    n = own_add(dir, 0, names, when, n, max);
    for (int i = 1; i < n; i++)         /* a handful: insertion sort, oldest first, then by name */
        for (int k = i; k > 0 && (when[k] < when[k - 1] || (when[k] == when[k - 1] && strcmp(names[k], names[k - 1]) < 0)); k--) {
            char t[32];
            long long w = when[k];
            memcpy(t, names[k], 32), memcpy(names[k], names[k - 1], 32), memcpy(names[k - 1], t, 32);
            when[k] = when[k - 1], when[k - 1] = w;
        }
    return n;
}

int xkb_valid_name(const char *s)
{
    if (!*s || strlen(s) > 31)
        return 0;
    for (const char *p = s; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-'))
            return 0;
    return 1;
}

char *xkb_read(const char *name)
{
    char path[1200];
    if (!xkb_valid_name(name))
        return NULL;
    if (in_x(name))                     /* X's copy is the one in use */
        snprintf(path, sizeof path, XKB_DIR "/symbols/%s", name);
    else
        own_path(name, path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 1 << 20) {
        fclose(f);
        return NULL;
    }
    char *t = malloc((size_t) n + 1);
    size_t got = fread(t, 1, (size_t) n, f);
    t[got] = 0;
    fclose(f);
    return t;
}

char *xkb_new_text(const char *name, const char *base, char *msg, int len)
{
    if (!xkb_valid_name(name)) {
        snprintf(msg, (size_t) len, "%s", _("A name of small letters, digits, _ and - (it's the file's name)."));
        return NULL;
    }
    char path[1200];
    own_path(name, path, sizeof path);
    if (access(path, F_OK) == 0 || xkb_exists(name)) {
        snprintf(msg, (size_t) len, _("There is a layout called %s already."), name);
        return NULL;
    }
    char text[2000];
    snprintf(text, sizeof text,
             "// %s: your own keyboard layout (slynxsys, Desktop -> Input).\n"
             "// It starts with every key of \"%s\"; a line below changes one key.\n"
             "// A key: key <NAME> { [ plain, with Shift, with AltGr, with AltGr+Shift ] };\n"
             "// The names: <AE01>..<AE12> the number row, <AD01>..<AD12> the row with Q,\n"
             "// <AC01>..<AC11> the one with A, <AB01>..<AB10> the one with Z.\n"
             "// Symbols: a, Z, adiaeresis (ä), EuroSign, ssharp (ß), ... (xkb's keysym names).\n"
             "\n"
             "default partial alphanumeric_keys\n"
             "xkb_symbols \"basic\" {\n"
             "    include \"%s\"\n"
             "    name[Group1] = \"%s\";\n"
             "    include \"level3(ralt_switch)\"     // Right Alt is AltGr\n"
             "\n"
             "    // for example: AltGr+e gives the euro sign\n"
             "    // key <AD03> { [ e, E, EuroSign, cent ] };\n"
             "};\n", name, base, base, name);
    *msg = 0;
    return strdup(text);             /* not saved yet: the editor's Save puts it into X's folder */
}

/* one only in ~/.config/xkb (not in X's folder): its file there away; X's copies go through
 * slynx-roothelper (xkbdlg.c) */
int xkb_remove(const char *name)
{
    char path[1200];
    own_path(name, path, sizeof path);
    return xkb_valid_name(name) && unlink(path) == 0;
}

/* the text in a folder of its own (as the layout name), compiled the way slynx sets it */
int xkb_check(const char *name, const char *text, char *msg, int len)
{
    if (!xkb_valid_name(name)) {
        snprintf(msg, (size_t) len, "%s", _("Not a layout name."));
        return 0;
    }
    char dir[] = "/tmp/slynx-xkb-XXXXXX";
    if (!mkdtemp(dir)) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't check it (no temporary folder)."));
        return 0;
    }
    char sym[300], file[400], out[400];
    snprintf(sym, sizeof sym, "%s/symbols", dir);
    mkdir(sym, 0700);
    snprintf(file, sizeof file, "%s/%s", sym, name);
    snprintf(out, sizeof out, "%s/said", dir);
    FILE *f = fopen(file, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
    char cmd[2000];
    char qd[600], qn[300], qo[600];
    sx_sh_quote(dir, qd, sizeof qd), sx_sh_quote(name, qn, sizeof qn), sx_sh_quote(out, qo, sizeof qo);
    if (!sx_fits(cmd, "setxkbmap -I%s -layout %s -print 2>%s | xkbcomp -w 1 -I%s -xkm - -o %s/x.xkm 2>>%s",
                 qd, qn, qo, qd, qd, qo)) {  /* a cut command would run something else */
        snprintf(msg, len, "%s", _("The layout's folder has too long a path to check it."));
        unlink(file), rmdir(sym), rmdir(dir);
        return 0;
    }
    int st = system(cmd);
    char said[1024] = "";
    f = fopen(out, "r");
    if (f) {
        size_t got = fread(said, 1, sizeof said - 1, f);
        said[got] = 0;
        fclose(f);
    }
    char xkm[400];
    snprintf(xkm, sizeof xkm, "%s/x.xkm", dir);
    /* xkbcomp writes a keymap even when it abandoned the layout (it falls back): what it says
     * counts, an "error" anywhere means X wouldn't take it as it is */
    int ok = st == 0 && access(xkm, F_OK) == 0 && !strcasestr(said, "error");
    unlink(xkm), unlink(out), unlink(file), rmdir(sym), rmdir(dir);
    if (ok) {
        snprintf(msg, (size_t) len, "%s", _("Fine: X takes it."));
        return 1;
    }
    /* the first line that says what's wrong (with its line number) */
    char *line = strstr(said, "rror");
    if (line) {
        while (line > said && line[-1] != '\n')
            line--;
        line[strcspn(line, "\n")] = 0;
    }
    snprintf(msg, (size_t) len, _("X doesn't take it: %.400s"), line ? line : *said ? said : _("xkbcomp failed"));
    return 0;
}
