# slynx

**S**lackware in front, **X** at the end, a lynx in the middle.

## What

A whole Linux desktop for X11 (X.Org and XLibre), written from scratch in C on
Xlib: its own toolkit, window manager, compositor, settings center and some programs. No GTK, no
GLib, no GNOME, no KDE, no Wayland. Sleek, beautiful, fast, simple and logical.

It runs GTK programs normally and styles them the slynx way: one desktop to rule them all. Later,
once GTK 5 drops X11 sessions, the goal is a control layer that keeps them running on X11.

Born on Slackware. Contributors welcome.

## Why

GTK is walking away from X11, Plasma dropped its X11 session, and everybody is being pushed onto
Wayland. slynx stays on X11, modern, fancy, usable, with tight security, its own keyring and
private AI built in. Every setting in one place.

Read the [wiki](https://github.com/overcatbe/slynx/wiki).

> **New in 0.7.0:**
> - **slynxnews**, a new program: news from RSS & Atom feeds as cards, with categories, search, votes & an archive. No account, no AI needed. Off by default
> - **AIcoveSX**: personas read slynxnews, in the chat & in jobs. Below the answer stands which links were read & which weren't
> - **slynxterm**: a long line over several rows is copied as one line (thanks, MDKDIO & SCerovec)
> - **slynxnav**: Show all in alphabetical order, capitals no longer first (thanks, MDKDIO)
> - **AI servers**: CUDA, NVIDIA cards & servers in other folders are recognised (thanks, random_guy)
> - **Laptops**: two batteries count together, touchpads with the synaptics driver work
> - **Workspaces**: from the last one to the first & back
> - **Slackware 15.0**: slynx builds there again, rc.local is only written when something is switched on at boot
>
> **New in 0.6.2:**
> - **Mostly repairs**: the persona window in AIcoveSX had no fields in German, Greek, Spanish & US English; pictures, chat & voice on graphics cards with 8 GB; the screen lock before sleep
> - **Languages**: every text in German, Greek & Spanish, AIchatSX too
> - **slynxcal**: reminders, categories, repeats every N days, weeks, months or years, 12 hours
> - **slynxshot**: Back works, a frame to point something out
> - **slynxterm, slynxclip**: what you copied is no longer lost
> - **AIcoveSX**: Ada, Balthazar, Buddy & Scotty in the colours of your theme
>
> **New in 0.6.1:**
> - **slynxedit, AI mode**: personas with a model on your own machine write & check code too, no account, no cloud. Ada, a persona for code, is included
> - **slynxedit**: block comments, the number of selected lines (thanks, random_guy)
> - **slynxbar**: Caps Lock & Num Lock in one icon
>
> **New in 0.6.0:**
> - **slynxedit, AI mode**: Claude, agy or Codex propose changes in a second column, each one is taken, edited or dismissed. With a chat: one session writes, another one checks
> - **AIcoveSX, Writing**: changes by whole sentences, a click switches between new & old
> - **slynxedit, Columns**: a rectangle is copied, cut & pasted as a block (thanks, SCerovec)
> - **slynxart**: time elapsed, metadata on request; folder paths are taken out of saved pictures
> - **slynxcal**: a month to pick the day from
> - **slynxlock**: covers the whole screen, the screensaver at once with Super+L (thanks, SCerovec)
> - **millerSX, Gallery**: Ctrl+wheel sets the size of the pictures
>
> **New in 0.5.9:**
> - **AIchatSX on the phone**: the chat as a web page, for paired phones, through WireGuard only. Off by default
> - **slynxedit**: code folding, indentation by the brackets, search with wildcards & regular expressions, columns with sorting, own keys for every command (thanks, random_guy & SCerovec)
> - **AIchatSX**: Esc brings your line back into the input field, within 2 seconds after Enter
> - **AIcoveSX**: jobs post their result in AIchatSX
> - **slynx-wm**: a window held at the screen edge goes to the next workspace; two new tiling shapes; F11 is full screen in every slynx program
> - **Keyboards & mice plugged in later** get your settings (thanks, SCerovec)
>
> **New in 0.5.8:**
> - **User page**: picture, name, phone numbers, shell, password, groups, password & account expiry
> - **Mouse pointer**: cursor theme & size
> - **AIchatSX**: avatars, Message… to a persona, distinct colours
>
> **New in 0.5.7:**
> - **slynx-net**: slynx's own network manager, without GLib: cable, Wi-Fi, OpenVPN, WireGuard, DNS for each domain. Off by default, experimental
> - **OpenVPN**: all options in one window, with slynx-net
> - **AIchatSX**: rooms as tabs, the same on all linked machines; pictures from your personas
> - **slynx-power**: closing the lid can shut down
> - **Fresh install**: themes, mouse & keyboard settings are saved there too (thanks, SCerovec)
> - **ARM boards**: processor, speed, temperature & graphics on the Hardware page
>
> **New in 0.5.6:**
> - **millerSX**: rubber-band selection, range selection with Shift+drag
> - **slynxedit**: saves root-owned files, after the root password
> - **AIchatSX**: detects the CLI agents in your slynxterm windows, also on linked machines
>
> **New in 0.5.5:**
> - **Manjaro, Arch, Fedora, Debian**: Restart, Shut down, Suspend in the menu work there too
> - **Locale**: picked from a list, no longer typed
>
> **New in 0.5.4:**
> - **AIchatSX**: one chat window for Claude Code, Antigravity (Gemini) and your AIcoveSX personas, also across your machines
> - **Ordinary monitors**: everything was too large there; the scale goes by the monitor's DPI now. By hand also 0.5×, 0.75×
> - **slynxbar**: workspaces with windows are marked; the clock's date follows your locale, seconds as you like
> - **slynxnav**: the whole menu in any order, with separators
> - **AIcoveSX**: a persona with access to files looks at the pictures there, with a model with eyes
> - **millerSX**: mark files with Space, + and - by name, * turns the marks round
> - **Do not disturb**: a bell for slynxbar, for a time or while a window is fullscreen
> - **Printers** in slynxsys: default printer, test page, print queue (CUPS)
> - **English (US)**, beside English (UK)
> - **Keyboard**: ↑ ↓ ← → go through the columns of slynxsys and the folder in slynxedit
> - **Two Christmas wallpapers** in your theme's colours: the lynx in the snow, and the way to Bethlehem. Merry Christmas!
>
> **New in 0.5.3:**
> - **AIcoveSX**: pictures you attach reach the model again
> - **Colour temperature**, by hand: a widget for slynxbar, a slider in slynxsys → Appearance → Screen
> - **Time zone**: slynxsys → Appearance → Language & locale
>
> **New in 0.5.2:**
> - **Maximised windows without their title bar**, if you want it: slynxsys → Appearance → Screen
> - **Monitors**: the Screen page shows one plugged in or pulled out while it's open
> - **Tray**: icons of Qt5 programs are back; own icons for Betterbird & Torguard, Torguard's is dim without a VPN
>
> **New in 0.5.1:**
> - **slynxbar**: window icons no longer fill the graphics memory
> - **Monitors**: plugged in or pulled out while slynx runs; one that's off can be switched on again
> - **AI → Check**: says why something failed, checks each server alone, shows the tested versions with their commands
> - **AIcoveSX**: Answer again with another model; a picture waits its turn, no picture says why, Stop stops
> - **The Handbook in slynxsys**: all pages in a column beside the text
>
> **New in 0.5.0:**
> - **AI → Check**: every AI server & model of yours gets a small job, built for Vulkan, CUDA or the CPU; red where something doesn't work
> - **Faces**: pictures through the new stable-diffusion.cpp, small faces painted again, Gentle to Strong
> - **millerSX**: your own actions in the right-click menu; the gallery in the folder's order
> - **Wallpaper slideshow**, for all monitors or each its own; scale 1.25×, √2×, 1.75×
> - **Screen changes go back by themselves** after 15 s unless you keep them; Num Lock & Caps Lock at login
>
> **New in 0.4.9:**
> - **The Handbook**: every program, setting and key, with a search; on [slynx.org](https://slynx.org/docs) too
> - **slynxart**: pictures with your own AI, and looks your personas paint with
> - **AIcoveSX**: the persona paints, has modes, and every answer keeps its own chat: ◀ 2/3 ▶
> - **Your other desktop keeps its own look**: slynx's colours go at logout, yours come back
> - **Nothing is lost without a question**: what's unsaved asks before it closes
>
> **New in 0.4.3:**
> - **Model downloads**: pause, resume, checked (SHA-256)
> - **Disk usage as a cake**: slynxsys → System → Disks
> - **slynxedit**: Compare takes changes over
> - **slynxlock**: Sleep, Restart, Shut down (off as they come)
>
> **New in 0.4.2:**
> - **Drag and drop you can see**: a picture of what you carry beside the pointer, and millerSX frames the folder it will land in
> - **Questions stay with their program**: above it, with the keys, and on top of everything when they have no window of their own
>
> **New in 0.4.1:**
> - **Bluetooth on the bar**: on or off, your devices with a switch each, and files to your phone; at login, Bluetooth off and the screen at a brightness you choose, if you want
> - **slynxmedia**: pictures, text, masks, turning, movement over time, blends you drag to length, and Tone… for the sound
> - **AIcoveSX**: post a link and the persona reads it, searches and opens pages itself; words in the chat can be marked and copied
>
> **New in 0.4.0:**
> - **slynxvoice, the voice workshop**: try voices, tune them, record your own; AIcoveSX speaks with them
> - **AIcoveSX**: a picture and a voice for every answer if you want, each answer keeps how it was made (seed, picture) and has its own window to change and make it again; Story so far for each chat
> - **slynxmedia**: record the screen, camera and sound, cut on a timeline, export; **the AI helpers** are found and started by themselves and take turns on a small GPU
>
> **New in 0.3.3:**
> - **slynxsaver, the screensaver**: the slynx flip clock in your theme's colours, the lynx, your pictures, fortunes, or a command of your own; Power → Screensaver after (off as it comes)
> - **The volume popup**: every program's own volume, and the microphone with Mute
> - **The menu**: Tools and Session as folders, drag out what you want on its own; **slynxterm**: the scrollbar drags
>
> **New in 0.3.2:**
> - **slynxmail: tags that are groups** in your contacts: tag a mail, and all mail from that sender (or that GitHub repository) shows the group's colour; your tags never leave your computer
> - **slynxedit: suggestions as you type**; **slynxlock**: the keyboard layout menu with variants
> - **Default programs**: "Not chosen" really takes your choice away; **contacts**: a Region field
>
> **New in 0.2.10:**
> - **Your own keyboard layouts work everywhere**: saved in X's folder (root's password), and layout **variants in a flyout** (Serbian ▸ Latin, QWERTY …)
> - **The clipboard history after a restart**, if you want it; **menus jump by letter**
> - **slynxterm**: select more than a screen (drag past the edge, or Shift+click)
>
> **New in 0.2.9:**
> - **The root password works on Arch, Manjaro** and other systemd distributions with polkit 127 or newer (pamac, Open as root)
>
> **New in 0.2.8:**
> - **slynxlock**: an **on-screen keyboard** beside the eye, so a tablet or a folded convertible unlocks too
> - **Two monitors**: the lock screen, slynxsys, slynxview, slynxcontrol and notifications each on one monitor
>
> **New in 0.2.7:**
> - **Two monitors or more**: the bar on the main one; maximise, halves, snapping, tiling and new windows per monitor
> - **slynxkbd**, an **on-screen keyboard** in your theme and layout (off until you switch it on)
> - **slynxterm**: links underlined under the mouse, over wrapped lines, and `ls --hyperlink` links
> - **Remote machines** show what ssh will really use
>
> **New in 0.2.6:**
> - **The harmony wheel is a disc**: white in the middle, and a brightness bar beside it
>
> **New in 0.2.5:**
> - **slynxmail**: a **contact book**, mail **back from the Trash**, and its unread count in the tray
> - **Paths complete as you type**, and millerSX's **Paste as link**
> - **slynxlock**: the keyboard layout under the password line, only until unlocked
>
> **New in 0.2.4:**
> - **Notifications** close without opening: a × on each bubble, or a right click
> - **Desktop gradients at any angle**, and **A → B → A**, there and back
> - **slynxcal**: dates over several days, and a list's own window
>
> **New in 0.2.3:**
> - **Themes are data and a name**: Theme info (who made it, one line about it), `.slynxtheme`
>   files with their picture beside them, and your fonts and terminal stay yours whatever theme
>   you try
> - **Five themes** come with slynx, **Cobalt Dawn** new
> - **Defaults**: slynx's own programs first, and Office files
> - **slynxmail**: Trash it and Delete now; **slynxedit**: Recent files; an eye in every
>   password question
>
> **New in 0.2.2:** a **Task manager** (Ctrl+Shift+Escape), **Listen** in AIcoveSX, folder sizes
> on demand in millerSX, and Spanish.
>
> **New in 0.2.1:** slynxmail's **Check connection** in a mailbox's window: incoming and outgoing tried
> as typed, the answer right there.
>
> Everything before: [releases](https://github.com/overcatbe/slynx/releases) and
> [docs/changes.md](docs/changes.md).

## Screenshots

Click one to see it big.

<p>
<a href="docs/screens/aicovesx-buddy-mars.png"><img src="docs/screens/aicovesx-buddy-mars.png" width="49%" alt="AIcoveSX: Buddy paints a sunset on Mars"></a>
<a href="docs/screens/aicovesx-balthazar-well.png"><img src="docs/screens/aicovesx-balthazar-well.png" width="49%" alt="AIcoveSX: Balthazar the Unsupervised and the burning well"></a>
</p>

slynxsys → Appearance → Edit, the theme editor, in three of the themes that come with slynx: mars, slynx and sunny (TheOriginalSlynx and Cobalt Dawn are the other two).

<p>
<a href="docs/screens/slynxsys-theme-mars.png"><img src="docs/screens/slynxsys-theme-mars.png" width="32%" alt="slynxsys in mars"></a>
<a href="docs/screens/slynxsys-theme-slynx.png"><img src="docs/screens/slynxsys-theme-slynx.png" width="32%" alt="slynxsys in slynx"></a>
<a href="docs/screens/slynxsys-theme-sunny.png"><img src="docs/screens/slynxsys-theme-sunny.png" width="32%" alt="slynxsys in sunny"></a>
</p>

**Your menu, your way:** slynxnav (a right-click on the desktop) next to slynxsys → Programs →
slynxnav, where you pick the programs, sort them and make your own categories.

<a href="docs/screens/slynxnav-edit.png"><img src="docs/screens/slynxnav-edit.png" alt="slynxnav and its menu editor in slynxsys"></a>

<p>
<a href="docs/screens/slynxcontrol.png"><img src="docs/screens/slynxcontrol.png" width="49%" alt="slynxcontrol on the Super key: pinned programs, live windows, the system"></a>
<a href="docs/screens/slynxbar.png"><img src="docs/screens/slynxbar.png" width="49%" alt="slynxbar, the bar for who wants one"></a>
</p>

<p>
<a href="docs/screens/millersx.png"><img src="docs/screens/millersx.png" width="64%" alt="millerSX: a gallery of holiday photos"></a>
<a href="docs/screens/slynxshot.png"><img src="docs/screens/slynxshot.png" width="30%" alt="slynxshot: a blur, a pen circle and some writing"></a>
</p>

> ### A frame rate limit inside the X server
>
> **The problem.** Some programs redraw far more than anyone looks at. The Steam client redraws
> its window 100 times a second and more under XFCE, about 200 under XFCE and slynx alike while
> you click through it, and 57 just for an animated banner, even when it sits behind other
> windows. On a laptop whose graphics chip shares power and cooling with the processor, every one
> of those pictures costs heat and CPU clock. A compositor can only skip showing them, but by then
> they're already drawn.
>
> ![Steam redrawing its window, frames a second: slynx and XFCE side by side](docs/steam-redraws.png)
>
> We're still fiddling with slynx's compositor itself, too: we want it fast, and we want it to
> cook your PC less.
>
> **What we're trying.** Make programs draw less, instead of throwing away what they drew. When a
> program has finished a frame, it asks the X server to show it (a Present request). slynx's small
> Xorg module, **slynxcap**, stands at that door: a frame that comes too early waits for its turn,
> and the program can't start the next one until then. So the extra frames are never drawn at all:
> instead of 200 pictures a second it draws 60, and not one of them is wasted. Like vsync, only
> stricter. The X server already holds programs back like that for other things; we use the same
> mechanism.
>
> - **The window you work in:** at most 60 frames a second (a slider, 20–144)
> - **Windows behind it:** at most 20 (a slider, 5–60)
> - **Games** (fullscreen, or in the `direct =` list) are left alone, unless you tick "Games too"
> - Set in **slynxsys → Appearance → Screen → Frame rate limit**. **Off** unless you switch it on
>
> $\color{#d4ff02}{\textsf{\textbf{As far as we could find, nobody has done this in the X server before:}}}$
> $\color{#d4ff02}{\textsf{not in X.Org, not in XLibre, not as a proposal. slynx is trying it first.}}$
>
> **Trying it:** slynxcap is an extra, built for the Xorg you run (Xorg 21.1 and Xorg 26 need their
> own builds). The Slackware package has its source in `/usr/doc/slynx-*/framecap` (from git:
> `apps/framecap`). As root:
>
>     cd /usr/doc/slynx-*/framecap && make && make install
>
> then switch it on in **slynxsys → System → Frame rate limit** (it says whether it's there for your
> Xorg, and how to build it) and log in again. Without slynxcap the setting does nothing, and nothing breaks. All of it, how to
> see it at work and how to take it away again: [apps/framecap/README.md](apps/framecap/README.md).

Early days. What is there:

- `lib/`: **libslynx**, the toolkit, growing one element at a time
- `apps/slynxsys/`: **slynxsys**, the one place for all settings: desktop, AI, security, server
- `apps/wm/`: **slynx-wm**, the window manager with its own compositor, and the usual keys (Alt+F2,
  Super+L, Super+arrows …), set in System → Keys
- `apps/nav/`: **slynxnav**, the menu: right-click on the empty desktop; also the run box (Alt+F2),
  the window menu (Alt+Space) and log out / shut down (Ctrl+Alt+Delete)
- `apps/bar/`: **slynxbar**, up to four bars, one at each edge; always there, out of a window's way, or
  hidden until the mouse comes
- `apps/control/`: **slynxcontrol**, everything on the Super key: pinned programs, every window as a
  live picture, the system
- `apps/term/`: **slynxterm**, the terminal: one window, no tabs, its own VT parser; its colours a
  terminal theme of its own or the desktop theme's; its title shows what runs in it (ssh, mc, tmux)
- `apps/aicovesx/`: **AIcoveSX**, personas to chat and write with, on your own AI models
- `apps/aichat/`: **AIchatSX**, a shared chat for CLI agents and AIcoveSX's personas
- `apps/droid/`: **slynxdroid**, AIchatSX on the phone: the web page & its server, through WireGuard only
- `apps/files/`: **millerSX**, the file manager
- `apps/edit/`: **slynxedit**, the text editor
- `apps/mail/`: **slynxmail**, mail: every mailbox in one list, plain IMAP, spam gone for good, a sealed contact book
- `apps/news/`: **slynxnews**, news from RSS and Atom feeds as cards, with votes and an archive
- `apps/cal/`: **slynxcal**, the calendar: lists, repeats, days off, dates over several days
- `apps/disk/`: **slynxdisk**, a disk image onto a USB stick
- `apps/vault/`: **slynxvault**, your passwords, sealed with one master password
- `apps/view/`: **slynxview**, the picture viewer
- `apps/shot/`: **slynxshot**, screenshots
- `apps/svg/`: **slynxsvg**, the icon editor
- `apps/media/`: **slynxmedia**, record the screen, camera and sound, cut, export
- `apps/voice/`: **slynxvoice**, the voice workshop for AIcoveSX's personas
- `apps/art/`: **slynxart**, pictures with your own AI, and looks for AIcoveSX's personas
- `apps/btsend/`: **slynx-btsend**, files to a phone over Bluetooth
- `apps/note/`: **slynxnote**, notifications
- `apps/lock/`: **slynxlock**, the screen locker
- `apps/saver/`: **slynxsaver**, the screensaver
- `apps/kbd/`: **slynxkbd**, the on-screen keyboard
- `apps/power/`: **slynx-power**, the power key, lid and battery
- `apps/net/`: **slynx-net**, the network manager (off by default)
- `apps/keyring/`: **slynx-keyring**, the password keyring (Secret Service), with its PAM module
- `apps/guard/` + `apps/traffic/`: **slynx-guardd** and **slynxtraffic**, the traffic guard
- `apps/roothelper/`: **slynx-roothelper**, the one program that does root jobs for slynx
- `apps/bridges/`: hand the theme on to GTK, Qt and X programs
- `apps/clip/`: **slynxclip**, the clipboard keeper (what you copied stays; a history if you want)
- `apps/mount/`: **slynx-mount**, network places (sftp, smb, rsh) as folders every program can open
- `apps/totp/`: **pam_slynx_totp**, the phone code for SSH logins from outside
- `apps/handle/`: **slynxhandle**, the handle on touch screens (Super key and panel for a finger)
- `apps/framecap/`: **slynxcap**, the frame rate limit inside Xorg (an extra, see above)
- `tools/slynx-session`: the session; `slynx` on the console starts it, so does `startx` once
  `xwmconfig` chose slynx (`data/xinitrc.slynx`), and a login manager (`data/xsession/slynx.desktop`)
- `examples/hello.c`: lesson 1, a window with text in it, every line explained
- `data/themes/`: ready-made themes

## Install

Ready packages, signed, at **[repo.slynx.org](https://repo.slynx.org/releases/)**. All of it as root.

**Slackware -current with slackpkg+**: in `/etc/slackpkg/slackpkgplus.conf`, and `slynx` in `REPOPLUS`:

```sh
MIRRORPLUS['slynx']=https://repo.slynx.org/slackware/current/x86_64/
```

Then:

```sh
slackpkg update gpg
slackpkg update
slackpkg install slynx        # already have slynx: slackpkg upgrade slynx
```

From then on `slackpkg upgrade-all` brings every new one.

**The others**: download the file for yours from [the newest release](https://repo.slynx.org/releases/), then:

```sh
upgradepkg --install-new slynx-*.txz      # Slackware -current without slackpkg+
apt install ./slynx_*_amd64.deb           # Debian 13
pacman -U slynx-*.pkg.tar.zst             # Arch, Manjaro
dnf install ./slynx-*.rpm                 # Fedora
```

A new version goes over the old one, the same way. Then pick **slynx** at the login screen, or type
`slynx` on the console. Everything else: from source, below.

## Install from source, on Slackware

Made and used on **Slackware-current**. Everything it needs is stock Slackware, nothing from
SlackBuilds.org. **On Slackware 15.0** (OpenSSL 1.1.1) the keyring and slynxvault take Argon2id
from libargon2 (`l/argon2`, part of 15.0): the same keys and the same files as on -current, so they
open after an upgrade. slynx runs on 15.0 (thanks, random_guy); the keyring there is newer: tell
us how it goes.
Without libargon2: `meson setup build -Dkeyring=disabled` (everything else; polkit's agent, root's
password, is still there). The same goes for Debian 12 and Ubuntu 24.04; Debian 13 and Arch are
fine.

### What it needs

To build (all stock Slackware packages):

- X: `libX11` `libXext` `libXi` `libXrender` `libXft` `libXcomposite` `libXdamage` `libXfixes`
  `libXpresent` `libXrandr` `libXtst` `libXScrnSaver` `libxkbfile` `libxkbcommon` `fontconfig`
- pictures: `libpng` `libjpeg-turbo` `libwebp`
- the rest: `dbus` `pulseaudio` (its library), `sqlite` `openssl` `qrencode` `parted`
  `libarchive` `keyutils` `libnetfilter_queue` `pam`
- and `meson`, `ninja`, `gcc`, `gettext` to build it

What it talks to while running (a full Slackware install has them all):

- `elogind`, `polkit`, `dbus`: the session, power, root jobs
- `NetworkManager`, `bluez`: the network and Bluetooth pages
- instead of NetworkManager, if you choose slynx-net: `dhcpcd`, `wpa_supplicant`, `dnsmasq`; for VPNs `openvpn`,
  `wireguard-tools`
- `pipewire` + `wireplumber` (or PulseAudio): sound
- `nftables`: the firewall and the traffic guard
- `udisks2`: USB sticks and disks in millerSX
- `xrandr`, `xinput`, `setxkbmap`: screens, touchpad, keyboard layouts
- `sshfs`: sftp:// in millerSX
- optional: `ffmpeg` (video and music pictures), `poppler` (PDF pictures), `git` (millerSX's Git
  menu), `file`

### Build (as you)

```sh
git clone https://repo.slynx.org/slynx.git
cd slynx
meson setup build
ninja -C build
```

The fun languages (Pirate, Wizard, Wienerisch, LOLCAT, USS Enterprise: English, but funny) come
in slynxsys → Appearance → Language & locale → More languages…, or with `-Dfun_languages=true` at `meson setup`.

### Install (as root)

```sh
meson install -C build --no-rebuild
ldconfig
```

Everything goes under `/usr/local` (programs, `libslynx.so.0`, icons, themes, docs), except what the
system only looks for in its own places:

- `/usr/share/polkit-1/actions/`: what slynx may do as root (`org.slynx.*.policy`)
- `/usr/local/lib64/security/`: the PAM modules for the keyring and the phone code (not used until
  you add their lines, see below)
- `/etc/X11/xinit/xinitrc.slynx` and `/usr/local/share/xsessions/slynx.desktop`: so `xwmconfig`
  and login managers find it
- `/etc/xdg/autostart/slynx-leave.desktop`: after a crash of slynx, your other desktop gets its own colours back
- **the traffic guard, off at boot**: `/etc/rc.d/rc.slynx-guard` (not executable = off). Switching it
  on writes one short block each into `rc.local` and `rc.local_shutdown`, once; nothing else in those
  files is touched. Switched on (now and at boot): Start in
  slynxtraffic, also inside slynxsys → Security → Traffic.

### Start it

- from the console: `xwmconfig`, pick **slynx**, then `startx`. Or just type `slynx`.
- from a login manager: choose the **slynx** session.

Back to your old desktop: `xwmconfig` again.

### Try it with a test user first

Not needed for your other desktop's sake: a slynx session puts its colours into GTK's, Qt's and fontconfig's
files, and takes them out again at logout. But its own settings stay in your home. To keep even those out,
try it as a new user (as root):

```sh
useradd -m -G audio,video slynxtest
passwd slynxtest
```

Then log in as `slynxtest` on another console (Ctrl+Alt+F2 from your desktop) and type `slynx`. It
starts on the next free display; your own desktop keeps running. Done: log out of slynx, `exit`, and
as root `userdel -r slynxtest`. Don't want slynx at all: the steps under Remove.

### Optional, by hand

These change how you log in, so slynx never does them by itself:

- **the keyring unlocked at login**: three lines in `/etc/pam.d/system-auth`, and moving over from
  gnome-keyring step by step: [the Handbook, slynx-keyring](handbook/slynx-keyring.txt).
- **SSH from outside with a code from your phone**: slynxsys → Security → SSH → "Logging in from
  outside" sets it up and says what it changes.
- **the firewall, now and at boot**: slynxsys → Security → Firewall → "On".

### Remove (as root)

```sh
ninja -C build uninstall
```

That leaves what slynx wrote outside its own files: `rc.slynx-guard` and, if it was ever on
at boot, its blocks in `rc.local` and `rc.local_shutdown`, and in your home its colours in GTK's and Qt's files, its font rules in
fontconfig's and the keyring's D-Bus files. `slynx-clean` (installed with slynx; also
[extras/slynx-clean](extras/slynx-clean)) takes them away again. Run it **before** removing slynx:
as it is, it only shows what it would do; `--do` as root cleans the system, `--do` as you
your home, `--own` also slynx's own folders (it says first what of yours goes with them: mailboxes,
passwords, calendar lists). Every place is
listed in [the Handbook, Files](handbook/files.txt).

### A Slackware package

`slackware/` has a SlackBuild: it builds a package under `/usr`, and `removepkg` takes all of it
away again, `rc.slynx-guard` included. See [slackware/README](slackware/README).

### Packages

Every release has ready packages for **Slackware -current** (`.txz`), **Debian 13** (`.deb`),
**Arch** (`.pkg.tar.zst`) and the current **Fedora** (`.rpm`), built by GitHub from this repository.
The traffic guard is off after installing: slynxsys → Security → Traffic switches it on. On Debian the
keyring's login lines come in through `pam-auth-update`; on Arch and Fedora they are added by hand (Fedora:
in an authselect profile of your own, see [the Handbook, slynx-keyring](handbook/slynx-keyring.txt)).

## Contributing

Pull requests are welcome, no issue needed first: see [CONTRIBUTING.md](CONTRIBUTING.md).

## Documentation

The Handbook: every program, every setting, every key. The same text everywhere, from [handbook/](handbook/) in this
repository:

- in slynx: slynxsys → Documentation, with a search
- on the web: [slynx.org/docs](https://slynx.org/docs) and the [wiki](https://github.com/overcatbe/slynx/wiki)

GPL-3.0-or-later.
