# StarPhone Mission Board

Die Mission Boards von Starfield als App für die Starfield-Mod [StarPhone Pro Max](https://www.nexusmods.com/starfield/mods/18959).

> Stand 0.0.9: **Prototyp zum Prüfen im Spiel.** Die App zeigt die Missions-Quests, die das Plugin findet, als einfache
> Liste, damit man sie mit dem echten Board vergleichen kann. Eine eigene Oberfläche kommt erst, wenn das stimmt.

## Wie das Spiel Missionen anbietet (aus den Vanilla-Skripten)

- Jede Mission ist ein eigenes Quest mit `MissionQuestScript` (oder einer Ableitung, z. B. `MissionBountyQuestScript`).
- `MissionParentScript` (`MB_Parent`) startet Missionen über Story-Manager-Keywords (`MissionType.missionTypeKeyword`).
- `ReadyStage = 5`: ab dieser Stufe steht die Mission auf dem Board. Ab Stufe 10 ist sie angenommen.
- Das Terminal ruft `MB_Parent.UpdateMissions()` und dann `Game.ShowMissionBoardMenu(Keyword, FraktionsID)`.
- Annehmen: das Menü schickt `OnMissionAccepted` ans Quest, das ruft `MissionAccepted(true)`.
- Belohnung: `RewardAmountGlobalActual` (GlobalVariable am Quest).

## Was der Prototyp liest

- Alle Quests aus der Formular-Tabelle des Spiels (wie Fleet Link): Editor-ID, Name, Questtyp, Flags.
- Kandidaten: Editor-ID enthält ein Wort aus `[scan] words` (Standard `missionboard`, `mb_`), dazu laufende Quests
  desselben Questtyps.
- Die Quests des Spielers vom Handy (`Fetch "quests"`): Ein laufender Kandidat dort gilt als angenommen, sonst als angeboten.
- Stufe und Laufstatus aus dem Quest selbst: aktuelle Stufe = uint16 bei `0x328`, läuft = Bit 0 des Bytes bei `0x32A`
  (gefunden mit den Rohdaten von 0.0.2; `QUEST_DATA` von CommonLibSF bei `0x108` ist in dieser Spielversion ein Zeiger,
  `TESQuest::IsStageDone` hat keine Adresse).
- **Auf dem Board**: läuft, steht auf `ready_stage` (5) und ist befüllt (Zeiger bei `0x330` gesetzt). Im Test liefen etwa
  60 Missions-Quests auf Stufe 5, aber nur die 13 befüllten ließen sich annehmen. **Angenommen**: im Questlog oder ab
  `accept_stage` (10).
- **Annehmen**: `cqf <Form-ID> "MissionQuestScript.MissionAccepted" 1` wie das Terminal (setzt die eigene AcceptStage des
  Quests, bei DLC-Kopfgeldern 100). Bewegt sich die Stufe nicht, folgt `setstage <Form-ID> 10`. Test 0.0.6: 7 von 8 angenommen,
  der eine Fehlschlag war ein DLC-Kopfgeld nur per setstage.

## Abholen

Im Spiel kommen Fracht und Passagiere beim Annehmen am Terminal sofort an Bord, einen Abholort gibt es nicht. Damit es
logisch bleibt, bietet die App Missionen aus `[scan] pickup` (Fracht, Passagiere, Schmuggel) nur an, wenn du an einem
Abholort bist: Dein Ort oder einer seiner übergeordneten Orte hat das passende Quell-Schlüsselwort des Spiels (z. B. `Mission_CargoSource`)
(New Atlantis hat sie, The Den nicht; im Schiff zählt der Ort nicht). Sonst nennt die Übersicht nur ihre Zahl.

## Seiten (gezeichnet, Entwurf v2)

Die App zeichnet ihre Seiten selbst auf das Display (Canvas-Seite, `src/core/board.cpp`, Schrift über stb_truetype).

- **Übersicht**: oben Ort | System und Datum, darunter sechs Kacheln mit Anzahl: *Alle*, *Kampf*, *Transport*
  (Koffer), *Erkundung*, *Verdeckt*, *Angenommen*. „+n“ = nur am Abholort. Darunter *Neu einlesen* und
  *Rohdaten ins Log*, unten ob der Ort ein Abholort ist. Pfeiltasten wählen, Enter öffnet, Zurück verlässt die App.
- **Kategorie**: Filter-Reiter nach Art (←→), links die Missionen (↑↓; nur am Abholort grau und unten), rechts die
  Details. Enter wählt *Annehmen*, ein zweites Enter nimmt an, Zurück bricht ab bzw. geht zur Übersicht.

Test der Zeichnung ohne Spiel: `xmake build BoardTest && xmake run BoardTest <Ordner> [Schriftdatei]` schreibt PNGs.

## Einstellungen: `Data\SFSE\Plugins\StarPhoneMissionBoard.ini`

Wird beim ersten Start geschrieben.

| Schlüssel | Standard | |
|---|---|---|
| `accept` | `cqf {quest} "MissionQuestScript.MissionAccepted" 1` | Konsolenzeile zum Annehmen, `{quest}` = Form-ID (hex) |
| `words` | `missionboard, mb_` | Teile von Editor-IDs, die Missionen kennzeichnen |
| `skip` | `destinationfinder, getallplanets, mb_parent` | Hilfs-Quests, keine Missionen |
| `accept_setstage` | `setstage {quest} {stage}` | zweiter Weg zum Annehmen (Test B) |
| `stage_offset` / `running_offset` | `0x328` / `0x32A` | Stelle der Stufe / des Laufbits im Quest |
| `pickup` | `cargo:Mission_CargoSource, passenger:Mission_PassengerSource, smuggle:Mission_SmuggleSource` | Wort im Missionsnamen : Orts-Schlüsselwort des Abholorts |
| `filled_offset` | `0x330` | Zeiger, gesetzt wenn die Mission befüllt ist (0 = nicht prüfen) |
| `ready_stage` / `accept_stage` | `5` / `10` | Stufen aus `MissionQuestScript` |

Alles steht in `Documents\My Games\Starfield\SFSE\Logs\StarPhoneMissionBoard.log`.

## Bauen

GitHub Actions (`.github/workflows/build.yml`) baut mit xmake und MSVC auf Windows. Lokal: `xmake build StarPhoneMissionBoard`.
