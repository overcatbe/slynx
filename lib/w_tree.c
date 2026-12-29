/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tree: a list of two levels you sort by dragging (slynxsys → slynxnav: "Your menu").
 *
 * At the top, items on their own (depth 0); after them groups (a category), each with its items
 * (depth 1), in order. Items on their own always stay above the first group.
 *
 *   drag an item       to another place, into a group, out of it to the top
 *   drag a group       moves with its items, between the other groups
 *   the ▸ / ▾ arrow    folds a group (← → too); groups start folded. While something is dragged,
 *                      a folded group held under it for half a second opens; let go on its
 *                      header, it goes in at the end
 *   Alt + ↑ / ↓        moves the chosen one, one place at a time
 *   Ctrl / Shift+click several marked; Delete, or sx_tree_remove_marked from the
 *                      page's menu, takes them all out: a group with its items
 *   right click, Menu  on_menu: the page shows what can be done there (sx_tree_menu_at)
 *
 * A group whose last item leaves goes away by itself. One made empty on purpose
 * (sx_tree_insert_group: "New category") stays until something has been in it.
 * Fixed rows (sx_tree_set_fixed) show what is always in the menu, above and below: dimmed, with a
 * lock, never moved, nothing goes above the top one.
 *
 * Something from another widget can be dropped in too: sx_tree_drop_hint while it is dragged
 * over (a line shows where it would go), sx_tree_drop_new when it's let go.
 * Every change by the mouse or the keys calls on_change.
 *
 * Sections (sx_tree_sections, slynxsys → slynxbar: "Left side", "Right side"): three levels.
 * Level 0 the sections themselves (sx_tree_add_section): fixed, never moved, removed or emptied
 * away; everything else lives in one. Level 1 items and groups (a bar's drawers,
 * sx_tree_add_drawer), in any order; level 2 a group's items. A group moves like an item, but
 * never into another group.
 *
 * Locked (sx_tree_locked, slynxsys → slynxnav: Tools and Session): nothing can be taken out (no
 * Delete), the groups stay, empty too, and stay where they are; an item with a home
 * (sx_tree_set_home: its group's data) goes only into that group, or out on its own.
 *
 * Nested (sx_tree_nested, slynxsys → slynxnav: "Your menu"): one level more, and any order. At the top items
 * and groups stand as you like (none has to be first); a group (depth 0) holds items and groups of its own
 * (depth 1, sx_tree_add_subgroup) in any order, those hold items (depth 2). Never deeper: a group with groups
 * in it stays at the top; one without can be dropped into another, one inside can be dragged out again. An
 * empty row at the end is always there to drop on. Alt + ↑ / ↓ moves a group among its neighbours only; an item
 * into an open group and out at its other end, past a folded one.
 *   Separators (sx_tree_add_rule, sx_tree_insert_rule): a line, moved and taken out like an item, no data.
 *   Kept items (sx_tree_set_keep): moved like the others, never taken out; a group taken out leaves them where
 *   it was. */
#include "slynx.h"
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *label;
    int group;                  /* 1: a group's header */
    int depth;                  /* 0 on its own or a group, 1 inside the group above it */
    int folded;                 /* a group: its items hidden */
    int keep_empty;             /* a group made empty on purpose: stays until something was in it */
    int marked;                 /* one of several chosen (Ctrl / Shift + click) */
    void *data;
    int fixed;                  /* a section (sections mode): never moved, removed or pruned */
    void *home;                 /* locked: the group (its data) the item may go into, NULL any */
    int keep;                   /* an item never taken out */
    int rule;                   /* a separator */
} Node;

enum { V_TOP = -2, V_BOTTOM = -3 };     /* the fixed rows in the visible list */

typedef struct {
    SxWidget base;
    Node *n;
    int count;
    int *vis;                   /* the rows shown: node indices, V_TOP / V_BOTTOM for the fixed ones */
    int n_vis;
    char *fixed_top, *fixed_bottom;
    int sel;                    /* a node, -1 none */
    int anchor;                 /* where a Shift+click range starts */
    int top;                    /* the first visible row shown (it scrolls) */
    int max_top;
    int rows_shown;
    /* a drag of our own */
    int press_node, press_y, dragging, press_arrow;
    /* where a drop would go now: before node `at` (count = at the end), at that depth; -1 none */
    int hint_at, hint_depth;
    char hint_label[128];
    /* a folded group held under a drag: it opens after a moment */
    int hover_group, hover_timer;
    int menu_row;               /* the node a right click was on (-1: elsewhere) */
    SxCallback on_menu;
    void *menu_data;
    int sections;               /* three levels: fixed sections, items and groups, a group's items */
    int locked;                 /* nothing taken out, groups stay and stay put, items only into their home */
    int nested;                 /* groups in groups, one level; any order at the top */
} Tree;

/* ---- the model ---- */
static int row_h(SxWidget *w)
{
    SxApp *a = w->win->app;
    return sx_font_height(a->font) + sx_space(a, SX_ROW) + sx_pt(a, 1.5);
}

static int first_group(Tree *t)
{
    for (int i = 0; i < t->count; i++)
        if (t->n[i].group)
            return i;
    return t->count;
}

static int group_end(Tree *t, int g)            /* the node after group g's last item (deeper ones) */
{
    int i = g + 1;
    while (i < t->count && t->n[i].depth > t->n[g].depth)
        i++;
    return i;
}

static int group_of(Tree *t, int i)             /* the group a node belongs to (or is), -1 none */
{
    if (i < 0 || i >= t->count)
        return -1;
    if (t->n[i].group)
        return i;
    for (int j = i - 1; j >= 0; j--)
        if (t->n[j].depth < t->n[i].depth)
            return t->n[j].group ? j : -1;
    return -1;
}

static void build_vis(Tree *t)
{
    t->vis = realloc(t->vis, (size_t) (t->count + 2) * sizeof *t->vis);
    t->n_vis = 0;
    if (t->fixed_top)
        t->vis[t->n_vis++] = V_TOP;
    for (int i = 0; i < t->count; i++) {
        t->vis[t->n_vis++] = i;
        if (t->n[i].group && t->n[i].folded)
            i = group_end(t, i) - 1;
    }
    if (t->fixed_bottom)
        t->vis[t->n_vis++] = V_BOTTOM;
}

static int vis_of(Tree *t, int node)            /* its visible row, -1 hidden */
{
    for (int v = 0; v < t->n_vis; v++)
        if (t->vis[v] == node)
            return v;
    return -1;
}

static void insert_nodes(Tree *t, int at, const Node *nodes, int k)
{
    t->n = realloc(t->n, (size_t) (t->count + k) * sizeof *t->n);
    memmove(&t->n[at + k], &t->n[at], (size_t) (t->count - at) * sizeof *t->n);
    memcpy(&t->n[at], nodes, (size_t) k * sizeof *nodes);
    t->count += k;
    build_vis(t);
}

static void take_nodes(Tree *t, int at, int k, Node *out)
{
    if (out)
        memcpy(out, &t->n[at], (size_t) k * sizeof *out);
    memmove(&t->n[at], &t->n[at + k], (size_t) (t->count - at - k) * sizeof *t->n);
    t->count -= k;
    build_vis(t);
}

static void remove_node(Tree *t, int i)
{
    free(t->n[i].label);
    take_nodes(t, i, 1, NULL);
    if (t->sel == i)
        t->sel = -1;
    else if (t->sel > i)
        t->sel--;
}

/* a group with its items, or an item; how many items went. A kept one stays: a group's go where it was */
static int remove_nodes(Tree *t, int row)
{
    int gone = 0, d = t->n[row].depth;
    if (t->n[row].keep)
        return 0;
    for (int i = t->n[row].group ? group_end(t, row) - 1 : row; i > row; i--) {
        if (t->n[i].keep) {
            t->n[i].depth = d;
            continue;
        }
        gone += !t->n[i].group;
        remove_node(t, i);
    }
    gone += !t->n[row].group;
    remove_node(t, row);
    return gone;
}

/* a group with something in it is a real one now; an empty one that isn't kept goes */
static void prune(Tree *t)
{
    if (t->locked)                              /* its groups stay, empty or not */
        return;
    for (int i = t->count - 1; i >= 0; i--) {  /* from the end: a group inside before its own */
        if (i >= t->count || !t->n[i].group || t->n[i].fixed)
            continue;
        if (group_end(t, i) > i + 1)
            t->n[i].keep_empty = 0;
        else if (!t->n[i].keep_empty)
            remove_nodes(t, i);
    }
}

static void unfold_for(Tree *t, int node)       /* the chosen one inside folded groups: open them */
{
    if (node < 0 || node >= t->count)
        return;
    int d = t->n[node].depth, changed = 0;
    for (int j = node - 1; j >= 0 && d > 0; j--)
        if (t->n[j].depth < d) {
            d = t->n[j].depth;
            if (t->n[j].group && t->n[j].folded) {
                t->n[j].folded = 0;
                changed = 1;
            }
        }
    if (changed)
        build_vis(t);
}

int sx_tree_add_group(SxWidget *w, const char *label, void *data)     /* folded, like the menu */
{
    Tree *t = (Tree *) w;
    Node nd = { strdup(label), 1, 0, 1, 0, 0, data, 0, NULL, 0, 0 };
    insert_nodes(t, t->count, &nd, 1);
    sx_widget_redraw(w);
    return t->count - 1;
}

/* ---- nested mode ---- */
void sx_tree_nested(SxWidget *w, int on)
{
    ((Tree *) w)->nested = on;
}

/* a group at the end of group `group` (a top one): folded, or open and kept while empty */
int sx_tree_add_subgroup(SxWidget *w, int group, const char *label, void *data, int keep_empty)
{
    Tree *t = (Tree *) w;
    if (group < 0 || group >= t->count || !t->n[group].group || t->n[group].depth)
        return -1;
    int at = group_end(t, group);
    Node nd = { strdup(label), 1, 1, !keep_empty, keep_empty, 0, data, 0, NULL, 0, 0 };
    insert_nodes(t, at, &nd, 1);
    if (t->sel >= at)
        t->sel++;
    t->n[group].keep_empty = 0;
    sx_widget_redraw(w);
    return at;
}

/* ---- sections mode ---- */
void sx_tree_sections(SxWidget *w, int on)
{
    ((Tree *) w)->sections = on;
}

/* a section at the end: open, fixed */
int sx_tree_add_section(SxWidget *w, const char *label, void *data)
{
    Tree *t = (Tree *) w;
    Node nd = { strdup(label), 1, 0, 0, 1, 0, data, 1, NULL, 0, 0 };
    insert_nodes(t, t->count, &nd, 1);
    sx_widget_redraw(w);
    return t->count - 1;
}

/* a group (a drawer) at the end of a section, open; kept while empty if made empty on purpose */
int sx_tree_add_drawer(SxWidget *w, int section, const char *label, void *data, int keep_empty)
{
    Tree *t = (Tree *) w;
    if (section < 0 || section >= t->count || !t->n[section].fixed)
        return -1;
    int at = group_end(t, section);
    Node nd = { strdup(label), 1, 1, 0, keep_empty, 0, data, 0, NULL, 0, 0 };
    insert_nodes(t, at, &nd, 1);
    if (t->sel >= at)
        t->sel++;
    sx_widget_redraw(w);
    return at;
}

int sx_tree_is_fixed(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    return row >= 0 && row < t->count && t->n[row].fixed;
}

int sx_tree_add_item(SxWidget *w, int group, const char *label, void *data)
{
    Tree *t = (Tree *) w;
    Node nd = { strdup(label), 0, group >= 0 ? t->n[group].depth + 1 : 0, 0, 0, 0, data, 0, NULL, 0, 0 };
    int at = group >= 0 ? group_end(t, group) : t->nested ? t->count : first_group(t);
    insert_nodes(t, at, &nd, 1);
    if (t->sel >= at)
        t->sel++;
    if (group >= 0)
        t->n[group].keep_empty = 0;
    sx_widget_redraw(w);
    return at;
}

/* a new group after group `after` (-1: at the end; nested: any row at the top), open and kept while empty */
int sx_tree_insert_group(SxWidget *w, int after, const char *label, void *data)
{
    Tree *t = (Tree *) w;
    int at = after >= 0 && after < t->count && (t->n[after].group || t->nested) ? group_end(t, after) : t->count;
    Node nd = { strdup(label), 1, 0, 0, 1, 0, data, 0, NULL, 0, 0 };
    insert_nodes(t, at, &nd, 1);
    if (t->sel >= at)
        t->sel++;
    sx_widget_redraw(w);
    return at;
}

/* a separator at `at`, as deep as depth says; its row */
static int rule_at(Tree *t, int at, int depth)
{
    Node nd = { .label = strdup(""), .depth = depth, .rule = 1 };
    insert_nodes(t, at, &nd, 1);
    if (t->sel >= at)
        t->sel++;
    sx_widget_redraw(&t->base);
    return at;
}

int sx_tree_add_rule(SxWidget *w, int group)            /* at the end of a group; -1: of everything */
{
    Tree *t = (Tree *) w;
    return group >= 0 ? rule_at(t, group_end(t, group), t->n[group].depth + 1) : rule_at(t, t->count, 0);
}

int sx_tree_insert_rule(SxWidget *w, int after)         /* under row `after` (a group: under all of it); -1: the end */
{
    Tree *t = (Tree *) w;
    if (after < 0 || after >= t->count)
        return rule_at(t, t->count, 0);
    return rule_at(t, group_end(t, after), t->n[after].depth);
}

int sx_tree_is_rule(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    return row >= 0 && row < t->count && t->n[row].rule;
}

void sx_tree_set_keep(SxWidget *w, int row, int on)
{
    Tree *t = (Tree *) w;
    if (row >= 0 && row < t->count && !t->n[row].group)
        t->n[row].keep = on;
}

int sx_tree_is_kept(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    return row >= 0 && row < t->count && t->n[row].keep;
}

void sx_tree_remove(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    if (row < 0 || row >= t->count || t->n[row].fixed || t->locked)     /* a section stays */
        return;
    remove_nodes(t, row);
    prune(t);
    sx_widget_redraw(w);
}

void sx_tree_clear(SxWidget *w)
{
    Tree *t = (Tree *) w;
    for (int i = 0; i < t->count; i++)
        free(t->n[i].label);
    free(t->n);
    t->n = NULL;
    t->count = 0;
    t->sel = -1;
    t->top = 0;
    build_vis(t);
    sx_widget_redraw(w);
}

static void unmark_all(Tree *t)
{
    for (int i = 0; i < t->count; i++)
        t->n[i].marked = 0;
}

static int n_marked(Tree *t)
{
    int n = 0;
    for (int i = 0; i < t->count; i++)
        n += t->n[i].marked;
    return n;
}

int sx_tree_marked_count(SxWidget *w)          /* those that can be taken out */
{
    Tree *t = (Tree *) w;
    int n = 0;
    for (int i = 0; i < t->count; i++)
        n += t->n[i].marked && !t->n[i].keep;
    return n;
}

/* the marked ones out (a group with its items); none marked: row (if it is one). Empty groups go. */
int sx_tree_remove_marked(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    int gone = 0, before = t->count, kept = 0;
    if (t->locked)
        return 0;
    if (!n_marked(t) && row >= 0 && row < t->count)
        t->n[row].marked = 1;
    for (int i = 0; i < t->count; i++)          /* a section stays, with what is in it */
        if (t->n[i].fixed)
            t->n[i].marked = 0;
    for (int i = 0; i < t->count; i++)
        kept |= t->n[i].marked && t->n[i].keep;
    for (int i = t->count - 1; i >= 0; i--)     /* from the end: a group's items before the group */
        if (i < t->count && t->n[i].marked)
            gone += remove_nodes(t, i);
    unmark_all(t);
    prune(t);
    if (!kept || t->count != before)            /* only kept ones: still chosen */
        t->sel = -1;
    sx_widget_redraw(w);
    return gone;
}

void sx_tree_set_fixed(SxWidget *w, const char *top, const char *bottom)
{
    Tree *t = (Tree *) w;
    free(t->fixed_top);
    free(t->fixed_bottom);
    t->fixed_top = top ? strdup(top) : NULL;
    t->fixed_bottom = bottom ? strdup(bottom) : NULL;
    build_vis(t);
    sx_widget_redraw(w);
}

int sx_tree_count(SxWidget *w) { return ((Tree *) w)->count; }
int sx_tree_is_group(SxWidget *w, int row) { return ((Tree *) w)->n[row].group; }
int sx_tree_depth(SxWidget *w, int row) { return ((Tree *) w)->n[row].depth; }
void *sx_tree_data(SxWidget *w, int row) { return ((Tree *) w)->n[row].data; }
const char *sx_tree_label(SxWidget *w, int row) { return ((Tree *) w)->n[row].label; }
int sx_tree_selected(SxWidget *w) { return ((Tree *) w)->sel; }
int sx_tree_menu_at(SxWidget *w) { return ((Tree *) w)->menu_row; }

int sx_tree_group_size(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    return t->n[row].group ? group_end(t, row) - row - 1 : 0;
}

void sx_tree_set_label(SxWidget *w, int row, const char *label)
{
    Tree *t = (Tree *) w;
    free(t->n[row].label);
    t->n[row].label = strdup(label);
    sx_widget_redraw(w);
}

int sx_tree_find(SxWidget *w, void *data)
{
    Tree *t = (Tree *) w;
    for (int i = 0; i < t->count; i++)
        if (!t->n[i].group && t->n[i].data == data)
            return i;
    return -1;
}

int sx_tree_find_group(SxWidget *w, const char *label)
{
    Tree *t = (Tree *) w;
    for (int i = 0; i < t->count; i++)
        if (t->n[i].group && !strcmp(t->n[i].label, label))
            return i;
    return -1;
}

void sx_tree_select(SxWidget *w, int row)
{
    Tree *t = (Tree *) w;
    t->sel = row;
    unfold_for(t, row);
    int v = row >= 0 ? vis_of(t, row) : -1;
    if (v >= 0 && t->rows_shown > 0) {          /* into view */
        if (v < t->top)
            t->top = v;
        else if (v >= t->top + t->rows_shown)
            t->top = v - t->rows_shown + 1;
    }
    sx_widget_redraw(w);
}

void sx_tree_on_menu(SxWidget *w, SxCallback cb, void *data)
{
    Tree *t = (Tree *) w;
    t->on_menu = cb;
    t->menu_data = data;
}

/* ---- where a drop goes ---- */
/* For an item: from the node under the pointer and which half of it, the place it goes (before
 * node *at) and its depth. For a group: always between groups (*at is a group's node or the end).
 * node -1: over the fixed top row (before everything); count: under everything. */
/* sections mode: an item goes into a section (level 1) or a group (level 2); a group only into a
 * section, never into another group */
static void place_sections(Tree *t, int node, int lower, int moving_group, int *at, int *depth)
{
    int deepest = moving_group ? 1 : 2;
    if (node < 0 || !t->count) {                /* above everything: the first section's first */
        *at = t->count ? 1 : 0;
        *depth = 1;
        return;
    }
    if (node >= t->count) {                     /* under everything: the last section's end */
        *at = t->count;
        *depth = 1;
        return;
    }
    Node *r = &t->n[node];
    if (r->fixed) {                             /* a section's header */
        if (lower || node == 0) {               /* into it, first (folded: at its end) */
            *at = r->folded ? group_end(t, node) : node + 1;
        } else {                                /* the upper half: the end of the section above */
            *at = node;
        }
        *depth = 1;
        return;
    }
    if (r->group) {                             /* a group's header (level 1) */
        if (lower && deepest >= 2) {            /* into it, first (folded: at its end) */
            *at = r->folded ? group_end(t, node) : node + 1;
            *depth = 2;
        } else {                                /* before it, or (a group carried) after it */
            *at = lower ? group_end(t, node) : node;
            *depth = 1;
        }
        return;
    }
    if (r->depth > deepest) {                   /* a group carried onto an item inside a group */
        int g = group_of(t, node);
        *at = lower ? group_end(t, g) : g;
        *depth = 1;
        return;
    }
    *at = lower ? node + 1 : node;
    *depth = r->depth;
}

static int top_of(Tree *t, int i)               /* the top group a node is in (or is), -1 none */
{
    for (int j = i; j >= 0; j--)
        if (t->n[j].depth == 0)
            return t->n[j].group ? j : -1;
    return -1;
}

static int has_groups(Tree *t, int g)           /* a group with groups in it */
{
    for (int i = g + 1; i < group_end(t, g); i++)
        if (t->n[i].group)
            return 1;
    return 0;
}

/* nested mode: an item goes anywhere down to depth 2; a group without groups down to depth 1, into
 * a top group; a group with groups only to the top */
static void place_nested(Tree *t, int node, int lower, int moving, int *at, int *depth)
{
    int isg = moving >= 0 && t->n[moving].group;
    int maxd = !isg ? 2 : has_groups(t, moving) ? 0 : 1;
    if (node < 0 || node >= t->count) {         /* over or under everything: on its own */
        *at = node < 0 ? 0 : t->count;
        *depth = 0;
        return;
    }
    Node *r = &t->n[node];
    if (r->group && r->depth == 0) {            /* a top group's header */
        if (lower && maxd >= 1) {               /* into it, first (folded: at its end) */
            *at = r->folded ? group_end(t, node) : node + 1;
            *depth = 1;
        } else if (lower) {                     /* a group with groups: after it */
            *at = group_end(t, node);
            *depth = 0;
        } else {                                /* before it */
            *at = node;
            *depth = 0;
        }
        return;
    }
    if (r->group) {                             /* a group inside a group */
        if (maxd == 0) {
            int g = top_of(t, node);
            *at = lower ? group_end(t, g) : g;
            *depth = 0;
        } else if (lower && maxd >= 2) {        /* an item: into it */
            *at = r->folded ? group_end(t, node) : node + 1;
            *depth = 2;
        } else {
            *at = lower ? group_end(t, node) : node;
            *depth = 1;
        }
        return;
    }
    if (r->depth == 0) {                        /* one on its own at the top */
        *at = lower ? node + 1 : node;
        *depth = 0;
        return;
    }
    if (maxd == 0) {                            /* a group with groups over one inside: after that group */
        *at = group_end(t, top_of(t, node));
        *depth = 0;
        return;
    }
    if (r->depth == 2 && maxd == 1) {           /* a group over an item inside a group inside */
        int g = group_of(t, node);
        *at = lower ? group_end(t, g) : g;
        *depth = 1;
        return;
    }
    *at = lower ? node + 1 : node;
    *depth = r->depth;
}

static void place_for(Tree *t, int node, int lower, int moving, int *at, int *depth)
{
    int moving_group = moving >= 0 && t->n[moving].group;
    if (t->nested) {
        place_nested(t, node, lower, moving, at, depth);
        return;
    }
    if (t->sections) {
        place_sections(t, node, lower, moving_group, at, depth);
        return;
    }
    int fg = first_group(t);
    if (node < 0) {                             /* the fixed top row: nothing goes above it */
        *at = moving_group ? fg : 0;
        *depth = 0;
        return;
    }
    if (moving_group) {
        if (node >= t->count) {
            *at = t->count;
        } else if (node < fg) {
            *at = fg;                           /* over the loose ones: the first group's place */
        } else {
            int g = group_of(t, node);
            if (g < 0)
                g = fg;
            *at = t->n[node].group && !lower ? g : group_end(t, g);
        }
        *depth = 0;
        return;
    }
    if (node >= t->count) {                     /* under everything: the last group's end */
        *at = t->count;
        *depth = fg < t->count ? 1 : 0;
        return;
    }
    Node *r = &t->n[node];
    if (r->group) {
        if (lower) {                            /* the header's lower half: in it, first, or */
            *at = r->folded ? group_end(t, node) : node + 1;   /* at the end of a folded one */
            *depth = 1;
        } else if (node == fg) {                /* above the first group: the last loose one */
            *at = node;
            *depth = 0;
        } else {                                /* above another group: the end of the one before */
            *at = node;
            *depth = 1;
        }
        return;
    }
    *at = lower ? node + 1 : node;
    *depth = r->depth;
}

/* move nodes [from, from+k) so they start before node `at` (in the nodes as they are now), the
 * first at depth `depth`; then empty groups go. Returns the new node of the first */
static int move_rows(Tree *t, int from, int k, int at, int depth)
{
    if (at > from && at <= from + k) {
        at = from;                              /* onto itself */
        if (t->n[from].group)
            depth = t->n[from].depth;           /* a group stays where it was */
    }
    if (k > 1024)
        return from;
    Node tmp[1024];
    take_nodes(t, from, k, tmp);
    if (at > from)
        at -= k;
    int delta = depth - tmp[0].depth;           /* a group: its items go along, as deep again */
    if (!tmp[0].group)
        tmp[0].depth = depth;
    else
        for (int i = 0; i < k; i++)
            tmp[i].depth += delta;
    insert_nodes(t, at, tmp, k);
    /* empty groups before it go: it moves up by as many */
    void *mark = tmp[0].label;
    prune(t);
    for (int i = 0; i < t->count; i++)
        if (t->n[i].label == mark)
            return i;
    return at;
}

/* locked: may node go before `at` at `depth`? On its own always; into a group only its home */
static int ok_for(Tree *t, int node, int at, int depth)
{
    if (!t->locked || depth == 0 || !t->n[node].home)
        return 1;
    for (int j = at - 1; j >= 0; j--)
        if (t->n[j].group && j != node)
            return t->n[j].data == t->n[node].home;
    return 0;
}

void sx_tree_locked(SxWidget *w, int on)
{
    ((Tree *) w)->locked = on;
}

void sx_tree_set_home(SxWidget *w, int row, void *group_data)
{
    Tree *t = (Tree *) w;
    if (row >= 0 && row < t->count)
        t->n[row].home = group_data;
}

/* ---- drawing ---- */
static void lock_icon(SxCanvas *c, SxApp *a, const XftColor *col, int x, int y)   /* a small padlock */
{
    double s = sx_pt(a, 7.5), lw = sx_stroke(s, 0.13);
    sx_rrect(c, col, x, y + s * 0.45, s, s * 0.55, sx_pt(a, 0.75));
    sx_line(c, col, x + s * 0.25, y + s * 0.45, x + s * 0.25, y + s * 0.15, lw);
    sx_line(c, col, x + s * 0.75, y + s * 0.45, x + s * 0.75, y + s * 0.15, lw);
    sx_line(c, col, x + s * 0.25, y + s * 0.15, x + s * 0.75, y + s * 0.15, lw);
}

static int arrow_w(SxApp *a)
{
    return 2 * sx_pt(a, 3) + sx_space(a, SX_TO_LABEL);
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Tree *t = (Tree *) w;
    SxApp *a = w->win->app;
    SxTheme *th = &a->theme;
    int pad = sx_space(a, SX_TO_LABEL), gap = sx_space(a, SX_ROW), rh = row_h(w);
    int indent = sx_pt(a, 16.5), bw = sx_pt(a, 2.25) > 2 ? sx_pt(a, 2.25) : 2;
    build_vis(t);
    XftColor frame;
    sx_color_mix(a, &th->bg, &th->fg, 3, &frame);
    sx_rrect(c, &frame, w->x, w->y, w->w, w->h, sx_line_px(a, th->radius));
    int inner_y = w->y + gap / 2, rows = (w->h - gap) / rh;
    if (rows < 1)
        rows = 1;
    t->rows_shown = rows;
    t->max_top = t->n_vis + !!t->nested - rows > 0 ? t->n_vis + !!t->nested - rows : 0;  /* nested: a free row at the end */
    if (t->top > t->max_top)
        t->top = t->max_top;
    if (t->top < 0)
        t->top = 0;
    int colw = w->w - 2 * pad;
    if (t->n_vis > rows) {                      /* where we are: a thin bar on the right */
        int track = rows * rh, bh = track * rows / t->n_vis, bt = track * t->top / t->n_vis;
        if (bh < sx_pt(a, 12))
            bh = sx_pt(a, 12);
        if (bt + bh > track)
            bt = track - bh;
        sx_rrect(c, &th->border, w->x + w->w - bw - sx_pt(a, 1.5), inner_y, bw, track, bw / 2);
        sx_rrect(c, &th->accent, w->x + w->w - bw - sx_pt(a, 1.5), inner_y + bt, bw, bh, bw / 2);
        colw -= bw + sx_pt(a, 4.5);
    }
    sx_canvas_clip(c, w->x, w->y, w->w, w->h);
    for (int r = 0; r < rows && t->top + r < t->n_vis; r++) {
        int v = t->vis[t->top + r], y = inner_y + r * rh, ty = y + (rh - sx_font_height(a->font)) / 2;
        char fit[300];
        if (v < 0) {                            /* a fixed row: dimmed, a lock in front */
            int x = w->x + pad;
            lock_icon(c, a, &th->dim, x, y + (rh - sx_pt(a, 7.5)) / 2);
            int tx = x + sx_pt(a, 7.5) + gap;
            sx_text_fit(a, a->font, v == V_TOP ? t->fixed_top : t->fixed_bottom, w->x + pad + colw - tx, fit,
                        sizeof fit);
            sx_text(c, a->font, &th->dim, tx, ty, fit);
            continue;
        }
        Node *nd = &t->n[v];
        int x = w->x + pad + nd->depth * indent;
        if (nd->group) {
            XftColor bar;
            sx_color_mix(a, &th->bg, &th->fg, 7, &bar);
            int bx = t->nested ? x : w->x + pad;
            sx_rrect(c, &bar, bx - gap / 2, y + sx_pt(a, 0.75), colw - (bx - w->x - pad) + gap, rh - sx_pt(a, 1.5),
                     sx_line_px(a, th->radius));
        }
        if (v == t->sel || nd->marked) {
            XftColor tint;
            sx_color_mix(a, &th->bg, &th->accent, w->focus ? 24 : 14, &tint);
            sx_rrect(c, &tint, x - gap / 2, y + sx_pt(a, 0.75), colw - (x - w->x - pad) + gap, rh - sx_pt(a, 1.5),
                     sx_line_px(a, th->radius));
        }
        int tx = x, cw = 0, size = nd->group ? group_end(t, v) - v - 1 : 0;
        if (nd->group && t->nested)             /* the items in it, the groups inside not counted */
            for (int i = v + 1; i < group_end(t, v); i++)
                size -= t->n[i].group || t->n[i].rule;
        if (nd->group) {                        /* ▾ open, ▸ folded */
            double k = sx_pt(a, 3), cx = x + k, cy = y + rh / 2.0, lw = sx_stroke(k, 0.375);
            if (nd->folded) {
                sx_line(c, &th->dim, cx - k / 2, cy - k, cx + k / 2, cy, lw);
                sx_line(c, &th->dim, cx + k / 2, cy, cx - k / 2, cy + k, lw);
            } else {
                sx_line(c, &th->dim, cx - k, cy - k / 2, cx, cy + k / 2, lw);
                sx_line(c, &th->dim, cx, cy + k / 2, cx + k, cy - k / 2, lw);
            }
            tx += arrow_w(a);
            char count[128];
            snprintf(count, sizeof count, "%s", size ? "" : _("empty: drag programs here"));
            if (size)
                snprintf(count, sizeof count, "%d", size);
            cw = sx_text_width(a, a->font_small, count) + gap;
            sx_text(c, a->font_small, &th->dim, w->x + pad + colw - cw + gap,
                    y + (rh - sx_font_height(a->font_small)) / 2, count);
        }
        if (nd->rule) {
            sx_fill(c, &th->dim, x, y + rh / 2, w->x + pad + colw - x, 1);
            continue;
        }
        XftFont *font = nd->group ? a->font_bold : a->font;
        sx_text_fit(a, font, nd->label, w->x + pad + colw - cw - tx, fit, sizeof fit);
        sx_text(c, font, &th->fg, tx, ty, fit);
    }
    /* where a drop would go: a line, and what is carried next to it */
    if (t->hint_at >= 0) {
        int v = t->hint_at < t->count ? vis_of(t, t->hint_at) : -1;
        if (v < 0)                              /* at the end (or a hidden node): above the bottom row */
            v = t->fixed_bottom ? t->n_vis - 1 : t->n_vis;
        int r = v - t->top;
        if (r < 0)
            r = 0;
        if (r > rows)
            r = rows;
        int y = inner_y + r * rh, x = w->x + pad + t->hint_depth * indent;
        sx_fill(c, &th->accent, x, y - sx_pt(a, 0.75), w->x + pad + colw - x, sx_pt(a, 1.5) > 1 ? sx_pt(a, 1.5) : 2);
        sx_circle(c, &th->accent, x, y, sx_pt(a, 2.25));
        if (t->hint_label[0]) {
            int lw = sx_text_width(a, a->font_small, t->hint_label) + 2 * gap;
            int ly = y - sx_font_height(a->font_small) - gap;
            if (ly < w->y)
                ly = y + gap;
            int lx = w->x + pad + colw - lw;
            sx_rrect(c, &th->accent, lx, ly, lw, sx_font_height(a->font_small) + gap / 2, sx_line_px(a, th->radius));
            sx_text(c, a->font_small, &th->accent_text, lx + gap, ly + gap / 4, t->hint_label);
        }
    }
    sx_canvas_unclip(c);
}

/* ---- the mouse ---- */
/* the visible row at y (inside the widget): its node, -1 the fixed top row, count under everything
 * (the fixed bottom row too); lower: in its lower half */
static int node_at(Tree *t, int y, int *lower)
{
    SxWidget *w = &t->base;
    int rh = row_h(w), gy = sx_space(w->win->app, SX_ROW) / 2;
    int v = (y - gy) / rh + t->top;
    if (y - gy < 0)
        v = t->top;
    if (lower)
        *lower = (y - gy) % rh >= rh / 2;
    if (v >= t->n_vis)
        return t->count;
    return t->vis[v] == V_TOP ? -1 : t->vis[v] == V_BOTTOM ? t->count : t->vis[v];
}

static void set_hint(Tree *t, int at, int depth, const char *label)
{
    if (t->hint_at == at && t->hint_depth == depth)
        return;
    t->hint_at = at;
    t->hint_depth = depth;
    snprintf(t->hint_label, sizeof t->hint_label, "%s", label ? label : "");
    sx_widget_redraw(&t->base);
}

static void autoscroll(Tree *t, int y)          /* dragged near the top or bottom edge: it scrolls */
{
    int rh = row_h(&t->base);
    if (y < rh / 2 && t->top > 0)
        t->top--;
    else if (y > t->base.h - rh / 2 && t->top < t->max_top)
        t->top++;
}

/* a folded group under a drag: open after half a second, if it's still the one */
static void hover_fired(SxApp *a, void *data)
{
    (void) a;
    Tree *t = data;
    t->hover_timer = 0;
    int g = t->hover_group;
    if (g >= 0 && g < t->count && t->n[g].group && t->n[g].folded && t->hint_at >= 0) {
        t->n[g].folded = 0;
        build_vis(t);
        sx_window_relayout(t->base.win);        /* more rows now: as tall as they need (as w_fold.c) */
        sx_widget_redraw(&t->base);
    }
}

static void hover(Tree *t, int node)
{
    int g = node >= 0 && node < t->count && t->n[node].group && t->n[node].folded ? node : -1;
    if (g == t->hover_group)
        return;
    t->hover_group = g;
    SxApp *a = t->base.win->app;
    if (t->hover_timer)
        sx_after_cancel(a, t->hover_timer);
    t->hover_timer = g >= 0 ? sx_after(a, 500, hover_fired, t) : 0;
}

static void hover_end(Tree *t)
{
    if (t->hover_timer)
        sx_after_cancel(t->base.win->app, t->hover_timer);
    t->hover_timer = 0;
    t->hover_group = -1;
}

static void press(SxWidget *w, int x, int y, int button)
{
    Tree *t = (Tree *) w;
    int n = node_at(t, y, NULL);
    int real = n >= 0 && n < t->count;
    t->dragging = 0;
    t->press_node = -1;
    t->press_arrow = 0;
    unsigned st = button == Button1 && real ? (sx_pointer_mods(w->win) & (ControlMask | ShiftMask)) : 0;
    if (st) {
        if (st & ShiftMask) {           /* a range of what shows, from the last click to here */
            int a = vis_of(t, t->anchor >= 0 && t->anchor < t->count ? t->anchor : n), b = vis_of(t, n);
            if (a > b) {
                int x2 = a;
                a = b, b = x2;
            }
            for (int v = a; v >= 0 && v <= b; v++)
                if (t->vis[v] >= 0)
                    t->n[t->vis[v]].marked = 1;
        } else {
            if (!n_marked(t) && t->sel >= 0 && t->sel != n)
                t->n[t->sel].marked = 1;    /* the one chosen before counts too */
            t->n[n].marked = !t->n[n].marked;
            t->anchor = n;
        }
        t->sel = n;
        sx_widget_redraw(w);
        return;
    }
    if (button == Button1 && real) {
        unmark_all(t);
        t->anchor = n;
        t->sel = n;
        t->press_node = n;
        t->press_y = y;
        SxApp *a = w->win->app;
        int ax = sx_space(a, SX_TO_LABEL) + t->n[n].depth * sx_pt(a, 16.5);
        t->press_arrow = t->n[n].group && x >= ax - sx_pt(a, 3) && x < ax + arrow_w(a);
    } else if (button == Button3) {
        t->menu_row = real ? n : -1;
        if (real && !t->n[n].marked)    /* outside what is marked: just this one */
            unmark_all(t);
        if (real)
            t->sel = n;
        sx_widget_redraw(w);
        if (t->on_menu)
            t->on_menu(w, t->menu_data);
        return;
    }
    sx_widget_redraw(w);
}

static void drag(SxWidget *w, int x, int y)
{
    (void) x;
    Tree *t = (Tree *) w;
    if (t->press_node < 0 || t->n[t->press_node].fixed)    /* a section stays where it is */
        return;
    if (t->locked && t->n[t->press_node].group)            /* locked: groups stay put */
        return;
    if (!t->dragging && abs(y - t->press_y) < sx_pt(w->win->app, 4.5))
        return;
    t->dragging = 1;
    autoscroll(t, y);
    int lower, n = node_at(t, y, &lower), at, depth;
    int group = t->n[t->press_node].group;
    place_for(t, n, lower, t->press_node, &at, &depth);
    if (!group)
        hover(t, n);
    if (!ok_for(t, t->press_node, at, depth)) {   /* locked: not into another's group */
        set_hint(t, -1, 0, NULL);
        return;
    }
    set_hint(t, at, depth, NULL);
}

static void release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    Tree *t = (Tree *) w;
    hover_end(t);
    if (t->dragging && t->hint_at >= 0 && t->press_node >= 0) {
        int from = t->press_node, k = t->n[from].group ? group_end(t, from) - from : 1;
        t->sel = move_rows(t, from, k, t->hint_at, t->hint_depth);
        unfold_for(t, t->sel);
        sx_widget_changed(w);
    } else if (!t->dragging && t->press_arrow && t->press_node >= 0) {
        t->n[t->press_node].folded = !t->n[t->press_node].folded;    /* a click on the arrow */
        build_vis(t);
        sx_window_relayout(w->win);             /* taller or shorter now */
    }
    t->dragging = 0;
    t->press_node = -1;
    set_hint(t, -1, 0, NULL);
    sx_widget_redraw(w);
}

static int scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Tree *t = (Tree *) w;
    if ((dir < 0 && t->top <= 0) || (dir > 0 && t->top >= t->max_top))
        return 0;
    t->top += 3 * dir;
    sx_widget_redraw(w);
    return 1;
}

/* ---- the keys: ↑ ↓ choose, ← → fold / open, Alt + ↑ ↓ move, Menu / Shift+F10 the menu ---- */
static int vis_node(Tree *t, int v)             /* the node of visible row v, -1 a fixed one or none */
{
    return v >= 0 && v < t->n_vis && t->vis[v] >= 0 ? t->vis[v] : -1;
}

static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text;
    Tree *t = (Tree *) w;
    if (ks == XK_Menu || (ks == XK_F10 && (state & ShiftMask))) {
        t->menu_row = t->sel;
        if (t->on_menu)
            t->on_menu(w, t->menu_data);
        return 1;
    }
    if (ks == XK_Delete && t->locked)
        return 1;                               /* locked: nothing taken out */
    if (ks == XK_Delete && (t->sel >= 0 || n_marked(t))) {
        int before = t->count;
        sx_tree_remove_marked(w, t->sel);
        if (t->count != before)
            sx_widget_changed(w);
        return 1;
    }
    if ((ks == XK_Left || ks == XK_Right) && t->sel >= 0) {
        int g = group_of(t, t->sel);
        if (g >= 0 && (ks == XK_Left) != t->n[g].folded) {
            t->n[g].folded = ks == XK_Left;
            if (t->n[g].folded)
                t->sel = g;                     /* its item went out of sight: the header */
            build_vis(t);
            sx_window_relayout(w->win);
            sx_widget_redraw(w);
        }
        return 1;
    }
    if (ks != XK_Up && ks != XK_Down)
        return 0;
    build_vis(t);
    if (!t->count)
        return 1;
    int down = ks == XK_Down, v = t->sel >= 0 ? vis_of(t, t->sel) : -1;
    if (!(state & Mod1Mask) || t->sel < 0) {    /* the next shown one that isn't fixed */
        int nv = v < 0 ? 0 : v + (down ? 1 : -1);
        while (nv >= 0 && nv < t->n_vis && vis_node(t, nv) < 0)
            nv += down ? 1 : -1;
        if (vis_node(t, nv) >= 0)
            sx_tree_select(w, vis_node(t, nv));
        return 1;
    }
    int from = t->sel, at, depth;
    if (t->sections) {                          /* a section stays; an item or a group: one place on */
        if (t->n[from].fixed)
            return 1;
        int k = t->n[from].group ? group_end(t, from) - from : 1;
        int nb = down ? (from + k < t->count ? from + k : -1) : vis_node(t, v - 1);
        if (nb < 0)
            return 1;
        if (!down && t->n[nb].depth > t->n[from].depth && t->n[from].group)
            nb = group_of(t, nb);               /* a group going up passes a whole group above */
        place_for(t, nb, down, from, &at, &depth);
        if (down && t->n[nb].group && !t->n[nb].fixed && t->n[nb].folded && !t->n[from].group)
            at = nb + 1;                        /* Alt+↓ onto a folded group: its first */
        sx_tree_select(w, move_rows(t, from, k, at, depth));
        sx_widget_changed(w);
        return 1;
    }
    if (t->locked && t->n[from].group)
        return 1;                               /* locked: groups stay put */
    if (t->nested && t->n[from].group) {        /* a group: past the next one beside it, never into it */
        int d = t->n[from].depth, k = group_end(t, from) - from, nb = -1;
        if (down) {
            if (from + k < t->count && t->n[from + k].depth == d)
                nb = from + k;
            if (nb < 0)
                return 1;
            at = group_end(t, nb);
        } else {
            for (int j = from - 1; j >= 0 && t->n[j].depth >= d; j--)
                if (t->n[j].depth == d) {
                    nb = j;
                    break;
                }
            if (nb < 0)
                return 1;
            at = nb;
        }
        sx_tree_select(w, move_rows(t, from, k, at, d));
    } else if (t->nested) {                     /* an item: one place; out of a group before past what follows it */
        int d = t->n[from].depth, nb = vis_node(t, v + (down ? 1 : -1));
        at = from, depth = d;
        if (nb < 0) {
            if (!d)
                return 1;
            depth = d - 1;                      /* the last of all, in a group: out of it */
        } else if (down) {
            if (t->n[nb].depth < d)
                depth = d - 1;
            else if (t->n[nb].group && !t->n[nb].folded)
                at = nb + 1, depth = d + 1;
            else
                at = group_end(t, nb);
        } else if (t->n[nb].depth > d) {        /* an open group ends above: its last */
            depth = d + 1;
        } else {
            at = nb, depth = t->n[nb].depth;
        }
        sx_tree_select(w, move_rows(t, from, 1, at, depth));
    } else if (t->n[from].group) {                     /* a group: past the next group, or before the one above */
        int k = group_end(t, from) - from;
        if (down) {
            if (from + k >= t->count)
                return 1;
            at = group_end(t, from + k);
        } else {
            int g = group_of(t, from - 1);
            if (g < 0)
                return 1;
            at = g;
        }
        sx_tree_select(w, move_rows(t, from, k, at, 0));
    } else {
        /* an item: one place, as a drop on the row shown next to it would put it. Down: after it
         * (the last of a group goes on as the next group's first). Up: before it (a group's first
         * goes on as the last of the group above, or the last on its own at the top) */
        int nb = vis_node(t, v + (down ? 1 : -1));
        if (nb < 0)
            return 1;
        place_for(t, nb, down, from, &at, &depth);
        if (down && t->n[nb].group && t->n[nb].folded)
            at = nb + 1;                        /* Alt+↓ onto a folded group: its first, not its end */
        if (!ok_for(t, from, at, depth))
            return 1;                           /* locked: not into another's group */
        sx_tree_select(w, move_rows(t, from, 1, at, depth));
    }
    sx_widget_changed(w);
    return 1;
}

static void size(SxWidget *w, int *width, int *height)
{
    Tree *t = (Tree *) w;
    SxApp *a = w->win->app;
    build_vis(t);
    *width = sx_pt(a, 180);
    *height = (t->n_vis + !!t->nested > 0 ? t->n_vis + !!t->nested : 1) * row_h(w) + sx_space(a, SX_ROW);   /* all its rows */
}

static void destroy(SxWidget *w)
{
    Tree *t = (Tree *) w;
    hover_end(t);
    sx_tree_clear(w);
    free(t->vis);
    free(t->fixed_top);
    free(t->fixed_bottom);
}

static const SxClass TREE = { .name = "tree", .paint = paint, .size = size, .press = press, .drag = drag,
                              .release = release, .key = key, .destroy = destroy, .scroll = scroll, .swipe = 1 };

SxWidget *sx_tree_new(SxWindow *win)
{
    Tree *t = calloc(1, sizeof *t);
    t->base.cls = &TREE;
    t->base.visible = t->base.focusable = 1;
    t->sel = t->press_node = t->hint_at = t->menu_row = t->hover_group = t->anchor = -1;
    sx_window_add(win, &t->base);
    return &t->base;
}

/* ---- a drop from another widget (wx, wy: in the window) ---- */
static int inside_at(Tree *t, int wx, int wy, int *ty)
{
    SxWidget *w = &t->base;
    *ty = wy - w->y;
    return w->visible && wx >= w->x && wx < w->x + w->w && wy >= w->y && wy < w->y + w->h;
}

int sx_tree_drop_hint(SxWidget *w, int wx, int wy, const char *label)
{
    Tree *t = (Tree *) w;
    int y;
    if (!inside_at(t, wx, wy, &y)) {
        hover_end(t);
        set_hint(t, -1, 0, NULL);
        return 0;
    }
    autoscroll(t, y);
    int lower, n = node_at(t, y, &lower), at, depth;
    place_for(t, n, lower, -1, &at, &depth);
    hover(t, n);
    set_hint(t, at, depth, label);
    return 1;
}

int sx_tree_drop_new(SxWidget *w, int wx, int wy, const char *label, void *data)
{
    Tree *t = (Tree *) w;
    int y, ok = inside_at(t, wx, wy, &y);
    hover_end(t);
    set_hint(t, -1, 0, NULL);
    if (!ok)
        return -1;
    int lower, n = node_at(t, y, &lower), at, depth;
    place_for(t, n, lower, -1, &at, &depth);
    Node nd = { strdup(label), 0, depth, 0, 0, 0, data, 0, NULL, 0, 0 };
    insert_nodes(t, at, &nd, 1);
    prune(t);                                   /* the group it went into is a real one now */
    t->sel = sx_tree_find(w, data);
    unfold_for(t, t->sel);
    sx_widget_changed(w);
    sx_widget_redraw(w);
    return t->sel;
}

/* move an item that is already in the tree to where (wx, wy) points; its new row, -1 not there */
int sx_tree_drop_move(SxWidget *w, int row, int wx, int wy)
{
    Tree *t = (Tree *) w;
    int y, ok = inside_at(t, wx, wy, &y);
    hover_end(t);
    set_hint(t, -1, 0, NULL);
    if (!ok || row < 0 || row >= t->count || t->n[row].group)
        return -1;
    int lower, n = node_at(t, y, &lower), at, depth;
    place_for(t, n, lower, row, &at, &depth);
    t->sel = move_rows(t, row, 1, at, depth);
    unfold_for(t, t->sel);
    sx_widget_changed(w);
    sx_widget_redraw(w);
    return t->sel;
}
