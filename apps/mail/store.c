/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The cache (apps/mail): per mailbox a folder ~/.cache/slynxmail/<id>/ (0700) with
 *
 *   folders          a line per folder: its use, its name on the server, its name to read
 *   f-<hash>.idx     a folder's heads: a first line "slynxmail-heads 1 <tab> UIDVALIDITY <tab> name",
 *                    then per mail uid, flags, arrival, size, from, to, subject, Message-ID (tabs)
 *   f-<hash>/<uid>   a mail as fetched (opened once: read again from here)
 *
 * Files are written beside and moved over the old (the window reads while a worker writes). A
 * folder's UIDVALIDITY changing on the server throws its cache away (imap.c). The spam list lives
 * with the settings: ~/.config/slynx/mail-spam, an address per line. */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

void store_dir(const Account *a, char *out, size_t n)
{
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynxmail/%s", x, a->id);
    else
        snprintf(out, n, "%s/.cache/slynxmail/%s", h ? h : "/tmp", a->id);
}

static unsigned long long hash(const char *s)
{
    unsigned long long h = 1469598103934665603ULL;
    for (; *s; s++)
        h = (h ^ (unsigned char) *s) * 1099511628211ULL;
    return h;
}

static void path(const Account *a, const char *folder, const char *what, char *out, size_t n)
{
    char d[700];
    store_dir(a, d, sizeof d);
    if (folder)
        snprintf(out, n, "%s/f-%016llx%s", d, hash(folder), what);
    else
        snprintf(out, n, "%s/%s", d, what);
}

static FILE *open_new(const char *file, char *tmp, size_t tn)
{
    if (sx_mkdirs_for(file, 0700))
        return NULL;
    snprintf(tmp, tn, "%s.XXXXXX", file);
    int fd = mkstemp(tmp);
    if (fd < 0)
        return NULL;
    fchmod(fd, 0600);
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        unlink(tmp);
    }
    return f;
}

static int close_new(FILE *f, const char *tmp, const char *file)
{
    int ok = !ferror(f);
    ok &= fclose(f) == 0;
    if (ok && rename(tmp, file) == 0)
        return 1;
    unlink(tmp);
    return 0;
}

int store_folders_read(const Account *a, Folder *out, int max)
{
    char p[800], line[1200];
    path(a, NULL, "folders", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t2)
            continue;
        *t1 = *t2 = 0;
        out[n].use = atoi(line);
        mail_copy(out[n].name, sizeof out[n].name, t1 + 1);
        mail_copy(out[n].shown, sizeof out[n].shown, t2 + 1);
        n++;
    }
    fclose(f);
    return n;
}

int store_folders_write(const Account *a, const Folder *fo, int n)
{
    char p[800], tmp[820];
    path(a, NULL, "folders", p, sizeof p);
    FILE *f = open_new(p, tmp, sizeof tmp);
    if (!f)
        return 0;
    for (int i = 0; i < n; i++)
        fprintf(f, "%d\t%s\t%s\n", fo[i].use, fo[i].name, fo[i].shown);
    return close_new(f, tmp, p);
}

static void clean(char *s)                  /* no tabs or line ends inside a field */
{
    for (; *s; s++)
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
}

int store_head_set(Head *h, const char *from, const char *to, const char *subject, const char *msgid,
                   const char *kw, const char *list)
{
    if (!kw)
        kw = "";
    if (!list)
        list = "";
    size_t a = strlen(from) + 1, b = strlen(to) + 1, c = strlen(subject) + 1, d = strlen(msgid) + 1,
           e = strlen(kw) + 1, g = strlen(list) + 1;
    char *m = malloc(a + b + c + d + e + g);
    if (!m)
        return 0;
    memcpy(m, from, a);
    memcpy(m + a, to, b);
    memcpy(m + a + b, subject, c);
    memcpy(m + a + b + c, msgid, d);
    memcpy(m + a + b + c + d, kw, e);
    memcpy(m + a + b + c + d + e, list, g);
    for (size_t i = 0; i < a + b + c + d + e + g - 1; i++)
        if (m[i] == '\t' || m[i] == '\n' || m[i] == '\r')
            m[i] = ' ';
    free(h->from);
    h->from = m, h->to = m + a, h->subject = m + a + b, h->msgid = m + a + b + c, h->kw = m + a + b + c + d;
    h->list = m + a + b + c + d + e;
    return 1;
}

Head *store_heads_read(const Account *a, const char *folder, int *n, unsigned *validity)
{
    *n = 0;
    *validity = 0;
    char p[800];
    path(a, folder, ".idx", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return NULL;
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    int cap_h = 256, k = 0;
    Head *h = malloc(sizeof *h * (size_t) cap_h);
    if (getline(&line, &cap, f) > 0 && !strncmp(line, "slynxmail-heads 1\t", 18))
        *validity = (unsigned) strtoul(line + 18, NULL, 10);
    else
        goto done;                          /* not ours, or another version: as if none */
    while (h && (len = getline(&line, &cap, f)) > 0) {
        line[strcspn(line, "\n")] = 0;
        char *fld[10];                      /* the 9th (keywords) and 10th (List-Id) are newer */
        int nf = 0;
        for (char *s = line; nf < 10;) {
            fld[nf++] = s;
            char *t = strchr(s, '\t');
            if (!t)
                break;
            *t = 0;
            s = t + 1;
        }
        if (nf < 8)
            continue;
        if (k == cap_h) {
            Head *nh = realloc(h, sizeof *h * (size_t) (cap_h *= 2));
            if (!nh)
                break;
            h = nh;
        }
        Head *x = &h[k];
        memset(x, 0, sizeof *x);
        x->uid = (unsigned) strtoul(fld[0], NULL, 10);
        x->flags = (unsigned) strtoul(fld[1], NULL, 10);
        x->date = (time_t) strtoll(fld[2], NULL, 10);
        x->size = strtol(fld[3], NULL, 10);
        if (x->uid && store_head_set(x, fld[4], fld[5], fld[6], fld[7], nf > 8 ? fld[8] : "",
                                     nf > 9 ? fld[9] : LIST_UNKNOWN))   /* not kept then: fetched once */
            k++;
    }
done:
    free(line);
    fclose(f);
    *n = k;
    return h;
}

int store_heads_write(const Account *a, const char *folder, const Head *h, int n, unsigned validity)
{
    char p[800], tmp[820], name[600];
    path(a, folder, ".idx", p, sizeof p);
    FILE *f = open_new(p, tmp, sizeof tmp);
    if (!f)
        return 0;
    mail_copy(name, sizeof name, folder);
    clean(name);
    fprintf(f, "slynxmail-heads 1\t%u\t%s\n", validity, name);
    for (int i = 0; i < n; i++)
        fprintf(f, "%u\t%u\t%lld\t%ld\t%s\t%s\t%s\t%s\t%s\t%s\n", h[i].uid, h[i].flags, (long long) h[i].date,
                h[i].size, h[i].from, h[i].to, h[i].subject, h[i].msgid, h[i].kw ? h[i].kw : "",
                h[i].list ? h[i].list : "");
    return close_new(f, tmp, p);
}

void store_heads_free(Head *h, int n)
{
    for (int i = 0; h && i < n; i++)
        free(h[i].from);
    free(h);
}

char *store_mail_read(const Account *a, const char *folder, unsigned uid, size_t *n)
{
    char p[800], w[40];
    snprintf(w, sizeof w, "/%u", uid);
    path(a, folder, w, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f)
        return NULL;
    struct stat st;
    char *s = NULL;
    if (fstat(fileno(f), &st) == 0 && (s = malloc((size_t) st.st_size + 1))) {
        *n = fread(s, 1, (size_t) st.st_size, f);
        s[*n] = 0;
    }
    fclose(f);
    return s;
}

int store_mail_write(const Account *a, const char *folder, unsigned uid, const char *raw, size_t n)
{
    char p[800], tmp[820], w[40];
    snprintf(w, sizeof w, "/%u", uid);
    path(a, folder, w, p, sizeof p);
    FILE *f = open_new(p, tmp, sizeof tmp);
    if (!f)
        return 0;
    fwrite(raw, 1, n, f);
    return close_new(f, tmp, p);
}

void store_mail_remove(const Account *a, const char *folder, unsigned uid)
{
    char p[800], w[40];
    snprintf(w, sizeof w, "/%u", uid);
    path(a, folder, w, p, sizeof p);
    unlink(p);
}

static void remove_tree(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char p[1200];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode))
            remove_tree(p);
        else
            unlink(p);
    }
    closedir(d);
    rmdir(dir);
}

void store_forget(const Account *a)
{
    char d[700];
    store_dir(a, d, sizeof d);
    if (*a->id)
        remove_tree(d);
}

/* ---- the spam list: read once, then kept; workers ask from their threads ----
 * a line an entry: an address (their mail is deleted as it comes) or @domain (mail from there goes
 * into Junk) */
static pthread_mutex_t SPAM_LOCK = PTHREAD_MUTEX_INITIALIZER;
static char **SPAM;
static int N_SPAM, SPAM_READ;

static void spam_path(char *p, size_t n)
{
    sx_config_path("slynx/mail-spam", p, n);
}

static void spam_load(void)
{
    if (SPAM_READ)
        return;
    SPAM_READ = 1;
    char p[700], line[600];
    spam_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        char *s = sx_trim(line);
        if (!*s || *s == '#')
            continue;
        for (char *c = s; *c; c++)
            *c = (char) tolower((unsigned char) *c);
        char **ns = realloc(SPAM, sizeof *SPAM * (size_t) (N_SPAM + 1));
        if (!ns)
            break;
        SPAM = ns;
        SPAM[N_SPAM++] = strdup(s);
    }
    fclose(f);
}

static int spam_find(const char *entry)    /* its index, -1 none; the lock held */
{
    for (int i = 0; i < N_SPAM; i++)
        if (SPAM[i] && !strcasecmp(SPAM[i], entry))
            return i;
    return -1;
}

int store_spam_has(const char *address)
{
    const char *at = strrchr(address, '@');
    pthread_mutex_lock(&SPAM_LOCK);
    spam_load();
    int has = spam_find(address) >= 0 ? SPAM_DELETE : at && spam_find(at) >= 0 ? SPAM_JUNK : 0;
    pthread_mutex_unlock(&SPAM_LOCK);
    return has;
}

static int spam_write(void)                 /* the lock held */
{
    char p[700], tmp[720];
    spam_path(p, sizeof p);
    if (sx_mkdirs_for(p, 0700))
        return 0;
    snprintf(tmp, sizeof tmp, "%s.new", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0)
            close(fd);
        return 0;
    }
    fputs("# slynxmail's spam list: an address (its mail is deleted as it comes) or @domain (into Junk)\n", f);
    for (int i = 0; i < N_SPAM; i++)
        if (SPAM[i])
            fprintf(f, "%s\n", SPAM[i]);
    int ok = fclose(f) == 0 && rename(tmp, p) == 0;
    if (!ok)
        unlink(tmp);
    return ok;
}

int store_spam_add(const char *entry)
{
    if (!*entry)
        return 0;
    pthread_mutex_lock(&SPAM_LOCK);
    spam_load();
    int ok = 1;
    if (spam_find(entry) < 0) {
        char **ns = realloc(SPAM, sizeof *SPAM * (size_t) (N_SPAM + 1));
        if (ns) {
            SPAM = ns;
            SPAM[N_SPAM] = strdup(entry);
            for (char *c = SPAM[N_SPAM]; c && *c; c++)
                *c = (char) tolower((unsigned char) *c);
            N_SPAM++;
            ok = spam_write();
        }
    }
    pthread_mutex_unlock(&SPAM_LOCK);
    return ok;
}

int store_spam_remove(const char *entry)
{
    pthread_mutex_lock(&SPAM_LOCK);
    spam_load();
    int i = spam_find(entry), ok = 0;
    if (i >= 0) {
        free(SPAM[i]);
        memmove(&SPAM[i], &SPAM[i + 1], sizeof *SPAM * (size_t) (N_SPAM - i - 1));
        N_SPAM--;
        ok = spam_write();
    }
    pthread_mutex_unlock(&SPAM_LOCK);
    return ok;
}

int store_spam_list(char ***out)
{
    pthread_mutex_lock(&SPAM_LOCK);
    spam_load();
    int n = N_SPAM;
    *out = calloc((size_t) n + 1, sizeof **out);
    for (int i = 0; *out && i < n; i++)
        (*out)[i] = strdup(SPAM[i] ? SPAM[i] : "");
    pthread_mutex_unlock(&SPAM_LOCK);
    return *out ? n : 0;
}

/* ---- where a trashed mail was: "<Message-ID>\t<folder>" a line, the newest last, per mailbox ----
 * Only what slynxmail trashed itself; Back to … reads it, and forgets the line then */
#define TRASHED_MAX 5000                    /* more: the oldest 1000 go */

static void trashed_path(const Account *a, char *p, size_t n)
{
    char d[700];
    store_dir(a, d, sizeof d);
    snprintf(p, n, "%s/trashed", d);
}

static int trashed_read(const Account *a, char ***out)     /* its lines, without their \n */
{
    char p[800], line[1100];
    trashed_path(a, p, sizeof p);
    *out = NULL;
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    char **v = NULL;
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!strchr(line, '\t'))
            continue;
        char **nv = realloc(v, sizeof *v * (size_t) (n + 1));
        if (!nv)
            break;
        v = nv;
        if ((v[n] = strdup(line)))
            n++;
    }
    fclose(f);
    *out = v;
    return n;
}

static void trashed_write(const Account *a, char **v, int n, int from)
{
    char p[800], tmp[820];
    trashed_path(a, p, sizeof p);
    if (sx_mkdirs_for(p, 0700))
        return;
    snprintf(tmp, sizeof tmp, "%s.new", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0)
            close(fd);
        return;
    }
    for (int i = from; i < n; i++)
        if (v[i])
            fprintf(f, "%s\n", v[i]);
    if (fclose(f) != 0 || rename(tmp, p) != 0)
        unlink(tmp);
}

static int trashed_is(const char *line, const char *msgid)
{
    size_t k = strlen(msgid);
    return !strncmp(line, msgid, k) && line[k] == '\t';
}

static void trashed_free(char **v, int n)
{
    for (int i = 0; i < n; i++)
        free(v[i]);
    free(v);
}

/* n mails (their Message-IDs, the folders they were in), one write */
void store_trashed_add(const Account *a, const char *const *msgid, const char *const *folder, int k)
{
    char **v;
    int n = trashed_read(a, &v);
    for (int m = 0; m < k; m++) {
        if (!msgid[m] || !*msgid[m] || strpbrk(msgid[m], "\t\n") || !folder[m] || !*folder[m])
            continue;
        for (int i = 0; i < n; i++)
            if (v[i] && trashed_is(v[i], msgid[m])) {
                free(v[i]);
                v[i] = NULL;
            }
        char line[1100], **nv = realloc(v, sizeof *v * (size_t) (n + 1));
        if (!nv)
            break;
        v = nv;
        snprintf(line, sizeof line, "%s\t%s", msgid[m], folder[m]);
        v[n++] = strdup(line);
    }
    int live = 0;
    for (int i = 0; i < n; i++)
        live += v[i] != NULL;
    int from = 0;                           /* more than TRASHED_MAX: the oldest go */
    for (int drop = live > TRASHED_MAX ? live - TRASHED_MAX + 1000 : 0; drop > 0 && from < n; from++)
        drop -= v[from] != NULL;
    trashed_write(a, v, n, from);
    trashed_free(v, n);
}

int store_trashed_where(const Account *a, const char *msgid, char *folder, size_t fn)
{
    if (!msgid || !*msgid)
        return 0;
    char **v;
    int n = trashed_read(a, &v), hit = 0;
    for (int i = n - 1; i >= 0 && !hit; i--)
        if (trashed_is(v[i], msgid)) {
            mail_copy(folder, fn, strchr(v[i], '\t') + 1);
            hit = 1;
        }
    trashed_free(v, n);
    return hit;
}

void store_trashed_forget(const Account *a, const char *const *msgid, int k)
{
    char **v;
    int n = trashed_read(a, &v), gone = 0;
    for (int m = 0; m < k; m++)
        for (int i = 0; msgid[m] && *msgid[m] && i < n; i++)
            if (v[i] && trashed_is(v[i], msgid[m])) {
                free(v[i]);
                v[i] = NULL;
                gone++;
            }
    if (gone)
        trashed_write(a, v, n, 0);
    trashed_free(v, n);
}

/* ---- keywords ---- */
/* kw with key in it (on) or not: into out, space-separated */
void store_kw_with(const char *kw, const char *key, int on, char *out, size_t n)
{
    size_t k = 0, kl = strlen(key);
    *out = 0;
    for (const char *s = kw ? kw : ""; *s;) {
        while (*s == ' ')
            s++;
        size_t l = strcspn(s, " ");
        if (l && !(l == kl && !strncasecmp(s, key, kl)) && k + l + 2 < n) {
            if (k)
                out[k++] = ' ';
            memcpy(out + k, s, l);
            k += l;
            out[k] = 0;
        }
        s += l;
    }
    if (on && k + kl + 2 < n) {
        if (k)
            out[k++] = ' ';
        memcpy(out + k, key, kl + 1);
    }
}
