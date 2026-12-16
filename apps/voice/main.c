/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvoice: try a voice on any text, with moods, breaths and pauses where you put them.
 *
 *   Voice        your own voices first (~/.local/share/slynx/voices/<v>/: clip.wav + voice.txt, as a
 *                persona's), then the personas' (~/AIcoveSX/personas/<p>/voices/<v>/), or any sound
 *                file (Other clip…: its first 30 s), or ● Record (30 s at most); ▶ plays the clip
 *   Words        what's said in the clip (the voice's own words:, Listen fills it in through
 *                slynxsys's speech server)
 *   the table    right: the seed, the model's knobs and what's done to the sound after: a slider and
 *                a box each, empty the model's own value; Reset empties them, Fish defaults: Fish
 *                Audio's own; Save writes the words and the table into the open voice's voice.txt
 *                (the running model's [section], voiceset.c); Save as… makes the clip, its
 *                words and the table a new voice, for you or a persona (For: the open voice's persona
 *                first, its name <persona>_<n>); a name and whose voice it is, required;
 *                Voice ▾: Rename… (and whose voice it is), Delete…, Export…, Import… (one zip,
 *                see below); a persona's voice changed: AIcoveSX hears of it (voices.c)
 *   the text     yours; Tags… opens the Tags window (its own, wherever you like): Moods, Speaking,
 *                Sounds, Pauses with their families, a click puts a tag in at the cursor, your own
 *                with Add. The window opens wide (80 % of its monitor); the table's Fish defaults and
 *                Reset on its heading's line, the voice's Voice ▾ / Save as… / Save under it
 *   Generate     through slynxsys's voice server (render.c); ▶ plays it, Save sound… keeps it
 *
 * The text and what was chosen are kept for next time in ~/.cache/slynx/slynxvoice.
 * slynxvoice <path>: a voice's folder opens that voice (AIcoveSX → a persona → Voice → Edit…), a
 * sound file is taken as Other clip…, a .voice.zip imported; slynxvoice --for <persona folder>:
 * Save as… starts on it (+ New → In slynxvoice…); slynxsys → AI → Voice opens it too. */
#define _GNU_SOURCE
#include "render.h"
#include "voiceset.h"
#include "../slynxsys/remote.h"
#include "../aicovesx/voices.h"
#include "../aicovesx/listen.h"
#include "../aicovesx/persona.h"
#include <dirent.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXV 200

/* the tags: words the model hears (English, as it was taught), never translated. S2 Pro's card
 * names 34 (all of them are here); anything else in brackets is a free description it was trained
 * on too ("[speaking through tears]"). In families: a dropdown each, a family a fly-out. */
typedef struct {
    const char *family;                 /* translated */
    const char *const *tags;
} Family;

static const char *const JOY[] = { "happy", "delight", "excited", "excited tone", "joyful", "cheerful", "giggly",
    "beaming", "ecstatic", "relieved", "grateful", "proud", "triumphant", "laughing tone", "energetic", NULL };
static const char *const WARM[] = { "tender", "warm", "loving", "affectionate", "gentle", "with gentle warmth",
    "soothing", "comforting", "flirty", "seductive", "longing", "nostalgic", NULL };
static const char *const PLAY[] = { "teasing", "playful", "mischievous", "cheeky", "smug", "amused",
    "smug, barely hiding a grin", "sarcastic", "mocking", "dry", "deadpan", "ironic", NULL };
static const char *const ANGER[] = { "angry", "irritated", "annoyed", "frustrated", "furious", "seething",
    "indignant", "outraged", "through gritted teeth", "cold fury", "bitter", "contemptuous", "disgusted", NULL };
static const char *const SADNESS[] = { "sad", "melancholic", "wistful", "disappointed", "hurt", "heartbroken",
    "defeated", "lonely", "grieving", "voice breaking", "on the verge of tears", "speaking through tears",
    "sobbing", NULL };
static const char *const FEAR[] = { "scared", "nervous", "anxious", "worried", "uneasy", "hesitant", "panicked",
    "terrified", "trembling voice", "laughing nervously while trying to keep composure", NULL };
static const char *const SURPRISE[] = { "surprised", "shocked", "astonished", "incredulous", "in disbelief",
    "confused", "puzzled", "suddenly interested", "curious", NULL };
static const char *const CALM[] = { "calm", "relaxed", "serene", "dreamy", "sleepy", "tired", "exhausted",
    "bored", "bored, dragging the words", "indifferent", "resigned", NULL };
static const char *const STRONG[] = { "confident", "determined", "with quiet resolve", "serious", "solemn",
    "stern", "commanding", "authoritative", "defiant", "heroic", NULL };

static const char *const VOLUME[] = { "whisper", "whisper in small voice", "low voice", "low volume",
    "volume down", "softer", "louder", "volume up", "loud", "shouting", "screaming", "yelling", NULL };
static const char *const PACE[] = { "slower", "faster", "in a hurry", "rushed", "drawn out", "measured",
    "stammering", "hesitating", "interrupting", NULL };
static const char *const PITCH[] = { "pitch up", "pitch down", "higher pitch", "deeper voice", "monotone",
    "sing-song", NULL };
static const char *const STYLE[] = { "professional broadcast tone", "newsreader", "documentary narrator",
    "storyteller", "reading a bedtime story", "lecturing", "preaching", "sports commentator", "dramatic",
    "theatrical", "as if confiding a secret", "conspiratorial", NULL };
static const char *const DELIVERY[] = { "emphasis", "with strong accent", "mumbling", "slurred", "breathy",
    "raspy", "nasal", "shaky voice", "through a smile", "out of breath", "singing", "humming", "echo", NULL };

static const char *const LAUGHS[] = { "laughing", "laugh", "chuckle", "chuckling", "giggle", "snicker",
    "prolonged laugh", "laughing nervously", "bitter laugh", "chuckling through tears", "audience laughter",
    NULL };
static const char *const BREATH[] = { "inhale", "exhale", "deep breath", "sharp inhale", "sigh", "gasp",
    "panting", "breathless", "sniff", NULL };
static const char *const MOUTH[] = { "clearing throat", "cough", "tsk", "lip smack", "gulp", "hmm", "uh", "um",
    NULL };
static const char *const CRYING[] = { "crying", "sobbing", "sniffling", "whimper", "groan", "moaning", "yawn",
    "scoff", "huff", "scream", NULL };

static const char *const PAUSE_TAGS[] = { "short pause", "pause", "long pause", "pause 1s", "pause 2s",
    "pause 3s", NULL };

static const Family MOOD_F[] = { { N_("Joy"), JOY }, { N_("Warmth"), WARM }, { N_("Playful"), PLAY },
    { N_("Anger"), ANGER }, { N_("Sadness"), SADNESS }, { N_("Fear"), FEAR }, { N_("Surprise"), SURPRISE },
    { N_("Calm and tired"), CALM }, { N_("Strength"), STRONG }, { NULL, NULL } };
static const Family SPEAK_F[] = { { N_("Volume"), VOLUME }, { N_("Pace"), PACE }, { N_("Pitch"), PITCH },
    { N_("Style"), STYLE }, { N_("Delivery"), DELIVERY }, { NULL, NULL } };
static const Family SOUND_F[] = { { N_("Laughs"), LAUGHS }, { N_("Breath"), BREATH },
    { N_("Throat and mouth"), MOUTH }, { N_("Crying and more"), CRYING }, { NULL, NULL } };
static const Family PAUSE_F[] = { { NULL, PAUSE_TAGS }, { NULL, NULL } };    /* no family: the list itself */
static const Family *const GROUPS[] = { MOOD_F, SPEAK_F, SOUND_F, PAUSE_F };
#define NGROUPS 4

static const char *SAMPLE =
    "[excited] Hello there! [short pause] This is how I sound. [inhale] [whisper] And this is a secret, "
    "just between us. [laughing] Isn't that fun? [pause 1s] [calm] Now, [slower] a little slower, "
    "and [louder] a little louder.";

/* the knobs: a key in the voice's voice.txt, its name, what empty means (the model's own value);
 * a slider each from min to max in steps, resting at rest while the box is empty */
static const struct {
    const char *key, *name, *empty;
    int row;                            /* 0: the model's, 1: made here */
    double min, max, step, rest;
    const char *what;                   /* the table's explanation */
} KNOB[] = {
    { "temperature", N_("Temperature"), "0.8", 0, 0.1, 3.0, 0.01, 0.8,
      N_("How daring: low flat and safe, high more colour") },
    { "top-p", N_("Top-p"), "0.8", 0, 0.1, 1.0, 0.01, 0.8,
      N_("Picks only from the likeliest sounds making up this share") },
    { "top-k", N_("Top-k"), "30", 0, 1, 100, 1, 30, N_("At most this many choices for each tiny sound") },
    { "repetition", N_("Repetition"), "1.1", 0, 1.0, 2.0, 0.01, 1.1,
      N_("Holds him off sounds he just made (no droning); 1: off") },
    { "repetition-window", N_("Window"), "16", 0, 1, 64, 1, 16,
      N_("How many last sounds count as just made (16 ≈ 0.75 s)") },
    { "max-length", N_("Max length"), "3000", 0, 500, 6000, 100, 3000,
      N_("Safety stop for a runaway take (3000 ≈ 2 min)") },
    { "speed", N_("Speed"), "1.0", 1, 0.5, 2.0, 0.01, 1.0, N_("Faster or slower afterwards, the same voice") },
    { "loudness", N_("Loudness"), "-16", 1, -30, -10, 1, -16,
      N_("Kept at this (LUFS), a whisper quieter; 0: as it comes") },
    { "gap", N_("Gap"), N_("auto"), 1, 0, 2.0, 0.05, 0.25, N_("Silence between two pieces, in seconds") },
    { "piece", N_("Piece"), "600", 1, 100, 1500, 50, 600,
      N_("Long texts cut at a sentence end after this many letters") },
};
#define NKNOBS (int) (sizeof KNOB / sizeof *KNOB)
/* Fish Audio's own defaults (fish-speech sampling.py): no repetition penalty, its RAS window 10 */
static const char *const FISH[NKNOBS] = { "0.7", "0.7", "30", "1.0", "10", NULL, NULL, NULL, NULL, NULL };

typedef struct {
    char label[300];
    char pdir[1024];                    /* the persona's folder, "" a file of yours */
    char name[96];                      /* the voice's name */
    char clip[1300];
    char words[600];
    char rest[4096];                    /* its voice.txt's other lines (a [section] of settings per model) */
    int own;                            /* one of slynxvoice's own voices (~/.local/share/slynx/voices) */
} Entry;

static struct {
    SxApp *app;
    SxWindow *win;
    Entry e[MAXV];
    int n;
    char *labels[MAXV];
    SxWidget *l_voice, *voice, *other, *rec, *play_clip, *clip_info;
    pid_t recording;                    /* pw-record's, 0 none */
    int rec_secs, rec_timer;
    SxWidget *l_words, *words, *listen, *keep, *save_as, *vmenu;     /* vmenu: Voice ▾ */
    char for_pdir[1024];                /* --for <persona folder>: Save as… starts on it */
    SxWidget *l_seed, *seed, *what_seed, *keep_seed;
    char model[64];                     /* the voice server's model ("s2-pro" …): whose [section] the table is */
    SxWidget *l_row[2], *l_knob[NKNOBS], *knob[NKNOBS], *slide[NKNOBS], *what[NKNOBS], *reset, *fish;
    SxWidget *l_fine, *fine, *what_fine;      /* the fine codes: sampled (0) or the safest (1) */
    SxWidget *l_denoise, *denoise, *what_denoise;     /* the finished sound: off (0), light (1), strong (2) */
    SxWidget *l_how, *how, *what_how;   /* how it's put together: carry on (0), all at once (1), in pieces (2) */
    int knob_busy;                      /* the box set from here: no echo into its slider */
    SxWidget *text;
    SxWidget *tags_btn;                 /* Tags…: the Tags window (its own, to put wherever you like) */
    SxWidget *status, *gen, *stop, *play, *save;
    char cache[1024];
    char said[1100];                    /* the last take, "" none */
    pid_t player;
    int playing;                        /* 1 the clip, 2 the take */
    int choosing;
} W;

static void say(const char *t)
{
    if (W.win)
        sx_label_set(W.status, t);
}

/* ---- the voices ---- */
static int by_label(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    if (x->own != y->own)
        return y->own - x->own;         /* your own voices first */
    return strcasecmp(x->label, y->label);
}

/* the voices of pdir (a persona's folder, or your own: voices_own_home), labelled "who · name" (who
 * NULL: the name alone) */
static void add_voices(const char *pdir, const char *who, int own)
{
    static Voice v[128];
    int nv = voices_load(pdir, v, 128);
    for (int i = 0; i < nv && W.n < MAXV; i++) {
        Entry *e = &W.e[W.n];
        if (!voice_clip(pdir, v[i].name, e->clip, sizeof e->clip))
            continue;
        if (who)
            snprintf(e->label, sizeof e->label, "%.150s · %.95s", who, v[i].name);
        else
            snprintf(e->label, sizeof e->label, "%.95s", v[i].name);
        snprintf(e->pdir, sizeof e->pdir, "%s", pdir);
        snprintf(e->name, sizeof e->name, "%.95s", v[i].name);
        snprintf(e->words, sizeof e->words, "%.599s", v[i].words);
        snprintf(e->rest, sizeof e->rest, "%s", v[i].rest);
        e->own = own;
        W.n++;
    }
}

/* your own voices (slynxvoice's), then the personas' (AIcoveSX's, when there are any) */
static void load_voices(void)
{
    W.n = 0;
    char dir[1024];
    voices_own_home(dir, sizeof dir);
    add_voices(dir, NULL, 1);
    personas_dir(dir, sizeof dir);
    DIR *d = opendir(dir);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        if (de->d_name[0] == '.')
            continue;
        char pdir[1024], pname[200];
        if (!sx_fits(pdir, "%s/%s", dir, de->d_name))
            continue;
        persona_head(pdir, "name", pname, sizeof pname);
        add_voices(pdir, *pname ? pname : de->d_name, 0);
    }
    if (d)
        closedir(d);
    qsort(W.e, (size_t) W.n, sizeof *W.e, by_label);
}

static void set_items(int pick)
{
    for (int i = 0; i < W.n; i++)
        W.labels[i] = W.e[i].label;
    static const char *none[] = { NULL };
    none[0] = _("No voices yet: Other clip…");
    if (W.n)
        sx_dropdown_set_items(W.voice, (const char *const *) W.labels, W.n, pick);
    else
        sx_dropdown_set_items(W.voice, none, 1, 0);
}

static Entry *current(void)
{
    int i = sx_dropdown_get(W.voice);
    return W.n && i >= 0 && i < W.n ? &W.e[i] : NULL;
}


/* a knob's slider and box: the slider follows the box (empty: it rests at the model's value) */
static int knob_decimals(int k)
{
    int d = 0;
    for (double s = KNOB[k].step; d < 4 && s - (long) s > 1e-9; s *= 10)
        d++;
    return d;
}

static void knob_follow(int k)
{
    const char *t = sx_entry_get(W.knob[k]);
    char *e;
    double v = strtod(t, &e);
    if (!*t || e == t)
        v = KNOB[k].rest;
    if (v < KNOB[k].min)
        v = KNOB[k].min;
    if (v > KNOB[k].max)
        v = KNOB[k].max;
    sx_slider_set(W.slide[k], (int) ((v - KNOB[k].min) / KNOB[k].step + 0.5));
}

static void knob_set(int k, const char *text)
{
    W.knob_busy = 1;
    sx_entry_set(W.knob[k], text);
    W.knob_busy = 0;
    knob_follow(k);
}

static void on_slid(SxWidget *w, void *d)
{
    int k = (int) (intptr_t) d;
    if (W.knob_busy)
        return;
    char t[32];
    snprintf(t, sizeof t, "%.*f", knob_decimals(k), KNOB[k].min + sx_slider_get(w) * KNOB[k].step);
    W.knob_busy = 1;
    sx_entry_set(W.knob[k], t);
    W.knob_busy = 0;
}

static void on_typed(SxWidget *w, void *d)
{
    (void) w;
    if (!W.knob_busy) {
        W.knob_busy = 1;                /* the slider moved from here: not back into the box */
        knob_follow((int) (intptr_t) d);
        W.knob_busy = 0;
    }
}

static void knobs_from(const char *lines)
{
    char v[64];
    for (int k = 0; k < NKNOBS; k++) {
        voiceset_value(lines, KNOB[k].key, v, sizeof v);
        knob_set(k, v);
    }
    voiceset_value(lines, "seed", v, sizeof v);
    sx_entry_set(W.seed, v);
    voiceset_value(lines, "fine-detail", v, sizeof v);
    sx_dropdown_set(W.fine, !strcmp(v, "safest"));
    voiceset_value(lines, "denoise", v, sizeof v);
    sx_dropdown_set(W.denoise, !strcmp(v, "strong") ? 2 : !strcmp(v, "light") ? 1 : 0);
    voiceset_value(lines, "render", v, sizeof v);      /* none: carry on */
    sx_dropdown_set(W.how, !strcmp(v, "whole") ? 1 : !strcmp(v, "pieces") ? 2 : 0);
}


/* keep (a voice.txt's other lines) with the table as the model's [section] (only the set ones):
 * the other models' sections and lines kept (voiceset.c) */
static void knobs_to(const char *keep, char *rest, size_t rn)
{
    char out[2048];
    size_t o = 0, n = sizeof out;
    *out = 0;
    for (int k = 0; k < NKNOBS; k++) {
        char v[64];
        snprintf(v, sizeof v, "%s", sx_entry_get(W.knob[k]));
        sx_trim(v);
        if (*v && o + strlen(KNOB[k].key) + strlen(v) + 4 < n)
            o += (size_t) snprintf(out + o, n - o, "%s: %s\n", KNOB[k].key, v);
    }
    const char *seed = sx_entry_get(W.seed);
    if (*seed && o + strlen(seed) + 8 < n)
        o += (size_t) snprintf(out + o, n - o, "seed: %s\n", seed);
    if (sx_dropdown_get(W.fine) == 1 && o + 20 < n)
        o += (size_t) snprintf(out + o, n - o, "fine-detail: safest\n");
    int dn = sx_dropdown_get(W.denoise);
    if (dn && o + 20 < n)
        o += (size_t) snprintf(out + o, n - o, "denoise: %s\n", dn == 2 ? "strong" : "light");
    int how = sx_dropdown_get(W.how);     /* carry on: none written (it's what a voice does) */
    if (how && o + 20 < n)
        o += (size_t) snprintf(out + o, n - o, "render: %s\n", how == 1 ? "whole" : "pieces");
    voiceset_put(keep, W.model, out, rest, rn);
}

static double knob_num(int k, double unset)
{
    const char *t = sx_entry_get(W.knob[k]);
    char *e;
    double v = strtod(t, &e);
    return *t && e != t ? v : unset;
}

static void tags_model_changed(void);

/* the voice server's model (slynxsys → AI → Voice, as Generate takes it): whose [section] the table
 * shows and saves; its own knobs greyed out when it doesn't take them */
static void find_model(void)
{
    Tool t;
    W.model[0] = 0;
    if (ai_helper(TOOL_KIND_VOICE, NULL, "voice-s2pro,voice-slynx-*", &t))
        voiceset_model(&t, W.model, sizeof W.model);
    if (!*W.model)
        snprintf(W.model, sizeof W.model, "s2-pro");   /* slynx's own voice server */
    char h[200];
    snprintf(h, sizeof h, _("The model (%s)"), voiceset_model_name(W.model));
    sx_label_set(W.l_row[0], h);
    static const char *const OWN[] = { "temperature", "top-p", "top-k", "repetition", "repetition-window", NULL };
    int takes = voiceset_takes_knobs(W.model);
    for (int k = 0; k < NKNOBS; k++)
        for (int i = 0; OWN[i]; i++)
            if (!strcmp(KNOB[k].key, OWN[i])) {
                sx_widget_disable(W.knob[k], !takes);
                sx_widget_disable(W.slide[k], !takes);
            }
    sx_widget_disable(W.fine, !takes);
    tags_model_changed();               /* the Tags window: greyed for a model without tags */
}

static void show_voice(void)
{
    Entry *e = current();
    char t[200] = "";
    if (e) {
        double s = voice_wav_seconds(e->clip);
        if (s > 0)
            snprintf(t, sizeof t, _("%.1f s"), s);
        sx_entry_set(W.words, e->words);
        char set[2048];                 /* its settings for this model (none: the model's own) */
        voiceset_get(e->rest, W.model, set, sizeof set);
        knobs_from(set);
    }
    sx_label_set(W.clip_info, t);
    sx_widget_disable(W.play_clip, !e);
    sx_widget_disable(W.listen, !e);
    char b[400];                        /* Save: into the voice that's open, wherever it lives */
    if (e && *e->pdir)
        snprintf(b, sizeof b, _("Into %s: its words and this table"), e->label);
    else
        snprintf(b, sizeof b, "%s", _("Not a voice yet: Save as… makes one"));
    sx_widget_tip(W.keep, b);
    sx_widget_disable(W.keep, !e);
    sx_widget_disable(W.save_as, !e);

    sx_window_relayout(W.win);
}

static void on_voice(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    show_voice();
}

/* ---- keeping what was chosen ---- */
static void cache_file(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", W.cache, name);
}

static void tags_state_write(FILE *f);         /* the Tags window: open, where, what's folded */
static int tags_state_read(const char *line);   /* 1: one of its lines */

static void save_state(void)
{
    char p[1100];
    cache_file("text.txt", p, sizeof p);
    FILE *f = fopen(p, "w");
    if (f) {
        fputs(sx_textbox_get(W.text), f);
        fclose(f);
    }
    cache_file("state", p, sizeof p);
    f = fopen(p, "w");
    if (f) {
        Entry *e = current();
        fprintf(f, "model=%s\nvoice=%s\nseed=%s\nfine=%d\nhow=%d\ndenoise=%d\n", W.model, e ? e->label : "",
                sx_entry_get(W.seed), sx_dropdown_get(W.fine), sx_dropdown_get(W.how), sx_dropdown_get(W.denoise));
        for (int k = 0; k < NKNOBS; k++)
            fprintf(f, "knob-%s=%s\n", KNOB[k].key, sx_entry_get(W.knob[k]));
        tags_state_write(f);
        fclose(f);
    }
}

static void load_state(void)
{
    char p[1100];
    cache_file("text.txt", p, sizeof p);
    char *t = NULL;
    size_t len = 0;
    FILE *f = fopen(p, "r");
    if (f) {
        if (getdelim(&t, &len, 0, f) < 0) {
            free(t);
            t = NULL;
        }
        fclose(f);
    }
    sx_textbox_set(W.text, t && *t ? t : SAMPLE);
    free(t);
    cache_file("state", p, sizeof p);
    f = fopen(p, "r");
    char line[600];
    int same = 1;                       /* last time's table: only for the same model */
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (tags_state_read(line))
            continue;
        if (!strncmp(line, "model=", 6))
            same = !strcmp(line + 6, W.model);
        else if (!same && (!strncmp(line, "seed=", 5) || !strncmp(line, "fine=", 5) || !strncmp(line, "knob-", 5)))
            continue;
        if (!strncmp(line, "voice=", 6)) {
            for (int i = 0; i < W.n; i++)
                if (!strcmp(W.e[i].label, line + 6)) {
                    sx_dropdown_set(W.voice, i);
                    show_voice();       /* its words and settings; the knobs below: last time's */
                }
        } else if (!strncmp(line, "fine=", 5)) {
            sx_dropdown_set(W.fine, atoi(line + 5) == 1);
        } else if (!strncmp(line, "denoise=", 8)) {
            int d = atoi(line + 8);
            sx_dropdown_set(W.denoise, d >= 0 && d <= 2 ? d : 0);
        } else if (!strncmp(line, "how=", 4)) {
            int h = atoi(line + 4);
            sx_dropdown_set(W.how, h >= 0 && h <= 2 ? h : 0);
        } else if (!strncmp(line, "seed=", 5))
            sx_entry_set(W.seed, line + 5);
        else if (!strncmp(line, "knob-", 5)) {
            char *eq = strchr(line, '=');
            for (int k = 0; eq && k < NKNOBS; k++)
                if ((size_t) (eq - line - 5) == strlen(KNOB[k].key) && !strncmp(line + 5, KNOB[k].key, strlen(KNOB[k].key)))
                    knob_set(k, eq + 1);
        }
    }
    if (f)
        fclose(f);
}

/* ---- playing ---- */
static void play_buttons(void)
{
    sx_button_set_text(W.play_clip, W.playing == 1 ? "■" : "▶");
    char t[100];
    snprintf(t, sizeof t, W.playing == 2 ? "■ %s" : "▶ %s", W.playing == 2 ? _("Stop playing") : _("Play"));
    sx_button_set_text(W.play, t);
    sx_widget_disable(W.play, !*W.said && W.playing != 2);
    sx_window_relayout(W.win);
}

static void played(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) code;
    (void) out;
    (void) data;
    W.player = 0;
    W.playing = 0;
    if (W.win)
        play_buttons();
}

static void stop_playing(void)
{
    if (W.player > 0)
        kill(-W.player, SIGTERM);
    W.player = 0;
    W.playing = 0;
}

static void play(const char *file, int which)
{
    stop_playing();
    char *mpv[] = { "mpv", "--no-video", "--really-quiet", (char *) file, NULL };
    char *ffplay[] = { "ffplay", "-nodisp", "-autoexit", "-loglevel", "quiet", (char *) file, NULL };
    char *pw[] = { "pw-play", (char *) file, NULL };
    char *pa[] = { "paplay", (char *) file, NULL };
    char *const *use = sx_in_path("mpv") ? mpv : sx_in_path("ffplay") ? ffplay : sx_in_path("pw-play") ? pw : pa;
    W.player = sx_run_async(W.app, use, NULL, NULL, SX_RUN_QUIET, played, NULL);
    if (W.player <= 0) {
        W.player = 0;
        say(_("Nothing here can play it (mpv, ffplay, pw-play, paplay)."));
        return;
    }
    W.playing = which;
    play_buttons();
}

static void on_play_clip(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    Entry *e = current();
    if (W.playing == 1) {
        stop_playing();
        play_buttons();
    } else if (e)
        play(e->clip, 1);
}

static void on_play(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (W.playing == 2) {
        stop_playing();
        play_buttons();
    } else if (*W.said)
        play(W.said, 2);
}

/* ---- another clip: any sound file, its first 30 s ---- */
static void use_file(const char *path, const char *label)
{
    char clip[1100];
    cache_file("other-clip.wav", clip, sizeof clip);
    char secs[16];
    snprintf(secs, sizeof secs, "%d", VOICE_MAX_SECONDS);
    char *argv[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", (char *) path, "-t", secs, "-ac", "1", "-ar", "44100",
                     "-c:a", "pcm_s16le", clip, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0) {
        say(_("ffmpeg couldn't read it."));
        return;
    }
    int i;
    for (i = 0; i < W.n && *W.e[i].pdir; i++)
        ;
    if (i == W.n && W.n < MAXV)
        W.n++;
    if (i == W.n)
        return;
    Entry *e = &W.e[i];
    const char *base = strrchr(path, '/');
    if (label)
        snprintf(e->label, sizeof e->label, "%s", label);
    else
        snprintf(e->label, sizeof e->label, _("File: %s"), base ? base + 1 : path);
    e->pdir[0] = e->name[0] = e->words[0] = e->rest[0] = 0;
    e->own = 0;
    snprintf(e->clip, sizeof e->clip, "%s", clip);
    set_items(i);
    show_voice();
    say(_("Listen fills in its words."));
}

static void chosen(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    W.choosing = 0;
    if (!W.win || code != 0 || !out || !*out)
        return;
    char path[4096];
    snprintf(path, sizeof path, "%s", out);
    path[strcspn(path, "\n")] = 0;
    use_file(path, NULL);
}

/* slynxvoice <path>: a persona's voice folder (that voice, with its own settings), another folder
 * with a clip.wav, or a sound file (both as Other clip…) */
static void import_zip(const char *path);

static void open_arg(const char *arg)
{
    char want[PATH_MAX], has[PATH_MAX], d[1100], clip[PATH_MAX + 16];
    struct stat st;
    if (!realpath(arg, want) || stat(want, &st) != 0) {
        say(_("That voice or file isn't there."));
        return;
    }
    size_t wl = strlen(want);
    if (!S_ISDIR(st.st_mode) && wl > 4 && !strcasecmp(want + wl - 4, ".zip")) {
        import_zip(want);               /* a voice as one file (.voice.zip): one of yours now */
        return;
    }
    if (!S_ISDIR(st.st_mode)) {
        use_file(want, NULL);
        return;
    }
    for (int i = 0; i < W.n; i++) {
        if (!*W.e[i].pdir)
            continue;
        voices_dir(W.e[i].pdir, d, sizeof d);
        char v[1300];
        if (sx_fits(v, "%s/%s", d, W.e[i].name) && realpath(v, has) && !strcmp(has, want)) {
            sx_dropdown_set(W.voice, i);
            show_voice();
            return;
        }
    }
    snprintf(clip, sizeof clip, "%s/clip.wav", want);
    if (access(clip, R_OK) == 0)
        use_file(clip, NULL);
    else
        say(_("That folder has no clip.wav."));
}

static void on_other(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (W.choosing)
        return;
    const char *home = getenv("HOME");
    char start[1024];
    snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, chosen, NULL) > 0)
        W.choosing = 1;
    else
        say(_("The file chooser didn't start."));
}

/* ---- recording a clip: up to 30 s (pw-record, listen.c), then as Other clip… ---- */
static void rec_show(void)
{
    sx_button_set_text(W.rec, W.recording ? _("■ Stop") : _("● Record"));
    if (W.recording) {
        char t[200];
        snprintf(t, sizeof t, _("Recording … %d s (Stop, or it stops at %d s)"), W.rec_secs, VOICE_MAX_SECONDS);
        say(t);
    }
    sx_window_relayout(W.win);
}

static void rec_tick(SxApp *app, void *data)
{
    (void) app;
    (void) data;
    W.rec_timer = 0;
    if (!W.recording)
        return;
    if (++W.rec_secs >= VOICE_MAX_SECONDS) {
        rec_stop(W.app, W.recording);
        return;
    }
    rec_show();
    W.rec_timer = sx_after(W.app, 1000, rec_tick, NULL);
}

static void rec_ended(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) code;
    (void) out;
    (void) data;
    W.recording = 0;
    if (W.rec_timer)
        sx_after_cancel(W.app, W.rec_timer);
    W.rec_timer = 0;
    if (!W.win)
        return;
    rec_show();
    char wav[1100];
    cache_file("recorded.wav", wav, sizeof wav);
    double secs = voice_wav_seconds(wav);
    if (secs <= 0) {                    /* a header, no sound */
        unlink(wav);
        say(_("The recording didn't work (is there a microphone?)."));
        return;
    }
    char label[100];
    snprintf(label, sizeof label, _("Recorded: %.1f s"), secs);
    use_file(wav, label);
}

static void on_rec(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (W.recording) {
        rec_stop(W.app, W.recording);
        return;
    }
    stop_playing();
    play_buttons();
    char wav[1100], msg[300] = "";
    cache_file("recorded.wav", wav, sizeof wav);
    W.recording = rec_start(W.app, wav, 44100, rec_ended, NULL, msg, sizeof msg);
    if (!W.recording) {
        say(*msg ? msg : _("The recording didn't work (is there a microphone?)."));
        return;
    }
    W.rec_secs = 0;
    rec_show();
    W.rec_timer = sx_after(W.app, 1000, rec_tick, NULL);
}

/* ---- Save as…: the clip, its words and the table as a new voice ----
 * For: your own voices (slynxvoice's), or a persona's. It starts on the persona whose voice is open
 * (from AIcoveSX: that persona), else on yours; for a persona the name is its next free <name>_<n>. */
#define MAXP 64
static struct {
    SxWindow *win;
    SxWidget *l_for, *forwho, *l_name, *name, *l_source, *source, *status, *save, *cancel;
    char pdir[MAXP][1024], pname[MAXP][128];
    const char *items[MAXP + 1];
    int np;
    char auto_name[100];                /* the name put in for the one chosen: replaced when For changes */
} D;

static void paint(SxWindow *w, SxCanvas *c, void *data);
static int place_right(SxWidget *wd, int right, int y, int h);

static void as_layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_px(a, a->theme.padding), ch = sx_control_height(a);
    int left = 2 * pad, right = w->w - 2 * pad, y = 2 * pad, label = sx_px(a, 80), fx = left + label;
    sx_widget_place(D.l_for, left, y, label - pad, ch);
    sx_widget_place(D.forwho, fx, y, right - fx, ch);
    y += ch + pad;
    sx_widget_place(D.l_name, left, y, label - pad, ch);
    sx_widget_place(D.name, fx, y, right - fx, ch);
    y += ch + pad;
    sx_widget_place(D.l_source, left, y, label - pad, ch);
    sx_widget_place(D.source, fx, y, right - fx, ch);
    int bottom = w->h - 2 * pad - ch;
    int x = place_right(D.save, right, bottom, ch);
    x = place_right(D.cancel, x - pad, bottom, ch);
    sx_widget_place(D.status, left, bottom, x - pad - left, ch);
}

static void as_gone(SxWindow *w, void *data)
{
    (void) w;
    (void) data;
    D.win = NULL;
}

/* For changed: a persona's next free name in the field, unless you typed one of your own */
static void as_for(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    int i = sx_dropdown_get(D.forwho);
    char now[100];
    snprintf(now, sizeof now, "%s", sx_entry_get(D.name));
    if (*now && strcmp(now, D.auto_name))
        return;
    D.auto_name[0] = 0;
    if (i > 0)
        voice_free_name(D.pdir[i - 1], D.pname[i - 1], D.auto_name, sizeof D.auto_name);
    sx_entry_set(D.name, D.auto_name);
}

static void as_cancel(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (D.win)
        sx_window_close(D.win);
}

static void as_save(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    Entry *e = current();
    if (!e || !D.win)
        return;
    double secs = voice_wav_seconds(e->clip);
    if (secs < VOICE_MIN_SECONDS) {
        char m[200];
        snprintf(m, sizeof m, _("Too short: a voice needs %d s at least."), VOICE_MIN_SECONDS);
        sx_label_set(D.status, m);
        return;
    }
    Voice v;
    memset(&v, 0, sizeof v);
    snprintf(v.name, sizeof v.name, "%s", sx_entry_get(D.name));
    snprintf(v.source, sizeof v.source, "%s", sx_entry_get(D.source));
    snprintf(v.words, sizeof v.words, "%s", sx_entry_get(W.words));
    sx_trim(v.name);
    sx_trim(v.source);
    sx_trim(v.words);
    knobs_to("", v.rest, sizeof v.rest);    /* the table, as this model's settings */
    /* the clip copied (a persona's stays where it is): a WAV of its first 30 s, moved in by voice_store */
    char copy[1100], secs_s[16], home[1024], msg[400] = "";
    cache_file("save-as.wav", copy, sizeof copy);
    snprintf(secs_s, sizeof secs_s, "%d", VOICE_MAX_SECONDS);
    char *argv[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", e->clip, "-t", secs_s, "-ac", "1", "-ar", "44100",
                     "-c:a", "pcm_s16le", copy, NULL };
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0) {
        sx_label_set(D.status, _("ffmpeg couldn't read it."));
        return;
    }
    int who = sx_dropdown_get(D.forwho);
    if (who > 0)
        snprintf(home, sizeof home, "%s", D.pdir[who - 1]);
    else
        voices_own_home(home, sizeof home);
    if (!voice_store(home, &v, "", copy, msg, sizeof msg)) {
        unlink(copy);
        sx_label_set(D.status, msg);
        return;
    }
    char t[300];
    if (who > 0)
        voices_tell_aicovesx(home, "", v.name);    /* its persona window and list follow */
    if (who > 0)
        snprintf(t, sizeof t, _("Saved for %s as %s."), D.pname[who - 1], v.name);
    else
        snprintf(t, sizeof t, _("Saved as %s: one of your voices now."), v.name);
    sx_window_close(D.win);
    load_voices();                      /* the new one picked */
    int pick = 0;
    for (int i = 0; i < W.n; i++)
        if (!strcmp(W.e[i].pdir, home) && !strcmp(W.e[i].name, v.name))
            pick = i;
    set_items(pick);
    show_voice();
    say(t);
}

static void on_save_as(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (D.win) {
        sx_window_present(D.win);
        return;
    }
    if (!current()) {
        say(_("Choose a voice first (or Other clip…)."));
        return;
    }
    D.win = sx_window_new(W.app, _("Save as a voice"), 520, 236, 420, 216, paint, NULL, NULL);
    if (!D.win)
        return;
    /* For: yours, then the personas (by name); the one whose voice is open first chosen */
    Entry *e = current();
    char dir[1024];
    D.np = 0;
    D.items[0] = _("Your voices");
    personas_dir(dir, sizeof dir);
    DIR *pd = opendir(dir);
    struct dirent *de;
    while (pd && D.np < MAXP && (de = readdir(pd))) {
        if (de->d_name[0] == '.' || !sx_fits(D.pdir[D.np], "%s/%s", dir, de->d_name))
            continue;
        struct stat st;
        if (stat(D.pdir[D.np], &st) != 0 || !S_ISDIR(st.st_mode))
            continue;
        persona_head(D.pdir[D.np], "name", D.pname[D.np], sizeof D.pname[D.np]);
        if (!*D.pname[D.np])
            snprintf(D.pname[D.np], sizeof D.pname[D.np], "%.120s", de->d_name);
        D.np++;
    }
    if (pd)
        closedir(pd);
    for (int a = 0; a < D.np; a++)      /* by name */
        for (int b = a + 1; b < D.np; b++)
            if (strcasecmp(D.pname[b], D.pname[a]) < 0) {
                char tp[1024], tn[128];
                memcpy(tp, D.pdir[a], sizeof tp), memcpy(D.pdir[a], D.pdir[b], sizeof tp), memcpy(D.pdir[b], tp, sizeof tp);
                memcpy(tn, D.pname[a], sizeof tn), memcpy(D.pname[a], D.pname[b], sizeof tn), memcpy(D.pname[b], tn, sizeof tn);
            }
    int pick = 0;
    for (int i = 0; i < D.np; i++) {
        D.items[i + 1] = D.pname[i];
        if (e && *e->pdir && !e->own && !strcmp(e->pdir, D.pdir[i]))
            pick = i + 1;
        else if (!pick && *W.for_pdir && !strcmp(W.for_pdir, D.pdir[i]))
            pick = i + 1;               /* slynxvoice --for: that persona */
    }
    D.l_for = sx_label_new(D.win, _("For"), SX_LABEL_DIM);
    D.forwho = sx_dropdown_new(D.win, D.items, D.np + 1, pick);
    sx_widget_on_change(D.forwho, as_for, NULL);
    D.l_name = sx_label_new(D.win, _("Name"), SX_LABEL_DIM);
    D.name = sx_entry_new(D.win, "", _("Narrator"));
    D.auto_name[0] = 0;
    if (pick > 0) {
        voice_free_name(D.pdir[pick - 1], D.pname[pick - 1], D.auto_name, sizeof D.auto_name);
        sx_entry_set(D.name, D.auto_name);
    }
    D.l_source = sx_label_new(D.win, _("Source"), SX_LABEL_DIM);
    D.source = sx_entry_new(D.win, "", _("own voice, made up, or with whose yes"));
    D.status = sx_label_new(D.win, "", SX_LABEL_DIM);
    D.cancel = sx_button_new(D.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(D.cancel, as_cancel, NULL);
    D.save = sx_button_new(D.win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(D.save, as_save, NULL);
    D.win->layout = as_layout;
    D.win->on_destroy = as_gone;
    sx_window_relayout(D.win);
    sx_window_focus(D.win, D.name);
}

/* ---- a voice as one file: Export… and Import… ----
 * <name>.voice.zip (a zip; millerSX knows the ending: its icon, a double click imports it here) with
 * <name>/clip.wav (a WAV of 15 to 30 s, 5 MB at most) and <name>/voice.txt (its source,
 * words and a [section] of settings per model): what AIcoveSX's persona export carries as
 * Name/voice/, which Import takes too. Export only with "my own or a made-up voice" ticked. Import:
 * unzipped into a folder of its own (unzip refuses names that climb out), only plain files taken
 * (no links), the clip made anew by ffmpeg, it has to say whose voice it is; one of your own then. */
#define VOICE_FILE_MB 5

static struct {
    SxWindow *win;
    SxWidget *mine, *status, *go, *cancel;
    char pdir[1024], name[96];
} X;

static int tmp_dir(char *out, size_t n)
{
    const char *base = getenv("XDG_RUNTIME_DIR");
    snprintf(out, n, "%s/slynxvoice-XXXXXX", base && *base == '/' ? base : "/tmp");
    return mkdtemp(out) ? 0 : -1;
}

static void tmp_gone(const char *dir)
{
    char *argv[] = { "rm", "-rf", "--", (char *) dir, NULL };
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
}

static int plain_file(const char *path, long long *size)  /* a plain file, not a link */
{
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return 0;
    if (size)
        *size = st.st_size;
    return 1;
}

/* a clip fit to pass on: a plain WAV file of 15 to 30 s, 5 MB at most; why not into msg */
static int clip_fits(const char *clip, char *msg, size_t n)
{
    long long size;
    double secs = voice_wav_seconds(clip);
    if (!plain_file(clip, &size) || secs <= 0)
        snprintf(msg, n, "%s", _("Its clip isn't a WAV."));
    else if (secs < VOICE_MIN_SECONDS - 0.05)
        snprintf(msg, n, _("Too short: a voice needs %d s at least."), VOICE_MIN_SECONDS);
    else if (secs > VOICE_MAX_SECONDS + 0.5 || size > VOICE_FILE_MB * 1024LL * 1024)
        snprintf(msg, n, _("Too long: %d s and %d MB at most."), VOICE_MAX_SECONDS, VOICE_FILE_MB);
    else
        return 1;
    return 0;
}

static void ex_layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_px(a, a->theme.padding), ch = sx_control_height(a);
    int left = 2 * pad, right = w->w - 2 * pad;
    sx_widget_place(X.mine, left, 2 * pad, right - left, ch);
    int bottom = w->h - 2 * pad - ch;
    int x = place_right(X.go, right, bottom, ch);
    x = place_right(X.cancel, x - pad, bottom, ch);
    sx_widget_place(X.status, left, bottom, x - pad - left, ch);
}

static void ex_gone(SxWindow *w, void *data)
{
    (void) w;
    (void) data;
    X.win = NULL;
}

static void ex_cancel(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (X.win)
        sx_window_close(X.win);
}

static void ex_ticked(SxWidget *w, void *d)
{
    (void) d;
    sx_widget_disable(X.go, !sx_check_get(w));
}

static void ex_to(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    W.choosing = 0;
    if (code != 0 || !out || !*out)
        return;
    char path[1200], msg[300] = "", dir[1100], tmp[300], src[1300];
    snprintf(path, sizeof path, "%s", out);
    path[strcspn(path, "\r\n")] = 0;
    size_t l = strlen(path);                /* it ends in .voice.zip: millerSX knows it's a voice */
    if (l >= 4 && !strcasecmp(path + l - 4, ".zip") && (l < 10 || strcasecmp(path + l - 10, ".voice.zip")))
        path[l -= 4] = 0;
    if (l < 10 || strcasecmp(path + l - 10, ".voice.zip"))
        strncat(path, ".voice.zip", sizeof path - l - 1);
    if (tmp_dir(tmp, sizeof tmp) != 0) {
        say(_("Couldn't make a folder to pack it in."));
        return;
    }
    Voice v;
    int ok = sx_fits(dir, "%s/%s", tmp, X.name) && sx_mkdirs(dir, 0755) == 0 &&
             voice_get(X.pdir, X.name, &v) && voice_clip(X.pdir, X.name, src, sizeof src);
    char clip[1300], txt[1300];
    snprintf(clip, sizeof clip, "%s/clip.wav", dir);
    snprintf(txt, sizeof txt, "%s/voice.txt", dir);
    v.from[0] = 0;                      /* where it came from here: not for others */
    if (ok) {
        char *cp[] = { "cp", "--", src, clip, NULL };
        ok = sx_run(cp, NULL, NULL, SX_RUN_QUIET, NULL) == 0 && voice_txt_write(txt, &v) == 0;
    }
    if (ok) {
        unlink(path);                   /* zip would add to one that's there */
        char *zip[] = { "zip", "-r", "-q", path, X.name, NULL };
        ok = sx_run(zip, NULL, tmp, SX_RUN_QUIET, NULL) == 0;
        if (!ok)
            snprintf(msg, sizeof msg, "%s", _("zip didn't work (is it installed?)."));
    }
    tmp_gone(tmp);
    if (!ok) {
        say(*msg ? msg : _("Couldn't pack it."));
        return;
    }
    snprintf(msg, sizeof msg, _("Exported: %s"), path);
    say(msg);
}

static void ex_go(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!X.win || !sx_check_get(X.mine) || W.choosing)
        return;
    char clip[1300], msg[200];
    if (!voice_clip(X.pdir, X.name, clip, sizeof clip) || !clip_fits(clip, msg, sizeof msg)) {
        sx_label_set(X.status, voice_clip(X.pdir, X.name, clip, sizeof clip) ? msg : _("It has no clip."));
        return;
    }
    const char *home = getenv("HOME");
    char dir[1024], name[120];
    snprintf(dir, sizeof dir, "%s", home ? home : "/");
    snprintf(name, sizeof name, "%s.voice.zip", X.name);
    char *argv[] = { "millersx", "--choose", "save", name, dir, NULL };
    sx_window_close(X.win);
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, ex_to, NULL) > 0)
        W.choosing = 1;
    else
        say(_("The file chooser didn't start."));
}

static void on_export(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    Entry *e = current();
    if (!e || !*e->pdir) {
        say(_("Export takes a saved voice: Save as… first."));
        return;
    }
    if (X.win) {
        sx_window_present(X.win);
        return;
    }
    snprintf(X.pdir, sizeof X.pdir, "%s", e->pdir);
    snprintf(X.name, sizeof X.name, "%s", e->name);
    char t[200];
    snprintf(t, sizeof t, _("Export %s"), e->label);
    X.win = sx_window_new(W.app, t, 520, 150, 420, 130, paint, NULL, NULL);
    if (!X.win)
        return;
    X.mine = sx_toggle_new(X.win, _("My own or a made-up voice, I'm responsible for it"), 0);
    sx_widget_on_change(X.mine, ex_ticked, NULL);
    X.status = sx_label_new(X.win, "", SX_LABEL_DIM);
    X.cancel = sx_button_new(X.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(X.cancel, ex_cancel, NULL);
    X.go = sx_button_new(X.win, _("Export…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(X.go, ex_go, NULL);
    sx_widget_disable(X.go, 1);
    X.win->layout = ex_layout;
    X.win->on_destroy = ex_gone;
    sx_window_relayout(X.win);
}

/* the voice in an unzipped folder: <name>/clip.wav, a persona's <Name>/voice/clip.wav, or clip.wav
 * on top (named after the zip); its folder and name, 1 found */
static int find_packed(const char *tmp, const char *zipname, char *dir, size_t dn, char *name, size_t nn)
{
    char p[1400];
    if (sx_fits(p, "%s/clip.wav", tmp) && plain_file(p, NULL)) {
        snprintf(dir, dn, "%s", tmp);
        snprintf(name, nn, "%s", zipname);
        return 1;
    }
    DIR *d = opendir(tmp);
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        static const char *const IN[] = { "", "/voice" };
        for (int k = 0; k < 2 && !found; k++)
            if (sx_fits(p, "%s/%s%s/clip.wav", tmp, e->d_name, IN[k]) && plain_file(p, NULL)) {
                snprintf(dir, dn, "%.*s", (int) (strlen(p) - 9), p);
                snprintf(name, nn, "%.95s", e->d_name);
                found = 1;
            }
    }
    if (d)
        closedir(d);
    return found;
}

static void import_zip(const char *path)
{
    char tmp[300], dir[1400], name[100], msg[400] = "";
    size_t l = strlen(path);
    if (l < 4 || strcasecmp(path + l - 4, ".zip")) {
        say(_("A voice comes as a .zip."));
        return;
    }
    if (tmp_dir(tmp, sizeof tmp) != 0) {
        say(_("Couldn't make a folder to unpack it in."));
        return;
    }
    /* unzip refuses names that climb out (/, ..): what's packed stays in tmp */
    char *argv[] = { "unzip", "-q", "-o", (char *) path, "-d", tmp, NULL };
    const char *base = strrchr(path, '/');
    char zipname[100];
    base = base ? base + 1 : path;
    size_t bl = strlen(base), cut = bl >= 10 && !strcasecmp(base + bl - 10, ".voice.zip") ? 10 : 4;
    snprintf(zipname, sizeof zipname, "%.*s", (int) (bl - cut), base);
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) != 0 || !find_packed(tmp, zipname, dir, sizeof dir, name, sizeof name)) {
        tmp_gone(tmp);
        say(_("There's no voice in it (a clip.wav)."));
        return;
    }
    char clip[1500], txt[1500], made[1100];
    snprintf(clip, sizeof clip, "%s/clip.wav", dir);
    snprintf(txt, sizeof txt, "%s/voice.txt", dir);
    Voice v;
    memset(&v, 0, sizeof v);
    long long tsize = 0;
    if (plain_file(txt, &tsize) && tsize < 65536)
        voice_txt_read(txt, &v);
    sx_trim(v.source);
    int ok = clip_fits(clip, msg, sizeof msg);
    if (ok && !*v.source) {
        snprintf(msg, sizeof msg, "%s", _("It doesn't say whose voice it is: not taken."));
        ok = 0;
    }
    if (ok) {                           /* the clip made anew: only sound comes in */
        cache_file("import.wav", made, sizeof made);
        char secs[16];
        snprintf(secs, sizeof secs, "%d", VOICE_MAX_SECONDS);
        char *ff[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", clip, "-t", secs, "-ac", "1", "-ar", "44100",
                       "-c:a", "pcm_s16le", "-map_metadata", "-1", made, NULL };
        ok = sx_run(ff, NULL, NULL, SX_RUN_QUIET, NULL) == 0;
        if (!ok)
            snprintf(msg, sizeof msg, "%s", _("ffmpeg couldn't read it."));
    }
    tmp_gone(tmp);
    if (!ok) {
        say(msg);
        return;
    }
    /* a name of its own among yours: Name, else Name (2) … */
    char home[1024], vdir[1200];
    voices_own_home(home, sizeof home);
    voices_dir(home, vdir, sizeof vdir);
    for (int k = 1; k < 100; k++) {
        if (k == 1)
            snprintf(v.name, sizeof v.name, "%.90s", name);
        else
            snprintf(v.name, sizeof v.name, "%.85s (%d)", name, k);
        char p[1400];
        if (!voice_name_ok(v.name) || (sx_fits(p, "%s/%s", vdir, v.name) && access(p, F_OK) != 0))
            break;
    }
    v.from[0] = 0;
    if (!voice_store(home, &v, "", made, msg, sizeof msg)) {
        unlink(made);
        say(msg);
        return;
    }
    load_voices();
    int pick = 0;
    for (int i = 0; i < W.n; i++)
        if (W.e[i].own && !strcmp(W.e[i].name, v.name))
            pick = i;
    set_items(pick);
    show_voice();
    snprintf(msg, sizeof msg, _("Imported: %s, one of your voices now."), v.name);
    say(msg);
}

static void im_from(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    W.choosing = 0;
    if (code != 0 || !out || !*out)
        return;
    char path[1200];
    snprintf(path, sizeof path, "%s", out);
    path[strcspn(path, "\r\n")] = 0;
    import_zip(path);
}

static void on_import(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (W.choosing)
        return;
    const char *home = getenv("HOME");
    char start[1024];
    snprintf(start, sizeof start, "%s/Downloads", home ? home : "");
    if (access(start, F_OK) != 0)
        snprintf(start, sizeof start, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "file", start, NULL };
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, im_from, NULL) > 0)
        W.choosing = 1;
    else
        say(_("The file chooser didn't start."));
}

/* ---- Voice ▾: Rename…, Delete…, Export…, Import… ----
 * Rename… also says whose voice it is (its source). A persona's voice renamed: its persona.txt follows;
 * renamed, deleted or saved for a persona: the AIcoveSX that runs hears of it (voices.c). */
static struct {
    SxWindow *win;
    int del;                            /* 1: the "into the trash?" question, 0: Rename… */
    SxWidget *l_name, *name, *l_source, *source, *question, *status, *go, *cancel;
    char pdir[1024], old[96];
} N;

static void nm_layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_px(a, a->theme.padding), ch = sx_control_height(a);
    int left = 2 * pad, right = w->w - 2 * pad, y = 2 * pad, label = sx_px(a, 80), fx = left + label;
    if (N.del)
        sx_widget_place(N.question, left, y, right - left, ch);
    else {
        sx_widget_place(N.l_name, left, y, label - pad, ch);
        sx_widget_place(N.name, fx, y, right - fx, ch);
        y += ch + pad;
        sx_widget_place(N.l_source, left, y, label - pad, ch);
        sx_widget_place(N.source, fx, y, right - fx, ch);
    }
    int bottom = w->h - 2 * pad - ch;
    int x = place_right(N.go, right, bottom, ch);
    x = place_right(N.cancel, x - pad, bottom, ch);
    sx_widget_place(N.status, left, bottom, x - pad - left, ch);
}

static void nm_gone(SxWindow *w, void *data)
{
    (void) w;
    (void) data;
    N.win = NULL;
}

static void nm_cancel(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (N.win)
        sx_window_close(N.win);
}

/* the list again, the voice of pdir called name picked (none: the first) */
static void reload_pick(const char *pdir, const char *name)
{
    load_voices();
    int pick = 0;
    for (int i = 0; name && i < W.n; i++)
        if (!strcmp(W.e[i].pdir, pdir) && !strcmp(W.e[i].name, name))
            pick = i;
    set_items(W.n ? pick : -1);
    show_voice();
}

static int is_persona_voice(const char *pdir)
{
    char home[1024];
    voices_own_home(home, sizeof home);
    return strcmp(pdir, home) != 0;
}

static void nm_go(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (!N.win)
        return;
    char msg[400] = "", t[400];
    if (N.del) {
        if (!voice_remove(N.pdir, N.old)) {
            snprintf(msg, sizeof msg, _("%s couldn't go into the trash."), N.old);
            sx_label_set(N.status, msg);
            return;
        }
        if (is_persona_voice(N.pdir))
            voices_tell_aicovesx(N.pdir, N.old, "");
        snprintf(t, sizeof t, _("%s is in the trash."), N.old);
        sx_window_close(N.win);
        reload_pick(N.pdir, NULL);
        say(t);
        return;
    }
    Voice v;
    if (!voice_get(N.pdir, N.old, &v)) {
        sx_label_set(N.status, _("That voice isn't there any more."));
        return;
    }
    snprintf(v.name, sizeof v.name, "%s", sx_entry_get(N.name));
    snprintf(v.source, sizeof v.source, "%s", sx_entry_get(N.source));
    sx_trim(v.name);
    sx_trim(v.source);
    if (!voice_store(N.pdir, &v, N.old, NULL, msg, sizeof msg)) {   /* renamed: its folder moves */
        sx_label_set(N.status, msg);
        return;
    }
    if (is_persona_voice(N.pdir) && strcmp(N.old, v.name)) {
        voice_persona_follows(N.pdir, N.old, v.name);
        voices_tell_aicovesx(N.pdir, N.old, v.name);
    }
    snprintf(t, sizeof t, _("Saved: %s."), v.name);
    sx_window_close(N.win);
    reload_pick(N.pdir, v.name);
    say(t);
}

static void nm_open(int del)
{
    Entry *e = current();
    if (!e || !*e->pdir) {
        say(_("That takes a saved voice: Save as… first."));
        return;
    }
    if (N.win)
        sx_window_close(N.win);
    memset(&N, 0, sizeof N);
    N.del = del;
    snprintf(N.pdir, sizeof N.pdir, "%s", e->pdir);
    snprintf(N.old, sizeof N.old, "%s", e->name);
    char title[300];
    snprintf(title, sizeof title, del ? _("Delete %s") : _("Rename %s"), e->label);
    N.win = sx_window_new(W.app, title, 520, del ? 140 : 190, 420, del ? 120 : 170, paint, NULL, NULL);
    if (!N.win)
        return;
    if (del) {
        char q[300];
        snprintf(q, sizeof q, _("%s into the trash: its clip, words and settings?"), e->label);
        N.question = sx_label_new(N.win, q, SX_LABEL_NORMAL);
    } else {
        Voice v;
        voice_get(e->pdir, e->name, &v);
        N.l_name = sx_label_new(N.win, _("Name"), SX_LABEL_DIM);
        N.name = sx_entry_new(N.win, e->name, "");
        N.l_source = sx_label_new(N.win, _("Source"), SX_LABEL_DIM);
        N.source = sx_entry_new(N.win, v.source, _("own voice, made up, or with whose yes"));
    }
    N.status = sx_label_new(N.win, "", SX_LABEL_DIM);
    N.cancel = sx_button_new(N.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(N.cancel, nm_cancel, NULL);
    N.go = sx_button_new(N.win, del ? _("Delete") : _("Save"), del ? SX_BUTTON_NORMAL : SX_BUTTON_ACCENT);
    sx_widget_on_change(N.go, nm_go, NULL);
    N.win->layout = nm_layout;
    N.win->on_destroy = nm_gone;
    sx_window_relayout(N.win);
    if (!del)
        sx_window_focus(N.win, N.name);
}

static void on_export(SxWidget *w, void *d);
static void on_import(SxWidget *w, void *d);

static void vmenu_pick(SxMenu *m, int item, void *data)
{
    (void) m;
    (void) data;
    if (item == 0)
        nm_open(0);
    else if (item == 1)
        nm_open(1);
    else if (item == 2)
        on_export(NULL, NULL);
    else
        on_import(NULL, NULL);
}

static SxMenu *vmenu_make(SxWidget *w, void *data)
{
    (void) w;
    (void) data;
    SxMenu *m = sx_menu_new(W.app);
    sx_menu_add(m, _("Rename…"), vmenu_pick, NULL);
    sx_menu_add(m, _("Delete…"), vmenu_pick, NULL);
    sx_menu_add(m, _("Export…"), vmenu_pick, NULL);
    sx_menu_add(m, _("Import…"), vmenu_pick, NULL);
    return m;
}

/* ---- the clip's words ---- */
static void heard(const char *text, const char *error, void *data)
{
    (void) data;
    if (!W.win)
        return;
    sx_widget_disable(W.listen, 0);
    if (!text) {
        say(error ? error : _("Nothing heard."));
        return;
    }
    sx_entry_set(W.words, text);
    say(_("Words heard. Keep writes them into the voice."));
}

static void on_listen(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    Entry *e = current();
    char msg[300] = "";
    if (!e)
        return;
    if (!listen_file(W.app, e->clip, heard, NULL, msg, sizeof msg)) {
        say(*msg ? msg : _("Listen didn't start."));
        return;
    }
    sx_widget_disable(W.listen, 1);
    say(_("Listening to the clip …"));
}

static void on_keep(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    Entry *e = current();
    char p[1400];
    if (e && !*e->pdir) {               /* a clip that isn't a voice yet: Save as… */
        on_save_as(NULL, NULL);
        return;
    }
    if (!e || !sx_fits(p, "%s/voices/%s/voice.txt", e->pdir, e->name))
        return;
    Voice v;
    memset(&v, 0, sizeof v);
    voice_txt_read(p, &v);
    snprintf(v.words, sizeof v.words, "%s", sx_entry_get(W.words));
    char rest[4096];
    knobs_to(v.rest, rest, sizeof rest);
    snprintf(v.rest, sizeof v.rest, "%s", rest);
    if (voice_txt_write(p, &v) != 0) {
        say(_("Couldn't write the voice's voice.txt."));
        return;
    }
    snprintf(e->words, sizeof e->words, "%s", v.words);
    snprintf(e->rest, sizeof e->rest, "%s", v.rest);
    char t[400];
    snprintf(t, sizeof t, _("Saved for %s: its words and its settings for %s."), e->label,
             voiceset_model_name(W.model));
    say(t);
}

/* ---- tags into the text ---- */
static void put_tag(const char *tag)
{
    size_t from, to;
    sx_textbox_selection(W.text, &from, &to);
    const char *t = sx_textbox_get(W.text);
    char s[200];
    int space = from > 0 && t[from - 1] != ' ' && t[from - 1] != '\n';
    snprintf(s, sizeof s, "%s[%s] ", space ? " " : "", tag);
    sx_textbox_replace_bytes(W.text, from, to, s);
    sx_window_focus(W.win, W.text);
}

/* ---- the Tags window: every tag in sight, a click puts it in at the cursor ----
 * Its own window, to put wherever you like (next to this one, another screen); Tags… opens it. The
 * groups (Moods, Speaking, Sounds, Pauses) fold; under each its families, the tags as small buttons in
 * rows; your own words with Add at the bottom. A model that takes no tags: they're greyed out, Pauses
 * not (silence made here). Open or not, where and how big, what's folded: kept with the rest (state). */
#define MAXCHIPS 400
#define MAXFAMS 64
static struct {
    SxWindow *win;
    SxScroll *sc;
    SxWidget *note, *head[NGROUPS], *own, *add;
    SxWidget *fam[MAXFAMS];
    int fam_group[MAXFAMS], nfam;
    SxWidget *chip[MAXCHIPS];
    int chip_group[MAXCHIPS], chip_fam[MAXCHIPS], nchip;     /* chip_fam: -1 none (Pauses) */
    int folded[NGROUPS];
    int noted;                          /* the note on top: a model without tags */
    int geom[4], have_geom, was_open;   /* from the state file: x y w h, open last time */
} T;

static void on_chip(SxWidget *w, void *d)
{
    (void) w;
    put_tag((const char *) d);
}

static void on_add(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    char t[160];
    snprintf(t, sizeof t, "%s", sx_entry_get(T.own));
    sx_trim(t);
    for (char *p = t; *p; p++)
        if (*p == '[' || *p == ']')
            *p = ' ';
    sx_trim(t);
    if (*t)
        put_tag(t);
}

static void tags_model_changed(void)
{
    if (!T.win)
        return;
    int tags = voiceset_tags(W.model) != VOICESET_TAGS_NONE;
    for (int i = 0; i < T.nchip; i++)       /* but Pauses: [pause 2s] is silence made here, any model */
        sx_widget_disable(T.chip[i], !tags && GROUPS[T.chip_group[i]] != PAUSE_F);
    sx_widget_disable(T.own, !tags);
    sx_widget_disable(T.add, !tags);
    char t[200] = "";
    if (!tags)
        snprintf(t, sizeof t, _("%s takes no tags: only the pauses work."), voiceset_model_name(W.model));
    sx_label_set(T.note, t);
    T.noted = !tags;
    sx_window_relayout(T.win);
}

static void tags_layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_px(a, a->theme.padding), ch = sx_control_height(a), gap = pad / 2;
    int left = 2 * pad, right = w->w - 2 * pad, top = 2 * pad, width = right - left;
    int bottom = w->h - 2 * pad - ch;
    int x = place_right(T.add, right, bottom, ch);
    sx_widget_place(T.own, left, bottom, x - pad - left, ch);
    sx_widget_show(T.note, T.noted);
    if (T.noted) {
        sx_widget_place(T.note, left, top, width, ch);
        top += ch + pad;
    }
    sx_scroll_area(T.sc, left, top, width, bottom - pad - top);
    width -= 2 * pad;                   /* room for its bar */
    int cy = 0, bw, bh;
    for (int g = 0; g < NGROUPS; g++) {
        sx_widget_size(T.head[g], &bw, &bh);
        sx_scroll_place(T.sc, T.head[g], left, cy, width, bh);
        cy += bh + gap;
        int open = sx_check_get(T.head[g]);
        for (int f = -1; f < T.nfam; f++) {
            if (f >= 0 && T.fam_group[f] != g)
                continue;
            int any = 0;                /* this family's (f -1: the group's own, Pauses) */
            for (int i = 0; i < T.nchip && !any; i++)
                any = T.chip_group[i] == g && T.chip_fam[i] == f;
            if (f >= 0)
                sx_widget_show(T.fam[f], open);
            if (!any)
                continue;
            if (f >= 0 && open) {
                sx_widget_size(T.fam[f], &bw, &bh);
                sx_scroll_place(T.sc, T.fam[f], left, cy, width, bh);
                cy += bh;
            }
            int cx = 0, row = 0;
            for (int i = 0; i < T.nchip; i++) {
                if (T.chip_group[i] != g || T.chip_fam[i] != f)
                    continue;
                sx_widget_show(T.chip[i], open);
                if (!open)
                    continue;
                sx_widget_size(T.chip[i], &bw, &bh);
                if (cx && cx + bw > width) {
                    cx = 0;
                    cy += ch + gap;
                }
                sx_scroll_place(T.sc, T.chip[i], left + cx, cy, bw, ch);   /* x: in the window */
                cx += bw + gap;
                row = 1;
            }
            if (row)
                cy += ch + pad;
        }
        cy += pad;
    }
    sx_scroll_content(T.sc, cy);
}

static void on_fold(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    for (int g = 0; g < NGROUPS; g++)
        T.folded[g] = !sx_check_get(T.head[g]);
    sx_window_relayout(T.win);
}

/* where the Tags window is (on the screen, its frame's inside): kept for next time */
static void tags_where(void)
{
    Window child;
    int x, y;
    if (!T.win || !XTranslateCoordinates(W.app->dpy, T.win->win, DefaultRootWindow(W.app->dpy), 0, 0, &x, &y, &child))
        return;
    T.geom[0] = x, T.geom[1] = y, T.geom[2] = T.win->w, T.geom[3] = T.win->h;
    T.have_geom = 1;
}

static void tags_gone(SxWindow *w, void *data)
{
    (void) w;
    (void) data;
    T.win = NULL;
    if (W.win)
        T.was_open = 0;                 /* closed by itself: closed next time too */
}

static void tags_close(SxWindow *w, void *data)
{
    (void) data;
    tags_where();
    sx_window_close(w);
}

static void tags_state_write(FILE *f)
{
    if (T.win)
        tags_where();
    fprintf(f, "tags-open=%d\n", T.win != NULL);
    if (T.have_geom)
        fprintf(f, "tags-where=%d %d %d %d\n", T.geom[0], T.geom[1], T.geom[2], T.geom[3]);
    fprintf(f, "tags-folded=");
    for (int g = 0; g < NGROUPS; g++)
        fputc(T.folded[g] ? '1' : '0', f);
    fputc('\n', f);
}

static int tags_state_read(const char *line)
{
    if (!strncmp(line, "tags-open=", 10))
        T.was_open = atoi(line + 10) == 1;
    else if (!strncmp(line, "tags-where=", 11))
        T.have_geom = sscanf(line + 11, "%d %d %d %d", &T.geom[0], &T.geom[1], &T.geom[2], &T.geom[3]) == 4;
    else if (!strncmp(line, "tags-folded=", 12))
        for (int g = 0; g < NGROUPS && line[12 + g]; g++)
            T.folded[g] = line[12 + g] == '1';
    else
        return 0;
    return 1;
}

static void tags_open(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (T.win) {
        sx_window_present(T.win);
        return;
    }
    T.win = sx_window_new(W.app, _("Tags"), 460, 720, 300, 320, paint, NULL, NULL);
    if (!T.win)
        return;
    if (T.have_geom && T.geom[2] > 0 && T.geom[3] > 0)
        sx_window_move(T.win, T.geom[0], T.geom[1], T.geom[2], T.geom[3]);
    T.sc = sx_scroll_new(T.win);
    T.note = sx_label_new(T.win, "", SX_LABEL_DIM);
    T.nfam = T.nchip = 0;
    const char *names[NGROUPS] = { _("Moods"), _("Speaking"), _("Sounds"), _("Pauses") };
    for (int g = 0; g < NGROUPS; g++) {
        T.head[g] = sx_fold_heading_new(T.win, names[g], !T.folded[g]);
        sx_widget_on_change(T.head[g], on_fold, NULL);
        for (const Family *f = GROUPS[g]; f->tags; f++) {
            int fi = -1;
            if (f->family && T.nfam < MAXFAMS) {
                fi = T.nfam++;
                T.fam[fi] = sx_label_new(T.win, _(f->family), SX_LABEL_DIM);
                T.fam_group[fi] = g;
            }
            for (int k = 0; f->tags[k] && T.nchip < MAXCHIPS; k++) {
                SxWidget *b = sx_button_new(T.win, f->tags[k], SX_BUTTON_NORMAL);
                sx_widget_on_change(b, on_chip, (void *) f->tags[k]);
                T.chip[T.nchip] = b;
                T.chip_group[T.nchip] = g;
                T.chip_fam[T.nchip] = fi;
                T.nchip++;
            }
        }
    }
    T.own = sx_entry_new(T.win, "", _("your own: tired, a bit amused"));
    T.add = sx_button_new(T.win, _("Add"), SX_BUTTON_NORMAL);
    sx_widget_on_change(T.add, on_add, NULL);
    T.win->layout = tags_layout;
    T.win->on_close = tags_close;
    T.win->on_destroy = tags_gone;
    T.was_open = 1;
    tags_model_changed();
    sx_window_relayout(T.win);
}

/* ---- Generate ---- */
static void busy(int on)
{
    sx_widget_disable(W.gen, on);
    sx_widget_disable(W.stop, !on);
    sx_widget_disable(W.save, on || !*W.said);
}

static void stepped(const char *what, void *data)
{
    (void) data;
    say(what);
}

static void made(const char *file, const char *why, void *data)
{
    (void) data;
    if (!W.win)
        return;
    busy(0);
    if (!file) {
        say(why ? why : _("No sound."));
        play_buttons();
        return;
    }
    snprintf(W.said, sizeof W.said, "%s", file);
    char t[200];
    snprintf(t, sizeof t, _("Done: %.1f s, seed %ld."), voice_wav_seconds(file), render_seed());
    say(t);
    busy(0);
    play(W.said, 2);
}

static void on_generate(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    Entry *e = current();
    if (!e) {
        say(_("Choose a voice first (or Other clip…)."));
        return;
    }
    RenderVoice v;
    memset(&v, 0, sizeof v);
    snprintf(v.clip, sizeof v.clip, "%s", e->clip);
    snprintf(v.words, sizeof v.words, "%s", sx_entry_get(W.words));
    sx_trim(v.words);
    int how = sx_dropdown_get(W.how);   /* carry on, all at once, in pieces */
    v.how = how == 1 ? RENDER_WHOLE : how == 2 ? RENDER_PIECES : RENDER_CARRY;
    v.fine_greedy = sx_dropdown_get(W.fine) == 1;
    v.denoise = sx_dropdown_get(W.denoise);
    const char *s = sx_entry_get(W.seed);
    v.seed = *s ? atol(s) : -1;
    v.temp = knob_num(0, -1);
    v.top_p = knob_num(1, 0);
    v.top_k = (int) knob_num(2, 0);
    v.repeat = knob_num(3, 0);
    v.repeat_n = (int) knob_num(4, 0);
    v.max_frames = (int) knob_num(5, 0);
    v.speed = knob_num(6, 0);
    v.loudness = knob_num(7, VOICESET_LOUDNESS);   /* empty: evened out to speech level; 0: as it comes */
    v.gap = knob_num(8, -1);
    v.piece = (int) knob_num(9, 0);
    save_state();
    stop_playing();
    W.said[0] = 0;
    play_buttons();
    char out[1100], msg[300] = "";
    cache_file("said.wav", out, sizeof out);
    if (!render_start(W.app, &v, sx_textbox_get(W.text), out, stepped, made, NULL, msg, sizeof msg)) {
        say(msg);
        return;
    }
    busy(1);
}

static void on_stop(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    render_stop();
    stop_playing();
    play_buttons();
}

static void on_keep_seed(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (render_seed() > 0) {
        char t[32];
        snprintf(t, sizeof t, "%ld", render_seed());
        sx_entry_set(W.seed, t);
        save_state();
    }
}

static void on_reset(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    for (int k = 0; k < NKNOBS; k++)
        knob_set(k, "");
    sx_dropdown_set(W.fine, 0);
    sx_dropdown_set(W.how, 0);
    sx_dropdown_set(W.denoise, 0);
    say(_("The model's own settings again (Keep: for the voice too)."));
}

static void on_fish(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    for (int k = 0; k < NKNOBS; k++)
        if (FISH[k])
            knob_set(k, FISH[k]);
    sx_dropdown_set(W.fine, 0);
    sx_dropdown_set(W.how, 0);
    sx_dropdown_set(W.denoise, 0);
    say(_("Fish Audio's own settings (Keep: for the voice too)."));
}

/* ---- Save sound… ---- */
static void save_to(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    (void) data;
    W.choosing = 0;
    if (!W.win || code != 0 || !out || !*out || !*W.said)
        return;
    char path[4096];
    snprintf(path, sizeof path, "%s", out);
    path[strcspn(path, "\n")] = 0;
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    int wav = dot && (!slash || dot > slash) && !strcasecmp(dot, ".wav");
    if (!dot || (slash && dot < slash))
        strncat(path, ".mp3", sizeof path - strlen(path) - 1);
    char *mp3[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", W.said, "-c:a", "libmp3lame", "-q:a", "2", path, NULL };
    char *pcm[] = { "ffmpeg", "-y", "-loglevel", "error", "-i", W.said, "-c:a", "pcm_s16le", path, NULL };
    char t[4200];
    if (sx_run(wav ? pcm : mp3, NULL, NULL, SX_RUN_QUIET, NULL) == 0)
        snprintf(t, sizeof t, _("Saved: %s"), path);
    else
        snprintf(t, sizeof t, _("Couldn't save %s."), path);
    say(t);
}

static void on_save(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    if (W.choosing || !*W.said)
        return;
    const char *home = getenv("HOME");
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", home ? home : "/");
    char *argv[] = { "millersx", "--choose", "save", "voice.mp3", dir, NULL };
    if (sx_run_async(W.app, argv, NULL, NULL, SX_RUN_QUIET, save_to, NULL) > 0)
        W.choosing = 1;
    else
        say(_("The file chooser didn't start."));
}

/* ---- the window ---- */
static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static int place_right(SxWidget *wd, int right, int y, int h)
{
    int bw, bh;
    sx_widget_size(wd, &bw, &bh);
    sx_widget_place(wd, right - bw, y, bw, h);
    return right - bw;
}

/* a row of the settings table: its name, its control, its box, what it does */
static void table_row(SxApp *a, SxWidget *name, SxWidget *ctl, SxWidget *box, SxWidget *what, int x, int y,
                      int nw, int cw, int kw)
{
    int pad = sx_px(a, a->theme.padding), ch = sx_control_height(a);
    sx_widget_place(name, x, y, nw, ch);
    if (box) {
        sx_widget_place(ctl, x + nw + pad, y, cw, ch);
        sx_widget_place(box, x + nw + cw + 2 * pad, y, kw, ch);
    } else
        sx_widget_place(ctl, x + nw + pad, y, cw + pad + kw, ch);
    int ww, wh, ex = x + nw + cw + kw + 4 * pad;
    sx_widget_size(what, &ww, &wh);
    sx_widget_place(what, ex, y, ww, ch);
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int pad = sx_px(a, a->theme.padding), ch = sx_control_height(a);
    int left = 2 * pad, right = w->w - 2 * pad, y = 2 * pad, label = sx_px(a, 60);
    /* two columns: the voice, the text and the tags left; the settings table right */
    int split = left + (right - left) * 44 / 100, lr = split - 2 * pad, fx = left + label;
    /* the bottom row, the whole width: what's going on, then the take's buttons */
    int bottom = w->h - 2 * pad - ch;
    int x = place_right(W.gen, right, bottom, ch);
    x = place_right(W.stop, x - pad, bottom, ch);
    x = place_right(W.play, x - pad, bottom, ch);
    x = place_right(W.save, x - pad, bottom, ch);
    x = place_right(W.keep_seed, x - pad, bottom, ch);
    sx_widget_place(W.status, left, bottom, x - pad - left, ch);
    int top_end = bottom - 2 * pad;
    /* left: Voice: the list, Other clip…, ▶, its length */
    sx_widget_place(W.l_voice, left, y, label - pad, ch);
    x = place_right(W.clip_info, lr, y, ch);
    sx_widget_place(W.play_clip, x - pad - ch, y, ch, ch);
    x = place_right(W.rec, x - 2 * pad - ch, y, ch);
    x = place_right(W.other, x - pad, y, ch);
    sx_widget_place(W.voice, fx, y, x - pad - fx, ch);
    y += ch + pad;
    /* Words: the field, Listen */
    sx_widget_place(W.l_words, left, y, label - pad, ch);
    x = place_right(W.listen, lr, y, ch);
    sx_widget_place(W.words, fx, y, x - pad - fx, ch);
    y += ch + 2 * pad;
    /* under the text: Tags… (the Tags window) */
    int ty = top_end - ch, bw, bh;
    sx_widget_size(W.tags_btn, &bw, &bh);
    sx_widget_place(W.tags_btn, left, ty, bw, ch);
    sx_widget_place(W.text, left, y, lr - left, ty - pad - y);
    /* right: the settings table */
    int tx = split + pad, ry = 2 * pad, nw = 0, kw = sx_px(a, 72), cw = sx_px(a, 170), rh = ch + pad / 2;
    SxWidget *names[NKNOBS + 4];
    int nn = 0;
    for (int k = 0; k < NKNOBS; k++)
        names[nn++] = W.l_knob[k];
    names[nn++] = W.l_seed;
    names[nn++] = W.l_fine;
    names[nn++] = W.l_how;
    names[nn++] = W.l_denoise;
    for (int i = 0; i < nn; i++) {
        int lw, lh;
        sx_widget_size(names[i], &lw, &lh);
        nw = lw > nw ? lw : nw;
    }
    for (int row = 0; row < 2; row++) {
        if (row == 0) {                 /* the table's own buttons on its heading's line: Fish's, the model's */
            int hx = place_right(W.reset, right, ry, ch);
            hx = place_right(W.fish, hx - pad, ry, ch);
            sx_widget_place(W.l_row[row], tx, ry, hx - pad - tx, ch);
        } else
            sx_widget_place(W.l_row[row], tx, ry, right - tx, ch);
        ry += rh;
        if (row == 0) {
            table_row(a, W.l_seed, W.seed, NULL, W.what_seed, tx, ry, nw, cw, kw);
            ry += rh;
            table_row(a, W.l_how, W.how, NULL, W.what_how, tx, ry, nw, cw, kw);
            ry += rh;
        }
        for (int k = 0; k < NKNOBS; k++) {
            if (KNOB[k].row != row)
                continue;
            table_row(a, W.l_knob[k], W.slide[k], W.knob[k], W.what[k], tx, ry, nw, cw, kw);
            ry += rh;
            if (!strcmp(KNOB[k].key, "repetition-window")) {    /* the fine detail after the window */
                table_row(a, W.l_fine, W.fine, NULL, W.what_fine, tx, ry, nw, cw, kw);
                ry += rh;
            }
        }
        if (row == 1) {                 /* the sound afterwards: its noise out last */
            table_row(a, W.l_denoise, W.denoise, NULL, W.what_denoise, tx, ry, nw, cw, kw);
            ry += rh;
        }
        ry += pad;
    }
    /* under the table, the voice: Save (into the one open), Save as… (a new one), Voice ▾ (the rest) */
    x = place_right(W.keep, right, ry, ch);
    x = place_right(W.save_as, x - pad, ry, ch);
    place_right(W.vmenu, x - pad, ry, ch);
}

static void gone(SxWindow *w, void *data)
{
    (void) w;
    (void) data;
    save_state();
    render_stop();
    stop_playing();
    if (W.recording)
        rec_stop(W.app, W.recording);
    if (D.win)
        sx_window_close(D.win);
    if (X.win)
        sx_window_close(X.win);
    if (N.win)
        sx_window_close(N.win);
    if (T.win)
        sx_window_close(T.win);
    W.win = NULL;
}

static SxWidget *label(const char *t)
{
    return sx_label_new(W.win, t, SX_LABEL_DIM);
}

static SxWidget *button(const char *t, SxCallback cb, void *d, int kind)
{
    SxWidget *b = sx_button_new(W.win, t, kind);
    sx_widget_on_change(b, cb, d);
    return b;
}

int main(int argc, char **argv)
{
    sx_language_init();
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("usage: slynxvoice [voice folder | sound file | name.voice.zip | --for persona folder]\n"
               "       try a voice on any text, with moods, breaths and pauses; a voice folder opens that\n"
               "       voice with its own settings, a sound file is used as Other clip, a .voice.zip is\n"
               "       imported, --for: Save as… starts on that persona\n");
        return 0;
    }
    W.app = sx_open();
    if (!W.app)
        return 1;
    const char *c = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (c && *c == '/')
        snprintf(W.cache, sizeof W.cache, "%s/slynx/slynxvoice", c);
    else
        snprintf(W.cache, sizeof W.cache, "%s/.cache/slynx/slynxvoice", home ? home : "");
    sx_mkdirs(W.cache, 0700);
    int mx, my, mw, mh, ww = 1440, wh = 860;    /* (at least 1200 x 800: the table, its row of buttons) */   /* wide: 80 % of the monitor it opens on */
    sx_pointer_monitor(W.app, &mx, &my, &mw, &mh);
    double sc = W.app->scale > 0 ? W.app->scale : 1.0;
    if (mw > 0 && mh > 0) {
        ww = (int) (mw * 0.8 / sc), wh = (int) (mh * 0.8 / sc);
        ww = ww < 1200 ? 1200 : ww, wh = wh < 800 ? 800 : wh;
    }
    W.win = sx_window_new(W.app, "slynxvoice", ww, wh, 1200, 800, paint, NULL, NULL);
    if (!W.win)
        return 1;
    sx_window_main(W.win);
    W.win->on_destroy = gone;
    W.l_voice = label(_("Voice"));
    W.voice = sx_dropdown_new(W.win, NULL, 0, -1);
    sx_widget_on_change(W.voice, on_voice, NULL);
    W.other = button(_("Other clip…"), on_other, NULL, SX_BUTTON_NORMAL);
    W.rec = button(_("● Record"), on_rec, NULL, SX_BUTTON_NORMAL);
    W.play_clip = button("▶", on_play_clip, NULL, SX_BUTTON_NORMAL);
    W.clip_info = sx_label_new(W.win, "", SX_LABEL_DIM);
    W.l_words = label(_("Words"));
    W.words = sx_entry_new(W.win, "", _("what's said in the clip (Listen fills it in)"));
    W.listen = button(_("Listen"), on_listen, NULL, SX_BUTTON_NORMAL);
    W.keep = button(_("Save"), on_keep, NULL, SX_BUTTON_NORMAL);
    W.save_as = button(_("Save as…"), on_save_as, NULL, SX_BUTTON_NORMAL);
    sx_widget_tip(W.save_as, _("A new voice, yours or a persona's: the clip, its words and this table"));
    const char *vname[] = { _("Voice") };
    W.vmenu = sx_dropdown_new(W.win, vname, 1, 0);
    sx_dropdown_use_menu(W.vmenu, vmenu_make, NULL);
    sx_widget_tip(W.vmenu, _("Rename, delete, export as one file (.voice.zip), import one"));
    W.l_seed = label(_("Seed"));
    W.seed = sx_entry_new(W.win, "", _("new each time"));
    sx_entry_digits(W.seed, 1);
    W.keep_seed = button(_("Keep this seed"), on_keep_seed, NULL, SX_BUTTON_NORMAL);
    W.what_seed = sx_label_new(W.win, _("The dice: same number, same take; empty: new each time"), SX_LABEL_SMALL);
    W.l_fine = label(_("Fine detail"));
    const char *fine[] = { _("sampled"), _("safest") };
    W.fine = sx_dropdown_new(W.win, fine, 2, 0);
    W.what_fine = sx_label_new(W.win, _("Sampled: colour varies, like Fish; safest: flat"), SX_LABEL_SMALL);
    W.l_denoise = label(_("Denoise"));
    const char *dnv[] = { _("off"), _("light"), _("strong") };
    W.denoise = sx_dropdown_new(W.win, dnv, 3, 0);
    W.what_denoise = sx_label_new(W.win, _("Hiss or hum out of the finished sound; strong can sound thin"),
                                  SX_LABEL_SMALL);
    W.l_how = label(_("How"));
    const char *how[] = { _("carry on"), _("all at once"), _("in pieces") };
    W.how = sx_dropdown_new(W.win, how, 3, 0);
    W.what_how = sx_label_new(W.win, _("Carry on: pieces that each hear the one before"),
                              SX_LABEL_SMALL);
    W.l_row[0] = sx_label_new(W.win, "", SX_LABEL_BOLD);      /* its name: find_model */
    W.l_row[1] = sx_label_new(W.win, _("The sound afterwards"), SX_LABEL_BOLD);
    for (int k = 0; k < NKNOBS; k++) {
        W.l_knob[k] = label(_(KNOB[k].name));
        W.slide[k] = sx_slider_new(W.win, 0, (int) ((KNOB[k].max - KNOB[k].min) / KNOB[k].step + 0.5), 0, "");
        sx_slider_quiet(W.slide[k], 1);
        sx_widget_on_change(W.slide[k], on_slid, (void *) (intptr_t) k);
        W.knob[k] = sx_entry_new(W.win, "", _(KNOB[k].empty));
        W.what[k] = sx_label_new(W.win, _(KNOB[k].what), SX_LABEL_SMALL);
        sx_entry_live(W.knob[k], 1);
        sx_widget_on_change(W.knob[k], on_typed, (void *) (intptr_t) k);
        knob_follow(k);
    }
    W.reset = button(_("Reset"), on_reset, NULL, SX_BUTTON_NORMAL);
    sx_widget_tip(W.reset, _("Every knob empty: the model's own values"));
    W.fish = button(_("Fish defaults"), on_fish, NULL, SX_BUTTON_NORMAL);
    sx_widget_tip(W.fish, _("Temperature 0.7, top-p 0.7, top-k 30, repetition off, window 10"));
    W.text = sx_textbox_new(W.win, "", 8);
    sx_textbox_wrap(W.text, 1);
    W.tags_btn = button(_("Tags…"), tags_open, NULL, SX_BUTTON_NORMAL);
    sx_widget_tip(W.tags_btn, _("Moods, speaking, sounds, pauses: a window of their own, a click puts one in"));

    W.status = sx_label_new(W.win, "", SX_LABEL_DIM);
    W.save = button(_("Save sound…"), on_save, NULL, SX_BUTTON_NORMAL);
    W.play = button("▶", on_play, NULL, SX_BUTTON_NORMAL);     /* its text: play_buttons */
    W.stop = button(_("Stop"), on_stop, NULL, SX_BUTTON_NORMAL);
    W.gen = button(_("Generate"), on_generate, NULL, SX_BUTTON_ACCENT);
    W.win->layout = layout;             /* now that everything is there */
    find_model();
    load_voices();
    set_items(W.n ? 0 : -1);
    show_voice();
    load_state();
    busy(0);
    play_buttons();
    say(_("Moods, breaths and pauses go in where the cursor is (Tags…)."));
    if (T.was_open)
        tags_open(NULL, NULL);          /* open last time: open again, where it was */
    if (argc > 2 && !strcmp(argv[1], "--for"))  /* AIcoveSX → + New ▾ → In slynxvoice…: for that persona */
        snprintf(W.for_pdir, sizeof W.for_pdir, "%s", argv[2]);
    else if (argc > 1)
        open_arg(argv[1]);              /* after last time's state: what was asked for wins */
    sx_window_relayout(W.win);
    sx_window_focus(W.win, W.text);
    sx_main(W.app);
    return 0;
}
