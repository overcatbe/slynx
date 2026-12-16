/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tools: the things of this machine you start and stop (local sites, servers, AI helpers): one
 * small text file each in ~/.config/slynx/tools, read and run here (tools.c), made and edited in
 * the Tool window (tooldlg.c). */
#ifndef SYS_TOOLS_H
#define SYS_TOOLS_H
#include <stddef.h>

#define TOOL_MAX 48
#define TOOL_BUTTONS 5

typedef struct {
    char id[96];                    /* the file's name without .txt */
    char title[128], desc[512], group[64];
    char start[1024], stop[512], folder[512], address[256];
    int terminal;                   /* start and stop in a terminal window (sudo, questions) */
    char button_label[TOOL_BUTTONS][48], button_cmd[TOOL_BUTTONS][512];
    int n_buttons;
    char not_with[256];             /* other tools stopped before this one starts */
    int stop_all;                   /* Stop all stops it too (stop_everything: yes) */
    int not_with_model;             /* never on together with a model loaded here (not_with_model: yes) */
    char extra[2048];               /* lines we don't know: kept as they are */
    char remote[64];                /* another machine's helper (remote.c): started there, a tunnel here */
    int built;                      /* made by slynxsys from the AI settings (aiservers.c), no file */
} Tool;

enum { TOOL_UNKNOWN, TOOL_STOPPED, TOOL_STARTING, TOOL_RUNNING };
/* the AI helpers' kinds (by the start of a tool's id: "pictures-qwen", "whisper" …) */
enum { TOOL_KIND_NONE, TOOL_KIND_PICTURES, TOOL_KIND_VOICE, TOOL_KIND_LISTEN, TOOL_KIND_SEARCH, TOOL_N_KINDS };
int tool_kind(const char *id);                  /* TOOL_KIND_NONE: not an AI helper */
const char *const *tool_kind_prefixes(int kind);   /* its id starts, NULL-ended */
/* the idle stop of a kept AI helper started here: tool_used when it's used (another machine's: no-op);
 * tool_idle_watch 0: the next start gets none (started for another machine: that one stops it) */
void tool_used(const Tool *t);
extern int tool_idle_watch;

const char *tools_dir(void);                    /* ~/.config/slynx/tools */
void tools_loras_dir(char *out, size_t n);      /* the LoRA folder: ~/AIcoveSX/personas ($SLYNX_LORAS) */
int tools_load(Tool *t, int max);               /* by group, then title */
/* written into its file, t->id (empty: a new one, its id made from the name and set; a new name
 * later keeps the file, so its run state stays its own). 1 done, else msg says why */
int tool_save(Tool *t, char *msg, int len);
int tool_delete(const Tool *t);
int tool_state(const Tool *t);
int tool_start(const Tool *all, int n, const Tool *t, char *msg, int len);
int tool_stop(const Tool *t, char *msg, int len);
void tool_button(const Tool *t, int i);         /* its extra button: in a terminal window */
void tool_open(const Tool *t);                  /* its address, in the browser */
int tool_log(const Tool *t, char *path, int len);   /* 1: it has one */
void tool_terminal(const char *script, const char *folder);   /* a terminal window running it, kept until Enter */
/* GPU room (gpufit.c): a helper that takes GPU memory here; what's in the way of one that starts
 * (self, NULL the chat model) steps aside by the choice (Auto, together, one at a time); turns: it
 * takes turns with the chat model whatever the choice (marked never-together) */
int gpu_user(const Tool *t);
int tools_make_room(const Tool *all, int n, const Tool *self, long long need, int turns, char *busy, size_t bn);
int tools_room_for_model(long long need, char *busy, size_t bn);     /* before the chat model loads here */
/* busy: a program waits for this helper's answer (tool_busy 1 before, 0 after): never stopped for room */
void tool_busy(const Tool *t, int on);
int tool_is_busy(const Tool *t);
/* Stop all: the model (here, or another machine's through the tunnel) and every tool marked
 * stop_everything that runs; msg says what went. 1 something stopped */
int tools_stop_all(char *msg, int len);

#endif
