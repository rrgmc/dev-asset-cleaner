#include "DockerCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("DockerCleaner", text);
}

QString buildCachePart()
{
    return QStringLiteral("build-cache");
}

QString imagesPart()
{
    return QStringLiteral("images");
}

QString containersPart()
{
    return QStringLiteral("containers");
}

// A Finding::toolId: the whole build cache, or the start of one with the engine's id after it.
const QLatin1String BuildCacheTool("build-cache");
const QLatin1String ImageTool("image:");
const QLatin1String ContainerTool("container:");

bool isImageId(const QString &id)
{
    static const QRegularExpression form(QStringLiteral("\\Asha256:[0-9a-f]{64}\\z"));
    return form.match(id).hasMatch();
}

bool isContainerId(const QString &id)
{
    static const QRegularExpression form(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    return form.match(id).hasMatch();
}

// The start of an id, as Docker shows it.
QString shortId(const QString &id)
{
    return id.section(QLatin1Char(':'), -1).left(12);
}

QString dateText(const QDateTime &date)
{
    return QLocale().toString(date.toLocalTime().date(), QLocale::ShortFormat);
}

// Sizes are -1 when the engine did not work them out.
qint64 sizeIn(const QJsonObject &object, QLatin1String key)
{
    return std::max<qint64>(0, object.value(key).toInteger());
}

// The names of an image, such as postgres:17. Empty for one that lost its name to a newer one.
QStringList imageNames(const QJsonObject &image)
{
    QStringList names;
    for (const QJsonValue &value : image.value(QLatin1String("RepoTags")).toArray()) {
        const QString name = value.toString();
        if (!name.isEmpty() && !name.contains(QLatin1String("<none>")))
            names.append(name);
    }
    return names;
}

// Whether a container in this state has stopped, so that it can be deleted.
bool isStopped(const QString &state)
{
    return state == QLatin1String("exited") || state == QLatin1String("created")
           || state == QLatin1String("dead");
}

QByteArray containerTarget(const QString &id)
{
    return "/containers/" + id.toLatin1();
}

Finding docker(const QString &path, const QString &name, qint64 bytes)
{
    Finding f;
    f.isFile = false;
    f.path = path;
    f.name = name;
    f.bytes = bytes;
    return f;
}

} // namespace

DockerCleaner::DockerCleaner(Engine engine)
    : m_engine(std::move(engine))
{
    if (!m_engine) {
        m_engine = [this](const QByteArray &method, const QByteArray &target,
                          const CancelCheck &canceled) {
            // Without a root this would be the system's own engine on Linux.
            if (root(AppCleaners::currentSystem()).isEmpty())
                return DockerEngine::Reply{0, {}, tr("Docker is not supported on this system.")};
            return DockerEngine::request(
                DockerEngine::socketPath(root(AppCleaners::currentSystem())), method, target,
                canceled);
        };
    }
}

QString DockerCleaner::id() const
{
    return QStringLiteral("docker");
}

QString DockerCleaner::name() const
{
    return QStringLiteral("Docker");
}

QString DockerCleaner::description() const
{
    return tr("Finds the build cache, the images that no container uses and the containers stopped "
              "long ago in Docker Desktop, for you to choose from. Docker has to run. Volumes are "
              "never deleted.");
}

QList<AppCleaner::Part> DockerCleaner::parts() const
{
    return {{buildCachePart(), tr("Build cache"),
             tr("What builds left to go faster. The next builds make it again.")},
            {imagesPart(), tr("Images"),
             tr("Images that no container uses. Deleting one is for good, but most can be "
                "downloaded or built again.")},
            {containersPart(), tr("Containers"),
             tr("Containers stopped long ago, with the files written in them. Deleting one is for "
                "good.")}};
}

QString DockerCleaner::root(System system) const
{
    // Not on Windows yet: the engine listens elsewhere there, and the disk image does not shrink
    // by itself. On Linux the engine belongs to the system, not to the user.
    return system == System::MacOS ? QDir::home().filePath(QStringLiteral(".docker")) : QString();
}

bool DockerCleaner::hasData(const QString &root) const
{
    // The folder of the engine's socket, as the socket itself goes when Docker quits. Docker's
    // command line tool alone makes ~/.docker, but not this.
    return QFileInfo(QFileInfo(DockerEngine::socketPath(root)).path()).isDir();
}

QList<Finding> DockerCleaner::find(const QString &, const QStringList &parts,
                                   const CancelCheck &canceled) const
{
    const bool cache = parts.contains(buildCachePart());
    const bool images = parts.contains(imagesPart());
    const bool containers = parts.contains(containersPart());
    if (!cache && !images && !containers)
        return {};

    const DockerEngine::Reply answer = m_engine("GET", "/system/df", canceled);
    const QJsonObject usage = QJsonDocument::fromJson(answer.body).object();
    // Without the list of containers, nothing says which images are in use.
    if (!answer.ok() || !usage.value(QLatin1String("Images")).isArray()
        || !usage.value(QLatin1String("Containers")).isArray()) {
        Finding f = docker(QStringLiteral("Docker"), QStringLiteral("Docker"), 0);
        f.reason = answer.status == 0
                       ? answer.error
                       : tr("Docker did not say what it stores. %1").arg(answer.error).trimmed();
        f.notice = f.reason;
        return {f};
    }

    QList<Finding> findings;
    QSet<QString> usedImages;  // by id and by name
    for (const QJsonValue &value : usage.value(QLatin1String("Containers")).toArray()) {
        if (canceled && canceled())
            return findings;
        const QJsonObject container = value.toObject();
        usedImages.insert(container.value(QLatin1String("ImageID")).toString());
        usedImages.insert(container.value(QLatin1String("Image")).toString());
        const QString id = container.value(QLatin1String("Id")).toString();
        if (!containers || !isContainerId(id))
            continue;
        QString name = container.value(QLatin1String("Names")).toArray().first().toString();
        name = name.isEmpty() ? shortId(id) : name.mid(name.startsWith(QLatin1Char('/')) ? 1 : 0);
        Finding f = docker(QStringLiteral("Docker container ") + name,
                           tr("Container: %1").arg(name), sizeIn(container, QLatin1String("SizeRw")));
        f.toolId = ContainerTool + id;
        const QString state = container.value(QLatin1String("State")).toString();
        if (!isStopped(state)) {
            f.reason = state.isEmpty() ? tr("Not recognized.") : tr("Its state is %1.").arg(state);
            findings.append(f);
            continue;
        }
        const QJsonObject details =
            QJsonDocument::fromJson(m_engine("GET", containerTarget(id) + "/json", canceled).body)
                .object();
        // The year 1 for a container that never ran.
        QDateTime used = QDateTime::fromString(details.value(QLatin1String("State"))
                                                   .toObject()
                                                   .value(QLatin1String("FinishedAt"))
                                                   .toString(),
                                               Qt::ISODateWithMs);
        const bool ran = used.isValid() && used.date().year() > 1;
        if (!ran)
            used = QDateTime::fromString(details.value(QLatin1String("Created")).toString(),
                                         Qt::ISODateWithMs);
        if (!used.isValid()) {
            f.reason = tr("Docker did not say when it was last used.");
        } else if (used.daysTo(QDateTime::currentDateTime()) <= RecentDays) {
            f.reason = ran ? tr("In use, last on %1.").arg(dateText(used))
                           : tr("Made on %1, and never started.").arg(dateText(used));
        } else {
            f.verdict = Verdict::Choice;
            f.reason = (ran ? tr("Stopped since %1. What was written in it, outside its volumes, "
                                 "goes with it.")
                            : tr("Made on %1, and never started."))
                           .arg(dateText(used));
        }
        findings.append(f);
    }

    for (const QJsonValue &value : usage.value(QLatin1String("Images")).toArray()) {
        const QJsonObject image = value.toObject();
        const QString id = image.value(QLatin1String("Id")).toString();
        if (!images || !isImageId(id))
            continue;
        const QStringList names = imageNames(image);
        const QString name = names.isEmpty() ? shortId(id) : names.join(QStringLiteral(", "));
        const qint64 alone = sizeIn(image, QLatin1String("Size"))
                             - sizeIn(image, QLatin1String("SharedSize"));
        Finding f = docker(QStringLiteral("Docker image ") + name,
                           names.isEmpty() ? tr("Image without a name: %1").arg(name)
                                           : tr("Image: %1").arg(name),
                           std::max<qint64>(0, alone));
        f.toolId = ImageTool + id;
        const bool used = image.value(QLatin1String("Containers")).toInteger() > 0
                          || usedImages.contains(id)
                          || std::any_of(names.cbegin(), names.cend(), [&](const QString &n) {
                                 return usedImages.contains(n);
                             });
        const qint64 made = image.value(QLatin1String("Created")).toInteger();
        if (used) {
            f.reason = tr("A container uses it.");
        } else {
            f.verdict = Verdict::Choice;
            f.reason = names.isEmpty()
                           ? tr("No container uses it, and a newer image took its name.")
                           : tr("No container uses it. To use it again, download or build it again.");
            // Some builds leave the date out, so that their result is always the same.
            if (made > 0)
                f.reason += QLatin1Char(' ')
                            + tr("Made on %1.").arg(dateText(QDateTime::fromSecsSinceEpoch(made)));
        }
        findings.append(f);
    }

    if (cache) {
        qint64 bytes = 0;
        for (const QJsonValue &value : usage.value(QLatin1String("BuildCache")).toArray()) {
            const QJsonObject record = value.toObject();
            // Deleting what an image shares frees nothing.
            if (!record.value(QLatin1String("InUse")).toBool(true)
                && !record.value(QLatin1String("Shared")).toBool())
                bytes += sizeIn(record, QLatin1String("Size"));
        }
        if (bytes > 0) {
            Finding f = docker(QStringLiteral("Docker build cache"), tr("Build cache"), bytes);
            f.toolId = BuildCacheTool;
            f.verdict = Verdict::Choice;
            f.reason = tr("Builds make it again, so the next ones take longer.");
            findings.append(f);
        }
    }

    qint64 volumeBytes = 0;
    const QJsonArray volumes = usage.value(QLatin1String("Volumes")).toArray();
    for (const QJsonValue &value : volumes)
        volumeBytes += sizeIn(value.toObject().value(QLatin1String("UsageData")).toObject(),
                              QLatin1String("Size"));
    if (!volumes.isEmpty()) {
        Finding f = docker(QStringLiteral("Docker volumes"), tr("Volumes: %1").arg(volumes.size()),
                           volumeBytes);
        f.reason = tr("They can hold databases and other data. Delete them in Docker.");
        findings.append(f);
    }
    return findings;
}

DockerEngine::Reply DockerCleaner::removeContainer(const QString &id) const
{
    // Without "force", so that the engine refuses one that was started since. Its volumes stay.
    return m_engine("DELETE", containerTarget(id), {});
}

DockerEngine::Reply DockerCleaner::removeImage(const QString &id) const
{
    const auto fail = [](const QString &error) { return DockerEngine::Reply{0, {}, error}; };
    const DockerEngine::Reply list = m_engine("GET", "/containers/json?all=1", {});
    const QJsonDocument containers = QJsonDocument::fromJson(list.body);
    const DockerEngine::Reply details = m_engine("GET", "/images/" + id.toLatin1() + "/json", {});
    if (!list.ok() || !details.ok())
        return list.ok() ? details : list;
    const QJsonObject image = QJsonDocument::fromJson(details.body).object();
    if (!containers.isArray() || image.value(QLatin1String("Id")).toString() != id)
        return fail(tr("Not recognized."));
    const QStringList names = imageNames(image);
    // One made since the scan. The engine would still take away the image's names but the last.
    for (const QJsonValue &value : containers.array()) {
        const QJsonObject container = value.toObject();
        if (container.value(QLatin1String("ImageID")).toString() == id
            || names.contains(container.value(QLatin1String("Image")).toString()))
            return fail(tr("A container uses it."));
    }
    // Never with "force", which also deletes the image of a stopped container. Without it, an
    // image with several names goes with the last one.
    if (names.isEmpty())
        return m_engine("DELETE", "/images/" + id.toLatin1(), {});
    DockerEngine::Reply reply;
    for (const QString &name : names) {
        reply = m_engine("DELETE", "/images/" + QUrl::toPercentEncoding(name, "/:"), {});
        if (!reply.ok())
            break;
    }
    return reply;
}

bool DockerCleaner::removeByTool(const QString &toolId, QString *error) const
{
    DockerEngine::Reply reply{0, {}, tr("Not recognized.")};
    if (toolId == BuildCacheTool) {
        // The engine leaves out what is in use.
        reply = m_engine("POST", "/build/prune?all=true", {});
    } else if (const QString image = toolId.mid(ImageTool.size());
               toolId.startsWith(ImageTool) && isImageId(image)) {
        reply = removeImage(image);
    } else if (const QString container = toolId.mid(ContainerTool.size());
               toolId.startsWith(ContainerTool) && isContainerId(container)) {
        reply = removeContainer(container);
    }
    if (!reply.ok() && error)
        *error = reply.error;
    return reply.ok();
}
