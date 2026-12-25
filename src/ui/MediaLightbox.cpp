#include "UiBehaviour.h"
#include "MediaLightbox.h"
#include "../net/DwarfFtpDownloader.h"
#include <QImageReader>
#include <QResizeEvent>
#include <QTimer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QVBoxLayout>

MediaLightbox::MediaLightbox(QWidget *parent)
    : QDialog(parent), m_imageLabel(new QLabel(this)),
      m_infoLabel(new QLabel(this)), m_counterLabel(new QLabel(this)),
      m_prevButton(new QPushButton(tr("\u25c0 Prev"), this)),
      m_nextButton(new QPushButton(tr("Next \u25b6"), this)),
      m_downloadButton(new QPushButton(tr("Download"), this)),
      m_deleteButton(new QPushButton(tr("🗑 Delete"), this)),
      m_closeButton(new QPushButton(tr("Close"), this)),
      m_rawButton(new QPushButton(tr("Download raw frames"), this)),
      m_currentIndex(-1) {

  setWindowTitle(tr("Media Preview"));
  setMinimumSize(600, 500);

  // Image display
  m_imageLabel->setAlignment(Qt::AlignCenter);
  m_imageLabel->setMinimumSize(500, 350);
  // The picture follows the window, not the other way round
  m_imageLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  m_imageLabel->setObjectName("lightboxImage");

  // Info label
  m_infoLabel->setWordWrap(true);
  m_infoLabel->setTextFormat(Qt::RichText);

  // Counter label
  m_counterLabel->setAlignment(Qt::AlignCenter);

  // Navigation buttons
  QHBoxLayout *navLayout = new QHBoxLayout;
  navLayout->addWidget(m_prevButton);
  navLayout->addStretch();
  navLayout->addWidget(m_counterLabel);
  navLayout->addStretch();
  navLayout->addWidget(m_nextButton);

  // Action buttons
  Ui::setVariant(m_deleteButton, "danger");
  QHBoxLayout *buttonLayout = new QHBoxLayout;
  buttonLayout->addWidget(m_deleteButton);
  buttonLayout->addStretch();
  buttonLayout->addWidget(m_rawButton);
  buttonLayout->addWidget(m_downloadButton);
  buttonLayout->addWidget(m_closeButton);

  // Main layout
  QVBoxLayout *mainLayout = new QVBoxLayout(this);
  mainLayout->addLayout(navLayout);
  mainLayout->addWidget(m_imageLabel, 1);
  mainLayout->addWidget(m_infoLabel);
  mainLayout->addLayout(buttonLayout);

  connect(m_prevButton, &QPushButton::clicked, this,
          &MediaLightbox::navigatePrev);
  connect(m_nextButton, &QPushButton::clicked, this,
          &MediaLightbox::navigateNext);

  connect(m_downloadButton, &QPushButton::clicked, this, [this]() {
    emit downloadRequested(m_mediaInfo);
  });

  m_rawButton->setVisible(false);
  connect(m_rawButton, &QPushButton::clicked, this,
          [this]() { emit rawDownloadRequested(m_sessionDir); });

  connect(m_deleteButton, &QPushButton::clicked, this, [this]() {
    emit deleteRequested(m_mediaInfo);
  });

  connect(m_closeButton, &QPushButton::clicked, this, &QDialog::reject);

  // Initially hide navigation if no list
  m_prevButton->setVisible(false);
  m_nextButton->setVisible(false);
  m_counterLabel->setVisible(false);
}

void MediaLightbox::setMedia(const QJsonObject &mediaInfo,
                             const QPixmap &thumbnail) {
  m_mediaInfo = mediaInfo;

  m_pixmap = thumbnail;
  m_fullShown = false;
  renderImage();

  // Build info text
  QString filePath = mediaInfo.value("filePath").toString();
  QString fileName = QFileInfo(filePath).fileName();
  if (fileName.isEmpty())
    fileName = mediaInfo.value("fileName").toString();

  int mediaType = mediaInfo.value("mediaType").toInt(-1);
  QString typeStr;
  switch (mediaType) {
  case 1:
    typeStr = tr("Photo");
    break;
  case 2:
    typeStr = tr("Video");
    break;
  case 3:
    typeStr = tr("Burst");
    break;
  case 4:
    typeStr = tr("Astro");
    break;
  case 5:
    typeStr = tr("Panorama");
    break;
  default:
    typeStr = tr("Unknown");
    break;
  }

  int camId = mediaInfo.value("camId").toInt(-1);
  QString camStr = (camId == 0) ? tr("Tele") : (camId == 1) ? tr("Wide") : "";

  QString info = QStringLiteral("<b>%1</b><br>").arg(fileName);
  info += QStringLiteral("%1: %2").arg(tr("Type"), typeStr);
  if (!camStr.isEmpty())
    info += QStringLiteral(" | %1: %2").arg(tr("Camera"), camStr);

  m_info = info;
  // Astro sessions keep their single frames beside the stacked picture
  m_sessionDir = mediaInfo.value("astroImageDetails")
                     .toObject()
                     .value("srcDir")
                     .toString();
  if (m_sessionDir.isEmpty() && mediaType == 4)
    m_sessionDir = QFileInfo(filePath).path();
  m_rawButton->setVisible(mediaType == 4 && !m_sessionDir.isEmpty());
  m_infoLabel->setText(info);

  setWindowTitle(fileName);

  const QString suffix = QFileInfo(filePath).suffix().toLower();
  const bool isImage = suffix == QLatin1String("jpg") ||
                       suffix == QLatin1String("jpeg") ||
                       suffix == QLatin1String("png");
  m_fullPath = isImage ? filePath : QString();
  loadFullImage();
}

void MediaLightbox::loadFullImage() {
  if (m_ip.isEmpty() || m_fullPath.isEmpty() || m_fullShown)
    return;
  if (!m_downloader) {
    // Own connection, so the gallery's thumbnail queue does not delay it
    m_downloader = new DwarfFtpDownloader(this);
    connect(m_downloader, &DwarfFtpDownloader::downloadError, this, [this]() {
      m_infoLabel->setText(m_info + QStringLiteral(" | ") +
                           tr("Full image could not be loaded (is the DWARF II on?)"));
    });
  }
  m_infoLabel->setText(m_info + QStringLiteral(" | ") +
                       tr("Loading full image..."));
  // One at a time: while paging quickly, only the current item is fetched next
  if (m_downloader->isBusy())
    return;

  const QString path = m_fullPath;
  m_downloader->downloadThumbnail(
      m_ip, path, [this, path](const QByteArray &data) {
        if (path != m_fullPath) {
          QTimer::singleShot(100, this, [this]() { loadFullImage(); });
          return;
        }
        QImageReader::setAllocationLimit(1024); // MB, for large panoramas
        QPixmap full;
        if (!full.loadFromData(data)) {
          m_infoLabel->setText(m_info + QStringLiteral(" | ") +
                               tr("Full image could not be loaded (is the DWARF II on?)"));
          return;
        }
        m_pixmap = full;
        m_fullShown = true;
        m_infoLabel->setText(m_info + QStringLiteral(" | %1 × %2")
                                          .arg(full.width())
                                          .arg(full.height()));
        renderImage();
      });
}

void MediaLightbox::renderImage() {
  if (m_pixmap.isNull()) {
    m_imageLabel->setPixmap(QPixmap());
    return;
  }
  const qreal ratio = devicePixelRatioF();
  QSize target = (m_imageLabel->size() - QSize(20, 20)) * ratio;
  // Never enlarge the full image beyond its own pixels
  if (m_fullShown)
    target = target.boundedTo(m_pixmap.size());
  QPixmap scaled = m_pixmap.scaled(target, Qt::KeepAspectRatio,
                                   Qt::SmoothTransformation);
  scaled.setDevicePixelRatio(ratio);
  m_imageLabel->setPixmap(scaled);
}

void MediaLightbox::resizeEvent(QResizeEvent *event) {
  QDialog::resizeEvent(event);
  renderImage();
}

void MediaLightbox::showEvent(QShowEvent *event) {
  QDialog::showEvent(event);
  // Open large: most of the main window
  if (const QWidget *main = parentWidget())
    resize(main->window()->size() * 0.85);
  renderImage();
}

void MediaLightbox::setMediaList(const QVector<QJsonObject> &list,
                                 int currentIndex,
                                 const QVector<QPixmap> &thumbnails) {
  m_mediaList = list;
  m_thumbnails = thumbnails;

  if (m_mediaList.isEmpty()) {
    m_currentIndex = -1;
    m_prevButton->setVisible(false);
    m_nextButton->setVisible(false);
    m_counterLabel->setVisible(false);
    return;
  }

  if (currentIndex < 0 || currentIndex >= m_mediaList.size())
    m_currentIndex = 0;
  else
    m_currentIndex = currentIndex;

  bool multi = (m_mediaList.size() > 1);
  m_prevButton->setVisible(multi);
  m_nextButton->setVisible(multi);
  m_counterLabel->setVisible(multi);

  updateCurrentItem();
}

void MediaLightbox::navigatePrev() {
  if (m_mediaList.isEmpty() || m_currentIndex <= 0)
    return;

  --m_currentIndex;
  updateCurrentItem();
}

void MediaLightbox::navigateNext() {
  if (m_mediaList.isEmpty() || m_currentIndex >= m_mediaList.size() - 1)
    return;

  ++m_currentIndex;
  updateCurrentItem();
}

void MediaLightbox::updateCurrentItem() {
  if (m_mediaList.isEmpty() || m_currentIndex < 0 ||
      m_currentIndex >= m_mediaList.size())
    return;

  const QJsonObject &obj = m_mediaList.at(m_currentIndex);

  QPixmap thumb;
  if (m_currentIndex >= 0 && m_currentIndex < m_thumbnails.size())
    thumb = m_thumbnails.at(m_currentIndex);

  setMedia(obj, thumb);

  // Update navigation state and counter
  m_prevButton->setEnabled(m_currentIndex > 0);
  m_nextButton->setEnabled(m_currentIndex < m_mediaList.size() - 1);
  m_counterLabel->setText(
      tr("%1 / %2").arg(m_currentIndex + 1).arg(m_mediaList.size()));
}

void MediaLightbox::keyPressEvent(QKeyEvent *event) {
  switch (event->key()) {
  case Qt::Key_Left:
    navigatePrev();
    break;
  case Qt::Key_Right:
    navigateNext();
    break;
  case Qt::Key_Escape:
    reject();
    break;
  default:
    QDialog::keyPressEvent(event);
  }
}

