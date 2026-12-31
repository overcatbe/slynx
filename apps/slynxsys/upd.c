/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What `slackpkg upgrade-all` would do, worked out from slackpkg's own files (readable by anyone),
 * so the page needs no root to look:
 *
 *   installed        /var/lib/pkgtools/packages/<name>-<version>-<arch>-<build>
 *   available        /var/lib/slackpkg/pkglist: repository, name, version, arch, build, full name
 *                    (as of the last `slackpkg update`: its date is the file's)
 *   which one wins   slackpkg+'s rules from /etc/slackpkg/slackpkgplus.conf: PKGS_PRIORITY first,
 *                    then Slackware's own as slackpkg.conf's PRIORITY has them (patches before
 *                    slackware64, or a release's fixes would never show), then REPOPLUS in its order;
 *                    testing and pasture only when asked for, so never here
 *   held             /etc/slackpkg/blacklist (patterns, as slackpkg reads them: on the name)
 *   security         /var/lib/slackpkg/ChangeLog.txt marks those "(* Security fix *)"
 *   new              what slackpkg install-new brings: the ChangeLog's Added, Split, Renamed, Moved,
 *                    Name change, Switched (its install-new.awk) and its own few names, available
 *                    and not installed; the description from PACKAGES.TXT
 *
 *   SlackBuilds      sbopkg: /etc/sbopkg/sbopkg.conf's REPO_ROOT, REPO_NAME, REPO_BRANCH; repos.d
 *                    says whether that repository is rsync (its copy in ROOT/NAME/BRANCH) or git
 *                    (ROOT/NAME); each _SBo package against its <category>/<name>/<name>.info
 *                    VERSION and its SlackBuild's BUILD
 *                    sbotools (when sboupgrade is installed): SBO_HOME/repo from
 *                    /etc/sbotools/sbotools.conf (/var/lib/sbotools/repo), LOCAL_OVERRIDES first;
 *                    the same comparing. Each tool only when found; with both, a package once
 *
 * The page only looks. Refreshing the list (slackpkg update) needs root: slynx-roothelper. */
#define _GNU_SOURCE
#include "fits.h"
#include "upd.h"
#include "slynx.h"
#include <dirent.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PKGLIST "/var/lib/slackpkg/pkglist"
#define CHANGELOG "/var/lib/slackpkg/ChangeLog.txt"
#define PACKAGES "/var/lib/slackpkg/PACKAGES.TXT"

typedef struct {
    char repo[48], name[96], full[160];
    char path[160], ext[8];         /* where it lies under its mirror (./slackware64/a), txz */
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
    char prio[600] = "", plus[600] = "", own[600] = "";     /* as long as the line they come from */
    FILE *f = fopen("/etc/slackpkg/slackpkg.conf", "r");
    if (f) {
        char l[600];
        while (fgets(l, sizeof l, f))
            if (!strncmp(l, "PRIORITY=", 9))
                snprintf(own, sizeof own, "%.*s", (int) strcspn(l + 9, "#"), l + 9);
        fclose(f);
    }
    f = fopen("/etc/slackpkg/slackpkgplus.conf", "r");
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
    for (char *w = strtok(own, " ()\t\n\"'"); w; w = strtok(NULL, " ()\t\n\"'")) {
        if (!strcmp(w, "%PKGMAIN")) {
            add_order("slackware64");
            add_order("slackware");     /* 32 bit */
        } else if (strcmp(w, "pasture") && strcmp(w, "testing") && !strchr(w, ':'))
            add_order(w);
    }
    add_order("patches");               /* those it doesn't name, and all without a slackpkg.conf */
    add_order("slackware64");
    add_order("slackware");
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
            if (out && n && k >= n)
                k = n - 1;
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

static void sec_add(const char *full)
{
    if (N_SEC < 2000)
        snprintf(SEC[N_SEC++], sizeof SEC[0], "%.159s", full);
}

/* built from the same source, as far as the names say: one version & one first word (kernel-huge-5.15.227 &
 * kernel-source-5.15.227; every python-… & perl-… has that word, it says nothing) or one name in the other (glibc-2.33 &
 * aaa_glibc-solibs-2.33). xorg-server's parts have versions of their own */
static int same_source(const char *a, const char *b)
{
    char na[160], nb[160];
    name_of(a, na, sizeof na), name_of(b, nb, sizeof nb);
    size_t la = strlen(na), lb = strlen(nb), wa = strcspn(na, "-"), wb = strcspn(nb, "-");
    if (!la || !lb || a[la] != '-' || b[lb] != '-')
        return 0;
    if (!strncmp(na, "xorg-server", 11) && !strncmp(nb, "xorg-server", 11))
        return 1;
    const char *va = a + la + 1, *vb = b + lb + 1;
    size_t n = strcspn(va, "-");
    if (n != strcspn(vb, "-") || strncmp(va, vb, n))
        return 0;
    if (wa == wb && !strncmp(na, nb, wa))
        return strncmp(na, "python-", 7) && strncmp(na, "python3-", 8) && strncmp(na, "perl-", 5);
    return strstr(na, nb) || strstr(nb, na);
}

/* the ChangeLog often names several packages in a row & writes the text under the last one. It is for those built with
 * it; the others above have nothing to do with it */
static void read_security(void)
{
    N_SEC = 0;
    if (!SEC)
        SEC = calloc(2000, sizeof *SEC);
    FILE *f = fopen(CHANGELOG, "r");
    if (!f || !SEC) {
        if (f)
            fclose(f);
        return;
    }
    char l[600], row[64][160];
    int n = 0, text = 0, told = 0;          /* row: those since the last text, the newest at the end */
    while (fgets(l, sizeof l, f)) {
        if (l[0] != ' ' && l[0] != '\t') {
            /* "a/openssl-3.5.2-x86_64-1.txz:  Upgraded.", "patches/packages/openssl-1.1.1za-x86_64-1_slack15.0.txz:  …" */
            char *colon = strstr(l, ":  "), *slash = NULL, *dot = NULL;
            if (colon) {
                *colon = 0;
                slash = strrchr(l, '/'), dot = strrchr(l, '.');
            }
            if (text || !slash || dot < slash || dot[1] != 't')
                n = text = told = 0;
            if (slash && dot > slash && dot[1] == 't') {
                if (n == 64)
                    memmove(row, row + 1, sizeof row - sizeof row[0]), n--;
                snprintf(row[n++], sizeof row[0], "%.*s", (int) (dot - slash - 1), slash + 1);
                if (strstr(colon + 1, "Security fix"))
                    sec_add(row[n - 1]), told = 1;
            }
            continue;
        }
        text = 1;
        if (n && !told && strstr(l, "Security fix")) {
            told = 1;
            sec_add(row[n - 1]);
            for (int i = 0; i < n - 1; i++)
                if (same_source(row[i], row[n - 1]))
                    sec_add(row[i]);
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

/* ---- new packages, as slackpkg install-new finds them ---- */
#define NEW_WORDS "([Aa]dded|[Ss]plit|[Rr]enamed|[Mm]oved|[Nn]ame [Cc]hange|NAME CHANGE|[Ss]witched)"
#define SERIES "(a|ap|d|e|f|k|kde|kdei|l|mac|n|t|tcl|x|xap|xfce|y)"

/* "d/wasm-component-ld-0.5.31-x86_64-1.txz:" → "wasm-component-ld" (as install-new.awk) */
static void new_name(const char *field, char *out, size_t n)
{
    const char *slash = strrchr(field, '/');
    char f[200];
    snprintf(f, sizeof f, "%s", slash ? slash + 1 : field);
    int dashes = 0;
    for (char *p = f; *p; p++)
        dashes += *p == '-';
    if (dashes >= 3) {
        for (int k = 0; k < 3; k++)
            *strrchr(f, '-') = 0;
    } else {
        f[strcspn(f, ":")] = 0;
    }
    snprintf(out, n, "%.*s", (int) n - 1, f);
}

static int in_sorted(char (*names)[96], int n, const char *name)
{
    return bsearch(name, names, (size_t) n, sizeof *names, (int (*)(const void *, const void *)) strcmp) != NULL;
}

static void add_new(Upd *out, int max, int *n, Avail *av, int na, char (*inst)[96], int n_inst)
{
    static const char *const ALWAYS[] = { "dialog", "aaa_terminfo", "fontconfig", "ntfs-3g", "ghostscript",
                                          "wqy-zenhei-font-ttf", "xbacklight", "xf86-video-geode" };
    regex_t one, patch, open_, word;
    if (regcomp(&one, "^" SERIES "/[A-Za-z0-9_+.-]+:.* " NEW_WORDS, REG_EXTENDED | REG_NOSUB) ||
        regcomp(&patch, "^patches/packages/[A-Za-z0-9_+.-]+:.* " NEW_WORDS, REG_EXTENDED | REG_NOSUB) ||
        regcomp(&open_, "^" SERIES "/[A-Za-z0-9_+.-]+: *$", REG_EXTENDED | REG_NOSUB) ||
        regcomp(&word, "^ *" NEW_WORDS, REG_EXTENDED | REG_NOSUB))
        return;
    int cap = 256, nn = 0;
    char (*names)[96] = malloc(sizeof *names * (size_t) cap);
    for (size_t k = 0; k < sizeof ALWAYS / sizeof ALWAYS[0]; k++)
        snprintf(names[nn++], sizeof names[0], "%s", ALWAYS[k]);
    FILE *f = fopen(CHANGELOG, "r");
    char l[600], pending[96] = "";
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        char name[96] = "";
        if (!regexec(&one, l, 0, NULL, 0) || !regexec(&patch, l, 0, NULL, 0)) {
            char field[200];
            sscanf(l, "%199s", field);
            new_name(field, name, sizeof name);
            pending[0] = 0;
        } else if (!regexec(&open_, l, 0, NULL, 0)) {
            char field[200];
            sscanf(l, "%199s", field);
            new_name(field, pending, sizeof pending);
            continue;
        } else if (*pending && !regexec(&word, l, 0, NULL, 0)) {
            snprintf(name, sizeof name, "%s", pending);
            pending[0] = 0;
        } else {
            pending[0] = 0;
        }
        if (!*name)
            continue;
        if (nn == cap) {
            void *m = realloc(names, sizeof *names * (size_t) (cap *= 2));
            if (!m)
                break;
            names = m;
        }
        snprintf(names[nn++], sizeof names[0], "%s", name);
    }
    if (f)
        fclose(f);
    regfree(&one), regfree(&patch), regfree(&open_), regfree(&word);
    qsort(names, (size_t) nn, sizeof *names, (int (*)(const void *, const void *)) strcmp);
    int first = *n;
    for (int i = 0; i < nn && *n < max; i++) {
        if ((i && !strcmp(names[i], names[i - 1])) || in_sorted(inst, n_inst, names[i]))
            continue;
        Avail key, *a;
        snprintf(key.name, sizeof key.name, "%s", names[i]);
        if (!(a = bsearch(&key, av, (size_t) na, sizeof *av, by_name)))
            continue;                   /* removed again since, or in no repository here */
        Upd *u = &out[(*n)++];
        memset(u, 0, sizeof *u);
        snprintf(u->name, sizeof u->name, "%s", a->name);
        snprintf(u->get, sizeof u->get, "%s", a->full);
        snprintf(u->repo, sizeof u->repo, "%s", strncmp(a->repo, "SLACKPKGPLUS_", 13) ? a->repo : a->repo + 13);
        u->security = is_security(a->full);
        u->held = held(a->name);
        u->isnew = 1;
        snprintf(u->path, sizeof u->path, "%s", a->path);
        snprintf(u->ext, sizeof u->ext, "%s", a->ext);
    }
    free(names);
    if (*n == first)
        return;
    /* their descriptions: PACKAGES.TXT, "PACKAGE NAME:" then under "PACKAGE DESCRIPTION:" */
    f = fopen(PACKAGES, "r");
    char cur[96] = "";
    int desc_next = 0;
    while (f && fgets(l, sizeof l, f)) {
        if (!strncmp(l, "PACKAGE NAME:", 13)) {
            char full[200];
            if (sscanf(l + 13, "%199s", full) == 1)
                name_of(full, cur, sizeof cur);
            desc_next = 0;
        } else if (!strncmp(l, "PACKAGE DESCRIPTION:", 20)) {
            desc_next = 1;
        } else if (desc_next) {
            desc_next = 0;
            size_t cl = strlen(cur);
            if (!cl || strncmp(l, cur, cl) || l[cl] != ':')
                continue;
            for (int i = first; i < *n; i++)
                if (!strcmp(out[i].name, cur)) {
                    char *t = l + cl + 1, *o, *c;
                    t[strcspn(t, "\n")] = 0;
                    while (*t == ' ')
                        t++;
                    if ((o = strchr(t, '(')) && (c = strrchr(o, ')'))) {
                        *c = 0;
                        t = o + 1;
                    }
                    snprintf(out[i].desc, sizeof out[i].desc, "%s", t);
                }
        }
    }
    if (f)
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
        char repo[48], name[96], full[160], path[160] = "", ext[8] = "";
        if (sscanf(l, "%47s %95s %*s %*s %*s %159s %159s %7s", repo, name, full, path, ext) < 3 || rank(repo) < 0)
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
                snprintf(av[at].path, sizeof av[at].path, "%s", path);
                snprintf(av[at].ext, sizeof av[at].ext, "%s", ext);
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
        snprintf(av[na].path, sizeof av[na].path, "%s", path);
        snprintf(av[na].ext, sizeof av[na].ext, "%s", ext);
        na++;
    }
    fclose(f);
    qsort(av, (size_t) na, sizeof *av, by_name);
    /* what's installed, against it */
    const char *db = "/var/lib/pkgtools/packages";
    DIR *d = opendir(db);
    if (!d)
        d = opendir(db = "/var/log/packages");
    int n_inst = 0, cap_inst = 2048;
    char (*inst)[96] = malloc(sizeof *inst * (size_t) cap_inst);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && *n < max) {
            if (e->d_name[0] == '.')
                continue;
            char name[96];
            name_of(e->d_name, name, sizeof name);
            if (n_inst == cap_inst) {
                void *m = realloc(inst, sizeof *inst * (size_t) (cap_inst *= 2));
                if (!m)
                    break;
                inst = m;
            }
            snprintf(inst[n_inst++], sizeof inst[0], "%s", name);
            Avail key, *a;
            snprintf(key.name, sizeof key.name, "%s", name);
            a = bsearch(&key, av, (size_t) na, sizeof *av, by_name);
            if (!a || !strcmp(a->full, e->d_name))
                continue;           /* not in any repository, or the same */
            Upd *u = &out[(*n)++];
            memset(u, 0, sizeof *u);    /* the row may hold another one's from before (a SlackBuild, a new one) */
            snprintf(u->name, sizeof u->name, "%s", name);
            snprintf(u->have, sizeof u->have, "%s", e->d_name);
            snprintf(u->get, sizeof u->get, "%s", a->full);
            snprintf(u->repo, sizeof u->repo, "%s",
                     strncmp(a->repo, "SLACKPKGPLUS_", 13) ? a->repo : a->repo + 13);
            u->security = is_security(a->full);
            u->held = held(name);
            snprintf(u->path, sizeof u->path, "%s", a->path);
            snprintf(u->ext, sizeof u->ext, "%s", a->ext);
            describe(db, e->d_name, name, u->desc, sizeof u->desc);
        }
        closedir(d);
    }
    qsort(inst, (size_t) n_inst, sizeof *inst, (int (*)(const void *, const void *)) strcmp);
    add_new(out, max, n, av, na, inst, n_inst);
    free(inst);
    free(av);
    return 1;
}

/* ---- one package's file from its mirror ---- */
/* the mirror slackpkg uses: the one line in /etc/slackpkg/mirrors that isn't commented out; a
 * slackpkg+ repository's from its MIRRORPLUS['name'] in slackpkgplus.conf */
static int mirror_of(const char *plus, char *out, size_t n)
{
    out[0] = 0;
    char l[600];
    FILE *f = fopen(plus ? "/etc/slackpkg/slackpkgplus.conf" : "/etc/slackpkg/mirrors", "r");
    if (!f)
        return 0;
    char key[120];
    snprintf(key, sizeof key, "MIRRORPLUS['%s']=", plus ? plus : "");
    while (fgets(l, sizeof l, f)) {
        char *t = l;
        while (*t == ' ' || *t == '\t')
            t++;
        t[strcspn(t, "\r\n")] = 0;
        if (!*t || *t == '#')
            continue;
        if (plus) {
            if (strncmp(t, key, strlen(key)))
                continue;
            t += strlen(key);
            if (*t == '"' || *t == '\'')
                t++;
            t[strcspn(t, "\"' ")] = 0;
        } else {
            t[strcspn(t, " \t")] = 0;
        }
        if (!sx_fitsn(out, n, "%s", t))   /* a cut address is another one */
            out[0] = 0;
        break;
    }
    fclose(f);
    return *out != 0;
}

int upd_url(const Upd *u, char *out, size_t n)
{
    if (!*u->path || !*u->ext)
        return 0;
    const char *rel = u->path + (strncmp(u->path, "./", 2) ? 0 : 2);
    char base[400], plus[60] = "";
    if (!strncmp(rel, "SLACKPKGPLUS_", 13)) {           /* ./SLACKPKGPLUS_multilib/slackware64-compat32/… */
        snprintf(plus, sizeof plus, "%.*s", (int) strcspn(rel + 13, "/"), rel + 13);
        rel += 13 + strlen(plus);
        if (*rel == '/')
            rel++;
    }
    if (!mirror_of(*plus ? plus : NULL, base, sizeof base) || (strncmp(base, "http", 4) && strncmp(base, "ftp", 3)))
        return 0;                       /* a local mirror (dir:/, cdrom://): nothing to fetch */
    size_t bl = strlen(base);
    return sx_fitsn(out, n, "%s%s%s%s%s.%s", base, bl && base[bl - 1] == '/' ? "" : "/", rel, *rel ? "/" : "",
                    u->get, u->ext);
}

int upd_md5(const Upd *u, char *out, size_t n)
{
    out[0] = 0;
    char want[400], l[600];
    if (!sx_fitsn(want, sizeof want, "%s/%s.%s", u->path, u->get, u->ext))
        return 0;
    FILE *f = fopen("/var/lib/slackpkg/CHECKSUMS.md5", "r");
    while (f && fgets(l, sizeof l, f)) {
        char sum[40], file[400];
        if (sscanf(l, "%39s %399s", sum, file) == 2 && strlen(sum) == 32 && !strcmp(file, want)) {
            snprintf(out, n, "%s", sum);
            break;
        }
    }
    if (f)
        fclose(f);
    return *out != 0;
}

/* ---- SlackBuilds, as sbopkg has them ---- */
/* VAR=${VAR:-value} or VAR=value (sbopkg.conf's way): the value */
static int conf_value(const char *line, const char *var, char *out, size_t n)
{
    size_t vl = strlen(var);
    while (*line == ' ' || *line == '\t')
        line++;
    if (strncmp(line, var, vl) || line[vl] != '=')
        return 0;
    const char *v = line + vl + 1, *d = strstr(v, ":-");
    if (*v == '$' && d)
        v = d + 2;
    snprintf(out, n, "%.*s", (int) strcspn(v, "}\"' \t\r\n"), v + (*v == '"'));
    return 1;
}

/* a repos.d line: NAME BRANCH "description" TAG TOOL LINK CHECK; the tool ("rsync", "git") */
static int repo_tool(const char *name, const char *branch, char *tool, size_t n)
{
    DIR *d = opendir("/etc/sbopkg/repos.d");
    if (!d)
        return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".repo"))
            continue;
        char p[600], line[800];
        snprintf(p, sizeof p, "/etc/sbopkg/repos.d/%s", e->d_name);
        FILE *f = fopen(p, "r");
        while (f && !found && fgets(line, sizeof line, f)) {
            char nm[64], br[64];
            if (line[0] == '#' || sscanf(line, "%63s %63s", nm, br) != 2 || strcmp(nm, name) || strcmp(br, branch))
                continue;
            const char *q = strchr(line, '"'), *q2 = q ? strchr(q + 1, '"') : NULL;
            char fmt[24];                   /* after the description: TAG TOOL …, the tool */
            snprintf(fmt, sizeof fmt, "%%*s %%%zus", n - 1);
            if (q2 && sscanf(q2 + 1, fmt, tool) == 1)
                found = 1;
        }
        if (f)
            fclose(f);
    }
    closedir(d);
    return found;
}

/* the SlackBuilds tools found here, each its copy of the tree ("" none): UPD_SBOPKG, UPD_SBOTOOLS;
 * the file whose time says when it was synced */
static char SBO_DIR[UPD_SBO_TOOLS][700], SBO_SYNC[UPD_SBO_TOOLS][760];
static char SBO_OVR[700];               /* sbotools' LOCAL_OVERRIDES: <name>/<name>.info, before its tree */

static int sbo_dir(char *name, size_t nn, char *branch, size_t bn)
{
    char root[400] = "/var/lib/sbopkg", line[600], tool[32] = "";
    char *dir = SBO_DIR[UPD_SBOPKG];
    snprintf(name, nn, "SBo");
    snprintf(branch, bn, "15.0");
    FILE *f = fopen("/etc/sbopkg/sbopkg.conf", "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#')
            continue;
        conf_value(line, "REPO_ROOT", root, sizeof root);
        conf_value(line, "REPO_NAME", name, nn);
        conf_value(line, "REPO_BRANCH", branch, bn);
    }
    fclose(f);
    if (!repo_tool(name, branch, tool, sizeof tool))
        return 0;
    if (!strcmp(tool, "git"))           /* git: one tree, the branch checked out */
        snprintf(dir, sizeof SBO_DIR[0], "%s/%s", root, name);
    else
        snprintf(dir, sizeof SBO_DIR[0], "%s/%s/%s", root, name, branch);
    snprintf(SBO_SYNC[UPD_SBOPKG], sizeof SBO_SYNC[0], "%s/ChangeLog.txt", dir);   /* both kinds have one */
    struct stat st;
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

/* sbotools (its sbotools.conf(5) and SBO::Lib): installed when sboupgrade is; /etc/sbotools/
 * sbotools.conf, KEY=VALUE from the line's start, FALSE the default (it needn't be there at all);
 * the tree in SBO_HOME/repo (/var/lib/sbotools/repo), its SLACKBUILDS.TXT made anew at every sync */
static int sbotools_dir(void)
{
    char home[400] = "/var/lib/sbotools", line[600];
    char *dir = SBO_DIR[UPD_SBOTOOLS];
    SBO_OVR[0] = 0;
    if (access("/usr/sbin/sboupgrade", X_OK) != 0 && access("/usr/bin/sboupgrade", X_OK) != 0)
        return 0;
    FILE *f = fopen("/etc/sbotools/sbotools.conf", "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "SBO_HOME=/", 10) && strlen(line + 9) < sizeof home)      /* else the default */
            memcpy(home, line + 9, strlen(line + 9) + 1);
        else if (!strncmp(line, "LOCAL_OVERRIDES=/", 17) && strlen(line + 16) < 400)
            memcpy(SBO_OVR, line + 16, strlen(line + 16) + 1);
    }
    if (f)
        fclose(f);
    snprintf(dir, sizeof SBO_DIR[0], "%s/repo", home);
    snprintf(SBO_SYNC[UPD_SBOTOOLS], sizeof SBO_SYNC[0], "%s/SLACKBUILDS.TXT", dir);
    struct stat st;
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

/* name's folder: <category>/<name> with its .info in the tool's tree, or (sbotools) the whole path of
 * its local override, which wins */
static int sbo_find(int tool, const char *name, char *rel, size_t n)
{
    char p[1200];
    struct stat st;
    if (tool == UPD_SBOTOOLS && *SBO_OVR &&
        snprintf(p, sizeof p, "%s/%s/%s.info", SBO_OVR, name, name) < (int) sizeof p && stat(p, &st) == 0) {
        snprintf(rel, n, "%.400s/%.150s", SBO_OVR, name);
        return 1;
    }
    DIR *d = opendir(SBO_DIR[tool]);
    if (!d)
        return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        if (snprintf(p, sizeof p, "%s/%s/%s/%s.info", SBO_DIR[tool], e->d_name, name, name) < (int) sizeof p &&
            stat(p, &st) == 0) {
            snprintf(rel, n, "%.100s/%.150s", e->d_name, name);
            found = 1;
        }
    }
    closedir(d);
    return found;
}

/* the folder itself: in the tree, or a whole path (an override) */
static void sbo_folder(int tool, const char *rel, char *out, size_t n)
{
    if (*rel == '/')
        snprintf(out, n, "%s", rel);
    else
        snprintf(out, n, "%s/%s", SBO_DIR[tool], rel);
}

/* VERSION="2.6.0" from the .info; BUILD=${BUILD:-1} from the SlackBuild */
static void sbo_have(int tool, const char *rel, const char *name, char *ver, size_t vn, char *build, size_t bn)
{
    char dir[1000], p[1300], line[600];
    sbo_folder(tool, rel, dir, sizeof dir);
    ver[0] = 0;
    snprintf(build, bn, "1");
    snprintf(p, sizeof p, "%s/%s.info", dir, name);
    FILE *f = fopen(p, "r");
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "VERSION=", 8)) {
            char *v = line + 8 + (line[8] == '"');
            snprintf(ver, vn, "%.*s", (int) strcspn(v, "\"\r\n"), v);
            break;
        }
    if (f)
        fclose(f);
    snprintf(p, sizeof p, "%s/%s.SlackBuild", dir, name);
    f = fopen(p, "r");
    while (f && fgets(line, sizeof line, f))
        if (conf_value(line, "BUILD", build, bn))
            break;
    if (f)
        fclose(f);
}

/* when the tool's copy was synced: its file, else the folder; "" never */
static void sbo_when(int tool, char *when, size_t n)
{
    struct stat st;
    when[0] = 0;
    if (stat(SBO_SYNC[tool], &st) == 0 || stat(SBO_DIR[tool], &st) == 0) {
        char w[64];
        strftime(w, sizeof w, "%e %b %Y", localtime(&st.st_mtime));
        snprintf(when, n, "%s", w + (w[0] == ' '));
    }
}

static int sbo_empty(int tool)          /* no copy in it (a sync that failed): nothing to compare with */
{
    int empty = 1;
    DIR *cd = opendir(SBO_DIR[tool]);
    for (struct dirent *ce; cd && empty && (ce = readdir(cd));)
        empty = ce->d_name[0] == '.';
    if (cd)
        closedir(cd);
    return empty;
}

/* every _SBo package installed against one tool's copy. One the tool before had: left as it is; one
 * it didn't have ("not in"): this tool's row instead, when this one has it */
static void sbo_compare(int tool, const char *label, int empty, Upd *out, int max, int *n)
{
    const char *db = "/var/lib/pkgtools/packages";
    DIR *d = opendir(db);
    if (!d)
        d = opendir(db = "/var/log/packages");
    if (!d)
        return;
    int before = *n;
    struct dirent *e;
    while ((e = readdir(d)) && *n < max) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcmp(e->d_name + l - 4, "_SBo"))
            continue;
        int prev = -1;
        for (int i = 0; i < before && prev < 0; i++)
            if (out[i].sbo && !strcmp(out[i].have, e->d_name))
                prev = i;
        if (prev >= 0 && out[prev].sbo != 3)
            continue;
        /* foo-1.2-x86_64-1_SBo: its name, version, arch, build */
        char full[256], *f[4] = { NULL };
        snprintf(full, sizeof full, "%s", e->d_name);
        for (int k = 3; k > 0; k--) {
            char *dash = strrchr(full, '-');
            if (!dash)
                break;
            *dash = 0;
            f[k] = dash + 1;
        }
        if (!f[1] || !f[2] || !f[3])
            continue;
        char *pkg = full, rel[600] = "", ver[96] = "", build[32] = "";
        int there = !empty && sbo_find(tool, pkg, rel, sizeof rel);
        if (there)
            sbo_have(tool, rel, pkg, ver, sizeof ver, build, sizeof build);
        if (prev >= 0 && !(there && *ver))
            continue;                   /* neither has it: the row there says so */
        char ib[32];
        snprintf(ib, sizeof ib, "%.*s", (int) strcspn(f[3], "_"), f[3]);
        Upd *u = prev >= 0 ? &out[prev] : &out[(*n)++];
        memset(u, 0, sizeof *u);
        snprintf(u->name, sizeof u->name, "%.95s", pkg);
        snprintf(u->have, sizeof u->have, "%.255s", e->d_name);
        snprintf(u->repo, sizeof u->repo, "%.47s", label);
        snprintf(u->path, sizeof u->path, "%.159s", rel);
        u->sbo_tool = tool;
        /* every one shown: another version there, the same, or not in this repository (yours) */
        u->sbo = empty ? 2 : !there || !*ver ? 3 : !strcmp(ver, f[1]) && !strcmp(build, ib) ? 2 : 1;
        if (u->sbo == 1)
            snprintf(u->get, sizeof u->get, "%.60s-%.40s-%.20s-%.20s_SBo", pkg, ver, f[2], build);
        else
            snprintf(u->get, sizeof u->get, "%.159s", e->d_name);
        describe(db, e->d_name, pkg, u->desc, sizeof u->desc);
    }
    closedir(d);
}

int upd_sbo(Upd *out, int max, int *n, char *about, size_t an)
{
    about[0] = 0;
    char name[64], branch[64], when[64], one[300];
    for (int t = 0; t < UPD_SBO_TOOLS; t++)
        SBO_DIR[t][0] = SBO_SYNC[t][0] = 0;
    SBO_OVR[0] = 0;
    int any = 0, compared = 0;          /* compared: a tool with a copy that isn't empty */
    if (sbo_dir(name, sizeof name, branch, sizeof branch)) {     /* sbopkg */
        int empty = sbo_empty(UPD_SBOPKG);
        compared |= !empty;
        sbo_when(UPD_SBOPKG, when, sizeof when);
        snprintf(one, sizeof one, "%s %s", name, branch);
        if (empty)
            snprintf(about, an, _("%s, its copy is empty (%s fetches it)"), one, "sbopkg -r");
        else
            snprintf(about, an, _("%s, synced %s"), one, when);
        sbo_compare(UPD_SBOPKG, name, empty, out, max, n);
        any = 1;
    } else {
        SBO_DIR[UPD_SBOPKG][0] = 0;
    }
    if (sbotools_dir()) {
        int empty = sbo_empty(UPD_SBOTOOLS);
        compared |= !empty;
        sbo_when(UPD_SBOTOOLS, when, sizeof when);
        if (empty)
            snprintf(one, sizeof one, _("%s, its copy is empty (%s fetches it)"), "sbotools", "sbocheck");
        else
            snprintf(one, sizeof one, _("%s, synced %s"), "sbotools", when);
        size_t l = strlen(about);
        snprintf(about + l, an - l, "%s%s", l ? "; " : "", one);
        sbo_compare(UPD_SBOTOOLS, "sbotools", empty, out, max, n);
        any = 1;
    } else {
        SBO_DIR[UPD_SBOTOOLS][0] = 0;
    }
    return !any ? 0 : compared ? 1 : 2;
}

void upd_sbo_readme(const Upd *u, char *out, size_t n)
{
    out[0] = 0;
    if (u->sbo_tool < 0 || u->sbo_tool >= UPD_SBO_TOOLS || !*SBO_DIR[u->sbo_tool] || !*u->path)
        return;
    char dir[1000], p[1200];
    sbo_folder(u->sbo_tool, u->path, dir, sizeof dir);
    snprintf(p, sizeof p, "%s/README", dir);
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    size_t got = fread(out, 1, n - 1, f);
    out[got] = 0;
    fclose(f);
}

long long upd_stamp(void)
{
    const char *const F[] = { "/var/lib/pkgtools/packages", "/var/log/packages", PKGLIST, CHANGELOG };
    long long t = 0;
    struct stat st;
    for (size_t i = 0; i < sizeof F / sizeof F[0]; i++)
        if (stat(F[i], &st) == 0 && (long long) st.st_mtime > t)
            t = st.st_mtime;
    for (int k = 0; k < UPD_SBO_TOOLS; k++)     /* a sync: sbopkg's ChangeLog, sbotools' SLACKBUILDS.TXT */
        if (*SBO_DIR[k] && stat(SBO_SYNC[k], &st) == 0 && (long long) st.st_mtime > t)
            t = st.st_mtime;
    return t;
}
