#pragma once

#include <QString>
#include <QStringList>

// The caches of the browser inside apps made with Electron, such as Claude and VS Code. The app
// makes them again, but it must not run while they go.
namespace WebCaches {

// The names of those directly in `folder` that hold something.
QStringList in(const QString &folder);

} // namespace WebCaches
