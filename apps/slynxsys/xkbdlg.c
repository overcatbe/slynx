/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your own keyboard layouts, in windows of their own (from Desktop → Input → Keyboard):
 *
 *   New layout   a name and the layout it starts from: the file is made (~/.config/xkb/symbols),
 *                with a few lines that say how a key is changed, and opens to be edited
 *   Edit         the file in a text field; Check has X's xkbcomp compile it and says what it
 *                doesn't take; Save checks first, writes, and sets the keyboard again, so a
 *                layout in use changes at once */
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

static void edit_gone(SysDialog *d, void *data)
{
    (void) d;
    free(data);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_close(data);
}

static void on_check(SxWidget *w, void *data)
{
    (void) w;
    Edit *e = sys_dialog_data(data);
    char msg[500];
    xkb_check(e->name, sx_textbox_get(e->text), msg, sizeof msg);
    sys_dialog_status(e->d, msg);
}

static void on_save(SxWidget *w, void *data)
{
    (void) w;
    Edit *e = sys_dialog_data(data);
    char msg[500];
    if (!xkb_check(e->name, sx_textbox_get(e->text), msg, sizeof msg)) {
        sys_dialog_status(e->d, msg);           /* not saved: X wouldn't take it */
        return;
    }
    if (!xkb_write(e->name, sx_textbox_get(e->text))) {
        sys_dialog_status(e->d, _("Couldn't write the file."));
        return;
    }
    /* the keyboard set again as it is: a layout in use takes the change at once */
    SxApp *a = sys_app();
    Input in;
    input_read(a->dpy, &in);
    input_apply_layout(a->dpy, &in);
    char done[128];
    snprintf(done, sizeof done, _("%s saved; if it's in use, it's on now."), e->name);
    sys_status(done);                   /* the page says it: the window is done */
    sys_dialog_close(data);
}

void xkb_edit_open(const char *name)
{
    char *text = xkb_read(name);
    if (!text) {
        sys_status(_("That layout's file can't be read."));
        return;
    }
    Edit *e = calloc(1, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    char title[96], about[1300];
    snprintf(title, sizeof title, _("Layout %s"), name);
    const char *dir = xkb_user_dir(), *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    int tilde = hl && !strncmp(dir, home, hl) && dir[hl] == '/';   /* ~/.config/xkb: shorter */
    snprintf(about, sizeof about, _("%s%s/symbols/%s: XKB's own words. Check says whether X takes it; Save keeps "
                                    "it and sets the keyboard again."), tilde ? "~" : "", tilde ? dir + hl : dir, name);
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
    sys_dialog_ready(e->d);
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
    if (!xkb_create(name, n->bases[b].name, msg, sizeof msg)) {
        sys_dialog_status(n->d, msg);
        return;
    }
    sys_status(msg);
    sys_go("system/input");            /* the page lists it now */
    xkb_edit_open(name);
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
