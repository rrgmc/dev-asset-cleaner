#pragma once

#include "clean/Scanner.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUuid>

class Monitor;
class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class SpinnerWidget;
class Store;

// Lists everything that cleaning the folders of some groups would delete, for the user to choose
// from: each folder with its items, under their groups when there are several. Every row has a check
// box, and nothing starts checked. Watch folders, and an app's Verdict::Choice items, are not in
// it: they are never part of cleaning several folders.
//
// The list follows the monitor's scans while the dialog is open and keeps the user's checks. An item
// that a scan adds is checked only when its folder, its group or the whole list was. Checking an item
// also checks what the list has inside it, when one folder is inside another. Cleaning can start only while no folder with something checked is busy, because Monitor refuses those.
//
// The dialog cleans nothing itself: once accepted, chosen() says what to clean.
class CleanAllDialog : public QDialog
{
    Q_OBJECT

public:
    // What to clean in one folder.
    struct Choice
    {
        QUuid folderId;
        QStringList paths;
        qint64 bytes = 0;
    };

    CleanAllDialog(Store *store, Monitor *monitor, const QList<QUuid> &groupIds, CleanMethod method,
                   QWidget *parent = nullptr);

    // The checked items by folder, without folders that have none. An item is left out when deleting
    // it would also delete an unchecked one, which happens when one folder is inside another.
    QList<Choice> chosen() const;

    QTreeWidget *tree() const { return m_tree; }
    QPushButton *cleanButton() const { return m_cleanButton; }
    QPushButton *selectAllButton() const { return m_selectAll; }
    QPushButton *selectNoneButton() const { return m_selectNone; }

private:
    // Fills the list from the last scans, keeping checks, open rows and the scroll position.
    void fill();
    void setAllChecked(bool checked);
    void updateControls();
    // Checks the items inside those that were just checked.
    void checkInside();
    bool isBusy(const QUuid &folderId) const;

    Store *m_store;
    Monitor *m_monitor;
    QList<QUuid> m_groupIds;
    CleanMethod m_method;
    QTreeWidget *m_tree;
    QPushButton *m_selectAll;
    QPushButton *m_selectNone;
    QLabel *m_summary;
    QLabel *m_note;
    SpinnerWidget *m_spinner;
    QLabel *m_status;
    QPushButton *m_cleanButton;
    // Runs updateControls once for all the rows that one click changes.
    QTimer m_update;
    QHash<QUuid, QTreeWidgetItem *> m_nodes;  // the rows of the groups and the folders
    QHash<QUuid, ScanResult> m_shown;         // by folder: the scans in the list
    QHash<QUuid, QSet<QString>> m_checked;    // by folder: the paths the user picked
    QSet<QString> m_justChecked;              // paths for checkInside()
    bool m_filling = false;
};
