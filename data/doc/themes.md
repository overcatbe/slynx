# Themes

Everything slynx draws comes from one theme: colours, fonts, sizes, corners, spacing. Change it
in [slynxsys → Appearance](page:desktop/appearance), and every slynx program follows at once. Programs that aren't
slynx's (GTK and Qt programs, browsers) get the fonts and as much of the look as they allow.

## Choosing and making themes

Appearance has seven tabs: **Themes**, **Edit**, **Fonts**, **Screen**, **Workspaces**, **Touch** and
**Language & locale**.

- [Themes](page:desktop/appearance/Themes) lists your themes and the ones that come with slynx. **Use** switches to
  one, **Edit** opens it on the Edit tab, **Delete** removes one of yours (click it twice).
  slynx comes with **mars** (dark: the one you start with), **sunny** and
  **Cobalt Dawn** (light), **slynx** and **TheOriginalSlynx** (green on deep plum: the colours slynx
  was made in). A theme you save is in the list straight away.
- [Edit](page:desktop/appearance/Edit) shows at the top which theme you're editing. **Save** keeps your changes.
  To make a new theme instead, type a name under **or create new** (or let the die think of one) and
  then Save. **↺** beside the name brings the theme back as it was last saved.
- [Fonts](page:desktop/appearance/Fonts): the fonts, and how text is drawn. They're yours, not the theme's:
  they live in a file of their own, so switching or importing themes never changes your fonts.
- [Screen](page:desktop/appearance/Screen): the screens and their sizes, the way to slynxbar's
  settings, windows snapping to half the screen, how fullscreen games are shown, the frame rate limit.
- [Workspaces](page:desktop/appearance/Workspaces): how many, and a tiling template for each that wants one.
- [Touch](page:desktop/appearance/Touch): bigger rows and buttons for fingers, the long-press, and the handle in
  a bottom corner.
- [Language & locale](page:desktop/appearance/Language): how dates and numbers look, and which language slynx speaks.

## One colour, worked out

A theme starts from **Tone** (Dark or Light) and **Your colour**. The **Harmony** picks two more
colours from yours on the wheel: Mono, Analogous, Complementary, Split, Triadic or Tetradic. Your
colour is the accent (what's chosen, the main button), colour 2 the keyboard focus.

- The wheel is a disc: round for the hue, towards the middle paler (white in the middle). Drag a
  dot anywhere on it; dragging colour 2 or 3 makes it yours. The bar beside it makes the dot you last
  touched (the one with a ring) brighter or darker.
- **↺** beside Your colour works everything out from it again.
- **Desktop**: one colour (A), a gradient from one colour to another (A → B), or there and back
  (A → B → A, the second colour held through the middle), at any **Angle** (0 up, 90 to the right,
  180 down).
- **Picture**: a wallpaper over it. **Choose…** opens millerSX to pick one, or right-click a picture
  in millerSX → **Set as wallpaper**. **Strength** below 100 % lets the colour or gradient show
  through, **✕** takes the picture away again. Pictures on a server can't be used: copy them to this machine first.
  With two monitors or more, **A picture per monitor** gives each its own (Choose… per monitor, or
  The theme's). That's this computer's, saved at once, not part of the theme; off, every monitor
  shows the theme's picture again.
- **Windows → Tint**: grey windows, or a hint of colour 1, 2 or 3.

## The colours

The harmony works out every colour, so they're folded away. Open **Colours** (under Windows) to set
one yourself:

| Colour | Where |
|---|---|
| Background | the windows |
| Dark background | sidebars, the editor |
| Fields, lines | text fields, buttons, borders and the lines between rows |
| Text, Quieter text | words, and quieter words |
| Danger | warnings, things that delete |
| Fine | good news, strings in code |

A colour you set here is yours: changing Your colour, the harmony, the wheel or the tint leaves it
as it is, and the text and the accent are made to stand out from your background. **↺** beside
Colours works them all out again; switching between Dark and Light starts them over too.

Below them: **Corners**, **Borders**, **Padding** and **Spacing** in px, the **GTK theme** that GTK
programs get, and the **Icons**: slynx's own, slynx's with another theme as a backup, or one of your own.
Their **Colours**: the two they're drawn in, one into the other (the same twice: one colour). They
follow the theme (made to stand out from the background) until you set them; **↺** gives the
theme's back. The desktop's colours have a **↺** of their own too.

Under them: **3D look**, **Soft shadows under windows** and **Windows fade in and out**, the last two off
unless a theme switches them on.

GTK and Qt programs can't colour slynx's icons themselves (they'd be black): **Render slynx icons for
GTK**, beside the GTK theme, gives them a copy with the colours written in (about 4 MB, in
~/.local/share/icons/slynx-colors), made again whenever the theme is saved; off, the copy goes.
Qt and KDE programs also get the theme's colours as a colour scheme, slynx.colors: Krita and other
programs with a theme menu of their own list it as "slynx". Programs take colours and icons when they
start: close them and open them again. Firefox, Thunderbird and Electron programs paint themselves
and only take light or dark.

## Fonts

**Normal** for everything and **Headings** for headings. Small text takes the normal font, a bit
smaller. The terminal's font is on [slynxsys → Programs → slynxterm](page:desktop/terminal). Any installed font works;
pt sizes grow with the scale, px sizes stay exact, so bitmap fonts like Terminus stay sharp.

On the right, how text is drawn: smooth edges (antialiasing), hinting, and the subpixel order (None
draws grey edges, the others colour them for your screen's pixel layout).

**Title bars**: Normal, Bigger or Biggest. The windows' title bars grow, and their text, buttons and
little icon with them, for eyes that like it bigger. Like the fonts, it's the same in every theme.
