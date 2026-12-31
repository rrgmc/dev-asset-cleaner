#pragma once

#include "Scanner.h"
#include "model/Alert.h"
#include "model/Folder.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QThreadPool>
#include <QUuid>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class Store;

// The disk a monitored folder is on.
struct Volume
{
    QString rootPath;
    QString name;
    qint64 freeBytes = 0;
    qint64 totalBytes = 0;
    // The free space warning's level. None when the disk is left out of the warning.
    Severity level = Severity::None;

    bool low() const { return level != Severity::None; }
};

struct Warnings
{
    QList<Volume> lowVolumes;   // the disks with a free space level
    QList<QUuid> largeFolders;  // over their own limit (Monitor::overOwnLimit)
    // The space to clean in the folders in the warnings (warningCleanableBytes) against the
    // settings' levels. A folder over its own limit makes it at least Low.
    Severity cleanLevel = Severity::None;
    // The most serious level of the disks.
    Severity freeLevel = Severity::None;

    bool any() const { return cleanLevel != Severity::None || freeLevel != Severity::None; }
};

// Reads the disks of these folders, one Volume per disk, in the order of the folders, without
// levels.
using VolumeReader = std::function<QList<Volume>(const QStringList &paths)>;

// Scans and cleans the store's folders in the background and keeps the results. Rescans every
// folder on the interval in the settings, and the free space of their disks every minute. The
// disks are read on a worker thread too: QStorageInfo can take seconds on a network drive that
// sleeps.
//
// When a folder's kind changes, its result goes at once and any scan or cleaning of it stops, so
// that a folder that became a Watch folder has nothing left to clean.
class Monitor : public QObject
{
    Q_OBJECT

public:
    enum class State { Idle, Scanning, Cleaning };

    explicit Monitor(Store *store, QObject *parent = nullptr);
    ~Monitor() override;

    State state(const QUuid &id) const;
    ScanResult result(const QUuid &id) const;
    bool isBusy() const;

    void rescan(const QUuid &id);
    void rescanAll();
    // Scans the folder again and deletes what it finds, or moves it to the trash. Refused
    // while the folder is busy, for unsafe Whole folders (see Scanner::unsafeWholeReason), and
    // always for Watch folders.
    void clean(const QUuid &id, CleanMethod method);
    // The same for an App folder, but deletes only these paths, among them any that its cleaner
    // leaves to the user (Verdict::Choice). A path the new scan keeps or no longer finds stays.
    void cleanChosen(const QUuid &id, const QStringList &paths, CleanMethod method);
    // The same as clean(), but deletes only these paths. A path the new scan would not clean stays,
    // also one that has become the user's choice, and what only the new scan finds stays too.
    void cleanItems(const QUuid &id, const QStringList &paths, CleanMethod method);
    // Rescans the folders of these groups only.
    void rescanGroups(const QList<QUuid> &groupIds);
    // Asks running work to stop and waits for it.
    void cancelAll();

    // What cleaning would free, over every folder's last scan.
    qint64 cleanableBytes() const;
    // The same over the folders of these groups.
    qint64 groupCleanableBytes(const QList<QUuid> &groupIds) const;
    // The same over the folders that count in the warnings (Folder::inWarnings).
    qint64 warningCleanableBytes() const;

    // The size of every Watch folder together. Nothing without such a folder.
    std::optional<qint64> watchedBytes() const;

    // What the folder's own warning size limits: the space to clean, or a Watch folder's size.
    qint64 measuredBytes(const Folder &folder) const;
    // The folder counts in the warnings and is over its own warning size.
    bool overOwnLimit(const Folder &folder) const;

    QList<Volume> volumes() const;
    Warnings warnings() const;

    // For tools/make_screenshot: made-up results and disks instead of real ones.
    void setResultForDisplay(const QUuid &id, const ScanResult &result);
    void setVolumesForDisplay(const QList<Volume> &volumes);

    // The VolumeReader in use, which blocks while the system answers.
    static QList<Volume> readVolumes(const QStringList &paths);
    // Tests replace the reader, which runs on a worker thread.
    void setVolumeReader(VolumeReader reader) { m_volumeReader = std::move(reader); }

signals:
    void folderChanged(const QUuid &id);
    void volumesChanged();
    // Emitted when any state, result or volume changes; for summaries such as the tray icon.
    void summaryChanged();
    void cleaned(const QUuid &id, const CleanResult &result);
    void cleanRefused(const QUuid &id, const QString &reason);

private:
    struct Entry
    {
        State state = State::Idle;
        ScanResult result;
        QFuture<void> future;
        std::shared_ptr<std::atomic_bool> cancel;
        int generation = 0;
        Folder::Kind kind = Folder::Kind::Matching;  // the kind that `result` is for
        bool rescan = false;  // scan again once the work under way has stopped
    };

    // The folder's kind changed: forgets its result, stops the work under way and scans again.
    void restart(const QUuid &id, Folder::Kind kind);
    // Picks what to delete from the scan just before.
    using ItemPicker = std::function<QList<ScanItem>(const ScanResult &)>;
    void startClean(const QUuid &id, CleanMethod method, const ItemPicker &pick);
    void syncFolders();
    // Reads the disks again on the worker thread, or once more after the read under way.
    void updateVolumes();
    void onVolumesRead();
    // Gives the disks read last, or the made-up ones, their levels from the settings.
    void applyVolumeLevels();
    void applyInterval();
    void finish(const QUuid &id, int generation, const ScanResult &result,
                const CleanResult *cleanResult);

    Store *m_store;
    QHash<QUuid, Entry> m_entries;
    QList<Volume> m_volumes;
    QList<Volume> m_readVolumes;  // the last read, without levels
    std::optional<QList<Volume>> m_fixedVolumes;
    VolumeReader m_volumeReader = &Monitor::readVolumes;
    bool m_volumesPending = false;  // asked for while a read was under way
    QTimer m_rescanTimer;
    QTimer m_volumeTimer;
    QThreadPool m_pool;
    // One thread, apart from the scans: a slow disk holds up only the next read. Declared before
    // the watcher, so it waits for a read under way only after the watcher has gone.
    QThreadPool m_volumePool;
    QFutureWatcher<QList<Volume>> m_volumeWatcher;
};
