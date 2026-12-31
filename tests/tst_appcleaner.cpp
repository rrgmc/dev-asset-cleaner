#include "clean/AndroidCleaner.h"
#include "clean/AppCleaner.h"
#include "clean/ClaudeCleaner.h"
#include "clean/Monitor.h"
#include "clean/XcodeCleaner.h"
#include "model/Store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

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
        monitor.cleanAll(CleanMethod::Delete);
        QTRY_COMPARE(cleaned.size(), 1);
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

QTEST_GUILESS_MAIN(TestAppCleaner)
#include "tst_appcleaner.moc"
