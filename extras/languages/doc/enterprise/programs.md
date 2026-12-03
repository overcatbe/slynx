# Crew roster: the programs

The crew that ships with slynx. None of them has a settings menu: their standing orders are
given in slynxsys.

## slynxsys: one station for every setting

The whole ship on one station: how slynx looks, her crew, Engineering (keyboard, audio, subspace
comms, power, hardware, sensors, the launch sequence), the ship's computer, Tactical and what the
starbase serves. None of slynx's programs has a settings menu of its own: you give your orders
here, once.

The scan at the top left finds every page by what is on it. A page with something to save has
**Make it so** and **Belay that** at the bottom.

`slynxsys --page system/sound` opens straight at a page; `slynxsys --list` shows every page's name.

## slynxnav: the ops panel (the menu)

A right click on the empty bridge opens it, at the mouse: slynxsys at the top, your programs in
your categories, **Open console here**, **Create bay…** / **Create record…**,
**Lock out the bridge**, **Leave the bridge**, **Cold restart** and **Power down** (the last three ask for confirmation
first; no one powers down the warp core by accident on this ship).

What it shows and in which order is set in [slynxsys → Crew roster → slynxnav](page:desktop/slynxnav): tick or drag programs
into your ops panel, sort it by dragging, right click there for categories. **Show all**, in the
panel, shows every program for a moment.

## slynxcontrol: everything on the Super key

Tap Super (the Windows key), or the round handle in touch mode, and it takes the whole
viewscreen over a dimmed bridge: your ship's name (the computer's name), under it your crew on
station (pinned programs, big enough for fingers), **Full complement** (every program, A to Z,
page by page) and **Standing orders** (settings); under them every open viewport as a live
picture, whichever deck it is on (a small W2 says where, when you have more than one; viewports
on standby wait here too). On the right the stardate and time, power cells, volume, subspace
comms, the auxiliary panel (tray) and the last three hails. Super again, Esc, a tap on empty space
or choosing something dismisses it.

Who is on station there: [slynxsys → Crew roster → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: a status display, if you want one

slynx doesn't need a panel, but if you'd like one: [slynxsys → Crew roster → slynxbar](page:desktop/programs/slynxbar) switches it on.
Along the bottom, port to starboard (left to right): the ops panel, your crew on station and the
open viewports of this deck (a click brings one to the front, a click on the one in front sends it
to standby, × closes it). To starboard (the right): the auxiliary panel (tray), the decks' numbers
(when there is more than one: a click or the wheel changes deck), subspace comms, audio, the
pattern buffer (clipboard) and the stardate and time.

- Subspace comms: cable or Wi-Fi with its signal strength, a small lock while a secure channel (a
  VPN) is up. A click opens [Subspace comms](page:system/network), a right click lists your VPNs
  to switch on or off.
- Audio: a click opens a small window with a volume slider, **Silence on the bridge** (mute) and
  the way to [Audio](page:system/sound); the wheel makes it louder or quieter, a middle click mutes.
- Pattern buffer: shown while slynxclip runs; a click shows what you copied before (when its
  history is on).

It can cloak until the mouse touches the bottom edge. What it shows, and the chronometer (time,
date and time, with seconds): its own page. It doesn't poll anything over and over: subspace
comms, audio and the pattern buffer report to it when they change.

## slynx-wm: the viewports (windows)

Draws the viewports' frames and title bars and puts them on screen without tearing. Drag a
title bar to move a viewport. A right click on the bridge opens the ops panel, a tap on Super
opens slynxcontrol.

Decks (workspaces): one to start with, up to eight ([slynxsys → Holodeck → Workspaces](page:desktop/appearance/Workspaces)). Ctrl+Alt+← and → or
Ctrl+Alt+1 … 8 take the turbolift between them; with Shift the viewport you're in rides along.

Tiling: a deck can carry a configuration, same console: halves, top and bottom, thirds or 2×2. Drag
the bulkheads in the schematic until it's right, assign a program to each section (a terminal also
gets a folder), Apply. At duty shift start they report to their sections; anything else takes an
empty section, or docks as a tab where you're on duty. Nothing drifts on a configured deck: tow a
viewport (or a tab) to another section, it lights up, release. Several in one section: tabs,
Super+PgUp / PgDn. Remove template is a full decommission: the deck's viewports close and its
configuration is purged.

## slynxterm: the bridge console (terminal)

One viewport, one shell, no tabs. Colours, font and what the right click does are set in
[slynxsys → Crew roster → slynxterm](page:desktop/terminal). It understands everything a modern terminal program needs
(vim, mc, htop and the like, colours, the mouse), keeps 5000 lines of log to scroll back, and
copies and pastes like other X programs: select with the mouse, beam in with the middle button,
or use Ctrl+Shift+C and Ctrl+Shift+V.

`slynxterm -d folder` starts in that folder, `slynxterm -e command` runs a command in it.

## millerSX: the cargo manifest (file manager)

Your records in Miller columns: every bay (folder) from `/` down to where you are sits in its own
column, and what you pick is on screen to the right: a picture fitted to the pane, page 1 of a
PDF, a frame of a video, a music file's cover, the start of a text file, what's in an archive, and
the specifications (size, date, permissions, owner). A bay shows its pictures as a gallery.

Along the top: **Up one deck**, **Home port**, `/` (**Main computer**: your disks, USB sticks and shares,
with **Dock** (mount) and **Undock safely** (safe remove)), **Charted coordinates** (bookmarks),
the location (enter a path, Enter sets course), **Scan** and the panel (**New viewport**, standing
orders, scan, **Open this bay with Captain's authority (root)…**, **Cloaked records**).

- Charted coordinates are the same bookmarks millerX, Thunar and the file dialogs show. The panel
  charts the bay you're in (Ctrl+D) or removes it, and opens the **Recycler** (the trash).
- The Recycler opens in a viewport of its own (close it and you are where you were), with
  everything in the trash from every disk, by name, deleted, original place or size:
  **Rematerialise** (put back, Enter) returns it where it was, **Vent into space…** (delete for good,
  Delete) and **Purge the recycler** (empty trash) ask for confirmation first.
- Drag a column's right edge to make it wider or narrower; a double click on the edge puts it back.

- Arrows move through the columns, Enter opens (a record with its program), typing locks on to a
  name.
- Nothing runs without the Captain's say-so: a program says it is one (whatever its name), a
  launcher shows the command it would run, a script asks whether to run it or read it.
- Replicate and beam in (copy and paste) work with other file managers too (Thunar, millerX, file
  dialogs). A chosen bay receives what you beam in. Drag and drop too: Ctrl copies, Shift moves,
  both link, Alt or dragging with the right button asks.
- Delete puts things in the Recycler (the same trash other file managers use), Shift+Delete vents
  them into space after asking: there is no tractor beam to bring them back. When something is
  already there, you choose: **Bypass**, **Keep both**, **Replace** or **Merge**. Copying and moving
  run in the background, like a good away team.
- The right-click panel: **Route to** (open with: your programs for it, **Other station…**, **Scan
  contents** (check file type)), **Make standard** (set default), cargo (**Unpack here**, **Unpack
  to…**, **Pack for transport…**), **Compare readings** (two records), **Integrity check…**
  (checksums), **Copy coordinates** (copy path), **Open console here**, **Specifications**
  (properties, Alt+Enter, permissions too) and **Open with Captain's authority (root)…**.
- Columns follow changes on the disk by themselves. The sensors never sleep.
- Scan (Ctrl+F) finds names containing what you type, in the bay you're in and every deck below
  it. Pick a contact to see it on the right, Enter opens it in the columns, Escape goes back.
- More columns than fit: the older ones move off to port (left). The bar under the columns,
  Shift+wheel or tilting the wheel scroll them smoothly; picking something brings the newest back.
- With Captain's authority (as root) no pictures, videos, PDFs or archives are read for the
  preview: only their specifications. The Captain does not open unknown cargo.

Its standing orders: [slynxsys → Crew roster → millerSX](page:desktop/programs/millersx) (also Ctrl+,).
`millersx folder` opens there.

## slynxedit: the editor

For code and text. On the left: the bay you work in, which you choose in the field above it
(it's remembered). Records open as tabs; a • on a tab means it isn't logged (saved). **Log it**,
**Re-scan** and **Dismissed** (close) are to the right of the tabs.

- Colours by language: C, shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON and
  config files. The colours come from your holo-program.
- A record another program changes on the disk (an AI, a script, git) is re-scanned by itself. If
  you changed it too and haven't logged it, slynxedit doesn't overwrite your work: it hails you,
  and **Re-scan** takes the disk's version.
- It never closes an unlogged record without asking.

`slynxedit folder` opens that folder, `slynxedit file …` opens files.

## slynxview: holo-images (pictures)

Puts a picture on screen fitted to the viewport, never bigger than it is: JPEG, PNG, WebP, SVG,
and with ffmpeg also AVIF, HEIC, TIFF and GIF.

- ← and → (Space, Backspace) go to the next and the one before in the same bay.
- The wheel or + and − magnify around the mouse, 1 shows it as big as it is, 0 fits it again;
  drag to move a big one around. "Enhance." It actually does.
- F full screen, R and L come about (turn it), a right click has **Route to**, **Show in
  millerSX** and the rest.

`slynxview picture` or `slynxview folder` opens there.

## slynxshot: the visual log (screenshots)

The snip key (Super+Shift+S, on many laptops Fn+F6) and the Print key record the viewscreen at
once: a region, a viewport or the whole screen, as set in [slynxsys → Crew roster → slynxshot](page:desktop/programs/slynxshot). For a region time
stands still, as if in a temporal anomaly: drag a frame, click a viewport for just it, Enter for
all of it, Esc for nothing.

Then a small window: **Log it** (to your Pictures folder), **Replicate** (copy), or **Route to**
another program. In slynxsys it can be left out: then it's logged and replicated straight away.

## slynxtraffic: who hails where

Every outgoing transmission, by program: which program connected, to which name and address.

- **Live feed**: the newest connections first.
- **By station**: every program, how often, to how many places; choose one to see where.
- **Never** (the Neutral Zone): places nobody on this ship may reach. **Never** on a connection
  adds it; a name like `*.example.com` covers everything below it. **Lift the blockade** takes it off.

It needs slynx's watcher running (**Engage**, with the administrator's password). The watcher only
logs and lets everything through, except your Neutral Zone.

## slynxclip: the pattern buffer (what you copied stays)

Works in the background, without a viewport. Copy something and close the program you copied
from: on other ships it's lost in the transporter, here slynxclip keeps the pattern: texts,
pictures and files alike. Passwords never stay: what a password manager marks as one leaves with
its program.

If you want, it remembers the last copied texts, in memory only, never on disk: switch it on in
[slynxsys → Crew roster → slynxclip](page:desktop/programs/slynxclip). slynxcontrol then shows
them, a click replicates one again.

## slynx-keyring: the vault for your programs' secrets

Works in the background, without a viewport: where Chromium, Signal and other programs keep their
passwords and keys (the Secret Service). It starts when you come aboard (log in) and is opened by
your login password, so it never asks. Only if it didn't get the password at login does a small
window ask for it, once: that is your login password, and that window is the only place it goes.

What it keeps, and your password store: [slynxsys → Security → Command codes & vault](page:security/keyring).

## slynxlock: the locked bridge

**Lock out the bridge** in the ops panel. Your password opens it again. Nobody takes the
conn while you are away.

## slynxnote: incoming hails (notifications)

Shows what programs announce, top right. You don't start it: the session does. On screen.
