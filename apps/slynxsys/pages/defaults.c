/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs → Default programs: which program a double click (or a link) opens, by kind
 * (slynxedit is the default editor; whoever wants another changes it here).
 *
 * Each row is a kind of file and the programs that say they open it (their .desktop MimeType=);
 * Apply writes the choice for every type of that kind into ~/.config/mimeapps.list (lib/apps.c),
 * the file Thunar, millerX, the browsers and the file dialogs read too; "Not chosen" takes yours
 * away there (slynx's or the system's default opens them then). What slynx chooses when
 * you haven't (slynxedit for text) is in slynx-mimeapps.list and never overwrites yours. The terminal and
 * what compares two files aren't kinds of files: slynx's own settings (defaults, miller). */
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
static const char *const CAL[] = { "text/calendar", "x-scheme-handler/webcal", NULL };
static const char *const PICS[] = { "image/png", "image/jpeg", "image/gif", "image/webp", "image/bmp", "image/tiff",
                                    "image/avif", "image/heif", NULL };
static const char *const VIDEO[] = { "video/mp4", "video/x-matroska", "video/webm", "video/quicktime",
                                     "video/x-msvideo", "video/mpeg", NULL };
static const char *const MUSIC[] = { "audio/mpeg", "audio/flac", "audio/ogg", "audio/x-wav", "audio/mp4",
                                     "audio/x-vorbis+ogg", "audio/opus", NULL };
static const char *const PDF[] = { "application/pdf", NULL };
static const char *const DOCS[] = { "application/vnd.oasis.opendocument.text",
                                    "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
                                    "application/msword", "application/rtf", "text/rtf", NULL };
static const char *const SHEETS[] = { "application/vnd.oasis.opendocument.spreadsheet",
                                      "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
                                      "application/vnd.ms-excel", NULL };
static const char *const SLIDES[] = { "application/vnd.oasis.opendocument.presentation",
                                      "application/vnd.openxmlformats-officedocument.presentationml.presentation",
                                      "application/vnd.ms-powerpoint", NULL };
static const char *const DIRS[] = { "inode/directory", NULL };
/* not a file type: the terminal (slynxsys' own setting, defaults: terminal, terminal-exec; libslynx's
 * sx_terminal reads it, slynx-session gives it to $TERMINAL) */
static const char *const TERM[] = { "slynx/terminal", NULL };
static int is_term(int k);
/* nor this: what millerSX's Compare opens two files with (miller: compare, a command; nothing or "auto":
 * slynxedit) */
static const char *const COMPARE[] = { "slynx/compare", NULL };
static int is_compare(int k);

/* slynx's own program for a kind: first in its list, right after "Not chosen", whether its .desktop
 * names the type or not (random_guy: slynxedit was somewhere in the middle) */
static const struct { const char *const *types; const char *id; } OURS[] = {
    { TEXT, "slynxedit.desktop" }, { MAIL, "slynxmail.desktop" }, { CAL, "slynxcal.desktop" },
    { DIRS, "millersx.desktop" }, { TERM, "slynxterm.desktop" },
    { COMPARE, "slynxedit.desktop" }, { PICS, "slynxview.desktop" },
    { PDF, "slynxview.desktop" },
};

/* office files, nothing chosen anywhere yet: the office suite that's installed, the full ones first
 * (Okular's Calligra parts only show a file: last); Apply keeps it (set up automatically to what
 * people have installed) */
static const struct { const char *const *types; const char *const ids[8]; } SUITES[] = {
    { DOCS, { "libreoffice-writer.desktop", "onlyoffice-desktopeditors.desktop", "org.kde.calligra.words.desktop",
              "abiword.desktop", "wps-office-wps.desktop", NULL } },
    { SHEETS, { "libreoffice-calc.desktop", "onlyoffice-desktopeditors.desktop", "org.kde.calligra.sheets.desktop",
                "gnumeric.desktop", "wps-office-et.desktop", NULL } },
    { SLIDES, { "libreoffice-impress.desktop", "onlyoffice-desktopeditors.desktop", "org.kde.calligra.stage.desktop",
                "wps-office-wpp.desktop", NULL } },
};

/* the first N_EVERYDAY in the left column, then N_MEDIA (media) and the office ones in the right */
static const Kind KINDS[] = {
    { N_("Text and code"), TEXT }, { N_("Web browser"), WEB }, { N_("Mail"), MAIL }, { N_("Calendar"), CAL }, { N_("Folders"), DIRS }, { N_("Terminal"), TERM },
    { N_("Compare files"), COMPARE },
    { N_("Pictures"), PICS }, { N_("Videos"), VIDEO }, { N_("Music"), MUSIC }, { N_("PDF"), PDF },
    { N_("Documents"), DOCS }, { N_("Spreadsheets"), SHEETS }, { N_("Presentations"), SLIDES },
};
#define N_EVERYDAY 7
#define N_MEDIA 4
#define N_KINDS (int) (sizeof KINDS / sizeof KINDS[0])

typedef struct {
    SxProgram **all;
    int n_all;
    SxProgram **progs[N_KINDS];     /* each kind's dropdown: "Not chosen", these, then "Other…" */
    int n_progs[N_KINDS];
    const char **names[N_KINDS];
    SxWidget *pick[N_KINDS];
    int shown[N_KINDS];             /* the item chosen before (Other… goes back to it) */
    int loaded[N_KINDS];            /* the item it showed when read: Apply writes only the rows changed */
} State;

static SysForm *FORM;

static int is_term(int k)
{
    return KINDS[k].types == TERM;
}

static int is_compare(int k)
{
    return KINDS[k].types == COMPARE;
}

static int add_prog(State *s, int k, SxProgram *p);

/* the terminal programs installed (Categories TerminalEmulator), as sx_programs_for gives a type's */
static int terminals(SxProgram **all, int n, SxProgram ***out)
{
    int k = 0;
    *out = NULL;
    for (int i = 0; i < n; i++)
        if (all[i]->categories && strstr(all[i]->categories, "TerminalEmulator")) {
            *out = realloc(*out, sizeof **out * (size_t) (k + 1));
            (*out)[k++] = all[i];
        }
    return k;
}

/* the command a program's Exec starts (its first word, field codes away): "konsole" */
static void exec_word(const SxProgram *p, char *out, size_t n)
{
    snprintf(out, n, "%s", p->exec ? p->exec : "");
    out[strcspn(out, " \t")] = 0;
}

/* the programs installed that compare two files */
static int comparers(SxProgram **all, int n, SxProgram ***out)
{
    static const char *const KNOWN[] = { "slynxedit", "meld", "kdiff3", "kompare", "diffuse", "xxdiff", "tkdiff", "bcompare" };
    int k = 0;
    *out = NULL;
    for (int i = 0; i < n; i++) {
        char w[256];
        exec_word(all[i], w, sizeof w);
        const char *b = strrchr(w, '/') ? strrchr(w, '/') + 1 : w;
        for (size_t j = 0; j < sizeof KNOWN / sizeof KNOWN[0]; j++)
            if (!strcmp(b, KNOWN[j])) {
                *out = realloc(*out, sizeof **out * (size_t) (k + 1));
                (*out)[k++] = all[i];
                break;
            }
    }
    return k;
}

/* what Compare is set to now: its item (a command of your own, typed once: an item of its own) */
static int compare_item(State *s, int k)
{
    static SxProgram own;               /* not a .desktop: your command as it is */
    static char command[1024];
    const char *v = sx_setting_get("miller", "compare");
    if (!v || !*v || !strcmp(v, "auto"))
        v = "slynxedit";
    for (int i = 0; i < s->n_progs[k]; i++) {
        char w[256];
        exec_word(s->progs[k][i], w, sizeof w);
        if (!strcmp(w, v) || (strrchr(w, '/') && !strcmp(strrchr(w, '/') + 1, v)))
            return i + 1;
    }
    snprintf(command, sizeof command, "%s", v);
    own.id = "", own.name = own.exec = command;
    return add_prog(s, k, &own);
}
static int ASKING = -1;             /* the kind Other…'s menu is for */
static SxMenu *MENU;

/* kind k's dropdown items again: "Not chosen", its programs, "Other…" last */
static void set_items(State *s, int k, int selected)
{
    int n = s->n_progs[k];
    s->names[k] = realloc(s->names[k], sizeof *s->names[k] * (size_t) (n + 2));
    s->names[k][0] = _("Not chosen");
    for (int i = 0; i < n; i++)
        s->names[k][i + 1] = s->progs[k][i]->name;
    s->names[k][n + 1] = _("Other…");
    sx_dropdown_set_items(s->pick[k], s->names[k], n + 2, selected);
}

/* a program in kind k's list (added at the end when it isn't there): its item ("Not chosen" is 0) */
static int add_prog(State *s, int k, SxProgram *p)
{
    for (int i = 0; i < s->n_progs[k]; i++)
        if (s->progs[k][i] == p)
            return i + 1;
    int n = s->n_progs[k]++;
    s->progs[k] = realloc(s->progs[k], sizeof *s->progs[k] * (size_t) (n + 1));
    s->progs[k][n] = p;
    if (s->pick[k])
        set_items(s, k, sx_dropdown_get(s->pick[k]));
    return n + 1;
}

/* a program picked in Other…'s menu: it joins the kind's list, chosen; Apply keeps it */
static void on_menu_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int k = ASKING;
    if (k < 0 || !FORM)
        return;
    State *s = form_state(FORM);
    int i = add_prog(s, k, data);
    sx_dropdown_set(s->pick[k], i);
    s->shown[k] = i;
    form_changed(FORM);
    char msg[300];
    snprintf(msg, sizeof msg, _("%s; Apply keeps it."), ((SxProgram *) data)->name);
    sys_status(msg);
}

/* Other…: the whole menu as slynx makes it (every installed program in its category, nobody's menu
 * settings), under the dropdown; any program for any kind (Slackware's Thunderbird names no mailto) */
static void other_menu(State *s, int k)
{
    SxWidget *at = s->pick[k];
    SxApp *a = at->win->app;
    sx_menu_free(MENU);                 /* the last one is closed by now */
    MENU = sx_menu_new(a);
    for (int c = 0; c < SX_N_CATEGORIES; c++) {
        SxMenu *sub = sx_menu_new(a);
        for (int i = 0; i < s->n_all; i++)
            if (s->all[i]->cat == c)
                sx_menu_add(sub, s->all[i]->name, on_menu_pick, s->all[i]);
        if (sx_menu_count(sub))
            sx_menu_add_sub(MENU, _(SX_CATEGORIES[c]), sub);
        else
            sx_menu_free(sub);
    }
    int rx, ry;
    Window child;
    XTranslateCoordinates(a->dpy, at->win->win, a->root, at->x, at->y + at->h, &rx, &ry, &child);
    ASKING = k;
    sx_menu_popup(MENU, rx, ry, 1);
}

static void changed(SxWidget *w, void *data)
{
    int k = (int) (long) data;
    State *s = form_state(FORM);
    int sel = sx_dropdown_get(w);
    if (sel == s->n_progs[k] + 1) {     /* Other…: back to what it showed, the menu decides */
        sx_dropdown_set(w, s->shown[k]);
        other_menu(s, k);
        return;
    }
    s->shown[k] = sel;
    form_changed(FORM);
}

/* kind k's list with slynx's own program first (added when installed but not listed) */
static void ours_first(State *s, int k)
{
    for (size_t o = 0; o < sizeof OURS / sizeof OURS[0]; o++) {
        if (OURS[o].types != KINDS[k].types)
            continue;
        SxProgram *ours = NULL;
        for (int i = 0; i < s->n_all && !ours; i++)
            if (s->all[i]->id && !strcmp(s->all[i]->id, OURS[o].id))
                ours = s->all[i];
        if (!ours)
            continue;                   /* not installed (a build without it) */
        int at = -1;
        for (int i = 0; i < s->n_progs[k] && at < 0; i++)
            if (s->progs[k][i] == ours)
                at = i;
        if (at < 0) {                   /* not listed: room for it at the end first */
            s->progs[k] = realloc(s->progs[k], sizeof *s->progs[k] * (size_t) (s->n_progs[k] + 1));
            at = s->n_progs[k]++;
        }
        memmove(&s->progs[k][1], &s->progs[k][0], sizeof *s->progs[k] * (size_t) at);
        s->progs[k][0] = ours;
    }
}

static void build(SysForm *f)
{
    State *s = form_state(f);
    FORM = f;
    s->all = sx_programs_load(&s->n_all);
    form_column(f, FORM_TOP);
    form_text(f, N_("What a double click opens, by kind. Your own choice always wins over slynx's. "
                    "Other…: any program."));
    for (int k = 0; k < N_KINDS; k++) {
        if (k == 0) {
            form_column(f, 0);
            form_heading(f, N_("Everyday"));
        } else if (k == N_EVERYDAY) {
            form_column(f, 1);
            form_heading(f, N_("Media"));
        } else if (k == N_EVERYDAY + N_MEDIA) {
            form_heading(f, N_("Office"));
        }
        s->n_progs[k] = is_term(k) ? terminals(s->all, s->n_all, &s->progs[k])
                      : is_compare(k) ? comparers(s->all, s->n_all, &s->progs[k])
                                   : sx_programs_for(s->all, s->n_all, KINDS[k].types[0], &s->progs[k]);
        ours_first(s, k);
        s->pick[k] = NULL;
        s->pick[k] = sx_dropdown_new(form_window(f), (const char *const[]) { "" }, 1, 0);
        set_items(s, k, 0);
        s->shown[k] = 0;
        sx_widget_on_change(s->pick[k], changed, (void *) (long) k);
        form_row(f, KINDS[k].label, s->pick[k]);
    }
}

/* an office kind with nothing chosen: its item for the best suite installed (0: none of them) */
static int suite_for(State *s, int k)
{
    for (size_t i = 0; i < sizeof SUITES / sizeof SUITES[0]; i++) {
        if (SUITES[i].types != KINDS[k].types)
            continue;
        for (int j = 0; SUITES[i].ids[j]; j++)
            for (int p = 0; p < s->n_progs[k]; p++)
                if (s->progs[k][p]->id && !strcmp(s->progs[k][p]->id, SUITES[i].ids[j]))
                    return p + 1;
        for (int p = 0; p < s->n_progs[k]; p++)     /* another one: anything but a viewer part */
            if (s->progs[k][p]->id && strncmp(s->progs[k][p]->id, "okularApplication_", 18))
                return p + 1;
        return s->n_progs[k] ? 1 : 0;
    }
    return 0;
}

static void load(SysForm *f)
{
    State *s = form_state(f);
    for (int k = 0; k < N_KINDS; k++) {
        char def[256];
        if (is_compare(k)) {
            int sel = compare_item(s, k);
            sx_dropdown_set(s->pick[k], sel);
            s->shown[k] = s->loaded[k] = sel;
            continue;
        }
        if (is_term(k)) {
            const char *v = sx_setting_get("defaults", "terminal");
            snprintf(def, sizeof def, "%s", v ? v : "");
        } else {
            sx_default_program(KINDS[k].types[0], def, sizeof def);
        }
        int sel = 0;
        for (int i = 0; i < s->n_progs[k]; i++)
            if (!strcmp(s->progs[k][i]->id, def))
                sel = i + 1;
        for (int i = 0; i < s->n_all && !sel && *def; i++)   /* chosen once though it doesn't say so */
            if (!strcmp(s->all[i]->id, def))
                sel = add_prog(s, k, s->all[i]);
        if (!sel && !*def && is_term(k)) {     /* none chosen: the one that's really used (slynxterm) */
            char used[256], word[256];
            snprintf(used, sizeof used, "%s", sx_terminal());
            used[strcspn(used, " ")] = 0;
            for (int i = 0; i < s->n_progs[k] && !sel; i++) {
                exec_word(s->progs[k][i], word, sizeof word);
                word[strcspn(word, " ")] = 0;
                if (!strcmp(word, used))
                    sel = i + 1;
            }
        }
        if (!sel && !*def)
            sel = suite_for(s, k);      /* office: nothing chosen anywhere, the suite that's here */
        sx_dropdown_set(s->pick[k], sel);
        s->shown[k] = s->loaded[k] = sel;
    }
}

static int apply(SysForm *f, char *msg, int len)
{
    State *s = form_state(f);
    int done = 0, failed = 0;
    for (int k = 0; k < N_KINDS; k++) {
        int sel = sx_dropdown_get(s->pick[k]);
        if (sel < 0 || sel > s->n_progs[k])
            continue;
        if (sel == s->loaded[k])
            continue;                   /* as it was read (or slynx's suggestion): nothing written */
        if (is_compare(k)) {            /* millerSX's setting: the command, or none (slynxedit) */
            if (sel) {
                const SxProgram *p = s->progs[k][sel - 1];
                char word[1024];
                if (*p->id)
                    exec_word(p, word, sizeof word);
                else
                    snprintf(word, sizeof word, "%s", p->exec);
                sx_setting_put("miller", "compare", word);
            } else {
                sx_setting_remove("miller", "compare");
            }
            failed += !sx_settings_save(form_window(f)->app, "miller");
            done++;
            continue;
        }
        if (sel == 0) {                 /* changed to "Not chosen": your choice away; slynx's or the system's opens it */
            if (is_term(k)) {
                const char *v = sx_setting_get("defaults", "terminal");
                if (!v || !*v)
                    continue;
                sx_setting_remove("defaults", "terminal");
                sx_setting_remove("defaults", "terminal-exec");
                failed += !sx_settings_save(form_window(f)->app, "defaults");
                done++;
                continue;
            }
            int gone = 0;
            for (int t = 0; KINDS[k].types[t]; t++) {
                int r = sx_set_default_program(KINDS[k].types[t], NULL);
                failed += !r;
                gone |= r == 1;
            }
            done += gone;
            continue;
        }
        const char *id = s->progs[k][sel - 1]->id;
        char def[256];
        if (is_term(k)) {               /* the terminal: slynx's own setting, every slynx program sees it */
            const char *v = sx_setting_get("defaults", "terminal");
            if (v && !strcmp(v, id))
                continue;
            char word[256];
            exec_word(s->progs[k][sel - 1], word, sizeof word);
            sx_setting_put("defaults", "terminal", id);
            sx_setting_put("defaults", "terminal-exec", word);
            failed += !sx_settings_save(form_window(f)->app, "defaults");
            done++;
            continue;
        }
        sx_default_program(KINDS[k].types[0], def, sizeof def);
        if (!strcmp(def, id))
            continue;
        for (int t = 0; KINDS[k].types[t]; t++)
            failed += !sx_set_default_program(KINDS[k].types[t], id);
        done++;
    }
    if (!failed)                        /* what is saved now is what the next Apply compares with */
        for (int k = 0; k < N_KINDS; k++)
            s->loaded[k] = sx_dropdown_get(s->pick[k]);
    if (failed)
        snprintf(msg, (size_t) len, "%s", _("Couldn't save it (~/.config/mimeapps.list, or slynx's defaults for the terminal)."));
    else
        snprintf(msg, (size_t) len, "%s", done ? _("Saved: a double click opens them so now.") : _("Nothing changed."));
    return !failed;
}

const SysPage page_defaults = {
    .area = N_("Desktop"), .name = N_("Default programs"), .id = "desktop/programs/defaults",
    .words = "default programs applications open with double click text editor browser mail pictures video terminal console "
             "compare diff meld kompare kdiff3 "
             "music pdf folders mimeapps office documents spreadsheets presentations word excel powerpoint libreoffice",
    .about = "Which program opens what.",

    .build = build, .load = load, .apply = apply,
};
