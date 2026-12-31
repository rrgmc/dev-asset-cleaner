#include "clean/AndroidCleaner.h"
#include "clean/AppCleaner.h"
#include "clean/ClaudeCleaner.h"
#include "clean/DockerCleaner.h"
#include "clean/GradleCleaner.h"
#include "clean/Monitor.h"
#include "clean/NpxCleaner.h"
#include "clean/NvmCleaner.h"
#include "clean/ProcessAlive.h"
#include "clean/RustupCleaner.h"
#include "clean/VsCodeCleaner.h"
#include "clean/XcodeCleaner.h"
#include "model/Store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLocale>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSemaphore>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>

#ifdef Q_OS_MACOS
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using AppCleaners::Presence;

namespace {
const QString Hash = QStringLiteral("-abcdefghijklmnopqrstuvwxyzab");  // 28 letters
const QStringList DerivedData{QStringLiteral("derived-data")};
const QStringList Simulators{QStringLiteral("simulators"), QStringLiteral("simulator-runtimes")};
const QStringList Emulators{QStringLiteral("snapshots"), QStringLiteral("devices")};
const QStringList VsCodeParts{QStringLiteral("caches"), QStringLiteral("project-storage"),
                              QStringLiteral("extensions")};
const QStringList GradleParts{QStringLiteral("jdks"), QStringLiteral("versions")};
// Makes this program only wait until its input ends, as a program that others can look at.
const QString WaitingMark = QStringLiteral("DAC_TEST_WAITING");
const QStringList NpxParts{QStringLiteral("packages")};
const QStringList Toolchains{QStringLiteral("toolchains")};
const QString Runtime = QStringLiteral("com.apple.CoreSimulator.SimRuntime.");

// The id of made-up simulator or runtime number `n`.
QString uuid(int n)
{
    return QStringLiteral("00000000-0000-4000-8000-%1").arg(n, 12, 10, QLatin1Char('0'));
}

QString daysAgo(int days)
{
    return QDateTime::currentDateTimeUtc().addDays(-days).toString(Qt::ISODate);
}

// Stands in for Apple's simctl, with made-up simulators and runtimes.
struct FakeSimctl
{
    QJsonObject devices;   // by runtime
    QJsonObject runtimes;  // by id
    QList<QStringList> deletions;
    bool fails = false;

    Simctl::Result run(const QStringList &arguments)
    {
        if (fails)
            return {false, {}, QStringLiteral("made-up failure")};
        if (arguments == QStringList{"list", "devices", "-j"})
            return {true, QJsonDocument(QJsonObject{{"devices", devices}}).toJson(), {}};
        if (arguments == QStringList{"runtime", "list", "-j"})
            return {true, QJsonDocument(runtimes).toJson(), {}};
        deletions.append(arguments);
        return {true, {}, {}};
    }

    void addDevice(const QString &runtime, int n, const QString &name, const QString &state,
                   const QString &lastUsed, bool available = true)
    {
        QJsonObject device{{"udid", uuid(n)}, {"name", name}, {"state", state},
                           {"isAvailable", available}};
        if (!lastUsed.isEmpty())
            device.insert("lastUsedAt", lastUsed);
        QJsonArray list = devices.value(Runtime + runtime).toArray();
        list.append(device);
        devices.insert(Runtime + runtime, list);
    }

    void addRuntime(const QString &runtime, int n, const QString &lastUsed,
                    const QString &state = QStringLiteral("Ready"), bool deletable = true)
    {
        runtimes.insert(uuid(n), QJsonObject{{"runtimeIdentifier", Runtime + runtime},
                                             {"build", "1A1"},
                                             {"path", "/made up/" + runtime},
                                             {"sizeBytes", 8e9},
                                             {"state", state},
                                             {"deletable", deletable},
                                             {"lastUsedAt", lastUsed}});
    }
};

const QStringList DockerParts{QStringLiteral("build-cache"), QStringLiteral("images"),
                              QStringLiteral("containers")};

// The id of made-up image or container number `n`, without the image's "sha256:".
QString dockerId(int n)
{
    return QStringLiteral("%1").arg(n, 64, 16, QLatin1Char('0'));
}

// Stands in for Docker's engine, with made-up images and containers.
struct FakeDocker
{
    QJsonArray images;
    QJsonArray containers;  // as in a list
    QJsonObject details;    // of containers, by id
    QJsonArray cache;
    QJsonArray volumes;
    QList<QByteArray> changes;
    int status = 200;

    DockerEngine::Reply request(const QByteArray &method, const QByteArray &target)
    {
        const auto json = [](const auto &value) {
            return DockerEngine::Reply{200, QJsonDocument(value).toJson(), {}};
        };
        if (status != 200)
            return {status, {}, QStringLiteral("made-up failure")};
        if (method != "GET") {
            changes.append(method + ' ' + target);
            return {200, "{}", {}};
        }
        if (target == "/system/df")
            return json(QJsonObject{{"Images", images},
                                    {"Containers", containers},
                                    {"Volumes", volumes},
                                    {"BuildCache", cache}});
        if (target == "/containers/json?all=1")
            return json(containers);
        const QString id = QString::fromLatin1(target).section('/', 2, 2);
        if (target.startsWith("/containers/"))
            return json(details.value(id).toObject());
        for (const QJsonValue &image : std::as_const(images)) {
            if (image.toObject().value("Id").toString() == id)
                return json(image.toObject());
        }
        return {404, {}, QStringLiteral("no such image")};
    }

    DockerCleaner::Engine engine()
    {
        return [this](const QByteArray &method, const QByteArray &target, const CancelCheck &) {
            return request(method, target);
        };
    }

    void addImage(int n, const QStringList &names, double size, double shared, int containerCount)
    {
        images.append(QJsonObject{{"Id", "sha256:" + dockerId(n)},
                                  {"RepoTags", QJsonArray::fromStringList(names)},
                                  {"Created", 1700000000},
                                  {"Size", size},
                                  {"SharedSize", shared},
                                  {"Containers", containerCount}});
    }

    void addContainer(int n, const QString &name, const QString &image, const QString &state,
                      const QString &finished, const QString &created)
    {
        containers.append(QJsonObject{{"Id", dockerId(n)},
                                      {"Names", QJsonArray{"/" + name}},
                                      {"Image", image},
                                      {"ImageID", "sha256:" + dockerId(999)},
                                      {"State", state},
                                      {"SizeRw", 500}});
        details.insert(dockerId(n), QJsonObject{{"Created", created},
                                                {"State", QJsonObject{{"FinishedAt", finished}}}});
    }

    void fill()
    {
        const QString never = QStringLiteral("0001-01-01T00:00:00Z");
        addImage(1, {"used:1"}, 9000, 0, 1);
        addImage(2, {"by-name:1"}, 9000, 0, -1);
        addImage(3, {"free:1", "registry.example:5000/team/free:2"}, 9000, 4000, 0);
        addImage(4, {"<none>:<none>"}, 7000, -1, 0);
        addContainer(11, "running", "by-name:1", "running", never, daysAgo(90));
        addContainer(12, "paused", "other", "paused", never, daysAgo(90));
        addContainer(13, "recent", "other", "exited", daysAgo(3), daysAgo(90));
        addContainer(14, "old", "other", "exited", daysAgo(60), daysAgo(90));
        addContainer(15, "never", "other", "created", never, daysAgo(90));
        addContainer(16, "undated", "other", "exited", {}, {});
        addContainer(17, "odd", "other", "something new", daysAgo(60), daysAgo(90));
        cache.append(QJsonObject{{"InUse", false}, {"Shared", false}, {"Size", 100}});
        cache.append(QJsonObject{{"InUse", false}, {"Shared", false}, {"Size", 20}});
        cache.append(QJsonObject{{"InUse", true}, {"Shared", false}, {"Size", 3000}});
        cache.append(QJsonObject{{"InUse", false}, {"Shared", true}, {"Size", 4000}});
        volumes.append(QJsonObject{{"Name", "data"}, {"UsageData", QJsonObject{{"Size", 800}}}});
        volumes.append(QJsonObject{{"Name", "new"}, {"UsageData", QJsonObject{{"Size", -1}}}});
    }
};

// Finds a folder and one inside it.
class NestedCleaner : public AppCleaner
{
public:
    Verdict outer = Verdict::Kept;

    QString id() const override { return QStringLiteral("nested"); }
    QString name() const override { return id(); }
    QString description() const override { return id(); }
    QList<Part> parts() const override { return {}; }
    QString root(System) const override { return {}; }
    bool hasData(const QString &) const override { return true; }
    QList<Finding> find(const QString &root, const QStringList &, const CancelCheck &) const override
    {
        Finding whole;
        whole.path = root + QStringLiteral("/Xcode");
        whole.verdict = outer;
        Finding inner;
        inner.path = whole.path + QStringLiteral("/DerivedData");
        inner.verdict = Verdict::Choice;
        return {whole, inner};
    }
};
} // namespace

// Builds the data of apps in a temporary folder and cleans it.
class TestAppCleaner : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        QVERIFY(QDir().mkpath(path("src/App/App.xcodeproj")));
        addProject("Gone", path("src/Gone/Gone.xcodeproj"), 5);
        addProject("Recent", path("src/App/App.xcodeproj"), 5);
        addProject("Old", path("src/App/App.xcodeproj"), 200);
        writeFile(derived("NoPlist" + Hash + "/Build/out.o"), QByteArray(300, 'x'));
        writeFile(derived("Broken" + Hash + "/info.plist"), "bplist00 not xml");
        writeFile(derived("ModuleCache.noindex/a.pcm"), QByteArray(400, 'x'));
        writeFile(derived("Something else/file"), QByteArray(50, 'x'));
    }

    void cleanersAreWellFormed()
    {
        QSet<QString> ids;
        for (const AppCleaner *cleaner : AppCleaners::all()) {
            QVERIFY(!cleaner->id().isEmpty() && !cleaner->name().isEmpty());
            QVERIFY(!ids.contains(cleaner->id()));
            ids.insert(cleaner->id());
            QCOMPARE(AppCleaners::byId(cleaner->id()), cleaner);
            QVERIFY(!cleaner->parts().isEmpty());
            QVERIFY(!cleaner->root(System::MacOS).isEmpty()
                    || !cleaner->root(System::Windows).isEmpty()
                    || !cleaner->root(System::Linux).isEmpty());
        }
        const AppCleaner *xcode = AppCleaners::byId(QStringLiteral("xcode"));
        QVERIFY(xcode);
        QVERIFY(!xcode->root(System::MacOS).isEmpty());
        QVERIFY(xcode->root(System::Windows).isEmpty());
        QVERIFY(AppCleaners::anyFor(System::MacOS));
        QVERIFY(!AppCleaners::anyFor(System::Linux));
        QVERIFY(xcode->hasData(root()));
        QVERIFY(!xcode->hasData(path("src")));
    }

    void derivedDataIsSorted()
    {
        const ScanResult r = scan();
        QVERIFY(r.valid);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(verdict(r, "Gone"), Verdict::Unused);
        QCOMPARE(verdict(r, "Recent"), Verdict::Kept);
        QCOMPARE(verdict(r, "Old"), Verdict::Choice);
        QCOMPARE(verdict(r, "NoPlist"), Verdict::Choice);
        QCOMPARE(verdict(r, "Broken"), Verdict::Choice);
        QCOMPARE(verdict(r, "ModuleCache.noindex"), Verdict::Choice);
        QCOMPARE(verdict(r, "Something else"), Verdict::Kept);
        QCOMPARE(r.findings.size(), 7);
        for (const Finding &f : r.findings)
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));

        // Only what is unused is cleaned without asking for more.
        QCOMPARE(r.items.size(), 1);
        QCOMPARE(r.items.first().path, derived("Gone" + Hash));
        QCOMPARE(r.cleanableBytes, r.items.first().bytes);
        QVERIFY(r.cleanableBytes >= 1000 && r.cleanableBytes < r.totalBytes);
    }

    void unknownPartsAndAppsFindNothing()
    {
        QVERIFY(AppCleaners::scan("xcode", root(), {}).findings.isEmpty());
        QVERIFY(AppCleaners::scan("xcode", root(), {"later"}).findings.isEmpty());
        QVERIFY(!AppCleaners::scan("later", root(), DerivedData).error.isEmpty());
        QVERIFY(!AppCleaners::scan("xcode", path("nope"), DerivedData).error.isEmpty());
    }

    void linksAreLeftOut()
    {
#ifdef Q_OS_WIN
        QSKIP("Symbolic links need a privilege on Windows.");
#endif
        addProject("Linked", path("src/Gone/Gone.xcodeproj"), 5);
        QVERIFY(QDir().rename(derived("Linked" + Hash), path("elsewhere")));
        QVERIFY(QFile::link(path("elsewhere"), derived("Linked" + Hash)));
        for (const Finding &f : scan().findings)
            QVERIFY(f.name != "Linked");
    }

    void presenceNeverGuesses()
    {
        QCOMPARE(AppCleaners::presence(path("src/App")), Presence::There);
        QCOMPARE(AppCleaners::presence(path("src/Gone/Gone.xcodeproj")), Presence::Gone);
        QCOMPARE(AppCleaners::presence(QStringLiteral("relative/path")), Presence::Unknown);
#ifdef Q_OS_WIN
        // The first drive letter without a drive.
        for (char letter = 'Z'; letter > 'C'; --letter) {
            const QString drive = QLatin1Char(letter) + QStringLiteral(":/");
            if (QDir(drive).exists())
                continue;
            QCOMPARE(AppCleaners::presence(drive + QStringLiteral("x/y")), Presence::Unknown);
            break;
        }
#else
        QVERIFY(QFile::link(path("missing"), path("dangling")));
        QCOMPARE(AppCleaners::presence(path("dangling/x")), Presence::Unknown);
        QVERIFY(QDir().mkpath(path("locked/in")));
        QVERIFY(QFile::setPermissions(path("locked"), {}));
        const Presence locked = AppCleaners::presence(path("locked/in/x"));
        QVERIFY(QFile::setPermissions(path("locked"), QFile::ReadOwner | QFile::WriteOwner
                                                          | QFile::ExeOwner));
        QCOMPARE(locked, Presence::Unknown);
#endif
#ifdef Q_OS_MACOS
        QCOMPARE(AppCleaners::presence(QStringLiteral("/Volumes/dac no such disk/x")),
                 Presence::Unknown);
        addProject("Away", QStringLiteral("/Volumes/dac no such disk/A.xcodeproj"), 400);
        QCOMPARE(verdict(scan(), "Away"), Verdict::Kept);
#endif
    }

    void xcodeDeviceSupportIsSorted()
    {
        const auto add = [this](const QString &name, bool finished, int age) {
            const QString folder = root() + "/Xcode/" + name;
            writeFile(folder + "/Symbols/usr/lib/dyld", "x");
            writeFile(folder + "/.copying_lock", {});
            if (finished)
                writeFile(folder + "/.finalized", "x");
            setAge(folder, age);
        };
        add("iOS DeviceSupport/iPhone15,2 26.1 (23B85)", true, 5);
        add("iOS DeviceSupport/16.4 (20E247)", true, 400);
        add("iOS DeviceSupport/iPhone15,2 27.0 (24A1)", false, 5);
        add("iOS DeviceSupport/iPhone15,2 25.0 (22A1)", false, 90);
        add("watchOS DeviceSupport/Watch7,1 26.0 (23R1)", true, 5);
        add("Other/16.4 (20E247)", true, 400);
        writeFile(root() + "/Xcode/iOS DeviceSupport/16.4 (20E247)/Info.plist",
                  plist("<key>DateCollected</key><date>2023-03-28T10:00:00Z</date>"));

        const ScanResult r = AppCleaners::scan("xcode", root(), {"device-support"});
        const QHash<QString, Verdict> expected{
            {"iOS device support: iPhone15,2 26.1 (23B85)", Verdict::Choice},
            {"iOS device support: 16.4 (20E247)", Verdict::Choice},
            {"iOS device support: iPhone15,2 27.0 (24A1)", Verdict::Kept},  // may still be copied
            {"iOS device support: iPhone15,2 25.0 (22A1)", Verdict::Choice},
            {"watchOS device support: Watch7,1 26.0 (23R1)", Verdict::Choice},
        };
        QCOMPARE(verdicts(r.findings), expected);
        QVERIFY(r.items.isEmpty());  // never without the user's choice
        // The date in Info.plist counts more than the folder's.
        QVERIFY(reason(r, "iOS device support: 16.4 (20E247)").contains(shortDate(2023, 3, 28)));
    }

    void xcodeArchivesAreTheUsersChoice()
    {
        const QString archives = root() + "/Xcode/Archives/";
        const QString app = archives + "2025-05-01/App 01-05-25, 10.00.xcarchive";
        writeFile(app + "/Info.plist",
                  plist("<key>ApplicationProperties</key><dict>"
                        "<key>Architectures</key><array><string>arm64</string></array>"
                        "<key>CFBundleShortVersionString</key><string>2.1</string>"
                        "<key>Name</key><string>Inner</string></dict>"
                        "<key>ArchiveVersion</key><integer>2</integer>"
                        "<key>CreationDate</key><date>2025-05-01T10:00:00Z</date>"
                        "<key>Name</key><string>App</string>"));
        writeFile(archives + "2025-05-01/Library.xcarchive/Info.plist",
                  plist("<key>Name</key><string>A &amp; B</string>"));
        writeFile(archives + "2025-05-02/Binary 1.xcarchive/Info.plist", "bplist00 not xml");
        writeFile(archives + "2025-05-02/Missing 1.5.xcarchive/dSYMs/file", "x");
        writeFile(archives + "2025-05-02/notes/file", "x");

        const ScanResult r = AppCleaners::scan("xcode", root(), {"archives"});
        const QHash<QString, Verdict> expected{
            {"Archive: App 2.1", Verdict::Choice},
            {"Archive: A & B", Verdict::Choice},
            {"Archive: Binary 1", Verdict::Choice},
            {"Archive: Missing 1.5", Verdict::Choice},
        };
        QCOMPARE(verdicts(r.findings), expected);
        QVERIFY(r.items.isEmpty());
        QVERIFY(reason(r, "Archive: App 2.1").contains(shortDate(2025, 5, 1)));

        const CleanResult cleaned =
            AppCleaners::clean("xcode", {ScanItem{app, 1}}, CleanMethod::Delete);
        QVERIFY(cleaned.failures.isEmpty());
        QVERIFY(!QFile::exists(app));
        QCOMPARE(AppCleaners::scan("xcode", root(), {"archives"}).findings.size(), 3);
    }

    void xcodeIsFoundByAnyOfItsData()
    {
        const AppCleaner *xcode = AppCleaners::byId("xcode");
        for (const char *folder : {"DerivedData", "Archives", "tvOS DeviceSupport"}) {
            const QString other = path(QStringLiteral("only ") + folder);
            QVERIFY(QDir().mkpath(other + "/Xcode"));
            QVERIFY(!xcode->hasData(other));
            QVERIFY(QDir().mkpath(other + "/Xcode/" + folder));
            QVERIFY2(xcode->hasData(other), folder);
        }
    }

    void simulatorsAreSorted()
    {
        FakeSimctl simctl;
        const XcodeCleaner cleaner(addSimulators(simctl));
        const ScanResult r = AppCleaners::scan(cleaner, root(), Simulators);
        const QHash<QString, Verdict> expected{
            {"Simulator: Running, iOS 27.0", Verdict::Kept},
            {"Simulator: Recent, iOS 27.0", Verdict::Kept},
            {"Simulator: Old, iOS 27.0", Verdict::Choice},
            {"Simulator: Fresh, iOS 26.1", Verdict::Choice},
            {"Simulator: No runtime, iOS 18.0", Verdict::Choice},
            {"Runtime: iOS 27.0 (1A1)", Verdict::Kept},  // simulators in use need it
            {"Runtime: iOS 26.1 (1A1)", Verdict::Choice},
            {"Runtime: watchOS 26.0 (1A1)", Verdict::Kept},  // used not long ago
            {"Runtime: tvOS 26.0 (1A1)", Verdict::Kept},     // being deleted
            {"Runtime: xrOS 26.0 (1A1)", Verdict::Kept},     // part of the system
        };
        QCOMPARE(verdicts(r.findings), expected);
        for (const Finding &f : r.findings) {
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
            QVERIFY(!f.toolId.isEmpty());
            QVERIFY(f.bytes > 0);
        }
        // Nothing that only the tool can delete goes without being picked.
        QVERIFY(r.items.isEmpty());
        QCOMPARE(r.cleanableBytes, 0);

        // Each part by itself. A runtime is still kept for the simulators that need it.
        QCOMPARE(AppCleaners::scan(cleaner, root(), {"simulators"}).findings.size(), 5);
        const ScanResult runtimes = AppCleaners::scan(cleaner, root(), {"simulator-runtimes"});
        QCOMPARE(runtimes.findings.size(), 5);
        QCOMPARE(verdict(runtimes, "Runtime: iOS 27.0 (1A1)"), Verdict::Kept);

        // Without an answer from the tool, nothing can be deleted.
        simctl.fails = true;
        const ScanResult failed = AppCleaners::scan(cleaner, root(), Simulators);
        QCOMPARE(failed.findings.size(), 1);
        QCOMPARE(failed.findings.first().verdict, Verdict::Kept);
    }

    void simulatorsAreDeletedByTheirTool()
    {
        FakeSimctl simctl;
        const XcodeCleaner cleaner(addSimulators(simctl));
        const QString old = root() + "/CoreSimulator/Devices/" + uuid(3);
        const QList<ScanItem> items{{derived("Gone" + Hash), 1000, {}},
                                    {old, 20, "device:" + uuid(3)},
                                    {"/made up/iOS-26-1", 30, "runtime:" + uuid(12)}};

        // Without the tool's help, the files stay.
        const CleanResult refused = Scanner::clean(items.mid(1), CleanMethod::Delete);
        QCOMPARE(refused.failures.size(), 2);
        QVERIFY(QFile::exists(old));

        const CleanResult c = AppCleaners::clean(cleaner, items, CleanMethod::Delete);
        QVERIFY2(c.failures.isEmpty(), qPrintable(c.failures.join('\n')));
        QCOMPARE(c.freedBytes, 1050);
        QVERIFY(!QFile::exists(derived("Gone" + Hash)));
        const QList<QStringList> expected{{"delete", uuid(3)}, {"runtime", "delete", uuid(12)}};
        QCOMPARE(simctl.deletions, expected);

        // Only ids reach the tool, never its other words.
        simctl.deletions.clear();
        QString error;
        for (const QString &id : {"device:all", "runtime:all", "device:", "all", "other:x"}) {
            error.clear();
            QVERIFY(!cleaner.removeByTool(id, &error));
            QVERIFY(!error.isEmpty());
        }
        QVERIFY(simctl.deletions.isEmpty());

        simctl.fails = true;
        const CleanResult failed = AppCleaners::clean(cleaner, items.mid(1, 1), CleanMethod::Delete);
        QCOMPARE(failed.freedBytes, 0);
        QCOMPARE(failed.failures.size(), 1);
        QVERIFY(failed.failures.first().contains("made-up failure"));
    }

    void dockerDataIsSorted()
    {
        FakeDocker docker;
        docker.fill();
        const DockerCleaner cleaner(docker.engine());
        const ScanResult result = AppCleaners::scan(cleaner, root(), DockerParts);
        const QHash<QString, Verdict> expected{
            {"Image: used:1", Verdict::Kept},
            {"Image: by-name:1", Verdict::Kept},
            {"Image: free:1, registry.example:5000/team/free:2", Verdict::Choice},
            {"Image without a name: 000000000000", Verdict::Choice},
            {"Container: running", Verdict::Kept},
            {"Container: paused", Verdict::Kept},
            {"Container: recent", Verdict::Kept},
            {"Container: old", Verdict::Choice},
            {"Container: never", Verdict::Choice},
            {"Container: undated", Verdict::Kept},
            {"Container: odd", Verdict::Kept},
            {"Build cache", Verdict::Choice},
            {"Volumes: 2", Verdict::Kept},
        };
        QCOMPARE(verdicts(result.findings), expected);
        // Everything goes for good, so the folder's Clean button deletes none of it.
        QVERIFY(result.items.isEmpty());
        QCOMPARE(result.cleanableBytes, 0);

        QHash<QString, qint64> sizes;
        QSet<QString> paths;
        for (const Finding &f : result.findings) {
            QVERIFY(!f.isFile);
            QVERIFY(!f.reason.isEmpty());
            sizes.insert(f.name, f.bytes);
            paths.insert(f.path);
        }
        QCOMPARE(paths.size(), result.findings.size());
        QCOMPARE(sizes.value("Image: free:1, registry.example:5000/team/free:2"), 5000);
        QCOMPARE(sizes.value("Image without a name: 000000000000"), 7000);
        QCOMPARE(sizes.value("Container: old"), 500);
        QCOMPARE(sizes.value("Build cache"), 120);
        QCOMPARE(sizes.value("Volumes: 2"), 800);

        QVERIFY(AppCleaners::scan(cleaner, root(), {}).findings.isEmpty());
        QCOMPARE(verdicts(cleaner.find(root(), {"build-cache"}, {})).size(), 2);  // and the volumes
        // The images in use are known also without the containers part.
        QCOMPARE(verdicts(cleaner.find(root(), {"images"}, {})).value("Image: by-name:1"),
                 Verdict::Kept);
    }

    void dockerIsFoundWhileItIsOff()
    {
        const DockerCleaner cleaner;
        writeFile(path("docker/config.json"), "{}");
        QVERIFY(!cleaner.hasData(path("docker")));  // only the command line tool
        QVERIFY(QDir().mkpath(path("docker/run")));  // no socket: Docker has quit
        QVERIFY(cleaner.hasData(path("docker")));
    }

    void dockerThatDoesNotAnswerDeletesNothing()
    {
        FakeDocker docker;
        docker.fill();
        const DockerCleaner cleaner(docker.engine());
        for (const int status : {0, 500}) {
            docker.status = status;
            const ScanResult result = AppCleaners::scan(cleaner, root(), DockerParts);
            QCOMPARE(result.findings.size(), 1);
            QCOMPARE(result.findings.first().verdict, Verdict::Kept);
            QVERIFY(result.findings.first().notice.contains("made-up failure"));
            QString error;
            QVERIFY(!cleaner.removeByTool("build-cache", &error));
            QCOMPARE(error, QString("made-up failure"));
        }
        // Without the containers, any image could be in use.
        const DockerCleaner partial([](const QByteArray &, const QByteArray &, const CancelCheck &) {
            return DockerEngine::Reply{200, json("{'Images': [], 'BuildCache': []}"), {}};
        });
        const QList<Finding> found = partial.find(root(), DockerParts, {});
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().verdict, Verdict::Kept);
    }

    void dockerDeletesWhatIsChosen()
    {
        FakeDocker docker;
        docker.fill();
        const DockerCleaner cleaner(docker.engine());
        QList<ScanItem> items;
        for (const Finding &f : AppCleaners::scan(cleaner, root(), DockerParts).findings) {
            if (f.verdict == Verdict::Choice)
                items.append(ScanItem{f.path, f.bytes, f.toolId, f.with});
        }
        // Also when cleaning moves to the trash.
        const CleanResult cleaned = AppCleaners::clean(cleaner, items, CleanMethod::Trash);
        QVERIFY2(cleaned.failures.isEmpty(), qPrintable(cleaned.failures.join('\n')));
        QCOMPARE(cleaned.freedBytes, 5000 + 7000 + 500 + 500 + 120);
        QCOMPARE(cleaned.trashedBytes, 0);
        const QSet<QByteArray> expected{
            "DELETE /images/free:1",
            "DELETE /images/registry.example:5000/team/free:2",
            "DELETE /images/sha256:" + dockerId(4).toLatin1(),
            "DELETE /containers/" + dockerId(14).toLatin1(),
            "DELETE /containers/" + dockerId(15).toLatin1(),
            "POST /build/prune?all=true",
        };
        QCOMPARE(QSet<QByteArray>(docker.changes.cbegin(), docker.changes.cend()), expected);
        QCOMPARE(docker.changes.size(), expected.size());

        // A container made since the scan keeps its image, with all its names.
        docker.changes.clear();
        docker.addContainer(18, "since", "free:1", "created", {}, daysAgo(0));
        QString error;
        QVERIFY(!cleaner.removeByTool("image:sha256:" + dockerId(3), &error));
        QVERIFY(!error.isEmpty());

        // Nothing but the ids that a scan gives.
        for (const QString &id : {QString("image:free:1"), QString("image:"), QString("container:old"),
                                  "container:" + dockerId(14) + "/../x",
                                  "container:" + dockerId(14) + "\n", QString("volume:data"),
                                  QString("build-cache:all"), QString()}) {
            error.clear();
            QVERIFY(!cleaner.removeByTool(id, &error));
            QVERIFY(!error.isEmpty());
        }
        QVERIFY(docker.changes.isEmpty());
    }

    void dockerEngineAnswersOverItsSocket()
    {
        const QString name = "dac-test-" + QUuid::createUuid().toString(QUuid::Id128).left(12);
        QVERIFY(DockerEngine::request(name, "GET", "/missing").error.contains("not running"));

        const QList<QByteArray> answers{
            "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n{\"a\": \"\r\n\r\n\"}",
            "HTTP/1.1 409 Conflict\r\n\r\n{\"message\": \"in use\"}",
            "HTTP/1.0 500 Error\r\n\r\n",
            "nonsense",
        };
        QList<QByteArray> requests;
        QString fullName;
        QSemaphore listening;
        const std::unique_ptr<QThread> server(QThread::create([&] {
            QLocalServer local;
            if (local.listen(name))
                fullName = local.fullServerName();
            listening.release();
            for (const QByteArray &answer : answers) {
                if (!local.waitForNewConnection(10000))
                    return;
                const std::unique_ptr<QLocalSocket> client(local.nextPendingConnection());
                QByteArray request;
                while (!request.endsWith("\r\n\r\n") && client->waitForReadyRead(10000))
                    request += client->readAll();
                requests.append(request);
                client->write(answer);
                client->waitForBytesWritten(10000);
                client->disconnectFromServer();
            }
        }));
        server->start();
        listening.acquire();
        QVERIFY(!fullName.isEmpty());
        const DockerEngine::Reply good = DockerEngine::request(fullName, "GET", "/system/df");
        const DockerEngine::Reply refused = DockerEngine::request(fullName, "DELETE", "/images/a:1");
        const DockerEngine::Reply failed = DockerEngine::request(fullName, "GET", "/x");
        const DockerEngine::Reply nonsense = DockerEngine::request(fullName, "GET", "/x");
        QVERIFY(server->wait(20000));

        QVERIFY(good.ok());
        QCOMPARE(good.body, QByteArray("{\"a\": \"\r\n\r\n\"}"));
        QVERIFY(requests.value(0).startsWith("GET /v1.44/system/df HTTP/1.0\r\n"));
        QVERIFY(requests.value(1).startsWith("DELETE /v1.44/images/a:1 HTTP/1.0\r\n"));
        QCOMPARE(refused.status, 409);
        QVERIFY(!refused.ok());
        QCOMPARE(refused.error, QString("in use"));
        QVERIFY(failed.error.contains("500"));
        QCOMPARE(nonsense.status, 0);
        QVERIFY(!nonsense.error.isEmpty());
    }

    void claudeProfilesAreSorted()
    {
        const QString support = path("Support");
        // One profile with Cowork sessions, one without, and another app with the same caches.
        addProfile("Claude", true);
        addProfile("Second account", false);
        writeFile(support + "/Other app/Cache/data", "x");
        writeFile(support + "/Other app/vm_bundles/claudevm.bundle/rootfs.img", "x");

        const ClaudeCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        QVERIFY(cleaner.hasData(support));
        QVERIFY(!cleaner.hasData(path("src")));
        const QStringList both{"web-caches", "cowork-vm"};
        QHash<QString, Verdict> found = verdicts(cleaner.find(support, both, {}));
        const QHash<QString, Verdict> expected{
            {"Claude: Cache.noindex", Verdict::Unused},
            {"Claude: preview/Code Cache", Verdict::Unused},
            {"Claude: Cowork VM", Verdict::Kept},
            {"Second account: Cache.noindex", Verdict::Unused},
            {"Second account: preview/Code Cache", Verdict::Unused},
            {"Second account: Cowork VM", Verdict::Choice},
        };
        QCOMPARE(found, expected);

        // Each part by itself.
        QCOMPARE(cleaner.find(support, {"cowork-vm"}, {}).size(), 2);
        QCOMPARE(cleaner.find(support, {"web-caches"}, {}).size(), 4);

        // Without the sessions folder, nobody knows whether there are sessions.
        QVERIFY(QDir(support + "/Second account/local-agent-mode-sessions").removeRecursively());
        found = verdicts(cleaner.find(support, both, {}));
        QCOMPARE(found.value("Second account: Cowork VM"), Verdict::Kept);
    }

    void aRunningClaudeKeepsItsProfile()
    {
        addProfile("Claude", false);
        addProfile("Second account", false);
        for (FileLock::State state : {FileLock::State::Held, FileLock::State::Unknown}) {
            const ClaudeCleaner cleaner([state](const QString &lock) {
                return lock.contains("Second") ? state : FileLock::State::Free;
            });
            const QList<Finding> found =
                cleaner.find(path("Support"), {"web-caches", "cowork-vm"}, {});
            QCOMPARE(found.size(), 6);
            for (const Finding &f : found) {
                const bool second = f.name.startsWith("Second");
                QCOMPARE(f.verdict == Verdict::Kept, second);
                // Only a Claude that is known to run is reported above the list.
                QCOMPARE(f.notice.contains("Second account"),
                         second && state == FileLock::State::Held);
                QCOMPARE(f.notice.isEmpty(), !(second && state == FileLock::State::Held));
            }
        }
    }

    void androidDevicesAreSorted()
    {
        addDevices();
        const AndroidCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        QVERIFY(cleaner.hasData(avd()));
        QVERIFY(!cleaner.hasData(path("src")));
        const ScanResult r = AppCleaners::scan(cleaner, avd(), Emulators);
        const QHash<QString, Verdict> expected{
            {"Device: My phone", Verdict::Kept},
            {"Quick boot: My phone", Verdict::Choice},
            {"Snapshot: My phone, before", Verdict::Choice},
            {"Device: Old", Verdict::Choice},  // with its snapshot, which is not listed
            {"Device: New", Verdict::Kept},    // never started
            {"Device: Moved", Verdict::Choice},
            {"Leftover: Orphan.avd", Verdict::Unused},
            {"Leftover: Fresh.avd", Verdict::Choice},
            {"Leftover: Gone.ini", Verdict::Unused},
        };
        QCOMPARE(verdicts(r.findings), expected);
        QCOMPARE(r.items.size(), 2);
        qint64 sum = 0;
        for (const Finding &f : r.findings) {
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
            sum += f.bytes;
            // Its snapshots have rows of their own, so its size leaves them out.
            if (f.name == "Device: My phone")
                QVERIFY(f.bytes < Scanner::diskSize(f.path));
        }
        QCOMPARE(r.totalBytes, sum);

        // Without the devices, every device has its snapshots listed.
        const QHash<QString, Verdict> snapshots{
            {"Quick boot: My phone", Verdict::Choice},
            {"Snapshot: My phone, before", Verdict::Choice},
            {"Quick boot: Old", Verdict::Choice},
        };
        QCOMPARE(verdicts(cleaner.find(avd(), {"snapshots"}, {})), snapshots);
        QVERIFY(cleaner.find(avd(), {"later"}, {}).isEmpty());
    }

    void aRunningAndroidDeviceIsKept()
    {
        addDevices();
        for (FileLock::State state : {FileLock::State::Held, FileLock::State::Unknown}) {
            const AndroidCleaner cleaner([state](const QString &) { return state; });
            for (const QStringList &parts : {Emulators, QStringList{"snapshots"}}) {
                for (const Finding &f : cleaner.find(avd(), parts, {})) {
                    // Those that never ran have no lock file, and the .ini file has no device.
                    const bool noLock = f.name.contains("Moved") || f.name.contains("Fresh")
                                        || f.name.contains("Gone");
                    QVERIFY2(noLock || f.verdict == Verdict::Kept, qPrintable(f.name));
                }
            }
        }
        // One that ran but has no lock file is not understood.
        QVERIFY(QFile::remove(avd("Old.avd/multiinstance.lock")));
        const AndroidCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        QCOMPARE(verdicts(cleaner.find(avd(), Emulators, {})).value("Device: Old"), Verdict::Kept);
    }

    void androidLeftoversNeedEveryDeviceToBeKnown()
    {
        addDevices();
        const AndroidCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        const QList<QByteArray> unclear{"", "target=android-37.0\n", "path=/caf\xe9/x.avd\n",
                                        "avd.ini.encoding=ISO-8859-1\npath=/x.avd\n"};
        for (const QByteArray &content : unclear) {
            writeFile(avd("Odd.ini"), content);
            const QHash<QString, Verdict> found = verdicts(cleaner.find(avd(), Emulators, {}));
            QCOMPARE(found.value("Odd.ini"), Verdict::Kept);
            QCOMPARE(found.value("Leftover: Orphan.avd"), Verdict::Kept);
        }
#ifdef Q_OS_MACOS
        // A device on a disk that is not connected.
        writeFile(avd("Odd.ini"), "path=/Volumes/dac no such disk/Odd.avd\n");
        QCOMPARE(verdicts(cleaner.find(avd(), Emulators, {})).value("Odd.ini"), Verdict::Kept);
#endif
    }

    void anAndroidDeviceGoesWithItsIniFile()
    {
        addDevices();
        const AndroidCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        const auto chosen = [&](const QStringList &names) {
            QList<ScanItem> items;
            for (const Finding &f : AppCleaners::scan(cleaner, avd(), Emulators).findings) {
                if (names.contains(f.name))
                    items.append(ScanItem{f.path, f.bytes, f.toolId, f.with});
            }
            return items;
        };
        const QList<ScanItem> items =
            chosen({"Device: Old", "Quick boot: My phone", "Leftover: Orphan.avd"});
        QCOMPARE(items.size(), 3);
        for (const ScanItem &item : items) {
            const bool device = item.path == avd("Old.avd");
            QCOMPARE(item.with, device ? QStringList{avd("Old.ini")} : QStringList{});
        }
        const CleanResult c = AppCleaners::clean(cleaner, items, CleanMethod::Delete);
        QVERIFY2(c.failures.isEmpty(), qPrintable(c.failures.join('\n')));
        QVERIFY(!QFile::exists(avd("Old.avd")));
        QVERIFY(!QFile::exists(avd("Old.ini")));
        QVERIFY(!QFile::exists(avd("Orphan.avd")));
        QVERIFY(!QFile::exists(avd("Phone.avd/snapshots/default_boot")));
        QVERIFY(QFile::exists(avd("Phone.avd/snapshots/before")));
        QVERIFY(QFile::exists(avd("Phone.avd/userdata-qemu.img.qcow2")));
        QVERIFY(QFile::exists(avd("Phone.ini")));

#ifndef Q_OS_WIN
        // A device that cannot be deleted keeps its .ini file.
        const QList<ScanItem> stuck = chosen({"Device: Moved"});
        QCOMPARE(stuck.size(), 1);
        QCOMPARE(stuck.first().with, QStringList{avd("Moved.ini")});
        QVERIFY(QFile::setPermissions(avd(), QFile::ReadOwner | QFile::ExeOwner));
        const CleanResult failed = AppCleaners::clean(cleaner, stuck, CleanMethod::Delete);
        QVERIFY(QFile::setPermissions(avd(), QFile::ReadOwner | QFile::WriteOwner
                                                 | QFile::ExeOwner));
        QVERIFY(!failed.failures.isEmpty());
        QVERIFY(QFile::exists(avd("Moved.ini")));
#endif
    }

    void rustToolchainsAreSorted()
    {
        addToolchains();
        const RustupCleaner cleaner = rustup();
        QVERIFY(cleaner.hasData(path("rustup")));
        QVERIFY(!cleaner.hasData(path("src")));
        const ScanResult r = AppCleaners::scan(cleaner, path("rustup"), Toolchains);
        const QHash<QString, Verdict> expected{
            {toolchain("stable"), Verdict::Kept},   // the default
            {toolchain("1.90.0"), Verdict::Choice},
            {toolchain("1.91"), Verdict::Kept},     // set for a folder
            {toolchain("1.91.1"), Verdict::Choice}, // not the same as 1.91
            {toolchain("1.92.0"), Verdict::Choice}, // set for a deleted folder
            {toolchain("1.93.0"), Verdict::Kept},   // cargo ran not long ago
            {toolchain("nightly-2026-01-01"), Verdict::Choice},
            {"my-own", Verdict::Kept},
            {"-v", Verdict::Kept},
        };
        QCOMPARE(verdicts(r.findings), expected);
        QVERIFY(r.items.isEmpty());  // never without the user's choice
        for (const Finding &f : r.findings)
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
        QVERIFY(cleaner.find(path("rustup"), {}, {}).isEmpty());

        // Only rustup can delete one.
        const RustupCleaner without(path("rustup"), {path("no such program")}, {});
        for (const Finding &f : without.find(path("rustup"), Toolchains, {}))
            QCOMPARE(f.verdict, Verdict::Kept);
    }

    void unknownRustupSettingsKeepEveryToolchain()
    {
        addToolchains();
        const QString file = path("rustup/settings.toml");
        const auto choices = [&] {
            const QList<Finding> found = rustup().find(path("rustup"), Toolchains, {});
            return std::count_if(found.cbegin(), found.cend(), [](const Finding &f) {
                return f.verdict == Verdict::Choice;
            });
        };
        QCOMPARE(choices(), 4);
        const QByteArray start = "version = \"12\"\n";
        // Without a default, and with other settings.
        writeFile(file, "# a comment\n" + start + "auto_install = \"disable\"\nother = 1\n\n[more]\nx\n");
        QCOMPARE(choices(), 6);
        // A short name, and a path in single quotes.
        writeFile(file, start + "default_toolchain = '1.90.0'\n[overrides]\n'"
                            + path("src/App").toUtf8() + "' = 'nightly'\n");
        QCOMPARE(choices(), 4);
        for (const QByteArray &content :
             {QByteArray(), QByteArray("version = \"13\"\n"), QByteArray("version = 12\n"),
              start + "default_toolchain = stable\n", start + "default_toolchain = \"stable\n",
              start + "overrides = { }\n", start + "[overrides\n",
              start + "[overrides]\n\"/x\" = 1\n", start + "[overrides]\n/x = \"stable\"\n",
              start + "[overrides]\n\"/\\u00e9\" = \"stable\"\n", start + "broken\n",
              start + "\xff\n"}) {
            writeFile(file, content);
            QVERIFY2(choices() == 0, content.constData());
        }
        QVERIFY(QFile::remove(file));
        QCOMPARE(choices(), 0);
    }

    void rustToolchainsAreDeletedByRustup()
    {
        addToolchains();
        QList<QStringList> runs;
        bool deletes = true;
        Tool::Result answer{true, {}, {}};
        const QString program = QCoreApplication::applicationFilePath();
        const RustupCleaner cleaner(
            path("rustup"), {path("no such program"), program},
            [&](const QString &used, const QStringList &arguments) {
                runs.append(QStringList{used} + arguments);
                if (deletes)
                    QDir(path("rustup/toolchains/") + arguments.last()).removeRecursively();
                return answer;
            });
        const auto item = [this](const QString &name) {
            return ScanItem{path("rustup/toolchains/") + name, 10, "toolchain:" + name, {}};
        };
        const QString old = toolchain("1.90.0");
        CleanResult r = AppCleaners::clean(cleaner, {item(old)}, CleanMethod::Trash);
        QVERIFY(r.failures.isEmpty());
        QCOMPARE(r.freedBytes, 10);
        QCOMPARE(runs, (QList<QStringList>{{program, "toolchain", "uninstall", old}}));

        // Nothing that is not an installed toolchain reaches the program.
        runs.clear();
        for (const QString &name : {old, QString("-v"), QString("my-own"), QString(),
                                    "../toolchains/" + toolchain("1.91")})
            QCOMPARE(AppCleaners::clean(cleaner, {item(name)}, CleanMethod::Delete).failures.size(), 1);
        QVERIFY(!cleaner.removeByTool(toolchain("1.91.1"), nullptr));
        QVERIFY(runs.isEmpty());

        // It succeeds and deletes nothing, or fails.
        deletes = false;
        const QString other = toolchain("1.91.1");
        r = AppCleaners::clean(cleaner, {item(other)}, CleanMethod::Delete);
        QCOMPARE(r.failures.size(), 1);
        QCOMPARE(r.freedBytes, 0);
        answer = {false, {}, "made-up failure"};
        r = AppCleaners::clean(cleaner, {item(other)}, CleanMethod::Delete);
        QVERIFY(r.failures.value(0).contains("made-up failure"));
        QVERIFY(QFileInfo(path("rustup/toolchains/") + other).isDir());
    }

    void nodeVersionsAreSorted()
    {
        addNodeVersions();
        const NvmCleaner cleaner;
        QVERIFY(cleaner.hasData(path("nvm")));
        QVERIFY(!cleaner.hasData(path("src")));
        const ScanResult r = AppCleaners::scan(cleaner, path("nvm"), {"versions", "downloads"});
        const QHash<QString, Verdict> expected{
            {"Node.js 9.11.2", Verdict::Choice},
            {"Node.js 22.2.0", Verdict::Choice},
            {"Node.js 22.14.0", Verdict::Kept},  // the default, 22
            {"Node.js 24.1.0", Verdict::Kept},   // ran not long ago
            {"Download: node-v22.14.0-darwin-arm64", Verdict::Unused},
            {"Download: node-v20.1.0-darwin-arm64", Verdict::Kept},  // may still be installed
            {"Download: node-v20.2.0-darwin-arm64", Verdict::Unused},
            {"Download: node-v9.11.2", Verdict::Unused},  // source code
            {"Download: other", Verdict::Kept},
        };
        QCOMPARE(verdicts(r.findings), expected);
        for (const Finding &f : r.findings)
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
        // The packages that go with a version, without those that come with Node.js.
        QVERIFY(reason(r, "Node.js 9.11.2").contains("@scope/tool, typescript."));
        QVERIFY(!reason(r, "Node.js 9.11.2").contains("npm,"));
        QVERIFY(!reason(r, "Node.js 22.2.0").contains("packages"));

        QCOMPARE(cleaner.find(path("nvm"), {"versions"}, {}).size(), 4);
        QCOMPARE(cleaner.find(path("nvm"), {"downloads"}, {}).size(), 5);
        QVERIFY(cleaner.find(path("nvm"), {}, {}).isEmpty());
    }

    void nodeDefaultVersionIsFound()
    {
        addNodeVersions();
        writeFile(path("nvm/alias/work"), "lts/jod\n");
        writeFile(path("nvm/alias/lts/jod"), "v22.2.0\n");
        writeFile(path("nvm/alias/circle"), "round\n");
        writeFile(path("nvm/alias/round"), "circle\n");
        // What the default says, and the version it means: empty for none, "?" when not understood.
        for (const auto &[alias, version] :
             {std::pair{"22", "22.14.0"}, std::pair{"v22", "22.14.0"}, std::pair{"22.2", "22.2.0"},
              std::pair{"v22.14.0", "22.14.0"}, std::pair{"node", "24.1.0"},
              std::pair{"stable", "24.1.0"}, std::pair{"work", "22.2.0"},
              std::pair{"lts/jod", "22.2.0"}, std::pair{"2", ""}, std::pair{"20.1.0", ""},
              std::pair{"system", ""}, std::pair{"circle", "?"}, std::pair{"unknown", "?"},
              std::pair{"lts/-1", "?"}, std::pair{"../default", "?"}, std::pair{"", "?"},
              std::pair{"22\n24", "?"}}) {
            writeFile(path("nvm/alias/default"), QByteArray(alias) + "\n");
            QCOMPARE(defaultNode(), QString(version));
        }
#ifndef Q_OS_WIN
        // The newest release line with long support, in a file whose name Windows refuses.
        writeFile(path("nvm/alias/lts/*"), "lts/jod\n");
        writeFile(path("nvm/alias/default"), "lts/*\n");
        QCOMPARE(defaultNode(), "22.2.0");
        QVERIFY(QFile::link(path("nvm/versions/node/v9.11.2"), path("nvm/current")));
        QCOMPARE(verdicts(NvmCleaner().find(path("nvm"), {"versions"}, {})).value("Node.js 9.11.2",
                                                                                 Verdict::Unused),
                 Verdict::Kept);
#endif
        QVERIFY(QFile::remove(path("nvm/alias/default")));
        QCOMPARE(defaultNode(), "");
    }

    void aNodeVersionGoesWithItsAliases()
    {
        addNodeVersions();
        writeFile(path("nvm/alias/old"), "v9.11.2\n");
        writeFile(path("nvm/alias/near"), "9\n");
        writeFile(path("nvm/alias/lts/carbon"), "v9.11.2\n");
        const NvmCleaner cleaner;
        const ScanResult r = AppCleaners::scan(cleaner, path("nvm"), {"versions"});
        QVERIFY(r.items.isEmpty());  // never without the user's choice
        for (const Finding &f : r.findings) {
            if (f.name != "Node.js 9.11.2")
                continue;
            const CleanResult cleaned = AppCleaners::clean(
                cleaner, {ScanItem{f.path, f.bytes, f.toolId, f.with}}, CleanMethod::Delete);
            QVERIFY(cleaned.failures.isEmpty());
        }
        QVERIFY(!QFile::exists(path("nvm/versions/node/v9.11.2")));
        QVERIFY(!QFile::exists(path("nvm/alias/old")));
        // Not another alias, and not nvm's own list of releases.
        for (const char *kept : {"nvm/alias/near", "nvm/alias/lts/carbon", "nvm/alias/default",
                                 "nvm/versions/node/v22.2.0/bin/node"})
            QVERIFY2(QFile::exists(path(kept)), kept);
    }

    void gradleDataIsSorted()
    {
        addGradle();
        const GradleCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        QVERIFY(cleaner.hasData(path("gradle")));
        QVERIFY(!cleaner.hasData(path("src")));
        const ScanResult r = AppCleaners::scan(cleaner, path("gradle"), GradleParts);
        const QHash<QString, Verdict> expected{
            {"JDK: adoptium-17-aarch64-os_x.2", Verdict::Choice},
            {"JDK: adoptium-21-aarch64-os_x.2", Verdict::Kept},  // java ran not long ago
            {"JDK: azul-17-linux", Verdict::Choice},             // no folder around it
            {"JDK: unfinished", Verdict::Kept},
            {"JDK: empty", Verdict::Kept},
            {"Archive: OpenJDK17.tar.gz", Verdict::Unused},
            {"Archive: OpenJDK21.zip", Verdict::Kept},   // Gradle may still unpack it
            {"Archive: OpenJDK22.zip", Verdict::Kept},   // the lock is new
            {"Gradle 8.12", Verdict::Choice},
            {"Gradle 8.12 with source code", Verdict::Choice},
            {"Gradle 9.0-rc-1", Verdict::Choice},        // without caches
            {"Gradle 9.6.0", Verdict::Kept},             // its caches were used
            {"Gradle 9.7.0", Verdict::Kept},             // downloaded not long ago
            {"company-gradle", Verdict::Kept},
            {"Caches of Gradle 8.12", Verdict::Choice},
            {"Caches of Gradle 8.5", Verdict::Kept},     // a daemon started
            {"Caches of Gradle 9.6.0", Verdict::Kept},
        };
        QCOMPARE(verdicts(r.findings), expected);
        for (const Finding &f : r.findings)
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
        // Only the archive goes without the user's choice.
        QCOMPARE(r.items.size(), 1);
        QCOMPARE(r.items.first().path, path("gradle/jdks/OpenJDK17.tar.gz"));
        // It is a file, not a folder, and has a size, too.
        QVERIFY(r.cleanableBytes >= 100000);

        QCOMPARE(cleaner.find(path("gradle"), {"jdks"}, {}).size(), 8);
        QCOMPARE(cleaner.find(path("gradle"), {"versions"}, {}).size(), 9);
        QVERIFY(cleaner.find(path("gradle"), {}, {}).isEmpty());
    }

    void aRunningGradleKeepsItsVersion()
    {
        addGradle();
        for (FileLock::State state : {FileLock::State::Held, FileLock::State::Unknown}) {
            const GradleCleaner cleaner([state](const QString &) { return state; });
            for (const Finding &f : cleaner.find(path("gradle"), GradleParts, {})) {
                // The JDKs and this version have no lock file, so nothing holds it.
                const bool noLock = f.name.startsWith("JDK: ") || f.name == "Gradle 9.0-rc-1";
                QVERIFY2(noLock || f.verdict == Verdict::Kept, qPrintable(f.name));
                if (f.name.endsWith("Gradle 8.12"))
                    QCOMPARE(f.reason == "This version is running.", state == FileLock::State::Held);
            }
        }
        // Another version that runs changes nothing.
        const GradleCleaner other([](const QString &lock) {
            return lock.contains("9.6.0") ? FileLock::State::Held : FileLock::State::Free;
        });
        QCOMPARE(verdicts(other.find(path("gradle"), GradleParts, {})).value("Caches of Gradle 8.12"),
                 Verdict::Choice);
    }

    void gradleDataGoesWithItsLocks()
    {
        addGradle();
        const GradleCleaner cleaner([](const QString &) { return FileLock::State::Free; });
        const ScanResult r = AppCleaners::scan(cleaner, path("gradle"), GradleParts);
        QList<ScanItem> items;
        for (const Finding &f : r.findings) {
            if (f.verdict != Verdict::Kept)
                items.append(ScanItem{f.path, f.bytes, f.toolId, f.with});
        }
        QVERIFY(AppCleaners::clean(cleaner, items, CleanMethod::Delete).failures.isEmpty());
        for (const char *gone :
             {"jdks/OpenJDK17.tar.gz", "jdks/OpenJDK17.tar.gz.lock", "jdks/adoptium-17-aarch64-os_x.2",
              "jdks/adoptium-17-aarch64-os_x.2.reserved.lock", "wrapper/dists/gradle-8.12-bin",
              "caches/8.12"})
            QVERIFY2(!QFile::exists(path("gradle/") + gone), gone);
        for (const char *kept :
             {"jdks/OpenJDK21.zip", "jdks/adoptium-21-aarch64-os_x.2",
              "jdks/adoptium-21-aarch64-os_x.2.reserved.lock", "wrapper/dists/gradle-9.6.0-bin",
              "caches/9.6.0", "caches/modules-2/modules-2.lock", "gradle.properties"})
            QVERIFY2(QFile::exists(path("gradle/") + kept), kept);
    }

    void npxPackagesAreSorted()
    {
        addNpx();
        const NpxCleaner cleaner([] { return QByteArray("/bin/zsh HOME=/home/me\n"); });
        QVERIFY(cleaner.hasData(path("npm")));
        QVERIFY(!cleaner.hasData(path("src")));
        const ScanResult r = AppCleaners::scan(cleaner, path("npm"), NpxParts);
        const QHash<QString, Verdict> expected{
            {"old 1.0.0", Verdict::Unused},
            {"@scope/old 2.0.0", Verdict::Unused},
            {"asked 1.0.0", Verdict::Kept},            // npm asked the registry for it
            {"@scope/asked 1.0.0", Verdict::Kept},
            {"downloaded 1.0.0", Verdict::Kept},       // its folder is new
            {"ran 1.0.0", Verdict::Kept},              // its program was read
            {"asked 1.0.0, old 1.0.0", Verdict::Kept}, // one of the two was used
            {"elsewhere 1.0.0", Verdict::Choice},      // not from a registry
            {"0000000000000009", Verdict::Kept},       // no package.json
            {"other", Verdict::Kept},                  // not a name that npx gives
        };
        QCOMPARE(verdicts(r.findings), expected);
        for (const Finding &f : r.findings)
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
        QCOMPARE(r.items.size(), 2);
        QVERIFY(cleaner.find(path("npm"), {}, {}).isEmpty());

        QVERIFY(AppCleaners::clean(cleaner, r.items, CleanMethod::Delete).failures.isEmpty());
        QVERIFY(!QFile::exists(path("npm/_npx/0000000000000001")));
        QVERIFY(!QFile::exists(path("npm/_npx/0000000000000002")));
        QCOMPARE(AppCleaners::scan(cleaner, path("npm"), NpxParts).findings.size(), 8);
        QVERIFY(QFile::exists(npmIndexEntry("asked")));
    }

    void aRunningNpxPackageIsKept()
    {
        addNpx();
        // Its command line, or only the PATH of a program that it started.
        for (const char *line :
             {"node /home/me/.npm/_npx/0000000000000001/node_modules/.bin/old --serve\n",
              "server PATH=/home/me/.npm/_npx/0000000000000001/node_modules/.bin:/usr/bin\n"}) {
            const NpxCleaner cleaner([line] { return QByteArray(line); });
            const auto found = verdicts(cleaner.find(path("npm"), NpxParts, {}));
            QCOMPARE(found.value("old 1.0.0"), Verdict::Kept);
            QCOMPARE(found.value("@scope/old 2.0.0"), Verdict::Unused);
        }
        // Nothing goes when the programs cannot be listed.
        const NpxCleaner blind([] { return std::nullopt; });
        for (const Finding &f : blind.find(path("npm"), NpxParts, {}))
            QVERIFY2(f.verdict == Verdict::Kept, qPrintable(f.name));
    }

    // Without an entry, a package can have been used until npm's download cache was emptied.
    void anEmptiedNpmCacheKeepsNpxPackages()
    {
        addNpx();
        const NpxCleaner cleaner([] { return QByteArray("x"); });
        const auto old = [&] {
            return verdicts(cleaner.find(path("npm"), NpxParts, {})).value("old 1.0.0");
        };
        QCOMPARE(old(), Verdict::Unused);
        QVERIFY(QFile::remove(npmIndexEntry("old")));
        QCOMPARE(old(), Verdict::Kept);  // the index of this test was made today
        QVERIFY(QDir(path("npm/_cacache/index-v5")).removeRecursively());
        setAge(path("npm/_cacache"), 3);
        QCOMPARE(old(), Verdict::Kept);
        setAge(path("npm/_cacache"), 90);
        QCOMPARE(old(), Verdict::Unused);
        QVERIFY(QDir(path("npm/_cacache")).removeRecursively());
        setAge(path("npm"), 3);
        QCOMPARE(old(), Verdict::Kept);
    }

#ifdef Q_OS_MACOS
    void runningProgramsShowTheirEnvironment()
    {
        QProcess process;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(WaitingMark, "/made up/_npx/00000000000000aa/x");
        process.setProcessEnvironment(environment);
        // This test program, as macOS hides the environment of its own programs.
        process.start(QCoreApplication::applicationFilePath());
        QVERIFY(process.waitForStarted());
        const auto isListed = [] {
            const std::optional<QByteArray> programs = NpxCleaner::runningPrograms();
            return programs && programs->contains("/_npx/00000000000000aa/");
        };
        const bool listed = QTest::qWaitFor(isListed, 5000);
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished());
        QVERIFY(listed);
    }
#endif

    void vsCodeDataIsSorted()
    {
        addVsCode();
        const VsCodeCleaner cleaner = vsCode();
        QVERIFY(cleaner.hasData(path("Code")));
        QVERIFY(!cleaner.hasData(path("src")));
        const ScanResult r = AppCleaners::scan(cleaner, path("Code"), VsCodeParts);
        QVERIFY(r.error.isEmpty());
        const QHash<QString, Verdict> expected{
            {"Cache", Verdict::Unused},
            {"DawnCache", Verdict::Unused},
            {"CachedData", Verdict::Unused},
            {"CachedExtensionVSIXs", Verdict::Unused},
            {"Project: App", Verdict::Kept},
            {"Project: Gone app", Verdict::Choice},
            {"Project: gone.code-workspace", Verdict::Choice},
            {"Project: remote", Verdict::Kept},
            {"Project: share", Verdict::Kept},
            {storage(6), Verdict::Kept},  // broken
            {storage(7), Verdict::Kept},  // no workspace.json
            {storage(8), Verdict::Kept},  // another key beside the project
            {"Unfinished installation: ." + uuid(1), Verdict::Unused},
            {"Unfinished installation: ." + uuid(2), Verdict::Kept},
            {"Removed extension: a.removed-1.0.0", Verdict::Unused},
            {"Removed extension: .b.deleting-1.0.0.vsctmp", Verdict::Unused},
        };
        QCOMPARE(verdicts(r.findings), expected);
        for (const Finding &f : r.findings) {
            QVERIFY2(!f.reason.isEmpty(), qPrintable(f.name));
            QVERIFY(f.notice.isEmpty());
        }

        QCOMPARE(cleaner.find(path("Code"), {"caches"}, {}).size(), 4);
        QCOMPARE(cleaner.find(path("Code"), {"project-storage"}, {}).size(), 8);
        QCOMPARE(cleaner.find(path("Code"), {"extensions"}, {}).size(), 4);
    }

    void aRunningVsCodeKeepsEverything()
    {
        using State = ProcessAlive::State;
        addVsCode();
        // The content of code.lock, what its process does, and whether something can go.
        struct Case
        {
            QByteArray lock;
            State state;
            bool cleans;
        };
        for (const Case &c : {Case{"4321", State::Running, false}, Case{"4321", State::Unknown, false},
                              Case{"4321\n", State::Gone, true}, Case{"", State::Gone, false},
                              Case{"not a number", State::Gone, false}}) {
            writeFile(path("Code/code.lock"), c.lock);
            qint64 asked = 0;
            const VsCodeCleaner cleaner(
                [&](qint64 pid) {
                    asked = pid;
                    return c.state;
                },
                path("extensions"));
            const ScanResult r = AppCleaners::scan(cleaner, path("Code"), VsCodeParts);
            QCOMPARE(r.findings.size(), 16);
            QCOMPARE(!r.items.isEmpty(), c.cleans);
            QCOMPARE(asked, c.lock.startsWith("4321") ? 4321 : 0);
            for (const Finding &f : r.findings) {
                QVERIFY(c.cleans || f.verdict == Verdict::Kept);
                // Only a VS Code that is known to run is reported above the list.
                QCOMPARE(!f.notice.isEmpty(), c.lock == "4321" && c.state == State::Running);
            }
        }
    }

    void vsCodeKeepsExtensionsOfEveryProfile()
    {
        addVsCode();
        const QString removed = "Removed extension: a.removed-1.0.0";
        const auto found = [&] { return verdicts(vsCode().find(path("Code"), {"extensions"}, {})); };
        QCOMPARE(found().value(removed), Verdict::Unused);
        // Another profile still has it. An old entry has only the full path.
        const QString list = path("Code/User/profiles/abc/extensions.json");
        writeFile(list, json("[{'location': {'path': '/home/x/extensions/A.removed-1.0.0'}}]"));
        QVERIFY(!found().contains(removed));
        writeFile(list, json("[{'version': '1.0.0'}]"));
        QCOMPARE(found().value(removed), Verdict::Kept);
        writeFile(list, "[]");
        QCOMPARE(found().value(removed), Verdict::Unused);
        writeFile(path("extensions/extensions.json"), "broken");
        QCOMPARE(found().value(removed), Verdict::Kept);
    }

    void vsCodeOnAMissingDiskIsKept()
    {
#ifndef Q_OS_MACOS
        QSKIP("Only macOS has its disks in /Volumes.");
#endif
        addVsCode();
        addStorage(20, json("{'folder': 'file:///Volumes/dac%20no%20such%20disk/Away'}"));
        const auto found = verdicts(vsCode().find(path("Code"), {"project-storage"}, {}));
        QCOMPARE(found.value("Project: Away", Verdict::Unused), Verdict::Kept);
    }

    void cleaningReachesTheOtherFoldersOfAnApp()
    {
        addVsCode();
        const VsCodeCleaner cleaner = vsCode();
        const ScanResult r = AppCleaners::scan(cleaner, path("Code"), VsCodeParts);
        QCOMPARE(r.items.size(), 7);
        const CleanResult cleaned = AppCleaners::clean(cleaner, r.items, CleanMethod::Delete);
        QVERIFY(cleaned.failures.isEmpty());
        QVERIFY(!QFile::exists(path("Code/Cache")));
        QVERIFY(!QFile::exists(path("extensions/a.removed-1.0.0")));
        for (const char *kept :
             {"Code/User/settings.json", "Code/Backups/file", "extensions/a.used-1.0.0/file",
              "extensions/a.unlisted-1.0.0/file", "extensions/a.back-1.0.0/file",
              "extensions/extensions.json"})
            QVERIFY2(QFile::exists(path(kept)), kept);
        QVERIFY(QFile::exists(path("Code/User/workspaceStorage/" + storage(2))));

        // Without the extensions folder among the app's folders, nothing in it is found.
        class Closed : public VsCodeCleaner
        {
        public:
            using VsCodeCleaner::VsCodeCleaner;
            QStringList otherFolders() const override { return {}; }
        };
        const Closed closed([](qint64) { return ProcessAlive::State::Gone; }, path("extensions"));
        QVERIFY(!closed.find(path("Code"), {"extensions"}, {}).isEmpty());
        QVERIFY(AppCleaners::scan(closed, path("Code"), {"extensions"}).findings.isEmpty());
    }

    void processesAreSeen()
    {
        using State = ProcessAlive::State;
        QCOMPARE(ProcessAlive::state(QCoreApplication::applicationPid()), State::Running);
        QCOMPARE(ProcessAlive::state(0), State::Unknown);
        QCOMPARE(ProcessAlive::state(-1), State::Unknown);
        QCOMPARE(ProcessAlive::state(Q_INT64_C(1) << 40), State::Unknown);
        // Far above the ids that macOS and Linux give; on Windows ids are multiples of 4.
        QCOMPARE(ProcessAlive::state(2147483645), State::Gone);
    }

    void aFindingInsideOneThatGoesIsLeftOut()
    {
        // Verdict of the outer finding, and whether the inner one is listed.
        for (const auto &[verdict, listed] : {std::pair{Verdict::Kept, true},
                                              std::pair{Verdict::Choice, false},
                                              std::pair{Verdict::Unused, false}}) {
            NestedCleaner cleaner;
            cleaner.outer = verdict;
            const ScanResult r = AppCleaners::scan(cleaner, root(), {});
            QCOMPARE(r.findings.size(), listed ? 2 : 1);
            QCOMPARE(r.totalBytes, Scanner::diskSize(root() + "/Xcode"));
        }
    }

    void fileLocksAreSeen()
    {
        QCOMPARE(FileLock::state(path("no such file")), FileLock::State::Unknown);
#ifdef Q_OS_MACOS
        const QString file = path("app.lock");
        writeFile(file, {});
        QCOMPARE(FileLock::state(file), FileLock::State::Free);
        const int fd = open(QFile::encodeName(file).constData(), O_RDWR);
        QVERIFY(fd >= 0);
        QCOMPARE(flock(fd, LOCK_EX | LOCK_NB), 0);
        QCOMPARE(FileLock::state(file), FileLock::State::Held);
        // Asking did not release it.
        QCOMPARE(FileLock::state(file), FileLock::State::Held);
        close(fd);
        QCOMPARE(FileLock::state(file), FileLock::State::Free);
#endif
    }

    void cleaningDeletesOnlyWhatIsUnusedOrChosen()
    {
        Store store(path("data.json"));
        store.setAutoSave(false);
        QVERIFY(store.load());
        Monitor monitor(&store);
        monitor.setVolumesForDisplay({});
        Folder f;
        f.kind = Folder::Kind::App;
        f.app = QStringLiteral("xcode");
        f.parts = DerivedData;
        f.path = root();
        f.groupId = store.groups().first().id;
        const QUuid id = store.addFolder(f);
        QTRY_VERIFY(monitor.result(id).valid && !monitor.isBusy());

        QSignalSpy cleaned(&monitor, &Monitor::cleaned);
        // Cleaning listed items never deletes one that is the user's choice.
        monitor.cleanItems(id, {derived("Gone" + Hash), derived("Old" + Hash)},
                           CleanMethod::Delete);
        QTRY_COMPARE(cleaned.size(), 1);
        QVERIFY(QFile::exists(derived("Old" + Hash)));
        QVERIFY(!QFile::exists(derived("Gone" + Hash)));
        QCOMPARE(remaining().size(), 6);
        QCOMPARE(monitor.result(id).cleanableBytes, 0);
        QCOMPARE(monitor.result(id).findings.size(), 6);

        // A kept path and one outside the folder stay, even when asked for.
        monitor.cleanChosen(id,
                            {derived("Old" + Hash), derived("Recent" + Hash), path("src")},
                            CleanMethod::Delete);
        QTRY_COMPARE(cleaned.size(), 2);
        QVERIFY(!QFile::exists(derived("Old" + Hash)));
        QVERIFY(QFile::exists(derived("Recent" + Hash)));
        QVERIFY(QFile::exists(path("src/App/App.xcodeproj")));
        QCOMPARE(remaining().size(), 5);
    }

private:
    QString path(const QString &relative) const { return m_dir->filePath(relative); }
    QString root() const { return path("Developer"); }
    QString avd(const QString &relative = {}) const
    {
        return path("android/avd") + (relative.isEmpty() ? QString() : '/' + relative);
    }
    QString derived(const QString &relative) const
    {
        return root() + QStringLiteral("/Xcode/DerivedData/") + relative;
    }
    QStringList remaining() const
    {
        return QDir(derived({})).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
    }

    ScanResult scan() const { return AppCleaners::scan("xcode", root(), DerivedData); }

    static Verdict verdict(const ScanResult &r, const QString &name)
    {
        for (const Finding &f : r.findings) {
            if (f.name == name)
                return f.verdict;
        }
        qFatal("no finding %s", qPrintable(name));
    }

    static void writeFile(const QString &path, const QByteArray &data)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile f(path);
        QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path));
        QCOMPARE(f.write(data), data.size());
    }

    static QHash<QString, Verdict> verdicts(const QList<Finding> &findings)
    {
        QHash<QString, Verdict> result;
        for (const Finding &f : findings)
            result.insert(f.name, f.verdict);
        return result;
    }

    static QByteArray plist(const QByteArray &content)
    {
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist>\n"
               "<plist version=\"1.0\"><dict>" + content + "</dict></plist>\n";
    }

    static QString shortDate(int year, int month, int day)
    {
        return QLocale().toString(QDate(year, month, day), QLocale::ShortFormat);
    }

    static QString reason(const ScanResult &r, const QString &name)
    {
        for (const Finding &f : r.findings) {
            if (f.name == name)
                return f.reason;
        }
        return {};
    }

    // Fills `simctl`, makes the folders of its simulators, and returns a runner for it.
    XcodeCleaner::SimctlRunner addSimulators(FakeSimctl &simctl)
    {
        simctl.addDevice("iOS-27-0", 1, "Running", "Booted", daysAgo(90));
        simctl.addDevice("iOS-27-0", 2, "Recent", "Shutdown", daysAgo(3));
        simctl.addDevice("iOS-27-0", 3, "Old", "Shutdown", daysAgo(90));
        simctl.addDevice("iOS-26-1", 4, "Fresh", "Shutdown", {});
        simctl.addDevice("iOS-18-0", 5, "No runtime", "Shutdown", daysAgo(90), false);
        for (int n = 1; n <= 5; ++n)
            writeFile(root() + "/CoreSimulator/Devices/" + uuid(n) + "/data/file", "x");
        simctl.addDevice("iOS-27-0", 6, "Of another folder", "Shutdown", daysAgo(90));
        simctl.addRuntime("iOS-27-0", 11, daysAgo(90));
        simctl.addRuntime("iOS-26-1", 12, daysAgo(90));
        simctl.addRuntime("watchOS-26-0", 13, daysAgo(3));
        simctl.addRuntime("tvOS-26-0", 14, daysAgo(90), "Deleting");
        simctl.addRuntime("xrOS-26-0", 15, daysAgo(90), "Ready", false);
        return [&simctl](const QStringList &arguments) { return simctl.run(arguments); };
    }

    // A virtual device, last used so many days ago.
    void addDevice(const QString &name, int daysAgo, bool started, const QByteArray &config = {})
    {
        const QString folder = avd(name + ".avd/");
        QStringList files{"config.ini"};
        writeFile(folder + "config.ini", "avd.ini.encoding=UTF-8\n" + config);
        if (started) {
            files += {"hardware-qemu.ini", "userdata-qemu.img.qcow2"};
            writeFile(folder + "hardware-qemu.ini", "x");
            writeFile(folder + "userdata-qemu.img.qcow2", QByteArray(9000, 'x'));
            writeFile(folder + "multiinstance.lock", {});
        }
        for (const QString &file : std::as_const(files)) {
            QFile f(folder + file);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(QDateTime::currentDateTime().addDays(-daysAgo),
                                  QFileDevice::FileModificationTime));
        }
    }

    void addIni(const QString &name, const QString &folder, const QString &relative)
    {
        writeFile(avd(name + ".ini"), "avd.ini.encoding=UTF-8\npath=" + folder.toUtf8()
                                          + "\npath.rel=" + relative.toUtf8() + "\n");
    }

    void addDevices()
    {
        addDevice("Phone", 3, true, "avd.ini.displayname = My phone\n");
        addIni("Phone", avd("Phone.avd"), "avd/Phone.avd");
        writeFile(avd("Phone.avd/snapshots/default_boot/ram.bin"), QByteArray(20000, 'x'));
        writeFile(avd("Phone.avd/snapshots/before/ram.bin"), QByteArray(20000, 'x'));
        writeFile(avd("Phone.avd/snapshots/failed/snapshot.pb"), "x");  // saved nothing
        addDevice("Old", 90, true);
        addIni("Old", avd("Old.avd"), "avd/Old.avd");
        writeFile(avd("Old.avd/snapshots/default_boot/ram.bin"), "x");
        addDevice("New", 3, false);
        addIni("New", avd("New.avd"), "avd/New.avd");
        // Found only by its relative path, as after a move of the whole folder.
        addDevice("Moved", 90, false);
        addIni("Moved", path("before the move/Moved.avd"), "avd/Moved.avd");
        addDevice("Orphan", 90, true);
        addDevice("Fresh", 3, false);
        addIni("Gone", avd("Gone.avd"), "avd/Gone.avd");
    }

    // JSON written with single quotes. moc does not see the class in a file with raw strings.
    static QByteArray json(const char *text) { return QByteArray(text).replace('\'', '"'); }

    void addNodeVersion(const QString &version, int age)
    {
        const QString folder = path("nvm/versions/node/") + version;
        writeFile(folder + "/bin/node", "x");
        writeFile(folder + "/lib/node_modules/npm/package.json", "x");
        writeFile(folder + "/lib/node_modules/corepack/package.json", "x");
        QFile f(folder + "/bin/node");
        QVERIFY(f.open(QIODevice::ReadWrite));
        QVERIFY(f.setFileTime(QDateTime::currentDateTime().addDays(-age),
                              QFileDevice::FileAccessTime));
        setAge(folder, 400);
    }

    void addNodeVersions()
    {
        addNodeVersion("v9.11.2", 90);
        addNodeVersion("v22.2.0", 90);
        addNodeVersion("v22.14.0", 90);
        addNodeVersion("v24.1.0", 3);
        const QString packages = path("nvm/versions/node/v9.11.2/lib/node_modules/");
        writeFile(packages + "typescript/package.json", "x");
        writeFile(packages + "@scope/tool/package.json", "x");
        writeFile(path("nvm/alias/default"), "22\n");
        for (const auto &[name, age] :
             {std::pair{"bin/node-v22.14.0-darwin-arm64", 3}, std::pair{"bin/node-v20.1.0-darwin-arm64", 3},
              std::pair{"bin/node-v20.2.0-darwin-arm64", 90}, std::pair{"src/node-v9.11.2", 90},
              std::pair{"bin/other", 90}}) {
            writeFile(path("nvm/.cache/") + name + "/archive.tar.xz", "x");
            setAge(path("nvm/.cache/") + name, age);
        }
    }

    // The version that nvm's default means: the one that is kept beside those used not long ago.
    // Empty for none, and "?" when it is not understood and every version is kept.
    QString defaultNode() const
    {
        const QList<Finding> found = NvmCleaner().find(path("nvm"), {"versions"}, {});
        QStringList kept;
        for (const Finding &f : found) {
            if (f.reason == "The default version.")
                return f.name.section(' ', 1);
            if (f.verdict == Verdict::Kept)
                kept.append(f.name);
        }
        return kept.size() == found.size() ? QStringLiteral("?") : QString();
    }

    // A file and its folder, last changed so many days ago.
    void addOldFile(const QString &file, int age)
    {
        writeFile(file, "x");
        setAge(file, age);
        setAge(QFileInfo(file).path(), age);
    }

    // A JDK as Gradle unpacks it, with its java program at `program`, last run so many days ago.
    void addJdk(const QString &name, const QString &program, int age)
    {
        const QString folder = path("gradle/jdks/") + name;
        writeFile(folder + "/provisioned.ok", {});
        writeFile(folder + program, "x");
        QFile f(folder + program);
        QVERIFY(f.open(QIODevice::ReadWrite));
        const QDateTime now = QDateTime::currentDateTime();
        QVERIFY(f.setFileTime(now.addDays(-400), QFileDevice::FileModificationTime));
        QVERIFY(f.setFileTime(now.addDays(-age), QFileDevice::FileAccessTime));
        f.close();
        writeFile(folder + ".reserved.lock", "x");
        setAge(folder, 400);
    }

    void addGradle()
    {
        addJdk("adoptium-17-aarch64-os_x.2", "/jdk-17/Contents/Home/bin/java", 90);
        addJdk("adoptium-21-aarch64-os_x.2", "/jdk-21/Contents/Home/bin/java", 3);
        addJdk("azul-17-linux", "/bin/java", 90);
        const QString jdks = path("gradle/jdks/");
        addOldFile(jdks + "unfinished/jdk-17/bin/java", 90);
        addOldFile(jdks + "empty/provisioned.ok", 90);
        for (const auto &[name, age, lockAge] :
             {std::tuple{"OpenJDK17.tar.gz", 90, 90}, std::tuple{"OpenJDK21.zip", 3, 3},
              std::tuple{"OpenJDK22.zip", 90, 3}}) {
            writeFile(jdks + name, QByteArray(100000, 'x'));
            setAge(jdks + name, age);
            writeFile(jdks + name + ".lock", "x");
            setAge(jdks + name + ".lock", lockAge);
        }

        for (const auto &[name, age] :
             {std::pair{"gradle-8.12-bin", 90}, std::pair{"gradle-8.12-all", 90},
              std::pair{"gradle-9.0-rc-1-bin", 90}, std::pair{"gradle-9.6.0-bin", 90},
              std::pair{"gradle-9.7.0-bin", 3}, std::pair{"company-gradle", 90}}) {
            const QString folder = path("gradle/wrapper/dists/") + name;
            writeFile(folder + "/0123456789abcdef/gradle.zip.ok", {});
            setAge(folder, age);
        }
        for (const auto &[version, age] :
             {std::pair{"8.12", 90}, std::pair{"8.5", 90}, std::pair{"9.6.0", 3}}) {
            const QString folder = path("gradle/caches/") + version;
            addOldFile(folder + "/fileHashes/fileHashes.lock", age);
            setAge(folder, 90);
        }
        addOldFile(path("gradle/daemon/8.5/registry.bin.lock"), 3);
        // What every version shares, and the user's settings.
        addOldFile(path("gradle/caches/modules-2/modules-2.lock"), 90);
        addOldFile(path("gradle/caches/jars-9/jars-9.lock"), 90);
        writeFile(path("gradle/gradle.properties"), "x");
    }

    // The entry that npm writes when it asks its registry for a package.
    QString npmIndexEntry(const QString &package) const
    {
        // Worked out with `shasum`, so that the cleaner's own way is tested.
        static const QHash<QString, QString> hashes{
            {"old",
             "d0/13/0a3f69e4db58923dad39a74e1965828373c9e30bde109fae2b3cc51e6840"},
            {"@scope/old",
             "a9/b6/f69f924c0687bd60b1739287259eebc3310090c1f5334dfec84fd3b0b054"},
            {"asked",
             "c0/34/c5620eb5e1bd2bdee20bb8054c203a0e147b16646f34e0d2d45c76cc4f8f"},
            {"@scope/asked",
             "86/01/1f2a1b78671b04c7cf5562425b0bab4c1f8d5e45699d52f03763aa06988b"},
            {"downloaded",
             "0d/ca/d644b1e8cdf8dcdcdce3c823c165810879bf229c58189353435fa2d38054"},
            {"ran",
             "fb/94/7c84f75a3f40902a0d1a4c478d27d5f6bbb355523836125b85616f56eb90"},
        };
        return path("npm/_cacache/index-v5/") + hashes.value(package);
    }

    // What npx makes for a request: its folder, last changed so many days ago, with the packages.
    void addNpxFolder(const QString &key, const QStringList &packages, int age, int readAge = 90,
                      const QString &registry = QStringLiteral("https://registry.npmjs.org/%1/-/x.tgz"))
    {
        const QString folder = path("npm/_npx/") + key;
        QJsonObject wanted;
        QJsonObject installed;
        for (const QString &package : packages) {
            wanted.insert(package, "^1.0.0");
            installed.insert("node_modules/" + package,
                             QJsonObject{{"version", package == "@scope/old" ? "2.0.0" : "1.0.0"},
                                         {"resolved", registry.contains("%1") ? registry.arg(package)
                                                                              : registry}});
        }
        const QString program = folder + "/node_modules/.bin/tool";
        writeFile(program, "x");
        QFile f(program);
        QVERIFY(f.open(QIODevice::ReadWrite));
        const QDateTime now = QDateTime::currentDateTime();
        QVERIFY(f.setFileTime(now.addDays(-400), QFileDevice::FileModificationTime));
        QVERIFY(f.setFileTime(now.addDays(-readAge), QFileDevice::FileAccessTime));
        f.close();
        const QString list = folder + "/node_modules/.package-lock.json";
        writeFile(list, QJsonDocument(QJsonObject{{"packages", installed}}).toJson());
        setAge(list, age);
        writeFile(folder + "/package.json",
                  QJsonDocument(QJsonObject{{"dependencies", wanted}}).toJson());
        setAge(folder, age);
    }

    void addNpx()
    {
        addNpxFolder("0000000000000001", {"old"}, 90);
        addNpxFolder("0000000000000002", {"@scope/old"}, 90);
        addNpxFolder("0000000000000003", {"asked"}, 90);
        addNpxFolder("0000000000000004", {"@scope/asked"}, 90);
        addNpxFolder("0000000000000005", {"downloaded"}, 3);
        addNpxFolder("0000000000000006", {"ran"}, 90, 3);
        addNpxFolder("0000000000000007", {"old", "asked"}, 90);
        addNpxFolder("0000000000000008", {"elsewhere"}, 90, 90,
                     QStringLiteral("git+ssh://git@git.example/elsewhere.git#1234"));
        addOldFile(path("npm/_npx/0000000000000009/node_modules/x"), 90);
        setAge(path("npm/_npx/0000000000000009"), 90);
        addNpxFolder("other", {"old"}, 90);
        for (const auto &[package, age] :
             {std::pair{"old", 60}, std::pair{"@scope/old", 60}, std::pair{"asked", 3},
              std::pair{"@scope/asked", 3}, std::pair{"downloaded", 60}, std::pair{"ran", 60}}) {
            writeFile(npmIndexEntry(package), "x");
            setAge(npmIndexEntry(package), age);
        }
    }

    static QString toolchain(const QString &channel) { return channel + "-aarch64-apple-darwin"; }

    // Last used so many days ago: rustc first, and cargo.
    void addToolchain(const QString &name, int rustcAge, int cargoAge)
    {
        const QString folder = path("rustup/toolchains/") + name;
        for (const auto &[program, age] : {std::pair{"rustc", rustcAge}, std::pair{"cargo", cargoAge}}) {
            const QString file = folder + "/bin/" + program;
            writeFile(file, "x");
            QFile f(file);
            QVERIFY(f.open(QIODevice::ReadWrite));
            const QDateTime now = QDateTime::currentDateTime();
            QVERIFY(f.setFileTime(now.addDays(-400), QFileDevice::FileModificationTime));
            QVERIFY(f.setFileTime(now.addDays(-age), QFileDevice::FileAccessTime));
        }
        setAge(folder, 400);
    }

    RustupCleaner rustup() const
    {
        return RustupCleaner(path("rustup"), {QCoreApplication::applicationFilePath()}, {});
    }

    void addToolchains()
    {
        for (const char *channel : {"stable", "1.90.0", "1.91", "1.91.1", "1.92.0", "nightly-2026-01-01"})
            addToolchain(toolchain(channel), 90, 90);
        addToolchain(toolchain("1.93.0"), 90, 3);
        addToolchain("my-own", 90, 90);
        addToolchain("-v", 90, 90);
        writeFile(path("rustup/settings.toml"),
                  "version = \"12\"\ndefault_toolchain = \"" + toolchain("stable").toUtf8()
                      + "\"\nprofile = \"default\"\n\n[overrides]\n\"" + path("src/App").toUtf8()
                      + "\" = \"" + toolchain("1.91").toUtf8() + "\"\n\"" + path("src/Gone").toUtf8()
                      + "\" = \"" + toolchain("1.92.0").toUtf8() + "\"\n");
    }

    // The name of made-up project storage number `n`.
    static QString storage(int n) { return QStringLiteral("%1").arg(n, 32, 16, QLatin1Char('0')); }

    void addStorage(int n, const QByteArray &workspace)
    {
        const QString folder = path("Code/User/workspaceStorage/") + storage(n);
        writeFile(folder + "/state.vscdb", "x");
        if (!workspace.isEmpty())
            writeFile(folder + "/workspace.json", workspace);
    }

    VsCodeCleaner vsCode() const
    {
        return VsCodeCleaner([](qint64) { return ProcessAlive::State::Gone; }, path("extensions"));
    }

    void addVsCode()
    {
        const auto uri = [this](const QString &project) {
            return QUrl::fromLocalFile(path(project)).toEncoded();
        };
        for (const char *file : {"Cache/data", "DawnCache/data", "CachedData/abc/data",
                                 "CachedExtensionVSIXs/a.used-1.0.0", "Local Storage/data",
                                 "Backups/file", "User/settings.json",
                                 "User/workspaceStorage/ext-dev/state.vscdb"})
            writeFile(path("Code/") + file, "x");
        QVERIFY(QDir().mkpath(path("Code/GPUCache")));  // empty: not worth listing
        addStorage(1, "{\"folder\": \"" + uri("src/App") + "\"}");
        addStorage(2, "{\"folder\": \"" + uri("src/Gone app") + "\"}");
        addStorage(3, "{\"workspace\": \"" + uri("src/gone.code-workspace") + "\"}");
        addStorage(4, json("{'folder': 'vscode-remote://ssh-remote%2Bhost/home/x/remote'}"));
        addStorage(5, json("{'folder': 'file://server/x/share'}"));
        addStorage(6, "{\"folder\": ");
        addStorage(7, {});
        addStorage(8, "{\"folder\": \"" + uri("src/Gone app") + "\", \"other\": 1}");

        const QString extensions = path("extensions/");
        for (const QString &name :
             {QStringLiteral("a.used-1.0.0"), QStringLiteral("a.unlisted-1.0.0"),
              QStringLiteral("a.back-1.0.0"), QStringLiteral("a.removed-1.0.0"),
              QStringLiteral(".b.deleting-1.0.0.vsctmp"), '.' + uuid(1), '.' + uuid(2)})
            writeFile(extensions + name + "/file", "x");
        setAge(extensions + '.' + uuid(1), 90);
        // "a.back" was removed and then installed again.
        writeFile(extensions + "extensions.json",
                  json("[{'relativeLocation': 'a.used-1.0.0'}, {'relativeLocation': 'a.back-1.0.0'}]"));
        writeFile(extensions + ".obsolete",
                  json("{'a.removed-1.0.0': true, 'a.back-1.0.0': true, 'a.long-gone-1.0.0': true, "
                       "'a.unlisted-1.0.0': false}"));
    }

    // Makes a folder look last changed so many days ago.
    static void setAge(const QString &folder, int daysAgo)
    {
        const auto when = std::filesystem::file_time_type::clock::now()
                          - std::chrono::hours(24 * daysAgo);
        std::error_code error;
        std::filesystem::last_write_time(folder.toStdU16String(), when, error);
        QVERIFY2(!error, error.message().c_str());
    }

    void addProfile(const QString &name, bool sessions)
    {
        const QString profile = path("Support/") + name;
        writeFile(profile + "/claude_desktop_config.json", "{}");
        writeFile(profile + "/running-app.lock", {});
        writeFile(profile + "/Cache.noindex/data", "x");
        QVERIFY(QDir().mkpath(profile + "/GPUCache"));  // empty: not worth listing
        writeFile(profile + "/Partitions/preview/Code Cache/data", "x");
        writeFile(profile + "/Local Storage/data", "x");
        writeFile(profile + "/vm_bundles/claudevm.bundle/rootfs.img", "x");
        const QString account = profile + "/local-agent-mode-sessions/account/organization";
        writeFile(account + "/scheduled-tasks.json", "{}");
        if (sessions)
            writeFile(account + "/agent/local_1/audit.jsonl", "x");
    }

    void addProject(const QString &name, const QString &project, int daysAgo)
    {
        const QString folder = derived(name + Hash);
        writeFile(folder + "/Build/out.o", QByteArray(1000, 'x'));
        const QString used =
            QDateTime::currentDateTimeUtc().addDays(-daysAgo).toString(Qt::ISODate);
        writeFile(folder + "/info.plist",
                  QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                 "<!DOCTYPE plist>\n<plist version=\"1.0\">\n<dict>\n"
                                 "\t<key>LastAccessedDate</key>\n\t<date>%1</date>\n"
                                 "\t<key>WorkspacePath</key>\n\t<string>%2</string>\n"
                                 "</dict>\n</plist>\n")
                      .arg(used, project.toHtmlEscaped())
                      .toUtf8());
    }

    std::unique_ptr<QTemporaryDir> m_dir;
};

int main(int argc, char *argv[])
{
    if (qEnvironmentVariableIsSet(WaitingMark.toLatin1().constData())) {
        while (std::getchar() != EOF) { }
        return 0;
    }
    QCoreApplication app(argc, argv);
    TestAppCleaner test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_appcleaner.moc"
