#pragma once

#include "DwarfWebSocketClient.h"
#include "camera.pb.h"
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPair>
#include <QString>
#include <QTimer>
#include <QVector>

#include <memory>

class DwarfCameraController : public QObject {
  Q_OBJECT

public:
  enum class CameraKind { Tele, Wide };

  explicit DwarfCameraController(QObject *parent = nullptr);

  void setClient(DwarfWebSocketClient *client);

  // High level camera actions
  void openCamera(CameraKind kind, bool binning, int rtspEncodeType);
  void closeCamera(CameraKind kind);
  void takePhoto(CameraKind kind);
  void startBurst(CameraKind kind);
  void stopBurst(CameraKind kind);
  void startTimelapse(CameraKind kind);
  void stopTimelapse(CameraKind kind);
  void startRecord(CameraKind kind);
  void stopRecord(CameraKind kind);

  // Parameter setters (module 15, IDs are read from the device for the current
  // shooting mode; see docs/APP_PROTOCOL_CAMERA_PARAMS.md).
  // Exposure index and gain are the device values, white balance is in Kelvin,
  // image values are raw (-100..100, hue -180..180, sharpness 0..100).
  void setExposureMode(CameraKind kind, int mode);
  void setExposureIndex(CameraKind kind, int index);
  void setGainIndex(CameraKind kind, int index);
  void setIrCut(CameraKind kind, int value);
  void setWhiteBalanceMode(CameraKind kind, int mode);
  void setWhiteBalanceByTemperature(CameraKind kind, int kelvin);
  void setBrightness(CameraKind kind, int value);
  void setContrast(CameraKind kind, int value);
  void setHue(CameraKind kind, int value);
  void setSaturation(CameraKind kind, int value);
  void setSharpness(CameraKind kind, int value);

  // Current parameter getters (used by UI to sync state)
  int exposureMode(CameraKind kind) const;
  int exposureIndex(CameraKind kind) const;
  int gainIndex(CameraKind kind) const;
  int whiteBalanceMode(CameraKind kind) const;
  int whiteBalanceTemperature(CameraKind kind) const;

  // Selectable values as (device value, label); empty until read from device
  QVector<QPair<int, QString>> exposureOptions(CameraKind kind) const;
  QVector<QPair<int, int>> gainOptions(CameraKind kind) const;

  // Additional getters for UI + persistence (UI scale where applicable)
  bool irCutEnabled(CameraKind kind) const;
  int brightness(CameraKind kind) const;
  int contrast(CameraKind kind) const;
  int saturation(CameraKind kind) const;
  int hue(CameraKind kind) const;
  int sharpness(CameraKind kind) const;

  // Read shooting mode and parameters of both cameras from the device (async,
  // emits allParamsReceived per camera). Calls are coalesced.
  void fetchAllParams(CameraKind kind);

  // Handle incoming camera messages from WebSocket
  void handleCameraMessage(quint32 moduleId, quint32 cmd, const QByteArray &data);
  void handleNotification(quint32 cmd, const QByteArray &data);
  void handleShootingMessage(quint32 cmd, const QByteArray &data);

signals:
  void errorOccurred(const QString &message);
  void allParamsReceived(CameraKind kind);  // Emitted when GET_ALL_PARAMS response arrives
  void photoTaken(CameraKind kind);  // Emitted when photo is successfully taken

  void photoCaptureFinished(CameraKind kind, bool success, int code,
                            const QString &fileName);
  void burstFinished(CameraKind kind, bool running, bool success, int code);
  void timelapseFinished(CameraKind kind, bool running, bool success, int code);
  void recordFinished(CameraKind kind, bool recording, bool success, int code);
  void burstProgress(CameraKind kind, int totalCount, int completedCount);
  void timelapseStatus(CameraKind kind, int intervalSec, int outTimeSec,
                       int totalTimeSec);

private:
  DwarfWebSocketClient *m_client;

  struct Param {
    quint64 id = 0; // 0: not offered by the current shooting mode
    int mode = 0;   // 0: auto, 1: manual
    int value = 0;
  };
  struct CameraParams {
    QHash<QString, Param> params; // keyed by the device's parameter name
    QVector<QPair<int, QString>> exposureOptions;
    QVector<QPair<int, int>> gainOptions;
  };

  CameraParams m_cameras[2]; // indexed by CameraKind
  int m_modeId = 0;          // shooting mode reported by the device
  QNetworkAccessManager m_network;
  QTimer m_refreshTimer;

  void requestShootingMode();
  void loadParams(int modeId);
  void applyParams(const QByteArray &json);
  void handleParamNotification(const QByteArray &data);
  Param param(CameraKind kind, const QString &name) const;
  void setParam(CameraKind kind, const QString &name, quint32 cmd, int mode,
                int value);

  bool m_teleCameraOpenRequested = false;
  bool m_wideCameraOpenRequested = false;

  bool m_teleLastBinning = true;
  int m_teleLastRtspEncodeType = 0;
  bool m_wideLastBinning = false;
  int m_wideLastRtspEncodeType = 0;

  bool m_teleRecordModeOpenAttempted = false;

  quint32 moduleIdFor(CameraKind kind) const;
  quint32 cmdOpenCameraFor(CameraKind kind) const;
  quint32 cmdCloseCameraFor(CameraKind kind) const;
  quint32 cmdPhotoFor(CameraKind kind) const;
  quint32 cmdStartBurstFor(CameraKind kind) const;
  quint32 cmdStopBurstFor(CameraKind kind) const;
  quint32 cmdStartTimelapseFor(CameraKind kind) const;
  quint32 cmdStopTimelapseFor(CameraKind kind) const;
  quint32 cmdStartRecordFor(CameraKind kind) const;
  quint32 cmdStopRecordFor(CameraKind kind) const;
};
