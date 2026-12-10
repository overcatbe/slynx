/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your mailboxes (apps/mail): ~/.config/slynx/mail, a [section] per mailbox, its id:
 *
 *   [work]
 *   name = Work
 *   address = me@example.org          person = Me
 *   imap-host = mail.example.org      imap-port = 993   imap-security = tls   imap-user = me@example.org
 *   smtp-host = mail.example.org      smtp-port = 465   smtp-security = tls   smtp-user = me@example.org
 *
 * (a key per line). Passwords never go into it: the keyring keeps them (application slynxmail,
 * protocol imap or smtp, server, user), as Thunderbird's import puts them there too.
 *
 * Thunderbird: its newest profile's prefs.js (mail.account.*, mail.server.*, mail.identity.*,
 * mail.smtpserver.*): IMAP mailboxes only (POP3 and Local Folders are left out); its saved
 * passwords through slynxsys's reader (savedpw.c), when it has no primary password. */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include "../slynxsys/savedpw.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static const char *SEC_NAME[] = { "tls", "starttls", "none" };

static int sec_of(const char *s)
{
    for (int i = 0; i < 3; i++)
        if (!strcasecmp(s, SEC_NAME[i]))
            return i;
    return SEC_TLS;
}

static void file(char *out, size_t n)
{
    sx_config_path("slynx/mail", out, n);
}

int accounts_load(Account *out, int max)
{
    char p[700], line[8192];
    file(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int n = 0;
    Account *a = NULL;
    while (fgets(line, sizeof line, f)) {
        char *s = sx_trim(line);
        if (!*s || *s == '#')
            continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e || n >= max) {
                a = NULL;
                continue;
            }
            *e = 0;
            a = &out[n++];
            memset(a, 0, sizeof *a);
            mail_copy(a->id, sizeof a->id, s + 1);
            a->imap_port = 993, a->smtp_port = 465;
            continue;
        }
        char *eq = strchr(s, '=');
        if (!a || !eq)
            continue;
        *eq = 0;
        char *k = sx_trim(s), *v = sx_trim(eq + 1);
#define STR(key, field) else if (!strcmp(k, key)) snprintf(a->field, sizeof a->field, "%s", v)
        if (0)
            ;
        STR("name", name);
        STR("address", address);
        STR("person", person);
        STR("imap-host", imap_host);
        STR("imap-user", imap_user);
        STR("smtp-host", smtp_host);
        STR("smtp-user", smtp_user);
        else if (!strcmp(k, "signature")) {     /* \n a line end, \\ a backslash */
            size_t o = 0;
            for (const char *p = v; *p && o + 1 < sizeof a->signature; p++) {
                if (*p == '\\' && p[1] == 'n')
                    a->signature[o++] = '\n', p++;
                else if (*p == '\\' && p[1] == '\\')
                    a->signature[o++] = '\\', p++;
                else
                    a->signature[o++] = *p;
            }
            a->signature[o] = 0;
        } else if (!strcmp(k, "imap-port"))
            a->imap_port = atoi(v);
        else if (!strcmp(k, "smtp-port"))
            a->smtp_port = atoi(v);
        else if (!strcmp(k, "imap-security"))
            a->imap_sec = sec_of(v);
        else if (!strcmp(k, "smtp-security"))
            a->smtp_sec = sec_of(v);
#undef STR
    }
    fclose(f);
    for (int i = 0; i < n; i++)
        if (!*out[i].name)
            mail_copy(out[i].name, sizeof out[i].name, *out[i].address ? out[i].address : out[i].id);
    return n;
}

int accounts_save(const Account *a, int n)
{
    char p[700], tmp[720];
    file(p, sizeof p);
    if (sx_mkdirs_for(p, 0700))
        return 0;
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# slynxmail: your mailboxes (slynxmail writes this; the passwords are in the keyring)\n");
    for (int i = 0; i < n; i++) {
        const Account *x = &a[i];
        fprintf(f, "\n[%s]\nname = %s\naddress = %s\nperson = %s\n", x->id, x->name, x->address, x->person);
        fprintf(f, "imap-host = %s\nimap-port = %d\nimap-security = %s\nimap-user = %s\n", x->imap_host, x->imap_port,
                SEC_NAME[x->imap_sec], x->imap_user);
        fprintf(f, "smtp-host = %s\nsmtp-port = %d\nsmtp-security = %s\nsmtp-user = %s\n", x->smtp_host, x->smtp_port,
                SEC_NAME[x->smtp_sec], x->smtp_user);
        fputs("signature = ", f);
        for (const char *p = x->signature; *p; p++)
            if (*p == '\n')
                fputs("\\n", f);
            else if (*p == '\\')
                fputs("\\\\", f);
            else if (*p != '\r')
                fputc(*p, f);
        fputc('\n', f);
    }
    int ok = fclose(f) == 0 && rename(tmp, p) == 0;
    if (!ok)
        remove(tmp);
    return ok;
}

void account_new_id(const Account *all, int n, const char *from, char *id, size_t idn)
{
    char base[48];
    size_t k = 0;
    for (const char *s = *from ? from : "mailbox"; *s && k + 1 < sizeof base; s++) {
        char c = (char) tolower((unsigned char) *s);
        base[k++] = isalnum((unsigned char) c) ? c : '-';
    }
    base[k] = 0;
    for (int tries = 1;; tries++) {
        if (tries == 1)
            snprintf(id, idn, "%s", base);
        else
            snprintf(id, idn, "%s-%d", base, tries);
        int taken = 0;
        for (int i = 0; i < n; i++)
            taken |= !strcmp(all[i].id, id);
        if (!taken)
            return;
    }
}

static void attrs_of(const Account *a, int smtp, const char *v[9])
{
    v[0] = "application", v[1] = "slynxmail";
    v[2] = "protocol", v[3] = smtp ? "smtp" : "imap";
    v[4] = "server", v[5] = smtp ? a->smtp_host : a->imap_host;
    v[6] = "user", v[7] = smtp ? (*a->smtp_user ? a->smtp_user : a->imap_user) : a->imap_user;
    v[8] = NULL;
}

/* no keyring took it (none running, locked): kept here while slynxmail runs, never on the disk;
 * the next start asks again */
static struct {
    char id[64];
    int smtp;
    char pw[512];
} KEPT[MAIL_ACCOUNTS * 2];

static int kept_slot(const Account *a, int smtp, int make)
{
    int free_at = -1;
    for (int i = 0; i < MAIL_ACCOUNTS * 2; i++) {
        if (*KEPT[i].id && !strcmp(KEPT[i].id, a->id) && KEPT[i].smtp == smtp)
            return i;
        if (!*KEPT[i].id && free_at < 0)
            free_at = i;
    }
    if (make && free_at >= 0) {
        snprintf(KEPT[free_at].id, sizeof KEPT[0].id, "%s", a->id);
        KEPT[free_at].smtp = smtp;
    }
    return make ? free_at : -1;
}

int account_password_kept(const Account *a, int smtp)
{
    int i = kept_slot(a, smtp, 0);
    return i >= 0 && *KEPT[i].pw;
}

void account_password_keep(const Account *a, int smtp, const char *pw)
{
    int i = kept_slot(a, smtp, 1);
    if (i >= 0)
        snprintf(KEPT[i].pw, sizeof KEPT[0].pw, "%s", pw);
}

int account_password(const Account *a, int smtp, char *out, size_t n)
{
    const char *v[9];
    attrs_of(a, smtp, v);
    if (sx_secret_get(v, out, n))
        return 1;
    int i = kept_slot(a, smtp, 0);
    if (i < 0 || !*KEPT[i].pw)
        return 0;
    snprintf(out, n, "%s", KEPT[i].pw);
    return 1;
}

int account_password_store(const Account *a, int smtp, const char *pw)
{
    const char *v[9];
    attrs_of(a, smtp, v);
    char label[600];
    snprintf(label, sizeof label, "slynxmail: %s@%s (%s)", v[7], v[5], smtp ? "SMTP" : "IMAP");
    return sx_secret_store(label, v, pw);
}

void account_password_clear(const Account *a)
{
    for (int smtp = 0; smtp < 2; smtp++) {
        int i = kept_slot(a, smtp, 0);
        if (i >= 0) {
            explicit_bzero(KEPT[i].pw, sizeof KEPT[i].pw);
            *KEPT[i].id = 0;
        }
    }
    const char *v[9];
    attrs_of(a, 0, v);
    sx_secret_clear(v);
    attrs_of(a, 1, v);
    sx_secret_clear(v);
}

/* ---- Thunderbird ---- */
typedef struct {
    char key[128], val[2048];       /* a signature can be long */
} Pref;

static int prefs_read(const char *path, Pref **out)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    int n = 0, cap = 0;
    Pref *p = NULL;
    char line[8192];
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "user_pref(\"", 11))
            continue;
        char *k = line + 11, *ke = strchr(k, '"');
        if (!ke || ke - k >= 128 || strncmp(k, "mail.", 5))
            continue;
        char *v = ke + 1;
        while (*v == ',' || *v == ' ')
            v++;
        char val[2048];
        size_t o = 0;
        if (*v == '"') {                    /* a JavaScript string: \n, \t, \\, \", \uXXXX */
            for (v++; *v && *v != '"' && o + 4 < sizeof val; v++) {
                if (*v == '\\' && v[1]) {
                    v++;
                    if (*v == 'n')
                        val[o++] = '\n';
                    else if (*v == 't')
                        val[o++] = '\t';
                    else if (*v == 'r')
                        ;
                    else if (*v == 'u' && isxdigit((unsigned char) v[1]) && isxdigit((unsigned char) v[2]) &&
                             isxdigit((unsigned char) v[3]) && isxdigit((unsigned char) v[4])) {
                        char hx[5] = { v[1], v[2], v[3], v[4], 0 };
                        unsigned cp = (unsigned) strtoul(hx, NULL, 16);
                        v += 4;
                        if (cp < 0x80)
                            val[o++] = (char) cp;
                        else if (cp < 0x800)
                            val[o++] = (char) (0xc0 | cp >> 6), val[o++] = (char) (0x80 | (cp & 63));
                        else
                            val[o++] = (char) (0xe0 | cp >> 12), val[o++] = (char) (0x80 | (cp >> 6 & 63)),
                            val[o++] = (char) (0x80 | (cp & 63));
                    } else
                        val[o++] = *v;
                    continue;
                }
                val[o++] = *v;
            }
        } else {
            for (; *v && *v != ')' && o + 1 < sizeof val; v++)
                val[o++] = *v;
        }
        val[o] = 0;
        if (n == cap) {
            Pref *np = realloc(p, sizeof *p * (size_t) (cap = cap ? cap * 2 : 256));
            if (!np)
                break;
            p = np;
        }
        snprintf(p[n].key, sizeof p[n].key, "%.*s", (int) (ke - k), k);
        mail_copy(p[n].val, sizeof p[n].val, val);
        n++;
    }
    fclose(f);
    *out = p;
    return n;
}

static const char *pref(Pref *p, int n, const char *fmt, const char *id, const char *dflt)
{
    char k[160], idc[64];
    mail_copy(idc, sizeof idc, id);         /* "server12", "id3": short */
    snprintf(k, sizeof k, fmt, idc);
    for (int i = 0; i < n; i++)
        if (!strcmp(p[i].key, k))
            return p[i].val;
    return dflt;
}

/* the profile whose prefs.js changed last */
static int tb_profile(char *out, size_t n)
{
    const char *h = getenv("HOME");
    char base[600];
    snprintf(base, sizeof base, "%s/.thunderbird", h ? h : ".");
    DIR *d = opendir(base);
    if (!d)
        return 0;
    time_t best = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char p[1000];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s/prefs.js", base, e->d_name);
        if (stat(p, &st) == 0 && st.st_mtime > best) {
            best = st.st_mtime;
            snprintf(out, n, "%.300s/%.255s", base, e->d_name);
        }
    }
    closedir(d);
    return best != 0;
}

/* an identity's signature: a file (attach_signature, sig_file) or the text (htmlSigText, HTML or
 * not), as plain text without the "-- " line (ours to put) */
static void tb_signature(Pref *p, int np, const char *ids, char *out, size_t on)
{
    *out = 0;
    int html = !strcmp(pref(p, np, "mail.identity.%s.htmlSigFormat", ids, "false"), "true");
    const char *sig = pref(p, np, "mail.identity.%s.htmlSigText", ids, "");
    char filed[2048] = "";
    if (!strcmp(pref(p, np, "mail.identity.%s.attach_signature", ids, "false"), "true")) {
        const char *sf = pref(p, np, "mail.identity.%s.sig_file", ids, "");
        FILE *g = *sf ? fopen(sf, "r") : NULL;
        if (g) {
            size_t k = fread(filed, 1, sizeof filed - 1, g);
            filed[k] = 0;
            fclose(g);
            const char *dot = strrchr(sf, '.');
            html = dot && (!strcasecmp(dot, ".html") || !strcasecmp(dot, ".htm"));
            sig = filed;
        }
    }
    if (!*sig)
        return;
    char *t = html ? mime_html_text(sig, strlen(sig)) : NULL;
    mail_copy(out, on, t ? t : sig);
    free(t);
    size_t l = strlen(out);                 /* no line ends after it */
    while (l && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' '))
        out[--l] = 0;
    if (!strncmp(out, "-- \n", 4))
        memmove(out, out + 4, strlen(out + 4) + 1);
}

int accounts_import_thunderbird(Account *all, int *n, int max, char *msg, size_t mn, int *changed)
{
    char prof[700], pp[800];
    if (!tb_profile(prof, sizeof prof)) {
        snprintf(msg, mn, "%s", _("No Thunderbird profile here."));
        return 0;
    }
    snprintf(pp, sizeof pp, "%s/prefs.js", prof);
    Pref *p = NULL;
    int np = prefs_read(pp, &p);
    /* its passwords, if it lets us */
    SavedSource src = { 0 };
    src.kind = SAVED_MOZILLA;
    mail_copy(src.dir, sizeof src.dir, prof);
    SavedLogin *logins = calloc(SAVED_MAX, sizeof *logins);
    int nl = 0, pw_state = 0;
    char why[300] = "";
    if (logins)
        pw_state = saved_read(&src, "", logins, SAVED_MAX, &nl, why, sizeof why);
    const char *accts = pref(p, np, "mail.accountmanager.accounts%s", "", "");
    int added = 0, pops = 0, with_pw = 0, there = 0, sigs = 0;
    char list[512];
    mail_copy(list, sizeof list, accts);
    for (char *save = NULL, *acc = strtok_r(list, ",", &save); acc; acc = strtok_r(NULL, ",", &save)) {
        const char *srv = pref(p, np, "mail.account.%s.server", acc, "");
        if (!*srv)
            continue;
        const char *type = pref(p, np, "mail.server.%s.type", srv, "");
        if (strcmp(type, "imap")) {
            pops += !strcmp(type, "pop3");
            continue;
        }
        if (*n >= max)
            break;
        Account a = { 0 };
        mail_copy(a.imap_host, sizeof a.imap_host, pref(p, np, "mail.server.%s.hostname", srv, ""));
        mail_copy(a.imap_user, sizeof a.imap_user, pref(p, np, "mail.server.%s.userName", srv, ""));
        int sock = atoi(pref(p, np, "mail.server.%s.socketType", srv, "0"));
        a.imap_sec = sock == 3 ? SEC_TLS : sock == 2 ? SEC_STARTTLS : SEC_NONE;
        a.imap_port = atoi(pref(p, np, "mail.server.%s.port", srv, "0"));
        if (a.imap_port <= 0)
            a.imap_port = a.imap_sec == SEC_TLS ? 993 : 143;
        char ids[256];
        mail_copy(ids, sizeof ids, pref(p, np, "mail.account.%s.identities", acc, ""));
        ids[strcspn(ids, ",")] = 0;
        int dup = 0;
        for (int i = 0; i < *n; i++)
            if (!strcasecmp(all[i].imap_host, a.imap_host) && !strcmp(all[i].imap_user, a.imap_user)) {
                dup = 1;
                if (!*all[i].signature) {   /* here already: its signature, if it has none yet */
                    tb_signature(p, np, ids, all[i].signature, sizeof all[i].signature);
                    sigs += *all[i].signature != 0;
                }
            }
        if (dup || !*a.imap_host) {
            there += dup;
            continue;
        }
        mail_copy(a.address, sizeof a.address, pref(p, np, "mail.identity.%s.useremail", ids, ""));
        mail_copy(a.person, sizeof a.person, pref(p, np, "mail.identity.%s.fullName", ids, ""));
        mail_copy(a.name, sizeof a.name, pref(p, np, "mail.server.%s.name", srv, a.address));
        const char *smtp = pref(p, np, "mail.identity.%s.smtpServer", ids, "");
        if (!*smtp)
            smtp = pref(p, np, "mail.smtp.defaultserver%s", "", "");
        if (*smtp) {
            mail_copy(a.smtp_host, sizeof a.smtp_host, pref(p, np, "mail.smtpserver.%s.hostname", smtp, ""));
            mail_copy(a.smtp_user, sizeof a.smtp_user, pref(p, np, "mail.smtpserver.%s.username", smtp, ""));
            int ssl = atoi(pref(p, np, "mail.smtpserver.%s.try_ssl", smtp, "0"));
            a.smtp_sec = ssl == 3 ? SEC_TLS : ssl == 2 || ssl == 1 ? SEC_STARTTLS : SEC_NONE;
            a.smtp_port = atoi(pref(p, np, "mail.smtpserver.%s.port", smtp, "0"));
            if (a.smtp_port <= 0)
                a.smtp_port = a.smtp_sec == SEC_TLS ? 465 : 587;
        }
        if (!*a.smtp_host)
            a.smtp_port = 465;
        tb_signature(p, np, ids, a.signature, sizeof a.signature);
        if (!*a.name)
            mail_copy(a.name, sizeof a.name, a.imap_user);
        account_new_id(all, *n, *a.address ? a.address : a.imap_user, a.id, sizeof a.id);
        all[(*n)++] = a;
        added++;
        int got = 0;                        /* "imap://host", "smtp://host" with the user */
        for (int i = 0; i < nl; i++) {
            char want[400];
            snprintf(want, sizeof want, "imap://%s", a.imap_host);
            if (!strcasecmp(logins[i].site, want) && !strcmp(logins[i].user, a.imap_user) && *logins[i].password)
                got |= account_password_store(&a, 0, logins[i].password);
            snprintf(want, sizeof want, "smtp://%s", a.smtp_host);
            if (*a.smtp_host && !strcasecmp(logins[i].site, want) &&
                !strcmp(logins[i].user, *a.smtp_user ? a.smtp_user : a.imap_user) && *logins[i].password)
                account_password_store(&a, 1, logins[i].password);
        }
        char pw[512];                       /* there now: from Thunderbird, or from before */
        with_pw += got || account_password(&a, 0, pw, sizeof pw);
        explicit_bzero(pw, sizeof pw);
    }
    if (changed)
        *changed = sigs;
    if (logins) {
        saved_wipe(logins, nl);
        free(logins);
    }
    free(p);
    char more[400] = "";
    if (pw_state < 0)
        snprintf(more, sizeof more, " %s", _("Thunderbird has a primary password: type each mailbox's password once."));
    else if (added && with_pw < added)
        snprintf(more, sizeof more, ngettext(" %d without a saved password: type it once.",
                                             " %d without saved passwords: type them once.",
                                             (unsigned long) (added - with_pw)), added - with_pw);
    char tail[200] = "";
    if (pops)
        snprintf(tail, sizeof tail, ngettext(" %d POP3 mailbox left out (slynxmail speaks IMAP).",
                                             " %d POP3 mailboxes left out (slynxmail speaks IMAP).", (unsigned long) pops), pops);
    if (!added && sigs)
        snprintf(msg, mn, ngettext("Its IMAP mailboxes are here already; %d signature taken over.",
                                   "Its IMAP mailboxes are here already; %d signatures taken over.", (unsigned long) sigs), sigs);
    else if (!added)
        snprintf(msg, mn, "%s%s", there ? _("Its IMAP mailboxes are here already.") : _("Thunderbird has no IMAP mailboxes."), tail);
    else
        snprintf(msg, mn, ngettext("%d mailbox from Thunderbird.%s%s", "%d mailboxes from Thunderbird.%s%s",
                                   (unsigned long) added), added, more, tail);
    return added;
}
