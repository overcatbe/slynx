/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What `slackpkg upgrade-all` would do, worked out from slackpkg's own files (readable by anyone),
 * so the page needs no root to look:
 *
 *   installed        /var/lib/pkgtools/packages/<name>-<version>-<arch>-<build>
 *   available        /var/lib/slackpkg/pkglist: repository, name, version, arch, build, full name
 *                    (as of the last `slackpkg update`: its date is the file's)
 *   which one wins   slackpkg+'s rules from /etc/slackpkg/slackpkgplus.conf: PKGS_PRIORITY first,
 *                    then Slackware's own (slackware64, extra, patches), then REPOPLUS in its order;
 *                    testing and pasture only when asked for, so never here
 *   held             /etc/slackpkg/blacklist (patterns, as slackpkg reads them: on the name)
 *   security         /var/lib/slackpkg/ChangeLog.txt marks those "(* Security fix *)"
 *
 * The page only looks. Refreshing the list (slackpkg update) needs root: slynx-roothelper. */
#define _GNU_SOURCE
#include "fits.h"
#include "upd.h"
#include <dirent.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PKGLIST "/var/lib/slackpkg/pkglist"
#define CHANGELOG "/var/lib/slackpkg/ChangeLog.txt"

typedef struct {
    char repo[48], name[96], full[160];
} Avail;

/* name-version-arch-build → name */
static void name_of(const char *full, char *out, size_t n)
{
    if (!sx_fitsn(out, n, "%s", full)) {      /* a cut name is another package */
        *out = 0;
        return;
    }
    for (int k = 0; k < 3; k++) {
        char *d = strrchr(out, '-');
        if (!d)
            return;
        *d = 0;
    }
}

/* the repositories in the order slackpkg+ prefers them; lower = first */
static char ORDER[24][48];
static int N_ORDER;

static void add_order(const char *r)
{
    for (int i = 0; i < N_ORDER; i++)
        if (!strcmp(ORDER[i], r))
            return;
    if (N_ORDER < 24 && sx_fits(ORDER[N_ORDER], "%s", r))
        N_ORDER++;
}

/* "( multilib alienbob )" → each word, as pkglist names them (SLACKPKGPLUS_<name>) */
static void words(const char *v, int plus)
{
    char buf[512];
    snprintf(buf, sizeof buf, "%s", v);
    for (char *w = strtok(buf, " ()\t\n\"'"); w; w = strtok(NULL, " ()\t\n\"'")) {
        char r[64];
        snprintf(r, sizeof r, "%s%.40s", plus ? "SLACKPKGPLUS_" : "", w);
        add_order(r);
    }
}

static void read_order(void)
{
    N_ORDER = 0;
    char prio[600] = "", plus[600] = "";      /* as long as the line they come from */
    FILE *f = fopen("/etc/slackpkg/slackpkgplus.conf", "r");
    if (f) {
        char l[600];
        while (fgets(l, sizeof l, f)) {
            if (!strncmp(l, "PKGS_PRIORITY=", 14))
                snprintf(prio, sizeof prio, "%s", l + 14);
            else if (!strncmp(l, "REPOPLUS=", 9))
                snprintf(plus, sizeof plus, "%s", l + 9);
        }
        fclose(f);
    }
    /* PKGS_PRIORITY names repositories (or repo:package; only whole repositories here) */
    char p2[600];                       /* as long as prio */
    snprintf(p2, sizeof p2, "%s", prio);
    for (char *c = p2; *c; c++)
        if (*c == ':')
            *c = ' ';               /* repo:pkg: the repo counts, the rest isn't a repository */
    words(p2, 1);
    add_order("slackware64");
    add_order("patches");
    add_order("extra");
    words(plus, 1);
}

static int rank(const char *repo)
{
    for (int i = 0; i < N_ORDER; i++)
        if (!strcmp(ORDER[i], repo))
            return i;
    return -1;                      /* testing, pasture: not unless asked */
}

static regex_t BL[128];
static int N_BL;

static void read_blacklist(void)
{
    for (int i = 0; i < N_BL; i++)
        regfree(&BL[i]);
    N_BL = 0;
    FILE *f = fopen("/etc/slackpkg/blacklist", "r");
    if (!f)
        return;
    char l[300];
    while (N_BL < 128 && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        char *s = l;
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s || *s == '#')
            continue;
        char pat[320];
        snprintf(pat, sizeof pat, "^(%s)$", s);    /* slackpkg matches the whole name */
        if (regcomp(&BL[N_BL], pat, REG_EXTENDED | REG_NOSUB) == 0)
            N_BL++;
    }
    fclose(f);
}

static int held(const char *name)
{
    for (int i = 0; i < N_BL; i++)
        if (regexec(&BL[i], name, 0, NULL, 0) == 0)
            return 1;
    return 0;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(((const Avail *) a)->name, ((const Avail *) b)->name);
}

/* the ChangeLog entry for full (the lines under it), or just whether it's a security fix */
static int changelog_entry(const char *full, char *out, size_t n)
{
    if (out && n)
        *out = 0;
    FILE *f = fopen(CHANGELOG, "r");
    if (!f)
        return 0;
    char l[600], key[200];
    snprintf(key, sizeof key, "/%s.t", full);
    int in = 0, sec = 0;
    size_t k = 0;
    while (fgets(l, sizeof l, f)) {
        if (in) {
            /* the entry ends at the next package line or a separator */
            if (l[0] != ' ' && l[0] != '\t')
                break;
            if (strstr(l, "Security fix"))
                sec = 1;
            if (out && k + strlen(l) < n) {
                char *s = l;
                while (*s == ' ')
                    s++;
                k += (size_t) snprintf(out + k, n - k, "%s", s);
            }
        } else if (strstr(l, key)) {
            in = 1;
            if (strstr(l, "Security fix"))
                sec = 1;
            char *colon = strstr(l, ":  ");
            if (out && colon)
                k += (size_t) snprintf(out + k, n - k, "%s", colon + 3);
        }
    }
    fclose(f);
    if (out && k && out[k - 1] == '\n')
        out[k - 1] = 0;
    return sec;
}

void upd_changelog(const char *full, char *out, size_t n)
{
    changelog_entry(full, out, n);
}

/* the security fixes the ChangeLog names, read once: full names */
static char (*SEC)[160];
static int N_SEC;

static void read_security(void)
{
    N_SEC = 0;
    if (!SEC)
        SEC = calloc(2000, sizeof *SEC);
    FILE *f = fopen(CHANGELOG, "r");
    if (!f)
        return;
    char l[600], last[160] = "";
    while (fgets(l, sizeof l, f)) {
        if (l[0] != ' ' && l[0] != '\t') {
            /* "a/openssl-3.5.2-x86_64-1.txz:  Upgraded." */
            char *colon = strstr(l, ".t");
            char *slash = strchr(l, '/');
            last[0] = 0;
            if (colon && slash && slash < colon && strstr(l, ":  "))
                snprintf(last, sizeof last, "%.*s", (int) (colon - slash - 1), slash + 1);
        }
        if (*last && strstr(l, "Security fix") && N_SEC < 2000) {
            snprintf(SEC[N_SEC++], sizeof SEC[0], "%s", last);
            last[0] = 0;
        }
    }
    fclose(f);
}

static int is_security(const char *full)
{
    for (int i = 0; i < N_SEC; i++)
        if (!strcmp(SEC[i], full))
            return 1;
    return 0;
}

/* a package record's description, its first line: "expat: expat (C library for parsing XML)" gives
 * what's in the brackets, else what follows "name: " */
static void describe(const char *db, const char *file, const char *name, char *out, size_t n)
{
    out[0] = 0;
    char p[600], line[400];
    snprintf(p, sizeof p, "%s/%s", db, file);
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    int in = 0;
    size_t nl = strlen(name);
    for (int k = 0; k < 40 && fgets(line, sizeof line, f); k++) {
        if (!in) {
            in = !strncmp(line, "PACKAGE DESCRIPTION:", 20);
            continue;
        }
        if (strncmp(line, name, nl) || line[nl] != ':')
            break;
        char *t = line + nl + 1;
        t[strcspn(t, "\n")] = 0;
        while (*t == ' ')
            t++;
        char *o = strchr(t, '('), *c = o ? strrchr(o, ')') : NULL;
        if (o && c) {
            *c = 0;
            t = o + 1;
        }
        snprintf(out, n, "%s", t);
        break;
    }
    fclose(f);
}

int upd_list(Upd *out, int max, int *n, time_t *list_time)
{
    *n = 0;
    struct stat st;
    if (stat(PKGLIST, &st) != 0)
        return 0;
    *list_time = st.st_mtime;
    read_order();
    read_blacklist();
    read_security();
    /* what's available: the best one per name, by slackpkg+'s order */
    FILE *f = fopen(PKGLIST, "r");
    if (!f)
        return 0;
    int cap = 4096, na = 0;
    Avail *av = malloc(sizeof *av * (size_t) cap);
    char l[600];
    while (fgets(l, sizeof l, f)) {
        char repo[48], name[96], full[160];
        if (sscanf(l, "%47s %95s %*s %*s %*s %159s", repo, name, full) != 3 || rank(repo) < 0)
            continue;
        int at = -1;
        for (int i = na - 1; i >= 0 && i >= na - 64; i--)     /* the same name comes close together … */
            if (!strcmp(av[i].name, name))
                at = i;
        if (at < 0)
            for (int i = 0; i < na; i++)                       /* … or not: look everywhere */
                if (!strcmp(av[i].name, name)) {
                    at = i;
                    break;
                }
        if (at >= 0) {
            if (rank(repo) < rank(av[at].repo)) {
                snprintf(av[at].repo, sizeof av[at].repo, "%s", repo);
                snprintf(av[at].full, sizeof av[at].full, "%s", full);
            }
            continue;
        }
        if (na == cap) {
            cap *= 2;
            Avail *m = realloc(av, sizeof *av * (size_t) cap);
            if (!m)
                break;
            av = m;
        }
        snprintf(av[na].repo, sizeof av[na].repo, "%s", repo);
        snprintf(av[na].name, sizeof av[na].name, "%s", name);
        snprintf(av[na].full, sizeof av[na].full, "%s", full);
        na++;
    }
    fclose(f);
    qsort(av, (size_t) na, sizeof *av, by_name);
    /* what's installed, against it */
    const char *db = "/var/lib/pkgtools/packages";
    DIR *d = opendir(db);
    if (!d)
        d = opendir(db = "/var/log/packages");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && *n < max) {
            if (e->d_name[0] == '.')
                continue;
            char name[96];
            name_of(e->d_name, name, sizeof name);
            Avail key, *a;
            snprintf(key.name, sizeof key.name, "%s", name);
            a = bsearch(&key, av, (size_t) na, sizeof *av, by_name);
            if (!a || !strcmp(a->full, e->d_name))
                continue;           /* not in any repository, or the same */
            Upd *u = &out[(*n)++];
            snprintf(u->name, sizeof u->name, "%s", name);
            snprintf(u->have, sizeof u->have, "%s", e->d_name);
            snprintf(u->get, sizeof u->get, "%s", a->full);
            snprintf(u->repo, sizeof u->repo, "%s",
                     strncmp(a->repo, "SLACKPKGPLUS_", 13) ? a->repo : a->repo + 13);
            u->security = is_security(a->full);
            u->held = held(name);
            describe(db, e->d_name, name, u->desc, sizeof u->desc);
        }
        closedir(d);
    }
    free(av);
    return 1;
}
