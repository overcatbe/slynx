/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper: its parts (main.c hands each its arguments as they came) */
#ifndef SLYNX_ROOTHELPER_H
#define SLYNX_ROOTHELPER_H
int charge_limit(int argc, char **argv);   /* power.c */
int disk(int argc, char **argv);           /* disk.c */
int sys_root(int argc, char **argv);       /* ../slynxsys/svcroot.c: services, browsers, firewall … */
int proc_end(int argc, char **argv);       /* proc.c: Monitor ends another user's process */
int cifs(int argc, char **argv);           /* cifs.c: slynx-mount's smb shares */
int sshd_root(int argc, char **argv);      /* sshd.c: who may log in over SSH, and how */
#endif
