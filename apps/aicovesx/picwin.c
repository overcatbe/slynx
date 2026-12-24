/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A picture's own window, from the icon at its corner in the chat: how it was made, from
 * pictures/<name>.txt beside it (the description the model wrote, the shape, the seed, the LoRA),
 * all of it to change; what else its look gave it (model, steps, style LoRAs …) stays. Again makes it
 * anew with what's in the window and closes it; the new picture comes into the chat under the old one
 * (both stay). An empty seed: a new one each time. */
#define _GNU_SOURCE
#include "picwin.h"
#include "aitools.h"
#include "persona.h"
#include "../slynxsys/aiservers.h"
#include "../slynxsys/remote.h"
#include "../slynxsys/sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_LORAS 64

typedef struct Win Win;
struct Win {
    Win *next;
    SysDialog *d;
    char dir[1024], where[1300], picture[200];     /* the persona's folder; the chat's (its pictures) */
    SxWidget *desc, *shape, *seed, *lora, *trigger, *again, *facefix;
    PaintAsk ask;                   /* how it was painted */
    char lora_files[MAX_LORAS + 2][200];
    int n_loras;
    int busy;
    void (*made)(const char *dir, const char *picture, const char *why, void *data);
    void (*busy_cb)(int on);
    void *data;
};

static Win *WINS;
/* the seed as you last typed it (Again), kept for the next window: "2" stays 2, empty stays empty
 * (a new one each time), until you change it */
static char LAST_SEED[32];
static int HAVE_LAST_SEED;


/* one picture on its way: what's needed when it's done (the window is closed by then) */
typedef struct {
    char dir[1024];
    void (*made)(const char *dir, const char *picture, const char *why, void *data);
    void (*busy)(int on);
    void *data;
} Job;

static void painted(char *result, const char *note, const char *picture, void *data)
{
    (void) note;
    Job *j = data;
    if (j->busy)
        j->busy(0);
    if (j->made)                    /* the picture, or (NULL) why there's none */
        j->made(j->dir, picture, picture ? NULL : result, j->data);
    free(result);
    free(j);
}

static void again_clicked(SxWidget *wd, void *data)
{
    (void) wd;
    Win *w = sys_dialog_data(data);
    if (w->busy)
        return;
    char desc[4000];
    snprintf(desc, sizeof desc, "%s", sx_textbox_get(w->desc));
    sx_trim(desc);
    if (!*desc) {
        sys_dialog_status(w->d, _("It needs a description."));
        return;
    }
    PaintAsk ask = w->ask;
    snprintf(ask.desc, sizeof ask.desc, "%s", desc);
    /* the row is the face: its LoRA changed or gone, the style ones stay */
    int k = sx_dropdown_get(w->lora), face = -1, n = 0;
    for (int i = 0; i < ask.n_loras; i++)
        if (!ask.lora[i].style && face < 0)
            face = i;
    if (k > 0 && k <= w->n_loras) {
        if (face < 0 && ask.n_loras < PAINT_LORAS) {
            face = ask.n_loras++;
            memset(&ask.lora[face], 0, sizeof ask.lora[face]);
            ask.lora[face].strength = 1;
        }
        if (face >= 0) {
            PaintLora *l = &ask.lora[face];
            snprintf(l->file, sizeof l->file, "%s", w->lora_files[k - 1]);
            snprintf(l->trigger, sizeof l->trigger, "%s", sx_entry_get(w->trigger));
            sx_trim(l->trigger);
        }
    } else {
        for (int i = 0; i < ask.n_loras; i++)
            if (i != face)
                ask.lora[n++] = ask.lora[i];
        ask.n_loras = n;
    }
    snprintf(ask.shape, sizeof ask.shape, "%s", PAINT_SHAPE[sx_dropdown_get(w->shape) & 3].name);
    ask.facefix = sx_dropdown_get(w->facefix);
    ask.seed = atol(sx_entry_get(w->seed));
    snprintf(LAST_SEED, sizeof LAST_SEED, "%s", sx_entry_get(w->seed));
    HAVE_LAST_SEED = 1;
    Job *j = calloc(1, sizeof *j);
    if (!j)
        return;
    snprintf(j->dir, sizeof j->dir, "%s", w->dir);
    j->made = w->made;
    j->busy = w->busy_cb;
    j->data = w->data;
    if (j->busy)
        j->busy(1);
    aitools_picture(sys_app(), w->dir, w->where, &ask, painted, j);
    sys_dialog_close(w->d);         /* the picture comes into the chat by itself */
}

static void gone(SysDialog *d, void *data)
{
    (void) d;
    Win *w = data;
    for (Win **at = &WINS; *at; at = &(*at)->next)
        if (*at == w) {
            *at = w->next;
            break;
        }
    free(w);
}

void picwin_open(const char *dir, const char *where, const char *lora, const char *picture,
                 void (*made)(const char *dir, const char *picture, const char *why, void *data),
                 void (*busy)(int on), void *data)
{
    Win *w = calloc(1, sizeof *w);
    if (!w)
        return;
    snprintf(w->dir, sizeof w->dir, "%s", dir);
    snprintf(w->where, sizeof w->where, "%s", where && *where ? where : dir);
    snprintf(w->picture, sizeof w->picture, "%s", picture);
    w->made = made;
    w->busy_cb = busy;
    w->data = data;
    aitools_picture_info(w->where, picture, &w->ask);
    long seed = w->ask.seed;
    w->d = sys_dialog_new(N_("Picture"), NULL, 480, 420, gone, w);
    if (!w->d) {
        free(w);
        return;
    }
    w->next = WINS;
    WINS = w;
    SysForm *f = sys_dialog_form(w->d);
    SxWindow *win = form_window(f);
    form_full_width(f);
    form_heading(f, N_("Prompt"));
    w->desc = sx_textbox_new(win, w->ask.desc, 8);
    sx_textbox_wrap(w->desc, 1);
    form_tall(f, w->desc, 150);
    const char *shapes[4] = { _("Wide"), _("Square"), _("Portrait"), _("Landscape") };
    w->shape = sx_dropdown_new(win, shapes, 4, 0);     /* wide by default */
    form_row(f, _("Shape"), w->shape);
    char seedtext[32] = "";
    if (HAVE_LAST_SEED)             /* what you typed last time wins */
        snprintf(seedtext, sizeof seedtext, "%s", LAST_SEED);
    else if (seed > 0)
        snprintf(seedtext, sizeof seedtext, "%ld", seed);
    w->seed = sx_entry_new(win, seedtext, _("new"));
    sx_entry_digits(w->seed, 1);
    sx_entry_chars(w->seed, 12);
    form_row(f, _("Seed"), w->seed);
    /* the LoRA: the one it was made with, else none; the persona's own (its loras folder) to choose */
    char files[MAX_LORAS][200];
    int n = persona_loras(dir, files, MAX_LORAS);
    char ufile[300] = "", utrig[200] = "", pfile[300] = "", ptrig[200] = "";
    for (int i = w->ask.n_loras - 1; i >= 0; i--)
        if (!w->ask.lora[i].style) {        /* the first face */
            snprintf(ufile, sizeof ufile, "%.299s", w->ask.lora[i].file);
            snprintf(utrig, sizeof utrig, "%s", w->ask.lora[i].trigger);
        }
    sscanf(lora ? lora : "", "%299s %199s", pfile, ptrig);
    for (int i = 0; i < n; i++)
        w->n_loras += sx_fitsn(w->lora_files[w->n_loras], 200, "%s", files[i]);   /* a cut name: left out */
    const char *const extra[2] = { ufile, pfile };
    for (int k = 0; k < 2; k++) {   /* one that isn't in the folder (any more) still shows */
        int have = !*extra[k];
        for (int i = 0; i < w->n_loras && !have; i++)
            have = !strcmp(w->lora_files[i], extra[k]);
        if (!have && w->n_loras < MAX_LORAS + 2)
            snprintf(w->lora_files[w->n_loras++], 200, "%s", extra[k]);
    }
    const char *items[MAX_LORAS + 3];
    items[0] = _("None");
    int pick = 0;
    const char *want = *ufile ? ufile : pfile;     /* the picture's, else the persona's own (its face) */
    for (int i = 0; i < w->n_loras; i++) {
        items[i + 1] = w->lora_files[i];
        if (*want && !strcmp(w->lora_files[i], want))
            pick = i + 1;
    }
    w->lora = sx_dropdown_new(win, items, w->n_loras + 1, pick);
    w->trigger = sx_entry_new(win, *utrig ? utrig : ptrig, _("trigger word"));
    sx_entry_chars(w->trigger, 16);
    SxWidget *line[] = { w->lora, w->trigger };
    form_line(f, _("LoRA"), line, 2);
    const char *faces[] = { _("Off"), _("Gentle"), _("Normal"), _("Strong") };     /* PAINT_FACES_* */
    int level = w->ask.facefix >= PAINT_FACES_OFF && w->ask.facefix <= PAINT_FACES_STRONG ? w->ask.facefix
                                                                                         : PAINT_FACES_NORMAL;
    w->facefix = sx_dropdown_new(win, faces, 4, level);
    Tool tool;                          /* its server can't find faces: said beside it */
    SxWidget *faces_line[2] = { w->facefix, NULL };
    if (ai_helper(TOOL_KIND_PICTURES, w->ask.model, NULL, &tool) && dgl_faces(&tool) == 0) {
        faces_line[1] = sx_label_new(win, _("No faces: the face detector is missing"), SX_LABEL_SMALL);
        sx_label_color(faces_line[1], &win->app->theme.danger);
    }
    form_line(f, _("Faces"), faces_line, faces_line[1] ? 2 : 1);
    w->again = sys_dialog_button(w->d, N_("Again"), SX_BUTTON_ACCENT, again_clicked);
    sys_dialog_ready(w->d);
}
