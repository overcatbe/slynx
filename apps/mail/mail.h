/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmail: what its parts share (apps/mail).
 *
 *   net.c      a connection to a mail server: TLS (OpenSSL, the name checked), STARTTLS, or plain
 *              only to this computer
 *   imap.c     IMAP: the few commands slynxmail needs, and the sync one thread per mailbox runs
 *   mime.c     a mail taken apart: headers, encoded words, parts, charsets, HTML made text
 *   store.c    the cache: per mailbox and folder the headers (search, the list) and opened mails
 *   account.c  your mailboxes (~/.config/slynx/mail), passwords in the keyring, Thunderbird's import
 *   contacts.c the contact book's windows (the book itself is libslynx's)
 *   main.c     the window: every mailbox and folder in one list, filtered, searched */
#ifndef MAIL_H
#define MAIL_H

#include <stddef.h>
#include <time.h>

#define MAIL_ACCOUNTS 16
#define MAIL_FOLDERS 256

enum { SEC_TLS, SEC_STARTTLS, SEC_NONE };          /* NONE: only to this computer (tests) */

typedef struct {
    char id[64];                    /* its name in the file and its cache folder: letters, digits, - _ */
    char name[128];                 /* shown: "Work" */
    char address[256], person[128]; /* you, as you write from it */
    char imap_host[256], imap_user[256];
    int imap_port, imap_sec;
    char smtp_host[256], smtp_user[256];
    int smtp_port, smtp_sec;
    char signature[2048];           /* under what you write ("" none); the file keeps \n for line ends */
} Account;

/* flags as we keep them */
enum { F_SEEN = 1, F_ANSWERED = 2, F_FLAGGED = 4, F_DELETED = 8 };

/* a folder's special use (RFC 6154), or guessed from its name */
enum { USE_NONE, USE_INBOX, USE_SENT, USE_DRAFTS, USE_TRASH, USE_JUNK, USE_ARCHIVE };

typedef struct {
    char name[512];                 /* as the server names it (modified UTF-7) */
    char shown[512];                /* as people read it (UTF-8) */
    int use;
} Folder;

/* one mail's header line in the cache */
typedef struct {
    unsigned uid, flags;
    time_t date;                    /* when it arrived (the server's INTERNALDATE) */
    long size;
    char *from, *to, *subject, *msgid;      /* one malloc, from first */
    char *kw;                       /* its keywords on the server (your tags' keys among them), space-separated */
    char *list;                     /* its List-Id as it came ("overcatbe/slynx <slynx.overcatbe.github.com>"),
                                     * "" none, LIST_UNKNOWN: cached before slynxmail kept it (fetched once) */
} Head;
#define LIST_UNKNOWN "\x01"

/* s into d (n bytes), cut short on a character's edge if it must */
static inline void mail_copy(char *d, size_t n, const char *s)
{
    size_t k = 0;
    if (!n)
        return;
    while (s[k] && k + 1 < n)
        k++;
    if (s[k])                               /* cut: not inside a UTF-8 character */
        while (k && ((unsigned char) s[k] & 0xc0) == 0x80)
            k--;
    for (size_t i = 0; i < k; i++)
        d[i] = s[i];
    d[k] = 0;
}

/* ---- net.c ---- */
typedef struct Conn Conn;
Conn *conn_open(const char *host, int port, int sec, char *err, size_t en);
int conn_starttls(Conn *c, const char *host, char *err, size_t en);
int conn_write(Conn *c, const char *s, size_t n);
int conn_puts(Conn *c, const char *s);
int conn_line(Conn *c, char **line, size_t *cap);  /* one line without its CRLF: its length, -1 gone */
int conn_read(Conn *c, char *out, size_t n);       /* exactly n bytes: 1 */
void conn_close(Conn *c);
int net_local(const char *host);                   /* localhost, 127.x, ::1 */

/* ---- mime.c ---- */
typedef struct {
    char name[256];                 /* its file name ("" none) */
    char type[96];                  /* text/plain */
    size_t off, len;                /* its body in the raw mail, still encoded */
    int enc;                        /* how: 0 as is, 1 base64, 2 quoted-printable */
    char cid[256];                  /* its Content-ID without <> (a picture the HTML shows: cid:…), "" none */
} Part;

#define MAIL_ATTACH 64
typedef struct {
    char from[1024], to[2048], cc[2048], date[128], subject[1024], msgid[512];
    char reply_to[1024], references[2048];
    char *text;                     /* what to read, UTF-8 (malloc'd) */
    int html;                       /* the text was made from HTML */
    int sig_at;                     /* where its signature starts in text (the "-- " line), -1 none */
    int has_html;                   /* an HTML part (shown as text; "As HTML" shows it locked away) */
    size_t html_off, html_len;
    int html_enc;
    char html_cs[64];
    Part att[MAIL_ATTACH];
    int n_att;
} Mail;

/* name's value in a header block (unfolded, still encoded); 1 found */
int mime_header(const char *h, size_t n, const char *name, char *out, size_t on);
/* encoded words (=?UTF-8?B?…?=) and raw 8-bit bytes → UTF-8 */
void mime_words(const char *in, char *out, size_t on);
/* "Name <a@b>" → a@b (lower case); 1 found */
int mime_address(const char *from, char *out, size_t on);
/* "Name <a@b>" → Name, else the address */
void mime_who(const char *from, char *out, size_t on);
int mime_parse(const char *raw, size_t n, Mail *m);
void mime_free(Mail *m);
/* an attachment's bytes, decoded (malloc'd) */
char *mime_part_bytes(const char *raw, const Part *p, size_t *out_n);
/* bytes in charset → UTF-8 (malloc'd); unknown or bad: Latin-1 */
char *mime_to_utf8(const char *s, size_t n, const char *charset);
char *mime_html_text(const char *html, size_t n);   /* HTML made text to read (malloc'd) */
char *mime_html_utf8(const char *raw, const Mail *m);  /* its HTML part, decoded, UTF-8 (malloc'd), NULL none */
/* the HTML made harmless (html.c): no scripts, frames, objects, forms, event handlers, javascript:
 * links, meta refresh, base, outside style sheets; pictures from the web out (a placeholder),
 * attached ones (cid:) built in as data: (malloc'd) */
char *html_clean(const char *html, const char *raw, const Mail *m, int web);   /* web (HTML full): pictures from the web stay */
void mime_utf7_decode(const char *in, char *out, size_t on);    /* IMAP folder names */

/* ---- store.c ---- */
void store_dir(const Account *a, char *out, size_t n);            /* ~/.cache/slynxmail/<id> */
int store_folders_read(const Account *a, Folder *out, int max);   /* how many */
int store_folders_write(const Account *a, const Folder *f, int n);
/* a folder's heads: malloc'd array, *n of them, *validity its UIDVALIDITY (0 none) */
Head *store_heads_read(const Account *a, const char *folder, int *n, unsigned *validity);
int store_heads_write(const Account *a, const char *folder, const Head *h, int n, unsigned validity);
void store_heads_free(Head *h, int n);
void store_kw_with(const char *kw, const char *key, int on, char *out, size_t n);  /* key added or taken out */
int store_head_set(Head *h, const char *from, const char *to, const char *subject, const char *msgid,
                   const char *kw, const char *list);
/* a whole mail as fetched: where it is kept (malloc'd text, *n), NULL not here */
char *store_mail_read(const Account *a, const char *folder, unsigned uid, size_t *n);
int store_mail_write(const Account *a, const char *folder, unsigned uid, const char *raw, size_t n);
void store_mail_remove(const Account *a, const char *folder, unsigned uid);
void store_forget(const Account *a);                               /* the whole cache of a mailbox */
/* the spam list (~/.config/slynx/mail-spam): addresses, their mail deleted as it comes; @domains,
 * mail from there into Junk */
enum { SPAM_DELETE = 1, SPAM_JUNK = 2 };
int store_spam_has(const char *address);    /* 0, SPAM_DELETE (the address), SPAM_JUNK (its domain) */
int store_spam_add(const char *entry);      /* an address, or @domain */
int store_spam_remove(const char *entry);
int store_spam_list(char ***out);           /* every entry (malloc'd, each and the array); how many */
/* where a mail was before slynxmail trashed it (by its Message-ID; a few thousand kept, per mailbox,
 * in its cache folder: "trashed"), for Back to … */
void store_trashed_add(const Account *a, const char *const *msgid, const char *const *folder, int n);
int store_trashed_where(const Account *a, const char *msgid, char *folder, size_t n);   /* 1 known */
void store_trashed_forget(const Account *a, const char *const *msgid, int n);

/* ---- account.c ---- */
int accounts_load(Account *out, int max);                 /* how many */
int accounts_save(const Account *a, int n);
void account_new_id(const Account *all, int n, const char *from, char *id, size_t idn);
/* its password from the keyring (imap or smtp): 1 found */
int account_password(const Account *a, int smtp, char *out, size_t n);
int account_password_store(const Account *a, int smtp, const char *pw);
void account_password_keep(const Account *a, int smtp, const char *pw);   /* in memory only: no keyring took it */
int account_password_kept(const Account *a, int smtp);                    /* 1: it's one of those */
void account_password_clear(const Account *a);
/* Thunderbird's IMAP accounts (its newest profile), passwords into the keyring when it gives
 * them; how many added to all (those already there by server and user skipped, but for their
 * signature when they have none). msg: what happened */
int accounts_import_thunderbird(Account *all, int *n, int max, char *msg, size_t mn, int *changed);   /* changed: mailboxes already here that got their signature */

/* ---- imap.c: one thread per mailbox ---- */
enum {                              /* what a worker tells the window, through a pipe */
    N_STATUS,                       /* text: what it's doing ("" done) */
    N_ERROR,                        /* text: what went wrong */
    N_FOLDERS,                      /* the folder list is new on disk */
    N_FOLDER,                       /* folder (index in that list) has new heads on disk */
    N_MAIL,                         /* folder, uid: the whole mail is in the cache now */
    N_GONE,                         /* folder, uid: deleted on the server */
    N_SENT,                         /* uid: that writing window's mail went out (smtp.c) */
    N_SENDFAIL,                     /* uid: it didn't; text: why */
    N_CHECKED,                      /* uid: which Check connection; text: what came out */
};
typedef struct {
    int kind, acct, folder;
    unsigned uid, gen;              /* gen: which worker of that mailbox (an old one's notes don't count) */
    char text[232];
} Note;

void imap_start(int pipe_fd);                       /* where workers write their Notes */
/* a worker for mailbox i (a copy of a, and of its password): its gen */
unsigned imap_worker(int i, const Account *a, const char *password);
void imap_stop(int i);
void imap_sync(int i);                              /* now, not when its time comes */
/* validity: the UIDVALIDITY of the list the uid is from (Box.validity; 0 not known). Another one on the
 * server: the uid means another mail now, so nothing is done to it and the folder is read anew */
void imap_fetch(int i, const char *folder, int fi, unsigned uid, unsigned validity);
void imap_delete(int i, const char *folder, int fi, unsigned uid, unsigned validity);
void imap_seen(int i, const char *folder, unsigned uid, unsigned validity, int on);
void imap_answered(int i, const char *folder, unsigned uid);
void imap_flagged(int i, const char *folder, unsigned uid, unsigned validity, int on);     /* the star: important */
/* a tag's key (an IMAP keyword) off these mails of a folder: slynx 0.3.0 wrote your tags onto the server;
 * now they never leave this computer, and what it wrote is taken off */
void imap_tag(int i, const char *folder, int fi, unsigned validity, const unsigned *uids, int n, const char *key, int on);
void imap_empty_trash(int i);               /* its Trash emptied, but for starred mails */
int imap_check(const Account *a, const char *pw, char *err, size_t en);  /* connect + log in + out: 1 worked */
/* one whole mail (malloc'd, *n), by a connection of its own; it stays unread. validity: the cached list's, another one
 * on the server: not that mail. NULL: why in err */
char *imap_get(const Account *a, const char *pw, const char *folder, unsigned uid, unsigned validity, size_t *n, char *err,
               size_t en);
int imap_busy(void);                         /* deletes, moves, marks, Sent copies still on their way to a server */
void imap_trash_every(int days);            /* emptied by itself every so many days (0: only when asked) */
void imap_sync_every(int minutes);          /* how often new mail is looked for (5) */
/* a sent mail into the mailbox's Sent folder (made if it has none), read; raw is copied */
void imap_append_sent(int i, const char *raw, size_t n);
/* into the mailbox's Archive folder (made if it has none) */
void imap_archive(int i, const char *folder, int fi, unsigned uid, unsigned validity);
void imap_trash(int i, const char *folder, int fi, unsigned uid, unsigned validity);   /* into the Trash folder; there already: gone */
/* out of the Trash, into folder to (as the server names it); to NULL, or not there any more: the inbox */
void imap_back(int i, const char *folder, int fi, unsigned uid, unsigned validity, const char *to);

/* ---- ai.c: slynxmail --ai, for AIcoveSX's personas ---- */
int mail_ai(void);

/* ---- smtp.c ---- */
/* raw NULL: only connected and logged in, then QUIT (Check connection) */
int smtp_send(const Account *a, const char *pw, const char *from, char *const *rcpt, int nr, const char *raw,
              size_t rn, char *err, size_t en);
/* the same in a thread; then a Note N_SENT or N_SENDFAIL (uid: id) into fd. 0: not started */
int smtp_send_async(int fd, int acct, unsigned id, const Account *a, const char *pw, const char *from,
                    char *const *rcpt, int nr, const char *raw, size_t rn);

/* ---- main.c, for compose.c ---- */
struct SxApp *mail_app(void);
int mail_accounts(void);
const Account *mail_account(int i);
int mail_pipe_fd(void);                     /* where a send thread tells how it went */
void mail_status(const char *s);            /* a line in the main window's status */

/* ---- compose.c: the writing window ---- */
enum { WRITE_NEW, WRITE_REPLY, WRITE_REPLY_ALL, WRITE_FORWARD };
/* a: the mailboxes (na), from: which one writes; orig (and its raw mail, its folder and uid) for
 * a reply or forward, else NULL */
void compose_open(int kind, int from, const Mail *orig, const char *raw, const char *folder, unsigned uid);
void compose_to(int from, const char *addr);       /* a new mail to this address */
void compose_mailto(int from, const char *url);   /* a mailto: link: To, Cc, Bcc, Subject, body */
/* every header slynxmail holds: fn hears its To (sent = 1, from the Sent folders) or its From;
 * Junk and Trash left out */
void mail_people(void (*fn)(const char *list, int sent, void *d), void *d);
int compose_sending(void);                  /* mails going out just now */
extern int mail_gives_up;                   /* closing, and it waited long enough: nothing is waited for any more */
void compose_note(const Note *n);           /* N_SENT / N_SENDFAIL for one of its windows */
struct SxWindow *mail_window(void);        /* the main window (a question's parent) */
int mail_box_for_new(void);                 /* the mailbox a new mail is written from */
/* ---- contacts.c: the contact book's windows (the book: libslynx's contacts.c) ---- */
void contacts_open(void);                   /* the Contacts window */
/* Add to contacts: the card that has this address, else a new one with it (and the name) */
void contacts_add(const char *addr, const char *name);
int contacts_has(const char *addr);         /* in the book (opened by itself when the keyring has its key) */
/* every address in the book, with its card's name (To's suggestions) */
void contacts_people(void (*fn)(const char *name, const char *addr, void *d), void *d);
void contacts_forget(void);                 /* closing: the book wiped from memory */
void contacts_start(void);                  /* at the start: the book open if the keyring has its key */
/* the address is on a card (any thread: a copy of the book's addresses, made when it opens or is saved) */
int contacts_known(const char *addr);
/* a tag on these senders as a group (their cards; made when they aren't contacts), or off them; the book
 * opened or made first (it may ask its password); then done() */
void contacts_group(const char *const *addrs, const char *const *names, int n, const char *tag, int on,
                    void (*done)(void));
void contacts_drop_retired(void);          /* deleted tags off every card (book open) */
void mail_list_again(void);                 /* main.c: the list drawn again (tags changed) */
int contacts_tags(const char *addr, char *out, size_t n);    /* its tags' names, \n after each; 0 not one */
void mail_spam_changed(void);               /* the spam list changed elsewhere: its window shown anew */
/* ---- tray.c: slynxmail in the tray while it runs, the unread count on its logo ---- */
void mail_tray_start(struct SxApp *app);
void mail_tray_unread(struct SxApp *app, long n);   /* the inboxes' unread mails: drawn anew when it changed */

#endif
