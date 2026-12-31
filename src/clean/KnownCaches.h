#pragma once

#include <QList>
#include <QString>

// Caches of programming tools that are safe to empty: what they hold can be downloaded or built
// again. Most tools do that by themselves; `note` says when one does not. Offered in the Add menu, as
// Whole folders.
struct KnownCache
{
    QString name;
    QString path;  // with '/' separators
    QString note = {};  // what to know before emptying it, or empty
};

namespace KnownCaches {

// The caches that exist on this computer, in a fixed order.
QList<KnownCache> find();

// The note of the cache at this path; empty for any other folder.
QString note(const QString &path);

} // namespace KnownCaches
