/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper: its parts (main.c hands each its arguments as they came) */
#ifndef SLYNX_ROOTHELPER_H
#define SLYNX_ROOTHELPER_H
int charge_limit(int argc, char **argv);   /* power.c */
int charge_limit_boot(int argc, char **argv); /* power.c: on or off at boot */
int disk(int argc, char **argv);           /* disk.c */
int sys_root(int argc, char **argv);       /* ../slynxsys/svcroot.c: services, browsers, firewall … */
int proc_end(int argc, char **argv);       /* proc.c: Monitor ends another user's process */
int cifs(int argc, char **argv);           /* cifs.c: slynx-mount's smb shares */
int sshd_root(int argc, char **argv);      /* sshd.c: who may log in over SSH, and how */
int keyring_pam(int argc, char **argv);    /* pam.c: the login opens the slynx keyring */
int framecap(int argc, char **argv);       /* framecap.c: Xorg loads slynxcap, or not */
int timezone_set(int argc, char **argv);   /* timezone.c: the computer's time zone */
int xkb_layout(int argc, char **argv);     /* xkb.c: your own keyboard layout in X's folder */
int network(int argc, char **argv);        /* net.c: slynx-net or NetworkManager */
int user_groups(int argc, char **argv);    /* user.c: the asking user's groups */
int user_expiry(int argc, char **argv);    /* user.c: until when password and account are good */
int file_save(int argc, char **argv);      /* file.c: slynxedit saves one file over a private pipe */

/* sshd.c, for the others too: a small file into memory (NULL: not there); one written beside
 * and renamed over, never half */
#include <stddef.h>
#include <sys/types.h>
char *rh_slurp(const char *path, size_t max);
int rh_write_all(int fd, const void *buf, size_t n);
int rh_put(const char *path, const char *text, mode_t mode);
#endif
