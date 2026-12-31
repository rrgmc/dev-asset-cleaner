#include "AppCleaner.h"

#include "AndroidCleaner.h"
#include "ClaudeCleaner.h"
#include "DockerCleaner.h"
#include "GradleCleaner.h"
#include "MountPoints.h"
#include "NpxCleaner.h"
#include "NvmCleaner.h"
#include "RustupCleaner.h"
#include "VsCodeCleaner.h"
#include "XcodeCleaner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace {
QString tr(const char *text)
{
    return QCoreApplication::translate("AppCleaner", text);
}

// Takes the size of a finding inside another one off the outer one, so that nothing counts twice.
// Drops the inner one when the outer one can be deleted, as both cannot be the user's choice.
void leaveOutNested(QList<Finding> &findings)
{
    QList<Finding> kept;
    for (const Finding &inner : std::as_const(findings)) {
        const auto outer = std::find_if(findings.begin(), findings.end(), [&](const Finding &f) {
            return inner.isFile && f.isFile && inner.path.startsWith(f.path + QLatin1Char('/'));
        });
        if (outer != findings.end() && outer->verdict != Verdict::Kept)
            continue;
        kept.append(inner);
    }
    for (Finding &outer : kept) {
        if (!outer.isFile)
            continue;
        qint64 nested = 0;
        for (const Finding &f : std::as_const(kept)) {
            if (f.isFile && f.path.startsWith(outer.path + QLatin1Char('/')))
                nested += f.bytes;
        }
        outer.bytes = std::max<qint64>(0, outer.bytes - nested);
    }
    findings = kept;
}
} // namespace

bool AppCleaner::removeByTool(const QString &, QString *error) const
{
    if (error)
        *error = tr("The app has no tool for this.");
    return false;
}

namespace AppCleaners {

const QList<const AppCleaner *> &all()
{
    static const AndroidCleaner android;
    static const ClaudeCleaner claude;
    static const DockerCleaner docker;
    static const GradleCleaner gradle;
    static const NpxCleaner npx;
    static const NvmCleaner nvm;
    static const RustupCleaner rustup;
    static const VsCodeCleaner vsCode;
    static const XcodeCleaner xcode;
    static const QList<const AppCleaner *> cleaners{&android, &claude, &docker, &gradle,
                                                      &npx, &nvm, &rustup, &vsCode, &xcode};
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
    if (const AppCleaner *cleaner = byId(appId))
        return scan(*cleaner, root, parts, canceled);
    ScanResult result;
    result.error = tr("This version does not know the app.");
    result.valid = !(canceled && canceled());
    result.finishedAt = QDateTime::currentDateTime();
    return result;
}

ScanResult scan(const AppCleaner &cleaner, const QString &root, const QStringList &parts,
                const CancelCheck &canceled)
{
    ScanResult result;
    if (!QFileInfo(root).isDir()) {
        result.error = tr("The folder does not exist.");
    } else {
        struct Place
        {
            QString below;
            MountPoints mounts;
        };
        QList<Place> places;
        for (const QString &folder : QStringList{root} + cleaner.otherFolders()) {
            if (QFileInfo(folder).isDir())
                places.append(Place{folder + QLatin1Char('/'), MountPoints(folder)});
        }
        const auto isInside = [&places](const QString &path) {
            return std::any_of(places.cbegin(), places.cend(), [&path](const Place &place) {
                return path.startsWith(place.below);
            });
        };
        const auto isPlain = [](const QString &path) {
            const QFileInfo info(path);
            return path == QDir::cleanPath(path) && !info.isSymbolicLink() && !info.isJunction();
        };
        for (Finding f : cleaner.find(root, parts, canceled)) {
            if (canceled && canceled())
                break;
            const bool byTool = !f.toolId.isEmpty();
            if (!f.isFile) {
                if (f.verdict != Verdict::Kept)
                    f.verdict = byTool ? Verdict::Choice : Verdict::Kept;
                f.with.clear();
                result.findings.append(f);
                continue;
            }
            const bool inside = isInside(f.path);
            if (!isPlain(f.path) || (!inside && !byTool))
                continue;
            if (inside)
                f.bytes = Scanner::diskSize(f.path, canceled);
            if (byTool && f.verdict == Verdict::Unused)
                f.verdict = Verdict::Choice;
            if (std::any_of(places.cbegin(), places.cend(), [&f](const Place &place) {
                    return place.mounts.isAtOrBelow(f.path);
                })) {
                f.verdict = Verdict::Kept;
                f.reason = tr("Another disk is mounted in it.");
            }
            f.with.removeIf([&](const QString &path) {
                return !isPlain(path) || !isInside(path) || !QFileInfo(path).isFile();
            });
            result.findings.append(f);
        }
        leaveOutNested(result.findings);
        for (const Finding &f : std::as_const(result.findings)) {
            result.totalBytes += f.bytes;
            if (f.verdict == Verdict::Unused) {
                result.cleanableBytes += f.bytes;
                result.items.append(ScanItem{f.path, f.bytes, {}, f.with});
            }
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

CleanResult clean(const QString &appId, const QList<ScanItem> &items, CleanMethod method,
                  const CancelCheck &canceled)
{
    const AppCleaner *cleaner = byId(appId);
    return cleaner ? clean(*cleaner, items, method, canceled) : CleanResult{};
}

CleanResult clean(const AppCleaner &cleaner, const QList<ScanItem> &items, CleanMethod method,
                  const CancelCheck &canceled)
{
    QList<ScanItem> files;
    QList<ScanItem> byTool;
    for (const ScanItem &item : items)
        (item.toolId.isEmpty() ? files : byTool).append(item);
    CleanResult result = Scanner::clean(files, method, canceled);
    // What belongs to an item that stayed has to stay, too.
    QList<ScanItem> with;
    for (const ScanItem &item : std::as_const(files)) {
        if (item.with.isEmpty() || presence(item.path) != Presence::Gone)
            continue;
        for (const QString &path : item.with)
            with.append(ScanItem{path, 0});
    }
    const CleanResult rest = Scanner::clean(with, method);
    result.failures += rest.failures;
    result.trashFailed |= rest.trashFailed;
    for (const ScanItem &item : std::as_const(byTool)) {
        if (canceled && canceled())
            break;
        QString error;
        if (cleaner.removeByTool(item.toolId, &error))
            result.freedBytes += item.bytes;
        else
            result.failures.append(
                QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(item.path), error));
    }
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
