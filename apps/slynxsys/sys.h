/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxsys: what a page is, and the form a page is built in. See CONTRIBUTING.md, "A page". */
#ifndef SYS_H
#define SYS_H

#include "slynx.h"

typedef struct SysForm SysForm;

/* A page: one file in pages/, one line in pages.c. The app knows nothing else about it.
 * A group (tabs set): no widgets of its own, a tab bar under its title, each tab another page shown
 * whole (its own Apply); sub names the part of that page a tab shows (sys_page_tab). */
typedef struct SysTab SysTab;
typedef struct {
    const char *area;           /* the sidebar heading: Desktop, AI, Services, Security, Server */
    const char *name;           /* shown in the sidebar and as the page's title */
    const char *id;             /* for --page: "ai/chat" */
    const char *words;          /* what the search finds it by, besides its name */
    const char *about;          /* one or two sentences under the title */
    const char *const *plan;    /* a page that isn't built yet: what will be on it (NULL-terminated) */
    void (*build)(SysForm *f);  /* makes its widgets with the form_* calls */
    void (*load)(SysForm *f);   /* reads its files into them */
    int (*apply)(SysForm *f, char *msg, int len);   /* writes them; 1 = done, msg says what happened */
    void (*focus)(SysForm *f);  /* the window has the keyboard again: something may have changed
                                 * outside (a file added); cheap checks only */
    const SysTab *tabs;         /* a group: its tabs */
    int n_tabs;
    int own_tabs;               /* it shows tabs of its own: a group holding it shows a column instead
                                 * of tabs (never two rows of tabs) */
    int side_column;            /* a group whose pages take the left 2/3; the right 1/3 stays free for
                                 * now (Security, Server) */
    int wide;                   /* a tab that takes the whole width in such a group (Passwords) */
} SysPage;

struct SysTab {
    const char *label;          /* on the tab: "slynxterm", "At login" */
    const SysPage *page;        /* what it shows */
    const char *sub;            /* that page's own part to show ("login"), NULL: the whole page */
};

/* ---- the form a page is built in (form.c): rows from the top, the form places them ---- */
SxWindow *form_window(SysForm *f);
const SysPage *form_page(SysForm *f);
void *form_state(SysForm *f);                       /* the page's own data, zeroed, freed with the form */
void form_heading(SysForm *f, const char *text);    /* a section of the page */
void form_heading_with(SysForm *f, const char *text, SxWidget *const *controls, int n);   /* …its controls beside it */
void form_text(SysForm *f, const char *text);       /* an explanation, wrapped */
void form_slynx_only(SysForm *f);                   /* in another desktop: a line that what follows only works in slynx */
void form_start_yourself(SysForm *f);               /* …that nothing starts this program there */
void form_until_logout(SysForm *f);                 /* …that it's only set again at login in slynx */
void form_row(SysForm *f, const char *label, SxWidget *control);   /* label left, control right */
void form_wide(SysForm *f, SxWidget *control);      /* a control the whole width (a table, a list) */
void form_tall(SysForm *f, SxWidget *control, double height);    /* the same, this tall (pt) */
void form_line(SysForm *f, const char *label, SxWidget *const *controls, int n);  /* several, side by side */
void form_line_left(SysForm *f, SxWidget *const *controls, int n);  /* side by side from the left edge */
/* a list's row: what (a label) on the left, the buttons on the right, lined up with the rows
 * above and below */
void form_item(SysForm *f, SxWidget *what, SxWidget *const *controls, int n);
void form_table_row(SysForm *f, SxWidget *what, SxWidget *const *controls, int n);   /* …packed from the left */

void form_gap(SysForm *f);
/* groups: rows added after form_group(f, n) belong to group n (1 … 63; 0 = always there), and
 * form_show_group shows or hides all of them (a page with modes: Automatic / Custom) */
void form_group(SysForm *f, int group);
void form_show_group(SysForm *f, int group, int visible);
/* tabs: rows added after form_tab(f, n) are on tab n (0: on all of them, the tab bar itself);
 * form_show_tab shows one tab's rows (with sx_tabs_new for the bar) */
void form_tab(SysForm *f, int tab);
#define FORM_TOP 2
void form_column(SysForm *f, int col);              /* FORM_TOP: a row across both, above them */
void form_per_line(SysForm *f, int n);              /* the line just added: n side by side, then the next line */
/* a number bound to the theme, its field only (for a line of your own, form_line_left) */
SxWidget *form_theme_number_field(SysForm *f, const char *var, int min, int max);
SxWidget *form_theme_pt_field(SysForm *f, const char *var, int min, int max);    /* a length in pt, halves too */
SxWidget *form_theme_text_field(SysForm *f, const char *var, const char *placeholder);  /* for form_line */
int form_theme_color_parts(SysForm *f, const char *var, SxWidget *out[2]);   /* field + box, for a grid */
int form_theme_choice_parts(SysForm *f, const char *var, const char *const *values, const char *const *names,
                            int n, SxWidget **out);                         /* its radio buttons */
void form_beside(SysForm *f, SxWidget *left, SxWidget *const *stack, int n);  /* one thing, a column beside it */
void form_title(SysForm *f, SxWidget *icon, SxWidget *const *stack, int n);     /* a page's icon, its name close beside it */
void form_theme_toggle(SysForm *f, const char *text, const char *var);       /* on / off as a switch */              /* 1: rows go into the right column, 0: the left */
void form_show_tab(SysForm *f, int tab);
void form_changed(SysForm *f);                      /* something on the page changed: Apply/Revert */
void form_show_apply(SysForm *f, int on);           /* a tab that saves by itself: no Apply / Revert */
/* a widget that stays at the top, under the page's title, while the page scrolls (its tabs) */
void form_header(SysForm *f, SxWidget *w);
/* a page of long lists (passwords, services): as wide as the window, not capped for reading */
void form_full_width(SysForm *f);
void form_left_wide(SysForm *f);                    /* two columns: the left 2/3, the right 1/3 */
void form_pair(SysForm *f, const char *key, const char *what);   /* the key bold, what it does beside it */
/* a list as tall as the window allows (with `room` left under it), at least `least` px */
void form_fill(SysForm *f, SxWidget *control, double least, double room);
void form_fill_as(SysForm *f, SxWidget *control, int (*tall)(SxWidget *w));  /* …only what it needs (tall) */
void form_fill_down(SysForm *f, SxWidget *control, double least);   /* …always to the bottom, folded or not */
void form_view_height(SysForm *f, int h);           /* main.c: the page's visible height */
void form_grow(SysForm *f, SxWidget *control, double least);   /* a text box: least, plus what's left */
void form_grow_height(SysForm *f, int h);
/* a number setting: a slider (into *slider) and the box it returns (read it with sx_entry_get, set
 * it with form_knob_set); the box empty: not set, the slider resting at `rest`; cb after a change */
SxWidget *form_knob(SysForm *f, double min, double max, double step, double rest, SxCallback cb, void *data,
                    SxWidget **slider);
void form_knob_set(SxWidget *box, const char *text);
/* a form_grow box: the height it was dragged to before (1 = SX_STORED pt; 0 growing), and told when
 * it's dragged anew (0: double-clicked back to growing) */
void form_grow_size(SysForm *f, SxWidget *control, int height);
void form_on_resize(SysForm *f, void (*cb)(SxWidget *control, int height, void *data), void *data);
void form_tip(SysForm *f, const char *text);       /* a tooltip on the row just added */
int form_is_full_width(SysForm *f);
SxWidget *form_get_header(SysForm *f);
int form_apply_shown(SysForm *f);
int form_after(SysForm *f, int ms, void (*cb)(SysForm *f));  /* once, in ms; ends with the page */
void form_on_free(SysForm *f, void (*cb)(SysForm *f, void *data), void *data);   /* the page goes */

/* ---- controls bound to theme variables (bind.c): they show it, set it live, mark the page ----
 * A page made of these takes form_theme_load as .load and form_theme_apply as .apply. */
void form_theme_color(SysForm *f, const char *label, const char *var);
void form_theme_number(SysForm *f, const char *label, const char *var, int min, int max, const char *unit);
void form_theme_slider(SysForm *f, const char *label, const char *var, int min, int max, const char *unit);
void form_theme_choice(SysForm *f, const char *label, const char *var, const char *const *values,
                       const char *const *names, int n);
void form_theme_check(SysForm *f, const char *label, const char *text, const char *var);
void form_theme_text(SysForm *f, const char *label, const char *var, const char *placeholder);
void form_theme_dropdown(SysForm *f, const char *label, const char *var, const char *const *values,
                         const char *const *names, int n);   /* values must stay while the page is open */
void form_theme_font(SysForm *f, const char *label, const char *var);
void form_theme_load(SysForm *f);                   /* the theme file again, and show it */
/* a program's own settings (~/.config/slynx/<prog>), bound like the theme's; same load/apply */
void form_setting_check(SysForm *f, const char *text, const char *prog, const char *key, int dflt);
void form_setting_toggle(SysForm *f, const char *text, const char *prog, const char *key, int dflt);   /* a switch */
SxWidget *form_bound_widget(SysForm *f);            /* the control the last bound row made (to grey it out) */
void form_setting_number(SysForm *f, const char *label, const char *prog, const char *key, int min, int max,
                         const char *unit, int dflt);
void form_setting_slider(SysForm *f, const char *label, const char *prog, const char *key, int min, int max,
                         const char *unit, int dflt);
void form_setting_text(SysForm *f, const char *label, const char *prog, const char *key, const char *placeholder,
                       const char *dflt);
SxWidget *form_setting_text_field(SysForm *f, const char *prog, const char *key, const char *placeholder,
                                  const char *dflt);         /* the field alone, for form_line */
/* a folder (file 0) or a file (1): the field, and Choose… beside it (millerSX picks one) */
void form_setting_path(SysForm *f, const char *label, const char *prog, const char *key, const char *placeholder,
                       const char *dflt, int file);
void form_setting_dropdown(SysForm *f, const char *label, const char *prog, const char *key,
                           const char *const *values, const char *const *names, int n, const char *dflt);
void form_setting_choice(SysForm *f, const char *label, const char *prog, const char *key,
                         const char *const *values, const char *const *names, int n, const char *dflt);
/* check boxes in a row, one or several ticked, never none: the value is a list ("right, tab") */
void form_setting_checks(SysForm *f, const char *label, const char *prog, const char *key,
                         const char *const *values, const char *const *names, int n, const char *dflt);
/* a slider over fixed numbers, smallest first, the value's name beside it; values and names must stay */
void form_theme_steps(SysForm *f, const char *label, const char *var, const char *const *values,
                      const char *const *names, int n);
void form_setting_steps(SysForm *f, const char *label, const char *prog, const char *key,
                        const char *const *values, const char *const *names, int n, const char *dflt);
/* after a bound control set its variable: the page may do more (work out a whole palette …) */
void form_theme_on_set(SysForm *f, void (*cb)(SysForm *f, const char *var));
void form_theme_refresh(SysForm *f);                /* show the theme as it is now (after a page set it) */
int form_theme_apply(SysForm *f, char *msg, int len);
void form_theme_free(SysForm *f);                   /* form_free does it */

/* ---- slynxsys itself, for pages (main.c) ---- */
SxApp *sys_app(void);                               /* the app (for windows of its own) */
void sys_bytes(long long b, char *out, size_t n);   /* "1.5 GB", "12 MB" (monitor.c) */
void sys_end_said(SxApp *app, int code, const char *out, void *data);   /* a process ended as root: what came of it (monitor.c) */
void sys_status(const char *text);                  /* a line in the strip at the bottom */
SysForm *sys_form(void);                            /* the page's form on screen now */
/* a late job (a timer, D-Bus, a child that ended) asks: is my page still the one on screen?
 * Never by its address alone: a freed page's memory comes back as the next page (a crash once:
 * Bluetooth's refresh wrote into another tab's freed switches). */
unsigned form_token(SysForm *f);                    /* the page's own number, kept at build */
int sys_form_is(SysForm *f, unsigned token);
void sys_spawn(char *const argv[]);                 /* a program on its own (detached) */
void sys_open_folder(const char *folder);           /* in your default for folders, else millerSX (~ allowed) */
/* slynx-roothelper through pkexec, in the background (args: its job, e.g. {"service", "start",
 * name, NULL}); done gets the exit code and what it said (with stderr). -1: couldn't start */
pid_t sys_root(const char *const args[], const char *input, SxRunDone done, void *data);
/* how a root job went, in the usual words: "<ok>: <its last line>", "<failed>: no permission (…)",
 * "<failed> (<code>): <its last line>" */
void sys_root_said(int code, const char *out, const char *ok, const char *failed, char *msg, size_t n);
/* AI tabs: the other machines in use, and a button to Machines (pages/machines.c) */
void machines_line(SysForm *f);
void sys_go(const char *id);                        /* open another page (right after this event) */
void language_again(void);                          /* appearance.c: a language just applied: slynxsys anew */
void sys_again(void);                               /* the page shown, built again (the screens changed) */
int sys_handbook_column(SxWidget *col, const char *page);   /* its pages into a column (empty: filled), page marked; its id, -1 */
const char *sys_handbook_id(int k);                 /* the column's item k: "millersx" */
int sys_handbook_has(const char *id);               /* handbook.c: there is a page "millersx" */
void sys_restart(const char *page, const char *said);   /* slynxsys again on that page */
const char *sys_page_tab(void);                     /* the tab the page was asked for ("" none) */
int sys_page_tab_index(const char *const *names, int n, int dflt);   /* its index in names, else dflt */
int sys_embedded(void);                             /* shown as a group's tab: no tab bar of its own */
/* the slynx keyring (pages/keyring.c): switched on (~/.config/slynx/keyring "use = yes"); does
 * gnome-keyring keep something (~/.local/share/keyrings); does the login open ours (PAM) */
int sys_keyring_ours(void);
int sys_keyring_other(void);
int sys_keyring_any(void);              /* some keyring keeps secrets, or would when it's asked */
int sys_keyring_pam(void);
void sys_keyring_marks(void);                       /* main.c: the alert line and the sidebar's "!" anew */

/* for main.c */
SysForm *form_new(SxWindow *win, SxScroll *scroll, const SysPage *page);
void form_free(SysForm *f);
void form_layout(SysForm *f, int x, int width);     /* rows into the scroll region's content */
void form_hold_apply(SysForm *f, int on);           /* Apply greyed until the page lets go (Screen's 15 s) */
int form_apply_held(SysForm *f);
int form_dirty(SysForm *f);
void form_clean(SysForm *f);
void form_on_change(SysForm *f, void (*cb)(void *data), void *data);

extern const SysPage *const PAGES[];
extern const int N_PAGES;

/* ---- a window of its own for one thing's settings (dialog.c) ---- */
typedef struct SysDialog SysDialog;
/* gone: called when it closes (forget the pointer then); sizes in pt */
SysDialog *sys_dialog_new(const char *title, const char *about, double width, double height,
                          void (*gone)(SysDialog *d, void *data), void *data);
SysForm *sys_dialog_form(SysDialog *d);             /* build into it with the form_* calls */
void *sys_dialog_data(SysDialog *d);
/* a button in the strip at the bottom, from the right; cb gets the dialog as its data */
SxWidget *sys_dialog_button(SysDialog *d, const char *text, int style, void (*cb)(SxWidget *w, void *data));

/* one of slynx's own icons as a widget, pt tall (its letter if there is none): the
 * blocks of Documentation → Programs and of slynxbar → Widgets (pages/docs.c) */
SxWidget *sys_icon_new(SxWindow *win, const char *name, double pt);
/* a name in the heading font as there: a slynx program's own part ("cal" of "Clock/slynxcal") in
 * the accent, the rest plain */
SxWidget *sys_name_new(SxWindow *win, const char *name);
/* a QR code, black on white, never written to a file (qr.c); NULL: too much text */
SxWidget *sys_qr_new(SxWindow *win, const char *text);
/* an AI server's version & what it's built for, under its field (pages/aihelp.c); red when it won't do */
struct AiTested;
void aicheck_tint(SxWidget *list, int row, int level);      /* aicheck_line's: 1 the accent, 2 danger, 0 none */
void form_ai_server(SysForm *f, const char *program, const struct AiTested *tested);
void form_indent(SysForm *f, double icon);          /* rows beside a block's icon, not under it */
void sys_dialog_ready(SysDialog *d);                /* built: lay it out and show it */
void sys_dialog_status(SysDialog *d, const char *text);
void sys_dialog_raise(SysDialog *d);                /* already open: to the front */
void sys_dialog_close(SysDialog *d);
/* one you type in: its ×, Escape and sys_dialog_leave (its Close button) ask when something was changed since this
 * call. Called when it's filled, and again when it's saved and stays open. changed: its own answer (NULL: every field) */
void sys_dialog_asks(SysDialog *d, int (*changed)(void *data));
void sys_dialog_leave(SysDialog *d);
int ssh_config_block(const char *block, int out);    /* a Host block into ~/.ssh/config, or out again (pages/remote.c); 0 not written */
int sys_dialog_changed(SysDialog *d);               /* 1: there's something in it that isn't saved */
void sys_dialog_near_pointer(SysDialog *d);         /* moved next to the mouse (after ready) */
void sys_info_window(const char *title, const char *text);   /* a row's long text to read, by the mouse */

#endif
