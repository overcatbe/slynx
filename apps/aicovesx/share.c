/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona as one zip: to pass it on by hand, or for the persona market on slynx.org (all free; the
 * market hands out the same zips). Export… and Import… sit under "+ New" in the persona list.
 *
 *   Name/persona.txt        its prompt and settings; never the rights (files, machines,
 *                           machine-commands) or the model list (one machine's model names); its voice:
 *                           line only when the voice goes
 *   Name/picture.png        its face (or .jpg, .webp)
 *   Name/memory/…txt       the memories ticked (About me starts unticked: private)
 *   Name/modes/…txt         its modes, when ticked
 *   Name/lora/x.safetensors its LoRA, when it goes as the file; or only lora-url: and lora-sha256:
 *                           in persona.txt, when it's somewhere else (Hugging Face, a GitHub release)
 *   Name/knowledge/…        its own material, when ticked
 *   Name/jobs/…txt           its jobs, when ticked: paused, always
 *   Name/voice/clip.wav     its voice, when ticked and "my own or a made-up voice, I'm responsible" is
 *   Name/voice/voice.txt    too: its clip as it is (WAV, mono, 44.1 kHz, 16-bit, 5 to 30 s, 5 MB at
 *                           most: any voice server can clone from it) and its mood, source and words
 *
 * Export: a window with what goes (what's private or big starts unticked), Save as… (millerSX), the
 * zip made with zip, as the EPUB export. Import: unzip into a folder of its own (it refuses names that
 * climb out), only the files above taken and only plain ones (no links: a link could point anywhere),
 * a window shows what came, Import makes it a persona: Look only (the rights lines taken out again,
 * also from a hand-edited zip), a name that's taken gets (2), a LoRA into its own loras folder,
 * a LoRA by link downloaded only when ticked, checked against its SHA-256, only
 * .safetensors (other model files can run code). Jobs come paused: they'd run by themselves via cron
 * otherwise. A voice is checked again (5 to 30 s, 5 MB), made anew by ffmpeg (WAV only), kept in its voices
 * under a name that's free, its source saying which persona it came with. */
#define _GNU_SOURCE
#include "buf.h"
#include "share.h"
#include "../slynxsys/sys.h"
#include "face.h"
#include "voice.h"
#include "voices.h"
#include <dirent.h>
#include <errno.h>
#include <ftw.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define SHARE_VOICE_MB 5                /* a shared voice: its clip (5 to 30 s, as in Voices), 5 MB at most */
#define SHARE_VOICE_BYTES ((long long) SHARE_VOICE_MB * 1024 * 1024)

/* ---- what it says: AIcoveSX's strip at the bottom (share_on_tell) ---- */
static void (*TELL)(const char *text);

void share_on_tell(void (*tell)(const char *text))
{
    TELL = tell;
}

static void say(const char *text)
{
    if (TELL)
        TELL(text);
}

/* ---- small helpers ---- */
static int rm_one(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void) st; (void) flag; (void) ftw;
    remove(path);
    return 0;
}

static void rm_tree(const char *dir)    /* a temporary folder of ours, all of it (links not followed) */
{
    if (*dir)
        nftw(dir, rm_one, 16, FTW_DEPTH | FTW_PHYS);
}

static int tmp_dir(char *out, size_t n)
{
    const char *base = getenv("XDG_RUNTIME_DIR");
    snprintf(out, n, "%s/aicovesx-share-XXXXXX", base && *base ? base : "/tmp");
    return mkdtemp(out) ? 0 : -1;
}

static int plain_file(const char *path, long long *size)   /* a plain file, not a link */
{
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return 0;
    if (size)
        *size = st.st_size;
    return 1;
}

/* the plain files of a folder (no dot names): how many and how big */
static int folder_files(const char *dir, long long *bytes)
{
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int n = 0;
    long long sum = 0, sz;
    struct dirent *e;
    while ((e = readdir(d))) {
        char p[2200];
        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (plain_file(p, &sz))
            n++, sum += sz;
    }
    closedir(d);
    if (bytes)
        *bytes = sum;
    return n;
}

/* the plain files of from (no dot names, ending in end when given) into to */
static void copy_files(const char *from, const char *to, const char *end)
{
    DIR *d = opendir(from);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        char a[2200], b[2200];
        size_t l = strlen(e->d_name), el = end ? strlen(end) : 0;
        if (e->d_name[0] == '.' || (end && (l <= el || strcmp(e->d_name + l - el, end))))
            continue;
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        if (plain_file(a, NULL))
            persona_copy_file(a, b);
    }
    closedir(d);
}

static void size_text(long long b, char *out, size_t n)
{
    if (b >= 1024LL * 1024 * 1024)
        snprintf(out, n, "%.1f GB", b / 1073741824.0);
    else if (b >= 1024 * 1024)
        snprintf(out, n, "%lld MB", b / (1024 * 1024));
    else
        snprintf(out, n, "%lld KB", (b + 1023) / 1024);
}

/* a head line's key is this one, as jobs.c reads them: any case, spaces around it */
static int key_is(const char *l, size_t len, const char *key)
{
    const char *colon = memchr(l, ':', len);
    if (!colon)
        return 0;
    while (l < colon && isspace((unsigned char) *l))
        l++;
    while (colon > l && isspace((unsigned char) colon[-1]))
        colon--;
    return (size_t) (colon - l) == strlen(key) && !strncasecmp(l, key, strlen(key));
}

/* a job's text for somebody else: "paused: yes" on top, and no "post:" (into AIchatSX): both are the user's to
 * choose. The task, after the first empty line, stays as it is */
static char *job_paused(const char *text)
{
    static const char TOP[] = "paused: yes\n";
    char *o = malloc(strlen(text) + sizeof TOP);
    if (!o)
        return NULL;
    size_t k = sizeof TOP - 1;
    memcpy(o, TOP, k);
    for (const char *l = text; *l;) {
        size_t len = strcspn(l, "\n"), whole = len + (l[len] == '\n');
        if (strspn(l, " \t\r\f\v") >= len) {     /* the task begins */
            strcpy(o + k, l);
            return o;
        }
        if (!key_is(l, len, "paused") && !key_is(l, len, "post")) {
            memcpy(o + k, l, whole);
            k += whole;
        }
        l += whole;
    }
    o[k] = 0;
    return o;
}

static void jobs_copy_paused(const char *from, const char *to)
{
    DIR *d = opendir(from);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcmp(e->d_name + l - 4, ".txt"))
            continue;
        char a[2200], b[2200];
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        if (!plain_file(a, NULL))
            continue;
        char *t = file_text(a), *p = t ? job_paused(t) : NULL;
        if (p && sx_mkdirs_for(b, 0755) == 0)
            text_write(b, p);
        free(t);
        free(p);
    }
    closedir(d);
}

/* sha256sum's answer for a file, lower-case hex; 0 when it couldn't */
static int sha256_of(const char *path, char out[65])
{
    char *argv[] = { "sha256sum", (char *) path, NULL }, *o = NULL;
    int ok = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &o) == 0 && o && strlen(o) >= 64;
    if (ok) {
        memcpy(out, o, 64);
        out[64] = 0;
    }
    sx_run_free(o);
    return ok;
}

/* a head line "key: value" of a persona.txt's text ("" none) */
static void head_value(const char *text, const char *key, char *out, size_t n)
{
    *out = 0;
    size_t kl = strlen(key);
    for (const char *l = text; *l && *l != '\n';) {
        size_t len = strcspn(l, "\n");
        if (!strncmp(l, key, kl) && l[kl] == ':') {
            const char *v = l + kl + 1;
            while (*v == ' ')
                v++;
            snprintf(out, n, "%.*s", (int) (len - (size_t) (v - l)), v);
            return;
        }
        l += len + (l[len] == '\n');
    }
}

/* the head lines of a persona.txt that carry a LoRA's link (lora-url, lora-sha256) taken out of
 * "other" (in place): an export writes them anew, an import never keeps them */
static void drop_link_lines(char *other)
{
    if (!other || !*other)              /* nothing in it (it may be a literal "") */
        return;
    char *w = other;
    for (const char *l = other; *l;) {
        size_t len = strcspn(l, "\n");
        int drop = !strncmp(l, "lora-url:", 9) || !strncmp(l, "lora-sha256:", 12);
        size_t take = len + (l[len] == '\n');
        if (!drop) {
            memmove(w, l, take);
            w += take;
        }
        l += take;
    }
    *w = 0;
}

/* ==== Export ==== */
enum { LORA_NONE, LORA_FILE, LORA_LINK };

static struct {
    SysDialog *d;
    Persona p;
    int open, busy;
    SxWidget *pic, *mem[N_MEMORY], *lora, *url, *know, *modes, *jobs, *voice, *mine;
    char tmp[512], out[1200], lora_file[300];
    Voice v;                            /* its voice (Voices), when it has one with a clip */
} E;

static void ex_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    persona_free(&E.p);
    E.open = 0;
}

static void zipped(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out; (void) data;
    rm_tree(E.tmp);
    E.busy = 0;
    if (code == 0) {
        char line[1400];
        snprintf(line, sizeof line, _("Saved: %s"), E.out);
        say(line);
        if (E.open)
            sys_dialog_close(E.d);
    } else if (E.open) {
        sys_dialog_status(E.d, _("Couldn't make the zip (is zip installed?)."));
    }
}

static int ex_with_voice(void)
{
    return E.voice && sx_check_get(E.voice) && E.mine && sx_check_get(E.mine);
}

/* a voice clip that doesn't fit: what it says */
static void voice_misfit(char *out, size_t n)
{
    snprintf(out, n, _("Its voice clip doesn't fit (a WAV, %d to %d s, %d MB at most): left out."),
             VOICE_MIN_SECONDS, VOICE_MAX_SECONDS, SHARE_VOICE_MB);
}

/* its voice into the zip's folder: its clip as it is, and its voice.txt */
static int ex_voice(const char *base)
{
    char clip[1100], to[1100], txt[1100];
    long long sz = 0;
    snprintf(to, sizeof to, "%.1000s/voice/clip.wav", base);
    snprintf(txt, sizeof txt, "%.1000s/voice/voice.txt", base);
    if (!voice_clip(E.p.dir, E.v.name, clip, sizeof clip) || !plain_file(clip, &sz)) {
        sys_dialog_status(E.d, _("Its voice clip isn't there."));
        return 0;
    }
    if (sz > SHARE_VOICE_BYTES || E.v.seconds < VOICE_MIN_SECONDS || E.v.seconds > VOICE_MAX_SECONDS + 0.05) {
        char m[300];
        voice_misfit(m, sizeof m);
        sys_dialog_status(E.d, m);
        return 0;
    }
    Voice v = E.v;
    v.from[0] = 0;                      /* an old profile's name here: nothing for anyone else */
    if (sx_mkdirs_for(to, 0755) != 0 || persona_copy_file(clip, to) != 0 || voice_txt_write(txt, &v) != 0) {
        sys_dialog_status(E.d, _("Couldn't write its voice."));
        return 0;
    }
    return 1;
}

/* the persona's folder for the zip, in tmp/<id>: only what's ticked, never its rights */
static int ex_build(SxApp *app)
{
    const Persona *p = &E.p;
    char base[900], a[2400], b[2400];
    if (tmp_dir(E.tmp, sizeof E.tmp))
        return 0;
    snprintf(base, sizeof base, "%s/%s", E.tmp, p->id);
    if (sx_mkdirs(base, 0755))
        return 0;
    int lora = E.lora ? sx_dropdown_get(E.lora) : LORA_NONE;
    char url[1024] = "", sha[65] = "", lp[1400] = "", ld[1100];
    persona_loras_dir(p->dir, ld, sizeof ld);
    snprintf(lp, sizeof lp, "%s/%s", ld, E.lora_file);
    if (lora == LORA_LINK) {
        snprintf(url, sizeof url, "%s", E.url ? sx_entry_get(E.url) : "");
        sx_trim(url);
        if (strncmp(url, "https://", 8) || !strstr(url, ".safetensors")) {
            sys_dialog_status(E.d, _("The link must be https://… and end in .safetensors."));
            return 0;
        }
        if (!sha256_of(lp, sha)) {
            sys_dialog_status(E.d, _("Its LoRA file isn't in the LoRA folder: no checksum for the link."));
            return 0;
        }
    }
    /* persona.txt: the same, less the rights, the model list and (unless it goes) the voice */
    Persona c = *p;
    snprintf(c.dir, sizeof c.dir, "%s", base);
    c.files[0] = c.machines[0] = c.models[0] = c.pictures_server[0] = c.voice_server[0] = 0;   /* this machine's */
    if (!ex_with_voice())
        c.voice[0] = 0;
    c.machine_commands = c.mail = c.news = 0;
    c.look[0] = 0;                      /* looks don't go along: it paints with its LoRA there */
    if (lora == LORA_NONE)
        c.lora[0] = 0;
    char *other = strdup(p->other);     /* without a link it had before: a new one, or none */
    if (!other)
        return 0;
    drop_link_lines(other);
    c.other = other;
    char *with = NULL;
    if (lora == LORA_LINK && asprintf(&with, "%slora-url: %s\nlora-sha256: %s\n", other, url, sha) > 0)
        c.other = with;
    int err = persona_save(&c);
    free(other);
    free(with);
    if (err)
        return 0;
    if (*p->picture && sx_check_get(E.pic)) {
        const char *ext = strrchr(p->picture, '.');
        snprintf(b, sizeof b, "%s/picture%s", base, ext ? ext : ".png");
        persona_copy_file(p->picture, b);
    }
    for (int i = 0; i < N_MEMORY; i++)
        if (E.mem[i] && sx_check_get(E.mem[i])) {
            snprintf(a, sizeof a, "%s/memory/%s.txt", p->dir, MEMORY_FILES[i]);
            snprintf(b, sizeof b, "%s/memory/%s.txt", base, MEMORY_FILES[i]);
            persona_copy_file(a, b);
        }
    if (lora == LORA_FILE) {
        snprintf(b, sizeof b, "%s/lora/%s", base, E.lora_file);
        persona_copy_file(lp, b);
    }
    if (E.modes && sx_check_get(E.modes)) {
        snprintf(a, sizeof a, "%s/modes", p->dir);
        snprintf(b, sizeof b, "%s/modes", base);
        copy_files(a, b, ".txt");
    }
    if (E.know && sx_check_get(E.know)) {
        snprintf(a, sizeof a, "%s/knowledge", p->dir);
        snprintf(b, sizeof b, "%s/knowledge", base);
        copy_files(a, b, NULL);
    }
    if (E.jobs && sx_check_get(E.jobs)) {
        snprintf(a, sizeof a, "%s/jobs", p->dir);
        snprintf(b, sizeof b, "%s/jobs", base);
        jobs_copy_paused(a, b);
    }
    if (ex_with_voice() && !ex_voice(base))
        return 0;
    unlink(E.out);                      /* zip would add to one that's there (millerSX asked) */
    char *argv[] = { "zip", "-r", "-q", E.out, (char *) p->id, NULL };
    if (sx_run_async(app, argv, NULL, E.tmp, SX_RUN_QUIET, zipped, NULL) < 0)
        return 0;
    return 1;
}

static void saved_as(SxApp *app, int code, const char *out, void *data)
{
    (void) data;
    E.busy = 0;
    char path[1200];
    snprintf(path, sizeof path, "%s", out ? out : "");
    path[strcspn(path, "\r\n")] = 0;
    if (code != 0 || !*path || !E.open)
        return;                         /* cancelled */
    snprintf(E.out, sizeof E.out, "%s", path);
    size_t l = strlen(E.out);
    if (l < 4 || strcasecmp(E.out + l - 4, ".zip"))
        sx_add_ending(E.out, sizeof E.out, ".zip");
    E.busy = 1;
    sys_dialog_status(E.d, _("Packing…"));
    if (!ex_build(app)) {
        rm_tree(E.tmp);
        E.busy = 0;
    }
}

static void save_as(SxWidget *w, void *data)
{
    (void) data;
    if (E.busy)
        return;
    if (E.voice && sx_check_get(E.voice) && !sx_check_get(E.mine)) {
        sys_dialog_status(E.d, _("Tick that the voice is yours or made up."));
        return;
    }
    const char *home = getenv("HOME");
    char name[200];
    snprintf(name, sizeof name, "%s.zip", E.p.name);
    char *argv[] = { "millersx", "--choose", "save", name, (char *) (home ? home : "/"), NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, SX_RUN_QUIET, saved_as, NULL) >= 0)
        E.busy = 1;
}

static void lora_changed(SxWidget *w, void *data)
{
    (void) data;
    if (E.url)
        sx_widget_disable(E.url, sx_dropdown_get(w) != LORA_LINK);
}

static void voice_ticked(SxWidget *w, void *data)
{
    (void) data;
    int on = sx_check_get(w);
    if (!on)
        sx_check_set(E.mine, 0);
    sx_widget_disable(E.mine, !on);
}

void share_export_open(const Persona *src)
{
    if (E.open) {
        sys_dialog_raise(E.d);
        return;
    }
    memset(&E, 0, sizeof E);
    if (!persona_load(src->id, &E.p))
        return;
    char title[200];
    snprintf(title, sizeof title, _("Export %s"), E.p.name);
    E.d = sys_dialog_new(title, NULL, 420, 390, ex_gone, NULL);
    if (!E.d) {
        persona_free(&E.p);
        return;
    }
    E.open = 1;
    SysForm *f = sys_dialog_form(E.d);
    SxWindow *win = form_window(f);
    form_full_width(f);
    form_heading(f, N_("Include"));
    SxWidget *always = sx_toggle_new(win, _("Prompt and settings"), 1);
    sx_widget_disable(always, 1);       /* always: it's the persona */
    form_wide(f, always);
    if (*E.p.picture) {
        E.pic = sx_toggle_new(win, _("Picture"), 1);
        form_wide(f, E.pic);
    }
    for (int i = 0; i < N_MEMORY; i++) {
        char path[1300];
        long long sz = 0;
        snprintf(path, sizeof path, "%s/memory/%s.txt", E.p.dir, MEMORY_FILES[i]);
        if (!plain_file(path, &sz) || !sz)
            continue;
        int priv = i == MEMORY_ABOUT_ME;    /* about you, from your chats */
        E.mem[i] = sx_toggle_new(win, _(MEMORY_NAMES[i]), !priv);
        form_wide(f, E.mem[i]);
    }
    static char modes[MODES_MAX][MODE_NAME];
    if (persona_modes(E.p.dir, modes, MODES_MAX)) {     /* prompts, as the main one: along unless unticked */
        E.modes = sx_toggle_new(win, _("Modes"), 1);
        form_wide(f, E.modes);
    }
    if (*E.p.lora) {
        sscanf(E.p.lora, "%299s", E.lora_file);
        char ld[1100], lp[1400], label[400], size[32] = "";
        long long sz;
        persona_loras_dir(E.p.dir, ld, sizeof ld);
        snprintf(lp, sizeof lp, "%s/%s", ld, E.lora_file);
        if (plain_file(lp, &sz))
            size_text(sz, size, sizeof size);
        snprintf(label, sizeof label, *size ? "%s (%s)" : "%s%s", E.lora_file, size);
        const char *ways[3] = { _("Not with it"), _("The file"), _("A link") };
        E.lora = sx_dropdown_new(win, ways, 3, LORA_NONE);
        sx_widget_on_change(E.lora, lora_changed, NULL);
        form_row(f, label, E.lora);
        E.url = sx_entry_new(win, "", _("https://huggingface.co/…/name.safetensors"));
        sx_widget_disable(E.url, 1);
        form_wide(f, E.url);
    }
    char dir[1300], label[200], size[32];
    long long bytes;
    snprintf(dir, sizeof dir, "%s/knowledge", E.p.dir);
    int nk = folder_files(dir, &bytes);
    if (nk) {
        size_text(bytes, size, sizeof size);
        snprintf(label, sizeof label, ngettext("Knowledge (%d file, %s)", "Knowledge (%d files, %s)", nk), nk, size);
        E.know = sx_toggle_new(win, label, 0);
        form_wide(f, E.know);
    }
    snprintf(dir, sizeof dir, "%s/jobs", E.p.dir);
    int nj = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        nj += e->d_name[0] != '.' && l > 4 && !strcmp(e->d_name + l - 4, ".txt");
    }
    if (d)
        closedir(d);
    if (nj) {
        snprintf(label, sizeof label, ngettext("Jobs (%d, it arrives paused)", "Jobs (%d, they arrive paused)", nj), nj);
        E.jobs = sx_toggle_new(win, label, 0);
        form_wide(f, E.jobs);
    }
    /* its voice: unticked, and only with the second tick */
    if (*E.p.voice && voice_get(E.p.dir, E.p.voice, &E.v) && E.v.seconds > 0 && E.v.seconds < VOICE_MIN_SECONDS) {
        snprintf(label, sizeof label, _("Its voice is too short to share (%d s at least)."), VOICE_MIN_SECONDS);
        form_wide(f, sx_label_new(win, label, SX_LABEL_DIM));
    } else if (*E.p.voice && E.v.seconds > 0) {
        snprintf(label, sizeof label, _("Voice %.100s (%.0f s)"), E.v.name, E.v.seconds);
        E.voice = sx_toggle_new(win, label, 0);
        sx_widget_on_change(E.voice, voice_ticked, NULL);
        form_wide(f, E.voice);
        E.mine = sx_toggle_new(win, _("My own or a made-up voice, I'm responsible for it"), 0);
        sx_widget_disable(E.mine, 1);
        form_wide(f, E.mine);
    } else if (*E.p.voice) {
        form_wide(f, sx_label_new(win, _("Its voice is an old profile: bring it over in Voices to share it."),
                                  SX_LABEL_DIM));
    }
    sys_dialog_button(E.d, N_("Save as…"), SX_BUTTON_ACCENT, save_as);
    sys_dialog_ready(E.d);
}

/* ==== Import ==== */
static struct {
    SysDialog *d;
    SxApp *app;
    int open, busy;
    char tmp[1024], base[1300];         /* the unpacked zip; the persona's folder in it */
    char name[128], lora_file[300], lora_trig[200], url[1024], sha[80];
    char lora_in[2400];                 /* its LoRA file in the zip ("" none) */
    SxWidget *get_lora;
    void (*imported)(const char *id, void *data);
    void *data;
    char new_id[128];
    char voice_in[2400];                /* its voice clip in the zip ("" none, or not one that's taken) */
    Voice iv;                           /* …its name (persona.txt's voice:) and voice.txt */
    SxWidget *get_voice, *play;
    int playing;
} I;

static void im_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    if (I.playing)                      /* it plays from tmp, which goes now */
        voice_stop();
    I.open = 0;
    if (!I.busy)
        rm_tree(I.tmp);
}

static void set_lora(const char *id, const char *file, const char *trig)
{
    Persona p;
    if (!persona_load(id, &p))
        return;
    snprintf(p.lora, sizeof p.lora, *trig ? "%s %s" : "%s%s", file, trig);
    persona_save(&p);
    persona_free(&p);
}

typedef struct {
    char id[128], part[1400], to[1400], file[300], trig[200], sha[80];
} Fetch;

static void fetched(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out;
    Fetch *f = data;
    char got[65];
    if (code == 0 && sha256_of(f->part, got) && !strcasecmp(got, f->sha) && rename(f->part, f->to) == 0) {
        set_lora(f->id, f->file, f->trig);
        say(_("Its LoRA is here and checked."));
    } else {
        unlink(f->part);
        say(code == 0 ? _("The LoRA didn't match its checksum: not kept.")
                             : _("Couldn't download the LoRA."));
    }
    free(f);
}

/* its voice into its voices (pdir: the new persona's folder): 1 done (out: the name) */
static int im_voice(const char *pdir, const char *persona, char *out, size_t n)
{
    char made[1100], secs[16], msg[600];
    long long sz = 0;
    snprintf(made, sizeof made, "%.1000s/voice-in.wav", I.tmp);
    snprintf(secs, sizeof secs, "%d", VOICE_MAX_SECONDS);
    /* made anew: only a WAV read (-f wav), 30 s at most, mono, 44.1 kHz, 16-bit */
    char *argv[] = { "ffmpeg", "-nostdin", "-y", "-loglevel", "error", "-f", "wav", "-i", I.voice_in, "-t", secs,
                     "-ac", "1", "-ar", "44100", "-c:a", "pcm_s16le", made, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0 || !plain_file(made, &sz) || sz > SHARE_VOICE_BYTES ||
        voice_wav_seconds(made) < VOICE_MIN_SECONDS) {
        unlink(made);
        say(_("Its voice didn't come along: the clip isn't a sound that works."));
        return 0;
    }
    Voice v = I.iv, there;
    v.from[0] = 0;
    for (int k = 2; k < 100; k++) {
        if (!voice_get(pdir, v.name, &there))
            break;
        snprintf(v.name, sizeof v.name, "%.80s (%d)", I.iv.name, k);
    }
    snprintf(v.source, sizeof v.source, _("came with %.60s: %.120s"), persona, *I.iv.source ? I.iv.source : "?");
    if (!voice_store(pdir, &v, "", made, msg, sizeof msg)) {
        unlink(made);
        say(msg);
        return 0;
    }
    snprintf(out, n, "%s", v.name);
    return 1;
}

static void do_import(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (I.busy)
        return;
    /* a name nobody has yet: Name, Name (2) … */
    Persona *all = NULL;
    int n = personas_load(&all);
    char name[128];
    snprintf(name, sizeof name, "%s", I.name);
    for (int k = 2; k < 100; k++) {
        int taken = 0;
        for (int i = 0; i < n && !taken; i++)
            taken = !strcasecmp(all[i].name, name);
        if (!taken)
            break;
        snprintf(name, sizeof name, "%.115s (%d)", I.name, k);
    }
    personas_free(all, n);
    char id[128], a[2400], b[2400];
    if (persona_create(name, id, sizeof id)) {
        sys_dialog_status(I.d, _("Couldn't make the persona."));
        return;
    }
    Persona p;
    if (!persona_load(id, &p))
        return;
    snprintf(a, sizeof a, "%s/persona.txt", I.base);
    snprintf(b, sizeof b, "%s/persona.txt", p.dir);
    unlink(b);
    persona_copy_file(a, b);
    persona_free(&p);
    if (!persona_load(id, &p))
        return;
    /* Look only: no rights, whatever the zip says; the user's models; its voice only when it came */
    snprintf(p.name, sizeof p.name, "%s", name);
    p.files[0] = p.machines[0] = p.models[0] = p.voice[0] = p.pictures_server[0] = p.voice_server[0] = 0;
    p.mail = p.news = 0;
    if (*I.voice_in && I.get_voice && sx_check_get(I.get_voice))
        im_voice(p.dir, name, p.voice, sizeof p.voice);
    p.machine_commands = 0;
    char ld[1100];
    persona_loras_dir(p.dir, ld, sizeof ld);
    if (*I.lora_in) {                   /* the file came along: into its own loras folder */
        snprintf(b, sizeof b, "%s/%s", ld, I.lora_file);
        if (sx_mkdirs(ld, 0755) == 0 && persona_copy_file(I.lora_in, b) == 0)
            snprintf(p.lora, sizeof p.lora, *I.lora_trig ? "%s %s" : "%s%s", I.lora_file, I.lora_trig);
        else
            p.lora[0] = 0;
    } else if (*I.lora_file) {          /* by link, or not with it: set when it's downloaded */
        p.lora[0] = 0;
    } else {                            /* none, or a name that isn't a plain .safetensors one */
        p.lora[0] = 0;
    }
    drop_link_lines(p.other);           /* a link is for the import only; a download sets lora: itself */
    persona_save(&p);
    const char *pics[] = { "picture.png", "picture.jpg", "picture.jpeg", "picture.webp" };
    for (int i = 0; i < 4; i++) {
        snprintf(a, sizeof a, "%s/%s", I.base, pics[i]);
        if (plain_file(a, NULL)) {
            persona_set_picture(&p, a);
            break;
        }
    }
    for (int i = 0; i < N_MEMORY; i++) {
        snprintf(a, sizeof a, "%s/memory/%s.txt", I.base, MEMORY_FILES[i]);
        snprintf(b, sizeof b, "%s/memory/%s.txt", p.dir, MEMORY_FILES[i]);
        if (plain_file(a, NULL))
            persona_copy_file(a, b);
    }
    snprintf(a, sizeof a, "%s/modes", I.base);
    snprintf(b, sizeof b, "%s/modes", p.dir);
    copy_files(a, b, ".txt");
    snprintf(a, sizeof a, "%s/knowledge", I.base);
    snprintf(b, sizeof b, "%s/knowledge", p.dir);
    copy_files(a, b, NULL);
    snprintf(a, sizeof a, "%s/jobs", I.base);
    snprintf(b, sizeof b, "%s/jobs", p.dir);
    jobs_copy_paused(a, b);             /* paused, whatever the zip says */
    /* a LoRA by link: downloaded only when ticked, then checked */
    if (!*I.lora_in && *I.url && I.get_lora && sx_check_get(I.get_lora)) {
        snprintf(b, sizeof b, "%s/%s", ld, I.lora_file);
        Fetch *fe = calloc(1, sizeof *fe);
        if (fe && access(b, F_OK) != 0 && sx_mkdirs(ld, 0755) == 0) {
            snprintf(fe->id, sizeof fe->id, "%s", id);
            snprintf(fe->file, sizeof fe->file, "%s", I.lora_file);
            snprintf(fe->trig, sizeof fe->trig, "%s", I.lora_trig);
            snprintf(fe->sha, sizeof fe->sha, "%s", I.sha);
            snprintf(fe->part, sizeof fe->part, "%.1000s/.%.300s.part", ld, I.lora_file);
            snprintf(fe->to, sizeof fe->to, "%.1000s/%.300s", ld, I.lora_file);
            char *argv[] = { "curl", "-fsSL", "--proto", "=https", "-o", fe->part, I.url, NULL };
            if (sx_run_async(I.app, argv, NULL, NULL, SX_RUN_QUIET, fetched, fe) >= 0) {
                say(_("Downloading its LoRA…"));
                fe = NULL;
            }
        }
        free(fe);
    }
    persona_free(&p);
    rm_tree(I.tmp);
    *I.tmp = 0;
    if (I.imported)
        I.imported(id, I.data);
    sys_dialog_close(I.d);
}

/* the zip unpacked: find the persona in it, show what came */
static void play_end(void *data)
{
    (void) data;
    I.playing = 0;
    if (I.open)
        sx_button_set_text(I.play, "▶");
}

static void on_play(SxWidget *w, void *data)
{
    (void) data;
    if (I.playing || voice_playing()) {
        voice_stop();
        return;
    }
    if (voice_play(I.app, I.voice_in, play_end, NULL)) {
        I.playing = 1;
        sx_button_set_text(w, "■");
    } else {
        say(_("Nothing to play it with: mpv, ffplay or pw-play."));
    }
}

/* only plain files and folders: a link in it (a file, or the folder it's in) would bring in what it leads to here */
static int not_plain(const char *path, const struct stat *st, int kind, struct FTW *f)
{
    (void) path; (void) kind; (void) f;
    return !S_ISREG(st->st_mode) && !S_ISDIR(st->st_mode);
}

static void unzipped(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) out; (void) data;
    I.busy = 0;
    char p[2400];
    *I.base = 0;
    if (code == 0 && nftw(I.tmp, not_plain, 16, FTW_PHYS) != 0) {
        rm_tree(I.tmp);
        say(_("That zip has links in it: not imported."));
        return;
    }
    snprintf(p, sizeof p, "%s/persona.txt", I.tmp);
    if (code == 0 && plain_file(p, NULL))
        snprintf(I.base, sizeof I.base, "%s", I.tmp);
    DIR *d = code == 0 && !*I.base ? opendir(I.tmp) : NULL;
    struct dirent *e;
    while (d && (e = readdir(d)) && !*I.base) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof p, "%s/%s/persona.txt", I.tmp, e->d_name);
        if (plain_file(p, NULL))
            snprintf(I.base, sizeof I.base, "%s/%s", I.tmp, e->d_name);
    }
    if (d)
        closedir(d);
    if (!*I.base) {
        rm_tree(I.tmp);
        say(code == 0 ? _("There's no persona in that zip.") : _("Couldn't unpack it (is unzip installed?)."));
        return;
    }
    snprintf(p, sizeof p, "%s/persona.txt", I.base);
    char *text = file_text(p);
    char lora[600] = "";
    head_value(text ? text : "", "name", I.name, sizeof I.name);
    head_value(text ? text : "", "voice", I.iv.name, sizeof I.iv.name);
    head_value(text ? text : "", "lora", lora, sizeof lora);
    head_value(text ? text : "", "lora-url", I.url, sizeof I.url);
    head_value(text ? text : "", "lora-sha256", I.sha, sizeof I.sha);
    if (!*I.name)
        snprintf(I.name, sizeof I.name, "%s", _("Imported"));
    if (!voice_name_ok(I.iv.name))      /* none, or one with a / in it: the persona's name */
        snprintf(I.iv.name, sizeof I.iv.name, "%.95s", voice_name_ok(I.name) ? I.name : _("Imported"));
    sscanf(lora, "%299s %199s", I.lora_file, I.lora_trig);
    if (*I.lora_file && (strchr(I.lora_file, '/') || strlen(I.lora_file) < 13 ||
                         strcasecmp(I.lora_file + strlen(I.lora_file) - 12, ".safetensors")))
        *I.lora_file = 0;               /* only a plain name of a .safetensors file */
    if (strncmp(I.url, "https://", 8) || strlen(I.sha) != 64)
        *I.url = 0;
    const char *prompt = text ? strstr(text, "\n\n") : NULL;
    /* the window: its face and name, the start of its prompt, what came with it */
    I.d = sys_dialog_new(N_("Import a persona"), NULL, 420, 420, im_gone, NULL);
    if (!I.d) {
        free(text);
        rm_tree(I.tmp);
        return;
    }
    I.open = 1;
    SysForm *f = sys_dialog_form(I.d);
    SxWindow *win = form_window(f);
    form_full_width(f);
    SxWidget *face = face_new(win, 72);
    char pic[2400] = "";
    const char *pics[] = { "picture.png", "picture.jpg", "picture.jpeg", "picture.webp" };
    for (int i = 0; i < 4 && !*pic; i++) {
        snprintf(p, sizeof p, "%s/%s", I.base, pics[i]);
        if (plain_file(p, NULL))
            snprintf(pic, sizeof pic, "%s", p);
    }
    face_set(face, pic, I.name);
    SxWidget *nm = sx_label_new(win, I.name, SX_LABEL_HEADING);
    form_beside(f, face, &nm, 1);
    char start[1200];
    snprintf(start, sizeof start, "%.1100s", prompt ? prompt + 2 : "");
    SxWidget *tb = sx_textbox_new(win, start, 6);
    sx_textbox_wrap(tb, 1);
    sx_textbox_readonly(tb, 1);
    form_tall(f, tb, 105);
    /* what came with it */
    form_heading(f, N_("With it"));
    char line[600], size[32];
    long long sz;
    for (int i = 0; i < N_MEMORY; i++) {
        snprintf(p, sizeof p, "%s/memory/%s.txt", I.base, MEMORY_FILES[i]);
        if (plain_file(p, &sz) && sz)
            form_wide(f, sx_label_new(win, _(MEMORY_NAMES[i]), SX_LABEL_NORMAL));
    }
    static char modes[MODES_MAX][MODE_NAME];
    if (persona_modes(I.base, modes, MODES_MAX))
        form_wide(f, sx_label_new(win, _("Modes"), SX_LABEL_NORMAL));
    *I.lora_in = 0;
    if (*I.lora_file) {
        snprintf(p, sizeof p, "%s/lora/%s", I.base, I.lora_file);
        if (plain_file(p, &sz)) {
            snprintf(I.lora_in, sizeof I.lora_in, "%s", p);
            size_text(sz, size, sizeof size);
            snprintf(line, sizeof line, _("LoRA %s (%s)"), I.lora_file, size);
            form_wide(f, sx_label_new(win, line, SX_LABEL_NORMAL));
        } else if (*I.url) {
            char host[200] = "";
            sscanf(I.url + 8, "%199[^/]", host);
            snprintf(line, sizeof line, _("Download its LoRA from %s"), host);
            I.get_lora = sx_toggle_new(win, line, 0);
            form_wide(f, I.get_lora);
        }
    }
    snprintf(p, sizeof p, "%s/knowledge", I.base);
    int nk = folder_files(p, &sz);
    if (nk) {
        size_text(sz, size, sizeof size);
        snprintf(line, sizeof line, ngettext("Knowledge (%d file, %s)", "Knowledge (%d files, %s)", nk), nk, size);
        form_wide(f, sx_label_new(win, line, SX_LABEL_NORMAL));
    }
    snprintf(p, sizeof p, "%s/jobs", I.base);
    int nj = 0;
    d = opendir(p);
    while (d && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        nj += e->d_name[0] != '.' && l > 4 && !strcmp(e->d_name + l - 4, ".txt");
    }
    if (d)
        closedir(d);
    if (nj) {
        snprintf(line, sizeof line, ngettext("Jobs (%d, it arrives paused)", "Jobs (%d, they arrive paused)", nj), nj);
        form_wide(f, sx_label_new(win, line, SX_LABEL_NORMAL));
    }
    /* its voice: a plain WAV of 5 to 30 s, 5 MB at most (made anew by ffmpeg on Import) */
    *I.voice_in = 0;
    snprintf(p, sizeof p, "%s/voice/clip.wav", I.base);
    double secs = plain_file(p, &sz) && sz <= SHARE_VOICE_BYTES ? voice_wav_seconds(p) : 0;
    if (secs >= VOICE_MIN_SECONDS && secs <= VOICE_MAX_SECONDS + 0.05) {
        snprintf(I.voice_in, sizeof I.voice_in, "%s", p);
        snprintf(p, sizeof p, "%s/voice/voice.txt", I.base);
        if (plain_file(p, NULL))
            voice_txt_read(p, &I.iv);
        snprintf(line, sizeof line, _("Voice %.100s (%.0f s)"), I.iv.name, secs);
        I.get_voice = sx_toggle_new(win, line, 1);
        I.play = sx_button_new(win, "▶", SX_BUTTON_NORMAL);
        sx_widget_on_change(I.play, on_play, NULL);
        SxWidget *row[2] = { I.get_voice, I.play };
        form_line_left(f, row, 2);
        snprintf(line, sizeof line, _("Whose voice: %.300s"), *I.iv.source ? I.iv.source : _("not said"));
        form_wide(f, sx_label_new(win, line, SX_LABEL_DIM));
    } else if (plain_file(p, NULL)) {
        voice_misfit(line, sizeof line);
        form_wide(f, sx_label_new(win, line, SX_LABEL_DIM));
    }
    form_wide(f, sx_label_new(win, _("It arrives with no rights: no files, no machines."), SX_LABEL_DIM));
    free(text);
    sys_dialog_button(I.d, N_("Import"), SX_BUTTON_ACCENT, do_import);
    sys_dialog_ready(I.d);
}

static void chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) data;
    I.busy = 0;
    char path[1200];
    snprintf(path, sizeof path, "%s", out ? out : "");
    path[strcspn(path, "\r\n")] = 0;
    size_t l = strlen(path);
    if (code != 0 || !*path)
        return;
    if (l < 4 || strcasecmp(path + l - 4, ".zip")) {
        say(_("A persona comes as a .zip."));
        return;
    }
    if (tmp_dir(I.tmp, sizeof I.tmp))
        return;
    /* unzip refuses names that climb out (/, ..): what's packed stays in tmp */
    char *argv[] = { "unzip", "-q", "-o", path, "-d", I.tmp, NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, unzipped, NULL) >= 0)
        I.busy = 1;
}

void share_import_open(SxApp *app, void (*imported)(const char *id, void *data), void *data)
{
    if (I.open) {
        sys_dialog_raise(I.d);
        return;
    }
    if (I.busy)
        return;
    memset(&I, 0, sizeof I);
    I.app = app;
    I.imported = imported;
    I.data = data;
    const char *home = getenv("HOME");
    char start[1024];
    snprintf(start, sizeof start, "%s/Downloads", home ? home : "");
    if (access(start, F_OK) != 0)
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, chosen, NULL) >= 0)
        I.busy = 1;
}
