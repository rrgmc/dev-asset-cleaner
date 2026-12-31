#include "CleanAllDialog.h"

#include "CleanChoice.h"
#include "Format.h"
#include "ItemCheckStyle.h"
#include "Spinner.h"
#include "clean/Monitor.h"
#include "model/Store.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
constexpr int IdRole = Qt::UserRole + 1;    // the folder of an item, or a row's own folder or group
constexpr int PathRole = Qt::UserRole + 2;  // of an item only

constexpr int NameColumn = 0;
constexpr int SizeColumn = 1;
constexpr int DetailsColumn = 2;

void setSize(QTreeWidgetItem *row, qint64 bytes)
{
    row->setText(SizeColumn, Format::bytes(bytes));
    row->setTextAlignment(SizeColumn, Qt::AlignRight | Qt::AlignVCenter);
}

// A row for a group or a folder, whose check box follows the rows below it.
QTreeWidgetItem *parentRow(const QUuid &id, const QString &name)
{
    auto *row = new QTreeWidgetItem;
    row->setText(NameColumn, name);
    row->setData(NameColumn, IdRole, id);
    row->setFlags(row->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
    return row;
}
} // namespace

CleanAllDialog::CleanAllDialog(Store *store, Monitor *monitor, const QList<QUuid> &groupIds,
                               CleanMethod method, QWidget *parent)
    : QDialog(parent)
    , m_store(store)
    , m_monitor(monitor)
    , m_groupIds(groupIds)
    , m_method(method)
    , m_tree(new QTreeWidget(this))
    , m_selectAll(new QPushButton(tr("Select &all"), this))
    , m_selectNone(new QPushButton(tr("Select &none"), this))
    , m_summary(new QLabel(this))
    , m_note(new QLabel(this))
    , m_spinner(new SpinnerWidget(this))
    , m_status(new QLabel(this))
    , m_cleanButton(new QPushButton)
{
    resize(860, 560);

    auto *intro = new QLabel(tr("Check what to clean. Everything else stays."), this);
    intro->setWordWrap(true);

    m_tree->setHeaderLabels({tr("Item"), tr("Size"), tr("Details")});
    m_tree->setUniformRowHeights(true);
    m_tree->setTextElideMode(Qt::ElideMiddle);  // the end of a path tells projects apart
    m_tree->header()->setStretchLastSection(true);
    m_tree->setColumnWidth(NameColumn, 380);
    // Wide enough for every size, also those in folders that are still closed.
    QFont bold = font();
    bold.setBold(true);
    m_tree->setColumnWidth(SizeColumn, QFontMetrics(bold).horizontalAdvance(Format::bytes(999)) + 24);
    ItemCheckStyle::apply(m_tree);
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *row, int column) {
        const QString path = row->data(NameColumn, PathRole).toString();
        // The box of a group or a folder follows its items.
        if (m_filling || column != NameColumn || path.isEmpty())
            return;
        QSet<QString> &checked = m_checked[row->data(NameColumn, IdRole).toUuid()];
        if (row->checkState(NameColumn) == Qt::Checked) {
            checked.insert(path);
            m_justChecked.insert(path);
        } else {
            checked.remove(path);
            m_justChecked.remove(path);
        }
        m_update.start();
    });
    m_update.setSingleShot(true);
    m_update.setInterval(0);
    connect(&m_update, &QTimer::timeout, this, [this] {
        checkInside();
        updateControls();
    });

    m_selectAll->setAutoDefault(false);
    m_selectNone->setAutoDefault(false);
    connect(m_selectAll, &QPushButton::clicked, this, [this] { setAllChecked(true); });
    connect(m_selectNone, &QPushButton::clicked, this, [this] { setAllChecked(false); });

    m_note->setWordWrap(true);
    m_status->setWordWrap(true);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    buttons->addButton(m_cleanButton, QDialogButtonBox::AcceptRole);
    // Enter must not clean: Cancel is the default button.
    m_cleanButton->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_cleanButton, &QPushButton::clicked, this, &QDialog::accept);

    connect(m_monitor, &Monitor::folderChanged, this, [this](const QUuid &id) {
        const Folder *f = m_store->folder(id);
        if (!f || !m_groupIds.contains(f->groupId))
            return;
        const ScanResult r = m_monitor->result(id);
        const ScanResult shown = m_shown.value(id);
        if (r.valid != shown.valid || r.finishedAt != shown.finishedAt)
            fill();
        else
            updateControls();
    });

    auto *selectRow = new QHBoxLayout;
    selectRow->addWidget(m_selectAll);
    selectRow->addWidget(m_selectNone);
    selectRow->addWidget(m_summary, 1);
    auto *statusRow = new QHBoxLayout;
    statusRow->addWidget(m_spinner);
    statusRow->addWidget(m_status, 1);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_tree, 1);
    layout->addLayout(selectRow);
    layout->addWidget(m_note);
    layout->addLayout(statusRow);
    layout->addWidget(buttons);

    fill();
    m_tree->setFocus();
}

bool CleanAllDialog::isBusy(const QUuid &folderId) const
{
    return m_monitor->state(folderId) != Monitor::State::Idle;
}

void CleanAllDialog::fill()
{
    // What the list looks like now, to keep it so.
    bool allOn = m_tree->topLevelItemCount() > 0;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        allOn = allOn && m_tree->topLevelItem(i)->checkState(NameColumn) == Qt::Checked;
    QHash<QUuid, bool> open;
    QHash<QUuid, bool> on;
    for (auto it = m_nodes.cbegin(); it != m_nodes.cend(); ++it) {
        open.insert(it.key(), it.value()->isExpanded());
        on.insert(it.key(), it.value()->checkState(NameColumn) == Qt::Checked);
    }
    const int scroll = m_tree->verticalScrollBar()->value();
    const QTreeWidgetItem *current = m_tree->currentItem();
    const QUuid currentId = current ? current->data(NameColumn, IdRole).toUuid() : QUuid();
    const QString currentPath = current ? current->data(NameColumn, PathRole).toString() : QString();
    QTreeWidgetItem *newCurrent = nullptr;

    m_filling = true;
    m_tree->clear();
    m_nodes.clear();
    QFont bold = font();
    bold.setBold(true);

    QList<QTreeWidgetItem *> groupRows;
    for (const QUuid &groupId : std::as_const(m_groupIds)) {
        const Group *group = m_store->group(groupId);
        if (!group)
            continue;
        QTreeWidgetItem *groupRow = parentRow(groupId, group->name);
        qint64 groupBytes = 0;
        for (const Folder &f : m_store->foldersIn({groupId})) {
            const ScanResult r = m_monitor->result(f.id);
            m_shown.insert(f.id, r);
            if (f.kind == Folder::Kind::Watch || r.cleanableBytes <= 0)
                continue;
            const bool newOn = on.value(f.id, on.value(groupId, allOn));
            QSet<QString> &checked = m_checked[f.id];

            QHash<QString, const Finding *> findings;  // an App folder's names and reasons
            for (const Finding &finding : r.findings)
                findings.insert(finding.path, &finding);

            QTreeWidgetItem *folderRow = parentRow(f.id, f.name);
            setSize(folderRow, r.cleanableBytes);
            const QString folderPath = QDir::toNativeSeparators(f.path);
            folderRow->setText(DetailsColumn, folderPath);
            folderRow->setToolTip(DetailsColumn, folderPath);
            const QDir base(f.path);
            QList<QTreeWidgetItem *> rows;
            rows.reserve(r.items.size());
            for (const ScanItem &item : r.items) {
                auto *row = new QTreeWidgetItem;
                const Finding *finding = findings.value(item.path);
                row->setText(NameColumn, finding ? finding->name
                                                 : QDir::toNativeSeparators(
                                                       base.relativeFilePath(item.path)));
                row->setToolTip(NameColumn, QDir::toNativeSeparators(item.path));
                setSize(row, item.bytes);
                if (finding) {
                    row->setText(DetailsColumn, finding->reason);
                    row->setToolTip(DetailsColumn, finding->reason);
                }
                row->setData(NameColumn, IdRole, f.id);
                row->setData(NameColumn, PathRole, item.path);
                if (newOn)
                    checked.insert(item.path);
                row->setCheckState(NameColumn, checked.contains(item.path) ? Qt::Checked
                                                                           : Qt::Unchecked);
                if (f.id == currentId && item.path == currentPath)
                    newCurrent = row;
                rows.append(row);
            }
            folderRow->addChildren(rows);
            groupRow->addChild(folderRow);
            m_nodes.insert(f.id, folderRow);
            groupBytes += r.cleanableBytes;
        }
        if (groupRow->childCount() == 0) {
            delete groupRow;
            continue;
        }
        setSize(groupRow, groupBytes);
        groupRow->setFont(NameColumn, bold);
        groupRow->setFont(SizeColumn, bold);
        m_nodes.insert(groupId, groupRow);
        groupRows.append(groupRow);
    }
    if (m_groupIds.size() > 1) {
        m_tree->addTopLevelItems(groupRows);
    } else {
        // One group needs no row of its own.
        for (QTreeWidgetItem *groupRow : std::as_const(groupRows)) {
            m_nodes.remove(groupRow->data(NameColumn, IdRole).toUuid());
            m_tree->addTopLevelItems(groupRow->takeChildren());
            delete groupRow;
        }
    }
    // Groups start open and folders closed: a folder can hold thousands of items.
    for (auto it = m_nodes.cbegin(); it != m_nodes.cend(); ++it) {
        it.value()->setExpanded(open.value(it.key(), m_store->group(it.key()) != nullptr));
        if (it.key() == currentId && currentPath.isEmpty())
            newCurrent = it.value();
    }
    if (newCurrent)
        m_tree->setCurrentItem(newCurrent);
    m_tree->verticalScrollBar()->setValue(scroll);
    m_filling = false;
    updateControls();
}

void CleanAllDialog::setAllChecked(bool checked)
{
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        m_tree->topLevelItem(i)->setCheckState(NameColumn, checked ? Qt::Checked : Qt::Unchecked);
}

QList<CleanAllDialog::Choice> CleanAllDialog::chosen() const
{
    // The unchecked paths that are in the list, with a '/' after each, in order: those at or below a
    // path then come right after it.
    QStringList kept;
    for (auto it = m_nodes.cbegin(); it != m_nodes.cend(); ++it) {
        const QSet<QString> checked = m_checked.value(it.key());
        for (const ScanItem &item : m_shown.value(it.key()).items) {
            if (!checked.contains(item.path))
                kept.append(item.path + QLatin1Char('/'));
        }
    }
    kept.sort();
    const auto holdsKept = [&kept](const QString &path) {
        const QString below = path + QLatin1Char('/');
        const auto it = std::lower_bound(kept.cbegin(), kept.cend(), below);
        return it != kept.cend() && it->startsWith(below);
    };

    QList<Choice> choices;
    for (const Folder &f : m_store->foldersIn(m_groupIds)) {
        if (!m_nodes.contains(f.id))
            continue;
        const QSet<QString> checked = m_checked.value(f.id);
        Choice choice;
        choice.folderId = f.id;
        for (const ScanItem &item : m_shown.value(f.id).items) {
            if (!checked.contains(item.path) || holdsKept(item.path))
                continue;
            choice.paths.append(item.path);
            choice.bytes += item.bytes;
        }
        if (!choice.paths.isEmpty())
            choices.append(choice);
    }
    return choices;
}

void CleanAllDialog::checkInside()
{
    // Checking a row below adds to the set again, for the next run.
    const QSet<QString> outer = std::exchange(m_justChecked, {});
    if (outer.isEmpty())
        return;
    const auto isInside = [&outer](const QString &path) {
        for (qsizetype slash = path.lastIndexOf(QLatin1Char('/')); slash > 0;
             slash = path.lastIndexOf(QLatin1Char('/'), slash - 1)) {
            if (outer.contains(path.left(slash)))
                return true;
        }
        return false;
    };
    for (const QTreeWidgetItem *folderRow : std::as_const(m_nodes)) {
        for (int i = 0; i < folderRow->childCount(); ++i) {
            QTreeWidgetItem *row = folderRow->child(i);
            const QString path = row->data(NameColumn, PathRole).toString();
            if (!path.isEmpty() && row->checkState(NameColumn) != Qt::Checked && isInside(path))
                row->setCheckState(NameColumn, Qt::Checked);
        }
    }
}

void CleanAllDialog::updateControls()
{
    const QList<Choice> choices = chosen();
    int count = 0;
    qint64 bytes = 0;
    int inTrash = 0;  // folders whose items are deleted, though cleaning moves to the trash
    bool blocked = false;
    for (const Choice &choice : choices) {
        count += static_cast<int>(choice.paths.size());
        bytes += choice.bytes;
        const Folder *f = m_store->folder(choice.folderId);
        if (f && CleanChoice::forFolder(m_method, f->path) != m_method)
            ++inTrash;
        blocked = blocked || isBusy(choice.folderId);
    }
    int busy = 0;
    for (const Folder &f : m_store->foldersIn(m_groupIds)) {
        if (f.kind != Folder::Kind::Watch && isBusy(f.id))
            ++busy;
    }

    m_summary->setText(tr("%n item(s) selected, %1 in all", nullptr, count).arg(Format::bytes(bytes)));
    const bool deletes = m_method == CleanMethod::Delete
                         || (inTrash > 0 && inTrash == static_cast<int>(choices.size()));
    m_note->setText(deletes ? tr("The selected items are deleted for good. This cannot be undone.")
                    : inTrash > 0
                        ? tr("The selected items move to the %1. What is already in a trash is "
                             "deleted for good.")
                              .arg(CleanChoice::trashName())
                        : tr("The selected items move to the %1.").arg(CleanChoice::trashName()));
    m_spinner->setRunning(busy > 0);
    m_status->setText(busy == 0 ? QString()
                      : blocked ? tr("Working on %n folder(s)… Cleaning can start when that is done.",
                                     nullptr, busy)
                                : tr("Working on %n folder(s)…", nullptr, busy));
    m_cleanButton->setText(CleanChoice::confirmText(deletes));
    m_cleanButton->setEnabled(!choices.isEmpty() && !blocked);
    m_selectAll->setEnabled(m_tree->topLevelItemCount() > 0);
    m_selectNone->setEnabled(m_tree->topLevelItemCount() > 0);
}
