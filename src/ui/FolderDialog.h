#pragma once

#include "model/Folder.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class SizeSpinBox;
class Store;

// Edits a folder: its name, path, cleaner types (Matching folders only), excluded subfolders
// (not for Watch folders), warning size, whether it counts in the warnings, and whether its
// subfolders are listed one by one (not for Matching folders, which always list them). A Whole
// folder can become a Watch folder and back. A Matching folder keeps its kind, and no other
// folder becomes one: that needs types, which DetectDialog finds. An App folder has its app's parts
// to choose from instead of types, and its path and kind are fixed.
class FolderDialog : public QDialog
{
    Q_OBJECT

public:
    FolderDialog(Store *store, const Folder &folder, QWidget *parent = nullptr);

    Folder folder() const;

private:
    void browse();
    void chooseExcludes();
    void updateOk();
    // Fits the texts and the rows to the kind.
    void updateKind();

    Folder m_folder;  // with the kind chosen last
    QFormLayout *m_form;
    QComboBox *m_kind = nullptr;  // only for Whole and Watch folders
    QLabel *m_kindDescription;
    QHBoxLayout *m_excludeRow;
    QLabel *m_excludeHint;
    QLineEdit *m_name;
    QLineEdit *m_path;
    QListWidget *m_types = nullptr;  // a Matching folder's types or an App folder's parts
    QLabel *m_excludes;
    SizeSpinBox *m_warn;
    QCheckBox *m_inWarnings;
    QCheckBox *m_subfolders = nullptr;  // only for Whole and Watch folders
    QPushButton *m_ok = nullptr;
};
