/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI servers by memory. A chat answer can take three models in a row (the chat model, a picture
 * server, the voice): on a big machine they all stay loaded, on a small one they'd run out of GPU
 * memory. Nothing is measured: a card's memory is read, what a server takes is estimated.
 *
 *   The card: what the servers here were built for says it (aiservers.c). CUDA: NVIDIA. ROCm: AMD. Vulkan
 *   or not known: any, a card with its own memory before a GPU in the processor (that one uses the computer's
 *   memory: AMD's VRAM and GTT). No GPU, or Intel's in the processor: the RAM. Read by lib/gpu.c. An NVIDIA
 *   card without nvidia-smi, an Intel card, another maker's: can't be read.
 *   Auto: up to 8 GB, or not readable: one at a time. More: together while all estimates and a reserve
 *   fit in the card's whole memory, else in turns.
 *   The estimate: the files its start line names. llama-server: the context too, from the model file's header
 *   (layers × heads × length; -c, else the model's own), and buffers by -ub. The voice: its clip
 *   too. Rather too much than too little: a turn costs seconds, too little memory costs the answer.
 *
 * tools.c makes the room (tools_make_room), llama.c for the chat model. Another machine's servers take
 * nothing here: that machine decides for itself. */
#define _GNU_SOURCE
#include "gpufit.h"
#include "aiservers.h"
#include "gpu.h"
#include "llama.h"
#include <glob.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GB (1024LL * 1024 * 1024)
#define SMALL (9 * GB)                  /* "8 GB" cards say 7.96 or 8.0: the line is above them */

/* ---- the card ---- */
enum { ANY, NVIDIA, AMD };

/* the one the servers were built for; the chat's says it first */
static int wanted(void)
{
    char p[4][1100], b[40];
    llama_server_path(p[0], sizeof p[0]);
    pictures_server_path(p[1], sizeof p[1]);
    voice_server_path(p[2], sizeof p[2]);
    listen_server_path(p[3], sizeof p[3]);
    for (int i = 0; i < 4; i++) {
        ai_built_for(p[i], b, sizeof b);
        if (strstr(b, "CUDA"))
            return NVIDIA;
        if (strstr(b, "ROCm"))
            return AMD;
        if (strstr(b, "Vulkan"))
            return ANY;
    }
    return ANY;
}

/* a card whose memory can't be read here (NVIDIA without nvidia-smi or not telling it, another maker's): 1, what
 * says which. smi: nvidia-smi answered */
static int unreadable(int nvidia_only, int smi, char *what, size_t n)
{
    glob_t g;
    int bad = 0;
    if (glob("/sys/class/drm/card[0-9]*/device/vendor", 0, NULL, &g) != 0)
        return 0;
    for (size_t i = 0; i < g.gl_pathc && !bad; i++) {
        FILE *f = strchr(g.gl_pathv[i], '-') ? NULL : fopen(g.gl_pathv[i], "re");
        char v[32] = "";
        if (f) {
            if (!fgets(v, sizeof v, f))
                *v = 0;
            fclose(f);
        }
        if (!strncmp(v, "0x10de", 6)) {
            snprintf(what, n, "%s", smi ? _("this GPU's memory can't be read") : _("NVIDIA, but nvidia-smi isn't there"));
            bad = 1;
        } else if (!nvidia_only && *v && strncmp(v, "0x1002", 6) && strncmp(v, "0x8086", 6)) {
            snprintf(what, n, "%s", _("this GPU's memory can't be read"));
            bad = 1;
        }
    }
    globfree(&g);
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

/* the biggest of these cards with memory to read; NULL none */
static const Gpu *biggest(const Gpu *g, int n, const char *vendor, int shared)
{
    const Gpu *best = NULL;
    for (int i = 0; i < n; i++)
        if (g[i].vram_total > 0 && g[i].shared == shared && (!vendor || !strcmp(g[i].vendor, vendor)) &&
            (!best || g[i].vram_total > best->vram_total))
            best = &g[i];
    return best;
}

int gpu_mem(GpuMem *m)
{
    Gpu g[GPU_MAX];
    const Gpu *c;
    int n = gpu_live(g, GPU_MAX), want = wanted();
    memset(m, 0, sizeof *m);
    c = biggest(g, n, want == NVIDIA ? "NVIDIA" : want == AMD ? "AMD" : NULL, 0);
    int no_nvidia = !biggest(g, n, "NVIDIA", 0), smi = 0;
    for (int i = 0; i < n; i++)
        smi |= !strcmp(g[i].vendor, "NVIDIA");
    if (want != AMD && no_nvidia && unreadable(c || want == NVIDIA, smi, m->what, sizeof m->what))
        return 0;                       /* they may run on that one */
    for (int i = 0; !c && want == ANY && i < n; i++)
        if (!g[i].shared && g[i].vram_total <= 0 && !strcmp(g[i].vendor, "Intel")) {
            snprintf(m->what, sizeof m->what, "%s", _("this GPU's memory can't be read"));
            return 0;
        }
    if (!c)
        c = biggest(g, n, "AMD", 1);
    if (!c)
        c = biggest(g, n, NULL, 0);
    if (!c)
        return ram_mem(m);
    m->own = !c->shared;
    m->total = c->vram_total + (c->shared ? c->gtt_total : 0);
    m->used = c->vram_used + (c->shared ? c->gtt_used : 0);
    if (c->shared)
        snprintf(m->what, sizeof m->what, _("AMD, shared memory %.0f GB"), (double) m->total / GB);
    else
        snprintf(m->what, sizeof m->what, _("%s, %.0f GB"), c->name, (double) m->total / GB);
    return 1;
}

int fit_mode(void)
{
    const char *v = sx_setting_get("ai", "fit");
    return v && !strcmp(v, "together") ? FIT_TOGETHER : v && !strcmp(v, "turns") ? FIT_TURNS : FIT_AUTO;
}

int fit_auto_turns(char *what, size_t n)
{
    GpuMem m;
    int ok = gpu_mem(&m);
    if (what && n)
        snprintf(what, n, "%s", m.what);
    return !ok || m.total <= SMALL;
}

int fit_small_card(void)
{
    static int small, of = -1;          /* of: which card it was read for (wanted) */
    GpuMem m;
    int want = wanted();
    if (of == want)
        return small;
    if (!gpu_mem(&m))
        return 1;                       /* not remembered: nvidia-smi may come */
    of = want;
    return small = m.total <= SMALL;
}

int fit_room(long long need)
{
    GpuMem m;
    if (!gpu_mem(&m))
        return 0;
    return need + (m.total / 20 > GB ? m.total / 20 : GB) <= m.total;
}

/* ---- a model file's header (GGUF): what its context takes ---- */
#define LAYERS 1024

typedef struct {
    char arch[64];
    long long layers, ctx, heads, kv, embd, key, val, key_swa, val_swa, window, every;
    int n_kv, n_swa;                    /* how many layers these say it for; 0: one number for all, or nothing */
    uint32_t kv_of[LAYERS];
    unsigned char swa[LAYERS];
} Gguf;

static int take(FILE *f, void *to, size_t n) { return fread(to, 1, n, f) == n; }

static int gguf_str(FILE *f, char *out, size_t n)      /* what doesn't fit is left out */
{
    uint64_t l;
    if (!take(f, &l, 8) || l > 1 << 28)
        return 0;
    size_t k = l < n - 1 ? (size_t) l : n - 1;
    if (!take(f, out, k))
        return 0;
    out[k] = 0;
    return l == k || fseeko(f, (off_t) (l - k), SEEK_CUR) == 0;
}

/* a number of type t; 0 it isn't one, or the file ends */
static int gguf_num(FILE *f, uint32_t t, long long *v)
{
    static const int SIZE[] = { 1, 1, 2, 2, 4, 4, 4, 1, 0, 0, 8, 8, 8 };
    unsigned char b[8] = { 0 };
    if (t > 12 || !SIZE[t] || !take(f, b, (size_t) SIZE[t]))
        return 0;
    uint64_t u = 0;
    for (int i = SIZE[t] - 1; i >= 0; i--)
        u = u << 8 | b[i];
    *v = t == 6 || t == 12 ? 0 : u > 1LL << 40 ? 0 : (long long) u;    /* floats: none is needed here */
    return 1;
}

static int gguf_read(const char *path, Gguf *g)
{
    memset(g, 0, sizeof *g);
    FILE *f = fopen(path, "re");
    char magic[4], key[256];
    uint32_t version;
    uint64_t tensors, keys;
    int ok = f && take(f, magic, 4) && !memcmp(magic, "GGUF", 4) && take(f, &version, 4) && version >= 2 && version < 100 &&
             take(f, &tensors, 8) && take(f, &keys, 8) && keys < 100000;
    for (uint64_t i = 0; ok && i < keys; i++) {
        uint32_t t, et;
        uint64_t n;
        long long v = 0;
        ok = gguf_str(f, key, sizeof key) && take(f, &t, 4);
        if (!ok)
            break;
        size_t al = strlen(g->arch);
        const char *k = al && !strncmp(key, g->arch, al) && key[al] == '.' ? key + al + 1 : "";
        if (t == 8) {
            char s[256];
            ok = gguf_str(f, s, sizeof s);
            if (ok && !strcmp(key, "general.architecture"))
                snprintf(g->arch, sizeof g->arch, "%.63s", s);
        } else if (t == 9) {
            ok = take(f, &et, 4) && take(f, &n, 8) && n < 1 << 28 && et != 9;
            int kv = !strcmp(k, "attention.head_count_kv"), swa = !strcmp(k, "attention.sliding_window_pattern");
            for (uint64_t j = 0; ok && j < n; j++) {
                if (et == 8) {
                    char s[8];
                    ok = gguf_str(f, s, sizeof s);
                } else {
                    ok = gguf_num(f, et, &v);
                    if (ok && kv && j < LAYERS)
                        g->kv_of[j] = v > 100000 ? 0 : (uint32_t) v, g->n_kv = (int) j + 1;
                    if (ok && swa && j < LAYERS)
                        g->swa[j] = v != 0, g->n_swa = (int) j + 1;
                }
            }
        } else {
            ok = gguf_num(f, t, &v);
            static const struct { const char *name; size_t at; } K[] = {
                { "block_count", offsetof(Gguf, layers) }, { "context_length", offsetof(Gguf, ctx) },
                { "embedding_length", offsetof(Gguf, embd) }, { "attention.head_count", offsetof(Gguf, heads) },
                { "attention.head_count_kv", offsetof(Gguf, kv) }, { "attention.key_length", offsetof(Gguf, key) },
                { "attention.value_length", offsetof(Gguf, val) }, { "attention.key_length_swa", offsetof(Gguf, key_swa) },
                { "attention.value_length_swa", offsetof(Gguf, val_swa) },
                { "attention.sliding_window", offsetof(Gguf, window) }, { "full_attention_interval", offsetof(Gguf, every) },
            };
            for (size_t j = 0; ok && j < sizeof K / sizeof *K; j++)
                if (!strcmp(k, K[j].name))
                    *(long long *) ((char *) g + K[j].at) = v;
        }
        if (g->layers && !strncmp(key, "tokenizer.", 10))   /* long lists; the model's own keys come before them */
            break;
    }
    if (f)
        fclose(f);
    return *g->arch && g->layers > 0 && g->layers <= LAYERS && (g->kv || g->n_kv || g->heads);
}

/* its context's memory: two bytes a number, a key and a value for each head, layer and token */
static double context_bytes(const Gguf *g, long long ctx, long long slots, long long batch, int swa_full)
{
    double sum = 0;
    if (ctx <= 0)
        ctx = g->ctx > 0 ? g->ctx : 32768;
    long long head = g->heads > 0 ? g->embd / g->heads : 0;
    long long key = g->key ? g->key : head, val = g->val ? g->val : head;
    long long near = g->window * slots + batch;         /* a layer that only sees the last ones */
    for (int i = 0; i < g->layers; i++) {
        long long kv = g->n_kv ? (i < g->n_kv ? g->kv_of[i] : 0) : g->kv ? g->kv : g->heads;
        int swa = g->window > 0 && !swa_full && near < ctx && (g->n_swa ? i < g->n_swa && g->swa[i] : i % 2);
        if (g->every > 1 && (i + 1) % g->every)         /* the others keep a small state, no context */
            continue;
        sum += 2.0 * (double) kv * (double) (swa ? (g->key_swa ? g->key_swa : key) + (g->val_swa ? g->val_swa : val) : key + val) *
               (double) (swa ? near : ctx);
    }
    return sum;
}

/* ---- what a server takes ---- */
/* a file in parts (…-00001-of-00003.gguf): all of them; else its size. 0 it isn't one, or a small one */
static long long file_bytes(const char *path)
{
    struct stat st;
    if (path[0] != '/' || stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 1024 * 1024)
        return 0;
    long long sum = st.st_size;
    size_t l = strlen(path);
    int parts = 0;
    if (l > 20 && l < 1000 && sscanf(path + l - 20, "-00001-of-%5d.gguf", &parts) == 1)
        for (int i = 2; i <= parts && i < 1000; i++) {
            char p[1100];
            snprintf(p, sizeof p, "%.*s-%05d%s", (int) (l - 20), path, i, path + l - 14);
            if (stat(p, &st) == 0)
                sum += st.st_size;
        }
    return sum;
}

static int is(const char *w, const char *a, const char *b, const char *c)
{
    return !strcmp(w, a) || (b && !strcmp(w, b)) || (c && !strcmp(w, c));
}

/* the next word, taken out of *s: a line each, or as sh has them ("quotes" and 'quotes'); NULL no more */
static char *word(char **s, int lines)
{
    char *p = *s + strspn(*s, lines ? "\n" : " \t\n"), *w = p, *to = p, q = 0;
    if (!*p)
        return NULL;
    for (; *p && (q || !strchr(lines ? "\n" : " \t\n", *p)); p++)
        if (!lines && (q ? *p == q : *p == '"' || *p == '\''))
            q = q ? 0 : *p;
        else if (!lines && q != '\'' && *p == '\\' && p[1])
            *to++ = *++p;
        else
            *to++ = *p;
    *s = *p ? p + 1 : p;
    *to = 0;
    return w;
}

/* a model's file: some disks (NTFS, exFAT) mark every file as a program */
static int model_file(const char *name)
{
    static const char *const EXT[] = { ".gguf", ".safetensors", ".sft", ".bin", ".ckpt", ".pt", ".pth", ".onnx" };
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof EXT / sizeof *EXT; i++)
        if (!strcasecmp(dot, EXT[i]))
            return 1;
    return 0;
}

/* a start line's program: one of the servers by its name (without a path: from PATH), or the first program with a
 * full path. 1 it is one, path: where it is ("" not found), *server: it is one of them */
static int program(char *path, size_t n, int *server)
{
    static const char *const SERVER[] = { "llama-server", "whisper-server", "sd-server" };
    const char *slash = strrchr(path, '/');
    char name[64], dir[1000];
    struct stat st;
    snprintf(name, sizeof name, "%.63s", slash ? slash + 1 : path);
    *server = 0;
    for (size_t i = 0; i < sizeof SERVER / sizeof *SERVER; i++)
        *server |= !strcmp(name, SERVER[i]);
    if (*server && !slash) {
        *path = 0;
        for (const char *p = getenv("PATH"); p && *p; p += strcspn(p, ":"), p += *p == ':') {
            snprintf(dir, sizeof dir, "%.*s", (int) strcspn(p, ":"), p);
            if (*dir == '/' && sx_fitsn(path, n, "%s/%s", dir, name) && access(path, X_OK) == 0)
                break;
            *path = 0;
        }
    }
    return *server || (*path == '/' && !model_file(path) && stat(path, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 0111));
}

long long fit_need(const char *start_line)
{
    char *s = strdup(start_line ? start_line : ""), *rest = s, model[1100] = "", was[64] = "", built[40] = "";
    int lines = s && strchr(s, '\n');
    long long sum = 0, ctx = 0, slots = 4, batch = 512, layers = -1;
    int llama = 0, whisper = 0, started = 0, no_gpu = 0, swa_full = 0, text_cpu = 0, audio_ram = 0;
    if (!s)
        return 0;
    if (strstr(s, "te=cpu") || strstr(s, "--clip-on-cpu"))
        text_cpu = 1;                   /* sd-server: the text encoder on the processor */
    if (strstr(s, "--no-mmproj-offload"))
        audio_ram = 1;                  /* llama-server: the mmproj in RAM */
    for (char *w; (w = word(&rest, lines));) {
        char path[1100];
        int server;
        const char *h = getenv("HOME");
        snprintf(path, sizeof path, "%s%s", w[0] == '~' ? (h ? h : "") : "", w[0] == '~' ? w + 1 : w);
        const char *name = strrchr(w, '/') ? strrchr(w, '/') + 1 : w;
        if (started < 2 && program(path, sizeof path, &server) && (server || !started)) {
            started = 1 + server;       /* what it was built for, not its size; "env sd-server": the server counts */
            llama = !strcmp(name, "llama-server"), whisper = !strcmp(name, "whisper-server");
            ai_built_for(path, built, sizeof built);
            continue;
        }
        if (is(was, "-c", "--ctx-size", NULL))
            ctx = atoll(w);
        else if (is(was, "-np", "--parallel", NULL))
            slots = atoll(w) > 0 ? atoll(w) : 4;
        else if (is(was, "-ub", "--ubatch-size", NULL))
            batch = atoll(w) > 0 ? atoll(w) : 512;
        else if (is(was, "-ngl", "--gpu-layers", "--n-gpu-layers"))
            layers = strspn(w, "0123456789") == strlen(w) ? atoll(w) : -1;
        else if (is(was, "-dev", "--device", NULL) && !strcmp(w, "none"))
            no_gpu = 1;
        if (is(w, "--swa-full", NULL, NULL))
            swa_full = 1;
        if (is(w, "-ng", "--no-gpu", NULL))
            no_gpu = 1;
        if (is(was, "-m", "--model", NULL))
            snprintf(model, sizeof model, "%s", path);
        if (!(text_cpu && is(was, "--llm", "--t5xxl", "--clip_l")) && !(audio_ram && is(was, "-mm", "--mmproj", NULL)))
            sum += file_bytes(path);
        snprintf(was, sizeof was, "%.63s", w);
    }
    free(s);
    if (no_gpu || (llama && !layers) || !strcmp(built, "CPU")) {
        GpuMem m;
        if (gpu_mem(&m) && m.own)
            return 0;                   /* on the processor: nothing of the card */
    }
    static Gguf g;
    if (!llama)
        return sum + (whisper ? GB / 2 : GB * 3 / 2);      /* (a picture is painted in there too) */
    if (strstr(model, "s2-pro") && !audio_ram)
        sum += GB * 3 / 2;              /* reading the voice's clip, making the sound (measured: 1.3 GB) */
    if (gguf_read(model, &g)) {
        if (ctx <= 0 && strstr(model, "s2-pro"))    /* the voice says one sentence at a time */
            ctx = 4096;
        double c = context_bytes(&g, ctx, slots, batch, swa_full);
        sum += c < 1e15 ? (long long) c : 0;
    } else
        sum += sum / 4;
    return sum + batch * GB / 1024;     /* half a GB for 512 at once */
}
