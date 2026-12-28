#pragma once

// Shared by SystemFolders.cpp and the platform files SystemFolders_win.cpp and
// SystemFolders_unix.cpp (macOS and Linux). Not part of the interface.

#include "SystemFolders.h"

class QStorageInfo;

namespace SystemFolders::detail {

QString tr(const char *text);
QString home(const QString &relative);
// A volume's root without the trailing separator, as shown to the user: "C:" or "/Volumes/USB".
QString volumeLabel(const QStorageInfo &volume);

// Defined in each platform's file.

// The folders this platform offers, before find() drops those that do not exist.
QList<SystemFolder> candidates();
// Whether a folder named `part` above an item makes the item trash.
bool isTrashFolder(const QString &part);
// Whether the clean path `path` is in a trash that a folder name alone does not show.
bool isInOtherTrash(const QString &path);
// Whether the system's privacy protection, not the file permissions, refuses to open `path`.
bool isPrivacyBlocked(const QString &path);

} // namespace SystemFolders::detail
