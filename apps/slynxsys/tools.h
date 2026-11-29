/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Tools: the things of this machine you start and stop (local sites, servers, AI helpers),
 * AIcove's tool files, read and run the same way (tools.c). */
#ifndef SYS_TOOLS_H
#define SYS_TOOLS_H

#define TOOL_MAX 48
#define TOOL_BUTTONS 4

typedef struct {
    char id[96];                    /* the file's name without .txt */
    char title[128], desc[512], group[64];
    char start[1024], stop[512], folder[512], address[256];
    int terminal;                   /* start and stop in a terminal window (sudo, questions) */
    char button_label[TOOL_BUTTONS][48], button_cmd[TOOL_BUTTONS][512];
    int n_buttons;
    char not_with[256];             /* other tools stopped before this one starts */
} Tool;

enum { TOOL_UNKNOWN, TOOL_STOPPED, TOOL_STARTING, TOOL_RUNNING };

const char *tools_dir(void);                    /* ~/.config/aicove/tools ($AICOVE_CONFIG/tools) */
int tools_load(Tool *t, int max);               /* by group, then title */
int tool_state(const Tool *t);
int tool_start(const Tool *all, int n, const Tool *t, char *msg, int len);
int tool_stop(const Tool *t, char *msg, int len);
void tool_button(const Tool *t, int i);         /* its extra button: in a terminal window */
void tool_open(const Tool *t);                  /* its address, in the browser */
int tool_log(const Tool *t, char *path, int len);   /* 1: it has one (AIcove's run folder) */
void tool_terminal(const char *script, const char *folder);   /* a terminal window running it, kept until Enter */

#endif
