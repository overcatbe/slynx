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
 *                   in the chat; beside it pictures/<when>.jpg.txt: how it was painted (../art/paint.c),
 *                   to make it again (changed) from the chat. The persona's look says how (look: in
 *                   persona.txt, made in slynxart: model, LoRAs, steps …); none: its lora: (the file in
 *                   <persona>/loras). "me": the persona is in it, so its face LoRAs go along (style ones
 *                   always do); on another machine they're copied there first, once (same size: left as
 *                   it is); the face fix too when the server's script has one
 *
 * A server that isn't running is started the slynxsys way (tools.c) and waited for: in the window
 * by a timer, so the window stays alive; in a job by sleeping. Everything goes through curl, as
 * the chat does; pages are fetched with a browser's name (some sites send nothing to others). */
#define _GNU_SOURCE
#include "buf.h"
#include "persona.h"
#include "aitools.h"
#include "history.h"
#include "../art/look.h"
#include "../slynxsys/aiservers.h"
#include "../slynxsys/tools.h"
#include "../slynxsys/remote.h"
#include "../slynxsys/aiwhy.h"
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

/* goes into the prompt with make_picture */
const char PICTURES_HINT[] =
    "You can make pictures with make_picture.\n"
    "Finish your answer, then call make_picture once. The image model doesn't know this chat, so write the whole image prompt: everything the user asked for and what fits into the context of this chat. Don't describe the picture in your answer.\n"
    "The description you pass to make_picture:\n"
    "- up to 300 words of English, one flowing paragraph.\n"
    "- Everything the user asked for, as the user said it.\n"
    "- If you are in the picture yourself and your instructions say how you look, copy that description word for word, in the third person, then add your expression, pose and angle as you wish, and set \"me\" to true.\n"
    "- Style: a photo unless the user asks for something else.\n"
    "- Depth in layers: what is in the foreground, the middle and the background.\n"
    "- Light with named sources and colours, and a contrast. Time of day, weather, mood.\n"
    "- No text, letters, signs or labels in the picture unless the user asks for them; then the exact words in quotes.";

SxJson *aitools_defs(int tools)
{
    if (!(tools & (TOOL_WEB | TOOL_PICTURES | AITOOLS_PAGES)))
        return NULL;
    SxJson *all = sx_json_new_array();
    if ((tools & TOOL_WEB) && aitools_can_search()) {
        SxJson *q = sx_json_new_object();
        sx_json_set(q, "query", param("string", "Search words"));
        sx_json_push(all, tool("web_search", "Web search", q, "query"));
    }
    if (tools & (TOOL_WEB | AITOOLS_PAGES)) {
        SxJson *r = sx_json_new_object();
        sx_json_set(r, "url", param("string", "Address"));
        sx_json_set(r, "part", param("integer", "Part, from 1"));
        sx_json_push(all, tool("read_web_page", "Read a page", r, "url"));
    }
    if (tools & TOOL_PICTURES) {
        SxJson *d = sx_json_new_object(), *e = sx_json_new_array(),
               *shape = param("string", "wide (default: 16:9, e.g. a title picture), square, portrait or landscape.");
        for (int i = 0; i < PAINT_SHAPES; i++)
            sx_json_push(e, sx_json_new_string(PAINT_SHAPE[i].name));
        sx_json_set(shape, "enum", e);
        sx_json_set(d, "description", param("string", "The full prompt for the image model, up to 300 words of English, "
                                                     "written as the instructions about pictures say."));
        sx_json_set(d, "shape", shape);
        sx_json_set(d, "me", param("boolean", "True when you yourself are in the picture."));
        sx_json_push(all, tool("make_picture", "Make a picture and show it to the user. Takes up to a minute or two.", d,
                                "description"));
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

/* ---- servers: slynxsys's tools ---- */
/* the helper of a kind: for pictures the look's (model), else the persona's own (its pictures-server:, dir its folder), else
 * slynxsys's Defaults, else Auto (ai_helper). The one chosen can't be had (another machine that
 * doesn't answer): one of this machine's instead, and fell says so ("studio can't be reached"); 0 none,
 * fell then says what was chosen and that there's none here */
static int find_tool(int kind, const char *dir, const char *model, Tool *out, char *fell, size_t fn)
{
    char want[160] = "";
    if (fell)
        *fell = 0;
    if (model && *model)
        snprintf(want, sizeof want, "%s", model);
    else if (kind == TOOL_KIND_PICTURES)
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

int aitools_can_search(void)
{
    static time_t at;
    static int can;
    time_t now = time(NULL);
    Tool t;
    if (at && now - at < 30)                /* asked for each message, looked at twice a minute */
        return can;
    at = now;
    can = find_tool(TOOL_KIND_SEARCH, NULL, NULL, &t, NULL, 0) || answers("http://127.0.0.1:8081");
    return can;
}

/* its server is there: the picture models share a port (another machine's tunnel too), so for those the
 * one that's wanted has to be the one that runs; anything that answers will do for the rest */
static int ready(const char *addr, const Tool *t)
{
    return t && (t->built || *t->remote) ? tool_state(t) == TOOL_RUNNING : answers(addr);
}

/* ---- one call ---- */
#define PAGE_MOST "20000000"        /* bytes of a page; less than sx_run keeps (KEEP_MAX), or its beginning is lost */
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
    char lora[300];                 /* the persona's LoRA and trigger ("" none), when it has no look */
    PaintAsk ask;                   /* a picture: how it's painted */
    PaintPut put[PAINT_LORAS];      /* its LoRAs; those that have to be put there first: at_put the next */
    int n_put, at_put;
    char note[600];
    int stopped;                    /* Stop: what comes isn't waited for */
    int guessed, www;               /* a page: its https:// isn't yours; "www." was tried */
    char asked[2000];               /* …and its address as it was asked for */
    char fell[300];                 /* a picture: the server chosen didn't answer ("studio can't be reached: ") */
    int part, ticks, wait_max;
    int later;                      /* its server couldn't start yet (another one is in the middle of a picture): asked again */
    int secs, deaths, lost, queued; /* a picture: seconds waited, how often its server ended, the machine didn't answer; queued there */
    char said[300];                 /* the status line's last text of it */
    int dgl_asked, misses;          /* a picture: the server's script was asked for; its job asked in vain */
    char job[128];                  /* …its DGL job there, "" none */
    time_t used;
    SxApp *app;
    void (*done)(char *result, const char *note, const char *picture, void *data);
    void *data;
} Call;

/* ---- a picture's server on its way ----
 * Asleep: started, then up to wait_max seconds. Ended meanwhile: started again, DEATHS times at most (one there is
 * asked every WAKE_EVERY seconds: "… runs." it lives or loads, else it had ended and starts anew). Busy with
 * another picture model: asked every BUSY_EVERY seconds, and that time doesn't count. Stopped by somebody (Stop all,
 * here or in slynxsys): it stays stopped. What can't be helped by
 * waiting is said at once. Searches: started once and waited for, as they always were. */
#define DEATHS 3
#define WAKE_EVERY 20
#define BUSY_EVERY 10
enum { S_WAIT, S_READY, S_GIVE_UP, S_WAKE };

static void (*SAY)(const char *text);

void aitools_on_say(void (*say)(const char *text)) { SAY = say; }

static void say(Call *c, const char *text)
{
    if (c->kind != K_PICTURE || !c->app || !SAY || !strcmp(c->said, text))
        return;
    snprintf(c->said, sizeof c->said, "%.*s", (int) sizeof c->said - 1, text);
    SAY(text);
}

static void one_line(char *s)
{
    for (char *p = s; *p; p++)
        if (*p == '\n')
            *p = ' ';
    sx_trim(s);
}

/* started (again): waited for; busy: asked again later; can't: why */
static int server_start(Call *c, char *why, size_t wn)
{
    static Tool all[TOOL_MAX];
    char msg[300] = "", t[400];
    int remote = *c->tool.remote != 0, ok = 1;
    if (remote || tool_state(&c->tool) < TOOL_STARTING)     /* (loading already: only waited for) */
        ok = tool_start(all, tools_load(all, TOOL_MAX), &c->tool, msg, sizeof msg);
    c->later = !ok && tool_was_busy;
    if (c->kind != K_PICTURE)
        return S_WAIT;
    one_line(msg);
    if (ok) {
        c->ticks = 0;
        say(c, c->deaths ? _("The picture server stopped, starting again …") : _("The picture server starts …"));
        return S_WAIT;
    }
    if (c->later) {
        snprintf(t, sizeof t, _("%s is busy with another picture"), c->tool.remote);
        say(c, remote ? t : msg);
        return S_WAIT;
    }
    if (remote && remote_unreachable)
        snprintf(why, wn, "No picture: %s can't be reached.", c->tool.remote);
    else
        snprintf(why, wn, "No picture: %s", *msg ? msg : "the server can't be started (slynxsys → AI → Pictures).");
    return S_GIVE_UP;
}

static int server_died(Call *c, char *why, size_t wn)
{
    if (++c->deaths < DEATHS)
        return S_WAIT;
    char path[1300], reason[300] = "";
    if (*c->tool.remote) {
        snprintf(why, wn, "No picture: the server on %s stopped while starting, %d times.", c->tool.remote, DEATHS);
        return S_GIVE_UP;
    }
    char *log = tool_log(&c->tool, path, sizeof path) ? ai_log_read(path, 0) : NULL;
    if (log)
        ai_why(log, 0, reason, sizeof reason);
    free(log);
    snprintf(why, wn, "No picture: the server stopped while starting, %d times%s%s", DEATHS, *reason ? ": " : ".", reason);
    return S_GIVE_UP;
}

/* once a second */
static int server_step(Call *c, char *why, size_t wn)
{
    c->secs++;
    if (ready(c->addr, c->have_tool ? &c->tool : NULL)) {
        say(c, "");
        return S_READY;
    }
    if (c->later)
        return c->secs % BUSY_EVERY ? S_WAIT : server_start(c, why, wn);
    if (++c->ticks > c->wait_max) {
        snprintf(why, wn, "%s", c->kind == K_PICTURE ? "No picture: the server didn't answer for 5 minutes."
                                                     : "The server didn't start (slynxsys → AI).");
        return S_GIVE_UP;
    }
    if (c->kind != K_PICTURE)
        return S_WAIT;
    char host[64], line[900];
    if (tool_gone(&c->tool) == 2 || (*c->tool.remote && remote_wake(&c->tool, host, sizeof host, line, sizeof line) == -2)) {
        snprintf(why, wn, "Stopped.");
        return S_GIVE_UP;
    }
    if (tool_gone(&c->tool))
        return server_died(c, why, wn) == S_GIVE_UP ? S_GIVE_UP : server_start(c, why, wn);
    return *c->tool.remote && c->ticks % WAKE_EVERY == 0 ? S_WAKE : S_WAIT;
}

/* what the machine there said to "start" */
static int server_woken(Call *c, int code, const char *out, char *why, size_t wn)
{
    char said[300];
    snprintf(said, sizeof said, "%s", out ? out : "");
    one_line(said);
    size_t l = strlen(said);
    if (code == 0) {
        c->lost = 0;
        if (l >= 5 && !strcmp(said + l - 5, "runs."))
            return S_WAIT;
        if (server_died(c, why, wn) == S_GIVE_UP)
            return S_GIVE_UP;
        c->ticks = 0;
        say(c, _("The picture server stopped, starting again …"));
        return S_WAIT;
    }
    if (code == 75) {                   /* busy with another one meanwhile */
        c->later = 1;
        return S_WAIT;
    }
    if (code == 255) {
        if (++c->lost < 2)              /* once is the network */
            return S_WAIT;
        snprintf(why, wn, "No picture: %s can't be reached.", c->tool.remote);
    } else {
        snprintf(why, wn, "No picture: %s couldn't start %s: %s", c->tool.remote, c->tool.title, said);
    }
    return S_GIVE_UP;
}

/* its place in the server's queue, from the job's answer: 1 is next, after the one being painted */
static void say_queue(Call *c, const char *out)
{
    SxJson *j = out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    const char *st = sx_json_str(sx_json_get(j, "status"));
    int before = st && !strcmp(st, "queued") ? (int) sx_json_int(sx_json_get(j, "queue_position"), 0) : 0;
    char t[300] = "";
    c->queued = before > 0 ? c->queued + 1 : 0;
    if (before > 0 && *c->tool.remote)
        snprintf(t, sizeof t, _("%s is painting for somebody else, %d before this one"), c->tool.remote, before);
    else if (before > 0)
        snprintf(t, sizeof t, _("The picture server is painting, %d before this one"), before);
    if (st && c->queued != 1)           /* the first second every picture is queued */
        say(c, t);
    sx_json_free(j);
}

/* a picture's request (../art/paint.c) and its line in the chat */
static void picture_request(Call *c, int way)
{
    free(c->body);
    c->body = paint_request(&c->ask, &c->tool, c->addr, c->dir, way, c->url, sizeof c->url, c->put, &c->n_put);
    if (*c->tool.remote)                /* where it's painted, when that's not the plain way */
        snprintf(c->note, sizeof c->note, "painting on %.60s: %.500s", c->tool.remote, c->ask.desc);
    else if (*c->fell)
        snprintf(c->note, sizeof c->note, "%.80spainting here: %.480s", c->fell, c->ask.desc);
    else
        snprintf(c->note, sizeof c->note, "painting: %.500s", c->ask.desc);
    c->kind = K_PICTURE;
    c->wait_max = 300;
}

/* how the persona in dir paints: its look, else its LoRA and the face fix with it; without it in the
 * picture (me 0) no face goes along. What it looks like in words the persona writes into the prompt itself (its
 * prompt has it). 1 it's a look */
static int persona_paints(const char *dir, const char *lora, int me, PaintAsk *a)
{
    int look = look_of_persona(dir, a);
    if (!look) {
        char line[320];
        paint_init(a);
        snprintf(line, sizeof line, "lora: %s", lora);
        paint_read_line(a, line);
    }
    int n = 0;
    for (int i = 0; i < a->n_loras; i++)
        if (me || a->lora[i].style)
            a->lora[n++] = a->lora[i];
    a->n_loras = n;
    if (!look)
        a->facefix = n > 0 ? PAINT_FACES_NORMAL : PAINT_FACES_OFF;
    *a->person = 0;
    return look;
}

/* the chat's line for a page: read or not, why (or what's odd about it) behind it, "" none */
static void page_note(Call *c, int read, const char *url, const char *why)
{
    char u[460], line[540];
    snprintf(u, sizeof u, "%.450s", url);
    snprintf(line, sizeof line, read ? _("Read: %s") : _("Not read: %s"), u);
    snprintf(c->note, sizeof c->note, *why ? "%s (%.50s)" : "%s", line, why);
}

/* what it needs: 1 ready to go, 0 not one of ours (result says why) */
static int prepare(Call *c, const char *name, const char *args, char *why, size_t wn)
{
    SxJson *a = sx_json_parse(args ? args : "{}", (size_t) -1, NULL);
    int ok = 0;
    if (!strcmp(name, "web_search")) {
        const char *q = sx_json_str(sx_json_get(a, "query"));
        char enc[900];
        c->have_tool = find_tool(TOOL_KIND_SEARCH, c->dir, NULL, &c->tool, NULL, 0);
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
        page_note(c, 0, u ? u : "", "");
        if (!u || !web_address(u, c->url, sizeof c->url, &c->guessed)) {
            snprintf(why, wn, "Not a web address.");
            page_note(c, 0, u ? u : "", "not a web address");
        } else if (looks_like_file(c->url)) {
            snprintf(why, wn, "That's a file (a picture or such), not a page: it can't be read.");
            page_note(c, 0, c->url, "a file, not a page");
        } else {
            snprintf(c->asked, sizeof c->asked, "%s", c->url);
            ok = 1;
        }
    } else if (!strcmp(name, "make_picture")) {
        const char *d = sx_json_str(sx_json_get(a, "description")), *sh = sx_json_str(sx_json_get(a, "shape"));
        int me = sx_json_is(sx_json_get(a, "me"), SX_JSON_BOOL) && sx_json_bool(sx_json_get(a, "me"), 0);
        char fell[300];
        int look = persona_paints(c->dir, c->lora, me, &c->ask);
        c->have_tool = find_tool(TOOL_KIND_PICTURES, c->dir, c->ask.model, &c->tool, fell, sizeof fell);
        if (!c->have_tool) {
            if (*fell)
                snprintf(why, wn, "No picture: %s.", fell);
            else
                snprintf(why, wn, "No picture: there is no picture server (slynxsys → AI → Pictures).");
        } else if (!d || !*d) {
            snprintf(why, wn, "It needs a description.");
        } else {
            snprintf(c->addr, sizeof c->addr, "%s", c->tool.address);
            snprintf(c->ask.desc, sizeof c->ask.desc, "%s", d);
            snprintf(c->fell, sizeof c->fell, "%s", fell);   /* the one chosen didn't answer: this machine's */
            remote_tool_used(&c->tool);
            if (sh && *sh)
                snprintf(c->ask.shape, sizeof c->ask.shape, "%s", sh);
            picture_request(c, look ? PAINT_DIRECT : PAINT_PLAIN);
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
        if (!sx_fits(u, "http://%s", h))
            return 0;
    } else
        return 0;
    snprintf(c->url, sizeof c->url, "%s", u);
    return 1;
}

#define NO_PAGE ": the page can't be read: "

/* a page that can't be had: why, for the model and (short) for the chat's line */
static char *no_page(Call *c, const char *why)
{
    char *r = NULL;
    page_note(c, 0, c->asked, why);
    if (asprintf(&r, "%s" NO_PAGE "%s.", c->asked, why) < 0)
        return strdup("The page couldn't be read.");
    return r;
}

int aitools_not_read(const char *result)       /* a page that was read begins with [its address */
{
    return result && *result != '[' && strstr(result, NO_PAGE) != NULL;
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
        page_note(c, 1, url, "hardly any words: it needs JavaScript");
    } else
        page_note(c, 1, url, "");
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
    if (paint_save(out, c->where, pic, pn, err, sizeof err))
        return strdup(err);
    char path[1500];                    /* how it was made, beside it: to make it again */
    snprintf(path, sizeof path, "%s/%s", c->where, pic);
    c->ask.seconds = 0;                 /* not timed here */
    paint_note_write(path, &c->ask, *c->tool.remote ? c->tool.remote : "this machine");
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
static Call *PIC;                       /* the picture for an answer, waited for or being painted */
static pid_t PIC_PID;                   /* its curl, 0: none, or a job (that one is cancelled there) */

void aitools_stop(void)
{
    if (PIC) {
        PIC->stopped = 1;
        if (PIC_PID > 0)
            kill(-PIC_PID, SIGTERM);
    }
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
    if (c == PIC)
        PIC = NULL, PIC_PID = 0;
    free(c->body);
    free(c);
}

/* its answer (taken), then it's gone. The busy mark goes first: what comes next (the voice, the chat model) may
 * need the picture server's room; and not after, when the next picture may have marked it anew */
static void call_end(Call *c, char *result, const char *picture)
{
    paint_busy(c, 0);
    c->done(result, c->note, picture, c->data);
    call_free(c);
}

/* ---- in the window ---- */
static void go(Call *c);

static void fetched(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Call *c = data;
    if (c == WEB)
        WEB_PID = 0;
    if (c == PIC)
        PIC_PID = 0;
    if (c->stopped) {
        size_t l = strlen(c->note);
        snprintf(c->note + l, sizeof c->note - l, " (stopped)");
        call_end(c, strdup("Stopped."), NULL);
        return;
    }
    if (other_address(c, code)) {
        go(c);
        return;
    }
    char pic[200];
    char *r = only_text(result_of(c, code, out, pic, sizeof pic));
    call_end(c, r, *pic ? pic : NULL);
}

static void put_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) code; (void) out;
    go(data);                           /* not there after all: the server says so */
}

/* ---- a picture the DGL way: a server slynxsys built (Z-Image, Qwen-Image) has a script (PICTURES_DGL);
 * filled in, it's a job there (the picture, then its faces), asked for every second. Without a script
 * (FLUX.2, another image server): the plain request as before ---- */
static char *dgl_body(Call *c, const char *answer, char *why, size_t wn)
{
    char *script = paint_dgl_script(answer);
    if (!script)
        return NULL;
    char *body = paint_dgl_request(&c->ask, &c->tool, script, c->addr, c->dir, c->url, sizeof c->url, c->put,
                                   &c->n_put, why, wn);
    free(script);
    return body;
}

static void dgl_poll(SxApp *app, void *data);

static void dgl_cancel(const Call *c)
{
    char url[800];
    snprintf(url, sizeof url, "%s/sdcpp/v1/jobs/%s/cancel", c->addr, c->job);
    char *argv[] = { "curl", "-s", "--max-time", "10", "-o", "/dev/null", "-X", "POST", "-d", "", url, NULL };
    sx_spawn(argv, NULL);
}

static int dgl_over(const char *out)     /* the job's answer says it's done (made, failed or cancelled) */
{
    SxJson *j = out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    const char *st = sx_json_str(sx_json_get(j, "status"));
    int r = !st ? -1 : !strcmp(st, "completed") || !strcmp(st, "failed") || !strcmp(st, "cancelled");
    sx_json_free(j);
    return r;
}

static void dgl_polled(SxApp *app, int code, const char *out, void *data)
{
    Call *c = data;
    int over = code == 0 ? dgl_over(out) : -1;
    if (over == 1) {
        fetched(app, 0, out, c);
        return;
    }
    if (over < 0 && ++c->misses > 8) {
        fetched(app, 1, NULL, c);       /* the server is gone */
        return;
    }
    if (over == 0) {
        c->misses = 0;
        say_queue(c, out);
    }
    if (time(NULL) - c->used > 20) {    /* a long one isn't an idle server */
        remote_tool_used(&c->tool);
        c->used = time(NULL);
    }
    sx_after(c->app, 1000, dgl_poll, c);
}

static void dgl_poll(SxApp *app, void *data)
{
    Call *c = data;
    if (c->stopped)
        dgl_cancel(c);
    char url[800];
    snprintf(url, sizeof url, "%s/sdcpp/v1/jobs/%s", c->addr, c->job);
    char *argv[] = { "curl", "-s", "--max-time", "20", url, NULL };
    if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, dgl_polled, c) < 0)
        fetched(app, 1, NULL, c);
}

static void dgl_posted(SxApp *app, int code, const char *out, void *data)
{
    Call *c = data;
    SxJson *j = code == 0 && out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
    const char *id = sx_json_str(sx_json_get(j, "id"));
    if (id && strlen(id) < sizeof c->job) {
        snprintf(c->job, sizeof c->job, "%s", id);
        c->used = time(NULL);
        sx_json_free(j);
        sx_after(app, 1000, dgl_poll, c);
        return;
    }
    sx_json_free(j);
    fetched(app, code, out, c);         /* why not, as the server said it */
}

static void go(Call *c);

static void dgl_script_got(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Call *c = data;
    char why[400] = "";
    char *body = code == 0 ? dgl_body(c, out, why, sizeof why) : NULL;
    if (!body && *why) {
        call_end(c, strdup(why), NULL);
        return;
    }
    if (!body) {
        go(c);                          /* no script: the plain request */
        return;
    }
    free(c->body);
    c->body = body;
    char *argv[] = { "curl", "-s", "--max-time", "60", "-H", "Content-Type: application/json", "--data-binary", "@-",
                     c->url, NULL };
    if (sx_run_async(c->app, argv, c->body, NULL, SX_RUN_QUIET, dgl_posted, c) < 0) {
        call_end(c, strdup("The tool couldn't start."), NULL);
    }
}

static void go(Call *c)
{
    while (c->at_put < c->n_put) {      /* the LoRAs to where the server takes them from */
        const PaintPut *p = &c->put[c->at_put++];
        char *argv[8];
        if (!*p->there)
            continue;
        paint_put_argv(&c->tool, p, argv);
        if (sx_run_async(c->app, argv, NULL, NULL, SX_RUN_QUIET, put_done, c) >= 0)
            return;
    }
    if (c->kind == K_PICTURE && c->body && !c->dgl_asked) {     /* its script first, if it has one */
        char url[800];
        c->dgl_asked = 1;
        snprintf(url, sizeof url, "%s/sdcpp/v1/dgl/script?name=" PICTURES_DGL, c->addr);
        char *argv[] = { "curl", "-s", "--max-time", "20", url, NULL };
        if (sx_run_async(c->app, argv, NULL, NULL, SX_RUN_QUIET, dgl_script_got, c) >= 0)
            return;
    }
    char *argv_get[] = { "curl", "-sLg", "--max-time", "25", "--max-filesize", PAGE_MOST, "-A", AGENT, "-w",
                         c->kind == K_PAGE ? PAGE_END : "", c->url, NULL };
    char *argv_post[] = { "curl", "-s", "--max-time", "1800", "-H", "Content-Type: application/json",
                          "--data-binary", "@-", c->url, NULL };
    pid_t pid = sx_run_async(c->app, c->body ? argv_post : argv_get, c->body, NULL, SX_RUN_QUIET, fetched, c);
    if (pid >= 0 && c->kind != K_PICTURE)
        WEB = c, WEB_PID = pid;
    if (pid >= 0 && c == PIC)
        PIC_PID = pid;
    if (pid < 0) {
        call_end(c, strdup("The tool couldn't start."), NULL);
    }
}

static void wait_server(SxApp *app, void *data);

static void waited(Call *c, int s, const char *why)
{
    if (s != S_GIVE_UP) {
        sx_after(c->app, 1000, wait_server, c);
        return;
    }
    call_end(c, strdup(why), NULL);
}

static void woken(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Call *c = data;
    char why[700] = "";
    waited(c, server_woken(c, code, out, why, sizeof why), why);
}

static void wait_server(SxApp *app, void *data)
{
    Call *c = data;
    if (c->stopped) {
        fetched(app, 0, NULL, c);
        return;
    }
    char why[700] = "", host[64], line[900];
    int s = server_step(c, why, sizeof why);
    if (s == S_READY) {
        go(c);
        return;
    }
    int w = s == S_WAKE ? remote_wake(&c->tool, host, sizeof host, line, sizeof line) : -1;
    if (w == 0)                         /* the tunnel is gone: from the start */
        s = server_died(c, why, sizeof why) == S_GIVE_UP ? S_GIVE_UP : server_start(c, why, sizeof why);
    if (w > 0) {
        char *argv[] = { "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", host, line, NULL };
        if (sx_run_async(app, argv, NULL, NULL, SX_RUN_QUIET, woken, c) >= 0)
            return;                     /* goes on when it has answered */
    }
    waited(c, s, why);
}

static void start_call(SxApp *app, Call *c, void (*done)(char *, const char *, const char *, void *), void *data);

int aitools_is_web(const char *name)
{
    return name && (!strcmp(name, "web_search") || !strcmp(name, "read_web_page"));
}

/* the whole addresses in a text of yours: http(s)://…, www.…, and localhost or an IP with its port or
 * page. Others ("gov.gr", which may be a file's name as well) are the model's to see */
static int url_char(char c)
{
    return isalnum((unsigned char) c) || (unsigned char) c >= 0x80 || (c && strchr("-_~/?@!$&*+,;=%.:", c));
}

int aitools_url_in(const char *url, const char *text)
{
    char full[2000], *bare;
    int guessed;
    if (!url || !text || !web_address(url, full, sizeof full, &guessed))
        return 0;
    full[strcspn(full, "#")] = 0;
    bare = strstr(full, "://");
    bare = bare ? bare + 3 : full;
    size_t l = strlen(bare);
    while (l && bare[l - 1] == '/')
        bare[--l] = 0;
    if (!l)
        return 0;
    for (const char *p = strcasestr(text, bare); p; p = strcasestr(p + 1, bare)) {
        if (strncmp(strchr(bare, '/') ? p + (strchr(bare, '/') - bare) : p, strchr(bare, '/') ? strchr(bare, '/') : p,
                    strchr(bare, '/') ? l - (size_t) (strchr(bare, '/') - bare) : 0))
            continue;                       /* capitals count after the host's name */
        if (p > text && url_char(p[-1]) && p[-1] != '/')
            continue;                       /* another host that ends like it */
        const char *e = p + l;
        while (*e == '/' && e == p + l)
            e++;
        while (*e && strchr(".,;:!?", *e))  /* the end of a sentence */
            e++;
        if (!url_char(*e))
            return 1;
    }
    return 0;
}

void aitools_page_url(const char *args, char *out, size_t n)
{
    SxJson *a = sx_json_parse(args ? args : "{}", (size_t) -1, NULL);
    const char *u = sx_json_str(sx_json_get(a, "url"));
    char full[2000];
    int guessed;
    snprintf(out, n, "%s", u && web_address(u, full, sizeof full, &guessed) ? full : "");
    sx_json_free(a);
}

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
    if (c->kind == K_PICTURE)
        PIC = c, PIC_PID = 0;
    start_call(app, c, done, data);
}

static void start_call(SxApp *app, Call *c, void (*done)(char *, const char *, const char *, void *), void *data)
{
    c->app = app;
    c->done = done;
    c->data = data;
    paint_busy(c, 1);
    if (*c->addr && !ready(c->addr, c->have_tool ? &c->tool : NULL)) {   /* its server first: started, then waited for */
        if (!c->have_tool) {
            done(strdup("The server for it isn't there (slynxsys → AI)."), c->note, NULL, data);
            call_free(c);
            return;
        }
        if (c->kind != K_PICTURE)
            WEB = c, WEB_PID = 0;
        char why[700] = "";
        waited(c, server_start(c, why, sizeof why), why);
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
    if (*c.addr && !ready(c.addr, c.have_tool ? &c.tool : NULL)) {
        if (!c.have_tool) {
            paint_busy(&c, 0);
            free(c.body);
            return strdup("The server for it isn't there.");
        }
        char no[700] = "", host[64], line[900];
        int s = server_start(&c, no, sizeof no);
        while (s != S_READY && s != S_GIVE_UP && c.secs < 2 * 3600) {
            sleep(1);
            s = server_step(&c, no, sizeof no);
            int w = s == S_WAKE ? remote_wake(&c.tool, host, sizeof host, line, sizeof line) : -1;
            if (w == 0)
                s = server_died(&c, no, sizeof no) == S_GIVE_UP ? S_GIVE_UP : server_start(&c, no, sizeof no);
            if (w > 0) {
                char *argv[] = { "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", host, line, NULL }, *said = NULL;
                int code = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &said);
                s = server_woken(&c, code, said, no, sizeof no);
                sx_run_free(said);
            }
        }
        if (s != S_READY) {
            paint_busy(&c, 0);
            free(c.body);
            return strdup(*no ? no : "The server didn't start.");
        }
    }
    for (int i = 0; i < c.n_put; i++)   /* the LoRAs to where the server takes them from */
        if (*c.put[i].there) {
            char *argv[8];
            paint_put_argv(&c.tool, &c.put[i], argv);
            sx_run(argv, NULL, NULL, SX_RUN_QUIET, NULL);
        }
    char *argv_get[] = { "curl", "-sLg", "--max-time", "25", "--max-filesize", PAGE_MOST, "-A", AGENT, "-w",
                         c.kind == K_PAGE ? PAGE_END : "", c.url, NULL };
    char *argv_post[] = { "curl", "-s", "--max-time", "1800", "-H", "Content-Type: application/json",
                          "--data-binary", "@-", c.url, NULL };
    char *out = NULL;
    int code;
    char *dgl = NULL;
    if (c.kind == K_PICTURE && c.body) {        /* the DGL way when the server has its script */
        char url[800];
        snprintf(url, sizeof url, "%s/sdcpp/v1/dgl/script?name=" PICTURES_DGL, c.addr);
        char *argv[] = { "curl", "-s", "--max-time", "20", url, NULL };
        if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0)
            dgl = dgl_body(&c, out, why, sizeof why);
        sx_run_free(out);
        out = NULL;
        if (!dgl && *why) {
            paint_busy(&c, 0);
            free(c.body);
            return strdup(why);
        }
    }
    if (dgl) {
        free(c.body);
        c.body = dgl;
        char *argv[] = { "curl", "-s", "--max-time", "60", "-H", "Content-Type: application/json", "--data-binary",
                         "@-", c.url, NULL };
        code = sx_run(argv, c.body, NULL, SX_RUN_QUIET, &out);
        SxJson *j = code == 0 && out ? sx_json_parse(out, (size_t) -1, NULL) : NULL;
        const char *id = sx_json_str(sx_json_get(j, "id"));
        if (id && strlen(id) < sizeof c.job) {
            snprintf(c.job, sizeof c.job, "%s", id);
            char url[800];
            snprintf(url, sizeof url, "%s/sdcpp/v1/jobs/%s", c.addr, c.job);
            char *poll[] = { "curl", "-s", "--max-time", "20", url, NULL };
            time_t begun = time(NULL), used = begun;
            for (;;) {                  /* every second, at most half an hour */
                sleep(1);
                sx_run_free(out);
                out = NULL;
                code = sx_run(poll, NULL, NULL, SX_RUN_QUIET, &out);
                int over = code == 0 ? dgl_over(out) : -1;
                c.misses = over < 0 ? c.misses + 1 : 0;
                if (over == 1 || c.misses > 8 || time(NULL) - begun > 1800)
                    break;
                if (time(NULL) - used > 20) {
                    remote_tool_used(&c.tool);
                    used = time(NULL);
                }
            }
            if (code == 0 && dgl_over(out) != 1)
                dgl_cancel(&c);
        }
        sx_json_free(j);
    } else
        code = sx_run(c.body ? argv_post : argv_get, c.body, NULL, SX_RUN_QUIET, &out);
    while (!dgl && other_address(&c, code)) {   /* its url is in argv_get: read anew */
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
void aitools_picture(SxApp *app, const char *dir, const char *where, const PaintAsk *ask,
                     void (*done)(char *result, const char *note, const char *picture, void *data), void *data)
{
    Call *c = calloc(1, sizeof *c);
    if (!c) {
        done(strdup("No memory."), "", NULL, data);
        return;
    }
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    snprintf(c->where, sizeof c->where, "%s", where && *where ? where : dir);
    c->ask = *ask;
    char fell[300];                     /* making it again (from the chat): the same fallback */
    c->have_tool = find_tool(TOOL_KIND_PICTURES, c->dir, c->ask.model, &c->tool, fell, sizeof fell);
    if (!c->have_tool) {
        free(c);
        char why[400];
        if (*fell)
            snprintf(why, sizeof why, "No picture: %s.", fell);
        else
            snprintf(why, sizeof why, "No picture: there is no picture server (slynxsys → AI → Pictures).");
        done(strdup(why), "", NULL, data);
        return;
    }
    snprintf(c->fell, sizeof c->fell, "%s", fell);
    snprintf(c->addr, sizeof c->addr, "%s", c->tool.address);
    picture_request(c, PAINT_PLAIN);
    start_call(app, c, done, data);
}

int aitools_picture_info(const char *dir, const char *picture, PaintAsk *ask)
{
    char path[1500];
    snprintf(path, sizeof path, "%s/%s", dir, picture);
    return paint_note_read(path, ask);
}
