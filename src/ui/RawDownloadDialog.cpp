#include "RawDownloadDialog.h"
#include "../net/DwarfFtpClient.h"
#include "UiBehaviour.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QVBoxLayout>

RawDownloadDialog::RawDownloadDialog(const QString &ip,
                                     const QString &sessionDir,
                                     const QString &targetDir, QWidget *parent)
    : QDialog(parent), m_ip(ip), m_remoteDir(sessionDir),
      m_ftp(new DwarfFtpClient(this)), m_status(new QLabel(this)),
      m_progress(new QProgressBar(this)),
      m_startButton(new QPushButton(tr("Download"), this)),
      m_closeButton(new QPushButton(tr("Cancel"), this)) {
  if (m_remoteDir.startsWith(QLatin1String("/sdcard")))
    m_remoteDir.remove(0, 7);
  while (m_remoteDir.endsWith('/'))
    m_remoteDir.chop(1);
  const QString session = QFileInfo(m_remoteDir).fileName();
  m_localDir = QDir(targetDir).filePath(session);

  setWindowTitle(tr("Raw frames"));
  setMinimumWidth(520);
  auto *name = new QLabel(session, this);
  name->setObjectName("selectedObjectLabel");
  name->setWordWrap(true);
  m_status->setWordWrap(true);
  m_status->setText(tr("Reading the file list..."));
  m_progress->setRange(0, 1000);
  m_progress->setValue(0);
  m_startButton->setEnabled(false);
  Ui::setVariant(m_startButton, "primary");

  auto *buttons = new QHBoxLayout;
  buttons->addStretch();
  buttons->addWidget(m_startButton);
  buttons->addWidget(m_closeButton);
  auto *layout = new QVBoxLayout(this);
  layout->addWidget(name);
  layout->addWidget(m_status);
  layout->addWidget(m_progress);
  layout->addLayout(buttons);

  connect(m_startButton, &QPushButton::clicked, this,
          &RawDownloadDialog::start);
  connect(m_closeButton, &QPushButton::clicked, this,
          &RawDownloadDialog::reject);

  m_ftp->listDirectory(m_ip, m_remoteDir,
                       [this](bool ok, const QByteArray &listing) {
                         if (ok)
                           readListing(listing);
                         else
                           m_status->setText(
                               tr("The file list could not be read. Is the DWARF II "
                                  "still on and in the network?"));
                       });
}

void RawDownloadDialog::readListing(const QByteArray &listing) {
  static const QRegularExpression space(QStringLiteral("\\s+"));
  const QStringList lines = QString::fromUtf8(listing).split('\n');
  for (const QString &line : lines) {
    // -rw-r--r-- 1 user group SIZE month day time NAME
    const QStringList part = line.trimmed().split(space);
    if (part.size() < 9 || !part.first().startsWith('-'))
      continue;
    const QString file = part.mid(8).join(' ');
    if (!file.endsWith(QLatin1String(".fits"), Qt::CaseInsensitive) ||
        file.contains('/'))
      continue;
    m_files.append({file, part.at(4).toLongLong()});
    m_total += m_files.last().size;
  }

  if (m_files.isEmpty()) {
    m_status->setText(tr("This session has no raw frames on the device."));
    m_closeButton->setText(tr("Close"));
    return;
  }
  m_status->setText(
      tr("%1 files, %2. Target folder: %3")
          .arg(m_files.size())
          .arg(QLocale().formattedDataSize(m_total), m_localDir));
  m_startButton->setEnabled(true);
}

void RawDownloadDialog::start() {
  if (!QDir().mkpath(m_localDir)) {
    m_status->setText(tr("The target folder could not be created: %1")
                          .arg(m_localDir));
    return;
  }
  qint64 missing = 0;
  for (const RawFile &file : m_files) {
    if (QFileInfo(QDir(m_localDir).filePath(file.name)).size() != file.size)
      missing += file.size;
  }
  const qint64 free = QStorageInfo(m_localDir).bytesAvailable();
  if (free >= 0 && free < missing) {
    m_status->setText(tr("Not enough space: %1 needed, %2 free.")
                          .arg(QLocale().formattedDataSize(missing),
                               QLocale().formattedDataSize(free)));
    return;
  }
  m_startButton->setEnabled(false);
  m_running = true;
  m_next = 0;
  m_failed = 0;
  m_done = 0;
  fetchNext();
}

void RawDownloadDialog::fetchNext() {
  // Skip what is already there in full
  while (m_next < m_files.size() &&
         QFileInfo(QDir(m_localDir).filePath(m_files[m_next].name)).size() ==
             m_files[m_next].size) {
    m_done += m_files[m_next].size;
    ++m_next;
    m_attempts = 0;
  }
  m_progress->setValue(m_total > 0 ? int(m_done * 1000 / m_total) : 0);
  if (m_next >= m_files.size()) {
    finish();
    return;
  }

  const RawFile file = m_files[m_next];
  m_status->setText(tr("File %1 of %2, %3 of %4")
                        .arg(m_next + 1)
                        .arg(m_files.size())
                        .arg(QLocale().formattedDataSize(m_done),
                             QLocale().formattedDataSize(m_total)));
  m_ftp->downloadToMemory(
      m_ip, m_remoteDir + '/' + file.name, [this, file](const QByteArray &data) {
        bool ok = data.size() == file.size;
        if (ok) {
          // Write beside the target and rename: no half file under the name
          const QString path = QDir(m_localDir).filePath(file.name);
          QFile part(path + QStringLiteral(".part"));
          ok = part.open(QIODevice::WriteOnly) &&
               part.write(data) == data.size();
          part.close();
          QFile::remove(path);
          ok = ok && part.rename(path);
          if (!ok) {
            part.remove();
            m_status->setText(tr("Writing failed: %1").arg(path));
            m_running = false;
            m_startButton->setEnabled(true);
            return;
          }
        }
        if (!ok && ++m_attempts < 3) {
          fetchNext();
          return;
        }
        if (!ok)
          ++m_failed;
        m_done += file.size;
        ++m_next;
        m_attempts = 0;
        fetchNext();
      });
}

void RawDownloadDialog::finish() {
  m_running = false;
  m_progress->setValue(1000);
  if (m_failed == 0) {
    m_status->setText(tr("Done: %1 files in %2")
                          .arg(m_files.size())
                          .arg(m_localDir));
  } else {
    m_status->setText(
        tr("%1 of %2 files failed. Start again to fetch the missing ones.")
            .arg(m_failed)
            .arg(m_files.size()));
    m_startButton->setEnabled(true);
  }
  m_closeButton->setText(tr("Close"));
}

void RawDownloadDialog::reject() {
  // Deleting the client aborts the transfer under way
  delete m_ftp;
  m_ftp = nullptr;
  QDialog::reject();
  deleteLater();
}
