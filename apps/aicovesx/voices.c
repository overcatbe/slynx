/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's voices, one folder each in its folder: <persona>/voices (it may have several; persona.txt
 * names the one it speaks with, "voice: Wizard"):
 *
 *   <name>/clip.wav     the voice to speak in: 15 to 30 s, mono, 16-bit (made by ffmpeg in the Voices
 *                       window, from a file or a recording)
 *   <name>/voice.txt    mood: warm, a bit amused     before every saying, in brackets
 *                       source: own voice            whose it is (required)
 *                       words: …                     what's said in the clip (optional)
 *                       from: Wizard1__en           the old voice profile it came from (optional)
 *
 * Before: one shared folder, ~/AIcoveSX/voices (voices_old_dir): a persona's voice is moved into
 * its own folder once (main.c). */
#define _GNU_SOURCE
#include "voices.h"
#include "persona.h"
#include "slynx.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

void voices_dir(const char *pdir, char *out, size_t n)
{
    snprintf(out, n, "%s/voices", pdir);
}

void voices_own_home(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx", x);
    else
        snprintf(out, n, "%s/.local/share/slynx", home ? home : "");
}

void voices_old_dir(char *out, size_t n)
{
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/AIcoveSX/voices", home ? home : "");
}

void voice_free_name(const char *pdir, const char *base, char *out, size_t n)
{
    char b[64];
    snprintf(b, sizeof b, "%s", *base && *base != '.' ? base : "Voice");
    for (char *c = b; *c; c++)
        if (*c == '/')
            *c = '-';
    char dir[1100], p[1300];
    voices_dir(pdir, dir, sizeof dir);
    for (int i = 1; i < 1000; i++) {
        snprintf(out, n, "%s_%d", b, i);
        if (!sx_fits(p, "%s/%s", dir, out) || access(p, F_OK) != 0)
            return;
    }
}

int voice_name_ok(const char *name)
{
    size_t l = strlen(name);
    if (!l || l >= 96 || name[0] == '.' || name[0] == ' ' || name[l - 1] == ' ')
        return 0;
    for (const char *c = name; *c; c++)
        if (*c == '/' || (unsigned char) *c < 32)
            return 0;
    return 1;
}

static int path_of(const char *pdir, const char *name, const char *file, char *out, size_t n)
{
    char dir[1100];
    voices_dir(pdir, dir, sizeof dir);
    return voice_name_ok(name) && sx_fitsn(out, n, "%s/%s%s%s", dir, name, *file ? "/" : "", file);
}

int voice_clip(const char *pdir, const char *name, char *out, size_t n)
{
    return path_of(pdir, name, "clip.wav", out, n) && access(out, R_OK) == 0;
}

double voice_wav_seconds(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    unsigned char b[4096];
    size_t n = fread(b, 1, sizeof b, f);
    struct stat st;
    long long size = fstat(fileno(f), &st) == 0 ? st.st_size : 0;
    fclose(f);
    if (n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4))
        return 0;
    uint32_t rate = 0;          /* bytes a second */
    for (size_t p = 12; p + 8 <= n;) {
        uint32_t sz = (uint32_t) b[p + 4] | (uint32_t) b[p + 5] << 8 | (uint32_t) b[p + 6] << 16 | (uint32_t) b[p + 7] << 24;
        if (!memcmp(b + p, "fmt ", 4) && sz >= 16 && p + 20 <= n)
            rate = (uint32_t) b[p + 16] | (uint32_t) b[p + 17] << 8 | (uint32_t) b[p + 18] << 16 | (uint32_t) b[p + 19] << 24;
        else if (!memcmp(b + p, "data", 4)) {
            long long data = size - (long long) (p + 8);
            if (sz < data)
                data = sz;
            return rate ? (double) data / rate : 0;
        }
        p += 8 + (size_t) sz + (sz & 1);
    }
    return 0;
}

void voice_txt_read(const char *path, Voice *v)
{
    FILE *f = fopen(path, "re");
    char line[1000];
    int in_section = 0;                 /* after a "[model]" line: that model's settings (voiceset.c) */
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        size_t ll = strlen(line);
        if (ll > 2 && line[0] == '[' && line[ll - 1] == ']')
            in_section = 1;
        if (in_section) {               /* a section and everything in it: kept as it is */
            size_t l = strlen(v->rest);
            int k = ll ? snprintf(v->rest + l, sizeof v->rest - l, "%s\n", line) : 0;
            if (k < 0 || (size_t) k >= sizeof v->rest - l)
                v->rest[l] = 0;
            continue;
        }
        char *colon = strchr(line, ':');
        if (!colon)
            continue;
        *colon = 0;
        const char *val = colon + 1 + (colon[1] == ' ');
        if (!strcmp(line, "mood"))
            snprintf(v->mood, sizeof v->mood, "%s", val);
        else if (!strcmp(line, "source"))
            snprintf(v->source, sizeof v->source, "%s", val);
        else if (!strcmp(line, "words"))
            snprintf(v->words, sizeof v->words, "%s", val);
        else if (!strcmp(line, "from"))
            snprintf(v->from, sizeof v->from, "%s", val);
        else if (*line) {               /* not ours: kept as it was */
            size_t l = strlen(v->rest);
            int k = snprintf(v->rest + l, sizeof v->rest - l, "%s: %s\n", line, val);
            if (k < 0 || (size_t) k >= sizeof v->rest - l)
                v->rest[l] = 0;         /* never half a line */
        }
    }
    if (f)
        fclose(f);
}

int voice_get(const char *pdir, const char *name, Voice *v)
{
    memset(v, 0, sizeof *v);
    char p[1000];
    if (!path_of(pdir, name, "voice.txt", p, sizeof p))
        return 0;
    snprintf(v->name, sizeof v->name, "%s", name);
    int txt = access(p, R_OK) == 0;
    voice_txt_read(p, v);
    char clip[1000];
    if (voice_clip(pdir, name, clip, sizeof clip))
        v->seconds = voice_wav_seconds(clip);
    return txt || v->seconds > 0;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const Voice *) a)->name, ((const Voice *) b)->name);
}

int voices_load(const char *pdir, Voice *v, int max)
{
    char dir[1100];
    voices_dir(pdir, dir, sizeof dir);
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max)
        if (voice_name_ok(e->d_name) && voice_get(pdir, e->d_name, &v[n]))
            n++;
    closedir(d);
    qsort(v, (size_t) n, sizeof *v, by_name);
    return n;
}

/* one line of voice.txt: a value on one line, whatever was typed */
static void put_line(FILE *f, const char *key, const char *val)
{
    if (!*val)
        return;
    fprintf(f, "%s: ", key);
    for (const char *c = val; *c; c++)
        fputc(*c == '\n' || *c == '\r' ? ' ' : *c, f);
    fputc('\n', f);
}

int voice_txt_write(const char *path, const Voice *v)
{
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%.1190s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;
    put_line(f, "mood", v->mood);
    put_line(f, "source", v->source);
    put_line(f, "words", v->words);
    put_line(f, "from", v->from);
    /* the lines it doesn't know; a blank line before each model's [section] */
    for (const char *r = v->rest; *r;) {
        size_t l = strcspn(r, "\n");
        if (l && r[0] == '[')
            fputc('\n', f);
        if (l)
            fprintf(f, "%.*s\n", (int) l, r);
        r += l + (r[l] == '\n');
    }
    if (fclose(f) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int voice_store(const char *pdir, const Voice *v, const char *old, const char *clip, char *msg, size_t mn)
{
    char dir[1000], p[1100];
    if (!voice_name_ok(v->name)) {
        snprintf(msg, mn, "%s", _("Give it a name (no / in it)."));
        return 0;
    }
    if (!*v->source) {
        snprintf(msg, mn, "%s", _("Say whose voice it is (Source)."));
        return 0;
    }
    path_of(pdir, v->name, "", dir, sizeof dir);
    if (old && *old && strcmp(old, v->name)) {          /* renamed: the folder moves */
        char was[1000];
        if (access(dir, F_OK) == 0) {
            snprintf(msg, mn, _("There's a voice called %s already."), v->name);
            return 0;
        }
        if (!path_of(pdir, old, "", was, sizeof was) || rename(was, dir) != 0) {
            snprintf(msg, mn, _("Couldn't rename it: %s"), strerror(errno));
            return 0;
        }
    } else if ((!old || !*old) && access(dir, F_OK) == 0) {
        snprintf(msg, mn, _("There's a voice called %s already."), v->name);
        return 0;
    }
    if (sx_mkdirs(dir, 0755) != 0) {
        snprintf(msg, mn, _("Can't make %s"), dir);
        return 0;
    }
    if (clip && *clip) {
        snprintf(p, sizeof p, "%s/clip.wav", dir);
        int err = rename(clip, p) == 0 ? 0 : errno;
        if (err == EXDEV) {             /* the clip was made on another drive: copied, then gone */
            unlink(p);
            if (!(err = persona_copy_file(clip, p)))
                unlink(clip);
        }
        if (err) {
            snprintf(msg, mn, _("Couldn't keep the clip: %s"), strerror(err));
            return 0;
        }
    }
    snprintf(p, sizeof p, "%s/voice.txt", dir);
    if (voice_txt_write(p, v) != 0) {
        snprintf(msg, mn, _("Couldn't write %s: %s"), p, strerror(errno));
        return 0;
    }
    snprintf(msg, mn, _("%s is saved."), v->name);
    return 1;
}

int voice_remove(const char *pdir, const char *name)
{
    char dir[1000];
    return path_of(pdir, name, "", dir, sizeof dir) && sx_trash(dir) == 0;
}

int voice_copy_in(const char *pdir, const char *pname, const char *vdir, char *name, size_t nn, char *msg,
                  size_t mn)
{
    char clip[1300], txt[1300], tmp[1100];
    *msg = 0;
    if (!sx_fits(clip, "%s/clip.wav", vdir) || !sx_fits(txt, "%s/voice.txt", vdir) || access(clip, R_OK) != 0 ||
        access(txt, R_OK) != 0) {
        snprintf(msg, mn, "%s", _("Not a voice: no clip.wav and voice.txt."));
        return 0;
    }
    Voice v;
    memset(&v, 0, sizeof v);
    voice_txt_read(txt, &v);
    if (!*v.source) {
        snprintf(msg, mn, "%s", _("It doesn't say whose voice it is: not taken."));
        return 0;
    }
    voice_free_name(pdir, pname, v.name, sizeof v.name);
    v.from[0] = 0;
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (c && *c == '/')
        snprintf(tmp, sizeof tmp, "%s/slynx/voice-copy.wav", c);
    else
        snprintf(tmp, sizeof tmp, "%s/.cache/slynx/voice-copy.wav", home ? home : "");
    sx_mkdirs_for(tmp, 0700);
    if (persona_copy_file(clip, tmp) != 0) {
        snprintf(msg, mn, _("Couldn't keep the clip: %s"), strerror(errno));
        return 0;
    }
    if (!voice_store(pdir, &v, "", tmp, msg, mn)) {
        unlink(tmp);
        return 0;
    }
    snprintf(name, nn, "%s", v.name);
    return 1;
}

void voice_persona_follows(const char *pdir, const char *was, const char *now)
{
    const char *id = strrchr(pdir, '/');
    Persona p;
    if (!*was || !*now || !id || !persona_load(id + 1, &p))
        return;
    if (!strcmp(p.voice, was)) {
        snprintf(p.voice, sizeof p.voice, "%s", now);
        persona_save(&p);
    }
    persona_free(&p);
}

void voices_sock_path(char *out, size_t n)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    if (run && *run)
        snprintf(out, n, "%s/aicovesx.sock", run);
    else
        snprintf(out, n, "/tmp/aicovesx-%u.sock", (unsigned) getuid());
}

void voices_tell_aicovesx(const char *pdir, const char *was, const char *now)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    voices_sock_path(a.sun_path, sizeof a.sun_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    char line[1400];
    int k = snprintf(line, sizeof line, "voice\t%s\t%s\t%s\n", pdir, was, now);
    if (connect(fd, (struct sockaddr *) &a, sizeof a) == 0 && k > 0 && (size_t) k < sizeof line &&
        write(fd, line, (size_t) k) != k) {
        /* nobody listening, or it went: AIcoveSX reads the folders anew when it starts */
    }
    close(fd);
}

