#pragma once

#include "model/CleanerType.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

// Something that cleaning would delete: a file or a folder with everything below it.
struct ScanItem
{
    QString path;
    qint64 bytes = 0;
    QString toolId;    // as in Finding
    QStringList with;  // as in Finding
};

// What an app's cleaner (AppCleaner) says about something the app stores.
enum class Verdict {
    Unused,  // nothing uses it any more: cleaning deletes it
    Choice,  // probably not needed: cleaning deletes it only when the user picks it
    Kept,    // in use, or not understood: never deleted
};

// Something an app stores, found by its cleaner.
struct Finding
{
    // Tells it apart from the others. When it is not a file, a name for the user instead.
    QString path;
    qint64 bytes = 0;
    Verdict verdict = Verdict::Kept;
    QString name;    // what it is, such as the project it belongs to
    QString reason;  // why it has its verdict, for the user
    // When set, only the app's own tool may delete it, by this id (AppCleaner::removeByTool). That
    // is for good, so it is never Unused: the user has to pick it.
    QString toolId;
    // Small files that are of no use without it, such as its entry in a list. AppCleaners::clean()
    // removes them once the item itself is gone.
    QStringList with;
    // What the user should know before looking at the items, such as that the app is running. The
    // findings it concerns share the text, which is shown once, above the list.
    QString notice;
    // False for what only the app knows, such as an image inside Docker's disk image. The cleaner
    // gives its size, and only the app's own tool can delete it.
    bool isFile = true;
};

struct ScanResult
{
    bool valid = false;        // false until a scan has finished
    qint64 totalBytes = 0;     // everything below the folder
    qint64 cleanableBytes = 0; // what cleaning would delete
    QList<ScanItem> items;     // largest first
    // App folders only, largest first: everything found. The Unused ones are also in `items`.
    QList<Finding> findings;
    QString error;             // the folder is missing or cannot be read
    QString errorHint;         // a longer explanation of the error, when there is one
    QDateTime finishedAt;
};

// What cleaning does with what it finds.
enum class CleanMethod {
    Trash,   // moves it to the trash; what is already in a trash is deleted
    Delete,  // deletes it for good
};

struct CleanResult
{
    qint64 freedBytes = 0;     // deleted for good
    qint64 trashedBytes = 0;   // moved to the trash
    QStringList failures;      // one line per path that could not be deleted or moved
    bool trashFailed = false;  // some of the failures are moves to the trash
};

// What one cleaner type would delete in a folder.
struct Detection
{
    QString typeId;
    qint64 bytes = 0;
    QList<ScanItem> items;  // largest first
};

// The cleaner types found in a folder.
struct DetectResult
{
    bool valid = false;         // false when canceled
    qint64 totalBytes = 0;      // everything below the folder
    qint64 cleanableBytes = 0;  // what all detected types together would delete
    QList<Detection> detections;  // largest first; only types that found something
    QString error;
};

// Returns true to stop the work early.
using CancelCheck = std::function<bool()>;

// Disks mounted below a folder (MountPoints) are not part of it: every scan leaves out their files,
// and a folder that holds one is sized but never deleted.
namespace Scanner {

// Walks a Matching folder at `path` and finds the subfolders that `types` would delete. With
// no types, nothing is deleted. Symbolic links are counted as their own size and never
// followed. Sizes are file sizes, not the disk blocks they use.
//
// `excludes` names entries directly inside `path` (first-level subfolders) that are never
// deleted or searched; they still count toward the folder's total size. Names compare without
// regard to case.
ScanResult scan(const QString &path, const QList<CleanerType> &types,
                const CancelCheck &canceled = {}, const QStringList &excludes = {});

// Scans the first-level subfolder `name` of a Matching folder at `path` and finds what `types`
// would delete in it: the same items that scan() finds there. The subfolder itself is one of
// them when a rule matches it. Excludes do not apply; the caller leaves excluded subfolders out
// or scans them with no types. A symbolic link is not followed, so it finds nothing.
ScanResult scanSubfolder(const QString &path, const QString &name, const QList<CleanerType> &types,
                         const CancelCheck &canceled = {});

// Lists everything inside a Whole folder at `path`, except `excludes` (as in scan()).
ScanResult scanWhole(const QString &path, const CancelCheck &canceled = {},
                     const QStringList &excludes = {});

// Scans the first-level subfolder `name` of a Whole folder at `path`: its one item is the
// subfolder itself, with everything in it. Excludes and links are treated as in scanSubfolder().
ScanResult scanWholeSubfolder(const QString &path, const QString &name,
                              const CancelCheck &canceled = {});

// Measures a Watch folder at `path`. The result has only a total size: no items, and nothing to
// clean. Unlike the other scans, it counts the space files take on the disk, because disk images
// are often sparse: their file size can be many times that.
ScanResult scanWatched(const QString &path, const CancelCheck &canceled = {});

// Finds which of `types` apply to `path`: walks it once with the rules of every type and
// reports, per type, what it would delete. A folder that several types match counts for each
// of them. `excludes` works as in scan(). Detection never suggests a Whole folder.
//
// Today detection covers the rule-based types, which are programming build outputs and
// dependencies. Other kinds of detection can add their findings to DetectResult later.
DetectResult detect(const QString &path, const QList<CleanerType> &types,
                    const CancelCheck &canceled = {}, const QStringList &excludes = {});

// The size of a file, or of a folder and everything below it.
qint64 treeSize(const QString &path, const CancelCheck &canceled = {});

// The space on the disk that a file takes, or a folder and everything below it.
qint64 diskSize(const QString &path, const CancelCheck &canceled = {});

// Why cleaning `path` as a Whole folder is refused, or an empty string. It is refused on a
// drive's root, the home folder and the folders above it. Matching folders are always safe.
QString unsafeWholeReason(const QString &path);

// Deletes the items, or moves them to the trash. Items already in a trash
// (SystemFolders::isInTrash) are always deleted. Read-only files and folders (such as Go's
// module cache) are made writable first. A move that fails is reported; it never falls back
// to deleting. An item that holds a mounted disk is left alone and reported, and so is one that
// only its app's tool may delete (AppCleaners::clean).
CleanResult clean(const QList<ScanItem> &items, CleanMethod method,
                  const CancelCheck &canceled = {});

// Moves a file, or a folder and everything below it, to the trash. Returns false when the
// item stays where it was. Sets `deleted` when the system deleted the item instead of keeping
// it in the trash, which Windows does with items too large for the Recycle Bin.
bool moveToTrash(const QString &path, QString *error = nullptr, bool *deleted = nullptr);

// Deletes a file, or a folder and everything below it. Does not follow symbolic links.
bool removeTree(const QString &path, QString *error = nullptr);

} // namespace Scanner
