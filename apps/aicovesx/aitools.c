/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The tools the model may use when a chat (or a job) has them on. The model asks for one by name
 * with its arguments (llama-server's function calling); we do it and hand back text.
 *
 *   web_search      your SearXNG (one of slynxsys's tools, searxng*), its best results: title,
 *                   address, a few words
 *   read_web_page   a page as plain text (tags, scripts and styles out), in parts of 10 000
 *                   characters, each with the links in it, so it can go on from there; pages only
 *                   (a picture or other file: it says so). An address as people write it will do
 *                   ("gov.gr", "localhost:8013"); one that doesn't open: why
 *   make_picture    your image server (slynxsys's tools pictures*, image*, sd-*: the one that runs,
 *                   else the first), saved in the persona's folder as pictures/<when>.jpg and shown
 *                   in the chat; beside it pictures/<when>.jpg.txt: its description, shape, seed and
 *                   LoRA, to make it again (changed) from the chat. "me": the persona is in it, so its
 *                   LoRA (lora: in persona.txt, the file in <persona>/loras) goes with it, through the
 *                   server's LoRA route as "<persona>/loras/<file>" (sd-server's LoRA folder is the
 *                   personas' folder); on another machine it's copied there first, once (same size:
 *                   left as it is); the face fix too when the server has one, --ad-model
 *
 * A server that isn't running is started the slynxsys way (tools.c) and waited for: in the window
 * by a timer, so the window stays alive; in a job by sleeping. Everything goes through curl, as
 * the chat does; pages are fetched with a browser's name (some sites send nothing to others). */
#define _GNU_SOURCE
#include "buf.h"
#include "persona.h"
#include "aitools.h"
#include "history.h"
#include "../slynxsys/tools.h"
#include "../slynxsys/remote.h"
#include <ctype.h>
#include <iconv.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define AGENT "Mozilla/5.0 (X11; Linux x86_64; rv:140.0) Gecko/20100101 Firefox/140.0"
#define PART 10000
#define RESULTS 8
#define LINKS 60                    /* a part's links: at most so many, so many characters in all */
#define LINKS_LEN 5000
#define TRAILER '\x1e'              /* curl's own line after a page: "<status> <type>\n<address it ended at>" */

static const struct { const char *name, *size; } SHAPES[] = {
    { "wide", "1344x768" }, { "square", "1024x1024" }, { "portrait", "832x1216" }, { "landscape", "1216x832" },
};
#define N_SHAPES ((int) (sizeof SHAPES / sizeof SHAPES[0]))

/* ---- the descriptions: short ---- */
static SxJson *param(const char *type, const char *desc)
{
    SxJson *p = sx_json_new_object();
    sx_json_set(p, "type", sx_json_new_string(type));
    sx_json_set(p, "description", sx_json_new_string(desc));
    return p;
}

static SxJson *tool(const char *name, const char *desc, SxJson *props, const char *required)
{
    SxJson *f = sx_json_new_object(), *t = sx_json_new_object(), *params = sx_json_new_object(), *req = sx_json_new_array();
    sx_json_set(f, "name", sx_json_new_string(name));
    sx_json_set(f, "description", sx_json_new_string(desc));
    sx_json_set(params, "type", sx_json_new_string("object"));
    sx_json_set(params, "properties", props);
    sx_json_push(req, sx_json_new_string(required));
    sx_json_set(params, "required", req);
    sx_json_set(f, "parameters", params);
    sx_json_set(t, "type", sx_json_new_string("function"));
    sx_json_set(t, "function", f);
    return t;
}

SxJson *aitools_defs(int tools)
{
    if (!(tools & (TOOL_WEB | TOOL_PICTURES)))
        return NULL;
    SxJson *all = sx_json_new_array();
    if (tools & TOOL_WEB) {
        SxJson *q = sx_json_new_object();
        sx_json_set(q, "query", param("string", "Search words"));
        sx_json_push(all, tool("web_search", "Web search", q, "query"));
        SxJson *r = sx_json_new_object();
        sx_json_set(r, "url", param("string", "Address"));
        sx_json_set(r, "part", param("integer", "Part, from 1"));
        sx_json_push(all, tool("read_web_page", "Read a page", r, "url"));
    }
    if (tools & TOOL_PICTURES) {
        SxJson *d = sx_json_new_object(), *shape = param("string", "Shape"), *e = sx_json_new_array();
        for (int i = 0; i < N_SHAPES; i++)
            sx_json_push(e, sx_json_new_string(SHAPES[i].name));
        sx_json_set(shape, "enum", e);
        sx_json_set(d, "description", param("string", "What it shows"));
        sx_json_set(d, "shape", shape);
        sx_json_set(d, "me", param("boolean", "You're in it"));
        sx_json_push(all, tool("make_picture", "Make a picture", d, "description"));
    }
    return all;
}

/* ---- text ---- */
static void urlencode(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *) in; *p && k + 4 < n; p++) {
        if (isalnum(*p) || strchr("-_.~", *p))
            out[k++] = (char) *p;
        else if (*p == ' ')
            out[k++] = '+';
        else
            k += (size_t) snprintf(out + k, n - k, "%%%02X", *p);
    }
    out[k] = 0;
}

/* ---- addresses ---- */
/* where the host begins, and how long it is (no port) */
static const char *host_of(const char *url, size_t *n)
{
    const char *h = strstr(url, "://");
    h = h ? h + 3 : url;
    *n = *h == '[' ? strcspn(h, "]") + 1 : strcspn(h, ":/?#");
    return h;
}

static int is_ip(const char *h, size_t n)
{
    return *h == '[' || strspn(h, "0123456789.") >= n;
}

/* an address as people write it ("gov.gr", "localhost:8013/x", "<https://…>,") as curl needs it;
 * guessed: it had no http(s):// of its own. 0: not a web address */
static int web_address(const char *in, char *out, size_t n, int *guessed)
{
    char u[1900];
    *guessed = 0;
    while (isspace((unsigned char) *in) || (*in && strchr("<\"'(", *in)))
        in++;
    snprintf(u, sizeof u, "%s", in);
    u[strcspn(u, " \t\r\n<>\"")] = 0;
    for (size_t l = strlen(u); l && strchr(".,;:!'*`", u[l - 1]); l--)
        u[l - 1] = 0;
    size_t l = strlen(u);               /* "(… https://x.org/a)": the bracket isn't its own */
    if (l && u[l - 1] == ')' && !strchr(u, '('))
        u[l - 1] = 0;
    size_t hn;
    if (!strncasecmp(u, "http://", 7) || !strncasecmp(u, "https://", 8)) {
        snprintf(out, n, "%s", u);
        host_of(out, &hn);
        return hn > 0;
    }
    const char *h = host_of(u, &hn);
    if (h != u || !hn || *u == '/' || *u == '-' || memchr(u, '@', hn))     /* file://…, a path, a mail address */
        return 0;
    if (u[hn] == ':' && !isdigit((unsigned char) u[hn + 1]))               /* mailto:…, javascript:… */
        return 0;
    /* here and the own network: plain http; everything else https (other_address tries on) */
    int dot = memchr(u, '.', hn) != NULL;
    int own = !dot || is_ip(u, hn) || (hn > 6 && !strncasecmp(u + hn - 6, ".local", 6)) ||
              (hn > 4 && !strncasecmp(u + hn - 4, ".lan", 4));
    if (!dot && *u != '[' && u[hn] != ':' && strncasecmp(u, "localhost", hn))      /* just a word */
        return 0;
    *guessed = !own;
    snprintf(out, n, "%s%s", own ? "http://" : "https://", u);
    return 1;
}

/* a link in the page at base as a whole address; 0: not one to read (mailto:, #here, …) */
static int link_address(const char *base, const char *href, char *out, size_t n)
{
    while (isspace((unsigned char) *href))
        href++;
    size_t hl = strcspn(href, "#");
    while (hl && isspace((unsigned char) href[hl - 1]))
        hl--;
    if (!hl || hl > 1500 || !strstr(base, "://"))
        return 0;
    size_t c = strcspn(href, ":/?#");
    if (href[c] == ':') {
        if (strncasecmp(href, "http://", 7) && strncasecmp(href, "https://", 8))
            return 0;
        snprintf(out, n, "%.*s", (int) hl, href);
        return 1;
    }
    size_t hn;
    const char *h = host_of(base, &hn);
    size_t origin = (size_t) (h - base) + strcspn(h, "/?#"), path = strcspn(base, "?#");
    if (!strncmp(href, "//", 2)) {
        snprintf(out, n, "%.*s%.*s", (int) (strstr(base, "://") - base + 1), base, (int) hl, href);
        return 1;
    }
    if (*href == '/') {
        snprintf(out, n, "%.*s%.*s", (int) origin, base, (int) hl, href);
        return 1;
    }
    if (*href == '?') {
        snprintf(out, n, "%.*s%.*s", (int) path, base, (int) hl, href);
        return 1;
    }
    while (path > origin && base[path - 1] != '/')      /* beside it: its folder */
        path--;
    while (hl >= 2 && href[0] == '.') {
        if (href[1] == '/')
            href += 2, hl -= 2;
        else if (hl >= 3 && href[1] == '.' && href[2] == '/') {
            href += 3, hl -= 3;
            if (path > origin + 1)
                for (path--; path > origin + 1 && base[path - 1] != '/'; path--)
                    ;
        } else
            break;
    }
    snprintf(out, n, "%.*s%s%.*s", (int) path, base, path == origin ? "/" : "", (int) hl, href);
    return 1;
}

/* ---- a page's links: where in its text, their words, their address ---- */
typedef struct {
    size_t at;
    char *words, *url;
} Link;

typedef struct {
    Link *v;
    int n, cap;
} Links;

static void links_free(Links *l)
{
    for (int i = 0; i < l->n; i++) {
        free(l->v[i].words);
        free(l->v[i].url);
    }
    free(l->v);
}

static void link_add(Links *l, const char *url, size_t at)
{
    if (l->n >= 3000)
        return;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        Link *v = realloc(l->v, (size_t) cap * sizeof *v);
        if (!v)
            return;
        l->v = v;
        l->cap = cap;
    }
    char *u = strdup(url);
    if (u)
        l->v[l->n++] = (Link) { at, NULL, u };
}

/* a coded character at p ("&#58;", "&#x3A;"): as UTF-8 into out; how long it is there, 0 none */
static size_t coded(const char *p, char out[5])
{
    if (p[0] != '&' || p[1] != '#')
        return 0;
    int hex = p[2] == 'x' || p[2] == 'X';
    const char *d = p + 2 + hex;
    if (hex ? !isxdigit((unsigned char) *d) : !isdigit((unsigned char) *d))
        return 0;
    char *end;
    unsigned long u = strtoul(d, &end, hex ? 16 : 10);
    if (*end != ';' || u < 32 || u > 0x10ffff || (u >= 0xd800 && u < 0xe000))
        return 0;
    size_t k = 0;
    if (u < 0x80)
        out[k++] = (char) u;
    else {
        if (u >= 0x10000) {
            out[k++] = (char) (0xf0 | u >> 18);
            out[k++] = (char) (0x80 | (u >> 12 & 63));
        } else if (u >= 0x800)
            out[k++] = (char) (0xe0 | u >> 12);
        if (u >= 0x800)
            out[k++] = (char) (0x80 | (u >> 6 & 63));
        else
            out[k++] = (char) (0xc0 | u >> 6);
        out[k++] = (char) (0x80 | (u & 63));
    }
    out[k] = 0;
    return (size_t) (end + 1 - p);
}

/* a tag's href (from its "<" to its ">"), its &amp; and coded characters read */
static int href_of(const char *tag, const char *end, char *out, size_t n)
{
    for (const char *p = tag; p + 5 < end; p++) {
        if (!isspace((unsigned char) p[0]) || strncasecmp(p + 1, "href", 4))
            continue;
        p += 5;
        while (p < end && isspace((unsigned char) *p))
            p++;
        if (p >= end || *p != '=')
            return 0;
        p++;
        while (p < end && isspace((unsigned char) *p))
            p++;
        char q = p < end && (*p == '"' || *p == '\'') ? *p++ : 0;
        size_t k = 0;
        while (p < end && k + 1 < n && (q ? *p != q : !isspace((unsigned char) *p))) {
            char one[5];
            size_t c = coded(p, one);
            if (c && k + strlen(one) < n) {
                k += (size_t) snprintf(out + k, n - k, "%s", one);
                p += c;
                continue;
            }
            out[k++] = *p;
            p += !strncmp(p, "&amp;", 5) ? 5 : 1;
        }
        out[k] = 0;
        return k > 0;
    }
    return 0;
}

/* a page as text: scripts, styles and tags out, a new line for blocks, entities read; its links
 * into l (base: the page's own address) */
static char *page_text(const char *html, const char *base, Links *l)
{
    Buf b = { 0 };
    buf_puts(&b, "");
    const char *p = html;
    int space = 1, open = -1;           /* open: the link whose words come now */
    while (*p) {
        if (*p == '<') {
            const char *end = strchr(p, '>');
            if (!end)
                break;
            char tag[16] = "";
            int closing = p[1] == '/';
            size_t k = 0;
            for (const char *t = p + 1 + closing; isalnum((unsigned char) *t) && k < sizeof tag - 1; t++)
                tag[k++] = (char) tolower((unsigned char) *t);
            tag[k] = 0;
            if (!closing && (!strcmp(tag, "script") || !strcmp(tag, "style") || !strcmp(tag, "noscript"))) {
                char close[24];
                snprintf(close, sizeof close, "</%s", tag);
                const char *c = strcasestr(end, close);
                p = c ? strchr(c, '>') : NULL;
                if (!p)
                    break;
                p++;
                continue;
            }
            if (!strcmp(tag, "a")) {
                if (open >= 0 && b.len > l->v[open].at) {   /* its words: from where it began to here */
                    size_t from = l->v[open].at, to = b.len;
                    if (to - from > 100)
                        for (to = from + 100; to > from && ((unsigned char) b.s[to] & 0xC0) == 0x80; to--)
                            ;
                    char *w = strndup(b.s + from, to - from);
                    for (char *c = w; c && *c; c++)
                        if (*c == '\n')
                            *c = ' ';
                    l->v[open].words = w ? sx_trim(w) : NULL;
                }
                open = -1;
                char href[1600], url[4000];
                if (!closing && href_of(p, end, href, sizeof href) && link_address(base, href, url, sizeof url)) {
                    int had = l->n;
                    link_add(l, url, b.len);
                    if (l->n > had)
                        open = had;
                }
            }
            static const char *const BLOCK[] = { "p", "br", "div", "li", "tr", "h1", "h2", "h3", "h4", "h5", "h6",
                                                 "section", "article", "header", "footer", "ul", "ol", "table" };
            for (size_t i = 0; i < sizeof BLOCK / sizeof BLOCK[0]; i++)
                if (!strcmp(tag, BLOCK[i]) && b.len && b.s[b.len - 1] != '\n') {
                    buf_puts(&b, "\n");
                    space = 1;
                }
            p = end + 1;
            continue;
        }
        if (*p == '&') {
            static const struct { const char *e, *c; } ENT[] = {
                { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&#39;", "'" },
                { "&apos;", "'" }, { "&nbsp;", " " }, { "&ndash;", "–" }, { "&mdash;", "—" }, { "&hellip;", "…" },
            };
            int done = 0;
            for (size_t i = 0; i < sizeof ENT / sizeof ENT[0] && !done; i++)
                if (!strncmp(p, ENT[i].e, strlen(ENT[i].e))) {
                    buf_puts(&b, ENT[i].c);
                    p += strlen(ENT[i].e);
                    done = 1;
                    space = 0;
                }
            char one[5];
            size_t c = done ? 0 : coded(p, one);
            if (c) {
                buf_puts(&b, one);
                p += c;
                space = 0;
                continue;
            }
            if (done)
                continue;
        }
        if (isspace((unsigned char) *p)) {
            if (!space)
                buf_puts(&b, " ");
            space = 1;
            p++;
            continue;
        }
        buf_add(&b, p, 1);
        space = 0;
        p++;
    }
    return b.s ? b.s : strdup("");
}

/* part n (from 1) of the page at url, whole characters, and the links in it (each once; the site's own
 * before those to others: an encyclopedia's hundred other languages don't push its own out) */
static char *part_of(const char *text, int n, const char *url, const Links *l)
{
    size_t len = strlen(text);
    int parts = (int) ((len + PART - 1) / PART);
    if (parts < 1)
        parts = 1;
    if (n < 1)
        n = 1;
    if (n > parts)
        n = parts;
    size_t from = (size_t) (n - 1) * PART, to = from + PART < len ? from + PART : len;
    while (from > 0 && from < len && ((unsigned char) text[from] & 0xC0) == 0x80)
        from--;
    while (to < len && ((unsigned char) text[to] & 0xC0) == 0x80)
        to++;
    Buf b = { 0 };
    char line[4200];
    snprintf(line, sizeof line, "[%.3000s, part %d of %d]\n", url, n, parts);
    buf_puts(&b, line);
    buf_add(&b, text + from, to - from);
    int shown = 0, more = 0;
    size_t used = 0, hn;
    const char *host = host_of(url, &hn);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < l->n; i++) {
            const Link *k = &l->v[i];
            if (k->at < from || (k->at >= to && n < parts) || !strcmp(k->url, url))
                continue;
            size_t kn;
            const char *kh = host_of(k->url, &kn);
            int own = kn == hn && !strncasecmp(kh, host, hn), twice = 0;
            if (own == pass)
                continue;
            for (int j = 0; j < i && !twice; j++)
                twice = l->v[j].at >= from && !strcmp(l->v[j].url, k->url);
            if (twice)
                continue;
            int has = k->words && *k->words;
            size_t need = strlen(k->url) + (has ? strlen(k->words) : 0) + 5;
            if (shown >= LINKS || used + need > LINKS_LEN) {
                more++;
                continue;
            }
            buf_puts(&b, shown ? "\n- " : "\n\nLinks:\n- ");
            if (has) {
                buf_puts(&b, k->words);
                buf_puts(&b, ": ");
            }
            buf_puts(&b, k->url);
            used += need;
            shown++;
        }
    if (more) {
        snprintf(line, sizeof line, "\n(%d more)", more);
        buf_puts(&b, line);
    }
    return b.s ? b.s : strdup("");
}

/* a page in another encoding (its header's charset, else its own <meta>) into UTF-8; what isn't
 * any: "?" (broken bytes in the request and the model's server takes none of it) */
static char *page_utf8(const char *in, const char *type)
{
    char set[40] = "", head[2049];
    snprintf(head, sizeof head, "%s", in);
    const char *c = strcasestr(type, "charset=");
    if (!c)
        c = strcasestr(head, "charset=");
    if (c) {
        c += 8;
        c += strspn(c, "\"' ");
        snprintf(set, sizeof set, "%.*s", (int) strcspn(c, "\"' ;/>\r\n"), c);
    }
    size_t il = strlen(in);
    iconv_t cd = iconv_open("UTF-8", *set ? set : "UTF-8");
    if (cd == (iconv_t) -1)
        cd = iconv_open("UTF-8", "UTF-8");
    size_t cap = il * 4 + 1, ol = cap - 1;
    char *out = malloc(cap), *o = out, *i = (char *) in;
    if (!out || cd == (iconv_t) -1) {
        free(out);
        return strdup("");
    }
    while (il)
        if (iconv(cd, &i, &il, &o, &ol) == (size_t) -1) {
            if (!il || !ol)
                break;
            *o++ = '?';
            ol--;
            i++;
            il--;
        }
    *o = 0;
    iconv_close(cd);
    return out;
}

/* what came back isn't a page (a picture, a program, …) */
static int not_text(const char *s)
{
    const unsigned char *u = (const unsigned char *) s;
    if (!memcmp(u, "\x89PNG", 4) || !memcmp(u, "GIF8", 4) || (u[0] == 0xff && u[1] == 0xd8) ||
        !memcmp(u, "RIFF", 4) || !memcmp(u, "%PDF", 4))
        return 1;
    int bad = 0, n = 0;
    for (; u[n] && n < 512; n++)
        if (u[n] < 0x09 || (u[n] > 0x0d && u[n] < 0x20))
            bad++;
    return n && bad * 10 > n;
}

static int looks_like_file(const char *url)
{
    static const char *const EXT[] = { ".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg", ".ico", ".bmp", ".avif",
                                       ".mp4", ".webm", ".mp3", ".zip", ".gz", ".pdf" };
    char path[2000];
    snprintf(path, sizeof path, "%s", url);
    path[strcspn(path, "?#")] = 0;
    size_t l = strlen(path);
    for (size_t i = 0; i < sizeof EXT / sizeof EXT[0]; i++) {
        size_t e = strlen(EXT[i]);
        if (l > e && !strcasecmp(path + l - e, EXT[i]))
            return 1;
    }
    return 0;
}

static char *search_results(const char *json)
{
    SxJson *j = sx_json_parse(json, (size_t) -1, NULL);
    SxJson *res = sx_json_get(j, "results");
    Buf b = { 0 };
    buf_puts(&b, "");
    for (int i = 0; i < (int) sx_json_len(res) && i < RESULTS; i++) {
        SxJson *r = sx_json_at(res, i);
        const char *t = sx_json_str(sx_json_get(r, "title")), *u = sx_json_str(sx_json_get(r, "url")),
                   *c = sx_json_str(sx_json_get(r, "content"));
        char line[2400];
        snprintf(line, sizeof line, "%d. %s\n%s\n%s\n\n", i + 1, t ? t : "", u ? u : "", c ? c : "");
        buf_puts(&b, line);
    }
    if (!b.len)
        buf_puts(&b, j ? "No results." : "The search didn't answer.");
    sx_json_free(j);
    return b.s;
}

/* ---- base64 (the picture comes in it) ---- */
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

/* the picture in the server's answer into the persona's pictures/; its name ("pictures/…") into
 * rel; 0 = done */
static int save_picture(const char *json, const char *dir, char *rel, size_t n, char *err, size_t en)
{
    SxJson *j = sx_json_parse(json, (size_t) -1, NULL);
    const char *b64 = sx_json_str(sx_json_get(sx_json_at(sx_json_get(j, "data"), 0), "b64_json"));
    if (!b64)
        b64 = sx_json_str(sx_json_at(sx_json_get(j, "images"), 0));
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

/* ---- servers: slynxsys's tools ---- */
/* the helper of a kind: for pictures the persona's own (its pictures-server:, dir its folder), else
 * slynxsys's Defaults, else Auto (ai_helper). The one chosen can't be had (another machine that
 * doesn't answer): one of this machine's instead, and fell says so ("studio can't be reached"); 0 none,
 * fell then says what was chosen and that there's none here */
static int find_tool(int kind, const char *dir, Tool *out, char *fell, size_t fn)
{
    char want[160] = "";
    if (fell)
        *fell = 0;
    if (kind == TOOL_KIND_PICTURES)
        persona_head(dir, "pictures-server", want, sizeof want);
    if (ai_helper(kind, want, NULL, out))
        return 1;
    char chosen[160];
    if (*want)
        snprintf(chosen, sizeof chosen, "%s", want);
    else
        ai_server_choice(kind, chosen, sizeof chosen);
    static Tool t[TOOL_MAX];
    int n = tools_load(t, TOOL_MAX);
    for (int i = 0; i < n; i++)
        if (*t[i].address && !*t[i].remote && tool_kind(t[i].id) == kind) {
            *out = t[i];
            if (fell && *chosen)
                snprintf(fell, fn, "%s can't be reached: ", *chosen == '@' ? chosen + 1 : chosen);
            return 1;
        }
    if (fell && *chosen)
        snprintf(fell, fn, "%s can't be reached, and there's none on this machine", *chosen == '@' ? chosen + 1 : chosen);
    return 0;
}

static int answers(const char *addr)
{
    char url[400];
    snprintf(url, sizeof url, "%s/", addr);
    char *argv[] = { "curl", "-s", "-o", "/dev/null", "--max-time", "2", url, NULL };
    return sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL) == 0;
}

static int start_tool(const Tool *t)
{
    static Tool all[TOOL_MAX];
    int na = tools_load(all, TOOL_MAX);
    char msg[300];
    return tool_start(all, na, t, msg, sizeof msg);
}

/* ---- one call ---- */
#define PAGE_END "\x1e%{http_code} %{content_type}\n%{url_effective}"

enum { K_SEARCH, K_PAGE, K_PICTURE };

typedef struct {
    int kind;
    char url[2000];
    char *body;                     /* a POST's body (a picture), else NULL */
    char addr[300];                 /* the server it needs ("" none) */
    Tool tool;
    int have_tool;
    char dir[1024];                 /* the persona's folder (its image server, its LoRA) */
    char where[1300];               /* the chat's folder: its pictures go there (pictures/) */
    char lora[300];                 /* a picture's LoRA and trigger ("" none) */
    char lora_here[1400];           /* its file in the persona's folder, when it goes along ("" none) */
    char lora_there[1400];          /* …its path on the machine that paints (another machine's) */
    int put;                        /* that copy was tried */
    char desc[4000], shape[24];
    long seed;
    int facefix;                    /* the face fix (the server's own route, when it has --ad-model) */
    char note[600];
    int stopped;                    /* Stop: what comes isn't waited for */
    int guessed, www;               /* a page: its https:// isn't yours; "www." was tried */
    char asked[2000];               /* …and its address as it was asked for */
    char fell[300];                 /* a picture: the server chosen didn't answer ("studio can't be reached: ") */
    int part, ticks, wait_max;
    SxApp *app;
    void (*done)(char *result, const char *note, const char *picture, void *data);
    void *data;
} Call;

static long new_seed(void)
{
    static int seeded;
    if (!seeded) {
        srandom((unsigned) time(NULL) ^ (unsigned) getpid());
        seeded = 1;
    }
    return 1 + random() % 2147483646L;
}

/* a picture's request: with a LoRA the server's own route (it's the one that takes them), else the
 * OpenAI one with the seed inside the prompt (sd-server reads it there) */
static void picture_request(Call *c)
{
    const char *size = SHAPES[0].size;
    for (int i = 0; i < N_SHAPES; i++)
        if (!strcasecmp(c->shape, SHAPES[i].name))
            size = SHAPES[i].size;
    if (c->seed <= 0)
        c->seed = new_seed();
    SxJson *b = sx_json_new_object();
    int fix = c->facefix && c->have_tool && strstr(c->tool.start, "--ad-model");
    if (*c->lora || fix) {
        char file[300], trigger[200] = "", prompt[4400];
        snprintf(file, sizeof file, "%s", c->lora);
        char *sp = strchr(file, ' ');
        if (sp) {
            *sp = 0;
            snprintf(trigger, sizeof trigger, "%s", sx_trim(sp + 1));
        }
        int w = 1344, h = 768;
        sscanf(size, "%dx%d", &w, &h);
        snprintf(prompt, sizeof prompt, "%s%s%s", trigger, *trigger ? ", " : "", c->desc);
        snprintf(c->url, sizeof c->url, "%s/sdapi/v1/txt2img", c->addr);
        sx_json_set(b, "prompt", sx_json_new_string(prompt));
        sx_json_set(b, "width", sx_json_new_int(w));
        sx_json_set(b, "height", sx_json_new_int(h));
        sx_json_set(b, "steps", sx_json_new_int(8));
        sx_json_set(b, "cfg_scale", sx_json_new_double(1.0));
        sx_json_set(b, "seed", sx_json_new_int(c->seed));
        if (*c->lora) {
            /* the persona's own: <persona>/loras/<file>, as sd-server finds it under the personas */
            const char *id = strrchr(c->dir, '/');
            char rel[700];
            snprintf(rel, sizeof rel, "%.300s/loras/%.300s", id ? id + 1 : c->dir, file);
            snprintf(c->lora_here, sizeof c->lora_here, "%.1000s/loras/%.300s", c->dir, file);
            if (*c->tool.remote) {      /* painted there: put there first (go) */
                char ld[1024];
                remote_loras_dir(c->tool.remote, ld, sizeof ld);
                const char *base = !strncmp(ld, "~/", 2) ? ld + 2 : ld;    /* ~: its home, where ssh starts */
                snprintf(c->lora_there, sizeof c->lora_there, "%.700s/%.690s", base, rel);
            }
            SxJson *l = sx_json_new_array(), *one = sx_json_new_object();
            sx_json_set(one, "path", sx_json_new_string(rel));
            sx_json_set(one, "multiplier", sx_json_new_double(1.0));
            sx_json_push(l, one);
            sx_json_set(b, "lora", l);
        }
        if (fix) {                  /* the face fix, as AIcove did */
            SxJson *fix = sx_json_new_object(), *ad = sx_json_new_object(), *args = sx_json_new_array(),
                   *scripts = sx_json_new_object();
            sx_json_set(fix, "ad_model", sx_json_new_string("face_yolov8n.safetensors"));
            sx_json_set(fix, "ad_mask_max_ratio", sx_json_new_double(0.08));
            sx_json_set(fix, "ad_denoising_strength", sx_json_new_double(0.4));
            sx_json_set(fix, "ad_inpaint_only_masked_padding", sx_json_new_int(32));
            sx_json_push(args, sx_json_new_bool(1));
            sx_json_push(args, sx_json_new_bool(0));
            sx_json_push(args, fix);
            sx_json_set(ad, "args", args);
            sx_json_set(scripts, "ADetailer", ad);
            sx_json_set(b, "alwayson_scripts", scripts);
        }
    } else {
        char prompt[4400];
        snprintf(prompt, sizeof prompt, "%s <sd_cpp_extra_args>{\"seed\": %ld}</sd_cpp_extra_args>", c->desc, c->seed);
        snprintf(c->url, sizeof c->url, "%s/v1/images/generations", c->addr);
        sx_json_set(b, "prompt", sx_json_new_string(prompt));
        sx_json_set(b, "n", sx_json_new_int(1));
        sx_json_set(b, "size", sx_json_new_string(size));
        sx_json_set(b, "output_format", sx_json_new_string("jpeg"));
        sx_json_set(b, "output_compression", sx_json_new_int(90));
    }
    free(c->body);
    c->body = sx_json_write(b, 0);
    sx_json_free(b);
    if (*c->tool.remote)                /* where it's painted, when that's not the plain way */
        snprintf(c->note, sizeof c->note, "painting on %.60s: %.500s", c->tool.remote, c->desc);
    else if (*c->fell)
        snprintf(c->note, sizeof c->note, "%.80spainting here: %.480s", c->fell, c->desc);
    else
        snprintf(c->note, sizeof c->note, "painting: %.500s", c->desc);
    c->kind = K_PICTURE;
    c->wait_max = 300;
}

/* what it needs: 1 ready to go, 0 not one of ours (result says why) */
static int prepare(Call *c, const char *name, const char *args, char *why, size_t wn)
{
    SxJson *a = sx_json_parse(args ? args : "{}", (size_t) -1, NULL);
    int ok = 0;
    if (!strcmp(name, "web_search")) {
        const char *q = sx_json_str(sx_json_get(a, "query"));
        char enc[900];
        c->have_tool = find_tool(TOOL_KIND_SEARCH, c->dir, &c->tool, NULL, 0);
        if (c->have_tool)
            remote_tool_used(&c->tool);   /* its idle stop */
        snprintf(c->addr, sizeof c->addr, "%s", c->have_tool ? c->tool.address : "http://127.0.0.1:8081");
        urlencode(q ? q : "", enc, sizeof enc);
        snprintf(c->url, sizeof c->url, "%s/search?q=%s&format=json", c->addr, enc);
        snprintf(c->note, sizeof c->note, "searching: %s", q ? q : "");
        c->kind = K_SEARCH;
        c->wait_max = 60;
        ok = 1;
    } else if (!strcmp(name, "read_web_page")) {
        const char *u = sx_json_str(sx_json_get(a, "url"));
        c->part = (int) sx_json_int(sx_json_get(a, "part"), 1);
        c->kind = K_PAGE;
        snprintf(c->note, sizeof c->note, "reading: %s", u ? u : "");
        if (!u || !web_address(u, c->url, sizeof c->url, &c->guessed)) {
            snprintf(why, wn, "Not a web address.");
            snprintf(c->note, sizeof c->note, "reading: %.500s (not a web address)", u ? u : "");
        } else if (looks_like_file(c->url)) {
            snprintf(why, wn, "That's a file (a picture or such), not a page: it can't be read.");
            snprintf(c->note, sizeof c->note, "reading: %.500s (a file, not a page)", c->url);
        } else {
            snprintf(c->asked, sizeof c->asked, "%s", c->url);
            ok = 1;
        }
    } else if (!strcmp(name, "make_picture")) {
        const char *d = sx_json_str(sx_json_get(a, "description")), *sh = sx_json_str(sx_json_get(a, "shape"));
        int me = sx_json_is(sx_json_get(a, "me"), SX_JSON_BOOL) && sx_json_bool(sx_json_get(a, "me"), 0);
        char fell[300];
        c->have_tool = find_tool(TOOL_KIND_PICTURES, c->dir, &c->tool, fell, sizeof fell);
        if (!c->have_tool) {
            if (*fell)
                snprintf(why, wn, "No picture: %s.", fell);
            else
                snprintf(why, wn, "There's no image server (slynxsys → AI → Pictures).");
        } else if (!d || !*d) {
            snprintf(why, wn, "It needs a description.");
        } else {
            snprintf(c->addr, sizeof c->addr, "%s", c->tool.address);
            snprintf(c->desc, sizeof c->desc, "%s", d);
            snprintf(c->fell, sizeof c->fell, "%s", fell);   /* the one chosen didn't answer: this machine's */
            remote_tool_used(&c->tool);
            snprintf(c->shape, sizeof c->shape, "%s", sh && *sh ? sh : SHAPES[0].name);
            if (!me)                /* its face only when it's in the picture */
                *c->lora = 0;
            c->facefix = *c->lora != 0;
            picture_request(c);
            ok = 1;
        }
    } else {
        snprintf(why, wn, "No tool %s here.", name);
    }
    sx_json_free(a);
    return ok;
}

/* a page that didn't open: another way to write its address, when there's one ("gov.gr" has only a
 * "www."; a site without https). 1: url is it now, go again */
static int other_address(Call *c, int code)
{
    if (c->kind != K_PAGE)
        return 0;
    size_t hn;
    const char *h = host_of(c->url, &hn);
    char u[2000];
    if (code == 6 && !c->www && memchr(h, '.', hn) && !is_ip(h, hn) && strncasecmp(h, "www.", 4)) {
        c->www = 1;
        if ((size_t) snprintf(u, sizeof u, "%.*swww.%s", (int) (h - c->url), c->url, h) >= sizeof u)
            return 0;
    } else if ((code == 7 || code == 35) && c->guessed) {
        c->guessed = 0;
        snprintf(u, sizeof u, "http://%s", h);
    } else
        return 0;
    snprintf(c->url, sizeof c->url, "%s", u);
    return 1;
}

/* a page that can't be had: why, for the model and (short) for the chat's line */
static char *no_page(Call *c, const char *why)
{
    char *r = NULL;
    snprintf(c->note, sizeof c->note, "reading: %.450s (%s)", c->asked, why);
    if (asprintf(&r, "%s: the page can't be read: %s.", c->asked, why) < 0)
        return strdup("The page couldn't be read.");
    return r;
}

static char *page_result(Call *c, int code, const char *out)
{
    static const struct { int code; const char *why; } CURL[] = {
        { 6, "no such address" }, { 7, "nothing answers there" }, { 28, "no answer in time" },
        { 35, "no safe connection" }, { 60, "its certificate isn't valid" }, { 63, "too big" },
        { 47, "it sends in circles" }, { 52, "an empty answer" },
    };
    char why[100];
    if (code != 0) {
        snprintf(why, sizeof why, "curl error %d", code);
        for (size_t i = 0; i < sizeof CURL / sizeof CURL[0]; i++)
            if (CURL[i].code == code)
                snprintf(why, sizeof why, "%s", CURL[i].why);
        return no_page(c, why);
    }
    if (!out)
        return no_page(c, "an empty answer");
    /* curl's own line at the end: the site's answer, its type, the address after redirects (none: a
     * file, cut at its first zero byte) */
    const char *t = strrchr(out, TRAILER);
    int status = 0;
    char type[200] = "", url[2000];
    snprintf(url, sizeof url, "%s", c->url);
    if (t) {
        status = atoi(t + 1);
        const char *sp = strchr(t, ' '), *nl = strchr(t, '\n');
        if (sp && nl && sp < nl)
            snprintf(type, sizeof type, "%.*s", (int) (nl - sp - 1), sp + 1);
        if (nl && !strncasecmp(nl + 1, "http", 4))
            snprintf(url, sizeof url, "%s", nl + 1);
    }
    if (status >= 400) {
        snprintf(why, sizeof why, "%d, %s", status,
                 status == 404 || status == 410 ? "no such page" : status == 401 || status == 403 ? "not allowed"
                 : status == 429 ? "asked too often" : status >= 500 ? "the site has a problem" : "refused");
        return no_page(c, why);
    }
    char *body = strndup(out, t ? (size_t) (t - out) : strlen(out));
    if (!body || !*body) {
        free(body);
        return no_page(c, "an empty answer");
    }
    if (strlen(body) >= 4 && not_text(body)) {
        free(body);
        return no_page(c, "a file (a picture or such), not a page");
    }
    Links l = { 0 };
    char *html = page_utf8(body, type), *text = page_text(html, url, &l), *r = part_of(text, c->part, url, &l);
    if (strlen(text) < 300 && l.n < 3 && strlen(html) > 5000 && strcasestr(html, "<script")) {
        char *more = NULL;              /* a site that builds itself in the browser: hardly a word here */
        if (asprintf(&more, "%s\n[Hardly any words: the page needs JavaScript, which isn't run here.]", r) >= 0) {
            free(r);
            r = more;
        }
        snprintf(c->note, sizeof c->note, "reading: %.450s (hardly any words: it needs JavaScript)", url);
    } else
        snprintf(c->note, sizeof c->note, "reading: %.500s", url);
    links_free(&l);
    free(text);
    free(html);
    free(body);
    return r;
}

/* only text goes on to the model: what isn't a character (broken bytes, a code Unicode hasn't got) is "?",
 * a control character a space; its server refuses the whole message otherwise */
static char *only_text(char *s)
{
    for (unsigned char *p = (unsigned char *) s; p && *p;) {
        int n = *p < 0x80 ? 1 : *p >= 0xC2 && *p < 0xE0 ? 2 : *p >= 0xE0 && *p < 0xF0 ? 3 : *p >= 0xF0 && *p < 0xF5 ? 4 : 0;
        for (int i = 1; i < n; i++)
            if ((p[i] & 0xC0) != 0x80)
                n = 0;
        if ((*p == 0xE0 && n && p[1] < 0xA0) || (*p == 0xED && n && p[1] > 0x9F) ||      /* too long, half a pair */
            (*p == 0xF0 && n && p[1] < 0x90) || (*p == 0xF4 && n && p[1] > 0x8F))        /* too long, past the end */
            n = 0;
        if (!n)
            *p = '?';
        else if ((*p < 0x20 && *p != '\n' && *p != '\t') || *p == 0x7F)
            *p = ' ';
        p += n ? n : 1;
    }
    return s;
}

/* what came back, as the model gets it; a picture's name into pic */
static char *result_of(Call *c, int code, const char *out, char *pic, size_t pn)
{
    *pic = 0;
    if (c->kind == K_SEARCH)
        return code == 0 && out ? search_results(out) : strdup("The search didn't answer.");
    if (c->kind == K_PAGE)
        return page_result(c, code, out);
    char err[400];
    if (code != 0 || !out)
        return strdup("The image server didn't answer.");
    if (save_picture(out, c->where, pic, pn, err, sizeof err))
        return strdup(err);
    char side[1500], text[4600];        /* how it was made, beside it: to make it again */
    snprintf(side, sizeof side, "%s/%s.txt", c->where, pic);
    snprintf(text, sizeof text, "shape: %s\nseed: %ld\nlora: %s\nfacefix: %s\nmade on: %s\n\n%s\n", c->shape, c->seed,
             c->lora, c->facefix ? "on" : "off", *c->tool.remote ? c->tool.remote : "this machine", c->desc);
    text_write(side, text);
    remote_tool_used(&c->tool);         /* its idle stop counts from the end of the picture */
    return strdup("Done: the picture is shown in the chat.");
}

/* a picture being made: its server busy from the ask (also while it loads) to the answer, never
 * stopped to make room meanwhile (tools.c tool_busy) */
static void paint_busy(const Call *c, int on)
{
    if (c->kind == K_PICTURE && c->have_tool)
        tool_busy(&c->tool, on);
}

/* the search or page under way in the window, for Stop: its call, its curl (0: its server is waited for) */
static Call *WEB;
static pid_t WEB_PID;

void aitools_stop(void)
{
    if (!WEB)
        return;
    WEB->stopped = 1;
    if (WEB_PID > 0)
        kill(-WEB_PID, SIGTERM);
}

static void call_free(Call *c)
{
    if (c == WEB)
        WEB = NULL, WEB_PID = 0;
    paint_busy(c, 0);
    free(c->body);
    free(c);
}

/* ---- in the window ---- */
static void go(Call *c);

static void fetched(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Call *c = data;
    if (c == WEB)
        WEB_PID = 0;
    if (c->stopped) {
        size_t l = strlen(c->note);
        snprintf(c->note + l, sizeof c->note - l, " (stopped)");
        c->done(strdup("Stopped."), c->note, NULL, c->data);
        call_free(c);
        return;
    }
    if (other_address(c, code)) {
        go(c);
        return;
    }
    char pic[200];
    char *r = only_text(result_of(c, code, out, pic, sizeof pic));
    c->done(r, c->note, *pic ? pic : NULL, c->data);
    call_free(c);
}

static void put_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) code; (void) out;
    go(data);                           /* not there after all: the server says so */
}

static void go(Call *c)
{
    if (*c->lora_there && !c->put) {    /* the persona's LoRA onto the machine that paints */
        c->put = 1;
        char *argv[8];
        remote_put_argv(c->tool.remote, c->lora_here, c->lora_there, argv);
        if (sx_run_async(c->app, argv, NULL, NULL, SX_RUN_QUIET, put_done, c) >= 0)
            return;
    }
    char *argv_get[] = { "curl", "-sLg", "--max-time", "25", "--max-filesize", "3000000", "-A", AGENT, "-w",
                         c->kind == K_PAGE ? PAGE_END : "", c->url, NULL };
    char *argv_post[] = { "curl", "-s", "--max-time", "1800", "-H", "Content-Type: application/json",
                          "--data-binary", "@-", c->url, NULL };
    pid_t pid = sx_run_async(c->app, c->body ? argv_post : argv_get, c->body, NULL, SX_RUN_QUIET, fetched, c);
    if (pid >= 0 && c->kind != K_PICTURE)
        WEB = c, WEB_PID = pid;
    if (pid < 0) {
        c->done(strdup("The tool couldn't start."), c->note, NULL, c->data);
        call_free(c);
    }
}

static void wait_server(SxApp *app, void *data)
{
    (void) app;
    Call *c = data;
    if (c->stopped) {
        fetched(app, 0, NULL, c);
        return;
    }
    if (answers(c->addr)) {
        go(c);
        return;
    }
    if (++c->ticks > c->wait_max) {
        c->done(strdup("The server didn't start (slynxsys → AI)."), c->note, NULL, c->data);
        call_free(c);
        return;
    }
    sx_after(c->app, 1000, wait_server, c);
}

static void start_call(SxApp *app, Call *c, void (*done)(char *, const char *, const char *, void *), void *data);

int aitools_is_web(const char *name)
{
    return name && (!strcmp(name, "web_search") || !strcmp(name, "read_web_page"));
}

/* the whole addresses in a text of yours: http(s)://…, www.…, and localhost or an IP with its port or
 * page. Others ("gov.gr", which may be a file's name as well) are the model's to see */
int aitools_links(const char *text, char (*out)[2000], int max)
{
    int n = 0;
    for (const char *p = text; *p && n < max;) {
        p += strspn(p, " \t\r\n<>\"'()[]");
        size_t w = strcspn(p, " \t\r\n<>\"");
        const char *at = NULL;          /* also inside a word: [words](https://…) */
        for (size_t i = 0; i < w && !at; i++)
            if (!strncasecmp(p + i, "http://", 7) || !strncasecmp(p + i, "https://", 8))
                at = p + i;
        if (!at && w) {
            size_t hn;
            const char *h = host_of(p, &hn);
            int more = h == p && hn < w && ((p[hn] == ':' && isdigit((unsigned char) p[hn + 1])) || p[hn] == '/');
            if (h == p && ((!strncasecmp(p, "www.", 4) && hn > 5) ||
                           (more && ((hn == 9 && !strncasecmp(p, "localhost", 9)) ||
                                     (hn >= 7 && hn <= w && is_ip(p, hn))))))
                at = p;
        }
        if (at) {
            char one[1900];
            int guessed, twice = 0;
            size_t l = w - (size_t) (at - p);
            snprintf(one, sizeof one, "%.*s", (int) (l < sizeof one ? l : sizeof one - 1), at);
            if (web_address(one, out[n], sizeof out[n], &guessed)) {
                for (int i = 0; i < n; i++)
                    twice |= !strcmp(out[i], out[n]);
                n += !twice;
            }
        }
        p += w;
    }
    return n;
}

void aitools_run(SxApp *app, const char *dir, const char *where, const char *lora, const char *name, const char *args,
                 void (*done)(char *result, const char *note, const char *picture, void *data), void *data)
{
    Call *c = calloc(1, sizeof *c);
    char why[400] = "";
    if (!c) {
        done(strdup("No memory."), "", NULL, data);
        return;
    }
    snprintf(c->dir, sizeof c->dir, "%s", dir ? dir : "");
    snprintf(c->where, sizeof c->where, "%s", where && *where ? where : dir ? dir : "");
    snprintf(c->lora, sizeof c->lora, "%s", lora ? lora : "");
    if (!prepare(c, name, args, why, sizeof why)) {
        done(strdup(why), c->note, NULL, data);
        call_free(c);
        return;
    }
    start_call(app, c, done, data);
}

static void start_call(SxApp *app, Call *c, void (*done)(char *, const char *, const char *, void *), void *data)
{
    c->app = app;
    c->done = done;
    c->data = data;
    paint_busy(c, 1);
    if (*c->addr && !answers(c->addr)) {   /* its server first: started, then waited for */
        if (!c->have_tool) {
            done(strdup("The server for it isn't there (slynxsys → AI)."), c->note, NULL, data);
            call_free(c);
            return;
        }
        start_tool(&c->tool);
        if (c->kind != K_PICTURE)
            WEB = c, WEB_PID = 0;
        sx_after(app, 1000, wait_server, c);
        return;
    }
    go(c);
}

/* ---- in a job: the same, waiting ---- */
char *aitools_run_now(const char *dir, const char *where, const char *lora, const char *name, const char *args,
                      char *picture, size_t pn)
{
    Call c = { 0 };
    char why[400] = "";
    *picture = 0;
    snprintf(c.dir, sizeof c.dir, "%s", dir ? dir : "");
    snprintf(c.where, sizeof c.where, "%s", where && *where ? where : dir ? dir : "");
    snprintf(c.lora, sizeof c.lora, "%s", lora ? lora : "");
    if (!prepare(&c, name, args, why, sizeof why))
        return strdup(why);
    paint_busy(&c, 1);
    if (*c.addr && !answers(c.addr)) {
        if (!c.have_tool) {
            paint_busy(&c, 0);
            free(c.body);
            return strdup("The server for it isn't there.");
        }
        start_tool(&c.tool);
        int up = 0;
        for (int i = 0; i < c.wait_max && !up; i++) {
            sleep(1);
            up = answers(c.addr);
        }
        if (!up) {
            paint_busy(&c, 0);
            free(c.body);
            return strdup("The server didn't start.");
        }
    }
    if (*c.lora_there) {                /* the persona's LoRA onto the machine that paints */
        char *argv[8];
        remote_put_argv(c.tool.remote, c.lora_here, c.lora_there, argv);
        sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
    }
    char *argv_get[] = { "curl", "-sLg", "--max-time", "25", "--max-filesize", "3000000", "-A", AGENT, "-w",
                         c.kind == K_PAGE ? PAGE_END : "", c.url, NULL };
    char *argv_post[] = { "curl", "-s", "--max-time", "1800", "-H", "Content-Type: application/json",
                          "--data-binary", "@-", c.url, NULL };
    char *out = NULL;
    int code = sx_run(c.body ? argv_post : argv_get, c.body, NULL, SX_RUN_QUIET, &out);
    while (other_address(&c, code)) {   /* its url is in argv_get: read anew */
        sx_run_free(out);
        out = NULL;
        code = sx_run(argv_get, NULL, NULL, SX_RUN_QUIET, &out);
    }
    char *r = only_text(result_of(&c, code, out, picture, pn));
    sx_run_free(out);
    paint_busy(&c, 0);
    free(c.body);
    return r;
}

/* ---- a picture again, its settings changed (the picture window) ---- */
void aitools_picture(SxApp *app, const char *dir, const char *where, const char *desc, const char *shape, long seed,
                     const char *lora,
                     int facefix, void (*done)(char *result, const char *note, const char *picture, void *data),
                     void *data)
{
    Call *c = calloc(1, sizeof *c);
    if (!c) {
        done(strdup("No memory."), "", NULL, data);
        return;
    }
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    snprintf(c->where, sizeof c->where, "%s", where && *where ? where : dir);
    char fell[300];                     /* making it again (from the chat): the same fallback */
    c->have_tool = find_tool(TOOL_KIND_PICTURES, c->dir, &c->tool, fell, sizeof fell);
    if (!c->have_tool) {
        free(c);
        char why[400];
        if (*fell)
            snprintf(why, sizeof why, "No picture: %s.", fell);
        else
            snprintf(why, sizeof why, "There's no image server (slynxsys → AI → Pictures).");
        done(strdup(why), "", NULL, data);
        return;
    }
    snprintf(c->fell, sizeof c->fell, "%s", fell);
    snprintf(c->addr, sizeof c->addr, "%s", c->tool.address);
    snprintf(c->desc, sizeof c->desc, "%s", desc);
    snprintf(c->shape, sizeof c->shape, "%s", shape && *shape ? shape : SHAPES[0].name);
    snprintf(c->lora, sizeof c->lora, "%s", lora ? lora : "");
    c->seed = seed;
    c->facefix = facefix;
    picture_request(c);
    start_call(app, c, done, data);
}

int aitools_picture_info(const char *dir, const char *picture, char *desc, size_t dn, char *shape, size_t sn,
                         long *seed, char *lora, size_t ln)
{
    char path[1500];
    snprintf(path, sizeof path, "%s/%s.txt", dir, picture);
    FILE *f = fopen(path, "re");
    *desc = *shape = *lora = 0;
    *seed = 0;
    if (!f)
        return 0;
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!*line)
            break;
        if (!strncmp(line, "shape:", 6))
            snprintf(shape, sn, "%s", sx_trim(line + 6));
        else if (!strncmp(line, "seed:", 5))
            *seed = atol(line + 5);
        else if (!strncmp(line, "lora:", 5))
            snprintf(lora, ln, "%s", sx_trim(line + 5));
    }
    size_t k = fread(desc, 1, dn - 1, f);
    desc[k] = 0;
    sx_trim(desc);
    fclose(f);
    return 1;
}
