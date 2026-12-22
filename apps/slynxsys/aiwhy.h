/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Why an AI server failed, out of what it said (aiwhy.c) */
#ifndef SYS_AIWHY_H
#define SYS_AIWHY_H
#include <stddef.h>

/* said: its log or its answer; old: its version is older than the tested one. The reason in words into out ("" when
 * said has none); 1: an update is what helps, 0: something else */
int ai_why(const char *said, int old, char *out, size_t n);
/* a log from byte `from` on (its last 256 KB at most), malloc'd; NULL none */
char *ai_log_read(const char *path, long from);
#endif
