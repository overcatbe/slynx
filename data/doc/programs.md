# Programs

The programs that come with slynx. None of them has a settings menu: their settings are in
slynxsys.

## slynxsys: one place for every setting

The whole machine in one window: how slynx looks, its programs, the system (keyboard, sound,
network, power, hardware, sensors, what starts), the AI on it, how safe it is and what it serves.
None of slynx's programs has a settings menu of its own: you set things here, once.

The search at the top left finds every page by what is on it. A page with something to save has
Apply and Revert at the bottom.

`slynxsys --page system/sound` opens straight at a page; `slynxsys --list` shows every page's name.

## slynxnav: the menu

The classic Blackbox/Fluxbox menu, but you can finally edit it with a UI.

A right click on the empty desktop opens it, at the mouse: slynxsys at the top, your programs in
your categories (slynx's own programs together under slynx, first), then two flyouts: Tools (Run, a
terminal here, Create folder / file) and Session (Lock, Suspend, Hibernate (only when the machine can:
swap and resume set up), Log out, Restart and Shut down; the last three ask first). Show all and Nav
settings… are at the very bottom.

What it shows and in which order is set in [slynxsys → Programs → slynxnav](page:desktop/slynxnav): tick or drag programs
into your menu, sort it by dragging, right click there for categories. Show all, in the menu,
shows every program for a moment. Icons in the menu (off as it comes): each program with its icon,
each category with slynx's own. Under a line there: Tools and Session. Drag a row out of one and it
stands on its own in the menu, above them; drag it back in and it's in the flyout again. They can't
be removed.

A menu longer than three quarters of the screen scrolls: the wheel, the mouse resting on the arrow
at its top or bottom, or the keys (↑ ↓, Home, End, Page Up, Page Down). The same in every slynx menu.

## slynxcontrol: everything on the Super key

Tap Super (the Windows key; a keyboard without one: give it another key in [slynxsys → System → Keys](page:system/keys)),
or the round handle in touch mode, and it takes the whole screen over
a darkened desktop: your computer's name, under it your pinned programs (big enough for fingers),
**All apps** (every program, A to Z, page by page) and **Settings**; under them every open window
as a live picture, whichever workspace it is on (a small W2 says where, when you have more than
one; minimised windows wait here too; past 16 windows the last card says how many more there are:
the bar or Alt+Tab reach them). On the right the date and time, battery, volume, network,
the tray and the last three messages. Super again, Esc, a tap on empty space or choosing something
closes it.

Which programs are pinned to it: [slynxsys → Programs → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: a bar, if you want one

slynx doesn't need a panel, but bar 1 is there as it comes, hidden until the mouse reaches its edge: [slynxsys → Programs → slynxbar](page:desktop/programs/slynxbar) sets it up, adds more or switches it off.
Up to four bars, all alike: each at the edge you pick (bottom, top, left or right; left and right
stand up, icons only unless the bar is wide), as thick as you like, and with what you tick for it.
Everything is set there, nothing on the bar itself. One edge, one bar: put one where another is and they swap; the row on top says where each is (Bar 1 · Bottom, Bar 3 · off). "Windows of all workspaces" (one switch for all bars, off by default) adds the other workspaces' windows after this one's, dimmed, with W2 · before the title; a click goes there. Bar 1 as it comes, left to right: the menu, your pinned programs and the open windows of this workspace
(a click brings one to the front, a click on the one in front minimises it, × closes it, dragged along the bar it moves). On the
right: the tray, the workspaces' numbers (when there is more than one: a click or the wheel
changes), the network, the sound, the clipboard and the date and time.

- Workspaces: with "Windows on workspace hover" switched on
  (off as it comes), resting the mouse on a number shows that workspace small: each window a frame
  where it is, with its icon and title, the one in front marked. A click on a window goes to it, a
  click beside them to the workspace. Only where they are, no pictures: slynx-wm hides the windows
  of other workspaces.
- Network: cable or Wi-Fi with its strength, a small lock while a VPN is up. A click opens
  [Network](page:system/network), a right click lists your VPNs to switch on or off.
- Bluetooth (only where there is an adapter): the Bluetooth sign, faint while it's off, with a dot
  either side while something is connected; its words name what's connected and its battery. A
  click opens a small window: Bluetooth on or off, every paired device with its switch (connected
  or not), Send a file … and Bluetooth settings …. A right click has the same as one menu, with
  Search for devices … (the [Bluetooth](page:system/network/Bluetooth) tab, searching) and Remove
  from the bar. Pairing stays on that tab. New bars have it; on yours, tick "Show on the bar" there,
  or add "Bluetooth" in slynxsys → slynxbar.
- Sound: a click opens a small window with a volume slider, mute and the way to [Sound](page:system/sound);
  under them every program playing with its own volume, and the microphone: who records from it,
  and its Mute. The wheel makes it louder or quieter, a middle click mutes.
- Clipboard: shown while slynxclip runs; a click shows what you copied before (when its history is on).
- Keyboard (add it in slynxsys → slynxbar): the layout in use, by its name (my_keyboard, de). A click
  lists the active layouts from [Input](page:system/input), the one in use ticked; a click on
  another switches. It follows Win + Space and every other switch at once.
- Battery (only where there is one): how full, a bolt while it charges, a plug while it rests
  plugged in (full, or held at its charge limit), all in the danger colour when it's low; its
  words say how long (to the charge limit, or until it's empty). A click opens
  [Power](page:system/power). New bars have it; on yours, add "Battery" in slynxsys → slynxbar.
- Music: what plays, from every player that speaks MPRIS (Strawberry, VLC, Spotify, the browsers)
  and from MPD, if its address is set. A click: play, stop, next, the players; "Always prefer this
  one" keeps it on yours whenever it's open. A right click: its settings (buttons on the bar, the title's width, scrolling, MPD,
  a playlist editor).
  The player you pick or prefer is the only one it minds: while it's away the widget waits for it, and
  "The last one playing" lets it follow whatever plays again. The media keys then reach what plays.
- Clock: the time, as slynxsys → slynxbar → Widgets → Clock has it (24 or 12 hours, the date,
  seconds). A click opens the calendar beside the bar: one, two or three months under each other,
  today and the weekends in the theme's colours, the wheel or ‹ › for the months before and after,
  a click on a month's name back to today; Escape or a click outside closes it. Your own dates
  show in their list's colour (the mouse on a day: what's on it); the button under the months
  opens slynxcal's year (below). A right click on the clock opens [its settings](page:desktop/programs/slynxbar/Widgets): the
  week's first day, how many months, what the button opens (slynxcal's year, the default calendar
  program, or nothing),
  and public holidays if you want them (off unless switched on): a country and Fetch now, which
  gets last year's, this year's and next year's from Nager.Date (nagerholidays.com); only the
  country and the year are sent. They show tinted with a dot, their names under each month. The
  calendar itself never goes online.

When a bar gets full, the right side (the tray, the status, the clock) keeps its place. The pinned
programs that don't fit go behind a **»**, a click lists them (a drawer as a submenu). The windows
get narrower, down to their icon; then the programs with the most windows are grouped, one button
each (a click lists its windows, minimised ones quiet), until they fit, and ungrouped again once there is room; past that
the rest go behind their own **»**.

It can hide until the mouse touches the bottom edge. What it shows, and the clock (time, date and
time, with seconds): its own page. It reads nothing over and over: the network, the sound and the
clipboard tell it when they change.

## slynx-wm: the windows

Draws the windows' frames and title bars and puts them on the screen without tearing. Drag a
title bar to move a window. A right click on the desktop opens the menu, a tap on Super opens
slynxcontrol.

A window's menu: a right click on its title bar, on its button on a bar, or Alt+Space. Minimise,
Maximise (Restore), Fullscreen, Move and Resize (with the arrow keys, Enter: for a window you can't
grab), To workspace, Always on top (the pin), On every workspace, Add to a bar…, Change icon…, Close.

A title bar never leaves the screen at the top: a window stops there (or under a bar at the top),
also when a program places itself; at the bottom its title bar stays above a bar, at the sides a
part of it stays on the screen. Fullscreen windows aside.

Workspaces: one to start with, up to eight ([slynxsys → Appearance → Workspaces](page:desktop/appearance/Workspaces)). Ctrl+Alt+← and → or
Ctrl+Alt+1 … 8 change between them; with Shift the window you're in goes along.

Tiling: a workspace can have a template, set on the same page: halves, top and bottom, thirds or
2×2. Drag the lines in the picture until it fits, choose a program for each zone (a terminal also
gets a folder), Apply. From then on:

- at login those programs start in their zones (4 terminals waiting on workspace 2);
- a zone's program goes into its zone; anything else you open there takes an empty zone, else a
  tab in the zone you work in;
- several windows in one zone are a stack: tabs in the title bar, a click or Super+PgUp / PgDn
  switches;
- nothing floats on a workspace with a template: drag a window (or one tab of a stack) to another
  zone, it lights up, let go and it's there;
- the window menu (Alt+Space) has To workspace → Workspace 2 → Zone 1 … 4;
- Gap: room between the zones and round them (0 … 32 px); a right click there opens the menu.

Starting again means starting the program again, not its tabs, open files or ssh sessions. Remove
template is a real reset: the workspace's windows close and its setup is forgotten.

Firefox comes without a title bar: it draws its tabs up there, so it gets no slynx frame and can't
be dragged into a zone. Switch its title bar on: a right click on its tabs → Customize Toolbar… →
tick Title Bar (bottom left).

## slynxterm: the terminal

One window, one shell, no tabs. Font, colours and what the right click does are set in
[slynxsys → Programs → slynxterm](page:desktop/terminal), and where a new one starts (Start in:
home, Desktop or a folder of yours). Opened in a folder (millerSX, New window) it starts there.

Its colours are a terminal theme of their own, apart from the desktop theme (changing or importing a
desktop theme never touches them): Night, Paper, Solarized dark and light, Haze and Mist (soft, pastel), slynx,
Mars, Theme
colours (follows the desktop theme), your saved ones, or your own: turn the wheel
(a harmony, dark or light; red and green stay the desktop theme's danger and ok, they mean
something), or change any of its colours (a warning shows where one is hard to read). A preview
says hello as you go; Save as…, Import… and Export… share them as small files. "Code in these
colours too" gives slynxedit, AIcoveSX's editors and millerSX's Compare the same colours (keywords
blue, types cyan, strings green, numbers yellow, comments quiet); off, code keeps the desktop
theme's. It understands everything a modern terminal program needs
(vim, mc, htop and the like, colours, the mouse), keeps 5 000 lines to scroll back (up to 50 000,
as set in slynxsys), and copies and pastes like other X programs: select with the mouse, paste with
the middle button, or use Ctrl+Shift+C and Ctrl+Shift+V. More than a screen: drag past the top or
bottom and it scrolls on (faster the further out), or click where it starts, scroll, and Shift+click
where it ends. Ctrl+Shift+F finds text in the scrollback,
Ctrl+click opens an address (http, https, www) in your browser, and Ctrl+plus, Ctrl+minus and
Ctrl+0 make the text bigger, smaller and as it was. A link under the mouse is underlined, also one
that runs on over several lines, and the links programs give (`ls --hyperlink`, gcc, git: text
that stands for an address) show their real address beside them; Ctrl+click opens those too, but
only for a browser, mail or a file on this machine.

`slynxterm -d folder` starts in that folder, `slynxterm -e command` runs a command in it.

On the **Features** tab in slynxsys: an **own start command** instead of your shell (`bash -l`,
`tmux new -A -s main`, `ssh myserver` …; a program slynx asks for, such as ssh from slynxsys or an
update, still starts that one; if your command fails, the window stays and says how it ended), and
**suggestions as you type** (bash): the rest of a command, quiet after the cursor, from what you typed
in that window, your bash history, then slynx's own list of common commands. → takes it; it's never
run by itself. bash marks its prompt for this on its own (nothing is written into your .bashrc);
where there are no marks (another shell, a password prompt, vim, ssh, tmux) nothing is suggested.

## millerSX: the file manager

Your files in Miller columns: every folder from `/` down to where you are sits in its own column,
and what you pick is shown on the right: a picture fitted to the pane, page 1 of a PDF, a frame
of a video, a music file's cover, the start of a text file, what's in an archive, and the details
(size, date, permissions, owner); a double click on a picture opens it. A folder shows its
pictures as a gallery, or, if you like, as a list with size, type, date, permissions and owner:
the bar on top of a folder's preview switches all folders between Gallery and Details (so does
slynxsys → Programs → millerSX → Folders show); a click on a header sorts the folder. Right click →
Sort "…" gives a folder its own order. A text file's start and an archive's list can be read and
copied: drag over the lines, then Ctrl+C (or a middle click in another program); nothing can be
typed there.

Along the top: Up, Home, `/` (Computer: your disks, USB sticks and shares, with mount and safe
remove), Bookmarks, the location (type a path, Enter goes there; what's on disk shows under it as you type, Tab fills in as a shell does), Search and the menu (new window,
settings, search, open as root, hidden files).

- Bookmarks are the same ones millerX, Thunar and the file dialogs show. The menu bookmarks the
  folder you're in (Ctrl+D) or removes it, and opens the trash.
- The trash opens in a window of its own (close it and you are where you were), with everything in
  the trash from every disk, by name, deleted, original place or size: Put back (Enter) returns it
  where it was, Delete for good (Delete) and Empty trash ask first.
- The trash also has a button of its own in the toolbar: a click opens it, a right click empties it.
  Its icon is a cat, asleep while the trash is empty and being sick when it's full. slynxsys →
  Programs → millerSX → Trash takes the button or the bookmark line away, or shows a bin instead.
- Drag a column's right edge to make it wider or narrower; a double click on the edge puts it back.

- Arrows move through the columns, Enter opens (a file with its program), typing jumps to a name.
- Nothing runs without asking: a program says it is one (whatever its name), a launcher shows the
  command it would run, a script asks whether to run it or read it.
- Copy and paste work with other file managers too (Thunar, millerX, file dialogs). A picked
  folder receives what you paste; Ctrl+Shift+V (Paste as link) puts links there instead. Drag and drop too: Ctrl copies, Shift moves, both link, Alt or
  dragging with the right button asks.
- Delete puts things in the trash (the same trash other file managers use), Shift+Delete deletes
  for good after asking. When something is already there, you choose: Skip, Keep both, Replace or
  Merge. Copying and moving run in the background.
- The right-click menu: Open with (your programs for it, Other application…, Check file type),
  Set default, archives (Extract here, Extract to…, Compress…), Compare two (text files side by side
  in slynxedit, to take changes over, or in the program you choose in slynxsys → Programs →
  [Defaults](page:desktop/programs/defaults); folders in meld, kdiff3 or kompare if one is installed, else
  as a list of differences), Checksums, Copy path, Open terminal here,
  What's in here? (a folder's sizes as a cake, slynxsys → System → Disks),
  Properties (Alt+Enter, permissions too) and Open as root.
- Compress… opens a window: the name and kind (zip, tar.gz, tar.xz, tar.zst, 7z), where it is
  saved (Choose… picks another folder), how hard it packs (None, Fast, Normal, Best) and, for zip,
  a password (at least 12 characters, typed twice; AES-256 or ZipCrypto). No password: a normal zip.
- Extracting an encrypted zip asks for its password first; a wrong one asks again. Encrypted 7z or
  rar archives open in 7-Zip or another archive program (Open with…).
- Properties shows the permissions as a number (755) you can type: Enter or closing the window
  applies it, to several items at once too. The ticks follow it.
- Properties of a folder: Everything inside… sets one number for all the files in it and one for
  all the folders, as deep as it goes. Links are not followed, other disks mounted inside are left
  alone, and what couldn't be changed is listed at the end.
- Columns follow changes on the disk by themselves.
- Search (Ctrl+F) finds names containing what you type, in the folder you're in and every folder
  below it. Pick a find to see it on the right, Enter opens it in the columns, Escape goes back.
- More columns than fit: the older ones move off to the left. The bar under the columns,
  Shift+wheel or tilting the wheel scroll them smoothly; picking something shows the newest again.
- As root (Open as root) no pictures, videos, PDFs or archives are read for the preview: only
  their details.

Its settings: [slynxsys → Programs → millerSX](page:desktop/programs/millersx) (also Ctrl+,).
`millersx folder` opens there.

## slynxedit: the editor

For code and text. On the left: the folder you work in, which you choose in the field above it
(it's remembered). Files open as tabs; a • on a tab means it isn't saved. Reload, at the right
of the tabs, is there for a file changed on the disk while yours isn't saved. The edge between the folder and the files is a grip: drag it to make the folder wider or
narrower; dragged nearly shut, the folder hides. A double click on it, or Ctrl+B, hides or shows it.

On top: **File** (New, Open a folder or a file, Reopen last time, Recent files, Save, Save as, Close) and **Text**
(comment on or off, count lines and words, column view, and the file's Colours, Encoding and Line
endings). A file keeps how it was: UTF-8 or Latin-1, Linux (LF) or Windows (CRLF) line endings;
Text → Encoding or Line endings (or a right click on its tab) changes it for the next Save.
The line at the bottom counts the words, the selection's while there is one: 2 seconds after you
stop typing, at once for a selection or another file. In column view it splits too: each file's
line under it.

One window: a file opened while slynxedit is open goes in there as a tab. A tab's right click puts
it in its **own window** or into **column view**; or drag it: along the tabs to another place, onto
the editor's left or right half (column view), onto another slynxedit window, or onto the
desktop (a window of its own). What isn't saved goes along. File → New window opens a second one.
In column view, each column has its own tabs; a tab dragged into the other row goes into that
column. **Compare** (at the right of the tabs, only then) marks the lines that differ: in the file
you're in as new, in the other one (what it's compared against) as old, as they are in the editor,
saved or not; the line at the bottom says against which. While the marks are on, the two scroll
together, the lines both have level (where one side has lines the other hasn't, the other waits).
Beside Compare, ↑ ↓ (F7, F8) go from change to change, and ← → (Alt+←, Alt+→) take the one you're at over to
that side; Ctrl+Z undoes it, and nothing is written until you save. What you type is compared again
by itself. Text → Swap the two sides turns the columns round, Text → Differences as a .diff writes them
out as `diff -u` does, in a window of its own. Compare again, or one column again, and the marks go.

**A .new file after an update** (Slackware): in millerSX mark `ntp.conf` and `ntp.conf.new`, right
click → Compare. Yours is on the left. ↓ goes to the next change; ← takes the new lines, or go on and
keep yours; Ctrl+S saves your file. For files in /etc, open the folder as root first (right click →
Open as root…). In a terminal: `slynxedit --compare ntp.conf ntp.conf.new`.

File → Quit (Ctrl+Q) closes the window, as
its × does. A window whose last tab was moved away closes.

- Colours by language: C, shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON,
  config files, Diff, Perl, YAML, SQL, Rust, Go and BBCode (forum posts: tags, the quotes quiet). The
  colours come from your theme. A right click on a file's tab → Colours chooses them by hand (BBCode
  in a .txt …), while it's open.
- A file another program changes on the disk (an AI, a script, git) is reloaded by itself. If you
  changed it too and haven't saved, slynxedit doesn't overwrite your work: it tells you, and
  Reload takes the disk's version.
- **Suggestions as you type** (off at first; slynxsys → Programs → slynxedit), as in slynxterm:
  typing at a line's end, from two letters on, the rest of a word shows quiet after the cursor,
  from this file (the nearest one first), your other open files, then the language's own words
  (`uns` → unsigned in C). → takes it; any other key and it's gone.
- It never closes an unsaved file without asking.

`slynxedit folder` opens that folder, `slynxedit file …` opens files.

## slynxcal: your calendar

slynxcal (in the menu, or the button under the clock's months) shows a whole year: your lists on
the left, the twelve months in the middle, the day you picked on the right.

- **Lists**: as many as you like (Birthdays, Friends, Work …), each in a colour. A click shows or
  hides one; a right click: Open… (the list's window: every date in it, a search, Add…, Edit…,
  Delete), Rename…, Colour… (Use or Enter takes it), Export… (an .ics file), Delete… (into the Trash).
  Holidays on top, when they're switched on (see the clock above). **New list…**, **Import .ics…**:
  a calendar file (from Thunderbird, a phone, a website) becomes a list of its own; opening an
  .ics file with slynxcal offers the same.
- **The months**: today in the accent, days with dates in their list's colour (a dot for each
  further list), holidays with a dot. ‹ › , the wheel or Page Up/Down: a year; the arrows: a day or
  a week; Home: today. The mouse on a day shows what's on it.
- **A date**: Add… (or Enter, or a double click on a day): a title, its list, the day, all day or
  from–to, a last day (a trip over several days: or drag across the days in the year, or click
  the first and Shift+click the last, and both are filled in), how it repeats (every day, week, month or year),
  "count the years" for birthdays and anniversaries ("Anna (36)"), a note. Edit… or a double click
  changes it; Delete asks, for a repeating date, whether this day only or all of it. Ctrl+Enter
  saves.

Each list is a standard .ics file in ~/.local/share/slynx/calendar/, so other calendar programs
read it too; dates imported keep what slynxcal doesn't use (alarms, their time zones). Repeats
from a file that slynxcal can't show fully (such as "the last weekday of the month") show once
and stay as they were. slynxcal never goes online and doesn't remind you of anything: nothing
of it runs while it's closed.

**Birthdays (contacts)** is the birthdays and anniversaries from slynxmail's contact book, a list
slynxcal only shows ("Anna (36)"): Open…, Colour… and Export… work, and you change them in
slynxmail → Contacts. It's there when the contact book's key is in the keyring.

## slynxmail: your mail

Simple, on purpose. Every mailbox and every folder in one list, newest first; no conversations.
On top: which mailbox, which folder (Inbox, Sent, Drafts, Archive, Junk, Trash; a single
mailbox's other folders by name), **Unread**, and a search (sender, receiver, subject). A click
opens a mail under the list, as text: HTML mail is made text to read, and nothing is fetched from
the web (no pictures, no "it was opened" for the sender). Its attachments: the ⤓ at a row's end saves
it into Downloads (never over a file that's there); a double click (or Enter) opens it: a copy only
you can read, gone when slynxmail closes, checked first for what it really is (a name can lie):
programs and scripts never open from a mail, pictures and PDFs open in slynxview, anything else in
your program for what it really is. Web addresses in a mail are links (a click asks first, with the
name it really goes to large; then your browser). **Private HTML** and **HTML full** (over a mail that has
HTML) show it as its sender made it, cleaned, in a browser window locked for it: a profile of its
own, no JavaScript, no cookies. Private HTML loads nothing from the web (its built-in pictures only);
HTML full loads its pictures from the web too (and only pictures; 1 × 1 trackers never), so the
sender learns you opened it. A link in it asks the same way. Firefox or Chromium: slynxsys →
Programs → slynxmail. Right click → **Source in slynxedit**: the mail as it came. The edge between the list and the mail is a grip.

Several at once: Ctrl + click picks one more, Shift + click (or Shift+Home/End) everything from
where you are to there, or press and drag over the rows; Ctrl+A picks them all. Right click on a
mail (or on what's picked): **Reply**, **Reply all**, **Forward**, **Mark as read** or unread,
**Archive** (A): into the mailbox's Archive folder (made if it has none), **Trash it** (Del): into
the mailbox's Trash folder (in the Trash already: gone for good, asked first), in the Trash **Back
to …**: back where it was (the folder slynxmail trashed it from; else the Inbox), **Delete now**
(Shift+Del): gone on the server straight away, no Trash, no undo, asked first; or **Spam**: deleted now, and its sender goes on
your spam list (~/.config/slynx/mail-spam): their mail is deleted as it comes, in every mailbox's
Inbox and Junk; and its domain too: other mail from @there goes into Junk (not for big free-mail
domains, yours, or ones you've written to: then only the address). Mailboxes ▾ → **Spam list…**
shows what's on it, searchable, × takes an entry off. On the row under the mouse: ☆ (important: a ★ in the list, as other mail programs
show it too), ⊘ spam and the bin: trash it; on a picked row they act on all picked. A starred mail is
never deleted by the way: deleting (or spam) asks about it, and in a group the others go first. The
Mailbox column shows only with all mailboxes; slynxmail opens on the inboxes. The **Trash**, as in
millerSX: a cat asleep while every mailbox's Trash is empty, being sick when there's something (or
the bin); a click shows the Trash folders, a right click **Empty trash…** (starred mails stay).
slynxsys → Programs → slynxmail picks the cat or the bin and can empty it by itself every so many
days (off at first). **Sync now** (F5)
fetches new mail at once (else every 5 minutes, while slynxmail is open).

**Write…** (Ctrl+N), and over an open mail **Reply** (Ctrl+R), **Reply all** (Ctrl+Shift+R) and
**Forward** (Ctrl+L), each in a window of its own: From (which mailbox), To, Cc and Bcc (addresses with
commas between; Bcc gets it unseen by the others, only your copy in Sent shows it), Subject, the text, and attachments (Attach…, or files dropped on the window; 25 MB
at most). Your answer goes on top, your signature under it, the mail you answer quoted below; a
forward takes the mail's attachments along. **Send** (Ctrl+Enter) hands it to the mailbox's SMTP
server; a copy goes into its Sent folder, and the mail you answered is marked answered. Closing a
window with text in it asks first: nothing is kept as a draft. Each mailbox's **signature** is in its
window (Mailboxes ▾), Thunderbird's come along with the import; in a mail you read, the signature
(after the "-- " line) is quieter.

The text is written in the normal font, no line numbers: Ctrl+Z takes back (word by word),
Ctrl+Shift+Z or Ctrl+Y brings it back, Ctrl+F finds and F3 finds the next one. Web addresses turn
into links while you type. AIcoveSX's persona fields and its writing window write the same way.

In a mail you read, the header can be selected and copied too, and mail addresses are links: a click
or a right click gives **Write to …** and **Copy address**; a right click on what you selected copies
it. To, Cc and Bcc suggest addresses while you type: your contacts first, then the people you write to,
then those who write to you (never the spam list, never no-reply addresses); after a comma, the next one.
slynxmail also takes mailto: links (from a web page): the slynxmail that runs opens a new mail with
To, Cc, Bcc, Subject and text filled in; nothing else from the link is taken (no attachments), and
you send it yourself. To make it the program for such links, pick it in your browser.

**Mailboxes ▾**: each mailbox in a window of its own (its servers, user, encryption, password),
**Add a mailbox**, and **From Thunderbird**: its IMAP mailboxes with one click, their passwords too
(into the keyring) when Thunderbird has no primary password. POP3 and Local Folders are left out.
Passwords never go into a file: the keyring keeps them. No keyring running (another desktop, a build
without slynx-keyring): slynxmail asks for the password at start and keeps it only while it runs.
The eye beside a password field shows what you typed. **Check connection** in a mailbox's window
tries what's in the fields (logs in and out, saves nothing, sends nothing) and says how it went, for
incoming and outgoing. Plain IMAP and SMTP with a password; no
Gmail, no Outlook (they want their own logins).

Each mailbox syncs on its own, every 5 minutes (slynxsys → Programs → slynxmail: Look for it every …)
and on **Sync now** (F5). New mail can be told as a notification there too (Tell me: off, from
everyone, only from people you wrote to; off at first): unread, in the inbox, arrived while
slynxmail runs. While slynxmail runs it's in the tray: its logo, the unread mails in the inboxes as
a number on it; a click brings slynxmail to the front. The window is never hidden: minimised, it's
in the bar like any window, and closed, slynxmail ends, its tray icon with it. The list comes from the
copy in ~/.cache/slynxmail, so it's there at once, offline too. A refused login isn't tried again by
itself (servers lock you out): fix the password, then Sync now.

**Contacts** (the button beside Write…, or Ctrl+Shift+C): your contact book. A card holds a name,
email addresses, phone numbers and postal addresses (each private, work or other), websites, an
organisation and job title, a birthday, an anniversary and a note; no pictures. **New…** (Ctrl+N),
a double click changes one, Del or a right click deletes; the search finds anything on a card. In a
mail you read, a right click on an address: **Add to contacts…** (name and address filled in), or
**The contact…** when it's in the book already. **Import…**: a .vcf (any vCard: Thunderbird, a
phone, Apple) or a .csv (Google's or Outlook's export; Google: contacts.google.com → Export →
vCard): you see who's in the file and tick who comes in; who's in the book already isn't ticked.
**Export ▾**: everyone, or the ones picked, into a .vcf only you can read. **Duplicates (n)** shows
two cards that look like one person (an address in common, or the same name) side by side: **Merge**
makes one card with everything from both (nothing is lost: what has no second place, such as another
birthday, goes into the note), **Keep both** never asks about these two again. Nothing is ever
merged by itself. **Block…** (a right click) puts a contact's addresses on the spam list: their mail
is deleted as it comes, the card stays unless you tick it away; only the addresses, never their
domain. The other way round, a domain on the spam list never sends a contact's mail into Junk.

**Tags** are yours, and they are groups: there are none until you make one, each with a name and a
colour. A right click on mails → **Tag ▸** puts their sender into that group (or out of it): every mail
from them, old and new, shows the group's colour at once, and a sender in two groups gets both colours.
A sender who isn't a contact yet becomes one right then, with the group on the card (the card's **Tags**
line shows and changes them too). Mail from a mailing list counts as from its list, not its address:
GitHub sends every repository's notifications from one address, so tagging an overcatbe/slynx mail puts
the list overcatbe/slynx into the group (a contact of its own), and other repositories stay as they are. An open mail shows its tags over its subject; a click on one lists all mail with that tag. Your tags never leave this computer: they are on your contact cards, and nothing is written onto
the mails or the server. **New tag…** in that menu makes one. With your first tag, a **tag picker** comes into the bar beside
the folders, as the mailboxes have: Every tag or one of yours (its colour as a dot) shows only its mails;
at its end New tag… and Tags… (slynxsys → Programs → slynxmail → Tags: rename, colour, order, where the
first one colours a row first, and delete, off the contacts and the mails too).

The book is one sealed file (~/.local/share/slynx/contacts/book, AES-256-GCM): without its key nobody
can read it, not even the names. The key is in your keyring (slynx-keyring, gnome-keyring, KWallet,
KeePassXC: any that speaks the Secret Service), so the book opens by itself. With no keyring the book
gets a password of its own (12 characters at least), asked for when Contacts opens. A lost key or
password means a lost book: Export is the backup. slynxcal shows the birthdays and anniversaries.

## slynxdisk: an image onto a USB stick

An ISO or a .img onto a USB stick or an SD card, byte for byte (Linux ISOs boot from it), read back
and compared. In millerSX: right click on the image → **Write to USB stick…**. Only sticks and SD
cards are offered, never a disk with the system on it; root's password is asked.

## slynx-btsend: files to a phone over Bluetooth

A file (or several) to a paired phone or any other paired device: OBEX Object Push, through obexd,
which comes with bluez. In millerSX: right click → **Send to a device…**; on the bar: Bluetooth →
Send a file …. Pick the device (a connected phone comes first), Send: the phone asks whether to take
it, a bar shows how far it is, Cancel stops it. Sent: a notification says so. A no stays in the
window with its reason (the phone said no, it didn't answer, obexd isn't there). Blocked in
[Startup → On demand](page:system/startup/On demand)? Then allow org.bluez.obex there; the window's
On demand… button opens it.

## slynxview: pictures

Opens a picture fitted to the window, never bigger than it is: JPEG, PNG, WebP, SVG, and with
ffmpeg also AVIF, HEIC, TIFF and GIF (its first frame).

- PDFs too: their pages as pictures, drawn by pdftoppm (from poppler) in a process of its own,
  so nothing in a PDF runs; zoomed in, a page is drawn anew, sharper.
- ← and → (Space, Backspace), or the ‹ › at the sides, go to the next and the one before in the
  same folder (a PDF: its pages first).
- The wheel or + and − zoom around the mouse, 1 shows it as big as it is, 0 fits it again; drag
  to move a big one around.
- F full screen, R and L turn it, a right click has Open with, Show in millerSX and the rest.

`slynxview picture` or `slynxview folder` opens there.

## slynxsvg: the icon editor

For simple drawings: an icon, a logo. Shapes made of points, straight lines and curves, filled,
outlined or both. slynx's own icons are drawn in the theme's colours, and so is what you make here.

- A click on the empty canvas sets a point, a click on a line puts one into it. Drag a point, or a
  frame round several and move them together; a curve bends by its handles.
- **M** merges the chosen points, **B** makes a line a curve or straight again, **C** closes a path,
  **N** begins a new shape, **F** and **O** fill and outline it, **G** changes the grid.
- It opens simple SVGs and saves SVG. No text, no layers.

`slynxsvg file.svg` opens it; or drop one on the window.

## slynxshot: pictures of the screen

The snip key (Super+Shift+S, on many laptops Fn+F6) and the Print key take a picture at once: a
region, a window or the whole screen, as set in [slynxsys → Programs → slynxshot](page:desktop/programs/slynxshot). For a region the
screen stands still: drag a frame, click a window for just it, Enter for all of it, Esc for
nothing. Started on its own (slynxshot from the menu), it asks first: the whole screen, the active
window or a region, the pointer in it or not, and a delay. A region with a delay is chosen first;
the wait comes after it, so a menu or a tooltip you open in it meanwhile is in the picture.

Then a small window with the picture and its tools, to edit it before it goes anywhere:

- **Crop**: drag the part to keep.
- **Pen**: draw on it. **Marker**: a see-through frame over what matters.
- **Blur**: a frame made unreadable. **Box**: a solid one, the surest way to hide personal data
  (blurred text can sometimes be guessed back).
- Six colours, and **Undo** (Ctrl+Z).

Then Save (to your Pictures folder; Save as… picks another place and name with millerSX), Copy, or
Open with another program. In slynxsys the window
can be left out: then it's saved, copied, or both, straight away.

It saves PNG, JPG or WebP: the list beside the name (a name ending in .jpg or .webp says it too),
and the last one used stays. JPG's quality is set in slynxsys (90 as it comes); WebP is lossless.
The clipboard always gets PNG. For one window: the region mode and a click on it, or Active window
with a delay (time to bring the window you want to the front).

## slynxmedia: recording the screen and its sound

Records what's on the screen, what you hear and you, like streamers do: a game with your voice
and your face over it, a commentary on a video you show, just your voice.

It opens quiet: nothing is read, not the screen, the camera, the microphone nor the sound's
levels, until you press **▶ Preview** (the picture, the camera and the levels, live; ■ stops it
all) or **Record** (the levels show while it records).

- **Picture**: Off (sound only), the whole Screen, a Window (click it; recorded where it is now, a
  window moved afterwards isn't followed) or a Region (drag a frame). The preview shows it as it
  will be and rests while recording.
- **Camera**: On records it too; the corner (◰ ◳ ◱ ◲) and the size (S M L) are where the preview
  shows it and where the editor puts it to start with. Off at every start, like the microphone; ticked, it's
  still only read in the preview or a recording. Which camera, the corner and the size are kept.
- **Sound**: Screen sound (what's playing: games, videos, the browser) and the Microphone, each
  with its level and its recording level. Beside Screen sound: Everything, or one
  program's sound only (the programs playing now; one that's quiet for a while stays chosen, its
  sound comes back when it plays; a program with several sounds at once: its first). They follow the default output and input
  (slynxsys → Sound). The microphone is off at every start: nothing listens until you tick it, and
  while it's ticked slynxbar shows slynxmedia among who records from it.
- **Record, Pause, Resume, Stop.** A pause ends a part, Resume starts the next; Stop joins them into
  one file (no re-encoding). While it records, a red dot is in the tray (a ring while paused); a
  click on it stops and saves.
- **Keys**: none are taken. For your own (Keys → your own): slynxmedia --record starts or stops
  (slynxmedia opens if it isn't), slynxmedia --pause pauses, slynxmedia --replay saves the replay
  buffer.
- **Replay buffer** (off as it comes; slynxsys → Programs → slynxmedia): while slynxmedia is open
  and doesn't record, it keeps the last seconds of what its window says (30 as it comes), the
  microphone too if it's ticked; a thin ring with a dot in the tray shows it. Save the last … s
  (or a click on the ring) puts them into the project as Replay 1, Replay 2 …. Record stops it,
  and it comes back after. It costs: the graphics chip and the disk work all the time.

Everything goes into a **project**: a folder of its own in ~/slynxmedia. slynxmedia starts with
them: **New project** (its name, the date and time as it comes; Enter or Create) on the left, the
**projects** on the right (the newest first: when changed, how many recordings, how long; a double
click or Open opens one in Edit; Elsewhere… one in another folder, millerSX chooses). Nothing is
saved by hand: the recordings land in the folder, every change in the editor is kept at once. A new
project's folder is made at its first recording, so one left without any leaves nothing behind.
The recordings are Recording 1, Recording 2 … in it and are never changed afterwards.

The menu bar: **Project** (New project Ctrl+N, Open project… Ctrl+O, Open recent, Open from
elsewhere…, Rename…, Import from disk…, Open its folder (in millerSX), Export… Ctrl+E, Close project Ctrl+W: back
to the start, Quit Ctrl+Q), **Edit** (the editor's: Undo, Redo, Cut, Copy, Paste, Delete, Louder, Quieter, Razor, each with its
key) and **View** (Record or Edit, zoom, Play). The projects opened lately are kept in
~/.local/state/slynx/media.

In [slynxsys → Programs → slynxmedia](page:desktop/programs/slynxmedia): the projects folder, 30 or
60 frames a second, and whether the preview is on at start (off as it comes).

**Every source is a track of its own**, nothing mixed: the screen, the camera, the screen sound,
the microphone, each named in the file. So the editor can turn each up or down, switch it off, cut
it or put the camera anywhere; the finished video comes out of the editor.

Video goes into an MKV (a crash never loses what was recorded so far): H.264 made by the graphics
chip where it can (VAAPI on AMD and Intel, NVENC on NVIDIA), so a game doesn't suffer; else in
software (libx264, VP9, MPEG-4). The sound in it is Opus; sound only is FLAC (two sources: an MKA
with two FLAC tracks). ffmpeg does the
recording, so it must be installed; X11 only. Each source has an ffmpeg of its own (all in one, the
screen loses frames waiting for the sound); Stop puts them side by side into the one file, by the
time each started, without re-encoding. Should slynxmedia crash, they stay in the project as they
are ("Recording 1 (part 1) (screen).mkv" and so on), each a good file the editor can use.

**Edit** (the second tab) works on the project: its recordings on the left (Add, or a double
click, puts one at the end of the timeline, each of its tracks on its row: Screen, Camera, Screen
sound, Microphone), the preview (the finished picture at the playhead: the camera in its corner,
rows switched off left out), the timeline under it. **Import…** (beside Add, or Project → Import
from disk…) copies a video, sound or picture file into the project folder (mp4, mov, mkv, webm, mp3, m4a,
wav, ogg, opus, flac; a phone's upright video stays upright); then it's in the list like a
recording. A right click in the list has Add and Import… too.

**Pictures** (png, jpg, webp) come in the same way. Add puts one on the row Pictures, over the others,
at the playhead (or right after the picture that's there): 5 seconds, as big as it is, a big one as
big as fits. **Drag its end** to show it longer or shorter. What's see-through in it stays so: a logo
shows the video round it. Moving, sizing, turning and blending go as with a video.

- **The playhead**: click or drag on the ruler (or in empty space); Home / End, ← → a frame
  (Shift: a second). **▶ Play** (Space) plays it with its sound from there.
- **Cut at the playhead** (S, or the Edit menu): every row in two; Shift+S only the chosen clip's
  row. Click a
  part to choose it (Shift+click: one more).
- **Razor** (the blade button, a right click, or C; V or Esc: back to the arrow): a click cuts a part right where the mouse is, only
  its row; with Shift every row. A line shows where; it snaps to the playhead and the other cuts.
- **Delete** (the key, or a right click): the chosen parts away, a gap stays (that row is black, see-through or quiet there).
- **Copy** (Ctrl+C) / **Paste** (Ctrl+V): the chosen parts, pasted at the playhead, each on its
  row, over what's there.
- **Right click** on the timeline: Normal (the arrow), Razor, Copy, Paste, Blend at the start,
  Blend at the end, Add mask, Add text…, Delete. It works on what you chose with a left click.
- **Keys**: a picture that moves, grows or turns. A chosen picture has a dark lane along its foot: a
  click in it makes a **key** (a diamond) with the place, size and angle it has there. Then go to
  another time and move, size or turn it in the preview: that makes the next key by itself, and it
  goes evenly from one to the other; before the first and after the last it stays. A click on a key
  takes the playhead to it, so what you change in the preview is that key; dragging it makes it
  sooner or later. A right click on it: **Edit** (the playhead there) and **Delete** (a double click
  too). A clip with keys takes longer to export.
- **Add text…** (right click on the timeline): a title. It comes on the row Text, over the others, at the
  playhead, for 5 seconds, and its window opens: the words (Enter: a new line), font, size (how high
  the letters are in the finished picture), colour and, if you like, a dark box behind. The preview
  shows it as you type. A double click on it in the timeline opens the window again. Otherwise it's
  like a picture: drag its end, move, size and turn it, blends, keys, a mask. It's drawn anew for the
  size it's shown in, so it stays sharp.
- **Add mask** (right click, on a chosen picture or video): only what's inside shows, round it you see the
  rows below. A thin amber row opens over the layer, and in the preview the mask has an amber frame:
  drag its sides or corners, or all of it (the wheel: bigger or smaller); it catches at the picture's
  edges and middle. Esc or a click beside it: done; a click on the thin row: back to it. A right click
  on it: **Rectangle**, **Ellipse** (with equal sides it catches as a circle), **Remove mask**. It sticks
  to its picture, moved, sized or turned. **Keys of its own**: while it's worked on, a click in its thin
  row makes one, then as with a picture's keys. Half and half: two videos, each with a mask over its
  half; what shows catches at the middle.
- **Blend at the start / Blend at the end** (right click, on the chosen parts): half a second, there at
  once. Where another part follows right after, it goes across the cut: one runs into the other.
  **Drag its end** to make it shorter or longer (it catches at 0.25, 0.5, 1 and 2 s). A **right click on
  the blend**: **See-through** (from or to nothing, the rows below show; on the lowest row that's
  black), **Black**, **White**, and **Remove**. A picture blends its own part only (a camera in its
  corner: that corner); a sound gets louder or quieter. See-through is drawn as a slope, across a
  cut as a cross, black and white as a corner of the part. The timeline keeps its length: a blend
  uses the recordings past the cut, and where one ends there, its last (or first) picture is held.
- **Gain** (↑ / ↓, Shift: 6 dB; Edit → Louder / Quieter): the chosen sound parts louder or quieter,
  from silent up to +12 dB. The part shows it ("+4 dB"), its waveform follows.
- **The line on a part**: on a sound part its volume, on a picture part how much of it shows (at
  the top: all of it). A click on the line makes a point there, drag points along and up or down,
  a double click takes one away; between the points the line runs straight. Fades in and out,
  a picture fading over the one under it, the music dipped while someone talks: all with the line.
- **Clean the sound…** (a right click on a sound row's name): Hum (rumble and the mains hum, 50 Hz
  and its overtones), Noise (steady hiss and fans; the row's noise level is measured once when
  ticked) and Level (loud and quiet speech evened out), for the whole row, before each part's
  gain. **▶ Listen** plays only that row from the playhead, cleaned as ticked; a tick changes it
  as it plays.
- **Tone…** (a right click on a sound row's name): what's in the row's sound from low (left) to high
  (right), the loud parts as hills: a mains hum is a spike at 50 Hz, hiss a carpet at the right. **The
  line over it**: click it and pull that point down or up, and that part of the sound gets quieter or
  louder (-36 to +12 dB; a double click: the point away). **Its two ends** pulled in cut the lows and
  the highs. For the whole row, after its cleaning; a flat line changes nothing. **▶ Listen** plays only
  that row with it; what you change is heard when you let go.
- **Move**: drag a part along its row, or up and down onto another row of its kind (picture or
  sound); it snaps to the playhead and other parts' edges, never onto another part.
- **Rows**: the picture rows on top, a line, then the sound rows. The upper picture row is on top
  in the picture: drag a row by its name up or down to change that. The box switches a whole row
  off (not seen, not heard); a sound row's volume: drag its bar (0 … 200 %, a double click:
  100 %) or the mouse wheel over its header. A right click on the headers: **New video track**,
  **New sound track**, **Clean the sound…** and **Tone…** (sound rows), **Remove track** (only an empty one).
  More rows than fit: a scroll bar at the right, or Shift+wheel.
- **Format** (beside Export): the finished picture's shape. As recorded (the first recording's
  size), 16:9 (1920 × 1080, YouTube), 9:16 (1080 × 1920, Shorts, Reels) or 1:1 (1080 × 1080). In
  the preview each picture is placed by hand: drag it to move it (it snaps to the middle and the
  edges), the wheel over it or a drag on its corners makes it bigger or smaller (bigger than the
  canvas too: what reaches past the edge is cut off; blown up, it gets softer). Just outside a
  corner the mouse turns it, to any angle (it catches at 0°, 45°, 90° …); a right click on it has
  **Turn left** and **Turn right**, a quarter each, and one that filled the canvas fits it again.
  A double click puts it back, straight. With Shift it's
  every part of that row at once. Each part keeps its place, so after a cut one part can show a
  detail close up. A frame shows the picture under the mouse, all of it.
- **Undo / Redo** (Ctrl+Z, Ctrl+Shift+Z), as far back as the project was opened.
- **Zoom**: Ctrl+wheel around the mouse, − / + around the playhead; a double click on the ruler
  shows all of it, from the start.
- **More room**: drag the line between the recordings and the preview, or the one over the timeline (a
  double click on it: as it was). slynxmedia remembers both. View → Reset view puts them back and
  shows the whole timeline. The wheel alone goes along the timeline.
- **Export** asks every time: the format, the size, the name (the last ones chosen come first;
  a video's and the sound's apart), then makes it in the project. **Even loudness** evens the
  finished sound out to -14 LUFS (what YouTube and the others play at), the loudest peaks under
  -1 dB.
  - A video: MP4 (H.264 + Opus; YouTube, browsers, phones), MP4 with MP3 (for old devices that
    don't know Opus), MKV, WebM (AV1 + Opus, small; only where the graphics chip makes AV1). Size:
    as recorded (or the format's size), 1080p or 720p (the shorter side). H.264 and AV1 by the graphics chip where it can.
  - The sound only (a project without picture: only these; a video's mix as a podcast): MP3,
    Opus, FLAC (lossless), WAV (uncompressed, for other programs).
  - Only what this ffmpeg can make is offered: Slackware's has no AAC (so no M4A), and an AMD chip
    makes no VP9.

The timeline is kept in the project folder as slynxmedia.edit (plain text), saved with every
change; the recordings are never changed. **Open project…** works on another one (Record records into
it then, too).

## slynxtraffic: who talks to where

Every outgoing connection, by program: which program connected, to which name and address. Root
sees everyone's; anyone else sees their own and the system's.

- **Live**: the newest connections first.
- **By program**: every program, how often, to how many places; choose one to see where.
- **Never**: places nobody on this machine may reach. **Never** on a connection adds it; a name
  like `*.example.com` covers everything below it. **Allow again** takes it off.

It needs slynx's watcher running (Start, with the root password; Stop ends it). The
watcher only writes down and lets everything through, except your Never list. It's off at boot
unless you switch it on: [slynxsys → Security → Traffic](page:security/traffic), which shows
slynxtraffic inside the tab too.

## slynxclip: what you copied stays

Works in the background, without a window. Copy something and close the program you copied
from: in other desktops it's gone, here slynxclip keeps it, texts, pictures and files alike.
Passwords never stay: what a password manager marks as one goes with its program.

If you want, it remembers the last copied texts, in memory only: switch it on in
[slynxsys → slynxbar → Widgets → Clipboard](page:desktop/programs/slynxbar/Widgets). slynxcontrol then shows them,
a click copies one again. "Keep them after a restart" (off at first) also writes them to
`~/.local/state/slynx/clip-history`, readable only by you; switched off, that file goes at once.

## slynxkbd: a keyboard on the screen

For a touch screen, or a key that's broken. Off until you switch it on in
[slynxsys → Programs → slynxkbd](page:desktop/programs/slynxkbd), with its size. Then slynxbar's
keyboard button (add it in Widgets), a swipe up from the touch handle, or its own ⌄ key show and
hide it.

It sits along the bottom of the main monitor, above a bar there, in the theme's colours, and windows
make room for it. It never takes the focus: a key goes to the window you type in, as from the real
keyboard, in the layout you use (us, Greek, your own), and the keys show what they type. Shift, Ctrl,
Alt, AltGr and ◆ (Super) are sticky: tap once for the next key, twice to keep it down, once more to
let go. A key held down repeats.

Not there: suggested words, swiping words, and the lock screen (it keeps keyboard and mouse to itself).

## slynx-keyring: your programs' secrets

Works in the background, without a window: where Chromium, Signal and other programs keep their
passwords and keys (the Secret Service). It starts when you log in. Once the login may open it
(**Let the login open it** in slynxsys, root's password once) it never asks; until then a small
window asks for its password once per login.

What it keeps, and your password store: [slynxsys → Security → Passwords & keyring](page:security/keyring).

## slynxvault: your passwords

Your own logins (websites, servers, mail) in one file that only your master password opens:
Argon2id and AES-256-GCM, the names sealed too, so without the password the file says nothing,
not even which accounts there are. It's a page of slynxsys: [Programs →
slynxvault](page:desktop/programs/slynxvault) (the menu's slynxvault opens it there). The first
time it makes the vault: a master password of at least 12 characters, typed twice (Generate offers
one; write it down: nobody can get it back, slynx neither).

Open, it shows every password in a list, found as you type. Each row's icons: show (a window by
the row; the password under dots until you switch Hide off), copy the password (gone from the
clipboard again after 45 seconds), copy the user, edit, delete. New… makes one with a strong
password ready. Import… brings passwords in, right on the page: from pass (~/.password-store; GnuPG
asks for its passphrase once, the store stays as it is), from the keyring (a copy; programs keep
theirs, and their binary keys stay out), from Chromium, from a CSV export (Chromium, Firefox,
Bitwarden) or from a slynxvault export; you tick what comes in, what the vault has already isn't
ticked. In the Settings fold: when it locks itself (5 minutes without use as it comes; it also
locks when you leave the page), how long a copied password stays, Export… (every password into a
file under its own password: Import reads it back, here or on another machine) and Change master
password…. Programs' own secrets (Chromium's key, Wi-Fi) stay in the keyring; the vault is yours.

## slynxlock: the locked screen

Super+L, Ctrl+Alt+L, Lock screen in the menu, or by itself: when you leave the machine alone (as
set in [slynxsys → System → Power](page:system/power)), when the lid closes, and before the machine
sleeps (Lock the screen before every sleep, on as it comes). It shows your desktop's picture with a line to write your password on, in a colour
that stands out from what's behind it, and says so when Caps Lock is on. The eye at the end of the
line shows what you typed (hidden again after every try and with Esc). The keyboard button beside it
opens an on-screen keyboard at the bottom, for a machine with no keys at hand (a tablet, a
convertible folded back): its keys type straight into the line, in the layout in use, and nothing
outside the locked screen sees them. Under the line, the keyboard
layout in use: its menu is the one in slynxsys → Input, yours first, a layout with variants opening
them beside it. One picked there is only for the password: unlocked, your layout is back as it was,
and your settings are never touched. When the system has fortune
(bsd-games, fortune-mod), one waits under the line, a new one every time. In [slynxsys →
Programs → slynxlock](page:desktop/programs/slynxlock) you pick its collections, only fortunes with
certain words ("Twain, Wilde"), the MOTD (/etc/motd) instead, or nothing. Your password opens it
again.

Nothing there works without the password, as it comes. Under Security on the same page you can put
Sleep, and Restart and Shut down, on the locked screen, as icons at its bottom: anyone at your screen can do
it then. Nobody gets into your session that way, but what isn't saved is lost (sleep keeps it), so
the last two ask first. Somebody else logged in: it says no. Log out isn't offered, on purpose: if
slynx was started on the console, you'd be back there, still logged in.

## slynxsaver: the screensaver

When you leave the machine alone (Screensaver after, in [slynxsys → System → Power](page:system/power);
off as it comes), it shows what you picked in [slynxsys → Programs → slynxsaver](page:desktop/programs/slynxsaver):

- The slynx clock: hours and minutes on two cards that flip at every minute, in the theme's colours.
  The background (the theme's or the desktop), the cards (the surface or one of the theme's three
  colours) and the digits (Automatic: whichever stands out best) are yours to pick.
- An analog clock: a round face without numbers, 60 marks, two hands, soft shadows, in the same colours.
- The slynx logo on black, the theme's colours flowing through it, drifting slowly.
- Pictures from a folder you choose, shuffled, one fading into the next.
- Fortunes, a new one every minute, as slynxlock has them set.
- A command of your own: it gets the window in XSCREENSAVER_WINDOW, as XScreenSaver's hacks do.

A key or the mouse ends it and goes nowhere else. When the lock comes while it shows, it goes on over
the locked screen until a key or the mouse, then the password line is there. Test now on the page
shows it at once.

## slynxnote: notifications

Shows what programs announce, top right, newest on top, with their buttons; a critical one (the
battery, an error) stays until you click it. You don't start it: the session does.

- A click on a bubble opens what it's about; its × (top right) or a right click closes it without
  opening anything.
- The last 50 are kept, and slynxcontrol shows the recent ones.
- It keeps the tray too: the icons programs put there, the old kind as well (Wine, Proton), shown
  in slynxcontrol.
- Switching the keyboard layout shows a short note with the one now in use.

## slynx-power: battery, screen and sleep

Works in the background, without a window; the session starts it. It does what
[slynxsys → System → Power](page:system/power) says, plugged in and on battery each its own:

- Left alone: the screensaver (slynxsaver), dims the screen, turns it off, locks, then sleeps. Not while a game runs full screen
  or a program asks to keep the screen on (a video playing).
- The charger: a note when it's plugged in or out, a warning when the battery runs low, and sleep
  at the very end.
- The lid and the power key: as you set them; the power key can also ask.
- The disks: a note when one gets nearly full (System → [Disks](page:system/disks)), once for each.
- At login: the screen's brightness, if you set one (Screen → At login), and Bluetooth off, if you ticked
  that (System → Network → [Bluetooth](page:system/network/Bluetooth) → Off at login).
- Before every sleep the screen locks first (Lock the screen before every sleep, on as it comes).

Suspend, Hibernate, Restart and Shut down go through logind (elogind on Slackware, systemd-logind
elsewhere): no root password for the person in front of the screen.

## slynx-mount: network places as folders

Type an address in millerSX's address field and slynx-mount makes it a folder that every program
can open, as if it were on your disk:

- `sftp://user@host/path`: through sshfs, so your ssh keys, agent and `~/.ssh/config` work as they
  are. No root needed. A new server's fingerprint is shown to you, never accepted silently.
- `smb://server/share`: Windows and NAS shares, mounted through slynx's root helper (polkit asks).
- `rsh://user@host/path`: the same as sftp, unencrypted, for machines in your own network.

A password can be kept in the keyring, never in a file and never on a command line; one that
turned out wrong is forgotten again.

## slynxhandle: for touch screens

In touch mode ([slynxsys → Appearance → Touch](page:desktop/appearance/Touch)) a round handle,
the size of a fingertip, sits in a bottom corner over every window. A tap opens slynxcontrol (the
Super key a tablet hasn't got); a long press shows slynxbar, which a finger can't call up from the
screen's edge; a swipe up shows or hides the on-screen keyboard (slynxkbd),
when it's switched on. Touch mode off: it's gone.

## AIcoveSX: AI on your own machine

Chat with your own AI models, on your own computer: nothing goes to a cloud. The models are set up
in [slynxsys → AI](page:ai/chat), AIcoveSX starts and stops them; nothing starts by itself, except
the jobs you give a persona. Which ones it takes when a persona doesn't say:
[slynxsys → AI → Defaults](page:ai/defaults); what nobody uses stops after a while.

- **Personas** on the left, each with its own character, settings and chats, the chat on the
  right, the answer word by word as the model writes it. Mark words with the mouse (a double click:
  one word) and copy them with Ctrl+C or a right click → Copy: as you see them. The Copy icon under
  an answer gives all of it, with its Markdown.
- **Web/links, Pictures, Voice** under the field: yes or no for each message.
  Web/links on: a link in your message is opened and read first, and the persona searches and opens pages
  itself, as it needs them (localhost and your own network too); grey lines say where it went. Pictures
  on: the answer gets a picture. The persona writes its image prompt and calls make_picture (ask for a rock, and
  it's a rock); a model that can't call tools can't. When the chosen image server can't be reached, one on this
  machine paints it, and a line under the answer says so, or that there's none. Voice on: the answer is read
  aloud, after its picture. Off: none of it. **Answer again** (the icon under an answer) keeps the one before,
  with its picture: ◀ 2/3 ▶. An answer you stop gets neither picture nor voice (its speaker button still reads it).
- **Voice**: answers read out loud, in the persona's voice. Through Fish Audio S2 Pro
  ([slynxsys → AI → Voice](page:ai/voice) downloads it; moods and sounds in brackets, such as
  [laughing] or [whisper]). S2 Pro is Fish Audio's, under their
  research licence: personal, non-commercial use only. Built with Fish Audio.
- **Everything of a persona is in its folder** (~/AIcoveSX/personas/<persona>): its prompt,
  memories, picture, knowledge, jobs, chats, **its LoRAs** (loras/) and **its voices** (voices/).
  **Every chat has a folder of its own** (chats/<when it began>): its words in chat.json (every
  message, its title and settings, its Story so far: every summary of the older messages, the
  newest in use), the pictures it made and the ones you sent along (pictures/), what was read aloud
  (audio/; what each sound was made from is in chat.json with its answer: the voice, the seed, its
  settings, and for each piece what went to the voice server and its reference, so a good take can
  be made again). Deleting a chat puts
  the whole folder into the trash; trashed, exported or copied, all of it goes along. Chats from
  before chat.json (a chat.txt) aren't opened any more. What a persona used from the shared ~/loras and
  ~/AIcoveSX/voices before is copied into its folder once; those places stay as they were.
- **Story so far**, each chat's own, folded at the top of the chat: when a chat grows long, its
  oldest messages are summed up and the persona gets the summary instead of them; right-click a
  message → Add to this chat's story puts its words in by hand. Open it to read it, edit or drop
  it; ◀ older · newer ▶ show the ones before (kept in the chat, not in use). What holds in every
  chat goes into the persona's memories instead (About me, World, Style and rules).
- **persona-settings.txt** (the button above a persona's prompt): what every persona reads besides its own prompt,
  in ~/AIcoveSX. Change a line, and it counts from the next message; nothing after the colon: nothing is sent.
- **Pictures** (in a persona's window): **Looks like**: the persona in words ("a man of sixty, silver hair, blue
  eyes"), age first. It goes into every picture it's in, with a LoRA or without; the persona itself reads
  it only with Pictures on. Words give the same kind of person each time, only a LoRA the same face. **slynxart settings**: how it paints, made in slynxart (**Edit…** opens it there,
  **+ New** starts one for this persona); with a look, its LoRAs and its model are used and the rows under it are
  grey. Without one: its LoRA and trigger word, **Add LoRA…** (a .safetensors
  copied into its folder), **Remove** (into the trash), Pictures with: its own image server (a LoRA
  works with one picture model only), else as in Defaults. On another machine, its LoRA is copied
  there before the first picture, once.
- **Voice** (in a persona's window): the voice it speaks with, one of its own (a persona can have
  several). **Edit…** opens it in slynxvoice: its clip, words and settings, Rename…, Delete….
  **+ New**: In slynxvoice… (make one there; Save as… is for this persona already), From
  slynxvoice… or From another persona… (a voice's folder, its clip.wav and voice.txt, never the clip
  alone, copied in at once as Buddy_1, Buddy_2 …, its settings with it). Voice from (else as in
  Defaults), and Sound tags: [laughing] … in its answers are for the voice only, not shown in the
  chat (there only for a voice model that takes tags).
- **Voice cues** (a persona's window → Voice cues…): one short how-to for every persona whose voice is Fish Audio
  S2 Pro with Sound tags on: which cues in square brackets it may use ([laughing], [whisper],
  [calm, a bit slower] …) and how sparingly. Change it there for all of them at once; slynx's own
  wording comes back with one click. The Sound tags switch is there only when the persona's voice is
  S2 Pro.
  An answer that has its sound made gets ▶ under it, next to the speaker: it plays that sound again,
  never makes a new one. Right-click → Show its sound (millerSX, the file picked) or Copy its sound's
  path. A take that went wrong (S2 Pro rolls the dice): right-click the answer, Say it again: new
  dice, a new seed. The first take: the voice's own seed if it keeps one, else new dice; an edited
  answer keeps the seed its sound had, so only your change makes the difference. Each answer
  remembers its sound's seed in the chat (chat.json).
- **An answer's window** (✎ under it, or right-click → Voice text…), with four tabs:
  **Answer** (its words, to change and Save), **Thinking** (what it thought first, the same),
  **Voice** (what the voice gets, its cues and a mood in front if you give one; the seed of its last
  take with 🎲 for another throw, empty for new dice; Speak makes the new take, kept as the answer's;
  Save sound… copies it where you choose, your Music folder first; under it what went to the voice
  server for each piece), **Picture** (the description that went to the image model, the Picture
  window to change it and paint again, Save picture… into your Pictures folder; none yet: Paint one
  has the persona describe one for this answer and paints it). Your own messages' ✎ only edits them.
  While its voice is made, the persona's portrait has a green ring and the line under the title says
  which part; it's heard in one go once all of it is made, so there are no gaps. Stop all stops it too. The ring's colours come from the theme (ok, dim,
  theme-color2, theme-color3), else green, grey, orange and purple.
- **Knowledge**: a persona's own material (texts, PDF, EPUB) in its folder.
- **Writing**: longer texts and stories, chapter by chapter, with a memory of what happened in
  each; exported as Markdown, text, HTML, EPUB or Word.
- **Jobs**: tasks a persona does on its own (daily, weekly, hourly or once), with a note when one is
  done. Each run is a chat: talk on in it, and the task's rules (how short, what form) were for its
  first answer only.
- **Export… and Import…** under + New: a persona as one zip, to pass on. You tick what goes along
  (its picture, its memories, its modes, its LoRA as the file or only a link, knowledge, jobs, its voice);
  what's private or big starts unticked. An imported persona arrives with no rights (no files, no machines),
  its jobs paused, a LoRA by link only downloaded when you say so and checked against its checksum.
  Its voice goes only with a second tick (your own or a made-up voice, and you're responsible for
  it): its clip as a plain WAV (5 to 30 s, 5 MB at most) with the words said in it, which any voice
  server can clone from. On import it's checked again and lands in its voices, its LoRA in its loras.

## slynxart: pictures with your own AI

slynxart paints what you describe, through the picture server slynxsys runs (AI → Pictures: sd-server,
started when needed), without a chat. Start it from the menu (slynx group), from slynxsys → AI → Pictures
(Open slynxart), or with `slynxart`. What you find can be saved as a **look**, for yourself or for a persona:
AIcoveSX then paints with it.

- **Prompt**: what's to be seen.
- **Model**: a picture model of this machine, or another machine's (🖥); as in Defaults: slynxsys → AI → Defaults.
- **Shape**: Wide 1344 × 768, Square 1024 × 1024, Portrait 832 × 1216, Landscape 1216 × 832. The same seed in
  another shape is another picture.
- **Seed**: the dice. Empty: a new one each time. **Keep this seed** puts in the one of the picture you see:
  change a word in the prompt, and the picture stays much the same.
- **Steps** and **CFG**: empty is the model's own, shown in grey (auto: not known from here). More steps: slower,
  finer, up to a point; Turbo models are made for 8 or so. CFG: how strictly it follows the prompt; Turbo
  models want 1, others 4 to 7.
- **Style**: words that go after every prompt, "oil painting, soft light".
- **Looks like**: there when it's for a persona: its looks in words, from its window in AIcoveSX. Save and Save as…
  for it write them back there too.
- **Face fix**: small faces are found and painted again, finer. Only where the server has its face finder
  (slynxsys sets it up for Z-Image when `adetailer/face_yolov8n.safetensors` is among the image models).
- **LoRAs**: small add-ons that teach a model a face or a style, up to six at once. **Add LoRA…** takes a
  .safetensors file. Each has its **trigger word** (put before the prompt by itself) and its **strength** (1.00 as
  trained, 0.50 half, more than 1 too much). **Face** or **Style**: for AIcoveSX. A face goes along only when the
  persona is in the picture, a style always. A LoRA fits one model family only (one made for Z-Image does
  nothing in Qwen-Image); **Doesn't fit this model** says so after painting. Not known when another machine
  painted.
- **Paint** makes one picture, the status line counts the steps. **Stop** stops the server too, the model stays
  loaded. **Again**: the picture you see, with another seed.
- **The earlier pictures** are under the picture, newest first (the wheel, or ← →). A click brings one back, and
  everything it was made with. A right click: **Save picture…**, **Delete** (into the trash). A click on the big
  one opens it in slynxview. They lie in `~/.local/share/slynx/slynxart/pictures`, how each was made beside it as
  .txt; the picture file itself carries no prompt.
- **Looks**: model, shape, steps, CFG, style, face fix and the LoRAs, not the prompt and the seed. **Save as…**
  makes a new one: **For** says whose. **Save** writes the window into the look that's open, **Look ▾** has
  Rename… and Delete…. A persona owns everything its looks use: the LoRAs go into its own folder
  (`looks/<name>.txt` and `loras/`). Yours: `~/.local/share/slynx/looks` and `loras`.
- **In AIcoveSX**: a persona's window → Pictures → Look. Its pictures go into the chat's folder, as always. Looks
  don't go along when a persona is exported.
- It needs sd-server from stable-diffusion.cpp, spring 2026 or newer.

## slynxvoice: a voice tried on any text

slynxvoice says any text you write with a voice, through the voice server slynxsys runs (AI → Voice:
S2 Pro, started when needed). Start it from the menu (slynx group), from slynxsys → AI → Voice
(Open slynxvoice), or with `slynxvoice`. `slynxvoice <folder>` opens a voice (AIcoveSX → a persona
→ Voice → Edit… does that), `slynxvoice <sound file>` takes the file as Other clip…,
`slynxvoice name.voice.zip` imports it. It works on its own; AIcoveSX's voices are simply there
when you have any, and whatever you change for a persona's voice here, AIcoveSX follows at once.

- **Voice**: your own voices first, then your personas' (from AIcoveSX), or any sound file (Other
  clip…: its first 30 s), or ● Record (30 s at most). ▶ plays the clip. **Save** (under the table)
  saves the words and the table into the voice that's open, wherever it lives (a persona's or your
  own); on a clip that isn't a voice yet it's Save as…. **Save as…** makes the clip, its words and
  the table a new voice. **For** says whose: one of your
  own (for anything: narrating a video, a persona later through AIcoveSX → a persona → + New → From
  slynxvoice…) or a persona's. Opened from a persona's voice it starts on that persona, and the name
  is its next free one (Buddy_1 …). It asks whose voice it is; 5 s of clip at least. Your own voices live in ~/.local/share/slynx/voices,
  a folder each (clip.wav and voice.txt, the same as a persona's).
- **Voice ▾** (next to Save as…): **Rename…** (its name and whose voice it is; a persona
  that speaks with it follows), **Delete…** (into the trash), **Export…**, **Import…**.
- **Export…** packs a saved voice into one file, `name.voice.zip` (a zip): its clip, its words and
  its settings for every model, for passing on or keeping (only with "my own or a made-up voice"
  ticked). millerSX shows it with a voice's icon, and a double click imports it into slynxvoice.
  **Import…** takes such a file, any zip with a voice in it, or the voice out of an AIcoveSX persona's zip, as one of your own voices: only the
  clip (5 to 30 s, 5 MB at most, made anew) and its voice.txt are taken, and it has to say whose
  voice it is.
- **Words**: what's said in the clip. The voice clones closer with them. Listen fills them in
  through slynxsys's speech server.
- **The table** (right), every row with what it does beside it. Its heading names the model the
  voice server runs (slynxsys → AI → Voice): the table is that model's. A voice keeps one set per
  model, so switching models loses nothing.
  - **Seed**: the dice. The same number gives the same take again; empty is a new one each time.
    Keep this seed (at the bottom) holds the last take's.
  - **How** the voice puts a text together: **carry on** (the one it starts with: in pieces, each
    hearing the piece before, so it sounds of a piece and stays level), **all at once** (cut only
    where it gets long), **in pieces** (also where the volume turns). It's the voice's own, kept
    with it; AIcoveSX speaks the same way.
  - **The model**: temperature (how daring, up to 3), top-p and top-k (how many likely sounds it
    may pick from), repetition and its window (how hard it avoids sounds it just made, over how
    many: 16 is about 0.75 s), fine detail (sampled: the voice's colour varies, as in Fish Audio's
    own code; safest: always the likeliest, flatter), and the max length of a piece (3000 is about
    2 minutes). Empty is the model's own (S2 Pro in llama.cpp: 0.8, 0.8, 30, 1.1 over 16). S2 Pro
    in llama.cpp as it comes uses only its own; a llama.cpp that takes them from the request is
    needed for these. A model that doesn't take them has them greyed out.
  - **The sound afterwards**, made by slynxvoice for every voice server: speed (0.5 to 2, the voice
    stays the same), loudness (each piece kept at that many LUFS, so the voice doesn't fade away;
    empty is -16, speech level; a piece that starts with a whisper, `[low voice]`, `[volume down]` …
    8 quieter, one with `[shouting]`, `[loud]` … 4 louder, and a sentence that turns the volume
    starts a new piece; 0 leaves the sound as the model made it), the gap between pieces, the
    piece (a long text is cut at a sentence's end after that many characters, which keeps the
    voice from drifting), and denoise (off, light, strong: hiss and hum taken out of the finished
    sound; strong can make the voice sound thin. Off is the default. A clean clip is the better
    cure: clean, about 15 s, and its exact words written down).
  - Each row has a slider and a box; empty is the model's own. **Reset** empties them all, **Fish
    defaults** sets Fish Audio's own (0.7, 0.7, 30, repetition off, window 10). **Save** writes
    the words and the whole table into the voice that's open, as that model's settings
    (its voice.txt: a `[s2-pro]` … section each; the others stay). AIcoveSX speaks
    with them: the same settings, sent the same way, for the model its voice server runs.
- The text goes to the model as How says; a `[pause 2s]` is always silence made by slynxvoice.
- **The text**: yours, as long as you like. **Tags…** (under it) opens the Tags window, a window of
  its own to put wherever you like (next to it, on another screen; it opens again where it was):
  Moods, Speaking, Sounds and Pauses, each folding, with its families (Anger, Sadness, Pace, Laughs
  …) and every tag as a small button; a click puts its tag where the cursor is:
  `[furious]`, `[speaking through tears]`, `[whisper]`, `[inhale]`, `[short pause]`, or your own
  words with Add (`[tired, a bit amused]`). S2 Pro knows the 34 its makers name (all in the window)
  and takes any description besides. A tag colours what follows it, up to the next one; two at once
  at most. Tags go anywhere, in the middle of a sentence too.
  `[pause 2s]` is that much silence (0.1 to 10 s), made by slynxvoice itself.
  Tags belong to the model: S2 Pro takes them anywhere in the sentence; a model that takes none
  gets the text without them (it would say "laughing" out loud), and the Tags window greys them
  out. Pauses work with every model.
- **Generate** says it, and it plays straight away. **Save sound…** keeps it as an MP3 (or a WAV).
  The text and what you chose are still there next time.

### Voices: what goes where, why llama.cpp, and the patch

**What a voice is.** A voice model is the engine: a big file (S2 Pro …) that has learned to
turn text into speech. A voice is what you give it: a clip of 5 to 30 s and the words said in it.
The model listens to the clip and speaks like it, no training needed (cloning). So a voice isn't
tied to one model: models come and go, your voices stay. Next to its clip a voice keeps its
settings, one set per model.

**What goes where.**
- [slynxsys → AI → Voice](page:ai/voice): the voice server and its models (download S2 Pro there).
- slynxvoice: making voices and tuning them. Your own voices, and your personas'.
- AIcoveSX: personas speaking with their voice, with exactly the settings you saved in slynxvoice.

**To start, the way we use it ourselves:**
1. slynxsys → AI → Voice: Download S2 Pro (read Fish Audio's licence first: personal,
   non-commercial use). llama-server is found by itself, or choose it there.
2. slynxvoice: ● Record or Other clip… (5 to 30 s of one voice, clear, no music), Listen fills in
   its words, Generate, tune the table, **Save as…**
3. AIcoveSX → a persona → Voice: + New → From slynxvoice…, pick it, Save. (Or the other way
   round: + New → In slynxvoice…, and Save as… there is for that persona already.)

More when you want it: other voice models in AI → Voice (each its own line, its own settings in
every voice), every knob in the table, Export… and Import… to pass a voice on.

**Why llama.cpp.** One program for every model: the chat and the voice run on the same
llama-server, no Python, on AMD, NVIDIA or only the processor. A new model is a new file, not a new
program. Its voice support is new, though, and will change: some knobs aren't there yet, some
models can't do everything their makers' own code can.

**The patch.** llama.cpp as it comes runs S2 Pro with fixed settings: the table's model knobs do
nothing, and the fine detail of the voice is always the safest, which sounds flat. slynx brings a
patch for that, in two parts: `common.patch` (the server takes the knobs from the request, for any
model) and `s2-pro.patch` (S2 Pro uses them, and its fine detail is sampled as in Fish Audio's own
code). They're in /usr/local/share/slynx/llama/ (or /usr/share/slynx/llama/ from a package). In
llama.cpp's folder:

    git apply /usr/local/share/slynx/llama/common.patch
    git apply /usr/local/share/slynx/llama/s2-pro.patch

then build llama.cpp as its own guide says (docs/build.md, with the flags for your graphics card),
and choose that llama-server in slynxsys → AI → Voice if it isn't the one found. Without the patch
everything still works, with the model's own settings. `git apply --check` first says whether it
fits: llama.cpp changes every day, and when it moves on so far that the patch no longer applies,
a newer slynx brings a new one. Each patch says at its top which llama.cpp it was made for.
