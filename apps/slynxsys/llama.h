/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx's language models: their settings files and llama-server, started and stopped (llama.c) */
#ifndef SYS_LLAMA_H
#define SYS_LLAMA_H
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

#define LLAMA_PORT 8080             /* where chat programs find it: 127.0.0.1 only */

#define LLAMA_OPTIONS 4096                  /* a model's options line, with its end: read, shown, saved and started alike */

typedef struct {
    char id[96];                    /* its file's name without .txt */
    char name[128], desc[300], model[300], eyes[300], host[64], layers[32], options[LLAMA_OPTIONS];
    int present;                    /* its model file is there */
} Launcher;

void llama_models_dir(char *out, size_t n);     /* the models folder (the setting, else found, else ~/models) */
void llama_server_path(char *out, size_t n);    /* llama-server (the setting, else PATH, else found); "" none */
/* nothing set: found by looking where they usually are; 1 found */
int ai_found_program(const char *project, const char *prog, char *out, size_t n);  /* where it usually ends up; not PATH */
int llama_found_server(char *out, size_t n);
int llama_found_models_dir(char *out, size_t n);
void llama_launchers_dir(char *out, size_t n);  /* ~/.config/slynx/models */
void llama_launcher_path(const char *id, char *out, size_t n);
void llama_file(const char *f, char *out, size_t n);   /* a model or eyes file: relative ones in the models folder */
int llama_launchers_load(Launcher *l, int max); /* this machine's first, by name */
/* a llama-server of yours on LLAMA_PORT: its pid and model file; 0 none (one on another port is a
 * helper, such as the voice server, never the model) */
pid_t llama_running(char *model, size_t n);
void llama_log(char *out, size_t n);                    /* what the running one says (or the last one) */
int llama_running_line(char *out, size_t n);    /* its command line, a word a line; 0 none */
/* started on its own (no shell), its output into ~/.cache/slynx/llama-server.log; 1 started, else msg */
int llama_start(const Launcher *l, char *msg, int len);
int llama_start_file(const char *path, char *msg, int len);
int llama_stop(char *msg, int len);             /* 1 stopped (or nothing ran) */
int llama_ending(void);                         /* 1: the one that runs was told to stop and isn't gone yet */
int llama_stop_wait(char *msg, int len);        /* the same, and back when it's gone (10 s at most) */
/* the idle stop: a model nobody used for llama_idle_minutes (0: never) is stopped by a watcher
 * started with it; everything that uses the model calls llama_used */
void llama_used(void);
int llama_idle_minutes(void);
extern int llama_idle_for;                      /* its idle stop after this many minutes (0: the setting's) */
extern int llama_idle_watch;                    /* 0: the next start gets no idle stop here */

/* downloads (Find models, the voice server's files): curl in the background, file by file, going on
 * after a broken connection, each into dests[i].part, then checked against its SHA-256 (sums[i]; ""
 * not known: not checked) and moved; name: the job's (a repo). 1 started, else msg says why (one of the files is in a download already) */
void llama_download_dir(char *out, size_t n);   /* ~/.cache/slynx/downloads: one job file each */
int llama_download(const char *name, const char *const *urls, const char *const *dests, const long long *sizes,
                   const char *const *sums, int n, char *msg, int len);

enum { LLAMA_DL_STOPPED, LLAMA_DL_RUNNING, LLAMA_DL_PAUSED, LLAMA_DL_DONE };
#define LLAMA_DL_MAX 64
#define LLAMA_DL_DAMAGED 200            /* why: not what the server said it would be (DL_SCRIPT writes it) */
typedef struct {
    char job[1000];                 /* its job file: what the calls below take */
    char name[200];                 /* its first file's name */
    int files, state;
    int checking;                   /* running: a file is all there, its sum is being made */
    int why;                        /* stopped: curl's exit code (22 the server's no, 23 not written),
                                     * LLAMA_DL_DAMAGED, 0 unknown */
    long long have, total;          /* bytes */
    time_t started, finished;
    pid_t pid;                      /* its shell, 0 none */
} LlamaDownload;
int llama_downloads(LlamaDownload *d, int max); /* how many; the done ones last */
int llama_download_of(const char *dest, LlamaDownload *out);    /* the one, not done, with this file; 0 none */
void llama_download_pause(const char *job);
int llama_download_resume(const char *job, char *msg, int len); /* paused or stopped: goes on; else msg */
void llama_download_cancel(const char *job);    /* with its half files; a done one only leaves the list */

#endif
