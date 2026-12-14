# Programme

Die Programme, die mit slynx kommen. Keins davon hat ein Einstellungsmenü: Ihre Einstellungen sind in
slynxsys.

## slynxsys: ein Ort für jede Einstellung

Der ganze Rechner in einem Fenster: wie slynx aussieht, seine Programme, das System (Tastatur, Ton,
Netzwerk, Energie, Hardware, Sensoren, was startet), die KI darauf, wie sicher er ist und was er anbietet.
Keins der slynx-Programme hat ein eigenes Einstellungsmenü: Du stellst die Dinge hier ein, einmal.

Die Suche oben links findet jede Seite nach dem, was darauf steht. Eine Seite mit etwas zum Speichern hat
unten Übernehmen und Zurücksetzen.

`slynxsys --page system/sound` öffnet direkt eine Seite; `slynxsys --list` zeigt die Namen aller Seiten.

## slynxnav: das Menü

Ein Rechtsklick auf den leeren Desktop öffnet es, an der Maus: slynxsys ganz oben, deine Programme in
deinen Kategorien, dann zwei Untermenüs: Werkzeuge (Ausführen, ein Terminal hier, Ordner / Datei anlegen) und
Sitzung (Bildschirm sperren, Bereitschaft, Ruhezustand (nur wenn der Rechner kann: Swap und Resume eingerichtet),
Abmelden, Neu starten und Herunterfahren; die letzten drei fragen erst). Alle zeigen und Nav-Einstellungen …
stehen ganz unten.

Was es zeigt und in welcher Reihenfolge, stellst du in [slynxsys → Programme → slynxnav](page:desktop/slynxnav) ein: Hak Programme an oder zieh
sie in dein Menü, sortiere es durch Ziehen, Rechtsklick dort für Kategorien. Alle zeigen im Menü
zeigt kurz jedes Programm. Icons in the menu (zuerst aus): jedes Programm mit seinem Symbol, jede
Kategorie mit dem von slynx. Unter einer Linie dort: Werkzeuge und Sitzung. Zieh eine Zeile aus einem
heraus, dann steht sie für sich im Menü, über ihnen; zieh sie zurück, dann ist sie wieder im Untermenü.
Entfernen lassen sie sich nicht.

## slynxcontrol: alles auf der Super-Taste

Tipp Super an (die Windows-Taste) oder im Touch-Modus den runden Griff, und es nimmt den ganzen Bildschirm ein, über
einem abgedunkelten Desktop: der Name deines Computers, darunter deine angehefteten Programme (groß genug für Finger),
**Alle Programme** (jedes Programm, A bis Z, Seite für Seite) und **Einstellungen**; darunter jedes offene Fenster
als Livebild, egal auf welcher Arbeitsfläche (ein kleines W2 sagt, wo, wenn du mehr als
eine hast; minimierte Fenster warten auch hier). Rechts Datum und Uhrzeit, Akku, Lautstärke, Netzwerk,
das Tray und die letzten drei Meldungen. Noch einmal Super, Esc, ein Tippen auf freie Fläche oder eine Auswahl
schließt es.

Welche Programme daran angeheftet sind: [slynxsys → Programme → slynxcontrol](page:desktop/slynxcontrol).

## slynxbar: eine Leiste, wenn du eine willst

slynx braucht keine Leiste, aber Leiste 1 ist von Anfang an da, versteckt, bis die Maus an ihren Rand kommt: [slynxsys → Programme → slynxbar](page:desktop/programs/slynxbar) richtet sie ein, fügt weitere hinzu oder schaltet sie ab.
Bis zu vier Leisten, alle gleich: jede an dem Rand, den du wählst (unten, oben, links oder rechts; links und
rechts stehen sie, nur Symbole, außer die Leiste ist breit), so dick du willst und mit dem, was du für sie
ankreuzt. Alles wird dort eingestellt, nichts an der Leiste selbst. Ein Rand, eine Leiste: stellst du eine dorthin, wo schon eine ist, tauschen sie; die Zeile oben sagt, wo jede ist (Leiste 1 · Unten, Leiste 3 · aus). „Fenster aller Arbeitsflächen“ (ein Schalter für alle Leisten, aus, solange du ihn nicht einschaltest) zeigt nach den Fenstern dieser Fläche die der anderen, gedimmt, mit A2 · vor dem Titel; ein Klick geht dorthin. Leiste 1, wie sie kommt, von links nach rechts: das Menü, deine angehefteten Programme und die offenen Fenster dieser Arbeitsfläche
(ein Klick holt eins nach vorn, ein Klick auf das vorderste minimiert es, × schließt es, Ziehen verschiebt es). Rechts:
das Tray, die Nummern der Arbeitsflächen (wenn es mehr als eine gibt: ein Klick oder das Mausrad
wechselt), das Netzwerk, der Ton, die Zwischenablage und Datum und Uhrzeit.

- Arbeitsflächen: mit „Fenster beim Zeigen auf eine Arbeitsfläche“ eingeschaltet
  (wie es kommt aus) zeigt die Maus, die auf einer Nummer ruht, diese Arbeitsfläche klein: jedes
  Fenster ein Rahmen dort, wo es ist, mit Symbol und Titel, das vorderste markiert. Ein Klick auf ein
  Fenster geht zu ihm, ein Klick daneben zur Arbeitsfläche. Nur wo sie sind, keine Bilder: slynx-wm
  versteckt die Fenster anderer Arbeitsflächen.
- Netzwerk: Kabel oder WLAN mit seiner Stärke, ein kleines Schloss, solange ein VPN läuft. Ein Klick öffnet
  [Netzwerk](page:system/network), ein Rechtsklick listet deine VPNs zum Ein- oder Ausschalten.
- Ton: Ein Klick öffnet ein kleines Fenster mit einem Lautstärkeregler, Stumm und dem Weg zu [Ton](page:system/sound);
  darunter jedes Programm, das gerade spielt, mit seiner eigenen Lautstärke, und das Mikrofon: wer gerade
  aufnimmt, und sein Stumm. Das Mausrad macht lauter oder leiser, ein Mittelklick schaltet stumm.
- Zwischenablage: wird gezeigt, solange slynxclip läuft; ein Klick zeigt, was du vorher kopiert hast (wenn der Verlauf an ist).
- Tastatur (in slynxsys → slynxbar hinzufügen): die Belegung, die gerade gilt, mit ihrem Namen (my_keyboard, de). Ein Klick zeigt die aktiven Belegungen aus [Eingabe](page:system/input), die aktuelle abgehakt; ein Klick auf eine andere wechselt. Es folgt Win + Leertaste und jedem anderen Wechsel sofort.
- Musik: was spielt, von jedem Player, der MPRIS spricht (Strawberry, VLC, Spotify, die Browser),
  und von MPD, wenn seine Adresse eingetragen ist. Ein Klick: Abspielen, Stopp, weiter, die Player;
  „Immer diesen vorziehen“ bleibt bei deinem, wann immer er offen ist. Ein Rechtsklick: die
  Einstellungen (Knöpfe auf der Leiste, Breite des Titels, Laufschrift, MPD, ein Playlist-Editor).
- Uhr: die Zeit, wie slynxsys → slynxbar → Elemente → Uhr sie einstellt (24 oder 12 Stunden, das
  Datum, Sekunden). Ein Klick öffnet den Kalender neben der Leiste: ein, zwei oder drei Monate
  untereinander, heute und die Wochenenden in den Farben des Themas, das Mausrad oder ‹ › für die
  Monate davor und danach, ein Klick auf den Namen eines Monats zurück zu heute; Escape oder ein
  Klick daneben schließt ihn. Deine eigenen Termine erscheinen in der Farbe ihrer Liste (die Maus
  auf einem Tag: was darauf liegt); der Knopf unter den Monaten öffnet
  slynxcals Jahr (unten). Ein Rechtsklick auf die Uhr öffnet
  [ihre Einstellungen](page:desktop/programs/slynxbar/Widgets): der erste Tag der Woche, wie viele
  Monate, was der Knopf öffnet (slynxcals Jahr, das Standard-Kalenderprogramm oder nichts) und gesetzliche Feiertage,
  wenn du willst (aus, bis du es einschaltest): ein Land und Jetzt holen, das die des letzten,
  dieses und nächsten Jahres von Nager.Date (nagerholidays.com) holt; nur Land und Jahr werden
  gesendet. Sie erscheinen getönt mit einem Punkt, ihre Namen unter jedem Monat. Der Kalender
  selbst geht nie online.

Wird eine Leiste voll, behält die rechte Seite (das Tray, der Status, die Uhr) ihren Platz. Angeheftete
Programme, die nicht passen, kommen hinter ein **»**, ein Klick listet sie (eine Schublade als Untermenü). Die
Fenster werden schmaler, bis auf ihr Symbol; dann werden die Programme mit den meisten Fenstern gruppiert, ein
Knopf je Programm (ein Klick listet seine Fenster, minimierte leise), bis sie passen, und wieder getrennt, sobald
Platz ist; danach kommt der Rest hinter sein eigenes **»**.

Sie kann sich verstecken, bis die Maus den unteren Rand berührt. Was sie zeigt, und die Uhr (Uhrzeit, Datum und
Uhrzeit, mit Sekunden): ihre eigene Seite. Sie fragt nichts ständig neu ab: Netzwerk, Ton und
Zwischenablage sagen ihr Bescheid, wenn sie sich ändern.

## slynx-wm: die Fenster

Zeichnet die Rahmen und Titelleisten der Fenster und bringt sie ohne Tearing auf den Bildschirm. Zieh an einer
Titelleiste, um ein Fenster zu verschieben. Ein Rechtsklick auf den Desktop öffnet das Menü, ein Antippen von Super öffnet
slynxcontrol.

Arbeitsflächen: eine zu Beginn, bis zu acht ([slynxsys → Aussehen → Arbeitsflächen](page:desktop/appearance/Workspaces)). Strg+Alt+← und → oder
Strg+Alt+1 … 8 wechseln zwischen ihnen; mit Umschalt kommt das Fenster, in dem du bist, mit.

Kacheln: eine Arbeitsfläche kann eine Vorlage haben, auf derselben Seite: Hälften, oben und unten,
Drittel oder 2×2. Zieh die Linien im Bild, bis es passt, wähl für jeden Bereich ein Programm (ein
Terminal bekommt auch einen Ordner), Übernehmen. Ab dann:

- beim Anmelden starten diese Programme in ihren Bereichen (4 Terminals warten auf Arbeitsfläche 2);
- das Programm eines Bereichs kommt in seinen Bereich; alles andere, was du dort öffnest, nimmt einen
  leeren Bereich, sonst einen Reiter im Bereich, in dem du arbeitest;
- mehrere Fenster in einem Bereich sind ein Stapel: Reiter in der Titelleiste, ein Klick oder
  Super+PgUp / PgDn wechselt;
- auf einer Arbeitsfläche mit Vorlage schwebt nichts frei: zieh ein Fenster (oder einen Reiter eines
  Stapels) in einen anderen Bereich, er leuchtet auf, loslassen, und es ist dort;
- das Fenstermenü (Alt+Leertaste) hat Auf Arbeitsfläche → Arbeitsfläche 2 → Bereich 1 … 4;
- Abstand: Platz zwischen den Bereichen und rundherum (0 … 32 px); ein Rechtsklick dort öffnet das Menü.

Neu starten heißt: das Programm neu starten, nicht seine Reiter, offenen Dateien oder ssh-Sitzungen.
Vorlage entfernen setzt wirklich alles zurück: die Fenster der Arbeitsfläche schließen sich, ihre
Einrichtung ist vergessen.

Firefox kommt ohne Titelleiste: es zeichnet dort seine Tabs, bekommt deshalb keinen slynx-Rahmen und
lässt sich nicht in eine Zone ziehen. Schalte seine Titelleiste ein: Rechtsklick auf seine Tabs →
Symbolleiste anpassen… → Titelleiste ankreuzen (unten links).

## slynxterm: das Terminal

Ein Fenster, eine Shell, keine Tabs. Farben, Schrift und was der Rechtsklick tut, stellst du ein in
[slynxsys → Programme → slynxterm](page:desktop/terminal). Es versteht alles, was ein modernes Terminalprogramm braucht
(vim, mc, htop und Ähnliche, Farben, die Maus), behält 5 000 Zeilen zum Zurückblättern (bis 50 000,
in slynxsys einstellbar) und kopiert und fügt ein wie andere X-Programme: mit der Maus auswählen, mit
der mittleren Taste einfügen, oder Strg+Umschalt+C und Strg+Umschalt+V. Mehr als ein Bildschirm: über
den oberen oder unteren Rand hinausziehen, dann blättert es weiter (schneller, je weiter draußen), oder
dort klicken, wo es anfängt, blättern, und mit Umschalt+Klick dort, wo es endet. Strg+Umschalt+F sucht im
Verlauf, Strg+Klick öffnet eine Adresse (http, https, www) im Browser, und Strg+Plus, Strg+Minus und
Strg+0 machen die Schrift größer, kleiner und wieder wie vorher. Ein Link unter der Maus wird
unterstrichen, auch einer, der über mehrere Zeilen geht, und die Links, die Programme ausgeben
(`ls --hyperlink`, gcc, git: Text, der für eine Adresse steht), zeigen ihre echte Adresse daneben;
Strg+Klick öffnet auch die, aber nur für den Browser, die Mail oder eine Datei auf diesem Rechner.

`slynxterm -d folder` startet in diesem Ordner, `slynxterm -e command` führt darin einen Befehl aus. Wo ein neues
startet, sagt Startet in (Persönlicher Ordner, Desktop oder ein Ordner von dir); in einem Ordner geöffnet
(millerSX, Neues Fenster) startet es dort.

Auf dem Tab **Funktionen** in slynxsys: ein **eigener Startbefehl** statt deiner Shell (`bash -l`,
`tmux new -A -s main`, `ssh myserver` …; ein Programm, das slynx verlangt, etwa ssh aus slynxsys oder ein
Update, startet weiterhin; schlägt dein Befehl fehl, bleibt das Fenster offen und sagt, wie er endete), und
**Vorschläge beim Tippen** (bash): der Rest eines Befehls, leise hinter dem Cursor, aus dem in diesem Fenster
Getippten, deinem bash-Verlauf, dann der eigenen Liste von slynx mit häufigen Befehlen. → übernimmt ihn; er
wird nie von selbst ausgeführt. bash markiert dafür selbst seine Eingabezeile (nichts wird in deine .bashrc
geschrieben); wo es keine Markierung gibt (eine andere Shell, eine Passwortabfrage, vim, ssh, tmux), wird
nichts vorgeschlagen.

## millerSX: der Dateimanager

Deine Dateien in Miller-Spalten: Jeder Ordner von `/` bis dorthin, wo du bist, steht in einer eigenen Spalte,
und was du wählst, wird rechts gezeigt: ein Bild, an den Bereich angepasst, Seite 1 eines PDFs, ein Einzelbild
eines Videos, das Cover einer Musikdatei, der Anfang einer Textdatei, was in einem Archiv ist, und die Details
(Größe, Datum, Rechte, Besitzer); ein Doppelklick auf ein Bild öffnet es. Ein Ordner zeigt seine
Bilder als Galerie oder, wenn du willst, als Liste mit Größe, Typ, Datum, Rechten und Besitzer:
die Leiste oben in der Vorschau eines Ordners schaltet alle Ordner zwischen Galerie und Details um
(ebenso slynxsys → Programme → millerSX → Ordner zeigen); ein Klick auf eine Spaltenüberschrift
sortiert den Ordner. Rechtsklick → „…“ sortieren gibt einem Ordner seine eigene Reihenfolge. Den
Anfang einer Textdatei und die Liste eines Archivs kannst du lesen und kopieren: mit der Maus über die
Zeilen ziehen, dann Strg+C (oder ein Mittelklick in einem anderen Programm); hineinschreiben lässt
sich dort nichts.

Oben entlang: Hoch, Persönlicher Ordner, `/` (Computer: deine Platten, USB-Sticks und Freigaben, mit Einhängen und sicherem
Entfernen), Lesezeichen, der Ort (tipp einen Pfad, Eingabe geht hin; beim Tippen steht darunter, was auf der Platte ist, Tab ergänzt wie eine Shell), Suchen und das Menü (neues Fenster,
Einstellungen, Suchen, als root öffnen, versteckte Dateien).

- Die Lesezeichen sind dieselben, die millerX, Thunar und die Dateidialoge zeigen. Das Menü setzt ein Lesezeichen
  für den Ordner, in dem du bist (Strg+D), oder entfernt es, und öffnet den Papierkorb.
- Der Papierkorb öffnet sich in einem eigenen Fenster (schließ es, und du bist, wo du warst), mit allem im
  Papierkorb von jeder Platte, nach Name, Löschdatum, ursprünglichem Ort oder Größe: Zurücklegen (Eingabe) bringt es zurück,
  wo es war, Endgültig löschen (Entf) und Papierkorb leeren fragen erst.
- Der Papierkorb hat auch einen eigenen Knopf in der Werkzeugleiste: ein Klick öffnet ihn, ein Rechtsklick leert ihn.
  Sein Symbol ist eine Katze, die schläft, solange der Papierkorb leer ist, und sich übergibt, wenn er voll ist.
  slynxsys → Programme → millerSX → Papierkorb nimmt den Knopf oder die Zeile in den Lesezeichen weg oder zeigt einen Eimer.
- Zieh am rechten Rand einer Spalte, um sie breiter oder schmaler zu machen; ein Doppelklick auf den Rand stellt sie zurück.

- Pfeiltasten bewegen durch die Spalten, Eingabe öffnet (eine Datei mit ihrem Programm), Tippen springt zu einem Namen.
- Nichts läuft, ohne zu fragen: Ein Programm sagt, dass es eins ist (egal wie es heißt), ein Starter zeigt den
  Befehl, den er ausführen würde, ein Skript fragt, ob es laufen soll oder ob du es lesen willst.
- Kopieren und Einfügen klappt auch mit anderen Dateimanagern (Thunar, millerX, Dateidialoge). Ein gewählter
  Ordner bekommt, was du einfügst; Strg+Umschalt+V (Als Verknüpfung einfügen) legt stattdessen Verknüpfungen hin. Ziehen und Ablegen auch: Strg kopiert, Umschalt verschiebt, beide verknüpfen, Alt oder
  Ziehen mit der rechten Taste fragt.
- Entf legt Dinge in den Papierkorb (denselben Papierkorb, den andere Dateimanager nutzen), Umschalt+Entf löscht
  endgültig, nachdem es gefragt hat. Wenn schon etwas da ist, wählst du: Überspringen, Beide behalten, Ersetzen oder
  Zusammenführen. Kopieren und Verschieben laufen im Hintergrund.
- Das Rechtsklick-Menü: Öffnen mit (deine Programme dafür, Anderes Programm…, Dateityp prüfen),
  Als Standard festlegen, Archive (Hier entpacken, Entpacken nach…, Packen …), Zwei vergleichen (die ältere zuerst; im eigenen Fenster Seiten tauschen und Als .diff speichern …), Prüfsummen, Pfad kopieren,
  Terminal hier öffnen, Eigenschaften (Alt+Eingabe, auch die Rechte) und Als root öffnen.
- Packen … öffnet ein Fenster: Name und Art (zip, tar.gz, tar.xz, tar.zst, 7z), wo es gespeichert
  wird (Wählen… nimmt einen anderen Ordner), wie stark gepackt wird (Keine, Schnell, Normal, Am
  besten) und, bei zip, ein Passwort (mindestens 12 Zeichen, zweimal getippt; AES-256 oder
  ZipCrypto). Kein Passwort: ein normales zip.
- Ein verschlüsseltes zip fragt beim Entpacken zuerst nach seinem Passwort; ein falsches fragt
  noch einmal. Verschlüsselte 7z- oder rar-Archive öffnet 7-Zip oder ein anderes Archivprogramm
  (Öffnen mit …).
- Eigenschaften zeigt die Rechte als Zahl (755), die du tippen kannst: Eingabe oder das Schließen
  des Fensters wendet sie an, auch auf mehrere Einträge auf einmal. Die Häkchen folgen ihr.
- Eigenschaften eines Ordners: Alles darin … setzt eine Zahl für alle Dateien darin und eine für
  alle Ordner, so tief es geht. Links wird nicht gefolgt, andere darin eingehängte Laufwerke
  bleiben unberührt, und was sich nicht ändern ließ, steht am Ende in einer Liste.
- Die Spalten folgen Änderungen auf der Platte von selbst.
- Suchen (Strg+F) findet Namen, die enthalten, was du tippst, in dem Ordner, in dem du bist, und in jedem Ordner
  darunter. Wähl einen Fund, um ihn rechts zu sehen, Eingabe öffnet ihn in den Spalten, Escape geht zurück.
- Mehr Spalten als hineinpassen: Die älteren rutschen nach links weg. Die Leiste unter den Spalten,
  Umschalt+Mausrad oder Kippen des Mausrads blättern sie sanft; eine Auswahl zeigt wieder die neueste.
- Als root (Als root öffnen) werden für die Vorschau keine Bilder, Videos, PDFs oder Archive gelesen: nur
  ihre Details.

Seine Einstellungen: [slynxsys → Programme → millerSX](page:desktop/programs/millersx) (auch Strg+,).
`millersx folder` öffnet dort.

## slynxedit: der Editor

Für Code und Text. Links: der Ordner, in dem du arbeitest, den du im Feld darüber wählst
(er wird gemerkt). Dateien öffnen sich als Tabs; ein • auf einem Tab heißt, sie ist nicht gespeichert. Neu laden, rechts
von den Tabs, ist für eine Datei da, die sich auf der Platte geändert hat, während deine nicht gespeichert ist. Der Rand zwischen Ordner und Dateien ist ein Griff: zieh ihn, um den Ordner breiter oder
schmaler zu machen; fast zugezogen, verschwindet der Ordner. Ein Doppelklick darauf oder Strg+B blendet ihn aus oder ein.

Oben: **Datei** (Neu, einen Ordner oder eine Datei öffnen, wie beim letzten Mal öffnen, Speichern, Speichern unter,
Schließen) und **Text** (Kommentar an oder aus, Zeilen und Wörter zählen, Spaltenansicht, und die Farben, Kodierung
und Zeilenenden der Datei). Eine Datei bleibt, wie sie war: UTF-8 oder Latin-1, Linux- (LF) oder Windows-Zeilenenden
(CRLF); Text → Kodierung oder Zeilenenden (oder ein Rechtsklick auf ihren Tab) ändert das fürs nächste Speichern.
Die Zeile ganz unten zählt die Wörter, die der Markierung, solange es eine gibt: 2 Sekunden nachdem du aufhörst zu
tippen, sofort bei einer Markierung oder einer anderen Datei. In der Spaltenansicht teilt sie sich auch: die Zeile jeder
Datei unter ihr.

Ein Fenster: eine Datei, die du öffnest, während slynxedit offen ist, kommt dort als Tab hinein. Der Rechtsklick auf einen
Tab gibt ihr ein **eigenes Fenster** oder stellt sie in die **Spaltenansicht**; oder zieh ihn: an eine andere Stelle der Tabs, auf
die linke oder rechte Hälfte des Editors (Spaltenansicht), auf ein anderes slynxedit-Fenster oder auf den Desktop (ein
eigenes Fenster). Was nicht gespeichert ist, geht mit. Datei → Neues Fenster öffnet ein zweites.
In der Spaltenansicht hat jede Spalte ihre eigenen Tabs; ein Tab, in die andere Reihe gezogen, kommt in diese Spalte.
**Vergleichen** (rechts bei den Tabs, nur dann) markiert die Zeilen, die sich unterscheiden: in der Datei, in der du
bist, als neu, in der anderen (gegen die verglichen wird) als alt, so wie sie im Editor stehen, gespeichert oder
nicht; die Zeile ganz unten sagt, gegen welche. Solange die Markierungen da sind, scrollen beide
zusammen, die Zeilen, die beide haben, auf gleicher Höhe (wo eine Seite Zeilen hat, die der anderen
fehlen, wartet die andere). Noch einmal Vergleichen, oder wieder eine Spalte, und
die Markierungen verschwinden. Datei → Beenden (Strg+Q) schließt das Fenster, wie sein ×. Ein Fenster, dessen letzter Tab weggezogen wurde, schließt sich.

- Farben je nach Sprache: C, Shell, Python, PHP, JavaScript, CSS, HTML, Lua, Markdown, JSON,
  Konfigurationsdateien, Diff, Perl, YAML, SQL, Rust, Go und BBCode (Forenbeiträge: Tags, die Zitate leise).
  Die Farben kommen aus deinem Thema. Ein Rechtsklick auf den Reiter einer Datei → Farben wählt sie
  von Hand (BBCode in einer .txt …), solange sie offen ist.
- Eine Datei, die ein anderes Programm auf der Platte ändert (eine KI, ein Skript, git), wird von selbst neu geladen. Wenn du
  sie auch geändert und nicht gespeichert hast, überschreibt slynxedit deine Arbeit nicht: Es sagt es dir, und
  Neu laden nimmt die Fassung von der Platte.
- **Vorschläge beim Tippen** (anfangs aus; slynxsys → Programme → slynxedit), wie in slynxterm:
  tippst du am Ende einer Zeile, steht ab zwei Buchstaben der Rest eines Worts leise hinter dem Cursor,
  aus dieser Datei (das nächste zuerst), deinen anderen offenen Dateien, dann den eigenen Wörtern
  der Sprache (`uns` → unsigned in C). → übernimmt ihn; jede andere Taste, und er ist weg.
- Es schließt nie eine ungespeicherte Datei, ohne zu fragen.

`slynxedit folder` öffnet diesen Ordner, `slynxedit file …` öffnet Dateien.

## slynxcal: dein Kalender

slynxcal (im Menü, oder der Knopf unter den Monaten der Uhr) zeigt ein ganzes Jahr: deine Listen
links, die zwölf Monate in der Mitte, der gewählte Tag rechts.

- **Listen**: so viele du willst (Geburtstage, Freunde, Arbeit …), jede in einer Farbe. Ein Klick
  zeigt oder versteckt eine; ein Rechtsklick: Umbenennen …, Farbe …, Exportieren … (eine .ics-Datei),
  Löschen … (in den Papierkorb). Oben die Feiertage, wenn sie eingeschaltet sind (siehe die Uhr
  oben). **Neue Liste …**, **.ics importieren …**: eine Kalenderdatei (aus Thunderbird, einem
  Telefon, einer Webseite) wird eine eigene Liste; eine .ics-Datei mit slynxcal öffnen bietet
  dasselbe an.
- **Die Monate**: heute in der Akzentfarbe, Tage mit Terminen in der Farbe ihrer Liste (ein Punkt
  für jede weitere Liste), Feiertage mit einem Punkt. ‹ ›, das Mausrad oder Bild auf/ab: ein Jahr;
  die Pfeiltasten: ein Tag oder eine Woche; Pos1: heute. Die Maus auf einem Tag zeigt, was darauf
  liegt.
- **Ein Termin**: Hinzufügen … (oder Enter, oder ein Doppelklick auf einen Tag): ein Titel, seine
  Liste, der Tag, ganztägig oder von–bis, ein letzter Tag (eine Reise über mehrere Tage), wie er
  sich wiederholt (jeden Tag, jede Woche, jeden Monat oder jedes Jahr), „Jahre zählen“ für
  Geburtstage und Jahrestage („Anna (36)“), eine Notiz. Bearbeiten … oder ein Doppelklick ändert
  ihn; Löschen fragt bei einem wiederkehrenden Termin, ob nur dieser Tag oder alles. Strg+Enter
  speichert.

Jede Liste ist eine gewöhnliche .ics-Datei in ~/.local/share/slynx/calendar/, also lesen andere
Kalenderprogramme sie auch; importierte Termine behalten, was slynxcal nicht nutzt (Erinnerungen,
ihre Zeitzonen). Wiederholungen aus einer Datei, die slynxcal nicht ganz zeigen kann (etwa „der
letzte Werktag im Monat“), erscheinen einmal und bleiben, wie sie waren. slynxcal geht nie online
und erinnert dich an nichts: nichts davon läuft, wenn es zu ist.

**Geburtstage (Kontakte)** sind die Geburtstage und Jahrestage aus dem Adressbuch von slynxmail, eine
Liste, die slynxcal nur zeigt („Anna (36)“): Öffnen …, Farbe … und Exportieren … gehen, ändern tust du
sie in slynxmail → Kontakte. Sie ist da, wenn der Schlüssel des Adressbuchs im Schlüsselbund liegt.

## slynxmail: deine Mail

Einfach, mit Absicht. Alle Postfächer und alle Ordner in einer Liste, die neuesten oben; keine
Unterhaltungen. Oben: welches Postfach, welcher Ordner (Posteingang, Gesendet, Entwürfe, Archiv,
Junk, Papierkorb; bei einem einzelnen Postfach auch seine anderen Ordner mit Namen), **Ungelesen**
und eine Suche (Absender, Empfänger, Betreff). Ein Klick öffnet eine Mail unter der Liste, als
Text: HTML-Mail wird zu lesbarem Text, und nichts wird aus dem Netz geholt (keine Bilder, kein
„wurde geöffnet" für den Absender). Anhänge: das ⤓ am Ende einer Zeile speichert ihn in Downloads
(nie über eine Datei, die schon da ist); ein Doppelklick (oder Eingabe) öffnet ihn: eine Kopie, die
nur du lesen kannst, weg, wenn slynxmail schließt, vorher geprüft, was sie wirklich ist (ein Name kann
lügen): Programme und Skripte öffnen sich nie aus einer Mail, Bilder und PDFs in slynxview, alles
andere in deinem Programm für das, was es wirklich ist. Webadressen in einer Mail sind Links (ein
Klick fragt zuerst, mit dem Namen, wohin er wirklich geht, groß; dann dein Browser). **Privates
HTML** und **HTML voll** (über einer Mail mit HTML) zeigen sie, wie ihr Absender sie gemacht hat,
gereinigt, in einem dafür gesperrten Browserfenster: ein eigenes Profil, kein JavaScript, keine
Cookies. Privates HTML lädt nichts aus dem Netz (nur ihre eingebauten Bilder); HTML voll lädt auch
ihre Bilder aus dem Netz (und nur Bilder; 1 × 1-Tracker nie), dann erfährt der Absender, dass du sie
geöffnet hast. Ein Link darin fragt genauso. Firefox oder Chromium: slynxsys → Programme → slynxmail. Rechtsklick → **Quelltext in slynxedit**: die Mail, wie sie kam. Die Kante zwischen Liste und Mail ist ein Griff.

Mehrere auf einmal: Strg + Klick nimmt eine dazu, Umschalt + Klick (oder Umschalt+Pos1/Ende) alles
von dort, wo du bist, bis dorthin, oder drücken und über die Zeilen ziehen; Strg+A nimmt alle.
Rechtsklick auf eine Mail (oder auf das Gewählte): **Antworten**, **Allen antworten**,
**Weiterleiten**, **Als gelesen** oder ungelesen markieren, **Archivieren** (A): in den Archiv-Ordner
des Postfachs (angelegt, wenn es keinen hat), im Papierkorb **Zurück nach …**: dorthin zurück, wo
sie war (der Ordner, aus dem slynxmail sie in den Papierkorb gelegt hat; sonst der Posteingang),
**Jetzt löschen** (Entf): auf dem Server sofort weg,
kein Papierkorb, kein Zurück; oder **Spam**: jetzt gelöscht, und der Absender kommt auf deine
Spam-Liste (~/.config/slynx/mail-spam): seine Mail wird gelöscht, sobald sie kommt, im Posteingang
und Junk jedes Postfachs; und seine Domain auch: andere Mail von @dort kommt in Junk (nicht bei großen
Freemail-Domains, deinen eigenen oder solchen, an die du geschrieben hast: dann nur die Adresse).
Postfächer ▾ → **Spam-Liste …** zeigt, was darauf steht, durchsuchbar, × nimmt einen Eintrag weg. Auf der Zeile unter der Maus: ☆ (wichtig: ein ★ in der Liste, wie es andere
Mailprogramme auch zeigen), ⊘ Spam und × jetzt löschen; auf einer gewählten Zeile gelten sie für alle
gewählten. Eine Mail mit Stern wird nie nebenbei gelöscht: Löschen (oder Spam) fragt nach ihr, in
einer Gruppe gehen die anderen zuerst. Die Spalte Postfach zeigt sich nur bei allen Postfächern;
slynxmail öffnet mit den Posteingängen. Der **Papierkorb**, wie in millerSX: eine Katze schläft,
solange der Papierkorb aller Postfächer leer ist, und übergibt sich, wenn etwas darin liegt (oder der
Eimer); ein Klick zeigt die Papierkorb-Ordner, ein Rechtsklick **Papierkorb leeren …** (Mails mit
Stern bleiben). slynxsys → Programme → slynxmail wählt Katze oder Eimer und kann ihn alle so und so viele
Tage von selbst leeren (anfangs aus). **Jetzt abgleichen** (F5) holt neue Mail sofort (sonst alle 5
Minuten, solange slynxmail offen ist).

**Schreiben …** (Strg+N), und über einer offenen Mail **Antworten** (Strg+R), **Allen antworten**
(Strg+Umschalt+R) und **Weiterleiten** (Strg+L), jedes in einem eigenen Fenster: Von (welches
Postfach), An, Cc und Bcc (Adressen mit Kommas dazwischen; Bcc bekommt sie
ungesehen von den anderen, nur deine Kopie in Gesendet zeigt es), Betreff, der Text und Anhänge (Anhängen …,
oder Dateien aufs Fenster gezogen; höchstens 25 MB). Deine Antwort steht oben, deine Signatur
darunter, die beantwortete Mail zitiert unten; eine Weiterleitung nimmt die Anhänge mit. **Senden**
(Strg+Eingabe) gibt sie dem SMTP-Server des Postfachs; eine Kopie kommt in seinen Gesendet-Ordner,
und die beantwortete Mail wird als beantwortet markiert. Ein Fenster mit Text darin fragt vor dem
Schließen: nichts wird als Entwurf behalten. Die **Signatur** jedes Postfachs steht in seinem Fenster
(Postfächer ▾), die von Thunderbird kommen mit dem Import; in einer Mail, die du liest, ist die
Signatur (nach der Zeile „-- ") leiser.

Geschrieben wird in der normalen Schrift, ohne Zeilennummern: Strg+Z nimmt zurück (Wort für Wort),
Strg+Umschalt+Z oder Strg+Y stellt wieder her, Strg+F sucht und F3 findet das nächste. Webadressen
werden schon beim Tippen zu Links. Die Persona-Felder und das Schreibfenster von AIcoveSX schreiben
genauso.

In einer Mail, die du liest, lässt sich auch der Kopf auswählen und kopieren, und Mailadressen sind
Links: ein Klick oder Rechtsklick gibt **An … schreiben** und **Adresse kopieren**; ein Rechtsklick
auf Ausgewähltes kopiert es. An, Cc und Bcc schlagen beim Tippen Adressen vor: zuerst deine Kontakte,
dann die Leute, denen du schreibst, dann die, die dir schreiben (nie die Spamliste, nie No-Reply-Adressen); nach einem
Komma die nächste. slynxmail nimmt auch mailto:-Links (von einer Webseite): das laufende slynxmail
öffnet eine neue Mail mit An, Cc, Bcc, Betreff und Text; sonst wird nichts aus dem Link übernommen
(keine Anhänge), und senden tust du selbst. Damit es solche Links bekommt, wähle es in deinem Browser.

**Postfächer ▾**: jedes Postfach in einem eigenen Fenster (Server, Benutzer, Verschlüsselung,
Passwort), **Postfach hinzufügen** und **Aus Thunderbird**: seine IMAP-Postfächer mit einem Klick,
die Passwörter auch (in den Schlüsselbund), wenn Thunderbird kein Hauptpasswort hat. POP3 und
Lokale Ordner bleiben weg. Passwörter kommen nie in eine Datei: der Schlüsselbund hält sie. Läuft kein Schlüsselbund (ein anderer
Desktop, ein Build ohne slynx-keyring), fragt slynxmail beim Start nach dem Passwort und behält es nur, solange es
läuft. Das Auge neben einem Passwortfeld zeigt, was du getippt hast. **Verbindung prüfen** im Fenster eines
Postfachs probiert, was in den Feldern steht (meldet sich an und ab, speichert nichts, sendet nichts),
und sagt, wie es ging, für Eingang und Ausgang. Einfaches
IMAP und SMTP mit Passwort; kein Gmail, kein Outlook (die wollen ihre eigenen Anmeldungen).

Jedes Postfach gleicht sich selbst ab, alle 5 Minuten (slynxsys → Programme → slynxmail: Nachsehen
alle …) und bei **Jetzt abgleichen** (F5). Neue Mails können dort auch als Benachrichtigung kommen
(Bescheid geben: aus, von allen, nur von Leuten, denen du geschrieben hast; anfangs aus): ungelesen, im
Posteingang, angekommen, während slynxmail läuft. Solange slynxmail läuft, ist es im Tray: sein
Logo, die ungelesenen Mails in den Posteingängen als Zahl darauf; ein Klick holt slynxmail nach
vorn. Das Fenster wird nie versteckt: minimiert ist es wie jedes Fenster in der Leiste, und
geschlossen endet slynxmail, sein Tray-Symbol mit ihm. Die Liste kommt
aus der Kopie in ~/.cache/slynxmail, also ist sie sofort da, auch offline. Eine abgelehnte Anmeldung
wird nicht von selbst wiederholt (Server sperren dich sonst aus): Passwort richten, dann
Aktualisieren.

**Kontakte** (der Knopf neben Schreiben …, oder Strg+Umschalt+C): dein Adressbuch. Eine Karte hält
einen Namen, Mailadressen, Telefonnummern und Postadressen (jeweils privat, Arbeit oder andere),
Websites, Organisation und Position, Geburtstag, Jahrestag und eine Notiz; keine Bilder. **Neu …**
(Strg+N), ein Doppelklick ändert einen, Entf oder ein Rechtsklick löscht; die Suche findet alles auf
einer Karte. In einer Mail, die du liest, ein Rechtsklick auf eine Adresse: **Zu den Kontakten …**
(Name und Adresse schon eingetragen), oder **Der Kontakt …**, wenn er schon im Adressbuch ist.
**Importieren …**: eine .vcf (jede vCard: Thunderbird, ein Handy, Apple) oder eine .csv (der Export
von Google oder Outlook; Google: contacts.google.com → Exportieren → vCard): du siehst, wer in der
Datei ist, und hakst an, wer hinein soll; wer schon im Adressbuch ist, ist nicht angehakt.
**Exportieren ▾**: alle oder die ausgewählten, in eine .vcf, die nur du lesen kannst. **Doppelte (n)**
zeigt zwei Karten, die nach einer Person aussehen (eine gemeinsame Adresse oder derselbe Name),
nebeneinander: **Zusammenführen** macht eine Karte mit allem aus beiden (nichts geht verloren: was
keinen zweiten Platz hat, etwa ein anderer Geburtstag, kommt in die Notiz), **Beide behalten** fragt
zu diesen beiden nie wieder. Von selbst wird nie etwas zusammengeführt. **Sperren …** (ein
Rechtsklick) setzt die Adressen eines Kontakts auf die Spam-Liste: Mail von dort wird gelöscht, sobald
sie kommt, die Karte bleibt, außer du hakst sie weg; nur die Adressen, nie die Domain. Umgekehrt
schickt eine Domain auf der Spam-Liste die Mail eines Kontakts nie in den Junk.

**Tags** sind deine, und sie sind Gruppen: Es gibt keine, bis du einen machst, jeden mit Namen und
Farbe. Ein Rechtsklick auf Mails → **Tag ▸** setzt ihren Absender in diese Gruppe (oder heraus): Jede
Mail von ihm, alte und neue, zeigt sofort die Farbe der Gruppe, und ein Absender in zwei Gruppen bekommt
beide Farben. Ein Absender, der noch kein Kontakt ist, wird in dem Moment einer, mit der Gruppe auf der
Karte (die Zeile **Tags** der Karte zeigt und ändert sie auch). Mail von einer Mailingliste zählt als
von ihrer Liste, nicht von ihrer Adresse: GitHub schickt die Meldungen jedes Repositorys von einer
Adresse, also setzt ein Tag auf eine overcatbe/slynx-Mail die Liste overcatbe/slynx in die Gruppe (ein
eigener Kontakt), und andere Repositorys bleiben, wie sie sind. Eine offene Mail zeigt ihre Tags über dem Betreff; ein Klick auf einen listet alle Mails mit diesem Tag. Deine Tags verlassen nie diesen Rechner: Sie stehen auf deinen Kontaktkarten, nichts wird an die
Mails oder auf den Server geschrieben. **Neuer Tag…** in diesem Menü macht
einen. Mit deinem ersten Tag kommt eine **Tag-Auswahl** in die Leiste neben die Ordner, wie bei den
Postfächern: Jeder Tag oder einer von deinen (seine Farbe als Punkt) zeigt nur seine Mails; am Ende Neuer
Tag… und Tags… (slynxsys → Programme → slynxmail → Tags: umbenennen, Farbe, Reihenfolge, wobei der erste
eine Zeile zuerst färbt, und löschen, auch von den Kontakten und Mails).

Das Adressbuch ist eine versiegelte Datei (~/.local/share/slynx/contacts/book, AES-256-GCM): Ohne
ihren Schlüssel kann niemand sie lesen, nicht einmal die Namen. Der Schlüssel liegt in deinem
Schlüsselbund (slynx-keyring, gnome-keyring, KWallet, KeePassXC: jeder, der den Secret Service
spricht), also öffnet sich das Adressbuch von selbst. Ohne Schlüsselbund bekommt es ein eigenes
Passwort (mindestens 12 Zeichen), nach dem gefragt wird, wenn Kontakte aufgeht. Schlüssel oder
Passwort weg heißt Adressbuch weg: Der Export ist die Sicherung. slynxcal zeigt die Geburtstage und
Jahrestage.

## slynxdisk: ein Abbild auf einen USB-Stick

Eine ISO oder .img auf einen USB-Stick oder eine SD-Karte, Byte für Byte (Linux-ISOs booten davon),
danach zurückgelesen und verglichen. In millerSX: Rechtsklick auf das Abbild → **Auf USB-Stick
schreiben …**. Angeboten werden nur Sticks und SD-Karten, nie eine Platte mit dem System; das
root-Passwort wird gefragt.

## slynxview: Bilder

Öffnet ein Bild, an das Fenster angepasst, nie größer, als es ist: JPEG, PNG, WebP, SVG, und mit
ffmpeg auch AVIF, HEIC, TIFF und GIF (sein erstes Bild).

- Auch PDFs: ihre Seiten als Bilder, gezeichnet von pdftoppm (aus poppler) in einem eigenen Prozess,
  also läuft nichts aus einem PDF; hineingezoomt wird eine Seite neu und schärfer gezeichnet.
- ← und → (Space, Backspace) oder die ‹ › an den Seiten gehen zum nächsten und zum vorigen im
  selben Ordner (bei einem PDF erst seine Seiten).
- Das Mausrad oder + und − zoomen um die Maus herum, 1 zeigt es so groß, wie es ist, 0 passt es wieder an; zieh,
  um ein großes herumzuschieben.
- F Vollbild, R und L drehen es, ein Rechtsklick hat Öffnen mit, In millerSX zeigen und den Rest.

`slynxview picture` oder `slynxview folder` öffnet dort.

## slynxshot: Bilder vom Bildschirm

Die Ausschnitt-Taste (Super+Umschalt+S, auf vielen Laptops Fn+F6) und die Print-Taste machen sofort ein Bild: einen
Bereich, ein Fenster oder den ganzen Bildschirm, wie eingestellt in [slynxsys → Programme → slynxshot](page:desktop/programs/slynxshot). Für einen Bereich
steht der Bildschirm still: Zieh einen Rahmen, klick ein Fenster für nur dieses, Eingabe für alles, Esc für
nichts.

Dann ein kleines Fenster mit dem Bild und seinen Werkzeugen, um es zu bearbeiten, bevor es irgendwohin geht:

- **Zuschneiden**: den Teil ziehen, der bleiben soll.
- **Stift**: darauf zeichnen. **Marker**: ein durchsichtiger Rahmen über das, worauf es ankommt.
- **Weichzeichnen**: ein Rahmen, der unlesbar macht. **Rahmen**: ein gefüllter, der sicherste Weg,
  persönliche Daten zu verbergen (Verschwommenes lässt sich manchmal zurückraten).
- Sechs Farben und **Rückgängig** (Strg+Z).

Dann Speichern (in deinen Bilder-Ordner), Kopieren, oder Öffnen mit einem anderen Programm. In
slynxsys lässt sich das Fenster weglassen: Dann wird sofort gespeichert, kopiert oder beides.

Es speichert PNG, JPG oder WebP: die Liste neben dem Namen (ein Name auf .jpg oder .webp sagt es auch),
und das zuletzt benutzte bleibt. Die Qualität von JPG stellst du in slynxsys ein (90 ab Werk); WebP ist
verlustfrei. In die Zwischenablage kommt immer PNG. Für ein einzelnes Fenster: der Bereich und ein Klick
darauf, oder Aktives Fenster mit einer Verzögerung (Zeit, das gewünschte Fenster nach vorne zu holen).

## slynxtraffic: wer wohin spricht

Jede ausgehende Verbindung, nach Programm: welches Programm sich verbunden hat, mit welchem Namen und welcher Adresse. root
sieht die aller; alle anderen sehen ihre eigenen und die des Systems.

- **Live**: die neuesten Verbindungen zuerst.
- **Nach Programm**: jedes Programm, wie oft, zu wie vielen Orten; wähl eins, um zu sehen, wohin.
- **Nie**: Orte, die niemand auf diesem Rechner erreichen darf. **Nie** bei einer Verbindung fügt sie hinzu; ein Name
  wie `*.example.com` deckt alles darunter ab. **Wieder erlauben** nimmt ihn wieder heraus.

Es braucht den laufenden Wächter von slynx (Starten, mit dem Root-Passwort; Stopp beendet ihn). Der
Wächter schreibt nur mit und lässt alles durch, außer deiner Nie-Liste. Beim Hochfahren ist er aus, bis du
ihn einschaltest: [slynxsys → Sicherheit → Verkehr](page:security/traffic), dort läuft slynxtraffic auch im Reiter.

## slynxclip: was du kopiert hast, bleibt

Arbeitet im Hintergrund, ohne Fenster. Kopier etwas und schließ das Programm, aus dem du kopiert
hast: Auf anderen Desktops ist es weg, hier behält slynxclip es, Texte, Bilder und Dateien gleichermaßen.
Passwörter bleiben nie: Was ein Passwortmanager als Passwort markiert, geht mit seinem Programm.

Wenn du willst, merkt es sich die zuletzt kopierten Texte, nur im Speicher: Schalte das ein in
[slynxsys → slynxbar → Elemente → Zwischenablage](page:desktop/programs/slynxbar/Widgets). slynxcontrol zeigt sie dann,
ein Klick kopiert einen wieder. „Auch nach einem Neustart behalten“ (anfangs aus) schreibt sie zusätzlich nach
`~/.local/state/slynx/clip-history`, nur für dich lesbar; ausgeschaltet verschwindet die Datei sofort.

## slynxkbd: eine Tastatur auf dem Bildschirm

Für einen Touchscreen oder eine kaputte Taste. Aus, bis du sie in
[slynxsys → Programme → slynxkbd](page:desktop/programs/slynxkbd) einschaltest, dort auch ihre Größe.
Dann zeigen und verstecken sie die Tastatur-Taste von slynxbar (unter Widgets hinzufügen), ein
Wischen nach oben vom Touch-Griff oder ihre eigene ⌄-Taste.

Sie sitzt am unteren Rand des Hauptmonitors, über einer Leiste dort, in den Farben des Themes, und
Fenster machen ihr Platz. Sie nimmt nie den Fokus: Eine Taste geht an das Fenster, in dem du tippst,
wie von der echten Tastatur, in deinem Layout (us, Griechisch, dein eigenes), und die Tasten zeigen,
was sie tippen. Umschalt, Strg, Alt, AltGr und ◆ (Super) bleiben gedrückt: einmal tippen für die
nächste Taste, zweimal zum Festhalten, noch einmal zum Loslassen. Eine gehaltene Taste wiederholt sich.

Nicht dabei: Wortvorschläge, Wischen von Wörtern und der Sperrbildschirm (er behält Tastatur und Maus
für sich).

## slynx-keyring: die Geheimnisse deiner Programme

Arbeitet im Hintergrund, ohne Fenster: Dort bewahren Chromium, Signal und andere Programme ihre
Passwörter und Schlüssel auf (der Secret Service). Es startet beim Anmelden. Sobald die Anmeldung es
öffnen darf (**Let the login open it** in slynxsys, einmal mit dem root-Passwort), fragt es nie; bis
dahin fragt ein kleines Fenster einmal pro Anmeldung nach seinem Passwort.

Was es aufbewahrt, und dein Passwortspeicher: [slynxsys → Sicherheit → Passwörter & Schlüsselbund](page:security/keyring).

## slynxvault: deine Passwörter

Deine eigenen Zugänge (Websites, Server, Mail) in einer Datei, die nur dein Master-Passwort öffnet:
Argon2id und AES-256-GCM, auch die Namen verschlüsselt, ohne das Passwort verrät die Datei also
nichts, nicht einmal, welche Konten es gibt. Er ist eine Seite von slynxsys: [Programme →
slynxvault](page:desktop/programs/slynxvault) (slynxvault im Menü öffnet ihn dort). Beim ersten Mal
legt er den Tresor an: ein Master-Passwort mit mindestens 12 Zeichen, zweimal getippt (Erzeugen
schlägt eins vor; schreib es auf: niemand kann es zurückholen, auch slynx nicht).

Offen zeigt er alle Passwörter in einer Liste, gefunden, während du tippst. Die Symbole jeder Zeile:
zeigen (ein Fenster bei der Zeile; das Passwort hinter Punkten, bis du Verbergen ausschaltest), das
Passwort kopieren (nach 45 Sekunden wieder aus der Zwischenablage), den Benutzer kopieren,
bearbeiten, löschen. Neu … legt einen an, mit einem starken Passwort bereit. Importieren … holt
Passwörter herein, direkt auf der Seite: aus pass (~/.password-store; GnuPG fragt einmal nach
seiner Passphrase, der Speicher bleibt, wie er ist), aus dem Schlüsselbund (eine Kopie; die
Programme behalten ihre, und ihre binären Schlüssel bleiben draußen), aus Chromium, aus einem
CSV-Export (Chromium, Firefox, Bitwarden) oder aus einem slynxvault-Export; du hakst an, was hinein
soll, was schon im Tresor ist, ist nicht angehakt. In den Einstellungen (zugeklappt): wann er sich
sperrt (wie er kommt nach 5 Minuten ohne Benutzung; er sperrt sich auch, wenn du die Seite
verlässt), wie lange ein kopiertes Passwort bleibt, Exportieren … (alle Passwörter in eine Datei
unter ihrem eigenen Passwort: Importieren liest sie wieder ein, hier oder auf einem anderen Rechner)
und Master-Passwort ändern …. Die eigenen Geheimnisse der Programme (Chromiums Schlüssel, WLAN)
bleiben im Schlüsselbund; der Tresor gehört dir.

## slynxlock: der gesperrte Bildschirm

Bildschirm sperren im Menü. Dein Passwort öffnet ihn wieder. Der Tastatur-Knopf am Ende der Zeile
öffnet unten eine Bildschirmtastatur, für ein Gerät ohne Tasten zur Hand (ein Tablet, ein
umgeklapptes Convertible): Ihre Tasten schreiben direkt in die Zeile, im benutzten Layout, und nichts
außerhalb des gesperrten Bildschirms sieht sie. Unter der Zeile steht das benutzte
Tastaturlayout: Sein Menü ist das aus slynxsys → Eingabe, deine zuerst, ein Layout mit Varianten
öffnet sie daneben. Eins, das du dort wählst, gilt nur für das Passwort: Entsperrt ist dein Layout wieder wie vorher,
deine Einstellungen bleiben unberührt. Ist fortune installiert, steht ein
Spruch unter der Zeile. In [slynxsys → Programme → slynxlock](page:desktop/programs/slynxlock) wählst du seine
Sammlungen, nur Sprüche mit bestimmten Wörtern („Twain, Wilde“), stattdessen die MOTD (/etc/motd) oder nichts.

## slynxsaver: der Bildschirmschoner

Wenn der Rechner unbenutzt bleibt (Bildschirmschoner nach, in [slynxsys → System → Energie](page:system/power);
anfangs aus), zeigt er, was du in [slynxsys → Programme → slynxsaver](page:desktop/programs/slynxsaver)
gewählt hast:

- Die slynx-Uhr: Stunden und Minuten auf zwei Karten, die jede Minute umklappen, in den Farben des
  Themas. Hintergrund (der des Themas oder der Desktop), Karten (die Fläche oder eine der drei
  Farben des Themas) und Ziffern (Automatisch: was sich am besten abhebt) wählst du selbst.
- Das slynx-Logo auf Schwarz, die Farben des Themas fließen hindurch, es wandert langsam.
- Bilder aus einem Ordner deiner Wahl, gemischt, eines blendet ins nächste über.
- Glückskekse, jede Minute ein neuer, so wie slynxlock sie eingestellt hat.
- Ein eigener Befehl: er bekommt das Fenster in XSCREENSAVER_WINDOW, wie die Hacks von XScreenSaver.

Eine Taste oder die Maus beendet ihn, und sie geht sonst nirgendwohin. Kommt die Sperre, während er
läuft, läuft er über dem gesperrten Bildschirm weiter bis zu einer Taste oder der Maus, dann ist die
Passwortzeile da. Jetzt testen auf der Seite zeigt ihn sofort.

## slynxnote: Benachrichtigungen

Zeigt, was Programme melden, oben rechts, das Neueste oben, mit ihren Knöpfen; eine kritische
Meldung (der Akku, ein Fehler) bleibt, bis du sie anklickst. Du startest es nicht: Das macht die Sitzung.

- Ein Klick auf eine Meldung öffnet, worum es geht; ihr × (oben rechts) oder ein Rechtsklick
  schließt sie, ohne etwas zu öffnen.
- Die letzten 50 werden aufbewahrt, slynxcontrol zeigt die neuesten.
- Es führt auch den Infobereich: die Symbole, die Programme dort ablegen, auch die alte Art (Wine,
  Proton), gezeigt in slynxcontrol.
- Wechselst du die Tastaturbelegung, sagt eine kurze Meldung, welche jetzt gilt.
