// The Windows system folders: each drive's Recycle Bin, error reports, crash dumps and shader
// caches.

#include "SystemFolders_p.h"

#include <QDir>
#include <QStorageInfo>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>

namespace SystemFolders::detail {

namespace {

// The current user's security identifier, such as S-1-5-21-…-1001; each drive's Recycle Bin
// keeps the user's files in a folder with this name.
QString userSid()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    QString result;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray buffer(static_cast<qsizetype>(size), '\0');
    if (size > 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
        LPWSTR text = nullptr;
        const auto *user = reinterpret_cast<const TOKEN_USER *>(buffer.constData());
        if (ConvertSidToStringSidW(user->User.Sid, &text)) {
            result = QString::fromWCharArray(text);
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return result;
}

// %LOCALAPPDATA%\relative.
QString localAppData(const QString &relative)
{
    const QString base = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    return base.isEmpty() ? QString() : QDir(base).filePath(relative);
}

} // namespace

QList<SystemFolder> candidates()
{
    QList<SystemFolder> list;
    if (const QString sid = userSid(); !sid.isEmpty()) {
        for (const QStorageInfo &volume : QStorageInfo::mountedVolumes()) {
            if (!volume.isValid() || !volume.isReady() || volume.isReadOnly())
                continue;
            list.append({tr("Recycle Bin (%1)").arg(volumeLabel(volume)),
                         QDir(volume.rootPath()).filePath(QStringLiteral("$Recycle.Bin/") + sid),
                         tr("Files you deleted on this drive. Emptying it deletes them for good.")});
        }
    }
    const QString reports = tr("Reports Windows keeps about programs that stopped working.");
    list.append({tr("Windows error reports"),
                 localAppData(QStringLiteral("Microsoft/Windows/WER/ReportArchive")), reports});
    list.append({tr("Windows error reports (queued)"),
                 localAppData(QStringLiteral("Microsoft/Windows/WER/ReportQueue")), reports});
    list.append({tr("Crash dumps"), localAppData(QStringLiteral("CrashDumps")),
                 tr("Memory dumps of programs that crashed.")});
    const QString shaders = tr("Compiled graphics shaders. Games and programs compile them again "
                               "when they need them.");
    list.append({tr("DirectX shader cache"), localAppData(QStringLiteral("D3DSCache")), shaders});
    list.append({tr("NVIDIA DirectX shader cache"), localAppData(QStringLiteral("NVIDIA/DXCache")),
                 shaders});
    list.append({tr("NVIDIA OpenGL shader cache"), localAppData(QStringLiteral("NVIDIA/GLCache")),
                 shaders});
    list.append({tr("AMD DirectX shader cache"), localAppData(QStringLiteral("AMD/DxCache")),
                 shaders});
    return list;
}

bool isTrashFolder(const QString &part)
{
    return part.compare(QStringLiteral("$Recycle.Bin"), Qt::CaseInsensitive) == 0;
}

bool isInOtherTrash(const QString &path)
{
    Q_UNUSED(path);
    return false;
}

bool isPrivacyBlocked(const QString &)
{
    return false;
}

} // namespace SystemFolders::detail
