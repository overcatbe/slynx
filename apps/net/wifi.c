/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Wi-Fi for slynx-net: wpa_supplicant does the radio and the encryption, steered over its control socket.
 *
 * A saved network is one file in /etc/slynx/net, SSID-IN-HEX.wifi, JSON: ssid (hex), key, hidden, used.
 * From these comes wpa_supplicant's own config (/run/slynx-net/wpa-CARD.conf, root only); the network
 * joined last has the highest priority, and wpa_supplicant finds them again by itself. */
#define _GNU_SOURCE
#include "netd.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define CTRL DIR_RUN "/wpa"                 /* its sockets, one for each card */
#define MAX_SAVED 128
#define MAX_AIR 64

typedef struct {
    unsigned char ssid[32];
    int len, hidden;
    char key[65];
    long long used;
} Saved;

/* ---- names: up to 32 bytes of anything ---- */
static void to_hex(const unsigned char *b, int n, char *out)
{
    for (int i = 0; i < n; i++)
        sprintf(out + 2 * i, "%02x", b[i]);
    out[2 * n] = 0;
}

static int from_hex(const char *t, unsigned char *out, int max)
{
    int n = 0;
    for (unsigned v; t[0] && t[1]; t += 2) {
        if (n == max || !isxdigit((unsigned char) t[0]) || !isxdigit((unsigned char) t[1]) || sscanf(t, "%2x", &v) != 1)
            return -1;
        out[n++] = (unsigned char) v;
    }
    return *t ? -1 : n;
}

/* wpa_supplicant's way to write a name: \xNN \" \\ \n \r \t \e */
static int from_wpa(const char *t, unsigned char *out, int max)
{
    int n = 0;
    while (*t && n < max) {
        unsigned v = (unsigned char) *t++;
        if (v == '\\' && *t) {
            char e = *t++;
            v = e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : e == 'e' ? 27 : (unsigned char) e;
            if (e == 'x' && isxdigit((unsigned char) t[0]) && isxdigit((unsigned char) t[1]) && sscanf(t, "%2x", &v) == 1)
                t += 2;
        }
        out[n++] = (unsigned char) v;
    }
    return n;
}

/* ---- the control socket ---- */
/* one command, its answer into out; 1 answered. dir: whose sockets */
static int ctrl(const char *dir, const char *card, const char *cmd, char *out, size_t n)
{
    static unsigned count;
    struct sockaddr_un me = { .sun_family = AF_UNIX }, it = { .sun_family = AF_UNIX };
    struct timeval tv = { 1, 0 };
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0), ok = 0;
    if (fd < 0)
        return 0;
    snprintf(me.sun_path, sizeof me.sun_path, DIR_RUN "/ask-%d-%u", (int) getpid(), ++count);
    if (snprintf(it.sun_path, sizeof it.sun_path, "%s/%s", dir, card) < (int) sizeof it.sun_path) {
        unlink(me.sun_path);
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (bind(fd, (struct sockaddr *) &me, sizeof me) == 0 && connect(fd, (struct sockaddr *) &it, sizeof it) == 0 &&
            send(fd, cmd, strlen(cmd), MSG_NOSIGNAL) > 0) {
            ssize_t k = recv(fd, out, n - 1, 0);
            if (k >= 0) {
                out[k] = 0;
                ok = 1;
            }
        }
        unlink(me.sun_path);
    }
    close(fd);
    return ok;
}

static int done(const char *card, const char *cmd)
{
    char a[128];
    return ctrl(CTRL, card, cmd, a, sizeof a) && !strncmp(a, "OK", 2);
}

int wifi_runs(const char *card)
{
    char a[64];
    return ctrl(CTRL, card, "PING", a, sizeof a) && !strncmp(a, "PONG", 4);
}

/* somebody else's: its socket answers, or a wpa_supplicant with this card in its arguments and not our config */
int wifi_foreign(const char *card)
{
    char a[4096], p[64], conf[128];
    if (ctrl("/run/wpa_supplicant", card, "PING", a, sizeof a) && !strncmp(a, "PONG", 4))
        return 1;
    snprintf(conf, sizeof conf, DIR_RUN "/wpa-%s.conf", card);
    int found = 0;
    DIR *d = opendir("/proc");
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        if (!isdigit((unsigned char) *e->d_name))
            continue;
        snprintf(p, sizeof p, "/proc/%.20s/comm", e->d_name);
        FILE *f = fopen(p, "re");
        int it = f && fgets(a, 32, f) && !strcmp(a, "wpa_supplicant\n");
        if (f)
            fclose(f);
        if (!it)
            continue;
        snprintf(p, sizeof p, "/proc/%.20s/cmdline", e->d_name);
        if (!(f = fopen(p, "re")))
            continue;
        size_t n = fread(a, 1, sizeof a - 1, f);
        fclose(f);
        a[n] = 0;
        int has = 0, ours = 0;
        for (size_t i = 0; i < n; i += strlen(a + i) + 1) {
            has |= !strcmp(a + i, card) || (!strncmp(a + i, "-i", 2) && !strcmp(a + i + 2, card));
            ours |= !strcmp(a + i, conf);
        }
        found = has && !ours;
    }
    if (d)
        closedir(d);
    return found;
}

/* ---- the saved networks ---- */
static int newest_first(const void *a, const void *b)
{
    const Saved *x = a, *y = b;
    return x->used < y->used ? 1 : x->used > y->used ? -1 : 0;
}

static int saved_read(Saved *s, int max)
{
    DIR *d = opendir(DIR_SAVED);
    int n = 0;
    for (struct dirent *e; d && n < max && (e = readdir(d));) {
        size_t l = strlen(e->d_name);
        char p[400];
        if (l < 6 || strcmp(e->d_name + l - 5, ".wifi"))
            continue;
        snprintf(p, sizeof p, DIR_SAVED "/%s", e->d_name);
        SxJson *j = sx_json_read_file(p, NULL);
        Saved *v = &s[n];
        memset(v, 0, sizeof *v);
        v->len = from_hex(sx_json_str_or(sx_json_get(j, "ssid"), ""), v->ssid, sizeof v->ssid);
        v->hidden = sx_json_bool(sx_json_get(j, "hidden"), 0);
        v->used = sx_json_int(sx_json_get(j, "used"), 0);
        snprintf(v->key, sizeof v->key, "%s", sx_json_str_or(sx_json_get(j, "key"), ""));
        sx_json_free(j);
        n += v->len > 0;
    }
    if (d)
        closedir(d);
    qsort(s, (size_t) n, sizeof *s, newest_first);
    return n;
}

/* a file only root can read, whole or not at all */
int put_private(const char *path, const char *text)
{
    char tmp[420];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return 0;
    size_t n = strlen(text);
    int ok = write(fd, text, n) == (ssize_t) n && fsync(fd) == 0;
    close(fd);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* 8 to 63 printable characters, or 64 hex digits; they go into a config line, so nothing else may */
static int key_fits(const char *k)
{
    size_t n = strlen(k), hex = strspn(k, "0123456789abcdefABCDEF");
    if (n == 64)
        return hex == 64;
    for (const char *c = k; *c; c++)
        if ((unsigned char) *c < 32 || (unsigned char) *c > 126)
            return 0;
    return n >= 8 && n <= 63;
}

static int conf_write(const char *card)
{
    static Saved s[MAX_SAVED];
    int n = saved_read(s, MAX_SAVED), ok;
    char *t = NULL, path[128], hex[65];
    size_t len = 0;
    FILE *f = open_memstream(&t, &len);
    if (!f)
        return 0;
    fprintf(f, "ctrl_interface=" CTRL "\nupdate_config=0\nautoscan=exponential:3:60\n");
    for (int i = 0; i < n; i++) {
        if (*s[i].key && !key_fits(s[i].key))
            continue;
        to_hex(s[i].ssid, s[i].len, hex);
        fprintf(f, "network={\n\tssid=%s\n\tpriority=%d\n", hex, n - i);
        if (s[i].hidden)
            fprintf(f, "\tscan_ssid=1\n");
        if (!*s[i].key)
            fprintf(f, "\tkey_mgmt=NONE\n");
        else if (strlen(s[i].key) == 64)
            fprintf(f, "\tkey_mgmt=WPA-PSK WPA-PSK-SHA256\n\tieee80211w=1\n\tpsk=%s\n", s[i].key);
        else
            fprintf(f, "\tkey_mgmt=WPA-PSK WPA-PSK-SHA256 SAE\n\tieee80211w=1\n\tpsk=\"%s\"\n", s[i].key);
        fprintf(f, "}\n");
    }
    fclose(f);
    snprintf(path, sizeof path, DIR_RUN "/wpa-%s.conf", card);
    ok = t && put_private(path, t);
    if (t)
        explicit_bzero(t, len);
    free(t);
    explicit_bzero(s, sizeof s);
    return ok;
}

void wifi_start(const char *card)
{
    char conf[128], pid[128];
    mkdir(CTRL, 0700);
    if (!conf_write(card)) {
        say("%s: wpa_supplicant's config: %s", card, strerror(errno));
        return;
    }
    snprintf(conf, sizeof conf, DIR_RUN "/wpa-%s.conf", card);
    snprintf(pid, sizeof pid, DIR_RUN "/wpa-%s.pid", card);
    spawn((char *[]) { "wpa_supplicant", "-B", "-i", (char *) card, "-D", "nl80211", "-c", conf, "-P", pid, NULL });
}

void wifi_stop(const char *card)
{
    char conf[128];
    done(card, "TERMINATE");
    snprintf(conf, sizeof conf, DIR_RUN "/wpa-%s.conf", card);
    unlink(conf);                       /* the passwords; it is written again at the next start */
}

/* ---- what is there ---- */
/* the value of "key=" at the start of a line */
static int value(const char *text, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if (!strncmp(l, key, kl) && l[kl] == '=') {
            snprintf(out, n, "%.*s", (int) strcspn(l + kl + 1, "\n"), l + kl + 1);
            return 1;
        }
    *out = 0;
    return 0;
}

/* the bytes of one UTF-8 character at b, its code into *cp; 0: not UTF-8 */
static int utf8(const unsigned char *b, int left, unsigned *cp)
{
    int n = b[0] < 0x80 ? 1 : (b[0] & 0xe0) == 0xc0 ? 2 : (b[0] & 0xf0) == 0xe0 ? 3 : (b[0] & 0xf8) == 0xf0 ? 4 : 0;
    static const unsigned LEAST[] = { 0, 0, 0x80, 0x800, 0x10000 };
    if (!n || n > left)
        return 0;
    *cp = n == 1 ? b[0] : b[0] & (0x7fu >> n);
    for (int i = 1; i < n; i++) {
        if ((b[i] & 0xc0) != 0x80)
            return 0;
        *cp = *cp << 6 | (b[i] & 0x3f);
    }
    return *cp < LEAST[n] || *cp > 0x10ffff || (*cp >= 0xd800 && *cp < 0xe000) ? 0 : n;
}

/* "id": exact, in hex. "ssid": to be shown. Names come from anybody's radio: what isn't UTF-8, control
 * characters and those that turn the writing direction are shown as \xNN */
static void set_name(SxJson *o, const unsigned char *ssid, int len)
{
    char hex[65], show[32 * 4 + 1];
    int n = 0;
    for (int i = 0; i < len;) {
        unsigned cp = 0;
        int k = utf8(ssid + i, len - i, &cp);
        if (k && cp >= 0x20 && !(cp >= 0x7f && cp < 0xa0) && !(cp >= 0x200b && cp <= 0x200f) &&
            !(cp >= 0x2028 && cp <= 0x202e) && !(cp >= 0x2066 && cp <= 0x2069) && cp != 0xfeff) {
            memcpy(show + n, ssid + i, (size_t) k);
            n += k;
        } else {
            k = k ? k : 1;
            for (int b = 0; b < k; b++)
                n += sprintf(show + n, "\\x%02x", ssid[i + b]);
        }
        i += k;
    }
    show[n] = 0;
    to_hex(ssid, len, hex);
    sx_json_set(o, "id", sx_json_new_string(hex));
    sx_json_set(o, "ssid", sx_json_new_string(show));
}

int wifi_name(const SxJson *q, unsigned char *ssid)
{
    const char *id = sx_json_str(sx_json_get(q, "id"));
    if (id) {
        int n = from_hex(id, ssid, 32);
        return n > 0 ? n : 0;
    }
    const SxJson *s = sx_json_get(q, "ssid");
    size_t n = sx_json_str_len(s);
    if (!sx_json_str(s) || !n || n > 32)
        return 0;
    memcpy(ssid, sx_json_str(s), n);
    return (int) n;
}

/* dBm to per cent: -90 nothing, -40 all */
static int percent(int dbm)
{
    int p = (dbm + 90) * 2;
    return p < 0 ? 0 : p > 100 ? 100 : p;
}

void wifi_status(const char *card, SxJson *into)
{
    static char a[4096];
    char st[32], name[160], rssi[16];
    unsigned char ssid[32];
    if (!ctrl(CTRL, card, "STATUS", a, sizeof a))
        return;
    value(a, "wpa_state", st, sizeof st);
    sx_json_set(into, "state", sx_json_new_string(!strcmp(st, "COMPLETED") ? "connected" : !strcmp(st, "SCANNING") ? "searching" :
                                                  !strcmp(st, "DISCONNECTED") || !strcmp(st, "INACTIVE") ? "disconnected" : "connecting"));
    if (value(a, "ssid", name, sizeof name))
        set_name(into, ssid, from_wpa(name, ssid, sizeof ssid));
    if (ctrl(CTRL, card, "SIGNAL_POLL", a, sizeof a) && value(a, "RSSI", rssi, sizeof rssi))
        sx_json_set(into, "signal", sx_json_new_int(percent(atoi(rssi))));
}

const char *wifi_scan(const char *card)
{
    char a[64];
    if (!ctrl(CTRL, card, "SCAN", a, sizeof a))
        return "Wi-Fi isn't running";
    return !strncmp(a, "OK", 2) || !strncmp(a, "FAIL-BUSY", 9) ? NULL : "the card can't search now";
}

typedef struct {
    unsigned char ssid[32];
    int len, dbm, secured, usable, saved, wrong, active;
} Air;

static Air *air_of(Air *v, int *n, const unsigned char *ssid, int len)
{
    for (int i = 0; i < *n; i++)
        if (v[i].len == len && !memcmp(v[i].ssid, ssid, (size_t) len))
            return &v[i];
    if (*n == MAX_AIR + MAX_SAVED)
        return NULL;
    Air *a = &v[(*n)++];
    *a = (Air) { .len = len, .dbm = -1000 };
    memcpy(a->ssid, ssid, (size_t) len);
    return a;
}

static int strongest_first(const void *a, const void *b)
{
    const Air *x = a, *y = b;
    return x->active != y->active ? y->active - x->active : y->dbm - x->dbm;
}

/* what was found last, a name each; how many. v: room for MAX_AIR and the saved ones */
static int air_read(const char *card, Air *v)
{
    static char t[65536];
    unsigned char ssid[32];
    int n = 0;
    /* bssid / frequency / signal level / flags / ssid, a line each, with tabs; the first line is the heading */
    if (ctrl(CTRL, card, "SCAN_RESULTS", t, sizeof t))
        for (char *save = NULL, *l = strtok_r(t, "\n", &save); (l = strtok_r(NULL, "\n", &save));) {
            char *f[5] = { l };
            int k = 1;
            for (char *c = l; k < 5 && (c = strchr(c, '\t')); )
                *c++ = 0, f[k++] = c;
            int len = k == 5 ? from_wpa(f[4], ssid, sizeof ssid) : 0;
            int named = 0;                  /* (hidden: no name, or only zeros) */
            for (int i = 0; i < len; i++)
                named |= ssid[i];
            Air *a = named && n < MAX_AIR ? air_of(v, &n, ssid, len) : NULL;
            if (!a)
                continue;
            if (atoi(f[2]) > a->dbm)
                a->dbm = atoi(f[2]);
            a->secured |= strstr(f[3], "WPA") || strstr(f[3], "RSN") || strstr(f[3], "WEP");
            a->usable |= strstr(f[3], "PSK") || strstr(f[3], "SAE") || !(strstr(f[3], "WPA") || strstr(f[3], "RSN") || strstr(f[3], "WEP"));
        }
    return n;
}

SxJson *wifi_networks(const char *card)
{
    static char t[65536];
    static Air v[MAX_AIR + MAX_SAVED];
    static Saved s[MAX_SAVED];
    unsigned char ssid[32];
    SxJson *all = sx_json_new_array();
    int n = air_read(card, v);
    int ns = saved_read(s, MAX_SAVED);
    for (int i = 0; i < ns; i++) {
        Air *a = air_of(v, &n, s[i].ssid, s[i].len);
        if (a)
            a->saved = 1, a->secured |= *s[i].key != 0, a->usable = 1;
    }
    explicit_bzero(s, sizeof s);
    /* network id / ssid / bssid / flags: [CURRENT], [TEMP-DISABLED] after a refused password */
    if (ctrl(CTRL, card, "LIST_NETWORKS", t, sizeof t))
        for (char *save = NULL, *l = strtok_r(t, "\n", &save); (l = strtok_r(NULL, "\n", &save));) {
            char *name = strchr(l, '\t'), *end = name ? strchr(++name, '\t') : NULL;
            if (!end)
                continue;
            *end++ = 0;
            Air *a = air_of(v, &n, ssid, from_wpa(name, ssid, sizeof ssid));
            if (a)
                a->active |= strstr(end, "[CURRENT]") != NULL, a->wrong |= strstr(end, "[TEMP-DISABLED]") != NULL;
        }
    qsort(v, (size_t) n, sizeof *v, strongest_first);
    for (int i = 0; i < n; i++) {
        SxJson *o = sx_json_new_object();
        set_name(o, v[i].ssid, v[i].len);
        sx_json_set(o, "there", sx_json_new_bool(v[i].dbm > -1000));
        sx_json_set(o, "signal", sx_json_new_int(v[i].dbm > -1000 ? percent(v[i].dbm) : 0));
        sx_json_set(o, "secured", sx_json_new_bool(v[i].secured));
        sx_json_set(o, "usable", sx_json_new_bool(v[i].usable));    /* 0: a company's (802.1X) or WEP */
        sx_json_set(o, "saved", sx_json_new_bool(v[i].saved));
        sx_json_set(o, "active", sx_json_new_bool(v[i].active));
        sx_json_set(o, "refused", sx_json_new_bool(v[i].wrong));    /* most likely the password */
        sx_json_push(all, o);
    }
    return all;
}

/* ---- changes ---- */
static const char *again(const char *card)
{
    if (!conf_write(card))
        return "wpa_supplicant's config can't be written";
    return done(card, "RECONFIGURE") ? NULL : "wpa_supplicant didn't take the change";
}

static int save(const unsigned char *ssid, int len, const char *key, int hidden, long long used)
{
    char hex[65], path[160];
    mkdir("/etc/slynx", 0755);
    mkdir(DIR_SAVED, 0700);
    to_hex(ssid, len, hex);
    snprintf(path, sizeof path, DIR_SAVED "/%s.wifi", hex);
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "ssid", sx_json_new_string(hex));
    sx_json_set(j, "key", sx_json_new_string(key));
    sx_json_set(j, "hidden", sx_json_new_bool(hidden));
    sx_json_set(j, "used", sx_json_new_int(used));
    char *t = sx_json_write(j, 1);
    int ok = t && put_private(path, t);
    if (t)
        explicit_bzero(t, strlen(t));
    free(t);
    sx_json_free(j);
    return ok;
}

int wifi_keep(const unsigned char *ssid, int len, const char *key, int hidden, long long used, long long changed)
{
    char hex[65], path[160];
    struct stat st;
    if (len < 1 || len > 32 || (*key && !key_fits(key)))
        return -1;
    to_hex(ssid, len, hex);
    snprintf(path, sizeof path, DIR_SAVED "/%s.wifi", hex);
    if (stat(path, &st) == 0 && st.st_mtime >= changed)
        return 0;
    return save(ssid, len, key, hidden, used) ? 1 : -1;
}

const char *wifi_join(const char *card, const unsigned char *ssid, int len, const char *key, int hidden)
{
    static Saved s[MAX_SAVED];
    static Air v[MAX_AIR + MAX_SAVED];
    if (len < 1 || len > 32)
        return "a network's name has 1 to 32 bytes";
    if (*key && !key_fits(key))
        return "the password must have 8 to 63 characters, or 64 hex digits";
    int n = saved_read(s, MAX_SAVED);
    long long last = n ? s[0].used : 0;
    for (int i = 0; i < n && !*key; i++)    /* a saved one, chosen again: its password stays */
        if (s[i].len == len && !memcmp(s[i].ssid, ssid, (size_t) len)) {
            key = s[i].key;
            hidden |= s[i].hidden;
            break;
        }
    if (!*key && !hidden) {             /* saved as open, it would be joined by itself: only if it is open */
        int nv = air_read(card, v), seen = 0, secured = 0;
        for (int i = 0; i < nv; i++)
            if (v[i].len == len && !memcmp(v[i].ssid, ssid, (size_t) len))
                seen = 1, secured = v[i].secured;
        if (!seen || secured) {
            explicit_bzero(s, sizeof s);
            return secured ? "the network needs a password" : "the network isn't in reach: search again, or give its password";
        }
    }
    int ok = save(ssid, len, key, hidden, (long long) time(NULL) > last ? (long long) time(NULL) : last + 1);
    explicit_bzero(s, sizeof s);
    if (!ok)
        return "the network can't be saved";
    const char *no = again(card);
    if (!no)
        done(card, "RECONNECT");        /* after wifi_leave() it waits for this */
    return no;
}

const char *wifi_leave(const char *card)
{
    return done(card, "DISCONNECT") ? NULL : "wpa_supplicant doesn't answer";
}

const char *wifi_forget(const char *card, const unsigned char *ssid, int len)
{
    char hex[65], path[160];
    if (len < 1 || len > 32)
        return "no such network";
    to_hex(ssid, len, hex);
    snprintf(path, sizeof path, DIR_SAVED "/%s.wifi", hex);
    if (unlink(path) != 0)
        return errno == ENOENT ? "no such network" : strerror(errno);
    return again(card);
}
