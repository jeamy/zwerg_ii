#pragma once

// Shared look and mouse behaviour of the whole UI. The look itself lives in
// styles/app.qss; widgets only declare a variant or state here.

#include <QApplication>
#include <QMouseEvent>
#include <QSlider>
#include <QStyle>

namespace Ui {

inline void setStyleProperty(QWidget *w, const char *name, const char *value) {
  w->setProperty(name, QString::fromLatin1(value));
  w->style()->unpolish(w);
  w->style()->polish(w);
  w->update();
}

// Buttons: "primary", "danger", "warning" or "" (neutral)
inline void setVariant(QWidget *w, const char *variant) {
  setStyleProperty(w, "variant", variant);
}

// Labels: "ok", "error", "warn", "info", "muted" or "" (normal)
inline void setState(QWidget *w, const char *state) {
  setStyleProperty(w, "state", state);
}

// Every horizontal slider jumps to the clicked position and can be dragged from
// there right away.
class SliderClickFilter : public QObject {
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject *watched, QEvent *event) override {
    if (event->type() == QEvent::MouseButtonPress) {
      auto *slider = qobject_cast<QSlider *>(watched);
      auto *mouse = static_cast<QMouseEvent *>(event);
      if (slider && slider->isEnabled() && mouse->button() == Qt::LeftButton &&
          slider->orientation() == Qt::Horizontal) {
        constexpr int handle = 10; // handle width in app.qss
        slider->setValue(QStyle::sliderValueFromPosition(
            slider->minimum(), slider->maximum(),
            qRound(mouse->position().x()) - handle / 2,
            slider->width() - handle));
      }
    }
    return false;
  }
};

} // namespace Ui
