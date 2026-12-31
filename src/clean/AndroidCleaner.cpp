#include "AndroidCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QStringDecoder>

#include <algorithm>
#include <optional>

using AppCleaners::Presence;

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("AndroidCleaner", text);
}

QString snapshotsPart()
{
    return QStringLiteral("snapshots");
}

QString devicesPart()
{
    return QStringLiteral("devices");
}

QString dateText(const QDateTime &date)
{
    return QLocale().toString(date.date(), QLocale::ShortFormat);
}

QFileInfoList deviceFolders(const QString &root)
{
    return QDir(root).entryInfoList({QStringLiteral("*.avd")}, QDir::Dirs | QDir::NoSymLinks,
                                    QDir::Name);
}

QFileInfoList deviceFiles(const QString &root)
{
    // With links: a device that one describes is in use, too.
    return QDir(root).entryInfoList({QStringLiteral("*.ini")}, QDir::Files, QDir::Name);
}

// The values of an .ini file with lines <key>=<value>. Nothing when it cannot be read as UTF-8,
// the only encoding that the tools write today.
std::optional<QHash<QString, QString>> readIni(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    QStringDecoder decode(QStringDecoder::Utf8);
    const QString text = decode(file.read(256 * 1024));
    if (decode.hasError())
        return std::nullopt;
    QHash<QString, QString> values;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const qsizetype equals = line.indexOf(QLatin1Char('='));
        if (equals > 0)
            values.insert(line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
    }
    const QString encoding = values.value(QStringLiteral("avd.ini.encoding"));
    if (!encoding.isEmpty() && encoding.compare(QLatin1String("UTF-8"), Qt::CaseInsensitive) != 0)
        return std::nullopt;
    return values;
}

// The .ini files of a folder of devices.
struct Registry
{
    QHash<QString, QStringList> byFolder;  // the files that point to a folder, by its real path
    QList<Finding> findings;               // files without a folder
    bool complete = true;                  // whether every file was understood
};

Registry readRegistry(const QString &root)
{
    Registry registry;
    for (const QFileInfo &file : deviceFiles(root)) {
        Finding f;
        f.path = file.filePath();
        f.name = file.fileName();
        const auto values = readIni(f.path);
        const QString path = values ? values->value(QStringLiteral("path")) : QString();
        if (path.isEmpty()) {
            registry.complete = false;
            f.reason = tr("Not recognized.");
            registry.findings.append(f);
            continue;
        }
        // The emulator looks in both places. The second is relative to the folder above.
        QStringList places{path};
        if (const QString relative = values->value(QStringLiteral("path.rel")); !relative.isEmpty())
            places.append(QFileInfo(root).path() + QLatin1Char('/') + relative);
        bool found = false;
        bool unknown = false;
        for (const QString &place : std::as_const(places)) {
            const Presence presence = AppCleaners::presence(place);
            unknown |= presence == Presence::Unknown;
            if (presence == Presence::There) {
                found = true;
                // Both places are usually the same.
                QStringList &files = registry.byFolder[QFileInfo(place).canonicalFilePath()];
                if (!files.contains(f.path))
                    files.append(f.path);
            }
        }
        if (found)
            continue;
        const QString shown = QDir::toNativeSeparators(path);
        if (unknown) {
            f.reason =
                tr("The device cannot be checked, or its disk is not connected: %1").arg(shown);
        } else {
            f.verdict = Verdict::Unused;
            f.name = tr("Leftover: %1").arg(file.fileName());
            f.reason = tr("The device no longer exists: %1").arg(shown);
        }
        registry.findings.append(f);
    }
    return registry;
}

QString deviceName(const QFileInfo &folder)
{
    const auto config = readIni(folder.filePath() + QStringLiteral("/config.ini"));
    const QString name =
        config ? config->value(QStringLiteral("avd.ini.displayname")) : QString();
    return name.isEmpty() ? folder.completeBaseName() : name;
}

// When the emulator last wrote to the device's settings, at each start, or to its storage. Not
// valid when it never ran.
QDateTime lastUsed(const QString &device)
{
    QDateTime last;
    for (const char *name : {"hardware-qemu.ini", "userdata-qemu.img", "userdata-qemu.img.qcow2"}) {
        const QFileInfo file(device + QLatin1Char('/') + QLatin1String(name));
        if (file.exists() && (!last.isValid() || file.lastModified() > last))
            last = file.lastModified();
    }
    return last;
}

bool isRecent(const QDateTime &date)
{
    return date.daysTo(QDateTime::currentDateTime()) <= AndroidCleaner::RecentDays;
}

void judgeDevice(Finding &f, const QFileInfo &folder, const Registry &registry)
{
    const QStringList files = registry.byFolder.value(folder.canonicalFilePath());
    const QFileInfo config(f.path + QStringLiteral("/config.ini"));
    const QDateTime used = lastUsed(f.path);
    const QDateTime changed =
        used.isValid() ? used : (config.exists() ? config : folder).lastModified();
    const QString date = dateText(changed);
    const bool recent = isRecent(changed);
    if (files.isEmpty()) {
        f.name = tr("Leftover: %1").arg(folder.fileName());
        if (!registry.complete) {
            f.reason = tr("Whether a device uses this folder cannot be checked.");
            return;
        }
        // One that is new may belong to a device that is just being made or moved.
        f.verdict = recent || !config.exists() ? Verdict::Choice : Verdict::Unused;
        f.reason = tr("No device uses this folder. Last changed on %1.").arg(date);
        return;
    }
    f.with = files;
    if (recent) {
        f.reason = used.isValid() ? tr("In use, last on %1.").arg(date)
                                  : tr("Made on %1, and never started.").arg(date);
    } else {
        f.verdict = Verdict::Choice;
        f.reason = used.isValid()
                       ? tr("Not used since %1. Its apps, data and snapshots go with it.").arg(date)
                       : tr("Made on %1, and never started.").arg(date);
    }
}

QList<Finding> snapshotsOf(const QFileInfo &folder, const QString &device)
{
    QList<Finding> findings;
    const QDir snapshots(folder.filePath() + QStringLiteral("/snapshots"));
    if (QFileInfo(snapshots.path()).isSymbolicLink())
        return findings;
    for (const QFileInfo &snapshot :
         snapshots.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name)) {
        // The emulator also makes a folder with only a description, for a state it did not save.
        const QStringList files =
            QDir(snapshot.filePath()).entryList(QDir::Files | QDir::Hidden | QDir::System);
        if (files.isEmpty() || files == QStringList{QStringLiteral("snapshot.pb")})
            continue;
        const QFileInfo memory(snapshot.filePath() + QStringLiteral("/ram.bin"));
        const QString date = dateText((memory.exists() ? memory : snapshot).lastModified());
        Finding f;
        f.path = snapshot.filePath();
        f.verdict = Verdict::Choice;
        if (snapshot.fileName() == QLatin1String("default_boot")) {
            f.name = tr("Quick boot: %1").arg(device);
            f.reason = tr("Saved on %1. Without it the next start is slower. Installed apps and "
                          "saved data stay.")
                           .arg(date);
        } else {
            f.name = tr("Snapshot: %1, %2").arg(device, snapshot.fileName());
            f.reason = tr("You saved it on %1. The device can no longer go back to it.").arg(date);
        }
        findings.append(f);
    }
    return findings;
}

} // namespace

AndroidCleaner::AndroidCleaner(LockReader lockState)
    : m_lockState(std::move(lockState))
{
}

QString AndroidCleaner::id() const
{
    return QStringLiteral("android-emulators");
}

QString AndroidCleaner::name() const
{
    return QStringLiteral("Android emulators");
}

QString AndroidCleaner::description() const
{
    return tr("Finds what is left of deleted virtual devices. Snapshots, and devices not used for a "
              "while, are listed for you to choose from. Close an emulator before you clean: a "
              "running device is kept.");
}

QList<AppCleaner::Part> AndroidCleaner::parts() const
{
    return {{snapshotsPart(), tr("Snapshots"),
             tr("Saved states of virtual devices. The emulator saves one when it closes, to start "
                "faster. Open apps, and changes that were not saved yet, go with it.")},
            {devicesPart(), tr("Virtual devices"),
             tr("Devices not used for a while, with the apps and data in them, and leftovers of "
                "deleted devices.")}};
}

QString AndroidCleaner::root(System system) const
{
    // Only on macOS yet: how to tell that a device runs has not been checked elsewhere.
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral(".android/avd"))
                                   : QString();
}

bool AndroidCleaner::hasData(const QString &root) const
{
    return !deviceFolders(root).isEmpty() || !deviceFiles(root).isEmpty();
}

FileLock::State AndroidCleaner::runningState(const QString &device) const
{
    const QString lock = device + QStringLiteral("/multiinstance.lock");
    if (AppCleaners::presence(lock) != Presence::Gone)
        return m_lockState(lock);
    // The first start makes both files.
    return AppCleaners::presence(device + QStringLiteral("/hardware-qemu.ini")) == Presence::Gone
               ? FileLock::State::Free
               : FileLock::State::Unknown;
}

QList<Finding> AndroidCleaner::find(const QString &root, const QStringList &parts,
                                    const CancelCheck &canceled) const
{
    const bool devices = parts.contains(devicesPart());
    const bool snapshots = parts.contains(snapshotsPart());
    QList<Finding> findings;
    if (!devices && !snapshots)
        return findings;
    const Registry registry = readRegistry(root);
    if (devices)
        findings += registry.findings;
    for (const QFileInfo &folder : deviceFolders(root)) {
        if (canceled && canceled())
            break;
        const QString name = deviceName(folder);
        const FileLock::State running = runningState(folder.filePath());
        const auto keepIfRunning = [running](Finding &f) {
            if (running == FileLock::State::Free)
                return;
            f.verdict = Verdict::Kept;
            f.reason = running == FileLock::State::Held
                           ? tr("The device is running. Close its emulator to clean this.")
                           : tr("Whether the device is running cannot be checked.");
        };
        bool stays = true;
        if (devices) {
            Finding f;
            f.path = folder.filePath();
            f.name = tr("Device: %1").arg(name);
            judgeDevice(f, folder, registry);
            keepIfRunning(f);
            stays = f.verdict == Verdict::Kept;
            findings.append(f);
        }
        if (snapshots && stays) {
            for (Finding &f : snapshotsOf(folder, name)) {
                keepIfRunning(f);
                findings.append(f);
            }
        }
    }
    return findings;
}
