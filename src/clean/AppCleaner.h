#pragma once

#include "Scanner.h"

#include <QList>
#include <QString>
#include <QStringList>

// The operating systems a cleaner can support.
enum class System { MacOS, Windows, Linux };

// Knows how one app, such as Xcode, stores its data, and tells what in it is still used. An App
// folder (Folder::Kind::App) names its cleaner by id.
//
// A cleaner only sorts items into the verdicts and says why. AppCleaners::scan() measures them
// and keeps out links, mounted disks and anything outside the folder. The cleaner must work on
// every system the project builds for, so that its tests run there; root() says where the app
// itself exists. Code that needs one system's API goes in files of its own.
class AppCleaner
{
public:
    // A kind of data that the user can turn off for an app.
    struct Part
    {
        QString id;  // stable; stored in Folder::parts
        QString name;
        QString description;
    };

    virtual ~AppCleaner() = default;

    virtual QString id() const = 0;  // stable; stored in Folder::app
    virtual QString name() const = 0;
    virtual QString description() const = 0;
    virtual QList<Part> parts() const = 0;
    // The folder that holds the app's data on `system`, whether or not it exists. Empty when the
    // cleaner does not support the system.
    virtual QString root(System system) const = 0;
    // Folders outside `root` that hold data of the app, too. What is in them can be deleted like
    // what is in `root`, so name the narrowest ones.
    virtual QStringList otherFolders() const { return {}; }
    // Whether the app has data in the folder `root`.
    virtual bool hasData(const QString &root) const = 0;
    // What the app stores for these parts below `root` and otherFolders(), without sizes. A format it does not
    // recognize gives Verdict::Kept, never a guess. A finding may be inside a Kept one, whose size
    // then leaves it out, but never inside one that can be deleted. One that is not a file
    // (Finding::isFile) needs its size.
    virtual QList<Finding> find(const QString &root, const QStringList &parts,
                                const CancelCheck &canceled) const = 0;
    // Deletes a finding with a Finding::toolId through the app's own tool, for good. Returns false
    // with the reason in `error` when it stays.
    virtual bool removeByTool(const QString &toolId, QString *error) const;
};

namespace AppCleaners {

// Every cleaner, also those for other systems.
const QList<const AppCleaner *> &all();
// The cleaner with this id, or nullptr.
const AppCleaner *byId(const QString &id);

System currentSystem();
// Whether any cleaner supports `system`.
bool anyFor(System system);
// The cleaners whose app has data on this computer.
QList<const AppCleaner *> installed();

// Scans an App folder at `root`. The result's findings are everything the cleaner found, and its
// items are only those with Verdict::Unused. Sizes are the space taken on the disk, because
// virtual machine disks are sparse: their file size can be many times that. A finding outside
// `root` and the cleaner's otherFolders() is dropped, unless the app's own tool deletes it: then the cleaner gives its size.
ScanResult scan(const QString &appId, const QString &root, const QStringList &parts,
                const CancelCheck &canceled = {});
ScanResult scan(const AppCleaner &cleaner, const QString &root, const QStringList &parts,
                const CancelCheck &canceled = {});

// Deletes items of a scan, or moves them to the trash (Scanner::clean). Those with a toolId go
// through the app's own tool, which always deletes for good.
CleanResult clean(const QString &appId, const QList<ScanItem> &items, CleanMethod method,
                  const CancelCheck &canceled = {});
CleanResult clean(const AppCleaner &cleaner, const QList<ScanItem> &items, CleanMethod method,
                  const CancelCheck &canceled = {});

// Whether something is at `path`. Unknown when the system refuses to say, or when it is on a disk
// that is not connected: then it must not count as deleted.
enum class Presence { There, Gone, Unknown };
Presence presence(const QString &path);

} // namespace AppCleaners
