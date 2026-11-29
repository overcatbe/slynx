/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The password store, as "pass" lays it out (and AIcove keeps it):
 *
 *   ~/.password-store/.gpg-id       the key everything is encrypted for
 *   <type>/<name>.gpg               line 1 the password, then "user: …", "url: …", then notes;
 *                                   the top folder is the type (web, mail, server …)
 *   .git/                           every change a commit; Sync pulls and pushes
 *
 * GnuPG does the work (the same options as AIcove's passwords.py), in the background: it may
 * ask for the passphrase in its own window (pinentry), and gpg-agent remembers it for a while.
 * We never write a password anywhere but into gpg's pipe; buffers that held one are wiped. */
#define _GNU_SOURCE
#include "pass.h"
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define ALPHABET "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.!+="

const char *pass_dir(void)
{
    static char dir[1024];
    const char *e = getenv("PASSWORD_STORE_DIR"), *home = getenv("HOME");
    snprintf(dir, sizeof dir, "%s", e && *e ? e : "");
    if (!*dir)
        snprintf(dir, sizeof dir, "%s/.password-store", home ? home : ".");
    return dir;
}

static int key_id(char *out, size_t n)
{
    char p[1100];
    snprintf(p, sizeof p, "%s/.gpg-id", pass_dir());
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int ok = fgets(out, (int) n, f) != NULL;
    fclose(f);
    if (ok)
        out[strcspn(out, "\r\n")] = 0;
    return ok && *out;
}

int pass_ready(void)
{
    char k[256];
    return key_id(k, sizeof k);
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

void pass_parse(const char *text, PassEntry *e)
{
    memset(e, 0, sizeof *e);
    const char *nl = strchr(text, '\n');
    size_t l = nl ? (size_t) (nl - text) : strlen(text);
    snprintf(e->password, sizeof e->password, "%.*s", (int) l, text);
    const char *p = nl ? nl + 1 : "";
    size_t at = 0;
    while (*p) {
        const char *end = strchr(p, '\n');
        size_t n = end ? (size_t) (end - p) : strlen(p);
        char line[1024];
        snprintf(line, sizeof line, "%.*s", (int) (n < sizeof line ? n : sizeof line - 1), p);
        char *colon = strchr(line, ':');
        int used = 0;
        if (colon) {
            *colon = 0;
            char *v = colon + 1;
            while (*v == ' ')
                v++;
            if (!*e->user && (!strcasecmp(line, "user") || !strcasecmp(line, "username") || !strcasecmp(line, "login")))
                snprintf(e->user, sizeof e->user, "%s", v), used = 1;
            else if (!*e->url && (!strcasecmp(line, "url") || !strcasecmp(line, "address")))
                snprintf(e->url, sizeof e->url, "%s", v), used = 1;
            if (!used)
                *colon = ':';
        }
        if (!used && at < sizeof e->notes - 2)
            at += (size_t) snprintf(e->notes + at, sizeof e->notes - at, "%s%s", at ? "\n" : "", line);
        p += n + (end ? 1 : 0);
    }
}

void pass_generate(char *out, int len)
{
    unsigned char r[256];
    int fd = open("/dev/urandom", O_RDONLY);
    if (len > 255)
        len = 255;
    if (fd < 0 || read(fd, r, (size_t) len) != len) {
        if (fd >= 0)
            close(fd);
        out[0] = 0;
        return;
    }
    close(fd);
    int n = (int) strlen(ALPHABET);
    for (int i = 0; i < len; i++)
        out[i] = ALPHABET[r[i] % n];
    out[len] = 0;
    explicit_bzero(r, sizeof r);
}

/* letters, digits, . _ @ + - and spaces, folders with /: as AIcove allows */
int pass_valid_name(const char *s)
{
    if (!*s || *s == '/' || s[strlen(s) - 1] == '/' || strstr(s, "//") || strstr(s, ".."))
        return 0;
    for (const char *p = s; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              strchr("._@ +-/", *p)))
            return 0;
    return 1;
}

/* ---- a program in the background: its output collected, then done() ---- */
typedef struct {
    PassDone done;
    void *data;
    char after[64];                 /* "commit": a git commit once it worked */
    char message[300];
} Job;

static int git(const char *const *args, char *out, size_t n);

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Job *j = data;
    int ok = code == 0;
    if (ok && !strcmp(j->after, "commit")) {
        char said[256];
        const char *add[] = { "add", "-A", NULL }, *commit[] = { "commit", "-q", "-m", j->message, NULL };
        if (git(add, said, sizeof said) >= 0)
            git(commit, said, sizeof said);
    }
    j->done(ok, out, j->data);      /* out is wiped by sx_run afterwards (passwords) */
    free(j);
}

/* argv in the background, in the store; input (may be NULL) to its stdin; stdout (and stderr with
 * with_stderr) comes to done */
static int job(SxApp *app, char *const argv[], const char *input, int with_stderr, PassDone done, void *data,
               const char *after, const char *message)
{
    Job *j = calloc(1, sizeof *j);
    if (!j)
        return 0;
    j->done = done, j->data = data;
    snprintf(j->after, sizeof j->after, "%s", after ? after : "");
    snprintf(j->message, sizeof j->message, "%s", message ? message : "");
    if (sx_run_async(app, argv, input, pass_dir(), with_stderr ? SX_RUN_STDERR : 0, job_done, j) < 0) {
        free(j);
        return 0;
    }
    return 1;
}

int pass_decrypt(SxApp *app, const char *name, PassDone done, void *data)
{
    char path[1400];
    snprintf(path, sizeof path, "%s/%s.gpg", pass_dir(), name);
    char *argv[] = { "gpg", "--quiet", "--batch", "--yes", "--decrypt", path, NULL };
    return job(app, argv, NULL, 0, done, data, NULL, NULL);
}

int pass_save(SxApp *app, const char *name, const PassEntry *e, PassDone done, void *data)
{
    char key[256], path[1400], dir[1400];
    if (!key_id(key, sizeof key) || !pass_valid_name(name))
        return 0;
    snprintf(path, sizeof path, "%s/%s.gpg", pass_dir(), name);
    snprintf(dir, sizeof dir, "%s", path);
    for (char *s = dir + strlen(pass_dir()) + 1; (s = strchr(s, '/')); s++) {    /* its folders */
        *s = 0;
        mkdir(dir, 0700);
        *s = '/';
    }
    static char text[4096];
    size_t n = (size_t) snprintf(text, sizeof text, "%s\n", e->password);
    if (*e->user)
        n += (size_t) snprintf(text + n, sizeof text - n, "user: %s\n", e->user);
    if (*e->url)
        n += (size_t) snprintf(text + n, sizeof text - n, "url: %s\n", e->url);
    if (*e->notes)
        snprintf(text + n, sizeof text - n, "%s\n", e->notes);
    char msg[300];
    snprintf(msg, sizeof msg, "Saved %s", name);
    char *argv[] = { "gpg", "--quiet", "--batch", "--yes", "--trust-model", "always", "--no-encrypt-to",
                     "--encrypt", "-r", key, "-o", path, NULL };
    int ok = job(app, argv, text, 1, done, data, "commit", msg);
    explicit_bzero(text, sizeof text);
    return ok;
}

/* git in the store, waiting (quick things: add, commit, rm); its first line into out */
static int git(const char *const *args, char *out, size_t n)
{
    char gd[1100];
    snprintf(gd, sizeof gd, "%s/.git", pass_dir());
    struct stat st;
    if (stat(gd, &st) != 0)
        return -1;                      /* not a git store: nothing to do */
    const char *argv[16] = { "git", "-c", "user.name=slynx", "-c", "user.email=slynx@localhost" };
    int a = 5;
    for (int i = 0; args[i] && a < 15; i++)
        argv[a++] = args[i];
    argv[a] = NULL;
    char *said = NULL;
    int code = sx_run((char *const *) argv, NULL, pass_dir(), SX_RUN_STDERR, &said);
    snprintf(out, n, "%.*s", said ? (int) strcspn(said, "\n") : 0, said ? said : "");
    sx_run_free(said);
    return code < 0 ? 1 : code;
}

int pass_remove(const char *name, char *msg, int len)
{
    char path[1400];
    snprintf(path, sizeof path, "%s/%s.gpg", pass_dir(), name);
    if (!pass_valid_name(name) || unlink(path) != 0) {
        snprintf(msg, (size_t) len, _("Couldn't remove %s."), name);
        return 0;
    }
    char said[256], m[300];
    snprintf(m, sizeof m, "Removed %s", name);
    const char *add[] = { "add", "-A", NULL }, *commit[] = { "commit", "-q", "-m", m, NULL };
    if (git(add, said, sizeof said) >= 0)
        git(commit, said, sizeof said);
    snprintf(msg, (size_t) len, _("%s removed."), name);
    return 1;
}

int pass_sync(SxApp *app, PassDone done, void *data)
{
    /* the other place's changes first, ours on top, then ours to it */
    char *argv[] = { "sh", "-c",
                     "git -c user.name=slynx -c user.email=slynx@localhost pull -q --rebase origin master && "
                     "git push -q origin master", NULL };
    return job(app, argv, NULL, 1, done, data, NULL, NULL);
}
