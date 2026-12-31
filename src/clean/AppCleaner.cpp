#include "AppCleaner.h"

#include "ClaudeCleaner.h"
#include "MountPoints.h"
#include "XcodeCleaner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <filesystem>

namespace {
QString tr(const char *text)
{
    return QCoreApplication::translate("AppCleaner", text);
}
} // namespace

namespace AppCleaners {

const QList<const AppCleaner *> &all()
{
    static const ClaudeCleaner claude;
    static const XcodeCleaner xcode;
    static const QList<const AppCleaner *> cleaners{&claude, &xcode};
    return cleaners;
}

const AppCleaner *byId(const QString &id)
{
    for (const AppCleaner *cleaner : all()) {
        if (cleaner->id() == id)
            return cleaner;
    }
    return nullptr;
}

System currentSystem()
{
#if defined(Q_OS_MACOS)
    return System::MacOS;
#elif defined(Q_OS_WIN)
    return System::Windows;
#else
    return System::Linux;
#endif
}

bool anyFor(System system)
{
    return std::any_of(all().cbegin(), all().cend(), [system](const AppCleaner *cleaner) {
        return !cleaner->root(system).isEmpty();
    });
}

QList<const AppCleaner *> installed()
{
    QList<const AppCleaner *> found;
    for (const AppCleaner *cleaner : all()) {
        const QString root = cleaner->root(currentSystem());
        if (!root.isEmpty() && cleaner->hasData(root))
            found.append(cleaner);
    }
    return found;
}

ScanResult scan(const QString &appId, const QString &root, const QStringList &parts,
                const CancelCheck &canceled)
{
    ScanResult result;
    const AppCleaner *cleaner = byId(appId);
    if (!cleaner) {
        result.error = tr("This version does not know the app.");
    } else if (!QFileInfo(root).isDir()) {
        result.error = tr("The folder does not exist.");
    } else {
        const MountPoints mounts(root);
        const QString below = root + QLatin1Char('/');
        for (Finding f : cleaner->find(root, parts, canceled)) {
            if (canceled && canceled())
                break;
            const QFileInfo info(f.path);
            if (f.path != QDir::cleanPath(f.path) || !f.path.startsWith(below)
                || info.isSymbolicLink() || info.isJunction())
                continue;
            f.bytes = Scanner::diskSize(f.path, canceled);
            if (mounts.isAtOrBelow(f.path)) {
                f.verdict = Verdict::Kept;
                f.reason = tr("Another disk is mounted in it.");
            }
            result.totalBytes += f.bytes;
            if (f.verdict == Verdict::Unused) {
                result.cleanableBytes += f.bytes;
                result.items.append(ScanItem{f.path, f.bytes});
            }
            result.findings.append(f);
        }
        std::sort(result.findings.begin(), result.findings.end(),
                  [](const Finding &a, const Finding &b) { return a.bytes > b.bytes; });
        std::sort(result.items.begin(), result.items.end(),
                  [](const ScanItem &a, const ScanItem &b) { return a.bytes > b.bytes; });
    }
    result.valid = !(canceled && canceled());
    result.finishedAt = QDateTime::currentDateTime();
    return result;
}

Presence presence(const QString &path)
{
    namespace fs = std::filesystem;
    const fs::path whole(path.toStdU16String());
    if (!whole.is_absolute())
        return Presence::Unknown;
    fs::path current;
    for (const fs::path &part : whole) {
        current /= part;
        std::error_code error;
        fs::file_status status = fs::symlink_status(current, error);
        if (status.type() == fs::file_type::symlink) {
            // A link to nothing may lead to a disk that is not connected.
            status = fs::status(current, error);
            if (!fs::exists(status))
                return Presence::Unknown;
        }
        if (status.type() == fs::file_type::not_found) {
            // A missing drive on Windows, or a missing disk in /Volumes on macOS.
            const bool disk = current == whole.root_name() || current == whole.root_path()
                              || current.parent_path() == fs::path("/Volumes");
            return disk ? Presence::Unknown : Presence::Gone;
        }
        if (!fs::status_known(status))
            return Presence::Unknown;
    }
    return Presence::There;
}

} // namespace AppCleaners
