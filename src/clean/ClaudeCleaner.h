#pragma once

#include "AppCleaner.h"
#include "FileLock.h"

#include <functional>

// The data of the Claude desktop app. Each account the user keeps apart has a profile, a folder
// with the app's data, found by what is in it because the user picks its name.
//
// - Web caches: what the app's built-in browser keeps to load faster. It makes them again.
// - Cowork VM: the virtual machine that Cowork runs in. Claude downloads it again when it needs
//   it, but what a session keeps in it is lost, so a profile with Cowork sessions keeps its VM.
//   Claude also uses it for other things, such as commands of remote sessions, so a VM in a
//   profile without sessions is the user's choice and never unused.
//
// Nothing in a profile goes while Claude runs with it, or when that is not known. Conversations,
// Claude Code's history and settings are not looked at.
class ClaudeCleaner : public AppCleaner
{
public:
    using LockReader = std::function<FileLock::State(const QString &path)>;

    // Tests replace the reader of the lock that marks a running app.
    explicit ClaudeCleaner(LockReader lockState = &FileLock::state);

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;

private:
    LockReader m_lockState;
};
