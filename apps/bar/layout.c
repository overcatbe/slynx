/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A bar's layout: the line in its settings, read and written (layout.h says what it looks like). */
#include "layout.h"
#include "launchers.h"
#include "slynx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *const WORDS[L_KINDS] = { "menu", "app", "drawer", "windows", "tray", "workspaces",
                                            "network", "sound", "clipboard", "clock", "battery", "keyboard", "music",
                                            "onscreen-keyboard", "bluetooth", "lock-keys", "colour-temperature",
                                            "do-not-disturb", "separator" };

const char *layout_word(int kind)
{
    return kind >= 0 && kind < L_KINDS ? WORDS[kind] : "";
}

static void trim(char *s)
{
    char *p = s + strspn(s, " \t");
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
}

/* one entry from "menu", "app:x.desktop", "drawer:Name[a.desktop;b.desktop]" */
static int parse_one(char *tok, int side, LayoutEnt *e)
{
    trim(tok);
    if (!*tok)
        return 0;
    memset(e, 0, sizeof *e);
    e->side = side;
    if (!strncmp(tok, "app:", 4)) {
        e->kind = L_APP;
        snprintf(e->id, sizeof e->id, "%s", tok + 4);
        trim(e->id);
        return *e->id != 0;
    }
    if (!strncmp(tok, "drawer:", 7)) {
        e->kind = L_DRAWER;
        char *open = strchr(tok, '['), *close = open ? strchr(open, ']') : NULL;
        if (open)
            *open = 0;
        snprintf(e->id, sizeof e->id, "%s", tok + 7);
        trim(e->id);
        if (open && close) {
            *close = 0;
            char *save = NULL;
            for (char *a = strtok_r(open + 1, ";", &save); a && e->n_apps < DRAWER_MAX; a = strtok_r(NULL, ";", &save)) {
                trim(a);
                if (*a)
                    snprintf(e->apps[e->n_apps++], sizeof e->apps[0], "%s", a);
            }
        }
        return *e->id != 0;
    }
    for (int k = 0; k < L_KINDS; k++)
        if (k != L_APP && k != L_DRAWER && !strcmp(tok, WORDS[k])) {
            e->kind = k;
            return 1;
        }
    return 0;                           /* a word we don't know: left out */
}

/* split at commas that aren't inside a drawer's [ … ] */
static int parse_side(char *s, int side, LayoutEnt *out, int n, int max)
{
    int depth = 0;
    char *start = s;
    for (char *p = s;; p++) {
        if (*p == '[')
            depth++;
        else if (*p == ']' && depth)
            depth--;
        if ((*p == ',' && !depth) || !*p) {
            int end = !*p;
            *p = 0;
            if (n < max && parse_one(start, side, &out[n]))
                n++;
            if (end)
                break;
            start = p + 1;
        }
    }
    return n;
}

/* no layout line yet: the older switches, slynxcontrol's launchers */
static int from_switches(const char *prog, int bar, LayoutEnt *out, int max)
{
    int one = bar == 1, n = 0;
    struct { const char *key; int kind, side, dflt; } S[] = {
        { "menu", L_MENU, 0, one },       { "launchers", L_APP, 0, 1 },     { "windows", L_WINDOWS, 0, one },
        { "tray", L_TRAY, 1, one },       { "workspaces", L_DESKS, 1, one }, { "battery", L_BAT, 1, one },
        { "network", L_NET, 1, one },     { "bluetooth", L_BT, 1, one },
        { "sound", L_SND, 1, one },       { "clipboard", L_CLIP, 1, one },   { "clock", L_CLOCK, 1, one },
    };
    for (size_t i = 0; i < sizeof S / sizeof S[0] && n < max; i++) {
        if (S[i].kind == L_CLOCK) {
            const char *c = sx_setting_get(prog, "clock");
            if (c ? !strcmp(c, "none") : !S[i].dflt)
                continue;
        } else if (!sx_setting_bool(prog, S[i].key, S[i].dflt)) {
            continue;
        }
        if (S[i].kind == L_APP) {       /* slynxcontrol's, each its own launcher */
            static char ids[MAX_LAUNCHERS][256];
            int k = launchers_load(ids, MAX_LAUNCHERS);
            for (int j = 0; j < k && n < max; j++) {
                memset(&out[n], 0, sizeof out[n]);
                out[n].kind = L_APP;
                snprintf(out[n].id, sizeof out[n].id, "%.127s", ids[j]);
                n++;
            }
            continue;
        }
        memset(&out[n], 0, sizeof out[n]);
        out[n].kind = S[i].kind;
        out[n].side = S[i].side;
        n++;
    }
    return n;
}

int layout_order(LayoutEnt *e, int count)
{
    static LayoutEnt was[LAYOUT_MAX];
    int n = 0, moved = 0;
    if (count > LAYOUT_MAX)
        count = LAYOUT_MAX;
    memcpy(was, e, sizeof *e * (size_t) count);
    for (int part = 0; part < 4; part++)            /* the menu, the left side, the windows, the right side */
        for (int i = 0; i < count; i++) {
            int kind = was[i].kind, in = kind == L_MENU ? 0 : kind == L_WINDOWS ? 2 : was[i].side ? 3 : 1;
            if (in != part)
                continue;
            moved |= i != n || (in < 3 && was[i].side);
            e[n] = was[i];
            e[n++].side = in == 3;
        }
    return moved;
}

int layout_read(const char *prog, int bar, LayoutEnt *out, int max)
{
    const char *v = sx_setting_get(prog, "layout");
    if (!v)
        return from_switches(prog, bar, out, max);
    char *s = strdup(v);
    if (!s)
        return 0;
    char *bar_at = NULL;
    int depth = 0;
    for (char *p = s; *p; p++) {        /* the "|" between the sides, not one inside [ … ] */
        if (*p == '[')
            depth++;
        else if (*p == ']' && depth)
            depth--;
        else if (*p == '|' && !depth) {
            bar_at = p;
            break;
        }
    }
    if (bar_at)
        *bar_at = 0;
    int n = parse_side(s, 0, out, 0, max);
    if (bar_at)
        n = parse_side(bar_at + 1, 1, out, n, max);
    free(s);
    layout_order(out, n);
    return n;
}

static void note_path(char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME");
    if (c && *c == '/')
        snprintf(out, n, "%s/slynx/bar-add", c);
    else
        snprintf(out, n, "%s/.cache/slynx/bar-add", getenv("HOME") ? getenv("HOME") : "");
}

int layout_add_note_put(int bar, const char *id)
{
    char p[1024];
    note_path(p, sizeof p);
    sx_mkdirs_for(p, 0755);
    FILE *f = fopen(p, "w");
    if (!f)
        return 0;
    fprintf(f, "%d %s\n", bar, id);
    return fclose(f) == 0;
}

int layout_add_note_take(int *bar, char *id, size_t n)
{
    char p[1024], line[300];
    note_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int ok = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    unlink(p);
    char word[256];
    if (!ok || sscanf(line, "%d %255s", bar, word) != 2 || *bar < 1 || *bar > 4)
        return 0;
    snprintf(id, n, "%s", word);
    return 1;
}

void layout_put(const char *prog, const LayoutEnt *e, int count)
{
    char line[8192];
    size_t k = 0;
    line[0] = 0;
    for (int side = 0; side < 2; side++) {
        if (side)
            k += (size_t) snprintf(line + k, sizeof line - k, "%s|", k ? " " : "");
        int first = 1;
        for (int i = 0; i < count && k < sizeof line - 1; i++) {
            if (e[i].side != side)
                continue;
            const char *sep = first ? (side ? " " : "") : ", ";
            first = 0;
            if (e[i].kind == L_APP)
                k += (size_t) snprintf(line + k, sizeof line - k, "%sapp:%s", sep, e[i].id);
            else if (e[i].kind == L_DRAWER) {
                k += (size_t) snprintf(line + k, sizeof line - k, "%sdrawer:%s[", sep, e[i].id);
                for (int a = 0; a < e[i].n_apps && k < sizeof line - 1; a++)
                    k += (size_t) snprintf(line + k, sizeof line - k, "%s%s", a ? ";" : "", e[i].apps[a]);
                k += (size_t) snprintf(line + k, sizeof line - k, "]");
            } else
                k += (size_t) snprintf(line + k, sizeof line - k, "%s%s", sep, layout_word(e[i].kind));
            if (k >= sizeof line)
                k = sizeof line - 1;
        }
    }
    sx_setting_put(prog, "layout", line);
}
