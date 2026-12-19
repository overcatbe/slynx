/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Looks: <home>/looks/<name>.txt, paint.c's lines; the LoRAs they name in <home>/loras. home is a
 * persona's folder (it owns everything it uses, style LoRAs too), or ~/.local/share/slynx for your own. */
#define _GNU_SOURCE
#include "look.h"
#include "../aicovesx/voices.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void looks_own_home(char *out, size_t n)
{
    voices_own_home(out, n);
}

int looks_names(const char *home, char (*names)[LOOK_NAME], int max)
{
    return persona_files(home, "looks", names, max);
}

int look_read(const char *home, const char *name, PaintAsk *a)
{
    paint_init(a);
    char *t = persona_file_read(home, "looks", name);
    if (!t)
        return 0;
    for (char *save = NULL, *l = strtok_r(t, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
        paint_read_line(a, l);
    free(t);
    return 1;
}

int look_write(const char *home, const char *name, const PaintAsk *a)
{
    char *t = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&t, &n);
    if (!f)
        return ENOMEM;
    PaintAsk only = *a;
    *only.person = 0;               /* the persona's own */
    paint_write(f, &only);
    fclose(f);
    int err = persona_file_write(home, "looks", name, t);
    free(t);
    return err;
}

static int there(const char *home, const char *name)
{
    char p[1400];
    return sx_fits(p, "%s/looks/%s.txt", home, name) && access(p, F_OK) == 0;
}

void look_free_name(const char *home, const char *base, char *out, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(out, n, "%.80s_%d", base, i);
        for (char *c = out; *c; c++)
            if (*c == '/')
                *c = '-';
        if (!there(home, out))
            return;
    }
}

int look_rename(const char *home, const char *from, const char *to)
{
    return persona_file_rename(home, "looks", from, to);
}

int look_trash(const char *home, const char *name)
{
    return persona_file_trash(home, "looks", name);
}

void looks_own_sweep(const PaintAsk *open)
{
    char home[1024], dir[1200], p[1600];
    static char names[LOOKS_MAX * 4][LOOK_NAME], loras[128][200];
    looks_own_home(home, sizeof home);
    if (!sx_fits(dir, "%s/loras", home))
        return;
    int n = looks_names(home, names, LOOKS_MAX * 4), nl = persona_loras(home, loras, 128);
    if (n == LOOKS_MAX * 4)
        return;                     /* perhaps not all of them seen: nothing goes */
    char used[128] = { 0 };
    for (int i = 0; i < n; i++) {
        PaintAsk a;
        if (!look_read(home, names[i], &a))
            return;                 /* one that can't be read: nothing goes */
        for (int k = 0; k < a.n_loras; k++)
            for (int l = 0; l < nl; l++)
                used[l] |= !strcmp(loras[l], a.lora[k].file);
    }
    for (int l = 0; l < nl; l++) {
        if (used[l] || !sx_fits(p, "%s/%s", dir, loras[l]))
            continue;
        int here = 0;
        for (int k = 0; k < open->n_loras; k++)
            here |= !strcmp(open->lora[k].file, p);
        if (!here)
            sx_trash(p);
    }
}

int look_of_persona(const char *pdir, PaintAsk *a)
{
    char name[LOOK_NAME];
    persona_head(pdir, "look", name, sizeof name);
    return *name && look_read(pdir, name, a);
}

void persona_looks_like(const char *pdir, char *out, size_t n)
{
    persona_head(pdir, "looks-like", out, n);
}

void persona_set_looks_like(const char *pdir, const char *text)
{
    const char *id = strrchr(pdir, '/');
    Persona p;
    if (!id || !persona_load(id + 1, &p))
        return;
    if (strcmp(p.looks_like, text)) {
        snprintf(p.looks_like, sizeof p.looks_like, "%s", text);
        persona_save(&p);
    }
    persona_free(&p);
}

void look_persona_follows(const char *pdir, const char *was, const char *now)
{
    const char *id = strrchr(pdir, '/');
    Persona p;
    if (*was && id && persona_load(id + 1, &p)) {
        if (!strcmp(p.look, was)) {
            snprintf(p.look, sizeof p.look, "%s", now);
            persona_save(&p);
        }
        persona_free(&p);
    }
    char line[1400];
    if (sx_fits(line, "look\t%s\t%s\t%s", pdir, was, now))
        sx_one_ask("aicovesx", line);   /* nobody listening: it reads the folders when it starts */
}

/* pairs from, to: a hard link (no room, no time), copied when that's another disk */
static const char BRING[] =
    "while [ $# -gt 1 ]; do\n"
    "  mkdir -p \"$(dirname \"$2\")\" || exit 1\n"
    "  [ -e \"$2\" ] || ln -L \"$1\" \"$2\" 2>/dev/null || { cp -- \"$1\" \"$2.part\" && mv -n -- \"$2.part\" \"$2\"; } || exit 1\n"
    "  shift 2\n"
    "done\n";

char **look_bring_argv(const char *home, PaintAsk *a)
{
    char **argv = calloc(4 + 2 * PAINT_LORAS + 1, sizeof *argv);
    int n = 4;
    if (!argv)
        return NULL;
    argv[0] = "sh", argv[1] = "-c", argv[2] = (char *) BRING, argv[3] = "lora-bring";
    for (int i = 0; i < a->n_loras; i++) {
        PaintLora *l = &a->lora[i];
        char from[1400], to[1400], name[200];
        const char *base = strrchr(l->file, '/');
        if (!base)
            continue;               /* a name: in <home>/loras already */
        snprintf(from, sizeof from, "%s", l->file);
        int fits = sx_fitsn(name, sizeof name, "%s", base + 1), have = 0;
        for (int k = 2; fits && k < 100; k++) {         /* another file of that name there: -2, -3 … */
            struct stat f, t;
            fits = sx_fitsn(to, sizeof to, "%s/loras/%s", home, name);
            if (!fits || stat(to, &t) != 0)
                break;
            have = stat(from, &f) == 0 && f.st_size == t.st_size;
            if (have)
                break;
            size_t stem = strlen(base + 1) > 12 ? strlen(base + 1) - 12 : 0;
            fits = sx_fitsn(name, sizeof name, "%.*s-%d.safetensors", (int) stem, base + 1, k);
        }
        if (!fits) {
            free(argv);
            return NULL;
        }
        if (!have) {
            argv[n++] = strdup(from);
            argv[n++] = strdup(to);
        }
        snprintf(l->file, sizeof l->file, "%s", name);
    }
    return argv;
}

void look_bring_free(char **argv)
{
    for (int i = 4; argv && argv[i]; i++)
        free(argv[i]);
    free(argv);
}
