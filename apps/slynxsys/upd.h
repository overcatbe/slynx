/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What slackpkg would update (upd.c). */
#ifndef SYS_UPD_H
#define SYS_UPD_H

#include <time.h>

#define UPD_MAX 4000

typedef struct {
    char name[96];
    char have[256];                 /* installed: name-version-arch-build */
    char get[160];                  /* would become */
    char repo[48];                  /* where from: slackware64, extra, alienbob … */
    int security;                   /* the ChangeLog says "Security fix" */
    int held;                       /* on your blacklist: slackpkg leaves it */
    char desc[160];                 /* its description's first line, from the installed package's record */
    int isnew;                      /* not installed: what slackpkg install-new would bring */
    char path[160], ext[8];         /* where it lies under its mirror (./slackware64/a), txz; SBo: its
                                     * folder in sbopkg's local copy (system/foo) */
    int sbo;                        /* a SlackBuild (_SBo): 1 another version there, 2 the same, 3 not there */
    int sbo_tool;                   /* compared with: UPD_SBOPKG or UPD_SBOTOOLS (its update command) */
} Upd;

enum { UPD_SBOPKG, UPD_SBOTOOLS, UPD_SBO_TOOLS };

/* 0: slackpkg isn't set up here (not Slackware, or never updated) */
int upd_list(Upd *out, int max, int *n, time_t *list_time);
/* the ChangeLog's words about a package file ("" none) */
void upd_changelog(const char *full, char *out, size_t n);
/* its file's address on slackpkg's mirror (or slackpkg+'s for its repository); 0: none to fetch */
int upd_url(const Upd *u, char *out, size_t n);
/* its MD5 from slackpkg's CHECKSUMS.md5 (signed, checked by slackpkg update); 0: not listed */
int upd_md5(const Upd *u, char *out, size_t n);
/* SlackBuilds: every _SBo package installed, against sbopkg's active repository (sbopkg.conf, its
 * repos.d) and sbotools' tree, each when found here, added to out (sbo: what it found, sbo_tool: by
 * which; a package once: from the first that has it, sbopkg before sbotools); about says which and
 * when they were synced
 * ("SBo-git current, synced 16 Nov 2026; sbotools, synced 7 Dec 2026"); 0: neither here, 1 compared,
 * 2 there but every copy empty (nothing compared) */
int upd_sbo(Upd *out, int max, int *n, char *about, size_t an);
void upd_sbo_readme(const Upd *u, char *out, size_t n);    /* its README from that copy */
long long upd_stamp(void);      /* the newest change in what's read (a package installed, a refresh) */

#endif
