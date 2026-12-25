#include "ui/UiBehaviour.h"
#include "MainWindow.h"
#include "AppConfig.h"
#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QCoreApplication>
#include <QFile>
#include <QLocale>
#include <QLoggingCategory>
#include <QTextStream>
#include <QTranslator>
#include <iostream>

int main(int argc, char *argv[]) {
  // Disable Qt's verbose debug output, only show warnings and critical
  QLoggingCategory::setFilterRules("qt.*=false\n*.debug=false");
  qSetMessagePattern("[%{if-category}%{category}: %{endif}%{message}]");

  fprintf(stderr, "=== DWARF II Controller starting ===\n");
  fflush(stderr);

  // Some systems/drivers fail EGL/DRI2 init and can crash early in Qt's GL setup.
  // Force software OpenGL as a stable fallback.
  qputenv("QT_XCB_GL_INTEGRATION", "none");
  qputenv("QT_OPENGL", "software");
  qputenv("LIBGL_ALWAYS_SOFTWARE", "1");
  QCoreApplication::setAttribute(Qt::AA_UseSoftwareOpenGL);

  QApplication app(argc, argv);

  // Load language preference
  AppConfig::instance()->load();
  QString languageCode =
      AppConfig::instance()->getValue("ui", "language", "").toString();
  if (languageCode.isEmpty()) {
      languageCode = QLocale::system().name().left(2);
  }

  QTranslator *translator = new QTranslator(&app);
  if (languageCode == "de") {
    const QString baseName = QStringLiteral("DwarfController_de");
    const QString i18nDir = QCoreApplication::applicationDirPath() + "/i18n";
    if (translator->load(baseName, i18nDir)) {
      app.installTranslator(translator);
    }
  }

  // Geist / Geist Mono (SIL OFL, resources/fonts/OFL.txt)
  for (const char *name : {"Geist-Regular", "Geist-Medium", "Geist-SemiBold",
                           "Geist-Bold", "GeistMono-Regular",
                           "GeistMono-Medium"}) {
    QFontDatabase::addApplicationFont(
        QStringLiteral(":/fonts/%1.ttf").arg(QLatin1String(name)));
  }
  QFont uiFont(QStringLiteral("Geist"));
  uiFont.setPixelSize(12);
  app.setFont(uiFont);

  app.installEventFilter(new Ui::SliderClickFilter(&app));

  // Load global application style sheet
  QFile styleFile(QCoreApplication::applicationDirPath() + "/styles/app.qss");
  if (styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
    QTextStream in(&styleFile);
    app.setStyleSheet(in.readAll());
  }

  // Apply Dark Theme
  // Same colours as styles/app.qss, for everything the style sheet leaves alone
  const QColor base(0x10, 0x10, 0x10), panel(0x1a, 0x1a, 0x1a),
      control(0x2a, 0x2a, 0x2a), text(0xe8, 0xea, 0xed), accent(0x5c, 0x8e, 0xa0);
  QPalette darkPalette;
  darkPalette.setColor(QPalette::Window, base);
  darkPalette.setColor(QPalette::WindowText, text);
  darkPalette.setColor(QPalette::Base, panel);
  darkPalette.setColor(QPalette::AlternateBase, control);
  darkPalette.setColor(QPalette::ToolTipBase, control);
  darkPalette.setColor(QPalette::ToolTipText, text);
  darkPalette.setColor(QPalette::Text, text);
  darkPalette.setColor(QPalette::Button, control);
  darkPalette.setColor(QPalette::ButtonText, text);
  darkPalette.setColor(QPalette::BrightText, Qt::red);
  darkPalette.setColor(QPalette::Link, QColor(0x3b, 0x82, 0xf6));
  darkPalette.setColor(QPalette::Highlight, accent);
  darkPalette.setColor(QPalette::HighlightedText, Qt::white);

  app.setPalette(darkPalette);
  app.setStyle("Fusion");

  MainWindow w;
  w.show();

  return app.exec();
}
