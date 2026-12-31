#include "FindingsView.h"

#include "Format.h"
#include "ItemCheckStyle.h"

#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int PathRole = Qt::UserRole + 1;
constexpr int VerdictRole = Qt::UserRole + 2;  // of a section

// A longer Unused section starts closed, so that the user's choices are in view.
constexpr int MaxOpenUnused = 8;

constexpr int NameColumn = 0;
constexpr int SizeColumn = 1;
constexpr int ReasonColumn = 2;
} // namespace

FindingsView::FindingsView(QWidget *parent)
    : QWidget(parent)
    , m_summary(new QLabel(this))
    , m_notice(new QLabel(this))
    , m_tree(new QTreeWidget(this))
{
    m_summary->setWordWrap(true);
    m_notice->setWordWrap(true);
    m_notice->setTextFormat(Qt::PlainText);  // it can hold the name of a folder
    m_notice->hide();
    m_tree->setHeaderLabels({tr("Item"), tr("Size"), tr("Why")});
    m_tree->setUniformRowHeights(true);
    m_tree->setTextElideMode(Qt::ElideMiddle);  // the end of a path tells projects apart
    m_tree->header()->setStretchLastSection(true);
    ItemCheckStyle::apply(m_tree);
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        const QString path = item->data(NameColumn, PathRole).toString();
        // A section's own box follows its items.
        if (m_filling || column != NameColumn || path.isEmpty())
            return;
        m_checked.insert(path, item->checkState(NameColumn) == Qt::Checked);
        updateSummary();
        emit checkedChanged();
    });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_summary);
    layout->addWidget(m_notice);
    layout->addWidget(m_tree, 1);
}

void FindingsView::setResult(const ScanResult &result)
{
    if (result.valid && m_result.valid && result.finishedAt == m_result.finishedAt)
        return;
    m_result = result;

    QStringList notices;
    for (const Finding &f : result.findings) {
        if (!f.notice.isEmpty() && !notices.contains(f.notice))
            notices.append(f.notice);
    }
    notices.sort();  // not by size, which changes from scan to scan
    m_notice->setText(notices.join(QLatin1Char('\n')));
    m_notice->setVisible(!notices.isEmpty());

    struct Section
    {
        Verdict verdict;
        QString title;
        QString hint;
    };
    const QList<Section> sections{
        {Verdict::Unused, tr("Unused"), tr("The folder's Clean button deletes all of these.")},
        {Verdict::Choice, tr("Your choice"),
         tr("Probably not needed. These are deleted only when you check them here.")},
        {Verdict::Kept, tr("Kept"), tr("In use, or not understood. These are never deleted.")},
    };

    // What the user opened or closed stays so in the next scan.
    QHash<int, bool> open;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *top = m_tree->topLevelItem(i);
        open.insert(top->data(NameColumn, VerdictRole).toInt(), top->isExpanded());
    }

    const bool hasChoices =
        std::any_of(result.findings.cbegin(), result.findings.cend(),
                    [](const Finding &f) { return f.verdict == Verdict::Choice; });
    m_filling = true;
    m_tree->clear();
    for (const Section &section : sections) {
        auto *top = new QTreeWidgetItem;
        qint64 bytes = 0;
        const bool checkable = section.verdict != Verdict::Kept;
        for (const Finding &f : result.findings) {
            if (f.verdict != section.verdict)
                continue;
            bytes += f.bytes;
            auto *row = new QTreeWidgetItem(top);
            row->setText(NameColumn, f.name);
            row->setText(SizeColumn, Format::bytes(f.bytes));
            row->setTextAlignment(SizeColumn, Qt::AlignRight | Qt::AlignVCenter);
            row->setText(ReasonColumn, f.reason);
            row->setToolTip(NameColumn, QDir::toNativeSeparators(f.path));
            row->setToolTip(ReasonColumn, f.reason);
            row->setData(NameColumn, PathRole, f.path);
            if (checkable) {
                const bool on = m_checked.value(f.path, f.verdict == Verdict::Unused);
                row->setCheckState(NameColumn, on ? Qt::Checked : Qt::Unchecked);
            }
        }
        if (top->childCount() == 0) {
            delete top;
            continue;
        }
        top->setText(NameColumn, tr("%1 (%2)").arg(section.title).arg(top->childCount()));
        top->setText(SizeColumn, Format::bytes(bytes));
        top->setTextAlignment(SizeColumn, Qt::AlignRight | Qt::AlignVCenter);
        top->setText(ReasonColumn, section.hint);
        top->setToolTip(ReasonColumn, section.hint);
        if (checkable)
            top->setFlags(top->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        QFont bold = font();
        bold.setBold(true);
        top->setFont(NameColumn, bold);
        top->setFont(SizeColumn, bold);
        top->setData(NameColumn, VerdictRole, int(section.verdict));
        m_tree->addTopLevelItem(top);
        // With no choices to make, the reasons to keep things are what is left to see.
        const bool startsOpen = section.verdict == Verdict::Choice
                                || (section.verdict == Verdict::Unused
                                    && top->childCount() <= MaxOpenUnused)
                                || (section.verdict == Verdict::Kept && !hasChoices);
        top->setExpanded(open.value(int(section.verdict), startsOpen));
    }
    m_filling = false;
    m_tree->resizeColumnToContents(SizeColumn);
    m_tree->setColumnWidth(NameColumn, 260);
    updateSummary();
    emit checkedChanged();
}

QList<Finding> FindingsView::checkedFindings() const
{
    QList<Finding> checked;
    for (const Finding &f : m_result.findings) {
        if (f.verdict != Verdict::Kept && m_checked.value(f.path, f.verdict == Verdict::Unused))
            checked.append(f);
    }
    return checked;
}

QStringList FindingsView::checkedPaths() const
{
    QStringList paths;
    for (const Finding &f : checkedFindings())
        paths.append(f.path);
    return paths;
}

qint64 FindingsView::checkedBytes() const
{
    qint64 bytes = 0;
    for (const Finding &f : checkedFindings())
        bytes += f.bytes;
    return bytes;
}

void FindingsView::updateSummary()
{
    if (!m_result.error.isEmpty())
        m_summary->setText(m_result.error);
    else if (!m_result.valid)
        m_summary->setText(tr("The folder has not been scanned yet."));
    else
        m_summary->setText(tr("%n item(s) checked, %1 in all, last scanned %2.", nullptr,
                              static_cast<int>(checkedPaths().size()))
                               .arg(Format::bytes(checkedBytes()),
                                    QLocale().toString(m_result.finishedAt, QLocale::ShortFormat)));
}
