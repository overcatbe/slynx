/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* VPNs for slynx-net: OpenVPN and WireGuard.
 *
 * A saved VPN is /etc/slynx/net/NAME.vpn (JSON, root only) with its whole config inside. The config comes
 * from a user and runs as root, so only known harmless lines are kept: no scripts, no plugins, no paths to
 * files. Certificates and keys are inside the text; the client puts them there, as the user.
 * OpenVPN reads a file in pieces of 255 characters, so a longer line isn't one line to it: none is let in.
 *
 * OpenVPN is on its own once started (a pid file in /run/slynx-net); slynx-net is its up and down script,
 * and learns the name servers there. WireGuard is brought up by wg-quick, from the cleaned config. */
#define _GNU_SOURCE
#include "netd.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LINE_MAX_VPN 250
#define NAME_MAX_VPN 15                     /* WireGuard: it becomes the card's name */

/* letters, digits, - and _: it becomes a file's and a card's name */
static int name_ok(const char *n)
{
    size_t l = strlen(n);
    return l && l <= NAME_MAX_VPN && *n != '-' &&
           strspn(n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == l;
}

static int word_in(const char *w, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (!strcasecmp(w, list[i]))
            return 1;
    return 0;
}

/* ---- the configs, line by line ---- */
static const char *const OVPN_LINES[] = {
    "client", "tls-client", "pull", "dev", "dev-type", "proto", "remote", "port", "rport", "lport", "nobind", "float",
    "resolv-retry", "remote-random", "remote-random-hostname", "server-poll-timeout", "connect-retry", "connect-retry-max",
    "connect-timeout", "persist-key", "persist-tun", "cipher", "data-ciphers", "data-ciphers-fallback", "ncp-ciphers", "auth",
    "comp-lzo", "compress", "allow-compression", "remote-cert-tls", "remote-cert-ku", "remote-cert-eku", "ns-cert-type",
    "verify-x509-name", "tls-version-min", "tls-version-max", "tls-cipher", "tls-ciphersuites", "tls-groups", "tls-cert-profile",
    "key-direction", "tun-mtu", "mssfix", "fragment", "link-mtu", "keepalive", "ping", "ping-restart", "ping-exit", "reneg-sec",
    "reneg-bytes", "reneg-pkts", "hand-window", "tran-window", "auth-nocache", "auth-retry", "explicit-exit-notify", "sndbuf",
    "rcvbuf", "route", "route-ipv6", "route-metric", "route-delay", "redirect-gateway", "dhcp-option", "topology", "ifconfig",
    "ifconfig-ipv6", "mtu-disc", "allow-pull-fqdn", "push-peer-info", "allow-deprecated-insecure-static-crypto", NULL };
/* nothing for here, or slynx-net's own business: left out without a word */
static const char *const OVPN_SKIP[] = { "verb", "mute", "block-outside-dns", "register-dns", "route-method", "win-sys", "ip-win32",
                                         "tap-sleep", "mute-replay-warnings", "script-security", "user", "group", "daemon", "log",
                                         "log-append", "status", "writepid", "setenv", "setenv-safe", "ignore-unknown-option",
                                         "service", "dhcp-renew", "dhcp-release", NULL };
static const char *const OVPN_INSIDE[] = { "ca", "cert", "key", "extra-certs", "tls-auth", "tls-crypt", "tls-crypt-v2", "pkcs12",
                                           "secret", "crl-verify", "dh", "peer-fingerprint", NULL };

static int exactly_in(const char *w, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (!strcmp(w, list[i]))
            return 1;
    return 0;
}

/* "providers legacy default": OpenSSL's own by name; anything else would be a library that is loaded */
static int providers_ok(const char *rest)
{
    static const char *const OWN[] = { "legacy", "default", "fips", "base", NULL };
    char copy[LINE_MAX_VPN + 1];
    int n = 0;
    snprintf(copy, sizeof copy, "%s", rest);
    for (char *save = NULL, *w = strtok_r(copy, " \t", &save); w; w = strtok_r(NULL, " \t", &save), n++)
        if (!exactly_in(w, OWN))
            return 0;
    return n > 0;
}

/* "http-proxy server 3128": no more. What can follow is a file OpenVPN reads as root; its login is saved apart */
static int proxy_ok(const char *rest)
{
    char host[256], port[8], more[2];
    return sscanf(rest, "%255s %7s %1s", host, port, more) == 2 && strspn(port, "0123456789") == strlen(port) &&
           strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:_") == strlen(host);
}

/* "crl-verify /folder dir": only looked at, whether a file of that name is there */
static int crl_folder(const char *rest)
{
    char dir[512], word[8], more[2];
    return sscanf(rest, "%511s %7s %1s", dir, word, more) == 2 && *dir == '/' && !strcmp(word, "dir");
}

/* the cleaned text (malloc'd), or NULL and why. *login: it wants a user and a password. *all: it sends
 * everything through the VPN; keep_all 0: that line is left out */
static char *ovpn_clean(const char *text, int *login, int *all, int keep_all, char *why, size_t wn)
{
    int within = 0;                     /* a <connection> */
    char *out = NULL, *copy = strdup(text), in[32] = "";
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    *why = 0;
    *login = *all = 0;
    for (char *save = NULL, *l = copy ? strtok_r(copy, "\r\n", &save) : NULL; l && f && !*why; l = strtok_r(NULL, "\r\n", &save)) {
        char w[64] = "", *t = l + strspn(l, " \t");
        if (strlen(l) > LINE_MAX_VPN) {
            snprintf(why, wn, "a line longer than %d characters", LINE_MAX_VPN);
            break;
        }
        if (*in) {                      /* inside <ca> … </ca>: PEM and the like, only printable */
            size_t il = strlen(in);
            for (const char *c = l; *c; c++)
                if ((unsigned char) *c < 32 && *c != '\t')
                    snprintf(why, wn, "a broken line inside <%s>", in);
            if (!strncmp(t, "</", 2) && !strncmp(t + 2, in, il) && t[2 + il] == '>') {
                fprintf(f, "</%s>\n", in);
                *in = 0;
            } else
                fprintf(f, "%s\n", l);
            continue;
        }
        if (!*t || *t == '#' || *t == ';')
            continue;
        if (*t == '<') {
            size_t wl = strcspn(t + 1, ">");
            if (wl < sizeof in && t[1 + wl] == '>') {
                snprintf(in, sizeof in, "%.*s", (int) wl, t + 1);
                if (!within && exactly_in(in, OVPN_INSIDE)) {
                    fprintf(f, "<%s>\n", in);
                    continue;
                }
                if (!strcmp(in, within ? "/connection" : "connection")) {   /* its lines are looked at one by one */
                    fprintf(f, "<%s>\n", in);
                    within = !within;
                    *in = 0;
                    continue;
                }
            }
            snprintf(why, wn, "a part that isn't known: %.40s", t);
            break;
        }
        while (!strncmp(t, "--", 2))
            t += 2;
        size_t wl = strcspn(t, " \t");
        memcpy(w, t, wl < sizeof w ? wl : sizeof w - 1);
        const char *rest = t + wl;
        rest += strspn(rest, " \t");
        if (word_in(w, OVPN_SKIP))
            continue;
        if (!strcmp(w, "providers") && providers_ok(rest)) {
            fprintf(f, "%s\n", t);
            continue;
        }
        if (!strcmp(w, "redirect-gateway")) {
            *all = 1;
            if (!keep_all)
                continue;
        }
        if (!strcmp(w, "auth-user-pass")) {     /* (a file named there is not read: the password is saved apart) */
            *login = 1;
            continue;
        }
        if (!strcmp(w, "http-proxy") || !strcmp(w, "socks-proxy")) {
            if (!proxy_ok(rest)) {
                snprintf(why, wn, "%s: a server and a port, nothing else (its login is a setting)", w);
                break;
            }
            fprintf(f, "%s\n", t);
            continue;
        }
        if (!strcmp(w, "crl-verify") && crl_folder(rest)) {
            fprintf(f, "%s\n", t);
            continue;
        }
        if (exactly_in(w, OVPN_INSIDE)) {
            if (strncmp(rest, "[inline]", 8))
                snprintf(why, wn, "%s names a file: its text must be inside the config", w);
            continue;
        }
        if (!exactly_in(w, OVPN_LINES)) {       /* OpenVPN knows only small letters */
            snprintf(why, wn, "a line that isn't allowed: %.40s", w);
            break;
        }
        for (const char *c = t; *c; c++)
            if ((unsigned char) *c < 32 && *c != '\t')
                snprintf(why, wn, "a broken line: %.40s", w);
        fprintf(f, "%s\n", t);
    }
    if (f)
        fclose(f);
    if (!*why && (*in || within))
        snprintf(why, wn, "<%s> has no end", *in ? in : "connection");
    if (copy)
        explicit_bzero(copy, strlen(copy));
    free(copy);
    if (*why || !out) {
        if (out)
            explicit_bzero(out, n);
        free(out);
        return NULL;
    }
    return out;
}

/* WireGuard's: PreUp, PostUp and the like are commands for root and never kept; DNS goes to dns */
static char *wg_clean(const char *text, FILE *dns, int *all, char *why, size_t wn)
{
    static const char *const KEEP[] = { "PrivateKey", "Address", "MTU", "ListenPort", "FwMark", "Table", "PublicKey", "PresharedKey",
                                        "AllowedIPs", "Endpoint", "PersistentKeepalive", NULL };
    char *out = NULL, *copy = strdup(text);
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    *why = 0;
    *all = 0;
    for (char *save = NULL, *l = copy ? strtok_r(copy, "\r\n", &save) : NULL; l && f && !*why; l = strtok_r(NULL, "\r\n", &save)) {
        char w[32] = "", *t = l + strspn(l, " \t");
        t[strcspn(t, "#")] = 0;
        if (!*t)
            continue;
        if (!strncasecmp(t, "[Interface]", 11) || !strncasecmp(t, "[Peer]", 6)) {
            fprintf(f, "%s\n", t[1] == 'I' || t[1] == 'i' ? "[Interface]" : "[Peer]");
            continue;
        }
        char *eq = strchr(t, '=');
        snprintf(w, sizeof w, "%.*s", (int) strcspn(t, " \t="), t);
        if (!eq) {
            snprintf(why, wn, "a line that isn't known: %.40s", w);
            break;
        }
        char *v = eq + 1 + strspn(eq + 1, " \t");
        static const char *const AWAY[] = { "SaveConfig", "PreUp", "PostUp", "PreDown", "PostDown", NULL };
        if (word_in(w, AWAY))           /* whatever is in them */
            continue;
        /* keys, addresses, names, numbers: nothing a shell would take apart (wg-quick is one) */
        if (strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/=.:,[]%_- \t") != strlen(v)) {
            snprintf(why, wn, "signs that don't belong there: %.40s", w);
            break;
        }
        if (!strcasecmp(w, "DNS")) {
            for (char *s2 = NULL, *a = strtok_r(v, ", \t", &s2); a; a = strtok_r(NULL, ", \t", &s2))
                if (dns)
                    dns_line(dns, a);
        } else if (word_in(w, KEEP)) {
            *all |= !strcasecmp(w, "AllowedIPs") && (strstr(v, "/0") || strstr(v, "/1,") || (strlen(v) > 1 && !strcmp(v + strlen(v) - 2, "/1")));
            fprintf(f, "%s = %s\n", w, v);
        }
        else
            snprintf(why, wn, "a line that isn't known: %.40s", w);
    }
    if (f)
        fclose(f);
    if (copy)
        explicit_bzero(copy, strlen(copy));
    free(copy);
    if (!*why && out && !strcasestr(out, "PrivateKey"))
        snprintf(why, wn, "no private key in there");
    if (*why || !out) {
        if (out)
            explicit_bzero(out, n);
        free(out);
        return NULL;
    }
    return out;
}

/* ---- saved ---- */
static void path_of(const char *name, char *p, size_t n)
{
    snprintf(p, n, DIR_SAVED "/%s.vpn", name);
}

static SxJson *saved(const char *name)
{
    char p[160];
    if (!name_ok(name))
        return NULL;
    path_of(name, p, sizeof p);
    return sx_json_read_file(p, NULL);
}

static int is_wg(const SxJson *v)
{
    return !strcmp(sx_json_str_or(sx_json_get(v, "type"), ""), "wireguard");
}

/* ---- running? ---- */
static int openvpn_pid(const char *name)
{
    char p[160];
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.pid", name);
    return pid_file(p, "openvpn");
}

static int there(const char *form, const char *name)
{
    char p[160];
    snprintf(p, sizeof p, form, name);
    return access(p, F_OK) == 0;
}

/* WireGuard's config lies in /run while it is up. Without a card: coming up (wg-quick is quick), or nothing */
static int wg_state(const char *name)
{
    char p[160];
    struct stat st;
    snprintf(p, sizeof p, DIR_RUN "/wg/%s.conf", name);
    if (stat(p, &st) != 0)
        return 0;
    if (if_nametoindex(name) != 0)
        return 2;
    return !there(DIR_RUN "/wg/%s.down", name) && time(NULL) - st.st_mtime < 15;
}

/* OpenVPN takes its pid file away when it ends, so a missing one says nothing; the end of its log does
 * (vpn_up() empties the log) */
static int log_ended(const char *name)
{
    char p[160], end[600];
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.log", name);
    FILE *f = fopen(p, "re");
    if (!f)
        return 0;
    if (fseek(f, -(long) (sizeof end - 1), SEEK_END) != 0)
        rewind(f);
    end[fread(end, 1, sizeof end - 1, f)] = 0;
    fclose(f);
    return strstr(end, "process exiting") || strstr(end, "Exiting due to fatal error");
}

/* 0 off, 1 connecting, 2 up; whatever kind it was when it went up */
static int state(const char *name)
{
    char p[160];
    struct stat st;
    int wg = wg_state(name);
    if (wg)
        return wg;
    if (openvpn_pid(name))
        return there(DIR_RUN "/vpn-%s.up", name) ? 2 : 1;
    if (log_ended(name))
        return 0;
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.conf", name);        /* just started: its pid file is still to come */
    return stat(p, &st) == 0 && time(NULL) - st.st_mtime < 5;
}

static int same_part(const char *a, const char *b, const char *tag)
{
    char *x = vpn_part(a, tag), *y = vpn_part(b, tag);
    int same = x && y ? !strcmp(x, y) : !x && !y;
    if (x)
        explicit_bzero(x, strlen(x));
    if (y)
        explicit_bzero(y, strlen(y));
    free(x);
    free(y);
    return same;
}

/* all its lines, a second one too */
static int same_lines(const char *a, const char *b, const char *word)
{
    char x[300], y[300];
    for (const char *at = NULL, *bt = NULL;;) {
        int one = vpn_line(a, &at, word, x, sizeof x), two = vpn_line(b, &bt, word, y, sizeof y);
        if (one != two || (one && strcmp(x, y)))
            return 0;
        if (!one)
            return 1;
    }
}

/* who passes as the server is as before, or fewer do: the password goes to nobody new */
static int same_check(const char *old, const char *now)
{
    static const char *const PART[] = { "pkcs12", "peer-fingerprint", NULL }, *const LINE[] = { "tls-cipher", "tls-ciphersuites",
        "tls-cert-profile", NULL }, *const FEWER[] = { "remote-cert-tls", "remote-cert-ku", "remote-cert-eku", "ns-cert-type",
        "verify-x509-name", "crl-verify", NULL };
    char x[8];
    for (int i = 0; PART[i]; i++)
        if (!same_part(old, now, PART[i]))
            return 0;
    for (int i = 0; LINE[i]; i++)
        if (!same_lines(old, now, LINE[i]))
            return 0;
    for (int i = 0; FEWER[i]; i++) {    /* a check that wasn't there may come */
        const char *at = NULL;
        if (vpn_line(old, &at, FEWER[i], x, sizeof x) && !same_lines(old, now, FEWER[i]))
            return 0;
    }
    char *crl = vpn_part(old, "crl-verify");
    int same = !crl || same_part(old, now, "crl-verify");
    free(crl);
    return same;
}

/* the passwords that aren't sent again: each one goes on only to where it went before. NULL, or why it can't stay */
static const char *old_ones(const SxJson *q, const SxJson *was, const char *now, int login, int keep[3])
{
    const char *old = sx_json_str_or(sx_json_get(was, "text"), "");
    int proxy = same_lines(old, now, "http-proxy") && same_lines(old, now, "socks-proxy");
    keep[0] = vpn_same_server(old, now) && same_check(old, now);
    keep[1] = same_part(old, now, "key");
    keep[2] = proxy;
    if (login && !keep[0] && !sx_json_get(q, "password") && *sx_json_str_or(sx_json_get(was, "password"), ""))
        return "another server, CA or check of the server: type the password again";
    if (!proxy && !sx_json_get(q, "proxy_password") && *sx_json_str_or(sx_json_get(q, "proxy_user"), "") &&
        *sx_json_str_or(sx_json_get(was, "proxy_password"), ""))
        return "another proxy: type its password again";
    return NULL;
}

static const char *save(const SxJson *q, const char *name, const char *text, int edit);

const char *vpn_save(const SxJson *q)
{
    static char why[200];
    const char *name = sx_json_str_or(sx_json_get(q, "name"), ""), *text = sx_json_str(sx_json_get(q, "text"));
    if (!name_ok(name))
        return "a VPN's name has 1 to 15 letters, digits, - or _";
    if (!text || !sx_json_bool(sx_json_get(q, "edit"), 0))
        return save(q, name, text, 0);
    /* from the editor: the certificates and keys it never saw back in. Cleaned first, so what puts them in and what
     * looks at the result see the same lines and the same parts: else a key could end up in a part that is shown */
    for (const char *c = text; *c; c++)
        if ((unsigned char) *c < ' ' && *c != '\n' && *c != '\t')
            return "a sign that has no place in a config";
    SxJson *was = saved(name);
    const char *err = !was ? "no such VPN" : is_wg(was) ? "only for OpenVPN" : NULL;
    int login = 0, all = 0;
    char *clean = err ? NULL : ovpn_clean(text, &login, &all, 1, why, sizeof why), *full = NULL;
    if (clean)
        full = vpn_unblank(clean, sx_json_str_or(sx_json_get(was, "text"), ""), login, why, sizeof why);
    if (!err && !full)
        err = *why ? why : "out of memory";
    if (!err)
        err = save(q, name, full, 1);
    if (clean)
        explicit_bzero(clean, strlen(clean));
    free(clean);
    if (full)
        explicit_bzero(full, strlen(full));
    free(full);
    sx_json_free(was);
    return err;
}

static const char *save(const SxJson *q, const char *name, const char *text, int edit)
{
    static char why[200];
    /* what isn't sent stays as it was: the config, the domains, the login */
    SxJson *was = saved(name);
    if (!text && !was)
        return "no such VPN";
    int new_text = text != NULL;
    if (text && was && !edit && !sx_json_bool(sx_json_get(q, "replace"), 0)) {
        sx_json_free(was);
        return "there is a VPN of that name already";
    }
    int wg = !edit && is_wg(text ? q : was), login = 0, all = 0, keep[3] = { !new_text, !new_text, !new_text };
    if (!text)
        text = sx_json_str_or(sx_json_get(was, "text"), "");
    if (wg ? state(name) != 0 && !wg_state(name) : wg_state(name) != 0) {
        sx_json_free(was);
        return "this VPN is up as the other kind: take it down first";
    }
    char *clean = wg ? wg_clean(text, NULL, &all, why, sizeof why) : ovpn_clean(text, &login, &all, 1, why, sizeof why);
    if (!clean) {
        sx_json_free(was);
        return *why ? why : "out of memory";
    }
    const char *no = edit ? old_ones(q, was, clean, login, keep) : NULL;
    if (no) {
        explicit_bzero(clean, strlen(clean));
        free(clean), sx_json_free(was);
        return no;
    }
    /* "all" as asked for; not said: as the config has it */
    const SxJson *asked = sx_json_get(q, "all");
    if (asked && !sx_json_bool(asked, 0) && all && wg) {
        explicit_bzero(clean, strlen(clean));
        free(clean);
        sx_json_free(was);
        return "its AllowedIPs send everything through it";
    }
    all = asked ? sx_json_bool(asked, 0) : all;
    if (!sx_json_get(q, "text")) {
        login = sx_json_bool(sx_json_get(was, "login"), 0);     /* the cleaned config doesn't say it any more */
        if (!asked)
            all = sx_json_bool(sx_json_get(was, "all"), 0);
    }
    SxJson *o = sx_json_new_object(), *d = sx_json_new_array();
    const SxJson *want = sx_json_get(sx_json_get(q, "domains") ? q : was, "domains");
    for (size_t i = 0; i < sx_json_len(want); i++) {
        const char *one = sx_json_str_or(sx_json_at(want, i), "");
        if (!domain_ok(one)) {
            explicit_bzero(clean, strlen(clean));
            snprintf(why, sizeof why, "not a domain: %.60s", one);
            free(clean), sx_json_free(o), sx_json_free(d), sx_json_free(was);
            return why;
        }
        sx_json_push(d, sx_json_new_string(one));
    }
    sx_json_set(o, "type", sx_json_new_string(wg ? "wireguard" : "openvpn"));
    sx_json_set(o, "text", sx_json_new_string(wg ? text : clean));  /* (WireGuard's is cleaned each time it goes up: DNS) */
    sx_json_set(o, "domains", d);
    sx_json_set(o, "all", sx_json_new_bool(all));
    sx_json_set(o, "login", sx_json_new_bool(login));
    const char *from = sx_json_str_or(sx_json_get(new_text && !edit ? q : was, "from"), "");
    if (*from)
        sx_json_set(o, "from", sx_json_new_string(from));
    static const struct { const char *name; int keep; } LOGIN[] = {
        { "user", -1 }, { "password", 0 }, { "key_password", 1 }, { "proxy_user", -1 }, { "proxy_password", 2 } };
    for (size_t i = 0; i < sizeof LOGIN / sizeof LOGIN[0]; i++) {       /* not sent: as it was */
        const char *v = sx_json_str(sx_json_get(q, LOGIN[i].name));
        if (!v && (LOGIN[i].keep < 0 || keep[LOGIN[i].keep]))   /* a new config may be another server: not the old password */
            v = sx_json_str(sx_json_get(was, LOGIN[i].name));
        v = v ? v : "";
        if (strpbrk(v, "\r\n")) {
            explicit_bzero(clean, strlen(clean));
            free(clean), sx_json_free(o), sx_json_free(was);
            return "a line break in the user or the password";
        }
        if (*v || i < 2)
            sx_json_set(o, LOGIN[i].name, sx_json_new_string(v));
    }
    char p[160], *t = sx_json_write(o, 1);
    mkdir("/etc/slynx", 0755);
    mkdir(DIR_SAVED, 0700);
    path_of(name, p, sizeof p);
    int ok = t && put_private(p, t);
    if (t)
        explicit_bzero(t, strlen(t));
    explicit_bzero(clean, strlen(clean));
    free(t), free(clean), sx_json_free(o), sx_json_free(was);
    return ok ? NULL : "the VPN can't be saved";
}

/* ---- up and down ---- */
/* config, password, keys: nothing of it stays in /run */
static void files_off(const char *name)
{
    static const char *const FORM[] = { "/vpn-%s.login", "/vpn-%s.askpass", "/vpn-%s.proxy", "/vpn-%s.conf", "/vpn-%s.pid", "/wg/%s.conf", "/wg/%s.down", NULL };
    char p[160], at[128];
    for (int i = 0; FORM[i]; i++) {
        snprintf(at, sizeof at, FORM[i], name);
        snprintf(p, sizeof p, DIR_RUN "%s", at);
        unlink(p);
    }
}

static void forget_names(const char *name)
{
    char p[160];
    snprintf(p, sizeof p, DIR_RUN "/dns-%s.vpn", name);
    unlink(p);
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.up", name);
    unlink(p);
}

/* its name servers for dns.c; f has the lines "server …" already */
static void domains_of(const SxJson *v, FILE *f)
{
    const SxJson *d = sx_json_get(v, "domains");
    for (size_t i = 0; i < sx_json_len(d); i++)
        dns_line(f, sx_json_str_or(sx_json_at(d, i), ""));
    if (sx_json_bool(sx_json_get(v, "all"), 0))
        fprintf(f, "all 1\n");
}

static int names_put(const char *name, FILE *f, char **t)
{
    char p[160];
    fclose(f);
    snprintf(p, sizeof p, DIR_RUN "/dns-%s.vpn", name);
    int ok = *t && put_private(p, *t);
    free(*t);
    return ok;
}

#define MAX_AGAIN 8
static char AGAIN[MAX_AGAIN][NAME_MAX_VPN + 1];     /* up was asked for while its last OpenVPN was still ending: vpn_look() */

static void again_set(const char *name, int on)
{
    int free_one = -1;
    for (int i = 0; i < MAX_AGAIN; i++) {
        if (!strcmp(AGAIN[i], name)) {
            if (!on)
                *AGAIN[i] = 0;
            return;
        }
        if (free_one < 0 && !*AGAIN[i])
            free_one = i;
    }
    if (on && free_one >= 0)
        snprintf(AGAIN[free_one], sizeof AGAIN[0], "%s", name);
}

/* one of its secrets into a file of its own for OpenVPN, there while it runs */
static int secret_file(const char *name, const char *end, const char *a, const char *b, char p[160])
{
    char t[1200];
    snprintf(p, 160, DIR_RUN "/vpn-%s.%s", name, end);
    int ok = snprintf(t, sizeof t, "%s%s%s\n", a, b ? "\n" : "", b ? b : "") < (int) sizeof t && put_private(p, t);
    explicit_bzero(t, sizeof t);
    return ok;
}

/* "http-proxy server port" with the file its login is in */
static char *with_proxy_login(char *conf, const char *file)
{
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    for (const char *l = conf; f && *l;) {
        const char *e = strchrnul(l, '\n');
        int is = !strncmp(l, "http-proxy ", 11) || !strncmp(l, "socks-proxy ", 12);
        fprintf(f, "%.*s%s%s\n", (int) (e - l), l, is ? " " : "", is ? file : "");
        l = *e ? e + 1 : e;
    }
    if (f)
        fclose(f);
    explicit_bzero(conf, strlen(conf));
    free(conf);
    return out;
}

const char *vpn_up(const char *name)
{
    static char why[200];
    char conf[160], pid[160], log[160], login[160];
    SxJson *v = saved(name);
    const char *err = NULL;
    if (!v)
        return "no such VPN";
    if (state(name) != 0) {
        if (openvpn_pid(name) && !there(DIR_RUN "/vpn-%s.conf", name))     /* vpn_down() took it */
            again_set(name, 1);
        sx_json_free(v);
        return NULL;
    }
    forget_names(name);
    if (is_wg(v)) {
        char *names = NULL, *clean;
        size_t n = 0;
        int every;
        FILE *f = open_memstream(&names, &n);
        mkdir(DIR_RUN "/wg", 0700);
        snprintf(conf, sizeof conf, DIR_RUN "/wg/%s.down", name);
        unlink(conf);
        snprintf(conf, sizeof conf, DIR_RUN "/wg/%s.conf", name);
        if (if_nametoindex(name) != 0)
            err = "there is a card with that name already";
        else if (!(clean = wg_clean(sx_json_str_or(sx_json_get(v, "text"), ""), f, &every, why, sizeof why)))
            err = why;
        else {
            err = put_private(conf, clean) ? NULL : "the config can't be written";
            explicit_bzero(clean, strlen(clean));
            free(clean);
        }
        if (f && !err) {
            domains_of(v, f);
            names_put(name, f, &names);
            spawn((char *[]) { "wg-quick", "up", conf, NULL });
        } else if (f)
            fclose(f), free(names);
        sx_json_free(v);
        return err;
    }
    /* cleaned again: the file is root's, but what runs as root is looked at where it runs */
    int wants = 0, every = 0, all = sx_json_bool(sx_json_get(v, "all"), 0);
    char *clean = ovpn_clean(sx_json_str_or(sx_json_get(v, "text"), ""), &wants, &every, all, why, sizeof why);
    const char *user = sx_json_str_or(sx_json_get(v, "user"), ""), *pass = sx_json_str_or(sx_json_get(v, "password"), "");
    snprintf(conf, sizeof conf, DIR_RUN "/vpn-%s.conf", name);
    snprintf(pid, sizeof pid, DIR_RUN "/vpn-%s.pid", name);
    snprintf(log, sizeof log, DIR_RUN "/vpn-%s.log", name);
    snprintf(login, sizeof login, DIR_RUN "/vpn-%s.login", name);
    const char *key_pass = sx_json_str_or(sx_json_get(v, "key_password"), ""), *px = sx_json_str_or(sx_json_get(v, "proxy_user"), "");
    char askpass[160], proxy[160];
    if (clean && *px)
        clean = secret_file(name, "proxy", px, sx_json_str_or(sx_json_get(v, "proxy_password"), ""), proxy) ? with_proxy_login(clean, proxy) : clean;
    if (!clean)
        err = *why ? why : "out of memory";
    else if (*key_pass && !secret_file(name, "askpass", key_pass, NULL, askpass))
        err = "the key's password can't be written";
    else if (sx_json_bool(sx_json_get(v, "login"), 0) && (!*user || !*pass))
        err = "this VPN wants a user and a password";
    else if (!put_private(conf, clean) || !put_private(log, ""))
        err = "the config can't be written";
    int with = sx_json_bool(sx_json_get(v, "login"), 0);
    if (!err && with) {
        char t[1200];
        if (snprintf(t, sizeof t, "%s\n%s\n", user, pass) >= (int) sizeof t || !put_private(login, t))
            err = "the login can't be written";
        explicit_bzero(t, sizeof t);
    }
    if (!err) {
        char *argv[64] = { "openvpn", "--config", conf, "--daemon", "slynx-net-vpn", "--writepid", pid, "--log-append", log, "--verb", "3",
                           "--script-security", "2", "--up", self_path(), "--down", self_path(), "--up-restart", "--setenv", "slynx_vpn",
                           (char *) name, "--auth-nocache", "--nobind", "--persist-tun" };
        int n = 24;
        if (with)
            argv[n++] = "--auth-user-pass", argv[n++] = login;
        if (*key_pass)
            argv[n++] = "--askpass", argv[n++] = askpass;
        if (all && !every)              /* everything, also where neither the config nor the server says so */
            argv[n++] = "--redirect-gateway", argv[n++] = "def1";
        static char *const EVERY[] = { "redirect-gateway", "route 0.0.0.0 ", "route 128.0.0.0 128.0.0.0", "route-ipv6 ::/", "route-ipv6 2000::/3",
                                       "route-ipv6 8000::/1" };
        for (int i = 0; !all && i < 6; i++)     /* only its own network, whatever the server says */
            argv[n++] = "--pull-filter", argv[n++] = "ignore", argv[n++] = EVERY[i];
        spawn(argv);
    }
    if (clean)
        explicit_bzero(clean, strlen(clean));
    free(clean);
    sx_json_free(v);
    return err;
}

const char *vpn_down(const char *name)
{
    char conf[160], gone[160];
    if (!name_ok(name))
        return "no such VPN";
    SxJson *v = saved(name);
    int st = state(name), known = v != NULL || st != 0, pid = openvpn_pid(name);
    sx_json_free(v);
    if (!known)
        return "no such VPN";
    again_set(name, 0);
    if (st && !pid && !wg_state(name))
        return "it is just starting: try again in a moment";    /* no pid file yet, nothing to stop it by */
    snprintf(conf, sizeof conf, DIR_RUN "/wg/%s.conf", name);
    snprintf(gone, sizeof gone, DIR_RUN "/wg/%s.down", name);
    if (pid)
        kill(pid, SIGTERM);
    if (if_nametoindex(name) != 0 && there(DIR_RUN "/wg/%s.conf", name)) {
        struct stat s;                  /* one wg-quick at a time; still there after 10 s: once more */
        if (stat(gone, &s) != 0 || time(NULL) - s.st_mtime >= 10) {
            put_private(gone, "");      /* vpn_look() takes the config away once wg-quick has read it */
            spawn((char *[]) { "wg-quick", "down", conf, NULL });
        }
    } else if (!pid)
        files_off(name);
    else {                              /* the pid file stays until OpenVPN has ended: vpn_look() */
        snprintf(conf, sizeof conf, DIR_RUN "/vpn-%s.conf", name);
        unlink(conf);
        static const char *const END[] = { "login", "askpass", "proxy" };
        for (int i = 0; i < 3; i++) {
            snprintf(conf, sizeof conf, DIR_RUN "/vpn-%s.%s", name, END[i]);
            unlink(conf);
        }
    }
    forget_names(name);
    return NULL;
}

const char *vpn_forget(const char *name)
{
    char p[160];
    SxJson *v = saved(name);
    if (!v)
        return "no such VPN";
    sx_json_free(v);
    const char *no = vpn_down(name);
    if (no)
        return no;
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.log", name);
    unlink(p);
    path_of(name, p, sizeof p);
    return unlink(p) == 0 ? NULL : strerror(errno);
}

/* the last line of OpenVPN's log that says why it didn't work */
static void trouble(const char *name, char *out, size_t n)
{
    static const char *const SAYS[] = { "AUTH_FAILED", "ERROR", "Cannot", "cannot", "failed", "Connection refused", "timed out",
                                        "Options error", NULL };
    char p[160], line[600];
    *out = 0;
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.log", name);
    FILE *f = fopen(p, "re");
    while (f && fgets(line, sizeof line, f))
        for (int i = 0; SAYS[i] && !strstr(line, "Note: ") && !strstr(line, "WARNING: ") && !strstr(line, "DEPRECAT"); i++)
            if (strstr(line, SAYS[i])) {
                const char *t = strlen(line) > 20 && isdigit((unsigned char) *line) ? line + 20 : line;    /* without the date */
                int k = 0;
                for (; *t && *t != '\n' && k < (int) n - 1; t++)
                    out[k++] = (unsigned char) *t < 32 || (unsigned char) *t > 126 ? '?' : *t;
                out[k] = 0;
                break;
            }
    if (f)
        fclose(f);
}

SxJson *vpn_list(void)
{
    SxJson *all = sx_json_new_array();
    DIR *d = opendir(DIR_SAVED);
    for (struct dirent *e; d && (e = readdir(d));) {
        char name[64], why[200];
        size_t l = strlen(e->d_name);
        if (l < 5 || l > 60 || strcmp(e->d_name + l - 4, ".vpn"))
            continue;
        snprintf(name, sizeof name, "%.*s", (int) (l - 4), e->d_name);
        SxJson *v = saved(name);
        if (!v)
            continue;
        SxJson *o = sx_json_new_object();
        int wg = is_wg(v), st = state(name);
        sx_json_set(o, "name", sx_json_new_string(name));
        sx_json_set(o, "type", sx_json_new_string(wg ? "wireguard" : "openvpn"));
        sx_json_set(o, "state", sx_json_new_string(st == 2 ? "up" : st ? "connecting" : "off"));
        sx_json_set(o, "domains", sx_json_copy(sx_json_get(v, "domains")));
        sx_json_set(o, "all", sx_json_new_bool(sx_json_bool(sx_json_get(v, "all"), 0)));
        sx_json_set(o, "user", sx_json_new_string(sx_json_str_or(sx_json_get(v, "user"), "")));
        sx_json_set(o, "login", sx_json_new_bool(sx_json_bool(sx_json_get(v, "login"), 0)));
        sx_json_set(o, "password", sx_json_new_bool(*sx_json_str_or(sx_json_get(v, "password"), "") != 0));     /* there is one */
        if (!wg && st != 2) {
            trouble(name, why, sizeof why);
            sx_json_set(o, "trouble", sx_json_new_string(why));
        }
        sx_json_push(all, o);
        sx_json_free(v);
    }
    if (d)
        closedir(d);
    return all;
}

SxJson *vpn_get(const char *name)
{
    SxJson *v = saved(name);
    if (!v || is_wg(v)) {
        sx_json_free(v);
        return NULL;
    }
    const char *full = sx_json_str_or(sx_json_get(v, "text"), "");
    int all = sx_json_bool(sx_json_get(v, "all"), 0), st = state(name);
    char *text = vpn_blank(full), *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    /* as the switches say: the cleaned config has no login line, and a redirect-gateway that doesn't count with Split tunnel */
    for (char *save = NULL, *l = text ? strtok_r(text, "\n", &save) : NULL; f && l; l = strtok_r(NULL, "\n", &save))
        if (all || strncmp(l + strspn(l, " \t"), "redirect-gateway", 16))
            fprintf(f, "%s\n", l);
    if (f && sx_json_bool(sx_json_get(v, "login"), 0))
        fprintf(f, "auth-user-pass\n");
    if (f)
        fclose(f);
    SxJson *o = sx_json_new_object(), *pub = sx_json_new_object();
    static const char *const PUBLIC[] = { "ca", "cert", "extra-certs" };
    for (int i = 0; i < 3; i++) {
        char *part = vpn_part(full, PUBLIC[i]), *certs = part ? vpn_certs(part) : NULL;
        if (certs)
            sx_json_set(pub, PUBLIC[i], sx_json_new_string(certs));
        if (part)
            explicit_bzero(part, strlen(part));
        free(part);
        free(certs);
    }
    sx_json_set(o, "ok", sx_json_new_bool(1));
    sx_json_set(o, "text", sx_json_new_string(out ? out : ""));
    sx_json_set(o, "parts", pub);
    sx_json_set(o, "all", sx_json_new_bool(all));
    sx_json_set(o, "state", sx_json_new_string(st == 2 ? "up" : st ? "connecting" : "off"));
    sx_json_set(o, "domains", sx_json_copy(sx_json_get(v, "domains")));
    static const char *const PLAIN[] = { "user", "proxy_user" }, *const SECRET[] = { "password", "key_password", "proxy_password" };
    for (int i = 0; i < 2; i++)
        sx_json_set(o, PLAIN[i], sx_json_new_string(sx_json_str_or(sx_json_get(v, PLAIN[i]), "")));
    for (int i = 0; i < 3; i++)         /* only whether there is one */
        sx_json_set(o, SECRET[i], sx_json_new_bool(*sx_json_str_or(sx_json_get(v, SECRET[i]), "") != 0));
    free(text);
    free(out);
    sx_json_free(v);
    return o;
}

/* what is left of a VPN that ended, also of one that isn't saved any more */
static void look_in(const char *dir, const char *start, const char *end)
{
    DIR *d = opendir(dir);
    size_t sl = strlen(start), el = strlen(end);
    for (struct dirent *e; d && (e = readdir(d));) {
        char name[NAME_MAX_VPN + 1];
        size_t l = strlen(e->d_name);
        if (l <= sl + el || l - sl - el > NAME_MAX_VPN || strncmp(e->d_name, start, sl) || strcmp(e->d_name + l - el, end))
            continue;
        snprintf(name, sizeof name, "%.*s", (int) (l - sl - el), e->d_name + sl);
        if (name_ok(name) && state(name) == 0) {
            files_off(name);
            forget_names(name);
        }
    }
    if (d)
        closedir(d);
}

static void leftovers(void)
{
    look_in(DIR_RUN, "vpn-", ".conf");
    look_in(DIR_RUN, "vpn-", ".login");
    look_in(DIR_RUN, "vpn-", ".askpass");
    look_in(DIR_RUN, "vpn-", ".proxy");
    look_in(DIR_RUN, "vpn-", ".pid");
    look_in(DIR_RUN, "dns-", ".vpn");
    look_in(DIR_RUN "/wg", "", ".conf");
}

void vpn_look(void)
{
    leftovers();
    for (int i = 0; i < MAX_AGAIN; i++)
        if (*AGAIN[i] && state(AGAIN[i]) == 0) {
            char name[sizeof AGAIN[0]];
            memcpy(name, AGAIN[i], sizeof name);
            *AGAIN[i] = 0;
            vpn_up(name);
        }
}

/* ---- OpenVPN's up and down script ---- */
/* the card's address that leads to the server: OpenVPN doesn't say, the kernel does */
static void own_address(char own[INET6_ADDRSTRLEN])
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(9) };
    struct sockaddr_in6 b = { .sin6_family = AF_INET6, .sin6_port = htons(9) };
    const char *four = getenv("trusted_ip"), *six = getenv("trusted_ip6");
    int is_four = four && inet_pton(AF_INET, four, &a.sin_addr) == 1, is_six = !is_four && six && inet_pton(AF_INET6, six, &b.sin6_addr) == 1;
    int fd = is_four || is_six ? socket(is_four ? AF_INET : AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0) : -1;
    socklen_t l = is_four ? sizeof a : sizeof b;
    *own = 0;
    if (fd >= 0 && connect(fd, is_four ? (struct sockaddr *) &a : (struct sockaddr *) &b, l) == 0 &&
        getsockname(fd, is_four ? (struct sockaddr *) &a : (struct sockaddr *) &b, &l) == 0)
        inet_ntop(is_four ? AF_INET : AF_INET6, is_four ? (void *) &a.sin_addr : (void *) &b.sin6_addr, own, INET6_ADDRSTRLEN);
    if (fd >= 0)
        close(fd);
}

/* OpenVPN itself notices only after minutes. (WireGuard goes on over the new way by itself) */
void vpn_moved(const char *ip)
{
    SxJson *all = vpn_list();
    for (size_t i = 0; i < sx_json_len(all); i++) {
        const char *name = sx_json_str_or(sx_json_get(sx_json_at(all, i), "name"), "");
        char p[160], own[INET6_ADDRSTRLEN] = "";
        snprintf(p, sizeof p, DIR_RUN "/vpn-%s.up", name);
        FILE *f = openvpn_pid(name) ? fopen(p, "re") : NULL;
        if (!f)
            continue;
        if (!fgets(own, sizeof own, f))
            *own = 0;
        fclose(f);
        if (strcmp(own, ip))
            continue;
        say("%s: connected again, its address %s is gone", name, ip);
        if (!vpn_down(name))
            again_set(name, 1);
    }
    sx_json_free(all);
}

int vpn_hook(void)
{
    const char *name = getenv("slynx_vpn"), *what = getenv("script_type");
    if (!name || !what || !name_ok(name))
        return 0;
    if (!strcmp(what, "down")) {
        forget_names(name);
        return 1;
    }
    SxJson *v = saved(name);
    char *t = NULL, var[64], p[160];
    size_t n = 0;
    FILE *f = open_memstream(&t, &n);
    if (!f)
        return sx_json_free(v), 0;
    for (int i = 1; i < 100; i++) {     /* foreign_option_1=dhcp-option DNS 172.18.2.12 */
        snprintf(var, sizeof var, "foreign_option_%d", i);
        const char *o = getenv(var);
        char kind[32], val[300];
        if (!o)
            break;
        if (sscanf(o, "dhcp-option %31s %299s", kind, val) == 2 &&
            (!strcasecmp(kind, "DNS") || !strcasecmp(kind, "DNS6") || !strcasecmp(kind, "DOMAIN") || !strcasecmp(kind, "DOMAIN-SEARCH") ||
             !strcasecmp(kind, "DOMAIN-ROUTE")))
            dns_line(f, val);
    }
    for (int s = 0; s <= 8; s++)        /* the newer way: dns_server_1_address_1, dns_server_1_resolve_domain_1 */
        for (int i = 1; i < 9; i++) {
            static const char *const FORM[] = { "dns_server_%d_address_%d", "dns_server_%d_resolve_domain_%d" };
            for (int k = 0; k < 2; k++) {
                snprintf(var, sizeof var, FORM[k], s, i);
                if (getenv(var))
                    dns_line(f, getenv(var));
            }
        }
    domains_of(v, f);
    int ok = names_put(name, f, &t);
    snprintf(p, sizeof p, DIR_RUN "/vpn-%s.up", name);
    char own[INET6_ADDRSTRLEN];
    own_address(own);
    const char *t4 = getenv("ifconfig_local"), *t6 = getenv("ifconfig_ipv6_local");
    if (*own && ((t4 && !strcmp(own, t4)) || (t6 && !strcmp(own, t6))))
        *own = 0;                       /* the tunnel's own: not a card's */
    if (*own || access(p, F_OK) != 0)   /* (connected again without a new one: the one from before) */
        put_private(p, own);            /* the address it goes out from: vpn_moved() */
    sx_json_free(v);
    return ok;
}

int vpn_from(const char *uuid)
{
    DIR *d = opendir(DIR_SAVED);
    int yes = 0;
    for (struct dirent *e; d && !yes && (e = readdir(d));) {
        char name[64];
        size_t l = strlen(e->d_name);
        if (l < 5 || l > 60 || strcmp(e->d_name + l - 4, ".vpn"))
            continue;
        snprintf(name, sizeof name, "%.*s", (int) (l - 4), e->d_name);
        SxJson *v = saved(name);
        yes = *uuid && !strcmp(sx_json_str_or(sx_json_get(v, "from"), ""), uuid);
        sx_json_free(v);
    }
    if (d)
        closedir(d);
    return yes;
}

void vpn_free_name(char name[16])
{
    char first[16], end[8], p[160];
    snprintf(first, sizeof first, "%s", name);
    for (int no = 2; no < 100; no++) {
        path_of(name, p, sizeof p);
        if (access(p, F_OK) != 0)
            return;
        snprintf(end, sizeof end, "-%d", no);
        snprintf(name, 16, "%.*s%s", (int) (NAME_MAX_VPN - strlen(end)), first, end);
    }
}

int vpn_all_down(void)
{
    SxJson *all = vpn_list();
    int n = 0;
    memset(AGAIN, 0, sizeof AGAIN);     /* none is to come back */
    for (size_t i = 0; i < sx_json_len(all); i++) {
        const char *name = sx_json_str_or(sx_json_get(sx_json_at(all, i), "name"), "");
        if (state(name) != 0) {
            n++;
            vpn_down(name);
        }
    }
    sx_json_free(all);
    leftovers();                        /* configs, keys of the ones that ended: nobody looks after this */
    return n;
}

void vpn_name_of(const char *file, char out[16])
{
    size_t l = strlen(file), k = 0;
    if (l > 5 && (!strcasecmp(file + l - 5, ".ovpn") || !strcasecmp(file + l - 5, ".conf")))
        l -= 5;
    for (size_t i = 0; i < l && k < NAME_MAX_VPN; i++) {
        unsigned char c = (unsigned char) file[i];
        int fits = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (fits || (k && out[k - 1] != '-'))
            out[k++] = fits ? (char) c : '-';
    }
    while (k && out[k - 1] == '-')
        k--;
    out[k] = 0;
    if (!k)
        snprintf(out, 16, "vpn");
}
