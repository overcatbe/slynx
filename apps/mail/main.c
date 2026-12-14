/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmail: your mail, simple (apps/mail). Every mailbox and every folder in one list, newest
 * first, no conversations; filtered by mailbox, folder, unread, and searched (sender, receiver,
 * subject). A mail opens under the list as text (HTML made text, nothing fetched from the web);
 * its attachments saved into Downloads. Right click: trash it (Del: into the Trash folder), delete now
 * (Shift+Del: no trash, gone on the server, asked first), or
 * spam: deleted now, and that sender's mail is deleted as it comes from then on.
 *
 * Each mailbox has its own settings window (Mailboxes ▾), its passwords in the keyring; Thunderbird's
 * IMAP mailboxes come in with one click, passwords too when Thunderbird has no primary password.
 * Each mailbox syncs in a thread of its own (imap.c) into the cache (store.c), so the list is there
 * at once on start, and offline. */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include <ctype.h>
#include <pthread.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <X11/keysym.h>

#define SHOW_MAX 5000               /* rows in the list at most: search for older ones */

typedef struct {
    Folder f[MAIL_FOLDERS];
    int nf;
    Head *h[MAIL_FOLDERS];
    int nh[MAIL_FOLDERS];
    unsigned gen;                   /* its worker's (0: none runs) */
    char state[240];                /* what it does now, or what went wrong */
    int error;
    int need_pw;                    /* no password anywhere: it's asked for (one window at a time) */
    SxWindow *settings;
} Box;

typedef struct {
    short a, f;
    int i;                          /* in M.box[a].h[f] */
    unsigned uid;                   /* which mail (picked again after a new list) */
} Ref;

/* the folder filter's entries: a use, or a folder by its name (one mailbox chosen) */
typedef struct {
    int use;                        /* -1 all folders */
    char name[512];
} FolderPick;

static struct {
    SxApp *app;
    SxWindow *win;
    Account acc[MAIL_ACCOUNTS];
    int na;
    Box box[MAIL_ACCOUNTS];
    int pipe[2];
    SxWidget *pick_tag;                     /* the tag filter (its tick in slynxsys), else hidden */
    SxWidget *pick_box, *pick_folder, *unread, *search, *b_refresh, *b_boxes, *b_write, *b_trash, *b_contacts;
    char trash_icon[32], trash_tip[160];    /* the cat as last set (set again only when it changes) */
    SxWidget *b_reply, *b_reply_all, *b_forward, *b_html, *b_html_full;   /* over the mail shown */
    SxWidget *list, *grip, *subject, *head, *atts, *body, *status;
    SxWidget *empty, *b_import, *b_add;
    FolderPick fp[MAIL_FOLDERS + 8];
    int nfp;
    Ref *ref;
    int nref, capref, total;
    char **items;
    int n_items;
    int sort_col, sort_desc;
    int cur_a, cur_f;
    unsigned cur_uid;
    char *cur_raw;
    Mail cur;
    int have_cur;
    double split;                   /* the list's share of the height under the top row */
    int split_from, list_top, list_bottom;
    int rule_x, rule_y, rule_w;             /* the line under a mail's header (Date), across its column */
    int rebuild_at;
    int box_col;                            /* the list has its Mailbox column (-1: not set yet) */
    char said[300];                 /* a message of ours in the status line (saved, imported) */
    time_t started;                 /* new mail is what arrives after this (not the first sync's) */
    unsigned told[MAIL_ACCOUNTS];   /* each inbox: the newest mail looked at for a notification */
} M;

static void rebuild(void);
static void show_current(void);
static void reader_clear(void);
static void trash_update(void);
static void settings_open(int i);

/* ---- small things ---- */
static void downloads_dir(char *out, size_t n)
{
    const char *h = getenv("HOME");
    snprintf(out, n, "%s/Downloads", h ? h : ".");
    char p[700], l[500];
    const char *x = getenv("XDG_CONFIG_HOME");
    if (x && *x)
        snprintf(p, sizeof p, "%s/user-dirs.dirs", x);
    else
        snprintf(p, sizeof p, "%s/.config/user-dirs.dirs", h ? h : ".");
    FILE *f = fopen(p, "r");
    while (f && fgets(l, sizeof l, f)) {    /* XDG_DOWNLOAD_DIR="$HOME/Downloads" */
        if (strncmp(l, "XDG_DOWNLOAD_DIR=\"", 18))
            continue;
        char *v = l + 18;
        v[strcspn(v, "\"")] = 0;
        if (!strncmp(v, "$HOME", 5))
            snprintf(out, n, "%s%s", h ? h : "", v + 5);
        else if (*v == '/')
            snprintf(out, n, "%s", v);
        break;
    }
    if (f)
        fclose(f);
}

static void menu_free(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

/* the header over a mail (From, To, Cc, Date): quiet, selectable, its addresses links */
static void head_set(const char *t)
{
    sx_textbox_set(M.head, t);
    sx_textbox_dim_from(M.head, 0);
}

static Head *head_of(const Ref *r)
{
    return &M.box[r->a].h[r->f][r->i];
}

static void when(time_t t, char *out, size_t n)
{
    time_t now = time(NULL);
    struct tm a, b;
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    if (!t)
        snprintf(out, n, "?");
    else if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday)
        strftime(out, n, "%H:%M", &a);
    else if (a.tm_year == b.tm_year)
        strftime(out, n, "%e %b", &a);
    else
        strftime(out, n, "%e %b %Y", &a);
    if (*out == ' ')
        memmove(out, out + 1, strlen(out));
}

static void cut(const char *s, int chars, char *out, size_t n)  /* at most chars characters, … */
{
    size_t o = 0;
    int c = 0;
    for (const char *p = s; *p && o + 4 < n; p++) {
        if (((unsigned char) *p & 0xc0) != 0x80 && ++c > chars) {
            memcpy(out + o, "…", 3);
            o += 3;
            break;
        }
        out[o++] = *p;
    }
    out[o] = 0;
}

static void status(void)
{
    char s[600] = "";
    static char seen[300];                  /* the answer to what you just did comes first, a while */
    static time_t said_at;
    if (strcmp(seen, M.said)) {
        mail_copy(seen, sizeof seen, M.said);
        said_at = time(NULL);
    }
    if (*M.said && time(NULL) - said_at < 15)
        mail_copy(s, sizeof s, M.said);
    for (int i = 0; i < M.na && !*s; i++)
        if (M.box[i].error && *M.box[i].state)
            mail_copy(s, sizeof s, M.box[i].state);
    for (int i = 0; i < M.na && !*s; i++)
        if (*M.box[i].state)
            mail_copy(s, sizeof s, M.box[i].state);
    if (!*s && *M.said)
        mail_copy(s, sizeof s, M.said);
    if (!*s && M.na) {
        if (M.total > M.nref)
            snprintf(s, sizeof s, _("%d mails; the newest %d shown (search for older ones)."), M.total, M.nref);
        else
            snprintf(s, sizeof s, ngettext("%d mail.", "%d mails.", (unsigned long) M.total), M.total);
    }
    sx_label_set(M.status, s);
}

/* ---- the cache into memory ---- */
static void load_folder(int a, int f)
{
    store_heads_free(M.box[a].h[f], M.box[a].nh[f]);
    unsigned v;
    M.box[a].h[f] = store_heads_read(&M.acc[a], M.box[a].f[f].name, &M.box[a].nh[f], &v);
}

static void load_box(int a)
{
    Box *b = &M.box[a];
    for (int f = 0; f < b->nf; f++) {
        store_heads_free(b->h[f], b->nh[f]);
        b->h[f] = NULL;
        b->nh[f] = 0;
    }
    b->nf = store_folders_read(&M.acc[a], b->f, MAIL_FOLDERS);
    for (int f = 0; f < b->nf; f++)
        load_folder(a, f);
}

static void unload_box(int a)
{
    Box *b = &M.box[a];
    for (int f = 0; f < b->nf; f++)
        store_heads_free(b->h[f], b->nh[f]);
    memset(b->h, 0, sizeof b->h);
    memset(b->nh, 0, sizeof b->nh);
    b->nf = 0;
}

/* ---- the filters ---- */
static const char *use_name(int use)
{
    switch (use) {
    case USE_INBOX: return _("Inbox");
    case USE_SENT: return _("Sent");
    case USE_DRAFTS: return _("Drafts");
    case USE_ARCHIVE: return _("Archive");
    case USE_JUNK: return _("Junk");
    case USE_TRASH: return _("Trash");
    }
    return "";
}

static void fill_pickers(void)
{
    int pb = sx_dropdown_get(M.pick_box), pf = sx_dropdown_get(M.pick_folder);
    char keep[512] = "";
    static int first = 1;
    int keep_use = first ? USE_INBOX : -1;  /* at the start: the inboxes */
    first = 0;
    if (pf >= 0 && pf < M.nfp)
        keep_use = M.fp[pf].use, mail_copy(keep, sizeof keep, M.fp[pf].name);
    const char *boxes[MAIL_ACCOUNTS + 1];
    boxes[0] = _("All mailboxes");
    for (int i = 0; i < M.na; i++)
        boxes[i + 1] = M.acc[i].name;
    if (pb < 0 || pb > M.na)
        pb = 0;
    sx_dropdown_set_items(M.pick_box, boxes, M.na + 1, pb);
    M.nfp = 0;
    M.fp[M.nfp].use = -1, *M.fp[M.nfp++].name = 0;
    static const int USES[] = { USE_INBOX, USE_SENT, USE_DRAFTS, USE_ARCHIVE, USE_JUNK, USE_TRASH };
    for (size_t u = 0; u < sizeof USES / sizeof USES[0]; u++)
        M.fp[M.nfp].use = USES[u], *M.fp[M.nfp++].name = 0;
    if (pb > 0) {                           /* one mailbox: its other folders by name too */
        Box *b = &M.box[pb - 1];
        for (int f = 0; f < b->nf && M.nfp < (int) (sizeof M.fp / sizeof M.fp[0]); f++)
            if (b->f[f].use == USE_NONE) {
                M.fp[M.nfp].use = USE_NONE;
                mail_copy(M.fp[M.nfp++].name, sizeof M.fp[0].name, b->f[f].name);
            }
    }
    const char *names[MAIL_FOLDERS + 8];
    int sel = 0;
    for (int i = 0; i < M.nfp; i++) {
        if (M.fp[i].use == -1)
            names[i] = _("All folders");
        else if (M.fp[i].use != USE_NONE)
            names[i] = use_name(M.fp[i].use);
        else {
            names[i] = M.fp[i].name;        /* its readable name, from the mailbox's list */
            Box *b = &M.box[pb - 1];
            for (int f = 0; f < b->nf; f++)
                if (!strcmp(b->f[f].name, M.fp[i].name))
                    names[i] = b->f[f].shown;
        }
        if (M.fp[i].use == keep_use && !strcmp(M.fp[i].name, keep))
            sel = i;
    }
    sx_dropdown_set_items(M.pick_folder, names, M.nfp, sel);
}

/* ---- your tags (lib/tags.c) are groups: a tag on a mail is a group on its sender,
 * on their contact card; every mail from them shows their groups' colours. The tags also go onto
 * their mails on the server as IMAP keywords, so other mail programs see them ---- */
#define TAGS_MAX 64
static SxTag TAGS[TAGS_MAX], RETIRED[TAGS_MAX];     /* yours; deleted ones (off every mail) */
static int N_TAGS, N_RETIRED;

static void sender_of(const char *from, char *name, size_t nn, char *addr, size_t an);

/* who a mail is from, for its groups: a mailing list's mail its list ("list:" and the id inside its
 * List-Id's <>, lower case; the name before them), else the sender's address */
static void sender_key(const Head *h, char *name, size_t nn, char *key, size_t kn)
{
    const char *l = h->list;
    if (l && *l && strcmp(l, LIST_UNKNOWN)) {
        const char *lt = strchr(l, '<'), *gt = lt ? strchr(lt, '>') : NULL;
        char id[400];
        if (lt && gt && gt > lt + 1)
            snprintf(id, sizeof id, "%.*s", (int) (gt - lt - 1), lt + 1);
        else
            snprintf(id, sizeof id, "%s", l);
        for (char *c = id; *c; c++)
            *c = (char) tolower((unsigned char) *c);
        snprintf(key, kn, "list:%s", sx_trim(id));
        char nm[300];
        snprintf(nm, sizeof nm, "%.*s", (int) (lt ? (size_t) (lt - l) : strlen(l)), l);
        snprintf(name, nn, "%s", *sx_trim(nm) ? sx_trim(nm) : key + 5);
        return;
    }
    sender_of(h->from, name, nn, key, kn);
}

static void tags_read(void)
{
    N_TAGS = sx_tags(TAGS, TAGS_MAX);
    N_RETIRED = sx_tags_retired(RETIRED, TAGS_MAX);
    static const char *names[TAGS_MAX + 1];
    names[0] = _("Every tag");
    for (int i = 0; i < N_TAGS; i++)
        names[i + 1] = TAGS[i].name;
    if (M.pick_tag) {
        int was = sx_dropdown_get(M.pick_tag);
        sx_dropdown_set_items(M.pick_tag, names, N_TAGS + 1, was > N_TAGS ? 0 : was < 0 ? 0 : was);
        sx_widget_show(M.pick_tag, N_TAGS > 0);    /* the picker comes with your first tag */
    }
}

static int kw_has(const char *kw, const char *key)
{
    size_t kl = strlen(key);
    for (const char *s = kw ? kw : ""; *s;) {
        while (*s == ' ')
            s++;
        size_t l = strcspn(s, " ");
        if (l == kl && !strncasecmp(s, key, kl))
            return 1;
        s += l;
    }
    return 0;
}

/* tag i on this mail: its sender is in that group (contact_tags: the sender's, contacts_tags) */
static int tag_on(int a, const Head *h, int i, const char *contact_tags)
{
    (void) a, (void) h;
    for (const char *s = contact_tags; s && *s;) {
        size_t l = strcspn(s, "\n");
        char one[128];
        snprintf(one, sizeof one, "%.*s", (int) l, s);
        const SxTag *t = *one ? sx_tag_named(TAGS, N_TAGS, one) : NULL;
        if (t && t == &TAGS[i])
            return 1;
        s += l + (s[l] == '\n');
    }
    return 0;
}

static void contact_tags_of(const Head *h, char *out, size_t n)
{
    char name[200], addr[420];
    sender_key(h, name, sizeof name, addr, sizeof addr);
    if (!contacts_tags(addr, out, n))
        *out = 0;
}

/* a tag's key onto (on) or off every mail from these senders, each folder in one go; shown at once */
static void keywords_sync(const char *key, int on, char senders[][420], int ns)
{
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++) {
            unsigned *uids = NULL;
            int n = 0, cap = 0;
            for (int i = 0; i < M.box[a].nh[f]; i++) {
                Head *h = &M.box[a].h[f][i];
                if (kw_has(h->kw, key) == on)
                    continue;
                char name[200], addr[420];
                sender_key(h, name, sizeof name, addr, sizeof addr);
                int mine = !senders;
                for (int k = 0; senders && k < ns && !mine; k++)
                    mine = !strcasecmp(senders[k], addr);
                if (!mine)
                    continue;
                if (n == cap) {
                    unsigned *m = realloc(uids, sizeof *m * (size_t) (cap = cap ? cap * 2 : 64));
                    if (!m)
                        break;
                    uids = m;
                }
                uids[n++] = h->uid;
                char kw[1024];
                store_kw_with(h->kw, key, on, kw, sizeof kw);
                store_head_set(h, h->from, h->to, h->subject, h->msgid, kw, h->list);
            }
            if (n)
                imap_tag(a, M.box[a].f[f].name, f, uids, n, key, on);
            free(uids);
        }
}

/* at every new list, one pass: a group member's mail that hasn't its tags as keywords yet gets them
 * (new mail from them); a deleted tag's key goes; per folder and tag, one command */
static void tags_sync(void)
{
    if (!N_TAGS && !N_RETIRED)
        return;
    if (N_RETIRED)                          /* deleted tags off the cards (saved only when one had it) */
        contacts_drop_retired();
    int nk = N_TAGS + N_RETIRED;
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++) {
            int nh = M.box[a].nh[f];
            if (!nh)
                continue;
            int *at = malloc(sizeof *at * (size_t) nh * (size_t) (nk + N_TAGS));   /* per key (and off): heads */
            unsigned *uids = malloc(sizeof *uids * (size_t) nh);
            int *cnt = calloc((size_t) (nk + N_TAGS), sizeof *cnt);   /* nk + t: tag t off a contact's mail */
            if (!at || !uids || !cnt) {
                free(at), free(uids), free(cnt);
                return;
            }
            for (int i = 0; i < nh; i++) {
                Head *h = &M.box[a].h[f][i];
                for (int r = 0; r < N_RETIRED; r++)
                    if (kw_has(h->kw, RETIRED[r].key))
                        at[(size_t) (N_TAGS + r) * (size_t) nh + (size_t) cnt[N_TAGS + r]++] = i;
                char ct[2048], name[200], addr[420];
                sender_key(h, name, sizeof name, addr, sizeof addr);
                if (!contacts_tags(addr, ct, sizeof ct))
                    continue;                   /* not a contact (or the book is shut): left as it is */
                for (int t = 0; t < N_TAGS; t++) {
                    int want = tag_on(a, h, t, ct), has = kw_has(h->kw, TAGS[t].key);
                    if (want && !has)
                        at[(size_t) t * (size_t) nh + (size_t) cnt[t]++] = i;
                    else if (!want && has)      /* out of the group (its card changed): off the mail */
                        at[(size_t) (nk + t) * (size_t) nh + (size_t) cnt[nk + t]++] = i;
                }
            }
            for (int k = 0; k < nk + N_TAGS; k++) {
                if (!cnt[k])
                    continue;
                const char *key = k < N_TAGS ? TAGS[k].key : k < nk ? RETIRED[k - N_TAGS].key : TAGS[k - nk].key;
                int on = k < N_TAGS;
                const int *ix = &at[(size_t) k * (size_t) nh];
                for (int x = 0; x < cnt[k]; x++) {      /* shown in the heads at once */
                    Head *h = &M.box[a].h[f][ix[x]];
                    char kw[1024];
                    uids[x] = h->uid;
                    store_kw_with(h->kw, key, on, kw, sizeof kw);
                    store_head_set(h, h->from, h->to, h->subject, h->msgid, kw, h->list);
                }
                imap_tag(a, M.box[a].f[f].name, f, uids, cnt[k], key, on);
            }
            free(at), free(uids), free(cnt);
        }
}

static int wanted(int a, int f, const Head *h)
{
    int pb = sx_dropdown_get(M.pick_box), pf = sx_dropdown_get(M.pick_folder);
    if (pb > 0 && a != pb - 1)
        return 0;
    if (pf > 0 && pf < M.nfp) {
        const FolderPick *p = &M.fp[pf];
        if (p->use != USE_NONE && M.box[a].f[f].use != p->use)
            return 0;
        if (p->use == USE_NONE && strcmp(M.box[a].f[f].name, p->name))
            return 0;
    }
    if (h->flags & F_DELETED)
        return 0;
    if (sx_check_get(M.unread) && (h->flags & F_SEEN))
        return 0;
    const char *q = sx_entry_get(M.search);
    if (q && *q && !sx_fold_contains(h->from, q) && !sx_fold_contains(h->subject, q) && !sx_fold_contains(h->to, q))
        return 0;
    int pt = M.pick_tag && N_TAGS ? sx_dropdown_get(M.pick_tag) : 0;
    if (pt > 0 && pt <= N_TAGS) {           /* only the mails with this tag (by hand or by their sender) */
        char ct[2048];
        contact_tags_of(h, ct, sizeof ct);
        if (!tag_on(a, h, pt - 1, ct))
            return 0;
    }
    return 1;
}

static int cmp_ref(const void *x, const void *y)
{
    const Head *a = head_of(x), *b = head_of(y);
    int r = 0;
    switch (M.sort_col) {
    case 0: r = (int) (a->flags & F_SEEN) - (int) (b->flags & F_SEEN); break;
    case 2: {
        char wa[300], wb[300];
        mime_who(a->from, wa, sizeof wa);
        mime_who(b->from, wb, sizeof wb);
        r = strcasecmp(wa, wb);
        break;
    }
    case 3: r = strcasecmp(M.acc[((const Ref *) x)->a].name, M.acc[((const Ref *) y)->a].name); break;
    case 4: r = strcasecmp(a->subject, b->subject); break;
    }
    if (!r)                                 /* newest first, as the date column is by default */
        r = a->date > b->date ? -1 : a->date < b->date;
    else if (M.sort_desc)
        r = -r;
    if (M.sort_col == 1 && M.sort_desc)     /* the date clicked the other way: oldest first */
        r = -r;
    return r;
}

/* the unread mails in every mailbox's inbox: the number on slynxmail's tray icon (tray.c) */
static void unread_publish(void)
{
    long n = 0;
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++)
            if (M.box[a].f[f].use == USE_INBOX)
                for (int i = 0; i < M.box[a].nh[f]; i++)
                    n += !(M.box[a].h[f][i].flags & (F_SEEN | F_DELETED));
    mail_tray_unread(M.app, n);
}

static void rebuild_now(SxApp *app, void *d)
{
    (void) app, (void) d;
    M.rebuild_at = 0;
    unread_publish();
    tags_sync();
    /* what's picked (more than one): picked again in the new list (a sync comes while you pick) */
    static Ref keep[SHOW_MAX];
    int nk = 0;
    {
        static int rows[SHOW_MAX];
        int n = M.list ? sx_list_picked(M.list, rows, SHOW_MAX) : 0;
        for (int i = 0; n > 1 && i < n; i++)
            if (rows[i] >= 0 && rows[i] < M.n_items)
                keep[nk++] = M.ref[rows[i]];
    }
    M.nref = 0;
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++)
            for (int i = 0; i < M.box[a].nh[f]; i++) {
                if (!wanted(a, f, &M.box[a].h[f][i]))
                    continue;
                if (M.nref == M.capref) {
                    int nc = M.capref ? M.capref * 2 : 4096;
                    Ref *p = realloc(M.ref, sizeof *p * (size_t) nc);
                    if (!p)
                        goto full;
                    M.ref = p;
                    M.capref = nc;
                }
                M.ref[M.nref++] = (Ref) { (short) a, (short) f, i, M.box[a].h[f][i].uid };
            }
full:
    qsort(M.ref, (size_t) M.nref, sizeof *M.ref, cmp_ref);
    M.total = M.nref;
    if (M.nref > SHOW_MAX)
        M.nref = SHOW_MAX;
    for (int i = 0; i < M.n_items; i++)
        free(M.items[i]);
    free(M.items);
    /* the Mailbox column only with all mailboxes (one chosen: every row says the same) */
    int all_boxes = sx_dropdown_get(M.pick_box) <= 0 && M.na > 1;
    if (all_boxes != M.box_col) {
        M.box_col = all_boxes;
        const char *h5[] = { "", _("Date"), _("From"), _("Mailbox"), _("Subject") };
        const char *h4[] = { "", _("Date"), _("From"), _("Subject") };
        sx_list_headers(M.list, all_boxes ? h5 : h4, all_boxes ? 5 : 4);
    }
    M.items = calloc((size_t) M.nref + 1, sizeof *M.items);
    M.n_items = 0;
    int sel = -1;
    for (int i = 0; M.items && i < M.nref; i++) {
        const Head *h = head_of(&M.ref[i]);
        char d[40], who[200], subj[400], box[64];
        when(h->date, d, sizeof d);
        char w[300];
        mime_who(M.box[M.ref[i].a].f[M.ref[i].f].use == USE_SENT || M.box[M.ref[i].a].f[M.ref[i].f].use == USE_DRAFTS
                 ? h->to : h->from, w, sizeof w);
        cut(w, 34, who, sizeof who);
        cut(*h->subject ? h->subject : _("(no subject)"), 160, subj, sizeof subj);
        cut(M.acc[M.ref[i].a].name, 22, box, sizeof box);
        const char *mark = h->flags & F_SEEN ? "" : "●";   /* unread; important: the list's star mark */
        int r = all_boxes ? asprintf(&M.items[i], "%s\t%s\t%s\t%s\t%s", mark, d, who, box, subj)
                          : asprintf(&M.items[i], "%s\t%s\t%s\t%s", mark, d, who, subj);
        if (r < 0)
            break;
        M.n_items++;
        if (M.have_cur && M.ref[i].a == M.cur_a && M.ref[i].f == M.cur_f && h->uid == M.cur_uid)
            sel = i;
    }
    sx_list_set_items(M.list, (const char *const *) M.items, M.n_items, sel);
    {                                       /* on hover: ☆ important, ⊘ spam, the bin: trash it */
        static const char *const ICONS[] = { "starred", "action-unavailable", "user-trash" };
        const char *tips[] = { _("Important (star)"), _("Spam: delete it, and its sender's mail from now on"),
                               _("Trash it") };
        for (int i = 0; i < M.n_items; i++) {
            sx_list_row_actions(M.list, i, ICONS, tips, 3);
            if (head_of(&M.ref[i])->flags & F_FLAGGED)
                sx_list_row_mark(M.list, i, SX_MARK_STAR);
        }
        for (int i = 0; N_TAGS && i < M.n_items; i++) {     /* its tags: the row washed in their colours */
            const Head *h = head_of(&M.ref[i]);
            char ct[2048];
            contact_tags_of(h, ct, sizeof ct);
            XRenderColor c[4];
            int nc = 0;
            for (int t = 0; t < N_TAGS && nc < 4; t++)
                if (tag_on(M.ref[i].a, h, t, ct)) {
                    unsigned rgb = (unsigned) strtoul(TAGS[t].colour + 1, NULL, 16);
                    c[nc++] = (XRenderColor) { (unsigned short) (((rgb >> 16) & 0xff) * 257),
                                               (unsigned short) (((rgb >> 8) & 0xff) * 257),
                                               (unsigned short) ((rgb & 0xff) * 257), 0xffff };
                }
            if (nc)
                sx_list_row_tint(M.list, i, c, nc);
        }
    }
    for (int k = 0; k < nk; k++)            /* few picked, many rows: a search each */
        for (int i = 0; i < M.n_items; i++)
            if (M.ref[i].uid == keep[k].uid && M.ref[i].a == keep[k].a && M.ref[i].f == keep[k].f) {
                sx_list_pick(M.list, i, 1);
                break;
            }
    if (M.have_cur && sel < 0)              /* its mail isn't in the list now (filtered, gone): away */
        reader_clear();
    static int had = -1;                    /* the first mailbox came, or the last went: laid out anew */
    if ((had == 0) != (M.na == 0))
        sx_window_relayout(M.win);
    had = M.na;
    sx_widget_show(M.empty, M.na == 0);
    sx_widget_show(M.b_import, M.na == 0);
    sx_widget_show(M.b_add, M.na == 0);
    trash_update();
    status();
}

static void rebuild(void)                   /* now: the rows point into the heads just read */
{
    rebuild_now(M.app, NULL);
}

/* ---- the mail shown ---- */
static void reader_clear(void)
{
    mime_free(&M.cur);
    free(M.cur_raw);
    M.cur_raw = NULL;
    M.have_cur = 0;
    sx_label_set(M.subject, "");
    head_set("");
    sx_list_set_items(M.atts, NULL, 0, -1);
    sx_widget_show(M.atts, 0);
    sx_textbox_set(M.body, "");
    sx_window_relayout(M.win);
}

void mail_people(void (*fn)(const char *list, int sent, void *d), void *d)
{
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++) {
            int use = M.box[a].f[f].use;
            if (use == USE_JUNK || use == USE_TRASH)
                continue;
            for (int i = 0; i < M.box[a].nh[f]; i++)
                fn(use == USE_SENT ? M.box[a].h[f][i].to : M.box[a].h[f][i].from, use == USE_SENT, d);
        }
}

static Head *cur_head(void)
{
    if (!M.have_cur)
        return NULL;
    Box *b = &M.box[M.cur_a];
    for (int i = 0; i < b->nh[M.cur_f]; i++)
        if (b->h[M.cur_f][i].uid == M.cur_uid)
            return &b->h[M.cur_f][i];
    return NULL;
}

static void show_current(void)
{
    Head *h = cur_head();
    if (!h)
        return;
    Account *a = &M.acc[M.cur_a];
    const char *folder = M.box[M.cur_a].f[M.cur_f].name;
    mime_free(&M.cur);
    free(M.cur_raw);
    size_t n = 0;
    M.cur_raw = store_mail_read(a, folder, M.cur_uid, &n);
    sx_label_set(M.subject, *h->subject ? h->subject : _("(no subject)"));
    if (!M.cur_raw) {                       /* not here yet: fetched, shown when it comes */
        char d[80];
        when(h->date, d, sizeof d);
        char t[2200];
        snprintf(t, sizeof t, "%s %s\n%s %s", _("From:"), h->from, _("Date:"), d);
        head_set(t);
        sx_textbox_set(M.body, _("Loading…"));
        sx_list_set_items(M.atts, NULL, 0, -1);
        sx_widget_show(M.atts, 0);
        imap_fetch(M.cur_a, folder, M.cur_f, M.cur_uid);
        sx_window_relayout(M.win);
        return;
    }
    mime_parse(M.cur_raw, n, &M.cur);
    char t[6000], d[80];
    struct tm tm;
    localtime_r(&h->date, &tm);
    strftime(d, sizeof d, "%a %-d %b %Y, %H:%M", &tm);
    int o = snprintf(t, sizeof t, "%s %s\n%s %s", _("From:"), M.cur.from, _("To:"), M.cur.to);
    if (*M.cur.cc)
        o += snprintf(t + o, sizeof t - (size_t) o, "\n%s %s", _("Cc:"), M.cur.cc);
    snprintf(t + o, sizeof t - (size_t) o, "\n%s %s · %s", _("Date:"), d, a->name);
    head_set(t);
    char *rows[MAIL_ATTACH];
    for (int i = 0; i < M.cur.n_att; i++) {
        long sz = M.cur.att[i].enc == 1 ? (long) (M.cur.att[i].len * 3 / 4) : (long) M.cur.att[i].len;
        char s[32];
        if (sz >= 1024 * 1024)
            snprintf(s, sizeof s, "%.1f MB", sz / 1048576.0);
        else
            snprintf(s, sizeof s, "%ld KB", (sz + 1023) / 1024);
        if (asprintf(&rows[i], "📎 %s\t%s", M.cur.att[i].name, s) < 0)
            rows[i] = NULL;
    }
    sx_list_set_items(M.atts, (const char *const *) rows, M.cur.n_att, -1);
    static const char *const ICON[] = { "folder-download" };
    const char *TIP[] = { _("Save into Downloads") };
    for (int i = 0; i < M.cur.n_att; i++) {
        sx_list_row_actions(M.atts, i, ICON, TIP, 1);
        free(rows[i]);
    }
    sx_widget_show(M.atts, M.cur.n_att > 0);
    sx_textbox_set(M.body, M.cur.text && *M.cur.text ? M.cur.text : _("(no text)"));
    if (M.cur.text && *M.cur.text)
        sx_textbox_dim_from(M.body, M.cur.sig_at);  /* the signature quieter: the message stands out */
    if (!(h->flags & F_SEEN)) {             /* opened: read */
        h->flags |= F_SEEN;
        imap_seen(M.cur_a, folder, M.cur_uid, 1);
        int i = sx_list_get(M.list);
        if (i >= 0 && i < M.n_items && !strncmp(M.items[i], "●", 3))
            rebuild_now(M.app, NULL);       /* its ● goes (the rows' icons and picks with it) */
    }
    sx_window_relayout(M.win);
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
    if (i < 0 || i >= M.n_items)
        return;
    const Ref *r = &M.ref[i];
    if (M.have_cur && r->a == M.cur_a && r->f == M.cur_f && head_of(r)->uid == M.cur_uid)
        return;
    M.cur_a = r->a, M.cur_f = r->f, M.cur_uid = head_of(r)->uid;
    M.have_cur = 1;
    show_current();
}

static void on_save_att(SxWidget *w, int row, int act, void *d)
{
    (void) w, (void) act, (void) d;
    if (!M.cur_raw || row < 0 || row >= M.cur.n_att)
        return;
    size_t n;
    char *bytes = mime_part_bytes(M.cur_raw, &M.cur.att[row], &n);
    if (!bytes)
        return;
    char dir[700], p[1100];
    downloads_dir(dir, sizeof dir);
    sx_mkdirs(dir, 0755);
    const char *name = M.cur.att[row].name;
    const char *dot = strrchr(name, '.');
    int stem = dot && dot != name ? (int) (dot - name) : (int) strlen(name);
    int fd = -1;
    for (int k = 1; k < 1000 && fd < 0; k++) {     /* never over a file that's there */
        if (k == 1)
            snprintf(p, sizeof p, "%s/%s", dir, name);
        else
            snprintf(p, sizeof p, "%s/%.*s (%d)%s", dir, stem, name, k, dot && dot != name ? dot : "");
        fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd < 0 && errno != EEXIST)
            break;
    }
    int ok = fd >= 0 && write(fd, bytes, n) == (ssize_t) n;
    if (fd >= 0)
        close(fd);
    free(bytes);
    const char *sl = strrchr(p, '/');
    if (ok)
        snprintf(M.said, sizeof M.said, _("Saved in Downloads: %s"), sl ? sl + 1 : p);
    else
        snprintf(M.said, sizeof M.said, _("Couldn't save it in %s."), dir);
    status();
}

/* ---- opening an attachment (a double click, Enter) ----
 * A private copy ($XDG_RUNTIME_DIR/slynxmail-<pid>, only yours, gone when slynxmail closes), then what
 * it really is, asked of `file` by its content (a name can lie): programs and scripts never open from
 * a mail; pictures and PDFs open in slynxview; anything else in your default program for what it
 * really is, not for what its name says. */
static char OPEN_DIR[600];

static void dir_clear(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char p[1200];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") ||
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int) sizeof p)
            continue;
        if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode))
            dir_clear(p);                   /* a browser's profile: folders in it */
        else
            unlink(p);
    }
    if (d)
        closedir(d);
    rmdir(dir);
}

static void open_dir_clear(void)
{
    if (*OPEN_DIR)
        dir_clear(OPEN_DIR);
}

/* at the start: copies left by a slynxmail that didn't close (killed, crashed) go */
static void open_dirs_left(void)
{
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char base[400];
    if (rt && *rt == '/')
        mail_copy(base, sizeof base, rt);
    else
        snprintf(base, sizeof base, "/tmp");
    DIR *d = opendir(base);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (strncmp(e->d_name, "slynxmail-", 10))
            continue;
        char *end;
        long pid = strtol(e->d_name + 10, &end, 10);
        if (*end || pid <= 0 || (kill((pid_t) pid, 0) != 0 && errno == ESRCH)) {
            char p[700];
            struct stat st;
            snprintf(p, sizeof p, "%s/%s", base, e->d_name);
            if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid())    /* ours only */
                dir_clear(p);
        }
    }
    if (d)
        closedir(d);
}

static int open_dir_ready(void)
{
    if (*OPEN_DIR)
        return 1;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char base[400];
    if (rt && *rt == '/')
        mail_copy(base, sizeof base, rt);
    else
        snprintf(base, sizeof base, "/tmp");
    snprintf(OPEN_DIR, sizeof OPEN_DIR, "%s/slynxmail-%d", base, (int) getpid());
    if (mkdir(OPEN_DIR, 0700) && errno != EEXIST) {
        *OPEN_DIR = 0;
        return 0;
    }
    return 1;
}

static int never_opened(const char *real, const char *name)    /* a program or a script */
{
    static const char *const TYPES[] = {
        "application/x-executable", "application/x-pie-executable", "application/x-sharedlib",
        "application/x-dosexec", "application/x-msdownload", "application/vnd.microsoft.portable-executable",
        "application/x-ms-shortcut", "application/x-msi", "application/x-ms-installer", "application/x-elf",
        "application/x-mach-binary", "application/java-archive", "application/x-java-archive",
        "application/x-sh", "application/x-shellscript", "text/x-shellscript", "application/javascript",
        "text/javascript", "application/x-desktop", "application/x-bat", "application/x-msdos-program",
        "text/x-python", "text/x-script.python", "text/x-perl", "text/x-ruby", "text/x-php", "application/x-php",
        "text/x-msdos-batch", "application/hta", "application/x-appimage",
    };
    for (size_t i = 0; i < sizeof TYPES / sizeof TYPES[0]; i++)
        if (!strcasecmp(real, TYPES[i]))
            return 1;
    if (!strncmp(real, "text/x-script", 13))
        return 1;
    static const char *const EXT[] = { "exe", "com", "bat", "cmd", "scr", "pif", "msi", "lnk", "vbs", "vbe", "js",
                                       "jse", "wsf", "hta", "ps1", "jar", "sh", "bash", "run", "bin", "appimage",
                                       "desktop", "py", "pl", "rb", "php", "cpl", "reg", "apk", "deb", "rpm",
                                       "iso", "img", "dmg" };
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof EXT / sizeof EXT[0]; i++)
        if (!strcasecmp(dot + 1, EXT[i]))
            return 1;
    return 0;
}

static void open_att(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (!M.cur_raw || row < 0 || row >= M.cur.n_att || !open_dir_ready())
        return;
    const char *name = M.cur.att[row].name;
    size_t n;
    char *bytes = mime_part_bytes(M.cur_raw, &M.cur.att[row], &n);
    if (!bytes)
        return;
    char p[1300];
    int fd = -1;
    for (int k = 1; k < 100 && fd < 0; k++) {   /* a copy of its own, only yours */
        if (k == 1)
            snprintf(p, sizeof p, "%s/%s", OPEN_DIR, name);
        else
            snprintf(p, sizeof p, "%s/%d-%s", OPEN_DIR, k, name);
        fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    }
    int ok = fd >= 0 && write(fd, bytes, n) == (ssize_t) n;
    if (fd >= 0)
        close(fd);
    free(bytes);
    if (!ok) {
        mail_status(_("Couldn't make a copy to open."));
        return;
    }
    /* what it really is */
    char real[128] = "", said[128];
    char *argv[] = { "file", "--brief", "--mime-type", "--", p, NULL }, *out = NULL;
    if (sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out) == 0 && out) {
        mail_copy(real, sizeof real, out);
        real[strcspn(real, "\n ;")] = 0;
    }
    sx_run_free(out);
    if (!*real) {                           /* no `file`: slynx's own look at it */
        sx_mime_content(1);
        sx_mime_type(p, real, sizeof real);
        sx_mime_content(0);
    }
    sx_mime_type(name, said, sizeof said);  /* what its name says */
    if (never_opened(real, name)) {
        unlink(p);
        snprintf(M.said, sizeof M.said, _("\u201c%s\u201d is a program or a script (%s): slynxmail doesn't open those. "
                                          "Save it into Downloads if you trust it."), name, real);
        status();
        return;
    }
    *M.said = 0;
    if (strcasecmp(real, said) && strcmp(real, "application/octet-stream"))
        snprintf(M.said, sizeof M.said, _("\u201c%s\u201d is really %s: opened as that."), name, real);
    if (!strncmp(real, "image/", 6) || !strcmp(real, "application/pdf")) {
        char *v[] = { "slynxview", p, NULL };
        sx_spawn(v, OPEN_DIR);
        status();
        return;
    }
    char id[256] = "";
    sx_default_program(real, id, sizeof id);
    int nall = 0;
    SxProgram **all = *id ? sx_programs_load(&nall) : NULL;
    int ran = 0;
    for (int i = 0; i < nall && !ran; i++)
        if (!strcmp(all[i]->id, id)) {
            sx_program_run(all[i], p);
            ran = 1;
        }
    sx_programs_free(all, nall);
    if (!ran)
        snprintf(M.said, sizeof M.said, _("No program here opens %s. Save it into Downloads (⤓)."), real);
    status();
}

/* ---- Private HTML, HTML full: the mail's HTML, made harmless (html.c), in a browser window of its own ----
 * Private HTML loads nothing from the web; HTML full its pictures (and only pictures) too.
 * A profile only for it (none of your history, cookies, passwords), JavaScript off, every connection
 * sent to a proxy that isn't there (the tracking pixels, the fonts, the browser's own calls home
 * alike); and the page itself allows nothing but its own pictures (its Content-Security-Policy). The
 * window: no tabs, no address bar, only the mail; on top a header in your theme. All of it in the
 * private folder, gone when slynxmail closes. Firefox (slynxsys → Programs → slynxmail: Chromium). */
static const char *const FF_PREFS =
    "user_pref(\"javascript.enabled\", false);\n"
    "user_pref(\"network.dns.disablePrefetch\", true);\nuser_pref(\"network.prefetch-next\", false);\n"
    "user_pref(\"network.predictor.enabled\", false);\nuser_pref(\"network.trr.mode\", 5);\n"
    "user_pref(\"network.captive-portal-service.enabled\", false);\n"
    "user_pref(\"network.connectivity-service.enabled\", false);\n"
    "user_pref(\"media.peerconnection.enabled\", false);\n"
    "user_pref(\"browser.safebrowsing.malware.enabled\", false);\n"
    "user_pref(\"browser.safebrowsing.phishing.enabled\", false);\n"
    "user_pref(\"datareporting.healthreport.uploadEnabled\", false);\n"
    "user_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\n"
    "user_pref(\"datareporting.policy.firstRunURL\", \"\");\n"
    "user_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.enabled\", false);\n"
    "user_pref(\"app.normandy.enabled\", false);\nuser_pref(\"extensions.update.enabled\", false);\n"
    "user_pref(\"browser.shell.checkDefaultBrowser\", false);\n"
    "user_pref(\"browser.startup.homepage_override.mstone\", \"ignore\");\n"
    "user_pref(\"browser.aboutwelcome.enabled\", false);\n"
    "user_pref(\"browser.sessionstore.resume_from_crash\", false);\n"
    "user_pref(\"browser.tabs.inTitlebar\", 0);\n"
    "user_pref(\"accessibility.force_disabled\", 1);\n"
    "user_pref(\"toolkit.legacyUserProfileCustomizations.stylesheets\", true);\n"
    /* links: slynxmail-link:… to slynxmail (handlers.json), which asks, then your browser */
    "user_pref(\"network.protocol-handler.external.slynxmail-link\", true);\n"
    "user_pref(\"network.protocol-handler.expose.slynxmail-link\", false);\n"
    "user_pref(\"network.protocol-handler.warn-external.slynxmail-link\", false);\n"
    "user_pref(\"security.external_protocol_requires_permission\", false);\n";

/* the locked browser asks for no GNOME services (gvfs, the accessibility bus): slynx runs neither,
 * and a locked window needs neither */
#define LOCKED_ENV "GIO_USE_VFS=local", "NO_AT_BRIDGE=1", "GTK_A11Y=none"

/* Private HTML: every connection to a proxy that isn't there (localhost too) */
static const char *const FF_NO_NET =
    "user_pref(\"network.proxy.type\", 1);\n"
    "user_pref(\"network.proxy.http\", \"127.0.0.1\");\nuser_pref(\"network.proxy.http_port\", 9);\n"
    "user_pref(\"network.proxy.ssl\", \"127.0.0.1\");\nuser_pref(\"network.proxy.ssl_port\", 9);\n"
    "user_pref(\"network.proxy.socks\", \"127.0.0.1\");\nuser_pref(\"network.proxy.socks_port\", 9);\n"
    "user_pref(\"network.proxy.socks_remote_dns\", true);\n"
    "user_pref(\"network.proxy.allow_hijacking_localhost\", true);\n"
    "user_pref(\"network.proxy.no_proxies_on\", \"\");\n";

/* HTML (pictures from the web): no cookies kept for anyone */
static const char *const FF_WEB =
    "user_pref(\"network.cookie.cookieBehavior\", 2);\n";

/* only the page: no tabs, no address bar, no buttons */
static const char *const FF_CHROME =
    "#TabsToolbar, #nav-bar, #PersonalToolbar, #titlebar, #sidebar-box, #sidebar-main { visibility: collapse !important; }\n";

static void hex_of(const XftColor *c, char out[8])
{
    snprintf(out, 8, "#%02x%02x%02x", c->color.red >> 8, c->color.green >> 8, c->color.blue >> 8);
}

static void esc_put(FILE *f, const char *s)     /* text into the page: < > & " as entities */
{
    for (; s && *s; s++)
        if (*s == '<')
            fputs("&lt;", f);
        else if (*s == '>')
            fputs("&gt;", f);
        else if (*s == '&')
            fputs("&amp;", f);
        else if (*s == '"')
            fputs("&quot;", f);
        else
            fputc(*s, f);
}

static int write_file(const char *p, const char *text)
{
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return 0;
    size_t n = strlen(text);
    int ok = write(fd, text, n) == (ssize_t) n;
    close(fd);
    return ok;
}

static void as_html_mode(int web)
{
    Head *h = cur_head();
    if (!h || !M.cur_raw || !M.cur.has_html || !open_dir_ready())
        return;
    char *u = mime_html_utf8(M.cur_raw, &M.cur);
    char *clean = u ? html_clean(u, M.cur_raw, &M.cur, web) : NULL;
    free(u);
    if (!clean)
        return;
    static int n_open;
    char page[1300], prof[1300], p[1400];
    n_open++;
    snprintf(page, sizeof page, "%s/mail-%d.html", OPEN_DIR, n_open);
    snprintf(prof, sizeof prof, "%s/browser-%d", OPEN_DIR, n_open);
    int fd = open(page, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0)
            close(fd);
        free(clean);
        mail_status(_("Couldn't make a copy to open."));
        return;
    }
    SxTheme *t = &M.app->theme;
    char bg[8], fg[8], dim[8], line[8], acc[8];
    hex_of(&t->bg, bg), hex_of(&t->fg, fg), hex_of(&t->dim, dim), hex_of(&t->border, line), hex_of(&t->accent, acc);
    const char *font = sx_theme_get("font");
    char fam[200] = "sans-serif";
    if (font && *font) {                    /* "Noto Sans 11": the family, no size */
        mail_copy(fam, sizeof fam, font);
        char *sp = strrchr(fam, ' ');
        if (sp && isdigit((unsigned char) sp[1]))
            *sp = 0;
        for (char *c = fam; *c; c++)
            if (*c == '"' || *c == ';' || *c == '<' || *c == '{' || *c == '}')
                *c = ' ';
    }
    fputs("<!DOCTYPE html><html><head><meta charset=\"utf-8\">\n"
          "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; ", f);
    fputs(web ? "img-src data: http: https:; " : "img-src data:; ", f);   /* HTML: pictures from the web, nothing else */
    fputs("style-src 'unsafe-inline'; font-src data:; form-action 'none'; base-uri 'none'; frame-src 'none'\">\n<title>", f);
    esc_put(f, *h->subject ? h->subject : _("(no subject)"));
    fprintf(f, "</title><style>\nhtml,body{margin:0;padding:0}\n"
               ".sx-head{background:%s;color:%s;font-family:\"%s\",sans-serif;padding:14px 18px;border-bottom:1px solid %s}\n"
               ".sx-head h1{font-size:1.25em;margin:0 0 6px 0;font-weight:600;color:%s}\n"
               ".sx-head div{color:%s;font-size:.92em;line-height:1.45}\n"
               ".sx-head b{color:%s;font-weight:normal}\n"
               ".sx-mail{padding:12px 18px}\n</style></head><body>\n<div class=\"sx-head\"><h1>",
            bg, fg, fam, line, fg, dim, acc);
    esc_put(f, *h->subject ? h->subject : _("(no subject)"));
    fputs("</h1><div><b>", f);
    esc_put(f, _("From:"));
    fputs("</b> ", f);
    esc_put(f, M.cur.from);
    fputs("</div><div><b>", f);
    esc_put(f, _("To:"));
    fputs("</b> ", f);
    esc_put(f, M.cur.to);
    fputs("</div><div><b>", f);
    esc_put(f, _("Date:"));
    fputs("</b> ", f);
    esc_put(f, M.cur.date);
    fputs("</div></div>\n<div class=\"sx-mail\">\n", f);
    fputs(clean, f);
    fputs("\n</div></body></html>\n", f);
    free(clean);
    if (fclose(f) != 0)
        return;
    const char *which = sx_setting_get("slynxmail", "html-browser");
    int chromium = which && !strcmp(which, "chromium") && sx_in_path("chromium");
    char url[1500];
    snprintf(url, sizeof url, "file://%s", page);
    if (chromium) {
        char ud[1400], app[1600];
        snprintf(ud, sizeof ud, "--user-data-dir=%s", prof);
        snprintf(app, sizeof app, "--app=%s", url);
        char *argv[] = { "env", LOCKED_ENV, "chromium", ud, "--no-first-run", "--no-default-browser-check", "--disable-extensions",
                         "--disable-sync", "--disable-background-networking", "--disable-component-update",
                         "--disable-default-apps", "--blink-settings=scriptEnabled=false", "--incognito", app,
                         web ? NULL : "--proxy-server=127.0.0.1:9", "--proxy-bypass-list=<-loopback>", NULL };
        sx_spawn(argv, OPEN_DIR);
        return;
    }
    if (!sx_in_path("firefox")) {
        mail_status(_("As HTML needs Firefox (or Chromium, slynxsys → Programs → slynxmail)."));
        return;
    }
    snprintf(p, sizeof p, "%s/chrome", prof);
    if (mkdir(prof, 0700) || mkdir(p, 0700))
        return;
    snprintf(p, sizeof p, "%s/user.js", prof);
    char *prefs = NULL;
    if (asprintf(&prefs, "%s%s", FF_PREFS, web ? FF_WEB : FF_NO_NET) < 0)
        return;
    write_file(p, prefs);
    free(prefs);
    snprintf(p, sizeof p, "%s/chrome/userChrome.css", prof);
    write_file(p, FF_CHROME);
    char self[1024], handlers[1500];         /* a link clicked: this slynxmail, with the link */
    ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
    if (sl > 0 && !memchr(self, '"', (size_t) sl) && !memchr(self, '\\', (size_t) sl)) {
        self[sl] = 0;
        snprintf(handlers, sizeof handlers, "{\"defaultHandlersVersion\":{},\"mimeTypes\":{},\"schemes\":{\"slynxmail-link\":"
                 "{\"action\":2,\"ask\":false,\"handlers\":[{\"name\":\"slynxmail\",\"path\":\"%s\"}]}}}\n", self);
        snprintf(p, sizeof p, "%s/handlers.json", prof);
        write_file(p, handlers);
    }
    char *argv[] = { "env", LOCKED_ENV, "firefox", "--no-remote", "--profile", prof, "--new-window", url, NULL };
    sx_spawn(argv, OPEN_DIR);
}

/* ---- slynxmail slynxmail-link:URL: a link clicked in an "As HTML" window ----
 * Asks first, with the name it really goes to large (link words can say anything); letters from
 * other alphabets in that name get a warning (a Cyrillic а looks like a Latin a). Then your browser. */
static const char *LINK_URL;

static void link_answer(int button, void *d)
{
    (void) d;
    if (button != 1)
        return;
    char id[256] = "";
    sx_default_program("x-scheme-handler/https", id, sizeof id);
    int n = 0, ran = 0;
    SxProgram **all = *id ? sx_programs_load(&n) : NULL;
    for (int i = 0; i < n && !ran; i++)
        if (!strcmp(all[i]->id, id)) {
            sx_program_run(all[i], LINK_URL);
            ran = 1;
        }
    sx_programs_free(all, n);
    if (!ran) {
        char *argv[] = { "xdg-open", (char *) LINK_URL, NULL };
        sx_spawn(argv, NULL);
    }
}

static char LINK_KEEP[4096];

static void link_full_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked;
    link_answer(button, d);
}

/* ---- a right click in a mail (header or text): about the address there, or what's selected ---- */
static int box_for_new(void);
static char MENU_TEXT[2048];                /* what the menu is about: an address, a link, the selection */

/* the name that goes with addr in the mail shown (From, To, Cc): "Anna Weber <anna@…>" → Anna Weber */
static void name_in_mail(const char *addr, char *out, size_t n)
{
    *out = 0;
    if (!M.have_cur)
        return;
    const char *heads[3] = { M.cur.from, M.cur.to, M.cur.cc };
    for (int h = 0; h < 3; h++) {
        const char *s = heads[h];
        while (*s) {
            const char *e = s;              /* one address: up to a comma outside quotes and <> */
            for (int q = 0, ang = 0; *e && (q || ang || *e != ','); e++)
                if (*e == '"')
                    q = !q;
                else if (*e == '<' && !q)
                    ang = 1;
                else if (*e == '>' && !q)
                    ang = 0;
            char one[1024], a[512];
            snprintf(one, sizeof one, "%.*s", (int) (e - s), s);
            if (mime_address(one, a, sizeof a) && !strcasecmp(a, addr)) {
                mime_who(one, out, n);
                if (!strcasecmp(out, addr))
                    *out = 0;               /* no name, only the address */
                return;
            }
            s = *e ? e + 1 : e;
        }
    }
}

static void text_menu_pick(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    long what = (long) d;
    if (what == 1)                          /* Write to … */
        compose_to(M.have_cur ? M.cur_a : box_for_new(), MENU_TEXT);
    else if (what == 3) {                   /* Add to contacts / the contact */
        char name[512];
        name_in_mail(MENU_TEXT, name, sizeof name);
        contacts_add(MENU_TEXT, name);
    } else
        sx_clip_set(M.app, MENU_TEXT, 0);
}

static void addr_menu(const char *addr)
{
    mail_copy(MENU_TEXT, sizeof MENU_TEXT, addr);
    char t[600];
    SxMenu *m = sx_menu_new(M.app);
    snprintf(t, sizeof t, _("Write to %s"), addr);
    sx_menu_add(m, t, text_menu_pick, (void *) 1L);
    sx_menu_add(m, contacts_has(addr) ? _("The contact…") : _("Add to contacts…"), text_menu_pick, (void *) 3L);
    sx_menu_add(m, _("Copy address"), text_menu_pick, (void *) 2L);
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void on_text_menu(SxWidget *w, const char *url, void *d)
{
    (void) d;
    if (url && !strncmp(url, "mailto:", 7)) {
        addr_menu(url + 7);
        return;
    }
    char *sel = sx_textbox_selected(w);
    if (!url && !sel)
        return;
    mail_copy(MENU_TEXT, sizeof MENU_TEXT, url ? url : sel);
    free(sel);
    SxMenu *m = sx_menu_new(M.app);
    sx_menu_add(m, url ? _("Copy link") : _("Copy"), text_menu_pick, (void *) 2L);
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* a link clicked in a mail's text: the same question, over the window (a mail address: its menu) */
static void on_text_link(SxWidget *w, const char *url, void *d)
{
    (void) w, (void) d;
    if (!strncmp(url, "mailto:", 7)) {
        addr_menu(url + 7);
        return;
    }
    mail_copy(LINK_KEEP, sizeof LINK_KEEP, url);
    LINK_URL = LINK_KEEP;
    const char *h = strstr(url, "//");
    char host[300] = "";
    size_t k = 0;
    for (const char *c = h ? h + 2 : url; *c && !strchr("/?#", *c) && k + 1 < sizeof host; c++)
        host[k++] = *c;
    host[k] = 0;
    char *at = strrchr(host, '@'), *name = at ? at + 1 : host, *colon = strrchr(name, ':');
    if (colon)
        *colon = 0;
    int foreign = !!strstr(name, "xn--");
    for (const char *c = name; *c; c++)
        foreign |= (unsigned char) *c > 127;
    char text[3000];
    snprintf(text, sizeof text, "%s\n\n%s\n%.2000s%s%s", _("Open in your browser?"), name, url,
             at ? _("\n\nCareful: something stands before the name (a user and @): the name is what's after it.") : "",
             foreign ? _("\n\nCareful: letters from other alphabets in the name. Look at it closely.") : "");
    const char *b[] = { _("Cancel"), _("Open") };
    static SxWindow *asking;                /* one question at a time: a new click replaces it */
    for (int i = 0; asking && i < M.app->n_windows; i++)
        if (M.app->windows[i] == asking) {  /* still open: it goes, the new one comes */
            sx_window_close(asking);
            break;
        }
    asking = sx_ask_full(M.app, M.win, _("A link from a mail"), text, b, 2, NULL, link_full_answer, NULL);
}

static int open_link(const char *arg)
{
    const char *url = arg + strlen("slynxmail-link:");
    if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8))
        return 1;                           /* only the web */
    for (const char *c = url; *c; c++)
        if ((unsigned char) *c < 32)
            return 1;
    SxApp *a = sx_open();
    if (!a)
        return 1;
    LINK_URL = url;
    const char *h = strstr(url, "//") + 2;  /* its name: up to / ? # : */
    char host[300];
    size_t k = 0;
    for (const char *c = h; *c && !strchr("/?#", *c) && k + 1 < sizeof host; c++)
        host[k++] = *c;
    host[k] = 0;
    char *at = strrchr(host, '@');          /* user:pass@ before the name: only the name counts */
    char *name = at ? at + 1 : host;
    char *colon = strrchr(name, ':');
    if (colon && !strchr(colon, ']'))
        *colon = 0;
    int foreign = !!strstr(name, "xn--");
    for (const char *c = name; *c; c++)
        foreign |= (unsigned char) *c > 127;
    char text[3000];
    snprintf(text, sizeof text, "%s\n\n%s\n%.2000s%s%s", _("Open in your browser?"), name, url,
             at ? _("\n\nCareful: something stands before the name (a user and @): the name is what's after it.") : "",
             foreign ? _("\n\nCareful: letters from other alphabets in the name. Look at it closely.") : "");
    const char *b[] = { _("Cancel"), _("Open") };
    sx_ask(a, NULL, _("A link from a mail"), text, b, 2, link_answer, NULL);
    sx_main(a);
    sx_close(a);
    return 0;
}

/* the mail as it came (headers, parts, all of it), a private copy in slynxedit: where it really came
 * from (Received), what its HTML really says */
static void open_source(void)
{
    if (!M.have_cur || !M.cur_raw || !open_dir_ready())
        return;
    char p[1300];
    snprintf(p, sizeof p, "%s/mail-%u.eml", OPEN_DIR, M.cur_uid);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    size_t n = strlen(M.cur_raw);
    int ok = fd >= 0 && write(fd, M.cur_raw, n) == (ssize_t) n;
    if (fd >= 0)
        close(fd);
    if (!ok)
        return;
    char *argv[] = { "slynxedit", "--new-window", p, NULL };
    sx_spawn(argv, OPEN_DIR);
}

static void on_html(SxWidget *w, void *d)
{
    (void) w;
    as_html_mode(d != NULL);                /* NULL: Private HTML; else HTML full */
}

/* ---- delete, spam ---- */
static void drop_local(int a, int f, unsigned uid)
{
    Box *b = &M.box[a];
    for (int i = 0; i < b->nh[f]; i++)
        if (b->h[f][i].uid == uid)
            b->h[f][i].flags |= F_DELETED;  /* hidden now; the next read of the cache drops it */
    if (M.have_cur && a == M.cur_a && f == M.cur_f && uid == M.cur_uid)
        reader_clear();
}

/* ---- the spam list ----
 * A domain never goes into Junk as a whole when it's one of the big free-mail ones (everybody's
 * there), one of yours, or one you've written to (your Sent folders say so): then only the address. */
static int domain_kept(const char *dom)
{
    static const char *const FREE[] = {
        "gmail.com", "googlemail.com", "outlook.com", "hotmail.com", "live.com", "msn.com", "yahoo.com",
        "ymail.com", "aol.com", "icloud.com", "me.com", "mac.com", "gmx.net", "gmx.de", "gmx.at", "gmx.com",
        "web.de", "t-online.de", "freenet.de", "posteo.de", "mailbox.org", "proton.me", "protonmail.com",
        "pm.me", "tutanota.com", "tuta.io", "zoho.com", "yandex.com", "yandex.ru", "mail.ru", "aon.at",
        "chello.at", "a1.net", "gmx.ch", "bluewin.ch", "orange.fr", "free.fr", "laposte.net", "libero.it",
        "hotmail.de", "hotmail.co.uk", "yahoo.de", "yahoo.co.uk", "outlook.de", "live.de", "github.com",
        "otenet.gr", "yahoo.gr", "hol.gr", "windowslive.com", "hey.com", "fastmail.com", "gmx.fr",
    };
    for (size_t i = 0; i < sizeof FREE / sizeof FREE[0]; i++)
        if (!strcasecmp(dom, FREE[i]))
            return 1;
    for (int a = 0; a < M.na; a++) {        /* yours */
        const char *at = strrchr(M.acc[a].address, '@');
        if (at && !strcasecmp(at + 1, dom))
            return 1;
    }
    char want[300];
    snprintf(want, sizeof want, "@%s", dom);
    for (int a = 0; a < M.na; a++)          /* written to */
        for (int f = 0; f < M.box[a].nf; f++)
            if (M.box[a].f[f].use == USE_SENT)
                for (int i = 0; i < M.box[a].nh[f]; i++)
                    if (strcasestr(M.box[a].h[f][i].to, want))
                        return 1;
    return 0;
}

static struct {
    SxWindow *win;
    SxWidget *search, *list, *note;
    char **all;
    int n;
    char **shown;                           /* rows: entry, what it does */
    int *idx, ns;
} SL;

static void sl_fill(void)
{
    for (int i = 0; i < SL.n; i++)
        free(SL.all[i]);
    free(SL.all);
    for (int i = 0; i < SL.ns; i++)
        free(SL.shown[i]);
    free(SL.shown);
    free(SL.idx);
    SL.n = store_spam_list(&SL.all);
    SL.shown = calloc((size_t) SL.n + 1, sizeof *SL.shown);
    SL.idx = calloc((size_t) SL.n + 1, sizeof *SL.idx);
    SL.ns = 0;
    const char *q = sx_entry_get(SL.search);
    for (int i = 0; SL.shown && SL.idx && i < SL.n; i++) {
        if (*q && !sx_fold_contains(SL.all[i], q))
            continue;
        if (asprintf(&SL.shown[SL.ns], "%s\t%s", SL.all[i], SL.all[i][0] == '@' ? _("its mail into Junk")
                                                                                 : _("deleted as it comes")) < 0)
            break;
        SL.idx[SL.ns++] = i;
    }
    sx_list_set_items(SL.list, (const char *const *) SL.shown, SL.ns, -1);
    static const char *const ICON[] = { "window-close" };
    const char *TIP[] = { _("Off the list") };
    for (int i = 0; i < SL.ns; i++)
        sx_list_row_actions(SL.list, i, ICON, TIP, 1);
    char t[200];
    snprintf(t, sizeof t, ngettext("%d entry. Spam (⊘) puts a sender here: the address, and its domain for Junk.",
                                   "%d entries. Spam (⊘) puts a sender here: the address, and its domain for Junk.",
                                   (unsigned long) SL.n), SL.n);
    sx_label_set(SL.note, t);
}

static void sl_remove(SxWidget *w, int row, int act, void *d)
{
    (void) w, (void) act, (void) d;
    if (row < 0 || row >= SL.ns)
        return;
    store_spam_remove(SL.all[SL.idx[row]]);
    sl_fill();
}

static void sl_search(SxWidget *w, void *d)
{
    (void) w, (void) d;
    sl_fill();
}

static void sl_layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_px(a, 10), ch = sx_control_height(a), nw, nh;
    sx_widget_place(SL.search, pad, pad, w->w - 2 * pad, ch);
    sx_widget_size(SL.note, &nw, &nh);
    sx_widget_place(SL.note, pad, w->h - pad - nh, w->w - 2 * pad, nh);
    sx_widget_place(SL.list, 0, pad + ch + pad, w->w, w->h - 3 * pad - ch - nh - pad / 2);
}

static void sl_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void sl_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    SL.win = NULL;
}

void mail_spam_changed(void)
{
    if (SL.win)
        sl_fill();
}

static void spam_list_open(void)
{
    if (SL.win) {
        XRaiseWindow(M.app->dpy, SL.win->win);
        return;
    }
    SL.win = sx_window_new(M.app, _("Spam list"), 620, 640, 400, 320, sl_paint, NULL, NULL);
    SL.win->on_destroy = sl_gone;
    SL.search = sx_entry_new(SL.win, "", _("Search"));
    sx_entry_live(SL.search, 1);
    sx_entry_clearable(SL.search, 1);
    sx_entry_search(SL.search, 1);
    sx_widget_on_change(SL.search, sl_search, NULL);
    SL.list = sx_list_new(SL.win, NULL, 0, -1);
    const char *h[] = { _("Sender"), _("What happens") };
    sx_list_headers(SL.list, h, 2);
    sx_list_on_action(SL.list, sl_remove, NULL);
    SL.note = sx_label_new(SL.win, "", SX_LABEL_DIM);
    sl_fill();
    SL.win->layout = sl_layout;
    sx_window_relayout(SL.win);
}

/* ---- what's picked (one, or several with Ctrl / Shift): the actions ---- */
enum { A_DELETE, A_SPAM, A_READ, A_UNREAD, A_ARCHIVE, A_REPLY, A_REPLY_ALL, A_FORWARD, A_STAR, A_SOURCE, A_TRASH, A_BACK };

static int picked_refs(Ref *out, int max)  /* the picked rows' mails */
{
    int rows[SHOW_MAX], n = sx_list_picked(M.list, rows, SHOW_MAX), k = 0;
    for (int i = 0; i < n && k < max; i++)
        if (rows[i] >= 0 && rows[i] < M.n_items)
            out[k++] = M.ref[rows[i]];
    return k;
}

static void write_mail(int kind);

static void act_on(Ref *r, int n, int what);

static void open_source(void);

static void act(int what)
{
    if (what == A_SOURCE) {
        open_source();
        return;
    }
    if (what == A_REPLY || what == A_REPLY_ALL || what == A_FORWARD) {
        write_mail(what == A_REPLY ? WRITE_REPLY : what == A_REPLY_ALL ? WRITE_REPLY_ALL : WRITE_FORWARD);
        return;
    }
    static Ref r[SHOW_MAX];
    int n = picked_refs(r, SHOW_MAX);
    if (n)
        act_on(r, n, what);
}

/* Delete now (Shift+Del): gone on the server, no trash; asked first. Trash it on mails in the trash
 * already is the same, so it asks too */
static Ref GONE_REFS[SHOW_MAX];
static int GONE_N;

static void gone_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    int n = GONE_N;
    GONE_N = 0;
    if (button == 1 && n)
        act_on(GONE_REFS, n, A_DELETE);
}

static void ask_delete_now(Ref *r, int n)
{
    memcpy(GONE_REFS, r, sizeof *r * (size_t) n);
    GONE_N = n;
    char q[300];
    snprintf(q, sizeof q, ngettext("Delete this mail for good? It's gone on the server, no trash in between.",
                                   "Delete these %d mails for good? They're gone on the server, no trash in between.",
                                   (unsigned long) n), n);
    const char *b[] = { _("Keep"), _("Delete now") };
    SxAskOpts o = { 0 };
    o.red = 1;
    sx_ask_full(M.app, M.win, _("Delete now"), q, b, 2, &o, gone_answer, NULL);
}

/* every one of them in its mailbox's trash already */
static int all_in_trash(const Ref *r, int n)
{
    for (int i = 0; i < n; i++)
        if (M.box[r[i].a].f[r[i].f].use != USE_TRASH)
            return 0;
    return n > 0;
}

/* a row's icon (on hover): ☆ ⊘ ×, for that row; for all picked when it's one of them */
static void on_row_icon(SxWidget *w, int row, int which, void *d)
{
    (void) w, (void) d;
    static const int WHAT[] = { A_STAR, A_SPAM, A_TRASH };
    if (row < 0 || row >= M.n_items || which < 0 || which > 2)
        return;
    static Ref r[SHOW_MAX];
    int n = picked_refs(r, SHOW_MAX), in = 0;
    for (int i = 0; i < n && !in; i++)
        in = r[i].a == M.ref[row].a && r[i].f == M.ref[row].f && r[i].uid == M.ref[row].uid;
    if (!in || n < 2) {
        r[0] = M.ref[row];
        n = 1;
    }
    act_on(r, n, WHAT[which]);
}

/* starred ones (important) are never deleted by the way: the others go, then it asks about them */
static Ref ASK_REFS[SHOW_MAX];
static int ASK_N, ASK_WHAT;

static void act_now(Ref *r, int n, int what);

static void starred_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button != 1 || !ASK_N)
        return;
    static Ref r[SHOW_MAX];                 /* the list may be new since: found again by mail */
    int n = 0;
    for (int k = 0; k < ASK_N; k++)
        for (int i = 0; i < M.n_items; i++)
            if (M.ref[i].uid == ASK_REFS[k].uid && M.ref[i].a == ASK_REFS[k].a && M.ref[i].f == ASK_REFS[k].f) {
                r[n++] = M.ref[i];
                break;
            }
    ASK_N = 0;
    if (n)
        act_now(r, n, ASK_WHAT);
}

static void act_on(Ref *r, int n, int what)
{
    if ((what == A_DELETE && r != GONE_REFS) || (what == A_TRASH && all_in_trash(r, n))) {
        ask_delete_now(r, n);           /* for good: asked first */
        return;
    }
    if (what != A_DELETE && what != A_SPAM) {
        act_now(r, n, what);
        return;
    }
    static Ref plain[SHOW_MAX];
    int np = 0;
    ASK_N = 0;
    for (int i = 0; i < n; i++) {
        if (head_of(&r[i])->flags & F_FLAGGED)
            ASK_REFS[ASK_N++] = r[i];
        else
            plain[np++] = r[i];
    }
    ASK_WHAT = what;
    int asked = ASK_N;
    if (np)
        act_now(plain, np, what);
    if (!asked)
        return;
    char q[300];
    if (asked == 1 && !np)
        snprintf(q, sizeof q, "%s", what == A_SPAM ? _("This mail is starred (important). Spam all the same, and delete it?")
                                                   : _("This mail is starred (important). Delete it all the same?"));
    else
        snprintf(q, sizeof q, ngettext("%d of them is starred (important). Delete it too?",
                                       "%d of them are starred (important). Delete those too?", (unsigned long) asked), asked);
    const char *b[] = { asked == 1 ? _("Keep it") : _("Keep them"), asked == 1 ? _("Delete it") : _("Delete them too") };
    SxAskOpts o = { 0 };
    o.red = 1;
    sx_ask_full(M.app, M.win, _("Starred"), q, b, 2, &o, starred_answer, NULL);
}

/* Back to …: the folder a mail in the trash goes back to (as the server names it), and how it's shown;
 * slynxmail knows it when it trashed the mail itself, else the inbox */
static void back_where(const Ref *r, char *name, size_t nn, char *shown, size_t sn)
{
    const Box *b = &M.box[r->a];
    const Head *h = head_of(r);
    char was[512] = "";
    int known = store_trashed_where(&M.acc[r->a], h->msgid, was, sizeof was);
    for (int f = 0; known && f < b->nf; f++)
        if (!strcmp(b->f[f].name, was) && b->f[f].use != USE_TRASH) {
            mail_copy(name, nn, b->f[f].name);
            mail_copy(shown, sn, b->f[f].shown);
            return;
        }
    for (int f = 0; f < b->nf; f++)
        if (b->f[f].use == USE_INBOX) {
            mail_copy(name, nn, b->f[f].name);
            mail_copy(shown, sn, b->f[f].shown);
            return;
        }
    mail_copy(name, nn, "INBOX");
    mail_copy(shown, sn, _("Inbox"));
}

/* the folders they go back to, as read: "Sent", "Sent, Inbox"; more than three: the first three, … */
static void back_label(const Ref *r, int n, char *out, size_t on)
{
    char seen[3][512];
    int ns = 0, more = 0;
    *out = 0;
    for (int i = 0; i < n; i++) {
        char to[512], shown[512];
        back_where(&r[i], to, sizeof to, shown, sizeof shown);
        int have = 0;
        for (int k = 0; k < ns && !have; k++)
            have = !strcmp(seen[k], shown);
        if (have)
            continue;
        if (ns == 3) {
            more = 1;
            break;
        }
        mail_copy(seen[ns++], sizeof seen[0], shown);
        size_t l = strlen(out);
        snprintf(out + l, on - l, "%s%s", l ? ", " : "", shown);
    }
    if (more) {
        size_t l = strlen(out);
        snprintf(out + l, on - l, ", …");
    }
}

/* the trashed (or back again) mails' Message-IDs, per mailbox, into the "trashed" file at once */
static void trashed_note(const Ref *r, int n, int back)
{
    const char **ids = calloc((size_t) n + 1, sizeof *ids), **was = calloc((size_t) n + 1, sizeof *was);
    for (int a = 0; ids && was && a < M.na; a++) {
        int k = 0;
        for (int i = 0; i < n; i++) {
            if (r[i].a != a)
                continue;
            const Folder *f = &M.box[a].f[r[i].f];
            if (!back && f->use == USE_TRASH)
                continue;                   /* in the trash already: it goes for good */
            ids[k] = head_of(&r[i])->msgid;
            was[k++] = f->name;
        }
        if (k && back)
            store_trashed_forget(&M.acc[a], ids, k);
        else if (k)
            store_trashed_add(&M.acc[a], ids, was, k);
    }
    free(ids);
    free(was);
}

static void act_now(Ref *r, int n, int what)
{
    int first = sx_list_get(M.list), spammers = 0, star_on = 0, domains = 0;
    char kept[256] = "";
    if (what == A_STAR)                     /* any without the star: all get it; else all lose it */
        for (int i = 0; i < n; i++)
            star_on |= !(head_of(&r[i])->flags & F_FLAGGED);
    char last[320] = "", back_to[300] = "";
    int back_n = 0;
    *M.said = 0;
    if (what == A_TRASH)                    /* before they go: where they were */
        trashed_note(r, n, 0);
    if (what == A_BACK)
        back_label(r, n, back_to, sizeof back_to);
    for (int i = 0; i < n; i++) {
        Head *h = head_of(&r[i]);
        const char *folder = M.box[r[i].a].f[r[i].f].name;
        unsigned uid = h->uid;
        switch (what) {
        case A_SPAM: {
            char addr[320];
            if (mime_address(h->from, addr, sizeof addr) && store_spam_has(addr) != SPAM_DELETE) {
                store_spam_add(addr);       /* this address: deleted as it comes */
                mail_copy(last, sizeof last, addr);
                spammers++;
                const char *at = strrchr(addr, '@');
                if (at && !domain_kept(at + 1))     /* the rest of its domain: into Junk */
                    store_spam_add(at), domains++;
                else if (at)
                    mail_copy(kept, sizeof kept, at + 1);
            }
        }   /* fall through: and deleted */
        /* fall through */
        case A_DELETE:
            imap_delete(r[i].a, folder, r[i].f, uid);
            drop_local(r[i].a, r[i].f, uid);
            break;
        case A_ARCHIVE:
            imap_archive(r[i].a, folder, r[i].f, uid);
            drop_local(r[i].a, r[i].f, uid);
            break;
        case A_TRASH:
            imap_trash(r[i].a, folder, r[i].f, uid);
            drop_local(r[i].a, r[i].f, uid);
            break;
        case A_BACK: {
            if (M.box[r[i].a].f[r[i].f].use != USE_TRASH)
                break;
            char to[512], shown[512];
            back_where(&r[i], to, sizeof to, shown, sizeof shown);
            imap_back(r[i].a, folder, r[i].f, uid, to);
            drop_local(r[i].a, r[i].f, uid);
            back_n++;
            break;
        }
        case A_STAR:
            if (!!(h->flags & F_FLAGGED) != star_on) {
                h->flags = star_on ? h->flags | F_FLAGGED : h->flags & ~(unsigned) F_FLAGGED;
                imap_flagged(r[i].a, folder, uid, star_on);
            }
            break;
        case A_READ:
        case A_UNREAD:
            if (!!(h->flags & F_SEEN) != (what == A_READ)) {
                h->flags = what == A_READ ? h->flags | F_SEEN : h->flags & ~(unsigned) F_SEEN;
                imap_seen(r[i].a, folder, uid, what == A_READ);
            }
            break;
        }
    }
    if (what == A_SPAM && spammers == 1 && domains) {
        const char *at = strrchr(last, '@');
        snprintf(M.said, sizeof M.said, _("%s is spam now: its mail is deleted as it comes; other mail from %s goes into Junk."),
                 last, at ? at : "");
    } else if (what == A_SPAM && spammers == 1 && *kept)
        snprintf(M.said, sizeof M.said, _("%s is spam now: its mail is deleted as it comes (only this address: %s is kept)."),
                 last, kept);
    else if (what == A_SPAM && spammers == 1)
        snprintf(M.said, sizeof M.said, _("%s is spam now: deleted, and so is all mail from it from now on."), last);
    else if (what == A_SPAM && spammers > 1)
        snprintf(M.said, sizeof M.said, ngettext("%d sender is spam now.", "%d senders are spam now.", (unsigned long) spammers),
                 spammers);
    else if (what == A_ARCHIVE)
        snprintf(M.said, sizeof M.said, ngettext("%d mail into the archive.", "%d mails into the archive.", (unsigned long) n), n);
    else if (what == A_DELETE && n > 1)
        snprintf(M.said, sizeof M.said, ngettext("%d mail deleted.", "%d mails deleted.", (unsigned long) n), n);
    else if (what == A_TRASH)
        snprintf(M.said, sizeof M.said, ngettext("%d mail in the trash.", "%d mails in the trash.", (unsigned long) n), n);
    else if (what == A_BACK && back_n)
        snprintf(M.said, sizeof M.said, ngettext("%d mail back in %s.", "%d mails back in %s.", (unsigned long) back_n),
                 back_n, back_to);
    if (what == A_BACK)                     /* back: where they were isn't needed any more */
        trashed_note(r, n, 1);
    int gone = what == A_DELETE || what == A_SPAM || what == A_ARCHIVE || what == A_TRASH || what == A_BACK;
    rebuild_now(M.app, NULL);
    if (gone && M.n_items) {                /* the one where the first was, chosen */
        int next = first < M.n_items ? first : M.n_items - 1;
        if (next < 0)
            next = 0;
        sx_list_set(M.list, next);
        on_pick(M.list, NULL);
    }
}

static void row_act(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    act((int) (intptr_t) d);
}

/* Tag ▸: tag t is a group on the picked mails' senders: into it (their cards; a new card for one who
 * isn't a contact), or out of it when all of them were in; their mails follow, on the server too */
static Ref TAG_FOR[SHOW_MAX];
static int N_TAG_FOR;
static struct {
    char addr[SHOW_MAX][420];               /* an address, or "list:" and a List-Id */
    int n, on;
    char key[48];
} GROUPED;

static void grouped(void)                   /* the book saved: their mails' keywords as the group says */
{
    keywords_sync(GROUPED.key, GROUPED.on, GROUPED.addr, GROUPED.n);
    rebuild_now(M.app, NULL);
}

static void tag_set(int t, int on)
{
    static char names[SHOW_MAX][200];
    static const char *ap[SHOW_MAX], *np[SHOW_MAX];
    int n = 0;
    for (int i = 0; i < N_TAG_FOR && n < SHOW_MAX; i++) {
        char name[200], addr[420];
        sender_key(head_of(&TAG_FOR[i]), name, sizeof name, addr, sizeof addr);
        snprintf(GROUPED.addr[n], sizeof GROUPED.addr[0], "%s", addr);
        snprintf(names[n], sizeof names[0], "%s", name);
        ap[n] = GROUPED.addr[n], np[n] = names[n];
        n++;
    }
    if (!n)
        return;
    GROUPED.n = n, GROUPED.on = on;
    snprintf(GROUPED.key, sizeof GROUPED.key, "%s", TAGS[t].key);
    contacts_group(ap, np, n, TAGS[t].name, on, grouped);
}

static void tag_pick(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int t = (int) (intptr_t) d, all = N_TAG_FOR > 0;
    if (t < 0 || t >= N_TAGS)
        return;
    for (int i = 0; i < N_TAG_FOR && all; i++) {
        char ct[2048];
        const Head *h = head_of(&TAG_FOR[i]);
        contact_tags_of(h, ct, sizeof ct);
        all = tag_on(TAG_FOR[i].a, h, t, ct);
    }
    tag_set(t, !all);
}

static void tag_named(int button, const char *text, void *d)
{
    (void) d;
    if (button != 1 || !text)
        return;
    SxTag nt;
    if (N_TAGS >= TAGS_MAX || !sx_tag_make(M.app, TAGS, N_TAGS, text, &nt)) {
        const SxTag *had = sx_tag_named(TAGS, N_TAGS, text);
        if (had && N_TAG_FOR)               /* that name is one already: that one, then */
            tag_set((int) (had - TAGS), 1);
        return;
    }
    TAGS[N_TAGS++] = nt;
    if (!sx_tags_save(M.app, TAGS, N_TAGS, NULL, 0)) {
        N_TAGS--;
        sx_label_set(M.status, _("Couldn't save the tags (~/.config/slynx/tags)."));
        return;
    }
    tags_read();
    if (N_TAG_FOR)                          /* made from a mail: its sender into it */
        tag_set(N_TAGS - 1, 1);
}

static void tag_new(SxMenu *m, int item, void *d)
{
    (void) m, (void) item, (void) d;
    const char *b[] = { _("Cancel"), _("Make it") };
    sx_ask_text(M.app, M.win, _("New tag"), _("Its name (its colour comes by itself; slynxsys → Programs → "
                                              "slynxmail changes it):"), "", -1, b, 2, tag_named, NULL);
}

/* the tag picker in the bar, as the mailboxes': every tag, each of yours (its dot), then New tag…
 * and Tags… (slynxsys, where they're renamed, coloured, ordered, deleted) */
static void pick_tag_to(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    sx_dropdown_set(M.pick_tag, (int) (intptr_t) d);
    rebuild_now(M.app, NULL);
}

static void tags_manage(SxMenu *m, int item, void *d)
{
    (void) m, (void) item, (void) d;
    char *const argv[] = { "slynxsys", "--page", "desktop/programs/slynxmail", NULL };
    sx_spawn(argv, NULL);
}

static void tag_new_alone(SxMenu *m, int item, void *d)    /* from the picker: made, on no mail */
{
    N_TAG_FOR = 0;
    tag_new(m, item, d);
}

static SxMenu *tag_picker_menu(SxWidget *w, void *d)
{
    (void) w, (void) d;
    SxMenu *m = sx_menu_new(M.app);
    sx_menu_add(m, _("Every tag"), pick_tag_to, (void *) (intptr_t) 0);
    for (int i = 0; i < N_TAGS; i++) {
        sx_menu_add(m, TAGS[i].name, pick_tag_to, (void *) (intptr_t) (i + 1));
        sx_menu_color(m, TAGS[i].colour);   /* its colour, as a dot */
    }
    sx_menu_add_separator(m);
    sx_menu_add(m, _("New tag…"), tag_new_alone, NULL);
    sx_menu_add(m, _("Tags…"), tags_manage, NULL);
    return m;
}

/* the Tag ▸ flyout: your tags, ticked when every picked mail's sender is in that group */
static void tag_menu(SxMenu *m, const Ref *r, int n)
{
    N_TAG_FOR = n < SHOW_MAX ? n : SHOW_MAX;
    memcpy(TAG_FOR, r, sizeof *r * (size_t) N_TAG_FOR);
    SxMenu *sub = sx_menu_new(M.app);
    for (int t = 0; t < N_TAGS; t++) {
        int all = n > 0;
        for (int i = 0; i < n && all; i++) {
            char ct[2048];
            const Head *h = head_of(&r[i]);
            contact_tags_of(h, ct, sizeof ct);
            all = tag_on(r[i].a, h, t, ct);
        }
        sx_menu_add_check(sub, TAGS[t].name, all, tag_pick, (void *) (intptr_t) t);
    }
    if (N_TAGS)
        sx_menu_add_separator(sub);
    sx_menu_add(sub, _("New tag…"), tag_new, NULL);
    sx_menu_add_sub(m, _("Tag"), sub);
}

static void on_row_menu(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (row < 0 || row >= M.n_items)
        return;
    static Ref r[SHOW_MAX];
    int n = picked_refs(r, SHOW_MAX), unread = 0;
    for (int i = 0; i < n; i++)
        unread += !(head_of(&r[i])->flags & F_SEEN);
    if (n == 1 && !(M.have_cur && M.ref[row].a == M.cur_a && M.ref[row].f == M.cur_f && M.ref[row].uid == M.cur_uid)) {
        sx_list_set(M.list, row);           /* one mail: it's the one shown (Reply, Source act on it) */
        on_pick(M.list, NULL);
    }
    SxMenu *m = sx_menu_new(M.app);
#define ITEM(label, what) sx_menu_add(m, label, row_act, (void *) (intptr_t) (what))
    char t[200];
    if (n == 1) {
        ITEM(_("Reply\tCtrl+R"), A_REPLY);
        ITEM(_("Reply all\tCtrl+Shift+R"), A_REPLY_ALL);
        ITEM(_("Forward\tCtrl+L"), A_FORWARD);
        ITEM(_("Source in slynxedit"), A_SOURCE);
        sx_menu_add_separator(m);
    }
    int starred = 0;
    for (int i = 0; i < n; i++)
        starred += !!(head_of(&r[i])->flags & F_FLAGGED);
    if (all_in_trash(r, n)) {               /* out of the trash: where it was (random_guy) */
        char to[300];
        back_label(r, n, to, sizeof to);
        snprintf(t, sizeof t, _("Back to %s"), to);
        ITEM(t, A_BACK);
        sx_menu_icon(m, "edit-undo");
        sx_menu_add_separator(m);
    }
    ITEM(starred == n ? _("Not important any more") : _("Important ★"), A_STAR);
    tag_menu(m, r, n);
    if (unread)
        ITEM(n == 1 ? _("Mark as read") : _("Mark them as read"), A_READ);
    if (unread < n)
        ITEM(n == 1 ? _("Mark as unread") : _("Mark them as unread"), A_UNREAD);
    if (n == 1)
        snprintf(t, sizeof t, "%s", _("Archive\tA"));
    else
        snprintf(t, sizeof t, ngettext("Archive %d mail\tA", "Archive %d mails\tA", (unsigned long) n), n);
    ITEM(t, A_ARCHIVE);
    sx_menu_add_separator(m);
    if (n == 1)
        snprintf(t, sizeof t, "%s", _("Trash it\tDel"));
    else
        snprintf(t, sizeof t, ngettext("Trash %d mail\tDel", "Trash %d mails\tDel", (unsigned long) n), n);
    ITEM(t, A_TRASH);
    sx_menu_icon(m, "user-trash");
    if (n == 1)
        snprintf(t, sizeof t, "%s", _("Delete now\tShift+Del"));
    else
        snprintf(t, sizeof t, ngettext("Delete %d mail now\tShift+Del", "Delete %d mails now\tShift+Del", (unsigned long) n), n);
    ITEM(t, A_DELETE);
    sx_menu_icon(m, "edit-delete");
    ITEM(n == 1 ? _("Spam: delete it, and all mail from this sender from now on")
                : _("Spam: delete them, and all mail from these senders from now on"), A_SPAM);
#undef ITEM
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- writing: new, or about the mail shown ---- */
static int box_for_new(void)                /* the mailbox the list shows, else the first */
{
    int pb = sx_dropdown_get(M.pick_box);
    return pb > 0 && pb <= M.na ? pb - 1 : 0;
}

/* the list drawn again (a contact's tags changed: its mail's colours) */
void mail_list_again(void)
{
    if (M.list)
        rebuild_now(M.app, NULL);
}

int mail_box_for_new(void)
{
    return box_for_new();
}

SxWindow *mail_window(void)
{
    return M.win;
}

static void on_contacts(SxWidget *w, void *d)
{
    (void) w, (void) d;
    contacts_open();
}

static void write_mail(int kind)
{
    if (!M.na)
        return;
    if (kind == WRITE_NEW || !M.have_cur || !M.cur_raw) {
        if (kind == WRITE_NEW)
            compose_open(WRITE_NEW, box_for_new(), NULL, NULL, NULL, 0);
        return;
    }
    compose_open(kind, M.cur_a, &M.cur, M.cur_raw, M.box[M.cur_a].f[M.cur_f].name, M.cur_uid);
}

static void on_write(SxWidget *w, void *d)
{
    (void) w;
    write_mail((int) (intptr_t) d);
}

/* ---- for compose.c ---- */
SxApp *mail_app(void)
{
    return M.app;
}

int mail_accounts(void)
{
    return M.na;
}

const Account *mail_account(int i)
{
    return i >= 0 && i < M.na ? &M.acc[i] : NULL;
}

int mail_pipe_fd(void)
{
    return M.pipe[1];
}

void mail_status(const char *s)
{
    mail_copy(M.said, sizeof M.said, s);
    status();
}

/* ---- the Trash, as in millerSX: a cat asleep while every mailbox's Trash is empty, being sick when
 * there's something (or the bin: slynxsys → slynxmail → Trash); a click shows the Trash folders, a
 * right click offers Empty trash… (starred mails stay, as Delete never takes them by the way) ---- */
static int trash_count(int *boxes)
{
    int n = 0;
    *boxes = 0;
    for (int a = 0; a < M.na; a++) {
        int here = 0;
        for (int f = 0; f < M.box[a].nf; f++)
            if (M.box[a].f[f].use == USE_TRASH)
                for (int i = 0; i < M.box[a].nh[f]; i++)
                    here += !(M.box[a].h[f][i].flags & F_DELETED);
        n += here;
        *boxes += here > 0;
    }
    return n;
}

static void trash_update(void)
{
    if (!M.b_trash)
        return;
    const char *ti = sx_setting_get("slynxmail", "trash-icon");
    int cat = !ti || strcmp(ti, "bin"), boxes, n = trash_count(&boxes);
    char icon[32], tip[160];
    snprintf(icon, sizeof icon, "%s", cat ? (n ? "fun-puking-cat" : "fun-lying-cat") : (n ? "user-trash-full" : "user-trash"));
    if (n)
        snprintf(tip, sizeof tip, ngettext("Trash: %d mail (right click: Empty trash…)",
                                           "Trash: %d mails (right click: Empty trash…)", (unsigned long) n), n);
    else
        snprintf(tip, sizeof tip, "%s", _("Trash: empty"));
    if (strcmp(icon, M.trash_icon) || strcmp(tip, M.trash_tip)) {
        mail_copy(M.trash_icon, sizeof M.trash_icon, icon);
        mail_copy(M.trash_tip, sizeof M.trash_tip, tip);
        sx_button_icon_fill(M.b_trash, cat);    /* the cats are wide: as big as the button lets them */
        sx_button_set_icon(M.b_trash, icon, tip);
    }
}

static void trash_show(void)                /* every mailbox, its Trash folder */
{
    sx_dropdown_set(M.pick_box, 0);
    fill_pickers();
    for (int i = 0; i < M.nfp; i++)
        if (M.fp[i].use == USE_TRASH)
            sx_dropdown_set(M.pick_folder, i);
    rebuild_now(M.app, NULL);
}

static void trash_empty_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button != 1)
        return;
    for (int a = 0; a < M.na; a++)
        if (M.box[a].gen)
            imap_empty_trash(a);
    mail_status(_("Emptying the Trash…"));
}

static void trash_empty_ask(void)
{
    int boxes, n = trash_count(&boxes), starred = 0;
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++)
            if (M.box[a].f[f].use == USE_TRASH)
                for (int i = 0; i < M.box[a].nh[f]; i++)
                    starred += (M.box[a].h[f][i].flags & (F_FLAGGED | F_DELETED)) == F_FLAGGED;
    if (!n)
        return;
    char q[400], more[200] = "";
    if (starred)
        snprintf(more, sizeof more, ngettext(" %d starred one stays.", " %d starred ones stay.", (unsigned long) starred), starred);
    snprintf(q, sizeof q, ngettext("Delete %d mail in the Trash for good?%s", "Delete %d mails in the Trash for good?%s",
                                   (unsigned long) (n - starred)), n - starred, more);
    const char *b[] = { _("Cancel"), _("Empty trash") };
    SxAskOpts o = { 0 };
    o.red = 1;
    sx_ask_full(M.app, M.win, _("Empty trash"), q, b, 2, &o, trash_empty_answer, NULL);
}

static void on_trash(SxWidget *w, void *d)
{
    (void) w, (void) d;
    trash_show();
}

static void trash_do(SxMenu *mm, int item, void *d)
{
    (void) mm, (void) item;
    if (d)
        trash_empty_ask();
    else
        trash_show();
}

static void on_trash_menu(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int boxes;
    SxMenu *mm = sx_menu_new(M.app);
    sx_menu_add(mm, _("Open the trash"), trash_do, NULL);
    sx_menu_add(mm, _("Empty trash…"), trash_do, (void *) 1);
    if (!trash_count(&boxes))
        sx_menu_disable(mm, 1);
    sx_menu_on_done(mm, menu_free, NULL);
    sx_menu_popup_at_pointer(mm, 1);
}

/* slynxsys saved: the cat or the bin, the Trash emptied by itself */
static void settings_saved(SxApp *a, const char *prog, void *d)
{
    (void) a, (void) d;
    if (!strcmp(prog, "tags") || !strcmp(prog, "slynxmail")) {   /* your tags, or the filter's tick */
        tags_read();
        sx_window_relayout(M.win);
        rebuild_now(M.app, NULL);
    }
    if (!strcmp(prog, "slynxmail")) {
        imap_trash_every(sx_setting_int("slynxmail", "trash-every", 0, 0, 365));
        imap_sync_every(sx_setting_int("slynxmail", "check-every", 5, 1, 120));
        *M.trash_icon = 0;
        trash_update();
    }
}

/* ---- the workers ---- */
static void ask_next(void);

static void start(int i)
{
    char pw[512];
    Box *b = &M.box[i];
    b->error = 0;
    if (!account_password(&M.acc[i], 0, pw, sizeof pw)) {
        b->gen = 0;
        imap_stop(i);
        b->error = 1;
        snprintf(b->state, sizeof b->state, _("%s: no password in the keyring (Mailboxes ▾ → %s)"), M.acc[i].name, M.acc[i].name);
        b->need_pw = 1;                 /* asked for: no keyring has it (or none runs) */
        ask_next();
        return;
    }
    *b->state = 0;
    b->gen = imap_worker(i, &M.acc[i], pw);
    explicit_bzero(pw, sizeof pw);
}

/* ---- a password no keyring has: asked for, one mailbox at a time; into the keyring if one takes
 * it, else kept in memory while slynxmail runs (never on the disk: asked again next time) ---- */
static int ASKING = -1;                 /* the mailbox asked for now */

static void pw_answer(int button, const char *text, int ticked, void *d)
{
    (void) ticked, (void) d;
    int i = ASKING;
    ASKING = -1;
    if (i >= 0 && i < M.na) {
        M.box[i].need_pw = 0;
        if (button == 1 && text && *text) {
            if (!account_password_store(&M.acc[i], 0, text))
                account_password_keep(&M.acc[i], 0, text);
            start(i);
        }
        status();
    }
    ask_next();
}

static void ask_next(void)
{
    if (ASKING >= 0 || !M.win)
        return;
    for (int i = 0; i < M.na; i++)
        if (M.box[i].need_pw) {
            char text[800];
            snprintf(text, sizeof text, _("The password for %s:\n%s on %s"), M.acc[i].name, M.acc[i].imap_user,
                     M.acc[i].imap_host);
            SxAskOpts o = { .value = "", .select_to = -1, .secret = 1 };
            const char *b[2] = { _("Cancel"), _("Connect") };
            ASKING = i;
            sx_ask_full(M.app, M.win, _("Password"), text, b, 2, &o, pw_answer, NULL);
            return;
        }
}

/* ---- new mail, told (slynxsys → Programs → slynxmail: off, from everyone, only from people you
 * wrote to): the inbox only, unread, arrived after slynxmail started (not what the first sync brings
 * from while it was closed), each mail once ---- */

/* addr (lower case) among the receivers of a mail you sent (a Sent folder) */
static int wrote_to(const char *addr)
{
    size_t n = strlen(addr);
    if (!n)
        return 0;
    for (int a = 0; a < M.na; a++)
        for (int f = 0; f < M.box[a].nf; f++) {
            if (M.box[a].f[f].use != USE_SENT)
                continue;
            for (int i = 0; i < M.box[a].nh[f]; i++) {
                const char *to = M.box[a].h[f][i].to;
                for (const char *p = to ? strcasestr(to, addr) : NULL; p; p = strcasestr(p + 1, addr)) {
                    char before = p > to ? p[-1] : ' ', after = p[n];
                    if (!isalnum((unsigned char) before) && !strchr("._%+-", before) &&
                        !isalnum((unsigned char) after) && !strchr("._-", after))
                        return 1;   /* the whole address, not inside another one */
                }
            }
        }
    return 0;
}

/* "Anna <anna@x.org>": the name to show, and the address in lower case */
static void sender_of(const char *from, char *name, size_t nn, char *addr, size_t an)
{
    const char *f = from ? from : "", *lt = strchr(f, '<'), *gt = lt ? strchr(lt, '>') : NULL;
    *name = 0;
    if (lt && gt) {
        snprintf(addr, an, "%.*s", (int) (gt - lt - 1), lt + 1);
        const char *s = f, *e = lt;
        while (s < e && (*s == ' ' || *s == '"'))
            s++;
        while (e > s && (e[-1] == ' ' || e[-1] == '"'))
            e--;
        snprintf(name, nn, "%.*s", (int) (e - s), s);
    } else {
        snprintf(addr, an, "%s", f);
    }
    for (char *c = addr; *c; c++)
        *c = (char) tolower((unsigned char) *c);
    if (!*name)
        snprintf(name, nn, "%s", addr);
}

static void new_mail(int a, int f)
{
    Box *b = &M.box[a];
    const char *mode = sx_setting_get("slynxmail", "notify");
    int all = mode && !strcmp(mode, "all"), known = mode && !strcmp(mode, "known");
    unsigned top = M.told[a];
    int count = 0;
    char who[256] = "", subject[256] = "";
    for (int i = 0; i < b->nh[f]; i++) {
        Head *h = &b->h[f][i];
        if (h->uid <= M.told[a])
            continue;                   /* looked at already */
        if (h->uid > top)
            top = h->uid;
        if (!all && !known)
            continue;                   /* off (the default): only kept up with */
        if ((h->flags & F_SEEN) || h->date < M.started - 60)
            continue;                   /* read, or from before slynxmail started */
        char name[256], addr[256];
        sender_of(h->from, name, sizeof name, addr, sizeof addr);
        if (known && !wrote_to(addr))
            continue;
        if (!count++) {
            mail_copy(who, sizeof who, name);
            mail_copy(subject, sizeof subject, h->subject ? h->subject : "");
        }
    }
    M.told[a] = top;
    if (!count)
        return;
    char summary[400];
    if (count == 1)
        snprintf(summary, sizeof summary, _("New mail from %s"), who);
    else
        snprintf(summary, sizeof summary, ngettext("%d new mail", "%d new mails", (unsigned long) count), count);
    sx_notify("slynxmail", "slynxmail", summary, count == 1 ? subject : M.acc[a].name, 0);
}

static void check_answer(const Note *n);

static void on_pipe(SxApp *app, void *d)
{
    (void) app, (void) d;
    Note n;
    ssize_t r;
    while ((r = read(M.pipe[0], &n, sizeof n)) == (ssize_t) sizeof n) {
        if (n.kind == N_CHECKED) {          /* Check connection's answer, into its window */
            check_answer(&n);
            continue;
        }
        if (n.kind == N_SENT || n.kind == N_SENDFAIL) {   /* a writing window's mail */
            compose_note(&n);
            continue;
        }
        if (n.acct < 0 || n.acct >= M.na || n.gen != M.box[n.acct].gen)
            continue;                       /* an old worker's: it's going */
        Box *b = &M.box[n.acct];
        switch (n.kind) {
        case N_STATUS:
            if (!b->error || *n.text)
                b->error = 0;
            mail_copy(b->state, sizeof b->state, n.text);
            break;
        case N_ERROR:
            b->error = 1;
            mail_copy(b->state, sizeof b->state, n.text);
            break;
        case N_FOLDERS:
            load_box(n.acct);
            fill_pickers();
            if (M.have_cur && M.cur_a == n.acct)
                reader_clear();             /* its folder may sit elsewhere in the list now */
            rebuild();
            break;
        case N_FOLDER:
            if (n.folder >= 0 && n.folder < b->nf) {
                load_folder(n.acct, n.folder);
                if (b->f[n.folder].use == USE_INBOX)
                    new_mail(n.acct, n.folder);
                rebuild();
            }
            break;
        case N_MAIL:
            if (M.have_cur && n.acct == M.cur_a && n.folder == M.cur_f && n.uid == M.cur_uid)
                show_current();
            break;
        case N_GONE:
            if (n.folder >= 0 && n.folder < b->nf) {
                drop_local(n.acct, n.folder, n.uid);
                rebuild();
            }
            break;
        }
    }
    status();
}

static void restart_all(void)
{
    for (int i = 0; i < MAIL_ACCOUNTS; i++) {
        imap_stop(i);
        M.box[i].gen = 0;
        unload_box(i);
    }
    for (int i = 0; i < M.na; i++) {
        load_box(i);
        start(i);
    }
    reader_clear();
    fill_pickers();
    rebuild();
}

/* ---- the top row ---- */
static void on_filter(SxWidget *w, void *d)
{
    (void) d;
    if (w == M.pick_box)
        fill_pickers();
    rebuild_now(M.app, NULL);
}

static void on_refresh(SxWidget *w, void *d)
{
    (void) w, (void) d;
    *M.said = 0;
    for (int i = 0; i < M.na; i++)
        if (M.box[i].gen && !M.box[i].error)
            imap_sync(i);
        else
            start(i);                       /* it went wrong: its password read again (fixed meanwhile) */
    status();
}

static void on_sort(SxWidget *w, int col, int desc, void *d)
{
    (void) w, (void) d;
    if (!M.box_col && col == 3)             /* no Mailbox column: the fourth is Subject */
        col = 4;
    M.sort_col = col, M.sort_desc = desc;
    rebuild_now(M.app, NULL);
}

static void do_import(void)
{
    int before = M.na;
    char msg[400];
    int sigs = 0;
    accounts_import_thunderbird(M.acc, &M.na, MAIL_ACCOUNTS, msg, sizeof msg, &sigs);
    if (sigs && M.na == before)
        accounts_save(M.acc, M.na);
    if (M.na > before) {
        accounts_save(M.acc, M.na);
        for (int i = before; i < M.na; i++) {
            load_box(i);
            start(i);
        }
        fill_pickers();
        rebuild();
    }
    mail_copy(M.said, sizeof M.said, msg);
    status();
}

static void boxes_act(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    intptr_t v = (intptr_t) d;
    if (v == -1)
        settings_open(-1);
    else if (v == -2)
        do_import();
    else if (v == -3)
        spam_list_open();
    else
        settings_open((int) v);
}

static void on_boxes(SxWidget *w, void *d)
{
    (void) d;
    SxMenu *m = sx_menu_new(M.app);
    for (int i = 0; i < M.na; i++)
        sx_menu_add(m, M.acc[i].name, boxes_act, (void *) (intptr_t) i);
    if (M.na)
        sx_menu_add_separator(m);
    sx_menu_add(m, _("Add a mailbox…"), boxes_act, (void *) (intptr_t) -1);
    sx_menu_add(m, _("From Thunderbird"), boxes_act, (void *) (intptr_t) -2);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Spam list…"), boxes_act, (void *) (intptr_t) -3);
    sx_menu_on_done(m, menu_free, NULL);
    int rx, ry;
    Window child;
    XTranslateCoordinates(M.app->dpy, w->win->win, M.app->root, w->x, w->y + w->h, &rx, &ry, &child);
    sx_menu_popup(m, rx, ry, 1);
}

static void on_empty_btn(SxWidget *w, void *d)
{
    (void) w;
    if (d)
        do_import();
    else
        settings_open(-1);
}

/* ---- one mailbox's settings, a window of its own ---- */
typedef struct {
    int i;                          /* its index; -1 a new one */
    SxWindow *win;
    SxWidget *lab[16], *name, *person, *address;
    SxWidget *imap_host, *imap_port, *imap_sec, *imap_user, *imap_pw;
    SxWidget *smtp_host, *smtp_port, *smtp_sec, *smtp_user, *smtp_pw;
    SxWidget *h_in, *h_out, *note, *b_remove, *b_save, *b_check, *sig_lab, *sig;
    SxWidget *eye_in, *eye_out, *grip;      /* the keyring (slynx's only); the signature's height */
    SxWidget *show_in, *show_out;           /* the eye: the password shown or hidden */
    int shown[2];                           /* incoming, outgoing: shown as typed */
    int nlab, line_y[3], sig_h, sig_from;   /* the lines over the headings; the signature, in pixels */
} Set;

static const char *SEC_SHOWN[3];

static void set_layout(SxWindow *w, void *d)
{
    Set *s = d;
    SxApp *a = w->app;
    int pad = sx_px(a, 10), ch = sx_control_height(a), lw = 0, y = pad;
    for (int k = 0; k < s->nlab; k++) {
        int x, h;
        sx_widget_size(s->lab[k], &x, &h);
        if (x > lw)
            lw = x;
    }
    int fx = pad + lw + pad, fw = w->w - fx - pad, k = 0;
    SxWidget *rows[] = { s->name, s->person, s->address, NULL, s->imap_host, s->imap_port, s->imap_sec, s->imap_user,
                         s->imap_pw, NULL, s->smtp_host, s->smtp_port, s->smtp_sec, s->smtp_user, s->smtp_pw };
    int heading = 0;
    for (size_t r = 0; r < sizeof rows / sizeof rows[0]; r++) {
        if (!rows[r]) {                     /* a heading: Incoming, Outgoing; a line over it */
            s->line_y[heading] = y + pad / 2;
            SxWidget *hd = heading++ ? s->h_out : s->h_in;
            int hw, hh;
            sx_widget_size(hd, &hw, &hh);
            y += pad + pad / 2;
            sx_widget_place(hd, pad, y, hw, hh);
            y += hh + pad / 2;
            continue;
        }
        int x, h;
        sx_widget_size(s->lab[k], &x, &h);
        sx_widget_place(s->lab[k], pad, y + (ch - h) / 2, x, h);
        int width = rows[r] == s->imap_port || rows[r] == s->smtp_port ? sx_px(a, 90) : fw;
        if (rows[r] == s->imap_sec || rows[r] == s->smtp_sec)
            width = sx_px(a, 280) < fw ? sx_px(a, 280) : fw;
        SxWidget *eye = rows[r] == s->imap_pw ? s->eye_in : rows[r] == s->smtp_pw ? s->eye_out : NULL;
        SxWidget *show = rows[r] == s->imap_pw ? s->show_in : rows[r] == s->smtp_pw ? s->show_out : NULL;
        if (eye) {                          /* the keyring, beside the password */
            width -= ch + pad / 2;
            sx_widget_place(eye, fx + width + pad / 2, y, ch, ch);
        }
        if (show) {                         /* the eye, right beside the field */
            width -= ch + pad / 2;
            sx_widget_place(show, fx + width + pad / 2, y, ch, ch);
        }
        sx_widget_place(rows[r], fx, y, width, ch);
        y += ch + pad / 2;
        k++;
    }
    int shw, shh;                           /* the signature: under what you write, after "-- " */
    sx_widget_size(s->sig_lab, &shw, &shh);
    s->line_y[2] = y + pad / 2;
    y += pad + pad / 2;
    sx_widget_place(s->sig_lab, pad, y, shw, shh);
    y += shh + pad / 2;
    int least = sx_textbox_row_height(s->sig) * 2 + 2 * sx_px(a, 6);
    int nh = sx_para_height(s->note, w->w - 2 * pad), rest = sx_px(a, 8) + pad / 2 + nh + pad + ch + pad;
    int most = DisplayHeight(a->dpy, DefaultScreen(a->dpy)) * 9 / 10 - y - rest;    /* never past the screen */
    if (s->sig_h > most)
        s->sig_h = most;
    if (s->sig_h < least)
        s->sig_h = least;
    sx_widget_place(s->sig, pad, y, w->w - 2 * pad, s->sig_h);
    y += s->sig_h;
    sx_widget_place(s->grip, pad, y, w->w - 2 * pad, sx_px(a, 8));     /* drag: taller or shorter */
    y += sx_px(a, 8);
    sx_widget_place(s->note, pad, y + pad / 2, w->w - 2 * pad, nh);
    int need = y + pad / 2 + nh + pad + ch + pad;
    if (need > w->h)                        /* a taller signature: the window grows with it */
        XResizeWindow(a->dpy, w->win, (unsigned) w->w, (unsigned) need);
    int bw, bh;
    sx_widget_size(s->b_save, &bw, &bh);
    sx_widget_place(s->b_save, w->w - pad - bw, w->h - pad - ch, bw, ch);
    int cw, chh;                            /* Check connection: left of Save */
    sx_widget_size(s->b_check, &cw, &chh);
    sx_widget_place(s->b_check, w->w - 2 * pad - bw - cw, w->h - pad - ch, cw, ch);
    sx_widget_size(s->b_remove, &bw, &bh);
    sx_widget_place(s->b_remove, pad, w->h - pad - ch, bw, ch);
}

static void set_paint(SxWindow *w, SxCanvas *c, void *d)
{
    Set *s = d;
    int pad = sx_px(w->app, 10);
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
    for (int k = 0; k < 3; k++)             /* over each heading: a line */
        if (s->line_y[k] > 0)
            sx_fill(c, &w->app->theme.border, pad, s->line_y[k], w->w - 2 * pad, 1);
}

/* the signature's height: dragged, and kept (slynxmail's sig-rows) for every mailbox's window */
static void sig_drag(SxWidget *g, int moved, int phase, void *d)
{
    Set *s = d;
    int rh = sx_textbox_row_height(s->sig), pad = 2 * sx_px(g->win->app, 6);
    if (phase == SX_GRIP_START) {
        s->sig_from = s->sig_h;
        return;
    }
    s->sig_h = s->sig_from + moved;
    if (phase == SX_GRIP_DONE) {
        int rows = (s->sig_h - pad + rh / 2) / (rh > 0 ? rh : 1);
        rows = rows < 2 ? 2 : rows > 40 ? 40 : rows;
        s->sig_h = rows * rh + pad;
        char v[16];
        snprintf(v, sizeof v, "%d", rows);
        sx_setting_put("slynxmail", "sig-rows", v);
        sx_settings_save(M.app, "slynxmail");
    }
    sx_window_relayout(s->win);
}

/* slynx's keyring in use (~/.config/slynx/keyring: use = yes): then the eye opens it in slynxsys */
static int keyring_ours(void)
{
    char p[1024], line[256];
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(p, sizeof p, "%s/slynx/keyring", x);
    else
        snprintf(p, sizeof p, "%s/.config/slynx/keyring", h ? h : "");
    FILE *f = fopen(p, "re");
    int on = 0;
    while (f && fgets(line, sizeof line, f)) {
        char v[16];
        if (sscanf(line, " use = %15s", v) == 1)
            on = !strcmp(v, "yes");
    }
    if (f)
        fclose(f);
    return on;
}

/* the eye: the password field shown as you typed it, or as dots again */
static void on_show(SxWidget *w, void *d)
{
    Set *s = d;
    int k = w == s->show_out;
    SxWidget *f = k ? s->smtp_pw : s->imap_pw;
    s->shown[k] = !s->shown[k];
    sx_entry_secret(f, !s->shown[k]);
    sx_widget_redraw(f);
}

static void on_eye(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char p0[] = "slynxsys", p1[] = "--page", p2[] = "security/keyring";
    char *argv[] = { p0, p1, p2, NULL };
    sx_spawn(argv, NULL);
}

static Set *CHECKING;                   /* the window whose Check connection runs (one at a time) */
static unsigned CHECK_ID;

static void set_gone(SxWindow *w, void *d)
{
    Set *s = d;
    (void) w;
    if (CHECKING == s)
        CHECKING = NULL;                    /* its answer has nowhere to go now */
    if (s->i >= 0 && s->i < M.na && M.box[s->i].settings == s->win)
        M.box[s->i].settings = NULL;
    free(s);
}

/* the window's fields as a mailbox; 0 (said in the window) when something needed is missing */
static int set_read(Set *s, Account *out)
{
    Account a = { 0 };
    if (s->i >= 0)
        a = M.acc[s->i];
    mail_copy(a.name, sizeof a.name, sx_entry_get(s->name));
    mail_copy(a.person, sizeof a.person, sx_entry_get(s->person));
    mail_copy(a.address, sizeof a.address, sx_entry_get(s->address));
    mail_copy(a.imap_host, sizeof a.imap_host, sx_entry_get(s->imap_host));
    mail_copy(a.imap_user, sizeof a.imap_user, sx_entry_get(s->imap_user));
    mail_copy(a.smtp_host, sizeof a.smtp_host, sx_entry_get(s->smtp_host));
    mail_copy(a.smtp_user, sizeof a.smtp_user, sx_entry_get(s->smtp_user));
    mail_copy(a.signature, sizeof a.signature, sx_textbox_get(s->sig));
    for (size_t l = strlen(a.signature); l && strchr(" \t\n\r", a.signature[l - 1]); l--)
        a.signature[l - 1] = 0;
    if (!strncmp(a.signature, "-- \n", 4))      /* the "-- " line is put by itself */
        memmove(a.signature, a.signature + 4, strlen(a.signature + 4) + 1);
    a.imap_port = atoi(sx_entry_get(s->imap_port));
    a.smtp_port = atoi(sx_entry_get(s->smtp_port));
    a.imap_sec = sx_dropdown_get(s->imap_sec);
    a.smtp_sec = sx_dropdown_get(s->smtp_sec);
    for (char *p = a.imap_host; *p; p++)
        if (*p == ' ')
            *p = 0;
    if (!*a.imap_host || !*a.imap_user || a.imap_port <= 0) {
        sx_para_set(s->note, _("The incoming server, its port and your user name are needed."));
        sx_window_relayout(s->win);
        return 0;
    }
    if ((a.imap_sec == SEC_NONE && !net_local(a.imap_host)) || (*a.smtp_host && a.smtp_sec == SEC_NONE && !net_local(a.smtp_host))) {
        sx_para_set(s->note, _("Without encryption only to this computer: your password would go over the network readable."));
        sx_window_relayout(s->win);
        return 0;
    }
    *out = a;
    return 1;
}

/* ---- Check connection: what the fields say, tried in a thread (logged in, out again; nothing
 * saved, nothing sent); the answer comes back through the pipe into the window ---- */
typedef struct {
    Account a;
    char pw[512], spw[512];
    unsigned id;
} Check;

static void *check_thread(void *d)
{
    Check *c = d;
    char in[200], out[200] = "", e[300] = "";
    if (imap_check(&c->a, c->pw, e, sizeof e))
        snprintf(in, sizeof in, "%s", _("Incoming: logged in."));
    else
        snprintf(in, sizeof in, _("Incoming: %.170s"), e);
    if (*c->a.smtp_host) {
        *e = 0;
        if (smtp_send(&c->a, *c->spw ? c->spw : c->pw, *c->a.address ? c->a.address : c->a.imap_user, NULL, 0,
                      NULL, 0, e, sizeof e))
            snprintf(out, sizeof out, "%s", _("Outgoing: logged in."));
        else
            snprintf(out, sizeof out, _("Outgoing: %.170s"), e);
    }
    Note n = { N_CHECKED, -1, -1, c->id, 0, "" };
    snprintf(n.text, sizeof n.text, "%.114s%s%.114s", in, *out ? "  " : "", out);
    (void) !write(M.pipe[1], &n, sizeof n);
    explicit_bzero(c->pw, sizeof c->pw);
    explicit_bzero(c->spw, sizeof c->spw);
    free(c);
    return NULL;
}

static void check_answer(const Note *n)
{
    if (!CHECKING || n->uid != CHECK_ID)
        return;                             /* its window was closed meanwhile */
    sx_para_set(CHECKING->note, n->text);
    sx_widget_disable(CHECKING->b_check, 0);
    sx_window_relayout(CHECKING->win);
    CHECKING = NULL;
}

static void set_check(SxWidget *w, void *d)
{
    (void) w;
    Set *s = d;
    if (CHECKING)
        return;                             /* one runs already */
    Account a;
    if (!set_read(s, &a))
        return;
    Check *c = calloc(1, sizeof *c);
    if (!c)
        return;
    c->a = a;
    const char *pw = sx_entry_get(s->imap_pw), *spw = sx_entry_get(s->smtp_pw);
    if (*pw)                                /* typed: that one; else the one it has */
        mail_copy(c->pw, sizeof c->pw, pw);
    else if (s->i >= 0)
        account_password(&M.acc[s->i], 0, c->pw, sizeof c->pw);
    if (*spw)
        mail_copy(c->spw, sizeof c->spw, spw);
    else if (s->i >= 0)
        account_password(&M.acc[s->i], 1, c->spw, sizeof c->spw);
    if (!*c->pw) {
        free(c);
        sx_para_set(s->note, _("Type the password first."));
        sx_window_relayout(s->win);
        return;
    }
    c->id = ++CHECK_ID;
    pthread_t th;
    if (pthread_create(&th, NULL, check_thread, c)) {
        explicit_bzero(c, sizeof *c);
        free(c);
        return;
    }
    pthread_detach(th);
    CHECKING = s;
    sx_widget_disable(s->b_check, 1);
    sx_para_set(s->note, _("Checking…"));
    sx_window_relayout(s->win);
}

static void set_save(SxWidget *w, void *d)
{
    (void) w;
    Set *s = d;
    Account a;
    if (!set_read(s, &a))
        return;
    if (!*a.name)
        mail_copy(a.name, sizeof a.name, *a.address ? a.address : a.imap_user);
    if (s->i < 0) {
        if (M.na >= MAIL_ACCOUNTS)
            return;
        account_new_id(M.acc, M.na, *a.address ? a.address : a.imap_user, a.id, sizeof a.id);
        s->i = M.na++;
        M.box[s->i].settings = s->win;
    } else if (strcmp(a.imap_host, M.acc[s->i].imap_host) || strcmp(a.imap_user, M.acc[s->i].imap_user)) {
        store_forget(&M.acc[s->i]);         /* another mailbox now: the old one's cache goes */
    }
    M.acc[s->i] = a;
    const char *pw = sx_entry_get(s->imap_pw), *spw = sx_entry_get(s->smtp_pw);
    int kept = 0;                       /* no keyring took one: kept in memory, said so */
    char why[300] = "";
    if (*pw && !account_password_store(&a, 0, pw)) {
        snprintf(why, sizeof why, "%s", sx_secret_why());
        account_password_keep(&a, 0, pw);
        kept = 1;
    }
    if (*spw && !account_password_store(&a, 1, spw)) {
        snprintf(why, sizeof why, "%s", sx_secret_why());
        account_password_keep(&a, 1, spw);
        kept = 1;
    }
    sx_entry_set(s->imap_pw, "");
    sx_entry_set(s->smtp_pw, "");
    if (!accounts_save(M.acc, M.na)) {
        sx_para_set(s->note, _("Couldn't write ~/.config/slynx/mail."));
        sx_window_relayout(s->win);
        return;
    }
    if (kept)
        snprintf(M.said, sizeof M.said, "%.190s %.100s", why, _("The password is kept until slynxmail closes, then asked for again."));
    unload_box(s->i);
    load_box(s->i);
    start(s->i);
    fill_pickers();
    rebuild();
    sx_window_close(s->win);
}

static void remove_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked;
    int i = (int) (intptr_t) d;
    if (button != 1 || i < 0 || i >= M.na)
        return;
    if (M.box[i].settings)
        sx_window_close(M.box[i].settings);
    for (int k = 0; k < MAIL_ACCOUNTS; k++)
        imap_stop(k), M.box[k].gen = 0;
    store_forget(&M.acc[i]);
    account_password_clear(&M.acc[i]);
    unload_box(i);
    for (int k = i; k < M.na - 1; k++) {
        M.acc[k] = M.acc[k + 1];
        SxWindow *sw = M.box[k + 1].settings;
        M.box[k].settings = sw;
    }
    M.na--;
    M.box[M.na].settings = NULL;
    *M.said = 0;
    accounts_save(M.acc, M.na);
    restart_all();
}

static void set_remove(SxWidget *w, void *d)
{
    (void) w;
    Set *s = d;
    if (s->i < 0) {
        sx_window_close(s->win);
        return;
    }
    char t[600];
    snprintf(t, sizeof t, _("Remove %s from slynxmail? Its mail stays on the server; its copy here and its "
                            "passwords in the keyring go."), M.acc[s->i].name);
    const char *b[] = { _("Cancel"), _("Remove") };
    SxAskOpts o = { 0 };
    o.red = 1;
    sx_ask_full(M.app, s->win, _("Remove a mailbox"), t, b, 2, &o, remove_answer, (void *) (intptr_t) s->i);
}

static SxWidget *row(Set *s, const char *label, const char *value, const char *hint)
{
    s->lab[s->nlab++] = sx_label_new(s->win, label, SX_LABEL_NORMAL);
    return sx_entry_new(s->win, value, hint);
}

static void settings_open(int i)
{
    if (i >= 0 && M.box[i].settings) {
        XRaiseWindow(M.app->dpy, M.box[i].settings->win);
        return;
    }
    Set *s = calloc(1, sizeof *s);
    if (!s)
        return;
    s->i = i;
    Account a = { 0 };
    if (i >= 0)
        a = M.acc[i];
    else
        a.imap_port = 993, a.smtp_port = 465;
    char title[300];
    mail_copy(title, sizeof title, i >= 0 ? a.name : _("A new mailbox"));
    s->win = sx_window_new(M.app, title, 560, 860, 420, 700, set_paint, NULL, s);
    s->win->on_destroy = set_gone;
    if (i >= 0)
        M.box[i].settings = s->win;
    char port[16], sport[16];
    snprintf(port, sizeof port, "%d", a.imap_port);
    snprintf(sport, sizeof sport, "%d", a.smtp_port);
    s->name = row(s, _("Name"), a.name, _("as the list shows it"));
    s->person = row(s, _("Your name"), a.person, "");
    s->address = row(s, _("Address"), a.address, "you@example.org");
    s->h_in = sx_label_new(s->win, _("Incoming (IMAP)"), SX_LABEL_BOLD);
    s->imap_host = row(s, _("Server"), a.imap_host, "mail.example.org");
    s->imap_port = row(s, _("Port"), port, "993");
    sx_entry_digits(s->imap_port, 1);
    s->lab[s->nlab++] = sx_label_new(s->win, _("Encryption"), SX_LABEL_NORMAL);
    SEC_SHOWN[0] = _("SSL/TLS");
    SEC_SHOWN[1] = _("STARTTLS");
    SEC_SHOWN[2] = _("None (this computer only)");
    s->imap_sec = sx_dropdown_new(s->win, SEC_SHOWN, 3, a.imap_sec);
    s->imap_user = row(s, _("User name"), a.imap_user, "you@example.org");
    char has[512];
    int got = i >= 0 && account_password(&a, 0, has, sizeof has);
    int mem = i >= 0 && account_password_kept(&a, 0);
    s->imap_pw = row(s, _("Password"), "", mem ? _("kept until slynxmail closes (type to change)")
                                           : got ? _("in the keyring (type to change)") : "");
    sx_entry_secret(s->imap_pw, 1);
    s->h_out = sx_label_new(s->win, _("Outgoing (SMTP), for sending"), SX_LABEL_BOLD);
    s->smtp_host = row(s, _("Server"), a.smtp_host, "mail.example.org");
    s->smtp_port = row(s, _("Port"), sport, "465");
    sx_entry_digits(s->smtp_port, 1);
    s->lab[s->nlab++] = sx_label_new(s->win, _("Encryption"), SX_LABEL_NORMAL);
    s->smtp_sec = sx_dropdown_new(s->win, SEC_SHOWN, 3, a.smtp_sec);
    s->smtp_user = row(s, _("User name"), a.smtp_user, _("empty: the same"));
    got = i >= 0 && account_password(&a, 1, has, sizeof has);
    explicit_bzero(has, sizeof has);
    mem = i >= 0 && account_password_kept(&a, 1);
    s->smtp_pw = row(s, _("Password"), "", mem ? _("kept until slynxmail closes (type to change)")
                                           : got ? _("in the keyring (type to change)") : _("empty: the same"));
    sx_entry_secret(s->smtp_pw, 1);
    SxWidget **shows[] = { &s->show_in, &s->show_out };   /* the eye: what you typed, shown or hidden */
    for (int k = 0; k < 2; k++) {
        *shows[k] = sx_button_new(s->win, "", SX_BUTTON_NORMAL);
        sx_button_set_icon(*shows[k], "view-reveal", _("Show or hide the password"));
        sx_widget_on_change(*shows[k], on_show, s);
    }
    if (keyring_ours()) {
        SxWidget **eyes[] = { &s->eye_in, &s->eye_out };
        for (int k = 0; k < 2; k++) {
            *eyes[k] = sx_button_new(s->win, "", SX_BUTTON_NORMAL);
            sx_button_set_icon(*eyes[k], "slynx-keyring", _("Open the keyring"));
            sx_widget_on_change(*eyes[k], on_eye, NULL);
        }
    }
    s->sig_lab = sx_label_new(s->win, _("Signature"), SX_LABEL_BOLD);
    s->sig = sx_textbox_new(s->win, a.signature, 4);
    s->sig_h = sx_textbox_row_height(s->sig) * sx_setting_int("slynxmail", "sig-rows", 4, 2, 40) + 2 * sx_px(M.app, 6);
    s->grip = sx_grip_new(s->win, 0);
    sx_grip_on_drag(s->grip, sig_drag, s);
    s->note = sx_para_new(s->win, "", SX_LABEL_DIM);
    s->b_save = sx_button_new(s->win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(s->b_save, set_save, s);
    s->b_check = sx_button_new(s->win, _("Check connection"), SX_BUTTON_NORMAL);
    sx_widget_on_change(s->b_check, set_check, s);
    s->b_remove = sx_button_new(s->win, i >= 0 ? _("Remove this mailbox") : _("Cancel"), i >= 0 ? SX_BUTTON_DANGER : SX_BUTTON_NORMAL);
    sx_widget_on_change(s->b_remove, set_remove, s);
    s->win->layout = set_layout;
    sx_window_relayout(s->win);
}

/* ---- the main window ---- */
static void grip_drag(SxWidget *w, int moved, int phase, void *d)
{
    (void) w, (void) d;
    if (phase == SX_GRIP_START) {
        M.split_from = (int) (M.split * (M.list_bottom - M.list_top));
        return;
    }
    int room = M.list_bottom - M.list_top;
    if (room <= 0)
        return;
    double s = (double) (M.split_from + moved) / room;
    M.split = s < 0.2 ? 0.2 : s > 0.8 ? 0.8 : s;
    sx_window_relayout(M.win);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_px(a, 8), ch = sx_control_height(a), x = pad, y = pad, bw, bh;
    int right = w->w - pad;
    sx_widget_size(M.b_boxes, &bw, &bh);
    sx_widget_place(M.b_boxes, right - bw, y, bw, ch);
    right -= bw + pad / 2;
    sx_widget_size(M.b_refresh, &bw, &bh);
    sx_widget_place(M.b_refresh, right - bw, y, bw, ch);
    right -= bw + pad / 2;
    sx_widget_size(M.b_write, &bw, &bh);
    sx_widget_place(M.b_write, right - bw, y, bw, ch);
    right -= bw + pad / 2;
    sx_widget_size(M.b_contacts, &bw, &bh);
    sx_widget_place(M.b_contacts, right - bw, y, bw, ch);
    right -= bw + pad / 2;
    sx_widget_place(M.b_trash, right - ch * 3 / 2, y, ch * 3 / 2, ch);    /* the cat: a wide one */
    right -= ch * 3 / 2 + pad;
    int dw = sx_px(a, 200);
    sx_widget_place(M.pick_box, x, y, dw, ch);
    x += dw + pad / 2;
    sx_widget_place(M.pick_folder, x, y, sx_px(a, 160), ch);
    x += sx_px(a, 160) + pad / 2;
    if (N_TAGS) {                           /* the tags, as the mailboxes: with your first tag */
        sx_widget_place(M.pick_tag, x, y, sx_px(a, 140), ch);
        x += sx_px(a, 140) + pad;
    } else {
        x += pad / 2;
    }
    sx_widget_size(M.unread, &bw, &bh);
    sx_widget_place(M.unread, x, y + (ch - bh) / 2, bw, bh);
    x += bw + pad;
    sx_widget_place(M.search, x, y, right - x > sx_px(a, 120) ? right - x : sx_px(a, 120), ch);
    y += ch + pad;
    int sh;
    sx_widget_size(M.status, &bw, &sh);
    int bottom = w->h - sh - pad;
    sx_widget_place(M.status, pad, bottom + pad / 2, w->w - 2 * pad, sh);
    M.list_top = y, M.list_bottom = bottom;
    if (M.na == 0) {                        /* nothing yet: two ways in */
        int tw = w->w - 2 * pad;
        int th = sx_para_height(M.empty, tw);
        sx_widget_place(M.empty, pad, y + pad * 2, tw, th);
        int b1, b2;
        sx_widget_size(M.b_import, &b1, &bh);
        sx_widget_size(M.b_add, &b2, &bh);
        sx_widget_place(M.b_import, pad, y + pad * 3 + th, b1, ch);
        sx_widget_place(M.b_add, pad * 2 + b1, y + pad * 3 + th, b2, ch);
        int off = -sx_px(a, 5000);
        sx_widget_place(M.list, off, 0, 10, 10);
        sx_widget_place(M.grip, off, 0, 10, 10);
        sx_widget_place(M.subject, off, 0, 10, 10);
        sx_widget_place(M.head, off, 0, 10, 10);
        sx_widget_place(M.atts, off, 0, 10, 10);
        sx_widget_place(M.body, off, 0, 10, 10);
        sx_widget_place(M.b_reply, off, 0, 10, 10);
        sx_widget_place(M.b_reply_all, off, 0, 10, 10);
        sx_widget_place(M.b_forward, off, 0, 10, 10);
        sx_widget_place(M.b_html, off, 0, 10, 10);
        sx_widget_place(M.b_html_full, off, 0, 10, 10);
        return;
    }
    /* the list on the left, the mail on the right, a grip between them */
    int room = w->w, lw = (int) (room * M.split), gw = sx_px(a, 8);
    M.list_top = 0, M.list_bottom = room;  /* what the grip's share is of: the width */
    sx_widget_place(M.list, 0, y, lw, bottom - y);
    sx_widget_place(M.grip, lw, y, gw, bottom - y);
    int rx = lw + gw + pad, rw = w->w - rx - pad;
    if (rw < sx_px(a, 80))
        rw = sx_px(a, 80);
    {                                       /* Reply, Reply all, Forward: a row over the mail */
        SxWidget *b[] = { M.b_reply, M.b_reply_all, M.b_forward };
        int bx = rx;
        for (int k = 0; k < 3; k++) {
            sx_widget_size(b[k], &bw, &bh);
            sx_widget_place(b[k], M.have_cur ? bx : -sx_px(a, 5000), y, bw, ch);
            bx += bw + pad / 2;
        }
        int html = M.have_cur && M.cur_raw && M.cur.has_html, fw2, fh;   /* Private HTML, HTML full: right end */
        sx_widget_size(M.b_html_full, &fw2, &fh);
        sx_widget_size(M.b_html, &bw, &bh);
        sx_widget_place(M.b_html_full, html ? rx + rw - fw2 : -sx_px(a, 5000), y, fw2, ch);
        sx_widget_place(M.b_html, html ? rx + rw - fw2 - pad / 2 - bw : -sx_px(a, 5000), y, bw, ch);
        if (M.have_cur)
            y += ch + pad;
    }
    int sw2, shh;
    sx_widget_size(M.subject, &sw2, &shh);
    sx_widget_place(M.subject, rx, y, rw, shh);
    y += shh + pad / 2;
    int hh = sx_textbox_rows_for(M.head, rw) * sx_textbox_row_height(M.head);
    sx_widget_place(M.head, rx, y, rw, hh);
    y += hh + pad;
    M.rule_x = rx, M.rule_y = y, M.rule_w = rw;     /* the header ends here: a line, then the message */
    y += 1 + pad;
    if (M.have_cur && M.cur.n_att) {
        int rows = M.cur.n_att < 3 ? M.cur.n_att : 3;
        int rh = sx_font_height(a->font) + 2 * sx_px(a, a->theme.spacing);
        sx_widget_place(M.atts, rx, y, rw, rows * rh + 2);
        y += rows * rh + 2 + pad / 2;
    }
    sx_widget_place(M.body, rx, y, rw, bottom - y > ch ? bottom - y : ch);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
    if (M.have_cur && M.na)
        sx_fill(c, &w->app->theme.border, M.rule_x, M.rule_y, M.rule_w, 1);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w, (void) d;
    if (ks == XK_Delete && w->focus == M.list) {   /* Del: trash it; Shift+Del: delete now (asked) */
        act(state & ShiftMask ? A_DELETE : A_TRASH);
        return 1;
    }
    if ((ks == XK_a || ks == XK_A) && !(state & (ControlMask | Mod1Mask)) && w->focus == M.list) {
        act(A_ARCHIVE);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_n || ks == XK_N)) {
        write_mail(WRITE_NEW);
        return 1;
    }
    if ((state & ControlMask) && (state & ShiftMask) && (ks == XK_c || ks == XK_C)) {
        contacts_open();
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_r || ks == XK_R)) {
        write_mail(state & ShiftMask ? WRITE_REPLY_ALL : WRITE_REPLY);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_l || ks == XK_L)) {
        write_mail(WRITE_FORWARD);
        return 1;
    }
    if (ks == XK_F5) {
        on_refresh(NULL, NULL);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_f || ks == XK_F)) {
        sx_window_focus(M.win, M.search);
        return 1;
    }
    if (ks == XK_Escape && w->focus == M.search && *sx_entry_get(M.search)) {
        sx_entry_set(M.search, "");
        rebuild_now(M.app, NULL);
        return 1;
    }
    return 0;
}

/* ---- slynxmail mailto:… (a link in the browser): the slynxmail that runs opens it ----
 * It listens on $XDG_RUNTIME_DIR/slynxmail.sock (yours only); a second slynxmail just hands the
 * link over and is gone, so your mailboxes are never logged into twice. */
static void sock_path(char *out, size_t n)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    if (run && *run)
        snprintf(out, n, "%s/slynxmail.sock", run);
    else
        snprintf(out, n, "/tmp/slynxmail-%u.sock", (unsigned) getuid());
}

static int hand_over(const char *what)     /* 1: the running one has it */
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    sock_path(a.sun_path, sizeof a.sun_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return 0;
    int ok = connect(fd, (struct sockaddr *) &a, sizeof a) == 0;
    if (ok) {
        size_t k = strlen(what);
        ok = write(fd, what, k) == (ssize_t) k && write(fd, "\n", 1) == 1;
    }
    close(fd);
    return ok;
}

static void open_line(const char *line)
{
    if (!strncasecmp(line, "mailto:", 7) && M.na)
        compose_mailto(box_for_new(), line);
}

static void sock_ready(SxApp *app, void *data)
{
    (void) app;
    int lfd = (int) (intptr_t) data;
    int fd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0)
        return;
    struct timeval tv = { 1, 0 };                   /* a line, at once; never waited for long */
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    static char line[70000];
    size_t got = 0;
    ssize_t k;
    while (got + 1 < sizeof line && (k = read(fd, line + got, sizeof line - 1 - got)) > 0)
        got += (size_t) k;
    close(fd);
    line[got] = 0;
    char *nl = strchr(line, '\n');
    if (nl)
        *nl = 0;
    if (*line)
        open_line(line);
}

static void listen_for_opens(void)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    sock_path(a.sun_path, sizeof a.sun_path);
    int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (probe >= 0 && connect(probe, (struct sockaddr *) &a, sizeof a) == 0) {
        close(probe);                   /* another slynxmail listens: it keeps doing it */
        return;
    }
    if (probe >= 0)
        close(probe);
    unlink(a.sun_path);                 /* one left behind */
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return;
    if (bind(fd, (struct sockaddr *) &a, sizeof a) || listen(fd, 4) || !sx_watch(M.app, fd, sock_ready, (void *) (intptr_t) fd))
        close(fd);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--version")) {
            char v[600];
            sx_version_text(v, sizeof v);
            puts(v);
            return 0;
        }
    if (argc > 1 && !strncmp(argv[1], "slynxmail-link:", 15))
        return open_link(argv[1]);          /* a link from an "As HTML" window: ask, then the browser */
    if (getuid() == 0) {                    /* root's home has no mail, no keyring: never yours */
        fprintf(stderr, "slynxmail: not as root; start it as yourself\n");
        return 1;
    }
    const char *open_this = NULL;
    if (argc > 1 && !strncasecmp(argv[1], "mailto:", 7)) {     /* a link: to the slynxmail that runs */
        if (hand_over(argv[1]))
            return 0;
        open_this = argv[1];
    }
    SxApp *a = sx_open();
    if (!a) {
        fprintf(stderr, "slynxmail: no X display\n");
        return 1;
    }
    M.app = a;
    M.split = 0.5;
    M.sort_col = 1;
    if (pipe2(M.pipe, O_CLOEXEC | O_NONBLOCK)) {
        fprintf(stderr, "slynxmail: no pipe\n");
        return 1;
    }
    contacts_start();                       /* before the mailboxes: a contact's mail never into Junk */
    imap_start(M.pipe[1]);
    sx_watch(a, M.pipe[0], on_pipe, NULL);
    M.na = accounts_load(M.acc, MAIL_ACCOUNTS);
    open_dirs_left();
    imap_trash_every(sx_setting_int("slynxmail", "trash-every", 0, 0, 365));
    imap_sync_every(sx_setting_int("slynxmail", "check-every", 5, 1, 120));
    M.started = time(NULL);
    a->on_settings = settings_saved;
    M.win = sx_window_new(a, "slynxmail", 1200, 860, 640, 480, paint, NULL, NULL);
    sx_window_main(M.win);
    M.win->on_key = on_key;
    M.pick_box = sx_dropdown_new(M.win, NULL, 0, 0);
    sx_widget_on_change(M.pick_box, on_filter, NULL);
    M.pick_folder = sx_dropdown_new(M.win, NULL, 0, 0);
    sx_widget_on_change(M.pick_folder, on_filter, NULL);
    M.unread = sx_check_new(M.win, _("Unread"), 0);
    sx_widget_on_change(M.unread, on_filter, NULL);
    M.pick_tag = sx_dropdown_new(M.win, NULL, 0, 0);
    sx_dropdown_use_menu(M.pick_tag, tag_picker_menu, NULL);
    sx_widget_tip(M.pick_tag, _("Only the mails with this tag (by hand, or from their contact)"));
    tags_read();
    M.search = sx_entry_new(M.win, "", _("Search: sender, receiver, subject"));
    sx_entry_live(M.search, 1);
    sx_entry_clearable(M.search, 1);        /* ×: the whole list again */
    sx_entry_search(M.search, 1);
    sx_widget_on_change(M.search, on_filter, NULL);
    M.b_trash = sx_button_new(M.win, "", SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_trash, on_trash, NULL);
    sx_button_on_menu(M.b_trash, on_trash_menu, NULL);
    M.b_write = sx_button_new(M.win, _("Write…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(M.b_write, on_write, (void *) (intptr_t) WRITE_NEW);
    sx_widget_tip(M.b_write, _("A new mail (Ctrl+N)"));
    M.b_contacts = sx_button_new(M.win, _("Contacts"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_contacts, on_contacts, NULL);
    sx_widget_tip(M.b_contacts, _("Your contact book (Ctrl+Shift+C)"));
    M.b_reply = sx_button_new(M.win, _("Reply"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_reply, on_write, (void *) (intptr_t) WRITE_REPLY);
    sx_widget_tip(M.b_reply, _("Ctrl+R"));
    M.b_reply_all = sx_button_new(M.win, _("Reply all"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_reply_all, on_write, (void *) (intptr_t) WRITE_REPLY_ALL);
    sx_widget_tip(M.b_reply_all, _("Ctrl+Shift+R"));
    M.b_forward = sx_button_new(M.win, _("Forward"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_forward, on_write, (void *) (intptr_t) WRITE_FORWARD);
    sx_widget_tip(M.b_forward, _("Ctrl+L"));
    M.b_html = sx_button_new(M.win, _("Private HTML"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_html, on_html, NULL);
    sx_widget_tip(M.b_html, _("The mail as its sender made it, in a locked browser window: no JavaScript, "
                              "nothing loaded from the web"));
    M.b_html_full = sx_button_new(M.win, _("HTML full"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_html_full, on_html, (void *) 1);
    sx_widget_tip(M.b_html_full, _("The same, with its pictures from the web (only pictures, still no JavaScript): "
                                   "the sender learns you opened it"));
    M.b_refresh = sx_button_new(M.win, _("Sync now"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_refresh, on_refresh, NULL);
    sx_widget_tip(M.b_refresh, _("Fetch new mail now (F5)"));
    M.b_boxes = sx_button_new(M.win, _("Mailboxes ▾"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_boxes, on_boxes, NULL);
    M.list = sx_list_new(M.win, NULL, 0, -1);
    M.box_col = -1;                         /* the columns' names: set by the first list */
    sx_list_on_sort(M.list, on_sort, NULL);
    sx_widget_on_change(M.list, on_pick, NULL);
    sx_list_on_menu(M.list, on_row_menu, NULL);
    sx_list_multi(M.list, 1);               /* Ctrl / Shift + click, dragged over: several at once */
    sx_list_on_action(M.list, on_row_icon, NULL);
    sx_list_actions_on_hover(M.list, 1);    /* ☆ ⊘ × only on the row under the mouse */
    M.grip = sx_grip_new(M.win, 1);
    sx_grip_on_drag(M.grip, grip_drag, NULL);
    M.subject = sx_label_new(M.win, "", SX_LABEL_HEADING);
    M.head = sx_textbox_new(M.win, "", 3);
    sx_textbox_readonly(M.head, 1);
    sx_textbox_wrap(M.head, 1);
    sx_textbox_on_link(M.head, on_text_link, NULL);     /* an address: Write to …, Copy address */
    sx_textbox_on_menu(M.head, on_text_menu, NULL);
    M.atts = sx_list_new(M.win, NULL, 0, -1);
    sx_list_on_action(M.atts, on_save_att, NULL);
    sx_list_on_activate(M.atts, open_att, NULL);   /* a double click: opened (pictures, PDFs: slynxview) */
    sx_widget_show(M.atts, 0);
    M.body = sx_textbox_new(M.win, "", 10);
    sx_textbox_readonly(M.body, 1);
    sx_textbox_wrap(M.body, 1);
    sx_textbox_on_link(M.body, on_text_link, NULL);     /* its addresses: a click, a question, the browser */
    sx_textbox_on_menu(M.body, on_text_menu, NULL);     /* a right click: Copy, Write to …, Copy address */
    M.status = sx_label_new(M.win, "", SX_LABEL_DIM);
    M.empty = sx_para_new(M.win, _("No mailboxes yet. Bring Thunderbird's in (passwords too, when it has no primary "
                                   "password), or add one by hand."), SX_LABEL_NORMAL);
    M.b_import = sx_button_new(M.win, _("From Thunderbird"), SX_BUTTON_ACCENT);
    sx_widget_on_change(M.b_import, on_empty_btn, (void *) 1);
    M.b_add = sx_button_new(M.win, _("Add a mailbox…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.b_add, on_empty_btn, NULL);
    M.win->layout = layout;                 /* now that its widgets are there */
    sx_window_relayout(M.win);
    for (int i = 0; i < M.na; i++)
        load_box(i);
    mail_tray_start(a);                     /* in the tray while it runs: the logo and the unread count */
    fill_pickers();
    rebuild_now(a, NULL);
    for (int i = 0; i < M.na; i++)
        start(i);
    status();
    sx_window_focus(M.win, M.list);
    listen_for_opens();
    if (open_this)
        open_line(open_this);
    sx_main(a);
    M.list = NULL;                          /* its window is gone: nothing redraws it now (the book's wipe) */
    for (int i = 0; i < MAIL_ACCOUNTS; i++)
        imap_stop(i);
    open_dir_clear();                       /* the copies opened from mails go */
    contacts_forget();                      /* the contact book wiped from memory */
    sx_close(a);
    return 0;
}
