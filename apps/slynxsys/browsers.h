/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The browsers' extensions: what they are, who put them there, what they may do (browsers.c). */
#ifndef SYS_BROWSERS_H
#define SYS_BROWSERS_H

#define EXT_MAX 200
#define EXT_WHAT 12

typedef struct {
    const char *key;                /* "chromium": for slynx-roothelper */
    const char *name;               /* "Chromium" */
    const char *config;             /* Chromium's family: under ~/.config; Mozilla's: its profiles'
                                     * folder under your home (".mozilla/firefox") */
    const char *moved;              /* Mozilla's: a new one's place under ~/.config (Firefox since 147), or NULL */
    const char *policy;             /* the folder of its managed policies (root's); NULL: not known
                                     * (Vivaldi, LibreWolf …): no Block */
    const char *external[4];        /* folders a package can put an extension into */
    int mozilla;                    /* Mozilla's family: add-ons in extensions.json, blocked in
                                     * policies.json's ExtensionSettings */
} Browser;

typedef struct {
    const Browser *b;
    char profile[256];              /* "Default", "Profile 1": a folder name, as long as one can be */
    char id[128], name[128], version[32];
    char by[800];                   /* "" yours; else what put it there ("the package …") */
    int blocked;
    int off;                        /* switched off in the browser: 1 by you, 2 for another reason */
    char blocked_in[300];           /* the policy file that blocks it */
    char what[EXT_WHAT][120];       /* what it may do, in words, the risky first */
    int n_what;
    int risky;                      /* reads every page, starts programs, records the screen … */
} Ext;

extern const Browser BROWSERS[];
int browser_count(void);
const Browser *browser_by_key(const char *key);
int ext_valid_id(const char *id);   /* 32 letters a–p */
int ext_valid_moz_id(const char *id);   /* an add-on's: name@domain or {uuid} */
#ifndef FIREFOX_BLOCKS                 /* a test may put it elsewhere */
#define FIREFOX_BLOCKS "/etc/slynx/firefox-blocked"   /* the add-ons slynx blocked, one id a line */
#endif
int ext_blocked_by_slynx(const Ext *e);   /* blocked by slynx, not by a file someone else wrote */
int ext_list(Ext *out, int max);    /* every browser and profile */
long long ext_stamp(void);          /* the newest change in what ext_list reads (to see it changed) */

#endif
