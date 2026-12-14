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
grab), To workspace, Always on top (the pin), On every workspace, Add to a bar…, Close.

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
  Set default, archives (Extract here, Extract to…, Compress…), Compare two (the older one first;
  in our own window Swap sides and Save as .diff…), Checksums, Copy path, Open terminal here,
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
Compare again, or one column again, and the marks go. File → Quit (Ctrl+Q) closes the window, as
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
itself (servers lock you out): fix the password, then Refresh.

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

## slynxsaver: the screensaver

When you leave the machine alone (Screensaver after, in [slynxsys → System → Power](page:system/power);
off as it comes), it shows what you picked in [slynxsys → Programs → slynxsaver](page:desktop/programs/slynxsaver):

- The slynx clock: hours and minutes on two cards that flip at every minute, in the theme's colours.
  The background (the theme's or the desktop), the cards (the surface or one of the theme's three
  colours) and the digits (Automatic: whichever stands out best) are yours to pick.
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
in [slynxsys → AI](page:ai/models), AIcoveSX starts and stops them; nothing starts by itself, except
the jobs you give a persona.

- **Personas** on the left, each with its own character, settings and chats, the chat on the
  right, the answer word by word as the model writes it.
- **Tools** a persona may use if you let it: web search, pictures.
- **Voice**: answers read out loud.
- **Knowledge**: a persona's own material (texts, PDF, EPUB) in its folder.
- **Writing**: longer texts and stories, chapter by chapter, with a memory of what happened in
  each; exported as Markdown, text, HTML, EPUB or Word.
- **Jobs**: tasks a persona does on its own (daily, weekly, hourly or once), with a note when one is
  done.
