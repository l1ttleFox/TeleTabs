#pragma once
#include <QtCore>

struct Profile {
    QString dir, relative, program;
    QString alias, group;
    bool favorite = false;

    QString name() const;
    QString key() const;
    bool matches(const QString &text) const;
    QStringList arguments() const { return {"-workdir", QDir::toNativeSeparators(dir)}; }
    void load(QSettings &settings);
    void save(QSettings &settings) const;
};

struct Catalog {
    QList<Profile> profiles;
    int inaccessible = 0;
};

using Cancellation = std::shared_ptr<std::atomic_bool>;
Catalog discover(const QString &root, const QString &sharedProgram = {}, Cancellation cancel = {});
QString executablePath(const QString &selected);
QString fingerprint(const Profile &profile);
QString idFor(const QString &path);
