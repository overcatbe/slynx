/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Why an AI server failed: its own error, in our words. REASONS is the list: a new one is a line there (and a text
 * in WORDS when none fits). Every text to look for is from the servers' source or a log, as they write it. Nothing
 * found: the log's last error line as it is. */
#define _GNU_SOURCE
#include "aiwhy.h"
#include "slynx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W_FUNCTION, W_MODEL, W_OPTION, W_PORT, W_VRAM, W_MEMORY, W_MISSING, W_DAMAGED };

/* the first one found counts: the cause before what follows from it */
static const struct {
    const char *said, *not;             /* a line with said, without not */
    int why;
} REASONS[] = {
    { "unknown function '", NULL, W_FUNCTION },                     /* sd-server: a DGL script newer than it */
    { "unknown model architecture", NULL, W_MODEL },                /* llama.cpp: a model newer than it */
    { "unknown pre-tokenizer type", NULL, W_MODEL },
    { "error: unknown argument:", NULL, W_OPTION },                 /* sd-server, whisper-server */
    { "error: invalid argument:", NULL, W_OPTION },                 /* llama-server */
    { "couldn't bind", NULL, W_PORT },                              /* llama-server, whisper-server */
    { "failed to listen on:", NULL, W_PORT },                       /* sd-server */
    { "ErrorOutOfDeviceMemory", NULL, W_VRAM },                     /* Vulkan */
    { "Device memory allocation of size", NULL, W_VRAM },
    { "Requested buffer size exceeds device", NULL, W_VRAM },
    { "failed to allocate Vulkan", NULL, W_VRAM },                  /* ggml: "failed to allocate Vulkan0 buffer …" */
    { "failed to allocate CUDA", NULL, W_VRAM },
    { "out of memory", "retrying", W_MEMORY },
    { "failed to allocate", "pinned", W_MEMORY },                   /* (pinned memory: only slower) */
    { "No such file or directory", NULL, W_MISSING },
    { "failed to open '", NULL, W_MISSING },                        /* whisper-server */
    { "invalid magic", NULL, W_DAMAGED },                           /* llama.cpp: not a GGUF file */
    { "bad magic", NULL, W_DAMAGED },                               /* whisper.cpp */
    { "cannot read model family", NULL, W_DAMAGED },                /* sd-server */
};

static const char *const WORDS[] = {
    [W_FUNCTION] = N_("server too old, please update"),
    [W_MODEL] = N_("server too old for this model, please update"),
    /* TRANSLATORS: an AI server was started with an option that doesn't exist; the option follows */
    [W_OPTION] = N_("unknown option"),
    [W_PORT] = N_("another program uses the port"),
    [W_VRAM] = N_("not enough graphics memory"),
    [W_MEMORY] = N_("not enough memory"),
    [W_MISSING] = N_("a model file is missing"),
    [W_DAMAGED] = N_("a model file is damaged or incomplete"),
};

/* a line of a log without what's around its words: "0.00.032.130 E ", "[E] " before, " --- main.cpp:346" after */
static void plain(const char *s, size_t len, char *out, size_t n)
{
    size_t digits = strspn(s, "0123456789.");
    if (digits > 8 && digits + 3 < len && s[digits] == ' ' && s[digits + 2] == ' ')
        s += digits + 3, len -= digits + 3;
    else if (len > 4 && s[0] == '[' && s[2] == ']' && s[3] == ' ')
        s += 4, len -= 4;
    while (len && *s == ' ')
        s++, len--;
    snprintf(out, n, "%.*s", (int) (len < n ? len : n - 1), s);
    char *where = strstr(out, " --- ");
    if (where)
        *where = 0;
    size_t l = strlen(out), k = l;      /* cut inside a letter: without it */
    while (k && (out[k - 1] & 0xc0) == 0x80)
        k--;
    if (k && (out[k - 1] & 0x80)) {
        unsigned char c = (unsigned char) out[k - 1];
        size_t need = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
        if (l - (k - 1) < need)
            out[k - 1] = 0;
    }
}

static int is_error(const char *s, size_t len)
{
    char l[400];
    snprintf(l, sizeof l, "%.*s", (int) (len < sizeof l ? len : sizeof l - 1), s);
    if (strstr(l, "exiting due to"))    /* llama-server's last words: the reason is above them */
        return 0;
    return !strncmp(l, "[E] ", 4) || strstr(l, " E ") || strcasestr(l, "error") || strcasestr(l, "failed");
}

int ai_why(const char *said, int old, char *out, size_t n)
{
    char detail[200];
    *out = 0;
    if (!said)
        return 0;
    for (size_t i = 0; i < sizeof REASONS / sizeof *REASONS; i++)
        for (const char *p = said; (p = strstr(p, REASONS[i].said)); p++) {
            const char *line = p, *end = p + strcspn(p, "\r\n");
            while (line > said && line[-1] != '\n')
                line--;
            const char *no = REASONS[i].not ? strstr(line, REASONS[i].not) : NULL;
            if (no && no < end)
                continue;
            int why = REASONS[i].why;
            if (why == W_FUNCTION) {
                const char *q = strchr(p + strlen(REASONS[i].said), '\'');
                plain(p, (size_t) ((q && q < end ? q + 1 : end) - p), detail, sizeof detail);
                snprintf(out, n, "%s · %s", _(WORDS[why]), detail);
                return 1;
            }
            if (why == W_OPTION) {      /* an old server doesn't know ours; else one of the user's own */
                const char *o = p + strlen(REASONS[i].said);
                plain(o, (size_t) (end - o), detail, sizeof detail);
                snprintf(out, n, "%s%s%s %s", old ? _(WORDS[W_FUNCTION]) : "", old ? " · " : "", _(WORDS[why]), detail);
                return old;
            }
            snprintf(out, n, "%s", _(WORDS[why]));
            return why == W_MODEL;
        }
    const char *last = NULL;            /* not in the list: its last error as it is */
    size_t last_len = 0;
    for (const char *p = said; *p;) {
        size_t len = strcspn(p, "\r\n");
        if (len && is_error(p, len))
            last = p, last_len = len;
        p += len;
        p += strspn(p, "\r\n");
    }
    if (last)
        plain(last, last_len, out, n < 200 ? n : 200);
    return 0;
}

char *ai_log_read(const char *path, long from)
{
    enum { MOST = 256 * 1024 };
    FILE *f = fopen(path, "re");
    if (!f)
        return NULL;
    char *s = NULL;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (size >= 0) {
        if (from < 0 || from > size)    /* begun anew since */
            from = 0;
        if (size - from > MOST)
            from = size - MOST;
        s = malloc((size_t) (size - from) + 1);
        size_t got = s && fseek(f, from, SEEK_SET) == 0 ? fread(s, 1, (size_t) (size - from), f) : 0;
        if (s)
            s[got] = 0;
        for (size_t i = 0; i < got; i++)
            if (!s[i])
                s[i] = ' ';             /* a NUL in it: the rest counts too */
    }
    fclose(f);
    return s;
}
