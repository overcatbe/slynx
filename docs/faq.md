# FAQ

**Is slynx a theme for XFCE (or a window manager with a panel)?**
No, it's a whole desktop, with its own toolkit, window manager, settings and programs.

**Wayland?**
No. X11, on purpose. X.Org and XLibre both work.

**Which distributions?**
Every release has packages for Slackware -current, Debian 13, Arch and the current Fedora. Anywhere else,
Slackware 15.0 too: build it from source, the [README](../README.md) says how.

**Can I use just one program, without the slynx session?**
Yes. Install slynx, stay on your own X11 desktop and start what you like.

**Will it change my XFCE (or other desktop)?**
No. Its programs change nothing there. A slynx session gives GTK and Qt programs its colours, and takes them
out again at logout: your other desktop looks as before. ([Where slynx writes](where-slynx-writes.md))

**Can I try it without touching my own setup?**
Yes: log in, look around, log out. Nothing at all in your home: with a
[test user](../README.md#try-it-with-a-test-user-first).

**How do I get rid of it again?**
Run `slynx-clean` first, then remove the package. Your mails, passwords and calendars stay unless you say
otherwise. [Step by step](../README.md#remove-as-root).

**Do my GTK and Qt programs run on it? Steam, games?**
Of course.

**What do I need for the AI?**
A graphics card with 8 GB, or a laptop with 16 GB of memory, is enough to start. The rest is in
[Getting started with AI](aicovesx.md). Don't want any AI? Then don't start it.

**Does slynx go online?**
Never by itself, and there's no account. Your mail, AIcoveSX's web search, downloads and updates go online
when you use them. More in [Security](security.md).

**Tabs and splits in the terminal?**
Not in slynxterm, on purpose. Use tmux, or [tiling](tiling.md): there every program gets tabs.

**Pirate? Wizard? USS Enterprise?**
Yes. slynxsys → Appearance → Language & locale → More languages…

**What does it cost, and can I help?**
Nothing, it's free software, GPL-3.0-or-later. Help is [welcome](../CONTRIBUTING.md).

**Where do I report a bug?**
On [GitHub](https://github.com/overcatbe/slynx/issues) or in the LinuxQuestions thread. The log helps:
`~/.local/state/slynx/session.log`.
