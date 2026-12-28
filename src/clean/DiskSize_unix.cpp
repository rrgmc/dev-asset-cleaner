#include "DiskSize.h"

#include <QFile>
#include <QFileInfo>

#include <sys/stat.h>

namespace DiskSize {

qint64 ofFile(const QFileInfo &file)
{
    struct stat info;
    if (lstat(QFile::encodeName(file.filePath()).constData(), &info) != 0)
        return file.size();
    return static_cast<qint64>(info.st_blocks) * 512;  // st_blocks is always in 512-byte units
}

} // namespace DiskSize
