#include "AppsDialog.h"

#include "Format.h"
#include "ItemCheckStyle.h"
#include "model/Store.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int NameColumn = 0;
constexpr int UnusedColumn = 1;
constexpr int ChoiceColumn = 2;
constexpr int PathColumn = 3;

bool isAdded(const Store *store, const QString &appId)
{
    const QList<Folder> &folders = store->folders();
    return std::any_of(folders.cbegin(), folders.cend(), [&appId](const Folder &f) {
        return f.kind == Folder::Kind::App && f.app == appId;
    });
}
} // namespace

QList<AppsDialog::App> AppsDialog::find()
{
    QList<App> apps;
    for (const AppCleaner *cleaner : AppCleaners::installed())
        apps.append(App{cleaner, cleaner->root(AppCleaners::currentSystem())});
    return apps;
}

AppsDialog::AppsDialog(Store *store, const QList<App> &apps, QWidget *parent)
    : QDialog(parent)
    , m_apps(apps)
    , m_list(new QTreeWidget(this))
    , m_note(new QLabel(this))
    , m_cancel(std::make_shared<std::atomic_bool>(false))
{
    setWindowTitle(tr("Add apps"));
    resize(680, 360);
    m_pool.setMaxThreadCount(1);

    auto *hint = new QLabel(tr("Apps found on this computer whose data can be checked for what is "
                               "no longer needed. Nothing is deleted until you clean it."),
                            this);
    hint->setWordWrap(true);

    m_list->setHeaderLabels({tr("App"), tr("Unused"), tr("Your choice"), tr("Path")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->header()->setStretchLastSection(true);
    ItemCheckStyle::apply(m_list);
    for (const App &app : m_apps) {
        auto *item = new QTreeWidgetItem(m_list);
        item->setText(PathColumn, QDir::toNativeSeparators(app.root));
        if (isAdded(store, app.cleaner->id())) {
            item->setText(NameColumn, tr("%1 (already in the list)").arg(app.cleaner->name()));
            item->setFlags(item->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable));
            item->setCheckState(NameColumn, Qt::Unchecked);
            continue;
        }
        item->setText(NameColumn, app.cleaner->name());
        item->setCheckState(NameColumn, Qt::Checked);
        item->setText(UnusedColumn, tr("Scanning…"));

        QStringList parts;
        for (const AppCleaner::Part &part : app.cleaner->parts())
            parts.append(part.id);
        const int row = m_list->indexOfTopLevelItem(item);
        m_pool.start([this, row, parts, id = app.cleaner->id(), root = app.root, cancel = m_cancel] {
            const ScanResult r =
                AppCleaners::scan(id, root, parts, [cancel] { return cancel->load(); });
            qint64 choice = 0;
            for (const Finding &f : r.findings) {
                if (f.verdict == Verdict::Choice)
                    choice += f.bytes;
            }
            // The destructor waits for this thread, so `this` is still there. A call queued to a
            // deleted dialog is dropped.
            QMetaObject::invokeMethod(this, [this, row, r, choice] {
                QTreeWidgetItem *scanned = m_list->topLevelItem(row);
                scanned->setText(UnusedColumn,
                                 r.error.isEmpty() ? Format::bytes(r.cleanableBytes) : r.error);
                scanned->setText(ChoiceColumn,
                                 r.error.isEmpty() ? Format::bytes(choice) : QString());
            });
        });
    }
    m_list->setColumnWidth(NameColumn, 200);
    m_list->setColumnWidth(UnusedColumn, 100);
    m_list->setColumnWidth(ChoiceColumn, 100);
    connect(m_list, &QTreeWidget::itemChanged, this, &AppsDialog::updateButtons);
    connect(m_list, &QTreeWidget::currentItemChanged, this, &AppsDialog::updateNote);

    m_note->setWordWrap(true);
    if (m_apps.isEmpty())
        m_note->setText(tr("No supported apps were found on this computer."));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText(tr("&Add"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(hint);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_note);
    layout->addWidget(buttons);

    if (m_list->topLevelItemCount() > 0)
        m_list->setCurrentItem(m_list->topLevelItem(0));
    updateButtons();
}

AppsDialog::~AppsDialog()
{
    m_cancel->store(true);
    m_pool.waitForDone();
}

QList<AppsDialog::App> AppsDialog::chosen() const
{
    QList<App> result;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *item = m_list->topLevelItem(i);
        if ((item->flags() & Qt::ItemIsEnabled) && item->checkState(NameColumn) == Qt::Checked)
            result.append(m_apps.at(i));
    }
    return result;
}

void AppsDialog::updateNote()
{
    const int row = m_list->indexOfTopLevelItem(m_list->currentItem());
    if (row >= 0)
        m_note->setText(m_apps.at(row).cleaner->description());
}

void AppsDialog::updateButtons()
{
    m_ok->setEnabled(!chosen().isEmpty());
}
