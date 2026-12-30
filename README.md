# Klangbild Kompass

Die eigene **Sammlung von Amp-Profilen (NAM) sehen, durchhören und formen**. Klangbild Kompass liest einen ganzen
Ordner mit `.nam`-Dateien ein, misst jedes Profil durch, zeigt es als Kurve und als Punkt auf einer Klangkarte und
mischt zwei davon. Audio Unit für Logic Pro (außerdem VST3 und Standalone), gebaut mit [JUCE](https://juce.com).

![Klangbild Kompass](docs/screenshot.png)

## Funktionen

| Bereich | Was passiert |
|---|---|
| **Bibliothek** | Ordner wählen (Unterordner inklusive) oder hineinziehen. Suchen, sortieren, auch nach **ähnlich wie A** oder **Partner**: Dann stehen oben die Profile, die das andere Fach beim Mischen am besten ergänzen (ausgewogen, mehr Klarheit, mehr Druck). Klick lädt in das gewählte Fach, mit *Vorige/Nächste* durchhören |
| **A2-Profile** | Die neuere Bauart von NAM braucht nur rund ein Drittel der Rechenleistung. Solche Profile tragen ein goldenes *A2*, *A2-Profile zuerst* sortiert sie nach vorn. In Klangbild Duo lassen sie sich mit *A2 sparen* noch sparsamer rechnen |
| **Sterne und Notizen** | Klick auf den Stern links in der Zeile: ein bis fünf Sterne und eine kurze Notiz, zum Beispiel „gut für den Refrain“. *Sterne* filtert (ab drei, nur fünf, mit Notiz), *Beste zuerst* sortiert, die Suche findet auch Notizen. Sie stehen genauso in Duo, Lupe und im Kanalzug. Die Dateien selbst bleiben unverändert, auch wenn du Ordner umbenennst, bleibt die Wertung erhalten. Frühere Favoriten haben fünf Sterne |
| **Blindtest** | Zwei bis vier Profile treten nur als Nummern an, gleich laut und in zufälliger Reihenfolge: selbst gewählt (Rechtsklick in der Liste), deine besten, ähnliche wie A oder zufällig. Anhören, Sterne vergeben, dann *Auflösen*. Die Sterne gelten danach auf Wunsch für die Sammlung. HÖRPROBE spielt dabei deine letzten Takte in Schleife. Beim Schließen ist alles wie vorher, oder du behältst den Gewinner. |
| **Fach A / B** | Das goldene Fach ist gewählt, Anklicken wechselt. Beide werden automatisch zeitlich und in der Polarität ausgerichtet |
| **Kurve** | Klang von A (rot), B (grün) und dem Ergebnis (hell). Durchgezogen: lautes Spiel, gepunktet: leises Spiel |
| **Zerre** | Wie stark jedes Profil bei welchem Anschlag zerrt und wie laut es dabei wird. Der goldene Streifen zeigt, wo dein eigener Anschlag liegt |
| **Karte** | Jedes Profil als Punkt: links dunkel, rechts hell, unten Clean, oben High-Gain. Kreis: ohne Box, Quadrat: mit Box. Anklicken lädt |
| **Gain** | Aus mehreren Profilen desselben Amps wird ein echter Gain-Regler. *Reihe finden* sucht die passenden Aufnahmen im selben Ordner, *Stufe dazu* nimmt das Profil aus dem Fach auf (2 bis 6 Stufen). *Reihe sichern* schreibt eine `.kbgain`-Datei für Klangbild Duo und den Kanalzug |
| **EQ vor / hinter Amp** | Je vier Punkte sowie Low und High Cut. Vor dem Amp formt der EQ die Zerre, dahinter den Klang |
| **Hörprobe** | Spielt deine letzten Takte in Schleife (bis dahin eine Testgitarre), damit du beim Vergleichen die Hände frei hast |
| **Aufräumen** | Findet Profile, die doppelt sind oder praktisch gleich klingen, und zeigt sie in Gruppen. Einer je Gruppe bleibt, die übrigen blendest du aus: Sie verschwinden aus allen Klangbild-Listen, **die Dateien bleiben liegen** und alte Projekte klingen wie bisher. *Ausgeblendete* holt sie zurück. Rechtsklick legt eine einzelne Datei nach Rückfrage in den Papierkorb |
| **Schalter** | EQ an/aus, Pegel *Gleich/Original*, Phase B |

- **Gleich laut** heißt hier: gleich laut bei deinem Anschlag. Beim Laden zählt, wie laut du zuletzt gespielt hast.
- Beim Wechsel läuft das alte Profil weiter, bis das neue eingespielt ist: keine Lücke, kein Knacken.
![Gain-Reihe](docs/gain.png)

![Sterne und Notiz](docs/sterne.png)

![Blindtest](docs/blindtest.png)

- Zwischen zwei Gain-Stufen wird nicht bloß übergeblendet: Das sanftere Profil bekommt zunehmend mehr Eingangspegel, das schärfere
  weniger, sodass beide unterwegs gleich stark zerren. „Großer Sprung“ heißt: Die zwei Aufnahmen klingen recht verschieden.
- Eine `.kbgain`-Datei enthält die Profile selbst. Gib sie nur weiter, wenn du das mit den Profilen auch darfst.
- Gemessen wird im Hintergrund, etwa eine Sekunde je Profil und nur einmal. Die Ergebnisse bleiben auf dem Mac gespeichert.
- „Mit Box“ und die Zerrstufen (Clean, Angezerrt, Crunch, Lead, High-Gain) sind aus der Messung geschätzt.
- Das Projekt merkt sich die Pfade der Profile, nicht die Dateien selbst. Profile sind nicht enthalten.

### Signalweg in Logic
Gitarrenspur → Klangbild Kalibrator → **Klangbild Kompass** → Klangbild Atlas oder Box → Klangbild Raum

Kompass ersetzt NAM oder Klangbild Duo. Bei Profilen *mit Box* entfällt Atlas beziehungsweise Box.

## Installation in Logic Pro

Am einfachsten über den [Klangbild Installer](https://github.com/Guitoli1/KlangbildInstaller). Einzeln:

Tab **Actions** → letzter grüner Lauf → **Artifacts** → `Klangbild-Kompass-macOS`, dann:

1. `Klangbild-Kompass-AU.zip` entpacken → `Klangbild Kompass.component`
2. Finder → ⇧⌘G → `~/Library/Audio/Plug-Ins/Components` → Datei hineinkopieren
3. Einmal im Terminal:
   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"Klangbild Kompass.component"
   ```
4. Logic starten: **Audio Units → Klangbild → KB Kompass**

## Lizenzen

*NeuralAmpModelerCore* und *AudioDSPTools* von Steven Atkinson (MIT), *Eigen* (MPL 2.0), *nlohmann/json* (MIT, Lizenz im Dateikopf) – Lizenztexte in `ThirdParty/`.
Schriften *Oswald* (OFL 1.1) und *Yellowtail* (Apache 2.0) – Lizenztexte in `Resources/`.
JUCE: AGPLv3 bzw. kommerziell – für den privaten Gebrauch unproblematisch.
