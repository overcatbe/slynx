/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvoice's engine. The voice server is slynxsys's (AI → Voice: Defaults, else Auto, S2 Pro
 * first), started when it isn't running; it has to be a llama-server (it answers /props with
 * "modalities"). The text is cut into pieces:
 *
 *   [pause 2s]          silence of that length, made here (0.1 to 10 s)
 *   all at once         the rest in pieces of about a minute (cut at a sentence's end)
 *   sentence by sentence / carrying on    every sentence a piece
 *
 * Each piece: POST /tts (multipart) with the clip as speaker_ref and its words as
 * speaker_ref_text, the seed, n_predict, and the model's own settings when it takes them
 * (voiceset.c: the same fields AIcoveSX sends). Carrying on: the clip, 0.3 s of silence and the piece
 * before become the reference (under 30 s), the words of both its text. The pieces are made one
 * after another (curl, in the background), made 44.1 kHz mono 16-bit (ffmpeg), then joined here
 * with a short gap between them. Every [tag] other than [pause Ns] goes to the model as it is. */
#define _GNU_SOURCE
#include "render.h"
#include "voiceset.h"
#include "../slynxsys/tools.h"
#include "../slynxsys/remote.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_ITEMS 400
#define WHOLE_CHARS 600                 /* a piece of "all at once": about 40 s of speech */
#define RATE 44100

typedef struct {
    int silence;                        /* 1: seconds of quiet, no text */
    int volume;                         /* -1 quieter ([whisper] …), 1 louder ([shouting] …), 0 normal */
    double seconds;
    char *text;
    char wav[1300];
} Item;

static struct {
    SxApp *app;
    RenderVoice v;
    RenderStep step;
    RenderDone done;
    void *data;
    Item item[MAX_ITEMS];
    int n, at;
    int busy;
    pid_t job;                          /* curl's group, 0 none */
    int timer, waits;
    Tool tool;
    char base[300];                     /* the server, no / at the end */
    char model[64];                     /* what it runs ("s2-pro" …): which settings it takes */
    char dir[1100];                     /* the pieces' folder */
    char out[1100];
    char prev[1300];                    /* carrying on: the piece before, "" none */
    char *prev_text;
    char *pend;                         /* cutting: a piece of only tags, for the next piece's words */
    long seed;
    int vol;                            /* cutting: the volume in force (voiceset_sentence_volume) */
} R;

/* ---- the text into pieces ---- */
static char *dup_n(const char *s, size_t n)
{
    char *t = malloc(n + 1);
    if (t) {
        memcpy(t, s, n);
        t[n] = 0;
        sx_trim(t);
    }
    return t;
}

static int add_text(const char *s, size_t n, int volume)
{
    char *t = dup_n(s, n);
    if (!t)
        return 0;
    if (*t && !voiceset_has_words(t, strlen(t))) {     /* only tags: nothing to say (the voice would
                                                         * make something up); they go with the next
                                                         * piece's words, at the end nowhere */
        char *now = NULL;
        if (asprintf(&now, "%s%s%s", R.pend ? R.pend : "", R.pend ? " " : "", t) < 0)
            now = NULL;
        free(t);
        free(R.pend);
        R.pend = now;
        return now != NULL;
    }
    if (*t && R.pend) {
        char *now = NULL;
        if (asprintf(&now, "%s %s", R.pend, t) < 0) {
            free(t);
            return 0;
        }
        free(t);
        t = now;
        free(R.pend);
        R.pend = NULL;
    }
    if (!*t || R.n >= MAX_ITEMS) {
        int empty = !*t;
        free(t);
        return empty;               /* nothing in it: fine; too many: not */
    }
    R.item[R.n].silence = 0;
    R.item[R.n].volume = volume;
    R.item[R.n].text = t;
    R.n++;
    return 1;
}

/* "[pause 2s]", "[pause 1.5 s]", "[pause 2 sec]" at p: its seconds, *end after it; 0 not one */
static double pause_at(const char *p, const char **end)
{
    if (*p != '[' || strncasecmp(p + 1, "pause", 5))
        return 0;
    const char *q = p + 6;
    while (*q == ' ')
        q++;
    char *e;
    errno = 0;
    double s = strtod(q, &e);
    if (e == q || errno || s <= 0)
        return 0;
    q = e;
    while (*q == ' ')
        q++;
    while (isalpha((unsigned char) *q))     /* s, sec, seconds */
        q++;
    while (*q == ' ')
        q++;
    if (*q != ']')
        return 0;
    *end = q + 1;
    return s < 0.1 ? 0.1 : s > 10 ? 10 : s;
}

/* the end of the sentence that starts at p (after its . ! ? … and closing quotes), or the end */
static const char *sentence_end(const char *p, const char *stop)
{
    int depth = 0;
    for (const char *q = p; q < stop; q++) {
        if (*q == '[')
            depth++;
        else if (*q == ']' && depth)
            depth--;
        int mark = *q == '.' || *q == '!' || *q == '?' ||
                   ((unsigned char) q[0] == 0xE2 && q + 2 < stop && (unsigned char) q[1] == 0x80 &&
                    (unsigned char) q[2] == 0xA6);
        if (!mark || depth)
            continue;
        const char *e = q + ((unsigned char) *q == 0xE2 ? 3 : 1);
        while (e < stop && (*e == '.' || *e == '!' || *e == '?' || *e == '"' || *e == '\'' || *e == ')'))
            e++;
        while (e + 2 < stop && (unsigned char) e[0] == 0xE2 && (unsigned char) e[1] == 0x80 &&
               ((unsigned char) e[2] == 0x9D || (unsigned char) e[2] == 0x99))   /* ” ’ */
            e += 3;
        if (e >= stop || *e == ' ')
            return e;
        q = e - 1;
    }
    return stop;
}

/* the text between two pauses: sentences gathered into pieces up to Piece's length; in pieces (and
 * carrying on) a sentence that turns the volume (a whisper, a shout, back) starts a new one too, so
 * each is evened out to its own; all at once only the length cuts */
static int add_span(const char *s, const char *stop)
{
    while (s < stop) {                  /* sentences gathered up to about a minute */
        const char *e = sentence_end(s, stop);
        int vol = voiceset_sentence_volume(s, e, &R.vol);
        while (e < stop) {
            const char *f = sentence_end(e, stop);
            int st = R.vol, next = voiceset_sentence_volume(e, f, &st);
            if (f - s > (R.v.piece > 0 ? R.v.piece : WHOLE_CHARS) || (next != vol && R.v.how != RENDER_WHOLE))
                break;
            R.vol = st;
            e = f;
        }
        if (!add_text(s, (size_t) (e - s), vol))
            return 0;
        s = e;
    }
    return 1;
}

static int cut(const char *text)
{
    char *t = strdup(text);
    if (!t)
        return 0;
    for (char *p = t; *p; p++)          /* lines are one text (a blank line: a short pause) */
        if (*p == '\n' || *p == '\r' || *p == '\t')
            *p = ' ';
    const char *s = t, *p = t;
    int ok = 1;
    R.vol = 0;
    while (ok && *p) {
        const char *end;
        double secs = *p == '[' ? pause_at(p, &end) : 0;
        if (secs <= 0) {
            p++;
            continue;
        }
        ok = add_span(s, p);
        if (ok && R.n < MAX_ITEMS) {
            R.item[R.n].silence = 1;
            R.item[R.n].seconds = secs;
            R.n++;
        }
        s = p = end;
    }
    ok = ok && add_span(s, p);
    free(t);
    free(R.pend);                       /* tags at the very end: nothing after them to say */
    R.pend = NULL;
    return ok && R.n < MAX_ITEMS;
}

static void forget_items(void)
{
    for (int i = 0; i < R.n; i++) {
        if (*R.item[i].wav)
            unlink(R.item[i].wav);
        free(R.item[i].text);
    }
    memset(R.item, 0, sizeof R.item);
    R.n = R.at = 0;
    free(R.prev_text);
    R.prev_text = NULL;
    R.prev[0] = 0;
    char ref[1200];                     /* carrying on's reference, and the piece before as it came */
    if (*R.dir && sx_fits(ref, "%s/ref.wav", R.dir))
        unlink(ref);
    if (*R.dir && sx_fits(ref, "%s/prev.wav", R.dir))
        unlink(ref);
}

/* ---- the end ---- */
static void finish(const char *file, const char *why)
{
    if (R.timer)
        sx_after_cancel(R.app, R.timer);
    R.timer = 0;
    R.job = 0;
    if (R.busy)
        tool_busy(&R.tool, 0);
    R.busy = 0;
    forget_items();
    RenderDone done = R.done;
    R.done = NULL;
    if (done)
        done(file, why, R.data);
}

static void step(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void step(const char *fmt, ...)
{
    if (!R.step)
        return;
    char t[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    R.step(t, R.data);
}

/* ---- WAVs ---- */
static unsigned char *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    unsigned char *b = NULL;
    size_t cap = 0, n = 0, got;
    do {
        if (n == cap) {
            cap = cap ? cap * 2 : 1 << 20;
            unsigned char *nb = realloc(b, cap);
            if (!nb) {
                free(b);
                fclose(f);
                return NULL;
            }
            b = nb;
        }
        got = fread(b + n, 1, cap - n, f);
        n += got;
    } while (got);
    fclose(f);
    *len = n;
    return b;
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

/* a WAV's sound data (after its "data" chunk's head); 0 not a WAV */
static int wav_data(const unsigned char *b, size_t len, const unsigned char **data, size_t *dl)
{
    if (len < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4))
        return 0;
    size_t at = 12;
    while (at + 8 <= len) {
        uint32_t cl = le32(b + at + 4);
        if (!memcmp(b + at, "data", 4)) {
            *data = b + at + 8;
            *dl = cl <= len - at - 8 ? cl : len - at - 8;
            *dl &= ~(size_t) 1;
            return 1;
        }
        at += 8 + (size_t) cl + (cl & 1);
    }
    return 0;
}

static void put32(FILE *f, uint32_t v)
{
    unsigned char b[4] = { (unsigned char) v, (unsigned char) (v >> 8), (unsigned char) (v >> 16),
                           (unsigned char) (v >> 24) };
    fwrite(b, 1, 4, f);
}

static void quiet(FILE *f, double seconds)
{
    static const unsigned char zero[4096];
    size_t n = (size_t) (seconds * RATE) * 2;
    while (n) {
        size_t k = n < sizeof zero ? n : sizeof zero;
        fwrite(zero, 1, k, f);
        n -= k;
    }
}

/* the pieces (44.1 kHz mono 16-bit), the silences and a gap between two spoken pieces, into out */
static int join(void)
{
    double gap = R.v.gap >= 0 ? (R.v.gap > 10 ? 10 : R.v.gap) : R.v.how == RENDER_WHOLE ? 0.15 : 0.25;
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.part", R.out);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return 0;
    fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, f);
    put32(f, 16);
    unsigned char fmt[16] = { 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 16, 0 };
    fmt[4] = RATE & 0xff, fmt[5] = (RATE >> 8) & 0xff, fmt[6] = (RATE >> 16) & 0xff;
    uint32_t bps = RATE * 2;
    fmt[8] = bps & 0xff, fmt[9] = (bps >> 8) & 0xff, fmt[10] = (bps >> 16) & 0xff;
    fwrite(fmt, 1, 16, f);
    fwrite("data\0\0\0\0", 1, 8, f);
    int ok = 1, spoke = 0;
    for (int i = 0; i < R.n && ok; i++) {
        Item *it = &R.item[i];
        if (it->silence) {
            quiet(f, it->seconds);
            spoke = 0;
            continue;
        }
        size_t len, dl;
        const unsigned char *d;
        unsigned char *b = read_all(it->wav, &len);
        ok = b && wav_data(b, len, &d, &dl);
        if (ok) {
            if (spoke)
                quiet(f, gap);
            fwrite(d, 1, dl, f);
            spoke = 1;
        }
        free(b);
    }
    long end = ftell(f);
    ok = ok && end > 44 && (unsigned long) end < 0xFFFFFF00ul;
    if (ok) {
        fseek(f, 4, SEEK_SET);
        put32(f, (uint32_t) (end - 8));
        fseek(f, 40, SEEK_SET);
        put32(f, (uint32_t) (end - 44));
    }
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, R.out) != 0)
        ok = 0;
    if (!ok)
        unlink(tmp);
    return ok;
}

/* any sound file to 44.1 kHz mono 16-bit (from may be to: then through a temporary one) */
static int normalize(const char *from, const char *to, double trim)
{
    char tmp[1400], t[32];
    snprintf(tmp, sizeof tmp, "%s.n.wav", to);
    snprintf(t, sizeof t, "%.2f", trim > 0 ? trim : 3600.0);
    char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", (char *) from, "-t", t, "-ac", "1", "-ar", "44100",
                     "-c:a", "pcm_s16le", "-map_metadata", "-1", tmp, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0 || rename(tmp, to) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* a piece's loudness evened out (loudnorm, over time: what fades away comes back) to the voice's,
 * quieter for a whisper, louder for a shout (voiceset_piece_loudness); 0 or more: as it came */
static int even_out(const char *wav, int volume)
{
    if (R.v.loudness >= 0)
        return 1;
    char af[120], tmp[1400];
    snprintf(af, sizeof af, "loudnorm=I=%.1f:TP=-1.5:LRA=11",
             voiceset_piece_loudness(R.v.loudness < -70 ? -70.0 : R.v.loudness, volume));
    snprintf(tmp, sizeof tmp, "%s.l.wav", wav);
    char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", (char *) wav, "-af", af, "-ar", "44100", "-ac", "1",
                     "-c:a", "pcm_s16le", tmp, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0 || rename(tmp, wav) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* denoise and speed (the voice kept: atempo), when set: over the joined sound (loudness: each
 * piece, even_out) */
static int polish(void)
{
    double sp = R.v.speed > 0 ? R.v.speed : 1.0;
    sp = sp < 0.5 ? 0.5 : sp > 2.0 ? 2.0 : sp;
    const char *dn = voiceset_denoise(R.v.denoise);
    int speed = sp < 0.999 || sp > 1.001;
    if (!speed && !dn)
        return 1;
    char af[200] = "", tmp[1200];
    size_t l = dn ? (size_t) snprintf(af, sizeof af, "%s", dn) : 0;
    if (speed)
        snprintf(af + l, sizeof af - l, "%satempo=%.3f", l ? "," : "", sp);
    snprintf(tmp, sizeof tmp, "%s.p.wav", R.out);
    char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", R.out, "-af", af, "-ar", "44100", "-ac", "1", "-c:a",
                     "pcm_s16le", tmp, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0 || rename(tmp, R.out) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* ---- the server ---- */
static int curl_ok(const char *url, char **out)
{
    char *argv[] = { "curl", "-s", "--fail", "--max-time", "2", (char *) url, NULL };
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, out) == 0;
}

static int answers(void)
{
    char url[400];
    snprintf(url, sizeof url, "%s/health", R.base);
    return curl_ok(url, NULL);
}

static int is_llama(void)
{
    char url[400], *out = NULL;
    snprintf(url, sizeof url, "%s/props", R.base);
    int yes = curl_ok(url, &out) && out && strstr(out, "\"modalities\"");
    sx_run_free(out);
    return yes;
}

static void next(void);

/* the words of a piece, without its [tags] (what was really said: the reference's text) */
static char *spoken_words(const char *t)
{
    char *w = malloc(strlen(t) + 1), *o = w;
    if (!w)
        return NULL;
    int depth = 0;
    for (const char *p = t; *p; p++) {
        if (*p == '[')
            depth++;
        else if (*p == ']' && depth)
            depth--;
        else if (!depth)
            *o++ = *p;
    }
    *o = 0;
    char *r = w, *q = w;                /* double spaces from the tags away */
    for (; *r; r++)
        if (!(*r == ' ' && (q == w || q[-1] == ' ')))
            *q++ = *r;
    *q = 0;
    sx_trim(w);
    return w;
}

static void piece_made(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) out;
    (void) data;
    R.job = 0;
    if (!R.busy)
        return;
    Item *it = &R.item[R.at];
    struct stat st;
    if (code != 0 || stat(it->wav, &st) != 0 || st.st_size <= 44) {
        char why[200];
        snprintf(why, sizeof why, _("The voice server didn't say piece %d."), R.at + 1);
        finish(NULL, why);
        return;
    }
    if (!normalize(it->wav, it->wav, 0)) {
        finish(NULL, _("ffmpeg couldn't read what the voice server sent."));
        return;
    }
    if (R.v.how == RENDER_CARRY) {      /* the next one carries on from this one as it came (not evened) */
        snprintf(R.prev, sizeof R.prev, "%s/prev.wav", R.dir);
        char *cp[] = { "cp", "--", it->wav, R.prev, NULL };
        if (sx_run(cp, NULL, NULL, SX_RUN_QUIET, NULL) != 0)
            R.prev[0] = 0;
    }
    if (!even_out(it->wav, it->volume)) {
        finish(NULL, _("ffmpeg couldn't even out its loudness."));
        return;
    }
    remote_tool_used(&R.tool);          /* in use: its idle stop counts from here */
    free(R.prev_text);
    R.prev_text = spoken_words(it->text);
    R.at++;
    next();
}

static void say_piece(void)
{
    Item *it = &R.item[R.at];
    snprintf(it->wav, sizeof it->wav, "%s/%03d.wav", R.dir, R.at);
    char ref[1400], *input = NULL, *words = NULL, url[400], rarg[1500];
    snprintf(ref, sizeof ref, "%s", R.v.clip);
    const char *w = R.v.words;
    char *both = NULL;
    if (R.v.how == RENDER_CARRY && *R.prev) {
        /* the clip, a breath of quiet, the piece before: one reference, under 30 s */
        snprintf(ref, sizeof ref, "%s/ref.wav", R.dir);
        char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", R.v.clip, "-f", "lavfi", "-t", "0.3", "-i",
                         "anullsrc=r=44100:cl=mono", "-i", R.prev, "-filter_complex",
                         "[0]aresample=44100,aformat=channel_layouts=mono[a];[a][1][2]concat=n=3:v=0:a=1,"
                         "atrim=0:29.5", "-c:a", "pcm_s16le", ref, NULL };
        if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0) {
            finish(NULL, _("ffmpeg couldn't join the clip and the piece before."));
            return;
        }
        if (asprintf(&both, "%s %s", R.v.words, R.prev_text ? R.prev_text : "") < 0)
            both = NULL;
        if (both)
            sx_trim(both), w = both;
    }
    snprintf(url, sizeof url, "%s/tts", R.base);
    snprintf(rarg, sizeof rarg, "speaker_ref=@\"%s\"", ref);     /* quoted: a ; or , in it is the name's */
    char *said = voiceset_tag_text(it->text, R.model);     /* the tags as this model takes them */
    if (!said || asprintf(&input, "input=%s", said) < 0)
        input = NULL;
    free(said);
    if (*w && asprintf(&words, "speaker_ref_text=%s", w) < 0)
        words = NULL;
    free(both);
    if (!input) {
        free(words);
        finish(NULL, _("No memory."));
        return;
    }
    /* --form-string: the words as they are, never "@file"; the settings: voiceset.c */
    char *argv[40];
    int a = 0;
    char *head[] = { "curl", "-s", "--fail", "--max-time", "900", "-X", "POST", "--form-string", input, "-F", rarg,
                     "-o", it->wav };
    for (size_t i = 0; i < sizeof head / sizeof *head; i++)
        argv[a++] = head[i];
    if (words)
        argv[a++] = "--form-string", argv[a++] = words;
    VoicesetForm form;
    voiceset_form(&R.v, R.model, R.seed, argv, &a, &form);
    argv[a++] = url;
    argv[a] = NULL;
    int spoken = 0;
    for (int i = 0; i < R.n; i++)
        spoken += !R.item[i].silence;
    int at = 0;
    for (int i = 0; i <= R.at; i++)
        at += !R.item[i].silence;
    step(_("%d of %d …"), at, spoken);
    remote_tool_used(&R.tool);
    R.job = sx_run_async(R.app, argv, NULL, NULL, SX_RUN_QUIET, piece_made, NULL);
    free(input);
    free(words);
    if (R.job <= 0) {
        R.job = 0;
        finish(NULL, _("curl couldn't be started."));
    }
}

static void next(void)
{
    while (R.at < R.n && R.item[R.at].silence)
        R.at++;
    if (R.at < R.n) {
        say_piece();
        return;
    }
    if (!join()) {
        finish(NULL, _("The pieces couldn't be joined."));
        return;
    }
    if (!polish()) {
        finish(NULL, _("ffmpeg couldn't change its speed or loudness."));
        return;
    }
    char out[1100];
    snprintf(out, sizeof out, "%s", R.out);
    finish(out, NULL);
}

static void begin(void)
{
    if (!is_llama()) {
        finish(NULL, _("The voice server isn't a llama-server (slynxsys → AI → Voice: S2 Pro)."));
        return;
    }
    next();
}

static void wait_server(SxApp *app, void *data)
{
    (void) app;
    (void) data;
    R.timer = 0;
    if (!R.busy)
        return;
    if (answers()) {
        begin();
        return;
    }
    if (++R.waits > 300) {
        finish(NULL, _("The voice server didn't start (slynxsys → AI → Voice)."));
        return;
    }
    step(_("Starting the voice server … %d s"), R.waits);
    R.timer = sx_after(R.app, 1000, wait_server, NULL);
}

/* ---- for the window ---- */
int render_start(SxApp *app, const RenderVoice *v, const char *text, const char *out, RenderStep stepf,
                 RenderDone done, void *data, char *msg, int len)
{
    if (R.busy) {
        snprintf(msg, (size_t) len, "%s", _("Still busy with the last one."));
        return 0;
    }
    if (!v->clip[0] || access(v->clip, R_OK) != 0) {
        snprintf(msg, (size_t) len, "%s", _("No clip to speak from."));
        return 0;
    }
    if (strchr(v->clip, '"')) {
        snprintf(msg, (size_t) len, "%s", _("The clip has a \" in its name."));
        return 0;
    }
    if (!ai_helper(TOOL_KIND_VOICE, NULL, "voice-s2pro,voice-slynx-*", &R.tool)) {
        snprintf(msg, (size_t) len, "%s", _("No voice server (slynxsys → AI → Voice)."));
        return 0;
    }
    forget_items();
    voiceset_model(&R.tool, R.model, sizeof R.model);
    if (!*R.model)
        snprintf(R.model, sizeof R.model, "s2-pro");   /* slynx's own voice server */
    R.app = app;
    R.v = *v;
    if (!cut(text) || !R.n) {
        snprintf(msg, (size_t) len, "%s", R.n ? _("The text is too long.") : _("Nothing to say."));
        forget_items();
        return 0;
    }
    int spoken = 0;
    for (int i = 0; i < R.n; i++)
        spoken += !R.item[i].silence;
    if (!spoken) {
        snprintf(msg, (size_t) len, "%s", _("Nothing to say, only pauses."));
        forget_items();
        return 0;
    }
    snprintf(R.out, sizeof R.out, "%s", out);
    snprintf(R.dir, sizeof R.dir, "%s.pieces", out);
    sx_mkdirs(R.dir, 0700);
    if (v->seed >= 0)
        R.seed = v->seed;
    else {
        srandom((unsigned) time(NULL) ^ (unsigned) getpid());
        R.seed = 1 + random() % 999999;
    }
    snprintf(R.base, sizeof R.base, "%s%s", strstr(R.tool.address, "://") ? "" : "http://", R.tool.address);
    size_t bl = strlen(R.base);
    while (bl && R.base[bl - 1] == '/')
        R.base[--bl] = 0;
    R.step = stepf;
    R.done = done;
    R.data = data;
    R.busy = 1;
    R.waits = 0;
    remote_tool_used(&R.tool);
    tool_busy(&R.tool, 1);              /* making a take: never stopped to make room meanwhile */
    if (answers()) {
        begin();
        return 1;
    }
    static Tool all[TOOL_MAX];
    int na = tools_load(all, TOOL_MAX);
    char m[300] = "";
    if (!tool_start(all, na, &R.tool, m, sizeof m)) {
        tool_busy(&R.tool, 0);
        R.busy = 0;
        forget_items();
        snprintf(msg, (size_t) len, "%s", *m ? m : _("The voice server didn't start."));
        return 0;
    }
    step("%s", _("Starting the voice server …"));
    R.timer = sx_after(R.app, 1000, wait_server, NULL);
    return 1;
}

void render_stop(void)
{
    if (!R.busy)
        return;
    if (R.job > 0)
        kill(-R.job, SIGTERM);
    R.busy = 0;                         /* piece_made: nothing more */
    finish(NULL, _("Stopped."));
}

int render_busy(void)
{
    return R.busy;
}

long render_seed(void)
{
    return R.seed;
}
