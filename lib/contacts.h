/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The contact book (contacts.c): one sealed file, no database. slynxmail keeps it, slynxcal reads
 * the birthdays. No X in it.
 *
 *   ~/.local/share/slynx/contacts/        (0700)
 *     book                                (0600)
 *
 *   "SLYNXCB1"  u32 how  u32 t_cost  u32 m_cost (KiB)  u32 lanes  salt[16]  key id[8]  nonce[12]   (60 bytes)
 *   the cards as vCard 4.0 text, sealed with AES-256-GCM (header as AAD)
 *   tag[16]
 *
 * how: KEYRING, a random key kept in the keyring (any Secret Service: slynx-keyring,
 * gnome-keyring, KWallet, KeePassXC), found by the key id; or PASSWORD, the key made from a
 * password of its own with Argon2id (no keyring answers). Without the key nothing opens: the
 * names neither. A key that can't be had (keyring locked, another keyring) never makes a new
 * book over the old one. Key gone = book gone: Export (.vcf) is the backup.
 *
 * A card is its vCard lines, in order, the way RFC 6350 has them (vCard 2.1 and 3.0 come in as
 * 4.0); lines slynx doesn't show (messengers, X-…) stay as they came and go out again on export.
 * No pictures: PHOTO and LOGO are dropped as they come in. */
#ifndef SLYNX_CONTACTS_H
#define SLYNX_CONTACTS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char *name;                     /* upper case, with its group if it had one ("ITEM1.EMAIL") */
    char *params;                   /* after the name, 4.0's way ("TYPE=work;PREF=1"); "" none */
    char *value;                    /* as written: still escaped (\, \; \n \\) */
} SxVProp;

typedef struct {
    SxVProp *p;
    int n, cap;
} SxCard;

enum { SX_BOOK_NONE, SX_BOOK_KEYRING, SX_BOOK_PASSWORD };
/* why sx_book_open didn't (sx_book_why says it in a sentence) */
enum { SX_BOOK_OK, SX_BOOK_NO_FILE, SX_BOOK_UNREADABLE, SX_BOOK_NO_KEY, SX_BOOK_WRONG_PW, SX_BOOK_BROKEN,
       SX_BOOK_NO_KEYRING, SX_BOOK_CANT_WRITE };

typedef struct {
    SxCard *c;
    int n, cap;
    int open, how;
    char path[1024];
    unsigned char key[32];          /* locked in memory, wiped by sx_book_close */
    unsigned char key_id[8];
    uint32_t t_cost, m_cost, lanes;
    unsigned char salt[16];
    long long stamp[3];             /* the file as read (size, mtime s, ns): someone else wrote it? */
} SxBook;

const char *sx_book_path(void);                 /* SLYNX_CONTACTS, else XDG_DATA_HOME/slynx/contacts/book */
int sx_book_how(const char *path);              /* SX_BOOK_* of the file there; NONE: no file; -1 not a book */
/* open the file (b zeroed, or closed, first): password NULL through the keyring. 1 open; 0 not, *why SX_BOOK_* */
int sx_book_open(SxBook *b, const char *password, int *why);
/* a new, empty book (not written until sx_book_save): password NULL, a new key into the keyring
 * (0, *why NO_KEYRING when none takes it); else that password's. Never over an existing file. */
int sx_book_create(SxBook *b, const char *password, int *why);
int sx_book_save(SxBook *b, int *why);          /* whole, into a new file, renamed over: 1 done */
int sx_book_changed_outside(const SxBook *b);   /* written by someone else since it was read */
void sx_book_close(SxBook *b);                  /* everything wiped */
const char *sx_book_why(int why);               /* the reason, a sentence to show */

/* cards in the book */
SxCard *sx_book_add(SxBook *b);                 /* a new one: UID and REV */
void sx_book_remove(SxBook *b, int i);
int sx_book_take(SxBook *b, SxCard *c);         /* c's lines moved into a new card of the book (c emptied); 1 done */
int sx_book_find_email(const SxBook *b, const char *addr);   /* the first card with it, -1 */
void sx_book_sort(SxBook *b);                   /* by the name shown */

/* a card's lines */
int sx_card_is(const SxVProp *p, const char *name);         /* "EMAIL" matches "ITEM1.EMAIL" too */
int sx_card_find(const SxCard *c, const char *name, int from);   /* the next line of that name from `from`, -1 */
char *sx_card_text(const SxCard *c, const char *name);     /* the first one's value unescaped (malloc'd), NULL none */
char *sx_vtext(const char *value);              /* a value unescaped (malloc'd) */
/* a structured value's part (N: family;given;additional;prefix;suffix, ADR: pobox;ext;street;city;
 * region;code;country), unescaped, into out */
void sx_vpart(const char *value, int part, char *out, size_t n);
int sx_card_add(SxCard *c, const char *name, const char *params, const char *value);   /* value as written */
int sx_card_add_text(SxCard *c, const char *name, const char *params, const char *text);  /* escaped for it */
void sx_card_drop(SxCard *c, const char *name);  /* every line of that name */
void sx_card_drop_at(SxCard *c, int i);
void sx_card_touch(SxCard *c);                  /* REV: now */
void sx_card_free(SxCard *c);                   /* lines wiped and freed; the card empty again */
char *sx_vescape(const char *text, int structured);   /* a text as a value (malloc'd); structured: ; escaped too */
/* the type a line has: "home", "work", "cell", "fax", "other"…, the first TYPE that isn't pref; "" none */
void sx_card_type(const SxVProp *p, char *out, size_t n);
/* the name to show: FN, else given + family, else the organisation, else the first address */
void sx_card_name(const SxCard *c, char *out, size_t n);
int sx_card_bday(const SxCard *c, const char *what, int *y, int *m, int *d);   /* "BDAY"/"ANNIVERSARY"; y 0: no year */

/* vCard text: every card in it (2.1, 3.0, 4.0; Latin-1 and quoted-printable too) as 4.0 lines.
 * *cards: malloc'd; how many. photos: pictures left out */
int sx_vcard_read(const char *text, size_t len, SxCard **cards, int *photos);
char *sx_vcard_write(const SxCard *const *cards, int n);   /* 4.0 text, CRLF (malloc'd) */
/* a CSV export (Google's, Outlook's, by its column names): the same */
int sx_contacts_csv(const char *text, size_t len, SxCard **cards);
void sx_cards_free(SxCard *cards, int n);

/* the same person twice: an address in common, or the same name (letters only, any case) */
int sx_card_same(const SxCard *a, const SxCard *b);
/* b's lines into a, nothing lost: addresses, numbers, organisations added; a birthday with its year
 * beats the same day without; what has no second place (another name, another birthday) goes into
 * a's note */
void sx_card_merge(SxCard *a, const SxCard *b);
/* told "not the same" (Keep both): X-SLYNX-NOT-DUP:<other's UID> on both */
void sx_card_not_dup(SxCard *a, SxCard *b);
int sx_card_is_not_dup(const SxCard *a, const SxCard *b);
/* every pair in the book that looks like one person (i < j), not told apart; how many (max at most) */
int sx_book_dups(const SxBook *b, int (*pairs)[2], int max);

#endif
