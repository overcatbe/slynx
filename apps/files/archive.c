/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Archives, as millerX has them: libarchive, no programs. Right click on archives: Extract here,
 * Extract to "name/" (several: each into a folder of its own); on anything: Compress…, a name and
 * the kind (zip, tar.gz, tar.xz, 7z). The work runs in a child of ours (ops_start_fn): the window
 * goes on, the line at the bottom says when it's done.
 *
 * Nothing lands outside where it's unpacked: no names from /, none with "..", no links that lead
 * out (libarchive's SECURE flags, and our own look at each name). What's there is never
 * overwritten: unpacked into a folder, the folder gets a free name ("name (2)"); unpacked here, a
 * file that's there stays and counts as not done. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* longest first, so "x.tar.gz" loses ".tar.gz" and not just ".gz" */
static const char *const EXTS[] = {
    ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.lz", ".tar.lzma", ".tar.Z", ".tgz", ".tbz", ".tbz2",
    ".txz", ".tzst", ".tlz", ".tar", ".zip", ".7z", ".rar", ".cpio", ".iso", ".jar", ".cbz", ".cbr", ".epub", NULL
};

/* where its archive ending starts, in name; NULL: none */
static const char *ext_of(const char *name)
{
    size_t n = strlen(name);
    for (int i = 0; EXTS[i]; i++) {
        size_t e = strlen(EXTS[i]);
        if (n > e && !strcasecmp(name + n - e, EXTS[i]))
            return name + n - e;
    }
    return NULL;
}

int arc_is(const char *path)
{
    const char *b = strrchr(path, '/');
    return ext_of(b ? b + 1 : path) != NULL;
}

/* "photos.tar.gz" → "photos" */
static void stem(const char *path, char *out, size_t n)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    const char *e = ext_of(b);
    snprintf(out, n, "%.*s", (int) (e ? (size_t) (e - b) : strlen(b)), b);
    if (!*out)
        snprintf(out, n, "extracted");
}

static void dir_of(const char *path, char *out, size_t n)
{
    snprintf(out, n, "%s", path);
    char *s = strrchr(out, '/');
    if (s)
        *(s == out ? s + 1 : s) = 0;
}

/* relative, without "..": nothing may land outside */
static int safe_name(const char *name)
{
    if (!name || !*name || name[0] == '/')
        return 0;
    for (const char *p = name; *p;) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t) (e - p) : strlen(p);
        if (len == 2 && !strncmp(p, "..", 2))
            return 0;
        p += len + (e != NULL);
    }
    return 1;
}

/* ---- unpacking: one archive into dir (in the child) ---- */
static int copy_data(struct archive *in, struct archive *out)
{
    const void *buf;
    size_t size;
    la_int64_t off;
    int r;
    while ((r = archive_read_data_block(in, &buf, &size, &off)) == ARCHIVE_OK)
        if (archive_write_data_block(out, buf, size, off) != ARCHIVE_OK)
            return -1;
    return r == ARCHIVE_EOF ? 0 : -1;
}

static int extract_one(const char *archive, const char *dir)
{
    struct archive *in = archive_read_new(), *out = archive_write_disk_new();
    archive_read_support_format_all(in);
    archive_read_support_filter_all(in);
    archive_write_disk_set_options(out, ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_PERM | ARCHIVE_EXTRACT_NO_OVERWRITE |
                                            ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS |
                                            ARCHIVE_EXTRACT_SECURE_NOABSOLUTEPATHS);
    archive_write_disk_set_standard_lookup(out);
    int failed = 0;
    /* in the folder (we're a child of our own: as tar -C), the names stay relative, so libarchive's
     * no-absolute-paths check holds for every one of them */
    if (chdir(dir) != 0 || archive_read_open_filename(in, archive, 65536) != ARCHIVE_OK) {
        failed = 1;
        goto done;
    }
    struct archive_entry *e;
    int r;
    while ((r = archive_read_next_header(in, &e)) == ARCHIVE_OK) {
        const char *name = archive_entry_pathname(e);
        while (name && name[0] == '.' && name[1] == '/')
            name += 2;
        const char *hl = archive_entry_hardlink(e);    /* a hard link: inside too */
        if (!safe_name(name) || (hl && !safe_name(hl))) {
            failed++;
            continue;
        }
        archive_entry_set_pathname(e, name);
        /* never setuid or setgid: as root (millerSX opened as root) a file of uid 0 in the archive
         * would keep them, and anyone could start it as root. Sticky and the rwx stay */
        archive_entry_set_perm(e, archive_entry_perm(e) & 01777);
        if (archive_write_header(out, e) != ARCHIVE_OK) {
            failed++;
            continue;
        }
        if (archive_entry_size(e) > 0 && copy_data(in, out) != 0)
            failed++;
        archive_write_finish_entry(out);
    }
    if (r != ARCHIVE_EOF)
        failed++;
done:
    archive_read_free(in);
    archive_write_free(out);
    return failed;
}

typedef struct {
    char **paths;
    char **dirs;                    /* where each goes */
    int n;
} Unpack;

static int unpack_job(void *data)
{
    Unpack *u = data;
    int failed = 0;
    for (int i = 0; i < u->n; i++) {
        if (ops_mkdirs(u->dirs[i]) != 0) {
            failed++;
            continue;
        }
        failed += extract_one(u->paths[i], u->dirs[i]) != 0;
    }
    return failed;
}

static void extract(char **paths, int n, int own_folder, const char *into);

void arc_extract(char **paths, int n, int own_folder)
{
    extract(paths, n, own_folder, NULL);
}

/* Extract to…: every one into the folder picked (millerX 0.8.5) */
void arc_extract_into(char **paths, int n, const char *folder)
{
    extract(paths, n, 0, folder);
}

static void extract(char **paths, int n, int own_folder, const char *into)
{
    if (n <= 0)
        return;
    Unpack *u = calloc(1, sizeof *u);       /* the child has its copy; ours stays (small, once) */
    u->paths = calloc((size_t) n, sizeof *u->paths);
    u->dirs = calloc((size_t) n, sizeof *u->dirs);
    u->n = n;
    for (int i = 0; i < n; i++) {
        char dir[PATH_MAX], name[NAME_MAX + 1], to[PATH_MAX];
        dir_of(paths[i], dir, sizeof dir);
        if (into) {
            snprintf(to, sizeof to, "%s", into);
        } else if (own_folder) {
            stem(paths[i], name, sizeof name);
            ops_free_name(to, sizeof to, dir, name);
        } else {
            snprintf(to, sizeof to, "%s", dir);
        }
        u->paths[i] = strdup(paths[i]);
        u->dirs[i] = strdup(to);
    }
    char what[300];
    if (n == 1) {
        const char *b = strrchr(paths[0], '/');
        snprintf(what, sizeof what, _("Extracting %s"), b ? b + 1 : paths[0]);
    } else {
        snprintf(what, sizeof what, _("Extracting %d archives"), n);
    }
    ops_start_fn(what, unpack_job, u);
}

/* ---- packing (in the child) ---- */
enum { F_ZIP, F_TGZ, F_TXZ, F_TZST, F_7Z, N_FORMATS };
static const char *const FORMAT_EXT[N_FORMATS] = { ".zip", ".tar.gz", ".tar.xz", ".tar.zst", ".7z" };

typedef struct {
    char **paths;
    int n, format;
    char out[PATH_MAX];
} Pack;

/* one path, and what's in it, into the archive; names relative to its folder */
static int add_tree(struct archive *a, const char *path)
{
    char parent[PATH_MAX];
    dir_of(path, parent, sizeof parent);
    size_t skip = strcmp(parent, "/") ? strlen(parent) + 1 : 1;
    struct archive *disk = archive_read_disk_new();
    archive_read_disk_set_standard_lookup(disk);
    archive_read_disk_set_symlink_physical(disk);   /* links stay links, never followed out */
    int failed = 0;
    if (archive_read_disk_open(disk, path) != ARCHIVE_OK) {
        archive_read_free(disk);
        return 1;
    }
    struct archive_entry *e = archive_entry_new();
    int r;
    while ((r = archive_read_next_header2(disk, e)) == ARCHIVE_OK) {
        archive_read_disk_descend(disk);
        const char *src = archive_entry_sourcepath(e);
        if (src && strlen(src) > skip)
            archive_entry_set_pathname(e, src + skip);
        if (archive_write_header(a, e) != ARCHIVE_OK) {
            failed++;
            archive_entry_clear(e);
            continue;
        }
        if (archive_entry_filetype(e) == AE_IFREG && src) {
            int fd = open(src, O_RDONLY | O_CLOEXEC);
            if (fd < 0) {
                failed++;
            } else {
                char buf[65536];
                ssize_t k;
                while ((k = read(fd, buf, sizeof buf)) > 0)
                    if (archive_write_data(a, buf, (size_t) k) < 0) {
                        failed++;
                        break;
                    }
                close(fd);
            }
        }
        archive_entry_clear(e);
    }
    if (r != ARCHIVE_EOF)
        failed++;
    archive_entry_free(e);
    archive_read_close(disk);
    archive_read_free(disk);
    return failed;
}

static int pack_job(void *data)
{
    Pack *p = data;
    struct archive *a = archive_write_new();
    switch (p->format) {
    case F_ZIP: archive_write_set_format_zip(a); break;
    case F_TGZ: archive_write_set_format_pax_restricted(a); archive_write_add_filter_gzip(a); break;
    case F_TXZ: archive_write_set_format_pax_restricted(a); archive_write_add_filter_xz(a); break;
    case F_TZST: archive_write_set_format_pax_restricted(a); archive_write_add_filter_zstd(a); break;
    default: archive_write_set_format_7zip(a); break;
    }
    if (archive_write_open_filename(a, p->out) != ARCHIVE_OK) {
        archive_write_free(a);
        return 1;
    }
    int failed = 0;
    for (int i = 0; i < p->n; i++)
        failed += add_tree(a, p->paths[i]) != 0;
    if (archive_write_close(a) != ARCHIVE_OK)
        failed++;
    archive_write_free(a);
    if (failed)
        unlink(p->out);                     /* half an archive is worse than none */
    return failed;
}

static void compress_answer(int button, const char *text, void *data)
{
    Pack *p = data;
    if (button <= 0 || button > N_FORMATS || !text || !*text || strchr(text, '/')) {
        if (button > 0 && (!text || !*text || strchr(text, '/')))
            files_message(_("A name without / is needed."));
        files_free_paths(p->paths, p->n);
        free(p);
        return;
    }
    static const int KIND[] = { 0, F_7Z, F_TZST, F_TXZ, F_TGZ, F_ZIP };   /* the buttons, Cancel first */
    p->format = KIND[button];
    char dir[PATH_MAX], name[NAME_MAX + 1];
    dir_of(p->paths[0], dir, sizeof dir);
    snprintf(name, sizeof name, "%s%s", text, FORMAT_EXT[p->format]);
    ops_free_name(p->out, sizeof p->out, dir, name);
    char what[NAME_MAX + 32];
    const char *b = strrchr(p->out, '/');
    snprintf(what, sizeof what, _("Packing %s"), b ? b + 1 : p->out);
    ops_start_fn(what, pack_job, p);       /* p stays ours: the child has its copy */
}

void arc_compress(char **paths, int n)
{
    if (n <= 0)
        return;
    Pack *p = calloc(1, sizeof *p);
    p->paths = paths;                       /* ours now */
    p->n = n;
    char name[NAME_MAX + 1];
    if (n == 1)
        stem(paths[0], name, sizeof name);
    else
        snprintf(name, sizeof name, "archive");
    char text[200];
    snprintf(text, sizeof text, n == 1 ? _("Pack it into an archive named:") : _("Pack these %d into an archive named:"), n);
    /* the rightmost is Enter's: zip, which every system opens */
    static const char *const BUTTONS[] = { N_("Cancel"), "7z", "tar.zst", "tar.xz", "tar.gz", "zip" };
    ops_ask(_("Compress"), text, name, (int) strlen(name), BUTTONS, 6, compress_answer, p);
}
