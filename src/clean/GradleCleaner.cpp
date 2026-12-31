#include "GradleCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

using AppCleaners::Presence;

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("GradleCleaner", text);
}

QString jdksPart()
{
    return QStringLiteral("jdks");
}

QString versionsPart()
{
    return QStringLiteral("versions");
}

constexpr QDir::Filters Folders =
    QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks;

QString jdksFolder(const QString &root)
{
    return root + QStringLiteral("/jdks");
}

QString programsFolder(const QString &root)
{
    return root + QStringLiteral("/wrapper/dists");
}

QString cachesFolder(const QString &root)
{
    return root + QStringLiteral("/caches");
}

QString dateText(const QDateTime &date)
{
    return QLocale().toString(date.date(), QLocale::ShortFormat);
}

bool isRecent(const QDateTime &date)
{
    return date.daysTo(QDateTime::currentDateTime()) <= GradleCleaner::RecentDays;
}

// The later of `date` and the last change of the file or folder, if there is one.
QDateTime laterChange(const QDateTime &date, const QString &path)
{
    const QFileInfo info(path);
    return info.exists() ? std::max(date, info.lastModified()) : date;
}

// The `java` program of a JDK that Gradle unpacked. Most archives have a folder around the JDK, and
// those for macOS have it in a bundle. Empty when there is none.
QString javaProgram(const QString &jdk)
{
    QStringList places{jdk};
    for (const QString &name : QDir(jdk).entryList(Folders, QDir::Name))
        places.append(jdk + QLatin1Char('/') + name);
    for (const QString &place : std::as_const(places)) {
        for (const char *program :
             {"/Contents/Home/bin/java", "/bin/java", "/bin/java.exe"}) {
            const QString path = place + QLatin1String(program);
            if (QFileInfo(path).isFile())
                return path;
        }
    }
    return {};
}

void judgeJdk(Finding &f)
{
    // Gradle writes one of these files, or both, once a JDK is complete.
    const bool complete = QFileInfo::exists(f.path + QStringLiteral("/provisioned.ok"))
                          || QFileInfo::exists(f.path + QStringLiteral("/.ready"));
    const QString program = javaProgram(f.path);
    if (!complete || program.isEmpty()) {
        f.reason = tr("Not recognized as a JDK that Gradle finished installing.");
        return;
    }
    // The system notes the time of each run. A search or a backup can change it, too, so it is
    // never too early.
    const QDateTime used = std::max(laterChange(QFileInfo(program).lastRead(), f.path),
                                    QFileInfo(program).lastModified());
    if (isRecent(used)) {
        f.reason = tr("In use, last on %1.").arg(dateText(used));
        return;
    }
    f.verdict = Verdict::Choice;
    f.with = {f.path + QStringLiteral(".reserved.lock")};
    f.reason = tr("Not used since %1. If a project asks for it, Gradle can download it again.")
                   .arg(dateText(used));
}

} // namespace

GradleCleaner::GradleCleaner(LockReader lockState)
    : m_lockState(std::move(lockState))
{
}

QString GradleCleaner::id() const
{
    return QStringLiteral("gradle");
}

QString GradleCleaner::name() const
{
    return QStringLiteral("Gradle");
}

QString GradleCleaner::description() const
{
    return tr("Finds the archives of JDKs (Java versions) that Gradle downloaded and unpacked. JDKs and "
              "Gradle versions not used for a while are listed for you to choose from. The downloaded "
              "dependencies of your projects are not looked at.");
}

QList<AppCleaner::Part> GradleCleaner::parts() const
{
    return {{jdksPart(), tr("JDKs"),
             tr("Java versions that Gradle downloaded for your projects, and their archives. Gradle "
                "does not delete them, but can download them again.")},
            {versionsPart(), tr("Gradle versions"),
             tr("The Gradle versions that your projects downloaded, and the caches of each version. "
                "Gradle downloads or makes them again.")}};
}

QString GradleCleaner::root(System system) const
{
    // Only on macOS yet: the locks and the dates of the last use have not been checked elsewhere.
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral(".gradle")) : QString();
}

bool GradleCleaner::hasData(const QString &root) const
{
    return QFileInfo(jdksFolder(root)).isDir() || QFileInfo(programsFolder(root)).isDir()
           || QFileInfo(cachesFolder(root)).isDir();
}

FileLock::State GradleCleaner::lockState(const QString &path) const
{
    return AppCleaners::presence(path) == Presence::Gone ? FileLock::State::Free
                                                         : m_lockState(path);
}

QList<Finding> GradleCleaner::jdks(const QString &root) const
{
    QList<Finding> findings;
    const QDir folder(jdksFolder(root));
    for (const QFileInfo &jdk : folder.entryInfoList(Folders, QDir::Name)) {
        Finding f;
        f.path = jdk.filePath();
        f.name = tr("JDK: %1").arg(jdk.fileName());
        judgeJdk(f);
        findings.append(f);
    }
    for (const QFileInfo &archive :
         folder.entryInfoList({QStringLiteral("*.tar.gz"), QStringLiteral("*.zip")},
                              QDir::Files | QDir::NoSymLinks, QDir::Name)) {
        Finding f;
        f.path = archive.filePath();
        f.name = tr("Archive: %1").arg(archive.fileName());
        const QString lock = f.path + QStringLiteral(".lock");
        const QDateTime changed = laterChange(archive.lastModified(), lock);
        // Its name does not say which JDK came from it, so its age has to tell that Gradle is done.
        if (isRecent(changed) || lockState(lock) != FileLock::State::Free) {
            f.reason = tr("Gradle may still be installing a JDK from it. Last changed on %1.")
                           .arg(dateText(changed));
        } else {
            f.verdict = Verdict::Unused;
            f.with = {lock};
            f.reason = tr("Gradle needs it only to install a JDK, and downloaded it on %1.")
                           .arg(dateText(changed));
        }
        findings.append(f);
    }
    return findings;
}

QList<Finding> GradleCleaner::versions(const QString &root) const
{
    // Such as 9.6.0, 8.12, 9.0-rc-1 and 9.1.0-20260101000000+0000.
    static const QString version =
        QStringLiteral("([0-9]+\\.[0-9]+(?:\\.[0-9]+)?(?:-[A-Za-z0-9.+-]+?)?)");
    static const QRegularExpression cacheName(QStringLiteral("\\A%1\\z").arg(version));
    static const QRegularExpression programsName(
        QStringLiteral("\\Agradle-%1-(?:bin|all)\\z").arg(version));

    const auto judge = [&](Finding &f, const QString &number, const QString &again) {
        const QString cache = cachesFolder(root) + QLatin1Char('/') + number;
        // Gradle's own cleanup goes by the date of this file, too.
        const QString lock = cache + QStringLiteral("/fileHashes/fileHashes.lock");
        QDateTime used = QFileInfo(f.path).lastModified();
        for (const QString &path :
             {cache, lock,
              root + QStringLiteral("/daemon/%1/registry.bin.lock").arg(number)})
            used = laterChange(used, path);
        const FileLock::State state = lockState(lock);
        if (state == FileLock::State::Held) {
            f.reason = tr("This version is running.");
        } else if (isRecent(used)) {
            f.reason = tr("In use, last on %1.").arg(dateText(used));
        } else if (state != FileLock::State::Free) {
            f.reason = tr("Whether this version is running cannot be checked.");
        } else {
            f.verdict = Verdict::Choice;
            f.reason = tr("Not used since %1.").arg(dateText(used)) + QLatin1Char(' ') + again;
        }
    };

    QList<Finding> findings;
    for (const QFileInfo &programs : QDir(programsFolder(root)).entryInfoList(Folders, QDir::Name)) {
        Finding f;
        f.path = programs.filePath();
        const QRegularExpressionMatch match = programsName.match(programs.fileName());
        if (match.hasMatch()) {
            f.name = tr("Gradle %1").arg(match.captured(1));
            // One version can be there with and without its source code.
            if (programs.fileName().endsWith(QLatin1String("-all")))
                f.name = tr("Gradle %1 with source code").arg(match.captured(1));
            judge(f, match.captured(1),
                  tr("If a project asks for it, Gradle's wrapper downloads it again."));
        } else {
            f.name = programs.fileName();
            f.reason = tr("Not recognized.");
        }
        findings.append(f);
    }
    // The other folders belong to every version.
    for (const QFileInfo &cache : QDir(cachesFolder(root)).entryInfoList(Folders, QDir::Name)) {
        const QRegularExpressionMatch match = cacheName.match(cache.fileName());
        if (!match.hasMatch())
            continue;
        Finding f;
        f.path = cache.filePath();
        f.name = tr("Caches of Gradle %1").arg(match.captured(1));
        judge(f, match.captured(1), tr("Gradle makes them again when it needs them."));
        findings.append(f);
    }
    return findings;
}

QList<Finding> GradleCleaner::find(const QString &root, const QStringList &parts,
                                   const CancelCheck &canceled) const
{
    QList<Finding> findings;
    if (parts.contains(jdksPart()))
        findings += jdks(root);
    if (parts.contains(versionsPart()) && !(canceled && canceled()))
        findings += versions(root);
    return findings;
}
