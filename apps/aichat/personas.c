/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "dash.h"
#include "personas.h"
#include "llama.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define SERVER "http://127.0.0.1:8080"
#define MOST_TOKENS 1200

static int BUSY;
static pid_t RUN;                       /* the question under way */
static void (*DONE_CONTEXT)(int tokens);
static ChatPersona WHOSE;
static void (*DONE)(const ChatPersona *p, const char *answer, const char *why);
static void (*DONE_CODE)(const ChatPersona *p, const char *answer, int cut, const char *why);     /* NULL: a chat answer */

static FILE *open_in(const char *id, const char *file)
{
    char path[PATH_MAX];
    const char *home = getenv("HOME");
    snprintf(path, sizeof path, "%s/AIcoveSX/%s%s%s%s", home ? home : "", id ? "personas/" : "",
             id ? id : "", id ? "/" : "", file);
    return fopen(path, "re");
}

static int is_excluded(const char *id)
{
    const char *ex = sx_setting_get("aichat", "excluded-personas");
    if (!ex || !*ex)
        return 0;
    size_t len = strlen(id);
    for (const char *p = ex; *p;) {
        p += strspn(p, " ,\t;");
        size_t k = strcspn(p, " ,\t;");
        if (k == len && !strncasecmp(p, id, len))
            return 1;
        p += k;
    }
    return 0;
}

static int add_persona(ChatPersona *all, int n, const char *id, const char *user_name)
{
    if (n == MOST_PERSONAS || !*id || *id == '.' || strchr(id, '/') || strlen(id) >= sizeof all->id)
        return n;
    if (is_excluded(id))
        return n;
    for (int i = 0; i < n; i++)
        if (!strcmp(all[i].id, id))
            return n;
    FILE *f = open_in(id, "persona.txt");
    if (!f)
        return n;
    char line[400];
    snprintf(all[n].id, sizeof all[n].id, "%s", id);
    snprintf(all[n].name, sizeof all[n].name, "%.60s", id);
    while (fgets(line, sizeof line, f) && line[strspn(line, " \t\r\n")])
        if (!strncmp(line, "name:", 5)) {
            char *v = sx_trim(line + 5);
            if (*v && (!user_name || strcasecmp(v, user_name)))
                snprintf(all[n].name, sizeof all[n].name, "%.60s", v);
        }
    fclose(f);
    return n + 1;
}

static int all_there(ChatPersona *all, const char *user_name)
{
    int n = 0;
    char line[400], path[PATH_MAX];
    FILE *f = open_in(NULL, "order.txt");
    while (f && fgets(line, sizeof line, f))
        n = add_persona(all, n, sx_trim(line), user_name);
    if (f)
        fclose(f);
    const char *home = getenv("HOME");
    snprintf(path, sizeof path, "%s/AIcoveSX/personas", home ? home : "");
    struct dirent **e;
    int k = scandir(path, &e, NULL, alphasort);
    for (int i = 0; i < k; i++) {
        n = add_persona(all, n, e[i]->d_name, user_name);
        free(e[i]);
    }
    if (k >= 0)
        free(e);
    return n;
}

static size_t word_len(const char *s) { return strcspn(s, " -_\t"); }

/* what can follow an @: letters, digits, - and _, neither of these two at the end */
static size_t call_len(const char *s)
{
    size_t k = 0;
    while (isalnum((unsigned char) s[k]) || s[k] == '-' || s[k] == '_' || (s[k] & 0x80))
        k++;
    while (k && (s[k - 1] == '-' || s[k - 1] == '_'))
        k--;
    return k;
}

int persona_call_ok(const char *call)
{
    size_t k = call_len(call);
    return k && !call[k];
}

static const ChatPersona *who_is(const ChatPersona *all, int n, const char *s, size_t k)
{
    for (int i = 0; i < n; i++)
        if (strlen(all[i].id) == k && !strncasecmp(all[i].id, s, k))
            return &all[i];
    for (int i = 0; i < n; i++)
        if ((word_len(all[i].id) == k && !strncasecmp(all[i].id, s, k)) ||
            (word_len(all[i].name) == k && !strncasecmp(all[i].name, s, k)))
            return &all[i];
    for (int i = 0; i < n && k >= 4; i++)
        if (!strncasecmp(all[i].id, s, k))
            return &all[i];
    return NULL;
}

/* "@name@machine" is for that machine's only, "@name" for each one's. after: what follows the name */
static int for_here(const char *after, const char *here)
{
    size_t k = *after == '@' ? call_len(after + 1) : 0;
    return !k || (strlen(here) == k && !strncasecmp(after + 1, here, k));
}

/* the next @name in text: where the name starts, *k long; *at goes on behind it. NULL: none left */
static const char *next_call(const char *text, const char **at, size_t *k)
{
    for (const char *s = *at; (s = strchr(s, '@'));) {
        int inside = s > text && (isalnum((unsigned char) s[-1]) || strchr("._-", s[-1]));
        s++;
        if (inside || !(*k = call_len(s)))
            continue;
        *at = s + *k + (s[*k] == '@');  /* its machine isn't a name */
        return s;
    }
    return NULL;
}

int persona_among(const ChatPersona *all, int n, const char *name, size_t k)
{
    return who_is(all, n, name, k) != NULL;
}

int personas_elsewhere(const char *text, const char *here, int (*has)(const char *name, size_t k, const char *pc, size_t len))
{
    size_t k;
    for (const char *at = text, *s; (s = next_call(text, &at, &k));)
        if (!for_here(s + k, here) && has(s, k, s + k + 1, call_len(s + k + 1)))
            return 1;
    return 0;
}

int personas_called(const char *text, const char *user_name, const char *here, ChatPersona *out, int max)
{
    int n = 0, there = -1;
    ChatPersona *all = NULL;
    size_t k;
    for (const char *at = text, *s; n < max && (s = next_call(text, &at, &k));) {
        if (!for_here(s + k, here))
            continue;
        if (there < 0) {
            all = calloc(MOST_PERSONAS, sizeof *all);
            there = all ? all_there(all, user_name) : 0;
        }
        const ChatPersona *hit = who_is(all, there, s, k);
        int twice = 0;
        for (int i = 0; hit && i < n; i++)
            twice |= !strcmp(out[i].id, hit->id);
        if (hit && !twice)
            out[n++] = *hit;
    }
    free(all);
    return n;
}

int personas_list(const char *user_name, ChatPersona *out, int max)
{
    ChatPersona *all = calloc(MOST_PERSONAS, sizeof *all);
    int there = all ? all_there(all, user_name) : 0, n = 0;
    for (int i = 0; i < there && n < max; i++) {
        size_t k = call_len(all[i].id);
        if (!k || who_is(all, there, all[i].id, k) != &all[i])
            continue;                   /* a folder's name no @ can call */
        out[n] = all[i];
        out[n++].id[k] = 0;
    }
    free(all);
    return n;
}

const char *persona_words(const char *text)
{
    const char *s = text + strspn(text, " \t\r\n");
    int deep = 0, quoted = 0;
    if (*s != '{')
        return text;
    for (; *s; s++) {
        if (quoted) {
            if (*s == '\\' && s[1])
                s++;
            else if (*s == '"')
                quoted = 0;
        } else if (*s == '"')
            quoted = 1;
        else if (*s == '{')
            deep++;
        else if (*s == '}' && !--deep) {
            s++;
            s += strspn(s, " \t\r\n");
            return *s ? s : text;
        }
    }
    return text;
}

/* behind each persona's own prompt */
#define IN_THE_ROOM \
    "\n\nYou are in a chat room with other people. Write one message, only your own words, without a time or a name in front.\n" \
    "You can send a picture. When somebody asks for one, write a line of its own that starts with \"picture:\", followed by " \
    "what the picture shows, in English. Name yourself in that line if you are in the picture.\n"

static char *prompt_read(const char *id, SxJson *req)
{
    static const char *const KEYS[] = { "temperature", "top_p", "top_k", "min_p", "repeat_penalty", "dry_multiplier",
                                        "xtc_probability", "xtc_threshold" };
    FILE *f = open_in(id, "persona.txt");
    char *line = NULL, *out = NULL;
    size_t cap = 0, n = 0;
    int head = 1;
    FILE *o = f ? open_memstream(&out, &n) : NULL;
    while (o && getline(&line, &cap, f) >= 0) {
        if (!head) {
            fputs(line, o);
            continue;
        }
        if (!line[strspn(line, " \t\r\n")]) {
            head = 0;
            continue;
        }
        char *v = strchr(line, ':');
        if (!v)
            continue;
        *v++ = 0;
        for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++)
            if (!strcmp(line, KEYS[i])) {
                char *end;
                double d = strtod(v, &end);
                if (end != v)
                    sx_json_set(req, KEYS[i], sx_json_new_double(d));
            }
    }
    if (o) {
        fputs(IN_THE_ROOM, o);
        fclose(o);
    }
    if (f)
        fclose(f);
    free(line);
    return out;
}

void persona_picture(const ChatPersona *p, char *lora, size_t ln, char *trigger, size_t tn,
                     char *looks, size_t kn)
{
    FILE *f = open_in(p->id, "persona.txt");
    char line[1200];
    const char *home = getenv("HOME");
    while (f && fgets(line, sizeof line, f) && line[strspn(line, " \t\r\n")])
        if (!strncmp(line, "looks-like:", 11))
            snprintf(looks, kn, "%s", sx_trim(line + 11));
        else if (!strncmp(line, "lora:", 5)) {
            char *v = sx_trim(line + 5), *t = v + strcspn(v, " \t");
            if (*t)
                *t++ = 0;
            snprintf(trigger, tn, "%s", sx_trim(t));
            if (*v == '/')
                snprintf(lora, ln, "%s", v);
            else if (*v)
                snprintf(lora, ln, "%s/AIcoveSX/personas/%s/loras/%s", home ? home : "", p->id, v);
            if (access(lora, R_OK))
                *lora = *trigger = 0;
        }
    if (f)
        fclose(f);
}

static void to_full_sentence(char *s)
{
    for (size_t i = strlen(s); i-- > 0;) {
        if (!strchr(".!?", s[i]))
            continue;
        size_t e = i + 1 + strspn(s + i + 1, "\"'*)!?");
        if (!strncmp(s + e, "”", 3))
            e += 3;
        if (!s[e] || s[e] == ' ' || s[e] == '\n') {
            s[e] = 0;
            return;
        }
    }
}

static const char *why_not(int code)
{
    return code == 7 ? "No chat model is running."
         : code == 22 ? "The chat model refused the request."
         : code == 28 ? "No answer in time."
         : code == 52 || code == 56 || code == 18 ? "The chat model stopped mid-answer."
         : "The chat model cannot be reached.";
}

static char *without_head(char *s)
{
    for (;;) {
        s += strspn(s, " \t\r\n");
        int k = 0;
        if (sscanf(s, "[%*2d:%*2d]%n", &k) != 0 || !k)
            return s;
        size_t line = strcspn(s, "\n");
        char *c = memmem(s, line, ": ", 2), *at = memchr(s, '@', line);
        if (!c || !at || at > c || c - s > 110)
            return s;
        s = c + 2;
    }
}

static void answered(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) d;
    BUSY = 0;
    if (!code)
        llama_used();
    SxJson *j = code == 0 && out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    SxJson *one = sx_json_at(sx_json_get(j, "choices"), 0);
    const char *t = sx_json_str(sx_json_get(sx_json_get(one, "message"), "content"));
    const char *after = t ? strstr(t, "</think>") : NULL;
    if (DONE_CODE) {
        void (*done)(const ChatPersona *, const char *, int, const char *) = DONE_CODE;
        const char *all = after ? after + 8 : t;
        DONE_CODE = NULL;
        int cut = !strcmp(sx_json_str_or(sx_json_get(one, "finish_reason"), ""), "length");
        if (all && all[strspn(all, " \t\r\n")])
            done(&WHOSE, all, cut, NULL);
        else
            done(&WHOSE, NULL, cut, code ? why_not(code) : "The chat model gave no answer.");
        sx_json_free(j);
        return;
    }
    char *say = dashes_all(after ? after + 8 : t);     /* no long dashes */
    if (say && !strcmp(sx_json_str_or(sx_json_get(one, "finish_reason"), ""), "length"))
        to_full_sentence(say);
    if (say)
        sx_trim(say);
    char *words = say ? without_head(say) : NULL;
    if (words && *words)
        DONE(&WHOSE, words, NULL);
    else
        DONE(&WHOSE, NULL, code ? why_not(code) : "The chat model gave no answer.");
    free(say);
    sx_json_free(j);
}

int persona_asked(void) { return BUSY; }

/* the model started when none runs: the one chosen for AIchatSX, else the default (AI → Defaults), else the first.
 * Only one that is here, on this machine: the server asked is this machine's */
static void wake_model(char *out, size_t n)
{
    *out = 0;
    static Launcher l[64];
    int nl = llama_launchers_load(l, 64);
    static const char *const FROM[][2] = { { "aichat", "model" }, { "ai", "chat-model" } };
    for (int k = 0; k < 2 && !*out; k++) {
        const char *v = sx_setting_get(FROM[k][0], FROM[k][1]);
        for (int i = 0; v && *v && !*out && i < nl; i++)
            if (!*l[i].host && !strcmp(l[i].id, v))
                snprintf(out, n, "%.95s", l[i].id);
    }
    for (int i = 0; !*out && i < nl; i++)
        if (!*l[i].host)
            snprintf(out, n, "%.95s", l[i].id);
}

/* the model woken when none runs, then curl to it: path on the server, body NULL for a GET */
static int to_server(SxApp *app, const char *path, char *body, const char *seconds, SxRunDone done)
{
    char url[300], health[300], wake[128];
    const char *server = getenv("AICHATSX_MODEL");
    snprintf(url, sizeof url, "%s%s", server && *server ? server : SERVER, path);
    snprintf(health, sizeof health, "%s/health", server && *server ? server : SERVER);
    wake_model(wake, sizeof wake);
    char *argv[] = { "sh", "-c",
                     "up() { curl -sf --max-time 2 -o /dev/null \"$1\" </dev/null; }\n"
                     "if ! up \"$1\" && [ -n \"$2\" ]; then\n"
                     "    curl -s --max-time 2 -o /dev/null \"$1\" </dev/null || slynxsys --ai start \"$2\" </dev/null >/dev/null 2>&1\n"
                     "    i=0; while [ $i -lt 90 ] && ! up \"$1\"; do i=$((i+1)); sleep 1; done\n"
                     "fi\n"
                     "[ -n \"$5\" ] || exec curl -sf --max-time 5 \"$3\" </dev/null\n"
                     "exec curl -sf --max-time \"$4\" -H 'Content-Type: application/json' --data-binary @- \"$3\"",
                     "ask", health, wake, url, (char *) seconds, body ? "post" : "", NULL };
    llama_used();
    RUN = sx_run_async(app, argv, body, NULL, SX_RUN_QUIET, done, NULL);
    return BUSY = RUN > 0;
}

static void context_known(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) d;
    BUSY = 0;
    SxJson *j = code == 0 && out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    long n = sx_json_int(sx_json_get(sx_json_get(j, "default_generation_settings"), "n_ctx"), 0);
    sx_json_free(j);
    DONE_CONTEXT(n > 0 && n < 100000000 ? (int) n : 0);
}

int persona_context(SxApp *app, void (*done)(int tokens))
{
    if (BUSY)
        return 0;
    DONE_CONTEXT = done;
    return to_server(app, "/props", NULL, "5", context_known);
}

void persona_stop(int all)
{
    if (BUSY && (DONE_CODE || all) && RUN > 0)
        kill(-RUN, SIGTERM);
}

size_t persona_prompt_size(const ChatPersona *p)
{
    SxJson *aside = sx_json_new_object();
    char *t = prompt_read(p->id, aside);
    size_t n = t ? strlen(t) : 0;
    free(t);
    sx_json_free(aside);
    return n;
}

static int ask(SxApp *app, const ChatPersona *p, const char *rules, const char *chat, int tokens)
{
    WHOSE = *p;
    SxJson *req = sx_json_new_object(), *msgs = sx_json_new_array(), *kw = sx_json_new_object();
    char *prompt = prompt_read(p->id, req);
    if (prompt && rules) {
        char *both = NULL;
        if (asprintf(&both, "%s\n\n%s", prompt, rules) < 0)
            both = NULL;
        free(prompt);
        prompt = both;
    }
    const char *const role[] = { "system", "user" }, *const text[] = { prompt ? prompt : "", chat };
    for (int i = 0; i < 2; i++) {
        SxJson *m = sx_json_new_object();
        sx_json_set(m, "role", sx_json_new_string(role[i]));
        sx_json_set(m, "content", sx_json_new_string(text[i]));
        sx_json_push(msgs, m);
    }
    sx_json_set(req, "messages", msgs);
    sx_json_set(req, "max_tokens", sx_json_new_int(tokens));
    sx_json_set(kw, "enable_thinking", sx_json_new_bool(0));
    sx_json_set(req, "chat_template_kwargs", kw);
    char *body = sx_json_write(req, 0);
    int ok = body && prompt && to_server(app, "/v1/chat/completions", body, rules ? "3600" : "300", answered);   /* a long file on the processor takes its time */
    free(prompt);
    free(body);
    sx_json_free(req);
    return ok;
}

#define NOT_ASKED "persona.txt or curl is missing."

int persona_ask(SxApp *app, const ChatPersona *p, const char *chat,
                void (*done)(const ChatPersona *p, const char *answer, const char *why))
{
    if (BUSY)
        return 0;
    DONE = done;
    DONE_CODE = NULL;
    if (!ask(app, p, NULL, chat, MOST_TOKENS))
        done(&WHOSE, NULL, NOT_ASKED);
    return 1;
}

int persona_ask_code(SxApp *app, const ChatPersona *p, const char *rules, const char *user, int tokens,
                     void (*done)(const ChatPersona *p, const char *answer, int cut, const char *why))
{
    if (BUSY)
        return 0;
    DONE_CODE = done;
    if (!ask(app, p, rules, user, tokens)) {
        DONE_CODE = NULL;
        done(&WHOSE, NULL, 0, NOT_ASKED);
    }
    return 1;
}
