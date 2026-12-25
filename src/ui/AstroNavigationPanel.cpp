#include "UiBehaviour.h"
#include "AstroNavigationPanel.h"
#include "../AppConfig.h"
#include "StarMapWidget.h"
#include "ImageSettingsWidget.h"
#include "CameraSettingsPanel.h"
#include "../net/DwarfWebSocketClient.h"
#include "../net/DwarfCameraController.h"
#include "../net/DwarfAstroController.h"
#include "../net/Lx200Server.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QSplitter>
#include <QScrollArea>
#include <QMessageBox>
#include <QDir>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QFile>
#include <QDebug>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStyle>
#include <QRegularExpression>

#include <cmath>

AstroNavigationPanel::AstroNavigationPanel(QWidget *parent)
    : QWidget(parent)
    , m_tabWidget(new QTabWidget(this))
    , m_starMapTab(nullptr)
    , m_starMapTabLayout(nullptr)
    , m_starMapContent(nullptr)
    , m_starMap(nullptr)
    , m_wsClient(nullptr)
    , m_cameraController(nullptr)
    , m_astroController(nullptr)
    , m_isStacking(false)
    , m_currentFrame(0)
    , m_totalFrames(0)
    , m_rejectedFrames(0)
    , m_stackingTimer(new QTimer(this))
    , m_lx200Server(new Lx200Server(this))
    , m_catalogLoaded(false)
    , m_calibrationTimeoutTimer(new QTimer(this))
{
    m_calibrationTimeoutTimer->setSingleShot(true);
    connect(m_calibrationTimeoutTimer, &QTimer::timeout, this, [this]() {
        qWarning() << "Calibration timed out (no response from device)";
        m_calibrateButton->setEnabled(true);
        m_calibrateButton->setText(tr("Calibrate"));
        if (m_cancelCalibrationButton)
            m_cancelCalibrationButton->setEnabled(false);
        m_calibrationStatusLabel->setText(tr("Timed out"));
        Ui::setState(m_calibrationStatusLabel, "warn");
    });

    setupUI();
    connectSignals();
    loadCatalog();
}

AstroNavigationPanel::~AstroNavigationPanel() = default;

void AstroNavigationPanel::setupUI() {
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(5, 5, 5, 5);
    
    setupStarMapTab();
    setupStackingTab();
    setupSettingsTab();
    
    mainLayout->addWidget(m_tabWidget);
}

void AstroNavigationPanel::setupStarMapTab() {
    m_starMapTab = new QWidget();
    m_starMapTabLayout = new QVBoxLayout(m_starMapTab);

    m_starMapContent = new QWidget(m_starMapTab);
    auto *contentLayout = new QVBoxLayout(m_starMapContent);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(8);
    
    // Star map widget
    m_starMap = new StarMapWidget(m_starMapContent);
    m_starMap->setMinimumSize(400, 400);

    auto *topRowLayout = new QHBoxLayout();

    // Search input (integrated)
    auto *searchGroup = new QGroupBox(tr("Object Search"), m_starMapContent);
    auto *searchLayout = new QVBoxLayout(searchGroup);

    m_searchEdit = new QLineEdit(searchGroup);
    m_searchEdit->setPlaceholderText(tr("Search for stars, galaxies, nebulae..."));
    m_searchEdit->setClearButtonEnabled(true);

    m_searchStatusLabel = new QLabel(searchGroup);

    m_searchResults = new QListWidget(searchGroup);
    m_searchResults->setMaximumHeight(200);

    searchLayout->addWidget(m_searchEdit);
    searchLayout->addWidget(m_searchStatusLabel);
    searchLayout->addWidget(m_searchResults);

    // Visible objects tonight (integrated)
    auto *visibleGroup = new QGroupBox(tr("Visible Tonight"), m_starMapContent);
    auto *visibleLayout = new QVBoxLayout(visibleGroup);

    m_visibleObjectsList = new QListWidget(visibleGroup);

    auto *radecRow = new QWidget(visibleGroup);
    auto *radecRowLayout = new QGridLayout(radecRow);
    radecRowLayout->setContentsMargins(0, 0, 0, 0);
    radecRowLayout->setHorizontalSpacing(8);
    radecRowLayout->setVerticalSpacing(6);

    m_raInput = new QLineEdit(radecRow);
    m_raInput->setPlaceholderText(tr("RA (hh:mm:ss or deg)"));
    m_raInput->setClearButtonEnabled(true);

    m_decInput = new QLineEdit(radecRow);
    m_decInput->setPlaceholderText(tr("Dec (dd:mm:ss or deg)"));
    m_decInput->setClearButtonEnabled(true);

    m_radecGotoButton = new QPushButton(tr("GOTO"), radecRow);

    radecRowLayout->addWidget(m_raInput, 0, 0);
    radecRowLayout->addWidget(m_decInput, 0, 1);
    radecRowLayout->addWidget(m_radecGotoButton, 0, 2);
    radecRowLayout->setColumnStretch(0, 1);
    radecRowLayout->setColumnStretch(1, 1);

    auto *refreshButton = new QPushButton(tr("Refresh List"), visibleGroup);
    connect(refreshButton, &QPushButton::clicked, this,
            &AstroNavigationPanel::updateVisibleObjectsList);

    visibleLayout->addWidget(m_visibleObjectsList);
    visibleLayout->addWidget(refreshButton);
    visibleLayout->addWidget(radecRow);

    auto *rightPanel = new QWidget(m_starMapContent);
    rightPanel->setObjectName("astroStarMapSidePanel");
    rightPanel->setFixedWidth(320);
    auto *rightPanelLayout = new QVBoxLayout(rightPanel);
    rightPanelLayout->setContentsMargins(0, 0, 0, 0);
    rightPanelLayout->setSpacing(8);
    rightPanelLayout->addWidget(searchGroup);
    rightPanelLayout->addWidget(visibleGroup, 1);

    topRowLayout->addWidget(m_starMap, 1);
    // The column scrolls, so it does not dictate the window height
    auto *rightScroll = new QScrollArea(m_starMapContent);
    rightScroll->setWidgetResizable(true);
    rightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rightScroll->setFrameShape(QFrame::NoFrame);
    rightScroll->setFixedWidth(332);
    rightScroll->setWidget(rightPanel);
    topRowLayout->addWidget(rightScroll);
    
    // Info panel below map
    auto *infoGroup = new QGroupBox(tr("Selected Object"), m_starMapContent);
    auto *infoLayout = new QGridLayout(infoGroup);
    
    m_selectedObjectLabel = new QLabel(tr("No object selected"), infoGroup);
    m_selectedObjectLabel->setObjectName("selectedObjectLabel");
    
    m_objectInfoLabel = new QLabel(infoGroup);
    m_objectInfoLabel->setWordWrap(true);
    
    m_gotoButton = new QPushButton(tr("GOTO"), infoGroup);
    m_gotoButton->setEnabled(false);
    Ui::setVariant(m_gotoButton, "primary");
    
    m_stopGotoButton = new QPushButton(tr("Stop"), infoGroup);
    m_stopGotoButton->setEnabled(false);
    Ui::setVariant(m_stopGotoButton, "danger");
    
    infoLayout->addWidget(m_selectedObjectLabel, 0, 0, 1, 2);
    infoLayout->addWidget(m_objectInfoLabel, 1, 0, 1, 2);

    auto *gotoRow = new QWidget(infoGroup);
    auto *gotoRowLayout = new QHBoxLayout(gotoRow);
    gotoRowLayout->setContentsMargins(0, 0, 0, 0);
    gotoRowLayout->setSpacing(12);
    gotoRowLayout->addStretch(1);
    m_gotoButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_stopGotoButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    gotoRowLayout->addWidget(m_gotoButton);
    gotoRowLayout->addWidget(m_stopGotoButton);
    gotoRowLayout->addStretch(1);

    infoLayout->addWidget(gotoRow, 2, 0, 1, 2);
    
    // Calibration controls
    auto *calibrationGroup = new QGroupBox(tr("Calibration"), m_starMapContent);
    auto *calibrationLayout = new QHBoxLayout(calibrationGroup);
    
    m_calibrateButton = new QPushButton(tr("Calibrate"), calibrationGroup);
    m_calibrateButton->setToolTip(tr("Manually start plate solving calibration.\n"
                                      "This is automatically done during GOTO,\n"
                                      "but can be triggered separately if needed."));
    
    m_cancelCalibrationButton = new QPushButton(tr("Stop"), calibrationGroup);
    m_cancelCalibrationButton->setEnabled(false);

    m_calibrationStatusLabel = new QLabel(tr("Not calibrated"), calibrationGroup);
    Ui::setState(m_calibrationStatusLabel, "muted");
    
    calibrationLayout->addWidget(m_calibrateButton);
    calibrationLayout->addWidget(m_cancelCalibrationButton);
    calibrationLayout->addWidget(m_calibrationStatusLabel, 1);

    // Special Tracking controls (Sun/Moon)
    auto *specialTrackingGroup = new QGroupBox(tr("Solar System Tracking"), m_starMapContent);
    auto *specialTrackingLayout = new QHBoxLayout(specialTrackingGroup);

    m_trackSunButton = new QPushButton(tr("Track Sun"), specialTrackingGroup);
    Ui::setVariant(m_trackSunButton, "warning");
    
    m_trackMoonButton = new QPushButton(tr("Track Moon"), specialTrackingGroup);
    Ui::setVariant(m_trackMoonButton, "");

    m_stopSpecialTrackingButton = new QPushButton(tr("Stop Tracking"), specialTrackingGroup);
    m_stopSpecialTrackingButton->setEnabled(false);
    Ui::setVariant(m_stopSpecialTrackingButton, "danger");

    specialTrackingLayout->addWidget(m_trackSunButton);
    specialTrackingLayout->addWidget(m_trackMoonButton);
    specialTrackingLayout->addWidget(m_stopSpecialTrackingButton);
    
    connect(m_calibrateButton, &QPushButton::clicked, this, &AstroNavigationPanel::onCalibrateClicked);
    connect(m_cancelCalibrationButton, &QPushButton::clicked, this, &AstroNavigationPanel::onCancelCalibrationClicked);

    // Connect special tracking buttons
    connect(m_trackSunButton, &QPushButton::clicked, this, &AstroNavigationPanel::onTrackSunClicked);
    connect(m_trackMoonButton, &QPushButton::clicked, this, &AstroNavigationPanel::onTrackMoonClicked);
    connect(m_stopSpecialTrackingButton, &QPushButton::clicked, this, &AstroNavigationPanel::onStopSpecialTrackingClicked);

    // Place Selected Object + Calibration + Special Tracking under Visible Tonight in the right column
    rightPanelLayout->addWidget(infoGroup);
    rightPanelLayout->addWidget(calibrationGroup);
    rightPanelLayout->addWidget(specialTrackingGroup);

    contentLayout->addLayout(topRowLayout, 1);

    m_starMapTabLayout->addWidget(m_starMapContent, 1);
    
    m_tabWidget->addTab(m_starMapTab, tr("Star Map"));
}

StarMapWidget *AstroNavigationPanel::starMapWidget() const {
    return m_starMap;
}

QWidget *AstroNavigationPanel::starMapTabWidget() const {
    return m_starMapTab;
}

QVBoxLayout *AstroNavigationPanel::starMapTabLayout() const {
    return m_starMapTabLayout;
}

QWidget *AstroNavigationPanel::starMapContentWidget() const {
    return m_starMapContent;
}

QTabWidget *AstroNavigationPanel::tabWidget() const {
    return m_tabWidget;
}

void AstroNavigationPanel::setCurrentTabIndex(int index) {
    if (m_tabWidget)
        m_tabWidget->setCurrentIndex(index);
}

int AstroNavigationPanel::currentTabIndex() const {
    return m_tabWidget ? m_tabWidget->currentIndex() : -1;
}

void AstroNavigationPanel::setupSearchTab() {
    auto *tab = new QWidget();
    auto *layout = new QVBoxLayout(tab);
    
    // Search input
    auto *searchGroup = new QGroupBox(tr("Object Search"), tab);
    auto *searchLayout = new QVBoxLayout(searchGroup);
    
    m_searchEdit = new QLineEdit(searchGroup);
    m_searchEdit->setPlaceholderText(tr("Search for stars, galaxies, nebulae..."));
    m_searchEdit->setClearButtonEnabled(true);
    
    m_searchStatusLabel = new QLabel(searchGroup);
    
    m_searchResults = new QListWidget(searchGroup);
    m_searchResults->setMaximumHeight(200);
    
    searchLayout->addWidget(m_searchEdit);
    searchLayout->addWidget(m_searchStatusLabel);
    searchLayout->addWidget(m_searchResults);
    
    // Visible objects tonight
    auto *visibleGroup = new QGroupBox(tr("Visible Tonight"), tab);
    auto *visibleLayout = new QVBoxLayout(visibleGroup);
    
    m_visibleObjectsList = new QListWidget(visibleGroup);
    
    auto *refreshButton = new QPushButton(tr("Refresh List"), visibleGroup);
    connect(refreshButton, &QPushButton::clicked, this, &AstroNavigationPanel::updateVisibleObjectsList);
    
    visibleLayout->addWidget(m_visibleObjectsList);
    visibleLayout->addWidget(refreshButton);
    
    layout->addWidget(searchGroup);
    layout->addWidget(visibleGroup, 1);
    
    m_tabWidget->addTab(tab, tr("Search"));
}

// Astro exposure values in microseconds (same as the selected camera mode)
static const QVector<QPair<int, QString>> &astroExposureOptions(bool wide) {
    return wide ? CameraSettingsPanel::s_wideExposureValues
                : CameraSettingsPanel::s_teleExposureValues;
}

// Astro gain values (0-120)
static const QVector<QPair<int, int>> &astroGainOptions(bool wide) {
    return wide ? CameraSettingsPanel::s_wideGainValues
                : CameraSettingsPanel::s_teleGainValues;
}

bool AstroNavigationPanel::useWideStacking() const {
    return m_stackingSourceCombo && m_stackingSourceCombo->currentData().toString() == QStringLiteral("wide");
}

QString AstroNavigationPanel::formatExposureValue(int sliderIndex) const {
    const auto &exp = astroExposureOptions(useWideStacking());
    if (sliderIndex < 0 || sliderIndex >= exp.size())
        return "?";

    return exp.at(sliderIndex).second;
}

QString AstroNavigationPanel::formatGainValue(int sliderIndex) const {
    const auto &gain = astroGainOptions(useWideStacking());
    if (sliderIndex < 0 || sliderIndex >= gain.size())
        return "?";
    return QString::number(gain.at(sliderIndex).second);
}

void AstroNavigationPanel::setupStackingTab() {
    auto *tab = new QWidget();
    auto *layout = new QVBoxLayout(tab);
    
    // Capture settings
    auto *settingsGroup = new QGroupBox(tr("Capture Settings"), tab);
    auto *settingsLayout = new QGridLayout(settingsGroup);

    settingsLayout->addWidget(new QLabel(tr("Source:")), 0, 0);
    m_stackingSourceCombo = new QComboBox(settingsGroup);
    m_stackingSourceCombo->addItem(tr("Tele"), QStringLiteral("tele"));
    m_stackingSourceCombo->addItem(tr("Wide"), QStringLiteral("wide"));
    settingsLayout->addWidget(m_stackingSourceCombo, 0, 1, 1, 2);
    
    // Number of frames
    settingsLayout->addWidget(new QLabel(tr("Frames:")), 1, 0);
    m_numFramesSpin = new QSpinBox(settingsGroup);
    m_numFramesSpin->setRange(1, 1000);
    m_numFramesSpin->setValue(100);
    settingsLayout->addWidget(m_numFramesSpin, 1, 1, 1, 2);
    
    // Exposure slider (like camera panel)
    settingsLayout->addWidget(new QLabel(tr("Exposure:")), 2, 0);
    m_astroExposureSlider = new QSlider(Qt::Horizontal, settingsGroup);
    m_astroExposureSlider->setRange(0, astroExposureOptions(false).size() - 1);
    int defaultExposureUiIndex = 0;
    for (int i = 0; i < astroExposureOptions(false).size(); ++i) {
        if (astroExposureOptions(false).at(i).first == 141) {
            defaultExposureUiIndex = i;
            break;
        }
    }
    m_astroExposureSlider->setValue(defaultExposureUiIndex); // Default: 5s
    m_astroExposureValueLabel = new QLabel(formatExposureValue(defaultExposureUiIndex), settingsGroup);
    m_astroExposureValueLabel->setProperty("role", "value");
    m_astroExposureValueLabel->setMinimumWidth(60);
    m_astroExposureValueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    settingsLayout->addWidget(m_astroExposureSlider, 2, 1);
    settingsLayout->addWidget(m_astroExposureValueLabel, 2, 2);
    
    // Gain slider (like camera panel)
    settingsLayout->addWidget(new QLabel(tr("Gain:")), 3, 0);
    m_astroGainSlider = new QSlider(Qt::Horizontal, settingsGroup);
    int minGainUiIndex = 0;
    for (int i = 0; i < astroGainOptions(false).size(); ++i) {
        if (astroGainOptions(false).at(i).second >= 40) {
            minGainUiIndex = i;
            break;
        }
    }
    m_astroGainSlider->setRange(minGainUiIndex, astroGainOptions(false).size() - 1);
    int defaultGainUiIndex = 0;
    for (int i = 0; i < astroGainOptions(false).size(); ++i) {
        if (astroGainOptions(false).at(i).second == 60) {
            defaultGainUiIndex = i;
            break;
        }
    }
    if (defaultGainUiIndex < minGainUiIndex)
        defaultGainUiIndex = minGainUiIndex;
    m_astroGainSlider->setValue(defaultGainUiIndex); // Default: 60
    m_astroGainValueLabel = new QLabel(formatGainValue(defaultGainUiIndex), settingsGroup);
    m_astroGainValueLabel->setProperty("role", "value");
    m_astroGainValueLabel->setMinimumWidth(40);
    m_astroGainValueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    settingsLayout->addWidget(m_astroGainSlider, 3, 1);
    settingsLayout->addWidget(m_astroGainValueLabel, 3, 2);
    
    // Connect sliders to update labels
    connect(m_astroExposureSlider, &QSlider::valueChanged, this, [this](int value) {
        m_astroExposureValueLabel->setText(formatExposureValue(value));
    });
    connect(m_astroGainSlider, &QSlider::valueChanged, this, [this](int value) {
        m_astroGainValueLabel->setText(formatGainValue(value));
    });
    
    // Control buttons
    auto *buttonLayout = new QHBoxLayout();
    
    m_startStackingButton = new QPushButton(tr("Start Stacking"), settingsGroup);
    Ui::setVariant(m_startStackingButton, "primary");
    
    m_stopStackingButton = new QPushButton(tr("Stop"), settingsGroup);
    Ui::setVariant(m_stopStackingButton, "danger");
    m_stopStackingButton->setEnabled(false);
    
    buttonLayout->addWidget(m_startStackingButton);
    buttonLayout->addWidget(m_stopStackingButton);
    settingsLayout->addLayout(buttonLayout, 4, 0, 1, 3);
    
    // Calibration group
    auto *calibrationGroup = new QGroupBox(tr("Calibration Frames"), tab);
    auto *calibrationLayout = new QGridLayout(calibrationGroup);
    
    // Dark frames
    m_useDarkFramesCheck = new QCheckBox(tr("Use Dark Frames"), calibrationGroup);
    m_useDarkFramesCheck->setChecked(true);
    calibrationLayout->addWidget(m_useDarkFramesCheck, 0, 0, 1, 3);
    calibrationLayout->addWidget(new QLabel(tr("Dark Frames:")), 1, 0);

    m_darkFramesSpin = new QSpinBox(calibrationGroup);
    m_darkFramesSpin->setRange(0, 100);
    m_darkFramesSpin->setValue(20);
    calibrationLayout->addWidget(m_darkFramesSpin, 1, 1);
    
    m_captureDarksButton = new QPushButton(tr("Capture Darks"), calibrationGroup);
    calibrationLayout->addWidget(m_captureDarksButton, 1, 2);

    // Connect checkbox to spinbox and capture button
    connect(m_useDarkFramesCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_darkFramesSpin->setEnabled(checked);
        m_captureDarksButton->setEnabled(checked && !m_isStacking && !m_isCapturingDarkFrames);
    });
    
    // Flat frames
    calibrationLayout->addWidget(new QLabel(tr("Flat Frames:")), 2, 0);
    m_flatFramesSpin = new QSpinBox(calibrationGroup);
    m_flatFramesSpin->setRange(0, 100);
    m_flatFramesSpin->setValue(20);
    calibrationLayout->addWidget(m_flatFramesSpin, 2, 1);
    m_captureFlatsButton = new QPushButton(tr("Capture Flats"), calibrationGroup);
    calibrationLayout->addWidget(m_captureFlatsButton, 2, 2);
    m_flatFramesSpin->setEnabled(false);
    m_captureFlatsButton->setEnabled(false);
    m_captureFlatsButton->setToolTip(
        tr("Flat-frame capture is not exposed by the current DWARF-II API client."));
    
    // Bias frames
    calibrationLayout->addWidget(new QLabel(tr("Bias Frames:")), 3, 0);
    m_biasFramesSpin = new QSpinBox(calibrationGroup);
    m_biasFramesSpin->setRange(0, 100);
    m_biasFramesSpin->setValue(20);
    calibrationLayout->addWidget(m_biasFramesSpin, 3, 1);
    m_captureBiasButton = new QPushButton(tr("Capture Bias"), calibrationGroup);
    calibrationLayout->addWidget(m_captureBiasButton, 3, 2);
    m_biasFramesSpin->setEnabled(false);
    m_captureBiasButton->setEnabled(false);
    m_captureBiasButton->setToolTip(
        tr("Bias-frame capture is not exposed by the current DWARF-II API client."));
    
    m_calibrationFramesStatusLabel = new QLabel(tr("No calibration frames captured"), calibrationGroup);
    Ui::setState(m_calibrationFramesStatusLabel, "muted");
    calibrationLayout->addWidget(m_calibrationFramesStatusLabel, 4, 0, 1, 3);
    
    // Progress group
    auto *progressGroup = new QGroupBox(tr("Progress"), tab);
    auto *progressLayout = new QGridLayout(progressGroup);
    
    m_stackingProgress = new QProgressBar(progressGroup);
    m_stackingProgress->setRange(0, 100);
    m_stackingProgress->setValue(0);
    progressLayout->addWidget(m_stackingProgress, 0, 0, 1, 2);
    
    progressLayout->addWidget(new QLabel(tr("Status:")), 1, 0);
    m_stackingStatusLabel = new QLabel(tr("Idle"), progressGroup);
    progressLayout->addWidget(m_stackingStatusLabel, 1, 1);
    
    progressLayout->addWidget(new QLabel(tr("Frames:")), 2, 0);
    m_frameCountLabel = new QLabel("0 / 0", progressGroup);
    progressLayout->addWidget(m_frameCountLabel, 2, 1);
    
    progressLayout->addWidget(new QLabel(tr("Elapsed:")), 3, 0);
    m_elapsedTimeLabel = new QLabel("00:00:00", progressGroup);
    progressLayout->addWidget(m_elapsedTimeLabel, 3, 1);
    
    progressLayout->addWidget(new QLabel(tr("Rejected:")), 4, 0);
    m_rejectedFramesLabel = new QLabel("0", progressGroup);
    progressLayout->addWidget(m_rejectedFramesLabel, 4, 1);
    
    layout->addWidget(settingsGroup);
    layout->addWidget(calibrationGroup);
    layout->addWidget(progressGroup);
    layout->addStretch();
    
    m_tabWidget->addTab(tab, tr("Stacking"));
    updateStackingSourceUi();
}

void AstroNavigationPanel::updateStackingSourceUi() {
    if (!m_astroExposureSlider || !m_astroGainSlider || !m_astroExposureValueLabel ||
        !m_astroGainValueLabel) {
        return;
    }

    const bool wide = useWideStacking();
    const auto &expValues = astroExposureOptions(wide);
    const auto &gainValues = astroGainOptions(wide);

    if (expValues.isEmpty() || gainValues.isEmpty())
        return;

    const int expValue = qBound(0, m_astroExposureSlider->value(), expValues.size() - 1);
    m_astroExposureSlider->setRange(0, expValues.size() - 1);
    m_astroExposureSlider->setValue(expValue);
    m_astroExposureValueLabel->setText(formatExposureValue(expValue));

    int minGainUiIndex = 0;
    for (int i = 0; i < gainValues.size(); ++i) {
        if (gainValues.at(i).second >= 40) {
            minGainUiIndex = i;
            break;
        }
    }
    const int gainValue =
        qBound(minGainUiIndex, m_astroGainSlider->value(), gainValues.size() - 1);
    m_astroGainSlider->setRange(minGainUiIndex, gainValues.size() - 1);
    m_astroGainSlider->setValue(gainValue);
    m_astroGainValueLabel->setText(formatGainValue(gainValue));

    const bool teleDarksAvailable = !wide;
    if (m_useDarkFramesCheck)
        m_useDarkFramesCheck->setEnabled(teleDarksAvailable && !m_isStacking);
    if (m_darkFramesSpin)
        m_darkFramesSpin->setEnabled(teleDarksAvailable && !m_isStacking &&
                                     m_useDarkFramesCheck && m_useDarkFramesCheck->isChecked());
    if (m_captureDarksButton)
        m_captureDarksButton->setEnabled(teleDarksAvailable && !m_isStacking &&
                                         !m_isCapturingDarkFrames &&
                                         (!m_useDarkFramesCheck || m_useDarkFramesCheck->isChecked()));

    if (wide && m_calibrationFramesStatusLabel && !m_isCapturingDarkFrames) {
        m_calibrationFramesStatusLabel->setText(
            tr("Wide stacking is available; dark-frame capture remains Tele-only"));
        Ui::setState(m_calibrationFramesStatusLabel, "muted");
    }
}

void AstroNavigationPanel::setupSettingsTab() {
    auto *tab = new QWidget();
    auto *layout = new QVBoxLayout(tab);
    
    // Display settings
    auto *displayGroup = new QGroupBox(tr("Display Settings"), tab);
    auto *displayLayout = new QGridLayout(displayGroup);
    
    displayLayout->addWidget(new QLabel(tr("Magnitude Limit:")), 0, 0);
    m_magnitudeLimitSpin = new QDoubleSpinBox(displayGroup);
    m_magnitudeLimitSpin->setRange(1.0, 12.0);
    m_magnitudeLimitSpin->setValue(6.0);
    m_magnitudeLimitSpin->setDecimals(1);
    displayLayout->addWidget(m_magnitudeLimitSpin, 0, 1);
    
    m_showConstellationsCheck = new QCheckBox(tr("Show Constellations"), displayGroup);
    m_showConstellationsCheck->setChecked(true);
    displayLayout->addWidget(m_showConstellationsCheck, 1, 0, 1, 2);
    
    m_showGridCheck = new QCheckBox(tr("Show Coordinate Grid"), displayGroup);
    m_showGridCheck->setChecked(false);
    displayLayout->addWidget(m_showGridCheck, 2, 0, 1, 2);
    
    m_showLabelsCheck = new QCheckBox(tr("Show Labels"), displayGroup);
    m_showLabelsCheck->setChecked(true);
    displayLayout->addWidget(m_showLabelsCheck, 3, 0, 1, 2);
    
    // Location settings
    auto *locationGroup = new QGroupBox(tr("Observer Location"), tab);
    auto *locationLayout = new QGridLayout(locationGroup);
    
    // Auto-detect button
    m_autoLocationButton = new QPushButton(tr("Auto-Detect Location"), locationGroup);
    m_autoLocationButton->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    locationLayout->addWidget(m_autoLocationButton, 0, 0, 1, 2);
    
    m_locationStatusLabel = new QLabel(tr("Location not set"), locationGroup);
    Ui::setState(m_locationStatusLabel, "muted");
    locationLayout->addWidget(m_locationStatusLabel, 1, 0, 1, 2);
    
    // Latitude
    locationLayout->addWidget(new QLabel(tr("Latitude:")), 2, 0);
    m_latitudeSpin = new QDoubleSpinBox(locationGroup);
    m_latitudeSpin->setRange(-90.0, 90.0);
    m_latitudeSpin->setValue(52.52);
    m_latitudeSpin->setDecimals(4);
    m_latitudeSpin->setSuffix("°");
    locationLayout->addWidget(m_latitudeSpin, 2, 1);
    
    // Longitude
    locationLayout->addWidget(new QLabel(tr("Longitude:")), 3, 0);
    m_longitudeSpin = new QDoubleSpinBox(locationGroup);
    m_longitudeSpin->setRange(-180.0, 180.0);
    m_longitudeSpin->setValue(13.405);
    m_longitudeSpin->setDecimals(4);
    m_longitudeSpin->setSuffix("°");
    locationLayout->addWidget(m_longitudeSpin, 3, 1);
    
    // Altitude
    locationLayout->addWidget(new QLabel(tr("Altitude:")), 4, 0);
    m_altitudeSpin = new QDoubleSpinBox(locationGroup);
    m_altitudeSpin->setRange(-500.0, 10000.0);
    m_altitudeSpin->setValue(0.0);
    m_altitudeSpin->setDecimals(0);
    m_altitudeSpin->setSuffix(" m");
    locationLayout->addWidget(m_altitudeSpin, 4, 1);
    
    // Apply button
    auto *applyLocationButton = new QPushButton(tr("Apply Location"), locationGroup);
    connect(applyLocationButton, &QPushButton::clicked, this, [this]() {
        m_starMap->setLocation(m_latitudeSpin->value(), m_longitudeSpin->value());
        m_locationStatusLabel->setText(tr("Location applied"));
        Ui::setState(m_locationStatusLabel, "ok");
    });
    locationLayout->addWidget(applyLocationButton, 5, 0, 1, 2);
    
    // Connect auto-location button
    connect(m_autoLocationButton, &QPushButton::clicked, this, &AstroNavigationPanel::onAutoLocationClicked);

    auto *eqGroup = new QGroupBox(tr("EQ Alignment"), tab);
    auto *eqLayout = new QGridLayout(eqGroup);

    m_eqStartButton = new QPushButton(tr("Start EQ Solve"), eqGroup);
    m_eqStopButton = new QPushButton(tr("Stop"), eqGroup);
    m_eqStopButton->setEnabled(false);
    eqLayout->addWidget(m_eqStartButton, 0, 0);
    eqLayout->addWidget(m_eqStopButton, 0, 1);

    m_eqStatusLabel = new QLabel(tr("Idle"), eqGroup);
    Ui::setState(m_eqStatusLabel, "muted");
    eqLayout->addWidget(m_eqStatusLabel, 1, 0, 1, 2);

    eqLayout->addWidget(new QLabel(tr("Azimuth error:")), 2, 0);
    m_eqAziErrorLabel = new QLabel("--", eqGroup);
    eqLayout->addWidget(m_eqAziErrorLabel, 2, 1);

    eqLayout->addWidget(new QLabel(tr("Altitude error:")), 3, 0);
    m_eqAltErrorLabel = new QLabel("--", eqGroup);
    eqLayout->addWidget(m_eqAltErrorLabel, 3, 1);
    
    // LX200 Server settings
    auto *lx200Group = new QGroupBox(tr("LX200 Server"), tab);
    auto *lx200Layout = new QGridLayout(lx200Group);
    
    m_lx200EnableCheck = new QCheckBox(tr("Enable LX200 Server"), lx200Group);
    m_lx200EnableCheck->setToolTip(tr("Start a local TCP server for external apps like SkySafari or Stellarium"));
    lx200Layout->addWidget(m_lx200EnableCheck, 0, 0, 1, 2);
    
    lx200Layout->addWidget(new QLabel(tr("Port:")), 1, 0);
    m_lx200PortSpin = new QSpinBox(lx200Group);
    m_lx200PortSpin->setRange(1024, 65535);
    m_lx200PortSpin->setValue(4030);
    m_lx200PortSpin->setToolTip(tr("TCP port for LX200 connections (default: 4030)"));
    lx200Layout->addWidget(m_lx200PortSpin, 1, 1);
    
    m_lx200StatusLabel = new QLabel(tr("Server stopped"), lx200Group);
    Ui::setState(m_lx200StatusLabel, "muted");
    lx200Layout->addWidget(m_lx200StatusLabel, 2, 0, 1, 2);
    
    connect(m_lx200EnableCheck, &QCheckBox::toggled, this, &AstroNavigationPanel::onLx200EnableToggled);
    connect(m_lx200PortSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &AstroNavigationPanel::onLx200PortChanged);
    
    layout->addWidget(displayGroup);
    layout->addWidget(locationGroup);
    layout->addWidget(eqGroup);
    layout->addWidget(lx200Group);
    layout->addStretch();
    
    m_tabWidget->addTab(tab, tr("Settings"));
}

void AstroNavigationPanel::connectSignals() {
    // Star map signals
    connect(m_starMap, &StarMapWidget::objectSelected, this, &AstroNavigationPanel::onObjectSelected);
    connect(m_starMap, &StarMapWidget::objectDoubleClicked, this, &AstroNavigationPanel::onObjectDoubleClicked);
    connect(m_starMap, &StarMapWidget::coordinatesClicked, this, &AstroNavigationPanel::onStarMapCoordinatesClicked);

    connect(m_tabWidget, &QTabWidget::currentChanged, this, [this](int index) {
        emit starMapOverlayRequested(index == 0);
        
        // When switching to Stacking tab (index 2)
        if (index == 2 && m_astroController) {
            refreshStackingUI();
        }
    });
    connect(m_gotoButton, &QPushButton::clicked, this, &AstroNavigationPanel::onGotoClicked);
    connect(m_stopGotoButton, &QPushButton::clicked, this, &AstroNavigationPanel::onStopGotoClicked);

    if (m_radecGotoButton)
        connect(m_radecGotoButton, &QPushButton::clicked, this, &AstroNavigationPanel::onRaDecGotoClicked);
    
    // Search signals
    connect(m_searchEdit, &QLineEdit::textChanged, this, &AstroNavigationPanel::onSearchTextChanged);
    connect(m_searchResults, &QListWidget::itemClicked, this, &AstroNavigationPanel::onSearchResultClicked);
    connect(m_searchResults, &QListWidget::itemDoubleClicked, this, &AstroNavigationPanel::onSearchResultDoubleClicked);
    connect(m_visibleObjectsList, &QListWidget::itemClicked, this, &AstroNavigationPanel::onSearchResultClicked);
    connect(m_visibleObjectsList, &QListWidget::itemDoubleClicked, this, &AstroNavigationPanel::onSearchResultDoubleClicked);
    
    // Stacking signals
    connect(m_startStackingButton, &QPushButton::clicked, this, &AstroNavigationPanel::onStartStackingClicked);
    connect(m_stopStackingButton, &QPushButton::clicked, this, &AstroNavigationPanel::onStopStackingClicked);
    connect(m_stackingTimer, &QTimer::timeout, this, &AstroNavigationPanel::updateStackingProgress);
    if (m_stackingSourceCombo) {
        connect(m_stackingSourceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this](int) {
                    updateStackingSourceUi();
                    saveSettings();
                });
    }
    if (m_captureDarksButton) {
        connect(m_captureDarksButton, &QPushButton::clicked, this, [this]() {
            if (m_isCapturingDarkFrames) {
                stopDarkFrameCapture();
            } else {
                startDarkFrameCapture();
            }
        });
    }
    if (m_eqStartButton) {
        connect(m_eqStartButton, &QPushButton::clicked, this,
                &AstroNavigationPanel::startEqSolving);
    }
    if (m_eqStopButton) {
        connect(m_eqStopButton, &QPushButton::clicked, this,
                &AstroNavigationPanel::stopEqSolving);
    }
    
    // Settings signals
    connect(m_magnitudeLimitSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, &AstroNavigationPanel::onMagnitudeLimitChanged);
    connect(m_magnitudeLimitSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double) { saveSettings(); });
    connect(m_showConstellationsCheck, &QCheckBox::toggled, this, &AstroNavigationPanel::onShowConstellationsToggled);
    connect(m_showConstellationsCheck, &QCheckBox::toggled, this,
            [this](bool) { saveSettings(); });
    connect(m_showGridCheck, &QCheckBox::toggled, this, &AstroNavigationPanel::onShowGridToggled);
    connect(m_showGridCheck, &QCheckBox::toggled, this,
            [this](bool) { saveSettings(); });
    connect(m_showLabelsCheck, &QCheckBox::toggled, this, &AstroNavigationPanel::onShowLabelsToggled);
    connect(m_showLabelsCheck, &QCheckBox::toggled, this,
            [this](bool) { saveSettings(); });

    if (m_latitudeSpin) {
        connect(m_latitudeSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this](double) { saveSettings(); });
    }
    if (m_longitudeSpin) {
        connect(m_longitudeSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this](double) { saveSettings(); });
    }
    if (m_altitudeSpin) {
        connect(m_altitudeSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this](double) { saveSettings(); });
    }

    if (m_numFramesSpin) {
        connect(m_numFramesSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this](int) { saveSettings(); });
    }
    if (m_astroExposureSlider) {
        connect(m_astroExposureSlider, &QSlider::valueChanged, this,
                [this](int) { saveSettings(); });
    }
    if (m_astroGainSlider) {
        connect(m_astroGainSlider, &QSlider::valueChanged, this,
                [this](int) { saveSettings(); });
    }

    if (m_useDarkFramesCheck) {
        connect(m_useDarkFramesCheck, &QCheckBox::toggled, this,
                [this](bool) { saveSettings(); });
    }
    if (m_darkFramesSpin) {
        connect(m_darkFramesSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this](int) { saveSettings(); });
    }
    if (m_flatFramesSpin) {
        connect(m_flatFramesSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this](int) { saveSettings(); });
    }
    if (m_biasFramesSpin) {
        connect(m_biasFramesSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this](int) { saveSettings(); });
    }

    if (m_lx200EnableCheck) {
        connect(m_lx200EnableCheck, &QCheckBox::toggled, this,
                [this](bool) { saveSettings(); });
    }
    if (m_lx200PortSpin) {
        connect(m_lx200PortSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this](int) { saveSettings(); });
    }
    
    // LX200 server signals
    connect(m_lx200Server, &Lx200Server::runningChanged, this, [this](bool running) {
        if (running) {
            m_lx200StatusLabel->setText(tr("Listening on port %1").arg(m_lx200Server->listeningPort()));
            Ui::setState(m_lx200StatusLabel, "ok");
        } else {
            m_lx200StatusLabel->setText(tr("Server stopped"));
            Ui::setState(m_lx200StatusLabel, "muted");
        }
        m_lx200PortSpin->setEnabled(!running);
    });
    
    connect(m_lx200Server, &Lx200Server::clientConnected, this, [this](const QHostAddress &, quint16) {
        if (m_lx200Server->isRunning()) {
            int count = m_lx200Server->clientCount();
            m_lx200StatusLabel->setText(tr("Port %1 - %2 client(s)").arg(m_lx200Server->listeningPort()).arg(count));
        }
    });
    
    connect(m_lx200Server, &Lx200Server::clientDisconnected, this, [this](const QHostAddress &, quint16) {
        if (m_lx200Server->isRunning()) {
            int count = m_lx200Server->clientCount();
            if (count > 0) {
                m_lx200StatusLabel->setText(tr("Port %1 - %2 client(s)").arg(m_lx200Server->listeningPort()).arg(count));
            } else {
                m_lx200StatusLabel->setText(tr("Listening on port %1").arg(m_lx200Server->listeningPort()));
            }
        }
    });
    
    connect(m_lx200Server, &Lx200Server::errorOccurred, this, [this](const QString &error) {
        m_lx200StatusLabel->setText(tr("Error: %1").arg(error));
        Ui::setState(m_lx200StatusLabel, "error");
        m_lx200EnableCheck->setChecked(false);
    });
    
    connect(m_lx200Server, &Lx200Server::gotoRequested, this, [this](double raDeg, double decDeg) {
        qDebug() << "[LX200] GOTO requested: RA" << raDeg << "Dec" << decDeg;
        emit gotoRequested(raDeg, decDeg);
        
        if (m_astroController) {
            QString targetName = QString("LX200 Target RA:%1 Dec:%2")
                .arg(raDeg / 15.0, 0, 'f', 2)
                .arg(decDeg, 0, 'f', 2);
            m_astroController->oneClickGotoDSO(raDeg, decDeg, targetName);
        }
    });
    
    connect(m_lx200Server, &Lx200Server::stopRequested, this, [this]() {
        qDebug() << "[LX200] Stop requested";
        if (m_astroController) {
            m_astroController->stopGoto();
        }
    });
}

void AstroNavigationPanel::onStarMapCoordinatesClicked(double ra, double dec) {
    if (!m_raInput || !m_decInput)
        return;

    const QSignalBlocker raBlocker(m_raInput);
    const QSignalBlocker decBlocker(m_decInput);

    m_raInput->setText(QString::number(ra, 'f', 4));
    m_decInput->setText(QString::number(dec, 'f', 4));
}

static bool parseSexagesimalAngle(const QString &text, double *outDegrees, bool hoursToDegrees) {
    if (!outDegrees)
        return false;

    QString s = text.trimmed();
    if (s.isEmpty())
        return false;

    s.replace(',', '.');
    s.replace('h', ':');
    s.replace('m', ':');
    s.replace('s', ' ');
    s.replace(QChar(0x00B0), ':');
    s.replace(QChar(u'′'), QChar(':'));
    s.replace(QChar(u'’'), QChar(':'));
    s.replace(QChar(u'″'), QChar(' '));
    s.replace('"', ' ');
    s = s.simplified();

    const QRegularExpression re(R"(^\s*([+-])?\s*(\d+(?:\.\d+)?)\s*(?:(?:\:|\s)\s*(\d+(?:\.\d+)?))?\s*(?:(?:\:|\s)\s*(\d+(?:\.\d+)?))?\s*$)");
    const QRegularExpressionMatch m = re.match(s);
    if (!m.hasMatch())
        return false;

    const bool negative = (m.captured(1) == "-");
    const double a = m.captured(2).toDouble();
    const double b = m.captured(3).isEmpty() ? 0.0 : m.captured(3).toDouble();
    const double c = m.captured(4).isEmpty() ? 0.0 : m.captured(4).toDouble();
    double value = a + (b / 60.0) + (c / 3600.0);
    if (negative)
        value = -value;

    if (hoursToDegrees)
        value *= 15.0;

    *outDegrees = value;
    return true;
}

static bool parseRaDegrees(const QString &text, double *outRaDeg) {
    if (!outRaDeg)
        return false;

    QString s = text.trimmed();
    if (s.isEmpty())
        return false;

    double deg = 0.0;
    if (s.contains(':') || s.contains('h') || s.contains('m') || s.contains('s')) {
        if (!parseSexagesimalAngle(s, &deg, true))
            return false;
    } else {
        QString n = s;
        n.replace(',', '.');
        bool ok = false;
        const double v = n.toDouble(&ok);
        if (!ok)
            return false;
        deg = (v <= 24.0) ? (v * 15.0) : v;
    }

    deg = std::fmod(deg, 360.0);
    if (deg < 0)
        deg += 360.0;
    *outRaDeg = deg;
    return true;
}

static bool parseDecDegrees(const QString &text, double *outDecDeg) {
    if (!outDecDeg)
        return false;

    QString s = text.trimmed();
    if (s.isEmpty())
        return false;

    double deg = 0.0;
    if (s.contains(':') || s.contains(QChar(0x00B0)) || s.contains(QChar(u'′')) || s.contains('"')) {
        if (!parseSexagesimalAngle(s, &deg, false))
            return false;
    } else {
        QString n = s;
        n.replace(',', '.');
        bool ok = false;
        deg = n.toDouble(&ok);
        if (!ok)
            return false;
    }

    if (deg < -90.0 || deg > 90.0)
        return false;

    *outDecDeg = deg;
    return true;
}

void AstroNavigationPanel::onTrackSunClicked() {
    if (!m_astroController) return;
    
    qDebug() << "Tracking Sun...";
    m_trackSunButton->setEnabled(false);
    m_trackMoonButton->setEnabled(false);
    m_stopSpecialTrackingButton->setEnabled(true);
    
    m_astroController->trackSpecialTarget(0, longitude(), latitude());
}

void AstroNavigationPanel::onTrackMoonClicked() {
    if (!m_astroController) return;
    
    qDebug() << "Tracking Moon...";
    m_trackSunButton->setEnabled(false);
    m_trackMoonButton->setEnabled(false);
    m_stopSpecialTrackingButton->setEnabled(true);
    
    m_astroController->trackSpecialTarget(1, longitude(), latitude());
}

void AstroNavigationPanel::onStopSpecialTrackingClicked() {
    if (!m_astroController) return;
    
    qDebug() << "Stopping special tracking...";
    m_astroController->stopTrackSpecialTarget();
    
    m_trackSunButton->setEnabled(true);
    m_trackMoonButton->setEnabled(true);
    m_stopSpecialTrackingButton->setEnabled(false);
}

void AstroNavigationPanel::onRaDecGotoClicked() {
    if (!m_raInput || !m_decInput)
        return;

    double raDeg = 0.0;
    double decDeg = 0.0;
    if (!parseRaDegrees(m_raInput->text(), &raDeg) || !parseDecDegrees(m_decInput->text(), &decDeg)) {
        QMessageBox::warning(this, tr("Invalid coordinates"),
                             tr("Please enter valid coordinates.\nRA: hh:mm:ss or degrees\nDec: dd:mm:ss or degrees"));
        return;
    }

    CelestialObject obj;
    obj.ra = raDeg;
    obj.dec = decDeg;
    obj.name = QString("Custom RA:%1 Dec:%2").arg(raDeg, 0, 'f', 4).arg(decDeg, 0, 'f', 4);
    obj.commonName = obj.name;
    obj.isVisible = true;
    gotoObject(obj);
}

void AstroNavigationPanel::loadCatalog() {
    // Try to find the star catalog database
    QStringList searchPaths = {
        QCoreApplication::applicationDirPath() + "/../data/stars.db",
        QCoreApplication::applicationDirPath() + "/data/stars.db",
        QDir::currentPath() + "/data/stars.db",
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/stars.db",
        "/usr/share/zwergii/stars.db"
    };
    
    for (const QString &path : searchPaths) {
        qDebug() << "Checking for star catalog at:" << path;
        if (QFile::exists(path)) {
            if (m_starMap->loadCatalog(path)) {
                qDebug() << "Loaded star catalog from:" << path;
                m_catalogLoaded = true;

                if (m_searchEdit)
                    m_searchEdit->setEnabled(true);
                if (m_searchResults)
                    m_searchResults->setEnabled(true);
                if (m_visibleObjectsList)
                    m_visibleObjectsList->setEnabled(true);
                if (m_searchStatusLabel)
                    m_searchStatusLabel->setText("");
                return;
            }
        }
    }
    
    qWarning() << "Star catalog not found. Star map will be empty.";
    qWarning() << "Searched paths:" << searchPaths;

    m_catalogLoaded = false;
    if (m_searchStatusLabel)
        m_searchStatusLabel->setText(tr("Star catalog not found. Search disabled."));
    if (m_searchEdit)
        m_searchEdit->setEnabled(false);
    if (m_searchResults)
        m_searchResults->setEnabled(false);
    if (m_visibleObjectsList)
        m_visibleObjectsList->setEnabled(false);
}

void AstroNavigationPanel::setWebSocketClient(DwarfWebSocketClient *client) {
    m_wsClient = client;
}

void AstroNavigationPanel::setCameraController(DwarfCameraController *controller) {
    m_cameraController = controller;
}

void AstroNavigationPanel::setAstroController(DwarfAstroController *controller) {
    m_astroController = controller;
    
    if (m_astroController) {
        // Connect GOTO signals
        connect(m_astroController, &DwarfAstroController::gotoStarted, this, [this](const QString &name) {
            m_gotoButton->setEnabled(false);
            m_gotoButton->setText(tr("Going to %1...").arg(name));
            m_stopGotoButton->setEnabled(true);
        });
        connect(m_astroController, &DwarfAstroController::gotoProgress, this, [this](int step) {
            // Steps: 10=calibrating, 20=slewing, 30=centering, 40=tracking
            QString stepName;
            switch (step) {
                case 10: stepName = tr("Calibrating..."); break;
                case 20: stepName = tr("Slewing..."); break;
                case 30: stepName = tr("Centering..."); break;
                case 40: stepName = tr("Tracking..."); break;
                default: stepName = tr("Step %1...").arg(step);
            }
            m_gotoButton->setText(stepName);
        });
        connect(m_astroController, &DwarfAstroController::gotoCompleted, this, [this]() {
            m_gotoButton->setEnabled(true);
            m_gotoButton->setText(tr("GOTO"));
            m_stopGotoButton->setEnabled(false);

            m_hasPendingGoto = false;
            m_pendingGotoRetryCount = 0;
            m_pendingGotoWaitingCalibration = false;
        });
        connect(m_astroController, &DwarfAstroController::gotoFailed, this, [this](const QString &error, int code) {
            if ((code == -10501 || code == -11501) && m_hasPendingGoto && m_pendingGotoRetryCount < 1) {
                m_pendingGotoRetryCount += 1;
                if (m_gotoButton)
                    m_gotoButton->setText(tr("Retrying..."));
                startPendingGoto(2500);
                return;
            }

            m_gotoButton->setEnabled(true);
            m_gotoButton->setText(tr("GOTO"));
            m_stopGotoButton->setEnabled(false);

            m_hasPendingGoto = false;
            m_pendingGotoRetryCount = 0;
            m_pendingGotoWaitingCalibration = false;
            QMessageBox::warning(this, tr("GOTO Failed"), error);
        });
        
        // Connect calibration signals
        connect(m_astroController, &DwarfAstroController::calibrationStarted, this, [this]() {
            if (m_calibrationTimeoutTimer)
                m_calibrationTimeoutTimer->stop();
            m_calibrateButton->setEnabled(false);
            m_calibrateButton->setText(tr("Calibrating..."));
            if (m_cancelCalibrationButton)
                m_cancelCalibrationButton->setEnabled(true);
            m_calibrationStatusLabel->setText(tr("Plate solving..."));
            Ui::setState(m_calibrationStatusLabel, "info");
        });
        connect(m_astroController, &DwarfAstroController::calibrationProgress, this, [this](int step, int total) {
            if (m_calibrationTimeoutTimer)
                m_calibrationTimeoutTimer->stop();
            
            QString msg;
            if (total > 0) {
                msg = tr("Taking photo %1 of %2...").arg(step).arg(total);
            } else {
                msg = tr("Taking photo %1...").arg(step);
            }
            m_calibrationStatusLabel->setText(msg);
            Ui::setState(m_calibrationStatusLabel, "info");
        });
        connect(m_astroController, &DwarfAstroController::calibrationPlateSolving, this, [this](int attempt) {
            if (m_calibrationTimeoutTimer)
                m_calibrationTimeoutTimer->stop();
            m_calibrateButton->setEnabled(false);
            if (m_cancelCalibrationButton)
                m_cancelCalibrationButton->setEnabled(true);
            m_calibrationStatusLabel->setText(tr("Plate solving, attempt %1...").arg(attempt));
            Ui::setState(m_calibrationStatusLabel, "info");
        });
        connect(m_astroController, &DwarfAstroController::calibrationCompleted, this, [this](bool success) {
            if (m_calibrationTimeoutTimer)
                m_calibrationTimeoutTimer->stop();
            m_calibrateButton->setEnabled(true);
            m_calibrateButton->setText(tr("Calibrate"));
            if (m_cancelCalibrationButton)
                m_cancelCalibrationButton->setEnabled(false);
            if (success) {
                m_calibrationStatusLabel->setText(tr("Calibrated successfully"));
                Ui::setState(m_calibrationStatusLabel, "ok");
            } else {
                m_calibrationStatusLabel->setText(tr("Stopped"));
                Ui::setState(m_calibrationStatusLabel, "muted");
            }

            if (success && m_hasPendingGoto && m_pendingGotoWaitingCalibration) {
                m_pendingGotoWaitingCalibration = false;
                sendPendingGotoNow();
            }
        });
        connect(m_astroController, &DwarfAstroController::calibrationFailed, this, [this](const QString &error, int code) {
            if (m_calibrationTimeoutTimer)
                m_calibrationTimeoutTimer->stop();
            
            // Error -11501: Astro mode not ready. Auto-retry after a delay.
            if (code == -11501) {
                m_calibrationStatusLabel->setText(tr("Astro mode initializing... retrying..."));
                Ui::setState(m_calibrationStatusLabel, "warn");
                
                // Retry after 2 seconds
                const int run = m_calibrationRun;
                QTimer::singleShot(2000, this, [this, run]() {
                    if (run == m_calibrationRun)
                        onCalibrateClicked();
                });
                return;
            }

            m_calibrateButton->setEnabled(true);
            m_calibrateButton->setText(tr("Calibrate"));
            if (m_cancelCalibrationButton)
                m_cancelCalibrationButton->setEnabled(false);
            m_calibrationStatusLabel->setText(tr("Failed: %1").arg(error));
            Ui::setState(m_calibrationStatusLabel, "error");

            if (m_hasPendingGoto && m_pendingGotoWaitingCalibration) {
                m_pendingGotoWaitingCalibration = false;
                Q_UNUSED(code);
            }
        });
        
        // Connect stacking signals
        connect(m_astroController, &DwarfAstroController::stackingProgress, this, [this](int current, int total, int stacked, int rejected) {
            m_currentFrame = stacked;
            m_totalFrames = total;
            m_rejectedFrames = rejected;
            updateStackingProgress();
        });

        connect(m_astroController, &DwarfAstroController::stackingStateChanged, this, [this](int state) {
            switch (state) {
                case 0:
                    m_stackingStatusLabel->setText(tr("Idle"));
                    m_isStacking = false;
                    m_stackingTimer->stop();
                    m_startStackingButton->setEnabled(true);
                    m_stopStackingButton->setEnabled(false);
                    m_numFramesSpin->setEnabled(true);
                    m_astroExposureSlider->setEnabled(true);
                    m_astroGainSlider->setEnabled(true);
                    break;
                case 1:
                    m_stackingStatusLabel->setText(tr("Capturing..."));
                    m_isStacking = true;
                    m_startStackingButton->setEnabled(false);
                    m_stopStackingButton->setEnabled(true);
                    m_numFramesSpin->setEnabled(false);
                    m_astroExposureSlider->setEnabled(false);
                    m_astroGainSlider->setEnabled(false);
                    if (!m_stackingTimer->isActive()) {
                        m_stackingElapsed.start();
                        m_stackingTimer->start(100);
                    }
                    break;
                case 2:
                    m_stackingStatusLabel->setText(tr("Stacking..."));
                    m_isStacking = true;
                    m_startStackingButton->setEnabled(false);
                    m_stopStackingButton->setEnabled(true);
                    m_numFramesSpin->setEnabled(false);
                    m_astroExposureSlider->setEnabled(false);
                    m_astroGainSlider->setEnabled(false);
                    if (!m_stackingTimer->isActive()) {
                        m_stackingElapsed.start();
                        m_stackingTimer->start(100);
                    }
                    break;
            }
        });
        
        connect(m_astroController, &DwarfAstroController::stackingFailed, this, [this](const QString &error, int code) {
            Q_UNUSED(code);
            m_stackingStatusLabel->setText(tr("Failed: %1").arg(error));
            m_isStacking = false;
            m_stackingTimer->stop();
            m_startStackingButton->setEnabled(true);
            m_stopStackingButton->setEnabled(false);
            m_numFramesSpin->setEnabled(true);
            m_astroExposureSlider->setEnabled(true);
            m_astroGainSlider->setEnabled(true);
            
            // Show error in message box
            QMessageBox::warning(this, tr("Stacking Failed"), error);
        });

        connect(m_astroController, &DwarfAstroController::darkFrameProgress, this,
                [this](int current, int total) {
                    if (!m_calibrationFramesStatusLabel)
                        return;

                    if (total > 0) {
                        m_calibrationFramesStatusLabel->setText(
                            tr("Capturing darks: %1 / %2").arg(current).arg(total));
                        Ui::setState(m_calibrationFramesStatusLabel, "info");
                    }

                    if (total > 0 && current >= total) {
                        m_isCapturingDarkFrames = false;
                        if (m_captureDarksButton) {
                            m_captureDarksButton->setText(tr("Capture Darks"));
                            m_captureDarksButton->setEnabled(
                                !m_isStacking && (!m_useDarkFramesCheck || m_useDarkFramesCheck->isChecked()));
                        }
                        m_calibrationFramesStatusLabel->setText(
                            tr("Dark-frame capture finished (%1 frames)").arg(total));
                        Ui::setState(m_calibrationFramesStatusLabel, "ok");
                        if (m_astroController)
                            m_astroController->getDarkFrameList();
                    }
                });

        connect(m_astroController, &DwarfAstroController::darkFrameListReceived, this,
                [this](const QList<QVariantMap> &frames) {
                    if (!m_calibrationFramesStatusLabel)
                        return;
                    if (frames.isEmpty()) {
                        m_calibrationFramesStatusLabel->setText(
                            tr("No dark-frame profiles stored"));
                        Ui::setState(m_calibrationFramesStatusLabel, "muted");
                        return;
                    }

                    m_calibrationFramesStatusLabel->setText(
                        tr("Dark-frame profiles available: %1").arg(frames.size()));
                    Ui::setState(m_calibrationFramesStatusLabel, "muted");
                });

        connect(m_astroController, &DwarfAstroController::eqSolvingResult, this,
                [this](double aziError, double altError) {
                    if (m_eqAziErrorLabel)
                        m_eqAziErrorLabel->setText(
                            tr("%1 deg").arg(aziError, 0, 'f', 3));
                    if (m_eqAltErrorLabel)
                        m_eqAltErrorLabel->setText(
                            tr("%1 deg").arg(altError, 0, 'f', 3));
                    if (m_eqStatusLabel) {
                        m_eqStatusLabel->setText(tr("EQ solution updated"));
                        Ui::setState(m_eqStatusLabel, "ok");
                    }
                });

        // Connect special tracking signals
        connect(m_astroController, &DwarfAstroController::specialTrackingStarted, this, [this](int index) {
            m_trackSunButton->setEnabled(false);
            m_trackMoonButton->setEnabled(false);
            m_stopSpecialTrackingButton->setEnabled(true);
            
            QString target = (index == 0) ? tr("Sun") : tr("Moon");
            m_calibrationStatusLabel->setText(tr("Tracking %1...").arg(target));
            Ui::setState(m_calibrationStatusLabel, "ok");
        });
        connect(m_astroController, &DwarfAstroController::specialTrackingStopped, this, [this]() {
            m_trackSunButton->setEnabled(true);
            m_trackMoonButton->setEnabled(true);
            m_stopSpecialTrackingButton->setEnabled(false);
            
            m_calibrationStatusLabel->setText(tr("Tracking stopped"));
            Ui::setState(m_calibrationStatusLabel, "muted");
        });

        m_astroController->getDarkFrameList();
    }
}

double AstroNavigationPanel::latitude() const {
    return m_latitudeSpin ? m_latitudeSpin->value() : 0.0;
}

double AstroNavigationPanel::longitude() const {
    return m_longitudeSpin ? m_longitudeSpin->value() : 0.0;
}

void AstroNavigationPanel::startDarkFrameCapture() {
    if (!m_astroController || !m_cameraController || !m_captureDarksButton ||
        !m_darkFramesSpin || !m_astroExposureSlider || !m_astroGainSlider) {
        return;
    }

    const int requestedCount = m_darkFramesSpin->value();
    if (requestedCount <= 0) {
        if (m_calibrationFramesStatusLabel) {
            m_calibrationFramesStatusLabel->setText(
                tr("Set the dark-frame count above zero"));
            Ui::setState(m_calibrationFramesStatusLabel, "warn");
        }
        return;
    }

    const auto &exp = astroExposureOptions(false);
    const auto &gain = astroGainOptions(false);
    const int exposureUiIndex = m_astroExposureSlider->value();
    const int gainUiIndex = m_astroGainSlider->value();
    const int exposureIndex =
        (exposureUiIndex >= 0 && exposureUiIndex < exp.size())
            ? exp.at(exposureUiIndex).first
            : 0;
    const int gainIndex =
        (gainUiIndex >= 0 && gainUiIndex < gain.size())
            ? gain.at(gainUiIndex).first
            : 0;
    const int gainValue =
        (gainUiIndex >= 0 && gainUiIndex < gain.size())
            ? gain.at(gainUiIndex).second
            : 0;

    m_isCapturingDarkFrames = true;
    m_requestedDarkFrameCount = requestedCount;
    m_captureDarksButton->setText(tr("Stop Capture"));
    if (m_calibrationFramesStatusLabel) {
        m_calibrationFramesStatusLabel->setText(tr("Preparing dark capture..."));
        Ui::setState(m_calibrationFramesStatusLabel, "info");
    }

    m_cameraController->setExposureMode(DwarfCameraController::CameraKind::Tele, 1);
    m_cameraController->setExposureIndex(DwarfCameraController::CameraKind::Tele,
                                         exposureIndex);
    m_cameraController->setGainIndex(DwarfCameraController::CameraKind::Tele,
                                     gainValue);

    QTimer::singleShot(300, this, [this, exposureIndex, gainIndex, requestedCount]() {
        if (!m_isCapturingDarkFrames || !m_astroController)
            return;

        if (m_calibrationFramesStatusLabel) {
            m_calibrationFramesStatusLabel->setText(
                tr("Activating Astro mode for dark capture..."));
        }
        m_astroController->goLive();

        QTimer::singleShot(1500, this,
                           [this, exposureIndex, gainIndex, requestedCount]() {
                               if (!m_isCapturingDarkFrames || !m_astroController)
                                   return;

                               if (m_calibrationFramesStatusLabel) {
                                   m_calibrationFramesStatusLabel->setText(
                                       tr("Starting dark capture..."));
                               }
                               m_astroController->captureDarkFrameWithParams(
                                   exposureIndex, gainIndex, 0, requestedCount);
                           });
    });
}

void AstroNavigationPanel::stopDarkFrameCapture() {
    if (!m_isCapturingDarkFrames)
        return;

    m_isCapturingDarkFrames = false;
    if (m_captureDarksButton) {
        m_captureDarksButton->setText(tr("Capture Darks"));
        m_captureDarksButton->setEnabled(
            !m_isStacking && (!m_useDarkFramesCheck || m_useDarkFramesCheck->isChecked()));
    }
    if (m_calibrationFramesStatusLabel) {
        m_calibrationFramesStatusLabel->setText(tr("Dark capture stopped"));
        Ui::setState(m_calibrationFramesStatusLabel, "muted");
    }
    if (m_astroController) {
        m_astroController->stopCaptureDarkFrame();
        m_astroController->getDarkFrameList();
    }
}

void AstroNavigationPanel::startEqSolving() {
    if (!m_astroController)
        return;

    m_isEqSolving = true;
    if (m_eqStartButton)
        m_eqStartButton->setEnabled(false);
    if (m_eqStopButton)
        m_eqStopButton->setEnabled(true);
    if (m_eqStatusLabel) {
        m_eqStatusLabel->setText(tr("Starting EQ solve..."));
        Ui::setState(m_eqStatusLabel, "info");
    }

    m_astroController->goLive();
    QTimer::singleShot(1000, this, [this]() {
        if (!m_isEqSolving || !m_astroController)
            return;
        m_astroController->startEqSolving(longitude(), latitude());
    });
}

void AstroNavigationPanel::stopEqSolving() {
    m_isEqSolving = false;
    if (m_eqStartButton)
        m_eqStartButton->setEnabled(true);
    if (m_eqStopButton)
        m_eqStopButton->setEnabled(false);
    if (m_eqStatusLabel) {
        m_eqStatusLabel->setText(tr("EQ solve stopped"));
        Ui::setState(m_eqStatusLabel, "muted");
    }
    if (m_astroController)
        m_astroController->stopEqSolving();
}

double AstroNavigationPanel::altitude() const {
    return m_altitudeSpin ? m_altitudeSpin->value() : 0.0;
}

void AstroNavigationPanel::setLocation(double latitude, double longitude) {
    m_latitudeSpin->setValue(latitude);
    m_longitudeSpin->setValue(longitude);
    m_starMap->setLocation(latitude, longitude);
}

void AstroNavigationPanel::setTelescopePointing(double ra, double dec) {
    m_starMap->setTelescopePointing(ra, dec);
    m_lx200Server->setCurrentPosition(ra, dec);
}

void AstroNavigationPanel::onObjectSelected(const CelestialObject &obj) {
    m_selectedObject = obj;
    
    QString name = obj.commonName.isEmpty() ? obj.name : obj.commonName;
    m_selectedObjectLabel->setText(name);
    
    QString info;
    info += QString("Type: %1\n").arg(obj.type);
    info += QString("RA: %1°  Dec: %2°\n").arg(obj.ra, 0, 'f', 2).arg(obj.dec, 0, 'f', 2);
    info += QString("Magnitude: %1\n").arg(obj.magnitude, 0, 'f', 1);
    if (obj.isVisible) {
        info += QString("Altitude: %1°  Azimuth: %2°\n").arg(obj.altitude, 0, 'f', 1).arg(obj.azimuth, 0, 'f', 1);
    } else {
        info += "Currently below horizon";
    }
    if (!obj.constellation.isEmpty()) {
        info += QString("Constellation: %1").arg(obj.constellation);
    }
    
    m_objectInfoLabel->setText(info);
    m_gotoButton->setEnabled(obj.isVisible);
}

void AstroNavigationPanel::onObjectDoubleClicked(const CelestialObject &obj) {
    if (obj.isVisible) {
        gotoObject(obj);
    }
}

void AstroNavigationPanel::onGotoClicked() {
    if (m_selectedObject.isVisible) {
        gotoObject(m_selectedObject);
    }
}

void AstroNavigationPanel::onStopGotoClicked() {
    if (m_astroController) {
        qDebug() << "Stopping GOTO...";
        ++m_calibrationRun;
        m_astroController->stopGoto();
        m_gotoButton->setEnabled(true);
        m_gotoButton->setText(tr("GOTO"));
        m_stopGotoButton->setEnabled(false);

        m_hasPendingGoto = false;
        m_pendingGotoRetryCount = 0;
        m_pendingGotoWaitingCalibration = false;
    }
}

void AstroNavigationPanel::onCalibrateClicked() {
    if (!m_astroController) {
        qWarning() << "No astro controller set, cannot calibrate";
        return;
    }
    
    // Ensure "Astro Mode" is active on the device before starting calibration.
    // This triggers the necessary internal state for plate solving.
    m_astroController->goLive();
    
    m_calibrateButton->setEnabled(false);
    m_calibrateButton->setText(tr("Calibrating..."));
    if (m_cancelCalibrationButton)
        m_cancelCalibrationButton->setEnabled(true);
    m_calibrationStatusLabel->setText(tr("Starting..."));
    Ui::setState(m_calibrationStatusLabel, "info");
    
    // Increase delay to ensure Astro mode (goLive) is fully initialized.
    // Error -11501 suggests the device needs more time to transition.
    const int run = ++m_calibrationRun;
    QTimer::singleShot(1500, this, [this, run]() {
        if (m_astroController && run == m_calibrationRun) {
            m_astroController->startCalibration();
            if (m_calibrationTimeoutTimer)
                m_calibrationTimeoutTimer->start(20000); // 20s timeout
        }
    });
}

void AstroNavigationPanel::onCancelCalibrationClicked() {
    if (!m_astroController)
        return;

    qDebug() << "Stopping calibration...";
    // Drop delayed starts, retries and a GOTO waiting for this calibration
    ++m_calibrationRun;
    m_hasPendingGoto = false;
    m_pendingGotoRetryCount = 0;
    m_pendingGotoWaitingCalibration = false;
    m_gotoButton->setEnabled(true);
    m_gotoButton->setText(tr("GOTO"));
    m_stopGotoButton->setEnabled(false);
    m_astroController->stopCalibration();
    
    // Fallback: also send stop GOTO, as calibration is often part of a GOTO process
    m_astroController->stopGoto();
    
    if (m_calibrationTimeoutTimer)
        m_calibrationTimeoutTimer->stop();
    
    // Update UI immediately for better responsiveness
    m_calibrateButton->setEnabled(true);
    m_calibrateButton->setText(tr("Calibrate"));
    if (m_cancelCalibrationButton)
        m_cancelCalibrationButton->setEnabled(false);
    m_calibrationStatusLabel->setText(tr("Stopping..."));
    Ui::setState(m_calibrationStatusLabel, "muted");
}

void AstroNavigationPanel::gotoObject(const CelestialObject &obj) {
    qDebug() << "GOTO:" << obj.name << "RA:" << obj.ra << "Dec:" << obj.dec;
    emit gotoRequested(obj.ra, obj.dec);
    
    if (!m_astroController) {
        qWarning() << "No astro controller set, cannot perform GOTO";
        return;
    }
    
    // Determine object type and send appropriate command
    QString displayName = obj.commonName.isEmpty() ? obj.name : obj.commonName;
    
    // Check if it's a solar system object (planets, sun, moon)
    // Solar system indices: 1=Mercury, 2=Venus, 3=Mars, 4=Jupiter, 5=Saturn, 6=Uranus, 7=Neptune, 8=Moon, 9=Sun
    static const QMap<QString, int> solarSystemObjects = {
        {"Sun", 9}, {"Moon", 8}, {"Mercury", 1}, {"Venus", 2}, {"Mars", 3},
        {"Jupiter", 4}, {"Saturn", 5}, {"Uranus", 6}, {"Neptune", 7}
    };

    const bool isSolarSystemTarget = solarSystemObjects.contains(obj.name);
    const int solarSystemIndex = isSolarSystemTarget ? solarSystemObjects.value(obj.name) : -1;

    m_hasPendingGoto = true;
    m_pendingGotoRetryCount = 0;
    m_pendingGotoWaitingCalibration = false;
    m_pendingGotoRa = obj.ra;
    m_pendingGotoDec = obj.dec;
    m_pendingGotoIsSolarSystem = isSolarSystemTarget;
    m_pendingGotoSolarSystemIndex = solarSystemIndex;
    m_pendingGotoDisplayName = displayName;

    startPendingGoto(1500);
}

void AstroNavigationPanel::startPendingGoto(int delayMs) {
    if (!m_astroController || !m_hasPendingGoto)
        return;

    m_astroController->goLive();

    if (m_cameraController) {
        m_cameraController->openCamera(DwarfCameraController::CameraKind::Tele, true, 0);
        m_cameraController->openCamera(DwarfCameraController::CameraKind::Wide, false, 0);
    }

    m_pendingGotoWaitingCalibration = true;
    const int run = ++m_calibrationRun;
    QTimer::singleShot(delayMs, this, [this, run]() {
        if (!m_astroController || !m_hasPendingGoto || run != m_calibrationRun)
            return;

        if (!m_pendingGotoWaitingCalibration)
            return;

        m_astroController->startCalibration();
        if (m_calibrationTimeoutTimer)
            m_calibrationTimeoutTimer->start(25000);
    });
}

void AstroNavigationPanel::sendPendingGotoNow() {
    if (!m_astroController || !m_hasPendingGoto)
        return;

    if (m_pendingGotoIsSolarSystem) {
        m_astroController->oneClickGotoSolarSystem(m_pendingGotoSolarSystemIndex, longitude(), latitude(), m_pendingGotoDisplayName);
    } else {
        m_astroController->oneClickGotoDSO(m_pendingGotoRa, m_pendingGotoDec, m_pendingGotoDisplayName);
    }
}

void AstroNavigationPanel::onSearchTextChanged(const QString &text) {
    m_searchResults->clear();

    if (!m_catalogLoaded) {
        m_searchStatusLabel->setText(tr("Star catalog not found. Search disabled."));
        return;
    }
    
    if (text.length() < 2) {
        m_searchStatusLabel->setText("");
        return;
    }
    
    auto results = m_starMap->searchObjects(text, 20);
    m_searchStatusLabel->setText(tr("Found %1 objects").arg(results.size()));
    
    for (const auto &obj : results) {
        QString displayName = obj.commonName.isEmpty() ? obj.name : obj.commonName;
        QString itemText = QString("%1 (mag %2)").arg(displayName).arg(obj.magnitude, 0, 'f', 1);
        
        auto *item = new QListWidgetItem(itemText);
        item->setData(Qt::UserRole, obj.ra);
        item->setData(Qt::UserRole + 1, obj.dec);
        item->setData(Qt::UserRole + 2, obj.name);
        m_searchResults->addItem(item);
    }
}

void AstroNavigationPanel::onSearchResultClicked(QListWidgetItem *item) {
    QString name = item->data(Qt::UserRole + 2).toString();
    m_starMap->selectObjectByName(name);
}

void AstroNavigationPanel::onSearchResultDoubleClicked(QListWidgetItem *item) {
    QString name = item->data(Qt::UserRole + 2).toString();
    
    // First select the object on the map
    m_starMap->selectObjectByName(name);
    
    // Then GOTO if the object is visible
    if (m_selectedObject.isVisible) {
        gotoObject(m_selectedObject);
    } else {
        // Object not in our catalog with full info, create a minimal one
        CelestialObject obj;
        obj.ra = item->data(Qt::UserRole).toDouble();
        obj.dec = item->data(Qt::UserRole + 1).toDouble();
        obj.name = name;
        obj.isVisible = true;
        gotoObject(obj);
    }
}

void AstroNavigationPanel::updateVisibleObjectsList() {
    m_visibleObjectsList->clear();
    
    auto visible = m_starMap->getVisibleObjects(15.0); // Min 15° altitude
    
    // Sort by magnitude (brightest first)
    std::sort(visible.begin(), visible.end(), [](const CelestialObject &a, const CelestialObject &b) {
        return a.magnitude < b.magnitude;
    });
    
    // Limit to top 50
    int count = qMin(visible.size(), 50);
    for (int i = 0; i < count; ++i) {
        const auto &obj = visible[i];
        QString displayName = obj.commonName.isEmpty() ? obj.name : obj.commonName;
        QString itemText = QString("%1 - Alt: %2° (mag %3)")
            .arg(displayName)
            .arg(obj.altitude, 0, 'f', 0)
            .arg(obj.magnitude, 0, 'f', 1);
        
        auto *item = new QListWidgetItem(itemText);
        item->setData(Qt::UserRole, obj.ra);
        item->setData(Qt::UserRole + 1, obj.dec);
        item->setData(Qt::UserRole + 2, obj.name);
        m_visibleObjectsList->addItem(item);
    }
}

void AstroNavigationPanel::onStartStackingClicked() {
    if (!m_astroController) {
        qWarning() << "No AstroController set!";
        return;
    }
    if (!m_cameraController) {
        qWarning() << "No CameraController set!";
        return;
    }
    
    const bool wideStacking = useWideStacking();
    const DwarfCameraController::CameraKind stackCamera =
        wideStacking ? DwarfCameraController::CameraKind::Wide
                     : DwarfCameraController::CameraKind::Tele;

    m_isStacking = true;
    m_currentFrame = 0;
    m_totalFrames = m_numFramesSpin->value();
    m_rejectedFrames = 0;
    
    m_startStackingButton->setEnabled(false);
    m_stopStackingButton->setEnabled(true);
    if (m_stackingSourceCombo)
        m_stackingSourceCombo->setEnabled(false);
    m_numFramesSpin->setEnabled(false);
    m_astroExposureSlider->setEnabled(false);
    m_astroGainSlider->setEnabled(false);
    
    m_stackingProgress->setRange(0, m_totalFrames);
    m_stackingProgress->setValue(0);
    m_stackingStatusLabel->setText(tr("Starting..."));
    
    m_stackingElapsed.start();
    m_stackingTimer->start(100); // Update UI every 100ms
    
    const int exposureUiIndex = m_astroExposureSlider->value();
    const int gainUiIndex = m_astroGainSlider->value();

    const auto &exp = astroExposureOptions(wideStacking);
    const auto &gain = astroGainOptions(wideStacking);

    const int exposureIndex = (exposureUiIndex >= 0 && exposureUiIndex < exp.size())
        ? exp.at(exposureUiIndex).first
        : 0;
    const int gainIndex = (gainUiIndex >= 0 && gainUiIndex < gain.size())
        ? gain.at(gainUiIndex).first
        : 0;
    const int gainValue =
        (gainUiIndex >= 0 && gainUiIndex < gain.size())
            ? gain.at(gainUiIndex).second
            : 0;
    
    // STEP 1: Set camera parameters BEFORE starting stacking
    // The DWARF II requires exposure/gain to be set via camera API first
    qDebug() << "Setting camera params for stacking: exposure index=" << exposureIndex 
             << "gain index=" << gainIndex;
    m_stackingStatusLabel->setText(
        wideStacking ? tr("Preparing wide camera...") : tr("Preparing camera..."));
    m_cameraController->setExposureMode(stackCamera, 1);  // Manual mode
    m_cameraController->setExposureIndex(stackCamera, exposureIndex);
    m_cameraController->setGainIndex(stackCamera, gainValue);
    
    emit stackingStarted(m_totalFrames, exposureIndex);
    
    // STEP 2: Wait 300ms for camera params to apply, then activate Astro mode
    QTimer::singleShot(300, this, [this, wideStacking]() {
        if (!m_isStacking) return; // User cancelled
        
        m_stackingStatusLabel->setText(tr("Activating Astro mode..."));
        qDebug() << "=== STEP 2: Activating Astro mode (Go Live)...";
        m_astroController->goLive();
        
        // STEP 3: Wait 1500ms for Go Live to activate, then start stacking
        QTimer::singleShot(1500, this, [this, wideStacking]() {
            if (!m_isStacking) return; // User cancelled
            
            m_stackingStatusLabel->setText(tr("Starting stacking..."));
            qDebug() << "=== STEP 3: Starting live stacking:" << m_totalFrames << "frames, useDarks:" << m_useDarkFramesCheck->isChecked();
            if (wideStacking) {
                m_astroController->startWideLiveStacking(false);
            } else {
                m_astroController->startLiveStacking(m_useDarkFramesCheck->isChecked());
            }
        });
    });
}

void AstroNavigationPanel::onStopStackingClicked() {
    m_isStacking = false;
    m_stackingTimer->stop();
    
    m_startStackingButton->setEnabled(true);
    m_stopStackingButton->setEnabled(false);
    if (m_stackingSourceCombo)
        m_stackingSourceCombo->setEnabled(true);
    m_numFramesSpin->setEnabled(true);
    m_astroExposureSlider->setEnabled(true);
    m_astroGainSlider->setEnabled(true);
    
    m_stackingStatusLabel->setText(tr("Stopped"));
    
    // Stop stacking via AstroController
    if (m_astroController) {
        if (useWideStacking())
            m_astroController->stopWideLiveStacking();
        else
            m_astroController->stopLiveStacking();
    }
    
    updateStackingSourceUi();
    emit stackingStopped();
}

void AstroNavigationPanel::updateStackingProgress() {
    if (!m_isStacking) return;
    
    // Update elapsed time
    if (m_stackingElapsed.isValid()) {
        qint64 elapsed = m_stackingElapsed.elapsed();
        int hours = elapsed / 3600000;
        int mins = (elapsed % 3600000) / 60000;
        int secs = (elapsed % 60000) / 1000;
        m_elapsedTimeLabel->setText(QString("%1:%2:%3")
            .arg(hours, 2, 10, QChar('0'))
            .arg(mins, 2, 10, QChar('0'))
            .arg(secs, 2, 10, QChar('0')));
    }
    
    // Update labels and progress bar
    if (m_totalFrames > 0) {
        m_frameCountLabel->setText(QString("%1 / %2").arg(m_currentFrame).arg(m_totalFrames));
        m_stackingProgress->setRange(0, m_totalFrames);
    } else {
        m_frameCountLabel->setText(QString("%1 / ∞").arg(m_currentFrame));
        m_stackingProgress->setRange(0, 0); // Indeterminate or just show current vs nothing
    }
    
    m_rejectedFramesLabel->setText(QString::number(m_rejectedFrames));
    m_stackingProgress->setValue(m_currentFrame);
    
    if (m_totalFrames > 0 && m_currentFrame >= m_totalFrames) {
        m_stackingStatusLabel->setText(tr("Complete!"));
        onStopStackingClicked();
    } else {
        int state = m_astroController ? m_astroController->stackingState() : 0;
        if (state == 1) {
            m_stackingStatusLabel->setText(tr("Capturing frame %1...").arg(m_currentFrame + 1));
        } else if (state == 2) {
            m_stackingStatusLabel->setText(tr("Stacking frame %1...").arg(m_currentFrame));
        }
    }
}

void AstroNavigationPanel::refreshStackingUI() {
    if (!m_astroController) return;

    int current, total, stacked, rejected;
    m_astroController->getStackingProgress(current, total, stacked, rejected);
    
    m_isStacking = m_astroController->isStacking();
    m_currentFrame = stacked;
    m_totalFrames = total;
    m_rejectedFrames = rejected;

    if (m_isStacking) {
        const bool wideStacking = useWideStacking();
        m_startStackingButton->setEnabled(false);
        m_stopStackingButton->setEnabled(true);
        if (m_stackingSourceCombo)
            m_stackingSourceCombo->setEnabled(false);
        m_numFramesSpin->setEnabled(false);
        m_astroExposureSlider->setEnabled(false);
        m_astroGainSlider->setEnabled(false);
        
        m_useDarkFramesCheck->setEnabled(false);
        m_captureDarksButton->setEnabled(false);
        m_captureFlatsButton->setEnabled(false);
        m_captureBiasButton->setEnabled(false);
        
        m_stackingProgress->setRange(0, m_totalFrames > 0 ? m_totalFrames : 100);
        m_stackingProgress->setValue(m_currentFrame);
        
        int expIndex, gainIndex, binIndex;
        m_astroController->getStackingSettings(expIndex, gainIndex, binIndex);
        
        if (expIndex != -1) {
            const auto &expValues = astroExposureOptions(wideStacking);
            for (int i = 0; i < expValues.size(); ++i) {
                if (expValues[i].first == expIndex) {
                    m_astroExposureSlider->setValue(i);
                    m_astroExposureValueLabel->setText(formatExposureValue(i));
                    break;
                }
            }
        }
        
        if (gainIndex != -1) {
            const auto &gainValues = astroGainOptions(wideStacking);
            for (int i = 0; i < gainValues.size(); ++i) {
                if (gainValues[i].first == gainIndex) {
                    m_astroGainSlider->setValue(i);
                    m_astroGainValueLabel->setText(formatGainValue(i));
                    break;
                }
            }
        }
        
        int state = m_astroController->stackingState();
        if (state == 1) {
            m_stackingStatusLabel->setText(tr("Capturing..."));
        } else if (state == 2) {
            m_stackingStatusLabel->setText(tr("Stacking..."));
        } else {
            m_stackingStatusLabel->setText(tr("Active"));
        }
        
        m_frameCountLabel->setText(QString("%1 / %2").arg(m_currentFrame).arg(m_totalFrames));
        m_rejectedFramesLabel->setText(QString::number(m_rejectedFrames));
        
        // Ensure timer and elapsed tracking are active
        if (!m_stackingElapsed.isValid()) {
            m_stackingElapsed.start();
        }
        if (!m_stackingTimer->isActive()) {
            m_stackingTimer->start(100);
        }
    } else {
        m_startStackingButton->setEnabled(true);
        m_stopStackingButton->setEnabled(false);
        if (m_stackingSourceCombo)
            m_stackingSourceCombo->setEnabled(true);
        m_numFramesSpin->setEnabled(true);
        m_astroExposureSlider->setEnabled(true);
        m_astroGainSlider->setEnabled(true);
        
        m_useDarkFramesCheck->setEnabled(true);
        m_captureDarksButton->setEnabled(!m_isCapturingDarkFrames &&
                                         m_useDarkFramesCheck->isChecked());
        m_captureFlatsButton->setEnabled(false);
        m_captureBiasButton->setEnabled(false);
        
        m_stackingStatusLabel->setText(tr("Idle"));
        updateStackingSourceUi();
    }
}

void AstroNavigationPanel::onMagnitudeLimitChanged(double value) {
    m_starMap->setMagnitudeLimit(value);
}

void AstroNavigationPanel::onShowConstellationsToggled(bool checked) {
    m_starMap->setShowConstellations(checked);
}

void AstroNavigationPanel::onShowGridToggled(bool checked) {
    m_starMap->setShowGrid(checked);
}

void AstroNavigationPanel::onShowLabelsToggled(bool checked) {
    m_starMap->setShowLabels(checked);
}

void AstroNavigationPanel::onAutoLocationClicked() {
    m_autoLocationButton->setEnabled(false);
    m_locationStatusLabel->setText(tr("Detecting location..."));
    Ui::setState(m_locationStatusLabel, "info");
    
    // Use ip-api.com for GeoIP location (free, no API key required)
    auto *manager = new QNetworkAccessManager(this);
    connect(manager, &QNetworkAccessManager::finished, this, [this, manager](QNetworkReply *reply) {
        manager->deleteLater();
        m_autoLocationButton->setEnabled(true);
        
        if (reply->error() != QNetworkReply::NoError) {
            m_locationStatusLabel->setText(tr("Failed: %1").arg(reply->errorString()));
            Ui::setState(m_locationStatusLabel, "error");
            reply->deleteLater();
            return;
        }
        
        QByteArray data = reply->readAll();
        reply->deleteLater();
        
        QJsonDocument doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) {
            m_locationStatusLabel->setText(tr("Invalid response"));
            Ui::setState(m_locationStatusLabel, "error");
            return;
        }
        
        onLocationReceived(doc.object());
    });
    
    // ip-api.com returns: lat, lon, city, country, etc.
    QNetworkRequest request(QUrl("http://ip-api.com/json/?fields=status,message,lat,lon,city,country"));
    request.setHeader(QNetworkRequest::UserAgentHeader, "zwergii/1.0");
    manager->get(request);
}

void AstroNavigationPanel::onLocationReceived(const QJsonObject &location) {
    QString status = location["status"].toString();
    
    if (status != "success") {
        QString message = location["message"].toString();
        m_locationStatusLabel->setText(tr("Failed: %1").arg(message));
        Ui::setState(m_locationStatusLabel, "error");
        return;
    }
    
    double lat = location["lat"].toDouble();
    double lon = location["lon"].toDouble();
    QString city = location["city"].toString();
    QString country = location["country"].toString();
    
    // Update spin boxes
    m_latitudeSpin->setValue(lat);
    m_longitudeSpin->setValue(lon);
    
    // Apply to star map
    m_starMap->setLocation(lat, lon);
    
    // Update status
    QString locationStr = city.isEmpty() ? country : QString("%1, %2").arg(city, country);
    m_locationStatusLabel->setText(tr("Detected: %1").arg(locationStr));
    Ui::setState(m_locationStatusLabel, "ok");
    
    qDebug() << "Auto-detected location:" << lat << lon << "-" << locationStr;
}

void AstroNavigationPanel::setClientMode(bool enabled) {
    bool controlsEnabled = !enabled;
    if (m_gotoButton) m_gotoButton->setEnabled(controlsEnabled);
    if (m_stopGotoButton) m_stopGotoButton->setEnabled(controlsEnabled);
    if (m_calibrateButton) m_calibrateButton->setEnabled(controlsEnabled);
    if (m_cancelCalibrationButton) m_cancelCalibrationButton->setEnabled(controlsEnabled);
    if (m_radecGotoButton) m_radecGotoButton->setEnabled(controlsEnabled);
    if (m_trackSunButton) m_trackSunButton->setEnabled(controlsEnabled);
    if (m_trackMoonButton) m_trackMoonButton->setEnabled(controlsEnabled);
    if (m_stopSpecialTrackingButton) m_stopSpecialTrackingButton->setEnabled(controlsEnabled);
    if (m_startStackingButton) m_startStackingButton->setEnabled(controlsEnabled);
    if (m_stackingSourceCombo) m_stackingSourceCombo->setEnabled(controlsEnabled && !m_isStacking);
    if (m_captureDarksButton) {
        m_captureDarksButton->setEnabled(controlsEnabled && !m_isStacking &&
                                         !m_isCapturingDarkFrames &&
                                         (!m_useDarkFramesCheck || m_useDarkFramesCheck->isChecked()));
    }
    if (m_captureFlatsButton) m_captureFlatsButton->setEnabled(false);
    if (m_captureBiasButton) m_captureBiasButton->setEnabled(false);
    
    // Additional stacking settings
    if (m_numFramesSpin) m_numFramesSpin->setEnabled(controlsEnabled);
    if (m_astroExposureSlider) m_astroExposureSlider->setEnabled(controlsEnabled);
    if (m_astroGainSlider) m_astroGainSlider->setEnabled(controlsEnabled);
    if (m_useDarkFramesCheck) m_useDarkFramesCheck->setEnabled(controlsEnabled);
    if (m_darkFramesSpin) m_darkFramesSpin->setEnabled(controlsEnabled && (m_useDarkFramesCheck && m_useDarkFramesCheck->isChecked()));
    if (m_flatFramesSpin) m_flatFramesSpin->setEnabled(false);
    if (m_biasFramesSpin) m_biasFramesSpin->setEnabled(false);
    if (m_eqStartButton) m_eqStartButton->setEnabled(controlsEnabled && !m_isEqSolving);
    if (m_eqStopButton) m_eqStopButton->setEnabled(controlsEnabled && m_isEqSolving);
}

void AstroNavigationPanel::onLx200EnableToggled(bool enabled) {
    if (enabled) {
        quint16 port = static_cast<quint16>(m_lx200PortSpin->value());
        m_lx200Server->setLocation(m_latitudeSpin->value(), m_longitudeSpin->value());
        if (!m_lx200Server->start(port)) {
            m_lx200EnableCheck->setChecked(false);
        }
    } else {
        m_lx200Server->stop();
    }
}

void AstroNavigationPanel::onLx200PortChanged(int port) {
    Q_UNUSED(port);
    // Port change only takes effect on next server start
    // If server is running, user needs to restart it
    if (m_lx200Server->isRunning()) {
        m_lx200StatusLabel->setText(tr("Restart server to apply new port"));
        Ui::setState(m_lx200StatusLabel, "warn");
    }
}

void AstroNavigationPanel::loadSettings() {
    AppConfig *cfg = AppConfig::instance();

    // Display settings
    if (m_magnitudeLimitSpin) {
        double mag = cfg->getValue("astro", "magnitude_limit", 6.0).toDouble();
        m_magnitudeLimitSpin->blockSignals(true);
        m_magnitudeLimitSpin->setValue(mag);
        m_magnitudeLimitSpin->blockSignals(false);
        if (m_starMap)
            m_starMap->setMagnitudeLimit(mag);
    }

    if (m_showConstellationsCheck) {
        bool v = cfg->getValue("astro", "show_constellations", true).toBool();
        m_showConstellationsCheck->blockSignals(true);
        m_showConstellationsCheck->setChecked(v);
        m_showConstellationsCheck->blockSignals(false);
        if (m_starMap)
            m_starMap->setShowConstellations(v);
    }

    if (m_showGridCheck) {
        bool v = cfg->getValue("astro", "show_grid", false).toBool();
        m_showGridCheck->blockSignals(true);
        m_showGridCheck->setChecked(v);
        m_showGridCheck->blockSignals(false);
        if (m_starMap)
            m_starMap->setShowGrid(v);
    }

    if (m_showLabelsCheck) {
        bool v = cfg->getValue("astro", "show_labels", true).toBool();
        m_showLabelsCheck->blockSignals(true);
        m_showLabelsCheck->setChecked(v);
        m_showLabelsCheck->blockSignals(false);
        if (m_starMap)
            m_starMap->setShowLabels(v);
    }

    // Location settings
    if (m_latitudeSpin) {
        double lat = cfg->getValue("astro", "latitude", m_latitudeSpin->value()).toDouble();
        m_latitudeSpin->blockSignals(true);
        m_latitudeSpin->setValue(lat);
        m_latitudeSpin->blockSignals(false);
    }

    if (m_longitudeSpin) {
        double lon = cfg->getValue("astro", "longitude", m_longitudeSpin->value()).toDouble();
        m_longitudeSpin->blockSignals(true);
        m_longitudeSpin->setValue(lon);
        m_longitudeSpin->blockSignals(false);
    }

    if (m_altitudeSpin) {
        double alt = cfg->getValue("astro", "altitude", m_altitudeSpin->value()).toDouble();
        m_altitudeSpin->blockSignals(true);
        m_altitudeSpin->setValue(alt);
        m_altitudeSpin->blockSignals(false);
    }

    // Stacking settings
    if (m_stackingSourceCombo) {
        const QString source =
            cfg->getValue("astro", "stacking_source", QStringLiteral("tele")).toString();
        const int index = m_stackingSourceCombo->findData(source);
        m_stackingSourceCombo->blockSignals(true);
        m_stackingSourceCombo->setCurrentIndex(index >= 0 ? index : 0);
        m_stackingSourceCombo->blockSignals(false);
    }

    if (m_numFramesSpin) {
        int frames = cfg->getValue("astro", "num_frames", m_numFramesSpin->value()).toInt();
        m_numFramesSpin->blockSignals(true);
        m_numFramesSpin->setValue(frames);
        m_numFramesSpin->blockSignals(false);
    }

    if (m_astroExposureSlider) {
        int expIndex = cfg->getValue("astro", "exposure_index", m_astroExposureSlider->value()).toInt();
        m_astroExposureSlider->blockSignals(true);
        m_astroExposureSlider->setValue(expIndex);
        m_astroExposureSlider->blockSignals(false);
        if (m_astroExposureValueLabel)
            m_astroExposureValueLabel->setText(formatExposureValue(expIndex));
    }

    if (m_astroGainSlider) {
        int gainIndex = cfg->getValue("astro", "gain_index", m_astroGainSlider->value()).toInt();
        gainIndex = qBound(m_astroGainSlider->minimum(), gainIndex, m_astroGainSlider->maximum());
        m_astroGainSlider->blockSignals(true);
        m_astroGainSlider->setValue(gainIndex);
        m_astroGainSlider->blockSignals(false);
        if (m_astroGainValueLabel)
            m_astroGainValueLabel->setText(formatGainValue(gainIndex));
    }

    // Dark frames
    if (m_useDarkFramesCheck) {
        bool useDarks = cfg->getValue("astro", "use_dark_frames", m_useDarkFramesCheck->isChecked()).toBool();
        m_useDarkFramesCheck->blockSignals(true);
        m_useDarkFramesCheck->setChecked(useDarks);
        m_useDarkFramesCheck->blockSignals(false);
    }

    if (m_darkFramesSpin) {
        int darkFrames = cfg->getValue("astro", "dark_frames_count", m_darkFramesSpin->value()).toInt();
        m_darkFramesSpin->blockSignals(true);
        m_darkFramesSpin->setValue(darkFrames);
        m_darkFramesSpin->blockSignals(false);
    }

    if (m_flatFramesSpin) {
        int flatFrames = cfg->getValue("astro", "flat_frames_count", m_flatFramesSpin->value()).toInt();
        m_flatFramesSpin->blockSignals(true);
        m_flatFramesSpin->setValue(flatFrames);
        m_flatFramesSpin->blockSignals(false);
    }

    if (m_biasFramesSpin) {
        int biasFrames = cfg->getValue("astro", "bias_frames_count", m_biasFramesSpin->value()).toInt();
        m_biasFramesSpin->blockSignals(true);
        m_biasFramesSpin->setValue(biasFrames);
        m_biasFramesSpin->blockSignals(false);
    }

    // LX200 settings
    if (m_lx200EnableCheck) {
        bool enabled = cfg->getValue("astro", "lx200_enabled", m_lx200EnableCheck->isChecked()).toBool();
        m_lx200EnableCheck->blockSignals(true);
        m_lx200EnableCheck->setChecked(enabled);
        m_lx200EnableCheck->blockSignals(false);
    }

    if (m_lx200PortSpin) {
        int port = cfg->getValue("astro", "lx200_port", m_lx200PortSpin->value()).toInt();
        m_lx200PortSpin->blockSignals(true);
        m_lx200PortSpin->setValue(port);
        m_lx200PortSpin->blockSignals(false);
    }

    updateStackingSourceUi();
    qDebug() << "[AstroNavigationPanel] Loaded settings";
}

void AstroNavigationPanel::saveSettings() {
    AppConfig *cfg = AppConfig::instance();

    // Display settings
    if (m_magnitudeLimitSpin) {
        cfg->setValue("astro", "magnitude_limit", m_magnitudeLimitSpin->value());
    }

    if (m_showConstellationsCheck) {
        cfg->setValue("astro", "show_constellations", m_showConstellationsCheck->isChecked());
    }

    if (m_showGridCheck) {
        cfg->setValue("astro", "show_grid", m_showGridCheck->isChecked());
    }

    if (m_showLabelsCheck) {
        cfg->setValue("astro", "show_labels", m_showLabelsCheck->isChecked());
    }
    
    // Location settings
    if (m_latitudeSpin) {
        cfg->setValue("astro", "latitude", m_latitudeSpin->value());
    }
    
    if (m_longitudeSpin) {
        cfg->setValue("astro", "longitude", m_longitudeSpin->value());
    }
    
    if (m_altitudeSpin) {
        cfg->setValue("astro", "altitude", m_altitudeSpin->value());
    }
    
    // Stacking settings
    if (m_stackingSourceCombo) {
        cfg->setValue("astro", "stacking_source",
                      m_stackingSourceCombo->currentData().toString());
    }

    if (m_numFramesSpin) {
        cfg->setValue("astro", "num_frames", m_numFramesSpin->value());
    }
    
    if (m_astroExposureSlider) {
        cfg->setValue("astro", "exposure_index", m_astroExposureSlider->value());
    }
    
    if (m_astroGainSlider) {
        cfg->setValue("astro", "gain_index", m_astroGainSlider->value());
    }
    
    // Dark frames
    if (m_useDarkFramesCheck) {
        cfg->setValue("astro", "use_dark_frames", m_useDarkFramesCheck->isChecked());
    }
    
    if (m_darkFramesSpin) {
        cfg->setValue("astro", "dark_frames_count", m_darkFramesSpin->value());
    }
    
    if (m_flatFramesSpin) {
        cfg->setValue("astro", "flat_frames_count", m_flatFramesSpin->value());
    }
    
    if (m_biasFramesSpin) {
        cfg->setValue("astro", "bias_frames_count", m_biasFramesSpin->value());
    }

    // LX200 settings
    if (m_lx200EnableCheck) {
        cfg->setValue("astro", "lx200_enabled", m_lx200EnableCheck->isChecked());
    }

    if (m_lx200PortSpin) {
        cfg->setValue("astro", "lx200_port", m_lx200PortSpin->value());
    }
    
    cfg->save();
    qDebug() << "[AstroNavigationPanel] Saved settings";
}
