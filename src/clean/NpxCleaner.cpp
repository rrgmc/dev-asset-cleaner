#include "NpxCleaner.h"

#include "Tool.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("NpxCleaner", text);
}

QString packagesPart()
{
    return QStringLiteral("packages");
}

QString npxFolder(const QString &root)
{
    return root + QStringLiteral("/_npx");
}

// npm's list of what its download cache holds.
QString indexFolder(const QString &root)
{
    return root + QStringLiteral("/_cacache/index-v5");
}

QString dateText(const QDateTime &date)
{
    return QLocale().toString(date.date(), QLocale::ShortFormat);
}

bool isRecent(const QDateTime &date)
{
    return date.daysTo(QDateTime::currentDateTime()) <= NpxCleaner::RecentDays;
}

QJsonObject readObject(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object()
                                          : QJsonObject();
}

// The entry of npm's download cache for what the registry said about a package. Empty when the
// package's address is not one of a registry. `resolved` is where the package came from, such as
// https://registry.npmjs.org/@scope/name/-/name-1.2.3.tgz.
QString indexEntry(const QString &root, const QString &package, const QString &resolved)
{
    const qsizetype end = resolved.indexOf(QLatin1String("/-/"));
    if (end < 0 || !resolved.left(end).endsWith(QLatin1Char('/') + package))
        return {};
    const QString address = resolved.left(end - package.size())
                            + QString(package).replace(QLatin1Char('/'), QLatin1String("%2f"));
    const QByteArray key = "make-fetch-happen:request-cache:" + address.toUtf8();
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex());
    return QStringLiteral("%1/%2/%3/%4")
        .arg(indexFolder(root), hash.first(2), hash.sliced(2, 2), hash.sliced(4));
}

// Since when npm's download cache notes what it asked the registry. Emptying the cache starts it
// again, and then a package without an entry can have been used until that day.
QDateTime indexStart(const QString &root)
{
    if (const QFileInfo index(indexFolder(root)); index.isDir()) {
        const QDateTime birth = index.birthTime();
        return birth.isValid() ? birth : index.lastModified();
    }
    // Emptied, and not used since: deleting it changed the folder around it.
    const QFileInfo cache(root + QStringLiteral("/_cacache"));
    return cache.isDir() ? cache.lastModified() : QFileInfo(root).lastModified();
}

// The last read of the programs that a package and what it depends on brought. Never later than
// the last use, unless a search or a backup read them.
QDateTime lastProgramRead(const QString &folder)
{
    QDateTime last;
    for (const QFileInfo &program : QDir(folder + QStringLiteral("/node_modules/.bin"))
                                        .entryInfoList(QDir::Files | QDir::Hidden)) {
        const QDateTime read = QFileInfo(program.canonicalFilePath()).lastRead();
        if (!last.isValid() || read > last)
            last = read;
    }
    return last;
}

void judge(Finding &f, const QString &root, const std::optional<QByteArray> &programs)
{
    static const QRegularExpression folderName(QStringLiteral("\\A[0-9a-f]{16}\\z"));
    const QString key = QFileInfo(f.path).fileName();
    f.name = key;
    // npm lists what it installed in this file, also when the user turned package-lock.json off.
    const QString listFile = f.path + QStringLiteral("/node_modules/.package-lock.json");
    const QJsonObject installed =
        readObject(listFile).value(QLatin1String("packages")).toObject();
    const QStringList packages = readObject(f.path + QStringLiteral("/package.json"))
                                     .value(QLatin1String("dependencies"))
                                     .toObject()
                                     .keys();
    if (!folderName.match(key).hasMatch() || packages.isEmpty() || installed.isEmpty()) {
        f.reason = tr("Not recognized.");
        return;
    }

    QDateTime used = std::max({QFileInfo(f.path).lastModified(), QFileInfo(listFile).lastModified()});
    if (const QDateTime read = lastProgramRead(f.path); read.isValid())
        used = std::max(used, read);
    bool noted = true;
    QStringList names;
    for (const QString &package : packages) {
        const QJsonObject details =
            installed.value(QStringLiteral("node_modules/") + package).toObject();
        names.append(QStringLiteral("%1 %2")
                         .arg(package, details.value(QLatin1String("version")).toString())
                         .trimmed());
        const QString entry =
            indexEntry(root, package, details.value(QLatin1String("resolved")).toString());
        if (entry.isEmpty()) {
            noted = false;
            continue;
        }
        const QFileInfo info(entry);
        used = std::max(used, info.exists() ? info.lastModified() : indexStart(root));
    }
    f.name = names.join(QStringLiteral(", "));

    const QByteArray place = "/_npx/" + key.toLatin1() + '/';
    if (programs && programs->contains(place)) {
        f.reason = tr("It is running, or a program that it started is.");
    } else if (isRecent(used)) {
        f.reason = tr("In use, last on %1.").arg(dateText(used));
    } else if (!programs) {
        f.reason = tr("Whether it is running cannot be checked.");
    } else if (!noted) {
        f.verdict = Verdict::Choice;
        f.reason = tr("Downloaded on %1. It is not from a registry in the usual way, so when it was "
                      "last used is not known.")
                       .arg(dateText(used));
    } else {
        f.verdict = Verdict::Unused;
        f.reason = tr("Not used since %1. npx downloads it again when you run it.")
                       .arg(dateText(used));
    }
}

} // namespace

std::optional<QByteArray> NpxCleaner::runningPrograms()
{
    // -x: also without a terminal; -ww: whole lines; -E: with the environment.
    const Tool::Result result =
        Tool::run(QStringLiteral("/bin/ps"),
                  {QStringLiteral("-xwwE"), QStringLiteral("-o"), QStringLiteral("command=")});
    if (!result.ok || result.output.isEmpty())
        return std::nullopt;
    return result.output;
}

NpxCleaner::NpxCleaner(ProgramReader programs)
    : m_programs(std::move(programs))
{
}

QString NpxCleaner::id() const
{
    return QStringLiteral("npx");
}

QString NpxCleaner::name() const
{
    return QStringLiteral("npx");
}

QString NpxCleaner::description() const
{
    return tr("Finds the packages that npx downloaded to run them, and that were not used for a "
              "while. Packages that are running are kept. npm's download cache is not looked at.");
}

QList<AppCleaner::Part> NpxCleaner::parts() const
{
    return {{packagesPart(), tr("Packages"),
             tr("Packages that you or your tools ran with npx, each with what it depends on. npx "
                "downloads them again.")}};
}

QString NpxCleaner::root(System system) const
{
    // Only on macOS yet: the list of running programs has not been checked elsewhere.
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral(".npm")) : QString();
}

bool NpxCleaner::hasData(const QString &root) const
{
    return QFileInfo(npxFolder(root)).isDir();
}

QList<Finding> NpxCleaner::find(const QString &root, const QStringList &parts,
                                const CancelCheck &canceled) const
{
    QList<Finding> findings;
    if (!parts.contains(packagesPart()))
        return findings;
    const QFileInfoList folders =
        QDir(npxFolder(root))
            .entryInfoList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                           QDir::Name);
    if (folders.isEmpty())
        return findings;
    const std::optional<QByteArray> programs = m_programs();
    for (const QFileInfo &folder : folders) {
        if (canceled && canceled())
            break;
        Finding f;
        f.path = folder.filePath();
        judge(f, root, programs);
        findings.append(f);
    }
    return findings;
}
