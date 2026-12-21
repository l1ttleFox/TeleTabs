#include "window.hpp"
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("TeleTabs");
    app.setApplicationVersion("0.2.0");
    app.setOrganizationName("TeleTabs");
    app.setWindowIcon(QIcon(":/icon.svg"));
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
