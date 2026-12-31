# Changes

The downloads, with the full lists, are on the
[releases page](https://github.com/overcatbe/slynx/releases).

## 0.7.0

### New

- slynxnews: news from RSS & Atom feeds as cards, by categories, with a search & votes: ▲ more, ▼ less from a medium in a category. Fetched on this computer, every 3 hours by cron. Off at first, slynxsys → Programs → slynxnews switches it on. There: the categories, their links on or off, the votes, new links, how many articles per category are kept (100). ★ on a card puts an article into the archive, a tab of its own with the categories: it stays there, whatever is fetched. The list is feeds.json in ~/.local/share/slynx/news.
- AIcoveSX: slynxnews, a switch below the chat's field and a check in jobs. The persona searches the collected news by words, category & days, gets all short texts found (the best voted media first, as many as fit) and opens their links. Off at first. Below the answer: "Read: …" & "Not read: …" with each link, "Read: nothing" when it opened no page. The list of the last search stays in its view while the switch is on.
- AIcoveSX: without a search server (SearXNG) no web search is offered to a persona, it opens only links from slynxnews and from the user. Before, every search ended in an error.
- AIcoveSX, jobs: a page that couldn't be read isn't opened again in the same run, and under the answer AIcoveSX itself lists the links that were read and those that weren't: "Read: …", "Not read: …". After three requests for such a link or for one the model made up, it has to answer. Before, such a job could go on without end.
- AIcoveSX: a long chat with much knowledge or a list of slynxnews isn't summed up again with every message.
- AIcoveSX: the voice cues are in the prompt only when Voice is on in the chat. Before, a persona with Sound tags was always told its answers are read aloud.
- Workspaces: Ctrl+Alt+← →, the wheel on the desktop & on slynxbar go from the last workspace to the first & back. Before, they stopped at the ends.
- slynxnews: categories are added & deleted in its settings, a link's Edit window shows its categories & deletes the link. Links left without a category go to General.

### Fixed

- slynx-keyring: its question comes to the front when a program needs a password. Before, it could stay hidden behind another window, the program waited.
- slynxnews: articles of a category that is no longer in the list don't stay under All for good.
- AIcoveSX: a chat in which a persona has read mails stays without Web, also when its access to the mails is taken away. A new chat has Web as usual.
- AIcoveSX: the files for comparing an old & a new text are in the persona's folder, no longer in a temporary one.
- slynxsys, WireGuard: a tunnel's file is written whole or not at all.
- slynxtraffic says so when the guard is on, but can't start at boot, & why.
- Slackware: slynx's lines for the boot come before an "exit" at the end of rc.local. Before, they stood below it & never ran.
- slynxsys: a rule an administrator made for a Firefox extension is left as it is. Before, Block replaced it.
- slynxedit: Delete & Sort in Columns are fast while two long files are compared.
- Menu: 'single quotes' in a program's command are read as a shell reads them.
- Menu: a file's name never becomes a part of a shell command (sh -c "… %f").
- Menu: Windows programs that Wine puts there start. Before, a backslash or a space in their path was read wrong.
- slynxsys, Touchpad: tap to click, natural scrolling & speed work with the driver synaptics, Slackware's default, too. Before, only with libinput. The touchpad keeps its values until the first Apply.
- slynxsys: Firefox's extensions & saved passwords are found in ~/.config/mozilla/firefox too, the place of new profiles since Firefox 147. Before, only in ~/.mozilla.
- Laptops with two batteries: both count together, in slynx-power, slynxbar, slynxlock, slynxcontrol & slynxsys. Before, only the first one, slynx could sleep too early.
- slynxcontrol: a wireless mouse's battery isn't taken for the computer's.
- slynxcal: invitations from Outlook in another time zone get the right hour. Before, its names for the zones (Eastern Standard Time) weren't known, the hour was taken as it stood there.
- slynxsys, Updates on a Slackware release (15.0): waiting patches & security fixes are shown. Before, the packages of the first day counted as newer, an update would have gone back to them.
- Slackware: the package & meson install no longer write into rc.local & rc.local_shutdown. The lines come when the traffic guard, the charge limit or slynx-net is switched on at boot in slynxsys. Lines that are there already stay.
- slynx builds on Slackware 15.0 again. Before, AIchatSX needed glibc 2.36 (arc4random).
- AIcoveSX: web pages up to 20 MB are read. Before, only up to 3 MB, the front page of CNN was too big.
- slynxsys, AI: a server built with -DGGML_CUDA=1 is shown as CUDA, as with =ON. The same for Vulkan and ROCm. Before, as CPU (random_guy).
- NVIDIA: cards are recognised more easily, load, temperature & memory may be missing. Before, one missing value & the card wasn't shown.
- slynxsys, AI: whisper.cpp & stable-diffusion.cpp are found in the same places as llama.cpp, also in folders with a version in the name (random_guy). Before, only in ~/src, ~ & /opt.
- slynxsys, AI: of several versions of llama.cpp, whisper.cpp or stable-diffusion.cpp the newest is taken. Before, the first by name.
- AIcoveSX, jobs: a crontab that can't be read is left as it is. Before, all other lines in it could be lost.
- slynxterm: long lines flow when the window changes its width, in the scrollback too. Wider: a line broken by slynxterm comes together again; narrower: it is broken anew. Before, it stayed broken or was cut off (SCerovec).
- slynxterm: a long line that goes on over several rows is copied as one line, after a change of the width too.
- slynxterm: a selection stays on its text when the scrollback is full and output goes on. Before, it moved down line by line.
- Programs & contacts are sorted alphabetically, capitals no longer come first. slynxnav, Show all: each category is one list from A to Z.

## 0.6.2

### New

- AIcoveSX, AIchatSX: the pictures of Ada, Balthazar, Buddy & Scotty in the theme's colours. In ~/AIcoveSX the old pictures are replaced once, only if unchanged. Other pictures keep their colours.
- slynxshot: Frame, a rectangle with only its border, 2 px, in the chosen colour. The window is as wide as its tools need in every language.
- slynxcal, Repeats: every 1 to 999 days, weeks, months or years. Before, only every day, week, month or year.
- slynxcal: 12 hours (slynxbar's clock) counts for its times too, 2:00 PM. Both ways of writing are understood: 14:00, 2:00 PM, 2pm.
- slynxcal: a category for each date, categories used before are suggested. A list's window shows & finds them. Saved as CATEGORIES, as other calendars do.
- slynxcal: a reminder for each date, one notification the given number of days before, one on the day itself. Each is gone at midnight at the latest. slynxbar checks once a day, nothing else runs.
- slynxcal, Birthdays (contacts): right click, Reminder…, one reminder for all of them. Off at first.

### Fixed

- slynxedit, Columns: Ctrl+V after Copy or Cut inserts the block at the rectangle's first line. Before, with All lines or a rectangle drawn from the bottom up, at the line where the mouse was pressed, one or more lines too low (SCerovec).
- slynxterm, Copy on select: a click during which the mouse slips a little stays a click, an empty selection copies nothing. Before, both replaced what was copied in another program.
- slynxshot: Back opens the first window again, with area, pointer & delay. Before, the program ended.
- slynxclip keeps the newest copy when a program copies twice in a row. Before, the clipboard could be empty after that program was closed.
- slynxedit, Columns: the Paste button inserts the block where the text was clicked, as Ctrl+V. Numbers typed into the bar after the click count instead. Before, the button used only the numbers, with All lines always from line 1.
- slynxedit: typing, Enter or Paste over a selection is one step, one Ctrl+Z brings the text back. Before, the first Ctrl+Z left the place empty.
- --help opens the program's Handbook page in slynxsys, in every slynx program with a page there. Before, some programs printed a text, others ignored --help, slynxedit opened a file of that name.
- slynxedit refuses unknown options.
- slynx-keyring: a call with values of a wrong type is refused. Before, a program could crash the keyring with it. The agents for polkit & NetworkManager check their calls too.
- slynxsys → AI → Defaults, Stop when idle: a chat model that answers another program isn't stopped. Before, only slynx's own programs counted.
- Texts: millerX is out of millerSX's About & the settings of millerSX.
- 32 bit: the wallpaper in the theme's colours follows when only the focus colour changes.
- slynxlock: when another program claims to be the lock (the X selection _SLYNX_LOCK_ONE) and the screen isn't locked after 2.5 seconds, slynxlock locks it. Before, it ended without a message and the screen stayed open.
- slynx-power: waits up to 4 seconds for the lock before sleep, before 2. When another program claimed to be the lock, the computer slept first and locked only after waking.
- slynxsys → AI → Defaults, Models on this machine, Auto: the memory of the card the servers are built for, a graphics card before the GPU in the processor. Before, with an AMD processor & an NVIDIA card the borrowed memory of the processor's GPU counted, too many models were loaded and pictures failed. Up to 8 GB: one model at a time. More: together when model files, context & a reserve fit; estimated, no longer measured at the start. The page shows what Auto does here.
- AIcoveSX, a persona's window: with a language file loaded (US English, German, Greek, Spanish) the left column had no fields; a row without a name showed the file's header instead. Since 0.4.0.
- Every program: an empty text is never translated any more, the header of a language file can't show up in a window.
- Languages: the files are de_DE, el_GR, en_GB, en_US, es_ES. Before: de, el, es, and English (UK) without a file. A language chosen before stays. Other countries get their language's file (Austria de_DE).
- Languages: missing texts translated, wrong ones repaired, letters of other alphabets removed (Greek, Wienerisch). The build stops at such a letter, at a missing text, a lost tab or line end.
- Fun languages: a missing, wrong or damaged text appears in English (UK), a language whose file is gone too.
- Greek: a few long texts were cut off at the end (the menu editor, Monitor, Sensors, Ports, Holidays, slynxmail's Spam list).
- Texts that stayed English in every language: the program categories in slynxsys (slynxbar, slynxcontrol, slynxnav), the battery in slynxcontrol, the state of the SlackBuilds, Theme colours.
- AIchatSX: in every language, before English only. Room names, messages & what the agents read stay as they are.
- slynxcal: the buttons under the day are as wide as their texts.
- AIcoveSX: after a picture the voice & the chat model start by themselves, and an answer with a picture inside goes on. Before, on a card with room for one model at a time, both were refused because the picture server still counted as busy.
- slynxsys → AI → Voice: Audio part (mmproj), on the graphics card or in RAM. Auto: RAM on cards up to 8 GB. Before, S2 Pro was always completely on the card, 8 GB were too small and there was no voice. Its context is fixed at 4096, before the server took what was free. The estimate counts the memory for the voice clip.
- AIcoveSX: the voice server makes room as soon as the sound is saved; the chat model loads while you listen, before only after the sound's end.
- AIcoveSX: the end of a spoken answer read the sound's file name from memory already freed: a crash or a wrong file name was possible.
- AIcoveSX: Stop, and the next spoken answer, end the sound that plays. Before, the player went on and two answers could sound at once.
- AIcoveSX: an answer's sound is kept with its ▶ as soon as it is made. Before, after Stop or a next spoken answer the ▶ was missing.
- slynxvoice: a second sound started while one plays has its Stop button.
- One at a time: a server that runs on the processor takes no graphics memory, so the chat model stays loaded beside it.
- slynxsys → AI → Defaults, Auto on cards over 8 GB: servers that aren't needed are stopped when that makes room. Before, a busy one was waited for.
- AIcoveSX: a message sent while the chat model loads again waits for it. Before, "No model runs." and the message was back in the field.
- AIcoveSX, slynxvoice: sounds are played with ffplay (ffmpeg); mpv when ffplay isn't there.
- Root password window: a line shows which program asks, "Asked by: PROGRAM". A program outside the system's folders appears with its path, one that hides its file as ? with its process number.
- slynxmail: a server's line longer than 16 MB ends the connection. Before, an endless line filled the memory.
- slynxmail: the folder for opened attachments is always a new one with a random name. Before, without XDG_RUNTIME_DIR, a folder another user had prepared in /tmp was used.
- slynxmail: \ codes in a mail's CSS are read as a browser reads them before addresses are removed, image-set() is removed too. Before, only the page's own rules (Content-Security-Policy) stopped such an address.
- slynxmail, slynxcal, AIcoveSX: requests to the running program are taken from & sent to the same user only. Before, without XDG_RUNTIME_DIR, another user could answer in its place.
- slynxnote: only its owner can read the file with the last 50 notifications.
- slynxsaver: its temporary file is a new one with a random name.
- AIcoveSX, AIchatSX: long dashes in what an AI persona writes stay as they are, in chats, Writing & files; the tick under Never write is gone. Before, a persona couldn't change a line of its own with such a dash in a file: the text wasn't found.
- slynxnote: a notification's time goes on while the computer sleeps. Before, it stood still.

## 0.6.1

### New

- slynxedit, AI mode: personas with a local model write & check too. The pencil on a persona's message sends the file in front, or only its selected lines, to the model, the answer becomes a proposal in the second column. The eye sends the proposed changes. In a talk, personas read the file in front. A file that doesn't fit into the model's context is reported.
- AIcoveSX: Ada, a persona for code. Personas new in a version of slynx are copied once into an existing ~/AIcoveSX as well, a deleted one stays deleted.
- slynxedit, AI mode: a right click on a proposed change: Take, Edit…, Dismiss. In the chat, Stop all ends a persona's answer, the model & the helpers marked for it.
- slynxedit: block comment around the selection on or off, Ctrl+* or Ctrl+? (Ctrl+Shift+/ on a US keyboard). The bottom line shows the number of selected lines.
- slynxbar, Lock keys: one icon in two halves, Caps Lock & Num Lock, each lit when on. Before, two icons.
- AIcoveSX: the tooltip of Writing says what the window is for: articles, blogs, stories.

## 0.6.0

### New

- slynxedit, AI mode (button & View menu, shown when claude, agy, codex or llama-server is installed): Claude, agy or Codex propose changes to the open files in a second column, also with slynxedit --suggest FILE NEW BASE. Each change: Take, the whole change or only the lines selected, Edit…, Dismiss. The file itself changes only by Take, lines typed meanwhile stay.
- slynxedit, AI mode: a chat at the right, AIchatSX with one room for this window, on this machine only. Invite… calls in running sessions, starts Claude, agy or Codex in the project folder, or adds a persona. On each message of a session: a pencil to request a proposal, an eye to request a check. The sessions read files as they stand in the editor. View, Chat hides the column.
- AIcoveSX, Writing: changes by whole sentences. The chapter shows the new one, its changed words in the accent colour, a click shows the old one, another the new one. Right click: Take the new, Keep the old, Edit…. Without a mouse: Alt with the arrows, Enter, Delete. Before, words were struck through & hard to read.
- AIcoveSX, Writing: Edit… on a change opens the version shown, the whole sentence, in a window with several lines. Before, a field of one line.
- AIcoveSX, Writing: the chapters & the right panel are as wide as you drag them, the widths are kept. Ctrl+B or a double click hides or shows the chapters.
- AIcoveSX, AIchatSX: long dashes in what an AI persona writes become short ones. Never write: Long dashes, a short one instead, on at first.
- AIchatSX: files dragged onto the window go with the next line, up to 8. Pictures appear in the chat, also on linked machines; the sessions get the paths.
- slynxedit, Columns: Ctrl+C and Ctrl+X take the rectangle, Ctrl+V inserts the block, each row at the same column, or Paste at the column and line given (SCerovec).
- slynxsys → Programs → slynxedit: Colours from, the theme or slynxterm. Before, this was a setting of slynxterm.
- slynxart: the time elapsed, beside the steps while painting, beside the seed for each finished picture.
- slynxart, Metadata: prompt, settings & time inside the picture file, for programs that read them. Off by default.
- slynxcal, a new date: a button beside Day & Last day opens a month to pick from. 14.3.2027 & 14/3/2027 are understood too, a day that doesn't exist is red while typing. Before, a wrong day was only refused by Save.
- millerSX, Gallery: Ctrl+wheel makes the pictures larger or smaller, up to 256 pixels. The size is kept for all folders.
- slynxbar: a window button dragged onto a workspace's number moves the window there, a grouped one all its windows (SCerovec).
- slynxlock: locked by hand (Super+L), the screensaver covers the lock screen at once, if one is set. slynxsys → System → Power: Screensaver at once when locked by hand, on by default (SCerovec).
- slynxsys, slynxbar, slynxnav & slynxcontrol: an open section in the list of programs shows all its rows & scrolls with a normal scroll bar. Before, a small window had room for one row.

### Fixed

- slynxart, AIcoveSX, AIchatSX: the text sd-server writes into a picture is taken out before saving. Before, pictures with Z-Image & Qwen-Image contained its script, with the folder paths of the models & LoRAs, the user's name in them. Pictures painted earlier keep that text.
- slynxlock covers the whole screen. Before, 4 pixels at the left & top showed the desktop.
- slynxlock: Super+L held down for longer locks too. Before, several slynxlocks started & blocked each other.
- millerSX, choosing a file for a program: a file selected in the preview is sent too, with Open, Enter or a double click.
- slynxedit, Columns: after a button Ctrl+Z works at once. Before, a click into the text was needed.
- slynxedit, Compare started with the button dims the lines of the other half, in place of the line through them.
- AIcoveSX, Writing: empty lines between paragraphs that a model leaves out are no change any more.
- AIcoveSX, Writing: Ctrl+Z after Take the new or Keep the old brings the change back. Before, the old words came back beside the new ones.
- AIcoveSX, Writing: copying gives the chapter's text. Before, old & new words of a waiting change together.
- slynxcal in Greek: the months stand as Απρίλιος, before as Απριλίου. In Spanish Saturday is sá, before only s.
- Building: no warnings with -O3.

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.9

### New

- AIchatSX on the phone: the chat as a web page, through WireGuard only, for paired phones. slynxsys → AI → AIchatSX: switch, network, Pair phone… with a QR code, list of paired phones. Off by default. Needs OpenSSL (libssl).
- AIchatSX: your line waits 2 seconds before it is sent, Esc brings it back into the input line.
- AIcoveSX, jobs: Post the result in AIchatSX. The answer & its pictures appear in Main, also on linked machines & the phone. Off by default.
- AIchatSX: linked machines show each other's avatars, without copying files. Both need this version.
- slynxbar: separators, slynxsys → Programs → slynxbar → Add separator.
- slynx-wm: two new tiling shapes, "2/1" (2 left, 1 right) & "1/2" (1 left, 2 right): slynxsys → Appearance → Workspaces.
- slynx-wm: a window dragged to the left or right edge of the screen and held there goes to the next workspace: slynxsys → Appearance → Workspaces, "Dragging a window to the screen edge changes workspace". Off by default.
- slynxedit, Text menu: Find, Find and replace, Find in the folder, Go to line, Duplicate lines, each with its key.
- slynxedit: Join lines (Ctrl+J), Upper case (Ctrl+U), Lower case (Ctrl+L), Capitalize (Ctrl+Alt+U) (random_guy).
- slynxsys → slynxnav, Your menu: Rename… & Icon… for a program, with a right click (random_guy).
- F11: full screen in every slynx program, on any desktop. Esc leaves it, except in slynxterm.
- Ctrl+Shift+U in every text field but passwords: a character by its Unicode number, b0 & Space for °. Keyboards that write special characters this way work in slynx too (SCerovec).
- slynxedit: Save all (Ctrl+Shift+A), Terminal window in the file's folder (Ctrl+T). Ctrl+D & Ctrl+. with a part of a line selected duplicate that part (SCerovec).
- slynxedit, View menu: Full screen, Line numbers, Wrap long lines, Spaces and tabs, Indentation lines, Column view, Folder, Terminal.
- slynxedit: blocks can be closed, with the triangle beside the line number or View → Close all blocks. By the brackets in C, CSS, JavaScript, PHP, JSON, Rust, Go, by the indentation in Python, YAML, HTML, shell, Lua, Perl, SQL (random_guy).
- slynxedit: vertical indentation lines, in View or for good in slynxsys → slynxedit (random_guy).
- slynxedit: Indent & Remove indentation, for the selected lines or the whole file, by the brackets: C, CSS, JavaScript, PHP, JSON, Rust, Go.
- slynxsys → slynxedit: suggestions accepted with →, Tab or both; line numbers & auto-indent on or off (random_guy).
- slynxsys → slynxedit → Keys: every command can have its own keys, e.g. Ctrl+D for Comment on or off (random_guy, SCerovec).
- slynxedit: Text → Columns… (Ctrl+Shift+B), a rectangle by its columns & lines: Copy, Cut, Delete, Sort, Insert before. The mouse sets it while the bar is open (SCerovec).
- slynxedit, Find: wildcards, regular expressions (also in Replace, with \1), all open files, selection only (SCerovec).

### Fixed

- Menus: with a mouse button held down, the colour follows the mouse, also into submenus; letting go chooses that entry.
- slynxlock: the screensaver also starts when the screen was locked by hand, after its usual time. Until now only when the screen locked on its own (SCerovec).
- slynx-wm: a keyboard plugged in later, or back after sleep, had the layout & repeat rate X gives it (US, slow), a mouse or touchpad no speed. The new device now gets your settings (SCerovec).
- slynx-wm: Super+D left a window open when there were several (nocreazexy80).
- slynx-wm: Esc while dragging a maximised window left it oversized & no longer maximised.
- slynx-wm: could crash when a window on a tiled workspace closed while it was being dragged.
- slynxedit: line numbers no longer run into the status line (brobr); the status line follows the cursor.
- slynxedit: Alt+↓ with the last lines selected could put the cursor behind the end of the file.
- AIcoveSX: jobs of an imported persona are always paused. A job file with a line like "PAUSED: no" started on its own.
- slynxedit, column view: Ctrl+N in the right column opens the new file there.
- slynxbar: Menu is always first & Open windows last on the left side. Programs added with "Add to a bar…" or ticked in the list ended up on the right edge. Existing bars are corrected automatically.
- No gcc warnings with -O2 (brobr).

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.8

### New

- slynxsys, System → User: picture, full name, room, phone numbers, shell, password, groups, password & account expiry.
- slynxsys, System → Input: cursor theme & size (nocreazexy80).
- AIchatSX: right-click a persona's checkbox or message → Message… inserts @name@machine into the input line.
- AIchatSX: avatars, otherwise the first letter of the name. Personas use their picture from AIcoveSX.

### Changed

- AIchatSX: new participants get the free colour with the largest visual distance to those in use. Colours were random before & could be nearly identical.

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.7

### New

- slynx-net: slynx's own network manager, without GLib. Cable, Wi-Fi, OpenVPN, WireGuard, DNS for each domain. Off by default: slynxsys → Network → Network service switches between NetworkManager and slynx-net. Experimental.
- slynxsys, Network: all OpenVPN options in one window, with slynx-net. Certificates show their owner & end date. HTTP & SOCKS proxies, keys with a password.
- AIchatSX: rooms, one tab each, the same on all linked machines. A session reads & writes only in the room you put it into. All machines need this version.
- AIchatSX: Machines button, opens slynxsys → AI → Machines.
- AIchatSX: right-click a persona's checkbox or message → Picture… starts a picture order in the input line.
- AIchatSX: an icon in a picture's corner saves the picture.
- AIchatSX: Personas button, lists the personas of all linked machines. @name@machine calls only that one.
- AIchatSX: Wake only when called (slynxsys → AI → AIchatSX), off by default. A session is woken by your lines, its @name or an order, not by every line of the others.
- slynx-power: closing the lid can shut down. Opening it again within 10 seconds cancels. Set under slynxsys → System → Power.

### Changed

- AIchatSX: your picture order starts the picture server chosen in slynxsys → AI → Defaults, also on another machine. Sessions & personas only use one that is running.
- AIchatSX: personas know that they can order a picture: ask in your own words.
- AIchatSX: 2 pictures a minute from each session or persona. Pictures you ask for don't count.
- AIchatSX: Clear & Close room also delete the picture files.
- AIchatSX: Clear works on all linked machines. A machine that links later takes over Pause & Clear.
- AIchatSX: the window is in English only. The settings page stays translated.

### Fixed

- A program could stand still while another one it had started was running (seen in AIchatSX with two pictures in a row).
- On a fresh install a theme could not be used, mouse & keyboard settings were not saved: ~/.config/slynx was missing (SCerovec).
- AIchatSX: the answer or picture of a persona could still land in a room that was cleared meanwhile.
- AIchatSX: "@name@machine picture: …" was painted by nobody when that name was a session there, not a persona.
- AIchatSX: "@name picture: …" on one line was not taken as a picture order.
- AIchatSX: an agent outside slynxterm got a new session for every command.
- slynxterm: takes orders only from the aichatsx installed with it, not from any program of that name.
- slynx-power, bar, Power page: a laptop whose firmware misses the charger (seen on an HP OMEN 16) counted as on battery, and locked & slept after the battery's times. Also with a full battery.
- slynxsys, Hardware on ARM: processor model, speed, temperature & graphics were empty, a board's flash counted as a disk (SCerovec, Rock 5B).
- slynxsys, Hardware: the maximum speed is the fastest core's, not the first core's.
- slynx-clean removes what slynx-net wrote.

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.6

### New

- millerSX: mark files by dragging a selection frame from empty space, or Shift+drag a range across columns, Gallery, and Details (Ctrl adds to existing marks, click on empty space clears marks, Esc cancels and restores previous marks; dragging files stays unchanged).
- millerSX, slynxedit, text fields, lists: dragging past the top or bottom edge autoscrolls continuously, faster further out.
- millerSX: long lines in the text preview wrap.
- slynxedit: save root-owned files through slynx-roothelper with the root password. Access stays scoped to that single file until the tab closes or 5 minutes pass without saving.
- AIchatSX: open slynxterm windows appear automatically. Ticking a session calls the foreground agent into the room (shell-only terminals are skipped). Waiting sessions reconnect automatically when AIchatSX restarts.
- AIchatSX: any CLI agent can join with `aichatsx --wait [NAME]`.
- AIchatSX: sessions on linked machines appear as `name@machine`; ticking enables and calls them remotely. Both machines require 0.5.6.
- AIchatSX: direct orders type straight into the target's slynxterm, locally and from linked machines. Previous order restrictions are removed: link only trusted machines.
- AIchatSX: post image files with `aichatsx --picture FILE`, or paint through a running picture server with `picture: ...`. Personas can call each other with `@name` and read recent room messages uncut without command filtering.
- AIcoveSX: the persona read blocklist is editable via `File access…` on the top bar or `~/AIcoveSX/access.txt`. The full previous blocklist ships as the editable default and migrates once into existing files.
- AIcoveSX: executables, hidden files, and AIcoveSX config files can now be written after explicit confirmation, with a warning in the prompt.
- AIcoveSX: new `Own folder only` file-access mode lets a persona read its own folder and chats, and write to `knowledge/` and `notes/` after confirmation.

### Fixed

- slynxedit: out-of-bounds read when a selection was dragged above the text with line wrap on.

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.5

### Fixed

- slynxnav, Ctrl+Alt+Delete: Restart, Shut down, Suspend, Hibernate work with systemd too (Manjaro, Arch, Fedora, Debian). If one is refused, a message says why.
- slynxsys → Appearance → Language & locale: the locale is picked from a list, no longer typed.
- slynxsys, slynx speaks: English set before 0.5.4 is shown as English (UK), not as "As the locale".

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.4

### New

- AIchatSX: a shared chat window for Claude Code, Antigravity (Gemini) & AIcoveSX personas, on one machine or several. Nobody takes part without your tick.
- AIcoveSX: a persona with access to files looks at pictures in the allowed folders by itself, with a model with eyes. The chat shows what it looks at.
- slynxnav: the whole menu in any order: programs, categories, slynxsys, Run… to Shut down, Show all, Nav settings… are one list in slynxsys → Programs → slynxnav (SCerovec). The menu's own rows can't be removed.
- slynxnav: separators, right click → Add separator, also inside a category (random_guy).
- slynxnav: slynx's own programs are in the menu from the start, in the category slynx. A new one, as AIchatSX now, goes there by itself; one taken out or moved stays that way.
- Languages: English (UK) (`en_GB`) and English (US) (`en_US`); Auto picks `en_US` for `en_US` locales, and "Dates: In slynx's language" falls back to an installed locale for every language.
- millerSX: Space or Insert marks & goes one down, + and - mark and unmark by name (*.jpg), * turns the marks round, as in Midnight Commander (SCerovec). A bar at the edge shows what is marked; the marks stay while moving in the column.
- Do not disturb: a bell for slynxbar (off as it comes), a switch in slynxcontrol; for 1 hour, until the morning, or while a window is fullscreen. Critical notifications still show, the history keeps all.
- slynxsys → System → Printers: lists CUPS printers, sets the default printer, sends a test page, manages the print queue & opens CUPS (`localhost:631`).
- Two Christmas wallpapers in the colours of every theme: christmas.svg, the lynx in the snow, and bethlehem.svg, the three wise men on their way to the stable (slynxsys → Appearance → Desktop → Wallpaper). Merry Christmas!
- Scale: 0.5×, 0.75×, for large monitors with few pixels per inch.

### Fixed

- slynxcal: no crash when an imported calendar's list can't be made (disk full, folder not writable).
- Everything was too large on ordinary monitors (2560×1080): slynx didn't know the monitor's DPI. The sizes are for 96 DPI now, and Scale on Auto goes by the monitor's DPI (125 is 1× on a laptop's panel): letters, icons, gaps, columns. A sharp panel gets larger letters than before; Scale 1× in slynxsys → Appearance → Screen keeps them small.
- Scale on Auto: 1× on a monitor that reports centimetres as millimetres. Before, everything was up to 3× as large.
- Scale for other programs (slynxsys → Appearance → Screen → Other programs): Off by default, or Same as slynx / 0.5× to 2× (Xft/DPI for GTK, Qt & browsers).
- slynxsys, slynxmedia, AIcoveSX's Writing open at the size their pages need, at most 90 % of the monitor. No window opens larger than the monitor.
- Every gap has a size of its own (rows, labels, buttons, controls, headings, page edge, columns), all from Padding & Spacing.
- Every size is in pt & follows the normal font, in every program: gaps, ticks, switches, arrows, icons, fields, columns, title bars, windows. Drawn for 11 pt. Only borders, hairlines & corners are px; the on-screen keyboard & the touch handle go by the scale alone. slynxbar's Size, millerSX's columns & the gap between zones are set in pt.
- slynxsys → Appearance → Language & locale: the time zone is picked from a list, no longer typed. Every dropdown with 20 items or more has a search field when open.
- slynxvoice: the settings scroll when the window is too low for them. slynxsys → Power: the battery's health has a row of its own.
- The lines of arrows, ×, the magnifier & the title bar's buttons are as thick as the icon is large, alike in every program. The gap between zones follows a new font or scale at once.
- A changed terminal font shows at once in the preview in slynxsys, in slynxedit, millerSX's preview, AIcoveSX's log.
- slynxsvg, slynxdisk, slynxcal & Send by Bluetooth no longer open too large at a scale over 1×.
- Fonts in px grow with the scale, as those in pt; slynxsys → Appearance → Fonts → px without the scale for bitmap fonts. The small font always follows the normal one.
- slynxsys: choices that belong together (pt, px) stay on one line; the font sample has a box of its own.
- slynxbar: the clock's digits stand still in a font whose digits aren't equally wide (SCerovec).
- slynxbar's clock: seconds are a tick of their own, with the time alone or with the date (emidevices, random_guy).
- slynxbar: a workspace with windows is bright, with a line under its number (random_guy).
- slynxsys → System → Power: dimming is hidden without a backlight, where nothing could be dimmed. Dim to is beside the brightness, "More" is Power button & sleep (random_guy).
- The date in slynxbar & slynxcontrol follows the locale for dates: its language, day or month first. Before, always English, day first (emidevices, random_guy).
- slynxsys by keyboard: ↑ ↓ no longer stop after one step in the second column, → goes into it, ← back; areas with one have a ›. ↑ ↓ scroll a page, in every slynx program (emidevices).
- slynxedit by keyboard: ↑ ↓ move in the folder, Enter opens. Before, every step opened a file (emidevices).
- AIcoveSX: a picture in the chat no longer counts as hundreds of thousands of tokens when a tool (web search, files) is used in the same answer; the persona stopped using its tools too early.
- slynxsys → Programs → slynxnav: "Your menu" gets taller when a category opens, instead of scrolling in a small box.
- Search fields: the magnifier no longer covers the text at a scale under 1×.
- millerSX: with one file marked and another one current, Delete & Rename took the current one.
- slynxsys → AI → Chat, a model's settings: other options are no longer cut when saved, up to 4094 characters. Longer ones stay in the file as they are, with a message.
- slynxsys, VPN settings: very long ones are no longer cut when saved.
- Checks for full buffers, missing memory & a missing /dev/null in slynx-wm, slynxsys, millerSX, AIcoveSX, slynx-roothelper.

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.3

### New

- slynxbar, slynxsys → Appearance → Screen: colour temperature by hand, 2500 to 6500 K, as a widget for the bar (off as it comes) & a slider.
- slynxsys → Appearance → Language & locale: the computer's time zone.

### Fixed

- AIcoveSX: a picture attached, pasted or dropped reaches the model again. The persona said that it can't see pictures, also with a model with eyes. A picture that can't be read is said in the chat.

### Tested with

- The AI servers' versions are those of 0.5.1.

## 0.5.2

### New

- Icons for Betterbird & Torguard, Torguard's in the tray is dim while there is no VPN (random_guy).
- slynx-wm: maximised windows without their title bar: slynxsys → Appearance → Screen, Hide title bar when maximised, off by default (SCerovec).

### Fixed

- slynxnote: tray icons of Qt5 programs that use the old tray way are shown again, their notifications sit beside the icon (random_guy).
- slynxsys → Appearance → Screen: a monitor plugged in or pulled out while the page is open shows up there by itself (emidevices). Revert puts moved monitors back.
- Handbook: the llama.cpp patches & the keyring's PAM lines with the package's paths (SCerovec).

### Tested with

- Monitors: virtual ones only.
- AI servers: nothing changed there, the versions are those of 0.5.1.

## 0.5.1

### New

- slynx-wm: a monitor plugged in while slynx runs is switched on, one pulled out is switched off (emidevices).
- slynxsys → AI → Check: Tested versions, a text with the servers' versions this slynx was tested with, their addresses, the commands that build them.
- slynxsys → AI → Check: a failed check says why (server too old, not enough graphics memory, a model file is missing …), its log is a row icon.

### Changed

- The scale is no longer part of the theme: `~/.config/slynx/display`. The one set before is taken over (emidevices).
- slynxsys → Documentation: all Handbook pages in a second column; the programs on the first page have more space, a page's icon is bigger.

### Fixed

- slynxbar: window & launcher icons are freed again. Until now each changed window title loaded them anew & kept the old ones, until the graphics memory was full & the desktop stuttered (SCerovec).
- slynxsys → Appearance → Screen: a monitor that's off is shown beside the others, can be switched on again (emidevices).
- slynxsys → AI: a server older than the tested one is red, for llama.cpp, stable-diffusion.cpp, whisper.cpp, Voice. Until now an old source folder wasn't recognised (SCerovec).
- slynxsys → AI → Check: what isn't installed no longer counts as failed.
- slynxsys → AI → Check: all AI servers of this machine are stopped before each check, so the memory is free. One in the middle of its work isn't: "busy".
- Stop all ends a running AI check too; the check's own Stop button is gone.
- AIcoveSX: an answer that reaches its length limit in the middle of a tool call (a picture, a search) says so, no longer the server's JSON error.
- AIcoveSX: Answer again after picking another model: that model is started & answers. Until now the old one answered.
- AIcoveSX, pictures: a server that ends while starting is started again, 3 times at most; one that is painting for somebody else is waited for, with the place in its queue. No picture: the chat says why.
- AIcoveSX: Stop works while a picture is waited for or painted.
- AIcoveSX: an answer is saved before its picture is made.
- slynxview & every program that shows an SVG: a file with a colour gradient to an absurd coordinate no longer ends it.
- slynxmail, As HTML: "<9" & the like is text, as in a browser, not a tag.
- slynxcal, slynxmail: absurdly large numbers in a calendar file or a server's date no longer make a wrong date.
- slynxsys → AI, Tools: a path with somebody else's home (`~bob/…`) is no longer read as a folder beside yours.

### Tested with

- llama.cpp 6790357d (b13209), stable-diffusion.cpp 6e8dc5d, whisper.cpp 1cffd26 (v1.9.6). Pictures need stable-diffusion.cpp 6e8dc5d or newer.

## 0.5.0

### New

- **Menu: categories inside categories**, one level deep (Games ▸ Emulators). The bottom part too: Tools, Session or
  your own (random_guy).
- **millerSX: your own actions** in the right-click menu, for the files they fit, in a terminal or not (SCerovec).
- **Wallpaper: None, Picture or Slideshow**, for all monitors or per monitor, each with its own strength, colours,
  interval (random_guy).
- Screen: after Apply, Keep these settings, otherwise it goes back after 15 seconds.
- Scale: 1.25×, √2×, 1.75× (emidevices).
- Num Lock, Caps Lock at login: slynxsys → Input (SCerovec).
- Every password field says "Caps Lock" while it's on (SCerovec).
- slynxbar: a Lock keys widget, Caps Lock, Num Lock lit when on (SCerovec).
- **AIcoveSX, Writing: Review.** A persona reads the chapter and pins notes to the sentences: what's off, why, sometimes a
  suggestion to take or decline. Check does it without a model, for worn phrases and repetition.
- AIcoveSX, Writing: Cast, beside the window, always for the chapter open there.
- **Faces** in slynxart & AIcoveSX: small faces painted again, Off, Gentle, Normal or Strong (Z-Image, Qwen-Image).
- **slynxsys → AI → Check** (the first tab): each AI server of this machine with what it's built for (Vulkan, CUDA, CPU)
  & its version; Check servers gives each a small job (an answer with a tool call, a picture, a second of sound, a
  search), Check models does every model. A failed one in red, with why. The model tabs have the same check as a row
  icon. Also `slynxsys --ai check [--models | --all]` in a terminal.
- slynxsys → AI → Chat, Pictures, Listen: each server's version against the one this slynx was tested with, built for
  Vulkan, CUDA or the processor only; red when it's too old or has no graphics card (SCerovec). slynxart & the Picture
  window say so when the face detector is missing.

### Changed

- slynx-wm: screens arranged anew, every window moves with its own screen.
- slynxcontrol: a row per workspace, windows in the order they came; at most 8 a row, the last card counts the rest.
- The S menu opens above the bar.
- slynxsys: a language not applied is dropped when you leave its tab; after a language change slynxsys opens anew.
- slynx's icons: the dim parts are dim (Bluetooth off, no sound, unlit Wi-Fi bars).
- Pictures: Z-Image & Qwen-Image paint through sd-server's scripts (DGL). Needs stable-diffusion.cpp 6e8dc5d or newer;
  its old face fix is gone since 22 November 2026.
- Handbook, AI: the graphics card (Vulkan, or CUDA with NVIDIA's toolkit), the versions this release was tested with
  (SCerovec).

### Fixed

- slynxmail: a server hanging up during a sync no longer ends slynxmail.
- millerSX actions: names with quotes or spaces, long paths come through whole.
- slynxsys → Appearance: Per monitor no longer saves a wallpaper not applied; Save on Edit keeps a slideshow.
- AIcoveSX, Writing: Talk's Send button no longer shows over the Memory tab.
- Pictures: when the picture server refuses, its own reason is shown.
- millerSX: the gallery shows the folder's order (by date newest first, by size …), not always by name. On a network
  disk only with Thumbnails Always.

### Tested with

- llama.cpp 6790357d (b13209), stable-diffusion.cpp 6e8dc5d, whisper.cpp 1cffd26 (v1.9.6). Pictures need
  stable-diffusion.cpp 6e8dc5d or newer.

## 0.4.9

### New

- **The Handbook**: every program, setting and key, written anew. slynxsys → Documentation, with a search; also on
  slynx.org and in the wiki. Scotty knows it too.
- **slynxart: pictures with your own AI**, without a chat. Prompt, model, shape, seed, steps, CFG, face fix, up to six
  LoRAs. Click an earlier picture, and everything it was made with is back. Needs sd-server (slynxsys → AI →
  Pictures).
- **Looks**: save what you found in slynxart, for yourself or for a persona. AIcoveSX paints with it.
- **AIcoveSX: the persona paints.** It answers, writes the image prompt itself and decides whether it's in the picture.
  Looks like describes it in words, only for its pictures.
- **AIcoveSX: modes.** Several prompts for one persona, one at a time, chosen per chat.
- **AIcoveSX: every answer keeps its own chat.** Answer again keeps the one before: ◀ 2/3 ▶. Answers can be deleted.
- **AIcoveSX: Mail.** A persona may read slynxmail's newest mails, only to read. Off by default.
- **Your other desktop keeps its own look.** A slynx session takes its colours and fonts out again at logout.
- **Change icon…** in a window's menu: one of slynx's icons for that program.
- millerSX: Set default works on folders too, and browsers' "Show in folder" follows it.
- Windows on the desktop (conky): no button on the bar, always under the others, when they ask for it (random_guy).
- AI → Pictures: Qwen-Image 2.1 Turbo, 8 steps.
- Selected text has a colour of its own in browsers and GTK programs.

### Changed

- **Nothing is lost without a question**: windows with something unsaved ask before they close. Save as asks before it
  replaces a file.
- **AI on other machines**: a server somebody else is using is left alone. One you started stops by itself when your
  computer is gone.
- After reading your files, a persona asks before it opens an address it made up.
- The slynx keyring is never switched on by itself.
- AIcoveSX: the top is tidied up, a click on a picture opens it whole. What personas read besides their prompt is in
  `~/AIcoveSX/persona-settings.txt`.
- slynxsys in another desktop says which settings only work in slynx.
- slynxcal: leave the end empty for a date without one.
- slynxedit: names and values in JSON have two colours, matching brackets stand out.
- One person at a time: slynx has no Switch user, and the AI is made for one person per computer.

### Fixed

- **AIcoveSX: memories reach the persona.** About me, World and Style and rules were saved, but never sent.
- **slynxlock**: nothing can be pasted into or copied out of the password line. If a program holds the keyboard, locking
  is tried again until it works.
- **millerSX**: Cancel while moving never takes the only copy.
- **Firewall, SSH, updates**: a change that doesn't work never replaces what works.
- KDE's own colours, fonts and icon theme come back after a slynx session.
- AIcoveSX painted with whichever picture model was running, not the one chosen.
- A chat model could stop its picture server in the middle of a picture (SCerovec).
- slynxcal: changing, moving or deleting one date of a series keeps the rest right.
- slynxterm: scrolled back, the cursor stays in sight and keeps its shape (SCerovec).
- slynx-wm: a game switched from fullscreen to a window gets its frame.
- Tray: clicks reach the old-style icons of GTK 3 programs, changed pictures show at once (random_guy).
- SVG icons: a gradient with a single colour came out wrong, or crashed the program.
- slynxmail: the contact book's password is asked only once.

## 0.4.3.1

- Shorter texts, labels and tooltips in every program; the details are in the Handbook, slynxsys.
- millerSX: a right click on a folder → Disk usage. Until it's counted, the page shows that folder's name, not
  the whole disk.

## 0.4.3

### New

- **The model downloads have a list** (thanks, SCerovec): slynxsys → AI → Chat, above the models, only
  while there are any. Each download with how far it is, what it does and when it started; pause it,
  resume it, or cancel it (asked first, the unfinished file goes with it), or all of them at once. Done
  ones stay a day, or until you take them off the list. A download that gave up says why.
  Once it's all there, each file is checked against the checksum Hugging Face gives for it (SHA-256); a
  damaged one never gets among your models.
- A connection that drops, or gives nothing for a minute, is tried again by itself.
- **What's on your disks, as a cake**: slynxsys → System → Disks. Home, models, games, programs and the
  rest, each in a colour of your theme. Click one: it sticks out, and what's in it lies around it, named
  under the mouse; a list beside it says how big and when last used (a Steam game: last played). Another
  click goes into that folder, the middle goes back. It counts only while you look, and deletes nothing.
- **slynxedit's Compare takes changes over** (random_guy's idea). ↑ ↓ (F7, F8) go from change to change, ← →
  (Alt+← Alt+→) copy the one you're at to that side; Ctrl+Z undoes it, nothing is written until you
  save. What you type is compared again by itself. Text → Swap the two sides, Text → Differences as a .diff.
- **millerSX: two text files marked → Compare** opens them side by side like that, in a window of their
  own: for ntp.conf and ntp.conf.new, yours is on the left. Rather kompare, meld or another? slynxsys →
  Programs → Defaults → Compare files (it was a field under millerSX before; what you had there stays).
  Folders open as before. In a terminal: `slynxedit --compare FILE FILE`.
- **What's in here?** in millerSX: a right click on a folder opens its cake.
- **slynxsys, from SCerovec's list**: Keys has an × beside each Set…, no key for it any more (your own: the
  whole row). Sound follows along while it's open: what plays, volumes, headphones, a restarted sound
  server. Startup → At login has Edit beside Remove. Tools has Remove in the list, asked first.
- **Sleep, Restart and Shut down on the locked screen**, if you want them there (SCerovec): slynxsys →
  Programs → slynxlock → Security, two switches, both off as they come. Sleep at once; the other two ask
  first. Never Log out: slynx started on the console would leave it there, logged in.
- **A warning when a disk gets nearly full** (90 % as it comes; 80, 95 or never on the same page), once
  for each disk.

### Fixed

- A download that died (a reboot, no connection) counted as still going, forever. It shows as stopped
  now, and goes on where it was with Resume.
- The same file downloaded twice at once could end up broken. The second one is refused.
- Many models' eyes have the same file name (mmproj-F16.gguf), so the second one overwrote the first.
  Find models puts the model's name in front now: Qwen3.5-9B-mmproj-F16.gguf.
- millerSX: files marked in a folder's Details list or gallery, and the list was gone (one file's content
  instead) as soon as anything changed on the disk; with several marked in a column, the same. What you look
  at stays now.
- Find models had its results in a fixed height, however big the window. They grow with it now, next to the
  files as they open; so do the lists in slynxsys's other windows, and Monitor's processes.
- About slynx explained the build number with an example, "0.1.7-12-g82b773f", easily taken for your own. It
  says how many changes after which version yours is now, if it isn't a release.
- In a millerSX opened as root, some programs (slynxedit) didn't start, without a word: root's search path has
  no /usr/local/bin. They're started from where they are found now, in every slynx program.
- A click into a list that was only partly on the page scrolled the page first and then landed on
  another row. The page stays still now, in every slynx program.

## 0.4.2

### New

- **You see what you drag.** While files are carried, a small picture goes along beside the pointer:
  a picture's thumbnail or the file's icon, its name, and +2, +3 … when more go along. In every slynx
  program that drags files.
- **millerSX shows where a drop will land**, framed in your theme's accent: the folder under the
  mouse, or, over anything else in a column, the whole column, because that's the folder it goes
  into. The trash column as a whole; nothing in Computer, or on a folder that's being dragged itself.
- **A question stays with its program.** A window a program waits on (Delete?, Overwrite?, a
  password …) stays above that program, also when you click the program; the keys go to the question,
  so Enter and Escape answer it at once. A question without a window of its own stays over everything
  until it's answered. For every program, not only slynx's.

### Fixed

- slynx's own questions slipped behind their window now and then: they said whose they are only after
  they showed. They say it first now, and the window manager also listens when a program says it late.

## 0.4.1

### New

- **Bluetooth on slynxbar** (thanks, random_guy). An icon beside the network, only where there is an
  adapter: off, on, or something connected, with its battery in the tooltip. A click: Bluetooth on
  or off and the paired devices, each with its switch. A right click: the same as one menu, with
  Search for devices … and Remove from the bar. A bar with a layout of its own gets it with
  slynxsys → System → Network → Bluetooth → Show on the bar.
- **Files to a phone over Bluetooth** (thanks, random_guy): the bar's Send a file …, or in millerSX
  a right click → Send to a device…, or `slynx-btsend photo.jpg` in a terminal. It goes through obexd, which comes with bluez. If obexd is
  blocked in Startup → On demand, the window says so and has a button to that page.
- **At login** (thanks, brobr): the screen at a brightness you choose (slynxsys → System → Power → Screen),
  and Bluetooth off (System → Network → Bluetooth → Off at login). Both are off as they come.
- **AIcoveSX: Web is Web/links, and the persona uses it itself.** Post a link and it's opened and read,
  not searched for, localhost and your own network too. It searches, opens pages and follows the links in
  them as it needs to; grey lines show where it went and why a page didn't open. Jobs get the links in
  a page too. Stop ends a page that hangs at once.
- **AIcoveSX: words in the chat can be marked and copied.** With the mouse, in an answer, in your own
  message or across several; a double click marks a word. Ctrl+C, or a right click → Copy; a middle
  click pastes it. You get what you see, without the Markdown marks.
- **AIcoveSX: a scroll bar in the chat.** On the right, in a strip of its own: drag it, or click above or
  below it to jump there. Pulled right down, the chat follows a coming answer again.
- **AIcoveSX**: the new-seed button has slynx's own shuffle icon.
- **Voices from 5 seconds on.** slynxvoice, AIcoveSX's Export… and Import… took a clip of 15 to 30 s;
  now 5 to 30 s does. A longer clip still clones closer.
- **slynxmedia: pictures on the timeline** (png, jpg, webp). Import… takes them; Add puts one on a row
  of its own over the video, at the playhead, for 5 seconds. Drag its end to show it longer or shorter.
  See-through parts stay see-through: a logo shows the video round it.
- **slynxmedia: text.** Right click on the timeline → Add text…: words, font, size, colour, a dark box
  behind. It's on a row of its own over the video, moves, turns, blends and has keys as a picture does,
  and stays sharp at any size. A double click on it changes it.
- **slynxmedia: masks.** Right click on a clip → Add mask: a rectangle or an ellipse, and only what's in it
  shows. It has a thin row of its own over the layer, with keys of its own, and sticks to its picture.
- **slynxmedia: pictures can be turned.** Just outside a corner the mouse turns a picture in the
  preview, to any angle (it catches at 0°, 45°, 90° …); a right click has Turn left and Turn right.
  A quarter turn keeps every pixel. Undo, Copy and the Razor take the angle along.
- **slynxmedia: keys.** Pictures and videos move, grow and turn over time: click in the lane along a chosen
  clip's foot to keep how it lies there, go on, change it in the preview, and it goes from one to the
  other. Right click on a key: Edit, Delete.
- **slynxmedia: one kind of blend, dragged to length.** A right click has Blend at the start and Blend
  at the end: half a second, across the cut where another part follows. Drag its end; a right click on
  it has See-through, Black, White and Remove. This takes the place of the Fade in, Fade out and Blend
  menus; the ones in your projects stay and can be dragged too. Two whole recordings side by side
  blend as well now.
- **slynxmedia: Tone…** A right click on a sound row's name shows its sound from low to high, with a line
  over it. Pull the line down where something disturbs, or up; pull its ends in to cut the lows or the
  highs. Listen plays it. For more than the ticks in Clean the sound… can do.
- **slynxmedia: the parts of the Edit tab can be sized.** Drag the line between the recordings and the
  preview, or the one over the timeline; a double click puts it back. Both are remembered.
- **slynxmedia**: View → Reset view (it was "All of it"; it puts the sizes back too); a right click in the recordings has Add and
  Import….
- **slynxmedia: fewer buttons over the timeline.** Razor, Undo and Redo are icons; Cut and Delete
  are gone from there. Both have their keys (S, Delete) and the Edit menu, Delete the right click too.
- **slynxsaver: an analog clock.** A round face without numbers, 60 marks, the hour and the
  minute hand, with soft shadows, in the same colours as the flip clock: Background, Cards (the
  face), Digits (marks and hands). Thanks, SCerovec. slynxsys → Programs → slynxsaver → Shows.

### Fixed

- **The active window is always one you see** (thanks, SCerovec). When the active window closed (a fullscreen
  program, say), moved to another workspace, or a program elsewhere asked for attention, a window of
  another workspace could become the active one, and the keys went there.
- **The music widget minds the player you chose** (thanks, SCerovec). MPD away for a moment, and a video
  took its place; now the widget waits for it. "The last one playing" in its menu follows whatever plays.
- **Tags** (thanks, random_guy): in slynxsys → Programs → slynxmail, Apply wiped tags made meanwhile in
  slynxmail or a contact, and those past the 32nd; now they stay, and the page shows them. Typing over a
  tag's name makes Apply available at once (it stayed grey until Enter). A new tag with a name another tag
  had before vanished without a word; now it says so, in slynxmail and the contacts too.
- **millerSX: files on a FRITZ!Box open again** (thanks, brobr). Smb shares are mounted with
  noserverino now. Before, folders listed fine, but opening a file could fail with "Stale file
  handle".
- **millerSX: a double click in the gallery or Details opens the file** (thanks, random_guy), as in its
  column: a program or a script asks first. Enter does the same. Before, it only went to the file in the
  columns.
- **AIcoveSX: what a job wrote opens again.** Its answer was saved as plain text, so the chat didn't open
  ("Couldn't open that chat"), its runs were missing in Jobs, and every run was number 1.
- **AIcoveSX: long lines in a code block wrap.** They ran out of the bubble and were cut off at the chat's
  edge. They go on as far in as the line begins, and copied they're one line again.
- **AIcoveSX: only real characters go to the model.** A broken web page could have some that don't exist,
  and the model's server refused the whole message.
- **slynxmedia: picture and sound stay together.** With many cuts the pictures ran ahead of the sound,
  about 0.1 s after 24 cuts. Every part starts and ends on a picture now.
- **slynxmedia: a blend after a hard cut** on the same picture row made playing and exporting fail
  (an empty file). It works now.
- **slynxmedia: a blend of two that differ in size or place** no longer goes dark where only one of them
  shows.
- **slynxmedia: Listen in Clean the sound…** plays again with more than one sound row in the project (it
  stayed silent).
- **slynxsys: lists reach the window's bottom.** With two columns, a tall one made the other's lists
  short: slynxnav's program list stopped halfway. Each column fills down by itself now.
- **slynxsys shows long guides whole.** The end of slynxmedia's was missing.
- **Theme preview**: a gradient without a second colour ends in the dark background, as it does on the desktop.
- **No compiler warnings** with -O2 (slynxmedia, AIcoveSX; thanks, random_guy).
- **Fedora**: the package's file list has the voice file type (slynx-voice.xml); without it the .rpm didn't build.

### Also

- **German, Greek and Spanish are complete**: 4258 texts each. Machines, Tasks, the saved passwords and a persona's
  knowledge had never been translated.
- **New guides**: [AI: getting started](https://github.com/overcatbe/slynx/blob/main/handbook/ai.txt) and [Voices](https://github.com/overcatbe/slynx/blob/main/handbook/slynxvoice.txt). The FAQ is shorter and answers more,
  and the README says how to install on Slackware, Debian, Arch, Manjaro and Fedora from repo.slynx.org.
- **The guides gone through:** what had changed put right, slynxsvg and more keys added. **Scotty** no longer
  asks for a fleet.md that didn't come with him.
- **The documentation is in English only**, for every language: the German, Greek and fun ones lagged behind.
  slynx itself speaks all of them as before.
- **The temporary theme converter is gone** (in since 0.2.3): slynx-wm no longer rewrites your
  themes at login. Themes from before 0.2.3 still work and are written clean when you use or save
  them; only slynxterm's opacity, copy on select and right click aren't taken out of them any more.
- **Under the hood**: the tray icons, running only once, choosing a part of the screen and AIcoveSX's text
  helpers are there once now, not in each program: about 700 lines less.

## 0.4.0

- **slynxvoice, the voice workshop.** Try a voice on any text, with moods, breaths and pauses
  ([pause 2s]). S2 Pro's settings as a table, each with what it does; Keep this seed; Save sound….
  How: carry on (each piece hears the one before), all at once, or in pieces; afterwards: speed,
  loudness, the gap, Denoise. Voices of your own or a persona's: Record, Save, Save as…, and one
  file to pass on (.voice.zip). The settings are kept with the voice for each model, and AIcoveSX
  speaks with exactly them.
- **AIcoveSX: Web, Pictures, Voice under the field are yes or no for every message.** Web: what you
  wrote is searched first. Pictures: every answer gets a picture the persona describes. Voice: read
  aloud, after its picture. An image server that can't be reached: one on this machine paints, and
  a line says so. An answer you stop gets neither.
- **Every answer remembers what it was made with** (chat.json): the switches, the search, its
  picture's description, its sound with the voice and the seed. Its window (✎): Answer, Thinking,
  Voice (the seed, 🎲 another throw, Speak, Save sound…), Picture (its description, the picture
  window, Save picture…, Paint one). Say it again rolls new dice; changed words keep the seed.
  Chats from before (chat.txt) aren't opened any more.
- **Story so far is each chat's own:** folded at the top, ◀ older · newer ▶ through the summaries
  before, right-click a message → Add to this chat's story. The persona keeps About me, World, and
  Style and rules.
- **Models on this machine** (slynxsys → AI → Defaults): the chat model, the picture server and the
  voice stay loaded together while they fit in the GPU's memory (measured, not guessed: AMD, NVIDIA
  or the computer's memory); otherwise what isn't needed steps aside and the chat model comes back
  right after. Recommended for each machine. A helper that's busy is never cut off.
- **Voices are S2 Pro**; the VoxCPM voice configurator isn't used any more. **AIcoveSX** has its
  armchair icon again; the log strip copies (drag over lines, Ctrl+C).

- **slynxmedia, recording the screen and its sound.** Picture: the whole screen, a window (click it)
  or a region (drag a frame), or none; the camera; sound: what's playing and the microphone. Each
  its own track in the file, nothing mixed: the editor (later) turns them up, down, off, cuts them
  and puts the camera where it likes. Record, Pause,
  Resume, Stop. Everything goes into a project, a folder of its own in ~/slynxmedia, named by the
  date and time, renamable. The graphics chip makes the video where it can (VAAPI, NVENC); ffmpeg
  does the recording. It opens quiet: nothing is read until ▶ Preview or Record; the microphone
  and the camera are off at every start.
  slynxsys → Programs → slynxmedia: the projects folder, 30 / 60 fps, the preview at start.
  One program's sound only; a red dot in the tray while it records (a click stops); slynxmedia
  --record / --pause / --replay for keys of your own; a replay buffer that keeps the last seconds
  (off as it comes).
  **Edit**: the recordings on a timeline, a row per track (each with its small pictures or its
  waveform; switched off whole, a sound row's volume), cut at the playhead, delete a part (the
  gap stays, or closed in every row), drag parts along, undo; the preview, Play with sound, and
  Export, its format, size and name asked each time: MP4, MKV, WebM (AV1), or the sound only as
  MP3, Opus, FLAC or WAV.
- **slynxsys → AI, rebuilt: Defaults · Machines · Chat · Pictures · Voice · Listen · Search.**
  Defaults: which model, image server, voice, speech to text and web search AIcoveSX takes when a
  persona doesn't say (Auto: the one that runs, else the first; another machine's too), and when
  what nobody uses stops: the model and now every helper too; a helper that's busy counts as used.
  Models is called Chat.
- **The AI helpers start by themselves.** Each tab finds its program and its models and lists them
  with ▶, no command line to write: Listen (whisper.cpp's whisper-server, a Whisper per model, the
  language you speak), Pictures (stable-diffusion.cpp's sd-server with Z-Image, Qwen-Image or
  FLUX.2, also from plugged-in drives), Voice (Fish Audio S2 Pro through llama-server, downloaded
  right there), Search (a SearXNG of your own). What isn't found can be set in its fields. One of a
  kind runs at a time.
- **AIcoveSX speaks with Fish Audio S2 Pro.** A persona's voices: a clip of 15 to 30 s (a file, or
  recorded right there), how it speaks, whose voice it is; Speak tries one. Sound tags: [laughing],
  [whisper] … in its answers are heard, not shown, and one short how-to (Voice cues…) tells every
  persona with S2 Pro how to use them. A take gone wrong: right-click the answer, Say it again.
  S2 Pro is Fish Audio's, for personal, non-commercial use. Built with Fish Audio.
- **AIcoveSX personas as zips.** Export… and Import… under + New: its picture, memories, LoRA (the
  file, or a link checked against its checksum), knowledge, jobs (they arrive paused) and its voice
  (only with a second tick: your own or a made-up one, and you're responsible for it). An imported
  persona arrives with no rights: no files, no machines.
- **Everything of a persona in its folder**, its LoRAs and voices too: trashed, exported or copied,
  it all goes along. The persona window in parts: Pictures, Voice, Chat settings. Painting on
  another machine, its LoRA is copied there first.
- **slynxterm's scroll bar is always there** when there's a scrollback, ready to drag back to the
  start. Output no longer pulls you down while you're scrolled back (typing and pasting still do), so
  the bar stops jumping in and out at every new prompt (brobr).

## 0.3.3

- **slynxsaver, the screensaver.** Off as it comes: System → Power → Screensaver after. What it
  shows is set in slynxsys → Programs → slynxsaver, with a preview and Test now: the slynx clock (two
  cards that flip every minute, slynx's own digits; background, cards and digits in your theme's
  colours), the lynx (your theme's colours flowing through it, drifting slowly), pictures from a
  folder (shuffled, fading, every 10 s … 5 min), fortunes (one a minute, as slynxlock has them set)
  or a command of your own (it gets XSCREENSAVER_WINDOW). A key or the mouse ends it and goes
  nowhere else; when the lock comes, it goes on over the locked screen.
- **slynxbar's volume popup:** every program playing with its own volume, and the microphone: who
  records from it, and its Mute.
- **slynxnav:** Tools (Run … Create file) and Session (Lock screen … Shut down) as folders; in
  slynxsys a row dragged out stands on its own. Show all and Nav settings… at the bottom, New
  category… above the menu.
- **slynxterm:** the scrollbar can be dragged; a click above or below its thumb jumps a screen.

## 0.3.2

- **slynxmail: tags, and they are groups.** Yours only (none until you make one), each with a name
  and a colour. A right click on mails → Tag ▸ puts their sender into that group (or out of it):
  every mail from them, old and new, shows the group's colour, and a sender in two groups gets both
  colours. A sender who isn't a contact yet becomes one right then; a contact's card has a Tags line.
  Mail from a mailing list counts as from its list (GitHub: each repository on its own). An open
  mail shows its tags over the subject; a click on one lists all mail with that tag. With your
  first tag a tag picker comes into the bar; slynxsys → Programs → slynxmail → Tags renames,
  recolours, reorders and deletes them.
- **slynxedit: suggestions as you type** (slynxsys → Programs → slynxedit, off at first), as in
  slynxterm: the rest of a word quiet after the cursor at a line's end; → takes it.
- **slynxlock:** the keyboard layout menu as in slynxsys → Input, with variants.
- **Default programs:** "Not chosen" now really takes your choice away; Apply writes only what you
  changed.
- **Contacts:** a Region field (state, province, region).
- **Fixes:** slynxmail no longer crashes when closed; "Saved" shows at once.

## 0.2.10

- **Your own keyboard layouts, in X's own folder:** a layout only in ~/.config/xkb was listed but
  never loaded, since setxkbmap looks only in X's folder (/usr/share/X11/xkb/symbols). Now Save in
  slynxsys → Input puts it there (root's password, through slynx-roothelper), with slynx's line on
  top; Delete takes it out again. X's own layouts and files put there by hand are never touched. A
  file still only in ~/.config/xkb shows as "not in X's folder yet": Edit, then Save.
- **Layout variants in a flyout:** in slynxsys → Input, a layout with variants opens them beside it
  (▸): Serbian → "Cyrillic, ZE and ZHE swapped", "Latin, Unicode, QWERTY" … X's own, no file of
  your own needed. Kept as XKB writes them (`rs(yz)`), set with the same one setxkbmap line.
- **Menus jump by letter:** in every slynx menu a letter goes to the next item starting with it.
- **The clipboard history after a restart, if you want:** slynxsys → Programs → slynxbar → Widgets →
  Clipboard, "Keep them after a restart" (off at first): the remembered texts also go to
  ~/.local/state/slynx/clip-history, readable only by you, and are back at the next login. Switched
  off, the file goes at once. Passwords marked as secret are never kept, on disk or not.
- **slynxterm, selecting more than a screen:** drag past the top or bottom of the window and it
  scrolls on by itself (faster the further out), the selection with it; or click where it starts,
  scroll, and Shift+click where it ends (as in xterm and VTE).

## 0.2.9

- **The root password on Arch, Manjaro and other systemd distributions:** since polkit 127 its
  password checker (polkit-agent-helper-1) isn't setuid there any more but waits behind a socket
  (/run/polkit/agent-helper.socket). slynx's polkit agent only knew the old way, so every password
  looked wrong (pamac, Open as root, slynxsys). Now it asks at the socket first, as polkit's own
  agent library does, and starts the checker itself only where there's no socket (Slackware).

## 0.2.8

- **slynxlock: an on-screen keyboard.** A keyboard button beside the eye opens slynxkbd's keys at
  the bottom of the locked screen, so a machine with no keys at hand (a tablet, a convertible
  folded back) can be unlocked too. Its keys type straight into the password line, in the layout in
  use, dead keys and AltGr included; no XTest, nothing outside the lock sees them. Closed, nothing of
  it runs. slynxkbd and slynxlock share one board now (apps/kbd/board.c).
- **slynxlock on two monitors:** the password line, the layouts and the fortune sat in the middle
  of the whole screen, on the seam between two monitors. Now they're in the middle of the main
  (primary) one, and move there again when a monitor comes or goes.
- **Two monitors, the rest of it:** slynxsys, slynxview, slynxcal's year and AIcoveSX's windows
  took their size from the whole screen, so on two monitors they opened across both. Now they open
  sized for the monitor under the mouse (where slynx-wm puts them). slynxcontrol (Super) fills the
  monitor with the mouse instead of stretching over all; notifications show top right of the main
  monitor, where the bar is; slynxsys's small windows by the mouse stay on its monitor. New in
  libslynx: sx_pointer_monitor().

## 0.2.7

- **Two monitors or more** (one X screen, as NVIDIA's driver and xrandr set them up): slynx-wm and
  slynxbar knew only the whole screen, so a maximised window spread over both and the bar ran across
  both. Now one workspace still spans them all, but a window maximises, goes fullscreen, takes a half
  (Super+← / →) and snaps at an edge on the monitor it's on (the seam between two is crossed, not
  snapped at); a new window opens on the monitor under the mouse, a dialog over its window. A tiling
  template counts on every monitor: each has the template's zones, a window is dragged into a zone
  on either, and the programs a template starts land on the main monitor. slynxbar sits on the main
  monitor (xrandr's primary) and keeps room only there. Unplug a monitor and its windows come over to
  the others (zones into the same zone); the bar follows a new primary.
- **slynxkbd, an on-screen keyboard** (off until switched on: slynxsys → Programs → slynxkbd). Along
  the bottom of the main monitor, above a bar there, in the theme's colours; windows make room for
  it. It never takes the focus: the keys go to the window you type in (XTest), in the layout in use,
  and show what they type (us, Greek, your own; it follows a switch). Shift, Ctrl, Alt, AltGr and
  Super are sticky (once: the next key, twice: kept). Shown and hidden by slynxbar's new keyboard
  button (Widgets → On-screen keyboard), a swipe up from the touch handle (which then sits above it),
  or its ⌄ key. Three sizes. Not on the lock screen. Needs libxkbcommon (stock everywhere).
- **slynxsys → Server → Remote machines** shows what ssh will really use for each machine (`ssh -G`:
  user, address, port, key), so a `User` from `Host *`, wildcard blocks, `Match` and `Include` count
  as they do for ssh. A `Host` line with several names shows each of them (it was left out).
- **slynxterm links**: the one under the mouse is underlined (the hand pointer), also an address
  that runs on over lines slynxterm wrapped itself. OSC 8 links (`ls --hyperlink`, gcc, git,
  systemd: text that stands for an address) work: underlined, their real address in a tip, opened
  with Ctrl+click like the others, but only http(s), mailto and files on this machine
  (`file://thishost/…`). Kept in the cells without making them bigger.

## 0.2.6

- **The harmony wheel is a disc**, as colour wheels usually are: the hue round, white in the middle,
  and a bar beside it from full colour down to black. A dot moves anywhere on it (how strong), the
  bar makes the dot last touched brighter or darker. In Appearance and in slynxterm's colours.

## 0.2.5

- **slynxmail: a contact book** (Contacts, or Ctrl+Shift+C): names, addresses, numbers, postal
  addresses, birthdays and notes; no pictures. Import from a .vcf (any vCard) or a .csv (Google's or
  Outlook's export: contacts.google.com → Export), Export into a .vcf. Duplicates are shown side by
  side, and only merged (nothing lost) or kept apart when you say so. A right click on an address in
  a mail: Add to contacts…; To, Cc and Bcc suggest your contacts first. Block… puts a contact's
  addresses on the spam list (never their domain), and a blocked domain never sends a contact's mail
  into Junk. One sealed file, its key in
  your keyring (any: slynx-keyring, gnome-keyring, KWallet, KeePassXC), or a password of its own
  when there is none. slynxcal shows the birthdays and anniversaries as a list of their own.
- **slynxmail: back from the Trash**: right click on a mail in the Trash → Back to …: where it was
  (the folder slynxmail trashed it from), else the Inbox.
- **slynxedit**: File → Quit (Ctrl+Q); while Compare's marks are on, the two sides scroll together,
  the lines both have kept level.
- **Paths complete as you type**: in millerSX's location, slynxedit's Save as, slynxshot's path,
  slynxsvg and slynxsys' folder and file fields, what's on disk shows under the field; Tab fills in
  as a shell does. Never on a network mount (a dead server can't freeze the window).
- **millerSX: Paste as link** (Ctrl+Shift+V, or the right-click menu): links to what you copied,
  where a paste would put it.
- **slynxmail in the tray while it runs**: its logo with the unread count; a click brings it to the
  front. The window is never hidden (minimised: in the bar, as every window).
- **slynxlock: the keyboard layout under the password line**, a dropdown: yours first, then every
  layout X knows. Only for the password: unlocked, the keyboard is exactly as it was before, your
  settings untouched.
- **A Fedora package**: every release now also has an `.rpm` for the current Fedora (also added
  to 0.2.4's downloads). Pick "slynx" at the login screen.
- **The Arch package on OpenSSL 3**: it installs on Manjaro (its openssl is 3.5) and on current
  Arch, where pacman brings openssl-3 along.
- **The six fun languages complete**: Pirate (and its salty grown-up one), Wizard, Wienerisch,
  LOLCAT and USS Enterprise speak every text now.

## 0.2.4

- **slynxcal: several days at once**: drag across the days in the year (or click the first, then
  Shift+click the last) and the new date's window opens with its first and last day filled in:
  school holidays, a trip.
- **slynxcal: a list's window**: right click a list → Open…: every date in it, sorted, a search on
  top, Add…, Edit… (or a double click) and Delete.
- **The colour chooser has a Use button**: Use or Enter takes the colour and closes it (a click
  outside or Escape still close it too). Opened from a menu (slynxcal's Colour…), its keys no
  longer went to the window behind it: a closing menu took the chooser's hold on the keyboard along.
- **The desktop's gradient at any angle, and there and back**: Appearance → Edit → Desktop offers
  A, A → B or A → B → A, and an Angle (0 up, 90 right, 180 down: 160 is a gentle diagonal) for
  the gradients; slynx-wm, the lock screen and the previews draw it alike (sx_gradient_new). Older
  themes' vertical and horizontal still read, and are written as 180 and 90 from now on: at the
  next login your themes are tidied once more, and an imported one is converted too.
- **Notifications go without opening**: each bubble has a × at its top right, and a right or a
  middle click closes it too, without opening anything (five YouTube bubbles, gone without five
  windows). A left click still opens it, as before.
- **A tint keeps the desktop**: Appearance → Edit → Windows → Tint on a theme you loaded or made by
  hand no longer works its desktop's colours out anew; they stay, as your own.
- **slynx's own programs as defaults**: in a slynx session, mail links open slynxmail, calendars
  slynxcal, folders millerSX and PDFs slynxview unless you chose others (as text → slynxedit and
  pictures → slynxview already did). Default programs shows the terminal that's really used when
  none is chosen.

## 0.2.3

- **Default programs: slynx's own first** (thanks, random_guy): in slynxsys → Programs → Defaults
  each kind's list starts with slynx's program for it, right after "Not chosen" (slynxedit, slynxmail,
  slynxcal, millerSX, slynxterm, slynxview), listed even where its file doesn't name the type.
- **The keyring, switched off, stays off** (thanks, random_guy): started anyway (another desktop's
  startup, by hand), slynx-keyring is only polkit's agent and leaves passwords alone, instead of
  offering a new keyring while a program asks for its own password.
- **No more two password windows at once**: while slynx-keyring asks for its password, programs wait
  for it (up to 2 minutes) instead of giving up after 5 seconds and asking themselves.
- **Office files in Default programs**: Documents, Spreadsheets and Presentations; with
  nothing chosen anywhere yet, the office suite that's installed (LibreOffice, OnlyOffice, Calligra,
  AbiWord, Gnumeric, WPS) is picked, and Apply keeps it.
- **slynxmail: Trash it and Delete now** (random_guy): Del (and the bin on a row) moves a mail into
  its mailbox's Trash folder; Shift+Del deletes it on the server for good, asked first. In the Trash
  already, Del asks too: it's for good then.
- **slynxedit: File → Recent files** (random_guy): the last 10 files, the folder they're in beside
  each; a click opens it (its folder on the left when it's elsewhere).
- **millerSX: Count all can be stopped** (random_guy): while it counts, its button says Stop; the
  size counted so far stays ("Stopped: 191 GB, 521 524 files so far"). The button sits at the row's
  right end now, so it doesn't run away while the numbers grow.
- **The cursor behind an emoji**: in slynxedit (and AIcoveSX's editors, Compare) the cursor, a
  click and the selection were a letter off on a line with an emoji or a Chinese character: they're
  two columns wide, as in a terminal, and drawn on their own place in the grid now.
- **Themes are data, nothing else**: a saved theme is written without comments and without
  colour names nothing uses; a new one no longer carries the comments of the theme it started from.
  Import writes it the same way, and so are the themes that come with slynx.
- **Terminal is terminal**: slynxterm's opacity, copy on select and right click are its own
  settings now (slynxsys → slynxterm, `~/.config/slynx/term`), not the desktop theme's. What a
  theme still says (`terminal-…`) moves over once, and saved themes leave it out.
- **Pictures that come with a theme**: Import copies a theme's picture into your wallpapers
  folder (`~/.local/share/slynx/wallpapers`), named after the theme (`Morning_Frost.jpg`); a picture
  named in a theme is looked for there first, then in slynx's. Export puts it beside the theme with
  the same name (`Cobalt_Dawn.slynxtheme` + `Cobalt_Dawn.jpg`); slynx's own (`slynx.svg`) is only
  named. Deleting a theme takes its picture along when no other theme uses it.
- **Theme info on demand**: Made by and About sit behind ▸ Theme info in Appearance → Edit.
- **Five themes** ship with slynx: Cobalt Dawn (new), and slynx, sunny, mars and
  TheOriginalSlynx in their new looks.
- **Theme files without spaces, and .slynxtheme**: saved themes are named with `_`
  (`Cobalt_Dawn`), the theme keeps its name inside; Export and slynx.org give
  `Cobalt_Dawn.slynxtheme`, Import takes either. The Themes list shows only real themes (no
  README or picture from a theme repo) and each under its own name. The login tidy renames yours.
- **A theme change never touches your fonts**: slynxterm and AIcoveSX's text open their fonts
  again only when the fonts changed (libslynx counts that, `fonts_serial`), never for a colour.
- **Your themes in the new format, at login** (temporary): slynx-wm writes the theme in use and
  your saved ones clean once: no comments, no fonts, nothing of the terminal, with `theme-author`
  and `theme-about`. A clean one stays as it is. In for 0.2.3 and 0.2.4, out in 0.2.5.
- **slynxterm's colour wheel without the random button**: your own terminal colours come from
  the wheel and the harmonies only.
- **No terminal theme chosen: Theme colours**: the terminal follows the desktop theme until
  you pick a terminal theme of your own (it was black and white, or two hidden theme lines).
- **Fonts are yours, not the theme's**: they live in `~/.config/slynx/fonts` and lie on top
  of every theme. Themes no longer carry them (Save, Import, Export leave them out), and the
  Fonts tab no longer rewrites all your saved themes. Your theme's fonts move over once.
- **Made by and About**: Appearance → Edit has a field for who made the theme and one for a
  line about it (80 characters, text only), with a dice that writes the line from the theme itself.
  Themes shows both under the theme's name. A theme saved as new doesn't take the old one's: no
  author, and the line in words, unless you typed them.
- **The 3D look in the theme preview**: Appearance's preview (and the saved themes' pictures)
  shows it as the windows do: title bar and buttons raised, the field sunk.
- **The eye in every password question** (thanks, random_guy): slynxmail's at start, slynx-mount's,
  the keyring's: a click shows what you typed, another hides it again.
- **millerSX and links to nothing** (thanks, brobr): a link whose target is gone made its name look
  free, so making a link of that name failed with "no permission, or the disk is full?", and a
  paste, a Put back or Save as .diff could go over it without asking. A dead link counts as there
  now: a new link gets "name (2)", a paste asks Replace / Skip / Keep both.
- **Links open in your browser again**: a link from a mail (and every web address slynx hands to a
  program whose Exec line has %u or %U, such as Chromium) arrived as file://https://… and the
  browser stayed empty. Only a file path gets file:// before it now.

## 0.2.2

- **slynxsys → Hardware, the processor's temperature with zenpower** (SCerovec): Ryzen machines on
  the zenpower driver (instead of k10temp) said "not told"; its Tctl (else Tdie) counts now.
- **slynx speaks Spanish** (Español), and German and Greek are complete again: every text of every
  program, translated on a machine of our own (a local model, never a cloud), with a proofreading
  pass and `msgfmt --check`. Corrections from people who speak them are very welcome in `po/`.

- **Task manager** (slynxsys → System, **Ctrl+Shift+Escape** from anywhere): what is running, to find
  and end it calmly. Rows stay where they are (only the numbers change), a click on a column's name
  sorts once, the selection stays on its process. Find by name, command or PID; your own or
  everyone's; End, Kill, or End all of a program (what a game under Wine leaves behind); the picked
  one's command, folder, parent and start below. The Monitor has a button to it. Nothing on screen
  moves by itself: where you scrolled to stays, an ended process keeps its row ("ended", no
  buttons) until the tidy every 20 seconds, and rows gone above the screen scroll the list along.
  The list reaches the window's bottom; its columns are dragged wider at their names' edges.
- **slynxedit, column view from a tab** (brobr): a tab's right click says what it does: Column view
  (not split yet), Move to the left / right column (greyed when its column would be left empty),
  Back to tabs. A tab dropped in its own row, even past the last tab, only moves along the row;
  column view needs the drop in the text below.
- **Links to nothing are shown as such** (brobr): millerSX greys the name and puts the link emblem
  on the warning colour (the preview says where it pointed, "missing"); slynxedit's folder side
  marks it with a warning sign and "(points to nothing)".
- **slynx-wm: no frame round invisible windows.** A program's hidden helper window (InputOnly, e.g.
  xdg-desktop-portal-gtk's after a game) got a frame of its own that nothing could close. Such
  windows are never framed now, and the session log names every window slynx-wm takes in.
- **millerSX, folder sizes on demand** (random_guy): a folder's size is counted by itself only as far
  as it makes sense. A huge one stops after 2 seconds or 100 000 files ("Huge folder: …") with
  **Count all** beside it; disks mounted inside are only counted then. slynxsys → Programs →
  millerSX → **Folder sizes**: Always, Not on network disks (the default) or Never, where a
  **Count** button does it.
- **millerSX, F9 folds the columns on the way here** (random_guy): working deep down, every column
  left of the one you're in folds into a narrow strip ("‹ 5"); F9 again, a click on the strip, or
  ← out of the first column shown brings them back. The same as a button between Search and Menu,
  lit while folded.
- **AI → Stop all**: one button at the right of the AI tabs (and in AIcoveSX's top bar) stops the
  model and every helper marked for it (pictures, voice …).
- **Image servers get the GPU**: a helper marked "never on together with a model" stops the model
  first; AIcoveSX starts it again afterwards and the answer goes on.
- **AIcoveSX keeps an answer that only thought** (stopped, or out of length while thinking), with a
  note and "answer again"; your last message without an answer has "answer again" too.
- **AI tabs say which other machines are in use**, with a Machines… button.
- **Listen: talk instead of typing.** AI → Listen (whisper.cpp's whisper-server), and in AIcoveSX
  hold the microphone beside Send, talk, let go: the words land in the message field.
- **AIcoveSX, machines for personas**: a persona can be given other machines to look after (its
  window → Machines). Looking runs by itself; a command only with your yes, and only once you allow
  commands at all (look only is the default), over its own restricted key (Make its key). Starter
  persona **Scotty**, a Scottish chief engineer who keeps an eye on your machines. No fixed number of
  tool rounds any more: past 70 % of the context the older ones are summed up.

- **slynxbar: windows dragged into place**: press a window's button, move it along the bar, and the
  others make room as it passes; let go where you want it. A click stays a click (to the front,
  minimise, ×); a grouped program moves as one, and its list now opens when you let go. With all
  workspaces shown, a window moves among its own workspace's.

## 0.2.1

- **slynxmail, Check connection**: in a mailbox's window, beside Save: what's in the fields right now,
  tried in the background (logged in and out again, nothing saved, nothing sent); the answer right
  there, for incoming and outgoing ("Incoming: logged in.  Outgoing: …: Connection refused"), so
  with several mailboxes you see whose it is (random_guy).

## 0.2.0

- **millerSX, the trash of network disks** (NFS, SMB, SSHFS …): looked at in the background, so a
  server that stopped answering never holds millerSX; after Delete there the cat wakes up at once
  (brobr, for millerX).
- **millerSX, Compare**: the older file is the old one, whatever the order you picked them in; its
  own window got **Swap sides** and **Save as .diff…** (brobr, for millerX).
- **slynxedit, Compare**: two files in column view, Compare (at the right of the tabs) marks the
  lines that differ: in the file you're in as new, in the other (what it's compared against) as
  old, unsaved changes included; Compare again and the marks go (brobr).
- **The keyring and slynxvault on OpenSSL 1.1.1** (Slackware 15.0, random_guy): Argon2id from
  libargon2 there (`l/argon2`), the encrypted Secret Service session with 1.1.1's own calls. The
  same keys and files as on -current (tested byte for byte, and a keyring made with 1.1.1 opened by
  the -current build), so an upgrade opens them. With OpenSSL 3.2 nothing changes;
  `-Dkeyring=disabled` stays for systems with neither.
- **The keyring says why**: when a password can't be stored, slynx says why: no keyring running
  (outside the slynx session, or a build without slynx-keyring), the keyring locked or not set up
  yet, or it refused. slynxmail's Save says so (before: always "is it locked?"), and slynx-mount,
  which forgot a password you ticked "remember" for without a word, tells you (random_guy).
- **slynxmail without a keyring**: no keyring running (IceWM and the like, or a build without
  slynx-keyring), slynxmail still saves the mailbox, keeps the password in memory while it runs
  and asks for it at the next start; never on the disk (random_guy).
- **slynxsys, Activate slynx keyring**: with no gnome-keyring to move from, the button says so
  ("Move to the slynx keyring…" stays for those who have one).
- **slynxmail, new mail**: slynxsys → Programs → slynxmail: how often it looks (a slider, 1 to 120
  minutes, 5 as before), and Tell me: off (the default), from everyone, or only from people you
  wrote to (who's in your Sent folders): unread mail in the inbox that arrived while slynxmail runs,
  "New mail from Anna" or "3 new mails" (random_guy).
- **slynxmail, the eye**: beside each password field, shows what you typed (and hides it again);
  the keyring button there has slynx-keyring's icon now (random_guy).
- **slynxedit, dragging tabs**: a tab dragged from the right column onto the left one's tabs goes
  there (it only worked onto the left half of the text).
- **slynxedit, Column view**: what was "Side by side" (a tab's right click, the Text menu,
  Ctrl+\\) is called Column view now; Ctrl+\\ with one file open does nothing (brobr).
- **slynxedit, words**: the line at the bottom counts the words (the selection's while there is
  one): 2 seconds after the typing stops, at once for a selection or another file; nothing is
  counted while you type; in column view the line splits too, each file's under it, Compare's result under the file you're in (brobr).

## 0.1.9

- **slynxmail, your mail, simple**: every mailbox (IMAP and SMTP) in one list, filtered and searched,
  the mail in a column on the right; write, reply, forward, Bcc, attachments, a signature per
  mailbox; Thunderbird's mailboxes and passwords imported (passwords in the keyring). Spam: that
  sender's mail deleted from now on, their domain into Junk. Starred mails never go by the way;
  several mails picked at once; the Trash as millerSX's cat (or bin), emptied by itself if you
  want. **Private HTML** and **HTML full**: a mail as its sender made it, cleaned, in a locked
  browser window (no JavaScript, no cookies; Private loads nothing from the web). Addresses in a
  mail: Write to…, Copy address; To, Cc and Bcc suggest addresses; mailto: links open a new mail.
- **slynxcal, a real calendar**: the year in a window: your lists (Birthdays, Work …) in colours,
  dates all day or with times, over several days, repeating, "count the years" (Anna (36)). Each
  list a standard .ics file (import, export). The month beside the clock shows your dates. No
  network, nothing running while it's closed.
- **slynxdisk**: an ISO or a .img onto a USB stick or an SD card, read back and compared (millerSX:
  right click → Write to USB stick…). Only sticks and SD cards are offered.
- **Writing like writing**: slynxmail's and AIcoveSX's writing windows and persona fields got a text
  field of their own (normal font, no line numbers): undo word by word, Ctrl+F and F3, links while
  you type; long chapters stay fast. slynxedit keeps the code editor.
- **GTK and Qt**: slynx's colours as a colour scheme (slynx.colors: Krita and co. list it as
  "slynx"); Appearance → "Render slynx icons for GTK" gives GTK and Qt programs a coloured copy of
  slynx's icons (off by default).
- **Lists**: several rows picked at once, columns dragged wider, row buttons on hover. A lupe in
  every search field. slynxview shows PDF pages.
- **slynxcontrol**: the pinned programs sorted by dragging, as slynxnav's menu.
- **slynxbar's music**: the title's width (icon only, narrow, normal, wide) and a title that scrolls
  while it plays (thanks, SCerovec).
- **slynx-clean** comes with slynx: run it before removing slynx. It also takes the keyring's D-Bus
  files, slynx.colors and the GTK icon copy, and says first what of yours goes with `--own`.
- Fixes: back from a text console, the compositor draws the whole screen again (thanks, SCerovec);
  no warnings at -O0, -O2 or -O3; AIcoveSX keeps a file's old version before an AI changes it, no
  backup no change; slynx-guard's log moves aside at 5 MB.

## 0.1.8

- **Appearance → Edit: your own colours stay**: a colour set by hand under Colours
  (background, text, fields …) was overwritten as soon as Your colour, the harmony, the wheel or
  the tint changed. Now it stays yours (theme-own), and the text and accent are made to stand out
  from your background (sx_palette_make_on). **↺** beside Colours works them out again; Dark ↔
  Light starts over.
- **Light themes are calmer**: a light theme's greys are now #e9e9e9 (background), #c2c2c2 (fields,
  lines) and #d1d1d1 (dark background) instead of near-white. Saved themes keep their colours.
- **slynxsys: text bleeding over the sidebar with many saved themes** (thanks, SCerovec): a page
  held at most 128 rows and a window 512 widgets; Appearance with many themes went past that, and
  the rows past it (the language tab's) were drawn at the top left. Both lists grow now.
- **slynxedit: one window, tabs that move**: a file opened while slynxedit is open goes into it as
  a tab. A tab's right click: Own window, Side by side; or drag it (another place in the row, the
  editor's left or right half, another slynxedit window, the desktop); what isn't saved goes along
  (a private copy, 0600). Save and Split left the tabs' line (File, Text); Reload stays at the
  right, usable when the file changed on the disk while yours isn't saved. File → New window.
  Side by side, each column has its own tabs (drag one into the other row to move it there; an
  emptied column: one again). A window whose last tab was moved away closes; when the first window
  goes, another open one takes over (files opened later land there). libslynx: sx_tabs_on_drop.
- **slynxedit: line 1 was hidden** when a file opened (it scrolled by a line before it had a size).
- **slynxedit: a menu bar, encodings, line endings**: File (New, Open a folder or a file, Reopen
  last time, Save, Save as, Close) and Text (comment on or off, count lines and words, side by
  side, Colours, Encoding, Line endings) on top, each with its key; the left side's big buttons
  are gone. A file keeps its encoding (UTF-8, with or without the mark, or Latin-1) and its line
  endings (Windows' CRLF were quietly turned into LF before); both can be changed for the next
  Save. New in libslynx: sx_menubar, sx_code_count.
- **Versions** (thanks, brobr and SCerovec): slynxsys → Documentation → About slynx shows the
  version, the build (git: "0.1.7-12-g82b773f", 12 changes after 0.1.7), when and on what system
  (distro and processor, never the computer's name) it was built, with Copy for a bug report;
  `slynxsys --version` and `slynx-wm --version` print it, the sidebar's foot shows the version.
  Built with SOURCE_DATE_EPOCH if set, so builds stay the same.
- **Bigger title bars** (Appearance → Fonts → Title bars): Normal, Bigger or Biggest; the bar,
  its text, the buttons and the window's little icon grow together. The same in every theme, like
  the fonts (title-size).
- **Icon colours** (Appearance → Edit → Icons → Colours): the two they're drawn in; set them and
  they're yours (the same twice for one colour), ↺ gives the theme's back. The theme's are now
  made to stand out from the background, so pale ones no longer wash out on light themes. The
  desktop's colours got a ↺ too (the theme's gradient again).
- **slynxbar: opacity down to 0 %** (thanks, random_guy): the background can go away completely,
  and what is on the bar (icons, clock, text) floats over the desktop.
- **slynxbar: pinned programs follow the theme**: after a theme change (or new icon colours) the
  launchers and drawers kept their old colours until the bar restarted; now they change with
  the rest.
- **The dice is a slynx icon**: 🎲 (an emoji in full colour) is now a die drawn like slynx's other
  icons, in the theme's colours (Appearance → Edit, slynxterm's colours).
- **Defaults: the terminal** (thanks, SCerovec): slynxsys → Defaults → Terminal, the one every slynx
  program opens (the keys, the menu, Terminal here, slynxsys' tools) and $TERMINAL in a slynx
  session; not chosen: slynxterm, as before. A program run in it gets the terminal's own flag
  (-e; xfce4-terminal and terminator -x; gnome-terminal --; kitty and foot none).
- **slynxsys: a greyed control greys its name too**: a row's label (e.g. Appearance → Screen's
  frame rate sliders without slynxcap) looked active next to its greyed control.
- **The bar's calendar: a holiday's name on mouseover**: the mouse on a tinted day shows its
  holiday (all of them, if a day has several); the line under the month cut them off.
- **slynxedit: Replace… in the find bar**: Ctrl+F, then Replace… opens the same bar up to find and
  replace, with what you looked for kept (as Ctrl+H).

## 0.1.7

- **A notification closes on a click anywhere on it**: a click on its title or text did nothing,
  only one on the bubble's edge closed it. Its buttons work as before.
- **The puking cat, drawn properly**: hunched, head down, a drop and a little pile, after a
  warning sign (it had X eyes and looked dead).
- **millerSX: a trash button in the toolbar** (thanks, brobr): a click opens the trash, a right
  click empties it. Its icon is a cat, asleep while the trash is empty (the new lying cat) and
  being sick when it's full, and it changes as soon as something lands in the trash. slynxsys →
  Programs → millerSX → **Trash**: the button, the bookmark line, a cat or a bin.
- libslynx: a button can have a right click of its own and an icon as big as it lets it.
- **slynxlock: you choose the text under the line** (thanks, SCerovec): slynxsys → Programs →
  slynxlock picks fortune's collections (the ones installed), only fortunes with certain words
  ("Twain, Wilde": one of them at random every time), or the MOTD instead, or nothing.
- **The bar's calendar: two or three months** (thanks, SCerovec), under each other, each with its
  holidays: two is this one and the next, three the one before as well. As many as fit on the
  screen. Fetch now gets last year's holidays too, so January's neighbour has them.
- **slynxsys → slynxbar, tidied**: the calendar's and the clipboard's settings moved from their own
  pages (Programs → slynxcal, slynxclip) to Widgets → Clock and Clipboard, where a right click on
  the clock now goes. Each widget there has
  its icon and name like Documentation → Programs, Clock right after Tray. The open windows'
  switches (for all bars) are back on the Bars tab, at the top.
- **The bar's music: a preferred player**: with two open, the widget follows the one that began
  playing last. "Always prefer this one" in its menu (or slynxsys → slynxbar → Widgets → Music)
  keeps it on yours whenever it's open, whatever else plays.
- **The bar's music: MPD, and buttons** (thanks, SCerovec): MPD is one more player, straight over
  its own protocol, found by itself on this machine if MPD is installed (slynxsys → slynxbar →
  Widgets → Music → MPD: On this computer, Elsewhere… host:port, or Off), with a playlist editor
  to open from the menu: the MPD clients installed (Cantata, ymuse, ncmpcpp in your terminal …) or
  a command. Preferred player: a list of the players and browsers installed, and MPD.
  ⏮ ⏯ ⏹ ⏭ on the bar if you want them, for every player; what a player can't do stays dim. Stop in
  the menu too; a right click on the music opens its settings.

- **No black screen during a film or a game** (thanks, SCerovec): X's own screen saver blanked
  after 10 minutes without a key, past everything slynx-power decides. While slynx-power runs, X's
  own times are 0 (it dims and turns off itself, as System → Power says), and X gets its own back
  when it ends. A fullscreen window in front now keeps the screen on by itself too, also without
  the compositor's direct mode.

- **slynxterm: Start in** (thanks, brobr): slynxsys → slynxterm → Features → Start in: home (as
  it comes), Desktop or a folder of yours, for every new terminal (menu, bar, keys, the one at
  login). Opened in a folder (millerSX's Terminal here, New window) it still starts there. The login
  terminal no longer goes to ~/Desktop by itself.

- **The bar: "Windows of all workspaces" off works on every bar**: a bar without the workspace
  numbers on it showed every workspace's windows, switch or not (it only counted the workspaces
  with the numbers there).

- **slynxnav: no more hand-written entries**: [entry Name] command=… in nav.conf put a bare command
  into the menu, past everything slynxsys shows. Gone: something of your own goes in as a launcher
  (a .desktop file in ~/.local/share/applications), then slynxsys → slynxnav has it like any
  program. In a category, "New category…" is no longer offered on a program (it looked like it
  would make one inside: there are only categories at the top).

- **slynxsys → Power: the power symbol** instead of a battery, and **the bar's cable connection
  as three joined computers** instead of a plug (thanks, random_guy): a desktop has no battery, and
  the plug looked like power, not like eth0.

- **-Dkeyring=disabled, for older systems** (thanks, random_guy): the keyring and slynxvault need
  OpenSSL 3.2 (Argon2id); without them OpenSSL 1.1.1 is enough (Slackware 15.0, Debian 12).
  slynx-keyring is then only polkit's agent (the administrator's password), slynxsys has no
  Passwords & keyring and no slynxvault. Not tried on a real 15.0 yet.

- **slynxedit: colours chosen by hand, and BBCode**: a right click on a file's tab → Colours,
  by its name or any of the languages (Markdown in a file without an ending, BBCode in a .txt …),
  while it's open. BBCode is new: forum posts' tags in the tag colour, what's inside [QUOTE]…[/QUOTE]
  quiet; .bbcode files get it by themselves.

- **A fourth theme: TheOriginalSlynx**: green on deep plum, the desktop from yellow into violet;
  the colours slynx was made in.

- **slynxedit: the find bar lets you write**: open, it took every Enter as "the next one", also
  back in the text. Now Enter is the bar's only in its own fields; in the text it's a new line, the
  bar stays open and quiet. A × at its right end closes it (as Escape).

- **slynxterm: a selection no longer stays lit** (thanks, brobr): typing, or a program switching to
  its own screen (mc, sbopkg, dialog, vim), takes the highlight away, so nothing shines through. What
  was selected is still there for a middle click.

## 0.1.6

- **Alt+F2: a program you ran there once isn't suggested twice** (random_guy, AIcoveSX): the run box
  listed your history and every program in PATH, so one from both showed two times.
- **Your menu: an icon for a category** (brobr): Programs → slynxnav → Your menu, right click on a
  category → Icon…: slynx's category and place icons to pick from, or As it comes. Saved with Apply
  (nav.conf, [category-icons]); the menu shows it when "Icons in the menu" is on. Renaming keeps it.
- **108 new slynx icons to choose from**: useful categories (music, video, photos,
  chat, mail, writing, money, books, calendar, maps, 3D …), funny ones (lynx paw, rubber duck,
  coffee, rocket, ghost, puking cat …), weather, sport, music (guitars, piano, drum, vinyl …),
  nature, animals (fox, owl, bear, whale …), the fun languages' (LOLCAT, pirate, wizard) and
  Wienerisch (Melange, Riesenrad, Sachertorte, Schnitzel). The Icon… window shows them in groups.
- **Documentation → Icons shows every icon**: the menu's categories, the new groups, slynxsys',
  the actions and the status icons too (it showed programs, places, files, emblems and letters only),
  under translated headings.
- **slynxbar: "Windows of all workspaces" greyed out with one workspace** (brobr): slynx starts with one,
  so the switch had nothing to show; now it says where more are set (Appearance → Workspaces).
- **Workspaces: "Free" instead of "None"** (brobr): a workspace without a template is called Free, and
  under Zones it says so (no tiling, windows open where they like) instead of showing nothing.
- **slynxbar: minimised windows quiet in a group's list** (brobr): a click on a grouped button lists its
  windows, and the minimised ones show quiet (as XFCE does); a click still brings them back.
- **Updates: SlackBuilds without slackpkg** (brobr): with sbopkg or sbotools and no slackpkg list, the page
  still shows your SlackBuilds and how many need an update (it showed nothing before). An empty copy of
  the SlackBuilds isn't called up to date.
- **Frame rate limit without slynxcap** (brobr): Appearance → Screen greys the limit out while the
  module isn't loaded (your values stay) and says why, with a button to System → Frame rate limit;
  that page now explains why slynxcap comes as source: Xorg only loads a module built against itself.
  slynxcap is highly experimental: build it and use it at your own risk.
- **slynxterm: suggestions as you type** (SCerovec): Programs → slynxterm → Features, "Suggestions as
  you type", off by default, bash only. The rest of a command shows quiet after the cursor, from what
  you typed in that window, your bash history, then slynx's list (data/term-words: common Slackware
  commands, nothing destructive; add yours by pull request). → takes it; it's never run. bash marks its
  prompt itself (PROMPT_COMMAND from slynxterm, nothing written into your .bashrc); without the marks
  (another shell, a password prompt, vim, ssh, tmux) nothing is suggested.
- **slynxterm: an own start command** (SCerovec): slynxsys → Programs → slynxterm has two tabs now,
  Looks (font, colours, cursor, title) and Features. Features: "Own start command", off by default; on,
  the field shows what runs now (your shell) to change: bash -l, tmux new -A -s main, ssh myserver …
  A program slynx asks for (ssh, an update in a terminal) still starts that program. If your command
  fails, the window stays and says how it ended. The terminal key is shown there, with a button to
  System → Keys, where it's changed.
- **Security → Updates: sbotools too** (SCerovec): your SBo packages are compared with sbotools' tree
  (SBO_HOME/repo from /etc/sbotools/sbotools.conf, /var/lib/sbotools/repo by default; LOCAL_OVERRIDES
  first) as with sbopkg's, › runs sboupgrade in a terminal, sbotools.conf is in the Edit row. Each tool
  only when it's installed; with both, a package comes from the one that has it (sbopkg first).
  Syncing stays yours (sbocheck), as sbopkg -r.
- **slynxterm: dialog and other ncurses programs in a C or Latin-1 locale** (slackpkg's lists): lines
  came out one piece long, the columns slid left and the shadow's black cells sat in the middle.
  ncurses writes a run as one character and "repeat it" (REP, which xterm-256color says the terminal
  has), and slynxterm skipped the repeat; now it repeats it, as xterm.
- **A picture per monitor** (SCerovec): slynxsys → Appearance → Edit, under the picture: "A picture per
  monitor", shown with two monitors or more. On, each monitor has its own row (left to right, by its
  name: eDP, HDMI-A-0) with Choose… and The theme's; a monitor keeps its picture when another is
  plugged in or out. This computer's, not the theme's: saved at once in ~/.config/slynx/wm, and
  slynx-wm paints it at once. Strength and the theme's colours stay the theme's.
- **Desktops get a Power page of their own** (random_guy): without a battery there's no Battery section,
  one set of times under "When it's left alone" instead of Plugged in / On battery, and no battery
  warnings; without a lid nothing about closing it. Laptops see it as before. A lid is
  /proc/acpi/button/lid or an input device with the lid switch.
- **A wireless mouse's battery is no laptop battery**: a Battery with scope "Device" (mice, keyboards,
  gamepads) is skipped. Before, a desktop with one counted as a laptop, and its low battery could put
  the computer to sleep ("Sleep by itself at"); slynx-power, slynxbar and slynxsys all read it the
  same way.

- **Security → Updates: Edit greylist** (SCerovec): slackpkg+'s /etc/slackpkg/greylist (shown in
  slackpkg, but not ticked) opens like the blacklist and is saved through slynx-roothelper.

- **slynxshot saves PNG, JPG or WebP** (random_guy): a list beside the name in the window after the
  picture; the name's ending follows it, and a name typed or chosen with .jpg, .jpeg, .webp or .png
  says the format. The last format saved stays. WebP is lossless (as sharp as PNG, about half the
  size); JPG at slynxsys → Programs → slynxshot → JPG quality (90). The clipboard stays PNG.

- **Alt + drag can be switched off** (SCerovec, Blender): slynxsys → Keys, under the fixed keys, "Alt +
  drag moves and resizes", on by default. Off: slynx-wm leaves every Alt+click to the program; windows
  still move by the title bar, Alt+F7, Alt+F8. Changes at once, no restart.

## 0.1.5.2

- HOTFIX - Keyboard: each layout is one line, setxkbmap -layout NAME. Login sets the first, the bar's Keyboard widget sets the one you click. No variants, no switch key, nothing merged. Relog needed.
- **millerSX: the preview's text can be copied** (SCerovec): a text file's start and an archive's
  list lie in a read-only text box: drag over the lines, Ctrl+C copies, a middle click in another
  program pastes. Nothing can be typed or pasted into it, nothing is ever written.
- **Text boxes select with the mouse**: every box of several lines (slynxsys, AIcoveSX …) marks
  what you drag over, not only everything with Ctrl+A; typing, Ctrl+X and Ctrl+V act on what's
  marked, and a middle click elsewhere pastes it. For programs: `sx_textbox_readonly` (a text to
  read and copy from: no frame, no cursor) and `sx_textbox_font`.

## 0.1.5

- **slynxsvg, a small drawing editor** (reworked): shapes of points, lines and Bézier curves, filled,
  outlined or both, with a width. Click to add a point (after the chosen end, else a new shape), on
  a line to put one in; Shift or a frame chooses several, dragged together; Delete, M merges (two
  ends join or close), B curve with handles, C close, N new shape, G grid, undo. New, Open, Save,
  Save as. Reads paths, rectangles, circles, ellipses, lines and polygons with their transforms;
  writes clean paths in the slynx gradient. No text.
- **slynxbar: Music** (new widget): the player that plays (MPRIS: VLC, Strawberry, Spotify, the
  browsers, Audacious with its plugin, mpv with mpv-mpris), its note and "artist – title"; faint
  with no player. A click: Play/Pause, Next, Previous, which player to follow, Show it. The media
  keys work, and `slynxbar --music play-pause | next | previous` for your own keys.
- **slynxbar's status icons are slynx's own**: network, sound, battery, clipboard and music in the
  icon style and the theme's gradient, the same with any icon theme, new colours with a new theme.
- slynxbar's clock keeps one width: a narrower second or day no longer moves its neighbours.
- slynxsys → Programs → slynxbar: tabs **Bars** and **Widgets**; Widgets lists every widget with its
  settings or the page that has them. Clock, grouping, all workspaces and workspace hover are one
  setting for all bars. Programs shows its programs as a column, as System does, their names in
  colour.
- **slynxbar: Keyboard** (new widget, add it in slynxsys → slynxbar): the layout in use by its
  name; a click lists the active layouts, the one in use ticked, a click switches. X tells the bar
  when it changes, Win + Space included.
- **System → Input → Keyboard, reworked**: your own layouts on top (one file each, by its name,
  Edit and Delete, Create new under them), seen at once when a file is added or removed. Active
  layouts with the switch key beside the heading; a row is one layout, ↑ ↓ Remove. Its dropdown
  has every layout X knows, the ones with variants as a fly-out (German → German (no dead keys) …).
- The layout editor takes the whole window and grows with it; Save closes it.
- **System → Keys**: the keys 2/3, what's fixed 1/3 (each key on one line); Fixed keys (was
  "Always") as a table, the keys in bold. Remapped keys at the top right: a left Alt, Ctrl, Super
  or Shift an active layout puts something else on (my_keyboard: Left Alt → AltGr).
- Layouts that are gone no longer break the others: at login (and every change) a layout whose
  file is missing is left out, the rest are set, and X is only told the names of what it really
  has. On the page such a row says "my_keyboard_game (missing)" and isn't kept. Delete names the file
  ("Delete test?") and a double click doesn't confirm it; your own layouts stay in the order you
  made them; Add a layout opens the menu instead of copying the last row.
- Every list's bar can be dragged (Updates' 675 packages, the passwords …): it gets wider under the
  mouse; a click beside it jumps there. Before only the wheel moved a list.
- Lists with columns: when they don't fit, the widest columns give way (cut with …) and the last
  keeps room. Security → Updates takes the whole width, each package with the start of its
  description, and the new packages on top (what slackpkg install-new would bring, from the same
  mirror: its ChangeLog's Added, Split, Renamed …, not installed here).
- Updates: a blacklisted package (the kernel) has ⤓, and "Download all blacklisted" fetches them
  all: from slackpkg's mirror (slackpkg+'s for its repositories) into Downloads, each checked
  against slackpkg's CHECKSUMS.md5. Installing stays yours.
- Updates: security fixes have a ⚠ sign, the blacklisted come right after the new ones. Your
  SlackBuilds (_SBo) against sbopkg's active repository, read from sbopkg.conf and its repos.d
  (SBo 15.0, or Ponce's SBo-git current, …): a different version or build is listed, with its
  README. Every _SBo package is listed, the same ones with their version, those not in it
  marked.
- Updates: Edit opens slackpkg's mirrors, blacklist, slackpkgplus.conf and sbopkg's sbopkg.conf,
  blacklist (the ones there) in a window: lines in use in the accent, comments quiet, and "Only
  active lines" to see just those; Save writes it through slynx-roothelper.
- Text boxes' bars can be dragged too (the layout editor, notes …), like the lists'.
- Lists can have a row of their columns' names; a click sorts by that column, again the other way
  (Updates: name, version, source, description). Updates: your SlackBuilds right under the new
  packages, "SBo" in front; › on a newer one updates it in a terminal (sbopkg -i); ⓘ is always the
  last icon. "Download all blacklisted" is gone again: ⤓ per package.
- Security → Open ports: the whole width, its columns' names to sort by, ⚠ for what every network
  can reach, and Used for: the program's package (from Slackware's package records), else what
  /etc/services notes for the port. Name all brings root's programs' files too.
- Security → Firewall: Allowed in is a table, Port · Protocol · Program · Used for · Who may connect.
- Security → Passwords & keyring → Saved passwords… (new window): the programs' own saved passwords,
  read only: the Chromium family (Chromium, Chrome, Brave, Vivaldi, Opera, Edge), the Mozilla
  family (Firefox, LibreWolf, Waterfox, Thunderbird; its primary password asked when it has one)
  and the keyring. Site · User · Password · Last used to sort, a search, each shown or copied, and
  Export… into Documents as a CSV browsers import. Nothing is written into the programs.
  The page's own list is Saved passwords too: the keyring's entries and every program's logins,
  Name · Where, to sort; a program locked with its primary password has a row that opens the window.
- Security → Browsers: also Vivaldi and the Mozilla family (Firefox, LibreWolf, Waterfox,
  Thunderbird): their add-ons with who put them there, on or off, what they may do. Block for
  Firefox too (its documented /etc/firefox/policies/policies.json, the file's other policies kept);
  where a browser's policies are read isn't documented (Vivaldi, LibreWolf, Waterfox, Thunderbird),
  ⊘ says so instead of pretending.
- Themes' previews look like a screen: 16:10, the wallpaper or gradient all over, a window left of
  the middle with its title bar as slynx-wm draws it (icon, title, pin, –, □, ×), a sidebar, a field
  with the focus, a switch, a list, Revert and Apply; no terminal any more.
- slynxnav: Icons in the menu (slynxsys → Programs → slynxnav, off as it comes): each program with
  its icon, each category with slynx's own (new: a pencil, < / >, a cap, a gamepad, a picture, the
  globe, a film strip, a briefcase, a flask, the chip, a box), every label lined up after them.
  libslynx menus: sx_menu_icon, an icon for an item.
- slynx-wm: no invisible resize strip on the desktop any more. A hidden window (minimised, on
  another workspace, behind in its stack) that resized itself (Chromium does) got its strip back
  where it had been: the bottom-right arrow on the empty desktop, and a click there began a
  resize. The strip is only there while its window is shown; a click inside a window's own area
  on its strip hides the strip instead of resizing.
- millerSX: the trash first in Bookmarks.
- "Root password" wherever slynx asked for "the administrator's".
  The page reads itself again when a package was installed meanwhile.

## 0.1

- **slynxvault: your passwords** (new): your own logins in one file that only your master password
  opens, Argon2id (256 MiB a guess) and AES-256-GCM, the names sealed too. A page of slynxsys:
  Programs → slynxvault (the menu's slynxvault opens it). The list with show, copy (the clipboard
  forgets a password after 45 seconds), copy user, edit, delete; New… with a strong password ready;
  Import… right on the page from pass, the keyring (a copy), Chromium, a CSV export or a slynxvault
  export, ticked by type; Export… and Change master password… in its Settings. It locks after 5
  minutes without use and when you leave the page. Security → Passwords & keyring is the keyring's
  again; its old pass list is gone (the pass store stays on disk, Import… reads it).
- **slynxterm opens links**: Ctrl + click on an address (http://, https://, file://, www.) opens
  it in your browser; in a program that uses the mouse (mc, vim, htop) it's Ctrl+Shift+click.
- **slynxterm finds**: Ctrl+Shift+F opens a find bar at the bottom. Enter takes the next one up
  the scrollback, Shift+Enter the one below, Escape closes it; what it finds is selected
  (Ctrl+Shift+C copies it).
- **slynxterm's usual keys**: Ctrl+Shift+A selects all, Ctrl+Shift+N opens a new window in the same
  folder, Shift+Home and Shift+End go to the top and the bottom of the scrollback. All of them in
  slynxsys → Documentation → Keys.
- **Tall or wide only** (SCerovec): a middle click on a window's □ makes it only as tall as the
  screen, a right click only as wide; the same click again brings it back. Programs that ask for
  just one direction get just that.
- **The keyring explains itself, and can go** (brobr): slynxsys → Security → Passwords & keyring
  says what the keyring is (where programs keep their own secrets, locked with your login password)
  and what the passwords are (your own logins, locked with your GnuPG key). With the slynx keyring
  on: Switch it off… (what's in it stays, locked) or Delete it… (everything in it goes at the next
  login). Both ask first and say who keeps your programs' secrets then: the system's keyring, or
  nobody, which leaves programs like Chromium keeping their passwords almost unprotected.
- **slynxedit's folder side: wider, narrower, hidden** (brobr): drag the edge between the folder and
  the files; dragged nearly shut, the folder hides and the file gets the whole window. A double
  click on that edge, or Ctrl+B, hides or shows it. It's kept for next time.
- **A right-click menu in the editors** (brobr): Undo, Redo, Cut, Copy, Paste and Select all, with
  their keys beside them, in slynxedit and AIcoveSX's editors. A right click outside the
  selection puts the cursor there first, so Paste goes where you clicked.
- **Clicks next to a zone's edge** (brobr): a window in a zone no longer has a resize edge
  outside it. That edge lay over its neighbour, so a click just inside the neighbour went to the
  wrong window, with a resize pointer that did nothing.
- **The lock screen's fortune can go** (glorsplitz): slynxsys → Programs → slynxlock, a page of
  its own for the locked screen. On as before; off, slynxlock doesn't even run fortune.
- **No more stray resize arrow** (SCerovec, there since the start): a window that came to a still mouse
  (a workspace switch, back from minimised, a program showing its window) showed the arrow its edge
  had last time, often the bottom-right one, until the mouse moved. Now it gets the right one at once.
- **The menu keeps all its programs** (SCerovec): nav.conf was read in pieces of 4096 bytes, and the
  line with the menu's programs (or a category's) was cut after about 100 to 160 of them; the rest
  was gone, and a save from slynxsys made that for good. Now every line is read whole: no limit.
- **Alt+Tab over all workspaces** (SCerovec): slynxsys → Workspaces → "Alt+Tab: windows of all
  workspaces", off by default. This workspace's windows stay on top with their live pictures; under
  them a line for each other workspace (W2, W3 …) with its windows, all one size: icon and title on
  two lines. No pictures for those: a window on another workspace isn't drawn, and keeping a copy of
  each would cost memory all day. Picking one goes to its workspace. Up to 64 windows.
- **Windows of all workspaces on the bars**, as in XFCE: slynxsys → Programs → slynxbar, one switch
  for all bars, off by default. After this workspace's windows come the others', dimmed, with
  "W2 · " before the title; a click goes there. Grouped only with their own workspace's.
- **Bars swap instead of saying no** (brobr): in slynxsys → Programs → slynxbar, putting a bar on an
  edge another bar is on swaps them (the status line says so), and a bar switched on where one already
  is takes the first free edge. The row on top names each one with its place: Bar 1 · Bottom,
  Bar 2 · Top, Bar 3 · off. Bar 1 stays your main bar wherever it goes; Apply always works.
- **Scroll on the desktop changes workspace**, as in XFCE: slynxsys → Workspaces, off by default. The
  wheel on the bare desktop goes to the workspace before or after, stopping at the first and last;
  over a window it stays the window's. Like everything on that page, it's saved the moment you flip it.
- **AIcoveSX lets a model finish**: the idle stop (10 minutes by default) counted from Send, so a
  model that read or thought longer than that was stopped halfway and no answer came. A model with
  an answer open counts as busy now: reading a long text, thinking or writing.

## 0.0.9.2

- **The lock screen opens again**: in 0.0.9.1 the right password (or finger) closed the lock
  screen and it came straight back, every time. Only a login on another console got you in.

## 0.0.9.1

- **The lock screen and fingerprints** (brobr): PAM runs on the side from the moment the screen
  locks. With fprintd set up, a finger alone opens it; what PAM says ("Place your finger on the
  fingerprint reader") shows under the line; the screen never freezes while PAM waits (the first
  try was always "wrong", once it seemed frozen). Without a fingerprint reader nothing changes.
- **millerSX in a short window** (brobr): the preview's details no longer lie over the Gallery |
  Details bar and the name; what doesn't fit at the bottom is left out.

## 0.0.9

- **A full bar keeps its clock**: a bar's layout was cut after 255 characters (about 23 launchers),
  so the end of it, the clock first, was lost, and slynxsys saved it that way: settings of any
  length now (put the clock back in slynxsys → slynxbar if it went). A bar that really is full: the
  right side keeps its place, the launchers that don't fit go behind a **»**, the windows get
  narrower, then group by program, then go behind their own **»**.
- **Long menus scroll**: every slynx menu is at most three quarters of the screen; the wheel, the
  arrows at its ends, Home, End, Page Up and Page Down. The menu has a **slynx** group with slynx's
  own programs.
- **slynxcontrol** says how many windows more there are than cards.
- **A window's menu** on a right click on its title bar or its button on a bar (Alt+Space as
  before), with Always on top, On every workspace and Add to a bar… new in it. **Maximise** from it
  works (it was asked twice and undid itself; so was any program asking for both halves at once).
- **A title bar never leaves the screen**: not above the top (or under a top bar), dragged, resized
  or placed by its program; its title bar stays above a bottom bar, and a part of it on the screen
  at the sides (random_guy's slynxterm out of reach).
- **slynxcontrol on any key**: slynxsys → System → Keys → Open slynxcontrol, Super (tapped alone)
  as before; another key for a keyboard without one (dchmelik's Model M), or both.
- **Fullscreen over the bars**: Alt+F11 (or a game going fullscreen) covered everything but the
  bars; now the bars too, and back out they're on top again (SCerovec). A new window while a
  fullscreen one is in front keeps the bars right; an autohidden bar doesn't pop over a fullscreen
  window when the mouse touches the edge.
- **The lock screen**: an eye to show the password (random_guy), and a fortune under the line when
  the system has fortune, as on a console login (old Latin-1 fortunes and their typewriter
  underlining shown right, no boxes).
- **A battery on the bar**: how full, charging, resting at the charge limit, low; how long (to the
  charge limit, not to 100 %); a click opens Power. New bars have it, existing ones add "Battery".
- **Workspace flyout**: rest the mouse on a workspace's number on slynxbar and it shows that
  workspace small, its windows as frames with icon and title; a click goes there. Off as it comes
  (slynxsys → slynxbar).
- **Sleeping a second time locks first again**: after waking, slynx-power asked elogind too early
  for its "wait for the lock" and was told no; it asks again until yes now.
- **Terminal themes** (SCerovec): slynxterm's colours are their own now, apart from the desktop theme.
  Night, Paper, Solarized dark and light (credited: the Credits page), Haze and Mist (soft, pastel), slynx (the
  logo's yellow and cyan), Mars, Theme colours; your own from the colour wheel (red and green stay the
  desktop theme's), every colour editable with a warning where one is hard to read, a live preview;
  Save as…, Import…, Export…. All 16 colours change (before: only background and text). Nothing
  changes until you pick one. "Code in these colours too": slynxedit (and every code view) in the
  terminal theme, live; off by default.
- **slynxshot: a region's delay comes after choosing it** (SCerovec): the frame first, then the
  seconds (open a menu or a tooltip in it), then the picture; before, the screen was frozen after
  the delay and the region chosen on that.
- **slynxshot: the region's hint is only "Esc: cancel"** (the list of ways looked like buttons; how
  to take it was chosen before).
- **slynxshot: Save as…** beside the name: millerSX's save dialog, in your Pictures folder (SCerovec).
- **Default programs: any program** (SCerovec): Other… at the end of each list opens the whole menu;
  a program whose launcher doesn't say it opens that kind (Slackware's Thunderbird and SeaMonkey for
  mail) can be chosen, and it stays in the list once it's the default.
- **The Themes gallery shows each theme's wallpaper** (SCerovec): the previews lost it, a value read
  from a theme file was overwritten by the next one read (mars's lynx too).
- **Keys that are taken ask first**: typed or set, a key another action (or one of your own) has
  shows a red note beside it, and Set… or Apply asks "taken by …: use it here instead?"; yes takes it
  from the other, so a key always does one thing (before, a taken key was saved and quietly didn't
  work). Typos and slynx's fixed keys (Alt+Tab, Print …) are flagged too. The Keys page in German and
  Greek.
- **Off after install, one switch each**: the firewall, the traffic guard, the D-Bus guard (On demand)
  and the frame rate limit. Switched on: on now and at every boot or login; off: off in both. The
  firewall's and the guard's separate "On at boot" are gone; slynxtraffic's Start and Stop are the
  guard's switch. The keyring stays as it is: on for a new user.
- **The firewall at boot** works again where an older slynx wrote `/etc/rc.d/rc.firewall` (it called
  a helper that has a new name since): installing slynx puts it right. The page says when the
  firewall should have come up at boot and didn't.
- **System → Frame rate limit**: whether slynxcap is there for the Xorg that runs, how to build it
  when it isn't, and its switch (no more copying the conf file by hand).
- **slynxterm draws boxes**: dialog (pkgtool, slackpkg), mc, alsamixer and tmux drew their frames as
  `lqqqk` / `x` / `mqqqj` (SCerovec); the line drawing set is understood now, and every box and block
  character (lines, double and heavy ones, rounded corners, shades) is drawn edge to edge, no gaps
  between rows.
- **slynxterm: the cursor** as a full cell, a thin line or an underline, blinking if you like; a
  program may ask for another one while it runs (vim's thin line while you type).
- **slynxterm: scrollback** of 5 000, 10 000, 20 000 or 50 000 lines (slynxsys → slynxterm); and the
  **bell** can flash the window.
- **The charge limit at boot** too, if you switch it on (Power → Also at boot); and slynx-power sets
  the limit again when a battery or its firmware forgets it.
- **AIcoveSX**: a menu bar (Personas, Writing, Jobs, Settings).
- **Fixes**: a fortune with an empty line on the lock screen is drawn right (it could crash
  slynxlock); a diff's removed lines stay red in the terminal's colours; the battery's tooltip follows
  a new charge limit; long theme colour names in a terminal theme are kept.

## 0.0.8

- **Alt+Tab** with a window switcher: held, every window of the workspace side by side, a preview
  and its title each; a quick tap still just goes to the window before.
- **slynxcal**: a click on the bar's clock shows the month (today and the weekends in the theme's
  colours, the wheel for the months); a right click its settings: the clock in 24 or 12 hours, the
  week's first day, a calendar program. **Public holidays** if you want them (Fetch now, from
  Nager.Date; slynxcal itself never goes online).
- **Language & locale**: the locale (dates, money, paper, units …) for the whole session, the
  language apart from it (Greece and English together); English when slynx hasn't got the
  locale's language. **More languages…** fetches the fun ones in one step, **Import…** takes a .po
  or .mo.
- **Your own keys**: a key and a command each (slynxsys → System → Keys → Your own).
- **The lock screen** without a box: your desktop, a line to write on, its colour always
  standing out from what's behind it.
- **Suspend** in the menu and on Ctrl+Alt+Delete, **Hibernate** where the machine can.
- Alt+F2 and every field with suggestions: ↓ ↑ and Enter; up to 64 suggestions, scrolling; `-` and
  `_` match each other.
- slynxbar takes 50 launchers and drawers (more than 32 vanished).
- The session files carry the full path to slynx-session (SDDM and XDM list source installs too).
- `extras/slynx-clean`: takes away again what slynx wrote outside its package.

## 0.0.7

- **Tiling**: a template per workspace (halves, top and bottom, thirds, 2×2), tabs, drag and drop
  between zones, gaps, the zones' programs at login.
- **Up to 8 workspaces**, on their own tab; a restart of slynx-wm keeps the one you were on.
- **Up to four bars** at any edge, each with its own layout, size, hiding and background.
- **The pin** on every window: always on top.
- A font picker, theme Import… and Export…, one wallpaper that comes with slynx.
- Tooltips, menus and popups stay on their monitor.
- **The traffic guard is off at boot** unless you switch it on (slynxsys → Security → Traffic,
  with slynxtraffic inside); no nft message at the first start after boot.
