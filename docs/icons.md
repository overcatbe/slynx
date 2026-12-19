# slynx icons

slynx brings its own icon theme, **slynx** (`data/icons/slynx/`, installed to
`share/icons/slynx`): geometric outlines in the theme's own colours. Every icon is drawn by one
script, `tools/icons/draw.py`; change a shape there and run it again:

    python3 tools/icons/draw.py

## The style

- **Straight lines, 45° cuts, sharp corners.** `stroke-linejoin="miter"`, `stroke-linecap="square"`.
  Round only where the thing itself is round: note heads, the sun in a picture, a disc.
- **Wide shapes.** Folders much wider than tall, the folder tab cut at 45°, a page with its
  corner folded at 45°, packages as a box seen at 45°.
- **Outlines only**, transparent inside; the letters a–z, 0–9 are the exception: filled (they read better solid).
- **Letters are Orbitron Bold's own outlines** (Matt McInerney, The League of Moveable Type, SIL
  Open Font License 1.1: `tools/icons/OFL-Orbitron.txt`). `tools/icons/ttf.py` reads
  them out of `Orbitron-Bold.ttf` into path data, nothing else needed. Wide and square: PDF, M↓,
  PY, JS, ZIP, TGZ …, S on the Slackware package, Aa on fonts, the letters a–z and 0–9.
- **A gradient from harmony colour 1 into colour 2**, top left to bottom right, so it follows
  whatever the theme is.
- **Drawn on a 32 × 32 grid** (`viewBox="0 0 32 32"`), a margin of 3 around the edge.
- **Two weights**, so a big icon keeps a thin line:
  - `scalable/` — stroke 1.5, used from 8 to 48 px (menus, columns, the tray, title bars)
  - `scalable-light/` — stroke 1.0, used from 49 to 512 px (previews, galleries, slynxcontrol)

  `index.theme` gives each its MinSize/MaxSize; the icon lookup (`lib/icon.c`) takes the one
  the size falls into. The letters exist once (`scalable/letters/`, filled, no weight).

## The logo

The slynx logo is the lynx head, `apps/slynx.svg`: pointed ears with their
tufts, the cheek ruff, slanted eyes, a nose. slynxcontrol is the same lynx with a wizard hat.

## Row icons (actions/)

Small buttons at the end of a list's row (slynxsys: AI, Passwords, Web; `sx_list_row_actions`),
named as freedesktop's action icons so other themes have them too:
`media-playback-start` ▶, `media-playback-pause` ⏸, `media-playback-stop` ■, `configure` (a gear with straight teeth),
`edit-delete` (the bin), `go-jump` (open it), `list-add` +, `view-reveal` (an eye: show),
`dialog-password` (a key: copy the password), `avatar-default` (a person: copy the user),
`document-edit` (a pen), `dialog-information` (details), `view-refresh` (sync, restart),
`text-x-log` (a log), `action-unavailable` (block), `network-connect` / `network-disconnect`
(a plug), `system-shutdown` (on at boot; with `system-suspend`, a moon, and `system-reboot` on the locked
screen). Quiet until the mouse is on the row; each has a tooltip.

## The menu's categories (categories/)

For slynxnav with its icons on, named as freedesktop names them: applications-accessories (a
pencil), -development (< / >), -education (a cap), -games (a gamepad), -graphics (a picture),
-internet (the globe), -multimedia (a film strip), -office (a briefcase), -science (a flask),
-system (the chip), -other (a box), -ai (the spark); Settings uses preferences-system (the gear).

## More to choose (categories/)

For slynxsys → slynxnav → Your menu → Icon… (a category's own icon), in the chooser's groups
(draw.py: MORE); slynxsys → Documentation → Icons shows them the same way. All weather icons share one cloud (`cloud()`), suns and
snowflakes are `sun()` and `flake()`. Nothing that belongs to someone else: no Tux, no starships.

- **Useful** (`cat-…`): music, video, photos, chat, mail, writing, money, books, calendar, weather, maps, virtual, retro, 3d, fonts, backup, cloud, kids
- **Funny** (`fun-…`): lynx-paw, rubber-duck, coffee, rocket, ghost, sleeping-cat, lying-cat, robot, ufo, cactus, crown, wine, beer, puking-cat
- **Fun languages** (`lolcat- / pirate- / wizard-…`): cat, cat-in-box, hat, parrot, chest, skull, rum, flag, hat, wand, crystal-ball, spellbook
- **Weather** (`weather-…`): sunny, partly-cloudy, cloudy, rain, heavy-rain, snow, thunder, fog, wind, moon, night-cloudy, rainbow, hot, cold, sunrise, umbrella
- **Sport** (`sport-…`): football, basketball, tennis, bicycle, shoe, dumbbell, trophy, medal, mountain, swimming, stopwatch, chess
- **Music** (`music-…`): guitar, electric-guitar, piano, drum, microphone, headphones, vinyl, speaker, cassette, metronome, mixer, radio
- **Nature** (`nature-…`): mountains, sea, sailboat, beach, island, pine, tree, forest, flower, leaf
- **Animals** (`animal-…`): fish, bird, owl, fox, dog, bear, rabbit, butterfly, turtle, whale, bee
- **Wienerisch** (`wien-…`): melange, riesenrad, sachertorte, schnitzel

## slynxsys' places (categories/)

One icon per slynxsys area and group page, `slynxsys-<page>`: appearance (three squares in
harmony), programs, system (a chip), tools, ai (a spark), security (a shield), server (a rack),
documentation (a book), input, sound, network, power, hardware, sensors (a thermometer),
startup (a rocket), web, wireguard (a tunnel), remote. Shown big and faint (10 %) behind the page
it belongs to, bottom right. The sidebar itself carries no icons.

## Families

One shape per kind of thing, a word on it for what exactly:

- **Folders**: the folder, with what's in it drawn inside (lines, picture, notes, play, arrow,
  house, screen, template grid, people, globe).
- **Text and code**: the page; plain text has lines, code has its language (C, H, C++, PY, JS,
  GO, RS, LUA, PHP, JAVA, C#, PL, RB, TEX, MK, SQL, CSS, XML, {}), HTML has `</>`, scripts `>_`.
- **Documents**: the page with lines, PDF, ODT, DOC, RTF; spreadsheets a grid; slides an easel.
- **Archives**: the page with their format (ZIP, TAR, TGZ, ZST, GZ, XZ, BZ2, 7Z, RAR).
- **Packages**: the box at 45°, with S (Slackware), D (deb), R (rpm), A (AppImage).
- **Pictures, music, film**: a framed landscape with a sun, two notes, a film strip with play.
- **Drives**: a wide box with cut corners (disk), a USB stick, a disc, a memory card.

## Other people's programs

`OTHERS` in `draw.py` covers less common programs; `COMMON` covers the everyday programs most
systems have (terminals, file managers, editors, players, mail, chat, calculators,
keys, printers …). Their names are the `Icon=` lines of Slackware's own `.desktop` files, never
guessed. Each one shows what the program *does* in our style, never a copy of its logo; programs
of one kind share a shape, with a letter where they need telling apart (players, music, chat,
browsers). A `.desktop` file that names a picture by its path (`Icon=/usr/share/pixmaps/x.png`)
finds ours by the file name (`x`).

## How the colours get in

slynx's SVG reader (`lib/svg/`, grown from nanosvg) reads a style sheet of ours before each icon
(`lib/icon.c`): the classes `slynx-1`, `slynx-2`, `slynx-3` (the theme's harmony colours),
`slynx-fg`, `slynx-bg`, `slynx-accent`, `slynx-danger`, `slynx-ok`, and KDE's `ColorScheme-*`,
each setting `color`; a gradient stop with `stop-color="currentColor"` and a class takes it.
Allowed: path (arcs too), rect, circle, ellipse, line, polyline, polygon, g, gradients, opacity,
transform. Not read: `<use>`, `<symbol>`, `<text>`, clipPath, mask, filters, embedded images.

## Names

The freedesktop Icon Naming Specification, so programs find them: `apps/slynxterm.svg`,
`places/folder.svg`, `mimetypes/text-x-python.svg`, `emblems/emblem-symbolic-link.svg` …
Letters for programs without an icon of their own: `letters/a.svg` … `letters/z.svg`,
`letters/0.svg` … `letters/9.svg`.

**Only slynx icons** (Appearance → Edit → Icons → slynx only, `icons-ours-only`): the tray and the title bars show
only icons from this theme, never a program's own picture or another theme; a program without
one shows its letter. Icons are read again when the theme changes (they take its colours as
they're read).
