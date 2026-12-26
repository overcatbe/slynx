/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The network through slynx-net (apps/net): one JSON line there, one back, on /run/slynx-net.sock. */
#include "netsx.h"
#include "json.h"
#include "slynx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define MINE "slynx:"
#define ANSWER_MAX (1024 * 1024)

static const char *sock_path(void)
{
    const char *test = getenv("SLYNX_NET_SOCK");
    return test && *test ? test : "/run/slynx-net.sock";
}

static int reach(int seconds)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    struct timeval tv = { seconds, 0 };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", sock_path());
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(fd, (struct sockaddr *) &a, sizeof a) == 0)
        return fd;
    close(fd);
    return -1;
}

static int send_all(int fd, const char *t, size_t n)
{
    while (n) {
        ssize_t k = send(fd, t, n, MSG_NOSIGNAL);
        if (k <= 0)
            return 0;
        t += k, n -= (size_t) k;
    }
    return 1;
}

/* takes q; the answer, NULL: none */
static SxJson *ask(SxJson *q)
{
    char *t = sx_json_write(q, 0), *in = NULL;
    size_t n = 0, room = 0;
    int fd = reach(3);
    SxJson *a = NULL;
    sx_json_free(q);
    if (t && fd >= 0 && send_all(fd, t, strlen(t)) && send_all(fd, "\n", 1))
        for (;;) {
            if (room - n < 4096) {
                char *more = room < ANSWER_MAX ? realloc(in, room + 16384) : NULL;
                if (!more)
                    break;
                in = more, room += 16384;
            }
            ssize_t k = recv(fd, in + n, room - n, 0);
            if (k <= 0) {
                a = k == 0 && n ? sx_json_parse(in, n, NULL) : NULL;
                break;
            }
            n += (size_t) k;
        }
    if (fd >= 0)
        close(fd);
    if (t)
        explicit_bzero(t, strlen(t));   /* a password */
    free(t);
    free(in);
    return a;
}

static SxJson *request(const char *what)
{
    SxJson *q = sx_json_new_object();
    sx_json_set(q, "do", sx_json_new_string(what));
    return q;
}

static const char *str(const SxJson *o, const char *key)
{
    return sx_json_str_or(sx_json_get(o, key), "");
}

static int yes(const SxJson *o, const char *key)
{
    return sx_json_bool(sx_json_get(o, key), 0);
}

/* takes q: a change; 1 done, 0 and why */
static int change(SxJson *q, char *err, int len)
{
    SxJson *a = ask(q);
    int ok = yes(a, "ok");
    if (!ok)
        snprintf(err, (size_t) len, "%s", a ? str(a, "error") : _("slynx-net doesn't answer."));
    sx_json_free(a);
    return ok;
}

/* its status if it runs the network, else NULL */
static SxJson *status(void)
{
    SxJson *a = ask(request("status"));
    if (a && yes(a, "ok") && yes(a, "manages"))
        return a;
    sx_json_free(a);
    return NULL;
}

int netsx_on(void)
{
    SxJson *a = status();
    sx_json_free(a);
    return a != NULL;
}

int netsx_mine(const char *path)
{
    return !strncmp(path, MINE, strlen(MINE));
}

static const char *plain(const char *path)
{
    return netsx_mine(path) ? path + strlen(MINE) : path;
}

static void read_card(Net *n, const SxJson *c)
{
    if (n->n_dev == NET_MAX_DEV)
        return;
    NetDev *d = &n->dev[n->n_dev++];
    const SxJson *ad = sx_json_get(c, "addresses");
    const char *by = str(c, "by"), *st = str(c, "state");
    int wifi = !strcmp(str(c, "kind"), "wifi"), on = yes(c, "on") && strcmp(by, "off");
    snprintf(d->path, sizeof d->path, MINE "%s", str(c, "card"));
    snprintf(d->iface, sizeof d->iface, "%s", str(c, "card"));
    d->type = wifi ? 2 : 1;
    for (size_t i = 0; i < sx_json_len(ad) && !*d->address; i++) {
        const char *a = sx_json_str_or(sx_json_at(ad, i), "");
        if (!strchr(a, ':'))
            snprintf(d->address, sizeof d->address, "%s", a);
    }
    for (size_t i = 0; i < sx_json_len(ad) && !*d->address; i++) {      /* a network with IPv6 only */
        const char *a = sx_json_str_or(sx_json_at(ad, i), "");
        if (strncasecmp(a, "fe80:", 5))
            snprintf(d->address, sizeof d->address, "%s", a);
    }
    int linked = wifi ? !strcmp(st, "connected") : yes(c, "carrier");
    d->state = !on ? 30 : linked && *d->address ? 100 : linked || !strcmp(st, "connecting") ? 50 : wifi ? 30 : 20;
    if (linked)
        snprintf(d->connection, sizeof d->connection, "%s", wifi ? str(c, "ssid") : _("Cable"));
    if (wifi && !*n->wifi_dev) {
        snprintf(n->wifi_dev, sizeof n->wifi_dev, "%s", d->path);
        n->wifi_hw = 1;
        n->wifi_on = on;
    }
}

/* in the air, and saved */
static void read_networks(Net *n)
{
    SxJson *q = request("networks");
    sx_json_set(q, "card", sx_json_new_string(plain(n->wifi_dev)));
    SxJson *a = ask(q);
    const SxJson *all = sx_json_get(a, "networks");
    int up = 0;
    for (int i = 0; i < n->n_dev; i++)
        if (!strcmp(n->dev[i].path, n->wifi_dev))
            up = n->dev[i].state;
    for (size_t i = 0; i < sx_json_len(all); i++) {
        const SxJson *w = sx_json_at(all, i);
        if (yes(w, "there") && n->n_ap < NET_MAX_AP) {
            NetAp *p = &n->ap[n->n_ap++];
            snprintf(p->path, sizeof p->path, MINE "%s", str(w, "id"));
            snprintf(p->ssid, sizeof p->ssid, "%s", str(w, "ssid"));
            p->strength = (int) sx_json_int(sx_json_get(w, "signal"), 0);
            p->secured = yes(w, "secured");
            p->active = yes(w, "active") && up == 100;
            if (yes(w, "saved") && !yes(w, "refused"))      /* a refused password is asked for again */
                snprintf(p->known, sizeof p->known, MINE "%s", str(w, "id"));
        }
        if (yes(w, "saved") && n->n_conn < NET_MAX_CONN) {
            NetConn *c = &n->conn[n->n_conn++];
            snprintf(c->path, sizeof c->path, MINE "%s", str(w, "id"));
            snprintf(c->id, sizeof c->id, "%s", str(w, "ssid"));
            snprintf(c->uuid, sizeof c->uuid, "%.63s", str(w, "id"));
            snprintf(c->kind, sizeof c->kind, "%s", _("Wi-Fi"));
            if (yes(w, "active")) {
                c->state = up == 100 ? 2 : 1;
                snprintf(c->active, sizeof c->active, "%s", n->wifi_dev);
            }
        }
    }
    sx_json_free(a);
}

static void read_vpns(Net *n)
{
    SxJson *a = ask(request("vpns"));
    const SxJson *all = sx_json_get(a, "vpns");
    for (size_t i = 0; i < sx_json_len(all) && n->n_conn < NET_MAX_CONN; i++) {
        const SxJson *v = sx_json_at(all, i);
        NetConn *c = &n->conn[n->n_conn++];
        const char *st = str(v, "state");
        snprintf(c->path, sizeof c->path, MINE "%s", str(v, "name"));
        snprintf(c->id, sizeof c->id, "%s", str(v, "name"));
        snprintf(c->uuid, sizeof c->uuid, "vpn-%.32s", str(v, "name"));
        snprintf(c->kind, sizeof c->kind, "%s", !strcmp(str(v, "type"), "wireguard") ? "WireGuard" : "OpenVPN");
        c->vpn = 1;
        c->state = !strcmp(st, "up") ? 2 : !strcmp(st, "connecting") ? 1 : 0;
        if (c->state)
            snprintf(c->active, sizeof c->active, MINE "%s", str(v, "name"));
    }
    sx_json_free(a);
}

int netsx_read(Net *n)
{
    SxJson *a = status();
    if (!a)
        return 0;
    memset(n, 0, sizeof *n);
    n->running = 1;
    const SxJson *all = sx_json_get(a, "cards");
    for (size_t i = 0; i < sx_json_len(all); i++)
        read_card(n, sx_json_at(all, i));
    sx_json_free(a);
    read_vpns(n);                       /* first: a long list of networks can't push them out */
    if (*n->wifi_dev)
        read_networks(n);
    return 1;
}

static int card_change(const char *what, const char *card, char *err, int len)
{
    SxJson *q = request(what);
    sx_json_set(q, "card", sx_json_new_string(card));
    return change(q, err, len);
}

static int wifi_card(char *out, size_t n)
{
    SxJson *a = status();
    const SxJson *all = sx_json_get(a, "cards");
    *out = 0;
    for (size_t i = 0; i < sx_json_len(all) && !*out; i++)
        if (!strcmp(str(sx_json_at(all, i), "kind"), "wifi"))
            snprintf(out, n, "%s", str(sx_json_at(all, i), "card"));
    sx_json_free(a);
    return *out != 0;
}

int netsx_wifi_enable(int on, char *err, int len)
{
    char card[32];
    if (!wifi_card(card, sizeof card))
        return snprintf(err, (size_t) len, "%s", _("No Wi-Fi here.")), 0;
    return card_change(on ? "up" : "down", card, err, len);
}

int netsx_scan(const char *dev, char *err, int len)
{
    return card_change("scan", plain(dev), err, len);
}

int netsx_join(const char *dev, const char *path, const char *ssid, const char *password, char *err, int len)
{
    SxJson *q = request("join");
    sx_json_set(q, "card", sx_json_new_string(plain(dev)));
    if (path)
        sx_json_set(q, "id", sx_json_new_string(plain(path)));      /* the name's exact bytes */
    else {
        sx_json_set(q, "ssid", sx_json_new_string(ssid));
        sx_json_set(q, "hidden", sx_json_new_bool(1));
    }
    if (password && *password)
        sx_json_set(q, "key", sx_json_new_string(password));
    return change(q, err, len);
}

int netsx_disconnect(const NetDev *d, char *err, int len)
{
    return card_change(d->type == 2 ? "leave" : "down", plain(d->path), err, len);     /* Wi-Fi itself stays on */
}

int netsx_card_up(const NetDev *d, char *err, int len)
{
    return card_change("up", plain(d->path), err, len);
}

int netsx_conn(const char *what, const NetConn *c, char *err, int len)
{
    char full[32], card[32];
    if (c->vpn) {
        snprintf(full, sizeof full, "vpn-%s", what);
        SxJson *q = request(full);
        sx_json_set(q, "name", sx_json_new_string(plain(c->path)));
        return change(q, err, len);
    }
    if (!wifi_card(card, sizeof card))
        return snprintf(err, (size_t) len, "%s", _("No Wi-Fi here.")), 0;
    if (!strcmp(what, "down"))
        return card_change("leave", card, err, len);
    SxJson *q = request(!strcmp(what, "up") ? "join" : "forget");
    sx_json_set(q, "card", sx_json_new_string(card));
    sx_json_set(q, "id", sx_json_new_string(plain(c->path)));
    return change(q, err, len);
}

int netsx_vpn_read(const NetConn *c, NetSxVpn *v)
{
    SxJson *a = ask(request("vpns"));
    const SxJson *all = sx_json_get(a, "vpns");
    int found = 0;
    memset(v, 0, sizeof *v);
    for (size_t i = 0; i < sx_json_len(all) && !found; i++) {
        const SxJson *o = sx_json_at(all, i), *d = sx_json_get(o, "domains");
        if (strcmp(str(o, "name"), plain(c->path)))
            continue;
        found = 1;
        snprintf(v->user, sizeof v->user, "%s", str(o, "user"));
        v->login = yes(o, "login");
        v->has_password = yes(o, "password");
        v->own_only = !yes(o, "all");
        size_t at = 0;
        for (size_t k = 0; k < sx_json_len(d) && at < sizeof v->domains; k++)
            at += (size_t) snprintf(v->domains + at, sizeof v->domains - at, "%s%s", k ? ", " : "", sx_json_str_or(sx_json_at(d, k), ""));
    }
    sx_json_free(a);
    return found;
}

int netsx_vpn_save(const NetConn *c, const NetSxVpn *v, char *msg, int len)
{
    SxJson *q = request("vpn-save"), *d = sx_json_new_array();
    char list[sizeof v->domains];
    sx_json_set(q, "name", sx_json_new_string(plain(c->path)));
    sx_json_set(q, "all", sx_json_new_bool(!v->own_only));
    snprintf(list, sizeof list, "%s", v->domains);
    for (char *save = NULL, *w = strtok_r(list, " ,;\t", &save); w; w = strtok_r(NULL, " ,;\t", &save))
        sx_json_push(d, sx_json_new_string(w));
    sx_json_set(q, "domains", d);
    if (v->login) {
        sx_json_set(q, "user", sx_json_new_string(v->user));
        if (*v->password)
            sx_json_set(q, "password", sx_json_new_string(v->password));
    }
    if (!change(q, msg, len))
        return 0;
    snprintf(msg, (size_t) len, "%s", c->state ? _("Saved. It counts from the next connect on.") : _("Saved."));
    return 1;
}

SxJson *netsx_vpn_get(const NetConn *c)
{
    SxJson *q = request("vpn-get");
    sx_json_set(q, "name", sx_json_new_string(plain(c->path)));
    SxJson *a = ask(q);
    if (yes(a, "ok"))
        return a;
    sx_json_free(a);
    return NULL;
}

int netsx_vpn_put(const NetConn *c, SxJson *q, char *msg, int len)
{
    sx_json_set(q, "do", sx_json_new_string("vpn-save"));
    sx_json_set(q, "name", sx_json_new_string(plain(c->path)));
    sx_json_set(q, "edit", sx_json_new_bool(1));
    return change(q, msg, len);
}

/* slynx-net's own import: it puts the certificates' files into the config, as the user */
int netsx_import(const char *file, char *msg, int len)
{
    char *argv[] = { "slynx-net", "--vpn-import", (char *) file, NULL }, *out = NULL;
    int r = sx_run(argv, "", NULL, SX_RUN_STDERR, &out);
    const char *name = out ? strstr(out, "saved: ") : NULL;
    if (r == 0 && name)
        snprintf(msg, (size_t) len, _("Imported as %.*s. User, password and domains: Settings."), (int) strcspn(name + 7, "\n"), name + 7);
    else {
        char *t = out ? sx_trim(out) : NULL;
        snprintf(msg, (size_t) len, "%.300s", t && *t ? t : _("slynx-net couldn't import it."));
        msg[strcspn(msg, "\n")] = 0;
    }
    sx_run_free(out);
    return r == 0;
}

int netsx_watch(void)
{
    static const char Q[] = "{\"do\":\"watch\"}\n";
    int fd = reach(1);
    if (fd >= 0 && send_all(fd, Q, sizeof Q - 1))
        return fd;
    if (fd >= 0)
        close(fd);
    return -1;
}
