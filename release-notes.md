StarPhone Mission Board 0.2.9 (Prototyp): das Mission Board auf dem StarPhone Pro Max, selbst gezeichnet nach Entwurf v2.

- Fracht-, Passagier- und Schmuggelmissionen haben einen Abholort ("Pick Up Location" über "Target Location"): der nächste passende Ort, derselbe Planet, dann dasselbe System, sonst das nächste System nach den Sternpositionen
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
