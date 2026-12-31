#pragma once

#include "AppCleaner.h"
#include "Simctl.h"

#include <functional>

// Xcode's data in ~/Library/Developer.
//
// - Derived data: the build outputs and indexes that Xcode keeps for each project, also for
//   projects deleted long ago. Each project's folder is named <project>-<28 letters> and says in
//   its info.plist where the project is and when Xcode last used it. A location for derived data
//   chosen in Xcode's settings is not read.
// - Simulators: the simulated devices with their apps and data, as simctl lists them.
// - Simulator runtimes: the systems that simulators run, several GB each. macOS keeps them
//   outside the folder.
// - Device support: the debug symbols of a device's system, which Xcode copies when a device with a
//   new system version is connected, and never deletes.
// - Archives: apps as they were sent to the App Store or to testers, with the debug symbols that
//   make their crash reports readable. A location chosen in Xcode's settings is not read.
//
// simctl deletes simulators and runtimes for good, so they are the user's choice at most. One that
// runs or was used not long ago is kept, and so is a runtime that such a simulator needs. Nothing
// says when device support was last used, and an archive cannot be made again exactly, so both are
// the user's choice, too.
class XcodeCleaner : public AppCleaner
{
public:
    // What was used within this many days is in use.
    static constexpr int RecentDays = 30;

    using SimctlRunner = std::function<Simctl::Result(const QStringList &arguments)>;

    // Tests replace the tool.
    explicit XcodeCleaner(SimctlRunner simctl = &Simctl::run);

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
    QList<Finding> findDerivedData(const QString &root, const CancelCheck &canceled) const;
    QList<Finding> findDeviceSupport(const QString &root) const;
    QList<Finding> findArchives(const QString &root) const;
    QList<Finding> findSimulators(const QString &root, bool devices, bool runtimes) const;

    SimctlRunner m_simctl;
};
