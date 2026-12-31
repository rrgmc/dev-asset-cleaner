#include "MountPoints.h"

#include <QFileInfo>

MountPoints::MountPoints(const QString &folder)
{
    const QStringList all = ofSystem();
    if (all.isEmpty())
        return;
    // The system lists real paths, while the folder may be reached through a symbolic link.
    const QString real = QFileInfo(folder).canonicalFilePath();
    if (real.isEmpty())
        return;
    const QString below = real.endsWith(QLatin1Char('/')) ? real : real + QLatin1Char('/');
    const QString prefix =
        folder.endsWith(QLatin1Char('/')) ? folder : folder + QLatin1Char('/');
    for (const QString &mount : all) {
        if (mount == real)
            m_paths.append(folder);
        else if (mount.startsWith(below))
            m_paths.append(prefix + mount.mid(below.size()));
    }
}

bool MountPoints::isAtOrBelow(const QString &path) const
{
    for (const QString &mount : m_paths) {
        if (mount == path || mount.startsWith(path + QLatin1Char('/')))
            return true;
    }
    return false;
}
