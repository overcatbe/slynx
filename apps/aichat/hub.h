/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The sockets of AIchatSX: aichatsx.sock (CLI sessions wait, say, read, leave; other PCs stream)
 * and slynxterm direct-order sockets (slynxterm/<pid>.sock). */
#ifndef AICHAT_HUB_H
#define AICHAT_HUB_H
#include "slynx.h"

/* a request; the answer (malloc'd) goes back.
 * what: "say", "read", "leave", "show", "ping", "job" (a persona's job in AIcoveSX is done; text: JSON).
 * id: explicit --id, $AICHATSX_ID, $ANTIGRAVITY_CONVERSATION_ID, or enclosing terminal ID. */
typedef char *(*HubAsked)(const char *what, const char *id, const char *text, int *ok);

/* a waiting session (aichatsx --wait): takes ownership of fd on return 1 (else hub closes fd) */
typedef int (*HubWait)(int fd, const char *id, const char *name, int pid);

/* a read-only link subscriber (aichatsx --stream, only from below sshd): takes ownership of fd on return 1 */
typedef int (*HubStream)(int fd);

/* the chat of one slynxedit window (its PID), a socket of its own: aichatsx --code KEY. Before anything else here */
void hub_code(int key);
/* a request for that slynxedit: {"do":…}; the answer (malloc'd). 1 done, 0 refused, -1 not there */
int hub_editor(SxJson *ask, char **answer);
int hub_parent(int pid);                                /* 0: none */
int hub_listen(SxApp *app, HubAsked asked, HubWait waited, HubStream streamed);
int hub_ask(const char *what, const char *id, const char *text, char **answer);
int hub_wait(const char *id, const char *name, char **out);   /* 1 got text, 0 stopped/replaced, -1 parent gone, 2 --code: slynxedit closed */
void hub_gone(void);                                          /* the end of a --code window: its socket away */
int hub_wait_push(SxApp *app, int *fd, const char *text);     /* writes text and closes *fd */
void hub_wait_stop(SxApp *app, int *fd);                      /* signals --wait to exit without retry and closes *fd */
int hub_stream_open(void);                                    /* fd reading GUI stream, or -1 */
int hub_term_for(int pid);                                    /* ancestor slynxterm PID, or 0 */
int hub_terms(int *pids, int max);                            /* live slynxterm PIDs from runtime sockets */
int hub_term_has_agent(int term_pid);                         /* 1 non-shell in foreground, 0 shell only or none */
int hub_term_send(int term_pid, const char *text);            /* inject direct order into slynxterm PTY */
#endif
