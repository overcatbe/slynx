/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* How far in each line of a text belongs, by its brackets (slynxedit: Indentation ▸ Indent). It only says
 * columns: the spaces at a line's start are all that can change, whatever goes wrong in here.
 *
 *   read          its own small reader, stricter than the colours': strings (over several lines too:
 *                 JavaScript's `…`, PHP's, Rust's, Go's, C++'s raw ones, PHP's <<<), comments, regular
 *                 expressions, so a bracket in one doesn't count
 *   a block       { [ or ( with nothing after it on its line: what's in it goes one step further in than
 *                 the line it began on; a line that begins with the closing one goes back to that line
 *   aligned       a bracket with something after it: the lines in it keep their distance to its line
 *   a statement   over several lines without a bracket: the further ones keep their distance too (one
 *                 of whole steps gets the new step); after if (…), for (…), while (…), else, do: one step
 *   switch        case where it is: at the switch or one step in, by the first one
 *   lines of a comment move with its first; the lines of a string, #define … \ and labels at the left stay
 *
 * Lines before "from" are read too, but where they are is where they stay: the selection fits in.
 * A bracket without its partner: nothing is said but the line (IND_BRACKETS). */
#include "indent.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CHAIN 12
typedef struct { int was, now; } Pos;           /* a line's column: in the text, and where it goes */
typedef struct {
    char open;                      /* the bracket; 0: the text itself */
    int line;
    Pos ref;                        /* the line its statement began on: the closing one goes there */
    int block;                      /* nothing after it on its line */
    int col, delta;                 /* the bracket's column, and how far its line moved (aligned) */
    int base;                       /* a statement in it begins here */
    int commas;                     /* a comma ends a line's item (a list, an object) */
    int is_switch, case_in, case_was;   /* case_in: -1 not seen yet, else how far in (columns) */
    int loose;                      /* extern "C" {, namespace …: its first line says if it's a step in */
    int is_ctl;                     /* the ( of an if (…): what follows it is one step in */
    /* the lines so far of the statement in it */
    Pos chain[CHAIN];
    int n_chain, ended;             /* ended: the next line is a new statement */
    int head;                       /* the statement is an if, for … without ( ) (Go, Rust): its { goes by its first line */
    int ns;                         /* the statement is a namespace or extern: its { is loose */
    int ctl, wait_paren, sw;        /* ctl: the next line belongs to an if … without { */
    int ctl_l, ctl_i;               /* where its (…) ended */
} Ent;

enum { M_CODE, M_COMMENT, M_STRING, M_RAW, M_HEREDOC };
typedef struct {
    int mode, depth;                /* depth: Rust's comments in comments */
    char quote;
    char end[72];                   /* what ends an M_RAW or M_HEREDOC */
    int tmpl[16], n_tmpl;           /* JavaScript: in `… ${ here }: how many { are open in each */
    int php;                        /* PHP: between <?php and ?> */
} Rd;

static int col_of(const char *s, int n, int tab)
{
    int col = 0;
    for (int i = 0; i < n; i++)
        col = s[i] == '\t' ? (col / tab + 1) * tab : ((unsigned char) s[i] & 0xc0) != 0x80 ? col + 1 : col;
    return col;
}

static int first_of(const char *s, int n)
{
    int k = 0;
    while (k < n && (s[k] == ' ' || s[k] == '\t'))
        k++;
    return k;
}

static int id_ch(int ch)
{
    return isalnum((unsigned char) ch) || ch == '_' || ch == '$' || (unsigned char) ch >= 0x80;
}

/* the word at s (n bytes left) is one of these ("if for while") */
static int word_is(const char *s, int n, const char *words)
{
    int k = 0;
    while (k < n && id_ch(s[k]))
        k++;
    if (!k)
        return 0;
    for (const char *p = words; *p;) {
        int w = (int) strcspn(p, " ");
        if (w == k && !strncmp(p, s, (size_t) k))
            return 1;
        p += w;
        p += *p == ' ';
    }
    return 0;
}

/* the word that ends at i (not in it) is one of these */
static int word_before(const char *s, int i, const char *words)
{
    while (i > 0 && (s[i - 1] == ' ' || s[i - 1] == '\t'))
        i--;
    int e = i;
    while (i > 0 && id_ch(s[i - 1]))
        i--;
    return i < e && word_is(s + i, e - i, words);
}

/* s[from … to) has the word in it, and no ( */
static int has_word(const char *s, int from, int to, const char *word)
{
    int hit = 0;
    for (int i = from; i < to; i++) {
        if (s[i] == '(')
            return 0;
        if ((i == 0 || !id_ch(s[i - 1])) && word_is(s + i, to - i, word))
            hit = 1;
    }
    return hit;
}

static int find(const char *s, int i, int n, const char *what)
{
    int k = (int) strlen(what);
    for (; i + k <= n; i++)
        if (!memcmp(s + i, what, (size_t) k))
            return i;
    return -1;
}

/* the next piece of code on line s from i: its place, or n: none left (r: what is still open then).
 * Strings, comments and regular expressions are stepped over; *str is set when one was passed that
 * counts as text (a string), *com to where a comment began */
static int next_code(Rd *r, int kind, const char *s, int n, int i, int last, int *str, int *com, int *html)
{
    while (i < n || (r->mode == M_HEREDOC && n == 0)) {
        if (r->mode == M_COMMENT) {
            if (kind == IND_RUST && i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
                r->depth++;
                i += 2;
            } else if (i + 1 < n && s[i] == '*' && s[i + 1] == '/') {
                i += 2;
                if (--r->depth <= 0)
                    r->mode = M_CODE;
            } else {
                i++;
            }
            continue;
        }
        if (r->mode == M_RAW) {
            int e = find(s, i, n, r->end);
            if (e < 0)
                return n;
            i = e + (int) strlen(r->end);
            r->mode = M_CODE;
            last = '"';
            *str = i;
            continue;
        }
        if (r->mode == M_HEREDOC) {             /* its end: the word alone, further in or not */
            int k = first_of(s, n), w = (int) strlen(r->end);
            if (i == 0 && n - k >= w && !memcmp(s + k, r->end, (size_t) w) && (k + w == n || !id_ch(s[k + w]))) {
                i = k + w;
                r->mode = M_CODE;
                last = '"';
                *str = i;
                continue;
            }
            return n;
        }
        if (r->mode == M_STRING) {
            while (i < n && s[i] != r->quote) {
                if (s[i] == '\\') {
                    i += 2;
                    continue;
                }
                if (r->quote == '`' && kind == IND_JS && s[i] == '$' && i + 1 < n && s[i + 1] == '{' &&
                    r->n_tmpl < 16) {
                    r->tmpl[r->n_tmpl++] = 0;   /* code again, until its } */
                    r->mode = M_CODE;
                    i += 2;
                    break;
                }
                i++;
            }
            if (r->mode == M_CODE) {
                last = '(';
                continue;
            }
            if (i >= n)
                return n;
            i++;
            r->mode = M_CODE;
            last = '"';
            *str = i;
            continue;
        }
        char ch = s[i], nx = i + 1 < n ? s[i + 1] : 0;
        if (kind == IND_PHP && !r->php) {
            int e = find(s, i, n, "<?"), k = i;
            while (k < (e < 0 ? n : e) && isspace((unsigned char) s[k]))
                k++;
            if (k < (e < 0 ? n : e))
                *html = 1;                      /* HTML around it: its tags aren't read here */
            if (e < 0)
                return n;
            r->php = 1;
            i = e + 2;
            if (i + 3 <= n && !strncasecmp(s + i, "php", 3))
                i += 3;
            else if (i < n && s[i] == '=')
                *html = 1;
            last = ';';
            *str = -1;                          /* a line of its own: nothing goes on after it */
            continue;
        }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\f') {
            i++;
            continue;
        }
        if (kind == IND_PHP && ch == '?' && nx == '>') {
            r->php = 0;
            i += 2;
            continue;
        }
        if (ch == '/' && nx == '*') {
            r->mode = M_COMMENT, r->depth = 1;
            *com = i;
            i += 2;
            continue;
        }
        if ((ch == '/' && nx == '/' && kind != IND_CSS) || (ch == '#' && kind == IND_PHP && nx != '[')) {
            *com = i;
            int e = kind == IND_PHP ? find(s, i, n, "?>") : -1;
            if (e < 0)
                return n;
            i = e;
            continue;
        }
        if (kind == IND_C && ch == '"' && i > 0 && s[i - 1] == 'R') {   /* R"x( … )x" */
            int e = i + 1;
            while (e < n && s[e] != '(' && e - i < 20)
                e++;
            if (e < n && s[e] == '(') {
                r->end[0] = ')';
                memcpy(r->end + 1, s + i + 1, (size_t) (e - i - 1));
                r->end[e - i] = '"', r->end[e - i + 1] = 0;
                r->mode = M_RAW;
                i = e + 1;
                continue;
            }
        }
        if (kind == IND_RUST && ch == 'r' && (nx == '"' || nx == '#') &&
            (i == 0 || !id_ch(s[i - 1]) || (s[i - 1] == 'b' && (i == 1 || !id_ch(s[i - 2]))))) {
            int e = i + 1, h = 0;
            while (e < n && s[e] == '#' && h < 60)
                e++, h++;
            if (e < n && s[e] == '"') {
                r->end[0] = '"';
                memset(r->end + 1, '#', (size_t) h);
                r->end[h + 1] = 0;
                r->mode = M_RAW;
                i = e + 1;
                continue;
            }
        }
        if (kind == IND_GO && ch == '`') {
            strcpy(r->end, "`");
            r->mode = M_RAW;
            i++;
            continue;
        }
        if (kind == IND_PHP && ch == '<' && nx == '<' && i + 2 < n && s[i + 2] == '<') {
            int k = i + 3, w;
            while (k < n && (s[k] == ' ' || s[k] == '\t'))
                k++;
            if (k < n && (s[k] == '"' || s[k] == '\''))
                k++;
            for (w = 0; k < n && id_ch(s[k]) && w < 70; k++)
                r->end[w++] = s[k];
            r->end[w] = 0;
            if (w) {
                r->mode = M_HEREDOC;
                return n;
            }
        }
        if (ch == '\'' && kind == IND_RUST && i + 2 < n && id_ch(nx) && s[i + 2] != '\'' &&
            (unsigned char) nx < 0x80) {                                /* a lifetime: 'a */
            i += 2;
            continue;
        }
        if (ch == '\'' && kind == IND_C && i > 0 && isxdigit((unsigned char) s[i - 1]) && isxdigit((unsigned char) nx)) {
            int k = i;                          /* 1'000'000 */
            while (k > 0 && (id_ch(s[k - 1]) || s[k - 1] == '\''))
                k--;
            if (isdigit((unsigned char) s[k])) {
                i++;
                continue;
            }
        }
        if (ch == '"' || (ch == '\'' && kind != IND_JSON) || (ch == '`' && (kind == IND_JS || kind == IND_PHP))) {
            r->mode = M_STRING, r->quote = ch;
            i++;
            continue;
        }
        if (kind == IND_JS && ch == '/' &&
            (!last || strchr("(,=:[!&|?{};+-*%~^<>", last) ||
             word_before(s, i, "return typeof case in of delete void throw new else do await yield"))) {
            int cls = 0, k = i + 1;             /* a regular expression */
            for (; k < n && (cls || s[k] != '/'); k++)
                if (s[k] == '\\')
                    k++;
                else if (s[k] == '[')
                    cls = 1;
                else if (s[k] == ']')
                    cls = 0;
            if (k < n) {
                i = k + 1;
                last = '"';
                *str = i;
                continue;
            }
        }
        if (kind == IND_JS && ch == '<' && (isalpha((unsigned char) nx) || nx == '/' || nx == '>') &&
            (!last || strchr("(=>:?&|,{;}[", last) || word_before(s, i, "return")))
            *html = 1;                          /* JSX: its text isn't code */
        return i;
    }
    return n;
}

/* what is still open at a line's end that can't be: a "…" without its other half ends with the line */
static void line_end(Rd *r, int kind, const char *s, int n)
{
    if (r->mode != M_STRING)
        return;
    if (kind == IND_PHP || kind == IND_RUST || (kind == IND_JS && r->quote == '`'))
        return;
    int back = 0;
    while (n > 0 && s[n - 1] == '\\')
        back++, n--;
    if (back % 2 == 0)
        r->mode = M_CODE;
}

typedef struct { Ent *e; int n, cap, zero; } Stack;     /* zero: kept at an #if 0 */

static int stack_room(Stack *k, int n)
{
    if (n <= k->cap)
        return 1;
    Ent *e = realloc(k->e, (size_t) (n + 32) * sizeof *e);
    if (!e)
        return 0;
    k->e = e, k->cap = n + 32;
    return 1;
}

static int stack_copy(Stack *to, const Stack *from)
{
    if (!stack_room(to, from->n))
        return 0;
    memcpy(to->e, from->e, (size_t) from->n * sizeof *to->e);
    to->n = from->n;
    return 1;
}

static void chain_push(Ent *e, int was, int now)
{
    if (e->n_chain == CHAIN)
        e->n_chain--;
    e->chain[e->n_chain++] = (Pos) { was, now };
}

static void chain_back(Ent *e, int was)         /* the lines further in than this one are over */
{
    while (e->n_chain > 1 && e->chain[e->n_chain - 1].was > was)
        e->n_chain--;
}

/* a distance in the text's old steps, in new ones; one that isn't whole steps stays as it is */
static int scaled(int d, int was, int step)
{
    return was > 0 && d > 0 && d % was == 0 ? d / was * step : d;
}

static int indent_run(char *const *line, const int *len, int n, int kind, int from, int to, int step, int tab,
                      int was, int *cols, int *bad, Stack *st, Stack *ifs, int max_ifs)
{
    Rd r = { 0 };
    int n_ifs = 0, macro = 0;
    int com_delta = 0;                          /* the comment that's open: how far its first line moved */
    int tail_col = -1, tail_now = 0;            /* the comment after the last line's code: its column */
    if (!stack_room(st, 1))
        return IND_MEMORY;
    memset(&st->e[0], 0, sizeof st->e[0]);
    st->n = 1;
    st->e[0].ended = 1, st->e[0].case_in = -1, st->e[0].block = 1;
    st->e[0].commas = kind == IND_JSON;
    for (int l = 0; l < n && l <= to; l++) {
        const char *s = line[l];
        int ln = len[l], k = first_of(s, ln), old = col_of(s, k, tab), mine = l >= from;
        while (ln > k && isspace((unsigned char) s[ln - 1]))
            ln--;                               /* (\r too) */
        cols[l] = -1;
        Rd r0 = r;
        if (k >= ln) {                          /* empty */
            int d = 0;
            if (r.mode != M_CODE && r.mode != M_COMMENT)
                next_code(&r, kind, s, len[l], 0, 0, &d, &d, &d);
            line_end(&r, kind, s, len[l]);
            tail_col = -1;
            continue;
        }
        int hash = 0;                           /* C's preprocessor: read for its comments only */
        if (kind == IND_C && r.mode == M_CODE && (macro || s[k] == '#')) {
            hash = 1;
            if (!macro) {
                int w = k + 1;
                while (w < ln && (s[w] == ' ' || s[w] == '\t'))
                    w++;
                if (word_is(s + w, ln - w, "if ifdef ifndef")) {
                    if (n_ifs == max_ifs)
                        return *bad = l, IND_BRACKETS;
                    ifs[n_ifs].zero = word_is(s + w, ln - w, "if") && ln == w + 4 && s[ln - 1] == '0';
                    if (!stack_copy(&ifs[n_ifs++], st))
                        return IND_MEMORY;
                } else if (n_ifs && word_is(s + w, ln - w, "else elif elifdef elifndef")) {
                    ifs[n_ifs - 1].zero = 0;
                    if (!stack_copy(st, &ifs[n_ifs - 1]))    /* the other way: from the same brackets */
                        return IND_MEMORY;
                } else if (n_ifs && word_is(s + w, ln - w, "endif")) {
                    n_ifs--;
                    if (ifs[n_ifs].zero && !stack_copy(st, &ifs[n_ifs]))    /* what was in #if 0 isn't there */
                        return IND_MEMORY;
                }
            }
            macro = s[ln - 1] == '\\';
        }
        int str = 0, com = -1, html = 0, i = next_code(&r, kind, s, ln, r.mode == M_HEREDOC ? 0 : k, 0, &str, &com, &html);
        if (html)
            return *bad = l, IND_HTML;
        if (hash) {
            while (i < ln) {
                i = next_code(&r, kind, s, ln, i + 1, s[i], &str, &com, &html);
            }
            com_delta = 0;
            line_end(&r, kind, s, ln);
            tail_col = -1;
            continue;
        }
        int in_str = r0.mode == M_STRING || r0.mode == M_RAW || r0.mode == M_HEREDOC || r0.n_tmpl > 0;
        int in_com = r0.mode == M_COMMENT;
        Ent *e = &st->e[st->n - 1];
        int now = old, only_com = 0;
        if (in_str) {
            now = old;
        } else if (in_com) {
            now = old + com_delta > 0 ? old + com_delta : 0;
        } else if (i >= ln && r.mode != M_STRING && r.mode != M_RAW && r.mode != M_HEREDOC && str <= 0 && com >= 0) {
            only_com = 1;
            if (tail_col >= 0 && old == tail_col)
                now = tail_now;                 /* goes on with the comment after the line above */
            else if (e->is_switch && e->case_in >= 0 && old == e->case_was)
                now = e->ref.now + e->case_in;
            else if (e->ctl && e->n_chain)
                now = e->chain[e->n_chain - 1].now + step;
            else if (!e->block && e->n_chain)
                now = e->chain[0].now + old - e->chain[0].was;
            else if (!e->block)
                now = old - e->ref.was > 0 ? old == e->col + 1 ? old + e->delta : e->ref.now + old - e->ref.was : e->ref.now + step;
            else if (!e->ended && e->n_chain) {
                int q = e->n_chain - 1;
                while (q > 0 && e->chain[q].was > old)
                    q--;
                now = e->chain[q].now + (old > e->chain[q].was ? scaled(old - e->chain[q].was, was, step) : 0);
            } else
                now = e->loose && old <= e->ref.was ? e->ref.now : e->base;
            if (now < 0)
                now = 0;
        } else {
            char c0 = i == k ? s[k] : 'x';      /* what it begins with (a string: 'x') */
            const char *w0 = s + k;
            int wn = ln - k, else_ = c0 != 'x' && word_is(w0, wn, "else elseif catch finally");
            if (str == -1) {                    /* <?php */
                now = old;
            } else if (strchr("})]", c0)) {     /* closing: to the line the last of them began on */
                int d = st->n, q = k;
                while (q < ln && (strchr("})]", s[q]) || s[q] == ' ') && d > 1) {
                    if (s[q] != ' ')
                        d--;
                    q++;
                }
                now = st->e[d].ref.now;
                if (d == st->n)
                    now = old;
            } else if (e->is_switch && word_is(w0, wn, "case default") && c0 != 'x') {
                if (e->case_in < 0) {
                    e->case_in = old > e->ref.was ? step : 0;
                    if (!mine)
                        e->case_in = old - e->ref.was;
                }
                e->case_was = old;
                now = e->ref.now + e->case_in;
                if (now < 0)
                    now = 0;
                if (!mine)
                    now = old;
                e->base = now + step;
                e->n_chain = 0;
                chain_push(e, old, now);
            } else if (!e->block) {             /* beside the bracket's text: the distance stays */
                int d = old - e->ref.was;
                if (e->n_chain)
                    now = e->chain[0].now + old - e->chain[0].was;
                else if (old == e->col + 1)
                    now = old + e->delta;
                else
                    now = d > 0 ? e->ref.now + scaled(d, was, step) : e->ref.now + step;
                if (!e->n_chain)
                    chain_push(e, old, now < 0 ? 0 : now);
            } else if (c0 == '{' && !e->ended && e->n_chain) {
                chain_back(e, old);
                if (e->ctl && e->n_chain > 1 && e->chain[e->n_chain - 1].was > old)
                    e->n_chain--;
                now = e->chain[e->n_chain - 1].now;
            } else if (else_ && e->n_chain) {
                chain_back(e, old);
                now = e->chain[e->n_chain - 1].now;
            } else if (e->ctl && e->n_chain) {
                Pos p = e->chain[e->n_chain - 1];
                now = p.now + step;
                chain_push(e, old > p.was ? old : p.was + 1, now);
            } else if (e->ended || !e->n_chain) {
                if (e->loose)
                    e->base = old > e->ref.was ? e->base : e->ref.now, e->loose = 0;
                now = e->base;
                int q = 0;                      /* a label: name: alone */
                while (q < wn && id_ch(w0[q]))
                    q++;
                if ((kind == IND_C || kind == IND_GO) && q && k + q + 1 == (com >= 0 ? com : ln) && w0[q] == ':' && st->n > 1 && old <= e->ref.was)
                    now = e->ref.now;
                if (!mine)
                    e->base = old, now = old;
                e->n_chain = 0;
                chain_push(e, old, now);
            } else {                            /* the statement goes on */
                chain_back(e, old);
                Pos p = e->chain[e->n_chain - 1];
                now = p.now + (old > p.was ? scaled(old - p.was, was, step) : 0);
                if (old > p.was)
                    chain_push(e, old, now);
            }
            if (now < 0)
                now = 0;
            if (!mine && now != old) {          /* it stays where it is: what follows goes by that */
                now = old;
                if (e->n_chain && !strchr("})]", c0))
                    e->chain[e->n_chain - 1].now = old;
            }
        }
        if (!mine)
            now = old;
        if (mine && !in_str)
            cols[l] = now;
        if (com >= 0 || r.mode == M_COMMENT)
            com_delta = now - old;
        /* what's on it */
        Pos ref = { old, now };
        int delta = now - old, last_ch = 0, last_i = -1, prev = 0;
        int q0 = k, closed_first = 0;
        if (!only_com && i < ln && !in_com) {
            if (s[i] == '}')                    /* } else if (…) */
                for (q0 = i + 1; q0 < ln && s[q0] == ' ';)
                    q0++;
            closed_first = q0 != k;
        } else {
            q0 = i;
        }
        int ctl_word = 0, sw_word = 0;
        if (q0 < ln && !in_str) {
            int q = q0;
            if (word_is(s + q, ln - q, "else")) {
                q += 4;
                while (q < ln && s[q] == ' ')
                    q++;
            }
            ctl_word = (kind == IND_C || kind == IND_JS || kind == IND_PHP) &&
                       word_is(s + q, ln - q, "if for while foreach elseif");
            sw_word = word_is(s + q, ln - q, "switch select");
        }
        if (!only_com && (i < ln || str)) {
            Ent *t = &st->e[st->n - 1];
            int head = (kind == IND_GO || kind == IND_RUST) && !in_str && !in_com && q0 < ln &&
                       word_is(s + q0, ln - q0, "if for switch select else match while");
            if (closed_first && st->n > 1)      /* } else if …: it's in the block outside */
                st->e[st->n - 2].head = head;
            else if (t->ended || head)
                t->head = head;
            t->ctl = 0;
            if (!closed_first) {
                t->wait_paren = ctl_word;
                if (t->ended)
                    t->ns = word_is(s + k, ln - k, "extern namespace inline");
                if (sw_word)
                    t->sw = 1;
            }
            t->ctl_l = -1;
        }
        int started = st->n;
        while (i < ln) {
            char ch = s[i];
            if (r.n_tmpl) {                     /* in ${ … }: not ours, only its end */
                if (ch == '{') {
                    r.tmpl[r.n_tmpl - 1]++;
                } else if (ch == '}' && r.tmpl[r.n_tmpl - 1]-- == 0) {
                    r.n_tmpl--;
                    r.mode = M_STRING, r.quote = '`';
                }
            } else if (strchr("{([", ch)) {
                if (!stack_room(st, st->n + 1))
                    return IND_MEMORY;
                Ent *up = &st->e[st->n - 1], *t = &st->e[st->n++];
                memset(t, 0, sizeof *t);
                t->open = ch, t->line = l, t->ref = ref, t->block = 1;
                t->col = col_of(s, i, tab), t->delta = delta;
                t->base = ref.now + step;
                t->ended = 1, t->case_in = -1, t->ctl_l = -1;
                t->commas = ch != '{' || kind == IND_JSON || kind == IND_GO ||
                            (!(up->is_switch && word_is(s + k, ln - k, "case default")) &&
                             kind != IND_RUST &&
                             ((prev && strchr("=(,[:{", prev)) || (!prev && up->open == '{' && up->commas) ||
                              word_before(s, i, "return") || has_word(s, k, i, "enum")));
                t->loose = kind == IND_C && ch == '{' && up->ns && !t->commas;
                if (ch == '{') {
                    if (up->head && up->n_chain > 1 && !(prev && strchr("=(,[:", prev)))
                        t->ref = up->chain[0], t->base = t->ref.now + step;
                    up->ns = 0;
                }
                if (ch == '(' && up->wait_paren)
                    t->is_ctl = 1, up->wait_paren = 0;
                if (ch == '{' && up->sw)
                    t->is_switch = 1, up->sw = 0;
            } else if (strchr("})]", ch)) {
                Ent *t = &st->e[st->n - 1];
                if (st->n < 2 || t->open != (ch == '}' ? '{' : ch == ')' ? '(' : '['))
                    return *bad = l, IND_BRACKETS;
                if (t->line != l)
                    ref = t->ref;               /* a statement over several lines: its first counts */
                int ctl = t->is_ctl;
                st->n--;
                if (st->n < started)
                    started = st->n;
                Ent *up = &st->e[st->n - 1];
                if (ctl)
                    up->ctl_l = l, up->ctl_i = i;
                if (i == k) {                   /* } alone or } else: the statement is where it is */
                    while (up->n_chain > 1 && up->chain[up->n_chain - 1].now > now)
                        up->n_chain--;
                    if (!up->n_chain)
                        chain_push(up, old, now);
                    else if (up->chain[up->n_chain - 1].now == now)
                        up->chain[up->n_chain - 1].was = old;
                }
                if (closed_first && st->n == started) {
                    up->wait_paren = ctl_word;
                    if (sw_word)
                        up->sw = 1;
                }
            }
            if (kind == IND_PHP && !r.n_tmpl && isalpha((unsigned char) ch) && (i == 0 || !id_ch(s[i - 1])) &&
                word_is(s + i, ln - i, "endif endforeach endfor endwhile endswitch"))
                return *bad = l, IND_HTML;      /* if (…): … endif: a template's way, no brackets */
            prev = last_ch = ch, last_i = i;
            str = 0;
            int c2 = -1;
            i = next_code(&r, kind, s, ln, i + 1, ch, &str, &c2, &html);
            if (html)
                return *bad = l, IND_HTML;
            if (c2 >= 0) {
                com = c2;
                com_delta = delta;
            }
            if (str > 0)
                last_ch = prev = '"', last_i = str;
        }
        for (int d = started; d < st->n; d++) { /* the brackets left open here: is there text after them? */
            Ent *t = &st->e[d];
            if (t->line != l)
                continue;
            int at = 0, c = 0;                  /* the byte of its column */
            for (; at < ln && c < t->col; at++)
                c = col_of(s, at + 1, tab);
            while (at < ln && ((unsigned char) s[at] & 0xc0) == 0x80)
                at++;
            t->block = at >= last_i || (t->open == '{' && !t->commas);
        }
        tail_col = !only_com && com > k && !in_com ? col_of(s, com, tab) : only_com && tail_col == old ? tail_col : -1;
        if (tail_col >= 0 && !only_com)
            tail_now = tail_col + delta;
        if (!only_com && (last_i >= 0 || str || r.mode != M_CODE) && r.mode != M_COMMENT) {
            Ent *t = &st->e[st->n - 1];
            if (last_i < 0)
                last_ch = '"';
            int new_ = t->line == l && t->open;
            int word = last_i >= 0 && last_ch != '"' && id_ch(last_ch) && word_before(s, last_i + 1, "else do");
            if (kind == IND_GO)
                t->ended = new_ || !last_ch || !strchr("+-*/%&|^=,.<>(:!", last_ch) || (t->commas && last_ch == ',');
            else
                t->ended = new_ || last_ch == ';' || last_ch == '}' || (t->commas && last_ch == ',');
            if (str == -1)
                t->ended = 1;
            if (last_ch == ':' && !in_com && !in_str) {
                int q = 0;
                while (q < ln - k && id_ch(s[k + q]))
                    q++;
                if ((t->is_switch && word_is(s + k, ln - k, "case default")) ||
                    ((kind == IND_C || kind == IND_GO) && q && k + q == last_i))
                    t->ended = 1;
            }
            if (kind == IND_C || kind == IND_JS || kind == IND_PHP)
                t->ctl = !new_ && t->n_chain && t->block && ((t->ctl_l == l && t->ctl_i == last_i) || word);
        } else if (!only_com && last_i >= 0 && r.mode == M_COMMENT) {
            Ent *t = &st->e[st->n - 1];
            t->ended = (t->line == l && t->open) || last_ch == ';' || last_ch == '}' || (t->commas && last_ch == ',');
        }
        line_end(&r, kind, s, ln);
    }
    if (to >= n - 1 && (st->n > 1 || r.mode == M_COMMENT || r.mode == M_RAW || r.mode == M_HEREDOC || r.mode == M_STRING ||
                        r.n_tmpl))
        return *bad = st->n > 1 ? st->e[st->n - 1].line : n - 1, IND_BRACKETS;
    return IND_OK;
}

#define MAX_IFS 32
int indent_cols_for(char *const *line, const int *len, int n, int kind, int from, int to,
                    int step, int tab, int was, int *cols, int *bad)
{
    Stack st = { 0 }, ifs[MAX_IFS] = { { 0 } };
    *bad = 0;
    for (int l = 0; l < n; l++)
        cols[l] = -1;
    int r = indent_run(line, len, n, kind, from, to, step, tab < 1 ? 1 : tab, was, cols, bad, &st, ifs, MAX_IFS);
    free(st.e);
    for (int i = 0; i < MAX_IFS; i++)
        free(ifs[i].e);
    return r;
}

int indent_none_for(char *const *line, const int *len, int n, int kind, int from, int to, int *cols, int *bad)
{
    Rd r = { 0 };
    *bad = 0;
    for (int l = 0; l < n && l <= to; l++) {
        int str = 0, com = -1, html = 0, ln = len[l];
        int in = kind && (r.mode == M_STRING || r.mode == M_RAW || r.mode == M_HEREDOC || r.n_tmpl);
        cols[l] = l < from || in ? -1 : 0;
        if (!kind)
            continue;
        for (int i = next_code(&r, kind, line[l], ln, 0, 0, &str, &com, &html); i < ln;) {
            char ch = line[l][i];
            if (r.n_tmpl && ch == '{') {
                r.tmpl[r.n_tmpl - 1]++;
            } else if (r.n_tmpl && ch == '}' && r.tmpl[r.n_tmpl - 1]-- == 0) {
                r.n_tmpl--;
                r.mode = M_STRING, r.quote = '`';
            }
            i = next_code(&r, kind, line[l], ln, i + 1, ch, &str, &com, &html);
        }
        if (html)
            return *bad = l, IND_HTML;
        line_end(&r, kind, line[l], ln);
    }
    for (int l = to + 1; l < n; l++)
        cols[l] = -1;
    return IND_OK;
}

void indent_blocks(char *const *line, const int *len, int n, int kind, int *blk)
{
    typedef struct { char open; int line; } At;
    Rd r = { 0 };
    At *st = NULL;
    int k = 0, cap = 0, ifs[32], n_ifs = 0, macro = 0;
    for (int l = 0; l < n; l++) {
        const char *s = line[l];
        int ln = len[l], str = 0, com = -1, html = 0, f = first_of(s, ln), skip = 0;
        if (kind == IND_C && r.mode == M_CODE && f < ln && (macro || s[f] == '#')) {   /* its brackets don't count */
            skip = 1;
            int w = f + 1;
            while (w < ln && s[w] == ' ')
                w++;
            if (!macro && word_is(s + w, ln - w, "if ifdef ifndef") && n_ifs < 32)
                ifs[n_ifs++] = k;
            else if (!macro && n_ifs && word_is(s + w, ln - w, "else elif elifdef elifndef"))
                k = k > ifs[n_ifs - 1] ? ifs[n_ifs - 1] : k;    /* the other way: not opened twice */
            else if (!macro && n_ifs && word_is(s + w, ln - w, "endif"))
                n_ifs--;
            macro = s[ln - 1] == '\\';
        }
        for (int i = next_code(&r, kind, s, ln, 0, 0, &str, &com, &html); i < ln;) {
            char ch = s[i];
            if (r.n_tmpl) {
                if (ch == '{') {
                    r.tmpl[r.n_tmpl - 1]++;
                } else if (ch == '}' && r.tmpl[r.n_tmpl - 1]-- == 0) {
                    r.n_tmpl--;
                    r.mode = M_STRING, r.quote = '`';
                }
            } else if (!skip && strchr("{[(", ch)) {
                if (k == cap) {
                    At *more = realloc(st, (size_t) (cap + 64) * sizeof *st);
                    if (!more)
                        break;
                    st = more, cap += 64;
                }
                st[k++] = (At) { ch, l };
            } else if (!skip && strchr("}])", ch)) {
                char o = ch == '}' ? '{' : ch == ']' ? '[' : '(';
                int q = k - 1;
                while (q >= 0 && st[q].open != o)
                    q--;
                if (q >= 0) {                   /* (none open: passed over) */
                    int b = st[q].line, e = i + 1;
                    k = q;
                    while (e < ln && strchr("}]);, \t\r", s[e]))
                        e++;
                    int hide = (e == ln ? l : l - 1) - b;
                    if (o != '(' && hide > blk[b])
                        blk[b] = hide;
                }
            }
            i = next_code(&r, kind, s, ln, i + 1, ch, &str, &com, &html);
        }
        line_end(&r, kind, s, ln);
    }
    free(st);
}
