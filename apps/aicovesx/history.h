/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Saved chats: one plain text file each in the persona's chats/ folder, and a window listing them
 * (history.c) */
#ifndef AICOVESX_HISTORY_H
#define AICOVESX_HISTORY_H
#include "persona.h"

#define CHAT_FILE 64                /* a chat's name in chats/: 2026-12-01-184512/chat.json */

/* the chat as it is into its file (file "": a new one, its name written back); 0 = done.
 * An empty chat writes nothing. */
/* the tools a chat (or a job) may use: TOOL_* bits; as text "web, pictures" */
enum { TOOL_WEB = 1, TOOL_PICTURES = 2, TOOL_VOICE = 4,
       TOOL_NEWS = 1 << 9 };                    /* what slynxnews has collected, and its links; bits 3 to 8: below */
extern const int TOOL_BITS[4];                  /* Web, Pictures, Voice, slynxnews: in the order the windows show them */
/* a chat's own settings ride in the same number: thinking (set, and on or off), length and style
 * (0: as the persona has it, else LENGTHS / STYLES in main.c from 1) */
enum { CHAT_THINK_SET = 8, CHAT_THINK_ON = 16 };
#define CHAT_LENGTH(t) (((t) >> 5) & 3)
#define CHAT_STYLE(t) (((t) >> 7) & 3)
#define CHAT_WITH_LENGTH(t, v) (((t) & ~(3 << 5)) | ((v) & 3) << 5)
#define CHAT_WITH_STYLE(t, v) (((t) & ~(3 << 7)) | ((v) & 3) << 7)
void tools_text(int tools, char *out, size_t n);
int tools_parse(const char *text);

int history_save(const Persona *p, char file[CHAT_FILE], SxWidget *chat, int tools);
/* every message deleted again: its file goes too (else they'd be back when it's opened), 1 done; a chat with a
 * story: into the trash, 2 (deleted: you did it; 0, your words went back into the field: it stays) */
int history_nothing_left(const Persona *p, char file[CHAT_FILE], SxWidget *chat, int deleted);
/* a chat's title: read, set (in its file: "title:" first; "" none; 0 done); for a chat that has no
 * file yet it waits for its first save (one per persona; "" forgets it) */
void history_title(const Persona *p, const char *file, char *out, size_t n);
int history_set_title(const Persona *p, const char *file, const char *title);
void history_pending_title(const char *persona_id, const char *title);
const char *history_pending(const char *persona_id);
/* a saved chat into the chat widget (cleared first), its tools into *tools; 0 = done */
int history_load(const Persona *p, const char *file, SxWidget *chat, int *tools);
/* "answer again" keeps the answer before, with everything written on under it: versions, kept with your message u
 * (chat_question; -1: before your first one). Aside: the one in the chat put away, a new one comes; show: the one
 * before / after it (step -1 / 1) instead, 0 there is none; drop: the one in the chat gone for good, another one
 * shown, 0 it's the only one (nothing done) */
void history_answer_aside(const Persona *p, SxWidget *chat, int u);
int history_answer_show(const Persona *p, SxWidget *chat, int u, int step);
int history_answer_drop(const Persona *p, SxWidget *chat, int u);
int history_answer_back(SxWidget *chat);    /* nothing came: the one before it back, 1 done */
/* a chat's own folder (its pictures/, its audio/): chats/<when>; "" not saved yet (an old one that is
 * still one file: the persona's folder, as it was) */
void history_chat_dir(const Persona *p, const char *file, char *out, size_t n);
int history_chat_data(const Persona *p, const char *file, int open);     /* 1: its folder is there (open: in millerSX) */
void history_name_new(const Persona *p, char file[CHAT_FILE]);     /* a name, its folder made */
/* a chat's name as it is now ("<when>/chat.json") */
void history_resolve(const Persona *p, const char *file, char *out, size_t n);
/* the chat a job's run made (its first message the job's task): 1 */
int history_job_run(const Persona *p, const char *file);
/* a mode has a new name: the saved chats that have it chosen follow */
void history_mode_renamed(const Persona *p, const char *from, const char *to);

/* a job's runs (the chats it wrote), newest first: files and "date time\tfirst words"; how many */
int history_runs(const Persona *p, const char *job, const char *task, char (*files)[CHAT_FILE], char (*lines)[300],
                 int max);

/* the window with the persona's chats, newest first: a click calls chosen(file) and closes it */
void history_window(SxApp *app, const Persona *p, void (*chosen)(const char *id, const char *file));
void history_window_close(void);
int history_trash(const Persona *p, const char *file);     /* a chat into the trash: 0 done */
int history_next_run(const Persona *p, const char *job);  /* the number its next run's title gets */
void history_model_name(const char *model, char *out, size_t n);   /* a model file's name in slynxsys (else the file's) */
/* told when the history window deleted a chat (the main window lets go of it if it's open) */
void history_on_deleted(void (*cb)(const char *id, const char *file));

#endif
