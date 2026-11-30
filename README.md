# slynx

A desktop for X11, and only X11. **S**lackware in front, **X** at the end, a lynx in the middle.

Written in C on Xlib and Xft: no GTK, no GLib, no GNOME, no KDE, no Wayland.
Light, plain text config, modern-looking, sharp.

**Modern X11.** X11 isn't the past: slynx has its own compositor (vsync, shadows and fades if you
want them, games straight through), HiDPI scaling, touch screens, themes you build yourself, and
one settings place for everything. About 33 MB of RAM for all of it.

**AI built in, and private.** slynxsys runs your AI models on your own machine (chat models,
pictures, voice, web search for them) and shows what is loaded where. Nothing goes to a cloud.

**Security thought through from the start.** Every root job goes through one small helper and
polkit, nothing setuid. A firewall, and a traffic guard that shows which program talks to where.
Its own keyring and polkit agent. SSH from outside with keys only, or a password plus a code from
your phone. A security review has been through all of it; more eyes are welcome.

Early days. What is there:

- `lib/`: **libslynx**, the toolkit, growing one element at a time
- `apps/slynxsys/`: **slynxsys**, the one place for all settings: desktop, AI, security, server
- `apps/wm/`: **slynx-wm**, the window manager with its own compositor
- `apps/nav/`: **slynxnav**, the menu: right-click on the empty desktop
- `apps/bar/`: **slynxbar**, the panel with the window buttons
- `apps/control/`: **slynxcontrol**, quick controls (sound, network, screen)
- `apps/term/`: **slynxterm**, the terminal: one window, no tabs, black and white, its own VT parser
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

Add `-Dfun_languages=true` to `meson setup` for Pirate, Wizard, Wienerisch and LOLCAT.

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
- **the traffic guard starts at boot**: `/etc/rc.d/rc.slynx-guard` (executable = on), plus one
  short block each in `rc.local` and `rc.local_shutdown` that starts and stops it. Nothing else in
  those files is touched. Don't want it: `chmod -x /etc/rc.d/rc.slynx-guard`, or Stop in slynxtraffic.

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
- **the firewall at boot**: slynxsys → Security → Firewall → "On at boot".

### Remove (as root)

```sh
ninja -C build uninstall
```

That leaves what the install scripts made on the machine: delete `/etc/rc.d/rc.slynx-guard` and
the slynx block in `rc.local` and `rc.local_shutdown` by hand.

In your home folder, slynx's colours stay in GTK's files and its font rules in fontconfig's. Your
own colours and fonts back (as you, with slynx not running):

```sh
sed -i '/^\/\* slynx theme: start/,/^\/\* slynx theme: end \*\//d' ~/.config/gtk-3.0/gtk.css ~/.config/gtk-4.0/gtk.css
rm -f ~/.config/fontconfig/conf.d/50-slynx.conf
```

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

- [docs/design.md](docs/design.md): what slynx is, how it's built, the decisions, the road
- [docs/slynxsys.md](docs/slynxsys.md): slynxsys, the settings app
- [docs/theme.md](docs/theme.md): the theme file and all its variables
- [docs/icons.md](docs/icons.md): slynx's icons

GPL-3.0-or-later.
