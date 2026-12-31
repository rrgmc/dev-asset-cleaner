#include "NvmCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QVersionNumber>

#include <algorithm>
#include <optional>

using AppCleaners::Presence;

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("NvmCleaner", text);
}

QString versionsPart()
{
    return QStringLiteral("versions");
}

QString downloadsPart()
{
    return QStringLiteral("downloads");
}

constexpr QDir::Filters Folders =
    QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks;

QString versionsFolder(const QString &root)
{
    return root + QStringLiteral("/versions/node");
}

QString dateText(const QDateTime &date)
{
    return QLocale().toString(date.date(), QLocale::ShortFormat);
}

bool isRecent(const QDateTime &date)
{
    return date.daysTo(QDateTime::currentDateTime()) <= NvmCleaner::RecentDays;
}

// Whether a folder's name is a version, such as v22.14.0.
bool isVersion(const QString &name)
{
    static const QRegularExpression pattern(QStringLiteral("\\Av[0-9]+\\.[0-9]+\\.[0-9]+\\z"));
    return pattern.match(name).hasMatch();
}

// The names of the installed versions, oldest first.
QStringList installedVersions(const QString &root)
{
    QStringList versions = QDir(versionsFolder(root)).entryList(Folders);
    versions.removeIf([](const QString &name) { return !isVersion(name); });
    std::sort(versions.begin(), versions.end(), [](const QString &a, const QString &b) {
        return QVersionNumber::fromString(a.sliced(1)) < QVersionNumber::fromString(b.sliced(1));
    });
    return versions;
}

// The text of an alias, a file with one line. Empty when it cannot be read.
QString readAlias(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(1024)).trimmed()
                                          : QString();
}

// The installed version that a new shell uses, or an empty string when there is none. Nothing when
// it cannot be worked out. Follows the aliases as nvm does.
std::optional<QString> defaultVersion(const QString &root, const QStringList &installed)
{
    static const QRegularExpression aliasName(
        QStringLiteral("\\A[A-Za-z0-9*][A-Za-z0-9._*-]*(/[A-Za-z0-9*][A-Za-z0-9._*-]*)*\\z"));
    static const QRegularExpression partOfVersion(
        QStringLiteral("\\Av?([0-9]+(\\.[0-9]+){0,2})\\z"));
    constexpr int MaxSteps = 10;  // aliases can name each other in a circle

    QString name = QStringLiteral("default");
    for (int step = 0; step < MaxSteps; ++step) {
        if (!aliasName.match(name).hasMatch())
            return std::nullopt;
        const QString file = root + QStringLiteral("/alias/") + name;
        const Presence presence = AppCleaners::presence(file);
        if (presence == Presence::Unknown)
            return std::nullopt;
        if (presence == Presence::There && !QFileInfo(file).isDir()) {
            name = readAlias(file);
            continue;
        }
        // Not an alias, so it is a version, or one of nvm's words.
        if (step == 0 || name == QLatin1String("system"))
            return QString();
        if (name == QLatin1String("node") || name == QLatin1String("stable"))
            return installed.isEmpty() ? QString() : installed.last();
        const QRegularExpressionMatch match = partOfVersion.match(name);
        if (!match.hasMatch())
            return std::nullopt;
        const QString version = QLatin1Char('v') + match.captured(1);
        for (auto it = installed.crbegin(); it != installed.crend(); ++it) {
            if (*it == version || it->startsWith(version + QLatin1Char('.')))
                return *it;
        }
        return QString();
    }
    return std::nullopt;
}

// The user's own aliases that name exactly this version. Those in alias/lts are nvm's list of
// releases, also of versions that are not installed.
QStringList aliasesOf(const QString &root, const QString &version)
{
    QStringList files;
    for (const QFileInfo &file : QDir(root + QStringLiteral("/alias"))
                                     .entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Name)) {
        if (readAlias(file.filePath()) == version)
            files.append(file.filePath());
    }
    return files;
}

// The programs and packages that `npm install -g` added to a version.
QStringList globalPackages(const QString &version)
{
    const QString folder = version + QStringLiteral("/lib/node_modules");
    constexpr QDir::Filters Packages = QDir::Dirs | QDir::NoDotAndDotDot;
    QStringList packages;
    for (const QString &name : QDir(folder).entryList(Packages, QDir::Name)) {
        if (name.startsWith(QLatin1Char('@'))) {
            // A scope, with packages in it.
            for (const QString &inner :
                 QDir(folder + QLatin1Char('/') + name).entryList(Packages, QDir::Name))
                packages.append(name + QLatin1Char('/') + inner);
        } else if (name != QLatin1String("npm") && name != QLatin1String("corepack")) {
            packages.append(name);  // Node.js brings the other two
        }
    }
    return packages;
}

QList<Finding> versions(const QString &root, const QStringList &installed)
{
    const std::optional<QString> usual = defaultVersion(root, installed);
    // With NVM_SYMLINK_CURRENT, nvm links to the version that was chosen last.
    const QString current =
        QFileInfo(QFileInfo(root + QStringLiteral("/current")).symLinkTarget()).fileName();
    QList<Finding> findings;
    for (const QString &version : installed) {
        Finding f;
        f.path = versionsFolder(root) + QLatin1Char('/') + version;
        f.name = tr("Node.js %1").arg(version.sliced(1));
        const QFileInfo program(f.path + QStringLiteral("/bin/node"));
        // The system notes the time of each run. A search or a backup can change it, too, so it is
        // never too early. The folder's own date is when nvm installed the version.
        QDateTime used = QFileInfo(f.path).lastModified();
        if (program.exists())
            used = std::max(used, program.lastRead());
        if (!usual) {
            f.reason = tr("nvm's default version was not recognized, so whether this is it cannot be "
                          "checked.");
        } else if (*usual == version) {
            f.reason = tr("The default version.");
        } else if (current == version) {
            f.reason = tr("The version that nvm's link \"current\" leads to.");
        } else if (isRecent(used)) {
            f.reason = tr("In use, last on %1.").arg(dateText(used));
        } else {
            f.verdict = Verdict::Choice;
            f.with = aliasesOf(root, version);
            f.reason = tr("Not used since %1. A project can ask for it in its .nvmrc file.")
                           .arg(dateText(used));
            if (const QStringList packages = globalPackages(f.path); !packages.isEmpty())
                f.reason += QLatin1Char(' ')
                            + tr("Its global packages go, too: %1.")
                                  .arg(packages.join(QStringLiteral(", ")));
        }
        findings.append(f);
    }
    return findings;
}

QList<Finding> downloads(const QString &root, const QStringList &installed)
{
    static const QRegularExpression downloadName(
        QStringLiteral("\\Anode-(v[0-9]+\\.[0-9]+\\.[0-9]+)(-.+)?\\z"));
    QList<Finding> findings;
    // Programs, and source code for the systems that nvm has no programs for.
    for (const char *kind : {"bin", "src"}) {
        const QDir folder(root + QStringLiteral("/.cache/") + QLatin1String(kind));
        for (const QFileInfo &download : folder.entryInfoList(Folders, QDir::Name)) {
            Finding f;
            f.path = download.filePath();
            f.name = tr("Download: %1").arg(download.fileName());
            const QRegularExpressionMatch match = downloadName.match(download.fileName());
            const QDateTime changed = download.lastModified();
            if (!match.hasMatch()) {
                f.reason = tr("Not recognized.");
            } else if (installed.contains(match.captured(1))) {
                f.verdict = Verdict::Unused;
                f.reason = tr("This version is installed already.");
            } else if (isRecent(changed)) {
                f.reason = tr("nvm may still be installing it. Last changed on %1.")
                               .arg(dateText(changed));
            } else {
                f.verdict = Verdict::Unused;
                f.reason = tr("This version is not installed. Last changed on %1.")
                               .arg(dateText(changed));
            }
            findings.append(f);
        }
    }
    return findings;
}

} // namespace

QString NvmCleaner::id() const
{
    return QStringLiteral("nvm");
}

QString NvmCleaner::name() const
{
    return QStringLiteral("Node.js versions");
}

QString NvmCleaner::description() const
{
    return tr("Finds what nvm downloaded for Node.js versions that are installed already. Versions not "
              "used for a while are listed for you to choose from. The default one is kept.");
}

QList<AppCleaner::Part> NvmCleaner::parts() const
{
    return {{versionsPart(), tr("Versions"),
             tr("Node.js versions that nvm installed, with the global packages of each. nvm can "
                "install a version again, but not its packages.")},
            {downloadsPart(), tr("Downloads"),
             tr("The archives that nvm installed the versions from.")}};
}

QString NvmCleaner::root(System system) const
{
    // Only on macOS yet: how the dates of the last use behave has not been checked elsewhere.
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral(".nvm")) : QString();
}

bool NvmCleaner::hasData(const QString &root) const
{
    return QFileInfo(versionsFolder(root)).isDir();
}

QList<Finding> NvmCleaner::find(const QString &root, const QStringList &parts,
                                const CancelCheck &canceled) const
{
    const QStringList installed = installedVersions(root);
    QList<Finding> findings;
    if (parts.contains(versionsPart()))
        findings += versions(root, installed);
    if (parts.contains(downloadsPart()) && !(canceled && canceled()))
        findings += downloads(root, installed);
    return findings;
}
