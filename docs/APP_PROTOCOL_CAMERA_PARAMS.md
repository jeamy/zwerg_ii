# Kameraparameter: DWARFLAB-App 3.5.1 (Mitschnitt 25.12.2026)

Quelle: PCAPdroid-Mitschnitt der App gegen eine DWARF II (nicht im Repo, enthält das WLAN-Passwort).
Die Parameterdefinitionen liefert das Gerät selbst:
`POST :8082/shootingMode/getParamAndSetting` mit `{"modeId": 1}` (Normal) bzw. `2` (DSO),
siehe `params_mode1_normal.json` und `params_mode2_dso.json`.

## Setzen (WebSocket, Modul 15)

| Cmd | Zweck | Daten (Feldnummer: Inhalt) |
|---|---|---|
| 16700 | Belichtung | 1: paramId, 2: Modus (1 = manuell), 3: Wert aus `exp.values` |
| 16701 | Gain | 1: paramId, 2: Modus (1), 3: Wert |
| 16702 | Weißabgleich | 1: paramId, 2: Modus (1), 3: Kelvin |
| 16703 | Ganzzahl-Parameter | 1: paramId, 2: Wert (bei 0 weggelassen) |

Rückmeldung: Notify 15264 `{1: paramId, 2: Modus, 3: Wert}`, Weißabgleich über 15270.

## paramId

Tele im Normalmodus: `0x101000000000000 + n`. Weitwinkel: zusätzlich `+ 0x100000000000` (2^44).
DSO-Modus: `0x2010…` (Tele), `0x2011…` (Weitwinkel).

| n | Parameter | Bereich (roher Wert, keine Skalierung) |
|---|---|---|
| 1 | Belichtung | siehe JSON |
| 2 | Gain | siehe JSON, nur manuell |
| 3 | Weißabgleich | Kelvin |
| 4 | brightness | -100..100 |
| 5 | contrast | -100..100 |
| 6 | saturation | -100..100 |
| 7 | hue | -180..180 |
| 8 | sharpness | 0..100 |
| 13 | filterType (IR) | 0, 1 |

## Weitere Beobachtungen

- Die App nutzt für Parameter keine Befehle der Module 1/2.
- Kamerawahl: Modul 1 Cmd 10050 `{1:1}` (Tele aktiv) und Modul 2 Cmd 12036 `{1:1}` (Weitwinkel aktiv).
- Foto: 10002 (Tele), 12022 (Weitwinkel).

## Umsetzung und Gerätetest (25.12.2026)

zwergII liest den Aufnahmemodus per Modul 14 Cmd 16405 (Antwort Feld 1), lädt dazu
`getParamAndSetting` und setzt über Modul 15.

- Am Gerät geprüft (Tele und Weitwinkel): Helligkeit, Kontrast, Belichtung Wert und Auto/Manuell,
  Gain, Farbtemperatur. Tele: Weißabgleich Auto/Manuell. Auto wird durch Weglassen von Feld 2 gesetzt.
- Offen: Beim Weitwinkel meldet das Gerät für den Weißabgleich nach „manuell“ `currentMode` 0 und
  nach „auto“ 1 (umgekehrt zum Tele).
- Nur eine Verbindung steuert: Ist die App verbunden, schließt das Gerät die zweite mit
  `DEVICE_OCCUPIED`.
