#pragma once

#include <QString>
#include <QStringList>

// The disks and other file systems mounted at a folder or below it, as they were when this was
// made. Their files are not the folder's: scans leave them out and cleaning never touches them.
// macOS mounts the files of connected devices and running simulators this way, in
// ~/Library/Developer/CoreDevice.
//
// On Windows a mounted disk is a junction, which scans never follow anyway, so this stays empty.
class MountPoints
{
public:
    explicit MountPoints(const QString &folder);

    // Whether something is mounted at `path`, written as a path at or below the folder.
    bool contains(const QString &path) const { return m_paths.contains(path); }
    // Whether something is mounted at `path` or below it.
    bool isAtOrBelow(const QString &path) const;

private:
    // Every mount point of the system. Must not wait for a slow network drive.
    static QStringList ofSystem();

    QStringList m_paths;  // spelled with the folder's own path in front
};
