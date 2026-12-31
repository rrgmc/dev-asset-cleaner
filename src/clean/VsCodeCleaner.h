#pragma once

#include "AppCleaner.h"
#include "ProcessAlive.h"

#include <functional>

// The data of Visual Studio Code: its user data folder, and the folder of its extensions.
//
// - Caches: what the built-in browser keeps, compiled code, and downloads of extensions that are
//   installed already. VS Code makes them again.
// - Project storage: what VS Code and its extensions keep for each project folder, such as an
//   index. VS Code never deletes it. It can hold chats, so that of a project that is gone is the
//   user's choice and never unused.
// - Extensions: what is left of extensions that were removed or never finished installing.
//
// VS Code writes its process id to code.lock when it starts and deletes the file when it quits.
// Nothing goes while it runs, or when that is not known. Settings, the local file history and
// files not saved yet are not looked at.
class VsCodeCleaner : public AppCleaner
{
public:
    // An installation that began within this many days may still finish.
    static constexpr int RecentDays = 30;

    using ProcessReader = std::function<ProcessAlive::State(qint64 pid)>;

    VsCodeCleaner();
    // Tests replace the check of a process and the folder of the extensions.
    VsCodeCleaner(ProcessReader process, const QString &extensions);

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    QStringList otherFolders() const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;

private:
    ProcessAlive::State runningState(const QString &root) const;

    ProcessReader m_process;
    QString m_extensions;
};
