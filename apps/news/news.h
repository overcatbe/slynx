/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnews: the feeds (feeds.c), what they say (feed.c), the collected list (store.c) */
#ifndef SLYNX_NEWS_H
#define SLYNX_NEWS_H
#include <stddef.h>
#include <time.h>
#include "../../lib/json.h"

#define NEWS_KEEP "100"                 /* articles kept of each category, the newest ("keep" in ~/.config/slynx/news) */

#define NEWS_CATS 16                    /* categories of one link */
#define NEWS_GENERAL "General"          /* a link always has one: this, when no other is left */

typedef struct {
    int on;
    char colour[16];                    /* "3": the theme's, that hue; "#rrggbb": exactly that, from the list */
    char cats[200];                     /* "Daily news, Politics" */
    int votes[NEWS_CATS];               /* in each of them, in that order */
    char name[80], url[1000];
    int named;                          /* the name stands in the list; else it's what the feed calls itself */
    char was[1000];                     /* the link as the list has it; "" a new one */
    char had[200];                      /* its categories there */
    int gone;                           /* deleted: news_feeds_save takes it out */
} NewsFeed;

/* ---- feeds.c ---- */
void news_feeds_path(char *out, size_t n);      /* ~/.local/share/slynx/news/feeds.json */
int news_feeds_load(NewsFeed **out, int *bad);  /* how many; free(*out). bad (or NULL): the line where the list can't be read, 0 none; then these are the last good ones */
int news_feeds_save(const NewsFeed *f, int n);  /* 0 written; -1 also when the list can't be read: it's left as it is */
int news_feed_votes(const NewsFeed *f, const char *cat);
int news_cat_in(const char *cats, const char *cat);              /* one of "a, b" */
void news_feed_cats(NewsFeed *f, const char *cats);             /* other categories, the votes in those that stay; "": General */
int news_feeds_vote(const char *source, const SxJson *cats, int by);    /* by more votes for a medium in these categories; 0 written */
SxJson *news_votes(void);                       /* {"category":{"medium":3}} */
/* s, cut to n between two characters, never inside one */
void news_cut(char *out, size_t n, const char *s);
/* a category switched off in slynxsys ("off" in ~/.config/slynx/news): not fetched, not shown. A link with another one that
 * is on still is. news_cats_on: one of "a, b" is on */
int news_cat_off(const char *cat);
int news_cats_on(const char *cats);
/* its colour as "#rrggbb": chosen by hand exactly that; a number: the accent at a hue of its own, by the golden angle */
struct SxApp;
void news_colour(struct SxApp *a, const char *colour, char out[8]);
SxJson *news_state(void);                       /* {link: {"name","hue","newest","asked","error"}}, as the last fetch left it */
void news_dir(char *out, size_t n);             /* ~/.local/share/slynx/news */

/* ---- feed.c ---- */
/* the entries of an RSS, RDF or Atom text: an array of {"title","teaser","url","image","time"}; time 0: it has no
 * date. base: the feed's address, for links without a site (or NULL). NULL: that's not a feed */
SxJson *news_parse(const char *text, size_t len, const char *base, char *title, size_t tn);   /* title: the feed's own name, or NULL */
time_t news_date(const char *s);                /* RFC 822 or ISO 8601; 0: neither */

/* ---- store.c ---- */
void news_clean_url(const char *url, char *out, size_t n);      /* without what only counts readers */
SxJson *news_load(void);                        /* the list, newest first; an empty array when there's none */
int news_save(const SxJson *list);              /* 0 written */
/* the entries of a category no link has any more: into those their feed has now; its feed is gone too: out */
void news_tidy(SxJson **list, const NewsFeed *f, int n);
/* a feed's entries into the list; how many were new */
int news_merge(SxJson **list, const SxJson *entries, const NewsFeed *f, time_t now);
void news_trim(SxJson **list);                  /* sorted, so many of each category as slynxsys says */

typedef struct {
    const char *words, *cat;                    /* NULL or "": all */
    int days, most;                             /* days 0: all */
    int plain;                                  /* the archive: every entry, the newest first, no story hides another */
    int voted;                                  /* the media with the best votes first, whatever else counts */
    int partly;                                 /* out: no entry has all the words, these have the most of them */
} NewsAsk;
/* the entries that fit, the best first: new ones, from many media, what several report above the rest; each a copy,
 * with "also": the other media that have the story */
SxJson *news_find(const SxJson *list, NewsAsk *a, time_t now);

/* votes: news_vote: a click on ▲ (1) or ▼ (-1) of an entry, cat "" for all its categories; the same again takes it back.
 * What it is now: 1, -1, 0 */
int news_vote(const SxJson *o, const char *cat, int dir);
SxJson *news_voted_load(void);                  /* the entries voted for */
int news_voted(const SxJson *voted, const char *url);

/* the archive (archive.json): entries with a star, as they were, with their categories; no fetch touches them, no AI is given them.
 * bad (or NULL): it's there and can't be read, then nothing is written over it. news_star: in or out again; what it is now, 1 in it */
SxJson *news_archive_load(int *bad);            /* an array */
int news_archived(const SxJson *archive, const char *url);
int news_star(const SxJson *o, const char *colour);     /* colour: its medium's, for when the feed is gone */

/* ---- images.c ---- */
int news_picture(const SxJson *o, char *out, size_t n);     /* its file; 0: none */
int news_outside(const char *url, char *pin, size_t n);     /* 1 an address on the internet; 0 in this computer or its network; -1 no such name; -2 not a name as names are */
int news_pictures_fetch(const SxJson *list);    /* those missing, old ones away; how many came */

/* ---- window.c ---- */
int window_main(void);

#endif
