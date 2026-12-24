/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The sockets of AIchatSX: aichatsx.sock (sessions write, read, wait, leave; other PCs link)
 * and Claude Code's inbox sockets (cc-socks/<pid>.sock). */
#ifndef AICHAT_HUB_H
#define AICHAT_HUB_H
#include "slynx.h"

/* a request; the answer (malloc'd) goes back.
 * what: "say", "read", "leave", "show", "ping".
 * pid: Claude session PID (or 0); id: ANTIGRAVITY_CONVERSATION_ID / --id (or ""). */
typedef char *(*HubAsked)(const char *what, int pid, const char *id, const char *text, int *ok);

/* a waiting session (aichatsx --wait): takes ownership of fd on return 1 (else hub closes fd) */
typedef int (*HubWait)(int fd, const char *id, const char *name, int pid);

/* a read-only link subscriber (aichatsx --stream, only from below sshd): takes ownership of fd on return 1 */
typedef int (*HubStream)(int fd);

int hub_parent(int pid);                                /* 0: none */
int hub_listen(SxApp *app, HubAsked asked, HubWait waited, HubStream streamed);
int hub_ask(const char *what, const char *id, const char *text, char **answer);
int hub_wait(const char *id, const char *name, char **out);   /* 1 got text, 0 closed empty, -1 no window */
int hub_wait_push(SxApp *app, int *fd, const char *text);     /* writes text and closes *fd */
int hub_stream_open(void);                                    /* fd reading GUI stream, or -1 */
int hub_inbox(int pid, char *out, size_t n);
int hub_deliver(int pid, const char *text);
#endif
