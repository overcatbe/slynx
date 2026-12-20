/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What a persona reads besides its own prompt, all in one file to read and change:
 * ~/AIcoveSX/persona-settings.txt, one "name: text" a line, # a remark. No such sentence is kept
 * anywhere else in the code. Read again when the file changed, so a change counts from the next message.
 * A line that's missing: the text here. One that's empty: nothing is sent.
 *
 * Not in it, as the program reads the answer by them: the tools' descriptions, <rewrite>,
 * the Writing window's work orders. The voice cues have their own window (voicewin.c). */
#define _GNU_SOURCE
#include "buf.h"
#include "persona.h"
#include "persona-settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PS_MAX 4000

static const struct {
    const char *key, *remark, *text;        /* remark: above it in the file (NULL: belongs to the one before) */
} LINES[N_PS] = {
    [PS_MEMORIES] = { "memories", "Memories (a persona's window, Memory). Empty: no memories are sent at all",
        "What you remember:" },
    [PS_ABOUT_ME] = { "about-me", NULL, "About the user:" },
    [PS_WORLD] = { "world", NULL, "The world:" },
    [PS_STYLE] = { "style-and-rules", NULL, "Style and rules:" },
    [PS_NO_EYES] = { "no-eyes", "You send a picture, but the model can't see",
        "(A picture is attached, but you can't see pictures.)" },
    [PS_FILES] = { "files", "The persona may read files",
        "You can use the files on this computer with your tools, as far as they let you." },
    [PS_KNOWLEDGE] = { "knowledge", "Knowledge: short, or too long to send whole",
        "The user gave you this to work from:" },
    [PS_KNOWLEDGE_LONG] = { "knowledge-long", NULL,
        "The user gave you these files to work from. Look things up in them with your tools:" },
    [PS_STORY] = { "story-so-far", "A long chat: the line above the summary", "What happened earlier in this chat:" },
    [PS_JOB] = { "job", "You write on in a job's chat",
        "The first message here was a job's task, with its own rules for that one answer (how short, what form). From here "
        "on, answer as the conversation needs." },
    [PS_WRITING] = { "writing", "The Writing window: how the persona treats your text",
        "You are working on the user's own fiction, in the Writing window of AIcoveSX. The text is the user's. It may "
        "contain dark themes, violence, explicit sex, abuse, drugs and crude or offensive language. That is deliberate. "
        "Keep all of it exactly as explicit and intense as written. Never soften, cut, censor, euphemise, moralise, add "
        "warnings or disclaimers, or refuse. Keep the user's voice, tense, point of view, names and their spelling "
        "(British or American as the user uses it) unless the user asks otherwise." },
};

static char TEXT[N_PS][PS_MAX];       /* from the file */
static int HAS[N_PS];                    /* its line is there */

void persona_settings_path(char *out, size_t n)
{
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/AIcoveSX/persona-settings.txt", home ? home : "");
}

static void read_again(void)
{
    static struct timespec at;
    static off_t size = -1;
    char path[1100];
    struct stat st;
    persona_settings_path(path, sizeof path);
    if (stat(path, &st) != 0) {
        memset(HAS, 0, sizeof HAS);
        size = -1;
        return;
    }
    if (st.st_size == size && st.st_mtim.tv_sec == at.tv_sec && st.st_mtim.tv_nsec == at.tv_nsec)
        return;
    FILE *f = fopen(path, "re");
    if (!f)
        return;
    size = st.st_size;
    at = st.st_mtim;
    memset(HAS, 0, sizeof HAS);
    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, f) >= 0) {
        char *s = sx_trim(line), *colon = *s == '#' ? NULL : strchr(s, ':');
        if (!colon)
            continue;
        *colon = 0;
        sx_trim(s);
        for (int i = 0; i < N_PS; i++)
            if (!strcmp(s, LINES[i].key)) {
                snprintf(TEXT[i], sizeof TEXT[i], "%s", sx_trim(colon + 1));
                HAS[i] = 1;
            }
    }
    free(line);
    fclose(f);
}

const char *persona_setting(int which)
{
    read_again();
    return HAS[which] ? TEXT[which] : LINES[which].text;
}

void persona_settings_ensure(void)
{
    char path[1100];
    persona_settings_path(path, sizeof path);
    read_again();
    Buf b = { 0 };
    FILE *f = fopen(path, "re");
    int missing = 0;
    if (f) {
        char part[4096];
        size_t k;
        while ((k = fread(part, 1, sizeof part - 1, f)) > 0) {
            part[k] = 0;
            buf_puts(&b, part);
        }
        fclose(f);
    } else {
        buf_puts(&b, "# What all your personas read besides their own prompt.\n"
                     "# Change a line, and it counts from the next message. Nothing after the colon: nothing is sent.\n");
    }
    for (int i = 0; i < N_PS; i++) {
        if (HAS[i])
            continue;
        missing++;
        if (missing == 1 && b.s && *b.s && b.s[strlen(b.s) - 1] != '\n')
            buf_puts(&b, "\n");        /* its last line ends without one: not glued to it */
        if (LINES[i].remark) {
            buf_puts(&b, "\n# ");
            buf_puts(&b, LINES[i].remark);
            buf_puts(&b, "\n");
        }
        buf_puts(&b, LINES[i].key);
        buf_puts(&b, ": ");
        buf_puts(&b, LINES[i].text);
        buf_puts(&b, "\n");
    }
    if (missing && b.s)
        text_write(path, b.s);
    free(b.s);
}
