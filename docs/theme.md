# The slynx theme

One file decides how everything looks: `~/.config/slynx/theme`
(or `$XDG_CONFIG_HOME/slynx/theme`).

It is plain text, one variable per line, like CSS custom properties:

```ini
# a comment
yellow      = #d4ff02          # your own name ...
accent      = $yellow          # ... used here: $name is the value of another variable
focus       = $accent          # chains work too
radius      = 3
```

- The built-in defaults come first, your file second: **whatever your file sets wins**,
  everything else keeps its default. A theme file only needs the lines it changes.
- `$name` refers to another variable. Order doesn't matter: a variable may be used before the
  line that sets it. Loops (`a = $b`, `b = $a`) are caught and reported.
- You may invent your own names (`yellow`, `ink` …) to use in `$references`.
- `#` at the start of a line, or after a space, starts a comment. A value's own first `#` is a
  colour (`accent = #d4ff02`).
- Unknown names are kept and ignored, so a newer theme file still works in an older slynx.
- Saved themes live in `~/.config/slynx/themes/`, the file named after the theme with `_` for the
  spaces (`Cobalt_Dawn`; the name itself, `theme-name`, keeps them). A theme that travels (Export,
  slynx.org) ends in `.slynxtheme`; Import takes it with or without. Only real themes show in the
  list: other files there (a README, a picture) are left out.
- A theme is data and a name. slynxsys writes the themes it saves and imports without comments and
  without your own names nothing uses; who made it and a line about it go into `theme-author` and
  `theme-about`.

Ready-made themes are in `data/themes/`. To use one:

```sh
mkdir -p ~/.config/slynx
cp data/themes/slynx ~/.config/slynx/theme
```

## The variables

### Colours, by role

Widgets never use a colour directly; they ask for a role. Change the role, and every widget
that plays it changes with it.

| Variable | Default | What it is for |
| --- | --- | --- |
| `background` | `#1d1f24` | the window |
| `surface` | `#26282e` | things on it: fields, buttons, cards |
| `background-dark` | `#16181c` | sidebars, the editor |
| `desktop` | `$background` | the desktop behind all windows (slynx-wm paints it) |
| `theme-mode` | `custom` | `auto`: slynxsys works out every colour above from the next three (and writes them); `custom`: as set |
| `theme-tone` | `dark` | `dark` or `light` (automatic) |
| `theme-base` | `#5c9cf5` | the one colour (automatic) |
| `theme-harmony` | `complementary` | `monochromatic`, `analogous`, `complementary`, `split-complementary`, `triadic`, `tetradic`: three colours: 1 yours (accent), 2 focus and the gradient's start, 3 its end (automatic) |
| `theme-tint` | `none` | the greys: `none` (pure grey), or `1`, `2`, `3`: a hint of the harmony's colour 1, 2 or 3 (automatic) |
| `theme-depth` | `70` | how far the desktop gradient goes towards black (dark) or white (light), 0 … 100 (automatic) |
| `theme-name` | (empty) | the theme's name; slynxsys keeps saved themes as `~/.config/slynx/themes/<name>` |
| `theme-author` | (empty) | who made it: text only, one line, 40 characters at most |
| `theme-about` | (empty) | one line about it: text only, 80 characters at most (slynxsys' dice writes one from the theme) |
| `gtk-theme` | (empty) | the GTK theme for GTK programs' shapes (Breeze-Dark, Greybird …); empty: Adwaita, dark or light as `background` is. Their colours come from this theme either way |
| `desktop-mode` | `color` | `color`, or `gradient`: from `desktop` to `desktop-to` |
| `desktop-to` | `$background-dark` | the gradient's other end |
| `desktop-direction` | `vertical` | the gradient's angle in degrees, as CSS: `0` up, `90` to the right, `180` down (`160`: a gentle diagonal); `vertical` (= 180) and `horizontal` (= 90) still read, and become the number when the theme is written clean (Import, Export, Save as) |
| `desktop-mirror` | `off` | `on`: there and back, desktop → desktop-to → desktop |
| `desktop-picture` | (empty) | a wallpaper over the colour or gradient: the path to a PNG, JPEG, WebP or SVG on this machine. It fills each screen, keeps its shape and is cut off evenly where it doesn't fit. A missing file leaves the colour |
| `desktop-picture-strength` | `100` | how strongly the picture covers, 0 … 100: below 100 the colour or gradient shows through |
| `foreground` | `#e4e4e7` | text |
| `dim` | `#8b8d96` | quieter text: hints, details |
| `disabled` | `#55575e` | things that can't be used right now |
| `accent` | `#5c9cf5` | selection, the main button, what stands out |
| `accent-text` | `auto` | text on the accent; `auto` = dark or white, whichever reads better |
| `border` | `#34363d` | lines that separate things |
| `focus` | `$accent` | the ring around what the keyboard is on |
| `selection` | `$accent` | selected text in browsers and GTK programs; the text on it is dark or white, whichever reads better. A browser takes it when it starts |
| `danger` | `#e5534b` | delete, shut down |
| `ok` | `#57ab5a` | done, fine |

Colours are anything X11 understands: `#rrggbb`, `#rgb`, or names like `steelblue`.

### Type

Not in the theme: your fonts are yours. They live in `~/.config/slynx/fonts` (the Fonts tab
writes it) and lie on top of every theme, `title-size` too; a theme file's own font lines count
for nothing and are left out when slynxsys saves, imports or exports a theme. An older theme's
fonts are moved there once.

| Variable | Default |
| --- | --- |
| `font` | `sans-serif:size=11` |
| `font-heading` | `sans-serif:size=14:weight=bold` |
| `font-small` | `auto`: the normal font's family, about 85 % of its size (labels, hints); or a fontconfig name of its own |
| `font-fallback` | `DejaVu Sans Mono`: where a character the fonts lack comes from (✳, ⠋, arrows, emoji …), in every slynx text, as big as the text around it; what it lacks too comes from any font that has it |
| `font-mono` | `monospace:size=11` (the terminal's; `Terminus:pixelsize=16` for crisp bitmaps) |

Fonts are fontconfig names, so any installed font works (`fc-list` shows them):
`DejaVu Sans:size=11`, `Inter:size=10:weight=medium`, `Terminus:pixelsize=16` …

`size=` is in points and grows with the scale. `pixelsize=` is exact pixels and does not:
that is how bitmap fonts like Terminus stay crisp.

How text is drawn, for slynx and (through the bridges) for every other program:

| Variable | Default | |
| --- | --- | --- |
| `font-antialias` | `on` | smooth edges; `off` = hard pixels |
| `font-hinting` | `slight` | `none`, `slight`, `medium`, `full`: how hard outlines are pulled onto the pixel grid |
| `font-subpixel` | `none` | `none`, `rgb`, `bgr`, `vrgb`, `vbgr`: the screen's pixel order, for coloured edges |

slynx programs put these into every font they open (`sx_font_open`), so they win over the
system's fontconfig rules (Slackware's `/etc/fonts` turns antialiasing on for everything). Every
other program gets them through `~/.config/fontconfig/conf.d/50-slynx.conf`
(`apps/bridges/fontconfig.c`: fontconfig's own rules, which win over the system's; gone again at
logout) and as `Xft.*` X resources
(`apps/bridges/xft.c`). slynxsys → Appearance → Fonts sets all of this.

### When the theme is saved

When slynxsys saves it, it sets `_SLYNX_THEME` on the root window, and every
running slynx program reads the theme again at once: slynx-wm's title bars, the desktop colour,
every slynx window. slynx-wm then runs every bridge (`apps/bridges/`), so other programs follow too:

| Bridge | Writes | Who reads it |
| --- | --- | --- |
| fontconfig | `~/.config/fontconfig/conf.d/50-slynx.conf` | every program: how text is drawn |
| Xft | `Xft.*` X resources (xrdb) | X programs that draw with Xft |
| GTK | a marked block at the end of `~/.config/gtk-3.0/gtk.css` and `gtk-4.0/gtk.css`: the named colours (GTK's own, Breeze's, libadwaita's) | GTK 3 and 4 programs, when they start |
| Qt | colour groups and fonts in `~/.config/kdeglobals` | Qt and KDE programs through KDE's platform plugin (the session sets `QT_QPA_PLATFORMTHEME=kde`), when they start |
| XSETTINGS | slynx-wm is the XSETTINGS manager: theme name, font, how text is drawn | GTK programs, live |

Everything else in those files stays as it was (millerX's highlight block in gtk.css, a file
dialog's settings in kdeglobals …). At logout they go again and what was there comes back
(`apps/bridges/theirs.c`), unless Appearance → *slynx's colours in other desktops too* is on.

### The terminal

Not in the theme: terminal is terminal. slynxterm's colours are a terminal theme of their own
(`~/.config/slynx/terminal`), its opacity, copy on select and right click its own settings
(`~/.config/slynx/term`), all in slynxsys → Programs → slynxterm. Only its font, `font-mono`, is
yours (`~/.config/slynx/fonts`, like the other fonts). A theme's old `terminal-…` lines do nothing
and are left out when slynxsys saves a theme.

### Shape and space

All in pixels at scale 1.

| Variable | Default | |
| --- | --- | --- |
| `radius` | `3` | corner rounding. slynx is sharp by design: 2–4 looks right, 0 is square |
| `border-width` | `1` | |
| `bevel` | `0` | the 3D look, in percent, `0` (flat) to `40`; higher: buttons, fields and title bars shaded so they stand out (Appearance → Edit → 3D look) |
| `padding` | `12` | space inside things |
| `spacing` | `8` | space between things |

### States

Hover and pressed colours are not set by hand: they are made from the base colours, so every
theme gets them right for free.

| Variable | Default | |
| --- | --- | --- |
| `hover` | `8` | percent a colour moves toward the text colour under the mouse |
| `pressed` | `16` | percent it moves when pressed |

### Scale

| Variable | Default | |
| --- | --- | --- |
| `scale` | `auto` | `auto` = the desktop's `Xft.dpi` divided by 96, or 1 when nothing is set. Or a factor: `1.5`, `2` |

slynx never guesses the scale from the monitor's physical size: plenty of people run a sharp
screen unscaled on purpose.

## For programmers

`sx_open()` loads the theme into `app->theme` (see `lib/slynx.h`): the colours as `XftColor`,
the fonts opened at the scale as `app->font`, `app->font_heading`, `app->font_small`.
Sizes from the theme are at scale 1: pass them through `sx_px(app, n)`.

`sx_color_mix(app, a, b, pct, &out)` makes in-between colours (hover, pressed).
`sx_theme_get("name")` returns any variable's final value, also your own ones.
