# Contributing to slynx

Contributions are welcome: code, translations, documentation, icons. Send a pull request
directly; there is no need to open an issue first. Every pull request is read line by line
before it is merged, so a clear description of what it changes and why helps it along.

## The ground rules

slynx is an X11 desktop with a few firm decisions. A pull request that goes against them will
not be merged, however good the code is:

- **C only** (C11), built with meson. No other languages in the programs.
- **No GTK, GLib, Qt, GNOME, KDE or Wayland libraries.** `meson test` runs `tools/check-deps` on
  every program and fails if one links or calls them. New dependencies are kept to plain C
  libraries that Slackware ships; please say in the pull request why one is needed.
- **No plugin system**, no loadable code, no scripting layer. New features go into slynx
  itself, in C.
- **X11 only.** No Wayland code paths.
- **Settings belong in slynxsys.** Programs get no settings windows or option menus of their
  own; a new setting is a field on the program's slynxsys page, stored in
  `~/.config/slynx/<program>`. The theme file holds only looks (colours, fonts, sizes, icons).
- **Reuse libslynx.** Before writing a helper in a program, look in `lib/`: running commands
  (`sx_run`), questions (`sx_ask_full`), D-Bus (`sx_dbus_watch`), strings, pictures, the widgets.
  A job needed twice belongs in the library.
- **Root only through slynx-roothelper.** Anything that needs root becomes a fixed action there,
  with checked arguments and its own polkit id. No new setuid programs, no new privileged
  helpers, no commands passed through to a shell.
- **Names:** programs a user opens are one word (`slynxsomething`), background components carry
  a hyphen (`slynx-something`). millerSX and AIcoveSX are the only exceptions.

## Code

- Follow the style of the file you change: 4 spaces, braces on the same line, comments that say
  why rather than what.
- Anything that reads outside data (files, archives, D-Bus messages, network input, `.desktop`
  files, translations) must treat it as hostile: check lengths, never follow links blindly,
  never run what a file says without asking.
- Build and test before sending:

  ```sh
  meson setup build && ninja -C build
  meson test -C build
  ```

- Try desktop changes in a nested X server, next to your session. Give it a home of its own:
  what slynxsys saves in there (a theme, fonts, the keyboard) would otherwise be your real
  desktop's settings, there at its next login.

  ```sh
  Xephyr :2 -screen 1280x800 &
  mkdir -p /tmp/slynx-try
  HOME=/tmp/slynx-try DISPLAY=:2 ./build/slynx-wm &
  HOME=/tmp/slynx-try DISPLAY=:2 ./build/slynxsys
  ```

- Mark every text a user sees for translation with `_()` (or `N_()` in tables), and keep
  sentences whole rather than gluing them together from pieces.

## A page of slynxsys

Every page is one file in `apps/slynxsys/pages/`, described by one table:

```c
const SysPage page_ssh = {
    .area = N_("Security"), .name = N_("SSH"), .id = "security/ssh",
    .words = "ssh keys authorized_keys login remote phone code",
    .about = "...",
    .build = ssh_build,         /* makes its widgets with the form_* calls */
    .load = ssh_load,           /* reads its files into them */
    .apply = ssh_apply,         /* writes them; NULL: nothing to apply */
};
```

slynxsys knows nothing else about a page: adding one means adding a file and one line in `pages/pages.c`. A group (an
area with tabs) lists its pages in a `SysTab` table. A page never touches another page's files.

## Translations

The built-in languages are in `po/` (German, Greek, Spanish); the fun ones (Pirate, Wizard, Wienerisch,
LOLCAT, USS Enterprise) are in `extras/languages/` and installed with `-Dfun_languages=true`.

- `ninja -C build slynx-pot` collects the texts, `ninja -C build slynx-update-po` brings them
  into every language.
- Keep `%s`, `%d`, `%u` and `\n` exactly as in the English text: same number, same order. The
  build runs `msgfmt --check` on every language and stops on a mismatch.
- New languages, real ones too, go into `extras/languages/`; the built-in set stays small.
  Corrections to German, Greek and Spanish are welcome in `po/`.

## Icons

- **SVG only.** No PNG or other pixel icons, in the theme or in programs.
- Every icon is drawn by `tools/icons/draw.py` in slynx's style (outlines on a 32 × 32 grid, the
  theme's harmony colours, never a copy of another program's logo): add or change the shape
  there and run it again. The style is in [handbook/icons.txt](handbook/icons.txt).
- Names are those of freedesktop's Icon Naming Specification; another program's icon is named after the `Icon=` line
  of its `.desktop` file, looked up, never guessed, and shows what the program does.
- slynx's SVG reader takes path, rect, circle, ellipse, line, polyline, polygon, g, gradients, opacity, transform. It
  doesn't read `<use>`, `<symbol>`, `<text>`, clipPath, mask, filters, embedded images.

## Documentation

- `handbook/` is the documentation, a plain text file a page: slynxsys → Documentation, the wiki and slynx.org are
  made from it. Keep it in step with the code in the same pull request.
- The format is described at the top of `apps/slynxsys/pages/handbook.c`; `tools/handbook check` (part of
  `meson test`) finds broken lines and dead links.
- It is in English only; slynx's own texts are what gets translated.

## Licence

slynx is GPL-3.0-or-later. By sending a pull request you agree that your contribution is
published under the same licence.
