#pragma once

#include "clean/AppCleaner.h"

#include <QDialog>
#include <QThreadPool>

#include <atomic>
#include <memory>

class QLabel;
class QPushButton;
class QTreeWidget;
class Store;

// Lists the apps found on this computer that have a cleaner (AppCleaners::installed) and lets the
// user pick which ones to add. Scans each in the background to show what it could free. Apps
// already in the list are shown but cannot be picked.
class AppsDialog : public QDialog
{
    Q_OBJECT

public:
    // An app and the folder that holds its data.
    struct App
    {
        const AppCleaner *cleaner = nullptr;
        QString root;
    };

    // The apps on this computer.
    static QList<App> find();

    AppsDialog(Store *store, const QList<App> &apps, QWidget *parent = nullptr);
    ~AppsDialog() override;

    // The apps left checked, in the order given.
    QList<App> chosen() const;

private:
    void updateNote();
    void updateButtons();

    QList<App> m_apps;
    QTreeWidget *m_list;
    QLabel *m_note;
    QPushButton *m_ok;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QThreadPool m_pool;
};
