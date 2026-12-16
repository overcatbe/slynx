/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI servers by memory. A chat answer can take three models in a row (the chat model, a picture
 * server, the voice): on a big machine they all stay loaded, on a small one they'd run out of GPU
 * memory. So: what this machine holds, what each server takes, and whether one more fits.
 *
 *   The memory: AMD from the kernel (/sys/class/drm/card*: VRAM and GTT; a GPU that shares the
 *   computer's memory, an APU, uses both: its compute memory in /sys/class/kfd is far bigger than its
 *   VRAM), NVIDIA from nvidia-smi, else the RAM (no GPU, or Intel's that shares it). An NVIDIA card
 *   without nvidia-smi, or another GPU of its own: can't be read.
 *   What a server takes: measured at every start (the memory in use before, and once it answers;
 *   ~/.config/slynx/ai-fit: "<bytes>\t<key>"), before its first start an estimate from the files its
 *   start line names and 1.5 GB for its context.
 *   The choice (~/.config/slynx/ai fit: auto, together, turns), none: recommended for the machine:
 *   Auto when its memory can be read, else one at a time (slower, never out of memory).
 *
 * tools.c makes the room (tools_make_room), llama.c for the chat model. Another machine's servers take
 * nothing here: that machine decides for itself. */
#define _GNU_SOURCE
#include "gpufit.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define GB (1024LL * 1024 * 1024)

static long long num_file(const char *path)
{
    FILE *f = fopen(path, "re");
    long long v = -1;
    if (f) {
        if (fscanf(f, "%lld", &v) != 1)
            v = -1;
        fclose(f);
    }
    return v;
}

/* an AMD GPU's compute memory (the kfd topology node with SIMDs), 0 not known */
static long long kfd_memory(void)
{
    DIR *d = opendir("/sys/class/kfd/kfd/topology/nodes");
    struct dirent *e;
    long long best = 0;
    while (d && (e = readdir(d))) {
        char p[600], line[200];
        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof p, "/sys/class/kfd/kfd/topology/nodes/%s/properties", e->d_name);
        FILE *f = fopen(p, "re");
        long long simd = 0;
        while (f && fgets(line, sizeof line, f))
            if (!strncmp(line, "simd_count ", 11))
                simd = atoll(line + 11);
        if (f)
            fclose(f);
        if (!simd)
            continue;
        snprintf(p, sizeof p, "/sys/class/kfd/kfd/topology/nodes/%s/mem_banks/0/properties", e->d_name);
        f = fopen(p, "re");
        while (f && fgets(line, sizeof line, f))
            if (!strncmp(line, "size_in_bytes ", 14) && atoll(line + 14) > best)
                best = atoll(line + 14);
        if (f)
            fclose(f);
    }
    if (d)
        closedir(d);
    return best;
}

/* the AMD GPU with the most memory: an APU its VRAM and GTT, a card its VRAM */
static int amd_mem(GpuMem *m)
{
    DIR *d = opendir("/sys/class/drm");
    struct dirent *e;
    int found = 0;
    long long kfd = -2;
    while (d && (e = readdir(d))) {
        char dir[400], p[600];
        if (strncmp(e->d_name, "card", 4) || strchr(e->d_name, '-'))
            continue;
        snprintf(dir, sizeof dir, "/sys/class/drm/%s/device", e->d_name);
        snprintf(p, sizeof p, "%s/mem_info_vram_total", dir);
        long long vt = num_file(p);
        if (vt <= 0)
            continue;
        snprintf(p, sizeof p, "%s/mem_info_vram_used", dir);
        long long vu = num_file(p);
        snprintf(p, sizeof p, "%s/mem_info_gtt_total", dir);
        long long gt = num_file(p);
        snprintf(p, sizeof p, "%s/mem_info_gtt_used", dir);
        long long gu = num_file(p);
        if (kfd == -2)
            kfd = kfd_memory();
        int shared = kfd > 0 ? kfd > vt * 3 / 2 : gt > 4 * vt;
        long long total = shared ? vt + (gt > 0 ? gt : 0) : vt, used = shared ? vu + (gu > 0 ? gu : 0) : vu;
        if (found && total <= m->total)
            continue;
        m->total = total;
        m->used = used > 0 ? used : 0;
        snprintf(m->what, sizeof m->what, shared ? _("AMD, shared memory %.0f GB") : _("AMD graphics card, %.0f GB"),
                 (double) total / GB);
        found = 1;
    }
    if (d)
        closedir(d);
    return found;
}

static int nvidia_mem(GpuMem *m)
{
    char *out = NULL;
    char *argv[] = { "nvidia-smi", "--query-gpu=name,memory.total,memory.used", "--format=csv,noheader,nounits",
                     NULL };
    int ok = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0 && out;
    char name[100] = "";
    long long t = 0, u = 0;
    if (ok)                             /* "NVIDIA GeForce RTX 5060, 8151, 1234" (MiB), the first GPU */
        ok = sscanf(out, "%99[^,], %lld, %lld", name, &t, &u) == 3 && t > 0;
    free(out);
    if (!ok)
        return 0;
    m->total = t * 1024 * 1024;
    m->used = u * 1024 * 1024;
    snprintf(m->what, sizeof m->what, _("%s, %.0f GB"), name, (double) m->total / GB);
    return 1;
}

/* a GPU of its own whose memory can't be read here (NVIDIA without nvidia-smi, another one): which */
static int unreadable_gpu(char *what, size_t n)
{
    DIR *d = opendir("/sys/class/drm");
    struct dirent *e;
    int bad = 0;
    while (d && !bad && (e = readdir(d))) {
        char p[600];
        if (strncmp(e->d_name, "card", 4) || strchr(e->d_name, '-'))
            continue;
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/vendor", e->d_name);
        FILE *f = fopen(p, "re");
        char v[32] = "";
        if (f) {
            if (!fgets(v, sizeof v, f))
                *v = 0;
            fclose(f);
        }
        if (!strncmp(v, "0x10de", 6)) {
            snprintf(what, n, "%s", _("NVIDIA, but nvidia-smi isn't there"));
            bad = 1;
        } else if (*v && strncmp(v, "0x1002", 6) && strncmp(v, "0x8086", 6)) {
            snprintf(what, n, "%s", _("this GPU's memory can't be read"));
            bad = 1;
        }
    }
    if (d)
        closedir(d);
    return bad;
}

static int ram_mem(GpuMem *m)
{
    FILE *f = fopen("/proc/meminfo", "re");
    char line[200];
    long long total = 0, avail = 0;
    while (f && fgets(line, sizeof line, f)) {
        if (!strncmp(line, "MemTotal:", 9))
            total = atoll(line + 9) * 1024;
        else if (!strncmp(line, "MemAvailable:", 13))
            avail = atoll(line + 13) * 1024;
    }
    if (f)
        fclose(f);
    if (total <= 0)
        return 0;
    m->total = total;
    m->used = total - avail;
    snprintf(m->what, sizeof m->what, _("the computer's memory, %.0f GB"), (double) total / GB);
    return 1;
}

int gpu_mem(GpuMem *m)
{
    memset(m, 0, sizeof *m);
    if (amd_mem(m) || nvidia_mem(m))
        return 1;
    if (unreadable_gpu(m->what, sizeof m->what))
        return 0;
    return ram_mem(m);
}

int fit_recommended(char *why, size_t n)
{
    GpuMem m;
    int ok = gpu_mem(&m);
    snprintf(why, n, "%s", m.what);
    return ok ? FIT_AUTO : FIT_TURNS;
}

int fit_mode(void)
{
    const char *v = sx_setting_get("ai", "fit");
    if (v && !strcmp(v, "auto"))
        return FIT_AUTO;
    if (v && !strcmp(v, "together"))
        return FIT_TOGETHER;
    if (v && !strcmp(v, "turns"))
        return FIT_TURNS;
    char why[160];
    return fit_recommended(why, sizeof why);
}

/* ---- what a server takes ---- */
static void store_path(char *out, size_t n)
{
    sx_config_path("slynx/ai-fit", out, n);
}

static long long learned(const char *key)
{
    char p[1100], line[1400];
    store_path(p, sizeof p);
    FILE *f = fopen(p, "re");
    long long v = -1;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *tab = strchr(line, '\t');
        if (tab && !strcmp(tab + 1, key))
            v = atoll(line);
    }
    if (f)
        fclose(f);
    return v;
}

static void learn(const char *key, long long bytes)
{
    char p[1100], tmp[1200], line[1400];
    store_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *in = fopen(p, "re"), *out = fopen(tmp, "we");
    if (!out) {
        if (in)
            fclose(in);
        return;
    }
    while (in && fgets(line, sizeof line, in)) {
        char k[1400];
        snprintf(k, sizeof k, "%s", line);
        k[strcspn(k, "\n")] = 0;
        char *tab = strchr(k, '\t');
        if (!tab || strcmp(tab + 1, key))
            fputs(line, out);
    }
    fprintf(out, "%lld\t%s\n", bytes, key);
    if (in)
        fclose(in);
    if (fclose(out) == 0)
        rename(tmp, p);
    else
        unlink(tmp);
}

int fit_learned_list(char (*keys)[300], long long *bytes, int max)
{
    char p[1100], line[1400];
    store_path(p, sizeof p);
    FILE *f = fopen(p, "re");
    int n = 0;
    while (f && n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *tab = strchr(line, '\t');
        if (!tab)
            continue;
        bytes[n] = atoll(line);
        snprintf(keys[n], 300, "%.299s", tab + 1);
        n++;
    }
    if (f)
        fclose(f);
    return n;
}

long long fit_need(const char *key, const char *start_line)
{
    long long v = learned(key);
    if (v > 0)
        return v;
    long long sum = 0;                  /* the files it names (its models), as they'll sit in memory */
    char *s = strdup(start_line ? start_line : ""), *save = NULL;
    for (char *w = s ? strtok_r(s, " \t\"'", &save) : NULL; w; w = strtok_r(NULL, " \t\"'", &save)) {
        char path[1100];
        if (w[0] == '~') {
            const char *h = getenv("HOME");
            snprintf(path, sizeof path, "%s%s", h ? h : "", w + 1);
        } else
            snprintf(path, sizeof path, "%s", w);
        struct stat st;
        if (path[0] == '/' && stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 1024 * 1024)
            sum += st.st_size;
    }
    free(s);
    return sum + GB * 3 / 2;
}

static void pending_dir(char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (c && *c == '/')
        snprintf(out, n, "%s/slynx", c);
    else
        snprintf(out, n, "%s/.cache/slynx", h ? h : "");
}

/* what's still loading here (started, not answering yet, at most 10 minutes): its whole need, as
 * the memory in use doesn't show it yet */
static long long loading(void)
{
    char d[1100], p[1400], line[100];
    pending_dir(d, sizeof d);
    DIR *dir = opendir(d);
    struct dirent *e;
    long long sum = 0;
    while (dir && (e = readdir(dir))) {
        if (strncmp(e->d_name, "fit-", 4))
            continue;
        snprintf(p, sizeof p, "%s/%s", d, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || time(NULL) - st.st_mtime > 600)
            continue;
        FILE *f = fopen(p, "re");
        long long before = 0, need = 0;
        if (f && fgets(line, sizeof line, f) && sscanf(line, "%lld\t%lld", &before, &need) == 2 && need > 0)
            sum += need;
        if (f)
            fclose(f);
    }
    if (dir)
        closedir(dir);
    return sum;
}

int fit_room(long long need)
{
    GpuMem m;
    if (!gpu_mem(&m))
        return 0;
    long long margin = m.total / 20 > GB ? m.total / 20 : GB;
    return m.used + loading() + need + margin <= m.total;
}

/* ---- measured at a start ---- */
static void pending_path(const char *key, char *out, size_t n)
{
    char k[200];
    snprintf(k, sizeof k, "%.190s", key);
    for (char *c = k; *c; c++)
        if (*c == '/' || *c == ' ' || *c == ':')
            *c = '_';
    char d[900];
    pending_dir(d, sizeof d);
    snprintf(out, n, "%.900s/fit-%.199s", d, k);
}

void fit_before(const char *key, long long need)
{
    GpuMem m;
    if (!gpu_mem(&m))
        return;
    char p[1200];
    pending_path(key, p, sizeof p);
    sx_mkdirs_for(p, 0700);
    FILE *f = fopen(p, "we");
    if (f) {
        fprintf(f, "%lld\t%lld\n", m.used, need);
        fclose(f);
    }
}

int fit_pending(const char *key)
{
    char p[1200];
    pending_path(key, p, sizeof p);
    return access(p, F_OK) == 0;
}

void fit_settle(const char *key)
{
    char p[1200];
    pending_path(key, p, sizeof p);
    long long before = num_file(p);
    if (before < 0)
        return;
    unlink(p);
    GpuMem m;
    if (!gpu_mem(&m))
        return;
    long long took = m.used - before;
    if (took > 256LL * 1024 * 1024)     /* a real one (another program's wobble is smaller) */
        learn(key, took);
}
