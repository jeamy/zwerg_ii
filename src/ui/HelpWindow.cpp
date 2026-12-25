#include "HelpWindow.h"
#include "../AppConfig.h"
#include <QLocale>
#include <QLabel>
#include <QScrollArea>

HelpWindow::HelpWindow(QWidget *parent) : QWidget(parent, Qt::Window) {
    setWindowTitle(tr("zwergII - Help / Hilfe"));
    resize(800, 600);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);

    QHBoxLayout *topLayout = new QHBoxLayout();
    m_languageCombo = new QComboBox();
    m_languageCombo->addItem("English", "en");
    m_languageCombo->addItem("Deutsch", "de");
    topLayout->addWidget(new QLabel(tr("Language / Sprache:")));
    topLayout->addWidget(m_languageCombo);
    topLayout->addStretch();
    
    mainLayout->addLayout(topLayout);

    m_browser = new QTextBrowser();
    m_browser->setOpenExternalLinks(true);
    mainLayout->addWidget(m_browser);

    // Start in the language the app runs in
    const QString appLanguage =
        AppConfig::instance()
            ->getValue("ui", "language", QLocale::system().name().left(2))
            .toString();
    m_languageCombo->setCurrentIndex(
        qMax(0, m_languageCombo->findData(appLanguage)));

    connect(m_languageCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &HelpWindow::updateContent);

    updateContent();
}

void HelpWindow::onLanguageChanged(int index) {
    updateContent();
}

void HelpWindow::updateContent() {
    QString lang = m_languageCombo->currentData().toString();
    QString html;

    if (lang == "de") {
        html = R"(
            <style>
                h1 { color: #e8eaed; border-bottom: 1px solid #333; padding-bottom: 5px; }
                h3 { color: #aed83c; margin-top: 20px; }
                b { color: #eee; }
                ul { margin-left: 20px; }
                li { margin-bottom: 8px; }
                .note { color: #aaa; font-style: italic; font-size: 0.9em; }
            </style>
            <h1>zwergII - Anleitung</h1>

            <h3>Aufbau</h3>
            <ul>
                <li><b>Oben:</b> Verbindungsstatus, rechts die Knöpfe zum Ein- und Ausblenden von Motorsteuerung, Parametern und Tracking.</li>
                <li><b>Links:</b> Seitenleiste und die gewählte Seite. Die meisten Einträge erscheinen erst nach dem Verbinden.</li>
                <li><b>Rechts:</b> Motorsteuerung, Fokus und Kameraparameter. Auf der Astro-Seite wird die Spalte bei Fenstern unter 1600 px ausgeblendet.</li>
            </ul>

            <h3>1. Verbinden (SUCHE)</h3>
            <ul>
                <li><b>Netzwerk absuchen:</b> findet die DWARF II im Subnetz; alternativ die IP eintragen (im WLAN der DWARF meist 192.168.88.1) und <b>Verbinden</b>.</li>
                <li><b>Nur eine Steuerung:</b> Die DWARF II bedient eine Verbindung. Vorher die DWARFLAB-App schließen; verbindet sich eine andere App oder zweite Instanz, wird die bestehende Verbindung getrennt.</li>
                <li><b>Nur ansehen:</b> Im Client-Modus werden keine Steuerbefehle gesendet.</li>
                <li><b>Schließen und Trennen:</b> zwergII stoppt dabei Motoren und laufende Vorgänge. Läuft ein Stacking oder Panorama, wird gefragt: Weiterlaufen, Stopp oder Abbrechen. Bei Absturz, Strg+C oder WLAN-Ausfall kann nicht gestoppt werden.</li>
            </ul>

            <h3>2. Kamera (KAMERA)</h3>
            <ul>
                <li><b>TELE / WIDE</b> wählt die Kamera. Ein <b>Doppelklick auf das kleine Bild</b> tauscht die beiden Ansichten; das kleine Bild lässt sich verschieben.</li>
                <li><b>Aufnahmen:</b> Foto, Video (nur Tele), Serie und Zeitraffer. Sie werden auf der SD-Karte gespeichert.</li>
                <li><b>Belichtung:</b> Auto oder Manuell (Verschlusszeit). Gain wird immer manuell eingestellt.</li>
                <li><b>IR-Filter:</b> Haken gesetzt = Pass, sonst IR-Cut (nur Tele; Richtung noch nicht am Gerät bestätigt).</li>
                <li><b>Bild und Weißabgleich:</b> Helligkeit, Kontrast, Sättigung, Schärfe, Farbton, Farbtemperatur. Werte und Bereiche kommen vom Gerät; gesendet wird beim Loslassen des Reglers.</li>
                <li><b>Tracking:</b> <i>Rahmen ziehen</i> und im Bild ein Ziel markieren, dazu Wächter-, UFO- und MOT-Modus. Noch nicht als funktionsfähig bestätigt.</li>
            </ul>

            <h3>3. Motor und Fokus</h3>
            <ul>
                <li><b>Pfeile oder Joystick</b> gedrückt halten, um zu schwenken; <b>Tempo</b> in fünf Stufen.</li>
                <li><b>Doppelklick ins große Weitwinkelbild:</b> schwenkt in Richtung des Punkts. Mit <b>Kopplung</b> richtet die DWARF die Tele-Kamera auf den Punkt aus.</li>
                <li><b>Fokus:</b> AUTO, Einzelschritte (Fern − / Nah +), Dauerfokus (Fern/Nah halten) und ASTRO-AF.</li>
            </ul>

            <h3>4. Astro (ASTRO)</h3>
            <p>Kalibrierung und GOTO brauchen Sterne und funktionieren nicht in Innenräumen.</p>
            <ul>
                <li><b>Sternkarte:</b> Mausrad zoomt, Ziehen verschiebt, ein Klick wählt ein Objekt, ein <b>Doppelklick startet GOTO</b>. Suche und „Heute Nacht sichtbar“ stehen rechts neben der Karte.</li>
                <li><b>GOTO und Kalibrierung</b> (Plate-Solving) lassen sich mit <b>Stopp</b> abbrechen.</li>
                <li><b>Sonne/Mond folgen</b> für das Sonnensystem. <b>Niemals ohne Sonnenfilter auf die Sonne richten.</b></li>
                <li><b>Stacking:</b> Bilderzahl, Belichtung und Gain wählen; Darkframes nur für Tele. Flat- und Bias-Bilder werden nicht angeboten.</li>
                <li><b>Einstellungen:</b> Beobachtungsort, Kartendarstellung, EQ-Ausrichtung und LX200-Server (Port 4030) für SkySafari oder Stellarium.</li>
            </ul>

            <h3>5. Panorama (PANO)</h3>
            <ul>
                <li>Zeilen und Spalten wählen; das Raster wird im Weitwinkelbild angezeigt.</li>
                <li><b>Panorama starten</b> und <b>Stopp</b>. Eine bereits laufende Aufnahme wird erkannt, sobald die DWARF den Fortschritt meldet.</li>
            </ul>

            <h3>6. Galerie (GALERIE)</h3>
            <ul>
                <li>Fotos, Videos, Serien, Astro und Panoramen von der SD-Karte.</li>
                <li>Ein Klick öffnet die Vorschau mit <b>Herunterladen</b> und <b>Löschen</b>. Der Zielordner wird unter SETUP gewählt. Bei Astro-Aufnahmen holt <b>Rohbilder herunterladen</b> die FITS-Einzelbilder (oft mehrere GB); ein abgebrochener Download wird beim nächsten Start fortgesetzt.</li>
            </ul>

            <h3>7. Einstellungen (SETUP)</h3>
            <ul>
                <li>Sprache (Neustart nötig) und Download-Ordner.</li>
                <li>Akku, Firmware, SD-Karte; Gerätename, Passwort und Firmware-Upload.</li>
                <li>Uhrzeit, Zeitzone, MTP, CPU-Modus, RGB-Ring, Betriebsanzeige, Ausschalten und Neustart.</li>
            </ul>
        )";
    } else {
        html = R"(
            <style>
                h1 { color: #e8eaed; border-bottom: 1px solid #333; padding-bottom: 5px; }
                h3 { color: #aed83c; margin-top: 20px; }
                b { color: #eee; }
                ul { margin-left: 20px; }
                li { margin-bottom: 8px; }
                .note { color: #aaa; font-style: italic; font-size: 0.9em; }
            </style>
            <h1>zwergII - Instructions</h1>

            <h3>Layout</h3>
            <ul>
                <li><b>Top bar:</b> connection status; on the right the buttons that show or hide motor control, parameters and tracking.</li>
                <li><b>Left:</b> navigation rail and the selected page. Most entries appear after connecting.</li>
                <li><b>Right:</b> motor control, focus and camera parameters. On the Astro page this column is hidden in windows narrower than 1600 px.</li>
            </ul>

            <h3>1. Connecting (SCAN)</h3>
            <ul>
                <li><b>Scan Network</b> finds the DWARF II in the subnet; or enter the IP (usually 192.168.88.1 on the DWARF Wi-Fi) and <b>Connect</b>.</li>
                <li><b>One controller only:</b> the DWARF II serves a single connection. Close the DWARFLAB app first; another app or a second instance connecting drops the existing one.</li>
                <li><b>View only:</b> Client Mode sends no control commands.</li>
                <li><b>Closing and disconnecting:</b> zwergII stops the motors and running jobs. With stacking or a panorama running it asks: Carry on, Stop or Cancel. It cannot stop anything after a crash, Ctrl+C or a Wi-Fi loss.</li>
            </ul>

            <h3>2. Camera (CAM)</h3>
            <ul>
                <li><b>TELE / WIDE</b> selects the camera. <b>Double-click the small picture</b> to swap the two views; the small picture can be dragged.</li>
                <li><b>Capture:</b> photo, video (tele only), burst and timelapse, saved on the SD card.</li>
                <li><b>Exposure:</b> auto or manual (shutter time). Gain is always manual.</li>
                <li><b>IR filter:</b> ticked = Pass, otherwise IR-Cut (tele only; direction not yet confirmed on the device).</li>
                <li><b>Image and white balance:</b> brightness, contrast, saturation, sharpness, hue, color temperature. Values and ranges come from the device; a slider sends when released.</li>
                <li><b>Tracking:</b> <i>Select Box</i> and mark a target in the picture, plus sentry, UFO and MOT modes. Not yet confirmed to work.</li>
            </ul>

            <h3>3. Motor and focus</h3>
            <ul>
                <li>Hold the <b>arrows or joystick</b> to move; <b>Speed</b> has five steps.</li>
                <li><b>Double-click in the large wide picture</b> to move towards that point. With <b>Dual Link</b> the DWARF aims the tele camera at it.</li>
                <li><b>Focus:</b> AUTO, single steps (Far - / Near +), continuous focus (Hold Far/Near) and ASTRO AF.</li>
            </ul>

            <h3>4. Astro (ASTRO)</h3>
            <p>Calibration and GOTO need stars and do not work indoors.</p>
            <ul>
                <li><b>Star map:</b> wheel zooms, dragging moves, a click selects an object, a <b>double-click starts GOTO</b>. Search and Visible Tonight are beside the map.</li>
                <li><b>GOTO and calibration</b> (plate solving) can be ended with <b>Stop</b>.</li>
                <li><b>Track Sun/Moon</b> for the solar system. <b>Never point at the Sun without a solar filter.</b></li>
                <li><b>Stacking:</b> choose frames, exposure and gain; dark frames for tele only. Flat and bias frames are not offered.</li>
                <li><b>Settings:</b> observer location, map display, EQ alignment and the LX200 server (port 4030) for SkySafari or Stellarium.</li>
            </ul>

            <h3>5. Panorama (PANO)</h3>
            <ul>
                <li>Choose rows and columns; the grid is shown on the wide picture.</li>
                <li><b>Start Panorama</b> and <b>Stop</b>. A run already in progress is picked up as soon as the DWARF reports progress.</li>
            </ul>

            <h3>6. Gallery (GAL)</h3>
            <ul>
                <li>Photos, videos, bursts, astro and panoramas from the SD card.</li>
                <li>A click opens the preview with <b>Download</b> and <b>Delete</b>. Choose the target folder under SET. For astro sessions <b>Download raw frames</b> fetches the single FITS frames (often several GB); an interrupted download continues when started again.</li>
            </ul>

            <h3>7. Settings (SET)</h3>
            <ul>
                <li>Language (restart required) and download folder.</li>
                <li>Battery, firmware, SD card; device name, password and firmware upload.</li>
                <li>Time, time zone, MTP, CPU mode, RGB ring, power indicator, shutdown and reboot.</li>
            </ul>
        )";
    }

    m_browser->setHtml(html);
}
