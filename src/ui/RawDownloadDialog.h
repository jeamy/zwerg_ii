#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

class DwarfFtpClient;
class QLabel;
class QProgressBar;
class QPushButton;

// Downloads the raw frames (FITS) of one astro session over FTP into
// <targetDir>/<session folder>/. Files already there in full are skipped, so an
// interrupted download continues where it stopped.
class RawDownloadDialog : public QDialog {
  Q_OBJECT

public:
  RawDownloadDialog(const QString &ip, const QString &sessionDir,
                    const QString &targetDir, QWidget *parent = nullptr);

  void reject() override;

private:
  struct RawFile {
    QString name;
    qint64 size = 0;
  };

  void readListing(const QByteArray &listing);
  void start();
  void fetchNext();
  void finish();

  QString m_ip;
  QString m_remoteDir; // as the FTP server names it (without /sdcard)
  QString m_localDir;
  QVector<RawFile> m_files;
  qint64 m_total = 0;
  qint64 m_done = 0;
  int m_next = 0;
  int m_failed = 0;
  int m_attempts = 0;
  bool m_running = false;

  DwarfFtpClient *m_ftp;
  QLabel *m_status;
  QProgressBar *m_progress;
  QPushButton *m_startButton;
  QPushButton *m_closeButton;
};
