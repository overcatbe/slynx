/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: small helpers */
#include "files.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* names the way people count: file2 before file10, upper and lower case alike */
int nat_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (isdigit((unsigned char) *a) && isdigit((unsigned char) *b)) {
            while (*a == '0')
                a++;
            while (*b == '0')
                b++;
            const char *ea = a, *eb = b;
            while (isdigit((unsigned char) *ea))
                ea++;
            while (isdigit((unsigned char) *eb))
                eb++;
            if (ea - a != eb - b)
                return (int) ((ea - a) - (eb - b));     /* more digits: bigger */
            int c = strncmp(a, b, (size_t) (ea - a));
            if (c)
                return c;
            a = ea, b = eb;
            continue;
        }
        int ca = tolower((unsigned char) *a), cb = tolower((unsigned char) *b);
        if (ca != cb)
            return ca - cb;
        a++, b++;
    }
    return (unsigned char) *a - (unsigned char) *b;
}

void human_size(char *out, size_t n, long long bytes)
{
    /* TRANSLATORS: size units after a number */
    const char *unit[] = { _("bytes"), _("KB"), _("MB"), _("GB"), _("TB") };
    double v = (double) bytes;
    int u = 0;
    while (v >= 1000 && u < 4)
        v /= 1024, u++;
    if (u == 0)
        snprintf(out, n, ngettext("%lld byte", "%lld bytes", (unsigned long) bytes), bytes);
    else
        snprintf(out, n, v < 10 ? "%.1f %s" : "%.0f %s", v, unit[u]);
}

/* a kind's name, as people say it: shared-mime-info's comment ("PNG image"), else the type */
void mime_describe(const char *mime, char *out, size_t n)
{
    snprintf(out, n, "%s", mime);
    const char *dirs[] = { "/usr/share/mime", "/usr/local/share/mime" };
    for (int d = 0; d < 2; d++) {
        char f[600];
        snprintf(f, sizeof f, "%s/%s.xml", dirs[d], mime);
        FILE *fp = fopen(f, "r");
        if (!fp)
            continue;
        char line[512];
        while (fgets(line, sizeof line, fp)) {
            char *c = strstr(line, "<comment>");
            if (!c)
                continue;                /* the ones in other languages have xml:lang */
            c += 9;
            char *e = strstr(c, "</comment>");
            if (e) {
                *e = 0;
                snprintf(out, n, "%s", c);
            }
            break;
        }
        fclose(fp);
        return;
    }
}
