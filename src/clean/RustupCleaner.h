#pragma once

#include "AppCleaner.h"
#include "Tool.h"

#include <functional>

// The Rust toolchains in ~/.rustup. A toolchain is one installed version of Rust, 1 to 2 GB, and
// rustup, the tool that installs them, never deletes one by itself.
//
// The default toolchain, one set for a folder that still exists, and one used not long ago are
// kept. The others are the user's choice, because a project can name a toolchain in a file of its
// own, and not every project is known. Only rustup deletes a toolchain, for good, because it keeps
// records of them; it can download one again.
//
// One that rustup did not install is kept, and so is every toolchain when rustup's settings are not
// understood. A folder set by RUSTUP_HOME is not read: an app does not see a shell's variables.
class RustupCleaner : public AppCleaner
{
public:
    // What was used within this many days is in use.
    static constexpr int RecentDays = 30;

    using Runner =
        std::function<Tool::Result(const QString &program, const QStringList &arguments)>;

    RustupCleaner();
    // Tests replace rustup's folder, the places where its program can be, and how it is run.
    RustupCleaner(const QString &home, const QStringList &programs, Runner run);

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;
    bool removeByTool(const QString &toolId, QString *error) const override;

private:
    // The path of rustup's program, or empty.
    QString program() const;

    QString m_home;
    QStringList m_programs;
    Runner m_run;
};
