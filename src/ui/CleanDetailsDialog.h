#pragma once

#include <QDialog>
#include <QUuid>

class FindingsView;
class ItemsView;
class Monitor;
class QLabel;
class QPushButton;
class QTabWidget;
class SpinnerWidget;
class Store;
class SubfolderModel;
class SubfolderPanel;

// Shows what cleaning a folder deletes, in two tabs: the items from the folder's last scan,
// kept up to date as Monitor rescans it, and, for a folder that lists its subfolders
// (Folder::listsSubfolders), a SubfolderPanel to clean it one subfolder at a time. A Watch folder
// has nothing to clean: it gets the Subfolders tab alone, with sizes, and no Clean button. The
// Subfolders tab scans the subfolders only once it is first shown. For an App folder the Items tab
// is a FindingsView, and the Clean button cleans what is checked there. The Clean button asks the owner to clean the whole folder (cleanRequested); it
// is enabled only while the folder is idle and its last scan has something to clean, and the
// dialog stays open to show the rescanned result. A line above the buttons says that the folder
// is being cleaned or scanned, and then what the cleaning did.
class CleanDetailsDialog : public QDialog
{
    Q_OBJECT

public:
    enum class Tab { Items, Subfolders };

    CleanDetailsDialog(Store *store, Monitor *monitor, const QUuid &folderId, Tab tab,
                       QWidget *parent = nullptr);

    // Whether the folder has a Subfolders tab (Folder::listsSubfolders).
    bool hasSubfolders() const { return m_subfolderPage != nullptr; }
    // The Subfolders tab's panel, made now if it was not yet shown; null without the tab.
    SubfolderPanel *subfolderPanel();
    // Tests turn off the question before cleaning a subfolder.
    void setConfirmCleaning(bool confirm);
    QTabWidget *tabs() const { return m_tabs; }
    QPushButton *cleanButton() const { return m_cleanButton; }
    // The line above the buttons, empty while there is nothing to say, and its spinner.
    QLabel *status() const { return m_status; }
    SpinnerWidget *spinner() const { return m_spinner; }
    // What an App folder's cleaner found; null for the other kinds.
    FindingsView *findings() const { return m_findings; }
    // Shows `tab`, if the folder has it.
    void showTab(Tab tab);

signals:
    // The Clean button was clicked.
    void cleanRequested(const QUuid &id);

private:
    void updateItems();
    void updateCleanButton();
    void updateStatus();

    Store *m_store;
    Monitor *m_monitor;
    QUuid m_folderId;
    QTabWidget *m_tabs;
    ItemsView *m_items = nullptr;  // null for a Watch or an App folder
    FindingsView *m_findings = nullptr;  // only for an App folder
    QPushButton *m_cleanButton;
    SpinnerWidget *m_spinner;
    QLabel *m_status;
    QString m_message;  // the last clean's outcome
    QWidget *m_subfolderPage = nullptr;
    SubfolderPanel *m_subfolders = nullptr;
    bool m_confirmCleaning = true;
};
