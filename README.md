# slynx

**S**lackware in front, **X** at the end, a lynx in the middle.

## What

A whole Linux desktop for X11 (perhaps XLibre later, let's see), written from scratch in C on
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

> **New in 0.0.8:**
> DO git fetch && git reset --hard origin/main pls ;)
> - **The lock screen** without a box: your desktop as it is, a line to write the password on, its
>   colour always standing out from what's behind it (light or dark theme alike)
> - **Suspend** in the menu and on Ctrl+Alt+Delete, **Hibernate** too where the machine can
> - slynxbar takes **50 launchers and drawers** (more than 32 vanished)
> - The session files carry the full path to slynx-session, so SDDM and XDM list source installs too
> - [extras/slynx-clean](extras/slynx-clean): takes away again what slynx wrote outside its package
> - **Alt+F2**: ↓ ↑ through the suggestions, Enter takes one
> - **Your own keys**: a key and a command each (slynxsys → Keys → Your own)
> - **More languages…**: the fun ones fetched from GitHub in one step, or Import… a .po / .mo
> - **Language & locale**: the locale's formats for the whole session, the language separate
>   (Greece and English together), English when slynx hasn't got the locale's language
> - **Alt+Tab** with a window switcher: held, every window of the workspace as a preview with its
>   title; a quick tap still just goes to the window before
> - **slynxcal**: a click on the bar's clock shows the month (weekends and today in the theme's
>   colours, the wheel for the months); the clock in 24 or 12 hours; public holidays if you want
>   them (Fetch now, from Nager.Date; slynxcal itself never goes online)

> **0.0.7:** **tiling** (a template per workspace: halves, top and bottom, thirds, 2×2; tabs, drag
> and drop between zones, gaps, the zones' programs start at login), **up to 8 workspaces**, **up
> to four bars** at any edge with their own layout, the **pin** (always on top), a font picker,
> theme Import/Export, one wallpaper that comes with slynx, the **traffic guard off at boot**
> unless you switch it on (slynxsys → Security → Traffic).

## Screenshots

Click one to see it big.

<p>
<a href="docs/screens/aicovesx-buddy-mars.png"><img src="docs/screens/aicovesx-buddy-mars.png" width="49%" alt="AIcoveSX: Buddy paints a sunset on Mars"></a>
<a href="docs/screens/aicovesx-balthazar-well.png"><img src="docs/screens/aicovesx-balthazar-well.png" width="49%" alt="AIcoveSX: Balthazar the Unsupervised and the burning well"></a>
</p>

slynxsys → Appearance → Edit, the theme editor, in the three themes that come with slynx: mars, slynx and sunny.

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
- `apps/bar/`: **slynxbar**, the panel with the window buttons; always there, hiding intelligently,
  or only at the bottom edge
- `apps/control/`: **slynxcontrol**, quick controls (sound, network, screen)
- `apps/term/`: **slynxterm**, the terminal: one window, no tabs, black and white, its own VT parser;
  its title shows what runs in it (ssh, mc, tmux)
- `apps/aicovesx/`: **AIcoveSX**, personas to chat and write with, on your own AI models
- `apps/files/`: **millerSX**, the file manager
- `apps/edit/`: **slynxedit**, the text editor
- `apps/view/`: **slynxview**, the picture viewer
- `apps/shot/`: **slynxshot**, screenshots
- `apps/svg/`: **slynxsvg**, the icon editor
- `apps/note/`: **slynxnote**, notifications
- `apps/lock/`: **slynxlock**, the screen locker
- `apps/power/`: **slynx-power**, the power key, lid and battery
- `apps/keyring/`: **slynx-keyring**, the password keyring (Secret Service), with its PAM module
- `apps/guard/` + `apps/traffic/`: **slynx-guardd** and **slynxtraffic**, the traffic guard
- `apps/roothelper/`: **slynx-roothelper**, the one program that does root jobs for slynx
- `apps/bridges/`: hand the theme on to GTK, Qt and X programs
- `apps/clip/`: **slynxclip**, the clipboard keeper (what you copied stays; a history if you want)
- `apps/mount/`: **slynx-mount**, network places (sftp, smb, rsh) as folders every program can open
- `apps/totp/`: **pam_slynx_totp**, the phone code for SSH logins from outside
- `apps/handle/`: **slynxhandle**, the handle on touch screens (Super key and panel for a finger)
- `tools/slynx-session`: the session; `slynx` on the console starts it, so does `startx` once
  `xwmconfig` chose slynx (`data/xinitrc.slynx`), and a login manager (`data/xsession/slynx.desktop`)
- `examples/hello.c`: lesson 1, a window with text in it, every line explained
- `data/themes/`: ready-made themes

## Install on Slackware

Made and used on **Slackware-current**. Everything it needs is stock Slackware, nothing from
SlackBuilds.org. **It doesn't build on Slackware 15.0:** the keyring's Argon2id needs OpenSSL 3.2
or newer, and 15.0 has 1.1.1 (meson stops with that sentence). The same goes for Debian 12 and
Ubuntu 24.04; Debian 13 and Arch are fine.

### What it needs

To build (all stock Slackware packages):

- X: `libX11` `libXext` `libXi` `libXrender` `libXft` `libXcomposite` `libXdamage` `libXfixes`
  `libXpresent` `libXrandr` `libXtst` `libXScrnSaver` `libxkbfile` `fontconfig`
- pictures: `libpng` `libjpeg-turbo` `libwebp`
- the rest: `dbus` `pulseaudio` (its library), `sqlite` `openssl` `qrencode` `parted`
  `libarchive` `keyutils` `libnetfilter_queue` `pam`
- and `meson`, `ninja`, `gcc`, `gettext` to build it

What it talks to while running (a full Slackware install has them all):

- `elogind`, `polkit`, `dbus`: the session, power, root jobs
- `NetworkManager`, `bluez`: the network and Bluetooth pages
- `pipewire` + `wireplumber` (or PulseAudio): sound
- `nftables`: the firewall and the traffic guard
- `udisks2`: USB sticks and disks in millerSX
- `xrandr`, `xinput`, `setxkbmap`: screens, touchpad, keyboard layouts
- `sshfs`: sftp:// in millerSX
- optional: `ffmpeg` (video and music pictures), `poppler` (PDF pictures), `git` (millerSX's Git
  menu), `file`

### Build (as you)

```sh
git clone https://github.com/overcatbe/slynx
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
- **the traffic guard, off at boot**: `/etc/rc.d/rc.slynx-guard` (not executable = off), plus one
  short block each in `rc.local` and `rc.local_shutdown` that starts and stops it while it is
  executable. Nothing else in those files is touched. Switched on (now and at boot): Start in
  slynxtraffic, also inside slynxsys → Security → Traffic.

### Start it

- from the console: `xwmconfig`, pick **slynx**, then `startx`. Or just type `slynx`.
- from a login manager: choose the **slynx** session.

Back to your old desktop: `xwmconfig` again.

### Try it with a test user first

Every desktop writes its settings into your home folder when it runs, and slynx does too: its
colours go into GTK's and Qt's files and its font rules into fontconfig's, so the programs of your
other desktop would wear them as well. To look around first and keep your own home as it is, try it
as a new user (as root):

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
  gnome-keyring step by step: [docs/slynxsys.md](docs/slynxsys.md), "Moving over from gnome-keyring".
- **SSH from outside with a code from your phone**: slynxsys → Security → SSH → "Logging in from
  outside" sets it up and says what it changes.
- **the firewall, now and at boot**: slynxsys → Security → Firewall → "On".

### Remove (as root)

```sh
ninja -C build uninstall
```

That leaves what slynx wrote outside its own files: `rc.slynx-guard` and its blocks in `rc.local`
and `rc.local_shutdown`, and in your home its colours in GTK's and Qt's files and its font rules in
fontconfig's. [extras/slynx-clean](extras/slynx-clean) takes them away again: run as it is, it only
shows what it would do; `--do` as root cleans the system, `--do` as you your home. Every place is
listed in [Where slynx writes](docs/where-slynx-writes.md).

### A Slackware package

`slackware/` has a SlackBuild: it builds a package under `/usr`, and `removepkg` takes all of it
away again, `rc.slynx-guard` included. See [slackware/README](slackware/README).

### Packages

Every release has ready packages for **Slackware -current** (`.txz`), **Debian 13** (`.deb`) and
**Arch** (`.pkg.tar.zst`), built by GitHub from this repository. On Debian the traffic guard is on
after installing and the keyring's login lines come in through `pam-auth-update`; on Arch the
guard waits for `systemctl enable --now slynx-guard`.

## Contributing

Pull requests are welcome, no issue needed first: see [CONTRIBUTING.md](CONTRIBUTING.md).

## Documentation

The [wiki](https://github.com/overcatbe/slynx/wiki) (made from [docs/](docs/README.md) in this
repository): getting started, programs, keys, slynxsys, themes, tiling, language & locale,
security, where slynx writes, FAQ, changes.

- [docs/design.md](docs/design.md): what slynx is, how it's built, the decisions, the road
- [docs/slynxsys.md](docs/slynxsys.md): slynxsys, the settings app
- [docs/theme.md](docs/theme.md): the theme file and all its variables
- [docs/icons.md](docs/icons.md): slynx's icons

GPL-3.0-or-later.
