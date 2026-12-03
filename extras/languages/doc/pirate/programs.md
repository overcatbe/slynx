# Programs (the crew)

The crew that sails with slynx. Not one of 'em has a settin's menu: their settin's be in
slynxsys.

## slynxsys: one hold for every settin'

The whole ship in one window: how slynx looks, her programs, the ship (keyboard, sound,
network, powder, timbers, barometers, what starts), the AI aboard, how safe she be and what she
serves. None o' slynx's programs has a settin's menu of its own: ye set things here, once.

The search at the top left finds every page by what be on it. A page with somethin' to stow has
Make it so and Turn back at the bottom.

`slynxsys --page system/sound` opens straight at a page; `slynxsys --list` shows every page's name.

## slynxnav: the menu

A right click on the empty deck opens her, right at the mouse: slynxsys at the top, yer programs
in yer categories, a terminal here, Build a chest… / Write a scroll…, Lock
screen, Log out, Set sail again and Shut down (the last three ask first, so no one abandons ship by
accident).

What she shows and in which order be set in [slynxsys → Programs → slynxnav](page:desktop/slynxnav): tick or drag programs
into yer menu, sort it by draggin', right click there for categories. Show the lot, in the menu,
shows every program for a moment.

## slynxcontrol: everythin' on the Super key

Tap Super (the Windows key), or the round handle in touch mode, and she takes the whole screen
over a darkened deck: yer ship's name, under it yer programs nailed to the mast (big enough for
fingers, and hooks), **All hands** (every program, A to Z, page by page) and **Settin's**; under
them every open window as a live picture, whichever deck it be on (a small W2 says where, when ye
have more than one; minimised windows wait here too). On the right the date and time, powder keg,
volume, network, the tray and the last three messages. Super again, Esc, a tap on empty water or
choosin' somethin' sends her below.

Which programs be nailed to her: [slynxsys → Programs → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: a bar, if ye want one

slynx don't need a panel, but if ye'd like one: [slynxsys → Programs → slynxbar](page:desktop/programs/slynxbar) switches it on.
Along the bottom, port to starboard (left to right): the menu, yer nailed programs and the open
windows o' this deck (a click brings one to the front, a click on the one in front minimises it,
× closes it). On the right: the tray, the decks' numbers (when there be more than one: a click or
the wheel changes), the network, the sound, the clipboard and the ship's bell (date and time).

- Network: cable or Wi-Fi with its strength, a small lock while a VPN be up. A click opens
  [Network](page:system/network), a right click lists yer VPNs to switch on or off.
- Sound: a click opens a small window with a volume slider, Hush the cannons (mute) and the way to
  [Sound](page:system/sound); the wheel makes it louder or quieter, a middle click hushes it.
- Clipboard: shown while slynxclip runs; a click shows what ye copied before (when its history be on).

It can hide below the waterline until the mouse touches the bottom edge. What it shows, and the
ship's bell (time, date and time, with seconds): its own page. It reads nothin' over and over like
a nervous lookout: the network, the sound and the clipboard tell it when they change.

## slynx-wm: the windows

Draws the windows' frames and title bars and puts 'em on the screen without tearin', smooth as
a calm sea. Drag a title bar to move a window. A right click on the deck opens the menu, a tap on
Super opens slynxcontrol.

Decks (workspaces): one to start with, up to eight ([slynxsys → The ship's paint → Workspaces](page:desktop/appearance/Workspaces)).
Ctrl+Alt+← and → or Ctrl+Alt+1 … 8 change between 'em; with Shift the window ye're in comes along
for the voyage.

Tiling: a deck can have a chart, on the same page: halves, top and bottom, thirds or 2×2. Haul the
lines in the picture till she sits right, give every zone its hand (a terminal gets a folder too),
Apply. At sign-on the crew musters in their zones; anyone else comin' aboard takes an empty berth,
else bunks as a tab where ye stand. Nothin' drifts loose on a charted deck: haul a window (or a tab)
to another zone, she lights up, let go. Several in one zone: tabs, Super+PgUp / PgDn. Remove template scuttles it all: the deck's windows close and
its chart is forgotten.

## slynxterm: the terminal

One window, one shell, no tabs. Colours, letterin' and what the right click does be set in
[slynxsys → Programs → slynxterm](page:desktop/terminal). She understands everythin' a modern terminal program needs
(vim, mc, htop and the like, colours, the mouse), keeps 5000 lines to scroll back through, and
copies and pastes like other X programs: select with the mouse, paste with the middle button, or
use Ctrl+Shift+C and Ctrl+Shift+V.

`slynxterm -d folder` starts in that folder, `slynxterm -e command` runs a command in it.

## millerSX: the file manager

Yer files in Miller columns: every chest from `/` down to where ye stand sits in its own column,
and what ye pick be shown on the right: a paintin' fitted to the pane, page 1 of a PDF, a frame
of a video, a music file's cover, the start of a text file, what be in an archive, and the details
(weight, date, permissions, owner). A chest shows its paintin's as a gallery.

Along the top: Up, Home port, `/` (The whole ship: yer disks, USB sticks and shares, with Lash on
(mount) and Cast off safely), the treasure map (bookmarks), the location (type a path, Enter
sails there), Search the seas and the menu (New ship, Ship's articles…, Search the seas here…, Open as
cap'n…, Buried treasure).

- The treasure map be the same one millerX, Thunar and the file dialogs show. The menu marks the
  chest ye're in on it (Ctrl+D) or strikes it off, and opens Davy Jones' Locker.
- Davy Jones' Locker opens in a window of its own (close it and ye're back where ye were), with
  everythin' in the Locker from every disk, by name, when it was Sunk, Where she came from or
  Weight: Haul it back (Enter) returns it where it was, Send to the bottom… (Delete) and Empty the
  Locker ask first.
- Drag a column's right edge to make it wider or narrower; a double click on the edge puts it back.

- Arrows move through the columns, Enter opens (a file with its program), typin' jumps to a name.
- Nothin' runs without askin', no matter how innocent it looks: a program says it be one
  (whatever its name), a launcher shows the order it would give, a script asks whether to run it
  or read it.
- Copy and paste work with other file managers too (Thunar, millerX, file dialogs). A picked
  chest receives what ye paste. Drag and drop too: Ctrl copies, Shift moves, both link, Alt or
  draggin' with the right button asks.
- Delete sends things to Davy Jones' Locker (the same Locker other file managers use),
  Shift+Delete sends 'em to the bottom for good after askin'. When somethin' be already there, ye
  choose: Leave it be, Keep the both of 'em, Swap it out or Lash together. Copyin' and movin' run
  below decks, in the background.
- The right-click menu: Open with (yer programs for it, Another hand…, What be in this barrel,
  truly?), Always use this hand, archives (Crack it open here, Crack it open into…, Stow in a
  chest…), Compare, Checksums…, Copy the map, Open a terminal here, Ship's log (Alt+Enter,
  permissions too) and Open as cap'n….
- Columns follow changes on the disk by themselves.
- Search the seas (Ctrl+F) finds names containin' what ye type, in the chest ye're in and every
  chest below it. Pick a find to see it on the right, Enter opens it in the columns, Escape goes back.
- More columns than fit: the older ones drift off to port (the left). The bar under the columns,
  Shift+wheel or tiltin' the wheel scroll 'em smoothly; pickin' somethin' shows the newest again.
- As the cap'n (Open as cap'n…) no paintin's, videos, PDFs or archives be read for the preview:
  only their details. The cap'n's eyes stay on the charts, safe from booby-trapped barrels.

Its settin's: [slynxsys → Programs → millerSX](page:desktop/programs/millersx) (also Ctrl+,).
`millersx folder` opens there.

## slynxedit: the editor

For code and text, the ship's scribe. On the left: the folder ye work in, which ye choose in the
field above it (it be remembered). Files open as tabs; a • on a tab means it ain't stowed. Stow it,
Haul in fresh and Batten down be at the right o' the tabs.

- Colours by language: C, shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON and
  config files. The colours come from yer paint job.
- A file another program changes on the disk (an AI, a script, git) be hauled in fresh by itself.
  If ye changed it too and haven't stowed it, slynxedit won't scuttle yer work: it tells ye, and
  Haul in fresh takes the disk's version.
- It never closes an unstowed file without askin'.

`slynxedit folder` opens that folder, `slynxedit file …` opens files.

## slynxview: paintin's

Opens a paintin' fitted to the window, never bigger than she truly is: JPEG, PNG, WebP, SVG, and
with ffmpeg also AVIF, HEIC, TIFF and GIF.

- ← and → (Space, Backspace) go to the next and the one before in the same folder.
- The wheel or + and − zoom around the mouse, like a spyglass; 1 shows it as big as it be, 0 fits
  it again; drag to move a big one around.
- F full screen, R and L turn it, a right click has Open with, Show in millerSX and the rest.

`slynxview picture` or `slynxview folder` opens there.

## slynxshot: paintin's o' the screen

The snip key (Super+Shift+S, on many laptops Fn+F6) and the Print key take a paintin' at once: a
region, a window or the whole screen, as set in [slynxsys → Programs → slynxshot](page:desktop/programs/slynxshot).
For a region the screen stands still as a becalmed sea: drag a frame, click a window for just
that one, Enter for all of it, Esc for nothin'.

Then a small window: Stow it (to yer Pictures folder), Copy, or Open with another program. In
slynxsys it can be left out: then it be stowed and copied straight away.

## slynxtraffic: who talks to where

Every outgoin' connection, by program: which program hailed, to which name and address. A
lookout for message bottles leavin' the ship.

- **Live**: the newest connections first.
- **By program**: every program, how often, to how many places; choose one to see where.
- **Never**: waters nobody on this ship may sail to. **Never** on a connection adds it; a name
  like `*.example.com` covers everythin' below it. **Allow aboard again** takes it off.

It needs slynx's watcher runnin' (Set sail, with the cap'n's password, the administrator's). The
watcher only writes in the log and lets everythin' through, except yer Never list.

## slynxclip: what ye copied stays

Works below decks, without a window. Copy somethin' and close the program ye copied from: on
other ships it's lost at sea, here slynxclip keeps it, texts, paintin's and files alike.
Passwords never stay: what a password manager marks as one goes overboard with its program.

If ye want, it remembers the last copied texts, in memory only, never on disk: switch it on in
[slynxsys → Programs → slynxclip](page:desktop/programs/slynxclip). slynxcontrol then shows 'em,
a click copies one again.

## slynx-keyring: yer programs' secrets

Works below decks, without a window: the locked chest where Chromium, Signal and other programs
keep their passwords and keys (the Secret Service). It starts when ye log in and be opened by
yer login password, so it never asks. Only if it didn't get the password at login does a small
window ask for it, once.

What it keeps, and yer password store: [slynxsys → Security → Passwords & keyring](page:security/keyring).

## slynxlock: the locked screen

Lock screen in the menu. Yer password opens it again. No password, no boardin'.

## slynxnote: notifications

Shows what programs announce, top right, like a crier on the quarterdeck. Ye don't start it:
the session does.

*What shall we do with a busy sailor? Give him slynx and a clean deck early in the mornin'!*
