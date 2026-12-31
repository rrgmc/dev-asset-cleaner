#pragma once

#include "AppCleaner.h"

// The Node.js versions that nvm installed in ~/.nvm, and what it downloaded for them. nvm never
// deletes either by itself.
//
// - Versions: about 200 MB each, with the programs installed by `npm install -g` for that version.
//   The default version and one used not long ago are kept. The others are the user's choice: a
//   project can name a version in its .nvmrc file, and not every project is known.
// - Downloads: the archives of versions that are installed already.
//
// nvm is a shell function and not a program. Its `nvm uninstall` deletes the version's folder and
// the aliases that name the version, and so does this. A folder set by NVM_DIR is not read: an app
// does not see a shell's variables.
class NvmCleaner : public AppCleaner
{
public:
    // What was used within this many days is in use.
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
