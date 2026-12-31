#include "VsCodeCleaner.h"

#include "WebCaches.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <optional>
#include <utility>

using AppCleaners::Presence;

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("VsCodeCleaner", text);
}

QString cachesPart()
{
    return QStringLiteral("caches");
}

QString projectsPart()
{
    return QStringLiteral("project-storage");
}

QString extensionsPart()
{
    return QStringLiteral("extensions");
}

constexpr QDir::Filters Folders =
    QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks;

QJsonDocument readJson(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll())
                                          : QJsonDocument();
}

QList<Finding> caches(const QString &root)
{
    QList<Finding> findings;
    const auto add = [&](const QString &name, const QString &reason) {
        Finding f;
        f.path = root + QLatin1Char('/') + name;
        f.name = name;
        f.verdict = Verdict::Unused;
        f.reason = reason;
        findings.append(f);
    };
    for (const QString &name : WebCaches::in(root))
        add(name, tr("A cache. VS Code makes it again."));
    const auto hasContents = [&root](const QString &name) {
        const QDir folder(root + QLatin1Char('/') + name);
        return folder.exists()
               && !folder.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    };
    if (const QString name = QStringLiteral("CachedData"); hasContents(name))
        add(name, tr("Compiled code of this version and older ones. VS Code makes it again."));
    if (const QString name = QStringLiteral("CachedExtensionVSIXs"); hasContents(name))
        add(name, tr("Downloads of extensions that are installed already."));
    return findings;
}

void judgeProject(Finding &f)
{
    const QJsonObject info = readJson(f.path + QStringLiteral("/workspace.json")).object();
    // One key: the project's folder, or the file of a workspace with several folders.
    const QString key = info.size() == 1 ? info.constBegin().key() : QString();
    const QString address = info.value(key).toString();
    const qsizetype colon = address.indexOf(QLatin1Char(':'));
    if ((key != QLatin1String("folder") && key != QLatin1String("workspace")) || colon <= 0) {
        f.reason = tr("Not recognized.");
        return;
    }
    // Not through QUrl, which refuses remote addresses such as vscode-remote://ssh-remote%2Bhost/x.
    const QString path = QUrl::fromPercentEncoding(address.mid(colon + 1).toUtf8());
    f.name = tr("Project: %1").arg(QFileInfo(QDir::cleanPath(path)).fileName());
    const QUrl url(address, QUrl::StrictMode);
    const QString project = url.toLocalFile();
    if (address.left(colon) != QLatin1String("file") || !url.host().isEmpty()) {
        f.reason = tr("The project is on another computer.");
        return;
    }
    if (!url.isValid() || url.hasQuery() || url.hasFragment() || project.isEmpty()) {
        f.reason = tr("Not recognized.");
        return;
    }
    const QString shown = QDir::toNativeSeparators(project);
    switch (AppCleaners::presence(project)) {
    case Presence::There:
        f.reason = tr("The project exists: %1").arg(shown);
        break;
    case Presence::Unknown:
        f.reason = tr("The project cannot be checked, or its disk is not connected: %1").arg(shown);
        break;
    case Presence::Gone:
        f.verdict = Verdict::Choice;
        f.reason = tr("The project no longer exists: %1. Its chats in VS Code go, too. A project "
                      "that you moved gets new storage anyway.")
                       .arg(shown);
        break;
    }
}

QList<Finding> projectStorage(const QString &root, const CancelCheck &canceled)
{
    static const QRegularExpression storageName(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    QList<Finding> findings;
    const QDir storage(root + QStringLiteral("/User/workspaceStorage"));
    for (const QFileInfo &folder : storage.entryInfoList(Folders, QDir::Name)) {
        if (canceled && canceled())
            break;
        // Others belong to windows without a project, and VS Code cleans them up.
        if (!storageName.match(folder.fileName()).hasMatch())
            continue;
        Finding f;
        f.path = folder.filePath();
        f.name = folder.fileName();
        judgeProject(f);
        findings.append(f);
    }
    return findings;
}

// Adds the folders of the extensions that a list names, in lower case. False when the list is not
// understood.
bool readInstalled(const QString &list, QSet<QString> &names)
{
    const QJsonDocument json = readJson(list);
    if (!json.isArray())
        return false;
    for (const QJsonValue &extension : json.array()) {
        QString name = extension[QLatin1String("relativeLocation")].toString();
        if (name.isEmpty()) {
            const QString path =
                extension[QLatin1String("location")][QLatin1String("path")].toString();
            name = QFileInfo(QDir::cleanPath(path)).fileName();
        }
        if (name.isEmpty())
            return false;
        names.insert(name.toLower());
    }
    return true;
}

// The folders of all installed extensions. Each profile of VS Code can have a list of its own, and
// the profiles share the folders. Nothing when a list is not understood.
std::optional<QSet<QString>> installedExtensions(const QString &root, const QString &extensions)
{
    QSet<QString> names;
    if (!readInstalled(extensions + QStringLiteral("/extensions.json"), names))
        return std::nullopt;
    const QDir profiles(root + QStringLiteral("/User/profiles"));
    for (const QFileInfo &profile : profiles.entryInfoList(Folders)) {
        const QString list = profile.filePath() + QStringLiteral("/extensions.json");
        if (AppCleaners::presence(list) != Presence::Gone && !readInstalled(list, names))
            return std::nullopt;
    }
    return names;
}

QList<Finding> extensionLeftovers(const QString &root, const QString &extensions)
{
    static const QRegularExpression unfinishedName(
        QStringLiteral("\\A\\.[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}\\z"));
    const std::optional<QSet<QString>> installed = installedExtensions(root, extensions);
    QSet<QString> removed;
    const QJsonObject obsolete = readJson(extensions + QStringLiteral("/.obsolete")).object();
    for (auto it = obsolete.constBegin(); it != obsolete.constEnd(); ++it) {
        if (it.value().toBool())
            removed.insert(it.key().toLower());
    }

    QList<Finding> findings;
    for (const QFileInfo &folder : QDir(extensions).entryInfoList(Folders, QDir::Name)) {
        const QString name = folder.fileName();
        if (installed && installed->contains(name.toLower()))
            continue;
        Finding f;
        f.path = folder.filePath();
        if (unfinishedName.match(name).hasMatch()) {
            const QDateTime changed = folder.lastModified();
            const QString date = QLocale().toString(changed.date(), QLocale::ShortFormat);
            const bool recent =
                changed.daysTo(QDateTime::currentDateTime()) <= VsCodeCleaner::RecentDays;
            f.name = tr("Unfinished installation: %1").arg(name);
            f.verdict = recent ? Verdict::Kept : Verdict::Unused;
            f.reason = recent ? tr("It began on %1 and may still finish.").arg(date)
                              : tr("It began on %1 and never finished.").arg(date);
        } else if (name.endsWith(QLatin1String(".vsctmp"))) {
            f.name = tr("Removed extension: %1").arg(name);
            f.verdict = Verdict::Unused;
            f.reason = tr("VS Code began to delete it and did not finish.");
        } else if (removed.contains(name.toLower())) {
            f.name = tr("Removed extension: %1").arg(name);
            f.verdict = installed ? Verdict::Unused : Verdict::Kept;
            f.reason = installed ? tr("You removed or updated it, and no profile uses this version.")
                                 : tr("Whether a profile still uses it cannot be checked.");
        } else {
            continue;
        }
        findings.append(f);
    }
    return findings;
}

} // namespace

VsCodeCleaner::VsCodeCleaner()
    : VsCodeCleaner(&ProcessAlive::state,
                    QDir::home().filePath(QStringLiteral(".vscode/extensions")))
{
}

VsCodeCleaner::VsCodeCleaner(ProcessReader process, const QString &extensions)
    : m_process(std::move(process))
    , m_extensions(extensions)
{
}

QString VsCodeCleaner::id() const
{
    return QStringLiteral("vscode");
}

QString VsCodeCleaner::name() const
{
    return QStringLiteral("VS Code");
}

QString VsCodeCleaner::description() const
{
    return tr("Finds the caches of Visual Studio Code and what is left of removed extensions. What "
              "it stored for projects that no longer exist is listed for you to choose from. Quit "
              "VS Code before you clean: everything is kept while it runs.");
}

QList<AppCleaner::Part> VsCodeCleaner::parts() const
{
    return {{cachesPart(), tr("Caches"),
             tr("What VS Code keeps to start and load faster, and downloads of extensions that are "
                "installed already. It makes or downloads them again.")},
            {projectsPart(), tr("Project storage"),
             tr("What VS Code and its extensions keep for each project, such as indexes and chats. "
                "VS Code does not delete it when the project is gone.")},
            {extensionsPart(), tr("Extension leftovers"),
             tr("Removed extensions, and installations that never finished.")}};
}

QString VsCodeCleaner::root(System system) const
{
    // Only on macOS yet: the folders and code.lock have not been checked elsewhere.
    return system == System::MacOS
               ? QDir::home().filePath(QStringLiteral("Library/Application Support/Code"))
               : QString();
}

QStringList VsCodeCleaner::otherFolders() const
{
    return {m_extensions};
}

bool VsCodeCleaner::hasData(const QString &root) const
{
    return QFileInfo(root + QStringLiteral("/User")).isDir();
}

ProcessAlive::State VsCodeCleaner::runningState(const QString &root) const
{
    const QString lock = root + QStringLiteral("/code.lock");
    if (AppCleaners::presence(lock) == Presence::Gone)
        return ProcessAlive::State::Gone;
    QFile file(lock);
    if (!file.open(QIODevice::ReadOnly))
        return ProcessAlive::State::Unknown;
    bool isNumber = false;
    const qint64 pid = file.read(64).trimmed().toLongLong(&isNumber);
    return isNumber ? m_process(pid) : ProcessAlive::State::Unknown;
}

QList<Finding> VsCodeCleaner::find(const QString &root, const QStringList &parts,
                                   const CancelCheck &canceled) const
{
    QList<Finding> findings;
    if (parts.contains(cachesPart()))
        findings += caches(root);
    if (parts.contains(projectsPart()))
        findings += projectStorage(root, canceled);
    if (parts.contains(extensionsPart()))
        findings += extensionLeftovers(root, m_extensions);

    const ProcessAlive::State running = runningState(root);
    if (running == ProcessAlive::State::Gone)
        return findings;
    const bool runs = running == ProcessAlive::State::Running;
    for (Finding &f : findings) {
        // A reason to keep it that stays after VS Code has quit says more.
        if (f.verdict != Verdict::Kept)
            f.reason = runs ? tr("VS Code is running. Quit it to clean this.")
                            : tr("Whether VS Code is running cannot be checked.");
        f.verdict = Verdict::Kept;
        // After a crash, another program can have the id that VS Code left behind.
        if (runs)
            f.notice = tr("VS Code is running, so everything is kept. If you do not see it, open it "
                          "and quit it once.");
    }
    return findings;
}
