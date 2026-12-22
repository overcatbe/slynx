/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Other machines' models and AI helpers, as AIcove did it (its launchers.py, server.py).
 *
 * The other machine runs slynx too (or AIcove, which answers the same: aicove --ai …) and answers over ssh:
 *   slynxsys --ai info          what it has: its models (with eyes or not) and AI helpers (pictures,
 *                               voice, search): names, there or not, the port each uses (JSON)
 *   slynxsys --ai start <id>    starts one the slynxsys way (127.0.0.1 there); --keep: no idle stop but $SLYNX_IDLE's
 *   slynxsys --ai used <id>     it's in use: its idle time begins anew
 *                               there (the asking machine stops it when it isn't used any more)
 *   slynxsys --ai stop <id>
 *
 * Here: the machines are in ~/.config/slynx/ai "machines" (box, laptop, …: names from ~/.ssh/config, never
 * addresses: they move). What each said is kept in ~/.cache/slynx/remote/<host>.json and shown beside
 * the local ones; it's asked again when a list is opened. ssh only with keys or the agent
 * (BatchMode): never a password question; a machine that doesn't answer in 5 s is "unavailable".
 * Started: there, then a tunnel here (ssh -N -L) on the same port a local one would use, so a
 * program here can't tell the difference; whatever ran here on that port is stopped first. The
 * tunnel's pid, machine and name in ~/.cache/slynx/remote/tunnel-<port>; a watcher beside it stops
 * both (there and here) when nobody used it for the idle minutes (llama.c's idle stop). */
#define _GNU_SOURCE
#include "remote.h"
#include "llama.h"
#include "tools.h"
#include "slynx.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdint.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* How long a server started there waits without a use before it stops by itself: our own idle minutes and a few more.
 * We stop it (watch_tunnel); this is for when this machine is off or gone. 0: never */
#define IDLE_ENV "SLYNX_IDLE"
/* What a stop asks: "busy" not in the middle of somebody's work, "idle" and not when another machine used it lately
 * either; none: at once (Stop pressed). An older slynx there always stops */
#define STOP_ENV "SLYNX_STOP"
/* how many of the connections to it are the asking machine's own (its own answer may be cut off by its own choice) */
#define OWN_ENV "SLYNX_OWN"
#define BUSY_EXIT 75                    /* "ask again later" (sysexits' EX_TEMPFAIL) */
#define IDLE_MORE 3

/* ---- which kind a tool is (its id: tools.c's tool_kind), as another machine sees it ---- */
static int remote_kind(const char *id)
{
    switch (tool_kind(id)) {
    case TOOL_KIND_PICTURES: return RK_PICTURES;
    case TOOL_KIND_VOICE: return RK_VOICE;
    case TOOL_KIND_LISTEN: return RK_LISTEN;
    case TOOL_KIND_SEARCH: return RK_SEARCH;
    default: return -1;
    }
}

static const char *const KIND_NAMES[RK_KINDS] = { "model", "pictures", "voice", "search", "listen" };

static int port_of(const char *address)
{
    const char *c = strrchr(address, ':');
    return c && isdigit((unsigned char) c[1]) ? atoi(c + 1) : 0;
}

/* ---- the machine asked ---- */
char *remote_info_json(void)
{
    SxJson *all = sx_json_new_object(), *items = sx_json_new_array();
    static Launcher l[64];
    int nl = llama_launchers_load(l, 64);
    for (int i = 0; i < nl; i++) {
        if (*l[i].host)             /* another machine's again: not ours to offer */
            continue;
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "id", sx_json_new_string(l[i].id));
        sx_json_set(o, "name", sx_json_new_string(l[i].name));
        sx_json_set(o, "kind", sx_json_new_string("model"));
        sx_json_set(o, "eyes", sx_json_new_bool(*l[i].eyes != 0));
        sx_json_set(o, "present", sx_json_new_bool(l[i].present));
        sx_json_set(o, "port", sx_json_new_int(LLAMA_PORT));
        sx_json_push(items, o);
    }
    static Tool t[TOOL_MAX];
    int nt = tools_load(t, TOOL_MAX);
    for (int i = 0; i < nt; i++) {
        int k = remote_kind(t[i].id), port = port_of(t[i].address);
        if (k < 0 || !port)
            continue;
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "id", sx_json_new_string(t[i].id));
        sx_json_set(o, "name", sx_json_new_string(t[i].title));
        sx_json_set(o, "kind", sx_json_new_string(KIND_NAMES[k]));
        sx_json_set(o, "eyes", sx_json_new_bool(0));
        sx_json_set(o, "present", sx_json_new_bool(*t[i].start != 0));
        sx_json_set(o, "port", sx_json_new_int(port));
        sx_json_push(items, o);
    }
    sx_json_set(all, "items", items);
    char lp[1024];                      /* where its LoRAs are: the asking machine puts a persona's there */
    tools_loras_dir(lp, sizeof lp);
    sx_json_set(all, "loras", sx_json_new_string(lp));
    /* what keeps its models from running, in words the asking machine shows as they are */
    SxJson *problems = sx_json_new_array();
    char p[1024], line[1300];
    llama_server_path(p, sizeof p);
    if (!*p)
        sx_json_push(problems, sx_json_new_string("llama-server isn't found there (slynxsys → AI → Chat there)"));
    llama_models_dir(p, sizeof p);
    struct stat st;
    if (nl && (stat(p, &st) != 0 || !S_ISDIR(st.st_mode))) {
        snprintf(line, sizeof line, "its models folder %s isn't there (slynxsys → AI → Chat there)", p);
        sx_json_push(problems, sx_json_new_string(line));
    }
    sx_json_set(all, "problems", problems);
    char *text = sx_json_write(all, 0);
    sx_json_free(all);
    return text;
}

static int find_launcher(const char *id, Launcher *out)
{
    static Launcher l[64];
    int nl = llama_launchers_load(l, 64);
    for (int i = 0; i < nl; i++)
        if (!strcmp(l[i].id, id) && !*l[i].host) {
            *out = l[i];
            return 1;
        }
    return 0;
}

int remote_local_start(const char *id, int idle, char *msg, int len)
{
    /* for another machine (no idle stop of ours): that one stops it, and says how long to wait for it should it be
     * gone (remote_start; an older one doesn't: 0) */
    const char *e = idle ? NULL : getenv(IDLE_ENV);
    int alone = e ? atoi(e) : 0;
    Launcher l;
    if (find_launcher(id, &l)) {
        char runs[1100], file[1100];
        if (llama_running(runs, sizeof runs)) {     /* one at a time: the one that runs goes first */
            llama_file(l.model, file, sizeof file);
            int ending = llama_ending();        /* told to stop a moment ago: it isn't the one wanted, it's waited for */
            if (*l.model && !strcmp(runs, file) && !ending) {
                snprintf(msg, (size_t) len, "%s runs.", l.name);    /* (or it's still loading) */
                llama_used();           /* wanted again: its idle stop counts from here */
                return 1;
            }
            if (!ending && port_in_use(LLAMA_PORT)) {     /* in the middle of somebody's answer */
                snprintf(msg, (size_t) len, "The model that runs is in the middle of an answer.");
                return -1;
            }
            if (!llama_stop_wait(msg, len) && !llama_stop_wait(msg, len))   /* (told twice, llama-server ends at once) */
                return 0;                       /* it doesn't end: said so, not a second one beside it */
        }
        llama_idle_watch = idle || alone > 0;
        llama_idle_for = alone;
        llama_used();
        return llama_start(&l, msg, len);
    }
    static Tool t[TOOL_MAX];
    int nt = tools_load(t, TOOL_MAX);
    for (int i = 0; i < nt; i++)
        if (!strcmp(t[i].id, id)) {
            if (tool_state(&t[i]) >= TOOL_STARTING) {
                snprintf(msg, (size_t) len, "%s runs.", t[i].title);
                tool_used(&t[i]);
                return 1;
            }
            tool_idle_watch = idle || alone > 0;
            tool_idle_for = alone;
            tool_busy_ask = 1;
            int ok = tool_start(t, nt, &t[i], msg, len);
            return ok ? 1 : tool_was_busy ? -1 : 0;
        }
    snprintf(msg, (size_t) len, "No %s here.", id);
    return 0;
}

int remote_local_used(const char *id)
{
    Launcher l;
    if (find_launcher(id, &l)) {
        llama_used();
        return 1;
    }
    static Tool t[TOOL_MAX];
    int nt = tools_load(t, TOOL_MAX);
    for (int i = 0; i < nt; i++)
        if (!strcmp(t[i].id, id)) {
            tool_used(&t[i]);
            return 1;
        }
    return 0;
}

static void used_file(int port, char *out, size_t n);
/* somebody else needs it: in the middle of their work, or (idle) they used it lately. The machine that asks says it's
 * in use up to two and a half minutes late (watch_tunnel): that much isn't somebody else's */
static int needed(int port, const char *stamp)
{
    const char *how = getenv(STOP_ENV), *e = getenv(IDLE_ENV), *own = getenv(OWN_ENV);
    if (!how || !*how)
        return 0;
    if (port_in_use(port) > (own ? atoi(own) : 0))
        return 1;
    struct stat st;
    int m = (e ? atoi(e) : 0) - IDLE_MORE;
    return !strcmp(how, "idle") && m > 0 && stat(stamp, &st) == 0 && time(NULL) - st.st_mtime < m * 60 - 180;
}

int remote_local_stop(const char *id, char *msg, int len)
{
    Launcher l;
    char stamp[1300];
    static Tool t[TOOL_MAX];
    if (find_launcher(id, &l)) {
        used_file(LLAMA_PORT, stamp, sizeof stamp);
        if (needed(LLAMA_PORT, stamp)) {
            snprintf(msg, (size_t) len, "%s is in use.", l.name);
            return -1;
        }
        return llama_stop(msg, len);    /* not waited for (a window waits for our answer): a start does that (llama_ending) */
    }
    int nt = tools_load(t, TOOL_MAX);
    for (int i = 0; i < nt; i++)
        if (!strcmp(t[i].id, id)) {
            tool_used_file(&t[i], stamp, sizeof stamp);
            if (needed(port_of(t[i].address), stamp)) {
                snprintf(msg, (size_t) len, "%s is in use.", t[i].title);
                return -1;
            }
            return tool_stop(&t[i], msg, len);
        }
    snprintf(msg, (size_t) len, "No %s here.", id);
    return 0;
}

/* ---- the asking machine ---- */
static void remote_dir(char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (c && *c == '/')
        snprintf(out, n, "%s/slynx/remote", c);
    else
        snprintf(out, n, "%s/.cache/slynx/remote", home ? home : "");
}

/* the names in ai "machines", as they stand there */
static int machines_named(char (*hosts)[64], int max)
{
    const char *v = sx_setting_get("ai", "machines");
    char list[512];
    snprintf(list, sizeof list, "%s", v ? v : "");
    int n = 0;
    for (char *save = NULL, *h = strtok_r(list, ", ", &save); h && n < max; h = strtok_r(NULL, ", ", &save)) {
        int ok = 1;                 /* a plain name: letters, digits, . - _ */
        for (const char *c = h; *c && ok; c++)
            ok = isalnum((unsigned char) *c) || strchr(".-_", *c);
        if (ok && *h)
            snprintf(hosts[n++], 64, "%s", h);
    }
    return n;
}

/* this computer by an address: localhost, 127.…, ::1, its own name (whole or up to the dot) */
static int own_address(const char *a)
{
    char me[256] = "";
    struct in_addr v4;
    if (!strcasecmp(a, "localhost") || !strcasecmp(a, "localhost.localdomain") || !strcmp(a, "::1"))
        return 1;
    if (inet_pton(AF_INET, a, &v4) == 1)
        return ntohl(v4.s_addr) >> 24 == 127;
    if (gethostname(me, sizeof me - 1) != 0 || !*me)
        return 0;
    size_t dot = strcspn(me, ".");
    return !strcasecmp(a, me) || (strlen(a) == dot && !strncasecmp(a, me, dot));
}

static int is_here(const char *host, const SshHost *h, int n)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(h[i].name, host))
            return !h[i].elsewhere && own_address(*h[i].address ? h[i].address : host);
    return own_address(host);
}

#define SSH_HOSTS 64
int remote_is_here(const char *host)
{
    SshHost h[SSH_HOSTS];
    return is_here(host, h, remote_ssh_hosts(h, SSH_HOSTS));
}

/* this computer isn't one of them, also when it's named there: through ssh to itself its servers would
 * count as another machine's (not busy while they paint: a model that starts would stop them) */
int remote_machines(char (*hosts)[64], int max)
{
    int n = machines_named(hosts, max), k = 0;
    if (!n)
        return 0;
    SshHost h[SSH_HOSTS];
    int nh = remote_ssh_hosts(h, SSH_HOSTS);
    for (int i = 0; i < n; i++)
        if (!is_here(hosts[i], h, nh)) {
            if (k != i)
                memcpy(hosts[k], hosts[i], sizeof hosts[k]);
            k++;
        }
    return k;
}

/* ssh to host running a slynxsys command there; its output into *out; the exit code (255: ssh
 * itself failed) */
static int OWN;                         /* our own connections to what is asked about (OWN_ENV) */

static void there_line(const char *cmd, const char *how, char *out, size_t n)
{
    int m = llama_idle_minutes();       /* in the environment: an older slynx (or AIcove) there doesn't mind it */
    snprintf(out, n, "export " IDLE_ENV "=%d " OWN_ENV "=%d " STOP_ENV "=%s; PATH=/usr/local/bin:/usr/bin:/bin:$PATH; if command -v slynxsys >/dev/null 2>&1; "
                     "then slynxsys --ai %s; else aicove --ai %s; fi", m > 0 ? m + IDLE_MORE : 0, OWN, how, cmd, cmd);
}

static int over_ssh(const char *host, const char *cmd, const char *how, char **out)
{
    char remote[900];
    there_line(cmd, how, remote, sizeof remote);
    char *argv[] = { "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", (char *) host, remote, NULL };
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, out);
}

static int parse_items(const char *host, const char *json, RemoteItem *items, int max)
{
    SxJson *j = sx_json_parse(json, (size_t) -1, NULL), *arr = sx_json_get(j, "items");
    int n = 0;
    for (int i = 0; i < (int) sx_json_len(arr) && n < max; i++) {
        SxJson *o = sx_json_at(arr, i);
        const char *id = sx_json_str(sx_json_get(o, "id")), *name = sx_json_str(sx_json_get(o, "name")),
                   *kind = sx_json_str(sx_json_get(o, "kind"));
        if (!id || !kind)
            continue;
        RemoteItem *it = &items[n];
        memset(it, 0, sizeof *it);
        snprintf(it->host, sizeof it->host, "%s", host);
        snprintf(it->id, sizeof it->id, "%s", id);
        snprintf(it->name, sizeof it->name, "%s", name ? name : id);
        it->kind = -1;
        for (int k = 0; k < RK_KINDS; k++)
            if (!strcmp(kind, KIND_NAMES[k]))
                it->kind = k;
        if (it->kind < 0)
            continue;
        it->eyes = sx_json_bool(sx_json_get(o, "eyes"), 0);
        it->present = sx_json_bool(sx_json_get(o, "present"), 0);
        it->port = (int) sx_json_int(sx_json_get(o, "port"), 0);
        it->fixed = sx_json_bool(sx_json_get(o, "fixed"), 0);
        const char *serve = sx_json_str(sx_json_get(o, "serve"));
        snprintf(it->serve, sizeof it->serve, "%s", serve ? serve : "");
        if (it->port > 0)
            n++;
    }
    sx_json_free(j);
    return n;
}

/* what the other machine is asked, in one ssh call: slynx's (or AIcove's) answer when either is
 * there and answers as it should (an old AIcove in Python doesn't: then none; else an empty one,
 * "bare"), then the ports something listens on, then the models of the servers on the ports text
 * models use (their /v1/models) */
static const char ASK[] =
    "PATH=/usr/local/bin:/usr/bin:/bin:$PATH; o=; "
    "command -v slynxsys >/dev/null 2>&1 && o=$(slynxsys --ai info 2>/dev/null); "
    "case \"$o\" in {*) ;; *) o=; command -v aicove >/dev/null 2>&1 && o=$(aicove --ai info 2>/dev/null);; esac; "
    "case \"$o\" in {*) echo \"$o\";; *) echo '{\"items\":[],\"bare\":true}';; esac; "
    "echo '#ports'; "
    "p=$( (ss -ltnH 2>/dev/null || netstat -ltn 2>/dev/null) | awk '{print $4}' | sed 's/.*://' | sort -un | tr '\\n' ' '); "
    "echo \" $p\"; "
    "for q in 8080 1234 11434; do case \" $p \" in *\" $q \"*) echo \"#models $q\"; "
    "curl -s -m 2 http://127.0.0.1:$q/v1/models 2>/dev/null | tr '\\n' ' '; echo;; esac; done";

void remote_ask_argv(const char *host, char *argv[8], char *buf, size_t n)
{
    snprintf(buf, n, "%s", ASK);
    argv[0] = "ssh";
    argv[1] = "-o";
    argv[2] = "BatchMode=yes";
    argv[3] = "-o";
    argv[4] = "ConnectTimeout=5";
    argv[5] = (char *) host;
    argv[6] = buf;
    argv[7] = NULL;
}

/* the JSON in what came back (ssh may say something before it: "Warning: Permanently added …") */
static const char *json_in(const char *out)
{
    if (!out)
        return NULL;
    if (*out == '{')
        return out;
    const char *j = strstr(out, "\n{");
    return j ? j + 1 : NULL;
}

/* why a machine didn't answer, in a few words (ssh's last line, or what's missing there) */
static void why_of(int code, const char *out, char *why, size_t n)
{
    char last[300] = "";
    for (const char *l = out ? out : ""; *l;) {
        const char *e = strchr(l, '\n');
        size_t len = e ? (size_t) (e - l) : strlen(l);
        if (len && strncmp(l, "Warning:", 8))
            snprintf(last, sizeof last, "%.*s", (int) (len < 299 ? len : 299), l);
        l = e ? e + 1 : l + len;
    }
    if (out && strstr(out, "command not found") && code != 255)
        snprintf(why, n, "neither AIcove nor slynx is installed there");
    else if (code == 255 && strstr(last, "Permission denied"))
        snprintf(why, n, "ssh needs a key for it (a password doesn't do): %s", last);
    else if (code == 255 && *last)
        snprintf(why, n, "%s", last);
    else if (code == 255)
        snprintf(why, n, "ssh couldn't reach it");
    else
        snprintf(why, n, "it answered, but not as AIcove does (%d): %s", code, *last ? last : "nothing");
}

static void host_file(const char *host, const char *ext, char *out, size_t n)
{
    char dir[1024];
    remote_dir(dir, sizeof dir);
    snprintf(out, n, "%s/%s.%s", dir, host, ext);
}

/* ---- servers that run there by themselves, on the ports such servers use ---- */
static const struct { int port, kind; const char *id, *name; } SERVERS[] = {
    { 8080, RK_MODEL, "model", "llama-server" },
    { 1234, RK_MODEL, "model", "LM Studio" },
    { 11434, RK_MODEL, "model", "Ollama" },
    { 7860, RK_PICTURES, "pictures", "AUTOMATIC1111 / Forge / sd-server" },
    { 8888, RK_SEARCH, "searxng", "SearXNG" },
    { 7880, RK_LISTEN, "listen", "whisper-server" },
};

/* one line of what came back after its marker ("#ports", "#models 8080"), malloc'd; NULL none */
static char *section(const char *out, const char *marker)
{
    size_t ml = strlen(marker);
    for (const char *l = out; l && *l;) {
        const char *e = strchr(l, '\n');
        if (!strncmp(l, marker, ml) && (l[ml] == '\n' || l[ml] == 0) && e) {
            const char *v = e + 1, *ve = strchr(v, '\n');
            return strndup(v, ve ? (size_t) (ve - v) : strlen(v));
        }
        l = e ? e + 1 : NULL;
    }
    return NULL;
}

static SxJson *server_item(const char *id, const char *name, int kind, int port, const char *serve)
{
    static const char *const KINDS[RK_KINDS] = { "model", "pictures", "voice", "search", "listen" };
    SxJson *o = sx_json_new_object();
    sx_json_set(o, "id", sx_json_new_string(id));
    sx_json_set(o, "name", sx_json_new_string(name));
    sx_json_set(o, "kind", sx_json_new_string(KINDS[kind]));
    sx_json_set(o, "eyes", sx_json_new_bool(0));
    sx_json_set(o, "present", sx_json_new_bool(1));
    sx_json_set(o, "port", sx_json_new_int(port));
    sx_json_set(o, "fixed", sx_json_new_bool(1));
    sx_json_set(o, "serve", sx_json_new_string(serve));
    return o;
}

/* the machine's answer, with the servers it runs by itself added: written whole (malloc'd), NULL
 * when there was no answer */
static char *with_servers(const char *out)
{
    const char *json = json_in(out);
    if (!json)
        return NULL;
    const char *end = strstr(json, "\n#ports");
    char *own = strndup(json, end ? (size_t) (end - json) : strlen(json));
    SxJson *all = sx_json_parse(own, (size_t) -1, NULL);
    free(own);
    if (!all)
        return NULL;
    SxJson *items = sx_json_get(all, "items");
    if (!items) {
        items = sx_json_new_array();
        sx_json_set(all, "items", items);
    }
    int bare = sx_json_bool(sx_json_get(all, "bare"), 0), added = 0;
    char *ports = section(out, "#ports");
    for (size_t k = 0; ports && k < sizeof SERVERS / sizeof SERVERS[0]; k++) {
        char want[16];
        snprintf(want, sizeof want, " %d ", SERVERS[k].port);
        char padded[4200];
        snprintf(padded, sizeof padded, " %s ", ports);
        if (!strstr(padded, want))
            continue;               /* nothing listens there */
        int used = 0;               /* AIcove there names it already (its model, its helper) */
        for (int i = 0; i < (int) sx_json_len(items) && !used; i++) {
            SxJson *o = sx_json_at(items, i);
            const char *kind = sx_json_str(sx_json_get(o, "kind"));
            used = sx_json_int(sx_json_get(o, "port"), 0) == SERVERS[k].port &&
                   (SERVERS[k].kind != RK_MODEL || (kind && !strcmp(kind, "model")));
        }
        if (used && !bare)
            continue;
        char id[96], name[200];
        if (SERVERS[k].kind == RK_MODEL) {
            char marker[32];
            snprintf(marker, sizeof marker, "#models %d", SERVERS[k].port);
            char *ml = section(out, marker);
            SxJson *m = ml ? sx_json_parse(ml, (size_t) -1, NULL) : NULL, *data = sx_json_get(m, "data");
            int nm = (int) sx_json_len(data);
            for (int i = 0; i < nm && i < 12; i++) {    /* each model it serves (Ollama, LM Studio: several) */
                const char *mid = sx_json_str(sx_json_get(sx_json_at(data, i), "id"));
                if (!mid || !*mid)
                    continue;
                const char *base = strrchr(mid, '/');
                snprintf(id, sizeof id, "model-port-%d-%d", SERVERS[k].port, i);
                snprintf(name, sizeof name, "%.120s (%s)", base ? base + 1 : mid, SERVERS[k].name);
                sx_json_push(items, server_item(id, name, RK_MODEL, SERVERS[k].port, mid));
                added++;
            }
            /* no list of models: not a model server (a web app on 8080 …), or no curl there to ask it */
            sx_json_free(m);
            free(ml);
        } else {
            snprintf(id, sizeof id, "%s-port-%d", SERVERS[k].id, SERVERS[k].port);
            snprintf(name, sizeof name, "%s (running)", SERVERS[k].name);
            sx_json_push(items, server_item(id, name, SERVERS[k].kind, SERVERS[k].port, ""));
            added++;
        }
    }
    free(ports);
    if (bare && !added) {
        SxJson *problems = sx_json_get(all, "problems");
        if (!problems) {
            problems = sx_json_new_array();
            sx_json_set(all, "problems", problems);
        }
        sx_json_push(problems, sx_json_new_string("neither AIcove nor slynx is there, and no server runs on the ports "
                                                  "such servers use (llama-server 8080, LM Studio 1234, Ollama 11434, "
                                                  "Forge or sd-server 7860, SearXNG 8888)"));
    }
    char *text = sx_json_write(all, 0);
    sx_json_free(all);
    return text;
}

int remote_store(const char *host, int code, const char *out)
{
    char dir[1024], path[1200];
    remote_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    char *json = code == 0 ? with_servers(out) : NULL;
    int ok = json != NULL;
    if (ok) {
        host_file(host, "json", path, sizeof path);
        FILE *f = fopen(path, "we");
        if (f) {
            fputs(json, f);
            fclose(f);
        }
    }
    free(json);
    host_file(host, "ok", path, sizeof path);
    FILE *f = fopen(path, "we");
    if (f) {
        fputs(ok ? "1\n" : "0\n", f);
        fclose(f);
    }
    host_file(host, "why", path, sizeof path);
    if (ok) {
        unlink(path);
    } else if ((f = fopen(path, "we"))) {
        char why[400];
        why_of(code, out, why, sizeof why);
        fprintf(f, "%s\n", why);
        fclose(f);
    }
    return ok;
}

int remote_available(const char *host)
{
    char dir[1024], okp[1200];
    remote_dir(dir, sizeof dir);
    snprintf(okp, sizeof okp, "%s/%s.ok", dir, host);
    FILE *f = fopen(okp, "re");
    int c = f ? fgetc(f) : '0';
    if (f)
        fclose(f);
    return c == '1';
}

/* one machine's, as it said the last time it was asked (in use or not) */
int remote_known_host(const char *host, RemoteItem *items, int max)
{
    char dir[1024], path[1200];
    remote_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s.json", dir, host);
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    char *text = NULL;
    size_t cap = 0;
    ssize_t got = getdelim(&text, &cap, '\0', f);
    fclose(f);
    int n = got > 0 ? parse_items(host, text, items, max) : 0;
    free(text);
    return n;
}

int remote_known(RemoteItem *items, int max)
{
    char hosts[16][64], dir[1024];
    int nh = remote_machines(hosts, 16), n = 0;
    remote_dir(dir, sizeof dir);
    for (int h = 0; h < nh && n < max; h++) {
        char path[1200];
        if (!sx_fits(path, "%s/%s.json", dir, hosts[h]))
            continue;
        FILE *f = fopen(path, "re");
        if (!f)
            continue;
        char *text = NULL;
        size_t cap = 0;
        ssize_t got = getdelim(&text, &cap, '\0', f);
        fclose(f);
        if (got > 0)
            n += parse_items(hosts[h], text, items + n, max - n);
        free(text);
    }
    return n;
}

/* ---- tunnels ---- */
/* where another machine's thing is reached here: a model on llama-server's own port (one model runs
 * at a time, chat programs look there); a helper on a port of its own, the same every time for
 * that machine and helper, so this machine's own image server (7860) and the other's (2xx60) can
 * run side by side */
int remote_local_port(const RemoteItem *it)
{
    if (it->kind == RK_MODEL)       /* where chat programs look, whatever port it has there (1234, 11434 …) */
        return LLAMA_PORT;
    unsigned h = 5381;
    for (const char *c = it->host; *c; c++)
        h = h * 33 + (unsigned char) *c;
    return 20000 + (int) (h % 400) * 100 + it->port % 100;
}

/* the last yes to remote_answers, for a while: a busy server takes its whole second to say nothing, and the windows ask
 * every few seconds */
static int YES_PORT;
static time_t YES_AT;
#define YES_FOR 10

/* does the server behind the tunnel on that port answer? ssh here takes every connection, also while nothing listens
 * there (yet, or any more), and then closes it. So it's asked something: an answer, or no word yet but the
 * connection held (it's busy): it runs */
int remote_answers(int local)
{
    static const char ASK_IT[] = "GET / HTTP/1.0\r\n\r\n";
    if (YES_PORT == local && time(NULL) - YES_AT < YES_FOR)
        return 1;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), ok = 0;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t) local) };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd >= 0 && connect(fd, (struct sockaddr *) &a, sizeof a) == 0 &&
        send(fd, ASK_IT, sizeof ASK_IT - 1, MSG_NOSIGNAL) == (ssize_t) sizeof ASK_IT - 1) {
        char c;
        struct pollfd p = { fd, POLLIN, 0 };
        int n = poll(&p, 1, 1000);
        ok = n == 0 || (n == 1 && recv(fd, &c, 1, 0) == 1);
    }
    if (fd >= 0)
        close(fd);
    if (ok)
        YES_PORT = local, YES_AT = time(NULL);
    return ok;
}

static void tunnel_file(int port, char *out, size_t n)
{
    char dir[1024];
    remote_dir(dir, sizeof dir);
    snprintf(out, n, "%s/tunnel-%d", dir, port);
}

pid_t remote_tunnel(int port, char *host, size_t hn, char *id, size_t in)
{
    char path[1200];
    tunnel_file(port, path, sizeof path);
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    int pid = 0;
    char h[64] = "", i[96] = "";
    int got = fscanf(f, "%d %63s %95s", &pid, h, i);
    fclose(f);
    char comm[64] = "", proc[64];
    snprintf(proc, sizeof proc, "/proc/%d/comm", pid);
    FILE *c = got == 3 ? fopen(proc, "re") : NULL;
    if (c) {
        if (fgets(comm, sizeof comm, c))
            comm[strcspn(comm, "\n")] = 0;
        fclose(c);
    }
    if (strcmp(comm, "ssh")) {      /* gone (or another program got its number) */
        unlink(path);
        return 0;
    }
    if (host)
        snprintf(host, hn, "%s", h);
    if (id)
        snprintf(id, in, "%s", i);
    return (pid_t) pid;
}

/* the server behind the tunnel on that port stopped there, the tunnel closed; how: STOP_ENV ("" always, "idle" not
 * when it was used lately, "leave" and "busy" not in the middle of somebody else's answer). One that's needed there
 * runs on (its own idle stop ends it), only the tunnel goes; "busy" for a model: the tunnel stays too, 0 */
static int stop_port(int port, const char *how, char *msg, int len)
{
    char host[64], id[96], path[1200];
    pid_t pid = remote_tunnel(port, host, sizeof host, id, sizeof id);
    if (!pid) {
        snprintf(msg, (size_t) len, "Nothing runs there.");
        return 1;
    }
    char cmd[200], *out = NULL;
    int code = 0;
    YES_PORT = 0;
    snprintf(cmd, sizeof cmd, "stop '%s'", id);
    if (!strstr(id, "-port-")) {    /* a server that runs there by itself stays running there */
        OWN = port_in_use(port);
        code = over_ssh(host, cmd, how, &out);  /* there first */
        OWN = 0;
    }
    char why[200];
    snprintf(why, sizeof why, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    sx_run_free(out);
    if (code == BUSY_EXIT && port == LLAMA_PORT && !strcmp(how, "busy")) {
        snprintf(msg, (size_t) len, _("%s is busy with another answer."), host);
        return 0;
    }
    kill(pid, SIGTERM);
    tunnel_file(port, path, sizeof path);
    unlink(path);
    char served[1300];
    snprintf(served, sizeof served, "%s.model", path);
    unlink(served);
    if (port == LLAMA_PORT && code == 255)      /* never "stopped" when nobody said so */
        snprintf(msg, (size_t) len, _("%s didn't answer: the connection is closed, but the model may still run there."), host);
    else if (port == LLAMA_PORT && code && code != BUSY_EXIT)
        snprintf(msg, (size_t) len, _("The connection to %s is closed, but the model there didn't stop: %s"), host, why);
    else
        snprintf(msg, (size_t) len, code || strstr(id, "-port-") ? "The tunnel to %s is closed." : "Stopped on %s.", host);
    return 1;
}

int remote_stop_port(int port, char *msg, int len) { return stop_port(port, "", msg, len); }
int remote_leave_port(int port, char *msg, int len) { return stop_port(port, "leave", msg, len); }

static void used_file(int port, char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (port == LLAMA_PORT)         /* models: llama.c's stamp (llama_used) */
        snprintf(out, n, "%s/slynx/llama-used", c && *c == '/' ? c : "");
    else
        snprintf(out, n, "%s/slynx/used-%d", c && *c == '/' ? c : "", port);
    if (!(c && *c == '/')) {
        char tail[200];
        snprintf(tail, sizeof tail, "%s", strstr(out, "/slynx/"));
        snprintf(out, n, "%s/.cache%s", home ? home : "", tail);
    }
}

/* beside the tunnel: when nobody used it for the idle minutes, there and here are stopped */
static void watch_tunnel(int port, pid_t tunnel)
{
    pid_t p = fork();
    if (p != 0) {
        if (p > 0)
            while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
                ;
        return;
    }
    if (fork() != 0)
        _exit(0);
    setsid();
    sx_close_from(0);
    char stamp[1200];
    used_file(port, stamp, sizeof stamp);
    time_t told = time(NULL), said = told;      /* the use it knows of there, and when it was told */
    for (;;) {
        sleep(30);
        char host[64], id[96];
        if (remote_tunnel(port, host, sizeof host, id, sizeof id) != tunnel)
            break;                  /* stopped, or another one (with its own watcher) */
        int m = llama_idle_minutes();
        struct stat st;
        if (m <= 0 || stat(stamp, &st) != 0)
            continue;
        if (st.st_mtime > told && time(NULL) - said >= 120 && !strstr(id, "-port-")) {   /* used: it's told, for its own idle stop */
            char cmd[200], *out = NULL;
            snprintf(cmd, sizeof cmd, "used '%s'", id);
            over_ssh(host, cmd, "", &out);
            sx_run_free(out);
            told = st.st_mtime;
            said = time(NULL);
        }
        if (time(NULL) - st.st_mtime >= (time_t) m * 60) {
            char msg[200];
            stop_port(port, "idle", msg, sizeof msg);
            break;
        }
    }
    _exit(0);
}

/* its start asked for over ssh: 1 done (or it runs there already), 0 why in msg (tool_was_busy: later) */
int remote_unreachable;

static int start_there(const RemoteItem *it, char *msg, int len)
{
    char cmd[200], *out = NULL;
    snprintf(cmd, sizeof cmd, "start --keep '%s'", it->id);
    int code = it->fixed ? 0 : over_ssh(it->host, cmd, "", &out); /* it runs there by itself: the tunnel only */
    tool_was_busy = code == BUSY_EXIT;
    remote_unreachable = code == 255;
    if (code == 255)
        snprintf(msg, (size_t) len, "%s is unavailable.", it->host);
    else if (code == BUSY_EXIT && it->kind == RK_MODEL)
        snprintf(msg, (size_t) len, _("%s is busy with another answer."), it->host);
    else if (code != 0)
        snprintf(msg, (size_t) len, "%s couldn't start %s: %.200s", it->host, it->name, out ? out : "");
    sx_run_free(out);
    return code == 0;
}

int remote_wake(const Tool *t, char *host, size_t hn, char *line, size_t ln)
{
    RemoteItem it;
    char cmd[200];
    if (!*t->remote || !remote_find(t->remote, t->id, &it))
        return 0;
    if (!remote_runs(&it)) {
        char path[1200];
        tunnel_file(remote_local_port(&it), path, sizeof path);     /* stop_port takes the file away */
        return access(path, F_OK) == 0 ? 0 : -2;
    }
    if (it.fixed)
        return -1;
    snprintf(cmd, sizeof cmd, "start --keep '%s'", it.id);
    snprintf(host, hn, "%s", it.host);
    there_line(cmd, "", line, ln);
    return 1;
}

int remote_start(const RemoteItem *it, char *msg, int len)
{
    remote_unreachable = 0;
    /* whatever runs here on that port goes first: a tunnel, a model, a helper */
    char h[64], i[96];
    int local = remote_local_port(it);
    if (remote_tunnel(local, h, sizeof h, i, sizeof i)) {
        if (!strcmp(h, it->host) && !strcmp(i, it->id)) {
            if (it->fixed || remote_answers(local)) {
                snprintf(msg, (size_t) len, "%s runs.", it->name);
                return 1;
            }
            if (!start_there(it, msg, len))     /* stopped there meanwhile, or still loading (then it's left alone) */
                return 0;
            remote_used(local);
            snprintf(msg, (size_t) len, "%s starts on %s.", it->name, it->host);
            return 1;
        }
        /* the same machine can't run both: refused while somebody else's answer comes. Another one can: A's runs on */
        if (!stop_port(local, strcmp(h, it->host) ? "leave" : "busy", msg, len)) {
            tool_was_busy = 1;
            return 0;
        }
    }
    if (it->kind == RK_MODEL && llama_running(NULL, 0)) {     /* one model at a time: ours goes first */
        llama_stop(msg, len);
        for (int k = 0; k < 200 && llama_running(NULL, 0); k++)
            usleep(100000);
    }
    YES_PORT = 0;
    if (!start_there(it, msg, len))
        return 0;
    /* the tunnel: its own process, its own session */
    char spec[64], dir[1024], path[1200];
    /* 127.0.0.1 only: taken there, it fails (not half-working on ::1 beside someone else's server) */
    snprintf(spec, sizeof spec, "127.0.0.1:%d:127.0.0.1:%d", local, it->port);
    remote_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0)
        return 0;
    pid_t p = fork();
    if (p == 0) {
        pid_t q = fork();
        if (q != 0) {               /* tells the grandchild's pid, then goes */
            if (write(pfd[1], &q, sizeof q) != (ssize_t) sizeof q) {
                /* the pid file stays empty: the tunnel isn't known */
            }
            _exit(0);
        }
        setsid();
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, 0);
            dup2(dn, 1);
            dup2(dn, 2);
        }
        sx_close_from(3);
        execlp("ssh", "ssh", "-N", "-o", "BatchMode=yes", "-o", "ExitOnForwardFailure=yes", "-o",
               "ServerAliveInterval=30", "-L", spec, it->host, (char *) NULL);
        _exit(127);
    }
    close(pfd[1]);
    pid_t tunnel = 0;
    if (read(pfd[0], &tunnel, sizeof tunnel) != (ssize_t) sizeof tunnel)
        tunnel = 0;
    close(pfd[0]);
    while (p > 0 && waitpid(p, NULL, 0) < 0 && errno == EINTR)
        ;
    if (tunnel <= 0) {
        snprintf(msg, (size_t) len, "The tunnel to %s didn't start.", it->host);
        return 0;
    }
    /* did it hold? ssh opens the port after logging in (a second or so); ExitOnForwardFailure ends it
     * when the port is taken here */
    int up = 0;
    for (int k = 0; k < 100 && !up; k++) {
        usleep(100000);
        if (kill(tunnel, 0) != 0)
            break;
        int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t) local) };
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        up = fd >= 0 && connect(fd, (struct sockaddr *) &a, sizeof a) == 0;
        if (fd >= 0)
            close(fd);
    }
    if (!up) {
        if (kill(tunnel, 0) == 0)
            kill(tunnel, SIGTERM);
        snprintf(msg, (size_t) len, "The tunnel to %s didn't open (port %d here taken?).", it->host, local);
        return 0;
    }
    tunnel_file(local, path, sizeof path);
    FILE *f = fopen(path, "we");
    if (f) {
        fprintf(f, "%d %s %s\n", (int) tunnel, it->host, it->id);
        fclose(f);
    }
    char served[1300];              /* the model name its server wants in a request */
    snprintf(served, sizeof served, "%s.model", path);
    if (*it->serve && (f = fopen(served, "we"))) {
        fprintf(f, "%s\n", it->serve);
        fclose(f);
    } else {
        unlink(served);
    }
    char stamp[1200];               /* just started: it counts as used */
    used_file(local, stamp, sizeof stamp);
    sx_mkdirs_for(stamp, 0755);
    int fd = open(stamp, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        futimens(fd, NULL);
        close(fd);
    }
    watch_tunnel(local, tunnel);
    snprintf(msg, (size_t) len, "%s starts on %s.", it->name, it->host);
    return 1;
}

/* ---- what the Machines tab shows ---- */
int remote_why(const char *host, char *out, size_t n)
{
    char path[1200];
    host_file(host, "why", path, sizeof path);
    *out = 0;
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    if (fgets(out, (int) n, f))
        out[strcspn(out, "\n")] = 0;
    fclose(f);
    return *out != 0;
}

int remote_problems(const char *host, char (*out)[300], int max)
{
    char path[1200];
    host_file(host, "json", path, sizeof path);
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    char *text = NULL;
    size_t cap = 0;
    ssize_t got = getdelim(&text, &cap, '\0', f);
    fclose(f);
    int n = 0;
    if (got > 0) {
        SxJson *j = sx_json_parse(text, (size_t) -1, NULL), *arr = sx_json_get(j, "problems");
        for (int i = 0; i < (int) sx_json_len(arr) && n < max; i++) {
            const char *s = sx_json_str(sx_json_at(arr, i));
            if (s)
                snprintf(out[n++], 300, "%s", s);
        }
        sx_json_free(j);
    }
    free(text);
    return n;
}

int remote_asked(const char *host)
{
    char path[1200];
    host_file(host, "ok", path, sizeof path);
    return access(path, F_OK) == 0;
}

/* one file of ssh's settings, and the ones it Includes */
static void ssh_read(const char *path, SshHost *h, int *n, int max, int depth)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return;
    const char *home = getenv("HOME");
    char line[1024];
    int first = *n, last = *n;      /* the hosts of the block being read */
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (isspace((unsigned char) *s))
            s++;
        if (!*s || *s == '#')
            continue;
        char *k = s;
        while (*s && !isspace((unsigned char) *s) && *s != '=')
            s++;
        if (*s)
            *s++ = 0;
        while (isspace((unsigned char) *s) || *s == '=')
            s++;
        s[strcspn(s, "\r\n")] = 0;
        if (!strcasecmp(k, "Host")) {
            first = last = *n;
            for (char *save = NULL, *w = strtok_r(s, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
                if (strpbrk(w, "*?!") || *n >= max)
                    continue;               /* patterns aren't machines */
                int dup = 0;
                for (int i = 0; i < *n && !dup; i++)
                    dup = !strcmp(h[i].name, w);
                if (dup)
                    continue;
                memset(&h[*n], 0, sizeof h[*n]);
                snprintf(h[*n].name, sizeof h[0].name, "%s", w);
                (*n)++;
            }
            last = *n;
        } else if (!strcasecmp(k, "Match")) {
            first = last = *n;              /* not a machine of its own */
        } else if (!strcasecmp(k, "HostName")) {
            for (int i = first; i < last; i++)
                if (!*h[i].address)
                    snprintf(h[i].address, sizeof h[0].address, "%.127s", s);
        } else if (!strcasecmp(k, "User")) {
            for (int i = first; i < last; i++)
                if (!*h[i].user)
                    snprintf(h[i].user, sizeof h[0].user, "%.63s", s);
        } else if ((!strcasecmp(k, "Port") && atoi(s) != 22) || !strcasecmp(k, "ProxyJump") ||
                   !strcasecmp(k, "ProxyCommand")) {
            for (int i = first; i < last; i++)
                h[i].elsewhere = 1;
        } else if (!strcasecmp(k, "Include") && depth < 4) {
            for (char *save = NULL, *w = strtok_r(s, " \t", &save); w; w = strtok_r(NULL, " \t", &save)) {
                char pat[1100];
                if (*w == '~')
                    snprintf(pat, sizeof pat, "%s%s", home ? home : "", w + 1);
                else if (*w == '/')
                    snprintf(pat, sizeof pat, "%s", w);
                else
                    snprintf(pat, sizeof pat, "%s/.ssh/%s", home ? home : "", w);
                glob_t g;
                if (glob(pat, 0, NULL, &g) == 0)
                    for (size_t i = 0; i < g.gl_pathc; i++)
                        ssh_read(g.gl_pathv[i], h, n, max, depth + 1);
                globfree(&g);
            }
            first = last = *n;
        }
    }
    fclose(f);
}

/* git's hosts are in many ssh settings, but they aren't machines to run anything on */
static int code_host(const SshHost *h)
{
    static const char *const CODE[] = { "github.com", "gitlab.com", "bitbucket.org", "codeberg.org",
                                        "ssh.dev.azure.com", "git.sr.ht", NULL };
    const char *a = *h->address ? h->address : h->name;
    for (int i = 0; CODE[i]; i++)
        if (!strcasecmp(a, CODE[i]) || !strcasecmp(h->name, CODE[i]))
            return 1;
    return 0;
}

int remote_ssh_hosts(SshHost *h, int max)
{
    const char *home = getenv("HOME");
    char path[1024];
    snprintf(path, sizeof path, "%s/.ssh/config", home ? home : "");
    int n = 0, k = 0;
    ssh_read(path, h, &n, max, 0);
    for (int i = 0; i < n; i++)
        if (!code_host(&h[i]))
            h[k++] = h[i];
    return k;
}

int remote_use(SxApp *app, const char *host, int on)
{
    char hosts[16][64], list[1100] = "";
    int n = machines_named(hosts, 16), had = 0;
    for (int i = 0; i < n; i++) {
        if (!strcmp(hosts[i], host)) {
            had = 1;
            if (!on)
                continue;
        }
        snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", *list ? ", " : "", hosts[i]);
    }
    if (on && !had && n < 16)
        snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", *list ? ", " : "", host);
    sx_setting_put("ai", "machines", list);
    return sx_settings_save(app, "ai");
}

/* ---- another machine's helper as one of our tools ---- */
int remote_helper_tool(const char *const *prefixes, Tool *out)
{
    return remote_helper_tool_on(prefixes, NULL, out);
}

int remote_helper_tool_on(const char *const *prefixes, const char *host, Tool *out)
{
    static RemoteItem it[REMOTE_MAX];
    int n = remote_known(it, REMOTE_MAX), pick = -1;
    for (int i = 0; i < n; i++) {
        if (it[i].kind == RK_MODEL || !it[i].present || !remote_available(it[i].host))
            continue;
        if (host && strcmp(it[i].host, host))
            continue;
        int is = 0;
        for (int k = 0; prefixes[k] && !is; k++)
            is = !strncmp(it[i].id, prefixes[k], strlen(prefixes[k]));
        if (!is)
            continue;
        char h[64], id[96];             /* the one whose tunnel runs first */
        if (remote_tunnel(remote_local_port(&it[i]), h, sizeof h, id, sizeof id) && !strcmp(h, it[i].host) &&
            !strcmp(id, it[i].id)) {
            pick = i;
            break;
        }
        if (pick < 0)
            pick = i;
    }
    if (pick < 0)
        return 0;
    memset(out, 0, sizeof *out);
    snprintf(out->id, sizeof out->id, "%s", it[pick].id);
    snprintf(out->title, sizeof out->title, "%.100s (%.20s)", it[pick].name, it[pick].host);
    snprintf(out->address, sizeof out->address, "http://127.0.0.1:%d", remote_local_port(&it[pick]));
    if (!sx_fits(out->remote, "%s", it[pick].host))   /* a cut host name is another machine */
        return 0;
    return 1;
}

int remote_find(const char *host, const char *id, RemoteItem *out)
{
    static RemoteItem it[REMOTE_MAX];
    int n = remote_known(it, REMOTE_MAX);
    for (int i = 0; i < n; i++)
        if (!strcmp(it[i].host, host) && !strcmp(it[i].id, id)) {
            *out = it[i];
            return 1;
        }
    return 0;
}

int remote_runs(const RemoteItem *it)
{
    char h[64], id[96];
    return remote_tunnel(remote_local_port(it), h, sizeof h, id, sizeof id) && !strcmp(h, it->host) &&
           !strcmp(id, it->id);
}

void remote_used(int local)
{
    char stamp[1200];
    used_file(local, stamp, sizeof stamp);
    sx_mkdirs_for(stamp, 0755);
    int fd = open(stamp, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) {
        futimens(fd, NULL);
        close(fd);
    }
}

/* ---- which helper of a kind is used (AIcoveSX; slynxsys → AI → Defaults) ---- */
static const char *const SERVER_KEY[TOOL_N_KINDS] = {
    [TOOL_KIND_PICTURES] = "pictures-server", [TOOL_KIND_VOICE] = "voice-server",
    [TOOL_KIND_LISTEN] = "listen-server", [TOOL_KIND_SEARCH] = "search-server",
};
static const char *const FROM_KEY[TOOL_N_KINDS] = {    /* before Defaults: the chat's dropdowns */
    [TOOL_KIND_PICTURES] = "pictures-from", [TOOL_KIND_VOICE] = "voice-from", [TOOL_KIND_LISTEN] = "listen-from",
};

const char *ai_server_key(int kind)
{
    return kind > TOOL_KIND_NONE && kind < TOOL_N_KINDS ? SERVER_KEY[kind] : NULL;
}

void ai_server_choice(int kind, char *out, size_t n)
{
    *out = 0;
    const char *key = ai_server_key(kind);
    const char *v = key ? sx_setting_get("ai", key) : NULL;
    if (v) {
        if (*v != '@' || !remote_is_here(v + 1))
            snprintf(out, n, "%s", v);
        return;
    }
    const char *from = FROM_KEY[kind] ? sx_setting_get("ai", FROM_KEY[kind]) : NULL;
    if (from && *from && strcmp(from, "here") && !remote_is_here(from))
        snprintf(out, n, "@%s", from);     /* set before there were Defaults: that machine's */
}

/* where an id stands in a prefer list ("voice-s2pro,voice-slynx-*": best first, * a start); -1 not in it */
static int prefer_rank(const char *prefer, const char *id)
{
    int rank = 0;
    for (const char *p = prefer; p && *p; rank++) {
        size_t l = strcspn(p, ",");
        int star = l && p[l - 1] == '*';
        size_t cl = star ? l - 1 : l;
        if (star ? !strncmp(id, p, cl) : (strlen(id) == cl && !strncmp(id, p, cl)))
            return rank;
        p += l + (p[l] == ',');
    }
    return -1;
}

int ai_helper(int kind, const char *want, const char *prefer, Tool *out)
{
    const char *const *pre = tool_kind_prefixes(kind);
    if (!pre)
        return 0;
    char choice[160];
    if (want && *want && !(*want == '@' && remote_is_here(want + 1)))
        snprintf(choice, sizeof choice, "%s", want);
    else
        ai_server_choice(kind, choice, sizeof choice);
    if (*choice == '@')                 /* that machine's, and only that */
        return remote_helper_tool_on(pre, choice + 1, out);
    static Tool t[TOOL_MAX];
    int nt = tools_load(t, TOOL_MAX), first = -1, running = -1, pref = -1, pref_rank = 1 << 30;
    for (int i = 0; i < nt; i++) {
        if (!*t[i].address || tool_kind(t[i].id) != kind)
            continue;
        if (*choice && !strcmp(t[i].id, choice)) {
            *out = t[i];                /* the one chosen, running or not */
            return 1;
        }
        if (first < 0)
            first = i;
        int rank = prefer_rank(prefer, t[i].id);
        if (rank >= 0 && rank < pref_rank) {
            pref = i;
            pref_rank = rank;
        }
        if (running < 0 && tool_state(&t[i]) == TOOL_RUNNING)
            running = i;
    }
    /* Auto (or the chosen one is gone): a running one, else the preferred, else the first */
    int k = running >= 0 ? running : pref >= 0 ? pref : first;
    if (k < 0)                          /* none here: another machine's, through a tunnel */
        return remote_helper_tool(pre, out);
    *out = t[k];
    return 1;
}

int ai_server_list(int kind, const char *cur, char (*val)[160], char (*name)[200], int max)
{
    static Tool t[TOOL_MAX];
    int nt = tools_load(t, TOOL_MAX), n = 0;
    for (int i = 0; i < nt && n < max - 4; i++)
        if (*t[i].address && tool_kind(t[i].id) == kind) {
            snprintf(val[n], 160, "%.159s", t[i].id);
            snprintf(name[n], 200, "%.199s", t[i].title);
            n++;
        }
    char hosts[16][64];
    int nh = remote_helper_hosts(tool_kind_prefixes(kind), hosts, 16);
    for (int i = 0; i < nh && n < max - 1; i++) {
        snprintf(val[n], 160, "@%.60s", hosts[i]);
        snprintf(name[n], 200, "🖥 %.60s", hosts[i]);
        n++;
    }
    int have = !*cur || (*cur == '@' && remote_is_here(cur + 1));
    for (int i = 0; i < n && !have; i++)
        have = !strcmp(val[i], cur);
    if (!have && n < max) {
        snprintf(val[n], 160, "%.159s", cur);
        snprintf(name[n], 200, *cur == '@' ? _("🖥 %.60s (not available now)") : _("%.100s (not here now)"),
                 *cur == '@' ? cur + 1 : cur);
        n++;
    }
    return n;
}

void remote_loras_dir(const char *host, char *out, size_t n)
{
    char p[1200];
    host_file(host, "json", p, sizeof p);
    SxJson *j = sx_json_read_file(p, NULL);
    const char *v = sx_json_str(sx_json_get(j, "loras"));
    snprintf(out, n, "%s", v && *v == '/' ? v : "~/loras");     /* a slynx from before: its ~/loras */
    sx_json_free(j);
}

/* $1 the file here, $2 the machine, $3 its path there: nothing when one of the same size is there,
 * else its folder made and the file copied (q: a path quoted for the shell there; scp takes it as is) */
static const char PUT[] =
    "want=$(stat -c %s \"$1\") || exit 1\n"
    "q() { printf \"'%s'\" \"$(printf %s \"$1\" | sed \"s/'/'\\\\\\\\''/g\")\"; }\n"
    "have=$(ssh -o BatchMode=yes -o ConnectTimeout=5 \"$2\" stat -c %s \"$(q \"$3\")\" 2>/dev/null)\n"
    "[ \"$want\" = \"$have\" ] && exit 0\n"
    "ssh -o BatchMode=yes -o ConnectTimeout=5 \"$2\" mkdir -p \"$(q \"$(dirname \"$3\")\")\" || exit 1\n"
    "exec scp -q -o BatchMode=yes \"$1\" \"$2:$3\"\n";

void remote_put_argv(const char *host, const char *local, const char *there, char *argv[8])
{
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = (char *) PUT;
    argv[3] = "remote-put";
    argv[4] = (char *) local;
    argv[5] = (char *) host;
    argv[6] = (char *) there;
    argv[7] = NULL;
}

void remote_tool_used(const Tool *t)
{
    if (*t->remote)
        remote_used(port_of(t->address));
    else
        tool_used(t);               /* one of ours: its idle stop (tools.c) */
}

int remote_helper_hosts(const char *const *prefixes, char (*hosts)[64], int max)
{
    static RemoteItem it[REMOTE_MAX];
    int n = remote_known(it, REMOTE_MAX), nh = 0;
    for (int i = 0; i < n && nh < max; i++) {
        if (it[i].kind == RK_MODEL || !it[i].present || !remote_available(it[i].host))
            continue;
        int is = 0, dup = 0;
        for (int k = 0; prefixes[k] && !is; k++)
            is = !strncmp(it[i].id, prefixes[k], strlen(prefixes[k]));
        for (int k = 0; k < nh && !dup; k++)
            dup = !strcmp(hosts[k], it[i].host);
        if (is && !dup && sx_fitsn(hosts[nh], 64, "%s", it[i].host))
            nh++;
    }
    return nh;
}

int remote_served_model(char *out, size_t n)
{
    *out = 0;
    if (!remote_tunnel(LLAMA_PORT, NULL, 0, NULL, 0))
        return 0;
    char path[1200], served[1300];
    tunnel_file(LLAMA_PORT, path, sizeof path);
    snprintf(served, sizeof served, "%s.model", path);
    FILE *f = fopen(served, "re");
    if (f) {
        if (fgets(out, (int) n, f))
            out[strcspn(out, "\n")] = 0;
        fclose(f);
    }
    return 1;
}
