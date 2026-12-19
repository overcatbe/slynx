/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* How a picture is painted, for slynxart and AIcoveSX alike. As text (a look, a picture's own file,
 * slynxart's state), one "key: value" a line:
 *
 *   model: pictures-slynx-z_image_turbo-Q8_0
 *   shape: portrait
 *   steps: 8
 *   cfg: 1.0
 *   facefix: on
 *   style: oil painting, soft light
 *   person: a man of sixty, silver hair     (a picture's file only: it's the persona's, not a look's)
 *   lora: face 1.00 wizard.safetensors wizardwz        kind, strength, file, trigger word
 *
 * (a picture AIcoveSX made before: "lora: wizard.safetensors wizardwz"), and as sd-server's request. */
#define _GNU_SOURCE
#include "paint.h"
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
    a->facefix = 1;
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

void paint_write(FILE *f, const PaintAsk *a)
{
    one_line(f, "model", a->model);
    one_line(f, "shape", a->shape);
    one_line(f, "steps", a->steps);
    one_line(f, "cfg", a->cfg);
    one_line(f, "facefix", a->facefix ? "on" : "off");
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
    if (k == 7 && !strncmp(line, "facefix", 7))
        a->facefix = !strcmp(v, "on");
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
int paint_has_facefix(const Tool *t)
{
    return strstr(t->start, "--ad-model") != NULL;
}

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
static SxJson *facefix_scripts(void)
{
    SxJson *fix = sx_json_new_object(), *ad = sx_json_new_object(), *args = sx_json_new_array(),
           *scripts = sx_json_new_object();
    set_str(fix, "ad_model", "face_yolov8n.safetensors");
    set_num(fix, "ad_mask_max_ratio", 0.08);
    set_num(fix, "ad_denoising_strength", 0.4);
    set_int(fix, "ad_inpaint_only_masked_padding", 32);
    sx_json_push(args, sx_json_new_bool(1));
    sx_json_push(args, sx_json_new_bool(0));
    sx_json_push(args, fix);
    sx_json_set(ad, "args", args);
    sx_json_set(scripts, "ADetailer", ad);
    return scripts;
}

char *paint_request(PaintAsk *a, const Tool *t, const char *addr, const char *home, int way, char *url, size_t un,
                    PaintPut *put, int *n_put)
{
    const struct PaintShape *s = &PAINT_SHAPE[paint_shape(a->shape)];
    char prompt[7000];
    if (a->seed <= 0)
        a->seed = new_seed();
    *n_put = 0;
    int fix = a->facefix && paint_has_facefix(t);
    if (way == PAINT_PLAIN && (a->n_loras || fix || *a->steps || *a->cfg))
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
            /* a job always looks for faces when its server can: off is "never sure of one" */
            if (paint_has_facefix(t) || *t->remote)
                set_str(b, "extra_ad_args", a->facefix ? "mask_max_ratio=0.08" : "confidence=1");
        } else {                    /* not given: the server's own, as it was started */
            if (steps > 0)
                set_int(b, "steps", steps);
            if (*a->cfg)
                set_num(b, "cfg_scale", paint_number(a->cfg));
            if (fix)
                sx_json_set(b, "alwayson_scripts", facefix_scripts());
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
    if (!b64)
        b64 = sx_json_str(sx_json_get(sx_json_at(sx_json_get(sx_json_get(j, "result"), "images"), 0), "b64_json"));
    if (!b64) {
        const char *m = sx_json_str(sx_json_get(sx_json_get(j, "error"), "message"));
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
