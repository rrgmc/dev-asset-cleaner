#include "XcodeCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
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

QString derivedDataFolder(const QString &root)
{
    return root + QStringLiteral("/Xcode/DerivedData");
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

// The texts of the top-level keys of an XML property list. Empty for any other file, such as a
// binary property list.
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
    QString key;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("key")) {
            key = xml.readElementText();
        } else if (xml.name() == QLatin1String("string") || xml.name() == QLatin1String("date")) {
            values.insert(key, xml.readElementText());
        } else {
            xml.skipCurrentElement();
        }
    }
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

} // namespace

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
    return tr("Finds the build data of projects that no longer exist. Data of projects not used "
              "for a while is listed for you to choose from.");
}

QList<AppCleaner::Part> XcodeCleaner::parts() const
{
    return {{derivedDataPart(), tr("Derived data"),
             tr("Build outputs and indexes. Xcode makes them again when you build the project.")}};
}

QString XcodeCleaner::root(System system) const
{
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral("Library/Developer"))
                                   : QString();
}

bool XcodeCleaner::hasData(const QString &root) const
{
    return QFileInfo(derivedDataFolder(root)).isDir();
}

QList<Finding> XcodeCleaner::find(const QString &root, const QStringList &parts,
                                  const CancelCheck &canceled) const
{
    QList<Finding> findings;
    if (!parts.contains(derivedDataPart()))
        return findings;
    static const QRegularExpression projectName(QStringLiteral("^(.+)-[a-z]{28}$"));
    // Caches for every project, which Xcode makes again.
    static const QStringList shared{
        QStringLiteral("ModuleCache"),          QStringLiteral("ModuleCache.noindex"),
        QStringLiteral("CompilationCache.noindex"), QStringLiteral("SDKStatCaches.noindex"),
        QStringLiteral("SymbolCache.noindex"),  QStringLiteral("SDKExplicitPrecompiledModules"),
    };
    const QFileInfoList folders = QDir(derivedDataFolder(root))
                                      .entryInfoList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot
                                                         | QDir::NoSymLinks,
                                                     QDir::Name);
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
