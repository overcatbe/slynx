# Paint jobs (themes)

Everythin' slynx draws comes from one paint job: colours, letterin', sizes, corners, spacin'.
Change it in [slynxsys → The ship's paint](page:desktop/appearance), and every slynx program
follows at once, like a fleet followin' the flagship. Programs that aren't slynx's own crew
(GTK and Qt programs, browsers) get the letterin' and as much o' the look as they'll allow.

## Choosin' and makin' paint jobs

The ship's paint has six tabs: **Paint jobs**, **Edit**, **Letterin'**, **Screen**, **Touch** and
**Lingo**.

- [Paint jobs](page:desktop/appearance/Themes) lists yer own paint jobs and the ones that come
  aboard with slynx. **Use** puts one on the hull, **Edit** opens her on the Edit tab, **Walk the
  plank** gets rid o' one o' yers (click it twice, so no paint job drowns by accident).
- [Edit](page:desktop/appearance/Edit) shows at the top which paint job ye're workin' on. **Stow it**
  keeps yer changes. To paint a new one instead, type a name under **or paint a new one** (or let
  🎲 dream one up) and then Stow it. **↺** beside the name brings the paint job back as she was
  last stowed.
- [Letterin'](page:desktop/appearance/Fonts): the fonts, and how text be drawn. They're the same in
  every paint job: Make it so writes them into all yer stowed paint jobs, so switchin' paint jobs
  never changes yer letterin'.
- [Screen](page:desktop/appearance/Screen): the screens and their sizes, slynxbar (a bar along the
  bottom, if ye want one), how full-screen games be shown, shadows and fades, the decks
  (workspaces).
- [Touch](page:desktop/appearance/Touch): bigger rows and buttons for fingers (and hooks), the long
  press, the ship's wheel (the handle) in a bottom corner, and snappin' windows to half the screen.
- [Lingo](page:desktop/appearance/Language): which tongue slynx speaks.

## One colour, worked out

A paint job starts from **Tone** (Dark as night or Bright as day) and **Yer colour**. The
**Harmony** picks two more colours from yers on the wheel, like a navigator readin' the compass:
Mono, Analogous, Complementary, Side by side, Triadic or Tetradic. Yer colour be the accent (what
be chosen, the main button), Colour 2 the keyboard focus.

- Drag a dot round the wheel to choose Colour 2 or Colour 3 yerself.
- **↺** beside Yer colour works everythin' out from her again.
- **Deck**: one colour (Solid) or a gradient (↕ or ↔) from one colour to another.
- **Windows → Tint**: grey windows, or a hint o' Colour 1, 2 or 3.

## The colours

The harmony works out every colour, so they be folded away below decks. Open **Colours** (under
Windows) to set one yerself:

| Colour | Where she shows |
|---|---|
| Background | the windows |
| Dark background | sidebars, the editor |
| Fields, lines | text fields, buttons, borders and the lines between rows |
| Text, Quieter text | words, and quieter words (whispered, like a mutiny plan) |
| Danger | warnin's, things that send stuff to the bottom |
| Fair winds | good news, strings in code |

Below them: **Corners**, **Borders**, **Paddin'** and **Spacin'** in px, the **GTK theme** that
GTK programs get, and the **Icons**: slynx's own (slynx only), slynx's with another icon theme as
a spare (slynx with a spare), or one o' yer own (Yer own).

## Letterin' (fonts)

**Normal** for everythin' and **Headin's** for headin's. Small text takes the normal font, a wee
bit smaller. The terminal's font be on [slynxsys → Programs → slynxterm](page:desktop/terminal).
Any font ye've got aboard works; pt sizes grow with the scale, px sizes stay exact, so bitmap
fonts like Terminus stay sharp as a cutlass.

On the right, how text be painted: smooth edges (antialiasing), hinting, and the subpixel order
(None draws grey edges, the others colour 'em for yer screen's pixel layout).
