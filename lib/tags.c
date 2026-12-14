/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your tags (slynxmail's, and the contact book's: a contact's tags are its groups). Nobody else's:
 * there are none until you make one. ~/.config/slynx/tags, a line each, in your order:
 *
 *   key <tab> #rrggbb <tab> name [<tab> a name it had before …]
 *
 * key: what a mail carries on the server (an IMAP keyword: letters, digits, - and _ only, made from
 * the name when it is made, never changed after, so a renamed tag keeps its mails). A contact keeps
 * the tag's NAME (vCard CATEGORIES, so an export reads well); the names it had before still find it,
 * and the card says the new one when it's saved next. Saved: every slynx program hears it
 * ("tags", as a program's settings).
 *
 * A deleted tag stays as a line starting with "!" (retired): slynxmail takes its key off every mail
 * it sees, and no new tag ever gets that key again (its old mails would show it). */
#include "slynx.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <X11/Xatom.h>

static void tags_path(char *out, size_t n)
{
    sx_config_path("slynx/tags", out, n);
}

/* the live ones (retired 0), or the retired ones (1) */
static int tags_read(SxTag *out, int max, int retired)
{
    char p[1024], line[2048];
    tags_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    int n = 0;
    while (f && n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!*line || *line == '#' || (*line == '!') != retired)
            continue;
        if (retired)
            memmove(line, line + 1, strlen(line));
        char *fld[3 + SX_TAG_AKA];
        int nf = 0;
        for (char *s = line; nf < 3 + SX_TAG_AKA;) {
            fld[nf++] = s;
            char *t = strchr(s, '\t');
            if (!t)
                break;
            *t = 0;
            s = t + 1;
        }
        if (nf < 3 || !*fld[0] || !*fld[2])
            continue;
        SxTag *t = &out[n];
        memset(t, 0, sizeof *t);
        snprintf(t->key, sizeof t->key, "%s", fld[0]);
        snprintf(t->colour, sizeof t->colour, "%s", fld[1][0] == '#' && strlen(fld[1]) == 7 ? fld[1] : "#808080");
        snprintf(t->name, sizeof t->name, "%s", fld[2]);
        for (int k = 3; k < nf && t->n_aka < SX_TAG_AKA; k++)
            if (*fld[k])
                snprintf(t->aka[t->n_aka++], sizeof t->aka[0], "%s", fld[k]);
        n++;
    }
    if (f)
        fclose(f);
    return n;
}

int sx_tags(SxTag *out, int max)
{
    return tags_read(out, max, 0);
}

int sx_tags_retired(SxTag *out, int max)
{
    return tags_read(out, max, 1);
}

static void tab_free(char *s)               /* no tabs or line ends inside a field */
{
    for (; *s; s++)
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
}

static void put_line(FILE *f, const char *mark, SxTag c)
{
    tab_free(c.name);
    fprintf(f, "%s%s\t%s\t%s", mark, c.key, c.colour, c.name);
    for (int k = 0; k < c.n_aka; k++) {
        tab_free(c.aka[k]);
        if (strcasecmp(c.aka[k], c.name))
            fprintf(f, "\t%s", c.aka[k]);
    }
    fputc('\n', f);
}

int sx_tags_save(SxApp *app, const SxTag *t, int n, const SxTag *gone, int ng)
{
    static SxTag old[256];                  /* the ones retired before stay retired */
    int no = sx_tags_retired(old, 256);
    char p[1024], tmp[1100];
    tags_path(p, sizeof p);
    sx_mkdirs_for(p, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fputs("# your tags (slynxmail, contacts): key, colour, name, names it had before; ! deleted\n", f);
    for (int i = 0; i < n; i++)
        put_line(f, "", t[i]);
    for (int i = 0; i < no; i++)
        put_line(f, "!", old[i]);
    for (int i = 0; i < ng; i++)
        if (!sx_tag_keyed(old, no, gone[i].key))
            put_line(f, "!", gone[i]);
    int ok = fclose(f) == 0;
    if (!ok || rename(tmp, p) != 0) {
        remove(tmp);
        return 0;
    }
    if (app) {                              /* every slynx program hears it, as settings */
        XChangeProperty(app->dpy, app->root, XInternAtom(app->dpy, "_SLYNX_SETTINGS", False), XA_STRING, 8,
                        PropModeReplace, (const unsigned char *) "tags", 4);
        XFlush(app->dpy);
    }
    return 1;
}

/* a name (or a name it had) → its tag, case as you like; NULL none */
const SxTag *sx_tag_named(const SxTag *t, int n, const char *name)
{
    for (int i = 0; i < n; i++) {
        if (!strcasecmp(t[i].name, name))
            return &t[i];
        for (int k = 0; k < t[i].n_aka; k++)
            if (!strcasecmp(t[i].aka[k], name))
                return &t[i];
    }
    return NULL;
}

const SxTag *sx_tag_keyed(const SxTag *t, int n, const char *key)
{
    for (int i = 0; i < n; i++)
        if (!strcasecmp(t[i].key, key))
            return &t[i];
    return NULL;
}

/* the i-th tag's colour: the theme's accent turned round the colour wheel (as slynxcal's lists) */
void sx_tag_colour(SxApp *app, int i, char out[8])
{
    static const double HUE[] = { 0, 140, 30, 210, 280, 90, 330, 180, 50, 240 };
    char acc[8] = "#3584e4";
    if (app) {
        const XRenderColor *c = &app->theme.accent.color;
        snprintf(acc, sizeof acc, "#%02x%02x%02x", c->red >> 8, c->green >> 8, c->blue >> 8);
    }
    double h0 = 0;
    sx_color_hue(acc, &h0);
    double h = h0 + HUE[i % 10];
    while (h >= 360)
        h -= 360;
    if (!sx_color_at_hue(acc, h, out))
        snprintf(out, 8, "%s", acc);
}

/* a new tag (not saved): its key from the name (letters and digits, lower case; taken: a number
 * after it), its colour the next one round the wheel. 0: no name, or the name is taken */
int sx_tag_make(SxApp *app, const SxTag *t, int n, const char *name, SxTag *out)
{
    char nm[96];
    snprintf(nm, sizeof nm, "%s", name ? name : "");
    tab_free(nm);
    char *s = nm;
    while (*s == ' ')
        s++;
    for (size_t l = strlen(s); l && s[l - 1] == ' ';)
        s[--l] = 0;
    if (!*s || sx_tag_named(t, n, s))
        return 0;
    char base[37] = "";                     /* a key: 36 at most, room for a number after it */
    size_t k = 0;
    for (const char *c = s; *c && k + 1 < sizeof base; c++)
        if (isalnum((unsigned char) *c))
            base[k++] = (char) tolower((unsigned char) *c);
        else if ((*c == '-' || *c == '_') && k)
            base[k++] = *c;
    base[k] = 0;
    if (!*base)                             /* only other letters (Greek …): a plain one */
        snprintf(base, sizeof base, "tag");
    static SxTag old[256];                  /* never a deleted one's key: its mails would show it */
    int no = sx_tags_retired(old, 256);
    memset(out, 0, sizeof *out);
    snprintf(out->key, sizeof out->key, "%s", base);
    for (int i = 2; sx_tag_keyed(t, n, out->key) || sx_tag_keyed(old, no, out->key); i++)
        snprintf(out->key, sizeof out->key, "%s%d", base, i);
    snprintf(out->name, sizeof out->name, "%s", s);
    sx_tag_colour(app, n, out->colour);
    return 1;
}
