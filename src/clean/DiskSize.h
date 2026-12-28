#pragma once

#include <QtTypes>

class QFileInfo;

namespace DiskSize {

// The space a file takes on its disk. Less than the file's size when the file is sparse or
// compressed. Falls back to the file's size when the system does not answer.
qint64 ofFile(const QFileInfo &file);

} // namespace DiskSize
