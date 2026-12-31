#pragma once

#include "AppCleaner.h"

// Xcode's data in ~/Library/Developer. Today only its derived data: the build outputs and indexes
// that Xcode keeps for each project, also for projects deleted long ago.
//
// Each project's folder is named <project>-<28 letters> and says in its info.plist where the
// project is and when Xcode last used it. A location for derived data chosen in Xcode's settings
// is not read.
class XcodeCleaner : public AppCleaner
{
public:
    // A project used within this many days is in use.
    static constexpr int RecentDays = 30;

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;
};
