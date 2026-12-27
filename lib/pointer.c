/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* libX11 itself loads libXcursor for XCreateFontCursor, where it is installed; the theme and the size are set in that
 * same library. Found the same way, not linked: without it X's own pointers stay, as before. */
#define _GNU_SOURCE
#include "pointer.h"
#include "slynx.h"
#include <X11/Xatom.h>
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void sx_pointer_get(char *theme, size_t n, int *size)
{
    const char *t = sx_setting_get("input", "pointer-theme"), *s = sx_setting_get("input", "pointer-size");
    snprintf(theme, n, "%s", t && strcmp(t, "-") && !strchr(t, '/') ? t : "");
    *size = s ? atoi(s) : 0;
    if (*size < 8 || *size > 256)
        *size = 0;
}

static int dirs(char dir[4][1100])
{
    const char *h = getenv("HOME");
    snprintf(dir[0], 1100, "%s/.local/share/icons", h ? h : "");
    snprintf(dir[1], 1100, "%s/.icons", h ? h : "");
    snprintf(dir[2], 1100, "/usr/share/icons");
    snprintf(dir[3], 1100, "/usr/share/pixmaps");
    return 4;                           /* where libXcursor looks */
}

static int there(const char *theme, const char *what)
{
    char dir[4][1100], p[1300];
    struct stat st;
    int n = dirs(dir);
    for (int i = 0; i < n; i++) {
        snprintf(p, sizeof p, "%.1099s/%s/%s", dir[i], theme, what);
        if (stat(p, &st) == 0)
            return 1;
    }
    return 0;
}

void sx_pointer_fill(char *theme, size_t n, int *size)
{
    if (*theme && !*size)
        *size = SX_POINTER_SIZE;
    if (*theme || !*size)
        return;
    if (there("default", "index.theme") || there("default", "cursors"))
        snprintf(theme, n, "default");          /* the system's own choice */
    else if (there("Adwaita", "cursors"))
        snprintf(theme, n, "Adwaita");
    else {
        static SxPointerTheme t[64];
        if (sx_pointer_themes(t, 64))
            snprintf(theme, n, "%s", t[0].folder);
    }
}

void sx_pointer_use(Display *d, const char *theme, int size)
{
    static int (*set_theme)(Display *, const char *), (*set_size)(Display *, int);
    static int looked;
    if (!looked) {
        looked = 1;
        void *lib = dlopen("libXcursor.so.1", RTLD_LAZY);
        if (lib) {
            *(void **) &set_theme = dlsym(lib, "XcursorSetTheme");
            *(void **) &set_size = dlsym(lib, "XcursorSetDefaultSize");
        }
    }
    if (!set_theme || !set_size)
        return;
    set_theme(d, *theme ? theme : NULL);
    if (size)
        set_size(d, size);
}

void sx_pointer_tell(Display *d, const char *theme, int size)
{
    Window root = RootWindow(d, 0);
    Atom type;
    int fmt;
    unsigned long n = 0, left;
    unsigned char *was = NULL;
    char *text = NULL;
    size_t len = 0;
    if (XGetWindowProperty(d, root, XA_RESOURCE_MANAGER, 0, 1 << 20, False, XA_STRING, &type, &fmt, &n, &left, &was) != Success || fmt != 8)
        n = 0;
    FILE *f = open_memstream(&text, &len);
    if (!f) {
        if (was)
            XFree(was);
        return;
    }
    for (const char *l = n ? (const char *) was : ""; *l;) {   /* (Xlib ends it with a 0) */
        const char *e = strchrnul(l, '\n');
        if (strncmp(l, "Xcursor.theme:", 14) && strncmp(l, "Xcursor.size:", 13) && e > l)
            fprintf(f, "%.*s\n", (int) (e - l), l);
        l = *e ? e + 1 : e;
    }
    if (*theme)
        fprintf(f, "Xcursor.theme:\t%s\n", theme);
    if (size)
        fprintf(f, "Xcursor.size:\t%d\n", size);
    fclose(f);
    XChangeProperty(d, root, XA_RESOURCE_MANAGER, XA_STRING, 8, PropModeReplace, (unsigned char *) text, (int) len);
    XFlush(d);
    free(text);
    if (was)
        XFree(was);
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const SxPointerTheme *) a)->name, ((const SxPointerTheme *) b)->name);
}

int sx_pointer_themes(SxPointerTheme *t, int max)
{
    char dir[4][1100], p[1500], l[300];
    int n = 0, nd = dirs(dir);
    for (int i = 0; i < nd; i++) {
        DIR *d = opendir(dir[i]);
        for (struct dirent *e; d && n < max && (e = readdir(d));) {
            struct stat st;
            int known = *e->d_name == '.' || strlen(e->d_name) >= sizeof t->folder || strpbrk(e->d_name, " \t\n:") != NULL;
            for (int k = 0; k < n && !known; k++)
                known = !strcmp(t[k].folder, e->d_name);
            snprintf(p, sizeof p, "%.1099s/%.255s/cursors", dir[i], e->d_name);
            if (known || stat(p, &st) != 0 || !S_ISDIR(st.st_mode))
                continue;
            snprintf(t[n].folder, sizeof t->folder, "%.79s", e->d_name);
            snprintf(t[n].name, sizeof t->name, "%.79s", e->d_name);
            snprintf(p, sizeof p, "%.1099s/%.255s/index.theme", dir[i], e->d_name);
            FILE *f = fopen(p, "re");
            while (f && fgets(l, sizeof l, f))
                if (!strncmp(l, "Name=", 5) && l[5 + strcspn(l + 5, "\r\n")]) {
                    l[5 + strcspn(l + 5, "\r\n")] = 0;
                    if (l[5])
                        snprintf(t[n].name, sizeof t->name, "%.79s", l + 5);
                    break;
                }
            if (f)
                fclose(f);
            n++;
        }
        if (d)
            closedir(d);
    }
    qsort(t, (size_t) n, sizeof *t, by_name);
    return n;
}
