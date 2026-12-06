/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Computer column (the / button, Alt+/), as millerX has it: every disk with its free space and a
 * fill bar, USB sticks and cards (one click mounts them, right click → Safely remove), network
 * shares. A disk opens to the right like any folder.
 *
 * What's mounted: /proc/self/mounts (real disks and network shares; not boot partitions, images,
 * pseudo file systems). Sticks, cards, discs and what isn't mounted yet: udisks2 (udisks.c, its own
 * signals keep it current), which also mounts, unlocks, unmounts and switches off. Without udisks2:
 * lsblk for names and what could be mounted, udisksctl for mounting and removing, as before. Free
 * space: statvfs, but never on a network share (a dead one would hang us). */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <mntent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    char path[128], label[128], fstype[32], rm, hotplug, type[16], mount[512], parent[128];
} Blk;

/* lsblk's KEY="value" pairs, one device a line */
static int blk_list(Blk **out)
{
    *out = NULL;
    char *argv[] = { "lsblk", "-P", "-n", "-o", "PATH,LABEL,MOUNTPOINT,FSTYPE,RM,HOTPLUG,TYPE,PKNAME", NULL }, *said = NULL;
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, &said) != 0) {
        sx_run_free(said);
        return 0;
    }
    int n = 0;
    char line[2048];
    for (const char *pos = said; sx_next_line(&pos, line, sizeof line);) {
        Blk b = { 0 };
        for (char *p = line; (p = strchr(p, '=')) && p[1] == '"';) {
            char *k = p;
            while (k > line && k[-1] != ' ')
                k--;
            char key[16];
            snprintf(key, sizeof key, "%.*s", (int) (p - k), k);
            char *v = p + 2, *e = strchr(v, '"');
            if (!e)
                break;
            *e = 0;
            if (!strcmp(key, "PATH"))
                snprintf(b.path, sizeof b.path, "%s", v);
            else if (!strcmp(key, "LABEL"))
                snprintf(b.label, sizeof b.label, "%s", v);
            else if (!strcmp(key, "MOUNTPOINT"))
                snprintf(b.mount, sizeof b.mount, "%s", v);
            else if (!strcmp(key, "FSTYPE"))
                snprintf(b.fstype, sizeof b.fstype, "%s", v);
            else if (!strcmp(key, "RM"))
                b.rm = v[0] == '1';
            else if (!strcmp(key, "HOTPLUG"))
                b.hotplug = v[0] == '1';
            else if (!strcmp(key, "TYPE"))
                snprintf(b.type, sizeof b.type, "%s", v);
            else if (!strcmp(key, "PKNAME") && *v)
                snprintf(b.parent, sizeof b.parent, "/dev/%s", v);
            p = e + 1;
        }
        if (!*b.path)
            continue;
        *out = realloc(*out, sizeof **out * (size_t) (n + 1));
        (*out)[n++] = b;
    }
    sx_run_free(said);
    return n;
}

/* a real disk or a network share; not boot partitions, images, pseudo file systems (millerX's rule) */
static int disk_mount(const struct mntent *e, int *net)
{
    static const char *const NET[] = { "nfs", "nfs4", "cifs", "smb3", "smbfs", "fuse.sshfs", "fuse.rclone", NULL };
    *net = 0;
    for (int i = 0; NET[i]; i++)
        if (!strcmp(e->mnt_type, NET[i]))
            *net = 1;
    if (!*net && strncmp(e->mnt_fsname, "/dev/", 5))
        return 0;
    if (!strncmp(e->mnt_fsname, "/dev/loop", 9) || !strcmp(e->mnt_type, "swap") || !strcmp(e->mnt_type, "squashfs"))
        return 0;
    static const char *const HIDE[] = { "/boot", "/boot/efi", "/efi", "/recovery", NULL };
    for (int i = 0; HIDE[i]; i++)
        if (!strcmp(e->mnt_dir, HIDE[i]))
            return 0;
    static const char *const UNDER[] = { "/proc/", "/sys/", "/dev/", "/snap/", "/var/lib/", NULL };
    for (int i = 0; UNDER[i]; i++)
        if (!strncmp(e->mnt_dir, UNDER[i], strlen(UNDER[i])))
            return 0;
    return 1;
}

static void add(Disk **v, int *n, const Disk *d)
{
    *v = realloc(*v, sizeof **v * (size_t) (*n + 1));
    (*v)[(*n)++] = *d;
}

int computer_list(Disk **out)
{
    *out = NULL;
    int n = 0;
    UdRow *u = NULL;
    int nu = ud_rows(&u);
    Blk *b = NULL;
    int nb = ud_ready() ? 0 : blk_list(&b);
    FILE *f = setmntent("/proc/self/mounts", "r");
    struct mntent *e;
    while (f && (e = getmntent(f))) {
        int net;
        if (!disk_mount(e, &net))
            continue;
        int seen = 0;
        for (int i = 0; i < n; i++)
            seen |= !strcmp((*out)[i].path, e->mnt_dir);
        if (seen)
            continue;
        Disk d = { 0 };
        snprintf(d.path, sizeof d.path, "%s", e->mnt_dir);
        snprintf(d.dev, sizeof d.dev, "%s", e->mnt_fsname);
        d.kind = net ? DISK_NET : DISK_FIXED;
        const char *base = strrchr(e->mnt_dir, '/');
        snprintf(d.label, sizeof d.label, "%s", !strcmp(e->mnt_dir, "/") ? _("File System") : base ? base + 1 : e->mnt_dir);
        if (net && base && !strncmp(base + 1, "rsh:", 4) && strstr(e->mnt_dir, "/slynx/net/"))
            snprintf(d.label, sizeof d.label, "%.100s (rsh)", base + 5);   /* never taken for ssh */
        if (net && base && !strncmp(base + 1, "smb:", 4) && strstr(e->mnt_dir, "/slynx/net/")) {
            const char *rest = base + 5, *last = strrchr(rest, ':');   /* smb:nas:music → nas/music */
            if (last)
                snprintf(d.label, sizeof d.label, "%.*s/%s", (int) (last - rest), rest, last + 1);
        }

        for (int i = 0; i < nb; i++)
            if (!strcmp(b[i].path, e->mnt_fsname)) {
                if (*b[i].label && strcmp(e->mnt_dir, "/"))
                    snprintf(d.label, sizeof d.label, "%s", b[i].label);
                if (b[i].rm || b[i].hotplug) {
                    d.kind = DISK_REMOVABLE;
                    d.safe_remove = 1;
                }
                snprintf(d.parent, sizeof d.parent, "%s", b[i].parent);
            }
        for (int i = 0; i < nu; i++)        /* udisks2's: by where it is mounted */
            if (u[i].state == UD_MOUNTED && !strcmp(u[i].mount, e->mnt_dir)) {
                snprintf(d.label, sizeof d.label, "%s", u[i].name);
                snprintf(d.dev, sizeof d.dev, "%s", u[i].dev);
                snprintf(d.obj, sizeof d.obj, "%s", u[i].obj);
                if (!u[i].system)
                    d.kind = DISK_REMOVABLE;
                d.safe_remove = u[i].removable;
            }
        struct statvfs vf;
        if (!net && statvfs(e->mnt_dir, &vf) == 0) {
            d.total = (long long) vf.f_blocks * (long long) vf.f_frsize;
            d.avail = (long long) vf.f_bavail * (long long) vf.f_frsize;
        }
        add(out, &n, &d);
    }
    if (f)
        endmntent(f);
    /* sticks and cards not mounted yet: one click mounts them */
    for (int i = 0; i < nb; i++) {
        if (!(b[i].rm || b[i].hotplug) || !*b[i].fstype || *b[i].mount || !strcmp(b[i].fstype, "swap") ||
            !strcmp(b[i].fstype, "crypto_LUKS") || (strcmp(b[i].type, "part") && strcmp(b[i].type, "disk")))
            continue;
        Disk d = { 0 };
        snprintf(d.dev, sizeof d.dev, "%s", b[i].path);
        snprintf(d.path, sizeof d.path, "mount:%s", b[i].path);   /* a name of its own until mounted */
        const char *base = strrchr(b[i].path, '/');
        snprintf(d.label, sizeof d.label, "%s", *b[i].label ? b[i].label : base ? base + 1 : b[i].path);
        snprintf(d.parent, sizeof d.parent, "%s", b[i].parent);
        d.kind = DISK_UNMOUNTED;
        add(out, &n, &d);
    }
    /* udisks2's not mounted yet (sticks, cards, partitions, encrypted ones): one click mounts */
    for (int i = 0; i < nu; i++) {
        if (u[i].state == UD_MOUNTED)
            continue;
        Disk d = { 0 };
        snprintf(d.dev, sizeof d.dev, "%s", u[i].dev);
        snprintf(d.obj, sizeof d.obj, "%s", u[i].obj);
        snprintf(d.path, sizeof d.path, "mount:%s", u[i].dev);    /* a name of its own until mounted */
        snprintf(d.label, sizeof d.label, "%s", u[i].name);
        d.kind = u[i].state == UD_LOCKED ? DISK_LOCKED : DISK_UNMOUNTED;
        d.safe_remove = u[i].removable;
        add(out, &n, &d);
    }
    /* the servers from ~/.ssh/config that aren't connected now: a click connects */
    char names[64][128], where[64][256];
    int ns = sx_ssh_servers(names, where, 64);
    for (int i = 0; i < ns; i++) {
        if (sx_server_hidden(names[i], where[i]))     /* git hosts, and what you hid */
            continue;
        int on = 0;
        for (int k = 0; k < n; k++) {
            const char *b = strrchr((*out)[k].path, '/');
            on |= (*out)[k].kind == DISK_NET && b && !strcmp(b + 1, names[i]) && strstr((*out)[k].path, "/slynx/net/");
        }
        if (on)
            continue;
        Disk d = { 0 };
        snprintf(d.path, sizeof d.path, "sftp://%.127s/", names[i]);
        snprintf(d.label, sizeof d.label, "%.127s", names[i]);
        snprintf(d.dev, sizeof d.dev, "%.127s", where[i]);
        d.kind = DISK_SERVER;
        add(out, &n, &d);
    }
    free(u);
    free(b);
    return n;
}

/* what changed shows the next time we look: the mounts, the plugged-in devices */
unsigned long computer_signature(void)
{
    unsigned long h = 5381;
    FILE *f = fopen("/proc/self/mounts", "r");
    int c;
    while (f && (c = fgetc(f)) != EOF)
        h = h * 33 + (unsigned) c;
    if (f)
        fclose(f);
    FILE *p = fopen("/proc/partitions", "r");
    while (p && (c = fgetc(p)) != EOF)
        h = h * 33 + (unsigned) c;
    if (p)
        fclose(p);
    return h;
}

/* ---- udisksctl, in the background (sx_run_async) ---- */
typedef struct {
    int what;                       /* 0 mount, 1 safely remove */
    char dev[128], parent[128];
} Job;

/* the first line it said, without a full stop at the end */
static void first_line(const char *out, char *line, size_t n)
{
    snprintf(line, n, "%.*s", (int) strcspn(out, "\r\n"), out);
    size_t k = strlen(line);
    if (k && line[k - 1] == '.')
        line[k - 1] = 0;
}

static void job_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a;
    Job *j = d;
    char line[1024];
    first_line(out, line, sizeof line);
    if (j->what == 0) {                 /* "Mounted /dev/sdb1 at /run/media/user/STICK" */
        char *at = code == 0 ? strstr(line, " at ") : NULL;
        if (at) {
            computer_reload(at + 4);
        } else {
            files_message(*line ? line : _("It couldn't be mounted."));
            computer_reload(NULL);
        }
    } else if (code == 0) {             /* unmounted: the stick switched off too (when it can be) */
        char *argv[] = { "udisksctl", "power-off", "-b", j->parent, NULL };
        sx_run_async(files_window()->app, argv, NULL, NULL, SX_RUN_STDERR, NULL, NULL);
        files_message(_("It can be unplugged now."));
        computer_reload(NULL);
    } else {
        files_message(*line ? line : _("It couldn't be unmounted."));
        computer_reload(NULL);
    }
    free(j);
}

static void run(int what, const char *dev, const char *parent)
{
    if (!sx_in_path("udisksctl")) {
        files_message(_("This needs udisksctl (UDisks), which isn't installed."));
        return;
    }
    Job *j = calloc(1, sizeof *j);
    if (!j)
        return;
    j->what = what;
    snprintf(j->dev, sizeof j->dev, "%s", dev);
    snprintf(j->parent, sizeof j->parent, "%s", parent && *parent ? parent : dev);
    char *argv[] = { "udisksctl", what == 0 ? "mount" : "unmount", "-b", j->dev, NULL };
    if (sx_run_async(files_window()->app, argv, NULL, NULL, SX_RUN_STDERR, job_done, j) < 0) {
        free(j);
        return;
    }
    files_message(what == 0 ? _("Mounting…") : _("Unmounting…"));
}

/* ---- through udisks2 ---- */
static void ud_mounted(const char *mount, const char *err, void *d)
{
    (void) d;
    if (err && *err) {
        files_message(err);
        computer_reload(NULL);
    } else if (!err && mount && *mount) {
        char m[1200];
        snprintf(m, sizeof m, _("Mounted at %s"), mount);
        files_message(m);
        computer_reload(mount);             /* it opens */
    } else {
        files_message("");                  /* the passphrase was cancelled */
    }
}

static void ud_unmounted(const char *mount, const char *err, void *d)
{
    (void) mount;
    int remove = (int) (intptr_t) d;
    if (err && *err)
        files_message(err);
    else
        files_message(remove ? _("It can be unplugged now.") : _("Unmounted."));
    computer_reload(NULL);
}

void computer_mount(const Disk *k)
{
    if (*k->obj && ud_ready()) {
        files_message(k->kind == DISK_LOCKED ? "" : _("Mounting…"));
        ud_mount(files_window(), k->obj, ud_mounted, NULL);
        return;
    }
    run(0, k->dev, NULL);
}

void computer_unmount(const Disk *k, int remove)
{
    if (*k->obj && ud_ready()) {
        /* unmounting writes out what is still in memory: on a slow stick that takes a while */
        files_message(_("Writing what is left and unmounting…"));
        ud_unmount(k->obj, remove, ud_unmounted, (void *) (intptr_t) remove);
        return;
    }
    run(1, k->dev, k->parent);
}
