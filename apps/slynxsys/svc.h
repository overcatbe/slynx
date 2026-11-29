/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The system's services, whatever starts them (svc.c): Slackware's rc.d, SysV init.d, OpenRC,
 * runit, s6, FreeBSD's and OpenBSD's rc, systemd. Read as you; changed by slynx-roothelper. */
#ifndef SYS_SVC_H
#define SYS_SVC_H

#define SVC_MAX 256

enum { SVC_NONE, SVC_SLACKWARE, SVC_SYSV, SVC_OPENRC, SVC_RUNIT, SVC_S6, SVC_FREEBSD, SVC_OPENBSD, SVC_SYSTEMD };
enum { RUN_UNKNOWN, RUN_NO, RUN_YES };

typedef struct {
    char name[64];                  /* as its system calls it: "sshd", "rc.sshd", "sshd.service" */
    char desc[160];
    int enabled;                    /* starts at boot */
    int running;                    /* RUN_* */
} Svc;

int svc_system(void);                       /* SVC_* of this machine */
const char *svc_system_name(int sys);       /* "Slackware's rc.d", "systemd" … */
int svc_list(Svc *out, int max);            /* sorted by name */
int svc_valid_name(const char *name);       /* letters, digits, . _ - @ : nothing a shell or a path could use */

#endif
