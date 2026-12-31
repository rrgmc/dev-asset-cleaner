#include "XcodeCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <QXmlStreamReader>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("XcodeCleaner", text);
}

QString derivedDataPart()
{
    return QStringLiteral("derived-data");
}

QString simulatorsPart()
{
    return QStringLiteral("simulators");
}

QString runtimesPart()
{
    return QStringLiteral("simulator-runtimes");
}

QString deviceSupportPart()
{
    return QStringLiteral("device-support");
}

QString archivesPart()
{
    return QStringLiteral("archives");
}

constexpr QDir::Filters Folders =
    QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks;

// Starts of a Finding::toolId; the rest is the id that simctl gives.
const QLatin1String DeviceTool("device:");
const QLatin1String RuntimeTool("runtime:");

QString simulatorsFolder(const QString &root)
{
    return root + QStringLiteral("/CoreSimulator/Devices");
}

QString derivedDataFolder(const QString &root)
{
    return root + QStringLiteral("/Xcode/DerivedData");
}

QString archivesFolder(const QString &root)
{
    return root + QStringLiteral("/Xcode/Archives");
}

// One folder for each kind of system, such as "iOS DeviceSupport".
const QLatin1String DeviceSupportSuffix(" DeviceSupport");

QFileInfoList deviceSupportFolders(const QString &root)
{
    return QDir(root + QStringLiteral("/Xcode"))
        .entryInfoList({QLatin1Char('*') + DeviceSupportSuffix}, Folders, QDir::Name);
}

QString dateText(const QDateTime &date)
{
    return QLocale().toString(date.toLocalTime().date(), QLocale::ShortFormat);
}

// The path as shown to the user, with ~ for the home folder.
QString shownPath(const QString &path)
{
    const QString home = QDir::homePath() + QLatin1Char('/');
    return QDir::toNativeSeparators(
        path.startsWith(home) ? QStringLiteral("~/") + path.mid(home.size()) : path);
}

// Reads the texts of a property list's <dict>, with `prefix` before each key, and those of the
// dicts directly in it.
void readDict(QXmlStreamReader &xml, const QString &prefix, QHash<QString, QString> &values)
{
    QString key;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("key"))
            key = prefix + xml.readElementText();
        else if (xml.name() == QLatin1String("string") || xml.name() == QLatin1String("date"))
            values.insert(key, xml.readElementText());
        else if (xml.name() == QLatin1String("dict") && prefix.isEmpty())
            readDict(xml, key + QLatin1Char('/'), values);
        else
            xml.skipCurrentElement();
    }
}

// The texts in an XML property list by key: those at the top level, and as "<key>/<inner key>" those
// one level below. Empty for any other file, such as a binary property list.
QHash<QString, QString> readPlist(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QXmlStreamReader xml(&file);
    QHash<QString, QString> values;
    if (!xml.readNextStartElement() || xml.name() != QLatin1String("plist")
        || !xml.readNextStartElement() || xml.name() != QLatin1String("dict"))
        return {};
    readDict(xml, {}, values);
    return xml.hasError() ? QHash<QString, QString>{} : values;
}

// Sorts one project's folder by what its info.plist says.
void judgeProject(Finding &f, const QFileInfo &folder)
{
    const QHash<QString, QString> info = readPlist(folder.filePath() + QStringLiteral("/info.plist"));
    const QString project = info.value(QStringLiteral("WorkspacePath"));
    if (project.isEmpty()) {
        f.verdict = Verdict::Choice;
        f.reason = tr("Does not say which project it is for. Last changed on %1.")
                       .arg(dateText(folder.lastModified()));
        return;
    }
    const QString shown = shownPath(project);
    switch (AppCleaners::presence(project)) {
    case AppCleaners::Presence::Gone:
        f.verdict = Verdict::Unused;
        f.reason = tr("The project no longer exists: %1").arg(shown);
        return;
    case AppCleaners::Presence::Unknown:
        f.verdict = Verdict::Kept;
        f.reason = tr("The project cannot be checked, or its disk is not connected: %1").arg(shown);
        return;
    case AppCleaners::Presence::There:
        break;
    }
    const QDateTime used =
        QDateTime::fromString(info.value(QStringLiteral("LastAccessedDate")), Qt::ISODate);
    if (!used.isValid()) {
        f.verdict = Verdict::Kept;
        f.reason = tr("The project exists: %1").arg(shown);
        return;
    }
    const bool recent = used.daysTo(QDateTime::currentDateTime()) <= XcodeCleaner::RecentDays;
    f.verdict = recent ? Verdict::Kept : Verdict::Choice;
    f.reason = (recent ? tr("In use, last on %1: %2") : tr("Not used since %1: %2"))
                   .arg(dateText(used), shown);
}

// The date with this key in a property list, or else when the folder last changed.
QDateTime dateIn(const QHash<QString, QString> &info, const QString &key, const QFileInfo &folder)
{
    const QDateTime date = QDateTime::fromString(info.value(key), Qt::ISODate);
    return date.isValid() ? date : folder.lastModified();
}

// "iOS 27.0" for com.apple.CoreSimulator.SimRuntime.iOS-27-0.
QString runtimeName(const QString &identifier)
{
    QString name = identifier.section(QLatin1Char('.'), -1);
    const qsizetype dash = name.indexOf(QLatin1Char('-'));
    if (dash < 0)
        return name;
    return name.left(dash) + QLatin1Char(' ')
           + name.mid(dash + 1).replace(QLatin1Char('-'), QLatin1Char('.'));
}

QDateTime usedAt(const QJsonObject &object)
{
    return QDateTime::fromString(object.value(QLatin1String("lastUsedAt")).toString(), Qt::ISODate);
}

bool isRecent(const QDateTime &used)
{
    return used.isValid()
           && used.daysTo(QDateTime::currentDateTime()) <= XcodeCleaner::RecentDays;
}

void judgeSimulator(Finding &f, const QJsonObject &device)
{
    const QString state = device.value(QLatin1String("state")).toString();
    const QJsonValue available = device.value(QLatin1String("isAvailable"));
    const QDateTime used = usedAt(device);
    if (state != QLatin1String("Shutdown")) {
        f.reason = state.isEmpty() ? tr("Not recognized.")
                                   : tr("Running, or about to: its state is %1.").arg(state);
    } else if (isRecent(used)) {
        f.reason = tr("In use, last on %1.").arg(dateText(used));
    } else if (!available.isBool()) {
        f.reason = tr("Not recognized.");
    } else {
        f.verdict = Verdict::Choice;
        const QString when = used.isValid() ? tr("Not used since %1.").arg(dateText(used))
                                            : tr("Never used.");
        f.reason = available.toBool()
                       ? when
                       : tr("%1 Cannot start, because its runtime is missing.").arg(when);
    }
}

} // namespace

XcodeCleaner::XcodeCleaner(SimctlRunner simctl)
    : m_simctl(std::move(simctl))
{
}

QString XcodeCleaner::id() const
{
    return QStringLiteral("xcode");
}

QString XcodeCleaner::name() const
{
    return QStringLiteral("Xcode");
}

QString XcodeCleaner::description() const
{
    return tr("Finds the build data of projects that no longer exist. Data of projects, simulators "
              "and simulator runtimes not used for a while are listed for you to choose from, and so "
              "are device support files and archives.");
}

QList<AppCleaner::Part> XcodeCleaner::parts() const
{
    return {{derivedDataPart(), tr("Derived data"),
             tr("Build outputs and indexes. Xcode makes them again when you build the project.")},
            {simulatorsPart(), tr("Simulators"),
             tr("Simulated devices with the apps and data in them. Deleting one is for good.")},
            {runtimesPart(), tr("Simulator runtimes"),
             tr("The systems that simulators run. Deleting one is for good, but Xcode can download "
                "it again.")},
            {deviceSupportPart(), tr("Device support"),
             tr("Debug symbols that Xcode copied from your devices, for each system version.")},
            {archivesPart(), tr("Archives"),
             tr("Apps as you sent them to the App Store or to testers. Their crash reports cannot be "
                "read without them.")}};
}

QString XcodeCleaner::root(System system) const
{
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral("Library/Developer"))
                                   : QString();
}

bool XcodeCleaner::hasData(const QString &root) const
{
    return QFileInfo(derivedDataFolder(root)).isDir() || QFileInfo(simulatorsFolder(root)).isDir()
           || QFileInfo(archivesFolder(root)).isDir() || !deviceSupportFolders(root).isEmpty();
}

QList<Finding> XcodeCleaner::find(const QString &root, const QStringList &parts,
                                  const CancelCheck &canceled) const
{
    QList<Finding> findings;
    if (parts.contains(derivedDataPart()))
        findings += findDerivedData(root, canceled);
    if (parts.contains(deviceSupportPart()))
        findings += findDeviceSupport(root);
    if (parts.contains(archivesPart()))
        findings += findArchives(root);
    const bool devices = parts.contains(simulatorsPart());
    const bool runtimes = parts.contains(runtimesPart());
    if ((devices || runtimes) && !(canceled && canceled()))
        findings += findSimulators(root, devices, runtimes);
    return findings;
}

QList<Finding> XcodeCleaner::findDeviceSupport(const QString &root) const
{
    QList<Finding> findings;
    for (const QFileInfo &system : deviceSupportFolders(root)) {
        const QString systemName = system.fileName().chopped(DeviceSupportSuffix.size());
        for (const QFileInfo &folder :
             QDir(system.filePath()).entryInfoList(Folders, QDir::Name)) {
            const QHash<QString, QString> info =
                readPlist(folder.filePath() + QStringLiteral("/Info.plist"));
            const QDateTime copied = dateIn(info, QStringLiteral("DateCollected"), folder);
            Finding f;
            f.path = folder.filePath();
            f.name = tr("%1 device support: %2").arg(systemName, folder.fileName());
            // Xcode's lock files stay after the copy, so they do not tell whether it still runs.
            const bool finished =
                QFileInfo::exists(folder.filePath() + QStringLiteral("/.finalized"));
            if (finished) {
                f.verdict = Verdict::Choice;
                f.reason = tr("Copied on %1. Xcode copies it again when you connect a device with "
                              "this system version.")
                               .arg(dateText(copied));
            } else if (isRecent(folder.lastModified())) {
                f.reason = tr("Xcode may still be copying it. Last changed on %1.")
                               .arg(dateText(folder.lastModified()));
            } else {
                f.verdict = Verdict::Choice;
                f.reason = tr("Xcode did not finish copying it. Last changed on %1.")
                               .arg(dateText(folder.lastModified()));
            }
            findings.append(f);
        }
    }
    return findings;
}

QList<Finding> XcodeCleaner::findArchives(const QString &root) const
{
    QList<Finding> findings;
    // One folder for each day.
    for (const QFileInfo &day : QDir(archivesFolder(root)).entryInfoList(Folders, QDir::Name)) {
        for (const QFileInfo &folder : QDir(day.filePath())
                                           .entryInfoList({QStringLiteral("*.xcarchive")}, Folders,
                                                          QDir::Name)) {
            const QHash<QString, QString> info =
                readPlist(folder.filePath() + QStringLiteral("/Info.plist"));
            QString name = info.value(QStringLiteral("Name"));
            if (name.isEmpty())
                name = folder.completeBaseName();
            const QString version = info.value(
                QStringLiteral("ApplicationProperties/CFBundleShortVersionString"));
            Finding f;
            f.path = folder.filePath();
            f.name = version.isEmpty() ? tr("Archive: %1").arg(name)
                                       : tr("Archive: %1 %2").arg(name, version);
            f.verdict = Verdict::Choice;
            f.reason = tr("Made on %1. Crash reports of this version cannot be read without it, and "
                          "it cannot be made again exactly.")
                           .arg(dateText(dateIn(info, QStringLiteral("CreationDate"), folder)));
            findings.append(f);
        }
    }
    return findings;
}

QList<Finding> XcodeCleaner::findSimulators(const QString &root, bool devices, bool runtimes) const
{
    QList<Finding> findings;
    const QString folder = simulatorsFolder(root);
    if (!QFileInfo(folder).isDir())
        return findings;

    const auto ask = [this](const QStringList &arguments) {
        const Simctl::Result answer = m_simctl(arguments);
        return answer.ok ? QJsonDocument::fromJson(answer.output) : QJsonDocument();
    };
    const QJsonDocument list =
        ask({QStringLiteral("list"), QStringLiteral("devices"), QStringLiteral("-j")});
    const QJsonValue byRuntime = list.object().value(QLatin1String("devices"));
    if (!byRuntime.isObject()) {
        Finding f;
        f.path = folder;
        f.name = tr("Simulators");
        f.reason = tr("Xcode's simulator tool did not list them.");
        findings.append(f);
        return findings;
    }

    // The runtimes that simulators in use need, and how many simulators each has.
    QSet<QString> neededRuntimes;
    QHash<QString, int> simulators;
    const QJsonObject all = byRuntime.toObject();
    for (auto it = all.begin(); it != all.end(); ++it) {
        for (const QJsonValue &value : it.value().toArray()) {
            const QJsonObject device = value.toObject();
            const QString id = device.value(QLatin1String("udid")).toString();
            Finding f;
            f.path = folder + QLatin1Char('/') + id;
            f.name = tr("Simulator: %1, %2")
                         .arg(device.value(QLatin1String("name")).toString(), runtimeName(it.key()));
            f.toolId = DeviceTool + id;
            judgeSimulator(f, device);
            ++simulators[it.key()];
            if (f.verdict == Verdict::Kept)
                neededRuntimes.insert(it.key());
            // simctl may list the devices of another folder than this one.
            if (devices && !QUuid(id).isNull() && QFileInfo(f.path).isDir())
                findings.append(f);
        }
    }
    if (!runtimes)
        return findings;

    const QJsonObject images =
        ask({QStringLiteral("runtime"), QStringLiteral("list"), QStringLiteral("-j")}).object();
    for (auto it = images.begin(); it != images.end(); ++it) {
        const QJsonObject image = it.value().toObject();
        const QString identifier = image.value(QLatin1String("runtimeIdentifier")).toString();
        const QString path = image.value(QLatin1String("path")).toString();
        if (QUuid(it.key()).isNull() || identifier.isEmpty() || path.isEmpty())
            continue;
        Finding f;
        f.path = path;
        f.bytes = static_cast<qint64>(image.value(QLatin1String("sizeBytes")).toDouble());
        f.name = tr("Runtime: %1 (%2)")
                     .arg(runtimeName(identifier), image.value(QLatin1String("build")).toString());
        f.toolId = RuntimeTool + it.key();
        const QString state = image.value(QLatin1String("state")).toString();
        const QDateTime used = usedAt(image);
        if (state != QLatin1String("Ready")) {
            f.reason = tr("Not ready: its state is %1.").arg(state);
        } else if (!image.value(QLatin1String("deletable")).toBool()) {
            f.reason = tr("Xcode's simulator tool cannot delete it.");
        } else if (neededRuntimes.contains(identifier)) {
            f.reason = tr("A simulator in use needs it.");
        } else if (isRecent(used)) {
            f.reason = tr("In use, last on %1.").arg(dateText(used));
        } else {
            f.verdict = Verdict::Choice;
            f.reason = used.isValid() ? tr("Not used since %1.").arg(dateText(used))
                                      : tr("Never used.");
            if (const int count = simulators.value(identifier); count > 0)
                f.reason += QLatin1Char(' ')
                            + tr("Simulators that cannot start without it: %1.").arg(count);
        }
        findings.append(f);
    }
    return findings;
}

bool XcodeCleaner::removeByTool(const QString &toolId, QString *error) const
{
    const bool device = toolId.startsWith(DeviceTool);
    const QString id = toolId.section(QLatin1Char(':'), 1);
    // simctl also takes words such as "all".
    if ((!device && !toolId.startsWith(RuntimeTool)) || QUuid(id).isNull()) {
        if (error)
            *error = tr("Not recognized.");
        return false;
    }
    const QString remove = QStringLiteral("delete");
    const Simctl::Result answer =
        m_simctl(device ? QStringList{remove, id}
                        : QStringList{QStringLiteral("runtime"), remove, id});
    if (!answer.ok && error)
        *error = answer.error.isEmpty() ? tr("Xcode's simulator tool failed.") : answer.error;
    return answer.ok;
}

QList<Finding> XcodeCleaner::findDerivedData(const QString &root, const CancelCheck &canceled) const
{
    QList<Finding> findings;
    static const QRegularExpression projectName(QStringLiteral("^(.+)-[a-z]{28}$"));
    // Caches for every project, which Xcode makes again.
    static const QStringList shared{
        QStringLiteral("ModuleCache"),          QStringLiteral("ModuleCache.noindex"),
        QStringLiteral("CompilationCache.noindex"), QStringLiteral("SDKStatCaches.noindex"),
        QStringLiteral("SymbolCache.noindex"),  QStringLiteral("SDKExplicitPrecompiledModules"),
    };
    const QFileInfoList folders = QDir(derivedDataFolder(root))
                                      .entryInfoList(Folders, QDir::Name);
    for (const QFileInfo &folder : folders) {
        if (canceled && canceled())
            break;
        Finding f;
        f.path = folder.filePath();
        f.name = folder.fileName();
        if (const auto match = projectName.match(f.name); match.hasMatch()) {
            f.name = match.captured(1);
            judgeProject(f, folder);
        } else if (shared.contains(f.name)) {
            f.verdict = Verdict::Choice;
            f.reason = tr("A cache for all projects. Xcode makes it again, so the next builds "
                          "take longer.");
        } else {
            f.verdict = Verdict::Kept;
            f.reason = tr("Not recognized.");
        }
        findings.append(f);
    }
    return findings;
}
