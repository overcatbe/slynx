/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Appearance → Language: more languages, in one step each, into your own folder
 * (sx_user_locale_dir: ~/.local/share/slynx/locale/LANG/LC_MESSAGES/slynx.mo).
 *
 *   More languages…  the fun ones (English, but funny) from slynx's extras/languages on GitHub:
 *                    the list asked anonymously (User-Agent "slynx", nothing else sent), one
 *                    picked, its .po fetched, made into a .mo by msgfmt --check, chosen at once
 *   Import…          a .po or .mo someone gave you (a .mo is read back with msgunfmt first), the
 *                    same check; the name of the file is the language's (pirate.po → pirate)
 *
 * msgfmt --check refuses a translation whose %s, %d … don't match the English ones: such a file
 * could crash a program, so it never gets in (lib/app.c only reads what passed here). curl, msgfmt
 * and msgunfmt are Slackware's (n and d series); without them it says so. */
#include "../sys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define REPO_API "https://api.github.com/repos/overcatbe/slynx/contents/extras/languages"
#define REPO_RAW "https://raw.githubusercontent.com/overcatbe/slynx/main/extras/languages/"
#define MAX_GET 16

static const struct { const char *code, *name; } KNOWN[] = {
    { "en", "English" }, { "de", "Deutsch" }, { "el", "Ελληνικά" }, { "pirate", "Pirate" },
    { "pirate-salty", "Pirate (salty)" }, { "wizard", "Wizard" }, { "wienerisch", "Wienerisch" },
    { "lolcat", "LOLCAT" }, { "enterprise", "USS Enterprise" },
};

/* a language by its own name (so it can be found by someone who can't read the others); else its code */
const char *language_name(const char *code)
{
    for (size_t k = 0; k < sizeof KNOWN / sizeof KNOWN[0]; k++)
        if (!strcmp(code, KNOWN[k].code))
            return KNOWN[k].name;
    return code;
}

static struct {
    int busy;
    char tmp[256];                      /* the downloaded or unpacked .po */
    char code[32];
    char codes[MAX_GET][32];            /* the ones on GitHub you haven't got */
    int n;
} L;

/* the fetched or unpacked .po: in your own runtime folder, never a guessable name in /tmp */
static void tmp_path(void)
{
    const char *r = getenv("XDG_RUNTIME_DIR"), *h = getenv("HOME");
    char dir[200];
    if (r && *r == '/')
        snprintf(dir, sizeof dir, "%s", r);
    else {
        snprintf(dir, sizeof dir, "%s/.cache/slynx", h ? h : "");
        mkdir(dir, 0700);
    }
    snprintf(L.tmp, sizeof L.tmp, "%s/slynx-lang-%d.po", dir, (int) getpid());
    unlink(L.tmp);
}

static int valid_code(const char *c)
{
    size_t n = strlen(c);
    if (!n || n >= 32)
        return 0;
    for (; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '_' || *c == '@' || *c == '-'))
            return 0;
    return 1;
}

static int have_language(const char *code)
{
    char found[32][32];
    int n = sx_languages(found, 32);
    for (int i = 0; i < n; i++)
        if (!strcmp(found[i], code))
            return 1;
    return !strcmp(code, "en");
}

/* the .po in L.tmp checked and made into the .mo of L.code in your folder; then chosen and saved */
static void install_po(SxApp *a)
{
    char dir[1024], mo[1100], msg[256];
    sx_user_locale_dir(dir, sizeof dir);
    snprintf(mo, sizeof mo, "%s/%s/LC_MESSAGES", dir, L.code);
    sx_mkdirs_for(mo, 0755);
    mkdir(mo, 0755);
    snprintf(mo, sizeof mo, "%s/%s/LC_MESSAGES/slynx.mo", dir, L.code);
    char *argv[] = { "msgfmt", "--check", "-o", mo, L.tmp, NULL };
    char *out = NULL;
    int code = sx_run(argv, NULL, NULL, 0, &out);
    sx_run_free(out);
    unlink(L.tmp);
    L.busy = 0;
    if (code != 0) {
        unlink(mo);
        snprintf(msg, sizeof msg, code == 127 ? _("msgfmt isn't there (Slackware: gettext-tools).")
                                              : _("Not taken: that translation doesn't check out."));
        sys_status(msg);
        return;
    }
    sx_setting_put("language", "lang", L.code);
    sx_settings_save(a, "language");
    snprintf(msg, sizeof msg, _("%s is here and chosen: slynx programs speak it from when they start next."),
             language_name(L.code));
    sys_status(msg);
    sys_go("desktop/appearance/Language");     /* the list anew, with it in it */
}

/* ---- More languages… ---- */
static void fetched(SxApp *a, int code, const char *out, void *data)
{
    (void) out; (void) data;
    if (code != 0) {
        L.busy = 0;
        unlink(L.tmp);
        sys_status(code == 127 ? _("curl isn't there.") : _("Couldn't fetch it (no network?)."));
        return;
    }
    install_po(a);
}

static void picked(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    SxApp *a = sys_form() ? form_window(sys_form())->app : NULL;
    int k = (int) (long) data;
    if (!a || k < 0 || k >= L.n || L.busy)
        return;
    snprintf(L.code, sizeof L.code, "%s", L.codes[k]);
    tmp_path();
    char url[512];
    snprintf(url, sizeof url, REPO_RAW "%s.po", L.code);
    char *argv[] = { "curl", "-fsSL", "--max-time", "30", "-A", "slynx", "-o", L.tmp, url, NULL };
    if (sx_run_async(a, argv, NULL, NULL, SX_RUN_QUIET, fetched, NULL) >= 0) {
        L.busy = 1;
        sys_status(_("Fetching it …"));
    }
}

static void listed(SxApp *a, int code, const char *out, void *data)
{
    (void) data;
    L.busy = 0;
    if (code != 0 || !out) {
        sys_status(code == 127 ? _("curl isn't there.") : _("Couldn't ask GitHub (no network?)."));
        return;
    }
    /* "name": "pirate.po" in GitHub's answer: each .po one we haven't got yet */
    L.n = 0;
    for (const char *p = out; (p = strstr(p, "\"name\"")) && L.n < MAX_GET; p++) {
        const char *q = strchr(p + 6, '"');
        const char *e = q ? strchr(q + 1, '"') : NULL;
        if (!e || e - q - 1 < 4 || strncmp(e - 3, ".po", 3))
            continue;
        char c[32];
        snprintf(c, sizeof c, "%.*s", (int) (e - q - 4), q + 1);
        if (valid_code(c) && !have_language(c))
            snprintf(L.codes[L.n++], 32, "%s", c);
    }
    if (!L.n) {
        sys_status(_("You have them all."));
        return;
    }
    SxMenu *m = sx_menu_new(a);
    for (int i = 0; i < L.n; i++)
        sx_menu_add(m, language_name(L.codes[i]), picked, (void *) (long) i);
    sx_menu_popup_at_pointer(m, 0);
    sys_status("");
}

void languages_more(SxWidget *w, void *data)
{
    (void) data;
    if (L.busy)
        return;
    char *argv[] = { "curl", "-fsSL", "--max-time", "20", "-A", "slynx", REPO_API, NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, 0, listed, NULL) >= 0) {
        L.busy = 1;
        sys_status(_("Asking GitHub which there are …"));
    }
}

/* ---- Import… ---- */
static void import_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) data;
    L.busy = 0;
    char path[1024] = "";
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*path)
        return;
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    const char *dot = strrchr(base, '.');
    int is_po = dot && !strcmp(dot, ".po"), is_mo = dot && !strcmp(dot, ".mo");
    snprintf(L.code, sizeof L.code, "%.*s", dot ? (int) (dot - base) : 0, base);
    if ((!is_po && !is_mo) || !valid_code(L.code)) {
        sys_status(_("A language is a .po or .mo file named after it (pirate.po)."));
        return;
    }
    tmp_path();
    char *o = NULL;
    int ok;
    if (is_mo) {                        /* read back, so msgfmt --check sees it as anyone would */
        char *argv[] = { "msgunfmt", "-o", L.tmp, path, NULL };
        ok = sx_run(argv, NULL, NULL, 0, &o) == 0;
    } else {
        char *argv[] = { "cp", "--", path, L.tmp, NULL };
        ok = sx_run(argv, NULL, NULL, 0, &o) == 0;
    }
    sx_run_free(o);
    if (!ok) {
        unlink(L.tmp);
        sys_status(_("Couldn't read that file (msgunfmt: Slackware's gettext-tools)."));
        return;
    }
    L.busy = 1;
    install_po(a);
}

void languages_import(SxWidget *w, void *data)
{
    (void) data;
    if (L.busy)
        return;
    const char *home = getenv("HOME");
    char start[1024];
    struct stat st;
    snprintf(start, sizeof start, "%s/Downloads", home ? home : "");
    if (stat(start, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, import_chosen, NULL) >= 0)
        L.busy = 1;
}
