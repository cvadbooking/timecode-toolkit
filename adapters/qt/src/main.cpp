#include "mainwindow.hpp"

#include <QApplication>
#include <QCoreApplication>

int main(int argc, char* argv[]) {
  QApplication application(argc, argv);
  QCoreApplication::setApplicationName(QStringLiteral("Timecode Toolkit"));
  QCoreApplication::setOrganizationName(QStringLiteral("Timecode Toolkit"));

  MainWindow window;
  window.show();
  return application.exec();
}
