/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The AI check (aicheck.c): each server, or each model, started and asked something small */
#ifndef SYS_AICHECK_H
#define SYS_AICHECK_H
#include <stddef.h>

/* the servers, as the Check tab lists them: their check's id */
#define AICHECK_LLAMA "llama.cpp"
#define AICHECK_SD "stable-diffusion.cpp"
#define AICHECK_WHISPER "whisper.cpp"
#define AICHECK_VOICE "voice"
#define AICHECK_SEARCH "searxng"

/* PARTLY: it answers, one thing doesn't (tools); OLD: failed, an update of the server helps; NONE: nothing here to check */
enum { AICHECK_FAILED, AICHECK_PARTLY, AICHECK_OK, AICHECK_OLD, AICHECK_NONE };

typedef struct {
    char id[128];
    int done, result, secs;
    char why[300], picture[1200], what[200];    /* what: the model or server it was checked with */
    char log[1200];                     /* not OK: what the server said meanwhile, kept ("" nothing) */
} AiCheck;

/* slynxsys --ai check [--models | --all] [ID …]: no IDs, the servers (--models: the models, --all: both); a line each,
 * keeps each result in ~/.cache/slynx/ai-check.json as soon as it's there. 0 all fine */
int aicheck_main(int argc, char **argv);

/* the last results (the file), the one being checked now ("" none) and its process (0 none) */
int aicheck_results(AiCheck *out, int max, char *running, size_t rn, int *pid);
/* a result in words: ✔ 41 s, ! 12 s · why, ↑ why (too old), ✘ why, – why (nothing here); 0 fine, 1 partly, 2 red */
int aicheck_line(const AiCheck *c, char *out, size_t n);
const AiCheck *aicheck_find(const AiCheck *all, int n, const char *id);
/* the model checks' ids: "chat:<launcher>", a helper's tool id */
void aicheck_chat_id(const char *launcher, char *out, size_t n);
/* this machine's models, as a check takes them: ids, names, kinds (TOOL_KIND_*, 0 a chat model); how many */
int aicheck_models(char (*ids)[128], char (*names)[200], int *kinds, int max);
#endif
