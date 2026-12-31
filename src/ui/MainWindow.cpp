#include "MainWindow.h"

#include "AppInfo.h"
#include "CleanAllDialog.h"
#include "CleanChoice.h"
#include "AppsDialog.h"
#include "DetectDialog.h"
#include "ExcludeDialog.h"
#include "FindingsView.h"
#include "FreeSpaceDialog.h"
#include "SystemFoldersDialog.h"
#include "FolderDialog.h"
#include "FolderListView.h"
#include "FolderModel.h"
#include "Format.h"
#include "GroupListView.h"
#include "GroupModel.h"
#include "Icons.h"
#include "ItemsDialog.h"
#include "CleanDetailsDialog.h"
#include "LoginItem.h"
#include "model/TestMode.h"
#include "SettingsDialog.h"
#include "Spinner.h"
#include "TrayIcon.h"
#include "UsagePanel.h"
#include "WindowPlacement.h"
#include "TypesDialog.h"
#include "clean/KnownCaches.h"
#include "clean/Monitor.h"
#include "model/Store.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <utility>

#include "Desktop.h"

namespace {
constexpr int MessageTimeoutMs = 5000;
constexpr int ErrorTimeoutMs = 15000;
constexpr int TrayAttempts = 30;
constexpr int TrayRetryMs = 2000;
// How long after losing activation a tray click still counts as one on the window in front.
constexpr int TrayClickMs = 1500;

constexpr int MaxFailuresShown = 10;

QString warningMark()
{
    return QStringLiteral("⚠ ");
}

// The command that opens the subfolders of `f`, which may be null. In a Watch folder there is
// nothing to clean.
QString subfoldersText(const Folder *f)
{
    return f && f->kind == Folder::Kind::Watch ? MainWindow::tr("Show s&ubfolders…")
                                               : MainWindow::tr("Clean s&ubfolders…");
}

QString inWarningsText()
{
    return MainWindow::tr("Include in &warnings");
}
} // namespace

MainWindow::MainWindow(Store *store, Monitor *monitor, QWidget *parent)
    : QMainWindow(parent)
    , m_store(store)
    , m_monitor(monitor)
    , m_model(new FolderModel(store, monitor, this))
    , m_list(new FolderListView(m_model, this))
    , m_groupModel(new GroupModel(store, monitor, this))
    , m_groups(new GroupListView(m_groupModel, this))
    , m_filter(new QLineEdit(this))
    , m_summary(new QLabel(this))
    , m_lowSpace(new QLabel(this))
    , m_busy(new SpinnerWidget(this))
{
    setWindowTitle(TestMode::appTitle(AppInfo::displayName()));
    setWindowIcon(Icons::appIcon());
    resize(900, 560);

    m_filter->setPlaceholderText(
        tr("Filter by name or path (%1)")
            .arg(QKeySequence(Qt::CTRL | Qt::Key_F).toString(QKeySequence::NativeText)));
    m_filter->setClearButtonEnabled(true);
    m_filter->installEventFilter(this);
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        const QUuid id = currentId();
        m_model->setFilter(text);
        m_list->selectId(id);
        updateFolderActions();
    });

    connect(m_list, &FolderListView::cleanRequested, this,
            [this](const QUuid &id) { cleanFolder(id); });
    connect(m_list, &FolderListView::editRequested, this, &MainWindow::editFolder);
    connect(m_list, &FolderListView::inWarningsRequested, this, &MainWindow::setInWarnings);
    connect(m_list, &FolderListView::detailsRequested, this,
            [this](const QUuid &id) {
                const Folder *f = m_store->folder(id);
                if (!f)
                    return;
                // Cleaning deletes nothing in a Watch folder: it has only its subfolders to show.
                if (f->kind != Folder::Kind::Watch)
                    showCleanDetails(id, CleanDetailsDialog::Tab::Items);
                else if (f->listsSubfolders())
                    showCleanDetails(id, CleanDetailsDialog::Tab::Subfolders);
                else
                    editFolder(id);
            });
    connect(m_list, &FolderListView::folderContextMenu, this, &MainWindow::showContextMenu);
    connect(m_list, &FolderListView::currentFolderChanged, this, &MainWindow::updateFolderActions);
    connect(m_list, &FolderListView::filesDropped, this, [this](const QStringList &paths) {
        for (const QString &p : paths)
            addFolderPath(p, Folder::Kind::Whole);
    });
    connect(m_groups, &GroupListView::selectionChangedIds, this, &MainWindow::onGroupsSelected);
    connect(m_groups, &GroupListView::groupContextMenu, this, &MainWindow::showGroupContextMenu);
    connect(m_groups, &GroupListView::deleteRequested, this, &MainWindow::removeGroups);
    connect(m_groups, &GroupListView::foldersDropped, this, &MainWindow::moveFoldersToGroup);
    connect(m_groups, &GroupListView::groupMoveRequested, this,
            [this](const QUuid &id, const QUuid &targetId, bool after) {
                m_store->moveGroupNextTo(id, targetId, after);
                m_groups->selectId(id);
            });
    connect(m_list, &FolderListView::folderMoveRequested, this,
            [this](const QUuid &id, const QUuid &targetId, bool after) {
                m_store->moveNextTo(id, targetId, after);
                m_list->selectId(id);
            });
    connect(m_groups, &GroupListView::filesDropped, this,
            [this](const QStringList &paths, const QUuid &groupId) {
                for (const QString &p : paths)
                    addFolderPath(p, Folder::Kind::Whole, {}, {}, groupId);
            });
    connect(m_list, &FolderListView::typed, this, [this](const QString &text) {
        m_filter->setFocus(Qt::ShortcutFocusReason);
        m_filter->setText(m_filter->text() + text);
    });

    connect(m_store, &Store::changed, this, &MainWindow::updateFolderActions);
    connect(m_store, &Store::changed, this, &MainWindow::updateGroupActions);
    connect(m_store, &Store::changed, this, &MainWindow::updateSummary);
    connect(m_store, &Store::saveFailed, this, [this](const QString &error) {
        showMessage(tr("Could not save %1: %2")
                        .arg(QDir::toNativeSeparators(m_store->filePath()), error),
                    true);
    });
    connect(m_monitor, &Monitor::folderChanged, this, &MainWindow::updateFolderActions);
    connect(m_monitor, &Monitor::summaryChanged, this, &MainWindow::updateSummary);
    connect(m_monitor, &Monitor::cleaned, this, &MainWindow::onCleaned);
    connect(m_monitor, &Monitor::cleanRefused, this, [this](const QUuid &id, const QString &reason) {
        const Folder *f = m_store->folder(id);
        QMessageBox::warning(this, tr("Clean"),
                             tr("%1 was not cleaned. %2").arg(f ? f->name : QString(), reason));
    });

    // Groups on the left, the selected groups' folders on the right.
    auto *right = new QWidget(this);
    auto *layout = new QVBoxLayout(right);
    // The filter sits above the folder list, not in the toolbar, which the usage panel fills.
#ifdef Q_OS_MACOS
    layout->setContentsMargins(0, 10, 12, 12);
#else
    layout->setContentsMargins(0, 8, 8, 0);
#endif
    layout->addWidget(m_filter);
    layout->setSpacing(6);
    layout->addWidget(m_list, 1);

    auto *left = new QWidget(this);
    auto *leftLayout = new QVBoxLayout(left);
#ifdef Q_OS_MACOS
    leftLayout->setContentsMargins(12, 10, 0, 12);
#else
    leftLayout->setContentsMargins(8, 8, 0, 0);
#endif
    leftLayout->addWidget(m_groups);
    m_groups->setMinimumWidth(120);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->addWidget(left);
    m_splitter->addWidget(right);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({200, 700});
    setCentralWidget(m_splitter);
    Desktop::styleStatusBar(statusBar());
    m_busy->setToolTip(tr("Scanning or cleaning folders"));
    statusBar()->addPermanentWidget(m_busy);
    statusBar()->addPermanentWidget(m_summary);
    // Disks below the free space warning get an item of their own, shown only while any is low.
    // Its colour is the most serious level among the disks.
    m_lowSpace->setObjectName(QStringLiteral("lowSpace"));
    m_lowSpace->setToolTip(tr("Free space is low, by the levels in the settings"));
    m_lowSpace->hide();
    statusBar()->addPermanentWidget(m_lowSpace);

    createActions();
    createTray();
    {
        QSettings settings;
        setGroupSort(Sorting::fromId(settings.value(QStringLiteral("view/groupSort")).toString()));
        setFolderSort(Sorting::fromId(settings.value(QStringLiteral("view/folderSort")).toString()));
    }
    if (m_groupModel->rowCount() > 0)
        m_groups->selectId(m_groupModel->idAt(0));
    onGroupsSelected();

    // The window's geometry is restored when it is first shown (restoreSavedGeometry).
    QSettings settings;
    m_splitter->restoreState(settings.value(QStringLiteral("window/splitter")).toByteArray());
}

MainWindow::~MainWindow()
{
    saveGeometryState();
}

void MainWindow::createActions()
{
    QMenu *file = menuBar()->addMenu(tr("&File"));
    QAction *add = file->addAction(tr("Add &folder…"), this,
                                   [this] { addFolder(Folder::Kind::Whole); });
    add->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_N));
    QAction *detect = file->addAction(tr("Add &matching folders…"), this,
                                      [this] { detectTypes(); });
    detect->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    QAction *watch = file->addAction(tr("Add &watch-only folder…"), this,
                                     [this] { addFolder(Folder::Kind::Watch); });
    QAction *system =
        file->addAction(tr("Add &system folders…"), this, &MainWindow::addSystemFolders);
    if (AppCleaners::anyFor(AppCleaners::currentSystem()))
        m_addActions << file->addAction(tr("Add &apps…"), this, &MainWindow::addApps);
    QMenu *addKnown = file->addMenu(tr("Add a &tool cache"));
    connect(addKnown, &QMenu::aboutToShow, this, [this, addKnown] {
        addKnown->clear();
        fillAddMenu(addKnown);
    });
    QAction *find = file->addAction(tr("&Filter"), this, [this] {
        m_filter->setFocus(Qt::ShortcutFocusReason);
        m_filter->selectAll();
    });
    find->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F));
    m_addActions << add << detect << watch << system << addKnown->menuAction();
    file->addSeparator();
    QAction *hide = file->addAction(tr("&Hide window"), this, &MainWindow::hideWindow);
    hide->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W));
    QAction *quit = file->addAction(tr("&Quit"), qApp, &QApplication::quit);
    quit->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    quit->setMenuRole(QAction::QuitRole);

    QMenu *folder = menuBar()->addMenu(tr("F&older"));
    m_cleanAction = folder->addAction(tr("&Clean…"), this, [this] { cleanFolder(currentId()); });
    m_cleanAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    QAction *rescan = folder->addAction(tr("&Rescan"), this, &MainWindow::rescanFolder);
    rescan->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    m_itemsAction = folder->addAction(tr("&Show what cleaning deletes…"), this, [this] {
        showCleanDetails(currentId(), CleanDetailsDialog::Tab::Items);
    });
    m_itemsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    m_subfoldersAction = folder->addAction(subfoldersText(nullptr), this,
                                           [this] {
        showCleanDetails(currentId(), CleanDetailsDialog::Tab::Subfolders);
    });
    m_subfoldersAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    folder->addSeparator();
    QAction *open = folder->addAction(tr("&Open folder"), this, [this] { openFolder(currentId()); });
    open->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_O));
    // The filter field keeps its own Copy: a focused line edit claims the shortcut first.
    QAction *copy = folder->addAction(tr("Copy &path"), this, [this] { copyPath(currentId()); });
    copy->setShortcut(QKeySequence(QKeySequence::Copy));
    folder->addSeparator();
    m_moveMenu = folder->addMenu(tr("Move to &group"));
    connect(m_moveMenu, &QMenu::aboutToShow, this, [this] {
        m_moveMenu->clear();
        fillMoveMenu(m_moveMenu, currentId());
    });
    folder->addSeparator();
    QAction *edit = folder->addAction(tr("&Edit…"), this, [this] { editFolder(currentId()); });
    edit->setShortcut(QKeySequence(Qt::Key_F2));
    m_inWarningsAction = folder->addAction(inWarningsText());
    m_inWarningsAction->setCheckable(true);
    // Not toggled(): that also comes when another folder is selected.
    connect(m_inWarningsAction, &QAction::triggered, this,
            [this](bool checked) { setInWarnings(currentId(), checked); });
    QAction *remove = folder->addAction(tr("Re&move…"), this, &MainWindow::removeFolder);
    remove->setShortcuts({QKeySequence(QKeySequence::Delete), QKeySequence(Qt::CTRL | Qt::Key_Backspace)});
    QAction *up = folder->addAction(tr("Move &up"), this, [this] {
        const QUuid id = currentId();
        m_store->moveBy(id, -1);
        m_list->selectId(id);
    });
    up->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Up));
    QAction *down = folder->addAction(tr("Move &down"), this, [this] {
        const QUuid id = currentId();
        m_store->moveBy(id, 1);
        m_list->selectId(id);
    });
    down->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Down));
    m_folderActions << rescan << open << copy << m_moveMenu->menuAction() << edit
                    << m_inWarningsAction << remove;
    m_folderMoveActions << up << down;

    QMenu *groupMenu = menuBar()->addMenu(tr("&Group"));
    QAction *newGroup = groupMenu->addAction(tr("&New group"), this, &MainWindow::addGroup);
    newGroup->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    QAction *renameGroup =
        groupMenu->addAction(tr("&Rename"), this, [this] { m_groups->renameCurrent(); });
    QAction *deleteGroup = groupMenu->addAction(tr("&Delete…"), this, &MainWindow::removeGroups);
    groupMenu->addSeparator();
    m_cleanAllAction = groupMenu->addAction(tr("&Clean the selected groups…"), this,
                                            [this] { cleanAll(false); });
    m_cleanAllAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K));
    // Shift held for these shortcuts does not mean "delete directly"; only Shift-clicks do.
    CleanChoice::ignoreShiftInShortcuts(m_cleanAction);
    CleanChoice::ignoreShiftInShortcuts(m_cleanAllAction);
    QAction *rescanAll = groupMenu->addAction(tr("Re&scan the selected groups"), this,
                                              [this] { m_monitor->rescanGroups(selectedGroups()); });
    rescanAll->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R), QKeySequence(Qt::Key_F5)});
    groupMenu->addSeparator();
    QAction *groupUp = groupMenu->addAction(tr("Move &up"), this, [this] { moveGroup(-1); });
    groupUp->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Up));
    QAction *groupDown = groupMenu->addAction(tr("Move do&wn"), this, [this] { moveGroup(1); });
    groupDown->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Down));
    m_groupActions << renameGroup << deleteGroup << rescanAll;
    m_groupMoveActions << groupUp << groupDown;

    QMenu *view = menuBar()->addMenu(tr("&View"));
    m_groupSortActions = addSortMenu(view, tr("Sort &groups by"),
                                     [this](SortOrder order) { setGroupSort(order); });
    m_folderSortActions = addSortMenu(view, tr("Sort &folders by"),
                                      [this](SortOrder order) { setFolderSort(order); });

    QMenu *tools = menuBar()->addMenu(tr("&Tools"));
    m_cleanEverythingAction =
        tools->addAction(tr("Clean &everything…"), this, [this] { cleanAll(true); });
    tools->addAction(tr("Rescan e&verything"), m_monitor, &Monitor::rescanAll);
    tools->addSeparator();
    QAction *types = tools->addAction(tr("Cleaner &types…"), this, &MainWindow::editTypes);
    QAction *freeSpace = tools->addAction(tr("&Free space…"), this, [this] {
        FreeSpaceDialog dialog(m_store, m_monitor, this);
        dialog.exec();
    });
    QAction *settings = tools->addAction(tr("&Settings…"), this, &MainWindow::editSettings);
    settings->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
    settings->setMenuRole(QAction::PreferencesRole);

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    QAction *checkUpdates = help->addAction(tr("Check for &updates…"), this,
                                            &MainWindow::checkForUpdatesRequested);
    // macOS puts it in the application menu, under About.
    checkUpdates->setMenuRole(QAction::ApplicationSpecificRole);
    QAction *about = help->addAction(tr("&About %1").arg(AppInfo::displayName()), this,
                                     &MainWindow::showAbout);
    about->setMenuRole(QAction::AboutRole);
    QAction *aboutQt = help->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);
    aboutQt->setMenuRole(QAction::AboutQtRole);

    add->setIcon(Icons::toolIcon(QIcon::ThemeIcon::FolderNew));
    edit->setIcon(Icons::toolIcon(QIcon::ThemeIcon::DocumentProperties));
    remove->setIcon(Icons::toolIcon(QIcon::ThemeIcon::ListRemove));
    rescan->setIcon(Icons::toolIcon(QIcon::ThemeIcon::ViewRefresh));
    m_cleanAction->setIcon(Icons::toolIcon(QIcon::ThemeIcon::EditClear));
    m_cleanAllAction->setIcon(Icons::toolIcon(QIcon::ThemeIcon::EditDelete));
    types->setIcon(Icons::toolIcon(QIcon::ThemeIcon::FormatJustifyLeft));
    settings->setIcon(Icons::toolIcon(QIcon::ThemeIcon::DocumentPageSetup));
    freeSpace->setIcon(Icons::toolIcon(QIcon::ThemeIcon::DriveHarddisk));

    // The toolbar repeats the most used commands, with shorter labels than the menus.
    QToolBar *toolbar = addToolBar(tr("Toolbar"));
    toolbar->setObjectName(QStringLiteral("toolbar"));
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->setIconSize(QSize(16, 16));
    toolbar->setContextMenuPolicy(Qt::PreventContextMenu);
    const auto addButton = [toolbar](QAction *action, const QString &label) {
        // Icon-only buttons take their tooltip from the icon text.
        action->setIconText(label);
        toolbar->addAction(action);
        if (QWidget *button = toolbar->widgetForAction(action))
            button->setFocusPolicy(Qt::NoFocus);
    };
    addButton(add, tr("Add folder"));
    // The Add button also offers the tool caches found on this computer.
    if (auto *addButtonWidget = qobject_cast<QToolButton *>(toolbar->widgetForAction(add))) {
        auto *menu = new QMenu(addButtonWidget);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] {
            menu->clear();
            menu->addAction(tr("Group"), this, &MainWindow::addGroup);
            menu->addSeparator();
            menu->addAction(tr("Folder…"), this, [this] { addFolder(Folder::Kind::Whole); })
                ->setToolTip(Folder::kindDescription(Folder::Kind::Whole));
            menu->addAction(tr("Matching folders…"), this, [this] { detectTypes(); })
                ->setToolTip(Folder::kindDescription(Folder::Kind::Matching));
            menu->addAction(tr("Watch-only folder…"), this,
                            [this] { addFolder(Folder::Kind::Watch); })
                ->setToolTip(Folder::kindDescription(Folder::Kind::Watch));
            menu->setToolTipsVisible(true);
            menu->addAction(tr("System folders…"), this, &MainWindow::addSystemFolders);
            if (AppCleaners::anyFor(AppCleaners::currentSystem())) {
                menu->addAction(tr("Apps…"), this, &MainWindow::addApps)
                    ->setToolTip(Folder::kindDescription(Folder::Kind::App));
            }
            menu->addSeparator();
            fillAddMenu(menu);
        });
        addButtonWidget->setMenu(menu);
        addButtonWidget->setPopupMode(QToolButton::MenuButtonPopup);
    }
    addButton(edit, tr("Edit"));
    addButton(remove, tr("Remove"));
    toolbar->addSeparator();
    // The sort buttons open the View menu's sort submenus.
    m_groupSortButton = new QAction(Icons::sortGroupsIcon(), tr("Sort groups"), this);
    m_folderSortButton = new QAction(Icons::sortFoldersIcon(), tr("Sort folders"), this);
    for (auto [action, actions] : {std::pair{m_groupSortButton, m_groupSortActions},
                                   std::pair{m_folderSortButton, m_folderSortActions}}) {
        action->setMenu(static_cast<QMenu *>(actions->parent()));
        toolbar->addAction(action);
        if (auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action))) {
            button->setPopupMode(QToolButton::InstantPopup);
            button->setFocusPolicy(Qt::NoFocus);
        }
    }
    updateSortButtons();
    toolbar->addSeparator();
    addButton(rescan, tr("Rescan"));
    addButton(m_cleanAction, tr("Clean"));
    toolbar->addSeparator();
    addButton(m_cleanAllAction, tr("Clean the selected groups"));
    addButton(freeSpace, tr("Free space"));
    // The usage panel sits at the right edge.
    auto *usageSpacer = new QWidget(toolbar);
    usageSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(usageSpacer);
    toolbar->addSeparator();
    m_usage = new UsagePanel(toolbar);
    toolbar->addWidget(m_usage);

    // The usage panel sets the toolbar's height, which stretches the buttons. Bigger icons and
    // a matching width keep them square.
    const int side = m_usage->sizeHint().height();
    // Windows draws its theme icons in steps of 4 px (16, 20, 24); in between they draw smaller.
    const int icon = qMax(16, (side / 2 - 2) / 4 * 4);
    toolbar->setIconSize(QSize(icon, icon));
    // A button with a menu arrow gets the arrow's width on top, so its icon has the same square.
    const int plainWidth = toolbar->widgetForAction(edit)->sizeHint().width();
    for (QAction *action : toolbar->actions()) {
        if (auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)))
            button->setMinimumWidth(side + button->sizeHint().width() - plainWidth);
    }

    // Tooltips name the command and its shortcut.
    for (QAction *action : toolbar->actions()) {
        if (action->isSeparator())
            continue;
        const auto updateTip = [action] {
            const QString keys = action->shortcut().toString(QKeySequence::NativeText);
            const QString tip = keys.isEmpty() ? action->iconText()
                                               : QStringLiteral("%1 (%2)").arg(action->iconText(), keys);
            if (action->toolTip() != tip)
                action->setToolTip(tip);
        };
        connect(action, &QAction::changed, this, updateTip);
        updateTip();
    }

    setUnifiedTitleAndToolBarOnMac(true);  // only macOS has a unified title and toolbar
}

void MainWindow::fillAddMenu(QMenu *menu)
{
    const QList<KnownCache> caches = KnownCaches::find();
    if (caches.isEmpty()) {
        menu->addAction(tr("No tool caches found"))->setEnabled(false);
        return;
    }
    for (const KnownCache &cache : caches) {
        const bool present = m_store->folderWithPath(cache.path) != nullptr;
        QAction *a = menu->addAction(
            tr("%1  (%2)").arg(cache.name, QDir::toNativeSeparators(cache.path)), this,
            [this, cache] { addCache(cache); });
        a->setEnabled(!present);
    }
}

void MainWindow::addCache(const KnownCache &cache)
{
    if (!cache.note.isEmpty()) {
        QMessageBox box(QMessageBox::Information, tr("Add a tool cache"),
                        tr("Add %1?").arg(cache.name), QMessageBox::Cancel, this);
        box.setInformativeText(cache.note);
        QPushButton *add = box.addButton(tr("Add"), QMessageBox::AcceptRole);
        box.setDefaultButton(add);
        box.exec();
        if (box.clickedButton() != add)
            return;
    }
    addFolderPath(cache.path, Folder::Kind::Whole, {}, cache.name);
}

void MainWindow::createTray()
{
    if (!TrayIcon::isAvailable()) {
        // At sign-in the app can start before the taskbar; try again for a minute.
        if (++m_trayAttempts < TrayAttempts)
            QTimer::singleShot(TrayRetryMs, this, &MainWindow::createTray);
        return;
    }
    m_trayMenu = new QMenu(this);
    m_tray = new TrayIcon(Icons::trayIcon(), TestMode::appTitle(AppInfo::displayName()), m_trayMenu, this);
    connect(m_tray, &TrayIcon::triggered, this, &MainWindow::toggleVisible);
    updateTray();
    // Started hidden at sign-in: the app lives only in the tray. Checked once main() has had
    // the chance to show the window.
    QTimer::singleShot(0, this, [this] {
        if (!isVisible())
            m_tray->setDockIconVisible(false);
    });
}

void MainWindow::updateSummary()
{
    QStringList low;
    Severity worst = Severity::None;
    for (const Volume &v : m_monitor->volumes()) {
        if (v.low())
            low.append(tr("%1 free on %2").arg(Format::bytes(v.freeBytes), v.name));
        worst = (std::max)(worst, v.level);  // parenthesised for windows.h's max macro
    }
    if (worst != Severity::None) {
        QPalette palette = m_lowSpace->palette();
        palette.setColor(QPalette::WindowText, Icons::severityTextColor(worst));
        m_lowSpace->setPalette(palette);
    }
    const QList<QUuid> groups = selectedGroups();
    const qint64 groupCleanable = m_monitor->groupCleanableBytes(groups);
    const qint64 warningCleanable = m_monitor->warningCleanableBytes();
    QString text;
    if (m_store->groups().size() > 1 && !groups.isEmpty()) {
        text = tr("Selected: %1 to clean   ·   All: %2 to clean")
                   .arg(Format::bytes(groupCleanable), Format::bytes(m_monitor->cleanableBytes()));
    } else {
        text = tr("Folders: %1 to clean").arg(Format::bytes(m_monitor->cleanableBytes()));
    }
    if (warningCleanable != m_monitor->cleanableBytes())
        text += tr("   ·   In warnings: %1").arg(Format::bytes(warningCleanable));
    const std::optional<qint64> watched = m_monitor->watchedBytes();
    if (watched)
        text += tr("   ·   Watch only: %1 used").arg(Format::bytes(*watched));
    m_summary->setText(text);
    m_lowSpace->setText(warningMark() + low.join(QStringLiteral(", ")));
    m_lowSpace->setVisible(!low.isEmpty());
    m_busy->setRunning(m_monitor->isBusy());
    if (m_usage) {
        // The selection is worth its own column only when it is not every group.
        const bool partial = !groups.isEmpty() && groups.size() < m_store->groups().size();
        m_usage->setUsage(m_monitor->cleanableBytes(), groupCleanable, partial,
                          warningCleanable, m_monitor->warnings().cleanLevel, watched);
    }
    m_cleanAllAction->setEnabled(groupCleanable > 0);
    m_cleanEverythingAction->setEnabled(m_monitor->cleanableBytes() > 0);

    // The tray menu and icon follow, at most once per event loop turn.
    if (!m_trayUpdatePending) {
        m_trayUpdatePending = true;
        QTimer::singleShot(0, this, [this] {
            m_trayUpdatePending = false;
            updateTray();
        });
    }
}

void MainWindow::updateTray()
{
    if (!m_tray)
        return;
    const Warnings warnings = m_monitor->warnings();
    const QStringList reasons = warningReasons();

    // The menu: why the icon warns, each group's folders, each disk, then the commands. With
    // one group the folders are listed directly; with several, each group is a submenu.
    m_trayMenu->clear();
    for (const QString &reason : reasons)
        m_trayMenu->addAction(warningMark() + reason)->setEnabled(false);
    if (!reasons.isEmpty())
        m_trayMenu->addSeparator();
    const bool submenus = m_store->groups().size() > 1;
    QHash<QUuid, QMenu *> groupMenus;
    for (const Group &g : m_store->groups()) {
        if (!submenus)
            break;
        const bool large = std::any_of(warnings.largeFolders.cbegin(), warnings.largeFolders.cend(),
                                       [this, &g](const QUuid &id) {
                                           const Folder *f = m_store->folder(id);
                                           return f && f->groupId == g.id;
                                       });
        QMenu *menu = m_trayMenu->addMenu(
            QStringLiteral("%1%2: %3").arg(
                large ? warningMark() : QString(), g.name,
                tr("%1 to clean").arg(Format::bytes(m_monitor->groupCleanableBytes({g.id})))));
        groupMenus.insert(g.id, menu);
    }
    QList<QUuid> allGroups;
    for (const Group &g : m_store->groups())
        allGroups.append(g.id);
    for (const Folder &f : m_store->foldersIn(allGroups)) {
        const ScanResult r = m_monitor->result(f.id);
        const bool large = warnings.largeFolders.contains(f.id);
        QString detail;
        switch (m_monitor->state(f.id)) {
        case Monitor::State::Scanning:
            detail = tr("scanning…");
            break;
        case Monitor::State::Cleaning:
            detail = tr("cleaning…");
            break;
        case Monitor::State::Idle:
            if (!r.error.isEmpty())
                detail = r.error;
            else if (!r.valid)
                detail = tr("not scanned");
            else if (f.kind == Folder::Kind::Watch)
                detail = tr("%1 used").arg(Format::bytes(r.totalBytes));
            else
                detail = tr("%1 to clean").arg(Format::bytes(r.cleanableBytes));
            break;
        }
        const QUuid id = f.id;
        QMenu *menu = submenus ? groupMenus.value(f.groupId) : m_trayMenu;
        menu->addAction(
            QStringLiteral("%1%2: %3").arg(large ? warningMark() : QString(), f.name, detail), this,
            [this, id] {
                showAndFocus();
                selectFolder(id);
            });
    }
    for (QMenu *menu : std::as_const(groupMenus)) {
        if (menu->isEmpty())
            menu->addAction(tr("No folders"))->setEnabled(false);
    }
    if (!m_store->folders().isEmpty() || submenus)
        m_trayMenu->addSeparator();
    QStringList tipLines{TestMode::appTitle(AppInfo::displayName())};
    tipLines.append(tr("Folders: %1 to clean").arg(Format::bytes(m_monitor->cleanableBytes())));
    if (m_monitor->warningCleanableBytes() != m_monitor->cleanableBytes()) {
        tipLines.append(tr("In warnings: %1 to clean")
                            .arg(Format::bytes(m_monitor->warningCleanableBytes())));
    }
    for (const Volume &v : m_monitor->volumes()) {
        const QString line = tr("%1%2 free of %3 on %4")
                                 .arg(v.low() ? warningMark() : QString(), Format::bytes(v.freeBytes),
                                      Format::bytes(v.totalBytes), v.name);
        m_trayMenu->addAction(line)->setEnabled(false);
        tipLines.append(line);
    }
    for (const QString &reason : reasons)
        tipLines.append(warningMark() + reason);
    m_trayMenu->addSeparator();
    QAction *trayCleanAll = m_trayMenu->addAction(tr("Clean everything…"), this, [this] {
        showAndFocus();
        cleanAll(true);
    });
    trayCleanAll->setEnabled(m_monitor->cleanableBytes() > 0);
    m_trayMenu->addAction(tr("Rescan everything"), m_monitor, &Monitor::rescanAll);
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(tr("Show %1").arg(AppInfo::displayName()), this, &MainWindow::showAndFocus);
    m_trayMenu->addAction(tr("Settings…"), this, [this] {
        showAndFocus();
        editSettings();
    });
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(tr("Quit"), qApp, &QApplication::quit);

    m_tray->setIcon(Icons::trayIcon(),
                    Icons::trayBadges(warnings.cleanLevel, warnings.freeLevel));
    m_tray->setToolTip(tipLines.join(QLatin1Char('\n')));

    // Each warning notifies when its level rises to the settings' notify level or above, while
    // the window is hidden.
    const Settings &settings = m_store->settings();
    const auto rises = [](Severity level, Severity last, Severity from) {
        return from != Severity::None && level >= from && level > last;
    };
    QStringList notes;
    if (rises(warnings.freeLevel, m_lastFreeLevel, settings.freeAlert.notifyFrom)) {
        const auto worst = std::max_element(
            warnings.lowVolumes.cbegin(), warnings.lowVolumes.cend(),
            [](const Volume &a, const Volume &b) { return a.level < b.level; });
        notes.append(tr("Free space is low on %1 (%2).")
                         .arg(worst->name, severityName(warnings.freeLevel)));
    }
    if (rises(warnings.cleanLevel, m_lastCleanLevel, settings.cleanAlert.notifyFrom)) {
        // Watch folders over their own limit raise the level without any space to clean.
        const QStringList watched = watchedReasons(warnings);
        if (settings.cleanAlert.levelFor(m_monitor->warningCleanableBytes(), Alert::Direction::Above)
                == Severity::None
            && watched.size() == warnings.largeFolders.size()) {
            notes.append(watched);
        } else {
            notes.append(tr("%1 can be cleaned in the monitored folders (%2).")
                             .arg(Format::bytes(m_monitor->warningCleanableBytes()),
                                  severityName(warnings.cleanLevel)));
        }
    }
    m_lastFreeLevel = warnings.freeLevel;
    m_lastCleanLevel = warnings.cleanLevel;
    if (!notes.isEmpty() && !isVisible())
        m_tray->showWarning(AppInfo::displayName(), notes.join(QLatin1Char('\n')));
}

QStringList MainWindow::warningReasons() const
{
    const Warnings warnings = m_monitor->warnings();
    const Settings &settings = m_store->settings();
    const auto limit = [](const Alert &alert, Severity level) {
        return Format::bytes(alert.limits[static_cast<int>(level) - 1]);
    };
    QStringList reasons;
    for (const Volume &v : warnings.lowVolumes) {
        reasons.append(tr("Free space on %1 is %2, below %3 (%4).")
                           .arg(v.name, Format::bytes(v.freeBytes),
                                limit(settings.freeAlert, v.level), severityName(v.level)));
    }
    const Severity totalLevel =
        settings.cleanAlert.levelFor(m_monitor->warningCleanableBytes(), Alert::Direction::Above);
    if (totalLevel != Severity::None) {
        reasons.append(tr("The folders have %1 to clean, more than %2 (%3).")
                           .arg(Format::bytes(m_monitor->warningCleanableBytes()),
                                limit(settings.cleanAlert, totalLevel), severityName(totalLevel)));
    }
    for (const QUuid &id : warnings.largeFolders) {
        const Folder *f = m_store->folder(id);
        if (f && f->kind != Folder::Kind::Watch)
            reasons.append(tr("%1 has %2 to clean, more than %3.")
                               .arg(f->name, Format::bytes(m_monitor->result(id).cleanableBytes),
                                    Format::bytes(f->warnBytes)));
    }
    return reasons + watchedReasons(warnings);
}

QStringList MainWindow::watchedReasons(const Warnings &warnings) const
{
    QStringList reasons;
    for (const QUuid &id : warnings.largeFolders) {
        const Folder *f = m_store->folder(id);
        if (f && f->kind == Folder::Kind::Watch)
            reasons.append(tr("%1 uses %2, more than %3.")
                               .arg(f->name, Format::bytes(m_monitor->measuredBytes(*f)),
                                    Format::bytes(f->warnBytes)));
    }
    return reasons;
}

QUuid MainWindow::currentId() const
{
    const QUuid id = m_list->currentId();
    return m_store->folder(id) ? id : QUuid();
}

QList<QUuid> MainWindow::selectedGroups() const
{
    QList<QUuid> ids;
    for (const QUuid &id : m_groups->selectedIds()) {
        if (m_store->group(id))
            ids.append(id);
    }
    return ids;
}

QUuid MainWindow::currentGroup() const
{
    const QUuid id = m_groups->currentId();
    if (m_store->group(id))
        return id;
    const QList<QUuid> selected = selectedGroups();
    return selected.isEmpty() ? QUuid() : selected.first();
}

void MainWindow::onGroupsSelected()
{
    const QUuid id = currentId();
    m_model->setGroups(selectedGroups());
    if (!id.isNull())
        m_list->selectId(id);
    updateFolderActions();
    updateGroupActions();
    updateSummary();
}

void MainWindow::updateGroupActions()
{
    const bool hasGroup = !currentGroup().isNull();
    for (QAction *action : std::as_const(m_groupActions))
        action->setEnabled(hasGroup);
    for (QAction *action : std::as_const(m_groupMoveActions))
        action->setEnabled(hasGroup && m_groupModel->sortOrder() == SortOrder::Manual
                           && selectedGroups().size() == 1);
    for (QAction *action : std::as_const(m_addActions))
        action->setEnabled(hasGroup);
}

void MainWindow::selectFolder(const QUuid &id)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    if (!selectedGroups().contains(f->groupId))
        m_groups->selectId(f->groupId);
    m_filter->clear();
    m_list->selectId(id);
}

void MainWindow::updateFolderActions()
{
    const QUuid id = currentId();
    const bool hasFolder = !id.isNull();
    for (QAction *action : std::as_const(m_folderActions))
        action->setEnabled(hasFolder);
    for (QAction *action : std::as_const(m_folderMoveActions))
        action->setEnabled(hasFolder && m_model->sortOrder() == SortOrder::Manual);
    const ScanResult r = m_monitor->result(id);
    m_cleanAction->setEnabled(hasFolder && m_monitor->state(id) == Monitor::State::Idle
                              && r.valid && r.cleanableBytes > 0);
    const Folder *f = m_store->folder(id);
    m_itemsAction->setEnabled(f && f->kind != Folder::Kind::Watch);
    m_subfoldersAction->setEnabled(f && f->listsSubfolders());
    m_subfoldersAction->setText(subfoldersText(f));
    m_inWarningsAction->setChecked(f && f->inWarnings);
}

void MainWindow::showAbout()
{
    const QString version = QApplication::applicationVersion();
    QMessageBox box(this);
    box.setWindowTitle(tr("About %1").arg(AppInfo::displayName()));
    box.setIconPixmap(Icons::appIcon().pixmap(64, 64));
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<h3>%1 %2</h3>")
                    .arg(AppInfo::displayName().toHtmlEscaped(), version.toHtmlEscaped()));
    box.setInformativeText(
        tr("Watches the space folders use, and cleans build outputs and caches.")
        + QStringLiteral("<br><br>")
        + QStringLiteral("Rangel Reale &lt;<a href=\"mailto:%1\">%1</a>&gt;<br>"
                         "<a href=\"%2\">%2</a>")
              .arg(QStringLiteral("realerangel@gmail.com"), AppInfo::homepage()));
    box.setStandardButtons(QMessageBox::Ok);
    box.exec();
}

void MainWindow::showAndFocus()
{
    // The geometry saved for this monitor setup, on the first show or when the setup changed
    // while the window was hidden; otherwise back where it was hidden to the tray.
    if (restoreSavedGeometry())
        m_trayGeometry.reset();
    if (m_tray)
        m_tray->setDockIconVisible(true);
    if (!isVisible())
        returnToPlace();
    if (isMinimized())
        showNormal();
    else
        show();
    // The window stays on the desktop or Space it was hidden from, or left on; bring it, and so
    // the dialogs it owns, to the one the user is looking at.
    Desktop::moveToCurrentDesktop(this);
    raise();
    activateWindow();
    m_list->focusFirst();
}

void MainWindow::toggleVisible()
{
    const bool inFront = Desktop::isInFront(
        this, m_lostToTaskbar || (m_deactivated.isValid() && m_deactivated.elapsed() < TrayClickMs));
    if (isVisible() && !isMinimized() && inFront)
        hideWindow();
    else
        showAndFocus();
}

void MainWindow::hideWindow()
{
    saveGeometryState();
    if (m_tray || m_hidesToTray) {
        m_trayGeometry = normalGeometry();
        m_trayState = windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen);
        hide();
        if (m_tray)
            m_tray->setDockIconVisible(false);
    } else {
        showMinimized();
    }
}

// A monitor switched off, or taken by a KVM switch, leaves the system. Windows then lays the
// remaining screens out again and pushes a window that overlaps none of them onto them, hidden
// or shown; when the monitor returns it moves the shown windows back, but not the hidden ones.
// Qt follows those moves of a hidden window, so setting the kept geometry is a real move. Not
// restoreGeometry(): it finds the screen by its index in QGuiApplication::screens(), which
// changes when a monitor leaves and returns.
void MainWindow::returnToPlace()
{
    const std::optional<QRect> place = std::exchange(m_trayGeometry, std::nullopt);
    if (!place || !place->isValid() || !QGuiApplication::screenAt(place->center()))
        return;
    setGeometry(*place);
    // Setting the geometry ends the maximised state, so it is set again.
    setWindowState((windowState() & ~(Qt::WindowMaximized | Qt::WindowFullScreen)) | m_trayState);
}

namespace {
const QString LastSetupKey = QStringLiteral("window/lastSetup");
const QString GeometryField = QStringLiteral("geometry");
const QString MaximizedField = QStringLiteral("maximized");

QString placementKey(const QString &setup)
{
    return QStringLiteral("window/placements/") + setup;
}

QString currentSetup()
{
    QList<QRect> screens;
    for (const QScreen *s : QGuiApplication::screens())
        screens.append(s->geometry());
    return WindowPlacement::setupKey(screens);
}
} // namespace

bool MainWindow::restoreSavedGeometry()
{
    const QString setup = currentSetup();
    if (m_geometryRestored && (isVisible() || setup == m_geometrySetup))
        return false;
    const bool first = !m_geometryRestored;
    m_geometryRestored = true;
    m_geometrySetup = setup;

    QSettings settings;
    QVariantMap entry = settings.value(placementKey(setup)).toMap();
    // A setup never seen before starts from the last one, kept on these screens.
    if (entry.isEmpty())
        entry = settings.value(placementKey(settings.value(LastSetupKey).toString())).toMap();
    if (entry.isEmpty()) {
        // Saved by earlier versions, as Qt's saveGeometry().
        if (first)
            restoreGeometry(settings.value(QStringLiteral("window/geometry")).toByteArray());
        return first;
    }
    const QRect saved = entry.value(GeometryField).toRect();
    if (!saved.isValid())
        return false;

    QList<QRect> available;
    if (QScreen *primary = QGuiApplication::primaryScreen())
        available.append(primary->availableGeometry());
    for (const QScreen *s : QGuiApplication::screens()) {
        if (s != QGuiApplication::primaryScreen())
            available.append(s->availableGeometry());
    }
    // A window not created yet has no frame; Qt's restoreGeometry() allows a title bar too.
    const QWindow *handle = windowHandle();
    const QMargins frame = handle && handle->frameMargins() != QMargins()
                               ? handle->frameMargins()
                               : QMargins(0, style()->pixelMetric(QStyle::PM_TitleBarHeight), 0, 0);

    // A maximised window keeps its normal geometry aside; set that one, then maximise.
    setWindowState(windowState() & ~Qt::WindowMaximized);
    setGeometry(WindowPlacement::placed(saved, available, frame));
    if (entry.value(MaximizedField).toBool())
        setWindowState(windowState() | Qt::WindowMaximized);
    return true;
}

void MainWindow::saveGeometryState()
{
    QSettings settings;
    settings.setValue(QStringLiteral("window/splitter"), m_splitter->saveState());
    // A window never shown has only the default geometry; keep the saved one.
    if (!m_geometryRestored)
        return;
    const QString setup = currentSetup();
    if (!isVisible() && setup != m_geometrySetup)
        return;
    m_geometrySetup = setup;
    settings.setValue(placementKey(setup), QVariantMap{{GeometryField, normalGeometry()},
                                                       {MaximizedField, isMaximized()}});
    settings.setValue(LastSetupKey, setup);
}

void MainWindow::showMessage(const QString &text, bool error)
{
    statusBar()->showMessage(text, error ? ErrorTimeoutMs : MessageTimeoutMs);
    if (error && m_tray && !isVisible())
        m_tray->showWarning(AppInfo::displayName(), text);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_tray && m_store->settings().closeToTray) {
        hideWindow();
        event->ignore();
        return;
    }
    saveGeometryState();
    event->accept();
    QApplication::quit();
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange) {
        if (isActiveWindow()) {
            m_deactivated.invalidate();
            m_lostToTaskbar = false;
        } else {
            m_deactivated.start();
            m_lostToTaskbar = Desktop::foregroundIsTaskbar();
        }
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        if (!m_filter->text().isEmpty())
            m_filter->clear();
        else
            hideWindow();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_filter && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        switch (key->key()) {
        case Qt::Key_Down:
        case Qt::Key_Return:
        case Qt::Key_Enter:
            m_list->focusFirst();
            return true;
        case Qt::Key_Escape:
            if (!m_filter->text().isEmpty())
                m_filter->clear();
            else
                hideWindow();
            return true;
        default:
            break;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::addFolder(Folder::Kind kind)
{
    const QUuid groupId = currentGroup();
    if (groupId.isNull()) {
        showMessage(tr("Add a group first."));
        return;
    }
    const QString dir = QFileDialog::getExistingDirectory(
        this, kind == Folder::Kind::Watch ? tr("Add watch-only folder") : tr("Add folder"));
    if (dir.isEmpty())
        return;
    Folder f;
    f.kind = kind;
    f.path = QDir::cleanPath(QDir::fromNativeSeparators(dir));
    f.name = QFileInfo(f.path).fileName();
    f.groupId = groupId;
    if (const Folder *existing = m_store->folderWithPath(f.path)) {
        selectFolder(existing->id);
        showMessage(tr("%1 is already in the list.").arg(existing->name));
        return;
    }
    FolderDialog dialog(m_store, f, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const Folder chosen = dialog.folder();
    if (m_store->folderWithPath(chosen.path)) {
        addFolderPath(chosen.path, chosen.kind);  // selects it
        return;
    }
    Folder added = chosen;
    added.groupId = groupId;
    const QUuid id = m_store->addFolder(added);
    selectFolder(id);
    m_list->setFocus();
}

void MainWindow::detectTypes(const QUuid &id)
{
    const Folder *existing = m_store->folder(id);
    DetectDialog dialog(m_store, existing ? existing->path : QString(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString path = dialog.path();
    const QStringList types = dialog.typeIds();
    if (types.isEmpty())
        return;
    // The dialog's folder may be another one already in the list. Its kind does not change.
    if (const Folder *f = m_store->folderWithPath(path)) {
        if (f->kind != Folder::Kind::Matching) {
            selectFolder(f->id);
            showMessage(tr("%1 is another kind of folder and cannot use cleaner types.").arg(f->name));
            return;
        }
        Folder updated = *f;
        updated.typeIds = types;
        updated.excludes = dialog.excludes();
        m_store->updateFolder(updated);
        m_monitor->rescan(updated.id);
        selectFolder(updated.id);
        showMessage(tr("%1 now uses the detected types.").arg(updated.name));
        return;
    }
    addFolderPath(path, Folder::Kind::Matching, types, {}, {}, dialog.excludes());
}

void MainWindow::addSystemFolders()
{
    SystemFoldersDialog dialog(m_store, SystemFolders::find(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    for (const SystemFolder &f : dialog.chosen())
        addFolderPath(f.path, Folder::Kind::Whole, {}, f.name, {}, {}, dialog.subfolders());
}

void MainWindow::addApps()
{
    AppsDialog dialog(m_store, AppsDialog::find(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QUuid added;
    for (const AppsDialog::App &app : dialog.chosen()) {
        Folder f;
        f.groupId = currentGroup();
        f.kind = Folder::Kind::App;
        f.name = app.cleaner->name();
        f.path = app.root;
        f.app = app.cleaner->id();
        for (const AppCleaner::Part &part : app.cleaner->parts())
            f.parts.append(part.id);
        added = m_store->addFolder(f);
    }
    selectFolder(added);
    m_list->setFocus();
}

void MainWindow::addFolderPath(const QString &path, Folder::Kind kind, const QStringList &typeIds,
                               const QString &name, const QUuid &groupId,
                               const QStringList &excludes, bool subfolders)
{
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (const Folder *existing = m_store->folderWithPath(clean)) {
        const Group *g = m_store->group(existing->groupId);
        selectFolder(existing->id);
        showMessage(tr("%1 is already in the group %2.").arg(existing->name, g ? g->name : QString()));
        return;
    }
    Folder f;
    f.groupId = groupId.isNull() ? currentGroup() : groupId;
    if (!m_store->group(f.groupId)) {
        showMessage(tr("Add a group first."));
        return;
    }
    f.path = clean;
    f.name = name.isEmpty() ? QFileInfo(clean).fileName() : name;
    if (f.name.isEmpty())
        f.name = QDir::toNativeSeparators(clean);
    f.kind = kind;
    f.typeIds = typeIds;
    f.excludes = excludes;
    f.subfolders = subfolders;
    const QUuid id = m_store->addFolder(f);
    selectFolder(id);
    m_list->setFocus();
}

void MainWindow::editFolder(const QUuid &id)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    FolderDialog dialog(m_store, *f, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const Folder before = *m_store->folder(id);
    const Folder after = dialog.folder();
    m_store->updateFolder(after);
    // Monitor itself scans again when the kind changes.
    if (before.path != after.path || before.typeIds != after.typeIds
        || before.excludes != after.excludes || before.parts != after.parts)
        m_monitor->rescan(id);
}

void MainWindow::setInWarnings(const QUuid &id, bool inWarnings)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    Folder changed = *f;
    changed.inWarnings = inWarnings;
    m_store->updateFolder(changed);
}

void MainWindow::removeFolder()
{
    const Folder *f = m_store->folder(currentId());
    if (!f)
        return;
    const QUuid id = f->id;
    const auto answer = QMessageBox::question(
        this, tr("Remove folder"),
        tr("Stop monitoring \"%1\"? Nothing in the folder is deleted.").arg(f->name));
    if (answer != QMessageBox::Yes)
        return;
    const int row = m_model->rowOf(id);
    m_store->removeFolder(id);
    if (m_model->rowCount() > 0)
        m_list->setCurrentIndex(m_model->index(qMin(row, m_model->rowCount() - 1)));
}

void MainWindow::rescanFolder()
{
    const QUuid id = currentId();
    if (!id.isNull())
        m_monitor->rescan(id);
}

void MainWindow::cleanFolder(const QUuid &id, CleanDetailsDialog *from)
{
    const Folder *f = m_store->folder(id);
    if (!f || m_monitor->state(id) != Monitor::State::Idle)
        return;
    const ScanResult r = m_monitor->result(id);
    const CleanMethod method = CleanChoice::method(m_store->settings());
    // The items the user checked in the dialog; null when everything cleanable goes.
    const FindingsView *chosen = from ? from->findings() : nullptr;
    const QStringList chosenPaths = chosen ? chosen->checkedPaths() : QStringList();
    if (chosen && chosenPaths.isEmpty())
        return;
    if (m_confirmCleaning) {
        const qint64 bytes = chosen ? chosen->checkedBytes() : r.cleanableBytes;
        // What only the app's own tool can delete never goes to the trash.
        int forGood = 0;
        qint64 forGoodBytes = 0;
        for (const Finding &item : chosen ? chosen->checkedFindings() : QList<Finding>()) {
            if (!item.toolId.isEmpty()) {
                ++forGood;
                forGoodBytes += item.bytes;
            }
        }
        const bool deletes = CleanChoice::forFolder(method, f->path) == CleanMethod::Delete
                             || (forGood > 0 && forGood == chosenPaths.size());
        const QString path = QDir::toNativeSeparators(f->path);
        const QString what =
            chosen ? tr("%n checked item(s)", nullptr, static_cast<int>(chosenPaths.size()))
            : f->kind == Folder::Kind::App
                ? tr("%n item(s) that nothing uses any more", nullptr,
                     static_cast<int>(r.items.size()))
            : f->kind == Folder::Kind::Matching
                ? tr("%n folder(s) that its types match", nullptr, static_cast<int>(r.items.size()))
            : f->excludes.isEmpty()
                ? tr("everything inside %1").arg(path)
                : tr("everything inside %1 except %2")
                      .arg(path, ExcludeDialog::summary(f->excludes));
        const QString question =
            deletes ? tr("Delete %1, about %2? This cannot be undone.")
                          .arg(what, Format::bytes(bytes))
                    : tr("Move %1, about %2, to the %3?")
                          .arg(what, Format::bytes(bytes), CleanChoice::trashName());
        QWidget *owner = from ? static_cast<QWidget *>(from) : this;
        QMessageBox box(QMessageBox::Warning, tr("Clean %1").arg(f->name), question,
                        QMessageBox::Cancel, owner);
        if (!deletes && forGood > 0)
            box.setInformativeText(tr("%n of them, about %1, cannot go to the %2 and will be "
                                      "deleted for good.",
                                      nullptr, forGood)
                                       .arg(Format::bytes(forGoodBytes), CleanChoice::trashName()));
        if (f->kind == Folder::Kind::Whole)
            box.setInformativeText(KnownCaches::note(f->path));
        // A Whole folder's question already says what goes; its items can be thousands.
        QPushButton *details = f->kind == Folder::Kind::Matching
                                       || (f->kind == Folder::Kind::App && !chosen)
                                   ? box.addButton(tr("Show items…"), QMessageBox::HelpRole)
                                   : nullptr;
        // A folder that lists its subfolders can also be cleaned one subfolder at a time.
        QPushButton *subfolders =
            f->listsSubfolders()
                ? box.addButton(tr("Clean subfolders…"), QMessageBox::ActionRole)
                : nullptr;
        QPushButton *ok = CleanChoice::addConfirmButton(box, deletes);
        box.setDefaultButton(QMessageBox::Cancel);
        // The Show items button would close the box; reopen it afterwards.
        for (;;) {
            box.exec();
            if (!details || box.clickedButton() != details)
                break;
            ItemsDialog(f->name, f->path, r, owner).exec();
        }
        if (subfolders && box.clickedButton() == subfolders) {
            if (from)
                from->showTab(CleanDetailsDialog::Tab::Subfolders);
            else
                showCleanDetails(id, CleanDetailsDialog::Tab::Subfolders);
            return;
        }
        if (box.clickedButton() != ok)
            return;
    }
    if (chosen)
        m_monitor->cleanChosen(id, chosenPaths, method);
    else
        m_monitor->clean(id, method);
}

void MainWindow::showCleanDetails(const QUuid &id, CleanDetailsDialog::Tab tab)
{
    const Folder *f = m_store->folder(id);
    if (!f || (tab == CleanDetailsDialog::Tab::Subfolders ? !f->listsSubfolders()
                                                          : f->kind == Folder::Kind::Watch))
        return;
    CleanDetailsDialog dialog(m_store, m_monitor, id, tab, this);
    dialog.setConfirmCleaning(m_confirmCleaning);
    connect(&dialog, &CleanDetailsDialog::cleanRequested, this,
            [this, &dialog](const QUuid &folderId) { cleanFolder(folderId, &dialog); });
    dialog.exec();
}

void MainWindow::cleanAll(bool everything)
{
    QList<QUuid> groups;
    if (everything) {
        for (const Group &g : m_store->groups())
            groups.append(g.id);
    } else {
        groups = selectedGroups();
    }
    if (m_monitor->groupCleanableBytes(groups) <= 0)
        return;
    const CleanMethod method = CleanChoice::method(m_store->settings());
    CleanAllDialog dialog(m_store, m_monitor, groups, method, this);
    dialog.setWindowTitle(everything ? tr("Clean everything") : tr("Clean the selected groups"));
    if (dialog.exec() != QDialog::Accepted)
        return;
    for (const CleanAllDialog::Choice &choice : dialog.chosen())
        m_monitor->cleanItems(choice.folderId, choice.paths, method);
}

void MainWindow::addGroup()
{
    // A name not taken yet: "New group", "New group 2", ...
    QString name = tr("New group");
    for (int n = 2;; ++n) {
        const bool taken = std::any_of(m_store->groups().cbegin(), m_store->groups().cend(),
                                       [&name](const Group &g) { return g.name == name; });
        if (!taken)
            break;
        name = tr("New group %1").arg(n);
    }
    const QUuid id = m_store->addGroup(name);
    m_groups->selectId(id);
    m_groups->setFocus();
    m_groups->renameCurrent();
}

void MainWindow::removeGroups()
{
    const QList<QUuid> ids = selectedGroups();
    if (ids.isEmpty())
        return;
    const int folders = static_cast<int>(m_store->foldersIn(ids).size());
    QString question;
    if (ids.size() == 1) {
        question = tr("Delete the group \"%1\" and stop monitoring its %n folder(s)? Nothing in the "
                      "folders is deleted.",
                      nullptr, folders)
                       .arg(m_store->group(ids.first())->name);
    } else {
        question = tr("Delete %1 groups and stop monitoring their %n folder(s)? Nothing in the "
                      "folders is deleted.",
                      nullptr, folders)
                       .arg(ids.size());
    }
    if (QMessageBox::question(this, tr("Delete group"), question) != QMessageBox::Yes)
        return;
    for (const QUuid &id : ids)
        m_store->removeGroup(id);
}

QActionGroup *MainWindow::addSortMenu(QMenu *parent, const QString &title,
                                      const std::function<void(SortOrder)> &apply)
{
    QMenu *menu = parent->addMenu(title);
    auto *group = new QActionGroup(menu);
    for (SortOrder order : Sorting::all()) {
        QAction *a = menu->addAction(Sorting::label(order), this, [apply, order] { apply(order); });
        a->setCheckable(true);
        a->setData(Sorting::id(order));
        group->addAction(a);
    }
    return group;
}

void MainWindow::setGroupSort(SortOrder order)
{
    m_groupModel->setSortOrder(order);
    for (QAction *a : m_groupSortActions->actions())
        a->setChecked(a->data().toString() == Sorting::id(order));
    QSettings().setValue(QStringLiteral("view/groupSort"), Sorting::id(order));
    updateGroupActions();
    updateSortButtons();
}

void MainWindow::updateSortButtons()
{
    // The tooltips (from the icon text) name the order in use.
    const auto plain = [](SortOrder order) { return Sorting::label(order).remove(QLatin1Char('&')); };
    if (m_groupSortButton)
        m_groupSortButton->setIconText(
            tr("Sort groups: %1").arg(plain(m_groupModel->sortOrder())));
    if (m_folderSortButton)
        m_folderSortButton->setIconText(
            tr("Sort folders: %1").arg(plain(m_model->sortOrder())));
}

void MainWindow::setFolderSort(SortOrder order)
{
    const QUuid id = currentId();
    m_model->setSortOrder(order);
    m_list->selectId(id);
    for (QAction *a : m_folderSortActions->actions())
        a->setChecked(a->data().toString() == Sorting::id(order));
    QSettings().setValue(QStringLiteral("view/folderSort"), Sorting::id(order));
    updateFolderActions();
    updateSortButtons();
}

void MainWindow::moveGroup(int delta)
{
    const QUuid id = currentGroup();
    if (id.isNull())
        return;
    m_store->moveGroupBy(id, delta);
    m_groups->selectId(id);
}

void MainWindow::moveFoldersToGroup(const QList<QUuid> &folderIds, const QUuid &groupId)
{
    const Group *g = m_store->group(groupId);
    if (!g)
        return;
    const QString name = g->name;
    int moved = 0;
    for (const QUuid &id : folderIds) {
        const Folder *f = m_store->folder(id);
        if (!f || f->groupId == groupId)
            continue;
        m_store->moveToGroup(id, groupId);
        ++moved;
    }
    if (moved > 0)
        showMessage(tr("Moved %n folder(s) to %1.", nullptr, moved).arg(name));
}

void MainWindow::fillMoveMenu(QMenu *menu, const QUuid &folderId)
{
    const Folder *f = m_store->folder(folderId);
    if (!f)
        return;
    for (const Group &g : m_store->groups()) {
        const QUuid groupId = g.id;
        QAction *a = menu->addAction(g.name, this, [this, folderId, groupId] {
            moveFoldersToGroup({folderId}, groupId);
        });
        a->setCheckable(true);
        a->setChecked(groupId == f->groupId);
        a->setEnabled(groupId != f->groupId);
    }
}

void MainWindow::showGroupContextMenu(const QUuid &id, const QPoint &globalPos)
{
    QMenu menu(this);
    const bool hasGroup = m_store->group(id) != nullptr;
    const QList<QUuid> groups = selectedGroups();
    if (hasGroup) {
        menu.addAction(tr("&Clean…"), this, [this] { cleanAll(false); })
            ->setEnabled(m_monitor->groupCleanableBytes(groups) > 0);
        menu.addAction(tr("Re&scan"), this, [this, groups] { m_monitor->rescanGroups(groups); });
        menu.addSeparator();
        menu.addAction(tr("&Rename"), this, [this] { m_groups->renameCurrent(); })
            ->setEnabled(groups.size() == 1);
        menu.addAction(tr("&Delete…"), this, &MainWindow::removeGroups);
        menu.addSeparator();
    }
    menu.addAction(tr("&New group"), this, &MainWindow::addGroup);
    menu.exec(globalPos);
}

void MainWindow::onCleaned(const QUuid &id, const CleanResult &result)
{
    const Folder *f = m_store->folder(id);
    const QString name = f ? f->name : QString();
    showMessage(CleanChoice::doneMessage(result, name));
    if (result.failures.isEmpty())
        return;
    QStringList shown = result.failures.mid(0, MaxFailuresShown);
    if (result.failures.size() > MaxFailuresShown)
        shown.append(tr("…and %n more.", nullptr,
                        static_cast<int>(result.failures.size() - MaxFailuresShown)));
    QMessageBox box(QMessageBox::Warning, tr("Clean %1").arg(name),
                    CleanChoice::failureText(result), QMessageBox::Ok,
                    isVisible() ? this : nullptr);
    box.setInformativeText(CleanChoice::failureHint(result));
    box.setDetailedText(shown.join(QLatin1Char('\n')));
    box.exec();
}

void MainWindow::openFolder(const QUuid &id)
{
    if (const Folder *f = m_store->folder(id))
        QDesktopServices::openUrl(QUrl::fromLocalFile(f->path));
}

void MainWindow::copyPath(const QUuid &id)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    const QString path = QDir::toNativeSeparators(f->path);
    QApplication::clipboard()->setText(path);
    showMessage(tr("Copied %1").arg(path));
}

void MainWindow::editTypes()
{
    TypesDialog dialog(m_store->customTypes(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_store->setCustomTypes(dialog.customTypes());
    // Rules may have changed for any folder.
    m_monitor->rescanAll();
}

void MainWindow::editSettings()
{
    SettingsDialog dialog(m_store->settings(), m_tray != nullptr, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_store->setSettings(dialog.settings());

    // A test copy leaves the installed app's sign-in entry alone.
    if (!LoginItem::isSupported() || TestMode::isOn() || dialog.startAtSignIn() == LoginItem::isEnabled())
        return;
    QString error;
    if (!LoginItem::setEnabled(dialog.startAtSignIn(), &error)) {
        QMessageBox::warning(this, tr("Settings"),
                             tr("Could not change whether the app starts at sign-in: %1").arg(error));
    } else if (LoginItem::needsApproval()) {
        const auto answer = QMessageBox::information(
            this, tr("Settings"),
            tr("macOS starts the app at sign-in only after you allow it in System Settings > "
               "General > Login Items. Open System Settings now?"),
            QMessageBox::Open | QMessageBox::Cancel, QMessageBox::Open);
        if (answer == QMessageBox::Open)
            LoginItem::openSystemSettings();
    }
}

void MainWindow::showContextMenu(const QUuid &id, const QPoint &globalPos)
{
    const Folder *f = m_store->folder(id);
    if (!f)
        return;
    const ScanResult r = m_monitor->result(id);
    const bool idle = m_monitor->state(id) == Monitor::State::Idle;
    QMenu menu(this);
    const bool watched = f->kind == Folder::Kind::Watch;
    if (!watched) {
        menu.addAction(tr("&Clean…"), this, [this, id] { cleanFolder(id); })
            ->setEnabled(idle && r.valid && r.cleanableBytes > 0);
    }
    menu.addAction(tr("&Rescan"), this, [this, id] { m_monitor->rescan(id); })->setEnabled(idle);
    if (!watched) {
        menu.addAction(tr("&Show what cleaning deletes…"), this,
                       [this, id] { showCleanDetails(id, CleanDetailsDialog::Tab::Items); });
    }
    if (f->listsSubfolders()) {
        menu.addAction(subfoldersText(f), this, [this, id] {
            showCleanDetails(id, CleanDetailsDialog::Tab::Subfolders);
        });
    }
    if (f->kind == Folder::Kind::Matching)
        menu.addAction(tr("&Detect types…"), this, [this, id] { detectTypes(id); });
    menu.addSeparator();
    menu.addAction(tr("&Open folder"), this, [this, id] { openFolder(id); });
    menu.addAction(tr("Copy &path"), this, [this, id] { copyPath(id); });
    menu.addSeparator();
    fillMoveMenu(menu.addMenu(tr("Move to &group")), id);
    menu.addSeparator();
    menu.addAction(tr("&Edit…"), this, [this, id] { editFolder(id); });
    QAction *inWarnings = menu.addAction(inWarningsText());
    inWarnings->setCheckable(true);
    inWarnings->setChecked(f->inWarnings);
    connect(inWarnings, &QAction::triggered, this,
            [this, id](bool checked) { setInWarnings(id, checked); });
    menu.addAction(tr("Re&move…"), this, &MainWindow::removeFolder);
    menu.exec(globalPos);
}
