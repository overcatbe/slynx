# Themen

Alles, was slynx zeichnet, kommt aus einem Thema: Farben, Schriften, Größen, Ecken, Abstände. Ändere es
in [slynxsys → Aussehen](page:desktop/appearance), und jedes slynx-Programm folgt sofort. Programme, die nicht
von slynx sind (GTK- und Qt-Programme, Browser), bekommen die Schriften und so viel vom Look, wie sie zulassen.

## Themen wählen und machen

Aussehen hat sechs Tabs: **Themen**, **Bearbeiten**, **Schriften**, **Bildschirm**, **Touch** und **Sprache**.

- [Themen](page:desktop/appearance/Themes) listet deine Themen und die, die mit slynx kommen. **Benutzen** wechselt zu
  einem, **Bearbeiten** öffnet es im Tab Bearbeiten, **Löschen** entfernt eins von deinen (zweimal klicken).
  slynx bringt **mars** (dunkel: damit fängst du an), **sunny** (hell), **slynx** und
  **TheOriginalSlynx** (Grün auf dunklem Pflaumenviolett: die Farben, in denen slynx entstanden ist) mit. Ein
  Thema, das du speicherst, steht sofort in der Liste.
- [Bearbeiten](page:desktop/appearance/Edit) zeigt oben, welches Thema du gerade bearbeitest. **Speichern** behält deine Änderungen.
  Willst du stattdessen ein neues Thema, tipp unter **oder neu anlegen** einen Namen ein (oder lass den Würfel einen erfinden) und
  dann Speichern. **↺** neben dem Namen holt das Thema so zurück, wie es zuletzt gespeichert war.
- [Schriften](page:desktop/appearance/Fonts): die Schriften, und wie Text gezeichnet wird. Sie gehören dir, nicht dem Thema:
  sie liegen in einer eigenen Datei, also ändert ein Themenwechsel oder -import nie deine Schriften.
- [Bildschirm](page:desktop/appearance/Screen): die Bildschirme und ihre Größen, slynxbar (eine Leiste unten, wenn du
  eine willst), wie Spiele im Vollbild gezeigt werden, Schatten und Einblenden, die Arbeitsflächen.
- [Touch](page:desktop/appearance/Touch): größere Zeilen und Knöpfe für Finger, das lange Drücken, der Griff in einer
  unteren Ecke, und Fenster, die an einer Bildschirmhälfte einrasten.
- [Sprache](page:desktop/appearance/Language): welche Sprache slynx spricht.

## Eine Farbe, durchgerechnet

Ein Thema beginnt mit **Ton** (Dunkel oder Hell) und **Deine Farbe**. Die **Harmonie** sucht dazu zwei weitere
Farben auf dem Farbkreis: Mono, Analog, Komplementär, Teilen, Triadisch oder Tetradisch. Deine
Farbe ist der Akzent (was gewählt ist, der Hauptknopf), Farbe 2 der Tastaturfokus.

- Der Farbkreis ist eine Scheibe: rundherum der Farbton, zur Mitte hin blasser (weiß in der Mitte).
  Zieh einen Punkt irgendwohin; Farbe 2 oder 3 gezogen ist deine eigene. Der Balken daneben macht den
  Punkt, den du zuletzt berührt hast (der mit dem Ring), heller oder dunkler.
- **↺** neben „Deine Farbe“ rechnet alles neu aus ihr aus.
- **Desktop**: eine Farbe (A), ein Verlauf von einer Farbe zur anderen (A → B) oder hin und zurück
  (A → B → A, die zweite Farbe hält sich durch die Mitte), in jedem **Winkel** (0 nach oben, 90 nach
  rechts, 180 nach unten).
- **Bild**: ein Hintergrundbild darüber. **Wählen…** öffnet millerSX zum Aussuchen, oder Rechtsklick
  auf ein Bild in millerSX → **Als Hintergrundbild**. **Stärke** unter 100 % lässt die Farbe oder den
  Verlauf durchscheinen, **✕** nimmt das Bild wieder weg. Bilder auf einem Server gehen nicht: zuerst auf diesen Rechner kopieren.
  Mit zwei Monitoren oder mehr gibt **Ein Bild je Monitor** jedem sein eigenes (Wählen… je Monitor, oder
  Das des Themas). Das gehört zu diesem Computer, wird sofort gespeichert und ist nicht Teil des Themas;
  aus, zeigt jeder Monitor wieder das Bild des Themas.
- **Fenster → Tönung**: graue Fenster, oder ein Hauch von Farbe 1, 2 oder 3.

## Die Farben

Die Harmonie errechnet jede Farbe, darum sind sie eingeklappt. Öffne **Farben** (unter Fenster), um
eine selbst zu setzen:

| Farbe | Wo |
|---|---|
| Hintergrund | die Fenster |
| Dunkler Hintergrund | Seitenleisten, der Editor |
| Felder, Linien | Textfelder, Knöpfe, Ränder und die Linien zwischen Zeilen |
| Text, Leiserer Text | Wörter, und leisere Wörter |
| Gefahr | Warnungen, Dinge, die löschen |
| Alles gut | gute Nachrichten, Zeichenketten im Code |

Eine Farbe, die du hier setzt, gehört dir: Deine Farbe, die Harmonie, der Farbkreis oder die Tönung
lassen sie, wie sie ist, und Text und Akzent heben sich von deinem Hintergrund ab. **↺** neben
Farben errechnet sie alle wieder; der Wechsel zwischen Dunkel und Hell fängt ebenfalls neu an.

Darunter: **Ecken**, **Ränder**, **Innenabstand** und **Abstand** in px, das **GTK-Thema**, das GTK-Programme
bekommen, und die **Symbole**: die von slynx, die von slynx mit einem anderen Thema als Reserve, oder eigene.
Ihre **Farben**: die zwei, in denen sie gezeichnet werden, die eine in die andere (zweimal dieselbe:
eine Farbe). Sie folgen dem Thema (so, dass sie sich vom Hintergrund abheben), bis du sie setzt;
**↺** holt die des Themas zurück. Die Farben des Desktops haben auch ein eigenes **↺**.

GTK- und Qt-Programme können die Symbole von slynx nicht selbst färben (sie wären schwarz):
**slynx-Symbole für GTK zeichnen**, neben dem GTK-Thema, gibt ihnen eine Kopie mit eingetragenen Farben
(etwa 4 MB, in ~/.local/share/icons/slynx-colors), neu gemacht, wann immer das Thema gespeichert wird;
aus, ist die Kopie weg. Qt- und KDE-Programme bekommen die Farben des Themas außerdem als Farbschema,
slynx.colors: Krita und andere Programme mit einem eigenen Themenmenü führen es als „slynx“. Programme
nehmen Farben und Symbole beim Start: schließen und wieder öffnen. Firefox, Thunderbird und
Electron-Programme zeichnen sich selbst und nehmen nur hell oder dunkel.

## Schriften

**Normal** für alles und **Überschriften** für Überschriften. Kleiner Text nimmt die normale Schrift, etwas
kleiner. Die Schrift des Terminals steht unter [slynxsys → Programme → slynxterm](page:desktop/terminal). Jede installierte
Schrift geht; pt-Größen wachsen mit der Skalierung, px-Größen bleiben genau, so bleiben Bitmap-Schriften wie Terminus scharf.

Rechts, wie Text gezeichnet wird: glatte Kanten (Antialiasing), Hinting und die Subpixel-Reihenfolge (Keine
zeichnet graue Kanten, die anderen färben sie passend zur Pixelanordnung deines Bildschirms).

**Titelleisten**: Normal, Größer oder Am größten. Die Titelleisten der Fenster wachsen, und mit ihnen
Text, Knöpfe und das kleine Symbol, für Augen, die es lieber größer mögen. Wie die Schriften ist das in
jedem Thema gleich.
