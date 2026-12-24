/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper disk-…: what slynxdisk needs root for, and only for USB sticks and SD cards.
 *
 *   disk-write IMAGE DEVICE            the image (an ISO, a .img) onto the stick, then read back and
 *                                      compared, byte for byte
 *   disk-format DEVICE FS NAME UID GID
 *                                                  a new partition table (MBR, as every computer and
 *                                                  camera reads), one partition over all of it, and a
 *                                                  file system: fat32, exfat, ext4 (its top folder
 *                                                  then belongs to UID:GID), ntfs
 *
 * Run through pkexec (data/polkit/org.slynx.root.policy, org.slynx.root.disk: the administrator's
 * password, kept a few minutes). It refuses every disk that isn't a USB stick or an SD card: only /dev/sdX on USB (or
 * marked removable) and /dev/mmcblkN that is an SD card (not a laptop's built-in eMMC); never one
 * that holds /, /boot, /home, /usr, /var or swap. Its other partitions are unmounted first.
 *
 * It tells slynxdisk how far it is on stdout, a line each: "phase:writing", "t:BYTES" (how much),
 * "p:BYTES" (done), "done", "error:WHY". A "c" or the end of stdin (slynxdisk closed) cancels.
 *
 * SLYNXDISK_TEST=1 (not as root, and pkexec doesn't pass it on): DEVICE may be a plain file, for
 * trying it out without a stick. */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <fcntl.h>
#include <limits.h>
#include <parted/parted.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>                  /* BLKGETSIZE64, BLKFLSBUF too (not linux/fs.h: on glibc 2.33 the two clash) */
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "roothelper.h"
#include "../disk/stick.h"

#define CHUNK (4 << 20)
static int TEST;

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

static int fail(const char *fmt, ...)
{
    char m[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    say("error:%s", m);
    return 1;
}

/* slynxdisk said cancel (a "c"), or went away (stdin ends) */
static int cancelled(void)
{
    struct pollfd p = { 0, POLLIN, 0 };
    if (poll(&p, 1, 0) <= 0)
        return 0;
    char c;
    ssize_t k = read(0, &c, 1);
    return k <= 0 || c == 'c';
}

/* ---- is it a stick (or an SD card), and free? ---- */
static int stick_name(const char *dev, char *name, size_t n)
{
    if (strncmp(dev, "/dev/", 5))
        return 0;
    const char *b = dev + 5;
    int sd = !strncmp(b, "sd", 2) && b[2] && islower((unsigned char) b[2]);
    for (const char *p = b + 2; sd && *p; p++)
        sd = islower((unsigned char) *p);       /* sdb, not sdb1: the whole stick */
    int mmc = !strncmp(b, "mmcblk", 6) && isdigit((unsigned char) b[6]);
    for (const char *p = b + 6; mmc && *p; p++)
        mmc = isdigit((unsigned char) *p);      /* mmcblk0, not mmcblk0p1 */
    if (!sd && !mmc)
        return 0;
    snprintf(name, n, "%s", b);
    return 1;
}

/* /proc writes a space as \040 (and tab, newline, \ alike): the bytes they stand for, in place */
static void unescape(char *s)
{
    char *o = s;
    for (const char *p = s; *p; p++) {
        if (p[0] == '\\' && p[1] >= '0' && p[1] <= '3' && p[2] >= '0' && p[2] <= '7' && p[3] >= '0' && p[3] <= '7') {
            *o++ = (char) ((p[1] - '0') * 64 + (p[2] - '0') * 8 + (p[3] - '0'));
            p += 3;
        } else {
            *o++ = *p;
        }
    }
    *o = 0;
}

static int open_failed(void)
{
    if (errno == EBUSY)                         /* LUKS, LVM: not mounted itself, but open */
        return fail("The stick is still in use (an encrypted or LVM drive?): close it first.");
    return fail("The stick can't be opened: %s.", strerror(errno));
}

/* none of its partitions holds the system; the others unmounted; 0 when it's free */
static int free_it(const char *name)
{
    static const char *const SYSTEM[] = { "/", "/boot", "/boot/efi", "/efi", "/home", "/usr", "/var", NULL };
    char dev[64], line[1024];
    snprintf(dev, sizeof dev, "/dev/%s", name);
    size_t dl = strlen(dev);
    FILE *f = fopen("/proc/swaps", "r");
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, dev, dl)) {
            fclose(f);
            return fail("A part of it is swap: not touched.");
        }
    if (f)
        fclose(f);
    char mnts[32][PATH_MAX];
    int n = 0;
    f = fopen("/proc/self/mounts", "r");
    while (f && fgets(line, sizeof line, f)) {
        char src[PATH_MAX], mnt[PATH_MAX];
        if (sscanf(line, "%4095s %4095s", src, mnt) != 2 || strncmp(src, dev, dl))
            continue;
        unescape(mnt);
        for (int i = 0; SYSTEM[i]; i++)
            if (!strcmp(mnt, SYSTEM[i])) {
                fclose(f);
                return fail("It holds %s: never touched.", mnt);
            }
        if (n < 32)
            snprintf(mnts[n++], sizeof mnts[0], "%s", mnt);
    }
    if (f)
        fclose(f);
    for (int i = n - 1; i >= 0; i--)            /* the deepest first */
        if (umount2(mnts[i], 0) != 0)
            return fail("%s can't be unmounted (something still uses it: close it first).", mnts[i]);
    return 0;
}

static int check_target(const char *dev)
{
    if (TEST) {                                 /* trying it out: a plain file */
        struct stat st;
        if (stat(dev, &st) != 0 || !S_ISREG(st.st_mode))
            return fail("Test: %s isn't a plain file.", dev);
        return 0;
    }
    char name[64];
    if (!stick_name(dev, name, sizeof name))
        return fail("%s isn't a whole USB stick or SD card.", dev);
    if (!is_stick(name))
        return fail("%s isn't a USB stick or SD card: never touched.", dev);
    return free_it(name);
}

static long long size_of(int fd)
{
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
        return st.st_size;
    unsigned long long b = 0;
    return ioctl(fd, BLKGETSIZE64, &b) == 0 ? (long long) b : -1;
}

/* ---- write and check ---- */
/* the image opened as the one who asked (pkexec's PKEXEC_UID, with that user's groups), not as
 * root: else anything in that session could, while the password is still remembered, copy a file
 * only root may read (/etc/shadow, a whole disk) onto a stick. Back to root after. Run by root
 * itself (no PKEXEC_UID): as root */
static int open_as_caller(const char *path)
{
    const char *u = getenv("PKEXEC_UID");
    if (TEST || geteuid() != 0 || !u || !*u || strspn(u, "0123456789") != strlen(u) || strlen(u) > 9)
        return open(path, O_RDONLY | O_CLOEXEC);
    uid_t uid = (uid_t) atol(u);
    struct passwd *pw = getpwuid(uid);
    if (!pw) {
        errno = EPERM;
        return -1;
    }
    gid_t mine[NGROUPS_MAX];
    int n_mine = getgroups(NGROUPS_MAX, mine);
    gid_t theirs[NGROUPS_MAX];
    int n = NGROUPS_MAX;
    if (n_mine < 0 || getgrouplist(pw->pw_name, pw->pw_gid, theirs, &n) < 0 || setgroups((size_t) n, theirs) != 0 ||
        setegid(pw->pw_gid) != 0 || seteuid(uid) != 0) {
        errno = EPERM;
        return -1;                      /* nothing opened as root by accident */
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    int e = errno;
    if (seteuid(0) != 0 || setegid(0) != 0 || setgroups((size_t) n_mine, mine) != 0)
        _exit(1);                       /* can't be root again: stop here, half a person is worse */
    errno = e;
    return fd;
}

/* 0: all of it is on the stick, read back and the same */
static int copy_image(int in, int out, long long total, char *buf, char *back)
{
    say("phase:writing");
    say("t:%lld", total);
    long long done = 0, since_sync = 0;
    while (done < total) {
        if (cancelled())
            return fail("Cancelled: the stick is only partly written now.");
        ssize_t k = read(in, buf, CHUNK);
        if (k <= 0)
            return fail("The image can't be read: %s.", k < 0 ? strerror(errno) : "it ended early");
        for (ssize_t off = 0; off < k;) {
            ssize_t w = write(out, buf + off, (size_t) (k - off));
            if (w <= 0)
                return fail("Writing stopped: %s.", strerror(errno));
            off += w;
        }
        done += k;
        since_sync += k;
        if (since_sync >= (64 << 20)) {         /* what the bar says has really reached the stick */
            fdatasync(out);
            since_sync = 0;
        }
        say("p:%lld", done);
    }
    if (fsync(out) != 0)
        return fail("The stick didn't take it all: %s.", strerror(errno));
    /* read back what's really on it, not the kernel's copy, and compare */
    if (!TEST)
        ioctl(out, BLKFLSBUF, 0);
    posix_fadvise(out, 0, 0, POSIX_FADV_DONTNEED);
    lseek(in, 0, SEEK_SET);
    lseek(out, 0, SEEK_SET);
    say("phase:checking");
    say("t:%lld", total);
    done = 0;
    while (done < total) {
        if (cancelled())
            return fail("Cancelled while checking (the writing itself was finished).");
        long long want = total - done < CHUNK ? total - done : CHUNK;
        ssize_t a = read(in, buf, (size_t) want), b = 0;
        while (b < a) {
            ssize_t k = read(out, back + b, (size_t) (a - b));
            if (k <= 0)
                return fail("The stick can't be read back: %s.", k < 0 ? strerror(errno) : "it ended early");
            b += k;
        }
        if (a <= 0 || memcmp(buf, back, (size_t) a))
            return fail("The check found a difference near %lld MB: the stick may be faulty.", done / 1000000);
        done += a;
        say("p:%lld", done);
    }
    return 0;
}

static int write_image(const char *img, const char *dev)
{
    if (check_target(dev))
        return 1;
    int in = open_as_caller(img), out = -1, bad = 1;
    char *buf = NULL, *back = NULL;
    if (in < 0)
        return fail("The image can't be read: %s.", strerror(errno));
    out = open(dev, O_RDWR | O_CLOEXEC | (TEST ? 0 : O_EXCL));
    if (out < 0) {
        open_failed();
        goto end;
    }
    long long total = size_of(in), room = size_of(out);
    if (total <= 0) {
        fail("The image is empty.");
        goto end;
    }
    if (!TEST && total > room) {
        fail("The image (%lld MB) is bigger than the stick (%lld MB).", total / 1000000, room / 1000000);
        goto end;
    }
    buf = malloc(CHUNK), back = malloc(CHUNK);
    if (!buf || !back)
        fail("No memory.");
    else
        bad = copy_image(in, out, total, buf, back);
end:
    free(buf);
    free(back);
    if (out >= 0)
        close(out);
    close(in);
    if (!bad)
        say("done");
    return bad;
}

/* ---- format ---- */
static int run(char *const argv[])
{
    pid_t p = fork();
    if (p == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) {
            dup2(nul, 0);
            dup2(nul, 1);
        }
        setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    return p > 0 && waitpid(p, &st, 0) == p && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* the partition's node: sdb → sdb1, mmcblk0 → mmcblk0p1; waited for (udev makes it) */
static int part_node(const char *dev, char *out, size_t n)
{
    size_t l = strlen(dev);
    snprintf(out, n, "%s%s1", dev, isdigit((unsigned char) dev[l - 1]) ? "p" : "");
    for (int i = 0; i < 100; i++) {
        if (access(out, F_OK) == 0)
            return 1;
        usleep(100000);
    }
    return 0;
}

static int format(const char *dev, const char *fs, const char *label, const char *uid, const char *gid)
{
    int fat = !strcmp(fs, "fat32"), ex = !strcmp(fs, "exfat"), ext = !strcmp(fs, "ext4"), nt = !strcmp(fs, "ntfs");
    if (!fat && !ex && !ext && !nt)
        return fail("Unknown file system %s.", fs);
    for (const char *p = label; *p; p++)
        if ((unsigned char) *p < ' ' || *p == '/' || *p == '"' || *p == '\\')
            return fail("The name may not hold that character.");
    if (strspn(uid, "0123456789") != strlen(uid) || strspn(gid, "0123456789") != strlen(gid) || !*uid || !*gid)
        return fail("A user number is needed.");
    if (check_target(dev))
        return 1;
    say("phase:partitioning");
    /* the old tables away (MBR and GPT at the start, GPT's copy at the end) */
    int fd = open(dev, O_RDWR | O_CLOEXEC | (TEST ? 0 : O_EXCL));
    if (fd < 0)
        return open_failed();
    long long size = size_of(fd);
    char *zero = calloc(1, 1 << 20);
    if (pwrite(fd, zero, 1 << 20, 0) < 0 || (size > (2 << 20) && pwrite(fd, zero, 1 << 20, size - (1 << 20)) < 0)) {
        free(zero);
        close(fd);
        return fail("The stick can't be written: %s.", strerror(errno));
    }
    free(zero);
    fsync(fd);
    close(fd);
    /* MBR, one partition from 1 MiB to the end (libparted: what GParted uses) */
    PedDevice *pd = ped_device_get(dev);
    if (!pd)
        return fail("libparted can't open it.");
    PedDisk *disk = ped_disk_new_fresh(pd, ped_disk_type_get("msdos"));
    const PedFileSystemType *ft = ped_file_system_type_get(fat ? "fat32" : ext ? "ext4" : "ntfs");
    PedSector start = (1 << 20) / pd->sector_size, end = pd->length - 1;
    PedPartition *part = disk ? ped_partition_new(disk, PED_PARTITION_NORMAL, ft, start, end) : NULL;
    PedConstraint *con = ped_device_get_optimal_aligned_constraint(pd);
    if (!part || !con || !ped_disk_add_partition(disk, part, con))
        return fail("The partition table couldn't be made.");
    if (fat && ped_partition_is_flag_available(part, PED_PARTITION_LBA))
        ped_partition_set_flag(part, PED_PARTITION_LBA, 1);
    PedSector pstart = part->geom.start;
    int ok = ped_disk_commit_to_dev(disk);
    if (!TEST)
        ok = ok && ped_disk_commit_to_os(disk);
    ped_constraint_destroy(con);
    ped_disk_destroy(disk);
    long long sector = pd->sector_size;
    ped_device_destroy(pd);
    if (!ok)
        return fail("The partition table couldn't be written.");
    say("phase:formatting");
    char node[PATH_MAX], off[64], owner[64];
    if (TEST) {                                 /* trying it out: the file, from the partition's start */
        snprintf(node, sizeof node, "%s", dev);
        snprintf(off, sizeof off, "--offset=%lld", (long long) pstart);
        (void) sector;
    } else if (!part_node(dev, node, sizeof node)) {
        return fail("The new partition didn't appear.");
    }
    char lab[64];
    snprintf(lab, sizeof lab, "%s", *label ? label : "STICK");
    int r;
    if (fat) {
        for (char *p = lab; *p; p++)            /* FAT names: capitals, 11 at most */
            *p = (char) toupper((unsigned char) *p);
        lab[11] = 0;
        if (TEST) {
            char *a[] = { "mkfs.vfat", "-F", "32", "-n", lab, off, node, NULL };
            r = run(a);
        } else {
            char *a[] = { "mkfs.vfat", "-F", "32", "-n", lab, node, NULL };
            r = run(a);
        }
    } else if (TEST) {
        say("test: %s would be made here (only FAT is tried on a file)", fs);
        r = 0;
    } else if (ex) {
        lab[15] = 0;
        char *a[] = { "mkfs.exfat", "-L", lab, node, NULL };
        r = run(a);
    } else if (ext) {
        lab[16] = 0;
        snprintf(owner, sizeof owner, "root_owner=%s:%s", uid, gid);   /* yours to write to */
        char *a[] = { "mkfs.ext4", "-F", "-L", lab, "-E", owner, node, NULL };
        r = run(a);
    } else {
        lab[32] = 0;
        char *a[] = { "mkfs.ntfs", "-f", "-L", lab, node, NULL };
        r = run(a);
    }
    if (r == 127)
        return fail("mkfs for %s isn't installed.", fs);
    if (r != 0)
        return fail("Making the file system went wrong (mkfs said %d).", r);
    sync();
    say("done");
    return 0;
}

int disk(int argc, char **argv)
{
    TEST = getenv("SLYNXDISK_TEST") && geteuid() != 0;
    ped_exception_fetch_all();                  /* libparted asks nothing (no terminal here) */
    if (argc == 4 && !strcmp(argv[1], "disk-write"))
        return write_image(argv[2], argv[3]);
    if (argc == 7 && !strcmp(argv[1], "disk-format"))
        return format(argv[2], argv[3], argv[4], argv[5], argv[6]);
    fprintf(stderr, "use: slynx-roothelper disk-write IMAGE DEVICE\n"
                    "     slynx-roothelper disk-format DEVICE fat32|exfat|ext4|ntfs NAME UID GID\n");
    return 2;
}
