/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: folders sorted their own way, in millerX's format:
 * ~/.config/slynx/miller-sorting.conf, one line per folder:
 *   by <tab> reversed (0/1) <tab> path       (by: name, date, size, type)
 * Lines with a view field before the path (by <tab> reversed <tab> view <tab> path, slynx 0.0.5.1)
 * keep their order; the view is one setting for all folders now (SET.folder_details). Every other
 * folder is sorted by name. The natural directions are millerX's: date newest first, size largest
 * first; "reversed" turns them round. */
#include "files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    char *path;
    int by, reverse;
} Rule;

static Rule *R;
static int NR;
static time_t READ_AT;                  /* the file's mtime when read: read again if it changed */
static const char *BY[] = { "name", "date", "size", "type" };

static void file_of(char *out, size_t n)
{
    sx_config_path("slynx/miller-sorting.conf", out, n);
}

static void forget(void)
{
    for (int i = 0; i < NR; i++)
        free(R[i].path);
    free(R);
    R = NULL;
    NR = 0;
}

static void read_rules(void)
{
    char f[PATH_MAX];
    file_of(f, sizeof f);
    struct stat st;
    if (stat(f, &st) != 0) {
        forget();
        READ_AT = 0;
        return;
    }
    if (st.st_mtime == READ_AT && R)
        return;
    forget();
    READ_AT = st.st_mtime;
    FILE *fp = fopen(f, "r");
    if (!fp)
        return;
    char line[PATH_MAX + 64];
    while (fgets(line, sizeof line, fp)) {
        line[strcspn(line, "\n")] = 0;
        if (!*line || line[0] == '#')
            continue;
        char *by = strtok(line, "\t"), *rev = strtok(NULL, "\t"), *path = strtok(NULL, "");
        if (path && path[0] != '/') {       /* an old view field, then the path: passed over */
            char *tab = strchr(path, '\t');
            if (!tab)
                continue;
            path = tab + 1;
        }
        if (!by || !rev || !path || path[0] != '/')
            continue;
        for (int b = 0; b < 4; b++)
            if (!strcmp(by, BY[b])) {
                R = realloc(R, sizeof *R * (size_t) (NR + 1));
                R[NR++] = (Rule) { strdup(path), b, !strcmp(rev, "1") };
            }
    }
    fclose(fp);
}

static void save(void)
{
    char f[PATH_MAX], dir[PATH_MAX];
    file_of(f, sizeof f);
    snprintf(dir, sizeof dir, "%s", f);
    *strrchr(dir, '/') = 0;
    mkdir(dir, 0755);
    FILE *fp = fopen(f, "w");
    if (!fp)
        return;
    fprintf(fp, "# millerSX: folders sorted their own way (all others: by name)\n"
                "# by (name, date, size, type) <tab> reversed (0/1) <tab> folder\n");
    for (int i = 0; i < NR; i++)
        fprintf(fp, "%s\t%d\t%s\n", BY[R[i].by], R[i].reverse, R[i].path);
    fclose(fp);
    struct stat st;
    READ_AT = stat(f, &st) == 0 ? st.st_mtime : 0;
}

FolderSort sort_get(const char *path)
{
    read_rules();
    for (int i = 0; i < NR; i++)
        if (!strcmp(R[i].path, path))
            return (FolderSort) { R[i].by, R[i].reverse, SET.folder_details };
    return (FolderSort) { SORT_NAME, 0, SET.folder_details };
}

void sort_set(const char *path, FolderSort s)
{
    read_rules();
    for (int i = 0; i < NR; i++)
        if (!strcmp(R[i].path, path)) {
            free(R[i].path);
            R[i] = R[--NR];
            break;
        }
    if (s.by != SORT_NAME || s.reverse) {      /* by name, A to Z: normal, nothing to keep */
        R = realloc(R, sizeof *R * (size_t) (NR + 1));
        R[NR++] = (Rule) { strdup(path), s.by, s.reverse };
    }
    save();
}

const char *sort_describe(FolderSort s)
{
    switch (s.by) {
    /* TRANSLATORS: these follow "sorted by" in the status line */
    case SORT_DATE: return s.reverse ? _("date, oldest first") : _("date, newest first");
    case SORT_SIZE: return s.reverse ? _("size, smallest first") : _("size, largest first");
    case SORT_TYPE: return s.reverse ? _("type, Z to A") : _("type");
    default: return s.reverse ? _("name, Z to A") : _("name");
    }
}
