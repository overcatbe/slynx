# Golems

The golems that come bound to slynx. None of them carries a spellbook of settings: their
settings dwell in slynxsys.

## slynxsys: one grimoire for every setting

The whole realm in one window: how slynx appears, its golems, the Realm's Heart (keyboard,
sound, the far-off, mana, iron & crystal, omens, what awakens), the Oracles upon it, how well it
is warded and what its tower serves. None of slynx's golems keeps a grimoire of its own: thou
settest things here, once.

The Seek at the top left finds every page by what is written upon it. A page with something to
inscribe has **So be it** and **Turn back time** at the bottom.

`slynxsys --page system/sound` opens straight at a page; `slynxsys --list` reveals every page's name.

## slynxnav: the menu

A right click upon the empty Desk opens it, at the mouse: slynxsys at the top, thy golems in thy
kinds, Open the Crucible here, Conjure a shelf… / Conjure a scroll… / Conjure a summoning sigil…,
**Lock the screen**, **Log out**, **Be reborn** and **Shut down** (the last three ask first, for no
sorcerer wishes to vanish by accident).

What it shows and in what order is set in [slynxsys → Golems → slynxnav](page:desktop/slynxnav):
tick or drag golems into Thy menu, order it by dragging, right click there for kinds. Reveal all,
in the menu, shows every golem for a moment.

## slynxcontrol: everything upon the Super key

Tap Super (the Windows key), or the round handle in touch mode, and it takes the whole screen
over a darkened Desk: thy machine's name, beneath it thy bound golems (large enough for fingers),
**All golems** (every golem, A to Z, page by page) and **The grimoire**; beneath them every open
window as a living picture, whichever workspace it dwells on (a small W2 says where, when thou
hast more than one; minimised windows wait here too). On the right the date and time, battery,
volume, the far-off, the tray and the last three tidings. Super again, Esc, a tap on empty space
or choosing something sends it away.

Which golems are bound to it: [slynxsys → Golems → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: a bar, shouldst thou want one

slynx needs no panel, but if thou wouldst have one: [slynxsys → Golems → slynxbar](page:desktop/programs/slynxbar) awakens it.
At the bottom, left to right: the menu, thy bound golems and the open windows of this workspace
(a click brings one to the front, a click on the one in front makes it small, × closes it). On
the right: the tray, the workspaces' numbers (when there is more than one: a click or the wheel
changes), the far-off, the sound, the memory crystal and the date and time.

- Far-off: cable or Wi-Fi with its strength, a small lock while a VPN is raised. A click opens
  [Far-off](page:system/network), a right click lists thy VPNs to raise or lower.
- Sound: a click opens a small window with a volume slider, Silence and the way to [Sound](page:system/sound);
  the wheel makes it louder or quieter, a middle click silences it.
- Memory crystal: shown while slynxclip runs; a click shows what thou copiedst before (when its
  Chronicle is on).

It can hide until the mouse touches the bottom edge. What it shows, and the clock (time, date and
time, with seconds): its own page. It reads nothing over and over like an anxious apprentice: the
far-off, the sound and the memory crystal tell it when they change.

## slynx-wm: the windows

Draws the windows' frames and title bars and sets them upon the screen without tearing. Drag a
title bar to move a window. A right click upon the Desk opens the menu, a tap on Super summons
slynxcontrol.

Workspaces: one to begin with, up to eight ([slynxsys → Appearance → Workspaces](page:desktop/appearance/Workspaces)).
Ctrl+Alt+← and → or Ctrl+Alt+1 … 8 change between them; with Shift the window thou art in comes
along.

Tiling: a workspace may bear a pattern, upon the same page: halves, top and bottom, thirds or 2×2.
Draw the lines in the scrying glass till it pleaseth thee, bind a program to each zone (a terminal
also to a folder), Apply. At thy coming they are summoned to their zones; any other taketh an empty
zone, else a tab where thou workest. Nought floateth upon a patterned workspace: bear a window (or a
tab) to another zone, it gloweth, release it. Several in one zone: tabs, Super+PgUp / PgDn. Remove template unmakes it wholly: the workspace's windows close, its pattern
is forgotten.

## slynxterm: the Crucible

One window, one shell, no tabs. Colours, font and what the right click doth are set in
[slynxsys → Golems → slynxterm](page:desktop/terminal). It understands everything a modern
terminal golem needs (vim, mc, htop and their kin, colours, the mouse), keeps 5000 lines to scroll
back through, and copies and pastes like other X golems: choose with the mouse, paste with the
middle button, or use Ctrl+Shift+C and Ctrl+Shift+V.

`slynxterm -d folder` begins in that shelf, `slynxterm -e command` casts a command within it.

## millerSX: the keeper of shelves

Thy scrolls in Miller columns: every shelf from `/` down to where thou standest sits in its own
column, and what thou choosest is shown on the right: a painting fitted to the pane, page 1 of a
PDF, a frame of a moving picture, a music scroll's cover, the opening of a text scroll, what lies
bound in a spellbook (archive), and its secrets (size, date, permissions, owner). A shelf shows its
paintings as a gallery.

Along the top: Up, Home, `/` (The Realm: thy disks, USB sticks and shares, with mount and safe
remove), the sacred texts (bookmarks), the location (write a path, Enter goes there), Seek and the
menu (A new window, the grimoire, Seek, Open as the High Sorcerer…, Hidden scrolls).

- The sacred texts are the same bookmarks millerX, Thunar and the file dialogs show. The menu
  adds the shelf thou art in (Ctrl+D) or strikes it out, and opens The Void.
- The Void opens in a window of its own (close it and thou art where thou wast), with everything
  banished from every disk, by name, banished when, original place or size: **Summon back** (Enter)
  returns it whence it came, **Destroy forever…** (Delete) and **Empty the Void** ask first.
- Drag a column's right edge to make it wider or narrower; a double click on the edge restores it.

- Arrows wander through the columns, Enter opens (a scroll with its golem), typing leaps to a name.
- Nothing is cast without asking: a golem declares itself one (whatever its name), a summoning
  sigil shows the command it would cast, a script asks whether to cast it or read it.
- Copy and paste work with other file keepers too (Thunar, millerX, file dialogs). A chosen shelf
  receives what thou pastest. Drag and drop too: Ctrl copies, Shift moves, both link, Alt or
  dragging with the right button asks.
- Delete will Banish to the Void (the same Void other file keepers use), Shift+Delete destroys
  forever after asking. When something already stands there, thou choosest: **Pass it by**,
  **Keep both, as twins**, **Overwrite** or **Merge**. Copying and moving toil in the background.
- The right-click menu: **Open with** (thy golems for it, **Another hand…**, **Reveal its true
  nature**), **Make it the default**, spellbooks (**Unbind here**, **Unbind onto a shelf…**,
  **Bind into a spellbook…**), **Compare** two, **Read the runes…** (checksums), **Copy the path**,
  **Open the Crucible here**, **Secrets** (Alt+Enter, permissions too) and
  **Open as the High Sorcerer…**.
- Columns follow changes upon the disk by themselves.
- Seek (Ctrl+F) finds names holding what thou writest, in the shelf thou art in and every shelf
  beneath it. Choose a find to see it on the right, Enter opens it in the columns, Escape goes back.
- More columns than fit: the older ones drift off to the left. The bar beneath the columns,
  Shift+wheel or tilting the wheel scroll them smoothly; choosing something shows the newest again.
- As the High Sorcerer (Open as the High Sorcerer…) no paintings, moving pictures, PDFs or
  spellbooks are read for the preview: only their secrets. Even the mightiest must not open
  strange scrolls carelessly.

Its grimoire: [slynxsys → Golems → millerSX](page:desktop/programs/millersx) (also Ctrl+,).
`millersx folder` opens there.

## slynxedit: the quill

For code and text. On the left: the shelf thou workest in, which thou choosest in the field above
it (it is remembered). Scrolls open as tabs; a • on a tab means it is not inscribed. **Inscribe**,
**Read anew** and **Close** stand at the right of the tabs.

- Colours by tongue: C, shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON and config
  scrolls. The colours come from thy theme.
- A scroll another golem changes upon the disk (an Oracle, a script, git) is read anew by itself.
  If thou changedst it too and hast not inscribed it, slynxedit does not overwrite thy work: it
  tells thee, and **Read anew** takes the disk's version.
- It never closes an uninscribed scroll without asking.

`slynxedit folder` opens that shelf, `slynxedit file …` opens scrolls.

## slynxview: paintings

Opens a painting fitted to the window, never larger than it truly is: JPEG, PNG, WebP, SVG, and
with ffmpeg also AVIF, HEIC, TIFF and GIF.

- ← and → (Space, Backspace) go to the next and the one before in the same shelf.
- The wheel or + and − zoom around the mouse, 1 shows it as large as it is, 0 fits it again;
  drag to move a large one about.
- F full screen, R and L turn it, a right click has **Open with**, **Reveal in millerSX** and the rest.

`slynxview picture` or `slynxview folder` opens there.

## slynxshot: portraits of the screen

The snip key (Super+Shift+S, on many laptops Fn+F6) and the Print key capture a portrait at once:
a region, a window or the whole screen, as set in [slynxsys → Golems → slynxshot](page:desktop/programs/slynxshot).
For a region time itself stands still upon the screen: drag a frame, click a window for just it,
Enter for all of it, Esc for nothing.

Then a small window: **Inscribe** (into thy Pictures shelf), **Copy**, or **Open with** another
golem. In slynxsys it can be left out: then the portrait is inscribed and copied straight away.

## slynxtraffic: who speaks to whom

Every outgoing bond, by golem: which golem reached out, to which name and address.

- **Live**: the newest bonds first.
- **By program**: every golem, how often, to how many places; choose one to see where.
- **Never**: places no one on this machine may reach. The **Never** button on a bond adds it; a
  name like `*.example.com` covers everything beneath it. **Allow again** lifts the ban.

It needs slynx's watcher running (**Awaken**, with the administrator's password: the High
Sorcerer must give consent). The watcher only writes down and lets everything pass, save thy Never
list.

## slynxclip: what thou copiedst stays

Toils in the background, without a window. Copy something and close the golem thou copiedst
from: in other realms it vanishes, here slynxclip keeps it in the memory crystal, texts, paintings
and scrolls alike. Passwords never stay: what a password keeper marks as one departs with its
golem.

If thou wishest, it remembers the last copied texts, in memory only, never upon disk: awaken
this in [slynxsys → Golems → slynxclip](page:desktop/programs/slynxclip). slynxcontrol then shows
them, a click copies one again.

## slynx-keyring: thy golems' secrets

Toils in the background, without a window: where Chromium, Signal and other golems keep their
passwords and keys (the Secret Service). It wakes when thou loggest in and is unsealed by thy
login password, so it never asks. Only if it did not receive the password at login does a small
window ask for it, once.

What it keeps, and thy password store: [slynxsys → Wards → Passwords & keyring](page:security/keyring).

## slynxlock: the sealed screen

**Lock the screen** in the menu. Thy password unseals it again, and none other.

## slynxnote: tidings

Shows what golems proclaim, at the top right. Thou summonest it not: the session does.
