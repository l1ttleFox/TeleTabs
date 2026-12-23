#include "window.hpp"
#include <iostream>

static void check(bool result, const char *label) {
    std::cout << (result ? "OK " : "FAIL ") << label << std::endl;
    if (!result) std::exit(1);
}

static bool waitUntil(const std::function<bool()> &condition) {
    QElapsedTimer timer;
    timer.start();
    do {
        QApplication::processEvents();
        if (condition()) return true;
        QThread::msleep(40);
    } while (timer.elapsed() < 6500);
    return false;
}

static void writeFixture(const QString &name, const QByteArray &data) {
    QFile f(name);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) qFatal("Cannot write fixture");
    f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (app.arguments().value(1) == "-workdir") {
        if (QDir::current().canonicalPath() != QDir(app.arguments().value(2)).canonicalPath()) return 2;
        QLabel mock(QDir::current().dirName());
        mock.resize(640, 480);
        mock.show();
        QTimer::singleShot(20000, &app, &QCoreApplication::quit);
        return app.exec();
    }
    QTemporaryDir tmp;
    check(tmp.isValid(), "temporary profile storage");
    const auto root = QDir(tmp.path()).canonicalPath();
    app.setApplicationName("TeleTabsTest");
    app.setOrganizationName("TeleTabsTest");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root);
    auto a = root + "/A/Профиль 1/Telegram";
    auto b = root + "/B/Профиль 1/Telegram";
    QDir().mkpath(a + "/tdata/private/tdata");
    QDir().mkpath(b + "/tdata");
    QDir().mkpath(root + "/Missing app/tdata");
    QDir().mkpath(root + "/Omitted.app/cache/tdata");
#ifdef Q_OS_WIN
    auto program = a + "/Telegram.exe";
#elif defined(Q_OS_MACOS)
    QDir().mkpath(a + "/Telegram.app/Contents/MacOS");
    auto program = a + "/Telegram.app/Contents/MacOS/Telegram";
#else
    auto program = a + "/Telegram";
#endif
    writeFixture(program, "test only");
    writeFixture(a + "/tdata/secret", "test only");
    check(executablePath(a + "/tdata/secret").isEmpty(), "reject executable in session directory");
#ifndef Q_OS_WIN
    check(QFile::link(root, root + "/loop"), "create directory cycle");
#endif
    const auto fixture = discover(root);
    check(fixture.profiles.size() == 3, "ignore tdata children, bundles and cycles");
    check(discover(a + "/tdata").profiles.isEmpty(), "ignore directly selected tdata");
    check(discover(a).profiles.size() == 1, "root profile");
    check(discover(root, {}, std::make_shared<std::atomic_bool>(true)).profiles.isEmpty(), "cancel scan");
    auto first = fixture.profiles.at(0), second = fixture.profiles.at(1);
    check(first.program == program && second.program.isEmpty(), "native executable discovery");
    check(first.name() == second.name() && first.key() != second.key(),
          "identical names have distinct identities");
    auto before = fingerprint(first);
    writeFixture(program, "updated");
    check(!before.isEmpty() && before != fingerprint(first), "detect changed binary");
    check(first.matches("пРОФиль") && !second.matches("A/"), "search case and path");
    QSettings settings;
    first.group = "Team";
    first.favorite = true;
    first.alias = "Sales";
    first.save(settings);
    second.load(settings);
    check(!second.favorite && second.alias.isEmpty(), "independent metadata");
    auto restored = discover(root).profiles.first();
    restored.load(settings);
    check(restored.favorite && restored.matches("Team") && restored.name() == "Sales",
          "restore profile settings");
    const auto self = QFileInfo(app.applicationFilePath()).canonicalFilePath();
    const auto shared = discover(root, self);
    check(shared.profiles.at(1).program == self, "shared program");
    const auto p = shared.profiles.first();
    settings.setValue("root", root);
    settings.setValue("common", self);
    settings.sync();
    check(settings.status() == QSettings::NoError, "persist settings");
    for (bool en : {false, true}) {
        english = en;
        theme(en);
        std::cout << "Creating window on " << app.platformName().toStdString() << std::endl;
        tt::Window window;
        window.resize(850, 590);
        window.show();
        check(window.isVisible(), "show profile list");
        auto *list = window.findChild<QListWidget *>();
        check(waitUntil([list] { return list->count() == 3; }), "UI scan");
        auto *search = window.findChild<QLineEdit *>();
        search->setText("sales");
        check(list->count() == 1, "UI search");
        search->clear();
        window.findChild<QComboBox *>()->setCurrentIndex(1);
        check(list->count() == 1, "favorites filter");
        check(window.findChild<QTabWidget *>()->count() == 0, "no implicit launches");
        window.close();
        app.processEvents();
    }
    QProcess child;
    child.setWorkingDirectory(p.dir);
    child.start(p.program, p.arguments());
    check(child.waitForStarted(), "launch a test program");
    Pane pane;
#ifdef Q_OS_WIN
    ProfileProcesses processes;
#endif
    pane.resize(750, 500);
    pane.show();
    if (Pane::supported()) {
        check(waitUntil([&] { return pane.connectWindow(p.program, child.processId()); }),
              "embed foreign window");
        pane.hide();
        pane.show();
        pane.resize(850, 550);
        app.processEvents();
        check(pane.attached(), "keep attachment after hide, show and resize");
        check(pane.detach() && !pane.attached(), "detach foreign window");
#ifdef Q_OS_WIN
        processes.remember(p.dir, static_cast<DWORD>(child.processId()));
        check(!processes.running(second.dir), "never reuse a shared client for another profile");
        check(processes.running(p.dir) == child.processId(), "retain original client identity");
        check(!pane.connectWindow(program, processes.running(p.dir)), "reject changed program path");
        check(pane.connectWindow(p.program, processes.running(p.dir)), "reattach shared client");
        check(pane.detach(), "detach shared client again");
#endif
    } else {
        check(!pane.connectWindow(p.program, child.processId()), "separate windows on unsupported backend");
    }
    check(!child.waitForFinished(600), "child remains alive after detach");
    child.kill();
    child.waitForFinished();
#ifdef Q_OS_WIN
    check(!processes.running(p.dir), "forget terminated client");
#endif
    return 0;
}
