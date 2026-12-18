# Security

slynx is meant to be a desktop you can trust: it does nothing behind your back, says where it
writes, and asks before anything goes online or runs as root.

**Off after install, one switch each.** The firewall, the traffic guard, the D-Bus guard and the frame
rate limit are off until you switch them on. Switched on, each is on now and after every boot (or
login); switched off, it's off in both. The keyring is the one exception: it's on for a new user.

## Root jobs

Every job that needs root goes through **one** small helper, `slynx-roothelper`, started through
**polkit** (`pkexec`): you see the password prompt, and the actions are listed in
`/usr/share/polkit-1/actions/org.slynx.*.policy`. Nothing in slynx is setuid.

## The firewall

slynxsys → Security → **Firewall**: what may come in from the network. Its own nftables table
(`slynx_fw`), nothing else touched; kept in `/etc/slynx/firewall.conf`. One switch: on is on now and
at every boot (Slackware: `/etc/rc.d/rc.firewall`, systemd: `slynx-firewall.service`). Should it
not come up at boot, the page says so.

## The traffic guard

Watches every **new outgoing** connection: which program, which user, to which name and port.
**slynxtraffic** shows it live (also inside slynxsys → Security → **Traffic**). Places on your
**never list** (`/etc/slynx-guard/never`) are blocked for every program, the DNS lookup included.
Everything else goes through: it's a watcher, not a wall. If `slynx-guardd` stops or crashes, the
network keeps going.

**Off** until you switch it on. **Start** in slynxtraffic (also inside Security → Traffic) is on now
and at every boot, **Stop** is off now and at boot. Its log, `/var/log/slynx-guard.log`, only grows while it runs (moved
aside at 5 MB).

## The keyring

slynx has its own **Secret Service** (`slynx-keyring`): your programs' passwords, encrypted, the key
made from your password with Argon2id. Its own polkit agent too. Opened by your login password if
you add three optional lines to `/etc/pam.d/system-auth` (slynxsys → Security → Passwords &
keyring → Move); you can stay on gnome-keyring, or go back to it.

## SSH from outside

slynxsys → Security → **SSH**: keys only, or a password plus a **code from your phone** (TOTP). slynx
keeps its settings in `/etc/ssh/sshd_slynx.conf` and adds one Include line at the top of
`sshd_config`; the rest of that file is never edited.

## Programs started on demand

Any package can drop a D-Bus service that any program can wake. slynx shows them in slynxsys →
System → Startup → **On demand**. **Off** for a new user (whoever had it before keeps it on). Switched
on, at every login: one that is new since your last login stays blocked until you allow it. Only
slynx's own session uses that list, other desktops don't see it.

## The lock

`slynxlock` (Super+L, idle, the lid, before sleeping) holds keyboard and mouse until your password
opens it; the password goes through PAM. It locks before the machine sleeps (System → Power: Lock
the screen before every sleep, on as it comes).

## Going online

slynx itself never phones home. What goes online, and only when you press it or set it up:

- **More languages…** (Language & locale): one language file from slynx's GitHub
- **Fetch now** (the bar clock's holidays): one country and one year to Nager.Date
- **Find models…** and the voice model's **Download** (slynxsys → AI): Hugging Face
- **An imported persona's LoRA** that came as a link: downloaded when you say so
- **AIcoveSX's Web/links**: your own SearXNG, and the pages you or the persona open
- **slynxmail**: your mail servers, while it's open; a mail's pictures only with HTML full
- **Updates**: the system's own updater, when you press Refresh or update

The first two are anonymous: no name, no address, no ID; the User-Agent is just `slynx`.

One more connection: the bar's music talks to **MPD**: if MPD is installed, on this machine only
(its socket, or localhost:6600), else at the address you give it (slynxsys → slynxbar → Widgets →
Music; "off" switches it off), and only there. Its password, if MPD has
one, goes to it as MPD's protocol has it: in plain text, so over the network only to an MPD you
trust.

## Found something?

slynx has been through a security review; more eyes are welcome. Report it on GitHub.
