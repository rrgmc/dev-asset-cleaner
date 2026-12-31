#include "clean/Scanner.h"
#include "clean/SystemFolders.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

namespace {

void writeFile(const QString &path, int bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path));
    f.write(QByteArray(bytes, 'x'));
}

const CleanerType &builtIn(const char *id)
{
    for (const CleanerType &t : BuiltInTypes::all()) {
        if (t.id == QLatin1String(id))
            return t;
    }
    qFatal("no built-in type %s", id);
}

QStringList relativePaths(const QString &base, const QList<ScanItem> &items)
{
    QStringList paths;
    for (const ScanItem &item : items)
        paths.append(QDir(base).relativeFilePath(item.path));
    paths.sort();
    return paths;
}

} // namespace

class TestScanner : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        // A folder of projects in several languages.
        writeFile(path("rustproj/Cargo.toml"), 10);
        writeFile(path("rustproj/src/main.rs"), 20);
        writeFile(path("rustproj/target/debug/app"), 1000);
        writeFile(path("rustproj/target/debug/deps/lib.rlib"), 500);
        writeFile(path("other/target/keep.txt"), 40);  // no Cargo.toml: not Rust
        writeFile(path("web/package.json"), 5);
        writeFile(path("web/node_modules/a/index.js"), 300);
        writeFile(path("web/node_modules/a/node_modules/b/index.js"), 70);
        writeFile(path("deep/er/cmake/CMakeLists.txt"), 3);
        writeFile(path("deep/er/cmake/cmake-build-debug/out.o"), 200);
    }

    void cleanup()
    {
        // Read-only folders left by a failed test would stop QTemporaryDir from removing them.
        Scanner::removeTree(m_dir->path());
        m_dir.reset();
    }

    void watchedFoldersCountDiskSpace()
    {
        // A sparse file, as disk images are: large, with next to nothing on the disk.
        QVERIFY(QDir().mkpath(path("images")));
        QFile image(path("images/disk.img"));
        QVERIFY(image.open(QIODevice::WriteOnly));
        QVERIFY(image.resize(64 * 1024 * 1024));
        image.close();
        const ScanResult r = Scanner::scanWatched(path("images"));
        QVERIFY(r.valid);
        QVERIFY(r.items.isEmpty());
        QCOMPARE(r.cleanableBytes, 0);
#ifdef Q_OS_UNIX
        // NTFS makes a file sparse only when asked to.
        QVERIFY(r.totalBytes < 1024 * 1024);
#endif
        QVERIFY(!Scanner::scanWatched(path("nope")).error.isEmpty());
    }

    void rulesFindOnlyMatchingFolders()
    {
        const ScanResult r = Scanner::scan(m_dir->path(), {builtIn("rust")});
        QVERIFY(r.valid);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(relativePaths(m_dir->path(), r.items), QStringList{QStringLiteral("rustproj/target")});
        QCOMPARE(r.cleanableBytes, 1500);
        QCOMPARE(r.totalBytes, 10 + 20 + 1500 + 40 + 5 + 300 + 70 + 3 + 200);
    }

    void severalTypesAndNestedMatches()
    {
        const ScanResult r =
            Scanner::scan(m_dir->path(), {builtIn("rust"), builtIn("node"), builtIn("cpp")});
        // A match is not searched further: the nested node_modules is part of the outer one.
        QCOMPARE(relativePaths(m_dir->path(), r.items),
                 (QStringList{QStringLiteral("deep/er/cmake/cmake-build-debug"),
                              QStringLiteral("rustproj/target"), QStringLiteral("web/node_modules")}));
        QCOMPARE(r.cleanableBytes, 1500 + 370 + 200);
        // Largest first.
        QCOMPARE(r.items.first().bytes, 1500);
    }

    void subfoldersAddUpToTheScan()
    {
        // A project at the top level too: its target folder is itself a first-level subfolder.
        writeFile(path("Cargo.toml"), 1);
        writeFile(path("target/out"), 9);
        const QList<CleanerType> types{builtIn("rust"), builtIn("node"), builtIn("cpp")};
        const ScanResult whole = Scanner::scan(m_dir->path(), types);

        QList<ScanItem> items;
        qint64 cleanable = 0;
        qint64 total = 1;  // Cargo.toml, a file at the top level
        for (const QString &name :
             QDir(m_dir->path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const ScanResult r = Scanner::scanSubfolder(m_dir->path(), name, types);
            QVERIFY(r.valid);
            QVERIFY(r.error.isEmpty());
            items += r.items;
            cleanable += r.cleanableBytes;
            total += r.totalBytes;
        }
        QCOMPARE(relativePaths(m_dir->path(), items), relativePaths(m_dir->path(), whole.items));
        QCOMPARE(cleanable, whole.cleanableBytes);
        QCOMPARE(total, whole.totalBytes);

        const ScanResult target = Scanner::scanSubfolder(m_dir->path(), QStringLiteral("target"), types);
        QCOMPARE(relativePaths(m_dir->path(), target.items), QStringList{QStringLiteral("target")});
        QCOMPARE(target.cleanableBytes, 9);
        // A subfolder that no rule matches, at any depth, has nothing to clean.
        const ScanResult other = Scanner::scanSubfolder(path("rustproj"), QStringLiteral("src"), types);
        QCOMPARE(other.cleanableBytes, 0);
        QCOMPARE(other.totalBytes, 20);
        QVERIFY(!Scanner::scanSubfolder(m_dir->path(), QStringLiteral("nope"), types).error.isEmpty());
    }

    void markersUseWildcards()
    {
        CleanerType t;
        t.rules = {CleanRule{QStringLiteral("TARGET"), {QStringLiteral("*.toml")}}};
        const ScanResult r = Scanner::scan(m_dir->path(), {t});
        QCOMPARE(relativePaths(m_dir->path(), r.items), QStringList{QStringLiteral("rustproj/target")});
    }

    void wholeFolderTakesEverything()
    {
        const ScanResult r = Scanner::scanWhole(path("web"));
        QCOMPARE(relativePaths(path("web"), r.items),
                 (QStringList{QStringLiteral("node_modules"), QStringLiteral("package.json")}));
        QCOMPARE(r.cleanableBytes, 375);
        QCOMPARE(r.totalBytes, 375);
    }

    void wholeSubfolderIsOneItem()
    {
        const ScanResult r = Scanner::scanWholeSubfolder(m_dir->path(), QStringLiteral("rustproj"));
        QVERIFY(r.valid);
        QCOMPARE(relativePaths(m_dir->path(), r.items), QStringList{QStringLiteral("rustproj")});
        QCOMPARE(r.cleanableBytes, 1530);
        QCOMPARE(r.totalBytes, 1530);
        QVERIFY(!Scanner::scanWholeSubfolder(m_dir->path(), QStringLiteral("nope")).error.isEmpty());
#ifdef Q_OS_UNIX
        // A link is not followed, so there is nothing to clean in it.
        QVERIFY(QFile::link(path("web"), path("link")));
        const ScanResult link = Scanner::scanWholeSubfolder(m_dir->path(), QStringLiteral("link"));
        QVERIFY(link.items.isEmpty());
        QCOMPARE(link.cleanableBytes, 0);
#endif
    }

    void excludedFoldersAreSkipped()
    {
        // Rules: the excluded project is sized but not searched. Names ignore case.
        const ScanResult r = Scanner::scan(m_dir->path(), {builtIn("rust"), builtIn("node")}, {},
                                           {QStringLiteral("RustProj")});
        QCOMPARE(relativePaths(m_dir->path(), r.items), QStringList{QStringLiteral("web/node_modules")});
        QCOMPARE(r.cleanableBytes, 370);
        QCOMPARE(r.totalBytes, 10 + 20 + 1500 + 40 + 5 + 300 + 70 + 3 + 200);

        // Only first-level names count: a deeper folder of the same name is still searched.
        writeFile(path("web/rustproj/Cargo.toml"), 1);
        writeFile(path("web/rustproj/target/x"), 7);
        const ScanResult deep = Scanner::scan(path("web"), {builtIn("rust")}, {},
                                              {QStringLiteral("target")});
        QCOMPARE(relativePaths(path("web"), deep.items), QStringList{QStringLiteral("rustproj/target")});

        // An excluded first-level folder that a rule matches is left alone too.
        const ScanResult top = Scanner::scan(path("rustproj"), {builtIn("rust")}, {},
                                             {QStringLiteral("target")});
        QVERIFY(top.items.isEmpty());
        QCOMPARE(top.totalBytes, 1530);
    }

    void excludedFoldersSurviveContents()
    {
        const ScanResult r = Scanner::scanWhole(path("web"), {},
                                           {QStringLiteral("node_modules")});
        QCOMPARE(relativePaths(path("web"), r.items), QStringList{QStringLiteral("package.json")});
        QCOMPARE(r.cleanableBytes, 5);
        QCOMPARE(r.totalBytes, 375);
        const CleanResult c = Scanner::clean(r.items, CleanMethod::Delete);
        QVERIFY(c.failures.isEmpty());
        QVERIFY(QFileInfo::exists(path("web/node_modules/a/index.js")));
        QVERIFY(!QFileInfo::exists(path("web/package.json")));
    }

    void missingFolderIsAnError()
    {
        const ScanResult r = Scanner::scanWhole(path("nope"));
        QVERIFY(r.valid);
        QVERIFY(!r.error.isEmpty());
        QVERIFY(r.items.isEmpty());
    }

    void aTrashWithoutFilePermissionsIsNotPrivacyBlocked()
    {
#ifdef Q_OS_WIN
        QSKIP("Windows has no such protection");
#else
        const QString trash = path(QStringLiteral(".Trash"));
        QVERIFY(QDir().mkpath(trash));
        QVERIFY(SystemFolders::blockedReason(trash).isEmpty());
        QVERIFY(QFile::setPermissions(trash, {}));
        const ScanResult r = Scanner::scanWhole(trash);
        const bool readable = QFileInfo(trash).isReadable();  // as root
        QFile::setPermissions(trash, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        if (readable)
            QSKIP("This user can read every folder");
        QVERIFY(!r.error.isEmpty());
        QVERIFY(r.errorHint.isEmpty());
#endif
    }

    void aTrashThatMacOSProtectsSaysSo()
    {
        const QString trash = QDir::home().filePath(QStringLiteral(".Trash"));
        const QString reason = SystemFolders::blockedReason(trash);
        if (reason.isEmpty())
            QSKIP("The Trash is not protected from this program");
        // Only opened, never read or cleaned.
        const ScanResult r = Scanner::scanWhole(trash);
        QVERIFY(r.valid);
        QVERIFY(r.error.contains(QStringLiteral("Blocked")));
        QCOMPARE(r.errorHint, reason);
        QVERIFY(r.items.isEmpty());
    }

    void cancelStopsTheScan()
    {
        const ScanResult r = Scanner::scan(m_dir->path(), {builtIn("rust")}, [] { return true; });
        QVERIFY(!r.valid);
    }

    void itemsInATrashAreDeleted()
    {
        // A trash of its own in the temporary folder, so that nothing goes to the real one.
#ifdef Q_OS_WIN
        const QString trash = path(QStringLiteral("$Recycle.Bin/S-1-5-test"));
#else
        const QString trash = path(QStringLiteral(".Trashes/501"));
#endif
        writeFile(trash + QStringLiteral("/old/file"), 50);
        QVERIFY(SystemFolders::isInTrash(trash + QStringLiteral("/old")));
        QVERIFY(SystemFolders::isInTrash(trash + QStringLiteral("/old/file")));
        QVERIFY(!SystemFolders::isInTrash(QFileInfo(trash).path()));
        QVERIFY(!SystemFolders::isInTrash(path(QStringLiteral("web/node_modules"))));

        const ScanResult r = Scanner::scanWhole(trash);
        QCOMPARE(r.items.size(), 1);
        const CleanResult c = Scanner::clean(r.items, CleanMethod::Trash);
        QVERIFY(c.failures.isEmpty());
        QCOMPARE(c.freedBytes, 50);
        QCOMPARE(c.trashedBytes, 0);
        QVERIFY(!QFileInfo::exists(trash + QStringLiteral("/old")));
    }

    void cleanDeletesOnlyTheItems()
    {
        const ScanResult r = Scanner::scan(m_dir->path(), {builtIn("rust"), builtIn("node")});
        const CleanResult c = Scanner::clean(r.items, CleanMethod::Delete);
        QVERIFY2(c.failures.isEmpty(), qPrintable(c.failures.join(QLatin1Char('\n'))));
        QCOMPARE(c.freedBytes, 1870);
        QVERIFY(!QFileInfo::exists(path("rustproj/target")));
        QVERIFY(!QFileInfo::exists(path("web/node_modules")));
        QVERIFY(QFileInfo::exists(path("rustproj/Cargo.toml")));
        QVERIFY(QFileInfo::exists(path("other/target/keep.txt")));

        const ScanResult after = Scanner::scan(m_dir->path(), {builtIn("rust"), builtIn("node")});
        QCOMPARE(after.cleanableBytes, 0);
    }

    void cleanContentsKeepsTheFolder()
    {
        const ScanResult r = Scanner::scanWhole(path("web"));
        const CleanResult c = Scanner::clean(r.items, CleanMethod::Delete);
        QVERIFY(c.failures.isEmpty());
        QVERIFY(QFileInfo(path("web")).isDir());
        QVERIFY(QDir(path("web")).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
    }

    void removesReadOnlyTrees()
    {
        // Like Go's module cache: read-only files in read-only folders.
        const QString file = path("modcache/example.com/mod@v1/file.go");
        writeFile(file, 12);
        const auto readOnlyFile = QFileDevice::ReadOwner | QFileDevice::ReadUser;
        const auto readOnlyDir = readOnlyFile | QFileDevice::ExeOwner | QFileDevice::ExeUser;
        QVERIFY(QFile::setPermissions(file, readOnlyFile));
        QVERIFY(QFile::setPermissions(path("modcache/example.com/mod@v1"), readOnlyDir));
        QVERIFY(QFile::setPermissions(path("modcache/example.com"), readOnlyDir));

        const ScanResult r = Scanner::scanWhole(path("modcache"));
        QCOMPARE(r.cleanableBytes, 12);
        const CleanResult c = Scanner::clean(r.items, CleanMethod::Delete);
        QVERIFY2(c.failures.isEmpty(), qPrintable(c.failures.join(QLatin1Char('\n'))));
        QVERIFY(!QFileInfo::exists(path("modcache/example.com")));
    }

    void linksAreNotFollowed()
    {
#ifdef Q_OS_WIN
        QSKIP("QFile::link makes .lnk shortcuts on Windows");
#else
        writeFile(path("outside/precious.txt"), 64);
        QVERIFY(QFile::link(path("outside"), path("rustproj/target/link")));
        const ScanResult r = Scanner::scan(m_dir->path(), {builtIn("rust")});
        QCOMPARE(r.cleanableBytes, 1500);
        const CleanResult c = Scanner::clean(r.items, CleanMethod::Delete);
        QVERIFY(c.failures.isEmpty());
        QVERIFY(!QFileInfo::exists(path("rustproj/target")));
        QVERIFY(QFileInfo::exists(path("outside/precious.txt")));
#endif
    }

    void detectFindsEachType()
    {
        writeFile(path("deep/er/cmake/build/obj.o"), 9);  // CMake's build next to CMakeLists.txt
        const DetectResult r = Scanner::detect(m_dir->path(), BuiltInTypes::all());
        QVERIFY(r.valid);
        QVERIFY(r.error.isEmpty());
        QStringList ids;
        for (const Detection &d : r.detections)
            ids.append(d.typeId);
        // Largest first.
        QCOMPARE(ids, (QStringList{QStringLiteral("all-languages"), QStringLiteral("rust"),
                                   QStringLiteral("node"), QStringLiteral("cpp")}));
        QCOMPARE(r.detections.at(1).bytes, 1500);
        QCOMPARE(r.detections.at(2).bytes, 370);
        QCOMPARE(r.detections.at(3).bytes, 209);
        QCOMPARE(r.detections.at(3).items.size(), 2);
        QCOMPARE(r.cleanableBytes, 1500 + 370 + 209);
        QCOMPARE(r.totalBytes, 10 + 20 + 1500 + 40 + 5 + 300 + 70 + 3 + 200 + 9);
    }

    void detectCountsSharedFoldersForEachType()
    {
        // A build folder next to both CMakeLists.txt and build.gradle.
        writeFile(path("both/CMakeLists.txt"), 1);
        writeFile(path("both/build.gradle"), 1);
        writeFile(path("both/build/out"), 50);
        const DetectResult r = Scanner::detect(path("both"), {builtIn("cpp"), builtIn("jvm")});
        QCOMPARE(r.detections.size(), 2);
        QCOMPARE(r.detections.at(0).bytes, 50);
        QCOMPARE(r.detections.at(1).bytes, 50);
        QCOMPARE(r.cleanableBytes, 50);
    }

    void detectSkipsExcludedFolders()
    {
        const DetectResult r = Scanner::detect(m_dir->path(), {builtIn("rust"), builtIn("node")}, {},
                                               {QStringLiteral("rustproj")});
        QCOMPARE(r.detections.size(), 1);
        QCOMPARE(r.detections.first().typeId, QStringLiteral("node"));
        QCOMPARE(r.cleanableBytes, 370);
    }

    void detectNothing()
    {
        const DetectResult r = Scanner::detect(path("other"), BuiltInTypes::all());
        QVERIFY(r.valid);
        QVERIFY(r.detections.isEmpty());
        QCOMPARE(r.totalBytes, 40);
        QVERIFY(!Scanner::detect(path("missing"), BuiltInTypes::all()).error.isEmpty());
    }

    void unsafeFolders()
    {
        QVERIFY(!Scanner::unsafeWholeReason(QDir::homePath()).isEmpty());
        QVERIFY(!Scanner::unsafeWholeReason(QDir::rootPath()).isEmpty());
        QVERIFY(!Scanner::unsafeWholeReason(QDir(QDir::homePath()).filePath(QStringLiteral("..")))
                     .isEmpty());
        QVERIFY(Scanner::unsafeWholeReason(path("web")).isEmpty());
    }

    void noTypesDeleteNothing()
    {
        // A Matching folder whose types were all deleted must not turn into a whole folder.
        const ScanResult r = Scanner::scan(m_dir->path(), {});
        QVERIFY(r.valid);
        QVERIFY(r.items.isEmpty());
        QCOMPARE(r.cleanableBytes, 0);
        QCOMPARE(r.totalBytes, 10 + 20 + 1500 + 40 + 5 + 300 + 70 + 3 + 200);
    }

    void noBuiltInTypeTakesEverything()
    {
        for (const CleanerType &t : BuiltInTypes::all())
            QVERIFY2(!t.rules.isEmpty(), qPrintable(t.id));
    }

    void systemFoldersAreSafe()
    {
        // Whatever this computer has: each folder exists, is listed once and may be emptied.
        QSet<QString> paths;
        for (const SystemFolder &f : SystemFolders::find()) {
            QVERIFY2(QFileInfo(f.path).isDir(), qPrintable(f.path));
            QVERIFY(!f.name.isEmpty());
            QVERIFY(!f.note.isEmpty());
            QVERIFY2(Scanner::unsafeWholeReason(f.path).isEmpty(), qPrintable(f.path));
            QVERIFY(!paths.contains(f.path));
            paths.insert(f.path);
        }
    }

#ifdef Q_OS_MACOS
    // Nothing on a disk mounted below a folder is counted or deleted, nor is a folder that holds
    // the mount.
    void mountedDisk()
    {
        const QString mount = path("web/node_modules/a/mnt");
        QVERIFY(QDir().mkpath(mount));
        const QString image = path("disk.dmg");
        const auto hdiutil = [](const QStringList &args) {
            return QProcess::execute(QStringLiteral("/usr/bin/hdiutil"), args) == 0;
        };
        if (!hdiutil({"create", "-quiet", "-size", "2m", "-fs", "HFS+", "-volname", "dac-test",
                      image})
            || !hdiutil({"attach", "-quiet", "-nobrowse", "-mountpoint", mount, image}))
            QSKIP("No disk image could be mounted.");
        const auto detach =
            qScopeGuard([&] { hdiutil({"detach", "-quiet", "-force", mount}); });
        const QString kept = mount + QStringLiteral("/kept.bin");
        writeFile(kept, 100000);

        const QString web = path("web");
        QVERIFY(Scanner::treeSize(web) < 100000);
        QVERIFY(Scanner::scanWatched(web).totalBytes < 100000);

        ScanResult r = Scanner::scan(m_dir->path(), {builtIn("node")});
        QVERIFY(r.items.isEmpty());
        QVERIFY(Scanner::detect(web, {builtIn("node")}).detections.isEmpty());

        r = Scanner::scanWhole(web);
        QCOMPARE(relativePaths(web, r.items), QStringList{"package.json"});
        QCOMPARE(r.cleanableBytes, 5);
        QVERIFY(r.totalBytes < 100000);
        QVERIFY(Scanner::scanWholeSubfolder(web, "node_modules").items.isEmpty());
        // The mount itself is one of the folder's entries.
        QCOMPARE(relativePaths(path("web/node_modules/a"),
                               Scanner::scanWhole(path("web/node_modules/a")).items),
                 (QStringList{"index.js", "node_modules"}));

        // An item from elsewhere is refused too, by both methods, and nothing in it goes.
        for (CleanMethod method : {CleanMethod::Delete, CleanMethod::Trash}) {
            for (const QString &item : {path("web/node_modules"), mount}) {
                const CleanResult c = Scanner::clean({ScanItem{item, 1}}, method);
                QCOMPARE(c.failures.size(), 1);
                QCOMPARE(c.freedBytes + c.trashedBytes, 0);
            }
        }
        QVERIFY(QFile::exists(kept));
        QVERIFY(QFile::exists(path("web/node_modules/a/index.js")));

        // A mounted disk can itself be the folder.
        QCOMPARE(relativePaths(mount, Scanner::scanWhole(mount).items).contains("kept.bin"), true);
    }
#endif

private:
    QString path(const QString &relative) const { return m_dir->filePath(relative); }

    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(TestScanner)
#include "tst_scanner.moc"
