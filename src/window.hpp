#pragma once
#include "catalog.hpp"
#include "pane.hpp"
#include "style.hpp"
#include <QtConcurrent>
#ifdef Q_OS_WIN
#include "windows.hpp"
#endif

namespace tt {
inline QString path(const QString &s) { return QDir::toNativeSeparators(s); }

inline QString chooseProgram(QWidget *parent) {
    auto title = txt("Выберите Telegram Desktop", "Choose Telegram Desktop");
#ifdef Q_OS_WIN
    auto selected = QFileDialog::getOpenFileName(parent, title, {}, "Telegram (Telegram.exe)");
#elif defined(Q_OS_MACOS)
    auto selected = QFileDialog::getOpenFileName(parent, title, "/Applications", "Applications (*.app)");
#else
    auto selected = QFileDialog::getOpenFileName(parent, title, "/usr/bin");
#endif
    const auto program = executablePath(selected);
    if (!selected.isEmpty() && program.isEmpty())
        QMessageBox::warning(
            parent, "TeleTabs",
            txt("Нужен исполняемый файл Telegram Desktop.", "Choose an executable Telegram Desktop client."));
    return program;
}

class Session final : public QWidget {
  public:
    Profile profile;
    Pane *pane = new Pane;
    QStackedWidget *view = new QStackedWidget;
    QLabel *title = label("", "title"), *state = label(""), *detail = label("", "muted");
    QPushButton *show = button(txt("Показать Telegram", "Show Telegram"), true);
    QPushButton *edit = button(txt("Изменить профиль", "Edit profile"));
    QPushButton *detach = button(txt("Отсоединить", "Detach"));
    QTimer poll;
    bool embedded = false;

    explicit Session(const Profile &p) : profile(p) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *actions = new QHBoxLayout;
        actions->setContentsMargins(14, 3, 14, 3);
        auto *hint =
            label(txt("Закрытие вкладки оставит Telegram запущенным", "Closing a tab keeps Telegram running"),
                  "muted");
        hint->setWordWrap(true);
        actions->addWidget(hint, 1);
        actions->addWidget(edit);
        actions->addWidget(detach);
        detach->hide();
        layout->addLayout(actions);
        auto *info = new QWidget;
        auto *v = new QVBoxLayout(info);
        v->addStretch();
        v->setContentsMargins(24, 16, 24, 16);
        v->setSpacing(16);
        for (auto *l : {title, state, detail}) {
            l->setAlignment(Qt::AlignCenter);
            l->setWordWrap(true);
            v->addWidget(l);
        }
        detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
        v->addWidget(show, 0, Qt::AlignCenter);
        v->addStretch();
        title->setText(p.name());
        detail->setText(path(p.dir));
        view->addWidget(info);
        view->addWidget(pane);
        layout->addWidget(view, 1);
    }

    void external(const QString &text) {
        embedded = false;
        view->setCurrentIndex(0);
        state->setText(text);
        detach->hide();
        show->setVisible(!poll.isActive());
    }

    void connected() {
        embedded = true;
        view->setCurrentWidget(pane);
        detach->show();
    }
};

class Window final : public QMainWindow {
#ifdef Q_OS_WIN
    ProfileProcesses processes;
#endif
    QSettings settings;
    QString root = settings.value("root").toString(), common = settings.value("common").toString();
    bool embed = settings.value("embed", true).toBool() && Pane::supported();
    Cancellation stop;
    Catalog catalog;
    bool scanning = false, launching = false, rebuilding = false;
    QLineEdit *search = new QLineEdit;
    QComboBox *filter = new QComboBox;
    QListWidget *list = new QListWidget;
    QLabel *count = label("", "muted"), *folder = label("", "muted");
    QStackedWidget *stack = new QStackedWidget;
    QTabWidget *tabs = new QTabWidget;
    QLabel *headline = label("", "title"), *help = label("", "muted");
    QPushButton *choose = button(txt("Выбрать папку", "Choose folder"), true);

    Session *session(int i) const { return static_cast<Session *>(tabs->widget(i)); }
    int index(const Profile &p) const {
        for (int i = 0; i < tabs->count(); ++i)
            if (session(i)->profile.dir == p.dir) return i;
        return -1;
    }

    bool release(Session *s) {
        if (s->pane->detach()) return true;
        QMessageBox::warning(this, "TeleTabs",
                             txt("Не удалось вернуть окно. Закройте Telegram через его меню и повторите.",
                                 "Could not detach. Quit Telegram from its menu and try again."));
        return false;
    }

    void removeTab(int i) {
        auto *s = session(i);
        if (!s || !release(s)) return;
        s->poll.stop();
        tabs->removeTab(i);
        updateTabNames();
        s->deleteLater();
        refresh();
    }

    void closeEvent(QCloseEvent *event) override {

        for (int i = tabs->count() - 1; i >= 0; --i) {
            if (!release(session(i))) {
                event->ignore();
                return;
            }
        }
        if (stop) *stop = true;
        settings.setValue("geometry", saveGeometry());
        QMainWindow::closeEvent(event);
    }

    void selectFolder() {
        const auto chosen =
            QFileDialog::getExistingDirectory(this, txt("Общая папка профилей", "Profiles folder"), root);
        if (chosen.isEmpty()) return;
        root = QFileInfo(chosen).canonicalFilePath();
        settings.setValue("root", root);
        search->clear();
        scan();
    }

    void scan() {
        if (stop) *stop = true;
        catalog = {};
        if (root.isEmpty()) {
            scanning = false;
            rebuildGroups();
            return;
        }
        scanning = true;
        auto cancel = stop = std::make_shared<std::atomic_bool>(false);
        auto *job = new QFutureWatcher<Catalog>(this);
        connect(job, &QFutureWatcher<Catalog>::finished, this, [this, job, cancel] {
            job->deleteLater();
            if (*cancel) return;
            scanning = false;
            catalog = job->result();
            for (auto &p : catalog.profiles)
                p.load(settings);
            rebuildGroups();
        });
        job->setFuture(QtConcurrent::run(discover, root, common, cancel));
        refresh();
    }

    void rebuildGroups() {
        QSignalBlocker block(filter);
        QString current = filter->currentData().toString();
        filter->clear();
        filter->addItem(txt("Все профили", "All profiles"), "all");
        filter->addItem(txt("★  Избранное", "★  Favorites"), "star");
        QStringList groups;
        for (const auto &p : catalog.profiles)
            if (!p.group.isEmpty() && !groups.contains(p.group)) groups.append(p.group);
        groups.sort(Qt::CaseInsensitive);
        for (const auto &g : groups)
            filter->addItem(g, "g/" + g);
        filter->setCurrentIndex(qMax(0, filter->findData(current)));
        refresh();
    }

    void updateTabNames() {
        QHash<QString, int> frequency;
        for (int i = 0; i < tabs->count(); ++i)
            ++frequency[session(i)->profile.name()];
        for (int i = 0; i < tabs->count(); ++i) {
            const auto &p = session(i)->profile;
            QString name = p.name();
            if (frequency.value(name) > 1) name += "  ·  " + path(p.relative);
            tabs->setTabText(i, name.replace("&", "&&"));
        }
    }

    void refresh() {
        int old = list->verticalScrollBar()->value();
        list->clear();
        auto mode = filter->currentData().toString();
        for (bool pinned : {true, false})
            for (int i = 0; i < catalog.profiles.size(); ++i) {
                const auto &p = catalog.profiles.at(i);
                if (p.favorite != pinned || (mode == "star" && !p.favorite) ||
                    (mode.startsWith("g/") && mode.mid(2) != p.group) || !p.matches(search->text()))
                    continue;
                const auto idx = index(p);
                auto *item = new QListWidgetItem;
                item->setData(Qt::UserRole, i);
                item->setData(Qt::AccessibleTextRole, p.name() + " " + p.relative);
                item->setToolTip(Qt::convertFromPlainText(path(p.dir)));
                item->setSizeHint(QSize(0, 62));
                list->addItem(item);
                auto relative = p.relative;
                if (!p.group.isEmpty() && relative.startsWith(p.group + "/"))
                    relative.remove(0, p.group.size() + 1);
                QString secondary = (p.group.isEmpty() ? QString() : p.group + " · ") + path(relative);
                if (p.program.isEmpty()) secondary = txt("Укажите Telegram", "Choose Telegram");
                list->setItemWidget(item, rowFor(p.name(), secondary, p.favorite, idx >= 0));
                if (idx >= 0 && idx == tabs->currentIndex()) list->setCurrentItem(item);
            }
        list->verticalScrollBar()->setValue(old);
        count->setText(scanning ? txt("Ищем профили…", "Finding profiles…")
                                : txt("ПРОФИЛИ   %1 / %2", "PROFILES   %1 / %2")
                                      .arg(list->count())
                                      .arg(catalog.profiles.size()));
        stack->setCurrentIndex(tabs->count() ? 1 : 0);
        folder->setText(root.isEmpty() ? txt("Папка не выбрана", "No folder selected")
                                       : folder->fontMetrics().elidedText(path(root), Qt::ElideMiddle, 256));
        folder->setToolTip(Qt::convertFromPlainText(path(root)));
        QString detail;
        if (scanning) {
            headline->setText(txt("Поиск профилей…", "Finding profiles…"));
            detail = txt("Содержимое tdata пропускается.", "Skipping the contents of tdata.");
        } else if (root.isEmpty()) {
            headline->setText(txt("Добавьте свои профили", "Add your profiles"));
            detail = txt(
                "Выберите общую папку. TeleTabs найдёт вложенные папки с tdata. При поиске Telegram не "
                "запускается.",
                "Choose a parent folder. TeleTabs finds folders containing tdata without starting Telegram.");
        } else if (catalog.profiles.isEmpty()) {
            headline->setText(txt("Профили не найдены", "No profiles found"));
            detail = txt("Проверьте доступ и выберите папку на уровень выше tdata.",
                         "Check access and select a folder above tdata.");
        } else if (!list->count()) {
            headline->setText(txt("Нет совпадений", "No matches"));
            detail = txt("Измените запрос или выберите другую группу.", "Try another query or group.");
        } else {
            headline->setText(txt("Выберите профиль слева", "Select a profile"));
            detail = txt("Щёлкните по профилю для запуска. Правой кнопкой можно задать имя, группу или "
                         "добавить в избранное.",
                         "Click a profile to launch it. Right-click to rename, group or star it.");
        }
        help->setText(detail);
        help->setMinimumHeight(qMax(60, help->heightForWidth(420)));
        headline->setMinimumHeight(qMax(40, headline->heightForWidth(420)));
        choose->setVisible(!scanning && (list->count() || catalog.profiles.isEmpty()));
        choose->setText(root.isEmpty() ? txt("Выбрать папку", "Choose folder")
                                       : txt("Сменить папку", "Change folder"));
        auto modeText = embed ? txt("Встраивание окон", "Embedded windows")
                              : txt("Отдельные окна Telegram", "Separate Telegram windows");
        if (catalog.inaccessible)
            modeText +=
                txt("   ·   Пропущено папок %1", "   ·   Skipped folders %1").arg(catalog.inaccessible);
        statusBar()->showMessage(modeText);
    }

    void editProfile(Profile p) {
        QDialog dlg(this);
        dlg.setWindowTitle(txt("Профиль", "Profile"));
        auto *form = new QFormLayout(&dlg);
        auto *location = label(path(p.dir), "muted");
        location->setWordWrap(true);
        location->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(location);
        auto *alias = new QLineEdit(p.alias);
        alias->setMaxLength(60);
        alias->setPlaceholderText(QFileInfo(p.dir).fileName());
        auto *group = new QComboBox;
        group->setEditable(true);
        group->lineEdit()->setMaxLength(48);
        for (int i = 2; i < filter->count(); ++i)
            group->addItem(filter->itemText(i));
        group->setEditText(p.group);
        auto *favorite = new QCheckBox(txt("Избранное", "Favorite"));
        favorite->setChecked(p.favorite);
        form->addRow(txt("Имя", "Name"), alias);
        form->addRow(txt("Группа", "Group"), group);
        form->addRow(favorite);
        auto *save = button(txt("Сохранить", "Save"), true);
        connect(save, &QPushButton::clicked, &dlg, &QDialog::accept);
        form->addRow(save);
        dlg.resize(420, dlg.sizeHint().height());
        if (!dlg.exec()) return;
        p.alias = alias->text().trimmed();
        p.group = group->currentText().trimmed();
        p.favorite = favorite->isChecked();
        p.save(settings);
        for (auto &item : catalog.profiles)
            if (item.dir == p.dir) item.load(settings);
        auto idx = index(p);
        if (idx >= 0) {
            auto *s = session(idx);
            s->profile.load(settings);
            s->title->setText(p.name());
            updateTabNames();
        }
        rebuildGroups();
    }

    void preferences() {
        QDialog dlg(this);
        dlg.setWindowTitle(txt("Настройки", "Settings"));
        auto *box = new QVBoxLayout(&dlg);
        box->setSpacing(12);
        box->addWidget(label(txt("Telegram Desktop для всех профилей", "Telegram Desktop for all profiles")));
        auto *exe = new QLineEdit(path(common));
        exe->setReadOnly(true);
        exe->setPlaceholderText(txt("Искать рядом с tdata", "Find alongside tdata"));
        box->addWidget(exe);
        auto *line = new QHBoxLayout;
        auto *pick = button(txt("Указать программу", "Choose program"));
        auto *reset = button(txt("Автопоиск", "Auto-detect"));
        line->addWidget(pick);
        line->addWidget(reset);
        box->addLayout(line);
        connect(pick, &QPushButton::clicked, &dlg, [&] {
            const auto file = chooseProgram(&dlg);
            if (!file.isEmpty()) exe->setText(path(file));
        });
        connect(reset, &QPushButton::clicked, exe, &QLineEdit::clear);
        auto *docking = new QCheckBox(txt("Встраивать окна во вкладки", "Embed windows in tabs"));
        docking->setEnabled(Pane::supported());
        docking->setChecked(embed);
        box->addWidget(docking);
        auto *note =
            label(Pane::supported() ? txt("Новый режим действует для новых вкладок.", "Applies to new tabs.")
                                    : txt("На этой платформе Telegram открывается отдельно.",
                                          "On this platform Telegram opens separately."),
                  "muted");
        note->setWordWrap(true);
        box->addWidget(note);
        auto *light = new QCheckBox(txt("Светлая тема", "Light theme"));
        light->setChecked(settings.value("light", false).toBool());
        box->addWidget(light);
        auto *language = new QComboBox;
        language->addItems({"Русский", "English"});
        language->setCurrentIndex(english ? 1 : 0);
        box->addWidget(label(txt("Язык после перезапуска", "Language after restart")));
        box->addWidget(language);
        auto *forget = new QCheckBox(txt("Забыть подтверждённые программы", "Forget trusted executables"));
        box->addWidget(forget);
        auto *save = button(txt("Сохранить", "Save"), true);
        connect(save, &QPushButton::clicked, &dlg, &QDialog::accept);
        box->addWidget(save);
        dlg.setMinimumWidth(440);
        if (!dlg.exec()) return;
        if (forget->isChecked()) settings.remove("trusted");
        settings.setValue("english", language->currentIndex() == 1);
        settings.setValue("light", light->isChecked());
        theme(light->isChecked());
        embed = docking->isChecked();
        if (Pane::supported()) settings.setValue("embed", embed);
        QString next = QDir::fromNativeSeparators(exe->text());
        if (next != common) {
            common = next;
            settings.setValue("common", common);
            scan();
        } else
            refresh();
    }

    bool trust(const Profile &p, const QString &digest) {
        const auto key = "trusted/" + idFor(p.program);
        if (settings.value(key).toString() == digest) return true;
        QMessageBox dialog(QMessageBox::Question, "TeleTabs",
                           txt("Запустить эту копию Telegram?", "Start this copy of Telegram?"),
                           QMessageBox::Yes | QMessageBox::Cancel, this);
        dialog.setTextFormat(Qt::PlainText);
        dialog.setDefaultButton(QMessageBox::Cancel);
        dialog.setInformativeText(
            path(p.program) + "\n\n" + txt("Рабочая папка", "Working folder") + "\n" + path(p.dir) + "\n\n" +
            txt("Программа получит доступ к этому профилю. Продолжайте, только если доверяете источнику "
                "файла.",
                "This program will have access to your profile. Continue only if you trust its source."));
        dialog.setDetailedText("SHA-256\n" + digest);
        if (dialog.exec() != QMessageBox::Yes) return false;
        settings.setValue(key, digest);
        return true;
    }

    Session *addSession(const Profile &p) {
        auto *s = new Session(p);
        connect(s->edit, &QPushButton::clicked, s, [this, s] { editProfile(s->profile); });
        connect(s->show, &QPushButton::clicked, s, [this, s] { openProfile(s->profile); });
        connect(s->detach, &QPushButton::clicked, s, [this, s] { removeTab(tabs->indexOf(s)); });
        rebuilding = true;
        int idx = tabs->addTab(s, p.name().replace("&", "&&"));
        tabs->setTabToolTip(idx, Qt::convertFromPlainText(path(p.dir)));
        updateTabNames();
        tabs->setCurrentIndex(idx);
        rebuilding = false;
        refresh();
        return s;
    }

    void launch(Profile p) {
        auto i = index(p);
        auto *s = i >= 0 ? session(i) : nullptr;
        if (s && (s->pane->attached() || s->poll.isActive())) return;
#ifdef Q_OS_WIN
        // Only a private portable program can be identified by path alone.
        const auto previous = processes.running(p.dir);
        const bool portable = common.isEmpty() &&
            p.program.compare(QDir(p.dir).filePath("Telegram.exe"), Qt::CaseInsensitive) == 0;
        if (embed && (previous || portable)) {
            if (!s) s = addSession(p);
            if (s->pane->connectWindow(p.program, previous)) {
                s->profile = p;
                s->connected();
                return;
            }
        }
#endif
        qint64 pid = 0;
        if (!QProcess::startDetached(p.program, p.arguments(), p.dir, &pid)) {
            if (s) removeTab(tabs->indexOf(s));
            QMessageBox::warning(this, "TeleTabs",
                                 txt("Не удалось запустить Telegram. Проверьте права на файл.",
                                     "Could not start Telegram. Check file permissions."));
            return;
        }
        if (!s)
            s = addSession(p);
        else
            s->profile = p;
        if (!embed || !pid) {
            s->external(txt("Запрос передан Telegram. Окно откроется отдельно.",
                            "Request sent to Telegram. Look for its separate window."));
            return;
        }
        QObject::disconnect(&s->poll, nullptr, s, nullptr);
        connect(&s->poll, &QTimer::timeout, s, [this, s, pid, tries = 0]() mutable {
            bool found = s->pane->connectWindow(s->profile.program, pid);
#ifdef Q_OS_WIN
            if (found) {
                processes.remember(s->profile.dir, static_cast<DWORD>(pid));
            } else if (auto previous = processes.running(s->profile.dir)) {
                // A second launch may just bring the original window out of the tray.
                found = s->pane->connectWindow(s->profile.program, previous);
            }
#endif
            if (found) {
                s->poll.stop();
                s->connected();
            } else if (++tries >= 30) {
                s->poll.stop();
                s->external(txt("Не удалось подключить окно. Проверьте Telegram на рабочем столе или в трее.",
                                "Could not embed the window. Check your desktop or system tray."));
            }
        });
        s->poll.start(400);
        s->external(txt("Ожидание окна Telegram…", "Waiting for Telegram…"));
    }

    void openProfile(Profile p) {
        if (launching) return;
        auto idx = index(p);
        if (idx >= 0) {
            tabs->setCurrentIndex(idx);
            auto *s = session(idx);
            if (s->pane->attached() || s->poll.isActive()) return;
            p = s->profile;
        }
        if (idx >= 0 && !session(idx)->embedded && !session(idx)->poll.isActive()) {
            for (const auto &candidate : catalog.profiles)
                if (candidate.dir == p.dir) p = candidate;
        }
        if (p.program.isEmpty()) {
            QMessageBox::information(this, "TeleTabs",
                                     txt("Рядом с tdata нет Telegram Desktop. Выберите общую программу в "
                                         "настройках и снова нажмите на профиль.",
                                         "No Telegram Desktop found next to tdata. Choose a shared program "
                                         "in Settings and try again."));
            preferences();
            return;
        }
        launching = true;
        statusBar()->showMessage(txt("Проверяем программу…", "Checking program…"));
        auto *task = new QFutureWatcher<QString>(this);
        connect(task, &QFutureWatcher<QString>::finished, this, [this, p, task] {
            task->deleteLater();
            if (!isVisible()) {
                launching = false;
                return;
            }
            auto hash = task->result();
            if (hash.isEmpty()) {
                QMessageBox::warning(
                    this, "TeleTabs",
                    txt("Путь к программе или профилю изменился. Обновите список и проверьте настройки.",
                        "The program or profile path changed. Refresh and check settings."));
            } else if (trust(p, hash))
                launch(p);
            launching = false;
            refresh();
        });
        task->setFuture(QtConcurrent::run(fingerprint, p));
    }

    void setupRail(QHBoxLayout *layout) {
        auto *rail = new QWidget;
        rail->setObjectName("rail");
        rail->setFixedWidth(310);
        layout->addWidget(rail);
        auto *v = new QVBoxLayout(rail);
        v->setContentsMargins(15, 18, 15, 12);
        v->setSpacing(10);
        auto *brand = new QHBoxLayout;
        auto *icon = label("");
        icon->setPixmap(windowIcon().pixmap(34, 34));
        brand->addWidget(icon);
        brand->addWidget(label("TeleTabs", "brand"), 1);
        brand->addWidget(label("0.2", "badge"));
        v->addLayout(brand);
        v->addSpacing(6);
        search->setPlaceholderText(txt("Поиск профиля", "Find a profile") + "   " +
                                   QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText));
        search->setAccessibleName(txt("Поиск", "Search"));
        search->setClearButtonEnabled(true);
        v->addWidget(search);
        v->addWidget(filter);
        v->addWidget(count);
        v->addWidget(list, 1);
        list->setContextMenuPolicy(Qt::CustomContextMenu);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list->setCursor(Qt::PointingHandCursor);
        list->setSpacing(1);
        v->addWidget(folder);
        auto *controls = new QHBoxLayout;
        auto *pick = button(txt("Папка", "Folder"));
        auto *reload = button(txt("Обновить", "Refresh"));
        controls->addWidget(pick);
        controls->addWidget(reload);
        v->addLayout(controls);
        auto *options = button(txt("Настройки", "Settings"));
        v->addWidget(options);
        connect(options, &QPushButton::clicked, this, [this] { preferences(); });
        connect(pick, &QPushButton::clicked, this, [this] { selectFolder(); });
        connect(reload, &QPushButton::clicked, this, [this] { scan(); });
        connect(search, &QLineEdit::textChanged, this, [this] { refresh(); });
        connect(search, &QLineEdit::returnPressed, this, [this] {
            if (list->count()) openProfile(catalog.profiles.at(list->item(0)->data(Qt::UserRole).toInt()));
        });
        connect(filter, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
            openProfile(catalog.profiles.at(item->data(Qt::UserRole).toInt()));
        });
        connect(list, &QListWidget::customContextMenuRequested, this, [this](QPoint pt) {
            auto *item = list->itemAt(pt);
            if (item) editProfile(catalog.profiles.at(item->data(Qt::UserRole).toInt()));
        });
        auto shortcut = [this](QKeySequence key, auto fn) { new QShortcut(key, this, fn); };
        shortcut(QKeySequence::Find, [this] {
            search->setFocus();
            search->selectAll();
        });
        shortcut(QKeySequence::Refresh, [this] { scan(); });
        shortcut(QKeySequence::Close, [this] {
            if (tabs->count()) removeTab(tabs->currentIndex());
        });
        shortcut(QKeySequence(Qt::Key_F2), [this] {
            if (list->currentItem())
                editProfile(catalog.profiles.at(list->currentItem()->data(Qt::UserRole).toInt()));
        });
        new QShortcut(
            QKeySequence(Qt::Key_Return), list,
            [this] {
                if (list->hasFocus() && list->currentItem())
                    openProfile(catalog.profiles.at(list->currentItem()->data(Qt::UserRole).toInt()));
            },
            Qt::WidgetShortcut);
    }

  public:
    ~Window() override {
        if (stop) *stop = true;
        for (int i = tabs->count() - 1; i >= 0; --i)
            session(i)->pane->detach();
    }

    Window() {
        setWindowTitle("TeleTabs " + QCoreApplication::applicationVersion());
        setMinimumSize(820, 550);
        resize(1160, 760);
        restoreGeometry(settings.value("geometry").toByteArray());
        auto *central = new QWidget;
        auto *layout = new QHBoxLayout(central);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        setCentralWidget(central);
        setupRail(layout);
        layout->addWidget(stack, 1);
        auto *intro = new QWidget;
        auto *v = new QVBoxLayout(intro);
        v->setContentsMargins(28, 16, 28, 16);
        v->setSpacing(16);
        v->addStretch();
        auto *logo = label("");
        logo->setPixmap(windowIcon().pixmap(68, 68));
        v->addWidget(logo, 0, Qt::AlignCenter);
        for (auto *l : {headline, help}) {
            l->setFixedWidth(420);
            l->setWordWrap(true);
            l->setAlignment(Qt::AlignCenter);
            v->addWidget(l, 0, Qt::AlignHCenter);
        }
        v->addWidget(choose, 0, Qt::AlignCenter);
        v->addStretch();
        stack->addWidget(intro);
        stack->addWidget(tabs);
        tabs->setDocumentMode(true);
        tabs->setTabsClosable(true);
        tabs->setMovable(true);
        tabs->setElideMode(Qt::ElideRight);
        connect(choose, &QPushButton::clicked, this, [this] { selectFolder(); });
        connect(tabs, &QTabWidget::tabCloseRequested, this, [this](int i) { removeTab(i); });
        connect(tabs, &QTabWidget::currentChanged, this, [this](int) {
            if (!rebuilding) refresh();
        });
        connect(tabs, &QTabWidget::tabBarClicked, this, [this](int i) {
            if (auto *s = session(i); s && !s->embedded && !s->poll.isActive()) {
                const auto p = s->profile;
                QTimer::singleShot(0, this, [this, p] {
                    if (index(p) >= 0) openProfile(p);
                });
            }
        });
        auto *monitor = new QTimer(this);
        connect(monitor, &QTimer::timeout, this, [this] {
            for (int i = tabs->count() - 1; i >= 0; --i) {
                auto *s = session(i);
                if (s->embedded && !s->pane->attached()) removeTab(i);
            }
        });
        monitor->start(1000);
        rebuildGroups();
        scan();
    }
};
} // namespace tt
