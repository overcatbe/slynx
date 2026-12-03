# slynxsys: the ship's systems

One station for the whole ship: every setting slynx has, in one place, given once as a standing
order. The sidebar has the departments; a department with several pages shows them as tabs or as
a second column. The scan on top finds a page by its name and by what is on it. Pages that save
have **Make it so** (apply) and **Belay that** (revert) at the bottom. What only the Captain (the
administrator, root) may change asks for the administrator's password when you give that order,
never before. That is the real system password: type it only when you just gave such an order.
A name in colour here is a link: a click puts that page on screen.

## Holodeck: how everything looks (Appearance)

- [Holo-programs](page:desktop/appearance/Themes): your logged themes, and writing one of your own.
- [Modify](page:desktop/appearance/Edit): a theme worked out from one colour (its harmony), or every
  colour your own; the bridge, the viewports, the icons.
- [Lettering](page:desktop/appearance/Fonts): the fonts for everything, also for GTK and Qt programs.
- [Viewscreen](page:desktop/appearance/Screen): the screens and their sizes, the status display along
  the bottom (slynxbar), soft shadows and fading viewports (both offline unless you switch them
  on).
- [Workspaces](page:desktop/appearance/Workspaces): how many decks, and a tiling configuration
  for each that wants one.
- [Touch](page:desktop/appearance/Touch): touch mode (bigger rows and buttons for fingers), the
  long-press, the handle in a bottom corner, and viewports docking to half the viewscreen.
- [Language](page:desktop/appearance/Language): which language every slynx program speaks. The
  universal translator, set once.

Changes show at once in every slynx program.

## Crew roster: slynx's own programs

- [Standing assignments](page:desktop/programs/defaults): which program opens what (text, the web,
  mail, bays, holo-images, videos, music, PDF).
- [slynxnav](page:desktop/slynxnav): the ops panel as it will look. Tick or drag programs into it,
  sort it by dragging, right click for categories; a star marks new crew, installed since you
  last looked.
- [slynxcontrol](page:desktop/slynxcontrol): the crew on station at the Super key, in your order.
- [slynxterm](page:desktop/terminal): the bridge console's font, colours and what the mouse does.
- [millerSX](page:desktop/programs/millersx): the cargo manifest (file manager): cloaked files, the
  columns, the gallery, its helpers and the thumbnail cache.
- [slynxedit](page:desktop/programs/slynxedit): the Tab key, spaces, wrapping long lines.
- [slynxshot](page:desktop/programs/slynxshot): what the snip and Print keys record for the visual
  log, and where it goes.
- [slynxclip](page:desktop/programs/slynxclip): the pattern buffer: what you copied stays when its
  program closes; a history of copied texts, if you want one.

## Engineering: the ship (System)

- [Helm controls](page:system/input): keyboard layouts and how to switch them, your own layouts,
  the mouse and the touchpad.
- [Audio](page:system/sound): where sound plays and is heard, how loud, every program playing or
  recording, and how each sound card is used.
- [Subspace comms](page:system/network): Wi-Fi, your saved connections (secure channels, VPNs, too)
  and the devices; and [Bluetooth](page:system/network/Bluetooth): devices, pairing, blocking,
  being visible.
- [Power systems](page:system/power): the power cells (battery), the screen's brightness, and what
  happens when you leave the bridge unattended, close the lid or press the power button.
- [Hardware](page:system/hardware): processor, memory, graphics (and who holds its memory), disks.
- [Sensors](page:system/sensors): every temperature and fan, with the chip's own limits. Exceed
  them and you'll hear about it from Engineering.
- [Diagnostics](page:system/monitor): the last minute of CPU, memory, subspace traffic, the hottest
  temperature and each graphics card that reports how busy it is (AMD, NVIDIA), and
  every running process (busiest first): ■ asks one to stand down, ⊘ stops it at once. slynxcontrol's meters
  open it.
- [Launch sequence](page:system/startup): what starts [when you come aboard](page:system/autostart),
  what programs may wake [when hailed](page:system/startup/On demand), and the ship's
  [services at launch](page:system/services).

## Shuttlebay: what you run here (Tools)

[Shuttlebay](page:tools): local sites, servers and the AI helpers you run on this ship: engage,
full stop, their logs.

## Ship's computer: the models and their helpers (AI)

- [Computer cores](page:ai/models): the language models aboard: engage them, their settings,
  decommission what you don't need; **Seek out new models** downloads new ones from Hugging Face.
- [Holo-imaging](page:ai/pictures), [Computer voice](page:ai/voice), [Scan](page:ai/search):
  the image servers, the voice and the web search the AIs use. "Computer, …" now actually works.

## Security: what can reach this ship (Tactical)

*Captain's log. Shields are not decoration. This department gets the Captain's full attention.*

- [Open hatches](page:security/ports): what listens here (the open ports), and who can reach it.
- [SSH](page:security/ssh): your keys, and who may beam aboard (log in) here.
- [Browsers](page:security/browsers): every extension in your browsers: who put it there, what it
  may do; block it for good. Stowaways are not tolerated.
- [Shields](page:security/firewall): the firewall: what may come in from the network.
- [Refits](page:security/updates): on Slackware what slackpkg would update, security fixes first;
  elsewhere the system's own updater.
- [Command codes & vault](page:security/keyring): passwords & keyring, your password store: show,
  copy, edit, import and export. Keep it locked; never read command codes aloud on an open channel.

## Starbase: what this ship serves and reaches (Server)

- [Web](page:server/web): your wwwdev sites, Apache or nginx: engage, full stop, their sites and files.
- [WireGuard](page:server/wireguard): secure tunnels to the rest of your fleet.
- [Fleet](page:server/remote): the remote machines you work with, whether they answer hails, a
  console to each.

## Ship's library: these pages (Documentation)

How slynx works, every key, every program, this page, the holo-programs, and every icon slynx
brings. You are accessing it now. Carry on.
