#include "ParametersOverlayPanel.h"

#include "CameraSettingsPanel.h"
#include "../net/DwarfCameraController.h"

#include <QVBoxLayout>
 #include <QPixmap>

ParametersOverlayPanel::ParametersOverlayPanel(QWidget *parent) : QWidget(parent) {
  setupUi();
}

void ParametersOverlayPanel::setupUi() {
  setObjectName("parametersOverlayPanel");

  auto *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  m_panel = new CameraSettingsPanel(this);
  m_panel->setDisplayMode(CameraSettingsPanel::DisplayMode::Compact);
  mainLayout->addWidget(m_panel);
}

void ParametersOverlayPanel::setCameraController(DwarfCameraController *controller) {
  if (m_panel)
    m_panel->setCameraController(controller);
}

void ParametersOverlayPanel::setCameraMode(CameraSettingsPanel::CameraMode mode) {
  if (m_panel)
    m_panel->setCameraMode(mode);
}

void ParametersOverlayPanel::setClientMode(bool enabled) {
  if (m_panel)
    m_panel->setClientMode(enabled);
}

void ParametersOverlayPanel::setCaptureStatusText(const QString &text) {
  if (m_panel)
    m_panel->setCaptureStatusText(text);
}

void ParametersOverlayPanel::setCapturePreview(const QPixmap &pixmap) {
  if (m_panel)
    m_panel->setCapturePreview(pixmap);
}

void ParametersOverlayPanel::clearCapturePreview() {
  if (m_panel)
    m_panel->clearCapturePreview();
}

void ParametersOverlayPanel::applyDefaultParamsConfig(const QJsonDocument &document) {
  if (m_panel)
    m_panel->applyDefaultParamsConfig(document);
}
