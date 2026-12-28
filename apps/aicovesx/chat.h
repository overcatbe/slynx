/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The chat: bubbles, wrapped, scrolled, held at the bottom while an answer comes (chat.c) */
#ifndef AICOVESX_CHAT_H
#define AICOVESX_CHAT_H
#include "slynx.h"

/* a note: an error (red); info: what a tool did (grey); both no bubble, not sent, not saved.
 * a picture: its file (in the chat's folder, chat_set_dir), shown; saved, not sent */
enum { CHAT_YOU, CHAT_MODEL, CHAT_NOTE, CHAT_INFO, CHAT_PICTURE };

SxWidget *chat_new(SxWindow *win, const char *empty);   /* empty: shown while there's nothing */
int chat_add(SxWidget *w, int who, const char *text);    /* its index */
int chat_add_from(SxWidget *w, const char *head, int shade, const char *text);  /* full-width participant bubble */
void chat_waits(SxWidget *w, int i, const char *hint);  /* a participant's line that isn't sent yet: dim, the hint (not copied) after its head */
void chat_on_head(SxWidget *w, void (*cb)(SxWidget *w, int i, void *data), void *data); /* click on header */
/* a participant's face in front of the name: a round picture, chat_face_size() wide, or the letter in a circle. The
 * caller keeps it as long as the message; changed later, every message with it shows the new one */
typedef struct {
    SxImage *im;
    char letter[8];
} ChatFace;
int chat_face_size(SxApp *a);
void chat_set_face(SxWidget *w, int i, const ChatFace *face);
void chat_picture_icon(SxWidget *w, const char *icon);    /* another icon than the pencil in a picture's corner (chat_on_picture) */
void chat_on_context(SxWidget *w, void (*cb)(SxWidget *w, int i, SxMenu *menu, void *data), void *data); /* extra menu items */
void chat_append(SxWidget *w, int i, const char *text);  /* more of it (an answer as it comes) */
void chat_set(SxWidget *w, int i, const char *text);
/* an answer's thinking: more of it as it comes (its fold opens), all of it (a saved chat: folded) */
void chat_think_add(SxWidget *w, int i, const char *words);
void chat_think_set(SxWidget *w, int i, const char *words);
const char *chat_think(SxWidget *w, int i);             /* "" none */
/* yours: a picture that goes with it (its name in the chat's folder, pictures/you-….png); NULL none */
void chat_set_picture(SxWidget *w, int i, const char *name);
/* what a message was made with: a JSON object as text (chat.json's "made"), "" none; kept, never shown */
void chat_made_set(SxWidget *w, int i, const char *json);
const char *chat_made(SxWidget *w, int i);
const char *chat_picture(SxWidget *w, int i);
void chat_remove(SxWidget *w, int i);
void chat_clear(SxWidget *w);
int chat_count(SxWidget *w);
int chat_who(SxWidget *w, int i);
/* a message's own number: another one (or another chat's) in its place has another; find: where it is now, -1 gone */
long chat_id(SxWidget *w, int i);
int chat_find(SxWidget *w, long id);
const char *chat_text(SxWidget *w, int i);
/* words marked with the mouse (its on_change: just done): onto the clipboard as they're seen; 0 none are */
int chat_copy_marked(SxWidget *w);
void chat_to_end(SxWidget *w);                           /* scroll to the last one */
void chat_set_dir(SxWidget *w, const char *dir);         /* where its pictures' names are from */
void chat_mode_set(SxWidget *w, const char *mode);       /* its persona's mode in this chat ("" none; cleared with it) */
const char *chat_mode(SxWidget *w);
/* the icons under a message: yours copy, edit, delete; an answer copy, edit, again, 👍, 👎, ★, delete */
/* … and ▶ (its sound, there only when it has one: plays it, never makes one) before 🔊 */
enum { CHAT_A_COPY, CHAT_A_EDIT, CHAT_A_DELETE, CHAT_A_AGAIN, CHAT_A_UP, CHAT_A_DOWN, CHAT_A_STAR, CHAT_A_LISTEN,
       CHAT_A_PLAY, CHAT_A_WRITE, CHAT_A_CHECK, CHAT_N_ACTIONS };
/* a participant's message i gets two icons beside its name (AIchatSX beside slynxedit): write it, check it. For all of them: can they be
 * clicked, and the one at work, lit (its message's chat_id, 0 none): the others are disabled then */
void chat_work(SxWidget *w, int i);
void chat_work_state(SxWidget *w, int can_check, long busy, int action);
void chat_show(SxWidget *w, int i);                      /* message i in view, at the top */
void chat_stay(SxWidget *w);                            /* right after adding one: not down to it (who reads further up stays there) */
/* right-click an answer: Say it again (a new take), Voice text… (what the voice gets, to change); with a
 * sound: Show its sound (millerSX at it), Copy its sound's path */
/* under an answer, when it has others ("answer again" keeps them): ◀ 2/3 ▶ before its icons */
enum { CHAT_A_SAY_AGAIN = CHAT_N_ACTIONS, CHAT_A_VOICE_TEXT, CHAT_A_SHOW_SOUND, CHAT_A_COPY_SOUND, CHAT_A_ANSWER_BEFORE,
       CHAT_A_ANSWER_AFTER };
/* message i of yours: its other answers, each with what was written after it (history.c: "answers" of a message in
 * chat.json, as text), "" none; i -1: those of an answer no message of yours is before */
void chat_answers_set(SxWidget *w, int i, const char *json);
const char *chat_answers(SxWidget *w, int i);
int chat_question(SxWidget *w, int i);          /* your message the one at i answers, -1 none */
int chat_offset(SxWidget *w);                   /* how far it's scrolled: kept when another answer is shown */
void chat_offset_set(SxWidget *w, int offset);
void chat_set_sound(SxWidget *w, int i, int has);   /* answer i has a sound made: its ▶ is there */
void chat_listen(SxWidget *w, int on);          /* answers get 🔊 (the persona has a voice) */
void chat_hide_tags(SxWidget *w, int on);       /* [laughing] … in answers: for the voice only, not shown */
void chat_unmark(SxWidget *w, int i, int action);
/* right-click a message → Remember: which (MEMORY_*) memory its words go into; N_MEMORY: this
 * chat's Story so far */
void chat_on_remember(SxWidget *w, void (*cb)(SxWidget *w, int i, int which, void *data), void *data);
void chat_copy_only(SxWidget *w);                  /* under each message only Copy (the Writing talk) */
void chat_on_action(SxWidget *w, void (*cb)(SxWidget *w, int i, int action, void *data), void *data);
void chat_mark(SxWidget *w, int i, int action);         /* 👍, 👎 or ★ shown as done on message i */
/* the icon at a picture's corner clicked: cb(chat, its name) */
void chat_on_picture(SxWidget *w, void (*cb)(SxWidget *w, const char *picture, void *data), void *data);
int chat_at_end(SxWidget *w);
/* a long chat's summary (longchat.c): its words, how many saved messages it covers, their
 * fingerprint, edited by you; text NULL: none. Kept with the chat, saved with it */
void chat_summary_set(SxWidget *w, const char *text, int covered, const char *digest, int edited);
const char *chat_summary(SxWidget *w, int *covered, const char **digest, int *edited);   /* NULL none */
/* the "So far" box at the top shown (the summary is valid), whose it is; edit / drop clicked:
 * the action callback with i -1 and CHAT_A_EDIT / CHAT_A_DELETE */
void chat_sofar(SxWidget *w, int shown, const char *name);
/* the chat's older stories (chat.json's story, oldest first, without the one in use), to look back
 * at in the box: ◀ older · newer ▶ */
void chat_story_older(SxWidget *w, const char *const *texts, int n);                            /* scrolled to the bottom (it follows new text) */

#endif
