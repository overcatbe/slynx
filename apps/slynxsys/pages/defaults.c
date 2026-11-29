/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs → Default programs: which program a double click (or a link) opens, by kind
 * (slynxedit is the default editor; whoever wants another changes it here).
 *
 * Each row is a kind of file and the programs that say they open it (their .desktop MimeType=);
 * Apply writes the choice for every type of that kind into ~/.config/mimeapps.list (lib/apps.c),
 * the file Thunar, millerX, the browsers and the file dialogs read too. What slynx chooses when
 * you haven't (slynxedit for text) is in slynx-mimeapps.list and never overwrites yours. */
#include "../sys.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *label;
    const char *const *types;       /* the first: whose programs are listed */
} Kind;

static const char *const TEXT[] = { "text/plain", "text/x-csrc", "text/x-chdr", "text/x-c++src", "text/x-shellscript",
                                    "application/x-shellscript", "text/x-python", "text/x-python3", "application/x-php",
                                    "text/javascript", "application/javascript", "text/css", "text/markdown",
                                    "text/x-markdown", "application/json", "application/xml", "text/xml", "text/x-log",
                                    "text/x-makefile", "text/x-diff", "text/x-patch", "application/x-yaml",
                                    "application/toml", "application/x-zerosize", NULL };
static const char *const WEB[] = { "x-scheme-handler/http", "x-scheme-handler/https", "text/html",
                                   "application/xhtml+xml", NULL };
static const char *const MAIL[] = { "x-scheme-handler/mailto", NULL };
static const char *const PICS[] = { "image/png", "image/jpeg", "image/gif", "image/webp", "image/bmp", "image/tiff",
                                    "image/avif", "image/heif", NULL };
static const char *const VIDEO[] = { "video/mp4", "video/x-matroska", "video/webm", "video/quicktime",
                                     "video/x-msvideo", "video/mpeg", NULL };
static const char *const MUSIC[] = { "audio/mpeg", "audio/flac", "audio/ogg", "audio/x-wav", "audio/mp4",
                                     "audio/x-vorbis+ogg", "audio/opus", NULL };
static const char *const PDF[] = { "application/pdf", NULL };
static const char *const DIRS[] = { "inode/directory", NULL };

/* the first N_EVERYDAY in the left column, the rest (media) in the right */
static const Kind KINDS[] = {
    { N_("Text and code"), TEXT }, { N_("Web browser"), WEB }, { N_("Mail"), MAIL }, { N_("Folders"), DIRS },
    { N_("Pictures"), PICS }, { N_("Videos"), VIDEO }, { N_("Music"), MUSIC }, { N_("PDF"), PDF },
};
#define N_EVERYDAY 4
#define N_KINDS (int) (sizeof KINDS / sizeof KINDS[0])

typedef struct {
    SxProgram **all;
    int n_all;
    SxProgram **progs[N_KINDS];     /* who opens each kind; the dropdown's items, after "Not chosen" */
    int n_progs[N_KINDS];
    const char **names[N_KINDS];
    SxWidget *pick[N_KINDS];
} State;

static void changed(SxWidget *w, void *data)
{
    (void) w;
    form_changed(data);
}

static void build(SysForm *f)
{
    State *s = form_state(f);
    s->all = sx_programs_load(&s->n_all);
    form_column(f, FORM_TOP);
    form_text(f, N_("What a double click opens, by kind. Your own choice always wins over slynx's."));
    for (int k = 0; k < N_KINDS; k++) {
        if (k == 0) {
            form_column(f, 0);
            form_heading(f, N_("Everyday"));
        } else if (k == N_EVERYDAY) {
            form_column(f, 1);
            form_heading(f, N_("Media"));
        }
        s->n_progs[k] = sx_programs_for(s->all, s->n_all, KINDS[k].types[0], &s->progs[k]);
        s->names[k] = calloc((size_t) s->n_progs[k] + 1, sizeof *s->names[k]);
        s->names[k][0] = N_("Not chosen");
        for (int i = 0; i < s->n_progs[k]; i++)
            s->names[k][i + 1] = s->progs[k][i]->name;
        s->pick[k] = sx_dropdown_new(form_window(f), s->names[k], s->n_progs[k] + 1, 0);
        sx_widget_on_change(s->pick[k], changed, f);
        form_row(f, KINDS[k].label, s->pick[k]);
    }
}

static void load(SysForm *f)
{
    State *s = form_state(f);
    for (int k = 0; k < N_KINDS; k++) {
        char def[256];
        sx_default_program(KINDS[k].types[0], def, sizeof def);
        int sel = 0;
        for (int i = 0; i < s->n_progs[k]; i++)
            if (!strcmp(s->progs[k][i]->id, def))
                sel = i + 1;
        sx_dropdown_set(s->pick[k], sel);
    }
}

static int apply(SysForm *f, char *msg, int len)
{
    State *s = form_state(f);
    int done = 0, failed = 0;
    for (int k = 0; k < N_KINDS; k++) {
        int sel = sx_dropdown_get(s->pick[k]);
        if (sel <= 0)
            continue;                   /* "Not chosen": left as it is */
        const char *id = s->progs[k][sel - 1]->id;
        char def[256];
        sx_default_program(KINDS[k].types[0], def, sizeof def);
        if (!strcmp(def, id))
            continue;
        for (int t = 0; KINDS[k].types[t]; t++)
            failed += !sx_set_default_program(KINDS[k].types[t], id);
        done++;
    }
    if (failed)
        snprintf(msg, (size_t) len, "%s", _("Couldn't write ~/.config/mimeapps.list."));
    else
        snprintf(msg, (size_t) len, "%s", done ? _("Saved: a double click opens them so now.") : _("Nothing changed."));
    return !failed;
}

const SysPage page_defaults = {
    .area = N_("Desktop"), .name = N_("Default programs"), .id = "desktop/programs/defaults",
    .words = "default programs applications open with double click text editor browser mail pictures video "
             "music pdf folders mimeapps",
    .about = "Which program opens what.",

    .build = build, .load = load, .apply = apply,
};
