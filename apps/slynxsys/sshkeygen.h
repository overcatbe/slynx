/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → SSH: the New key and Change passphrase windows (sshkeygen.c). */
#ifndef SYS_SSHKEYGEN_H
#define SYS_SSHKEYGEN_H

/* done: a key was made or changed; its .pub file (the page reads its keys again and picks it) */
void sshkey_new_open(void (*done)(const char *pub));
void sshkey_pass_open(const char *pub, void (*done)(const char *pub));

#endif
