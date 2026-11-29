/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Lesson 1: a window with text in it, straight on X11.
 *
 *   ./build/hello                          the default font
 *   ./build/hello "Terminus:pixelsize=20"  any font fontconfig knows (fc-list shows them)
 *
 * A click in the window, a key, or closing it ends the program. */
#include <X11/Xlib.h>
#include <X11/Xft/Xft.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *fontname = argc > 1 ? argv[1] : "sans-serif:size=16";
    const char *text = "hello, slynx";

    /* 1. Talk to the X server. NULL = the one in $DISPLAY (":0" normally).
     *    From here on every request goes over this connection, a socket. */
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "hello: cannot open the display (is $DISPLAY set?)\n");
        return 1;
    }
    int screen = DefaultScreen(dpy);
    Window root = RootWindow(dpy, screen);          /* the desktop itself: every window hangs below it */
    Visual *visual = DefaultVisual(dpy, screen);    /* how pixels are coded (24-bit colour here) */
    Colormap cmap = DefaultColormap(dpy, screen);

    /* 2. The font. Xft asks fontconfig for the best match to the name, then freetype renders
     *    the glyphs, with anti-aliasing for outline fonts and crisp pixels for bitmap ones. */
    XftFont *font = XftFontOpenName(dpy, screen, fontname);
    if (!font) {
        fprintf(stderr, "hello: no font for \"%s\"\n", fontname);
        return 1;
    }

    /* 3. Colours. Xft wants them as XftColor; this one is allocated from a name. */
    XftColor fg, bg;
    XftColorAllocName(dpy, visual, cmap, "#d4ff02", &fg);   /* the user's yellow */
    XftColorAllocName(dpy, visual, cmap, "#0d0d17", &bg);   /* the dark tile */

    /* 4. Measure the text so the window fits it: the width in pixels, and the font's height
     *    above (ascent) and below (descent) the baseline the letters stand on. */
    XGlyphInfo ext;
    XftTextExtentsUtf8(dpy, font, (const FcChar8 *) text, strlen(text), &ext);
    int pad = 24;
    int w = ext.xOff + 2 * pad;
    int h = font->ascent + font->descent + 2 * pad;

    /* 5. The window: a child of the root, at 100,100 (the window manager may move it),
     *    no border of our own, dark background. Nothing is visible yet. */
    Window win = XCreateSimpleWindow(dpy, root, 100, 100, w, h, 0, bg.pixel, bg.pixel);
    XStoreName(dpy, win, "slynx hello");            /* the title the window manager shows */

    /* 6. Which events we want. X sends only what we ask for:
     *    Expose = "part of your window must be drawn again", plus clicks and keys. */
    XSelectInput(dpy, win, ExposureMask | ButtonPressMask | KeyPressMask);

    /* Closing with the title bar's ×: the window manager asks politely through the
     * WM_DELETE_WINDOW message (ICCCM); without this it would simply kill our connection. */
    Atom wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wm_delete, 1);

    /* 7. Show it. From now on the server sends us an Expose whenever it needs a picture. */
    XMapWindow(dpy, win);

    /* An XftDraw is the "pen" for one window. */
    XftDraw *draw = XftDrawCreate(dpy, win, visual, cmap);

    /* 8. The event loop: wait for the next event, react, repeat. Every X program is this loop. */
    for (;;) {
        XEvent ev;
        XNextEvent(dpy, &ev);                       /* sleeps until something happens */
        if (ev.type == Expose && ev.xexpose.count == 0) {
            /* count == 0: the last of a batch of Exposes, so draw once, not ten times */
            XClearWindow(dpy, win);                 /* paint the background */
            XftDrawStringUtf8(draw, &fg, font, pad, pad + font->ascent,   /* y = the baseline */
                              (const FcChar8 *) text, strlen(text));
        } else if (ev.type == ButtonPress || ev.type == KeyPress) {
            break;
        } else if (ev.type == ClientMessage && (Atom) ev.xclient.data.l[0] == wm_delete) {
            break;
        }
    }

    /* 9. Tidy up and hang up. (Closing the connection would free all of it anyway.) */
    XftDrawDestroy(draw);
    XftColorFree(dpy, visual, cmap, &fg);
    XftColorFree(dpy, visual, cmap, &bg);
    XftFontClose(dpy, font);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
