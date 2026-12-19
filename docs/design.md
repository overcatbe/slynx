# slynx: design

slynx is a desktop environment for X11, and for X11 only. GNOME has become Wayland-only, KDE
Plasma has dropped its X11 session, and GTK has deprecated its X11 backend ahead of GTK 5. slynx
is built for users who stay on X11 and want a complete, modern desktop there: written in plain C,
configured in plain text, and free of GNOME, KDE and Wayland components.

## Architecture

```
slynx programs   window manager · panel · overview · menu · settings · file manager · tools
                 ────────────────────────────────────────────────────────────────────────
libslynx         widgets, theme, scaling, layout, input, touch, translations
                 ────────────────────────────────────────────────────────────────────────
X11 base         libX11 · XRender · Xft / fontconfig / freetype · X extensions
                 ────────────────────────────────────────────────────────────────────────
X server         Xorg, or any X server (XLibre, Xephyr …)
```

- **The X server is not part of slynx.** slynx relies on X.Org. The client libraries it uses
  (libX11, Xft, fontconfig, freetype) are required by every X program, including those running
  under XWayland, and will remain maintained for the foreseeable future.
- **No GTK, GLib or Qt.** slynx draws its own widgets on Xlib and Xft. The toolkit grows with the
  needs of the slynx programs.
- **Freedesktop conventions are used where they are plain files:** `.desktop` entries, icon
  themes, XDG directories, the thumbnail cache. They are shared between desktops; slynx depends
  on no code behind them.
- **Bundled code is limited to single-file libraries:** NanoSVG for SVG icons. Pictures are read
  with the system's libpng, libjpeg and libwebp.

## Principles

- **Verified independence.** slynx programs link only X.Org's libraries, fontconfig, the libraries
  listed in the README, and libc. They call no GLib, GTK, Pango, Qt or Wayland function. `meson
  test` runs `tools/check-deps` on every program and fails if that ever changes. Dependencies
  pulled in further down by the system's own libraries (for example FreeType built with HarfBuzz)
  are outside slynx's scope.
- **Language and build:** C11, meson, POSIX interfaces wherever possible.
- **Licence:** GPL-3.0-or-later.
- **Look:** corners rounded only a little (radius 2–4 px looks right) and flat colours, or a 3D look
  where a theme asks for one (`bevel`). Shadows, fades and the glass of the overview come from
  slynx's own compositor. All of it is defined in one theme file: see [theme.md](theme.md).
- **Fonts** are a setting like colours. Any font works; bitmap fonts are drawn crisp at their native
  sizes.
- **Scale** comes from the desktop's `Xft.dpi` or from the theme, never from the monitor's
  reported size.
- **Window frames** are drawn by the window manager (server-side decorations), not by each program.
- **Settings live in slynxsys.** Programs have no settings windows of their own; their files are
  `~/.config/slynx/<program>`, written by slynxsys.

## Names

Every slynx program starts with **slynx**. Two forms:

- **Programs a user opens** are one word: slynxsys, slynxterm, slynxedit, slynxmail, slynxcal,
  slynxsvg, slynxview, slynxshot, slynxdisk, slynxvault, slynxtraffic, slynxcontrol, slynxnav,
  slynxbar, slynxlock, slynxnote, slynxclip, slynxhandle, slynxkbd, slynxsaver, slynxmedia, slynxvoice. The file manager, millerSX, and the AI,
  AIcoveSX, are the exceptions.
- **Background components and helpers** carry a hyphen: slynx-wm, slynx-keyring, slynx-power, slynx-guardd,
  slynx-roothelper, slynx-mount, slynx-btsend.

## One theme for every program

One theme file and one settings program decide how every program looks, not only slynx's own.
For the others, slynx writes their native formats:

| Programs | Mechanism |
| --- | --- |
| slynx programs, slynx-wm | read the theme file directly |
| GTK 3 (Firefox, Thunderbird, GIMP …) | a generated block in `~/.config/gtk-3.0/gtk.css` |
| GTK 4 | a generated block in `~/.config/gtk-4.0/gtk.css` (partly honoured) |
| theme name, icons, font in GTK programs, live | XSETTINGS, served by slynx-wm |
| Qt | the colour scheme in `kdeglobals` |
| fonts for every program | a user fontconfig file |
| X programs that draw with Xft | `Xft.*` X resources, set with xrdb |

GTK programs take colours, font, icons and cursor from slynx; widget shapes come from a plain
base GTK theme.

## Status

Complete and in daily use:
- **libslynx**: the toolkit, with input methods (dead keys, compose), touch input, HiDPI scaling
  and translations
- **the desktop**: slynx-wm with its compositor and workspaces, slynxbar, slynxcontrol,
  slynxnav, slynxnote with the system tray, slynxclip, slynxlock, slynx-power, slynxhandle,
  slynxsaver, slynxkbd
- **slynxsys**: all settings, the theme bridges, and the system, network, security, server and
  AI pages
- **security**: slynx-roothelper with polkit, the firewall and traffic guard, slynx-keyring, SSH
  access with keys or a time-based one-time code
- **programs**: millerSX, slynxterm, slynxedit, slynxmail, slynxcal, slynxview, slynxshot, slynxsvg,
  slynxdisk, slynxvault, slynxmedia, slynxvoice, slynx-mount, slynx-btsend, and AIcoveSX (chat, pictures,
  voice, speech-to-text with Listen)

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
| text box (several lines) | `sx_textbox_new`; `sx_textbox_readonly`: a text to read and copy from (no frame, no cursor); `sx_textbox_font` | as a text field, ↑ ↓ PgUp PgDn; dragging selects, Ctrl+A C X V; read-only: dragging, Ctrl+A, Ctrl+C |
| number field | `sx_entry_new` + `sx_entry_digits`, `sx_entry_chars` (width); `sx_entry_spin` adds ▲▼ | as a text field, only 0 … 9; ↑ ↓ step with ▲▼ |
| suggestions under a field | `sx_suggest_new`, `sx_suggest_attach` (one list can serve many fields) | type a part, click a hit |
| font chooser | `sx_font_chooser_new`: name with suggestions, size, pt/px, bold, sample; gives a fontconfig name | |
| sample (a text in a font of its own) | `sx_sample_new`, `sx_sample_set_font` | |
| colour field | `sx_color_field_new`: `#rrggbb` and a box showing it; taken once it is a whole colour; a click on the box opens the chooser | |
| tabs | `sx_tabs_new`: names in a row, the chosen one with the accent bar under it (slynxsys pages: `form_tab`, `form_show_tab`) | ← → |
| cake | `sx_cake_new`, `sx_cake_set`: shares of a whole as a ring; one slice can stick out with what's in it around it (slynxsys → Disks) | |
| theme preview | `sx_preview_new`: the live theme, small (desktop, window, sidebar, field, buttons, terminal) | |
| colour chooser | `sx_color_pick`: a small window with a saturation/brightness square, a hue strip, `#rrggbb`, the theme's colours and some more; every change at once; Use takes it and closes | type in the field; Enter takes it and closes, Esc or a click outside closes |
| swatch (a box in one colour) | `sx_swatch_new`, `sx_swatch_set` | |

Every element exists once, in the library: programs reuse them rather than build their own. See-through windows: `sx_use_argb` before making them
(32 bits with alpha, the canvas draws with alpha; `sx_argb_visual`, `sx_argb_pixel`); slynx-wm
gives such a window a 32-bit frame so the alpha survives, with a solid title bar.
Colours from one colour: `sx_palette_make` (dark or light, a colour harmony; tinted greys, contrast
checked with `sx_contrast`, WCAG). Canvas clips nest (`sx_canvas_clip` inside a scroll region stays
inside it; its unclip goes back to the region's). A program that keeps things from the theme itself (a
terminal's fonts) sets `app->on_theme`: called when a saved theme was read again. `sx_font_open` opens a font the way the theme says it is
drawn (scale, smoothing, hinting, subpixel order). `sx_widget_raise` and floating lists (they place
themselves under their field and are drawn over everything, scroll regions too) are there for
anything that has to lie over a page.


## slynx-wm

The window manager frames every window, drawn from the same theme.

- 1 px border and a flat title bar; the focused window's bar is lighter.
- Move by the title bar, resize from the invisible edge outside the frame; Alt + left drag moves
  and Alt + right drag resizes from anywhere in a window. A switch in slynxsys → Keys turns that
  off, so programs that use Alt+click themselves (Blender) get every click.
- Maximise by button or by double-clicking the title; dragging a maximised window restores it
  under the pointer. The button with the middle click makes a window only tall, with the right
  click only wide (each again: back); programs that ask for only one direction get just that.
- A window's menu (slynxnav `--window ID X Y [BAR EDGE]`): a right click on the title bar, on the
  window's button on a bar (beside the bar), or Alt+Space.
- Close asks the program first (`WM_DELETE_WINDOW`); programs that cannot be asked are closed.
- Click to focus; Alt+Tab returns to the previous window, Alt+F4 closes.
- Workspaces (one to eight), fullscreen (`_NET_WM_STATE_FULLSCREEN`), reserved space for docks
  (`_NET_WM_STRUT`), optional edge snapping.
- No frame for docks, splash screens, notifications, menus, and windows that request none
  (Motif hints).
- If slynx-wm exits, X returns the windows; on restart they are framed again in place.
  `kill -HUP` restarts it within the same process, so a new build takes over without logging out.

**The compositor** (`apps/wm/comp.c`) is part of slynx-wm and uses only X.Org's extensions:
Composite, Damage, XFixes, Render, Present and Shape. Every window draws into its own offscreen
picture; slynx-wm assembles the screen (desktop, then windows from bottom to top, translucent ones
blended, shaped ones clipped) and Present shows it at the next vertical blank. Two back buffers
alternate, each redrawing only what changed since it was last shown. If Present fails, the
compositor reports it and continues without vsync rather than freezing. Shadows and fades are
optional (Appearance → Edit). Fullscreen windows that cover the screen, or that request it with
`_NET_WM_BYPASS_COMPOSITOR`, are shown directly, so games run uncomposited. If another compositor
is already running, slynx-wm does not composite and says why.

A compositor is required on some laptops: without one, programs draw straight to the visible
screen, and panels with Panel Self Refresh may not notice the change and stop updating. slynx
sets no driver-specific options.

## slynxcontrol

slynx has no permanent panel requirement: the desktop stays free. Tapping **Super** (or the touch
handle) opens slynxcontrol over the whole screen.

- The screen behind it is shown as frosted glass: captured once on opening, blurred, and tinted
  with the theme's background colour.
- Top left: the machine's name, the pinned programs, **All apps** and **Settings**.
- Below them, every open window as a live picture from the compositor (`sx_draw_window`), on any
  workspace, marked with its workspace when there is more than one. Choosing one sends
  `_NET_ACTIVE_WINDOW`.
- Top right: date and time, meters for CPU, memory, disk, temperature and GPU, the system
  (battery, sound, network), the tray and the latest notifications.
- Super again, Esc, or a click on empty space closes it.

**The tray** implements StatusNotifierItem (the D-Bus protocol of Electron, Chromium, Qt and
libappindicator programs) including their menus (com.canonical.dbusmenu). slynxnote keeps the list,
so programs can register while slynxcontrol is closed. Legacy XEmbed icons (Wine, Proton) are
docked by slynxnote and offered as StatusNotifierItems.

slynx-wm grabs Super passively, so it can tell a single tap (slynxcontrol) from a key combination.

## slynxnote

Notifications as bubbles at the top right, newest first, drawn from the theme. slynxnote is the
freedesktop.org notification service (`org.freedesktop.Notifications`, via libdbus), so Firefox,
Thunderbird, Signal, Steam and `notify-send` work unchanged. Bubbles close after six seconds or
the time a program requests; critical ones stay until clicked. A left click runs a bubble's default
action (it opens what it's about); its ×, a right or a middle click close it without opening
anything. The last 50 are kept in
`~/.cache/slynx/notifications` and shown in slynxcontrol.

## slynxnav

The menu, opened by a right-click on the empty desktop.

- Pinned programs and entries on top, then categories: **slynx** first (slynx's own programs,
  together; slynxsys stays at the very top), then the freedesktop main categories, AI, and
  user-defined ones; **Show all** lists every installed program.
- Open a terminal here; create a folder or file on the desktop.
- Lock (slynxlock, or whatever locker is installed), log out, restart, shut down; the last three
  ask for confirmation.
- Keyboard: ↑ ↓, Home, End, Page Up, Page Down, → opens a submenu, ← closes it, Enter, Esc.
- Every slynx menu (this one, the right-click menus, the bar's) is at most three quarters of its
  monitor tall; a longer one scrolls: the wheel, or the mouse resting on the arrow strip at its top
  or bottom.
- `.desktop` files are read by slynxnav itself (names in the user's language, TryExec,
  OnlyShowIn, NoDisplay, Terminal, field codes).
- Layout and categories are kept in `~/.config/slynx/nav.conf`, edited in slynxsys.

## slynxterm

The terminal: one window, one shell, no tabs, no menu bar (copy, paste and zoom on the right-click menu). Its colours
are a terminal theme of its own (`~/.config/slynx/term`, set in slynxsys), or the desktop theme's
while none is chosen; its font is `font-mono` from your fonts (`~/.config/slynx/fonts`).

- Its own VT parser, compatible with `TERM=xterm-256color`: 16, 256 and true colours, text
  attributes, scroll regions, the alternate screen, bracketed paste, application cursor keys,
  modified arrow and function keys, mouse reporting, window titles.
- UTF-8, wide characters and combining accents; glyphs missing from the font come from a
  fallback font through fontconfig.
- 5000 lines of scrollback (Shift+PgUp/PgDn, mouse wheel, Shift+Home/End for its top and bottom);
  zoom with Ctrl+Plus/Minus.
- Selection with the mouse (double click selects a word) as the X primary selection;
  Ctrl+Shift+C/V for the clipboard, Ctrl+Shift+A selects all.
- Ctrl+Shift+F: a find bar at the bottom (Enter the next one up, Shift+Enter down, Escape done);
  what it finds is selected and scrolled into sight. Ctrl+Shift+N: a new window in the same folder.
- Ctrl+click on an address (http://, https://, file://, www.) opens it with xdg-open; in a
  program that uses the mouse (mc, vim, htop) it's Ctrl+Shift+click.
- `slynxterm -d dir`, `slynxterm -e command args …`.

## Installation

See the [README](../README.md): dependencies, build, installation, and what the installation
changes on the system.

## Development

```sh
meson setup build && ninja -C build
meson test -C build
```

The desktop can be tried in a nested X server, next to the current session. Give it a home of its
own: what slynxsys saves in there (a theme, fonts, the keyboard) would otherwise be your real
desktop's settings, there at its next login.

```sh
Xephyr :2 -screen 1280x800 &
mkdir -p /tmp/slynx-try
HOME=/tmp/slynx-try DISPLAY=:2 ./build/slynx-wm &
HOME=/tmp/slynx-try DISPLAY=:2 ./build/slynxsys
```

Run from the source tree, `tools/slynx-session` uses the fresh build instead of the installed
programs. After installing, `kill -HUP` on slynx-wm replaces it in place; the windows stay.
