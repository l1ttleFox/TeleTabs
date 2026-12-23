#include "window.hpp"
#include "teletabs_version.h"
#include <QSvgRenderer>
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("TeleTabs");
    app.setApplicationVersion(TELETABS_VERSION);
    app.setOrganizationName("TeleTabs");
    QSvgRenderer renderer(QStringLiteral(":/icon.svg"));
    if (!renderer.isValid()) return 2;
    QPixmap icon(256, 256);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    renderer.render(&painter);
    painter.end();
    app.setWindowIcon(QIcon(icon));
    if (app.arguments().contains("--check-install")) return 0;
    const QString config = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(config);
    QLockFile lock(config + "/app.lock");
    lock.setStaleLockTime(0);
    QSettings settings;
    english = settings.value("english", QLocale::system().language() != QLocale::Russian).toBool();
    if (!lock.tryLock()) {
        QMessageBox::information(nullptr, "TeleTabs",
                                 txt("TeleTabs уже открыт или папка настроек недоступна.",
                                     "TeleTabs is already open or the settings folder is unavailable."));
        return 1;
    }
    theme(settings.value("light", false).toBool());
    tt::Window window;
    window.show();
    return app.exec();
}
