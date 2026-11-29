/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The browsers' extensions (Chromium's family: Chromium, Google Chrome, Brave):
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
 * What it may do is said in words, the risky things first ("reads and changes every page"). */
#define _GNU_SOURCE
#include "browsers.h"
#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

const Browser BROWSERS[] = {
    { "chromium", "Chromium", "chromium", "/etc/chromium/policies/managed",
      { "/usr/share/chromium/extensions", "/usr/lib64/chromium/extensions", "/usr/lib/chromium/extensions" } },
    { "chrome", "Google Chrome", "google-chrome", "/etc/opt/chrome/policies/managed",
      { "/usr/share/google-chrome/extensions", "/opt/google/chrome/extensions" } },
    { "brave", "Brave", "BraveSoftware/Brave-Browser", "/etc/brave/policies/managed",
      { "/usr/share/brave/extensions" } },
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
        if (*buf && !strchr(buf, ' '))          /* "file … is not owned by any package" has spaces */
            snprintf(out, n, "%s", buf);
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
            snprintf(out, n, "%s", strrchr(l, '/') ? strrchr(l, '/') + 1 : l);
        }
        globfree(&g);
    }
    if (!*out)
        package_of_rpm(path, out, n);
}

static json_object *read_json(const char *path)
{
    return json_object_from_file(path);
}

static const char *jstr(json_object *o, const char *key)
{
    json_object *v;
    if (o && json_object_object_get_ex(o, key, &v) && json_object_is_type(v, json_type_string))
        return json_object_get_string(v);
    return NULL;
}

/* "__MSG_extName__" → the text from _locales (en, en_US or the default one) */
static void message(const char *dir, json_object *man, const char *text, char *out, size_t n)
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
        snprintf(p, sizeof p, "%s/_locales/%s/messages.json", dir, locs[i]);
        json_object *m = read_json(p);
        if (!m)
            continue;
        json_object_object_foreach(m, k, v) {
            if (!strcasecmp(k, key)) {
                const char *s = jstr(v, "message");
                if (s) {
                    snprintf(out, n, "%s", s);
                    json_object_put(m);
                    return;
                }
            }
        }
        json_object_put(m);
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
        snprintf(e->what[e->n_what], sizeof e->what[0], "%s", text);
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

static void sites(Ext *e, json_object *arr, char *some, size_t n)
{
    if (!arr || !json_object_is_type(arr, json_type_array))
        return;
    for (size_t i = 0; i < json_object_array_length(arr); i++) {
        const char *m = json_object_get_string(json_object_array_get_idx(arr, i));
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

static void permissions(Ext *e, json_object *man)
{
    char some[110] = "";
    json_object *arr;
    const char *lists[] = { "permissions", "optional_permissions", "host_permissions" };
    for (int l = 0; l < 3; l++) {
        if (!json_object_object_get_ex(man, lists[l], &arr) || !json_object_is_type(arr, json_type_array))
            continue;
        if (l != 1)
            sites(e, arr, some, sizeof some);
        for (size_t i = 0; i < json_object_array_length(arr); i++) {
            const char *p = json_object_get_string(json_object_array_get_idx(arr, i));
            for (size_t w = 0; p && w < sizeof WORDS / sizeof WORDS[0]; w++)
                if (!strcmp(p, WORDS[w].perm)) {
                    char t[120];
                    snprintf(t, sizeof t, "%s%s", WORDS[w].text, l == 1 ? " (if you allow it)" : "");
                    say(e, l == 1 ? 0 : WORDS[w].risky, t);
                }
        }
    }
    json_object *cs;
    if (json_object_object_get_ex(man, "content_scripts", &cs) && json_object_is_type(cs, json_type_array))
        for (size_t i = 0; i < json_object_array_length(cs); i++) {
            json_object *m;
            if (json_object_object_get_ex(json_object_array_get_idx(cs, i), "matches", &m))
                sites(e, m, some, sizeof some);
        }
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
    char pat[400];
    snprintf(pat, sizeof pat, "%s/*.json", b->policy);
    glob_t g;
    if (glob(pat, 0, NULL, &g) != 0)
        return;
    for (size_t i = 0; i < g.gl_pathc && !*out; i++) {
        json_object *o = read_json(g.gl_pathv[i]), *arr;
        if (o && json_object_object_get_ex(o, "ExtensionInstallBlocklist", &arr) &&
            json_object_is_type(arr, json_type_array))
            for (size_t k = 0; k < json_object_array_length(arr); k++) {
                const char *s = json_object_get_string(json_object_array_get_idx(arr, k));
                if (s && (!strcmp(s, id) || !strcmp(s, "*")))
                    snprintf(out, n, "%s", g.gl_pathv[i]);
            }
        if (o)
            json_object_put(o);
    }
    globfree(&g);
}

/* from <profile>/Preferences: 0 on, 1 off by you, 2 off for another reason */
static int off_state(json_object *prefs, const char *id)
{
    json_object *x, *set, *e, *r;
    if (!prefs || !json_object_object_get_ex(prefs, "extensions", &x) ||
        !json_object_object_get_ex(x, "settings", &set) || !json_object_object_get_ex(set, id, &e))
        return 0;
    if (json_object_object_get_ex(e, "disable_reasons", &r)) {
        if (json_object_is_type(r, json_type_array)) {
            int n = (int) json_object_array_length(r), user = 0;
            for (int i = 0; i < n; i++)
                user |= json_object_get_int(json_object_array_get_idx(r, i)) == 1;
            return n == 0 ? 0 : user ? 1 : 2;
        }
        int bits = json_object_get_int(r);
        return bits == 0 ? 0 : bits & 1 ? 1 : 2;
    }
    if (json_object_object_get_ex(e, "state", &r))        /* the oldest way: 1 on, 0 off */
        return json_object_get_int(r) == 0 ? 1 : 0;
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
    snprintf(pat, sizeof pat, "%s/%s/*/manifest.json", extdir, id);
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
        json_object *man = read_json(man_path);
        if (man) {
            message(dir, man, jstr(man, "name"), e->name, sizeof e->name);
            snprintf(e->version, sizeof e->version, "%s", jstr(man, "version") ? jstr(man, "version") : "");
            permissions(e, man);
            json_object_put(man);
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
            json_object *prefs = read_json(pf);
            struct dirent *q;
            while ((q = readdir(x2)) && n < max)
                if (ext_valid_id(q->d_name)) {
                    one(&BROWSERS[b], p->d_name, ed, q->d_name, &out[n]);
                    out[n++].off = off_state(prefs, q->d_name);
                }
            if (prefs)
                json_object_put(prefs);
            closedir(x2);
        }
        closedir(d);
    }
    return n;
}
