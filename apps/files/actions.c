/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's own actions: one small text file each, as slynxsys's tools are:
 *
 *   ~/.config/slynx/actions/<id>.txt
 *     name: Collada → glTF
 *     files: *.dae
 *     command: collada2gltf %f
 *     terminal: on
 *
 * slynxsys writes them (Programs → millerSX → Actions), millerSX puts the ones that fit the files you
 * right-clicked at the bottom of its menu. %f becomes those files, %p their folder; a command with
 * neither gets the files at its end. The files never go into the command's text: sh gets them as its
 * arguments, so a file called x$(…).dae stays a name, however it is quoted, however long. */
#define _GNU_SOURCE
#include "actions.h"
#include "slynx.h"
#include <ctype.h>
#include <dirent.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char *actions_dir(void)
{
    static char d[1024];
    sx_config_path("slynx/actions", d, sizeof d);
    return d;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const FileAction *) a)->name, ((const FileAction *) b)->name);
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' '))
        s[--n] = 0;
}

/* a value into its field whole; 0 when it doesn't fit */
static int field(char *dst, size_t n, const char *v)
{
    size_t l = strlen(v);
    if (l >= n)
        return 0;
    memcpy(dst, v, l + 1);
    return 1;
}

int actions_load(FileAction *a, int max)
{
    DIR *d = opendir(actions_dir());
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcmp(e->d_name + l - 4, ".txt") || l - 4 >= sizeof a[0].id)
            continue;
        char p[1200];
        if (!sx_fits(p, "%s/%s", actions_dir(), e->d_name))
            continue;
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        FileAction x = { 0 };
        snprintf(x.id, sizeof x.id, "%.*s", (int) (l - 4), e->d_name);
        char line[1300];
        int bad = 0;                    /* a line longer than its field: the action is left out, never cut */
        while (fgets(line, sizeof line, f)) {
            if (!strchr(line, '\n') && !feof(f)) {
                bad = 1;
                int ch;
                while ((ch = fgetc(f)) != EOF && ch != '\n')
                    ;
                continue;
            }
            trim(line);
            char *c = strchr(line, ':');
            if (!c || line[0] == '#')
                continue;
            *c = 0;
            const char *v = c + 1 + (c[1] == ' ');
            if (!strcmp(line, "name"))
                bad |= !field(x.name, sizeof x.name, v);
            else if (!strcmp(line, "files"))
                bad |= !field(x.files, sizeof x.files, v);
            else if (!strcmp(line, "command"))
                bad |= !field(x.command, sizeof x.command, v);
            else if (!strcmp(line, "terminal"))
                x.terminal = !strcmp(v, "on") || !strcmp(v, "yes") || !strcmp(v, "true");
        }
        fclose(f);
        if (!bad && *x.name && *x.command)
            a[n++] = x;
    }
    closedir(d);
    qsort(a, (size_t) n, sizeof *a, by_name);
    return n;
}

/* a new one's file name: its name, small letters, digits and dashes; another number if it's taken */
static void new_id(const char *name, char *out, size_t n)
{
    char base[48];
    size_t k = 0;
    for (const char *s = name; *s && k < sizeof base - 1; s++) {
        unsigned char c = (unsigned char) *s;
        if (isalnum(c))
            base[k++] = (char) tolower(c);
        else if (k && base[k - 1] != '-')
            base[k++] = '-';
    }
    while (k && base[k - 1] == '-')
        k--;
    base[k] = 0;
    if (!*base)
        snprintf(base, sizeof base, "action");
    for (int i = 1; i < 1000; i++) {
        char p[1200];
        if (i == 1)
            snprintf(out, n, "%s", base);
        else
            snprintf(out, n, "%s-%d", base, i);
        if (sx_fits(p, "%s/%s.txt", actions_dir(), out) && access(p, F_OK) != 0)
            return;
    }
}

int action_save(FileAction *a)
{
    sx_mkdirs(actions_dir(), 0755);
    if (!*a->id)
        new_id(a->name, a->id, sizeof a->id);
    char p[1200], tmp[1300];
    if (!sx_fits(p, "%s/%s.txt", actions_dir(), a->id) || !sx_fits(tmp, "%s.new", p))
        return 0;
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# millerSX: an action of yours in its right-click menu (slynxsys → Programs → millerSX)\n"
               "name: %s\nfiles: %s\ncommand: %s\nterminal: %s\n",
            a->name, a->files, a->command, a->terminal ? "on" : "off");
    return fclose(f) == 0 && rename(tmp, p) == 0;
}

int action_delete(const FileAction *a)
{
    char p[1200];
    return sx_fits(p, "%s/%s.txt", actions_dir(), a->id) && unlink(p) == 0;
}

/* one name against the patterns, comma by comma, in any case */
static int name_fits(const char *files, const char *name)
{
    if (!*files)
        return 1;
    char pat[256];
    for (const char *s = files; *s;) {
        size_t l = strcspn(s, ",");
        while (l && *s == ' ')
            s++, l--;
        size_t e = l;
        while (e && s[e - 1] == ' ')
            e--;
        if (e && e < sizeof pat) {
            memcpy(pat, s, e);
            pat[e] = 0;
            if (fnmatch(pat, name, FNM_CASEFOLD) == 0)
                return 1;
        }
        s += l + (s[l] == ',');
    }
    return 0;
}

int action_fits(const FileAction *a, char *const *paths, int n)
{
    if (n < 1)
        return 0;
    for (int i = 0; i < n; i++) {
        const char *b = strrchr(paths[i], '/');
        if (!name_fits(a->files, b ? b + 1 : paths[i]))
            return 0;
    }
    return 1;
}

void action_folder(const char *path, char *dir, size_t dn)
{
    snprintf(dir, dn, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash)
        *(slash == dir ? slash + 1 : slash) = 0;
    else
        snprintf(dir, dn, ".");
}

/* %f and %p as the shell reads them where they stand: outside quotes "$@", inside "…" $@ (still one
 * word per file), inside '…' the quote closed around "$@" */
static const char *in_place(int what, int sq, int dq)
{
    if (what == 'f')
        return sq ? "'\"$@\"'" : dq ? "$@" : "\"$@\"";
    return sq ? "'\"${slynx_folder}\"'" : dq ? "${slynx_folder}" : "\"${slynx_folder}\"";
}

int action_script(const FileAction *a, char *out, size_t on)
{
    size_t k = 0;
#define PUT(str) do { size_t pl_ = strlen(str); if (k + pl_ >= on) return 0; memcpy(out + k, str, pl_); k += pl_; } while (0)
    PUT("slynx_folder=$1; shift; cd -- \"$slynx_folder\" || exit; ");
    if (a->terminal)
        PUT("{ ");
    int used = 0, sq = 0, dq = 0;
    for (const char *s = a->command; *s; s++) {
        if (s[0] == '%' && (s[1] == 'f' || s[1] == 'p')) {
            PUT(in_place(s[1], sq, dq));
            used = 1;
            s++;
            continue;
        }
        if (s[0] == '%' && s[1] == '%') {
            PUT("%");
            s++;
            continue;
        }
        char c[3] = { *s, 0, 0 };
        if (sq) {
            sq = *s != '\'';
        } else if (*s == '\\' && s[1]) {
            c[1] = *++s;                /* \x stays x, whatever x is */
        } else if (*s == '\'' && !dq) {
            sq = 1;
        } else if (*s == '"') {
            dq = !dq;
        }
        PUT(c);
    }
    if (!used)                          /* neither %f nor %p: the files at the end */
        PUT(" \"$@\"");
    if (a->terminal)                    /* as slynxsys's tools: the terminal stays until Enter */
        PUT("\n}; printf '\\n[finished - press Enter to close] '; read _");
#undef PUT
    out[k] = 0;
    return 1;
}
