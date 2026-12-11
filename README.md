# StarPhone Mission Board

Die Mission Boards von Starfield als App für die Starfield-Mod [StarPhone Pro Max](https://www.nexusmods.com/starfield/mods/18959).

> Stand 0.0.2: **Prototyp zum Prüfen im Spiel.** Die App zeigt die Missions-Quests, die das Plugin findet, als einfache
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
- Stufen werden noch nicht gelesen (`TESQuest::IsStageDone` hat in CommonLibSF für diese Spielversion keine Adresse).

## Seiten

- **Übersicht**: Zahlen, dann *Angeboten* und *Angenommen*, jede Mission mit geratener Art, Editor-ID, Questtyp, Flags.
  *Neu einlesen*, *Alle laufenden Quests ins Log*.
- **Mission**: alle gelesenen Werte, *Annehmen (Test)* und *Ziele vom Handy ins Log*.

## Einstellungen: `Data\SFSE\Plugins\StarPhoneMissionBoard.ini`

Wird beim ersten Start geschrieben.

| Schlüssel | Standard | |
|---|---|---|
| `accept` | `cqf {quest} "MissionQuestScript.MissionAccepted" 1` | Konsolenzeile zum Annehmen, `{quest}` = Editor-ID |
| `words` | `missionboard, mb_` | Teile von Editor-IDs, die Missionen kennzeichnen |
| `skip` | `destinationfinder, getallplanets, mb_parent` | Hilfs-Quests, keine Missionen |
| `running_flag` | `0x0001` | Flag in QUEST_DATA für „läuft“ |

Alles steht in `Documents\My Games\Starfield\SFSE\Logs\StarPhoneMissionBoard.log`.

## Bauen

GitHub Actions (`.github/workflows/build.yml`) baut mit xmake und MSVC auf Windows. Lokal: `xmake build StarPhoneMissionBoard`.
