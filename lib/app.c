/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The connection to X, the theme, the scale, the input method and the event loop. */
#define _GNU_SOURCE                    /* program_invocation_short_name */
#include <errno.h>
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#include <unistd.h>
#include <limits.h>
#include <dirent.h>
#include <X11/Xresource.h>
#include <X11/XKBlib.h>
#include <locale.h>
#include <signal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <time.h>

void sx_theme_load(SxApp *app);                     /* theme.c */
void sx_window_event(SxWindow *w, XEvent *ev);      /* window.c */
void sx_entries_locks_changed(SxApp *app);          /* w_input.c */
static int XKB_EVENT = -1;                          /* XKB's events: their type */
void sx_window_flush(SxWindow *w);
void sx_window_destroy(SxWindow *w);

/* The scale on Auto. The sizes in slynx are for an ordinary monitor, 96 DPI, at 1; the DPI of the main monitor
 * against that is the scale, for everything: letters, icons, gaps, columns. A laptop's panel is closer to the eye:
 * 125 is ordinary there (as KDE has it). In quarters, rounded down, 1 to 3. A desktop that sets Xft.dpi has
 * decided already: that. Your own Scale (slynxsys) wins over both. */
#define DPI_MONITOR 96.0
#define DPI_PANEL 125.0
static double DPI_SCALE = 1;

static int built_in(SxApp *app, const XRRMonitorInfo *m)
{
    int in = 0;
    char *name = XGetAtomName(app->dpy, m->name);
    if (name) {
        in = !strncmp(name, "eDP", 3) || !strncmp(name, "LVDS", 4) || !strncmp(name, "DSI", 3);
        XFree(name);
    }
    Atom type = XInternAtom(app->dpy, "ConnectorType", True), panel = XInternAtom(app->dpy, "Panel", True);
    for (int i = 0; !in && type && panel && i < m->noutput; i++) {      /* a driver that names it DP-1 */
        Atom t;
        int format;
        unsigned long n, after;
        unsigned char *v = NULL;
        if (XRRGetOutputProperty(app->dpy, m->outputs[i], type, 0, 1, False, False, XA_ATOM, &t, &format, &n, &after,
                                 &v) == Success && v && t == XA_ATOM && format == 32 && n == 1)
            in = *(Atom *) v == panel;
        if (v)
            XFree(v);
    }
    return in;
}

/* some monitors give their aspect ratio as their size (160 x 90 mm), or centimetres as millimetres (53 x 30): then
 * it's unknown. Only a built-in panel is really smaller than 200 mm (8") along the diagonal */
static int real_mm(int w, int h, int panel)
{
    return w > 0 && h > 0 && !(w == 160 && (h == 90 || h == 100)) && !(w == 16 && (h == 9 || h == 10)) &&
           (panel || hypot(w, h) >= 200);
}

void sx_dpi_read(SxApp *app)
{
    int ev, er, n = 0, k = 0;
    XRRMonitorInfo *m = XRRQueryExtension(app->dpy, &ev, &er) ? XRRGetMonitors(app->dpy, app->root, True, &n) : NULL;
    DPI_SCALE = 1;
    for (int i = 0; m && i < n; i++)
        if (m[i].primary)
            k = i;
    int panel = m && n > 0 && built_in(app, &m[k]);
    if (m && n > 0 && real_mm(m[k].mwidth, m[k].mheight, panel)) {     /* along the diagonal: turned is the same */
        double dpi = hypot(m[k].width, m[k].height) * 25.4 / hypot(m[k].mwidth, m[k].mheight);
        double s = floor(dpi / (panel ? DPI_PANEL : DPI_MONITOR) * 4) / 4;
        DPI_SCALE = s < 1 ? 1 : s > 3 ? 3 : s;
    }
    if (m)
        XRRFreeMonitors(m);
}

static double auto_scale(Display *dpy)
{
    double scale = DPI_SCALE;
    char *rms = XResourceManagerString(dpy);
    if (!rms)
        return scale;
    XrmInitialize();
    XrmDatabase db = XrmGetStringDatabase(rms);
    char *type;
    XrmValue v;
    if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &v) && v.addr) {
        double dpi = atof(v.addr);
        if (dpi > 0)
            scale = dpi / 96;
    }
    XrmDestroyDatabase(db);
    return scale;
}

/* pixels on this screen for one pt: the normal font's size there, against the one the sizes are drawn for */
static double per_pt(const SxApp *app)
{
    return app->em > 0 ? app->em / SX_PT_FONT : app->scale * 96 / 72;
}

int sx_pt(SxApp *app, double pt)
{
    if (fabs(pt) <= 0.75)               /* a hairline stays one */
        return sx_pt_fixed(app, pt);
    return (int) lround(pt * per_pt(app));
}

double sx_to_pt(SxApp *app, double px)
{
    return px / per_pt(app);
}

int sx_pt_fixed(SxApp *app, double pt)
{
    return (int) lround(pt * app->scale * 96 / 72);
}

int sx_line_px(SxApp *app, int px)
{
    return (int) lround(px * app->scale);
}

double sx_stroke(double size, double part)
{
    return fmax(1, size * part);
}

int sx_space(SxApp *app, int which)
{
    static const struct { char vertical; double times; } S[] = {
        [SX_ROW] = { 1, 1 }, [SX_TO_LABEL] = { 0, 1 }, [SX_INSIDE] = { 0, 1.5 }, [SX_BETWEEN] = { 0, 2 },
        [SX_SECTION] = { 1, 10.0 / 3 }, [SX_EDGE] = { 0, 3 }, [SX_COLUMNS] = { 0, 6 } };
    double pt = S[which].vertical ? app->theme.spacing : app->theme.padding;
    return (int) lround(pt * S[which].times * per_pt(app));     /* rounded once, on the screen's pixels */
}

/* A font as the theme says: at the scale, and drawn the way font-antialias / font-hinting /
 * font-subpixel say. Those go into the name itself, so they win over fontconfig's system rules
 * (Slackware's /etc/fonts says "antialias" for everything, for example). */
void sx_font_name(SxApp *app, const char *spec, char *out, size_t n)
{
    static const char *const HINT[] = { "none", "slight", "medium", "full" };
    static const char *const RGBA[] = { "none", "rgb", "bgr", "vrgb", "vbgr" };
    int hint = 1, rgba = 0;
    const char *v = sx_theme_get("font-hinting");
    for (int i = 0; v && i < 4; i++)
        if (!strcasecmp(v, HINT[i]))
            hint = i;
    v = sx_theme_get("font-subpixel");
    for (int i = 0; v && i < 5; i++)
        if (!strcasecmp(v, RGBA[i]))
            rgba = i;
    v = sx_theme_get("font-antialias");
    int aa = !v || strcasecmp(v, "off") != 0;
    static const int RGBA_FC[] = { 5, 1, 2, 3, 4 };    /* FC_RGBA_NONE, _RGB, _BGR, _VRGB, _VBGR */
    snprintf(out, n, "%s:dpi=%g:antialias=%s:hinting=%s:hintstyle=%d:rgba=%d", spec, 96 * app->scale,
             aa ? "true" : "false", hint ? "true" : "false", hint, RGBA_FC[rgba]);
}

void sx_font_spec(SxApp *app, const char *spec, char *out, size_t n)
{
    static const char KEY[] = ":pixelsize=";
    const char *p = strstr(spec, KEY);
    if (!p || sx_theme_bool("font-px-exact", 0)) {
        snprintf(out, n, "%s", spec);
        return;
    }
    char *end;
    double px = strtod(p + sizeof KEY - 1, &end);
    snprintf(out, n, "%.*s%s%d%s", (int) (p - spec), spec, KEY, (int) lround(px * app->scale), end);
}

XftFont *sx_font_open(SxApp *app, const char *spec)
{
    char name[640], sized[400];
    sx_font_spec(app, spec, sized, sizeof sized);
    sx_font_name(app, sized, name, sizeof name);
    return XftFontOpenName(app->dpy, app->screen, name);
}

static XftFont *open_font(SxApp *app, const char *spec)
{
    XftFont *f = sx_font_open(app, spec);
    if (!f)                         /* fontconfig always finds *something*, but just in case */
        f = XftFontOpenName(app->dpy, app->screen, "sans-serif");
    return f;
}

/* what moves the layout besides the fonts: the gaps, the borders, the corners */
static void layout_sizes(SxApp *app, int out[4])
{
    out[0] = sx_space(app, SX_COLUMNS), out[1] = sx_space(app, SX_SECTION);
    out[2] = app->theme.border_width, out[3] = app->theme.radius;
}

/* the scale and the fonts, from the theme as it is now */
void sx_app_apply_theme(SxApp *app)
{
    app->theme_serial++;
    app->scale = app->theme.scale > 0 ? app->theme.scale : auto_scale(app->dpy);
    /* the fonts again only when they (or the scale) changed: a colour needs no new fonts, and
     * opening three is what made dragging the colour wheel slow */
    static char was[5][256];
    char drawn[256];                    /* how fonts are drawn: also a reason to open them again */
    snprintf(drawn, sizeof drawn, "%d|%s|%s|%s|%s", sx_theme_bool("font-px-exact", 0), sx_theme_get("font-antialias") ? sx_theme_get("font-antialias") : "",
             sx_theme_get("font-hinting") ? sx_theme_get("font-hinting") : "",
             sx_theme_get("font-subpixel") ? sx_theme_get("font-subpixel") : "",
             sx_theme_get("font-fallback") ? sx_theme_get("font-fallback") : "");
    static double was_scale;
    static int was_sizes[4] = { -1, -1, -1, -1 };
    SxTheme *t = &app->theme;
    const char *mono = sx_theme_get("font-mono");
    int fonts_same = app->font && was_scale == app->scale && !strcmp(was[0], t->font) &&
                     !strcmp(was[1], t->font_heading) && !strcmp(was[2], t->font_small) && !strcmp(was[3], drawn) &&
                     !strcmp(was[4], mono ? mono : "");
    if (!fonts_same)
        app->fonts_serial++;            /* programs with fonts of their own (slynxterm …) open them again */
    snprintf(was[0], sizeof was[0], "%s", app->theme.font);
    snprintf(was[1], sizeof was[1], "%s", app->theme.font_heading);
    snprintf(was[2], sizeof was[2], "%s", app->theme.font_small);
    snprintf(was[3], sizeof was[3], "%s", drawn);
    snprintf(was[4], sizeof was[4], "%s", mono ? mono : "");
    was_scale = app->scale;
    if (fonts_same) {
        int sizes[4], same;
        layout_sizes(app, sizes);
        same = !memcmp(sizes, was_sizes, sizeof sizes);
        memcpy(was_sizes, sizes, sizeof sizes);
        for (int i = 0; i < app->n_windows; i++) {
            if (!same)
                sx_window_relayout(app->windows[i]);   /* padding, spacing … changed */
            sx_window_redraw(app->windows[i]);
        }
        return;
    }
    if (app->font) {
        XftFontClose(app->dpy, app->font);
        XftFontClose(app->dpy, app->font_heading);
        XftFontClose(app->dpy, app->font_small);
        XftFontClose(app->dpy, app->font_bold);
        sx_text_fonts_changed(app->dpy);    /* what was remembered was for the old fonts */
    }
    /* "size=" fonts grow with the dpi we hand fontconfig, "pixelsize=" ones by sx_font_spec */
    app->font = open_font(app, app->theme.font);
    if (FcPatternGetDouble(app->font->pattern, FC_PIXEL_SIZE, 0, &app->em) != FcResultMatch || app->em <= 0)
        app->em = SX_PT_FONT * app->scale * 96 / 72;
    layout_sizes(app, was_sizes);
    app->font_heading = open_font(app, app->theme.font_heading);
    app->font_small = open_font(app, app->theme.font_small);
    char bold[300];
    snprintf(bold, sizeof bold, "%s:weight=bold", app->theme.font);
    app->font_bold = open_font(app, bold);
    for (int i = 0; i < app->n_windows; i++) {
        sx_window_relayout(app->windows[i]);
        sx_window_redraw(app->windows[i]);
    }
}

/* ---- see-through windows ---- */
int sx_argb_visual(SxApp *app)
{
    if (app->argb_visual)
        return 1;
    XVisualInfo tpl = { .screen = app->screen, .depth = 32, .class = TrueColor }, *vi;
    int n = 0;
    vi = XGetVisualInfo(app->dpy, VisualScreenMask | VisualDepthMask | VisualClassMask, &tpl, &n);
    for (int i = 0; i < n && !app->argb_visual; i++) {
        XRenderPictFormat *f = XRenderFindVisualFormat(app->dpy, vi[i].visual);
        if (f && f->type == PictTypeDirect && f->direct.alphaMask) {
            app->argb_visual = vi[i].visual;
            app->argb_format = f;
            app->argb_cmap = XCreateColormap(app->dpy, app->root, vi[i].visual, AllocNone);
        }
    }
    if (vi)
        XFree(vi);
    return app->argb_visual != NULL;
}

int sx_use_argb(SxApp *app)
{
    app->argb_windows = sx_argb_visual(app);
    return app->argb_windows;
}

/* the 32-bit visual is A R G B, 8 bits each (the only one X servers offer) */
unsigned long sx_argb_pixel(const XftColor *c)
{
    return (unsigned long) (c->color.alpha >> 8) << 24 | (unsigned long) (c->color.red >> 8) << 16 |
           (unsigned long) (c->color.green >> 8) << 8 | (unsigned long) (c->color.blue >> 8);
}

/* X's errors: Xlib's own answer is to end the program. Most come from a window that went away
 * between asking and answering (a title asked of a window that just closed): nothing to die of.
 * Said in the log (once per kind) and carried on. Programs that want them (slynx-wm) set their own. */
static int x_error(Display *d, XErrorEvent *e)
{
    static unsigned char said[256][8];
    unsigned code = e->error_code, op = e->request_code;
    if (!said[code & 255][op & 7]) {
        said[code & 255][op & 7] = 1;
        char text[128] = "";
        XGetErrorText(d, e->error_code, text, sizeof text);
        fprintf(stderr, "%s: X error %s (request %u) about 0x%lx; carrying on\n",
                program_invocation_short_name, text, op, e->resourceid);
    }
    return 0;
}

/* The language (slynxsys → Appearance → Language), ~/.config/slynx/language: lang = system | en | de …
 * Only the locale's characters and its messages: numbers keep their dot (LC_NUMERIC stays C), or the
 * settings files would get "1,5" and read it back as 1. */
static char LANG_CHOSEN[32];

/* "Greek, Greece (el_GR.UTF-8)" or "el_GR.UTF-8": the code; "" for the system's (or nonsense) */
void sx_locale_chosen(char *out, size_t n)
{
    const char *v = sx_setting_get("language", "locale");
    out[0] = 0;
    if (!v || !*v || !strcmp(v, "system"))
        return;
    const char *o = strrchr(v, '('), *c = o ? strchr(o, ')') : NULL;
    char code[64];
    if (o && c && c > o + 1)
        snprintf(code, sizeof code, "%.*s", (int) (c - o - 1), o + 1);
    else
        snprintf(code, sizeof code, "%s", v);
    for (const char *p = code; *p; p++)     /* a locale's name: letters, digits, _ . @ - */
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' ||
              *p == '.' || *p == '@' || *p == '-'))
            return;
    snprintf(out, n, "%s", code);
}

/* a language's main country: its file serves the countries without one (de_AT: de_DE, es_MX: es_ES, en_AU: en_GB) */
static const char *const MAIN[][2] = { { "de", "de_DE" }, { "el", "el_GR" }, { "es", "es_ES" }, { "en", "en_GB" } };
#define N_MAIN (int) (sizeof MAIN / sizeof MAIN[0])

const char *sx_language_file(const char *code)
{
    for (int i = 0; code && i < N_MAIN; i++)
        if (!strcmp(code, MAIN[i][0]))
            return MAIN[i][1];
    return code;
}

void sx_language_chain(const char *code, char *out, size_t n)
{
    int own = !strcmp(code, "en_US");
    for (int i = 0; i < N_MAIN; i++)
        own |= !strcmp(code, MAIN[i][1]);
    snprintf(out, n, "%s%s", code, own ? "" : ":en_GB");
}

/* the language slynx speaks: the one chosen, or (auto) the locale's if slynx has it, else English (UK) */
void sx_language_resolved(char *out, size_t n)
{
    const char *l = sx_setting_get("language", "lang");
    int ok = l && *l && strcmp(l, "system") && strcmp(l, "auto") && strlen(l) < 32;
    for (const char *c = l; ok && *c; c++)          /* de, de_AT, el, sr@latin, pirate-salty: nothing else */
        ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '_' || *c == '@' || *c == '-';
    if (ok) {
        char have[64][32];
        int nh = sx_languages(have, 64);
        for (int i = 0; i < nh; i++)
            if (!strcmp(have[i], sx_language_file(l))) {
                snprintf(out, n, "%s", have[i]);
                return;
            }
        snprintf(out, n, "en_GB");      /* chosen, but its file is gone */
        return;
    }
    char loc[64];
    sx_locale_chosen(loc, sizeof loc);
    if (!*loc) {
        const char *e = getenv("LC_ALL");
        if (!e || !*e)
            e = getenv("LANG");
        snprintf(loc, sizeof loc, "%s", e ? e : "");
    }
    char full[32], want[32];
    snprintf(full, sizeof full, "%.*s", (int) strcspn(loc, ".@"), loc);
    snprintf(want, sizeof want, "%.*s", (int) strcspn(loc, "_.@"), loc);
    char found[64][32];
    int nf = sx_languages(found, 64);
    snprintf(out, n, "en_GB");          /* slynx hasn't got it: English (UK) */
    for (int i = 0; i < nf; i++)
        if (*full && !strcmp(found[i], full)) {
            snprintf(out, n, "%s", full);
            return;
        }
    const char *file = sx_language_file(want);      /* another country's: the language's main one, else any of it */
    size_t wl = strlen(want);
    int have = 0;
    for (int i = 0; i < nf && *want; i++)
        if (!strcmp(found[i], file)) {
            snprintf(out, n, "%s", file);
            return;
        } else if (!have && !strncmp(found[i], want, wl) && found[i][wl] == '_') {
            snprintf(out, n, "%s", found[i]);
            have = 1;
        }
}

const char *sx_language(void)
{
    return LANG_CHOSEN[0] ? LANG_CHOSEN : NULL;
}

void sx_language_init(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    /* the keyboard's characters come in the locale's encoding (UTF-8 here); without this, X's
     * input method can't turn dead keys and compose into ä ö ü */
    setlocale(LC_CTYPE, "");
    setlocale(LC_MESSAGES, "");
    /* the one chosen, or the locale's if slynx speaks it, else English; LANGUAGE is always set, so
     * one inherited from a session that spoke LOLCAT can't stay behind */
    char resolved[32];
    sx_language_resolved(resolved, sizeof resolved);
    const char *l = resolved;
    {
        snprintf(LANG_CHOSEN, sizeof LANG_CHOSEN, "%s", l);
        /* gettext takes LANGUAGE before LANG, but not in the C locale, and glibc counts C.UTF-8 as
         * C too (millerX, rizitis #5): then the messages need a real locale. Programs started from
         * slynx get LANGUAGE too, so they speak the same language */
        char chain[80];
        sx_language_chain(LANG_CHOSEN, chain, sizeof chain);
        setenv("LANGUAGE", chain, 1);
        const char *m = setlocale(LC_MESSAGES, NULL);
        if (!m || !strcmp(m, "C") || !strcmp(m, "POSIX") || !strncasecmp(m, "C.", 2)) {
            static const char *const REAL[] = { "en_US.UTF-8", "en_GB.UTF-8", "C.UTF-8" };
            for (size_t i = 0; i < sizeof REAL / sizeof REAL[0] && !setlocale(LC_MESSAGES, REAL[i]); i++)
                ;
        }
    }
    /* the installed ones, and yours: a language slynx doesn't have installed, taken in slynxsys (each
     * file checked by msgfmt --check on the way in: its %s, %d … match the English ones) */
    char mo[PATH_MAX], user[PATH_MAX];
    sx_user_locale_dir(user, sizeof user);
    snprintf(mo, sizeof mo, "%s/%s/LC_MESSAGES/slynx.mo", SLYNX_LOCALEDIR, LANG_CHOSEN);
    int installed = access(mo, R_OK) == 0;
    if (!sx_fits(mo, "%s/%s/LC_MESSAGES/slynx.mo", user, LANG_CHOSEN))
        *mo = 0;                        /* too long: not there */
    bindtextdomain("slynx", !installed && access(mo, R_OK) == 0 ? user : SLYNX_LOCALEDIR);
    bind_textdomain_codeset("slynx", "UTF-8");
    textdomain("slynx");
}

/* the languages installed for slynx (de_DE, en_GB …, and the fun ones if they were installed): the folders of
 * SLYNX_LOCALEDIR that hold LC_MESSAGES/slynx.mo, sorted; how many. A "de" left over from 0.6.1 isn't one */
static int by_name(const void *a, const void *b)
{
    return strcmp((const char *) a, (const char *) b);
}

/* the language slynx speaks now, as a folder name: the one chosen in slynxsys (de_DE, pirate …), else
 * the system's (de_AT.UTF-8 → de_AT; the caller tries de after it); "" for English/C */
const char *sx_language_code(void)
{
    static char code[32];
    sx_language_init();
    if (*LANG_CHOSEN && strcmp(LANG_CHOSEN, "en_GB") && strcmp(LANG_CHOSEN, "en_US"))
        snprintf(code, sizeof code, "%s", LANG_CHOSEN);
    else if (*LANG_CHOSEN)
        code[0] = 0;
    else {
        const char *m = setlocale(LC_MESSAGES, NULL);
        snprintf(code, sizeof code, "%s", m ? m : "");
        code[strcspn(code, ".@")] = 0;
        if (!strcmp(code, "C") || !strcmp(code, "POSIX") || !strncmp(code, "en", 2))
            code[0] = 0;
    }
    return code;
}

const char *sx_tr(const char *text)
{
    return text && *text ? gettext(text) : (text ? text : "");
}

void sx_user_locale_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/locale", x);
    else
        snprintf(out, n, "%s/.local/share/slynx/locale", h ? h : "");
}

int sx_languages(char (*out)[32], int max)
{
    char user[PATH_MAX];
    sx_user_locale_dir(user, sizeof user);
    const char *dirs[2] = { SLYNX_LOCALEDIR, user };
    int n = 0;
    for (int k = 0; k < 2; k++) {       /* installed, then yours; each once */
        DIR *d = opendir(dirs[k]);
        struct dirent *e;
        while (d && n < max && (e = readdir(d))) {
            char mo[PATH_MAX];
            if (e->d_name[0] == '.' || strlen(e->d_name) >= 32 || sx_language_file(e->d_name) != e->d_name)
                continue;
            snprintf(mo, sizeof mo, "%s/%s/LC_MESSAGES/slynx.mo", dirs[k], e->d_name);
            int have = 0;
            for (int i = 0; i < n && !have; i++)
                have = !strcmp(out[i], e->d_name);
            if (!have && !access(mo, R_OK) && sx_fitsn(out[n], 32, "%s", e->d_name))
                n++;                            /* a language's name that doesn't fit: left out */
        }
        if (d)
            closedir(d);
    }
    qsort(out, (size_t) n, sizeof *out, by_name);
    return n;
}

SxApp *sx_open(void)
{
    sx_language_init();
    XSetLocaleModifiers("");
    /* a launcher that ignores SIGCHLD passes that on to what it starts; then we couldn't wait
     * for our own helpers (xrdb, xinput …) and every pclose would look like a failure */
    signal(SIGCHLD, SIG_DFL);
    sx_crash_log();                 /* a crash says where, in ~/.local/state/slynx/crash.log */

    XSetErrorHandler(x_error);
    SxApp *app = calloc(1, sizeof *app);
    app->dpy = XOpenDisplay(NULL);
    if (!app->dpy) {
        fprintf(stderr, "slynx: cannot open the display (is $DISPLAY set?)\n");
        free(app);
        return NULL;
    }
    app->screen = DefaultScreen(app->dpy);
    app->root = RootWindow(app->dpy, app->screen);
    XSelectInput(app->dpy, app->root, PropertyChangeMask);     /* to hear about a saved theme */
    app->visual = DefaultVisual(app->dpy, app->screen);
    app->cmap = DefaultColormap(app->dpy, app->screen);
    app->depth = DefaultDepth(app->dpy, app->screen);
    app->format = XRenderFindVisualFormat(app->dpy, app->visual);
    app->wm_delete = XInternAtom(app->dpy, "WM_DELETE_WINDOW", False);
    app->im = XOpenIM(app->dpy, NULL, NULL, NULL);
    app->n_watch = 0;
    sx_touch_init(app);             /* fingers vs. the mouse (touch.c); nothing changes for the mouse */
    /* Caps Lock and the other locks: an event when one goes on or off, nothing else (a password
     * field says "Caps Lock"; off comes with the key's release, which a field never sees) */
    int op, err, maj = XkbMajorVersion, min = XkbMinorVersion;
    if (XkbQueryExtension(app->dpy, &op, &XKB_EVENT, &err, &maj, &min))
        XkbSelectEventDetails(app->dpy, XkbUseCoreKbd, XkbStateNotify, XkbModifierLockMask, XkbModifierLockMask);
    else
        XKB_EVENT = -1;
    sx_theme_load(app);
    sx_app_apply_theme(app);
    return app;
}

void temperature_end(SxApp *app);        /* temperature.c */

void sx_close(SxApp *app)
{
    temperature_end(app);
    while (app->n_windows)
        sx_window_destroy(app->windows[0]);
    XftFontClose(app->dpy, app->font);
    XftFontClose(app->dpy, app->font_heading);
    XftFontClose(app->dpy, app->font_small);
    XftFontClose(app->dpy, app->font_bold);
    if (app->im)
        XCloseIM(app->im);
    XCloseDisplay(app->dpy);        /* frees the colours and everything else we had on the server */
    free(app);
}

/* One loop for all windows: take an event, hand it to its window, then draw what changed and
 * close what asked to be closed. */
int sx_watch(SxApp *app, int fd, void (*ready)(SxApp *app, void *data), void *data)
{
    for (int i = 0; i < app->n_watch; i++)
        if (app->watch[i].fd == fd) {
            app->watch[i].ready = ready, app->watch[i].data = data;
            return 1;
        }
    if (fd < 0 || app->n_watch >= (int) (sizeof app->watch / sizeof app->watch[0])) {
        fprintf(stderr, "slynx: no room to watch one more file (%d already)\n", app->n_watch);
        return 0;
    }
    app->watch[app->n_watch++] = (struct SxWatch) { fd, ready, data };
    return 1;
}

/* what select() said, while the watched ones are gone through. One that leaves takes its mark along: its number may
 * be a new one's at once, and that isn't to be read before it speaks */
static fd_set *READY;

void sx_unwatch(SxApp *app, int fd)
{
    if (READY && fd >= 0 && fd < FD_SETSIZE)
        FD_CLR(fd, READY);
    for (int i = 0; i < app->n_watch; i++)
        if (app->watch[i].fd == fd) {
            app->watch[i] = app->watch[--app->n_watch];
            return;
        }
}

/* ---- timers: do this in so many milliseconds (once) ---- */
#define MAX_TIMERS 32
static struct {
    long long when;                 /* monotonic, in ms */
    void (*cb)(SxApp *app, void *data);
    void *data;
    int id;
} TIMERS[MAX_TIMERS];
static int N_TIMERS, NEXT_ID = 1;

int sx_after(SxApp *app, int ms, void (*cb)(SxApp *app, void *data), void *data)
{
    (void) app;
    if (N_TIMERS == MAX_TIMERS)
        return 0;
    TIMERS[N_TIMERS++] = (typeof(TIMERS[0])) { sx_now_ms() + ms, cb, data, NEXT_ID };
    return NEXT_ID++;
}

void sx_after_cancel(SxApp *app, int id)
{
    (void) app;
    for (int i = 0; i < N_TIMERS; i++)
        if (TIMERS[i].id == id) {
            TIMERS[i] = TIMERS[--N_TIMERS];
            return;
        }
}

/* the ones whose time has come; each runs once (it may set a new one) */
static void run_timers(SxApp *app)
{
    long long now = sx_now_ms();
    for (int i = 0; i < N_TIMERS;) {
        if (TIMERS[i].when > now) {
            i++;
            continue;
        }
        typeof(TIMERS[0]) t = TIMERS[i];
        TIMERS[i] = TIMERS[--N_TIMERS];
        t.cb(app, t.data);
        for (int k = 0; k < app->n_windows; k++)
            sx_window_flush(app->windows[k]);
    }
}

/* the windows that were told to close go now; 1: there was one */
static int close_windows(SxApp *app)
{
    int any = 0;
    for (int i = app->n_windows - 1; i >= 0; i--)
        if (i < app->n_windows && app->windows[i]->closing) {
            sx_window_destroy(app->windows[i]);
            any = 1;
        }
    return any;
}

/* Wait until X has something for us, the watched file is readable (a terminal's output), or a
 * timer is due. */
static int wait_for_x(SxApp *app)
{
    for (;;) {
        if (app->quit)
            return 0;
        run_timers(app);
        if (XPending(app->dpy))
            return 1;
        if (close_windows(app))         /* closed by a timer or a watched fd: not only at the next mouse move */
            continue;
        if ((!app->n_windows && !app->stay) || app->quit)
            return 0;
        if (!app->n_watch && !N_TIMERS)
            return 1;               /* nothing else to wait for: XNextEvent waits */
        fd_set rd;
        FD_ZERO(&rd);
        int xfd = ConnectionNumber(app->dpy), top = xfd;
        FD_SET(xfd, &rd);
        for (int i = 0; i < app->n_watch; i++) {
            FD_SET(app->watch[i].fd, &rd);
            if (app->watch[i].fd > top)
                top = app->watch[i].fd;
        }
        struct timeval tv, *wait = NULL;
        if (N_TIMERS) {
            long long first = TIMERS[0].when;
            for (int i = 1; i < N_TIMERS; i++)
                if (TIMERS[i].when < first)
                    first = TIMERS[i].when;
            long long ms = first - sx_now_ms();
            if (ms < 0)
                ms = 0;
            tv = (struct timeval) { (time_t) (ms / 1000), (suseconds_t) (ms % 1000 * 1000) };
            wait = &tv;
        }
        if (select(top + 1, &rd, NULL, NULL, wait) < 0)
            continue;
        int any = 0;
        fd_set *outer = READY;          /* (a callback may wait in here itself) */
        READY = &rd;
        for (int i = 0; i < app->n_watch; i++)
            if (FD_ISSET(app->watch[i].fd, &rd) && app->watch[i].ready) {
                FD_CLR(app->watch[i].fd, &rd);
                app->watch[i].ready(app, app->watch[i].data);
                any = 1;
            }
        READY = outer;
        if (any)
            for (int i = 0; i < app->n_windows; i++)
                sx_window_flush(app->windows[i]);
    }
}

void sx_main(SxApp *app)
{
    while ((app->n_windows || app->stay) && !app->quit) {
        if (!wait_for_x(app))
            break;
        XEvent ev;
        XNextEvent(app->dpy, &ev);
        if (sx_touch_event(app, &ev))       /* a finger went down, moved or came up (touch.c) */
            continue;
        if (XFilterEvent(&ev, None))        /* the input method's own business (a dead key …) */
            continue;
        if (sx_touch_mark(app, &ev))        /* this pointer event: from a finger? (sx_finger) */
            continue;
        if (sx_clip_event(app, &ev)) {      /* someone pastes what we copied, or our paste came */
            /* a paste that came changed a field: shown now, not at the next mouse move */
            if (!XPending(app->dpy))
                for (int i = 0; i < app->n_windows; i++)
                    sx_window_flush(app->windows[i]);
            continue;
        }
        char prog[64];
        if (sx_settings_event(app, &ev, prog, sizeof prog)) {   /* a program's settings were saved */
            if (!strcmp(prog, "touch")) {   /* touch mode on or off: every program's sizes (theme.c) */
                sx_theme_reload(app);
                if (app->on_theme)
                    app->on_theme(app, app->theme_data);
            }
            if (!strcmp(prog, "timezone")) {    /* the computer's zone (slynxsys): the C library reads it only once */
                const char *own = getenv("TZ");
                if (!own) {
                    setenv("TZ", "UTC", 1);
                    tzset();
                    unsetenv("TZ");
                    tzset();
                }
            }
            if (app->on_settings)
                app->on_settings(app, prog, app->settings_data);
            if (!strcmp(prog, "terminal"))  /* the terminal theme: code views may draw in it (w_code.c) */
                for (int i = 0; i < app->n_windows; i++)
                    sx_window_redraw(app->windows[i]);
            /* our own save comes back here: what it changed (slynxsys's "Saved") shown now, not at
             * the next mouse move */
            if (!XPending(app->dpy))
                for (int i = 0; i < app->n_windows; i++)
                    sx_window_flush(app->windows[i]);
            continue;
        }
        if (sx_theme_event(app, &ev)) {     /* someone saved the theme: follow it */
            sx_theme_reload(app);
            if (app->on_theme)
                app->on_theme(app, app->theme_data);
            if (!XPending(app->dpy))
                for (int i = 0; i < app->n_windows; i++)
                    sx_window_flush(app->windows[i]);
            continue;
        }
        if (XKB_EVENT >= 0 && ev.type == XKB_EVENT && ((XkbEvent *) &ev)->any.xkb_type == XkbStateNotify &&
            (((XkbEvent *) &ev)->state.changed & XkbModifierLockMask))
            sx_entries_locks_changed(app);  /* and on: the program may want it too (the bar's lights) */
        int mine = 0;
        for (int i = 0; i < app->n_windows; i++)
            if (app->windows[i]->win == ev.xany.window) {
                sx_window_event(app->windows[i], &ev);
                mine = 1;
                break;
            }
        if (!mine && app->on_other)
            app->on_other(app, &ev, app->other_data);
        /* only when nothing else is waiting: many changes, one paint */
        if (XPending(app->dpy))
            continue;
        close_windows(app);
        for (int i = 0; i < app->n_windows; i++)
            sx_window_flush(app->windows[i]);
    }
    /* what a timer or a watched fd asked for last (quit right after) still goes out */
    XFlush(app->dpy);
}

long long sx_now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

double sx_now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + t.tv_nsec / 1e9;
}
