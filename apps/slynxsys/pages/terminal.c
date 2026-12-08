/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Terminal: slynxterm's font, its colours, what the mouse does.
 *
 * The font and the opacity are the desktop theme's (font-mono, terminal-opacity). The colours are a
 * terminal theme of their own (lib/termtheme.c), apart from the desktop theme: switching or
 * importing a desktop theme never touches them.
 *
 *   Terminal theme     the ones that come with slynx, yours (~/.config/slynx/terminal-themes), or
 *                      Your own: from the wheel, a harmony, dark or light (red and green stay the
 *                      desktop theme's danger and ok: they mean something), or any colour changed
 *   Colours in detail  every colour, a warning where one is hard to read on the background;
 *                      ↺: back to the terminal theme (or the wheel's) as it came
 *   Save as… Import… Export… Delete   terminal themes as files, to share
 *   Code in these colours too   slynxedit, AIcoveSX's editors, millerSX's Compare: off, the
 *                      desktop theme's colours (terminal: code = on / off)
 *   Preview            a terminal saying hello, live
 *
 * Apply writes the one in use (~/.config/slynx/terminal: every slynxterm changes at once) and the
 * font and opacity into the theme. */
#include "../sys.h"
#include <pwd.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* the colours, as the terminal theme files have them */
enum { K_BG, K_FG, K_SEL, K_CUR, K_C0, N_KEYS = K_C0 + 16 };
static const char *const KEYS[N_KEYS] = {
    "background", "foreground", "selection", "cursor",
    "color0", "color1", "color2", "color3", "color4", "color5", "color6", "color7",
    "color8", "color9", "color10", "color11", "color12", "color13", "color14", "color15",
};
static const char *const KEY_NAMES[N_KEYS] = {
    N_("Background"), N_("Text"), N_("Selection"), N_("Cursor"),
    N_("Black"), N_("Red"), N_("Green"), N_("Yellow"), N_("Blue"), N_("Magenta"), N_("Cyan"), N_("White"),
    N_("Bright black"), N_("Bright red"), N_("Bright green"), N_("Bright yellow"), N_("Bright blue"),
    N_("Bright magenta"), N_("Bright cyan"), N_("Bright white"),
};

/* the order the ones that come with slynx are listed in (others after, by name) */
static const char *const ORDER[] = { "theme", "night", "paper", "solarized-dark", "solarized-light", "haze", "mist", "slynx",
                                     "mars" };

#define MAX_TT 64
enum { G_DETAIL = 1, G_START = 2, G_FOLDER = 3 };
/* two tabs: how it looks, and what it does */
enum { TAB_LOOKS = 1, TAB_FEATURES = 2 };
static int TAB = TAB_LOOKS;             /* stays when the page is built again */

static struct {
    SysForm *form;
    /* the terminal themes there are: [0, n), and "Your own" last in the dropdown */
    char id[MAX_TT][80];            /* "night"; yours: "my:<file>" */
    char name[MAX_TT][64];
    char path[MAX_TT][1024];
    const char *names[MAX_TT + 1];
    int n;
    SxWidget *pick, *del;
    /* the colours shown now, as written ("#rrggbb", "$background"; "" for selection / cursor:
     * reversed); base: as the terminal theme (or the wheel) gave them, for ↺ */
    char cur[N_KEYS][128], base[N_KEYS][128];  /* as long as Import takes ($background-dark is 16) */
    char from[80];                  /* the terminal theme they are, "" Your own */
    /* the wheel: three colours, a harmony, dark or light */
    SxWidget *wheel, *harm[SX_N_HARMONIES], *tone[2], *dice;
    char colors[3][8];
    int harmony, light;
    /* the details */
    SxColorField *field[N_KEYS];
    SxWidget *warn[N_KEYS], *more, *reset;
    int detail_open;
    SxWidget *preview;
    XftFont *font;
    int busy;                       /* filling the fields ourselves: their changes aren't yours */
} P;

static void refresh(void);

/* ---- the terminal themes there are ---- */
static void read_name(const char *path, char *out, size_t n, const char *fallback)
{
    if (!sx_term_theme_value(path, "name", out, n) || !*out)
        snprintf(out, n, "%.63s", fallback);
}

static int order_of(const char *id)
{
    for (size_t i = 0; i < sizeof ORDER / sizeof ORDER[0]; i++)
        if (!strcmp(id, ORDER[i]))
            return (int) i;
    return 1000;
}

static void swap_entries(int i, int j)
{
    char id[sizeof P.id[0]], name[sizeof P.name[0]], path[sizeof P.path[0]];
    memcpy(id, P.id[i], sizeof id), memcpy(P.id[i], P.id[j], sizeof id), memcpy(P.id[j], id, sizeof id);
    memcpy(name, P.name[i], sizeof name), memcpy(P.name[i], P.name[j], sizeof name), memcpy(P.name[j], name, sizeof name);
    memcpy(path, P.path[i], sizeof path), memcpy(P.path[i], P.path[j], sizeof path), memcpy(P.path[j], path, sizeof path);
}

static void scan(void)
{
    P.n = 0;
    for (int system = 1; system >= 0; system--) {
        char dir[1024];
        sx_term_themes_dir(system, dir, sizeof dir);
        DIR *d = opendir(dir);
        struct dirent *e;
        int first = P.n;
        while (d && (e = readdir(d)) && P.n < MAX_TT) {
            if (e->d_name[0] == '.')
                continue;
            snprintf(P.path[P.n], sizeof P.path[0], "%.800s/%.200s", dir, e->d_name);
            struct stat st;
            if (stat(P.path[P.n], &st) != 0 || !S_ISREG(st.st_mode))
                continue;
            snprintf(P.id[P.n], sizeof P.id[0], "%s%.70s", system ? "" : "my:", e->d_name);
            read_name(P.path[P.n], P.name[P.n], sizeof P.name[0], e->d_name);
            P.n++;
        }
        if (d)
            closedir(d);
        for (int i = first; i < P.n; i++)       /* shipped: our order; yours: by name */
            for (int j = i + 1; j < P.n; j++) {
                int oi = order_of(P.id[i]), oj = order_of(P.id[j]);
                if (system ? oj < oi || (oj == oi && strcasecmp(P.name[j], P.name[i]) < 0)
                           : strcasecmp(P.name[j], P.name[i]) < 0)
                    swap_entries(i, j);
            }
    }
    for (int i = 0; i < P.n; i++)
        P.names[i] = P.name[i];
    P.names[P.n] = _("Your own");
    if (P.pick)
        sx_dropdown_set_items(P.pick, P.names, P.n + 1, P.n);
}

static int index_of(const char *id)
{
    for (int i = 0; i < P.n && *id; i++)
        if (!strcmp(P.id[i], id))
            return i;
    return -1;
}

/* ---- what's shown changes ---- */
static void changed_by_you(void)
{
    if (P.form)
        form_changed(P.form);
    refresh();
}

/* a terminal theme's colours into what's shown (as written: $background stays) */
static void take_theme(int i)
{
    for (int k = 0; k < N_KEYS; k++)
        sx_term_theme_value(P.path[i], KEYS[k], P.cur[k], sizeof P.cur[0]);
    memcpy(P.base, P.cur, sizeof P.base);
    snprintf(P.from, sizeof P.from, "%s", P.id[i]);
}

/* Your own from the wheel */
static void from_wheel(void)
{
    SxTermColors t;
    sx_term_from_harmony((const char (*)[8]) P.colors, P.light, &t);
    uint32_t v[N_KEYS] = { t.bg, t.fg, 0, 0 };
    for (int i = 0; i < 16; i++)
        v[K_C0 + i] = t.color[i];
    for (int k = 0; k < N_KEYS; k++) {
        if (k == K_SEL || k == K_CUR)
            P.cur[k][0] = 0;
        else
            snprintf(P.cur[k], sizeof P.cur[0], "#%06x", v[k] & 0xffffff);
    }
    memcpy(P.base, P.cur, sizeof P.base);
    P.from[0] = 0;
}

/* ---- the preview: a terminal saying hello ---- */
typedef struct {
    int color;                      /* 0 … 15; -1 the text, -2 the selection, -3 the cursor */
    const char *s;
} Bit;

static void resolved(SxTermColors *t)
{
    const char *v[N_KEYS];
    for (int k = 0; k < N_KEYS; k++)
        v[k] = P.cur[k];
    sx_term_colors_kv(KEYS, v, N_KEYS, t);
}

static XftColor rgb(SxApp *a, uint32_t c)
{
    XRenderColor rc = { (unsigned short) ((c >> 16 & 0xff) * 257), (unsigned short) ((c >> 8 & 0xff) * 257),
                        (unsigned short) ((c & 0xff) * 257), 0xffff };
    XftColor x;
    XftColorAllocValue(a->dpy, a->visual, a->cmap, &rc, &x);
    return x;
}

static void preview_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    if (!P.font) {
        const char *fm = sx_theme_get("font-mono");
        P.font = sx_font_open(a, fm && *fm ? fm : "monospace");
    }
    SxTermColors t;
    resolved(&t);
    XftColor bg = rgb(a, t.bg);
    sx_fill(c, &bg, w->x, w->y, w->w, w->h);
    XftColorFree(a->dpy, a->visual, a->cmap, &bg);
    static const Bit LINES[][6] = {
        { { -1, "lynx@slynx:~/hello$ ./hello" } },
        { { -1, "Hello, world!" } },
        { { -1, "lynx@slynx:~/hello$ ls" } },
        { { 12, "docs/" }, { -1, "  " }, { 10, "hello" }, { -1, "  hello.c  " }, { 6, "link" } },
        { { -1, "lynx@slynx:~/hello$ git diff" } },
        { { 1, "-   printf(\"Hi\\n\");" } },
        { { 2, "+   printf(\"Hello, world!\\n\");" } },
        { { 3, "warning: unused variable 'x'" } },
        { { 9, "error: expected ';'" } },
        { { 8, "# a comment, quieter" } },
        { { -1, "a " }, { -2, "selected" }, { -1, " word" } },
        { { -1, "lynx@slynx:~/hello$ " }, { -3, " " } },
    };
    int lh = sx_font_height(P.font), pad = sx_px(a, 8), y = w->y + pad;
    for (size_t l = 0; l < sizeof LINES / sizeof LINES[0]; l++, y += lh) {
        int x = w->x + pad;
        for (int b = 0; b < 6 && LINES[l][b].s; b++) {
            const Bit *bit = &LINES[l][b];
            uint32_t ink = bit->color >= 0 ? t.color[bit->color] : t.fg, back = 0;
            int tw = sx_text_width(a, P.font, bit->s), has_back = 0;
            if (bit->color == -2)       /* the selection: its colour, else reversed */
                back = t.has_sel ? t.sel : t.fg, ink = t.has_sel ? t.fg : t.bg, has_back = 1;
            if (bit->color == -3)       /* the cursor */
                back = t.has_cursor ? t.cursor : t.fg, has_back = 1;
            if (has_back) {
                XftColor bk = rgb(a, back);
                sx_fill(c, &bk, x, y, tw, lh);
                XftColorFree(a->dpy, a->visual, a->cmap, &bk);
            }
            XftColor in = rgb(a, ink);
            sx_text(c, P.font, &in, x, y, bit->s);
            XftColorFree(a->dpy, a->visual, a->cmap, &in);
            x += tw;
        }
    }
    y += lh / 2;                        /* the 16, normal and bright, as blocks */
    int bw = (w->w - 2 * pad) / 8;
    for (int i = 0; i < 16; i++) {
        XftColor s = rgb(a, t.color[i]);
        sx_fill(c, &s, w->x + pad + (i % 8) * bw, y + (i / 8) * lh, bw, lh);
        XftColorFree(a->dpy, a->visual, a->cmap, &s);
    }
}

static void preview_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    int lh = P.font ? sx_font_height(P.font) : sx_font_height(a->font);
    *width = sx_px(a, 360);
    *height = 15 * lh + 2 * sx_px(a, 8);
}

static const SxClass PREVIEW = { .name = "terminal preview", .paint = preview_paint, .size = preview_size };

/* ---- the details: every colour, a warning where it's hard to read ---- */
static double contrast_of(uint32_t a, uint32_t b)
{
    char x[8], y[8];
    snprintf(x, sizeof x, "#%06x", a & 0xffffff);
    snprintf(y, sizeof y, "#%06x", b & 0xffffff);
    return sx_contrast(x, y);
}

static void refresh(void)
{
    SxTermColors t;
    resolved(&t);
    uint32_t v[N_KEYS] = { t.bg, t.fg, t.sel, t.cursor };
    for (int i = 0; i < 16; i++)
        v[K_C0 + i] = t.color[i];
    P.busy = 1;
    for (int k = 0; k < N_KEYS; k++) {
        if (!P.field[k])
            continue;
        char hex[8] = "";
        if ((k != K_SEL || t.has_sel) && (k != K_CUR || t.has_cursor))
            snprintf(hex, sizeof hex, "#%06x", v[k] & 0xffffff);
        sx_color_field_set(P.field[k], hex);
        const char *note = "", *tip = NULL;
        if ((k == K_SEL && !t.has_sel) || (k == K_CUR && !t.has_cursor))
            note = _("reversed");
        else if ((k == K_FG && contrast_of(v[k], t.bg) < 4.5) ||
                 (k != K_BG && k != K_FG && k != K_SEL && k != K_CUR && k != K_C0 && k != K_C0 + 8 &&
                  contrast_of(v[k], t.bg) < 3))
            note = "⚠", tip = _("Hard to read on this background");
        sx_label_set(P.warn[k], note);
        sx_widget_tip(P.warn[k], tip);
    }
    P.busy = 0;
    if (P.pick) {
        int i = index_of(P.from);
        sx_dropdown_set(P.pick, i >= 0 ? i : P.n);
    }
    if (P.del)
        sx_widget_disable(P.del, strncmp(P.from, "my:", 3) != 0);
    if (P.preview)
        sx_widget_redraw(P.preview);
}

static void on_field(SxColorField *cf, void *data)
{
    int k = (int) (long) data;
    if (P.busy)
        return;
    snprintf(P.cur[k], sizeof P.cur[0], "%s", sx_color_field_get(cf));
    P.from[0] = 0;                      /* changed by hand: your own */
    changed_by_you();
}

static void on_more(SxWidget *w, void *data)
{
    (void) data;
    P.detail_open = !P.detail_open;
    sx_button_set_text(w, P.detail_open ? _("Colours in detail ▾") : _("Colours in detail ▸"));
    form_show_group(P.form, G_DETAIL, P.detail_open);
}

static void on_reset(SxWidget *w, void *data)
{
    (void) w; (void) data;
    memcpy(P.cur, P.base, sizeof P.cur);
    sys_status(_("The colours as they came."));
    changed_by_you();
}

/* ---- the terminal theme chosen ---- */
static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_dropdown_get(w);
    if (i < P.n)
        take_theme(i);
    else if (*P.from)                   /* from a terminal theme to Your own: the wheel's */
        from_wheel();
    changed_by_you();
}

/* ---- the wheel ---- */
static void wheel_again(int keep_own)
{
    SxPalette p;
    const char *own[2] = { keep_own ? P.colors[1] : NULL, keep_own ? P.colors[2] : NULL };
    if (sx_palette_make(P.colors[0], own, P.light, P.harmony, -1, 70, &p))
        memcpy(P.colors, p.colors, sizeof P.colors);
    sx_wheel_set(P.wheel, (const char (*)[8]) P.colors);
    from_wheel();
    changed_by_you();
}

static void on_wheel(SxWidget *w, void *data)
{
    (void) data;
    int which;
    char hex[8];
    if (!sx_wheel_moved(w, &which, hex))
        return;
    snprintf(P.colors[which], sizeof P.colors[0], "%s", hex);
    wheel_again(which != 0);            /* your colour: the other two follow; theirs: kept */
}

static void on_harmony(SxWidget *w, void *data)
{
    if (!sx_check_get(w))
        return;
    P.harmony = (int) (long) data;
    wheel_again(0);
}

static void on_tone(SxWidget *w, void *data)
{
    if (!sx_check_get(w))
        return;
    P.light = (int) (long) data;
    wheel_again(1);
}

static void on_dice(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char hex[8];
    if (sx_color_at_hue(P.colors[0], (double) (rand() % 360), hex))
        snprintf(P.colors[0], sizeof P.colors[0], "%s", hex);
    wheel_again(0);
}

/* ---- as a file: save, import, export, delete ---- */
static void slug(const char *name, char *out, size_t n)
{
    size_t k = 0;
    for (const char *p = name; *p && k + 1 < n; p++) {
        unsigned char ch = (unsigned char) *p;
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
            out[k++] = (char) ch;
        else if (ch >= 'A' && ch <= 'Z')
            out[k++] = (char) (ch - 'A' + 'a');
        else if (k && out[k - 1] != '-')
            out[k++] = '-';
    }
    while (k && out[k - 1] == '-')
        k--;
    out[k] = 0;
    if (!k)
        snprintf(out, n, "colours");
}

/* a name not taken in dir: base, base-2 … */
static void free_name(const char *dir, const char *base, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", dir, base);
    for (int i = 2; access(out, F_OK) == 0 && i < 100; i++)
        snprintf(out, n, "%s/%s-%d", dir, base, i);
}

static int write_theme(const char *path, const char *name)
{
    FILE *f = fopen(path, "wx");
    if (!f)
        return 0;
    fprintf(f, "# a terminal theme for slynxterm (slynxsys → Desktop → Terminal)\nname       = %s\n", name);
    for (int k = 0; k < N_KEYS; k++)
        if (P.cur[k][0])
            fprintf(f, "%-10s = %s\n", KEYS[k], P.cur[k]);
    return fclose(f) == 0;
}

static int copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "r"), *o = in ? fopen(to, "wx") : NULL;
    int ok = in && o;
    char buf[4096];
    size_t k;
    while (ok && (k = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, k, o) == k;
    if (in)
        fclose(in);
    if (o && fclose(o) != 0)
        ok = 0;
    return ok;
}

static void saved_as(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !text || !*text)
        return;
    char dir[1024], base[80], path[1200], msg[300];
    sx_term_themes_dir(0, dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    slug(text, base, sizeof base);
    free_name(dir, base, path, sizeof path);
    if (!write_theme(path, text)) {
        sys_status(_("Couldn't write the terminal theme."));
        return;
    }
    const char *b = strrchr(path, '/');
    snprintf(P.from, sizeof P.from, "my:%.75s", b ? b + 1 : path);
    memcpy(P.base, P.cur, sizeof P.base);
    scan();
    snprintf(msg, sizeof msg, _("Saved as “%.200s”; Apply uses it."), text);
    sys_status(msg);
    changed_by_you();
}

static void on_save_as(SxWidget *w, void *data)
{
    (void) data;
    int i = index_of(P.from);
    const char *now = i >= 0 ? P.name[i] : _("My colours");
    const char *const B[] = { _("Cancel"), _("Save") };
    sx_ask_text(w->win->app, w->win, _("Save as"), _("A name for these terminal colours:"), now, -1, B, 2,
                saved_as, NULL);
}

/* an imported file: small, only key = value lines and comments, only our keys, only colours */
static int import_ok(const char *path, char *name, size_t n)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > 16384)
        return 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    char line[512];
    int ok = 1, colours = 0;
    *name = 0;
    while (ok && fgets(line, sizeof line, f)) {
        char k[32], v[128];
        const char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || !*p)
            continue;
        if (sscanf(p, "%31[a-z0-9-] = %127[^\r\n]", k, v) != 2) {
            ok = 0;
            break;
        }
        for (size_t e = strlen(v); e && (v[e - 1] == ' ' || v[e - 1] == '\t'); e--)
            v[e - 1] = 0;
        if (!strcmp(k, "name")) {
            snprintf(name, n, "%.60s", v);
            continue;
        }
        int known = 0;
        for (int i = 0; i < N_KEYS; i++)
            known |= !strcmp(k, KEYS[i]);
        unsigned x;
        ok = known && ((v[0] == '#' && strlen(v) == 7 && sscanf(v + 1, "%6x", &x) == 1) ||
                       (v[0] == '$' && v[1] && strspn(v + 1, "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(v + 1)));
        colours++;
    }
    fclose(f);
    return ok && colours > 0;
}

static void import_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) data;
    char path[1024], name[64], msg[400];
    snprintf(path, sizeof path, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*path)
        return;
    if (!import_ok(path, name, sizeof name)) {
        sys_status(_("Not imported: that isn't a terminal theme (key = value lines with colours)."));
        return;
    }
    if (!*name) {
        const char *b = strrchr(path, '/');
        snprintf(name, sizeof name, "%.60s", b ? b + 1 : path);
    }
    char dir[1024], base[80], dest[1200];
    sx_term_themes_dir(0, dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    slug(name, base, sizeof base);
    free_name(dir, base, dest, sizeof dest);
    if (!copy_file(path, dest)) {
        sys_status(_("Couldn't import the terminal theme."));
        return;
    }
    scan();
    const char *b = strrchr(dest, '/');
    char id[90];
    snprintf(id, sizeof id, "my:%.75s", b ? b + 1 : dest);
    int i = index_of(id);
    if (i >= 0)
        take_theme(i);
    snprintf(msg, sizeof msg, _("Imported “%s”: shown now, Apply uses it."), name);
    sys_status(msg);
    changed_by_you();
}

static void on_import(SxWidget *w, void *data)
{
    (void) data;
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (h ? h : "/"), NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, import_chosen, NULL) < 0)
        sys_status(_("millerSX isn't there to choose a file."));
}

/* Export: what's shown, into a folder; a terminal theme as it came is copied as it is (a notice in
 * it stays with it: Solarized's) */
static void export_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) data;
    char dir[1024], msg[1400];
    snprintf(dir, sizeof dir, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*dir)
        return;
    int i = index_of(P.from);
    const char *name = i >= 0 ? P.name[i] : _("My colours");
    char base[80], dest[1200];
    slug(name, base, sizeof base);
    free_name(dir, base, dest, sizeof dest);
    int ok = i >= 0 && !memcmp(P.cur, P.base, sizeof P.cur) ? copy_file(P.path[i], dest) : write_theme(dest, name);
    if (ok)
        snprintf(msg, sizeof msg, _("Exported to %s."), dest);
    else
        snprintf(msg, sizeof msg, "%s", _("Couldn't export the terminal theme."));
    sys_status(msg);
}

static void on_export(SxWidget *w, void *data)
{
    (void) data;
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "folder", (char *) (h ? h : "/"), NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, export_chosen, NULL) < 0)
        sys_status(_("millerSX isn't there to choose a folder."));
}

static void deleted(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    int i = index_of(P.from);
    if (button != 1 || i < 0 || strncmp(P.from, "my:", 3))
        return;
    char msg[200];
    snprintf(msg, sizeof msg, unlink(P.path[i]) == 0 ? _("“%s” deleted.") : _("Couldn't delete “%s”."), P.name[i]);
    P.from[0] = 0;                      /* the colours stay as they are, as your own */
    scan();
    sys_status(msg);
    changed_by_you();
}

static void on_delete(SxWidget *w, void *data)
{
    (void) data;
    int i = index_of(P.from);
    if (i < 0 || strncmp(P.from, "my:", 3))
        return;
    char q[200];
    snprintf(q, sizeof q, _("Delete the terminal theme “%s”?"), P.name[i]);
    const char *const B[] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(w->win->app, w->win, _("Delete"), q, B, 2, &o, deleted, NULL);
}

/* ---- Features: what it starts ---- */
static SxWidget *KEY_NOW;               /* "Ctrl+Alt+T": the terminal key, as System → Keys has it */

/* your shell, as slynxterm starts it without a command of yours: $SHELL, else the password file's */
static void your_shell(char *out, size_t n)
{
    const char *sh = getenv("SHELL");
    struct passwd *pw = getpwuid(getuid());
    if (!sh || !*sh)
        sh = pw && pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
    snprintf(out, n, "%s", sh);
}

static void show_start(SysForm *f)
{
    form_show_group(f, G_START, sx_setting_bool("term", "start-own", 0));
    const char *in = sx_setting_get("term", "start-in");
    form_show_group(f, G_FOLDER, in && !strcmp(in, "folder"));
    if (KEY_NOW) {
        const char *k = sx_setting_get("keys", "terminal");
        if (!k)
            k = "Ctrl+Alt+T";               /* slynx-wm's own (apps/wm/keys.h) */
        sx_label_set(KEY_NOW, !*k || !strcmp(k, "none") ? _("no key") : k);
    }
}

static void on_set(SysForm *f, const char *var)
{
    if (!strcmp(var, "start-own") || !strcmp(var, "start-in"))
        show_start(f);
    sx_window_relayout(form_window(f));
}

static void on_keys(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sys_go("system/keys");
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    TAB = sx_tabs_get(w) + 1;
    form_show_tab(P.form, TAB);
}

/* ---- the page ---- */
static void build(SysForm *f)
{
    memset(&P, 0, sizeof P);
    P.form = f;
    SxWindow *win = form_window(f);
    static const char *const TABS[] = { N_("Looks"), N_("Features") };
    TAB = sys_page_tab_index(TABS, 2, TAB - 1) + 1;          /* a link to one of them (the docs) */
    SxWidget *tabs = sx_tabs_new(win, TABS, 2, TAB - 1);
    sx_widget_on_change(tabs, on_tab, NULL);
    form_header(f, tabs);               /* the tabs stay put; what's under them scrolls */

    form_tab(f, TAB_LOOKS);
    form_theme_font(f, N_("Font"), "font-mono");
    form_theme_slider(f, N_("Opacity"), "terminal-opacity", 10, 100, N_("%"));

    form_heading(f, N_("Colours"));
    scan();
    P.pick = sx_dropdown_new(win, P.names, P.n + 1, P.n);
    sx_widget_on_change(P.pick, on_pick, NULL);
    form_row(f, N_("Terminal theme"), P.pick);
    {
        SxWidget *b[4] = { sx_button_new(win, _("Save as…"), SX_BUTTON_NORMAL),
                           sx_button_new(win, _("Import…"), SX_BUTTON_NORMAL),
                           sx_button_new(win, _("Export…"), SX_BUTTON_NORMAL),
                           sx_button_new(win, _("Delete"), SX_BUTTON_NORMAL) };
        sx_widget_on_change(b[0], on_save_as, NULL);
        sx_widget_on_change(b[1], on_import, NULL);
        sx_widget_on_change(b[2], on_export, NULL);
        sx_widget_on_change(b[3], on_delete, NULL);
        P.del = b[3];
        form_line(f, NULL, b, 4);
    }
    /* code (slynxedit, AIcoveSX's editors, millerSX's compare) in the terminal's colours too, instead
     * of the desktop theme's (lib/w_code.c): keywords blue, types cyan, strings green, comments quiet */
    form_setting_check(f, N_("Code in these colours too (slynxedit, AIcoveSX, Compare)"), "terminal", "code", 0);

    form_heading(f, N_("Your own"));
    form_text(f, N_("Turn the wheel: background, text and blue, magenta, cyan from a harmony; red and green stay "
                    "the desktop theme's."));
    {
        static const char *const HARMONY_NAMES[SX_N_HARMONIES] = {
            N_("Mono"), N_("Analogous"), N_("Complementary"), N_("Split"), N_("Triadic"), N_("Tetradic"),
        };
        SxWidget *stack[SX_N_HARMONIES + 3];
        int n = 0;
        for (int i = 0; i < SX_N_HARMONIES; i++) {
            P.harm[i] = sx_radio_new(win, _(HARMONY_NAMES[i]), 31, 0);
            sx_widget_on_change(P.harm[i], on_harmony, (void *) (long) i);
            stack[n++] = P.harm[i];
        }
        P.tone[0] = sx_radio_new(win, _("Dark"), 32, 1);
        P.tone[1] = sx_radio_new(win, _("Light"), 32, 0);
        sx_widget_on_change(P.tone[0], on_tone, (void *) 0L);
        sx_widget_on_change(P.tone[1], on_tone, (void *) 1L);
        stack[n++] = P.tone[0];
        stack[n++] = P.tone[1];
        P.dice = sx_button_new(win, "", SX_BUTTON_NORMAL);
        sx_button_set_icon(P.dice, "media-playlist-shuffle", N_("Another colour, by chance"));
        sx_widget_on_change(P.dice, on_dice, NULL);
        stack[n++] = P.dice;
        P.wheel = sx_wheel_new(win);
        sx_widget_on_change(P.wheel, on_wheel, NULL);
        form_beside(f, P.wheel, stack, n);
    }

    form_column(f, 1);                  /* the colours left; the preview and the mouse right */
    form_heading(f, N_("Preview"));
    P.preview = calloc(1, sizeof *P.preview);
    P.preview->cls = &PREVIEW;
    P.preview->visible = 1;
    sx_window_add(win, P.preview);
    form_wide(f, P.preview);

    /* every colour, under the preview: two by two, the normal one beside its bright one */
    P.more = sx_button_new(win, _("Colours in detail ▸"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.more, on_more, NULL);
    form_line_left(f, &P.more, 1);
    form_group(f, G_DETAIL);
    P.reset = sx_button_new(win, _("↺ As it came"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.reset, on_reset, NULL);
    form_line_left(f, &P.reset, 1);
    {
        static const int PAIRS[][2] = { { K_BG, K_FG }, { K_SEL, K_CUR }, { K_C0, K_C0 + 8 }, { K_C0 + 1, K_C0 + 9 },
                                        { K_C0 + 2, K_C0 + 10 }, { K_C0 + 3, K_C0 + 11 }, { K_C0 + 4, K_C0 + 12 },
                                        { K_C0 + 5, K_C0 + 13 }, { K_C0 + 6, K_C0 + 14 }, { K_C0 + 7, K_C0 + 15 } };
        SxWidget *grid[N_KEYS * 4];
        int n = 0;
        for (size_t p = 0; p < sizeof PAIRS / sizeof PAIRS[0]; p++)
            for (int side = 0; side < 2; side++) {
                int k = PAIRS[p][side];
                P.field[k] = sx_color_field_new(win, on_field, (void *) (long) k);
                P.warn[k] = sx_label_new(win, "", SX_LABEL_SMALL);
                if (k != K_SEL && k != K_CUR)
                    sx_label_color(P.warn[k], &win->app->theme.danger);
                SxWidget **w;
                int m = sx_color_field_widgets(P.field[k], &w);
                grid[n++] = sx_label_new(win, _(KEY_NAMES[k]), SX_LABEL_NORMAL);
                grid[n++] = w[0];
                grid[n++] = m > 1 ? w[1] : sx_label_new(win, "", SX_LABEL_SMALL);
                grid[n++] = P.warn[k];
            }
        form_line_left(f, grid, n);
        form_per_line(f, 8);
    }
    form_group(f, 0);
    form_heading(f, N_("Cursor"));
    static const char *const CUR[] = { "block", "bar", "underline" },
                             *const CUR_NAMES[] = { N_("Full cell"), N_("Thin line"), N_("Underline") };
    form_setting_choice(f, N_("Shape"), "term", "cursor", CUR, CUR_NAMES, 3, "block");
    form_setting_check(f, N_("Blinks"), "term", "cursor-blink", 0);
    form_text(f, N_("A program can ask for another one while it runs (vim: a thin line while you type)."));
    form_heading(f, N_("Title"));
    form_setting_check(f, N_("Show the program that runs (ssh user@host, mc, tmux)"), "term", "title-program", 1);

    /* Features: what it starts on the left; scrollback, mouse and bell on the right */
    form_tab(f, TAB_FEATURES);
    form_column(f, 0);
    form_heading(f, N_("Start"));
    static const char *const IN[] = { "home", "desktop", "folder" },
                             *const IN_NAMES[] = { N_("Home"), N_("Desktop"), N_("A folder…") };
    form_setting_choice(f, N_("Start in"), "term", "start-in", IN, IN_NAMES, 3, "home");
    form_group(f, G_FOLDER);
    form_setting_path(f, N_("Folder"), "term", "start-dir", "~/Projects", "", 0);
    form_group(f, 0);
    form_setting_toggle(f, N_("Own start command"), "term", "start-own", 0);
    form_group(f, G_START);
    {
        char sh[256];
        your_shell(sh, sizeof sh);
        form_setting_text(f, N_("Command"), "term", "command", sh, sh);
    }
    form_text(f, N_("Instead of your shell: bash -l, tmux new -A -s main, ssh myserver … A program asked for "
                    "(ssh from slynxsys, an update in a terminal) still starts that program."));
    form_group(f, 0);
    {
        KEY_NOW = sx_label_new(win, "", SX_LABEL_NORMAL);
        SxWidget *keys = sx_button_new(win, _("System → Keys"), SX_BUTTON_NORMAL);
        sx_widget_on_change(keys, on_keys, NULL);
        SxWidget *line[2] = { KEY_NOW, keys };
        form_line(f, N_("Opens with"), line, 2);
    }
    form_heading(f, N_("Suggestions"));
    form_setting_toggle(f, N_("Suggestions as you type"), "term", "suggest", 0);
    form_text(f, N_("bash only. The rest of a command, quiet after the cursor: from what you typed in that window, "
                    "your bash history, then slynx's list. → takes it; it's never run. For windows opened after Apply."));
    form_column(f, 1);
    form_heading(f, N_("Scrollback"));
    static const char *const SB[] = { "5000", "10000", "20000", "50000" },
                             *const SB_NAMES[] = { N_("5 000 lines"), N_("10 000 lines"), N_("20 000 lines"),
                                                   N_("50 000 lines") };
    form_setting_steps(f, N_("Keep"), "term", "scrollback", SB, SB_NAMES, 4, "5000");
    form_text(f, N_("For windows opened after Apply. A line takes about 2 KB at 100 columns, only once it's used."));
    form_heading(f, N_("Mouse"));
    form_setting_check(f, N_("Copy on select"), "term", "copy-on-select", 0);
    static const char *const RC[] = { "menu", "paste" },
                             *const RC_NAMES[] = { N_("Menu"), N_("Paste") };
    form_setting_choice(f, N_("Right click"), "term", "right-click", RC, RC_NAMES, 2, "menu");
    form_heading(f, N_("Bell"));
    form_setting_check(f, N_("Flash the window"), "term", "bell", 0);
    form_tab(f, 0);
    form_show_group(f, G_DETAIL, 0);
    form_theme_on_set(f, on_set);
    show_start(f);
    form_show_tab(f, TAB);
}

/* what's in use now (~/.config/slynx/terminal); nothing yet: as slynxterm shows it (the desktop
 * theme's old terminal colours, the classic 16), as Your own */
static void load(SysForm *f)
{
    form_theme_load(f);
    P.form = f;
    int any = 0;
    for (int k = 0; k < N_KEYS; k++) {
        const char *v = sx_setting_get("terminal", KEYS[k]);
        snprintf(P.cur[k], sizeof P.cur[0], "%s", v ? v : "");
        any |= v != NULL;
    }
    const char *from = sx_setting_get("terminal", "from");
    snprintf(P.from, sizeof P.from, "%s", any && from ? from : "");
    if (!any) {
        SxTermColors t;
        sx_term_colors(&t);
        uint32_t v[N_KEYS] = { t.bg, t.fg, 0, 0 };
        for (int i = 0; i < 16; i++)
            v[K_C0 + i] = t.color[i];
        for (int k = 0; k < N_KEYS; k++)
            if (k != K_SEL && k != K_CUR)
                snprintf(P.cur[k], sizeof P.cur[0], "#%06x", v[k] & 0xffffff);
    }
    memcpy(P.base, P.cur, sizeof P.base);
    int i = index_of(P.from);           /* ↺: the terminal theme it came from, as it is there */
    if (i >= 0)
        for (int k = 0; k < N_KEYS; k++)
            sx_term_theme_value(P.path[i], KEYS[k], P.base[k], sizeof P.base[0]);
    /* the wheel starts from the desktop theme */
    sx_theme_harmony(P.colors);
    const char *hv = sx_theme_get("theme-harmony"), *tv = sx_theme_get("theme-tone");
    P.harmony = 2;
    for (int h = 0; h < SX_N_HARMONIES; h++)
        if (hv && !strcmp(hv, SX_HARMONIES[h]))
            P.harmony = h;
    P.light = tv && !strcmp(tv, "light");
    for (int h = 0; h < SX_N_HARMONIES; h++)
        sx_check_set(P.harm[h], h == P.harmony);
    sx_check_set(P.tone[0], !P.light);
    sx_check_set(P.tone[1], P.light);
    sx_wheel_set(P.wheel, (const char (*)[8]) P.colors);
    refresh();
    show_start(f);
    form_show_tab(f, TAB);
}

static int apply(SysForm *f, char *msg, int len)
{
    int ok = form_theme_apply(f, msg, len);     /* the font and the opacity: the theme */
    for (int k = 0; k < N_KEYS; k++) {
        if (P.cur[k][0])
            sx_setting_put("terminal", KEYS[k], P.cur[k]);
        else
            sx_setting_remove("terminal", KEYS[k]);
    }
    int i = index_of(P.from);
    if (i >= 0)
        sx_setting_put("terminal", "from", P.from);
    else
        sx_setting_remove("terminal", "from");
    sx_setting_put("terminal", "name", i >= 0 ? P.name[i] : _("Your own"));
    if (!sx_settings_save(form_window(f)->app, "terminal")) {
        snprintf(msg, (size_t) len, "%s", _("Couldn't write ~/.config/slynx/terminal."));
        return 0;
    }
    if (ok)
        snprintf(msg, (size_t) len, "%s", _("Saved: every slynxterm takes it now."));
    return ok;
}

const SysPage page_terminal = {
    .area = N_("Desktop"), .name = N_("Terminal"), .id = "desktop/terminal",
    .words = "terminal slynxterm console shell font colours colors background foreground monospace "
             "transparent transparency opacity clipboard copy paste right click title ssh session program "
             "theme palette solarized night paper haze mist pastel slynx lynx mars ansi 16 harmony",
    .about = "slynxterm's font, its colours (terminal themes), what the mouse does and what the title shows.",

    .build = build, .load = load, .apply = apply,
};
