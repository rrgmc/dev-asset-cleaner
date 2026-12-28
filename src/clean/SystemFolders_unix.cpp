// The system folders on macOS and Linux: the user's Trash and each volume's, and crash reports
// (macOS); the freedesktop.org trash and thumbnails (both).

#include "SystemFolders_p.h"

#include <QDir>
#include <QFile>
#include <QStorageInfo>

#include <cerrno>
#include <dirent.h>
#include <unistd.h>

namespace SystemFolders::detail {

QList<SystemFolder> candidates()
{
    QList<SystemFolder> list;
    const QString emptying = tr("Emptying it deletes them for good.");
#ifdef Q_OS_MACOS
    list.append({tr("Trash"), home(QStringLiteral(".Trash")),
                 tr("Files you moved to the Trash. %1").arg(emptying)});
    // Other volumes keep the user's trash in .Trashes/<user id>.
    const QString uid = QString::number(getuid());
    for (const QStorageInfo &volume : QStorageInfo::mountedVolumes()) {
        if (!volume.isValid() || !volume.isReady() || volume.isReadOnly()
            || !volume.rootPath().startsWith(QStringLiteral("/Volumes/")))
            continue;
        const QString name = volume.name().isEmpty() ? volumeLabel(volume) : volume.name();
        list.append({tr("Trash on %1").arg(name),
                     QDir(volume.rootPath()).filePath(QStringLiteral(".Trashes/") + uid),
                     tr("Files you moved to the Trash from this volume. %1").arg(emptying)});
    }
    list.append({tr("Crash reports"), home(QStringLiteral("Library/Logs/DiagnosticReports")),
                 tr("Reports macOS keeps about programs that crashed or hung.")});
#endif
    // The freedesktop.org trash, used on Linux and by some command-line tools elsewhere.
    const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    list.append({tr("Trash (freedesktop.org)"),
                 dataHome.isEmpty() ? home(QStringLiteral(".local/share/Trash"))
                                    : QDir(dataHome).filePath(QStringLiteral("Trash")),
                 tr("Files moved to the trash by desktop environments and command-line tools. "
                    "%1")
                     .arg(emptying)});
    const QString cacheHome = qEnvironmentVariable("XDG_CACHE_HOME");
    list.append({tr("Thumbnails"),
                 cacheHome.isEmpty() ? home(QStringLiteral(".cache/thumbnails"))
                                     : QDir(cacheHome).filePath(QStringLiteral("thumbnails")),
                 tr("Previews of pictures and documents. File managers make them again.")});
    return list;
}

bool isTrashFolder(const QString &part)
{
    // ~/.Trash and a volume's .Trashes on macOS; a volume's .Trash or .Trash-<uid> in the
    // freedesktop.org specification.
    if (part == QStringLiteral(".Trash") || part == QStringLiteral(".Trashes")
        || part.startsWith(QStringLiteral(".Trash-")))
        return true;
    return false;
}

bool isInOtherTrash(const QString &path)
{
    const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    const QString home =
        QDir::cleanPath(dataHome.isEmpty() ? QDir::home().filePath(QStringLiteral(".local/share/Trash"))
                                           : QDir(dataHome).filePath(QStringLiteral("Trash")));
    if (path.startsWith(home + QLatin1Char('/')))
        return true;
    return false;
}

bool isPrivacyBlocked(const QString &path)
{
#ifdef Q_OS_MACOS
    if (DIR *dir = opendir(QFile::encodeName(path).constData())) {
        closedir(dir);
        return false;
    }
    // Missing file permissions give EACCES instead.
    return errno == EPERM;
#else
    Q_UNUSED(path)
    return false;
#endif
}

} // namespace SystemFolders::detail
