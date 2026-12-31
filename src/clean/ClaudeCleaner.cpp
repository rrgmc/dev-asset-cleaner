#include "ClaudeCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLocale>

#include <optional>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ClaudeCleaner", text);
}

QString cachesPart()
{
    return QStringLiteral("web-caches");
}

QString vmPart()
{
    return QStringLiteral("cowork-vm");
}

constexpr QDir::Filters Folders =
    QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks;

QFileInfoList profiles(const QString &root)
{
    QFileInfoList found;
    for (const QFileInfo &folder : QDir(root).entryInfoList(Folders, QDir::Name)) {
        if (QFileInfo(folder.filePath() + QStringLiteral("/claude_desktop_config.json")).isFile())
            found.append(folder);
    }
    return found;
}

// The caches directly in a profile, or in one of its partitions.
QStringList cachesIn(const QString &folder)
{
    static const QStringList names{
        QStringLiteral("Cache"),           QStringLiteral("Cache.noindex"),
        QStringLiteral("Code Cache"),      QStringLiteral("Code Cache.noindex"),
        QStringLiteral("GPUCache"),        QStringLiteral("GPUPersistentCache"),
        QStringLiteral("DawnGraphiteCache"), QStringLiteral("DawnWebGPUCache"),
        QStringLiteral("GraphiteDawnCache"), QStringLiteral("Shared Dictionary"),
    };
    QStringList found;
    for (const QString &name : names) {
        const QDir cache(folder + QLatin1Char('/') + name);
        if (cache.exists() && !cache.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
            found.append(name);
    }
    return found;
}

// How many Cowork sessions the profile has, stored as
// local-agent-mode-sessions/<account>/<organization>/[agent/]local_<id>. Nothing when the folder
// is missing or cannot be read.
std::optional<int> coworkSessions(const QString &profile)
{
    const QString top = profile + QStringLiteral("/local-agent-mode-sessions");
    if (!QFileInfo(top).isDir() || !QFileInfo(top).isReadable())
        return std::nullopt;
    int count = 0;
    QStringList level{top};
    for (int depth = 0; depth < 4 && !level.isEmpty(); ++depth) {
        QStringList next;
        for (const QString &folder : level) {
            for (const QFileInfo &e : QDir(folder).entryInfoList(Folders)) {
                if (e.fileName().startsWith(QLatin1String("local_")))
                    ++count;
                else if (!e.isReadable())
                    return std::nullopt;
                else
                    next.append(e.filePath());
            }
        }
        level = next;
    }
    return count;
}

void judgeVm(Finding &f, const QString &profile)
{
    const std::optional<int> sessions = coworkSessions(profile);
    if (!sessions) {
        f.verdict = Verdict::Kept;
        f.reason = tr("Whether Cowork has sessions in this profile cannot be checked.");
        return;
    }
    if (*sessions > 0) {
        f.verdict = Verdict::Kept;
        f.reason = tr("This profile has Cowork sessions.");
        return;
    }
    // The machine writes to its disk while it runs.
    const QFileInfo disk(f.path + QStringLiteral("/rootfs.img"));
    f.verdict = Verdict::Choice;
    f.reason = disk.exists()
                   ? tr("No Cowork sessions in this profile. Last used on %1. Claude downloads it "
                        "again when it needs it.")
                         .arg(QLocale().toString(disk.lastModified().date(), QLocale::ShortFormat))
                   : tr("No Cowork sessions in this profile. Claude downloads it again when it "
                        "needs it.");
}

} // namespace

ClaudeCleaner::ClaudeCleaner(LockReader lockState)
    : m_lockState(std::move(lockState))
{
}

QString ClaudeCleaner::id() const
{
    return QStringLiteral("claude");
}

QString ClaudeCleaner::name() const
{
    return QStringLiteral("Claude");
}

QString ClaudeCleaner::description() const
{
    return tr("Finds the caches and the Cowork virtual machine of each profile of the Claude "
              "desktop app. Quit Claude before you clean: what a running Claude uses is kept.");
}

QList<AppCleaner::Part> ClaudeCleaner::parts() const
{
    return {{cachesPart(), tr("Web caches"),
             tr("What Claude's built-in browser keeps to load faster. It makes them again.")},
            {vmPart(), tr("Cowork VM"),
             tr("The virtual machine that Cowork runs in. Kept in a profile with Cowork "
                "sessions.")}};
}

QString ClaudeCleaner::root(System system) const
{
    // Not on Windows yet: where the app keeps its data there, and how to tell that it runs, have
    // not been checked.
    return system == System::MacOS
               ? QDir::home().filePath(QStringLiteral("Library/Application Support"))
               : QString();
}

bool ClaudeCleaner::hasData(const QString &root) const
{
    return !profiles(root).isEmpty();
}

QList<Finding> ClaudeCleaner::find(const QString &root, const QStringList &parts,
                                   const CancelCheck &canceled) const
{
    QList<Finding> findings;
    for (const QFileInfo &profile : profiles(root)) {
        if (canceled && canceled())
            break;
        const QString path = profile.filePath();
        QList<Finding> found;
        if (parts.contains(cachesPart())) {
            const auto addCaches = [&](const QString &folder, const QString &prefix) {
                for (const QString &cache : cachesIn(folder)) {
                    Finding f;
                    f.path = folder + QLatin1Char('/') + cache;
                    f.name = QStringLiteral("%1: %2%3").arg(profile.fileName(), prefix, cache);
                    f.verdict = Verdict::Unused;
                    f.reason = tr("A cache. Claude makes it again.");
                    found.append(f);
                }
            };
            addCaches(path, {});
            // The app's separate browser sessions, such as those for previews.
            const QDir partitions(path + QStringLiteral("/Partitions"));
            for (const QFileInfo &partition : partitions.entryInfoList(Folders, QDir::Name))
                addCaches(partition.filePath(), partition.fileName() + QLatin1Char('/'));
        }
        const QString vm = path + QStringLiteral("/vm_bundles/claudevm.bundle");
        if (parts.contains(vmPart()) && QFileInfo(vm).isDir()) {
            Finding f;
            f.path = vm;
            f.name = tr("%1: Cowork VM").arg(profile.fileName());
            judgeVm(f, path);
            found.append(f);
        }

        const FileLock::State lock = m_lockState(path + QStringLiteral("/running-app.lock"));
        if (lock != FileLock::State::Free) {
            for (Finding &f : found) {
                // A reason to keep it that stays after Claude has quit says more.
                if (f.verdict != Verdict::Kept)
                    f.reason = lock == FileLock::State::Held
                                   ? tr("Claude is running with this profile. Quit it to clean this.")
                                   : tr("Whether Claude is running with this profile cannot be "
                                        "checked.");
                f.verdict = Verdict::Kept;
                if (lock == FileLock::State::Held)
                    f.notice = tr("Claude is running with the profile %1, so everything in it is "
                                  "kept.")
                                   .arg(profile.fileName());
            }
        }
        findings += found;
    }
    return findings;
}
