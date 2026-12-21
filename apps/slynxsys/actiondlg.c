/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs → millerSX → Actions: New action… and Edit open this window (as tooldlg.c does for tools):
 * the name in the menu, which files (patterns, commas between), the command (%f the files, %p
 * their folder), whether a terminal shows it. Delete asks by a second click. */
#include "sys.h"
#include "actiondlg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    SysDialog *d;
    FileAction a;                       /* its id (none: a new one) */
    int is_new, armed;
    SxWidget *name, *files, *command, *terminal;
    void (*done)(void);
} Win;
static Win *W;                          /* one at a time */

static void finish(const char *said)
{
    void (*done)(void) = W->done;
    sys_dialog_close(W->d);
    sys_status(said);
    if (done)
        done();
}

static void on_save(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (!W)
        return;
    FileAction a = W->a;
    snprintf(a.name, sizeof a.name, "%s", sx_entry_get(W->name));
    snprintf(a.files, sizeof a.files, "%s", sx_entry_get(W->files));
    snprintf(a.command, sizeof a.command, "%s", sx_entry_get(W->command));
    if (strlen(sx_entry_get(W->files)) >= sizeof a.files) {     /* never cut: a cut one would run */
        sys_dialog_status(W->d, _("The file patterns are too long."));
        return;
    }
    if (strlen(sx_entry_get(W->command)) >= sizeof a.command) {
        sys_dialog_status(W->d, _("The command is too long."));
        return;
    }
    a.terminal = sx_check_get(W->terminal);
    if (!*a.name) {
        sys_dialog_status(W->d, _("The action needs a name."));
        return;
    }
    if (!*a.command) {
        sys_dialog_status(W->d, _("The action needs a command."));
        return;
    }
    if (!action_save(&a)) {
        sys_dialog_status(W->d, _("Couldn't write the action's file."));
        return;
    }
    char s[300];
    snprintf(s, sizeof s, W->is_new ? _("\"%s\" is a new action now.") : _("\"%s\" is saved."), a.name);
    finish(s);
}

static void on_delete(SxWidget *w, void *data)
{
    (void) data;
    if (!W)
        return;
    if (!W->armed) {
        W->armed = 1;
        sx_button_set_text(w, _("Really delete?"));
        sys_dialog_status(W->d, _("Click again to delete this action (its file goes)."));
        return;
    }
    if (!action_delete(&W->a)) {
        sys_dialog_status(W->d, _("Couldn't delete the action."));
        return;
    }
    char s[300];
    snprintf(s, sizeof s, _("\"%s\" is deleted."), W->a.name);
    finish(s);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

static void gone(SysDialog *d, void *data)
{
    (void) d;
    if (W == data)
        W = NULL;
    free(data);
}

void action_window_open(const FileAction *a, void (*done)(void))
{
    if (W) {
        sys_dialog_raise(W->d);
        return;
    }
    Win *w = calloc(1, sizeof *w);
    if (!w)
        return;
    w->is_new = a == NULL;
    if (a)
        w->a = *a;
    w->done = done;
    w->d = sys_dialog_new(a ? N_("Edit action") : N_("New action"),
                          a ? a->name : _("A command of yours in millerSX's right-click menu, for the files you pick."),
                          640, 420, gone, w);
    if (!w->d) {
        free(w);
        return;
    }
    W = w;
    SysForm *f = sys_dialog_form(w->d);
    SxWindow *win = form_window(f);
    w->name = sx_entry_new(win, a ? a->name : "", "");
    sx_entry_chars(w->name, 40);
    form_row(f, N_("Name"), w->name);
    w->files = sx_entry_new(win, a ? a->files : "", "");
    sx_entry_chars(w->files, 40);
    form_row(f, N_("For files"), w->files);
    w->command = sx_entry_new(win, a ? a->command : "", "");
    sx_entry_chars(w->command, 40);
    form_row(f, N_("Command"), w->command);
    /* xgettext:no-c-format */
    form_text(f, N_("%f: the chosen files, %p: their folder"));
    w->terminal = sx_check_new(win, _("Run in a terminal"), a && a->terminal);
    form_wide(f, w->terminal);
    if (a)
        sys_dialog_button(w->d, _("Delete"), SX_BUTTON_DANGER, on_delete);
    sys_dialog_button(w->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(w->d, a ? _("Save") : _("Create"), SX_BUTTON_ACCENT, on_save);
    sys_dialog_ready(w->d);
    sys_dialog_asks(w->d, NULL);
    sx_window_focus(win, w->name);
}
