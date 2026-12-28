/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The freedesktop thumbnail cache (~/.cache/thumbnails), shared with Thunar, millerX and every
 * file dialog: a picture's thumbnail is <bucket>/<md5 of its file:// URI>.png, and it counts only
 * while its Thumb::MTime is the file's modification time.
 *
 *   normal 128 px, large 256, x-large 512, xx-large 1024
 *
 * A missing one is made at the next bucket size, written to a temporary name and renamed (nobody
 * reads half a file), 0600 in 0700 folders, as the spec says. Only the workers call thumb_make:
 * it may run ffmpeg or pdftoppm. Nothing is ever made of files inside the cache itself. */
#define _GNU_SOURCE
#include "files.h"
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const struct {
    const char *dir;
    int px;
} BUCKETS[] = { { "normal", 128 }, { "large", 256 }, { "x-large", 512 }, { "xx-large", 1024 } };
#define N_BUCKETS 4

static void cache_root(char *out, size_t n)
{
    const char *x = getenv("XDG_CACHE_HOME");
    if (x && *x)
        snprintf(out, n, "%s/thumbnails", x);
    else
        snprintf(out, n, "%s/.cache/thumbnails", getenv("HOME") ? getenv("HOME") : "");
}

/* file:///… escaped exactly as GLib does it (g_filename_to_uri), so the names match theirs:
 * letters, digits and !$&'()*+,-./:=@_~ stay, everything else becomes %XX */
int thumb_uri(const char *path, char *out, size_t n)
{
    static const char keep[] = "!$&'()*+,-./:=@_~";
    size_t o = (size_t) snprintf(out, n, "file://");
    for (const unsigned char *s = (const unsigned char *) path; *s; s++) {
        if (o + 4 >= n)
            return 0;
        if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr(keep, *s))
            out[o++] = (char) *s;
        else
            o += (size_t) snprintf(out + o, n - o, "%%%02X", *s);
    }
    out[o] = 0;
    return 1;
}

static void md5_hex(const char *s, char out[33])
{
    unsigned char d[16];
    unsigned len = 0;
    EVP_Digest(s, strlen(s), d, &len, EVP_md5(), NULL);
    for (int i = 0; i < 16; i++)
        snprintf(out + 2 * i, 3, "%02x", d[i]);
}

/* a PNG's tEXt value (the chunks before the pixels), 1 when found */
static int png_text(const char *png, const char *key, char *out, size_t n)
{
    FILE *f = fopen(png, "rb");
    if (!f)
        return 0;
    unsigned char sig[8], h[8];
    int found = 0;
    if (fread(sig, 1, 8, f) == 8 && !memcmp(sig, "\x89PNG\r\n\x1a\n", 8)) {
        while (fread(h, 1, 8, f) == 8) {
            unsigned long len = (unsigned long) h[0] << 24 | (unsigned long) h[1] << 16 | (unsigned long) h[2] << 8 | h[3];
            if (!memcmp(h + 4, "IDAT", 4) || !memcmp(h + 4, "IEND", 4) || len > 65536)
                break;
            if (!memcmp(h + 4, "tEXt", 4)) {
                char buf[65537];
                if (fread(buf, 1, len, f) != len)
                    break;
                buf[len] = 0;
                size_t kl = strlen(buf);
                if (!strcmp(buf, key) && kl < len) {
                    snprintf(out, n, "%.*s", (int) (len - kl - 1), buf + kl + 1);
                    found = 1;
                    break;
                }
                fseek(f, 4, SEEK_CUR);
            } else {
                fseek(f, (long) len + 4, SEEK_CUR);
            }
        }
    }
    fclose(f);
    return found;
}

int thumb_bucket(int size)
{
    int k = 0;
    while (k < N_BUCKETS - 1 && BUCKETS[k].px < size)
        k++;
    return BUCKETS[k].px;
}

/* the file's thumbnail at least size big, valid for its modification time: 1, its path in out */
int thumb_cached(const char *path, int size, char *out, size_t n)
{
    struct stat st;
    char uri[PATH_MAX * 3], md5[33], root[PATH_MAX], mt[32], tm[64];
    if (stat(path, &st) != 0 || !thumb_uri(path, uri, sizeof uri))
        return 0;
    md5_hex(uri, md5);
    cache_root(root, sizeof root);
    snprintf(mt, sizeof mt, "%lld", (long long) st.st_mtime);
    for (int k = 0; k < N_BUCKETS; k++) {
        if (BUCKETS[k].px < size)
            continue;
        snprintf(out, n, "%s/%s/%s.png", root, BUCKETS[k].dir, md5);
        if (access(out, R_OK) == 0 && png_text(out, "Thumb::MTime", tm, sizeof tm) && !strcmp(tm, mt))
            return 1;
    }
    return 0;
}

/* the thumbnail made and saved (worker only): 1 and its path in out. Files inside the cache or a
 * cache that can't be written: a temporary file instead (*temp = 1: the reader deletes it). */
int thumb_make(const char *path, int size, char *out, size_t n, int *temp)
{
    *temp = 0;
    if (thumb_cached(path, size, out, n))
        return 1;
    int kind = sx_pic_kind(path);
    if (kind == SX_PIC_NONE)
        return 0;
    int k = 0;
    while (k < N_BUCKETS - 1 && BUCKETS[k].px < size)
        k++;
    int w, h;
    uint32_t *px = sx_pic_media(path, kind, BUCKETS[k].px, 8000, &w, &h);
    if (!px)
        return 0;
    struct stat st;
    char root[PATH_MAX], uri[PATH_MAX * 3], md5[33], dir[PATH_MAX], tmp[PATH_MAX], mt[32], sz[32];
    cache_root(root, sizeof root);
    int ok = 0;
    if (stat(path, &st) == 0 && strncmp(path, root, strlen(root)) && thumb_uri(path, uri, sizeof uri)) {
        md5_hex(uri, md5);
        /* ~/.cache/thumbnails/<bucket>, each part 0700 */
        snprintf(dir, sizeof dir, "%s", root);
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = 0;
            mkdir(dir, 0700);
            *slash = '/';
        }
        mkdir(root, 0700);
        if (!sx_fits(dir, "%s/%s", root, BUCKETS[k].dir))
            return 0;                           /* no place for it: no thumbnail (the icon then) */
        mkdir(dir, 0700);
        if (!sx_fits(tmp, "%s/.millersx-XXXXXX", dir))
            return 0;                       /* no room for a temporary file: no thumbnail (the icon then) */
        int fd = mkstemp(tmp);
        if (fd >= 0) {
            close(fd);
            snprintf(mt, sizeof mt, "%lld", (long long) st.st_mtime);
            snprintf(sz, sizeof sz, "%lld", (long long) st.st_size);
            const char *keys[] = { "Thumb::URI", "Thumb::MTime", "Thumb::Size", "Software" };
            const char *vals[] = { uri, mt, sz, "millersx" };
            snprintf(out, n, "%s/%s.png", dir, md5);
            if (sx_pic_save_png(tmp, px, w, h, keys, vals, 4) && chmod(tmp, 0600) == 0 && rename(tmp, out) == 0)
                ok = 1;
            else
                unlink(tmp);
        }
    }
    if (!ok) {                          /* not into the cache: a temporary picture */
        if (sx_pic_tmp_png(out, n)) {
            ok = sx_pic_save_png(out, px, w, h, NULL, NULL, 0);
            if (ok)
                *temp = 1;
            else
                unlink(out);
        }
    }
    free(px);
    return ok;
}
