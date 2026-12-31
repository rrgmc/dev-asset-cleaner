// Monitor reads the folders' disks on a worker thread, so a disk that is slow to answer, such as a
// network drive that sleeps, never holds up the window.
#include "clean/Monitor.h"
#include "model/Store.h"

#include <QDir>
#include <QFile>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <memory>

class TestMonitor : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_store = std::make_unique<Store>(m_dir->filePath(QStringLiteral("data.json")));
        m_store->setAutoSave(false);
        QVERIFY(m_store->load());
        m_group = m_store->addGroup(QStringLiteral("g"));
    }

    void cleanup()
    {
        m_store.reset();
        m_dir.reset();
    }

    void readsTheFoldersDisks()
    {
        Monitor monitor(m_store.get());
        addFolder(QStringLiteral("a"));
        addFolder(QStringLiteral("b"));
        // Both folders are on the temporary folder's disk: it shows once.
        QTRY_COMPARE(monitor.volumes().size(), 1);
        const Volume v = monitor.volumes().first();
        QCOMPARE(v.rootPath, QStorageInfo(m_dir->path()).rootPath());
        QVERIFY(v.totalBytes > 0);
    }

    void aSlowDiskDoesNotHoldUpTheCaller()
    {
        // The reader's state outlives the monitor, which waits for a read under way when it goes;
        // the guard, gone before the monitor, lets such a read finish.
        QSemaphore answer;
        std::atomic_int reads = 0;
        Monitor monitor(m_store.get());
        const auto release = qScopeGuard([&answer] { answer.release(1000); });
        monitor.setVolumeReader([&answer, &reads](const QStringList &paths) {
            ++reads;
            answer.acquire();  // the disk answers when the test says so
            QList<Volume> volumes;
            for (const QString &path : paths)
                volumes.append(Volume{path, path, 1000, 2000});
            return volumes;
        });

        // Adding a folder asks for its disk, and returns while the read waits.
        addFolder(QStringLiteral("a"));
        QTRY_COMPARE(reads.load(), 1);
        QVERIFY(monitor.volumes().isEmpty());
        // Asked again during the read: no other read starts meanwhile.
        addFolder(QStringLiteral("b"));
        monitor.rescanAll();
        monitor.rescanAll();
        QTest::qWait(50);
        QCOMPARE(reads.load(), 1);

        // Once the disk answers, the read that follows has both folders.
        answer.release(1000);
        QTRY_COMPARE(monitor.volumes().size(), 2);
    }

    void aSlowDiskDoesNotHoldUpTheSummary()
    {
        QSemaphore answer;
        Monitor monitor(m_store.get());
        const auto release = qScopeGuard([&answer] { answer.release(1000); });
        monitor.setVolumeReader([&answer](const QStringList &) {
            answer.acquire();
            return QList<Volume>{};
        });
        // Whether the last summary came after the scan had finished.
        bool upToDate = false;
        connect(&monitor, &Monitor::summaryChanged, this,
                [&] { upToDate = !monitor.isBusy() && !m_store->folders().isEmpty(); });
        addFolder(QStringLiteral("a"));
        QTRY_VERIFY(!monitor.isBusy());
        QVERIFY(upToDate);
    }

    void madeUpDisksIgnoreTheReader()
    {
        std::atomic_int reads = 0;
        Monitor monitor(m_store.get());
        monitor.setVolumeReader([&reads](const QStringList &) {
            ++reads;
            return QList<Volume>{};
        });
        monitor.setVolumesForDisplay({Volume{QStringLiteral("R:/"), QStringLiteral("Disk R"), 5, 10}});
        QCOMPARE(monitor.volumes().size(), 1);
        addFolder(QStringLiteral("a"));
        QTest::qWait(50);
        QCOMPARE(reads.load(), 0);
        QCOMPARE(monitor.volumes().first().rootPath, QStringLiteral("R:/"));
    }

    void watchFoldersAreMeasuredAndNeverCleaned()
    {
        Monitor monitor(m_store.get());
        QVERIFY(QDir(m_dir->path()).mkpath(QStringLiteral("data/sub")));
        const QString file = m_dir->filePath(QStringLiteral("data/sub/file"));
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QCOMPARE(out.write(QByteArray(100000, 'x')), 100000);
        out.close();

        Folder f;
        f.kind = Folder::Kind::Watch;
        f.name = QStringLiteral("data");
        f.path = m_dir->filePath(QStringLiteral("data"));
        f.groupId = m_group;
        f.warnBytes = 50000;
        const QUuid id = m_store->addFolder(f);
        QTRY_VERIFY(monitor.result(id).valid && !monitor.isBusy());
        const ScanResult r = monitor.result(id);
        QVERIFY(r.totalBytes >= 100000);
        QCOMPARE(r.cleanableBytes, 0);
        QVERIFY(r.items.isEmpty());
        QCOMPARE(monitor.cleanableBytes(), 0);

        // Its own limit is on its size.
        QCOMPARE(monitor.warnings().largeFolders, QList<QUuid>{id});
        QCOMPARE(monitor.warnings().cleanLevel, Severity::Low);

        // Cleaning it is refused.
        QSignalSpy cleaned(&monitor, &Monitor::cleaned);
        QSignalSpy refused(&monitor, &Monitor::cleanRefused);
        monitor.clean(id, CleanMethod::Delete);
        monitor.cleanItems(id, {file}, CleanMethod::Delete);
        QVERIFY(!monitor.isBusy());
        QCOMPARE(refused.size(), 2);
        QCOMPARE(cleaned.size(), 0);
        QVERIFY(QFile::exists(file));
    }

    void cleaningItemsLeavesTheOthers()
    {
        Monitor monitor(m_store.get());
        QVERIFY(QDir(m_dir->path()).mkpath(QStringLiteral("data")));
        const auto file = [this](const QString &name) {
            return m_dir->filePath(QStringLiteral("data/") + name);
        };
        const auto write = [&file](const QString &name) {
            QFile out(file(name));
            QVERIFY(out.open(QIODevice::WriteOnly));
            QCOMPARE(out.write(QByteArray(100, 'x')), 100);
        };
        write(QStringLiteral("a"));
        write(QStringLiteral("b"));
        Folder f;
        f.kind = Folder::Kind::Whole;
        f.name = QStringLiteral("data");
        f.path = m_dir->filePath(QStringLiteral("data"));
        f.groupId = m_group;
        f.id = m_store->addFolder(f);
        QTRY_COMPARE(monitor.result(f.id).cleanableBytes, 200);
        QTRY_VERIFY(!monitor.isBusy());

        // What came after the last scan stays, and so does a path outside the folder.
        write(QStringLiteral("late"));
        QFile outside(m_dir->filePath(QStringLiteral("outside")));
        QVERIFY(outside.open(QIODevice::WriteOnly));
        monitor.cleanItems(f.id, {file(QStringLiteral("a")), outside.fileName()},
                           CleanMethod::Delete);
        QTRY_VERIFY(!monitor.isBusy());
        QVERIFY(!QFile::exists(file(QStringLiteral("a"))));
        QVERIFY(QFile::exists(file(QStringLiteral("b"))));
        QVERIFY(QFile::exists(file(QStringLiteral("late"))));
        QVERIFY(outside.exists());
        QCOMPARE(monitor.result(f.id).cleanableBytes, 200);
    }

    void changingTheKindDropsTheOldResult()
    {
        Monitor monitor(m_store.get());
        QVERIFY(QDir(m_dir->path()).mkpath(QStringLiteral("data")));
        const QString file = m_dir->filePath(QStringLiteral("data/file"));
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QCOMPARE(out.write(QByteArray(100000, 'x')), 100000);
        out.close();
        Folder f;
        f.kind = Folder::Kind::Whole;
        f.name = QStringLiteral("data");
        f.path = m_dir->filePath(QStringLiteral("data"));
        f.groupId = m_group;
        f.id = m_store->addFolder(f);
        QTRY_COMPARE(monitor.result(f.id).cleanableBytes, 100000);
        QTRY_VERIFY(!monitor.isBusy());

        // Nothing is left to clean at once, before the new scan ends.
        f.kind = Folder::Kind::Watch;
        m_store->updateFolder(f);
        QCOMPARE(monitor.cleanableBytes(), 0);
        QVERIFY(monitor.result(f.id).items.isEmpty());
        QCOMPARE(monitor.state(f.id), Monitor::State::Scanning);
        QTRY_VERIFY(monitor.result(f.id).totalBytes >= 100000);
        QCOMPARE(monitor.result(f.id).cleanableBytes, 0);
        QTRY_VERIFY(!monitor.isBusy());

        // A change during a scan drops that scan, and the last kind wins.
        f.kind = Folder::Kind::Whole;
        m_store->updateFolder(f);
        QCOMPARE(monitor.state(f.id), Monitor::State::Scanning);
        f.kind = Folder::Kind::Watch;
        m_store->updateFolder(f);
        QTRY_VERIFY(monitor.result(f.id).valid && !monitor.isBusy());
        QCOMPARE(monitor.result(f.id).cleanableBytes, 0);
        QVERIFY(monitor.result(f.id).items.isEmpty());
        QSignalSpy refused(&monitor, &Monitor::cleanRefused);
        monitor.clean(f.id, CleanMethod::Delete);
        QCOMPARE(refused.size(), 1);
        QVERIFY(QFile::exists(file));

        // Back to a Whole folder, it can be cleaned again.
        f.kind = Folder::Kind::Whole;
        m_store->updateFolder(f);
        QTRY_COMPARE(monitor.result(f.id).cleanableBytes, 100000);
    }

private:
    void addFolder(const QString &name)
    {
        QVERIFY(QDir(m_dir->path()).mkpath(name));
        Folder f;
        f.name = name;
        f.path = m_dir->filePath(name);
        f.groupId = m_group;
        QVERIFY(!m_store->addFolder(f).isNull());
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<Store> m_store;
    QUuid m_group;
};

QTEST_GUILESS_MAIN(TestMonitor)
#include "tst_monitor.moc"
