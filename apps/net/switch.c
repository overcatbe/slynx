/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* From NetworkManager to slynx-net and back, while the machine runs.
 *
 *   --take-over   what NetworkManager has saved is copied (nothing of its own is changed), then it is
 *                 stopped and slynx-net started. No network after a minute, where there was one: back.
 *   --give-back   slynx-net takes its programs and addresses away, NetworkManager starts again.
 *
 * NetworkManager still starts at boot: after a restart it runs the network again, whatever happened. */
#define _GNU_SOURCE
#include "netd.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef NM_SAVED
#define NM_SAVED "/etc/NetworkManager/system-connections"
#endif
#define NM_DEVICES "/run/NetworkManager/devices"
#define NM_PID "/run/NetworkManager/NetworkManager.pid"
#define NM_RC "/etc/rc.d/rc.networkmanager"
#define LOG "/var/log/slynx-net.log"
#ifndef STOP_S
#define STOP_S 20
#endif
#ifndef WAIT_S
#define WAIT_S 60
#endif

/* ---- NetworkManager's files ---- */
/* [group] key=value; 1: it is there. raw 0: \s \t \n \\ and \; are read as what they mean */
static int kf_get(const char *path, const char *group, const char *key, char *out, size_t n)
{
    char *line = NULL;
    size_t room = 0, kl = strlen(key);
    int in = 0, found = 0;
    FILE *f = fopen(path, "re");
    *out = 0;
    while (f && !found && getline(&line, &room, f) > 0) {
        line[strcspn(line, "\r\n")] = 0;
        if (*line == '[')
            in = !strncmp(line + 1, group, strlen(group)) && line[1 + strlen(group)] == ']';
        if (!in || strncmp(line, key, kl) || line[kl + strspn(line + kl, " ")] != '=')
            continue;
        const char *v = strchr(line + kl, '=') + 1;
        size_t k = 0;
        for (v += strspn(v, " "); *v && k < n - 1; v++) {
            if (*v == '\\' && v[1])
                switch (*++v) {
                case 's': out[k++] = ' '; continue;
                case 't': out[k++] = '\t'; continue;
                case 'n': out[k++] = '\n'; continue;
                case 'r': out[k++] = '\r'; continue;
                }
            out[k++] = *v;
        }
        out[k] = 0;
        found = 1;
    }
    if (f)
        fclose(f);
    if (line)
        explicit_bzero(line, room);
    free(line);
    return found;
}

static int is(const char *path, const char *group, const char *key, const char *value)
{
    char t[256];
    return kf_get(path, group, key, t, sizeof t) && !strcmp(t, value);
}

/* "72;111;109;101;" is a name as numbers, anything else is the name */
static int ssid_of(const char *t, unsigned char *out)
{
    int n = 0;
    if (strspn(t, "0123456789;") == strlen(t) && strchr(t, ';')) {
        for (const char *p = t; *p && n < 32; n++) {
            out[n] = (unsigned char) atoi(p);
            p += strcspn(p, ";");
            p += *p == ';';
        }
        return n;
    }
    size_t l = strlen(t);
    if (l > 32)
        return 0;
    memcpy(out, t, l);
    return (int) l;
}

static int take_wifi(const char *path, const char *id, const struct stat *st)
{
    char t[256], key[128] = "", mgmt[32] = "", uuid[64];
    unsigned char ssid[32];
    int len = kf_get(path, "wifi", "ssid", t, sizeof t) || kf_get(path, "802-11-wireless", "ssid", t, sizeof t) ? ssid_of(t, ssid) : 0;
    const char *sec = kf_get(path, "wifi-security", "key-mgmt", mgmt, sizeof mgmt) ? "wifi-security" : "802-11-wireless-security";
    if (!*mgmt)
        kf_get(path, sec, "key-mgmt", mgmt, sizeof mgmt);
    if (!len || is(path, "wifi", "mode", "ap") || is(path, "wifi", "mode", "adhoc"))
        return 0;
    if (is(path, "connection", "autoconnect", "false")) {
        printf("%s: left out, NetworkManager doesn't join it by itself\n", id);
        return 0;
    }
    if (*mgmt && strcmp(mgmt, "wpa-psk") && strcmp(mgmt, "sae")) {
        printf("%s: left out, only networks with a password or open ones\n", id);
        return 0;
    }
    if (*mgmt && !kf_get(path, sec, "psk", key, sizeof key)) {
        printf("%s: left out, its password isn't in NetworkManager's file\n", id);
        return 0;
    }
    long long used = 0;
    if (kf_get(path, "connection", "uuid", uuid, sizeof uuid) &&
        kf_get("/var/lib/NetworkManager/timestamps", "timestamps", uuid, t, sizeof t))
        used = atoll(t);
    int ok = wifi_keep(ssid, len, key, is(path, "wifi", "hidden", "true"), used, st->st_mtime);
    explicit_bzero(key, sizeof key);
    if (ok < 0)
        printf("%s: couldn't be saved\n", id);
    return ok > 0;
}

/* a file into <what> … </what>; 0: it can't be. Any user may have named it, and root reads it: only a
 * plain file, not too long, and only one that has a certificate or a key in it */
#define FILE_MAX (256 * 1024)
static int inside(FILE *f, const char *what, const char *path)
{
    static char buf[FILE_MAX + 1];
    struct stat st;
    size_t n = 0;
    /* looked at before it is opened: opening alone can do something (/dev/watchdog) */
    char self[40];
    int at = open(path, O_PATH | O_CLOEXEC), fd = -1;
    if (at >= 0 && fstat(at, &st) == 0 && S_ISREG(st.st_mode)) {
        snprintf(self, sizeof self, "/proc/self/fd/%d", at);
        fd = open(self, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    }
    if (at >= 0)
        close(at);
    int ok = fd >= 0;
    for (ssize_t k; ok && n < sizeof buf - 1 && (k = read(fd, buf + n, sizeof buf - 1 - n)) > 0;)
        n += (size_t) k;
    if (fd >= 0)
        close(fd);
    buf[n] = 0;
    ok = ok && n < FILE_MAX && strstr(buf, "-----BEGIN ");
    if (ok)
        fprintf(f, "<%s>\n%s\n</%s>\n", what, buf, what);
    explicit_bzero(buf, n);
    return ok;
}

/* the VPN's own servers and routes: "dns=10.0.0.1;", "route1=10.0.0.0/8,10.0.0.1,50" */
static void own_net(FILE *f, const char *path)
{
    char t[1024], key[16];
    if (kf_get(path, "ipv4", "dns", t, sizeof t))
        for (char *save = NULL, *w = strtok_r(t, "; ,", &save); w; w = strtok_r(NULL, "; ,", &save)) {
            struct in_addr a;
            if (inet_pton(AF_INET, w, &a) == 1)
                fprintf(f, "dhcp-option DNS %s\n", w);
        }
    for (int six = 0; six < 2; six++)
        for (int i = 1; i < 64; i++) {
            unsigned char a[16];
            char net[INET6_ADDRSTRLEN], *c;
            snprintf(key, sizeof key, "route%d", i);
            if (!kf_get(path, six ? "ipv6" : "ipv4", key, t, sizeof t))
                break;
            t[strcspn(t, ",")] = 0;
            int bits = (c = strchr(t, '/')) ? atoi(c + 1) : six ? 128 : 32;
            if (c)
                *c = 0;
            if (inet_pton(six ? AF_INET6 : AF_INET, t, a) != 1 || bits < 0 || bits > (six ? 128 : 32))
                continue;
            inet_ntop(six ? AF_INET6 : AF_INET, a, net, sizeof net);
            struct in_addr mask = { htonl(bits ? 0xffffffffu << (32 - (six ? 32 : bits)) : 0) };
            if (six)
                fprintf(f, "route-ipv6 %s/%d\n", net, bits);
            else
                fprintf(f, "route %s %s\n", net, inet_ntoa(mask));
        }
}

/* what stays behind is said */
static void not_taken(const char *path, const char *id, const char *const (*same)[2], const char *const (*files)[2])
{
    static const char *const KNOWN[] = { "service-type", "remote", "dev-type", "dev", "proto-tcp", "verify-x509-name", "compress", "comp-lzo", "ta-dir",
                                         "allow-compression", "connection-type", "username", "persistent", "remote-random", "ncp-disable", NULL };
    char *line = NULL;
    size_t room = 0;
    int in = 0;
    FILE *f = fopen(path, "re");
    while (f && getline(&line, &room, f) > 0) {
        if (*line == '[')
            in = !strncmp(line, "[vpn]", 5);
        size_t l = strcspn(line, " =");
        if (!in || !line[l] || !l || (l > 6 && !strncmp(line + l - 6, "-flags", 6)))
            continue;
        line[l] = 0;
        int known = 0;
        for (int i = 0; KNOWN[i]; i++)
            known |= !strcmp(line, KNOWN[i]);
        for (int i = 0; same[i][0]; i++)
            known |= !strcmp(line, same[i][0]);
        for (int i = 0; files[i][0]; i++)
            known |= !strcmp(line, files[i][0]);
        if (!known)
            printf("%s: \"%.40s\" isn't taken over\n", id, line);
    }
    if (f)
        fclose(f);
    free(line);
    if (is(path, "ipv4", "ignore-auto-dns", "true") || is(path, "ipv4", "ignore-auto-routes", "true"))
        printf("%s: the server's DNS and routes count here too\n", id);
}

static int take_vpn(const char *path, const char *id)
{
    static const char *const FILES[][2] = { { "ca", "ca" }, { "cert", "cert" }, { "key", "key" }, { "ta", "tls-auth" }, { "tls-crypt", "tls-crypt" },
                                            { "tls-crypt-v2", "tls-crypt-v2" }, { "crl-verify-file", "crl-verify" }, { NULL, NULL } };
    static const char *const SAME[][2] = { { "port", "port" }, { "cipher", "cipher" }, { "data-ciphers", "data-ciphers" }, { "data-ciphers-fallback", "data-ciphers-fallback" },
                                           { "auth", "auth" }, { "tunnel-mtu", "tun-mtu" }, { "remote-cert-tls", "remote-cert-tls" }, { "ns-cert-type", "ns-cert-type" },
                                           { "reneg-seconds", "reneg-sec" }, { "tls-version-min", "tls-version-min" }, { "tls-version-max", "tls-version-max" },
                                           { "tls-cipher", "tls-cipher" }, { "ping", "ping" }, { "ping-restart", "ping-restart" }, { "mssfix", "mssfix" }, { NULL, NULL } };
    char t[1024], name[16], *text = NULL;
    const char *why = NULL;
    size_t n = 0;
    if (!is(path, "vpn", "service-type", "org.freedesktop.NetworkManager.openvpn")) {
        printf("%s: left out, only OpenVPN is taken over\n", id);
        return 0;
    }
    char uuid[64];
    if (!kf_get(path, "connection", "uuid", uuid, sizeof uuid) || !*uuid)
        snprintf(uuid, sizeof uuid, "%.63s", strrchr(path, '/') + 1);     /* NetworkManager makes one from the file's name too */
    if (vpn_from(uuid))
        return 0;                       /* taken over before, perhaps changed since */
    vpn_name_of(id, name);
    vpn_free_name(name);
    FILE *f = open_memstream(&text, &n);
    fprintf(f, "client\nnobind\n");
    fprintf(f, "dev %s\n", is(path, "vpn", "dev-type", "tap") ? "tap" : "tun");
    fprintf(f, "proto %s\n", is(path, "vpn", "proto-tcp", "yes") ? "tcp-client" : "udp");
    kf_get(path, "vpn", "remote", t, sizeof t);
    for (char *save = NULL, *w = strtok_r(t, ", \t", &save); w; w = strtok_r(NULL, ", \t", &save)) {
        char *c = strchr(w, ':');       /* host:port:proto (an IPv6 address has more of them: as it is) */
        if (c && strchr(c + 1, ':') != strrchr(c, ':') && strrchr(c, ':') != c)
            c = NULL;
        for (char *p = c; p && *p; p++)
            if (*p == ':')
                *p = ' ';
        fprintf(f, "remote %s\n", w);
    }
    for (int i = 0; SAME[i][0]; i++)
        if (kf_get(path, "vpn", SAME[i][0], t, sizeof t) && *t)
            fprintf(f, "%s %s\n", SAME[i][1], t);
    if (kf_get(path, "vpn", "verify-x509-name", t, sizeof t) && strchr(t, ':')) {
        char *c = strchr(t, ':');
        *c = 0;
        fprintf(f, "verify-x509-name \"%s\" %s\n", c + 1, t);
    }
    if (kf_get(path, "vpn", "compress", t, sizeof t))
        fprintf(f, "compress %s\n", !strcmp(t, "yes") ? "" : t);
    if (kf_get(path, "vpn", "comp-lzo", t, sizeof t))
        fprintf(f, "comp-lzo %s\n", !strcmp(t, "adaptive") ? "adaptive" : !strcmp(t, "yes") ? "yes" : "no");
    if (kf_get(path, "vpn", "ta-dir", t, sizeof t) && (!strcmp(t, "0") || !strcmp(t, "1")))
        fprintf(f, "key-direction %s\n", t);
    if (is(path, "vpn", "allow-compression", "yes") || is(path, "vpn", "allow-compression", "asym"))
        fprintf(f, "allow-compression asym\n");
    for (int i = 0; FILES[i][0] && !why; i++)
        if (kf_get(path, "vpn", FILES[i][0], t, sizeof t) && *t) {
            size_t l = strlen(t);
            if (l > 4 && (!strcasecmp(t + l - 4, ".p12") || !strcasecmp(t + l - 4, ".pfx")))
                why = "its certificates are in a .p12 file";
            else if (!inside(f, FILES[i][1], t))
                why = "one of its certificate files can't be read";
        }
    if (!why && kf_get(path, "vpn-secrets", "cert-pass", t, sizeof t) && *t)
        why = "its key has a password of its own";
    int login = is(path, "vpn", "connection-type", "password") || is(path, "vpn", "connection-type", "password-tls");
    if (is(path, "vpn", "connection-type", "static-key"))
        why = "a static key isn't supported";
    if (login)
        fprintf(f, "auth-user-pass\n");
    if (is(path, "vpn", "remote-random", "yes"))
        fprintf(f, "remote-random\n");
    own_net(f, path);
    fclose(f);
    SxJson *q = sx_json_new_object(), *d = sx_json_new_array();
    sx_json_set(q, "name", sx_json_new_string(name));
    sx_json_set(q, "type", sx_json_new_string("openvpn"));
    sx_json_set(q, "from", sx_json_new_string(uuid));
    sx_json_set(q, "text", sx_json_new_string(text));
    sx_json_set(q, "all", sx_json_new_bool(!is(path, "ipv4", "never-default", "true")));
    if (kf_get(path, "ipv4", "dns-search", t, sizeof t))
        for (char *save = NULL, *w = strtok_r(t, ";", &save); w; w = strtok_r(NULL, ";", &save)) {
            w += *w == '~';
            if (domain_ok(w))
                sx_json_push(d, sx_json_new_string(w));
        }
    sx_json_set(q, "domains", d);
    int pass = 0;
    if (login) {
        kf_get(path, "vpn", "username", t, sizeof t);
        sx_json_set(q, "user", sx_json_new_string(t));
        pass = kf_get(path, "vpn-secrets", "password", t, sizeof t) && *t;
        sx_json_set(q, "password", sx_json_new_string(pass ? t : ""));
        explicit_bzero(t, sizeof t);
    }
    const char *no = why ? why : vpn_save(q);
    explicit_bzero(text, n);
    free(text);
    sx_json_free(q);
    if (no)
        printf("%s: left out, %s\n", id, no);
    else {
        if (strcmp(name, id))
            printf("%s: is called %s here\n", id, name);
        not_taken(path, id, SAME, FILES);
    }
    if (!no && login && !pass)
        printf("%s: its password isn't in NetworkManager's file, type it in its settings\n", id);
    return !no;
}

int net_import(void)
{
    DIR *d = opendir(NM_SAVED);
    int wifi = 0, vpn = 0;
    mkdir("/etc/slynx", 0755);
    mkdir(DIR_SAVED, 0700);
    for (struct dirent *e; d && (e = readdir(d));) {
        char p[400], id[128], type[40];
        struct stat st;
        snprintf(p, sizeof p, NM_SAVED "/%s", e->d_name);
        /* only what NetworkManager itself would read: root's, for root alone */
        if (*e->d_name == '.' || lstat(p, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & 077))
            continue;
        if (!kf_get(p, "connection", "id", id, sizeof id))
            snprintf(id, sizeof id, "%.100s", e->d_name);
        kf_get(p, "connection", "type", type, sizeof type);
        for (char *c = id; *c; c++)
            if ((unsigned char) *c < 32 || *c == 127)
                *c = '?';
        if (!strcmp(type, "wifi") || !strcmp(type, "802-11-wireless"))
            wifi += take_wifi(p, id, &st);
        else if (!strcmp(type, "vpn"))
            vpn += take_vpn(p, id);
        else if (!strcmp(type, "wireguard"))
            printf("%s: left out, only OpenVPN is taken over\n", id);
    }
    if (d)
        closedir(d);
    printf("taken over: %d Wi-Fi, %d VPN\n", wifi, vpn);
    return 0;
}

/* ---- the change ---- */
typedef struct { char name[16][IFNAMSIZ]; int n; } Cards;

static int run(char *const argv[])
{
    int st = 0;
    fflush(NULL);
    pid_t p = fork();
    if (p == 0) {
        char *env[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "TERM=dumb", NULL };
        int no = open("/dev/null", O_RDWR | O_CLOEXEC);     /* what it starts keeps these: no pipe of whoever asked us */
        for (int i = 0; i < 3; i++)
            dup2(no, i);
        signal(SIGTERM, SIG_DFL), signal(SIGHUP, SIG_DFL), signal(SIGINT, SIG_DFL), signal(SIGPIPE, SIG_DFL);
        execvpe(argv[0], argv, env);
        _exit(127);
    }
    while (p > 0 && waitpid(p, &st, 0) < 0 && errno == EINTR)
        ;
    return p > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static int systemd(void) { return access("/run/systemd/system", F_OK) == 0; }
static int nm_runs(void) { return pid_file(NM_PID, "NetworkManager") != 0; }
static void nap(void) { nanosleep(&(struct timespec) { 0, 250000000 }, NULL); }

static int is_nm(int pid)
{
    char p[64], comm[32] = "";
    snprintf(p, sizeof p, "/proc/%d/comm", pid);
    FILE *f = fopen(p, "re");
    if (f) {
        if (!fgets(comm, sizeof comm, f))
            *comm = 0;
        fclose(f);
    }
    return !strcmp(comm, "NetworkManager\n");
}

/* NetworkManager's helpers: the dhcpcds below it, and the wpa_supplicant D-Bus started for it ("-u", no
 * card of its own). It ends them itself, mostly; Slackware's script doesn't find them */
typedef struct { int pid; unsigned long long born; } Proc;

static int proc_look(int pid, char *comm, int *parent, unsigned long long *born)
{
    char p[64], t[1024];
    snprintf(p, sizeof p, "/proc/%d/stat", pid);
    FILE *f = fopen(p, "re");
    size_t n = f ? fread(t, 1, sizeof t - 1, f) : 0;
    if (f)
        fclose(f);
    t[n] = 0;
    char *a = strchr(t, '('), *b = strrchr(t, ')'), state;
    if (!a || !b || b - a > 40)
        return 0;
    snprintf(comm, 40, "%.*s", (int) (b - a - 1), a + 1);
    return sscanf(b + 1, " %c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &state, parent, born) == 3 && state != 'Z';
}

static int dbus_wpa(int pid)
{
    char p[64], t[2048];
    int u = 0, card = 0;
    snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    FILE *f = fopen(p, "re");
    size_t n = f ? fread(t, 1, sizeof t - 1, f) : 0;
    if (f)
        fclose(f);
    t[n] = 0;
    for (size_t i = 0; i < n; i += strlen(t + i) + 1) {
        u |= !strcmp(t + i, "-u");
        card |= !strncmp(t + i, "-i", 2) || !strncmp(t + i, "-c", 2);
    }
    return u && !card;
}

static int helpers(int nm, Proc *v, int max)
{
    DIR *d = opendir("/proc");
    int n = 0;
    for (struct dirent *e; d && n < max && (e = readdir(d));) {
        char comm[40], up[40];
        int parent, pid = atoi(e->d_name);
        unsigned long long born, x;
        if (!isdigit((unsigned char) *e->d_name) || !proc_look(pid, comm, &parent, &born))
            continue;
        int his = !strcmp(comm, "wpa_supplicant") && dbus_wpa(pid);
        for (int k = 0, at = parent; !his && !strcmp(comm, "dhcpcd") && k < 8 && at > 1; k++) {
            his = at == nm;
            if (!proc_look(at, up, &at, &x))
                break;
        }
        if (his)
            v[n++] = (Proc) { pid, born };
    }
    if (d)
        closedir(d);
    return n;
}

static void helpers_end(const Proc *v, int n)
{
    static const int SIG[] = { 0, SIGTERM, SIGKILL };
    for (int k = 0; k < 3; k++) {       /* by themselves, asked, made to */
        int left = 0;
        for (int i = 0; i < 12; i++) {
            left = 0;
            for (int j = 0; j < n; j++) {
                char comm[40];
                int parent;
                unsigned long long born;
                if (!proc_look(v[j].pid, comm, &parent, &born) || born != v[j].born)
                    continue;           /* gone, or its number is another one's now */
                left++;
                if (!i && SIG[k])
                    kill(v[j].pid, SIG[k]);
            }
            if (!left)
                return;
            nap();
        }
    }
}

/* the process is waited for: Slackware's script takes the pid file away after 3 s, ended or not */
static int nm_stop(void)
{
    int pid = pid_file(NM_PID, "NetworkManager");
    Proc its[64];
    int n = helpers(pid, its, 64);
    if (systemd()) {                    /* masked until the restart: D-Bus would start it again */
        run((char *[]) { "systemctl", "mask", "--runtime", "NetworkManager.service", NULL });
        run((char *[]) { "systemctl", "stop", "NetworkManager.service", NULL });
        run((char *[]) { "systemctl", "stop", "wpa_supplicant.service", NULL });
    } else
        run((char *[]) { "sh", NM_RC, "stop", NULL });
    for (int i = 0; i < STOP_S * 4 && is_nm(pid); i++)
        nap();
    if (is_nm(pid))                     /* it was told to end, it can't be left half gone */
        kill(pid, SIGKILL);
    for (int i = 0; i < 20 && is_nm(pid); i++)
        nap();
    if (is_nm(pid))
        return 0;
    helpers_end(its, n);
    return 1;
}

static int nm_start(void)
{
    if (systemd()) {
        run((char *[]) { "systemctl", "unmask", "--runtime", "NetworkManager.service", NULL });
        run((char *[]) { "systemctl", "start", "NetworkManager.service", NULL });
    } else
        run((char *[]) { "sh", NM_RC, "start", NULL });
    for (int i = 0; i < 40 && !nm_runs(); i++)
        nap();
    return nm_runs();
}

static int is_wg_card(const char *card)
{
    char p[80], line[64];
    int yes = 0;
    snprintf(p, sizeof p, "/sys/class/net/%s/uevent", card);
    FILE *f = fopen(p, "re");
    while (f && fgets(line, sizeof line, f))
        yes |= !strcmp(line, "DEVTYPE=wireguard\n");
    if (f)
        fclose(f);
    return yes;
}

/* a way out: a default route over a card, not over a VPN alone */
static int way_out(void)
{
    char line[512], card[32], p[80];
    unsigned long to, mask;
    int yes = 0;
    FILE *f = fopen("/proc/net/route", "re");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%31s %lx %*s %*s %*s %*s %*s %lx", card, &to, &mask) == 3 && !to && !mask) {
            snprintf(p, sizeof p, "/sys/class/net/%s/tun_flags", card);
            yes |= access(p, F_OK) != 0 && !is_wg_card(card);
        }
    if (f)
        fclose(f);
    f = fopen("/proc/net/ipv6_route", "re");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%*s %lx %*s %*s %*s %*s %*s %*s %*s %31s", &to, card) == 2 && !to &&
            !strncmp(line, "00000000000000000000000000000000 00 ", 36) && strcmp(card, "lo") && !is_wg_card(card))
            yes = 1;
    if (f)
        fclose(f);
    return yes;
}

static int tell(const char *what, const char *card)
{
    SxJson *q = sx_json_new_object();
    sx_json_set(q, "do", sx_json_new_string(what));
    if (card)
        sx_json_set(q, "card", sx_json_new_string(card));
    SxJson *a = net_ask(q);
    int ok = sx_json_bool(sx_json_get(a, "ok"), 0);
    sx_json_free(a);
    return ok;
}

static int there(void)
{
    int fd = net_reach();
    if (fd >= 0)
        close(fd);
    return fd >= 0;
}

/* the cards slynx-net sees, into c; how many have an address slynx-net itself got */
static int ours(Cards *c)
{
    SxJson *q = sx_json_new_object();
    sx_json_set(q, "do", sx_json_new_string("status"));
    SxJson *a = net_ask(q);
    const SxJson *all = sx_json_get(a, "cards");
    int n = 0;
    if (c)
        c->n = 0;
    for (size_t i = 0; i < sx_json_len(all); i++) {
        const SxJson *o = sx_json_at(all, i);
        const SxJson *ad = sx_json_get(o, "addresses");
        for (size_t k = 0; k < sx_json_len(ad) && !strcmp(sx_json_str_or(sx_json_get(o, "by"), ""), "dhcpcd"); k++) {
            const char *one = sx_json_str_or(sx_json_at(ad, k), "");
            n += strncmp(one, "169.254.", 8) && strncasecmp(one, "fe80:", 5);   /* made up by the card itself */
        }
        if (c && c->n < 16)
            snprintf(c->name[c->n++], IFNAMSIZ, "%.15s", sx_json_str_or(sx_json_get(o, "card"), ""));
    }
    sx_json_free(a);
    return n;
}

/* a hanging one still takes connections until its queue is full: only an answer counts */
static int answers(void) { return there() && tell("status", NULL); }

static void close_from(int fd)          /* glibc has close_range() since 2.34, Slackware 15.0 is before */
{
#ifdef SYS_close_range
    if (syscall(SYS_close_range, (unsigned) fd, ~0U, 0) == 0)
        return;
#endif
    long max = sysconf(_SC_OPEN_MAX);
    for (long i = fd; i < (max < 0 || max > 65536 ? 65536 : max); i++)
        close((int) i);
}

static int daemon_start(void)
{
    fflush(NULL);
    pid_t p = fork();
    if (p == 0) {
        setsid();
        if (fork() != 0)
            _exit(0);
        int no = open("/dev/null", O_RDONLY), log = open(LOG, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0640);
        dup2(no, 0);
        dup2(log >= 0 ? log : no, 1);
        dup2(log >= 0 ? log : no, 2);
        close_from(3);
        signal(SIGTERM, SIG_DFL), signal(SIGHUP, SIG_DFL), signal(SIGINT, SIG_DFL);
        if (chdir("/") != 0)
            _exit(1);
        execl(self_path(), "slynx-net", "--daemon", (char *) NULL);
        _exit(127);
    }
    waitpid(p, NULL, 0);
    for (int i = 0; i < 40 && !there(); i++)
        nap();
    return there();
}

/* the cards NetworkManager runs, before it goes; -1: one has a fixed address (its name in no) */

static int nm_cards(Cards *c, char *no, size_t size)
{
    DIR *d = opendir(NM_DEVICES);
    c->n = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        char p[300], uuid[64], got[64], card[IFNAMSIZ];
        snprintf(p, sizeof p, NM_DEVICES "/%s", e->d_name);
        if (!isdigit((unsigned char) *e->d_name) || !is(p, "device", "managed", "true") || !if_indextoname((unsigned) atoi(e->d_name), card))
            continue;
        if (c->n < 16)
            memcpy(c->name[c->n++], card, sizeof card);
        if (!kf_get(p, "device", "connection-uuid", uuid, sizeof uuid))
            continue;
        DIR *s = opendir(NM_SAVED);
        for (struct dirent *x; s && (x = readdir(s));) {
            char q[400];
            snprintf(q, sizeof q, NM_SAVED "/%s", x->d_name);
            if (*x->d_name != '.' && kf_get(q, "connection", "uuid", got, sizeof got) && !strcmp(got, uuid) &&
                (is(q, "ipv4", "method", "manual") || is(q, "ipv6", "method", "manual"))) {
                snprintf(no, size, "%s", card);
                closedir(s);
                closedir(d);
                return -1;
            }
        }
        if (s)
            closedir(s);
    }
    if (d)
        closedir(d);
    return c->n;
}

static void hold_on(void)               /* begun, it is ended: whoever asked may be gone, the network must not */
{
    signal(SIGTERM, SIG_IGN), signal(SIGHUP, SIG_IGN), signal(SIGINT, SIG_IGN), signal(SIGPIPE, SIG_IGN);
}

/* one that is still there after it was asked to end, or doesn't answer */
static void end_hanging(void)
{
    int pid = net_pid();
    if (pid)
        kill(pid, SIGKILL);
    for (int i = 0; i < 20 && pid && net_pid() == pid; i++)
        nap();
}

/* slynx-net ends with all it started, also where it crashed or hangs; then NetworkManager, if nm */
static int back(int nm)
{
    int pid = net_pid(), heard;
    hold_on();
    SPAWN_QUIET = 1;
    if (pid) {
        heard = tell("quit", NULL);
        for (int i = 0; i < 80 && heard && net_pid() == pid; i++)
            nap();
        end_hanging();
    }
    net_all_away();                     /* nothing left: nothing done */
    if (nm && !nm_runs() && !nm_start()) {
        fprintf(stderr, "NetworkManager doesn't start\n");
        return 1;
    }
    return 0;
}

int net_give_back(void)
{
    if (!systemd() && access(NM_RC, F_OK) != 0) {
        fprintf(stderr, "NetworkManager isn't installed\n");
        return 1;
    }
    int no = back(1);
    if (!no)
        printf("NetworkManager runs the network\n");
    return no;
}

int net_take_over(int boot)
{
    static const char *const NEEDS[] = { "dhcpcd", "wpa_supplicant", "dnsmasq", NULL };
    Cards c;
    char no[64];
    struct stat st;
    if (!nm_runs() && answers()) {
        printf("slynx-net runs the network\n");
        return 0;
    }
    for (int i = 0; NEEDS[i]; i++) {
        char a[64], b[64];
        snprintf(a, sizeof a, "/usr/sbin/%s", NEEDS[i]);
        snprintf(b, sizeof b, "/sbin/%s", NEEDS[i]);
        if (access(a, X_OK) != 0 && access(b, X_OK) != 0) {
            fprintf(stderr, "%s isn't installed\n", NEEDS[i]);
            return 1;
        }
    }
    if (lstat("/etc/resolv.conf", &st) == 0 && S_ISLNK(st.st_mode)) {
        fprintf(stderr, "/etc/resolv.conf is a link, another program keeps it\n");
        return 1;
    }
    if (nm_cards(&c, no, sizeof no) < 0) {
        fprintf(stderr, "%s has a fixed address, slynx-net can't do that yet\n", no);
        return 1;
    }
    net_import();
    hold_on();
    int nm = nm_runs();
    /* was there a network? At boot NetworkManager has hardly begun: then it always counts as one */
    int had = way_out() || (boot && nm), wifi_off = is("/var/lib/NetworkManager/NetworkManager.state", "main", "WirelessEnabled", "false");
    if (nm && !nm_stop()) {
        fprintf(stderr, "NetworkManager doesn't stop\n");
        return 1;
    }
    if (!answers())
        end_hanging();
    if (!there() && !daemon_start()) {
        back(nm);
        fprintf(stderr, "slynx-net doesn't start (" LOG ")\n");
        return 1;
    }
    /* its cards get an address of ours. (If NetworkManager didn't run, slynx-net takes the free ones by
     * itself, and an address somebody else gave stays) */
    Cards seen;
    ours(&seen);
    for (int i = 0; nm && i < seen.n; i++) {
        char p[80];
        int his = !c.n;                 /* it didn't say which: all */
        for (int k = 0; k < c.n; k++)
            his |= !strcmp(c.name[k], seen.name[i]);
        if (!his)
            continue;
        snprintf(p, sizeof p, "/sys/class/net/%s/wireless", seen.name[i]);
        int off = wifi_off && access(p, F_OK) == 0;
        for (int k = 0; k < 20 && !tell(off ? "down" : "up", seen.name[i]); k++)
            nap();                      /* its wpa_supplicant may still be ending */
    }
    for (int i = 0; had && i < WAIT_S * 4; i++) {
        nap();
        if (way_out() && ours(NULL))
            had = 0;
    }
    if (had) {
        if (!back(nm))
            fprintf(stderr, "no network after %d seconds, %s\n", WAIT_S, nm ? "changed back" : "slynx-net ended");
        return 1;
    }
    printf("slynx-net runs the network\n");
    return 0;
}
