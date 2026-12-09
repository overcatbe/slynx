/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What every bridge needs: a colour as #rrggbb, a fontconfig name the way GTK and Qt write fonts,
 * a config file path, and our own block in someone else's file (theirs stays as it is). */
#include "bridges.h"
#include <errno.h>
#include <fontconfig/fontconfig.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void bridge_hex(const XftColor *c, char out[8])
{
    snprintf(out, 8, "#%02x%02x%02x", c->color.red >> 8, c->color.green >> 8, c->color.blue >> 8);
}

/* "Terminus:size=12:weight=bold" → family "Terminus", 12 pt, bold; pixelsize=16 → 12 pt (96 dpi) */
void bridge_font(const char *spec, char *family, size_t n, int *pt, int *bold)
{
    snprintf(family, n, "Sans");
    *pt = 10, *bold = 0;
    FcPattern *p = spec ? FcNameParse((const FcChar8 *) spec) : NULL;
    if (!p)
        return;
    FcChar8 *s;
    double d;
    int wt;
    if (FcPatternGetString(p, FC_FAMILY, 0, &s) == FcResultMatch)
        snprintf(family, n, "%s", (const char *) s);
    if (FcPatternGetDouble(p, FC_PIXEL_SIZE, 0, &d) == FcResultMatch)
        *pt = (int) (d * 72 / 96 + 0.5);
    else if (FcPatternGetDouble(p, FC_SIZE, 0, &d) == FcResultMatch)
        *pt = (int) (d + 0.5);
    if (FcPatternGetInteger(p, FC_WEIGHT, 0, &wt) == FcResultMatch && wt >= FC_WEIGHT_BOLD)
        *bold = 1;
    FcPatternDestroy(p);
}

/* ~/.config/<rel>, its folders made */
void bridge_config_path(const char *rel, char *out, size_t n)
{
    sx_config_path(rel, out, n);       /* libslynx */
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", out);
    for (char *s = dir + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            if (mkdir(dir, 0755) && errno != EEXIST)
                return;
            *s = '/';
        }
}

static char *read_all(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    size_t cap = 4096, len = 0;
    char *s = malloc(cap);
    size_t got;
    while ((got = fread(s + len, 1, cap - len - 1, f)) > 0) {
        len += got;
        if (len + 1 >= cap)
            s = realloc(s, cap *= 2);
    }
    fclose(f);
    s[len] = 0;
    return s;
}

/* Our block in a file that is also someone else's: from the line with start to the line with end,
 * replaced by start, body, end; if there is none yet, it goes at the end. Everything else in the
 * file stays exactly as it was. */
int bridge_block(const char *path, const char *start, const char *end, const char *body)
{
    char *old = read_all(path);
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        free(old);
        return 0;
    }
    const char *a = old ? strstr(old, start) : NULL, *b = a ? strstr(a, end) : NULL;
    if (a && b) {
        /* from the start of start's line to the end of end's line */
        while (a > old && a[-1] != '\n')
            a--;
        b += strlen(end);
        while (*b && *b != '\n')
            b++;
        if (*b == '\n')
            b++;
        fwrite(old, 1, (size_t) (a - old), f);
        fprintf(f, "%s\n%s%s\n", start, body, end);
        fputs(b, f);
    } else {
        if (old && *old) {
            fputs(old, f);
            if (old[strlen(old) - 1] != '\n')
                fputc('\n', f);
            fputc('\n', f);
        }
        fprintf(f, "%s\n%s%s\n", start, body, end);
    }
    free(old);
    return fclose(f) == 0 && rename(tmp, path) == 0;
}

void bridge_all(SxApp *a)
{
    bridge_fontconfig();
    bridge_xft();
    bridge_gtk(a);
    bridge_icons(a);                        /* before the two that name it */
    bridge_qt(a);
    bridge_xsettings_update(a);
}
