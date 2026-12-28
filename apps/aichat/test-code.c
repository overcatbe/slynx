/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* code.c tested with answers as models give them (meson test; test-code N SEED: N rounds) */
#define _GNU_SOURCE
#include "code.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int FAILED;

static void answer(const char *what, const char *text, int first, int count, const char *said, int cut, const char *want,
                   const char *want_words, const char *want_why)
{
    CodeAsk a = { .name = "a.c", .text = text, .first = first, .count = count };
    char *words = NULL;
    const char *why = NULL;
    char *got = code_answer(&a, said, cut, &words, &why);
    int ok = (want ? got && !strcmp(got, want) : !got) && (!want_words || (words && !strcmp(words, want_words))) &&
             (want_why ? why && strstr(why, want_why) != NULL : !why);
    if (!ok) {
        FAILED++;
        printf("FAILED: %s\n--- got (%s)\n%s\n--- words\n%s\n---\n", what, why ? why : "no why", got ? got : "(none)", words ? words : "(null)");
    }
    free(got);
    free(words);
}

#define TOP "#include <stdio.h>\n#include <string.h>\n\n"
#define FA "static int add(int a, int b)\n{\n    return a + b;\n}\n\n"
#define FA2 "static int add(int a, int b)\n{\n    if (a > 1000)\n        return 0;\n    return a + b;\n}\n\n"
#define FS "static int sub(int a, int b)\n{\n    return a - b;\n}\n\n"
#define FM "int main(void)\n{\n    printf(\"%d\\n\", add(1, sub(2, 3)));\n    return 0;\n}\n"
#define ALL TOP FA FS FM
#define NEW TOP FA2 FS FM

static void known(void)
{
    answer("as asked", ALL, 0, 0, "A limit is in add().\n\n```c\n" NEW "```\n", 0, NEW, "A limit is in add().", NULL);
    answer("only the block", ALL, 0, 0, "```\n" NEW "```", 0, NEW, "", NULL);
    answer("words around", ALL, 0, 0, "Sure!\n\n```c\n" NEW "```\n\nHope this helps.", 0, NEW, "Sure!\n\nHope this helps.", NULL);
    answer("<rewrite>", ALL, 0, 0, "Done.\n<rewrite>\n" NEW "</rewrite>", 0, NEW, "Done.", NULL);
    answer("<rewrite> with a fence in it", ALL, 0, 0, "<rewrite>\n```c\n" NEW "```\n</rewrite>\n", 0, NEW, "", NULL);
    answer("it thought first", ALL, 0, 0, "<think>\n```c\nint x;\n```\n</think>\nDone.\n```c\n" NEW "```\n", 0, NEW, "Done.", NULL);
    answer("only thought", ALL, 0, 0, "<think>\nLet me see, add() is", 1, NULL, "", "cut off");
    answer("only talk", ALL, 0, 0, "I would put a limit into add().", 0, NULL, "I would put a limit into add().", NULL);
    answer("cut off at the limit", ALL, 0, 0, "Done.\n```c\n" TOP FA2, 1, NULL, "Done.", "cut off");
    answer("the end missing, and it says nothing", ALL, 0, 0, "Done.\n```c\n" TOP FA2, 0, NULL, "Done.", "cut off");
    answer("nothing changed", ALL, 0, 0, "```c\n" ALL "```", 0, NULL, "", "changes nothing");
    answer("an empty block", ALL, 0, 0, "```c\n```", 0, NULL, "", "only parts");
    answer("Windows' line ends", ALL, 0, 0, "Done.\r\n```c\r\nint x;\r\nint y;\r\n```\r\n", 0, NULL, "Done.", "only parts");
    answer("only the function that changed", ALL, 0, 0, "Only add() changes:\n```c\n" "static int add(int a, int b)\n{\n    if (a > 1000)\n        return 0;\n    return a + b;\n}\n" "```\n",
           0, NEW, "Only add() changes:", NULL);
    answer("rest unchanged", ALL, 0, 0, "```c\n" TOP FA2 "// ... rest of the code unchanged ...\n```", 0, NULL, "", "only parts");
    answer("only dots", ALL, 0, 0, "```c\n" TOP FA2 "...\n```", 0, NULL, "", "only parts");
    answer("a new function alone", ALL, 0, 0, "```c\nstatic int mul(int a, int b)\n{\n    return a * b;\n}\n```", 0, NULL, "", "only parts");
    answer("two blocks: how to run it", ALL, 0, 0, "```c\n" NEW "```\nCompile:\n```sh\ncc a.c && ./a.out\n```", 0, NEW, "Compile:", NULL);
    answer("two blocks: a piece first", ALL, 0, 0, "This line:\n```c\nif (a > 1000)\n```\nAll:\n```c\n" NEW "```", 0, NEW, "This line:\n\nAll:", NULL);
    answer("numbers copied along", "alpha one\nbeta two\ngamma three\ndelta four\n", 0, 0, "```\n1| alpha one\n2| beta 2\n3| gamma three\n4| delta four\n```", 0,
           "alpha one\nbeta 2\ngamma three\ndelta four\n", "", NULL);
    answer("a new file", "", 0, 0, "Hello!\n```c\n" FM "```", 0, FM, "Hello!", NULL);
    answer("no end of the last line", "alpha one\nbeta two", 0, 0, "```\nalpha one\nbeta 2\n```", 0, "alpha one\nbeta 2", "", NULL);
    answer("dots that belong there", "say(\"wait ...\");\nrun_it_now();\n", 0, 0, "```\nsay(\"wait ...\");\nrun_it_later();\n```", 0,
           "say(\"wait ...\");\nrun_it_later();\n", "", NULL);
    answer("Markdown with fences of its own", "# Title\n\n```sh\nmake all\n```\n\nThe last words.\n", 0, 0,
           "Done.\n````md\n# Title\n\n```sh\nmake everything\n```\n\nThe last words.\n````\n", 0, "# Title\n\n```sh\nmake everything\n```\n\nThe last words.\n", "Done.", NULL);
#define MD "# Title\n\n```sh\nmake all\n```\n\nThe last words.\n"
#define MD2 "# Title\n\n```sh\nmake all\n```\n\nThe last words.\n\n```sh\nmake test\n```\n"
    answer("Markdown between <rewrite>", MD, 0, 0, "Done.\n<rewrite>\n" MD2 "</rewrite>", 0, MD2, "Done.", NULL);
    answer("Markdown between the marks it has itself", MD, 0, 0, "Done.\n```md\n" MD2 "```\n", 0, MD2, "Done.", NULL);
    answer("Markdown without marks around it", MD, 0, 0, "Done.\n\n" MD2, 0, NULL, NULL, "o");
    answer("Markdown, one mark missing", MD, 0, 0, "Done.\n```md\n" MD2, 0, NULL, "Done.", "cut off");
    answer("spaces for tabs", "int f(void)\n{\n\tif (one)\n\t\treturn 1;\n\treturn 2;\n}\n", 0, 0,
           "```c\nint f(void)\n{\n    if (one)\n        return 3;\n    return 2;\n}\n```", 0, "int f(void)\n{\n\tif (one)\n\t\treturn 3;\n\treturn 2;\n}\n", "", NULL);
}

static void selected(void)
{
    /* add() stands in lines 3 to 6 */
    const char *want = TOP "static int add(int a, int b)\n{\n    return b + a;\n}\n\n" FS FM;
    const char *fn = "static int add(int a, int b)\n{\n    return b + a;\n}\n";
    char t[4000];
    snprintf(t, sizeof t, "Turned round.\n```c\n%s```", fn);
    answer("the selected lines", ALL, 3, 4, t, 0, want, "Turned round.", NULL);
    snprintf(t, sizeof t, "```c\n#include <string.h>\n\n%s\nstatic int sub(int a, int b)\n{\n```", fn);
    answer("lines around them too", ALL, 3, 4, t, 0, want, "", NULL);
    snprintf(t, sizeof t, "```c\n%s```", want);
    answer("the whole file for a selection", ALL, 3, 4, t, 0, want, "", NULL);
    answer("one line, its indentation lost", ALL, 5, 1, "```c\nreturn b + a;\n```", 0, want, "", NULL);
    answer("two for one, moved to the left", ALL, 5, 1, "```c\nif (a > 1000)\n    return 0;\nreturn a + b;\n```", 0, NEW, "", NULL);
    answer("another function came back", ALL, 3, 4, "```c\n" FS FM "```", 0, NULL, "", "only parts");
    answer("the first line", "alpha one\nbeta two\ngamma three\n", 0, 1, "```\nalpha 1\n```", 0, "alpha 1\nbeta two\ngamma three\n", "", NULL);
    answer("the last line, without an end", "alpha one\nbeta two", 1, 1, "```\nbeta 2\n```", 0, "alpha one\nbeta 2", "", NULL);
}

static void questions(void)
{
    CodeAsk a = { .name = "a.c", .text = ALL, .chat = "mi: a limit, please", .about = "A limit of 1000 in add()." };
    char *rules, *user;
#define HAS(s, w) if (!strstr(s, w)) FAILED++, printf("FAILED: the question lacks \"%s\"\n---\n%s\n---\n", w, s)
#define HASNT(s, w) if (strstr(s, w)) FAILED++, printf("FAILED: the question has \"%s\"\n---\n%s\n---\n", w, s)
    if (!code_write(&a, &rules, &user))
        abort();
    HAS(user, ALL);
    HAS(user, "a limit, please");
    HAS(user, "A limit of 1000 in add().");
    HAS(user, "complete new text");
    free(rules), free(user);
    a.first = 3, a.count = 4;
    if (!code_write(&a, &rules, &user))
        abort();
    HAS(user, "selected lines");
    HAS(user, "only to read");
    HASNT(user, "complete new text");
    HAS(user, "#include <stdio.h>");    /* all of the file, there is room */
    HAS(user, "int main");
    free(rules), free(user);
    if (!code_check(&a, NEW, &rules, &user))
        abort();
    HAS(user, "+     if (a > 1000)\n+         return 0;\n      return a + b;\n");
    HAS(user, "as it is now");
    HAS(user, "int main");
    free(rules), free(user);
    a.room = 130;                       /* a small model: the changed places only; for the pencil the nearest lines */
    if (!code_check(&a, NEW, &rules, &user))
        abort();
    HASNT(user, "int main");
    HAS(rules, "changed places");
    free(rules), free(user);
    if (!code_write(&a, &rules, &user))
        abort();
    HAS(user, "static int sub");
    HASNT(user, "int main");
    free(rules), free(user);
    a = (CodeAsk) { .text = "" };
    if (!code_write(&a, &rules, &user) || code_tokens(&a) < 1000)
        abort();
    HAS(user, "still empty");
    free(rules), free(user);
}

/* ---- random files, random changes, random ways to answer ---- */
static unsigned SEED = 5;
static int rnd(int n)
{
    SEED = SEED * 1103515245u + 12345u;
    return (int) ((SEED >> 16) % (unsigned) n);
}

typedef struct {
    char l[120][40];
    int n;
} Rows;

static void row(char *s, int fresh)
{
    static const char *const COMMON[] = { "}", "", "{", "    }", "    return 0;", "        break;" };
    if (!rnd(3))
        snprintf(s, 40, "%s", COMMON[rnd(6)]);
    else
        snprintf(s, 40, "%*s%s%d();", 4 * rnd(3), "", fresh ? "fresh" : "call", fresh ? rnd(100000) : rnd(300));
}

static char *text_of(const Rows *r, int from, int to, int left)      /* left: that much of the indentation gone */
{
    char *s = calloc(1, 40 * 130), *p = s;
    for (int i = from; i < to; i++) {
        const char *l = r->l[i];
        for (int k = 0; k < left && *l == ' '; k++)
            l++;
        p += sprintf(p, "%s\n", l);
    }
    return s;
}

/* the same, but for blank lines at the edges of what was asked for, and, when nothing of the old lines was left in there,
 * the indentation: a model that lost it and one that means it look alike then */
static int as_meant(const char *got, const char *want, int spaces)
{
    for (;;) {
        while (*got == '\n' || (spaces && *got == ' '))
            got++;
        while (*want == '\n' || (spaces && *want == ' '))
            want++;
        if (*got != *want)
            return 0;
        if (!*got)
            return 1;
        got++, want++;
    }
}

/* are want's lines in got, in their order? (one the model took out may stand there still: said too little to be sure) */
static int nothing_lost(const char *got, const char *want)
{
    while (*want) {
        size_t n = strcspn(want, "\n"), g = strcspn(got, "\n");
        if (!*got && n)
            return 0;
        if (!n || (n == g && !strncmp(want, got, n)))
            want += n + (want[n] == '\n');
        if (*got && n)
            got += g + (got[g] == '\n');
    }
    return 1;
}

static void random_answers(int rounds)
{
    int right = 0, none = 0, wrong = 0;
    for (int r = 0; r < rounds && FAILED < 5; r++) {
        Rows o = { .n = 6 + rnd(60) }, w;
        for (int i = 0; i < o.n; i++)
            row(o.l[i], 0);
        int part = rnd(2), from = part ? rnd(o.n) : 0, to = part ? from + 1 + rnd(o.n - from) : o.n, end = to;
        w = o;
        for (int k = 1 + rnd(3); k; k--) {      /* the change, within [from, to) */
            int at = from + rnd(to - from), way = rnd(3);
            if (way == 0 && w.n < 110) {
                memmove(w.l[at + 1], w.l[at], sizeof w.l[0] * (size_t) (w.n - at));
                w.n++, to++;
            } else if (way == 1 && to - from > 1) {
                memmove(w.l[at], w.l[at + 1], sizeof w.l[0] * (size_t) (w.n - at - 1));
                w.n--, to--;
                continue;
            }
            row(w.l[at], 1);
        }
        char *old = text_of(&o, 0, o.n, 0), *want = text_of(&w, 0, w.n, 0), *said = NULL, *words;
        int kept = 0;
        for (int i = from; i < to; i++)
            for (int k = from; k < end; k++)
                kept |= *w.l[i] && !strcmp(w.l[i], o.l[k]);
        int crook = rnd(7), cut = 0, lead = part && crook == 1 ? rnd(from < 5 ? from + 1 : 5) : 0, tail = part && crook == 1 ? rnd(4) : 0;
        tail = to + tail > w.n ? w.n - to : tail;
        char *code = text_of(&w, crook == 2 ? 0 : from - lead, crook == 2 ? w.n : to + tail, 0);
        if (crook == 3)                 /* cut off somewhere */
            code[rnd((int) strlen(code) + 1)] = 0, cut = rnd(2);
        if (asprintf(&said, "%s```%s\n%s%s", rnd(2) ? "Done.\n" : "", rnd(2) ? "c" : "", code, crook == 3 ? "" : rnd(2) ? "```\n" : "```\nEnjoy!") < 0)
            abort();
        CodeAsk a = { .text = old, .first = part ? from : 0, .count = part ? end - from : 0 };
        const char *why;
        char *got = code_answer(&a, said, cut, &words, &why);
        if (!got)
            none++;
        else if (as_meant(got, want, !kept) && crook != 3)
            right++;
        else {
            /* a line of the file at the edge of the answer: meant, or copied along? Nobody can say. But what stands around
             * the selection stays, and of a whole file nothing goes that the model left in */
            wrong++;
            char *head = text_of(&o, 0, part ? from : 0, 0), *foot = text_of(&o, part ? end : o.n, o.n, 0);
            size_t ng = strlen(got), nf = strlen(foot);
            if (crook == 3 || strncmp(got, head, strlen(head)) || nf > ng || strcmp(got + ng - nf, foot) || (!part && !nothing_lost(got, want))) {
                FAILED++;
                printf("FAILED: crook %d, lines %d to %d of %d\n--- old\n%s\n--- said\n%s\n--- got\n%s\n--- wanted\n%s\n---\n", crook, from, end, o.n, old, said, got, want);
            }
            free(head), free(foot);
        }
        if (!got && !why && strstr(said, "```"))
            FAILED++, printf("FAILED: no word why\n%s\n", said);
        free(old), free(want), free(said), free(code), free(got), free(words);
    }
    printf("%d answers: %d right, %d without a proposal, %d could be meant either way\n", rounds, right, none, wrong);
    if (wrong * 50 > rounds)             /* every third line here is a } or the like: real files have fewer */
        FAILED++, printf("FAILED: too many of those\n");
}

/* rubbish: only that nothing falls over */
static void rubbish(int rounds)
{
    static const char *const BIT[] = { "```", "\n", "<rewrite>", "</rewrite>", "</think>", "<think>", "...", "// ... rest", "1| ", "2| ", "  ", "\t", "}", "call1();", "~~~", "````", "\r", "é", "0" };
    for (int r = 0; r < rounds; r++) {
        char t[400] = "", s[400] = "", *words, *rules, *user;
        for (int k = rnd(20); k; k--)
            strcat(t, BIT[rnd(19)]);
        for (int k = rnd(25); k; k--)
            strcat(s, BIT[rnd(19)]);
        CodeAsk a = { .text = t, .first = rnd(8) - 1, .count = rnd(6) - 1, .chat = s };
        const char *why;
        free(code_answer(&a, s, rnd(2), &words, &why));
        free(words);
        if (!code_write(&a, &rules, &user))
            abort();
        free(rules), free(user);
        if (!code_check(&a, s, &rules, &user))
            abort();
        free(rules), free(user);
        code_tokens(&a);
    }
}

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 20000;
    SEED = argc > 2 ? (unsigned) atoi(argv[2]) : SEED;
    known();
    selected();
    questions();
    random_answers(n);
    rubbish(n);
    printf(FAILED ? "%d failed\n" : "all passed\n", FAILED);
    return FAILED != 0;
}
