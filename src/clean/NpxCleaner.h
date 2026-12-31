#pragma once

#include "AppCleaner.h"

#include <QByteArray>

#include <functional>
#include <optional>

// The packages that npx, npm's command to run a package without installing it, downloaded to
// ~/.npm/_npx. Each request, such as `npx prettier`, has its own folder there, named by a hash and
// with every package it depends on. npm never deletes them.
//
// npm does not note when it runs a package, but on each run it asks the registry (the server that
// has the packages) for the package's details, and writes the answer to its download cache. The
// date of that entry is the last use, or later when something else asked for the same package. An
// npm that is told to work offline does not ask, so the read dates of the package's programs count,
// too. They alone are not enough: macOS notes a read only when the file was not in memory.
//
// A package that runs, such as an MCP server, can have started long ago, so the running programs
// are looked at as well. A folder set by npm's `cache` setting is not read.
class NpxCleaner : public AppCleaner
{
public:
    // What was used within this many days is in use.
    static constexpr int RecentDays = 30;

    // The command lines and environments of the user's running programs, or nothing when they
    // cannot be read. Both are needed: a program can change the command line that others see, and
    // npx adds the package's folder to PATH.
    using ProgramReader = std::function<std::optional<QByteArray>()>;
    static std::optional<QByteArray> runningPrograms();

    // Tests replace the reader of the running programs.
    explicit NpxCleaner(ProgramReader programs = &NpxCleaner::runningPrograms);

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;

private:
    ProgramReader m_programs;
};
