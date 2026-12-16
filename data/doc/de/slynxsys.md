# slynxsys

Ein Fenster für den ganzen Rechner: jede Einstellung, die slynx hat, an einem Ort, einmal eingestellt. Die Seitenleiste
hat die Bereiche, ein Bereich mit mehreren Seiten zeigt sie als Tabs oder als zweite Spalte. Die Suche
oben findet eine Seite nach ihrem Namen, ihrem Bereich, ihren Tabs und Wörtern, die dazugehören (dpi, port, ssh …). Seiten, die speichern, haben unten Übernehmen und Zurücksetzen;
was nur root ändern darf, fragt nach dem Root-Passwort, wenn du es tust, nie vorher.
Ein farbiger Name ist hier ein Link: Ein Klick öffnet diese Seite.

## Aussehen: wie alles aussieht

- [Themen](page:desktop/appearance/Themes): deine gespeicherten Themen, und ein eigenes machen.
- [Bearbeiten](page:desktop/appearance/Edit): ein Thema, aus einer Farbe errechnet (ihre Harmonie), oder jede
  Farbe nach deinem Geschmack; der Desktop, die Fenster, die Symbole, weiche Schatten und einblendende
  Fenster (beides aus, bis du es einschaltest).
- [Schriften](page:desktop/appearance/Fonts): die Schriften für alles, auch für GTK- und Qt-Programme.
- [Bildschirm](page:desktop/appearance/Screen): die Bildschirme und ihre Größen, der Weg zu den
  Einstellungen von slynxbar, Fenster, die an einer Bildschirmhälfte einrasten, wenn man sie am Rand
  loslässt (aus, bis du es einschaltest), und Spiele im Vollbild, die direkt auf den Bildschirm
  zeichnen (von Anfang an an).
- [Arbeitsflächen](page:desktop/appearance/Workspaces): wie viele, und eine Kachel-Vorlage für jede,
  die eine will: ihre Form, wo die Linien sind, ein Programm für jeden Bereich. „Alt+Tab: Fenster
  aller Arbeitsflächen“ (aus, solange du es nicht einschaltest) zeigt in Alt+Tab auch die Fenster der anderen;
  „Scrollen auf dem Desktop wechselt die Arbeitsfläche“ (ebenfalls aus) lässt das Mausrad auf dem freien
  Desktop zur vorigen oder nächsten gehen (eine volle Kachel-Vorlage lässt keinen freien Desktop: dort die
  Zahlen der Leiste und Strg+Alt+1 … 8).
- [Touch](page:desktop/appearance/Touch): der Touch-Modus (größere Zeilen und Knöpfe für Finger), das
  lange Drücken und der Griff in einer unteren Ecke.
- [Sprache & Region](page:desktop/appearance/Language): die Region (wie Datum, Zahlen, Papier,
  Einheiten, Geld, Telefonnummern und Adressen aussehen, in jedem Programm der Sitzung) und die
  Sprache von slynx: die der Region, wenn slynx sie hat, sonst Englisch, oder eine, die du wählst
  (Griechenland und Englisch gehen zusammen; das Datum dann in einer von beiden). Mehr Sprachen…
  holt die lustigen von GitHub, Importieren… nimmt eine .po oder .mo; beide geprüft, dann deine.

Änderungen zeigen sich sofort in jedem slynx-Programm.

## Programme: die eigenen Programme von slynx

- [Standards](page:desktop/programs/defaults): welches Programm was öffnet (Text, das Web, Mail, Ordner,
  Bilder, Videos, Musik, PDF), und das Terminal, das jedes slynx-Programm öffnet (die Tasten, das Menü,
  Terminal hier); nicht gewählt: slynxterm.
- [slynxnav](page:desktop/slynxnav): das Menü, wie es aussehen wird. Hak Programme an oder zieh sie hinein, sortiere es
  durch Ziehen, Rechtsklick für Kategorien (Symbol… gibt einer ein eigenes Symbol aus slynx' Satz); ein Stern markiert Programme, die seit deinem letzten Blick installiert wurden.
- [slynxcontrol](page:desktop/slynxcontrol): die Programme, die an die Super-Taste angeheftet sind, in deiner Reihenfolge.
- [slynxterm](page:desktop/terminal): Aussehen: Schrift, Farben, Cursor und Titel des Terminals. Funktionen: ein
  eigener Startbefehl statt deiner Shell (bash -l, tmux, ssh …; ein Programm, das slynx verlangt, startet weiterhin;
  schlägt er fehl, bleibt das Fenster offen und sagt warum), die Taste, mit der es aufgeht (geändert unter System →
  Tasten), Vorschläge beim Tippen (bash: der Rest eines Befehls, leise hinter dem Cursor, aus dem in diesem Fenster
  Getippten, deinem bash-Verlauf, dann der Liste von slynx; → übernimmt ihn, er wird nie ausgeführt), Scrollback, die
  Maus und die Glocke.
- [millerSX](page:desktop/programs/millersx): der Dateimanager: versteckte Dateien, die Spalten, die
  Galerie, seine Helfer und der Vorschaubild-Cache.
- [slynxedit](page:desktop/programs/slynxedit): die Tab-Taste, Leerzeichen, lange Zeilen umbrechen.
- [slynxshot](page:desktop/programs/slynxshot): was die Ausschnitt- und die Print-Taste aufnehmen, und wohin es geht.
- [slynxclip](page:desktop/programs/slynxbar/Widgets): Was du kopiert hast, bleibt, wenn sein Programm schließt; ein
  Verlauf kopierter Texte, wenn du einen willst.
- [slynxvault](page:desktop/programs/slynxvault): deine Passwörter. Hier legt man den Tresor an
  (sein Master-Passwort); dann die Liste, Importieren … (pass, der Schlüsselbund, Chromium, eine CSV),
  Exportieren …, und wann er sich sperrt.

## System: der Rechner

- [Eingabe](page:system/input): Tastaturbelegungen und wie man sie wechselt, deine eigenen Belegungen, die Maus
  und das Touchpad.
- [Tasten](page:system/keys): die Tasten für alles, nach deinem Willen; eine Taste, die schon belegt
  ist, fragt zuerst.
- [Ton](page:system/sound): wo Ton abgespielt und aufgenommen wird, wie laut, jedes Programm, das abspielt oder
  aufnimmt, und wie jede Soundkarte genutzt wird.
- [Netzwerk](page:system/network): WLAN, deine gespeicherten Verbindungen (auch VPNs) und die Geräte; und
  [Bluetooth](page:system/network/Bluetooth): Geräte, Koppeln, Sperren, Sichtbarkeit.
- [Energie](page:system/power): der Akku, die Helligkeit des Bildschirms, und was passiert, wenn du den
  Computer in Ruhe lässt, den Deckel schließt oder die Einschalttaste drückst. Ein Desktop (ohne Akku)
  bekommt eine Reihe Zeiten unter „Wenn niemand ihn benutzt“ und keine Akku-Warnungen; ohne Deckel nichts
  zum Schließen. Der Akku einer kabellosen Maus oder Tastatur zählt nicht als der des Computers.
- [Bildratenbegrenzung](page:system/framecap): slynxcap, das kleine Xorg-Modul, das die Begrenzung unter
  Aussehen → Bildschirm braucht (weniger Bilder, ein kühlerer Grafikchip). Xorg lädt nur ein Modul, das gegen
  es selbst gebaut wurde (21.1, 26 und XLibre jeweils ihr eigenes), deshalb bringt slynx den Quelltext mit: die
  Seite sagt, ob es für das laufende Xorg da ist, wie man es baut (make, make install), und schaltet es ein.
  Höchst experimentell: Bauen und Benutzen auf eigene Gefahr.
- [Hardware](page:system/hardware): Prozessor, Speicher, Grafik (und wer ihren Speicher belegt), Platten.
- [Sensoren](page:system/sensors): jede Temperatur und jeder Lüfter, mit den eigenen Grenzwerten des Chips.
- [Monitor](page:system/monitor): die letzte Minute von CPU, Speicher, Netzwerk, die höchste Temperatur und jede
  Grafikkarte, die sagt, wie beschäftigt sie ist (AMD, NVIDIA), und
  jeder laufende Prozess (der fleißigste zuerst): ■ bittet einen aufzuhören, ⊘ stoppt ihn sofort. Die Anzeigen in slynxcontrol
  öffnen ihn.
- [Autostart](page:system/startup): was [beim Anmelden](page:system/autostart) startet, welche Programme
  [bei Bedarf](page:system/startup/On demand) geweckt werden dürfen, und die [Dienste beim Booten](page:system/services) des Systems.

## Werkzeuge: was du hier laufen lässt

[Werkzeuge](page:tools): lokale Seiten, Server und die KI-Helfer, die du auf diesem Rechner laufen lässt: starten, stoppen,
ihre Logs. **Neues Werkzeug…** legt eins an, **Bearbeiten** ändert eins: seine Befehle, Ordner und
Adresse, seine Kategorie (ein Tab) und bis zu fünf eigene Aktionen; **Testen** führt einen Befehl
aus, bevor du speicherst. Sie sind Dateien in ~/.config/slynx/tools.

## KI: die Modelle und ihre Helfer

- [Standards](page:ai/defaults): welches Modell, welchen Bildserver, welche Stimme, welche Spracherkennung
  und welche Websuche AIcoveSX nimmt, wenn eine Persona nichts sagt (Automatisch: der laufende, sonst
  der erste; auch der eines anderen Rechners), und wann stoppt, was niemand nutzt: das Modell und
  jeder Helfer. Ein beschäftigter Helfer (ein Bild, das lange dauert) zählt als genutzt.
- [Chat](page:ai/chat): die Sprachmodelle auf diesem Rechner: sie starten, ihre Einstellungen, löschen,
  was du nicht brauchst; Modelle suchen lädt neue von Hugging Face herunter.
- [Rechner](page:ai/machines): deine anderen Computer (jeder Host in ~/.ssh/config), deren Modelle
  und Helfer slynx über ssh nutzen darf.
- [Bilder](page:ai/pictures), [Stimme](page:ai/voice), [Listen](page:ai/listen),
  [Suchen](page:ai/search): die Bildserver, die Stimme, Sprache zu Text (whisper) und die Websuche,
  die die KIs nutzen. Stimme lädt auch Fish Audio S2 Pro herunter (5,9 GB, nur für den privaten
  Gebrauch) und startet es mit llama-server: von selbst gefunden, sobald es da ist (llama-server und
  Modelle-Ordner wie bei Chat, außer du stellst andere ein). Sie stoppt nach einer Minute ohne
  Nutzung (5, 10, oder wie in Standards), und für eine kleine GPU kann das Chat-Modell stoppen, während
  sie spricht (sie wechseln sich ab). Listen findet den whisper-server von whisper.cpp und seine
  Modelle von selbst (oder dort, wo du sie einstellst) und zeigt ein Whisper pro Modell: ▶ startet es,
  eines nach dem anderen. Du sprichst: jede Sprache (es hört, welche) oder immer eine; ein Modell nur
  für Englisch (.en) hört immer Englisch. Bilder findet den sd-server von stable-diffusion.cpp und die
  Bildmodelle (Z-Image, Qwen-Image, FLUX.2, jedes mit seinem VAE und Text-Encoder) im Ordner für
  Bildmodelle und in den images-Ordnern angesteckter Laufwerke und zeigt jedes mit ▶, eines nach dem
  anderen. Wer eines startet, stoppt, was sonst von seiner Art hier läuft. Jeder Server und jedes
  Modell hat seinen Ordner-Knopf: er öffnet, wo seine Modelldatei liegt (bei einem eigenen Werkzeug
  dessen Ordner), in deinem Programm für Ordner. Suchen findet ein eigenes
  SearXNG (seinen Ordner, seine Python-Umgebung, seine settings.yml) und startet es; json muss in
  seiner settings.yml eingeschaltet sein, und die Seite sagt es, wenn nicht.

## Sicherheit: was diesen Rechner erreichen kann

- [Offene Ports](page:security/ports): was hier lauscht, und wer es erreichen kann.
- [SSH](page:security/ssh): deine Schlüssel, und wer sich hier anmelden darf. **Neu anlegen…**
  macht einen Schlüssel mit allem, was ssh-keygen anbietet (Typ, Größe, Passphrase, Format, die
  Optionen eines Sicherheitsschlüssels); **Passphrase ändern…** ändert die Passphrase des gewählten
  Schlüssels. Passphrasen landen nie auf einer Befehlszeile. **Der Agent**: ssh-agent mit deiner
  Sitzung starten (anfangs aus), und Schlüssel aufnehmen, sobald ssh sie zum ersten Mal nutzt.
- [Browser](page:security/browsers): jede Erweiterung in deinen Browsern (Chromium, Chrome, Brave, Vivaldi,
  Firefox, LibreWolf, Waterfox, Thunderbird): wer sie dort hingesetzt hat, was sie darf, sie für immer sperren
  (Chromium, Chrome, Brave, Firefox: wo die anderen ihre Richtlinien lesen, ist nicht dokumentiert).
- [Firewall](page:security/firewall): was aus dem Netzwerk hereinkommen darf.
- [Verkehr](page:security/traffic): wer sich wohin verbindet (slynxtraffic), und ob der Wächter beim
  Hochfahren startet (aus, bis du ihn einschaltest).
- [Updates](page:security/updates): auf Slackware, was slackpkg (und slackpkg+) aktualisieren würde: neue
  Pakete zuerst, dann die gesperrten (⤓ lädt eines in Downloads, geprüft mit slackpkgs Prüfsummen;
  „Download all blacklisted“ alle), Sicherheitskorrekturen (⚠), deine SlackBuilds, deren Version oder Build
  vom aktiven Repository von sbopkg oder vom Baum von sbotools abweicht, je nachdem, was installiert ist (die
  Zeile oben sagt welches und wann es abgeglichen wurde; › aktualisiert eines in einem Terminal mit sbopkg -i
  oder sboupgrade), der Rest. Refresh holt slackpkgs Liste; das Abgleichen der SlackBuilds bleibt deins
  (sbopkg -r, sbocheck). Ohne die Liste von slackpkg erscheinen die SlackBuilds trotzdem. Edit öffnet mirrors, blacklist und greylist (slackpkg+) von slackpkg,
  slackpkgplus.conf, sbopkg.conf und seine blacklist, sbotools.conf: nur die Dateien, die es gibt.
  Anderswo das eigene Update-Programm des Systems.
- [Passwörter & Schlüsselbund](page:security/keyring): der Schlüsselbund, in dem Programme ihre eigenen Geheimnisse aufbewahren, und jedes gespeicherte Passwort, des Schlüsselbunds und der Programme (Name · Where, sortierbar): Ausschalten… oder
  Löschen… (ab der nächsten Anmeldung; es fragt vorher und sagt, wer die Geheimnisse der Programme dann aufbewahrt).
  Saved passwords…: die eigenen der Programme (Chromium, Chrome, Brave, Vivaldi, Opera, Edge; Firefox, LibreWolf,
  Waterfox, Thunderbird; der Schlüsselbund) in einem Fenster, nur lesend: sortieren, suchen, zeigen, kopieren,
  Export… in Dokumente.

## Server: was dieser Rechner anbietet und erreicht

- [Web](page:server/web): deine wwwdev-Seiten, Apache oder nginx: starten, stoppen, ihre Seiten und Dateien.
- [WireGuard](page:server/wireguard): Tunnel zu deinen anderen Rechnern.
- [Entfernte Rechner](page:server/remote): die Rechner, mit denen du arbeitest, ob sie antworten, ein Terminal
  zu jedem.

## Dokumentation: diese Seiten

Wie slynx funktioniert, jede Taste, jedes Programm, diese Seite, die Themen, und jedes Symbol, das slynx mitbringt.
**Über slynx**: welches slynx das ist (Version, Build, wann und auf welchem System gebaut), mit
**Kopieren** für einen Fehlerbericht; `slynxsys --version` sagt dasselbe. Die Version steht auch unten in der Seitenleiste.
