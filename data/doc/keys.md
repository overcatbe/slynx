# Keys

slynx programs keep what you do often on keys. This is the list.

## Everywhere

Most of these can be changed (or switched off) in slynxsys → System → Keys. A key does one thing:
one that's taken there asks first ("Alt+F7 is taken by …: use it here instead?"; yes takes it from
the other), and Alt+Tab, Print, the workspaces' keys, Ctrl+Alt+Escape and the consoles are always
slynx's. A left Alt, Ctrl, Super or Shift that an active layout puts something else on is listed
at the Keys page's top right, under Remapped keys (my_keyboard: Left Alt → AltGr).

| Keys | What |
|---|---|
| Super | slynxcontrol: pinned programs, all apps, every window, the system (no Super key: give it another) |
| Alt+Tab, Alt+Shift+Tab | the window before; held: this workspace's windows side by side, each a preview and its title (Tab, Shift+Tab or ← → move, letting go of Alt switches, Escape stays, a click picks one). With slynxsys → Workspaces → "Alt+Tab: windows of all workspaces" on, the other workspaces' windows come under them, a line each (W2, W3 …): icon and title, no preview; picking one goes there |
| Alt+F2 | run a command (also "Run…" in the menu) |
| Alt+F1, Ctrl+Escape | the menu |
| Ctrl+Alt+T | a terminal |
| Super+E | the file manager |
| Super+L, Ctrl+Alt+L | lock the screen |
| Ctrl+Alt+Delete | lock, suspend, log out, restart or shut down |
| Ctrl+Shift+Escape | the task manager: what is running, to find and end it ([slynxsys → System → Task manager](page:system/tasks)) |
| Alt+F4 | close the window |
| Alt+Space | the window's menu |
| Super+D | show the desktop; again: the windows come back |
| Super+Up | maximise |
| Super+Down | restore; then minimise |
| Super+Left / Super+Right | the left / right half of the screen |
| Alt+F10 | maximise or restore |
| Alt+F11 | fullscreen or back |
| Alt+F7 / Alt+F8 | move / resize with the keyboard: the mouse or the arrows (Shift: a pixel), a click or Enter ends it, Escape puts it back |
| Ctrl+Alt+Left / Right, Ctrl+Alt+1 … 8 | workspaces; with Shift the window goes along |
| Super+PgDn / Super+PgUp | the next / previous window in a tiling zone's stack |
| Print, Super+Shift+S | a picture of the screen; of a part |
| Alt + left drag | move a window (can be switched off in [System → Keys](page:system/keys), for programs that use Alt + click themselves, such as Blender) |
| Alt + right drag | resize a window (the same switch) |
| Ctrl+Alt+Escape | something holds the mouse and won't let go: it's freed |
| your own | a key and a command each, in [slynxsys → System → Keys](page:system/keys) → Your own (e.g. Super+KP_Add: `wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%+`); a key that's taken asks first |

## The menu

| Keys | What |
|---|---|
| Up / Down | move through it |
| Right / Left | open / close a submenu |
| Enter | choose |
| Esc | close |

## slynxterm (the terminal)

| Keys | What |
|---|---|
| Ctrl+Shift+C | copy the selection |
| Ctrl+Shift+V | paste |
| Shift+Insert, middle click | paste what's selected |
| Ctrl+Shift+A | select all |
| Ctrl+Shift+F | find in the scrollback: Enter the next one up, Shift+Enter down, Escape done |
| Ctrl+Shift+N | a new window, in the same folder |
| Shift+PgUp / Shift+PgDn, the wheel | scroll back and forth |
| Shift+Home / Shift+End | to the top / the bottom of the scrollback |
| mouse | select; a double click takes a word |
| Ctrl + click | open an address (http://, https://, file://, www.) |
| Shift + mouse | when a program uses the mouse (vim, mc, htop): select and scroll anyway (Ctrl+Shift+click opens an address) |
| right click | Copy, Paste, Select all, New window |

## The command line (bash and most shells)

| Keys | What |
|---|---|
| Ctrl+A, Home | to the start of the line |
| Ctrl+E, End | to the end of the line |
| Ctrl+Left / Ctrl+Right | a word back / forward |
| Ctrl+U | delete everything before the cursor |
| Ctrl+K | delete everything after the cursor |
| Ctrl+W | delete the word before the cursor |
| Ctrl+Y | put back what was just deleted |
| Up / Down | the commands before (history) |
| Ctrl+R | search the history |
| Ctrl+L | clear the screen |
| Ctrl+C | stop what runs |
| Ctrl+D | end (on an empty line: close the shell) |
| Tab | complete a name; twice: show the choices |

## millerSX (the file manager)

| Keys | What |
|---|---|
| Left / Right | the column before / into the picked folder |
| Up / Down, PgUp / PgDn, Home / End | move in the column |
| Backspace, Alt+Up | up one level |
| Enter, double click | open (a program or a launcher asks first) |
| Ctrl+A | everything in this column |
| Menu key, Shift+F10 | the right-click menu |
| Alt+Enter | Properties |
| Ctrl+, | its settings (in slynxsys) |
| typing | jump to the name starting so |
| Ctrl+C, Ctrl+X, Ctrl+V | copy, cut, paste |
| Delete, Shift+Delete | into the trash, delete for good |
| F2 | rename |
| Ctrl+Shift+N | new folder |
| Ctrl+H | hidden files |
| Ctrl+F | search in this folder and below (Escape: back) |
| Ctrl+L | type a location (Escape: back) |
| Ctrl+D | bookmark this folder |
| Shift+wheel, tilting the wheel | scroll the columns sideways |
| dragging with the right button | asks on drop: copy, move or link |
| F5 | reload |
| F9 | fold the columns on the way here into a strip (also the button between Search and Menu); F9, a click on it or ← out of the first column: all back |
| Ctrl+N, middle click on a folder | a new window |
| Alt+Home, Alt+/ | your home, Computer (disks, sticks, shares) |
| Ctrl+W, Ctrl+Q | close |

## Text fields (everywhere in slynx)

| Keys | What |
|---|---|
| Shift + arrows, Home, End | select |
| Ctrl+A | select all |
| Ctrl+C, Ctrl+X, Ctrl+V | copy, cut, paste |
| middle click | paste what's selected, in any program (the X way); password fields never offer theirs |
| Ctrl+Left / Ctrl+Right | a word back / forward |

## slynxedit (the editor)

| Keys | What |
|---|---|
| Ctrl+S | save |
| Ctrl+Shift+S | save as |
| Ctrl+N, Ctrl+O | a new file, open a file |
| Ctrl+/ | comment on or off (the line, or the selection's lines) |
| Ctrl+R | reload from the disk |
| Ctrl+W | close the file |
| Ctrl+F | find; Enter: the next, Shift+Enter: the one before, Esc: done |
| Ctrl+G | go to a line |
| Ctrl+H | find and replace |
| Ctrl+Shift+F | search the whole folder |
| Ctrl+\ | column view: two files side by side, or one again |
| F4 | a terminal under the file |
| F10 | long lines wrap, or go on to the right |
| Ctrl+plus, Ctrl+minus, Ctrl+0 | bigger, smaller, as it was |
| Ctrl+, | its settings (in slynxsys) |
| Ctrl+Q | close the window |
| Ctrl+Tab / Ctrl+Shift+Tab | the next / the file before |
| Ctrl+Z, Ctrl+Y | undo, redo |
| Ctrl+C, Ctrl+X, Ctrl+V, Ctrl+A | copy, cut, paste, select all |
| middle click | paste what's selected (here or in any other program) where you click |
| right click | a menu: undo, redo, cut, copy, paste, select all |
| Ctrl+B | hide or show the folder on the left (a double click on its edge too) |
| Home | the line's first character; again: its very start |
| Ctrl+Home / Ctrl+End | the start / the end of the file |
| Ctrl+Left / Ctrl+Right | a word back / forward |
| Shift + any move | select |
| Tab / Shift+Tab | indent / unindent (a whole selection too) |
| double click, triple click | select a word, the line |

## slynxmail (your mail)

| Keys | What |
|---|---|
| Ctrl+N | write a mail |
| Ctrl+R, Ctrl+Shift+R | reply, reply to all |
| Ctrl+L | forward |
| Ctrl+Enter | send (in the writing window) |
| Delete, Shift+Delete | into the Trash, delete now (asks first) |
| A | into the Archive |
| Ctrl+A, Ctrl + click, Shift + click | pick all, one more, everything up to there |
| Ctrl+F | search (Escape empties it) |
| Ctrl+Shift+C | the contacts |
| F5 | sync now |

## slynxcal (your calendar)

| Keys | What |
|---|---|
| Left / Right | a day back / on |
| Up / Down | a week back / on |
| PgUp / PgDn | a year back / on |
| Home | today |
| Enter | add a date (Ctrl+Enter saves it) |
| Delete | delete the date picked |
| Escape | close |

## slynxview (pictures)

| Keys | What |
|---|---|
| Right, Space, PgDn | the next picture, or a PDF's next page |
| Left, Backspace, PgUp | the one before |
| Home / End | the first / the last |
| + / −, the wheel | bigger / smaller |
| 1, 0 | as big as it is, fitted to the window |
| R / L | turn it right / left |
| F, F11 | full screen |
| Ctrl+W, Ctrl+Q | close |

## slynxmedia (recording and cutting)

| Keys | What |
|---|---|
| Ctrl+N, Ctrl+O, Ctrl+W | new project, open one, close it |
| Ctrl+E | export |
| Space | play, stop |
| S, Shift+S | cut every row at the playhead, only the chosen clip's |
| C, V | the razor, the arrow again |
| Delete | the chosen parts away |
| Ctrl+C, Ctrl+V | copy, paste at the playhead |
| Up / Down | the chosen sound louder / quieter (Shift: 6 dB) |
| Left / Right | a frame back / on (Shift: a second) |
| Home / End | the start / the end |
| + / −, Ctrl + wheel | zoom |
| Ctrl+Z, Ctrl+Shift+Z | undo, redo |

## AIcoveSX

| Keys | What |
|---|---|
| Enter, Shift+Enter | send, a new line |
| Escape | stop an answer |
| Ctrl+C | copy what's marked in the chat |
