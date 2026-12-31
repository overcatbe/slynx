/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The news slynxnews has collected, for a persona with "slynxnews: read". slynxnews searches its own list
 * (--search, apps/news/store.c), what the user sees in its window; nothing goes out to the internet for it. The links in
 * the answer may be opened then (main.c given(), jobs.c). */
#define _GNU_SOURCE
#include "newstool.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char TOOLS_JSON[] =
    "[{\"type\": \"function\", \"function\": {\"name\": \"read_slynxnews\", \"description\": \"Searches the news collected on this computer, always fresh, each with its date. Use it for every question about news. Open a link for the whole article. Name the medium of each story.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"words\": {\"type\": \"string\", \"description\": \"Only news with these words. Leave out for the newest of everything.\"}, \"category\": {\"type\": \"string\", \"description\": \"Only this category, e.g. Science. Leave out for all.\"}, \"days\": {\"type\": \"integer\", \"description\": \"Only the last days: 1 is today. Leave out for all.\"}}, \"required\": []}}}]";

SxJson *news_tools(int on)
{
    return on ? sx_json_parse(TOOLS_JSON, (size_t) -1, NULL) : NULL;
}

int news_is_tool(const char *name)
{
    return name && !strcmp(name, "read_slynxnews");
}

typedef struct {
    char words[400], cat[100], days[16], bytes[16];
    void (*done)(char *result, const char *note, void *data);
    void *data;
} Ask;

/* half of the context at most, so there's room for the articles it opens; a token is about 3 bytes here */
static void asked(const char *args, int n_ctx, int used, Ask *k)
{
    int all = n_ctx > 0 ? n_ctx : 8192, room = all / 2, left = all * 13 / 20 - used;
    room = left < room ? left : room;
    snprintf(k->bytes, sizeof k->bytes, "%d", 3 * (room < 1000 ? 1000 : room));
    SxJson *a = sx_json_parse(args && *args ? args : "{}", (size_t) -1, NULL);
    long long days = sx_json_int(sx_json_get(a, "days"), 0);
    snprintf(k->words, sizeof k->words, "%s", sx_json_str_or(sx_json_get(a, "words"), ""));
    snprintf(k->cat, sizeof k->cat, "%s", sx_json_str_or(sx_json_get(a, "category"), ""));
    snprintf(k->days, sizeof k->days, "%lld", days < 0 ? 0 : days > 3650 ? 3650 : days);
    sx_json_free(a);
}

#define ARGV(k) { "slynxnews", "--search", "--most", "1000000", "--best-voted", "--bytes", (k)->bytes, \
                  "--days", (k)->days, "--category", (k)->cat, "--", (k)->words, NULL }

static char *answer(int code, const char *out)
{
    if (code == 127)
        return strdup("slynxnews isn't installed: no news here.");
    return strdup(out && *out ? out : "slynxnews didn't answer.");
}

static void answered(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Ask *k = data;
    char note[600];
    snprintf(note, sizeof note, "slynxnews%s%s%s%s", *k->cat ? ", " : "", k->cat, *k->words ? ": " : "", k->words);
    k->done(answer(code, out), note, k->data);
    free(k);
}

void news_run(SxApp *app, const char *args, int n_ctx, int used, void (*done)(char *result, const char *note, void *data), void *data)
{
    Ask *k = calloc(1, sizeof *k);
    if (k) {
        asked(args, n_ctx, used, k);
        k->done = done;
        k->data = data;
        char *argv[] = ARGV(k);
        if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, answered, k) >= 0)
            return;
        free(k);
    }
    done(answer(1, NULL), "slynxnews", data);
}

char *news_run_now(const char *args, int n_ctx)
{
    Ask k = { 0 };
    asked(args, n_ctx, 0, &k);
    char *argv[] = ARGV(&k), *out = NULL;
    int code = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out);
    char *r = answer(code, out);
    sx_run_free(out);
    return r;
}
