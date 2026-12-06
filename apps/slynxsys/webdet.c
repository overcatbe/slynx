/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Web servers on this machine, read from their own config files (only reading, no root):
 *
 *   Apache   /etc/httpd/httpd.conf (Slackware, Arch), /etc/httpd/conf/httpd.conf (Red Hat),
 *            /etc/apache2/apache2.conf (Debian, Ubuntu); Include and IncludeOptional followed
 *            (globs, relative to ServerRoot). Listen, DocumentRoot, ErrorLog, and every
 *            <VirtualHost …:port> with its ServerName and DocumentRoot. A commented-out Include of a
 *            file that has sites in it is reported: the classic "my site doesn't show up".
 *   nginx    /etc/nginx/nginx.conf and its includes: every server { } with listen, server_name, root
 *   running  a process called httpd, apache2 or nginx
 *   service  the system's service for it (../svc.c): rc.httpd, apache2, httpd, nginx … */
#define _GNU_SOURCE
#include "fits.h"
#include "webdet.h"
#include "svc.h"
#include <ctype.h>
#include <dirent.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int process_runs(const char *a, const char *b)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    struct dirent *e;
    int up = 0;
    while (!up && (e = readdir(d))) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        up = !strcmp(comm, a) || (b && !strcmp(comm, b));
    }
    closedir(d);
    return up;
}

static void find_service(WebServer *w, const char *const *names)
{
    static Svc s[512];
    int n = svc_list(s, 512);
    for (const char *const *want = names; *want && !*w->service; want++)
        for (int i = 0; i < n; i++)
            if (!strcmp(s[i].name, *want)) {
                if (!sx_fits(w->service, "%s", s[i].name))   /* a cut name is another service */
                    *w->service = 0;
                break;
            }
}

static void add_port(WebServer *w, int port)
{
    if (port <= 0)
        return;
    for (int i = 0; i < w->n_ports; i++)
        if (w->ports[i] == port)
            return;
    if (w->n_ports < 16)
        w->ports[w->n_ports++] = port;
}

/* "word" or "\"word\"" → word */
static void unquote(char *s)
{
    size_t n = strlen(s);
    if (n >= 2 && s[0] == '"' && s[n - 1] == '"') {
        memmove(s, s + 1, n - 2);
        s[n - 2] = 0;
    }
}

/* the port in "80", "*:8080", "[::]:443", "127.0.0.1:8001" */
static int port_of(const char *s)
{
    const char *c = strrchr(s, ':');
    return atoi(c ? c + 1 : s);
}

/* the program, and what it says its version is ("httpd -v", "nginx -v": stdout or stderr) */
static void program_version(WebServer *w, const char *const *bins)
{
    for (int i = 0; bins[i] && !*w->bin; i++)
        if (access(bins[i], X_OK) == 0)
            snprintf(w->bin, sizeof w->bin, "%s", bins[i]);
    if (!*w->bin)
        return;
    char cmd[300], l[300];
    snprintf(cmd, sizeof cmd, "'%s' -v 2>&1", w->bin);
    FILE *p = popen(cmd, "r");
    while (p && fgets(l, sizeof l, p)) {
        char *v = strstr(l, "Apache/");
        if (!v)
            v = strstr(l, "nginx/");
        if (v) {
            v[strcspn(v, "\r\n")] = 0;
            snprintf(w->version, sizeof w->version, "%s", v);
        }
    }
    if (p)
        pclose(p);
}

/* ---- Apache ---- */
typedef struct {
    WebServer *w;
    char root[200];                 /* ServerRoot */
    WebSite *cur;                   /* inside <VirtualHost> */
    int depth;
} ApCtx;

static void ap_file(ApCtx *c, const char *path, int level);

static void ap_include(ApCtx *c, const char *arg, int level)
{
    char pat[500];
    char a[400];
    snprintf(a, sizeof a, "%s", arg);
    unquote(a);
    if (a[0] == '/')
        snprintf(pat, sizeof pat, "%s", a);
    else
        snprintf(pat, sizeof pat, "%.199s/%.290s", c->root, a);
    glob_t g;
    if (glob(pat, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++)
            ap_file(c, g.gl_pathv[i], level + 1);
        globfree(&g);
    }
}

/* does this file (switched off) have sites in it; the first such file into out */
static int has_vhosts(const char *root, const char *arg, char *out, size_t n)
{
    char pat[500], a[400];
    snprintf(a, sizeof a, "%s", arg);
    unquote(a);
    if (a[0] == '/')
        snprintf(pat, sizeof pat, "%s", a);
    else
        snprintf(pat, sizeof pat, "%.200s/%.290s", root, a);
    glob_t g;
    int found = 0;
    if (glob(pat, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc && !found; i++) {
            FILE *f = fopen(g.gl_pathv[i], "r");
            char l[600];
            while (f && fgets(l, sizeof l, f) && !found) {
                char *s = l;
                while (isspace((unsigned char) *s))
                    s++;
                found = !strncasecmp(s, "<VirtualHost", 12);
            }
            if (f)
                fclose(f);
            if (found)
                snprintf(out, n, "%s", g.gl_pathv[i]);
        }
        globfree(&g);
    }
    return found;
}

static void ap_file(ApCtx *c, const char *path, int level)
{
    if (level > 8)
        return;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    WebServer *w = c->w;
    int me = w->n_files < 24 ? w->n_files++ : -1;      /* this file, in the list of what was read */
    if (me >= 0) {
        snprintf(w->file[me].path, sizeof w->file[me].path, "%s", path);
        w->file[me].sites = 0;
    }
    char l[800];
    while (fgets(l, sizeof l, f)) {
        char *s = l;
        while (isspace((unsigned char) *s))
            s++;
        s[strcspn(s, "\r\n")] = 0;
        if (*s == '#') {
            char k[32], v[400];
            /* "#Include conf/extra/httpd-vhosts.conf": switched off; worth saying if it has sites */
            if (!*w->off_include && sscanf(s + 1, " %31s %399s", k, v) == 2 && !strcasecmp(k, "Include") &&
                has_vhosts(c->root, v, w->off_file, sizeof w->off_file))
                snprintf(w->off_include, sizeof w->off_include, "%.200s (in %.90s)", v, path);
            continue;
        }
        char k[64], v[600] = "";
        if (sscanf(s, "%63s %599[^\n]", k, v) < 1)
            continue;
        size_t vn = strlen(v);
        while (vn && isspace((unsigned char) v[vn - 1]))
            v[--vn] = 0;
        if (!strcasecmp(k, "ServerRoot")) {
            snprintf(c->root, sizeof c->root, "%.199s", v);
            unquote(c->root);
        } else if (!strcasecmp(k, "Include") || !strcasecmp(k, "IncludeOptional")) {
            ap_include(c, v, level);
        } else if (!strcasecmp(k, "Listen")) {
            add_port(w, port_of(v));
        } else if (!strncasecmp(k, "<VirtualHost", 12)) {
            if (me >= 0)
                w->file[me].sites = 1;
            if (w->n_sites < WEB_SITES) {
                c->cur = &w->site[w->n_sites++];
                memset(c->cur, 0, sizeof *c->cur);
                char *addr = strchr(s, ' ');
                c->cur->port = addr ? port_of(addr) : 80;
                if (!c->cur->port)
                    c->cur->port = 80;
            }
        } else if (!strncasecmp(k, "</VirtualHost", 13)) {
            c->cur = NULL;
        } else if (!strcasecmp(k, "ServerName") && c->cur) {
            snprintf(c->cur->name, sizeof c->cur->name, "%.199s", v);
        } else if (!strcasecmp(k, "DocumentRoot")) {
            char r[400];
            snprintf(r, sizeof r, "%.399s", v);
            unquote(r);
            if (c->cur)
                snprintf(c->cur->root, sizeof c->cur->root, "%s", r);
            else if (w->n_sites == 0 || w->site[0].name[0]) {
                /* the main site (outside any VirtualHost): first in the list */
                if (w->n_sites < WEB_SITES) {
                    memmove(&w->site[1], &w->site[0], sizeof w->site[0] * (size_t) w->n_sites);
                    w->n_sites++;
                    memset(&w->site[0], 0, sizeof w->site[0]);
                    snprintf(w->site[0].root, sizeof w->site[0].root, "%s", r);
                    w->site[0].port = 0;            /* the Listen ports */
                }
            }
        } else if (!strcasecmp(k, "CustomLog") && !c->cur && !*w->access_log) {
            char r[300];
            sscanf(v, "%299s", r);          /* the file; its format comes after */
            unquote(r);
            if (r[0] == '/')
                snprintf(w->access_log, sizeof w->access_log, "%s", r);
            else if (r[0] != '|')
                snprintf(w->access_log, sizeof w->access_log, "%.150s/%.140s", c->root, r);
        } else if (!strcasecmp(k, "ErrorLog") && !c->cur && !*w->log) {
            char r[300];
            snprintf(r, sizeof r, "%.299s", v);
            unquote(r);
            if (r[0] == '/')
                snprintf(w->log, sizeof w->log, "%s", r);
            else if (r[0] != '|')
                snprintf(w->log, sizeof w->log, "%.150s/%.140s", c->root, r);
        }
    }
    fclose(f);
}

void web_apache(WebServer *w)
{
    memset(w, 0, sizeof *w);
    static const struct { const char *conf, *root; } WHERE[] = {
        { "/etc/httpd/httpd.conf", "/etc/httpd" },
        { "/etc/httpd/conf/httpd.conf", "/etc/httpd" },
        { "/etc/apache2/apache2.conf", "/etc/apache2" },
    };
    for (size_t i = 0; i < sizeof WHERE / sizeof WHERE[0] && !w->present; i++)
        if (access(WHERE[i].conf, R_OK) == 0) {
            w->present = 1;
            snprintf(w->conf, sizeof w->conf, "%s", WHERE[i].conf);
            ApCtx c = { .w = w };
            snprintf(c.root, sizeof c.root, "%s", WHERE[i].root);
            ap_file(&c, WHERE[i].conf, 0);
        }
    if (!w->present)
        return;
    for (int i = 0; i < w->n_sites; i++)
        if (!w->site[i].port && w->n_ports)
            w->site[i].port = w->ports[0];
    if (!*w->log) {
        const char *logs[] = { "/var/log/httpd/error_log", "/var/log/apache2/error.log" };
        for (int i = 0; i < 2 && !*w->log; i++)
            if (access(logs[i], F_OK) == 0)
                snprintf(w->log, sizeof w->log, "%s", logs[i]);
    }
    w->log_readable = *w->log && access(w->log, R_OK) == 0;
    if (!*w->access_log) {
        const char *logs[] = { "/var/log/httpd/access_log", "/var/log/apache2/access.log" };
        for (int i = 0; i < 2 && !*w->access_log; i++)
            if (access(logs[i], F_OK) == 0)
                snprintf(w->access_log, sizeof w->access_log, "%s", logs[i]);
    }
    static const char *const BINS[] = { "/usr/sbin/httpd", "/usr/sbin/apache2", "/usr/bin/httpd", NULL };
    program_version(w, BINS);
    w->running = process_runs("httpd", "apache2");
    static const char *const SVC[] = { "rc.httpd", "apache2", "httpd", NULL };
    find_service(w, SVC);
}

/* ---- nginx ---- */
static void ng_file(WebServer *w, const char *path, int level, int *depth, int *in_server, int *server_depth)
{
    if (level > 8)
        return;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    int me = w->n_files < 24 ? w->n_files++ : -1;      /* this file, in the list of what was read */
    if (me >= 0) {
        snprintf(w->file[me].path, sizeof w->file[me].path, "%s", path);
        w->file[me].sites = 0;
    }
    char l[800];
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "#")] = 0;             /* comments */
        char *s = l;
        while (isspace((unsigned char) *s))
            s++;
        if (!*s)
            continue;
        char k[64], v[600] = "";
        if (sscanf(s, "%63s %599[^;{]", k, v) >= 1) {
            size_t vn = strlen(v);
            while (vn && isspace((unsigned char) v[vn - 1]))
                v[--vn] = 0;
            WebSite *cur = *in_server ? &w->site[w->n_sites - 1] : NULL;
            if (!strcmp(k, "include")) {
                char pat[500];
                if (v[0] == '/')
                    snprintf(pat, sizeof pat, "%.499s", v);
                else
                    snprintf(pat, sizeof pat, "/etc/nginx/%.480s", v);   /* relative: to nginx's folder */
                glob_t g;
                if (glob(pat, 0, NULL, &g) == 0) {
                    for (size_t i = 0; i < g.gl_pathc; i++)
                        ng_file(w, g.gl_pathv[i], level + 1, depth, in_server, server_depth);
                    globfree(&g);
                }
            } else if (!strcmp(k, "server") && strchr(s, '{') && !*in_server && w->n_sites < WEB_SITES) {
                if (me >= 0)
                    w->file[me].sites = 1;
                *in_server = 1;
                *server_depth = *depth + 1;
                memset(&w->site[w->n_sites++], 0, sizeof w->site[0]);
            } else if (cur && !strcmp(k, "listen")) {
                int p = port_of(v);
                if (!cur->port)
                    cur->port = p;
                add_port(w, p);
            } else if (cur && !strcmp(k, "server_name") && !cur->name[0]) {
                snprintf(cur->name, sizeof cur->name, "%.*s", (int) strcspn(v, " \t"), v);
            } else if (cur && !strcmp(k, "root") && !cur->root[0]) {
                snprintf(cur->root, sizeof cur->root, "%.399s", v);
            } else if (!strcmp(k, "error_log") && !*w->log && !*in_server) {
                snprintf(w->log, sizeof w->log, "%.*s", (int) strcspn(v, " \t"), v);
            }
        }
        for (char *c = s; *c; c++) {
            if (*c == '{')
                (*depth)++;
            else if (*c == '}') {
                if (*in_server && *depth == *server_depth)
                    *in_server = 0;
                (*depth)--;
            }
        }
    }
    fclose(f);
}

void web_nginx(WebServer *w)
{
    memset(w, 0, sizeof *w);
    if (access("/etc/nginx/nginx.conf", R_OK) != 0)
        return;
    w->present = 1;
    snprintf(w->conf, sizeof w->conf, "/etc/nginx/nginx.conf");
    int depth = 0, in_server = 0, sd = 0;
    ng_file(w, w->conf, 0, &depth, &in_server, &sd);
    for (int i = 0; i < w->n_sites; i++)
        if (!w->site[i].port)
            w->site[i].port = 80;
    if (!*w->log)
        snprintf(w->log, sizeof w->log, "/var/log/nginx/error.log");
    w->log_readable = access(w->log, R_OK) == 0;
    if (access("/var/log/nginx/access.log", F_OK) == 0)
        snprintf(w->access_log, sizeof w->access_log, "/var/log/nginx/access.log");
    static const char *const BINS[] = { "/usr/sbin/nginx", "/usr/bin/nginx", NULL };
    program_version(w, BINS);
    w->running = process_runs("nginx", NULL);
    static const char *const SVC[] = { "rc.nginx", "nginx", NULL };
    find_service(w, SVC);
}

int web_wwwdev(void)
{
    const char *h = getenv("HOME");
    char a[600], b[600];
    snprintf(a, sizeof a, "%s/bin/wwwdev", h ? h : "");
    snprintf(b, sizeof b, "%s/Projects/www/sites.conf", h ? h : "");
    return access(a, X_OK) == 0 && access(b, R_OK) == 0;
}
