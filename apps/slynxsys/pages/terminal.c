/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Terminal: slynxterm's font, colours and what the mouse does.
 *
 *   font-mono                 the terminal's font (the same one as on the Fonts page)
 *   terminal-background       #rrggbb, or $background: the theme's (Theme colours sets both so)
 *   terminal-foreground       #rrggbb, or $foreground
 *   terminal-opacity          the background, 10 … 100 percent
 *   terminal-copy-on-select   on / off: selecting copies to the clipboard too
 *   terminal-right-click      menu / paste (then Shift + right click opens the menu)
 *
 * Every control is bound to its variable (bind.c). Apply writes the theme; every open slynxterm
 * takes it over at once, keeping its columns and rows. */
#include "../sys.h"

static SysForm *FORM;

/* Theme colours: the terminal follows the theme's window colours (another theme, it follows too);
 * picking one by hand afterwards makes that one your own again */
static void on_theme_colours(SxWidget *w, void *data)
{
    (void) data;
    sx_theme_set(w->win->app, "terminal-background", "$background");
    sx_theme_set(w->win->app, "terminal-foreground", "$foreground");
    form_theme_refresh(FORM);
    form_changed(FORM);
}

static void build(SysForm *f)
{
    FORM = f;
    form_theme_font(f, N_("Font"), "font-mono");
    form_heading(f, N_("Colours"));
    form_theme_color(f, N_("Background"), "terminal-background");
    form_theme_color(f, N_("Text"), "terminal-foreground");
    SxWidget *tc = sx_button_new(form_window(f), _("Theme colours"), SX_BUTTON_NORMAL);
    sx_widget_on_change(tc, on_theme_colours, NULL);
    form_row(f, NULL, tc);
    form_theme_slider(f, N_("Opacity"), "terminal-opacity", 10, 100, N_("%"));
    form_column(f, 1);                  /* the look left, the mouse right */
    form_heading(f, N_("Mouse"));
    form_setting_check(f, N_("Copy on select"), "term", "copy-on-select", 0);
    static const char *const RC[] = { "menu", "paste" },
                             *const RC_NAMES[] = { N_("Menu"), N_("Paste") };
    form_setting_choice(f, N_("Right click"), "term", "right-click", RC, RC_NAMES, 2, "menu");
    form_heading(f, N_("Title"));
    form_setting_check(f, N_("Show the program that runs (ssh user@host, mc, tmux)"), "term", "title-program", 1);
}

const SysPage page_terminal = {
    .area = N_("Desktop"), .name = N_("Terminal"), .id = "desktop/terminal",
    .words = "terminal slynxterm console shell font colours colors background foreground monospace "
             "transparent transparency opacity clipboard copy paste right click title ssh session program",
    .about = "slynxterm's font, colours, what the mouse does and what the title shows.",

    .build = build, .load = form_theme_load, .apply = form_theme_apply,
};
