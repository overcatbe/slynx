/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Started on demand: the D-Bus session services, and which of them may be.
 *
 * Any package can put a NAME.service file into /usr/share/dbus-1/services: from then on any program
 * on your session bus can ask for that name, and the bus starts the program behind it (that's how
 * kdeconnectd came up in a session that never asked for KDE). slynx lets you decide:
 *
 *   ~/.config/slynx/on-demand    one line per service: "allow NAME", "block NAME", or "new NAME"
 *                                (came since the last login: blocked until you tick it)
 *   blocking                     ~/.local/share/slynx/dbus-services/NAME.service, Exec=/bin/false and
 *                                a "# blocked by slynx" line. Only slynx's session bus looks there,
 *                                and first (tools/slynx-session starts it with a config of its own
 *                                that lists this folder before the standard ones): XFCE, KDE or any
 *                                other session never sees slynx's choices. Allowed again: the file
 *                                goes. Files there without our line are yours and never touched.
 *   the switch                   "guard on" or "guard off" in that file; off until switched on (no
 *                                file: off; a file from before the switch: on, as it was). Off: slynx
 *                                blocks nothing, its block files go, your choices stay in the file.
 *                                Switched on: what's there now is allowed, what comes later is new
 *   at login (slynxsys --guard)  only while on: what's new is blocked and you get a notification
 *
 * slynx's own services (an Exec in a slynx folder) are always allowed. The bus is asked to read its
 * folders again after every change (ReloadConfig). */
#define _GNU_SOURCE
#include "guard.h"
#include "slynx.h"
#include <dbus/dbus.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MARK "# blocked by slynx: slynxsys → desktop → autostart → on demand"

static void conf_path(char *out, size_t n)
{
    sx_config_path("slynx/on-demand", out, n);
}

static int Switch = -1;                 /* the file's "guard on|off" line; -1: none (file_state) */

static void own_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(out, n, "%s/slynx/dbus-services", x);
    else
        snprintf(out, n, "%s/.local/share/slynx/dbus-services", h ? h : ".");
}

/* where the first version put its blocks (read by every session): ours there are moved away */
static void old_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(out, n, "%s/dbus-1/services", x);
    else
        snprintf(out, n, "%s/.local/share/dbus-1/services", h ? h : ".");
}

/* Name= and Exec= of a .service file; 0 when it has no name */
static int read_service(const char *path, char *name, size_t nn, char *exec, size_t en, int *ours)
{
    FILE *f = fopen(path, "r");
    *name = *exec = 0;
    if (ours)
        *ours = 0;
    if (!f)
        return 0;
    char l[600];
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (!strncmp(l, "Name=", 5)) {
            if (!sx_fitsn(name, nn, "%s", l + 5))
                *name = 0;
        } else if (!strncmp(l, "Exec=", 5)) {
            if (!sx_fitsn(exec, en, "%s", l + 5))   /* a cut command is another one */
                *exec = 0;
        }
        else if (ours && !strcmp(l, MARK))
            *ours = 1;
    }
    fclose(f);
    return *name != 0;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(((const DSvc *) a)->name, ((const DSvc *) b)->name);
}

/* the system's services: every data folder but your own (and what answers "Show in folder") */
static int scan(DSvc *out, int max)
{
    const char *dirs = getenv("XDG_DATA_DIRS");
    char list[2048];
    snprintf(list, sizeof list, "%s", dirs && *dirs ? dirs : "/usr/local/share:/usr/share");
    int n = 0;
    /* "Show in folder": yours (the one chosen for folders), or the session's own, come before the system's */
    const char *mine[2] = { getenv("XDG_RUNTIME_DIR"), getenv("XDG_DATA_HOME") }, *h = getenv("HOME");
    for (int k = 0; k < 2 && !n; k++) {
        char p[1400];
        if (mine[k] && *mine[k])
            snprintf(p, sizeof p, "%s/dbus-1/services/org.freedesktop.FileManager1.service", mine[k]);
        else
            snprintf(p, sizeof p, "%s/.local/share/dbus-1/services/org.freedesktop.FileManager1.service", k && h ? h : "/nowhere");
        DSvc s = { 0 };
        if (read_service(p, s.name, sizeof s.name, s.exec, sizeof s.exec, NULL) && !strcmp(s.name, "org.freedesktop.FileManager1"))
            out[n++] = s;
    }
    for (char *d = strtok(list, ":"); d; d = strtok(NULL, ":")) {
        char dir[1100];
        snprintf(dir, sizeof dir, "%s/dbus-1/services", d);
        DIR *dp = opendir(dir);
        if (!dp)
            continue;
        struct dirent *e;
        while ((e = readdir(dp)) && n < max) {
            size_t l = strlen(e->d_name);
            if (l < 9 || strcmp(e->d_name + l - 8, ".service"))
                continue;
            char p[1400];
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            DSvc s = { 0 };
            if (!read_service(p, s.name, sizeof s.name, s.exec, sizeof s.exec, NULL))
                continue;
            if (!dbus_validate_bus_name(s.name, NULL))  /* a Name= with "../" would put our block file elsewhere */
                continue;
            int dup = 0;                /* the first folder wins, as for the bus */
            for (int i = 0; i < n; i++)
                dup |= !strcmp(out[i].name, s.name);
            if (!dup)
                out[n++] = s;
        }
        closedir(dp);
    }
    qsort(out, (size_t) n, sizeof *out, by_name);
    return n;
}

/* one of slynx's own services, always allowed: its program (Exec's first word, not any word: the
 * security review's "Exec=/usr/bin/foo --x=/slynx" passed) is named slynx… (or millersx), and is
 * root's file that only root may change, as an installed program is */
static int is_slynx(const DSvc *s)
{
    char prog[300];
    const char *e = s->exec;
    while (*e == ' ' || *e == '\t')
        e++;
    size_t k = strcspn(e, " \t");
    if (k == 0 || k >= sizeof prog || *e != '/')
        return 0;
    memcpy(prog, e, k);
    prog[k] = 0;
    const char *b = strrchr(prog, '/') + 1;
    if (strncmp(b, "slynx", 5) && strcmp(b, "millersx"))
        return 0;
    struct stat st;
    return stat(prog, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 022);
}

/* your file: state per name; -1 not in it */
static int file_state(char (*names)[160], int *states, int max)
{
    char p[1100];
    conf_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return -1;
    int n = 0;
    char l[300], w[16], name[160];
    Switch = -1;
    while (fgets(l, sizeof l, f) && n < max) {
        if (sscanf(l, "%15s %159s", w, name) != 2 || w[0] == '#')
            continue;
        if (!strcmp(w, "guard")) {
            Switch = !strcmp(name, "on");
            continue;
        }
        int st = !strcmp(w, "allow") ? G_ALLOW : !strcmp(w, "block") ? G_BLOCK : !strcmp(w, "new") ? G_NEW : -1;
        if (st < 0)
            continue;
        snprintf(names[n], 160, "%s", name);
        states[n++] = st;
    }
    fclose(f);
    return n;
}

static void mark_running(DSvc *s, int n)
{
    DBusConnection *c = dbus_bus_get(DBUS_BUS_SESSION, NULL);
    if (!c)
        return;
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "ListNames");
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 3000, NULL);
    dbus_message_unref(m);
    if (!r)
        return;
    char **names = NULL;
    int k = 0;
    if (dbus_message_get_args(r, NULL, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &names, &k, DBUS_TYPE_INVALID)) {
        for (int i = 0; i < n; i++)
            for (int j = 0; j < k; j++)
                if (!strcmp(s[i].name, names[j]))
                    s[i].running = 1;
        dbus_free_string_array(names);
    }
    dbus_message_unref(r);
}

/* switched on? No file: off (a new user); a file without the line: from before the switch, on */
int guard_enabled(void)
{
    char p[1100];
    conf_path(p, sizeof p);
    if (access(p, F_OK) != 0)
        return 0;
    static char names[GUARD_MAX * 2][160];
    static int states[GUARD_MAX * 2];
    file_state(names, states, GUARD_MAX * 2);
    return Switch != 0;
}

/* every block file of ours away (slynx's folder and the first version's); yours stay */
static void strip_ours(void)
{
    char dir[1100];
    for (int k = 0; k < 2; k++) {
        if (k)
            old_dir(dir, sizeof dir);
        else
            own_dir(dir, sizeof dir);
        DIR *dp = opendir(dir);
        if (!dp)
            continue;
        struct dirent *e;
        while ((e = readdir(dp))) {
            char f[1400], nm[160], ex[300];
            int ours = 0;
            snprintf(f, sizeof f, "%s/%s", dir, e->d_name);
            if (read_service(f, nm, sizeof nm, ex, sizeof ex, &ours) && ours)
                unlink(f);
        }
        closedir(dp);
    }
}

int guard_list(DSvc *out, int max)
{
    int n = scan(out, max);
    static char names[GUARD_MAX * 2][160];
    static int states[GUARD_MAX * 2];
    int nf = file_state(names, states, GUARD_MAX * 2);
    char dir[1100];
    own_dir(dir, sizeof dir);
    for (int i = 0; i < n; i++) {
        out[i].state = G_ALLOW;
        for (int j = 0; j < nf; j++)
            if (!strcmp(names[j], out[i].name))
                out[i].state = states[j];
        /* an override of your own (not ours) decides, not us */
        char p[1400], nm[160], ex[300];
        int ours;
        snprintf(p, sizeof p, "%s/%s.service", dir, out[i].name);
        if (read_service(p, nm, sizeof nm, ex, sizeof ex, &ours) && !ours)
            out[i].theirs = 1;
    }
    mark_running(out, n);
    return n;
}

static void reload_bus(void)
{
    DBusConnection *c = dbus_bus_get(DBUS_BUS_SESSION, NULL);
    if (!c)
        return;
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "ReloadConfig");
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 3000, NULL);
    dbus_message_unref(m);
    if (r)
        dbus_message_unref(r);
}

/* the overrides as the states say; our own files only */
static void sync_overrides(DSvc *s, int n)
{
    char dir[1100];
    own_dir(dir, sizeof dir);
    for (int i = 0; i < n; i++) {
        if (s[i].theirs)
            continue;
        char p[1400], nm[160], ex[300];
        int ours = 0;
        snprintf(p, sizeof p, "%s/%s.service", dir, s[i].name);
        int there = read_service(p, nm, sizeof nm, ex, sizeof ex, &ours);
        if (there && !ours)
            continue;
        if (s[i].state == G_ALLOW) {
            if (there)
                unlink(p);
        } else if (!there) {
            sx_mkdirs(dir, 0755);
            FILE *f = fopen(p, "w");
            if (f) {
                fprintf(f, "%s\n[D-BUS Service]\nName=%s\nExec=/bin/false\n", MARK, s[i].name);
                fclose(f);
            }
        }
    }
}

static int write_file(DSvc *s, int n, int on)
{
    char p[1100], tmp[1200];
    conf_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s", p);
    *strrchr(tmp, '/') = 0;
    sx_mkdirs(tmp, 0755);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# What may be started on demand over D-Bus: allow, block, or new (came since the last\n"
               "# login, blocked until you decide). slynxsys → System → Startup → On demand.\n"
               "guard %s\n", on ? "on" : "off");
    for (int i = 0; i < n; i++)
        fprintf(f, "%s %s\n", s[i].state == G_ALLOW ? "allow" : s[i].state == G_BLOCK ? "block" : "new", s[i].name);
    return fclose(f) == 0 && rename(tmp, p) == 0;
}

/* a blocked one that runs: ended, if it's yours */
static int end_owner(const char *name)
{
    DBusConnection *c = dbus_bus_get(DBUS_BUS_SESSION, NULL);
    if (!c)
        return 0;
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "GetConnectionUnixProcessID");
    dbus_message_append_args(m, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 3000, NULL);
    dbus_message_unref(m);
    if (!r)
        return 0;
    dbus_uint32_t pid = 0;
    dbus_message_get_args(r, NULL, DBUS_TYPE_UINT32, &pid, DBUS_TYPE_INVALID);
    dbus_message_unref(r);
    char p[64];
    struct stat st;
    snprintf(p, sizeof p, "/proc/%u", pid);
    if (pid <= 1 || (pid_t) pid == getpid() || stat(p, &st) != 0 || st.st_uid != getuid())
        return 0;
    return kill((pid_t) pid, SIGTERM) == 0;
}

int guard_save(DSvc *s, int n, int *ended)
{
    *ended = 0;
    static DSvc before[GUARD_MAX];
    int nb = guard_list(before, GUARD_MAX);
    for (int i = 0; i < n; i++)
        if (is_slynx(&s[i]))
            s[i].state = G_ALLOW;
    int on = guard_enabled();
    int ok = write_file(s, n, on);
    if (!on)
        return ok;                      /* off: the choices kept, nothing blocked */
    sync_overrides(s, n);
    reload_bus();
    for (int i = 0; i < n; i++) {
        if (s[i].state == G_ALLOW || !s[i].running)
            continue;
        for (int j = 0; j < nb; j++)
            if (!strcmp(before[j].name, s[i].name) && before[j].state == G_ALLOW)
                *ended += end_owner(s[i].name);
    }
    return ok;
}

int guard_login(void)
{
    if (!guard_enabled()) {
        strip_ours();
        reload_bus();
        return 0;
    }
    static DSvc s[GUARD_MAX];
    char p[1100];
    conf_path(p, sizeof p);
    int first = access(p, F_OK) != 0;
    int n = scan(s, GUARD_MAX);
    static char names[GUARD_MAX * 2][160];
    static int states[GUARD_MAX * 2];
    int nf = first ? 0 : file_state(names, states, GUARD_MAX * 2);
    int fresh = 0;
    for (int i = 0; i < n; i++) {
        int st = -1;
        for (int j = 0; j < nf; j++)
            if (!strcmp(names[j], s[i].name))
                st = states[j];
        if (st < 0) {
            st = first || is_slynx(&s[i]) ? G_ALLOW : G_NEW;
            fresh += st == G_NEW;
        }
        s[i].state = st;
    }
    /* the first version's blocks, in the folder every session reads: away (they're made again
     * below, in slynx's own folder) */
    char dir[1100];
    old_dir(dir, sizeof dir);
    DIR *dp = opendir(dir);
    if (dp) {
        struct dirent *e;
        while ((e = readdir(dp))) {
            char f[1400], nm[160], ex[300];
            int ours = 0;
            snprintf(f, sizeof f, "%s/%s", dir, e->d_name);
            if (read_service(f, nm, sizeof nm, ex, sizeof ex, &ours) && ours)
                unlink(f);
        }
        closedir(dp);
    }
    /* our overrides left for services that are gone: away with them */
    own_dir(dir, sizeof dir);
    dp = opendir(dir);
    if (dp) {
        struct dirent *e;
        while ((e = readdir(dp))) {
            char f[1400], nm[160], ex[300];
            int ours = 0, known = 0;
            snprintf(f, sizeof f, "%s/%s", dir, e->d_name);
            if (!read_service(f, nm, sizeof nm, ex, sizeof ex, &ours) || !ours)
                continue;
            for (int i = 0; i < n; i++)
                known |= !strcmp(s[i].name, nm);
            if (!known)
                unlink(f);
        }
        closedir(dp);
    }
    /* your own overrides stay as they are */
    for (int i = 0; i < n; i++) {
        char f[1400], nm[160], ex[300];
        int ours;
        if (!sx_fits(f, "%s/%s.service", dir, s[i].name))
            continue;
        if (read_service(f, nm, sizeof nm, ex, sizeof ex, &ours) && !ours)
            s[i].theirs = 1;
    }
    write_file(s, n, 1);
    sync_overrides(s, n);
    reload_bus();
    return fresh;
}

/* on or off (slynxsys → Startup → On demand). On: what's there now as the file says, unknown ones
 * allowed, so only what comes later is new; off: the choices kept, every block file of ours gone */
int guard_switch(int on)
{
    static DSvc s[GUARD_MAX];
    int n = guard_list(s, GUARD_MAX);
    int ok = write_file(s, n, on);
    if (on)
        sync_overrides(s, n);
    else
        strip_ours();
    reload_bus();
    return ok;
}
