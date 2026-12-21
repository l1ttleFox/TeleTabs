#include "catalog.hpp"

QString idFor(const QString &path) {
    auto key = QDir::cleanPath(path);
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString Profile::key() const { return "profiles/" + idFor(dir) + "/"; }

QString Profile::name() const {
    if (!alias.isEmpty()) return alias;
    const auto leaf = QFileInfo(dir).fileName();
    if (relative.contains('/') && (leaf.compare("Telegram", Qt::CaseInsensitive) == 0 ||
                                   leaf.compare("Telegram Desktop", Qt::CaseInsensitive) == 0))
        return relative.section('/', -2, -2);
    return leaf.isEmpty() ? dir : leaf;
}

bool Profile::matches(const QString &text) const {
    return (name() + "\n" + relative + "\n" + group)
        .contains(QDir::fromNativeSeparators(text.trimmed()), Qt::CaseInsensitive);
}

void Profile::load(QSettings &s) {
    alias = s.value(key() + "alias").toString();
    group = s.value(key() + "group").toString();
    favorite = s.value(key() + "favorite").toBool();
}

void Profile::save(QSettings &s) const {
    s.setValue(key() + "alias", alias);
    s.setValue(key() + "group", group);
    s.setValue(key() + "favorite", favorite);
}

static bool link(const QFileInfo &info) {
    if (info.isSymLink()) return true;
#ifdef Q_OS_WIN
    return info.isJunction();
#else
    return false;
#endif
}

static bool dataDir(const QString &name) { return name.compare("tdata", Qt::CaseInsensitive) == 0; }

static bool insideData(const QString &path) {
    for (const auto &part : QDir::cleanPath(path).split('/'))
        if (dataDir(part)) return true;
    return false;
}

QString executablePath(const QString &selected) {
    if (selected.isEmpty() || insideData(selected)) return {};
    QString file = selected;
#ifdef Q_OS_MACOS
    if (file.endsWith(".app", Qt::CaseInsensitive)) file += "/Contents/MacOS/Telegram";
#endif
    QFileInfo info(file);
    if (!info.isAbsolute() || !info.isFile() || !info.isExecutable()) return {};
    const QString result = info.canonicalFilePath();
    return insideData(result) ? QString() : result;
}

static QString localApp(const QDir &dir) {
#ifdef Q_OS_WIN
    const QStringList names{"Telegram.exe"};
#elif defined(Q_OS_MACOS)
    const QStringList names{"Telegram.app"};
#else
    const QStringList names{"Telegram", "telegram-desktop"};
#endif
    for (const auto &name : names) {
        const auto candidate = dir.filePath(name);
        if (link(QFileInfo(candidate))) continue;
        const QString file = executablePath(candidate);
        if (!file.isEmpty() && file.startsWith(dir.absolutePath() + "/", Qt::CaseInsensitive)) return file;
    }
    return {};
}

Catalog discover(const QString &root, const QString &sharedProgram, Cancellation cancel) {
    Catalog result;
    if (root.isEmpty() || insideData(root)) return result;
    const auto base = QFileInfo(root).canonicalFilePath();
    if (base.isEmpty() || insideData(base)) {
        ++result.inaccessible;
        return result;
    }
    QList<QString> todo{base};
    while (!todo.isEmpty() && !(cancel && *cancel)) {
        const QDir folder(todo.takeLast());
        if (!folder.exists() || !folder.isReadable()) {
            ++result.inaccessible;
            continue;
        }
        bool data = false;
        const auto children =
            folder.entryInfoList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot, QDir::NoSort);
        for (const auto &child : children) {
            if (dataDir(child.fileName())) {
                if (QFileInfo(folder.filePath("tdata")).isDir()) data = true;
                continue;
            }
            if (link(child) || child.fileName().endsWith(".app", Qt::CaseInsensitive)) continue;
            todo.append(child.absoluteFilePath());
        }
        if (!data) continue;
        Profile p;
        p.dir = folder.absolutePath();
        p.relative = QDir(base).relativeFilePath(p.dir);
        if (p.relative == ".") p.relative = folder.dirName();
        p.program = sharedProgram.isEmpty() ? localApp(folder) : sharedProgram;
        result.profiles.append(p);
    }
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(result.profiles.begin(), result.profiles.end(),
              [&](const auto &a, const auto &b) { return collator.compare(a.relative, b.relative) < 0; });
    return result;
}

// Verify the exact program on each user-initiated launch. Never open session files.
QString fingerprint(const Profile &p) {
    if (p.program.isEmpty() || p.dir.isEmpty() || insideData(p.dir) ||
        QFileInfo(p.dir).canonicalFilePath() != p.dir || executablePath(p.program) != p.program ||
        !QFileInfo(QDir(p.dir).filePath("tdata")).isDir())
        return {};
    QFile file(p.program);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file) || file.error() != QFile::NoError) return {};
    return QString::fromLatin1(hash.result().toHex());
}
