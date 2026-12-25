#include "DwarfCameraController.h"

#include "notify.pb.h"
#include "ProtobufHelper.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

using dwarf::ReqOpenCamera;
using dwarf::ReqPhoto;
using dwarf::ReqBurst;
using dwarf::ReqStartTimelapsePhoto;
using dwarf::ReqStartRecord;
using dwarf::ReqStopRecord;
namespace {
inline int clampInt(int value, int minV, int maxV) {
  return std::max(minV, std::min(maxV, value));
}

inline void appendVarint(QByteArray &data, quint64 value) {
  while (value >= 0x80) {
    data.append(static_cast<char>((value & 0x7F) | 0x80));
    value >>= 7;
  }
  data.append(static_cast<char>(value));
}

// proto3 field: zero values are omitted
inline void appendField(QByteArray &data, int field, quint64 value) {
  if (value == 0)
    return;
  data.append(static_cast<char>(field << 3));
  appendVarint(data, value);
}

inline quint64 int32Bits(int value) {
  return static_cast<quint64>(static_cast<qint64>(value));
}

constexpr quint32 kModuleShooting = 14;
constexpr quint32 kModuleParams = 15;
constexpr quint32 kCmdGetShootingMode = 16405;
constexpr quint32 kCmdShootingModeChanged = 15261;
constexpr quint32 kCmdSetExposure = 16700;
constexpr quint32 kCmdSetGain = 16701;
constexpr quint32 kCmdSetWhiteBalance = 16702;
constexpr quint32 kCmdSetIntParam = 16703;
constexpr quint32 kCmdNotifyParam = 15264;
} // namespace

DwarfCameraController::DwarfCameraController(QObject *parent)
    : QObject(parent), m_client(nullptr) {
  m_refreshTimer.setSingleShot(true);
  m_refreshTimer.setInterval(300);
  connect(&m_refreshTimer, &QTimer::timeout, this,
          &DwarfCameraController::requestShootingMode);
}

void DwarfCameraController::setClient(DwarfWebSocketClient *client) {
  m_client = client;
  m_refreshTimer.stop();
  m_modeId = 0;
  m_cameras[0] = CameraParams();
  m_cameras[1] = CameraParams();
  if (!m_client) {
    m_teleCameraOpenRequested = false;
    m_wideCameraOpenRequested = false;
    m_teleRecordModeOpenAttempted = false;
    return;
  }
  connect(m_client, &DwarfWebSocketClient::connected, this,
          [this]() { m_refreshTimer.start(); });
}

void DwarfCameraController::openCamera(CameraKind kind, bool binning,
                                       int rtspEncodeType) {
  qWarning() << "[DwarfCameraController] openCamera kind"
             << static_cast<int>(kind) << "binning" << binning
             << "rtspEncodeType" << rtspEncodeType;
  if (!m_client || !m_client->isConnected()) {
    qWarning()
        << "[DwarfCameraController] Cannot open camera, client not connected";
    emit errorOccurred("Camera client not connected");
    return;
  }

  ReqOpenCamera req;
  req.set_binning(binning);
  req.set_rtsp_encode_type(rtspEncodeType);

  if (kind == CameraKind::Tele) {
    m_teleCameraOpenRequested = true;
    m_teleLastBinning = binning;
    m_teleLastRtspEncodeType = rtspEncodeType;
  } else {
    m_wideCameraOpenRequested = true;
    m_wideLastBinning = binning;
    m_wideLastRtspEncodeType = rtspEncodeType;
  }

  qDebug() << "Sending OpenCamera for kind" << (int)kind << "binning"
           << binning;

  const QByteArray data = ProtobufHelper::serialize(req);
  m_client->sendCommand(moduleIdFor(kind), cmdOpenCameraFor(kind), data);

  // Fetch initial parameters to sync local state
  fetchAllParams(kind);
}

void DwarfCameraController::closeCamera(CameraKind kind) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  if (kind == CameraKind::Tele)
    m_teleCameraOpenRequested = false;
  else
    m_wideCameraOpenRequested = false;

  if (kind == CameraKind::Tele)
    m_teleRecordModeOpenAttempted = false;

  m_client->sendCommand(moduleIdFor(kind), cmdCloseCameraFor(kind),
                        QByteArray());
}

void DwarfCameraController::takePhoto(CameraKind kind) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  ReqPhoto req;
  const QByteArray data = ProtobufHelper::serialize(req);
  m_client->sendCommand(moduleIdFor(kind), cmdPhotoFor(kind), data);
}

void DwarfCameraController::startBurst(CameraKind kind) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  ReqBurst req;
  const QByteArray data = ProtobufHelper::serialize(req);
  m_client->sendCommand(moduleIdFor(kind), cmdStartBurstFor(kind), data);
}

void DwarfCameraController::stopBurst(CameraKind kind) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  m_client->sendCommand(moduleIdFor(kind), cmdStopBurstFor(kind), QByteArray());
}

void DwarfCameraController::startTimelapse(CameraKind kind) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  ReqStartTimelapsePhoto req;
  const QByteArray data = ProtobufHelper::serialize(req);
  m_client->sendCommand(moduleIdFor(kind), cmdStartTimelapseFor(kind), data);
}

void DwarfCameraController::stopTimelapse(CameraKind kind) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  m_client->sendCommand(moduleIdFor(kind), cmdStopTimelapseFor(kind),
                        QByteArray());
}

void DwarfCameraController::startRecord(CameraKind kind) {
  if (kind != CameraKind::Tele) {
    qWarning() << "Video recording is only supported for TELE camera";
    emit errorOccurred("Video recording is only supported for TELE camera");
    return;
  }
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  // Firmware hint for TELE: recording may require TELE camera opened with rtsp_encode_type=1 (1080p).
  if (!m_teleRecordModeOpenAttempted && m_teleLastRtspEncodeType != 1) {
    m_teleRecordModeOpenAttempted = true;
    openCamera(CameraKind::Tele, m_teleLastBinning, 1);
    QTimer::singleShot(600, this, [this]() {
      if (!m_client || !m_client->isConnected())
        return;
      ReqStartRecord req;
      const QByteArray data = ProtobufHelper::serialize(req);
      m_client->sendCommand(moduleIdFor(CameraKind::Tele),
                            cmdStartRecordFor(CameraKind::Tele), data);
    });
    return;
  }

  if (!m_teleCameraOpenRequested) {
    openCamera(CameraKind::Tele, m_teleLastBinning, m_teleLastRtspEncodeType);
    QTimer::singleShot(600, this, [this]() {
      if (!m_client || !m_client->isConnected())
        return;
      ReqStartRecord req;
      const QByteArray data = ProtobufHelper::serialize(req);
      m_client->sendCommand(moduleIdFor(CameraKind::Tele),
                            cmdStartRecordFor(CameraKind::Tele), data);
    });
    return;
  }

  ReqStartRecord req;
  const QByteArray data = ProtobufHelper::serialize(req);
  m_client->sendCommand(moduleIdFor(kind), cmdStartRecordFor(kind), data);
}

void DwarfCameraController::stopRecord(CameraKind kind) {
  if (kind != CameraKind::Tele) {
    qWarning() << "Video recording is only supported for TELE camera";
    emit errorOccurred("Video recording is only supported for TELE camera");
    return;
  }
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  ReqStopRecord req;
  const QByteArray data = ProtobufHelper::serialize(req);
  m_client->sendCommand(moduleIdFor(kind), cmdStopRecordFor(kind), data);
}

DwarfCameraController::Param
DwarfCameraController::param(CameraKind kind, const QString &name) const {
  return m_cameras[static_cast<int>(kind)].params.value(name);
}

void DwarfCameraController::setParam(CameraKind kind, const QString &name,
                                     quint32 cmd, int mode, int value) {
  if (!m_client || !m_client->isConnected()) {
    emit errorOccurred("Camera client not connected");
    return;
  }

  Param p = param(kind, name);
  if (p.id == 0) {
    qWarning() << "[DwarfCameraController] No parameter" << name
               << "for camera" << static_cast<int>(kind) << "in mode"
               << m_modeId;
    emit errorOccurred(
        QStringLiteral("Camera parameter not available: %1").arg(name));
    m_refreshTimer.start();
    return;
  }
  p.mode = mode;
  p.value = value;
  m_cameras[static_cast<int>(kind)].params.insert(name, p);

  QByteArray data;
  appendField(data, 1, p.id);
  if (cmd == kCmdSetIntParam) {
    appendField(data, 2, int32Bits(value));
  } else {
    appendField(data, 2, int32Bits(mode));
    appendField(data, 3, int32Bits(value));
  }
  qDebug() << "[DwarfCameraController] set" << name << "mode" << mode
           << "value" << value << "cmd" << cmd;
  m_client->sendCommand(kModuleParams, cmd, data);
}

void DwarfCameraController::setExposureMode(CameraKind kind, int mode) {
  setParam(kind, "exp", kCmdSetExposure, clampInt(mode, 0, 1),
           param(kind, "exp").value);
  m_refreshTimer.start();
}

void DwarfCameraController::setExposureIndex(CameraKind kind, int index) {
  setParam(kind, "exp", kCmdSetExposure, 1, index);
  m_refreshTimer.start();
}

void DwarfCameraController::setGainIndex(CameraKind kind, int index) {
  // The device only offers manual gain
  setParam(kind, "gain", kCmdSetGain, 1, index);
}

void DwarfCameraController::setIrCut(CameraKind kind, int value) {
  if (kind != CameraKind::Tele)
    return;
  setParam(kind, "filterType", kCmdSetIntParam, 0, clampInt(value, 0, 1));
}

void DwarfCameraController::setWhiteBalanceMode(CameraKind kind, int mode) {
  setParam(kind, "wb", kCmdSetWhiteBalance, clampInt(mode, 0, 1),
           param(kind, "wb").value);
  m_refreshTimer.start();
}

void DwarfCameraController::setWhiteBalanceByTemperature(CameraKind kind,
                                                         int kelvin) {
  setParam(kind, "wb", kCmdSetWhiteBalance, 1, kelvin);
}

void DwarfCameraController::setBrightness(CameraKind kind, int value) {
  setParam(kind, "brightness", kCmdSetIntParam, 0, clampInt(value, -100, 100));
}

int DwarfCameraController::brightness(CameraKind kind) const {
  return param(kind, "brightness").value;
}

void DwarfCameraController::setContrast(CameraKind kind, int value) {
  setParam(kind, "contrast", kCmdSetIntParam, 0, clampInt(value, -100, 100));
}

int DwarfCameraController::contrast(CameraKind kind) const {
  return param(kind, "contrast").value;
}

void DwarfCameraController::setHue(CameraKind kind, int value) {
  setParam(kind, "hue", kCmdSetIntParam, 0, clampInt(value, -180, 180));
}

int DwarfCameraController::hue(CameraKind kind) const {
  return param(kind, "hue").value;
}

void DwarfCameraController::setSaturation(CameraKind kind, int value) {
  setParam(kind, "saturation", kCmdSetIntParam, 0, clampInt(value, -100, 100));
}

int DwarfCameraController::saturation(CameraKind kind) const {
  return param(kind, "saturation").value;
}

void DwarfCameraController::setSharpness(CameraKind kind, int value) {
  setParam(kind, "sharpness", kCmdSetIntParam, 0, clampInt(value, 0, 100));
}

int DwarfCameraController::sharpness(CameraKind kind) const {
  return param(kind, "sharpness").value;
}

bool DwarfCameraController::irCutEnabled(CameraKind kind) const {
  return param(kind, "filterType").value != 0;
}

int DwarfCameraController::exposureMode(CameraKind kind) const {
  return param(kind, "exp").mode;
}

int DwarfCameraController::exposureIndex(CameraKind kind) const {
  return param(kind, "exp").value;
}

int DwarfCameraController::gainIndex(CameraKind kind) const {
  return param(kind, "gain").value;
}

int DwarfCameraController::whiteBalanceMode(CameraKind kind) const {
  return param(kind, "wb").mode;
}

int DwarfCameraController::whiteBalanceTemperature(CameraKind kind) const {
  return param(kind, "wb").value;
}

QVector<QPair<int, QString>>
DwarfCameraController::exposureOptions(CameraKind kind) const {
  return m_cameras[static_cast<int>(kind)].exposureOptions;
}

QVector<QPair<int, int>>
DwarfCameraController::gainOptions(CameraKind kind) const {
  return m_cameras[static_cast<int>(kind)].gainOptions;
}

void DwarfCameraController::fetchAllParams(CameraKind) {
  m_refreshTimer.start();
}

void DwarfCameraController::requestShootingMode() {
  if (m_client && m_client->isConnected())
    m_client->sendCommand(kModuleShooting, kCmdGetShootingMode, QByteArray());
}

void DwarfCameraController::loadParams(int modeId) {
  if (!m_client)
    return;
  QNetworkRequest request(QUrl(
      QStringLiteral("http://%1:8082/shootingMode/getParamAndSetting")
          .arg(m_client->ip())));
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  request.setTransferTimeout(5000);
  const QByteArray body = QJsonDocument(QJsonObject{{"modeId", modeId}})
                              .toJson(QJsonDocument::Compact);
  QNetworkReply *reply = m_network.post(request, body);
  connect(reply, &QNetworkReply::finished, this, [this, reply, modeId]() {
    reply->deleteLater();
    if (!m_client || modeId != m_modeId)
      return;
    if (reply->error() != QNetworkReply::NoError) {
      emit errorOccurred(reply->errorString());
      return;
    }
    applyParams(reply->readAll());
  });
}

void DwarfCameraController::applyParams(const QByteArray &json) {
  const QJsonArray cameras = QJsonDocument::fromJson(json)
                                 .object()
                                 .value("data")
                                 .toObject()
                                 .value("cameraParams")
                                 .toArray();
  if (cameras.isEmpty()) {
    emit errorOccurred("Device returned no camera parameters");
    return;
  }

  for (const QJsonValue &cameraValue : cameras) {
    const QJsonObject camera = cameraValue.toObject();
    const int id = camera.value("cameraId").toInt(-1);
    if (id != 0 && id != 1)
      continue;
    CameraParams result;

    auto read = [&result](const QJsonObject &o) {
      Param p;
      p.id = static_cast<quint64>(o.value("paramId").toInteger());
      p.mode = o.value("currentMode").toInt();
      p.value = o.value("currentValue").toInt();
      result.params.insert(o.value("name").toString(), p);
    };

    const QJsonObject special = camera.value("specialParams").toObject();
    for (const QJsonValue &v : special)
      read(v.toObject());
    const QJsonArray general = camera.value("generalParams").toArray();
    for (const QJsonValue &v : general)
      read(v.toObject());

    const QJsonArray exposures =
        special.value("exp").toObject().value("values").toArray();
    for (const QJsonValue &v : exposures) {
      const QJsonObject o = v.toObject();
      result.exposureOptions.append(
          {o.value("value").toInt(), o.value("name").toString()});
    }
    const QJsonArray gains =
        special.value("gain").toObject().value("values").toArray();
    for (const QJsonValue &v : gains)
      result.gainOptions.append({v.toInt(), v.toInt()});

    m_cameras[id] = result;
  }

  emit allParamsReceived(CameraKind::Tele);
  emit allParamsReceived(CameraKind::Wide);
}

void DwarfCameraController::handleShootingMessage(quint32 cmd,
                                                  const QByteArray &data) {
  if (cmd == kCmdShootingModeChanged) {
    m_refreshTimer.start();
    return;
  }
  if (cmd != kCmdGetShootingMode)
    return;
  // Field 1 (varint) of the response is the current shooting mode
  if (data.size() < 2 || data.at(0) != 0x08)
    return;
  m_modeId = static_cast<quint8>(data.at(1)) & 0x7F;
  loadParams(m_modeId);
}

void DwarfCameraController::handleParamNotification(const QByteArray &data) {
  quint64 fields[4] = {0, 0, 0, 0};
  int pos = 0;
  auto readVarint = [&data, &pos](quint64 &out) {
    out = 0;
    for (int shift = 0; shift < 64 && pos < data.size(); shift += 7) {
      const quint8 byte = static_cast<quint8>(data.at(pos++));
      out |= static_cast<quint64>(byte & 0x7F) << shift;
      if (byte < 0x80)
        return true;
    }
    return false;
  };
  while (pos < data.size()) {
    quint64 key = 0, value = 0;
    // Only integer parameters are of interest here
    if (!readVarint(key) || (key & 7) != 0 || !readVarint(value))
      return;
    if ((key >> 3) < 4)
      fields[key >> 3] = value;
  }

  for (int camera = 0; camera < 2; ++camera) {
    auto &params = m_cameras[camera].params;
    for (auto it = params.begin(); it != params.end(); ++it) {
      if (it->id != fields[1])
        continue;
      it->mode = static_cast<int>(fields[2]);
      it->value = static_cast<int>(static_cast<qint64>(fields[3]));
      emit allParamsReceived(static_cast<CameraKind>(camera));
      return;
    }
  }
}

void DwarfCameraController::handleCameraMessage(quint32 moduleId, quint32 cmd,
                                                const QByteArray &data) {
  // Determine camera kind from module ID
  CameraKind kind = (moduleId == 1) ? CameraKind::Tele : CameraKind::Wide;

  // Handle PHOTO response (10002 for Tele, 12022 for Wide)
  if ((moduleId == 1 && cmd == 10002) || (moduleId == 2 && cmd == 12022)) {
    dwarf::ComResponse res;
    bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    const bool success = ok && (code == 0);

    qWarning() << "[DwarfCameraController] Photo response for"
               << (kind == CameraKind::Tele ? "Tele" : "Wide")
               << "success=" << success << "code=" << code;

    if (success)
      emit photoTaken(kind);
    emit photoCaptureFinished(kind, success, code, QString());
    return;
  }

  // Handle BURST response
  if ((moduleId == 1 && cmd == 10003) || (moduleId == 2 && cmd == 12023)) {
    dwarf::ComResponse res;
    const bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    const bool success = ok && (code == 0);
    emit burstFinished(kind, true, success, code);
    return;
  }

  if ((moduleId == 1 && cmd == 10004) || (moduleId == 2 && cmd == 12024)) {
    dwarf::ComResponse res;
    const bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    const bool success = ok && (code == 0);
    emit burstFinished(kind, false, success, code);
    return;
  }

  // Handle TIMELAPSE response
  if ((moduleId == 1 && cmd == 10033) || (moduleId == 2 && cmd == 12025)) {
    dwarf::ComResponse res;
    const bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    const bool success = ok && (code == 0);
    emit timelapseFinished(kind, true, success, code);
    return;
  }

  if ((moduleId == 1 && cmd == 10034) || (moduleId == 2 && cmd == 12026)) {
    dwarf::ComResponse res;
    const bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    const bool success = ok && (code == 0);
    emit timelapseFinished(kind, false, success, code);
    return;
  }

  // Handle START_RECORD response (Tele only: 10005)
  if (moduleId == 1 && cmd == 10005) {
    dwarf::ComResponse res;
    bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    if (code == 0) {
      qWarning() << "[DwarfCameraController] Record started successfully";
      emit recordFinished(CameraKind::Tele, true, true, 0);
    } else {
      qWarning() << "[DwarfCameraController] Record start failed, code=" << code;
      emit recordFinished(CameraKind::Tele, false, false, code);
    }
    return;
  }

  // Handle STOP_RECORD response (Tele only: 10006)
  if (moduleId == 1 && cmd == 10006) {
    dwarf::ComResponse res;
    bool ok = res.ParseFromArray(data.data(), data.size());
    const int code = ok ? res.code() : -1;
    if (code == 0) {
      qWarning() << "[DwarfCameraController] Record stopped successfully";
      emit recordFinished(CameraKind::Tele, false, true, 0);
    } else {
      qWarning() << "[DwarfCameraController] Record stop failed, code=" << code;
      emit recordFinished(CameraKind::Tele, true, false, code);
    }
    return;
  }
}

void DwarfCameraController::handleNotification(quint32 cmd,
                                               const QByteArray &data) {
  if (cmd == kCmdNotifyParam) {
    handleParamNotification(data);
    return;
  }

  if (cmd == 15218u || cmd == 15220u) {
    dwarf::ResNotifyBurstProgress progress;
    if (!progress.ParseFromArray(data.data(), data.size()))
      return;
    const CameraKind kind = (cmd == 15218u) ? CameraKind::Tele : CameraKind::Wide;
    emit burstProgress(kind, static_cast<int>(progress.total_count()),
                       static_cast<int>(progress.completed_count()));
    return;
  }

  if (cmd == 15205u || cmd == 15226u) {
    dwarf::ResNotifyTimeLapseOutTime status;
    if (!status.ParseFromArray(data.data(), data.size()))
      return;
    const CameraKind kind = (cmd == 15205u) ? CameraKind::Tele : CameraKind::Wide;
    emit timelapseStatus(kind, status.interval(), status.out_time(),
                         status.total_time());
  }
}

quint32 DwarfCameraController::moduleIdFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 1u : 2u; // MODULE_CAMERA_TELE / _WIDE
}

quint32 DwarfCameraController::cmdOpenCameraFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10000u : 12000u;
}

quint32 DwarfCameraController::cmdCloseCameraFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10001u : 12001u;
}

quint32 DwarfCameraController::cmdPhotoFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10002u : 12022u;
}

quint32 DwarfCameraController::cmdStartBurstFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10003u : 12023u;
}

quint32 DwarfCameraController::cmdStopBurstFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10004u : 12024u;
}

quint32 DwarfCameraController::cmdStartTimelapseFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10033u : 12025u;
}

quint32 DwarfCameraController::cmdStopTimelapseFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10034u : 12026u;
}

quint32 DwarfCameraController::cmdStartRecordFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10005u : 0u;
}

quint32 DwarfCameraController::cmdStopRecordFor(CameraKind kind) const {
  return (kind == CameraKind::Tele) ? 10006u : 0u;
}
