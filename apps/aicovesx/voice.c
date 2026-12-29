/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Answers read aloud: the voice server is a slynxsys tool (AI → Voice), started when needed; a
 * running one first, else S2 Pro (voice-s2pro, else the built one). A persona names its voice in
 * persona.txt ("voice: Buddy_1": a folder in its voices/, voices.c). The server is llama-server:
 *
 *   llama-server (S2 Pro; it answers /props): POST /tts, the text and the voice's reference clip,
 *   a few sentences at a time (it stops a clip after a while; a new part where the volume turns), no
 *   old mood in front any more (the persona sets its own with tags; Voice text… still can); the WAVs
 *   joined here and heard in one go once all are made (no gaps while one is made). The voice's settings
 *   for the server's model (its voice.txt's [model] section, set in slynxvoice: ../voice/voiceset.c)
 *   go with every part, the same fields slynxvoice sends; speed and loudness made on each part,
 *   its gap between them, its piece length; one seed for all parts (the voice's, else a new one)
 *
 * What was said is kept in chats/audio/<key>.mp3 (MP3 through ffmpeg, else the WAV), the key from
 * the server, the voice, its mood and the words, so listening again is instant. Played with ffplay
 * (else mpv, else pw-play/paplay for a WAV). */
#define _GNU_SOURCE
#include "../voice/voiceset.h"
#include "persona.h"
#include "voice.h"
#include "voices.h"
#include "md.h"
#include "../slynxsys/tools.h"
#include "../slynxsys/remote.h"
#include "json.h"
#include <dirent.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <time.h>
#include <unistd.h>

/* ---- the server: the voice tool ---- */
/* the voice server: the persona's (its voice-server:, dir its folder, NULL none), else slynxsys's
 * Defaults, else Auto: a running one, else S2 Pro, else the first (ai_helper) */
static int find_voice(const char *dir, Tool *out)
{
    char want[160];
    persona_head(dir, "voice-server", want, sizeof want);
    return ai_helper(TOOL_KIND_VOICE, want, "voice-s2pro,voice-slynx-*", out);   /* S2 Pro: yours, else the built one */
}

/* a voice's clip, mood and words: the persona's own (its voices folder); 1: it has a clip */
static int profile_clip(const char *pdir, const char *profile, char *clip, size_t cn, char *mood, size_t mn,
                        char *words, size_t wn)
{
    *clip = *mood = *words = 0;
    Voice v;
    if (pdir && *pdir && voice_get(pdir, profile, &v)) {
        snprintf(mood, mn, "%s", v.mood);
        snprintf(words, wn, "%s", v.words);
        return voice_clip(pdir, profile, clip, cn);
    }
    return 0;
}

int voice_profiles(const char *pdir, char (*names)[96], int max)
{
    static Voice v[128];
    int nv = voices_load(pdir, v, 128), n = 0;
    for (int i = 0; i < nv && n < max; i++)
        snprintf(names[n++], 96, "%.95s", v[i].name);
    return n;
}

int voice_available(void)
{
    Tool t;
    return find_voice(NULL, &t);
}

/* ---- one saying ---- */
typedef struct {
    SxApp *app;
    char base[300];                 /* the server */
    Tool tool;
    char *spoken, profile[96];
    char pdir[1024];                /* the persona's folder ("" Voices' Speak): its voice-server */
    char file[1300];                /* chats/audio/<key> (no ending) */
    int ticks;
    /* llama-server: the clip, the mood, the paragraphs, the one being said */
    char clip[1100], mood[200], words[600];
    RenderVoice rv;                 /* the voice's settings for the server's model (voiceset.c) */
    char model[64];
    long seed;
    char *try_rest;                 /* Voices' "Speak": the voice's saved lines (its settings), NULL none */
    int trying;                     /* Voices' "Speak": S2 Pro only, nothing kept */
    char **part;
    char *pend;                     /* a part of only tags: they go with the next part's words */
    SxJson *rec;                    /* its record: what each part was made from (voice_take_record) */
    int marked;                     /* its server marked busy while the take is made (tool_busy) */
    double clip_secs;               /* the clip's length (the record; what of the part before fits) */
    long want;                      /* its seed: a number, VOICE_SEED_NEW or VOICE_SEED_VOICE */
    int *pvol;                      /* each part's volume: -1 a whisper, 1 a shout, 0 normal (voiceset.c) */
    int nparts, at;                 /* the parts; at: how many are made (the one being made) */
    void (*done)(const char *file, const char *why, void *data);
    void (*progress)(int at, int n, void *data);
    void *data;
    /* voice_say: heard once all is made; next_play 0 not yet heard, -1 heard; one playing; all made */
    int play, next_play, playing, made_all, cancelled;
    pid_t job;                      /* what runs for it now (curl, ffmpeg): stopped with it */
    char final[1400], why[300];
} Say;

static Say *CURRENT;                /* the one voice_say is making (voice_say_cancel) */
static void (*ON_MADE)(const char *file, void *data);
static char *LAST_RECORD;           /* the record of the take that ended last (voice_take_record) */

char *voice_take_record(void)
{
    char *r = LAST_RECORD;
    LAST_RECORD = NULL;
    return r;
}
static long NEXT_SEED = VOICE_SEED_VOICE;   /* voice_next_seed: for the next voice_say */

void voice_next_seed(long seed)
{
    NEXT_SEED = seed;
}

static void part_file(const Say *s, int i, char *out, size_t n)
{
    snprintf(out, n, "%s.%d.wav", s->file, i);
}

/* its record is complete: for whoever asked for the take (voice_take_record) */
static void record_end(Say *s, const char *file, const char *why)
{
    if (!s->rec)
        return;
    sx_json_set(s->rec, "ended", sx_json_new_string(file ? "made" : why ? why : "stopped"));
    free(LAST_RECORD);
    LAST_RECORD = sx_json_write(s->rec, 0);
    sx_json_free(s->rec);
    s->rec = NULL;
}

static void really_end(Say *s, const char *file, const char *why)
{
    if (CURRENT == s)
        CURRENT = NULL;
    if (s->marked)
        tool_busy(&s->tool, 0);
    record_end(s, file, why);
    free(s->pend);
    for (int i = 0; i < s->nparts; i++) {
        char p[1400], raw[1500];
        part_file(s, i, p, sizeof p);
        unlink(p);
        snprintf(raw, sizeof raw, "%s.raw.wav", p);     /* carrying on: as it came */
        unlink(raw);
        free(s->part[i]);
    }
    char ref[1500];
    snprintf(ref, sizeof ref, "%s.ref.wav", s->file);
    unlink(ref);
    free(s->part);
    free(s->pvol);
    free(s->spoken);
    free(s->try_rest);
    void (*done)(const char *, const char *, void *) = s->done;
    void *data = s->data;
    done(file, why, data);              /* first: file and why are in s */
    free(s);
}

/* ---- heard when it's all made: in one go, no gaps while a next part is still being made. From then on the
 * server isn't needed: its room is free for the chat model while you listen (voice_on_made) ---- */
static void play_next(Say *s);

void voice_on_made(void (*made)(const char *file, void *data)) { ON_MADE = made; }

static void final_played(void *data)
{
    Say *s = data;
    s->playing = 0;
    s->next_play = -1;              /* the whole one, played: nothing more */
    play_next(s);
}

static void play_next(Say *s)
{
    if (s->playing || !s->made_all)
        return;
    if (!s->cancelled && *s->final && s->next_play == 0 && voice_play(s->app, s->final, final_played, s)) {
        s->playing = 1;
        if (s->marked)
            tool_busy(&s->tool, 0);
        s->marked = 0;
        record_end(s, s->final, NULL);
        if (ON_MADE)
            ON_MADE(s->final, s->data);
        return;
    }
    really_end(s, *s->final ? s->final : NULL, s->cancelled ? NULL : *s->why ? s->why : NULL);
}

/* made (file) or not (why): voice_try is done; voice_say when it has been heard too */
static void say_end(Say *s, const char *file, const char *why)
{
    s->job = 0;
    if (!s->play) {
        really_end(s, file, why);
        return;
    }
    s->made_all = 1;
    snprintf(s->final, sizeof s->final, "%s", file ? file : "");
    snprintf(s->why, sizeof s->why, "%s", why ? why : "");
    play_next(s);
}

void voice_say_cancel(void)
{
    Say *s = CURRENT;
    if (!s)
        return;
    s->cancelled = 1;
    if (s->job > 0)                 /* its curl or ffmpeg with the one that watches it (sx_run_async's
                                     * group): it ends with an error, say_end follows */
        kill(-s->job, SIGTERM);
    voice_stop();                   /* the sound playing: final_played follows */
}

int voice_say_busy(void)
{
    return CURRENT != NULL;
}

int voice_say_making(void)
{
    return CURRENT && !CURRENT->made_all;
}

static uint64_t fnv(const char *a, const char *b)
{
    uint64_t h = 1469598103934665603ULL;
    for (const char *p = a; *p; p++)
        h = (h ^ (unsigned char) *p) * 1099511628211ULL;
    h = (h ^ '\n') * 1099511628211ULL;
    for (const char *p = b; *p; p++)
        h = (h ^ (unsigned char) *p) * 1099511628211ULL;
    return h;
}

/* ready: llama-server's /health says 200 (503 while it loads its model), or another server's / */
static int answers(const char *base)
{
    static const char *const AT[] = { "/health", "/" };
    for (int k = 0; k < 2; k++) {
        char url[400];
        snprintf(url, sizeof url, "%s%s", base, AT[k]);
        char *argv[] = { "curl", "-s", "--fail", "-o", "/dev/null", "--max-time", "2", url, NULL };
        if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) == 0)
            return 1;
    }
    return 0;
}

static void made_mp3(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) out;
    Say *s = data;
    char wav[1400], mp3[1400], part[1400];
    snprintf(wav, sizeof wav, "%s.wav", s->file);
    snprintf(mp3, sizeof mp3, "%s.mp3", s->file);
    snprintf(part, sizeof part, "%s.part.mp3", s->file);
    if (code == 0 && rename(part, mp3) == 0) {
        unlink(wav);
        say_end(s, mp3, NULL);
    } else {                        /* no MP3: the WAV stays */
        unlink(part);
        say_end(s, wav, NULL);
    }
}

static void fetched_wav(SxApp *app, int code, const char *out, void *data)
{
    (void) out;
    Say *s = data;
    char part[1400], wav[1400];
    snprintf(part, sizeof part, "%s.wav.part", s->file);
    snprintf(wav, sizeof wav, "%s.wav", s->file);
    if (code != 0 || rename(part, wav) != 0) {
        unlink(part);
        say_end(s, NULL, "The voice server's sound didn't come.");
        return;
    }
    char mp3[1400];
    snprintf(mp3, sizeof mp3, "%s.part.mp3", s->file);
    const char *dn = voiceset_denoise(s->rv.denoise);  /* the voice's denoise: over the whole take */
    char *argv[16];
    int a = 0;
    char *head[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", wav, "-codec:a", "libmp3lame", "-q:a", "4" };
    for (size_t i = 0; i < sizeof head / sizeof *head; i++)
        argv[a++] = head[i];
    if (dn)
        argv[a++] = "-af", argv[a++] = (char *) dn;
    argv[a++] = mp3;
    argv[a] = NULL;
    if ((s->job = sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, made_mp3, s)) < 0)
        say_end(s, wav, NULL);
}

/* the host part of an address ("http://localhost:7872/…" → "localhost:7872") */
/* ---- llama-server (S2 Pro): /tts, a few sentences at a time ---- */
#define PART_MAX 400                /* characters a request: well under its length limit (about 20 s);
                                     * the voice's piece setting wins */
#define PAUSE_MS 150                /* between parts (the sentence's own pause comes with it) */

static int is_llama(const char *base)
{
    char url[400];
    snprintf(url, sizeof url, "%s/props", base);
    char *argv[] = { "curl", "-s", "--max-time", "3", url, NULL }, *out = NULL;
    int ok = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0 && out && strstr(out, "\"modalities\"");
    sx_run_free(out);
    return ok;
}

/* the last place in t[0 … n) to end a part: after a sentence, else a space, else a whole letter */
static size_t cut_at(const char *t, size_t n)
{
    size_t best = 0;
    for (size_t i = 1; i + 1 < n; i++)
        if (strchr(".!?;:", t[i - 1]) && t[i] == ' ')
            best = i;
    if (!best)
        for (size_t i = n - 1; i > 0 && !best; i--)
            if (t[i] == ' ')
                best = i;
    if (!best) {
        best = n;
        while (best > 1 && ((unsigned char) t[best] & 0xC0) == 0x80)
            best--;                     /* never inside a letter */
    }
    return best;
}

static int add_part(Say *s, const char *t, size_t n, int vol)
{
    while (n && (*t == ' ' || *t == '\n'))
        t++, n--;
    while (n && (t[n - 1] == ' ' || t[n - 1] == '\n'))
        n--;
    if (!n)
        return 1;
    if (!voiceset_has_words(t, n)) {    /* only tags: nothing to say (the voice would make something
                                         * up); they go with the next part's words, at the end nowhere */
        char *was = s->pend, *now = NULL;
        if (asprintf(&now, "%s%s%.*s", was ? was : "", was ? " " : "", (int) n, t) < 0)
            return 0;
        free(was);
        s->pend = now;
        return 1;
    }
    char **p = realloc(s->part, (size_t) (s->nparts + 1) * sizeof *p);
    if (!p)
        return 0;
    s->part = p;
    int *pv = realloc(s->pvol, (size_t) (s->nparts + 1) * sizeof *pv);
    if (!pv)
        return 0;
    s->pvol = pv;
    pv[s->nparts] = vol;
    if (s->pend) {
        if (asprintf(&p[s->nparts], "%s %.*s", s->pend, (int) n, t) < 0)
            return 0;
        free(s->pend);
        s->pend = NULL;
    } else if (!(p[s->nparts] = strndup(t, n)))
        return 0;
    s->nparts++;
    return 1;
}

/* the end of the sentence at t[0 … n): after . ! ? ; : and a space, else n */
static size_t sentence_len(const char *t, size_t n)
{
    for (size_t i = 1; i + 1 < n; i++)
        if (strchr(".!?;:", t[i - 1]) && t[i] == ' ')
            return i;
    return n;
}

/* the words (md_plain: one line) in parts of PART_MAX (or the voice's piece) at most, cut after a
 * sentence: the first sentence on its own (it's heard soon), and a new part where the volume turns
 * (a [whisper], a [shout], back to normal), so each part is evened out to its own (polish_part) */
static int split_parts(Say *s)
{
    const char *t = s->spoken;
    size_t len = strlen(t);
    int whole = s->rv.how == RENDER_WHOLE;      /* all at once: only the length cuts */
    size_t max = s->rv.piece > 0 ? (size_t) (s->rv.piece < 100 ? 100 : s->rv.piece > 1500 ? 1500 : s->rv.piece)
                                 : whole ? 1500 : PART_MAX;
    int state = 0;
    const char *from = t;               /* the part being gathered: from … t */
    int vol = 0;
    while (len) {
        size_t n = sentence_len(t, len);
        int st = state, v = voiceset_sentence_volume(t, t + n, &st);
        size_t have = (size_t) (t - from);
        if (have && ((v != vol && !whole) || have + n > max)) {
            if (!add_part(s, from, have, vol))
                return 0;
            from = t;
            have = 0;
        }
        if (!have)
            vol = v;
        state = st;
        while (n > max) {               /* one sentence longer than a part: cut where it can be */
            size_t c = cut_at(t, max);
            if (!add_part(s, t, c, vol))
                return 0;
            t += c, len -= c, n -= c;
            from = t;
        }
        t += n;
        len -= n;
    }
    return add_part(s, from, (size_t) (t - from), vol);
}

/* the parts' WAVs as one (the first's format; the others must match), PAUSE_MS of quiet between */
static int wav_data(const unsigned char *b, size_t n, const unsigned char **fmt, uint32_t *fl,
                    const unsigned char **data, size_t *dl)
{
    if (n < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4))
        return 0;
    *fmt = NULL;
    for (size_t p = 12; p + 8 <= n;) {
        uint32_t sz = (uint32_t) b[p + 4] | (uint32_t) b[p + 5] << 8 | (uint32_t) b[p + 6] << 16 | (uint32_t) b[p + 7] << 24;
        if (!memcmp(b + p, "fmt ", 4) && sz >= 16 && sz <= n - p - 8) {
            *fmt = b + p + 8;
            *fl = sz;
        } else if (!memcmp(b + p, "data", 4)) {
            *data = b + p + 8;
            *dl = sz <= n - p - 8 ? sz : n - p - 8;     /* a streamed one says 0xFFFFFFFF */
            return *fmt != NULL;
        }
        if (sz > n - p - 8)
            return 0;
        p += 8 + (size_t) sz + (sz & 1);
    }
    return 0;
}

static unsigned char *read_bin(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    unsigned char *b = NULL;
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (n > 0 && n < 512L * 1024 * 1024 && fseek(f, 0, SEEK_SET) == 0 && (b = malloc((size_t) n)) &&
        fread(b, 1, (size_t) n, f) != (size_t) n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *len = b ? (size_t) n : 0;
    return b;
}

static void put32(FILE *f, uint32_t v)
{
    unsigned char b[4] = { (unsigned char) v, (unsigned char) (v >> 8), (unsigned char) (v >> 16), (unsigned char) (v >> 24) };
    fwrite(b, 1, 4, f);
}

static int wav_join(Say *s, const char *out)
{
    int n = s->nparts, ok = n > 0;
    unsigned char **buf = calloc((size_t) n, sizeof *buf);
    const unsigned char **data = calloc((size_t) n, sizeof *data), *fmt = NULL;
    size_t *dl = calloc((size_t) n, sizeof *dl), total = 0;
    uint32_t fl = 0;
    ok = ok && buf && data && dl;
    for (int i = 0; i < n && ok; i++) {
        char p[1400];
        size_t len;
        part_file(s, i, p, sizeof p);
        buf[i] = read_bin(p, &len);
        const unsigned char *f;
        uint32_t l;
        ok = buf[i] && wav_data(buf[i], len, &f, &l, &data[i], &dl[i]) && (!fmt || (l == fl && !memcmp(f, fmt, fl)));
        if (ok && !fmt)
            fmt = f, fl = l;
        total += ok ? dl[i] : 0;
    }
    uint32_t rate = 0;
    unsigned align = 0;
    if (ok) {
        rate = (uint32_t) fmt[4] | (uint32_t) fmt[5] << 8 | (uint32_t) fmt[6] << 16 | (uint32_t) fmt[7] << 24;
        align = (unsigned) fmt[12] | (unsigned) fmt[13] << 8;
    }
    double gap = s->rv.gap >= 0 ? (s->rv.gap > 10 ? 10 : s->rv.gap) : PAUSE_MS / 1000.0;   /* the voice's */
    size_t pause = ok && align ? (size_t) (rate * gap) * align : 0;
    total += ok ? pause * (size_t) (n - 1) : 0;
    FILE *f = ok && total < 0xFFFFFF00u ? fopen(out, "wb") : NULL;
    if (f) {
        fwrite("RIFF", 1, 4, f);
        put32(f, (uint32_t) (4 + 8 + fl + (fl & 1) + 8 + total));
        fwrite("WAVEfmt ", 1, 8, f);
        put32(f, fl);
        fwrite(fmt, 1, fl, f);
        if (fl & 1)
            fputc(0, f);
        fwrite("data", 1, 4, f);
        put32(f, (uint32_t) total);
        for (int i = 0; i < n; i++) {
            fwrite(data[i], 1, dl[i], f);
            for (size_t k = 0; i + 1 < n && k < pause; k++)
                fputc(0, f);
        }
        ok = fclose(f) == 0;
    } else {
        ok = 0;
    }
    for (int i = 0; buf && i < n; i++)
        free(buf[i]);
    free(buf);
    free(data);
    free(dl);
    return ok;
}

static void say_part(Say *s);

/* the voice's speed (the voice kept: atempo) and loudness (loudnorm) on part i, when set: as
 * slynxvoice does it over the whole */
static int polish_part(Say *s, int i)
{
    if (s->rv.how == RENDER_CARRY) {    /* the next part carries on from this one as it came */
        char file[1400], raw[1500];
        part_file(s, i, file, sizeof file);
        snprintf(raw, sizeof raw, "%s.raw.wav", file);
        if (persona_copy_file(file, raw) != 0)
            unlink(raw);
    }
    double sp = s->rv.speed > 0 ? s->rv.speed : 1.0;
    sp = sp < 0.5 ? 0.5 : sp > 2.0 ? 2.0 : sp;
    int loud = s->rv.loudness < 0;      /* evened out (none set: speech level), a whisper quieter */
    if (sp > 0.999 && sp < 1.001 && !loud)
        return 1;
    char af[200] = "", file[1400], tmp[1500];
    size_t l = 0;
    if (sp < 0.999 || sp > 1.001)
        l += (size_t) snprintf(af + l, sizeof af - l, "atempo=%.3f", sp);
    if (loud)
        snprintf(af + l, sizeof af - l, "%sloudnorm=I=%.1f:TP=-1.5:LRA=11", l ? "," : "",
                 voiceset_piece_loudness(s->rv.loudness < -70 ? -70.0 : s->rv.loudness, s->pvol[i]));
    part_file(s, i, file, sizeof file);
    snprintf(tmp, sizeof tmp, "%s.p.wav", file);
    char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", file, "-af", af, "-ar", "44100", "-ac", "1", "-c:a",
                     "pcm_s16le", tmp, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0 || rename(tmp, file) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

static void said_part(SxApp *app, int code, const char *out, void *data)
{
    (void) out;
    Say *s = data;
    s->job = 0;
    if (s->cancelled || code != 0) {
        say_end(s, NULL, s->cancelled ? NULL : "The voice server couldn't say it.");
        return;
    }
    if (!polish_part(s, s->at)) {
        say_end(s, NULL, "ffmpeg couldn't change its speed or loudness.");
        return;
    }
    ++s->at;
    if (s->at < s->nparts) {
        say_part(s);
        return;
    }
    char joined[1400];
    snprintf(joined, sizeof joined, "%s.wav.part", s->file);
    if (!wav_join(s, joined)) {
        unlink(joined);
        say_end(s, NULL, "The voice server's sound didn't come.");
        return;
    }
    fetched_wav(app, 0, NULL, s);       /* the same as one WAV: kept, made an MP3 */
}

static void say_part(Say *s)
{
    char url[400], file[1400], ref[1600], *input = NULL;
    snprintf(url, sizeof url, "%s/tts", s->base);
    part_file(s, s->at, file, sizeof file);
    snprintf(ref, sizeof ref, "speaker_ref=@\"%s\"", s->clip);    /* quoted: a ; or , in it is the name's */
    /* carrying on: the clip, 0.3 s of quiet and the part before as it came, under 30 s, as its voice;
     * the words of both (the part before's without its tags) */
    char *carried = NULL;
    double kept = 0, prev_secs = 0;     /* the record: how much of the part before the reference has */
    if (s->rv.how == RENDER_CARRY && s->at > 0) {
        char prev[1400], raw[1500], both[1500];
        part_file(s, s->at - 1, prev, sizeof prev);
        snprintf(raw, sizeof raw, "%s.raw.wav", prev);
        snprintf(both, sizeof both, "%s.ref.wav", s->file);
        char *argv[] = { "ffmpeg", "-v", "error", "-y", "-i", s->clip, "-f", "lavfi", "-t", "0.3", "-i",
                         "anullsrc=r=44100:cl=mono", "-i", raw, "-filter_complex",
                         "[0]aresample=44100,aformat=channel_layouts=mono[a];[2]aresample=44100,"
                         "aformat=channel_layouts=mono[b];[a][1][b]concat=n=3:v=0:a=1,atrim=0:29.5",
                         "-c:a", "pcm_s16le", both, NULL };
        if (access(raw, R_OK) == 0 && sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) == 0 && !strchr(both, '"')) {
            snprintf(ref, sizeof ref, "speaker_ref=@\"%s\"", both);
            prev_secs = voiceset_seconds(raw);
            kept = 29.5 - s->clip_secs - 0.3;
            kept = kept < 0 ? 0 : kept > prev_secs ? prev_secs : kept;
            char *before = voiceset_tag_text(s->part[s->at - 1], "none");     /* its words, no tags */
            if (before && asprintf(&carried, "%s %s", s->words, before) < 0)
                carried = NULL;
            free(before);
        }
    }
    /* its mood in front, then the tags as this model takes them (voiceset.c): S2 Pro all of them, in
     * the sentence; any other none (it'd say "laughing") */
    char *with = NULL, *said = NULL;
    if (*s->mood ? asprintf(&with, "[%s] %s", s->mood, s->part[s->at]) < 0 : !(with = strdup(s->part[s->at])))
        with = NULL;
    said = with ? voiceset_tag_text(with, s->model) : NULL;
    free(with);
    if (said && s->rec) {               /* the record: this part as it goes to the server */
        static const char *const VOL[] = { "quieter", "normal", "louder" };
        int v = s->pvol[s->at] < 0 ? 0 : s->pvol[s->at] > 0 ? 2 : 1;
        SxJson *pc = sx_json_new_object();
        char ref[300];
        sx_json_set(pc, "sent", sx_json_new_string(said));
        sx_json_set(pc, "volume", sx_json_new_string(VOL[v]));
        if (carried)
            snprintf(ref, sizeof ref, "the clip (%.1f s), 0.3 s quiet, %.1f s of piece %d (of its %.1f s)", s->clip_secs,
                     kept, s->at, prev_secs);
        else
            snprintf(ref, sizeof ref, "the clip (%.1f s)", s->clip_secs);
        sx_json_set(pc, "reference", sx_json_new_string(ref));
        /* the clip's words are the record's (clip_words): of a carried one only what comes after them */
        size_t wl = strlen(s->words);
        const char *extra = carried && !strncmp(carried, s->words, wl) ? carried + wl : carried ? carried : "";
        while (*extra == ' ')
            extra++;
        sx_json_set(pc, "reference_words_added", sx_json_new_string(carried ? extra : ""));
        sx_json_push(sx_json_get(s->rec, "pieces"), pc);
    }
    if (!said || asprintf(&input, "input=%s", said) < 0) {
        free(said);
        say_end(s, NULL, "No memory.");
        return;
    }
    free(said);
    /* --form-string: the words as they are, never "@file"; the voice's settings: voiceset.c, the same
     * fields slynxvoice sends */
    char *words = NULL;
    if (carried) {
        if (asprintf(&words, "speaker_ref_text=%s", carried) < 0)
            words = NULL;
        free(carried);
    } else if (*s->words && asprintf(&words, "speaker_ref_text=%s", s->words) < 0)
        words = NULL;
    char *argv[40];
    int a = 0;
    char *head[] = { "curl", "-s", "--fail", "--max-time", "900", "-X", "POST", "--form-string", input, "-F", ref,
                     "-o", file };
    for (size_t i = 0; i < sizeof head / sizeof *head; i++)
        argv[a++] = head[i];
    if (words)
        argv[a++] = "--form-string", argv[a++] = words;
    VoicesetForm form;
    voiceset_form(&s->rv, s->model, s->seed, argv, &a, &form);
    argv[a++] = url;
    argv[a] = NULL;
    if (s->progress)
        s->progress(s->at + 1, s->nparts, s->data);
    remote_tool_used(&s->tool);         /* in use: its idle stop counts from here */
    pid_t pid = s->job = sx_run_async(s->app, argv, NULL, NULL, SX_RUN_QUIET, said_part, s);
    free(input);
    free(words);
    if (pid < 0)
        say_end(s, NULL, "The voice server couldn't be asked.");
}

static void speak_llama(Say *s)
{
    if (!*s->clip) {
        say_end(s, NULL, "Its voice has no clip to speak from.");
        return;
    }
    if (strchr(s->clip, '"')) {
        say_end(s, NULL, "Its voice's clip has a \" in its name.");
        return;
    }
    /* the voice's settings for the model this server runs (none: the model's own) */
    voiceset_model(&s->tool, s->model, sizeof s->model);
    if (!*s->model)
        snprintf(s->model, sizeof s->model, "s2-pro");
    char set[2048] = "";
    Voice v;
    if (s->try_rest)
        voiceset_get(s->try_rest, s->model, set, sizeof set);
    else if (*s->pdir && voice_get(s->pdir, s->profile, &v))
        voiceset_get(v.rest, s->model, set, sizeof set);
    voiceset_apply(set, &s->rv);
    long dice = 1 + (long) ((unsigned long) time(NULL) ^ (unsigned long) getpid() ^ (unsigned long) (uintptr_t) s) %
                        999999;
    s->seed = s->want >= 0 ? s->want : s->want == VOICE_SEED_VOICE && s->rv.seed >= 0 ? s->rv.seed : dice;
    int split = split_parts(s);
    free(s->pend);                      /* tags at the very end: nothing after them to say */
    s->pend = NULL;
    if (!split || !s->nparts) {
        say_end(s, NULL, s->nparts ? "No memory." : "Nothing to say in it.");
        return;
    }
    s->clip_secs = voiceset_seconds(s->clip);
    if (!s->trying) {                   /* its record: what went to the server, piece by piece */
        char when[40];
        time_t now = time(NULL);
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&now));
        static const char *const HOW[] = { "whole", "pieces", "carry on" };
        sx_json_free(s->rec);
        s->rec = sx_json_new_object();
        sx_json_set(s->rec, "made", sx_json_new_string(when));
        sx_json_set(s->rec, "voice", sx_json_new_string(s->profile));
        sx_json_set(s->rec, "clip", sx_json_new_string(s->clip));
        sx_json_set(s->rec, "clip_seconds", sx_json_new_double((double) (long) (s->clip_secs * 10 + 0.5) / 10));
        sx_json_set(s->rec, "clip_words", sx_json_new_string(s->words));
        sx_json_set(s->rec, "model", sx_json_new_string(s->model));
        sx_json_set(s->rec, "how", sx_json_new_string(s->rv.how >= 0 && s->rv.how <= 2 ? HOW[s->rv.how] : "?"));
        sx_json_set(s->rec, "seed", sx_json_new_int(s->seed));
        sx_json_set(s->rec, "settings", sx_json_new_string(set));
        sx_json_set(s->rec, "pieces", sx_json_new_array());
    }
    s->at = 0;
    say_part(s);
}

/* the server answers: which kind it is decides how it's asked */
static void start(Say *s)
{
    if (is_llama(s->base)) {
        speak_llama(s);
        return;
    }
    say_end(s, NULL, s->trying ? _("Trying a voice needs S2 Pro (slynxsys → AI → Voice).")
                               : _("The voice server isn't llama-server (slynxsys → AI → Voice)."));
}

static void wait_server(SxApp *app, void *data)
{
    (void) app;
    Say *s = data;
    if (s->cancelled) {
        say_end(s, NULL, NULL);
        return;
    }
    if (answers(s->base)) {
        start(s);
        return;
    }
    if (++s->ticks > 300) {         /* five minutes: it loads its model first */
        say_end(s, NULL, "The voice server didn't start (slynxsys → AI → Voice).");
        return;
    }
    sx_after(s->app, 1000, wait_server, s);
}

/* what the kept sound's key is made of: the server, the voice, its words and settings (no server:
 * the voice alone) */
static void voice_key(const char *dir, const char *profile, const char *own_mood, char *key, size_t n, char *clip,
                      size_t cn,
                      char *mood, size_t mn, char *words, size_t wn)
{
    Tool t;
    profile_clip(dir, profile, clip, cn, mood, mn, words, wn);
    (void) own_mood;
    *mood = 0;                          /* no old mood in front any more (the voice's, the persona's): the
                                         * persona sets its own with tags; Voice text… still can */
    if (!find_voice(dir, &t)) {
        snprintf(key, n, "%s", profile);
        return;
    }
    /* the voice's settings for this model, when it has some: another setting, another take (none:
     * the key as it always was, so what was said before is still found) */
    char model[64], set[2048] = "";
    Voice v;
    voiceset_model(&t, model, sizeof model);
    if (dir && *dir && voice_get(dir, profile, &v))
        voiceset_get(v.rest, *model ? model : "s2-pro", set, sizeof set);
    if (*set)
        snprintf(key, n, "%s|%s|%s|%s|%s", t.id, profile, mood, words, set);
    else
        snprintf(key, n, "%s|%s|%s|%s", t.id, profile, mood, words);
}

/* the chat's sounds: <chat folder>/audio (where); before chats had folders: <persona>/chats/audio */
static void audio_dir(const char *dir, const char *where, char *out, size_t n)
{
    if (where && *where)
        snprintf(out, n, "%s/audio", where);
    else
        snprintf(out, n, "%s/chats/audio", dir);
}

int voice_said(const char *dir, const char *where, const char *profile, const char *mood_of, int tags,
               const char *text, char *out, size_t n)
{
    char *spoken = md_voice_text(text ? text : "", tags);
    if (!spoken)
        return 0;
    char key[1200], clip[1100], mood[200], words[600];
    voice_key(dir, profile, mood_of, key, sizeof key, clip, sizeof clip, mood, sizeof mood, words, sizeof words);
    uint64_t h = fnv(key, spoken);
    free(spoken);
    static const char *const EXT[] = { ".mp3", ".wav" };
    char audio[1400];
    audio_dir(dir, where, audio, sizeof audio);
    for (int k = 0; k < 2; k++) {
        snprintf(out, n, "%s/%016llx%s", audio, (unsigned long long) h, EXT[k]);
        if (access(out, R_OK) == 0)
            return 1;
    }
    return 0;
}

/* s with its file and words set: to the server (started first when it isn't running) */
static void say_go(Say *s)
{
    if (!find_voice(s->pdir, &s->tool)) {
        say_end(s, NULL, "No voice server (slynxsys → AI → Voice).");
        return;
    }
    tool_busy(&s->tool, 1);             /* making a take: never stopped to make room meanwhile */
    s->marked = 1;
    snprintf(s->base, sizeof s->base, "%s", s->tool.address);
    remote_tool_used(&s->tool);
    size_t bl = strlen(s->base);
    while (bl && s->base[bl - 1] == '/')
        s->base[--bl] = 0;
    if (answers(s->base)) {
        start(s);
        return;
    }
    static Tool all[TOOL_MAX];
    int na = tools_load(all, TOOL_MAX);
    char msg[300];
    if (!tool_start(all, na, &s->tool, msg, sizeof msg)) {
        say_end(s, NULL, *msg ? msg : "The voice server didn't start.");
        return;
    }
    sx_after(s->app, 1000, wait_server, s);
}

static Say *say_new(SxApp *app, const char *text, int tags,
                    void (*done)(const char *file, const char *why, void *data), void *data)
{
    Say *s = calloc(1, sizeof *s);
    if (!s) {
        done(NULL, "No memory.", data);
        return NULL;
    }
    s->app = app;
    s->done = done;
    s->data = data;
    s->want = VOICE_SEED_VOICE;
    s->spoken = md_voice_text(text ? text : "", tags);
    if (!s->spoken || !*s->spoken) {
        say_end(s, NULL, "Nothing to say in it.");
        return NULL;
    }
    return s;
}

char *voice_spoken(const char *dir, const char *profile, const char *mood_of, int tags, const char *text, char *mood,
                   size_t mn)
{
    char key[1200], clip[1100], words[600];
    voice_key(dir, profile, mood_of, key, sizeof key, clip, sizeof clip, mood, mn, words, sizeof words);
    return md_voice_text(text ? text : "", tags);
}

static void say_as(SxApp *app, const char *dir, const char *where, const char *profile, const char *mood_of, int tags,
                   int anew, const char *text, const char *spoken, const char *mood,
                   void (*done)(const char *file, const char *why, void *data),
                   void (*progress)(int at, int n, void *data), void *data);

void voice_say(SxApp *app, const char *dir, const char *where, const char *profile, const char *mood_of, int tags,
               int anew, const char *text, void (*done)(const char *file, const char *why, void *data),
               void (*progress)(int at, int n, void *data), void *data)
{
    say_as(app, dir, where, profile, mood_of, tags, anew, text, NULL, NULL, done, progress, data);
}

void voice_say_as(SxApp *app, const char *dir, const char *where, const char *profile, const char *mood_of, int tags,
                  const char *text, const char *spoken, const char *mood,
                  void (*done)(const char *file, const char *why, void *data),
                  void (*progress)(int at, int n, void *data), void *data)
{
    say_as(app, dir, where, profile, mood_of, tags, 1, text, spoken, mood, done, progress, data);
}

/* spoken, mood: what the voice gets instead (Voice text…), NULL as the answer and the voice have it;
 * the sound is the answer's all the same (its key: the answer's own words) */
static void say_as(SxApp *app, const char *dir, const char *where, const char *profile, const char *mood_of, int tags,
                   int anew, const char *text, const char *spoken, const char *mood,
                   void (*done)(const char *file, const char *why, void *data),
                   void (*progress)(int at, int n, void *data), void *data)
{
    if (!profile || !*profile) {
        done(NULL, "It has no voice (its window: Voice).", data);
        return;
    }
    voice_say_cancel();                 /* one at a time */
    free(voice_take_record());          /* a stopped take's, never asked for: not this one's */
    char have[1400];
    int kept = voice_said(dir, where, profile, mood_of, tags, text, have, sizeof have);
    if (kept && anew)
        unlink(have);                   /* said again: a new take in its place */
    Say *s = say_new(app, text, tags, done, data);
    if (!s)
        return;
    s->play = 1;
    s->progress = progress;
    s->want = NEXT_SEED;                /* this take's seed, as asked for just before */
    NEXT_SEED = VOICE_SEED_VOICE;
    CURRENT = s;
    if (kept && !anew) {                /* made before: only heard */
        say_end(s, have, NULL);
        return;
    }
    snprintf(s->profile, sizeof s->profile, "%s", profile);
    char key[1200];
    snprintf(s->pdir, sizeof s->pdir, "%s", dir);
    voice_key(dir, profile, mood_of, key, sizeof key, s->clip, sizeof s->clip, s->mood, sizeof s->mood, s->words,
              sizeof s->words);
    uint64_t h = fnv(key, s->spoken);
    if (spoken) {                       /* its own words for the voice (Voice text…) */
        char *own = strdup(spoken);
        if (own) {
            free(s->spoken);
            s->spoken = own;
        }
    }
    if (mood)
        snprintf(s->mood, sizeof s->mood, "%s", mood);
    char audio[1400];
    audio_dir(dir, where, audio, sizeof audio);
    sx_mkdirs(audio, 0755);
    snprintf(s->file, sizeof s->file, "%.1270s/%016llx", audio, (unsigned long long) h);
    say_go(s);
}

void voice_try(SxApp *app, const char *clip, const char *mood, const char *words, const char *rest, const char *text,
               void (*done)(const char *file, const char *why, void *data), void *data)
{
    Say *s = say_new(app, text, 1, done, data);
    if (!s)
        return;
    s->trying = 1;
    s->try_rest = strdup(rest ? rest : "");
    snprintf(s->clip, sizeof s->clip, "%s", clip ? clip : "");
    snprintf(s->mood, sizeof s->mood, "%s", mood ? mood : "");
    snprintf(s->words, sizeof s->words, "%s", words ? words : "");
    const char *cache = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    char dir[900];
    if (cache && *cache)
        snprintf(dir, sizeof dir, "%s/slynx", cache);
    else
        snprintf(dir, sizeof dir, "%s/.cache/slynx", home ? home : "");
    sx_mkdirs(dir, 0755);
    snprintf(s->file, sizeof s->file, "%s/aicovesx-voice-try", dir);     /* one at a time, overwritten */
    say_go(s);
}

/* ---- playing ---- */
typedef struct {
    void (*end)(void *data);
    void *data;
} Play;                             /* one sound: its own end, also when the next one plays already */
static pid_t PLAYER;
static Play *PLAYING;               /* the one PLAYER plays */

static void played(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) code;
    (void) out;
    Play *p = data;
    if (PLAYING == p)
        PLAYING = NULL, PLAYER = 0;
    if (p->end)
        p->end(p->data);
    free(p);
}

static int have(const char *prog)
{
    char *argv[] = { "sh", "-c", "command -v \"$0\" >/dev/null", (char *) prog, NULL };
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) == 0;
}

int voice_play(SxApp *app, const char *file, void (*end)(void *data), void *data)
{
    voice_stop();
    char f[1400];
    snprintf(f, sizeof f, "%s", file);
    int wav = strlen(f) > 4 && !strcmp(f + strlen(f) - 4, ".wav");
    char *mpv[] = { "mpv", "--no-video", "--really-quiet", f, NULL };
    char *ffplay[] = { "ffplay", "-nodisp", "-autoexit", "-loglevel", "quiet", f, NULL };
    char *pw[] = { "pw-play", f, NULL };
    char *pa[] = { "paplay", f, NULL };
    char **argv = have("ffplay") ? ffplay : have("mpv") ? mpv : wav && have("pw-play") ? pw : wav ? pa : NULL;
    if (!argv)
        return 0;
    Play *p = calloc(1, sizeof *p);
    if (!p)
        return 0;
    p->end = end, p->data = data;
    pid_t pid = sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, played, p);
    if (pid <= 0) {
        free(p);
        return 0;
    }
    PLAYER = pid, PLAYING = p;
    return 1;
}

void voice_stop(void)
{
    if (PLAYER > 0)
        kill(-PLAYER, SIGTERM);     /* its group (sx_run_async): the player too; played() comes when it's gone */
}

int voice_playing(void) { return PLAYER > 0; }

/* ---- the voice cues: how a persona steers its voice ([laughing], [whisper] …), S2 Pro only ---- */
/* slynx's own wording; ~/.config/slynx/aicovesx/voice-cues.txt wins when it has something */
static const char *const CUES =
    "Your answers are read aloud in your voice (Fish Audio S2 Pro). Steer how they sound with cues in square "
    "brackets, right before the words they belong to. A cue colours everything after it until the next one.\n"
    "\n"
    "Moods\n"
    "Joy: [happy] [delight] [excited] [joyful] [cheerful] [giggly] [beaming] [ecstatic] [relieved] [grateful] "
    "[proud] [triumphant] [laughing tone] [energetic]\n"
    "Warmth: [tender] [warm] [loving] [affectionate] [gentle] [soothing] [comforting] [flirty] [seductive] "
    "[longing] [nostalgic]\n"
    "Playful: [teasing] [playful] [mischievous] [cheeky] [smug] [amused] [sarcastic] [mocking] [dry] [deadpan] "
    "[ironic]\n"
    "Anger: [angry] [irritated] [annoyed] [frustrated] [furious] [seething] [indignant] [outraged] "
    "[through gritted teeth] [cold fury] [bitter] [contemptuous] [disgusted]\n"
    "Sadness: [sad] [melancholic] [wistful] [disappointed] [hurt] [heartbroken] [defeated] [lonely] [grieving] "
    "[voice breaking] [on the verge of tears] [speaking through tears]\n"
    "Fear: [scared] [nervous] [anxious] [worried] [uneasy] [hesitant] [panicked] [terrified] [trembling voice]\n"
    "Surprise: [surprised] [shocked] [astonished] [incredulous] [in disbelief] [confused] [puzzled] [curious]\n"
    "Calm: [calm] [relaxed] [serene] [dreamy] [sleepy] [tired] [exhausted] [bored] [indifferent] [resigned]\n"
    "Strength: [confident] [determined] [serious] [solemn] [stern] [commanding] [authoritative] [defiant] "
    "[heroic]\n"
    "\n"
    "Speaking\n"
    "Volume: [whisper] [low voice] [softer] [louder] [loud] [shouting] [screaming]\n"
    "Pace: [slower] [faster] [in a hurry] [drawn out] [measured] [stammering] [hesitating] [interrupting]\n"
    "Pitch: [pitch up] [pitch down] [deeper voice] [monotone] [sing-song]\n"
    "Style: [storyteller] [dramatic] [theatrical] [lecturing] [preaching] [as if confiding a secret] "
    "[conspiratorial]\n"
    "Delivery: [emphasis] [mumbling] [breathy] [raspy] [shaky voice] [through a smile] [out of breath] "
    "[singing] [humming]\n"
    "\n"
    "Sounds\n"
    "Laughs: [laughing] [chuckle] [giggle] [snicker] [prolonged laugh] [laughing nervously] [bitter laugh]\n"
    "Breath: [inhale] [exhale] [deep breath] [sharp inhale] [sigh] [gasp] [panting] [sniff]\n"
    "Throat and mouth: [clearing throat] [cough] [tsk] [gulp] [hmm]\n"
    "Crying and more: [crying] [sobbing] [sniffling] [whimper] [groan] [yawn] [scoff] [huff]\n"
    "\n"
    "Pauses: [short pause] [pause] [long pause]\n"
    "\n"
    "Your own words work too: [calm, a bit slower], [whispering, amused], [as if remembering something "
    "painful].\n"
    "The cues are heard, never shown. Don't use square brackets for anything else.";

const char *voice_cues_default(void)
{
    return CUES;
}

void voice_cues_path(char *out, size_t n)
{
    sx_config_path("slynx/aicovesx/voice-cues.txt", out, n);
}

char *voice_cues(void)
{
    char p[1100];
    voice_cues_path(p, sizeof p);
    FILE *f = fopen(p, "re");
    char *t = NULL;
    size_t len = 0;
    if (f) {
        t = malloc(16384);
        len = t ? fread(t, 1, 16383, f) : 0;
        fclose(f);
        if (t)
            t[len] = 0;
    }
    if (t && *sx_trim(t))
        return t;
    free(t);
    return strdup(CUES);
}

static int voice_is_s2(const Tool *t)
{
    return !strncmp(t->id, "voice-slynx-", 12) || !strcmp(t->id, "voice-s2pro") || strcasestr(t->start, "s2-pro");
}

int voice_tags_for(const char *dir, const char *want)
{
    char w[160], model[64];
    if (want)
        snprintf(w, sizeof w, "%s", want);
    else
        persona_head(dir, "voice-server", w, sizeof w);
    Tool t;
    if (!ai_helper(TOOL_KIND_VOICE, w, "voice-s2pro,voice-slynx-*", &t))
        return 0;
    voiceset_model(&t, model, sizeof model);
    return voiceset_tags(*model ? model : "s2-pro") != VOICESET_TAGS_NONE;
}

int voice_s2_for(const char *dir, const char *want)
{
    char w[160];
    if (want)
        snprintf(w, sizeof w, "%s", want);
    else
        persona_head(dir, "voice-server", w, sizeof w);
    Tool t;
    return ai_helper(TOOL_KIND_VOICE, w, "voice-s2pro,voice-slynx-*", &t) && voice_is_s2(&t);
}
