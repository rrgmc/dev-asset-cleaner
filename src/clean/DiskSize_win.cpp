#include "DiskSize.h"

#include <QDir>
#include <QFileInfo>

#include <qt_windows.h>

namespace DiskSize {

qint64 ofFile(const QFileInfo &file)
{
    const QString path = QDir::toNativeSeparators(file.filePath());
    DWORD high = 0;
    SetLastError(NO_ERROR);
    const DWORD low =
        GetCompressedFileSizeW(reinterpret_cast<const wchar_t *>(path.utf16()), &high);
    if (low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR)
        return file.size();
    return (static_cast<qint64>(high) << 32) | low;
}

} // namespace DiskSize
