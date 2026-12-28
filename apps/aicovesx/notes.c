/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Notes on a chapter, as AIcove's writing.py had them. Check looks for patterns: phrases of
 * writing/slop.txt, many gestures close together, long runs of dialogue, the same word again and
 * again, sentences that start alike, "It wasn't X. It was Y." They are something to look at, not
 * errors. Places are bytes in the chapter file's text. */
#define _GNU_SOURCE
#include "notes.h"
#include "suggest.h"
#include "writing.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define SAME_ENOUGH 0.6             /* less alike than this: the passage changed too much */
#define FUZZY_QUOTE 600             /* longer quotes are only found as they are */
#define FUZZY_NEAR 5000             /* how far from its place a likeness is looked for */
#define TURNS 3                     /* "It wasn't X. It was Y.": marked from this many on */

const char *const NOTE_KIND_NAMES[NOTE_KINDS] = {
    N_("slop"), N_("pattern"), N_("cliché"), N_("repetition"), N_("continuity"), N_("error"), N_("dialogue"),
    N_("pacing"), N_("underdeveloped"), N_("gives it away"), N_("other") };

/* ---- the list ---- */
void note_clear(Note *n)
{
    free(n->quote);
    free(n->original);
    free(n->why);
    free(n->suggestion);
    memset(n, 0, sizeof *n);
}

void notes_free(Notes *l)
{
    for (int i = 0; i < l->n; i++)
        note_clear(&l->v[i]);
    free(l->v);
    l->v = NULL;
    l->n = 0;
}

Note *notes_add(Notes *l, int kind, const char *quote, size_t quote_len, const char *why, const char *suggestion)
{
    static int last_id;
    Note *m = realloc(l->v, sizeof *m * (size_t) (l->n + 1));
    if (!m)
        return NULL;
    l->v = m;
    Note n = { .id = ++last_id, .kind = kind, .placed = 1 };
    n.quote = strndup(quote, quote_len);
    n.original = strndup(quote, quote_len);
    n.why = strdup(why);
    n.suggestion = strdup(suggestion ? suggestion : "");
    if (!n.quote || !n.original || !n.why || !n.suggestion) {
        note_clear(&n);
        return NULL;
    }
    l->v[l->n] = n;
    return &l->v[l->n++];
}

/* ---- letters ---- */
#define APO "’"

static size_t apostrophe(const char *s)     /* ' or ’ at s: its bytes */
{
    return *s == '\'' ? 1 : !strncmp(s, APO, 3) ? 3 : 0;
}

static int letter(const char *s)            /* a letter or digit; every other sign beyond ASCII that isn't punctuation too */
{
    unsigned char c = (unsigned char) *s;
    if (c < 0x80)
        return isalnum(c) || c == '_';
    return c >= 0xc3 && c != 0xe2;          /* e2: ’ “ ” – — … */
}

static int letter_before(const char *text, size_t at)
{
    if (!at)
        return 0;
    size_t i = at - 1;
    while (i && ((unsigned char) text[i] & 0xc0) == 0x80)
        i--;
    return letter(text + i);
}

static size_t step(const char *s)           /* the bytes of the character at s */
{
    size_t n = 1;
    while (((unsigned char) s[n] & 0xc0) == 0x80)
        n++;
    return n;
}

/* a word with the apostrophes in it ("couldn't"): its bytes */
static size_t word_len(const char *s)
{
    size_t n = 0;
    while (s[n]) {
        size_t a = apostrophe(s + n);
        if (a && n && letter(s + n + a))
            n += a;
        else if (letter(s + n))
            n += step(s + n);
        else
            break;
    }
    return n;
}

/* the word at s (n bytes) is w (small letters, ' for either apostrophe) */
static int is_word(const char *s, size_t n, const char *w)
{
    size_t i = 0;
    while (i < n && *w) {
        size_t a = apostrophe(s + i);
        if (a) {
            if (*w != '\'')
                return 0;
            i += a;
        } else {
            if (tolower((unsigned char) s[i]) != tolower((unsigned char) *w))
                return 0;
            i++;
        }
        w++;
    }
    return i == n && !*w;
}

static int one_of(const char *s, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (is_word(s, n, list[i]))
            return i + 1;
    return 0;
}

static size_t quote_mark(const char *s)     /* “ ” or " at s: its bytes */
{
    return *s == '"' ? 1 : !strncmp(s, "“", 3) || !strncmp(s, "”", 3) ? 3 : 0;
}

static int words_in(const char *text, size_t from, size_t to)
{
    char *t = strndup(text + from, to - from);
    int n = t ? wr_words(t) : 0;
    free(t);
    return n;
}

/* ---- Check ---- */
typedef struct {
    const char *text;
    size_t from, to;
    int tr;
    Notes *out;
} Look;

__attribute__((format_arg(2))) static const char *say(const Look *k, const char *s)
{
    return k->tr ? _(s) : s;
}

__attribute__((format(printf, 5, 6))) static void found(const Look *k, size_t from, size_t to, int kind, const char *why, ...)
{
    char line[700];
    va_list ap;
    va_start(ap, why);
    vsnprintf(line, sizeof line, why, ap);
    va_end(ap);
    Note *n = notes_add(k->out, kind, k->text + from, to - from, line, "");
    if (n) {
        n->at = from;
        n->check = 1;
        snprintf(n->by, sizeof n->by, "%s", say(k, N_("Check")));
    }
}

static const char SLOP[] =
    "# Phrases the checker marks. One per line, any case. A * stands for one word (\"raised * eyebrow\").\n"
    "# A match is only a warning: a phrase can be right where it is. Lines starting with # are comments.\n"
    "\n# faces and bodies doing the talking\n"
    "raised an eyebrow\nraised * eyebrow\narched an eyebrow\narched * eyebrow\nlifted an eyebrow\nquirked an eyebrow\n"
    "eyebrows shot up\nsmirked\nsmirk\nthe corner of * mouth\ncorners of * mouth\nlips curled\nlips twitched\n"
    "a ghost of a smile\nghost of a smile\nlet out a breath\nreleased a breath\na breath * didn't know * was holding\n"
    "breath she didn't know she was holding\nbreath he didn't know he was holding\njaw clenched\njaw tightened\n"
    "clenched * jaw\neyes darkened\nsomething flickered\nflicker of\na beat passed\na beat later\nheart hammered\n"
    "pulse quickened\nswallowed hard\nrolled * eyes\nshrugged\nnodded slowly\ntilted * head\nchuckled darkly\n"
    "huffed a laugh\nscoffed\n"
    "# words models love\n"
    "a testament to\ntestament to\ntapestry\ndelve\nin the grand scheme\ncouldn't help but\ncould not help but\n"
    "something shifted\nsomething in * shifted\nthe weight of\nheavy with unspoken\nunspoken words\npalpable\nelectric\n"
    "the air crackled\nthe air was thick with\nhung in the air\na mixture of\na mix of * and\nbarely above a whisper\n"
    "voice barely a whisper\nwhispered softly\nmurmured softly\nlow and dangerous\ndangerously low\nfor what felt like\n"
    "in that moment\nit was as if\nlittle did * know\nneedless to say\ntime seemed to slow\nthe world fell away\n"
    "every fiber of\nevery fibre of\npadded\nsauntered\n"
    "# tags that do the acting\n"
    "purred\ngrowled\nhissed\ndrawled\nbreathed\n";

void notes_slop_path(char *out, size_t n)
{
    char dir[1100];
    wr_dir(dir, sizeof dir);
    snprintf(out, n, "%s/slop.txt", dir);
    struct stat st;
    if (stat(out, &st) == 0 || sx_mkdirs_for(out, 0755))
        return;
    FILE *f = fopen(out, "we");
    if (!f)
        return;
    fputs(SLOP, f);
    fclose(f);
}

/* the phrase (words, * one of any) at s: its bytes, 0 not there */
static size_t phrase_at(const char *s, const char *end, const char *phrase)
{
    const char *p = s;
    for (int first = 1; *phrase; first = 0) {
        size_t pl = strcspn(phrase, " \t");
        if (!first) {
            const char *b = p;
            while (p < end && isspace((unsigned char) *p))
                p++;
            if (p == b)
                return 0;
        }
        if (pl == 1 && *phrase == '*') {
            size_t n = word_len(p);
            if (!n)
                return 0;
            p += n;
        } else {
            for (size_t i = 0; i < pl;) {       /* as written, any case, either apostrophe */
                size_t a = apostrophe(phrase + i), b = apostrophe(p);
                if (p >= end || !a != !b)
                    return 0;
                if (!a && tolower((unsigned char) *p) != tolower((unsigned char) phrase[i]))
                    return 0;
                p += a ? b : 1;
                i += a ? a : 1;
            }
            if (letter(p) && letter_before(phrase, pl))
                return 0;                       /* "delve" isn't "delved" */
        }
        phrase += pl;
        phrase += strspn(phrase, " \t");
    }
    return p <= end ? (size_t) (p - s) : 0;
}

static void look_slop(const Look *k)
{
    char path[1200];
    notes_slop_path(path, sizeof path);
    FILE *f = fopen(path, "re");
    if (!f)
        return;
    char *line = NULL;
    size_t cap = 0;
    const char *end = k->text + k->to;
    while (getline(&line, &cap, f) > 0) {
        char *p = sx_trim(line);
        if (!*p || *p == '#')
            continue;
        int any = *p == '*';
        for (size_t i = k->from; i < k->to;) {
            size_t n = 0;
            if ((any || tolower((unsigned char) k->text[i]) == tolower((unsigned char) *p)) &&
                !(letter(k->text + i) && letter_before(k->text, i)))
                n = phrase_at(k->text + i, end, p);
            int twice = 0;                      /* two lines of the list for the same words */
            for (int q = 0; n && q < k->out->n; q++)
                twice |= k->out->v[q].at == i && strlen(k->out->v[q].quote) == n;
            if (n && !twice)
                found(k, i, i + n, NOTE_SLOP, say(k, N_("On the slop list (\"%s\"). Fine if it earns its place here.")), p);
            i += n ? n : step(k->text + i);
        }
    }
    free(line);
    fclose(f);
}

/* faces and shoulders: which one the word is (0 none) */
static const struct { const char *name, *stem, *ends; } GESTURES[] = {
    { N_("smirk"), "smirk", "*" }, { N_("sigh"), "sigh", "|s|ed|ing|" }, { N_("eyebrow"), "eyebrow", "|s|" },
    { N_("shrug"), "shrug", "*" }, { N_("nod"), "nod", "|s|ded|ding|" }, { N_("grin"), "grin", "|s|ned|ning|" },
    { N_("chuckle"), "chuckl", "*" }, { N_("scoff"), "scoff", "*" }, { N_("glance"), "glanc", "*" },
    { N_("frown"), "frown", "*" }, { N_("wink"), "wink", "|s|ed|ing|" }, { N_("roll of the eyes"), "", "" } };
#define N_GESTURES (int) (sizeof GESTURES / sizeof *GESTURES)

static int gesture(const char *s, size_t n, size_t *len)
{
    *len = n;
    for (int i = 0; i < N_GESTURES - 1; i++) {
        size_t l = strlen(GESTURES[i].stem);
        if (n < l || strncasecmp(s, GESTURES[i].stem, l))
            continue;
        if (*GESTURES[i].ends == '*' || n == l)
            return i + 1;
        char end[16];
        if (n - l < sizeof end - 3) {
            snprintf(end, sizeof end, "|%.*s|", (int) (n - l), s + l);
            if (strcasestr(GESTURES[i].ends, end))
                return i + 1;
        }
    }
    static const char *const ROLL[] = { "roll", "rolls", "rolled", NULL }, *const WHOSE[] = { "her", "his", "their", NULL };
    if (one_of(s, n, ROLL) && s[n] == ' ') {
        const char *w = s + n + 1;
        size_t l = word_len(w);
        if (one_of(w, l, WHOSE) && w[l] == ' ' && is_word(w + l + 1, word_len(w + l + 1), "eyes")) {
            *len = (size_t) (w + l + 5 - s);
            return N_GESTURES;
        }
    }
    return 0;
}

typedef struct {
    size_t from, to;
    int what;
} Hit;

static int hit_add(Hit **v, int *n, Hit h)
{
    if (!(*n & (*n - 1))) {                     /* doubled at 0, 1, 2, 4 … */
        Hit *m = realloc(*v, sizeof *m * (size_t) (*n ? 2 * *n : 1));
        if (!m)
            return 0;
        *v = m;
    }
    (*v)[(*n)++] = h;
    return 1;
}

static void look_gestures(const Look *k)        /* seven and more in about 1000 words */
{
    Hit *h = NULL;
    int n = 0;
    for (size_t i = k->from; i < k->to;) {
        size_t l = word_len(k->text + i), gl;
        if (!l) {
            i += step(k->text + i);
            continue;
        }
        int g = gesture(k->text + i, l, &gl);
        if (g && !hit_add(&h, &n, (Hit) { i, i + gl, g - 1 }))
            break;
        i += g ? gl : l;
    }
    for (int i = 0; i < n;) {
        int e = i, counts[sizeof GESTURES / sizeof *GESTURES] = { 0 };
        while (e < n && h[e].from - h[i].from < 6000)
            counts[h[e++].what]++;
        if (e - i < 7) {
            i++;
            continue;
        }
        char list[400] = "";
        for (;;) {                              /* the most of one first */
            int top = 0;
            for (int g = 1; g < N_GESTURES; g++)
                if (counts[g] > counts[top])
                    top = g;
            size_t l = strlen(list);
            if (!counts[top] || l + 60 > sizeof list)
                break;
            snprintf(list + l, sizeof list - l, "%s%s ×%d", l ? ", " : "", say(k, GESTURES[top].name), counts[top]);
            counts[top] = 0;
        }
        found(k, h[i].from, h[e - 1].to, NOTE_PATTERN,
              say(k, N_("%d gestures in about %d words (%s). Many faces and shrugs close together can read as filler; some "
                        "scenes want them.")), e - i, words_in(k->text, h[i].from, h[e - 1].to), list);
        i = e;
    }
    free(h);
}

/* bytes of the paragraph inside quotation marks */
static size_t speech(const char *s, size_t n)
{
    size_t in = 0, start = 0;
    int open = 0;
    for (size_t i = 0; i < n;) {
        size_t q = quote_mark(s + i);
        if (q && !open && strncmp(s + i, "”", 3)) {
            open = 1;
            start = i;
        } else if (q && open && strncmp(s + i, "“", 3)) {
            open = 0;
            in += i + q - start;
        }
        i += q ? q : 1;
    }
    return in;
}

static void look_dialogue(const Look *k)        /* eight paragraphs of speech and more with little around them */
{
    size_t first = 0, last = 0, in = 0, total = 0;
    int run = 0;
    for (size_t i = k->from; i <= k->to;) {
        size_t s = i, e = i;
        while (e < k->to && k->text[e] != '\n')
            e++;
        i = e + 1;
        while (s < e && isspace((unsigned char) k->text[s]))
            s++;
        while (e > s && isspace((unsigned char) k->text[e - 1]))
            e--;
        if (s == e && i <= k->to)
            continue;                           /* an empty line */
        size_t sp = speech(k->text + s, e - s);
        if (s < e && ((quote_mark(k->text + s) && strncmp(k->text + s, "”", 3)) || sp * 10 > (e - s) * 6)) {
            if (!run++)
                first = s, in = total = 0;
            last = e;
            in += sp;
            total += e - s;
            if (i <= k->to)
                continue;
        }
        int outside = total ? (int) (100 - 100 * in / total) : 0;
        if (run >= 8 && outside < 20)
            found(k, first, last, NOTE_PATTERN,
                  say(k, N_("%d paragraphs of dialogue in a row, %d%% of it outside the quotes. Not a problem in itself: look "
                            "at whether the reader can still see where they are and what they do.")), run, outside);
        run = 0;
    }
}

static const char *const STOP[] = {
    "about", "above", "after", "again", "against", "and", "any", "are", "because", "been", "before", "being", "below",
    "between", "both", "but", "could", "did", "does", "doing", "down", "during", "each", "few", "for", "from", "further",
    "had", "has", "have", "having", "her", "here", "hers", "herself", "him", "himself", "his", "how", "into", "its",
    "itself", "just", "more", "most", "myself", "nor", "not", "now", "off", "once", "only", "other", "our", "ours", "out",
    "over", "own", "same", "she", "should", "some", "such", "than", "that", "the", "their", "theirs", "them", "themselves",
    "then", "there", "these", "they", "this", "those", "through", "too", "under", "until", "very", "was", "were", "what",
    "when", "where", "which", "while", "who", "whom", "why", "will", "with", "would", "you", "your", "yours", "yourself",
    "said", "says", "say", "like", "one", "back", "even", "still", NULL };

/* a name: written with a capital in the middle of a sentence somewhere */
static int is_name(const Look *k, const char *w, size_t n)
{
    for (size_t i = k->from + 2; i + n <= k->to; i++)
        if (isupper((unsigned char) k->text[i]) && k->text[i - 1] == ' ' && !strncasecmp(k->text + i, w, n) &&
            (islower((unsigned char) k->text[i - 2]) || k->text[i - 2] == ',' || k->text[i - 2] == ';') &&
            word_len(k->text + i) == n)
            return 1;
    return 0;
}

typedef struct Seen {
    struct Seen *next;
    const char *w;
    size_t n, at[2];
    int count;
} Seen;

static void look_words(const Look *k)           /* the same word three times in a few lines */
{
    enum { SLOTS = 4096 };
    Seen **tab = calloc(SLOTS, sizeof *tab);
    for (size_t i = k->from; tab && i < k->to;) {
        const char *s = k->text + i;
        size_t n = word_len(s);
        if (!n) {
            i += step(s);
            continue;
        }
        size_t at = i;
        i += n;
        if (n < 4 || one_of(s, n, STOP))
            continue;
        unsigned h = 5381;
        for (size_t c = 0; c < n; c++)
            h = h * 33 + (unsigned) tolower((unsigned char) s[c]);
        Seen *e = tab[h % SLOTS];
        while (e && (e->n != n || strncasecmp(e->w, s, n)))
            e = e->next;
        if (!e) {
            if (!(e = calloc(1, sizeof *e)))
                break;
            e->w = s;
            e->n = n;
            e->next = tab[h % SLOTS];
            tab[h % SLOTS] = e;
        }
        while (e->count && at - e->at[0] >= 240) {  /* only those close by */
            e->at[0] = e->at[1];
            e->count--;
        }
        if (e->count < 2) {
            e->at[e->count++] = at;
            continue;
        }
        if (!is_name(k, s, n)) {
            char w[80];
            snprintf(w, sizeof w, "%.*s", (int) n, s);
            for (char *c = w; *c; c++)
                *c = (char) tolower((unsigned char) *c);
            found(k, e->at[0], at + n, NOTE_REPETITION, say(k, N_("\"%s\" three times in about %d words.")), w,
                  words_in(k->text, e->at[0], at + n));
        }
        e->count = 0;
    }
    for (int i = 0; tab && i < SLOTS; i++)
        for (Seen *e = tab[i], *next; e; e = next) {
            next = e->next;
            free(e);
        }
    free(tab);
}

static int sentence_end(const char *text, size_t at)    /* . ! ? … just before at */
{
    return at && (strchr(".!?", text[at - 1]) || (at >= 3 && !strncmp(text + at - 3, "…", 3)));
}

static void look_starts(const Look *k)          /* three sentences and more in a row that start alike */
{
    size_t first = 0, last = 0, wl = 0;
    const char *w = NULL;
    int run = 0;
    for (size_t i = k->from; i <= k->to; i++) {
        int line = i == k->from || k->text[i - 1] == '\n', end = i == k->to;
        if (!end && !line && !(isspace((unsigned char) k->text[i - 1]) && sentence_end(k->text, i - 1)))
            continue;
        size_t s = i + (end ? 0 : quote_mark(k->text + i)), n = 0;
        if (!end && isupper((unsigned char) k->text[s])) {
            n = 1;
            for (;;) {
                size_t a = islower((unsigned char) k->text[s + n]) ? 1 : apostrophe(k->text + s + n);
                if (!a)
                    break;
                n += a;
            }
        }
        if (!end && !line && !n)
            continue;
        if (!end && !line && w && n == wl && !strncmp(w, k->text + s, n)) {
            run++;
            last = s + n;
            continue;
        }
        if (run >= 3 && !(wl == 1 && *w == 'I'))
            found(k, first, last, NOTE_REPETITION, say(k, N_("%d sentences in a row start with \"%.*s\".")), run, (int) wl, w);
        w = n ? k->text + s : NULL;
        wl = n;
        first = s;
        last = s + n;
        run = n ? 1 : 0;
    }
}

/* ---- "It wasn't X. It was Y.", "not X, but Y" ---- */
static const char *const ISNT[] = { "wasn't", "isn't", "weren't", "aren't", NULL };
static const char *const IS[] = { "was", "is", "were", "are", NULL };
static const char *const ITS[] = { "it's", "that's", "he's", "she's", "they're", NULL };
static const char *const WHO[] = { "it", "this", "that", "he", "she", "they", "these", "those", "there", NULL };
static const char *const HELPERS[] = { "could", "did", "do", "does", "would", "should", "will", "can", "had", "has", "have",
                                       "must", "might", "may", "shall", NULL };
static const char *const SUBJECT[] = { "i", "he", "she", "it", "they", "we", "you", "there", "this", "that", NULL };

static size_t skip_to_word(const char *t, size_t i, size_t to)     /* over spaces, quotes and stars */
{
    while (i < to && !letter(t + i))
        i += step(t + i);
    return i;
}

/* after the "not" ending at i: ", but" (or " but") in the same sentence, followed by no new subject: where it ends */
static size_t but_after(const char *t, size_t i, size_t to)
{
    size_t stop = i + 90 < to ? i + 90 : to;
    for (size_t w = skip_to_word(t, i, to), n; w < stop; w = skip_to_word(t, w + n, to)) {
        for (size_t c = i; c < w; c++)
            if (strchr(".!?;:\n", t[c]))
                return 0;
        i = w;
        if (!(n = word_len(t + w)))
            return 0;
        if (is_word(t + w, n, "but")) {
            size_t next = skip_to_word(t, w + n, to), l = next < to ? word_len(t + next) : 0;
            return l && !one_of(t + next, l, SUBJECT) && !is_word(t + next, l, "also") ? next + l : 0;
        }
    }
    return 0;
}

/* after the "wasn't" ending at i (its subject who): the next sentence or clause says what it was: where it ends */
static size_t was_after(const char *t, size_t i, size_t to, int who)
{
    size_t stop = i + 110 < to ? i + 110 : to;
    for (; i < stop && t[i] != '\n'; i += step(t + i)) {
        size_t cut = strchr(".;,:!?", t[i]) ? 1 : !strncmp(t + i, "—", 3) || !strncmp(t + i, "–", 3) || !strncmp(t + i, "…", 3) ? 3 : 0;
        if (!cut)
            continue;
        size_t s = skip_to_word(t, i + cut, to), n = s < to ? word_len(t + s) : 0;
        for (size_t c = i; c < s; c++)
            if (t[c] == '\n')
                return 0;
        if (!n)
            return 0;
        int its = one_of(t + s, n, ITS), w2 = its ? (its == 1 ? 1 : its == 2 ? 3 : its + 1) : one_of(t + s, n, WHO);
        size_t v = skip_to_word(t, s + n, to), vl = v < to ? word_len(t + v) : 0;
        int same = w2 && (w2 == who || (w2 <= 3 && who <= 3));
        if (same && (its ? !is_word(t + v, vl, "not") : one_of(t + v, vl, IS) != 0)) {
            size_t e = its ? v : v + vl;
            while (e < to && !strchr(".!?\n", t[e]) && strncmp(t + e, "…", 3))
                e += step(t + e);
            return e < to && strchr(".!?", t[e]) ? e + 1 : e;
        }
        if (strchr(".!?", t[i]))
            return 0;                           /* the next sentence is about something else */
    }
    return 0;
}

static void look_turns(const Look *k)
{
    Hit *h = NULL;
    int n = 0, who = 0;
    const char *t = k->text;
    size_t who_at = 0, before = 0, before_n = 0;
    for (size_t i = skip_to_word(t, k->from, k->to), l; i < k->to; i = skip_to_word(t, i + l, k->to)) {
        if (!(l = word_len(t + i)))
            break;
        int adjacent = before_n && i - before - before_n == 1;      /* a space between them */
        size_t end = 0, start = i;
        int not_ = is_word(t + i, l, "not"), copula = not_ && adjacent && one_of(t + before, before_n, IS);
        int isnt = one_of(t + i, l, ISNT);
        size_t subj = copula ? before : i;
        if ((isnt || copula) && who && subj - who_at < 8)
            start = who_at, end = was_after(t, i + l, k->to, who);
        if (!end && (isnt || (not_ && !(adjacent && one_of(t + before, before_n, HELPERS))))) {
            size_t nx = skip_to_word(t, i + l, k->to);
            if (nx < k->to && !is_word(t + nx, word_len(t + nx), "only"))
                start = i, end = but_after(t, i + l, k->to);
        }
        if (end && !hit_add(&h, &n, (Hit) { start, end, 0 }))
            break;
        int w = one_of(t + i, l, WHO);
        if (w)
            who = w, who_at = i;
        before = i;
        before_n = l;
        if (end) {
            l = end - i;
            before_n = 0;
            who = 0;
        }
    }
    for (int i = 0; n >= TURNS && i < n; i++)
        found(k, h[i].from, h[i].to, NOTE_PATTERN,
              say(k, N_("This turn comes %d times in the chapter. Once is style, after that it's a habit.")), n);
    free(h);
}

static int by_place(const void *a, const void *b)
{
    const Note *x = a, *y = b;
    return x->at < y->at ? -1 : x->at > y->at ? 1 : x->id - y->id;
}

void notes_check(const char *text, size_t from, size_t to, int translated, Notes *out)
{
    size_t len = strlen(text), body = (size_t) (wr_body_of(text) - text);
    Look k = { text, from > body ? from : body, to < len ? to : len, translated, out };
    if (k.from >= k.to)
        return;
    look_slop(&k);
    look_gestures(&k);
    look_dialogue(&k);
    look_words(&k);
    look_starts(&k);
    look_turns(&k);
    if (out->n)
        qsort(out->v, (size_t) out->n, sizeof *out->v, by_place);
}

/* ---- a model's review: <note><quote>…</quote><kind>…</kind><why>…</why><suggestion>…</suggestion></note> ---- */
static const char *tag_after(const char *s, const char *end)       /* the next <word> */
{
    for (; s < end && (s = memchr(s, '<', (size_t) (end - s))); s++) {
        const char *e = s + 1;
        while (e < end && (isalnum((unsigned char) *e) || *e == '_'))
            e++;
        if (e > s + 1 && e < end && *e == '>')
            return s;
    }
    return end;
}

static char *field(const char *from, const char *end, const char *name)
{
    char tag[32];
    snprintf(tag, sizeof tag, "<%s>", name);
    const char *s = memmem(from, (size_t) (end - from), tag, strlen(tag));
    if (!s)
        return strdup("");
    s += strlen(tag);
    snprintf(tag, sizeof tag, "</%s>", name);
    const char *e = memmem(s, (size_t) (end - s), tag, strlen(tag));
    if (!e)
        e = tag_after(s, end);
    char *v = strndup(s, (size_t) (e - s));
    return v ? sx_trim(v) : strdup("");
}

static int kind_of(const char *s)
{
    while (*s && !letter(s))
        s++;
    for (int i = 0; i < NOTE_KINDS; i++)
        if (!strncasecmp(s, NOTE_KIND_NAMES[i], 5))
            return i;
    return NOTE_OTHER;
}

void notes_parse(const char *answer, Notes *out)
{
    for (const char *s = answer; (s = strstr(s, "<note>"));) {
        s += 6;
        const char *close = strstr(s, "</note>"), *next = strstr(s, "<note>");
        const char *end = close && (!next || close < next) ? close : next ? next : s + strlen(s);
        char *quote = field(s, end, "quote"), *why = field(s, end, "why"), *kind = field(s, end, "kind"),
             *sug = field(s, end, "suggestion");
        if (quote && why && kind && sug && *quote && *why)
            notes_add(out, kind_of(kind), quote, strlen(quote), why, sug);
        free(quote);
        free(why);
        free(kind);
        free(sug);
        s = end;
    }
}

/* ---- where a quote is ---- */
typedef struct {
    char *s;
    size_t *from, *to;              /* where each byte was in the text */
    size_t n;
} Plain;

/* small letters, plain quotes and dashes, one space for any, none beside a dash, no * */
static Plain plain(const char *t)
{
    static const struct { const char *was, *is; } SIGNS[] = {
        { "“", "\"" }, { "”", "\"" }, { "„", "\"" }, { "‘", "'" }, { "’", "'" }, { "–", "-" }, { "—", "-" }, { "…", "..." } };
    size_t len = strlen(t);
    Plain p = { malloc(len + 1), malloc(sizeof(size_t) * (len + 1)), malloc(sizeof(size_t) * (len + 1)), 0 };
    if (!p.s || !p.from || !p.to) {
        free(p.s);
        free(p.from);
        free(p.to);
        return (Plain) { strdup(""), NULL, NULL, 0 };
    }
    for (size_t i = 0; i < len;) {
        size_t n = step(t + i);
        const char *as = NULL;
        char one[2] = { 0, 0 };
        for (size_t k = 0; n == 3 && k < sizeof SIGNS / sizeof *SIGNS; k++)
            if (!strncmp(t + i, SIGNS[k].was, 3))
                as = SIGNS[k].is;
        if (!as && n == 1) {
            one[0] = isspace((unsigned char) t[i]) ? ' ' : (char) tolower((unsigned char) t[i]);
            as = one;
        }
        if (t[i] == '*' || (as && *as == ' ' && p.n && (p.s[p.n - 1] == ' ' || p.s[p.n - 1] == '-'))) {
            i += n;
            continue;
        }
        size_t out = as ? strlen(as) : n;
        if (as && *as == '-' && p.n && p.s[p.n - 1] == ' ')
            p.n--;                      /* a quote's dashes come with other spaces (dash.c) */
        for (size_t k = 0; k < out; k++) {
            p.s[p.n] = as ? as[k] : t[i + k];
            p.from[p.n] = i;
            p.to[p.n++] = i + n;
        }
        i += n;
    }
    p.s[p.n] = 0;
    return p;
}

static void plain_free(Plain *p)
{
    free(p->s);
    free(p->from);
    free(p->to);
}

static size_t apart(size_t a, size_t b)
{
    return a > b ? a - b : b - a;
}

static int nearest(const char *text, const char *q, size_t near_, size_t *at)
{
    int any = 0;
    for (const char *s = text; *q && (s = strstr(s, q)); s += step(s)) {
        size_t p = (size_t) (s - text);
        if (!any || apart(p, near_) < apart(*at, near_))
            *at = p;
        any = 1;
    }
    return any;
}

static char *small(const char *s, size_t n)
{
    char *o = strndup(s, n);
    for (char *c = o; c && *c; c++)
        *c = (char) tolower((unsigned char) *c);
    return o;
}

/* the sentences most like the quote, near its place */
static int alike_near(const char *text, const char *quote, size_t near_, size_t *from, size_t *to)
{
    size_t len = strlen(text), ql = strlen(quote);
    int qs = 0;
    for (size_t i = 1; i <= ql; i++)            /* how many sentences the quote has */
        qs += sentence_end(quote, i) && !sentence_end(quote + i, 1) && strncmp(quote + i, "…", 3) != 0;
    if (qs < 1)
        qs = 1;
    if (ql > FUZZY_QUOTE || qs > 6)
        return 0;
    Hit *s = NULL;
    int n = 0;
    size_t lo = near_ > FUZZY_NEAR ? near_ - FUZZY_NEAR : 0, hi = near_ + FUZZY_NEAR < len ? near_ + FUZZY_NEAR : len;
    while (lo < hi && ((unsigned char) text[lo] & 0xc0) == 0x80)
        lo++;
    for (size_t i = lo; i < hi;) {
        while (i < hi && isspace((unsigned char) text[i]))
            i++;
        size_t a = i;
        while (i < len && text[i] != '\n' && !(i > a && sentence_end(text, i) && !sentence_end(text + i, 1)))
            i += step(text + i);
        size_t q;
        while ((q = quote_mark(text + i)) && strncmp(text + i, "“", 3) && i > a && sentence_end(text, i))
            i += q;
        if (i > a && !hit_add(&s, &n, (Hit) { a, i, 0 }))
            break;
        if (i == a)
            i++;
    }
    char *q = small(quote, ql);
    double best = 0;
    for (int size = qs; q && size <= qs + 1; size++)
        for (int i = 0; i + size <= n; i++) {
            size_t a = s[i].from, b = s[i + size - 1].to;
            char *t = small(text + a, b - a);
            double r = t ? sug_alike(t, b - a, q, ql, best) : 0;
            free(t);
            if (r > best) {
                best = r;
                *from = a;
                *to = b;
            }
        }
    free(q);
    free(s);
    return best >= 0.75;
}

int notes_find(const char *text, const char *quote, size_t near_, size_t *from, size_t *to)
{
    char *q = strdup(quote), *t = q ? sx_trim(q) : NULL;
    size_t at = 0;
    int ok = 0;
    if (t && *t && nearest(text, t, near_, &at)) {
        *from = at;
        *to = at + strlen(t);
        ok = 1;
    }
    for (int bare = 0; t && *t && !ok && bare < 2; bare++) {    /* evened out; then without quotation marks around it */
        Plain p = plain(text), w = plain(t);
        char *ws = sx_trim(w.s);
        size_t wl = strlen(ws);
        if (bare) {
            while (*ws == '"')
                ws++, wl--;
            while (wl && ws[wl - 1] == '"')
                ws[--wl] = 0;
        }
        size_t np = 0;                              /* near_, as a place in p */
        while (np < p.n && p.from[np] < near_)
            np++;
        if (wl && p.n && nearest(p.s, ws, np, &at)) {
            *from = p.from[at];
            *to = p.to[at + wl - 1];
            ok = 1;
        }
        plain_free(&p);
        plain_free(&w);
    }
    if (t && *t && !ok)
        ok = alike_near(text, t, near_, from, to);
    free(q);
    return ok;
}

int notes_same(const char *now, size_t len, const char *original)
{
    return len && sug_alike(now, len, original, strlen(original), 0) >= SAME_ENOUGH;
}

int notes_place(const char *text, const Note *n, size_t *from, size_t *to)
{
    size_t l = strlen(n->quote);
    if (l && n->at <= strlen(text) && !strncmp(text + n->at, n->quote, l)) {
        *from = n->at;
        *to = n->at + l;
        return 1;
    }
    return notes_find(text, n->quote, n->at, from, to) && notes_same(text + *from, *to - *from, n->original);
}
