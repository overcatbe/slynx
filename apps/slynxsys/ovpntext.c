/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
#define _GNU_SOURCE
#include "ovpntext.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* one line of it: what it is, and where the next begins */
typedef struct {
    const char *at, *next;
    int plain;                      /* an option's line; else part of <…> … </…> (all of it is one) */
    char word[48];
    const char *rest;
    size_t rest_n;
} Line;

static int next_line(const char *l, Line *o)
{
    if (!*l)
        return 0;
    const char *e = strchrnul(l, '\n'), *w = l + strspn(l, " \t");
    *o = (Line) { .at = l, .next = *e ? e + 1 : e };
    if (*w == '<' && w[1] != '/') {
        char end[48];
        size_t k = strcspn(w + 1, ">\n");
        snprintf(end, sizeof end, "</%.*s>", (int) (k < 40 ? k : 40), w + 1);
        for (const char *m = o->next; *m;) {
            const char *me = strchrnul(m, '\n'), *mw = m + strspn(m, " \t");
            m = *me ? me + 1 : me;
            if (!strncmp(mw, end, strlen(end))) {
                o->next = m;
                return 1;
            }
        }
        return 1;                       /* it has no end: slynx-net says so */
    }
    while (!strncmp(w, "--", 2))
        w += 2;
    size_t k = strcspn(w, " \t\n");
    if (k && *w != '#' && *w != ';' && k < sizeof o->word) {
        o->plain = 1;
        snprintf(o->word, sizeof o->word, "%.*s", (int) k, w);
    }
    w += k;
    w += strspn(w, " \t");
    o->rest = w < e ? w : e;
    o->rest_n = (size_t) (e - o->rest);
    while (o->rest_n && strchr(" \t\r", o->rest[o->rest_n - 1]))
        o->rest_n--;
    return 1;
}

int ot_get(const char *text, const char *word, int nth, char *out, size_t n)
{
    Line l;
    if (n)
        *out = 0;
    for (const char *p = text; next_line(p, &l); p = l.next)
        if (l.plain && !strcmp(l.word, word) && nth-- == 0) {
            snprintf(out, n, "%.*s", (int) l.rest_n, l.rest);
            return 1;
        }
    return 0;
}

char *ot_set_all(char *text, const char *word, const char *first, const char *const *value, int n)
{
    char *out = NULL;
    size_t len = 0, fl = strlen(first);
    Line l;
    const char *place = NULL, *last = text;
    for (const char *p = text; next_line(p, &l); p = l.next)
        if (l.plain) {
            if (!strcmp(l.word, word) && l.rest_n >= fl && !strncasecmp(l.rest, first, fl) && !place)
                place = l.at;
            last = l.next;
        }
    if (!place)
        place = last;
    FILE *f = open_memstream(&out, &len);
    if (!f)
        return text;
    for (const char *p = text;; p = l.next) {
        int more = next_line(p, &l);
        if (p == place)
            for (int i = 0; i < n; i++)
                fprintf(f, "%s%s%s%s\n", word, *first || *value[i] ? " " : "", first, value[i]);
        if (!more)
            break;
        if (l.plain && !strcmp(l.word, word) && l.rest_n >= fl && !strncasecmp(l.rest, first, fl))
            continue;
        fwrite(l.at, 1, (size_t) (l.next - l.at), f);
        if (l.next[-1] != '\n')
            fputc('\n', f);
    }
    fclose(f);
    free(text);
    return out;
}

char *ot_set(char *text, const char *word, const char *value)
{
    return ot_set_all(text, word, "", &value, value != NULL);
}

static int part_is(const Line *l, const char *tag)
{
    const char *w = l->at + strspn(l->at, " \t");
    size_t k = strlen(tag);
    return !l->plain && *w == '<' && !strncmp(w + 1, tag, k) && w[1 + k] == '>';
}

char *ot_part(const char *text, const char *tag)
{
    Line l;
    for (const char *p = text; next_line(p, &l); p = l.next)
        if (part_is(&l, tag)) {
            const char *in = strchrnul(l.at, '\n'), *end = l.next;
            if (*in)
                in++;
            if (end > in && end[-1] == '\n')
                end--;
            while (end > in && end[-1] != '\n')     /* the line </tag> */
                end--;
            return strndup(in, (size_t) (end - in));
        }
    return NULL;
}

char *ot_part_set(char *text, const char *tag, const char *inside)
{
    char *out = NULL;
    size_t len = 0;
    int done = inside == NULL;
    Line l;
    FILE *f = open_memstream(&out, &len);
    if (!f)
        return text;
    for (const char *p = text;; p = l.next) {
        int more = next_line(p, &l), is = more && part_is(&l, tag);
        if (!done && (is || !more)) {
            size_t k = strlen(inside);
            fprintf(f, "<%s>\n%s%s</%s>\n", tag, inside, k && inside[k - 1] == '\n' ? "" : "\n", tag);
            done = 1;
        }
        if (!more)
            break;
        if (is)
            continue;
        fwrite(l.at, 1, (size_t) (l.next - l.at), f);
        if (l.next[-1] != '\n')
            fputc('\n', f);
    }
    fclose(f);
    explicit_bzero(text, strlen(text));
    free(text);
    return out;
}

int ot_net_to_line(const char *net, char *out, size_t n)
{
    char ip[64];
    int bits = 32;
    char more;
    struct in_addr a;
    size_t k = strcspn(net, "/");
    snprintf(ip, sizeof ip, "%.*s", (int) (k < 63 ? k : 63), net);
    if (inet_pton(AF_INET, ip, &a) != 1 || (net[k] && (sscanf(net + k + 1, "%d%c", &bits, &more) != 1 || bits < 0 || bits > 32)))
        return 0;
    unsigned mask = bits ? 0xffffffffu << (32 - bits) : 0;
    snprintf(out, n, "%s %u.%u.%u.%u", ip, mask >> 24, mask >> 16 & 255, mask >> 8 & 255, mask & 255);
    return 1;
}

int ot_line_to_net(const char *line, char *out, size_t n)
{
    char ip[64] = "", mask[64] = "255.255.255.255", more[2];
    struct in_addr a, m;
    int k = sscanf(line, "%63s %63s %1s", ip, mask, more), bits = 0;
    if (k < 1 || k > 2 || inet_pton(AF_INET, ip, &a) != 1 || inet_pton(AF_INET, mask, &m) != 1)
        return 0;                       /* a gateway, a metric, a name: only as text */
    for (unsigned v = ntohl(m.s_addr); v & 0x80000000u; v <<= 1)
        bits++;
    if (bits < 32 && ntohl(m.s_addr) << bits)
        return 0;
    snprintf(out, n, "%s/%d", ip, bits);
    return 1;
}

int ot_server_to_line(const char *s, char *out, size_t n)
{
    char host[256], port[8] = "", proto[16] = "";
    size_t k;
    if (*s == '[') {
        k = strcspn(s, "]");
        if (!s[k])
            return 0;
        snprintf(host, sizeof host, "%.*s", (int) (k - 1), s + 1);
        s += k + 1;
    } else {
        k = strcspn(s, ":");
        if (strchr(s + k + (s[k] != 0), ':') && strchr(strchr(s + k + 1, ':') + 1, ':'))     /* a bare IPv6 address */
            k = strlen(s);
        snprintf(host, sizeof host, "%.*s", (int) k, s);
        s += k;
    }
    if (!*host || (*s && (*s != ':' || sscanf(s, ":%7[0-9]:%15s", port, proto) < 1)))
        return 0;
    snprintf(out, n, "%s%s%s%s%s", host, *port ? " " : "", port, *proto ? " " : "", proto);
    return 1;
}

void ot_line_to_server(const char *line, char *out, size_t n)
{
    char host[256] = "", port[16] = "", proto[16] = "";
    sscanf(line, "%255s %15s %15s", host, port, proto);
    int six = strchr(host, ':') != NULL;
    snprintf(out, n, "%s%s%s%s%s%s%s", six ? "[" : "", host, six ? "]" : "", *port ? ":" : "", port, *proto ? ":" : "", proto);
}
