#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QSettings>

#include "editor.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  app.setApplicationName("Markpad");
  app.setWindowIcon(QIcon(":/images/markpad.png"));
  app.setDesktopFileName("markpad");
  app.setApplicationVersion(MARKPAD_VERSION);
  app.setOrganizationName("Markpad");
  auto profile = qEnvironmentVariable("MARKPAD_PROFILE");
  if (!profile.isEmpty()) {
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile);
  }
  Window w;
  w.show();
  w.Start(app.arguments().value(1));
  return app.exec();
}
