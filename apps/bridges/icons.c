/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The icon bridge: slynx's icons, coloured, for GTK and Qt programs.
 *
 * slynx's SVGs say class="slynx-1" stop-color="currentColor": libslynx gives the classes the
 * theme's colours when it draws them, so they follow every theme at once. GTK and Qt read the SVG
 * as it is: currentColor without a colour is black. So, with the theme variable gtk-icons = on
 * (Appearance, beside the GTK theme), and only while slynx's own icons are in use, a copy with the
 * colours written in goes to ~/.local/share/icons/slynx-colors (about 4 MB), made again whenever the
 * theme is saved: written beside the old copy, then swapped in one step, so a program never sees
 * half of it. GTK (XSETTINGS) and Qt (kdeglobals) are told that name instead of slynx.
 * Switched off: the copy goes. The copy holds a file .slynx-made: only a folder with it is ever
 * removed. */
#define _GNU_SOURCE
#include "bridges.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define COPY "slynx-colors"
#define MARK ".slynx-made"

static void icons_base(char *out, size_t n)          /* ~/.local/share/icons (XDG_DATA_HOME) */
{
    const char *dh = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (dh && *dh == '/')
        snprintf(out, n, "%s/icons", dh);
    else
        snprintf(out, n, "%s/.local/share/icons", h ? h : "");
}

static int wanted(SxApp *a)
{
    const char *v = sx_theme_get("gtk-icons");
    return v && !strcmp(v, "on") && !strcmp(sx_icon_theme(a), "slynx");
}

/* where slynx's own theme is: the first of ~/.icons, ~/.local/share/icons, XDG_DATA_DIRS */
static int slynx_dir(char *out, size_t n)
{
    const char *h = getenv("HOME"), *dd = getenv("XDG_DATA_DIRS");
    char bases[16][600];
    int nb = 0;
    if (h)
        snprintf(bases[nb++], sizeof bases[0], "%s/.icons", h);
    icons_base(bases[nb++], sizeof bases[0]);
    char dirs[2048];
    snprintf(dirs, sizeof dirs, "%s", dd && *dd ? dd : "/usr/local/share:/usr/share");
    for (char *save, *p = strtok_r(dirs, ":", &save); p && nb < 16; p = strtok_r(NULL, ":", &save))
        snprintf(bases[nb++], sizeof bases[0], "%s/icons", p);
    for (int i = 0; i < nb; i++) {
        char idx[700];
        if ((size_t) snprintf(idx, sizeof idx, "%s/slynx/index.theme", bases[i]) >= sizeof idx)
            continue;
        if (access(idx, R_OK) == 0 && (size_t) snprintf(out, n, "%s/slynx", bases[i]) < n)
            return 1;
    }
    return 0;
}

static int rm_one(const char *p, const struct stat *st, int flag, struct FTW *ftw)
{
    (void) st, (void) flag, (void) ftw;
    return remove(p) == 0 || errno == ENOENT ? 0 : -1;
}

/* a folder this bridge made (its mark inside), and only such a one: gone */
static void remove_ours(const char *dir)
{
    char mark[1100];
    if ((size_t) snprintf(mark, sizeof mark, "%s/" MARK, dir) >= sizeof mark || access(mark, F_OK) != 0)
        return;
    nftw(dir, rm_one, 16, FTW_DEPTH | FTW_PHYS);
}

/* the colour for an element's class (the classes libslynx's icon style sheet knows) */
typedef struct {
    char c1[8], c2[8], c3[8], fg[8], bg[8], accent[8], danger[8], ok[8];
} Colours;

static const char *colour_for(const Colours *c, const char *tag, size_t n)
{
    const char *cl = memmem(tag, n, "class=\"", 7);
    if (!cl)
        return NULL;
    cl += 7;
    const char *end = memchr(cl, '"', n - (size_t) (cl - tag));
    if (!end)
        return NULL;
    static const struct { const char *name; size_t off; } K[] = {
        { "slynx-1", offsetof(Colours, c1) }, { "slynx-2", offsetof(Colours, c2) }, { "slynx-3", offsetof(Colours, c3) },
        { "slynx-fg", offsetof(Colours, fg) }, { "slynx-bg", offsetof(Colours, bg) },
        { "slynx-accent", offsetof(Colours, accent) }, { "slynx-danger", offsetof(Colours, danger) },
        { "slynx-ok", offsetof(Colours, ok) },
    };
    for (const char *w = cl; w < end;) {        /* each class in it */
        while (w < end && *w == ' ')
            w++;
        const char *we = w;
        while (we < end && *we != ' ')
            we++;
        for (size_t k = 0; k < sizeof K / sizeof K[0]; k++)
            if ((size_t) (we - w) == strlen(K[k].name) && !strncmp(w, K[k].name, (size_t) (we - w)))
                return (const char *) c + K[k].off;
        w = we;
    }
    return NULL;
}

/* an SVG with its currentColor written as the colour of its element's class */
static char *coloured(const char *svg, size_t n, const Colours *c, size_t *out_n)
{
    size_t cap = n + n / 4 + 64, o = 0;
    char *out = malloc(cap);
    if (!out)
        return NULL;
    for (size_t i = 0; i < n;) {
        const char *lt = memchr(svg + i, '<', n - i);
        size_t stop = lt ? (size_t) (lt - svg) : n;
        if (o + (stop - i) + 1 > cap) {
            char *m = realloc(out, cap = cap * 2 + (stop - i));
            if (!m) {
                free(out);
                return NULL;
            }
            out = m;
        }
        memcpy(out + o, svg + i, stop - i);         /* the text between tags, as it is */
        o += stop - i;
        if (!lt)
            break;
        const char *gt = memchr(lt, '>', n - stop);
        size_t tn = gt ? (size_t) (gt - lt) + 1 : n - stop;
        const char *col = memmem(lt, tn, "currentColor", 12) ? colour_for(c, lt, tn) : NULL;
        for (size_t k = 0; k < tn;) {               /* the tag: each currentColor in it the class's colour */
            if (o + 16 > cap) {
                char *m = realloc(out, cap *= 2);
                if (!m) {
                    free(out);
                    return NULL;
                }
                out = m;
            }
            if (col && k + 12 <= tn && !memcmp(lt + k, "currentColor", 12)) {
                memcpy(out + o, col, 7);
                o += 7, k += 12;
            } else
                out[o++] = lt[k++];
        }
        i = stop + tn;
    }
    *out_n = o;
    return out;
}

static char *read_file(const char *p, size_t *n)
{
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size > (4 << 20)) {
        close(fd);
        return NULL;
    }
    char *b = malloc((size_t) st.st_size + 1);
    ssize_t r = b ? read(fd, b, (size_t) st.st_size) : -1;
    close(fd);
    if (r < 0) {
        free(b);
        return NULL;
    }
    *n = (size_t) r;
    return b;
}

static int write_file(const char *p, const char *b, size_t n)
{
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0)
        return 0;
    int ok = write(fd, b, n) == (ssize_t) n;
    return close(fd) == 0 && ok;
}

/* the theme's index.theme, named slynx-colors */
static int copy_index(const char *src, const char *dst)
{
    char p[1100], q[1100];
    size_t n;
    snprintf(p, sizeof p, "%s/index.theme", src);
    snprintf(q, sizeof q, "%s/index.theme", dst);
    char *t = read_file(p, &n);
    if (!t)
        return 0;
    FILE *f = fopen(q, "we");
    if (!f) {
        free(t);
        return 0;
    }
    t[n] = 0;
    for (char *line = t, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        if (!strncmp(line, "Name=", 5))
            fputs("Name=" COPY "\n", f);
        else if (!strncmp(line, "Comment=", 8))
            fputs("Comment=slynx's icons in the theme's colours, for GTK and Qt programs (made by slynx: "
                  "Appearance, Render slynx icons for GTK)\n", f);
        else
            fprintf(f, "%s\n", line);
    }
    free(t);
    return fclose(f) == 0;
}

/* every SVG of the folders inside src (scalable/apps …): coloured into dst */
static int copy_tree(const char *src, const char *dst, const Colours *c, int depth)
{
    DIR *d = opendir(src);
    if (!d)
        return 0;
    int ok = 1;
    struct dirent *e;
    while (ok && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char s[1100], t[1100];
        if ((size_t) snprintf(s, sizeof s, "%s/%s", src, e->d_name) >= sizeof s ||
            (size_t) snprintf(t, sizeof t, "%s/%s", dst, e->d_name) >= sizeof t)
            continue;
        struct stat st;
        if (stat(s, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 3)
                ok = (mkdir(t, 0755) == 0 || errno == EEXIST) && copy_tree(s, t, c, depth + 1);
            continue;
        }
        size_t l = strlen(e->d_name);
        if (!S_ISREG(st.st_mode) || l < 5 || strcmp(e->d_name + l - 4, ".svg"))
            continue;
        size_t n, on;
        char *svg = read_file(s, &n);
        if (!svg)
            continue;
        char *out = coloured(svg, n, c, &on);
        ok = out && write_file(t, out, on);
        free(out);
        free(svg);
    }
    closedir(d);
    return ok;
}

int bridge_icons(SxApp *a)
{
    char base[900], fin[1000], tmp[1000], old[1000];
    icons_base(base, sizeof base);
    snprintf(fin, sizeof fin, "%s/" COPY, base);
    snprintf(tmp, sizeof tmp, "%s/." COPY "-new", base);
    snprintf(old, sizeof old, "%s/." COPY "-old", base);
    remove_ours(tmp);                       /* left over from a write that was cut short */
    remove_ours(old);
    if (!wanted(a)) {
        remove_ours(fin);                   /* off: the 4 MB go */
        return 1;
    }
    char src[700];
    if (!slynx_dir(src, sizeof src))
        return 0;
    Colours c;
    SxTheme *t = &a->theme;
    char h[3][8];
    sx_theme_harmony(h);
    memcpy(c.c3, h[2], 8);
    sx_icon_colors(a, h);                   /* 1 → 2: as libslynx draws them */
    memcpy(c.c1, h[0], 8), memcpy(c.c2, h[1], 8);
    sx_color_hex(&t->fg, c.fg), sx_color_hex(&t->bg, c.bg), sx_color_hex(&t->accent, c.accent);
    sx_color_hex(&t->danger, c.danger), sx_color_hex(&t->ok, c.ok);
    if (sx_mkdirs(tmp, 0755) != 0)
        return 0;
    char mark[1100];
    snprintf(mark, sizeof mark, "%s/" MARK, tmp);
    if (!write_file(mark, "", 0) || !copy_index(src, tmp) || !copy_tree(src, tmp, &c, 0)) {
        remove_ours(tmp);
        return 0;
    }
    struct stat st;
    if (stat(fin, &st) == 0) {              /* the old one aside, the new one in its place, the old one gone */
        char fmark[1100];
        snprintf(fmark, sizeof fmark, "%s/" MARK, fin);
        if (access(fmark, F_OK) != 0 || rename(fin, old) != 0) {    /* not ours: never touched */
            remove_ours(tmp);
            return 0;
        }
    }
    int ok = rename(tmp, fin) == 0;
    remove_ours(old);
    if (!ok)
        remove_ours(tmp);
    return ok;
}

const char *bridge_icon_theme(SxApp *a)
{
    if (wanted(a)) {
        char base[900], idx[1000];
        icons_base(base, sizeof base);
        snprintf(idx, sizeof idx, "%s/" COPY "/index.theme", base);
        if (access(idx, R_OK) == 0)
            return COPY;
    }
    return sx_icon_theme(a);
}
