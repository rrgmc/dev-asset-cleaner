#pragma once

#include "CleanDetailsDialog.h"
#include "SortOrder.h"
#include "clean/Scanner.h"
#include "model/Alert.h"
#include "model/Folder.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QUuid>

#include <functional>
#include <optional>

struct Warnings;
class FolderListView;
class FolderModel;
class GroupListView;
class GroupModel;
struct KnownCache;
class Monitor;
class QLabel;
class QLineEdit;
class SpinnerWidget;
class QMenu;
class QActionGroup;
class QSplitter;
class Store;
class TrayIcon;
class UsagePanel;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(Store *store, Monitor *monitor, QWidget *parent = nullptr);
    ~MainWindow() override;

    void showAndFocus();
    void toggleVisible();
    void showMessage(const QString &text, bool error = false);

    // Adds a folder of this kind, with the given types and excluded first-level subfolders, to
    // a group (by default the current one), or selects it when it is in a group already.
    // `subfolders` is Folder::subfolders.
    void addFolderPath(const QString &path, Folder::Kind kind, const QStringList &typeIds = {},
                       const QString &name = {}, const QUuid &groupId = {},
                       const QStringList &excludes = {}, bool subfolders = false);
    // Shows the folder's group, if it is not shown, and selects the folder.
    void selectFolder(const QUuid &id);

    // Orders the group list or the folder list, and remembers the choice.
    void setGroupSort(SortOrder order);
    void setFolderSort(SortOrder order);

    // Why the tray icon shows a warning, one line per reason; empty without warnings. The tray
    // menu lists them at its top and the tooltip repeats them.
    QStringList warningReasons() const;
    // The reasons of the Watch folders over their own limit.
    QStringList watchedReasons(const Warnings &warnings) const;

    // Asks before cleaning a folder; tests turn the question off.
    void setConfirmCleaning(bool confirm) { m_confirmCleaning = confirm; }
    // Hides the window as to the tray, instead of minimising it, when there is no tray icon;
    // tests set it, as the offscreen platform has no tray.
    void setHidesToTray(bool on) { m_hidesToTray = on; }

signals:
    // Help > Check for updates; main.cpp connects it to the UpdateNotifier.
    void checkForUpdatesRequested();

protected:
    void closeEvent(QCloseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void createActions();
    void createTray();
    void updateTray();
    void updateSummary();
    void updateFolderActions();
    QUuid currentId() const;
    // The groups whose folders the list shows, and the one new folders go to.
    QList<QUuid> selectedGroups() const;
    QUuid currentGroup() const;
    void onGroupsSelected();
    void updateGroupActions();
    void showAbout();
    void hideWindow();
    // Puts the window back where hideWindow hid it to the tray, if a screen is there.
    void returnToPlace();
    // Restores the geometry saved for the current monitor setup (WindowPlacement), on the first
    // show and on each show from hidden after the setup changed, and says whether it did. Not
    // when the window is created: hidden at sign-in, it would be placed on the monitors Windows
    // reported then, which may not include its own.
    bool restoreSavedGeometry();
    // Saves the splitter, and the geometry for the current monitor setup, unless the window is
    // hidden and was placed for another setup: Windows may have moved it while hidden.
    void saveGeometryState();

    // Asks for a folder and its settings, and adds it. `kind` is Whole or Watch; Matching folders
    // go through detectTypes.
    void addFolder(Folder::Kind kind);
    // Searches a folder for the types that apply to it; `id` picks a monitored folder.
    void detectTypes(const QUuid &id = {});
    // Offers the operating system's trash and cache folders found on this computer.
    void addSystemFolders();
    // Offers the apps on this computer that have a cleaner.
    void addApps();
    // Appends the tool caches found on this computer.
    void fillAddMenu(QMenu *menu);
    // Adds the folder of a tool cache, after a question when there is something to know about it.
    void addCache(const KnownCache &cache);
    void editFolder(const QUuid &id);
    void setInWarnings(const QUuid &id, bool inWarnings);
    void removeFolder();
    void rescanFolder();
    // Asks, then cleans the folder. `from` is the CleanDetailsDialog that asked, if any: the
    // question opens over it, and its Clean subfolders button switches its tab. With `from`, an App
    // folder is cleaned of what is checked there; without it, of what is unused.
    void cleanFolder(const QUuid &id, CleanDetailsDialog *from = nullptr);
    // Opens CleanDetailsDialog on `tab`; the Subfolders tab only for a folder that lists them, and
    // the Items tab not for a Watch folder.
    void showCleanDetails(const QUuid &id, CleanDetailsDialog::Tab tab);
    // Lets the user choose in a CleanAllDialog what to clean in the selected groups' folders, or in
    // every folder. It never cleans without the dialog, not even with setConfirmCleaning(false).
    void cleanAll(bool everything = false);
    void addGroup();
    void removeGroups();
    void moveGroup(int delta);
    void moveFoldersToGroup(const QList<QUuid> &folderIds, const QUuid &groupId);
    void fillMoveMenu(QMenu *menu, const QUuid &folderId);
    void updateSortButtons();
    // Adds a submenu with a choice for each sort order. The group's parent is the submenu.
    QActionGroup *addSortMenu(QMenu *parent, const QString &title,
                              const std::function<void(SortOrder)> &apply);
    void showGroupContextMenu(const QUuid &id, const QPoint &globalPos);
    void openFolder(const QUuid &id);
    void copyPath(const QUuid &id);
    void editTypes();
    void editSettings();
    void showContextMenu(const QUuid &id, const QPoint &globalPos);
    void onCleaned(const QUuid &id, const CleanResult &result);

    Store *m_store;
    Monitor *m_monitor;
    FolderModel *m_model;
    FolderListView *m_list;
    GroupModel *m_groupModel;
    GroupListView *m_groups;
    QSplitter *m_splitter = nullptr;
    QLineEdit *m_filter;
    QLabel *m_summary;
    QLabel *m_lowSpace;  // disks below the free space warning
    SpinnerWidget *m_busy;
    UsagePanel *m_usage = nullptr;
    TrayIcon *m_tray = nullptr;
    QMenu *m_trayMenu = nullptr;
    int m_trayAttempts = 0;
    bool m_trayUpdatePending = false;
    // When and to what the window last lost activation. Clicking the notification area icon
    // activates the taskbar first, so toggleVisible needs to know the window was in front.
    QElapsedTimer m_deactivated;
    bool m_lostToTaskbar = false;
    bool m_confirmCleaning = true;
    bool m_hidesToTray = false;
    bool m_geometryRestored = false;
    QString m_geometrySetup;  // the monitor setup the window was last placed or saved for
    // Where the window was when it was hidden to the tray: its normal geometry and whether it
    // was maximised or full screen. See returnToPlace.
    std::optional<QRect> m_trayGeometry;
    Qt::WindowStates m_trayState;
    // The levels of the two warnings at the last tray update, so that only a rise notifies.
    Severity m_lastCleanLevel = Severity::None;
    Severity m_lastFreeLevel = Severity::None;
    QList<QAction *> m_folderActions;  // need a selected folder
    QList<QAction *> m_groupActions;   // need a selected group
    QList<QAction *> m_addActions;     // need a group to add to
    QAction *m_cleanAction = nullptr;
    QAction *m_inWarningsAction = nullptr;
    QAction *m_itemsAction = nullptr;       // not for Watch folders
    QAction *m_subfoldersAction = nullptr;  // folders that list their subfolders
    QAction *m_cleanAllAction = nullptr;       // the selected groups
    QAction *m_cleanEverythingAction = nullptr;
    QMenu *m_moveMenu = nullptr;
    QList<QAction *> m_folderMoveActions;  // Move up and down: manual order only
    QList<QAction *> m_groupMoveActions;
    QActionGroup *m_groupSortActions = nullptr;
    QActionGroup *m_folderSortActions = nullptr;
    QAction *m_groupSortButton = nullptr;  // the toolbar's sort buttons
    QAction *m_folderSortButton = nullptr;
};
