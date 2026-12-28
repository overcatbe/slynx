/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* File tools for the chat: a persona with "files: read" or "files: write" may look at the files
 * allowed in ~/AIcoveSX/access.txt (persona window → File access…) and, after a yes from you for
 * every single change, write text files. It cannot run commands. access.txt is read again at every
 * call, so a change there counts at once. All read, write, and never rules live in access.txt
 * (editable defaults are provided when no access.txt exists yet). Every call is logged to
 * ~/.local/state/aicovesx/access.log (paths only, never contents). */
#define _GNU_SOURCE
#include "buf.h"
#include "files.h"
#include "dash.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* word for word from AIcove's files.py (NO_COMMANDS, HINT, READ_TOOLS without read_guide, WRITE_TOOLS) */
static const char NO_COMMANDS[] =
    "You cannot run commands or change system files. When something has to be run or changed there, explain it and give the user the exact command to run.";
static const char READ_TOOLS[] =
    "[{\"type\": \"function\", \"function\": {\"name\": \"list_folder\", \"description\": \"List what is in a folder of this computer: names, sizes, and which entries are folders.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"The folder, as a full path such as /etc or ~/Documents.\"}}, \"required\": [\"path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"read_file\", \"description\": \"Read a text file of this computer (also system files such as /etc/fstab or logs in /var/log). Long files come in parts: the answer says which lines it holds and how to get the next part. You cannot run commands or change system files. When something has to be run or changed there, explain it and give the user the exact command to run.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"The file, as a full path.\"}, \"start_line\": {\"type\": \"integer\", \"description\": \"The first line to return (1 = from the top). 0 = the end of the file: the last max_lines lines, which is what you want for logs.\"}, \"max_lines\": {\"type\": \"integer\", \"description\": \"How many lines to return at most (default 300).\"}}, \"required\": [\"path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"find_files\", \"description\": \"Find files by name below a folder, e.g. every file with \\\"fstab\\\" in its name, or *.conf.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"folder\": {\"type\": \"string\", \"description\": \"Where to look, as a full path. Everything below it is searched.\"}, \"name\": {\"type\": \"string\", \"description\": \"Part of the file name, or a pattern with * and ?.\"}}, \"required\": [\"folder\", \"name\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"search_text\", \"description\": \"Find the lines that contain a text, in the text files below a folder (like grep -ri). Upper and lower case don't matter.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"folder\": {\"type\": \"string\", \"description\": \"Where to look, as a full path. Everything below it is searched.\"}, \"text\": {\"type\": \"string\", \"description\": \"The text to look for.\"}, \"name\": {\"type\": \"string\", \"description\": \"Only look in files whose name matches this, e.g. *.conf. Leave out for all files.\"}}, \"required\": [\"folder\", \"text\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"my_folder\", \"description\": \"Your own folder on this computer, which only you have. Its knowledge folder holds files the user gave you to work from; its notes folder holds your notes from earlier chats. Besides your memories you know nothing from earlier chats except what is written there, so look here when the user refers to earlier work, to your notes, or to documents the user gave you. Returns the folder's path and the list of its files; read them with read_file or search them with search_text.\", \"parameters\": {\"type\": \"object\", \"properties\": {}, \"required\": []}}}]";
static const char WRITE_TOOLS[] =
    "[{\"type\": \"function\", \"function\": {\"name\": \"write_file\", \"description\": \"Create a text file, or replace the whole text of one, in a folder the user allowed for writing. The user is shown the change and has to approve it first. For a small change to an existing file use edit_file instead.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"The file, as a full path.\"}, \"content\": {\"type\": \"string\", \"description\": \"The complete new text of the file.\"}}, \"required\": [\"path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"edit_file\", \"description\": \"Change one place in an existing text file: old_text is replaced by new_text. old_text must be copied exactly from the file and occur in it exactly once, so include enough of the surrounding lines. The user is shown the change and has to approve it first.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"The file, as a full path.\"}, \"old_text\": {\"type\": \"string\", \"description\": \"The exact text that is there now.\"}, \"new_text\": {\"type\": \"string\", \"description\": \"The text that goes in its place.\"}}, \"required\": [\"path\", \"old_text\", \"new_text\"]}}}]";

/* not in AIcove: only for a model with eyes. The picture itself comes in a message after the answer (main.c) */
static const char LOOK_TOOL[] =
    "{\"type\": \"function\", \"function\": {\"name\": \"look_at_picture\", \"description\": \"Look at a picture file of this computer (JPEG, PNG, WebP, GIF, SVG). You see the picture itself, in the next message. One picture for each call; find them with list_folder or find_files.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"path\": {\"type\": \"string\", \"description\": \"The picture, as a full path.\"}}, \"required\": [\"path\"]}}}";

/* "System files": what can be read when the setting is on. */
static const char *const SYSTEM_ROOTS[] = { "/etc", "/var/log", "/var/lib", "/proc", "/sys", "/usr", "/boot", "/opt",
                                            "/lib", "/lib64", "/bin", "/sbin", NULL };
/* Default editable entries placed in access.txt when no access.txt exists yet (or once on upgrade). */
#define DEFAULTS_TAG "# defaults: 2"
static const char DEFAULT_NEVER[] =
    "~/.password-store\n~/.gnupg\n~/.ssh\n~/.mozilla\n~/.config/mozilla\n"
    "~/.config/chromium\n~/.config/google-chrome\n~/.config/BraveSoftware\n"
    "~/.local/share/keyrings\n~/.claude\n~/.cache\n~/.config/rclone\n"
    "~/.aws\n~/.kube\n~/.docker\n~/.config/gh\n"
    "~/.librewolf\n~/.waterfox\n~/.config/vivaldi\n~/.config/opera\n"
    "~/.config/microsoft-edge\n~/.var/app\n"
    "~/snap/firefox\n~/snap/chromium\n~/snap/thunderbird\n"
    "~/.thunderbird\n~/.icedove\n~/.claws-mail\n~/.config/evolution\n~/.local/share/evolution\n"
    "~/.config/Signal\n~/.local/share/TelegramDesktop\n~/.config/discord\n"
    "~/.local/share/slynx/keyring\n~/.local/share/slynx/vault\n~/.local/share/kwalletd\n"
    "/etc/ssl/private\n/root\n"
    "id_rsa*\nid_dsa*\nid_ecdsa*\nid_ed25519*\nssh_host_*key\n"
    "*.pem\n*.key\n*.p12\n*.pfx\n*.kdbx\n*.gpg\n*.asc\n"
    ".netrc\n.pgpass\n.my.cnf\n.git-credentials\n.env\n.env.*\n"
    "shadow\nshadow-\ngshadow\ngshadow-\nsudoers\n"
    "*secret*\n*password*\n*credential*\nwpa_supplicant*.conf\n*_history\nwebui.db";
/* Sensitive write targets: allowed after explicit Yes, flagged with a warning in the prompt. */
static const char *const WARN_WRITE_HOME[] = { "bin", ".local/bin", NULL };

#define MAX_BYTES 2000000           /* of one file that is looked at */
#define MAX_OUTPUT 24000            /* characters handed back to the model in one answer */
#define MAX_LINE 1000
/* The parts of a persona's folder that are its own to read and write; its persona file and chats are not. */
static const char *const OWN_PARTS[] = { "knowledge", "notes", NULL };
#define WHERE_SET "AIcoveSX, File access"

/* ---- text ---- */
static char *fmt(const char *f, ...) __attribute__((format(printf, 1, 2)));
static char *fmt(const char *f, ...)
{
    char *t = NULL;
    va_list ap;
    va_start(ap, f);
    if (vasprintf(&t, f, ap) < 0)
        t = NULL;
    va_end(ap);
    return t ? t : strdup("");
}

static void lower_ascii(char *s)
{
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z')
            *s += 32;
}

/* ---- paths ---- */
static const char *home(void)
{
    const char *h = getenv("HOME");
    return h && *h ? h : "/";
}

/* os.path.realpath(os.path.expanduser(path)): links followed as far as the path exists */
static void real(const char *path, char *out, size_t n)
{
    char p[PATH_MAX * 2];
    if (path[0] == '~' && (path[1] == '/' || !path[1]))
        snprintf(p, sizeof p, "%s%s", home(), path + 1);
    else if (path[0] != '/') {
        char cwd[PATH_MAX];
        snprintf(p, sizeof p, "%s/%s", getcwd(cwd, sizeof cwd) ? cwd : "/", path);
    } else
        snprintf(p, sizeof p, "%s", path);
    char head[PATH_MAX * 2], resolved[PATH_MAX];
    const char *tail = "";              /* the part that isn't there: kept as written */
    snprintf(head, sizeof head, "%s", p);
    while (!realpath(head, resolved)) {
        char *slash = strrchr(head, '/');
        if (!slash || slash == head) {
            tail = p + (slash ? 1 : 0);
            snprintf(resolved, sizeof resolved, "/");
            break;
        }
        *slash = 0;
        tail = p + (slash - head) + 1;
    }
    /* the rest, with "." and ".." as they read */
    char joined[PATH_MAX * 3];
    snprintf(joined, sizeof joined, "%s/%s", resolved, tail);
    char *parts[512];
    int np = 0;
    for (char *save = NULL, *c = strtok_r(joined, "/", &save); c && np < 512; c = strtok_r(NULL, "/", &save)) {
        if (!strcmp(c, "."))
            continue;
        if (!strcmp(c, "..")) {
            if (np)
                np--;
            continue;
        }
        parts[np++] = c;
    }
    size_t l = 0;
    out[0] = 0;
    for (int i = 0; i < np && l + 2 < n; i++)
        l += (size_t) snprintf(out + l, n - l, "/%s", parts[i]);
    if (!np)
        snprintf(out, n, "/");
}

typedef struct {
    char **v;
    int n, cap;
} List;

static void add(List *l, const char *s)
{
    if (l->n == l->cap) {
        char **t = realloc(l->v, sizeof *t * (size_t) (l->cap = l->cap ? l->cap * 2 : 16));
        if (!t)
            return;
        l->v = t;
    }
    l->v[l->n++] = strdup(s);
}

static void list_free(List *l)
{
    for (int i = 0; i < l->n; i++)
        free(l->v[i]);
    free(l->v);
    *l = (List) { 0 };
}

typedef struct {
    char own[PATH_MAX];             /* the persona's folder ("" none) */
    List read, write, never_dirs, never_names;
    int system;
} Rules;

void files_access_path(char *out, size_t n)
{
    char dir[1024];
    personas_dir(dir, sizeof dir);
    char *slash = strrchr(dir, '/');        /* ~/AIcoveSX/personas → ~/AIcoveSX */
    if (slash)
        *slash = 0;
    snprintf(out, n, "%s/access.txt", dir);
}

static int has_line(const char *list, const char *entry)
{
    size_t el = strlen(entry);
    for (const char *p = list; *p;) {
        size_t k = strcspn(p, "\n");
        if (k == el && !strncmp(p, entry, el))
            return 1;
        p += k + (p[k] != 0);
    }
    return 0;
}

void files_access_load(FilesAccess *a)
{
    memset(a, 0, sizeof *a);
    char path[1100], line[1200];
    files_access_path(path, sizeof path);
    FILE *f = fopen(path, "re");
    if (!f) {
        snprintf(a->never, sizeof a->never, "%s", DEFAULT_NEVER);
        files_access_save(a);
        return;
    }
    int seeded = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, DEFAULTS_TAG)) {
            seeded = 1;
            continue;
        }
        char *colon = strchr(line, ':');
        if (line[0] == '#' || !colon)
            continue;
        *colon = 0;
        char *v = colon + 1;
        sx_trim(line);
        sx_trim(v);
        char *into = NULL;
        size_t cap = 0;
        if (!strcmp(line, "read"))
            into = a->read, cap = sizeof a->read;
        else if (!strcmp(line, "write"))
            into = a->write, cap = sizeof a->write;
        else if (!strcmp(line, "never"))
            into = a->never, cap = sizeof a->never;
        if (into && *v) {
            size_t l = strlen(into);
            if (l < cap)
                snprintf(into + l, cap - l, "%s%s", l ? "\n" : "", v);
        } else if (!strcmp(line, "system"))
            a->system = !strcmp(v, "on");
    }
    fclose(f);
    if (!seeded) {
        char defs[sizeof a->never];
        snprintf(defs, sizeof defs, "%s", DEFAULT_NEVER);
        for (char *save = NULL, *d = strtok_r(defs, "\n", &save); d; d = strtok_r(NULL, "\n", &save)) {
            if (!*d || has_line(a->never, d))
                continue;
            size_t l = strlen(a->never);
            if (l + strlen(d) + 2 < sizeof a->never)
                snprintf(a->never + l, sizeof a->never - l, "%s%s", l ? "\n" : "", d);
        }
        files_access_save(a);
    }
}

int files_access_save(const FilesAccess *a)
{
    Buf b = { 0 };
    buf_puts(&b, "# What personas with file access may reach (AIcoveSX: persona window, File access…).\n"
              "# read: a folder they may read; write: one they may also write in (each change asks first);\n"
              "# never: a folder or a name pattern (*.sql) never read; system: on lets them read /etc, /var/log …\n"
              DEFAULTS_TAG "\n");
    const char *keys[] = { "read", "write", "never" }, *vals[] = { a->read, a->write, a->never };
    for (int k = 0; k < 3; k++) {
        char copy[4096];
        snprintf(copy, sizeof copy, "%s", vals[k]);
        for (char *save = NULL, *l = strtok_r(copy, "\n,", &save); l; l = strtok_r(NULL, "\n,", &save)) {
            sx_trim(l);
            if (*l)
                buf_putf(&b, "%s: %s\n", keys[k], l);
        }
    }
    buf_putf(&b, "system: %s\n", a->system ? "on" : "off");
    char path[1100];
    files_access_path(path, sizeof path);
    int err = text_write(path, b.s ? b.s : "");
    free(b.s);
    return err;
}

/* the persona's folder, when it is one */
static void own_folder(const Persona *p, char *out, size_t n)
{
    char pf[1300];
    struct stat st;
    snprintf(pf, sizeof pf, "%s/persona.txt", p->dir);
    if (p && *p->dir && stat(pf, &st) == 0 && S_ISREG(st.st_mode))
        real(p->dir, out, n);
    else
        *out = 0;
}

static void rules(const Persona *p, Rules *r)
{
    memset(r, 0, sizeof *r);
    FilesAccess a;
    files_access_load(&a);
    char buf[PATH_MAX + 64];
    int own_only = p && !strcmp(p->files, "own");
    if (!own_only) {
        const char *srcs[] = { a.read, a.write };
        List *dst[] = { &r->read, &r->write };
        for (int k = 0; k < 2; k++) {
            char copy[2048];
            snprintf(copy, sizeof copy, "%s", srcs[k]);
            for (char *save = NULL, *l = strtok_r(copy, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
                if (*sx_trim(l)) {
                    real(l, buf, sizeof buf);
                    add(dst[k], buf);
                }
        }
        r->system = a.system;
    }
    /* A persona can always read its whole own folder (including chats) and write in knowledge/notes. */
    if (p)
        own_folder(p, r->own, sizeof r->own);
    if (*r->own)
        add(&r->read, r->own);
    for (int i = 0; *r->own && OWN_PARTS[i]; i++) {
        snprintf(buf, sizeof buf, "%s/%s", r->own, OWN_PARTS[i]);
        add(&r->write, buf);
    }
    char copy[4096];
    snprintf(copy, sizeof copy, "%s", a.never);
    for (char *save = NULL, *l = strtok_r(copy, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (!*sx_trim(l))
            continue;
        if (strchr(l, '/') || l[0] == '~') {
            char orig[PATH_MAX];
            if (l[0] == '~' && (l[1] == '/' || !l[1]))
                snprintf(orig, sizeof orig, "%s%s", home(), l + 1);
            else
                snprintf(orig, sizeof orig, "%s", l);
            add(&r->never_dirs, orig);
            real(l, buf, sizeof buf);
            if (strcmp(buf, orig))
                add(&r->never_dirs, buf);
        } else
            add(&r->never_names, l);
    }
}

static void rules_free(Rules *r)
{
    list_free(&r->read);
    list_free(&r->write);
    list_free(&r->never_dirs);
    list_free(&r->never_names);
}

static int inside_one(const char *path, const char *root)
{
    size_t l = strlen(root);
    while (l > 1 && root[l - 1] == '/')
        l--;
    return !strcmp(path, root) || (!strncmp(path, root, l) && path[l] == '/') || (l == 1 && root[0] == '/');
}

static int inside(const char *path, const List *roots)
{
    for (int i = 0; i < roots->n; i++)
        if (inside_one(path, roots->v[i]))
            return 1;
    return 0;
}

static int inside_list(const char *path, const char *const *roots)
{
    for (int i = 0; roots[i]; i++)
        if (inside_one(path, roots[i]))
            return 1;
    return 0;
}

/* Why this path is off limits for good, or NULL. */
static const char *never(const char *path, const Rules *r)
{
    for (int i = 0; i < r->never_dirs.n; i++) {
        const char *d = r->never_dirs.v[i];
        char dstar[PATH_MAX + 4];
        size_t l = strlen(d);
        while (l > 1 && d[l - 1] == '/')
            l--;
        snprintf(dstar, sizeof dstar, "%.*s/*", (int) l, d);
        if (inside_one(path, d) || !fnmatch(d, path, 0) || !fnmatch(dstar, path, 0))
            return "it is in a place that holds keys or passwords";
    }
    char copy[PATH_MAX];
    snprintf(copy, sizeof copy, "%s", path);
    for (char *save = NULL, *part = strtok_r(copy, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        char low[NAME_MAX + 1];
        snprintf(low, sizeof low, "%s", part);
        lower_ascii(low);
        for (int i = 0; i < r->never_names.n; i++) {
            char pat[512];
            snprintf(pat, sizeof pat, "%s", r->never_names.v[i]);
            lower_ascii(pat);
            if (!fnmatch(pat, low, 0))
                return "its name says it holds keys or passwords";
        }
    }
    return NULL;
}

/* "/x/y" in path as whole parts (a "/.ssh" in "/home/you/.ssh/known_hosts", not in "/a/.sshd") */
static int has_parts(const char *path, const char *parts)
{
    size_t l = strlen(parts);
    for (const char *at = strstr(path, parts); at; at = strstr(at + 1, parts))
        if ((at == path || at[-1] == '/' || parts[0] == '/') && (at[l] == '/' || !at[l]))
            return 1;
    return 0;
}

const char *files_never_anywhere(const char *path)
{
    static const char *const MORE_DIRS[] = { "/etc/ssl/private", "/root", "/etc/openvpn", "/etc/wireguard", NULL };
    static const char *const MORE_NAMES[] = { "*.ovpn", NULL };
    static const char KEYS[] = "it is in a place listed under Never read or holding machine keys";
    static const char NAME[] = "its name matches a pattern listed under Never read";
    if (inside_list(path, MORE_DIRS))
        return KEYS;
    if (!strncmp(path, "/proc/", 6)) {     /* single programs' files (their environment, memory) */
        const char *q = path + 6;
        size_t n = strcspn(q, "/");
        int digits = n > 0;
        for (size_t i = 0; i < n; i++)
            digits = digits && q[i] >= '0' && q[i] <= '9';
        if (digits || (n == 4 && !strncmp(q, "self", 4)) || (n == 11 && !strncmp(q, "thread-self", 11)))
            return "the files of single running programs in /proc are not readable";
    }
    FilesAccess a;
    files_access_load(&a);
    List names = { 0 };
    for (int i = 0; MORE_NAMES[i]; i++)
        add(&names, MORE_NAMES[i]);
    char seg[PATH_MAX];
    const char *why = NULL;
    for (char *save = NULL, *l = strtok_r(a.never, "\n", &save); l && !why; l = strtok_r(NULL, "\n", &save)) {
        if (!*sx_trim(l))
            continue;
        if (l[0] == '/')                   /* a place: there too */
            why = inside_one(path, l) ? KEYS : NULL;
        else if (l[0] == '~' && l[1] == '/') {      /* in a home folder: in any */
            snprintf(seg, sizeof seg, "/%s", l + 2);
            why = has_parts(path, seg) ? KEYS : NULL;
        } else if (!strchr(l, '/'))
            add(&names, l);
    }
    char copy[PATH_MAX];
    snprintf(copy, sizeof copy, "%s", path);
    for (char *save = NULL, *part = strtok_r(copy, "/", &save); part && !why; part = strtok_r(NULL, "/", &save)) {
        char low[NAME_MAX + 1];
        snprintf(low, sizeof low, "%s", part);
        lower_ascii(low);
        for (int i = 0; i < names.n && !why; i++) {
            char pat[512];
            snprintf(pat, sizeof pat, "%s", names.v[i]);
            lower_ascii(pat);
            if (!fnmatch(pat, low, 0))
                why = NAME;
        }
    }
    list_free(&names);
    return why;
}

static char *readable_places(const Rules *r)
{
    Buf b = { 0 };
    for (int i = 0; i < r->write.n; i++)
        buf_putf(&b, "%s%s", b.len ? "; " : "", r->write.v[i]);
    for (int i = 0; i < r->read.n; i++)
        buf_putf(&b, "%s%s", b.len ? "; " : "", r->read.v[i]);
    if (r->system) {
        buf_putf(&b, "%ssystem files (", b.len ? "; " : "");
        for (int i = 0; SYSTEM_ROOTS[i]; i++)
            buf_putf(&b, "%s%s", i ? ", " : "", SYSTEM_ROOTS[i]);
        buf_puts(&b, ")");
    }
    if (!b.len)
        buf_puts(&b, "nothing: the user has not allowed any folder yet (" WHERE_SET ")");
    return buf_take(&b);
}

static char *why_not_read(const char *path, const Rules *r)
{
    const char *reason = never(path, r);
    if (reason)
        return fmt("Not allowed: %s can never be read, %s. Don't look for another way; tell the user.", path, reason);
    if (inside(path, &r->write) || inside(path, &r->read))
        return NULL;
    if (r->system && inside_list(path, SYSTEM_ROOTS)) {
        if (!strncmp(path, "/proc/", 6)) {
            const char *p = path + 6;
            size_t n = strcspn(p, "/");
            int digits = n > 0;
            for (size_t i = 0; i < n; i++)
                digits = digits && p[i] >= '0' && p[i] <= '9';
            if (digits || (n == 4 && !strncmp(p, "self", 4)) || (n == 11 && !strncmp(p, "thread-self", 11)))
                return strdup("Not allowed: the files of single running programs in /proc are not readable.");
        }
        return NULL;
    }
    char *places = readable_places(r), *t = fmt("Not allowed: %s is outside what you may read. You may read: %s.", path, places);
    free(places);
    return t;
}

static char *why_not_write(const char *path, const Rules *r)
{
    const char *reason = never(path, r);
    if (reason)
        return fmt("Not allowed: %s is listed under Never read (%s).", path, reason);
    const char *root = NULL;
    for (int i = 0; i < r->write.n && !root; i++)
        if (inside_one(path, r->write.v[i]))
            root = r->write.v[i];
    if (!root || !strcmp(path, root)) {
        Buf b = { 0 };
        for (int i = 0; i < r->write.n; i++)
            buf_putf(&b, "%s%s", i ? "; " : "", r->write.v[i]);
        if (!b.len)
            buf_puts(&b, "nowhere: the user has not allowed a folder for writing (" WHERE_SET ")");
        char *places = buf_take(&b), *t = fmt("Not allowed: you may only write inside: %s. %s", places, NO_COMMANDS);
        free(places);
        return t;
    }
    struct stat st;
    if (stat(path, &st) == 0 && !S_ISREG(st.st_mode))
        return fmt("Not allowed: %s is not an ordinary file.", path);
    return NULL;
}

/* Warning lines shown in the confirmation prompt for sensitive targets (user still decides). */
static void write_warnings(const char *path, const Rules *r, Buf *b)
{
    char mine[1100], its[PATH_MAX];
    files_access_path(mine, sizeof mine);
    char *slash = strrchr(mine, '/');
    if (slash)
        *slash = 0;
    real(mine, its, sizeof its);
    if (inside_one(path, its) || inside_one(path, mine)) {
        int own = 0;
        for (int i = 0; *r->own && OWN_PARTS[i]; i++) {
            snprintf(mine, sizeof mine, "%.1000s/%s", r->own, OWN_PARTS[i]);
            own |= inside_one(path, mine);
        }
        if (!own)
            buf_puts(b, "WARNING: AIcoveSX configuration or persona file\n");
    }
    struct stat st;
    int exec = stat(path, &st) == 0 && (st.st_mode & 0111);
    for (int i = 0; WARN_WRITE_HOME[i] && !exec; i++) {
        char nw[PATH_MAX];
        snprintf(nw, sizeof nw, "%s/%s", home(), WARN_WRITE_HOME[i]);
        exec = inside_one(path, nw);
    }
    if (exec)
        buf_puts(b, "WARNING: executable file or program folder\n");
    char copy[PATH_MAX];
    snprintf(copy, sizeof copy, "%s", path);
    for (char *save = NULL, *part = strtok_r(copy, "/", &save); part; part = strtok_r(NULL, "/", &save))
        if (part[0] == '.') {
            buf_puts(b, "WARNING: hidden file or folder\n");
            break;
        }
}

static void log_call(const Persona *p, const char *what, const char *path, const char *outcome)
{
    const char *st = getenv("XDG_STATE_HOME");
    char dir[1100], file[1200], when[32];
    if (st && *st)
        snprintf(dir, sizeof dir, "%s/aicovesx", st);
    else
        snprintf(dir, sizeof dir, "%s/.local/state/aicovesx", home());
    sx_mkdirs(dir, 0700);
    snprintf(file, sizeof file, "%s/access.log", dir);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    FILE *f = fopen(file, "ae");
    if (f) {
        fprintf(f, "%s  %-24.24s  %-12s  %-10s  %s\n", when, p ? p->name : "-", what, outcome, path);
        fclose(f);
    }
}

/* the text of a file, or NULL and why not (*note: "" or what was left out). end: of a very big
 * file the last part (logs), else the first */
static char *read_text(const char *path, int end, char **note)
{
    *note = NULL;
    struct stat st;
    if (stat(path, &st) != 0) {
        *note = fmt("Can't read %s: %s.", path, strerror(errno));
        return NULL;
    }
    if (S_ISDIR(st.st_mode)) {
        *note = fmt("%s is a folder: use list_folder.", path);
        return NULL;
    }
    if (!S_ISREG(st.st_mode)) {
        *note = fmt("%s is not an ordinary file.", path);
        return NULL;
    }
    FILE *f = fopen(path, "rbe");
    if (!f) {
        *note = fmt("Can't read %s: %s.", path, strerror(errno));
        return NULL;
    }
    const char *cut = "";
    char *data = malloc(MAX_BYTES + 2);
    size_t got = 0;
    if (data && end && st.st_size > MAX_BYTES) {
        fseeko(f, st.st_size - MAX_BYTES, SEEK_SET);
        got = fread(data, 1, MAX_BYTES, f);
        cut = "last";
        char *nl = memchr(data, '\n', got);
        if (nl) {                       /* from the first whole line on */
            size_t skip = (size_t) (nl - data) + 1;
            memmove(data, data + skip, got - skip);
            got -= skip;
        }
    } else if (data) {
        got = fread(data, 1, MAX_BYTES + 1, f);
        if (got > MAX_BYTES) {
            cut = "first";
            got = MAX_BYTES;
        }
    }
    fclose(f);
    if (!data) {
        *note = fmt("Can't read %s: out of memory.", path);
        return NULL;
    }
    if (memchr(data, 0, got < 8192 ? got : 8192)) {
        free(data);
        *note = fmt("%s is not a text file.", path);
        return NULL;
    }
    data[got] = 0;
    *note = *cut ? fmt(" (only the %s %d MB were looked at)", cut, MAX_BYTES / 1000000) : strdup("");
    return data;
}

/* Files below a folder that may be read, hidden folders left out: cb(path) until it says stop */
typedef int (*Each)(const char *path, void *data);

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *) a, *(char *const *) b); }

static int walk(const char *folder, const Rules *r, int *seen, int limit, Each cb, void *data)
{
    DIR *d = opendir(folder);
    if (!d)
        return 0;
    List files = { 0 }, dirs = { 0 };
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char full[PATH_MAX];
        if (!sx_fits(full, "%s/%s", folder, e->d_name))     /* a cut path is another file */
            continue;
        struct stat st;
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
            if (e->d_name[0] == '.')
                continue;
            char rp[PATH_MAX];
            real(full, rp, sizeof rp);
            char *why = why_not_read(rp, r);
            if (!why)
                add(&dirs, e->d_name);
            free(why);
        } else
            add(&files, e->d_name);
    }
    closedir(d);
    if (files.n)
        qsort(files.v, (size_t) files.n, sizeof *files.v, by_name);
    if (dirs.n)
        qsort(dirs.v, (size_t) dirs.n, sizeof *dirs.v, by_name);
    int stop = 0;
    for (int i = 0; i < files.n && !stop; i++) {
        if (++*seen > limit) {
            stop = 1;
            break;
        }
        char full[PATH_MAX];
        if (sx_fits(full, "%s/%s", folder, files.v[i]))
            stop = cb(full, data);
    }
    for (int i = 0; i < dirs.n && !stop; i++) {
        char full[PATH_MAX];
        if (sx_fits(full, "%s/%s", folder, dirs.v[i]))
            stop = walk(full, r, seen, limit, cb, data);
    }
    list_free(&files);
    list_free(&dirs);
    return stop;
}

/* ---- the reading tools ---- */
static char *do_read(const char *given, long start, long max_lines, const Rules *r, const char **outcome)
{
    char path[PATH_MAX];
    real(given, path, sizeof path);
    char *refusal = why_not_read(path, r);
    if (refusal) {
        *outcome = "refused";
        return refusal;
    }
    long count = max_lines < 1 ? 1 : max_lines > 2000 ? 2000 : max_lines;
    char *note, *text = read_text(path, start < 1, &note);
    if (!text) {
        *outcome = "failed";
        return note;
    }
    /* the lines; a last empty one (after the last newline) isn't one */
    int nl = 0, cap = 1024;
    char **lines = malloc(sizeof *lines * (size_t) cap);
    for (char *p = text; lines;) {
        char *e = strchr(p, '\n');
        if (e)
            *e = 0;
        if (nl == cap) {
            char **m = realloc(lines, sizeof *m * (size_t) (cap *= 2));
            if (!m)
                break;
            lines = m;
        }
        lines[nl++] = p;
        if (!e)
            break;
        p = e + 1;
    }
    if (nl && !*lines[nl - 1])
        nl--;
    /* start_line below 1 = the end of the file. */
    if (start < 1)
        start = nl - count + 1 > 1 ? nl - count + 1 : 1;
    Buf out = { 0 };
    long used = 0, last = start - 1;
    long stop = start + count - 1 < nl ? start + count - 1 : nl;
    for (long number = start; number <= stop; number++) {
        const char *line = lines[number - 1];
        size_t len = strlen(line), lc = utf8_chars(line, len);
        char *shown = NULL;
        if (lc > MAX_LINE) {
            shown = fmt("%.*s […line cut]", (int) utf8_first(line, len, MAX_LINE), line);
            line = shown;
            lc = utf8_chars(line, strlen(line));
        }
        if (used + (long) lc > MAX_OUTPUT) {
            free(shown);
            break;
        }
        if (out.len || number > start)
            buf_add(&out, "\n", 1);
        buf_puts(&out, line);
        free(shown);
        used += (long) lc + 1;
        last = number;
    }
    Buf head = { 0 };
    buf_putf(&head, "%s: lines %ld-%ld of %d%s", path, start, last, nl, note);
    if (last < nl)
        buf_putf(&head, ". More: call again with start_line=%ld", last + 1);
    buf_putf(&head, "\n%s", out.s ? out.s : "");
    free(out.s);
    free(note);
    free(lines);
    free(text);
    *outcome = "ok";
    return buf_take(&head);
}

static int by_lower(const void *a, const void *b)
{
    char x[NAME_MAX + 1], y[NAME_MAX + 1];
    snprintf(x, sizeof x, "%s", *(char *const *) a);
    snprintf(y, sizeof y, "%s", *(char *const *) b);
    lower_ascii(x);
    lower_ascii(y);
    return strcmp(x, y);
}

static char *do_list(const char *given, const Rules *r, const char **outcome)
{
    char path[PATH_MAX];
    real(given, path, sizeof path);
    char *refusal = why_not_read(path, r);
    if (refusal) {
        *outcome = "refused";
        return refusal;
    }
    DIR *d = opendir(path);
    if (!d) {
        *outcome = "failed";
        return fmt("Can't list %s: %s.", path, strerror(errno));
    }
    List names = { 0 };
    struct dirent *e;
    while ((e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            add(&names, e->d_name);
    closedir(d);
    if (names.n)
        qsort(names.v, (size_t) names.n, sizeof *names.v, by_lower);
    Buf b = { 0 };
    buf_putf(&b, "%s: %d entries", path, names.n);
    for (int i = 0; i < names.n && i < 400; i++) {
        char full[PATH_MAX * 2 + 2];
        snprintf(full, sizeof full, "%s/%s", path, names.v[i]);
        struct stat st;
        if (stat(full, &st) != 0)
            buf_putf(&b, "\n%s", names.v[i]);
        else if (S_ISDIR(st.st_mode))
            buf_putf(&b, "\n%s/", names.v[i]);
        else
            buf_putf(&b, "\n%s  (%lld bytes)", names.v[i], (long long) st.st_size);
    }
    if (names.n > 400)
        buf_putf(&b, "\n… and %d more", names.n - 400);
    list_free(&names);
    *outcome = "ok";
    return buf_take(&b);
}

typedef struct {
    char pattern[600];
    List found;
    double end;
} Find;

static int find_one(const char *path, void *data)
{
    Find *f = data;
    char low[NAME_MAX + 1];
    snprintf(low, sizeof low, "%s", file_name(path));
    lower_ascii(low);
    if (!fnmatch(f->pattern, low, 0)) {
        add(&f->found, path);
        if (f->found.n >= 200)
            return 1;
    }
    return sx_now_s() > f->end;
}

static int has_glob(const char *s) { return strpbrk(s, "*?[") != NULL; }

static char *do_find(const char *given, const char *name, const Rules *r, const char **outcome)
{
    char folder[PATH_MAX];
    real(given, folder, sizeof folder);
    char *refusal = why_not_read(folder, r);
    if (refusal) {
        *outcome = "refused";
        return refusal;
    }
    Find f = { .end = sx_now_s() + 15 };
    char low[512];
    snprintf(low, sizeof low, "%s", name);
    lower_ascii(low);
    if (has_glob(name))
        snprintf(f.pattern, sizeof f.pattern, "%s", low);
    else
        snprintf(f.pattern, sizeof f.pattern, "*%s*", low);
    int seen = 0;
    walk(folder, r, &seen, 20000, find_one, &f);
    Buf b = { 0 };
    buf_putf(&b, "%d file(s) named like %s under %s%s:", f.found.n, name, folder, f.found.n >= 200 ? " (stopped at 200)" : "");
    for (int i = 0; i < f.found.n; i++)
        buf_putf(&b, "\n%s", f.found.v[i]);
    list_free(&f.found);
    *outcome = "ok";
    return buf_take(&b);
}

typedef struct {
    char pattern[600], needle[2048];
    List hits;
    int files;
    double end;
    const Rules *r;
} Search;

static int search_one(const char *path, void *data)
{
    Search *s = data;
    if (sx_now_s() > s->end || s->hits.n >= 60 || s->files >= 4000)
        return 1;
    char low[NAME_MAX + 1], rp[PATH_MAX];
    snprintf(low, sizeof low, "%s", file_name(path));
    lower_ascii(low);
    real(path, rp, sizeof rp);
    if (fnmatch(s->pattern, low, 0) || never(rp, s->r))
        return 0;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > MAX_BYTES)
        return 0;
    char *note, *content = read_text(path, 0, &note);
    free(note);
    s->files++;
    if (!content)
        return 0;
    int number = 0;
    for (char *line = content; line;) {
        char *e = strchr(line, '\n');
        if (e)
            *e = 0;
        number++;
        char *l2 = strdup(line);
        if (l2) {
            lower_ascii(l2);
            if (strstr(l2, s->needle)) {
                char *a = line, *z = line + strlen(line);     /* line.strip()[:300] */
                while (a < z && (*a == ' ' || *a == '\t' || *a == '\r'))
                    a++;
                while (z > a && (z[-1] == ' ' || z[-1] == '\t' || z[-1] == '\r'))
                    z--;
                char *hit = fmt("%s:%d: %.*s", path, number, (int) utf8_first(a, (size_t) (z - a), 300), a);
                add(&s->hits, hit);
                free(hit);
            }
            free(l2);
        }
        if (s->hits.n >= 60)
            break;
        line = e ? e + 1 : NULL;
    }
    free(content);
    return 0;
}

static char *do_search(const char *given, const char *text, const char *name, const Rules *r, const char **outcome)
{
    char folder[PATH_MAX];
    real(given, folder, sizeof folder);
    char *refusal = why_not_read(folder, r);
    if (refusal) {
        *outcome = "refused";
        return refusal;
    }
    const char *t = text;
    while (*t == ' ' || *t == '\t' || *t == '\n')
        t++;
    if (!*t) {
        *outcome = "failed";
        return strdup("Give the text to look for.");
    }
    Search s = { .end = sx_now_s() + 20, .r = r };
    char pat[512];
    snprintf(pat, sizeof pat, "%s", name && *name ? name : "*");
    lower_ascii(pat);
    if (has_glob(pat))
        snprintf(s.pattern, sizeof s.pattern, "%s", pat);
    else
        snprintf(s.pattern, sizeof s.pattern, "*%s*", pat);
    snprintf(s.needle, sizeof s.needle, "%s", text);
    lower_ascii(s.needle);
    int seen = 0;
    walk(folder, r, &seen, 20000, search_one, &s);
    Buf b = { 0 };
    buf_putf(&b, "%d line(s) with \"%s\" under %s%s, %d files looked at:", s.hits.n, text, folder,
         s.hits.n >= 60 ? " (stopped at 60)" : "", s.files);
    for (int i = 0; i < s.hits.n; i++)
        buf_putf(&b, "\n%s", s.hits.v[i]);
    list_free(&s.hits);
    *outcome = "ok";
    return buf_take(&b);
}

typedef struct {
    List rows;
    const Rules *r;
} Own;

static void own_walk(const char *dir, Own *o)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    List files = { 0 }, dirs = { 0 };
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0)
            continue;
        add(S_ISDIR(st.st_mode) ? &dirs : &files, e->d_name);
    }
    closedir(d);
    if (files.n)
        qsort(files.v, (size_t) files.n, sizeof *files.v, by_name);
    if (dirs.n)
        qsort(dirs.v, (size_t) dirs.n, sizeof *dirs.v, by_name);
    for (int i = 0; i < files.n; i++) {
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", dir, files.v[i]);
        struct stat st;
        if (!never(full, o->r) && stat(full, &st) == 0) {
            char *row = fmt("%s  (%lld bytes)", full, (long long) st.st_size);
            add(&o->rows, row);
            free(row);
        }
    }
    for (int i = 0; i < dirs.n; i++) {
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", dir, dirs.v[i]);
        own_walk(full, o);
    }
    list_free(&files);
    list_free(&dirs);
}

static char *do_own(const Rules *r, const char **outcome)
{
    const char *own = r->own;
    if (!*own) {
        *outcome = "none";
        return strdup("Only a persona has a folder of its own; this chat runs on the plain model.");
    }
    Own o = { .r = r };
    for (int i = 0; OWN_PARTS[i]; i++) {
        char dir[PATH_MAX + 64];
        snprintf(dir, sizeof dir, "%s/%s", own, OWN_PARTS[i]);
        if (sx_mkdirs(dir, 0755) != 0) {
            list_free(&o.rows);
            *outcome = "failed";
            return fmt("Can't look into %s: %s.", own, strerror(errno));
        }
        own_walk(dir, &o);
    }
    Buf b = { 0 };
    buf_putf(&b, "Your own folder is %s\n"
             "- %s/knowledge: what the user put there for you to work from\n"
             "- %s/notes: your notes from earlier chats. To remember something for later chats, "
             "write it to a file in there (write_file or edit_file, if you have them; the user approves it).\n"
             "- %s/chats: your earlier chats and pictures (read only; search with search_text)\n\n",
         own, own, own, own);
    if (!o.rows.n)
        buf_puts(&b, "It is still empty.");
    else {
        buf_putf(&b, "%d file(s):", o.rows.n);
        for (int i = 0; i < o.rows.n && i < 300; i++)
            buf_putf(&b, "\n%s", o.rows.v[i]);
        if (o.rows.n > 300)
            buf_putf(&b, "\n… and %d more; use list_folder", o.rows.n - 300);
    }
    list_free(&o.rows);
    *outcome = "ok";
    return buf_take(&b);
}

/* ---- writing: shown to you first, then done ---- */
#define SHOWN_MAX 200000            /* bytes of a change that are shown (the question scrolls) */
/* What you are shown before saying yes: a new file's start, or the change as diff -U1 shows it */
static char *change_summary(const char *path, const char *old, const char *new, const Rules *r)
{
    Buf b = { 0 };
    write_warnings(path, r, &b);
    if (b.len)
        buf_add(&b, "\n", 1);
    if (!old) {
        int lines = 1;
        for (const char *p = new; *p; p++)
            lines += *p == '\n';
        buf_putf(&b, "NEW FILE: %s\n%d lines, %zu bytes\n\n", path, lines, strlen(new));
        const char *p = new;
        for (int i = 0; b.len < SHOWN_MAX && *p; i++) {
            size_t n = strcspn(p, "\n");
            if (i)
                buf_add(&b, "\n", 1);
            buf_add(&b, p, n);
            p += n + (p[n] == '\n');
        }
        if (*p)
            buf_putf(&b, "\n… (%zu bytes more, not shown)", strlen(p));
        return buf_take(&b);
    }
    /* the two into files of ours, diff between them */
    const char *run = getenv("XDG_RUNTIME_DIR");
    char a[1200], z[1200];
    snprintf(a, sizeof a, "%s/aicovesx-diff-%d-a", run && *run ? run : "/tmp", (int) getpid());
    snprintf(z, sizeof z, "%s/aicovesx-diff-%d-b", run && *run ? run : "/tmp", (int) getpid());
    const char *texts[] = { old, new }, *names[] = { a, z };
    for (int k = 0; k < 2; k++) {
        int fd = open(names[k], O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) {
            size_t len = strlen(texts[k]);
            ssize_t w = write(fd, texts[k], len);
            (void) w;
            if (len)                    /* split("\n") sees a last line without one */
                (void) !write(fd, "\n", 1);
            close(fd);
        }
    }
    char *out = NULL;
    char *argv[] = { "diff", "-U1", a, z, NULL };
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out);
    unlink(a);
    unlink(z);
    int added = 0, removed = 0, n = 0, left = 0;
    Buf shown = { 0 };
    const char *p = out ? out : "";
    for (int skip = 0; *p;) {           /* the two lines naming the files go */
        size_t len = strcspn(p, "\n");
        if (skip < 2 && (!strncmp(p, "---", 3) || !strncmp(p, "+++", 3))) {
            skip++;
            p += len + (p[len] == '\n');
            continue;
        }
        if (*p == '+')
            added++;
        else if (*p == '-')
            removed++;
        if (shown.len < SHOWN_MAX) {        /* all of it, whole lines: what isn't seen isn't agreed to */
            if (n)
                buf_add(&shown, "\n", 1);
            buf_add(&shown, p, len);
        } else {
            left++;
        }
        n++;
        p += len + (p[len] == '\n');
    }
    free(out);
    buf_putf(&b, "CHANGE: %s\n%d lines added, %d removed (the old version is kept)\n\n%s", path, added, removed,
         shown.s ? shown.s : "");
    if (left)
        buf_putf(&b, "\n… (%d lines more, not shown)", left);
    free(shown.s);
    return buf_take(&b);
}

static int save(const char *path, const char *old, const char *new, int *no_backup)
{
    *no_backup = 0;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = 0;
        if (sx_mkdirs(dir, 0755) != 0)
            return errno ? errno : EIO;
    }
    mode_t mode = 0644;
    if (old) {                          /* the old version is kept first: no backup, no change */
        *no_backup = 1;                 /* till it's written */
        struct stat st;
        if (stat(path, &st) == 0)
            mode = st.st_mode & 0777;       /* a script stays one you can run */
        const char *sh = getenv("XDG_STATE_HOME");
        char keep[PATH_MAX], to[PATH_MAX], when[32];
        int n = sh && *sh ? snprintf(keep, sizeof keep, "%s/aicovesx/access-backups", sh)
                          : snprintf(keep, sizeof keep, "%s/.local/state/aicovesx/access-backups", home());
        if (n < 0 || (size_t) n >= sizeof keep)
            return ENAMETOOLONG;
        if (sx_mkdirs(keep, 0700) != 0)
            return errno ? errno : EIO;
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
        int bfd = -1;
        for (int k = 1; bfd < 0 && k < 100; k++) {     /* the same name in the same second: -2, -3 … */
            n = k == 1 ? snprintf(to, sizeof to, "%s/%s-%s", keep, when, file_name(path))
                       : snprintf(to, sizeof to, "%s/%s-%d-%s", keep, when, k, file_name(path));
            if (n < 0 || (size_t) n >= sizeof to)
                return ENAMETOOLONG;
            bfd = open(to, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (bfd < 0 && errno != EEXIST)
                return errno;
        }
        if (bfd < 0)
            return EEXIST;
        size_t ol = strlen(old);
        ssize_t bw = write(bfd, old, ol);
        int berr = bw == (ssize_t) ol ? 0 : errno ? errno : EIO;
        if (close(bfd) != 0 && !berr)
            berr = errno;
        if (berr) {
            unlink(to);
            return berr;
        }
        *no_backup = 0;
    }
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof tmp, "%s.aicovesx-new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0)
        return errno;
    size_t len = strlen(new);
    ssize_t w = write(fd, new, len);
    int err = w == (ssize_t) len ? 0 : errno ? errno : EIO;
    if (close(fd) != 0 && !err)
        err = errno;
    if (!err && rename(tmp, path) != 0)
        err = errno;
    if (err)
        unlink(tmp);
    return err;
}

struct FilesWrite {
    Persona p;                      /* the name and folder are all that's used */
    char path[PATH_MAX], what[16];
    char *old, *new;                /* old NULL: a new file */
};

static FilesWrite *prepare_change(const Persona *p, const char *given, const char *text, const char *what, char **answer,
                                  char **title, char **message)
{
    Rules r;
    rules(p, &r);
    char path[PATH_MAX];
    real(given, path, sizeof path);
    char *refusal = why_not_write(path, &r);
    if (refusal) {
        rules_free(&r);
        log_call(p, what, path, "refused");
        *answer = refusal;
        return NULL;
    }
    char *old = NULL;
    struct stat st;
    if (lstat(path, &st) == 0) {
        char *note;
        old = read_text(path, 0, &note);
        if (!old) {
            rules_free(&r);
            log_call(p, what, path, "failed");
            *answer = note;
            return NULL;
        }
        free(note);
    }
    char *new = dashes_file(path, old, text);       /* no long dashes in what it writes */
    if (!new) {
        rules_free(&r);
        free(old);
        *answer = strdup("Out of memory.");
        return NULL;
    }
    if (old && !strcmp(old, new)) {
        rules_free(&r);
        free(old);
        free(new);
        *answer = fmt("%s already has exactly this text; nothing to do.", path);
        return NULL;
    }
    if (strlen(new) > MAX_BYTES) {
        rules_free(&r);
        free(old);
        free(new);
        *answer = fmt("Too big: a file written this way can have at most %d MB.", MAX_BYTES / 1000000);
        return NULL;
    }
    FilesWrite *w = calloc(1, sizeof *w);
    if (!w) {
        rules_free(&r);
        free(old);
        free(new);
        *answer = strdup("Out of memory.");
        return NULL;
    }
    snprintf(w->p.name, sizeof w->p.name, "%s", p->name);
    snprintf(w->p.dir, sizeof w->p.dir, "%s", p->dir);
    snprintf(w->path, sizeof w->path, "%s", path);
    snprintf(w->what, sizeof w->what, "%s", what);
    w->old = old;
    w->new = new;
    *title = fmt("%s wants to write a file", p->name);
    *message = change_summary(path, old, new, &r);
    rules_free(&r);
    return w;
}

char *files_commit(FilesWrite *w, int yes)
{
    char *answer;
    if (!yes) {
        log_call(&w->p, w->what, w->path, "declined");
        answer = fmt("The user did not approve writing %s. Nothing was changed. Don't try again unless the user asks.", w->path);
    } else {
        /* What was approved is what is written: the file must not have changed while the question was open. */
        struct stat st;
        char *now = NULL, *note = NULL;
        if (lstat(w->path, &st) == 0)
            now = read_text(w->path, 0, &note);
        free(note);
        Rules r;
        rules(&w->p, &r);
        char *refusal = why_not_write(w->path, &r);
        rules_free(&r);
        int same = (!now && !w->old) || (now && w->old && !strcmp(now, w->old));
        free(now);
        if (!same || refusal) {
            free(refusal);
            log_call(&w->p, w->what, w->path, "failed");
            answer = fmt("%s changed while the question was open. Nothing was written; read it again.", w->path);
        } else {
            int no_backup;
            int err = save(w->path, w->old, w->new, &no_backup);
            if (err) {
                log_call(&w->p, w->what, w->path, "failed");
                answer = no_backup ? fmt("Nothing was written: the old version of %s couldn't be kept (%s).", w->path,
                                         strerror(err))
                                   : fmt("Can't write %s: %s.", w->path, strerror(err));
            } else {
                int lines = 1;
                for (const char *c = w->new; *c; c++)
                    lines += *c == '\n';
                log_call(&w->p, w->what, w->path, "written");
                answer = fmt("Written: %s (%d lines).%s", w->path, lines, w->old ? " The old version was kept." : "");
            }
        }
    }
    free(w->old);
    free(w->new);
    free(w);
    return answer;
}

/* ---- the tools as the model sees them ---- */
SxJson *files_tools(const char *files)
{
    if (!files || (strcmp(files, "own") && strcmp(files, "read") && strcmp(files, "write")))
        return NULL;
    SxJson *t = sx_json_parse(READ_TOOLS, (size_t) -1, NULL);
    if (!strcmp(files, "own") || !strcmp(files, "write")) {
        SxJson *w = sx_json_parse(WRITE_TOOLS, (size_t) -1, NULL);
        for (size_t i = 0; i < sx_json_len(w); i++) {
            char *s = sx_json_write(sx_json_at(w, i), 0);
            sx_json_push(t, s ? sx_json_parse(s, (size_t) -1, NULL) : sx_json_new_object());
            free(s);
        }
        sx_json_free(w);
    }
    return t;
}

SxJson *files_look_tool(const char *files)
{
    if (!files || (strcmp(files, "own") && strcmp(files, "read") && strcmp(files, "write")))
        return NULL;
    return sx_json_parse(LOOK_TOOL, (size_t) -1, NULL);
}

static const char *const NAMES[] = { "look_at_picture", "list_folder", "read_file", "find_files", "search_text", "my_folder",
                                     "write_file", "edit_file", NULL };

int files_is_tool(const char *name)
{
    for (int i = 0; name && NAMES[i]; i++)
        if (!strcmp(name, NAMES[i]))
            return 1;
    return 0;
}

int files_is_write(const char *name)
{
    return name && (!strcmp(name, "write_file") || !strcmp(name, "edit_file"));
}

static int allowed(const Persona *p, const char *name)
{
    if (!strcmp(p->files, "own") || !strcmp(p->files, "write"))
        return files_is_tool(name);
    if (!strcmp(p->files, "read"))
        return files_is_tool(name) && !files_is_write(name);
    return 0;
}

/* the arguments as an object, or NULL and why */
static SxJson *args_of(const char *arguments, char **why)
{
    SxJson *a = sx_json_parse(arguments && *arguments ? arguments : "{}", (size_t) -1, NULL);
    if (!a || !sx_json_is(a, SX_JSON_OBJECT)) {
        sx_json_free(a);
        *why = strdup("The arguments were not valid JSON. Call the tool again with proper arguments.");
        return NULL;
    }
    return a;
}

/* a text argument (a number is taken as its digits), NULL when it isn't there */
static const char *text_arg(SxJson *a, const char *key, char *buf, size_t n)
{
    SxJson *v = sx_json_get(a, key);
    if (!v || sx_json_is(v, SX_JSON_NULL))
        return NULL;
    const char *s = sx_json_str(v);
    if (s)
        return s;
    snprintf(buf, n, "%lld", (long long) sx_json_int(v, 0));
    return buf;
}

/* a whole number (int()): missing → dflt; "or" fallback when 0/None (or_dflt) */
static int int_arg(SxJson *a, const char *key, long dflt, int zero_is_unset, long *out, char **why, const char *name)
{
    SxJson *v = sx_json_get(a, key);
    if (!v || sx_json_is(v, SX_JSON_NULL)) {
        *out = dflt;
        return 1;
    }
    const char *s = sx_json_str(v);
    long n;
    if (s) {
        char *end;
        n = strtol(s, &end, 10);
        while (*end == ' ')
            end++;
        if (!*s || *end) {
            *why = fmt("Wrong argument for %s: invalid literal for int() with base 10: '%s'.", name, s);
            return 0;
        }
    } else
        n = (long) sx_json_int(v, 0);
    *out = zero_is_unset && !n ? dflt : n;
    return 1;
}

static char *missing(const char *key, const char *name)
{
    return fmt("Missing argument '%s' for %s.", key, name);
}

char *files_run(const Persona *p, const char *name, const char *arguments)
{
    if (!allowed(p, name))
        return fmt("There is no tool called %s for you.", name);
    char *why = NULL;
    SxJson *a = args_of(arguments, &why);
    if (!a)
        return why;
    Rules r;
    rules(p, &r);
    const char *outcome = "ok";
    char *text = NULL, b1[64], b2[64], b3[64];
    char rp[PATH_MAX];
    if (!strcmp(name, "list_folder")) {
        const char *path = text_arg(a, "path", b1, sizeof b1);
        if (!path)
            text = missing("path", name);
        else {
            text = do_list(path, &r, &outcome);
            real(path, rp, sizeof rp);
            log_call(p, "list", rp, outcome);
        }
    } else if (!strcmp(name, "read_file")) {
        const char *path = text_arg(a, "path", b1, sizeof b1);
        long start, max;
        if (!path)
            text = missing("path", name);
        else if (!int_arg(a, "start_line", 1, 0, &start, &why, name) || !int_arg(a, "max_lines", 300, 1, &max, &why, name))
            text = why;
        else {
            text = do_read(path, start, max, &r, &outcome);
            real(path, rp, sizeof rp);
            log_call(p, "read", rp, outcome);
        }
    } else if (!strcmp(name, "find_files")) {
        const char *folder = text_arg(a, "folder", b1, sizeof b1), *nm = text_arg(a, "name", b2, sizeof b2);
        if (!folder)
            text = missing("folder", name);
        else if (!nm)
            text = missing("name", name);
        else {
            text = do_find(folder, nm, &r, &outcome);
            real(folder, rp, sizeof rp);
            log_call(p, "find", rp, outcome);
        }
    } else if (!strcmp(name, "search_text")) {
        const char *folder = text_arg(a, "folder", b1, sizeof b1), *tx = text_arg(a, "text", b2, sizeof b2),
                   *nm = text_arg(a, "name", b3, sizeof b3);
        if (!folder)
            text = missing("folder", name);
        else if (!tx)
            text = missing("text", name);
        else {
            text = do_search(folder, tx, nm && *nm ? nm : "*", &r, &outcome);
            real(folder, rp, sizeof rp);
            log_call(p, "search", rp, outcome);
        }
    } else if (!strcmp(name, "my_folder")) {
        text = do_own(&r, &outcome);
        log_call(p, "own folder", *r.own ? r.own : "-", outcome);
    } else
        text = fmt("There is no tool called %s for you.", name);
    rules_free(&r);
    sx_json_free(a);
    return text ? text : strdup("");
}

FilesWrite *files_prepare(const Persona *p, const char *name, const char *arguments, char **answer,
                          char **title, char **message)
{
    *answer = *title = *message = NULL;
    if (!allowed(p, name)) {
        *answer = fmt("There is no tool called %s for you.", name);
        return NULL;
    }
    char *why = NULL;
    SxJson *a = args_of(arguments, &why);
    if (!a) {
        *answer = why;
        return NULL;
    }
    char b1[64], b2[64], b3[64];
    const char *path = text_arg(a, "path", b1, sizeof b1);
    FilesWrite *w = NULL;
    if (!strcmp(name, "write_file")) {
        const char *content = text_arg(a, "content", b2, sizeof b2);
        if (!path)
            *answer = missing("path", name);
        else if (!content)
            *answer = missing("content", name);
        else
            w = prepare_change(p, path, content, "write", answer, title, message);
    } else {
        const char *old_text = text_arg(a, "old_text", b2, sizeof b2), *new_text = text_arg(a, "new_text", b3, sizeof b3);
        if (!path)
            *answer = missing("path", name);
        else if (!old_text)
            *answer = missing("old_text", name);
        else if (!new_text)
            *answer = missing("new_text", name);
        else {
            Rules r;
            rules(p, &r);
            char full[PATH_MAX];
            real(path, full, sizeof full);
            char *refusal = why_not_write(full, &r);
            rules_free(&r);
            if (refusal) {
                log_call(p, "edit", full, "refused");
                *answer = refusal;
            } else {
                char *note, *text = read_text(full, 0, &note);
                if (!text)
                    *answer = note;
                else {
                    free(note);
                    int count = 0;
                    size_t ol = strlen(old_text);
                    for (const char *c = text; ol && (c = strstr(c, old_text)); c += ol)
                        count++;
                    if (count != 1)
                        *answer = fmt("old_text was found %d times in %s; it has to be there exactly once. "
                                      "Read the file and copy the text exactly, with enough lines around it.", count, full);
                    else {
                        const char *at = strstr(text, old_text);
                        char *changed = fmt("%.*s%s%s", (int) (at - text), text, new_text, at + ol);
                        w = prepare_change(p, full, changed, "write", answer, title, message);
                        free(changed);
                    }
                    free(text);
                }
            }
        }
    }
    sx_json_free(a);
    return w;
}

char *files_look(const Persona *p, const char *arguments, char *path, size_t n)
{
    char *why = NULL, b1[64], rp[PATH_MAX];
    *path = 0;
    if (!allowed(p, "look_at_picture"))
        return strdup("Not allowed: you have no access to files.");
    SxJson *a = args_of(arguments, &why);
    if (!a)
        return why;
    const char *given = text_arg(a, "path", b1, sizeof b1), *outcome = "refused";
    if (!given) {
        why = missing("path", "look_at_picture");
    } else {
        Rules r;
        rules(p, &r);
        real(given, rp, sizeof rp);
        why = why_not_read(rp, &r);
        rules_free(&r);
        struct stat st;
        if (!why) {
            outcome = "failed";
            if (stat(rp, &st) != 0)
                why = fmt("There is no file %s.", rp);
            else if (!S_ISREG(st.st_mode) || !sx_pic_is_picture(rp))
                why = fmt("%s is not a picture.", rp);
            else
                outcome = "ok", snprintf(path, n, "%s", rp);
        }
        log_call(p, "look", rp, outcome);
    }
    sx_json_free(a);
    return why;
}

char *files_describe(const char *name, const char *arguments)
{
    SxJson *a = sx_json_parse(arguments && *arguments ? arguments : "{}", (size_t) -1, NULL);
    static const char *const WHAT[][2] = { { "list_folder", "Looked into" }, { "look_at_picture", "Looked at" }, { "read_file", "Read" },
                                           { "find_files", "Looked for files in" }, { "search_text", "Searched" },
                                           { "my_folder", "Looked into its own folder" }, { "write_file", "Write" },
                                           { "edit_file", "Change" } };
    const char *what = name;
    for (size_t i = 0; i < sizeof WHAT / sizeof WHAT[0]; i++)
        if (!strcmp(name, WHAT[i][0]))
            what = WHAT[i][1];
    const char *target = sx_json_str(sx_json_get(a, "path"));
    if (!target || !*target)
        target = sx_json_str(sx_json_get(a, "folder"));
    if (!target || !*target)
        target = sx_json_str(sx_json_get(a, "topic"));
    Buf b = { 0 };
    buf_putf(&b, "%s %s", what, target ? target : "");
    const char *t = sx_json_str(sx_json_get(a, "text")), *n = sx_json_str(sx_json_get(a, "name"));
    if (!strcmp(name, "search_text") && t && *t)
        buf_putf(&b, " for \"%s\"", t);
    if (!strcmp(name, "find_files") && n && *n)
        buf_putf(&b, " (%s)", n);
    sx_json_free(a);
    char *s = buf_take(&b);
    sx_trim(s);
    return s;
}
