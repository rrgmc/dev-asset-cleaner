#pragma once

#include "AppCleaner.h"
#include "FileLock.h"

#include <functional>

// What Gradle, a build tool for Java, Kotlin and Android projects, stores for itself in ~/.gradle.
//
// - JDKs: the Java versions that Gradle downloaded for projects that ask for one, and the archives
//   it unpacked them from. Gradle never deletes either.
// - Versions: the programs of each Gradle version that a project's wrapper downloaded, and the
//   caches of each version. Gradle deletes those not used for 30 days itself, but only when some
//   Gradle still runs on this computer and the user did not turn that off.
//
// What the versions share, such as the downloaded dependencies, is not looked at: KnownCaches
// offers it with the rest of ~/.gradle/caches.
//
// Gradle works in a background process, the daemon, that stays for a while after a build. It holds
// a lock on its version's fileHashes.lock, a file that stays after it stops. Another daemon of the
// same version can make it let go while it is idle, so what was used not long ago is kept, too. A
// folder set by GRADLE_USER_HOME is not read: an app does not see a shell's variables.
class GradleCleaner : public AppCleaner
{
public:
    // What was used within this many days is in use.
    static constexpr int RecentDays = 30;

    using LockReader = std::function<FileLock::State(const QString &path)>;

    // Tests replace the reader of the locks.
    explicit GradleCleaner(LockReader lockState = &FileLock::state);

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;

private:
    // Free also when there is no such file: then nothing ever locked it.
    FileLock::State lockState(const QString &path) const;
    QList<Finding> jdks(const QString &root) const;
    QList<Finding> versions(const QString &root) const;

    LockReader m_lockState;
};
