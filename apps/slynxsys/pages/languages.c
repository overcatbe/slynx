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
#include <langinfo.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define REPO_API "https://api.github.com/repos/overcatbe/slynx/contents/extras/languages"
#define REPO_RAW "https://raw.githubusercontent.com/overcatbe/slynx/main/extras/languages/"
#define MAX_GET 16

static const struct { const char *code, *name; } KNOWN[] = {
    { "en_GB", "English (UK)" }, { "en_US", "English (US)" },
    { "de_DE", "Deutsch" }, { "el_GR", "Ελληνικά" }, { "es_ES", "Español" },
    { "pirate", "Pirate" },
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
    return 0;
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
    char stem[32];
    snprintf(stem, sizeof stem, "%.*s", dot ? (int) (dot - base) : 0, base);
    snprintf(L.code, sizeof L.code, "%s", sx_language_file(stem));      /* de.po: de_DE */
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

/* ---- the locale: formats for the whole session (slynx-session: eval "$(slynxsys --locale-env)") ---- */
static int locale_exists(const char *name)
{
    locale_t l = newlocale(LC_ALL_MASK, name, (locale_t) 0);
    if (l)
        freelocale(l);
    return l != (locale_t) 0;
}

/* "Greek, Greece (el_GR.UTF-8)": how a locale is shown and kept */
static void locale_label(const char *code, char *out, size_t n)
{
    locale_t l = newlocale(LC_ALL_MASK, code, (locale_t) 0);
    const char *lang = l ? nl_langinfo_l(_NL_IDENTIFICATION_LANGUAGE, l) : "";
    const char *terr = l ? nl_langinfo_l(_NL_IDENTIFICATION_TERRITORY, l) : "";
    if (lang && *lang && terr && *terr)
        snprintf(out, n, "%s, %s (%s)", lang, terr, code);
    else
        snprintf(out, n, "%s", code);
    if (l)
        freelocale(l);
}

/* The locales to pick from: those of slynx's own languages, and the one set or the system's when that's
 * another one (de_AT, sr_RS), so nobody loses theirs. The setting's value is the code; one kept as a
 * label before ("Greek, Greece (el_GR.UTF-8)") stays as it is. *dflt: the system's. values, names: 7 */
int locales_list(const char **values, const char **names, const char **dflt)
{
    static const char *const OWN[][2] = { { "en_GB.UTF-8", "en_GB" }, { "en_US.UTF-8", "en_US" }, { "de_DE.UTF-8", "de_DE" },
                                          { "el_GR.UTF-8", "el_GR" }, { "es_ES.UTF-8", "es_ES" } };
    static char kept[160], code[2][128], label[2][512];
    const char *set = sx_setting_get("language", "locale"), *sys = getenv("LANG");
    int n = 0, at[2] = { -1, -1 };
    snprintf(kept, sizeof kept, "%s", set ? set : "");
    sx_locale_chosen(code[0], sizeof code[0]);              /* [0] the one set, [1] the system's */
    snprintf(code[1], sizeof code[1], "%s", sys && *sys ? sys : "C");
    for (int i = 0; i < 2; i++) {
        char *u = strstr(code[i], ".utf8");
        if (u)
            snprintf(u, sizeof code[i] - (size_t) (u - code[i]), ".UTF-8");
    }
    for (size_t k = 0; k < sizeof OWN / sizeof OWN[0]; k++) {
        int mine = !strcmp(OWN[k][0], code[0]);
        if (!mine && strcmp(OWN[k][0], code[1]) && !locale_exists(OWN[k][0]))
            continue;
        for (int i = 0; i < 2; i++)
            if (!strcmp(OWN[k][0], code[i]))
                at[i] = n;
        values[n] = mine ? kept : OWN[k][0], names[n++] = language_name(OWN[k][1]);
    }
    for (int i = 0; i < 2; i++) {
        if (at[i] >= 0 || !*code[i])
            continue;
        if (i && !strcmp(code[0], code[1])) {
            at[1] = at[0];
            continue;
        }
        locale_label(code[i], label[i], sizeof label[i]);
        at[i] = n;
        values[n] = i ? code[1] : kept, names[n++] = label[i];
    }
    if (!*code[0] && *kept)             /* "system", or nonsense: the system's is what counts */
        values[at[1]] = kept;
    *dflt = values[at[1]];
    return n;
}

/* the locale for dates when they're in slynx's language: that language in the locale's country if
 * there is one (de_AT), English: en_GB (European order), else the language's first */
/* first installed UTF-8 locale for a 2-letter language (prefers de_DE, es_ES … when present) */
static int first_locale_for(const char *lang, char *out, size_t n)
{
    size_t l = strlen(lang);
    if (!l || l > 8)
        return 0;
    char same[32];
    if (!strcmp(lang, "el") && locale_exists("el_GR.UTF-8")) {
        snprintf(out, n, "el_GR.UTF-8");
        return 1;
    }
    if (l == 2) {
        snprintf(same, sizeof same, "%s_%c%c.UTF-8", lang,
                 (char) (lang[0] >= 'a' && lang[0] <= 'z' ? lang[0] - 'a' + 'A' : lang[0]),
                 (char) (lang[1] >= 'a' && lang[1] <= 'z' ? lang[1] - 'a' + 'A' : lang[1]));
        if (locale_exists(same)) {
            snprintf(out, n, "%s", same);
            return 1;
        }
    }
    char *argv[] = { "locale", "-a", NULL }, *text = NULL;
    if (sx_run(argv, NULL, NULL, 0, &text) != 0 || !text) {
        sx_run_free(text);
        return 0;
    }
    char line[256];
    int ok = 0;
    for (const char *p = text; !ok && sx_next_line(&p, line, sizeof line);) {
        size_t len = strlen(line);
        if (len <= l + 6 || strncmp(line, lang, l) || line[l] != '_' || strcmp(line + len - 5, ".utf8") || strchr(line, ' '))
            continue;
        snprintf(out, n, "%.*s.UTF-8", (int) (len - 5), line);
        ok = locale_exists(out);
    }
    sx_run_free(text);
    return ok;
}

/* the locale for dates when they're in slynx's language: that language in the locale's country if
 * there is one, one with a country as it is (de_DE, en_GB), wienerisch → de_AT,
 * else the language's first installed UTF-8 locale. 1: found a glibc locale for lang; 0: none */
static int dates_locale(const char *lang, const char *loc, char *out, size_t n)
{
    const char *eff = !strcmp(lang, "wienerisch") ? "de_AT" : lang;
    char terr[16] = "", try[64];
    const char *u = strchr(loc, '_');
    if (u)
        snprintf(terr, sizeof terr, "%.*s", (int) strcspn(u + 1, ".@"), u + 1);
    snprintf(out, n, "%s", loc);
    if (strchr(eff, '_')) {
        snprintf(try, sizeof try, "%s.UTF-8", eff);
        if (locale_exists(try)) {
            snprintf(out, n, "%s", try);
            return 1;
        }
        if (!strcmp(eff, "en_GB")) {
            static const char *const EN[] = { "en_IE.UTF-8", "en_US.UTF-8" };
            for (size_t i = 0; i < 2; i++)
                if (locale_exists(EN[i])) {
                    snprintf(out, n, "%s", EN[i]);
                    return 1;
                }
        }
        char base[16];
        snprintf(base, sizeof base, "%.*s", (int) strcspn(eff, "_"), eff);
        return first_locale_for(base, out, n);
    }
    snprintf(try, sizeof try, "%s_%s.UTF-8", eff, terr);
    if (*terr && locale_exists(try)) {
        snprintf(out, n, "%s", try);
        return 1;
    }
    return first_locale_for(eff, out, n);
}

/* the system's LANG, normalised to .UTF-8 */
static void system_locale(char *out, size_t n)
{
    const char *e = getenv("LANG");
    snprintf(out, n, "%s", e ? e : "");
    char *u = strstr(out, ".utf8");
    if (u)
        snprintf(u, n - (size_t) (u - out), ".UTF-8");
}

/* the shell lines slynx-session runs at login: the locale's formats for every program in it */
int languages_env(void)
{
    char lang[32], loc[64], base[64], target[64];
    sx_language_resolved(lang, sizeof lang);
    sx_locale_chosen(loc, sizeof loc);
    char chain[80];
    sx_language_chain(lang, chain, sizeof chain);
    printf("export LANGUAGE='%s'\n", chain);
    int have = *loc && locale_exists(loc);
    if (have) {
        static const char *const CATS[] = { "LC_NUMERIC", "LC_MONETARY", "LC_PAPER", "LC_NAME", "LC_ADDRESS",
                                            "LC_TELEPHONE", "LC_MEASUREMENT", "LC_IDENTIFICATION" };
        for (size_t i = 0; i < sizeof CATS / sizeof CATS[0]; i++)
            printf("export %s='%s'\n", CATS[i], loc);
        snprintf(base, sizeof base, "%s", loc);
    } else {
        system_locale(base, sizeof base);
    }
    const char *d = sx_setting_get("language", "dates");
    if (d && !strcmp(d, "lang") && *base && dates_locale(lang, base, target, sizeof target))
        printf("export LC_TIME='%s'\n", target);
    else if (have)
        printf("export LC_TIME='%s'\n", loc);
    if (have) {
        const char *m = getenv("LANG"); /* no real locale for the messages: gettext would stay silent */
        if (!m || !*m || !strcmp(m, "C") || !strcmp(m, "POSIX"))
            printf("export LC_MESSAGES='%s'\n", loc);
    }
    return 0;
}

/* do the locale's and slynx's languages differ? (then the dates' choice matters) */
int languages_differ(void)
{
    char lang[32], loc[64], target[64];
    sx_language_resolved(lang, sizeof lang);
    sx_locale_chosen(loc, sizeof loc);
    if (!*loc || !locale_exists(loc))      /* none, or not installed: the system's */
        system_locale(loc, sizeof loc);
    return *loc && dates_locale(lang, loc, target, sizeof target) && strcmp(target, loc) != 0;
}
