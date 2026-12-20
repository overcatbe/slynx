/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your own keyboard layouts, in windows of their own (from Desktop → Input → Keyboard):
 *
 *   New layout   a name and the layout it starts from: its text, with a few lines that say how a
 *                key is changed, opens to be edited (nothing saved yet)
 *   Edit         the file in a text field; Check has X's xkbcomp compile it and says what it
 *                doesn't take; Save checks first, then puts it into X's own folder
 *                (/usr/share/X11/xkb/symbols, where setxkbmap finds it) through slynx-roothelper,
 *                with root's password, and sets the keyboard again, so a layout in use changes
 *                at once */
#include "sys.h"
#include "xkb.h"
#include "input.h"
#include "xkbdlg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    SysDialog *d;
    char name[32];
    SxWidget *text;
} Edit;

/* the Save that waits for root's password: its window (NULL: closed meanwhile) and its name */
static Edit *SAVING;
static pid_t SAVE_PID;
static char SAVING_NAME[32];

static void edit_gone(SysDialog *d, void *data)
{
    (void) d;
    if (SAVING == data)
        SAVING = NULL;                  /* the answer comes anyway: then it only goes to the page */
    free(data);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

static void on_check(SxWidget *w, void *data)
{
    (void) w;
    Edit *e = sys_dialog_data(data);
    char msg[500];
    xkb_check(e->name, sx_textbox_get(e->text), msg, sizeof msg);
    sys_dialog_status(e->d, msg);
}

static void save_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    SAVE_PID = 0;
    char msg[500];
    if (code == 0) {
        /* the keyboard set again as it is: a layout in use takes the change at once */
        SxApp *a = sys_app();
        Input in;
        input_read(a->dpy, &in);
        input_apply_layout(a->dpy, &in);
        snprintf(msg, sizeof msg, _("%s saved in X's folder; if it's in use, it's on now."), SAVING_NAME);
        sys_status(msg);                /* the page says it: the window is done */
        if (SAVING) {
            Edit *e = SAVING;
            SAVING = NULL;
            sys_dialog_close(e->d);
        }
        sys_go("system/input");         /* the page lists it as it is now */
        return;
    }
    sys_root_said(code, out ? out : "", "", _("Not saved"), msg, sizeof msg);
    if (SAVING) {
        sys_dialog_status(SAVING->d, msg);
        SAVING = NULL;
    } else {
        sys_status(msg);
    }
}

static void on_save(SxWidget *w, void *data)
{
    (void) w;
    Edit *e = sys_dialog_data(data);
    char msg[500];
    if (SAVE_PID) {
        sys_dialog_status(e->d, _("Still saving the last one."));
        return;
    }
    const char *text = sx_textbox_get(e->text);
    if (!xkb_check(e->name, text, msg, sizeof msg)) {
        sys_dialog_status(e->d, msg);           /* not saved: X wouldn't take it */
        return;
    }
    /* into X's folder, the text on stdin (never on a command line) */
    const char *args[] = { "xkb-layout", "put", e->name, NULL };
    SAVING = e;
    snprintf(SAVING_NAME, sizeof SAVING_NAME, "%s", e->name);
    SAVE_PID = sys_root(args, text, save_done, NULL);
    if (SAVE_PID < 0) {
        SAVE_PID = 0;
        SAVING = NULL;
        sys_dialog_status(e->d, _("Couldn't ask for the root password."));
        return;
    }
    sys_dialog_status(e->d, _("Saving into X's folder … (root password needed)"));
}

/* the window, with text (taken: freed here) */
static void edit_open(const char *name, char *text)
{
    Edit *e = calloc(1, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    char title[96], about[1300];
    snprintf(title, sizeof title, _("Layout %s"), name);
    snprintf(about, sizeof about, _("/usr/share/X11/xkb/symbols/%s: XKB's own words. Check says whether X takes it; "
                                    "Save puts it into X's folder (root's password) and sets the keyboard again."), name);
    e->d = sys_dialog_new(title, about, 820, 720, edit_gone, e);
    if (!e->d) {
        free(e);
        free(text);
        return;
    }
    SysForm *f = sys_dialog_form(e->d);
    form_full_width(f);                 /* the text box as wide as the window, too */
    form_text(f, about);
    e->text = sx_textbox_new(form_window(f), text, 22);
    form_grow(f, e->text, 200);        /* down to the buttons, with the window; a bar to pull it */
    free(text);
    sys_dialog_button(e->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(e->d, _("Save"), SX_BUTTON_ACCENT, on_save);
    sys_dialog_button(e->d, _("Check"), SX_BUTTON_NORMAL, on_check);
    sys_dialog_asks(e->d, NULL);
    sys_dialog_ready(e->d);
}

void xkb_edit_open(const char *name)
{
    char *text = xkb_read(name);
    if (!text) {
        sys_status(_("That layout's file can't be read."));
        return;
    }
    edit_open(name, text);
}

/* ---- a new one ---- */
typedef struct {
    SysDialog *d;
    SxWidget *name, *base;
    XkbLayout *bases;
    int n;
    const char **names;
} New;

static void new_gone(SysDialog *d, void *data)
{
    (void) d;
    New *n = data;
    free(n->bases);
    free(n->names);
    free(n);
}

static void on_create(SxWidget *w, void *data)
{
    (void) w;
    New *n = sys_dialog_data(data);
    char name[64], msg[400];
    snprintf(name, sizeof name, "%s", sx_entry_get(n->name));
    int b = sx_dropdown_get(n->base);
    if (b < 0 || b >= n->n)
        return;
    char *text = xkb_new_text(name, n->bases[b].name, msg, sizeof msg);
    if (!text) {
        sys_dialog_status(n->d, msg);
        return;
    }
    sys_status(_("Change the keys you want, then Check and Save."));
    edit_open(name, text);              /* saved (into X's folder) only with Save */
    sys_dialog_close(n->d);
}

void xkb_new_open(void)
{
    New *n = calloc(1, sizeof *n);
    n->bases = calloc(XKB_MAX_LAYOUTS, sizeof *n->bases);
    int all = xkb_layouts(n->bases, XKB_MAX_LAYOUTS);
    n->names = calloc((size_t) all + 1, sizeof *n->names);
    int us = 0;
    for (int i = 0; i < all; i++) {
        n->names[i] = n->bases[i].desc;
        if (!strcmp(n->bases[i].name, "us"))
            us = i;
    }
    n->n = all;
    const char *about = N_("Your own layout starts with every key of another one; then you change the keys you want.");
    n->d = sys_dialog_new(_("New keyboard layout"), about, 560, 300, new_gone, n);
    if (!n->d) {
        new_gone(NULL, n);
        return;
    }
    SysForm *f = sys_dialog_form(n->d);
    SxWindow *win = form_window(f);
    form_text(f, about);
    n->name = sx_entry_new(win, "", _("small letters, digits, _ and - (e.g. us_mine)"));
    sx_entry_chars(n->name, 30);
    form_row(f, N_("Name"), n->name);
    n->base = sx_dropdown_new(win, n->names, all, us);
    form_row(f, N_("Starts as"), n->base);
    sys_dialog_button(n->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(n->d, _("Make it"), SX_BUTTON_ACCENT, on_create);
    sys_dialog_ready(n->d);
    sx_window_focus(win, n->name);
}
