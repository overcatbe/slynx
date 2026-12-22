/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The GTK bridge: the theme's colours for GTK 3 and GTK 4 programs.
 *
 * GTK themes paint with named colours (@theme_bg_color, Breeze's @theme_bg_color_breeze,
 * libadwaita's @window_bg_color …), and a name defined again in your own gtk.css wins over the
 * theme's. So we write a block of names into ~/.config/gtk-3.0/gtk.css and gtk-4.0/gtk.css,
 * between "slynx theme: start" and "slynx theme: end"; what else is in those files stays (millerX
 * keeps its highlight block there, for example; ours comes after it, so the theme wins).
 * The shapes stay the GTK theme's own (Breeze, Adwaita …, the theme's gtk-theme). Programs read it
 * when they start. Other desktops' sessions read the same files: it goes again at logout (theirs.c). */
#include "bridges.h"
#include <stdio.h>
#include <string.h>

static const char *START = "/* " BRIDGE_GTK_START " (slynxsys → Appearance writes this; change it there) */";
static const char *END = "/* " BRIDGE_GTK_END " */";

typedef struct {
    char bg[8], surface[8], sidebar[8], fg[8], dim[8], disabled[8];
    char accent[8], accent_text[8], border[8], focus[8], danger[8], ok[8], sel[8], sel_text[8];
} Colors;

static void colors(SxApp *a, Colors *c)
{
    SxTheme *t = &a->theme;
    sx_color_hex(&t->bg, c->bg), sx_color_hex(&t->surface, c->surface), sx_color_hex(&t->sidebar, c->sidebar);
    sx_color_hex(&t->fg, c->fg), sx_color_hex(&t->dim, c->dim), sx_color_hex(&t->disabled, c->disabled);
    sx_color_hex(&t->accent, c->accent), sx_color_hex(&t->accent_text, c->accent_text);
    sx_color_hex(&t->border, c->border), sx_color_hex(&t->focus, c->focus);
    sx_color_hex(&t->danger, c->danger), sx_color_hex(&t->ok, c->ok);
    sx_color_hex(&t->selection, c->sel), sx_color_hex(&t->selection_text, c->sel_text);
}

/* name → which of our colours; the same list serves GTK's own names, Breeze's and libadwaita's */
static const struct { const char *name; int role; } NAMES[] = {
#define BG 0
#define SURFACE 1
#define SIDEBAR 2
#define FG 3
#define DIM 4
#define DISABLED 5
#define ACCENT 6
#define ACCENT_TEXT 7
#define BORDER 8
#define FOCUS 9
#define DANGER 10
#define OK 11
    /* GTK's own (Adwaita and most themes) */
    { "theme_bg_color", BG }, { "theme_fg_color", FG }, { "theme_base_color", SURFACE },
    { "theme_text_color", FG }, { "theme_selected_bg_color", ACCENT }, { "theme_selected_fg_color", ACCENT_TEXT },
    { "theme_unfocused_bg_color", BG }, { "theme_unfocused_fg_color", FG }, { "theme_unfocused_base_color", SURFACE },
    { "theme_unfocused_text_color", FG }, { "theme_unfocused_selected_bg_color", ACCENT },
    { "theme_unfocused_selected_fg_color", ACCENT_TEXT }, { "insensitive_bg_color", BG },
    { "insensitive_fg_color", DISABLED }, { "insensitive_base_color", SURFACE }, { "borders", BORDER },
    { "unfocused_borders", BORDER }, { "error_color", DANGER }, { "success_color", OK },
    { "warning_color", ACCENT }, { "content_view_bg", SURFACE }, { "text_view_bg", SURFACE },
    { "link_color", ACCENT },
    /* Breeze */
    { "theme_bg_color_breeze", BG }, { "theme_fg_color_breeze", FG }, { "theme_base_color_breeze", SURFACE },
    { "theme_text_color_breeze", FG }, { "theme_selected_bg_color_breeze", ACCENT },
    { "theme_selected_fg_color_breeze", ACCENT_TEXT }, { "theme_hovering_selected_bg_color_breeze", ACCENT },
    { "theme_unfocused_bg_color_breeze", BG }, { "theme_unfocused_fg_color_breeze", FG },
    { "theme_unfocused_base_color_breeze", SURFACE }, { "theme_unfocused_text_color_breeze", FG },
    { "theme_unfocused_selected_bg_color_breeze", ACCENT }, { "theme_unfocused_selected_bg_color_alt_breeze", ACCENT },
    { "theme_unfocused_selected_fg_color_breeze", ACCENT_TEXT }, { "borders_breeze", BORDER },
    { "content_view_bg_breeze", SURFACE }, { "insensitive_bg_color_breeze", BG },
    { "insensitive_fg_color_breeze", DISABLED }, { "insensitive_base_color_breeze", SURFACE },
    { "insensitive_base_fg_color_breeze", DISABLED }, { "insensitive_borders_breeze", BORDER },
    { "insensitive_selected_bg_color_breeze", ACCENT }, { "insensitive_selected_fg_color_breeze", ACCENT_TEXT },
    { "insensitive_unfocused_bg_color_breeze", BG }, { "insensitive_unfocused_fg_color_breeze", DISABLED },
    { "theme_button_background_normal_breeze", SURFACE }, { "theme_button_background_backdrop_breeze", SURFACE },
    { "theme_button_background_insensitive_breeze", BG }, { "theme_button_foreground_normal_breeze", FG },
    { "theme_button_foreground_backdrop_breeze", FG }, { "theme_button_foreground_insensitive_breeze", DISABLED },
    { "theme_button_foreground_active_breeze", ACCENT_TEXT }, { "theme_button_decoration_focus_breeze", FOCUS },
    { "theme_button_decoration_focus_backdrop_breeze", FOCUS }, { "theme_button_decoration_hover_breeze", ACCENT },
    { "theme_button_decoration_hover_backdrop_breeze", ACCENT }, { "theme_titlebar_background_breeze", SURFACE },
    { "theme_titlebar_background_backdrop_breeze", BG }, { "theme_titlebar_background_light_breeze", SURFACE },
    { "theme_titlebar_foreground_breeze", FG }, { "theme_titlebar_foreground_backdrop_breeze", DIM },
    { "theme_titlebar_foreground_insensitive_breeze", DISABLED }, { "link_color_breeze", ACCENT },
    { "link_visited_color_breeze", FOCUS }, { "error_color_breeze", DANGER }, { "success_color_breeze", OK },
    { "theme_view_hover_decoration_color_breeze", ACCENT }, { "theme_view_active_decoration_color_breeze", ACCENT },
    /* libadwaita (GTK 4) */
    { "accent_color", ACCENT }, { "accent_bg_color", ACCENT }, { "accent_fg_color", ACCENT_TEXT },
    { "window_bg_color", BG }, { "window_fg_color", FG }, { "view_bg_color", SURFACE }, { "view_fg_color", FG },
    { "headerbar_bg_color", SIDEBAR }, { "headerbar_fg_color", FG }, { "headerbar_backdrop_color", BG },
    { "sidebar_bg_color", SIDEBAR }, { "sidebar_fg_color", FG }, { "card_bg_color", SURFACE },
    { "card_fg_color", FG }, { "popover_bg_color", SURFACE }, { "popover_fg_color", FG },
    { "dialog_bg_color", BG }, { "dialog_fg_color", FG }, { "destructive_bg_color", DANGER },
    { "destructive_color", DANGER }, { "success_bg_color", OK }, { "error_bg_color", DANGER },
};

static void body(SxApp *a, char *out, size_t n)
{
    Colors c;
    colors(a, &c);
    const char *role[] = { c.bg, c.surface, c.sidebar, c.fg, c.dim, c.disabled, c.accent, c.accent_text,
                           c.border, c.focus, c.danger, c.ok };
    size_t len = 0;
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0] && len < n; i++)
        len += (size_t) snprintf(out + len, n - len, "@define-color %s %s;\n", NAMES[i].name, role[NAMES[i].role]);
    /* what is selected: in lists, text, icon views (some themes paint it without the names) */
    if (len < n)
        snprintf(out + len, n - len,
                 "treeview.view:selected, .view:selected, flowboxchild:selected, list row:selected,\n"
                 "iconview:selected {\n"
                 "  background-color: %s;\n  background-image: none;\n  color: %s;\n}\n"
                 "selection {\n"                /* text: the browsers take theirs from here too, when they start */
                 "  background-color: %s;\n  background-image: none;\n  color: %s;\n}\n",
                 c.accent, c.accent_text, c.sel, c.sel_text);
}

int bridge_gtk(SxApp *a)
{
    char text[12000], path[1100];
    body(a, text, sizeof text);
    bridge_config_path("gtk-3.0/gtk.css", path, sizeof path);
    int ok3 = bridge_block(path, START, END, text);
    bridge_config_path("gtk-4.0/gtk.css", path, sizeof path);
    int ok4 = bridge_block(path, START, END, text);
    return ok3 && ok4;
}
