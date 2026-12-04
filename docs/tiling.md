# Tiling

slynx's workspaces are free by default: windows go where you put them. A workspace can get a
**template** instead, and then its windows sit in zones.

## Setting it up

slynxsys → Appearance → **Workspaces**:

1. **How many** workspaces (1 … 8).
2. **Template for**: which workspace.
3. **Shape**: None, Halves, Top and bottom, Thirds, 2×2.
4. Drag the lines in the picture until it fits (2×2: also the point where they cross); the
   percentages show while you drag.
5. **Gap**: room between the zones and round them, 0 … 32 px. A right click in a gap opens the
   desktop's menu.
6. **Zones**: a program for a zone if you want one (a terminal also gets a folder).
7. Apply.

## On a workspace with a template

- **Nothing floats.** Every window is in a zone: its program's zone if it has one, else an empty
  zone, else a tab in the zone you're working in.
- **Several windows in one zone** are a stack: tabs in the title bar, a click or Super+PgUp /
  Super+PgDn switches.
- **Drag a window** (its title bar) or **one tab** of a stack to another zone: the zone lights up,
  let go and it's there.
- The window menu (Alt+Space) has To workspace → Workspace N → Zone M.
- Windows can't be resized inside a zone: the lines in slynxsys set the sizes.
- Dialogs, fixed-size windows and fullscreen games stay loose.
- **At login** the zones' programs start in their zones. That means starting the program, not
  bringing back its tabs or files.

**Remove template…** is a real reset: the workspace's windows close (asked nicely, like ×) and its
setup is forgotten. To change something, edit the template instead.

Settings: `~/.config/slynx/wm` (`tiling-N`, `tiling-N-zoneM`, `tiling-N-gap`).
