/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What the machine is made of, and how it's doing, from the kernel alone (readable without root):
 *
 *   machine   /sys/class/dmi/id: sys_vendor, product_name, board_name, bios_version, bios_date
 *   system    /etc/os-release (or /etc/slackware-version), uname, /proc/uptime
 *   CPU       /proc/cpuinfo (model, threads, cores = distinct physical/core ids, MHz now),
 *             cpufreq's cpuinfo_max_freq (the fastest core's), the load from /proc/stat between two
 *             calls. ARM has no model name and no MHz there: the core's number (CPU implementer,
 *             CPU part) looked up in ARM_CORES, and cpufreq's scaling_cur_freq
 *   memory    /proc/meminfo: MemTotal, MemAvailable, SwapTotal, SwapFree
 *   disks     /sys/block (size, model, rotational), the mounted ones from /proc/mounts with statvfs
 *   sensors   every hwmon: temp*_input (with its label) and fan*_input */
#define _GNU_SOURCE
#include "sysinfo.h"
#include <dirent.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <pwd.h>
#include <time.h>
#include <unistd.h>

static void read_line(const char *path, char *out, size_t n)
{
    *out = 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    if (fgets(out, (int) n, f))
        out[strcspn(out, "\n")] = 0;
    fclose(f);
    size_t k = strlen(out);
    while (k && out[k - 1] == ' ')
        out[--k] = 0;
}

static long long read_ll(const char *path)
{
    char b[64];
    read_line(path, b, sizeof b);
    return *b ? atoll(b) : -1;
}

/* ---- ARM: the cores by number (the kernel's arch/arm64/include/asm/cputype.h) ---- */
static const struct { int imp; const char *name; } ARM_MAKERS[] = {
    { 0x41, "ARM" }, { 0x42, "Broadcom" }, { 0x43, "Cavium" }, { 0x46, "Fujitsu" }, { 0x48, "HiSilicon" },
    { 0x4e, "NVIDIA" }, { 0x50, "APM" }, { 0x51, "Qualcomm" }, { 0x61, "Apple" }, { 0x6d, "Microsoft" },
    { 0xc0, "Ampere" },
};
static const struct { int imp, part; const char *name; } ARM_CORES[] = {
    { 0x41, 0xd03, "Cortex-A53" }, { 0x41, 0xd04, "Cortex-A35" }, { 0x41, 0xd05, "Cortex-A55" },
    { 0x41, 0xd07, "Cortex-A57" }, { 0x41, 0xd08, "Cortex-A72" }, { 0x41, 0xd09, "Cortex-A73" },
    { 0x41, 0xd0a, "Cortex-A75" }, { 0x41, 0xd0b, "Cortex-A76" }, { 0x41, 0xd0c, "Neoverse N1" },
    { 0x41, 0xd0d, "Cortex-A77" }, { 0x41, 0xd40, "Neoverse V1" }, { 0x41, 0xd41, "Cortex-A78" },
    { 0x41, 0xd44, "Cortex-X1" }, { 0x41, 0xd46, "Cortex-A510" }, { 0x41, 0xd47, "Cortex-A710" },
    { 0x41, 0xd48, "Cortex-X2" }, { 0x41, 0xd49, "Neoverse N2" }, { 0x41, 0xd4b, "Cortex-A78C" },
    { 0x41, 0xd4c, "Cortex-X1C" }, { 0x41, 0xd4d, "Cortex-A715" }, { 0x41, 0xd4e, "Cortex-X3" },
    { 0x41, 0xd4f, "Neoverse V2" }, { 0x41, 0xd80, "Cortex-A520" }, { 0x41, 0xd81, "Cortex-A720" },
    { 0x41, 0xd82, "Cortex-X4" }, { 0x41, 0xd84, "Neoverse V3" }, { 0x41, 0xd85, "Cortex-X925" },
    { 0x41, 0xd87, "Cortex-A725" }, { 0x41, 0xd8e, "Neoverse N3" },
    { 0x51, 0x001, "Oryon" }, { 0xc0, 0xac3, "Ampere-1" }, { 0xc0, 0xac4, "Ampere-1A" },
};

typedef struct { int imp, part, count; long long max; } ArmKind;     /* max: kHz, 0: not told */

static long long cpufreq(int cpu, const char *what)
{
    char p[120];
    snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/%s", cpu, what);
    return read_ll(p);
}

static int by_speed(const void *a, const void *b)
{
    const ArmKind *x = a, *y = b;
    return x->max < y->max ? 1 : x->max > y->max ? -1 : y->part - x->part;
}

/* "4× Cortex-A76 + 4× Cortex-A55", the fastest first */
static void arm_name(ArmKind *k, int n, char *out, size_t size)
{
    qsort(k, (size_t) n, sizeof *k, by_speed);
    size_t len = 0;
    *out = 0;
    for (int i = 0; i < n && len < size; i++) {
        const char *core = NULL, *maker = NULL;
        for (size_t j = 0; j < sizeof ARM_CORES / sizeof ARM_CORES[0]; j++)
            if (ARM_CORES[j].imp == k[i].imp && ARM_CORES[j].part == k[i].part)
                core = ARM_CORES[j].name;
        for (size_t j = 0; j < sizeof ARM_MAKERS / sizeof ARM_MAKERS[0]; j++)
            if (ARM_MAKERS[j].imp == k[i].imp)
                maker = ARM_MAKERS[j].name;
        char num[64];
        if (!core) {                    /* not in the table: its numbers, so the line can be added */
            if (maker)
                snprintf(num, sizeof num, "%s 0x%03x", maker, (unsigned) k[i].part);
            else
                snprintf(num, sizeof num, "0x%02x 0x%03x", (unsigned) k[i].imp, (unsigned) k[i].part);
            core = num;
        }
        int w = snprintf(out + len, size - len, "%s%d× %s", i ? " + " : "", k[i].count, core);
        if (w < 0 || (size_t) w >= size - len)
            break;
        len += (size_t) w;
    }
}

void hw_read(HwInfo *h)
{
    static long long last_idle, last_total;
    memset(h, 0, sizeof *h);
    read_line("/sys/class/dmi/id/sys_vendor", h->vendor, sizeof h->vendor);
    read_line("/sys/class/dmi/id/product_name", h->product, sizeof h->product);
    read_line("/sys/class/dmi/id/board_name", h->board, sizeof h->board);
    read_line("/sys/class/dmi/id/bios_version", h->bios, sizeof h->bios);
    read_line("/sys/class/dmi/id/bios_date", h->bios_date, sizeof h->bios_date);
    /* the system's name */
    FILE *f = fopen("/etc/os-release", "r");
    char l[512];
    if (f) {
        while (fgets(l, sizeof l, f))
            if (!strncmp(l, "PRETTY_NAME=", 12)) {
                char *v = l + 12;
                v[strcspn(v, "\n")] = 0;
                if (*v == '"') {
                    v++;
                    v[strcspn(v, "\"")] = 0;
                }
                snprintf(h->os, sizeof h->os, "%.*s", (int) sizeof h->os - 1, v);   /* shown */
            }
        fclose(f);
    }
    if (!*h->os)
        read_line("/etc/slackware-version", h->os, sizeof h->os);
    struct utsname u;
    if (uname(&u) == 0)
        snprintf(h->kernel, sizeof h->kernel, "%.63s", u.release);
    double up = 0;
    f = fopen("/proc/uptime", "r");
    if (f) {
        if (fscanf(f, "%lf", &up) != 1)
            up = 0;
        fclose(f);
    }
    h->uptime = (long) up;
    /* CPU */
    f = fopen("/proc/cpuinfo", "r");
    int phys = -1;
    char seen[512][16];
    int n_seen = 0;
    double mhz_sum = 0;
    int mhz_n = 0;
    ArmKind arm[8];
    int n_arm = 0, cpu = -1, imp = -1;
    long long fastest = 0, now = 0;
    if (f) {
        while (fgets(l, sizeof l, f)) {
            char *c = strchr(l, ':');
            if (!c)
                continue;
            char *v = c + 1;
            while (*v == ' ')
                v++;
            v[strcspn(v, "\n")] = 0;
            if (!strncmp(l, "model name", 10) && !*h->cpu)
                snprintf(h->cpu, sizeof h->cpu, "%s", v);
            else if (!strncmp(l, "processor", 9)) {
                h->threads++;
                cpu = atoi(v);
                imp = -1;
                long long mx = cpufreq(cpu, "cpuinfo_max_freq");
                if (mx > fastest)
                    fastest = mx;
            } else if (!strncmp(l, "CPU implementer", 15))
                imp = (int) strtol(v, NULL, 0);
            else if (!strncmp(l, "CPU part", 8) && imp >= 0) {
                int part = (int) strtol(v, NULL, 0), k = 0;
                while (k < n_arm && (arm[k].imp != imp || arm[k].part != part))
                    k++;
                if (k == n_arm && n_arm < (int) (sizeof arm / sizeof arm[0]))
                    arm[n_arm++] = (ArmKind) { .imp = imp, .part = part };
                if (k < n_arm) {
                    long long mx = cpufreq(cpu, "cpuinfo_max_freq");
                    arm[k].count++;
                    if (mx > arm[k].max)
                        arm[k].max = mx;
                }
            }
            else if (!strncmp(l, "physical id", 11))
                phys = atoi(v);
            else if (!strncmp(l, "core id", 7) && n_seen < 512) {
                char key[16];
                snprintf(key, sizeof key, "%d:%d", phys, atoi(v));
                int dup = 0;
                for (int i = 0; i < n_seen; i++)
                    dup |= !strcmp(seen[i], key);
                if (!dup)
                    snprintf(seen[n_seen++], sizeof seen[0], "%s", key);
            } else if (!strncmp(l, "cpu MHz", 7)) {
                mhz_sum += atof(v);
                mhz_n++;
            }
        }
        fclose(f);
    }
    h->cores = n_seen ? n_seen : h->threads;
    if (!*h->cpu && n_arm)
        arm_name(arm, n_arm, h->cpu, sizeof h->cpu);
    for (int i = 0; !mhz_n && i <= cpu; i++) {      /* no "cpu MHz": the fastest core now */
        long long v = cpufreq(i, "scaling_cur_freq");
        if (v > now)
            now = v;
    }
    h->mhz_now = mhz_n ? (int) (mhz_sum / mhz_n) : (int) (now / 1000);
    h->mhz_max = (int) (fastest / 1000);
    /* load since the last call */
    h->load = -1;
    f = fopen("/proc/stat", "r");
    if (f) {
        long long us, ni, sy, id, io, irq, sirq, st;
        if (fscanf(f, "cpu %lld %lld %lld %lld %lld %lld %lld %lld", &us, &ni, &sy, &id, &io, &irq, &sirq, &st) == 8) {
            long long idle = id + io, total = us + ni + sy + id + io + irq + sirq + st;
            if (last_total && total > last_total)
                h->load = (int) (100 - 100 * (idle - last_idle) / (total - last_total));
            last_idle = idle;
            last_total = total;
        }
        fclose(f);
    }
    /* memory */
    f = fopen("/proc/meminfo", "r");
    if (f) {
        while (fgets(l, sizeof l, f)) {
            long long kb = 0;
            char k[32];
            if (sscanf(l, "%31[^:]: %lld", k, &kb) != 2)
                continue;
            if (!strcmp(k, "MemTotal"))
                h->mem_total = kb << 10;
            else if (!strcmp(k, "MemAvailable"))
                h->mem_avail = kb << 10;
            else if (!strcmp(k, "SwapTotal"))
                h->swap_total = kb << 10;
            else if (!strcmp(k, "SwapFree"))
                h->swap_free = kb << 10;
        }
        fclose(f);
    }
}

int hw_disks(HwDisk *d, int max)
{
    int n = 0;
    DIR *dir = opendir("/sys/block");
    if (!dir)
        return 0;
    struct dirent *e;
    while ((e = readdir(dir)) && n < max) {
        const char *b = e->d_name;
        if (b[0] == '.' || !strncmp(b, "loop", 4) || !strncmp(b, "ram", 3) || !strncmp(b, "zram", 4) ||
            !strncmp(b, "dm-", 3) || !strncmp(b, "sr", 2) || !strncmp(b, "mtdblock", 8) ||
            (!strncmp(b, "mmcblk", 6) && strstr(b, "boot")))    /* mtdblock, mmcblk0boot0: the board's flash */
            continue;
        char p[300];
        snprintf(p, sizeof p, "/sys/block/%s/size", b);
        long long sectors = read_ll(p);
        if (sectors <= 0)
            continue;
        HwDisk *x = &d[n++];
        memset(x, 0, sizeof *x);
        snprintf(x->name, sizeof x->name, "%.31s", b);
        x->size = sectors * 512;
        snprintf(p, sizeof p, "/sys/block/%s/device/model", b);
        read_line(p, x->model, sizeof x->model);
        snprintf(p, sizeof p, "/sys/block/%s/queue/rotational", b);
        x->ssd = read_ll(p) == 0;
    }
    closedir(dir);
    return n;
}

/* a name from /proc/mounts: a space is written \040 there */
void hw_mount_name(const char *in, char *out, size_t n)
{
    size_t k = 0;
    while (*in && k + 1 < n) {
        if (in[0] == '\\' && in[1] >= '0' && in[1] <= '3' && in[2] >= '0' && in[2] <= '7' && in[3] >= '0' && in[3] <= '7') {
            out[k++] = (char) ((in[1] - '0') * 64 + (in[2] - '0') * 8 + in[3] - '0');
            in += 4;
        } else {
            out[k++] = *in++;
        }
    }
    out[k] = 0;
}

int hw_mounts(HwMount *m, int max)
{
    int n = 0;
    FILE *f = fopen("/proc/mounts", "re");
    if (!f)
        return 0;
    char *line = NULL;
    size_t cap = 0;
    while (n < max && getline(&line, &cap, f) > 0) {
        char *save = NULL, *dev = strtok_r(line, " ", &save), *dir = strtok_r(NULL, " ", &save);
        char *type = strtok_r(NULL, " ", &save), *opts = strtok_r(NULL, " ", &save);
        if (!dev || !dir || !type || !opts)
            continue;
        /* real drives only; a ZFS pool has no /dev/ in front */
        if ((strncmp(dev, "/dev/", 5) && strcmp(type, "zfs")) || !strncmp(dev, "/dev/loop", 9))
            continue;
        HwMount x;
        memset(&x, 0, sizeof x);
        hw_mount_name(dev, x.dev, sizeof x.dev);
        hw_mount_name(dir, x.dir, sizeof x.dir);
        snprintf(x.type, sizeof x.type, "%s", type);
        int dup = 0;
        for (int i = 0; i < n; i++)
            dup |= !strcmp(m[i].dev, x.dev);  /* the same partition mounted twice: once */
        if (dup)
            continue;
        struct statvfs s;
        if (statvfs(x.dir, &s) != 0)
            continue;
        x.size = (long long) s.f_blocks * (long long) s.f_frsize;
        x.used = (long long) (s.f_blocks - s.f_bfree) * (long long) s.f_frsize;
        x.free = (long long) s.f_bavail * (long long) s.f_frsize;
        x.noatime = strstr(opts, "noatime") != NULL;
        m[n++] = x;
    }
    free(line);
    fclose(f);
    return n;
}

int hw_sensors(HwSensor *s, int max)
{
    int n = 0;
    glob_t g;
    if (glob("/sys/class/hwmon/hwmon[0-9]*", 0, NULL, &g) != 0)
        return 0;
    for (size_t i = 0; i < g.gl_pathc && n < max; i++) {
        char chip[48], p[400];
        snprintf(p, sizeof p, "%s/name", g.gl_pathv[i]);
        read_line(p, chip, sizeof chip);
        for (int fan = 0; fan < 2; fan++)
            for (int k = 1; k <= 16 && n < max; k++) {
                snprintf(p, sizeof p, "%s/%s%d_input", g.gl_pathv[i], fan ? "fan" : "temp", k);
                long long v = read_ll(p);
                if (v < 0 || (!fan && v == 0))
                    continue;
                HwSensor *x = &s[n++];
                snprintf(x->chip, sizeof x->chip, "%s", chip);
                snprintf(p, sizeof p, "%s/%s%d_label", g.gl_pathv[i], fan ? "fan" : "temp", k);
                read_line(p, x->label, sizeof x->label);
                x->fan = fan;
                x->hw = (int) i;
                x->value = fan ? (int) v : (int) ((v + 500) / 1000);
                /* its limits, when the chip says (System → Sensors colours its bar by them) */
                snprintf(p, sizeof p, "%s/%s%d_max", g.gl_pathv[i], fan ? "fan" : "temp", k);
                long long m = read_ll(p);
                x->high = m > 0 ? (fan ? (int) m : (int) ((m + 500) / 1000)) : 0;
                if (!fan && x->high > 200)
                    x->high = 0;            /* some NVMe disks say 65261 °C: no limit, really */
                x->crit = 0;
                if (!fan) {
                    snprintf(p, sizeof p, "%s/temp%d_crit", g.gl_pathv[i], k);
                    long long c = read_ll(p);
                    x->crit = c > 0 && c < 200000 ? (int) ((c + 500) / 1000) : 0;
                }
            }
    }
    globfree(&g);
    return n;
}

/* ---- live, light (sysinfo.h) ---- */
void hw_live(HwLive *l)
{
    static long long last_idle[HW_CORES + 1], last_total[HW_CORES + 1];
    static long long last_rx, last_tx;
    static struct timespec last_t;
    memset(l, 0, sizeof *l);
    l->cpu = -1;
    l->net_rx = l->net_tx = -1;
    l->hottest = -1;
    /* the CPU, all and each: /proc/stat's "cpu" and "cpuN" lines */
    FILE *f = fopen("/proc/stat", "r");
    char line[512];
    while (f && fgets(line, sizeof line, f)) {
        if (strncmp(line, "cpu", 3))
            break;                          /* the cpu lines come first */
        int idx = 0;                        /* 0: all of them, 1 + N: core N */
        char *p = line + 3;
        if (*p != ' ') {
            idx = 1 + atoi(p);
            if (idx > HW_CORES)
                continue;
        }
        while (*p && *p != ' ')
            p++;
        long long us, ni, sy, id, io, irq, sirq, st;
        if (sscanf(p, "%lld %lld %lld %lld %lld %lld %lld %lld", &us, &ni, &sy, &id, &io, &irq, &sirq, &st) != 8)
            continue;
        long long idle = id + io, total = us + ni + sy + id + io + irq + sirq + st;
        int pct = -1;
        if (last_total[idx] && total > last_total[idx])
            pct = (int) (100 - 100 * (idle - last_idle[idx]) / (total - last_total[idx]));
        last_idle[idx] = idle;
        last_total[idx] = total;
        if (idx == 0) {
            l->cpu = pct;
        } else {
            l->core[idx - 1] = pct < 0 ? 0 : pct;
            if (idx > l->cores)
                l->cores = idx;
        }
    }
    if (f)
        fclose(f);
    /* memory */
    f = fopen("/proc/meminfo", "r");
    while (f && fgets(line, sizeof line, f)) {
        long long kb = 0;
        char k[32];
        if (sscanf(line, "%31[^:]: %lld", k, &kb) != 2)
            continue;
        if (!strcmp(k, "MemTotal"))
            l->mem_total = kb << 10;
        else if (!strcmp(k, "MemAvailable"))
            l->mem_avail = kb << 10;
        else if (!strcmp(k, "SwapTotal"))
            l->swap_total = kb << 10;
        else if (!strcmp(k, "SwapFree"))
            l->swap_free = kb << 10;
    }
    if (f)
        fclose(f);
    /* the network: every interface but lo, bytes in and out, a rate since the last call */
    long long rx = 0, tx = 0;
    f = fopen("/proc/net/dev", "r");
    while (f && fgets(line, sizeof line, f)) {
        char *colon = strchr(line, ':');
        if (!colon)
            continue;
        *colon = 0;
        char *name = line;
        while (*name == ' ')
            name++;
        if (!strcmp(name, "lo"))
            continue;
        long long r, x, skip;
        if (sscanf(colon + 1, "%lld %lld %lld %lld %lld %lld %lld %lld %lld", &r, &skip, &skip, &skip, &skip, &skip,
                   &skip, &skip, &x) == 9) {
            rx += r;
            tx += x;
        }
    }
    if (f)
        fclose(f);
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double dt = (double) (now.tv_sec - last_t.tv_sec) + (double) (now.tv_nsec - last_t.tv_nsec) / 1e9;
    if (last_t.tv_sec && dt > 0.05 && rx >= last_rx && tx >= last_tx) {
        l->net_rx = (long long) ((double) (rx - last_rx) / dt);
        l->net_tx = (long long) ((double) (tx - last_tx) / dt);
    }
    last_rx = rx, last_tx = tx, last_t = now;
    /* the hottest sensor */
    HwSensor s[HW_SENSORS];
    int n = hw_sensors(s, HW_SENSORS);
    for (int i = 0; i < n; i++)
        if (!s[i].fan && s[i].value > l->hottest && s[i].value < 200) {
            l->hottest = s[i].value;
            snprintf(l->hottest_name, sizeof l->hottest_name, "%.47s %.47s", s[i].chip, s[i].label);
        }
    /* the disk / is on */
    struct statvfs vs;
    if (statvfs("/", &vs) == 0) {
        l->root_size = (long long) vs.f_blocks * (long long) vs.f_frsize;
        l->root_free = (long long) vs.f_bavail * (long long) vs.f_frsize;
    }
}

/* whose: the name for a uid (a few remembered) */
static void user_name(int uid, char *out, size_t n)
{
    static struct { int uid; char name[32]; } seen[64];
    static int n_seen;
    for (int i = 0; i < n_seen; i++)
        if (seen[i].uid == uid) {
            snprintf(out, n, "%s", seen[i].name);
            return;
        }
    struct passwd *pw = getpwuid((uid_t) uid);
    if (pw)
        snprintf(out, n, "%s", pw->pw_name);
    else
        snprintf(out, n, "%d", uid);
    if (n_seen < 64) {
        seen[n_seen].uid = uid;
        snprintf(seen[n_seen].name, sizeof seen[0].name, "%s", out);
        n_seen++;
    }
}

int hw_procs(HwProc *p, int max)
{
    /* the CPU time each pid had at the last call: its share since then */
    static struct { int pid; unsigned long long ticks; } last[4096], now_t[4096];
    static int n_last;
    static struct timespec last_t;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double dt = (double) (now.tv_sec - last_t.tv_sec) + (double) (now.tv_nsec - last_t.tv_nsec) / 1e9;
    int first = !last_t.tv_sec || dt <= 0.05;
    long hz = sysconf(_SC_CLK_TCK), page = sysconf(_SC_PAGESIZE);
    int n = 0, n_now = 0;
    DIR *d = opendir("/proc");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < max) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        int pid = atoi(e->d_name);
        char path[64], buf[1024];
        snprintf(path, sizeof path, "/proc/%d/stat", pid);
        FILE *f = fopen(path, "r");
        if (!f)
            continue;
        size_t got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got] = 0;
        /* "pid (name with anything in it) S ppid … utime stime … rss": the name ends at the LAST ')' */
        char *open = strchr(buf, '('), *close = strrchr(buf, ')');
        if (!open || !close || close < open)
            continue;
        HwProc *pr = &p[n];
        memset(pr, 0, sizeof *pr);
        pr->pid = pid;
        snprintf(pr->name, sizeof pr->name, "%.*s", (int) (close - open - 1), open + 1);
        unsigned long long ut = 0, st = 0;
        long rss = 0;
        /* after ')': state(3) ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime(14) stime(15)
         * cutime cstime priority nice threads itrealvalue starttime vsize rss(24) */
        if (sscanf(close + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %*u %*u %ld",
                   &ut, &st, &rss) != 3)
            continue;
        pr->rss = (long long) rss * page;
        unsigned long long ticks = ut + st;
        pr->cpu = 0;
        if (!first)
            for (int i = 0; i < n_last; i++)
                if (last[i].pid == pid) {
                    pr->cpu = ticks >= last[i].ticks ? 100.0 * (double) (ticks - last[i].ticks) / (double) hz / dt : 0;
                    break;
                }
        if (n_now < 4096) {
            now_t[n_now].pid = pid;
            now_t[n_now].ticks = ticks;
            n_now++;
        }
        /* whose: the real uid from status */
        snprintf(path, sizeof path, "/proc/%d/status", pid);
        f = fopen(path, "r");
        pr->uid = -1;
        while (f && fgets(buf, sizeof buf, f))
            if (!strncmp(buf, "Uid:", 4)) {
                pr->uid = atoi(buf + 4);
                break;
            }
        if (f)
            fclose(f);
        user_name(pr->uid, pr->user, sizeof pr->user);
        n++;
    }
    if (d)
        closedir(d);
    memcpy(last, now_t, sizeof now_t[0] * (size_t) n_now);
    n_last = n_now;
    last_t = now;
    return n;
}
