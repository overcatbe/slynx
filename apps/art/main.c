/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxart: pictures with your own AI, and looks for the personas. What slynxvoice is for voices.
 *
 *   left         the look that's open (yours first, then the personas'), the prompt, the model, shape,
 *                seed, steps and CFG (empty: the server's own, in grey), style words, face fix, the
 *                LoRAs (a face or a style, trigger word, strength); under it Look ▾ (Rename…, Delete…),
 *                Save as… (a new look, yours or a persona's) and Save (into the one that's open)
 *   right        the picture, under it the earlier ones: a click brings back how it was made
 *   Paint        with what's in the window; Again: the picture shown, with another seed; Stop stops
 *                the server too. One at a time (job.c)
 *
 * Its pictures: ~/.local/share/slynx/slynxart/pictures, each with its .txt (paint.c). Looks: look.c.
 * What's in the window is kept for next time in ~/.cache/slynx/slynxart.
 * slynxart <look's file>: opens that look (AIcoveSX → a persona → Pictures → Edit…); slynxart --for
 * <persona folder>: starts with its LoRA, Save as… is for it (+ New there). */
#define _GNU_SOURCE
#include "job.h"
#include "look.h"
#include "pics.h"
#include "../slynxsys/aiservers.h"
#include "../slynxsys/remote.h"
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXL 300
#define MAXP 64
#define MAXM 40

typedef struct {
    char home[1024];                /* a persona's folder, or your own */
    char name[LOOK_NAME];
    char label[300];
    int own;
} Entry;

typedef struct {
    SxWidget *name, *kind, *trigger, *strength, *remove, *note;
    char path[1300];
    int misfit;                     /* the model couldn't use it, the last time */
} Row;

static struct {
    SxApp *app;
    SxWindow *win;
    SxScroll *sc;
    Entry e[MAXL];
    int n;
    SxWidget *l_look, *look, *l_prompt, *prompt, *l_model, *model, *l_shape, *shape, *l_seed, *seed, *l_steps, *steps,
        *l_cfg, *cfg, *l_style, *style, *l_person, *person, *l_faces, *facefix, *meta, *faces_note, *l_loras, *add;
    Row row[PAINT_LORAS];
    int n_rows;
    char model_val[MAXM][160], model_name[MAXM][200];
    int n_models;
    SxWidget *lmenu, *save_as, *keep;
    SxWidget *view, *strip;
    SxWidget *status, *save, *keep_seed, *again, *stop, *paint;
    char cache[1024], dir[1100];    /* dir: pictures/ is in it */
    char for_pdir[1024];            /* --for */
    char shown[1400];               /* the picture in the view, "" none */
    char lora_dir[1300];            /* where the last LoRA was */
    int choosing, loading;
} W;

static void say(const char *t)
{
    if (W.win)
        sx_label_set(W.status, t);
}

/* ---- the window's values ---- */
static void rows_shown(void)
{
    for (int i = 0; i < PAINT_LORAS; i++) {
        Row *r = &W.row[i];
        int on = i < W.n_rows;
        sx_widget_show(r->name, on);
        sx_widget_show(r->kind, on);
        sx_widget_show(r->trigger, on);
        sx_widget_show(r->strength, on);
        sx_widget_show(r->remove, on);
        sx_widget_show(r->note, on && r->misfit);
    }
    sx_widget_disable(W.add, W.n_rows >= PAINT_LORAS);
    sx_window_relayout(W.win);
}

static void row_get(int i, PaintLora *l)
{
    Row *r = &W.row[i];
    memset(l, 0, sizeof *l);
    snprintf(l->file, sizeof l->file, "%s", r->path);
    snprintf(l->trigger, sizeof l->trigger, "%s", sx_entry_get(r->trigger));
    sx_trim(l->trigger);
    l->style = sx_dropdown_get(r->kind) == 1;
    const char *s = sx_entry_get(r->strength);
    l->strength = *s ? paint_number(s) : 1;
}

static void row_set(int i, const PaintLora *l, int misfit)
{
    Row *r = &W.row[i];
    char t[32];
    snprintf(r->path, sizeof r->path, "%s", l->file);
    const char *base = strrchr(r->path, '/');
    sx_label_set(r->name, base ? base + 1 : r->path);
    sx_widget_tip(r->name, r->path);
    sx_dropdown_set(r->kind, l->style);
    sx_entry_set(r->trigger, l->trigger);
    int s = (int) (l->strength * 100 + (l->strength < 0 ? -0.5 : 0.5));
    snprintf(t, sizeof t, "%s%d.%02d", s < 0 ? "-" : "", abs(s) / 100, abs(s) % 100);
    sx_entry_set(r->strength, s == 100 ? "" : t);
    r->misfit = misfit;
}

static Entry *current(void);

/* the persona it's for (its look is open, or --for), "" none */
static const char *persona_home(void)
{
    Entry *e = current();
    return e && !e->own ? e->home : W.for_pdir;
}

/* Looks like: there with a persona, or when a picture brought one along */
static int person_row(void)
{
    return *persona_home() || *sx_entry_get(W.person);
}

static void ask_get(PaintAsk *a)
{
    paint_init(a);
    int m = sx_dropdown_get(W.model);
    snprintf(a->model, sizeof a->model, "%s", m > 0 && m <= W.n_models ? W.model_val[m - 1] : "");
    snprintf(a->shape, sizeof a->shape, "%s", PAINT_SHAPE[sx_dropdown_get(W.shape) & 3].name);
    snprintf(a->steps, sizeof a->steps, "%s", sx_entry_get(W.steps));
    snprintf(a->cfg, sizeof a->cfg, "%s", sx_entry_get(W.cfg));
    sx_trim(a->cfg);
    snprintf(a->style, sizeof a->style, "%s", sx_entry_get(W.style));
    sx_trim(a->style);
    if (person_row()) {
        snprintf(a->person, sizeof a->person, "%s", sx_entry_get(W.person));
        sx_trim(a->person);
    }
    a->facefix = sx_dropdown_get(W.facefix);
    for (a->n_loras = 0; a->n_loras < W.n_rows; a->n_loras++)
        row_get(a->n_loras, &a->lora[a->n_loras]);
    snprintf(a->desc, sizeof a->desc, "%s", sx_textbox_get(W.prompt));
    sx_trim(a->desc);
    a->seed = atol(sx_entry_get(W.seed));
}

/* the server's own steps and CFG, in grey in the empty fields */
static void show_defaults(void)
{
    int m = sx_dropdown_get(W.model);
    Tool t;
    char s[32] = "", c[32] = "";
    int faces = -1;
    if (ai_helper(TOOL_KIND_PICTURES, m > 0 && m <= W.n_models ? W.model_val[m - 1] : "", NULL, &t)) {
        paint_default(&t, "--steps", s, sizeof s);
        paint_default(&t, "--cfg-scale", c, sizeof c);
        faces = dgl_faces(&t);
    }
    if (W.faces_note->visible != (faces == 0)) {
        sx_widget_show(W.faces_note, faces == 0);
        sx_window_relayout(W.win);      /* its own line under Faces */
    }
    sx_entry_placeholder(W.steps, *s ? s : _("auto"));
    sx_entry_placeholder(W.cfg, *c ? c : _("auto"));
}

static void models_fill(const char *pick)
{
    const char *items[MAXM + 1] = { _("as in Defaults") };
    W.n_models = ai_server_list(TOOL_KIND_PICTURES, pick, W.model_val, W.model_name, MAXM);
    int sel = 0;
    for (int i = 0; i < W.n_models; i++) {
        items[i + 1] = W.model_name[i];
        if (!strcmp(W.model_val[i], pick))
            sel = i + 1;
    }
    sx_dropdown_set_items(W.model, items, W.n_models + 1, sel);
    show_defaults();
}

/* how it's painted into the window; home: whose loras folder names are in */
static void ask_set(const PaintAsk *a, const char *home)
{
    W.loading = 1;
    models_fill(a->model);
    sx_dropdown_set(W.shape, paint_shape(a->shape));
    sx_entry_set(W.steps, a->steps);
    sx_entry_set(W.cfg, a->cfg);
    sx_entry_set(W.style, a->style);
    sx_entry_set(W.person, a->person);
    sx_dropdown_set(W.facefix, a->facefix >= PAINT_FACES_OFF && a->facefix <= PAINT_FACES_STRONG ? a->facefix : PAINT_FACES_NORMAL);
    W.n_rows = a->n_loras;
    for (int i = 0; i < a->n_loras; i++) {
        PaintLora l = a->lora[i];
        char p[1400];
        paint_lora_path(home, &l, p, sizeof p);
        snprintf(l.file, sizeof l.file, "%.1299s", p);
        row_set(i, &l, 0);
    }
    W.loading = 0;
    rows_shown();
}

static void seed_set(long seed)
{
    char t[32] = "";
    if (seed > 0)
        snprintf(t, sizeof t, "%ld", seed);
    sx_entry_set(W.seed, t);
}

static void on_model(SxWidget *w, void *d)
{
    (void) w; (void) d;
    for (int i = 0; i < W.n_rows; i++)
        W.row[i].misfit = 0;        /* another model: not known yet */
    show_defaults();
    rows_shown();
}

/* ---- the looks ---- */
static int by_label(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    return x->own != y->own ? y->own - x->own : strcasecmp(x->label, y->label);
}

static void looks_of(const char *home, const char *who)
{
    static char names[LOOKS_MAX][LOOK_NAME];
    int n = looks_names(home, names, LOOKS_MAX);
    for (int i = 0; i < n && W.n < MAXL; i++) {
        Entry *e = &W.e[W.n];
        if (!sx_fits(e->home, "%s", home))
            return;
        W.n++;
        memcpy(e->name, names[i], sizeof e->name);
        snprintf(e->label, sizeof e->label, "%.150s%s%.95s", who ? who : "", who ? " · " : "", names[i]);
        e->own = !who;
    }
}

/* the list anew, the look of home called name picked ("" none) */
static void looks_fill(const char *home, const char *name)
{
    static char dirs[MAXP][1024], names[MAXP][128];
    const char *items[MAXL + 1] = { _("None") };
    char own[1024];
    W.n = 0;
    looks_own_home(own, sizeof own);
    looks_of(own, NULL);
    int np = persona_list(dirs, names, MAXP), pick = 0;
    for (int i = 0; i < np; i++)
        looks_of(dirs[i], names[i]);
    qsort(W.e, (size_t) W.n, sizeof *W.e, by_label);
    for (int i = 0; i < W.n; i++) {
        items[i + 1] = W.e[i].label;
        if (*name && !strcmp(W.e[i].home, home) && !strcmp(W.e[i].name, name))
            pick = i + 1;
    }
    sx_dropdown_set_items(W.look, items, W.n + 1, pick);
}

static Entry *current(void)
{
    int i = sx_dropdown_get(W.look);
    return i > 0 && i <= W.n ? &W.e[i - 1] : NULL;
}

static void look_buttons(void)
{
    sx_widget_disable(W.keep, !current());
    sx_widget_disable(W.lmenu, !current());
}

static void on_look(SxWidget *w, void *d)
{
    (void) w; (void) d;
    Entry *e = current();
    PaintAsk a;
    look_buttons();
    if (!e)
        return;
    if (!look_read(e->home, e->name, &a)) {
        say(_("That look isn't there any more."));
        looks_fill("", "");
        look_buttons();
        return;
    }
    if (!e->own)
        persona_looks_like(e->home, a.person, sizeof a.person);
    ask_set(&a, e->home);
    say("");
}

static void sweep(void)
{
    PaintAsk a;
    ask_get(&a);
    looks_own_sweep(&a);
}

/* ---- saving one: its LoRAs into the folder first, in the background ---- */
typedef struct {
    char home[1024], name[LOOK_NAME], who[128];     /* who: the persona, "" yours */
    PaintAsk a;
    int is_new;
} Saving;

static void saved(Saving *s)
{
    char t[500];
    int err = look_write(s->home, s->name, &s->a);
    if (err)
        snprintf(t, sizeof t, "%s", strerror(err));
    else if (*s->who)
        snprintf(t, sizeof t, _("Saved for %s as %s."), s->who, s->name);
    else
        snprintf(t, sizeof t, _("Saved: %s."), s->name);
    if (!err) {
        if (*s->who && *s->a.person)
            persona_set_looks_like(s->home, s->a.person);
        if (*s->who)
            look_persona_follows(s->home, "", s->name);
        if (W.win) {
            looks_fill(s->home, s->name);
            look_buttons();
            for (int i = 0; i < W.n_rows && i < s->a.n_loras; i++) {    /* the files it has now */
                PaintLora l;
                char p[1400];
                row_get(i, &l);
                paint_lora_path(s->home, &s->a.lora[i], p, sizeof p);
                const char *was = strrchr(l.file, '/'), *now = strrchr(p, '/');
                if (s->is_new || (was && now && !strcmp(was, now))) {
                    snprintf(l.file, sizeof l.file, "%.1299s", p);
                    row_set(i, &l, W.row[i].misfit);
                }
            }
            if (!*s->who)
                sweep();
        }
    }
    say(t);
    free(s);
}

static void brought(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    if (code == 0)
        saved(data);
    else {
        say(_("Couldn't copy the LoRA."));
        free(data);
    }
}

static void look_save(const char *home, const char *name, const char *who, int is_new)
{
    Saving *s = calloc(1, sizeof *s);
    if (!s)
        return;
    snprintf(s->home, sizeof s->home, "%s", home);
    snprintf(s->name, sizeof s->name, "%s", name);
    snprintf(s->who, sizeof s->who, "%s", who);
    s->is_new = is_new;
    ask_get(&s->a);
    char **argv = look_bring_argv(home, &s->a);
    if (argv && !argv[4])
        saved(s);
    else if (argv && sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, brought, s) > 0)
        say(_("Copying the LoRA …"));
    else {
        say(_("Couldn't copy the LoRA."));
        free(s);
    }
    look_bring_free(argv);
}

static void who_is(const Entry *e, char *out, size_t n)     /* "" yours */
{
    *out = 0;
    if (!e->own)
        persona_head(e->home, "name", out, n);
    if (!e->own && !*out)
        snprintf(out, n, "%s", strrchr(e->home, '/') + 1);
}

static void on_keep(SxWidget *w, void *d)
{
    (void) w; (void) d;
    Entry *e = current();
    char who[128];
    if (!e)
        return;
    who_is(e, who, sizeof who);
    look_save(e->home, e->name, who, 0);
}

/* ---- Save as…: whose, and its name ---- */
static struct {
    SxWindow *win;
    SxWidget *l_for, *forwho, *l_name, *name, *status, *save, *cancel;
    char pdir[MAXP][1024], pname[MAXP][128];
    int np;
    char auto_name[LOOK_NAME];      /* put in for the one chosen: replaced when For changes */
} D;

static void background(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static int place_right(SxWidget *wd, int right, int y, int h)
{
    int bw, bh;
    sx_widget_size(wd, &bw, &bh);
    sx_widget_place(wd, right - bw, y, bw, h);
    return right - bw;
}

static void as_layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_space(a, SX_TO_LABEL), ch = sx_control_height(a);
    int left = 2 * pad, right = w->w - 2 * pad, y = 2 * pad, label = sx_pt(a, 60), fx = left + label;
    sx_widget_place(D.l_for, left, y, label - pad, ch);
    sx_widget_place(D.forwho, fx, y, right - fx, ch);
    y += ch + pad;
    sx_widget_place(D.l_name, left, y, label - pad, ch);
    sx_widget_place(D.name, fx, y, right - fx, ch);
    int bottom = w->h - 2 * pad - ch;
    int x = place_right(D.save, right, bottom, ch);
    x = place_right(D.cancel, x - pad, bottom, ch);
    sx_widget_place(D.status, left, bottom, x - pad - left, ch);
}

static void as_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    D.win = NULL;
}

static void as_for(SxWidget *w, void *d)
{
    (void) w; (void) d;
    int i = sx_dropdown_get(D.forwho);
    const char *now = sx_entry_get(D.name);
    if (*now && strcmp(now, D.auto_name))
        return;                     /* one of your own */
    *D.auto_name = 0;
    if (i > 0)
        look_free_name(D.pdir[i - 1], D.pname[i - 1], D.auto_name, sizeof D.auto_name);
    sx_entry_set(D.name, D.auto_name);
}

static void as_cancel(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (D.win)
        sx_window_close(D.win);
}

static void as_save(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char home[1024], name[300], p[1500];
    if (!D.win)
        return;
    int who = sx_dropdown_get(D.forwho);
    if (who > 0)
        snprintf(home, sizeof home, "%s", D.pdir[who - 1]);
    else
        looks_own_home(home, sizeof home);
    snprintf(name, sizeof name, "%s", sx_entry_get(D.name));
    sx_trim(name);
    if (!*name)
        sx_label_set(D.status, _("It needs a name."));
    else if (!mode_name_ok(name))
        sx_label_set(D.status, _("That name won't do."));
    else if (sx_fits(p, "%s/looks/%s.txt", home, name) && access(p, F_OK) == 0)
        sx_label_set(D.status, _("That name is taken."));
    else {
        look_save(home, name, who > 0 ? D.pname[who - 1] : "", 1);
        sx_window_close(D.win);
    }
}

static void on_save_as(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (D.win) {
        sx_window_present(D.win);
        return;
    }
    D.win = sx_window_new(W.app, _("Save as a look"), 390, 139.5, 315, 127.5, background, NULL, NULL);
    if (!D.win)
        return;
    const char *items[MAXP + 1] = { _("Your looks") };
    Entry *e = current();
    int pick = 0;
    D.np = persona_list(D.pdir, D.pname, MAXP);
    for (int i = 0; i < D.np; i++) {
        items[i + 1] = D.pname[i];
        if (!strcmp(D.pdir[i], e && !e->own ? e->home : W.for_pdir))
            pick = i + 1;
    }
    D.l_for = sx_label_new(D.win, _("For"), SX_LABEL_DIM);
    D.forwho = sx_dropdown_new(D.win, items, D.np + 1, pick);
    sx_widget_on_change(D.forwho, as_for, NULL);
    D.l_name = sx_label_new(D.win, _("Name"), SX_LABEL_DIM);
    D.name = sx_entry_new(D.win, "", "");
    sx_widget_on_change(D.name, as_save, NULL);     /* Enter */
    *D.auto_name = 0;
    as_for(NULL, NULL);
    D.status = sx_label_new(D.win, "", SX_LABEL_DIM);
    D.cancel = sx_button_new(D.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(D.cancel, as_cancel, NULL);
    D.save = sx_button_new(D.win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(D.save, as_save, NULL);
    D.win->layout = as_layout;
    D.win->on_destroy = as_gone;
    sx_window_relayout(D.win);
    sx_window_focus(D.win, D.name);
}

/* ---- Look ▾: Rename…, Delete… ---- */
static void renamed(int button, const char *text, void *data)
{
    Entry *e = data;                /* a copy: the list may be another one by now */
    char to[300], t[400];
    snprintf(to, sizeof to, "%s", text ? text : "");
    sx_trim(to);
    if (button == 1 && strcmp(to, e->name)) {
        int err = mode_name_ok(to) ? look_rename(e->home, e->name, to) : EINVAL;
        if (err)
            say(err == EEXIST ? _("That name is taken.") : err == EINVAL ? _("That name won't do.") : strerror(err));
        else {
            if (!e->own)
                look_persona_follows(e->home, e->name, to);
            looks_fill(e->home, to);
            look_buttons();
            snprintf(t, sizeof t, _("Saved: %s."), to);
            say(t);
        }
    }
    free(e);
}

static void deleted(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    Entry *e = data;
    char t[400];
    if (button == 1) {
        int gone = look_trash(e->home, e->name) == 0;
        snprintf(t, sizeof t, gone ? _("%s is in the trash.") : _("%s couldn't go into the trash."), e->name);
        if (gone) {
            if (e->own)
                sweep();
            else
                look_persona_follows(e->home, e->name, "");
            looks_fill("", "");
            look_buttons();
        }
        say(t);
    }
    free(e);
}

static void lmenu_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) data;
    Entry *e = current(), *copy = e ? malloc(sizeof *copy) : NULL;
    if (!copy)
        return;
    *copy = *e;
    if (item == 0) {
        const char *b[2] = { _("Cancel"), _("Rename") };
        sx_ask_text(W.app, W.win, _("Rename"), e->label, e->name, -1, b, 2, renamed, copy);
    } else {
        const char *b[2] = { _("Cancel"), _("Delete") };
        char t[400];
        SxAskOpts o = { .danger = 1 };
        snprintf(t, sizeof t, _("Delete %s? It goes into the trash."), e->label);
        sx_ask_full(W.app, W.win, _("Delete"), t, b, 2, &o, deleted, copy);
    }
}

static SxMenu *lmenu_make(SxWidget *w, void *data)
{
    (void) w; (void) data;
    SxMenu *m = sx_menu_new(W.app);
    sx_menu_add(m, _("Rename…"), lmenu_pick, NULL);
    sx_menu_add(m, _("Delete…"), lmenu_pick, NULL);
    return m;
}

/* ---- the LoRAs ---- */
static void lora_add(const char *path)
{
    size_t l = strlen(path);
    if (l < 13 || l >= sizeof W.row[0].path || strcasecmp(path + l - 12, ".safetensors")) {
        say(_("A LoRA is a .safetensors file."));
        return;
    }
    if (W.n_rows >= PAINT_LORAS)
        return;
    for (int i = 0; i < W.n_rows; i++)
        if (!strcmp(W.row[i].path, path)) {     /* there already: shown */
            sx_scroll_show(W.sc, W.row[i].trigger);
            return;
        }
    PaintLora one = { .strength = 1 };
    snprintf(one.file, sizeof one.file, "%s", path);
    for (int i = 0; i < W.n_rows; i++)      /* the first is a face, after it styles: yours to change */
        one.style |= sx_dropdown_get(W.row[i].kind) == 0;
    row_set(W.n_rows++, &one, 0);
    rows_shown();
    sx_scroll_show(W.sc, W.row[W.n_rows - 1].trigger);
    say("");
}

static void lora_chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    W.choosing = 0;
    char path[4096];
    if (!W.win || code != 0 || !out || !*out)
        return;
    snprintf(path, sizeof path, "%s", out);
    path[strcspn(path, "\n")] = 0;
    lora_add(path);
    const char *slash = strrchr(path, '/');
    if (slash && slash > path)
        snprintf(W.lora_dir, sizeof W.lora_dir, "%.*s", (int) (slash - path), path);
}

static void on_add(SxWidget *w, void *d)
{
    (void) w; (void) d;
    const char *home = getenv("HOME");
    if (W.choosing)
        return;
    if (!*W.lora_dir || access(W.lora_dir, F_OK) != 0)
        snprintf(W.lora_dir, sizeof W.lora_dir, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", W.lora_dir, NULL };
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, lora_chosen, NULL) > 0)
        W.choosing = 1;
    else
        say(_("The file chooser didn't start."));
}

static void on_remove(SxWidget *w, void *d)
{
    (void) w;
    int i = (int) (intptr_t) d;
    if (i >= W.n_rows)
        return;
    for (int k = i; k + 1 < W.n_rows; k++) {
        PaintLora l;
        row_get(k + 1, &l);
        row_set(k, &l, W.row[k + 1].misfit);
    }
    W.n_rows--;
    rows_shown();
}

/* ---- painting ---- */
static void buttons(void)
{
    int busy = job_busy();
    sx_widget_disable(W.paint, busy);
    sx_widget_disable(W.again, busy || !*W.shown);
    sx_widget_disable(W.stop, !busy);
    sx_widget_disable(W.keep_seed, !*W.shown);
    sx_widget_disable(W.save, !*W.shown);
}

static void show_picture(const char *path)
{
    snprintf(W.shown, sizeof W.shown, "%s", path);
    pic_view_set(W.view, path);
    buttons();
}

static void say_seed(void)          /* and how long it took */
{
    PaintAsk a;
    char t[128] = "", time[32];
    int known = *W.shown && paint_note_read(W.shown, &a);
    if (known && a.seed > 0)
        snprintf(t, sizeof t, _("Seed %ld"), a.seed);
    if (known && a.seconds > 0) {
        paint_time(a.seconds, time, sizeof time);
        size_t k = strlen(t);
        snprintf(t + k, sizeof t - k, "%s%s", k ? " · " : "", time);
    }
    say(t);
}

static void pictures_dir(char *out, size_t n)
{
    snprintf(out, n, "%s/pictures", W.dir);
}

static void painted(const char *picture, const char *why, unsigned misfit)
{
    char dir[1200];
    if (!W.win)
        return;
    if (picture) {
        pictures_dir(dir, sizeof dir);
        pic_strip_load(W.strip, dir, picture);
        show_picture(picture);
        say_seed();
        PaintAsk a;                 /* the rows may have changed meanwhile: by their files */
        if (paint_note_read(picture, &a))
            for (int i = 0; i < W.n_rows; i++) {
                W.row[i].misfit = 0;
                for (int k = 0; k < a.n_loras; k++)
                    W.row[i].misfit |= (misfit >> k & 1) && !strcmp(a.lora[k].file, W.row[i].path);
            }
        rows_shown();
        if (misfit)
            say(_("A LoRA doesn't fit this model."));
    } else
        say(why);
    buttons();
}

static void save_state(void);

static void start(const PaintAsk *a)
{
    char msg[400] = "";
    if (!*a->desc) {
        say(_("It needs a prompt."));
        return;
    }
    save_state();
    if (!job_start(W.app, a, W.dir, sx_check_get(W.meta), say, painted, msg, sizeof msg))
        say(msg);
    buttons();
}

static void on_paint(SxWidget *w, void *d)
{
    (void) w; (void) d;
    PaintAsk a;
    ask_get(&a);
    start(&a);
}

static void on_again(SxWidget *w, void *d)
{
    (void) w; (void) d;
    PaintAsk a;
    if (!*W.shown || !paint_note_read(W.shown, &a))
        return;
    a.seed = 0;
    start(&a);
}

static void on_stop(SxWidget *w, void *d)
{
    (void) w; (void) d;
    job_stop();
}

static void on_keep_seed(SxWidget *w, void *d)
{
    (void) w; (void) d;
    PaintAsk a;
    if (*W.shown && paint_note_read(W.shown, &a))
        seed_set(a.seed);
}

/* ---- the earlier pictures ---- */
static void on_strip(SxWidget *w, void *d)
{
    (void) d;
    PaintAsk a;
    const char *p = pic_strip_path(w);
    show_picture(p);
    if (!*p || !paint_note_read(p, &a))
        return;
    ask_set(&a, "");
    sx_textbox_set(W.prompt, a.desc);
    seed_set(a.seed);
    if (!job_busy())
        say_seed();
}

static void on_view(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char *argv[] = { "slynxview", W.shown, NULL };
    if (*W.shown)
        sx_spawn(argv, NULL);
}

static void copied(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    char t[4200];
    if (code == 0)
        snprintf(t, sizeof t, _("Saved: %s"), (char *) data);
    else
        snprintf(t, sizeof t, _("Couldn't save %s."), (char *) data);
    say(t);
    free(data);
}

static void save_to(SxApp *app, int code, const char *out, void *data)
{
    W.choosing = 0;
    char *from = data, path[4096];
    if (W.win && code == 0 && out && *out) {
        snprintf(path, sizeof path, "%s", out);
        path[strcspn(path, "\n")] = 0;
        const char *ext = strrchr(from, '.'), *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
        if (!dot || dot < slash)
            sx_add_ending(path, sizeof path, ext);
        dot = strrchr(path, '.');
        char *keep = strdup(path);
        char *cp[] = { "cp", "--", from, path, NULL };
        char *conv[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", from, "-q:v", "2", path, NULL };
        if (sx_run_async(app, strcasecmp(dot, ext) ? conv : cp, NULL, NULL, SX_RUN_QUIET, copied, keep) <= 0)
            copied(app, 1, NULL, keep);
    }
    free(from);
}

static void on_save(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (W.choosing || !*W.shown)
        return;
    const char *home = getenv("HOME");
    char *from = strdup(W.shown);
    char *argv[] = { "millersx", "--choose", "save", strrchr(W.shown, '/') + 1, (char *) (home ? home : "/"), NULL };
    if (from && sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, save_to, from) > 0)
        W.choosing = 1;
    else {
        free(from);
        say(_("The file chooser didn't start."));
    }
}

static void strip_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) data;
    if (item == 0) {
        on_save(NULL, NULL);
        return;
    }
    char side[1500], dir[1200], t[400];
    const char *name = strrchr(W.shown, '/');
    if (!name)
        return;
    int gone = sx_trash(W.shown) == 0;
    snprintf(t, sizeof t, gone ? _("%s is in the trash.") : _("%s couldn't go into the trash."), name + 1);
    if (gone) {
        if (sx_fits(side, "%s.txt", W.shown))
            sx_trash(side);
        pictures_dir(dir, sizeof dir);
        pic_strip_load(W.strip, dir, "");
        show_picture("");
    }
    say(t);
}

static void on_strip_menu(SxWidget *w, void *d)
{
    (void) w; (void) d;
    SxMenu *m = sx_menu_new(W.app);
    sx_menu_add(m, _("Save picture…"), strip_pick, NULL);
    sx_menu_add(m, _("Delete"), strip_pick, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- kept for next time ---- */
static void save_state(void)
{
    char p[1100];
    PaintAsk a;
    snprintf(p, sizeof p, "%s/state", W.cache);
    FILE *f = fopen(p, "we");
    if (!f)
        return;
    ask_get(&a);
    Entry *e = current();
    if (e)
        fprintf(f, "look-home: %s\nlook-name: %s\n", e->home, e->name);
    if (*W.lora_dir)
        fprintf(f, "lora-dir: %s\n", W.lora_dir);
    paint_write(f, &a);
    if (sx_check_get(W.meta))
        fprintf(f, "metadata: on\n");
    fprintf(f, "seed: %ld\n\n%s", a.seed, a.desc);
    fclose(f);
}

static void load_state(void)
{
    char p[1100], line[2000], home[1024] = "", name[LOOK_NAME] = "";
    PaintAsk a;
    paint_init(&a);
    snprintf(p, sizeof p, "%s/state", W.cache);
    FILE *f = fopen(p, "re");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!*line)
            break;
        if (!strncmp(line, "look-home: ", 11))
            snprintf(home, sizeof home, "%.1023s", line + 11);
        else if (!strncmp(line, "look-name: ", 11))
            snprintf(name, sizeof name, "%.95s", line + 11);
        else if (!strncmp(line, "lora-dir: ", 10))
            snprintf(W.lora_dir, sizeof W.lora_dir, "%.1299s", line + 10);
        else if (!strncmp(line, "seed: ", 6))
            a.seed = atol(line + 6);
        else if (!strcmp(line, "metadata: on"))
            sx_check_set(W.meta, 1);
        else
            paint_read_line(&a, line);
    }
    if (f) {
        a.desc[fread(a.desc, 1, sizeof a.desc - 1, f)] = 0;
        fclose(f);
    }
    looks_fill(home, name);
    ask_set(&a, "");
    sx_textbox_set(W.prompt, a.desc);
    sx_textbox_cursor_end(W.prompt);
    seed_set(a.seed);
}

/* ---- the window ---- */
static void layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_space(a, SX_TO_LABEL), ch = sx_control_height(a), x, bw, bh;
    int left = 2 * pad, right = w->w - 2 * pad, top = 2 * pad, label = 0;
    int bottom = w->h - 2 * pad - ch;
    int col = (right - left) * 34 / 100, least = sx_pt(a, 300);
    col = col < least ? least : col > sx_pt(a, 465) ? sx_pt(a, 465) : col;
    /* the bottom row, the whole width */
    x = place_right(W.paint, right, bottom, ch);
    x = place_right(W.stop, x - pad, bottom, ch);
    x = place_right(W.again, x - pad, bottom, ch);
    x = place_right(W.keep_seed, x - pad, bottom, ch);
    x = place_right(W.save, x - pad, bottom, ch);
    sx_widget_place(W.status, left, bottom, x - pad - left, ch);
    int end = bottom - 2 * pad;
    /* left, under the settings: the look */
    x = place_right(W.keep, left + col - 2 * pad, end - ch, ch);
    x = place_right(W.save_as, x - pad, end - ch, ch);
    place_right(W.lmenu, x - pad, end - ch, ch);
    /* left: the settings, scrolling when they don't fit */
    SxWidget *names[] = { W.l_look, W.l_prompt, W.l_model, W.l_shape, W.l_seed, W.l_steps, W.l_style, W.l_person, W.l_faces };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        sx_widget_size(names[i], &bw, &bh);
        label = bw > label ? bw : label;
    }
    label += pad;
    int fx = left + label, fr = left + col - 2 * pad, cy = 0, fw = fr - fx;     /* fr: room for the bar */
    sx_scroll_area(W.sc, left, top, col, end - ch - pad - top);
    sx_scroll_place(W.sc, W.l_look, left, cy, label - pad, ch);
    sx_scroll_place(W.sc, W.look, fx, cy, fw, ch);
    cy += ch + pad;
    int th = sx_textbox_row_height(W.prompt) * 7 + pad;
    sx_scroll_place(W.sc, W.l_prompt, left, cy, label - pad, ch);
    sx_scroll_place(W.sc, W.prompt, fx, cy, fw, th);
    cy += th + pad;
    SxWidget *rows[][2] = { { W.l_model, W.model }, { W.l_shape, W.shape }, { W.l_seed, W.seed } };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        sx_scroll_place(W.sc, rows[i][0], left, cy, label - pad, ch);
        sx_scroll_place(W.sc, rows[i][1], fx, cy, fw, ch);
        cy += ch + pad;
    }
    sx_widget_size(W.l_cfg, &bw, &bh);
    int half = (fw - bw - 2 * pad) / 2;
    sx_scroll_place(W.sc, W.l_steps, left, cy, label - pad, ch);
    sx_scroll_place(W.sc, W.steps, fx, cy, half, ch);
    sx_scroll_place(W.sc, W.l_cfg, fx + half + pad, cy, bw, ch);
    sx_scroll_place(W.sc, W.cfg, fx + half + bw + 2 * pad, cy, fr - fx - half - bw - 2 * pad, ch);
    cy += ch + pad;
    sx_scroll_place(W.sc, W.l_style, left, cy, label - pad, ch);
    sx_scroll_place(W.sc, W.style, fx, cy, fw, ch);
    cy += ch + pad;
    int person = person_row();
    sx_widget_show(W.l_person, person);
    sx_widget_show(W.person, person);
    if (person) {
        sx_scroll_place(W.sc, W.l_person, left, cy, label - pad, ch);
        sx_scroll_place(W.sc, W.person, fx, cy, fw, ch);
        cy += ch + pad;
    }
    sx_scroll_place(W.sc, W.l_faces, left, cy, label - pad, ch);
    sx_scroll_place(W.sc, W.facefix, fx, cy, half, ch);
    sx_scroll_place(W.sc, W.meta, fx + half + pad, cy, fr - fx - half - pad, ch);
    if (W.faces_note->visible) {
        cy += ch + pad;
        sx_scroll_place(W.sc, W.faces_note, fx, cy, fw, ch);
    }
    cy += ch + 2 * pad;
    sx_widget_size(W.add, &bw, &bh);
    sx_scroll_place(W.sc, W.l_loras, left, cy, fr - bw - pad - left, ch);
    sx_scroll_place(W.sc, W.add, fr - bw, cy, bw, ch);
    cy += ch + pad;
    for (int i = 0; i < W.n_rows; i++) {
        Row *r = &W.row[i];
        int kw, sw, nw = 0;
        sx_widget_size(r->kind, &kw, &bh);
        sx_widget_size(r->strength, &sw, &bh);
        if (r->misfit)
            sx_widget_size(r->note, &nw, &bh);
        sx_scroll_place(W.sc, r->name, left, cy, fr - ch - pad - (nw ? nw + pad : 0) - left, ch);
        if (nw)
            sx_scroll_place(W.sc, r->note, fr - ch - pad - nw, cy, nw, ch);
        sx_scroll_place(W.sc, r->remove, fr - ch, cy, ch, ch);
        cy += ch + pad / 2;
        sx_scroll_place(W.sc, r->kind, left, cy, kw, ch);
        sx_scroll_place(W.sc, r->trigger, left + kw + pad, cy, fr - left - kw - sw - 2 * pad, ch);
        sx_scroll_place(W.sc, r->strength, fr - sw, cy, sw, ch);
        cy += ch + pad + pad / 2;
    }
    sx_scroll_content(W.sc, cy);
    /* right: the picture, the earlier ones */
    int rx = left + col + 2 * pad, sh = sx_pt(a, 66);
    sx_widget_place(W.view, rx, top, right - rx, end - sh - pad - top);
    sx_widget_place(W.strip, rx, end - sh, right - rx, sh);
}

static void gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    save_state();
    job_leave();
    paint_puts_gone();
    if (D.win)
        sx_window_close(D.win);
    W.win = NULL;
}

static SxWidget *label(const char *t)
{
    return sx_label_new(W.win, t, SX_LABEL_DIM);
}

static SxWidget *button(const char *t, SxCallback cb, void *d, int kind)
{
    SxWidget *b = sx_button_new(W.win, t, kind);
    sx_widget_on_change(b, cb, d);
    return b;
}

static void build(void)
{
    const char *none[] = { _("None") };
    W.sc = sx_scroll_new(W.win);
    W.l_look = label(_("Look"));
    W.look = sx_dropdown_new(W.win, none, 1, 0);
    sx_widget_on_change(W.look, on_look, NULL);
    W.l_prompt = label(_("Prompt"));
    W.prompt = sx_textbox_new(W.win, "", 7);
    sx_textbox_wrap(W.prompt, 1);
    W.l_model = label(_("Model"));
    W.model = sx_dropdown_new(W.win, none, 1, 0);
    sx_widget_on_change(W.model, on_model, NULL);
    const char *shapes[PAINT_SHAPES] = { _("Wide"), _("Square"), _("Portrait"), _("Landscape") };
    W.l_shape = label(_("Shape"));
    W.shape = sx_dropdown_new(W.win, shapes, PAINT_SHAPES, 0);
    W.l_seed = label(_("Seed"));
    W.seed = sx_entry_new(W.win, "", _("new each time"));
    sx_entry_digits(W.seed, 1);
    W.l_steps = label(_("Steps"));
    W.steps = sx_entry_new(W.win, "", "");
    sx_entry_digits(W.steps, 1);
    W.l_cfg = label(_("CFG"));
    W.cfg = sx_entry_new(W.win, "", "");
    sx_widget_tip(W.cfg, _("How strictly it follows the prompt"));
    W.l_style = label(_("Style"));
    W.style = sx_entry_new(W.win, "", _("oil painting, soft light"));
    sx_widget_tip(W.style, _("Added to every prompt"));
    W.l_person = label(_("Looks like"));
    W.person = sx_entry_new(W.win, "", "");
    sx_widget_tip(W.person, _("The persona's, for pictures it's in"));
    const char *faces[] = { _("Off"), _("Gentle"), _("Normal"), _("Strong") };     /* PAINT_FACES_* */
    W.l_faces = label(_("Faces"));
    W.facefix = sx_dropdown_new(W.win, faces, 4, PAINT_FACES_NORMAL);
    W.meta = sx_check_new(W.win, _("Metadata"), 0);
    sx_widget_tip(W.meta, _("Prompt, settings & time inside the picture file. Everyone who gets it can read them."));
    W.faces_note = sx_label_new(W.win, _("No faces: the face detector is missing"), SX_LABEL_SMALL);
    sx_label_color(W.faces_note, &W.win->app->theme.danger);
    sx_widget_show(W.faces_note, 0);
    W.l_loras = sx_label_new(W.win, _("LoRAs"), SX_LABEL_BOLD);
    W.add = button(_("Add LoRA…"), on_add, NULL, SX_BUTTON_NORMAL);
    const char *kinds[] = { _("Face"), _("Style") };
    for (int i = 0; i < PAINT_LORAS; i++) {
        Row *r = &W.row[i];
        r->name = label("");
        r->note = label(_("Doesn't fit this model"));
        sx_label_color(r->note, &W.app->theme.danger);
        r->remove = button("✕", on_remove, (void *) (intptr_t) i, SX_BUTTON_NORMAL);
        r->kind = sx_dropdown_new(W.win, kinds, 2, 0);
        sx_widget_tip(r->kind, _("Face: only when the persona is in the picture"));
        r->trigger = sx_entry_new(W.win, "", _("trigger word"));
        r->strength = sx_entry_new(W.win, "", "1.00");
        sx_entry_chars(r->strength, 5);
        sx_widget_tip(r->strength, _("Strength"));
    }
    const char *lname[] = { _("Look") };
    W.lmenu = sx_dropdown_new(W.win, lname, 1, 0);
    sx_dropdown_use_menu(W.lmenu, lmenu_make, NULL);
    W.save_as = button(_("Save as…"), on_save_as, NULL, SX_BUTTON_NORMAL);
    sx_widget_tip(W.save_as, _("New look"));
    W.keep = button(_("Save"), on_keep, NULL, SX_BUTTON_NORMAL);
    W.view = pic_view_new(W.win);
    sx_widget_on_change(W.view, on_view, NULL);
    W.strip = pic_strip_new(W.win);
    sx_widget_on_change(W.strip, on_strip, NULL);
    pic_strip_on_menu(W.strip, on_strip_menu, NULL);
    W.status = label("");
    W.save = button(_("Save picture…"), on_save, NULL, SX_BUTTON_NORMAL);
    W.keep_seed = button(_("Keep this seed"), on_keep_seed, NULL, SX_BUTTON_NORMAL);
    W.again = button(_("Again"), on_again, NULL, SX_BUTTON_NORMAL);
    sx_widget_tip(W.again, _("New seed"));
    W.stop = button(_("Stop"), on_stop, NULL, SX_BUTTON_NORMAL);
    W.paint = button(_("Paint"), on_paint, NULL, SX_BUTTON_ACCENT);
}

/* --for: the persona's LoRA and server, as it paints now */
static void start_for(const char *pdir)
{
    PaintAsk a;
    char v[300], line[320];
    snprintf(W.for_pdir, sizeof W.for_pdir, "%s", pdir);
    size_t l = strlen(W.for_pdir);
    while (l > 1 && W.for_pdir[l - 1] == '/')
        W.for_pdir[--l] = 0;
    paint_init(&a);
    persona_head(W.for_pdir, "pictures-server", a.model, sizeof a.model);
    persona_head(W.for_pdir, "lora", v, sizeof v);
    snprintf(line, sizeof line, "lora: %s", v);
    paint_read_line(&a, line);
    persona_looks_like(W.for_pdir, a.person, sizeof a.person);
    looks_fill("", "");
    ask_set(&a, W.for_pdir);
}

static void open_look(const char *path)     /* <home>/looks/<name>.txt */
{
    char p[PATH_MAX];
    if (!realpath(path, p))
        snprintf(p, sizeof p, "%s", path);
    char *name = strrchr(p, '/'), *dot = name ? strrchr(name, '.') : NULL, *dir = NULL;
    if (name) {
        *name++ = 0;
        dir = strrchr(p, '/');
    }
    if (!dir || strcmp(dir, "/looks") || !dot || strcmp(dot, ".txt")) {
        say(_("That look isn't there any more."));
        return;
    }
    *dir = *dot = 0;
    looks_fill(p, name);
    if (current())
        on_look(NULL, NULL);
    else
        say(_("That look isn't there any more."));
}

int main(int argc, char **argv)
{
    sx_language_init();
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: slynxart [look file | --for persona folder]\n"
               "       pictures with your own AI; a look file opens that look, --for: Save as… starts on\n"
               "       that persona\n");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--version")) {
        char v[600];
        sx_version_text(v, sizeof v);
        puts(v);
        return 0;
    }
    W.app = sx_open();
    if (!W.app)
        return 1;
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    char own[1024];
    if (c && *c == '/')
        snprintf(W.cache, sizeof W.cache, "%s/slynx/slynxart", c);
    else
        snprintf(W.cache, sizeof W.cache, "%s/.cache/slynx/slynxart", home ? home : "");
    sx_mkdirs(W.cache, 0700);
    looks_own_home(own, sizeof own);
    snprintf(W.dir, sizeof W.dir, "%s/slynxart", own);
    int mx, my, mw, mh;
    double ww = 1080, wh = 645;         /* 80 % of the monitor it opens on */
    sx_pointer_monitor(W.app, &mx, &my, &mw, &mh);
    if (mw > 0 && mh > 0) {
        ww = sx_to_pt(W.app, mw * 0.8), wh = sx_to_pt(W.app, mh * 0.8);
        ww = ww < 750 ? 750 : ww, wh = wh < 480 ? 480 : wh;
    }
    W.win = sx_window_new(W.app, "slynxart", ww, wh, 750, 450, background, NULL, NULL);
    if (!W.win)
        return 1;
    sx_window_main(W.win);
    W.win->on_destroy = gone;
    build();
    W.win->layout = layout;             /* now that everything is there */
    paint_puts_gone();                  /* left by one that was killed */
    load_state();
    if (argc > 2 && !strcmp(argv[1], "--for"))
        start_for(argv[2]);
    else if (argc > 1)
        open_look(argv[1]);             /* after last time's state: what was asked for wins */
    look_buttons();
    char dir[1200];
    pictures_dir(dir, sizeof dir);
    pic_strip_load(W.strip, dir, "");
    buttons();
    sx_window_relayout(W.win);
    sx_window_focus(W.win, W.prompt);
    sx_main(W.app);
    return 0;
}
