#pragma once

#include "AppCleaner.h"
#include "FileLock.h"

#include <functional>

// Android's virtual devices in ~/.android/avd. A device is a folder <name>.avd, and a file
// <name>.ini beside it that says where the folder is.
//
// - Snapshots: a device's saved states, each about as large as its memory. The emulator makes the
//   quick boot one again when it closes. Without a snapshot the device keeps its apps and what
//   they saved, but what was only in memory is lost, so a snapshot is the user's choice.
// - Devices: whole devices not used for a while, which are the user's choice, and leftovers:
//   folders that no device uses, and the .ini files of deleted folders.
//
// A device goes with its snapshots, so they are listed one by one only when it stays. A running
// emulator holds a lock on its device's multiinstance.lock, and the file stays after it stops;
// nothing of a device goes while the lock is held, or when that is not known.
class AndroidCleaner : public AppCleaner
{
public:
    // What was used within this many days is in use.
    static constexpr int RecentDays = 30;

    using LockReader = std::function<FileLock::State(const QString &path)>;

    // Tests replace the reader of the lock that marks a running device.
    explicit AndroidCleaner(LockReader lockState = &FileLock::state);

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;

private:
    FileLock::State runningState(const QString &device) const;

    LockReader m_lockState;
};
