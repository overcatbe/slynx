# The crew (programs)

The programs that come aboard with slynx. Not one o' them has a settings menu: their orders are
in slynxsys, and that's the end of it.

## slynxsys: one place for every damn settin'

The whole machine in one window: how slynx looks, its programs, the ship (keyboard, racket,
network, powder, rigging, sensors, what starts), the AI aboard, how safe it is and what it serves.
None o' slynx's programs has a settings menu of its own: ye give the orders here, once.

The search at the top left finds every page by what's on it. A page with somethin' to save has
Make it so and Revert at the bottom.

`slynxsys --page system/sound` opens straight at a page; `slynxsys --list` shows every page's name.

## slynxnav: the menu

A right click on the empty deck opens it, right at the mouse: slynxsys at the top, yer programs in
yer categories, a quarterdeck (terminal) here, Build a hold… / Draw a chart…,
Lock screen, Log out, Restart and Shut down (the last three ask first, so ye don't scuttle the
ship with a fat finger).

What it shows and in which order is set in [slynxsys → The crew → slynxnav](page:desktop/slynxnav): tick or drag programs
into yer menu, sort it by draggin', right click there for categories. Show the lot, in the menu,
shows every program for a moment.

## slynxcontrol: everythin' on the Super key

Tap Super (the Windows key), or the round handle in touch mode, and it takes the whole screen over
a darkened deck: yer computer's name, under it yer nailed programs (big enough for fat fingers),
**The whole crew** (every program, A to Z, page by page) and **Captain's orders**; under them every
open window as a live picture, whichever deck it's on (a small W2 says where, when ye have more
than one; minimised windows skulk here too). On the right the date and time, battery, volume,
network, the tray and the last three messages. Super again, Esc, a tap on empty space or choosin'
somethin' sends it packin'.

Which programs are nailed to it: [slynxsys → The crew → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: a bar, if ye bloody must

slynx doesn't need a panel, but if ye can't cope without one: [slynxsys → The crew → slynxbar](page:desktop/programs/slynxbar) switches it on.
At the bottom, left to right: the menu, yer nailed programs and the open windows o' this deck
(a click brings one to the front, a click on the one in front minimises it, × closes it). On the
right: the tray, the decks' numbers (when there's more than one: a click or the wheel changes),
the network, the racket, the clipboard and the ship's clock.

- Network: cable or Wi-Fi with its strength, a small lock while a VPN is up. A click opens
  [Network](page:system/network), a right click lists yer VPNs to switch on or off.
- Racket: a click opens a small window with a volume slider, Gag it (mute) and the way to
  [Racket](page:system/sound); the wheel makes it louder or quieter, a middle click gags it.
- Clipboard: shown while slynxclip runs; a click shows what ye copied before (when its history is on).

It can hide until the mouse touches the bottom edge. What it shows, and the ship's clock (time,
date and time, with seconds): its own page. It doesn't poll a damn thing over and over: the
network, the racket and the clipboard tell it when they change.

## slynx-wm: the windows

Draws the windows' frames and title bars and slaps them on the screen without tearin'. Drag a
title bar to move a window. A right click on the deck opens the menu, a tap on Super opens
slynxcontrol.

Decks (workspaces): one to start with, up to eight ([slynxsys → Livery → Workspaces](page:desktop/appearance/Workspaces)). Ctrl+Alt+← and → or
Ctrl+Alt+1 … 8 change between them; with Shift the window ye're in gets dragged along too.

Tiling: a deck can have a bloody template, same page: halves, top and bottom, thirds or 2×2. Drag
the lines till it's right, pick a program for every zone (terminals get a folder), Apply. At login
they're all at their posts; anything else grabs an empty zone, or gets shoved in as a tab where ye
are. Nothing floats about on a templated deck: drag the damn window (or a tab) to another zone and
let go. Several in one zone: tabs, Super+PgUp / PgDn. Remove template means it: the deck's windows
close and the lot is forgotten.

## slynxterm: the terminal (the quarterdeck)

One window, one shell, no tabs, no nonsense. Colours, font and what the right click does are set
in [slynxsys → The crew → slynxterm](page:desktop/terminal). It understands everythin' a modern terminal program
needs (vim, mc, htop and the like, colours, the mouse), keeps 5000 lines to scroll back through,
and copies and pastes like other X programs: select with the mouse, paste with the middle button,
or use Ctrl+Shift+C and Ctrl+Shift+V.

`slynxterm -d folder` starts in that folder, `slynxterm -e command` runs a command in it.

## millerSX: the file manager

Yer files in Miller columns: every hold from `/` down to where ye are sits in its own column,
and what ye pick is shown on the right: a picture fitted to the pane, page 1 of a PDF, a frame of
a video, a music file's cover, the start of a text file, what's crammed in an archive, and the
details (bulk, date, permissions, owner). A hold shows its pictures as a gallery.

Along the top: Up, Home port, `/` (The fleet: yer disks, USB sticks and shares, with Haul aboard
(mount) and Cast off, safe to pull), the marked ports (bookmarks), the location (type a path,
Enter goes there), Ransack and the menu (Fresh window, Captain's orders…, Ransack here…, Open as
Captain…, Stashed charts).

- The marked ports are the same ones millerX, Thunar and the file dialogs show. The menu marks
  the hold ye're in (Ctrl+D) or strikes it off the chart, and opens The Brig.
- The Brig opens in a window of its own (shut it and ye're back where ye were), with every poor
  sod locked up in the brig from every disk, by name, when it was Clapped in irons, Old berth or
  Bulk: Haul back (Enter) returns it where it was, Sink for good… (Delete) and Empty the brig
  ask first.
- Drag a column's right edge to make it wider or narrower; a double click on the edge puts it back.

- Arrows move through the columns, Enter opens (a file with its program), typin' jumps to a name.
- Nothin' runs without askin', however innocent the bastard looks: a program says it is one
  (whatever it calls itself), a launcher shows the command it would run, a script asks whether to
  run it or read it.
- Copy and paste work with other file managers too (Thunar, millerX, file dialogs). A picked
  hold takes in what ye paste. Drag and drop too: Ctrl copies, Shift moves, both link, Alt or
  draggin' with the right button asks.
- Delete claps things in the brig (the same trash other file managers use), Shift+Delete sinks
  them for good after askin'. When somethin's already there, ye choose: Sail past, Keep both,
  Replace or Merge the holds. Copyin' and movin' grind away in the background.
- The right-click menu: Open with (yer programs for it, Some other swab…, Sniff the barrel),
  Make default, archives (Unpack here, Unpack into…, Pack into a chest…), Compare, Inspect cargo
  seals… (checksums), Copy path, Open the quarterdeck here, Inspect (Alt+Enter, permissions too)
  and Open as Captain….
- Columns follow changes on the disk by themselves.
- Ransack (Ctrl+F) finds names containin' what ye type, in the hold ye're in and every hold below
  it. Pick a find to see it on the right, Enter opens it in the columns, Escape goes back.
- More columns than fit: the old ones get shoved off to the left. The bar under the columns,
  Shift+wheel or tiltin' the wheel scroll them smoothly; pickin' somethin' shows the newest again.
- As Captain (Open as Captain…) no pictures, videos, PDFs or archives are read for the preview:
  only their details. The Captain doesn't open dodgy cargo, and neither should ye.

Its orders: [slynxsys → The crew → millerSX](page:desktop/programs/millersx) (also Ctrl+,).
`millersx folder` opens there.

## slynxedit: the editor

For code and text. On the left: the folder ye work in, which ye choose in the field above it
(it's remembered, unlike yer last shore leave). Files open as tabs; a • on a tab means it isn't
saved. Stow it, Reload and Shut it are at the right o' the tabs.

- Colours by language: C, shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON and
  config files. The colours come from yer livery.
- A file another program changes on the disk (an AI, a script, git) is reloaded by itself. If ye
  changed it too and haven't saved, slynxedit doesn't trample yer work: it tells ye, and Reload
  takes the disk's version.
- It never shuts an unsaved file without askin'. Never. Not even if ye beg.

`slynxedit folder` opens that folder, `slynxedit file …` opens files.

## slynxview: pictures

Opens a picture fitted to the window, never blown up bigger than it is: JPEG, PNG, WebP, SVG, and
with ffmpeg also AVIF, HEIC, TIFF and GIF.

- ← and → (Space, Backspace) go to the next and the one before in the same folder.
- The wheel or + and − zoom around the mouse, 1 shows it as big as it is, 0 fits it again; drag
  to haul a big one around.
- F full screen, R and L turn it, a right click has Open with, Show in millerSX and the rest.

`slynxview picture` or `slynxview folder` opens there.

## slynxshot: pictures o' the screen

The snip key (Super+Shift+S, on many laptops Fn+F6) and the Print key grab a picture at once: a
region, a window or the whole bloody screen, as set in [slynxsys → The crew → slynxshot](page:desktop/programs/slynxshot).
For a region the screen freezes: drag a frame, click a window for just that one, Enter for all of
it, Esc for nothin'.

Then a small window: Stow it (to yer Pictures folder), Copy, or Open with another program. In
slynxsys it can be left out: then it's saved and copied straight away, no questions.

## slynxtraffic: who's blabbin' to where

Every outgoin' connection, by program: which program phoned home, to which name and address.
Now ye'll see which ones are snitches.

- **Live**: the newest connections first.
- **By program**: every program, how often, to how many places; choose one to see where.
- **Never**: places nobody on this machine may reach, full stop. **Never** on a connection adds
  it; a name like `*.example.com` covers everythin' below it. **Let it through again** takes it off.

It needs slynx's watcher runnin' (Start, with the administrator's password, the Captain's). The
watcher only writes things down and lets everythin' through, except yer Never list.

## slynxclip: what ye copied stays

Works in the background, without a window. Copy somethin' and shut the program ye copied from:
on other desktops it's gone to the bottom, here slynxclip hangs on to it, texts, pictures and
files alike. Passwords never stay: what a password manager marks as one goes with its program.
Nobody's leavin' yer secrets lyin' about on deck.

If ye want, it remembers the last copied texts, in memory only, never on disk: switch it on in
[slynxsys → The crew → slynxclip](page:desktop/programs/slynxclip). slynxcontrol then shows them,
a click copies one again.

## slynx-keyring: yer programs' secrets

Works in the background, without a window: where Chromium, Signal and other programs keep their
passwords and keys (the Secret Service). It starts when ye log in and is opened by yer login
password, so it never pesters ye. Only if it didn't get the password at login does a small window
ask for it, once.

What it keeps, and yer password store: [slynxsys → Security → Passwords & keyring](page:security/keyring).

## slynxlock: the locked screen

Lock screen in the menu. Yer password opens it again. Anyone else can go hang.

## slynxnote: notifications

Shows what programs announce, top right. Ye don't start it: the session does. One less thing for
ye to bugger up.

*Yo ho, yo ho, and a bottle of rum: the docs are done, now get back to work, ye scum!*
