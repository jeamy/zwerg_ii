#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QVector>

class DwarfFtpDownloader;

class MediaLightbox : public QDialog {
  Q_OBJECT

public:
  explicit MediaLightbox(QWidget *parent = nullptr);

  // Device to load full size images from; without it only thumbnails are shown
  void setDeviceIp(const QString &ip) { m_ip = ip; }

  void setMedia(const QJsonObject &mediaInfo, const QPixmap &thumbnail);
  void setMediaList(const QVector<QJsonObject> &list, int currentIndex,
                    const QVector<QPixmap> &thumbnails = {});

signals:
  void downloadRequested(const QJsonObject &mediaInfo);
  void deleteRequested(const QJsonObject &mediaInfo);
  // sessionDir: the astro session folder on the device
  void rawDownloadRequested(const QString &sessionDir);

protected:
  void keyPressEvent(QKeyEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void showEvent(QShowEvent *event) override;

private slots:
  void navigatePrev();
  void navigateNext();
  void updateCurrentItem();

private:
  QLabel *m_imageLabel;
  QLabel *m_infoLabel;
  QLabel *m_counterLabel;
  QPushButton *m_prevButton;
  QPushButton *m_nextButton;
  QPushButton *m_downloadButton;
  QPushButton *m_deleteButton;
  QPushButton *m_closeButton;
  QPushButton *m_rawButton;
  QString m_sessionDir;
  QJsonObject m_mediaInfo;
  QVector<QJsonObject> m_mediaList;
  QVector<QPixmap> m_thumbnails;
  int m_currentIndex;

  // The thumbnail is shown at once, the full image replaces it when loaded
  void renderImage();
  void loadFullImage();
  QString m_ip;
  QString m_info;      // text below the image, without the size
  QPixmap m_pixmap;    // what is shown: thumbnail or full image
  QString m_fullPath;  // image the current item needs, empty for videos
  bool m_fullShown = false;
  DwarfFtpDownloader *m_downloader = nullptr;
};
