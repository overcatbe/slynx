/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The AI helpers slynxsys builds itself, as it builds a chat model's command (llama.c): no tool file,
 * made anew from what's found and the AI settings whenever the tools are read (tools_load adds them).
 * So they start, stop, show in Defaults and AIcoveSX, stop when unused and go to other machines the
 * way the tools made by hand do. They're not on the Tools page: there's no file to edit.
 *
 *   Listen: whisper.cpp's whisper-server, one tool per model ("whisper-slynx-<model>"), all on
 *   127.0.0.1:7881: one of them runs at a time (starting one stops the other). From ~/.config/slynx/ai:
 *     whisper-server     the program (else PATH, else where it's usually built)
 *     whisper-models     the models folder (else beside whisper-server in whisper.cpp's tree, else
 *                        ~/src/whisper.cpp/models, else the chat models folder): its ggml-*.bin, not
 *                        whisper.cpp's for-tests-* ones or the silero voice detector
 *     whisper-language   en, de … (else auto: whisper hears which); an English-only model (.en)
 *                        always starts with en
 *
 *   Pictures: stable-diffusion.cpp's sd-server, one tool per picture model it recognises
 *   ("pictures-slynx-<file>"), all on 127.0.0.1:7863, one at a time. A model is three files, found
 *   by their names (a recipe per family: Z-Image, Qwen-Image, FLUX.2), in the image models folder
 *   and its subfolders, and in every folder called images on a plugged-in drive
 *   (/run/media/<you>/…, three levels down): listed only when all three are there.
 *     sd-server          the program (else PATH, else where it's usually built)
 *     image-models       the folder (else images in the chat models folder, else ~/models/images)
 *   The text encoder runs on the CPU (--backend te=cpu: it fits beside the picture model on small
 *   GPUs too), the LoRA folder goes along. Z-Image & Qwen-Image paint through a DGL script (below): small
 *   faces painted again when adetailer/face_yolov8n.safetensors is there. FLUX.2 the plain way, no faces.
 *   What's found is kept 30 s: a USB drive isn't read every time the tools are.
 *
 *   Voice: Fish Audio S2 Pro through llama-server, one tool per s2-pro-*.gguf that has its
 *   mmproj-s2-pro*.gguf beside it ("voice-slynx-<file>", 127.0.0.1:7874, one at a time).
 *     voice-llama-server the program (else Chat's llama-server)
 *     voice-mmproj       its audio part: auto (RAM on cards up to 8 GB, gpufit.c), card, ram
 *     voice-models       the folder, and its subfolders (else Chat's models folder: AI → Voice's
 *                        Download puts S2 Pro there)
 *
 *   Search: SearXNG ("searxng-slynx", 127.0.0.1:8082), when its folder (the one with searx/webapp.py),
 *   a Python environment beside or in it and a settings.yml are found; started with granian when the
 *   environment has it, else with SearXNG's own server (python -m searx.webapp).
 *     searxng-folder     the folder (else ~/AI-tools/searxng, ~/src/searxng, ~/searxng, or where
 *                        SearXNG's install script puts it, /usr/local/searxng/searxng-src)
 *     searxng-settings   its settings.yml (else searxng-settings/settings.yml beside the folder, else
 *                        /etc/searxng/settings.yml). Only read: json must be in its formats. */
#define _GNU_SOURCE
#include "tools.h"
#include "aiservers.h"
#include "gpufit.h"
#include "llama.h"
#include "slynx.h"
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int is_exec(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0;
}

/* ---- Listen: whisper-server ---- */
/* a server in PATH, else where its project's build puts it */
static int found_server(const char *prog, const char *project, char *out, size_t n)
{
    static const char *const WHERE[] = { "~/src", "~", "/opt", NULL };
    if (sx_which(prog, out, n))
        return 1;
    for (int i = 0; WHERE[i]; i++) {
        char p[300];
        snprintf(p, sizeof p, "%s/%s/build/bin/%s", WHERE[i], project, prog);
        path_expand(p, out, n);
        if (is_exec(out))
            return 1;
    }
    return ai_found_program(project, prog, out, n);     /* whisper.cpp-1.9.6, ~/AI-tools/whisper.cpp … */
}

int listen_found_server(char *out, size_t n) { return found_server("whisper-server", "whisper.cpp", out, n); }

void listen_server_path(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "whisper-server");
    if (v && *v) {
        path_expand(v, out, n);
        return;
    }
    listen_found_server(out, n);
}

static int real_model(const char *name)
{
    size_t l = strlen(name);
    return !strncmp(name, "ggml-", 5) && l > 9 && !strcmp(name + l - 4, ".bin") && !strstr(name, "silero");
}

static int has_models(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d)) && !n)
        n = real_model(e->d_name);
    if (d)
        closedir(d);
    return n;
}

int listen_found_models_dir(char *out, size_t n)
{
    char server[1024];
    listen_server_path(server, sizeof server);
    char *bin = strstr(server, "/build/bin/");     /* whisper.cpp's tree: <tree>/models */
    if (bin) {
        *bin = 0;
        if (sx_fitsn(out, n, "%s/models", server) && has_models(out))
            return 1;
    }
    path_expand("~/src/whisper.cpp/models", out, n);
    if (has_models(out))
        return 1;
    llama_models_dir(out, n);
    if (has_models(out))
        return 1;
    *out = 0;
    return 0;
}

void listen_models_dir(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "whisper-models");
    if (v && *v) {
        path_expand(v, out, n);
        return;
    }
    listen_found_models_dir(out, n);
}

int listen_english_only(const char *name)
{
    size_t l = strlen(name);
    return (l > 7 && !strcmp(name + l - 7, ".en.bin")) || (l > 3 && !strcmp(name + l - 3, ".en"));
}

static int by_name(const void *a, const void *b)
{
    return strcmp(a, b);
}

int listen_models(char (*names)[200], int max)
{
    char dir[1024];
    listen_models_dir(dir, sizeof dir);
    DIR *d = *dir ? opendir(dir) : NULL;
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max)
        if (real_model(e->d_name) && sx_fitsn(names[n], 200, "%s", e->d_name))
            n++;
    closedir(d);
    qsort(names, (size_t) n, sizeof names[0], by_name);
    return n;
}

/* 'text' for sh -c: ' as '\'' */
static int quoted(char *out, size_t n, const char *s)
{
    size_t k = 0;
    if (k + 1 >= n)
        return 0;
    out[k++] = '\'';
    for (; *s; s++) {
        const char *put = *s == '\'' ? "'\\''" : NULL;
        size_t pl = put ? 4 : 1;
        if (k + pl + 2 >= n)
            return 0;
        if (put)
            memcpy(out + k, put, pl);
        else
            out[k] = *s;
        k += pl;
    }
    out[k++] = '\'';
    out[k] = 0;
    return 1;
}

static int listen_tools(Tool *t, int max)
{
    char server[1024], dir[1024], names[32][200];
    listen_server_path(server, sizeof server);
    if (!*server || !is_exec(server))
        return 0;
    listen_models_dir(dir, sizeof dir);
    int nm = listen_models(names, 32), n = 0;
    const char *lang = sx_setting_get("ai", "whisper-language");
    char l[16];
    snprintf(l, sizeof l, "%s", lang && *lang ? lang : "auto");
    for (size_t i = 0; l[i]; i++)       /* a language code: letters only */
        if (!((l[i] >= 'a' && l[i] <= 'z') || (l[i] >= 'A' && l[i] <= 'Z')))
            snprintf(l, sizeof l, "auto");
    for (int i = 0; i < nm && n < max; i++) {
        Tool *x = &t[n];
        const char *li = listen_english_only(names[i]) ? "en" : l;
        memset(x, 0, sizeof *x);
        char stem[200], qs[2200], qm[2600], model[1300];
        snprintf(stem, sizeof stem, "%s", names[i] + 5);    /* ggml-large-v3-turbo.bin → large-v3-turbo */
        stem[strlen(stem) - 4] = 0;
        if (!sx_fitsn(x->id, sizeof x->id, "whisper-slynx-%s", stem) || !sx_fits(model, "%s/%s", dir, names[i]) ||
            !quoted(qs, sizeof qs, server) || !quoted(qm, sizeof qm, model) ||
            !sx_fitsn(x->start, sizeof x->start, "exec %s -m %s -l %s --host 127.0.0.1 --port %d", qs, qm, li,
                      LISTEN_PORT))
            continue;
        snprintf(x->title, sizeof x->title, "Whisper %.100s", stem);
        /* TRANSLATORS: a Whisper model's description: built by slynxsys from AI → Listen */
        snprintf(x->desc, sizeof x->desc, _("whisper-server with %.200s (AI → Listen)"), names[i]);
        snprintf(x->group, sizeof x->group, "AI helpers");
        if (!sx_fitsn(x->folder, sizeof x->folder, "%s", dir))     /* its model's folder (Open folder) */
            snprintf(x->folder, sizeof x->folder, "~");
        snprintf(x->address, sizeof x->address, "http://127.0.0.1:%d", LISTEN_PORT);
        x->stop_all = 1;
        x->built = 1;
        n++;
    }
    return n;
}

/* ---- the servers: their version (commit) & what they were built for ----
 * The version: what the program says (--version: "commit 6e8dc5d"), else its source tree's commit (a build
 * in <tree>/build/bin, as the Handbook builds it). Older than the tested one: by the commits' times, its own from
 * that tree (git). The tested commit itself isn't in an old tree, so git can't compare the two; no tree: not known.
 * Built for: its tree's build/CMakeCache.txt (SD_/GGML_ CUDA, VULKAN, HIP), else the libraries it's linked
 * to. Read once per program file (again when it changed). */
static void tree_of(const char *program, char *out, size_t n)
{
    const char *b = strstr(program, "/build/bin/");
    *out = 0;
    if (b && !strchr(b + 11, '/'))
        snprintf(out, n, "%.*s", (int) (b - program), program);
}

static void commit_said(const char *program, char *out, size_t n)
{
    char *argv[] = { "timeout", "10", (char *) program, "--version", NULL }, *said = NULL;
    *out = 0;
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, &said);
    const char *c = said ? strstr(said, "commit ") : NULL;
    if (c)
        snprintf(out, n, "%.*s", (int) strspn(c + 7, "0123456789abcdef"), c + 7);
    sx_run_free(said);
}

static int git_in(const char *tree, char *const *args, char **out)
{
    char *argv[12] = { "git", "-C", (char *) tree };
    int k = 3;
    for (int i = 0; args[i] && k < 11; i++)
        argv[k++] = args[i];
    argv[k] = NULL;
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, out);
}

/* a CMakeCache.txt value, as CMake reads it: 1, ON, YES, TRUE, Y in any case or a number other than 0 is on.
 * The cache has it as it was typed: whisper.cpp's README says =1, llama.cpp's =ON */
static int cmake_on(const char *v)
{
    char w[16], *end;
    snprintf(w, sizeof w, "%.*s", (int) strcspn(v, "\r\n"), v);
    if (!strcasecmp(w, "on") || !strcasecmp(w, "yes") || !strcasecmp(w, "true") || !strcasecmp(w, "y"))
        return 1;
    return strtol(w, &end, 10) != 0 && !*end;
}

static void built_for(const char *program, const char *tree, char *out, size_t n)
{
    char cache[1300], line[400];
    int any = 0, dl = 0;
    *out = 0;
    FILE *f = *tree && sx_fits(cache, "%s/build/CMakeCache.txt", tree) ? fopen(cache, "re") : NULL;
    if (f) {
        static const char *const FLAG[][2] = { { "CUDA", "CUDA" }, { "VULKAN", "Vulkan" }, { "HIPBLAS", "ROCm" }, { "HIP", "ROCm" } };
        while (fgets(line, sizeof line, f)) {
            const char *v = strstr(line, ":BOOL=");
            if (!v || !cmake_on(v + 6) || (strncmp(line, "SD_", 3) && strncmp(line, "GGML_", 5)))
                continue;
            const char *name = line + (line[0] == 'S' ? 3 : 5);
            if (!strncmp(name, "BACKEND_DL:", 11))
                dl = 1;
            for (size_t i = 0; i < sizeof FLAG / sizeof FLAG[0]; i++)
                if (!strncmp(name, FLAG[i][0], strlen(FLAG[i][0])) && name[strlen(FLAG[i][0])] == ':' &&
                    !strstr(out, FLAG[i][1])) {
                    size_t l = strlen(out);
                    snprintf(out + l, n - l, "%s%s", l ? ", " : "", FLAG[i][1]);
                    any = 1;
                }
        }
        fclose(f);
        if (!any && !dl)
            snprintf(out, n, "CPU");
        return;
    }
    char *argv[] = { "ldd", (char *) program, NULL }, *libs = NULL;    /* no build folder: what it's linked to */
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, &libs) == 0 && libs)
        snprintf(out, n, "%s", strstr(libs, "libcuda") ? "CUDA" : strstr(libs, "libvulkan") ? "Vulkan" :
                               strstr(libs, "libamdhip") ? "ROCm" : "");
    sx_run_free(libs);
}

const AiTested TESTED_LLAMA = { "llama.cpp", "6790357d", 1797129560, "https://github.com/ggml-org/llama.cpp", "GGML", 0 },
               TESTED_SD = { "stable-diffusion.cpp", "6e8dc5d", 1797866983, "https://github.com/leejet/stable-diffusion.cpp",
                             "SD", 1 },
               TESTED_WHISPER = { "whisper.cpp", "1cffd26", 1796912404, "https://github.com/ggml-org/whisper.cpp", "GGML", 0 };

void ai_tested_text(char *out, size_t n)
{
    const AiTested *all[] = { &TESTED_LLAMA, &TESTED_SD, &TESTED_WHISPER };
    /* TRANSLATORS: %s is slynx's version */
    int l = snprintf(out, n, _("slynx %s was tested with these versions."), sx_version()->version);
    for (size_t i = 0; i < sizeof all / sizeof *all && l > 0 && (size_t) l < n; i++) {
        const AiTested *t = all[i];
        char day[20];
        time_t when = t->time;
        struct tm tm;
        strftime(day, sizeof day, "%Y-%m-%d", gmtime_r(&when, &tm));
        l += snprintf(out + l, n - (size_t) l,
                      "\n\n%s %s, %s\n%s/tree/%s\n\n"
                      "mkdir -p ~/src && cd ~/src\n"
                      "git clone%s %s\n"
                      "cd %s\n"
                      "git fetch && git checkout %s%s\n"
                      "cmake -B build -D%s_VULKAN=ON -DCMAKE_BUILD_TYPE=Release\n"
                      "cmake --build build --config Release -j 8",
                      t->name, t->commit, day, t->url, t->commit, t->submodules ? " --recursive" : "", t->url, t->name,
                      t->commit, t->submodules ? " && git submodule update --init --recursive" : "", t->flags);
    }
    if (l > 0 && (size_t) l < n)
        snprintf(out + l, n - (size_t) l, "\n\n%s\n%s",
                 _("NVIDIA: -DGGML_CUDA=ON, for stable-diffusion.cpp -DSD_CUDA=ON, not VULKAN."),
                 _("Already downloaded: leave out the git clone line."));
}

int ai_server_line(const char *program, const AiTested *tested, char *out, size_t n)
{
    char built[40];
    int r = ai_server_parts(program, tested, out, n, built, sizeof built);
    size_t l = strlen(out);
    if (!strcmp(built, "CPU")) {
        /* TRANSLATORS: after an AI server's version, in red: it was built without CUDA or Vulkan */
        const char *w = _(" · built without a graphics card: much slower, see the Handbook (The graphics card)");
        snprintf(out + l, n - l, "%s", l || strncmp(w, " · ", 4) ? w : w + 4);      /* no version: no dot in front */
    }
    else if (*built)
        snprintf(out + l, n - l, "%s%s", l ? " · " : "", built);
    if (!*out && *built)
        snprintf(out, n, "%s", built);
    return r;
}

typedef struct {
    char path[PATH_MAX], commit[48], built[40];
    time_t mtime;
    off_t size;
    long time;                          /* its commit's; 0 not known */
} Known;

static const Known *known(const char *program)
{
    static Known K[6];
    char real[PATH_MAX];
    struct stat st;
    if (!program || !*program || !realpath(program, real) || stat(real, &st) != 0)
        return NULL;
    int k = 0;
    while (k < 6 && *K[k].path && strcmp(K[k].path, real))
        k++;
    if (k == 6)
        k = 0;
    if (strcmp(K[k].path, real) || K[k].mtime != st.st_mtime || K[k].size != st.st_size) {
        char tree[PATH_MAX], git[PATH_MAX];
        memset(&K[k], 0, sizeof K[k]);
        snprintf(K[k].path, sizeof K[k].path, "%s", real);
        K[k].mtime = st.st_mtime, K[k].size = st.st_size;
        tree_of(real, tree, sizeof tree);
        int has_git = *tree && sx_fits(git, "%s/.git", tree) && access(git, F_OK) == 0;
        commit_said(real, K[k].commit, sizeof K[k].commit);
        if (!*K[k].commit && has_git) {
            char *head[] = { "rev-parse", "--short", "HEAD", NULL }, *o = NULL;
            if (git_in(tree, head, &o) == 0 && o)
                snprintf(K[k].commit, sizeof K[k].commit, "%.*s", (int) strspn(o, "0123456789abcdef"), o);
            sx_run_free(o);
        }
        if (has_git && *K[k].commit) {
            char *when[] = { "show", "-s", "--format=%ct", K[k].commit, NULL }, *o = NULL;
            if (git_in(tree, when, &o) == 0 && o)
                K[k].time = atol(o);
            sx_run_free(o);
        }
        built_for(real, tree, K[k].built, sizeof K[k].built);
    }
    return &K[k];
}

void ai_built_for(const char *program, char *out, size_t n)
{
    static struct { char path[PATH_MAX], built[40]; time_t mtime; } K[6];
    static int next;
    char real[PATH_MAX], tree[PATH_MAX];
    struct stat st;
    *out = 0;
    if (!program || !*program || !realpath(program, real) || stat(real, &st) != 0)
        return;
    int k = 0;
    while (k < 6 && strcmp(K[k].path, real))
        k++;
    if (k == 6)
        k = next, next = (next + 1) % 6;
    if (strcmp(K[k].path, real) || K[k].mtime != st.st_mtime) {
        snprintf(K[k].path, sizeof K[k].path, "%s", real);
        K[k].mtime = st.st_mtime;
        tree_of(real, tree, sizeof tree);
        built_for(real, tree, K[k].built, sizeof K[k].built);
    }
    snprintf(out, n, "%s", K[k].built);
}

static int same_commit(const char *a, const char *b)    /* one may be longer */
{
    size_t al = strlen(a), bl = strlen(b);
    return al && bl && !strncmp(a, b, al < bl ? al : bl);
}

static int older(const Known *k, const AiTested *tested)
{
    return !*k->commit ? -1 : same_commit(k->commit, tested->commit) ? 0 : !k->time ? -1 : k->time < tested->time;
}

int ai_server_old(const char *program, const AiTested *tested)
{
    const Known *k = known(program);
    return k ? older(k, tested) : -1;
}

int ai_server_parts(const char *program, const AiTested *tested, char *out, size_t n, char *built_out, size_t bn)
{
    const Known *k = known(program);
    *out = 0;
    snprintf(built_out, bn, "%s", k ? k->built : "");
    if (!k || (!*k->commit && !*k->built))
        return 0;
    int old = older(k, tested);
    if (!*k->commit)
        *out = 0;
    else if (same_commit(k->commit, tested->commit))
        /* TRANSLATORS: an AI server's version under its field: "stable-diffusion.cpp 6e8dc5d, as tested" */
        snprintf(out, n, _("%s %s, as tested"), tested->name, k->commit);
    else if (old == 1)
        /* TRANSLATORS: in red: the program, its commit, the commit slynx was tested with */
        snprintf(out, n, _("%s %s · server too old, please update · tested with %s"), tested->name, k->commit, tested->commit);
    else if (old < 0)
        /* TRANSLATORS: the program, its commit, the commit slynx was tested with; which one is newer isn't known */
        snprintf(out, n, _("%s %s · age unknown · tested with %s"), tested->name, k->commit, tested->commit);
    else
        snprintf(out, n, _("%s %s · tested with %s"), tested->name, k->commit, tested->commit);
    return old == 1 || !strcmp(k->built, "CPU") ? 2 : 1;
}

/* ---- Pictures: sd-server ---- */
int pictures_found_server(char *out, size_t n) { return found_server("sd-server", "stable-diffusion.cpp", out, n); }

void pictures_server_path(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "sd-server");
    if (v && *v) {
        path_expand(v, out, n);
        return;
    }
    pictures_found_server(out, n);
}

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int pictures_found_models_dir(char *out, size_t n)
{
    char chat[1024];
    llama_models_dir(chat, sizeof chat);
    if (sx_fitsn(out, n, "%s/images", chat) && is_dir(out))
        return 1;
    path_expand("~/models/images", out, n);
    if (is_dir(out))
        return 1;
    *out = 0;
    return 0;
}

void pictures_models_dir(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "image-models");
    if (v && *v) {
        path_expand(v, out, n);
        return;
    }
    pictures_found_models_dir(out, n);
}

/* the files where picture models may be: the folder, and drives' images folders */
#define PIC_FILES 512
typedef struct {
    char path[PIC_FILES][1024];
    const char *name[PIC_FILES];    /* in path */
    int n;
} PicFiles;

static void add_files(PicFiles *f, const char *dir, int depth)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && f->n < PIC_FILES) {
        if (e->d_name[0] == '.')
            continue;
        char p[1024];
        if (!sx_fits(p, "%s/%s", dir, e->d_name))
            continue;
        if (is_dir(p)) {
            if (depth > 0)
                add_files(f, p, depth - 1);
        } else {
            snprintf(f->path[f->n], sizeof f->path[0], "%s", p);
            f->name[f->n] = strrchr(f->path[f->n], '/') + 1;
            f->n++;
        }
    }
    if (d)
        closedir(d);
}

/* folders called images (any case) at most depth levels under dir */
static void find_images_dirs(PicFiles *f, const char *dir, int depth)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char p[1024];
        if (!sx_fits(p, "%s/%s", dir, e->d_name) || !is_dir(p))
            continue;
        if (!strcasecmp(e->d_name, "images"))
            add_files(f, p, 2);
        else if (depth > 1)
            find_images_dirs(f, p, depth - 1);
    }
    if (d)
        closedir(d);
}

static const PicFiles *pic_files(void)
{
    static PicFiles f;
    static time_t when;
    static char was[1100];
    char dir[1024];
    pictures_models_dir(dir, sizeof dir);
    time_t now = time(NULL);
    if (when && now - when < 30 && !strcmp(was, dir))
        return &f;
    when = now;
    snprintf(was, sizeof was, "%s", dir);
    f.n = 0;
    if (*dir)
        add_files(&f, dir, 2);
    const char *user = getenv("USER");
    char media[300];
    for (int k = 0; k < 2 && user && *user && !strchr(user, '/'); k++) {
        snprintf(media, sizeof media, k ? "/media/%s" : "/run/media/%s", user);
        find_images_dirs(&f, media, 4);     /* the drive, then three levels in it */
    }
    return &f;
}

static int has(const char *name, const char *part)
{
    return strcasestr(name, part) != NULL;
}

static int model_file(const char *name)
{
    size_t l = strlen(name);
    return (l > 5 && !strcasecmp(name + l - 5, ".gguf")) || (l > 12 && !strcasecmp(name + l - 12, ".safetensors"));
}

/* a family: its diffusion model, its VAE and text encoder (by name), and how it's run */
typedef struct {
    const char *name;
    const char *model[3];           /* the diffusion model's name has one of these … */
    const char *vae[3];             /* the VAE: one of these and "vae" (or exactly vae_exact) */
    const char *vae_exact;
    const char *llm[4];             /* the text encoder: one of these */
    const char *opts;
    const char *dgl;                /* its script in data/dgl (faces painted again), NULL: painted the plain way */
} Recipe;

static const Recipe RECIPES[] = {
    { "Z-Image", { "z_image", "z-image", "zimage" }, { "z_image", "z-image", NULL }, "ae.safetensors",
      { "qwen3-4b", "qwen3_4b", NULL }, "--cfg-scale 1.0 --steps 8", "z-image.dgl" },
    /* Turbo before its big brother: 8 steps, with the noise levels it was trained on */
    { "Qwen-Image", { "qwen-image-2.1-turbo", "qwen_image_2.1_turbo", NULL }, { "qwen_image", "qwen-image", NULL }, NULL,
      { "qwen3vl", "qwen3-vl", NULL }, "--cfg-scale 1.0 --sampling-method euler --steps 8 --sigmas qwen-image-2.1-turbo",
      "qwen-image-turbo.dgl" },
    { "Qwen-Image", { "qwen_image", "qwen-image", NULL }, { "qwen_image", "qwen-image", NULL }, NULL,
      { "qwen3vl", "qwen3-vl", "qwen2.5-vl", "qwen2_5_vl" }, "--cfg-scale 6.0 --sampling-method euler --steps 40", "qwen-image.dgl" },
    { "FLUX.2", { "flux2", "flux.2", "flux-2" }, { "flux2", "flux.2", "flux-2" }, NULL,
      { "mistral-small", "mistral_small", NULL }, "--cfg-scale 1.0 --sampling-method euler --steps 28", NULL },
};

static int any_of(const char *name, const char *const *parts, int n)
{
    for (int i = 0; i < n && parts[i]; i++)
        if (has(name, parts[i]))
            return 1;
    return 0;
}

/* the best of the files for a part: in the model's own folder first */
static const char *pick(const PicFiles *f, const char *beside, int (*fits)(const Recipe *, const char *),
                        const Recipe *r)
{
    const char *any = NULL;
    size_t bl = strrchr(beside, '/') - beside;
    for (int i = 0; i < f->n; i++)
        if (model_file(f->name[i]) && fits(r, f->name[i])) {
            if (!strncmp(f->path[i], beside, bl) && f->path[i][bl] == '/')
                return f->path[i];
            if (!any)
                any = f->path[i];
        }
    return any;
}

static int fits_vae(const Recipe *r, const char *name)
{
    return (r->vae_exact && !strcasecmp(name, r->vae_exact)) || (has(name, "vae") && any_of(name, r->vae, 3));
}

static int fits_llm(const Recipe *r, const char *name)
{
    return any_of(name, r->llm, 4);
}

/* ---- Pictures: the DGL script ----
 * sd-server paints Z-Image & Qwen-Image through a script (data/dgl): the picture, then small faces painted
 * again. slynxsys fills in this machine's files and writes it into ~/.cache/slynx/dgl/<id>/slynx.dgl, the
 * server's --dgl-dir; slynxart & AIcoveSX fetch it from the server (on any machine) and fill in the
 * picture's numbers (art/paint.c). A file whose path can't stand in a DGL string: no script */
static int dgl_safe(const char *s)
{
    for (; s && *s; s++)
        if (*s == '"' || *s == '\\' || (unsigned char) *s < 0x20)
            return 0;
    return 1;
}

static char *read_all(const char *path)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return NULL;
    char *buf = NULL, chunk[4096];
    size_t len = 0, k;
    while ((k = fread(chunk, 1, sizeof chunk, f)) > 0) {
        char *b = realloc(buf, len + k + 1);
        if (!b) {
            free(buf);
            fclose(f);
            return NULL;
        }
        buf = b;
        memcpy(buf + len, chunk, k);
        len += k;
    }
    fclose(f);
    if (!buf)
        buf = calloc(1, 1);
    else
        buf[len] = 0;
    return buf;
}

char *dgl_fill(const char *s, const char *const *keys, const char *const *vals, int n)
{
    size_t cap = strlen(s) + 1, len = 0;
    for (int i = 0; i < n; i++)
        cap += strlen(vals[i]) * 4;     /* each key a few times at most */
    char *out = malloc(cap);
    if (!out)
        return NULL;
    while (*s) {
        const char *end = *s == '@' ? strchr(s + 1, '@') : NULL;
        int hit = -1;
        for (int i = 0; end && i < n && hit < 0; i++)
            if ((size_t) (end - s - 1) == strlen(keys[i]) && !strncmp(s + 1, keys[i], strlen(keys[i])))
                hit = i;
        const char *put = hit >= 0 ? vals[hit] : s;
        size_t pl = hit >= 0 ? strlen(put) : 1;
        if (len + pl + 1 > cap) {
            char *b = realloc(out, cap = (len + pl + 1) * 2);
            if (!b) {
                free(out);
                return NULL;
            }
            out = b;
        }
        memcpy(out + len, put, pl);
        len += pl;
        s = hit >= 0 ? end + 1 : s + 1;
    }
    out[len] = 0;
    return out;
}

/* the script for this model into dir (its --dgl-dir); 1 it's there */
static int write_dgl(const char *script, const char *id, const char *model, const char *vae, const char *llm,
                     const char *face, char *dir, size_t dn)
{
    char tpl[600], loras[1024], base[1024], path[1400], tmp[1500];
    tools_loras_dir(loras, sizeof loras);
    path_expand("~/.cache/slynx/dgl", base, sizeof base);
    if (!sx_fits(tpl, SLYNX_DATADIR "/dgl/%s", script) || !sx_fitsn(dir, dn, "%s/%s", base, id) ||
        !sx_fits(path, "%s/" PICTURES_DGL, dir) || !sx_fits(tmp, "%s.new", path) || !dgl_safe(model) ||
        !dgl_safe(vae) || !dgl_safe(llm) || !dgl_safe(face) || !dgl_safe(loras))
        return 0;
    char *t = read_all(tpl);
    if (!t)
        return 0;
    const char *keys[] = { "MODEL", "TEXT", "VAE", "FACE", "LORA_DIR" };
    const char *vals[] = { model, llm, vae, face ? face : "", loras };
    char *s = dgl_fill(t, keys, vals, 5), *old = read_all(path);
    free(t);
    int ok = s != NULL;
    if (ok && !(old && !strcmp(old, s))) {      /* written only when it changed */
        FILE *f = sx_mkdirs(dir, 0755) == 0 ? fopen(tmp, "we") : NULL;
        ok = f && fputs(s, f) >= 0;
        if (f && fclose(f) != 0)
            ok = 0;
        ok = ok && rename(tmp, path) == 0;
        if (!ok)
            unlink(tmp);
    }
    free(s);
    free(old);
    return ok;
}

int dgl_faces(const Tool *t)
{
    char base[1024], p[1400];
    if (!t || *t->remote || !*t->id || strchr(t->id, '/'))
        return -1;
    path_expand("~/.cache/slynx/dgl", base, sizeof base);
    char *s = sx_fits(p, "%s/%s/" PICTURES_DGL, base, t->id) ? read_all(p) : NULL;
    int r = !s ? -1 : !strstr(s, "face_path = \"\"");
    free(s);
    return r;
}

/* --model-dir for each folder the server reads models from (one inside another: the outer one does) */
static int model_dirs(const char *const *files, int n, char *out, size_t on)
{
    char dirs[4][1024];
    int nd = 0;
    *out = 0;
    for (int i = 0; i < n; i++) {
        if (!files[i] || !strrchr(files[i], '/'))
            continue;
        char d[1024];
        if (!sx_fitsn(d, sizeof d, "%.*s", (int) (strrchr(files[i], '/') - files[i]), files[i]))
            return 0;
        int known = 0;
        for (int k = 0; k < nd && !known; k++) {
            size_t kl = strlen(dirs[k]), dl = strlen(d);
            if (!strcmp(dirs[k], d) || (dl > kl && !strncmp(d, dirs[k], kl) && d[kl] == '/'))
                known = 1;
            else if (kl > dl && !strncmp(dirs[k], d, dl) && dirs[k][dl] == '/') {
                snprintf(dirs[k], sizeof dirs[k], "%s", d);        /* the outer one instead */
                known = 1;
            }
        }
        if (!known && nd < 4)
            snprintf(dirs[nd++], sizeof dirs[0], "%s", d);
    }
    for (int k = 0; k < nd; k++) {
        char q[2200];
        size_t l = strlen(out);
        if (!quoted(q, sizeof q, dirs[k]) || !sx_fitsn(out + l, on - l, " --model-dir %s", q))
            return 0;
    }
    return 1;
}

static int pictures_tools(Tool *t, int max)
{
    char server[1024];
    pictures_server_path(server, sizeof server);
    if (!*server || !is_exec(server))
        return 0;
    const PicFiles *f = pic_files();
    const char *face = NULL;
    for (int i = 0; i < f->n && !face; i++)
        if (!strcasecmp(f->name[i], "face_yolov8n.safetensors") && strstr(f->path[i], "/adetailer/"))
            face = f->path[i];
    int n = 0;
    for (int i = 0; i < f->n && n < max; i++) {
        const char *name = f->name[i];
        if (!model_file(name) || has(name, "vae"))
            continue;
        const Recipe *r = NULL;
        for (size_t k = 0; k < sizeof RECIPES / sizeof RECIPES[0] && !r; k++)
            if (any_of(name, RECIPES[k].model, 3) && !fits_llm(&RECIPES[k], name))
                r = &RECIPES[k];
        if (!r)
            continue;
        const char *vae = pick(f, f->path[i], fits_vae, r), *llm = pick(f, f->path[i], fits_llm, r);
        if (!vae || !llm)
            continue;                   /* not all three: not listed */
        Tool *x = &t[n];
        memset(x, 0, sizeof *x);
        char stem[200], qs[2200], qm[2200], qv[2200], ql[2200], qd[2200], dir[1100], dirs[1100] = "", dgl[1200] = "";
        snprintf(stem, sizeof stem, "%s", name);
        *strrchr(stem, '.') = 0;
        if (!sx_fitsn(x->id, sizeof x->id, "pictures-slynx-%s", stem) || !quoted(qs, sizeof qs, server) ||
            !quoted(qm, sizeof qm, f->path[i]) || !quoted(qv, sizeof qv, vae) || !quoted(ql, sizeof ql, llm))
            continue;
        const char *files[] = { f->path[i], vae, llm, face };
        if (r->dgl && write_dgl(r->dgl, x->id, f->path[i], vae, llm, face, dir, sizeof dir) &&
            quoted(qd, sizeof qd, dir) && model_dirs(files, 4, dirs, sizeof dirs))
            if (!sx_fitsn(dgl, sizeof dgl, " --dgl-dir %s%s", qd, dirs))
                *dgl = 0;               /* too long: painted the plain way */
        if (!sx_fitsn(x->start, sizeof x->start,
                      "exec %s --backend te=cpu --listen-ip 127.0.0.1 --listen-port %d --diffusion-model %s --vae %s "
                      "--llm %s --lora-model-dir \"$SLYNX_LORAS\"%s %s -s -1",
                      qs, PICTURES_PORT, qm, qv, ql, dgl, r->opts))
            continue;
        snprintf(x->title, sizeof x->title, "%s (%.100s)", r->name, stem);
        /* TRANSLATORS: a picture model's description: built by slynxsys from AI → Pictures */
        snprintf(x->desc, sizeof x->desc, _("sd-server with %.200s (AI → Pictures)"), name);
        snprintf(x->group, sizeof x->group, "AI helpers");
        if (!sx_fitsn(x->folder, sizeof x->folder, "%.*s", (int) (strrchr(f->path[i], '/') - f->path[i]), f->path[i]))
            snprintf(x->folder, sizeof x->folder, "~");     /* its model's folder (Open folder) */
        snprintf(x->address, sizeof x->address, "http://127.0.0.1:%d", PICTURES_PORT);
        x->stop_all = 1;
        x->not_with_model = 0;          /* together or in turns: by memory (gpufit.c, AI → Defaults) */
        x->built = 1;
        n++;
    }
    return n;
}

/* ---- Voice: S2 Pro through llama-server ---- */
void voice_server_path(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "voice-llama-server");
    if (v && *v)
        path_expand(v, out, n);
    else
        llama_server_path(out, n);
}

void voice_models_dir(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "voice-models");
    if (v && *v)
        path_expand(v, out, n);
    else
        llama_models_dir(out, n);
}

#define VOICE_CTX 4096          /* a clip of 30 s and the longest piece of text; without it the server takes what is free */

/* the mmproj, the audio part (it reads the clip and makes the sound), in RAM: 8 GB are too small for both files */
static int voice_mmproj_ram(void)
{
    const char *v = sx_setting_get("ai", "voice-mmproj");
    return v && !strcmp(v, "ram") ? 1 : v && !strcmp(v, "card") ? 0 : fit_small_card();
}

static int voice_tools(Tool *t, int max)
{
    char server[1024], dir[1024];
    voice_server_path(server, sizeof server);
    voice_models_dir(dir, sizeof dir);
    if (!*server || !is_exec(server) || !*dir)
        return 0;
    static PicFiles f;                  /* (the same list as for pictures: files, their names) */
    f.n = 0;
    add_files(&f, dir, 1);
    int n = 0;
    for (int i = 0; i < f.n && n < max; i++) {
        const char *name = f.name[i];
        size_t l = strlen(name);
        if (strncasecmp(name, "s2-pro", 6) || l < 5 || strcasecmp(name + l - 5, ".gguf"))
            continue;
        const char *mm = NULL;          /* its mmproj: beside it first */
        size_t bl = strrchr(f.path[i], '/') - f.path[i];
        for (int k = 0; k < f.n; k++)
            if (!strncasecmp(f.name[k], "mmproj", 6) && has(f.name[k], "s2-pro") &&
                (!mm || (!strncmp(f.path[k], f.path[i], bl) && f.path[k][bl] == '/')))
                mm = f.path[k];
        if (!mm)
            continue;
        Tool *x = &t[n];
        memset(x, 0, sizeof *x);
        char stem[200], qs[2200], qm[2200], qp[2200];
        snprintf(stem, sizeof stem, "%s", name);
        stem[l - 5] = 0;
        if (!sx_fitsn(x->id, sizeof x->id, "voice-slynx-%s", stem) || !quoted(qs, sizeof qs, server) ||
            !quoted(qm, sizeof qm, f.path[i]) || !quoted(qp, sizeof qp, mm) ||
            !sx_fitsn(x->start, sizeof x->start, "exec %s -m %s -mm %s --host 127.0.0.1 --port %d -ngl 999 -c %d%s", qs, qm, qp,
                      VOICE_PORT, VOICE_CTX, voice_mmproj_ram() ? " --no-mmproj-offload" : ""))
            continue;
        snprintf(x->title, sizeof x->title, "S2 Pro %.100s", strncasecmp(stem, "s2-pro-", 7) ? stem : stem + 7);
        /* TRANSLATORS: S2 Pro's description when slynxsys built it (AI → Voice) */
        snprintf(x->desc, sizeof x->desc, "%s", _("Voices with moods through llama-server. Personal use only (AI → Voice)."));
        snprintf(x->group, sizeof x->group, "AI helpers");
        if (!sx_fitsn(x->folder, sizeof x->folder, "%.*s", (int) (strrchr(f.path[i], '/') - f.path[i]), f.path[i]))
            snprintf(x->folder, sizeof x->folder, "~");     /* its model's folder (Open folder) */
        snprintf(x->address, sizeof x->address, "http://127.0.0.1:%d", VOICE_PORT);
        x->stop_all = 1;
        x->not_with_model = 0;          /* together or in turns: by memory (gpufit.c, AI → Defaults) */
        x->built = 1;
        n++;
    }
    return n;
}

/* ---- Search: SearXNG ---- */
static int is_searxng(const char *dir)
{
    char p[1100];
    return sx_fits(p, "%s/searx/webapp.py", dir) && access(p, R_OK) == 0;
}

int search_found_folder(char *out, size_t n)
{
    static const char *const WHERE[] = { "~/AI-tools/searxng", "~/src/searxng", "~/searxng",
                                         "/usr/local/searxng/searxng-src", NULL };
    for (int i = 0; WHERE[i]; i++) {
        path_expand(WHERE[i], out, n);
        if (is_searxng(out))
            return 1;
    }
    *out = 0;
    return 0;
}

void search_folder(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "searxng-folder");
    if (v && *v) {
        path_expand(v, out, n);
        return;
    }
    search_found_folder(out, n);
}

/* the folder holding the SearXNG folder ("" none) */
static void parent_of(const char *dir, char *out, size_t n)
{
    snprintf(out, n, "%s", dir);
    char *slash = strrchr(out, '/');
    if (slash && slash != out)
        *slash = 0;
    else
        *out = 0;
}

/* its Python environment's bin folder: beside it (searxng-env), in it (venv, .venv), or the install script's */
static int search_bin(const char *folder, char *out, size_t n)
{
    char up[1024], p[1200];
    parent_of(folder, up, sizeof up);
    const char *cand[5][2] = { { folder, "-env" }, { up, "/searxng-env" }, { folder, "/venv" }, { folder, "/.venv" },
                               { "/usr/local/searxng/searx-pyenv", "" } };
    for (int i = 0; i < 5; i++) {
        if (!*cand[i][0] || !sx_fitsn(out, n, "%s%s/bin", cand[i][0], cand[i][1]))
            continue;
        if (sx_fits(p, "%s/python3", out) && is_exec(p))
            return 1;
    }
    *out = 0;
    return 0;
}

int search_found_settings(char *out, size_t n)
{
    char folder[1024], up[1024];
    search_folder(folder, sizeof folder);
    parent_of(folder, up, sizeof up);
    if (*up && sx_fitsn(out, n, "%s/searxng-settings/settings.yml", up) && access(out, R_OK) == 0)
        return 1;
    snprintf(out, n, "/etc/searxng/settings.yml");
    if (access(out, R_OK) == 0)
        return 1;
    *out = 0;
    return 0;
}

void search_settings(char *out, size_t n)
{
    const char *v = sx_setting_get("ai", "searxng-settings");
    if (v && *v) {
        path_expand(v, out, n);
        return;
    }
    search_found_settings(out, n);
}

int search_json_on(const char *settings)
{
    FILE *f = fopen(settings, "re");
    if (!f)
        return -1;
    char line[512];
    int in = 0, on = 0, indent = 0;
    while (!on && fgets(line, sizeof line, f)) {
        int ind = (int) strspn(line, " ");
        char *v = line + ind;
        v[strcspn(v, "\r\n#")] = 0;
        if (!*v)
            continue;
        if (!strncmp(v, "formats:", 8)) {
            in = 1;
            indent = ind;
            continue;
        }
        if (in && ind <= indent && strncmp(v, "-", 1))
            in = 0;                     /* the next key: the list is over */
        if (in && !strncmp(v, "-", 1)) {
            v++;
            v += strspn(v, " ");
            size_t l = strcspn(v, " ");
            on = l == 4 && !strncmp(v, "json", 4);
        }
    }
    fclose(f);
    return on;
}

static int search_tools(Tool *t, int max)
{
    char folder[1024], bin[1100], settings[1024], py[1200], gr[1200];
    search_folder(folder, sizeof folder);
    if (max < 1 || !*folder || !is_searxng(folder) || !search_bin(folder, bin, sizeof bin))
        return 0;
    search_settings(settings, sizeof settings);
    if (!*settings || access(settings, R_OK) != 0)
        return 0;                       /* SearXNG won't start on its own defaults (no secret key) */
    char qs[2200], qp[2600], qg[2600];
    snprintf(py, sizeof py, "%s/python3", bin);
    snprintf(gr, sizeof gr, "%s/granian", bin);
    if (!quoted(qs, sizeof qs, settings) || !quoted(qp, sizeof qp, py) || !quoted(qg, sizeof qg, gr))
        return 0;
    Tool *x = &t[0];
    memset(x, 0, sizeof *x);
    snprintf(x->id, sizeof x->id, "searxng-slynx");
    int ok = is_exec(gr)
        ? sx_fitsn(x->start, sizeof x->start,
                   "SEARXNG_SETTINGS_PATH=%s SEARXNG_BIND_ADDRESS=127.0.0.1 SEARXNG_PORT=%d exec %s --interface wsgi "
                   "--host 127.0.0.1 --port %d --blocking-threads 4 searx.webapp:app", qs, SEARCH_PORT, qg, SEARCH_PORT)
        : sx_fitsn(x->start, sizeof x->start,
                   "SEARXNG_SETTINGS_PATH=%s SEARXNG_BIND_ADDRESS=127.0.0.1 SEARXNG_PORT=%d exec %s -m searx.webapp",
                   qs, SEARCH_PORT, qp);
    if (!ok)
        return 0;
    snprintf(x->title, sizeof x->title, "SearXNG");
    /* TRANSLATORS: SearXNG's description when slynxsys built it (AI → Search) */
    snprintf(x->desc, sizeof x->desc, "%s", _("SearXNG, found here (AI → Search)"));
    snprintf(x->group, sizeof x->group, "AI helpers");
    if (!sx_fitsn(x->folder, sizeof x->folder, "%s", folder))
        return 0;                       /* a cut folder would be another one */
    snprintf(x->address, sizeof x->address, "http://127.0.0.1:%d", SEARCH_PORT);
    x->stop_all = 1;
    x->built = 1;
    return 1;
}

int ai_built_tools(Tool *t, int max)
{
    int n = listen_tools(t, max);
    n += pictures_tools(t + n, max - n);
    n += voice_tools(t + n, max - n);
    return n + search_tools(t + n, max - n);
}
