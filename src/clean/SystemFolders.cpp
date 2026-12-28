#include "SystemFolders.h"
#include "SystemFolders_p.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStorageInfo>

namespace SystemFolders {

namespace detail {

QString tr(const char *text)
{
    return QCoreApplication::translate("SystemFolders", text);
}

QString home(const QString &relative)
{
    return QDir::home().filePath(relative);
}

QString volumeLabel(const QStorageInfo &volume)
{
    QString root = QDir::toNativeSeparators(volume.rootPath());
    while (root.size() > 1 && (root.endsWith(QLatin1Char('\\')) || root.endsWith(QLatin1Char('/'))))
        root.chop(1);
    return root;
}

} // namespace detail

QList<SystemFolder> find()
{
    QList<SystemFolder> found;
    QSet<QString> seen;
    for (SystemFolder folder : detail::candidates()) {
        if (folder.path.isEmpty())
            continue;
        const QFileInfo info(folder.path);
        // A link could point anywhere, such as at a folder the user keeps.
        if (!info.isDir() || info.isSymbolicLink())
            continue;
        if (info.isJunction())
            continue;
        folder.path = QDir::cleanPath(QDir::fromNativeSeparators(folder.path));
        if (seen.contains(folder.path))
            continue;
        seen.insert(folder.path);
        folder.blocked = blockedReason(folder.path);
        found.append(folder);
    }
    return found;
}

bool isInTrash(const QString &path)
{
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    // The last part is the item itself; only the folders above it make it trash.
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        if (detail::isTrashFolder(parts.at(i)))
            return true;
    }
    return detail::isInOtherTrash(clean);
}

QString blockedReason(const QString &path)
{
    if (!isInTrash(path + QStringLiteral("/item")) || !detail::isPrivacyBlocked(path))
        return {};
    return detail::tr("macOS blocks this app from reading the Trash, so the app can neither show "
                      "its size nor empty it. Empty it in Finder instead. Only Full Disk Access "
                      "lifts the block, and it also lets the app read and delete all your data, "
                      "such as mail, messages and photos.");
}

} // namespace SystemFolders
