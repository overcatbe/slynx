/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper timezone ZONE: the computer's time zone (slynxsys → Appearance → Language & locale).
 * As Slackware's timeconfig and timedatectl do it: /etc/localtime becomes a link to
 * /usr/share/zoneinfo/ZONE. Where /etc/timezone is there (Debian), the name goes into it too; an old
 * timeconfig's /etc/localtime-copied-from goes. The clock itself isn't touched, only what it is read as.
 *
 * ZONE: a name from /usr/share/zoneinfo as the tz database writes them ("Europe/Athens", "Etc/GMT+2",
 * "UTC"), and a zone file really there. */
#include "roothelper.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ZONES "/usr/share/zoneinfo/"
#define LOCALTIME "/etc/localtime"
#define NEW "/etc/.localtime.slynx"

/* capital first: "posix/…", "right/…" (leap seconds counted) and "localtime" (a link back to /etc) aren't zones */
static int name_ok(const char *z)
{
    if (!isupper((unsigned char) *z) || strlen(z) > 64 || strstr(z, "..") || strstr(z, "//"))
        return 0;
    for (const char *p = z; *p; p++)
        if (!isalnum((unsigned char) *p) && !strchr("/_+-", *p))
            return 0;
    return 1;
}

static int is_zone(const char *path)
{
    char real[PATH_MAX], magic[4] = "";
    struct stat st;
    if (!realpath(path, real) || strncmp(real, ZONES, strlen(ZONES)) || stat(real, &st) != 0 || !S_ISREG(st.st_mode))
        return 0;
    FILE *f = fopen(real, "rb");
    int ok = f && fread(magic, 1, 4, f) == 4 && !memcmp(magic, "TZif", 4);
    if (f)
        fclose(f);
    return ok;
}

int timezone_set(int argc, char **argv)
{
    char path[200];
    if (argc != 3) {
        fprintf(stderr, "use: slynx-roothelper timezone ZONE\n");
        return 2;
    }
    const char *z = argv[2];
    if (!name_ok(z) || snprintf(path, sizeof path, ZONES "%s", z) >= (int) sizeof path || !is_zone(path)) {
        fprintf(stderr, "slynx-roothelper: no such time zone\n");
        return 2;
    }
    unlink(NEW);
    if (symlink(path, NEW) != 0 || rename(NEW, LOCALTIME) != 0) {     /* never a moment without one */
        perror("slynx-roothelper: " LOCALTIME);
        unlink(NEW);
        return 1;
    }
    unlink("/etc/localtime-copied-from");
    struct stat st;
    if (lstat("/etc/timezone", &st) == 0 && S_ISREG(st.st_mode)) {
        char line[80];
        snprintf(line, sizeof line, "%s\n", z);
        if (!rh_put("/etc/timezone", line, 0644))
            fprintf(stderr, "slynx-roothelper: couldn't write /etc/timezone\n");
    }
    printf("%s\n", z);
    return 0;
}
