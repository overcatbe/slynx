/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's knowledge, as AIcove's knowledge.py: the files in personas/<id>/knowledge/ (text,
 * Markdown, PDF, EPUB, ...), its own material. Small enough, all of it goes into the system prompt.
 * Too big for that (books), the persona gets a list of the files and two tools that only reach
 * into this folder: search_knowledge and read_knowledge. PDF, EPUB and Word files are turned into
 * text once; the text is kept in knowledge/.text/ and made again when the file changes.
 *
 * "handbook: yes" in persona.txt (Scotty): slynx's Handbook is in its knowledge too, read where it's
 * installed. Never a copy: what slynx's next version says is what the persona knows.
 *
 * The same numbers, texts and steps as there. Lengths count characters as Python does (UTF-8
 * characters, not bytes); "lower case" for the search is ASCII and Latin-1 letters. */
#define _GNU_SOURCE
#include "buf.h"
#include "knowledge.h"
#include "persona-settings.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* word for word from AIcove's knowledge.py (TOOLS) */
static const char TOOLS_JSON[] =
    "[{\"type\": \"function\", \"function\": {\"name\": \"search_knowledge\", \"description\": \"Search your knowledge (the material the user gave you) for passages with these words. Returns the best passages with file name and line number; read more around one with read_knowledge.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"words\": {\"type\": \"string\", \"description\": \"What to look for: a few telling words or a name. Upper/lower case doesn't matter.\"}}, \"required\": [\"words\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"read_knowledge\", \"description\": \"Read a part of one of your knowledge files, from a line on.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file\": {\"type\": \"string\", \"description\": \"The file name as in the list of your knowledge.\"}, \"start_line\": {\"type\": \"integer\", \"description\": \"The first line to read (1 = the beginning).\"}, \"max_lines\": {\"type\": \"integer\", \"description\": \"How many lines at most (default 150).\"}}, \"required\": [\"file\"]}}}]";

#define FOLDER "knowledge"
#define CACHE ".text"
static const char *const PLAIN[] = { ".txt", ".md", ".markdown", ".csv", ".tsv", ".json", ".xml", ".yaml", ".yml",
                                     ".ini", ".log", ".py", ".sh", ".c", ".h", ".js", ".css", ".tex", ".rst",
                                     ".org", ".srt", NULL };
static const char *const CONVERTED[] = { ".pdf", ".epub", ".docx", ".odt", ".html", ".htm", NULL };
/* All of it in the prompt while it takes at most this share of the context. */
#define SHARE 0.25
/* A rough count: tokens per character of ordinary text. */
#define PER_CHAR (1 / 3.5)
#define MAX_OUTPUT 12000

/* ---- small text helpers ---- */
static int is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

/* s.strip() */
static void strip_span(const char *s, size_t len, size_t *a, size_t *b)
{
    *a = 0;
    *b = len;
    while (*a < *b && is_space(s[*a]))
        (*a)++;
    while (*b > *a && is_space(s[*b - 1]))
        (*b)--;
}

static int ext_in(const char *path, const char *const *list)
{
    const char *slash = strrchr(path, '/'), *dot = strrchr(slash ? slash : path, '.');
    if (!dot)
        return 0;
    for (int i = 0; list[i]; i++)
        if (!strcasecmp(dot, list[i]))
            return 1;
    return 0;
}

/* ---- HTML (and Word/LibreOffice/EPUB inside) to text, as strip_tags ---- */
static const struct {
    const char *name, *utf8;
} ENTITIES[] = {
    { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" }, { "nbsp", "\xc2\xa0" },
    { "mdash", "—" }, { "ndash", "–" }, { "hellip", "…" }, { "lsquo", "‘" }, { "rsquo", "’" }, { "ldquo", "“" },
    { "rdquo", "”" }, { "laquo", "«" }, { "raquo", "»" }, { "copy", "©" }, { "reg", "®" }, { "trade", "™" },
    { "deg", "°" }, { "middot", "·" }, { "bull", "•" }, { "times", "×" }, { "shy", "\xc2\xad" },
    { "auml", "ä" }, { "ouml", "ö" }, { "uuml", "ü" }, { "Auml", "Ä" }, { "Ouml", "Ö" }, { "Uuml", "Ü" },
    { "szlig", "ß" }, { "eacute", "é" }, { "egrave", "è" }, { "aacute", "á" }, { "agrave", "à" },
    { "oacute", "ó" }, { "iacute", "í" }, { "uacute", "ú" }, { "ccedil", "ç" }, { "ntilde", "ñ" },
};

static void put_cp(Buf *b, unsigned long c)
{
    char u[4];
    int n;
    if (c == 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        c = 0xFFFD;
    if (c < 0x80) {
        u[0] = (char) c;
        n = 1;
    } else if (c < 0x800) {
        u[0] = (char) (0xC0 | c >> 6);
        u[1] = (char) (0x80 | (c & 63));
        n = 2;
    } else if (c < 0x10000) {
        u[0] = (char) (0xE0 | c >> 12);
        u[1] = (char) (0x80 | (c >> 6 & 63));
        u[2] = (char) (0x80 | (c & 63));
        n = 3;
    } else {
        u[0] = (char) (0xF0 | c >> 18);
        u[1] = (char) (0x80 | (c >> 12 & 63));
        u[2] = (char) (0x80 | (c >> 6 & 63));
        u[3] = (char) (0x80 | (c & 63));
        n = 4;
    }
    buf_add(b, u, (size_t) n);
}

static int tag_is(const char *p, const char *name)     /* <name followed by not a letter or digit */
{
    size_t n = strlen(name);
    return !strncasecmp(p, name, n) && !(p[n] >= 'a' && p[n] <= 'z') && !(p[n] >= 'A' && p[n] <= 'Z') &&
           !(p[n] >= '0' && p[n] <= '9');
}

static char *strip_tags(const char *m)
{
    Buf b = { 0 };
    const char *p = m;
    while (*p) {
        if (*p == '<') {
            const char *q = p + 1;
            if (tag_is(q, "script") || tag_is(q, "style")) {   /* (?is)<(script|style)\b.*?</\1> */
                const char *name = tag_is(q, "script") ? "script" : "style";
                const char *e = p;
                char close[16];
                snprintf(close, sizeof close, "</%s>", name);
                size_t cl = strlen(close);
                while (*e && strncasecmp(e, close, cl))
                    e++;
                if (*e) {
                    buf_add(&b, " ", 1);
                    p = e + cl;
                    continue;
                }
            }
            /* (?i)<br\s*\/?>|</p>|</div>|</h\d>|</li>|</tr> */
            if (!strncasecmp(q, "br", 2)) {
                const char *e = q + 2;
                while (is_space(*e))
                    e++;
                if (*e == '/')
                    e++;
                if (*e == '>') {
                    buf_add(&b, "\n", 1);
                    p = e + 1;
                    continue;
                }
            }
            if (*q == '/') {
                static const char *const ENDS[] = { "p>", "div>", "li>", "tr>", NULL };
                int hit = 0;
                for (int k = 0; ENDS[k] && !hit; k++)
                    if (!strncasecmp(q + 1, ENDS[k], strlen(ENDS[k]))) {
                        p = q + 1 + strlen(ENDS[k]);
                        hit = 1;
                    }
                if (!hit && (q[1] == 'h' || q[1] == 'H') && q[2] >= '0' && q[2] <= '9' && q[3] == '>') {
                    p = q + 4;
                    hit = 1;
                }
                if (hit) {
                    buf_add(&b, "\n", 1);
                    continue;
                }
            }
            const char *e = strchr(q, '>');     /* <[^>]+> */
            if (e && e > q) {
                p = e + 1;
                continue;
            }
        }
        if (*p == '&') {                /* html.unescape: the usual names and numbers */
            const char *semi = strchr(p, ';');
            if (semi && semi - p <= 10) {
                if (p[1] == '#') {
                    char *end;
                    unsigned long c = p[2] == 'x' || p[2] == 'X' ? strtoul(p + 3, &end, 16) : strtoul(p + 2, &end, 10);
                    if (end == semi) {
                        put_cp(&b, c);
                        p = semi + 1;
                        continue;
                    }
                } else {
                    int found = 0;
                    for (size_t k = 0; k < sizeof ENTITIES / sizeof ENTITIES[0] && !found; k++)
                        if ((size_t) (semi - p - 1) == strlen(ENTITIES[k].name) &&
                            !strncmp(p + 1, ENTITIES[k].name, (size_t) (semi - p - 1))) {
                            buf_puts(&b, ENTITIES[k].utf8);
                            found = 1;
                        }
                    if (found) {
                        p = semi + 1;
                        continue;
                    }
                }
            }
        }
        buf_add(&b, p, 1);
        p++;
    }
    char *t = buf_take(&b);
    /* [ \t]+ -> " ", then \n\s*\n\s*\n+ -> "\n\n", stripped */
    Buf o = { 0 };
    for (const char *s = t; *s;) {
        if (*s == ' ' || *s == '\t') {
            while (*s == ' ' || *s == '\t')
                s++;
            buf_add(&o, " ", 1);
            continue;
        }
        buf_add(&o, s++, 1);
    }
    free(t);
    t = buf_take(&o);
    Buf r = { 0 };
    for (size_t i = 0, n = strlen(t); i < n;) {
        if (t[i] == '\n') {             /* \n\s*\n\s*\n+ */
            size_t j = i + 1;
            int nl = 1;
            size_t last_nl = i;
            while (j < n && is_space(t[j])) {
                if (t[j] == '\n') {
                    nl++;
                    last_nl = j;
                }
                j++;
            }
            if (nl >= 3) {
                buf_add(&r, "\n\n", 2);
                i = last_nl + 1;
                continue;
            }
        }
        buf_add(&r, t + i, 1);
        i++;
    }
    free(t);
    t = buf_take(&r);
    size_t a, z;
    strip_span(t, strlen(t), &a, &z);
    memmove(t, t + a, z - a);
    t[z - a] = 0;
    return t;
}

/* ---- the files ---- */
static int run_out(char *const argv[], char **out)
{
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, out);
}

static char *replace_all(const char *s, const char *a, const char *b)
{
    Buf o = { 0 };
    size_t al = strlen(a);
    for (const char *p = s; *p;) {
        if (!strncmp(p, a, al)) {
            buf_puts(&o, b);
            p += al;
        } else
            buf_add(&o, p++, 1);
    }
    return buf_take(&o);
}

/* The text of a PDF, EPUB, Word/LibreOffice or HTML file, or NULL if it can't be had. */
static char *convert(const char *path)
{
    const char *slash = strrchr(path, '/'), *dot = strrchr(slash ? slash : path, '.');
    char ext[16] = "";
    snprintf(ext, sizeof ext, "%s", dot ? dot : "");
    for (char *e = ext; *e; e++)
        *e = (char) (*e >= 'A' && *e <= 'Z' ? *e + 32 : *e);
    char *out = NULL;
    if (!strcmp(ext, ".pdf")) {
        char *argv[] = { "pdftotext", "-layout", "-enc", "UTF-8", (char *) path, "-", NULL };
        if (run_out(argv, &out) == 0)
            return out ? out : strdup("");
        free(out);
        return NULL;
    }
    if (!strcmp(ext, ".html") || !strcmp(ext, ".htm")) {
        char *m = file_bytes(path, NULL);
        if (!m)
            return NULL;
        char *t = strip_tags(m);
        free(m);
        return t;
    }
    if (!strcmp(ext, ".docx") || !strcmp(ext, ".odt")) {
        char *argv[] = { "unzip", "-p", (char *) path, !strcmp(ext, ".docx") ? "word/document.xml" : "content.xml", NULL };
        if (run_out(argv, &out) != 0 || !out) {
            free(out);
            return NULL;
        }
        char *m;
        if (!strcmp(ext, ".docx"))
            m = replace_all(out, "</w:p>", "</p>");
        else {
            char *a = replace_all(out, "</text:p>", "</p>");
            m = replace_all(a, "</text:h>", "</p>");
            free(a);
        }
        free(out);
        char *t = strip_tags(m);
        free(m);
        return t;
    }
    /* EPUB: the chapters in the order of the archive, which is the book's order in practice. */
    char *argv[] = { "unzip", "-Z1", (char *) path, NULL };
    if (run_out(argv, &out) != 0 || !out) {
        free(out);
        return NULL;
    }
    Buf all = { 0 };
    int first = 1;
    for (char *save = NULL, *n = strtok_r(out, "\n", &save); n; n = strtok_r(NULL, "\n", &save)) {
        char low[1024];
        snprintf(low, sizeof low, "%s", n);
        for (char *c = low; *c; c++)
            *c = (char) (*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
        size_t l = strlen(low);
        int html = (l > 6 && !strcmp(low + l - 6, ".xhtml")) || (l > 5 && !strcmp(low + l - 5, ".html")) ||
                   (l > 4 && !strcmp(low + l - 4, ".htm"));
        if (!html || strstr(low, "nav"))
            continue;
        char *part = NULL;
        char *a2[] = { "unzip", "-p", (char *) path, n, NULL };
        if (run_out(a2, &part) == 0 && part) {
            char *t = strip_tags(part);
            if (!first)
                buf_add(&all, "\n\n", 2);
            buf_puts(&all, t);
            first = 0;
            free(t);
        }
        free(part);
    }
    free(out);
    return buf_take(&all);
}

/* the text of one knowledge file (converted ones from the cache), or NULL; kept while it's unchanged */
static struct {
    char *path, *text;
    struct timespec stamp;
} CACHED[256];

static char *text_of(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return NULL;
    for (int i = 0; i < 256; i++)
        if (CACHED[i].path && !strcmp(CACHED[i].path, path) && CACHED[i].stamp.tv_sec == st.st_mtim.tv_sec &&
            CACHED[i].stamp.tv_nsec == st.st_mtim.tv_nsec)
            return CACHED[i].text ? strdup(CACHED[i].text) : NULL;
    char *text = NULL;
    if (ext_in(path, PLAIN))
        text = file_bytes(path, NULL);
    else if (ext_in(path, CONVERTED)) {
        char dir[4096], cached[4200];
        const char *slash = strrchr(path, '/');
        int cache = sx_fits(dir, "%.*s/%s", (int) (slash ? slash - path : 0), path, CACHE) &&
                    sx_fits(cached, "%s/%s.txt", dir, slash ? slash + 1 : path);   /* too long: converted, not cached */
        struct stat cs;
        if (cache && stat(cached, &cs) == 0 && (cs.st_mtim.tv_sec > st.st_mtim.tv_sec ||
                                       (cs.st_mtim.tv_sec == st.st_mtim.tv_sec && cs.st_mtim.tv_nsec >= st.st_mtim.tv_nsec)))
            text = file_bytes(cached, NULL);
        if (!text) {
            text = convert(path);
            if (text && cache) {
                sx_mkdirs(dir, 0755);
                FILE *f = fopen(cached, "we");
                if (f) {
                    fputs(text, f);
                    fclose(f);
                }
            }
        }
    }
    static int next;
    int slot = next++ % 256;
    free(CACHED[slot].path);
    free(CACHED[slot].text);
    CACHED[slot].path = strdup(path);
    CACHED[slot].text = text ? strdup(text) : NULL;
    CACHED[slot].stamp = st.st_mtim;
    return text;
}

void knowledge_dir(const Persona *p, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", p->dir, FOLDER);
}

typedef struct {
    char *name, *text;              /* relative to the folder; its text */
} Item;

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *) a, *(char *const *) b); }

/* the usable files under dir (rel: its name so far), sorted, folders walked in order */
static void walk(const char *dir, const char *rel, Item **items, int *n, int *cap)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    char **names = NULL;
    int nn = 0, nc = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        if (nn == nc) {
            char **t = realloc(names, sizeof *t * (size_t) (nc = nc ? nc * 2 : 32));
            if (!t)
                break;
            names = t;
        }
        names[nn++] = strdup(e->d_name);
    }
    closedir(d);
    if (names)
        qsort(names, (size_t) nn, sizeof *names, by_name);
    /* os.walk: this folder's files first, then its folders */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < nn; i++) {
            char full[4096], r[4096];
            snprintf(full, sizeof full, "%s/%s", dir, names[i]);
            snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", names[i]);
            struct stat st;
            if (stat(full, &st) != 0)
                continue;
            if (pass == 1 && S_ISDIR(st.st_mode))
                walk(full, r, items, n, cap);
            else if (pass == 0 && S_ISREG(st.st_mode) && (ext_in(names[i], PLAIN) || ext_in(names[i], CONVERTED))) {
                char *t = text_of(full);
                size_t a, z;
                if (t)
                    strip_span(t, strlen(t), &a, &z);
                if (!t || a == z) {     /* that could be read, with something in it */
                    free(t);
                    continue;
                }
                if (*n == *cap) {
                    Item *it = realloc(*items, sizeof *it * (size_t) (*cap = *cap ? *cap * 2 : 16));
                    if (!it) {
                        free(t);
                        continue;
                    }
                    *items = it;
                }
                (*items)[*n].name = strdup(r);
                (*items)[*n].text = t;
                (*n)++;
            }
        }
    for (int i = 0; i < nn; i++)
        free(names[i]);
    free(names);
}

#define HANDBOOK "slynx-handbook"           /* its files' folder in the persona's list */

static const char *handbook_dir(void)
{
    const char *d = getenv("SLYNX_DOCDIR");         /* (for trying the texts from the source, as in slynxsys) */
    return d && *d ? d : SLYNX_DATADIR "/handbook";
}

static int has_handbook(const Persona *p)           /* the head line "handbook: yes" */
{
    for (const char *l = p->other; l && *l; l += strcspn(l, "\n"), l += *l == '\n')
        if (!strncasecmp(l, "handbook:", 9)) {
            l += 9;
            l += strspn(l, " \t");
            return !strncasecmp(l, "yes", 3);
        }
    return 0;
}

/* its own files, then slynx's Handbook when it has it */
static int texts(const Persona *p, Item **out)
{
    char dir[1100];
    knowledge_dir(p, dir, sizeof dir);
    int n = 0, cap = 0;
    *out = NULL;
    walk(dir, "", out, &n, &cap);
    if (has_handbook(p))
        walk(handbook_dir(), HANDBOOK, out, &n, &cap);
    return n;
}

static int of_handbook(const char *name)
{
    return !strncmp(name, HANDBOOK "/", sizeof HANDBOOK);
}

static void items_free(Item *it, int n)
{
    for (int i = 0; i < n; i++) {
        free(it[i].name);
        free(it[i].text);
    }
    free(it);
}

int knowledge_count(const Persona *p, long *tokens)
{
    Item *it;
    int n = texts(p, &it);
    double size = 0;
    for (int i = 0; i < n; i++)
        size += (double) utf8_chars(it[i].text, strlen(it[i].text));
    if (tokens)
        *tokens = (long) (size * PER_CHAR);
    items_free(it, n);
    return n;
}

int knowledge_files(const Persona *p, KnowFile **out)
{
    Item *it;
    int n = texts(p, &it), k = 0;
    *out = n ? calloc((size_t) n, sizeof **out) : NULL;
    if (n && !*out) {
        items_free(it, n);
        return 0;
    }
    for (int i = 0; i < n; i++) {
        long tokens = (long) ((double) utf8_chars(it[i].text, strlen(it[i].text)) * PER_CHAR);
        int hb = of_handbook(it[i].name);
        if (hb && k && (*out)[k - 1].handbook) {    /* the Handbook: one row for all its pages */
            (*out)[k - 1].tokens += tokens;
            continue;
        }
        snprintf((*out)[k].name, sizeof (*out)[k].name, "%s", it[i].name);
        (*out)[k].tokens = tokens;
        (*out)[k++].handbook = hb;
    }
    items_free(it, n);
    return k;
}

int knowledge_usable(const char *name)
{
    return ext_in(name, PLAIN) || ext_in(name, CONVERTED);
}

/* how many lines (str.splitlines) */
static int count_lines(const char *t)
{
    int n = 0;
    size_t len = strlen(t);
    for (size_t i = 0; i < len; i++)
        if (t[i] == '\n')
            n++;
    return n + (len && t[len - 1] != '\n');
}

/* The first few headings or chapter lines of a text, for the list of files. */
static void heads(const char *text, Buf *out)
{
    int found = 0;
    for (const char *line = text; *line && found < 8;) {
        size_t n = strcspn(line, "\n");
        const char *p = line;
        while (p < line + n && is_space(*p))
            p++;
        int hit = 0;
        size_t hashes = 0;
        while (p + hashes < line + n && p[hashes] == '#')
            hashes++;
        if (hashes >= 1 && hashes <= 3 && p + hashes < line + n && is_space(p[hashes])) {
            const char *q = p + hashes;
            while (q < line + n && is_space(*q))
                q++;
            hit = q < line + n;
        }
        static const char *const WORDS[] = { "chapter", "kapitel", "book", "part", "teil", NULL };
        for (int k = 0; !hit && WORDS[k]; k++) {
            size_t wl = strlen(WORDS[k]);
            if ((size_t) (line + n - p) >= wl && !strncasecmp(p, WORDS[k], wl)) {
                char c = p + wl < line + n ? p[wl] : 0;
                hit = !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                        (unsigned char) c >= 0x80);
            }
        }
        if (hit) {                      /* line.strip("# ").strip(), at most 60 characters */
            const char *a = line, *z = line + n;
            while (a < z && (*a == '#' || *a == ' '))
                a++;
            while (z > a && (z[-1] == '#' || z[-1] == ' '))
                z--;
            while (a < z && is_space(*a))
                a++;
            while (z > a && is_space(z[-1]))
                z--;
            buf_puts(out, found ? "; " : ": ");
            buf_add(out, a, utf8_first(a, (size_t) (z - a), 60));
            found++;
        }
        line += n + (line[n] == '\n');
    }
}

char *knowledge_for_prompt(const Persona *p, int n_ctx, int tools_possible, int *look_up)
{
    *look_up = 0;
    Item *it;
    int n = texts(p, &it);
    if (!n)
        return strdup("");
    double size = 0;
    for (int i = 0; i < n; i++)
        size += (double) utf8_chars(it[i].text, strlen(it[i].text)) * PER_CHAR;
    Buf b = { 0 };
    if (size <= SHARE * n_ctx || !tools_possible) {
        /* Without tools only what fits can be shown; the rest is cut off. */
        size_t room = (size_t) (SHARE * n_ctx / PER_CHAR), used = 0;
        int cut = size > SHARE * n_ctx;
        buf_puts(&b, persona_setting(PS_KNOWLEDGE));
        buf_puts(&b, "\n\n");
        for (int i = 0; i < n; i++) {
            const char *t = it[i].text;
            size_t len = strlen(t);
            if (cut) {
                if (used >= room)
                    break;
                len = utf8_first(t, len, room - used);
                used += utf8_chars(t, len);
            }
            size_t a, z;
            strip_span(t, len, &a, &z);
            buf_putf(&b, "%s=== %s ===\n", i ? "\n\n" : "", it[i].name);
            buf_add(&b, t + a, z - a);
        }
        items_free(it, n);
        return buf_take(&b);
    }
    buf_puts(&b, persona_setting(PS_KNOWLEDGE_LONG));
    buf_puts(&b, "\n");
    for (int i = 0; i < n; i++) {
        buf_putf(&b, "%s- %s (%d lines)", i ? "\n" : "", it[i].name, count_lines(it[i].text));
        const char *what = of_handbook(it[i].name) ? strstr(it[i].text, "\nwhat: ") : NULL;
        if (what)                       /* a Handbook page says in its head what it's about */
            buf_putf(&b, ": %.*s", (int) strcspn(what + 7, "\n"), what + 7);
        else
            heads(it[i].text, &b);
    }
    items_free(it, n);
    *look_up = 1;
    return buf_take(&b);
}

/* ---- the tools ---- */
SxJson *knowledge_tools(void)
{
    return sx_json_parse(TOOLS_JSON, (size_t) -1, NULL);
}

int knowledge_is_tool(const char *name)
{
    return name && (!strcmp(name, "search_knowledge") || !strcmp(name, "read_knowledge"));
}

/* lower case: ASCII, and Latin-1's capitals (À … Þ) in UTF-8 */
static char *lower(const char *s)
{
    char *t = strdup(s);
    if (!t)
        return NULL;
    for (unsigned char *p = (unsigned char *) t; *p; p++) {
        if (*p >= 'A' && *p <= 'Z')
            *p += 32;
        else if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0x9E && p[1] != 0x97) {
            p[1] += 0x20;
            p++;
        }
    }
    return t;
}

static int word_char(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80; }

static int count_in(const char *hay, const char *needle)       /* str.count */
{
    int n = 0;
    size_t l = strlen(needle);
    for (const char *p = hay; (p = strstr(p, needle)); p += l)
        n++;
    return n;
}

typedef struct {
    int score, order, line;
    const char *name;
    char *chunk;
} Hit;

static int by_score(const void *a, const void *b)
{
    const Hit *x = a, *y = b;
    return x->score != y->score ? y->score - x->score : x->order - y->order;
}

/* the lines of a text (splitlines): pointers into a copy */
static char **split_lines(char *t, int *n)
{
    int cap = 64;
    char **l = malloc(sizeof *l * (size_t) cap);
    *n = 0;
    if (!l)
        return NULL;
    for (char *p = t; *p;) {
        char *e = strchr(p, '\n');
        if (e)
            *e = 0;
        size_t len = strlen(p);
        if (len && p[len - 1] == '\r')
            p[len - 1] = 0;
        if (*n == cap) {
            char **m = realloc(l, sizeof *l * (size_t) (cap *= 2));
            if (!m)
                break;
            l = m;
        }
        l[(*n)++] = p;
        if (!e)
            break;
        p = e + 1;
    }
    return l;
}

static char *search(const Persona *p, const char *words)
{
    char *low_words = lower(words);
    char *terms[64];
    int nt = 0;
    for (char *s = low_words; s && *s && nt < 64;) {
        while (*s && !word_char((unsigned char) *s))
            s++;
        char *e = s;
        while (*e && word_char((unsigned char) *e))
            e++;
        if (e > s && utf8_chars(s, (size_t) (e - s)) > 1)
            terms[nt++] = strndup(s, (size_t) (e - s));
        s = e;
    }
    free(low_words);
    if (!nt)
        return strdup("Give a few words to look for.");
    Item *it;
    int n = texts(p, &it), nh = 0, hc = 0, order = 0;
    Hit *hits = NULL;
    for (int f = 0; f < n; f++) {
        char *copy = strdup(it[f].text);
        int nl;
        char **lines = copy ? split_lines(copy, &nl) : NULL;
        /* Passages of 12 lines, overlapping by half. */
        for (int start = 0; lines && start < (nl > 1 ? nl : 1); start += 6) {
            Buf c = { 0 };
            for (int k = start; k < start + 12 && k < nl; k++) {
                if (k > start)
                    buf_add(&c, "\n", 1);
                buf_puts(&c, lines[k]);
            }
            char *chunk = buf_take(&c), *low = lower(chunk);
            int score = 0, all = 1;
            for (int t = 0; t < nt; t++) {
                int cnt = count_in(low, terms[t]);
                score += (cnt < 3 ? cnt : 3) + (cnt ? 2 : 0);
                all = all && cnt;
            }
            if (all)
                score += 5;
            free(low);
            if (score > 2) {
                if (nh == hc) {
                    Hit *h = realloc(hits, sizeof *h * (size_t) (hc = hc ? hc * 2 : 64));
                    if (!h) {
                        free(chunk);
                        continue;
                    }
                    hits = h;
                }
                hits[nh++] = (Hit) { score, order++, start + 1, it[f].name, chunk };
            } else
                free(chunk);
        }
        free(lines);
        free(copy);
    }
    Buf b = { 0 };
    if (!nh) {
        buf_putf(&b, "Nothing in your knowledge matches \"%s\". Try other words.", words);
    } else {
        qsort(hits, (size_t) nh, sizeof *hits, by_score);
        Buf out = { 0 };
        int got = 0;
        size_t used = 0;
        struct {
            const char *name;
            int block;
        } seen[64];
        int ns = 0;
        for (int i = 0; i < nh; i++) {
            int dup = 0;
            for (int s = 0; s < ns && !dup; s++)
                dup = seen[s].name == hits[i].name && seen[s].block == hits[i].line / 12;
            if (dup)
                continue;
            if (ns < 64)
                seen[ns++] = (typeof(seen[0])) { hits[i].name, hits[i].line / 12 };
            size_t a, z;
            strip_span(hits[i].chunk, strlen(hits[i].chunk), &a, &z);
            char *piece = NULL;
            if (asprintf(&piece, "--- %s, from line %d ---\n%.*s", hits[i].name, hits[i].line, (int) (z - a),
                         hits[i].chunk + a) < 0)
                break;
            size_t pl = utf8_chars(piece, strlen(piece));
            if (used + pl > MAX_OUTPUT || got >= 8) {
                free(piece);
                break;
            }
            if (got)
                buf_puts(&out, "\n\n");
            buf_puts(&out, piece);
            free(piece);
            used += pl;
            got++;
        }
        char *body = buf_take(&out);
        buf_putf(&b, "%d best passages for \"%s\":\n\n%s", got, words, body);
        free(body);
    }
    for (int i = 0; i < nh; i++)
        free(hits[i].chunk);
    free(hits);
    for (int t = 0; t < nt; t++)
        free(terms[t]);
    items_free(it, n);
    return buf_take(&b);
}

static const char *base_name(const char *s)
{
    const char *sl = strrchr(s, '/');
    return sl ? sl + 1 : s;
}

static char *read_file(const Persona *p, const char *file, long start_line, long max_lines)
{
    Item *it;
    int n = texts(p, &it), at = -1;
    for (int i = 0; i < n && at < 0; i++)
        if (!strcmp(it[i].name, file))
            at = i;
    for (int i = 0; i < n && at < 0; i++)
        if (!strcmp(base_name(it[i].name), base_name(file)))
            at = i;
    Buf b = { 0 };
    if (at < 0) {
        buf_putf(&b, "There is no knowledge file called %s. Yours: ", file);
        for (int i = 0; i < n; i++)
            buf_putf(&b, "%s%s", i ? ", " : "", it[i].name);
        buf_puts(&b, n ? "." : "none.");
        items_free(it, n);
        return buf_take(&b);
    }
    char *copy = strdup(it[at].text);
    int nl;
    char **lines = copy ? split_lines(copy, &nl) : NULL;
    if (!lines)
        nl = 0;
    if (nl == 1 && !*lines[0])          /* "" has no lines */
        nl = 0;
    long start = start_line > 1 ? start_line : 1;
    long count = max_lines < 1 ? 1 : max_lines > 600 ? 600 : max_lines;
    Buf part = { 0 };
    for (long k = start - 1; k < start - 1 + count && k < nl; k++) {
        if (k > start - 1)
            buf_add(&part, "\n", 1);
        buf_puts(&part, lines[k]);
    }
    char *pt = buf_take(&part);
    pt[utf8_first(pt, strlen(pt), MAX_OUTPUT)] = 0;
    long end = start - 1 + count < nl ? start - 1 + count : nl;
    buf_putf(&b, "%s: lines %ld-%ld of %d.", it[at].name, start, end, nl);
    if (end < nl)
        buf_putf(&b, " More: start_line=%ld.", end + 1);
    buf_putf(&b, "\n%s", pt);
    free(pt);
    free(lines);
    free(copy);
    items_free(it, n);
    return buf_take(&b);
}

/* a number argument: an integer, or a string with one (int() would take it), else why not */
static int as_int(SxJson *v, long fallback, long *out, char *why, size_t wn)
{
    if (!v || sx_json_is(v, SX_JSON_NULL)) {
        *out = fallback;
        return 1;
    }
    const char *s = sx_json_str(v);
    if (s) {
        char *end;
        long n = strtol(s, &end, 10);
        while (*end == ' ')
            end++;
        if (!*s || *end) {
            snprintf(why, wn, "invalid literal for int() with base 10: '%s'", s);
            return 0;
        }
        *out = n ? n : fallback;
        return 1;
    }
    long n = (long) sx_json_int(v, 0);
    *out = n ? n : fallback;             /* "or 150": 0 counts as not given */
    return 1;
}

char *knowledge_run(const Persona *p, const char *name, const char *arguments)
{
    SxJson *a = sx_json_parse(arguments && *arguments ? arguments : "{}", (size_t) -1, NULL);
    if (!a || !sx_json_is(a, SX_JSON_OBJECT)) {
        sx_json_free(a);
        return strdup("The arguments were not valid JSON. Call the tool again with proper arguments.");
    }
    char *out = NULL, why[300];
    if (!strcmp(name, "search_knowledge")) {
        SxJson *w = sx_json_get(a, "words");
        if (!w) {
            if (asprintf(&out, "Missing argument 'words' for %s.", name) < 0)
                out = NULL;
        } else {
            char num[64];
            const char *s = sx_json_str(w);
            if (!s) {
                snprintf(num, sizeof num, "%lld", (long long) sx_json_int(w, 0));
                s = num;
            }
            out = search(p, s);
        }
    } else {
        SxJson *f = sx_json_get(a, "file");
        long start, max;
        if (!f) {
            if (asprintf(&out, "Missing argument 'file' for %s.", name) < 0)
                out = NULL;
        } else if (!as_int(sx_json_get(a, "start_line"), 1, &start, why, sizeof why) ||
                   !as_int(sx_json_get(a, "max_lines"), 150, &max, why, sizeof why)) {
            if (asprintf(&out, "Wrong argument for %s: %s.", name, why) < 0)
                out = NULL;
        } else
            out = read_file(p, sx_json_str(f) ? sx_json_str(f) : "", start, max);
    }
    sx_json_free(a);
    return out ? out : strdup("");
}

char *knowledge_describe(const char *name, const char *arguments)
{
    SxJson *a = sx_json_parse(arguments && *arguments ? arguments : "{}", (size_t) -1, NULL);
    char *out = NULL;
    if (!strcmp(name, "search_knowledge")) {
        const char *w = sx_json_str(sx_json_get(a, "words"));
        if (asprintf(&out, "Searched its knowledge for \"%s\"", w ? w : "") < 0)
            out = NULL;
    } else {
        const char *f = sx_json_str(sx_json_get(a, "file"));
        long start = sx_json_int(sx_json_get(a, "start_line"), 0);
        char from[64] = "";
        if (start)
            snprintf(from, sizeof from, " from line %ld", start);
        if (asprintf(&out, "Read %s in its knowledge%s", f ? f : "", from) < 0)
            out = NULL;
    }
    sx_json_free(a);
    return out ? out : strdup("");
}
