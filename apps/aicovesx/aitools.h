/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The tools a chat or a job may let the model use (aitools.c): the web, pictures */
#ifndef AICOVESX_AITOOLS_H
#define AICOVESX_AITOOLS_H
#include "slynx.h"
#include "../art/paint.h"

/* the tools' descriptions for llama-server (TOOL_* bits from history.h); NULL: none */
extern const char PICTURES_HINT[];    /* goes into the prompt when it has make_picture */
#define AITOOLS_PAGES (1 << 20)       /* in tools: read_web_page alone, for links the persona was given */
SxJson *aitools_defs(int tools);
/* there is a search server (SearXNG): else no web_search is offered, and a persona opens only links it was given */
int aitools_can_search(void);
/* one call, in the background: done(result, note, picture) once (result malloc'd, the caller frees
 * it; note: what it did, "searching: …"; picture: a picture it made, "pictures/…" in dir, or NULL).
 * dir: the persona's folder; where: the chat's (its pictures go there; "" or NULL: dir) */
void aitools_run(SxApp *app, const char *dir, const char *where, const char *lora, const char *name, const char *args,
                 void (*done)(char *result, const char *note, const char *picture, void *data), void *data);
/* web_search or read_web_page */
/* url (as a model gives it) stands in text, whole: not just its beginning */
int aitools_url_in(const char *url, const char *text);
/* the address of a read_web_page call, as it would be opened ("" none) */
void aitools_page_url(const char *args, char *out, size_t n);
int aitools_not_read(const char *result);       /* read_web_page's answer: the page couldn't be read */
int aitools_is_web(const char *name);
/* where a picture is until it's painted, for the status line ("box is busy …"; "": it's being painted) */
void aitools_on_say(void (*say)(const char *text));
/* Stop: the one under way ends now (its done still comes); a picture leaves the server's queue */
void aitools_stop(void);
/* the links in a text of yours, whole addresses, each once; how many */
int aitools_links(const char *text, char (*out)[2000], int max);
/* the same as aitools_run, waiting (no window: jobs); a picture's name into picture ("" none) */
char *aitools_run_now(const char *dir, const char *where, const char *lora, const char *name, const char *args, char *picture, size_t pn);
/* a picture again, painted as ask says (the picture window); names of LoRAs: dir's */
void aitools_picture(SxApp *app, const char *dir, const char *where, const PaintAsk *ask,
                     void (*done)(char *result, const char *note, const char *picture, void *data), void *data);
/* how a picture was made (pictures/<name>.txt beside it); 0: not known */
int aitools_picture_info(const char *dir, const char *picture, PaintAsk *ask);

#endif
