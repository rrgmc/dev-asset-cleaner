#include "CleanDetailsDialog.h"

#include "CleanChoice.h"
#include "FindingsView.h"
#include "ItemsDialog.h"
#include "Spinner.h"
#include "SubfolderPanel.h"
#include "clean/Monitor.h"
#include "model/Store.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

CleanDetailsDialog::CleanDetailsDialog(Store *store, Monitor *monitor, const QUuid &folderId,
                                       Tab tab, QWidget *parent)
    : QDialog(parent)
    , m_store(store)
    , m_monitor(monitor)
    , m_folderId(folderId)
    , m_tabs(new QTabWidget(this))
    , m_cleanButton(new QPushButton(tr("&Clean…")))
    , m_spinner(new SpinnerWidget(this))
    , m_status(new QLabel(this))
{
    const Folder *f = m_store->folder(folderId);
    const bool watched = f && f->kind == Folder::Kind::Watch;
    setWindowTitle((watched ? tr("Subfolders of %1") : tr("What cleaning %1 deletes"))
                       .arg(f ? f->name : QString()));
    resize(720, 520);

    const bool app = f && f->kind == Folder::Kind::App;
    if (app) {
        resize(860, 560);
        m_findings = new FindingsView;
        auto *page = new QWidget;
        (new QVBoxLayout(page))->addWidget(m_findings);
        m_tabs->addTab(page, tr("&Items"));
        connect(m_findings, &FindingsView::checkedChanged, this,
                &CleanDetailsDialog::updateCleanButton);
    } else if (!watched) {
        m_items = new ItemsView;
        // A Whole folder deletes everything in it, often thousands of items: show only the totals.
        m_items->setSummaryOnly(f && f->kind == Folder::Kind::Whole);
        auto *itemsPage = new QWidget;
        auto *itemsLayout = new QVBoxLayout(itemsPage);
        itemsLayout->addWidget(m_items);
        m_tabs->addTab(itemsPage, tr("&Items"));
    }
    if (f && f->listsSubfolders()) {
        m_subfolderPage = new QWidget;
        // Holds the panel once the tab is first shown.
        new QVBoxLayout(m_subfolderPage);
        m_tabs->addTab(m_subfolderPage, tr("&Subfolders"));
        connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
            if (m_tabs->widget(index) == m_subfolderPage)
                subfolderPanel();
        });
    }

    m_status->setTextFormat(Qt::PlainText);  // it can hold the name of a folder
    m_status->setWordWrap(true);

    updateItems();
    updateCleanButton();
    updateStatus();
    connect(m_monitor, &Monitor::folderChanged, this, [this](const QUuid &id) {
        if (id != m_folderId)
            return;
        updateItems();
        updateCleanButton();
        updateStatus();
    });
    connect(m_monitor, &Monitor::cleaned, this,
            [this](const QUuid &id, const CleanResult &result) {
                if (id != m_folderId)
                    return;
                const Folder *folder = m_store->folder(id);
                m_message = CleanChoice::doneMessage(result, folder ? folder->name : QString());
                updateStatus();
            });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->addButton(m_cleanButton, QDialogButtonBox::ActionRole);
    // Enter must not clean: Close stays the default button.
    m_cleanButton->setAutoDefault(false);
    m_cleanButton->setVisible(!watched);
    buttons->button(QDialogButtonBox::Close)->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_cleanButton, &QPushButton::clicked, this,
            [this] { emit cleanRequested(m_folderId); });

    auto *statusRow = new QHBoxLayout;
    statusRow->addWidget(m_spinner);
    statusRow->addWidget(m_status, 1);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs, 1);
    layout->addLayout(statusRow);
    layout->addWidget(buttons);

    showTab(tab);
}

void CleanDetailsDialog::showTab(Tab tab)
{
    if (tab == Tab::Subfolders && m_subfolderPage) {
        m_tabs->setCurrentWidget(m_subfolderPage);
        subfolderPanel();  // no currentChanged when it is the only tab
    } else if (tab == Tab::Items && (m_items || m_findings)) {
        m_tabs->setCurrentIndex(0);
    }
}

SubfolderPanel *CleanDetailsDialog::subfolderPanel()
{
    if (!m_subfolders && m_subfolderPage) {
        m_subfolders = new SubfolderPanel(m_store, m_monitor, m_folderId, m_subfolderPage);
        m_subfolders->setConfirmCleaning(m_confirmCleaning);
        m_subfolderPage->layout()->setContentsMargins(0, 0, 0, 0);
        m_subfolderPage->layout()->addWidget(m_subfolders);
    }
    return m_subfolders;
}

void CleanDetailsDialog::setConfirmCleaning(bool confirm)
{
    m_confirmCleaning = confirm;
    if (m_subfolders)
        m_subfolders->setConfirmCleaning(confirm);
}

void CleanDetailsDialog::updateItems()
{
    const Folder *f = m_store->folder(m_folderId);
    if (f && m_items)
        m_items->setResult(f->path, m_monitor->result(m_folderId));
    if (f && m_findings)
        m_findings->setResult(m_monitor->result(m_folderId));
}

void CleanDetailsDialog::updateCleanButton()
{
    // The same rule as the folder list's Clean button (FolderModel::CanCleanRole), but for what is
    // checked in an App folder.
    const ScanResult r = m_monitor->result(m_folderId);
    m_cleanButton->setEnabled(m_store->folder(m_folderId)
                              && m_monitor->state(m_folderId) == Monitor::State::Idle
                              && r.valid
                              && (m_findings ? !m_findings->checkedPaths().isEmpty()
                                             : r.cleanableBytes > 0));
}

void CleanDetailsDialog::updateStatus()
{
    const Monitor::State state = m_monitor->state(m_folderId);
    m_spinner->setRunning(state != Monitor::State::Idle);
    switch (state) {
    case Monitor::State::Cleaning:
        m_message.clear();  // of the cleaning before
        m_status->setText(tr("Cleaning…"));
        break;
    case Monitor::State::Scanning:
        m_status->setText(tr("Scanning…"));
        break;
    case Monitor::State::Idle:
        m_status->setText(m_message);
        break;
    }
}
