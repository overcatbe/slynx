/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Our lines in the user's crontab: read, ours replaced, written back; every other line stays as it is, empty ones too.
 * A crontab that can't be read is never written: taken for an empty one, all of the user's own lines would be gone.
 * Slackware's cron says "no crontab for you" and ends with 0, others with 1: only that sentence means there's none. */
#define _GNU_SOURCE
#include "slynx.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

/* what's in it, "" none yet; NULL: it couldn't be read */
static char *crontab_read(const char *file)
{
    char *out = NULL, *said = NULL, *text = NULL;
    if (file) {                             /* tests: a file instead */
        size_t cap = 0;
        FILE *f = fopen(file, "re");
        if (!f)
            return strdup("");
        if (getdelim(&text, &cap, 0, f) < 0) {      /* an empty one */
            free(text);
            text = strdup("");
        }
        fclose(f);
        return text;
    }
    char *argv[] = { "env", "LC_ALL=C", "crontab", "-l", NULL };
    int code = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out);
    if (code == 0 && out && *out && strncasecmp(out, "no crontab for ", 15))
        text = strdup(out);
    else if (code >= 0 && (code == 0 || !out || !*out)) {   /* nothing came: why? An error may end with 0 too */
        int again = sx_run(argv, NULL, NULL, SX_RUN_STDERR, &said);
        if (said && (strcasestr(said, "no crontab for ") || (again == 0 && !*said)))
            text = strdup("");
    }
    sx_run_free(out);
    sx_run_free(said);
    return text;
}

int sx_crontab_set(const char *mark, const char *lines, const char *file)
{
    char path[1100], *old, *now = NULL;
    size_t n = 0;
    int err = -1;
    /* AIcoveSX and slynxnews at the same moment: one after the other, or one's lines are lost */
    sx_config_path("slynx/crontab.lock", path, sizeof path);
    int lock = sx_mkdirs_for(path, 0700) == 0 ? open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600) : -1;
    if (lock >= 0)
        flock(lock, LOCK_EX);
    if (file && !*file)
        file = NULL;
    old = crontab_read(file);
    FILE *f = old ? open_memstream(&now, &n) : NULL;
    if (f) {
        for (const char *p = old; *p;) {
            size_t l = strcspn(p, "\n");
            if (!memmem(p, l, mark, strlen(mark)))
                fprintf(f, "%.*s\n", (int) l, p);
            p += l + (p[l] == '\n');
        }
        fputs(lines, f);
        if (fclose(f) == 0) {
            if (!strcmp(old, now))
                err = 0;                    /* as it is already: not touched */
            else if (file) {
                f = fopen(file, "we");
                err = f && fputs(now, f) >= 0 ? 0 : -1;
                if (f && fclose(f) != 0)
                    err = -1;
            } else {
                char *argv[] = { "crontab", "-", NULL };
                err = sx_run(argv, now, NULL, SX_RUN_QUIET, NULL) == 0 ? 0 : -1;
            }
        }
    }
    free(now);
    free(old);
    if (lock >= 0)
        close(lock);
    return err;
}
