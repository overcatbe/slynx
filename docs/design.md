# slynx: what it is and how it's built

**S**lackware in front, **X** at the end, a lynx in the middle.

slynx is a desktop for X11, and only X11. GNOME is Wayland-only, KDE Plasma drops its X11
session, GTK has deprecated its X11 backend and plans to remove it in GTK 5. slynx is for
everyone who wants to stay on X11: modern-looking, light, plain C, plain text config, and
nothing from GNOME, KDE or Wayland inside.

## The layers

```
slynx programs   settings · menu · window manager · panel · millerX · AIcove …
                 ────────────────────────────────────────────────────────────
libslynx         our widgets, the theme, scaling, layout
                 ────────────────────────────────────────────────────────────
X11 base         libX11 · XRender · Xft / fontconfig / freetype
                 ────────────────────────────────────────────────────────────
X server         Xorg (or any X server: XLibre, Xephyr …)
```

- **We don't write an X server.** X.Org does that, and slynx relies on it. The client libraries
  (libX11, Xft, fontconfig, freetype) are needed by every X program, also through XWayland,
  so they will be kept alive for a long time.
- **No GTK, no GLib, no Qt.** slynx draws its own widgets on Xlib and Xft. The toolkit grows one
  element at a time, exactly as the slynx programs need them.
- **Freedesktop conventions are fine**: `.desktop` files, icon themes, XDG folders. They are
  plain files and folders that every desktop shares, not code we depend on.
- Planned extras, built in instead of linked: stb_image (PNG, JPEG) and nanosvg (SVG icons),
  each a single file. No librsvg (that's GNOME).

## Decisions so far

- **No GNOME, KDE or Wayland, checked:** slynx's programs link X.Org's libraries, fontconfig and
  libc, nothing else, and call no GLib, GTK, Pango, Qt or Wayland function. `meson test` runs
  `tools/check-deps` on every program and fails if one ever does. What the system's own libraries
  bring further down (FreeType built with HarfBuzz, which some systems build with GLib) is the
  system's business: slynx calls none of it.

- **Language:** C (C11), built with meson. POSIX only, so the BSDs can build it too.
- **Licence:** GPL-3.0-or-later (fits with millerX, GPL-2.0-or-later, and AIcove, GPL-3.0-or-later).
- **Look:** sharp corners (radius 2–4 px), flat colours, depth (shadows, later blur) from slynx's
  own compositor rather than painted bevels. Everything comes from one theme file: see [theme.md](theme.md).
- **Font:** a setting like the colours. Any font works; bitmap fonts stay crisp at their native
  sizes.
- **Scale:** from the desktop's `Xft.dpi`, or set in the theme. Never guessed from the monitor.
- **Window frames:** drawn by the slynx window manager (the X11 way), not by each program
  (no client-side decorations).

## Names

Every program of ours starts with **slynx**: it says at once that it is ours, built on libslynx,
without GTK, GLib or Qt (`meson test` checks all of them). Two kinds:

- **Programs you open** (a window you start: menu, Super, the bar): one word, no hyphen:
  slynxsys, slynxterm, slynxedit, millerSX, slynxsvg, slynxtraffic, slynxcontrol, slynxnav,
  slynxbar, slynxlock, slynxnote.
- **Background parts** (they run on their own, you never start them): with a hyphen:
  slynx-wm, slynx-keyring, slynx-power, slynx-guardd, slynx-roothelper.

A new one gets its name by that rule. Its settings, if any, live in slynxsys (never a settings
window of its own); its file is `~/.config/slynx/<short name>` (edit, miller, power …).

## One control system for everything

One theme file and one settings program decide how *everything* looks, not only slynx's own
programs. For the others, slynx writes their formats:

| Who | How |
| --- | --- |
| slynx programs, the slynx window manager | read the theme file directly |
| GTK 3 programs (Firefox, Thunderbird, GIMP …) | `~/.config/gtk-3.0/settings.ini` + a generated `gtk.css` with the colours |
| GTK 4 programs | `~/.config/gtk-4.0/gtk.css` (they listen only partly) |
| live changes | a small slynx XSETTINGS daemon (the X11 standard GTK programs follow) |
| Qt programs | a qt5ct / qt6ct colour scheme |
| old X11 programs (xterm, xpdf, Motif) | `~/.Xresources` |
| cursor, icon theme, fonts | handed to all of the above |

GTK programs take colours, font, icons and cursor; their shapes come from a plain base GTK theme.

## The road

Done:
1. Lesson 1: a window with text in it (`examples/hello.c`)
2. The window: back buffer, resizing, scale, theme (`lib/`)
3. Theme variables (`$name`), colour roles, three fonts
4. Drawing with XRender (smooth sharp corners, circles, lines) and the elements: label, button,
   check box, radio button, slider, text field (with X's input method: dead keys, compose),
   list, dropdown (a popup)
5. slynxsys with a real Appearance page: accent, corners, scale, font change everything
   live; Apply writes the theme file, Revert reads it again
6. **slynx-wm**, first version (see below)

7. **slynxnav**, the menu (no GTK): see below

8. **slynxterm**, the terminal: see below

Also in: slynxsys's **Keyboard & mouse** page (one page: layout, key repeat, mouse speed,
touchpad on/off, tap to click, natural scrolling, touchpad speed; live, Apply saves to
`~/.config/slynx/input`, the session applies it with `slynxsys --apply`), and
`data/Xresources` for old X programs (xterm in Terminus 20 px, white on black).

And the **Menu** page: the categories as sections that fold open one at a time, the programs as
tick boxes in columns (no scrolling), search, and for a program: its category (also a new one you
name) and "on top of the menu". Apply writes `~/.config/slynx/nav.conf`, which slynxnav reads
*Menu settings…* in slynxnav opens this page. No GTK left in the menu.

And the **Autostart** page: what starts when you log in, top to bottom, each with a tick (off
but kept) and Remove; add a program from your menu or type any command. Apply writes
`~/.config/slynx/autostart` (one command per line, `off:` in front = skipped), the session runs
the lines from `~` with `sh -c`. Only this file counts: other desktops' `/etc/xdg/autostart` is
ignored. No file yet: a terminal in ~/Desktop, as before. slynxsys → Desktop → Autostart.

Next:
9. More settings pages, each with the bridge it needs (GTK, XSETTINGS, Xresources, Qt); the
   menu's tick list
10. The panel
11. millerX and AIcove move onto libslynx; small tools (image viewer, editor, player …)

## The elements

All in `lib/`, all drawn from the theme. Every one shows hover, pressed, disabled, and a focus
ring while you use the keyboard (Tab moves between them, like everywhere else).

| Element | Made with | Keys |
| --- | --- | --- |
| label (normal, dim, heading, small) | `sx_label_new` | |
| button (normal, accent, danger) | `sx_button_new` | Space, Enter |
| check box | `sx_check_new` | Space |
| radio button (one per group) | `sx_radio_new` | Space |
| slider | `sx_slider_new` | ← → Home End, mouse wheel |
| text field | `sx_entry_new` | ← → Home End, Backspace, Delete, Enter; dead keys and compose |
| list | `sx_list_new` | ↑ ↓ Home End |
| dropdown | `sx_dropdown_new` | Space, Enter, ↓ to open; ↑ ↓ Enter in the list, Esc closes |
| number field | `sx_entry_new` + `sx_entry_digits`, `sx_entry_chars` (width); `sx_entry_spin` adds ▲▼ | as a text field, only 0 … 9; ↑ ↓ step with ▲▼ |
| suggestions under a field | `sx_suggest_new`, `sx_suggest_attach` (one list can serve many fields) | type a part, click a hit |
| font chooser | `sx_font_chooser_new`: name with suggestions, size, pt/px, bold, sample; gives a fontconfig name | |
| sample (a text in a font of its own) | `sx_sample_new`, `sx_sample_set_font` | |
| colour field | `sx_color_field_new`: `#rrggbb` and a box showing it; taken once it is a whole colour; a click on the box opens the chooser | |
| tabs | `sx_tabs_new`: names in a row, the chosen one with the accent bar under it (slynxsys pages: `form_tab`, `form_show_tab`) | ← → |
| theme preview | `sx_preview_new`: the live theme, small (desktop, window, sidebar, field, buttons, terminal) | |
| colour chooser | `sx_color_pick`: a small window with a saturation/brightness square, a hue strip, `#rrggbb`, the theme's colours and some more; every change at once | type in the field; Esc or a click outside closes |
| swatch (a box in one colour) | `sx_swatch_new`, `sx_swatch_set` | |

Built to be used again: a program that needs a font, a list of words to pick from or a number
takes these, it doesn't build its own. See-through windows: `sx_use_argb` before making them
(32 bits with alpha, the canvas draws with alpha; `sx_argb_visual`, `sx_argb_pixel`); slynx-wm
gives such a window a 32-bit frame so the alpha survives, with a solid title bar.
Colours from one colour: `sx_palette_make` (dark or light, a colour harmony; tinted greys, contrast
checked with `sx_contrast`, WCAG). Canvas clips nest (`sx_canvas_clip` inside a scroll region stays
inside it; its unclip goes back to the region's). A program that keeps things from the theme itself (a
terminal's fonts) sets `app->on_theme`: called when a saved theme was read again. `sx_font_open` opens a font the way the theme says it is
drawn (scale, smoothing, hinting, subpixel order). `sx_widget_raise` and floating lists (they place
themselves under their field and are drawn over everything, scroll regions too) are there for
anything that has to lie over a page.

Not yet: selecting text and the clipboard in the text field, scrolling long lists.

## Installing and starting

```
meson setup build && ninja -C build
ninja -C build install            # as root: /usr/local (meson setup --prefix=… for elsewhere)
```

Three ways in, all ending in `slynx-session`:

- `slynx` on the console: `startx` with `slynx-session`, whatever `xwmconfig` chose (another
  startx: `SLYNX_STARTX=/path/to/it slynx`).
- `xwmconfig`: it lists `xinitrc.slynx` with the other desktops; chosen, plain `startx` starts slynx.
- A login manager (SDDM, LightDM …): "slynx" in its list of sessions (`share/xsessions/slynx.desktop`).

Installed: the programs, `slynx` and `slynx-session` in `bin/`, `xinitrc.slynx` in
`/etc/X11/xinit/` (the meson option `xinitdir` for elsewhere: `meson setup -Dxinitdir=…`),
`share/xsessions/slynx.desktop`, the `.desktop` files for the slynx programs (so menus find them),
and `share/slynx/` (Xresources, themes, the console keymap). Installing changes nobody's startup:
it only adds slynx to the choices. `ninja -C build uninstall` takes it all away again.

Working on slynx from inside it: build and try in `build/` (risky things in Xephyr), install
when it's good, then `kill -HUP` slynx-wm: the new one takes over, the windows stay.
`tools/slynx-session` run from the source tree uses the fresh build instead of the installed one.

## slynx-wm

The window manager: a frame around every window, drawn from the same theme.

- 1 px border, a flat title bar; the focused window's bar is lighter and its title brighter
- drag the title to move; the invisible edge just outside the frame resizes (the cursor shows
  which way); Alt + left drag moves and Alt + right drag resizes from anywhere in a window
- □ or a double-click on the title: maximise and back; pulling a maximised window away
  restores it under the pointer
- × asks the program to close (it may want to save first); programs that can't be asked are closed
- click to focus; Alt+Tab goes back to the window used before, Alt+F4 closes
- fullscreen for games and videos (EWMH `_NET_WM_STATE_FULLSCREEN`)
- no frame for docks, splashes, notifications, menus, and windows that ask for none (Motif hints)
- right-click on the empty desktop starts slynxnav
- if it stops or crashes, X hands the windows back; start it again and it frames them again
- paints the desktop in the theme's `desktop` colour
- **is the compositor** (`apps/wm/comp.c`), like xfwm4 has one built in. No picom, no xcompmgr:
  only X.Org's own extensions (Composite, Damage, XFixes, Render, Present, Shape). Every window
  draws into its own hidden picture; slynx-wm puts the screen together (desktop, then the windows
  bottom to top, see-through ones blended, shaped ones cut to shape) and Present shows it at the
  next vertical blank: whole frames, no tearing. Two back buffers take turns; each redraws only
  what changed since it was last on the screen. If Present fails or stops answering, it says so
  and goes on without vsync instead of freezing. If another compositor already runs, slynx-wm
  doesn't composite and says why.
- why a compositor at all: without one, programs draw straight into the visible picture. Laptop
  panels that save power when nothing changes (Panel Self Refresh) may then not notice the
  drawing, and the screen froze for minutes. An earlier version switched the AMD
  driver's TearFree off; that made it worse and is gone: slynx sets no driver-specific options.
- `kill -HUP` restarts it in place (same process, so the session goes on): that's how a new
  slynx-wm is put to use without logging out. It notes its program file at the start, so a
  rebuilt file is found; if the file is missing it stays and says so. Windows keep their place.

Not yet: several desktops, snapping to edges, docks' reserved space.
Fullscreen games draw straight to the screen: when the top window covers the screen and is
fullscreen or asks for it (`_NET_WM_BYPASS_COMPOSITOR` = 1), the compositor gives back the
redirection and the overlay until it's gone (bypass = 2 keeps one composited); `fullscreen-direct`
= off in the theme (Appearance → Screen) switches it off; `_SLYNX_DIRECT` on the root says when.
Compositor, not yet: shadows and fades from the theme, window opacity (`_NET_WM_WINDOW_OPACITY`),
a desktop picture.

## slynxcontrol

No panels: the desktop stays free. Tap **Super** (alone) and slynxcontrol comes up in the middle of
the screen over the darkened desktop; Super again, Esc or a click beside it closes it; choosing
something closes it too. Drawn from the theme like every slynx program.

- a search: type, and windows and programs narrow down; Enter takes the first
- the programs pinned to it (its own list: ~/.config/slynx/control.conf, set in slynxsys →
  Desktop → slynxcontrol; slynxnav's pins are separate), up to 12
- the clock and date; battery (`/sys/class/power_supply`), volume (PipeWire's `wpctl`), the
  network (the default route, its Wi-Fi name through `iw`); a click on volume or network opens
  its page in slynxsys (System → Sound, System → Network): no windows of their own
- **windows** as live pictures (the compositor's, `sx_draw_window`), most recently used first,
  the last one marked; minimised ones wait here (slynx-wm minimises with the title bar's – or
  when a program asks); a click brings one back (`_NET_ACTIVE_WINDOW`)
- pinned programs (slynxnav's), or what the search finds among your menu's programs
- what lies in `~/Desktop` (there are no icons on the desktop), opened with `xdg-open`
- the recent notifications (slynxnote's history)
- the tray, top right: the icons programs gave slynx's watcher (StatusNotifierItem, the D-Bus
  protocol Electron, Chromium, Qt and libappindicator programs speak; its names say org.kde, the
  code is ours). slynxnote's process keeps the list (apps/note/tray.c), so programs can register
  while slynxcontrol is closed; slynxcontrol asks for it when it opens (apps/control/tray.c).
  Pixels a program sends are drawn (sx_image); an icon given only by name shows its first letter
  until icon themes come. Click: Activate; middle: SecondaryActivate; right: ContextMenu.
  Icons by name come from the icon theme (lib/icon.c). A program's own menu
  (com.canonical.dbusmenu) is drawn as our menu. Old-style XEmbed icons (Wine/Proton) are
  docked by slynxnote (apps/note/xembed.c: it holds _NET_SYSTEM_TRAY_S0, keeps each icon in a
  box off the screen) and offered as StatusNotifierItems, so they show with the rest; clicks go
  to them as mouse presses.

slynx-wm grabs Super passively: while it is held the keyboard is the WM's, so it knows whether
Super was alone (slynxcontrol) or part of a shortcut (kept for later).

## slynxnote

Notifications as bubbles, top right, newest on top, drawn from the theme: the program's name, the
summary, the text, its buttons. It is the freedesktop.org notification service
(`org.freedesktop.Notifications` on the session D-Bus, through libdbus), so Firefox, Thunderbird,
Signal, Steam and `notify-send` show their notifications without knowing slynx. A bubble goes
after six seconds (or the time the program asks); a critical one (battery, errors) stays, framed
in the danger colour, until clicked. A click is its default action, a button its own; both close
it. The last 50 are kept in `~/.cache/slynx/notifications`; slynxcontrol shows the recent ones.
The session starts it.

## slynxnav

The menu. slynx-wm opens it on a right-click on the empty desktop, at the mouse.

- your pinned programs and own entries on top, then the categories with the programs you use
  (AI, Accessories, Development … Other); **Show all** shows everything installed, until the menu
  closes
- Open terminal here (`$TERMINAL`, else xterm) · Create folder / file / launcher on the desktop
  (asks for a name, never overwrites)
- Lock screen (slock, xsecurelock, i3lock, xlock, xscreensaver … whatever is installed), Log out
  (in the slynx session: ends slynx-wm), Restart, Shut down (loginctl); the last three ask first
- keys: ↑ ↓, → opens a submenu, ← closes it, Enter, Esc
- reads `.desktop` files itself (Desktop Entry spec: Name in your language, TryExec, OnlyShowIn,
  NoDisplay, Terminal, field codes), no GLib
- settings: `~/.config/slynx/nav.conf` (slynxsys → Desktop → slynxnav writes it)
- categories: the freedesktop main categories under their usual names, plus AI, plus your own
  (`[categories] program.desktop=Name` moves a program, also into a new category)

Not yet: icons (needs PNG/SVG loading).

## slynxterm

The terminal. One window, one shell, no tabs. Black background, white text (theme:
`terminal-background`, `terminal-foreground`, `font-mono`).

- its own VT parser, no libvterm: speaks enough xterm that `TERM=xterm-256color` is true:
  16 / 256 / true colours, bold, italic, underline, reverse, strike, cursor movement, scroll
  regions, insert / delete lines and characters, the alternate screen (vim, less, htop, mc),
  bracketed paste, application cursor keys, modifiers on arrows and F keys, answers to colour and
  cursor-position questions, the window title
- UTF-8, wide characters (日本語), and a character the font lacks comes from one that has it
  (fontconfig), like GTK terminals do
- 5000 lines of scrollback: Shift+PgUp / PgDn, the mouse wheel
- select with the mouse (a double click takes a word): that's the X selection, middle click pastes
  it; Ctrl+Shift+C / V for the clipboard; Shift+Insert pastes the selection
- the window manager resizes it in whole cells
- `slynxterm -d dir`, `slynxterm -e command args …`

Not yet: mouse reporting to programs (mc and vim mouse modes), combining accents drawn on their
letter, blinking, very long pastes from other programs (INCR).

## Developing

```sh
meson setup build && ninja -C build
./build/slynxsys
```

The window manager will be tried in a nested X server, without leaving your desktop:

```sh
Xephyr :2 -screen 1280x800 &
DISPLAY=:2 ./build/slynx-wm &
DISPLAY=:2 ./build/slynxsys
```
