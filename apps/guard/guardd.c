/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-guardd: who connects where. It watches and writes down; everything goes through, except
 * the places on your "never" list.
 *
 *   slynx-guardd                  start (as root: pkexec from slynxtraffic, or at boot); to the background
 *   slynx-guardd --stop           the running one ends, its rules go (rc.slynx-guard stop: at shutdown)
 *   slynx-guardd --off            the same, and off at boot too
 *   slynx-guardd --on             on at boot, and started now (slynxsys → Security → Traffic: one switch)
 *   slynx-guardd --boot on|off    on or off at boot only (slynxsys → Security → Traffic):
 *                                 /etc/rc.d/rc.slynx-guard executable or not; on systemd
 *                                 slynx-guard.service enabled or not. A start or stop never changes it
 *   slynx-guardd --never PLACE    PLACE onto the never list (a host, or *.domain for it and all below)
 *   slynx-guardd --allow PLACE    off it again
 *   slynx-guardd -f               stays in the foreground (for trying it out)
 *
 * The never list: /etc/slynx-guard/never, one place per line. A new connection to an address whose
 * name (from the DNS answers) is on it is dropped, from every program; a DNS question for such a
 * name is dropped too, so the program doesn't even learn the address. Both are written down with
 * "never". The running guard reads the list again when it changes (--never / --allow tell it).
 *
 * nftables (a table of its own, "slynx_guard"): every NEW outgoing TCP or UDP connection that
 * doesn't stay on this machine goes to queue 4711, every DNS answer to 4712. Both with "bypass":
 * when nobody listens (slynx-guardd ended or crashed) the kernel lets the packets through, so the
 * network never stands still because of us. Each packet: the program (look.c), the name of the
 * address (from the DNS answers), a line in the log, and through it goes.
 *
 *   the log        /var/log/slynx-guard.log, one line per connection, tab-separated:
 *                  time  pid  uid  program-file  name  tcp|udp  address  port  host-name
 *                  over 5 MB: moved to .old, a new one begun
 *   the socket     /run/slynx-guard.sock (root and the "users" group): whoever connects gets the
 *                  last 2000 lines, then every new one as it happens (slynxtraffic)
 *
 * Only the first packet of a connection comes here, not the traffic itself: a download is one
 * line. */
#define _GNU_SOURCE
#include "../roothelper/rclocal.h"
#include "guard.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <libnetfilter_queue/libnetfilter_queue.h>
#include <linux/netfilter.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define NEVER_FILE "/etc/slynx-guard/never"
#define MAX_NEVER 20000
#define RING 2000
#define MAX_CLIENTS 16

static const char RULES[] =
    "table inet slynx_guard {\n"
    "  chain out {\n"
    "    type filter hook output priority 10; policy accept;\n"
    "    oif \"lo\" accept\n"
    "    ct state new meta l4proto { tcp, udp } queue num 4711 bypass\n"
    "  }\n"
    "  chain dns {\n"
    "    type filter hook input priority 10; policy accept;\n"
    "    udp sport 53 ct state established queue num 4712 bypass\n"
    "  }\n"
    "}\n";

static char *RING_LINES[RING];
static int RING_AT;
static int CLIENTS[MAX_CLIENTS];
static uid_t CLIENT_UID[MAX_CLIENTS];   /* who reads (SO_PEERCRED): root everything, the others their own */
static FILE *LOG;
static volatile sig_atomic_t STOP, RELOAD;
static char **NEVER;
static int N_NEVER;

/* a place: letters, digits, dots, dashes; "*." in front for a domain and everything below it */
static int valid_place(const char *p)
{
    if (!strncmp(p, "*.", 2))
        p += 2;
    size_t n = strlen(p);
    if (n < 3 || n > 250 || !strchr(p, '.') || p[0] == '.' || p[n - 1] == '.')
        return 0;
    for (; *p; p++)
        if (!(*p >= 'a' && *p <= 'z') && !(*p >= '0' && *p <= '9') && *p != '.' && *p != '-')
            return 0;
    return 1;
}

/* the place on a line of the list (in small letters; a comment may follow it), 0 none */
static int place_on(const char *line, char out[256])
{
    size_t n = strcspn(line, " \t\r\n#");
    if (n > 255)
        return 0;
    for (size_t i = 0; i < n; i++)
        out[i] = line[i] >= 'A' && line[i] <= 'Z' ? (char) (line[i] - 'A' + 'a') : line[i];
    out[n] = 0;
    return valid_place(out);
}

static void never_load(void)
{
    for (int i = 0; i < N_NEVER; i++)
        free(NEVER[i]);
    N_NEVER = 0;
    if (!NEVER && !(NEVER = calloc(MAX_NEVER, sizeof *NEVER)))
        return;
    FILE *f = fopen(NEVER_FILE, "r");
    if (!f)
        return;
    char *l = NULL, p[256];
    size_t cap = 0;
    while (getline(&l, &cap, f) > 0) {
        if (!place_on(l, p))
            continue;
        if (N_NEVER == MAX_NEVER) {
            fprintf(stderr, "slynx-guardd: the never list is too long: only the first %d places are used\n", MAX_NEVER);
            break;
        }
        if ((NEVER[N_NEVER] = strdup(p)))
            N_NEVER++;
    }
    free(l);
    fclose(f);
}

/* on the list: the host itself, or under a *.domain (the domain itself too) */
static int is_never(const char *host)
{
    if (!host || !*host)
        return 0;
    size_t hn = strlen(host);
    for (int i = 0; i < N_NEVER; i++) {
        const char *p = NEVER[i];
        if (!strncmp(p, "*.", 2)) {
            const char *d = p + 2;
            size_t dn = strlen(d);
            if (!strcasecmp(host, d) || (hn > dn && host[hn - dn - 1] == '.' && !strcasecmp(host + hn - dn, d)))
                return 1;
        } else if (!strcasecmp(host, p)) {
            return 1;
        }
    }
    return 0;
}

/* the name asked in an outgoing DNS question ("" none) */
static void dns_question(const unsigned char *m, size_t len, char *out, size_t on)
{
    out[0] = 0;
    if (len < 13 || (m[2] & 0x80))
        return;
    size_t at = 12, k = 0;
    while (at < len && m[at]) {
        unsigned c = m[at++];
        if (c & 0xc0 || at + c > len || k + c + 2 >= on) {
            out[0] = 0;                 /* not a name we can read: none (never half of one) */
            return;
        }
        if (k)
            out[k++] = '.';
        memcpy(out + k, m + at, c);
        k += c;
        at += c;
    }
    out[k] = 0;
}

/* --never / --allow: one line more or less in the file (the rest stays as it is, comments and order too), the
 * running guard told */
static int edit_list(const char *place, int add)
{
    char p[256];
    snprintf(p, sizeof p, "%s", place);
    for (char *c = p; *c; c++)
        if (*c >= 'A' && *c <= 'Z')
            *c = (char) (*c - 'A' + 'a');
    if (!valid_place(p)) {
        fprintf(stderr, "slynx-guardd: not a place: %s\n", place);
        return 2;
    }
    mkdir("/etc/slynx-guard", 0755);
    FILE *old = fopen(NEVER_FILE, "r");
    if (!old && errno != ENOENT) {          /* there, but unreadable: not made anew */
        fprintf(stderr, "slynx-guardd: %s can't be read\n", NEVER_FILE);
        return 1;
    }
    FILE *f = fopen(NEVER_FILE ".new", "w");
    if (!f) {
        if (old)
            fclose(old);
        return 1;
    }
    if (!old)
        fprintf(f, "# slynx-guard: never connect to these (a host, or *.domain with everything below it).\n"
                   "# slynxtraffic edits this; by hand is fine too.\n");
    int had = 0, bad = 0;
    char *l = NULL, q[256];
    size_t cap = 0;
    ssize_t n;
    while (old && (n = getline(&l, &cap, old)) > 0) {
        if (place_on(l, q) && !strcmp(q, p)) {
            had = 1;
            if (!add)
                continue;
        }
        fwrite(l, 1, (size_t) n, f);
        if (l[n - 1] != '\n')
            fputc('\n', f);
    }
    free(l);
    if (old) {
        bad = ferror(old);
        fclose(old);
    }
    if (add && !had)
        fprintf(f, "%s\n", p);
    bad |= ferror(f) || fflush(f) != 0 || fsync(fileno(f)) != 0;
    if (bad) {                              /* not read or written to the end: the list stays as it was */
        fclose(f);
        unlink(NEVER_FILE ".new");
        return 1;
    }
    if (fclose(f) != 0 || chmod(NEVER_FILE ".new", 0644) != 0 || rename(NEVER_FILE ".new", NEVER_FILE) != 0)
        return 1;
    FILE *pf = fopen(GUARD_PID, "r");
    int pid = 0;
    if (pf) {
        if (fscanf(pf, "%d", &pid) != 1)
            pid = 0;
        fclose(pf);
    }
    if (pid > 1)
        kill(pid, SIGUSR1);
    printf("%s %s\n", add ? "never:" : "allowed again:", p);
    return 0;
}

static int nft(const char *script)
{
    FILE *p = popen("nft -f - 2>&1", "w");
    if (!p)
        return 0;
    fputs(script, p);
    return pclose(p) == 0;
}

/* our table away; "add" first (nothing if it's there), so the delete can't fail on a first start
 * after boot (it printed "Could not process rule" on the console there: brobr, LQ 2026-12-03) */
static void rules_off(void)
{
    nft("add table inet slynx_guard\ndelete table inet slynx_guard\n");
}

#define LOG_MAX (5 * 1024 * 1024)        /* then .old, a new one begun: 10 MB at most */

static void log_open(void)
{
    struct stat st;
    if (stat(GUARD_LOG, &st) == 0 && st.st_size > LOG_MAX)
        rename(GUARD_LOG, GUARD_LOG ".old");
    LOG = fopen(GUARD_LOG, "a");
    if (LOG) {
        chmod(GUARD_LOG, 0640);
        setvbuf(LOG, NULL, _IOLBF, 0);
    }
}

static void send_all(int fd, const char *s)
{
    size_t n = strlen(s);
    if (send(fd, s, n, MSG_DONTWAIT | MSG_NOSIGNAL) != (ssize_t) n) {   /* slow or gone: let go */
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (CLIENTS[i] == fd)
                CLIENTS[i] = -1;
        close(fd);
    }
}

/* a line (time, pid, uid, …) for this reader? The socket is open to the whole "users" group: nobody
 * sees another person's connections. Root sees all; everyone else their own and the system's
 * (root's, the daemons' below uid 1000, and those no program could be found for, uid -1), which is
 * what a computer does behind your back */
#define FIRST_PERSON 1000               /* Slackware's (and most systems') first user id */
static int may_see(uid_t reader, const char *line)
{
    if (reader == 0)
        return 1;
    const char *t = strchr(line, '\t');
    t = t ? strchr(t + 1, '\t') : NULL;
    if (!t)
        return 0;
    long uid = strtol(t + 1, NULL, 10);
    return uid < FIRST_PERSON || uid == (long) reader;
}

static void emit(const char *line)
{
    free(RING_LINES[RING_AT]);
    RING_LINES[RING_AT] = strdup(line);
    RING_AT = (RING_AT + 1) % RING;
    if (LOG) {
        fputs(line, LOG);
        if (ftell(LOG) > LOG_MAX) {
            fclose(LOG);
            log_open();
        }
    }
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (CLIENTS[i] >= 0 && may_see(CLIENT_UID[i], line))
            send_all(CLIENTS[i], line);
}

/* tabs and newlines would break a line: they become spaces */
static void clean(char *s)
{
    for (; *s; s++)
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
        else if ((unsigned char) *s < 0x20 || *s == 0x7f)
            *s = '?';                   /* escape codes (from a DNS answer, a program's name) never
                                         * reach the log or the terminal that shows it */
}

static int on_out(struct nfq_q_handle *qh, struct nfgenmsg *msg, struct nfq_data *nfa, void *data)
{
    (void) msg; (void) data;
    struct nfqnl_msg_packet_hdr *ph = nfq_get_msg_packet_hdr(nfa);
    uint32_t id = ph ? ntohl(ph->packet_id) : 0;
    unsigned char *p;
    int len = nfq_get_payload(nfa, &p), verdict = NF_ACCEPT;
    if (len >= 20) {
        int v6 = (p[0] >> 4) == 6, proto, hl;
        const unsigned char *src, *dst;
        if (v6) {
            proto = len >= 40 ? p[6] : 0;
            hl = 40;
            src = p + 8;
            dst = p + 24;
        } else {
            proto = p[9];
            hl = (p[0] & 0x0f) * 4;
            src = p + 12;
            dst = p + 16;
        }
        if ((proto == 6 || proto == 17) && len >= hl + 4) {
            int sport = p[hl] << 8 | p[hl + 1], dport = p[hl + 2] << 8 | p[hl + 3];
            GuardProc pr;
            look_process(proto == 6, v6, src, sport, dst, dport, &pr);
            char ip[48];
            inet_ntop(v6 ? AF_INET6 : AF_INET, dst, ip, sizeof ip);
            char host[256];
            snprintf(host, sizeof host, "%s", names_find(ip) ? names_find(ip) : "");
            /* a DNS question: the name it asks for decides */
            char asked[256] = "";
            if (proto == 17 && dport == 53 && len > hl + 8)
                dns_question(p + hl + 8, (size_t) (len - hl - 8), asked, sizeof asked);
            int never = is_never(host) || is_never(asked);
            if (*asked)
                snprintf(host, sizeof host, "%s", asked);
            verdict = never ? NF_DROP : NF_ACCEPT;
            clean(pr.exe);
            clean(pr.comm);
            clean(host);
            char line[1024];
            snprintf(line, sizeof line, "%ld\t%d\t%d\t%s\t%s\t%s\t%s\t%d\t%s\t%s\n", (long) time(NULL),
                     (int) pr.pid, (int) pr.uid, *pr.exe ? pr.exe : "?", *pr.comm ? pr.comm : "?",
                     proto == 6 ? "tcp" : "udp", ip, dport, host, never ? "never" : "ok");
            emit(line);
        }
    }
    return nfq_set_verdict(qh, id, (uint32_t) verdict, 0, NULL);
}

static int on_dns(struct nfq_q_handle *qh, struct nfgenmsg *msg, struct nfq_data *nfa, void *data)
{
    (void) msg; (void) data;
    struct nfqnl_msg_packet_hdr *ph = nfq_get_msg_packet_hdr(nfa);
    uint32_t id = ph ? ntohl(ph->packet_id) : 0;
    unsigned char *p;
    int len = nfq_get_payload(nfa, &p);
    if (len >= 28) {
        int hl = (p[0] >> 4) == 6 ? 40 : (p[0] & 0x0f) * 4;
        if (len > hl + 8)
            names_from_dns(p + hl + 8, (size_t) (len - hl - 8));
    }
    return nfq_set_verdict(qh, id, NF_ACCEPT, 0, NULL);
}

static void on_signal(int s)
{
    if (s == SIGUSR1)
        RELOAD = 1;                     /* the never list changed */
    else
        STOP = 1;
}

static int listen_socket(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", GUARD_SOCK);
    unlink(GUARD_SOCK);
    if (bind(fd, (struct sockaddr *) &a, sizeof a) || listen(fd, 8)) {
        close(fd);
        return -1;
    }
    struct group *g = getgrnam("users");
    if (g && chown(GUARD_SOCK, 0, g->gr_gid) == 0)
        chmod(GUARD_SOCK, 0660);
    else
        chmod(GUARD_SOCK, 0600);
    return fd;
}

static void new_client(int lfd)
{
    int c = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
    if (c < 0)
        return;
    int slot = -1;
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (CLIENTS[i] < 0)
            slot = i;
    struct ucred who;
    socklen_t wl = sizeof who;
    if (slot < 0 || getsockopt(c, SOL_SOCKET, SO_PEERCRED, &who, &wl) != 0) {
        close(c);
        return;
    }
    /* what happened so far, oldest first: room for all of it in the socket (as root we may), and
     * never waiting for the reader. A reader that doesn't read must not hold us up: every new
     * connection waits for our verdict, so a stuck guard would stall the network (anyone in the
     * "users" group can connect) */
    int room = 4 << 20;
    if (setsockopt(c, SOL_SOCKET, SO_SNDBUFFORCE, &room, sizeof room) != 0)
        setsockopt(c, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
    for (int k = 0; k < RING; k++) {
        const char *l = RING_LINES[(RING_AT + k) % RING];
        size_t n = l ? strlen(l) : 0;
        if (l && may_see(who.uid, l) && send(c, l, n, MSG_DONTWAIT | MSG_NOSIGNAL) != (ssize_t) n) {
            close(c);
            return;
        }
    }
    CLIENT_UID[slot] = who.uid;
    CLIENTS[slot] = c;
}

static pid_t running(void)
{
    FILE *f = fopen(GUARD_PID, "r");
    int pid = 0;
    if (f) {
        if (fscanf(f, "%d", &pid) != 1)
            pid = 0;
        fclose(f);
    }
    char p[64], comm[32] = "";
    snprintf(p, sizeof p, "/proc/%d/comm", pid);
    f = pid > 1 ? fopen(p, "r") : NULL;
    if (f) {
        if (fgets(comm, sizeof comm, f))
            comm[strcspn(comm, "\n")] = 0;
        fclose(f);
    }
    return pid > 1 && !strncmp(comm, "slynx-guardd", 12) ? pid : 0;
}

/* systemd runs (its own test: /run/systemd/system) and our unit is installed (tools/guard-boot):
 * then systemd keeps the guard, and Start, Stop and "at boot" go through systemctl */
#define GUARD_UNIT "/etc/systemd/system/slynx-guard.service"
static int by_systemd(void)
{
    return access("/run/systemd/system", F_OK) == 0 && access(GUARD_UNIT, F_OK) == 0;
}

/* systemctl --quiet A [B] slynx-guard.service; 1 when it worked */
static int systemctl(const char *a, const char *b)
{
    pid_t pid = fork();
    if (pid == 0) {
        execlp("systemctl", "systemctl", "--quiet", a, b ? b : "slynx-guard.service", b ? "slynx-guard.service" : (char *) NULL,
               (char *) NULL);
        _exit(127);
    }
    int st = 0;
    return pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* on or off at boot: on systemd the unit enabled or not; on Slackware rc.slynx-guard (tools/guard-boot)
 * executable or not, a link or a file that isn't root's left alone. Neither: nothing. */
#define GUARD_RC "/etc/rc.d/rc.slynx-guard"
static int at_boot(int on)                      /* 1 done, or there's nothing to switch */
{
    if (by_systemd()) {
        int ok = systemctl(on ? "enable" : "disable", NULL);
        if (!ok)
            fprintf(stderr, "slynx-guardd: systemctl couldn't %s slynx-guard.service\n", on ? "enable" : "disable");
        return ok;
    }
    if (on && !rc_local_line("rc.slynx-guard"))
        return 0;
    int fd = open(GUARD_RC, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    if (fd < 0) {
        if (errno == ENOENT)
            return 1;
        fprintf(stderr, "slynx-guardd: %s is a link or can't be opened\n", GUARD_RC);
        return 0;
    }
    int ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 &&
             fchmod(fd, on ? (st.st_mode | 0111) & 07777 : st.st_mode & 07666) == 0;
    if (!ok)
        fprintf(stderr, "slynx-guardd: couldn't switch %s %s\n", GUARD_RC, on ? "on" : "off");
    close(fd);
    return ok;
}

int main(int argc, char **argv)
{
    int fg = argc > 1 && !strcmp(argv[1], "-f");
    if (argc > 1 && (!strcmp(argv[1], "--stop") || !strcmp(argv[1], "--off"))) {
        if (!strcmp(argv[1], "--off")) {
            if (geteuid() != 0) {
                fprintf(stderr, "slynx-guardd: needs root\n");
                return 1;
            }
            at_boot(0);
            if (by_systemd())
                systemctl("stop", NULL);    /* systemd's: it ends it (its rules go with it) */
        }
        pid_t p = running();
        if (p)
            kill(p, SIGTERM);
        else
            rules_off();                /* left over from a crash: away */
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--on")) {     /* on at boot, then on with the start below */
        if (geteuid() != 0) {
            fprintf(stderr, "slynx-guardd: needs root\n");
            return 1;
        }
        if (!at_boot(1))
            fprintf(stderr, "%s\n", GUARD_NOT_AT_BOOT);     /* slynxtraffic shows the line before it: why */
    }
    if (argc > 2 && !strcmp(argv[1], "--boot")) {
        if (geteuid() != 0) {
            fprintf(stderr, "slynx-guardd: needs root\n");
            return 1;
        }
        return !at_boot(!strcmp(argv[2], "on"));
    }
    if (argc > 2 && (!strcmp(argv[1], "--never") || !strcmp(argv[1], "--allow"))) {
        if (geteuid() != 0) {
            fprintf(stderr, "slynx-guardd: needs root\n");
            return 1;
        }
        return edit_list(argv[2], !strcmp(argv[1], "--never"));
    }
    if (geteuid() != 0) {
        fprintf(stderr, "slynx-guardd: needs root (slynxtraffic starts it with pkexec)\n");
        return 1;
    }
    /* on systemd, started by hand (slynxtraffic's Start): systemd starts it, so it knows and keeps
     * it (the unit runs us again with -f, INVOCATION_ID set) */
    if (!fg && by_systemd() && !getenv("INVOCATION_ID"))
        return systemctl("start", NULL) ? 0 : 1;
    if (running()) {
        fprintf(stderr, "slynx-guardd: already running\n");
        return 0;
    }
    struct nfq_handle *h = nfq_open();
    if (!h) {
        fprintf(stderr, "slynx-guardd: no netfilter queue (is nfnetlink_queue there?)\n");
        return 1;
    }
    nfq_unbind_pf(h, AF_INET);
    nfq_bind_pf(h, AF_INET);
    nfq_unbind_pf(h, AF_INET6);
    nfq_bind_pf(h, AF_INET6);
    struct nfq_q_handle *qo = nfq_create_queue(h, GUARD_Q_OUT, on_out, NULL),
                        *qd = nfq_create_queue(h, GUARD_Q_DNS, on_dns, NULL);
    if (!qo || !qd) {
        fprintf(stderr, "slynx-guardd: couldn't take the queues\n");
        return 1;
    }
    nfq_set_mode(qo, NFQNL_COPY_PACKET, 600);           /* the headers, and a DNS question's name */
    nfq_set_mode(qd, NFQNL_COPY_PACKET, 1500);          /* a DNS answer: all of it */
    /* too busy to look: through it goes, never dropped */
    nfq_set_queue_flags(qo, NFQA_CFG_F_FAIL_OPEN, NFQA_CFG_F_FAIL_OPEN);
    nfq_set_queue_flags(qd, NFQA_CFG_F_FAIL_OPEN, NFQA_CFG_F_FAIL_OPEN);
    rules_off();
    if (!nft(RULES)) {
        fprintf(stderr, "slynx-guardd: nft didn't take the rules\n");
        return 1;
    }
    if (!fg && daemon(0, 0) != 0) {
        rules_off();
        return 1;
    }
    FILE *pf = fopen(GUARD_PID, "w");
    if (pf) {
        fprintf(pf, "%d\n", (int) getpid());
        fclose(pf);
    }
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
    never_load();
    signal(SIGPIPE, SIG_IGN);
    log_open();
    for (int i = 0; i < MAX_CLIENTS; i++)
        CLIENTS[i] = -1;
    int lfd = listen_socket(), qfd = nfq_fd(h);
    char buf[65536] __attribute__((aligned));
    while (!STOP) {
        if (RELOAD) {
            RELOAD = 0;
            never_load();
        }
        struct pollfd pf2[2] = { { qfd, POLLIN, 0 }, { lfd, POLLIN, 0 } };
        if (poll(pf2, lfd >= 0 ? 2 : 1, -1) < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (pf2[0].revents & POLLIN) {
            ssize_t k = recv(qfd, buf, sizeof buf, MSG_DONTWAIT);
            if (k > 0)
                nfq_handle_packet(h, buf, (int) k);
        }
        if (lfd >= 0 && pf2[1].revents & POLLIN)
            new_client(lfd);
    }
    rules_off();
    nfq_destroy_queue(qo);
    nfq_destroy_queue(qd);
    nfq_close(h);
    unlink(GUARD_SOCK);
    unlink(GUARD_PID);
    if (LOG)
        fclose(LOG);
    return 0;
}
