/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Suggestions under a field: type a part of a word, the words that match show in a small list
 * right under the field, a click picks one. Words that start with what was typed come first, then
 * the ones that contain it. Typing a word out in full picks it too. From the keyboard (the window
 * hands its keys to sx_suggest_key first): ↓ ↑ through the list, Enter takes the one marked,
 * Escape closes the list.
 *
 * One SxSuggest (the words and the list) can serve several fields: the list moves to the field
 * being typed in. The fields must be live entries (sx_entry_live); attaching makes them so. */
#include "slynx.h"
#include <fontconfig/fontconfig.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_HITS 64                     /* the list shows ten and scrolls */
#define MAX_FIELDS 16

struct SxSuggest {
    SxWidget *list;
    char **words;
    int n;
    struct {
        SxWidget *entry;
        SxSuggestPicked picked;
        void *data;
        SxCallback was;             /* the field's own on_change before (a setting bound to it): */
        void *was_data;             /* still told, after the list's */
    } field[MAX_FIELDS];
    int n_fields;
    int active;                     /* the field the list is under, -1 none */
    char sep;                       /* sx_suggest_list: a list (To: a, b, …), only its last part counts */
    const char *hits[MAX_HITS];
    int n_hits;
};

void sx_suggest_hide(SxSuggest *s)
{
    s->active = -1;
    sx_widget_show(s->list, 0);
}

/* for matching: a - counts as _ ("en-us" finds en_US, "my_server" my-server) */
static void norm(const char *in, char *out, size_t n)
{
    snprintf(out, n, "%s", in);
    for (char *p = out; *p; p++)
        if (*p == '-')
            *p = '_';
}

static void typed(SxWidget *entry, void *data)
{
    SxSuggest *s = data;
    int f = -1;
    for (int i = 0; i < s->n_fields; i++)
        if (s->field[i].entry == entry)
            f = i;
    if (f < 0)
        return;
    if (s->field[f].was)                /* the field's own handler first: a setting bound to it */
        s->field[f].was(entry, s->field[f].was_data);
    char t[256], w[512];                /* what was typed, and each word, both with - as _ */
    const char *typed_now = sx_entry_get(entry);
    if (s->sep) {                       /* a list: what comes after its last separator */
        const char *last = strrchr(typed_now, s->sep);
        if (last)
            typed_now = last + 1;
        while (*typed_now == ' ')
            typed_now++;
    }
    norm(typed_now, t, sizeof t);
    size_t tl = strlen(t);
    if (!tl) {
        sx_suggest_hide(s);
        return;
    }
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < s->n && n < MAX_HITS; k++) {
            norm(s->words[k], w, sizeof w);
            int prefix = !strncasecmp(w, t, tl);
            if (pass == 0 ? prefix : !prefix && sx_fold_contains(w, t))
                s->hits[n++] = s->words[k];
        }
    int exact = -1;
    for (int k = 0; k < n; k++) {
        norm(s->hits[k], w, sizeof w);
        if (!strcasecmp(w, t))
            exact = k;
    }
    if (exact >= 0 && s->field[f].picked && !s->sep)
        s->field[f].picked(entry, s->hits[exact], s->field[f].data);
    if (!n || (n == 1 && exact == 0)) {
        sx_suggest_hide(s);
        return;
    }
    s->n_hits = n;
    sx_list_set_items(s->list, s->hits, n, -1);
    sx_list_floating(s->list, entry);
    s->active = f;
    sx_widget_show(s->list, 1);
    sx_widget_raise(s->list);       /* over everything, whenever the fields were made */
}

static void clicked(SxWidget *list, void *data)
{
    SxSuggest *s = data;
    int k = sx_list_get(list), f = s->active;
    if (f < 0 || k < 0)
        return;
    char word[256];
    snprintf(word, sizeof word, "%s", s->hits[k]);
    if (s->sep) {                       /* a list: the last part becomes the word, then room for the next */
        const char *now = sx_entry_get(s->field[f].entry), *last = strrchr(now, s->sep);
        int keep = last ? (int) (last - now) + 1 : 0;
        size_t n = (size_t) keep + strlen(word) + 4;
        char *all = malloc(n);
        if (all) {
            snprintf(all, n, "%.*s%s%s%c ", keep, now, keep ? " " : "", word, s->sep);
            sx_entry_set(s->field[f].entry, all);
            free(all);
        }
    } else
        sx_entry_set(s->field[f].entry, word);
    sx_suggest_hide(s);
    if (s->field[f].was)                /* what was picked counts as typed (a bound setting) */
        s->field[f].was(s->field[f].entry, s->field[f].was_data);
    if (s->field[f].picked)
        s->field[f].picked(s->field[f].entry, word, s->field[f].data);
}

/* a key, while the list shows: ↓ ↑ mark a word, Enter takes the marked one, Escape closes the
 * list. 1: it was the list's (the window does nothing more with it) */
int sx_suggest_key(SxSuggest *s, KeySym ks)
{
    if (!s || s->active < 0 || !s->list->visible || s->n_hits <= 0)
        return 0;
    int k = sx_list_get(s->list);
    if (ks == XK_Down || ks == XK_KP_Down) {
        sx_list_set(s->list, k < 0 ? 0 : k + 1 < s->n_hits ? k + 1 : k);
        return 1;
    }
    if (ks == XK_Up || ks == XK_KP_Up) {
        sx_list_set(s->list, k > 0 ? k - 1 : 0);
        return 1;
    }
    if ((ks == XK_Return || ks == XK_KP_Enter) && k >= 0) {
        clicked(s->list, s);            /* as a click: into the field, the list goes */
        return 1;
    }
    if (ks == XK_Escape) {
        sx_suggest_hide(s);
        return 1;
    }
    return 0;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(*(char *const *) a, *(char *const *) b);
}

SxSuggest *sx_suggest_new(SxWindow *win, const char *const *words, int n)
{
    SxSuggest *s = calloc(1, sizeof *s);
    s->words = calloc((size_t) n + 1, sizeof *s->words);
    for (int i = 0; i < n; i++)
        s->words[i] = strdup(words[i]);
    s->n = n;
    s->active = -1;
    s->list = sx_list_new(win, NULL, 0, -1);
    sx_list_floating(s->list, NULL);
    sx_widget_on_change(s->list, clicked, s);
    sx_widget_show(s->list, 0);
    return s;
}

/* the words; the list is a widget and goes with its window (or sx_widget_destroy) */
void sx_suggest_free(SxSuggest *s)
{
    if (!s)
        return;
    for (int i = 0; i < s->n; i++)
        free(s->words[i]);
    free(s->words);
    free(s);
}

void sx_suggest_attach(SxSuggest *s, SxWidget *entry, SxSuggestPicked picked, void *data)
{
    if (s->n_fields == MAX_FIELDS)
        return;
    s->field[s->n_fields].entry = entry;
    s->field[s->n_fields].picked = picked;
    s->field[s->n_fields].data = data;
    s->field[s->n_fields].was = entry->on_change;     /* kept, and still told */
    s->field[s->n_fields].was_data = entry->data;
    s->n_fields++;
    sx_entry_suggest(entry, s);         /* the field hands the list its keys */
    sx_entry_live(entry, 1);
    sx_widget_on_change(entry, typed, s);
}

/* every font family fontconfig knows: sorted, each once */
SxSuggest *sx_suggest_fonts(SxWindow *win)
{
    FcPattern *p = FcPatternCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, (char *) NULL);
    FcFontSet *fs = FcFontList(NULL, p, os);
    FcObjectSetDestroy(os);
    FcPatternDestroy(p);
    int n = 0;
    const char **names = calloc(fs ? (size_t) fs->nfont + 1 : 1, sizeof *names);
    for (int i = 0; fs && i < fs->nfont; i++) {
        FcChar8 *fam;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &fam) == FcResultMatch)
            names[n++] = (const char *) fam;
    }
    qsort(names, (size_t) n, sizeof *names, by_name);
    int k = 0;
    for (int i = 0; i < n; i++)
        if (!k || strcasecmp(names[k - 1], names[i]))
            names[k++] = names[i];
    SxSuggest *s = sx_suggest_new(win, names, k);      /* copies them, before the font set goes */
    free(names);
    if (fs)
        FcFontSetDestroy(fs);
    return s;
}

/* a list in the field (addresses: a, b, c): only the part after the last sep is matched, and a pick
 * replaces just that part and adds "sep " for the next */
void sx_suggest_list(SxSuggest *s, char sep)
{
    s->sep = sep;
}
