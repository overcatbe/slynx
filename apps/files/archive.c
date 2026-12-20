/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Archives, as millerX has them: libarchive, no programs. Right click on archives: Extract here,
 * Extract to "name/" (several: each into a folder of its own); on anything: Compress…, a window
 * with the name, the kind (zip, tar.gz, tar.xz, tar.zst, 7z), where it goes, how hard it packs and,
 * for zip, a password (AES-256 or ZipCrypto). The work runs in a child of ours (ops_start_fn): the
 * window goes on, the line at the bottom says when it's done.
 *
 * Nothing lands outside where it's unpacked: no names from /, none with "..", no links that lead
 * out (libarchive's SECURE flags, and our own look at each name). What's there is never
 * overwritten: unpacked into a folder, the folder gets a free name ("name (2)"); unpacked here, a
 * file that's there stays and counts as not done.
 *
 * An encrypted zip: the job is a child of ours and can't ask halfway, so the asking comes first.
 * Each archive is looked at before the job starts; an encrypted zip gets its own password question,
 * tried on its first encrypted file (a wrong one asks again, Cancel leaves that archive out). An
 * encrypted 7z or rar libarchive can't open: one clear sentence, that archive left out. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <sys/stat.h>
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

/* the name after the last / */
static const char *base_of(const char *path)
{
    const char *b = strrchr(path, '/');
    return b && b[1] ? b + 1 : path;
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

static int extract_one(const char *archive, const char *dir, const char *password)
{
    struct archive *in = archive_read_new(), *out = archive_write_disk_new();
    archive_read_support_format_all(in);
    archive_read_support_filter_all(in);
    if (password)
        archive_read_add_passphrase(in, password);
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
    char **pw;                      /* its password (NULL: none); wiped in the parent once the child has them */
    int *skip;                      /* left out: Cancel at its password, or locked in a way we can't open */
    int n;
} Unpack;

static int unpack_job(void *data)
{
    Unpack *u = data;
    int failed = 0;
    for (int i = 0; i < u->n; i++) {
        if (u->skip[i])
            continue;
        if (ops_mkdirs(u->dirs[i]) != 0) {
            failed++;
            continue;
        }
        failed += extract_one(u->paths[i], u->dirs[i], u->pw[i]) != 0;
        if (u->pw[i])
            explicit_bzero(u->pw[i], strlen(u->pw[i]));
    }
    return failed;
}

static void ask_next(Unpack *u, int i);
/* ---- before the job: which archives are locked ---- */
enum { PROBE_PLAIN, PROBE_ZIP_LOCKED, PROBE_LOCKED_ELSEWHERE };

static int probe(const char *path)
{
    struct archive *a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);
    int kind = PROBE_PLAIN;
    if (archive_read_open_filename(a, path, 65536) != ARCHIVE_OK) {
        archive_read_free(a);
        return PROBE_PLAIN;             /* not readable at all: the job says so */
    }
    struct archive_entry *e;
    int r;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
        if (archive_entry_is_encrypted(e)) {
            kind = (archive_format(a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_ZIP ? PROBE_ZIP_LOCKED
                                                                                   : PROBE_LOCKED_ELSEWHERE;
            break;
        }
    }
    if (kind == PROBE_PLAIN && r != ARCHIVE_EOF && (archive_format(a) & ARCHIVE_FORMAT_BASE_MASK) != ARCHIVE_FORMAT_ZIP) {
        const char *s = archive_error_string(a);    /* 7z with its names locked too: only the error says it */
        if (archive_read_has_encrypted_entries(a) > 0 || (s && strstr(s, "ncrypt")))
            kind = PROBE_LOCKED_ELSEWHERE;
    }
    archive_read_free(a);
    return kind;
}

/* the password opens it: its first encrypted file read to the end (ZipCrypto's own check is one
 * byte, so a wrong password can pass it; the file's checksum at the end can't) */
static int password_works(const char *path, const char *pw)
{
    struct archive *a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);
    archive_read_add_passphrase(a, pw);
    int ok = 0;
    if (archive_read_open_filename(a, path, 65536) == ARCHIVE_OK) {
        struct archive_entry *e;
        while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
            if (!archive_entry_is_data_encrypted(e))
                continue;
            char buf[65536];
            la_ssize_t k;
            while ((k = archive_read_data(a, buf, sizeof buf)) > 0)
                ;
            ok = k == 0;
            explicit_bzero(buf, sizeof buf);
            break;
        }
    }
    archive_read_free(a);
    return ok;
}

static void start_unpack(Unpack *u)
{
    int left = 0, first = -1;
    for (int i = 0; i < u->n; i++)
        if (!u->skip[i])
            left++, first = first < 0 ? i : first;
    if (left) {
        char what[300];
        if (left == 1)
            snprintf(what, sizeof what, _("Extracting %s"), base_of(u->paths[first]));
        else
            snprintf(what, sizeof what, _("Extracting %d archives"), left);
        ops_start_fn(what, unpack_job, u);      /* the child has its own copy of all of it */
    }
    for (int i = 0; i < u->n; i++) {
        if (u->pw[i]) {
            explicit_bzero(u->pw[i], strlen(u->pw[i]));
            free(u->pw[i]);
        }
        free(u->paths[i]);
        free(u->dirs[i]);
    }
    free(u->pw);
    free(u->skip);
    free(u->paths);
    free(u->dirs);
    free(u);
}

typedef struct {
    Unpack *u;
    int i;
} Asking;

static void ask_password(Unpack *u, int i, int wrong);

static void password_answer(int button, const char *text, int ticked, void *data)
{
    (void) ticked;
    Asking *q = data;
    Unpack *u = q->u;
    int i = q->i;
    free(q);
    if (button != 1) {                  /* Cancel, Escape, ×: nothing of this one is unpacked */
        u->skip[i] = 1;
        ask_next(u, i + 1);
        return;
    }
    if (!text || !*text || !password_works(u->paths[i], text)) {
        ask_password(u, i, 1);
        return;
    }
    u->pw[i] = strdup(text);            /* ask.c wipes its own copy */
    ask_next(u, i + 1);
}

static void ask_password(Unpack *u, int i, int wrong)
{
    Asking *q = malloc(sizeof *q);
    q->u = u, q->i = i;
    char t[NAME_MAX + 200];
    if (wrong)
        /* TRANSLATORS: %s is the archive's file name */
        snprintf(t, sizeof t, _("That password is wrong for %s. Try again:"), base_of(u->paths[i]));
    else
        /* TRANSLATORS: %s is the archive's file name */
        snprintf(t, sizeof t, _("%s is encrypted.\nEnter its password:"), base_of(u->paths[i]));
    static const char *const B[] = { N_("Cancel"), N_("Extract") };
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    SxWindow *parent = files_window();
    sx_ask_full(parent->app, parent, _("Password"), t, B, 2, &o, password_answer, q);
}

/* the archives from i on: plain ones pass, a locked zip asks (and comes back here), one we can't
 * open is said and left out; past the last, the job starts */
static void ask_next(Unpack *u, int i)
{
    for (; i < u->n; i++) {
        int k = probe(u->paths[i]);
        if (k == PROBE_ZIP_LOCKED) {
            ask_password(u, i, 0);
            return;
        }
        if (k == PROBE_LOCKED_ELSEWHERE) {
            u->skip[i] = 1;
            char t[NAME_MAX + 300];
            /* TRANSLATORS: %s is the archive's file name (a 7z or rar with a password) */
            snprintf(t, sizeof t, _("%s is encrypted, and millerSX opens only encrypted zip files. Open it with "
                                    "7-Zip or another archive program (Open with…)."), base_of(u->paths[i]));
            static const char *const B[] = { N_("Close") };
            SxWindow *parent = files_window();
            sx_ask(parent->app, parent, _("Can't open it"), t, B, 1, NULL, NULL);
        }
    }
    start_unpack(u);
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
    Unpack *u = calloc(1, sizeof *u);       /* the child has its copy; ours goes once it's started */
    u->paths = calloc((size_t) n, sizeof *u->paths);
    u->dirs = calloc((size_t) n, sizeof *u->dirs);
    u->pw = calloc((size_t) n, sizeof *u->pw);
    u->skip = calloc((size_t) n, sizeof *u->skip);
    u->n = n;
    for (int i = 0; i < n; i++) {
        char dir[PATH_MAX], name[NAME_MAX + 1], to[PATH_MAX];
        dir_of(paths[i], dir, sizeof dir);
        if (into) {
            snprintf(to, sizeof to, "%s", into);
        } else if (own_folder) {
            stem(paths[i], name, sizeof name);
            if (!ops_free_name(to, sizeof to, dir, name))   /* no folder name fits: right here then */
                snprintf(to, sizeof to, "%s", dir);
        } else {
            snprintf(to, sizeof to, "%s", dir);
        }
        u->paths[i] = strdup(paths[i]);
        u->dirs[i] = strdup(to);
    }
    ask_next(u, 0);
}

/* ---- packing (in the child) ---- */
enum { F_ZIP, F_TGZ, F_TXZ, F_TZST, F_7Z, N_FORMATS };
static const char *const FORMAT_EXT[N_FORMATS] = { ".zip", ".tar.gz", ".tar.xz", ".tar.zst", ".7z" };
enum { L_NONE, L_FAST, L_NORMAL, L_BEST };          /* None: stored, only zip and 7z */
enum { E_AES256, E_ZIPCRYPTO };
enum { MIN_PASSWORD = 12 };                         /* characters, not bytes */

typedef struct {
    char **paths;
    int n, format, level, enc;
    char out[PATH_MAX];
    char password[1024];                            /* "" none; wiped in the parent once the child has it */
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
                ops_child_fail(src);
                failed++;
            } else {
                char buf[65536];
                ssize_t k;
                la_int64_t got = 0;
                while ((k = read(fd, buf, sizeof buf)) > 0) {
                    got += k;
                    if (archive_write_data(a, buf, (size_t) k) < 0)
                        break;
                }
                if (k || got < archive_entry_size(e)) {     /* not read to its end, or it ends too early */
                    ops_child_fail(src);
                    failed++;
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

/* Fast and Best as each packer counts: 1 and 9; zstd 1 and 19 (20 to 22 are its slow, memory
 * hungry "ultra" levels). Normal: nothing set, each format's own default */
static const char *level_value(int format, int level)
{
    if (level == L_FAST)
        return "1";
    if (level == L_BEST)
        return format == F_TZST ? "19" : "9";
    return NULL;
}

/* Cancel while packing: the half archive goes with it */
static const char *PACKING;

static void pack_stop(int sig)
{
    (void) sig;
    unlink(PACKING);
    ops_child_cancelled();
    _exit(1);
}

static int pack_job(void *data)
{
    Pack *p = data;
    struct archive *a = archive_write_new();
    int r;
    switch (p->format) {
    case F_ZIP: r = archive_write_set_format_zip(a); break;
    case F_TGZ: r = archive_write_set_format_pax_restricted(a); if (r == ARCHIVE_OK) r = archive_write_add_filter_gzip(a); break;
    case F_TXZ: r = archive_write_set_format_pax_restricted(a); if (r == ARCHIVE_OK) r = archive_write_add_filter_xz(a); break;
    case F_TZST: r = archive_write_set_format_pax_restricted(a); if (r == ARCHIVE_OK) r = archive_write_add_filter_zstd(a); break;
    default: r = archive_write_set_format_7zip(a); break;
    }
    const char *fname = p->format == F_ZIP ? "zip" : p->format == F_7Z ? "7zip" : NULL;  /* format or filter */
    const char *lv = level_value(p->format, p->level);
    if (r == ARCHIVE_OK && p->level == L_NONE && fname)
        r = archive_write_set_format_option(a, fname, "compression", "store");
    else if (r == ARCHIVE_OK && lv)
        r = fname ? archive_write_set_format_option(a, fname, "compression-level", lv)
                  : archive_write_set_filter_option(a, NULL, "compression-level", lv);
    if (r == ARCHIVE_OK && *p->password) {
        r = p->format != F_ZIP ? ARCHIVE_FATAL      /* never an archive without the password meant */
            : archive_write_set_format_option(a, "zip", "encryption", p->enc == E_ZIPCRYPTO ? "zipcrypt" : "aes256");
        if (r == ARCHIVE_OK)
            r = archive_write_set_passphrase(a, p->password);
    }
    explicit_bzero(p->password, sizeof p->password);   /* libarchive has its own copy now */
    int fd = r == ARCHIVE_OK ? open(p->out, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666) : -1;   /* a new one, ours */
    if (fd < 0 || archive_write_open_fd(a, fd) != ARCHIVE_OK) {
        archive_write_free(a);
        if (fd >= 0)
            close(fd), unlink(p->out);
        return 1;
    }
    PACKING = p->out;
    signal(SIGTERM, pack_stop);
    int failed = 0;
    for (int i = 0; i < p->n; i++)
        failed += add_tree(a, p->paths[i]) != 0;
    if (archive_write_close(a) != ARCHIVE_OK)
        failed++;
    archive_write_free(a);
    if (close(fd) != 0)
        failed++;
    signal(SIGTERM, SIG_DFL);               /* whole now: it stays */
    if (failed)
        unlink(p->out);                     /* half an archive is worse than none */
    return failed;
}

/* this libarchive can encrypt zips (built with a crypto library) */
static int can_encrypt(void)
{
    static int can = -1;
    if (can < 0) {
        struct archive *a = archive_write_new();
        can = archive_write_set_format_zip(a) == ARCHIVE_OK
              && archive_write_set_format_option(a, "zip", "encryption", "aes256") == ARCHIVE_OK;
        archive_write_free(a);
    }
    return can;
}

/* ---- the Compress window ----
 * Compress
 * Pack "photos" into an archive:
 * [ photos                    ] [ zip     v ]
 * Save in      ~/Pictures                [ Choose… ]
 * Compression  [ Normal v ]
 * Password     [ •••••••••••• ]
 * Repeat       [ •••••••••••• ]
 * Encryption   [ AES-256 v ]
 * <the hint: what's wrong, else what a password does>
 *                                   [ Cancel ] [ Compress ]
 * Checked as it's typed; Compress only when nothing is wrong, the window stays open till then and
 * nothing typed is lost. Format, level and encryption are kept for the session, never the password. */
typedef struct Cw {
    SxWindow *win;
    unsigned id;                        /* the folder chooser's answer finds its window by this */
    char **paths;
    int n;
    char dir[PATH_MAX];                 /* Save in */
    SxWidget *lead, *name, *format, *k_save, *save, *choose, *k_level, *level, *k_pw, *pw, *k_rep, *rep,
             *k_enc, *enc, *hint, *cancel, *go;
    int level_has_none;                 /* the level list starts with None (zip, 7z) */
    pid_t chooser;                      /* millersx --choose folder, running */
    struct Cw *next;
} Cw;

static Cw *OPEN;                        /* the Compress windows open */
static unsigned NEXT_ID = 1;
static int LAST_FORMAT = F_ZIP, LAST_LEVEL = L_NORMAL, LAST_ENC = E_AES256;   /* for the session */

static const char *const FORMATS[N_FORMATS] = { "zip", "tar.gz", "tar.xz", "tar.zst", "7z" };
/* TRANSLATORS: Compress window, how hard it packs: None = stored as they are (zip and 7z only) */
static const char *const LEVELS[] = { N_("None"), N_("Fast"), N_("Normal"), N_("Best") };
static const char *const ENCS[] = { "AES-256", "ZipCrypto" };

static int cw_level(Cw *c)
{
    return sx_dropdown_get(c->level) + (c->level_has_none ? 0 : 1);
}

/* the level list for this format: None only for zip and 7z; the level picked stays if it can */
static void cw_levels(Cw *c, int keep)
{
    int f = sx_dropdown_get(c->format), none = f == F_ZIP || f == F_7Z;
    if (keep == L_NONE && !none)
        keep = L_NORMAL;
    c->level_has_none = none;
    sx_dropdown_set_items(c->level, none ? LEVELS : LEVELS + 1, none ? 4 : 3, keep - (none ? 0 : 1));
}

static int utf8_chars(const char *s)
{
    int n = 0;
    for (; *s; s++)
        n += ((unsigned char) *s & 0xC0) != 0x80;
    return n;
}

/* path is a folder being packed, or inside one */
static int inside_sources(Cw *c, const char *dir)
{
    char rd[PATH_MAX];
    if (!realpath(dir, rd))
        return 0;
    for (int i = 0; i < c->n; i++) {
        struct stat st;
        char rs[PATH_MAX];
        if (lstat(c->paths[i], &st) != 0 || !S_ISDIR(st.st_mode) || !realpath(c->paths[i], rs))
            continue;
        size_t l = strlen(rs);
        if (!strcmp(rd, rs) || (!strncmp(rd, rs, l) && (rd[l] == '/' || !strcmp(rs, "/"))))
            return 1;
    }
    return 0;
}

/* what's wrong, in the hint; 1: nothing, Compress can go */
static int cw_check(Cw *c)
{
    char h[PATH_MAX + 200] = "";
    int ok = 1, f = sx_dropdown_get(c->format), zip = f == F_ZIP, crypt = can_encrypt();
    const char *name = sx_entry_get(c->name), *pw = sx_entry_get(c->pw), *rep = sx_entry_get(c->rep);
    /* off where no password can go, but never while they hold one: the hint asks to clear them */
    int off = (!zip || !crypt) && !*pw && !*rep;
    sx_widget_disable(c->pw, off);
    sx_widget_disable(c->rep, off);
    sx_widget_disable(c->enc, !zip || !crypt || !*pw);
    struct stat st;
    char full[PATH_MAX + NAME_MAX + 16];
    snprintf(full, sizeof full, "%s/%s%s", strcmp(c->dir, "/") ? c->dir : "", name, FORMAT_EXT[f]);
    if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) {
        snprintf(h, sizeof h, "%s", _("A name without / is needed."));
        ok = 0;
    } else if (stat(c->dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        snprintf(h, sizeof h, "%s", _("The folder to save in isn't there."));
        ok = 0;
    } else if (access(c->dir, W_OK) != 0) {
        snprintf(h, sizeof h, "%s", _("You may not write in the folder to save in."));
        ok = 0;
    } else if (inside_sources(c, c->dir)) {
        snprintf(h, sizeof h, "%s", _("It can't be saved inside what it packs: choose another folder."));
        ok = 0;
    } else if (strlen(full) >= PATH_MAX - 8) {      /* room for " (2)" too */
        snprintf(h, sizeof h, "%s", _("That name is too long for this folder."));
        ok = 0;
    } else if (lstat(full, &st) == 0) {
        /* TRANSLATORS: %s is the archive's file name, e.g. photos.zip */
        snprintf(h, sizeof h, _("%s is there already: another name?"), base_of(full));
        ok = 0;
    } else if ((*pw || *rep) && !zip) {
        snprintf(h, sizeof h, "%s", _("Only zip archives get a password here (clear the fields, or pick zip)."));
        ok = 0;
    } else if ((*pw || *rep) && !crypt) {
        snprintf(h, sizeof h, "%s", _("This libarchive can't encrypt (it was built without a crypto library)."));
        ok = 0;
    } else if (*pw && utf8_chars(pw) < MIN_PASSWORD) {
        snprintf(h, sizeof h, _("The password needs at least %d characters (%d now)."), MIN_PASSWORD, utf8_chars(pw));
        ok = 0;
    } else if ((*pw || *rep) && strcmp(pw, rep)) {
        snprintf(h, sizeof h, "%s", _("The two passwords aren't the same."));
        ok = 0;
    } else if (*pw) {
        snprintf(h, sizeof h, "%s", _("The contents are locked; the names and sizes inside stay visible."));
    } else if (zip && !crypt) {
        snprintf(h, sizeof h, "%s", _("No password: this libarchive was built without a crypto library."));
    }
    sx_label_set(c->hint, h);
    sx_widget_disable(c->go, !ok);
    return ok;
}

static void cw_show_dir(Cw *c)
{
    const char *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    char t[PATH_MAX + 2];
    if (hl > 1 && !strncmp(c->dir, home, hl) && (c->dir[hl] == '/' || !c->dir[hl]))
        snprintf(t, sizeof t, "~%s", c->dir + hl);
    else
        snprintf(t, sizeof t, "%s", c->dir);
    sx_label_set(c->save, t);
}

static void cw_changed(SxWidget *w, void *d)
{
    Cw *c = d;
    if (w == c->format)
        cw_levels(c, cw_level(c));
    cw_check(c);
}

static Cw *cw_find(unsigned id)
{
    for (Cw *c = OPEN; c; c = c->next)
        if (c->id == id)
            return c;
    return NULL;
}

static void chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a;
    Cw *c = cw_find((unsigned) (uintptr_t) d);
    if (!c)                             /* its window closed meanwhile */
        return;
    c->chooser = 0;
    sx_widget_disable(c->choose, 0);
    char folder[PATH_MAX] = "";
    struct stat st;
    if (code == 0 && out)
        snprintf(folder, sizeof folder, "%.*s", (int) strcspn(out, "\n"), out);
    if (*folder && stat(folder, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(c->dir, sizeof c->dir, "%s", folder);
        cw_show_dir(c);
    }
    cw_check(c);
}

/* Choose…: ourselves as the picker (millersx --choose folder), as Extract to… does */
static void cw_choose(SxWidget *w, void *d)
{
    Cw *c = d;
    if (c->chooser)
        return;
    char self[PATH_MAX];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    self[k > 0 ? k : 0] = 0;
    char *argv[] = { k > 0 ? self : "millersx", "--choose", "folder", c->dir, NULL };
    pid_t p = sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, chosen, (void *) (uintptr_t) c->id);
    if (p > 0) {
        c->chooser = p;
        sx_widget_disable(c->choose, 1);
    }
}

static void cw_go(Cw *c)
{
    if (!cw_check(c))
        return;
    Pack *p = calloc(1, sizeof *p);
    p->paths = c->paths, p->n = c->n;
    p->format = sx_dropdown_get(c->format);
    p->level = cw_level(c);
    p->enc = sx_dropdown_get(c->enc);
    if (p->format == F_ZIP)
        snprintf(p->password, sizeof p->password, "%s", sx_entry_get(c->pw));
    char name[NAME_MAX + 1];
    snprintf(name, sizeof name, "%s%s", sx_entry_get(c->name), FORMAT_EXT[p->format]);
    if (!ops_free_name(p->out, sizeof p->out, c->dir, name)) {   /* made meanwhile: "name (2)"; none fits */
        free(p);
        return;
    }
    LAST_FORMAT = p->format, LAST_LEVEL = p->level, LAST_ENC = p->enc;
    char what[NAME_MAX + 32];
    snprintf(what, sizeof what, _("Packing %s"), base_of(p->out));
    ops_start_fn(what, pack_job, p);    /* the child has its own copy of all of it */
    explicit_bzero(p->password, sizeof p->password);
    free(p);
    sx_window_close(c->win);            /* the paths go with the window */
}

static void cw_go_clicked(SxWidget *w, void *d)
{
    (void) w;
    cw_go(d);
}

static void cw_cancel(SxWidget *w, void *d)
{
    (void) d;
    sx_window_close(w->win);
}

static int cw_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) state;
    Cw *c = d;
    if (ks == XK_Escape) {
        sx_window_close(w);
        return 1;
    }
    /* Enter in a field: Compress (as the old question's Enter = zip); the lists keep theirs */
    if ((ks == XK_Return || ks == XK_KP_Enter) && (w->focus == c->name || w->focus == c->pw || w->focus == c->rep)) {
        cw_go(c);
        return 1;
    }
    return 0;
}

static void cw_layout(SxWindow *w, void *d)
{
    Cw *c = d;
    if (!c->go)
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 16), lh = sx_control_height(a), kw = sx_px(a, 120), gap = sx_px(a, 8),
        cw = w->w - 2 * pad, y = pad, fw = sx_px(a, 130), bw, bh;
    sx_widget_place(c->lead, pad, y, cw, lh);
    y += lh + gap;
    sx_widget_place(c->name, pad, y, cw - fw - gap, lh);
    sx_widget_place(c->format, pad + cw - fw, y, fw, lh);
    y += lh + gap * 2;
    sx_widget_size(c->choose, &bw, &bh);
    sx_widget_place(c->k_save, pad, y, kw, lh);
    sx_widget_place(c->save, pad + kw, y, cw - kw - bw - gap, lh);
    sx_widget_place(c->choose, pad + cw - bw, y, bw, lh);
    y += lh + gap;
    SxWidget *k[4] = { c->k_level, c->k_pw, c->k_rep, c->k_enc }, *v[4] = { c->level, c->pw, c->rep, c->enc };
    int vw[4] = { sx_px(a, 160), cw - kw, cw - kw, sx_px(a, 160) };
    for (int i = 0; i < 4; i++) {
        sx_widget_place(k[i], pad, y, kw, lh);
        sx_widget_place(v[i], pad + kw, y, vw[i], lh);
        y += lh + gap;
    }
    sx_widget_place(c->hint, pad, y, cw, lh);
    int x = w->w - pad;
    sx_widget_size(c->go, &bw, &bh);
    x -= bw;
    sx_widget_place(c->go, x, w->h - pad - lh, bw, lh);
    sx_widget_size(c->cancel, &bw, &bh);
    x -= bw + gap;
    sx_widget_place(c->cancel, x, w->h - pad - lh, bw, lh);
}

static void cw_gone(SxWindow *w, void *d)
{
    (void) w;
    Cw *c = d;
    if (c->chooser > 0)
        kill(-c->chooser, SIGTERM);     /* its answer has no window to go to */
    for (Cw **pp = &OPEN; *pp; pp = &(*pp)->next)
        if (*pp == c) {
            *pp = c->next;
            break;
        }
    files_free_paths(c->paths, c->n);
    free(c);
}

void arc_compress(char **paths, int n)
{
    if (n <= 0)
        return;
    SxWindow *parent = files_window();
    SxApp *a = parent->app;
    Cw *c = calloc(1, sizeof *c);
    c->paths = paths, c->n = n;         /* ours now */
    c->id = NEXT_ID++;
    dir_of(paths[0], c->dir, sizeof c->dir);
    c->next = OPEN, OPEN = c;
    c->win = sx_window_new(a, _("Compress"), 600, 440, 520, 420, NULL, cw_layout, c);
    XSetTransientForHint(a->dpy, c->win->win, parent->win);
    char name[NAME_MAX + 1], t[NAME_MAX + 200];
    if (n == 1) {
        stem(paths[0], name, sizeof name);
        /* TRANSLATORS: Compress window: Pack "photos" into an archive: */
        snprintf(t, sizeof t, _("Pack \"%s\" into an archive:"), base_of(paths[0]));
    } else {
        snprintf(name, sizeof name, "archive");
        snprintf(t, sizeof t, ngettext("Pack these %d into an archive:", "Pack these %d into an archive:",
                                       (unsigned long) n), n);
    }
    c->lead = sx_label_new(c->win, t, SX_LABEL_NORMAL);
    c->name = sx_entry_new(c->win, name, "");
    sx_entry_select(c->name, 0, -1);
    sx_entry_live(c->name, 1);
    sx_widget_on_change(c->name, cw_changed, c);
    c->format = sx_dropdown_new(c->win, FORMATS, N_FORMATS, LAST_FORMAT);
    sx_widget_on_change(c->format, cw_changed, c);
    /* TRANSLATORS: Compress window, row names */
    c->k_save = sx_label_new(c->win, _("Save in"), SX_LABEL_DIM);
    c->save = sx_label_new(c->win, "", SX_LABEL_NORMAL);
    cw_show_dir(c);
    c->choose = sx_button_new(c->win, _("Choose…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(c->choose, cw_choose, c);
    c->k_level = sx_label_new(c->win, _("Compression"), SX_LABEL_DIM);
    c->level = sx_dropdown_new(c->win, LEVELS, 4, L_NORMAL);
    sx_widget_on_change(c->level, cw_changed, c);
    c->k_pw = sx_label_new(c->win, _("Password"), SX_LABEL_DIM);
    c->pw = sx_entry_new(c->win, "", _("none: a normal zip"));
    sx_entry_secret(c->pw, 1);
    sx_entry_live(c->pw, 1);
    sx_widget_on_change(c->pw, cw_changed, c);
    c->k_rep = sx_label_new(c->win, _("Repeat"), SX_LABEL_DIM);
    c->rep = sx_entry_new(c->win, "", "");
    sx_entry_secret(c->rep, 1);
    sx_entry_live(c->rep, 1);
    sx_widget_on_change(c->rep, cw_changed, c);
    c->k_enc = sx_label_new(c->win, _("Encryption"), SX_LABEL_DIM);
    c->enc = sx_dropdown_new(c->win, ENCS, 2, LAST_ENC);
    sx_widget_on_change(c->enc, cw_changed, c);
    c->hint = sx_label_new(c->win, "", SX_LABEL_DIM);
    c->cancel = sx_button_new(c->win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(c->cancel, cw_cancel, c);
    c->go = sx_button_new(c->win, _("Compress"), SX_BUTTON_ACCENT);
    sx_widget_on_change(c->go, cw_go_clicked, c);
    cw_levels(c, LAST_LEVEL);
    c->win->on_key = cw_key;
    c->win->on_destroy = cw_gone;
    cw_check(c);
    sx_window_relayout(c->win);
    sx_window_focus(c->win, c->name);
}
