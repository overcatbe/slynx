/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmail's contact book: its windows. The book itself (one sealed file of vCards, its key in
 * the keyring or a password of its own) is libslynx's (lib/contacts.c), so slynxcal reads the
 * same birthdays.
 *
 *   Contacts      the list, searched; New…, Import…, Export ▾, Duplicates (n)
 *   a card        name, addresses, phones, postal addresses, websites, birthday, note
 *   Import        a .vcf (any vCard) or a .csv (Google's, Outlook's export): what was found, ticked;
 *                 who is in the book already isn't ticked. Nothing comes in before Import.
 *   Duplicates    two cards that look like one person (an address in common, or the same name),
 *                 side by side: Merge (nothing lost) or Keep both (never asked again). Never by itself.
 *
 * The book opens by itself when its key is in the keyring; with a password of its own it is asked
 * for once, when the Contacts window opens, and stays open until slynxmail closes. There is no
 * book until the first contact: then the key goes into the keyring, or (no keyring takes it) you
 * give the book a password. No pictures are kept.
 *
 * Block… (a contact's menu) puts its addresses on the spam list: their mail is deleted as it comes.
 * Only the addresses, never their domain. The other way round, a domain on the spam list never sends
 * a contact's mail into Junk (imap.c asks contacts_known, from its threads). */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <X11/keysym.h>

static SxBook B;                        /* the book (B.open: usable) */
static int B_WHY;                       /* why it didn't open, the last time it was tried */

static void cw_fill(void);
static void cw_say(const char *t);
static void dups_refresh(void);
static void edit_open(int card, const char *addr, const char *name);

static void menu_free(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static SxWindow *parent_win(void);

/* ---- the book's addresses, for the mailbox threads (they never touch B) ----
 * sorted, lower case; made anew whenever the book opens, is saved or closes */
static pthread_mutex_t KNOWN_LOCK = PTHREAD_MUTEX_INITIALIZER;
static char **KNOWN;
static int N_KNOWN;

static int by_str(const void *x, const void *y)
{
    return strcmp(*(char *const *) x, *(char *const *) y);
}

static void known_free(char **v, int n)
{
    for (int i = 0; i < n; i++)
        free(v[i]);
    free(v);
}

/* a card's tags (CATEGORIES: names, "," between, "\," inside one) as names with a line end after each */
static void card_tags(const SxCard *c, char *out, size_t n)
{
    size_t k = 0;
    *out = 0;
    for (int p = sx_card_find(c, "CATEGORIES", 0); p >= 0; p = sx_card_find(c, "CATEGORIES", p + 1))
        for (const char *s = c->p[p].value; s && *s;) {
            char one[128];
            size_t l = 0;
            for (; *s && *s != ','; s++) {
                if (*s == '\\' && s[1])
                    s++;
                if (l + 1 < sizeof one)
                    one[l++] = *s;
            }
            one[l] = 0;
            if (*s == ',')
                s++;
            char *t = sx_trim(one);
            if (*t && k + strlen(t) + 2 < n)
                k += (size_t) snprintf(out + k, n - k, "%s\n", t);
        }
}

/* the same, as an array of names */
static void declared_names(const SxCard *c, char out[][128], int *n, int max)
{
    char all[2048];
    card_tags(c, all, sizeof all);
    *n = 0;
    for (const char *t = all; *t && *n < max;) {
        size_t l = strcspn(t, "\n");
        snprintf(out[*n], 128, "%.*s", (int) l, t);
        if (*out[*n])
            (*n)++;
        t += l + (t[l] == '\n');
    }
}

/* the addresses in the book, lower case, sorted: each "address\0its tags" (strcmp sees the address) */
static void known_sync(void)
{
    char **v = NULL;
    int n = 0, cap = 0;
    for (int i = 0; B.open && i < B.n; i++) {
        char tags[2048];
        card_tags(&B.c[i], tags, sizeof tags);
        for (int k = sx_card_find(&B.c[i], "EMAIL", 0); k >= 0; k = sx_card_find(&B.c[i], "EMAIL", k + 1)) {
            char *a = sx_vtext(B.c[i].p[k].value), *t = a ? sx_trim(a) : NULL;
            if (t && *t && n == cap) {
                char **nv = realloc(v, sizeof *v * (size_t) (cap = cap ? cap * 2 : 64));
                if (nv)
                    v = nv;
                else
                    cap = n;
            }
            size_t tl = t ? strlen(t) : 0;
            if (t && *t && n < cap && (v[n] = malloc(tl + strlen(tags) + 2))) {
                memcpy(v[n], t, tl + 1);
                memcpy(v[n] + tl + 1, tags, strlen(tags) + 1);
                for (char *c = v[n]; *c; c++)
                    *c = (char) tolower((unsigned char) *c);
                n++;
            }
            free(a);
        }
        for (int k = sx_card_find(&B.c[i], "X-SLYNX-LIST", 0); k >= 0;   /* a mailing list's card: "list:<id>" */
             k = sx_card_find(&B.c[i], "X-SLYNX-LIST", k + 1)) {
            char *a = sx_vtext(B.c[i].p[k].value), *t = a ? sx_trim(a) : NULL;
            if (t && *t && n == cap) {
                char **nv = realloc(v, sizeof *v * (size_t) (cap = cap ? cap * 2 : 64));
                if (nv)
                    v = nv;
                else
                    cap = n;
            }
            size_t tl = t ? strlen(t) : 0;
            if (t && *t && n < cap && (v[n] = malloc(5 + tl + strlen(tags) + 2))) {
                memcpy(v[n], "list:", 5);
                memcpy(v[n] + 5, t, tl + 1);
                memcpy(v[n] + 5 + tl + 1, tags, strlen(tags) + 1);
                for (char *c = v[n]; *c; c++)
                    *c = (char) tolower((unsigned char) *c);
                n++;
            }
            free(a);
        }
    }
    if (n > 1)
        qsort(v, (size_t) n, sizeof *v, by_str);
    pthread_mutex_lock(&KNOWN_LOCK);
    char **old = KNOWN;
    int old_n = N_KNOWN;
    KNOWN = v, N_KNOWN = n;
    pthread_mutex_unlock(&KNOWN_LOCK);
    known_free(old, old_n);
    mail_list_again();                      /* the contacts' tags: their mail's colours */
}

int contacts_known(const char *addr)
{
    char low[320];
    snprintf(low, sizeof low, "%s", addr);
    for (char *c = low; *c; c++)
        *c = (char) tolower((unsigned char) *c);
    const char *key = low;
    pthread_mutex_lock(&KNOWN_LOCK);
    int hit = N_KNOWN && bsearch(&key, KNOWN, (size_t) N_KNOWN, sizeof *KNOWN, by_str) != NULL;
    pthread_mutex_unlock(&KNOWN_LOCK);
    return hit;
}

/* the tags of the contact with this address (its names, a line end after each); 0 not a contact */
int contacts_tags(const char *addr, char *out, size_t n)
{
    char low[420];
    snprintf(low, sizeof low, "%s", addr);
    for (char *c = low; *c; c++)
        *c = (char) tolower((unsigned char) *c);
    const char *key = low;
    *out = 0;
    pthread_mutex_lock(&KNOWN_LOCK);
    char **hit = N_KNOWN ? bsearch(&key, KNOWN, (size_t) N_KNOWN, sizeof *KNOWN, by_str) : NULL;
    if (hit)
        snprintf(out, n, "%s", *hit + strlen(*hit) + 1);
    pthread_mutex_unlock(&KNOWN_LOCK);
    return hit != NULL;
}

/* ---- the book: open, made, saved ---- */
static int book_how(void)
{
    return sx_book_how(sx_book_path());
}

/* open when it can be without asking anyone (its key in the keyring); 1 open */
static int book_quiet(void)
{
    if (B.open)
        return 1;
    if (book_how() != SX_BOOK_KEYRING || !sx_book_open(&B, NULL, &B_WHY))
        return 0;
    known_sync();
    return 1;
}

static int book_save(void)
{
    if (sx_book_save(&B, &B_WHY)) {
        known_sync();
        return 1;
    }
    cw_say(sx_book_why(B_WHY));
    mail_status(sx_book_why(B_WHY));
    return 0;
}

/* what waits for the book: all of it runs once the password is right. Asked in one window, however
 * much comes meanwhile (mails tagged one after the other) */
typedef void (*Then)(void *d);
static struct {
    Then t;
    void *d;                            /* malloc'd, or NULL; the one called frees it */
} THEN[32];
static int N_THEN;
static SxWindow *ASK;                   /* that window, while it's open */
static char NEW_PW[256];

static void then_none(void)
{
    for (int i = 0; i < N_THEN; i++)
        free(THEN[i].d);
    N_THEN = 0;
}

static void then_run(void)
{
    int n = N_THEN;
    N_THEN = 0;                         /* one of them may ask for the book itself */
    for (int i = 0; i < n; i++) {
        Then t = THEN[i].t;
        void *d = THEN[i].d;
        t(d);
    }
}

static void pw_open_answer(int button, const char *text, int ticked, void *d)
{
    (void) ticked, (void) d;
    ASK = NULL;
    if (button != 1 || !text) {
        then_none();
        return;
    }
    if (!sx_book_open(&B, text, &B_WHY)) {
        cw_say(sx_book_why(B_WHY));
        then_none();
        cw_fill();
        return;
    }
    known_sync();
    cw_fill();
    then_run();
}

static void ask_password(void)
{
    static const char *B2[2];
    B2[0] = _("Cancel"), B2[1] = _("Open");
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    ASK = sx_ask_full(mail_app(), parent_win(), _("Contacts"), _("The contact book's password:"), B2, 2, &o,
                      pw_open_answer, NULL);
}

static void new_pw_again(int button, const char *text, int ticked, void *d)
{
    (void) ticked, (void) d;
    ASK = NULL;
    if (button != 1 || !text || strcmp(text, NEW_PW)) {
        if (button == 1)
            cw_say(_("The two passwords weren't the same. Nothing was made."));
        sx_wipe(NEW_PW, sizeof NEW_PW);
        then_none();
        return;
    }
    int ok = sx_book_create(&B, NEW_PW, &B_WHY) && book_save();
    sx_wipe(NEW_PW, sizeof NEW_PW);
    if (!ok) {
        sx_book_close(&B);
        cw_say(sx_book_why(B_WHY));
        then_none();
        return;
    }
    cw_fill();
    then_run();
}

static void new_pw_answer(int button, const char *text, int ticked, void *d)
{
    (void) ticked, (void) d;
    ASK = NULL;
    if (button != 1 || !text) {
        then_none();
        return;
    }
    if (strlen(text) < 12) {
        cw_say(_("At least 12 characters. Nothing was made."));
        then_none();
        return;
    }
    snprintf(NEW_PW, sizeof NEW_PW, "%s", text);
    static const char *B2[2];
    B2[0] = _("Cancel"), B2[1] = _("Make it");
    SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
    ASK = sx_ask_full(mail_app(), parent_win(), _("Contacts"), _("The same again:"), B2, 2, &o, new_pw_again, NULL);
}

/* the book, open (made first when there is none), then `then`: now, or once a password was given */
static void book_ready(Then then, void *d)
{
    if (B.open) {
        then(d);
        return;
    }
    int at = 0;
    while (at < N_THEN && (d || THEN[at].t != then))
        at++;                           /* without data of its own: once is enough */
    if (at < (int) (sizeof THEN / sizeof THEN[0])) {
        THEN[at].t = then, THEN[at].d = d;
        N_THEN += at == N_THEN;
    } else {
        free(d);
    }
    if (ASK) {
        sx_window_present(ASK);
        return;
    }
    int how = book_how();
    if (how == SX_BOOK_NONE) {
        if (sx_book_create(&B, NULL, &B_WHY)) {     /* the key into the keyring */
            if (book_save()) {
                cw_fill();
                then_run();
            } else {
                sx_book_close(&B);
                then_none();
            }
            return;
        }
        static const char *B2[2];
        B2[0] = _("Cancel"), B2[1] = _("Next");
        SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
        char t[700];
        snprintf(t, sizeof t, "%s\n%s", _("No keyring takes the contact book's key (slynx-keyring, gnome-keyring, "
                                          "KWallet, KeePassXC …)."),
                 _("Give the contact book a password of its own instead (12 characters at least). Without it, the "
                   "contacts can't be opened: nobody can get them back."));
        ASK = sx_ask_full(mail_app(), parent_win(), _("Contacts"), t, B2, 2, &o, new_pw_answer, NULL);
        return;
    }
    if (how == SX_BOOK_KEYRING) {
        if (sx_book_open(&B, NULL, &B_WHY)) {
            known_sync();
            cw_fill();
            then_run();
        } else {
            cw_say(sx_book_why(B_WHY));
            then_none();
        }
        return;
    }
    if (how == SX_BOOK_PASSWORD) {
        ask_password();
        return;
    }
    cw_say(sx_book_why(SX_BOOK_BROKEN));
    then_none();
}

static int find_uid(const char *uid)
{
    for (int i = 0; *uid && i < B.n; i++) {
        int k = sx_card_find(&B.c[i], "UID", 0);
        if (k >= 0 && !strcmp(B.c[i].p[k].value, uid))
            return i;
    }
    return -1;
}

static void uid_of(int card, char *out, size_t n)
{
    int k = card >= 0 && card < B.n ? sx_card_find(&B.c[card], "UID", 0) : -1;
    snprintf(out, n, "%s", k >= 0 ? B.c[card].p[k].value : "");
}

/* the first value of a kind, unescaped, into out ("" none) */
static void first_of(const SxCard *c, const char *name, char *out, size_t n)
{
    char *t = sx_card_text(c, name);
    snprintf(out, n, "%s", t ? t : "");
    if (t) {
        sx_wipe(t, strlen(t));
        free(t);
    }
}

/* "Anna Weber <anna@example.org>": the way it goes into To */
static void to_line(const char *name, const char *addr, char *out, size_t n)
{
    if (!*name || !strcasecmp(name, addr))
        snprintf(out, n, "%s", addr);
    else if (strpbrk(name, ",;\"<>"))
        snprintf(out, n, "\"%s\" <%s>", name, addr);
    else
        snprintf(out, n, "%s <%s>", name, addr);
}

/* ---- for the rest of slynxmail ---- */
void contacts_people(void (*fn)(const char *name, const char *addr, void *d), void *d)
{
    if (!book_quiet())
        return;
    for (int i = 0; i < B.n; i++) {
        char name[512];
        sx_card_name(&B.c[i], name, sizeof name);
        for (int k = sx_card_find(&B.c[i], "EMAIL", 0); k >= 0; k = sx_card_find(&B.c[i], "EMAIL", k + 1)) {
            char *a = sx_vtext(B.c[i].p[k].value);
            if (a && *sx_trim(a))
                fn(name, sx_trim(a), d);
            free(a);
        }
    }
}

int contacts_has(const char *addr)
{
    return book_quiet() && sx_book_find_email(&B, addr) >= 0;
}

static struct {
    char addr[256], name[256];
} ADD_WHO;                                  /* Add to contacts: who (kept while a password is asked for) */

static void add_ready(void *d)
{
    (void) d;
    int i = sx_book_find_email(&B, ADD_WHO.addr);
    edit_open(i, i < 0 ? ADD_WHO.addr : NULL, i < 0 ? ADD_WHO.name : NULL);
}

void contacts_add(const char *addr, const char *name)
{
    mail_copy(ADD_WHO.addr, sizeof ADD_WHO.addr, addr);
    mail_copy(ADD_WHO.name, sizeof ADD_WHO.name, name ? name : "");
    book_ready(add_ready, NULL);
}

/* ---- groups from the mail window: a tag on a mail is a group on its sender. The
 * sender's card gets it (a new card, name and address from the mail, when they aren't a contact),
 * or loses it; the book opens (or is made) first ---- */
#define GROUP_MAX 256
typedef struct {
    char addr[GROUP_MAX][420], name[GROUP_MAX][200];      /* an address, or "list:" and a List-Id */
    int n, on;
    char tag[96];
    void (*done)(void);
} Group;
static Group GR;

static void declared_names(const SxCard *c, char out[][128], int *n, int max);
static void set_text(SxCard *c, const char *name, const char *text);

/* a card's CATEGORIES anew: names[] escaped ("," and "\\"), one line, or none */
static void card_set_tags(SxCard *c, char names[][128], int n)
{
    char v[4096] = "";
    size_t k = 0;
    for (int i = 0; i < n; i++)
        for (const char *ch = names[i]; *ch && k + 4 < sizeof v; ch++) {
            if (ch == names[i] && k)
                v[k++] = ',';
            if (*ch == ',' || *ch == '\\')
                v[k++] = '\\';
            v[k++] = *ch;
            v[k] = 0;
        }
    while (sx_card_find(c, "CATEGORIES", 0) >= 0)
        sx_card_drop(c, "CATEGORIES");
    if (*v)
        sx_card_add(c, "CATEGORIES", "", v);
}

/* the card of a mailing list (its List-Id, lower case); -1 none */
static int book_find_list(const char *id)
{
    for (int i = 0; i < B.n; i++)
        for (int k = sx_card_find(&B.c[i], "X-SLYNX-LIST", 0); k >= 0; k = sx_card_find(&B.c[i], "X-SLYNX-LIST", k + 1)) {
            char *a = sx_vtext(B.c[i].p[k].value);
            int hit = a && !strcasecmp(sx_trim(a), id);
            free(a);
            if (hit)
                return i;
        }
    return -1;
}

static void group_ready(void *d)
{
    GR = *(Group *) d;                  /* its own copy: more may have come while the password was asked */
    free(d);
    SxTag tags[64];
    int nt = sx_tags(tags, 64);
    const SxTag *want = sx_tag_named(tags, nt, GR.tag);
    int changed = 0;
    for (int w = 0; w < GR.n; w++) {
        int list = !strncmp(GR.addr[w], "list:", 5);
        const char *id = list ? GR.addr[w] + 5 : GR.addr[w];
        int i = list ? book_find_list(id) : sx_book_find_email(&B, id);
        if (i < 0) {
            if (!GR.on)
                continue;
            SxCard *nc = sx_book_add(&B);   /* a new contact: name and address (or list) from the mail */
            if (!nc)
                continue;
            set_text(nc, "FN", *GR.name[w] ? GR.name[w] : id);
            char *ev = sx_vescape(id, 0);
            if (ev) {
                if (list)                   /* a mailing list (GitHub's repositories …): its List-Id */
                    sx_card_add(nc, "X-SLYNX-LIST", "", ev);
                else
                    sx_card_add(nc, "EMAIL", "TYPE=home", ev);     /* Private, as Add to contacts */
                free(ev);
            }
            i = list ? book_find_list(id) : sx_book_find_email(&B, id);
            if (i < 0)
                continue;
        }
        char names[32][128];
        int n = 0, had = 0;
        declared_names(&B.c[i], names, &n, 32);
        int k = 0;                          /* the tag (by its name or one it had) away, then back if on */
        for (int j = 0; j < n; j++) {
            const SxTag *t = sx_tag_named(tags, nt, names[j]);
            int same = want ? t == want : !strcasecmp(names[j], GR.tag);
            if (same) {
                had = 1;
                continue;
            }
            memcpy(names[k++], names[j], sizeof names[0]);
        }
        if (GR.on && k < 32)
            snprintf(names[k++], sizeof names[0], "%s", want ? want->name : GR.tag);
        if (had == GR.on)
            continue;                       /* as it was */
        card_set_tags(&B.c[i], names, k);
        sx_card_touch(&B.c[i]);
        changed = 1;
    }
    if (changed) {
        sx_book_sort(&B);
        book_save();                        /* the index anew: the list's colours */
    }
    if (GR.done)
        GR.done();
}

/* deleted tags (retired, lib/tags.c) off every card: a deleted tag is off the contacts too. Only when the
 * book is open (it is from the start with the keyring); saved once when anything changed */
void contacts_drop_retired(void)
{
    if (!B.open)
        return;
    SxTag gone[64];
    int ng = sx_tags_retired(gone, 64), changed = 0;
    if (!ng)
        return;
    SxTag live[64];
    int nl = sx_tags(live, 64);
    for (int i = 0; i < B.n; i++) {
        char names[32][128];
        int n = 0, k = 0;
        declared_names(&B.c[i], names, &n, 32);
        for (int j = 0; j < n; j++)
            if (sx_tag_named(live, nl, names[j]) || !sx_tag_named(gone, ng, names[j]))
                memcpy(names[k++], names[j], sizeof names[0]);
        if (k == n)
            continue;
        card_set_tags(&B.c[i], names, k);
        sx_card_touch(&B.c[i]);
        changed = 1;
    }
    if (changed)
        book_save();
}

void contacts_group(const char *const *addrs, const char *const *names, int n, const char *tag, int on,
                    void (*done)(void))
{
    GR.n = 0;
    for (int i = 0; i < n && GR.n < GROUP_MAX; i++) {
        if (!addrs[i] || (!strchr(addrs[i], '@') && strncmp(addrs[i], "list:", 5)))
            continue;
        int dup = 0;
        for (int k = 0; k < GR.n && !dup; k++)
            dup = !strcasecmp(GR.addr[k], addrs[i]);
        if (dup)
            continue;
        mail_copy(GR.addr[GR.n], sizeof GR.addr[0], addrs[i]);
        mail_copy(GR.name[GR.n], sizeof GR.name[0], names && names[i] ? names[i] : "");
        GR.n++;
    }
    mail_copy(GR.tag, sizeof GR.tag, tag);
    GR.on = on;
    GR.done = done;
    Group *g = GR.n ? malloc(sizeof *g) : NULL;
    if (g) {
        *g = GR;
        book_ready(group_ready, g);
    }
}

/* at the start, before the mailboxes read anything: the book open when the keyring has its key */
void contacts_start(void)
{
    book_quiet();
}

void contacts_forget(void)
{
    sx_book_close(&B);
    known_sync();
}

/* ---- the Contacts window ---- */
static struct {
    SxWindow *win;
    SxWidget *search, *list, *b_new, *b_import, *b_export, *b_dups, *note;
    SxWidget *why, *pw, *b_open;            /* when it isn't open: why, and its password */
    int *idx, ns;                           /* the rows' cards */
    char said[400];
} CW;

static SxWindow *parent_win(void)
{
    return CW.win ? CW.win : mail_window();
}

static void cw_say(const char *t)
{
    mail_copy(CW.said, sizeof CW.said, t ? t : "");
    if (CW.win)
        cw_fill();
}

static int card_matches(const SxCard *c, const char *q)
{
    if (!*q)
        return 1;
    char name[512];
    sx_card_name(c, name, sizeof name);
    if (sx_fold_contains(name, q))
        return 1;
    for (int i = 0; i < c->n; i++)
        if (!sx_card_is(&c->p[i], "UID") && !sx_card_is(&c->p[i], "REV") && !sx_card_is(&c->p[i], "X-SLYNX-NOT-DUP") &&
            sx_fold_contains(c->p[i].value, q))
            return 1;
    return 0;
}

static int n_dups(void)
{
    static int pairs[1000][2];
    return B.open ? sx_book_dups(&B, pairs, 1000) : 0;
}

static void cw_layout(SxWindow *w, void *d);

static void cw_fill(void)
{
    if (!CW.win)
        return;
    free(CW.idx);
    CW.idx = NULL;
    CW.ns = 0;
    int how = book_how();
    int locked = !B.open && how != SX_BOOK_NONE;
    if (locked) {
        sx_list_set_items(CW.list, NULL, 0, -1);
        if (how == SX_BOOK_PASSWORD && !*CW.said)
            sx_para_set(CW.why, _("The contact book has a password of its own."));
        else
            sx_para_set(CW.why, *CW.said ? CW.said : sx_book_why(B_WHY ? B_WHY : SX_BOOK_NO_KEY));
        sx_label_set(CW.note, "");
        sx_window_relayout(CW.win);
        return;
    }
    const char *q = sx_entry_get(CW.search);
    char **rows = calloc((size_t) B.n + 1, sizeof *rows);
    CW.idx = calloc((size_t) B.n + 1, sizeof *CW.idx);
    for (int i = 0; rows && CW.idx && i < B.n; i++) {
        if (!card_matches(&B.c[i], q))
            continue;
        char name[512], mail[256], tel[128];
        sx_card_name(&B.c[i], name, sizeof name);
        first_of(&B.c[i], "EMAIL", mail, sizeof mail);
        first_of(&B.c[i], "TEL", tel, sizeof tel);
        for (char *s = name; *s; s++)       /* a tab or newline would split the row */
            if (*s == '\t' || *s == '\n')
                *s = ' ';
        if (asprintf(&rows[CW.ns], "%s\t%s\t%s", name, mail, tel) < 0)
            break;
        CW.idx[CW.ns++] = i;
    }
    sx_list_set_items(CW.list, (const char *const *) rows, CW.ns, -1);
    for (int i = 0; rows && i < CW.ns; i++)
        free(rows[i]);
    free(rows);
    char t[600];
    if (*CW.said)
        mail_copy(t, sizeof t, CW.said);
    else if (B.n == 0)
        snprintf(t, sizeof t, "%s", _("No contacts yet: New… or Import… (Google: contacts.google.com → Export → vCard)."));
    else
        snprintf(t, sizeof t, ngettext("%d contact, sealed: %s Export is the backup.",
                                       "%d contacts, sealed: %s Export is the backup.", (unsigned long) B.n),
                 B.n, B.how == SX_BOOK_PASSWORD ? _("opened with its own password.") : _("its key is in the keyring."));
    sx_label_set(CW.note, t);
    int dups = n_dups();
    char b[80];
    snprintf(b, sizeof b, _("Duplicates (%d)"), dups);
    sx_button_set_text(CW.b_dups, b);
    sx_widget_show(CW.b_dups, dups > 0);
    sx_window_relayout(CW.win);
}

static void cw_search(SxWidget *w, void *d)
{
    (void) w, (void) d;
    CW.said[0] = 0;
    cw_fill();
}

static void cw_open_pw(SxWidget *w, void *d)
{
    (void) w, (void) d;
    const char *pw = sx_entry_get(CW.pw);
    if (!*pw)
        return;
    int ok = sx_book_open(&B, pw, &B_WHY);
    sx_entry_set(CW.pw, "");
    CW.said[0] = 0;
    if (ok)
        known_sync();
    else
        mail_copy(CW.said, sizeof CW.said, sx_book_why(B_WHY));
    cw_fill();
    sx_window_focus(CW.win, ok ? CW.search : CW.pw);
}

static void new_ready(void *d)
{
    (void) d;
    edit_open(-1, NULL, NULL);
}

static void cw_new(SxWidget *w, void *d)
{
    (void) w, (void) d;
    book_ready(new_ready, NULL);
}

static void cw_activate(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (row >= 0 && row < CW.ns)
        edit_open(CW.idx[row], NULL, NULL);
}

/* the picked rows' cards (by UID: the book may be sorted anew meanwhile) */
static int picked_uids(char (*out)[256], int max)
{
    int rows[4096], n = sx_list_picked(CW.list, rows, 4096), k = 0;
    for (int i = 0; i < n && k < max; i++)
        if (rows[i] >= 0 && rows[i] < CW.ns)
            uid_of(CW.idx[rows[i]], out[k++], 256);
    return k;
}

static char (*DEL)[256];
static int N_DEL;

static void delete_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button == 1) {
        int gone = 0;
        for (int i = 0; i < N_DEL; i++) {
            int c = find_uid(DEL[i]);
            if (c >= 0) {
                sx_book_remove(&B, c);
                gone++;
            }
        }
        if (gone && book_save()) {
            char t[120];
            snprintf(t, sizeof t, ngettext("%d contact deleted.", "%d contacts deleted.", (unsigned long) gone), gone);
            mail_copy(CW.said, sizeof CW.said, t);
        }
        cw_fill();
        dups_refresh();
    }
    free(DEL);
    DEL = NULL;
    N_DEL = 0;
}

static void cw_delete(void)
{
    free(DEL);
    DEL = calloc(4096, sizeof *DEL);
    N_DEL = DEL ? picked_uids(DEL, 4096) : 0;
    if (!N_DEL)
        return;
    char t[400], name[256] = "";
    int c = find_uid(DEL[0]);
    if (c >= 0)
        sx_card_name(&B.c[c], name, sizeof name);
    if (N_DEL == 1)
        snprintf(t, sizeof t, _("Delete %s from the contact book?"), name);
    else
        snprintf(t, sizeof t, ngettext("Delete %d contact from the contact book?",
                                       "Delete %d contacts from the contact book?", (unsigned long) N_DEL), N_DEL);
    static const char *B2[2];
    B2[0] = _("Cancel"), B2[1] = _("Delete");
    SxAskOpts o = { .select_to = -1, .danger = 1 };
    sx_ask_full(mail_app(), CW.win, _("Delete"), t, B2, 2, &o, delete_answer, NULL);
}

/* ---- Block: the picked cards' addresses on the spam list (their mail deleted as it comes) ----
 * only the addresses, never the domain; the cards stay unless "Delete the cards too" is ticked */
static char (*BLK)[256];
static int N_BLK;

static int card_has_email(int c)
{
    return c >= 0 && c < B.n && sx_card_find(&B.c[c], "EMAIL", 0) >= 0;
}

static void block_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) d;
    if (button == 1) {
        int people = 0, failed = 0, gone = 0;
        char last[256] = "";
        for (int i = 0; i < N_BLK; i++) {
            int c = find_uid(BLK[i]);
            if (!card_has_email(c))
                continue;
            for (int k = sx_card_find(&B.c[c], "EMAIL", 0); k >= 0; k = sx_card_find(&B.c[c], "EMAIL", k + 1)) {
                char *a = sx_vtext(B.c[c].p[k].value), *t = a ? sx_trim(a) : NULL;
                if (t && strchr(t, '@') && !store_spam_add(t))
                    failed++;
                free(a);
            }
            sx_card_name(&B.c[c], last, sizeof last);
            people++;
            if (ticked) {
                sx_book_remove(&B, c);
                gone++;
            }
        }
        char t[400];
        if (failed)
            snprintf(t, sizeof t, "%s", _("The spam list couldn't be written."));
        else if (people == 1)
            snprintf(t, sizeof t, gone ? _("%s is blocked and deleted from the book.")
                                       : _("%s is blocked: their mail is deleted as it comes."), last);
        else
            snprintf(t, sizeof t, ngettext("%d contact blocked.", "%d contacts blocked.", (unsigned long) people), people);
        if (gone)
            book_save();
        mail_copy(CW.said, sizeof CW.said, t);
        mail_spam_changed();
        cw_fill();
        if (gone)
            dups_refresh();
    }
    free(BLK);
    BLK = NULL;
    N_BLK = 0;
}

static void cw_block(void)
{
    free(BLK);
    BLK = calloc(4096, sizeof *BLK);
    int n = BLK ? picked_uids(BLK, 4096) : 0;
    N_BLK = 0;
    for (int i = 0; i < n; i++)             /* only the ones with an address */
        if (card_has_email(find_uid(BLK[i])))
            memmove(BLK[N_BLK++], BLK[i], sizeof *BLK);
    if (!N_BLK)
        return;
    char t[600], name[256] = "";
    sx_card_name(&B.c[find_uid(BLK[0])], name, sizeof name);
    if (N_BLK == 1)
        snprintf(t, sizeof t, _("Block %s? Mail from their addresses is deleted as it comes, from now on. "
                                "Their domain isn't blocked."), name);
    else
        snprintf(t, sizeof t, ngettext("Block %d contact? Mail from their addresses is deleted as it comes, from now on. "
                                       "Their domains aren't blocked.",
                                       "Block %d contacts? Mail from their addresses is deleted as it comes, from now on. "
                                       "Their domains aren't blocked.", (unsigned long) N_BLK), N_BLK);
    static const char *B2[2];
    B2[0] = _("Cancel"), B2[1] = _("Block");
    SxAskOpts o = { .select_to = -1, .danger = 1,
                    .tick = N_BLK == 1 ? _("Delete the card too") : _("Delete the cards too") };
    sx_ask_full(mail_app(), CW.win, _("Block"), t, B2, 2, &o, block_answer, NULL);
}

static void write_to_card(int c)
{
    int k = sx_card_find(&B.c[c], "EMAIL", 0);
    if (k < 0)
        return;
    char name[512], *a = sx_vtext(B.c[c].p[k].value), line[1024];
    sx_card_name(&B.c[c], name, sizeof name);
    to_line(name, a ? sx_trim(a) : "", line, sizeof line);
    free(a);
    compose_to(mail_box_for_new(), line);
}

static void cw_menu_pick(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    long what = (long) d;
    char u[1][256];
    if (!picked_uids(u, 1))
        return;
    int c = find_uid(u[0]);
    if (c < 0)
        return;
    if (what == 1)
        write_to_card(c);
    else if (what == 2)
        edit_open(c, NULL, NULL);
    else if (what == 4)
        cw_block();
    else
        cw_delete();
}

static void cw_row_menu(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (row < 0 || row >= CW.ns)
        return;
    int rows[4096], n = sx_list_picked(CW.list, rows, 4096);
    SxMenu *m = sx_menu_new(mail_app());
    if (n <= 1) {
        sx_menu_add(m, _("Write to…"), cw_menu_pick, (void *) 1L);
        if (sx_card_find(&B.c[CW.idx[row]], "EMAIL", 0) < 0)
            sx_menu_disable(m, 0);
        sx_menu_add(m, _("Edit…"), cw_menu_pick, (void *) 2L);
        sx_menu_add_separator(m);
    }
    char t[80];
    int mails = 0;
    for (int i = 0; i < n; i++)
        mails += rows[i] >= 0 && rows[i] < CW.ns && card_has_email(CW.idx[rows[i]]);
    if (n <= 1)
        mails = card_has_email(CW.idx[row]);
    snprintf(t, sizeof t, n > 1 ? _("Block %d…") : _("Block…"), n);
    sx_menu_add(m, t, cw_menu_pick, (void *) 4L);
    if (!mails)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    snprintf(t, sizeof t, n > 1 ? _("Delete %d…") : _("Delete…"), n);
    sx_menu_add(m, t, cw_menu_pick, (void *) 3L);
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- Export: a .vcf, readable by you only ---- */
static char (*EXP)[256];
static int N_EXP;

static void export_picked(SxApp *app, int code, const char *out, void *data)
{
    (void) app, (void) code, (void) data;
    char path[4096];
    snprintf(path, sizeof path, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*path || !B.open) {
        free(EXP);
        EXP = NULL;
        return;
    }
    const SxCard **v = calloc((size_t) B.n + 1, sizeof *v);
    int n = 0;
    for (int i = 0; v && i < B.n; i++) {
        char u[256];
        uid_of(i, u, sizeof u);
        int take = !EXP;
        for (int k = 0; EXP && k < N_EXP && !take; k++)
            take = !strcmp(EXP[k], u);
        if (take)
            v[n++] = &B.c[i];
    }
    char *text = v ? sx_vcard_write(v, n) : NULL;
    free(v);
    free(EXP);
    EXP = NULL;
    int fd = text ? open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    size_t len = text ? strlen(text) : 0, done = 0;
    while (fd >= 0 && done < len) {
        ssize_t w = write(fd, text + done, len - done);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            break;
        done += (size_t) w;
    }
    int ok = fd >= 0 && done == len && close(fd) == 0;
    if (fd >= 0 && !ok)
        close(fd);
    if (text) {
        sx_wipe(text, len);
        free(text);
    }
    char t[600];
    if (ok)
        snprintf(t, sizeof t, ngettext("%d contact written to %s (only you can read it).",
                                       "%d contacts written to %s (only you can read it).", (unsigned long) n), n, path);
    else
        snprintf(t, sizeof t, _("%s couldn't be written."), path);
    mail_copy(CW.said, sizeof CW.said, t);
    cw_fill();
}

static void export_go(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    free(EXP);
    EXP = NULL;
    N_EXP = 0;
    if (d) {                                /* the picked ones */
        EXP = calloc(4096, sizeof *EXP);
        N_EXP = EXP ? picked_uids(EXP, 4096) : 0;
    }
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "save", "contacts.vcf", (char *) (home ? home : "/"), NULL };
    if (sx_run_async(mail_app(), argv, NULL, NULL, 0, export_picked, NULL) < 0)
        cw_say(_("millerSX isn't there to choose a file."));
}

static void cw_export(SxWidget *w, void *d)
{
    (void) d;
    if (!B.open || B.n == 0)
        return;
    int rows[4096], n = sx_list_picked(CW.list, rows, 4096);
    SxMenu *m = sx_menu_new(mail_app());
    char t[120];
    snprintf(t, sizeof t, ngettext("All %d contact…", "All %d contacts…", (unsigned long) B.n), B.n);
    sx_menu_add(m, t, export_go, NULL);
    if (n > 1) {
        snprintf(t, sizeof t, _("The %d picked…"), n);
        sx_menu_add(m, t, export_go, (void *) 1L);
    }
    sx_menu_on_done(m, menu_free, NULL);
    int rx, ry;
    Window child;
    XTranslateCoordinates(mail_app()->dpy, w->win->win, mail_app()->root, w->x, w->y + w->h, &rx, &ry, &child);
    sx_menu_popup(m, rx, ry, 1);
}

/* ---- Import: a file, what it holds ticked, then into the book ---- */
static struct {
    SxWindow *win;
    SxWidget *say, *fold, *b_cancel, *b_go;
    SxCard *c;
    int n;
} IW;

static void iw_free(void)
{
    sx_cards_free(IW.c, IW.n);
    IW.c = NULL;
    IW.n = 0;
}

static void iw_count(void)
{
    int t = 0;
    for (int i = 0; i < sx_fold_count(IW.fold); i++)
        t += sx_fold_checked(IW.fold, i);
    char b[80];
    snprintf(b, sizeof b, ngettext("Import %d", "Import %d", (unsigned long) t), t);
    sx_button_set_text(IW.b_go, b);
    sx_widget_disable(IW.b_go, t == 0);
    sx_window_relayout(IW.win);
}

static void iw_tick(SxWidget *w, void *d)
{
    (void) w, (void) d;
    iw_count();
}

static void iw_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    IW.win = NULL;
    iw_free();
}

static void iw_cancel(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (IW.win)
        sx_window_close(IW.win);
}

static void iw_go(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (!B.open)
        return;
    int added = 0;
    for (int k = 0; k < sx_fold_count(IW.fold); k++)
        if (sx_fold_checked(IW.fold, k)) {
            int i = (int) (intptr_t) sx_fold_data(IW.fold, k);
            if (i >= 0 && i < IW.n && IW.c[i].n && sx_book_take(&B, &IW.c[i]))
                added++;
        }
    sx_book_sort(&B);
    char t[300];
    if (added && !book_save())
        snprintf(t, sizeof t, "%s", sx_book_why(B_WHY));
    else {
        int dups = n_dups();
        if (dups)
            snprintf(t, sizeof t, ngettext("%d contact came in. Some look like people already in the book: see Duplicates.",
                                           "%d contacts came in. Some look like people already in the book: see Duplicates.",
                                           (unsigned long) added), added);
        else
            snprintf(t, sizeof t, ngettext("%d contact came in.", "%d contacts came in.", (unsigned long) added), added);
    }
    mail_copy(CW.said, sizeof CW.said, t);
    sx_window_close(IW.win);
    cw_fill();
    dups_refresh();
}

static void iw_layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 7.5), ch = sx_control_height(a), tw = w->w - 2 * pad;
    int sh = sx_para_height(IW.say, tw);
    sx_widget_place(IW.say, pad, pad, tw, sh);
    int top = pad + sh + pad, bottom = w->h - pad - ch - pad;
    sx_widget_place(IW.fold, pad, top, tw, bottom - top);
    int bw, bh;
    sx_widget_size(IW.b_go, &bw, &bh);
    sx_widget_place(IW.b_go, w->w - pad - bw, w->h - pad - ch, bw, ch);
    int cw;
    sx_widget_size(IW.b_cancel, &cw, &bh);
    sx_widget_place(IW.b_cancel, w->w - 2 * pad - bw - cw, w->h - pad - ch, cw, ch);
}

static void iw_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static int in_book(const SxCard *c)
{
    for (int i = 0; i < B.n; i++)
        if (sx_card_same(&B.c[i], c))
            return 1;
    return 0;
}

static void iw_show(const char *file, int photos)
{
    if (IW.win)
        sx_window_close(IW.win);
    IW.win = sx_window_new(mail_app(), _("Import contacts"), 465, 480, 315, 270, iw_paint, NULL, NULL);
    IW.win->on_destroy = iw_gone;
    IW.say = sx_para_new(IW.win, "", SX_LABEL_NORMAL);
    IW.fold = sx_fold_new(IW.win);
    IW.b_cancel = sx_button_new(IW.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(IW.b_cancel, iw_cancel, NULL);
    IW.b_go = sx_button_new(IW.win, _("Import"), SX_BUTTON_ACCENT);
    sx_widget_on_change(IW.b_go, iw_go, NULL);
    int s_new = sx_fold_section(IW.fold, _("New")), s_have = -1, have = 0;
    for (int i = 0; i < IW.n; i++) {
        char name[512], mail[256], label[900];
        sx_card_name(&IW.c[i], name, sizeof name);
        first_of(&IW.c[i], "EMAIL", mail, sizeof mail);
        if (*mail && strcasecmp(mail, name))
            snprintf(label, sizeof label, "%s — %s", name, mail);
        else
            snprintf(label, sizeof label, "%s", name);
        int there = in_book(&IW.c[i]);
        if (there && s_have < 0)
            s_have = sx_fold_section(IW.fold, _("Already in the book (not ticked)"));
        have += there;
        sx_fold_item(IW.fold, there ? s_have : s_new, label, !there, (void *) (intptr_t) i);
    }
    sx_fold_on_select(IW.fold, iw_tick, NULL);
    char t[1400], p[300] = "";
    if (photos)
        snprintf(p, sizeof p, ngettext(" %d picture was left out: the contact book keeps none.",
                                       " %d pictures were left out: the contact book keeps none.", (unsigned long) photos),
                 photos);
    if (have)
        snprintf(t, sizeof t, ngettext("%s: %d contact found, %d of them already in the book.%s Tick who should come in.",
                                       "%s: %d contacts found, %d of them already in the book.%s Tick who should come in.",
                                       (unsigned long) IW.n), file, IW.n, have, p);
    else
        snprintf(t, sizeof t, ngettext("%s: %d contact found.%s Tick who should come in.",
                                       "%s: %d contacts found.%s Tick who should come in.", (unsigned long) IW.n),
                 file, IW.n, p);
    sx_para_set(IW.say, t);
    IW.win->layout = iw_layout;
    iw_count();
}

static void import_picked(SxApp *app, int code, const char *out, void *data)
{
    (void) app, (void) code, (void) data;
    char path[4096];
    snprintf(path, sizeof path, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*path || !B.open)
        return;
    FILE *f = fopen(path, "re");
    char *text = NULL;
    size_t len = 0;
    if (f) {
        size_t cap = 0;
        for (;;) {
            if (len + 65536 > cap) {
                if (cap > ((size_t) 64 << 20)) {   /* 64 MB: not a contact list */
                    free(text);
                    text = NULL;
                    break;
                }
                char *m = realloc(text, cap = cap ? cap * 2 : 131072);
                if (!m) {
                    free(text);
                    text = NULL;
                    break;
                }
                text = m;
            }
            size_t r = fread(text + len, 1, cap - len - 1, f);
            len += r;
            if (r == 0)
                break;
        }
        fclose(f);
    }
    if (!text) {
        char t[600];
        snprintf(t, sizeof t, _("%s can't be read."), path);
        cw_say(t);
        return;
    }
    text[len] = 0;
    iw_free();
    int photos = 0;
    if (strcasestr(text, "BEGIN:VCARD"))
        IW.n = sx_vcard_read(text, len, &IW.c, &photos);
    else
        IW.n = sx_contacts_csv(text, len, &IW.c);
    sx_wipe(text, len);
    free(text);
    if (IW.n == 0) {
        iw_free();
        cw_say(_("No contacts found in that file (a .vcf, or a .csv from Google or Outlook)."));
        return;
    }
    const char *base = strrchr(path, '/');
    iw_show(base ? base + 1 : path, photos);
}

static void import_ready(void *d)
{
    (void) d;
    const char *home = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (home ? home : "/"), NULL };
    if (sx_run_async(mail_app(), argv, NULL, NULL, 0, import_picked, NULL) < 0)
        cw_say(_("millerSX isn't there to choose a file."));
}

static void cw_import(SxWidget *w, void *d)
{
    (void) w, (void) d;
    CW.said[0] = 0;
    book_ready(import_ready, NULL);
}

/* ---- Duplicates: two that look like one person, side by side; Merge or Keep both ---- */
static struct {
    SxWindow *win;
    SxWidget *list, *a, *b, *say, *b_merge, *b_keep;
    int (*pairs)[2];
    int n;
    char ua[256], ub[256];                  /* the pair shown, by UID */
} DW;

/* a card as text to read: what's in it, in words */
static char *card_summary(const SxCard *c)
{
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    if (!f)
        return NULL;
    char name[512];
    sx_card_name(c, name, sizeof name);
    fprintf(f, "%s\n", name);
    static const struct { const char *prop, *label; } SHOW[] = {
        { "EMAIL", N_("Email") }, { "TEL", N_("Phone") }, { "ADR", N_("Address") }, { "ORG", N_("Organisation") },
        { "TITLE", N_("Job title") }, { "URL", N_("Website") }, { "BDAY", N_("Birthday") },
        { "ANNIVERSARY", N_("Anniversary") }, { "NOTE", N_("Note") },
    };
    for (size_t s = 0; s < sizeof SHOW / sizeof SHOW[0]; s++)
        for (int i = sx_card_find(c, SHOW[s].prop, 0); i >= 0; i = sx_card_find(c, SHOW[s].prop, i + 1)) {
            char type[32], v[1024] = "";
            sx_card_type(&c->p[i], type, sizeof type);
            if (!strcmp(SHOW[s].prop, "ADR") || !strcmp(SHOW[s].prop, "ORG")) {
                int parts = !strcmp(SHOW[s].prop, "ADR") ? 7 : 2;
                for (int p = 0; p < parts; p++) {
                    char one[256];
                    sx_vpart(c->p[i].value, p, one, sizeof one);
                    if (*one)
                        snprintf(v + strlen(v), sizeof v - strlen(v), "%s%s", *v ? ", " : "", one);
                }
            } else if (!strcmp(SHOW[s].prop, "BDAY") || !strcmp(SHOW[s].prop, "ANNIVERSARY")) {
                int y, m, d;
                if (sx_card_bday(c, SHOW[s].prop, &y, &m, &d)) {
                    if (y)
                        snprintf(v, sizeof v, "%04d-%02d-%02d", y, m, d);
                    else
                        snprintf(v, sizeof v, "%02d-%02d", m, d);
                }
            } else {
                char *t = sx_vtext(c->p[i].value);
                snprintf(v, sizeof v, "%s", t ? t : "");
                free(t);
            }
            const char *tw = !strcmp(type, "home") ? _("private") : !strcmp(type, "work") ? _("work")
                           : !strcmp(type, "cell") ? _("mobile") : !strcmp(type, "fax") ? _("fax") : type;
            if (*v)
                fprintf(f, "%s%s%s%s: %s\n", _(SHOW[s].label), *tw ? " (" : "", tw, *tw ? ")" : "", v);
        }
    int other = 0;
    for (int i = 0; i < c->n; i++) {
        int known = sx_card_is(&c->p[i], "FN") || sx_card_is(&c->p[i], "N") || sx_card_is(&c->p[i], "UID") ||
                    sx_card_is(&c->p[i], "REV") || sx_card_is(&c->p[i], "X-SLYNX-NOT-DUP");
        for (size_t s = 0; s < sizeof SHOW / sizeof SHOW[0]; s++)
            known |= sx_card_is(&c->p[i], SHOW[s].prop);
        other += !known;
    }
    if (other)
        fprintf(f, ngettext("and %d more line (kept as it is)\n", "and %d more lines (kept as they are)\n",
                            (unsigned long) other), other);
    fclose(f);
    return out;
}

static void dw_show(int row)
{
    if (row < 0 || row >= DW.n) {
        sx_textbox_set(DW.a, "");
        sx_textbox_set(DW.b, "");
        DW.ua[0] = DW.ub[0] = 0;
        sx_widget_disable(DW.b_merge, 1);
        sx_widget_disable(DW.b_keep, 1);
        return;
    }
    int a = DW.pairs[row][0], b = DW.pairs[row][1];
    uid_of(a, DW.ua, sizeof DW.ua);
    uid_of(b, DW.ub, sizeof DW.ub);
    char *ta = card_summary(&B.c[a]), *tb = card_summary(&B.c[b]);
    sx_textbox_set(DW.a, ta ? ta : "");
    sx_textbox_set(DW.b, tb ? tb : "");
    free(ta);
    free(tb);
    sx_widget_disable(DW.b_merge, 0);
    sx_widget_disable(DW.b_keep, 0);
}

static void dw_fill(int keep_row)
{
    if (!DW.win)
        return;
    free(DW.pairs);
    DW.pairs = calloc(1000, sizeof *DW.pairs);
    DW.n = DW.pairs && B.open ? sx_book_dups(&B, DW.pairs, 1000) : 0;
    char **rows = calloc((size_t) DW.n + 1, sizeof *rows);
    for (int i = 0; rows && i < DW.n; i++) {
        char a[256], b[256];
        sx_card_name(&B.c[DW.pairs[i][0]], a, sizeof a);
        sx_card_name(&B.c[DW.pairs[i][1]], b, sizeof b);
        if (asprintf(&rows[i], "%s  ↔  %s", a, b) < 0)
            rows[i] = NULL;
    }
    int sel = DW.n ? (keep_row < DW.n ? keep_row : DW.n - 1) : -1;
    sx_list_set_items(DW.list, (const char *const *) rows, DW.n, sel);
    for (int i = 0; rows && i < DW.n; i++)
        free(rows[i]);
    free(rows);
    char t[300];
    if (DW.n)
        snprintf(t, sizeof t, ngettext("%d pair looks like one person: an address in common, or the same name.",
                                       "%d pairs look like one person: an address in common, or the same name.",
                                       (unsigned long) DW.n), DW.n);
    else
        snprintf(t, sizeof t, "%s", _("No duplicates."));
    sx_para_set(DW.say, t);
    dw_show(sel);
    sx_window_relayout(DW.win);
}

static void dups_refresh(void)
{
    if (DW.win)                             /* only while its window is open */
        dw_fill(sx_list_get(DW.list));
}

static void dw_pick(SxWidget *w, void *d)
{
    (void) d;
    dw_show(sx_list_get(w));
}

static void dw_merge(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int a = find_uid(DW.ua), b = find_uid(DW.ub), row = sx_list_get(DW.list);
    if (a < 0 || b < 0 || a == b)
        return;
    if (B.c[b].n > B.c[a].n) {              /* into the fuller card */
        int t = a;
        a = b, b = t;
    }
    sx_card_merge(&B.c[a], &B.c[b]);
    sx_book_remove(&B, b);
    sx_book_sort(&B);
    book_save();
    dw_fill(row);
    cw_fill();
}

static void dw_keep(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int a = find_uid(DW.ua), b = find_uid(DW.ub), row = sx_list_get(DW.list);
    if (a < 0 || b < 0 || a == b)
        return;
    sx_card_not_dup(&B.c[a], &B.c[b]);
    book_save();
    dw_fill(row);
    cw_fill();
}

static void dw_layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 7.5), ch = sx_control_height(a), tw = w->w - 2 * pad;
    int sh = sx_para_height(DW.say, tw);
    sx_widget_place(DW.say, pad, pad, tw, sh);
    int y = pad + sh + pad, lh = (w->h - y - ch - 3 * pad) * 2 / 5;
    sx_widget_place(DW.list, 0, y, w->w, lh);
    y += lh + pad;
    int half = (tw - pad) / 2, th = w->h - y - ch - 2 * pad;
    sx_widget_place(DW.a, pad, y, half, th);
    sx_widget_place(DW.b, pad + half + pad, y, tw - half - pad, th);
    int bw, bh, kw;
    sx_widget_size(DW.b_merge, &bw, &bh);
    sx_widget_place(DW.b_merge, w->w - pad - bw, w->h - pad - ch, bw, ch);
    sx_widget_size(DW.b_keep, &kw, &bh);
    sx_widget_place(DW.b_keep, w->w - 2 * pad - bw - kw, w->h - pad - ch, kw, ch);
}

static void dw_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    DW.win = NULL;
    free(DW.pairs);
    DW.pairs = NULL;
    DW.n = 0;
}

static void cw_dups(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (DW.win) {
        XRaiseWindow(mail_app()->dpy, DW.win->win);
        return;
    }
    DW.win = sx_window_new(mail_app(), _("Duplicates"), 570, 465, 390, 315, iw_paint, NULL, NULL);
    DW.win->on_destroy = dw_gone;
    DW.say = sx_para_new(DW.win, "", SX_LABEL_NORMAL);
    DW.list = sx_list_new(DW.win, NULL, 0, -1);
    sx_widget_on_change(DW.list, dw_pick, NULL);
    DW.a = sx_textbox_new(DW.win, "", 8);
    DW.b = sx_textbox_new(DW.win, "", 8);
    sx_textbox_readonly(DW.a, 1);
    sx_textbox_readonly(DW.b, 1);
    sx_textbox_wrap(DW.a, 1);
    sx_textbox_wrap(DW.b, 1);
    DW.b_keep = sx_button_new(DW.win, _("Keep both"), SX_BUTTON_NORMAL);
    sx_widget_on_change(DW.b_keep, dw_keep, NULL);
    DW.b_merge = sx_button_new(DW.win, _("Merge"), SX_BUTTON_ACCENT);
    sx_widget_on_change(DW.b_merge, dw_merge, NULL);
    DW.win->layout = dw_layout;
    dw_fill(0);
}

/* ---- the Contacts window itself ---- */
static void cw_layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 7.5), ch = sx_control_height(a), tw = w->w - 2 * pad, x = w->w - pad, bw, bh;
    int locked = !B.open && book_how() != SX_BOOK_NONE;
    sx_widget_disable(CW.search, locked);
    SxWidget *right[] = { CW.b_export, CW.b_import, CW.b_new };
    for (int i = 0; i < 3; i++) {
        sx_widget_size(right[i], &bw, &bh);
        sx_widget_place(right[i], x - bw, pad, bw, ch);
        sx_widget_disable(right[i], locked || (right[i] == CW.b_export && B.n == 0));
        x -= bw + pad / 2;
    }
    int dups_w = 0;
    if (!locked) {
        sx_widget_size(CW.b_dups, &dups_w, &bh);
        sx_widget_place(CW.b_dups, x - dups_w, pad, dups_w, ch);
        x -= dups_w + pad;
    } else
        sx_widget_place(CW.b_dups, -sx_pt(a, 3750), 0, 10, 10);
    sx_widget_place(CW.search, pad, pad, x - pad > sx_pt(a, 90) ? x - pad : sx_pt(a, 90), ch);
    int nw, nh;
    sx_widget_size(CW.note, &nw, &nh);
    sx_widget_place(CW.note, pad, w->h - pad - nh, tw, nh);
    int top = pad + ch + pad, off = -sx_pt(a, 3750);
    if (locked) {
        int wh = sx_para_height(CW.why, tw);
        sx_widget_place(CW.why, pad, top + pad, tw, wh);
        int y = top + 2 * pad + wh;
        if (book_how() == SX_BOOK_PASSWORD) {
            int ow;
            sx_widget_size(CW.b_open, &ow, &bh);
            int fw = sx_pt(a, 225) < tw - ow - pad ? sx_pt(a, 225) : tw - ow - pad;
            sx_widget_place(CW.pw, pad, y, fw, ch);
            sx_widget_place(CW.b_open, pad + fw + pad / 2, y, ow, ch);
        } else {
            sx_widget_place(CW.pw, off, 0, 10, 10);
            sx_widget_place(CW.b_open, off, 0, 10, 10);
        }
        sx_widget_place(CW.list, off, 0, 10, 10);
        return;
    }
    sx_widget_place(CW.why, off, 0, 10, 10);
    sx_widget_place(CW.pw, off, 0, 10, 10);
    sx_widget_place(CW.b_open, off, 0, 10, 10);
    sx_widget_place(CW.list, 0, top, w->w, w->h - top - nh - 2 * pad);
}

static void cw_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    CW.win = NULL;
    free(CW.idx);
    CW.idx = NULL;
    CW.ns = 0;
}

static int cw_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) d;
    if (ks == XK_Delete && w->focus == CW.list && B.open) {
        cw_delete();
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_n || ks == XK_N)) {
        cw_new(NULL, NULL);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_f || ks == XK_F)) {
        sx_window_focus(CW.win, CW.search);
        return 1;
    }
    return 0;
}

void contacts_open(void)
{
    if (CW.win) {
        XRaiseWindow(mail_app()->dpy, CW.win->win);
        return;
    }
    CW.said[0] = 0;
    book_quiet();
    CW.win = sx_window_new(mail_app(), _("Contacts"), 540, 480, 345, 270, iw_paint, NULL, NULL);
    CW.win->on_destroy = cw_gone;
    CW.win->on_key = cw_key;
    CW.search = sx_entry_new(CW.win, "", _("Search"));
    sx_entry_live(CW.search, 1);
    sx_entry_clearable(CW.search, 1);
    sx_entry_search(CW.search, 1);
    sx_widget_on_change(CW.search, cw_search, NULL);
    CW.b_dups = sx_button_new(CW.win, _("Duplicates"), SX_BUTTON_NORMAL);
    sx_widget_tip(CW.b_dups, _("Cards that look like one person: merge them, or keep both"));
    sx_widget_on_change(CW.b_dups, cw_dups, NULL);
    CW.b_new = sx_button_new(CW.win, _("New…"), SX_BUTTON_ACCENT);
    sx_widget_tip(CW.b_new, _("A new contact (Ctrl+N)"));
    sx_widget_on_change(CW.b_new, cw_new, NULL);
    CW.b_import = sx_button_new(CW.win, _("Import…"), SX_BUTTON_NORMAL);
    sx_widget_tip(CW.b_import, _("Import .vcf, .csv"));
    sx_widget_on_change(CW.b_import, cw_import, NULL);
    CW.b_export = sx_button_new(CW.win, _("Export ▾"), SX_BUTTON_NORMAL);
    sx_widget_tip(CW.b_export, _("Export .vcf"));
    sx_widget_on_change(CW.b_export, cw_export, NULL);
    CW.list = sx_list_new(CW.win, NULL, 0, -1);
    const char *h[] = { _("Name"), _("Email"), _("Phone") };
    sx_list_headers(CW.list, h, 3);
    sx_list_multi(CW.list, 1);
    sx_list_on_activate(CW.list, cw_activate, NULL);
    sx_list_on_menu(CW.list, cw_row_menu, NULL);
    CW.why = sx_para_new(CW.win, "", SX_LABEL_NORMAL);
    CW.pw = sx_entry_new(CW.win, "", _("Password"));
    sx_entry_secret(CW.pw, 1);
    sx_widget_on_change(CW.pw, cw_open_pw, NULL);
    CW.b_open = sx_button_new(CW.win, _("Open"), SX_BUTTON_ACCENT);
    sx_widget_on_change(CW.b_open, cw_open_pw, NULL);
    CW.note = sx_label_new(CW.win, "", SX_LABEL_DIM);
    CW.win->layout = cw_layout;
    cw_fill();
    /* typing goes where it's wanted: the password while the book is closed, else the search */
    sx_window_focus(CW.win, !B.open && book_how() == SX_BOOK_PASSWORD ? CW.pw : CW.search);
}

/* ---- a card's window ---- */
enum { K_EMAIL, K_TEL, K_ADR, K_URL, K_KINDS };
static const char *const PROP[K_KINDS] = { "EMAIL", "TEL", "ADR", "URL" };
/* the types offered, and what they're written as ("" none: Other) */
static const char *const EMAIL_T[] = { N_("Private"), N_("Work"), N_("Other address") };   /* ADR too */
static const char *const EMAIL_V[] = { "home", "work", "" };
static const char *const TEL_T[] = { N_("Mobile"), N_("Private"), N_("Work"), N_("Fax"), N_("Other number") };
static const char *const TEL_V[] = { "cell", "home", "work", "fax", "" };

typedef struct {
    int kind;
    int orig;                               /* its line in the card when opened; -1 new */
    int type0;                              /* the type shown at the start (changed: TYPE written anew) */
    SxWidget *type, *e[5], *x;              /* ADR: street, postal code, city, region, country */
} Line;

#define MAX_LINES 64
static struct {
    SxWindow *win;
    SxScroll *scroll;
    char uid[256], rev[64];                 /* which card ("" a new one), and as it was opened */
    SxWidget *lab[8], *name, *given, *family, *org, *title, *bday, *anniv, *note;
    SxWidget *lab_tags, *tags;              /* its tags (= its groups): a button, its menu ticks them */
    SxTag tag[64];                          /* your tags, as the editor opened (and New tag… added) */
    int n_tag;
    unsigned char tag_on[64];
    char foreign[2048];                     /* CATEGORIES that are no tag of yours: kept as they are */
    SxWidget *head[K_KINDS], *add[K_KINDS];
    Line line[MAX_LINES];
    int nl;
    int gone[MAX_LINES], ngone;             /* lines of the card taken away (×) */
    SxWidget *say, *b_save, *b_cancel, *b_delete;
    int note_h;
    unsigned long long was;                 /* what its fields and tags said when it opened */
} EW;

static void ew_x(SxWidget *w, void *d);

static int type_index(int kind, const char *type)
{
    const char *const *v = kind == K_TEL ? TEL_V : EMAIL_V;
    int n = kind == K_TEL ? 5 : 3;
    for (int i = 0; i < n; i++)
        if (*v[i] && !strcmp(v[i], type))
            return i;
    return n - 1;                           /* Other */
}

static Line *line_new(int kind, int orig, const char *type, const char *const *vals)
{
    if (EW.nl >= MAX_LINES)
        return NULL;
    Line *l = &EW.line[EW.nl++];
    memset(l, 0, sizeof *l);
    l->kind = kind, l->orig = orig;
    if (kind != K_URL) {
        static const char *SHOWN[5];
        const char *const *t = kind == K_TEL ? TEL_T : EMAIL_T;
        int n = kind == K_TEL ? 5 : 3;
        for (int i = 0; i < n; i++)
            SHOWN[i] = _(t[i]);
        l->type0 = type_index(kind, type ? type : "");
        l->type = sx_dropdown_new(EW.win, SHOWN, n, l->type0);
    }
    static const char *HINT[5];
    HINT[0] = _("Street"), HINT[1] = _("Postal code"), HINT[2] = _("City"), HINT[3] = _("State, province, region"),
    HINT[4] = _("Country");
    int ne = kind == K_ADR ? 5 : 1;
    for (int i = 0; i < ne; i++)
        l->e[i] = sx_entry_new(EW.win, vals ? vals[i] : "", kind == K_ADR ? HINT[i]
                                                         : kind == K_EMAIL ? "name@example.org"
                                                         : kind == K_TEL ? "+43 660 1234567" : "https://");
    l->x = sx_button_new(EW.win, "", SX_BUTTON_NORMAL);
    sx_button_set_icon(l->x, "window-close", _("Take it away"));
    sx_widget_on_change(l->x, ew_x, l);
    return l;
}

static void ew_x(SxWidget *w, void *d)
{
    (void) w;
    Line *l = d;
    int i = (int) (l - EW.line);
    if (i < 0 || i >= EW.nl)
        return;
    if (l->orig >= 0 && EW.ngone < MAX_LINES)
        EW.gone[EW.ngone++] = l->orig;
    if (l->type)
        sx_widget_destroy(l->type);
    for (int k = 0; k < 5; k++)
        if (l->e[k])
            sx_widget_destroy(l->e[k]);
    sx_widget_destroy(l->x);
    memmove(&EW.line[i], &EW.line[i + 1], sizeof *EW.line * (size_t) (EW.nl - i - 1));
    EW.nl--;
    for (int k = i; k < EW.nl; k++)         /* the × buttons point at their line: moved with it */
        EW.line[k].x->data = &EW.line[k];
    sx_window_relayout(EW.win);
}

static void ew_add(SxWidget *w, void *d)
{
    (void) w;
    int kind = (int) (intptr_t) d;
    Line *l = line_new(kind, -1, kind == K_TEL ? "cell" : "home", NULL);
    sx_window_relayout(EW.win);
    if (l)
        sx_window_focus(EW.win, l->e[0]);
}

static void ew_layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 7.5), ch = sx_control_height(a), gap = pad / 2, lw = 0, bw, bh;
    for (int k = 0; k < 8; k++) {
        int x, h;
        sx_widget_size(EW.lab[k], &x, &h);
        if (x > lw)
            lw = x;
    }
    int sh;
    sx_widget_size(EW.say, &bw, &sh);
    int bottom = w->h - pad - ch - pad - sh - gap;
    sx_scroll_area(EW.scroll, 0, 0, w->w, bottom);
    int fx = pad + lw + pad, width = w->w - 2 * pad - sx_pt(a, 9);   /* room for the scroll bar */
    int fw = width - lw - pad, y = pad, k = 0;
    SxWidget *top[] = { EW.name, EW.given, EW.family, EW.org, EW.title };
    for (int i = 0; i < 5; i++, k++) {
        int x, h;
        sx_widget_size(EW.lab[k], &x, &h);
        sx_scroll_place(EW.scroll, EW.lab[k], pad, y + (ch - h) / 2, x, h);
        sx_scroll_place(EW.scroll, top[i], fx, y, fw, ch);
        y += ch + gap;
    }
    int tw = sx_pt(a, 82.5);                 /* the type's dropdown */
    for (int kind = 0; kind < K_KINDS; kind++) {
        y += pad;
        int hw, hh, aw;
        sx_widget_size(EW.head[kind], &hw, &hh);
        sx_scroll_place(EW.scroll, EW.head[kind], pad, y + (ch - hh) / 2, hw, hh);
        sx_widget_size(EW.add[kind], &aw, &bh);
        sx_scroll_place(EW.scroll, EW.add[kind], pad + width - aw, y, aw, ch);
        y += ch + gap;
        for (int i = 0; i < EW.nl; i++) {
            Line *l = &EW.line[i];
            if (l->kind != kind)
                continue;
            int x = pad, right = pad + width - ch;
            sx_scroll_place(EW.scroll, l->x, right, y, ch, ch);
            right -= gap;
            if (l->type) {
                sx_scroll_place(EW.scroll, l->type, x, y, tw, ch);
                x += tw + gap;
            }
            if (kind != K_ADR) {
                sx_scroll_place(EW.scroll, l->e[0], x, y, right - x, ch);
                y += ch + gap;
                continue;
            }
            sx_scroll_place(EW.scroll, l->e[0], x, y, right - x, ch);   /* street */
            y += ch + gap;
            int cw = sx_pt(a, 67.5), rest = right - x - cw - gap, half = (right - x - gap) / 2;
            sx_scroll_place(EW.scroll, l->e[1], x, y, cw, ch);           /* postal code, city */
            sx_scroll_place(EW.scroll, l->e[2], x + cw + gap, y, rest, ch);
            y += ch + gap;
            sx_scroll_place(EW.scroll, l->e[3], x, y, half, ch);         /* region, country */
            sx_scroll_place(EW.scroll, l->e[4], x + half + gap, y, right - x - half - gap, ch);
            y += ch + gap;
        }
    }
    y += pad;
    SxWidget *dates[] = { EW.bday, EW.anniv };
    for (int i = 0; i < 2; i++, k++) {
        int x, h;
        sx_widget_size(EW.lab[k], &x, &h);
        sx_scroll_place(EW.scroll, EW.lab[k], pad, y + (ch - h) / 2, x, h);
        sx_scroll_place(EW.scroll, dates[i], fx, y, fw < sx_pt(a, 165) ? fw : sx_pt(a, 165), ch);
        y += ch + gap;
    }
    int x, h;
    if (EW.tags) {                          /* its tags */
        int tw2;
        sx_widget_size(EW.lab_tags, &x, &h);
        sx_scroll_place(EW.scroll, EW.lab_tags, pad, y + (ch - h) / 2, x, h);
        sx_widget_size(EW.tags, &tw2, &h);
        sx_scroll_place(EW.scroll, EW.tags, fx, y, tw2 < fw ? tw2 : fw, ch);
        y += ch + gap;
    }
    sx_widget_size(EW.lab[k], &x, &h);
    sx_scroll_place(EW.scroll, EW.lab[k], pad, y + (ch - h) / 2, x, h);
    sx_scroll_place(EW.scroll, EW.note, fx, y, fw, EW.note_h);
    y += EW.note_h + pad;
    sx_scroll_content(EW.scroll, y);
    sx_widget_place(EW.say, pad, bottom + gap, w->w - 2 * pad, sh);
    sx_widget_size(EW.b_save, &bw, &bh);
    sx_widget_place(EW.b_save, w->w - pad - bw, w->h - pad - ch, bw, ch);
    int cw;
    sx_widget_size(EW.b_cancel, &cw, &bh);
    sx_widget_place(EW.b_cancel, w->w - 2 * pad - bw - cw, w->h - pad - ch, cw, ch);
    if (EW.b_delete) {
        sx_widget_size(EW.b_delete, &bw, &bh);
        sx_widget_place(EW.b_delete, pad, w->h - pad - ch, bw, ch);
    }
}

static void ew_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    memset(&EW, 0, sizeof EW);
}

/* ---- its tags ---- */
static void ew_tags_shown(void)
{
    char t[600] = "";
    size_t k = 0;
    for (int i = 0; i < EW.n_tag; i++)
        if (EW.tag_on[i] && k + strlen(EW.tag[i].name) + 3 < sizeof t)
            k += (size_t) snprintf(t + k, sizeof t - k, "%s%s", k ? ", " : "", EW.tag[i].name);
    sx_button_set_text(EW.tags, k ? t : _("None"));
    if (EW.note)                            /* built: laid out anew (the button's width) */
        sx_window_relayout(EW.win);
}

static void ew_tag_pick(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int i = (int) (intptr_t) d;
    if (i >= 0 && i < EW.n_tag)
        EW.tag_on[i] = !EW.tag_on[i];
    ew_tags_shown();
}

static void ew_tag_named(int button, const char *text, void *d)
{
    (void) d;
    if (button != 1 || !text || !EW.win)
        return;
    SxTag all[64], nt;                      /* the file as it is now (slynxmail may have made one meanwhile) */
    int n = sx_tags(all, 64);
    char nm[200];
    snprintf(nm, sizeof nm, "%s", text);
    text = sx_trim(nm);
    const SxTag *had = sx_tag_named(all, n, text);
    if (had && strcasecmp(had->name, text)) {   /* one it had before: said, nothing made */
        char say[400];
        snprintf(say, sizeof say, _("%s is an old name of %s: take another one."), text, had->name);
        sx_label_set(EW.say, say);
        return;
    }
    if (!had) {
        if (n >= 64 || !sx_tag_make(mail_app(), all, n, text, &nt))
            return;
        all[n++] = nt;
        if (!sx_tags_save(mail_app(), all, n, NULL, 0)) {
            sx_label_set(EW.say, _("Couldn't save the tags (~/.config/slynx/tags)."));
            return;
        }
        had = &all[n - 1];
    }
    sx_label_set(EW.say, "");
    unsigned char on[64] = { 0 };           /* the ticks carried over to the list as it is now */
    for (int i = 0; i < n; i++)
        for (int k = 0; k < EW.n_tag; k++)
            if (EW.tag_on[k] && !strcmp(EW.tag[k].key, all[i].key))
                on[i] = 1;
    on[had - all] = 1;
    memcpy(EW.tag, all, sizeof *all * (size_t) n);
    memcpy(EW.tag_on, on, sizeof on);
    EW.n_tag = n;
    ew_tags_shown();
}

static void ew_tag_new(SxMenu *m, int item, void *d)
{
    (void) m, (void) item, (void) d;
    const char *b[] = { _("Cancel"), _("Make it") };
    sx_ask_text(mail_app(), EW.win, _("New tag"), _("Its name (its colour comes by itself; slynxsys → Programs → "
                                                   "slynxmail changes it):"), "", -1, b, 2, ew_tag_named, NULL);
}

static void ew_menu_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void ew_tags_menu(SxWidget *w, void *d)
{
    (void) d;
    SxMenu *m = sx_menu_new(mail_app());
    for (int i = 0; i < EW.n_tag; i++)
        sx_menu_add_check(m, EW.tag[i].name, EW.tag_on[i], ew_tag_pick, (void *) (intptr_t) i);
    if (EW.n_tag)
        sx_menu_add_separator(m);
    sx_menu_add(m, _("New tag…"), ew_tag_new, NULL);
    sx_menu_on_done(m, ew_menu_done, NULL);
    int rx, ry;
    Window child;
    XTranslateCoordinates(w->win->app->dpy, w->win->win, w->win->app->root, w->x, w->y + w->h, &rx, &ry, &child);
    sx_menu_popup(m, rx, ry, 1);
}

/* CATEGORIES anew: your ticked tags (by their names now), then the others as they were */
static void ew_tags_save(SxCard *card)
{
    char v[4096] = "";
    size_t k = 0;
    for (int pass = 0; pass < 2; pass++) {
        const char *s = EW.foreign;
        for (int i = 0; pass == 0 ? i < EW.n_tag : *s != 0; i++) {
            char one[128];
            if (pass == 0) {
                if (!EW.tag_on[i])
                    continue;
                snprintf(one, sizeof one, "%s", EW.tag[i].name);
            } else {
                size_t l = strcspn(s, "\n");
                snprintf(one, sizeof one, "%.*s", (int) l, s);
                s += l + (s[l] == '\n');
            }
            for (const char *c = one; *c && k + 4 < sizeof v; c++) {   /* "," and "\" escaped (vCard) */
                if (c == one && k)
                    v[k++] = ',';
                if (*c == ',' || *c == '\\')
                    v[k++] = '\\';
                v[k++] = *c;
            }
            v[k] = 0;
        }
    }
    while (sx_card_find(card, "CATEGORIES", 0) >= 0)
        sx_card_drop(card, "CATEGORIES");
    if (*v)
        sx_card_add(card, "CATEGORIES", "", v);
}

static unsigned long long ew_now(void)
{
    unsigned long long h = sx_window_typed(EW.win) + (unsigned long long) EW.ngone * 31 + (unsigned long long) EW.nl;
    for (int i = 0; i < EW.n_tag; i++)
        h = (h ^ EW.tag_on[i]) * 1099511628211ull;
    return h;
}

static void ew_leave_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button == 1 && EW.win)
        sx_window_close(EW.win);
}

static void ew_close(SxWindow *w, void *d)  /* its ×: asked when something was changed (Cancel isn't) */
{
    (void) d;
    if (ew_now() == EW.was) {
        sx_window_close(w);
        return;
    }
    const char *b[] = { _("Keep editing"), _("Close without saving") };
    SxAskOpts o = { .select_to = -1, .danger = 1 };
    sx_ask_full(mail_app(), w, _("Not saved"), _("What you changed here isn't saved."), b, 2, &o, ew_leave_answer, NULL);
}

static void ew_cancel(SxWidget *w, void *d)
{
    (void) w, (void) d;
    sx_window_close(EW.win);
}

static void ew_say(const char *t)
{
    sx_label_set(EW.say, t);
    sx_window_relayout(EW.win);
}

/* "1985-04-12", "12.04.1985", "04-12", "--04-12", "" → the vCard date ("" none); 0 not a date */
static int date_in(const char *in, char *out, size_t n)
{
    char s[64];
    snprintf(s, sizeof s, "%s", in);
    sx_trim(s);
    *out = 0;
    if (!*s)
        return 1;
    int y = 0, m = 0, d = 0;
    char c1, c2;
    if (sscanf(s, "%d%c%d%c%d", &y, &c1, &m, &c2, &d) == 5 && c1 == '-' && c2 == '-' && y > 999)
        ;
    else if (sscanf(s, "%d.%d.%d", &d, &m, &y) == 3 && y > 999)
        ;
    else if (sscanf(s, "--%d-%d", &m, &d) == 2 || (sscanf(s, "%d-%d", &m, &d) == 2 && !strchr(s + 1, '.')))
        y = 0;
    else
        return 0;
    static const int DAYS[] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12 || d < 1 || d > DAYS[m - 1] || (y && (y < 1800 || y > 2200)))
        return 0;
    if (y)
        snprintf(out, n, "%04d%02d%02d", y, m, d);
    else
        snprintf(out, n, "--%02d%02d", m, d);
    return 1;
}

static void date_shown(const SxCard *c, const char *what, char *out, size_t n)
{
    int y, m, d;
    *out = 0;
    if (c && sx_card_bday(c, what, &y, &m, &d)) {
        if (y)
            snprintf(out, n, "%04d-%02d-%02d", y, m, d);
        else
            snprintf(out, n, "%02d-%02d", m, d);
    }
}

/* params with TYPE=type instead of the TYPE they had (others kept); "" type: none */
static char *with_type(const char *params, const char *type)
{
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    if (!f)
        return NULL;
    int any = 0;
    if (*type) {
        fprintf(f, "TYPE=%s", type);
        any = 1;
    }
    const char *s = params;
    while (*s) {
        size_t len = strcspn(s, ";");
        if (len && strncasecmp(s, "TYPE=", 5)) {
            fprintf(f, "%s%.*s", any ? ";" : "", (int) len, s);
            any = 1;
        }
        s += len;
        if (*s)
            s++;
    }
    fclose(f);
    return out;
}

/* the one line of that kind: set to text (escaped as structured or not), or away when "" */
static void set_one(SxCard *c, const char *name, const char *value)
{
    int i = sx_card_find(c, name, 0);
    if (!*value) {
        if (i >= 0)
            sx_card_drop(c, name);
        return;
    }
    if (i < 0) {
        sx_card_add(c, name, "", value);
        return;
    }
    char *v = strdup(value);
    if (v) {
        free(c->p[i].value);
        c->p[i].value = v;
    }
}

static void set_text(SxCard *c, const char *name, const char *text)
{
    char *v = sx_vescape(text, 0);
    set_one(c, name, v ? v : "");
    free(v);
}

/* a structured value: the parts given (NULL: kept from old); all n of them (N, ADR: the standard
 * wants every place there), or trim: none after the last with something in it (ORG) */
static char *parts_join(const char *old, const char *const *parts, int n, int trim)
{
    char *out = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&out, &len);
    if (!f)
        return NULL;
    int last = -1;                          /* nothing after the last part with something in it */
    char keep[8][512];
    for (int p = 0; p < n; p++) {
        if (parts[p])
            snprintf(keep[p], sizeof keep[p], "%s", parts[p]);
        else
            sx_vpart(old ? old : "", p, keep[p], sizeof keep[p]);
        if (*keep[p])
            last = p;
    }
    for (int p = 0; last >= 0 && p < (trim ? last + 1 : n); p++) {
        char *e = sx_vescape(keep[p], 1);
        fprintf(f, "%s%s", p ? ";" : "", e ? e : "");
        free(e);
    }
    fclose(f);
    if (last < 0) {
        free(out);
        return strdup("");
    }
    return out;
}

static int by_desc(const void *x, const void *y)
{
    return *(const int *) y - *(const int *) x;
}

static void ew_save(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (!B.open)
        return;
    char name[512], given[256], family[256], org[256], title[256], bday[32], anniv[32];
    snprintf(name, sizeof name, "%s", sx_entry_get(EW.name));
    snprintf(given, sizeof given, "%s", sx_entry_get(EW.given));
    snprintf(family, sizeof family, "%s", sx_entry_get(EW.family));
    snprintf(org, sizeof org, "%s", sx_entry_get(EW.org));
    snprintf(title, sizeof title, "%s", sx_entry_get(EW.title));
    sx_trim(name), sx_trim(given), sx_trim(family), sx_trim(org), sx_trim(title);
    if (!date_in(sx_entry_get(EW.bday), bday, sizeof bday) || !date_in(sx_entry_get(EW.anniv), anniv, sizeof anniv)) {
        ew_say(_("A date as 1985-04-12, 12.04.1985, or 04-12 without the year."));
        return;
    }
    int has_addr = 0;
    for (int i = 0; i < EW.nl; i++) {
        const char *v = sx_entry_get(EW.line[i].e[0]);
        if (EW.line[i].kind == K_EMAIL && *v && !strchr(v, '@')) {
            ew_say(_("An email address needs an @."));
            sx_window_focus(EW.win, EW.line[i].e[0]);
            return;
        }
        has_addr |= (EW.line[i].kind == K_EMAIL || EW.line[i].kind == K_TEL) && *v;
    }
    if (!*name && !*given && !*family && !*org && !has_addr) {
        ew_say(_("A name, or an address or a number at least."));
        return;
    }
    int c = *EW.uid ? find_uid(EW.uid) : -1;
    if (*EW.uid && c >= 0) {                /* changed meanwhile (merged, …): its lines moved */
        int r = sx_card_find(&B.c[c], "REV", 0);
        if (strcmp(r >= 0 ? B.c[c].p[r].value : "", EW.rev)) {
            ew_say(_("This contact was changed meanwhile (merged?): close this window and open it again."));
            return;
        }
    }
    SxCard *card = c >= 0 ? &B.c[c] : sx_book_add(&B);
    if (!card)
        return;
    int ldrop[MAX_LINES * 2], nd = 0;
    for (int i = 0; i < EW.ngone; i++)
        ldrop[nd++] = EW.gone[i];
    int nadd = 0;
    struct { int kind; char *params, *value; } add[MAX_LINES];
    for (int i = 0; i < EW.nl; i++) {
        Line *l = &EW.line[i];
        char *value = NULL;
        if (l->kind == K_ADR) {
            const char *parts[7] = { NULL, NULL, sx_entry_get(l->e[0]), sx_entry_get(l->e[2]), sx_entry_get(l->e[3]),
                                     sx_entry_get(l->e[1]), sx_entry_get(l->e[4]) };
            value = parts_join(l->orig >= 0 ? card->p[l->orig].value : NULL, parts, 7, 0);
        } else {
            char t[1024];
            snprintf(t, sizeof t, "%s", sx_entry_get(l->e[0]));
            value = sx_vescape(sx_trim(t), 0);
        }
        if (!value)
            continue;
        int typ = l->type ? sx_dropdown_get(l->type) : -1;
        const char *tv = typ < 0 ? "" : l->kind == K_TEL ? TEL_V[typ] : EMAIL_V[typ];
        if (l->orig >= 0) {
            if (!*value) {
                ldrop[nd++] = l->orig;
                free(value);
                continue;
            }
            free(card->p[l->orig].value);
            card->p[l->orig].value = value;
            if (l->type && typ != l->type0) {
                char *p = with_type(card->p[l->orig].params, tv);
                if (p) {
                    free(card->p[l->orig].params);
                    card->p[l->orig].params = p;
                }
            }
        } else if (*value && nadd < MAX_LINES) {
            char params[64] = "";
            if (*tv)
                snprintf(params, sizeof params, "TYPE=%s", tv);
            add[nadd].kind = l->kind, add[nadd].params = strdup(params), add[nadd++].value = value;
        } else
            free(value);
    }
    /* lines taken away: from the last, so the ones before keep their places. Now, before the
     * one-of-a-kind lines below change: those may drop a line, and every place counted is from
     * the card as it was opened */
    qsort(ldrop, (size_t) nd, sizeof *ldrop, by_desc);
    for (int i = 0; i < nd; i++)
        if (!i || ldrop[i] != ldrop[i - 1])
            sx_card_drop_at(card, ldrop[i]);
    /* the one-of-a-kind lines */
    if (!*name) {                           /* no name given: made from the parts */
        snprintf(name, sizeof name, "%s%s%s", given, *given && *family ? " " : "", family);
        if (!*name)
            snprintf(name, sizeof name, "%s", org);
    }
    set_text(card, "FN", name);
    int ni = sx_card_find(card, "N", 0);
    const char *np[5] = { family, given, NULL, NULL, NULL };
    char *nv = parts_join(ni >= 0 ? card->p[ni].value : NULL, np, 5, 0);
    set_one(card, "N", nv ? nv : "");
    free(nv);
    int oi = sx_card_find(card, "ORG", 0);
    const char *op[2] = { org, NULL };
    char *ov = *org || oi >= 0 ? parts_join(oi >= 0 ? card->p[oi].value : NULL, op, 2, 1) : NULL;
    set_one(card, "ORG", *org && ov ? ov : "");
    free(ov);
    set_text(card, "TITLE", title);
    set_one(card, "BDAY", bday);
    set_one(card, "ANNIVERSARY", anniv);
    set_text(card, "NOTE", sx_textbox_get(EW.note));
    ew_tags_save(card);
    for (int i = 0; i < nadd; i++) {
        sx_card_add(card, PROP[add[i].kind], add[i].params ? add[i].params : "", add[i].value);
        free(add[i].params);
        free(add[i].value);
    }
    sx_card_touch(card);
    sx_book_sort(&B);
    if (book_save()) {
        CW.said[0] = 0;
        cw_fill();
        dups_refresh();
        sx_window_close(EW.win);
    } else
        ew_say(sx_book_why(B_WHY));
}

static void ew_delete_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button != 1 || !EW.win)
        return;
    int c = find_uid(EW.uid);
    if (c >= 0) {
        sx_book_remove(&B, c);
        book_save();
        cw_fill();
        dups_refresh();
    }
    sx_window_close(EW.win);
}

static void ew_delete(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char t[700];
    snprintf(t, sizeof t, _("Delete %s from the contact book?"), sx_entry_get(EW.name));
    static const char *B2[2];
    B2[0] = _("Cancel"), B2[1] = _("Delete");
    SxAskOpts o = { .select_to = -1, .danger = 1 };
    sx_ask_full(mail_app(), EW.win, _("Delete"), t, B2, 2, &o, ew_delete_answer, NULL);
}

static void ew_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

/* card: its index (-1 a new one, with addr and name in it when given) */
static void edit_open(int card, const char *addr, const char *name)
{
    if (EW.win) {                           /* one at a time: the open one first */
        XRaiseWindow(mail_app()->dpy, EW.win->win);
        ew_say(_("Save or cancel this one first."));
        return;
    }
    const SxCard *c = card >= 0 && card < B.n ? &B.c[card] : NULL;
    char shown[512] = "";
    if (c)
        sx_card_name(c, shown, sizeof shown);
    EW.win = sx_window_new(mail_app(), c ? shown : _("A new contact"), 450, 540, 345, 315, ew_paint, NULL, NULL);
    EW.win->on_destroy = ew_gone;
    EW.win->on_close = ew_close;
    EW.scroll = sx_scroll_new(EW.win);
    if (c) {
        uid_of(card, EW.uid, sizeof EW.uid);
        int r = sx_card_find(c, "REV", 0);
        snprintf(EW.rev, sizeof EW.rev, "%s", r >= 0 ? c->p[r].value : "");
    }
    static const char *const LAB[8] = { N_("Name"), N_("First name"), N_("Last name"), N_("Organisation"),
                                        N_("Job title"), N_("Birthday"), N_("Anniversary"), N_("Note") };
    for (int k = 0; k < 8; k++)
        EW.lab[k] = sx_label_new(EW.win, _(LAB[k]), SX_LABEL_NORMAL);
    char fn[512] = "", given[256] = "", family[256] = "", org[256] = "", title[256] = "", note[4096] = "";
    if (c) {
        first_of(c, "FN", fn, sizeof fn);
        int i = sx_card_find(c, "N", 0);
        if (i >= 0) {
            sx_vpart(c->p[i].value, 1, given, sizeof given);
            sx_vpart(c->p[i].value, 0, family, sizeof family);
        }
        if ((i = sx_card_find(c, "ORG", 0)) >= 0)
            sx_vpart(c->p[i].value, 0, org, sizeof org);
        first_of(c, "TITLE", title, sizeof title);
        first_of(c, "NOTE", note, sizeof note);
    } else if (name && strcasecmp(name, addr ? addr : ""))
        snprintf(fn, sizeof fn, "%s", name);
    EW.name = sx_entry_new(EW.win, fn, _("as it is shown"));
    EW.given = sx_entry_new(EW.win, given, "");
    EW.family = sx_entry_new(EW.win, family, "");
    EW.org = sx_entry_new(EW.win, org, "");
    EW.title = sx_entry_new(EW.win, title, "");
    static const char *const HEAD[K_KINDS] = { N_("Email"), N_("Phone"), N_("Address"), N_("Website") };
    static const char *const ADD[K_KINDS] = { N_("Add an address"), N_("Add a number"), N_("Add an address"),
                                              N_("Add a website") };
    for (int k = 0; k < K_KINDS; k++) {
        EW.head[k] = sx_label_new(EW.win, _(HEAD[k]), SX_LABEL_BOLD);
        EW.add[k] = sx_button_new(EW.win, "+", SX_BUTTON_NORMAL);
        sx_widget_tip(EW.add[k], _(ADD[k]));
        sx_widget_on_change(EW.add[k], ew_add, (void *) (intptr_t) k);
    }
    if (c)
        for (int i = 0; i < c->n; i++)
            for (int k = 0; k < K_KINDS; k++) {
                if (!sx_card_is(&c->p[i], PROP[k]))
                    continue;
                char type[32], v[5][512];
                sx_card_type(&c->p[i], type, sizeof type);
                if (k == K_ADR) {           /* street, postal code, city, region, country (vCard's 2 5 3 4 6) */
                    sx_vpart(c->p[i].value, 2, v[0], sizeof v[0]);
                    sx_vpart(c->p[i].value, 5, v[1], sizeof v[1]);
                    sx_vpart(c->p[i].value, 3, v[2], sizeof v[2]);
                    sx_vpart(c->p[i].value, 4, v[3], sizeof v[3]);
                    sx_vpart(c->p[i].value, 6, v[4], sizeof v[4]);
                } else {
                    char *t = sx_vtext(c->p[i].value);
                    snprintf(v[0], sizeof v[0], "%s", t ? t : "");
                    free(t);
                }
                const char *vals[5] = { v[0], v[1], v[2], v[3], v[4] };
                line_new(k, i, type, vals);
            }
    else if (addr && *addr) {
        const char *vals[1] = { addr };
        line_new(K_EMAIL, -1, "home", vals);
    }
    char bd[32], an[32];
    date_shown(c, "BDAY", bd, sizeof bd);
    date_shown(c, "ANNIVERSARY", an, sizeof an);
    EW.bday = sx_entry_new(EW.win, bd, _("1985-04-12, or 04-12"));
    EW.anniv = sx_entry_new(EW.win, an, _("1985-04-12, or 04-12"));
    EW.n_tag = sx_tags(EW.tag, 64);         /* its tags: yours ticked, the others kept aside */
    {
        static SxTag gone[64];
        int ng = sx_tags_retired(gone, 64);
        char ct[2048];
        if (c)
            card_tags(c, ct, sizeof ct);
        else
            *ct = 0;
        size_t fk = 0;
        for (const char *s = ct; *s;) {
            size_t l = strcspn(s, "\n");
            char one[128];
            snprintf(one, sizeof one, "%.*s", (int) l, s);
            const SxTag *t = sx_tag_named(EW.tag, EW.n_tag, one);
            if (t)
                EW.tag_on[t - EW.tag] = 1;
            else if (*one && !sx_tag_named(gone, ng, one) && fk + l + 2 < sizeof EW.foreign)   /* deleted: away */
                fk += (size_t) snprintf(EW.foreign + fk, sizeof EW.foreign - fk, "%s\n", one);
            s += l + (s[l] == '\n');
        }
    }
    EW.lab_tags = sx_label_new(EW.win, _("Tags"), SX_LABEL_NORMAL);
    EW.tags = sx_button_new(EW.win, _("None"), SX_BUTTON_NORMAL);
    sx_widget_tip(EW.tags, _("Mail from this contact shows these tags (slynxmail)"));
    sx_widget_on_change(EW.tags, ew_tags_menu, NULL);
    ew_tags_shown();
    EW.note = sx_textbox_new(EW.win, note, 4);
    sx_textbox_wrap(EW.note, 1);
    EW.note_h = sx_textbox_row_height(EW.note) * 4 + 2 * sx_pt(mail_app(), 4.5);
    EW.say = sx_label_new(EW.win, "", SX_LABEL_DIM);
    EW.b_save = sx_button_new(EW.win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(EW.b_save, ew_save, NULL);
    EW.b_cancel = sx_button_new(EW.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(EW.b_cancel, ew_cancel, NULL);
    if (c) {
        EW.b_delete = sx_button_new(EW.win, _("Delete"), SX_BUTTON_DANGER);
        sx_widget_on_change(EW.b_delete, ew_delete, NULL);
    }
    EW.win->layout = ew_layout;
    sx_window_relayout(EW.win);
    EW.was = ew_now();
    sx_window_focus(EW.win, EW.name);
}
