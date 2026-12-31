#include "FolderDialog.h"

#include "ExcludeDialog.h"
#include "ItemCheckStyle.h"
#include "SizeSpinBox.h"
#include "clean/AppCleaner.h"
#include "model/Store.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
constexpr int TypeIdRole = Qt::UserRole + 1;
}

FolderDialog::FolderDialog(Store *store, const Folder &folder, QWidget *parent)
    : QDialog(parent)
    , m_folder(folder)
    , m_name(new QLineEdit(folder.name, this))
    , m_path(new QLineEdit(QDir::toNativeSeparators(folder.path), this))
    , m_excludes(new QLabel(ExcludeDialog::summary(folder.excludes), this))
    , m_warn(new SizeSpinBox(this))
    , m_inWarnings(new QCheckBox(tr("&Include this folder in the warnings"), this))
{
    const bool app = folder.kind == Folder::Kind::App;
    const bool matching = folder.kind == Folder::Kind::Matching;
    setWindowTitle(app ? tr("App") : tr("Folder"));
    resize(520, matching ? 580 : 390);

    auto *browse = new QPushButton(tr("&Browse…"), this);
    connect(browse, &QPushButton::clicked, this, &FolderDialog::browse);
    // The app decides where its data is.
    m_path->setReadOnly(app);
    browse->setVisible(!app);
    auto *pathRow = new QHBoxLayout;
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);

    m_kindDescription = new QLabel(this);
    m_kindDescription->setWordWrap(true);
    if (!matching && !app) {
        m_kind = new QComboBox(this);
        for (Folder::Kind kind : {Folder::Kind::Whole, Folder::Kind::Watch})
            m_kind->addItem(Folder::kindName(kind), int(kind));
        m_kind->setCurrentIndex(m_kind->findData(int(folder.kind)));
        connect(m_kind, &QComboBox::currentIndexChanged, this, [this] {
            m_folder.kind = Folder::Kind(m_kind->currentData().toInt());
            updateKind();
        });
    }

    if (matching || app) {
        m_types = new QListWidget(this);
        const auto addType = [this](const QString &id, const QString &name,
                                    const QString &description, bool checked) {
            auto *item = new QListWidgetItem(name, m_types);
            item->setData(TypeIdRole, id);
            item->setToolTip(description);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        };
        if (matching) {
            for (const CleanerType &t : store->types())
                addType(t.id, t.name, t.description, folder.typeIds.contains(t.id));
        } else if (const AppCleaner *cleaner = AppCleaners::byId(folder.app)) {
            for (const AppCleaner::Part &p : cleaner->parts())
                addType(p.id, p.name, p.description, folder.parts.contains(p.id));
        }
        ItemCheckStyle::apply(m_types);
        connect(m_types, &QListWidget::itemChanged, this, &FolderDialog::updateOk);
    }

    m_warn->setBytes(folder.warnBytes);
    m_inWarnings->setChecked(folder.inWarnings);

    // A Matching folder always lists its subfolders, and an App folder has its items instead.
    if (!matching && !app) {
        m_subfolders = new QCheckBox(this);
        m_subfolders->setChecked(folder.subfolders);
    }

    m_excludes->setWordWrap(true);
    m_excludes->setTextFormat(Qt::PlainText);
    auto *chooseExcludes = new QPushButton(tr("&Choose…"), this);
    connect(chooseExcludes, &QPushButton::clicked, this, &FolderDialog::chooseExcludes);
    m_excludeRow = new QHBoxLayout;
    m_excludeRow->addWidget(m_excludes, 1);
    m_excludeRow->addWidget(chooseExcludes);
    m_excludeHint =
        new QLabel(tr("Folders directly inside this one that cleaning never touches."), this);
    m_excludeHint->setWordWrap(true);

    auto *form = m_form = new QFormLayout;
    // macOS keeps fields at their size hint by default, which leaves the text fields narrow.
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("&Name:"), m_name);
    // A row given a layout gets no buddy, and the label would show its '&'.
    auto *pathLabel = new QLabel(tr("&Path:"), this);
    pathLabel->setBuddy(m_path);
    form->addRow(pathLabel, pathRow);
    if (m_kind)
        form->addRow(tr("&Kind:"), m_kind);
    form->addRow(tr("Cleans:"), m_kindDescription);
    if (m_types)
        form->addRow(app ? tr("&Parts:") : tr("&Types:"), m_types);
    auto *excludeLabel = new QLabel(tr("&Excluded:"), this);
    excludeLabel->setBuddy(chooseExcludes);
    form->addRow(excludeLabel, m_excludeRow);
    form->addRow(QString(), m_excludeHint);
    form->addRow(tr("&Warn above, to clean:"), m_warn);
    form->addRow(QString(), m_inWarnings);
    if (m_subfolders)
        form->addRow(QString(), m_subfolders);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_path, &QLineEdit::textChanged, this, &FolderDialog::updateOk);
    connect(m_name, &QLineEdit::textChanged, this, &FolderDialog::updateOk);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form, 1);
    layout->addWidget(buttons);
    updateKind();
    updateOk();
}

void FolderDialog::updateKind()
{
    const bool watched = m_folder.kind == Folder::Kind::Watch;
    // Nor does an App folder have anything to exclude: its cleaner says what goes.
    const bool excludes = !watched && m_folder.kind != Folder::Kind::App;
    m_kindDescription->setText(Folder::kindDescription(m_folder.kind));
    // Cleaning never touches a Watch folder, so there is nothing to exclude. The excluded folders
    // are kept for when it becomes a Whole folder.
    m_form->setRowVisible(m_excludeRow, excludes);
    m_form->setRowVisible(m_excludeHint, excludes);
    if (auto *label = qobject_cast<QLabel *>(m_form->labelForField(m_warn)))
        label->setText(watched ? tr("&Warn above, size:") : tr("&Warn above, to clean:"));
    m_inWarnings->setToolTip(
        watched ? tr("Whether this folder's warning size can make the tray icon warn and notify.")
                : tr("Whether this folder's space to clean, and its own warning size, can make "
                     "the tray icon warn and notify."));
    if (m_subfolders) {
        m_subfolders->setText(watched ? tr("Show the size of each &subfolder")
                                      : tr("Show and clean &subfolders one by one"));
        m_subfolders->setToolTip(
            watched ? tr("Adds a list of the folders directly inside this one, with the space each "
                         "takes. Double-click the folder to see it.")
                    : tr("Adds a Subfolders tab to what cleaning deletes, with a Clean button for "
                         "each folder directly inside this one."));
    }
}

Folder FolderDialog::folder() const
{
    Folder f = m_folder;
    f.name = m_name->text().trimmed();
    f.path = QDir::cleanPath(QDir::fromNativeSeparators(m_path->text().trimmed()));
    if (f.name.isEmpty())
        f.name = QFileInfo(f.path).fileName();
    if (m_types) {
        QStringList &ids = f.kind == Folder::Kind::App ? f.parts : f.typeIds;
        ids.clear();
        for (int i = 0; i < m_types->count(); ++i) {
            if (m_types->item(i)->checkState() == Qt::Checked)
                ids.append(m_types->item(i)->data(TypeIdRole).toString());
        }
    }
    f.warnBytes = m_warn->bytes();
    f.inWarnings = m_inWarnings->isChecked();
    if (m_subfolders)
        f.subfolders = m_subfolders->isChecked();
    return f;
}

void FolderDialog::chooseExcludes()
{
    const QString path = QDir::cleanPath(QDir::fromNativeSeparators(m_path->text().trimmed()));
    ExcludeDialog dialog(path, m_folder.excludes, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_folder.excludes = dialog.excludes();
    m_excludes->setText(ExcludeDialog::summary(m_folder.excludes));
}

void FolderDialog::browse()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder"), m_path->text());
    if (dir.isEmpty())
        return;
    m_path->setText(QDir::toNativeSeparators(dir));
    if (m_name->text().trimmed().isEmpty())
        m_name->setText(QFileInfo(dir).fileName());
}

void FolderDialog::updateOk()
{
    // A Matching folder needs a type, and an App folder a part; without one it would delete nothing.
    bool ready = !m_types;
    for (int i = 0; m_types && i < m_types->count() && !ready; ++i)
        ready = m_types->item(i)->checkState() == Qt::Checked;
    m_ok->setEnabled(ready && !m_path->text().trimmed().isEmpty());
}
