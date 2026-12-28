/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* An OpenVPN connection of slynx-net: all its settings in one window, two columns, and the config as text.
 *
 * The text is what counts: a field reads its option there and writes it there, so both always say the same,
 * and an option without a field stays. Certificates and keys never come here: their parts say VPN_KEPT, and
 * slynx-net puts them back in. A file chosen here goes in when it's saved. The passwords are fields only.
 * slynx-net looks at every line it's sent, whether a field or the user wrote it (apps/net/vpn.c). */
#define _GNU_SOURCE
#include "sys.h"
#include "json.h"
#include "netsx.h"
#include "ovpndlg.h"
#include "ovpntext.h"
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#define MAX_OPEN 8
#define VPN_KEPT "(kept by slynx-net)"
#define FILE_MOST 200000

enum { T_ENTRY, T_NUM, T_CHOICE, T_TICK, T_FILE, T_SECRET };
/* what isn't just "word value" */
enum { S_LINE, S_SERVERS, S_PROTO, S_KIND, S_USER, S_PASS, S_KEYPASS, S_LOCAL, S_REMOTE, S_OWN, S_ROUTES, S_DOMAINS, S_DNS, S_DEV, S_DEVNAME,
       S_HIGHEST, S_TLSMIN, S_XMODE, S_XFILE, S_NAME, S_NAMEHOW, S_CRLDIR, S_COMP, S_PROXY, S_PHOST, S_PPORT, S_PUSER, S_PPASS };
enum { G_CA = 1, G_CERT, G_USER, G_STATIC, G_XKEY, G_XDIR, G_PROXY };
enum { K_CERT, K_PASS, K_BOTH, K_STATIC };

typedef struct {
    int id, type;
    const char *word, *label, *hint;    /* word: the option, or the part of a T_FILE. hint: the default, or T_TICK's text */
    const char *const *vals, *const *names;
    int n, group;
    const char *section;
} Field;

static const char *const KIND_V[] = { "0", "1", "2", "3" };
static const char *const KIND_N[] = { N_("Certificates"), N_("User name and password"), N_("Password and certificates"), N_("Static key (outdated)") };
static const char *const PROTO_V[] = { "", "udp", "tcp-client", "udp4", "tcp4-client", "udp6", "tcp6-client" };
static const char *const PROTO_N[] = { N_("UDP (default)"), "UDP", "TCP", N_("UDP, IPv4 only"), N_("TCP, IPv4 only"), N_("UDP, IPv6 only"), N_("TCP, IPv6 only") };
static const char *const DIR_V[] = { "", "0", "1" };
static const char *const DIR_N[] = { N_("none"), "0", "1" };
static const char *const CIPHER_V[] = { "", "AES-256-GCM", "AES-128-GCM", "CHACHA20-POLY1305", "AES-256-CBC", "AES-128-CBC", "BF-CBC" };
static const char *const CIPHER_N[] = { N_("none (default)"), "AES-256-GCM", "AES-128-GCM", "CHACHA20-POLY1305", "AES-256-CBC", "AES-128-CBC", N_("BF-CBC (weak)") };
static const char *const AUTH_V[] = { "", "SHA256", "SHA384", "SHA512", "SHA1", "MD5" };
static const char *const AUTH_N[] = { N_("SHA1 (default)"), "SHA256", "SHA384", "SHA512", "SHA1", N_("MD5 (weak)") };
static const char *const TLS_V[] = { "", "1.0", "1.1", "1.2", "1.3" };
static const char *const TLSMIN_N[] = { N_("1.2 (default)"), "1.0", "1.1", "1.2", "1.3" };
static const char *const TLSMAX_N[] = { N_("the highest (default)"), "1.0", "1.1", "1.2", "1.3" };
static const char *const X_V[] = { "", "tls-auth", "tls-crypt", "tls-crypt-v2" };
static const char *const X_N[] = { N_("none"), "TLS auth", "TLS crypt", "TLS crypt v2" };
static const char *const HOW_V[] = { "name", "name-prefix", "subject" };
static const char *const HOW_N[] = { N_("is its common name"), N_("its common name begins so"), N_("is its whole subject") };
static const char *const TYPE_V[] = { "", "server", "client" };
static const char *const TYPE_N[] = { N_("not checked (default)"), N_("a server's"), N_("a client's") };
static const char *const DEV_V[] = { "tun", "tap" };
static const char *const DEV_N[] = { N_("tun (default)"), "tap" };
static const char *const COMP_V[] = { "", "lz4-v2", "lz4", "lzo", "stub-v2", "migrate" };
static const char *const COMP_N[] = { N_("none (default)"), "LZ4 v2", "LZ4", "LZO", N_("none, but the server may"), N_("asks the server to stop") };
static const char *const DISC_V[] = { "", "yes", "maybe", "no" };
static const char *const DISC_N[] = { N_("the system's (default)"), N_("always"), N_("by route"), N_("never") };
static const char *const PROXY_V[] = { "", "http-proxy", "socks-proxy" };
static const char *const PROXY_N[] = { N_("none"), "HTTP", "SOCKS 5" };

#define CH(v, n) v, n, sizeof v / sizeof v[0]
#define NOCH NULL, NULL, 0
#define RIGHT_FROM "data-ciphers"       /* this field begins the right column */
static const Field F[] = {
    { S_SERVERS, T_ENTRY, "remote", N_("Address"), "vpn.example.com:1194:udp, …", NOCH, 0, N_("Server") },
    { S_LINE, T_NUM, "port", N_("Port"), "1194", NOCH, 0, 0 },
    { S_PROTO, T_CHOICE, "proto", N_("Protocol"), 0, CH(PROTO_V, PROTO_N), 0, 0 },
    { S_LINE, T_TICK, "remote-random", 0, N_("Several addresses: in random order"), NOCH, 0, 0 },
    { S_LINE, T_TICK, "remote-random-hostname", 0, N_("Random name before the address, against DNS caches"), NOCH, 0, 0 },
    { S_LINE, T_NUM, "connect-timeout", N_("Next address after"), N_("120 s"), NOCH, 0, 0 },

    { S_KIND, T_CHOICE, "", N_("Login with"), 0, CH(KIND_V, KIND_N), 0, N_("Login") },
    { S_LINE, T_FILE, "ca", N_("CA certificate"), 0, NOCH, G_CA, 0 },
    { S_LINE, T_FILE, "cert", N_("Your certificate"), 0, NOCH, G_CERT, 0 },
    { S_LINE, T_FILE, "key", N_("Your key"), 0, NOCH, G_CERT, 0 },
    { S_KEYPASS, T_SECRET, "key_password", N_("Password of the key"), N_("empty: it has none"), NOCH, G_CERT, 0 },
    { S_LINE, T_FILE, "extra-certs", N_("Intermediate certificates"), 0, NOCH, G_CERT, 0 },
    { S_USER, T_ENTRY, "user", N_("User name"), 0, NOCH, G_USER, 0 },
    { S_PASS, T_SECRET, "password", N_("Password"), 0, NOCH, G_USER, 0 },
    { S_LINE, T_FILE, "secret", N_("Static key"), 0, NOCH, G_STATIC, 0 },
    { S_LINE, T_CHOICE, "key-direction", N_("Its direction"), 0, CH(DIR_V, DIR_N), G_STATIC, 0 },
    { S_LOCAL, T_ENTRY, "ifconfig", N_("Your address in the VPN"), "10.8.0.2", NOCH, G_STATIC, 0 },
    { S_REMOTE, T_ENTRY, "ifconfig", N_("The server's"), "10.8.0.1", NOCH, G_STATIC, 0 },

    { S_OWN, T_TICK, "", 0, N_("Split tunnel: only the networks of the VPN"), NOCH, 0, N_("Routing and DNS") },
    { S_ROUTES, T_ENTRY, "route", N_("More networks"), "172.18.0.0/16, …", NOCH, 0, 0 },
    { S_DOMAINS, T_ENTRY, "", N_("Domains"), "example.com, …", NOCH, 0, 0 },
    { S_DNS, T_ENTRY, "dhcp-option", N_("Name servers"), N_("the VPN's own"), NOCH, 0, 0 },
    { S_LINE, T_TICK, "allow-pull-fqdn", 0, N_("The server may send names as routes"), NOCH, 0, 0 },

    { S_LINE, T_ENTRY, "data-ciphers", N_("Ciphers"), "AES-256-GCM:AES-128-GCM:CHACHA20-POLY1305", NOCH, 0, N_("Encryption") },
    { S_LINE, T_CHOICE, "data-ciphers-fallback", N_("For old servers"), 0, CH(CIPHER_V, CIPHER_N), 0, 0 },
    { S_LINE, T_CHOICE, "cipher", N_("Cipher (outdated)"), 0, CH(CIPHER_V, CIPHER_N), 0, 0 },
    { S_LINE, T_CHOICE, "auth", "HMAC", 0, CH(AUTH_V, AUTH_N), 0, 0 },
    { S_TLSMIN, T_CHOICE, "tls-version-min", N_("TLS at least"), 0, CH(TLS_V, TLSMIN_N), 0, 0 },
    { S_HIGHEST, T_TICK, "tls-version-min", 0, N_("If this PC has no such TLS: its highest"), NOCH, 0, 0 },
    { S_LINE, T_CHOICE, "tls-version-max", N_("TLS at most"), 0, CH(TLS_V, TLSMAX_N), 0, 0 },
    { S_LINE, T_ENTRY, "tls-cipher", N_("TLS ciphers"), N_("OpenSSL's own"), NOCH, 0, 0 },
    { S_XMODE, T_CHOICE, "", N_("Extra key"), 0, CH(X_V, X_N), 0, 0 },
    { S_XFILE, T_FILE, "", N_("Its file"), 0, NOCH, G_XKEY, 0 },
    { S_LINE, T_CHOICE, "key-direction", N_("Its direction"), 0, CH(DIR_V, DIR_N), G_XDIR, 0 },
    { S_LINE, T_NUM, "reneg-sec", N_("New keys every"), N_("3600 s"), NOCH, 0, 0 },

    { S_LINE, T_CHOICE, "remote-cert-tls", N_("Certificate type"), 0, CH(TYPE_V, TYPE_N), 0, N_("Check of the server") },
    { S_LINE, T_CHOICE, "ns-cert-type", N_("Netscape type (outdated)"), 0, CH(TYPE_V, TYPE_N), 0, 0 },
    { S_NAME, T_ENTRY, "verify-x509-name", N_("Name"), N_("not checked"), NOCH, 0, 0 },
    { S_NAMEHOW, T_CHOICE, "verify-x509-name", N_("The name"), 0, CH(HOW_V, HOW_N), 0, 0 },
    { S_LINE, T_FILE, "crl-verify", N_("Revoked certificates"), 0, NOCH, 0, 0 },
    { S_CRLDIR, T_ENTRY, "crl-verify", N_("… or their folder"), N_("/etc/vpn/revoked"), NOCH, 0, 0 },

    { S_DEV, T_CHOICE, "dev", N_("Device"), 0, CH(DEV_V, DEV_N), 0, N_("Connection") },
    { S_DEVNAME, T_ENTRY, "dev", N_("Its name"), N_("the next free one"), NOCH, 0, 0 },
    { S_LINE, T_NUM, "tun-mtu", "MTU", "1500", NOCH, 0, 0 },
    { S_LINE, T_NUM, "fragment", N_("UDP packets at most"), N_("not split"), NOCH, 0, 0 },
    { S_LINE, T_ENTRY, "mssfix", N_("TCP segments (MSS)"), "1492 mtu", NOCH, 0, 0 },
    { S_LINE, T_CHOICE, "mtu-disc", N_("Path MTU discovery"), 0, CH(DISC_V, DISC_N), 0, 0 },
    { S_LINE, T_NUM, "ping", N_("Ping every"), N_("the server's"), NOCH, 0, 0 },
    { S_LINE, T_NUM, "ping-restart", N_("No answer: again after"), N_("120 s"), NOCH, 0, 0 },
    { S_LINE, T_NUM, "ping-exit", N_("No answer: end after"), N_("never"), NOCH, 0, 0 },
    { S_COMP, T_CHOICE, "compress", N_("Compression"), 0, CH(COMP_V, COMP_N), 0, 0 },
    { S_LINE, T_TICK, "float", 0, N_("The server may change its address"), NOCH, 0, 0 },
    { S_LINE, T_TICK, "push-peer-info", 0, N_("Tell the server about this PC"), NOCH, 0, 0 },

    { S_PROXY, T_CHOICE, "", N_("Proxy"), 0, CH(PROXY_V, PROXY_N), 0, N_("Proxy") },
    { S_PHOST, T_ENTRY, "", N_("Address"), "proxy.example.com", NOCH, G_PROXY, 0 },
    { S_PPORT, T_NUM, "", N_("Port"), "8080", NOCH, G_PROXY, 0 },
    { S_PUSER, T_ENTRY, "proxy_user", N_("User name"), N_("empty: none needed"), NOCH, G_PROXY, 0 },
    { S_PPASS, T_SECRET, "proxy_password", N_("Password"), 0, NOCH, G_PROXY, 0 },
};
#define N_F ((int) (sizeof F / sizeof F[0]))
#define MAX_CHOICE 9

typedef struct {
    SysDialog *d;
    NetConn c;
    int serial;                     /* a file chosen for a window that's gone goes nowhere */
    char *text, *was;               /* the config now; as slynx-net gave it */
    SxJson *got;
    SxWidget *w[N_F], *mark[N_F], *del[N_F], *box;     /* del: Remove, of a file that needn't be there */
    const char *items[N_F][MAX_CHOICE];
    char extra[N_F][80];            /* a value the list doesn't know: shown as it is */
    int kind, xmode, proxy, syncing, choosing;
    struct { char tag[16], from[80]; char *pem; } fresh[10];    /* chosen files, not saved yet */
    int n_fresh;
} Dlg;

static Dlg *OPEN[MAX_OPEN];

static int field(int id)
{
    for (int i = 0; i < N_F; i++)
        if (F[i].id == id)
            return i;
    return 0;
}

static const char *str(const SxJson *o, const char *key)
{
    return sx_json_str_or(sx_json_get(o, key), "");
}

/* ---- certificates and keys ---- */
static const char *tag_of(const Dlg *g, int i)
{
    return F[i].id == S_XFILE ? X_V[g->xmode] : F[i].word;
}

static int has_part(const char *text, const char *tag)
{
    char *p = ot_part(text, tag);
    free(p);
    return p != NULL;
}

/* the saved one again, if there was one */
static void part_back(Dlg *g, const char *tag)
{
    if (!has_part(g->text, tag) && has_part(g->was, tag))
        g->text = ot_part_set(g->text, tag, VPN_KEPT);
}

static const char *fresh_of(const Dlg *g, const char *tag)
{
    for (int i = 0; i < g->n_fresh; i++)
        if (!strcmp(g->fresh[i].tag, tag))
            return g->fresh[i].pem;
    return NULL;
}

/* "vpn.example.com, until 2027-03-04"; 1: no longer valid (or not yet), -1: no certificate */
static int cert_words(const char *pem, char *out, size_t n)
{
    BIO *b = BIO_new_mem_buf(pem, -1);
    X509 *x = b ? PEM_read_bio_X509(b, NULL, NULL, NULL) : NULL;
    int old = -1;
    if (x) {
        char cn[120] = "", day[32] = "?";
        struct tm t;
        if (X509_NAME_get_text_by_NID(X509_get_subject_name(x), NID_commonName, cn, sizeof cn) <= 0)
            X509_NAME_oneline(X509_get_subject_name(x), cn, sizeof cn);
        for (char *c = cn; *c; c++)
            if ((unsigned char) *c < ' ')
                *c = ' ';
        if (ASN1_TIME_to_tm(X509_get0_notAfter(x), &t) == 1)
            strftime(day, sizeof day, "%Y-%m-%d", &t);
        old = X509_cmp_current_time(X509_get0_notAfter(x)) < 0;
        int early = X509_cmp_current_time(X509_get0_notBefore(x)) > 0;
        snprintf(out, n, old ? _("%s, expired %s") : early ? _("%s, not valid yet, until %s") : _("%s, until %s"), cn, day);
        old |= early;
    }
    X509_free(x);
    BIO_free(b);
    return old;
}

static void part_show(Dlg *g, int i)
{
    const char *tag = tag_of(g, i);
    char *in = *tag ? ot_part(g->text, tag) : NULL, t[260];
    int bad = 0;
    if (!in)
        snprintf(t, sizeof t, "%s", _("none"));
    else {
        const char *pem = !strncmp(in, "(new", 4) ? fresh_of(g, tag) : !strncmp(in, VPN_KEPT, strlen(VPN_KEPT))
                          ? sx_json_str(sx_json_get(sx_json_get(g->got, "parts"), tag)) : in;
        int cert = !strcmp(tag, "ca") || !strcmp(tag, "cert") || !strcmp(tag, "extra-certs");
        bad = cert && pem ? cert_words(pem, t, sizeof t) : 0;
        if (!cert || !pem || bad < 0)
            snprintf(t, sizeof t, "%s", !strncmp(in, "(new", 4) ? _("chosen, not saved yet") : cert && pem ? _("can't be read") : _("saved"));
        explicit_bzero(in, strlen(in));
    }
    free(in);
    sx_label_set(g->mark[i], t);
    sx_label_color(g->mark[i], bad ? &sys_app()->theme.danger : NULL);
}

/* of a file only what belongs into that part: a .pem may have the key and the certificates together */
static char *pem_for(const char *tag, const char *text)
{
    const char *kind = !strcmp(tag, "key") ? "PRIVATE KEY-----" : !strcmp(tag, "crl-verify") ? "X509 CRL-----"
                       : !strcmp(tag, "tls-crypt-v2") ? "OpenVPN tls-crypt-v2 client key-----"
                       : !strncmp(tag, "tls-", 4) || !strcmp(tag, "secret") ? "OpenVPN Static key V1-----" : "CERTIFICATE-----";
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    int any = 0;
    for (const char *p = text; f && (p = strstr(p, "-----BEGIN "));) {
        const char *e = strchrnul(p, '\n'), *end = strstr(p, "-----END ");
        if (!end)
            break;
        end = strchrnul(end, '\n');
        size_t k = strlen(kind);
        const char *le = e;
        while (le > p && (le[-1] == '\r' || le[-1] == ' '))
            le--;
        if ((size_t) (le - p) > k && !strncmp(le - k, kind, k)) {
            for (const char *c = p; c < end; c++)
                if (*c != '\r')
                    fputc(*c, f);
            fputc('\n', f);
            any = 1;
        }
        p = end;
    }
    if (f)
        fclose(f);
    if (!any) {
        free(out);
        out = NULL;
    }
    return out;
}

static void show(Dlg *g, SxWidget *but, int from_text);

typedef struct { int serial, i; } Asked;

static void file_chosen(SxApp *a, int code, const char *out, void *data)
{
    (void) a;
    Asked k = *(Asked *) data;
    free(data);
    Dlg *g = NULL;
    for (int i = 0; i < MAX_OPEN; i++)
        if (OPEN[i] && OPEN[i]->serial == k.serial)
            g = OPEN[i];
    if (!g)
        return;
    g->choosing = 0;
    char path[1024] = "", msg[1200];
    if (code == 0 && out)
        snprintf(path, sizeof path, "%.*s", (int) strcspn(out, "\n"), out);
    if (!*path)
        return;
    struct stat st;
    const char *tag = tag_of(g, k.i), *base = strrchr(path, '/');
    FILE *f = stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < FILE_MOST ? fopen(path, "re") : NULL;
    char *t = f ? calloc(1, FILE_MOST + 1) : NULL, *pem = NULL;
    if (t && fread(t, 1, FILE_MOST, f) > 0)
        pem = pem_for(tag, t);
    if (f)
        fclose(f);
    if (t)
        explicit_bzero(t, FILE_MOST);
    free(t);
    base = base ? base + 1 : path;
    if (!pem) {
        snprintf(msg, sizeof msg, _("%s has nothing for \"%s\"."), base, sx_tr(F[k.i].label));
        sys_dialog_status(g->d, msg);
        return;
    }
    int at = 0;
    while (at < g->n_fresh && strcmp(g->fresh[at].tag, tag))
        at++;
    if (at == (int) (sizeof g->fresh / sizeof g->fresh[0])) {
        free(pem);
        return;
    }
    if (at == g->n_fresh)
        g->n_fresh++;
    else if (g->fresh[at].pem)
        explicit_bzero(g->fresh[at].pem, strlen(g->fresh[at].pem)), free(g->fresh[at].pem);
    snprintf(g->fresh[at].tag, sizeof g->fresh[at].tag, "%s", tag);
    snprintf(g->fresh[at].from, sizeof g->fresh[at].from, "(new: %.60s)", base);
    for (char *c = g->fresh[at].from; *c; c++)      /* it becomes a line of the text */
        if ((unsigned char) *c < ' ')
            *c = '?';
    g->fresh[at].pem = pem;
    g->text = ot_part_set(g->text, tag, g->fresh[at].from);
    sys_dialog_status(g->d, "");
    show(g, NULL, 0);
}

static int which(SxWidget *w, SxWidget *const *all)
{
    for (int i = 0; i < N_F; i++)
        if (all[i] == w)
            return i;
    return -1;
}

static void choose(SxWidget *w, void *data)
{
    Dlg *g = data;
    int i = which(w, g->w);
    if (i < 0 || g->choosing || !*tag_of(g, i))
        return;
    Asked *k = malloc(sizeof *k);
    if (!k)
        return;
    *k = (Asked) { g->serial, i };
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (h ? h : "/"), NULL };
    if (sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_QUIET, file_chosen, k) >= 0)
        g->choosing = 1;
    else
        free(k);
}

static void take_away(SxWidget *w, void *data)
{
    Dlg *g = data;
    int i = which(w, g->del);
    if (i >= 0)
        g->text = ot_part_set(g->text, tag_of(g, i), NULL);
    show(g, NULL, 0);
}

/* ---- the lists: "a, b" ↔ a line each ---- */
#define MAX_LIST 40
static int list_in(const char *text, char item[MAX_LIST][300])
{
    int n = 0;
    for (const char *p = text; *p && n < MAX_LIST;) {
        p += strspn(p, " ,;\t");
        size_t k = strcspn(p, " ,;\t");
        if (k)
            snprintf(item[n++], 300, "%.*s", (int) (k < 299 ? k : 299), p);
        p += k;
    }
    return n;
}

/* an entry of the list as its line's rest; 0: it isn't one */
static int item_line(int id, const char *item, char *out, size_t n)
{
    if (id == S_SERVERS)
        return ot_server_to_line(item, out, n);
    if (id == S_ROUTES)
        return ot_net_to_line(item, out, n);
    if (!sx_fitsn(out, n, "%s", item))
        return 0;
    return item[strspn(item, "0123456789abcdefABCDEF.:")] == 0 && strpbrk(item, ".:") != NULL;
}

static void list_write(Dlg *g, int i, const char *val)
{
    static char item[MAX_LIST][300], line[MAX_LIST][320];
    const char *v[MAX_LIST * 2];
    int n = list_in(val, item), k = 0, id = F[i].id;
    for (int a = 0; a < n; a++)
        if (item_line(id, item[a], line[k], sizeof line[0]))
            v[k] = line[k], k++;
    if (id == S_ROUTES) {               /* the ones with a gateway or a name have no place in the field: they stay */
        static char odd[MAX_LIST][320];
        char net[80];
        for (int a = 0, o = 0; k < MAX_LIST * 2 && o < MAX_LIST && ot_get(g->text, "route", a, odd[o], sizeof odd[0]); a++)
            if (!ot_line_to_net(odd[o], net, sizeof net))
                v[k++] = odd[o++];
    }
    g->text = ot_set_all(g->text, F[i].word, id == S_DNS ? "DNS " : "", v, k);
}

static void list_read(const Dlg *g, int i, char *out, size_t n)
{
    char line[400], one[400];
    size_t at = 0;
    *out = 0;
    for (int a = 0; at < n && ot_get(g->text, F[i].word, a, line, sizeof line); a++) {
        if (F[i].id == S_SERVERS)
            ot_line_to_server(line, one, sizeof one);
        else if (F[i].id == S_ROUTES) {
            if (!ot_line_to_net(line, one, sizeof one))
                continue;
        } else if (strncasecmp(line, "DNS ", 4))
            continue;
        else
            snprintf(one, sizeof one, "%s", line + 4);
        at += (size_t) snprintf(out + at, n - at, "%s%s", at ? ", " : "", one);
    }
}

/* ---- one field: out of the text, into the text ---- */
static void name_read(const char *rest, char *name, size_t n, char *how, size_t hn)
{
    const char *e;
    snprintf(how, hn, "subject");       /* OpenVPN's, where the line doesn't say */
    if (*rest == '"' && (e = strchr(rest + 1, '"'))) {
        snprintf(name, n, "%.*s", (int) (e - rest - 1), rest + 1);
        rest = e + 1;
    } else {
        size_t k = strcspn(rest, " \t");
        snprintf(name, n, "%.*s", (int) k, rest);
        rest += k;
    }
    rest += strspn(rest, " \t");
    if (*rest)
        snprintf(how, hn, "%s", rest);
}

static void tls_read(const Dlg *g, char *v, size_t n, int *highest)
{
    char rest[80], more[32] = "", num[32] = "";
    ot_get(g->text, "tls-version-min", 0, rest, sizeof rest);
    sscanf(rest, "%31s %31s", num, more);
    snprintf(v, n, "%s", num);
    *highest = !strcmp(more, "or-highest");
}

static void dev_read(const Dlg *g, char *type, char *name, size_t n)
{
    char dev[80];
    ot_get(g->text, "dev", 0, dev, sizeof dev);
    if (!ot_get(g->text, "dev-type", 0, type, n))
        snprintf(type, n, "%s", !strncmp(dev, "tap", 3) ? "tap" : "tun");
    snprintf(name, n, "%s", strcmp(dev, "tun") && strcmp(dev, "tap") ? dev : "");
}

static void read_field(Dlg *g, int i, char *out, size_t n)
{
    char a[400], b[80];
    int hi;
    *out = 0;
    switch (F[i].id) {
    case S_SERVERS: case S_ROUTES: case S_DNS:
        list_read(g, i, out, n);
        break;
    case S_PROTO:
        ot_get(g->text, "proto", 0, out, n);
        if (!strncmp(out, "tcp", 3) && !strstr(out, "-client"))
            snprintf(out + strlen(out), n - strlen(out), "-client");
        break;
    case S_KIND:
        snprintf(out, n, "%d", g->kind);
        break;
    case S_LOCAL: case S_REMOTE:
        ot_get(g->text, "ifconfig", 0, a, sizeof a);
        hi = (int) strcspn(a, " \t");
        snprintf(out, n, "%.*s", F[i].id == S_LOCAL ? hi : 80, F[i].id == S_LOCAL ? a : a + hi + strspn(a + hi, " \t"));
        break;
    case S_DEV:
        dev_read(g, out, a, sizeof b);
        break;
    case S_DEVNAME:
        dev_read(g, b, out, sizeof b);
        break;
    case S_TLSMIN: case S_HIGHEST:
        tls_read(g, a, sizeof b, &hi);
        snprintf(out, n, "%s", F[i].id == S_TLSMIN ? a : hi ? "1" : "");
        break;
    case S_XMODE:
        snprintf(out, n, "%s", X_V[g->xmode]);
        break;
    case S_NAME: case S_NAMEHOW:
        if (ot_get(g->text, "verify-x509-name", 0, a, sizeof a)) {
            char name[300];
            name_read(a, name, sizeof name, b, sizeof b);
            snprintf(out, n, "%s", F[i].id == S_NAME ? name : b);
        }
        break;
    case S_CRLDIR:
        if (ot_get(g->text, "crl-verify", 0, out, n))
            out[strcspn(out, " \t")] = 0;
        break;
    case S_COMP:
        if (!ot_get(g->text, "compress", 0, out, n) && ot_get(g->text, "comp-lzo", 0, a, sizeof a) && strcmp(a, "no"))
            snprintf(out, n, "lzo");
        break;
    case S_PROXY:
        snprintf(out, n, "%s", PROXY_V[g->proxy]);
        break;
    default:
        if (F[i].type == T_TICK)
            snprintf(out, n, "%s", ot_get(g->text, F[i].word, 0, a, sizeof a) ? "1" : "");
        else
            ot_get(g->text, F[i].word, 0, out, n);
    }
}

static const char *now_in(const Dlg *g, int id)
{
    int i = field(id), k;
    if (F[i].type != T_CHOICE)
        return sx_entry_get(g->w[i]);
    k = sx_dropdown_get(g->w[i]);
    return k < F[i].n ? F[i].vals[k] : g->extra[i];
}

static void kind_set(Dlg *g, int kind)
{
    static const char *const CERT[] = { "cert", "key", "extra-certs" };
    int login = kind == K_PASS || kind == K_BOTH, cert = kind == K_CERT || kind == K_BOTH, st = kind == K_STATIC;
    char a[80];
    g->kind = kind;
    g->text = ot_set(g->text, "auth-user-pass", login ? "" : NULL);
    for (int i = 0; i < 3; i++)
        if (cert)
            part_back(g, CERT[i]);
        else
            g->text = ot_part_set(g->text, CERT[i], NULL);
    if (!cert)
        g->text = ot_part_set(g->text, "pkcs12", NULL);
    else if (!has_part(g->text, "cert"))
        part_back(g, "pkcs12");
    if (st) {
        part_back(g, "secret");
        g->text = ot_set(g->text, "client", NULL);
        g->text = ot_set(g->text, "allow-deprecated-insecure-static-crypto", "");
    } else {
        g->text = ot_part_set(g->text, "secret", NULL);
        g->text = ot_set(g->text, "allow-deprecated-insecure-static-crypto", NULL);
        if (!ot_get(g->text, "client", 0, a, sizeof a) && !ot_get(g->text, "tls-client", 0, a, sizeof a))
            g->text = ot_set(g->text, "client", "");
    }
}

static void write_field(Dlg *g, int i, const char *val)
{
    char a[700], b[80];
    int hi;
    switch (F[i].id) {
    case S_SERVERS: case S_ROUTES: case S_DNS:
        list_write(g, i, val);
        break;
    case S_KIND:
        kind_set(g, atoi(val));
        if ((has_part(g->was, "key") && !has_part(g->text, "key")) || (has_part(g->was, "secret") && !has_part(g->text, "secret")))
            sys_dialog_status(g->d, _("Save removes your key from slynx-net."));
        break;
    case S_LOCAL: case S_REMOTE:
        snprintf(a, sizeof a, "%.80s %.80s", now_in(g, S_LOCAL), now_in(g, S_REMOTE));
        g->text = ot_set(g->text, "ifconfig", strcmp(a, " ") ? a : NULL);
        break;
    case S_DEV: case S_DEVNAME: {
        const char *type = now_in(g, S_DEV), *name = now_in(g, S_DEVNAME);
        snprintf(a, sizeof a, "%.80s", type);
        g->text = ot_set(g->text, "dev", *name ? name : a);
        g->text = ot_set(g->text, "dev-type", *name ? a : NULL);
        break;
    }
    case S_TLSMIN: case S_HIGHEST:
        tls_read(g, b, sizeof b, &hi);
        if (F[i].id == S_TLSMIN)
            snprintf(b, sizeof b, "%s", val);
        else
            hi = *val != 0;
        if (hi && !*b)
            snprintf(b, sizeof b, "1.2");
        snprintf(a, sizeof a, "%s%s", b, hi ? " or-highest" : "");
        g->text = ot_set(g->text, "tls-version-min", *b ? a : NULL);
        break;
    case S_XMODE:
        for (int k = 1; k < 4; k++) {
            if (strcmp(val, X_V[k]))
                g->text = ot_part_set(g->text, X_V[k], NULL);
            else
                g->xmode = k, part_back(g, X_V[k]);
        }
        if (!*val)
            g->xmode = 0;
        if (g->xmode != 1 && g->kind != K_STATIC)
            g->text = ot_set(g->text, "key-direction", NULL);
        break;
    case S_NAME: case S_NAMEHOW: {
        const char *name = now_in(g, S_NAME);
        int q = strpbrk(name, " \t") != NULL;
        snprintf(a, sizeof a, "%s%.500s%s %s", q ? "\"" : "", name, q ? "\"" : "", now_in(g, S_NAMEHOW));
        g->text = ot_set(g->text, "verify-x509-name", *name ? a : NULL);
        break;
    }
    case S_CRLDIR:
        snprintf(a, sizeof a, "%.500s dir", val);
        g->text = ot_set(g->text, "crl-verify", *val ? a : NULL);
        break;
    case S_COMP:
        g->text = ot_set(g->text, "comp-lzo", NULL);
        g->text = ot_set(g->text, "compress", *val ? val : NULL);
        break;
    case S_PROXY: case S_PHOST: case S_PPORT: {
        const char *host = now_in(g, S_PHOST), *port = now_in(g, S_PPORT);
        g->proxy = sx_dropdown_get(g->w[field(S_PROXY)]);
        snprintf(a, sizeof a, "%.300s %s", host, *port ? port : g->proxy == 2 ? "1080" : "8080");
        for (int k = 1; k < 3; k++)
            g->text = ot_set(g->text, PROXY_V[k], g->proxy == k && *host ? a : NULL);
        break;
    }
    case S_USER: case S_PASS: case S_KEYPASS: case S_PUSER: case S_PPASS: case S_DOMAINS:
        break;                          /* not in the text: read when it's saved */
    case S_OWN:
        if (*val)                       /* (off: everything goes through it, the line isn't needed) */
            g->text = ot_set(g->text, "redirect-gateway", NULL);
        break;
    default:
        g->text = ot_set(g->text, F[i].word, F[i].type == T_TICK ? *val ? "" : NULL : *val ? val : NULL);
    }
}

/* ---- the window follows the text ---- */
static void look_at_text(Dlg *g)
{
    char a[400];
    int login = ot_get(g->text, "auth-user-pass", 0, a, sizeof a), cert = has_part(g->text, "cert") || has_part(g->text, "pkcs12");
    g->kind = has_part(g->text, "secret") ? K_STATIC : login && cert ? K_BOTH : login ? K_PASS : K_CERT;
    g->xmode = 0;
    for (int k = 1; k < 4; k++)
        if (has_part(g->text, X_V[k]))
            g->xmode = k;
    g->proxy = 0;
    for (int k = 1; k < 3; k++)
        if (ot_get(g->text, PROXY_V[k], 0, a, sizeof a)) {
            char host[300] = "", port[20] = "";
            g->proxy = k;
            sscanf(a, "%299s %19s", host, port);
            sx_entry_set(g->w[field(S_PHOST)], host);
            sx_entry_set(g->w[field(S_PPORT)], port);
        }
}

/* but: the field being typed in stays as it is. from_text: the text was edited, it isn't written again */
static void show(Dlg *g, SxWidget *but, int from_text)
{
    static char val[4096];
    SysForm *f = sys_dialog_form(g->d);
    g->syncing = 1;
    if (from_text)
        look_at_text(g);
    for (int i = 0; i < N_F; i++) {
        const Field *d = &F[i];
        if (d->type == T_FILE) {
            part_show(g, i);
            continue;
        }
        if (g->w[i] == but || d->type == T_SECRET || d->id == S_USER || d->id == S_PUSER || d->id == S_DOMAINS || d->id == S_OWN ||
            d->id == S_PHOST || d->id == S_PPORT)
            continue;
        read_field(g, i, val, sizeof val);
        if (d->type == T_TICK)
            sx_check_set(g->w[i], *val != 0);
        else if (d->type == T_CHOICE) {
            int at = -1, n = d->n;
            for (int k = 0; k < d->n; k++) {
                g->items[i][k] = sx_tr(d->names[k]);
                if (!strcasecmp(val, d->vals[k]))
                    at = k;
            }
            if (at < 0 && *val) {
                snprintf(g->extra[i], sizeof g->extra[i], "%.79s", val);
                g->items[i][n] = g->extra[i];
                at = n++;
            }
            sx_dropdown_set_items(g->w[i], g->items[i], n, at < 0 ? 0 : at);
        } else if (strcmp(sx_entry_get(g->w[i]), val))
            sx_entry_set(g->w[i], val);
    }
    int st = g->kind == K_STATIC;
    form_show_group(f, G_CA, !st);
    form_show_group(f, G_CERT, g->kind == K_CERT || g->kind == K_BOTH);
    form_show_group(f, G_USER, g->kind == K_PASS || g->kind == K_BOTH);
    form_show_group(f, G_STATIC, st);
    form_show_group(f, G_XKEY, g->xmode != 0);
    form_show_group(f, G_XDIR, g->xmode == 1);
    form_show_group(f, G_PROXY, g->proxy != 0);
    if (!from_text && g->box != but)
        sx_textbox_set(g->box, g->text);
    g->syncing = 0;
    sx_window_relayout(form_window(f));
}

static void on_field(SxWidget *w, void *data)
{
    Dlg *g = data;
    int i = which(w, g->w);
    if (g->syncing || i < 0)
        return;
    const Field *d = &F[i];
    char val[4096];
    int k = d->type == T_CHOICE ? sx_dropdown_get(w) : 0;
    snprintf(val, sizeof val, "%s", d->type == T_TICK ? sx_check_get(w) ? "1" : "" : d->type != T_CHOICE ? sx_entry_get(w)
                                    : k < d->n ? d->vals[k] : g->extra[i]);
    sys_dialog_status(g->d, "");
    write_field(g, i, sx_trim(val));
    show(g, w, 0);
}

static void on_text(SxWidget *w, void *data)
{
    Dlg *g = data;
    if (g->syncing)
        return;
    sys_dialog_status(g->d, "");
    free(g->text);
    g->text = strdup(sx_textbox_get(w));
    show(g, w, 1);
}

/* ---- in and out ---- */
static void fresh_away(Dlg *g)
{
    for (int i = 0; i < g->n_fresh; i++)
        if (g->fresh[i].pem) {
            explicit_bzero(g->fresh[i].pem, strlen(g->fresh[i].pem));
            free(g->fresh[i].pem);
        }
    memset(g->fresh, 0, sizeof g->fresh);
    g->n_fresh = 0;
}

static int load(Dlg *g)
{
    SxJson *a = netsx_vpn_get(&g->c);
    if (!a) {
        sys_dialog_status(g->d, _("slynx-net doesn't have this VPN, or doesn't answer."));
        return 0;
    }
    sx_json_free(g->got);
    g->got = a;
    free(g->text), free(g->was);
    g->text = strdup(str(a, "text"));
    g->was = strdup(g->text);
    fresh_away(g);
    char list[2000] = "";
    size_t at = 0;
    const SxJson *d = sx_json_get(a, "domains");
    for (size_t i = 0; i < sx_json_len(d) && at < sizeof list; i++)
        at += (size_t) snprintf(list + at, sizeof list - at, "%s%s", i ? ", " : "", sx_json_str_or(sx_json_at(d, i), ""));
    g->syncing = 1;
    sx_entry_set(g->w[field(S_DOMAINS)], list);
    sx_entry_set(g->w[field(S_USER)], str(a, "user"));
    sx_entry_set(g->w[field(S_PUSER)], str(a, "proxy_user"));
    sx_check_set(g->w[field(S_OWN)], !sx_json_bool(sx_json_get(a, "all"), 0));
    sx_entry_set(g->w[field(S_PHOST)], "");
    sx_entry_set(g->w[field(S_PPORT)], "");
    for (int i = 0; i < N_F; i++)
        if (F[i].type == T_SECRET) {
            sx_entry_set(g->w[i], "");
            sx_entry_placeholder(g->w[i], sx_json_bool(sx_json_get(a, F[i].word), 0) ? _("saved (empty: stays)") : F[i].hint ? sx_tr(F[i].hint) : "");
        }
    sx_textbox_set(g->box, g->text);
    show(g, g->box, 1);
    sys_dialog_asks(g->d, NULL);
    return 1;
}

/* what would be lost or refused, said here in words; 1: nothing */
static int fine(Dlg *g, char *msg, size_t n)
{
    static char item[MAX_LIST][300];
    static const int LISTS[] = { S_SERVERS, S_ROUTES, S_DNS };
    char line[400];
    for (int k = 0; k < 3; k++) {
        int i = field(LISTS[k]), c = list_in(sx_entry_get(g->w[i]), item);
        for (int a = 0; a < c; a++)
            if (!item_line(LISTS[k], item[a], line, sizeof line))
                return snprintf(msg, n, _("Not saved: \"%s\" doesn't fit in %s."), item[a], sx_tr(F[i].label)), 0;
    }
    if (!ot_get(g->text, "remote", 0, line, sizeof line) && !strstr(g->text, "<connection>"))
        return snprintf(msg, n, "%s", _("Not saved: the server's address is missing.")), 0;
    static const struct { const char *tag, *label; } NEED[] = { { "ca", N_("CA certificate") }, { "cert", N_("Your certificate") },
                                                                { "key", N_("Your key") }, { "secret", N_("Static key") } };
    int cert = g->kind == K_CERT || g->kind == K_BOTH, p12 = has_part(g->text, "pkcs12"), st = g->kind == K_STATIC;
    int need[] = { !st && !p12 && !has_part(g->text, "peer-fingerprint"), cert && !p12, cert && !p12, st };
    for (int k = 0; k < 4; k++)
        if (need[k] && !has_part(g->text, NEED[k].tag))
            return snprintf(msg, n, _("Not saved: %s is missing."), sx_tr(NEED[k].label)), 0;
    if (g->xmode && !has_part(g->text, X_V[g->xmode]))
        return snprintf(msg, n, _("Not saved: the file for %s is missing."), X_N[g->xmode]), 0;
    if (g->proxy && !*now_in(g, S_PHOST))
        return snprintf(msg, n, "%s", _("Not saved: the proxy's address is missing.")), 0;
    return 1;
}

static int save(Dlg *g)
{
    char msg[600];
    if (!g->got) {                      /* empty fields aren't settings: never saved */
        if (load(g))
            sys_dialog_status(g->d, _("Not saved: its settings were only read now."));
        return 0;
    }
    if (!fine(g, msg, sizeof msg)) {
        sys_dialog_status(g->d, msg);
        return 0;
    }
    char *text = strdup(g->text);
    for (int i = 0; i < g->n_fresh && text; i++) {      /* the chosen files, where their parts still say so */
        char *in = ot_part(text, g->fresh[i].tag);
        if (in && !strncmp(in, g->fresh[i].from, strlen(g->fresh[i].from)))
            text = ot_part_set(text, g->fresh[i].tag, g->fresh[i].pem);
        free(in);
    }
    SxJson *q = sx_json_new_object(), *d = sx_json_new_array();
    static char item[MAX_LIST][300];
    int n = list_in(now_in(g, S_DOMAINS), item);
    for (int i = 0; i < n; i++)
        sx_json_push(d, sx_json_new_string(item[i]));
    sx_json_set(q, "domains", d);
    sx_json_set(q, "text", sx_json_new_string(text ? text : ""));
    sx_json_set(q, "all", sx_json_new_bool(!sx_check_get(g->w[field(S_OWN)])));
    sx_json_set(q, "user", sx_json_new_string(now_in(g, S_USER)));
    sx_json_set(q, "proxy_user", sx_json_new_string(g->proxy ? now_in(g, S_PUSER) : ""));
    for (int i = 0; i < N_F; i++)
        if (F[i].type == T_SECRET && *sx_entry_get(g->w[i]))
            sx_json_set(q, F[i].word, sx_json_new_string(sx_entry_get(g->w[i])));
    if (text)
        explicit_bzero(text, strlen(text));
    free(text);
    int ok = netsx_vpn_put(&g->c, q, msg, sizeof msg);
    if (ok) {
        load(g);
        snprintf(msg, sizeof msg, "%s", strcmp(str(g->got, "state"), "off") ? _("Saved. It counts from the next connect on.") : _("Saved."));
    } else {
        char why[600];
        snprintf(why, sizeof why, "%s", msg);
        snprintf(msg, sizeof msg, _("Not saved: %.500s"), why);
    }
    sys_dialog_status(g->d, msg);
    return ok;
}

static void on_save(SxWidget *w, void *data)
{
    (void) w;
    save(sys_dialog_data(data));
}

static void on_save_again(SxWidget *w, void *data)
{
    (void) w;
    Dlg *g = sys_dialog_data(data);
    char err[400];
    if (!save(g))
        return;
    int off = !strcmp(str(g->got, "state"), "off");
    int ok = (off || netsx_conn("down", &g->c, err, sizeof err)) && netsx_conn("up", &g->c, err, sizeof err);
    sys_dialog_status(g->d, ok ? _("Saved. Connecting …") : err);
}

/* the folder its file is in: root's, so in a millerSX opened as root (root password) */
static void folder_closed(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) out;
    int serial = (int) (long) data;
    for (int i = 0; i < MAX_OPEN; i++)
        if (OPEN[i] && OPEN[i]->serial == serial)
            sys_dialog_status(OPEN[i]->d, !code ? "" : code == 126 ? _("Open as root: cancelled.") : code == 127
                                ? _("Open as root: not allowed (or no polkit agent is running).") : _("Open as root didn't work."));
}

static void on_folder(SxWidget *w, void *data)
{
    (void) w;
    Dlg *g = sys_dialog_data(data);
    char *argv[] = { "pkexec", SLYNX_BINDIR "/millersx", "/etc/slynx/net", NULL };
    if (sx_run_async(sys_app(), argv, NULL, NULL, SX_RUN_QUIET, folder_closed, (void *) (long) g->serial) < 0)
        sys_dialog_status(g->d, _("Open as root didn't work."));
    else
        sys_dialog_status(g->d, _("Root password needed…"));
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

static void gone(SysDialog *d, void *data)
{
    (void) d;
    Dlg *g = data;
    for (int i = 0; i < MAX_OPEN; i++)
        if (OPEN[i] == g)
            OPEN[i] = NULL;
    fresh_away(g);
    sx_json_free(g->got);
    free(g->text), free(g->was);
    free(g);
}

static void build(Dlg *g, SysForm *f, SxWindow *win)
{
    for (int i = 0; i < N_F; i++) {
        const Field *d = &F[i];
        const char *hint = d->hint ? sx_tr(d->hint) : NULL;
        if (!strcmp(d->word, RIGHT_FROM)) {     /* the left column ends: the text under it, down to the end of the right one */
            form_group(f, 0);
            form_heading(f, N_("As text"));
            form_text(f, N_("Everything, also what has no field. Certificates and keys stay with slynx-net."));
            g->box = sx_textbox_new(win, "", 12);
            sx_widget_on_change(g->box, on_text, g);
            form_grow(f, g->box, 150);
            form_column(f, 1);
        }
        if (d->section) {
            form_group(f, 0);
            form_heading(f, d->section);
        }
        form_group(f, d->group);
        switch (d->type) {
        case T_TICK:
            g->w[i] = sx_check_new(win, hint, 0);
            form_row(f, NULL, g->w[i]);
            break;
        case T_CHOICE:
            g->w[i] = sx_dropdown_new(win, d->names, d->n, 0);
            form_row(f, d->label, g->w[i]);
            break;
        case T_FILE: {
            g->mark[i] = sx_label_new(win, "", SX_LABEL_DIM);
            g->w[i] = sx_button_new(win, _("Choose…"), SX_BUTTON_NORMAL);
            SxWidget *l[3] = { g->w[i] };
            int n = 1;
            if (!strcmp(d->word, "extra-certs") || !strcmp(d->word, "crl-verify")) {
                l[n++] = g->del[i] = sx_button_new(win, _("Remove"), SX_BUTTON_NORMAL);
                sx_widget_on_change(g->del[i], take_away, g);
            }
            l[n++] = g->mark[i];
            form_line(f, d->label, l, n);
            sx_widget_on_change(g->w[i], choose, g);
            continue;
        }
        default:
            g->w[i] = sx_entry_new(win, "", hint);
            if (d->id == S_SERVERS || d->id == S_ROUTES)
                sx_entry_room(g->w[i], 4096);
            sx_entry_chars(g->w[i], d->type == T_NUM ? 14 : 30);
            if (d->type == T_NUM)
                sx_entry_digits(g->w[i], 1);
            if (d->type == T_SECRET)
                sx_entry_secret(g->w[i], 1);
            sx_entry_live(g->w[i], 1);
            form_row(f, d->label, g->w[i]);
        }
        sx_widget_on_change(g->w[i], on_field, g);
    }
    form_group(f, 0);
    form_column(f, 0);
}

void ovpn_dialog_open(const NetConn *c)
{
    static int serial;
    int slot = -1;
    for (int i = 0; i < MAX_OPEN; i++) {
        if (OPEN[i] && !strcmp(OPEN[i]->c.path, c->path)) {
            sys_dialog_raise(OPEN[i]->d);
            return;
        }
        if (!OPEN[i] && slot < 0)
            slot = i;
    }
    if (slot < 0) {
        sys_status(_("Eight settings windows are open: close one first."));
        return;
    }
    Dlg *g = calloc(1, sizeof *g);
    if (!g)
        return;
    g->c = *c;
    g->serial = ++serial;
    g->text = strdup("");
    g->was = strdup("");
    char title[200];
    snprintf(title, sizeof title, "%s  (%s)", c->id, c->kind);
    g->d = sys_dialog_new(title, NULL, 930, 600, gone, g);
    if (!g->d) {
        free(g->text), free(g->was), free(g);
        return;
    }
    OPEN[slot] = g;
    SysForm *f = sys_dialog_form(g->d);
    build(g, f, form_window(f));
    sys_dialog_button(g->d, _("Open folder"), SX_BUTTON_NORMAL, on_folder);
    sys_dialog_button(g->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(g->d, _("Save"), c->state ? SX_BUTTON_NORMAL : SX_BUTTON_ACCENT, on_save);
    if (c->state)
        sys_dialog_button(g->d, _("Save & reconnect"), SX_BUTTON_ACCENT, on_save_again);
    load(g);
    sys_dialog_ready(g->d);
}
