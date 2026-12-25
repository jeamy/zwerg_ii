#include <QPushButton>
#include <QEventLoop>
#include <QCloseEvent>
#include <QLocale>
#include <QScrollArea>
#include "ui/UiBehaviour.h"
#include "MainWindow.h"
#include "AppConfig.h"
#include "net/DwarfAstroController.h"
#include "net/DwarfCameraController.h"
#include "net/DwarfFocusController.h"
#include "net/DwarfFinder.h"
#include "net/DwarfMessageDispatcher.h"
#include "net/DwarfSystemController.h"
#include "net/DwarfTrackingController.h"
#include "net/DwarfWebSocketClient.h"
#include "net/DwarfPanoramaController.h"
#include "net/DwarfHttpClient.h"
#include "net/DwarfFtpDownloader.h"
#include "net/DwarfMtpClient.h"
#include "net/DwarfMjpegStream.h"
#include "net/DwarfMjpegView.h"
#include "net/DwarfMotorController.h"
#include "ui/AstroNavigationPanel.h"
#include "ui/CameraSettingsPanel.h"
#include "ui/MotorControlPanel.h"
#include "ui/HelpWindow.h"
#include "ui/ParametersOverlayPanel.h"
#include "ui/MediaLightbox.h"
#include "ui/RawDownloadDialog.h"
#include "ui/StarMapWidget.h"
#include "ui/TrackingOverlayWidget.h"
#include <QButtonGroup>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListView>
#include <QMessageBox>
#include <QPixmap>
#include <QSignalBlocker>
#include <QPainter>
#include <QPen>
#include <QSpinBox>
#include <QStandardPaths>
#include <functional>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QTimeZone>
#include <QVBoxLayout>
#include <QVector>
#include <cmath>

namespace {
class PanoramaGridOverlayWidget : public QWidget {
public:
  explicit PanoramaGridOverlayWidget(QWidget *parent = nullptr) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
  }

  void setGrid(int rows, int cols) {
    m_rows = rows;
    m_cols = cols;
    update();
  }

  int rows() const { return m_rows; }
  int cols() const { return m_cols; }

  void setOnGridSelected(std::function<void(int, int)> cb) { m_onGridSelected = std::move(cb); }

protected:
  QRect effectiveImageRect() const {
    const auto *view = qobject_cast<const DwarfMjpegView *>(parentWidget());
    if (!view)
      return rect();
    const QRect r = view->imageRect();
    return r.isValid() ? r : rect();
  }

  void paintEvent(QPaintEvent *event) override {
    Q_UNUSED(event);
    if (m_rows <= 0 || m_cols <= 0)
      return;

    const QRect imgRect = effectiveImageRect();
    const int w = imgRect.width();
    const int h = imgRect.height();
    if (w <= 2 || h <= 2)
      return;

    const qreal cellW = static_cast<qreal>(w) / static_cast<qreal>(MAX_COLS);
    const qreal cellH = static_cast<qreal>(h) / static_cast<qreal>(MAX_ROWS);

    const qreal selW = cellW * m_cols;
    const qreal selH = cellH * m_rows;
    const QPointF center(imgRect.center().x(), imgRect.center().y());
    QRectF selRect(center.x() - selW / 2.0, center.y() - selH / 2.0, selW, selH);
    selRect = selRect.intersected(QRectF(imgRect));

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    QPen pen(QColor(174, 216, 60));
    pen.setWidth(1);
    p.setPen(pen);

    p.drawRect(selRect);

    for (int c = 1; c < m_cols; ++c) {
      const qreal x = selRect.left() + c * cellW;
      p.drawLine(QPointF(x, selRect.top()), QPointF(x, selRect.bottom()));
    }
    for (int r = 1; r < m_rows; ++r) {
      const qreal y = selRect.top() + r * cellH;
      p.drawLine(QPointF(selRect.left(), y), QPointF(selRect.right(), y));
    }

    if (m_dragging) {
      QPen dragPen(QColor(174, 216, 60, 180));
      dragPen.setStyle(Qt::DashLine);
      p.setPen(dragPen);
      p.drawRect(m_dragRect.normalized());
    }
  }

  void resizeEvent(QResizeEvent *event) override {
    QWidget::resizeEvent(event);
    update();
  }

  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() != Qt::LeftButton)
      return;
    m_dragging = true;
    const QRect imgRect = effectiveImageRect();
    m_dragCenter = imgRect.center();
    m_dragRect = QRect(m_dragCenter, m_dragCenter);
    update();
  }

  void mouseMoveEvent(QMouseEvent *event) override {
    if (!m_dragging)
      return;

    const QRect imgRect = effectiveImageRect();
    const QPoint p = event->pos();
    const int dx = std::abs(p.x() - m_dragCenter.x());
    const int dy = std::abs(p.y() - m_dragCenter.y());
    QRect r(m_dragCenter.x() - dx, m_dragCenter.y() - dy, dx * 2, dy * 2);
    m_dragRect = r.intersected(imgRect);
    update();
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event->button() != Qt::LeftButton)
      return;
    if (!m_dragging)
      return;

    m_dragging = false;

    const QRect imgRect = effectiveImageRect();
    QRect rect = m_dragRect.normalized().intersected(imgRect);
    if (rect.width() < 4 || rect.height() < 4) {
      update();
      return;
    }

    const qreal cellW = static_cast<qreal>(imgRect.width()) / static_cast<qreal>(MAX_COLS);
    const qreal cellH = static_cast<qreal>(imgRect.height()) / static_cast<qreal>(MAX_ROWS);
    if (cellW <= 0.0 || cellH <= 0.0) {
      update();
      return;
    }

    int cols = static_cast<int>(qRound(rect.width() / cellW));
    int rows = static_cast<int>(qRound(rect.height() / cellH));
    cols = qBound(MIN_COLS, cols, MAX_COLS);
    rows = qBound(MIN_ROWS, rows, MAX_ROWS);

    m_cols = cols;
    m_rows = rows;
    if (m_onGridSelected)
      m_onGridSelected(m_rows, m_cols);
    update();
  }

private:
  static constexpr int MIN_ROWS = 3;
  static constexpr int MAX_ROWS = 30;
  static constexpr int MIN_COLS = 3;
  static constexpr int MAX_COLS = 60;

  int m_rows = 3;
  int m_cols = 3;
  bool m_dragging = false;
  QPoint m_dragCenter;
  QRect m_dragRect;

  std::function<void(int, int)> m_onGridSelected;
};

static bool stringLooksRelevant(const QString &s) {
  const QString v = s.toLower();
  return v.contains(QStringLiteral("panorama")) || v.contains(QStringLiteral("pano")) ||
         v.contains(QStringLiteral("grid")) || v.contains(QStringLiteral("rows")) ||
         v.contains(QStringLiteral("cols")) || v.contains(QStringLiteral("column")) ||
         v.contains(QStringLiteral("row"));
}

static void collectRelevantJsonHints(const QJsonValue &v, const QString &path,
                                    QVector<QString> &out) {
  if (v.isObject()) {
    const QJsonObject obj = v.toObject();

    bool objectRelevant = false;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
      if (stringLooksRelevant(it.key())) {
        objectRelevant = true;
        break;
      }
      if (it.value().isString() && stringLooksRelevant(it.value().toString())) {
        objectRelevant = true;
        break;
      }
    }

    if (objectRelevant && obj.contains(QStringLiteral("id"))) {
      const QJsonValue idVal = obj.value(QStringLiteral("id"));
      if (idVal.isDouble()) {
        out.push_back(QStringLiteral("%1.id=%2").arg(path).arg(idVal.toInt()));
      } else if (idVal.isString()) {
        out.push_back(QStringLiteral("%1.id=%2").arg(path).arg(idVal.toString()));
      }
    }

    for (auto it = obj.begin(); it != obj.end(); ++it) {
      collectRelevantJsonHints(it.value(), path + QStringLiteral("/") + it.key(), out);
    }
    return;
  }

  if (v.isArray()) {
    const QJsonArray arr = v.toArray();
    for (int i = 0; i < arr.size(); ++i) {
      collectRelevantJsonHints(arr.at(i), path + QStringLiteral("[") + QString::number(i) +
                                       QStringLiteral("]"),
                               out);
    }
    return;
  }

  if (v.isString()) {
    const QString s = v.toString();
    if (stringLooksRelevant(s)) {
      out.push_back(QStringLiteral("%1=%2").arg(path).arg(s.left(120)));
    }
    return;
  }
}

static void logParamsConfigPanoramaHints(const QJsonDocument &doc,
                                        const QString &sourceTag) {
  QVector<QString> hints;
  collectRelevantJsonHints(doc.isArray() ? QJsonValue(doc.array())
                                        : QJsonValue(doc.object()),
                           QStringLiteral("$"), hints);
  if (hints.isEmpty()) {
    qWarning() << "[MainWindow] params_config" << sourceTag
               << "no panorama/grid hints found";
    return;
  }

  qWarning() << "[MainWindow] params_config" << sourceTag
             << "panorama/grid hints (first" << qMin(50, hints.size()) << ")";
  const int limit = qMin(50, hints.size());
  for (int i = 0; i < limit; ++i) {
    qWarning() << "[MainWindow] params_config" << sourceTag << hints[i];
  }
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_wsClient(nullptr), m_dispatcher(nullptr),
      m_scanCancelled(false), m_cameraController(nullptr),
      m_motorController(nullptr), m_focusController(nullptr),
      m_astroController(nullptr), m_panoramaController(nullptr),
      m_finder(nullptr), m_httpClient(nullptr), m_openGalleryButton(nullptr),
      m_mediaTabs(nullptr), m_mediaPhotoList(nullptr), m_mediaVideoList(nullptr),
      m_mediaBurstList(nullptr), m_mediaAstroList(nullptr),
      m_mediaPanoList(nullptr), m_downloadDirEdit(nullptr),
      m_changeDownloadDirButton(nullptr), m_ftpDownloader(nullptr),
      m_mtpClient(nullptr),
      m_thumbnailsLoading(0) {
  m_mainStreamView = nullptr;
  m_pipContainer = nullptr;

  m_recordTimer = new QTimer(this);
  m_recordTimer->setInterval(500);
  connect(m_recordTimer, &QTimer::timeout, this, [this]() {
    // UI timer label is handled inside CameraSettingsPanel; keep this timer for
    // any future MainWindow-level use.
    (void)this;
  });

  m_teleStream = new DwarfMjpegStream(this);
  m_wideStream = new DwarfMjpegStream(this);
  m_astroController = new DwarfAstroController(this);
  m_panoramaController = new DwarfPanoramaController(this);
  m_finder = new DwarfFinder(this);
  connect(m_finder, &DwarfFinder::deviceFound, this,
          &MainWindow::onDeviceFound);
  connect(m_finder, &DwarfFinder::scanFinished, this,
          &MainWindow::onScanFinished);
  connect(m_finder, &DwarfFinder::scanProgress, this,
          &MainWindow::onScanProgress);

  m_dispatcher = new DwarfMessageDispatcher(this);
  connect(m_dispatcher, &DwarfMessageDispatcher::cameraTeleMessage, this,
          &MainWindow::onCameraTeleMessage);
  connect(m_dispatcher, &DwarfMessageDispatcher::cameraWideMessage, this,
          &MainWindow::onCameraWideMessage);

  // Core controllers used by UI overlays.
  m_cameraController = new DwarfCameraController(this);
  m_motorController = new DwarfMotorController(this);
  m_focusController = new DwarfFocusController(this);
  m_systemController = new DwarfSystemController(this);
  m_trackingController = new DwarfTrackingController(this);

  if (m_astroController) {
    connect(m_dispatcher, &DwarfMessageDispatcher::astroMessage, m_astroController,
            &DwarfAstroController::handleAstroMessage);
    connect(m_dispatcher, &DwarfMessageDispatcher::notifyMessage, m_astroController,
            &DwarfAstroController::handleNotification);

    // Update System Info in SET tab
    connect(m_astroController, &DwarfAstroController::batteryChanged, this, [this](int percent) {
        if (m_batteryLabel) {
            m_batteryLabel->setText(QString("%1%").arg(percent));
            Ui::setState(m_batteryLabel, "");
        }
    });
    connect(m_astroController, &DwarfAstroController::sdCardInfoReceived, this, [this](float total, float free) {
        if (m_sdSpaceLabel) {
            m_sdSpaceLabel->setText(tr("%1 GB free of %2 GB").arg(free).arg(total));
            Ui::setState(m_sdSpaceLabel, "");
        }
    });
  }

  if (m_cameraController) {
    connect(m_cameraController, &DwarfCameraController::photoCaptureFinished,
            this, &MainWindow::onPhotoCaptureFinished);
    connect(m_cameraController, &DwarfCameraController::recordFinished, this,
            &MainWindow::onRecordFinished);
    connect(m_dispatcher, &DwarfMessageDispatcher::notifyMessage,
            m_cameraController, &DwarfCameraController::handleNotification);
    connect(m_dispatcher, &DwarfMessageDispatcher::panoramaUiMessage,
            m_cameraController, &DwarfCameraController::handleShootingMessage);
  }

  if (m_motorController) {
    connect(m_motorController, &DwarfMotorController::statusMessage, this,
            [this](const QString &message) {
              statusBar()->showMessage(message, 3000);
            });
  }

  if (m_panoramaController) {
    connect(m_dispatcher, &DwarfMessageDispatcher::panoramaMessage, m_panoramaController,
            &DwarfPanoramaController::handlePanoramaMessage);
    connect(m_dispatcher, &DwarfMessageDispatcher::notifyMessage, m_panoramaController,
            &DwarfPanoramaController::handleNotification);
    connect(m_dispatcher, &DwarfMessageDispatcher::panoramaUiMessage, m_panoramaController,
            &DwarfPanoramaController::handlePanoramaUiMessage);
  }

  if (m_focusController) {
    connect(m_dispatcher, &DwarfMessageDispatcher::focusMessage,
            m_focusController, &DwarfFocusController::handleFocusMessage);
    connect(m_dispatcher, &DwarfMessageDispatcher::notifyMessage,
            m_focusController, &DwarfFocusController::handleNotification);
    connect(m_focusController, &DwarfFocusController::statusMessage, this,
            [this](const QString &message) {
              statusBar()->showMessage(message, 3000);
            });
    connect(m_focusController, &DwarfFocusController::errorOccurred, this,
            [this](const QString &message) {
              statusBar()->showMessage(message, 5000);
            });
  }

  if (m_systemController) {
    connect(m_dispatcher, &DwarfMessageDispatcher::systemMessage,
            m_systemController, &DwarfSystemController::handleSystemMessage);
    connect(m_dispatcher, &DwarfMessageDispatcher::rgbPowerMessage,
            m_systemController, &DwarfSystemController::handleRgbPowerMessage);
    connect(m_dispatcher, &DwarfMessageDispatcher::notifyMessage,
            m_systemController, &DwarfSystemController::handleNotification);

    connect(m_systemController, &DwarfSystemController::statusMessage, this,
            [this](const QString &message) {
              if (m_systemControlStatusLabel)
                m_systemControlStatusLabel->setText(message);
              statusBar()->showMessage(message, 4000);
            });
    connect(m_systemController, &DwarfSystemController::errorOccurred, this,
            [this](const QString &message) {
              if (m_systemControlStatusLabel)
                m_systemControlStatusLabel->setText(message);
              statusBar()->showMessage(message, 5000);
            });
    connect(m_systemController, &DwarfSystemController::timezoneChanged, this,
            [this](const QString &timezone) {
              if (m_timezoneEdit)
                m_timezoneEdit->setText(timezone);
            });
    connect(m_systemController, &DwarfSystemController::mtpModeChanged, this,
            [this](bool enabled) {
              if (!m_mtpModeCheck)
                return;
              const QSignalBlocker blocker(m_mtpModeCheck);
              m_mtpModeCheck->setChecked(enabled);
            });
    connect(m_systemController, &DwarfSystemController::cpuModeChanged, this,
            [this](int mode) {
              if (!m_cpuModeCombo)
                return;
              const QSignalBlocker blocker(m_cpuModeCombo);
              m_cpuModeCombo->setCurrentIndex(qBound(0, mode, 1));
            });
    connect(m_systemController, &DwarfSystemController::rgbStateChanged, this,
            [this](bool enabled) {
              if (!m_rgbLightCheck)
                return;
              const QSignalBlocker blocker(m_rgbLightCheck);
              m_rgbLightCheck->setChecked(enabled);
            });
    connect(m_systemController,
            &DwarfSystemController::powerIndicatorStateChanged, this,
            [this](bool enabled) {
              if (!m_powerIndicatorCheck)
                return;
              const QSignalBlocker blocker(m_powerIndicatorCheck);
              m_powerIndicatorCheck->setChecked(enabled);
            });
    connect(m_systemController, &DwarfSystemController::poweringOff, this,
            [this]() {
              if (m_systemControlStatusLabel)
                m_systemControlStatusLabel->setText(
                    tr("Shutdown in progress..."));
            });
    connect(m_systemController, &DwarfSystemController::rebooting, this,
            [this]() {
              if (m_systemControlStatusLabel)
                m_systemControlStatusLabel->setText(
                    tr("Reboot in progress..."));
            });
    connect(m_systemController, &DwarfSystemController::poweredOff, this,
            [this]() {
              if (m_systemControlStatusLabel)
                m_systemControlStatusLabel->setText(tr("Device powered off"));
              statusBar()->showMessage(tr("DWARF II powered off"), 5000);
            });
  }

  if (m_trackingController) {
    connect(m_dispatcher, &DwarfMessageDispatcher::trackMessage,
            m_trackingController, &DwarfTrackingController::handleTrackMessage);
    connect(m_dispatcher, &DwarfMessageDispatcher::notifyMessage,
            m_trackingController, &DwarfTrackingController::handleNotification);

    connect(m_trackingController, &DwarfTrackingController::statusMessage, this,
            [this](const QString &message) {
              if (m_trackingStatusLabel)
                m_trackingStatusLabel->setText(message);
              statusBar()->showMessage(message, 4000);
            });
    connect(m_trackingController, &DwarfTrackingController::errorOccurred, this,
            [this](const QString &message) {
              if (m_trackingStatusLabel)
                m_trackingStatusLabel->setText(message);
              statusBar()->showMessage(message, 5000);
            });

    auto syncTrackingBoxes = [this]() {
      if (!m_trackingOverlay || !m_trackingController)
        return;

      QVector<TrackingOverlayWidget::TrackBox> boxes;
      const QRect currentRect = m_trackingController->currentTrackRect();
      if (currentRect.isValid()) {
        TrackingOverlayWidget::TrackBox box;
        box.rect = currentRect;
        box.id = m_trackingController->currentTrackId();
        boxes.push_back(box);
      }

      const auto multi = m_trackingController->multiTrackResults();
      for (const auto &result : multi) {
        TrackingOverlayWidget::TrackBox box;
        box.rect = result.rect;
        box.id = result.id;
        boxes.push_back(box);
      }
      m_trackingOverlay->setTrackBoxes(boxes);
    };

    connect(m_trackingController, &DwarfTrackingController::trackResultChanged,
            this, syncTrackingBoxes);
    connect(m_trackingController,
            &DwarfTrackingController::multiTrackResultsChanged, this,
            syncTrackingBoxes);
    connect(m_trackingController, &DwarfTrackingController::trackStopped, this,
            [this]() {
              if (m_trackingOverlay)
                m_trackingOverlay->setTrackBoxes({});
            });
    connect(m_trackingController, &DwarfTrackingController::sentryStateChanged,
            this, [this](int state) {
              if (!m_trackingSentryButton)
                return;
              const QSignalBlocker blocker(m_trackingSentryButton);
              m_trackingSentryButton->setChecked(state != 0 && state != 4);
            });
    connect(m_trackingController, &DwarfTrackingController::ufoStateChanged,
            this, [this](int state) {
              if (!m_trackingUfoButton)
                return;
              const QSignalBlocker blocker(m_trackingUfoButton);
              m_trackingUfoButton->setChecked(state != 0 && state != 4);
            });
  }

  // Load application configuration BEFORE building UI panels, because setupUi()
  // constructs panels that call loadSettings()/saveSettings().
  AppConfig::instance()->load();

  setupUi();
  loadSettings();

  // Persist defaults after the UI has been built and populated.
  // This ensures config.json always contains all keys, even if the user never
  // touches a control.
  saveSettings();
}

void MainWindow::ensureHttpClientForCurrentIp() {
  QString ip = m_ipInput ? m_ipInput->text().trimmed() : QString();
  if (ip.isEmpty())
    return;

  if (m_httpClient && m_httpClientIp != ip) {
    qWarning() << "[MainWindow] HTTP client IP changed from" << m_httpClientIp << "to" << ip << "recreating HTTP client";
    m_httpClient->deleteLater();
    m_httpClient = nullptr;
    m_httpClientIp.clear();
  }

  if (m_httpClient)
    return;

  m_httpClient = new DwarfHttpClient(ip, this);
  m_httpClientIp = ip;
  connect(m_httpClient, &DwarfHttpClient::mediaListReceived, this,
          &MainWindow::onMediaListReceived);
  connect(m_httpClient, &DwarfHttpClient::deviceInfoReceived, this,
          [this](const QString &name, int freeGB, int totalGB) {
            if (!name.isEmpty()) {
              setCurrentDeviceName(name);
              AppConfig *cfg = AppConfig::instance();
              cfg->setValue("connection", "last_device_name",
                            m_currentDeviceName);
              cfg->save();
            }
            if (m_sdSpaceLabel && totalGB > 0) {
              m_sdSpaceLabel->setText(
                  tr("%1 GB free of %2 GB").arg(freeGB).arg(totalGB));
              Ui::setState(m_sdSpaceLabel, "");
            }
          });
  connect(m_httpClient, &DwarfHttpClient::firmwareVersionReceived, this,
          [this](const QString &version) {
            if (m_firmwareLabel)
              m_firmwareLabel->setText(version);
          });
  connect(m_httpClient, &DwarfHttpClient::defaultParamsConfigReceived, this,
          &MainWindow::onDefaultParamsConfigReceived);
  connect(m_httpClient, &DwarfHttpClient::deviceSettingChanged, this,
          [this](int mode, const QString &appliedValue) {
            if (mode == DwarfHttpClient::ChangeName) {
              setCurrentDeviceName(appliedValue);
              AppConfig *cfg = AppConfig::instance();
              cfg->setValue("connection", "last_device_name", m_currentDeviceName);
              cfg->save();
              if (m_newDeviceNameEdit)
                m_newDeviceNameEdit->clear();
              setDeviceHttpStatus(
                  tr("Device name updated to %1").arg(appliedValue));
            } else {
              if (m_oldDevicePasswordEdit)
                m_oldDevicePasswordEdit->clear();
              if (m_newDevicePasswordEdit)
                m_newDevicePasswordEdit->clear();
              setDeviceHttpStatus(tr("Device password updated"));
            }
          });
  connect(m_httpClient, &DwarfHttpClient::deviceSettingError, this,
          [this](int mode, const QString &error) {
            const QString prefix = mode == DwarfHttpClient::ChangeName
                                       ? tr("Device name")
                                       : tr("Device password");
            setDeviceHttpStatus(tr("%1 update failed: %2").arg(prefix, error));
          });
  connect(m_httpClient, &DwarfHttpClient::firmwareUploadFinished, this,
          [this](const QString &, bool success, int code,
                 const QString &message) {
            const QString text =
                success ? tr("Firmware upload accepted: %1").arg(message)
                        : tr("Firmware upload failed (%1): %2")
                              .arg(code)
                              .arg(message);
            setDeviceHttpStatus(text);
          });

  if (m_mainVideoWidget && m_panoGridOverlay) {
    m_panoGridOverlay->setGeometry(m_mainVideoWidget->rect());
    if (m_panoGridOverlay->isVisible())
      m_panoGridOverlay->raise();
  }
  connect(m_httpClient, &DwarfHttpClient::errorOccurred, this,
          &MainWindow::onMediaListError);
}

void MainWindow::setCurrentDeviceName(const QString &name) {
  m_currentDeviceName = name.trimmed();
  if (m_currentDeviceNameLabel) {
    m_currentDeviceNameLabel->setText(m_currentDeviceName.isEmpty()
                                          ? tr("Unknown")
                                          : m_currentDeviceName);
  }
  if (m_newDeviceNameEdit) {
    m_newDeviceNameEdit->setPlaceholderText(
        m_currentDeviceName.isEmpty() ? tr("Enter new device name")
                                      : m_currentDeviceName);
  }
}

void MainWindow::setDeviceHttpStatus(const QString &text) {
  if (m_deviceHttpStatusLabel)
    m_deviceHttpStatusLabel->setText(text);
}

void MainWindow::setCaptureStatusTextAllPanels(const QString &text) {
  if (m_cameraSettingsPanel)
    m_cameraSettingsPanel->setCaptureStatusText(text);
  if (m_paramsOverlay)
    m_paramsOverlay->setCaptureStatusText(text);
}

static void setCapturePreviewAllPanels(CameraSettingsPanel *mainPanel,
                                       ParametersOverlayPanel *overlay,
                                       const QPixmap &pixmap) {
  if (mainPanel)
    mainPanel->setCapturePreview(pixmap);
  if (overlay)
    overlay->setCapturePreview(pixmap);
}

static void clearCapturePreviewAllPanels(CameraSettingsPanel *mainPanel,
                                         ParametersOverlayPanel *overlay) {
  if (mainPanel)
    mainPanel->clearCapturePreview();
  if (overlay)
    overlay->clearCapturePreview();
}

void MainWindow::onPhotoCaptureFinished(DwarfCameraController::CameraKind kind,
                                        bool success, int code,
                                        const QString &fileName) {
  Q_UNUSED(code);
  Q_UNUSED(fileName);

  if (!success)
    return;

  clearCapturePreviewAllPanels(m_cameraSettingsPanel, m_paramsOverlay);

  // Trigger a media refresh to obtain the latest filename.
  // mediaType: 1=photo
  m_pendingCaptureLookup.active = true;
  m_pendingCaptureLookup.expectedMediaType = 1;
  m_pendingCaptureLookup.expectedKind = kind;
  m_pendingCaptureLookup.prefix = tr("Photo saved:");
  m_pendingCaptureLookup.thumbnailPath.clear();
  m_pendingCaptureLookup.attempts = 0;

  ensureHttpClientForCurrentIp();
  if (m_httpClient)
    m_httpClient->fetchMediaList();
}

void MainWindow::onRecordFinished(DwarfCameraController::CameraKind kind,
                                  bool recording, bool success, int code) {
  Q_UNUSED(code);
  if (!success)
    return;

  // Only after STOP was confirmed (recording=false) we can resolve the filename.
  if (kind != DwarfCameraController::CameraKind::Tele)
    return;
  if (recording)
    return;

  m_pendingCaptureLookup.active = true;
  m_pendingCaptureLookup.expectedMediaType = 2; // video
  m_pendingCaptureLookup.expectedKind = DwarfCameraController::CameraKind::Tele;
  m_pendingCaptureLookup.prefix = tr("Video saved:");

  ensureHttpClientForCurrentIp();
  if (m_httpClient)
    m_httpClient->fetchMediaList();
}

void MainWindow::updateStatusStyle(const char *statusKey) {
  if (!m_statusLabel)
    return;
  m_statusLabel->setProperty("status", statusKey);
  m_statusLabel->style()->unpolish(m_statusLabel);
  m_statusLabel->style()->polish(m_statusLabel);
  m_statusLabel->update();
  if (m_topStatusLabel) {
    m_topStatusLabel->setText(m_statusLabel->text());
    Ui::setStyleProperty(m_topStatusLabel, "status", statusKey);
  }
}

void MainWindow::updateCameraStreamViews() {
  if (!m_mainStreamView || !m_pipContainer)
    return;

  const bool mainIsTele = (m_mainStream == CameraStream::Tele);

  if (mainIsTele) {
    m_streamNameOverlay->setText(tr("Live Stream (TELE)"));
    // m_pipStreamView->setText(tr("WIDE")); // No text on PiP, video covers it
  } else {
    m_streamNameOverlay->setText(tr("Live Stream (WIDE)"));
    // m_pipStreamView->setText(tr("TELE"));
  }

  // Sync camera settings panel with stream view
  if (m_cameraSettingsPanel) {
    auto mode = mainIsTele ? CameraSettingsPanel::CameraMode::Tele
                           : CameraSettingsPanel::CameraMode::Wide;
    if (m_cameraSettingsPanel->cameraMode() != mode) {
      m_cameraSettingsPanel->setCameraMode(mode);
    }

    if (m_paramsOverlay)
      m_paramsOverlay->setCameraMode(mode);
  }

  // Ensure overlays stay on top
  m_streamNameOverlay->raise();
  if (m_pipContainer)
    m_pipContainer->raise();

  updateStreamRouting();
}

void MainWindow::updateStreamRouting() {
  if (!m_teleStream || !m_wideStream || !m_mainVideoWidget || !m_pipVideoWidget)
    return;

  const bool mainIsTele = (m_mainStream == CameraStream::Tele);
  qWarning() << "[MainWindow] updateStreamRouting: mainIsTele=" << mainIsTele;
  if (mainIsTele) {
    m_mainVideoWidget->setSourceImage(&m_teleStream->currentFrame());
    m_pipVideoWidget->setSourceImage(&m_wideStream->currentFrame());
  } else {
    m_mainVideoWidget->setSourceImage(&m_wideStream->currentFrame());
    m_pipVideoWidget->setSourceImage(&m_teleStream->currentFrame());
  }

  updatePanoramaGridOverlayTarget();
}

void MainWindow::updatePanoramaGridOverlayTarget() {
  if (!m_panoGridOverlay || !m_mainVideoWidget || !m_pipVideoWidget)
    return;

  QWidget *wideWidget = (m_mainStream == CameraStream::Wide)
                            ? static_cast<QWidget *>(m_mainVideoWidget)
                            : static_cast<QWidget *>(m_pipVideoWidget);

  if (m_panoGridOverlay->parentWidget() != wideWidget)
    m_panoGridOverlay->setParent(wideWidget);

  m_panoGridOverlay->setGeometry(wideWidget->rect());
  if (m_panoGridOverlay->isVisible())
    m_panoGridOverlay->raise();
}

void MainWindow::onHelpClicked() {
  if (!m_helpWindow) {
    m_helpWindow = new HelpWindow(this);
  }
  m_helpWindow->show();
  m_helpWindow->raise();
  m_helpWindow->activateWindow();
}

void MainWindow::onGalleryOverlayRequested(bool enabled) {
  m_galleryOverlayEnabled = enabled;

  updateOverlayVisibility();

  if (!m_galleryOverlayContainer || !m_galleryTab)
    return;

  auto *overlayLayout = qobject_cast<QVBoxLayout *>(m_galleryOverlayContainer->layout());
  if (!overlayLayout) {
    overlayLayout = new QVBoxLayout(m_galleryOverlayContainer);
    overlayLayout->setContentsMargins(0, 0, 0, 0);
    overlayLayout->setSpacing(0);
  }

  if (enabled) {
    if (m_contentStack)
      m_contentStack->setVisible(false);

    if (m_contentStack) {
      m_contentStack->removeWidget(m_galleryTab);
    }

    m_galleryTab->setParent(m_galleryOverlayContainer);
    overlayLayout->addWidget(m_galleryTab);
    m_galleryTab->show();

    m_galleryOverlayContainer->setVisible(true);
    updateOverlayPositions();
    m_galleryOverlayContainer->raise();
    return;
  }

  // Restore
  overlayLayout->removeWidget(m_galleryTab);
  if (m_contentStack)
    m_galleryTab->setParent(m_contentStack);
  if (m_contentStack && m_contentStack->indexOf(m_galleryTab) < 0) {
    // Gallery is at index 4
    m_contentStack->insertWidget(4, m_galleryTab);
  }

  // Let QStackedWidget control visibility of non-current pages.
  m_galleryTab->setVisible(false);


  m_galleryOverlayContainer->setVisible(false);
  if (m_contentStack && !m_starMapOverlayEnabled)
    m_contentStack->setVisible(true);

  updateOverlayVisibility();
}

void MainWindow::updateSidebarForConnectionState(bool connected) {
  if (!m_sidebarGroup)
    return;

  bool isClient = m_wsClient && m_wsClient->isClientMode();

  // All sidebar buttons depend on connection, except SCAN (index 0) and SET (index 5)
  for (int idx = 0; idx <= 5; ++idx) {
    if (auto *btn = m_sidebarGroup->button(idx))
      btn->setVisible(connected || idx == 0 || idx == 5);
  }

  // Overlay toggle buttons are controlled in updateOverlayVisibility() based on
  // current tab and connection state. Here we only force-hide them when not
  // connected.
  if (!connected) {
    if (m_motorOverlayToggleButton)
      m_motorOverlayToggleButton->setVisible(false);
    if (m_paramsOverlayToggleButton)
      m_paramsOverlayToggleButton->setVisible(false);
    if (m_trackingOverlayToggleButton)
      m_trackingOverlayToggleButton->setVisible(false);
  }

  // Stream viewport should not be shown while disconnected.
  // Keep the container visible so the sidebar stays anchored left in the layout.
  // Hide only the actual stream widgets.
  if (m_mainStreamView)
    m_mainStreamView->setVisible(true);
  if (m_mainVideoWidget)
    m_mainVideoWidget->setVisible(connected);
  if (m_pipContainer)
    m_pipContainer->setVisible(connected);
  if (m_streamNameOverlay)
    m_streamNameOverlay->setVisible(connected);
  if (m_starMapOverlayContainer)
    m_starMapOverlayContainer->setVisible(connected ? m_starMapOverlayEnabled : false);
  if (m_galleryOverlayContainer)
    m_galleryOverlayContainer->setVisible(connected ? m_galleryOverlayEnabled : false);
  if (m_astroTabsOverlayContainer)
    m_astroTabsOverlayContainer->setVisible(false);

  if (!connected) {
    // Reset fullscreen overlays that would otherwise hide the stream view even
    // after a later reconnect.
    if (m_galleryOverlayEnabled)
      onGalleryOverlayRequested(false);
    if (m_starMapOverlayEnabled)
      onStarMapOverlayRequested(false);

    // After disconnect, sidebar buttons are hidden, so no need to switch tabs
    // (they're all invisible anyway)

    m_motorOverlayUserVisible = true;
    m_paramsOverlayUserVisible = true;
    if (m_motorOverlayToggleButton)
      m_motorOverlayToggleButton->setChecked(true);
    if (m_paramsOverlayToggleButton)
      m_paramsOverlayToggleButton->setChecked(true);
  }

  updateOverlayVisibility();
}

void MainWindow::onMotorSpeedSliderChanged(int value) {
  int idx = value;
  if (idx < 0)
    idx = 0;
  else if (idx > 4)
    idx = 4;
  static const double speedTable[5] = {0.1, 1.0, 5.0, 10.0, 30.0};
  double speed = speedTable[idx];
  if (m_motorSpeedValueLabel)
    m_motorSpeedValueLabel->setText(tr("%1 deg/s").arg(speed));
}

void MainWindow::startStreaming(const QString &ip) {
  if (!m_teleStream || !m_wideStream)
    return;

  qWarning() << "[MainWindow] startStreaming called for IP" << ip;

  // Start MJPEG streams immediately. Some firmware versions do not reliably
  // send OpenCamera ACKs, but the MJPEG endpoints are still available.
  const QUrl teleUrl(QStringLiteral("http://%1:8092/mainstream").arg(ip));
  const QUrl wideUrl(QStringLiteral("http://%1:8092/secondstream").arg(ip));
  m_teleStream->start(teleUrl);
  m_wideStream->start(wideUrl);
  updateStreamRouting();

  qDebug() << "Sending OpenCamera commands...";
  // Ensure camera is opened on both Tele and Wide before requesting RTSP
  if (m_cameraController) {
    m_cameraController->openCamera(DwarfCameraController::CameraKind::Tele,
                                   true, 0);
    m_cameraController->openCamera(DwarfCameraController::CameraKind::Wide,
                                   false, 0);
  } else {
    qWarning()
        << "[MainWindow] m_cameraController is null, cannot open cameras";
  }
  // RTSP players will be started in onCameraTeleMessage / onCameraWideMessage
}

void MainWindow::stopStreaming() {
  if (m_teleStream)
    m_teleStream->stop();
  if (m_wideStream)
    m_wideStream->stop();
}


void MainWindow::setupUi() {
  setWindowTitle(tr("DWARF II Controller"));
  resize(1280, 800);

  QWidget *centralWidget = new QWidget(this);
  setCentralWidget(centralWidget);
  // Top bar, then: navigation rail | page | video | inspector
  auto *rootLayout = new QVBoxLayout(centralWidget);
  rootLayout->setContentsMargins(0, 0, 0, 0);
  rootLayout->setSpacing(0);

  auto *topBar = new QWidget(centralWidget);
  topBar->setObjectName("topBar");
  topBar->setFixedHeight(34);
  auto *topLayout = new QHBoxLayout(topBar);
  topLayout->setContentsMargins(12, 0, 6, 0);
  topLayout->setSpacing(4);
  auto *appTitle = new QLabel(QStringLiteral("zwergII"), topBar);
  appTitle->setObjectName("appTitle");
  topLayout->addWidget(appTitle);
  m_topStatusLabel = new QLabel(tr("Disconnected"), topBar);
  m_topStatusLabel->setObjectName("topStatus");
  topLayout->addWidget(m_topStatusLabel);
  topLayout->addStretch(1);
  rootLayout->addWidget(topBar);

  auto *body = new QWidget(centralWidget);
  auto *mainLayout = new QHBoxLayout(body);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);
  rootLayout->addWidget(body, 1);

  // SIDEBAR
  m_sidebar = new QWidget(centralWidget);
  m_sidebar->setObjectName("sidebar");
  m_sidebar->setFixedWidth(58);
  QVBoxLayout *sidebarLayout = new QVBoxLayout(m_sidebar);
  sidebarLayout->setContentsMargins(0, 6, 0, 6);
  sidebarLayout->setSpacing(2);

  m_sidebarGroup = new QButtonGroup(this);
  auto addSidebarBtn = [&](const QString &iconPath, const QString &label, int index) {
    QToolButton *btn = new QToolButton(m_sidebar);
    btn->setCheckable(true);
    btn->setText(label);
    btn->setIcon(QIcon(iconPath));
    btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    btn->setFixedSize(58, 52);
    btn->setIconSize(QSize(22, 22));
    m_sidebarGroup->addButton(btn, index);
    sidebarLayout->addWidget(btn);
    connect(btn, &QToolButton::clicked, this, [this, index]() {
      const bool gallerySelected = (index == 4);
      const bool astroSelected = (index == 2);
      const bool panoSelected = (index == 3);
      const bool scanSelected = (index == 0);
      const bool setSelected = (index == 5);

      if (gallerySelected) {
        // Ensure other overlays are off before enabling Gallery overlay.
        onStarMapOverlayRequested(false);
        if (m_astroTabsOverlayContainer)
          m_astroTabsOverlayContainer->setVisible(false);
        onGalleryOverlayRequested(true);
        onOpenGalleryClicked();
        return;
      }

      onGalleryOverlayRequested(false);

      if (m_contentStack)
        m_contentStack->setCurrentIndex(index);

      if (panoSelected) {
        // Panorama mode should always operate on the Wide stream.
        m_mainStream = CameraStream::Wide;
        m_pipStream = CameraStream::Tele;
        updateCameraStreamViews();
      }

      updateOverlayVisibility();

      if (m_astroTabsOverlayContainer)
        m_astroTabsOverlayContainer->setVisible(astroSelected);

      if (astroSelected) {
        if (m_astroPanel) {
          m_astroPanel->setCurrentTabIndex(0);
        }
        onStarMapOverlayRequested(true);
      } else {
        onStarMapOverlayRequested(false);
      }
    });
  };

  addSidebarBtn(":/icons/icons/scan.svg", tr("SCAN"), 0);
  addSidebarBtn(":/icons/icons/camera.svg", tr("CAM"), 1);
  addSidebarBtn(":/icons/icons/astro.svg", tr("ASTRO"), 2);
  addSidebarBtn(":/icons/icons/panorama.svg", tr("PANO"), 3);
  addSidebarBtn(":/icons/icons/gallery.svg", tr("GAL"), 4);
  addSidebarBtn(":/icons/icons/settings.svg", tr("SET"), 5);

  // HELP BUTTON (at the top, above other buttons)
  QToolButton *helpBtn = new QToolButton(m_sidebar);
  helpBtn->setObjectName("helpButton");
  helpBtn->setIcon(QIcon(":/icons/icons/help.svg"));
  helpBtn->setToolTip(tr("Help / Hilfe"));
  helpBtn->setText(tr("HELP"));
  helpBtn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
  helpBtn->setFixedSize(58, 52);
  helpBtn->setIconSize(QSize(22, 22));
  sidebarLayout->insertWidget(0, helpBtn);
  connect(helpBtn, &QToolButton::clicked, this, &MainWindow::onHelpClicked);

  // Panel toggles live in the top bar
  auto addOverlayToggleBtn = [&](const QString &iconPath, const QString &toolTip) {
    QToolButton *btn = new QToolButton(topBar);
    btn->setObjectName("panelToggle");
    btn->setCheckable(true);
    btn->setChecked(true);
    btn->setIcon(QIcon(iconPath));
    btn->setToolTip(toolTip);
    btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    btn->setFixedSize(32, 30);
    btn->setIconSize(QSize(18, 18));
    topLayout->addWidget(btn);
    return btn;
  };

  m_motorOverlayToggleButton = addOverlayToggleBtn(
      ":/icons/icons/overlay_motor.svg", tr("Toggle Motor Control"));
  m_paramsOverlayToggleButton = addOverlayToggleBtn(
      ":/icons/icons/overlay_params.svg", tr("Toggle Parameters"));
  m_trackingOverlayToggleButton = addOverlayToggleBtn(
      ":/icons/icons/overlay_tracking.svg", tr("Toggle Tracking"));
  connect(m_trackingOverlayToggleButton, &QToolButton::toggled, this,
          [this](bool checked) {
            m_trackingOverlayUserVisible = checked;
            updateOverlayVisibility();
          });

  connect(m_motorOverlayToggleButton, &QToolButton::toggled, this,
          [this](bool checked) {
            m_motorOverlayUserVisible = checked;
            updateOverlayVisibility();
          });
  connect(m_paramsOverlayToggleButton, &QToolButton::toggled, this,
          [this](bool checked) {
            m_paramsOverlayUserVisible = checked;
            updateOverlayVisibility();
          });

  sidebarLayout->addStretch();
  sidebarLayout->insertWidget(0, helpBtn);
  mainLayout->addWidget(m_sidebar);

  // CENTRAL VIEWPORT (Camera Stream)
  m_mainStreamView = new QWidget(centralWidget);
  m_mainVideoWidget = new DwarfMjpegView(m_mainStreamView);
  m_mainVideoWidget->installEventFilter(this);
  QVBoxLayout *viewportLayout = new QVBoxLayout(m_mainStreamView);
  viewportLayout->setContentsMargins(0, 0, 0, 0);
  viewportLayout->addWidget(m_mainVideoWidget);

  // StarMap overlay (over stream)
  m_starMapOverlayContainer = new QWidget(centralWidget);
  m_starMapOverlayContainer->setObjectName("starMapOverlayContainer");
  m_starMapOverlayContainer->setVisible(false);
  QVBoxLayout *starMapOverlayLayout = new QVBoxLayout(m_starMapOverlayContainer);
  starMapOverlayLayout->setContentsMargins(0, 0, 0, 0);
  starMapOverlayLayout->setSpacing(0);

  // Gallery overlay (over stream)
  m_galleryOverlayContainer = new QWidget(centralWidget);
  m_galleryOverlayContainer->setObjectName("galleryOverlayContainer");
  m_galleryOverlayContainer->setVisible(false);
  auto *galleryOverlayLayout = new QVBoxLayout(m_galleryOverlayContainer);
  galleryOverlayLayout->setContentsMargins(0, 0, 0, 0);
  galleryOverlayLayout->setSpacing(0);

  // Astro tabs overlay (over stream)
  m_astroTabsOverlayContainer = new QWidget(centralWidget);
  m_astroTabsOverlayContainer->setVisible(false);
  auto *astroTabsOverlayLayout = new QVBoxLayout(m_astroTabsOverlayContainer);
  astroTabsOverlayLayout->setContentsMargins(0, 0, 0, 0);
  astroTabsOverlayLayout->setSpacing(0);

  // OVERLAYS ON MAIN VIDEO
  m_streamNameOverlay = new QLabel(m_mainVideoWidget);
  m_streamNameOverlay->setObjectName("streamNameOverlay");
  m_streamNameOverlay->move(10, 10);

  m_trackingOverlay = new TrackingOverlayWidget(m_mainVideoWidget);
  m_trackingOverlay->setGeometry(m_mainVideoWidget->rect());
  m_trackingOverlay->raise();

  m_pipContainer = new DraggablePiP(m_mainVideoWidget);
  m_pipContainer->setFixedSize(240, 135);
  m_pipContainer->move(10, 50);
  m_pipVideoWidget = new DwarfMjpegView(m_pipContainer);
  QVBoxLayout *pipLayout = new QVBoxLayout(m_pipContainer);
  pipLayout->setContentsMargins(0, 0, 0, 0);
  pipLayout->addWidget(m_pipVideoWidget);
  connect(m_pipContainer, &DraggablePiP::doubleClicked, this,
          &MainWindow::onPipStreamClicked);

  if (m_trackingOverlay) {
    connect(m_trackingOverlay, &TrackingOverlayWidget::selectionFinished, this,
            [this](const QRect &box) {
              if (!m_trackingController)
                return;
              if (m_trackingStatusLabel)
                m_trackingStatusLabel->setText(tr("Starting tracking..."));
              m_trackingController->startTrack(box);
            });
  }

  m_trackingControlOverlay = new QGroupBox(tr("Tracking"), centralWidget);
  m_trackingControlOverlay->setObjectName("trackingControlOverlay");
    auto *trackingLayout = new QVBoxLayout(m_trackingControlOverlay);
  trackingLayout->setContentsMargins(0, 8, 0, 4);
  trackingLayout->setSpacing(8);

  auto *trackingRow1 = new QWidget(m_trackingControlOverlay);
  auto *trackingRow1Layout = new QHBoxLayout(trackingRow1);
  trackingRow1Layout->setContentsMargins(0, 0, 0, 0);
  trackingRow1Layout->setSpacing(8);
  m_trackingSelectButton = new QPushButton(tr("Select Box"), trackingRow1);
  m_trackingStopButton = new QPushButton(tr("Stop"), trackingRow1);
  trackingRow1Layout->addWidget(m_trackingSelectButton, 1);
  trackingRow1Layout->addWidget(m_trackingStopButton, 1);
  trackingLayout->addWidget(trackingRow1);

  auto *trackingRow2 = new QWidget(m_trackingControlOverlay);
  auto *trackingRow2Layout = new QHBoxLayout(trackingRow2);
  trackingRow2Layout->setContentsMargins(0, 0, 0, 0);
  trackingRow2Layout->setSpacing(8);
  m_trackingSentryButton = new QPushButton(tr("Sentry"), trackingRow2);
  m_trackingUfoButton = new QPushButton(tr("UFO"), trackingRow2);
  m_trackingSentryButton->setCheckable(true);
  m_trackingUfoButton->setCheckable(true);
  trackingRow2Layout->addWidget(m_trackingSentryButton, 1);
  trackingRow2Layout->addWidget(m_trackingUfoButton, 1);
  trackingLayout->addWidget(trackingRow2);

  auto *sourceRow = new QWidget(m_trackingControlOverlay);
  auto *sourceLayout = new QHBoxLayout(sourceRow);
  sourceLayout->setContentsMargins(0, 0, 0, 0);
  sourceLayout->addWidget(new QLabel(tr("Source:"), sourceRow));
  m_trackingSourceCombo = new QComboBox(sourceRow);
  m_trackingSourceCombo->addItem(tr("Tele"), 0);
  m_trackingSourceCombo->addItem(tr("Wide"), 1);
  sourceLayout->addWidget(m_trackingSourceCombo, 1);
  trackingLayout->addWidget(sourceRow);

  auto *ufoModeRow = new QWidget(m_trackingControlOverlay);
  auto *ufoModeLayout = new QHBoxLayout(ufoModeRow);
  ufoModeLayout->setContentsMargins(0, 0, 0, 0);
  ufoModeLayout->addWidget(new QLabel(tr("UFO mode:"), ufoModeRow));
  m_trackingUfoModeCombo = new QComboBox(ufoModeRow);
  m_trackingUfoModeCombo->addItem(tr("Manual"), 0);
  m_trackingUfoModeCombo->addItem(tr("Auto"), 1);
  ufoModeLayout->addWidget(m_trackingUfoModeCombo, 1);
  trackingLayout->addWidget(ufoModeRow);

  auto *motRow = new QWidget(m_trackingControlOverlay);
  auto *motLayout = new QHBoxLayout(motRow);
  motLayout->setContentsMargins(0, 0, 0, 0);
  motLayout->setSpacing(8);
  m_trackingMotStartButton = new QPushButton(tr("Start MOT"), motRow);
  m_trackingTargetIdSpin = new QSpinBox(motRow);
  m_trackingTargetIdSpin->setRange(0, 99);
  m_trackingMotTrackButton = new QPushButton(tr("Track ID"), motRow);
  motLayout->addWidget(m_trackingMotStartButton);
  motLayout->addWidget(m_trackingTargetIdSpin);
  motLayout->addWidget(m_trackingMotTrackButton);
  trackingLayout->addWidget(motRow);

  m_trackingStatusLabel = new QLabel(tr("Idle"), m_trackingControlOverlay);
  m_trackingStatusLabel->setWordWrap(true);
  trackingLayout->addWidget(m_trackingStatusLabel);

  m_trackingControlOverlay->hide();
  m_trackingControlOverlay->raise();

  // Motor Control Overlay (draggable, top layer)
  // Parent is centralWidget so it can be dragged over other panels
  m_motorOverlay = new MotorControlPanel(centralWidget);
  m_motorOverlay->setMotorController(m_motorController);
  m_motorOverlay->setFocusController(m_focusController);
  m_motorOverlay->setFixedWidth(294);
  connect(m_motorOverlay, &MotorControlPanel::linkageModeChanged, this,
          [this](bool enabled) {
            m_dualCameraLinkageMode = enabled;
            statusBar()->showMessage(
                enabled ? tr("Dual-camera linkage: click on WIDE view")
                        : tr("Dual-camera linkage disabled"),
                3000);
          });
  // Initial position will be set by updateOverlayPositions
  m_motorOverlay->raise();
  m_motorOverlay->show();

  // Parameters Overlay (draggable, top layer)
  m_paramsOverlay = new ParametersOverlayPanel(centralWidget);
  m_paramsOverlay->setCameraController(m_cameraController);
  m_paramsOverlay->setFixedWidth(294);
  m_paramsOverlay->raise();
  m_paramsOverlay->show();

  // CONTENT PANELS
  m_contentStack = new QStackedWidget(this);
  m_contentStack->setFixedWidth(320);
  m_contentStack->setObjectName("contentStack");

  // 0: Connect/Scan Panel
  QWidget *connectTab = new QWidget();
  QVBoxLayout *cl = new QVBoxLayout(connectTab);
  m_statusLabel = new QLabel(tr("Disconnected"));
  m_statusLabel->setObjectName("connectionStatus");
  cl->addWidget(m_statusLabel);

  m_ipInput = new QLineEdit();
  m_ipInput->setPlaceholderText(tr("DWARF II IP"));
  m_ipInput->setText(QStringLiteral("192.168.8.223"));

  m_subnetInput = new QLineEdit();
  m_subnetInput->setPlaceholderText(tr("Subnet (e.g. 192.168.1)"));
  m_subnetInput->setText(QStringLiteral("192.168.8"));
  connect(m_subnetInput, &QLineEdit::textChanged, this,
          &MainWindow::onSubnetTextChanged);

  connect(m_ipInput, &QLineEdit::editingFinished, this, [this]() { saveSettings(); });
  connect(m_subnetInput, &QLineEdit::editingFinished, this, [this]() { saveSettings(); });

  QHBoxLayout *scanBtnLayout = new QHBoxLayout();
  m_scanButton = new QPushButton(QIcon(":/icons/icons/scan.svg"), tr("Scan Network"));
  m_cancelScanButton = new QPushButton(tr("Cancel Scan"));
  m_cancelScanButton->setEnabled(false);
  scanBtnLayout->addWidget(m_scanButton);
  scanBtnLayout->addWidget(m_cancelScanButton);

  connect(m_scanButton, &QPushButton::clicked, this, &MainWindow::onScanClicked);
  connect(m_cancelScanButton, &QPushButton::clicked, this,
          &MainWindow::onCancelScanClicked);

  cl->addLayout(scanBtnLayout);

  QHBoxLayout *connectBtnLayout = new QHBoxLayout();
  m_connectButton = new QPushButton(tr("Connect"));
  m_cancelConnectButton = new QPushButton(tr("Cancel"));
  m_cancelConnectButton->setEnabled(false);
  connectBtnLayout->addWidget(m_connectButton);
  connectBtnLayout->addWidget(m_cancelConnectButton);

  connect(m_connectButton, &QPushButton::clicked, this,
          &MainWindow::onConnectClicked);
  connect(m_cancelConnectButton, &QPushButton::clicked, this,
          &MainWindow::onCancelConnectClicked);

  auto *ipRow = new QWidget(connectTab);
  auto *ipLayout = new QHBoxLayout(ipRow);
  ipLayout->setContentsMargins(0, 0, 0, 0);
  auto *ipLabel = new QLabel(tr("IP"), ipRow);
  ipLayout->addWidget(ipLabel);
  ipLayout->addWidget(m_ipInput, 1);
  cl->addWidget(ipRow);

  auto *netRow = new QWidget(connectTab);
  auto *netLayout = new QHBoxLayout(netRow);
  netLayout->setContentsMargins(0, 0, 0, 0);
  auto *netLabel = new QLabel(tr("Network"), netRow);
  netLayout->addWidget(netLabel);
  netLayout->addWidget(m_subnetInput, 1);
  cl->addWidget(netRow);

  const int labelW = qMax(ipLabel->sizeHint().width(), netLabel->sizeHint().width());
  ipLabel->setFixedWidth(labelW);
  netLabel->setFixedWidth(labelW);

  m_clientModeCheck = new QCheckBox(tr("Client Mode (View Only)"));
  m_clientModeCheck->setToolTip(tr("In Client Mode, the app will only receive data and streams without sending control commands."));
  connect(m_clientModeCheck, &QCheckBox::toggled, this, [this](bool) { saveSettings(); });
  cl->addWidget(m_clientModeCheck);

  cl->addLayout(connectBtnLayout);

  m_deviceList = new QListWidget();

  cl->addWidget(new QLabel(tr("Devices Found:")));
  cl->addWidget(m_deviceList);
  cl->addStretch();
  m_contentStack->addWidget(connectTab);



  // 1: Camera Panel
  m_cameraSettingsPanel = new CameraSettingsPanel(this);
  m_cameraSettingsPanel->setCameraController(m_cameraController);
  m_cameraSettingsPanel->setDisplayMode(CameraSettingsPanel::DisplayMode::CaptureOnly);
  m_cameraSettingsPanel->loadSettings();
  m_contentStack->addWidget(m_cameraSettingsPanel);

  // Ensure both sections (camera_tele + camera_wide) exist even if the user
  // never switches the camera mode.
  {
    const QSignalBlocker blocker(m_cameraSettingsPanel);
    const auto origMode = m_cameraSettingsPanel->cameraMode();
    m_cameraSettingsPanel->setCameraMode(CameraSettingsPanel::CameraMode::Tele);
    m_cameraSettingsPanel->saveSettings();
    m_cameraSettingsPanel->setCameraMode(CameraSettingsPanel::CameraMode::Wide);
    m_cameraSettingsPanel->saveSettings();
    m_cameraSettingsPanel->setCameraMode(origMode);
  }

  // 2: Astro Panel
  m_astroPanel = new AstroNavigationPanel(this);
  m_astroPanel->setWebSocketClient(m_wsClient);
  m_astroPanel->setCameraController(m_cameraController);
  m_astroPanel->setAstroController(m_astroController);
  m_astroPanel->loadSettings();
  m_contentStack->addWidget(m_astroPanel);

  // Write astro defaults immediately.
  if (m_astroPanel)
    m_astroPanel->saveSettings();
  connect(m_astroPanel, &AstroNavigationPanel::starMapOverlayRequested, this,
          &MainWindow::onStarMapOverlayRequested);

  // Build overlay tab bar that controls Astro tabs while StarMap is full overlay
  if (m_astroPanel->tabWidget()) {
    m_astroTabsOverlayBar = new QTabBar(m_astroTabsOverlayContainer);
    m_astroTabsOverlayBar->setExpanding(false);
    m_astroTabsOverlayBar->setDrawBase(false);

    for (int i = 0; i < m_astroPanel->tabWidget()->count(); ++i) {
      m_astroTabsOverlayBar->addTab(m_astroPanel->tabWidget()->tabText(i));
    }

    astroTabsOverlayLayout->addWidget(m_astroTabsOverlayBar);

    connect(m_astroTabsOverlayBar, &QTabBar::currentChanged, this,
            [this](int index) {
              if (!m_astroPanel)
                return;
              m_astroPanel->setCurrentTabIndex(index);
            });

    connect(m_astroPanel->tabWidget(), &QTabWidget::currentChanged, this,
            [this](int index) {
              if (!m_astroTabsOverlayBar)
                return;
              const QSignalBlocker blocker(m_astroTabsOverlayBar);
              m_astroTabsOverlayBar->setCurrentIndex(index);
            });
  }

  // 3: Pano Panel
  m_panoTab = new QWidget();
  auto *pl = new QVBoxLayout(m_panoTab);
  QLabel *panoHeading = new QLabel(tr("Panorama Mode"));
  panoHeading->setProperty("heading", true);
  pl->addWidget(panoHeading);

  auto *gridRow = new QWidget(m_panoTab);
  auto *gridLayout = new QHBoxLayout(gridRow);
  gridLayout->setContentsMargins(0, 0, 0, 0);
  gridLayout->setSpacing(10);

  auto *rowsLabel = new QLabel(tr("Rows:"), gridRow);
  m_panoRowsSpin = new QSpinBox(gridRow);
  m_panoRowsSpin->setRange(3, 30);
  m_panoRowsSpin->setValue(3);

  auto *colsLabel = new QLabel(tr("Cols:"), gridRow);
  m_panoColsSpin = new QSpinBox(gridRow);
  m_panoColsSpin->setRange(3, 60);
  m_panoColsSpin->setValue(3);

  gridLayout->addWidget(rowsLabel);
  gridLayout->addWidget(m_panoRowsSpin);
  gridLayout->addSpacing(12);
  gridLayout->addWidget(colsLabel);
  gridLayout->addWidget(m_panoColsSpin);
  gridLayout->addStretch(1);
  pl->addWidget(gridRow);

  if (m_panoRowsSpin) {
    connect(m_panoRowsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { saveSettings(); });
  }
  if (m_panoColsSpin) {
    connect(m_panoColsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { saveSettings(); });
  }

  auto *panoStatus = new QLabel(tr("Idle"), m_panoTab);
  Ui::setState(panoStatus, "muted");
  pl->addWidget(panoStatus);
  m_panoStatusLabel = panoStatus;

  auto *btnRow = new QWidget(m_panoTab);
  auto *btnLayout = new QHBoxLayout(btnRow);
  btnLayout->setContentsMargins(0, 0, 0, 0);
  btnLayout->setSpacing(10);

  auto *panoStart = new QPushButton(tr("Start Panorama"), btnRow);
  Ui::setVariant(panoStart, "primary");
  auto *panoStop = new QPushButton(tr("Stop"), btnRow);
  Ui::setVariant(panoStop, "danger");
  panoStop->setEnabled(false);

  m_panoStartButton = panoStart;
  m_panoStopButton = panoStop;

  btnLayout->addWidget(panoStart);
  btnLayout->addWidget(panoStop);
  btnLayout->addStretch(1);
  pl->addWidget(btnRow);

  connect(panoStart, &QPushButton::clicked, this, [this, panoStatus, panoStart, panoStop]() {
    if (!m_panoramaController) {
      panoStatus->setText(tr("Panorama controller not available"));
      Ui::setState(panoStatus, "error");
      return;
    }
    panoStatus->setText(tr("Starting..."));
    Ui::setState(panoStatus, "info");
    panoStart->setEnabled(false);
    panoStop->setEnabled(true);

    if (m_panoRowsSpin)
      m_panoRowsSpin->interpretText();
    if (m_panoColsSpin)
      m_panoColsSpin->interpretText();

    const int rows = m_panoRowsSpin ? m_panoRowsSpin->value() : 3;
    const int cols = m_panoColsSpin ? m_panoColsSpin->value() : 3;
    m_panoRunActive = true;
    m_panoRunRows = rows;
    m_panoRunCols = cols;

    if (m_wsClient && m_wsClient->isClientMode()) {
      qWarning() << "[MainWindow] Panorama START BLOCKED (Client Mode)";
      return;
    }

    // Robust start sequencing: stop any previous pano and WAIT for stop ACK.
    // Otherwise the device can keep previous pano settings and report a stale total_count.
    m_panoStartPending = true;
    m_panoStartPendingRows = rows;
    m_panoStartPendingCols = cols;
    panoStatus->setText(tr("Stopping previous pano..."));
    Ui::setState(panoStatus, "info");
    m_panoramaController->stopPanorama();

    // Poll album to detect when the panorama is actually written (auto-complete).
    ensureHttpClientForCurrentIp();
    if (m_httpClient) {
      QTimer::singleShot(2500, this, [this]() {
        if (m_httpClient && m_panoRunActive)
          m_httpClient->fetchMediaList();
      });
    }
  });

  connect(panoStop, &QPushButton::clicked, this, [this, panoStatus, panoStart, panoStop]() {
    if (!m_panoramaController)
      return;
    qWarning() << "[MainWindow] Panorama STOP clicked";
    panoStatus->setText(tr("Stopping..."));
    Ui::setState(panoStatus, "info");
    m_panoramaController->stopPanorama();
    // Don't assume stop succeeded. Keep start disabled until we receive an ACK.
    panoStop->setEnabled(false);
    panoStart->setEnabled(false);
  });

  if (m_panoramaController) {
    connect(m_panoramaController, &DwarfPanoramaController::panoramaStarted, this,
            [this, panoStatus, panoStop, panoStart](int rows, int cols) {
              m_panoRunActive = true;
              m_panoRunRows = rows;
              m_panoRunCols = cols;
              panoStatus->setText(QObject::tr("Starting (%1 x %2)...").arg(rows).arg(cols));
              Ui::setState(panoStatus, "warn");
              panoStart->setEnabled(false);
              panoStop->setEnabled(true);
            });
    connect(m_panoramaController, &DwarfPanoramaController::panoramaProgress, this,
            [this, panoStatus, panoStop, panoStart](int completed, int total) {
              panoStatus->setText(QObject::tr("Running (%1/%2 photos)").arg(completed).arg(total));
              Ui::setState(panoStatus, "ok");

              if (panoStop && !panoStop->isEnabled()) {
                qWarning() << "[MainWindow] Enabling panorama STOP due to progress";
                panoStop->setEnabled(true);
              }
              if (panoStart && panoStart->isEnabled()) {
                panoStart->setEnabled(false);
              }
            });
    connect(m_panoramaController, &DwarfPanoramaController::panoramaStopped, this,
            [this, panoStatus, panoStop, panoStart]() {
              // If a start is pending, we just received STOP ACK and can now start cleanly.
              if (m_panoStartPending && m_panoramaController) {
                const int rows = m_panoStartPendingRows;
                const int cols = m_panoStartPendingCols;
                m_panoStartPending = false;

                panoStatus->setText(QObject::tr("Starting (%1 x %2)...").arg(rows).arg(cols));
                Ui::setState(panoStatus, "warn");
                panoStart->setEnabled(false);
                panoStop->setEnabled(true);

                if (m_cameraController) {
                  qWarning() << "[MainWindow] Ensuring Wide camera is open for panorama...";
                  m_cameraController->openCamera(DwarfCameraController::CameraKind::Wide, false, 0);
                  qWarning() << "[MainWindow] Ensuring Tele camera is open for panorama feature params...";
                  m_cameraController->openCamera(DwarfCameraController::CameraKind::Tele, false, 0);
                }

                QTimer::singleShot(600, this, [this, rows, cols, panoStatus, panoStop, panoStart]() {
                  if (!m_panoramaController)
                    return;
                  qWarning() << "[MainWindow] Starting panorama grid" << rows << "x" << cols;
                  if (panoStop && !panoStop->isEnabled()) {
                    qWarning() << "[MainWindow] Enabling panorama STOP due to startPanoramaGrid";
                    panoStop->setEnabled(true);
                  }
                  if (panoStart && panoStart->isEnabled()) {
                    panoStart->setEnabled(false);
                  }
                  m_panoramaController->startPanoramaGrid(rows, cols);
                  panoStatus->setText(QObject::tr("Running (%1 x %2)...").arg(rows).arg(cols));
                  Ui::setState(panoStatus, "ok");
                });
                return;
              }

              panoStatus->setText(QObject::tr("Stopped"));
              Ui::setState(panoStatus, "muted");
              panoStart->setEnabled(true);
              panoStop->setEnabled(false);
            });
    connect(m_panoramaController, &DwarfPanoramaController::panoramaFailed, this,
            [panoStatus, panoStop, panoStart](const QString &error) {
              panoStatus->setText(QObject::tr("Failed: %1").arg(error));
              Ui::setState(panoStatus, "error");
              panoStart->setEnabled(true);
              panoStop->setEnabled(false);
            });
  }

  // After STOP, resolve pano filename/preview via media list.
  if (m_panoramaController) {
    connect(m_panoramaController, &DwarfPanoramaController::panoramaStopped, this, [this]() {
      clearCapturePreviewAllPanels(m_cameraSettingsPanel, m_paramsOverlay);

      m_pendingCaptureLookup.active = true;
      m_pendingCaptureLookup.expectedMediaType = 5; // panorama
      m_pendingCaptureLookup.expectedKind = DwarfCameraController::CameraKind::Wide;
      m_pendingCaptureLookup.prefix = tr("Panorama saved:");
      m_pendingCaptureLookup.thumbnailPath.clear();
      m_pendingCaptureLookup.attempts = 0;

      ensureHttpClientForCurrentIp();
      if (m_httpClient)
        m_httpClient->fetchMediaList();
    });
  }

  pl->addStretch();
  m_contentStack->addWidget(m_panoTab);

  connect(m_contentStack, &QStackedWidget::currentChanged, this, [this](int) {
    if (!m_panoramaController || !m_contentStack)
      return;
    if (m_contentStack->currentWidget() == m_panoTab) {
      m_panoramaController->sendPanoramaUiOpen();
      // This switches the shooting mode; parameter IDs differ per mode
      if (m_cameraController && m_wsClient && m_wsClient->isConnected())
        m_cameraController->fetchAllParams(
            DwarfCameraController::CameraKind::Wide);
    }
  });

  // Panorama grid overlay over the main (wide) stream
  if (m_mainVideoWidget) {
    auto *overlay = new PanoramaGridOverlayWidget(m_mainVideoWidget);
    overlay->setGeometry(m_mainVideoWidget->rect());
    overlay->raise();
    overlay->hide();
    m_panoGridOverlay = overlay;

    overlay->setOnGridSelected([this](int rows, int cols) {
      if (m_panoRowsSpin)
        m_panoRowsSpin->setValue(rows);
      if (m_panoColsSpin)
        m_panoColsSpin->setValue(cols);
    });

    if (m_panoRowsSpin && m_panoColsSpin) {
      connect(m_panoRowsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
              [this, overlay](int v) { 
                overlay->setGrid(v, overlay->cols()); 
                // Send grid command to DWARF immediately (like Android app does)
                if (m_panoramaController && m_panoColsSpin) {
                  m_panoramaController->setPanoramaGrid(v, m_panoColsSpin->value());
                }
              });
      connect(m_panoColsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
              [this, overlay](int v) { 
                overlay->setGrid(overlay->rows(), v); 
                // Send grid command to DWARF immediately (like Android app does)
                if (m_panoramaController && m_panoRowsSpin) {
                  m_panoramaController->setPanoramaGrid(m_panoRowsSpin->value(), v);
                }
              });
      overlay->setGrid(m_panoRowsSpin->value(), m_panoColsSpin->value());
    }

  }

  // 4: Gallery Panel
  m_galleryTab = new QWidget();
  m_galleryTab->setObjectName("galleryTab");
  auto *gl = new QVBoxLayout(m_galleryTab);
  m_mediaTabs = new QTabWidget();
  m_mediaTabs->setObjectName("galleryMediaTabs");
  m_mediaPhotoList = new QListWidget();
  m_mediaPhotoList->setObjectName("galleryMediaList");
  m_mediaVideoList = new QListWidget();
  m_mediaVideoList->setObjectName("galleryMediaList");
  m_mediaBurstList = new QListWidget();
  m_mediaBurstList->setObjectName("galleryMediaList");
  m_mediaAstroList = new QListWidget();
  m_mediaAstroList->setObjectName("galleryMediaList");
  m_mediaPanoList = new QListWidget();
  m_mediaPanoList->setObjectName("galleryMediaList");
  m_mediaTabs->addTab(m_mediaPhotoList, tr("Photos"));
  m_mediaTabs->addTab(m_mediaVideoList, tr("Videos"));
  m_mediaTabs->addTab(m_mediaBurstList, tr("Burst"));
  m_mediaTabs->addTab(m_mediaAstroList, tr("Astro"));
  m_mediaTabs->addTab(m_mediaPanoList, tr("Panorama"));
  gl->addWidget(m_mediaTabs);
  m_contentStack->addWidget(m_galleryTab);

  // 5: Settings Panel
  QWidget *settingsTab = new QWidget();
  auto *sl = new QVBoxLayout(settingsTab);
  QLabel *setHeading = new QLabel(tr("Application Settings"));
  setHeading->setProperty("heading", true);
  sl->addWidget(setHeading);

  // Language Section
  QHBoxLayout *langLayout = new QHBoxLayout();
  langLayout->addWidget(new QLabel(tr("Language:")));
  QComboBox *langCombo = new QComboBox();
  langCombo->addItem("English", "en");
  langCombo->addItem("Deutsch", "de");
  {
      AppConfig *cfg = AppConfig::instance();
      QString currentLang = cfg->getValue("ui", "language", QLocale::system().name().left(2))
              .toString();
      int idx = langCombo->findData(currentLang);
      if (idx != -1)
        langCombo->setCurrentIndex(idx);
  }
  langLayout->addWidget(langCombo);
  langLayout->addStretch();
  sl->addLayout(langLayout);

  connect(langCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, langCombo](int index) {
      QString lang = langCombo->itemData(index).toString();
      AppConfig *cfg = AppConfig::instance();
      cfg->setValue("ui", "language", lang);
      cfg->save();
      QMessageBox::information(this, tr("Restart Required"), 
          tr("Please restart the application to apply the language change."));
  });

  // Download Folder Section
  QGroupBox *downloadGroup = new QGroupBox(tr("Storage"));
  auto *dl = new QVBoxLayout(downloadGroup);
  QHBoxLayout *downloadLayout = new QHBoxLayout();
  downloadLayout->addWidget(new QLabel(tr("Download folder:")));
  m_downloadDirEdit = new QLineEdit();
  m_downloadDirEdit->setReadOnly(true);
  m_changeDownloadDirButton = new QPushButton(tr("Change..."));
  downloadLayout->addWidget(m_downloadDirEdit);
  downloadLayout->addWidget(m_changeDownloadDirButton);
  dl->addLayout(downloadLayout);
  sl->addWidget(downloadGroup);

  // System Info Section
  QGroupBox *sysGroup = new QGroupBox(tr("System Information (DWARF II)"));
  auto *sgl = new QVBoxLayout(sysGroup);
  
  auto addInfoRow = [&](const QString &label) {
      QHBoxLayout *row = new QHBoxLayout();
      row->addWidget(new QLabel(label));
      QLabel *val = new QLabel(tr("Not connected"));
      val->setAlignment(Qt::AlignRight);
      Ui::setState(val, "muted");
      row->addWidget(val);
      sgl->addLayout(row);
      return val;
  };

  m_batteryLabel = addInfoRow(tr("Battery:"));
  m_firmwareLabel = addInfoRow(tr("Firmware:"));
  m_sdSpaceLabel = addInfoRow(tr("SD Card:"));
  
  QLabel *infoNote = new QLabel(tr("Note: Battery and SD card info are updated when the device sends notifications."));
  infoNote->setWordWrap(true);
  Ui::setState(infoNote, "muted");
  sgl->addWidget(infoNote);
  
  sl->addWidget(sysGroup);

  m_deviceHttpGroup = new QGroupBox(tr("Device HTTP Configuration"), settingsTab);
  auto *deviceHttpLayout = new QVBoxLayout(m_deviceHttpGroup);

  auto *currentNameRow = new QWidget(m_deviceHttpGroup);
  auto *currentNameLayout = new QHBoxLayout(currentNameRow);
  currentNameLayout->setContentsMargins(0, 0, 0, 0);
  currentNameLayout->addWidget(new QLabel(tr("Current name:"), currentNameRow));
  m_currentDeviceNameLabel = new QLabel(tr("Unknown"), currentNameRow);
  m_currentDeviceNameLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  currentNameLayout->addWidget(m_currentDeviceNameLabel, 1);
  deviceHttpLayout->addWidget(currentNameRow);

  auto *nameRow = new QWidget(m_deviceHttpGroup);
  auto *nameLayout = new QHBoxLayout(nameRow);
  nameLayout->setContentsMargins(0, 0, 0, 0);
  nameLayout->addWidget(new QLabel(tr("New name:"), nameRow));
  m_newDeviceNameEdit = new QLineEdit(nameRow);
  m_setDeviceNameButton = new QPushButton(tr("Apply Name"), nameRow);
  nameLayout->addWidget(m_newDeviceNameEdit, 1);
  nameLayout->addWidget(m_setDeviceNameButton);
  deviceHttpLayout->addWidget(nameRow);

  auto *passwordRow = new QWidget(m_deviceHttpGroup);
  auto *passwordLayout = new QHBoxLayout(passwordRow);
  passwordLayout->setContentsMargins(0, 0, 0, 0);
  passwordLayout->addWidget(new QLabel(tr("Password:"), passwordRow));
  m_oldDevicePasswordEdit = new QLineEdit(passwordRow);
  m_oldDevicePasswordEdit->setEchoMode(QLineEdit::Password);
  m_oldDevicePasswordEdit->setPlaceholderText(tr("Current password"));
  m_newDevicePasswordEdit = new QLineEdit(passwordRow);
  m_newDevicePasswordEdit->setEchoMode(QLineEdit::Password);
  m_newDevicePasswordEdit->setPlaceholderText(tr("New password"));
  m_setDevicePasswordButton = new QPushButton(tr("Apply Password"), passwordRow);
  passwordLayout->addWidget(m_oldDevicePasswordEdit, 1);
  passwordLayout->addWidget(m_newDevicePasswordEdit, 1);
  passwordLayout->addWidget(m_setDevicePasswordButton);
  deviceHttpLayout->addWidget(passwordRow);

  auto *firmwareRow = new QWidget(m_deviceHttpGroup);
  auto *firmwareLayout = new QHBoxLayout(firmwareRow);
  firmwareLayout->setContentsMargins(0, 0, 0, 0);
  firmwareLayout->addWidget(new QLabel(tr("Firmware:"), firmwareRow));
  m_firmwareUploadPathEdit = new QLineEdit(firmwareRow);
  m_firmwareUploadPathEdit->setReadOnly(true);
  m_selectFirmwareButton = new QPushButton(tr("Browse..."), firmwareRow);
  m_uploadFirmwareButton = new QPushButton(tr("Upload"), firmwareRow);
  firmwareLayout->addWidget(m_firmwareUploadPathEdit, 1);
  firmwareLayout->addWidget(m_selectFirmwareButton);
  firmwareLayout->addWidget(m_uploadFirmwareButton);
  deviceHttpLayout->addWidget(firmwareRow);

  m_deviceHttpStatusLabel = new QLabel(tr("Not connected"), m_deviceHttpGroup);
  m_deviceHttpStatusLabel->setWordWrap(true);
  Ui::setState(m_deviceHttpStatusLabel, "muted");
  deviceHttpLayout->addWidget(m_deviceHttpStatusLabel);

  m_deviceHttpGroup->setEnabled(false);
  sl->addWidget(m_deviceHttpGroup);

  m_systemControlGroup = new QGroupBox(tr("System Control"), settingsTab);
  auto *ctrlLayout = new QVBoxLayout(m_systemControlGroup);

  auto *timeRow = new QWidget(m_systemControlGroup);
  auto *timeLayout = new QHBoxLayout(timeRow);
  timeLayout->setContentsMargins(0, 0, 0, 0);
  timeLayout->addWidget(new QLabel(tr("Clock:"), timeRow));
  m_syncTimeButton = new QPushButton(tr("Sync Time Now"), timeRow);
  timeLayout->addWidget(m_syncTimeButton);
  timeLayout->addStretch(1);
  ctrlLayout->addWidget(timeRow);

  auto *timezoneRow = new QWidget(m_systemControlGroup);
  auto *timezoneLayout = new QHBoxLayout(timezoneRow);
  timezoneLayout->setContentsMargins(0, 0, 0, 0);
  timezoneLayout->addWidget(new QLabel(tr("Timezone:"), timezoneRow));
  m_timezoneEdit = new QLineEdit(timezoneRow);
  m_timezoneEdit->setText(QString::fromUtf8(QTimeZone::systemTimeZoneId()));
  m_setTimezoneButton = new QPushButton(tr("Apply"), timezoneRow);
  timezoneLayout->addWidget(m_timezoneEdit, 1);
  timezoneLayout->addWidget(m_setTimezoneButton);
  ctrlLayout->addWidget(timezoneRow);

  m_mtpModeCheck = new QCheckBox(tr("Enable MTP mode"), m_systemControlGroup);
  ctrlLayout->addWidget(m_mtpModeCheck);

  auto *cpuRow = new QWidget(m_systemControlGroup);
  auto *cpuLayout = new QHBoxLayout(cpuRow);
  cpuLayout->setContentsMargins(0, 0, 0, 0);
  cpuLayout->addWidget(new QLabel(tr("CPU mode:"), cpuRow));
  m_cpuModeCombo = new QComboBox(cpuRow);
  m_cpuModeCombo->addItem(tr("Normal"), 0);
  m_cpuModeCombo->addItem(tr("Performance"), 1);
  cpuLayout->addWidget(m_cpuModeCombo);
  cpuLayout->addStretch(1);
  ctrlLayout->addWidget(cpuRow);

  m_rgbLightCheck = new QCheckBox(tr("RGB ring light"), m_systemControlGroup);
  m_powerIndicatorCheck =
      new QCheckBox(tr("Power indicator"), m_systemControlGroup);
  ctrlLayout->addWidget(m_rgbLightCheck);
  ctrlLayout->addWidget(m_powerIndicatorCheck);

  auto *powerRow = new QWidget(m_systemControlGroup);
  auto *powerLayout = new QHBoxLayout(powerRow);
  powerLayout->setContentsMargins(0, 0, 0, 0);
  m_powerDownButton = new QPushButton(tr("Shutdown"), powerRow);
  m_rebootButton = new QPushButton(tr("Reboot"), powerRow);
  powerLayout->addWidget(m_powerDownButton);
  powerLayout->addWidget(m_rebootButton);
  powerLayout->addStretch(1);
  ctrlLayout->addWidget(powerRow);

  m_systemControlStatusLabel =
      new QLabel(tr("Not connected"), m_systemControlGroup);
  m_systemControlStatusLabel->setWordWrap(true);
  Ui::setState(m_systemControlStatusLabel, "muted");
  ctrlLayout->addWidget(m_systemControlStatusLabel);

  m_systemControlGroup->setEnabled(false);
  sl->addWidget(m_systemControlGroup);

  sl->addStretch();
  // Scrolls, so the long settings list does not dictate the window height
  auto *settingsScroll = new QScrollArea(m_contentStack);
  settingsScroll->setWidgetResizable(true);
  settingsScroll->setFrameShape(QFrame::NoFrame);
  settingsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  settingsScroll->setWidget(settingsTab);
  m_contentStack->addWidget(settingsScroll);

  // Inspector: motor, focus and camera parameters
  auto *inspectorContent = new QWidget;
  auto *inspectorLayout = new QVBoxLayout(inspectorContent);
  inspectorLayout->setContentsMargins(6, 0, 6, 6);
  inspectorLayout->setSpacing(4);
  inspectorLayout->addWidget(m_motorOverlay);
  inspectorLayout->addWidget(m_paramsOverlay);
  inspectorLayout->addStretch(1);
  m_inspector = new QScrollArea(body);
  m_inspector->setObjectName("inspector");
  m_inspector->setWidgetResizable(true);
  m_inspector->setFrameShape(QFrame::NoFrame);
  m_inspector->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_inspector->setFixedWidth(310);
  m_inspector->setWidget(inspectorContent);

  // Tracking belongs to the camera page, above its trailing stretch
  if (auto *cameraLayout =
          qobject_cast<QVBoxLayout *>(m_cameraSettingsPanel->layout())) {
    cameraLayout->insertWidget(cameraLayout->count() - 1,
                               m_trackingControlOverlay);
  }

  mainLayout->addWidget(m_contentStack);
  mainLayout->addWidget(m_mainStreamView, 1);
  mainLayout->addWidget(m_inspector);

  m_sidebarGroup->button(0)->setChecked(true);
  m_contentStack->setCurrentIndex(0);

  updateSidebarForConnectionState(false);

  updateOverlayVisibility();

  // Re-connect signals
  connect(m_mainVideoWidget, &DwarfMjpegView::pointClicked, this,
          &MainWindow::onMainViewPointClicked);
  connect(m_cameraSettingsPanel, &CameraSettingsPanel::cameraModeChanged, this,
          [this](CameraSettingsPanel::CameraMode mode) {
            if (mode == CameraSettingsPanel::CameraMode::Tele)
              onCameraSourceTele();
            else
              onCameraSourceWide();
          });

  if (m_changeDownloadDirButton)
    connect(m_changeDownloadDirButton, &QPushButton::clicked, this,
            &MainWindow::onChangeDownloadDirClicked);
  if (m_setDeviceNameButton) {
    connect(m_setDeviceNameButton, &QPushButton::clicked, this, [this]() {
      if (!m_deviceHttpGroup || !m_deviceHttpGroup->isEnabled() ||
          !m_newDeviceNameEdit)
        return;
      const QString newName = m_newDeviceNameEdit->text().trimmed();
      if (newName.isEmpty()) {
        setDeviceHttpStatus(tr("Enter a device name before applying"));
        return;
      }
      ensureHttpClientForCurrentIp();
      if (!m_httpClient)
        return;
      setDeviceHttpStatus(tr("Updating device name..."));
      m_httpClient->setDeviceName(newName, m_currentDeviceName);
    });
  }
  if (m_setDevicePasswordButton) {
    connect(m_setDevicePasswordButton, &QPushButton::clicked, this, [this]() {
      if (!m_deviceHttpGroup || !m_deviceHttpGroup->isEnabled() ||
          !m_oldDevicePasswordEdit || !m_newDevicePasswordEdit)
        return;
      const QString oldPassword = m_oldDevicePasswordEdit->text();
      const QString newPassword = m_newDevicePasswordEdit->text();
      if (oldPassword.isEmpty() || newPassword.isEmpty()) {
        setDeviceHttpStatus(
            tr("Enter current and new password before applying"));
        return;
      }
      ensureHttpClientForCurrentIp();
      if (!m_httpClient)
        return;
      setDeviceHttpStatus(tr("Updating device password..."));
      m_httpClient->setDevicePassword(oldPassword, newPassword);
    });
  }
  if (m_selectFirmwareButton) {
    connect(m_selectFirmwareButton, &QPushButton::clicked, this, [this]() {
      QString startPath =
          m_firmwareUploadPathEdit ? m_firmwareUploadPathEdit->text() : QString();
      if (startPath.isEmpty())
        startPath = QDir::homePath();
      const QString filePath = QFileDialog::getOpenFileName(
          this, tr("Select firmware package"), startPath,
          tr("Firmware packages (*.bin *.img *.zip *.tar *.gz);;All files (*)"));
      if (filePath.isEmpty())
        return;
      if (m_firmwareUploadPathEdit)
        m_firmwareUploadPathEdit->setText(filePath);
      saveSettings();
    });
  }
  if (m_uploadFirmwareButton) {
    connect(m_uploadFirmwareButton, &QPushButton::clicked, this, [this]() {
      if (!m_deviceHttpGroup || !m_deviceHttpGroup->isEnabled() ||
          !m_firmwareUploadPathEdit)
        return;
      const QString filePath = m_firmwareUploadPathEdit->text().trimmed();
      if (filePath.isEmpty()) {
        setDeviceHttpStatus(tr("Select a firmware package first"));
        return;
      }
      if (QMessageBox::question(
              this, tr("Upload firmware"),
              tr("Upload the selected firmware package to the connected DWARF II?")) !=
          QMessageBox::Yes) {
        return;
      }
      ensureHttpClientForCurrentIp();
      if (!m_httpClient)
        return;
      setDeviceHttpStatus(tr("Uploading firmware package..."));
      m_httpClient->uploadFirmware(filePath);
    });
  }

  if (m_syncTimeButton)
    connect(m_syncTimeButton, &QPushButton::clicked, this,
            &MainWindow::syncTimeWithDevice);
  if (m_setTimezoneButton) {
    connect(m_setTimezoneButton, &QPushButton::clicked, this, [this]() {
      if (!m_systemController || !m_timezoneEdit)
        return;
      const QString timezone = m_timezoneEdit->text().trimmed();
      if (timezone.isEmpty())
        return;
      m_systemController->setTimezone(timezone);
    });
  }
  if (m_mtpModeCheck) {
    connect(m_mtpModeCheck, &QCheckBox::toggled, this, [this](bool checked) {
      if (m_systemController)
        m_systemController->setMtpMode(checked);
    });
  }
  if (m_cpuModeCombo) {
    connect(m_cpuModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
              if (!m_systemController || !m_cpuModeCombo)
                return;
              m_systemController->setCpuMode(
                  m_cpuModeCombo->itemData(index).toInt());
            });
  }
  if (m_rgbLightCheck) {
    connect(m_rgbLightCheck, &QCheckBox::toggled, this, [this](bool checked) {
      if (!m_systemController)
        return;
      if (checked)
        m_systemController->openRgb();
      else
        m_systemController->closeRgb();
    });
  }
  if (m_powerIndicatorCheck) {
    connect(m_powerIndicatorCheck, &QCheckBox::toggled, this,
            [this](bool checked) {
              if (!m_systemController)
                return;
              if (checked)
                m_systemController->openPowerIndicator();
              else
                m_systemController->closePowerIndicator();
            });
  }
  if (m_powerDownButton) {
    connect(m_powerDownButton, &QPushButton::clicked, this, [this]() {
      if (!m_systemController)
        return;
      if (QMessageBox::question(this, tr("Shutdown DWARF II"),
                                tr("Power off the connected DWARF II now?")) !=
          QMessageBox::Yes) {
        return;
      }
      m_systemController->powerDown();
    });
  }
  if (m_rebootButton) {
    connect(m_rebootButton, &QPushButton::clicked, this, [this]() {
      if (!m_systemController)
        return;
      if (QMessageBox::question(this, tr("Reboot DWARF II"),
                                tr("Reboot the connected DWARF II now?")) !=
          QMessageBox::Yes) {
        return;
      }
      m_systemController->reboot();
    });
  }
  if (m_trackingSelectButton) {
    connect(m_trackingSelectButton, &QPushButton::clicked, this, [this]() {
      if (!m_trackingOverlay || !m_trackingControlOverlay)
        return;
      m_trackingOverlay->setSelectionEnabled(true);
      m_trackingControlOverlay->raise();
      if (m_trackingStatusLabel)
        m_trackingStatusLabel->setText(tr("Draw a tracking box on the live view"));
    });
  }
  if (m_trackingStopButton) {
    connect(m_trackingStopButton, &QPushButton::clicked, this, [this]() {
      if (m_trackingController)
        m_trackingController->stopTrack();
    });
  }
  if (m_trackingSentryButton) {
    connect(m_trackingSentryButton, &QPushButton::toggled, this,
            [this](bool checked) {
              if (!m_trackingController)
                return;
              if (checked)
                m_trackingController->startSentryMode(0);
              else
                m_trackingController->stopSentryMode();
            });
  }
  if (m_trackingUfoButton) {
    connect(m_trackingUfoButton, &QPushButton::toggled, this,
            [this](bool checked) {
              if (!m_trackingController)
                return;
              const int mode =
                  m_trackingUfoModeCombo
                      ? m_trackingUfoModeCombo->currentData().toInt()
                      : 1;
              if (checked)
                m_trackingController->startUfoMode(mode);
              else
                m_trackingController->stopUfoMode();
            });
  }
  if (m_trackingSourceCombo) {
    connect(m_trackingSourceCombo,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) {
              if (!m_trackingController || !m_trackingSourceCombo)
                return;
              m_trackingController->setWideTeleTrackSwitch(
                  m_trackingSourceCombo->itemData(index).toInt());
            });
  }
  if (m_trackingUfoModeCombo) {
    connect(m_trackingUfoModeCombo,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) {
              if (!m_trackingController || !m_trackingUfoModeCombo)
                return;
              m_trackingController->setUfoHandAutoMode(
                  m_trackingUfoModeCombo->itemData(index).toInt());
            });
  }
  if (m_trackingMotStartButton) {
    connect(m_trackingMotStartButton, &QPushButton::clicked, this, [this]() {
      if (m_trackingController)
        m_trackingController->startMot();
    });
  }
  if (m_trackingMotTrackButton) {
    connect(m_trackingMotTrackButton, &QPushButton::clicked, this, [this]() {
      if (!m_trackingController || !m_trackingTargetIdSpin)
        return;
      const int id = m_trackingTargetIdSpin->value();
      const bool wide = m_trackingSourceCombo &&
                        m_trackingSourceCombo->currentData().toInt() == 1;
      if (wide)
        m_trackingController->wideMotTrackOne(id);
      else
        m_trackingController->motTrackOne(id);
    });
  }

  connect(m_deviceList, &QListWidget::itemDoubleClicked, this,
          &MainWindow::onDeviceSelected);

  for (QListWidget *list :
       {m_mediaPhotoList, m_mediaVideoList, m_mediaBurstList, m_mediaAstroList,
        m_mediaPanoList}) {
    if (list) {
      connect(list, &QListWidget::itemClicked, this,
              &MainWindow::onMediaItemClicked);
      connect(list, &QListWidget::itemDoubleClicked, this,
              &MainWindow::onMediaItemActivated);
    }
  }

  // MJPEG stream connections
  if (m_teleStream) {
    connect(m_teleStream, &DwarfMjpegStream::frameUpdated, this, [this]() {
      if (!m_mainVideoWidget || !m_pipVideoWidget)
        return;
      if (m_mainStream == CameraStream::Tele)
        m_mainVideoWidget->update();
      if (m_pipStream == CameraStream::Tele)
        m_pipVideoWidget->update();
    });

    connect(m_teleStream, &DwarfMjpegStream::errorOccurred, this,
            [this](const QString &msg) {
              qWarning() << "[MainWindow] Tele MJPEG:" << msg;
            });
  }

  if (m_wideStream) {
    connect(m_wideStream, &DwarfMjpegStream::frameUpdated, this, [this]() {
      if (!m_mainVideoWidget || !m_pipVideoWidget)
        return;
      if (m_mainStream == CameraStream::Wide)
        m_mainVideoWidget->update();
      if (m_pipStream == CameraStream::Wide)
        m_pipVideoWidget->update();
    });

    connect(m_wideStream, &DwarfMjpegStream::errorOccurred, this,
            [this](const QString &msg) {
              qWarning() << "[MainWindow] Wide MJPEG:" << msg;
            });
  }

  // Ensure views are routed immediately (so first frames paint as soon as they arrive).
  updateStreamRouting();

  statusBar()->showMessage(tr("Ready"));

  // Download directory is handled by AppConfig (see loadSettings()).
    
  // Ensure overlays are positioned correctly after layout is done
  QTimer::singleShot(0, this, &MainWindow::updateOverlayPositions);
}

void MainWindow::updateOverlayVisibility() {
  const QWidget *current = m_contentStack ? m_contentStack->currentWidget() : nullptr;
  const bool camSelected = (current == m_cameraSettingsPanel);
  const bool astroSelected = (current == m_astroPanel);
  const bool panoSelected = (m_contentStack && m_contentStack->currentIndex() == 3);

  const bool allowOverlays = (camSelected || astroSelected || panoSelected);
  const bool blockedByFullscreenOverlay = m_galleryOverlayEnabled;

  const bool connected = (m_wsClient && m_wsClient->isConnected());

  if (panoSelected && connected) {
    if (m_mainStream != CameraStream::Wide || m_pipStream != CameraStream::Tele) {
      m_mainStream = CameraStream::Wide;
      m_pipStream = CameraStream::Tele;
      updateCameraStreamViews();
    }
  }
  const bool showOverlayToggles = connected && allowOverlays && !blockedByFullscreenOverlay;
  if (m_motorOverlayToggleButton)
    m_motorOverlayToggleButton->setVisible(showOverlayToggles);
  if (m_paramsOverlayToggleButton)
    m_paramsOverlayToggleButton->setVisible(showOverlayToggles);
  if (m_trackingOverlayToggleButton)
    m_trackingOverlayToggleButton->setVisible(showOverlayToggles && camSelected);

  const bool motorVisible = connected && allowOverlays && !blockedByFullscreenOverlay && m_motorOverlayUserVisible;
  const bool paramsVisible = connected && allowOverlays && !blockedByFullscreenOverlay && m_paramsOverlayUserVisible;
  const bool trackingVisible =
      connected && camSelected && !blockedByFullscreenOverlay;

  if (m_motorOverlay)
    m_motorOverlay->setVisible(motorVisible);
  if (m_paramsOverlay)
    m_paramsOverlay->setVisible(paramsVisible);
  if (m_trackingOverlay)
    m_trackingOverlay->setVisible(trackingVisible);
  if (m_trackingControlOverlay)
    m_trackingControlOverlay->setVisible(trackingVisible &&
                                         m_trackingOverlayUserVisible);

  if (m_inspector) {
    // On narrow windows the star map needs the room
    const bool mapNeedsRoom = m_starMapOverlayEnabled && width() < 1600;
    m_inspector->setVisible((motorVisible || paramsVisible) && !mapNeedsRoom);
  }

  // Panorama grid overlay is only relevant in PANO tab and when connected.
  if (m_panoGridOverlay) {
    const bool panoGridVisible = connected && panoSelected && !blockedByFullscreenOverlay;
    m_panoGridOverlay->setVisible(panoGridVisible);
    if (panoGridVisible)
      updatePanoramaGridOverlayTarget();
  }

  // Ensure overlays stay on top of fullscreen overlays (e.g. StarMap)
  if (m_motorOverlay && m_motorOverlay->isVisible())
    m_motorOverlay->raise();
  if (m_paramsOverlay && m_paramsOverlay->isVisible())
    m_paramsOverlay->raise();
}

void MainWindow::onScanClicked() {
  QString subnet = m_subnetInput->text().trimmed();
  qDebug() << "Scan button clicked, subnet:" << subnet;
  m_scanCancelled = false;
  m_deviceList->clear();
  m_scanButton->setEnabled(false);
  m_cancelScanButton->setEnabled(true);
  m_statusLabel->setText(tr("Scanning %1.0/24...").arg(subnet));
  updateStatusStyle("scanning");
  m_finder->startScan(subnet);
}

void MainWindow::onCancelScanClicked() {
  m_finder->stopScan();
  m_scanCancelled = true;
  m_statusLabel->setText(tr("Scan Cancelled"));
  updateStatusStyle("cancelled");
}

void MainWindow::onScanProgress(int percent) {
  QString subnet = m_subnetInput->text().trimmed();
  m_statusLabel->setText(
      tr("Scanning %1.0/24... %2%").arg(subnet).arg(percent));
}

void MainWindow::onDeviceFound(const DwarfDeviceInfo &info) {
  QString label = QString("%1 - %2").arg(info.ip).arg(info.name);
  QListWidgetItem *item = new QListWidgetItem(label);
  item->setData(Qt::UserRole, info.ip);
  item->setData(Qt::UserRole + 1, info.version);
  item->setData(Qt::UserRole + 2, info.name);
  m_deviceList->addItem(item);
}

void MainWindow::onDeviceSelected(QListWidgetItem *item) {
  QString ip = item->data(Qt::UserRole).toString();
  QString version = item->data(Qt::UserRole + 1).toString();
  const QString name = item->data(Qt::UserRole + 2).toString();
  
  m_ipInput->setText(ip);
  setCurrentDeviceName(name);
  if (m_firmwareLabel) {
    m_firmwareLabel->setText(version.isEmpty() ? "--" : version);
  }

  // Cache firmware so it is still displayed when connecting via manual IP.
  if (!version.isEmpty() || !name.isEmpty()) {
    AppConfig *cfg = AppConfig::instance();
    cfg->setValue("connection", "last_firmware", version);
    cfg->setValue("connection", "last_device_name", name);
    cfg->save();
  }
  
  if (m_wsClient) {
    onDisconnectClicked();
  }
  onConnectClicked();
}

void MainWindow::onScanFinished() {
  qDebug() << "Scan finished, re-enabling scan button";
  m_scanButton->setEnabled(true);
  m_cancelScanButton->setEnabled(false);

  if (m_scanCancelled) {
    // Keep cancelled status
    qDebug() << "Scan was cancelled";
  } else if (m_deviceList->count() == 0) {
    m_statusLabel->setText(tr("No devices found"));
    updateStatusStyle("noDevices");
    qDebug() << "No devices found";
  } else {
    m_statusLabel->setText(tr("Found %1 devices").arg(m_deviceList->count()));
    updateStatusStyle("ok");
    qDebug() << "Found" << m_deviceList->count() << "devices";
  }
}

void MainWindow::onConnectClicked() {
  QString ip = m_ipInput->text().trimmed();

  if (ip.isEmpty()) {
    QMessageBox::warning(this, tr("Error"), tr("Please enter an IP address"));
    return;
  }

  // If we are currently connected or connecting, then this click means
  // DISCONNECT
  if (m_wsClient) {
    qDebug() << "Disconnecting/Aborting...";
    onDisconnectClicked(); // Internal helper for cleanup
    return;
  }

  // Create new client
  bool clientMode = m_clientModeCheck->isChecked();
  m_wsClient = new DwarfWebSocketClient(ip, clientMode, this);

  connect(m_wsClient, &DwarfWebSocketClient::connected, this,
          &MainWindow::onWebSocketConnected);
  connect(m_wsClient, &DwarfWebSocketClient::disconnected, this,
          &MainWindow::onWebSocketDisconnected);
  connect(m_wsClient, &DwarfWebSocketClient::errorOccurred, this,
          &MainWindow::onWebSocketError);

  if (!m_dispatcher) {
    m_dispatcher = new DwarfMessageDispatcher(this);
  }

  connect(m_wsClient, &DwarfWebSocketClient::messageReceived, m_dispatcher,
          &DwarfMessageDispatcher::dispatch);

  if (m_cameraController)
    m_cameraController->setClient(m_wsClient);
  if (m_motorController)
    m_motorController->setClient(m_wsClient);
  if (m_focusController)
    m_focusController->setClient(m_wsClient);
  if (m_systemController)
    m_systemController->setClient(m_wsClient);
  if (m_trackingController)
    m_trackingController->setClient(m_wsClient);
  if (m_astroController)
    m_astroController->setClient(m_wsClient);
  if (m_panoramaController)
    m_panoramaController->setClient(m_wsClient);
  if (m_astroPanel)
    m_astroPanel->setWebSocketClient(m_wsClient);

  m_wsClient->connectToDevice();
  m_connectButton->setText(tr("Abort"));
  m_cancelConnectButton->setEnabled(true);
  m_statusLabel->setText(tr("Connecting..."));
  updateStatusStyle("connecting");
  statusBar()->showMessage(tr("Connecting to %1").arg(ip));
}

void MainWindow::stopAllDeviceActivity() {
  if (!m_wsClient || !m_wsClient->isConnected() || m_wsClient->isClientMode())
    return;

  // Motion first
  if (m_motorController) {
    m_motorController->stopJoystick();
    m_motorController->stopMotor(DwarfMotorController::Axis::Azimuth);
    m_motorController->stopMotor(DwarfMotorController::Axis::Altitude);
  }
  if (m_focusController) {
    m_focusController->stopManualContinuousFocus();
    m_focusController->stopAstroAutoFocus();
  }
  if (m_trackingController) {
    m_trackingController->stopTrack();
    m_trackingController->stopSentryMode();
    m_trackingController->stopUfoMode();
  }
  if (m_astroController) {
    m_astroController->stopCalibration();
    m_astroController->stopGoto();
    m_astroController->stopOneClickGoto();
    m_astroController->stopTrackSpecialTarget();
    m_astroController->stopLiveStacking();
    m_astroController->stopWideLiveStacking();
    m_astroController->stopCaptureDarkFrame();
    m_astroController->stopEqSolving();
  }
  if (m_panoramaController)
    m_panoramaController->stopPanorama();
  if (m_cameraController) {
    using Kind = DwarfCameraController::CameraKind;
    m_cameraController->stopRecord(Kind::Tele);
    for (Kind kind : {Kind::Tele, Kind::Wide}) {
      m_cameraController->stopBurst(kind);
      m_cameraController->stopTimelapse(kind);
    }
  }
}

bool MainWindow::prepareToLeaveDevice() {
  if (!m_wsClient || !m_wsClient->isConnected() || m_wsClient->isClientMode())
    return true;

  const bool stacking =
      m_astroController && m_astroController->isStackingRunning();
  const bool panorama =
      m_panoramaController && m_panoramaController->isRunning();
  if (stacking || panorama) {
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("DWARF II is still working"));
    box.setText(stacking ? tr("Stacking is still running.")
                         : tr("A panorama is still running."));
    box.setInformativeText(
        tr("Let the DWARF II carry on, or stop it before disconnecting?"));
    QPushButton *keep =
        box.addButton(tr("Carry on"), QMessageBox::AcceptRole);
    QPushButton *stop = box.addButton(tr("Stop"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel)->setText(tr("Cancel"));
    Ui::setVariant(keep, "primary");
    Ui::setVariant(stop, "danger");
    box.setDefaultButton(keep);
    box.exec();

    if (box.clickedButton() == keep) {
      // Other stop commands could disturb the running job (mount, tracking):
      // only end a move started by a click that is still under way
      if (m_motorController && !m_clickMove.hasExpired()) {
        m_motorController->stopMotor(DwarfMotorController::Axis::Azimuth);
        m_motorController->stopMotor(DwarfMotorController::Axis::Altitude);
      }
      return true;
    }
    if (box.clickedButton() != stop)
      return false;
  }

  stopAllDeviceActivity();
  return true;
}

void MainWindow::closeEvent(QCloseEvent *event) {
  if (m_wsClient && m_wsClient->isConnected()) {
    if (!prepareToLeaveDevice()) {
      event->ignore();
      return;
    }
  }
  // The dialog may have taken long enough for the connection to drop
  if (m_wsClient && m_wsClient->isConnected()) {
    // The replies no longer matter, and nothing may start after the stops
    if (m_dispatcher)
      disconnect(m_wsClient, nullptr, m_dispatcher, nullptr);
    disconnect(m_wsClient, nullptr, this, nullptr);
    // Keep running until the queued commands have left
    QEventLoop loop;
    connect(m_wsClient, &DwarfWebSocketClient::disconnected, &loop,
            &QEventLoop::quit);
    QTimer::singleShot(1500, &loop, &QEventLoop::quit);
    m_wsClient->disconnect();
    loop.exec(QEventLoop::ExcludeUserInputEvents);
  }
  QMainWindow::closeEvent(event);
}

void MainWindow::onDisconnectClicked() {
  if (!prepareToLeaveDevice())
    return;
  if (m_wsClient) {
    m_wsClient->disconnect();
    m_wsClient->deleteLater();
    m_wsClient = nullptr;
  }

  updateSidebarForConnectionState(false);

  // Switch to SCAN tab automatically after disconnect
  if (m_sidebarGroup && m_sidebarGroup->button(0)) {
    m_sidebarGroup->button(0)->setChecked(true);
    if (m_contentStack)
      m_contentStack->setCurrentIndex(0);
  }

  m_connectButton->setText(tr("Connect"));
  m_cancelConnectButton->setEnabled(false);
  m_statusLabel->setText(tr("Disconnected"));
  updateStatusStyle("disconnected");
  statusBar()->showMessage(tr("Disconnected"));

  // Reset system info labels
  if (m_batteryLabel) {
    m_batteryLabel->setText(tr("Not connected"));
    Ui::setState(m_batteryLabel, "muted");
  }
  if (m_sdSpaceLabel) {
    m_sdSpaceLabel->setText(tr("Not connected"));
    Ui::setState(m_sdSpaceLabel, "muted");
  }

  if (m_cameraController)
    m_cameraController->setClient(nullptr);
  if (m_motorController)
    m_motorController->setClient(nullptr);
  if (m_focusController)
    m_focusController->setClient(nullptr);
  if (m_systemController)
    m_systemController->setClient(nullptr);
  if (m_trackingController)
    m_trackingController->setClient(nullptr);
  if (m_astroController)
    m_astroController->setClient(nullptr);
  if (m_panoramaController)
    m_panoramaController->setClient(nullptr);
  if (m_astroPanel)
    m_astroPanel->setWebSocketClient(nullptr);

  stopStreaming();

  if (m_deviceHttpGroup)
    m_deviceHttpGroup->setEnabled(false);
  if (m_deviceHttpStatusLabel)
    m_deviceHttpStatusLabel->setText(tr("Not connected"));
  if (m_systemControlGroup)
    m_systemControlGroup->setEnabled(false);
  if (m_systemControlStatusLabel)
    m_systemControlStatusLabel->setText(tr("Not connected"));
  if (m_trackingControlOverlay)
    m_trackingControlOverlay->setEnabled(false);
  if (m_trackingStatusLabel)
    m_trackingStatusLabel->setText(tr("Not connected"));
  if (m_trackingOverlay) {
    m_trackingOverlay->setSelectionEnabled(false);
    m_trackingOverlay->setTrackBoxes({});
  }
}

void MainWindow::onCancelConnectClicked() {
  if (m_wsClient) {
    m_wsClient->disconnect();
    m_wsClient->deleteLater();
    m_wsClient = nullptr;
  }

  updateSidebarForConnectionState(false);

  m_connectButton->setEnabled(true);
  m_connectButton->setText(tr("Connect"));
  m_cancelConnectButton->setEnabled(false);
  m_statusLabel->setText(tr("Cancelled"));
  updateStatusStyle("cancelled");
  statusBar()->showMessage(tr("Connection cancelled"));
}

void MainWindow::onSubnetTextChanged(const QString &text) {
  // Only update IP if it's set to a default or empty
  QString currentIp = m_ipInput->text().trimmed();
  if (currentIp.isEmpty() || currentIp.endsWith(".1") ||
      currentIp == "192.168.8.223") {
    QStringList parts = text.split('.');
    if (parts.size() >= 3) {
      QString ip =
          QString("%1.%2.%3.223").arg(parts[0]).arg(parts[1]).arg(parts[2]);
      m_ipInput->setText(ip);
    }
  }
}

void MainWindow::onWebSocketConnected() {
  qWarning() << "[MainWindow] WebSocket connected, starting streaming";
  m_connectButton->setEnabled(true);
  m_connectButton->setText(tr("Disconnect"));
  m_cancelConnectButton->setEnabled(
      false); // Can't cancel if already connected, use Disconnect
  m_statusLabel->setText(m_wsClient->isClientMode() ? tr("Connected (View Only)") : tr("Connected"));
  updateStatusStyle("ok");
  statusBar()->showMessage(m_wsClient->isClientMode() ? tr("Connected to DWARF II (View Only)") : tr("Connected to DWARF II"));

  // Sync time with DWARF device
  syncTimeWithDevice();

  if (m_deviceHttpGroup)
    m_deviceHttpGroup->setEnabled(!m_wsClient->isClientMode());
  if (m_deviceHttpStatusLabel) {
    m_deviceHttpStatusLabel->setText(
        m_wsClient->isClientMode() ? tr("View-only connection")
                                   : tr("Connected"));
  }
  if (m_systemControlGroup)
    m_systemControlGroup->setEnabled(!m_wsClient->isClientMode());
  if (m_systemControlStatusLabel) {
    m_systemControlStatusLabel->setText(
        m_wsClient->isClientMode() ? tr("View-only connection")
                                   : tr("Connected"));
  }
  if (m_trackingControlOverlay) {
    m_trackingControlOverlay->setEnabled(!m_wsClient->isClientMode());
    if (m_trackingStatusLabel) {
      m_trackingStatusLabel->setText(
          m_wsClient->isClientMode() ? tr("View-only connection") : tr("Idle"));
    }
  }

  if (m_cameraSettingsPanel) {
    m_cameraSettingsPanel->setClientMode(m_wsClient->isClientMode());
  }
  if (m_astroPanel) {
    m_astroPanel->setWebSocketClient(m_wsClient);
    m_astroPanel->setClientMode(m_wsClient->isClientMode());
  }
  if (m_motorOverlay) {
    m_motorOverlay->setClientMode(m_wsClient->isClientMode());
  }
  if (m_paramsOverlay) {
    m_paramsOverlay->setClientMode(m_wsClient->isClientMode());
  }

  // Start streaming now that we are connected
  QString ip = m_ipInput->text().trimmed();
  startStreaming(ip);

  if (m_wsClient && m_wsClient->isClientMode()) {
    if (m_panoStartButton) m_panoStartButton->setEnabled(false);
    if (m_panoStopButton) m_panoStopButton->setEnabled(false);
    if (m_panoRowsSpin) m_panoRowsSpin->setEnabled(false);
    if (m_panoColsSpin) m_panoColsSpin->setEnabled(false);
  }
  
  updateSidebarForConnectionState(true);

  // Switch to CAM tab automatically after connection
  if (m_sidebarGroup && m_sidebarGroup->button(1)) {
    // Same path as a click: also closes overlays and shows the panels
    m_sidebarGroup->button(1)->click();
  }

  // Load default parameter configuration (params_config.json)
  ensureHttpClientForCurrentIp();
  applyCachedParamsConfig();
  if (m_httpClient) {
    m_httpClient->fetchDefaultParamsConfig();
    m_httpClient->fetchDeviceInfo();
  }
}

void MainWindow::persistParamsConfig(const QJsonDocument &document) {
  const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  if (dir.isEmpty())
    return;
  QDir().mkpath(dir);
  const QString path = dir + QStringLiteral("/params_config.json");
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return;
  const QByteArray out = document.toJson(QJsonDocument::Indented);
  f.write(out);
  f.close();

  qWarning() << "[MainWindow] persisted params_config.json" << path << "bytes=" << out.size();
}

void MainWindow::applyCachedParamsConfig() {
  const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  if (dir.isEmpty())
    return;
  const QString path = dir + QStringLiteral("/params_config.json");
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return;
  const QByteArray raw = f.readAll();
  f.close();
  const QJsonDocument document = QJsonDocument::fromJson(raw);
  if (document.isNull())
    return;
  qWarning() << "[MainWindow] loaded cached params_config.json" << path << "bytes=" << raw.size();
  logParamsConfigPanoramaHints(document, QStringLiteral("cached"));
  if (m_cameraSettingsPanel)
    m_cameraSettingsPanel->applyDefaultParamsConfig(document);
  if (m_paramsOverlay)
    m_paramsOverlay->applyDefaultParamsConfig(document);
}

void MainWindow::onDefaultParamsConfigReceived(const QJsonDocument &document) {
  persistParamsConfig(document);
  logParamsConfigPanoramaHints(document, QStringLiteral("downloaded"));
  if (m_cameraSettingsPanel)
    m_cameraSettingsPanel->applyDefaultParamsConfig(document);
  if (m_paramsOverlay)
    m_paramsOverlay->applyDefaultParamsConfig(document);
}

void MainWindow::syncTimeWithDevice() {
  if (!m_systemController || !m_wsClient || !m_wsClient->isConnected()) {
    return;
  }

  m_systemController->setTime(QDateTime::currentSecsSinceEpoch());
}

void MainWindow::onWebSocketDisconnected() {
  m_connectButton->setEnabled(true);
  m_connectButton->setText(tr("Connect"));
  m_cancelConnectButton->setEnabled(false);
  m_statusLabel->setText(tr("Disconnected"));
  updateStatusStyle("disconnected");
  statusBar()->showMessage(tr("Disconnected from DWARF II"));

  updateSidebarForConnectionState(false);

  if (m_deviceHttpGroup)
    m_deviceHttpGroup->setEnabled(false);
  if (m_deviceHttpStatusLabel)
    m_deviceHttpStatusLabel->setText(tr("Not connected"));
  if (m_systemControlGroup)
    m_systemControlGroup->setEnabled(false);
  if (m_systemControlStatusLabel)
    m_systemControlStatusLabel->setText(tr("Not connected"));
  if (m_trackingControlOverlay)
    m_trackingControlOverlay->setEnabled(false);
  if (m_trackingStatusLabel)
    m_trackingStatusLabel->setText(tr("Not connected"));
}

void MainWindow::onWebSocketError(const QString &error) {
  QString text = error;
  if (m_wsClient) {
    const QString reason = m_wsClient->closeReason();
    if (reason.contains(QLatin1String("DEVICE_OCCUPIED"))) {
      text = tr("Another app is controlling the DWARF II. Close the DWARFLAB "
                "app and connect again.");
    } else if (reason.isEmpty() && m_wsClient->closeCode() == 1000 &&
               m_wsClient->closedByDevice()) {
      text = tr("The DWARF II closed the connection. It serves only one "
                "controller: this happens when another app or a second "
                "instance connects.");
    } else if (!reason.isEmpty() || m_wsClient->closeCode() != 1000) {
      text += QStringLiteral("\n(%1 %2)").arg(m_wsClient->closeCode()).arg(reason);
    }
    qWarning() << "[MainWindow] Connection lost:" << error
               << "code" << m_wsClient->closeCode() << "reason" << reason;
  }
  // The connection is gone: nothing can be stopped or asked any more
  if (m_wsClient) {
    m_wsClient->disconnect();
    m_wsClient->deleteLater();
    m_wsClient = nullptr;
  }
  onDisconnectClicked(); // Ensure full cleanup on error
  QMessageBox::critical(this, tr("Connection Error"), text);
  m_statusLabel->setText(tr("Error"));
  updateStatusStyle("error");
  statusBar()->showMessage(tr("Error: %1").arg(error));
}

void MainWindow::onCameraSourceTele() {
  m_mainStream = CameraStream::Tele;
  m_pipStream = CameraStream::Wide;
  updateCameraStreamViews();
}

void MainWindow::onCameraSourceWide() {
  m_mainStream = CameraStream::Wide;
  m_pipStream = CameraStream::Tele;
  updateCameraStreamViews();
}

void MainWindow::onMotorLeftPressed() {
  if (!m_motorController)
    return;
  int idx = 2;
  if (m_motorSpeedSlider)
    idx = m_motorSpeedSlider->value();
  static const double speedTable[5] = {0.1, 1.0, 5.0, 10.0, 30.0};
  if (idx < 0)
    idx = 0;
  else if (idx > 4)
    idx = 4;
  double speed = speedTable[idx];
  m_motorController->runMotor(DwarfMotorController::Axis::Azimuth, false,
                              speed);
}

void MainWindow::onMotorLeftReleased() {
  if (!m_motorController)
    return;
  // Stop horizontal axis (Altitude)
  m_motorController->stopMotor(DwarfMotorController::Axis::Azimuth);
}

void MainWindow::onMotorRightPressed() {
  if (!m_motorController)
    return;
  int idx = 2;
  if (m_motorSpeedSlider)
    idx = m_motorSpeedSlider->value();
  static const double speedTable[5] = {0.1, 1.0, 5.0, 10.0, 30.0};
  if (idx < 0)
    idx = 0;
  else if (idx > 4)
    idx = 4;
  double speed = speedTable[idx];
  m_motorController->runMotor(DwarfMotorController::Axis::Azimuth, true, speed);
}

void MainWindow::onMotorRightReleased() {
  if (!m_motorController)
    return;
  // Stop horizontal axis (Altitude)
  m_motorController->stopMotor(DwarfMotorController::Axis::Azimuth);
}

void MainWindow::onMotorUpPressed() {
  if (!m_motorController)
    return;
  int idx = 2;
  if (m_motorSpeedSlider)
    idx = m_motorSpeedSlider->value();
  static const double speedTable[5] = {0.1, 1.0, 5.0, 10.0, 30.0};
  if (idx < 0)
    idx = 0;
  else if (idx > 4)
    idx = 4;
  double speed = speedTable[idx];
  m_motorController->runMotor(DwarfMotorController::Axis::Altitude, true,
                              speed);
}

void MainWindow::onMotorUpReleased() {
  if (!m_motorController)
    return;
  // Stop Azimuth axis
  m_motorController->stopMotor(DwarfMotorController::Axis::Altitude);
}

void MainWindow::onMotorDownPressed() {
  if (!m_motorController)
    return;
  int idx = 2;
  if (m_motorSpeedSlider)
    idx = m_motorSpeedSlider->value();
  static const double speedTable[5] = {0.1, 1.0, 5.0, 10.0, 30.0};
  if (idx < 0)
    idx = 0;
  else if (idx > 4)
    idx = 4;
  double speed = speedTable[idx];
  m_motorController->runMotor(DwarfMotorController::Axis::Altitude, false,
                              speed);
}

void MainWindow::onFocusMinusClicked() {
  if (!m_focusController)
    return;
  m_focusController->manualStepFar();
}

void MainWindow::onFocusPlusClicked() {
  if (!m_focusController)
    return;
  m_focusController->manualStepNear();
}

void MainWindow::onFocusAutoClicked() {
  if (!m_focusController)
    return;
  m_focusController->autoFocusNormal();
}

void MainWindow::onMotorDownReleased() {
  if (!m_motorController)
    return;
  // Stop Azimuth axis
  m_motorController->stopMotor(DwarfMotorController::Axis::Altitude);
}

void MainWindow::onMainViewPointClicked(const QPointF &normalizedPos) {
  if (!m_motorController)
    return;

  if (m_mainStream != CameraStream::Wide)
    return;

  if (m_dualCameraLinkageMode && m_wideStream) {
    const QSize imageSize = m_wideStream->currentFrame().size();
    if (imageSize.isValid() && imageSize.width() > 0 && imageSize.height() > 0) {
      const double u = qBound(0.0, (normalizedPos.x() + 1.0) * 0.5, 1.0);
      const double v = qBound(0.0, (normalizedPos.y() + 1.0) * 0.5, 1.0);
      const int x =
          qBound(0, static_cast<int>(std::lround(u * (imageSize.width() - 1))),
                 imageSize.width() - 1);
      const int y =
          qBound(0, static_cast<int>(std::lround(v * (imageSize.height() - 1))),
                 imageSize.height() - 1);
      m_motorController->dualCameraLinkage(x, y);
      statusBar()->showMessage(
          tr("Dual-camera linkage at %1, %2").arg(x).arg(y), 3000);
    }
    return;
  }

  double nx = normalizedPos.x();
  double ny = normalizedPos.y();

  const double deadZone = 0.1;

  double speed = 5.0;
  m_clickMove.setRemainingTime(1000);

  double absNx = std::fabs(nx);
  double absNy = std::fabs(ny);

  int baseMs = 800;

  if (absNx > deadZone) {
    bool dirRight = (nx > 0.0);
    int durationMs = static_cast<int>(baseMs * absNx);
    if (durationMs < 150)
      durationMs = 150;
    m_motorController->runMotor(DwarfMotorController::Axis::Azimuth, dirRight,
                                speed);
    QTimer::singleShot(durationMs, this, [this]() {
      if (m_motorController)
        m_motorController->stopMotor(DwarfMotorController::Axis::Azimuth);
    });
  }

  if (absNy > deadZone) {
    bool dirUp = (ny < 0.0);
    int durationMs = static_cast<int>(baseMs * absNy);
    if (durationMs < 150)
      durationMs = 150;
    m_motorController->runMotor(DwarfMotorController::Axis::Altitude, dirUp,
                                speed);
    QTimer::singleShot(durationMs, this, [this]() {
      if (m_motorController)
        m_motorController->stopMotor(DwarfMotorController::Axis::Altitude);
    });
  }
}

void MainWindow::onOpenGalleryClicked() {
  QString ip = m_ipInput ? m_ipInput->text().trimmed() : QString();
  if (ip.isEmpty())
    return;

  // Delete any open lightbox BEFORE clearing lists - must delete immediately
  if (m_currentLightbox) {
    delete m_currentLightbox;
    m_currentLightbox = nullptr;
  }

  ensureHttpClientForCurrentIp();
  if (!m_httpClient)
    return;

  if (m_openGalleryButton)
    m_openGalleryButton->setEnabled(false);
  if (m_mediaPhotoList)
    m_mediaPhotoList->clear();
  if (m_mediaVideoList)
    m_mediaVideoList->clear();
  if (m_mediaBurstList)
    m_mediaBurstList->clear();
  if (m_mediaAstroList)
    m_mediaAstroList->clear();
  if (m_mediaPanoList)
    m_mediaPanoList->clear();

  m_httpClient->fetchMediaList();
}

void MainWindow::onMediaListReceived(const QJsonDocument &document) {
  if (m_openGalleryButton)
    m_openGalleryButton->setEnabled(true);

  QJsonArray files;
  if (document.isArray())
    files = document.array();
  else
    files = document.object().value(QStringLiteral("data")).toArray();

  // If we are waiting for a capture filename, try to resolve it from this list.
  if (m_pendingCaptureLookup.active && !files.isEmpty()) {
    QString bestName;
    qint64 bestTs = -1;
    QString bestThumb;

    const bool wantTele = (m_pendingCaptureLookup.expectedKind ==
                           DwarfCameraController::CameraKind::Tele);

    for (const QJsonValue &v : files) {
      QJsonObject obj = v.toObject();
      const int mediaType = obj.value(QStringLiteral("mediaType")).toInt(-1);
      if (mediaType != m_pendingCaptureLookup.expectedMediaType)
        continue;

      QString filePath = obj.value(QStringLiteral("filePath")).toString();
      QString fileNameField = obj.value(QStringLiteral("fileName")).toString();

      QString baseName;
      if (!filePath.isEmpty()) {
        QFileInfo fi(filePath);
        baseName = fi.fileName();
      }
      if (baseName.isEmpty())
        baseName = fileNameField;

      // Try to infer Tele/Wide
      const int camId = obj.value(QStringLiteral("camId")).toInt(-1);
      bool matchesKind = false;
      if (camId != -1) {
        // Firmware varies; don't hard-fail on camId, but use as hint.
        if (wantTele)
          matchesKind = (camId == 1);
        else
          matchesKind = (camId == 2);
      }
      if (!matchesKind && !baseName.isEmpty()) {
        if (wantTele)
          matchesKind = baseName.contains("TELE", Qt::CaseInsensitive);
        else
          matchesKind = baseName.contains("WIDE", Qt::CaseInsensitive);
      }

      // Timestamp heuristics (field names vary by firmware)
      qint64 ts = -1;
      if (obj.contains(QStringLiteral("createTime")))
        ts = static_cast<qint64>(obj.value(QStringLiteral("createTime")).toDouble(-1));
      else if (obj.contains(QStringLiteral("create_time")))
        ts = static_cast<qint64>(obj.value(QStringLiteral("create_time")).toDouble(-1));
      else if (obj.contains(QStringLiteral("timestamp")))
        ts = static_cast<qint64>(obj.value(QStringLiteral("timestamp")).toDouble(-1));

      if (baseName.isEmpty())
        continue;

      // Prefer entries matching kind; otherwise still allow newest as fallback.
      const int score = matchesKind ? 1 : 0;
      const int bestScore = (!bestName.isEmpty() &&
                             ((wantTele && bestName.contains("TELE", Qt::CaseInsensitive)) ||
                              (!wantTele && bestName.contains("WIDE", Qt::CaseInsensitive))))
                                ? 1
                                : 0;

      const bool choose = bestName.isEmpty() ||
                          (score > bestScore) ||
                          (score == bestScore && ts != -1 && (bestTs == -1 || ts > bestTs));

      if (choose) {
        bestName = baseName;
        bestTs = ts;
        // Preview source: thumbnailPath preferred, fallback to filePath
        bestThumb = obj.value(QStringLiteral("thumbnailPath")).toString();
        if (bestThumb.isEmpty())
          bestThumb = filePath;

        // Some firmwares return panorama thumbnail names as relative (e.g. "00_00.jpg").
        // In that case, resolve it relative to the filePath directory.
        if (m_pendingCaptureLookup.expectedMediaType == 5 &&
            !bestThumb.isEmpty() && !bestThumb.startsWith('/') &&
            !filePath.isEmpty() && filePath.startsWith('/')) {
          qWarning() << "[MainWindow] Panorama relative thumbnail detected:" << bestThumb
                     << "filePath=" << filePath;
          const QString dir = QFileInfo(filePath).path();
          bestThumb = dir + '/' + bestThumb;
        }
      }
    }

    if (!bestName.isEmpty()) {
      setCaptureStatusTextAllPanels(
          QStringLiteral("%1 %2").arg(m_pendingCaptureLookup.prefix, bestName));

      if (m_pendingCaptureLookup.expectedMediaType == 5 && m_panoRunActive) {
        m_panoRunActive = false;
        if (m_panoStatusLabel) {
          m_panoStatusLabel->setText(QObject::tr("Completed (%1 x %2)")
                                         .arg(m_panoRunRows)
                                         .arg(m_panoRunCols));
          Ui::setState(m_panoStatusLabel, "muted");
        }
        if (m_panoStartButton)
          m_panoStartButton->setEnabled(true);
        if (m_panoStopButton)
          m_panoStopButton->setEnabled(false);
      }

      // Try to show a preview thumbnail under the filename (photo/panorama).
      if ((m_pendingCaptureLookup.expectedMediaType == 1 ||
           m_pendingCaptureLookup.expectedMediaType == 5) &&
          !bestThumb.isEmpty()) {
        QString ip = m_ipInput ? m_ipInput->text().trimmed() : QString();
        if (!ip.isEmpty()) {
          if (!m_ftpDownloader) {
            m_ftpDownloader = new DwarfFtpDownloader(this);
            connect(m_ftpDownloader, &DwarfFtpDownloader::downloadStarted, this,
                    &MainWindow::onDownloadStarted);
            connect(m_ftpDownloader, &DwarfFtpDownloader::downloadFinished, this,
                    &MainWindow::onDownloadFinished);
            connect(m_ftpDownloader, &DwarfFtpDownloader::downloadError, this,
                    &MainWindow::onDownloadError);
          }

          m_ftpDownloader->downloadThumbnail(
              ip, bestThumb,
              [this](const QByteArray &data) {
                if (data.isEmpty())
                  return;
                QImage img;
                if (!img.loadFromData(data))
                  return;
                setCapturePreviewAllPanels(m_cameraSettingsPanel, m_paramsOverlay,
                                           QPixmap::fromImage(img));
              });
        }
      }

      m_pendingCaptureLookup.active = false;
      m_pendingCaptureLookup.attempts = 0;
    } else {
      // Long exposures can take time before the file appears in the album.
      // Poll a few times before giving up.
      if (m_pendingCaptureLookup.attempts < 20) {
        m_pendingCaptureLookup.attempts++;
        if (m_httpClient) {
          QTimer::singleShot(1000, this, [this]() {
            if (m_httpClient && m_pendingCaptureLookup.active)
              m_httpClient->fetchMediaList();
          });
        }
      }
    }
  }

  if (!m_mediaTabs)
    return;

  // Delete any open lightbox before clearing lists - must delete immediately
  if (m_currentLightbox) {
    delete m_currentLightbox;
    m_currentLightbox = nullptr;
  }

  // Clear pending thumbnail downloads to avoid stale references
  m_pendingThumbnails.clear();
  m_thumbnailsLoading = 0;

  if (m_mediaPhotoList)
    m_mediaPhotoList->clear();
  if (m_mediaVideoList)
    m_mediaVideoList->clear();
  if (m_mediaBurstList)
    m_mediaBurstList->clear();
  if (m_mediaAstroList)
    m_mediaAstroList->clear();
  if (m_mediaPanoList)
    m_mediaPanoList->clear();

  if (files.isEmpty()) {
    if (m_mediaPhotoList)
      m_mediaPhotoList->addItem(tr("No media found"));
    return;
  }

  for (const QJsonValue &v : files) {
    QJsonObject obj = v.toObject();
    QString filePath = obj.value(QStringLiteral("filePath")).toString();
    QString fileNameField = obj.value(QStringLiteral("fileName")).toString();

    QString baseName;
    if (!filePath.isEmpty()) {
      QFileInfo fi(filePath);
      baseName = fi.fileName();
    }
    if (baseName.isEmpty())
      baseName = fileNameField;

    if (baseName.isEmpty()) {
      baseName = obj.value(QStringLiteral("name")).toString();
      if (baseName.isEmpty())
        baseName = obj.value(QStringLiteral("filename")).toString();
      if (baseName.isEmpty())
        baseName = obj.value(QStringLiteral("file")).toString();
      if (baseName.isEmpty())
        baseName = obj.value(QStringLiteral("path")).toString();
    }

    int mediaType = obj.value(QStringLiteral("mediaType")).toInt(-1);
    int camId = obj.value(QStringLiteral("camId")).toInt(-1);

    // Display name: just the filename (Tele/Wide is already in the name)
    QString display = baseName;
    if (display.isEmpty())
      display =
          QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));

    QListWidget *target = nullptr;
    switch (mediaType) {
    case 1:
      target = m_mediaPhotoList;
      break;
    case 2:
      target = m_mediaVideoList;
      break;
    case 3:
      target = m_mediaBurstList;
      break;
    case 4:
      target = m_mediaAstroList;
      break;
    case 5:
      target = m_mediaPanoList;
      break;
    default:
      target = nullptr;
      break;
    }

    if (target) {
      QListWidgetItem *item = new QListWidgetItem(display, target);
      item->setData(Qt::UserRole, obj);
      item->setTextAlignment(Qt::AlignHCenter | Qt::AlignBottom);

      // Queue thumbnail for loading - store safe reference, not raw pointer
      QString thumbnailPath =
          obj.value(QStringLiteral("thumbnailPath")).toString();
      if (!thumbnailPath.isEmpty()) {
        PendingThumbnail pending;
        pending.list = target;
        pending.row = target->count() - 1; // Just added item
        pending.path = thumbnailPath;
        m_pendingThumbnails.append(pending);
      } else {
        qDebug() << "[MainWindow] No thumbnail for:" << baseName
                 << "mediaType:" << mediaType;
      }
    }
  }

  // Configure list widgets for icon mode with grid layout
  // Thumbnails are landscape (16:9), so height is ~67% of width
  int thumbHeight = THUMBNAIL_SIZE * 2 / 3; // ~80px for 120px width
  for (QListWidget *list :
       {m_mediaPhotoList, m_mediaVideoList, m_mediaBurstList, m_mediaAstroList,
        m_mediaPanoList}) {
    if (list) {
      list->setViewMode(QListView::IconMode);
      list->setIconSize(QSize(THUMBNAIL_SIZE, thumbHeight));
      list->setGridSize(QSize(THUMBNAIL_SIZE + 20, thumbHeight + 45));
      list->setSpacing(6);
      list->setResizeMode(QListView::Adjust);
      list->setWordWrap(true);
      list->setUniformItemSizes(false);
      list->setMovement(QListView::Static);
    }
  }

  // Start loading thumbnails
  loadThumbnails();
}

void MainWindow::loadThumbnails() {
  if (m_pendingThumbnails.isEmpty())
    return;

  QString ip = m_ipInput ? m_ipInput->text().trimmed() : QString();
  if (ip.isEmpty())
    return;

  if (!m_ftpDownloader) {
    m_ftpDownloader = new DwarfFtpDownloader(this);
    connect(m_ftpDownloader, &DwarfFtpDownloader::downloadStarted, this,
            &MainWindow::onDownloadStarted);
    connect(m_ftpDownloader, &DwarfFtpDownloader::downloadFinished, this,
            &MainWindow::onDownloadFinished);
    connect(m_ftpDownloader, &DwarfFtpDownloader::downloadError, this,
            &MainWindow::onDownloadError);
  }

  // Load thumbnails in batches (max 5 concurrent)
  while (!m_pendingThumbnails.isEmpty() && m_thumbnailsLoading < 5) {
    PendingThumbnail pending = m_pendingThumbnails.takeFirst();

    // Skip if list was deleted or row is invalid
    if (!pending.list || pending.row < 0 ||
        pending.row >= pending.list->count())
      continue;

    if (pending.path.isEmpty())
      continue;

    m_thumbnailsLoading++;

    // Capture safe references for callback
    QPointer<QListWidget> capturedList = pending.list;
    int capturedRow = pending.row;
    QString capturedPath = pending.path;

    m_ftpDownloader->downloadThumbnail(
        ip, pending.path,
        [this, capturedList, capturedRow,
         capturedPath](const QByteArray &data) {
          if (m_thumbnailsLoading > 0)
            m_thumbnailsLoading--;

          if (!data.isEmpty() && capturedList && capturedRow >= 0 &&
              capturedRow < capturedList->count()) {
            QListWidgetItem *currentItem = capturedList->item(capturedRow);
            if (currentItem)
              setItemThumbnail(currentItem, data);
          }

          // Continue loading more thumbnails
          QTimer::singleShot(50, this, &MainWindow::loadThumbnails);
        });
  }
}

void MainWindow::setItemThumbnail(QListWidgetItem *item,
                                  const QByteArray &data) {
  if (!item || data.isEmpty())
    return;

  QImage image;
  if (image.loadFromData(data)) {
    // Scale to fit width, keep aspect ratio (landscape thumbnails)
    int thumbHeight = THUMBNAIL_SIZE * 2 / 3;
    QPixmap pixmap = QPixmap::fromImage(
        image.scaled(THUMBNAIL_SIZE, thumbHeight, Qt::KeepAspectRatio,
                     Qt::SmoothTransformation));
    item->setIcon(QIcon(pixmap));
  } else {
    qWarning() << "[MainWindow] Failed to decode thumbnail image, size:"
               << data.size();
  }
}

void MainWindow::onChangeDownloadDirClicked() {
  QString startDir = m_downloadDir;
  if (startDir.isEmpty()) {
    startDir =
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (startDir.isEmpty())
      startDir = QDir::homePath();
  }

  QString dir = QFileDialog::getExistingDirectory(
      this, tr("Select download folder"), startDir,
      QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
  if (dir.isEmpty())
    return;

  m_downloadDir = dir;
  if (m_downloadDirEdit)
    m_downloadDirEdit->setText(dir);

  saveSettings();
}

void MainWindow::onMediaItemClicked(QListWidgetItem *item) {
  if (!item)
    return;

  // Find which list widget this item belongs to
  QListWidget *listWidget = item->listWidget();
  if (!listWidget)
    return;

  int currentIndex = listWidget->row(item);
  if (currentIndex < 0)
    return;

  const int count = listWidget->count();
  if (count <= 0)
    return;

  // Build media list and thumbnails from the whole QListWidget
  QVector<QJsonObject> mediaList(count);
  QVector<QPixmap> thumbnails(count);
  for (int i = 0; i < count; ++i) {
    QListWidgetItem *it = listWidget->item(i);
    if (!it)
      continue;

    QVariant d = it->data(Qt::UserRole);
    if (d.isValid())
      mediaList[i] = d.toJsonObject();

    QIcon ic = it->icon();
    if (!ic.isNull())
      thumbnails[i] = ic.pixmap(500, 350);
  }

  if (mediaList.isEmpty())
    return;

  // Delete any existing lightbox first
  if (m_currentLightbox) {
    delete m_currentLightbox;
    m_currentLightbox = nullptr;
  }

  MediaLightbox *lightbox = new MediaLightbox(this);
  lightbox->setDeviceIp(m_ipInput ? m_ipInput->text().trimmed() : QString());
  lightbox->setMediaList(mediaList, currentIndex, thumbnails);
  m_currentLightbox = lightbox;

  connect(lightbox, &MediaLightbox::rawDownloadRequested, this,
          [this](const QString &sessionDir) {
            QString target = m_downloadDir;
            if (target.isEmpty())
              target = QStandardPaths::writableLocation(
                  QStandardPaths::DownloadLocation);
            // Owned by the main window: stays open when the preview closes
            auto *dialog = new RawDownloadDialog(
                m_ipInput->text().trimmed(), sessionDir, target, this);
            dialog->show();
          });

  connect(lightbox, &MediaLightbox::downloadRequested, this,
          [this](const QJsonObject &mediaInfo) {
            // Create a temporary item to trigger download
            QListWidgetItem tempItem;
            tempItem.setData(Qt::UserRole, mediaInfo);
            onMediaItemActivated(&tempItem);
          });

  connect(
      lightbox, &MediaLightbox::deleteRequested, this,
      [this, lightbox](const QJsonObject &mediaInfo) {
        QString filePath =
            mediaInfo.value(QStringLiteral("filePath")).toString();
        QString fileName =
            mediaInfo.value(QStringLiteral("fileName")).toString();
        if (fileName.isEmpty()) {
          QFileInfo fi(filePath);
          fileName = fi.fileName();
        }

        // Confirm deletion
        QString question =
            tr("Are you sure you want to delete '%1' from the DWARF II?")
                .arg(fileName);
        if (mediaInfo.value(QStringLiteral("mediaType")).toInt() == 4) {
          question += QStringLiteral("\n\n") +
                      tr("This is an astro session: the device may delete the "
                         "whole session including its raw frames.");
        }
        QMessageBox::StandardButton reply = QMessageBox::question(
            this, tr("Delete Media"), question,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

        if (reply == QMessageBox::Yes) {
          statusBar()->showMessage(tr("Deleting %1...").arg(fileName), 0);

          // Try HTTP delete first (network)
          if (m_httpClient) {
            auto deleteContext = new QObject(this);
            
            // HTTP Success handler
            connect(m_httpClient, &DwarfHttpClient::mediaDeleted, deleteContext,
                    [this, fileName, lightbox, deleteContext](const QString &path) {
                      Q_UNUSED(path);
                      statusBar()->showMessage(tr("Deleted %1 via HTTP").arg(fileName), 3000);
                      if (lightbox) {
                        lightbox->close();
                      }
                      if (m_httpClient) {
                        m_httpClient->fetchMediaList();
                      }
                      deleteContext->deleteLater();
                    });

            // HTTP Error handler - fallback to MTP
            connect(m_httpClient, &DwarfHttpClient::deleteError, deleteContext,
                    [this, fileName, filePath, lightbox, deleteContext](const QString &path, const QString &error) {
                      Q_UNUSED(path);
                      
                      // Check if error is "not implemented"
                      if (error.contains("not implemented", Qt::CaseInsensitive)) {
                        qDebug() << "[Delete] HTTP not supported, trying MTP...";
                        statusBar()->showMessage(tr("HTTP delete not supported, trying USB/MTP..."), 0);
                        
                        // Initialize MTP client if needed
                        if (!m_mtpClient) {
                          m_mtpClient = new DwarfMtpClient(this);
                        }
                        
                        if (!m_mtpClient->isSupported()) {
                          statusBar()->showMessage(tr("MTP not supported on this platform"), 5000);
                          QMessageBox::warning(this, tr("Delete Failed"),
                                             tr("Neither HTTP nor MTP delete is supported.\n\n"
                                                "Please delete files using the official DWARF app."));
                          deleteContext->deleteLater();
                          return;
                        }
                        
                        // Check if MTP tools are available
                        if (!m_mtpClient->checkTools()) {
                          statusBar()->showMessage(tr("MTP tools not installed"), 5000);
                          
                          QString installMsg;
#ifdef Q_OS_LINUX
                          installMsg = tr("Install MTP tools with:\nsudo apt-get install mtp-tools");
#elif defined(Q_OS_MACOS)
                          installMsg = tr("Install MTP tools with:\nbrew install libmtp");
#else
                          installMsg = tr("Connect DWARF II via USB and try again.");
#endif
                          
                          QMessageBox::information(this, tr("MTP Tools Required"),
                                                 tr("MTP delete requires USB connection and tools.\n\n%1")
                                                   .arg(installMsg));
                          deleteContext->deleteLater();
                          return;
                        }
                        
                        // Try MTP delete
                        m_mtpClient->deleteFile(filePath, 
                          [this, fileName, lightbox, deleteContext](bool success, const QString &mtpError) {
                            if (success) {
                              statusBar()->showMessage(tr("Deleted %1 via MTP").arg(fileName), 3000);
                              if (lightbox) {
                                lightbox->close();
                              }
                              if (m_httpClient) {
                                m_httpClient->fetchMediaList();
                              }
                            } else {
                              statusBar()->showMessage(tr("MTP delete failed: %1").arg(mtpError), 5000);
                              QMessageBox::warning(this, tr("Delete Failed"),
                                                 tr("Could not delete '%1' via MTP:\n%2\n\n"
                                                    "Make sure DWARF II is connected via USB.")
                                                   .arg(fileName, mtpError));
                            }
                            deleteContext->deleteLater();
                          });
                        
                      } else {
                        // Other HTTP error
                        statusBar()->showMessage(tr("HTTP delete failed: %1").arg(error), 5000);
                        QMessageBox::warning(this, tr("Delete Failed"),
                                           tr("Could not delete '%1' via HTTP:\n%2")
                                             .arg(fileName, error));
                        deleteContext->deleteLater();
                      }
                    });

            m_httpClient->deleteMedia(
                filePath, mediaInfo.value(QStringLiteral("mediaType")).toInt(),
                mediaInfo.value(QStringLiteral("fileName")).toString());
            
          } else {
            QMessageBox::warning(this, tr("Delete Failed"),
                               tr("Not connected to DWARF II."));
          }
        }
      });

  lightbox->show();
}

void MainWindow::onMediaItemActivated(QListWidgetItem *item) {
  if (!item)
    return;

  QVariant data = item->data(Qt::UserRole);
  if (!data.isValid())
    return;

  QJsonObject obj = data.toJsonObject();
  QString filePath = obj.value(QStringLiteral("filePath")).toString();
  QString fileName = obj.value(QStringLiteral("fileName")).toString();
  int mediaType = obj.value(QStringLiteral("mediaType")).toInt(0);

  if (fileName.isEmpty()) {
    QFileInfo fi(filePath);
    fileName = fi.fileName();
  }

  if (filePath.isEmpty()) {
    statusBar()->showMessage(tr("No file path available"), 3000);
    return;
  }

  QString ip = m_ipInput ? m_ipInput->text().trimmed() : QString();
  if (ip.isEmpty()) {
    statusBar()->showMessage(tr("No DWARF IP configured"), 3000);
    return;
  }

  if (m_downloadDir.isEmpty()) {
    statusBar()->showMessage(tr("No download folder configured"), 3000);
    return;
  }

  // Create subdirectory based on media type
  QString subDir;
  switch (mediaType) {
  case 1:
    subDir = QStringLiteral("Photos");
    break;
  case 2:
    subDir = QStringLiteral("Videos");
    break;
  case 3:
    subDir = QStringLiteral("Burst");
    break;
  case 4:
    subDir = QStringLiteral("Astro");
    break;
  case 5:
    subDir = QStringLiteral("Panorama");
    break;
  default:
    subDir = QStringLiteral("Other");
    break;
  }

  QString targetDir = QDir(m_downloadDir).filePath(subDir);
  QDir().mkpath(targetDir);
  if (!m_ftpDownloader) {
    m_ftpDownloader = new DwarfFtpDownloader(this);
    connect(m_ftpDownloader, &DwarfFtpDownloader::downloadStarted, this,
            &MainWindow::onDownloadStarted);
    connect(m_ftpDownloader, &DwarfFtpDownloader::downloadFinished, this,
            &MainWindow::onDownloadFinished);
    connect(m_ftpDownloader, &DwarfFtpDownloader::downloadError, this,
            &MainWindow::onDownloadError);
  }

  m_ftpDownloader->downloadFile(ip, filePath, targetDir);
}

void MainWindow::onDownloadStarted(const QString &fileName) {
  statusBar()->showMessage(tr("Downloading %1...").arg(fileName));
}

void MainWindow::onDownloadFinished(const QString &fileName,
                                    const QString &localPath) {
  Q_UNUSED(localPath);
  statusBar()->showMessage(tr("Downloaded %1").arg(fileName), 5000);
}

void MainWindow::onDownloadError(const QString &fileName,
                                 const QString &error) {
  statusBar()->showMessage(tr("Download failed: %1 - %2").arg(fileName, error),
                           5000);
}

void MainWindow::onMediaListError(const QString &error) {
  if (m_openGalleryButton)
    m_openGalleryButton->setEnabled(true);
  if (!m_mediaPhotoList)
    return;

  m_mediaPhotoList->addItem(tr("Error: %1").arg(error));
}

void MainWindow::onPipStreamClicked() {
  if (m_contentStack && m_contentStack->currentIndex() == 3) {
    // In panorama mode, keep WIDE as the main stream.
    if (m_mainStream != CameraStream::Wide || m_pipStream != CameraStream::Tele) {
      m_mainStream = CameraStream::Wide;
      m_pipStream = CameraStream::Tele;
      updateCameraStreamViews();
    }
    return;
  }

  qWarning() << "[MainWindow] PiP double-click: BEFORE switch mainStream="
             << (m_mainStream == CameraStream::Tele ? "Tele" : "Wide")
             << "pipStream="
             << (m_pipStream == CameraStream::Tele ? "Tele" : "Wide");

  std::swap(m_mainStream, m_pipStream);

  qWarning() << "[MainWindow] PiP double-click: AFTER swap mainStream="
             << (m_mainStream == CameraStream::Tele ? "Tele" : "Wide")
             << "pipStream="
             << (m_pipStream == CameraStream::Tele ? "Tele" : "Wide");

  updateCameraStreamViews();
  qWarning()
      << "[MainWindow] PiP double-click: updateCameraStreamViews finished";
}

void MainWindow::updateOverlayPositions() {
  if (m_mainVideoWidget && m_trackingOverlay) {
    m_trackingOverlay->setGeometry(m_mainVideoWidget->rect());
    if (m_trackingOverlay->isVisible())
      m_trackingOverlay->raise();
    if (m_streamNameOverlay)
      m_streamNameOverlay->raise();
    if (m_pipContainer)
      m_pipContainer->raise();
  }

  // After a window resize the PiP view must not be left outside
  if (m_mainVideoWidget && m_mainVideoWidget->isVisible() && m_pipContainer) {
    const QSize area = m_mainVideoWidget->size();
    m_pipContainer->move(
        qBound(0, m_pipContainer->x(),
               qMax(0, area.width() - m_pipContainer->width())),
        qBound(0, m_pipContainer->y(),
               qMax(0, area.height() - m_pipContainer->height())));
  }

  if (m_starMapOverlayContainer && m_mainStreamView) {
    QPoint streamPos = m_mainStreamView->mapTo(centralWidget(), QPoint(0, 0));
    m_starMapOverlayContainer->move(streamPos);
    m_starMapOverlayContainer->resize(m_mainStreamView->size());
    if (m_starMapOverlayEnabled) {
      m_starMapOverlayContainer->raise();
    }
  }

  if (m_astroTabsOverlayContainer && m_mainStreamView) {
    const QPoint streamPos = m_mainStreamView->mapTo(centralWidget(), QPoint(0, 0));
    const int tabW = m_astroTabsOverlayBar ? m_astroTabsOverlayBar->sizeHint().width() : 320;
    const int tabH = m_astroTabsOverlayBar ? m_astroTabsOverlayBar->sizeHint().height() : 32;
    m_astroTabsOverlayContainer->move(streamPos + QPoint(10, 10));
    m_astroTabsOverlayContainer->resize(tabW, tabH);
    if (m_astroTabsOverlayContainer->isVisible()) {
      m_astroTabsOverlayContainer->raise();
    }
  }

  if (m_galleryOverlayContainer && m_mainStreamView) {
    const QPoint streamPos = m_mainStreamView->mapTo(centralWidget(), QPoint(0, 0));
    m_galleryOverlayContainer->move(streamPos);
    m_galleryOverlayContainer->resize(m_mainStreamView->size());
    if (m_galleryOverlayEnabled)
      m_galleryOverlayContainer->raise();
  }

  updatePanoramaGridOverlayTarget();
}

void MainWindow::onStarMapOverlayRequested(bool enabled) {
  m_starMapOverlayEnabled = enabled;
  updateOverlayVisibility();

  updateOverlayVisibility();

  if (!m_starMapOverlayContainer || !m_astroPanel)
    return;

  QWidget *starMapContent = m_astroPanel->starMapContentWidget();
  if (!starMapContent)
    return;

  auto *overlayLayout = qobject_cast<QVBoxLayout *>(m_starMapOverlayContainer->layout());
  if (!overlayLayout) {
    overlayLayout = new QVBoxLayout(m_starMapOverlayContainer);
    overlayLayout->setContentsMargins(0, 0, 0, 0);
    overlayLayout->setSpacing(0);
  }

  const bool astroSelected = m_contentStack && (m_contentStack->currentWidget() == m_astroPanel);
  if (m_astroTabsOverlayContainer) {
    m_astroTabsOverlayContainer->setVisible(astroSelected && enabled);
    if (astroSelected && enabled)
      m_astroTabsOverlayContainer->raise();
  }

  if (enabled) {
    if (m_contentStack)
      m_contentStack->setVisible(false);

    if (auto *starMapTabLayout = m_astroPanel->starMapTabLayout()) {
      starMapTabLayout->removeWidget(starMapContent);
    }

    starMapContent->setParent(m_starMapOverlayContainer);
    overlayLayout->addWidget(starMapContent);
    starMapContent->show();

    m_starMapOverlayContainer->setVisible(true);
    updateOverlayPositions();
    m_starMapOverlayContainer->raise();
    if (m_astroTabsOverlayContainer && m_astroTabsOverlayContainer->isVisible())
      m_astroTabsOverlayContainer->raise();
    return;
  }

  // Restore
  overlayLayout->removeWidget(starMapContent);
  starMapContent->setParent(m_astroPanel->starMapTabWidget());
  if (auto *starMapTabLayout = m_astroPanel->starMapTabLayout()) {
    starMapTabLayout->insertWidget(0, starMapContent, 1);
  }
  starMapContent->show();

  m_starMapOverlayContainer->setVisible(false);
  if (m_contentStack && !m_galleryOverlayEnabled)
    m_contentStack->setVisible(true);

  updateOverlayVisibility();
}

void MainWindow::resizeEvent(QResizeEvent *event) {
  QMainWindow::resizeEvent(event);
  updateOverlayPositions();
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event) {
  if (obj == m_mainVideoWidget && event->type() == QEvent::Resize) {
    updateOverlayPositions();
  }
  return QMainWindow::eventFilter(obj, event);
}

void MainWindow::onCameraTeleMessage(uint32_t cmd, const QByteArray &data) {
  qWarning() << "[MainWindow] onCameraTeleMessage cmd" << cmd << "data size"
             << data.size();

  // Forward to camera controller for parameter handling
  if (m_cameraController) {
    m_cameraController->handleCameraMessage(1, cmd, data);
  }

  if (cmd == 10000) { // CMD_CAMERA_TELE_OPEN_CAMERA
    dwarf::ComResponse res;
    if (res.ParseFromArray(data.data(), data.size())) {
      if (res.code() == 0 || res.code() == 374) {
        qDebug() << "Tele camera opened (code" << res.code()
                 << "), starting MJPEG stream...";
        QString ip = m_ipInput->text().trimmed();
        // Use MJPEG stream on port 8092 instead of RTSP on 554
        // RTSP port 554 is often closed/refused, while MJPEG works in Python
        // legacy app
        const QUrl teleUrl(QStringLiteral("http://%1:8092/mainstream").arg(ip));
        if (m_teleStream) {
          m_teleStream->start(teleUrl);
        }
        updateStreamRouting();
        // Ensure overlays stay on top after video starts
        if (m_streamNameOverlay)
          m_streamNameOverlay->raise();
        if (m_pipContainer)
          m_pipContainer->raise();

        // Fetch current camera parameters to sync UI
        if (m_cameraController) {
          m_cameraController->fetchAllParams(
              DwarfCameraController::CameraKind::Tele);
        }
      } else {
        qWarning() << "Failed to open Tele camera, code:" << res.code();
      }
    } else {
      qWarning() << "[MainWindow] Failed to parse Tele ComResponse for cmd"
                 << cmd;
    }
  }
}

void MainWindow::onCameraWideMessage(uint32_t cmd, const QByteArray &data) {
  qWarning() << "[MainWindow] onCameraWideMessage cmd" << cmd << "data size"
             << data.size();

  // Forward to camera controller for parameter handling
  if (m_cameraController) {
    m_cameraController->handleCameraMessage(2, cmd, data);
  }

  if (cmd == 12000) { // CMD_CAMERA_WIDE_OPEN_CAMERA
    dwarf::ComResponse res;
    if (res.ParseFromArray(data.data(), data.size())) {
      if (res.code() == 0 || res.code() == 374) {
        qDebug() << "Wide camera opened (code" << res.code()
                 << "), starting MJPEG stream...";
        QString ip = m_ipInput->text().trimmed();
        // Use MJPEG stream on port 8092 instead of RTSP on 554
        const QUrl wideUrl(
            QStringLiteral("http://%1:8092/secondstream").arg(ip));
        if (m_wideStream) {
          m_wideStream->start(wideUrl);
        }
        updateStreamRouting();
        // Ensure overlays stay on top after video starts
        if (m_streamNameOverlay)
          m_streamNameOverlay->raise();
        if (m_pipContainer)
          m_pipContainer->raise();

        // Fetch current camera parameters to sync UI
        if (m_cameraController) {
          m_cameraController->fetchAllParams(
              DwarfCameraController::CameraKind::Wide);
        }
      } else {
        qWarning() << "Failed to open Wide camera, code:" << res.code();
      }
    } else {
      qWarning() << "[MainWindow] Failed to parse Wide ComResponse for cmd"
                 << cmd;
    }
  }
}

MainWindow::~MainWindow() {
  saveSettings();
  AppConfig::instance()->save();
}

void MainWindow::loadSettings() {
  AppConfig *cfg = AppConfig::instance();
  
  // Connection settings
  if (m_ipInput) {
    QString lastIp = cfg->getValue("connection", "last_ip", "").toString();
    if (!lastIp.isEmpty())
      m_ipInput->setText(lastIp);
  }
  
  if (m_subnetInput) {
    QString subnet = cfg->getValue("connection", "subnet", "192.168.88").toString();
    m_subnetInput->setText(subnet);
  }
  
  if (m_clientModeCheck) {
    bool clientMode = cfg->getValue("connection", "client_mode", false).toBool();
    m_clientModeCheck->setChecked(clientMode);
  }
  
  // Panorama settings
  if (m_panoRowsSpin) {
    int rows = cfg->getValue("panorama", "rows", 3).toInt();
    m_panoRowsSpin->setValue(rows);
  }
  
  if (m_panoColsSpin) {
    int cols = cfg->getValue("panorama", "cols", 3).toInt();
    m_panoColsSpin->setValue(cols);
  }
  
  // Download directory
  if (m_downloadDirEdit) {
    QString downloadDir = cfg->getValue("media", "download_dir", 
      QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).toString();
    m_downloadDirEdit->setText(downloadDir);
    m_downloadDir = downloadDir;
  }

  // Firmware (cached from scan/previous selection)
  if (m_firmwareLabel) {
    QString fw = cfg->getValue("connection", "last_firmware", "").toString();
    m_firmwareLabel->setText(fw.isEmpty() ? "--" : fw);
  }
  setCurrentDeviceName(
      cfg->getValue("connection", "last_device_name", "").toString());
  if (m_firmwareUploadPathEdit) {
    m_firmwareUploadPathEdit->setText(
        cfg->getValue("connection", "firmware_upload_path", "").toString());
  }

  // Display / overlay settings
  // Always start on the first tab (Scan/Connect) to ensure clean UI state
  if (m_contentStack) {
    m_contentStack->setCurrentIndex(0);
    if (m_sidebarGroup) {
      if (auto *btn = m_sidebarGroup->button(0)) {
        const QSignalBlocker blocker(btn);
        btn->setChecked(true);
      }
    }
  }

  if (m_motorOverlayToggleButton) {
    const bool v = cfg->getValue("display", "motor_overlay_visible", true).toBool();
    const QSignalBlocker blocker(m_motorOverlayToggleButton);
    m_motorOverlayToggleButton->setChecked(v);
    m_motorOverlayUserVisible = v;
  }

  if (m_paramsOverlayToggleButton) {
    const bool v = cfg->getValue("display", "params_overlay_visible", true).toBool();
    const QSignalBlocker blocker(m_paramsOverlayToggleButton);
    m_paramsOverlayToggleButton->setChecked(v);
    m_paramsOverlayUserVisible = v;
  }

  if (m_trackingOverlayToggleButton) {
    const bool v =
        cfg->getValue("display", "tracking_overlay_visible", true).toBool();
    const QSignalBlocker blocker(m_trackingOverlayToggleButton);
    m_trackingOverlayToggleButton->setChecked(v);
    m_trackingOverlayUserVisible = v;
  }

  m_starMapOverlayEnabled = cfg->getValue("display", "starmap_overlay_enabled", false).toBool();
  m_galleryOverlayEnabled = cfg->getValue("display", "gallery_overlay_enabled", false).toBool();

  const int mainStream = cfg->getValue("display", "main_stream", 0).toInt();
  m_mainStream = (mainStream == 1) ? CameraStream::Wide : CameraStream::Tele;
  // Not read back: older files can hold the same camera for both views, and
  // then swapping them does nothing
  m_pipStream = (m_mainStream == CameraStream::Tele) ? CameraStream::Wide
                                                     : CameraStream::Tele;
  updateCameraStreamViews();

  if (m_pipContainer) {
    const int x = cfg->getValue("display", "pip_x", m_pipContainer->x()).toInt();
    const int y = cfg->getValue("display", "pip_y", m_pipContainer->y()).toInt();
    m_pipContainer->move(x, y);
  }

  updateOverlayVisibility();
  
  // Load panel settings
  if (m_cameraSettingsPanel) {
    QJsonObject camSettings = cfg->getSection("camera_settings");
    if (!camSettings.isEmpty()) {
      // Camera settings will be loaded by the panel itself
    }
  }
  
  if (m_astroPanel) {
    QJsonObject astroSettings = cfg->getSection("astro_settings");
    if (!astroSettings.isEmpty()) {
      // Astro settings will be loaded by the panel itself
    }
  }
  
  qDebug() << "[MainWindow] Settings loaded from" << cfg->configFilePath();
}

void MainWindow::saveSettings() {
  AppConfig *cfg = AppConfig::instance();
  
  // Connection settings
  if (m_ipInput) {
    cfg->setValue("connection", "last_ip", m_ipInput->text());
  }
  
  if (m_subnetInput) {
    cfg->setValue("connection", "subnet", m_subnetInput->text());
  }
  
  if (m_clientModeCheck) {
    cfg->setValue("connection", "client_mode", m_clientModeCheck->isChecked());
  }
  
  // Panorama settings
  if (m_panoRowsSpin) {
    cfg->setValue("panorama", "rows", m_panoRowsSpin->value());
  }
  
  if (m_panoColsSpin) {
    cfg->setValue("panorama", "cols", m_panoColsSpin->value());
  }
  
  // Download directory
  if (m_downloadDirEdit) {
    cfg->setValue("media", "download_dir", m_downloadDirEdit->text());
  }
  cfg->setValue("connection", "last_device_name", m_currentDeviceName);
  if (m_firmwareUploadPathEdit) {
    cfg->setValue("connection", "firmware_upload_path",
                  m_firmwareUploadPathEdit->text());
  }
  
  // Save panel settings
  if (m_cameraSettingsPanel) {
    m_cameraSettingsPanel->saveSettings();
  }
  
  if (m_astroPanel) {
    m_astroPanel->saveSettings();
  }

  // Display / overlay settings
  if (m_contentStack)
    cfg->setValue("display", "last_tab", m_contentStack->currentIndex());

  cfg->setValue("display", "motor_overlay_visible", m_motorOverlayUserVisible);
  cfg->setValue("display", "params_overlay_visible", m_paramsOverlayUserVisible);
  cfg->setValue("display", "tracking_overlay_visible",
                m_trackingOverlayUserVisible);
  cfg->setValue("display", "starmap_overlay_enabled", m_starMapOverlayEnabled);
  cfg->setValue("display", "gallery_overlay_enabled", m_galleryOverlayEnabled);

  cfg->setValue("display", "main_stream", (m_mainStream == CameraStream::Wide) ? 1 : 0);
  cfg->setValue("display", "pip_stream", (m_pipStream == CameraStream::Wide) ? 1 : 0);

  if (m_pipContainer) {
    cfg->setValue("display", "pip_x", m_pipContainer->x());
    cfg->setValue("display", "pip_y", m_pipContainer->y());
  }

  cfg->save();

  qDebug() << "[MainWindow] Settings saved to" << cfg->configFilePath();
}
