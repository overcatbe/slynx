/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The password store of the program "pass", only read (slynxvault's Import…):
 *
 *   ~/.password-store/<type>/<name>.gpg    line 1 the password, then "user: …", "url: …", then notes
 *
 * GnuPG does the work, in the background: it may ask for the passphrase in its own window (pinentry), and gpg-agent
 * remembers it for a while. Buffers that held a password are wiped. */
#define _GNU_SOURCE
#include "pass.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const char *pass_dir(void)
{
    static char dir[1024];
    const char *e = getenv("PASSWORD_STORE_DIR"), *home = getenv("HOME");
    snprintf(dir, sizeof dir, "%s", e && *e ? e : "");
    if (!*dir)
        snprintf(dir, sizeof dir, "%s/.password-store", home ? home : ".");
    return dir;
}

static void scan(const char *base, const char *rel, char names[][256], int *n, int max)
{
    char dir[1400];
    snprintf(dir, sizeof dir, "%s%s%s", base, *rel ? "/" : "", rel);
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) && *n < max) {
        if (e->d_name[0] == '.')
            continue;
        char sub[600];
        snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        size_t l = strlen(e->d_name);
        if (e->d_type == DT_DIR) {
            scan(base, sub, names, n, max);
        } else if (l > 4 && !strcmp(e->d_name + l - 4, ".gpg")) {
            snprintf(names[*n], 256, "%.*s", (int) (strlen(sub) - 4), sub);
            (*n)++;
        }
    }
    closedir(d);
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(a, b);
}

int pass_list(char names[][256], int max)
{
    int n = 0;
    scan(pass_dir(), "", names, &n, max);
    qsort(names, (size_t) n, 256, by_name);
    return n;
}

static char *part(const char *s, size_t n)
{
    char *o = malloc(n + 1);
    if (o) {
        memcpy(o, s, n);
        o[n] = 0;
    }
    return o ? o : calloc(1, 1);
}

static void part_free(char **s)
{
    if (*s)
        explicit_bzero(*s, strlen(*s));
    free(*s);
    *s = NULL;
}

void pass_free(PassEntry *e)
{
    part_free(&e->password), part_free(&e->user), part_free(&e->url), part_free(&e->notes);
}

/* line starts with key and a colon: what follows them, else NULL */
static const char *after_key(const char *line, size_t n, const char *key)
{
    size_t k = strlen(key);
    if (n <= k || line[k] != ':' || strncasecmp(line, key, k))
        return NULL;
    const char *v = line + k + 1;
    while (v < line + n && *v == ' ')
        v++;
    return v;
}

void pass_parse(const char *text, PassEntry *e)
{
    static const char *const USER[] = { "user", "username", "login" }, *const URL[] = { "url", "address" };
    size_t l = strcspn(text, "\n"), at = 0;
    e->password = part(text, l);
    e->user = e->url = NULL;
    e->notes = part("", 0);
    char *notes = malloc(strlen(text) + 2);     /* never more than all of it */
    for (const char *p = text[l] ? text + l + 1 : text + l; *p;) {
        size_t n = strcspn(p, "\n");
        int used = 0;
        for (int k = 0; k < 3 && !e->user && !used; k++) {
            const char *v = after_key(p, n, USER[k]);
            if (v)
                e->user = part(v, (size_t) (p + n - v)), used = 1;
        }
        for (int k = 0; k < 2 && !e->url && !used; k++) {
            const char *v = after_key(p, n, URL[k]);
            if (v)
                e->url = part(v, (size_t) (p + n - v)), used = 1;
        }
        if (!used && notes) {
            if (at)
                notes[at++] = '\n';
            memcpy(notes + at, p, n);
            at += n;
        }
        p += n + (p[n] == '\n');
    }
    if (notes) {
        notes[at] = 0;
        part_free(&e->notes);
        e->notes = notes;
    }
    if (!e->user)
        e->user = part("", 0);
    if (!e->url)
        e->url = part("", 0);
}

/* gpg in the background, in the store: the text comes to done (wiped by sx_run afterwards) */
typedef struct {
    PassDone done;
    void *data;
} Job;

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Job *j = data;
    j->done(code == 0, out, j->data);
    free(j);
}

int pass_decrypt(SxApp *app, const char *name, PassDone done, void *data)
{
    char path[1400];
    snprintf(path, sizeof path, "%s/%s.gpg", pass_dir(), name);
    char *argv[] = { "gpg", "--quiet", "--batch", "--yes", "--decrypt", path, NULL };
    Job *j = calloc(1, sizeof *j);
    if (!j)
        return 0;
    j->done = done, j->data = data;
    if (sx_run_async(app, argv, NULL, pass_dir(), 0, job_done, j) < 0) {
        free(j);
        return 0;
    }
    return 1;
}
