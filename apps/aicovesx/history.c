/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Saved chats. Each chat is a folder of its own in its persona's folder, chats/<when it began>/
 * (2026-12-01-184512/): its words in chat.json, written again after every message (a new file, then
 * renamed: never half written), so nothing is lost and there's no Save; what it made and what you
 * sent along in pictures/, what was read aloud in audio/. Trashed, the whole folder goes.
 *
 *   {
 *     "title": "…",                         a name you gave it (kept when the chat is written again)
 *     "model": "…",                         the model that answered a job's run (a note on top; kept)
 *     "tools": ["web", "pictures", "voice"], "thinking": "on", "length": "short", "style": "story",
 *     "mode": "Columnist"                   the persona's mode in this chat
 *                                           its own settings (none: as the persona has them)
 *     "story": [ { "text": "…", "covers": 36, "digest": "…", "edited": false, "made": "…" } … ]
 *                                           Story so far: every summary of the older messages
 *                                           (longchat.c), the newest last and in use unless
 *                                           "dropped"; the persona gets it instead of them
 *     "messages": [
 *       { "who": "you", "text": "…", "picture": "pictures/you-….png" },
 *       { "who": "model", "name": "Buddy", "text": "…", "thinking": "…", "made": { … } },
 *       { "who": "picture", "text": "pictures/….png", "made": { … } }
 *     ]
 *   }
 *
 * A message of yours with "answers": its other answers ("answer again" keeps them), each with what was written
 * on under it (see "an answer's versions" below). "messages" is the way shown now.
 *
 * "name" is only for reading (renamed later, the chat still loads). Notes (errors, hints) aren't
 * saved. "thinking" is shown only, never sent. "made" is what a message was made with (the switches,
 * the search, a picture's description, its sound and seed: chat_made), kept for you and AIcoveSX,
 * never sent to the model.
 *
 * The history window lists one persona's chats, newest first: date, title, first words; a click
 * opens the chat in the main window, ✎ (or right-click → Title…) names it, 🗑 (or right-click →
 * Delete) moves it into the trash. */
#define _GNU_SOURCE
#include "buf.h"
#include "history.h"
#include "chat.h"
#include "longchat.h"
#include "voice.h"
#include "../slynxsys/llama.h"
#include <X11/keysym.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TITLE_CHARS 40              /* the first words shown, at most */

static void chats_dir(const Persona *p, char *out, size_t n)
{
    snprintf(out, n, "%s/chats", p->dir);
}

/* an entry of chats/ that is a chat: its name ("<when>/chat.json"); 0 not one */
static int chat_entry(const char *dir, const char *entry, char *out, size_t n)
{
    char p[1500];
    if (entry[0] == '.')
        return 0;
    return snprintf(p, sizeof p, "%s/%s/chat.json", dir, entry) < (int) sizeof p && access(p, R_OK) == 0 &&
           sx_fitsn(out, n, "%s/chat.json", entry);
}

void history_chat_dir(const Persona *p, const char *file, char *out, size_t n)
{
    const char *slash = file ? strrchr(file, '/') : NULL;
    if (!file || !*file)
        *out = 0;
    else if (!slash)                    /* an old one, not moved: the persona's folder, as it was */
        snprintf(out, n, "%s", p->dir);
    else
        snprintf(out, n, "%s/chats/%.*s", p->dir, (int) (slash - file), file);
}

/* a chat's folder: its pictures, its sounds, chat.json */
int history_chat_data(const Persona *p, const char *file, int open)
{
    char dir[1300];
    history_chat_dir(p, file, dir, sizeof dir);
    if (!*dir || access(dir, F_OK) != 0)
        return 0;
    char *argv[] = { "millersx", dir, NULL };
    if (open)
        sx_spawn(argv, NULL);
    return 1;
}

void history_name_new(const Persona *p, char file[CHAT_FILE])
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32], dir[1300];
    strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &tm);
    snprintf(dir, sizeof dir, "%s/chats/%s", p->dir, stamp);
    for (int k = 2; access(dir, F_OK) == 0 && k < 100; k++) {      /* two in one second */
        strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &tm);
        snprintf(stamp + strlen(stamp), sizeof stamp - strlen(stamp), "-%d", k);
        snprintf(dir, sizeof dir, "%s/chats/%s", p->dir, stamp);
    }
    sx_mkdirs(dir, 0755);
    snprintf(file, CHAT_FILE, "%s/chat.json", stamp);
}

/* a chat's name as it is now: the same (job states keep theirs) */
void history_resolve(const Persona *p, const char *file, char *out, size_t n)
{
    (void) p;
    snprintf(out, n, "%s", file ? file : "");
}

/* ---- writing ---- */
static const char *const TOOL_NAMES[] = { "web", "pictures", "voice" };

void tools_text(int tools, char *out, size_t n)
{
    *out = 0;
    for (int i = 0; i < 3; i++)
        if (tools & (1 << i)) {
            size_t l = strlen(out);
            snprintf(out + l, n - l, "%s%s", l ? ", " : "", TOOL_NAMES[i]);
        }
}

int tools_parse(const char *text)
{
    int t = 0;
    for (int i = 0; i < 3; i++)
        if (strstr(text, TOOL_NAMES[i]))
            t |= 1 << i;
    return t;
}

/* a chat.json's top-level text ("title:", "model:" …: the key, its colon dropped), "" none */
static void head_of(const char *text, const char *key, char *out, size_t n)
{
    *out = 0;
    SxJson *j = text && *text ? sx_json_parse(text, (size_t) -1, NULL) : NULL;
    char k[32];
    snprintf(k, sizeof k, "%s", key);
    size_t kl = strlen(k);
    if (kl && k[kl - 1] == ':')
        k[kl - 1] = 0;
    const char *v = sx_json_str(sx_json_get(j, k));
    if (v) {
        snprintf(out, n, "%s", v);
        sx_trim(out);
    }
    sx_json_free(j);
}

/* an older job run's title: "Shout · /storage/models/x.gguf" (the model in it): its " · …" part */
static char *old_run_part(char *title)
{
    char *dot = strstr(title, " · ");
    if (!dot)
        return NULL;
    const char *m = dot + strlen(" · ");
    size_t ml = strlen(m);
    return *m == '/' || (ml > 5 && !strcasecmp(m + ml - 5, ".gguf")) ? dot : NULL;
}

/* a chat file's title ("title:"), "" none; an older job run's without its model's path */
static void title_of(const char *text, char *out, size_t n)
{
    head_of(text, "title:", out, n);
    char *dot = old_run_part(out);
    if (dot)
        *dot = 0;
}

void history_model_name(const char *model, char *out, size_t n)
{
    static Launcher l[64];
    int nl = llama_launchers_load(l, 64);
    const char *base = strrchr(model, '/') ? strrchr(model, '/') + 1 : model;
    for (int i = 0; i < nl; i++) {
        char full[1100];
        llama_file(l[i].model, full, sizeof full);
        const char *lb = strrchr(full, '/') ? strrchr(full, '/') + 1 : full;
        if (*l[i].name && (!strcmp(full, model) || !strcmp(lb, base))) {
            snprintf(out, n, "%s", l[i].name);
            return;
        }
    }
    snprintf(out, n, "%s", base);       /* no settings file for it: the file's name, without .gguf */
    size_t bl = strlen(out);
    if (bl > 5 && !strcasecmp(out + bl - 5, ".gguf"))
        out[bl - 5] = 0;
}

/* a job's runs, by their titles: "Shout 12" (its number), "Shout", or "Shout · model" (older ones) */
static int run_number(const char *title, const char *job)
{
    size_t jl = strlen(job);
    if (strncmp(title, job, jl))
        return -1;
    const char *r = title + jl;
    if (!*r || !strncmp(r, " · ", strlen(" · ")))
        return 0;
    if (*r != ' ' || !r[1])
        return -1;
    for (const char *d = r + 1; *d; d++)
        if (*d < '0' || *d > '9')
            return -1;
    return atoi(r + 1);
}

int history_next_run(const Persona *p, const char *job)
{
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/chats", p->dir);
    DIR *d = opendir(dir);
    int count = 0, most = 0;
    struct dirent *de;
    while (d && (de = readdir(d))) {
        char name[CHAT_FILE];
        if (!chat_entry(dir, de->d_name, name, sizeof name))
            continue;
        char path[1500], title[400];
        snprintf(path, sizeof path, "%s/%s", dir, name);
        char *text = file_text(path);
        head_of(text, "title:", title, sizeof title);
        free(text);
        int k = run_number(title, job);
        if (k >= 0)
            count++;
        if (k > most)
            most = k;
    }
    if (d)
        closedir(d);
    return (most > count ? most : count) + 1;
}

/* a title given to a chat that has no file yet: written with its first save (one per persona) */
static struct {
    char id[128], title[400];
} PENDING[16];

void history_pending_title(const char *persona_id, const char *title)
{
    int free_at = -1;
    for (int i = 0; i < 16; i++) {
        if (!strcmp(PENDING[i].id, persona_id)) {
            snprintf(PENDING[i].title, sizeof PENDING[i].title, "%s", title ? title : "");
            return;
        }
        if (!*PENDING[i].id && free_at < 0)
            free_at = i;
    }
    if (free_at >= 0 && title && *title) {
        snprintf(PENDING[free_at].id, sizeof PENDING[free_at].id, "%s", persona_id);
        snprintf(PENDING[free_at].title, sizeof PENDING[free_at].title, "%s", title);
    }
}

const char *history_pending(const char *persona_id)
{
    for (int i = 0; i < 16; i++)
        if (!strcmp(PENDING[i].id, persona_id))
            return PENDING[i].title;
    return "";
}

/* Story so far: the chat file's list (old), the chat's summary now as its newest: the same one (the
 * same messages covered) last, with its text as it is now; another one added; none any more:
 * the newest marked dropped */
static SxJson *story_now(const SxJson *old, SxWidget *chat)
{
    SxJson *list = sx_json_copy(sx_json_get(old, "story"));
    if (!sx_json_is(list, SX_JSON_ARRAY)) {
        sx_json_free(list);
        list = sx_json_new_array();
    }
    int covered, edited;
    const char *digest, *sum = chat_summary(chat, &covered, &digest, &edited);
    size_t n = sx_json_len(list);
    SxJson *last = n ? sx_json_at(list, n - 1) : NULL;
    int live = last && !sx_json_bool(sx_json_get(last, "dropped"), 0);
    if (!sum) {
        if (live)
            sx_json_set(last, "dropped", sx_json_new_bool(1));
        return list;
    }
    char when[40];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&now));
    SxJson *rest = sx_json_new_array(), *e = sx_json_new_object();
    for (size_t i = 0; i < n; i++) {    /* the same one: it's the newest again (another answer shown), never twice */
        SxJson *s = sx_json_at(list, i);
        const char *made = sx_json_str(sx_json_get(s, "made"));
        if (sx_json_int(sx_json_get(s, "covers"), -1) == covered &&
            !strcmp(sx_json_str_or(sx_json_get(s, "digest"), ""), digest ? digest : "") &&
            ((live && i == n - 1) || !strcmp(sx_json_str_or(sx_json_get(s, "text"), ""), sum)))
            snprintf(when, sizeof when, "%s", made ? made : "");
        else
            sx_json_push(rest, sx_json_copy(s));
    }
    sx_json_free(list);
    list = rest;
    sx_json_set(e, "text", sx_json_new_string(sum));
    sx_json_set(e, "covers", sx_json_new_int(covered));
    sx_json_set(e, "digest", sx_json_new_string(digest ? digest : ""));
    sx_json_set(e, "edited", sx_json_new_bool(edited));
    sx_json_set(e, "made", sx_json_new_string(when));
    sx_json_push(list, e);
    return list;
}

/* the older stories of a chat.json's list (all but the one in use) into the chat's box */
static void story_older_to(SxWidget *chat, const SxJson *list)
{
    size_t n = sx_json_len(list);
    SxJson *last = n ? sx_json_at(list, n - 1) : NULL;
    size_t older = last && !sx_json_bool(sx_json_get(last, "dropped"), 0) ? n - 1 : n;
    const char **t = older ? calloc(older, sizeof *t) : NULL;
    for (size_t i = 0; t && i < older; i++)
        t[i] = sx_json_str_or(sx_json_get(sx_json_at(list, i), "text"), "");
    chat_story_older(chat, t, t ? (int) older : 0);
    free(t);
}

/* the chat's messages from i on, as chat.json has them */
static SxJson *messages_json(const Persona *p, SxWidget *chat, int i)
{
    SxJson *ms = sx_json_new_array();
    for (; i < chat_count(chat); i++) {
        int who = chat_who(chat, i);
        const char *text = chat_text(chat, i);
        const char *pic = who == CHAT_YOU ? chat_picture(chat, i) : NULL;
        const char *think = who == CHAT_MODEL ? chat_think(chat, i) : "";
        if (who == CHAT_NOTE || who == CHAT_INFO || (!*text && !pic && !*think))    /* thinking alone is kept */
            continue;
        SxJson *m = sx_json_new_object();
        sx_json_set(m, "who", sx_json_new_string(who == CHAT_YOU ? "you" : who == CHAT_PICTURE ? "picture" : "model"));
        if (who == CHAT_MODEL)
            sx_json_set(m, "name", sx_json_new_string(p->name));
        sx_json_set(m, "text", sx_json_new_string(text));
        if (pic && *pic)
            sx_json_set(m, "picture", sx_json_new_string(pic));
        if (*think)
            sx_json_set(m, "thinking", sx_json_new_string(think));
        SxJson *made = *chat_made(chat, i) ? sx_json_parse(chat_made(chat, i), (size_t) -1, NULL) : NULL;
        if (made)
            sx_json_set(m, "made", made);
        SxJson *ans = who == CHAT_YOU && *chat_answers(chat, i) ? sx_json_parse(chat_answers(chat, i), (size_t) -1, NULL) : NULL;
        if (ans)                        /* its other answers, each with what came after it */
            sx_json_set(m, "answers", ans);
        sx_json_push(ms, m);
    }
    return ms;
}

int history_save(const Persona *p, char file[CHAT_FILE], SxWidget *chat, int tools)
{
    char was[1400];                     /* not written yet (its folder may be: a picture came first) */
    int fresh = !*file || (sx_fits(was, "%s/chats/%s", p->dir, file) && access(was, F_OK) != 0);
    SxJson *old = !fresh ? sx_json_read_file(was, NULL) : NULL;
    SxJson *d = sx_json_new_object();
    const char *title = fresh ? history_pending(p->id) : sx_json_str_or(sx_json_get(old, "title"), "");
    if (*title)                         /* a title it was given stays (a new one: named before its file) */
        sx_json_set(d, "title", sx_json_new_string(title));
    const char *model = sx_json_str_or(sx_json_get(old, "model"), "");
    if (*model)                         /* a job run's model stays with it */
        sx_json_set(d, "model", sx_json_new_string(model));
    if (tools & 7) {
        SxJson *t = sx_json_new_array();
        for (int i = 0; i < 3; i++)
            if (tools & (1 << i))
                sx_json_push(t, sx_json_new_string(TOOL_NAMES[i]));
        sx_json_set(d, "tools", t);
    }
    static const char *const LEN[] = { "", "short", "medium", "long" }, *const STY[] = { "", "factual", "creative", "story" };
    if (tools & CHAT_THINK_SET)
        sx_json_set(d, "thinking", sx_json_new_string(tools & CHAT_THINK_ON ? "on" : "off"));
    if (CHAT_LENGTH(tools))
        sx_json_set(d, "length", sx_json_new_string(LEN[CHAT_LENGTH(tools)]));
    if (CHAT_STYLE(tools))
        sx_json_set(d, "style", sx_json_new_string(STY[CHAT_STYLE(tools)]));
    if (*chat_mode(chat))
        sx_json_set(d, "mode", sx_json_new_string(chat_mode(chat)));
    SxJson *story = story_now(old, chat);
    story_older_to(chat, story);
    if (sx_json_len(story))
        sx_json_set(d, "story", story);
    else
        sx_json_free(story);
    sx_json_free(old);
    if (*chat_answers(chat, -1)) {      /* those of an answer before your first message */
        SxJson *o = sx_json_parse(chat_answers(chat, -1), (size_t) -1, NULL);
        if (o) {
            sx_json_set(o, "at", sx_json_new_string("start"));
            sx_json_set(d, "answers", o);
        }
    }
    SxJson *ms = messages_json(p, chat, 0);
    if (!sx_json_len(ms)) {             /* nothing said yet: no file */
        sx_json_free(ms);
        sx_json_free(d);
        return 0;
    }
    sx_json_set(d, "messages", ms);
    char *text = sx_json_write(d, 1);
    sx_json_free(d);
    if (!*file)                         /* a new chat: a folder named by when it began */
        history_name_new(p, file);
    char path[1300];
    snprintf(path, sizeof path, "%s/chats/%s", p->dir, file);
    int err = text ? text_write(path, text) : ENOMEM;
    free(text);
    if (fresh && !err)                  /* its title is in its file now */
        history_pending_title(p->id, "");
    return err;
}

int history_nothing_left(const Persona *p, char file[CHAT_FILE], SxWidget *chat, int deleted)
{
    for (int i = 0; i < chat_count(chat); i++)
        if (chat_who(chat, i) != CHAT_NOTE && chat_who(chat, i) != CHAT_INFO)
            return 0;
    char path[1300], title[400];
    if (!*file || *chat_answers(chat, -1) || !sx_fits(path, "%s/chats/%s", p->dir, file) || access(path, F_OK) != 0)
        return 0;
    SxJson *j = sx_json_read_file(path, NULL);
    size_t stories = sx_json_len(sx_json_get(j, "story"));
    sx_json_free(j);
    if (stories && !deleted)            /* your words only went back into the field: the chat stays as its file has it */
        return 0;
    if (stories) {                      /* a story belongs to it, perhaps yours: the whole chat can come back */
        if (history_trash(p, file) != 0)
            return 0;
        chat_summary_set(chat, NULL, 0, NULL, 0);
        chat_story_older(chat, NULL, 0);
        *file = 0;
        return 2;
    }
    history_title(p, file, title, sizeof title);
    history_pending_title(p->id, title);        /* a name it was given: for what is written next */
    unlink(path);
    *strrchr(path, '/') = 0;
    if (rmdir(path) == 0)               /* its pictures are still there: it keeps its folder */
        *file = 0;
    return 1;
}

/* ---- reading ---- */
/* each message of a chat.json: who (CHAT_YOU / CHAT_MODEL / CHAT_PICTURE), its text, an answer's
 * thinking, a picture of yours (malloc'd, NULL none; cb frees them), to cb */
static void each_of(const SxJson *ms, void (*cb)(int who, char *msg, char *think, char *pic, void *data), void *data)
{
    for (size_t i = 0; i < sx_json_len(ms); i++) {
        SxJson *m = sx_json_at(ms, i);
        const char *w = sx_json_str_or(sx_json_get(m, "who"), "");
        int who = !strcmp(w, "you") ? CHAT_YOU : !strcmp(w, "picture") ? CHAT_PICTURE : !strcmp(w, "model") ? CHAT_MODEL : -1;
        if (who < 0)
            continue;
        const char *t = sx_json_str(sx_json_get(m, "thinking")), *pic = sx_json_str(sx_json_get(m, "picture"));
        cb(who, strdup(sx_json_str_or(sx_json_get(m, "text"), "")), t && *t ? strdup(t) : NULL,
           pic && *pic ? strdup(pic) : NULL, data);
    }
}

static void each_json(const SxJson *j, void (*cb)(int who, char *msg, char *think, char *pic, void *data), void *data)
{
    each_of(sx_json_get(j, "messages"), cb, data);
}

static void each_message(const char *text, void (*cb)(int who, char *msg, char *think, char *pic, void *data),
                         void *data)
{
    SxJson *j = text && *text ? sx_json_parse(text, (size_t) -1, NULL) : NULL;
    each_json(j, cb, data);
    sx_json_free(j);
}

static void add_to_chat(int who, char *msg, char *think, char *pic, void *data)
{
    int i = chat_add(data, who, msg);
    if (think && *think)
        chat_think_set(data, i, think);
    if (pic && *pic)
        chat_set_picture(data, i, pic);
    free(msg);
    free(think);
    free(pic);
}

/* saved messages onto the end of the chat, with what each was made with */
static void messages_add(SxWidget *chat, const SxJson *ms)
{
    int first = chat_count(chat);
    each_of(ms, add_to_chat, chat);
    for (size_t i = 0, k = (size_t) first; i < sx_json_len(ms); i++) {
        SxJson *m = sx_json_at(ms, i);
        const char *w = sx_json_str_or(sx_json_get(m, "who"), "");
        if (strcmp(w, "you") && strcmp(w, "model") && strcmp(w, "picture"))
            continue;
        SxJson *made = sx_json_get(m, "made");
        if (made) {
            char *t = sx_json_write(made, 0);
            chat_made_set(chat, (int) k, t);
            free(t);
        }
        SxJson *ans = sx_json_get(m, "answers");
        if (ans && !strcmp(w, "you")) {
            char *t = sx_json_write(ans, 0);
            chat_answers_set(chat, (int) k, t);
            free(t);
        }
        k++;
    }
}

/* ---- an answer's versions ("answer again" keeps the answer before) ----
 * Kept with your message u (u -1: an answer before your first one), its "answers" in chat.json:
 *   {"others": [ [messages] … ], "shown": k}
 * Each is everything that came after your message: the answer, its pictures, and what was written on under it
 * (with its own versions in turn). The one in the chat stands at place k among them all. A long one has its
 * summary with it: {"messages": [ … ], "summary": { … }}. "was": which was shown before the new one, while
 * that is still to come. */
static SxJson *version_messages(SxJson *v)
{
    return sx_json_is(v, SX_JSON_ARRAY) ? v : sx_json_get(v, "messages");
}

/* what's in the chat after message u, as one of its versions; NULL nothing */
static SxJson *version_now(const Persona *p, SxWidget *chat, int u)
{
    SxJson *ms = messages_json(p, chat, u + 1);
    if (!sx_json_len(ms)) {
        sx_json_free(ms);
        return NULL;
    }
    int covered, edited;
    const char *digest, *sum = chat_summary(chat, &covered, &digest, &edited);
    if (!sum)
        return ms;
    SxJson *v = sx_json_new_object(), *s = sx_json_new_object();
    sx_json_set(s, "text", sx_json_new_string(sum));
    sx_json_set(s, "covers", sx_json_new_int(covered));
    sx_json_set(s, "digest", sx_json_new_string(digest ? digest : ""));
    sx_json_set(s, "edited", sx_json_new_bool(edited));
    sx_json_set(v, "messages", ms);
    sx_json_set(v, "summary", s);
    return v;
}

/* message u's versions in order, the one in the chat at its place *shown (put in there when it has come) */
static SxJson *versions_of(const Persona *p, SxWidget *chat, int u, int *shown, int *was)
{
    SxJson *a = *chat_answers(chat, u) ? sx_json_parse(chat_answers(chat, u), (size_t) -1, NULL) : NULL;
    SxJson *others = sx_json_get(a, "others"), *every = sx_json_new_array(), *now = version_now(p, chat, u);
    int n = (int) sx_json_len(others), k = (int) sx_json_int(sx_json_get(a, "shown"), n);
    *shown = k < 0 ? 0 : k > n ? n : k;
    if (was)
        *was = (int) sx_json_int(sx_json_get(a, "was"), n - 1);
    for (int i = 0; i <= n; i++) {
        if (i == *shown && now) {
            sx_json_push(every, now);
            now = NULL;
        }
        if (i < n)
            sx_json_push(every, sx_json_copy(sx_json_at(others, (size_t) i)));
    }
    sx_json_free(a);
    return every;
}

/* version k of them into the chat after message u, the others kept with it; k the number of them: none yet,
 * a new one comes (was: the one shown before) */
static void version_put(SxWidget *chat, int u, SxJson *every, int k, int was)
{
    for (int i = chat_count(chat) - 1; i > u; i--)
        chat_remove(chat, i);
    int covered = 0, edited, n = (int) sx_json_len(every);
    SxJson *v = k < n ? sx_json_at(every, (size_t) k) : NULL, *s = sx_json_is(v, SX_JSON_OBJECT) ? sx_json_get(v, "summary") : NULL;
    const char *digest, *sum = chat_summary(chat, &covered, &digest, &edited);
    if (s)                              /* its own summary; else the one there, when it ends before them all */
        chat_summary_set(chat, sx_json_str_or(sx_json_get(s, "text"), ""), (int) sx_json_int(sx_json_get(s, "covers"), 0),
                         sx_json_str_or(sx_json_get(s, "digest"), ""), sx_json_bool(sx_json_get(s, "edited"), 0));
    else if (sum && covered > lc_saved(chat))
        chat_summary_set(chat, NULL, 0, NULL, 0);
    if (v)
        messages_add(chat, version_messages(v));
    SxJson *others = sx_json_new_array(), *a = sx_json_new_object();
    for (int i = 0; i < n; i++)
        if (i != k)
            sx_json_push(others, sx_json_copy(sx_json_at(every, (size_t) i)));
    int left = (int) sx_json_len(others);
    sx_json_set(a, "shown", sx_json_new_int(k));
    if (k >= n && was >= 0)
        sx_json_set(a, "was", sx_json_new_int(was));
    sx_json_set(a, "others", others);
    char *t = left ? sx_json_write(a, 0) : NULL;
    chat_answers_set(chat, u, t);
    free(t);
    sx_json_free(a);
}

void history_answer_aside(const Persona *p, SxWidget *chat, int u)
{
    int shown;
    SxJson *every = versions_of(p, chat, u, &shown, NULL);
    version_put(chat, u, every, (int) sx_json_len(every), shown);      /* the new one comes last */
    sx_json_free(every);
}

int history_answer_show(const Persona *p, SxWidget *chat, int u, int step)
{
    int shown;
    SxJson *every = versions_of(p, chat, u, &shown, NULL);
    int k = shown + step, ok = k >= 0 && k < (int) sx_json_len(every);
    if (ok)
        version_put(chat, u, every, k, -1);
    sx_json_free(every);
    return ok;
}

int history_answer_drop(const Persona *p, SxWidget *chat, int u)
{
    int shown;
    SxJson *every = versions_of(p, chat, u, &shown, NULL), *left = sx_json_new_array();
    int n = (int) sx_json_len(every);
    for (int i = 0; i < n; i++)
        if (i != shown)
            sx_json_push(left, sx_json_copy(sx_json_at(every, (size_t) i)));
    if (n > 1)
        version_put(chat, u, left, shown < n - 1 ? shown : n - 2, -1);
    sx_json_free(every);
    sx_json_free(left);
    return n > 1;
}

int history_answer_back(SxWidget *chat)
{
    int shown, was, u = chat_question(chat, chat_count(chat));
    for (int i = u + 1; i < chat_count(chat); i++)
        if (chat_who(chat, i) == CHAT_MODEL || chat_who(chat, i) == CHAT_PICTURE)
            return 0;                   /* something came */
    SxJson *every = versions_of(NULL, chat, u, &shown, &was);
    int n = (int) sx_json_len(every);
    if (n)
        version_put(chat, u, every, was >= 0 && was < n ? was : n - 1, -1);
    sx_json_free(every);
    return n > 0;
}

int history_job_run(const Persona *p, const char *file)
{
    char path[1300];
    if (!file || !*file || !sx_fits(path, "%s/chats/%s", p->dir, file))
        return 0;
    char *text = file_text(path);
    if (!text)
        return 0;
    char model[300], raw[400];
    head_of(text, "model:", model, sizeof model);
    head_of(text, "title:", raw, sizeof raw);
    int job = *model || old_run_part(raw) != NULL;     /* a run's model, or an older run's title */
    free(text);
    return job;
}

int history_load(const Persona *p, const char *file, SxWidget *chat, int *tools)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/chats/%s", p->dir, file);
    errno = 0;
    SxJson *j = sx_json_read_file(path, NULL);
    if (!j)
        return errno ? errno : ENOENT;
    if (tools) {                        /* its own settings */
        *tools = 0;
        SxJson *t = sx_json_get(j, "tools");
        for (size_t i = 0; i < sx_json_len(t); i++)
            *tools |= tools_parse(sx_json_str_or(sx_json_at(t, i), ""));
        const char *th = sx_json_str(sx_json_get(j, "thinking"));
        if (th)
            *tools |= CHAT_THINK_SET | (!strcmp(th, "on") ? CHAT_THINK_ON : 0);
        const char *len = sx_json_str_or(sx_json_get(j, "length"), ""), *sty = sx_json_str_or(sx_json_get(j, "style"), "");
        *tools = CHAT_WITH_LENGTH(*tools, !strcmp(len, "short") ? 1 : !strcmp(len, "medium") ? 2 :
                                          !strcmp(len, "long") ? 3 : 0);
        *tools = CHAT_WITH_STYLE(*tools, !strcmp(sty, "factual") ? 1 : !strcmp(sty, "creative") ? 2 :
                                         !strcmp(sty, "story") ? 3 : 0);
    }
    chat_clear(chat);
    chat_mode_set(chat, sx_json_str_or(sx_json_get(j, "mode"), ""));
    char model[300], raw[400];
    snprintf(model, sizeof model, "%s", sx_json_str_or(sx_json_get(j, "model"), ""));
    snprintf(raw, sizeof raw, "%s", sx_json_str_or(sx_json_get(j, "title"), ""));
    char *old = old_run_part(raw);
    if (!*model && old)                 /* an older run: its model was in the title */
        history_model_name(old + strlen(" · "), model, sizeof model);
    if (*model) {
        char note[400];
        snprintf(note, sizeof note, _("Answered by %s"), model);
        chat_add(chat, CHAT_INFO, note);
    }
    messages_add(chat, sx_json_get(j, "messages"));
    SxJson *ans = sx_json_get(j, "answers");     /* before your first message; before 0.4.9: the last question's */
    if (ans) {
        char *t = sx_json_write(ans, 0);
        chat_answers_set(chat, !strcmp(sx_json_str_or(sx_json_get(ans, "at"), ""), "start") ? -1 :
                               chat_question(chat, chat_count(chat)), t);
        free(t);
    }
    SxJson *story = sx_json_get(j, "story");    /* Story so far: the newest, unless dropped */
    story_older_to(chat, story);
    size_t ns = sx_json_len(story);
    SxJson *last = ns ? sx_json_at(story, ns - 1) : NULL;
    if (last && !sx_json_bool(sx_json_get(last, "dropped"), 0))
        chat_summary_set(chat, sx_json_str_or(sx_json_get(last, "text"), ""),
                         (int) sx_json_int(sx_json_get(last, "covers"), 0),
                         sx_json_str_or(sx_json_get(last, "digest"), ""), sx_json_bool(sx_json_get(last, "edited"), 0));
    sx_json_free(j);
    history_answer_back(chat);          /* closed before the new answer came: the one before it */
    chat_to_end(chat);
    return 0;
}

/* the first words you said, short */
typedef struct {
    char title[TITLE_CHARS * 4 + 8];
} First;

static void first_words(int who, char *msg, char *think, char *pic, void *data)
{
    free(think);
    free(pic);
    First *f = data;
    if (who == CHAT_YOU && !*f->title) {
        size_t n = strcspn(msg, "\n"), k = 0;
        int chars = 0;
        while (k < n && chars < TITLE_CHARS) {          /* whole characters (UTF-8) */
            k++;
            while (k < n && ((unsigned char) msg[k] & 0xc0) == 0x80)
                k++;
            chars++;
        }
        snprintf(f->title, sizeof f->title, "%.*s%s", (int) k, msg, k < n ? "…" : "");
    }
    free(msg);
}

/* ---- a job's runs: its chats (titled "<job> · <model>", or older: its task as your message) ---- */
typedef struct {
    const char *task;
    int yours, match;
    char answer[200];
} RunCheck;

static void run_check(int who, char *msg, char *think, char *pic, void *data)
{
    RunCheck *r = data;
    free(think);
    free(pic);
    if (who == CHAT_YOU && !r->yours++) {
        char *a = strdup(msg ? msg : ""), *b = strdup(r->task ? r->task : "");
        if (a && b)
            r->match = !strcmp(sx_trim(a), sx_trim(b));
        free(a);
        free(b);
    } else if (who == CHAT_MODEL && !*r->answer) {
        size_t k = 0;                   /* its first words, on one line */
        for (const char *m = msg; m && *m && k < 120; m++)
            if (*m != '*')
                r->answer[k++] = *m == '\n' ? ' ' : *m;
        while (k && ((unsigned char) r->answer[k - 1] & 0xc0) == 0x80)
            k--;
        if (k && (unsigned char) r->answer[k - 1] >= 0xc0)
            k--;
        r->answer[k] = 0;
        if (msg && strlen(msg) > k)
            snprintf(r->answer + k, sizeof r->answer - k, "…");
    }
    free(msg);
}

static int name_cmp_desc(const void *a, const void *b)
{
    return strcmp(*(char *const *) b, *(char *const *) a);
}

int history_runs(const Persona *p, const char *job, const char *task, char (*files)[CHAT_FILE], char (*lines)[300],
                 int max)
{
    char dir[1200];
    chats_dir(p, dir, sizeof dir);
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    char **names = NULL;
    int nn = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        char name[CHAT_FILE];
        if (!chat_entry(dir, de->d_name, name, sizeof name))
            continue;
        if (nn == cap) {
            char **t = realloc(names, sizeof *t * (size_t) (cap = cap ? cap * 2 : 64));
            if (!t)
                break;
            names = t;
        }
        names[nn++] = strdup(name);
    }
    closedir(d);
    if (nn)
        qsort(names, (size_t) nn, sizeof *names, name_cmp_desc);
    int k = 0;
    for (int i = 0; i < nn; i++) {
        if (k < max && names[i]) {
            char path[1400], title[400];
            snprintf(path, sizeof path, "%s/%s", dir, names[i]);
            char *text = file_text(path);
            head_of(text, "title:", title, sizeof title);
            RunCheck r = { task, 0, 0, "" };
            if (text)
                each_message(text, run_check, &r);
            if (run_number(title, job) >= 0 || r.match) {
                snprintf(files[k], CHAT_FILE, "%s", names[i]);
                int y, mo, da, h = 0, mi = 0;
                char when[64] = "";
                if (sscanf(names[i], "%4d-%2d-%2d-%2d%2d", &y, &mo, &da, &h, &mi) == 5) {
                    struct tm tm = { .tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = da, .tm_hour = h, .tm_min = mi };
                    strftime(when, sizeof when, "%x %H:%M", &tm);
                }
                snprintf(lines[k], 300, "%s\t%s", *when ? when : names[i], *r.answer ? r.answer : "…");
                k++;
            }
            free(text);
        }
        free(names[i]);
    }
    free(names);
    return k;
}

/* ---- the window ---- */
typedef struct {
    char file[CHAT_FILE];
    char line[TITLE_CHARS * 4 + 480];
    char name[400], first[TITLE_CHARS * 4 + 8], date[64];
    int old_run, nth;                   /* "Shout · model": numbered in the list (nth) */
} Entry;

static struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *list, *empty;
    Persona p;                      /* a copy: id, dir, name (prompt and other not used) */
    Entry *e;
    int n;
    const char **lines;
    void (*chosen)(const char *id, const char *file);
    int menu_row;
} H;
static void (*DELETED)(const char *id, const char *file);     /* history_on_deleted */

static int newest_first(const void *a, const void *b)
{
    return strcmp(((const Entry *) b)->file, ((const Entry *) a)->file);
}

static void fill(void)
{
    free(H.e);
    free(H.lines);
    H.e = NULL;
    H.lines = NULL;
    H.n = 0;
    char dir[1200];
    chats_dir(&H.p, dir, sizeof dir);
    DIR *d = opendir(dir);
    struct dirent *de;
    int cap = 0;
    while (d && (de = readdir(d))) {
        char name[CHAT_FILE];
        if (!chat_entry(dir, de->d_name, name, sizeof name))
            continue;
        if (H.n == cap) {
            Entry *t = realloc(H.e, sizeof *t * (size_t) (cap = cap ? cap * 2 : 32));
            if (!t)
                break;
            H.e = t;
        }
        Entry *e = &H.e[H.n++];
        snprintf(e->file, sizeof e->file, "%s", name);
    }
    if (d)
        closedir(d);
    if (H.n)
        qsort(H.e, (size_t) H.n, sizeof *H.e, newest_first);
    H.lines = calloc((size_t) (H.n ? H.n : 1), sizeof *H.lines);
    for (int i = 0; i < H.n && H.lines; i++) {
        Entry *e = &H.e[i];
        /* the date from the name (2026-12-01-…), shown the way your language writes it */
        char date[64] = "";
        struct tm tm = { 0 };
        if (sscanf(e->file, "%4d-%2d-%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
            tm.tm_year -= 1900;
            tm.tm_mon -= 1;
            strftime(date, sizeof date, "%x", &tm);
        }
        First f = { "" };
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir, e->file);
        char *text = file_text(path);
        if (text)
            each_message(text, first_words, &f);
        char named[400] = "", raw[400];
        title_of(text, named, sizeof named);
        head_of(text, "title:", raw, sizeof raw);
        e->old_run = old_run_part(raw) != NULL;
        free(text);
        snprintf(e->name, sizeof e->name, "%s", named);
        snprintf(e->first, sizeof e->first, "%s", *f.title ? f.title : "…");
        snprintf(e->date, sizeof e->date, "%s", *date ? date : e->file);
    }
    /* older job runs (no number yet): numbered by date, the oldest 1, for the list only */
    for (int i = 0; i < H.n; i++)
        H.e[i].nth = 0;
    for (int i = H.n - 1; i >= 0; i--)  /* counted first, on the names as they are */
        if (H.e[i].old_run) {
            H.e[i].nth = 1;
            for (int k = H.n - 1; k > i; k--)
                H.e[i].nth += H.e[k].old_run && !strcmp(H.e[k].name, H.e[i].name);
        }
    for (int i = H.n - 1; i >= 0 && H.lines; i--) {
        Entry *e = &H.e[i];
        if (e->old_run) {
            int nth = e->nth;
            char numbered[400];
            snprintf(numbered, sizeof numbered, "%.380s %d", e->name, nth);
            snprintf(e->name, sizeof e->name, "%s", numbered);
        }
        snprintf(e->line, sizeof e->line, "%s\t%s\t%s", e->date, e->name, e->first);
        H.lines[i] = e->line;
    }
    sx_list_set_items(H.list, H.lines, H.n, -1);
    static const char *const ICONS[] = { "document-edit", "edit-delete" };
    const char *tips[] = { _("Title…"), _("Delete (into the trash)") };
    for (int i = 0; i < H.n; i++)
        sx_list_row_actions(H.list, i, ICONS, tips, 2);
    sx_widget_show(H.empty, H.n == 0);
}

static void picked(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
    if (i < 0 || i >= H.n || !H.chosen)
        return;
    char id[128], file[CHAT_FILE];
    snprintf(id, sizeof id, "%s", H.p.id);
    snprintf(file, sizeof file, "%s", H.e[i].file);
    void (*chosen)(const char *, const char *) = H.chosen;
    history_window_close();
    chosen(id, file);
}

int history_trash(const Persona *p, const char *file)
{
    const char *slash = file ? strchr(file, '/') : NULL;
    if (!file || !*file || file[0] == '.' || strstr(file, "..") || !slash || strcmp(slash, "/chat.json"))
        return -1;
    char path[1400], dir[1200];
    chats_dir(p, dir, sizeof dir);
    if (slash)                          /* its folder: its pictures and sounds go with it */
        snprintf(path, sizeof path, "%s/%.*s", dir, (int) (slash - file), file);
    else
        snprintf(path, sizeof path, "%s/%s", dir, file);
    return sx_trash(path);
}

void history_on_deleted(void (*cb)(const char *id, const char *file))
{
    DELETED = cb;
}

static void delete_row(int row)         /* into the trash, no question: it can come back from there */
{
    if (row < 0 || row >= H.n)
        return;
    char file[CHAT_FILE];
    snprintf(file, sizeof file, "%s", H.e[row].file);
    if (history_trash(&H.p, file) == 0 && DELETED)
        DELETED(H.p.id, file);
    fill();
    sx_window_relayout(H.win);
}

static void menu_delete(SxMenu *m, int item, void *d)
{
    (void) m;
    (void) item;
    (void) d;
    delete_row(H.menu_row);
}

/* a title into a chat's file: its "title:" line first (none: gone), the rest as it was; 0 done */
static int set_title(const char *path, const char *title)
{
    SxJson *old = sx_json_read_file(path, NULL);
    if (!old)
        return -1;
    SxJson *d = sx_json_new_object();   /* the title first, the rest as it was */
    if (*title)
        sx_json_set(d, "title", sx_json_new_string(title));
    for (size_t i = 0; i < sx_json_len(old); i++)
        if (strcmp(sx_json_key_at(old, i), "title"))
            sx_json_set(d, sx_json_key_at(old, i), sx_json_copy(sx_json_at(old, i)));
    sx_json_free(old);
    char *text = sx_json_write(d, 1);
    sx_json_free(d);
    int err = text ? text_write(path, text) : -1;
    free(text);
    return err ? -1 : 0;
}

void history_mode_renamed(const Persona *p, const char *from, const char *to)
{
    char dir[1200];
    chats_dir(p, dir, sizeof dir);
    DIR *d = opendir(dir);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        char name[CHAT_FILE], path[1500];
        if (!chat_entry(dir, de->d_name, name, sizeof name) || !sx_fits(path, "%s/%s", dir, name))
            continue;
        SxJson *j = sx_json_read_file(path, NULL);
        if (j && !strcmp(sx_json_str_or(sx_json_get(j, "mode"), ""), from)) {
            sx_json_set(j, "mode", sx_json_new_string(to));
            char *text = sx_json_write(j, 1);
            if (text)
                text_write(path, text);
            free(text);
        }
        sx_json_free(j);
    }
    if (d)
        closedir(d);
}

int history_set_title(const Persona *p, const char *file, const char *title)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/chats/%s", p->dir, file);
    return set_title(path, title ? title : "");
}

void history_title(const Persona *p, const char *file, char *out, size_t n)
{
    char path[1300];
    snprintf(path, sizeof path, "%s/chats/%s", p->dir, file);
    char *text = file_text(path);
    title_of(text, out, n);
    free(text);
}

static void title_answer(int button, const char *text, void *d)
{
    int row = (int) (intptr_t) d;
    if (button != 1 || !H.win || row < 0 || row >= H.n)
        return;
    char title[400], path[1400], dir[1200];
    snprintf(title, sizeof title, "%s", text ? text : "");
    for (char *c = title; *c; c++)
        if (*c == '\n' || *c == '\t')
            *c = ' ';
    sx_trim(title);
    chats_dir(&H.p, dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, H.e[row].file);
    set_title(path, title);
    fill();
}

static void ask_title(int row)
{
    if (row < 0 || row >= H.n)
        return;
    char path[1400], dir[1200], now[400] = "";
    chats_dir(&H.p, dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, H.e[row].file);
    char *text = file_text(path);
    title_of(text, now, sizeof now);
    free(text);
    static const char *const B[] = { N_("Cancel"), N_("Save") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    sx_ask_text(H.app, H.win, _("Title"), _("A title for this chat (empty: none):"), now, -1, b, 2, title_answer,
                (void *) (intptr_t) row);
}

static void menu_title(SxMenu *m, int item, void *d)
{
    (void) m;
    (void) item;
    (void) d;
    ask_title(H.menu_row);
}

static void menu_data(SxMenu *m, int item, void *d)
{
    (void) m;
    (void) item;
    (void) d;
    if (H.menu_row < H.n)
        history_chat_data(&H.p, H.e[H.menu_row].file, 1);
}

static void row_action(SxWidget *w, int row, int action, void *d)
{
    (void) w;
    (void) d;
    if (action == 1)
        delete_row(row);
    else
        ask_title(row);
}

static void menu_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void list_menu(SxWidget *w, int row, void *d)
{
    (void) w;
    (void) d;
    if (row < 0 || row >= H.n)
        return;
    H.menu_row = row;
    SxMenu *m = sx_menu_new(H.app);
    sx_menu_add(m, _("Title…"), menu_title, NULL);
    sx_menu_add(m, _("Data"), menu_data, NULL);
    sx_menu_add(m, _("Delete"), menu_delete, NULL);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) state;
    (void) d;
    if (ks == XK_Escape) {
        sx_window_close(w);
        return 1;
    }
    return 0;
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    if (!H.list)
        return;
    int p = sx_px(w->app, w->app->theme.padding > 0 ? w->app->theme.padding : 8), ew, eh;
    sx_widget_place(H.list, p, p, w->w - 2 * p, w->h - 2 * p);
    sx_widget_size(H.empty, &ew, &eh);
    sx_widget_place(H.empty, p, p, w->w - 2 * p, eh);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void destroyed(SxWindow *w, void *d)
{
    (void) w;
    (void) d;
    free(H.e);
    free(H.lines);
    H.e = NULL;
    H.lines = NULL;
    H.n = 0;
    H.win = NULL;
    H.list = H.empty = NULL;
}

void history_window_close(void)
{
    if (H.win)
        sx_window_close(H.win);
}

void history_window(SxApp *app, const Persona *p, void (*chosen)(const char *id, const char *file))
{
    if (H.win && !strcmp(H.p.id, p->id)) {      /* already open for it: read anew, to the front */
        fill();
        sx_window_present(H.win);
        return;
    }
    history_window_close();
    H.app = app;
    memset(&H.p, 0, sizeof H.p);
    snprintf(H.p.id, sizeof H.p.id, "%s", p->id);
    snprintf(H.p.dir, sizeof H.p.dir, "%s", p->dir);
    snprintf(H.p.name, sizeof H.p.name, "%s", p->name);
    H.chosen = chosen;
    char title[300];
    /* TRANSLATORS: the window with a persona's saved chats; its name */
    snprintf(title, sizeof title, _("Chats with %s"), p->name);
    H.list = NULL;
    H.win = sx_window_new(app, title, 760, 600, 300, 240, paint, layout, NULL);
    H.win->on_key = on_key;
    H.win->on_destroy = destroyed;
    static const char *const NONE[] = { "" };
    H.list = sx_list_new(H.win, NONE, 0, -1);
    sx_widget_on_change(H.list, picked, NULL);
    sx_list_on_menu(H.list, list_menu, NULL);
    sx_list_on_action(H.list, row_action, NULL);
    H.empty = sx_label_new(H.win, _("Empty"), SX_LABEL_DIM);
    fill();
    sx_window_relayout(H.win);
}
