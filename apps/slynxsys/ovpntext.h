/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* An OpenVPN config as text, one option read or set in it (ovpntext.c). What's inside <ca> … </ca> and the
 * like, and a <connection>, is never taken for a line. Setting takes the text (malloc'd) and gives the new one. */
#ifndef SYS_OVPNTEXT_H
#define SYS_OVPNTEXT_H
#include <stddef.h>

/* the n-th line "word …": its rest into out; 0: there is none */
int ot_get(const char *text, const char *word, int nth, char *out, size_t n);
/* all its lines away, and this one where the first was, else after the last plain line; value NULL: only away */
char *ot_set(char *text, const char *word, const char *value);
/* the same for several, of those whose rest begins with `first` ("DNS "; "" all); the values are written after it */
char *ot_set_all(char *text, const char *word, const char *first, const char *const *value, int n);
/* a part: is it there; set (what's inside; NULL: away) */
char *ot_part(const char *text, const char *tag);
char *ot_part_set(char *text, const char *tag, const char *inside);

/* "172.18.0.0/16" ↔ "172.18.0.0 255.255.0.0"; 0: it isn't one */
int ot_net_to_line(const char *net, char *out, size_t n);
int ot_line_to_net(const char *line, char *out, size_t n);
/* "vpn.example.com:1194:udp", "[2001:db8::1]:1194" ↔ "vpn.example.com 1194 udp" */
int ot_server_to_line(const char *server, char *out, size_t n);
void ot_line_to_server(const char *line, char *out, size_t n);
#endif
