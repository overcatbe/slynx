/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-guard: who connects where. Shared by the service (guardd.c) and what it uses (look.c). */
#ifndef SLYNX_GUARD_H
#define SLYNX_GUARD_H

#include <stddef.h>
#include <sys/types.h>

#define GUARD_SOCK "/run/slynx-guard.sock"
#define GUARD_PID "/run/slynx-guard.pid"
#define GUARD_LOG "/var/log/slynx-guard.log"
#define GUARD_Q_OUT 4711                /* nftables hands new outgoing connections here */
#define GUARD_Q_DNS 4712                /* and DNS answers, for the names */

/* the program behind a connection, from the kernel's socket tables and /proc */
typedef struct {
    pid_t pid;
    uid_t uid;
    char exe[256];                      /* its program file; "" when it couldn't be found */
    char comm[32];
} GuardProc;

/* tcp: 1; v6: 1; addresses in network order (4 or 16 bytes), ports in host order */
int look_process(int tcp, int v6, const unsigned char *src, int sport, const unsigned char *dst, int dport,
                 GuardProc *out);

/* names: from DNS answers (look.c keeps a table address → the name asked for) */
void names_from_dns(const unsigned char *udp_payload, size_t len);
const char *names_find(const char *ip);  /* NULL: none known */

#endif
