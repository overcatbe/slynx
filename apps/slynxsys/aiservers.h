/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The AI helpers slynxsys builds itself, without a tool file (aiservers.c) */
#ifndef SYS_AISERVERS_H
#define SYS_AISERVERS_H
#include "tools.h"
#include <stddef.h>

#define LISTEN_PORT 7881                /* the built whisper-servers: one runs at a time */
#define PICTURES_PORT 7863              /* the built sd-servers: one runs at a time */
#define SEARCH_PORT 8082                /* the built SearXNG */
#define VOICE_PORT 7874                 /* the built S2 Pro (llama-server): one runs at a time */
#define PICTURES_DGL "slynx.dgl"       /* a built sd-server's script (data/dgl, filled in): in its --dgl-dir */
/* s with each @KEY@ of keys replaced by the value beside it, malloc'd; other @ stay */
char *dgl_fill(const char *s, const char *const *keys, const char *const *vals, int n);
/* faces possible with this picture server: 1 yes, 0 no face detector, -1 not known (another machine, FLUX.2,
 * another image server) */
int dgl_faces(const Tool *t);
/* the versions this slynx was tested with (the Handbook's "The versions" names them too), each with its commit's
 * time: git show -s --format=%ct COMMIT. A server from before that is too old */
typedef struct AiTested {
    const char *name, *commit;
    long time;
    const char *url, *flags;            /* its git repository; what cmake gets for Vulkan */
    int submodules;
} AiTested;
extern const AiTested TESTED_LLAMA, TESTED_SD, TESTED_WHISPER;
/* a server program's line for its page: version against the tested one, what it was built for (Vulkan, CUDA,
 * CPU …). 0 nothing known, 1 a line, 2 a line in red (too old, or built without a graphics card) */
int ai_server_line(const char *program, const AiTested *tested, char *out, size_t n);
/* the same in two halves: the version (out, "" when not known) & what it's built for (Vulkan, CUDA, ROCm, CPU, "") */
int ai_server_parts(const char *program, const AiTested *tested, char *out, size_t n, char *built_out, size_t bn);
/* only what it's built for ("" not known): nothing is started, for gpufit.c */
void ai_built_for(const char *program, char *out, size_t n);
/* all three as a text to read & copy: version, date, address, the commands that build it (AI → Check → Tested versions) */
void ai_tested_text(char *out, size_t n);
/* 1 older than the tested one, 0 not, -1 not known (no source folder beside it) */
int ai_server_old(const char *program, const AiTested *tested);

int ai_built_tools(Tool *t, int max);   /* added to tools_load's */
/* Listen: whisper-server and its models (the setting, else found); "" none */
void listen_server_path(char *out, size_t n);
int listen_found_server(char *out, size_t n);           /* 1 found (PATH, or where it's usually built) */
void listen_models_dir(char *out, size_t n);
int listen_found_models_dir(char *out, size_t n);
int listen_models(char (*names)[200], int max);         /* its ggml-*.bin, by name */
int listen_english_only(const char *name);              /* a model that only listens to English ("….en.bin", or a tool's id "….en") */
/* Pictures: sd-server and the image models folder (the setting, else found); "" none */
void pictures_server_path(char *out, size_t n);
int pictures_found_server(char *out, size_t n);
void pictures_models_dir(char *out, size_t n);
int pictures_found_models_dir(char *out, size_t n);
/* Voice: the llama-server and the folder S2 Pro is in (the setting, else Chat's) */
void voice_server_path(char *out, size_t n);
void voice_models_dir(char *out, size_t n);
/* Search: SearXNG's folder and settings.yml (the setting, else found); "" none */
void search_folder(char *out, size_t n);
int search_found_folder(char *out, size_t n);
void search_settings(char *out, size_t n);
int search_found_settings(char *out, size_t n);
int search_json_on(const char *settings);       /* json in its formats: 1 yes, 0 no, -1 no file */
#endif
