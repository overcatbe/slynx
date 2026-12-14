/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A fortune as slynxsys → Programs → slynxlock sets it (~/.config/slynx/lock): from the collections
 * ticked there (none: fortune's own), with the words given there (fortune -i -m, one of the fortunes
 * with them at random), or the MOTD (/etc/motd) instead (text = motd). slynxlock shows one under its
 * line, slynxsaver one a minute. Whether it's switched on is theirs to say (slynxlock: fortune).
 *
 * Asked in the background (sx_run_async): take() gets a text, cleaned so it can be drawn, and says
 * whether it used it (1) or it was too long for its room (0: another is asked for, a few times).
 * No fortune on the system: take() is never called, nothing said about it. */
#define _GNU_SOURCE
#include "slynx.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    int (*take)(const char *text, void *data);
    void *data;
    int words;                          /* asked with -m: every fortune with the words came, one is picked */
    int tries;
} Ask;

/* is it UTF-8 all through? */
static int valid_utf8(const unsigned char *s)
{
    while (*s) {
        int more = *s < 0x80 ? 0 : (*s & 0xe0) == 0xc0 ? 1 : (*s & 0xf0) == 0xe0 ? 2 : (*s & 0xf8) == 0xf0 ? 3 : -1;
        if (more < 0)
            return 0;
        s++;
        for (int i = 0; i < more; i++, s++)
            if ((*s & 0xc0) != 0x80)
                return 0;
    }
    return 1;
}

/* fortune's text as we can draw it (boxes otherwise): old fortune files are Latin-1, so text that
 * isn't UTF-8 is read as Latin-1; typewriter tricks (X backspace X: bold, _ backspace X: underlined)
 * give the letter; other control characters go (tabs and line ends stay) */
static char *clean(const char *in)
{
    int utf8 = valid_utf8((const unsigned char *) in);
    size_t n = strlen(in), k = 0;
    char *o = malloc(n * 2 + 1);
    if (!o)
        return NULL;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char) in[i];
        if (ch == '\b') {               /* the character before it goes (the one after stays) */
            if (k) {
                k--;
                while (k && ((unsigned char) o[k] & 0xc0) == 0x80)
                    k--;
            }
            continue;
        }
        if ((ch < 0x20 && ch != '\n' && ch != '\t') || ch == 0x7f)
            continue;
        if (ch >= 0x80 && !utf8) {      /* Latin-1 → UTF-8 */
            o[k++] = (char) (0xc0 | ch >> 6);
            o[k++] = (char) (0x80 | (ch & 0x3f));
            continue;
        }
        o[k++] = (char) ch;
    }
    o[k] = 0;
    return o;
}

/* fortune -m's answer: the fortunes it found, between lines of "%" ("%% (file)" before each file's);
 * from a random one on, the first that take() uses */
static int pick(char *all, Ask *a)
{
    char *start[512];
    int n = 0;
    char *p = all, *from = all;
    while (*p && n < 512) {
        char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t) (eol - p) : strlen(p);
        int sep = (len == 1 && p[0] == '%') || (len >= 2 && p[0] == '%' && p[1] == '%');
        if (sep) {
            *p = 0;                     /* the one before ends here */
            if (p > from && strspn(from, " \t\n") < (size_t) (p - from))
                start[n++] = from;
            from = eol ? eol + 1 : p + len;
        }
        p = eol ? eol + 1 : p + len;
    }
    if (*from && n < 512 && strspn(from, " \t\n") < strlen(from))
        start[n++] = from;
    for (int k = 0, at = n ? rand() % n : 0; k < n; k++)
        if (a->take(start[(at + k) % n], a->data))
            return 1;
    return 0;
}

/* "Twain, Wilde" → Twain|Wilde for fortune -m (a regular expression: the words as they are) */
static int words_pattern(const char *in, char *out, size_t n)
{
    size_t o = 0;
    int words = 0;
    for (const char *p = in; *p && o + 4 < n;) {
        while (*p == ',' || *p == ' ' || *p == '\t')
            p++;
        const char *e = p;
        while (*e && *e != ',')
            e++;
        const char *end = e;
        while (end > p && (end[-1] == ' ' || end[-1] == '\t'))
            end--;
        if (end > p) {
            if (words++)
                out[o++] = '|';
            for (const char *c = p; c < end && o + 3 < n; c++) {
                if (strchr("\\^$.|?*+()[]{}", *c))
                    out[o++] = '\\';
                out[o++] = *c;
            }
        }
        p = e;
    }
    out[o] = 0;
    return words;
}

static void run(SxApp *app, Ask *a);

static void got(SxApp *app, int code, const char *out, void *data)
{
    Ask *a = data;
    /* bsd-games' fortune ends -m with exit code 1 even when it found some: then its text counts */
    char *c = (code == 0 || a->words) && out ? clean(out) : NULL;
    int ok = c && *c && (a->words ? pick(c, a) : a->take(c, a->data));
    free(c);
    if (!ok && code == 0 && !a->words && ++a->tries < 5) {     /* too long for the room: another one */
        run(app, a);
        return;
    }
    free(a);
}

static void run(SxApp *app, Ask *a)
{
    static char path[PATH_MAX];
    if (!*path && !sx_which("fortune", path, sizeof path)) {
        if (access("/usr/games/fortune", X_OK) != 0) {     /* none: nothing, no word about it */
            free(a);
            return;
        }
        snprintf(path, sizeof path, "/usr/games/fortune");
    }
    static char pattern[512], names[64][64];
    char *argv[72];
    int n = 0;
    argv[n++] = path;
    const char *w = sx_setting_get("lock", "fortune-words");
    a->words = words_pattern(w ? w : "", pattern, sizeof pattern);
    if (a->words) {
        argv[n++] = "-i";
        argv[n++] = "-m";
        argv[n++] = pattern;
    }
    int k = sx_fortune_collections(names, 64);
    for (int i = 0; i < k && n < 71; i++) {
        char key[80];
        snprintf(key, sizeof key, "fortune-%.63s", names[i]);
        if (sx_setting_bool("lock", key, 0))
            argv[n++] = names[i];
    }
    argv[n] = NULL;
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, got, a) < 0)
        free(a);
}

void sx_fortune_ask(SxApp *app, int (*take)(const char *text, void *data), void *data)
{
    const char *src = sx_setting_get("lock", "text");
    if (src && !strcmp(src, "motd")) {          /* the MOTD instead: as it is */
        FILE *f = fopen("/etc/motd", "r");
        if (!f)
            return;
        char buf[4096];
        size_t got_n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got_n] = 0;
        char *c = clean(buf);
        if (c && *c)
            take(c, data);
        free(c);
        return;
    }
    Ask *a = calloc(1, sizeof *a);
    if (!a)
        return;
    a->take = take;
    a->data = data;
    run(app, a);
}
