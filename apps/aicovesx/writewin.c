/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Writing window, as AIcove's Writing tab (its first part): a project chosen at the top, its
 * chapters on the left (number, title, words, draft or done), the chapter on the right. What you
 * type is written to its file within a minute, and when you leave the chapter, the project or the
 * window, or press Ctrl+S; with "Keep versions" on, leaving makes a git commit of what changed.
 * Import takes pasted text or a file (HTML, PDF, Markdown, text) and splits it into chapters.
 * The talk with a persona: talk.c; its suggestions: suggest.c; notes on the text: review.c; export: export.c. */
#define _GNU_SOURCE
#include "buf.h"
#include "writewin.h"
#include "writing.h"
#include "export.h"
#include "talk.h"
#include "suggest.h"
#include "memory.h"
#include "memwin.h"
#include "review.h"
#include "castwin.h"
#include <stdint.h>
#include "../slynxsys/sys.h"
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SAVE_EVERY 60000            /* ms: changed text is written to its file once a minute */
#define NEW_SENTENCE 40             /* %: so many of its words new, and the whole sentence is in the accent */
#define COUNT_AFTER 1000            /* ms without typing before word counts and labels catch up */

static struct {
    SxApp *app;
    SxWindow *win;
    WrProject *pr;                  /* all projects, by title */
    int np, cur;                    /* the one shown (-1 none) */
    SxWidget *projects, *menu_btn, *folder_btn, *post_btn, *talk_btn, *list, *editor, *status;
    SxWidget *rtabs;                    /* the right panel: Talk | Review | Memory */
    int rtab;
    SxWidget *new_ch, *del_ch, *up, *down, *done, *cast;
    SxWidget *lgrip, *rgrip;            /* between the chapters and the text, the text and the right panel */
    int left_w, right_w;                /* their widths as dragged (1 = SX_STORED pt; 0: as at first) */
    int left_shut, left_was, from;      /* the chapters hidden; left_w and the width when a drag began */
    struct { char *text, *after; Sug *s; int n, cur; } back[30];    /* Ctrl+Z after Take or No: as it was */
    int n_back;
    int n_word, bulk;               /* the marks of changed words, after the changes'; all are being decided */
    int n_note, note_now;           /* Review's marks (review.c): in the editor before the changes'; the one looked at, -1 */
    /* changes waiting (suggest.c): marks in the editor, two each (old, new); who and when of each */
    SxWidget *s_lbl, *s_prev, *s_next, *s_take_all, *s_no_all;
    struct { char by[128]; double time; char *hid, *hidn; int flip; } *smeta;     /* hid: the file's words, not in the editor; flip: they are, the new ones not (hidn) */
    int n_sug, cur_sug, sug_decided, sug_timer;
    char file[16];                  /* the chapter in the editor ("" none) */
    char *saved_text;               /* its text as in the file */
    int save_err;                   /* why the last save didn't work (errno) */
    int uncommitted, loading, save_timer, count_timer, total;
    char **labels;
    int nlabels;
} W;

static int pad(void) { return sx_space(W.app, SX_TO_LABEL); }
static WrProject *project(void) { return W.cur >= 0 && W.cur < W.np ? &W.pr[W.cur] : NULL; }

/* ---- changes waiting, as whole sentences (sug_sentences): the new one stands in the text, its changed words in the
 * accent; the old one is in smeta (hid), a click shows it instead. The editor holds all that, the file only what's taken.
 * Its marks: Review's notes, two for each change (old, new; hid: the old one is empty), the changed words ---- */
static SxCodeMark *marks_all(int *n)
{
    int k = sx_textbox_marks_get(W.editor, NULL, 0);
    SxCodeMark *m = calloc((size_t) (k ? k : 1), sizeof *m);
    *n = m ? sx_textbox_marks_get(W.editor, m, k) : 0;
    return m;
}

static SxCodeMark *marks_now(int *n)        /* the changes' only */
{
    SxCodeMark *m = marks_all(n);
    *n = *n > W.n_note + W.n_word ? *n - W.n_note - W.n_word : 0;
    if (m && W.n_note)
        memmove(m, m + W.n_note, sizeof *m * (size_t) *n);
    return m;
}

static const char *hidden(int i, const SxCodeMark *m);

/* the words that differ in each new sentence, as marks after the n in *all; how many */
static int words_marked(SxCodeMark **all, int n, const SxCodeMark *changes, int nc)
{
    char *t = nc && !W.bulk ? strdup(sx_textbox_get(W.editor)) : NULL;
    int words = 0;
    for (int i = 0; t && i + 1 < nc; i += 2) {
        const SxCodeMark *o = &changes[i], *nw = &changes[i + 1];
        if (SX_MARK_KIND(nw->kind) != SX_MARK_TEXT || nw->to <= nw->from)
            continue;
        const char *hid = hidden(i / 2, changes);
        char *os = hid ? strdup(hid) : strndup(t + o->from, o->to - o->from), *ns = strndup(t + nw->from, nw->to - nw->from);
        Sug *d = NULL;
        int k = os && ns ? sug_diff(os, ns, 0, "", &d) : 0;
        long more = 0;
        int fresh = 0, whole;               /* much of it is new: a new sentence, all of it (the rest is alike by chance) */
        for (int j = 0; j < k; j++)
            fresh += wr_words(d[j].new_);
        whole = ns && fresh * 100 >= NEW_SENTENCE * wr_words(ns);
        SxCodeMark *a = k ? realloc(*all, sizeof *a * (size_t) (n + words + k + 1)) : NULL;
        if (a)
            *all = a;
        if (a && whole) {
            size_t nl = strlen(ns);
            while (nl && strchr(" \t\n", ns[nl - 1]))
                nl--;
            a[n + words++] = (SxCodeMark) { nw->from, nw->from + nl, SX_MARK_NEW };
        }
        for (int j = 0; a && !whole && j < k; j++) {
            size_t at = (size_t) ((long) d[j].at + more), nl = strlen(d[j].new_);
            if (nl && at + nl <= strlen(ns) && !memcmp(ns + at, d[j].new_, nl))
                a[n + words++] = (SxCodeMark) { nw->from + at, nw->from + at + nl, SX_MARK_NEW };
            else if (!nl && hid && at <= strlen(ns))        /* words that only went: nothing else would tell */
                a[n + words++] = (SxCodeMark) { nw->from + at, nw->from + at, SX_MARK_GAP };
            more += (long) nl - (long) strlen(d[j].old);
        }
        sug_free(d, k);
        free(os);
        free(ns);
    }
    free(t);
    return words;
}

/* all the marks: these notes, these changes, the words in them */
static void marks_set(const SxCodeMark *notes, int nn, const SxCodeMark *changes, int nc)
{
    SxCodeMark *all = calloc((size_t) (nn + nc + 1), sizeof *all);
    if (!all)
        return;
    if (nn)
        memcpy(all, notes, sizeof *all * (size_t) nn);
    if (nc)
        memcpy(all + nn, changes, sizeof *all * (size_t) nc);
    int words = words_marked(&all, nn + nc, changes, nc);
    sx_textbox_marks(W.editor, all, nn + nc + words);
    W.n_note = nn;
    W.n_word = words;
    free(all);
}

static void marks_put(const SxCodeMark *changes, int n)     /* with Review's before them, as they are */
{
    int k;
    SxCodeMark *m = marks_all(&k);
    if (m)
        marks_set(m, W.n_note, changes, n);
    free(m);
}

/* change i's old words that aren't in the editor, NULL: they are. m: the changes' marks. Its new words deleted by hand:
 * the old ones went with them (Ctrl+Z brings both) */
static const char *hidden(int i, const SxCodeMark *m)
{
    return W.smeta && i < W.n_sug && m[2 * i + 1].to > m[2 * i + 1].from ? W.smeta[i].hid : NULL;
}

static const char *hidden_new(int i, const SxCodeMark *m)    /* its new ones, while the old ones are shown */
{
    return W.smeta && i < W.n_sug && m[2 * i].to > m[2 * i].from ? W.smeta[i].hidn : NULL;
}

static int nothing_left(int i, const SxCodeMark *m)     /* all of change i deleted by hand */
{
    return m[2 * i].to <= m[2 * i].from && m[2 * i + 1].to <= m[2 * i + 1].from;
}

static void smeta_free(void)
{
    for (int i = 0; W.smeta && i < W.n_sug; i++)
        free(W.smeta[i].hid), free(W.smeta[i].hidn);
    free(W.smeta);
    W.smeta = NULL;
}

static void mark_now(void)              /* the change or note you're on, shown stronger */
{
    sx_textbox_mark_current(W.editor, W.note_now >= 0 ? W.note_now : W.n_sug ? W.n_note + 2 * W.cur_sug + 1 : -1);
}

static void new_text(const char *text)      /* into the editor: no marks in it yet */
{
    sx_textbox_set(W.editor, text);
    W.n_note = W.n_word = 0;
    W.note_now = -1;
}

/* [from, to) of the editor as the file has it: without the new parts, with the old words that aren't in the editor */
static char *file_piece(const char *t, size_t from, size_t to)
{
    int nm;
    SxCodeMark *m = marks_now(&nm);
    char *out = NULL;
    size_t n = 0, at = from, len = strlen(t);
    FILE *f = open_memstream(&out, &n);
    to = to < len ? to : len;
    for (int i = 0; f && m && 2 * i + 1 < nm; i++) {
        const SxCodeMark *nw = &m[2 * i + 1];
        if (nw->to <= from || nw->from >= to)
            continue;
        if (nw->from > at)
            fwrite(t + at, 1, nw->from - at, f);
        if (hidden(i, m))
            fputs(hidden(i, m), f);
        at = nw->to > at ? nw->to : at;
    }
    if (f) {
        if (to > at)
            fwrite(t + at, 1, to - at, f);
        fclose(f);
    }
    free(m);
    return out;
}

/* the chapter as its file has it */
static char *chapter_text(void)
{
    const char *t = sx_textbox_get(W.editor);
    return W.n_sug ? file_piece(t, 0, strlen(t)) : strdup(t);
}

/* Ctrl+C: the chapter's text, not both versions; only a piece of the new one selected: that */
static char *copied(SxWidget *w, size_t from, size_t to, void *d)
{
    (void) d;
    int nm, inside = 0;
    SxCodeMark *m = marks_now(&nm);
    for (int i = 1; m && i < nm; i += 2)
        inside |= from >= m[i].from && to <= m[i].to;
    free(m);
    return inside ? strndup(sx_textbox_get(w) + from, to - from) : file_piece(sx_textbox_get(w), from, to);
}

/* a place in the editor as a place in the file (inside a new part: where it begins) */
static size_t in_file(size_t off, const SxCodeMark *m, int nm)
{
    long minus = 0;
    for (int i = 1; i < nm; i += 2) {
        const char *hid = hidden(i / 2, m);
        if (m[i].from >= off)
            continue;
        if (m[i].to <= off)
            minus += (long) (m[i].to - m[i].from) - (long) (hid ? strlen(hid) : 0);
        else
            minus += (long) (off - m[i].from);
    }
    return (size_t) ((long) off - minus);
}

static size_t to_file(size_t off)
{
    int nm;
    SxCodeMark *m = marks_now(&nm);
    off = in_file(off, m, nm);
    free(m);
    return off;
}

/* a place in the file as a place in the editor (end: where something ends, before a new part right there) */
static size_t in_editor(size_t at, int end, const SxCodeMark *m, int nm)
{
    long plus = 0;
    for (int i = 1; i < nm; i += 2) {
        long here = (long) m[i].from - plus, fl = hidden(i / 2, m) ? (long) strlen(hidden(i / 2, m)) : 0;     /* they come in order */
        if (fl && here < (long) at && (long) at < here + fl)
            return end ? m[i].to : m[i].from;   /* in words that aren't in the editor */
        if (here + fl < (long) at || (here + fl == (long) at && (fl || !end)))
            plus += (long) (m[i].to - m[i].from) - fl;
    }
    return (size_t) ((long) at + plus);
}

/* ---- Review's notes: dotted lines (an unseen one is only followed) ---- */
static void note_marks_set(size_t (*spans)[2], const unsigned char *unseen, int n, int now)
{
    int nm;
    SxCodeMark *m = marks_now(&nm), *all = calloc((size_t) (n + nm + 1), sizeof *all);
    for (int i = 0; m && all && i < n; i++)
        all[i] = (SxCodeMark) { in_editor(spans[i][0], 0, m, nm), in_editor(spans[i][1], 1, m, nm),
                                unseen[i] ? 0 : SX_MARK_NOTE };
    if (m && all) {
        marks_set(all, n, m, nm);
        W.note_now = now;
        mark_now();
    }
    free(all);
    free(m);
}

static int note_marks_get(size_t (*spans)[2], int max)
{
    int k, n = W.n_note < max ? W.n_note : max;
    SxCodeMark *m = marks_all(&k);
    k -= W.n_word;
    for (int i = 0; m && i < n; i++) {
        spans[i][0] = in_file(m[i].from, m + W.n_note, k - W.n_note);
        spans[i][1] = in_file(m[i].to, m + W.n_note, k - W.n_note);
    }
    free(m);
    return m ? n : 0;
}

static int file_selection(size_t *from, size_t *to)
{
    size_t a, b;
    if (!sx_textbox_selection(W.editor, &a, &b))
        return 0;
    *from = to_file(a);
    *to = to_file(b);
    return *to > *from;
}

static void file_select(size_t from, size_t to)
{
    int nm;
    SxCodeMark *m = marks_now(&nm);
    sx_textbox_select_bytes(W.editor, in_editor(from, 0, m, nm), in_editor(to, 1, m, nm));
    free(m);
}

/* the changes as they are now (file places), who and when kept; how many */
static int sug_now(Sug **out)
{
    int nm;
    SxCodeMark *m = marks_now(&nm);
    char *t = strdup(sx_textbox_get(W.editor));
    Sug *v = calloc((size_t) (W.n_sug ? W.n_sug : 1), sizeof *v);
    int n = 0;
    for (int i = 0; v && t && i < W.n_sug && 2 * i + 1 < nm; i++) {
        SxCodeMark *o = &m[2 * i], *nw = &m[2 * i + 1];
        if (nothing_left(i, m))
            continue;
        const char *hid = hidden(i, m);
        v[n].at = in_file(hid ? nw->from : o->from, m, nm);
        v[n].old = hid ? strdup(hid) : strndup(t + o->from, o->to > o->from ? o->to - o->from : 0);
        const char *hidn = hidden_new(i, m);
        v[n].new_ = hidn ? strdup(hidn) : strndup(t + nw->from, nw->to > nw->from ? nw->to - nw->from : 0);
        v[n].flip = W.smeta[i].flip;
        snprintf(v[n].by, sizeof v[n].by, "%s", W.smeta[i].by);
        v[n].time = W.smeta[i].time;
        n++;
    }
    free(t);
    free(m);
    *out = v;
    return n;
}

static int by_at(const void *a, const void *b)
{
    const Sug *x = a, *y = b;
    return x->at < y->at ? -1 : x->at > y->at;
}

static void sug_bar(void);

static int seen_in(const char *s)       /* more than spaces */
{
    return s[strspn(s, " \t\n")] != 0;
}

/* the editor anew: the file's text with these changes laid in (sorted, none over another), as whole sentences */
static void lay_in(const char *ft, Sug *words, int n_words)
{
    if (n_words)
        qsort(words, (size_t) n_words, sizeof *words, by_at);
    Sug *s;
    int n = sug_sentences(ft, words, n_words, &s);
    size_t fl = strlen(ft), cap = fl + 1;
    for (int i = 0; i < n; i++)
        cap += strlen(s[i].new_);
    char *doc = malloc(cap);
    SxCodeMark *m = calloc((size_t) (2 * n + 1), sizeof *m);
    smeta_free();
    W.n_sug = 0;
    W.smeta = calloc((size_t) (n ? n : 1), sizeof *W.smeta);
    if (!doc || !m || !W.smeta) {
        free(doc);
        free(m);
        sug_free(s, n);
        return;
    }
    size_t pos = 0, d = 0;
    int k = 0;
    for (int i = 0; i < n; i++) {
        size_t ol = strlen(s[i].old);
        if (s[i].at < pos || s[i].at + ol > fl)
            continue;                   /* over the one before, or not there */
        memcpy(doc + d, ft + pos, s[i].at - pos);
        d += s[i].at - pos;
        int small = sug_small(&s[i]), hide = seen_in(s[i].old) && seen_in(s[i].new_);
        W.smeta[k].flip = s[i].flip && hide;
        if (W.smeta[k].flip) {          /* a click showed the old ones: only they stand there */
            hide = 0;
            W.smeta[k].hidn = strdup(s[i].new_);
        }
        if (hide) {                     /* only the new words stand there */
            m[2 * k] = (SxCodeMark) { d, d, SX_MARK_OLD | SX_MARK_ID(2 * k + 1) };
            W.smeta[k].hid = strdup(s[i].old);
        } else {
            m[2 * k] = (SxCodeMark) { d, d + ol, SX_MARK_OLD | SX_MARK_ID(2 * k + 1) };
            memcpy(doc + d, ft + s[i].at, ol);
            d += ol;
        }
        size_t nl = W.smeta[k].flip ? 0 : strlen(s[i].new_);
        m[2 * k + 1] = (SxCodeMark) { d, d + nl, (small ? SX_MARK_NEW : SX_MARK_TEXT) | SX_MARK_ID(2 * k + 2) };
        memcpy(doc + d, s[i].new_, nl);
        d += nl;
        pos = s[i].at + ol;
        snprintf(W.smeta[k].by, sizeof W.smeta[k].by, "%s", s[i].by);
        W.smeta[k].time = s[i].time;
        k++;
    }
    memcpy(doc + d, ft + pos, fl - pos);
    d += fl - pos;
    doc[d] = 0;
    W.loading = 1;
    new_text(doc);
    W.n_sug = k;                        /* (marks_put asks hidden()) */
    marks_put(m, 2 * k);
    W.loading = 0;
    W.cur_sug = k ? 0 : -1;
    free(doc);
    free(m);
    sug_free(s, n);
    sug_bar();
}

/* the chapter's file text with its saved changes (those still to be found) into the editor */
static int lay_in_saved(const WrProject *p, const char *file, const char *ft)
{
    Sug *s;
    int n = sug_load(p, file, ft, &s), k = 0, gone = 0;
    for (int i = 0; i < n; i++) {
        long at = sug_locate(ft, &s[i]);
        if (at < 0) {
            gone++;
            free(s[i].old);
            free(s[i].new_);
            continue;
        }
        s[i].at = (size_t) at;
        s[k++] = s[i];
    }
    lay_in(ft, s, k);
    sug_free(s, k);
    return gone;
}

static void show_status(const char *note)
{
    if (!W.status)
        return;
    if (!*W.file) {
        sx_label_set(W.status, project() ? "" : _("No project yet: New project… or Import…"));
        return;
    }
    char *now = chapter_text(), c[32], t[32], line[400];
    text_commas(wr_words(wr_body_of(now ? now : "")), c, sizeof c);
    text_commas(W.total, t, sizeof t);
    int unsaved = now && W.saved_text && strcmp(now, W.saved_text);
    snprintf(line, sizeof line, _("This chapter %s words · all chapters %s words · %s"), c, t,
             note ? note : unsaved ? _("not saved yet: within a minute, or Ctrl+S") : _("saved"));
    sx_label_set(W.status, line);
    free(now);
}

/* ---- saving ---- */
static void save_due(SxApp *app, void *d);

/* The editor's text into its file (no commit). 0: it couldn't be written, what was typed is only here */
static int save(void)
{
    if (W.save_timer) {
        sx_after_cancel(W.app, W.save_timer);
        W.save_timer = 0;
    }
    WrProject *p = project();
    if (!p || !*W.file)
        return 1;
    char *text = chapter_text();
    if (text && (!W.saved_text || strcmp(text, W.saved_text))) {
        int err = wr_save_chapter(p, W.file, text);
        if (err) {
            char m[300];
            snprintf(m, sizeof m, _("The chapter could not be saved: %s"), strerror(err));
            show_status(m);
            free(text);
            W.save_timer = sx_after(W.app, SAVE_EVERY, save_due, NULL);     /* tried again by itself */
            W.save_err = err;
            return 0;
        }
        W.total += wr_words(wr_body_of(text)) - wr_words(wr_body_of(W.saved_text ? W.saved_text : ""));
        free(W.saved_text);
        W.saved_text = text;
        W.uncommitted = 1;
        text = NULL;
    }
    free(text);
    Sug *s;                             /* the changes waiting, as they are now */
    int n = sug_now(&s);
    sug_save(p, W.file, W.saved_text ? W.saved_text : "", s, n);
    sug_free(s, n);
    show_status(NULL);
    return 1;
}

static void say_error(char *error)
{
    if (error && *error)
        show_status(error);
    free(error);
}

/* Save, and with git on make the commit for what was done. Called when leaving a chapter, the
 * project or the window, and by Ctrl+S. 0: not saved, so stay */
static int leave(const char *note)
{
    if (!save())
        return 0;
    WrProject *p = project();
    if (p && W.uncommitted) {
        char title[300];
        wr_title_of(W.saved_text ? W.saved_text : "", W.file, title, sizeof title);
        say_error(wr_commit(p, title));
        W.uncommitted = 0;
    }
    if (note)
        show_status(note);
    return 1;
}

/* ---- the chapters ---- */
static void fill_list(const char *select);

/* ---- the bar over the editor while changes wait: ◀ ▶ Take all, Dismiss all, how many ---- */
static void sug_bar(void)
{
    if (!W.s_lbl)
        return;
    int nk, left = 0;                   /* those deleted by hand don't count */
    SxCodeMark *mk = marks_now(&nk);
    for (int i = 0; mk && 2 * i + 1 < nk; i++)
        left += !nothing_left(i, mk);
    free(mk);
    SxWidget *all[] = { W.s_prev, W.s_next, W.s_take_all, W.s_no_all, W.s_lbl };
    for (int i = 0; i < 5; i++)
        sx_widget_show(all[i], left > 0);
    if (left) {
        if (W.cur_sug < 0 || W.cur_sug >= W.n_sug)
            W.cur_sug = 0;
        char line[120];
        snprintf(line, sizeof line, ngettext("%d change waiting", "%d changes waiting", (unsigned long) left), left);
        sx_label_set(W.s_lbl, line);
    }
    mark_now();
    if (W.win)
        sx_window_relayout(W.win);
}

static void sug_go(int i)               /* to change i: the cursor there, in view */
{
    if (!W.n_sug) {                     /* none left: the bar goes */
        sug_bar();
        return;
    }
    int nm, step = i < W.cur_sug ? -1 : 1;
    SxCodeMark *m = marks_now(&nm);
    i = (i % W.n_sug + W.n_sug) % W.n_sug;
    for (int k = 0; m && k < W.n_sug && 2 * i + 1 < nm && nothing_left(i, m); k++)
        i = ((i + step) % W.n_sug + W.n_sug) % W.n_sug;     /* one deleted by hand: on to the next */
    W.cur_sug = i;
    W.note_now = -1;
    if (2 * W.cur_sug + 1 < nm) {
        SxCodeMark *a = &m[2 * W.cur_sug], *b = &m[2 * W.cur_sug + 1];
        size_t from = a->from < b->from ? a->from : b->from, to = b->to > a->to ? b->to : a->to;
        sx_textbox_select_bytes(W.editor, to, to);      /* all of it in view; nothing selected, a key would replace it */
        sx_textbox_select_bytes(W.editor, from, from);
    }
    free(m);
    sug_bar();
}

/* change i gone from the list (its text as it is now) */
static void sug_drop(int i)
{
    int nm;
    SxCodeMark *m = marks_now(&nm);
    free(W.smeta[i].hid), free(W.smeta[i].hidn);
    if (i < W.n_sug - 1)
        memmove(&W.smeta[i], &W.smeta[i + 1], sizeof *W.smeta * (size_t) (W.n_sug - i - 1));
    W.n_sug--;
    W.smeta[W.n_sug].hid = W.smeta[W.n_sug].hidn = NULL;    /* (moved, or freed) */
    if (m && 2 * i + 1 < nm) {          /* (after smeta: the words are looked for with it) */
        memmove(&m[2 * i], &m[2 * i + 2], sizeof *m * (size_t) (nm - 2 * i - 2));
        marks_put(m, nm - 2);
    }
    free(m);
    W.sug_decided = 1;
    if (W.cur_sug >= W.n_sug)
        W.cur_sug = W.n_sug - 1;
}

static void typed(SxWidget *w, void *d);

/* ---- Take and No taken back: Ctrl+Z in the text would bring the words again, but not the change ---- */
static void back_free(int i)
{
    free(W.back[i].text);
    free(W.back[i].after);
    sug_free(W.back[i].s, W.back[i].n);
}

static void back_forget(void)
{
    while (W.n_back)
        back_free(--W.n_back);
}

static void back_note(void)             /* before a decision */
{
    enum { MOST = sizeof W.back / sizeof *W.back };
    if (W.n_back == MOST) {
        back_free(0);
        memmove(W.back, W.back + 1, sizeof *W.back * (size_t) (--W.n_back));
    }
    W.back[W.n_back].text = chapter_text();
    W.back[W.n_back].after = NULL;
    W.back[W.n_back].cur = W.cur_sug;
    W.back[W.n_back].n = sug_now(&W.back[W.n_back].s);
    W.n_back++;
}

static void back_noted(void)            /* and after it */
{
    if (W.n_back)
        W.back[W.n_back - 1].after = chapter_text();
    sx_textbox_undo_forget(W.editor);
}

static int back_take(void)              /* Ctrl+Z: 1 when that was a decision */
{
    if (!W.n_back || sx_textbox_undo_steps(W.editor))
        return 0;                       /* typed since: that first */
    int i = --W.n_back, cur = W.back[i].cur;
    char *now = chapter_text();
    int same = now && W.back[i].after && W.back[i].text && !strcmp(now, W.back[i].after);
    free(now);
    if (same) {
        review_leave();
        lay_in(W.back[i].text, W.back[i].s, W.back[i].n);
        review_chapter_changed();
        W.uncommitted = 1;
        typed(W.editor, NULL);
        sug_go(cur);
    }
    back_free(i);
    if (!same)
        back_forget();
    return same;
}

/* take (its old text goes) or decline (its new text goes) change i */
static void sug_decide(int i, int take)
{
    int nm;
    SxCodeMark *m = marks_now(&nm);
    if (i < 0 || 2 * i + 1 >= nm) {
        free(m);
        return;
    }
    SxCodeMark gone = take ? m[2 * i] : m[2 * i + 1];
    const char *put = take ? hidden_new(i, m) : hidden(i, m);   /* the words that count and aren't there */
    free(m);
    if (!W.bulk)
        back_note();
    char *back = put ? strdup(put) : NULL;
    if (gone.to > gone.from || back)
        sx_textbox_replace_bytes(W.editor, gone.from, gone.to, back ? back : "");
    free(back);
    sug_drop(i);
    if (!W.bulk)
        back_noted();
    typed(W.editor, NULL);              /* saved as typing is */
    sug_go(W.cur_sug);
}

static void s_prev_clicked(SxWidget *w, void *d) { (void) w; (void) d; sug_go(W.cur_sug - 1); sx_window_focus(W.win, W.editor); }
static void s_next_clicked(SxWidget *w, void *d) { (void) w; (void) d; sug_go(W.cur_sug + 1); sx_window_focus(W.win, W.editor); }

static void width_put(const char *key, int width)
{
    char v[16] = "";
    if (width)
        snprintf(v, sizeof v, "%d", width);
    talk_state_put(key, v);
}

static int stored(int px)
{
    return (int) (sx_to_pt(W.app, px) / SX_STORED + 0.5);
}

/* ---- Edit…: the version that is shown (the click chose it), its whole sentence, in a window of its own. Take it: what
 * stands there then goes into the chapter, the change is done. The window stays open while others are decided or
 * another chapter is shown: the change is looked for again by its words ---- */
static struct {
    SysDialog *d;
    SxWidget *text;
    char file[16], *project;            /* whose chapter it is */
    char *old, *new_, *pre, *post;      /* the change; a small one: what its sentence has before and after it */
    int nth, alike;                     /* the same change may wait in several places: which of them (from 0), of how many */
    int (*key)(SxWindow *w, KeySym ks, unsigned state, void *data);     /* the dialog's own keys */
} E;

static void edit_forget(void)
{
    free(E.project), free(E.old), free(E.new_), free(E.pre), free(E.post);
    memset(&E, 0, sizeof E);
}

static void edit_gone(SysDialog *d, void *data)
{
    (void) data;
    SxWindow *win = form_window(sys_dialog_form(d));
    width_put("edit-width", stored(win->w));
    width_put("edit-height", stored(win->h));
    if (d == E.d)                       /* another change's window may be there already */
        edit_forget();
}

/* from a to b in the file's text ft: change j, with the rest of its sentence when it is a small one (never into the
 * change before or after it) */
static void edit_span(const char *ft, const Sug *v, int n, int j, size_t *a, size_t *b)
{
    size_t at = v[j].at, end = at + strlen(v[j].old), from = at, to = end;
    if (sug_small(&v[j]))
        sug_sentence(ft, at, end, &from, &to);
    size_t lo = j ? v[j - 1].at + strlen(v[j - 1].old) : 0, hi = j + 1 < n ? v[j + 1].at : strlen(ft);
    from = from < lo ? lo : from;
    to = to > hi ? hi : to;
    *a = from < at ? from : at;
    *b = to > end ? to : end;
}

static int edit_same(const char *ft, const Sug *v, int n, int j)
{
    size_t a, b, at = v[j].at, end = at + strlen(v[j].old);
    if (strcmp(v[j].old, E.old) || strcmp(v[j].new_, E.new_))
        return 0;
    edit_span(ft, v, n, j, &a, &b);
    return at - a == strlen(E.pre) && !strncmp(ft + a, E.pre, at - a) && b - end == strlen(E.post) && !strncmp(ft + end, E.post, b - end);
}

/* where it is among v, -1: gone. One of several alike was decided meanwhile: nobody knows which, so gone too, not guessed */
static int edit_find(const char *ft, const Sug *v, int n)
{
    int at = -1, k = 0;
    for (int j = 0; j < n; j++)
        if (edit_same(ft, v, n, j) && k++ == E.nth)
            at = j;
    return k == E.alike ? at : -1;
}

static void edit_take(SxWidget *w, void *data)
{
    (void) w, (void) data;
    WrProject *p = project();
    char *ft = p && E.project && !strcmp(p->id, E.project) && !strcmp(W.file, E.file) ? chapter_text() : NULL;
    Sug *v = NULL;
    int n = ft ? sug_now(&v) : 0, j = ft ? edit_find(ft, v, n) : -1;
    if (j < 0) {
        sys_dialog_status(E.d, _("This change is gone. Your text stays here."));
        sug_free(v, n);
        free(ft);
        return;
    }
    size_t a, b;
    edit_span(ft, v, n, j, &a, &b);
    size_t lead = a + strspn(ft + a, " \t\n"), trail = b;       /* the spaces and line ends around it stay the chapter's */
    lead = lead > b ? a : lead;
    while (trail > lead && strchr(" \t\n", ft[trail - 1]))
        trail--;
    char *mine = strdup(sx_textbox_get(E.text)), *put = mine ? sx_trim(mine) : NULL, *doc = NULL;
    if (put && asprintf(&doc, "%.*s%s%s", (int) lead, ft, put, ft + (*put ? trail : b)) < 0)
        doc = NULL;
    free(mine);
    if (doc) {
        long more = (long) strlen(doc) - (long) strlen(ft);
        int top = sx_textbox_top(W.editor);
        back_note();                    /* one step for Ctrl+Z */
        review_leave();
        free(v[j].old), free(v[j].new_);
        memmove(&v[j], &v[j + 1], sizeof *v * (size_t) (--n - j));
        for (int k = j; k < n; k++)
            v[k].at = (size_t) ((long) v[k].at + more);
        lay_in(doc, v, n);
        W.sug_decided = 1;
        W.uncommitted = 1;
        back_noted();
        review_chapter_changed();
        typed(W.editor, NULL);          /* saved as typing is */
        file_select(lead, lead);        /* what's in view stays; then on to the next one, as after Take */
        sx_textbox_set_top(W.editor, top);
        sug_go(j < W.n_sug ? j : W.n_sug - 1);
    }
    sug_free(v, n);
    free(ft);
    if (doc)
        sys_dialog_close(E.d);
    free(doc);
}

static void edit_cancel(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static int edit_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    if ((ks == XK_Return || ks == XK_KP_Enter) && state & ControlMask) {
        edit_take(NULL, NULL);
        return 1;
    }
    return E.key ? E.key(w, ks, state, data) : 0;
}

static void s_edit_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (E.d && sys_dialog_changed(E.d)) {       /* one is open and not taken: that one first */
        sys_dialog_raise(E.d);
        sys_dialog_leave(E.d);
        return;
    }
    if (E.d) {
        sys_dialog_close(E.d);          /* closed after this event: edit_gone() comes when the next one is open */
        edit_forget();
    }
    WrProject *p = project();
    int nm, j = 0, n;
    SxCodeMark *m = marks_now(&nm);
    for (int k = 0; m && k < W.cur_sug && 2 * k + 1 < nm; k++)
        j += !nothing_left(k, m);
    free(m);
    char *ft = chapter_text();
    Sug *v;
    n = sug_now(&v);
    if (!p || !ft || j >= n) {
        sug_free(v, n);
        free(ft);
        return;
    }
    size_t a, b, at = v[j].at, end = at + strlen(v[j].old);
    edit_span(ft, v, n, j, &a, &b);
    E.pre = strndup(ft + a, at - a);
    E.post = strndup(ft + end, b - end);
    E.old = strdup(v[j].old);
    E.new_ = strdup(v[j].new_);
    E.project = strdup(p->id);
    snprintf(E.file, sizeof E.file, "%s", W.file);
    for (int k = 0; k < n; k++)
        if (edit_same(ft, v, n, k)) {
            E.nth += k < j;
            E.alike++;
        }
    char *all = NULL;                   /* the old one: when that is shown, or there are only words to go */
    if (asprintf(&all, "%s%s%s", E.pre, v[j].flip || !seen_in(v[j].new_) ? E.old : E.new_, E.post) < 0)
        all = NULL;
    sug_free(v, n);
    free(ft);
    char kept[2][16];
    talk_state_get("edit-width", kept[0], sizeof kept[0]);
    talk_state_get("edit-height", kept[1], sizeof kept[1]);
    int ww = atoi(kept[0]), wh = atoi(kept[1]);
    E.d = sys_dialog_new(N_("Edit"), NULL, ww > 0 && ww < 10000 ? ww * SX_STORED : 510, wh > 0 && wh < 10000 ? wh * SX_STORED : 240,
                         edit_gone, NULL);
    if (!E.d) {
        free(all);
        edit_forget();
        return;
    }
    SysForm *f = sys_dialog_form(E.d);
    SxWindow *win = form_window(f);
    form_full_width(f);
    E.text = sx_textbox_new(win, all ? sx_trim(all) : "", 5);
    free(all);
    sx_textbox_wrap(E.text, 1);
    form_fill_down(f, E.text, 75);
    sys_dialog_button(E.d, N_("Cancel"), SX_BUTTON_NORMAL, edit_cancel);
    sx_widget_tip(sys_dialog_button(E.d, N_("Take it"), SX_BUTTON_ACCENT, edit_take), "Ctrl+Enter");
    E.key = win->on_key;
    win->on_key = edit_key;
    sys_dialog_ready(E.d);
    sys_dialog_asks(E.d, NULL);
    sys_dialog_near_pointer(E.d);
    sx_window_focus(win, E.text);
}

static void all_answer(int button, void *d)
{
    int take = (int) (intptr_t) d;
    if (button != 1)
        return;
    back_note();
    W.bulk = 1;                         /* the words aren't looked for again each time */
    while (W.n_sug)
        sug_decide(W.n_sug - 1, take);
    W.bulk = 0;
    back_noted();
}

static void sug_all(int take)
{
    if (!W.n_sug)
        return;
    if (W.sug_decided) {                /* deciding one by one already: no question */
        all_answer(1, (void *) (intptr_t) take);
        return;
    }
    char q[200];
    snprintf(q, sizeof q, take ? _("Take all %d changes?") : _("Decline all %d changes?"), W.n_sug);
    static const char *const B[] = { N_("Cancel"), N_("Yes") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    sx_ask(W.app, W.win, take ? _("Take all") : _("Dismiss all"), q, b, 2, all_answer, (void *) (intptr_t) take);
}

/* ---- a click on a change: its old text, its new one; a right click: Take the new, Keep the old, Edit… ---- */
static int change_of(int mark)          /* which change a mark belongs to, -1: none */
{
    int nm, i = mark - W.n_note, found = -1;
    if (i < 0)
        return -1;
    SxCodeMark *m = marks_now(&nm);
    if (i < nm) {
        found = i / 2;
    } else {                            /* a changed word: the sentence it is in */
        int k;
        SxCodeMark *all = marks_all(&k);
        for (int j = 0; all && mark < k && 2 * j + 1 < nm && found < 0; j++)
            if (all[mark].from >= m[2 * j + 1].from && all[mark].to <= m[2 * j + 1].to)
                found = j;
        free(all);
    }
    free(m);
    return found < W.n_sug ? found : -1;
}

/* a click on a change: its old text stands there instead of the new one, or the new one again. Nothing is decided by it */
static int change_clicked(SxWidget *w, int mark, int click, void *d)
{
    (void) d;
    int i = change_of(mark), nm;
    SxCodeMark *m = i >= 0 ? marks_now(&nm) : NULL;
    int can = m && (hidden(i, m) || hidden_new(i, m));
    free(m);
    if (!can || !click)
        return can;
    int top = sx_textbox_top(w);
    m = marks_now(&nm);
    if (!m)
        return 0;
    int flip = !W.smeta[i].flip;
    SxCodeMark own[2] = { m[2 * i], m[2 * i + 1] };
    const SxCodeMark is = own[flip];
    char *put = strdup(flip ? W.smeta[i].hid : W.smeta[i].hidn), *was = strndup(sx_textbox_get(w) + is.from, is.to - is.from);
    free(m);
    if (!put || !was) {
        free(put), free(was);
        return 0;
    }
    review_leave();
    size_t n = strlen(put);
    own[0].from = 0, own[0].to = flip ? n : 0;          /* the old one stands there, the new one is empty behind it */
    own[1].from = flip ? n : 0, own[1].to = n;          /* or the old one empty before the new one */
    sx_textbox_swap_bytes(w, is.from, is.to, put, own, 2);
    free(W.smeta[i].hid), free(W.smeta[i].hidn);
    W.smeta[i].hid = flip ? NULL : was;
    W.smeta[i].hidn = flip ? was : NULL;
    W.smeta[i].flip = flip;
    m = marks_now(&nm);                 /* (they are right, the coloured words aren't yet) */
    if (m)
        marks_put(m, nm);
    free(m);
    free(put);
    review_chapter_changed();
    sug_go(i);
    sx_textbox_set_top(w, top);         /* what's in view stays */
    return 1;
}

static void s_edit_clicked(SxWidget *w, void *d);
static int MENU_SUG;

static void change_chosen(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int what = (int) (intptr_t) d;
    if (MENU_SUG >= W.n_sug)
        return;
    W.cur_sug = MENU_SUG;
    if (what == 2)
        s_edit_clicked(NULL, NULL);
    else
        sug_decide(MENU_SUG, what == 0);
}

static void change_menu_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void change_menu_for(int i)
{
    MENU_SUG = i;
    sug_go(i);                          /* the cursor there too, or the bar goes back to where it is */
    SxMenu *m = sx_menu_new(W.app);
    static const char *const T[] = { N_("Take the new"), N_("Keep the old"), N_("Edit…") };    /* whichever is shown */
    for (int k = 0; k < 3; k++)
        sx_menu_add(m, _(T[k]), change_chosen, (void *) (intptr_t) k);
    sx_menu_on_done(m, change_menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void change_menu(SxWidget *w, const char *url, void *d)
{
    (void) url, (void) d;
    int i = change_of(sx_textbox_mark_at_pointer(w));
    if (i >= 0)
        change_menu_for(i);
}

static void s_take_all_clicked(SxWidget *w, void *d) { (void) w; (void) d; sug_all(1); }
static void s_no_all_clicked(SxWidget *w, void *d) { (void) w; (void) d; sug_all(0); }

/* the change the cursor is in becomes the current one (looked at a few times a second) */
static void sug_tick(SxApp *app, void *d)
{
    (void) d;
    W.sug_timer = 0;
    if (!W.win)
        return;
    if (W.n_sug) {
        size_t a, b;
        sx_textbox_selection(W.editor, &a, &b);
        int nm;
        SxCodeMark *m = marks_now(&nm);
        int in = -1;                    /* where one ends and the next begins: the next */
        for (int i = 0; 2 * i + 1 < nm; i++)
            if (a >= m[2 * i].from && (a < m[2 * i + 1].to || (in < 0 && a == m[2 * i + 1].to)))
                in = i;
        free(m);
        if (in >= 0 && in != W.cur_sug) {
            W.cur_sug = in;
            W.note_now = -1;
            sug_bar();
        }
    }
    W.sug_timer = sx_after(app, 400, sug_tick, NULL);
}

/* new changes for the open chapter (file places; from the talk): with those waiting, in order;
 * how many went in */
static int sug_add(Sug *s, int n)
{
    int added = 0;
    if (!*W.file || !n)
        return 0;
    char *ft = chapter_text();
    Sug *old;
    int k = sug_now(&old);
    Sug *all = calloc((size_t) (k + n), sizeof *all);
    if (!all || !ft) {
        free(all);
        free(ft);
        sug_free(old, k);
        return 0;
    }
    memcpy(all, old, sizeof *all * (size_t) k);
    for (int i = 0; i < n; i++) {           /* over one waiting: left out */
        int over = 0;
        for (int j = 0; j < k && !over; j++) {
            size_t a1 = all[j].at, a2 = a1 + strlen(all[j].old), b1 = s[i].at, b2 = b1 + strlen(s[i].old);
            over = b1 < a2 && a1 < b2 ? 1 : (b1 == b2 && b1 > a1 && b1 < a2);
        }
        if (over)
            continue;
        all[k].at = s[i].at;
        all[k].old = strdup(s[i].old);
        all[k].new_ = strdup(s[i].new_);
        snprintf(all[k].by, sizeof all[k].by, "%s", s[i].by);
        all[k].time = s[i].time;
        k++;
        added++;
    }
    size_t a, b;
    sx_textbox_selection(W.editor, &a, &b);
    size_t cur = to_file(a);
    review_leave();
    back_forget();
    lay_in(ft, all, k);
    review_chapter_changed();           /* its lines again */
    sug_free(all, k);
    free(old);
    free(ft);
    sx_textbox_select_bytes(W.editor, cur, cur);
    W.uncommitted = 1;
    save();
    return added;
}

static void cast_refresh(void);

static void open_chapter(int row)
{
    WrProject *p = project();
    review_leave();                     /* its notes as they are, while the text is still there */
    W.loading = 1;
    back_forget();
    smeta_free();
    W.n_sug = 0;
    free(W.saved_text);
    W.saved_text = NULL;
    int gone = 0;
    if (!p || row < 0 || row >= p->n) {
        *W.file = 0;
        new_text("");
        W.n_sug = 0;
        sug_bar();
    } else {
        snprintf(W.file, sizeof W.file, "%s", p->ch[row].file);
        if (!wr_chapter_there(p, W.file)) {     /* there, but unreadable: not shown as empty, or that is saved over it */
            char m[300];
            snprintf(m, sizeof m, _("Can't read %s."), W.file);
            *W.file = 0;
            new_text("");
            W.n_sug = 0;
            sug_bar();
            sx_widget_disable(W.editor, 1);
            W.loading = 0;
            show_status(NULL);
            sx_label_set(W.status, m);
            review_chapter_changed();
            cast_refresh();
            return;
        }
        W.saved_text = wr_chapter(p, W.file);
        gone = lay_in_saved(p, W.file, W.saved_text ? W.saved_text : "");   /* its changes waiting */
        sx_button_set_text(W.done, p->ch[row].done ? _("Back to draft") : _("Done"));
    }
    W.sug_decided = 0;
    sx_widget_disable(W.editor, !*W.file);
    W.loading = 0;
    memtab_chapter_changed();
    review_chapter_changed();
    cast_refresh();
    if (gone) {
        char m[200];
        snprintf(m, sizeof m, _("%d changes waiting weren't in the text any more (changed outside)"), gone);
        show_status(m);
    } else {
        show_status(NULL);
    }
    talk_chapter_changed();
}

/* a chapter's line in the list (its text given), a long title cut so the rest fits; remembered: the story has a memory */
static char *label_of(const WrProject *p, int i, const char *text, int remembered)
{
    char title[300], fit[300], words[32], notes[100] = "", *line = NULL;
    text_commas(wr_words(wr_body_of(text)), words, sizeof words);
    wr_title_of(text, _("untitled"), title, sizeof title);
    int ms = remembered ? mem_state(p, p->ch[i].file, text) : MEM_OK, n = review_open(p->ch[i].file);
    if (n)
        snprintf(notes, sizeof notes, ngettext(" · %d note", " · %d notes", (unsigned long) n), n);
    snprintf(fit, sizeof fit, "%s", title);
    for (int again = 0; again < 2; again++) {
        free(line);
        char *l = NULL;
        line = NULL;
        if (asprintf(&l, _("%d. %s%s · %s words · %s%s"), i + 1, p->ch[i].done ? "✓ " : "", fit, words,
                     p->ch[i].done ? _("done") : _("draft"),
                     ms == MEM_NONE ? _(" · not in memory") : ms == MEM_OUTDATED ? _(" · memory outdated") : "") < 0)
            return strdup("");
        if (asprintf(&line, "%s%s", l, notes) < 0)
            line = NULL;
        free(l);
        if (!line)
            return strdup("");
        XftFont *f = W.app->font;
        int over = sx_text_width(W.app, f, line) - sx_pt(W.app, 225 - 2 * 10.5), tw = sx_text_width(W.app, f, title);
        if (over <= 0)
            break;
        sx_text_fit(W.app, f, title, tw - over > sx_pt(W.app, 45) ? tw - over : sx_pt(W.app, 45), fit, sizeof fit);
    }
    return line;
}

static void fill_list(const char *select)
{
    WrProject *p = project();
    for (int i = 0; i < W.nlabels; i++)
        free(W.labels[i]);
    free(W.labels);
    W.labels = NULL;
    W.nlabels = 0;
    W.total = 0;
    int sel = -1;
    if (p) {
        W.labels = calloc((size_t) (p->n ? p->n : 1), sizeof *W.labels);
        int remembered = mem_any(p);    /* the memory's marks only once there's a note */
        for (int i = 0; W.labels && i < p->n; i++) {
            char *text = wr_chapter(p, p->ch[i].file);
            W.total += wr_words(wr_body_of(text));
            W.labels[i] = label_of(p, i, text, remembered);
            free(text);
            if (select && !strcmp(select, p->ch[i].file))
                sel = i;
        }
        W.nlabels = p->n;
    }
    if (sel < 0 && p && p->n)
        sel = 0;
    sx_list_set_items(W.list, (const char *const *) W.labels, W.nlabels, sel);
    int has = p != NULL;
    sx_widget_disable(W.new_ch, !has);
    sx_widget_disable(W.del_ch, !has || !p->n);
    sx_widget_disable(W.up, !has || !p->n);
    sx_widget_disable(W.down, !has || !p->n);
    sx_widget_disable(W.done, !has || !p->n);
    sx_widget_disable(W.cast, !has || !p->n);
    sx_widget_disable(W.post_btn, !has || !p->n);
    open_chapter(sel);
}

/* the label of the open chapter, after typing has paused */
static void counted(SxApp *app, void *d)
{
    (void) app;
    (void) d;
    W.count_timer = 0;
    WrProject *p = project();
    int row = sx_list_get(W.list);
    if (!p || row < 0 || row >= W.nlabels || !*W.file)
        return;
    review_typed();
    char *text = chapter_text();
    free(W.labels[row]);
    W.labels[row] = label_of(p, row, text ? text : "", mem_any(p));
    sx_list_set_items(W.list, (const char *const *) W.labels, W.nlabels, row);
    show_status(NULL);
    free(text);
}

static void save_due(SxApp *app, void *d)
{
    (void) app;
    (void) d;
    W.save_timer = 0;
    save();
}

/* after typing: the bar, when a change was deleted by hand or came back (Ctrl+Z); the accents in a new sentence, when they
 * went with what was deleted and the sentence is there again */
static void changes_followed(void)
{
    static int was = -1, steps;
    int nm, k, left = 0, now = sx_textbox_undo_steps(W.editor), lost = now < steps;     /* (fewer: Ctrl+Z) */
    steps = now;
    SxCodeMark *m = marks_now(&nm), *all = marks_all(&k);
    for (int i = 0; m && 2 * i + 1 < nm; i++)
        left += !nothing_left(i, m);
    for (int i = W.n_note + nm; all && i < k; i++)
        lost |= all[i].to <= all[i].from && SX_MARK_KIND(all[i].kind) != SX_MARK_GAP;
    if (lost && m)
        marks_put(m, nm);
    free(all);
    free(m);
    if (left != was || lost)
        sug_bar();
    was = left;
}

/* Every keystroke: as little as possible. The save comes within a minute, the counts when you pause. */
static void typed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (W.loading || !*W.file)
        return;
    if (W.n_sug && !W.bulk)
        changes_followed();
    if (!W.save_timer)
        W.save_timer = sx_after(W.app, SAVE_EVERY, save_due, NULL);
    if (W.count_timer)
        sx_after_cancel(W.app, W.count_timer);
    W.count_timer = sx_after(W.app, COUNT_AFTER, counted, NULL);
}

static void picked_chapter(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    int row = sx_list_get(W.list);
    WrProject *p = project();
    if (!p || row < 0 || row >= p->n || !strcmp(p->ch[row].file, W.file))
        return;
    if (!leave(NULL)) {                 /* not saved: this one stays open, and picked */
        for (int i = 0; i < p->n; i++)
            if (!strcmp(p->ch[i].file, W.file))
                sx_list_set(W.list, i);
        return;
    }
    open_chapter(row);
}

static void new_chapter_answer(int button, const char *text, void *d)
{
    (void) d;
    WrProject *p = project();
    if (button != 1 || !p)
        return;
    char title[300], file[16];
    snprintf(title, sizeof title, "%s", text ? text : "");
    sx_trim(title);
    if (wr_add_chapter(p, *title ? title : _("Untitled"), "", *W.file ? W.file : NULL, file, sizeof file) == 0) {
        fill_list(file);
        sx_window_focus(W.win, W.editor);
    }
}

static void new_chapter(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    WrProject *p = project();
    if (!p || !leave(NULL))
        return;
    char value[64];
    snprintf(value, sizeof value, _("Chapter %d"), p->n + 1);
    static const char *const B[] = { N_("Cancel"), N_("Add") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    sx_ask_text(W.app, W.win, _("New chapter"), _("Title:"), value, -1, b, 2, new_chapter_answer, NULL);
}

static void delete_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    (void) d;
    WrProject *p = project();
    if (button != 1 || !p || !*W.file || !save())
        return;
    char title[300], *now = chapter_text();
    wr_title_of(now ? now : "", W.file, title, sizeof title);
    free(now);
    int row = sx_list_get(W.list);
    review_drop(W.file);
    wr_delete_chapter(p, W.file);
    char msg[400];
    snprintf(msg, sizeof msg, "Deleted %s", title);
    say_error(wr_commit(p, msg));
    *W.file = 0;
    W.uncommitted = 0;
    fill_list(row > 0 && row - 1 < p->n ? p->ch[row - 1].file : NULL);
}

static void delete_chapter(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!*W.file)
        return;
    char *now = chapter_text(), title[300], text[500];
    wr_title_of(now ? now : "", W.file, title, sizeof title);
    free(now);
    snprintf(text, sizeof text, _("Delete \"%s\"?\n(It goes to the project's .trash folder.)"), title);
    static const char *const B[] = { N_("Cancel"), N_("Delete") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(W.app, W.win, _("Delete"), text, b, 2, &o, delete_answer, NULL);
}

static void move(int step)
{
    WrProject *p = project();
    if (!p || !*W.file || !save())
        return;
    char keep[16];
    snprintf(keep, sizeof keep, "%s", W.file);
    wr_move_chapter(p, keep, step);
    W.loading = 1;
    fill_list(keep);
    W.loading = 0;
}

static void up_clicked(SxWidget *w, void *d) { (void) w; (void) d; move(-1); }
static void down_clicked(SxWidget *w, void *d) { (void) w; (void) d; move(1); }

static void done_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    WrProject *p = project();
    if (!p || !*W.file || !save())
        return;
    int done = 0;
    for (int i = 0; i < p->n; i++)
        if (!strcmp(p->ch[i].file, W.file))
            done = !p->ch[i].done;
    char keep[16];
    snprintf(keep, sizeof keep, "%s", W.file);
    wr_set_status(p, keep, done);
    fill_list(keep);
}

/* ---- Cast…: who is in the open chapter, beside the window ---- */
static char cast_for[2][128];           /* the project and chapter it shows */

static void cast_answer(const char *labels, void *d)
{
    (void) d;
    WrProject *p = project();
    if (!p || strcmp(p->id, cast_for[0]) || strcmp(W.file, cast_for[1]))
        return;
    wr_set_cast(p, cast_for[1], labels);
    wr_write(p);
}

/* the open chapter's cast in the window, if it's open; no chapter or an empty cast page: closed */
static void cast_refresh(void)
{
    if (!cast_is_open())
        return;
    WrProject *p = project();
    char *all = p && *W.file ? mem_cast(p, NULL) : NULL;
    if (!all || !*all) {
        free(all);
        cast_close();
        return;
    }
    char *text = chapter_text(), *chosen = wr_cast(p, W.file), *named = mem_cast(p, text ? text : ""), title[300];
    wr_title_of(text ? text : "", _("untitled"), title, sizeof title);
    snprintf(cast_for[0], sizeof cast_for[0], "%s", p->id);
    snprintf(cast_for[1], sizeof cast_for[1], "%s", W.file);
    cast_show(title, all, chosen ? chosen : named ? named : "", named, !chosen);
    free(named);
    free(chosen);
    free(text);
    free(all);
}

static void cast_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    WrProject *p = project();
    if (!p || !*W.file)
        return;
    char *all = mem_cast(p, NULL);
    if (!all || !*all) {
        show_status(_("The cast page is empty: read the chapters into Memory first"));
    } else {
        cast_window(W.win, cast_answer, NULL);
        cast_refresh();
    }
    free(all);
}

/* ---- projects ---- */
static void fill_projects(const char *select);

static void pick_project(int i)
{
    if (!leave(NULL)) {
        sx_dropdown_set(W.projects, W.cur);
        return;
    }
    W.cur = i;
    *W.file = 0;
    WrProject *p = project();
    if (p && strcmp(p->paragraphs, "lines")) {      /* a project from before: one line per paragraph */
        wr_to_lines(p);
        char m[400];
        snprintf(m, sizeof m, _("\"%s\" now has one line per paragraph (the empty lines between them are gone; "
                                "git has the version before)."), p->title);
        show_status(m);
    }
    talk_project_changed();
    fill_list(NULL);
    sx_window_relayout(W.win);
}

static void projects_changed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    int i = sx_dropdown_get(W.projects);
    if (i != W.cur)
        pick_project(i);
}

static void fill_projects(const char *select)
{
    char keep[128] = "";
    if (select)
        snprintf(keep, sizeof keep, "%s", select);
    else if (project())
        snprintf(keep, sizeof keep, "%s", project()->id);
    if (!leave(NULL))
        return;
    wr_free_all(W.pr, W.np);
    W.np = wr_load_all(&W.pr);
    const char **names = calloc((size_t) (W.np ? W.np : 1), sizeof *names);
    int sel = W.np ? 0 : -1;
    for (int i = 0; names && i < W.np; i++) {
        names[i] = W.pr[i].title;
        if (*keep && !strcmp(W.pr[i].id, keep))
            sel = i;
    }
    sx_dropdown_set_items(W.projects, names, W.np, sel);
    free(names);
    W.cur = -1;
    *W.file = 0;
    if (sel >= 0)
        pick_project(sel);
    else
        fill_list(NULL);
    sx_widget_disable(W.folder_btn, sel < 0);
}

static void new_project_answer(int button, const char *text, void *d)
{
    (void) d;
    char title[300];
    snprintf(title, sizeof title, "%s", text ? text : "");
    sx_trim(title);
    if (button != 1 || !*title)
        return;
    char id[128];
    char *t[] = { (char *) "Chapter 1" }, *b[] = { (char *) "" };
    if (wr_create(title, 1, t, b, 1, id, sizeof id) == 0)
        fill_projects(id);
}

static void rename_answer(int button, const char *text, void *d)
{
    (void) d;
    WrProject *p = project();
    char title[256];
    snprintf(title, sizeof title, "%s", text ? text : "");
    sx_trim(title);
    if (button != 1 || !p || !*title)
        return;
    snprintf(p->title, sizeof p->title, "%s", title);
    wr_write(p);
    fill_projects(p->id);
}

static void delete_project_answer(int button, const char *text, int ticked, void *d)
{
    (void) text;
    (void) ticked;
    (void) d;
    WrProject *p = project();
    if (button != 1 || !p)
        return;
    leave(NULL);
    char id[128], title[256], m[400];
    snprintf(id, sizeof id, "%s", p->id);
    snprintf(title, sizeof title, "%s", p->title);
    if (wr_trash(id) != 0) {
        show_status(_("It could not be moved."));
        return;
    }
    W.cur = -1;
    *W.file = 0;
    fill_projects(NULL);
    snprintf(m, sizeof m, _("Project \"%s\" moved to the trash."), title);
    show_status(m);
}

static void import_window(void);

/* ---- Export: the whole story as one file (export.c), where millerSX says ---- */
static struct {
    SysDialog *d;
    SxWidget *kind, *author, *only;
    int choosing, kind_v, only_v;
    char id[128];
} X;

static void export_gone(SysDialog *d, void *data)
{
    (void) d;
    (void) data;
    X.d = NULL;
}

static void export_chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    X.choosing = 0;
    WrProject *p = project();
    if (code != 0 || !out || !p || strcmp(p->id, X.id))
        return;
    char path[1100], why[300], m[1500];
    snprintf(path, sizeof path, "%s", out);
    sx_trim(path);
    if (!*path)
        return;
    const char *end = EX_ENDS[X.kind_v];
    size_t l = strlen(path), e = strlen(end);
    if (l < e || strcasecmp(path + l - e, end))
        sx_add_ending(path, sizeof path, end);
    int n = ex_export(p, X.kind_v, path, p->author, X.only_v, why, sizeof why);
    if (n < 0)
        snprintf(m, sizeof m, _("Could not write %s: %s"), path, why);
    else
        snprintf(m, sizeof m, _("Exported %d chapters to %s"), n, path);
    show_status(m);
}

static void export_go(SxWidget *w, void *data)
{
    (void) w;
    WrProject *p = project();
    if (!p || X.choosing)
        return;
    X.kind_v = sx_dropdown_get(X.kind);
    if (X.kind_v < 0 || X.kind_v >= EX_KINDS)
        X.kind_v = 0;
    X.only_v = sx_check_get(X.only);
    char author[256];
    snprintf(author, sizeof author, "%s", sx_entry_get(X.author));
    sx_trim(author);
    if (strcmp(author, p->author)) {    /* kept with the story */
        snprintf(p->author, sizeof p->author, "%s", author);
        wr_write(p);
    }
    int any = 0;
    for (int i = 0; i < p->n && !any; i++)
        any = !X.only_v || p->ch[i].done;
    if (!any) {
        sys_dialog_status(data, _("No chapter to export (none is marked done)."));
        return;
    }
    snprintf(X.id, sizeof X.id, "%s", p->id);
    sys_dialog_close(data);
    char name[400], dir[1100];
    snprintf(name, sizeof name, "%s%s", p->title, EX_ENDS[X.kind_v]);
    for (char *c = name; *c; c++)
        if (*c == '/')
            *c = '-';
    const char *home = getenv("HOME");
    struct stat st;
    snprintf(dir, sizeof dir, "%s/Documents", home ? home : "");
    if (stat(dir, &st) || !S_ISDIR(st.st_mode))
        snprintf(dir, sizeof dir, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "save", name, dir, NULL };
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, export_chosen, NULL) >= 0)
        X.choosing = 1;
}

static void export_cancel(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void export_window(void)
{
    WrProject *p = project();
    if (!p)
        return;
    if (X.d) {
        sys_dialog_raise(X.d);
        return;
    }
    char title[400];
    snprintf(title, sizeof title, _("Export \"%s\""), p->title);
    X.d = sys_dialog_new(title, NULL, 390, 225, export_gone, NULL);
    if (!X.d)
        return;
    SysForm *f = sys_dialog_form(X.d);
    form_full_width(f);
    SxWindow *win = form_window(f);
    const char *kinds[EX_KINDS];
    char names[EX_KINDS][80];
    for (int i = 0; i < EX_KINDS; i++) {
        snprintf(names[i], sizeof names[i], "%s  (%s)", _(EX_NAMES[i]), EX_ENDS[i]);
        kinds[i] = names[i];
    }
    X.kind = sx_dropdown_new(win, kinds, EX_KINDS, X.kind_v);
    form_row(f, N_("Format"), X.kind);
    X.author = sx_entry_new(win, p->author, _("for the title page and the e-book"));
    form_row(f, N_("Author"), X.author);
    X.only = sx_check_new(win, _("Only chapters marked done"), X.only_v);
    form_wide(f, X.only);
    sys_dialog_button(X.d, N_("Cancel"), SX_BUTTON_NORMAL, export_cancel);
    sys_dialog_button(X.d, N_("Export…"), SX_BUTTON_ACCENT, export_go);
    sys_dialog_ready(X.d);
}

/* the open chapter, as the HTML a site like AO3 takes, to the clipboard (as HTML, and as its text
 * for an HTML box) */
static void post_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!*W.file)
        return;
    save();
    char *text = chapter_text();
    char *html = ex_for_posting(wr_body_of(text ? text : ""));
    sx_clip_set_html(W.app, html, html);
    free(html);
    free(text);
    show_status(_("Copied for posting"));
}

static void menu_pick(SxMenu *m, int item, void *d)
{
    (void) m;
    (void) d;
    WrProject *p = project();
    if (item == 0) {
        static const char *const B[] = { N_("Cancel"), N_("Create") };
        const char *b[2] = { _(B[0]), _(B[1]) };
        sx_ask_text(W.app, W.win, _("New project"), _("Title:"), "", -1, b, 2, new_project_answer, NULL);
    } else if (item == 1) {
        if (leave(NULL))
            import_window();
    } else if (item == 2 && p) {
        if (leave(NULL))
            export_window();
    } else if (item == 3 && p) {
        static const char *const B[] = { N_("Cancel"), N_("Rename") };
        const char *b[2] = { _(B[0]), _(B[1]) };
        sx_ask_text(W.app, W.win, _("Rename"), _("Title:"), p->title, -1, b, 2, rename_answer, NULL);
    } else if (item == 4 && p) {
        char text[700], dir[1100];
        wr_dir(dir, sizeof dir);
        snprintf(text, sizeof text, _("Delete the project \"%s\" with all its %d chapters?\n(It goes to %s/.trash, from "
                                      "where it can be got back.)"), p->title, p->n, dir);
        static const char *const B[] = { N_("Cancel"), N_("Delete") };
        const char *b[2] = { _(B[0]), _(B[1]) };
        SxAskOpts o = { .danger = 1 };
        sx_ask_full(W.app, W.win, _("Delete project"), text, b, 2, &o, delete_project_answer, NULL);
    } else if (item == 5 && p) {     /* Keep versions (git) */
        p->git = !p->git;
        wr_write(p);
        if (p->git)
            say_error(wr_commit(p, "Versions on"));
        show_status(p->git ? _("Versions kept: a commit each time you leave a chapter you changed")
                           : _("Versions not kept"));
    }
}

static void menu_free(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void menu_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    WrProject *p = project();
    SxMenu *m = sx_menu_new(W.app);
    sx_menu_add(m, _("New project…"), menu_pick, NULL);
    sx_menu_add(m, _("Import…"), menu_pick, NULL);
    sx_menu_add(m, _("Export…"), menu_pick, NULL);
    sx_menu_add(m, _("Rename…"), menu_pick, NULL);
    sx_menu_add(m, _("Delete project…"), menu_pick, NULL);
    sx_menu_add(m, p && p->git ? _("✓ Keep versions (git)") : _("Keep versions (git)"), menu_pick, NULL);
    if (!p) {
        sx_menu_disable(m, 2);
        sx_menu_disable(m, 3);
        sx_menu_disable(m, 4);
        sx_menu_disable(m, 5);
    }
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void folder_clicked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    WrProject *p = project();
    if (!p)
        return;
    char dir[1200];
    wr_folder(p->id, dir, sizeof dir);
    char *argv[] = { "millersx", dir, NULL };
    sx_spawn(argv, NULL);
}

/* ---- Import: pasted text or a file, split into chapters ---- */
static struct {
    SxWindow *win;
    SxWidget *text, *file_btn, *how, *start, *found, *summary, *new_radio, *name, *here_radio, *ok, *cancel;
    char **titles, **bodies, **labels;
    int *chapter, *ticked, n, later, choosing;
} I;

static void import_count(void)
{
    int n = 0, words = 0;
    for (int i = 0; i < I.n; i++)
        if (I.ticked[i]) {
            n++;
            words += wr_words(I.bodies[i]);
        }
    char w[32], line[200];
    text_commas(words, w, sizeof w);
    snprintf(line, sizeof line, _("%d chapters, %s words"), n, w);
    sx_label_set(I.summary, line);
}

static void import_labels(int keep)
{
    for (int i = 0; I.labels && i < I.n; i++)
        free(I.labels[i]);
    free(I.labels);
    I.labels = calloc((size_t) (I.n ? I.n : 1), sizeof *I.labels);
    for (int i = 0; I.labels && i < I.n; i++) {
        char w[32];
        text_commas(wr_words(I.bodies[i]), w, sizeof w);
        if (asprintf(&I.labels[i], "%s  %s  ·  %s words", I.ticked[i] ? "☑" : "☐", I.titles[i], w) < 0)
            I.labels[i] = strdup("");
    }
    sx_list_set_items(I.found, (const char *const *) I.labels, I.n, keep);
    import_count();
}

static void resplit(void)
{
    if (I.n) {
        wr_pieces_free(I.n, I.titles, I.bodies, I.chapter);
        free(I.ticked);
    }
    I.n = 0;
    I.titles = I.bodies = NULL;
    I.chapter = I.ticked = NULL;
    int how = sx_dropdown_get(I.how);
    sx_widget_show(I.start, how == 2);
    char *text = strdup(sx_textbox_get(I.text));
    const char *t = text ? text : "";
    int empty = 1;
    for (const char *c = t; *c && empty; c++)
        empty = *c == ' ' || *c == '\n' || *c == '\t' || *c == '\r';
    if (!empty) {
        I.n = wr_split(t, how < 0 ? 0 : how, sx_entry_get(I.start), &I.titles, &I.bodies, &I.chapter);
        I.ticked = calloc((size_t) (I.n ? I.n : 1), sizeof *I.ticked);
        for (int i = 0; I.ticked && i < I.n; i++)
            I.ticked[i] = I.chapter[i];
    }
    free(text);
    import_labels(-1);
    sx_window_relayout(I.win);
}

static void later_due(SxApp *app, void *d)
{
    (void) app;
    (void) d;
    I.later = 0;
    resplit();
}

static void import_typed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (I.later)
        sx_after_cancel(W.app, I.later);
    I.later = sx_after(W.app, 400, later_due, NULL);
}

static void how_changed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    resplit();
}

/* a click on a found piece: ticked or not */
static void found_picked(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    int row = sx_list_get(I.found);
    if (row < 0 || row >= I.n)
        return;
    I.ticked[row] = !I.ticked[row];
    import_labels(row);
}

static void file_chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    I.choosing = 0;
    if (!I.win || code != 0 || !out)
        return;
    char path[1100], why[400];
    snprintf(path, sizeof path, "%s", out);
    sx_trim(path);
    if (!*path)
        return;
    char *text = wr_read_file(path, why, sizeof why);
    if (!text) {
        char m[1600];
        snprintf(m, sizeof m, _("Can't read %s: %s"), path, why);
        sx_label_set(I.summary, m);
        return;
    }
    sx_textbox_set(I.text, text);
    free(text);
    if (!*sx_entry_get(I.name)) {       /* its name, without the ending, _ as spaces */
        const char *b = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        char name[300];
        snprintf(name, sizeof name, "%.299s", b);
        char *dot = strrchr(name, '.');
        if (dot && dot != name)
            *dot = 0;
        for (char *c = name; *c; c++)
            if (*c == '_')
                *c = ' ';
        sx_entry_set(I.name, name);
    }
    resplit();
    size_t l = strlen(path);
    if (l > 4 && !strcasecmp(path + l - 4, ".pdf"))
        sx_label_set(I.summary, _("From a PDF: check the paragraphs; HTML keeps them (and the italics) better."));
}

static void from_file(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (I.choosing)
        return;
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (home ? home : "/"), NULL };
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, file_chosen, NULL) >= 0)
        I.choosing = 1;
}

static void import_ok(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    int n = 0;
    for (int i = 0; i < I.n; i++)
        n += I.ticked[i];
    char name[300];
    snprintf(name, sizeof name, "%s", sx_entry_get(I.name));
    sx_trim(name);
    if (!n) {
        sx_label_set(I.summary, _("Nothing to import: no chapter is ticked."));
        return;
    }
    int new_project = sx_check_get(I.new_radio) || !project();
    if (new_project && !*name) {
        sx_label_set(I.summary, _("The new project needs a name."));
        return;
    }
    char **t = calloc((size_t) n, sizeof *t), **b = calloc((size_t) n, sizeof *b);
    int k = 0, words = 0;
    for (int i = 0; t && b && i < I.n; i++)
        if (I.ticked[i]) {
            t[k] = I.titles[i];
            b[k] = I.bodies[i];
            words += wr_words(I.bodies[i]);
            k++;
        }
    char select[128] = "";
    if (new_project) {
        wr_create(name, k, t, b, 1, select, sizeof select);
    } else {
        WrProject *p = project();
        /* Into a project that has nothing written yet (the empty "Chapter 1" of New project…): the
         * imported chapters take the place of the empty ones. */
        int empty = 1;
        for (int i = 0; i < p->n && empty; i++) {
            char *text = wr_chapter(p, p->ch[i].file);
            empty = !wr_words(wr_body_of(text));
            free(text);
        }
        if (empty) {
            *W.file = 0;
            while (p->n)
                wr_delete_chapter(p, p->ch[0].file);
        }
        for (int i = 0; i < k; i++)
            wr_add_chapter(p, t[i], b[i], NULL, NULL, 0);
        char msg[100];
        snprintf(msg, sizeof msg, "Imported %d chapters", k);
        say_error(wr_commit(p, msg));
        snprintf(select, sizeof select, "%s", p->id);
    }
    free(t);
    free(b);
    char wds[32], m[200];
    text_commas(words, wds, sizeof wds);
    snprintf(m, sizeof m, _("Imported %d chapters, %s words."), k, wds);
    sx_window_close(I.win);
    fill_projects(select);
    show_status(m);
}

static void import_cancel(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    sx_window_close(I.win);
}

static void import_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!I.cancel)
        return;
    int p = pad(), ch = sx_control_height(W.app), bw, bh, x = p, y = p;
    sx_widget_size(I.file_btn, &bw, &bh);
    sx_widget_place(I.file_btn, x, y, bw, ch);
    x += bw + 3 * p;
    sx_widget_place(I.how, x, y, sx_pt(W.app, 180), ch);
    x += sx_pt(W.app, 180) + p;
    sx_widget_place(I.start, x, y, sx_pt(W.app, 135), ch);
    y += ch + p;
    int bottom = w->h - p - ch, into = bottom - p - ch, sum_h = sx_font_height(W.app->font) + p;
    int lw = (w->w - 3 * p) * 2 / 3, rw = w->w - 3 * p - lw;
    sx_widget_place(I.text, p, y, lw, into - p - y);
    sx_widget_place(I.found, 2 * p + lw, y, rw, into - p - y - sum_h);
    sx_widget_place(I.summary, 2 * p + lw, into - p - sum_h + p / 2, rw, sum_h - p);
    int rx = p, rbw, rbh;
    sx_widget_size(I.new_radio, &rbw, &rbh);
    sx_widget_place(I.new_radio, rx, into, rbw, ch);
    rx += rbw + p;
    sx_widget_place(I.name, rx, into, sx_pt(W.app, 225), ch);
    rx += sx_pt(W.app, 225) + 3 * p;
    sx_widget_size(I.here_radio, &rbw, &rbh);
    sx_widget_place(I.here_radio, rx, into, w->w - p - rx, ch);
    int okw = sx_pt(W.app, 75);
    sx_widget_place(I.ok, w->w - p - okw, bottom, okw, ch);
    sx_widget_place(I.cancel, w->w - 2 * p - 2 * okw, bottom, okw, ch);
}

static void import_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void import_gone(SxWindow *w, void *d)
{
    (void) w;
    (void) d;
    if (I.later)
        sx_after_cancel(W.app, I.later);
    if (I.n) {
        wr_pieces_free(I.n, I.titles, I.bodies, I.chapter);
        free(I.ticked);
    }
    for (int i = 0; I.labels && i < I.n; i++)
        free(I.labels[i]);
    free(I.labels);
    memset(&I, 0, sizeof I);
}

static void import_window(void)
{
    if (I.win) {
        sx_window_present(I.win);
        return;
    }
    memset(&I, 0, sizeof I);
    I.win = sx_window_new(W.app, _("Import"), 735, 540, 450, 300, import_paint, import_layout, NULL);
    I.win->on_destroy = import_gone;
    I.win->on_key = sx_esc_closes;
    I.file_btn = sx_button_new(I.win, _("From file…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(I.file_btn, from_file, NULL);
    const char *splits[4];
    for (int i = 0; i < 4; i++)
        splits[i] = _(WR_SPLITS[i]);
    I.how = sx_dropdown_new(I.win, splits, 4, 0);
    sx_widget_on_change(I.how, how_changed, NULL);
    I.start = sx_entry_new(I.win, "", _("e.g. Chapter"));
    sx_entry_live(I.start, 1);
    sx_widget_on_change(I.start, import_typed, NULL);
    I.text = sx_textbox_new(I.win, "", 6);
    sx_textbox_markdown(I.text, 1);    /* # headings in the accent */
    sx_textbox_wrap(I.text, 1);
    sx_widget_on_change(I.text, import_typed, NULL);
    static const char *const NONE[] = { "" };
    I.found = sx_list_new(I.win, NONE, 0, -1);
    sx_widget_on_change(I.found, found_picked, NULL);
    I.summary = sx_label_new(I.win, _("Paste text, or open HTML, PDF, Markdown, plain text"), SX_LABEL_DIM);
    WrProject *p = project();
    I.new_radio = sx_radio_new(I.win, _("New project:"), 1, p == NULL);
    I.name = sx_entry_new(I.win, "", "");
    char here[400];
    if (p)
        snprintf(here, sizeof here, _("Add to \"%s\" after its last chapter"), p->title);
    else
        snprintf(here, sizeof here, "%s", _("Add to the current project"));
    I.here_radio = sx_radio_new(I.win, here, 1, p != NULL);
    sx_widget_disable(I.here_radio, p == NULL);
    I.ok = sx_button_new(I.win, _("Import"), SX_BUTTON_ACCENT);
    sx_widget_on_change(I.ok, import_ok, NULL);
    I.cancel = sx_button_new(I.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(I.cancel, import_cancel, NULL);
    resplit();
    sx_window_relayout(I.win);
    sx_window_focus(I.win, I.text);
}

/* ---- the window ---- */
/* ---- the columns: the chapters, the text, the right panel ---- */
#define LEFT_W 225                      /* pt, at first */
#define LEFT_SHUT 75                    /* dragged narrower than this, the chapters are hidden */
#define TEXT_MIN 225                    /* the text's, as long as the window has the room */

static int natural(SxWidget *w)
{
    int bw, bh;
    sx_widget_size(w, &bw, &bh);
    return bw;
}

static int most_of(SxWidget *const *w, int n)
{
    int most = 0;
    for (int i = 0; i < n; i++)
        if (natural(w[i]) > most)
            most = natural(w[i]);
    return most;
}

static int left_least(void)             /* its buttons' words fit: two in the first row, three in the second */
{
    int p = pad(), two = 2 * most_of((SxWidget *[]) { W.new_ch, W.del_ch }, 2) + p,
        three = 3 * most_of((SxWidget *[]) { W.up, W.down, W.done }, 3) + 2 * p;
    return two > three ? two : three;
}

static int right_least(void)
{
    int tabs = natural(W.rtabs), least = sx_pt(W.app, LEFT_W);
    return tabs > least ? tabs : least;
}

/* both widths in pixels, 0 when hidden. Too much for the window: the right one gives way first, then the left */
static void columns(int *left, int *right)
{
    int p = pad(), all = W.win->w - 2 * p;
    int l = W.left_shut ? 0 : sx_pt(W.app, W.left_w ? W.left_w * SX_STORED : LEFT_W), r = 0;
    if (l && l < left_least())
        l = left_least();
    if (talk_shown()) {
        int third = W.win->w * 32 / 100, first = sx_pt(W.app, 270);
        r = W.right_w ? sx_pt(W.app, W.right_w * SX_STORED) : third > first ? third : first;
        if (r < right_least())
            r = right_least();
    }
    int over = l + (l ? p : 0) + r + (r ? p : 0) + sx_pt(W.app, TEXT_MIN) - all;
    if (over > 0 && r) {
        int give = r - right_least() < over ? r - right_least() : over;
        r -= give, over -= give;
    }
    if (over > 0 && l)
        l -= l - left_least() < over ? l - left_least() : over;
    *left = l, *right = r;
}

static void left_show(void)             /* hidden or not; the keys never stay in a hidden list */
{
    SxWidget *all[] = { W.list, W.new_ch, W.del_ch, W.up, W.down, W.done, W.cast };
    for (int i = 0; i < 7; i++) {
        if (W.left_shut && W.win->focus == all[i])
            sx_window_focus(W.win, W.editor);
        sx_widget_show(all[i], !W.left_shut);
    }
    sx_window_relayout(W.win);
}

static void left_drag(SxWidget *w, int moved, int phase, void *d)
{
    (void) w, (void) d;
    int l, r;
    columns(&l, &r);
    if (phase == SX_GRIP_START) {
        W.from = l;
        W.left_was = W.left_w;
        return;
    }
    if (phase == SX_GRIP_DONE) {
        width_put("chapters", W.left_w);
        talk_state_put("chapters-shut", W.left_shut ? "on" : "");
        return;
    }
    int px = W.from + moved, was = W.left_shut;
    int most = W.win->w - 3 * pad() - sx_pt(W.app, TEXT_MIN) - (r ? r + pad() : 0);
    if (!moved)
        return;
    W.left_shut = px < sx_pt(W.app, LEFT_SHUT);
    if (W.left_shut) {                  /* it opens again as wide as before */
        W.left_w = W.left_was;
    } else {
        if (px > most)
            px = most;
        if (px < left_least())
            px = left_least();
        W.left_w = stored(px);
    }
    if (was != W.left_shut)
        left_show();
    sx_window_relayout(W.win);
}

static void left_toggle(SxWidget *w, void *d)   /* a double click on its grip, Ctrl+B */
{
    (void) w, (void) d;
    W.left_shut = !W.left_shut;
    talk_state_put("chapters-shut", W.left_shut ? "on" : "");
    left_show();
}

static void right_drag(SxWidget *w, int moved, int phase, void *d)
{
    (void) w, (void) d;
    int l, r;
    columns(&l, &r);
    if (phase == SX_GRIP_START) {
        W.from = r;
        return;
    }
    if (phase == SX_GRIP_DONE) {
        width_put("talk", W.right_w);
        return;
    }
    if (!moved)
        return;
    int px = W.from - moved, most = W.win->w - 3 * pad() - sx_pt(W.app, TEXT_MIN) - (l ? l + pad() : 0);
    if (px > most)
        px = most;
    if (px < right_least())
        px = right_least();
    W.right_w = stored(px);
    sx_window_relayout(W.win);
}

static void right_reset(SxWidget *w, void *d)
{
    (void) w, (void) d;
    W.right_w = 0;
    width_put("talk", 0);
    sx_window_relayout(W.win);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    if (!W.status || !W.talk_btn || !W.rgrip)   /* not all made yet */
        return;
    int p = pad(), ch = sx_control_height(W.app), bw, bh, x = p, y = p;
    sx_widget_place(W.projects, x, y, sx_pt(W.app, 240), ch);
    x += sx_pt(W.app, 240) + p;
    sx_widget_size(W.menu_btn, &bw, &bh);
    sx_widget_place(W.menu_btn, x, y, bw, ch);
    x += bw + p;
    sx_widget_size(W.folder_btn, &bw, &bh);
    sx_widget_place(W.folder_btn, x, y, bw, ch);
    x += bw + p;
    sx_widget_size(W.post_btn, &bw, &bh);
    sx_widget_place(W.post_btn, x, y, bw, ch);
    sx_widget_size(W.talk_btn, &bw, &bh);
    sx_widget_place(W.talk_btn, w->w - p - bw, y, bw, ch);
    y += ch + p;
    int sh = sx_font_height(W.app->font_small) + p, lw, tw;
    columns(&lw, &tw);
    int body = w->h - y - p - sh;
    /* left: the chapters, their buttons under them */
    SxWidget *btns[] = { W.new_ch, W.del_ch, W.up, W.down, W.done };
    if (lw) {
        int rows_h = 3 * ch + 2 * p;
        sx_widget_place(W.list, p, y, lw, body - rows_h - p);
        int by = y + body - rows_h, bx = p, half = (lw - p) / 2;
        sx_widget_place(btns[0], bx, by, half, ch);
        sx_widget_place(btns[1], bx + half + p, by, lw - half - p, ch);
        int third = (lw - 2 * p) / 3;
        sx_widget_place(btns[2], bx, by + ch + p, third, ch);
        sx_widget_place(btns[3], bx + third + p, by + ch + p, third, ch);
        sx_widget_place(btns[4], bx + 2 * (third + p), by + ch + p, lw - 2 * (third + p), ch);
        sx_widget_place(W.cast, bx, by + 2 * (ch + p), lw, ch);
    }
    sx_widget_place(W.lgrip, lw ? p + lw : 0, y, p, body);      /* in the gap; hidden chapters: at the edge */
    /* middle: the chapter; right: the talk, when it's shown */
    int ex = p + (lw ? lw + p : 0), ew = w->w - p - ex - (tw ? tw + p : 0), ey = y, eh = body;
    if (W.s_lbl && W.s_lbl->visible) {  /* changes waiting: the buttons (in rows), how many */
        SxWidget *btn[] = { W.s_prev, W.s_next, W.s_take_all, W.s_no_all, W.s_lbl };
        int by2 = ey, bx = ex;
        for (int i = 0; i < 5; i++) {
            sx_widget_size(btn[i], &bw, &bh);
            if (bx > ex && bx + bw > ex + ew) {    /* no room left in this row */
                bx = ex;
                by2 += ch + p / 2;
            }
            if (btn[i] == W.s_lbl)
                sx_widget_place(btn[i], bx + p / 2, by2 + (ch - bh) / 2, ex + ew - bx - p / 2, bh);
            else
                sx_widget_place(btn[i], bx, by2, bw, ch);
            bx += bw + p / 2;
        }
        int used = by2 + ch + p / 2 - ey;
        ey += used;
        eh -= used;
    }
    sx_widget_place(W.editor, ex, ey, ew, eh);
    if (tw) {                           /* Talk | Review | Memory over the panel */
        int tbw, tbh;
        sx_widget_place(W.rgrip, ex + ew, y, p, body);
        sx_widget_size(W.rtabs, &tbw, &tbh);
        sx_widget_place(W.rtabs, w->w - p - tw, y, tw, tbh);
        talk_place(w->w - p - tw, y + tbh + p / 2, tw, body - tbh - p / 2);
        review_place(w->w - p - tw, y + tbh + p / 2, tw, body - tbh - p / 2);
        memtab_place(w->w - p - tw, y + tbh + p / 2, tw, body - tbh - p / 2);
    }
    sx_widget_place(W.status, p, w->h - p - sh + p / 2, w->w - 2 * p, sh - p);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

/* the changes without a mouse: Alt+← → (F7, F8), Alt+↓ or ↑: old or new; Alt+Enter: the new, Alt+Delete: the old; Menu */
static int change_key(KeySym ks, unsigned state)
{
    int nm, i = W.cur_sug;
    if (ks == XK_Menu || (ks == XK_F10 && state & ShiftMask)) {
        size_t a, b;
        sx_textbox_selection(W.editor, &a, &b);
        SxCodeMark *m = marks_now(&nm);
        int in = m && i >= 0 && 2 * i + 1 < nm && a >= m[2 * i].from && a <= m[2 * i + 1].to;
        free(m);
        if (in)                         /* (the cursor is in it) */
            change_menu_for(i);
        return in;
    }
    if ((ks == XK_F7 || ks == XK_F8) && !(state & (Mod1Mask | ControlMask | ShiftMask))) {      /* as in slynxedit's Compare */
        sug_go(ks == XK_F7 ? i - 1 : i + 1);
        return 1;
    }
    if (!(state & Mod1Mask) || state & (ControlMask | ShiftMask))
        return 0;
    switch (ks) {
    case XK_Left: case XK_KP_Left: sug_go(i - 1); return 1;
    case XK_Right: case XK_KP_Right: sug_go(i + 1); return 1;
    case XK_Up: case XK_KP_Up: case XK_Down: case XK_KP_Down: change_clicked(W.editor, W.n_note + 2 * i, 1, NULL); return 1;
    case XK_Return: case XK_KP_Enter: sug_decide(i, 1); return 1;
    case XK_Delete: case XK_KP_Delete: sug_decide(i, 0); return 1;
    }
    return 0;
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w;
    (void) d;
    if ((state & ControlMask) && (ks == XK_s || ks == XK_S)) {
        leave(_("Saved"));
        return 1;
    }
    if (W.n_sug && w->focus == W.editor && change_key(ks, state))
        return 1;
    if ((state & ControlMask) && !(state & (ShiftMask | Mod1Mask)) && (ks == XK_z || ks == XK_Z) && w->focus == W.editor &&
        back_take())
        return 1;
    if ((state & ControlMask) && !(state & (ShiftMask | Mod1Mask)) && (ks == XK_b || ks == XK_B)) {
        left_toggle(NULL, NULL);
        return 1;
    }
    return talk_key(ks, state);
}

static void close_it(void)
{
    talk_close();
    review_close();
    memtab_close();
    cast_close();
    if (I.win)
        sx_window_close(I.win);
    sx_window_close(W.win);
}

static void close_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button == 1 && W.win)
        close_it();
}

static void closing(SxWindow *w, void *d)
{
    (void) d;
    if (E.d && sys_dialog_changed(E.d)) {       /* Edit… with something in it: asked there first */
        sys_dialog_raise(E.d);
        sys_dialog_leave(E.d);
        return;
    }
    if (!leave(NULL)) {             /* what was typed, kept and committed; not possible: asked */
        char why[300], text[500];
        snprintf(why, sizeof why, _("The chapter could not be saved: %s"), strerror(W.save_err));
        snprintf(text, sizeof text, "%s\n%s", why, _("Close anyway? What you typed since the last save is lost."));
        const char *b[] = { _("Stay here"), _("Close anyway") };
        SxAskOpts o = { .danger = 1 };  /* Enter alone: stays */
        sx_ask_full(w->app, w, _("Not saved"), text, b, 2, &o, close_answer, NULL);
        return;
    }
    close_it();
}

static void destroyed(SxWindow *w, void *d)
{
    (void) w;
    (void) d;
    if (E.d)
        sys_dialog_close(E.d);
    if (W.save_timer)
        sx_after_cancel(W.app, W.save_timer);
    if (W.count_timer)
        sx_after_cancel(W.app, W.count_timer);
    if (W.sug_timer)
        sx_after_cancel(W.app, W.sug_timer);
    back_forget();
    smeta_free();
    wr_free_all(W.pr, W.np);
    for (int i = 0; i < W.nlabels; i++)
        free(W.labels[i]);
    free(W.labels);
    free(W.saved_text);
    SxApp *app = W.app;
    memset(&W, 0, sizeof W);
    W.app = app;
    W.cur = -1;
}

static WrProject *host_project(void)
{
    return project();
}

static const char *host_file(void)
{
    return W.file;
}

/* the right panel as chosen: hidden, Talk, Review or Memory */
static void apply_panel(void)
{
    int on = talk_shown();
    sx_widget_show(W.rtabs, on);
    sx_widget_show(W.rgrip, on);
    talk_widgets(on && W.rtab == 0);
    review_show(on && W.rtab == 1);
    memtab_show(on && W.rtab == 2);
    sx_window_relayout(W.win);
}

static void rtabs_changed(SxWidget *w, void *d)
{
    (void) d;
    W.rtab = sx_tabs_get(w);
    apply_panel();
}

static void show_tab(int review)         /* Review, or Talk */
{
    W.rtab = review ? 1 : 0;
    sx_tabs_set(W.rtabs, W.rtab);
    apply_panel();
}

static void run_review(const char *name, const char *style, const char *prompt)     /* from Talk's templates */
{
    show_tab(1);
    review_run(name, style, prompt);
}

/* the chapter list's labels again (the memory's marks), the editor left as it is */
static void relabel(void)
{
    WrProject *p = project();
    if (!p)
        return;
    int sel = sx_list_get(W.list);
    for (int i = 0; i < W.nlabels; i++)
        free(W.labels[i]);
    free(W.labels);
    W.labels = calloc((size_t) (p->n ? p->n : 1), sizeof *W.labels);
    W.nlabels = 0;
    int remembered = mem_any(p);
    for (int i = 0; W.labels && i < p->n; i++) {
        char *text = !strcmp(p->ch[i].file, W.file) ? chapter_text() : wr_chapter(p, p->ch[i].file);
        W.labels[i] = label_of(p, i, text ? text : "", remembered);
        free(text);
        W.nlabels++;
    }
    sx_list_set_items(W.list, (const char *const *) W.labels, W.nlabels, sel);
}

static void host_save(void)
{
    save();
}

static void talk_clicked(SxWidget *w, void *d)
{
    (void) d;
    talk_show(!talk_shown());
    apply_panel();
    sx_button_set_text(w, talk_shown() ? _("Hide talk") : _("Talk"));
    sx_window_relayout(W.win);
}

void writing_window(SxApp *app);

void writing_window(SxApp *app)
{
    if (W.win) {
        sx_window_present(W.win);
        return;
    }
    memset(&W, 0, sizeof W);
    W.app = app;
    W.cur = -1;
    double ww, wh;                             /* as big as slynxsys opens */
    sx_big_window(app, &ww, &wh);
    W.win = sx_window_new(app, _("Writing"), ww, wh, 525, 315, paint, layout, NULL);
    W.win->on_key = on_key;
    W.win->on_close = closing;
    W.win->on_destroy = destroyed;
    static const char *const NONE[] = { "" };
    W.projects = sx_dropdown_new(W.win, NONE, 0, -1);
    sx_widget_on_change(W.projects, projects_changed, NULL);
    W.menu_btn = sx_button_new(W.win, _("Project"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.menu_btn, menu_clicked, NULL);
    W.folder_btn = sx_button_new(W.win, _("Folder"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.folder_btn, folder_clicked, NULL);
    W.post_btn = sx_button_new(W.win, _("Copy for AO3"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.post_btn, post_clicked, NULL);
    W.list = sx_list_new(W.win, NONE, 0, -1);
    sx_widget_on_change(W.list, picked_chapter, NULL);
    W.new_ch = sx_button_new(W.win, _("New chapter"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.new_ch, new_chapter, NULL);
    W.del_ch = sx_button_new(W.win, _("Delete"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.del_ch, delete_chapter, NULL);
    W.up = sx_button_new(W.win, "↑", SX_BUTTON_NORMAL);
    sx_widget_on_change(W.up, up_clicked, NULL);
    W.down = sx_button_new(W.win, "↓", SX_BUTTON_NORMAL);
    sx_widget_on_change(W.down, down_clicked, NULL);
    W.done = sx_button_new(W.win, _("Done"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.done, done_clicked, NULL);
    W.cast = sx_button_new(W.win, _("Cast…"), SX_BUTTON_NORMAL);
    sx_widget_tip(W.cast, _("Who is in this chapter"));
    sx_widget_on_change(W.cast, cast_clicked, NULL);
    W.editor = sx_textbox_new(W.win, "", 6);
    sx_textbox_on_copy(W.editor, copied, NULL);
    sx_textbox_on_mark(W.editor, change_clicked, NULL);
    sx_textbox_on_menu(W.editor, change_menu, NULL);
    sx_textbox_markdown(W.editor, 1);    /* # headings in the accent */
    sx_textbox_wrap(W.editor, 1);
    sx_widget_on_change(W.editor, typed, NULL);
    W.status = sx_label_new(W.win, "", SX_LABEL_SMALL);
    W.s_lbl = sx_label_new(W.win, "", SX_LABEL_SMALL);
    struct { SxWidget **w; const char *text; int kind; void (*cb)(SxWidget *, void *); } SB[] = {
        { &W.s_prev, "◀", SX_BUTTON_NORMAL, s_prev_clicked }, { &W.s_next, "▶", SX_BUTTON_NORMAL, s_next_clicked },
        { &W.s_take_all, N_("Take all"), SX_BUTTON_NORMAL, s_take_all_clicked },
        { &W.s_no_all, N_("Dismiss all"), SX_BUTTON_NORMAL, s_no_all_clicked } };
    for (int i = 0; i < 4; i++) {
        *SB[i].w = sx_button_new(W.win, _(SB[i].text), SB[i].kind);
        sx_widget_on_change(*SB[i].w, SB[i].cb, NULL);
    }
    sx_widget_tip(W.s_prev, _("The change before (Alt+←)"));
    sx_widget_tip(W.s_next, _("The next change (Alt+→)"));
    sug_bar();
    W.sug_timer = sx_after(app, 400, sug_tick, NULL);
    static const TalkHost HOST = { host_project, host_file, host_save, show_status, NULL, chapter_text, to_file, sug_add,
                                   run_review };
    TalkHost h = HOST;
    h.editor = W.editor;
    talk_init(app, W.win, &h);
    static const ReviewHost RHOST = { host_project, host_file, chapter_text, host_save, show_status, relabel, sug_add,
                                      file_selection, file_select, note_marks_set, note_marks_get, show_tab };
    review_init(app, W.win, &RHOST);
    static const MemHost MHOST = { host_project, host_file, chapter_text, host_save, show_status, relabel };
    memtab_init(app, W.win, &MHOST);
    const char *rt[3] = { _("Talk"), _("Review"), _("Memory") };
    W.rtabs = sx_tabs_new(W.win, rt, 3, 0);
    sx_widget_on_change(W.rtabs, rtabs_changed, NULL);
    W.talk_btn = sx_button_new(W.win, talk_shown() ? _("Hide talk") : _("Talk"), SX_BUTTON_NORMAL);
    sx_widget_on_change(W.talk_btn, talk_clicked, NULL);
    W.lgrip = sx_grip_new(W.win, 1);
    sx_grip_on_drag(W.lgrip, left_drag, NULL);
    sx_grip_on_double(W.lgrip, left_toggle, NULL);
    sx_widget_tip(W.lgrip, _("Drag: wider or narrower. Double click or Ctrl+B: hide or show"));
    W.rgrip = sx_grip_new(W.win, 1);
    sx_grip_on_drag(W.rgrip, right_drag, NULL);
    sx_grip_on_double(W.rgrip, right_reset, NULL);
    sx_widget_tip(W.rgrip, _("Drag: wider or narrower. Double click: as it was"));
    char kept[3][16];
    talk_state_get("chapters", kept[0], sizeof kept[0]);
    talk_state_get("talk", kept[1], sizeof kept[1]);
    talk_state_get("chapters-shut", kept[2], sizeof kept[2]);
    W.left_w = atoi(kept[0]) > 0 && atoi(kept[0]) < 10000 ? atoi(kept[0]) : 0;
    W.right_w = atoi(kept[1]) > 0 && atoi(kept[1]) < 10000 ? atoi(kept[1]) : 0;
    W.left_shut = !strcmp(kept[2], "on");
    left_show();
    fill_projects(NULL);
    apply_panel();                      /* Talk, Review or Memory, as chosen */
    sx_window_relayout(W.win);
}
