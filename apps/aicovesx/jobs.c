/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's jobs: tasks it does on its own, plain text in its folder, jobs/<id>.txt:
 *
 *   name: News digest
 *   when: daily 07:00        or: weekly mon 07:00 · hourly · every 30 (minutes) · once 2026-12-02 07:00
 *   paused: no
 *   tools: web               what it may use (web, pictures, voice; none: no line)
 *   post: aichatsx           the answer and its pictures go into AIchatSX's main room too (none: no line)
 *   model: gemma4-heretic    the model it starts when none runs (none: the persona's); one that runs
 *                            already is used as it is, never stopped for a job
 *                            an empty line, then
 *   What to do, in words …   (the task: yours to write)
 *
 * and how it went in jobs/<id>.state (last-run, last-result, last-error).
 *
 * cron runs them: one line per job that isn't paused in your crontab, each ending in "# aicovesx";
 * every other line of yours stays exactly as it is. A run (aicovesx --job persona/job) needs no
 * window: it uses the model that answers; when none does, it starts the persona's model the way
 * slynxsys does (its llama.c), and the idle stop ends it later. The answer becomes a chat of its
 * own in the persona's chats/ (your task, its answer), so it shows in the chats window. A job that
 * runs once is paused after it ran. */
#define _GNU_SOURCE
#include "buf.h"
#include "jobs.h"
#include "notice.h"
#include "aitools.h"
#include "mailtool.h"
#include "newstool.h"
#include "knowledge.h"
#include "persona-settings.h"
#include "files.h"
#include "machines.h"
#include "longchat.h"
#include "history.h"
#include "stream.h"
#include "never.h"
#include "../slynxsys/llama.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const char *const DAYS[] = { "sun", "mon", "tue", "wed", "thu", "fri", "sat" };
#define MARK "# aicovesx"

/* ---- small things ---- */
static void jobs_dir(const Persona *p, char *out, size_t n)
{
    snprintf(out, n, "%s/jobs", p->dir);
}

/* ---- reading ---- */
static void parse_when(Job *j, const char *v)
{
    char w[32] = "", a[32] = "", b[32] = "";
    sscanf(v, "%31s %31s %31s", w, a, b);
    j->when = WHEN_DAILY;
    j->hour = 7;
    j->minute = 0;
    j->every = 30;
    if (!strcasecmp(w, "hourly")) {
        j->when = WHEN_HOURLY;
    } else if (!strcasecmp(w, "every")) {
        j->when = WHEN_EVERY;
        j->every = atoi(a) > 0 ? atoi(a) : 30;
    } else if (!strcasecmp(w, "weekly")) {
        j->when = WHEN_WEEKLY;
        for (int d = 0; d < 7; d++)
            if (!strncasecmp(a, DAYS[d], 3))
                j->weekday = d;
        sscanf(b, "%d:%d", &j->hour, &j->minute);
    } else if (!strcasecmp(w, "once")) {
        j->when = WHEN_ONCE;
        sscanf(a, "%d-%d-%d", &j->year, &j->month, &j->day);
        sscanf(b, "%d:%d", &j->hour, &j->minute);
    } else {
        sscanf(a, "%d:%d", &j->hour, &j->minute);
    }
    if (j->hour < 0 || j->hour > 23)
        j->hour = 7;
    if (j->minute < 0 || j->minute > 59)
        j->minute = 0;
}

static void read_state(const Persona *p, Job *j)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/jobs/%s.state", p->dir, j->id);
    char *text = file_text(path);
    if (!text)
        return;
    for (char *save = NULL, *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *colon = strchr(line, ':');
        if (!colon)
            continue;
        *colon = 0;
        char *v = sx_trim(colon + 1);
        if (!strcmp(line, "last-run"))
            j->last_run = (time_t) atoll(v);
        else if (!strcmp(line, "last-result"))
            snprintf(j->last_result, sizeof j->last_result, "%s", v);
        else if (!strcmp(line, "last-error"))
            snprintf(j->last_error, sizeof j->last_error, "%s", v);
    }
    free(text);
}

int job_load(const Persona *p, const char *id, Job *j)
{
    memset(j, 0, sizeof *j);
    char path[1300];
    snprintf(path, sizeof path, "%s/jobs/%s.txt", p->dir, id);
    char *text = file_text(path);
    if (!text)
        return 0;
    snprintf(j->id, sizeof j->id, "%s", id);
    snprintf(j->name, sizeof j->name, "%s", id);
    parse_when(j, "daily 07:00");
    Buf other = { 0 };
    const char *at = text;
    while (*at) {                   /* the head: up to the first empty line */
        const char *eol = strchr(at, '\n');
        size_t len = eol ? (size_t) (eol - at) : strlen(at);
        char line[600];
        snprintf(line, sizeof line, "%.*s", (int) (len < sizeof line ? len : sizeof line - 1), at);
        at = eol ? eol + 1 : at + len;
        char raw[600];
        snprintf(raw, sizeof raw, "%s", line);
        sx_trim(line);
        if (!*line)
            break;
        char *colon = strchr(line, ':');
        int used = 0;
        if (colon) {
            *colon = 0;
            char *k = sx_trim(line), *v = sx_trim(colon + 1);
            for (char *c = k; *c; c++)
                *c = (char) tolower((unsigned char) *c);
            if (!strcmp(k, "name"))
                snprintf(j->name, sizeof j->name, "%s", v), used = 1;
            else if (!strcmp(k, "when"))
                parse_when(j, v), used = 1;
            else if (!strcmp(k, "paused"))
                j->paused = !strcasecmp(v, "yes") || !strcasecmp(v, "on"), used = 1;
            else if (!strcmp(k, "tools"))
                j->tools = tools_parse(v), used = 1;
            else if (!strcmp(k, "post") && !strcasecmp(v, "aichatsx"))
                j->post = used = 1;
            else if (!strcmp(k, "model"))
                snprintf(j->model, sizeof j->model, "%s", v), used = 1;
        }
        if (!used) {
            buf_puts(&other, sx_trim(raw));
            buf_puts(&other, "\n");
        }
    }
    j->task = strdup(at);
    if (j->task)
        sx_trim(j->task);
    j->other = other.s ? other.s : strdup("");
    free(text);
    if (!j->task || !j->other) {
        job_free(j);
        return 0;
    }
    read_state(p, j);
    return 1;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const Job *) a)->name, ((const Job *) b)->name);
}

int jobs_load(const Persona *p, Job **out)
{
    *out = NULL;
    char dir[1200];
    jobs_dir(p, dir, sizeof dir);
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int n = 0, cap = 0;
    Job *v = NULL;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || l - 4 >= sizeof v->id || strcmp(e->d_name + l - 4, ".txt"))
            continue;
        if (n == cap) {
            Job *t = realloc(v, sizeof *v * (size_t) (cap = cap ? cap * 2 : 8));
            if (!t)
                break;
            v = t;
        }
        char id[96];
        snprintf(id, sizeof id, "%.*s", (int) (l - 4), e->d_name);
        if (job_load(p, id, &v[n]))
            n++;
    }
    closedir(d);
    if (n)
        qsort(v, (size_t) n, sizeof *v, by_name);
    *out = v;
    return n;
}

void job_free(Job *j)
{
    free(j->task);
    free(j->other);
    j->task = j->other = NULL;
}

void jobs_free(Job *j, int n)
{
    for (int i = 0; i < n; i++)
        job_free(&j[i]);
    free(j);
}

/* ---- writing ---- */
static void when_line(const Job *j, char *out, size_t n)
{
    switch (j->when) {
    case WHEN_WEEKLY: snprintf(out, n, "weekly %s %02d:%02d", DAYS[j->weekday % 7], j->hour, j->minute); break;
    case WHEN_HOURLY: snprintf(out, n, "hourly"); break;
    case WHEN_EVERY: snprintf(out, n, "every %d", j->every); break;
    case WHEN_ONCE: snprintf(out, n, "once %04d-%02d-%02d %02d:%02d", j->year, j->month, j->day, j->hour, j->minute); break;
    default: snprintf(out, n, "daily %02d:%02d", j->hour, j->minute); break;
    }
}

/* a file name from a name: small letters, digits and -, unique in jobs/ */
static void new_id(const Persona *p, const char *name, char *id, size_t n)
{
    char base[64];
    size_t k = 0;
    int dash = 0;
    for (const unsigned char *s = (const unsigned char *) name; *s && k < sizeof base - 5; s++) {
        if (isalnum(*s) || *s >= 0x80) {
            if (dash && k)
                base[k++] = '-';
            base[k++] = (char) tolower(*s);
            dash = 0;
        } else {
            dash = 1;
        }
    }
    base[k] = 0;
    if (!*base)
        snprintf(base, sizeof base, "job");
    for (int i = 1; i < 1000; i++) {
        char path[1400];
        if (i == 1)
            snprintf(id, n, "%s", base);
        else
            snprintf(id, n, "%s-%d", base, i);
        snprintf(path, sizeof path, "%s/jobs/%s.txt", p->dir, id);
        if (access(path, F_OK) != 0)
            return;
    }
}

int job_save(const Persona *p, Job *j)
{
    if (!*j->id)
        new_id(p, j->name, j->id, sizeof j->id);
    char when[80];
    when_line(j, when, sizeof when);
    Buf b = { 0 };
    buf_putf(&b, "name: %s\nwhen: %s\npaused: %s\n", j->name, when, j->paused ? "yes" : "no");
    if (j->tools) {
        char t[64];
        tools_text(j->tools, t, sizeof t);
        buf_putf(&b, "tools: %s\n", t);
    }
    if (j->post)
        buf_puts(&b, "post: aichatsx\n");
    if (*j->model)
        buf_putf(&b, "model: %s\n", j->model);
    buf_puts(&b, j->other ? j->other : "");
    buf_puts(&b, "\n");
    buf_puts(&b, j->task ? j->task : "");
    if (j->task && *j->task)
        buf_puts(&b, "\n");
    char path[1300];
    snprintf(path, sizeof path, "%s/jobs/%s.txt", p->dir, j->id);
    int err = b.s ? text_write(path, b.s) : ENOMEM;
    free(b.s);
    return err;
}

static int save_state(const Persona *p, const Job *j)
{
    char path[1300], text[1000];
    snprintf(path, sizeof path, "%s/jobs/%s.state", p->dir, j->id);
    snprintf(text, sizeof text, "last-run: %lld\nlast-result: %s\nlast-error: %s\n", (long long) j->last_run,
             j->last_result, j->last_error);
    return text_write(path, text);
}

int job_trash(const Persona *p, const Job *j)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/jobs/%s.txt", p->dir, j->id);
    int err = sx_trash(path);
    snprintf(path, sizeof path, "%s/jobs/%s.state", p->dir, j->id);
    unlink(path);
    return err;
}

/* ---- when ---- */
void job_when_text(const Job *j, char *out, size_t n)
{
    static const char *const DAY_N[] = { N_("Sundays"), N_("Mondays"), N_("Tuesdays"), N_("Wednesdays"),
                                         N_("Thursdays"), N_("Fridays"), N_("Saturdays") };
    switch (j->when) {
    case WHEN_WEEKLY:
        /* TRANSLATORS: Mondays at 07:00 */
        snprintf(out, n, _("%s at %02d:%02d"), _(DAY_N[j->weekday % 7]), j->hour, j->minute);
        break;
    case WHEN_HOURLY: snprintf(out, n, "%s", _("hourly")); break;
    case WHEN_EVERY:
        if (j->every >= 60 && j->every % 60 == 0)
            snprintf(out, n, _("every %d h"), j->every / 60);
        else
            snprintf(out, n, _("every %d min"), j->every);
        break;
    case WHEN_ONCE:
        snprintf(out, n, _("once, %04d-%02d-%02d %02d:%02d"), j->year, j->month, j->day, j->hour, j->minute);
        break;
    default: snprintf(out, n, _("daily at %02d:%02d"), j->hour, j->minute); break;
    }
}

time_t job_next(const Job *j, time_t now)
{
    if (j->paused)
        return 0;
    struct tm t;
    localtime_r(&now, &t);
    t.tm_sec = 0;
    t.tm_isdst = -1;
    switch (j->when) {
    case WHEN_HOURLY:
        t.tm_min = 0;
        t.tm_hour++;
        return mktime(&t);
    case WHEN_EVERY: {
        int e = j->every;
        if (e < 60) {               /* at the minutes that e divides, as cron counts */
            t.tm_min = (t.tm_min / e + 1) * e;
            return mktime(&t);      /* mktime carries 60 over into the next hour */
        }
        int h = e / 60;
        t.tm_min = 0;
        t.tm_hour = (t.tm_hour / h + 1) * h;
        return mktime(&t);
    }
    case WHEN_ONCE: {
        struct tm o = { 0 };
        o.tm_year = j->year - 1900;
        o.tm_mon = j->month - 1;
        o.tm_mday = j->day;
        o.tm_hour = j->hour;
        o.tm_min = j->minute;
        o.tm_isdst = -1;
        time_t at = mktime(&o);
        return at > now ? at : 0;
    }
    case WHEN_WEEKLY:
    default:
        t.tm_hour = j->hour;
        t.tm_min = j->minute;
        for (int add = 0; add < 8; add++) {
            struct tm c = t;
            c.tm_mday += add;
            time_t at = mktime(&c);
            struct tm back;
            localtime_r(&at, &back);
            if (at > now && (j->when != WHEN_WEEKLY || back.tm_wday == j->weekday % 7))
                return at;
        }
        return 0;
    }
}

/* the five cron fields */
static void cron_when(const Job *j, char *out, size_t n)
{
    switch (j->when) {
    case WHEN_WEEKLY: snprintf(out, n, "%d %d * * %d", j->minute, j->hour, j->weekday % 7); break;
    case WHEN_HOURLY: snprintf(out, n, "0 * * * *"); break;
    case WHEN_EVERY:
        if (j->every < 60)
            snprintf(out, n, "*/%d * * * *", j->every);
        else
            snprintf(out, n, "0 */%d * * *", j->every / 60);
        break;
    case WHEN_ONCE: snprintf(out, n, "%d %d %d %d *", j->minute, j->hour, j->day, j->month); break;
    default: snprintf(out, n, "%d %d * * *", j->minute, j->hour); break;
    }
}

/* ---- running a program, its output caught ---- */
static int run(char *const argv[], const char *input, Buf *out)
{
    int in[2] = { -1, -1 }, o[2];
    if (pipe2(o, O_CLOEXEC) != 0)
        return -1;
    if (input && pipe2(in, O_CLOEXEC) != 0) {
        close(o[0]);
        close(o[1]);
        return -1;
    }
    pid_t p = fork();
    if (p == 0) {
        int from = input ? in[0] : open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (from >= 0)
            dup2(from, 0);
        else
            close(0);
        dup2(o[1], 1);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0)
            dup2(dn, 2);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(o[1]);
    if (input) {
        close(in[0]);
        size_t n = strlen(input), done = 0;
        while (done < n) {
            ssize_t w = write(in[1], input + done, n - done);
            if (w <= 0)
                break;
            done += (size_t) w;
        }
        close(in[1]);
    }
    char buf[8192];
    ssize_t got;
    while ((got = read(o[0], buf, sizeof buf - 1)) > 0) {
        buf[got] = 0;
        if (out)
            buf_puts(out, buf);
    }
    close(o[0]);
    int st = 0;
    if (p < 0)
        return -1;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ---- cron ---- */
int jobs_cron_sync(char *msg, size_t n)
{
    const char *file = getenv("AICOVESX_CRONTAB");
    Buf old = { 0 };
    if (file && *file) {
        char *t = file_text(file);
        if (t) {
            buf_puts(&old, t);
            free(t);
        }
    } else {
        char *argv[] = { "crontab", "-l", NULL };
        run(argv, NULL, &old);      /* none yet: nothing (and a non-zero exit) */
    }
    Buf now = { 0 };
    buf_puts(&now, "");
    for (char *save = NULL, *line = strtok_r(old.s ? old.s : (char[]) { 0 }, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save))
        if (!strstr(line, MARK)) {  /* yours: as it is */
            buf_puts(&now, line);
            buf_puts(&now, "\n");
        }
    free(old.s);
    char exe[1024];
    aicovesx_path(exe, sizeof exe);
    Persona *ps;
    int np = personas_load(&ps), lines = 0;
    for (int i = 0; i < np; i++) {
        Job *js;
        int nj = jobs_load(&ps[i], &js);
        for (int k = 0; k < nj; k++) {
            if (js[k].paused)
                continue;
            char when[64];
            cron_when(&js[k], when, sizeof when);
            buf_putf(&now, "%s '%s' --job '%s/%s' %s %s\n", when, exe, ps[i].id, js[k].id, MARK, js[k].name);
            lines++;
        }
        jobs_free(js, nj);
    }
    personas_free(ps, np);
    int err;
    if (file && *file) {
        err = text_write(file, now.s);
    } else {
        char *argv[] = { "crontab", "-", NULL };
        err = run(argv, now.s, NULL) == 0 ? 0 : EIO;
    }
    free(now.s);
    if (msg)
        snprintf(msg, n, err ? _("Couldn't write the crontab") : _("%d jobs in the crontab"), lines);
    return err;
}

/* ---- a run ---- */
static void used_now(void)
{
    llama_used();
}

/* the model that answers (its id into out), 0 none */
/* obj without key (a copy): the JSON has no way to take one out */
static SxJson *without_key(const SxJson *obj, const char *key)
{
    SxJson *o = sx_json_new_object();
    for (size_t i = 0; i < sx_json_len(obj); i++) {
        const char *k = sx_json_key_at(obj, i);
        if (!k || !strcmp(k, key))
            continue;
        char *t = sx_json_write(sx_json_at(obj, i), 0);
        sx_json_set(o, k, t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_null());
        free(t);
    }
    return o;
}

/* A job's tools in the context, as the chat's (main.c fit_then_send), waiting: past LC_TRIGGER its
 * older tool rounds are summed up (the newest stays word for word) and the summary goes after the
 * prompt under its line (persona-settings.c story-so-far); past LC_LAST with nothing left to sum up, no more tools (it answers). */
static void job_fit(SxJson **req, SxJson **msgs, char **tool_sum, int *no_tools, const char *system)
{
    for (int pass = 0; pass < 2 && !*no_tools; pass++) {
        char *mt = sx_json_write(*msgs, 0);
        sx_json_set(*req, "messages", mt ? sx_json_parse(mt, (size_t) -1, NULL) : sx_json_new_array());
        free(mt);
        char *all = sx_json_write(*req, 0);
        int n_ctx = 0, used = all ? lc_count_now(all, &n_ctx) : -1;
        free(all);
        if (used < 0 || n_ctx <= 0 || used <= LC_TRIGGER * n_ctx)
            return;
        int first = -1, newest = -1;
        for (int i = 0; i < (int) sx_json_len(*msgs); i++)
            if (sx_json_get(sx_json_at(*msgs, (size_t) i), "tool_calls")) {
                if (first < 0)
                    first = i;
                newest = i;
            }
        if (pass == 0 && first >= 0 && newest > first) {
            char why[400], *tr = lc_tools_transcript(*msgs, first, newest);
            char *sum = tr ? lc_sum_up_now(*tool_sum ? *tool_sum : "", tr, n_ctx, why, sizeof why) : NULL;
            free(tr);
            if (sum) {
                free(*tool_sum);
                *tool_sum = sum;
                SxJson *now = sx_json_new_array(), *sm = sx_json_new_object();
                char *text = NULL;
                if (asprintf(&text, "%s%s%s\n%s", system && *system ? system : "", system && *system ? "\n\n" : "",
                             persona_setting(PS_STORY), sum) < 0)
                    text = NULL;
                sx_json_set(sm, "role", sx_json_new_string("system"));
                sx_json_set(sm, "content", sx_json_new_string(text ? text : sum));
                free(text);
                sx_json_push(now, sm);
                for (int i = 0; i < (int) sx_json_len(*msgs); i++) {
                    const SxJson *one = sx_json_at(*msgs, (size_t) i);
                    if ((i >= first && i < newest) || !strcmp(sx_json_str_or(sx_json_get(one, "role"), ""), "system"))
                        continue;   /* the summed-up rounds, and the old system message (in sm now) */
                    char *t = sx_json_write(one, 0);
                    sx_json_push(now, t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_object());
                    free(t);
                }
                sx_json_free(*msgs);
                *msgs = now;
                continue;           /* counted again */
            }
        }
        if (used > LC_LAST * n_ctx) {
            SxJson *r = without_key(*req, "tools");
            sx_json_free(*req);
            *req = r;
            *no_tools = 1;
        }
        return;
    }
}

/* a link a line behind the answer: "- Read: https://…" */
static void links_under(Buf *b, const char *links, const char *line)
{
    for (const char *l = links ? links : ""; *l; l += strcspn(l, "\n") + 1) {
        char one[2000], whole[2200];
        snprintf(one, sizeof one, "%.*s", (int) strcspn(l, "\n"), l);
        snprintf(whole, sizeof whole, line, one);
        buf_puts(b, "\n- ");
        buf_puts(b, whole);
    }
}

static int answering(char *out, size_t n)
{
    Buf b = { 0 };
    char *argv[] = { "curl", "-s", "--max-time", "3", (char *) ai_url("/v1/models"), NULL };
    int ok = run(argv, NULL, &b) == 0 && b.s;
    *out = 0;
    if (ok) {
        SxJson *j = sx_json_parse(b.s, (size_t) -1, NULL);
        const char *id = sx_json_str(sx_json_get(sx_json_at(sx_json_get(j, "data"), 0), "id"));
        if (id)
            snprintf(out, n, "%s", id);
        sx_json_free(j);
    }
    free(b.s);
    return *out != 0;
}

/* none answers: the persona's model started (its first in models: that slynxsys has here), waited for */
static int start_model(const Persona *p, const char *wanted, char *running, size_t n, char *err, size_t en)
{
    if (!llama_running(NULL, 0)) {
        static Launcher l[64];
        int nl = llama_launchers_load(l, 64), pick = -1;
        char list[700];                 /* the job's own model first, then the persona's */
        snprintf(list, sizeof list, "%s%s%s", wanted ? wanted : "", wanted && *wanted ? "," : "", p->models);
        for (char *save = NULL, *one = strtok_r(list, ",", &save); one && pick < 0; one = strtok_r(NULL, ",", &save)) {
            sx_trim(one);
            for (int i = 0; i < nl; i++)
                if (!strcasecmp(l[i].id, one) && !*l[i].host && l[i].present)
                    pick = i;
        }
        for (int i = 0; i < nl && pick < 0; i++)    /* else the first that can run here */
            if (!*l[i].host && l[i].present)
                pick = i;
        if (pick < 0) {
            snprintf(err, en, "%s", _("No model to start"));
            return 0;
        }
        if (!llama_start(&l[pick], err, (int) en))
            return 0;
    }
    for (int i = 0; i < 600; i++) {     /* a big model takes its time: 10 minutes at most */
        if (answering(running, n))
            return 1;
        if (!llama_running(NULL, 0)) {
            snprintf(err, en, "%s", _("The model stopped while starting"));
            return 0;
        }
        sleep(1);
    }
    snprintf(err, en, "%s", _("The model didn't answer in time"));
    return 0;
}

/* a message of the chat it makes, as history_save writes them: who "you", "model" (name: the persona's)
 * or "picture" */
static void put_message(SxJson *messages, const char *who, const char *name, const char *text)
{
    SxJson *m = sx_json_new_object();
    sx_json_set(m, "who", sx_json_new_string(who));
    if (name)
        sx_json_set(m, "name", sx_json_new_string(name));
    sx_json_set(m, "text", sx_json_new_string(text));
    sx_json_push(messages, m);
}

/* the answer into AIchatSX, by the aichatsx beside this program: {"name","job","text","pictures":[path]}. No window
 * open: nothing happens, the answer is a chat here as always */
static void post_result(const Persona *p, const Job *j, const char *answer, const char *file, char pics[][200], int n)
{
    char prog[1200], where[1300], *path;
    ssize_t k = readlink("/proc/self/exe", prog, sizeof prog - 20);
    prog[k > 0 ? k : 0] = 0;
    char *slash = strrchr(prog, '/');
    if (!slash)
        return;
    strcpy(slash, "/aichatsx");
    SxJson *o = sx_json_new_object(), *all = sx_json_new_array();
    sx_json_set(o, "name", sx_json_new_string(p->name));
    sx_json_set(o, "job", sx_json_new_string(j->name));
    sx_json_set(o, "text", sx_json_new_string(answer));
    history_chat_dir(p, file, where, sizeof where);
    for (int i = 0; i < n; i++) {
        if (asprintf(&path, "%s/%s", where, pics[i]) < 0)
            break;
        sx_json_push(all, sx_json_new_string(path));
        free(path);
    }
    sx_json_set(o, "pictures", all);
    char *body = sx_json_write(o, 0), *argv[] = { prog, "--job", "-", NULL };
    if (body)
        sx_run(argv, body, NULL, SX_RUN_QUIET, NULL);
    free(body);
    sx_json_free(o);
}

int job_run(const char *persona_id, const char *job_id)
{
    Persona p;
    if (!persona_load(persona_id, &p)) {
        fprintf(stderr, "aicovesx: no persona %s\n", persona_id);
        return 2;
    }
    Job j;
    if (!job_load(&p, job_id, &j)) {
        fprintf(stderr, "aicovesx: %s has no job %s\n", p.name, job_id);
        persona_free(&p);
        return 2;
    }
    char running[300], err[700] = "";
    int ok = answering(running, sizeof running) || start_model(&p, j.model, running, sizeof running, err, sizeof err);
    char *answer = NULL;
    char pics[8][200];              /* pictures it made */
    char cfile[CHAT_FILE] = "";     /* its chat (chats/<when>/chat.json): named with its first picture, else at the end */
    int n_pics = 0;
    if (ok) {
        used_now();
        SxJson *req = sx_json_new_object(), *msgs = sx_json_new_array();
        /* its knowledge after the prompt (as in the chat): the model's context from /props */
        int n_ctx = 8192, look_up = 0;
        {
            Buf pr = { 0 };
            char *argv[] = { "curl", "-s", "--max-time", "20", (char *) ai_url("/props"), NULL };
            if (run(argv, NULL, &pr) == 0 && pr.s) {
                SxJson *j = sx_json_parse(pr.s, (size_t) -1, NULL);
                long n = sx_json_int(sx_json_get(sx_json_get(j, "default_generation_settings"), "n_ctx"), 0);
                if (n > 0)
                    n_ctx = (int) n;
                sx_json_free(j);
            }
            free(pr.s);
        }
        char *known = knowledge_for_prompt(&p, n_ctx, 1, &look_up), *system = NULL;
        int paints = (j.tools & TOOL_PICTURES) != 0;
        char like[700] = "";
        if (paints)
            persona_like_line(&p, like, sizeof like);
        if (asprintf(&system, "%s%s%s%s%s%s%s%s%s", p.prompt, *p.prompt && known && *known ? "\n\n" : "", known ? known : "",
                     *p.files ? "\n\n" : "", *p.files ? persona_setting(PS_FILES) : "",
                     paints ? "\n\n" : "", paints ? PICTURES_HINT : "", *like ? "\n\n" : "", like) < 0)
            system = NULL;
        free(known);
        if (system && *sx_trim(system)) {
            SxJson *m = sx_json_new_object();
            sx_json_set(m, "role", sx_json_new_string("system"));
            sx_json_set(m, "content", sx_json_new_string(system));
            sx_json_push(msgs, m);
        }
        char *tool_sum = NULL;      /* its older tool rounds summed up (job_fit) */
        int no_tools = 0;
        SxJson *m = sx_json_new_object();
        sx_json_set(m, "role", sx_json_new_string("user"));
        sx_json_set(m, "content", sx_json_new_string(j.task));
        sx_json_push(msgs, m);
        sx_json_set(req, "stream", sx_json_new_bool(0));
        int web = (j.tools & TOOL_WEB) && p.mail <= 0;      /* with the mails: no web */
        int news = (j.tools & TOOL_NEWS) != 0, pages = web || news, searches = web && aitools_can_search();
        SxJson *defs = aitools_defs((j.tools & ~TOOL_WEB) | (web ? TOOL_WEB : pages ? AITOOLS_PAGES : 0));
        SxJson *nt = news_tools(news);
        for (int i = 0; i < (int) sx_json_len(nt); i++) {
            if (!defs)
                defs = sx_json_new_array();
            sx_json_push(defs, sx_json_copy(sx_json_at(nt, i)));
        }
        sx_json_free(nt);
        SxJson *et = mail_tools(p.mail);
        for (int i = 0; i < (int) sx_json_len(et); i++) {
            if (!defs)
                defs = sx_json_new_array();
            sx_json_push(defs, sx_json_copy(sx_json_at(et, i)));
        }
        sx_json_free(et);
        SxJson *ft = files_tools(p.files);      /* this machine's files, as its "files:" says */
        SxJson *mt = machines_tools(p.machines, 0);     /* its machines: looking only (nobody to say yes) */
        if (mt) {
            if (!defs)
                defs = sx_json_new_array();
            for (int i = 0; i < (int) sx_json_len(mt); i++) {
                char *t = sx_json_write(sx_json_at(mt, i), 0);
                sx_json_push(defs, t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_object());
                free(t);
            }
            sx_json_free(mt);
        }
        if (ft) {
            if (!defs)
                defs = sx_json_new_array();
            for (int i = 0; i < (int) sx_json_len(ft); i++) {
                char *t = sx_json_write(sx_json_at(ft, i), 0);
                sx_json_push(defs, t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_object());
                free(t);
            }
            sx_json_free(ft);
        }
        if (look_up) {              /* too big for the prompt: looked up */
            SxJson *k = knowledge_tools();
            if (!defs)
                defs = sx_json_new_array();
            for (int i = 0; i < (int) sx_json_len(k); i++) {
                char *t = sx_json_write(sx_json_at(k, i), 0);
                sx_json_push(defs, t ? sx_json_parse(t, (size_t) -1, NULL) : sx_json_new_object());
                free(t);
            }
            sx_json_free(k);
        }
        if (defs)
            sx_json_set(req, "tools", defs);
        persona_settings_to(&p, running, req);
        never_to(req, running);
        int looked = 0;                     /* it has read a file or a machine: from then on no address it made up */
        Buf found = { 0 };                  /* where addresses may come from: the task, searches, pages */
        buf_puts(&found, j.task);
        Buf given = { 0 };                  /* without a search of the web only these: the task's, slynxnews' */
        buf_puts(&given, j.task);
        Buf refused = { 0 };                /* pages that couldn't be read, one a line: not opened again in this run */
        Buf opened = { 0 };                 /* pages it really read, one a line */
        int useless = 0;                    /* links asked for again after that, or made up: at the third it has to answer */
        while (!answer && !*err) {        /* no fixed number of rounds: the context ends it (job_fit) */
            char *mt = sx_json_write(msgs, 0);     /* the messages so far (with the tools' answers) */
            sx_json_set(req, "messages", mt ? sx_json_parse(mt, (size_t) -1, NULL) : sx_json_new_array());
            free(mt);
            char *raw = sx_json_write(req, 0), *body = raw ? ai_request(raw) : NULL;
            free(raw);
            Buf out = { 0 };
            char *argv[] = { "curl", "-s", "--max-time", "1800", "-H", "Content-Type: application/json",
                             "--data-binary", "@-", (char *) ai_url("/v1/chat/completions"), NULL };
            int code = body ? run(argv, body, &out) : -1;
            free(body);
            SxJson *res = code == 0 && out.s ? sx_json_parse(out.s, (size_t) -1, NULL) : NULL;
            SxJson *msg = sx_json_get(sx_json_at(sx_json_get(res, "choices"), 0), "message");
            const char *text = sx_json_str(sx_json_get(msg, "content"));
            const char *e = sx_json_str(sx_json_get(sx_json_get(res, "error"), "message"));
            SxJson *calls = sx_json_get(msg, "tool_calls");
            if (calls && sx_json_len(calls) && !no_tools) {     /* tools first, then it goes on */
                SxJson *a_ = sx_json_new_object();
                sx_json_set(a_, "role", sx_json_new_string("assistant"));
                sx_json_set(a_, "content", sx_json_new_string(text ? text : ""));
                char *ct = sx_json_write(calls, 0);
                sx_json_set(a_, "tool_calls", ct ? sx_json_parse(ct, (size_t) -1, NULL) : sx_json_new_array());
                free(ct);
                sx_json_push(msgs, a_);
                for (int k = 0; k < (int) sx_json_len(calls); k++) {
                    SxJson *c = sx_json_at(calls, k), *fn = sx_json_get(c, "function");
                    const char *name = sx_json_str(sx_json_get(fn, "name")), *args = sx_json_str(sx_json_get(fn, "arguments"));
                    char pic[200] = "", url[2000] = "";
                    char *result;
                    if (name && !strcmp(name, "read_web_page")) {
                        aitools_page_url(args, url, sizeof url);
                        useless += !*url;   /* no address at all */
                    }
                    if (name && (files_is_tool(name) || machines_is_tool(name)))
                        looked = 1;
                    if (aitools_is_web(name) && !pages)     /* never offered: off is off */
                        result = strdup("The web is switched off.");
                    else if (aitools_is_web(name) && !searches && (!*url || !aitools_url_in(url, given.s))) {
                        useless += *url != 0;
                        result = strdup(!*url ? "There is no web search here."
                                              : "Not opened: only links from read_slynxnews or from the task are opened.");
                    } else if (*url && looked && !aitools_url_in(url, found.s)) {    /* main.c asks you; here is nobody to ask */
                        useless++;
                        result = strdup("Not opened: you have read files or a machine, so only addresses from the task or "
                                        "from web_search are opened.");
                    } else if (*url && refused.s && aitools_url_in(url, refused.s)) {
                        useless++;
                        if (asprintf(&result, "%s: not opened again, it couldn't be read before.", url) < 0)
                            result = strdup("Not opened again, it couldn't be read before.");
                    } else if (files_is_write(name)) {     /* nobody here to ask: as AIcove, not approved */
                        char *answer, *title = NULL, *message = NULL;
                        FilesWrite *fw = files_prepare(&p, name, args ? args : "{}", &answer, &title, &message);
                        result = fw ? files_commit(fw, 0) : answer;
                        free(title);
                        free(message);
                    } else if (files_is_tool(name))
                        result = files_run(&p, name, args ? args : "{}");
                    else if (machines_is_run(name))     /* nobody here to say yes */
                        result = machines_refuse(&p, args ? args : "{}");
                    else if (machines_is_tool(name))
                        result = machines_look_now(&p, name, args ? args : "{}");
                    else if (p.mail > 0 && mail_is_tool(name))
                        result = mail_run_now(p.mail, name, args);
                    else if (news_is_tool(name))
                        result = news ? news_run_now(args, n_ctx) : strdup("You may not read slynxnews.");
                    else if (knowledge_is_tool(name))
                        result = knowledge_run(&p, name, args ? args : "{}");
                    else
                    {                   /* a picture: into the run's chat folder (named with the first) */
                        char where[1300];
                        if (!*cfile)
                            history_name_new(&p, cfile);
                        history_chat_dir(&p, cfile, where, sizeof where);
                        result = aitools_run_now(p.dir, where, p.lora, name ? name : "", args ? args : "{}", pic,
                                                 sizeof pic);
                    }
                    if (*url && !(refused.s && aitools_url_in(url, refused.s)) && aitools_not_read(result)) {
                        useless += !aitools_url_in(url, found.s);
                        buf_puts(&refused, url);
                        buf_puts(&refused, "\n");
                    }
                    if (*url && result && *result == '[' && !(opened.s && aitools_url_in(url, opened.s))) {
                        buf_puts(&opened, url);
                        buf_puts(&opened, "\n");
                    }
                    if (news_is_tool(name) && result && news) {
                        buf_puts(&given, "\n");
                        buf_puts(&given, result);
                        buf_puts(&found, "\n");
                        buf_puts(&found, result);
                    }
                    if (aitools_is_web(name) && result && (!*url || !looked || aitools_url_in(url, found.s))) {
                        buf_puts(&found, "\n");
                        buf_puts(&found, result);
                    }
                    if (*pic && n_pics < 8)     /* goes into its chat, after the answer */
                        snprintf(pics[n_pics++], sizeof pics[0], "%s", pic);
                    SxJson *t = sx_json_new_object();
                    sx_json_set(t, "role", sx_json_new_string("tool"));
                    sx_json_set(t, "tool_call_id", sx_json_new_string(sx_json_str(sx_json_get(c, "id")) ?: "call"));
                    sx_json_set(t, "content", sx_json_new_string(result ? result : ""));
                    sx_json_push(msgs, t);
                    free(result);
                }
                /* a helper (pictures) put the model away (one GPU): back before it goes on */
                if (!answering(running, sizeof running))
                    start_model(&p, j.model, running, sizeof running, err, sizeof err);
                if (!*err)
                    job_fit(&req, &msgs, &tool_sum, &no_tools, system);
                if (useless >= 3 && !no_tools) {
                    SxJson *r = without_key(req, "tools");
                    sx_json_free(req);
                    req = r;
                    no_tools = 1;
                }
            } else if (text && *text) {
                answer = strdup(text);
            } else {
                snprintf(err, sizeof err, "%s", e ? e : code == 0 ? _("No answer") : _("The model didn't answer"));
            }
            sx_json_free(res);
            free(out.s);
        }
        sx_json_free(req);
        sx_json_free(msgs);
        free(tool_sum);
        free(system);
        free(found.s);
        free(given.s);
        if (answer && pages) {              /* what it read and what not: the program says it, not the model */
            Buf whole = { 0 };
            buf_puts(&whole, answer);
            buf_puts(&whole, "\n");
            /* TRANSLATORS: under a job's answer: a web page the persona read; %s = its link */
            links_under(&whole, opened.s, _("Read: %s"));
            if (!opened.s) {
                buf_puts(&whole, "\n- ");
                /* TRANSLATORS: under a job's answer: the persona opened no web page */
                buf_puts(&whole, _("Read: nothing"));
            }
            /* TRANSLATORS: under a job's answer: a web page the persona couldn't read; %s = its link */
            links_under(&whole, refused.s, _("Not read: %s"));
            if (whole.s) {
                free(answer);
                answer = whole.s;
            }
        }
        free(opened.s);
        free(refused.s);
        used_now();
    }
    j.last_run = time(NULL);
    *j.last_error = 0;
    char gist[400] = "";            /* the notice: how the answer begins */
    if (answer) {
        size_t k = 0;
        for (const char *a = answer; *a && k < 300; a++)
            gist[k++] = *a == '\n' ? ' ' : *a;
        while (k && ((unsigned char) gist[k - 1] & 0xc0) == 0x80)   /* never half a letter */
            k--;
        if (k && (unsigned char) gist[k - 1] >= 0xc0)
            k--;
        gist[k] = 0;
        if (strlen(answer) > k)
            snprintf(gist + k, sizeof gist - k, " …");
    }
    if (answer) {                   /* a chat of its own, as the chats window shows them (its folder) */
        if (!*cfile)
            history_name_new(&p, cfile);
        const char *file = cfile;
        char *title = NULL, model[300];     /* "Shout 12", and the model that really answered */
        if (asprintf(&title, "%s %d", j.name, history_next_run(&p, j.name)) < 0)
            title = NULL;
        history_model_name(running, model, sizeof model);
        SxJson *c = sx_json_new_object(), *ms = sx_json_new_array();
        sx_json_set(c, "title", sx_json_new_string(title ? title : j.name));
        sx_json_set(c, "model", sx_json_new_string(model));
        put_message(ms, "you", NULL, j.task);
        put_message(ms, "model", p.name, answer);
        for (int k = 0; k < n_pics; k++)
            put_message(ms, "picture", NULL, pics[k]);
        sx_json_set(c, "messages", ms);
        char *text = sx_json_write(c, 1);
        sx_json_free(c);
        free(title);
        char path[1300];
        snprintf(path, sizeof path, "%s/chats/%s", p.dir, file);
        if (text && text_write(path, text) == 0)
            snprintf(j.last_result, sizeof j.last_result, "%s", file);
        else
            snprintf(j.last_error, sizeof j.last_error, "%s", _("Couldn't save the answer"));
        free(text);
        if (j.post)
            post_result(&p, &j, answer, file, pics, n_pics);
        free(answer);
    } else {
        snprintf(j.last_error, sizeof j.last_error, "%.299s", err);
    }
    save_state(&p, &j);
    char title[300];
    snprintf(title, sizeof title, "%s: %s", p.name, j.name);
    if (*j.last_result) {               /* a click on it: the chat it wrote, in AIcoveSX */
        char what[300];
        snprintf(what, sizeof what, "%s/%s", p.id, j.last_result);
        notice_send_open(title, *j.last_error ? j.last_error : gist, what);
    } else {
        notice_send(title, *j.last_error ? j.last_error : gist);
    }
    if (j.when == WHEN_ONCE) {      /* done: it doesn't come again */
        j.paused = 1;
        job_save(&p, &j);
        jobs_cron_sync(NULL, 0);
    }
    int rc = *j.last_error ? 1 : 0;
    if (rc)
        fprintf(stderr, "aicovesx: %s/%s: %s\n", persona_id, job_id, j.last_error);
    job_free(&j);
    persona_free(&p);
    return rc;
}
