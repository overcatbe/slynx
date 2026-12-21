/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* How a picture is painted, for slynxart and AIcoveSX alike. As text (a look, a picture's own file,
 * slynxart's state), one "key: value" a line:
 *
 *   model: pictures-slynx-z_image_turbo-Q8_0
 *   shape: portrait
 *   steps: 8
 *   cfg: 1.0
 *   facefix: normal                         off, gentle, normal, strong (faces painted again)
 *   style: oil painting, soft light
 *   person: a man of sixty, silver hair     (a picture's file only: it's the persona's, not a look's)
 *   lora: face 1.00 wizard.safetensors wizardwz        kind, strength, file, trigger word
 *
 * (a picture AIcoveSX made before: "lora: wizard.safetensors wizardwz"), and as sd-server's request. */
#define _GNU_SOURCE
#include "paint.h"
#include "../slynxsys/aiservers.h"
#include "../slynxsys/remote.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PUT_DIR ".slynxart"         /* in the LoRA folder: LoRAs that lie elsewhere, only while they're used */

const struct PaintShape PAINT_SHAPE[PAINT_SHAPES] = {
    { "wide", 1344, 768 }, { "square", 1024, 1024 }, { "portrait", 832, 1216 }, { "landscape", 1216, 832 },
};

int paint_shape(const char *name)
{
    for (int i = 0; i < PAINT_SHAPES; i++)
        if (!strcasecmp(name, PAINT_SHAPE[i].name))
            return i;
    return 0;
}

void paint_init(PaintAsk *a)
{
    memset(a, 0, sizeof *a);
    a->facefix = PAINT_FACES_NORMAL;
}

/* ---- as text ---- */
static void one_line(FILE *f, const char *key, const char *value)
{
    if (!*value)
        return;
    fprintf(f, "%s: ", key);
    for (const char *p = value; *p; p++)
        fputc(*p == '\n' || *p == '\r' ? ' ' : *p, f);
    fputc('\n', f);
}

/* the faces' level as a look writes it; "on" (before there were levels) reads as normal */
static const char *const FACE_WORDS[] = { "off", "gentle", "normal", "strong" };

void paint_write(FILE *f, const PaintAsk *a)
{
    one_line(f, "model", a->model);
    one_line(f, "shape", a->shape);
    one_line(f, "steps", a->steps);
    one_line(f, "cfg", a->cfg);
    one_line(f, "facefix", FACE_WORDS[a->facefix >= 0 && a->facefix <= 3 ? a->facefix : PAINT_FACES_NORMAL]);
    one_line(f, "style", a->style);
    one_line(f, "person", a->person);
    for (int i = 0; i < a->n_loras; i++) {
        const PaintLora *l = &a->lora[i];
        int s = (int) (l->strength * 100 + (l->strength < 0 ? -0.5 : 0.5));     /* no locale's comma */
        fprintf(f, "lora: %s %s%d.%02d %s%s%s\n", l->style ? "style" : "face", s < 0 ? "-" : "", abs(s) / 100,
                abs(s) % 100, l->file, *l->trigger ? " " : "", l->trigger);
    }
}

double paint_number(const char *s)
{
    double v = 0, unit = 1;
    int neg = *s == '-', dot = 0;
    for (s += neg || *s == '+'; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            v = v * 10 + (*s - '0');
            unit *= dot ? 10 : 1;
        } else if ((*s == '.' || *s == ',') && !dot)
            dot = 1;
        else
            break;
    }
    return (neg ? -v : v) / unit;
}

static void read_lora(PaintAsk *a, const char *v)
{
    if (a->n_loras >= PAINT_LORAS || !*v)
        return;
    PaintLora *l = &a->lora[a->n_loras];
    memset(l, 0, sizeof *l);
    l->strength = 1;
    int style = !strncmp(v, "style ", 6);
    if (style || !strncmp(v, "face ", 5)) {
        l->style = style;
        v += style ? 6 : 5;
        l->strength = paint_number(v);
        v += strcspn(v, " ");
        v += strspn(v, " ");
    }
    const char *end = strcasestr(v, ".safetensors");    /* a path may have spaces */
    size_t k = end ? (size_t) (end - v) + 12 : strcspn(v, " ");
    if (!k || k >= sizeof l->file)
        return;
    memcpy(l->file, v, k);
    l->file[k] = 0;
    v += k;
    snprintf(l->trigger, sizeof l->trigger, "%s", v + strspn(v, " "));
    a->n_loras++;
}

int paint_read_line(PaintAsk *a, const char *line)
{
    const char *colon = strchr(line, ':');
    if (!colon)
        return 0;
    char v[2000];
    snprintf(v, sizeof v, "%s", colon + 1);
    sx_trim(v);
    size_t k = (size_t) (colon - line);
    const struct { const char *key; char *to; size_t n; } T[] = {
        { "model", a->model, sizeof a->model }, { "shape", a->shape, sizeof a->shape },
        { "steps", a->steps, sizeof a->steps }, { "cfg", a->cfg, sizeof a->cfg }, { "style", a->style, sizeof a->style },
        { "person", a->person, sizeof a->person },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (strlen(T[i].key) == k && !strncmp(line, T[i].key, k)) {
            snprintf(T[i].to, T[i].n, "%s", v);
            return 1;
        }
    if (k == 7 && !strncmp(line, "facefix", 7)) {
        a->facefix = PAINT_FACES_NORMAL;
        for (int i = 0; i < 4; i++)
            if (!strcmp(v, FACE_WORDS[i]))
                a->facefix = i;
    }
    else if (k == 4 && !strncmp(line, "lora", 4))
        read_lora(a, v);
    else
        return 0;
    return 1;
}

int paint_note_write(const char *picture, const PaintAsk *a, const char *made_on)
{
    char path[1600];
    if (!sx_fits(path, "%s.txt", picture))
        return 1;
    FILE *f = fopen(path, "we");
    if (!f)
        return 1;
    paint_write(f, a);
    fprintf(f, "seed: %ld\n", a->seed);
    one_line(f, "made on", made_on);
    fprintf(f, "\n%s\n", a->desc);
    return fclose(f) != 0;
}

int paint_note_read(const char *picture, PaintAsk *a)
{
    char path[1600], line[2000];
    paint_init(a);
    FILE *f = sx_fits(path, "%s.txt", picture) ? fopen(path, "re") : NULL;
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!*line)
            break;
        if (!strncmp(line, "seed:", 5))
            a->seed = atol(line + 5);
        else
            paint_read_line(a, line);
    }
    size_t k = fread(a->desc, 1, sizeof a->desc - 1, f);
    a->desc[k] = 0;
    sx_trim(a->desc);
    fclose(f);
    return 1;
}

/* ---- the LoRAs ---- */
void paint_lora_path(const char *home, const PaintLora *l, char *out, size_t n)
{
    if (*l->file == '/')
        snprintf(out, n, "%s", l->file);
    else
        snprintf(out, n, "%s/loras/%s", home, l->file);
}

static int put_of(const PaintLora *l, const Tool *t, const char *home, PaintPut *p)
{
    char dir[1024], ld[1024];
    memset(p, 0, sizeof *p);
    paint_lora_path(home, l, p->here, sizeof p->here);
    tools_loras_dir(dir, sizeof dir);
    size_t k = strlen(dir);
    int inside = !strncmp(p->here, dir, k) && p->here[k] == '/';
    if (inside) {
        if (!sx_fits(p->rel, "%s", p->here + k + 1))
            return 0;
    } else {                        /* from elsewhere: its size in the name, two of one name stay two */
        struct stat st;
        const char *base = strrchr(p->here, '/');
        long long size = stat(p->here, &st) == 0 ? (long long) st.st_size : 0;
        if (!sx_fits(p->rel, PUT_DIR "/%lld-%s", size, base ? base + 1 : p->here))
            return 0;
    }
    if (*t->remote) {
        remote_loras_dir(t->remote, ld, sizeof ld);
        const char *base = !strncmp(ld, "~/", 2) ? ld + 2 : ld;     /* ~: its home, where ssh starts */
        return sx_fits(p->there, "%s/%s", base, p->rel);
    }
    return inside || sx_fits(p->there, "%s/%s", dir, p->rel);
}

/* the same file again under $2 (a hard link: no room, no time), copied when that's another disk */
static const char LINK[] =
    "[ -e \"$2\" ] && exit 0\n"
    "mkdir -p \"$(dirname \"$2\")\" || exit 1\n"
    "ln -L \"$1\" \"$2\" 2>/dev/null && exit 0\n"
    "cp -- \"$1\" \"$2.part\" && mv -- \"$2.part\" \"$2\"\n";

void paint_put_argv(const Tool *t, const PaintPut *p, char *argv[8])
{
    if (*t->remote) {
        remote_put_argv(t->remote, p->here, p->there, argv);
        return;
    }
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = (char *) LINK;
    argv[3] = "lora-link";
    argv[4] = (char *) p->here;
    argv[5] = (char *) p->there;
    argv[6] = NULL;
}

void paint_puts_gone(void)
{
    char dir[1024], d[1200];
    tools_loras_dir(dir, sizeof dir);
    if (!sx_fits(d, "%s/" PUT_DIR, dir) || access(d, F_OK) != 0)
        return;
    char *argv[] = { "rm", "-rf", "--", d, NULL };
    sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
}

/* ---- the request ---- */
void paint_default(const Tool *t, const char *option, char *out, size_t n)
{
    *out = 0;
    size_t k = strlen(option);
    for (const char *p = t->start; (p = strstr(p, option)); p += k)
        if ((p == t->start || p[-1] == ' ') && p[k] == ' ') {
            p += k + strspn(p + k, " ");
            snprintf(out, n, "%.*s", (int) strcspn(p, " "), p);
            return;
        }
}

static long new_seed(void)
{
    static int seeded;
    if (!seeded) {
        srandom((unsigned) time(NULL) ^ (unsigned) getpid());
        seeded = 1;
    }
    return 1 + random() % 2147483646L;
}

static int ends(const char *s)      /* with a full stop */
{
    size_t n = strlen(s);
    return n && strchr(".!?", s[n - 1]) != NULL;
}

/* the trigger words, the prompt, who's in it, the style's words. Who: a sentence of its own, said of
 * the one in the prompt: as more words after a comma it could become a second person */
static void whole_prompt(const PaintAsk *a, char *out, size_t n)
{
    size_t o = 0;
    *out = 0;
    for (int i = 0; i < a->n_loras; i++)
        if (*a->lora[i].trigger && o < n)
            o += (size_t) snprintf(out + o, n - o, "%s, ", a->lora[i].trigger);
    if (o < n)
        o += (size_t) snprintf(out + o, n - o, "%s", a->desc);
    if (*a->person && o < n)
        o += (size_t) snprintf(out + o, n - o, "%sThe main person is %s.", !*a->desc ? "" : ends(a->desc) ? " " : ". ",
                               a->person);
    if (*a->style && o < n)
        snprintf(out + o, n - o, "%s%s", *a->person ? " " : *a->desc ? ", " : "", a->style);
}

static void set_str(SxJson *j, const char *key, const char *v) { sx_json_set(j, key, sx_json_new_string(v)); }
static void set_int(SxJson *j, const char *key, long v) { sx_json_set(j, key, sx_json_new_int(v)); }
static void set_num(SxJson *j, const char *key, double v) { sx_json_set(j, key, sx_json_new_double(v)); }

/* the face fix as AIcove did it */
char *paint_request(PaintAsk *a, const Tool *t, const char *addr, const char *home, int way, char *url, size_t un,
                    PaintPut *put, int *n_put)
{
    const struct PaintShape *s = &PAINT_SHAPE[paint_shape(a->shape)];
    char prompt[7000];
    if (a->seed <= 0)
        a->seed = new_seed();
    *n_put = 0;
    if (way == PAINT_PLAIN && (a->n_loras || *a->steps || *a->cfg))
        way = PAINT_DIRECT;
    whole_prompt(a, prompt, sizeof prompt);
    SxJson *b = sx_json_new_object();
    if (way == PAINT_PLAIN) {       /* the seed inside the prompt: sd-server reads it there */
        char p[7200], size[32];
        snprintf(p, sizeof p, "%s <sd_cpp_extra_args>{\"seed\": %ld}</sd_cpp_extra_args>", prompt, a->seed);
        snprintf(size, sizeof size, "%dx%d", s->w, s->h);
        snprintf(url, un, "%s/v1/images/generations", addr);
        set_str(b, "prompt", p);
        set_int(b, "n", 1);
        set_str(b, "size", size);
        set_str(b, "output_format", "jpeg");
        set_int(b, "output_compression", 90);
    } else {
        snprintf(url, un, way == PAINT_JOB ? "%s/sdcpp/v1/img_gen" : "%s/sdapi/v1/txt2img", addr);
        set_str(b, "prompt", prompt);
        set_int(b, "width", s->w);
        set_int(b, "height", s->h);
        set_int(b, "seed", a->seed);
        int steps = atoi(a->steps);
        if (way == PAINT_JOB) {
            SxJson *sp = sx_json_new_object();
            if (steps > 0)
                set_int(sp, "sample_steps", steps);
            if (*a->cfg) {
                SxJson *g = sx_json_new_object();
                set_num(g, "txt_cfg", paint_number(a->cfg));
                sx_json_set(sp, "guidance", g);
            }
            sx_json_set(b, "sample_params", sp);
            set_str(b, "output_format", "png");
            sx_json_set(b, "embed_image_metadata", sx_json_new_bool(0));     /* no prompt inside the file */
            set_str(b, "preview", "proj");      /* the steps are counted only with it */
        } else {                    /* not given: the server's own, as it was started */
            if (steps > 0)
                set_int(b, "steps", steps);
            if (*a->cfg)
                set_num(b, "cfg_scale", paint_number(a->cfg));
        }
        SxJson *ls = sx_json_new_array();
        for (int i = 0; i < a->n_loras; i++) {
            PaintPut *p = &put[*n_put];
            if (!put_of(&a->lora[i], t, home, p))
                continue;
            (*n_put)++;
            SxJson *one = sx_json_new_object();
            set_str(one, "path", p->rel);
            set_num(one, "multiplier", a->lora[i].strength);
            sx_json_push(ls, one);
        }
        sx_json_set(b, "lora", ls);
    }
    char *body = sx_json_write(b, 0);
    sx_json_free(b);
    return body;
}

/* ---- the DGL way: a built sd-server's script (slynxsys aiservers.c, data/dgl) ---- */
char *paint_dgl_script(const char *json)
{
    SxJson *j = sx_json_parse(json ? json : "", (size_t) -1, NULL);
    const char *s = sx_json_str(sx_json_get(j, "source"));
    char *out = s && strstr(s, "fn main(prompt)") ? strdup(s) : NULL;
    sx_json_free(j);
    return out;
}

/* a "# key: value" line among the script's first comment lines */
static int header(const char *script, const char *key, char *out, size_t n)
{
    size_t k = strlen(key);
    for (const char *p = script; p && *p == '#'; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
        if (!strncmp(p, "# ", 2) && !strncmp(p + 2, key, k) && p[2 + k] == ':') {
            const char *v = p + 3 + k;
            v += strspn(v, " ");
            snprintf(out, n, "%.*s", (int) strcspn(v, "\n"), v);
            return *out != 0;
        }
    return 0;
}

/* a number as DGL reads it, whatever the language: 1.25 */
static void num(char *out, size_t n, double v)
{
    long c = (long) (v * 100 + (v < 0 ? -0.5 : 0.5));
    snprintf(out, n, "%s%ld.%02ld", c < 0 ? "-" : "", labs(c) / 100, labs(c) % 100);
}

static int dgl_ok(const char *s)    /* it can stand in a DGL string */
{
    for (; *s; s++)
        if (*s == '"' || *s == '\\' || (unsigned char) *s < 0x20)
            return 0;
    return 1;
}

char *paint_dgl_request(PaintAsk *a, const Tool *t, const char *script, const char *addr, const char *home,
                        char *url, size_t un, PaintPut *put, int *n_put, char *err, size_t en)
{
    const struct PaintShape *sh = &PAINT_SHAPE[paint_shape(a->shape)];
    char prompt[7000], dir[1024] = "", def[32];
    if (a->seed <= 0)
        a->seed = new_seed();
    *n_put = 0;
    whole_prompt(a, prompt, sizeof prompt);
    header(script, "loras", dir, sizeof dir);
    /* steps & cfg: the look's, else the server's own (its start line), else the model's usual */
    int steps = atoi(a->steps);
    if (steps <= 0) {
        paint_default(t, "--steps", def, sizeof def);
        steps = atoi(def) > 0 ? atoi(def) : 8;
    }
    double cfg = *a->cfg ? paint_number(a->cfg) : 0;
    if (cfg <= 0) {
        paint_default(t, "--cfg-scale", def, sizeof def);
        cfg = *def ? paint_number(def) : 1;
    }
    /* the LoRAs with their whole paths on the server's machine (put there first when they lie elsewhere) */
    char loras[5000] = "[", strengths[400] = "[", path[1800], st[32];
    for (int i = 0; i < a->n_loras; i++) {
        PaintPut *p = &put[*n_put];
        if (!put_of(&a->lora[i], t, home, p))
            continue;
        num(st, sizeof st, a->lora[i].strength);
        if (!*dir || !sx_fits(path, "%s/%s", dir, p->rel) || !dgl_ok(path) ||
            strlen(loras) + strlen(path) + 5 > sizeof loras || strlen(strengths) + strlen(st) + 4 > sizeof strengths) {
            snprintf(err, en, _("%s can't be used by the picture server."), a->lora[i].file);
            return NULL;
        }
        strcat(loras, *n_put ? ", \"" : "\"");
        strcat(loras, path);
        strcat(loras, "\"");
        if (*n_put)
            strcat(strengths, ", ");
        strcat(strengths, st);
        (*n_put)++;
    }
    strcat(loras, "]");
    strcat(strengths, "]");
    /* faces: the strength of the level asked for, from the script (each model its own); none without a detector */
    char levels[100], fs[32] = "0.50";
    int faces = a->facefix > PAINT_FACES_OFF && a->facefix <= PAINT_FACES_STRONG &&
                header(script, "faces", levels, sizeof levels) && !strstr(script, "face_path = \"\"");
    if (faces) {
        char *save = NULL, *w = strtok_r(levels, " ", &save);
        for (int i = 1; w && i < a->facefix; i++)
            w = strtok_r(NULL, " ", &save);
        if (w)
            num(fs, sizeof fs, paint_number(w));
        else
            faces = 0;
    }
    char seed[24], width[16], height[16], steps_s[16], cfg_s[32];
    snprintf(seed, sizeof seed, "%ld", a->seed);
    snprintf(width, sizeof width, "%d", sh->w);
    snprintf(height, sizeof height, "%d", sh->h);
    snprintf(steps_s, sizeof steps_s, "%d", steps);
    num(cfg_s, sizeof cfg_s, cfg);
    const char *keys[] = { "LORAS", "STRENGTHS", "SEED", "WIDTH", "HEIGHT", "STEPS", "USE_CFG", "CFG", "FACES",
                           "FACE_STRENGTH" };
    const char *vals[] = { loras, strengths, seed, width, height, steps_s, cfg > 1.001 ? "true" : "false", cfg_s,
                           faces ? "true" : "false", fs };
    char *source = dgl_fill(script, keys, vals, 10);
    if (!source) {
        snprintf(err, en, "%s", _("Not enough memory."));
        return NULL;
    }
    SxJson *b = sx_json_new_object(), *in = sx_json_new_object(), *p = sx_json_new_object();
    set_str(b, "source", source);
    set_str(p, "type", "string");
    set_str(p, "value", prompt);
    sx_json_set(in, "prompt", p);
    sx_json_set(b, "inputs", in);
    char *body = sx_json_write(b, 0);
    sx_json_free(b);
    free(source);
    snprintf(url, un, "%s/sdcpp/v1/dgl/jobs", addr);
    return body;
}

/* ---- the answer ---- */
static unsigned char *unbase64(const char *in, size_t *out_len)
{
    static int8_t T[256];
    static int ready;
    if (!ready) {
        memset(T, -1, sizeof T);
        const char *a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; a[i]; i++)
            T[(unsigned char) a[i]] = (int8_t) i;
        ready = 1;
    }
    size_t n = strlen(in);
    unsigned char *out = malloc(n / 4 * 3 + 4);
    if (!out)
        return NULL;
    size_t k = 0;
    unsigned v = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int8_t c = T[(unsigned char) in[i]];
        if (c < 0)
            continue;               /* = and line breaks */
        v = v << 6 | (unsigned) c;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[k++] = (unsigned char) (v >> bits & 0xff);
        }
    }
    *out_len = k;
    return out;
}

int paint_save(const char *json, const char *dir, char *rel, size_t n, char *err, size_t en)
{
    SxJson *j = sx_json_parse(json, (size_t) -1, NULL);
    const char *b64 = sx_json_str(sx_json_get(sx_json_at(sx_json_get(j, "data"), 0), "b64_json"));
    if (!b64)
        b64 = sx_json_str(sx_json_at(sx_json_get(j, "images"), 0));
    SxJson *media = sx_json_get(sx_json_get(j, "result"), "media");   /* a DGL job's: the one called picture */
    for (size_t i = 0; !b64 && i < sx_json_len(media); i++)
        if (!strcmp(sx_json_str_or(sx_json_get(sx_json_at(media, i), "name"), ""), "picture"))
            b64 = sx_json_str(sx_json_get(sx_json_at(media, i), "b64_json"));
    if (!b64)
        b64 = sx_json_str(sx_json_get(sx_json_at(sx_json_get(sx_json_get(j, "result"), "images"), 0), "b64_json"));
    if (!b64) {
        const char *m = sx_json_str(sx_json_get(sx_json_get(j, "error"), "message"));
        if (!m)
            m = sx_json_str(sx_json_get(j, "error"));       /* today's sd-server: the words alone */
        snprintf(err, en, "%s", m ? m : "The image server sent no picture.");
        sx_json_free(j);
        return 1;
    }
    size_t len;
    unsigned char *img = unbase64(b64, &len);
    sx_json_free(j);
    if (!img || len < 16) {
        free(img);
        snprintf(err, en, "The image server sent no picture.");
        return 1;
    }
    const char *ext = img[0] == 0x89 ? "png" : "jpg";
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[40], path[1400];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    for (int i = 1; i < 100; i++) {
        if (i == 1)
            snprintf(rel, n, "pictures/%s.%s", stamp, ext);
        else
            snprintf(rel, n, "pictures/%s-%d.%s", stamp, i, ext);
        snprintf(path, sizeof path, "%s/%s", dir, rel);
        if (access(path, F_OK) != 0)
            break;
    }
    sx_mkdirs_for(path, 0755);
    FILE *f = fopen(path, "wbx");
    int ok = f && fwrite(img, 1, len, f) == len;
    if (f && fclose(f) != 0)
        ok = 0;
    free(img);
    if (!ok)
        snprintf(err, en, "The picture couldn't be saved.");
    return !ok;
}
