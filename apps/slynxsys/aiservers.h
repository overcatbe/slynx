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
