/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The browsers' extensions. Chromium's family (Chromium, Google Chrome, Brave, Vivaldi):
 *
 *   installed      ~/.config/<browser>/<profile>/Extensions/<id>/<version>/manifest.json: the name
 *                  (from _locales when it says __MSG_…__), the version, the permissions
 *   who put it     a file <id>.json in the browser's "external extensions" folders
 *                  (/usr/share/chromium/extensions …) means a package did, and the browser installed
 *                  it by itself: the package is looked up in the package lists (Slackware, dpkg,
 *                  pacman). Otherwise you did.
 *   on or off      <profile>/Preferences: extensions.settings.<id>.disable_reasons (a list, or a
 *                  number in older ones): none = on, 1 = you switched it off, others = the browser did
 *                  (a policy, a newer version waiting for your OK …). Only read, never written: the
 *                  browser owns that file.
 *   blocked        listed in ExtensionInstallBlocklist in a file of the browser's managed policies
 *                  (the .json files in /etc/chromium/policies/managed): the browser switches it off and never
 *                  installs it again. slynx-roothelper writes slynx.json there (Block / Unblock).
 *
 * Mozilla's family (Firefox, LibreWolf, Waterfox, Thunderbird): each profile's extensions.json, its
 * add-ons of type "extension" but the browser's own (app-builtin, app-system-defaults …): the name
 * (defaultLocale), the version, on or off (active; userDisabled: you), who put it (app-profile: you;
 * another place: what installed that file), what it may do (userPermissions: permissions, origins).
 * Blocked: Firefox's /etc/firefox/policies/policies.json, ExtensionSettings.<id>.installation_mode
 * "blocked" (Mozilla's documented place); slynx-roothelper writes it there and keeps the ones it
 * blocked in /etc/slynx/firefox-blocked. The others' policy places aren't documented (Vivaldi reads
 * Chromium's or Chrome's, LibreWolf and Waterfox their own): no Block for them, said so.
 *
 * What it may do is said in words, the risky things first ("reads and changes every page"). */
#define _GNU_SOURCE
#include "browsers.h"
#include "fits.h"
#include "json.h"
#include <dirent.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

const Browser BROWSERS[] = {
    { "chromium", "Chromium", "chromium", NULL, "/etc/chromium/policies/managed",
      { "/usr/share/chromium/extensions", "/usr/lib64/chromium/extensions", "/usr/lib/chromium/extensions" }, 0 },
    { "chrome", "Google Chrome", "google-chrome", NULL, "/etc/opt/chrome/policies/managed",
      { "/usr/share/google-chrome/extensions", "/opt/google/chrome/extensions" }, 0 },
    { "brave", "Brave", "BraveSoftware/Brave-Browser", NULL, "/etc/brave/policies/managed",
      { "/usr/share/brave/extensions" }, 0 },
    { "vivaldi", "Vivaldi", "vivaldi", NULL, NULL, { NULL }, 0 },
    { "firefox", "Firefox", ".mozilla/firefox", "mozilla/firefox", "/etc/firefox/policies", { NULL }, 1 },
    { "librewolf", "LibreWolf", ".librewolf", NULL, NULL, { NULL }, 1 },
    { "waterfox", "Waterfox", ".waterfox", NULL, NULL, { NULL }, 1 },
    { "thunderbird", "Thunderbird", ".thunderbird", NULL, NULL, { NULL }, 1 },
};

int browser_count(void)
{
    return (int) (sizeof BROWSERS / sizeof BROWSERS[0]);
}

const Browser *browser_by_key(const char *key)
{
    for (int i = 0; i < browser_count(); i++)
        if (!strcmp(BROWSERS[i].key, key))
            return &BROWSERS[i];
    return NULL;
}

int ext_valid_id(const char *id)
{
    if (strlen(id) != 32)
        return 0;
    for (const char *p = id; *p; p++)
        if (*p < 'a' || *p > 'p')
            return 0;
    return 1;
}

int ext_valid_moz_id(const char *id)
{
    size_t n = strlen(id);
    if (n < 3 || n > 120 || (!strchr(id, '@') && id[0] != '{'))
        return 0;
    for (const char *p = id; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("@._{}+-", *p)))
            return 0;
    return 1;
}

/* does the list file f hold the line want (exactly)? */
static int lists(const char *f, const char *want)
{
    FILE *fp = fopen(f, "r");
    if (!fp)
        return 0;
    char l[4096];
    int hit = 0;
    while (!hit && fgets(l, sizeof l, fp)) {
        l[strcspn(l, "\n")] = 0;
        hit = !strcmp(l, want);
    }
    fclose(fp);
    return hit;
}

/* rpm's database isn't text (Fedora, openSUSE): rpm -qf asks it, run directly (no shell), only when
 * the text lists didn't know the file; "" when rpm isn't there or no package has it */
static void package_of_rpm(const char *path, char *out, size_t n)
{
    int p[2];
    if (path[0] != '/' || pipe2(p, O_CLOEXEC) != 0)
        return;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
            dup2(nul, 0), dup2(nul, 2);
        execlp("rpm", "rpm", "-qf", "--queryformat", "%{NAME}-%{VERSION}-%{RELEASE}", "--", path, (char *) NULL);
        _exit(127);
    }
    close(p[1]);
    char buf[256];
    ssize_t k = pid > 0 ? read(p[0], buf, sizeof buf - 1) : -1;
    close(p[0]);
    int st = 0;
    if (pid > 0)
        waitpid(pid, &st, 0);
    if (k > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0) {
        buf[k] = 0;
        buf[strcspn(buf, "\n")] = 0;
        if (*buf && !strchr(buf, ' ') && !sx_fitsn(out, n, "%s", buf))   /* "file … is not owned by any package" has spaces */
            *out = 0;                                                       /* a cut name is another package */
    }
}

/* the package a file belongs to: Slackware's lists, dpkg's, pacman's, rpm's. Read here, line by line:
 * no shell (this file is also in slynx-roothelper, as root) */
static void package_of(const char *path, char *out, size_t n)
{
    *out = 0;
    static const struct { const char *glob; int rel; } WHERE[] = {
        { "/var/lib/pkgtools/packages/*", 1 }, { "/var/log/packages/*", 1 },   /* Slackware: no leading / */
        { "/var/lib/dpkg/info/*.list", 0 },                                       /* dpkg: the whole path */
        { "/var/lib/pacman/local/*/files", 1 },                                   /* pacman: no leading / */
    };
    for (size_t w = 0; w < sizeof WHERE / sizeof WHERE[0] && !*out; w++) {
        glob_t g;
        if (glob(WHERE[w].glob, 0, NULL, &g) != 0)
            continue;
        for (size_t i = 0; i < g.gl_pathc && !*out; i++) {
            if (!lists(g.gl_pathv[i], WHERE[w].rel ? path + 1 : path))
                continue;
            char l[1024];
            snprintf(l, sizeof l, "%s", g.gl_pathv[i]);
            if (strstr(l, "/pacman/local/"))            /* …/local/NAME-VER-REL/files */
                *strrchr(l, '/') = 0;
            else if (strstr(l, "/dpkg/info/"))          /* …/info/NAME[:arch].list */
                *strrchr(l, '.') = 0;
            if (!sx_fitsn(out, n, "%s", strrchr(l, '/') ? strrchr(l, '/') + 1 : l))
                *out = 0;
        }
        globfree(&g);
    }
    if (!*out)
        package_of_rpm(path, out, n);
}

static SxJson *read_json(const char *path)
{
    return sx_json_read_file(path, NULL);
}

static const char *jstr(SxJson *o, const char *key)
{
    return sx_json_str(sx_json_get(o, key));
}

/* "__MSG_extName__" → the text from _locales (en, en_US or the default one) */
static void message(const char *dir, SxJson *man, const char *text, char *out, size_t n)
{
    snprintf(out, n, "%s", text ? text : "");
    if (!text || strncmp(text, "__MSG_", 6))
        return;
    char key[100];
    snprintf(key, sizeof key, "%s", text + 6);
    char *e = strstr(key, "__");
    if (e)
        *e = 0;
    const char *def = jstr(man, "default_locale");
    if (def && (!*def || strspn(def, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") != strlen(def)))
        def = NULL;                     /* a locale's name only: "../" would read another file */
    const char *locs[] = { "en", "en_US", "en_GB", def };
    for (int i = 0; i < 4; i++) {
        if (!locs[i])
            continue;
        char p[1200];
        if (!sx_fits(p, "%s/_locales/%s/messages.json", dir, locs[i]))
            continue;
        SxJson *m = read_json(p);
        if (!sx_json_is(m, SX_JSON_OBJECT)) {    /* missing, broken or not {…}: the next one */
            sx_json_free(m);
            continue;
        }
        for (size_t k = 0; k < sx_json_len(m); k++) {
            if (!strcasecmp(sx_json_key_at(m, k), key)) {
                const char *s = jstr(sx_json_at(m, k), "message");
                if (s) {
                    snprintf(out, n, "%s", s);
                    sx_json_free(m);
                    return;
                }
            }
        }
        sx_json_free(m);
    }
}

static void say(Ext *e, int risky, const char *text)
{
    for (int i = 0; i < e->n_what; i++)
        if (!strcmp(e->what[i] + (e->what[i][0] == '!'), text))
            return;
    if (e->n_what >= EXT_WHAT)
        return;
    if (risky) {                        /* the risky ones first */
        int at = 0;
        while (at < e->n_what && e->what[at][0] == '!')
            at++;
        memmove(e->what[at + 1], e->what[at], sizeof e->what[0] * (size_t) (e->n_what - at));
        snprintf(e->what[at], sizeof e->what[0], "!%s", text);
        e->risky = 1;
    } else {
        snprintf(e->what[e->n_what], sizeof e->what[0], "%.*s", (int) sizeof e->what[0] - 1, text);   /* shown */
    }
    e->n_what++;
}

static const struct { const char *perm; int risky; const char *text; } WORDS[] = {
    { "nativeMessaging", 1, "starts a program on your computer and talks to it" },
    { "debugger", 1, "full control of pages, as a developer has" },
    { "cookies", 1, "reads your cookies (the logins of sites)" },
    { "history", 1, "sees and changes your history" },
    { "webRequest", 1, "sees what the browser sends and gets" },
    { "webRequestBlocking", 1, "can change what the browser sends and gets" },
    { "desktopCapture", 1, "can record your screen" },
    { "tabCapture", 1, "can record your tabs" },
    { "clipboardRead", 1, "reads your clipboard" },
    { "proxy", 1, "can send your traffic elsewhere" },
    { "management", 1, "manages your other extensions" },
    { "privacy", 1, "changes your privacy settings" },
    { "geolocation", 1, "knows where you are" },
    { "tabs", 0, "sees your open tabs (addresses and titles)" },
    { "downloads", 0, "sees and manages your downloads" },
    { "bookmarks", 0, "sees and changes your bookmarks" },
    { "topSites", 0, "sees the sites you visit most" },
    { "clipboardWrite", 0, "writes to your clipboard" },
    { "notifications", 0, "shows notifications" },
    { "activeTab", 0, "changes a page when you use it there" },
    { "scripting", 0, "puts its own code into pages" },
    /* security review: these were missing, so the summary said less than the extension may do */
    { "userScripts", 1, "runs scripts of its own on pages" },
    { "declarativeNetRequestWithHostAccess", 1, "changes what the browser sends and gets on the sites it may read" },
    { "pageCapture", 1, "saves whole pages" },
    { "browsingData", 1, "deletes your browsing data" },
    { "contentSettings", 1, "changes what sites may use (camera, microphone, location …)" },
    { "declarativeNetRequest", 0, "blocks or changes requests by its own rules" },
    { "webNavigation", 0, "sees where you go" },
    { "sessions", 0, "sees recently closed tabs, and tabs on your other devices" },
};

static int all_sites(const char *m)
{
    return !strcmp(m, "<all_urls>") || !strcmp(m, "*://*/*") || !strcmp(m, "http://*/*") ||
           !strcmp(m, "https://*/*");
}

static void sites(Ext *e, SxJson *arr, char *some, size_t n)
{
    if (!sx_json_is(arr, SX_JSON_ARRAY))
        return;
    for (size_t i = 0; i < sx_json_len(arr); i++) {
        const char *m = sx_json_str(sx_json_at(arr, i));
        if (!m)
            continue;
        if (all_sites(m)) {
            say(e, 1, "reads and changes every page on every site");
        } else if (!strncmp(m, "file://", 7)) {    /* its "host" is empty: it was never said */
            say(e, 1, "reads files on your computer");
        } else if (strstr(m, "://") && strlen(some) + strlen(m) < n - 8) {
            const char *h = strstr(m, "://") + 3;
            char host[100];
            snprintf(host, sizeof host, "%.*s", (int) strcspn(h, "/"), h);
            if (!strstr(some, host))
                snprintf(some + strlen(some), n - strlen(some), "%s%s", *some ? ", " : "", host);
        }
    }
}

static void permissions(Ext *e, SxJson *man)
{
    char some[110] = "";
    SxJson *arr;
    const char *lists[] = { "permissions", "optional_permissions", "host_permissions" };
    for (int l = 0; l < 3; l++) {
        if (!sx_json_is(arr = sx_json_get(man, lists[l]), SX_JSON_ARRAY))
            continue;
        if (l != 1)
            sites(e, arr, some, sizeof some);
        for (size_t i = 0; i < sx_json_len(arr); i++) {
            const char *p = sx_json_str(sx_json_at(arr, i));
            for (size_t w = 0; p && w < sizeof WORDS / sizeof WORDS[0]; w++)
                if (!strcmp(p, WORDS[w].perm)) {
                    char t[120];
                    snprintf(t, sizeof t, "%s%s", WORDS[w].text, l == 1 ? " (if you allow it)" : "");
                    say(e, l == 1 ? 0 : WORDS[w].risky, t);
                }
        }
    }
    SxJson *cs = sx_json_get(man, "content_scripts");
    if (sx_json_is(cs, SX_JSON_ARRAY))
        for (size_t i = 0; i < sx_json_len(cs); i++)
            sites(e, sx_json_get(sx_json_at(cs, i), "matches"), some, sizeof some);
    if (*some) {
        char t[140];
        snprintf(t, sizeof t, "works on %s", some);
        say(e, 0, t);
    }
}

/* the policy file that blocks it, "" none */
static void blocked_by(const Browser *b, const char *id, char *out, size_t n)
{
    *out = 0;
    if (!b->policy)
        return;                         /* where it reads them isn't known */
    if (b->mozilla) {                   /* policies.json: policies.ExtensionSettings.<id> (or "*") */
        char f[400];
        snprintf(f, sizeof f, "%s/policies.json", b->policy);
        SxJson *o = read_json(f), *es = sx_json_get(sx_json_get(o, "policies"), "ExtensionSettings");
        const char *a = jstr(sx_json_get(es, id), "installation_mode"), *all = jstr(sx_json_get(es, "*"), "installation_mode");
        if ((a && !strcmp(a, "blocked")) || (!a && all && !strcmp(all, "blocked")))
            snprintf(out, n, "%.299s", f);
        sx_json_free(o);
        return;
    }
    char pat[400];
    snprintf(pat, sizeof pat, "%s/*.json", b->policy);
    glob_t g;
    if (glob(pat, 0, NULL, &g) != 0)
        return;
    for (size_t i = 0; i < g.gl_pathc && !*out; i++) {
        SxJson *o = read_json(g.gl_pathv[i]), *arr = sx_json_get(o, "ExtensionInstallBlocklist");
        for (size_t k = 0; k < sx_json_len(arr) && sx_json_is(arr, SX_JSON_ARRAY); k++) {
            const char *s = sx_json_str(sx_json_at(arr, k));
            if (s && (!strcmp(s, id) || !strcmp(s, "*")))
                snprintf(out, n, "%s", g.gl_pathv[i]);
        }
        sx_json_free(o);
    }
    globfree(&g);
}

/* from <profile>/Preferences: 0 on, 1 off by you, 2 off for another reason */
static int off_state(SxJson *prefs, const char *id)
{
    SxJson *e = sx_json_get(sx_json_get(sx_json_get(prefs, "extensions"), "settings"), id), *r;
    if (!e)
        return 0;
    if ((r = sx_json_get(e, "disable_reasons"))) {
        if (sx_json_is(r, SX_JSON_ARRAY)) {
            size_t n = sx_json_len(r);
            int user = 0;
            for (size_t i = 0; i < n; i++)
                user |= sx_json_int(sx_json_at(r, i), 0) == 1;
            return n == 0 ? 0 : user ? 1 : 2;
        }
        long long bits = sx_json_int(r, 0);
        return bits == 0 ? 0 : bits & 1 ? 1 : 2;
    }
    if ((r = sx_json_get(e, "state")))                    /* the oldest way: 1 on, 0 off */
        return sx_json_int(r, 0) == 0 ? 1 : 0;
    return 0;
}

static void one(const Browser *b, const char *profile, const char *extdir, const char *id, Ext *e)
{
    memset(e, 0, sizeof *e);
    e->b = b;
    snprintf(e->profile, sizeof e->profile, "%s", profile);
    snprintf(e->id, sizeof e->id, "%s", id);
    /* the newest version folder */
    char pat[1200];
    if (!sx_fits(pat, "%s/%s/*/manifest.json", extdir, id))
        return;
    glob_t g;
    if (glob(pat, 0, NULL, &g) == 0 && g.gl_pathc) {
        /* the newest version: compared as versions, not as text ("1.10_0" is after "1.9_0") */
        const char *man_path = g.gl_pathv[0];
        for (size_t i = 1; i < g.gl_pathc; i++)
            if (strverscmp(g.gl_pathv[i], man_path) > 0)
                man_path = g.gl_pathv[i];
        char dir[1200];
        snprintf(dir, sizeof dir, "%s", man_path);
        *strrchr(dir, '/') = 0;
        SxJson *man = read_json(man_path);
        if (man) {
            message(dir, man, jstr(man, "name"), e->name, sizeof e->name);
            snprintf(e->version, sizeof e->version, "%s", jstr(man, "version") ? jstr(man, "version") : "");
            permissions(e, man);
            sx_json_free(man);
        }
    }
    globfree(&g);
    if (!*e->name)
        snprintf(e->name, sizeof e->name, "%s", id);
    for (int i = 0; i < 4 && b->external[i]; i++) {
        char f[600];
        snprintf(f, sizeof f, "%s/%s.json", b->external[i], id);
        if (access(f, F_OK) == 0) {
            char pkg[200];
            package_of(f, pkg, sizeof pkg);
            if (*pkg)
                snprintf(e->by, sizeof e->by, "the package %.150s", pkg);
            else
                snprintf(e->by, sizeof e->by, "a file the system has: %s", f);
            break;
        }
    }
    blocked_by(b, id, e->blocked_in, sizeof e->blocked_in);
    e->blocked = *e->blocked_in != 0;
}

/* ---- Mozilla's family ---- */
/* the browser's own add-ons (part of it, not installed): not listed */
static int moz_own(const char *loc)
{
    return !loc || !strcmp(loc, "app-builtin") || !strcmp(loc, "app-system-defaults") ||
           !strcmp(loc, "app-system-addons") || !strcmp(loc, "app-temporary");
}

static void moz_perms(Ext *e, SxJson *up)
{
    char some[110] = "";
    sites(e, sx_json_get(up, "origins"), some, sizeof some);
    SxJson *arr = sx_json_get(up, "permissions");
    for (size_t i = 0; i < sx_json_len(arr) && sx_json_is(arr, SX_JSON_ARRAY); i++) {
        const char *p = sx_json_str(sx_json_at(arr, i));
        if (p && all_sites(p))
            say(e, 1, "reads and changes every page on every site");
        for (size_t w = 0; p && w < sizeof WORDS / sizeof WORDS[0]; w++)
            if (!strcmp(p, WORDS[w].perm))
                say(e, WORDS[w].risky, WORDS[w].text);
    }
    if (*some) {
        char t[140];
        snprintf(t, sizeof t, "works on %s", some);
        say(e, 0, t);
    }
}

/* where its profiles are: k 0 under your home, 1 its new place under ~/.config (both may be there); 0: no such place */
static int moz_root(const Browser *b, int k, const char *home, const char *conf, char *out, size_t n)
{
    if (k && !b->moved)
        return 0;
    char first[900];
    struct stat x, y;
    snprintf(first, sizeof first, "%s/%s", home ? home : ".", b->config);
    snprintf(out, n, "%s/%s", k ? conf : home ? home : ".", k ? b->moved : b->config);
    return !k || stat(first, &x) != 0 || stat(out, &y) != 0 || x.st_dev != y.st_dev || x.st_ino != y.st_ino;    /* one a link to the other: once */
}

static int moz_list(const Browser *b, const char *base, Ext *out, int n, int max)
{
    DIR *d = opendir(base);
    if (!d)
        return n;
    struct dirent *p;
    while ((p = readdir(d)) && n < max) {
        if (p->d_name[0] == '.')
            continue;
        char f[1300];
        snprintf(f, sizeof f, "%s/%.255s/extensions.json", base, p->d_name);
        SxJson *o = read_json(f), *addons = sx_json_get(o, "addons");
        for (size_t i = 0; i < sx_json_len(addons) && n < max; i++) {
            SxJson *a = sx_json_at(addons, i);
            const char *id = jstr(a, "id"), *type = jstr(a, "type"), *loc = jstr(a, "location");
            if (!id || !type || strcmp(type, "extension") || moz_own(loc) || !ext_valid_moz_id(id))
                continue;
            Ext *e = &out[n++];
            memset(e, 0, sizeof *e);
            e->b = b;
            const char *dot = strchr(p->d_name, '.');      /* "7snfqgrl.default-release": its name */
            snprintf(e->profile, sizeof e->profile, "%s", dot ? dot + 1 : p->d_name);
            snprintf(e->id, sizeof e->id, "%s", id);
            const char *name = jstr(sx_json_get(a, "defaultLocale"), "name");
            snprintf(e->name, sizeof e->name, "%s", name ? name : id);
            snprintf(e->version, sizeof e->version, "%s", jstr(a, "version") ? jstr(a, "version") : "");
            int active = sx_json_bool(sx_json_get(a, "active"), 1);
            e->off = active ? 0 : sx_json_bool(sx_json_get(a, "userDisabled"), 0) ? 1 : 2;
            if (strcmp(loc, "app-profile")) {   /* not yours: what put the file there */
                const char *path = jstr(a, "path");
                char pkg[200] = "";
                if (path)
                    package_of(path, pkg, sizeof pkg);
                if (*pkg)
                    snprintf(e->by, sizeof e->by, "the package %.150s", pkg);
                else
                    snprintf(e->by, sizeof e->by, "a file the system has: %.600s", path ? path : loc);
            }
            moz_perms(e, sx_json_get(a, "userPermissions"));
            blocked_by(b, id, e->blocked_in, sizeof e->blocked_in);
            e->blocked = *e->blocked_in != 0;
        }
        sx_json_free(o);
    }
    closedir(d);
    return n;
}

int ext_blocked_by_slynx(const Ext *e)
{
    if (!e->blocked || !e->b->policy)
        return 0;
    char ours[400];
    if (!e->b->mozilla) {
        snprintf(ours, sizeof ours, "%s/slynx.json", e->b->policy);
        return !strcmp(e->blocked_in, ours);
    }
    snprintf(ours, sizeof ours, "%s/policies.json", e->b->policy);
    return !strcmp(e->blocked_in, ours) && lists(FIREFOX_BLOCKS, e->id);
}

int ext_list(Ext *out, int max)
{
    /* its own, not libslynx's sx_config_path: this file is also in slynx-roothelper (no libslynx) */
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char base[600];
    if (x && *x)
        snprintf(base, sizeof base, "%s", x);
    else
        snprintf(base, sizeof base, "%s/.config", h ? h : ".");
    int n = 0;
    for (int b = 0; b < browser_count(); b++) {
        if (BROWSERS[b].mozilla) {
            char place[900];
            for (int k = 0; k < 2; k++)
                if (moz_root(&BROWSERS[b], k, h, base, place, sizeof place))
                    n = moz_list(&BROWSERS[b], place, out, n, max);
            continue;
        }
        char root[900];
        snprintf(root, sizeof root, "%s/%s", base, BROWSERS[b].config);
        DIR *d = opendir(root);
        if (!d)
            continue;
        struct dirent *p;
        while ((p = readdir(d))) {
            if (strcmp(p->d_name, "Default") && strncmp(p->d_name, "Profile ", 8))
                continue;
            char ed[1200], pf[1200];
            snprintf(ed, sizeof ed, "%s/%s/Extensions", root, p->d_name);
            DIR *x2 = opendir(ed);
            if (!x2)
                continue;
            snprintf(pf, sizeof pf, "%s/%s/Preferences", root, p->d_name);
            SxJson *prefs = read_json(pf);
            struct dirent *q;
            while ((q = readdir(x2)) && n < max)
                if (ext_valid_id(q->d_name)) {
                    one(&BROWSERS[b], p->d_name, ed, q->d_name, &out[n]);
                    out[n++].off = off_state(prefs, q->d_name);
                }
            sx_json_free(prefs);
            closedir(x2);
        }
        closedir(d);
    }
    return n;
}

/* the newest change in what ext_list reads: each profile's Preferences and Extensions folder, the
 * policy folders and their files, the folders packages put extensions into. Only stat(), so the
 * page can ask whenever it's looked at again */
static void newest(const char *path, long long *t)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        long long v = (long long) st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
        if (v > *t)
            *t = v;
    }
}

static void newest_in(const char *dir, long long *t)
{
    newest(dir, t);
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    char p[1400];
    while ((e = readdir(d)))
        if (e->d_name[0] != '.' && snprintf(p, sizeof p, "%s/%s", dir, e->d_name) < (int) sizeof p)
            newest(p, t);
    closedir(d);
}

long long ext_stamp(void)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char base[600];
    if (x && *x)
        snprintf(base, sizeof base, "%s", x);
    else
        snprintf(base, sizeof base, "%s/.config", h ? h : ".");
    long long t = 0;
    for (int b = 0; b < browser_count(); b++) {
        char root[900], p[1300];
        if (BROWSERS[b].policy)
            newest_in(BROWSERS[b].policy, &t);
        if (BROWSERS[b].mozilla) {      /* each profile's extensions.json */
            for (int k = 0; k < 2; k++) {
                DIR *md = moz_root(&BROWSERS[b], k, h, base, root, sizeof root) ? opendir(root) : NULL;
                struct dirent *me;
                while (md && (me = readdir(md)))
                    if (me->d_name[0] != '.' && snprintf(p, sizeof p, "%s/%.255s/extensions.json", root, me->d_name) < (int) sizeof p)
                        newest(p, &t);
                if (md)
                    closedir(md);
            }
            continue;
        }
        snprintf(root, sizeof root, "%s/%s", base, BROWSERS[b].config);
        for (int k = 0; k < 4 && BROWSERS[b].external[k]; k++)
            newest_in(BROWSERS[b].external[k], &t);
        DIR *d = opendir(root);
        if (!d)
            continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            if (strcmp(e->d_name, "Default") && strncmp(e->d_name, "Profile ", 8))
                continue;
            snprintf(p, sizeof p, "%s/%s/Preferences", root, e->d_name);
            newest(p, &t);
            snprintf(p, sizeof p, "%s/%s/Extensions", root, e->d_name);
            newest(p, &t);
        }
        closedir(d);
    }
    return t;
}
