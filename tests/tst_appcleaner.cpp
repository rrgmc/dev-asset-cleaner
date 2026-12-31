#include "clean/AppCleaner.h"
#include "clean/Monitor.h"
#include "model/Store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using AppCleaners::Presence;

namespace {
const QString Hash = QStringLiteral("-abcdefghijklmnopqrstuvwxyzab");  // 28 letters
const QStringList DerivedData{QStringLiteral("derived-data")};
} // namespace

// Builds an Xcode data folder in a temporary folder and cleans it.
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
