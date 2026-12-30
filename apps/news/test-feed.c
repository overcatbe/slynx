/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Entries of a feed file, one a line: index, title, link, time in UTC, image, teaser (tabs between, "-" none) */
#include "news.h"
#include "../aicovesx/buf.h"
#include <stdio.h>
#include <stdlib.h>

static const char *s(const SxJson *o, const char *k)
{
    const char *v = sx_json_str(sx_json_get(o, k));
    return v && *v ? v : "-";
}

int main(int argc, char **argv)
{
    for (int f = 1; f < argc; f++) {
        size_t n = 0;
        char *t = file_bytes(argv[f], &n);
        SxJson *all = news_parse(t, n, "https://example.org/feed.xml", NULL, 0);
        printf("%s\t%d\n", argv[f], all ? (int) sx_json_len(all) : -1);
        for (size_t i = 0; i < sx_json_len(all); i++) {
            const SxJson *o = sx_json_at(all, i);
            time_t w = (time_t) sx_json_int(sx_json_get(o, "time"), 0);
            char when[40] = "-";
            if (w)
                strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", gmtime(&w));
            printf("%zu\t%s\t%s\t%s\t%s\t%s\n", i, s(o, "title"), s(o, "url"), when, s(o, "image"), s(o, "teaser"));
        }
        sx_json_free(all);
        free(t);
    }
    return 0;
}
