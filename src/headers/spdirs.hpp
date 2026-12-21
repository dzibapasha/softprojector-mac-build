// The folder that open/save windows start in: the last folder used, or Documents.
// (Before, they started in the program's own working folder, which on a Mac is a random system folder.)
#ifndef SPDIRS_HPP
#define SPDIRS_HPP

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

inline QString spLastDir(const QString &fileName = QString())
{
    QSettings s(QStringLiteral("SoftProjector"), QStringLiteral("Paths"));
    QString dir = s.value(QStringLiteral("lastDir")).toString();
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return fileName.isEmpty() ? dir : dir + QLatin1Char('/') + fileName;
}

inline void spRememberDir(const QString &path)
{
    if (path.isEmpty())
        return;
    const QFileInfo fi(path);
    QSettings s(QStringLiteral("SoftProjector"), QStringLiteral("Paths"));
    s.setValue(QStringLiteral("lastDir"), fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath());
}

inline void spRememberDir(const QStringList &paths)
{
    if (!paths.isEmpty())
        spRememberDir(paths.first());
}

#endif // SPDIRS_HPP
