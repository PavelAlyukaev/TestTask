#include "mainwindow.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("База данных файлов"));
    application.setOrganizationName(QStringLiteral("LocalTools"));

    MainWindow window;
    window.show();
    return application.exec();
}
