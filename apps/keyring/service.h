/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Secret Service on D-Bus (service.c). */
#ifndef KR_SERVICE_H
#define KR_SERVICE_H

#include <dbus/dbus.h>

/* answer as the Secret Service on this bus; ask: show the password window (a prompt came) */
int kr_service_start(DBusConnection *bus, void (*ask)(void));
void kr_service_unlocked(void);     /* the store was opened: load it, finish the prompt */
const char *kr_service_unread(void);        /* a collection's file that's there and can't be read; NULL none */
void kr_service_dismissed(void);    /* the window was closed without a password */

/* for the NetworkManager agent (nmagent.c): the open login collection */
#include "store.h"
const KrItem *kr_find(const char *const *pairs, int n);    /* attributes as key, value pairs */
int kr_keep(const char *label, const char *const *pairs, int n, const char *secret);
void kr_forget(const char *const *pairs, int n);
int kr_is_open(void);

#endif
