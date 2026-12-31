/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper, slynxsys's jobs (the roothelper's main.c hands them over; its other jobs: power.c,
 * disk.c):
 *
 *   slynx-roothelper service start|stop|restart|enable|disable NAME
 *   slynx-roothelper browser block|unblock BROWSER ID
 *                            an extension into (or out of) ExtensionInstallBlocklist in slynx.json in
 *                            the browser's managed policies (/etc/chromium/policies/managed …); other
 *                            files there are never touched
 *   slynx-roothelper firewall apply      a firewall.conf on stdin: checked, kept in /etc/slynx, loaded
 *   slynx-roothelper firewall load       /etc/slynx/firewall.conf loaded (at boot: rc.firewall)
 *   slynx-roothelper firewall boot on|off   Slackware's /etc/rc.d/rc.firewall: ours made and switched
 *                            on or off; one that isn't ours is never touched. On systemd:
 *                            slynx-firewall.service enabled or disabled
 *   slynx-roothelper wireguard create NAME   a new tunnel's config on stdin: checked line by line,
 *                            written to /etc/wireguard/NAME.conf (root's alone); never over one
 *   slynx-roothelper wireguard list|up NAME|down NAME|show NAME
 *                            the tunnels in /etc/wireguard (names only), wg-quick up/down, wg show
 *                            (wg never shows the private key)
 *   slynx-roothelper updates write FILE [BYTES]   FILE (only slackpkg's mirrors, blacklist, greylist, slackpkgplus.conf,
 *                            sbopkg's sbopkg.conf, blacklist, sbotools.conf; already there) anew from stdin: text,
 *                            256 KiB at most, written beside it and moved over it, its mode kept
 *   slynx-roothelper updates refresh
 *                            slackpkg's list of packages fetched anew from the mirror (slackpkg
 *                            update); nothing is installed
 *   slynx-roothelper ports      which program holds which socket ("INODE PROGRAM<tab>FILE" lines): read only,
 *                            for Security → Open ports, which can't look into root's processes
 *
 * Run through pkexec (data/polkit/org.slynx.root.policy, an action per job: root's password,
 * remembered for a few minutes). The service must exist; it is handed to the system's own tool, never a shell:
 *
 *   Slackware  /etc/rc.d/rc.NAME start|stop|restart; enable/disable = chmod +x / -x
 *   SysV       service NAME …; update-rc.d NAME enable|disable (or chkconfig NAME on|off)
 *   OpenRC     rc-service NAME …; rc-update add|del NAME default
 *   runit      sv up|down|restart NAME; a link in /var/service (or /run/runit/service)
 *   s6         s6-rc -u|-d change NAME; s6-service add|delete default NAME
 *   FreeBSD    service NAME …; sysrc NAME_enable=YES|NO
 *   OpenBSD    rcctl start|stop|restart|enable|disable NAME
 *   systemd    systemctl start|stop|restart|enable|disable NAME */
#define _GNU_SOURCE
#include "../roothelper/rclocal.h"
#include "svc.h"
#include "browsers.h"
#include "fw.h"
#include "json.h"
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <unistd.h>

static void mkdirs(const char *path)
{
    char p[400];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
    mkdir(p, 0755);
}

/* Firefox: policies.json's policies.ExtensionSettings.<id> = { "installation_mode": "blocked" }, the
 * file's other policies left as they are; the ids slynx blocked kept in FIREFOX_BLOCKS, and only
 * those are unblocked here */
static SxJson *clone(const SxJson *j)
{
    char *t = sx_json_write(j, 0);
    SxJson *c = t ? sx_json_parse(t, (size_t) -1, NULL) : NULL;
    free(t);
    return c;
}

static int write_json(const char *path, SxJson *o)
{
    char tmp[420];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    return sx_json_write_file(tmp, o, 1) == 0 && chmod(tmp, 0644) == 0 && rename(tmp, path) == 0;
}

static int moz_block(const Browser *b, int block, const char *id)
{
    char path[400];
    snprintf(path, sizeof path, "%s/policies.json", b->policy);
    /* ours to unblock only: in slynx's list */
    int ours = 0;
    FILE *l = fopen(FIREFOX_BLOCKS, "r");
    char line[200];
    while (l && fgets(line, sizeof line, l)) {
        line[strcspn(line, "\n")] = 0;
        ours |= !strcmp(line, id);
    }
    if (l)
        fclose(l);
    if (!block && !ours) {
        fprintf(stderr, "slynx-roothelper: %s wasn't blocked by slynx\n", id);
        return 1;
    }
    SxJson *o = sx_json_read_file(path, NULL);
    if (access(path, F_OK) == 0 && !sx_json_is(o, SX_JSON_OBJECT)) {
        fprintf(stderr, "slynx-roothelper: %s isn't JSON: left as it is\n", path);
        sx_json_free(o);
        return 1;
    }
    if (!o)
        o = sx_json_new_object();
    SxJson *pol = sx_json_get(o, "policies");
    if (!sx_json_is(pol, SX_JSON_OBJECT)) {
        sx_json_set(o, "policies", sx_json_new_object());
        pol = sx_json_get(o, "policies");
    }
    if (block && !ours && sx_json_get(sx_json_get(pol, "ExtensionSettings"), id)) {
        fprintf(stderr, "slynx-roothelper: %s has a rule for %s already, not slynx's: left as it is\n", path, id);
        sx_json_free(o);
        return 1;
    }
    /* ExtensionSettings anew: every entry but this one, then this one when blocking */
    SxJson *old = sx_json_get(pol, "ExtensionSettings"), *es = sx_json_new_object();
    for (size_t i = 0; sx_json_is(old, SX_JSON_OBJECT) && i < sx_json_len(old); i++) {
        const char *k = sx_json_key_at(old, i);
        if (k && strcmp(k, id))
            sx_json_set(es, k, clone(sx_json_at(old, i)));
    }
    if (block) {
        SxJson *e = sx_json_new_object();
        sx_json_set(e, "installation_mode", sx_json_new_string("blocked"));
        sx_json_set(es, id, e);
    }
    sx_json_set(pol, "ExtensionSettings", es);
    mkdirs(b->policy);
    int ok = write_json(path, o);
    sx_json_free(o);
    if (!ok) {
        fprintf(stderr, "slynx-roothelper: couldn't write %s\n", path);
        return 1;
    }
    /* slynx's list: with it, or without it */
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.new", FIREFOX_BLOCKS);
    mkdirs("/etc/slynx");
    FILE *in = fopen(FIREFOX_BLOCKS, "r"), *out = fopen(tmp, "w");
    while (in && out && fgets(line, sizeof line, in)) {
        line[strcspn(line, "\n")] = 0;
        if (*line && strcmp(line, id))
            fprintf(out, "%s\n", line);
    }
    if (out && block)
        fprintf(out, "%s\n", id);
    if (in)
        fclose(in);
    if (!out || fclose(out) != 0 || rename(tmp, FIREFOX_BLOCKS) != 0) {
        fprintf(stderr, "slynx-roothelper: couldn't write %s\n", FIREFOX_BLOCKS);
        return 1;
    }
    printf("%s %s in %s\n", block ? "blocked" : "unblocked", id, path);
    return 0;
}

static int browser(const char *act, const char *key, const char *id)
{
    const Browser *b = browser_by_key(key);
    int block = !strcmp(act, "block");
    if (!b || !b->policy || (!block && strcmp(act, "unblock")) ||
        !(b->mozilla ? ext_valid_moz_id(id) : ext_valid_id(id))) {
        fprintf(stderr, "slynx-roothelper: not a browser slynx blocks in, an action or an extension id\n");
        return 2;
    }
    if (b->mozilla)
        return moz_block(b, block, id);
    char path[400], tmp[420];
    snprintf(path, sizeof path, "%s/slynx.json", b->policy);
    SxJson *o = sx_json_read_file(path, NULL);
    SxJson *arr = sx_json_get(o, "ExtensionInstallBlocklist");
    if (access(path, F_OK) == 0 && (!sx_json_is(o, SX_JSON_OBJECT) || (arr && !sx_json_is(arr, SX_JSON_ARRAY)))) {
        /* damaged: an empty list in its place would allow everything that was blocked */
        fprintf(stderr, "slynx-roothelper: %s isn't what slynx wrote: left as it is\n", path);
        sx_json_free(o);
        return 1;
    }
    if (!o)
        o = sx_json_new_object();
    SxJson *keep = sx_json_new_array();
    int had = 0;
    for (size_t i = 0; i < sx_json_len(arr); i++) {
        const char *s = sx_json_str(sx_json_at(arr, i));
        if (s && !strcmp(s, id)) {
            had = 1;
            continue;
        }
        if (s)
            sx_json_push(keep, sx_json_new_string(s));
    }
    if (block)
        sx_json_push(keep, sx_json_new_string(id));
    sx_json_set(o, "ExtensionInstallBlocklist", keep);   /* replaces (and frees) the old */
    mkdirs(b->policy);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    int ok = o && sx_json_write_file(tmp, o, 1) == 0 && chmod(tmp, 0644) == 0 && rename(tmp, path) == 0;
    sx_json_free(o);
    if (!ok) {
        fprintf(stderr, "slynx-roothelper: couldn't write %s\n", path);
        return 1;
    }
    printf("%s %s in %s\n", block ? "blocked" : had ? "unblocked" : "wasn't blocked", id, path);
    return 0;
}

static int execute(char *const argv[]);

/* ---- WireGuard ---- */
static int wg_name_ok(const char *n)
{
    size_t k = strlen(n);
    if (k < 1 || k > 15)
        return 0;
    for (const char *c = n; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("_=+.-", *c)))
            return 0;
    char p[64];
    snprintf(p, sizeof p, "/etc/wireguard/%s.conf", n);
    return access(p, F_OK) == 0;
}

/* a tunnel config as slynxsys writes it: these sections and keys only, values without anything a
 * shell or wg-quick's PostUp could use */
static int wg_config_ok(const char *text)
{
    static const char *const KEYS[] = { "PrivateKey", "Address", "ListenPort", "DNS", "PublicKey", "Endpoint",
                                        "AllowedIPs", "PersistentKeepalive", NULL };
    char *t = strdup(text), *save = NULL;
    int ok = 1, interface = 0;
    for (char *l = strtok_r(t, "\n", &save); l && ok; l = strtok_r(NULL, "\n", &save)) {
        if (!*l || *l == '#')
            continue;
        if (!strcmp(l, "[Interface]")) {
            interface++;
            continue;
        }
        if (!strcmp(l, "[Peer]"))
            continue;
        char *eq = strstr(l, " = ");
        if (!eq) {
            ok = 0;
            break;
        }
        *eq = 0;
        int known = 0;
        for (int i = 0; KEYS[i]; i++)
            known |= !strcmp(l, KEYS[i]);
        for (const char *v = eq + 3; *v && known; v++)
            if (!((*v >= 'a' && *v <= 'z') || (*v >= 'A' && *v <= 'Z') || (*v >= '0' && *v <= '9') || strchr("+/=.:,[]- ", *v)))
                known = 0;
        ok = known;
    }
    free(t);
    return ok && interface == 1;
}

static int wireguard(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[2], "create")) {
        const char *n = argv[3];
        size_t k = strlen(n);
        int name_ok = k >= 1 && k <= 15;
        for (const char *c = n; *c && name_ok; c++)
            name_ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("_=+.-", *c);
        static char buf[8192];
        size_t got = fread(buf, 1, sizeof buf - 1, stdin);
        buf[got] = 0;
        if (!name_ok || !wg_config_ok(buf)) {
            fprintf(stderr, "slynx-roothelper: not a tunnel name or not a tunnel config slynx makes\n");
            return 2;
        }
        char p[64], tmp[80];                /* whole or not at all: written beside it, then given its name */
        snprintf(p, sizeof p, "/etc/wireguard/%s.conf", n);
        snprintf(tmp, sizeof tmp, "/etc/wireguard/.%s.slynx-new", n);
        mkdir("/etc/wireguard", 0700);
        unlink(tmp);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        int ok = fd >= 0 && write(fd, buf, got) == (ssize_t) got && fsync(fd) == 0;
        if (fd >= 0)
            ok &= close(fd) == 0;
        int there = ok && link(tmp, p) != 0 && errno == EEXIST;     /* never over another one */
        ok = ok && !there && access(p, F_OK) == 0;
        unlink(tmp);
        if (there)
            fprintf(stderr, "slynx-roothelper: %s is there already\n", p);
        else
            fprintf(ok ? stdout : stderr, "%s\n", ok ? "made" : "writing failed");
        return ok ? 0 : 1;
    }
    if (argc == 3 && !strcmp(argv[2], "list")) {
        DIR *d = opendir("/etc/wireguard");
        if (!d)
            return 0;
        struct dirent *e;
        while ((e = readdir(d))) {
            size_t k = strlen(e->d_name);
            if (k > 5 && !strcmp(e->d_name + k - 5, ".conf"))
                printf("%.*s\n", (int) (k - 5), e->d_name);
        }
        closedir(d);
        return 0;
    }
    if (argc == 4 && wg_name_ok(argv[3])) {
        if (!strcmp(argv[2], "up") || !strcmp(argv[2], "down")) {
            char *v[] = { "wg-quick", argv[2], argv[3], NULL };
            return execute(v);
        }
        if (!strcmp(argv[2], "show")) {
            char *v[] = { "wg", "show", argv[3], NULL };
            return execute(v);
        }
    }
    fprintf(stderr, "use: slynx-roothelper wireguard list|up NAME|down NAME|show NAME\n");
    return 2;
}

/* ---- the firewall ---- */
#define RC_FIREWALL "/etc/rc.d/rc.firewall"
#define FW_UNIT "/etc/systemd/system/slynx-firewall.service"   /* on systemd (tools/guard-boot) */
#define FW_MARK "# slynx firewall"

/* One nft run, so one transaction: nft takes a file all or nothing. "add table" first (never fails:
 * it makes an empty one when there's none), so "delete table" can't fail on a first start; then the
 * new table. When anything in it fails, nothing changes: the rules that were there stay (security
 * review: it used to delete in one run and load in a second, so a failed load left no firewall). */
static int fw_load(const Fw *f)
{
    static char nft[32768];
    int k = snprintf(nft, sizeof nft, "add table inet slynx_fw\ndelete table inet slynx_fw\n");
    if (f->on)
        fw_nft(f, nft + k, sizeof nft - (size_t) k);
    FILE *p = popen("nft -f - 2>&1", "w");
    if (!p)
        return 0;
    fputs(nft, p);
    int ok = pclose(p) == 0;
    FILE *st = fopen(FW_STATE, "w");
    if (st) {
        fprintf(st, "%s %ld\n", !ok ? "failed" : f->on ? "on" : "off", (long) time(NULL));
        fclose(st);
    }
    return ok;
}

static int firewall(int argc, char **argv)
{
    static Fw f;
    if (argc == 3 && !strcmp(argv[2], "apply")) {
        static char buf[16384];
        size_t n = fread(buf, 1, sizeof buf - 1, stdin);
        buf[n] = 0;
        if (!fw_parse(&f, buf)) {
            fprintf(stderr, "slynx-roothelper: that firewall.conf isn't valid\n");
            return 2;
        }
        static char text[16384];
        fw_text(&f, text, sizeof text);
        /* written beside, loaded, and only then the one the next boot reads: rules nft refuses never get there */
        mkdir("/etc/slynx", 0755);
        FILE *o = fopen(FW_CONF ".new", "w");
        int wrote = o && fputs(text, o) >= 0 && fflush(o) == 0 && fsync(fileno(o)) == 0;
        if (o)
            wrote &= fclose(o) == 0;
        if (!wrote || chmod(FW_CONF ".new", 0644)) {
            fprintf(stderr, "slynx-roothelper: couldn't write %s\n", FW_CONF);
            unlink(FW_CONF ".new");
            return 1;
        }
        if (!fw_load(&f)) {
            fprintf(stderr, "slynx-roothelper: nft didn't take the rules\n");
            unlink(FW_CONF ".new");
            return 1;
        }
        if (rename(FW_CONF ".new", FW_CONF)) {
            static Fw was;
            fprintf(stderr, "slynx-roothelper: couldn't write %s\n", FW_CONF);
            unlink(FW_CONF ".new");
            if (fw_read(&was, FW_CONF))         /* what runs is what is kept */
                fw_load(&was);
            return 1;
        }
        printf("firewall %s\n", f.on ? "on" : "off");
        return 0;
    }
    if (argc == 3 && !strcmp(argv[2], "load")) {
        if (!fw_read(&f, FW_CONF))
            return 0;                   /* nothing kept: nothing to load */
        return fw_load(&f) ? 0 : 1;
    }
    if (argc == 4 && !strcmp(argv[2], "boot")) {
        int on = !strcmp(argv[3], "on");
        /* systemd with our unit (tools/guard-boot put it there): enabled or not, nothing else */
        if (access("/run/systemd/system", F_OK) == 0 && access(FW_UNIT, F_OK) == 0) {
            pid_t pid = fork();
            if (pid == 0) {
                execlp("systemctl", "systemctl", "--quiet", on ? "enable" : "disable", "slynx-firewall.service", (char *) NULL);
                _exit(127);
            }
            int st = 0;
            if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
                fprintf(stderr, "slynx-roothelper: systemctl couldn't %s slynx-firewall.service\n", on ? "enable" : "disable");
                return 1;
            }
            printf("at boot: %s\n", on ? "on" : "off");
            return 0;
        }
        /* someone else's rc.firewall: left alone */
        FILE *r = fopen(RC_FIREWALL, "r");
        if (r) {
            char l[200] = "";
            int ours = 0;
            while (fgets(l, sizeof l, r))
                ours |= !strncmp(l, FW_MARK, strlen(FW_MARK));
            fclose(r);
            if (!ours) {
                fprintf(stderr, "slynx-roothelper: %s is someone else's; left alone\n", RC_FIREWALL);
                return 3;
            }
        }
        FILE *o = fopen(RC_FIREWALL ".new", "w");
        if (!o)
            return 1;
        fprintf(o, "#!/bin/sh\n" FW_MARK ": what may come in (slynxsys → security → firewall). Made by slynx-roothelper;\n"
                   "# replace it with your own and slynx leaves it alone.\n"
                   "case \"$1\" in\n"
                   "  stop) nft delete table inet slynx_fw 2>/dev/null ;;\n"
                   "  *) %s/slynx-roothelper firewall load ;;\n"
                   "esac\n", LIBEXECDIR);
        if (fclose(o) != 0 || chmod(RC_FIREWALL ".new", on ? 0755 : 0644) || rename(RC_FIREWALL ".new", RC_FIREWALL))
            return 1;
        printf("at boot: %s\n", on ? "on" : "off");
        return 0;
    }
    fprintf(stderr, "use: slynx-roothelper firewall apply|load|boot on|off\n");
    return 2;
}

/* every socket's inode and the program holding it */
static int ports(void)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char fdd[300], comm[64] = "", cp[300];
        snprintf(cp, sizeof cp, "/proc/%s/comm", e->d_name);
        FILE *c = fopen(cp, "r");
        if (c) {
            if (fgets(comm, sizeof comm, c))
                comm[strcspn(comm, "\n")] = 0;
            fclose(c);
        }
        char ep[300], exe[256] = "";      /* its file too: what it's for comes from its package */
        snprintf(ep, sizeof ep, "/proc/%s/exe", e->d_name);
        ssize_t ek = readlink(ep, exe, sizeof exe - 1);
        exe[ek > 0 ? ek : 0] = 0;
        snprintf(fdd, sizeof fdd, "/proc/%s/fd", e->d_name);
        DIR *f = opendir(fdd);
        if (!f)
            continue;
        struct dirent *g;
        while ((g = readdir(f))) {
            char link[600], to[128];
            snprintf(link, sizeof link, "%s/%s", fdd, g->d_name);
            ssize_t k = readlink(link, to, sizeof to - 1);
            if (k <= 0)
                continue;
            to[k] = 0;
            unsigned long ino;
            if (sscanf(to, "socket:[%lu]", &ino) == 1)
                printf("%lu %s\t%s\n", ino, comm, exe);
        }
        closedir(f);
    }
    closedir(d);
    return 0;
}

/* ---- slackpkg's and sbopkg's own files, as you edited them in Security → Updates ---- */
static int updates_write(const char *path, const char *bytes)   /* bytes: how many there must be (cut off: nothing is written) */
{
    static const char *const OK[] = { "/etc/slackpkg/mirrors", "/etc/slackpkg/blacklist",
                                      "/etc/slackpkg/greylist", "/etc/slackpkg/slackpkgplus.conf",
                                      "/etc/sbopkg/sbopkg.conf",
                                      "/etc/sbopkg/blacklist", "/etc/sbotools/sbotools.conf", NULL };
    int known = 0;
    for (int i = 0; OK[i]; i++)
        known |= !strcmp(path, OK[i]);
    struct stat st;
    if (!known || lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "slynx-roothelper: not one of slackpkg's or sbopkg's files\n");
        return 2;
    }
    static char buf[256 * 1024 + 1];
    size_t n = fread(buf, 1, sizeof buf, stdin);
    if (n == sizeof buf) {
        fprintf(stderr, "slynx-roothelper: too long\n");
        return 2;
    }
    if (ferror(stdin) || (bytes ? strspn(bytes, "0123456789") != strlen(bytes) || !*bytes || strtoul(bytes, NULL, 10) != n : !n)) {
        fprintf(stderr, "slynx-roothelper: the text didn't come whole: the file stays as it is\n");
        return 2;
    }
    if (memchr(buf, 0, n)) {
        fprintf(stderr, "slynx-roothelper: not text\n");
        return 2;
    }
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.slynx-new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, st.st_mode & 07777);
    if (fd < 0) {
        perror("slynx-roothelper");
        return 1;
    }
    int ok = write(fd, buf, n) == (ssize_t) n && fchown(fd, st.st_uid, st.st_gid) == 0 && fsync(fd) == 0;
    ok &= close(fd) == 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        perror("slynx-roothelper");
        return 1;
    }
    return 0;
}


static int execute(char *const argv[])
{
    execvp(argv[0], argv);
    fprintf(stderr, "slynx-roothelper: %s isn't there\n", argv[0]);
    return 127;
}

static int known(const char *what, const char *name)
{
    char p[300];
    snprintf(p, sizeof p, what, name);
    return access(p, F_OK) == 0;
}

int sys_root(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "ports"))
        return ports();
    if (argc >= 3 && !strcmp(argv[1], "wireguard"))
        return wireguard(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "firewall"))
        return firewall(argc, argv);
    if ((argc == 4 || argc == 5) && !strcmp(argv[1], "updates") && !strcmp(argv[2], "write"))
        return updates_write(argv[3], argc == 5 ? argv[4] : NULL);
    if (argc == 3 && !strcmp(argv[1], "updates") && !strcmp(argv[2], "refresh")) {
        /* slackpkg's list only: sbopkg's sync stays yours (for SBo-git current it deletes its
         * copy first and clones it anew) */
        char *v[] = { "slackpkg", "-batch=on", "-default_answer=y", "update", NULL };
        return execute(v);
    }
    if (argc == 5 && !strcmp(argv[1], "browser"))
        return browser(argv[2], argv[3], argv[4]);
    if (argc != 4 || strcmp(argv[1], "service")) {
        fprintf(stderr, "use: slynx-roothelper service start|stop|restart|reload|enable|disable NAME\n");
        return 2;
    }
    const char *act = argv[2], *name = argv[3];
    static const char *const ACTS[] = { "start", "stop", "restart", "enable", "disable", "reload", NULL };
    int a = -1;
    for (int i = 0; ACTS[i]; i++)
        if (!strcmp(act, ACTS[i]))
            a = i;
    if (a < 0 || !svc_valid_name(name)) {
        fprintf(stderr, "slynx-roothelper: not an action or not a service name\n");
        return 2;
    }
    int on = a == 3, runact = a <= 2 || a == 5;     /* reload (5): read the config again, keep running */
    char nm[128], *n = nm;
    snprintf(nm, sizeof nm, "%s", name);
    switch (svc_system()) {
    case SVC_SLACKWARE: {
        char p[300];
        snprintf(p, sizeof p, "/etc/rc.d/%s", name);
        struct stat st;
        if (strncmp(name, "rc.", 3) || stat(p, &st) != 0 || !S_ISREG(st.st_mode)) {
            fprintf(stderr, "slynx-roothelper: no %s\n", p);
            return 1;
        }
        if (on && !rc_local_line(name))
            return 1;
        if (!runact)
            return chmod(p, on ? (st.st_mode | 0755) : (st.st_mode & ~0111)) == 0 ? 0 : 1;
        /* Slackware's rc.httpd calls reloading "graceful" */
        const char *sa = a == 5 && !strcmp(name, "rc.httpd") ? "graceful" : act;
        char *v[] = { "/bin/sh", p, (char *) sa, NULL };
        return execute(v);
    }
    case SVC_SYSV:
        if (!known("/etc/init.d/%s", name))
            return 1;
        if (runact) {
            char *v[] = { "service", n, (char *) act, NULL };
            return execute(v);
        }
        if (access("/usr/sbin/update-rc.d", X_OK) == 0) {
            char *v[] = { "update-rc.d", n, on ? "enable" : "disable", NULL };
            return execute(v);
        } else {
            char *v[] = { "chkconfig", n, on ? "on" : "off", NULL };
            return execute(v);
        }
    case SVC_OPENRC:
        if (!known("/etc/init.d/%s", name))
            return 1;
        if (runact) {
            char *v[] = { "rc-service", n, (char *) act, NULL };
            return execute(v);
        } else {
            char *v[] = { "rc-update", on ? "add" : "del", n, "default", NULL };
            return execute(v);
        }
    case SVC_RUNIT: {
        const char *avail = access("/etc/sv", F_OK) == 0 ? "/etc/sv" : "/etc/runit/sv";
        const char *active = access("/var/service", F_OK) == 0 ? "/var/service" : "/run/runit/service";
        char src[300], dst[300];
        snprintf(src, sizeof src, "%s/%s", avail, name);
        snprintf(dst, sizeof dst, "%s/%s", active, name);
        if (access(src, F_OK) != 0)
            return 1;
        if (a == 3)
            return symlink(src, dst) == 0 ? 0 : 1;
        if (a == 4)
            return unlink(dst) == 0 ? 0 : 1;
        char *v[] = { "sv", a == 0 ? "up" : a == 1 ? "down" : a == 5 ? "reload" : "restart", n, NULL };
        return execute(v);
    }
    case SVC_S6:
        if (runact && a != 2 && a != 5) {
            char *v[] = { "s6-rc", a == 0 ? "-u" : "-d", "change", n, NULL };
            return execute(v);
        } else if (a == 2 || a == 5) {          /* s6-rc has no reload: a restart */
            char *v[] = { "sh", "-c", "s6-rc -d change \"$1\" && s6-rc -u change \"$1\"", "sh", n, NULL };
            return execute(v);
        } else {
            char *v[] = { "s6-service", on ? "add" : "delete", "default", n, NULL };
            return execute(v);
        }
    case SVC_FREEBSD:
        if (runact) {
            char *v[] = { "service", n, (char *) act, NULL };
            return execute(v);
        } else {
            char kv[160];
            snprintf(kv, sizeof kv, "%s_enable=%s", name, on ? "YES" : "NO");
            char *v[] = { "sysrc", kv, NULL };
            return execute(v);
        }
    case SVC_OPENBSD: {
        char *v[] = { "rcctl", (char *) act, n, NULL };
        return execute(v);
    }
    case SVC_SYSTEMD: {
        char *v[] = { "systemctl", (char *) act, n, NULL };
        return execute(v);
    }
    }
    fprintf(stderr, "slynx-roothelper: this system's services aren't known to slynx\n");
    return 1;
}
