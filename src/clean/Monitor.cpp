#include "Monitor.h"

#include "AppCleaner.h"
#include "model/Store.h"

#include <QDir>
#include <QSet>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace {
constexpr int VolumeIntervalMs = 60 * 1000;
constexpr int MaxThreads = 2;  // scans are bound by the disk, not the processor

using FolderScan = std::function<ScanResult(const CancelCheck &)>;

// Scans the folder as its kind says, with copies of what that needs, for another thread.
FolderScan folderScan(const Store *store, const Folder &f)
{
    if (f.kind == Folder::Kind::Watch) {
        return [path = f.path](const CancelCheck &canceled) {
            return Scanner::scanWatched(path, canceled);
        };
    }
    if (f.kind == Folder::Kind::App) {
        return [app = f.app, path = f.path, parts = f.parts](const CancelCheck &canceled) {
            return AppCleaners::scan(app, path, parts, canceled);
        };
    }
    if (f.kind == Folder::Kind::Whole) {
        return [path = f.path, excludes = f.excludes](const CancelCheck &canceled) {
            return Scanner::scanWhole(path, canceled, excludes);
        };
    }
    return [path = f.path, types = store->typesFor(f),
            excludes = f.excludes](const CancelCheck &canceled) {
        return Scanner::scan(path, types, canceled, excludes);
    };
}
} // namespace

Monitor::Monitor(Store *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    m_pool.setMaxThreadCount(MaxThreads);
    m_volumePool.setMaxThreadCount(1);
    connect(&m_volumeWatcher, &QFutureWatcherBase::finished, this, &Monitor::onVolumesRead);

    connect(&m_rescanTimer, &QTimer::timeout, this, &Monitor::rescanAll);
    m_volumeTimer.setInterval(VolumeIntervalMs);
    connect(&m_volumeTimer, &QTimer::timeout, this, &Monitor::updateVolumes);
    m_volumeTimer.start();

    connect(m_store, &Store::changed, this, &Monitor::syncFolders);
    connect(m_store, &Store::settingsChanged, this, [this] {
        applyInterval();
        applyVolumeLevels();
    });
    syncFolders();
    applyInterval();
}

Monitor::~Monitor()
{
    cancelAll();
}

Monitor::State Monitor::state(const QUuid &id) const
{
    const auto it = m_entries.constFind(id);
    return it == m_entries.cend() ? State::Idle : it->state;
}

ScanResult Monitor::result(const QUuid &id) const
{
    const auto it = m_entries.constFind(id);
    return it == m_entries.cend() ? ScanResult{} : it->result;
}

bool Monitor::isBusy() const
{
    for (const Entry &e : m_entries) {
        if (e.state != State::Idle)
            return true;
    }
    return false;
}

void Monitor::rescan(const QUuid &id)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    Entry &entry = m_entries[id];
    if (entry.state != State::Idle)
        return;
    entry.state = State::Scanning;
    entry.kind = f->kind;
    entry.cancel = std::make_shared<std::atomic_bool>(false);
    const int generation = ++entry.generation;
    const FolderScan scan = folderScan(m_store, *f);
    const auto cancel = entry.cancel;
    entry.future = QtConcurrent::run(&m_pool, [this, id, generation, scan, cancel] {
        const ScanResult result = scan([cancel] { return cancel->load(); });
        QMetaObject::invokeMethod(this, [this, id, generation, result] {
            finish(id, generation, result, nullptr);
        });
    });
    emit folderChanged(id);
    emit summaryChanged();
}

void Monitor::restart(const QUuid &id, Folder::Kind kind)
{
    Entry &entry = m_entries[id];
    entry.kind = kind;
    entry.result = {};
    if (entry.state == State::Idle) {
        rescan(id);
        return;
    }
    // finish() still comes: it drops the canceled scan, reports what a cleaning did until then,
    // and starts the new scan.
    entry.cancel->store(true);
    entry.rescan = true;
    emit folderChanged(id);
    emit summaryChanged();
}

void Monitor::rescanAll()
{
    for (const Folder &f : m_store->folders())
        rescan(f.id);
    updateVolumes();
}

void Monitor::clean(const QUuid &id, CleanMethod method)
{
    startClean(id, method, [](const ScanResult &scan) { return scan.items; });
}

void Monitor::cleanChosen(const QUuid &id, const QStringList &paths, CleanMethod method)
{
    startClean(id, method, [paths](const ScanResult &scan) {
        QList<ScanItem> items;
        for (const Finding &f : scan.findings) {
            if (f.verdict != Verdict::Kept && paths.contains(f.path))
                items.append(ScanItem{f.path, f.bytes, f.toolId, f.with});
        }
        return items;
    });
}

void Monitor::cleanItems(const QUuid &id, const QStringList &paths, CleanMethod method)
{
    // A set: a Whole folder can hold thousands of items.
    startClean(id, method,
               [wanted = QSet<QString>(paths.cbegin(), paths.cend())](const ScanResult &scan) {
                   QList<ScanItem> items;
                   for (const ScanItem &item : scan.items) {
                       if (wanted.contains(item.path))
                           items.append(item);
                   }
                   return items;
               });
}

void Monitor::startClean(const QUuid &id, CleanMethod method, const ItemPicker &pick)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    Entry &entry = m_entries[id];
    if (entry.state != State::Idle)
        return;
    if (f->kind == Folder::Kind::Watch) {
        emit cleanRefused(id, tr("The folder is only watched. Nothing in it is ever deleted."));
        return;
    }
    if (f->kind == Folder::Kind::Whole) {
        const QString reason = Scanner::unsafeWholeReason(f->path);
        if (!reason.isEmpty()) {
            emit cleanRefused(id, reason);
            return;
        }
    }
    entry.state = State::Cleaning;
    entry.kind = f->kind;
    entry.cancel = std::make_shared<std::atomic_bool>(false);
    const int generation = ++entry.generation;
    const FolderScan scan = folderScan(m_store, *f);
    const auto cancel = entry.cancel;
    // Empty for the other kinds.
    const QString app = f->kind == Folder::Kind::App ? f->app : QString();
    entry.future = QtConcurrent::run(&m_pool, [this, id, generation, scan, cancel, method, pick,
                                               app] {
        const CancelCheck canceled = [cancel] { return cancel->load(); };
        // Scan again rather than trust an old result: the folder may have changed since.
        const ScanResult before = scan(canceled);
        CleanResult cleanResult;
        if (before.valid && before.error.isEmpty())
            cleanResult = app.isEmpty()
                              ? Scanner::clean(pick(before), method, canceled)
                              : AppCleaners::clean(app, pick(before), method, canceled);
        const ScanResult after = scan(canceled);
        QMetaObject::invokeMethod(this, [this, id, generation, after, cleanResult] {
            finish(id, generation, after, &cleanResult);
        });
    });
    emit folderChanged(id);
    emit summaryChanged();
}

void Monitor::rescanGroups(const QList<QUuid> &groupIds)
{
    for (const Folder &f : m_store->foldersIn(groupIds))
        rescan(f.id);
    updateVolumes();
}

void Monitor::cancelAll()
{
    for (Entry &e : m_entries) {
        if (e.cancel)
            e.cancel->store(true);
    }
    m_pool.waitForDone();
    // The finished jobs queued their results; drop them with the stale generation.
    for (Entry &e : m_entries) {
        ++e.generation;
        e.state = State::Idle;
        e.rescan = false;
    }
}

void Monitor::finish(const QUuid &id, int generation, const ScanResult &result,
                     const CleanResult *cleanResult)
{
    const auto it = m_entries.find(id);
    if (it == m_entries.end() || it->generation != generation)
        return;
    it->state = State::Idle;
    // The work may have ended just before it was asked to stop: its result is for the old kind.
    const bool again = std::exchange(it->rescan, false);
    if (result.valid && !again)
        it->result = result;
    emit folderChanged(id);
    // Not left to updateVolumes(), which answers only once the disks have been read.
    emit summaryChanged();
    if (cleanResult)
        emit cleaned(id, *cleanResult);
    if (again)
        rescan(id);
    updateVolumes();
}

qint64 Monitor::cleanableBytes() const
{
    qint64 total = 0;
    for (const Folder &f : m_store->folders())
        total += result(f.id).cleanableBytes;
    return total;
}

qint64 Monitor::groupCleanableBytes(const QList<QUuid> &groupIds) const
{
    qint64 total = 0;
    for (const Folder &f : m_store->foldersIn(groupIds))
        total += result(f.id).cleanableBytes;
    return total;
}

qint64 Monitor::warningCleanableBytes() const
{
    qint64 total = 0;
    for (const Folder &f : m_store->folders()) {
        if (f.inWarnings)
            total += result(f.id).cleanableBytes;
    }
    return total;
}

std::optional<qint64> Monitor::watchedBytes() const
{
    std::optional<qint64> total;
    for (const Folder &f : m_store->folders()) {
        if (f.kind == Folder::Kind::Watch)
            total = total.value_or(0) + result(f.id).totalBytes;
    }
    return total;
}

qint64 Monitor::measuredBytes(const Folder &folder) const
{
    const ScanResult r = result(folder.id);
    return folder.kind == Folder::Kind::Watch ? r.totalBytes : r.cleanableBytes;
}

bool Monitor::overOwnLimit(const Folder &folder) const
{
    return folder.inWarnings && folder.warnBytes > 0 && measuredBytes(folder) > folder.warnBytes;
}

QList<Volume> Monitor::volumes() const
{
    return m_volumes;
}

Warnings Monitor::warnings() const
{
    Warnings w;
    for (const Volume &v : m_volumes) {
        if (v.low())
            w.lowVolumes.append(v);
        w.freeLevel = std::max(w.freeLevel, v.level);
    }
    for (const Folder &f : m_store->folders()) {
        if (overOwnLimit(f))
            w.largeFolders.append(f.id);
    }
    w.cleanLevel =
        m_store->settings().cleanAlert.levelFor(warningCleanableBytes(), Alert::Direction::Above);
    if (!w.largeFolders.isEmpty())
        w.cleanLevel = std::max(w.cleanLevel, Severity::Low);
    return w;
}

void Monitor::setResultForDisplay(const QUuid &id, const ScanResult &result)
{
    Entry &entry = m_entries[id];
    entry.result = result;
    emit folderChanged(id);
    emit summaryChanged();
}

void Monitor::setVolumesForDisplay(const QList<Volume> &volumes)
{
    m_fixedVolumes = volumes;
    applyVolumeLevels();
}

void Monitor::syncFolders()
{
    QList<QUuid> added;
    QList<Folder> changed;  // of kind
    QSet<QUuid> current;
    for (const Folder &f : m_store->folders()) {
        current.insert(f.id);
        const auto it = m_entries.constFind(f.id);
        if (it == m_entries.cend())
            added.append(f.id);
        else if (it->kind != f.kind)
            changed.append(f);
    }
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (!current.contains(it.key())) {
            if (it->cancel)
                it->cancel->store(true);
            it = m_entries.erase(it);
        } else {
            ++it;
        }
    }
    for (const QUuid &id : added)
        rescan(id);
    for (const Folder &f : changed)
        restart(f.id, f.kind);
    updateVolumes();
}

QList<Volume> Monitor::readVolumes(const QStringList &paths)
{
    QList<Volume> volumes;
    for (const QString &path : paths) {
        QStorageInfo info(path);
        if (!info.isValid() || !info.isReady())
            continue;
        const QString root = info.rootPath();
        if (std::any_of(volumes.cbegin(), volumes.cend(),
                        [&root](const Volume &v) { return v.rootPath == root; }))
            continue;
        Volume v;
        v.rootPath = root;
        v.name = info.displayName();
        if (v.name.isEmpty() || v.name == root)
            v.name = QDir::toNativeSeparators(root);
        v.freeBytes = info.bytesAvailable();
        v.totalBytes = info.bytesTotal();
        volumes.append(v);
    }
    return volumes;
}

void Monitor::updateVolumes()
{
    if (m_fixedVolumes)
        return;
    if (m_volumeWatcher.isRunning()) {
        m_volumesPending = true;
        return;
    }
    QStringList paths;
    for (const Folder &f : m_store->folders())
        paths.append(f.path);
    m_volumeWatcher.setFuture(QtConcurrent::run(&m_volumePool, m_volumeReader, paths));
}

void Monitor::onVolumesRead()
{
    const QFuture<QList<Volume>> future = m_volumeWatcher.future();
    if (!m_fixedVolumes && future.resultCount() > 0) {
        m_readVolumes = future.result();
        applyVolumeLevels();
    }
    // Asked for during the read: the folders or their disks may have changed since it began.
    if (std::exchange(m_volumesPending, false))
        QMetaObject::invokeMethod(this, &Monitor::updateVolumes, Qt::QueuedConnection);
}

void Monitor::applyVolumeLevels()
{
    const Settings &settings = m_store->settings();
    QList<Volume> volumes = m_fixedVolumes ? *m_fixedVolumes : m_readVolumes;
    for (Volume &v : volumes) {
        v.level = settings.freeAlertOn(v.rootPath)
                      ? settings.freeAlert.levelFor(v.freeBytes, Alert::Direction::Below)
                      : Severity::None;
    }
    const bool changed =
        volumes.size() != m_volumes.size()
        || !std::equal(volumes.cbegin(), volumes.cend(), m_volumes.cbegin(),
                       [](const Volume &a, const Volume &b) {
                           return a.rootPath == b.rootPath && a.freeBytes == b.freeBytes
                                  && a.level == b.level;
                       });
    m_volumes = volumes;
    if (changed)
        emit volumesChanged();
    emit summaryChanged();
}

void Monitor::applyInterval()
{
    const int minutes = m_store->settings().rescanMinutes;
    if (minutes <= 0) {
        m_rescanTimer.stop();
        return;
    }
    const int ms = minutes * 60 * 1000;
    if (m_rescanTimer.interval() != ms || !m_rescanTimer.isActive())
        m_rescanTimer.start(ms);
}
