/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A voice's settings, one set per model, in its voice.txt (plain text, by hand too):
 *
 *   source: own voice                  the voice's own lines (voices.c)
 *   words: I was born somewhere, long ago.
 *
 *   [s2-pro]                           a model's settings, from slynxvoice's table
 *   temperature: 0.7
 *   seed: 4242
 *   fine-detail: safest
 *   speed: 1.0
 *
 * A model finds its own section; none: the model's own settings. Settings before any section are
 * the voices saved before sections came: S2 Pro's (the only model then); the next save moves them
 * into [s2-pro]. Per model, not per server: Q8 and Q4 of one model share theirs. */
#define _GNU_SOURCE
#include "voiceset.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *const KEYS[] = { "temperature", "top-p", "top-k", "repetition", "repetition-window",
                                    "max-length", "speed", "loudness", "gap", "piece", "seed", "fine-detail",
                                    "render", "denoise", NULL };

/* the models we know, by a piece of their file's or entry's name (lower case) */
/* tags: llama.cpp's docs/multimodal/tts.md; a model it doesn't say it of: none (until tried) */
static const struct {
    const char *match, *model, *name;
    int knobs;                          /* takes temperature, top-p … (with slynx's llama.cpp patch) */
    int tags;                           /* VOICESET_TAGS_* */
} MODELS[] = {
    { "s2-pro", "s2-pro", "S2 Pro", 1, VOICESET_TAGS_INLINE },
    { "s2pro", "s2-pro", "S2 Pro", 1, VOICESET_TAGS_INLINE },
    { "qwen3-tts", "qwen3-tts", "Qwen3-TTS", 0, VOICESET_TAGS_NONE },
    { "drama-3", "drama-3", "Drama 3", 0, VOICESET_TAGS_NONE },
    { "drama3", "drama-3", "Drama 3", 0, VOICESET_TAGS_NONE },
    { "chatterbox", "chatterbox", "Chatterbox", 0, VOICESET_TAGS_NONE },
    { "kokoro", "kokoro", "Kokoro", 0, VOICESET_TAGS_NONE },
    { "pocket-tts", "pocket-tts", "Pocket TTS", 0, VOICESET_TAGS_NONE },
    { "soprano", "soprano", "Soprano", 0, VOICESET_TAGS_NONE },
    { "zonos", "zonos3", "ZONOS3", 0, VOICESET_TAGS_NONE },
    { "tiny-voca", "tiny-voca", "tiny-voca", 0, VOICESET_TAGS_NONE },
    { "lfm3", "lfm3-audio", "LFM3-Audio", 0, VOICESET_TAGS_NONE },
};
#define NMODELS (sizeof MODELS / sizeof *MODELS)

static void lower(char *s)
{
    for (; *s; s++)
        *s = (char) tolower((unsigned char) *s);
}

/* the model file in a start line: the word after -m / --model (or --model=…), its name without
 * folder and .gguf; the words split as a shell would at spaces, "…" and '…' kept whole */
static void model_file(const char *start, char *out, size_t n)
{
    *out = 0;
    char word[512];
    int take = 0;
    for (const char *p = start; p && *p;) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        size_t w = 0;
        char q = 0;
        for (; *p && (q || (*p != ' ' && *p != '\t')); p++) {
            if (!q && (*p == '"' || *p == '\''))
                q = *p;
            else if (q && *p == q)
                q = 0;
            else if (w + 1 < sizeof word)
                word[w++] = *p;
        }
        word[w] = 0;
        const char *file = NULL;
        if (take)
            file = word;
        else if (!strncmp(word, "--model=", 8))
            file = word + 8;
        take = !strcmp(word, "-m") || !strcmp(word, "--model");
        if (!file)
            continue;
        const char *base = strrchr(file, '/');
        snprintf(out, n, "%s", base ? base + 1 : file);
        char *dot = strstr(out, ".gguf");
        if (dot)
            *dot = 0;
        return;
    }
}

void voiceset_model(const Tool *t, char *out, size_t n)
{
    *out = 0;
    if (!t)
        return;
    char hay[1700], file[512];
    model_file(t->start, file, sizeof file);
    snprintf(hay, sizeof hay, "%s %s", t->id, file);
    lower(hay);
    for (size_t i = 0; i < NMODELS; i++)
        if (strstr(hay, MODELS[i].match)) {
            snprintf(out, n, "%s", MODELS[i].model);
            return;
        }
    if (!*file)
        return;
    /* one we don't know: its file's name without the quantisation (-Q8_0, -BF16, -f16 …) */
    lower(file);
    char *q = strrchr(file, '-');
    if (q && (q[1] == 'q' || q[1] == 'b' || q[1] == 'f' || q[1] == 'i') && isdigit((unsigned char) q[2]))
        *q = 0;
    snprintf(out, n, "%s", file);
}

const char *voiceset_model_name(const char *model)
{
    for (size_t i = 0; i < NMODELS; i++)
        if (!strcmp(model, MODELS[i].model))
            return MODELS[i].name;
    return model;
}

int voiceset_takes_knobs(const char *model)
{
    for (size_t i = 0; i < NMODELS; i++)
        if (!strcmp(model, MODELS[i].model))
            return MODELS[i].knobs;
    return 0;
}

int voiceset_tags(const char *model)
{
    for (size_t i = 0; i < NMODELS; i++)
        if (!strcmp(model, MODELS[i].model))
            return MODELS[i].tags;
    return VOICESET_TAGS_NONE;
}

char *voiceset_tag_text(const char *text, const char *model)
{
    int how = voiceset_tags(model);
    if (how == VOICESET_TAGS_INLINE)
        return strdup(text);
    size_t n = strlen(text);
    char *out = malloc(n + 1), *o = out;    /* never longer */
    if (!out)
        return NULL;
    const char *p = text;
    while (*p == ' ')
        p++;
    int depth = 0;                      /* every [tag] away, double spaces with it */
    for (; *p; p++) {
        if (*p == '[')
            depth++;
        else if (*p == ']' && depth)
            depth--;
        else if (!depth && !(*p == ' ' && (o == out || o[-1] == ' ')))
            *o++ = *p;
    }
    while (o > out && o[-1] == ' ')
        o--;
    *o = 0;
    return out;
}

/* ---- loudness: even, quieter for a whisper, louder for a shout ---- */
const char *voiceset_denoise(int level)
{
    return level >= 2 ? "afftdn=nr=24:nf=-35:tn=1" : level == 1 ? "afftdn=nr=12:nf=-40:tn=1" : NULL;
}

int voiceset_has_words(const char *s, size_t n)
{
    int in = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char) s[i];
        if (c == '[')
            in = 1;
        else if (c == ']')
            in = 0;
        else if (!in && (isalnum(c) || c >= 0x80))
            return 1;
    }
    return 0;
}

double voiceset_seconds(const char *path)
{
    char *out = NULL;
    char *argv[] = { "ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", (char *) path,
                     NULL };
    double d = 0;
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0 && out)
        d = strtod(out, NULL);
    free(out);
    return d > 0 ? d : 0;
}

int voiceset_tag_volume(const char *tag, size_t len)
{
    static const char *const QUIET[] = { "whisper", "low voice", "low volume", "volume down", "quiet", "softly",
                                         "murmur", "hush", "under his breath", "under her breath", NULL };
    static const char *const LOUD[] = { "loud", "shout", "scream", "yell", "volume up", "booming", NULL };
    char t[128];
    snprintf(t, sizeof t, "%.*s", (int) (len < sizeof t ? len : sizeof t - 1), tag);
    lower(t);
    for (int i = 0; QUIET[i]; i++)
        if (strstr(t, QUIET[i]))
            return -1;
    for (int i = 0; LOUD[i]; i++)       /* "loud" also finds louder, loudly */
        if (strstr(t, LOUD[i]))
            return 1;
    return 0;
}

int voiceset_sentence_volume(const char *s, const char *e, int *state)
{
    const char *p = s;
    while (p < e && (*p == ' ' || *p == '\n'))
        p++;
    int mine = *state, first = 1;
    for (; p < e; p++) {
        if (*p != '[') {
            if (*p != ' ')
                first = 0;
            continue;
        }
        const char *c = memchr(p, ']', (size_t) (e - p));
        if (!c)
            break;
        if (strncasecmp(p + 1, "pause", 5)) {     /* a pause changes nothing */
            *state = voiceset_tag_volume(p + 1, (size_t) (c - p - 1));
            if (first)                  /* a tag that opens the sentence: the sentence is its */
                mine = *state;
        }
        p = c;
    }
    return mine;
}

double voiceset_piece_loudness(double base, int volume)
{
    double l = base + (volume < 0 ? -8.0 : volume > 0 ? 4.0 : 0.0);
    return l < -40 ? -40 : l > -8 ? -8 : l;
}

static int is_key(const char *line, size_t len, const char *key)
{
    size_t kl = strlen(key);
    return len > kl && !strncmp(line, key, kl) && line[kl] == ':';
}

static int setting(const char *line, size_t len)
{
    for (int k = 0; KEYS[k]; k++)
        if (is_key(line, len, KEYS[k]))
            return 1;
    return 0;
}

int voiceset_is_setting(const char *line)
{
    return setting(line, strcspn(line, "\n"));
}

/* "[name]" at line: name into out, 1 */
static int section(const char *line, size_t len, char *out, size_t n)
{
    if (len < 3 || line[0] != '[' || line[len - 1] != ']')
        return 0;
    snprintf(out, n, "%.*s", (int) (len - 2), line + 1);
    lower(out);
    return 1;
}

static void add(char *out, size_t n, size_t *o, const char *s, size_t len)
{
    if (*o + len + 2 >= n)
        return;                         /* never half a line */
    memcpy(out + *o, s, len);
    *o += len;
    out[(*o)++] = '\n';
    out[*o] = 0;
}

void voiceset_get(const char *rest, const char *model, char *out, size_t n)
{
    *out = 0;
    size_t o = 0, lo = 0;
    char cur[64] = "", old[2048] = "";
    int found = 0;
    for (const char *p = rest; p && *p;) {
        size_t l = strcspn(p, "\n");
        char name[64];
        if (section(p, l, name, sizeof name)) {
            snprintf(cur, sizeof cur, "%s", name);
            found |= !strcmp(cur, model);
        } else if (l && !*cur && setting(p, l))
            add(old, sizeof old, &lo, p, l);
        else if (l && *cur && !strcmp(cur, model))
            add(out, n, &o, p, l);
        p += l + (p[l] == '\n');
    }
    if (!found && !strcmp(model, "s2-pro"))
        snprintf(out, n, "%s", old);
}

void voiceset_put(const char *rest, const char *model, const char *lines, char *out, size_t n)
{
    char top[2048] = "", old[2048] = "", others[8192] = "";
    size_t to = 0, oo = 0, so = 0;
    char cur[64] = "";
    int had_s2 = 0;
    for (const char *p = rest; p && *p;) {
        size_t l = strcspn(p, "\n");
        char name[64];
        if (section(p, l, name, sizeof name)) {
            snprintf(cur, sizeof cur, "%s", name);
            had_s2 |= !strcmp(cur, "s2-pro");
            if (strcmp(cur, model)) {
                if (so)
                    add(others, sizeof others, &so, "", 0);
                add(others, sizeof others, &so, p, l);
            }
        } else if (!*cur) {
            if (l && setting(p, l))
                add(old, sizeof old, &oo, p, l);
            else if (l)
                add(top, sizeof top, &to, p, l);
        } else if (l && strcmp(cur, model))
            add(others, sizeof others, &so, p, l);
        p += l + (p[l] == '\n');
    }
    size_t o = 0;
    *out = 0;
    if (to)
        add(out, n, &o, top, to - 1);
    /* the old settings before any section: S2 Pro's; moved into [s2-pro] unless that's being set */
    if (oo && !had_s2 && strcmp(model, "s2-pro")) {
        add(out, n, &o, "", 0);
        add(out, n, &o, "[s2-pro]", 8);
        add(out, n, &o, old, oo - 1);
    }
    if (so) {
        add(out, n, &o, "", 0);
        add(out, n, &o, others, so - 1);
    }
    size_t ll = strlen(lines);
    while (ll && lines[ll - 1] == '\n')
        ll--;
    if (ll) {
        char head[80];
        int hl = snprintf(head, sizeof head, "[%s]", model);
        add(out, n, &o, "", 0);
        add(out, n, &o, head, (size_t) hl);
        add(out, n, &o, lines, ll);
    }
    if (o && out[0] == '\n')            /* no blank line on top */
        memmove(out, out + 1, o);
}

void voiceset_value(const char *lines, const char *key, char *out, size_t n)
{
    *out = 0;
    for (const char *p = lines; p && *p;) {
        size_t l = strcspn(p, "\n");
        if (is_key(p, l, key)) {
            const char *v = p + strlen(key) + 1;
            while (*v == ' ')
                v++;
            snprintf(out, n, "%.*s", (int) (l - (size_t) (v - p)), v);
            return;
        }
        p += l + (p[l] == '\n');
    }
}

static double num(const char *lines, const char *key, double unset)
{
    char v[64];
    voiceset_value(lines, key, v, sizeof v);
    char *e;
    double d = strtod(v, &e);
    return *v && e != v ? d : unset;
}

void voiceset_apply(const char *lines, RenderVoice *v)
{
    v->temp = num(lines, "temperature", -1);
    v->top_p = num(lines, "top-p", 0);
    v->top_k = (int) num(lines, "top-k", 0);
    v->repeat = num(lines, "repetition", 0);
    v->repeat_n = (int) num(lines, "repetition-window", 0);
    v->max_frames = (int) num(lines, "max-length", 0);
    v->speed = num(lines, "speed", 0);
    v->loudness = num(lines, "loudness", VOICESET_LOUDNESS);     /* none: evened out to speech level */
    v->gap = num(lines, "gap", -1);
    v->piece = (int) num(lines, "piece", 0);
    v->seed = (long) num(lines, "seed", -1);
    char f[32];
    voiceset_value(lines, "fine-detail", f, sizeof f);
    v->fine_greedy = !strcmp(f, "safest");
    voiceset_value(lines, "denoise", f, sizeof f);
    v->denoise = !strcmp(f, "strong") ? 2 : !strcmp(f, "light") ? 1 : 0;
    voiceset_value(lines, "render", f, sizeof f);       /* none: carry on (it sounds most of a piece) */
    v->how = !strcmp(f, "whole") ? RENDER_WHOLE : !strcmp(f, "pieces") ? RENDER_PIECES : RENDER_CARRY;
}

void voiceset_form(const RenderVoice *v, const char *model, long seed, char **argv, int *a, VoicesetForm *f)
{
    int i = 0;
    snprintf(f->b[i], sizeof f->b[i], "n_predict=%d", v->max_frames > 0 ? v->max_frames : 3000);
    argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    snprintf(f->b[i], sizeof f->b[i], "seed=%ld", seed);
    argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    if (!voiceset_takes_knobs(model))   /* another model: what it doesn't take isn't sent (it'd say 400) */
        return;
    if (v->temp >= 0) {
        snprintf(f->b[i], sizeof f->b[i], "temperature=%.3f", v->temp);
        argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    }
    if (v->top_p > 0) {
        snprintf(f->b[i], sizeof f->b[i], "top_p=%.3f", v->top_p);
        argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    }
    if (v->top_k > 0) {
        snprintf(f->b[i], sizeof f->b[i], "top_k=%d", v->top_k);
        argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    }
    if (v->repeat > 0) {
        snprintf(f->b[i], sizeof f->b[i], "repeat_penalty=%.3f", v->repeat);
        argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    }
    if (v->repeat_n > 0) {
        snprintf(f->b[i], sizeof f->b[i], "repeat_last_n=%d", v->repeat_n);
        argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    }
    if (v->fine_greedy) {
        snprintf(f->b[i], sizeof f->b[i], "fine_greedy=1");
        argv[(*a)++] = "--form-string", argv[(*a)++] = f->b[i++];
    }
}
