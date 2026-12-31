/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's own window, one per persona (several can be open, the chat stays), as big as slynxsys
 * and filling its width: two columns like slynxsys's pages, built with slynxsys's own form and dialog
 * (form.c, dialog.c are compiled in, as roothelper does with json.c). Left: name and picture, model,
 * settings; right: prompt and memory:
 *
 *   Name and picture    its name, its face (cut square, kept small as picture.png)
 *   Prompt              who it is: your words, only yours
 *   Modes               prompts of their own after it, one at a time, chosen in the chat: your words too
 *   Memory              About me, World, Style and rules: one memory per line (a story: each chat's)
 *   Machines            which machines it may reach: this one, and the Hosts in ~/.ssh/config
 *   Model               which of slynxsys's models it likes to run on
 *   Settings            for all models, or for one model only (models/<model>.txt): empty is the
 *                       model's own
 *
 * Nothing is written until Save; Revert reads it all back from the files. Closing with changes not
 * saved asks. Everything is in the persona's folder as plain text (persona.c), so a file changed by
 * hand shows here the next time the window opens. */
#define _GNU_SOURCE
#include "editor.h"
#include "persona.h"
#include "voice.h"
#include "voicewin.h"
#include "voices.h"
#include "files.h"
#include "history.h"
#include "machines.h"
#include "knowledge.h"
#include "persona-settings.h"
#include "../slynxsys/sys.h"
#include "../slynxsys/remote.h"
#include "../art/look.h"
#include <X11/keysym.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { F_NAME, F_PICTURES, F_VOICE, F_PROMPT, F_MODES, F_MEMORY, F_MACHINES, F_MODEL, F_RATINGS, F_SETTINGS, N_FOLD };
static const char *const FOLD_TITLES[N_FOLD] = {
    N_("Name and picture"), N_("Pictures"), N_("Voice"), N_("Prompt"), N_("Modes"), N_("Memory"), N_("Machines"), N_("Model"),
    N_("Ratings"), N_("Chat settings"),
};
#define MAX_MODELS 64
#define MAX_HOSTS 33                /* this machine and 32 from ~/.ssh/config */

typedef struct Editor Editor;
struct Editor {
    Editor *next;
    SysDialog *d;
    SysForm *f;
    SxWindow *win;
    char id[128];
    Persona p;                      /* as saved */
    void (*saved)(const char *old_id, const char *id);
    int loading;                    /* filling the widgets: their changes are not changes */
    int choosing;                   /* millerSX is open to choose a picture */
    SxWidget *name, *face, *pic_choose, *pic_drop, *pic_note, *prompt, *memory[N_MEMORY];
    SxWidget *looks_like;           /* what it looks like, in words: for its pictures only */
    SxWidget *look, *look_edit, *look_new;  /* how it paints (slynxart); chosen: LoRA and Pictures with are its */
    char looks[LOOKS_MAX + 1][LOOK_NAME];
    int n_looks;
    SxWidget *lora, *trigger;       /* its LoRA and trigger word (its face in pictures of it) */
    SxWidget *voice;                /* its voice (its voices folder) */
    SxWidget *vedit, *vnew;         /* Edit… (slynxvoice on it), + New ▾ (slynxvoice, From …) */
    int vchoosing;                  /* From …: millerSX is open for it */
    SxWidget *tags;                 /* Sound tags (S2 Pro only) */
    SxWidget *fold[N_FOLD];         /* the sections' headers: ▾ open, ▸ folded (section, folds_*) */
    int col_used[2];                /* a section in that column already: the next gets a line above */
    SxWidget *lora_add, *lora_remove;   /* Remove: the LoRA picked, into the trash (asks first) */
    int lora_armed, lora_timer;
    SxWidget *files;                /* this machine's files: none, read, write */
    SxWidget *news;                 /* it may read slynxnews */
    SxWidget *mail;                 /* slynxmail's mails: none, the newest 100, 200 */
    char voices[66][96];
    int n_voices;
    char lora_files[66][200];
    int n_loras;
    SxWidget *srv[2];               /* its image server and voice server ("as in Defaults" first) */
    char srv_val[2][40][160], srv_name[2][40][200];
    int n_srv[2];
    /* its modes: what's typed is kept per mode until Save */
    struct {
        char name[MODE_NAME], was[MODE_NAME];   /* was: its file's name, "" a new one */
        char *text;
    } modes[MODES_MAX];
    int n_modes, mode_at;           /* the one shown, -1 none */
    SxWidget *mode_drop, *mode_new, *mode_del, *mode_name, *mode_text;
    /* models: slynxsys's, a tick each */
    int n_models;
    char mids[MAX_MODELS][64], mnames[MAX_MODELS][128];
    SxWidget *mcheck[MAX_MODELS];
    /* machines: "here" and ~/.ssh/config's Hosts, a tick each */
    int n_hosts;
    char hosts[MAX_HOSTS][64];
    SxWidget *hcheck[MAX_HOSTS];
    SxWidget *key_make, *key_copy, *key_note;   /* AIcoveSX's own key for the other machines */
    SxWidget *mcommands;            /* Look only, or commands after your yes too */
    /* settings: for all models (0) or one (1 + its index); what's typed is kept per choice */
    SxWidget *scope, *knob[32];
    int shown;
    PersonaSettings sets[MAX_MODELS + 1];
    SxWidget *revert, *save;
    char pic_from[1100];            /* a picture chosen, saved with Save */
    int pic_drop_now;               /* ✕ clicked: the face goes with Save */
};

static Editor *EDITORS;
static void voice_edit_state(Editor *e);     /* Edit…: only with a voice picked */
static void modes_read(Editor *e);
static void modes_state(Editor *e);
static int modes_fit(Editor *e);
static int modes_save(Editor *e);
static void (*MODE_CB)(const char *id, const char *from, const char *to);

/* form.c frees a page's theme bindings (slynxsys's bind.c) with the form; AIcoveSX binds nothing to
 * the theme, so there's nothing to free */
void form_theme_free(SysForm *f)
{
    (void) f;
}

static Editor *find(const char *id)
{
    for (Editor *e = EDITORS; e; e = e->next)
        if (!strcmp(e->id, id))
            return e;
    return NULL;
}

int editor_is_open(const char *id)
{
    return find(id) != NULL;
}

/* ---- the face: a small square picture, or the name's first letter ---- */
typedef struct {
    SxWidget base;
    SxImage *im;
    char letter[8], *path;
    unsigned long long tint;        /* the theme's colours it was made in */
} Face;

static void face_load(SxApp *a, Face *f)
{
    int w, h;
    uint32_t *px = f->path && *f->path ? sx_pic_pixels(f->path, sx_pt(a, 72), &w, &h) : NULL;
    if (f->im)
        sx_image_free(f->im);
    if (px)
        sx_pic_stencil(a, px, w, h);
    f->im = px ? sx_image_new(a, px, w, h) : NULL;
    f->tint = sx_theme_tint(a);
    free(px);
}

static void face_paint(SxWidget *w, SxCanvas *c)
{
    Face *f = (Face *) w;
    SxTheme *t = &w->win->app->theme;
    int r = sx_pt(w->win->app, 4.5);
    if (f->im && f->tint != sx_theme_tint(w->win->app))
        face_load(w->win->app, f);
    if (f->im) {
        sx_image_draw(c, f->im, w->x, w->y, w->w, w->h);
        return;
    }
    sx_rrect(c, &t->sidebar, w->x, w->y, w->w, w->h, r);
    int tw = sx_text_width(w->win->app, w->win->app->font_bold, f->letter);
    sx_text(c, w->win->app->font_bold, &t->dim, w->x + (w->w - tw) / 2,
            w->y + (w->h - sx_font_height(w->win->app->font_bold)) / 2, f->letter);
}

static void face_size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_pt(w->win->app, 72);
}

static void face_destroy(SxWidget *w)
{
    Face *f = (Face *) w;
    free(f->path);
    if (f->im)
        sx_image_free(f->im);
}

static const SxClass FACE = { .name = "face", .paint = face_paint, .size = face_size, .destroy = face_destroy };

static SxWidget *face_new(SxWindow *win)
{
    Face *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    f->base.cls = &FACE;
    f->base.visible = 1;
    sx_window_add(win, &f->base);
    return &f->base;
}

/* path NULL or "": the letter of name */
static void face_set(SxWidget *w, const char *path, const char *name)
{
    Face *f = (Face *) w;
    char *was = f->path;
    f->path = strdup(path ? path : "");
    free(was);
    face_load(w->win->app, f);
    *f->letter = 0;
    if (name && *name) {            /* the whole first character (UTF-8) */
        int n = 1;
        while (name[n] && ((unsigned char) name[n] & 0xc0) == 0x80 && n < 4)
            n++;
        snprintf(f->letter, sizeof f->letter, "%.*s", n, name);
    }
    sx_widget_redraw(w);
}

/* ---- changes ---- */
static void update_buttons(Editor *e)
{
    int dirty = form_dirty(e->f);
    sx_widget_disable(e->save, !dirty);
    sx_widget_disable(e->revert, !dirty);
}

static void touched(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    if (e->loading)
        return;
    form_changed(e->f);
    sys_dialog_status(e->d, "");
    update_buttons(e);
}

enum { SRV_PICTURES, SRV_VOICE };

/* ---- its looks: <persona>/looks, made in slynxart ---- */
static const char *look_picked(const Editor *e)     /* "" none */
{
    int k = sx_dropdown_get(e->look);
    return k > 0 && k <= e->n_looks ? e->looks[k - 1] : "";
}

static void looks_like_get(const Editor *e, char *out, size_t n)      /* one line, as persona.txt has it */
{
    snprintf(out, n, "%s", sx_textbox_get(e->looks_like));
    for (char *c = out; *c; c++)
        if (*c == '\n' || *c == '\t')
            *c = ' ';
    sx_trim(out);
}

/* with a look its LoRAs and server are the look's */
static void look_state(Editor *e)
{
    int on = *look_picked(e) != 0;
    sx_widget_disable(e->look_edit, !on);
    sx_widget_disable(e->lora, on);
    sx_widget_disable(e->trigger, on);
    if (e->lora_add) {
        sx_widget_disable(e->lora_add, on);
        sx_widget_disable(e->lora_remove, on || sx_dropdown_get(e->lora) == 0);
    }
    if (e->srv[SRV_PICTURES])
        sx_widget_disable(e->srv[SRV_PICTURES], on);
    sx_window_relayout(e->win);     /* the rows' names go grey with them */
}

static void looks_fill(Editor *e, const char *pick)
{
    const char *items[LOOKS_MAX + 2] = { _("None") };
    e->n_looks = looks_names(e->p.dir, e->looks, LOOKS_MAX);
    int sel = 0;
    for (int i = 0; i < e->n_looks; i++) {
        items[i + 1] = e->looks[i];
        if (!strcmp(pick, e->looks[i]))
            sel = i + 1;
    }
    sx_dropdown_set_items(e->look, items, e->n_looks + 1, sel);
    look_state(e);
}

static void look_chose(SxWidget *w, void *data)
{
    touched(w, data);
    look_state(data);
}

static void slynxart_run(const Editor *e, char *const argv[])
{
    if (!sx_in_path("slynxart"))
        sys_dialog_status(e->d, _("slynxart isn't installed."));
    else
        sx_spawn(argv, NULL);
}

static void look_edit(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    char path[1400];
    char *argv[] = { "slynxart", path, NULL };
    if (*look_picked(e) && sx_fits(path, "%s/looks/%s.txt", e->p.dir, look_picked(e)))
        slynxart_run(e, argv);
}

static void look_new(SxWidget *w, void *data)       /* Save as… there is for this persona */
{
    (void) w;
    Editor *e = data;
    char *argv[] = { "slynxart", "--for", e->p.dir, NULL };
    slynxart_run(e, argv);
}

void editor_looks_changed(const char *pdir, const char *was, const char *now)
{
    for (Editor *e = EDITORS; e; e = e->next) {
        if (strcmp(e->p.dir, pdir))
            continue;
        char keep[LOOK_NAME];
        snprintf(keep, sizeof keep, "%s", look_picked(e));
        if (*was && !strcmp(keep, was))
            snprintf(keep, sizeof keep, "%s", now);
        if (*was && !strcmp(e->p.look, was))        /* persona.txt followed by itself */
            snprintf(e->p.look, sizeof e->p.look, "%s", now);
        char mine[600], now_like[600];
        looks_like_get(e, mine, sizeof mine);
        persona_looks_like(pdir, now_like, sizeof now_like);
        int was_loading = e->loading;
        e->loading = 1;
        if (!strcmp(mine, e->p.looks_like) && strcmp(mine, now_like))   /* slynxart saved another; yours unsaved stays */
            sx_textbox_set(e->looks_like, now_like);
        snprintf(e->p.looks_like, sizeof e->p.looks_like, "%s", now_like);
        looks_fill(e, keep);
        e->loading = was_loading;
        sx_window_relayout(form_window(e->f));
    }
}

static void server_show(Editor *e, int which, const char *cur)
{
    int pick = 0;
    for (int i = 0; i < e->n_srv[which]; i++)
        if (*cur && !strcmp(e->srv_val[which][i], cur))
            pick = i + 1;
    sx_dropdown_set(e->srv[which], pick);
}

static void server_get(const Editor *e, int which, char *out, size_t n)
{
    int k = sx_dropdown_get(e->srv[which]);
    snprintf(out, n, "%s", k > 0 && k <= e->n_srv[which] ? e->srv_val[which][k - 1] : "");
}

/* Sound tags only mean something to a model that takes them (S2 Pro):
 * the row is there only then */
enum { G_TAGS = 1 };
static void tags_state(Editor *e)
{
    if (!e->tags || !e->srv[SRV_VOICE] || !e->f)
        return;
    char want[160];
    server_get(e, SRV_VOICE, want, sizeof want);
    form_show_group(e->f, G_TAGS, voice_tags_for(e->p.dir, want) &&
                                  (!e->fold[F_VOICE] || sx_check_get(e->fold[F_VOICE])));   /* Voice folded: gone too */
    sx_window_relayout(form_window(e->f));
}

static void voice_from_changed(SxWidget *w, void *data)
{
    touched(w, data);
    tags_state(data);
}


/* ---- the settings shown: what's typed goes into its set first ---- */
static void store_shown(Editor *e)
{
    PersonaSettings *s = &e->sets[e->shown];
    for (int k = 0; k < N_PERSONA_KNOBS; k++) {
        const char *v;
        char buf[64];
        if (PERSONA_KNOBS[k].kind == 2) {
            int c = sx_dropdown_get(e->knob[k]);
            v = c == 1 ? "on" : c == 2 ? "off" : "";
        } else {
            snprintf(buf, sizeof buf, "%s", sx_entry_get(e->knob[k]));
            sx_trim(buf);
            v = buf;
        }
        settings_put(s, PERSONA_KNOBS[k].key, v);
    }
}

static void fill_shown(Editor *e)
{
    int was = e->loading;
    e->loading = 1;
    const PersonaSettings *s = &e->sets[e->shown];
    for (int k = 0; k < N_PERSONA_KNOBS; k++) {
        const char *v = settings_get(s, PERSONA_KNOBS[k].key);
        if (PERSONA_KNOBS[k].kind == 2)
            sx_dropdown_set(e->knob[k], v && !strcasecmp(v, "on") ? 1 : v && !strcasecmp(v, "off") ? 2 : 0);
        else if (PERSONA_KNOBS[k].step > 0)     /* a slider and its box */
            form_knob_set(e->knob[k], v ? v : "");
        else
            sx_entry_set(e->knob[k], v ? v : "");
    }
    e->loading = was;
}

static void scope_changed(SxWidget *w, void *data)
{
    Editor *e = data;
    store_shown(e);
    e->shown = sx_dropdown_get(w);
    fill_shown(e);
    sx_window_relayout(e->win);
}

/* ---- reading it all from the files into the widgets ---- */
static int model_listed(const char *models, const char *id)
{
    char list[512];
    snprintf(list, sizeof list, "%s", models);
    for (char *save = NULL, *one = strtok_r(list, ",", &save); one; one = strtok_r(NULL, ",", &save))
        if (!strcasecmp(sx_trim(one), id))
            return 1;
    return 0;
}

/* "a, b": the ids whose tick is on, then the ones in had that have no tick here (kept as written) */
static void ticked_list(char *out, size_t n, char (*ids)[64], SxWidget **checks, int count, const char *had)
{
    char list[512];
    *out = 0;
    for (int i = 0; i < count; i++)
        if (sx_check_get(checks[i])) {
            size_t l = strlen(out);
            snprintf(out + l, n - l, "%s%s", l ? ", " : "", ids[i]);
        }
    snprintf(list, sizeof list, "%s", had);
    for (char *save = NULL, *one = strtok_r(list, ",", &save); one; one = strtok_r(NULL, ",", &save)) {
        sx_trim(one);
        int known = 0;
        for (int i = 0; i < count && !known; i++)
            known = !strcasecmp(one, ids[i]);
        if (*one && !known) {
            size_t l = strlen(out);
            snprintf(out + l, n - l, "%s%s", l ? ", " : "", one);
        }
    }
}

static void fill(Editor *e)
{
    e->loading = 1;
    Persona *p = &e->p;
    sx_entry_set(e->name, p->name);
    face_set(e->face, p->picture, p->name);
    *e->pic_from = 0;
    e->pic_drop_now = 0;
    sx_widget_disable(e->pic_drop, !*p->picture);
    sx_textbox_set(e->prompt, p->prompt);
    modes_read(e);
    {                               /* its LoRA: from the list, its trigger word beside it */
        char file[300] = "", trig[200] = "";
        sscanf(p->lora, "%299s %199s", file, trig);
        int pick = 0;
        for (int i = 0; i < e->n_loras; i++)
            if (*file && !strcmp(e->lora_files[i], file))
                pick = i + 1;
        sx_dropdown_set(e->lora, pick);
        sx_widget_disable(e->lora_remove, pick == 0);
        sx_entry_set(e->trigger, trig);
        server_show(e, SRV_PICTURES, p->pictures_server);
        looks_fill(e, p->look);
        sx_textbox_set(e->looks_like, p->looks_like);
    }
    {
        int pick = 0;
        for (int i = 0; i < e->n_voices; i++)
            if (*p->voice && !strcmp(e->voices[i], p->voice))
                pick = i + 1;
        sx_dropdown_set(e->voice, pick);
        voice_edit_state(e);            /* Edit…: only with a voice picked */
        server_show(e, SRV_VOICE, p->voice_server);
        tags_state(e);
        sx_check_set(e->tags, p->sound_tags);
    }
    sx_check_set(e->news, p->news);
    sx_dropdown_set(e->mail, p->mail <= 0 ? 0 : p->mail <= 100 ? 1 : 2);
    sx_dropdown_set(e->files, !strcmp(p->files, "own") ? 1 : !strcmp(p->files, "read") ? 2 : !strcmp(p->files, "write") ? 3 : 0);
    sx_dropdown_set(e->mcommands, p->machine_commands ? 1 : 0);
    for (int m = 0; m < N_MEMORY; m++) {
        char *t = persona_memory_read(p, m);
        sx_textbox_set(e->memory[m], t ? t : "");
        free(t);
    }
    for (int i = 0; i < e->n_models; i++)
        sx_check_set(e->mcheck[i], model_listed(p->models, e->mids[i]));
    for (int i = 0; i < e->n_hosts; i++)
        sx_check_set(e->hcheck[i], model_listed(p->machines, e->hosts[i]));
    e->sets[0] = p->set;
    for (int i = 0; i < e->n_models; i++)
        persona_model_settings_read(p, e->mids[i], &e->sets[i + 1]);
    fill_shown(e);
    char title[300];
    snprintf(title, sizeof title, _("Persona: %s"), p->name);
    sx_set_title(e->win->app, e->win->win, title);
    e->loading = 0;
    form_clean(e->f);
    update_buttons(e);
}

/* read anew from its folder; 0: it's gone */
static int reload(Editor *e)
{
    Persona fresh;
    if (!persona_load(e->id, &fresh))
        return 0;
    persona_free(&e->p);
    e->p = fresh;
    fill(e);
    return 1;
}

/* ---- the picture ---- */
static void picture_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a;
    const char *id = data;
    Editor *e = find(id);
    free(data);
    if (!e)
        return;
    e->choosing = 0;
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*path)
        return;
    if (!sx_pic_is_picture(path)) {
        sys_dialog_status(e->d, _("Not a picture (PNG, JPEG, WebP, SVG)."));
        return;
    }
    snprintf(e->pic_from, sizeof e->pic_from, "%s", path);
    e->pic_drop_now = 0;
    face_set(e->face, path, e->p.name);
    sx_widget_disable(e->pic_drop, 0);
    touched(NULL, e);
}

static void choose_picture(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    if (e->choosing)
        return;
    const char *home = getenv("HOME");
    char start[1024];
    struct stat st;
    snprintf(start, sizeof start, "%s/Pictures", home ? home : "");
    if (stat(start, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    char *id = strdup(e->id);
    if (id && sx_run_async(e->win->app, argv, NULL, NULL, SX_RUN_QUIET, picture_chosen, id) >= 0)
        e->choosing = 1;
    else
        free(id);
}

static void drop_picture(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    *e->pic_from = 0;
    e->pic_drop_now = 1;
    face_set(e->face, NULL, e->p.name);
    sx_widget_disable(e->pic_drop, 1);
    touched(NULL, e);
}

/* ---- saving ---- */
/* a number that fits its kind, or empty: 1 */
static int value_ok(int kind, const char *v)
{
    if (!v || !*v || kind == 2)
        return 1;
    SxJson *num = sx_json_parse(v, (size_t) -1, NULL);
    int ok = sx_json_is(num, SX_JSON_NUMBER) && (kind == 1 || !strpbrk(v, ".eE"));
    sx_json_free(num);
    return ok;
}

static int save(Editor *e)
{
    store_shown(e);
    char name[128];
    snprintf(name, sizeof name, "%s", sx_entry_get(e->name));
    sx_trim(name);
    if (!*name) {
        sys_dialog_status(e->d, _("It needs a name."));
        return 0;
    }
    for (int s = 0; s <= e->n_models; s++)
        for (int k = 0; k < N_PERSONA_KNOBS; k++) {
            const char *v = settings_get(&e->sets[s], PERSONA_KNOBS[k].key);
            if (value_ok(PERSONA_KNOBS[k].kind, v))
                continue;
            char msg[400];
            /* TRANSLATORS: a setting's name, what was typed, all models or a model's name */
            snprintf(msg, sizeof msg, _("%s: \"%s\" isn't a %s (%s)."), _(PERSONA_KNOBS[k].label), v,
                     PERSONA_KNOBS[k].kind == 0 ? _("whole number") : _("number"),
                     s == 0 ? _("all models") : e->mnames[s - 1]);
            sys_dialog_status(e->d, msg);
            return 0;
        }
    if (!modes_fit(e))
        return 0;
    Persona p = e->p;               /* the same id, folder, picture, other lines */
    snprintf(p.name, sizeof p.name, "%s", name);
    /* models and machines: the ticked ones, and any written there that aren't shown (kept) */
    ticked_list(p.models, sizeof p.models, e->mids, e->mcheck, e->n_models, e->p.models);
    ticked_list(p.machines, sizeof p.machines, e->hosts, e->hcheck, e->n_hosts, e->p.machines);
    p.machine_commands = sx_dropdown_get(e->mcommands) == 1;
    int lk = sx_dropdown_get(e->lora);
    if (lk > 0 && lk <= e->n_loras) {
        char trig[200];
        snprintf(trig, sizeof trig, "%s", sx_entry_get(e->trigger));
        sx_trim(trig);
        snprintf(p.lora, sizeof p.lora, "%.180s%s%.100s", e->lora_files[lk - 1], *trig ? " " : "", trig);
    } else {
        *p.lora = 0;
    }
    snprintf(p.look, sizeof p.look, "%s", look_picked(e));
    looks_like_get(e, p.looks_like, sizeof p.looks_like);
    int vk = sx_dropdown_get(e->voice);
    snprintf(p.voice, sizeof p.voice, "%s", vk > 0 && vk <= e->n_voices ? e->voices[vk - 1] : "");
    p.sound_tags = sx_check_get(e->tags);
    server_get(e, SRV_PICTURES, p.pictures_server, sizeof p.pictures_server);
    server_get(e, SRV_VOICE, p.voice_server, sizeof p.voice_server);
    int mk = sx_dropdown_get(e->mail);      /* a number of your own in persona.txt stays while its line does */
    if (mk != (p.mail <= 0 ? 0 : p.mail <= 100 ? 1 : 2))
        p.mail = mk == 1 ? 100 : mk == 2 ? 200 : 0;
    p.news = sx_check_get(e->news);
    int fk = sx_dropdown_get(e->files);
    snprintf(p.files, sizeof p.files, "%s", fk == 1 ? "own" : fk == 2 ? "read" : fk == 3 ? "write" : "");
    char *prompt = strdup(sx_textbox_get(e->prompt));
    p.prompt = prompt ? prompt : (char *) "";
    sx_trim(p.prompt);
    p.set = e->sets[0];
    int err = persona_save(&p);
    free(prompt);
    if (!err)
        err = modes_save(e);
    for (int m = 0; m < N_MEMORY && !err; m++) {
        char *t = strdup(sx_textbox_get(e->memory[m]));
        err = persona_memory_write(&p, m, t ? t : "");
        free(t);
    }
    for (int i = 0; i < e->n_models && !err; i++)
        err = persona_model_settings_write(&p, e->mids[i], &e->sets[i + 1]);
    if (!err && *e->pic_from)
        err = persona_set_picture(&e->p, e->pic_from);
    else if (!err && e->pic_drop_now)
        err = persona_drop_picture(&e->p);
    /* a new name: the folder follows it (everything in it goes along) */
    char old_id[128];
    snprintf(old_id, sizeof old_id, "%s", e->id);
    if (!err && strcmp(e->p.name, name)) {
        snprintf(e->p.name, sizeof e->p.name, "%s", name);
        err = persona_rename_folder(&e->p);
        if (!err)
            snprintf(e->id, sizeof e->id, "%s", e->p.id);
    }
    if (err) {
        char msg[400];
        snprintf(msg, sizeof msg, _("Couldn't save: %s"), strerror(err));
        sys_dialog_status(e->d, msg);
        return 0;
    }
    reload(e);
    sys_dialog_status(e->d, _("Saved."));
    if (e->saved)
        e->saved(old_id, e->id);
    return 1;
}

static void save_clicked(SxWidget *w, void *data)
{
    (void) w;
    save(sys_dialog_data(data));
}

static void revert_clicked(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = sys_dialog_data(data);
    if (reload(e))
        sys_dialog_status(e->d, _("Reverted."));
    else
        sys_dialog_status(e->d, _("Its folder is gone."));
}

/* ---- closing: changes not saved ask first ---- */
static void close_answer(int button, void *data)
{
    const char *id = data;
    Editor *e = find(id);
    free(data);
    if (!e)
        return;
    if (button == 1 || (button == 2 && save(e)))
        sys_dialog_close(e->d);
}

static void ask_close(Editor *e)
{
    if (!form_dirty(e->f)) {
        sys_dialog_close(e->d);
        return;
    }
    static const char *const B[] = { N_("Keep editing"), N_("Don't save"), N_("Save") };
    const char *b[3] = { _(B[0]), _(B[1]), _(B[2]) };
    char text[400];
    snprintf(text, sizeof text, _("%s isn't saved."), e->p.name);
    char *id = strdup(e->id);
    if (id)
        sx_ask(e->win->app, e->win, _("Not saved"), text, b, 3, close_answer, id);
}

static void on_close(SxWindow *w, void *data)
{
    (void) w;
    ask_close(sys_dialog_data(data));
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w;
    Editor *e = sys_dialog_data(data);
    if (ks == XK_Escape) {
        ask_close(e);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_s || ks == XK_S)) {
        if (form_dirty(e->f))
            save(e);
        return 1;
    }
    return 0;
}

static void gone(SysDialog *d, void *data)
{
    (void) d;
    Editor *e = data;
    for (Editor **at = &EDITORS; *at; at = &(*at)->next)
        if (*at == e) {
            *at = e->next;
            break;
        }
    persona_free(&e->p);
    for (int i = 0; i < e->n_modes; i++)
        free(e->modes[i].text);
    free(e);
}

void editor_on_mode(void (*cb)(const char *id, const char *from, const char *to))
{
    MODE_CB = cb;
}

void editor_close(const char *id)
{
    Editor *e = find(id);
    if (e)
        sys_dialog_close(e->d);
}

/* ---- the key for other machines (machines.c): made here, its line copied for authorized_keys ---- */
static void key_show(Editor *e)
{
    char line[2100];
    int have = machines_key_line(line, sizeof line);
    sx_widget_show(e->key_make, !have);
    sx_widget_show(e->key_copy, have);
    sx_label_set(e->key_note, have ? "~/.ssh/aicovesx_ed25519" : _("None yet: it reaches this machine only"));
    sx_window_relayout(e->win);
}

static void key_make_clicked(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    char why[400];
    if (machines_key_make(why, sizeof why))
        sys_dialog_status(e->d, why);
    key_show(e);
}

static void key_copy_clicked(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    char line[2100];
    if (machines_key_line(line, sizeof line)) {
        sx_clip_set(e->win->app, line, 0);
        sys_dialog_status(e->d, _("Copied: its line for ~/.ssh/authorized_keys"));
    }
}

/* ---- the sections: two columns like slynxsys's pages; a line between two, each one folds ----
 * ▾ Pictures: open, a click folds it to ▸ Pictures (its rows gone, the column closes up). What's
 * folded is the same for every persona: ~/.local/state/aicovesx/folded, a section's key a line
 * (none: everything open). */
static const char *const FOLD_KEYS[N_FOLD] = {
    "name", "pictures", "voice", "prompt", "modes", "memory", "machines", "model", "ratings", "settings",
};
#define G_SECTION 10                /* the form's group of section i: G_SECTION + i (G_TAGS is 1) */

static void folds_path(char *out, size_t n)
{
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/.local/state/aicovesx/folded", home ? home : "");
}

static int folded_saved(int i)
{
    char p[1100], line[64];
    folds_path(p, sizeof p);
    FILE *f = fopen(p, "re");
    int yes = 0;
    while (f && !yes && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        yes = !strcmp(line, FOLD_KEYS[i]);
    }
    if (f)
        fclose(f);
    return yes;
}

static void folds_save(const Editor *e)
{
    char p[1100], tmp[1200];
    folds_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    if (sx_mkdirs_for(p, 0755) != 0)
        return;
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    for (int i = 0; i < N_FOLD; i++)
        if (e->fold[i] && !sx_check_get(e->fold[i]))
            fprintf(f, "%s\n", FOLD_KEYS[i]);
    if (fclose(f) != 0 || rename(tmp, p) != 0)
        unlink(tmp);
}

static void fold_show(Editor *e, int i)
{
    form_show_group(e->f, G_SECTION + i, sx_check_get(e->fold[i]));
    if (i == F_VOICE)
        tags_state(e);                  /* the Sound tags row: with its section */
    if (i == F_MODES)
        modes_state(e);                 /* Name and the text: only with a mode */
}

static void fold_clicked(SxWidget *w, void *data)
{
    Editor *e = data;
    for (int i = 0; i < N_FOLD; i++)
        if (e->fold[i] == w)
            fold_show(e, i);
    folds_save(e);
    sx_window_relayout(form_window(e->f));
}

static void section(Editor *e, int i, int col)
{
    SxWindow *win = form_window(e->f);
    form_column(e->f, col);
    form_group(e->f, 0);
    if (e->col_used[col])               /* room between two sections */
        form_gap(e->f);
    e->col_used[col] = 1;
    e->fold[i] = sx_fold_heading_new(win, _(FOLD_TITLES[i]), !folded_saved(i));   /* its line under it */
    sx_widget_on_change(e->fold[i], fold_clicked, e);
    form_wide(e->f, e->fold[i]);
    form_group(e->f, G_SECTION + i);    /* its rows fold with it */
}

/* the boxes' heights as you dragged them, the same for every persona:
 * ~/.local/state/aicovesx/heights, "prompt 420" a line (none: growing with the window) */
static void heights_path(char *out, size_t n)
{
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/.local/state/aicovesx/heights", home ? home : "");
}

static int height_of(const char *key)
{
    char path[1100], line[200], k[100];
    int h = 0, v;
    heights_path(path, sizeof path);
    FILE *f = fopen(path, "re");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%99s %d", k, &v) == 2 && !strcmp(k, key))
            h = v;
    if (f)
        fclose(f);
    return h;
}

static void resized(SxWidget *control, int height, void *data)
{
    Editor *e = data;
    const char *key = control == e->prompt ? "prompt" : control == e->mode_text ? "mode" : NULL;
    for (int m = 0; !key && m < N_MEMORY; m++)
        if (control == e->memory[m])
            key = MEMORY_FILES[m];
    if (!key)
        return;
    const char *keys[2 + N_MEMORY] = { "prompt", "mode" };
    int hs[2 + N_MEMORY];
    for (int m = 0; m < N_MEMORY; m++)
        keys[2 + m] = MEMORY_FILES[m];
    for (int i = 0; i < 2 + N_MEMORY; i++)
        hs[i] = !strcmp(keys[i], key) ? height : height_of(keys[i]);
    char path[1100], tmp[1200];
    heights_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (sx_mkdirs_for(path, 0755))
        return;
    FILE *f = fopen(tmp, "we");
    if (!f)
        return;
    for (int i = 0; i < 2 + N_MEMORY; i++)
        if (hs[i] > 0)
            fprintf(f, "%s %d\n", keys[i], hs[i]);
    if (fclose(f) || rename(tmp, path))
        unlink(tmp);
}

static SxWidget *text_field(Editor *e)
{
    SxWidget *c = sx_textbox_new(e->win, "", 6);
    sx_textbox_wrap(c, 1);
    sx_widget_on_change(c, touched, e);
    return c;
}

/* ---- its modes: a prompt each, after the main one; the dropdown says which is shown ---- */
#define G_MODE 2                    /* the form's group of Name and the text */

static void mode_store(Editor *e)   /* what's typed, into the one shown */
{
    int k = e->mode_at;
    if (k < 0 || k >= e->n_modes)
        return;
    snprintf(e->modes[k].name, MODE_NAME, "%s", sx_entry_get(e->mode_name));
    sx_trim(e->modes[k].name);
    char *t = strdup(sx_textbox_get(e->mode_text));
    if (t) {
        free(e->modes[k].text);
        e->modes[k].text = t;
    }
}

static void modes_state(Editor *e)
{
    form_show_group(e->f, G_MODE, e->n_modes > 0 && sx_check_get(e->fold[F_MODES]));
}

static void modes_items(Editor *e)
{
    const char *items[MODES_MAX];
    for (int i = 0; i < e->n_modes; i++)
        items[i] = e->modes[i].name;
    if (!e->n_modes)
        items[0] = _("None");
    sx_dropdown_set_items(e->mode_drop, items, e->n_modes ? e->n_modes : 1, e->n_modes ? e->mode_at : 0);
}

static void mode_show(Editor *e, int at)
{
    int was = e->loading;
    e->loading = 1;
    e->mode_at = at < e->n_modes ? at : e->n_modes - 1;
    modes_items(e);
    sx_entry_set(e->mode_name, e->mode_at >= 0 ? e->modes[e->mode_at].name : "");
    sx_textbox_set(e->mode_text, e->mode_at >= 0 && e->modes[e->mode_at].text ? e->modes[e->mode_at].text : "");
    sx_widget_disable(e->mode_del, e->mode_at < 0);
    sx_widget_disable(e->mode_new, e->n_modes >= MODES_MAX);
    modes_state(e);
    e->loading = was;
}

static void modes_read(Editor *e)
{
    char shown[MODE_NAME] = "", names[MODES_MAX][MODE_NAME];
    if (e->mode_at >= 0 && e->mode_at < e->n_modes)
        snprintf(shown, sizeof shown, "%s", e->modes[e->mode_at].name);
    for (int i = 0; i < e->n_modes; i++)
        free(e->modes[i].text);
    int at = 0;
    e->n_modes = persona_modes(e->p.dir, names, MODES_MAX);
    for (int i = 0; i < e->n_modes; i++) {
        snprintf(e->modes[i].name, MODE_NAME, "%.95s", names[i]);
        snprintf(e->modes[i].was, MODE_NAME, "%.95s", names[i]);
        e->modes[i].text = persona_mode_read(e->p.dir, names[i]);
        if (!strcmp(names[i], shown))
            at = i;
    }
    mode_show(e, at);
}

static void mode_chosen(SxWidget *w, void *data)
{
    Editor *e = data;
    if (e->loading || !e->n_modes)
        return;
    int at = sx_dropdown_get(w);
    mode_store(e);
    mode_show(e, at);
    sx_window_relayout(e->win);
}

static void mode_typed(SxWidget *w, void *data)     /* its name: in the dropdown as you type */
{
    Editor *e = data;
    if (e->loading || e->mode_at < 0)
        return;
    snprintf(e->modes[e->mode_at].name, MODE_NAME, "%s", sx_entry_get(e->mode_name));
    modes_items(e);
    sx_window_relayout(e->win);         /* the dropdown as wide as it needs */
    touched(w, data);
}

static void mode_add(SxWidget *w, void *data)
{
    Editor *e = data;
    if (e->n_modes >= MODES_MAX)
        return;
    mode_store(e);
    int k = e->n_modes++;
    memset(&e->modes[k], 0, sizeof e->modes[k]);
    mode_show(e, k);
    sx_window_relayout(e->win);
    sx_window_focus(e->win, e->mode_name);
    touched(w, data);
}

static void mode_deleted(int button, const char *text, int ticked, void *data)
{
    (void) text;
    (void) ticked;
    Editor *e = find(data);
    free(data);
    if (button != 1 || !e || e->mode_at < 0)
        return;
    int k = e->mode_at;
    if (*e->modes[k].was && persona_mode_trash(e->p.dir, e->modes[k].was) != 0) {
        sys_dialog_status(e->d, _("Couldn't put it into the trash."));
        return;
    }
    int saved_one = *e->modes[k].was != 0;
    free(e->modes[k].text);
    memmove(&e->modes[k], &e->modes[k + 1], sizeof e->modes[0] * (size_t) (e->n_modes - k - 1));
    e->n_modes--;
    mode_show(e, k);
    sx_window_relayout(e->win);
    if (saved_one && e->saved)          /* gone from the chat's dropdown too */
        e->saved(e->id, e->id);
}

static void mode_delete(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    if (e->mode_at < 0)
        return;
    mode_store(e);
    const char *name = *e->modes[e->mode_at].name ? e->modes[e->mode_at].name : e->modes[e->mode_at].was;
    char text[300];
    char *id = strdup(e->id);
    if (!*name && id) {                 /* nothing in it yet */
        mode_deleted(1, NULL, 0, id);
        return;
    }
    snprintf(text, sizeof text, _("Delete %s? It goes into the trash."), name);
    const char *b[2] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .danger = 1 };
    if (id)
        sx_ask_full(e->win->app, e->win, _("Delete"), text, b, 2, &o, mode_deleted, id);
}

/* before anything is written: every mode has a name of its own; 0 and why, with that one shown */
static int modes_fit(Editor *e)
{
    mode_store(e);
    for (int i = 0; i < e->n_modes; i++) {
        char msg[300] = "";
        if (!mode_name_ok(e->modes[i].name))
            snprintf(msg, sizeof msg, "%s", _("Give it a name (no / in it)."));
        for (int k = 0; k < i && !*msg; k++)
            if (!strcasecmp(e->modes[i].name, e->modes[k].name))
                snprintf(msg, sizeof msg, _("There's a mode called %s already."), e->modes[i].name);
        if (*msg) {
            mode_show(e, i);
            sx_window_relayout(e->win);
            sx_window_focus(e->win, e->mode_name);
            sys_dialog_status(e->d, msg);
            return 0;
        }
    }
    return 1;
}

static int modes_save(Editor *e)
{
    int err = 0;
    for (int i = 0; i < e->n_modes && !err; i++) {
        char *name = e->modes[i].name, *was = e->modes[i].was;
        if (*was && strcmp(was, name)) {    /* a new name: its file, and the chats that have it */
            err = persona_mode_rename(e->p.dir, was, name);
            if (err)
                break;
            history_mode_renamed(&e->p, was, name);
            if (MODE_CB)
                MODE_CB(e->id, was, name);
        }
        err = persona_mode_write(e->p.dir, name, e->modes[i].text ? e->modes[i].text : "");
        if (!err)
            memcpy(was, name, MODE_NAME);
    }
    return err;
}

/* 👍 and 👎 under its answers (ratings.txt: "date model up|down" a line), counted per model,
 * the most liked first; a model by the name slynxsys gives it */
typedef struct {
    char model[300];
    int up, down;
} Rated;

static int by_liked(const void *a, const void *b)
{
    const Rated *x = a, *y = b;
    int dx = x->up - x->down, dy = y->up - y->down;
    if (dx != dy)
        return dy - dx;
    return (y->up + y->down) - (x->up + x->down);
}

static void ratings(Editor *e)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/ratings.txt", e->p.dir);
    FILE *fp = fopen(path, "re");
    Rated r[MAX_MODELS];
    int n = 0;
    char line[600];
    while (fp && fgets(line, sizeof line, fp)) {
        line[strcspn(line, "\n")] = 0;
        char *sp = strchr(line, ' '), *last = strrchr(line, ' ');
        if (!sp || last == sp)
            continue;
        int up = !strcmp(last + 1, "up");
        if (!up && strcmp(last + 1, "down"))
            continue;
        *last = 0;
        const char *model = sp + 1;
        int k = 0;
        while (k < n && strcmp(r[k].model, model))
            k++;
        if (k == n) {
            if (n == MAX_MODELS)
                continue;
            snprintf(r[n].model, sizeof r[n].model, "%s", model);
            r[n].up = r[n].down = 0;
            n++;
        }
        if (up)
            r[k].up++;
        else
            r[k].down++;
    }
    if (fp)
        fclose(fp);
    if (!n) {
        form_text(e->f, N_("None yet: 👍 and 👎 under its answers count here, for the model that wrote them."));
        return;
    }
    qsort(r, (size_t) n, sizeof *r, by_liked);
    for (int k = 0; k < n; k++) {
        const char *name = NULL;
        for (int i = 0; i < e->n_models && !name; i++)
            if (slynx_model_is(e->mids[i], r[k].model))
                name = e->mnames[i];
        char shown[300], text[400];
        if (!name) {                /* not one of slynxsys's: its file's name without .gguf */
            const char *b = strrchr(r[k].model, '/') ? strrchr(r[k].model, '/') + 1 : r[k].model;
            snprintf(shown, sizeof shown, "%.*s", (int) sizeof shown - 1, b);
            size_t l = strlen(shown);
            if (l > 5 && !strcasecmp(shown + l - 5, ".gguf"))
                shown[l - 5] = 0;
            name = shown;
        }
        snprintf(text, sizeof text, "👍 %d  ·  👎 %d", r[k].up, r[k].down);
        form_row(e->f, name, sx_label_new(e->win, text, SX_LABEL_NORMAL));
    }
}

/* ---- File access (for all personas): ~/AIcoveSX/access.txt ---- */
typedef struct {
    SysDialog *d;
    SxWidget *read, *write, *never, *system;
} Access;
static Access *ACCESS;

static void access_gone(SysDialog *d, void *data)
{
    (void) d;
    free(data);
    ACCESS = NULL;
}

static void access_save(SxWidget *w, void *data)
{
    (void) w;
    Access *a = sys_dialog_data(data);
    FilesAccess fa = { 0 };
    snprintf(fa.read, sizeof fa.read, "%s", sx_textbox_get(a->read));
    snprintf(fa.write, sizeof fa.write, "%s", sx_textbox_get(a->write));
    snprintf(fa.never, sizeof fa.never, "%s", sx_textbox_get(a->never));
    fa.system = sx_check_get(a->system);
    if (files_access_save(&fa) == 0)
        sys_dialog_close(a->d);
    else
        sys_dialog_status(a->d, _("Couldn't save it."));
}

/* a server dropdown: "as in Defaults", this machine's helpers of the kind, the machines that have one,
 * and its own (cur) when it isn't among them now */
static SxWidget *server_drop(Editor *e, SxWindow *win, int which, int kind, const char *cur)
{
    char (*name)[200] = e->srv_name[which];
    int n = ai_server_list(kind, cur, e->srv_val[which], name, 40);
    e->n_srv[which] = n;
    const char *items[41];
    items[0] = _("as in Defaults");
    for (int i = 0; i < n; i++)
        items[i + 1] = name[i];
    SxWidget *d = sx_dropdown_new(win, items, n + 1, 0);
    sx_widget_on_change(d, touched, e);
    return d;
}

/* ---- its voices: made and tuned in slynxvoice; Edit… opens the one picked there ---- */
static const char *voice_picked(const Editor *e);

static int editor_alive(const Editor *e)   /* still open (a chooser's answer can come after it closed) */
{
    for (Editor *x = EDITORS; x; x = x->next)
        if (x == e)
            return 1;
    return 0;
}

static void slynxvoice_run(const Editor *e, char *const argv[])
{
    if (!sx_in_path("slynxvoice")) {
        sys_dialog_status(e->d, _("slynxvoice isn't installed."));
        return;
    }
    sx_spawn(argv, NULL);
}

static void voice_edit(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    const char *name = voice_picked(e);
    char vdir[1300];
    if (!*name || !sx_fits(vdir, "%s/voices/%s", e->p.dir, name))
        return;
    char *argv[] = { "slynxvoice", vdir, NULL };
    slynxvoice_run(e, argv);
}

static void voice_edit_state(Editor *e)
{
    if (e->vedit)
        sx_widget_disable(e->vedit, !*voice_picked(e));
}

static void voice_chose(SxWidget *w, void *data)    /* the dropdown: touched, and Edit… follows */
{
    touched(w, data);
    voice_edit_state(data);
}

static void voice_select(Editor *e, const char *name);

/* From …: a voice's folder, copied in as <persona>_<n> with its whole voice.txt (voices.c) */
static void from_chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Editor *e = data;
    if (!editor_alive(e))
        return;
    e->vchoosing = 0;
    if (code != 0 || !out || !*out)
        return;
    char path[4096], name[96], msg[600];
    snprintf(path, sizeof path, "%s", out);
    path[strcspn(path, "\r\n")] = 0;
    size_t l = strlen(path);
    while (l > 1 && path[l - 1] == '/')
        path[--l] = 0;
    if (!voice_copy_in(e->p.dir, e->p.name, path, name, sizeof name, msg, sizeof msg)) {
        sys_dialog_status(e->d, msg);
        return;
    }
    voices_tell(e->p.dir, "", name);    /* the list, this window */
    voice_select(e, name);
    snprintf(msg, sizeof msg, _("Copied in as %s."), name);
    sys_dialog_status(e->d, msg);
}

static void from_folder(Editor *e, const char *start)
{
    if (e->vchoosing)
        return;
    char *argv[] = { "millersx", "--choose", "folder", (char *) start, NULL };   /* a voice: its folder */
    if (sx_run_async(e->win->app, argv, NULL, NULL, SX_RUN_QUIET, from_chosen, e) > 0)
        e->vchoosing = 1;
    else
        sys_dialog_status(e->d, _("The file chooser didn't start."));
}

static void new_pick(SxMenu *m, int item, void *data)
{
    (void) m;
    Editor *e = data;
    char dir[1200];
    if (item == 0) {                    /* a new one in slynxvoice: Save as… for this persona */
        char *argv[] = { "slynxvoice", "--for", e->p.dir, NULL };
        slynxvoice_run(e, argv);
    } else if (item == 1) {
        char home[1024];
        voices_own_home(home, sizeof home);
        voices_dir(home, dir, sizeof dir);
        if (access(dir, F_OK) != 0) {
            sys_dialog_status(e->d, _("slynxvoice has no voices yet."));
            return;
        }
        from_folder(e, dir);
    } else {
        personas_dir(dir, sizeof dir);
        from_folder(e, dir);
    }
}

static SxMenu *new_menu(SxWidget *w, void *data)
{
    (void) w;
    SxMenu *m = sx_menu_new(((Editor *) data)->win->app);
    sx_menu_add(m, _("In slynxvoice…"), new_pick, data);
    sx_menu_add(m, _("From slynxvoice…"), new_pick, data);
    sx_menu_add(m, _("From another persona…"), new_pick, data);
    return m;
}

/* persona-settings.txt in the text editor */
static void settings_open(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char path[1100];
    persona_settings_ensure();
    persona_settings_path(path, sizeof path);
    char *argv[] = { "xdg-open", path, NULL };
    sx_spawn(argv, NULL);
}

static void cues_open(SxWidget *w, void *data)
{
    (void) data;
    voice_cues_window(w->win->app);
}

/* ---- its LoRAs and voices: the dropdowns, from its folder (and the one it names, when it isn't there) ---- */
static void loras_fill(Editor *e, const char *pick)
{
    char files[64][200];
    int n = persona_loras(e->p.dir, files, 64);
    e->n_loras = 0;
    for (int i = 0; i < n; i++)
        e->n_loras += sx_fitsn(e->lora_files[e->n_loras], 200, "%s", files[i]);   /* a cut name: left out */
    char file[300] = "";
    sscanf(e->p.lora, "%299s", file);
    int have = !*file;
    for (int i = 0; i < e->n_loras && !have; i++)
        have = !strcmp(e->lora_files[i], file);
    if (!have && e->n_loras < 66)
        snprintf(e->lora_files[e->n_loras++], 200, "%.199s", file);
    const char *items[67];
    items[0] = _("None");
    int sel = 0;
    for (int i = 0; i < e->n_loras; i++) {
        items[i + 1] = e->lora_files[i];
        if (pick && !strcmp(pick, e->lora_files[i]))
            sel = i + 1;
    }
    sx_dropdown_set_items(e->lora, items, e->n_loras + 1, sel);
    if (e->lora_remove)
        sx_widget_disable(e->lora_remove, sel == 0);
}

static void voices_fill(Editor *e, const char *pick)
{
    e->n_voices = voice_profiles(e->p.dir, e->voices, 64);
    int have = !*e->p.voice;
    for (int i = 0; i < e->n_voices && !have; i++)
        have = !strcmp(e->voices[i], e->p.voice);
    if (!have && e->n_voices < 66)
        snprintf(e->voices[e->n_voices++], 96, "%s", e->p.voice);
    const char *items[67];
    items[0] = _("None");
    int sel = 0;
    for (int i = 0; i < e->n_voices; i++) {
        items[i + 1] = e->voices[i];
        if (pick && !strcmp(pick, e->voices[i]))
            sel = i + 1;
    }
    sx_dropdown_set_items(e->voice, items, e->n_voices + 1, sel);
    voice_edit_state(e);
}

/* the picked one (dropdown i, 0 none) by name, "" none */
static const char *voice_picked(const Editor *e)
{
    int k = sx_dropdown_get(e->voice);
    return k > 0 && k <= e->n_voices ? e->voices[k - 1] : "";
}

/* one of its voices picked in the dropdown (a copy just made: it speaks with that one after Apply) */
static void voice_select(Editor *e, const char *name)
{
    for (int i = 0; i < e->n_voices; i++)
        if (!strcmp(e->voices[i], name)) {
            sx_dropdown_set(e->voice, i + 1);
            touched(e->voice, e);
        }
    voice_edit_state(e);
}

/* a voice of a persona added, renamed or gone (slynxvoice, From …): its window's dropdown follows */
static void voices_changed(const char *pdir, const char *was, const char *now)
{
    for (Editor *e = EDITORS; e; e = e->next) {
        if (strcmp(e->p.dir, pdir))
            continue;
        char keep[96];
        snprintf(keep, sizeof keep, "%s", voice_picked(e));
        if (*was && !strcmp(keep, was))
            snprintf(keep, sizeof keep, "%s", now);     /* renamed (or gone: none) */
        if (*was && !strcmp(e->p.voice, was))           /* persona.txt followed by itself */
            snprintf(e->p.voice, sizeof e->p.voice, "%s", now);
        if (!*keep && !*e->p.voice && *now && !*was)
            snprintf(keep, sizeof keep, "%s", now);     /* its first voice: picked */
        int was_loading = e->loading;
        e->loading = 1;
        voices_fill(e, keep);
        e->loading = was_loading;
        sx_window_relayout(form_window(e->f));  /* its width: the longest name now */
    }
}

/* Add LoRA…: a .safetensors copied into its folder (big: in the background), then picked */
typedef struct {
    char id[128], name[200], to[1300];
} LoraAdd;

static void lora_copied(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) out;
    LoraAdd *x = data;
    Editor *e = find(x->id);
    if (e) {
        e->choosing = 0;
        if (code == 0) {
            loras_fill(e, x->name);
            touched(NULL, e);
            sys_dialog_status(e->d, _("The LoRA is in its folder now."));
        } else {
            unlink(x->to);
            sys_dialog_status(e->d, _("Couldn't copy the LoRA."));
        }
    }
    free(x);
}

static void lora_chosen(SxApp *a, int code, const char *out, void *data)
{
    char *id = data;
    Editor *e = find(id);
    LoraAdd *x = calloc(1, sizeof *x);
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    size_t l = strlen(path);
    const char *base = strrchr(path, '/');
    if (!e || !x || !*path || !base) {
        if (e)
            e->choosing = 0;
        free(x);
        free(id);
        return;
    }
    base++;
    if (l < 13 || strcasecmp(path + l - 12, ".safetensors") || strlen(base) >= sizeof x->name) {
        e->choosing = 0;
        sys_dialog_status(e->d, _("A LoRA is a .safetensors file."));
        free(x);
        free(id);
        return;
    }
    char dir[1100];
    persona_loras_dir(e->p.dir, dir, sizeof dir);
    snprintf(x->id, sizeof x->id, "%s", id);
    snprintf(x->name, sizeof x->name, "%s", base);
    snprintf(x->to, sizeof x->to, "%s/%s", dir, base);
    free(id);
    if (access(x->to, F_OK) == 0) {    /* there already: only picked */
        e->choosing = 0;
        loras_fill(e, x->name);
        touched(NULL, e);
        free(x);
        return;
    }
    sx_mkdirs(dir, 0755);
    char *argv[] = { "cp", "--", path, x->to, NULL };
    if (sx_run_async(a, argv, NULL, NULL, SX_RUN_QUIET, lora_copied, x) < 0) {
        e->choosing = 0;
        free(x);
        return;
    }
    sys_dialog_status(e->d, _("Copying the LoRA into its folder …"));
}

static void lora_add(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    if (e->choosing)
        return;
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (home ? home : "/"), NULL };
    char *id = strdup(e->id);
    if (id && sx_run_async(e->win->app, argv, NULL, NULL, SX_RUN_QUIET, lora_chosen, id) >= 0)
        e->choosing = 1;
    else
        free(id);
}

static void lora_disarm(SxApp *a, void *data)
{
    (void) a;
    Editor *e = find(data);
    free(data);
    if (!e)
        return;
    e->lora_timer = e->lora_armed = 0;
    sx_button_set_text(e->lora_remove, _("Remove"));
}

/* Remove: the LoRA picked, out of its folder into the trash (a second click within 4 s) */
static void lora_remove(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    int k = sx_dropdown_get(e->lora);
    if (k <= 0 || k > e->n_loras)
        return;
    for (int i = 0; i < e->n_looks; i++) {
        PaintAsk a;
        look_read(e->p.dir, e->looks[i], &a);
        for (int l = 0; l < a.n_loras; l++)
            if (!strcmp(a.lora[l].file, e->lora_files[k - 1])) {
                char t[200];
                snprintf(t, sizeof t, _("The look %s uses it."), e->looks[i]);
                sys_dialog_status(e->d, t);
                return;
            }
    }
    if (!e->lora_armed) {
        e->lora_armed = 1;
        sx_button_set_text(e->lora_remove, _("Into the trash?"));
        e->lora_timer = sx_after(e->win->app, 4000, lora_disarm, strdup(e->id));
        return;
    }
    if (e->lora_timer)
        sx_after_cancel(e->win->app, e->lora_timer);
    e->lora_timer = e->lora_armed = 0;
    sx_button_set_text(e->lora_remove, _("Remove"));
    char dir[1100], p[1400];
    persona_loras_dir(e->p.dir, dir, sizeof dir);
    snprintf(p, sizeof p, "%s/%s", dir, e->lora_files[k - 1]);
    if (sx_trash(p) != 0) {
        sys_dialog_status(e->d, _("Couldn't put it into the trash."));
        return;
    }
    loras_fill(e, NULL);
    touched(NULL, e);
}

static void lora_picked(SxWidget *w, void *data)
{
    Editor *e = data;
    sx_widget_disable(e->lora_remove, sx_dropdown_get(w) == 0);
    touched(w, data);
}

static void access_open(SxWidget *w, void *data)
{
    (void) w;
    (void) data;
    if (ACCESS) {
        sys_dialog_raise(ACCESS->d);
        return;
    }
    Access *a = calloc(1, sizeof *a);
    if (!a)
        return;
    a->d = sys_dialog_new(N_("File access for the AIs"), NULL, 465, 450, access_gone, a);
    if (!a->d) {
        free(a);
        return;
    }
    ACCESS = a;
    FilesAccess fa;
    files_access_load(&fa);
    SysForm *f = sys_dialog_form(a->d);
    form_full_width(f);
    SxWindow *win = form_window(f);
    form_text(f, N_("For the personas that have file access (persona window, Files). One folder a line."));
    form_heading(f, N_("May read"));
    a->read = sx_textbox_new(win, fa.read, 3);
    form_tall(f, a->read, 52.5);
    form_heading(f, N_("May also write in"));
    form_text(f, N_("Every change needs your OK, old version kept"));
    a->write = sx_textbox_new(win, fa.write, 3);
    form_tall(f, a->write, 52.5);
    form_heading(f, N_("System files"));
    a->system = sx_check_new(win, _("May read system files"), fa.system);
    form_wide(f, a->system);
    form_text(f, N_("Read only, no commands"));
    form_heading(f, N_("Never read"));
    form_text(f, N_("Folders or filename patterns (one per line, e.g. ~/.ssh, *.key) never read or written"));
    a->never = sx_textbox_new(win, fa.never, 3);
    form_tall(f, a->never, 52.5);
    sys_dialog_button(a->d, N_("Save"), SX_BUTTON_ACCENT, access_save);
    sys_dialog_ready(a->d);
    sys_dialog_asks(a->d, NULL);
}

void editor_access_open(void)
{
    access_open(NULL, NULL);
}

/* its own folder: knowledge and notes made, then opened */
static void own_open(SxWidget *w, void *data)
{
    (void) w;
    Editor *e = data;
    if (!*e->p.dir)
        return;
    char sub[1200];
    snprintf(sub, sizeof sub, "%s/knowledge", e->p.dir);
    sx_mkdirs(sub, 0755);
    snprintf(sub, sizeof sub, "%s/notes", e->p.dir);
    sx_mkdirs(sub, 0755);
    char *argv[] = { "millersx", e->p.dir, NULL };
    sx_spawn(argv, NULL);
}

static void build(Editor *e)
{
    SysForm *f = e->f;
    SxWindow *win = e->win;

    section(e, F_NAME, 0);
    e->name = sx_entry_new(win, "", _("its name"));
    sx_entry_live(e->name, 1);
    sx_entry_chars(e->name, 30);
    sx_widget_on_change(e->name, touched, e);
    form_row(f, _("Name"), e->name);
    e->face = face_new(win);
    e->pic_choose = sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(e->pic_choose, choose_picture, e);
    e->pic_drop = sx_button_new(win, _("No picture"), SX_BUTTON_NORMAL);
    sx_widget_on_change(e->pic_drop, drop_picture, e);
    SxWidget *pic_line[] = { e->face, e->pic_choose, e->pic_drop };
    form_line(f, _("Picture"), pic_line, 3);
    {                               /* this machine's files (as AIcove's persona page) */
        const char *items[] = { _("No access to the files of this machine"),
                                _("Own folder only (read own folder & chats, write knowledge & notes after asking)"),
                                _("May read files (what File access allows)"),
                                _("May read files, and write after asking you each time") };
        e->files = sx_dropdown_new(win, items, 4, 0);
        sx_widget_on_change(e->files, touched, e);
        form_row(f, _("Files"), e->files);
        SxWidget *access = sx_button_new(win, _("File access…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(access, access_open, NULL);
        SxWidget *own = sx_button_new(win, _("Its own folder…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(own, own_open, e);
        SxWidget *line[] = { access, own };
        form_line(f, NULL, line, 2);
        form_text(f, N_("Reading and writing happen through the chat's file tools. It can never run commands. "
                        "Its own folder: put files for it into \"knowledge\"; it keeps what it should remember "
                        "in \"notes\"."));
        const char *mails[] = { _("No access"), _("Newest 100"), _("Newest 200") };
        e->mail = sx_dropdown_new(win, mails, 3, 0);
        sx_widget_on_change(e->mail, touched, e);
        /* TRANSLATORS: a persona may read the user's mails (slynxmail): No access, Newest 100, Newest 200 */
        form_row(f, _("Mail"), e->mail);
        form_text(f, N_("From slynxmail, only to read. Web is off for it then."));
        e->news = sx_check_new(win, _("Read slynxnews"), 0);
        sx_widget_on_change(e->news, touched, e);
        form_row(f, _("News"), e->news);
    }

    section(e, F_PICTURES, 0);
    {
        e->looks_like = sx_textbox_new(win, "", 3);
        sx_textbox_wrap(e->looks_like, 1);
        sx_widget_on_change(e->looks_like, touched, e);
        sx_widget_tip(e->looks_like, _("For pictures it's in"));
        form_row(f, _("Looks like"), e->looks_like);
        const char *none[] = { _("None") };
        e->look = sx_dropdown_new(win, none, 1, 0);
        sx_widget_on_change(e->look, look_chose, e);
        e->look_edit = sx_button_new(win, _("Edit…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->look_edit, look_edit, e);
        e->look_new = sx_button_new(win, _("+ New"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->look_new, look_new, e);
        sx_widget_tip(e->look_new, "slynxart");
        SxWidget *line[] = { e->look, e->look_edit, e->look_new };
        form_line(f, _("slynxart settings"), line, 3);
    }
    {                               /* its LoRAs: <persona>/loras; Add LoRA… copies one in */
        const char *none[] = { _("None") };
        e->lora = sx_dropdown_new(win, none, 1, 0);
        sx_widget_on_change(e->lora, lora_picked, e);
        e->trigger = sx_entry_new(win, "", _("trigger word"));
        sx_entry_live(e->trigger, 1);
        sx_entry_chars(e->trigger, 16);
        sx_widget_on_change(e->trigger, touched, e);
        SxWidget *lline[] = { e->lora, e->trigger };
        form_line(f, _("LoRA"), lline, 2);
        e->lora_add = sx_button_new(win, _("Add LoRA…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->lora_add, lora_add, e);
        e->lora_remove = sx_button_new(win, _("Remove"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->lora_remove, lora_remove, e);
        SxWidget *bline[] = { e->lora_add, e->lora_remove };
        form_line(f, NULL, bline, 2);
        loras_fill(e, NULL);
        e->srv[SRV_PICTURES] = server_drop(e, win, SRV_PICTURES, TOOL_KIND_PICTURES, e->p.pictures_server);
        form_row(f, _("Pictures with"), e->srv[SRV_PICTURES]);
    }
    section(e, F_VOICE, 0);
    {                               /* its voices: <persona>/voices, made and tuned in slynxvoice */
        const char *none[] = { _("None") };
        e->voice = sx_dropdown_new(win, none, 1, 0);
        sx_widget_on_change(e->voice, voice_chose, e);
        e->vedit = sx_button_new(win, _("Edit…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->vedit, voice_edit, e);
        sx_widget_tip(e->vedit, _("In slynxvoice: its clip, words and settings, rename, delete"));
        const char *plus[] = { _("+ New") };
        e->vnew = sx_dropdown_new(win, plus, 1, 0);
        sx_dropdown_use_menu(e->vnew, new_menu, e);
        SxWidget *vline[] = { e->voice, e->vedit, e->vnew };
        form_line(f, _("Voice"), vline, 3);
        voices_fill(e, NULL);
        static int listening;
        if (!listening++)
            voices_on_change(voices_changed);
        e->srv[SRV_VOICE] = server_drop(e, win, SRV_VOICE, TOOL_KIND_VOICE, e->p.voice_server);
        sx_widget_on_change(e->srv[SRV_VOICE], voice_from_changed, e);
        form_row(f, _("Voice from"), e->srv[SRV_VOICE]);
        form_group(f, G_TAGS);
        e->tags = sx_toggle_new(win, "", 0);
        sx_widget_on_change(e->tags, touched, e);
        SxWidget *cues = sx_button_new(win, _("Voice cues…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(cues, cues_open, e);
        SxWidget *tline[] = { e->tags, cues };
        form_line(f, _("Sound tags"), tline, 2);
        form_group(f, G_SECTION + F_VOICE);
    }

    section(e, F_PROMPT, 1);
    form_text(f, N_("Who it is and how it talks."));
    {                               /* what they all read besides it: nothing hidden */
        SxWidget *all = sx_button_new(win, "persona-settings.txt", SX_BUTTON_NORMAL);
        sx_widget_on_change(all, settings_open, NULL);
        sx_widget_tip(all, _("What every persona reads besides its prompt"));
        form_row(f, _("For all personas"), all);
    }
    e->prompt = text_field(e);
    form_grow(f, e->prompt, 255);
    form_grow_size(f, e->prompt, height_of("prompt"));

    section(e, F_MODES, 1);
    {
        const char *none[] = { _("None") };
        e->mode_drop = sx_dropdown_new(win, none, 1, 0);
        sx_widget_on_change(e->mode_drop, mode_chosen, e);
        e->mode_new = sx_button_new(win, _("New mode…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->mode_new, mode_add, e);
        e->mode_del = sx_button_new(win, _("Delete…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(e->mode_del, mode_delete, e);
        SxWidget *mline[] = { e->mode_drop, e->mode_new, e->mode_del };
        form_line(f, _("Mode"), mline, 3);
        form_group(f, G_MODE);
        e->mode_name = sx_entry_new(win, "", "");
        sx_entry_live(e->mode_name, 1);
        sx_widget_on_change(e->mode_name, mode_typed, e);
        form_row(f, _("Name"), e->mode_name);
        e->mode_text = text_field(e);
        form_grow(f, e->mode_text, 120);
        form_grow_size(f, e->mode_text, height_of("mode"));
        form_group(f, G_SECTION + F_MODES);
    }

    section(e, F_MEMORY, 1);
    form_text(f, N_("One memory per line."));
    for (int m = 0; m < N_MEMORY; m++) {
        form_wide(f, sx_label_new(win, _(MEMORY_NAMES[m]), SX_LABEL_BOLD));
        e->memory[m] = text_field(e);
        form_grow(f, e->memory[m], 90);
        form_grow_size(f, e->memory[m], height_of(MEMORY_FILES[m]));
    }
    form_on_resize(f, resized, e);

    section(e, F_MACHINES, 0);
    form_text(f, N_("Looks by itself, commands ask first. Never root"));
    {                               /* this one, then ~/.ssh/config's Hosts (as slynxsys → Machines lists them) */
        static SshHost h[MAX_HOSTS - 1];
        int n = remote_ssh_hosts(h, MAX_HOSTS - 1);
        snprintf(e->hosts[e->n_hosts++], 64, "here");
        for (int i = 0; i < n; i++)
            if (strcmp(h[i].name, "here") && !strchr(h[i].name, ','))
                snprintf(e->hosts[e->n_hosts++], 64, "%.63s", h[i].name);
        for (int i = 0; i < e->n_hosts; i++) {
            e->hcheck[i] = sx_check_new(win, i ? e->hosts[i] : _("This machine"), 0);
            sx_widget_on_change(e->hcheck[i], touched, e);
            form_wide(f, e->hcheck[i]);
        }
    }
    {
        const char *items[] = { _("Look only"), _("Look, and commands after your yes") };
        e->mcommands = sx_dropdown_new(win, items, 2, 0);
        sx_widget_on_change(e->mcommands, touched, e);
        form_row(f, _("May"), e->mcommands);
    }
    e->key_make = sx_button_new(win, _("Make its key"), SX_BUTTON_NORMAL);
    sx_widget_on_change(e->key_make, key_make_clicked, e);
    e->key_copy = sx_button_new(win, _("Copy its line"), SX_BUTTON_NORMAL);
    sx_widget_on_change(e->key_copy, key_copy_clicked, e);
    e->key_note = sx_label_new(win, "", SX_LABEL_DIM);
    SxWidget *kline[] = { e->key_make, e->key_copy, e->key_note };
    form_line(f, _("Key"), kline, 3);
    form_text(f, N_("One key for all, goes into ~/.ssh/authorized_keys there"));

    section(e, F_MODEL, 0);
    e->n_models = slynx_models(e->mids, e->mnames, MAX_MODELS);
    if (!e->n_models) {
        form_text(f, N_("No models (slynxsys → AI → Chat)"));
    } else {
        form_text(f, N_("The models it prefers."));
        for (int i = 0; i < e->n_models; i++) {
            e->mcheck[i] = sx_check_new(win, e->mnames[i], 0);
            sx_widget_on_change(e->mcheck[i], touched, e);
            form_wide(f, e->mcheck[i]);
        }
    }

    section(e, F_RATINGS, 0);
    ratings(e);

    section(e, F_SETTINGS, 0);
    form_text(f, N_("Not set: the model decides. One model's settings win over all models'."));
    const char *scopes[MAX_MODELS + 1];
    scopes[0] = _("All models");
    for (int i = 0; i < e->n_models; i++)
        scopes[i + 1] = e->mnames[i];
    e->scope = sx_dropdown_new(win, scopes, e->n_models + 1, 0);
    sx_widget_on_change(e->scope, scope_changed, e);
    form_row(f, _("For"), e->scope);
    for (int k = 0; k < N_PERSONA_KNOBS; k++) {
        const PersonaKnob *kn = &PERSONA_KNOBS[k];
        if (kn->kind == 2) {
            const char *items[] = { _("Not set"), _("On"), _("Off") };
            e->knob[k] = sx_dropdown_new(win, items, 3, 0);
        } else if (kn->step > 0) {      /* a slider and the exact number */
            SxWidget *slider;
            e->knob[k] = form_knob(f, kn->min, kn->max, kn->step, kn->rest, touched, e, &slider);
            SxWidget *line[] = { slider, e->knob[k], sx_label_new(win, _(kn->hint), SX_LABEL_DIM) };
            form_line(f, _(kn->label), line, 3);
            form_tip(f, kn->tip);
            continue;
        } else {
            e->knob[k] = sx_entry_new(win, "", _("not set"));
            sx_entry_live(e->knob[k], 1);
            sx_entry_chars(e->knob[k], 10);
        }
        sx_widget_on_change(e->knob[k], touched, e);
        SxWidget *line[] = { e->knob[k], sx_label_new(win, _(kn->hint), SX_LABEL_DIM) };
        form_line(f, _(kn->label), line, 2);
        form_tip(f, kn->tip);
    }
    form_group(f, 0);
    form_column(f, 0);
    for (int i = 0; i < N_FOLD; i++)    /* what was folded last time */
        if (e->fold[i] && !sx_check_get(e->fold[i]))
            form_show_group(f, G_SECTION + i, 0);
}

void editor_open(const char *id, void (*saved)(const char *old_id, const char *id))
{
    Editor *e = find(id);
    if (e) {
        sys_dialog_raise(e->d);
        return;
    }
    e = calloc(1, sizeof *e);
    if (!e)
        return;
    snprintf(e->id, sizeof e->id, "%s", id);
    if (!persona_load(id, &e->p)) {
        free(e);
        return;
    }
    e->saved = saved;
    double ww, wh;                             /* as big as slynxsys opens */
    sx_big_window(sys_app(), &ww, &wh);
    e->d = sys_dialog_new(N_("Persona"), NULL, ww, wh, gone, e);
    if (!e->d) {
        persona_free(&e->p);
        free(e);
        return;
    }
    e->next = EDITORS;
    EDITORS = e;
    e->f = sys_dialog_form(e->d);
    e->win = form_window(e->f);
    e->win->on_close = on_close;
    e->win->on_key = on_key;
    build(e);
    e->revert = sys_dialog_button(e->d, N_("Revert"), SX_BUTTON_NORMAL, revert_clicked);
    e->save = sys_dialog_button(e->d, N_("Save"), SX_BUTTON_ACCENT, save_clicked);
    fill(e);
    key_show(e);
    sys_dialog_ready(e->d);
}
