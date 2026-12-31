#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QUuid>

// A monitored folder.
struct Folder
{
    // What cleaning deletes, if anything.
    // - Whole: everything inside the folder, but not the folder itself. For caches such as the
    //   Go module cache or a downloads folder.
    // - Matching: only the subfolders, at any depth, that the folder's cleaner types match. For
    //   a folder of projects, where only build outputs and dependency folders should go.
    // - Watch: nothing, ever. The folder is only measured, by the space it takes on the disk.
    //   For data worth keeping an eye on, such as disk images and session histories.
    // - App: what an app no longer needs in its own data, as the app's cleaner (AppCleaner) finds
    //   it. `app` names the cleaner and `parts` the kinds of data it looks at.
    // Stored by name (kindId); a name this version does not know loads as Matching, which
    // deletes nothing without types.
    enum class Kind { Whole, Matching, Watch, App };

    static QList<Kind> kinds();  // in the order the folder dialog offers them
    static QString kindId(Kind kind);
    static QString kindName(Kind kind);
    static QString kindDescription(Kind kind);

    QUuid id;
    QString name;
    QString path;          // with '/' separators
    QStringList typeIds;   // cleaner types of a Matching folder; the other kinds have none
    // Warn when more than this can be cleaned, or when a Watch folder is larger; 0 turns it off.
    qint64 warnBytes = 0;
    QUuid groupId;         // not in the folder's JSON: the file nests folders in their group
    QStringList excludes;  // names of first-level subfolders that cleaning never touches
    Kind kind = Kind::Matching;
    QString app;           // App folders: the cleaner's id (AppCleaner::id)
    QStringList parts;     // App folders: the ids of the cleaner's parts in use
    // Whether the folder counts in the space to clean warning (Settings::cleanAlert) and its
    // own warnBytes can make the tray warn. Off, it is still scanned and cleaned.
    bool inWarnings = true;
    // Whether the folder's first-level subfolders are listed one by one: to clean each in a Whole
    // folder, or to see the size of each in a Watch folder. A Matching folder always lists them.
    bool subfolders = false;

    bool listsSubfolders() const { return kind == Kind::Matching || subfolders; }

    QJsonObject toJson() const;
    static Folder fromJson(const QJsonObject &obj);

    friend bool operator==(const Folder &, const Folder &) = default;
};
