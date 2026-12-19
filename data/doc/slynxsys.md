# slynxsys

One window for the whole machine: every setting slynx has, in one place, set once. The sidebar
has the areas, an area with several pages shows them as tabs or as a second column. The search
on top finds a page by its name, its area, its tabs and words that go with it (dpi, port, ssh …). Pages that save have Apply and Revert at the
bottom; what only root may change asks for the root password when you do it, never before.
A name in colour here is a link: a click opens that page.

## Appearance: how everything looks

- [Themes](page:desktop/appearance/Themes): your saved themes, and making one of your own.
- [Edit](page:desktop/appearance/Edit): a theme worked out from one colour (its harmony), or every
  colour your own; the desktop, the windows, the icons, soft shadows and fading windows (both off
  unless you switch them on).
- [Fonts](page:desktop/appearance/Fonts): the fonts for everything, also for GTK and Qt programs.
- [Screen](page:desktop/appearance/Screen): the screens and their sizes, the way to slynxbar's
  settings, windows snapping to half the screen when let go at an edge (off unless you switch it on),
  and games in full screen drawing straight to the screen (on as it comes).
- [Workspaces](page:desktop/appearance/Workspaces): how many, and a tiling template for each that
  wants one: its shape, where the lines are, a program for each zone. "Alt+Tab: windows of all
  workspaces" (off by default) puts the other workspaces' windows in Alt+Tab too; "Scroll on the
  desktop changes workspace" (off by default) lets the wheel on the bare desktop go to the one before
  or after (a full tiling template leaves no bare desktop: there the bar's numbers and Ctrl+Alt+1 … 8).
- [Touch](page:desktop/appearance/Touch): touch mode (bigger rows and buttons for fingers), the
  long-press and the handle in a bottom corner.
- [Language & locale](page:desktop/appearance/Language): the locale (how dates, numbers, paper,
  units, money, phone numbers and addresses look, in every program of the session) and the
  language slynx speaks: the locale's if slynx has it, else English, or one you pick (Greece and
  English go together; the dates then in either). More languages… fetches the fun ones (English,
  but funny) from GitHub, Import… takes a .po or .mo someone gave you; both checked, then yours.

Changes show at once in every slynx program.

## Programs: slynx's own programs

- [Defaults](page:desktop/programs/defaults): which program opens what (text, the web, mail, folders,
  pictures, videos, music, PDF). Each list has the programs that say they open it; Other… at its end
  opens the whole menu, for any program (Slackware's Thunderbird doesn't say it does mail). The
  terminal too: the one every slynx program opens (the keys, the menu, Terminal here); not chosen:
  slynxterm. Compare files: what millerSX's Compare opens two files with; not chosen: slynxedit.
- [slynxnav](page:desktop/slynxnav): the menu as it will look. Tick or drag programs into it, sort it
  by dragging, right click for categories (Icon… gives one its own icon from slynx's set); a star marks
  programs installed since you last looked.
- [slynxcontrol](page:desktop/slynxcontrol): the programs pinned to the Super key, in your order.
- [slynxbar](page:desktop/programs/slynxbar): up to four bars: which edge, how thick, hidden or always there,
  what's on each and in which order. **Widgets**: the clock, the music, the clipboard's history and the rest.
- [slynxterm](page:desktop/terminal): Looks: the terminal's font, its colours (terminal themes, apart
  from the desktop theme: the ones that come with slynx, yours, your own from a harmony, a live
  preview), the cursor and the title. Features: an own start command instead of your shell (bash -l,
  tmux, ssh …; a program slynx asks for still starts that one; if it fails, the window stays and says
  why), the key it opens with (changed in System → Keys), suggestions as you type (bash: the rest of
  a command, quiet after the cursor, from what you typed in that window, your bash history, then
  slynx's list; → takes it, it's never run), scrollback, the mouse and the bell.
- [millerSX](page:desktop/programs/millersx): the file manager: hidden files, the columns, the
  gallery, its helpers and the thumbnail cache.
- [slynxedit](page:desktop/programs/slynxedit): the Tab key, spaces, wrapping long lines.
- [slynxmail](page:desktop/programs/slynxmail): how often it looks for mail, who it tells you about, the browser for
  HTML mails, the Trash (a cat or a bin, emptied by itself if you like), your tags.
- [slynxmedia](page:desktop/programs/slynxmedia): the projects folder, 30 or 60 frames a second, the preview at
  start, the replay buffer.
- [slynxshot](page:desktop/programs/slynxshot): what the snip and Print keys take, and where it goes.
- [slynxclip](page:desktop/programs/slynxbar/Widgets): what you copied stays when its program closes; a
  history of copied texts, if you want one.
- [slynxlock](page:desktop/programs/slynxlock): what waits under the password line: a fortune, the MOTD or nothing.
- [slynxsaver](page:desktop/programs/slynxsaver): what the screensaver shows, its colours, and Test now.
- [slynxkbd](page:desktop/programs/slynxkbd): the on-screen keyboard, on or off, and its size.
- [slynxvault](page:desktop/programs/slynxvault): your passwords. A new user makes the vault here
  (its master password); then the list, Import… (pass, the keyring, Chromium, a CSV), Export…,
  and when it locks itself.

## System: the machine

- [Input](page:system/input): keyboard layouts and how to switch them, your own layouts, the mouse
  and the touchpad.
- [Keys](page:system/keys): the keys for everything, yours to change; a key that is already taken
  asks first.
- [Sound](page:system/sound): where sound plays and is heard, how loud, every program playing or
  recording, and how each sound card is used. It follows along while it's open.
- [Network](page:system/network): Wi-Fi, your saved connections (VPNs too) and the devices; and
  [Bluetooth](page:system/network/Bluetooth): devices, pairing, blocking, being visible, and the
  Bluetooth sign on the bar; Off at login switches it off each time you log in.
- [Power](page:system/power): the battery, the screen's brightness (now and at each login), and what happens when you leave
  the computer alone, close the lid or press the power button. A desktop (no battery) gets one set
  of times under "When it's left alone" and no battery warnings; without a lid nothing about
  closing it. A wireless mouse's or keyboard's battery doesn't count as the computer's.
- [Frame rate limit](page:system/framecap): slynxcap, the small Xorg module the limit in Appearance →
  Screen needs (fewer frames, a cooler graphics chip). Xorg only loads a module built against itself
  (21.1, 26 and XLibre each their own), so slynx brings its source: the page says whether it's there
  for the Xorg that runs, how to build it (make, make install) and switches it on. Highly
  experimental: build it and use it at your own risk.
- [Hardware](page:system/hardware): processor, memory, graphics (and who holds its memory), disks.
- [Disks](page:system/disks): what's on each disk, as a cake: home, models, games, programs and the rest,
  with the sizes and when you last used them in a list beside it. A click on a slice opens it, another
  goes into that folder, the middle goes back; Folders shows the disk folder by folder instead. The greys:
  free, kept for root (Linux keeps about 5 % back), and what only root can read. Backups and searches
  count as using too. Here you also set when to be warned that a disk is nearly full.
- [Sensors](page:system/sensors): every temperature and fan, with the chip's own limits.
- [Monitor](page:system/monitor): the last minute of CPU, memory, network, the hottest temperature and each
  graphics card that says how busy it is (AMD, NVIDIA), and
  every running process (busiest first): ■ asks one to stop, ⊘ stops it at once. slynxcontrol's meters
  open it.
- [Task manager](page:system/tasks) (Ctrl+Shift+Escape): what is running, to find and end: End asks it, Kill stops
  it at once, or all of one program together.
- [Startup](page:system/startup): what starts [at login](page:system/autostart), what programs may wake
  [on demand](page:system/startup/On demand), and the system's [services at boot](page:system/services).

## Tools: what you run here

[Tools](page:tools): local sites, servers and the AI helpers you run on this machine: start, stop,
their logs. **New tool…** makes one and **Edit** changes one: its commands, its folder and address,
its category (a tab), and up to five actions of its own; **Try** runs a command before you save it.
They're files in ~/.config/slynx/tools.

## AI: the models and their helpers

- [Defaults](page:ai/defaults): which model, image server, voice, speech to text and web search
  AIcoveSX uses when a persona doesn't say (Auto: the one that runs, else the first; another
  machine's too), and when what nobody uses stops: the model and every helper. A helper that's busy
  (a picture that takes long) counts as used. **Models on this machine**: Auto (the chat model, the
  picture server and the voice stay loaded together while they fit in the GPU's memory; when one
  doesn't, what isn't needed steps aside, the helpers first, the chat model last, and the chat model
  comes back after the picture or the voice), Always together, or One at a time. Recommended for
  the machine (Auto where its GPU's memory can be read: AMD, NVIDIA with nvidia-smi, or none and the
  computer's memory; else One at a time). What each server takes is measured when it starts and
  shown there. A server marked to always take turns with the chat model (its window, Programs)
  does so whatever this says.
- [Chat](page:ai/chat): the language models on this machine: start them, their settings, delete
  what you don't need; Find models downloads new ones from Hugging Face. The downloads have a list
  of their own while there are any: pause, resume, cancel.
- [Machines](page:ai/machines): your other computers (every Host in ~/.ssh/config) whose models
  and helpers slynx may use, over ssh.
- [Pictures](page:ai/pictures), [Voice](page:ai/voice), [Listen](page:ai/listen),
  [Search](page:ai/search): the image servers, the voice, speech to text (whisper) and the web search
  the AIs use. Voice also downloads Fish Audio S2 Pro (5.9 GB, personal use only) and runs it with
  llama-server: found by itself once it's there (Chat's llama-server and models folder, unless you
  set others). It stops when unused for a minute (5, 10, or as in Defaults); whether it and the chat
  model stay loaded together is Defaults' Models on this machine. Listen finds whisper.cpp's whisper-server and its models by itself (or where you set
  them) and lists one Whisper per model: ▶ starts it, one at a time. You speak: any language (it
  hears which), or always one; an English-only model (.en) always listens to English. Pictures finds
  stable-diffusion.cpp's sd-server and the picture models (Z-Image, Qwen-Image, FLUX.2, each with its
  VAE and text encoder) in the image models folder and in the images folders of plugged-in drives,
  and lists each with ▶, one at a time. Starting one stops whatever else of its kind runs here.
  Every server and model has its folder button: it opens where its model file is (a tool of
  yours: its folder), in your program for folders.
  Search finds a SearXNG of your own (its folder, its Python environment, its settings.yml) and
  starts it; json has to be switched on in its settings.yml, and the page says when it isn't.

## Security: what can reach this machine

- [Open ports](page:security/ports): what listens here, and who can reach it.
- [SSH](page:security/ssh): your keys, and who may log in here. **Create new…** makes a key with
  every choice ssh-keygen has (type, size, passphrase, format, a security key's options);
  **Change passphrase…** changes the passphrase of the key you picked. Passphrases never go on a
  command line. **The agent**: ssh-agent started with your session (off at first), and keys added to
  it the first time ssh uses them.
- [Browsers](page:security/browsers): every extension in your browsers (Chromium, Chrome, Brave, Vivaldi,
  Firefox, LibreWolf, Waterfox, Thunderbird): who put it there, what it may do, block it for good
  (Chromium, Chrome, Brave, Firefox: where the others read their policies isn't documented).
- [Firewall](page:security/firewall): what may come in from the network.
- [Traffic](page:security/traffic): who connects where (slynxtraffic), and whether the traffic
  guard starts at boot (off unless you switch it on).
- [Updates](page:security/updates): on Slackware what slackpkg (and slackpkg+) would update: new
  packages first, then the blacklisted (⤓ downloads one into Downloads, checked against slackpkg's
  checksums; "Download all blacklisted" all of them), security fixes (⚠), your SlackBuilds whose
  version or build differs from sbopkg's active repository or sbotools' tree, whichever is installed
  (the line on top says which, and when it was synced; › updates one in a terminal with sbopkg -i or
  sboupgrade), the rest. Refresh fetches slackpkg's list; syncing the SlackBuilds stays yours
  (sbopkg -r, sbocheck). Without slackpkg's list the SlackBuilds still show. Edit opens slackpkg's mirrors, blacklist and greylist (slackpkg+), slackpkgplus.conf,
  sbopkg.conf and its blacklist, sbotools.conf: only the files that are there. Elsewhere the system's own
  updater.
- [Passwords & keyring](page:security/keyring): the keyring, where programs keep their own secrets, and every saved password, the keyring's and the programs' (Name · Where, to sort): Switch it off… or Delete it…
  (from the next login; it asks first and says who keeps programs' secrets then). Saved passwords…: the
  programs' own (Chromium, Chrome, Brave, Vivaldi, Opera, Edge; Firefox, LibreWolf, Waterfox,
  Thunderbird; the keyring) in a window, read only: sort, find, show, copy, Export… into Documents.

## Server: what this machine serves and reaches

- [Web](page:server/web): your wwwdev sites, Apache or nginx: start, stop, their sites and files.
- [WireGuard](page:server/wireguard): tunnels to your other machines.
- [Remote machines](page:server/remote): the machines you work with, whether they answer, a terminal
  to each.

## Documentation: these pages

How slynx works, every key, every program, this page, the themes, and every icon slynx brings.
**About slynx**: which slynx this is (version, build, when and on what system it was built), with
**Copy** for a bug report; `slynxsys --version` says the same. The version is at the sidebar's foot too.
