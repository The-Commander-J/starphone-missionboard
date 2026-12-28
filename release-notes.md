StarPhone Mission Board 0.4.0 (Prototyp): das Mission Board auf dem StarPhone Pro Max, mit Fraktionen nach Michaels Entwurf (Layout.psd).

- Maussteuerung wie im StarPhone: Der Zeiger wählt Kacheln, Fraktionen und Missionen, ein Klick öffnet sie; Filter, Annehmen, Optionen und die Hinweise am unteren Rand lassen sich anklicken
- Die Hinweise am unteren Rand heißen wie beim StarPhone (Rücktaste statt Zurück), auch auf der Startseite

Davor 0.3.12:
- Fraktionsmissionen wieder mit Namen und Texten: die Mitgliedschaft steht erst fest, wenn die Questliste des Handys da ist; Namen und Texte werden danach für die nun sichtbaren Missionen nachgeholt (0.3.11 zeigte [PrimaryRef] und keinen Text)

Davor 0.3.11:
- Mitglied nur, wenn die Beitrittsquest abgeschlossen ist (begonnen und nicht mehr unter den aktiven Quests des Handys); die Fraktionsabfrage des Spiels wechselt je nach Ort (Freestar bei laufendem "Deputized")

Davor 0.3.10:
- Kein Ruckeln mehr beim Blättern: ein Tastendruck zeichnet nur neu, statt Missionen, Schiff und Texte jedes Mal neu einzulesen (das Zeichnen selbst dauert etwa 5 ms)

Davor 0.3.9:
- Mitglied einer Fraktion nur, wenn das Spiel es sagt und ihre Questreihe begonnen hat (UC01, FC01, RI01, CF01; INI: questline_xx). Das Spiel nimmt den Spieler auch aus anderen Gründen in Fraktionen auf (Ryujin ohne Questreihe)

Davor 0.3.8:
- Diagnose im Log: Texte der Creation-Missionen Zeile für Zeile ("game texts") und die Fraktionen des Spielers aus seinem Grunddatensatz ("player base factions")

Davor 0.3.7:
- Texte und Detailzeilen auch für Missionen aus Bethesdas Creations (z. B. die Elite-Kopfgelder der Trackers Alliance aus SFBGS003.esm); bisher nur aus Starfield.esm. Im Log unter "game texts" steht, was gefunden wurde

Davor 0.3.6:
- Absturz beim Öffnen behoben (seit 0.3.3: die Fraktion aus der Absenderzeile wurde unter einer Sperre gelesen, die dieselbe Sperre noch einmal verlangte)

Davor 0.3.5:
- Keine Kachel "Alle" mehr in der Fraktionsreihe: ungefiltert ist der Start, eine Fraktion filtert, dieselbe noch einmal hebt den Filter auf
- Fraktionskacheln in Originalgröße (kleiner nur, wenn alle sechs zugleich da wären)
- Ausgefilterte Fraktionen halb durchsichtig und entsättigt
- Leere Missionskacheln grau
- Constellation-Kachel nach Michaels Bild: weißes Logo auf Nachtblau
- "1 nur am Abholort"

Davor 0.3.4:
- Constellation als eigene Fraktion: alle Vermessungsmissionen (MB_SurveyPlanet, MB_SurveyTrait), mit dem Logo aus dem Entwurf und eigenem Thema in Nachtblau und Gold; für alle offen
- Bei sieben Fraktionen werden die Kacheln der Reihe etwas kleiner, damit sie passen

Davor 0.3.3:
- Die Weltkugel-Kachel zeigt alle Missionen aller Fraktionen (vorher nur die ohne Fraktion, was wie die ungefilterte Übersicht aussah)
- Fraktion auch aus der Absenderzeile des Missionstextes: "Tracker's Alliance Contract" kommt zur Trackers Alliance, "United Colonies SysDef" zu UC
- Elite-Kopfgelder der Trackers Alliance werden wieder erkannt (das Kürzel im Namen griff nicht)
- Mitgliedschaft nur über die Hauptfraktionen (z. B. UCVanguardFaction, RyujinIndustriesFaction), nicht mehr über jede Fraktion mit ähnlichem Namen; Trackers-Alliance-Aufträge sind für alle offen
- INI: die Schlüssel heißen jetzt missions_xx, sender_xx und members_xx; alte faction_/member_-Einträge werden ignoriert

- Bei gewählter Fraktion zeigt die ALLE-Kachel immer das Fraktionslogo, nicht nur unter dem Cursor
- Mitgliedsprüfung liest die Fraktionen aus Starfield.esm (0.3.1 fand im Speicher keine und zeigte deshalb alles); im Log stehen die Zeilen "factions:" und "membership:"

- Elite-Kopfgelder der Trackers Alliance (Annahme-Stufe 100) gelten nach dem Annehmen als angenommen; vorher meldete die App „Nicht angenommen“
- Fraktionsreihe über den Kacheln: Allgemein, UC (mit SysDef und Vanguard), Freestar, Ryujin, Trackers Alliance, Crimson Fleet; nur Fraktionen mit Missionen, links ausgerichtet
- Enter auf eine Fraktion filtert, Enter auf die gewählte hebt den Filter auf; die anderen werden halb durchsichtig
- Farbwelten aus dem Entwurf für Kacheln, Kopf, Listen und Detailfeld; ungefiltert in Amber; Trackers Alliance in eigenem Blau
- Fraktionsmissionen nur für Mitglieder (die Fraktionen des Spielers; abschaltbar in der INI: require_membership=0)
- Uhrzeit unter dem Datum (UTC aus den Spielstunden)
- Animation beim Öffnen und Überblenden bei Filter- und Seitenwechsel
- "Neu einlesen" und "Optionen" stehen nicht mehr unter den Kacheln: Optionen über die Einstellungen des Handys, neu eingelesen wird beim Öffnen

- "Your Cargo Space" vom Schiff (Ladung und CarryWeight), bei jeder Frachtmission gleich; vorher nur richtig bei Missionen, die ein Terminal schon gezeigt hatte
- Scanlines im Hintergrund wie auf dem StarPhone (jede vierte Bildschirmzeile, unter der Statusleiste versetzt)
- "Pick Up Location" auch, wenn man schon am Abholort ist (dann dieser Ort)
- "Your Passenger Space": die Gesamtzahl kommt vom Schiff (SpaceshipPassengerSlots), nicht mehr aus einem Wert, den nur das Terminal setzt
- Texte ohne Hinweis auf das Spiel; Orte werden jetzt aus der Formtabelle gelesen (0.2.5 fand keine)
- Detailzeilen überlappen nicht mehr: die Spalte für die Bezeichnung richtet sich nach der längsten (z. B. "Your Passenger Space")
- Status, Form-ID und Editor-ID sind ausgeblendet; einschalten unter Options > Show test info
- Englisch als Standard; Deutsch im neuen Optionsmenü (Übersicht > Options, oder Einstellungen > App-Einstellungen), wird gespeichert
- Detailzeilen wie auf dem Board des Spiels (Target, Target Planet, Passengers ...), Beschreibung nutzt den ganzen Platz, lange Titel werden kleiner statt abgeschnitten
- Originaltext des Boards je Mission (Mission Summary aus Starfield.esm, Text aus Starfield - Localization.ba2, Englisch oder Deutsch); wo er fehlt, ein Kurztext
- Namen, Ziel, Planet, System und Belohnung aus dem Spiel (über sqv)
- Tastenleiste unten wie die des StarPhones
- Fracht-, Passagier- und Schmuggelmissionen nur dort, wo das Spiel sie verlädt; im Schiff zählt, wo es gelandet oder angedockt ist
- Annehmen wie das Terminal (MissionAccepted), setstage 10 als Rückfall

Installation: ZIP in den Starfield-Ordner entpacken oder mit MO2 / Vortex installieren.
