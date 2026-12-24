/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Review tab (Talk | Review | Memory), as AIcove's: Check counts patterns (notes.c), Review has
 * the persona chosen in Talk read the chapter or the selection and write notes. They never change
 * the text: Try it makes a note's suggestion a change to take or decline. A note follows its
 * passage; changed too much, it's outdated. A chapter too long for the model is read in parts. The
 * notes are kept per chapter while the window is open, nowhere else. */
#define _GNU_SOURCE
#include "review.h"
#include "app.h"
#include "notes.h"
#include "stream.h"
#include "talk.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* AIcove's REVIEW_FORMAT, with "gives it away" */
static const char FORMAT[] =
    "Write each note like this, as many as are needed, and nothing around them:\n"
    "<note>\n"
    "<quote>the exact words of the chapter the note is about, copied character for character: a phrase, a sentence or "
    "two</quote>\n"
    "<kind>one of: slop, cliché, repetition, continuity, error, dialogue, pacing, underdeveloped, gives it away, "
    "other</kind>\n"
    "<why>what is wrong and why it matters, one to three sentences</why>\n"
    "<suggestion>only if a concrete alternative clearly helps: the replacement for the quoted words, minimal; else leave "
    "this line out</suggestion>\n"
    "</note>\n"
    "gives it away: a character says or shows too early or too plainly what they would hide. Use what the cast list says "
    "they keep secret.\n"
    "Go through the chapter scene by scene before you decide. If after that it really needs no notes, write <none/> and "
    "then, in three or four sentences, what the chapter does well and why nothing needs changing.";
static const char HINT[] =
    "A mechanical checker marked these patterns. They are not errors in themselves: judge whether each is a problem here, "
    "and only write a note for those that are.\n";

#define LONG_NOTE 400               /* a note on a longer stretch is only drawn while you look at it */
#define HINTS 25

typedef struct {
    char project[128], file[16];
    Notes l;
} Set;

static struct {
    SxApp *app;
    SxWindow *win;
    ReviewHost h;
    int shown;
    SxWidget *check, *review, *stop, *slop, *which, *kinds, *status, *list, *view, *try_it, *ask, *done, *dismiss, *reopen;
    Set *sets;
    int n_sets, cur;                    /* the open chapter's (-1 none) */
    int *rows, n_rows, now;             /* the list's notes; the one looked at (ids; 0 none) */
    int *marked, n_marked;              /* the notes with a place in the editor, in the marks' order */
    /* a review coming */
    Stream *stream;
    char *live, *text, *prompt, *why_none;
    char by[200], who[128], style[32], project[128], file[16];
    size_t from, to, *at, *len;         /* the selection (0, 0: all of it); the parts */
    int parts, part, got, lost, plain, stopped;
    unsigned waiting;
    int waited;
    time_t began;
} R;

/* ---- the notes of the open chapter ---- */
static Notes *here(void)
{
    static Notes none;
    return R.cur >= 0 ? &R.sets[R.cur].l : &none;
}

static Note *by_id(int id)
{
    Notes *l = here();
    for (int i = 0; id && i < l->n; i++)
        if (l->v[i].id == id)
            return &l->v[i];
    return NULL;
}

static int set_of(const char *project, const char *file, int make)
{
    for (int i = 0; i < R.n_sets; i++)
        if (!strcmp(R.sets[i].project, project) && !strcmp(R.sets[i].file, file))
            return i;
    Set *m = make ? realloc(R.sets, sizeof *m * (size_t) (R.n_sets + 1)) : NULL;
    if (!m)
        return -1;
    R.sets = m;
    memset(&m[R.n_sets], 0, sizeof *m);
    snprintf(m[R.n_sets].project, sizeof m->project, "%s", project);
    snprintf(m[R.n_sets].file, sizeof m->file, "%s", file);
    return R.n_sets++;
}

int review_open(const char *file)
{
    WrProject *p = R.win ? R.h.project() : NULL;
    int s = p ? set_of(p->id, file, 0) : -1, n = 0;
    for (int i = 0; s >= 0 && i < R.sets[s].l.n; i++)
        n += R.sets[s].l.v[i].status == NOTE_OPEN;
    return n;
}

static int by_place(const void *a, const void *b)
{
    const Note *x = a, *y = b;
    return x->at < y->at ? -1 : x->at > y->at ? 1 : x->id - y->id;
}

/* the notes onto their places in the editor; the long ones first: drawn over by the others */
static void put_marks(void)
{
    Notes *l = here();
    size_t (*at)[2] = calloc((size_t) l->n + 1, sizeof *at);
    unsigned char *unseen = calloc((size_t) l->n + 1, 1);
    int *ids = calloc((size_t) l->n + 1, sizeof *ids), n = 0, now = -1;
    for (int pass = 0; at && unseen && ids && pass < 2; pass++)
        for (int i = 0; i < l->n; i++) {
            Note *k = &l->v[i];
            size_t len = strlen(k->quote);
            if (k->status != NOTE_OPEN || !k->placed || (len > LONG_NOTE) != !pass)
                continue;
            at[n][0] = k->at;
            at[n][1] = k->at + len;
            unseen[n] = len > LONG_NOTE && k->id != R.now;
            if (k->id == R.now)
                now = n;
            ids[n++] = k->id;
        }
    free(R.marked);
    R.marked = ids;
    R.n_marked = n;
    if (at && unseen)
        R.h.marks_set(at, unseen, n, now);
    free(at);
    free(unseen);
}

/* the notes as the typing left them; 1: one is outdated now */
static int follow(void)
{
    if (!R.n_marked)
        return 0;
    size_t (*at)[2] = calloc((size_t) R.n_marked, sizeof *at);
    char *text = R.h.text();
    int gone = 0, n = at ? R.h.marks_get(at, R.n_marked) : 0;
    for (int i = 0; text && i < n; i++) {
        Note *k = by_id(R.marked[i]);
        if (!k || k->status != NOTE_OPEN)
            continue;
        size_t len = at[i][1] > at[i][0] ? at[i][1] - at[i][0] : 0;
        k->at = at[i][0];
        if (len == strlen(k->quote) && !strncmp(text + k->at, k->quote, len))
            continue;
        char *is = notes_same(text + k->at, len, k->original) ? strndup(text + k->at, len) : NULL;
        if (is) {
            free(k->quote);
            k->quote = is;
        } else {
            k->status = NOTE_OUTDATED;
            gone = 1;
        }
    }
    free(text);
    free(at);
    return gone;
}

static void place(Note *k, const char *text)
{
    size_t a, b;
    if (k->status != NOTE_OPEN)
        return;
    if (!notes_place(text, k, &a, &b)) {
        k->status = NOTE_OUTDATED;
        return;
    }
    char *q = strndup(text + a, b - a);
    if (q) {
        free(k->quote);
        k->quote = q;
        k->at = a;
    }
}

/* ---- the list, and the note you look at ---- */
static void one_line(const char *s, char *out, size_t n, size_t chars)
{
    size_t k = 0, c = 0;
    for (; *s && k + 8 < n && c < chars; s++) {
        char ch = *s == '\n' || *s == '\t' ? ' ' : *s;
        if (ch == ' ' && k && out[k - 1] == ' ')
            continue;
        out[k++] = ch;
        c += ((unsigned char) *s & 0xc0) != 0x80;
    }
    while (((unsigned char) *s & 0xc0) == 0x80 && k + 5 < n)
        out[k++] = *s++;
    out[k] = 0;
    if (*s)
        strcpy(out + k, "…");
}

static const char *state_name(const Note *k)
{
    static const char *const N[] = { N_("open"), N_("outdated"), N_("done"), N_("dismissed") };
    return _(N[k->status]);
}

static void show_note(void)
{
    Note *k = by_id(R.now);
    int open = k && k->status == NOTE_OPEN;
    sx_widget_disable(R.try_it, !open || !k->placed || !*k->suggestion);
    sx_widget_disable(R.ask, !k);
    sx_widget_disable(R.done, !open);
    sx_widget_disable(R.dismiss, !open);
    sx_widget_disable(R.reopen, !k || (k->status != NOTE_DONE && k->status != NOTE_DISMISSED));
    char quote[700], *t = NULL;
    if (k) {
        one_line(k->quote, quote, sizeof quote, 300);
        if (asprintf(&t, "%s · %s · %s\n\n“%s”\n\n%s%s%s%s%s", _(NOTE_KIND_NAMES[k->kind]), k->by, state_name(k), quote, k->why,
                     *k->suggestion ? "\n\n" : "", *k->suggestion ? _("Suggestion: ") : "", k->suggestion,
                     k->status == NOTE_OUTDATED ? _("\n\nThe passage changed too much since.")
                     : !k->placed ? _("\n\nThese words aren't in the chapter.") : "") < 0)
            t = NULL;
    }
    sx_textbox_set(R.view, t ? t : "");
    free(t);
}

static void say_idle(void)
{
    char line[200] = "";
    const char *file = R.h.file();
    if (*file) {
        int n = review_open(file);
        snprintf(line, sizeof line, ngettext("%d open note in this chapter", "%d open notes in this chapter", (unsigned long) n), n);
    }
    sx_label_set(R.status, line);
}

static void fill(void)
{
    if (!R.win)
        return;
    Notes *l = here();
    int which = sx_dropdown_get(R.which), kind = sx_dropdown_get(R.kinds) - 1, sel = -1, n = 0;
    char **items = calloc((size_t) l->n + 1, sizeof *items);
    int *rows = calloc((size_t) l->n + 1, sizeof *rows);
    for (int i = 0; items && rows && i < l->n; i++) {
        const Note *k = &l->v[i];
        int in = which == 0 ? k->status == NOTE_OPEN : which == 1 ? k->status == NOTE_OUTDATED
                 : which == 2 ? k->status == NOTE_DONE || k->status == NOTE_DISMISSED : 1;
        if (!in || (kind >= 0 && k->kind != kind))
            continue;
        char quote[300];
        one_line(k->quote, quote, sizeof quote, 70);
        if (asprintf(&items[n], "%s%s%s: “%s”", _(NOTE_KIND_NAMES[k->kind]), k->status == NOTE_OPEN ? "" : " · ",
                     k->status == NOTE_OPEN ? "" : state_name(k), quote) < 0) {
            items[n] = NULL;
            break;
        }
        char fit[600];                          /* with … where the list ends */
        int room = R.list->w - 2 * sx_pt(R.app, 12);
        sx_text_fit(R.app, R.app->font, items[n], room > 0 ? room : 9999, fit, sizeof fit);
        free(items[n]);
        if (!(items[n] = strdup(fit)))
            break;
        if (k->id == R.now)
            sel = n;
        rows[n++] = k->id;
    }
    free(R.rows);
    R.rows = rows;
    R.n_rows = rows ? n : 0;
    if (sel < 0)
        R.now = 0;
    sx_list_set_items(R.list, (const char *const *) items, n, sel);
    for (int i = 0; items && i < n; i++)
        free(items[i]);
    free(items);
    show_note();
    if (!review_busy())
        say_idle();
}

static void changed(void)               /* the notes: everywhere they show */
{
    put_marks();
    fill();
    R.h.relabel();
}

static void picked(SxWidget *w, void *d)
{
    (void) d;
    int row = sx_list_get(w);
    if (row < 0 || row >= R.n_rows)
        return;
    R.now = R.rows[row];
    if (follow())
        changed();
    Note *k = by_id(R.now);
    put_marks();
    show_note();
    if (k && k->status == NOTE_OPEN && k->placed)
        R.h.select(k->at, k->at + strlen(k->quote));
}

static void filter_changed(SxWidget *w, void *d)
{
    (void) w, (void) d;
    fill();
    put_marks();
}

static void set_status(int status)
{
    follow();
    Note *k = by_id(R.now);
    if (!k)
        return;
    if (status == NOTE_OPEN) {          /* back on its passage, if that is still there */
        char *text = R.h.text();
        k->status = NOTE_OPEN;
        if (text && k->placed)
            place(k, text);
        free(text);
    } else {
        k->status = status;
    }
    changed();
}

static void done_clicked(SxWidget *w, void *d) { (void) w, (void) d; set_status(NOTE_DONE); }
static void dismiss_clicked(SxWidget *w, void *d) { (void) w, (void) d; set_status(NOTE_DISMISSED); }
static void reopen_clicked(SxWidget *w, void *d) { (void) w, (void) d; set_status(NOTE_OPEN); }

static void try_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    follow();
    Note *k = by_id(R.now);
    if (!k || k->status != NOTE_OPEN || !k->placed || !*k->suggestion)
        return;
    Sug *s = NULL;
    int id = k->id, n = sug_diff(k->quote, k->suggestion, k->at, k->by, &s), in = n ? R.h.suggest(s, n) : 0;
    sug_free(s, n);
    char line[200];
    snprintf(line, sizeof line, in == 1 ? _("→ %d change put into the text") : _("→ %d changes put into the text"), in);
    if (in && (k = by_id(id)))
        k->status = NOTE_DONE;
    changed();
    R.h.status(line);
}

static void ask_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    Note *k = by_id(R.now);
    if (!k)
        return;
    if (k->status == NOTE_OPEN && k->placed)
        R.h.select(k->at, k->at + strlen(k->quote));
    char *t = NULL;
    if (asprintf(&t, _("About this passage: %s "), k->why) < 0)
        return;
    R.h.show_tab(0);
    talk_ask(t);
    free(t);
}

/* ---- new notes: those of the same source still open go ---- */
static void clear_open(Notes *l, int check)
{
    int n = 0;
    for (int i = 0; i < l->n; i++)
        if (l->v[i].check == check && l->v[i].status == NOTE_OPEN)
            note_clear(&l->v[i]);
        else
            l->v[n++] = l->v[i];
    l->n = n;
}

static void take_over(Notes *to, Notes *found)
{
    Note *m = found->n ? realloc(to->v, sizeof *m * (size_t) (to->n + found->n)) : NULL;
    if (!m) {
        notes_free(found);
        return;
    }
    to->v = m;
    memcpy(m + to->n, found->v, sizeof *m * (size_t) found->n);
    to->n += found->n;
    free(found->v);
    found->v = NULL;
    found->n = 0;
    qsort(to->v, (size_t) to->n, sizeof *to->v, by_place);
}

static void check_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    WrProject *p = R.h.project();
    if (!p || !*R.h.file())
        return;
    if (R.cur < 0)
        R.cur = set_of(p->id, R.h.file(), 1);
    if (R.cur < 0)
        return;
    follow();
    char *text = R.h.text();
    Notes found = { 0 }, *l = here();
    if (text)
        notes_check(text, 0, (size_t) -1, 1, &found);
    free(text);
    clear_open(l, 1);
    int n = 0, before = 0;
    for (int i = 0; i < found.n; i++) {     /* what you dismissed stays dismissed */
        int known = 0;
        for (int q = 0; q < l->n && !known; q++)
            known = l->v[q].check && l->v[q].kind == found.v[i].kind && !strcmp(l->v[q].original, found.v[i].quote) &&
                    (l->v[q].status == NOTE_DONE || l->v[q].status == NOTE_DISMISSED);
        if (known) {
            before++;
            note_clear(&found.v[i]);
        } else {
            found.v[n++] = found.v[i];
        }
    }
    found.n = n;
    if (!n)
        notes_free(&found);
    take_over(l, &found);
    changed();
    char line[200];
    int k = snprintf(line, sizeof line, ngettext("Check: %d thing to look at", "Check: %d things to look at", (unsigned long) n), n);
    if (before && k > 0 && (size_t) k < sizeof line)
        snprintf(line + k, sizeof line - (size_t) k, _(" (%d more already done or dismissed)"), before);
    R.h.status(line);
}

static void slop_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char path[1200];
    notes_slop_path(path, sizeof path);
    char *argv[] = { "slynxedit", path, NULL };
    sx_spawn(argv, NULL);
}

/* ---- a review: one request per part of the chapter ---- */
int review_busy(void)
{
    return R.parts > 0;
}

static void busy(void)
{
    int on = review_busy();
    sx_widget_show(R.review, R.shown && !on);
    sx_widget_show(R.stop, R.shown && on);
    sx_window_relayout(R.win);
}

static void over(void)                  /* the review is done, or given up */
{
    free(R.live);
    free(R.text);
    free(R.prompt);
    free(R.why_none);
    free(R.at);
    free(R.len);
    R.live = R.text = R.prompt = R.why_none = NULL;
    R.at = R.len = NULL;
    R.parts = 0;
    if (R.waiting)
        sx_after_cancel(R.app, R.waiting);
    R.waiting = 0;
    busy();
    say_idle();
}

/* text[from, to) cut at paragraph ends (a paragraph longer than room: at a space) into parts of about the same size */
static int cut_parts(const char *text, size_t from, size_t to, size_t room, size_t **at, size_t **len)
{
    size_t all = to - from, n = (all + room - 1) / room;
    for (;; n++) {                      /* one more while they come out too long */
        size_t *a = calloc(n ? n : 1, sizeof *a), *l = calloc(n ? n : 1, sizeof *l), pos = from, k = 0;
        int fits = a && l;
        for (; fits && k < n && pos < to; k++) {
            size_t end = k + 1 == n ? to : from + all * (k + 1) / n;
            if (end < to) {
                size_t e = end;
                while (e > pos && text[e - 1] != '\n')
                    e--;
                if (e == pos)
                    for (e = end; e > pos && text[e - 1] != ' ';)
                        e--;
                end = e > pos ? e : end;
                while (end < to && ((unsigned char) text[end] & 0xc0) == 0x80)
                    end++;
            }
            a[k] = pos;
            l[k] = end - pos;
            fits = l[k] <= room + 4 || n > 200;
            pos = end;
        }
        if (fits || !a || !l) {
            *at = a;
            *len = l;
            return a && l ? (int) k : 0;
        }
        free(a);
        free(l);
    }
}

static void next_part(void);

static int asked;                           /* a stream's number: one stopped with its window says nothing to the next */

static void on_piece(const char *text, void *data)
{
    if ((int) (intptr_t) data != asked)
        return;
    size_t a = R.live ? strlen(R.live) : 0, b = strlen(text);
    char *m = R.win ? realloc(R.live, a + b + 1) : NULL;
    if (m) {
        memcpy(m + a, text, b + 1);
        R.live = m;
    }
}

static void add_why(const char *why)
{
    char *t = NULL;
    if (asprintf(&t, "%s%s%s", R.why_none ? R.why_none : "", R.why_none ? "\n\n" : "", why) < 0)
        return;
    free(R.why_none);
    R.why_none = t;
}

/* a part's answer: its notes to the chapter's (which may not be the open one any more) */
static void take_answer(char *answer)
{
    Notes found = { 0 };
    char *a = sx_trim(answer);
    notes_parse(a, &found);
    if (!found.n) {
        const char *none = strstr(a, "<none");
        R.plain |= !none && *a;
        if (none && strchr(none, '>'))
            none = strchr(none, '>') + 1;
        while (none && (*none == ' ' || *none == '\n'))
            none++;
        if (none ? *none : *a)
            add_why(none ? none : a);
        return;
    }
    int open = !strcmp(R.file, R.h.file()) && R.h.project() && !strcmp(R.h.project()->id, R.project);
    if (open)
        follow();
    int s = set_of(R.project, R.file, 1);
    if (s < 0) {
        notes_free(&found);
        return;
    }
    if (open)
        R.cur = s;
    Notes *l = &R.sets[s].l;
    if (!R.got && R.from == R.to)
        clear_open(l, 0);                   /* all of it read anew */
    char *text = open ? R.h.text() : strdup(R.text);
    for (int i = 0; i < found.n; i++) {
        Note *k = &found.v[i];
        size_t f, t;
        snprintf(k->by, sizeof k->by, "%s", R.by);
        k->at = R.at[R.part];
        k->placed = text && notes_find(text, k->quote, k->at, &f, &t);
        if (k->placed) {
            char *q = strndup(text + f, t - f), *o = strndup(text + f, t - f);
            if (q && o) {
                free(k->quote);
                free(k->original);
                k->quote = q;
                k->original = o;
                k->at = f;
            }
        } else {
            R.lost++;
        }
    }
    free(text);
    R.got += found.n;
    take_over(l, &found);
    if (open)
        changed();
    else
        R.h.relabel();
}

static void finished(void)
{
    char line[400];
    int n = R.got;
    if (n || !R.why_none) {
        int k = snprintf(line, sizeof line, ngettext("%s: %d note in %d s", "%s: %d notes in %d s", (unsigned long) n), R.who, n,
                         (int) (time(NULL) - R.began));
        if (R.lost && k > 0 && (size_t) k < sizeof line)
            snprintf(line + k, sizeof line - (size_t) k, _(", %d on words that aren't in the chapter"), R.lost);
    } else {                                /* why it has none, or what it said instead: in Talk */
        char *shown = NULL;
        if (asprintf(&shown, "%s%s", R.plain ? "" : _("**Review: no notes.** "), R.why_none) >= 0)
            talk_add(R.file, R.why_none, shown, R.who);
        free(shown);
        snprintf(line, sizeof line, R.plain ? _("%s answered without notes: it's in Talk") : _("%s: no notes. Why is in Talk"), R.who);
    }
    over();
    R.h.status(line);
}

static void on_done(const char *error, void *data)
{
    if (!R.win || !R.stream || (int) (intptr_t) data != asked)  /* the window went meanwhile */
        return;
    R.stream = NULL;
    char *answer = R.live ? R.live : strdup("");
    R.live = NULL;
    if (R.stopped || (error && *error)) {   /* the parts read before stay */
        char line[600];
        if (R.stopped)
            snprintf(line, sizeof line, "%s", _("Review stopped"));
        else
            snprintf(line, sizeof line, _("Writing: no review: %s"), error);
        free(answer);
        over();
        R.h.status(line);
        return;
    }
    if (answer)
        take_answer(answer);
    free(answer);
    R.part++;
    next_part();
}

/* what Check finds in this part, for the persona to judge */
static char *hints(size_t from, size_t to)
{
    Notes l = { 0 };
    notes_check(R.text, from, to, 0, &l);
    char *o = l.n ? calloc(1, sizeof HINT + HINTS * 900) : NULL;
    if (o)
        strcpy(o, HINT);
    for (int i = 0; o && i < l.n && i < HINTS; i++) {
        char quote[520];
        one_line(l.v[i].quote, quote, sizeof quote, 120);
        size_t k = strlen(o);
        snprintf(o + k, 900, "%s- %s: “%s” (%.*s)", i ? "\n" : "", NOTE_KIND_NAMES[l.v[i].kind], quote,
                 (int) strcspn(l.v[i].why, "."), l.v[i].why);
    }
    notes_free(&l);
    return o;
}

static void next_part(void)
{
    if (R.part >= R.parts) {
        finished();
        return;
    }
    char line[300], *part = NULL, *user = NULL;
    if (R.parts > 1)
        snprintf(line, sizeof line, _("%s is reading part %d of %d…"), R.who, R.part + 1, R.parts);
    else
        snprintf(line, sizeof line, R.from < R.to ? _("%s is reading the selection…") : _("%s is reading the chapter…"), R.who);
    sx_label_set(R.status, line);
    size_t a = R.at[R.part], b = a + R.len[R.part], all = strlen(R.text), room = talk_room(), from = a, to = b;
    if (R.parts > 1) {
        if (asprintf(&part, "\n\nThis is part %d of %d; the other parts are read separately.", R.part + 1, R.parts) < 0)
            part = NULL;
    } else if (R.from < R.to) {             /* a selection: with the chapter around it, as much as fits */
        size_t spare = room > 2 * (b - a) ? (room - 2 * (b - a)) / 2 : 0;
        from = a > spare ? a - spare : 0;
        to = all - b > spare ? b + spare : all;
        while (from && ((unsigned char) R.text[from] & 0xc0) == 0x80)
            from--;
        while (to < all && ((unsigned char) R.text[to] & 0xc0) == 0x80)
            to++;
        if (asprintf(&part, "\n\nReview only this passage of the chapter (the rest is there for context):\n<selected>\n%.*s\n"
                            "</selected>", (int) (b - a), R.text + a) < 0)
            part = NULL;
    }
    char *hint = hints(a, b), *system = talk_system(R.text, from, to);
    if (asprintf(&user, "%s%s%s%s\n\n%s", R.prompt, part ? part : "", hint ? "\n\n" : "", hint ? hint : "", FORMAT) < 0)
        user = NULL;
    SxJson *req = sx_json_new_object(), *msgs = sx_json_new_array();
    const char *say[2][2] = { { "system", system }, { "user", user } };
    for (int i = 0; i < 2; i++) {
        SxJson *m = sx_json_new_object();
        sx_json_set(m, "role", sx_json_new_string(say[i][0]));
        sx_json_set(m, "content", sx_json_new_string(say[i][1] ? say[i][1] : ""));
        sx_json_push(msgs, m);
    }
    free(part);
    free(hint);
    free(system);
    free(user);
    sx_json_set(req, "messages", msgs);
    sx_json_set(req, "stream", sx_json_new_bool(1));
    app_controls(req, talk_persona(), !strcasecmp(R.style, "Factual") ? 1 : !strcasecmp(R.style, "Creative") ? 2
                 : !strcasecmp(R.style, "Story") ? 3 : 0, talk_think());
    char *body = sx_json_write(req, 0);
    sx_json_free(req);
    StreamCalls calls = { .piece = on_piece, .done = on_done, .data = (void *) (intptr_t) ++asked };
    R.stream = body ? stream_start(R.app, body, &calls) : NULL;
    free(body);
    if (!R.stream) {
        over();
        R.h.status(_("Writing: the model couldn't be asked"));
    }
}

static void start(void)                     /* the model answers: now its context is known */
{
    size_t to = R.from < R.to ? R.to : strlen(R.text);
    R.parts = cut_parts(R.text, R.from, to, R.from < R.to ? talk_room() / 2 : talk_room(), &R.at, &R.len);
    R.part = 0;
    if (!R.parts) {
        over();
        return;
    }
    next_part();
}

static void wait_tick(SxApp *app, void *d)
{
    (void) d;
    R.waiting = 0;
    if (!R.win || !R.parts)
        return;
    if (*app_running() && !app_starting()) {
        start();
        return;
    }
    if (++R.waited > 360) {                 /* three minutes */
        over();
        R.h.status(_("Writing: the model didn't come up"));
        return;
    }
    R.waiting = sx_after(app, 500, wait_tick, NULL);
}

void review_run(const char *name, const char *style, const char *prompt)
{
    const Persona *p = talk_persona();
    WrProject *pr = R.h.project();
    if (review_busy() || !p || !pr || !*R.h.file())
        return;
    if (talk_busy()) {
        R.h.status(_("Talk is still answering"));
        return;
    }
    R.h.save();
    follow();
    R.text = R.h.text();
    R.prompt = strdup(prompt);
    if (!R.text || !R.prompt || !wr_words(wr_body_of(R.text))) {
        over();
        return;
    }
    const Note *k = by_id(R.now);
    if (!R.h.selection(&R.from, &R.to) ||   /* the note you look at is selected: that's no wish */
        (k && R.from == k->at && R.to == k->at + strlen(k->quote)))
        R.from = R.to = 0;
    snprintf(R.who, sizeof R.who, "%s", p->name);
    snprintf(R.by, sizeof R.by, strcmp(name, "Review") ? "%s · %s" : "%s", p->name, name);
    snprintf(R.style, sizeof R.style, "%s", style);
    snprintf(R.project, sizeof R.project, "%s", pr->id);
    snprintf(R.file, sizeof R.file, "%s", R.h.file());
    R.got = R.lost = R.plain = R.stopped = R.waited = 0;
    R.parts = 1;                            /* busy from here on */
    R.began = time(NULL);
    if (*app_running() && !app_starting()) {
        busy();
        start();
        return;
    }
    char why[300] = "";
    if (!app_starting() && app_start_for(p, why, sizeof why)) {
        char line[500];
        snprintf(line, sizeof line, _("Writing: %s"), *why ? why : _("the model couldn't be started"));
        over();
        R.h.status(line);
        return;
    }
    sx_label_set(R.status, _("Starting the model…"));
    busy();
    R.waiting = sx_after(R.app, 500, wait_tick, NULL);
}

static void review_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    const char *name, *style, *prompt;
    if (talk_review_template(&name, &style, &prompt))
        review_run(name, style, prompt);
    else
        R.h.status(_("No template for a review (on: review) in the templates folder"));
}

static void stop_clicked(SxWidget *w, void *d)
{
    (void) w, (void) d;
    R.stopped = 1;
    if (R.stream)
        stream_stop(R.stream);
    else
        over();
}

/* ---- as the editor goes ---- */
void review_leave(void)
{
    if (!R.win)
        return;
    follow();
    R.cur = -1;
    R.n_marked = 0;
}

void review_chapter_changed(void)
{
    if (!R.win)
        return;
    WrProject *p = R.h.project();
    const char *file = R.h.file();
    R.cur = p && *file ? set_of(p->id, file, 0) : -1;
    char *text = R.cur >= 0 ? R.h.text() : NULL;
    for (int i = 0; text && i < here()->n; i++)
        if (here()->v[i].placed)
            place(&here()->v[i], text);
    free(text);
    sx_widget_disable(R.check, !*file);
    sx_widget_disable(R.review, !*file);
    put_marks();
    fill();
}

void review_typed(void)
{
    if (R.win && follow())
        changed();
}

void review_drop(const char *file)
{
    WrProject *p = R.win ? R.h.project() : NULL;
    int s = p ? set_of(p->id, file, 0) : -1;
    if (s < 0)
        return;
    if (R.cur == s)
        R.n_marked = 0;
    notes_free(&R.sets[s].l);
}

/* ---- the tab ---- */
void review_place(int x, int y, int w, int h)
{
    if (!R.win)
        return;
    SxApp *a = R.app;
    int p = sx_space(a, SX_TO_LABEL), ch = sx_control_height(a), bw, bh, bottom = y + h;
    int sh = sx_font_height(a->font_small) + sx_pt(a, 3), bx = x;
    SxWidget *top[] = { R.check, review_busy() ? R.stop : R.review, R.slop };
    for (int i = 0; i < 3; i++) {
        sx_widget_size(top[i], &bw, &bh);
        if (i && bx + bw > x + w)
            bx = x, y += ch + p / 2;
        sx_widget_place(top[i], i == 2 && bx + bw <= x + w ? x + w - bw : bx, y, bw, ch);
        bx += bw + p / 2;
    }
    y += ch + p / 2;
    int half = (w - p / 2) / 2;
    sx_widget_place(R.which, x, y, half, ch);
    sx_widget_place(R.kinds, x + half + p / 2, y, w - half - p / 2, ch);
    y += ch + p / 2;
    sx_widget_place(R.status, x, y, w, sh);
    y += sh + p / 2;
    SxWidget *foot[] = { R.try_it, R.ask, R.done, R.dismiss, R.reopen };
    int rows = 1;
    bx = x;
    for (int i = 0; i < 5; i++) {               /* as many rows as they need */
        sx_widget_size(foot[i], &bw, &bh);
        if (bx > x && bx + bw > x + w)
            bx = x, rows++;
        bx += bw + p / 2;
    }
    int fy = bottom - rows * ch - (rows - 1) * (p / 2);
    int room = fy - p / 2 - y, vh = room * 2 / 5;
    int was = R.list->w;
    sx_widget_place(R.list, x, y, w, room - vh - p / 2 > sx_pt(a, 30) ? room - vh - p / 2 : sx_pt(a, 30));
    sx_widget_place(R.view, x, fy - p / 2 - vh, w, vh > sx_pt(a, 22.5) ? vh : sx_pt(a, 22.5));
    bx = x;
    for (int i = 0; i < 5; i++) {
        sx_widget_size(foot[i], &bw, &bh);
        if (bx > x && bx + bw > x + w)
            bx = x, fy += ch + p / 2;
        sx_widget_place(foot[i], bx, fy, bw, ch);
        bx += bw + p / 2;
    }
    if (was != R.list->w)
        fill();                         /* its rows cut where it ends now */
}

void review_show(int on)
{
    R.shown = on;
    SxWidget *all[] = { R.check, R.slop, R.which, R.kinds, R.status, R.list, R.view, R.try_it, R.ask, R.done, R.dismiss, R.reopen };
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        sx_widget_show(all[i], on);
    busy();
}

void review_init(SxApp *app, SxWindow *win, const ReviewHost *host)
{
    memset(&R, 0, sizeof R);
    R.app = app;
    R.win = win;
    R.h = *host;
    R.cur = -1;
    struct { SxWidget **w; const char *text, *tip; void (*cb)(SxWidget *, void *); int kind; } B[] = {
        { &R.check, N_("Check"), N_("Looks for patterns, without a model"), check_clicked, SX_BUTTON_NORMAL },
        { &R.review, N_("Review"), N_("The persona chosen in Talk reads the chapter or the selection & writes notes"),
          review_clicked, SX_BUTTON_ACCENT },
        { &R.stop, N_("Stop"), NULL, stop_clicked, SX_BUTTON_NORMAL },
        { &R.slop, N_("Slop list…"), N_("The phrases Check looks for"), slop_clicked, SX_BUTTON_NORMAL },
        { &R.try_it, N_("Try it"), N_("The suggestion into the text, as a change to take or decline"), try_clicked,
          SX_BUTTON_NORMAL },
        { &R.ask, N_("Ask…"), N_("Talk about this note"), ask_clicked, SX_BUTTON_NORMAL },
        { &R.done, N_("Done"), NULL, done_clicked, SX_BUTTON_NORMAL },
        { &R.dismiss, N_("Dismiss"), N_("Not a problem here"), dismiss_clicked, SX_BUTTON_NORMAL },
        { &R.reopen, N_("Reopen"), NULL, reopen_clicked, SX_BUTTON_NORMAL } };
    for (size_t i = 0; i < sizeof B / sizeof *B; i++) {
        *B[i].w = sx_button_new(win, _(B[i].text), B[i].kind);
        sx_widget_on_change(*B[i].w, B[i].cb, NULL);
        if (B[i].tip)
            sx_widget_tip(*B[i].w, _(B[i].tip));
    }
    const char *which[] = { _("Open notes"), _("Outdated"), _("Done or dismissed"), _("All") }, *kinds[NOTE_KINDS + 1] = { _("All kinds") };
    for (int i = 0; i < NOTE_KINDS; i++)
        kinds[i + 1] = _(NOTE_KIND_NAMES[i]);
    R.which = sx_dropdown_new(win, which, 4, 0);
    R.kinds = sx_dropdown_new(win, kinds, NOTE_KINDS + 1, 0);
    sx_widget_on_change(R.which, filter_changed, NULL);
    sx_widget_on_change(R.kinds, filter_changed, NULL);
    R.status = sx_label_new(win, "", SX_LABEL_SMALL);
    static const char *const NONE[] = { "" };
    R.list = sx_list_new(win, NONE, 0, -1);
    sx_widget_on_change(R.list, picked, NULL);
    R.view = sx_textbox_new(win, "", 4);
    sx_textbox_wrap(R.view, 1);
    sx_textbox_readonly(R.view, 1);
    review_show(0);
}

void review_close(void)
{
    if (!R.win)
        return;
    Stream *s = R.stream;
    for (int i = 0; i < R.n_sets; i++)
        notes_free(&R.sets[i].l);
    free(R.sets);
    free(R.rows);
    free(R.marked);
    free(R.live);
    free(R.text);
    free(R.prompt);
    free(R.why_none);
    free(R.at);
    free(R.len);
    if (R.waiting)
        sx_after_cancel(R.app, R.waiting);
    memset(&R, 0, sizeof R);
    if (s)
        stream_stop(s);                 /* its done comes after: nothing of the window used then */
}
