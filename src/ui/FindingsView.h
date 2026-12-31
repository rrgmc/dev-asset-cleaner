#pragma once

#include "clean/Scanner.h"

#include <QHash>
#include <QWidget>

class QLabel;
class QTreeWidget;

// Lists what an app's cleaner found (ScanResult::findings) in three sections: unused, the user's
// choice, and kept, each item with its reason. The items of the first two have a check box, and
// the unused ones start checked. The findings' notices (Finding::notice) are above the list.
class FindingsView : public QWidget
{
    Q_OBJECT

public:
    explicit FindingsView(QWidget *parent = nullptr);

    // Keeps the user's checks for the items that remain. The same scan again changes nothing.
    void setResult(const ScanResult &result);
    QList<Finding> checkedFindings() const;
    QStringList checkedPaths() const;
    qint64 checkedBytes() const;
    QTreeWidget *tree() const { return m_tree; }
    // One line per notice; hidden when there is none.
    QLabel *notice() const { return m_notice; }

signals:
    void checkedChanged();

private:
    void updateSummary();

    QLabel *m_summary;
    QLabel *m_notice;
    QTreeWidget *m_tree;
    ScanResult m_result;
    QHash<QString, bool> m_checked;  // by path: what the user changed from the default
    bool m_filling = false;
};
