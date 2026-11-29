# slynxsys: the system app

**One window for the whole machine:** how the desktop looks and feels, the AI on it, what runs,
how safe it is, and what it serves. slynx is an X11 desktop ready for AI, servers and security,
and slynxsys is where you see and change all of that.

slynxsys is the only settings app slynx has. The bridges that hand settings on (theme, GTK,
Xresources, keyboard, menu, autostart) live in `apps/bridges/`.

## The window

```
┌──────────────────┬──────────────────────────────────────────────────┐
│ [ search…      ] │  Models                                          │
│                  │  ──────────────────────────────────────────────  │
│ DESKTOP          │                                                  │
│   Appearance     │   (the page, scrolls when it is long)            │
│   Fonts          │                                                  │
│   Keyboard…      │                                                  │
│ AI               │                                                  │
│ ▸ Models         │                                                  │
│   Pictures       │                                                  │
│   Voice          │                                                  │
│ SERVICES         │                                                  │
│ SECURITY         │  ──────────────────────────────────────────────  │
│ SERVER           │  status line                    [Revert] [Apply] │
└──────────────────┴──────────────────────────────────────────────────┘
```

- **Sidebar:** the areas as headings, their pages below. One click shows a page.
- **Search** at the top of the sidebar finds pages *and* single settings ("dpi", "port", "ssh"):
  every page lists the words it answers to; a hit opens the page and marks the setting.
- **The page** scrolls when it is longer than the window. Nothing is squeezed.
- **Apply / Revert** at the bottom, per page. Where a change can be seen at once (colours, fonts,
  keyboard), it is live while you try, and Apply makes it stay; Revert reads the files again.
  Pages that only show things (open ports, what runs) have no Apply.
- **Leaving a page with changes** asks: Apply, Revert, or stay.
- **Deep links:** `slynxsys --page ai/models` opens a page, so other programs (the menu, AIcove,
  the panel) can send you straight there. `slynxsys --apply` at login restores what has to be
  set again each session (keyboard, input), as `slynxsys --apply` does today.

## A page

Every page is its own file in `apps/slynxsys/pages/`, with one small table that says what it is:

```c
const SysPage page_models = {
    .area = "AI", .name = "Models", .id = "ai/models",
    .words = "model llama gguf gpu layers context download hugging face",
    .build = models_build,      /* makes its widgets */
    .load = models_load,        /* reads the files into the widgets */
    .apply = models_apply,      /* writes them; NULL = nothing to apply */
    .dirty = models_dirty,      /* changed since load? */
};
```

The app knows only this table: adding a page is adding a file and one line in the list.
A page never touches another page's files.

## Where settings live

Plain text, always, so everything can also be changed in an editor and kept in git.

- **slynx's own:** `~/.config/slynx/` (theme, input, nav.conf, autostart, as now).
- **Other programs' formats** are written by bridges, as described in [design.md](design.md):
  GTK's settings.ini and gtk.css, Xresources, Qt colour schemes, XSETTINGS.
- **AI:** slynxsys does not keep its own copy. It reads and writes **AIcove's files** in
  `~/.config/aicove/`: `launchers/*.txt` (one model each: `name`, `model`, `options`, …),
  `tools/*.txt` (one program each: `start`, `stop`, `address`, buttons) and `config.toml`
  (model folder, llama-server, GPU, port). AIcove stays their owner and keeps reading them;
  both programs see the same files, nothing has to run in between. Unknown keys are kept as they
  are, comments too, so neither program loses what the other wrote.
- `config.toml` needs a small reader for the part of TOML AIcove uses (strings, numbers,
  booleans, lists of strings, comments). No TOML library.

## Root

slynxsys always runs as you. Some things need root (system services, the firewall, updates).
For those there is **one small helper**, `slynx-roothelper` (all of slynx's root jobs), started through polkit (`pkexec`) for
**one action at a time**:

- The helper knows a **fixed list of actions** (start/stop/enable a service, add or remove a
  firewall rule, …), each with checked arguments. It never runs a command it is handed.
- Before asking for the password, the page says exactly what will happen.
- Every action has its own polkit action id (`org.slynx.root.services`, `org.slynx.root.disk`, …, all for slynx-roothelper), so a copy in
  `/etc/polkit-1/actions/` can loosen or tighten each one.
- What root did is logged (`~/.local/state/slynx/slynxsys.log`).

Nothing in slynxsys ever runs as root as a whole program.

## The areas

What each area is for; the pages are a first list, not a promise.

**Desktop**: how it looks and feels. Appearance, Fonts, Keyboard & mouse, Menu, Autostart, Screen,
Default apps, later the Panel. (The old app's pages, carried over.)

**System**: the machine's sound and network. Changes take effect at once, no Apply.
- *Sound* (built): output and input with volume and mute, every program playing with its own
  volume, mute and output. libpulse (plain C, no GLib), which PipeWire's pipewire-pulse answers;
  the sound server keeps the settings.
- *Network* (built): the connections with their address, Wi-Fi on/off, the networks around,
  connect (a saved one, or a new one with its password), disconnect, look again; refreshes every
  few seconds. NetworkManager's D-Bus interface spoken directly with libdbus (libnm is GLib);
  NetworkManager keeps networks and passwords, polkit decides who may change them.

**AI**: everything AI on this machine, shared with AIcove.
- *Models*: the launchers: model file, context, GPU layers, options; which model files are on
  disk and how big; start/stop a model; download from Hugging Face.
- *Pictures*: the image server, LoRA folder, unload when idle.
- *Voice*: text to speech (voxcpm-voices or any server with `voices`/`speak`), later speech input.
- *Search*: the web search the AIs use (SearXNG address).
- *GPU*: what the card has and what is used, the budget AIcove counts with.

**Services**: what runs.
- *Tools*: AIcove's tools (local sites, servers, the AI helpers): running or not,
  start/stop, logs, the extra buttons.
- *System*: Slackware's `/etc/rc.d/rc.*` services: on/off at boot, start/stop now (through the
  helper).

**Security**: how open the machine is.
- *Open ports*: what listens, on which address, which program (`ss`); this machine only or the
  network.
- *SSH*: your keys, `authorized_keys`, the server's main settings.
- *Firewall*: the rules, and a simple "nothing in from the network except …".
- *Updates*: what slackpkg would update, security fixes first.
- *Passwords & keyring*: the password store (pass + GnuPG), shared with AIcove, and **slynx-keyring**
  (see below): which programs have stored secrets, lock/unlock, what is in it.

**Server**: what the machine serves.
- *Web*: local sites (Apache/PHP, wwwdev-style), ports, logs.
- *WireGuard*: tunnels, up/down.
- *Remote machines*: SSH hosts you work with.

## slynx-keyring

Programs keep their secrets (Chromium's password key, Signal's key, mail and chat logins) in a
keyring, through the freedesktop **Secret Service** on D-Bus. XFCE has none of its own and borrows
gnome-keyring, which asks for its password whenever the login didn't unlock it. slynx brings its
own:

- **slynx-keyring** (`apps/keyring/`): a C program that answers as the Secret Service
  (`org.freedesktop.secrets`) on the session bus: collections, items, search, aliases ("default"
  → "login"), sessions (plain, and the encrypted DH one libsecret prefers). Chromium, Signal and
  every libsecret program keep their secrets there without knowing the difference. libdbus, no
  GLib.
- **Its own small store** on this machine only: `~/.local/share/slynx/keyring/`. A random master
  key (256 bit) encrypts each collection's file with **AES-256-GCM**; the master key itself is
  kept locked with the **login password** through **Argon2id** (slow on purpose). Nothing syncs:
  these keys belong to this machine. OpenSSL's libcrypto does the cryptography.
- **Unlocked at login, asked for once at most**: a PAM module (`pam_slynx_keyring.so`, optional
  in `system-auth`, next to pam_gnome_keyring) takes the login password at login and puts it in
  the user's kernel keyring for a few minutes; slynx-keyring, started by slynx-session, takes it
  from there, unlocks the master key and forgets the password. Only if that didn't happen (another
  way of logging in, or the password changed elsewhere) does it ask, once, in a slynx window.
  Changing the password: the PAM module's password step locks the master key anew.
  Once open, the master key (never the password) waits in the user's kernel keyring for as long as
  the login lasts: leaving slynx and starting it again from the same console asks nothing. The
  PAM module removes it when the login ends; it never touches the disk.
- **root stays out**: root has its own password (polkit asks for it); the keyring is the user's.
- **NetworkManager's secret agent** too (`apps/keyring/nmagent.c`): VPN and Wi-Fi passwords that a
  connection leaves to an agent (flags 1, or 2: asked each time) come from the keyring, or a slynx
  window asks for them once ("Remember it" keeps them). Registered on the system bus as
  org.slynx.keyring; only NetworkManager (root) may ask, and the system bus's own rules keep the
  rest out before it. Kept as libsecret keeps them (connection-uuid, setting-name, setting-key),
  in XFCE nm-applet did this with gnome-keyring.
- **Moving over from gnome-keyring**: while it still runs and is unlocked, `slynx-keyring
  --import` reads every collection and item from it as a client and writes them into the new
  store; gnome-keyring's files are left as they are. Only after checking that Chromium and Signal
  still find their keys does slynx-keyring take the name.
- slynxsys' *Passwords & keyring* page shows what is stored for which program, and removes secrets
  of programs that are gone.

### Moving over from gnome-keyring, step by step

Nothing changes until step 4; gnome-keyring keeps its files throughout, so going back is
switching off (step 6).

1. `meson install` puts `slynx-keyring` in `bin/` and `pam_slynx_keyring.so` in
   `lib64/security/` under the prefix (`/usr/local`); neither runs yet.
2. As root, three lines in `/etc/pam.d/system-auth` (all "optional": a problem never stops a
   login). auth and password go **before** `pam_unix`: Slackware has it "sufficient", which ends
   the stack when it succeeds, so nothing after it runs (that's why pam_gnome_keyring, after it,
   never gets the password and gnome-keyring asks later). Our module asks for the password itself
   ("Password:"), and pam_unix takes the same one (try_first_pass): typed once. The password
   line goes after pam_pwquality (which asks for the new one) and before pam_unix. It only acts
   for logins (login, xdm, sddm …), never for root or for su/sudo.
   `sed -i '/^auth *sufficient *pam_unix.so/i -auth       optional      /usr/local/lib64/security/pam_slynx_keyring.so' /etc/pam.d/system-auth`
   `sed -i '/^password *sufficient *pam_unix.so/i -password   optional      /usr/local/lib64/security/pam_slynx_keyring.so' /etc/pam.d/system-auth`
   `sed -i '/^-session *optional *pam_gnome_keyring.so/a -session    optional      /usr/local/lib64/security/pam_slynx_keyring.so' /etc/pam.d/system-auth`
   Then log in once on another console (Ctrl+Alt+F2) while a root shell stays open, before
   logging out of the session you're in.

   **On other systems** (the lines differ; without them nothing breaks, the keyring just asks
   for its password once after login):
   - **Debian, Ubuntu and theirs:** nothing to do. `meson install` puts
     `/usr/share/pam-configs/slynx-keyring` there and runs `pam-auth-update --package`, Debian's
     own tool: it adds the three lines to `common-auth`, `common-password` and `common-session`
     ("Additional", after pam_unix, where pam_gnome_keyring sits) and keeps them through updates.
     Out again: `pam-auth-update --remove slynx-keyring`.
   - **Arch:** the same three lines in `/etc/pam.d/system-auth` as on Slackware, but Arch's
     pam_unix lines aren't "sufficient", so the `sed` lines above don't find them: put the auth
     line right before `auth … pam_unix.so`, the password line right before
     `password … pam_unix.so`, the session line at the end. The module's path follows your
     prefix (`/usr/local/lib/security/` on Arch).
   - **Fedora:** `/etc/pam.d/system-auth` is made by authselect, which overwrites changes made by
     hand. Make a profile of your own and put the lines there (the same places as on Arch, in
     its `system-auth` and `password-auth`):
     `authselect create-profile slynx -b local`, edit the two files in
     `/etc/authselect/custom/slynx/`, then `authselect select custom/slynx`.
3. That login (the other console is enough: the kernel keyring is per user, not per session)
   leaves the password for ten minutes. Then, in a terminal of the X session, while
   gnome-keyring still answers:
   `slynx-keyring --import`. The first time it makes the slynx keyring with the login
   password (from the login, or asked in the terminal), then copies every collection and item;
   gnome-keyring may ask for its own password if its keyring is locked.
   `slynx-keyring --list` shows what arrived: names and programs, never a secret.
4. Switch it on: `slynx-keyring --enable`, log out and in. It writes `use = yes` in
   `~/.config/slynx/keyring` (slynx-session then starts slynx-keyring before any program) and
   the user's own D-Bus service files (`~/.local/share/dbus-1/services/`, which win over the
   system's): a call to org.freedesktop.secrets with nobody answering starts slynx-keyring, and
   org.gnome.keyring and the Secret portal's gnome-keyring backend start nothing. As root, the
   two pam_gnome_keyring lines go from system-auth (their `auto_start` started gnome-keyring at
   every login): `sed -i '/pam_gnome_keyring.so/d' /etc/pam.d/system-auth`.
   Chromium and Electron programs (Signal …) choose their keyring by the desktop's name, and
   don't know "slynx": they need `--password-store=gnome-libsecret` in their launcher (a copy
   in `~/.local/share/applications/`; Chromium has it in `/etc/chromium/`). We don't pretend to
   be another desktop (`slynx:XFCE`) for it.
5. Check: Chromium shows its saved passwords; Signal starts with its chats.
6. Going back: `slynx-keyring --disable` (and the pam_gnome_keyring lines back), log out and in:
   gnome-keyring answers again, as before.

Tested (all with test secrets, a private D-Bus and a PAM stack of our own through
`pam_start_confdir`, never the real keyring): store, look up, replace, search, delete with
libsecret's `secret-tool` over the encrypted (DH) session; the password window, wrong and right;
the PAM module's hand-over, password change and a password changed elsewhere; the import twice
over from another Secret Service.

## What libslynx needs for it

In the order the pages need them:

1. **Scroll view**: a page taller than the window.
2. **Sidebar with headings**: the list, with group headings that can't be selected.
3. **Search field** with a clear button (the entry plus an icon).
4. **Table**: rows with columns (models, ports, services), sortable, one row selected.
5. **Text view, read-only, monospace**: logs, with "follow the end".
6. **Images** through stb_image: model and persona pictures, icons.
7. **File picker**: model files, folders.
8. **Dialog**: "Apply, Revert or stay", "this will run as root: …".

## The road

1. This document. Read, changed, agreed.
2. The skeleton: window, sidebar with the five areas, search over page names, an empty page
   with Apply/Revert. Scroll view and sidebar headings in libslynx.
3. **AI → Models**, the first real page: reads and writes AIcove's launchers and config.toml.
   Table in libslynx.
4. **Services → Tools**: AIcove's tools, start/stop/logs. Text view in libslynx.
5. **Desktop**.
   Done: Appearance (automatic themes from one colour and a harmony, or every
   colour your own; desktop colour or gradient; shape; scale), with a Saved themes tab (yours and the ones that come with slynx,
   with previews: use, delete, new), Fonts, Terminal, Menu, Keyboard & mouse, Autostart.
   Pages that set theme variables are built from bound controls (`bind.c`: form_theme_color,
   _number, _choice, _check, _font), so a page is a list and all of them behave the same.
6. **Security**: Open ports (read only first), then SSH, then the rest.
7. **slynx-keyring**, and the Passwords & keyring page.
8. **Root helper** with the first actions, then System services, Firewall, Updates.
9. **Server**.

## Open questions

- Does AIcove keep its own settings windows when it runs outside slynx? (Probably yes, simplified;
  on slynx its 🤖 button opens `slynxsys --page ai/models`.)
- Start/stop of models: slynxsys starts llama-server itself, or asks AIcove? (Starting itself is
  simpler and works without AIcove; AIcove must then notice a model that is already running.)
- Remote machines (models on another PC through an SSH tunnel, as AIcove's `omen-*` launchers do):
  in Models, or in Server?
