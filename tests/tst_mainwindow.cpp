#include "clean/KnownCaches.h"
#include "clean/Monitor.h"
#include "model/Store.h"
#include "ui/CleanAllDialog.h"
#include "ui/CleanChoice.h"
#include "ui/CleanDetailsDialog.h"
#include "ui/ItemsDialog.h"
#include "ui/CleanableListView.h"
#include "ui/AppsDialog.h"
#include "ui/DetectDialog.h"
#include "ui/ExcludeDialog.h"
#include "ui/FindingsView.h"
#include "ui/FolderDelegate.h"
#include "ui/FolderDialog.h"
#include "ui/FolderListView.h"
#include "ui/FolderModel.h"
#include "ui/Icons.h"
#include "ui/UsagePanel.h"
#include "ui/Format.h"
#include "ui/FreeSpaceDialog.h"
#include "ui/GroupListView.h"
#include "ui/GroupModel.h"
#include "ui/MainWindow.h"
#include "ui/SettingsDialog.h"
#include "ui/SizeSpinBox.h"
#include "ui/Spinner.h"
#include "ui/SubfolderModel.h"
#include "ui/SubfolderPanel.h"
#include "ui/SystemFoldersDialog.h"
#include "ui/TypesDialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QProxyStyle>
#include <QPushButton>
#include <QMessageBox>
#include <QScreen>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QTest>
#include <QTreeWidget>

#include <functional>
#include <memory>

namespace {
void writeFile(const QString &path, int bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(QByteArray(bytes, 'x'));
}
} // namespace

// Drives the main window on the offscreen platform.
class TestMainWindow : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Keep QSettings (window geometry) away from the real application's.
        QCoreApplication::setOrganizationName(QStringLiteral("dev-asset-cleaner-tests"));
        QSettings().remove(QStringLiteral("view"));
        QSettings().remove(QStringLiteral("window"));
    }

    void cleanupTestCase()
    {
        QSettings().remove(QStringLiteral("view"));
        QSettings().remove(QStringLiteral("window"));
    }

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        writeFile(m_dir->filePath(QStringLiteral("projects/app/Cargo.toml")), 10);
        writeFile(m_dir->filePath(QStringLiteral("projects/app/target/debug/app")), 4000);
        writeFile(m_dir->filePath(QStringLiteral("cache/blob")), 700);

        m_store = std::make_unique<Store>(m_dir->filePath(QStringLiteral("data.json")));
        m_store->setAutoSave(false);
        QVERIFY(m_store->load());
        // Keep the test files out of the real trash.
        Settings settings = m_store->settings();
        settings.deleteDirectly = true;
        m_store->setSettings(settings);
        m_monitor = std::make_unique<Monitor>(m_store.get());
        // This computer's own disks could be low on space and add their warning.
        m_monitor->setVolumesForDisplay({});
        m_window = std::make_unique<MainWindow>(m_store.get(), m_monitor.get());
        m_window->setConfirmCleaning(false);
        m_window->showAndFocus();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_list = m_window->findChild<FolderListView *>();
        QVERIFY(m_list);
        m_groups = m_window->findChild<GroupListView *>();
        QVERIFY(m_groups);
    }

    void cleanup()
    {
        if (m_window) {
            m_window->setGroupSort(SortOrder::Manual);
            m_window->setFolderSort(SortOrder::Manual);
        }
        m_window.reset();
        m_monitor.reset();
        m_store.reset();
        m_dir.reset();
    }

    void appFoldersCleanWhatIsChecked()
    {
        const QString derived =
            m_dir->filePath(QStringLiteral("Developer/Xcode/DerivedData/"));
        const QString hash = QStringLiteral("-abcdefghijklmnopqrstuvwxyzab");
        const auto addProject = [&](const QString &name, const QByteArray &project) {
            writeFile(derived + name + hash + QStringLiteral("/Build/out"), 5000);
            QFile plist(derived + name + hash + QStringLiteral("/info.plist"));
            QVERIFY(plist.open(QIODevice::WriteOnly));
            plist.write("<plist><dict><key>WorkspacePath</key><string>" + project
                        + "</string></dict></plist>");
        };
        addProject(QStringLiteral("Gone"), m_dir->filePath(QStringLiteral("nope")).toUtf8());
        addProject(QStringLiteral("There"), m_dir->path().toUtf8());
        writeFile(derived + QStringLiteral("Unsure") + hash + QStringLiteral("/Build/out"), 3000);

        const qint64 unsureBytes =
            Scanner::diskSize(derived + QStringLiteral("Unsure") + hash);  // whole disk blocks
        QVERIFY(unsureBytes > 0);

        const AppCleaner *xcode = AppCleaners::byId(QStringLiteral("xcode"));
        QVERIFY(xcode);
        const QString root = m_dir->filePath(QStringLiteral("Developer"));
        {
            // The dialog shows what it could free, once scanned.
            AppsDialog dialog(m_store.get(), {{xcode, root}});
            QCOMPARE(dialog.chosen().size(), 1);
            QTreeWidgetItem *item = dialog.findChild<QTreeWidget *>()->topLevelItem(0);
            QTRY_COMPARE(item->text(2), Format::bytes(unsureBytes));
        }

        Folder f;
        f.kind = Folder::Kind::App;
        f.name = xcode->name();
        f.app = xcode->id();
        f.parts = {xcode->parts().first().id};
        f.path = root;
        f.groupId = m_store->groups().first().id;
        f.id = m_store->addFolder(f);
        QTRY_VERIFY(m_monitor->result(f.id).valid && !m_monitor->isBusy());
        const FolderModel *model = m_window->findChild<FolderModel *>();
        const QModelIndex row = model->index(model->rowOf(f.id));
        QVERIFY(row.data(FolderModel::CanCleanRole).toBool());
        QVERIFY(row.data(FolderModel::AppRole).toBool());
        QCOMPARE(row.data(FolderModel::TypesRole).toString(), xcode->parts().first().name);
        // The space to choose is under the space to clean.
        const QString toChoose = Format::bytes(unsureBytes) + QStringLiteral(" to choose");
        QCOMPARE(row.data(FolderModel::ChoiceBytesRole).toLongLong(), unsureBytes);
        QVERIFY(FolderDelegate::headline(row).endsWith(QStringLiteral(" to clean")));
        QCOMPARE(FolderDelegate::secondLine(row), toChoose);
        QVERIFY(row.data(Qt::ToolTipRole).toString().contains(Format::bytes(unsureBytes)));

        // Once added, it cannot be added again.
        QVERIFY(AppsDialog(m_store.get(), {{xcode, root}}).chosen().isEmpty());

        FolderDialog edit(m_store.get(), f);
        QCOMPARE(edit.folder(), f);
        auto *parts = edit.findChild<QListWidget *>();
        QCOMPARE(parts->count(), xcode->parts().size());
        parts->item(0)->setCheckState(Qt::Unchecked);
        QVERIFY(edit.folder().parts.isEmpty());
        QVERIFY(!edit.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->isEnabled());

        CleanDetailsDialog details(m_store.get(), m_monitor.get(), f.id,
                                   CleanDetailsDialog::Tab::Items);
        FindingsView *findings = details.findings();
        QVERIFY(findings);
        QVERIFY(!details.hasSubfolders());
        QCOMPARE(findings->tree()->topLevelItemCount(), 3);
        const QString gone = derived + QStringLiteral("Gone") + hash;
        const QString unsure = derived + QStringLiteral("Unsure") + hash;
        QCOMPARE(findings->checkedPaths(), QStringList{gone});
        QVERIFY(details.cleanButton()->isEnabled());

        // A section's box checks and unchecks its items.
        findings->tree()->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
        QVERIFY(findings->checkedPaths().isEmpty());
        QVERIFY(!details.cleanButton()->isEnabled());
        findings->tree()->topLevelItem(1)->child(0)->setCheckState(0, Qt::Checked);
        QCOMPARE(findings->checkedPaths(), QStringList{unsure});
        QCOMPARE(findings->checkedBytes(), unsureBytes);
        QVERIFY(details.cleanButton()->isEnabled());

        // The checks outlive a new scan.
        m_monitor->rescan(f.id);
        QTRY_VERIFY(!m_monitor->isBusy());
        QCOMPARE(findings->checkedPaths(), QStringList{unsure});

        m_monitor->cleanChosen(f.id, findings->checkedPaths(), CleanMethod::Delete);
        QTRY_VERIFY(!m_monitor->isBusy());
        QVERIFY(!QFile::exists(unsure));
        QVERIFY(QFile::exists(gone));
        QCOMPARE(findings->tree()->topLevelItemCount(), 2);
        QVERIFY(!details.cleanButton()->isEnabled());

        // The row's Clean button deletes what is unused.
        emit m_list->cleanRequested(f.id);
        QTRY_VERIFY(!QFile::exists(gone));
        QTRY_VERIFY(!m_monitor->isBusy());
        QVERIFY(QFile::exists(derived + QStringLiteral("There") + hash));
        QCOMPARE(FolderDelegate::headline(row), QStringLiteral("Nothing to clean"));

        // With nothing unused, the space to choose stays in the second line.
        writeFile(unsure + QStringLiteral("/Build/out"), 3000);
        m_monitor->rescan(f.id);
        QTRY_VERIFY(!m_monitor->isBusy());
        QCOMPARE(FolderDelegate::headline(row), QStringLiteral("Nothing to clean"));
        QCOMPARE(FolderDelegate::secondLine(row), toChoose);
        QVERIFY(!row.data(FolderModel::CanCleanRole).toBool());
    }

    void addedFoldersAreScanned()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching, {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QCOMPARE(m_store->folders().size(), 2);
        QCOMPARE(m_store->folders().at(1).kind, Folder::Kind::Whole);

        const QUuid projects = m_store->folders().at(0).id;
        QTRY_VERIFY(m_monitor->result(projects).valid);
        QCOMPARE(m_monitor->result(projects).cleanableBytes, 4000);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);

        // A folder's warning measures its space to clean (4000 bytes), not its size (4010).
        Folder f = *m_store->folder(projects);
        f.warnBytes = 4005;
        m_store->updateFolder(f);
        QTRY_VERIFY(m_monitor->result(projects).valid);
        QVERIFY(!m_monitor->warnings().largeFolders.contains(projects));
        f.warnBytes = 3999;
        m_store->updateFolder(f);
        QTRY_VERIFY(m_monitor->result(projects).valid);
        QVERIFY(m_monitor->warnings().largeFolders.contains(projects));
        f.warnBytes = 0;
        m_store->updateFolder(f);

        // Adding the same folder again selects it instead.
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Whole);
        QCOMPARE(m_store->folders().size(), 2);
        QCOMPARE(m_list->currentId(), projects);
    }

    void cleaningMovesToTheTrashUnlessSetToDelete()
    {
        Settings settings;
        QCOMPARE(CleanChoice::method(settings), CleanMethod::Trash);
        settings.deleteDirectly = true;
        QCOMPARE(CleanChoice::method(settings), CleanMethod::Delete);

        // A trash is emptied, not moved to the trash again.
        const QString projects = m_dir->filePath(QStringLiteral("projects"));
        QCOMPARE(CleanChoice::forFolder(CleanMethod::Trash, projects), CleanMethod::Trash);
#ifdef Q_OS_WIN
        const QString trash = m_dir->filePath(QStringLiteral("$Recycle.Bin/S-1-5-test"));
#else
        const QString trash = m_dir->filePath(QStringLiteral(".Trash"));
#endif
        QCOMPARE(CleanChoice::forFolder(CleanMethod::Trash, trash), CleanMethod::Delete);
    }

    void cleanButtonCleansOneFolder()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching, {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);

        const QModelIndex first = m_list->folderModel()->index(0);
        QTRY_VERIFY(first.data(FolderModel::CanCleanRole).toBool());
        const QRect button =
            FolderDelegate::buttonRect(m_list->visualRect(first), m_list->fontMetrics());
        QTest::mouseClick(m_list->viewport(), Qt::LeftButton, {}, button.center());

        const QUuid projects = m_store->folders().at(0).id;
        QTRY_VERIFY(!QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/app/target"))));
        QTRY_COMPARE(m_monitor->state(projects), Monitor::State::Idle);
        QCOMPARE(m_monitor->result(projects).cleanableBytes, 0);
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/app/Cargo.toml"))));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/blob"))));
    }

    void doubleClickShowsItemsAndCleans()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);
        const QUuid projects = m_store->folders().at(0).id;
        const QModelIndex first = m_list->folderModel()->index(0);
        QTRY_VERIFY(first.data(FolderModel::CanCleanRole).toBool());

        // The dialog runs with exec(): check it from inside its event loop, and always close it.
        bool opened = false, itemsTab = false, enabledBefore = false, cleaned = false,
             disabledAfter = false, stillOpen = false, itemsFollow = false, quietBefore = false,
             busyDuring = false, quietAfter = false;
        QString doneText;
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<CleanDetailsDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            opened = true;
            itemsTab = dialog->tabs()->currentIndex() == 0;
            auto *tree = dialog->findChild<QTreeWidget *>();
            enabledBefore = dialog->cleanButton()->isEnabled() && tree
                            && tree->topLevelItemCount() > 0;
            quietBefore = !dialog->spinner()->isVisible() && dialog->status()->text().isEmpty();
            QTest::mouseClick(dialog->cleanButton(), Qt::LeftButton);
            // The cleaning's end waits for the event loop, so it is still under way here.
            busyDuring = dialog->spinner()->isVisible() && !dialog->status()->text().isEmpty()
                         && !dialog->cleanButton()->isEnabled();
            cleaned = QTest::qWaitFor([&] {
                return !QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/app/target")))
                       && m_monitor->state(projects) == Monitor::State::Idle;
            });
            disabledAfter = !dialog->cleanButton()->isEnabled();
            itemsFollow = tree && tree->topLevelItemCount() == 0;
            stillOpen = dialog->isVisible();
            quietAfter = !dialog->spinner()->isVisible();
            doneText = dialog->status()->text();
            dialog->reject();
        });
        // Double click the row away from its Clean button.
        const QRect rect = m_list->visualRect(first);
        QTest::mouseDClick(m_list->viewport(), Qt::LeftButton, {},
                           QPoint(rect.left() + 10, rect.center().y()));

        QVERIFY(opened);
        QVERIFY(itemsTab);
        QVERIFY(enabledBefore);
        QVERIFY(cleaned);
        // The dialog stays open and shows the rescan, with nothing left to clean.
        QVERIFY(stillOpen);
        QVERIFY(disabledAfter);
        QVERIFY(itemsFollow);
        // It says that the cleaning runs, and then what it did.
        QVERIFY(quietBefore);
        QVERIFY(busyDuring);
        QVERIFY(quietAfter);
        QVERIFY2(doneText.contains(Format::bytes(4000)), qPrintable(doneText));
        QCOMPARE(m_monitor->result(projects).cleanableBytes, 0);
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/app/Cargo.toml"))));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/blob"))));
    }

    // Simulators, for example, are deleted by their app's tool and never go to the trash.
    void noticesAreShownOnceAboveTheFindings()
    {
        const auto finding = [](const QString &name, qint64 bytes, const QString &notice) {
            Finding f;
            f.path = QStringLiteral("/made up/") + name;
            f.name = name;
            f.bytes = bytes;
            f.notice = notice;
            return f;
        };
        const QString first = QStringLiteral("Running with A");
        const QString second = QStringLiteral("Running with B");
        ScanResult r;
        r.valid = true;
        r.finishedAt = QDateTime::currentDateTime();
        r.findings = {finding(QStringLiteral("1"), 40, second),
                      finding(QStringLiteral("2"), 30, first),
                      finding(QStringLiteral("3"), 20, second),
                      finding(QStringLiteral("4"), 10, {})};
        FindingsView view;
        view.setResult(r);
        QVERIFY(!view.notice()->isHidden());
        QCOMPARE(view.notice()->text(), first + QLatin1Char('\n') + second);

        // The next scan finds nothing running.
        for (Finding &f : r.findings)
            f.notice.clear();
        r.finishedAt = r.finishedAt.addSecs(1);
        view.setResult(r);
        QVERIFY(view.notice()->isHidden());
    }

    void theQuestionSaysWhatCannotGoToTheTrash()
    {
        Settings settings = m_store->settings();
        settings.deleteDirectly = false;
        m_store->setSettings(settings);
        Folder f;
        f.kind = Folder::Kind::App;
        f.name = QStringLiteral("Xcode");
        f.app = QStringLiteral("xcode");
        f.path = m_dir->path();
        f.groupId = m_store->groups().first().id;
        f.id = m_store->addFolder(f);
        QTRY_VERIFY(m_monitor->result(f.id).valid && !m_monitor->isBusy());
        // Made up, and nothing here is confirmed: no tool runs.
        ScanResult r;
        r.valid = true;
        r.finishedAt = QDateTime::currentDateTime().addSecs(1);
        r.findings = {{m_dir->filePath(QStringLiteral("file")), 1000, Verdict::Choice,
                       QStringLiteral("File"), QStringLiteral("Why"), {}, {}, {}},
                      {m_dir->filePath(QStringLiteral("tool")), 2000, Verdict::Choice,
                       QStringLiteral("Simulator"), QStringLiteral("Why"),
                       QStringLiteral("device:made up"), {}, {}}};
        m_monitor->setResultForDisplay(f.id, r);
        m_window->setConfirmCleaning(true);

        struct Question
        {
            QString text, hint;
        };
        QList<Question> questions;  // for the file, the simulator and both
        QTimer::singleShot(0, this, [&] {
            auto *dialog = qobject_cast<CleanDetailsDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            const auto ask = [&](bool file, bool tool) {
                QTreeWidgetItem *choices = dialog->findings()->tree()->topLevelItem(0);
                choices->child(0)->setCheckState(0, file ? Qt::Checked : Qt::Unchecked);
                choices->child(1)->setCheckState(0, tool ? Qt::Checked : Qt::Unchecked);
                QTimer::singleShot(0, dialog, [&] {
                    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if (!box)
                        return;
                    questions.append({box->text(), box->informativeText()});
                    box->reject();
                });
                dialog->cleanButton()->click();
            };
            ask(true, false);
            ask(false, true);
            ask(true, true);
            dialog->reject();
        });
        emit m_list->detailsRequested(f.id);

        QCOMPARE(questions.size(), 3);
        const QString forGood = QStringLiteral("cannot be undone");
        QVERIFY(!questions.at(0).text.contains(forGood) && questions.at(0).hint.isEmpty());
        QVERIFY(questions.at(1).text.contains(forGood) && questions.at(1).hint.isEmpty());
        QVERIFY(!questions.at(2).text.contains(forGood));
        QVERIFY(questions.at(2).hint.contains(Format::bytes(2000)));
    }

    void toolCachesSayWhatToKnow()
    {
        const QList<QByteArray> variables{"PLAYWRIGHT_BROWSERS_PATH", "PUPPETEER_CACHE_DIR",
                                          "UV_CACHE_DIR", "GOMODCACHE"};
        QList<std::pair<QByteArray, QByteArray>> before;
        for (const QByteArray &variable : variables) {
            if (qEnvironmentVariableIsSet(variable.constData()))
                before.append({variable, qgetenv(variable.constData())});
        }
        const auto restore = qScopeGuard([&] {
            for (const QByteArray &variable : variables)
                qunsetenv(variable.constData());
            for (const auto &[variable, value] : before)
                qputenv(variable.constData(), value);
        });
        const auto pathOf = [](const QString &name) {
            for (const KnownCache &cache : KnownCaches::find()) {
                if (cache.name == name)
                    return cache.path;
            }
            return QString();
        };
        for (const QByteArray &variable : variables) {
            const QString folder = QDir::cleanPath(m_dir->filePath(QString::fromLatin1(variable)));
            writeFile(folder + QStringLiteral("/file"), 100);
            qputenv(variable.constData(), QDir::toNativeSeparators(folder).toLocal8Bit());
        }
        const QString uv = QDir::cleanPath(m_dir->filePath(QStringLiteral("UV_CACHE_DIR")));
        const QString go = QDir::cleanPath(m_dir->filePath(QStringLiteral("GOMODCACHE")));
        QCOMPARE(pathOf(QStringLiteral("uv cache")), uv);
        QCOMPARE(pathOf(QStringLiteral("Go module cache")), go);
        QVERIFY(pathOf(QStringLiteral("Playwright browsers")).endsWith("/PLAYWRIGHT_BROWSERS_PATH"));
        QVERIFY(pathOf(QStringLiteral("Puppeteer browsers")).endsWith("/PUPPETEER_CACHE_DIR"));
        QVERIFY(KnownCaches::note(uv).contains(QStringLiteral("uvx")));
        QVERIFY(KnownCaches::note(go).isEmpty());
        QVERIFY(KnownCaches::note(m_dir->path()).isEmpty());

        // With the value 0 the browsers are in the projects, whatever folder the app runs in.
        const QString current = QDir::currentPath();
        writeFile(m_dir->filePath(QStringLiteral("0/file")), 100);
        QVERIFY(QDir::setCurrent(m_dir->path()));
        qputenv("PLAYWRIGHT_BROWSERS_PATH", "0");
        const QString playwright = pathOf(QStringLiteral("Playwright browsers"));
        QVERIFY(QDir::setCurrent(current));
        QVERIFY(playwright != QStringLiteral("0"));

        // Adding one with a note asks first, and one without does not.
        QMenu *menu = nullptr;
        for (QMenu *m : m_window->findChildren<QMenu *>()) {
            if (m->title() == QStringLiteral("Add a &tool cache"))
                menu = m;
        }
        QVERIFY(menu);
        const auto add = [&](const QString &name, bool accept) {
            QString note;
            QTimer::singleShot(0, this, [&] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    note = box->informativeText();
                    if (accept)
                        box->defaultButton()->click();
                    else
                        box->reject();
                }
            });
            emit menu->aboutToShow();
            for (QAction *action : menu->actions()) {
                if (action->text().startsWith(name)) {
                    action->trigger();
                    break;
                }
            }
            QCoreApplication::processEvents();
            return note;
        };
        const QString uvName = QStringLiteral("uv cache");
        QCOMPARE(add(uvName, false), KnownCaches::note(uv));
        QVERIFY(!m_store->folderWithPath(uv));
        QCOMPARE(add(uvName, true), KnownCaches::note(uv));
        QVERIFY(m_store->folderWithPath(uv));
        QCOMPARE(add(QStringLiteral("Go module cache"), true), QString());
        QVERIFY(m_store->folderWithPath(go));

        // The question before cleaning says it again.
        const QUuid id = m_store->folderWithPath(uv)->id;
        QTRY_VERIFY(!m_monitor->isBusy());
        QCOMPARE(m_monitor->result(id).cleanableBytes, 100);
        m_window->setConfirmCleaning(true);
        QString hint;
        QTimer::singleShot(0, this, [&] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                hint = box->informativeText();
                box->reject();
            }
        });
        emit m_list->cleanRequested(id);
        QCOMPARE(hint, KnownCaches::note(uv));
        QVERIFY(QFileInfo::exists(uv + QStringLiteral("/file")));
    }

    void subfolderDialogCleansOneSubfolder()
    {
        writeFile(m_dir->filePath(QStringLiteral("projects/lib/Cargo.toml")), 10);
        writeFile(m_dir->filePath(QStringLiteral("projects/lib/target/out")), 300);
        writeFile(m_dir->filePath(QStringLiteral("projects/keep/Cargo.toml")), 10);
        writeFile(m_dir->filePath(QStringLiteral("projects/keep/target/out")), 50);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        Folder f = m_store->folders().at(0);
        QTRY_VERIFY(m_monitor->result(f.id).valid);
        QTRY_COMPARE(m_monitor->state(f.id), Monitor::State::Idle);
        f.excludes = {QStringLiteral("keep")};
        m_store->updateFolder(f);
        m_monitor->rescan(f.id);
        QTRY_COMPARE(m_monitor->result(f.id).cleanableBytes, 4300);
        QTRY_COMPARE(m_monitor->state(f.id), Monitor::State::Idle);

        // Opened on the Items tab, the dialog scans no subfolders until the other tab is shown.
        {
            CleanDetailsDialog items(m_store.get(), m_monitor.get(), f.id,
                                     CleanDetailsDialog::Tab::Items, m_window.get());
            QVERIFY(items.hasSubfolders());
            QCOMPARE(items.tabs()->currentIndex(), 0);
            QVERIFY(!items.findChild<SubfolderPanel *>());
            items.tabs()->setCurrentIndex(1);
            QVERIFY(items.findChild<SubfolderPanel *>());
        }

        CleanDetailsDialog dialog(m_store.get(), m_monitor.get(), f.id,
                                  CleanDetailsDialog::Tab::Subfolders, m_window.get());
        dialog.setConfirmCleaning(false);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QCOMPARE(dialog.tabs()->currentIndex(), 1);
        SubfolderModel *model = dialog.subfolderPanel()->model();
        QCOMPARE(model->rowCount(), 3);
        QTRY_VERIFY(!model->isBusy());
        const int app = model->rowOf(QStringLiteral("app"));
        const int keep = model->rowOf(QStringLiteral("keep"));
        const int lib = model->rowOf(QStringLiteral("lib"));
        QCOMPARE(model->resultAt(app).cleanableBytes, 4000);
        QCOMPARE(model->resultAt(lib).cleanableBytes, 300);
        // An excluded subfolder is sized but has nothing to clean.
        QVERIFY(model->isExcluded(keep));
        QCOMPARE(model->resultAt(keep).totalBytes, 60);
        QCOMPARE(model->resultAt(keep).cleanableBytes, 0);
        QVERIFY(!model->index(keep).data(FolderModel::CanCleanRole).toBool());

        // Click lib's Clean button. The list is sorted by space to clean: app, lib, keep.
        auto *list = dialog.findChild<CleanableListView *>();
        QVERIFY(list);
        QCOMPARE(list->model()->index(0, 0).data().toString(), QStringLiteral("app"));
        const QModelIndex row = list->model()->index(1, 0);
        QCOMPARE(row.data().toString(), QStringLiteral("lib"));
        const QRect button = FolderDelegate::buttonRect(list->visualRect(row), list->fontMetrics());
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, button.center());

        QTRY_VERIFY(!QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/lib/target"))));
        QTRY_VERIFY(!model->isBusy());
        QCOMPARE(model->resultAt(lib).cleanableBytes, 0);
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/app/target/debug/app"))));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/keep/target/out"))));
        // The folder's own scan follows.
        QTRY_COMPARE(m_monitor->result(f.id).cleanableBytes, 4000);

        // Excluded subfolders are never cleaned, even when asked directly.
        model->clean(keep, CleanMethod::Delete);
        QVERIFY(!model->isBusy());

        // The Items tab follows the folder's scans.
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        QTRY_COMPARE(tree->topLevelItemCount(), int(m_monitor->result(f.id).items.size()));

        // A Whole folder has no Subfolders tab by default, whichever tab is asked for.
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QUuid cache;
        for (const Folder &other : m_store->folders()) {
            if (other.kind == Folder::Kind::Whole)
                cache = other.id;
        }
        CleanDetailsDialog whole(m_store.get(), m_monitor.get(), cache,
                                 CleanDetailsDialog::Tab::Subfolders, m_window.get());
        QVERIFY(!whole.hasSubfolders());
        QCOMPARE(whole.tabs()->count(), 1);
        QVERIFY(!whole.subfolderPanel());
        // Its Items tab shows only the totals, not the list.
        auto *wholeItems = whole.findChild<ItemsView *>();
        QVERIFY(wholeItems);
        QVERIFY(wholeItems->isSummaryOnly());
        QCOMPARE(whole.findChild<QTreeWidget *>()->topLevelItemCount(), 0);
        QVERIFY(!dialog.findChild<ItemsView *>()->isSummaryOnly());
    }

    void wholeFolderCleansOneSubfolder()
    {
        writeFile(m_dir->filePath(QStringLiteral("cache/one/a")), 300);
        writeFile(m_dir->filePath(QStringLiteral("cache/two/b")), 200);
        writeFile(m_dir->filePath(QStringLiteral("cache/keep/c")), 50);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole, {},
                                {}, {}, {QStringLiteral("keep")}, true);
        const QUuid id = m_store->folders().at(0).id;
        QTRY_COMPARE(m_monitor->result(id).cleanableBytes, 1200);
        QTRY_VERIFY(!m_monitor->isBusy());

        CleanDetailsDialog dialog(m_store.get(), m_monitor.get(), id,
                                  CleanDetailsDialog::Tab::Subfolders, m_window.get());
        dialog.setConfirmCleaning(false);
        dialog.show();
        QCOMPARE(dialog.tabs()->count(), 2);
        SubfolderModel *model = dialog.subfolderPanel()->model();
        // The file directly in the folder is not a row.
        QCOMPARE(model->rowCount(), 3);
        QTRY_VERIFY(!model->isBusy());
        const int keep = model->rowOf(QStringLiteral("keep"));
        QCOMPARE(model->resultAt(model->rowOf(QStringLiteral("one"))).cleanableBytes, 300);
        QCOMPARE(model->resultAt(keep).cleanableBytes, 0);
        QVERIFY(!model->index(keep).data(FolderModel::CanCleanRole).toBool());
        model->clean(keep, CleanMethod::Delete);
        QVERIFY(!model->isBusy());

        // Cleaning a subfolder deletes it, and its row goes with it.
        dialog.subfolderPanel()->cleanRow(model->rowOf(QStringLiteral("one")));
        QTRY_COMPARE(model->rowCount(), 2);
        QCOMPARE(model->rowOf(QStringLiteral("one")), -1);
        QVERIFY(!QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/one"))));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/two/b"))));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/keep/c"))));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/blob"))));
        QTRY_COMPARE(m_monitor->result(id).cleanableBytes, 900);
        QTRY_VERIFY(!m_monitor->isBusy());

        // Cleaning the whole folder takes the other rows, except the excluded one.
        m_monitor->clean(id, CleanMethod::Delete);
        QTRY_COMPARE(model->rowCount(), 1);
        QCOMPARE(model->nameAt(0), QStringLiteral("keep"));
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/keep/c"))));
    }

    void unsafeWholeFolderCleansNoSubfolder()
    {
        // The home folder is never cleaned whole, so none of its subfolders is either. Here a
        // temporary folder stands in for it.
#ifdef Q_OS_WIN
        const QByteArray variable("USERPROFILE");
#else
        const QByteArray variable("HOME");
#endif
        const QByteArray home = qgetenv(variable.constData());
        const auto restore = qScopeGuard([&] { qputenv(variable.constData(), home); });
        const QString fakeHome = QDir::cleanPath(m_dir->filePath(QStringLiteral("projects")));
        qputenv(variable.constData(), QDir::toNativeSeparators(fakeHome).toLocal8Bit());
        if (QDir::cleanPath(QDir::homePath()) != fakeHome)
            QSKIP("The home folder cannot be replaced here.");

        m_window->addFolderPath(fakeHome, Folder::Kind::Whole, {}, {}, {}, {}, true);
        SubfolderModel model(m_store.get(), m_monitor.get(), m_store->folders().at(0).id);
        QTRY_VERIFY(!model.isBusy());
        QCOMPARE(model.rowCount(), 1);
        QSignalSpy refused(&model, &SubfolderModel::cleanRefused);
        model.clean(0, CleanMethod::Delete);
        QVERIFY(!model.isBusy());
        QCOMPARE(refused.size(), 1);
        QVERIFY(QFileInfo::exists(fakeHome + QStringLiteral("/app/target/debug/app")));
    }

    void watchFolderShowsSubfolderSizes()
    {
        writeFile(m_dir->filePath(QStringLiteral("cache/one/a")), 100000);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Watch, {},
                                {}, {}, {}, true);
        const QUuid id = m_store->folders().at(0).id;
        QTRY_VERIFY(!m_monitor->isBusy());
        bool offered = false;
        for (QAction *action : m_window->findChildren<QAction *>())
            offered = offered || (action->text() == QStringLiteral("Show s&ubfolders…")
                                  && action->isEnabled());
        QVERIFY(offered);

        // Only the sizes: no Items tab, and nothing to clean with.
        CleanDetailsDialog dialog(m_store.get(), m_monitor.get(), id,
                                  CleanDetailsDialog::Tab::Subfolders, m_window.get());
        dialog.show();
        QCOMPARE(dialog.tabs()->count(), 1);
        QVERIFY(!dialog.cleanButton()->isVisible());
        QVERIFY(dialog.findChild<SubfolderPanel *>());
        SubfolderModel *model = dialog.subfolderPanel()->model();
        QTRY_VERIFY(!model->isBusy());
        QCOMPARE(model->rowCount(), 1);
        QVERIFY(model->index(0).data(FolderModel::WatchedBytesRole).toLongLong() >= 100000);
        QVERIFY(!model->index(0).data(FolderModel::CanCleanRole).toBool());
        dialog.subfolderPanel()->cleanRow(0);
        model->clean(0, CleanMethod::Delete);
        QVERIFY(!model->isBusy());
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/one/a"))));
    }

    void subfolderSettingIsOffByDefault()
    {
        Folder f;
        f.path = m_dir->filePath(QStringLiteral("cache"));
        const auto box = [](const QDialog &dialog) {
            for (QCheckBox *b : dialog.findChildren<QCheckBox *>()) {
                if (b->text().contains(QStringLiteral("&subfolder")))
                    return b;
            }
            return static_cast<QCheckBox *>(nullptr);
        };
        for (Folder::Kind kind : {Folder::Kind::Whole, Folder::Kind::Watch}) {
            f.kind = kind;
            FolderDialog dialog(m_store.get(), f);
            QVERIFY(box(dialog));
            QVERIFY(!box(dialog)->isChecked());
            QVERIFY(!dialog.folder().subfolders);
            box(dialog)->setChecked(true);
            QVERIFY(dialog.folder().subfolders);
        }
        // A Matching folder always lists its subfolders, so it has nothing to set.
        f.kind = Folder::Kind::Matching;
        QVERIFY(!box(FolderDialog(m_store.get(), f)));

        SystemFoldersDialog system(m_store.get(), {});
        QVERIFY(box(system));
        QVERIFY(!system.subfolders());
        box(system)->setChecked(true);
        QVERIFY(system.subfolders());
    }

    void cleanAllAsksWhatToClean()
    {
        writeFile(m_dir->filePath(QStringLiteral("cache/other")), 300);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching, {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 5000);
        QTRY_VERIFY(!m_monitor->isBusy());
        const QString blob = m_dir->filePath(QStringLiteral("cache/blob"));
        const QString other = m_dir->filePath(QStringLiteral("cache/other"));
        const QString target = m_dir->filePath(QStringLiteral("projects/app/target"));

        // Canceled, it cleans nothing, though the window does not ask before cleaning a folder.
        bool shown = false;
        cleanSelectedGroups([&](CleanAllDialog *dialog) {
            shown = true;
            dialog->reject();
        });
        QVERIFY(shown);
        QVERIFY(!m_monitor->isBusy());
        QVERIFY(QFile::exists(blob));

        // Everything but one item.
        cleanSelectedGroups([](CleanAllDialog *dialog) {
            dialog->selectAllButton()->click();
            QTRY_VERIFY(dialog->cleanButton()->isEnabled());
            QTreeWidgetItem *cache = dialog->tree()->topLevelItem(1);
            QCOMPARE(cache->childCount(), 2);
            QCOMPARE(cache->checkState(0), Qt::Checked);
            cache->child(0)->setCheckState(0, Qt::Unchecked);  // the largest, blob
            QCOMPARE(cache->checkState(0), Qt::PartiallyChecked);
            dialog->cleanButton()->click();
        });
        QTRY_VERIFY(!m_monitor->isBusy());
        QVERIFY(QFile::exists(blob));
        QVERIFY(!QFile::exists(other));
        QVERIFY(!QFile::exists(target));
        QCOMPARE(m_monitor->cleanableBytes(), 700);

        // The rest.
        cleanSelectedGroups([](CleanAllDialog *dialog) {
            dialog->selectAllButton()->click();
            QTRY_VERIFY(dialog->cleanButton()->isEnabled());
            dialog->cleanButton()->click();
        });
        QTRY_VERIFY(!m_monitor->isBusy());
        QCOMPARE(m_monitor->cleanableBytes(), 0);
        QVERIFY(!QFile::exists(blob));
        QVERIFY(QFileInfo(m_dir->filePath(QStringLiteral("cache"))).isDir());
    }

    void cleanAllDialogSelects()
    {
        const QUuid first = m_store->groups().first().id;
        const QUuid second = m_store->addGroup(QStringLiteral("Caches"));
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching, {QStringLiteral("rust")}, {}, first);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole, {}, {}, second);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);
        QTRY_VERIFY(!m_monitor->isBusy());
        const QUuid cache = m_store->foldersIn({second}).first().id;

        CleanAllDialog dialog(m_store.get(), m_monitor.get(), {first, second}, CleanMethod::Delete);
        const auto bytes = [&dialog] {
            qint64 sum = 0;
            for (const CleanAllDialog::Choice &choice : dialog.chosen())
                sum += choice.bytes;
            return sum;
        };
        const auto rescan = [&] {
            m_monitor->rescan(cache);
            QTRY_VERIFY(!m_monitor->isBusy());
        };
        // Nothing starts checked.
        QCOMPARE(dialog.tree()->topLevelItemCount(), 2);  // the groups
        QCOMPARE(dialog.tree()->topLevelItem(0)->checkState(0), Qt::Unchecked);
        QCOMPARE(dialog.tree()->topLevelItem(1)->checkState(0), Qt::Unchecked);
        QVERIFY(dialog.chosen().isEmpty());
        QVERIFY(!dialog.cleanButton()->isEnabled());
        // With nothing selected, what a new scan adds is not selected either.
        writeFile(m_dir->filePath(QStringLiteral("cache/new")), 50);
        rescan();
        QCOMPARE(dialog.tree()->topLevelItem(1)->child(0)->childCount(), 2);
        QVERIFY(dialog.chosen().isEmpty());

        dialog.selectAllButton()->click();
        QCOMPARE(bytes(), 4750);
        QTRY_VERIFY(dialog.cleanButton()->isEnabled());
        dialog.selectNoneButton()->click();
        QVERIFY(dialog.chosen().isEmpty());
        QTRY_VERIFY(!dialog.cleanButton()->isEnabled());
        dialog.selectAllButton()->click();
        // With everything selected, so is what a new scan adds.
        writeFile(m_dir->filePath(QStringLiteral("cache/later")), 1);
        rescan();
        QCOMPARE(bytes(), 4751);

        // A group's box is for everything in it. The checks outlive a new scan.
        dialog.tree()->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
        QCOMPARE(bytes(), 751);
        dialog.tree()->topLevelItem(1)->child(0)->child(1)->setCheckState(0, Qt::Unchecked);
        QCOMPARE(bytes(), 701);
        // In a folder with only some items selected, a new one is not.
        writeFile(m_dir->filePath(QStringLiteral("cache/newer")), 5);
        rescan();
        QCOMPARE(bytes(), 701);

        // Cleaning waits for the scan of a folder with something selected.
        m_monitor->rescan(cache);
        QVERIFY(!dialog.cleanButton()->isEnabled());
        QTRY_VERIFY(dialog.cleanButton()->isEnabled());
    }

    void cleanAllDialogKeepsWhatIsInsideAnotherFolder()
    {
        // The cache is monitored by itself and as an item of the folder above it.
        const QString above = m_dir->filePath(QStringLiteral("above"));
        writeFile(above + QStringLiteral("/cache/blob"), 700);
        writeFile(above + QStringLiteral("/file"), 30);
        m_window->addFolderPath(above, Folder::Kind::Whole);
        m_window->addFolderPath(above + QStringLiteral("/cache"), Folder::Kind::Whole);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 1430);
        QTRY_VERIFY(!m_monitor->isBusy());

        CleanAllDialog dialog(m_store.get(), m_monitor.get(), {m_store->groups().first().id},
                              CleanMethod::Delete);
        QVERIFY(dialog.chosen().isEmpty());
        // Checking the folder that holds the blob also checks the blob, but not the other way round.
        dialog.tree()->topLevelItem(1)->child(0)->setCheckState(0, Qt::Checked);
        QTRY_VERIFY(dialog.cleanButton()->isEnabled());
        QCOMPARE(dialog.tree()->topLevelItem(0)->checkState(0), Qt::Unchecked);
        dialog.selectNoneButton()->click();
        QTRY_VERIFY(!dialog.cleanButton()->isEnabled());
        dialog.tree()->topLevelItem(0)->setCheckState(0, Qt::Checked);
        QTRY_COMPARE(dialog.tree()->topLevelItem(1)->checkState(0), Qt::Checked);
        QCOMPARE(dialog.chosen().size(), 2);
        // Leaving out the blob also leaves out the folder that holds it.
        dialog.tree()->topLevelItem(1)->child(0)->setCheckState(0, Qt::Unchecked);
        QCOMPARE(dialog.chosen().size(), 1);
        QCOMPARE(dialog.chosen().first().paths, QStringList{above + QStringLiteral("/file")});
    }

    void groupsSplitTheList()
    {
        const QUuid first = m_store->groups().first().id;
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching, {QStringLiteral("rust")});
        const QUuid second = m_store->addGroup(QStringLiteral("Caches"));
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole, {}, {}, second);
        QCOMPARE(m_store->foldersIn({second}).size(), 1);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);

        // Adding a folder selects its group, which shows only that group's folders.
        QCOMPARE(m_groups->selectedIds(), QList<QUuid>{second});
        QCOMPARE(m_list->model()->rowCount(), 1);

        // The usage panel adds the selected group's usage beside every folder's.
        auto *usage = m_window->findChild<QWidget *>(QStringLiteral("usagePanel"));
        QVERIFY(usage);
        QTRY_VERIFY(usage->toolTip().contains(QStringLiteral("Selected groups")));
        const int partialWidth = usage->sizeHint().width();

        // Both groups selected: both folders, in the groups' order.
        m_groups->selectAll();
        QCOMPARE(m_groups->selectedIds(), (QList<QUuid>{first, second}));
        QCOMPARE(m_list->model()->rowCount(), 2);
        // The selection is everything, so the panel shows only the total.
        QVERIFY(!usage->toolTip().contains(QStringLiteral("Selected groups")));
        QVERIFY(usage->sizeHint().width() < partialWidth);

        // Cleaning the selected groups leaves the other groups alone.
        m_groups->selectId(second);
        cleanSelectedGroups([](CleanAllDialog *dialog) {
            dialog->selectAllButton()->click();
            QCOMPARE(dialog->chosen().size(), 1);
            QTRY_VERIFY(dialog->cleanButton()->isEnabled());
            dialog->cleanButton()->click();
        });
        QTRY_VERIFY(!QFileInfo::exists(m_dir->filePath(QStringLiteral("cache/blob"))));
        QTRY_VERIFY(!m_monitor->isBusy());
        QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("projects/app/target"))));

        // A folder moved to another group follows it.
        const QUuid projects = m_store->foldersIn({first}).first().id;
        m_store->moveToGroup(projects, second);
        QCOMPARE(m_list->model()->rowCount(), 2);

        // Deleting a group stops monitoring its folders and selects a neighbour.
        m_store->removeGroup(second);
        QVERIFY(m_store->folders().isEmpty());
        QCOMPARE(m_groups->selectedIds(), QList<QUuid>{first});
        QCOMPARE(m_list->model()->rowCount(), 0);

        // With no group left there is nowhere to add folders.
        m_store->removeGroup(first);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QVERIFY(m_store->folders().isEmpty());
    }

    void groupsSort()
    {
        const QUuid first = m_store->groups().first().id;  // "Default"
        const QUuid ten = m_store->addGroup(QStringLiteral("group 10"));
        const QUuid nine = m_store->addGroup(QStringLiteral("Group 9"));
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole, {}, {}, nine);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 700);
        m_groups->selectId(ten);

        const auto rows = [this] {
            QList<QUuid> ids;
            for (int row = 0; row < m_groups->model()->rowCount(); ++row)
                ids.append(m_groups->model()->index(row, 0).data(GroupModel::IdRole).toUuid());
            return ids;
        };
        QAction *moveUp = findAction(QStringLiteral("Move &up"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Up));
        QVERIFY(moveUp);
        QCOMPARE(rows(), (QList<QUuid>{first, ten, nine}));
        QVERIFY(moveUp->isEnabled());

        // By name, ignoring case, with numbers in numeric order. The selection stays.
        m_window->setGroupSort(SortOrder::Name);
        QCOMPARE(rows(), (QList<QUuid>{first, nine, ten}));
        QCOMPARE(m_groups->selectedIds(), QList<QUuid>{ten});
        QVERIFY(!moveUp->isEnabled());

        // A rename moves the group.
        m_store->renameGroup(first, QStringLiteral("Zeta"));
        QCOMPARE(rows(), (QList<QUuid>{nine, ten, first}));
        QCOMPARE(m_groups->selectedIds(), QList<QUuid>{ten});

        // By space to clean, the most first; ties keep the manual order.
        m_window->setGroupSort(SortOrder::Cleanable);
        QCOMPARE(rows(), (QList<QUuid>{nine, first, ten}));

        // Groups can be dragged only in manual order; otherwise a drag selects.
        const auto draggable = [this] {
            return m_groups->model()->flags(m_groups->model()->index(0, 0)).testFlag(Qt::ItemIsDragEnabled);
        };
        QVERIFY(!draggable());

        m_window->setGroupSort(SortOrder::Manual);
        QCOMPARE(rows(), (QList<QUuid>{first, ten, nine}));
        QVERIFY(moveUp->isEnabled());
        QVERIFY(draggable());

        // Several selected groups cannot be moved.
        m_groups->selectionModel()->select(m_groups->model()->index(0, 0), QItemSelectionModel::Select);
        QCOMPARE(m_groups->selectedIds().size(), 2);
        QVERIFY(!moveUp->isEnabled());
    }

    void foldersSort()
    {
        writeFile(m_dir->filePath(QStringLiteral("other/blob")), 9000);
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole, {},
                                QStringLiteral("item 10"));
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")}, QStringLiteral("Item 9"));
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("other")), Folder::Kind::Whole, {},
                                QStringLiteral("Item 11"));
        QTRY_COMPARE(m_monitor->cleanableBytes(), 13700);
        QTRY_VERIFY(!m_monitor->isBusy());

        const auto names = [this] {
            QStringList list;
            for (int row = 0; row < m_list->model()->rowCount(); ++row)
                list.append(m_list->model()->index(row, 0).data().toString());
            return list;
        };
        QCOMPARE(names(), (QStringList{"item 10", "Item 9", "Item 11"}));
        const QUuid selected = m_store->folders().at(1).id;
        m_list->selectId(selected);

        m_window->setFolderSort(SortOrder::Name);
        QCOMPARE(names(), (QStringList{"Item 9", "item 10", "Item 11"}));
        QCOMPARE(m_list->currentId(), selected);
        QAction *moveUp = findAction(QStringLiteral("Move &up"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Up));
        QVERIFY(moveUp);
        QVERIFY(!moveUp->isEnabled());

        m_window->setFolderSort(SortOrder::Cleanable);
        QCOMPARE(names(), (QStringList{"Item 11", "Item 9", "item 10"}));
        QCOMPARE(m_list->currentId(), selected);

        // A clean changes the space to clean, and the folder moves.
        m_monitor->clean(m_store->folders().at(2).id, CleanMethod::Delete);
        QTRY_COMPARE(names(), (QStringList{"Item 9", "item 10", "Item 11"}));
        QTRY_VERIFY(!m_monitor->isBusy());
        QCOMPARE(m_list->currentId(), selected);

        // The choice is remembered by the next window.
        m_window.reset();
        m_window = std::make_unique<MainWindow>(m_store.get(), m_monitor.get());
        m_list = m_window->findChild<FolderListView *>();
        m_groups = m_window->findChild<GroupListView *>();
        QCOMPARE(names(), (QStringList{"Item 9", "item 10", "Item 11"}));
        m_window->setFolderSort(SortOrder::Manual);
        QCOMPARE(names(), (QStringList{"item 10", "Item 9", "Item 11"}));
        QVERIFY(moveUp = findAction(QStringLiteral("Move &up"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Up)));
        m_list->selectId(selected);
        QVERIFY(moveUp->isEnabled());
    }

    void manualMoves()
    {
        const QUuid first = m_store->groups().first().id;
        const QUuid second = m_store->addGroup(QStringLiteral("Second"));
        m_groups->selectId(second);
        QAction *groupUp = findAction(QStringLiteral("Move &up"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Up));
        QVERIFY(groupUp);
        QVERIFY(groupUp->isEnabled());
        groupUp->trigger();
        QCOMPARE(m_store->groups().first().id, second);
        QCOMPARE(m_groups->model()->index(0, 0).data(GroupModel::IdRole).toUuid(), second);
        QCOMPARE(m_groups->selectedIds(), QList<QUuid>{second});
        QVERIFY(groupUp->isEnabled());

        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole, {}, QStringLiteral("A"));
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")}, QStringLiteral("B"));
        const auto names = [this] {
            QStringList list;
            for (int row = 0; row < m_list->model()->rowCount(); ++row)
                list.append(m_list->model()->index(row, 0).data().toString());
            return list;
        };
        QCOMPARE(names(), (QStringList{"A", "B"}));
        const QUuid b = m_store->folders().at(1).id;
        m_list->selectId(b);
        QAction *folderUp = findAction(QStringLiteral("Move &up"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Up));
        QVERIFY(folderUp);
        QVERIFY(folderUp->isEnabled());
        folderUp->trigger();
        QCOMPARE(names(), (QStringList{"B", "A"}));
        QCOMPARE(m_list->currentId(), b);
        QVERIFY(folderUp->isEnabled());

        // The shortcuts work while the lists have the focus.
        m_list->setFocus();
        QTest::keyClick(m_list, Qt::Key_Down, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(names(), (QStringList{"A", "B"}));
        m_groups->setFocus();
        QTest::keyClick(m_groups, Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(m_store->groups().last().id, second);

        // A drop within a list moves the row there and keeps it current.
        emit m_list->folderMoveRequested(b, m_store->folders().at(0).id, false);
        QCOMPARE(names(), (QStringList{"B", "A"}));
        QCOMPARE(m_list->currentId(), b);
        emit m_groups->groupMoveRequested(second, first, false);
        QCOMPARE(m_store->groups().first().id, second);
        QCOMPARE(m_groups->selectedIds(), QList<QUuid>{second});

        // The manual order comes back after another sort order.
        m_window->setFolderSort(SortOrder::Name);
        QCOMPARE(names(), (QStringList{"A", "B"}));
        m_window->setFolderSort(SortOrder::Manual);
        QCOMPARE(names(), (QStringList{"B", "A"}));
    }

    void sortButtons()
    {
        auto *toolbar = m_window->findChild<QToolBar *>();
        QVERIFY(toolbar);
        QAction *groups = nullptr;
        QAction *folders = nullptr;
        for (QAction *a : toolbar->actions()) {
            if (a->text() == QStringLiteral("Sort groups"))
                groups = a;
            else if (a->text() == QStringLiteral("Sort folders"))
                folders = a;
        }
        QVERIFY(groups && groups->menu());
        QVERIFY(folders && folders->menu());
        QCOMPARE(groups->iconText(), QStringLiteral("Sort groups: Manual order"));

        // Choosing from the button's menu sorts the list and changes the tooltip.
        for (QAction *a : folders->menu()->actions()) {
            if (a->data().toString() == QStringLiteral("name"))
                a->trigger();
        }
        QCOMPARE(m_list->folderModel()->sortOrder(), SortOrder::Name);
        QCOMPARE(folders->iconText(), QStringLiteral("Sort folders: Name"));
    }

    void filterHidesOtherFolders()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching, {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        auto *filter = m_window->findChild<QLineEdit *>();
        QVERIFY(filter);
        // The names, not the temporary path, which could contain anything.
        filter->setText(QStringLiteral("projects"));
        QCOMPARE(m_list->model()->rowCount(), 1);
        filter->clear();
        QCOMPARE(m_list->model()->rowCount(), 2);
    }

    void detectDialogSuggestsTypes()
    {
        writeFile(m_dir->filePath(QStringLiteral("projects/web/package.json")), 5);
        writeFile(m_dir->filePath(QStringLiteral("projects/web/node_modules/x.js")), 300);
        DetectDialog dialog(m_store.get(), m_dir->filePath(QStringLiteral("projects")));
        dialog.show();
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        // Rust, JavaScript, and "All programming languages", which starts unchecked.
        QTRY_COMPARE(tree->topLevelItemCount(), 3);
        QCOMPARE(dialog.typeIds(), (QStringList{QStringLiteral("rust"), QStringLiteral("node")}));
        const QList<QTreeWidgetItem *> rust = tree->findItems(QStringLiteral("Rust"), Qt::MatchExactly);
        QCOMPARE(rust.size(), 1);
        rust.first()->setCheckState(0, Qt::Unchecked);
        QCOMPARE(dialog.typeIds(), QStringList{QStringLiteral("node")});
        QCOMPARE(dialog.path(), QDir::cleanPath(m_dir->filePath(QStringLiteral("projects"))));
        QVERIFY(dialog.excludes().isEmpty());
    }

    void detectDialogSearchesWithoutExcludedFolders()
    {
        writeFile(m_dir->filePath(QStringLiteral("projects/web/package.json")), 5);
        writeFile(m_dir->filePath(QStringLiteral("projects/web/node_modules/x.js")), 300);
        const QString projects = QDir::cleanPath(m_dir->filePath(QStringLiteral("projects")));
        // A folder in the list brings its excluded folders to the search.
        m_window->addFolderPath(projects, Folder::Kind::Matching, {QStringLiteral("rust")}, {}, {},
                                {QStringLiteral("app")});
        DetectDialog dialog(m_store.get(), projects);
        QCOMPARE(dialog.excludes(), QStringList{QStringLiteral("app")});
        dialog.show();
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        // JavaScript, and "All programming languages", which starts unchecked.
        QTRY_COMPARE(tree->topLevelItemCount(), 2);
        QCOMPARE(dialog.typeIds(), QStringList{QStringLiteral("node")});
    }

    void folderDialogChangesWholeAndWatchOnly()
    {
        Folder f;
        f.path = QDir::cleanPath(m_dir->filePath(QStringLiteral("projects")));
        f.kind = Folder::Kind::Matching;
        f.typeIds = {QStringLiteral("rust")};
        f.excludes = {QStringLiteral("app")};
        {
            FolderDialog dialog(m_store.get(), f);
            // A Matching folder offers no other kind.
            QVERIFY(!dialog.findChild<QComboBox *>());
            auto *types = dialog.findChild<QListWidget *>();
            QVERIFY(types);
            QCOMPARE(types->count(), BuiltInTypes::all().size());
            const Folder edited = dialog.folder();
            QCOMPARE(edited.kind, Folder::Kind::Matching);
            QCOMPARE(edited.typeIds, QStringList{QStringLiteral("rust")});
            QCOMPARE(edited.excludes, QStringList{QStringLiteral("app")});
        }

        // A whole folder has no types to pick, and keeps its excluded folders too.
        f.kind = Folder::Kind::Whole;
        f.typeIds.clear();
        FolderDialog dialog(m_store.get(), f);
        QVERIFY(!dialog.findChild<QListWidget *>());
        const Folder whole = dialog.folder();
        QCOMPARE(whole.kind, Folder::Kind::Whole);
        QVERIFY(whole.typeIds.isEmpty());
        QCOMPARE(whole.excludes, QStringList{QStringLiteral("app")});
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Ok)->isEnabled());

        // It can become a Watch folder, and back. The excluded folders are only hidden.
        auto *kind = dialog.findChild<QComboBox *>();
        QVERIFY(kind);
        QCOMPARE(kind->count(), 2);
        dialog.show();
        const auto label = [&dialog](const QString &text) {
            for (QLabel *l : dialog.findChildren<QLabel *>()) {
                if (l->text() == text)
                    return l;
            }
            return static_cast<QLabel *>(nullptr);
        };
        QVERIFY(label(QStringLiteral("&Excluded:"))->isVisible());
        QVERIFY(label(QStringLiteral("&Warn above, to clean:")));
        kind->setCurrentIndex(kind->findText(Folder::kindName(Folder::Kind::Watch)));
        QCOMPARE(dialog.folder().kind, Folder::Kind::Watch);
        QCOMPARE(dialog.folder().excludes, QStringList{QStringLiteral("app")});
        QVERIFY(!label(QStringLiteral("&Excluded:"))->isVisible());
        QVERIFY(label(QStringLiteral("&Warn above, size:")));
        QVERIFY(label(Folder::kindDescription(Folder::Kind::Watch)));
        kind->setCurrentIndex(kind->findText(Folder::kindName(Folder::Kind::Whole)));
        QCOMPARE(dialog.folder().kind, Folder::Kind::Whole);
        QVERIFY(label(QStringLiteral("&Excluded:"))->isVisible());
    }

    void theToolbarShowsTheSizeOfWatchFolders()
    {
        auto *usage = m_window->findChild<UsagePanel *>();
        QVERIFY(usage);
        const QString watchOnly = QStringLiteral("Watch only");
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4000);
        QVERIFY(!m_monitor->watchedBytes());
        QVERIFY(!usage->captions().contains(watchOnly));

        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Watch);
        const QUuid id = m_store->folders().last().id;
        QTRY_VERIFY(!m_monitor->isBusy() && m_monitor->result(id).valid);
        const qint64 size = m_monitor->result(id).totalBytes;
        QVERIFY(size > 0);
        QCOMPARE(m_monitor->watchedBytes().value_or(0), size);
        // It is not space to clean, so it is in no other column.
        QCOMPARE(m_monitor->cleanableBytes(), 4000);
        QTRY_COMPARE(usage->captions().last(), watchOnly);
        QCOMPARE(usage->sizeColor(watchOnly), usage->palette().color(QPalette::WindowText));
        QVERIFY(usage->toolTip().contains(
            QStringLiteral("Watch-only folders: %1 used").arg(Format::bytes(size))));
    }

    void aNarrowToolbarLeavesOutTheLastSizes()
    {
        UsagePanel panel;
        panel.setUsage(5000, 3000, true, 4000, Severity::None, 9000);
        const QStringList all = panel.captions();
        QCOMPARE(all, (QStringList{QStringLiteral("All folders"), QStringLiteral("In warnings"),
                                   QStringLiteral("Selected"), QStringLiteral("Watch only")}));
        panel.resize(panel.sizeHint());
        QCOMPARE(panel.shownCaptions(), all);
        panel.resize(panel.sizeHint().width() - 1, panel.height());
        QCOMPARE(panel.shownCaptions(), all.first(3));
        panel.resize(panel.minimumSizeHint());
        QCOMPARE(panel.shownCaptions(), all.first(1));
        // The tooltip still has every size.
        QVERIFY(panel.toolTip().contains(QStringLiteral("Watch-only folders")));
    }

    void watchFoldersOfferNoCleaning()
    {
        const QString cache = QDir::cleanPath(m_dir->filePath(QStringLiteral("cache")));
        m_window->addFolderPath(cache, Folder::Kind::Watch);
        QTRY_VERIFY(!m_monitor->isBusy());
        auto *list = m_window->findChild<FolderListView *>();
        QVERIFY(list);
        const QModelIndex row = list->model()->index(0, 0);
        QCOMPARE(row.data(FolderModel::TypesRole).toString(), Folder::kindName(Folder::Kind::Watch));
        QVERIFY(row.data(FolderModel::WatchedBytesRole).toLongLong() > 0);
        QVERIFY(!row.data(FolderModel::CanCleanRole).toBool());
        for (QAction *action : m_window->findChildren<QAction *>()) {
            if (action->text().startsWith(QStringLiteral("&Clean"))
                || action->text().startsWith(QStringLiteral("&Show what cleaning")))
                QVERIFY2(!action->isEnabled(), qPrintable(action->text()));
        }

        // The dialog has no types and hides the excluded folders.
        FolderDialog dialog(m_store.get(), m_store->folders().first());
        dialog.show();
        QVERIFY(!dialog.findChild<QListWidget *>());
        for (QLabel *label : dialog.findChildren<QLabel *>()) {
            if (label->text() == QStringLiteral("&Excluded:"))
                QVERIFY(!label->isVisible());
        }
        QCOMPARE(dialog.folder().kind, Folder::Kind::Watch);
    }

    void detectDialogLeavesWholeFoldersAlone()
    {
        writeFile(m_dir->filePath(QStringLiteral("projects/web/package.json")), 5);
        const QString projects = QDir::cleanPath(m_dir->filePath(QStringLiteral("projects")));
        m_window->addFolderPath(projects, Folder::Kind::Whole);
        DetectDialog dialog(m_store.get(), projects);
        dialog.show();
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        QTRY_VERIFY(tree->topLevelItemCount() > 0);
        QVERIFY(!dialog.typeIds().isEmpty());
        // Types were found, but the whole folder cannot take them.
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
    }

    void systemFoldersDialogSkipsListedFolders()
    {
        const QString cache = QDir::cleanPath(m_dir->filePath(QStringLiteral("cache")));
        const QString trash = QDir::cleanPath(m_dir->filePath(QStringLiteral("trash")));
        QVERIFY(QDir().mkpath(trash));
        m_window->addFolderPath(cache, Folder::Kind::Whole);
        const QList<SystemFolder> folders{{QStringLiteral("Cache"), cache, QStringLiteral("c")},
                                          {QStringLiteral("Trash"), trash, QStringLiteral("t")}};
        SystemFoldersDialog dialog(m_store.get(), folders);
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        QCOMPARE(tree->topLevelItemCount(), 2);
        // The folder already in the list cannot be picked.
        QVERIFY(!(tree->topLevelItem(0)->flags() & Qt::ItemIsEnabled));
        QCOMPARE(dialog.chosen().size(), 1);
        QCOMPARE(dialog.chosen().first().path, trash);
        tree->topLevelItem(1)->setCheckState(0, Qt::Unchecked);
        QVERIFY(dialog.chosen().isEmpty());
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
    }

    void systemFoldersDialogExplainsABlockedTrash()
    {
        const QString trash = QDir::cleanPath(m_dir->filePath(QStringLiteral("trash")));
        const QString cache = QDir::cleanPath(m_dir->filePath(QStringLiteral("cache2")));
        const QList<SystemFolder> folders{
            {QStringLiteral("Trash"), trash, QStringLiteral("t"), QStringLiteral("why blocked")},
            {QStringLiteral("Cache"), cache, QStringLiteral("c")}};
        SystemFoldersDialog dialog(m_store.get(), folders);
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        // Not picked at first, but it can be.
        QCOMPARE(dialog.chosen().size(), 1);
        QCOMPARE(dialog.chosen().first().path, cache);
        QTreeWidgetItem *item = tree->topLevelItem(0);
        QVERIFY(item->text(0).contains(QStringLiteral("blocked")));
        const auto shows = [&dialog](const QString &text) {
            for (const QLabel *l : dialog.findChildren<QLabel *>()) {
                if (l->text().contains(text))
                    return true;
            }
            return false;
        };
        QVERIFY(shows(QStringLiteral("why blocked")));
        tree->setCurrentItem(tree->topLevelItem(1));
        QVERIFY(!shows(QStringLiteral("why blocked")));
        item->setCheckState(0, Qt::Checked);
        QCOMPARE(dialog.chosen().size(), 2);
    }

    void lowDisksShowInTheStatusBar()
    {
        auto *low = m_window->findChild<QLabel *>(QStringLiteral("lowSpace"));
        QVERIFY(low);
        Volume big{QStringLiteral("/big"), QStringLiteral("Big"), 500LL * 1000 * 1000 * 1000,
                   1000LL * 1000 * 1000 * 1000};
        Volume small{QStringLiteral("/small"), QStringLiteral("Small"), 1000 * 1000,
                     100LL * 1000 * 1000 * 1000};
        m_monitor->setVolumesForDisplay({big});
        QVERIFY(low->isHidden());

        m_monitor->setVolumesForDisplay({big, small});
        QVERIFY(!low->isHidden());
        QVERIFY(low->text().contains(QStringLiteral("Small")));
        QVERIFY(!low->text().contains(QStringLiteral("Big")));

        // The dialog lists every disk and follows the monitor.
        FreeSpaceDialog dialog(m_store.get(), m_monitor.get());
        auto *tree = dialog.findChild<QTreeWidget *>();
        QVERIFY(tree);
        QCOMPARE(tree->topLevelItemCount(), 2);
        QVERIFY(tree->topLevelItem(1)->text(0).contains(QStringLiteral("Small")));
        QVERIFY(tree->topLevelItem(0)->foreground(0) != tree->topLevelItem(1)->foreground(0));
        QCOMPARE(m_monitor->warnings().freeLevel, Severity::High);

        // Unchecking a disk takes it out of the warning.
        QTreeWidgetItem *smallItem = tree->topLevelItem(1);
        QCOMPARE(smallItem->checkState(0), Qt::Checked);
        smallItem->setCheckState(0, Qt::Unchecked);
        QTRY_VERIFY(m_store->settings().freeAlertOffDisks.contains(QStringLiteral("/small")));
        QCOMPARE(m_monitor->warnings().freeLevel, Severity::None);
        QTRY_VERIFY(low->isHidden());
        QCOMPARE(tree->topLevelItem(1)->checkState(0), Qt::Unchecked);
        tree->topLevelItem(1)->setCheckState(0, Qt::Checked);
        QTRY_VERIFY(m_store->settings().freeAlertOffDisks.isEmpty());
        QTRY_VERIFY(!low->isHidden());

        m_monitor->setVolumesForDisplay({big});
        QCOMPARE(tree->topLevelItemCount(), 1);
        QVERIFY(low->isHidden());
    }

    void settingsRefuseLevelsOutOfOrder()
    {
        SettingsDialog dialog(m_store->settings(), false);
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        QVERIFY(buttons->button(QDialogButtonBox::Ok)->isEnabled());
        // Medium above 5 GB comes before Low above 10 GB: refused.
        dialog.cleanAlertEditor()->limitBox(1)->setBytes(5'000'000'000LL);
        QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
        dialog.cleanAlertEditor()->limitBox(1)->setBytes(0);
        QVERIFY(buttons->button(QDialogButtonBox::Ok)->isEnabled());
        QCOMPARE(dialog.settings().cleanAlert.limits[1], 0);
        // Free space levels shrink: Medium below 30 GB, more than Low's 25 GB, is refused.
        dialog.freeAlertEditor()->limitBox(1)->setBytes(30'000'000'000LL);
        QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
    }

    void cleanLevelFollowsTotalAndFolderLimits()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4000);

        Settings s = m_store->settings();
        s.cleanAlert = Alert{{1000, 3000, 5000}, Severity::Medium};
        m_store->setSettings(s);
        QCOMPARE(m_monitor->warnings().cleanLevel, Severity::Medium);

        // With the levels off, a folder over its own limit still counts as Low.
        s.cleanAlert = Alert{{0, 0, 0}, Severity::Medium};
        m_store->setSettings(s);
        QCOMPARE(m_monitor->warnings().cleanLevel, Severity::None);
        Folder f = m_store->folders().first();
        f.warnBytes = 100;
        m_store->updateFolder(f);
        QTRY_VERIFY(m_monitor->result(f.id).valid);
        QCOMPARE(m_monitor->warnings().cleanLevel, Severity::Low);
    }

    void foldersOutOfTheWarningsDoNotCount()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);
        auto *usage = m_window->findChild<UsagePanel *>();
        QVERIFY(usage);
        QCOMPARE(m_monitor->warningCleanableBytes(), 4700);
        QVERIFY(!usage->captions().contains(QStringLiteral("In warnings")));

        Settings s = m_store->settings();
        s.cleanAlert = Alert{{1000, 0, 0}, Severity::Low};
        m_store->setSettings(s);
        QCOMPARE(m_monitor->warnings().cleanLevel, Severity::Low);

        // Taking the projects out leaves 700 bytes in the warnings, below Low, and its own
        // limit no longer warns either.
        Folder f = m_store->folders().first();
        f.inWarnings = false;
        f.warnBytes = 100;
        m_store->updateFolder(f);
        QTRY_VERIFY(m_monitor->result(f.id).valid);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);
        QCOMPARE(m_monitor->warningCleanableBytes(), 700);
        QCOMPARE(m_monitor->warnings().cleanLevel, Severity::None);
        QVERIFY(m_monitor->warnings().largeFolders.isEmpty());
        QVERIFY(m_window->warningReasons().isEmpty());

        // The toolbar shows the third value, and the folder list tags the row.
        QTRY_VERIFY(usage->captions().contains(QStringLiteral("In warnings")));
        // Without a warning it has the text colour; with one, the level's colour.
        const QColor text = usage->palette().color(QPalette::WindowText);
        QCOMPARE(usage->sizeColor(QStringLiteral("In warnings")), text);
        QVERIFY(usage->sizeColor(QStringLiteral("All folders")) != text);
        s.cleanAlert = Alert{{500, 0, 0}, Severity::Low};
        m_store->setSettings(s);
        QTRY_COMPARE(usage->sizeColor(QStringLiteral("In warnings")),
                     Icons::severityTextColor(Severity::Low));
        auto *folders = qobject_cast<FolderModel *>(m_list->model());
        QVERIFY(folders);
        const QModelIndex row = folders->index(folders->rowOf(f.id), 0);
        QVERIFY(row.data(FolderModel::OutOfWarningsRole).toBool());
        QVERIFY(!row.data(FolderModel::AppRole).toBool());
        QVERIFY(!row.data(FolderModel::WarningRole).toBool());
    }

    void theListTakesFoldersOutOfTheWarnings()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4700);
        m_window->resize(1000, 500);
        m_window->show();
        const QUuid id = m_store->folders().at(0).id;
        const QUuid other = m_store->folders().at(1).id;
        const auto row = [&] {
            return m_list->folderModel()->index(m_list->folderModel()->rowOf(id), 0);
        };
        const auto tag = [&] {
            return FolderDelegate::warningsTagRect(m_list->visualRect(row()), m_list->font(), row());
        };
        const auto counts = [&](const QUuid &folder) { return m_store->folder(folder)->inWarnings; };
        QTRY_VERIFY(!tag().isEmpty());

        // A click takes the folder out and another one puts it back. Nothing is scanned or cleaned.
        QTest::mouseClick(m_list->viewport(), Qt::LeftButton, {}, tag().center());
        QVERIFY(!counts(id));
        QVERIFY(counts(other));
        QCOMPARE(m_monitor->state(id), Monitor::State::Idle);
        QCOMPARE(m_monitor->warningCleanableBytes(), 700);
        QCOMPARE(m_monitor->cleanableBytes(), 4700);
        QCOMPARE(m_list->currentId(), id);
        QTest::mouseClick(m_list->viewport(), Qt::LeftButton, {}, tag().center());
        QVERIFY(counts(id));

        // A click that starts or ends elsewhere, or with another button, changes nothing.
        const QPoint name(tag().left() - 10, tag().center().y());
        QTest::mouseClick(m_list->viewport(), Qt::LeftButton, {}, name);
        QTest::mousePress(m_list->viewport(), Qt::LeftButton, {}, name);
        QTest::mouseRelease(m_list->viewport(), Qt::LeftButton, {}, tag().center());
        QTest::mouseClick(m_list->viewport(), Qt::MiddleButton, {}, tag().center());
        QVERIFY(counts(id));

        // A double click on the tag is two clicks, and does not open the row.
        QSignalSpy details(m_list, &FolderListView::detailsRequested);
        QTest::mouseDClick(m_list->viewport(), Qt::LeftButton, {}, tag().center());
        QVERIFY(counts(id));
        QCOMPARE(details.count(), 0);

        // The menu's command follows the current folder.
        QAction *action = nullptr;
        for (QAction *a : m_window->findChildren<QAction *>()) {
            if (a->text() == QStringLiteral("Include in &warnings"))
                action = a;
        }
        QVERIFY(action);
        QVERIFY(action->isEnabled());
        QVERIFY(action->isChecked());
        action->trigger();
        QVERIFY(!counts(id));
        QVERIFY(!action->isChecked());
        m_list->selectId(other);
        QVERIFY(action->isChecked());
        QVERIFY(counts(other));
        QVERIFY(!counts(id));
    }

    // The rows of subfolders have no such setting, and a narrow row has no place for the tag.
    void theWarningsTagNeedsTheSettingAndPlace()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        const QModelIndex row = m_list->folderModel()->index(0, 0);
        QVERIFY(!FolderDelegate::warningsTagRect(QRect(0, 0, 900, 40), m_list->font(), row).isEmpty());
        QVERIFY(FolderDelegate::warningsTagRect(QRect(0, 0, 200, 40), m_list->font(), row).isEmpty());
        QStandardItemModel plain;
        plain.appendRow(new QStandardItem(QStringLiteral("src")));
        QVERIFY(FolderDelegate::warningsTagRect(QRect(0, 0, 900, 40), m_list->font(),
                                                plain.index(0, 0))
                    .isEmpty());
    }

    void warningReasonsSayWhyTheTrayWarns()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        QTRY_COMPARE(m_monitor->cleanableBytes(), 4000);
        Settings s = m_store->settings();
        s.cleanAlert = Alert{{0, 0, 0}, Severity::Medium};
        s.freeAlert = Alert{{0, 0, 0}, Severity::Medium};
        m_store->setSettings(s);
        m_monitor->setVolumesForDisplay({Volume{QStringLiteral("R:/"), QStringLiteral("Disk R"),
                                                2'000'000'000LL, 100'000'000'000LL}});
        QVERIFY(m_window->warningReasons().isEmpty());

        s.cleanAlert = Alert{{1000, 3000, 5000}, Severity::Medium};
        s.freeAlert = Alert{{5'000'000'000LL, 0, 0}, Severity::Medium};
        m_store->setSettings(s);
        Folder f = m_store->folders().first();
        f.warnBytes = 100;
        m_store->updateFolder(f);
        QTRY_VERIFY(m_monitor->result(f.id).valid);
        QCOMPARE(m_window->warningReasons(),
                 (QStringList{
                     QStringLiteral("Free space on Disk R is %1, below %2 (Low).")
                         .arg(Format::bytes(2'000'000'000LL), Format::bytes(5'000'000'000LL)),
                     QStringLiteral("The folders have %1 to clean, more than %2 (Medium).")
                         .arg(Format::bytes(4000), Format::bytes(3000)),
                     QStringLiteral("%1 has %2 to clean, more than %3.")
                         .arg(f.name, Format::bytes(4000), Format::bytes(100)),
                 }));

        // A disk left out of the free space warning gives no reason.
        s.freeAlertOffDisks = {QStringLiteral("R:/")};
        m_store->setSettings(s);
        QCOMPARE(m_window->warningReasons().size(), 2);
    }

    // Every form lets its fields grow: macOS keeps them at their size hint otherwise, and a
    // wrapped hint beside a check box then takes its narrowest width.
    void formsLetFieldsGrow()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        // The macOS style's default, which the offscreen platform's style does not have.
        class SizeHintFormStyle : public QProxyStyle
        {
        public:
            int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                          QStyleHintReturn *returnData) const override
            {
                if (hint == SH_FormLayoutFieldGrowthPolicy)
                    return QFormLayout::FieldsStayAtSizeHint;
                return QProxyStyle::styleHint(hint, option, widget, returnData);
            }
        };
        SizeHintFormStyle style;
        SettingsDialog settings(m_store->settings(), true);
        FolderDialog folder(m_store.get(), m_store->folders().first());
        TypesDialog types({});
        for (QDialog *dialog : {static_cast<QDialog *>(&settings), static_cast<QDialog *>(&folder),
                                static_cast<QDialog *>(&types)}) {
            dialog->setStyle(&style);
            const QList<QFormLayout *> forms = dialog->findChildren<QFormLayout *>();
            QVERIFY2(!forms.isEmpty(), qPrintable(dialog->windowTitle()));
            for (const QFormLayout *form : forms)
                QVERIFY2(form->fieldGrowthPolicy() == QFormLayout::AllNonFixedFieldsGrow,
                         qPrintable(dialog->windowTitle()));
        }
    }

    // A dialog is as tall as its layout needs at its width. Qt sizes a dialog from sizeHint(),
    // which ignores wrapped text, and the macOS controls of Qt 6.10 then cut off the buttons.
    void dialogsFitTheirWrappedText()
    {
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("projects")), Folder::Kind::Matching,
                                {QStringLiteral("rust")});
        m_window->addFolderPath(m_dir->filePath(QStringLiteral("cache")), Folder::Kind::Whole);
        const QUuid matching = m_store->folders().at(0).id;
        const QList<std::function<QDialog *()>> dialogs{
            [&] { return new SettingsDialog(m_store->settings(), true); },
            [&] { return new FolderDialog(m_store.get(), m_store->folders().at(0)); },
            [&] { return new FolderDialog(m_store.get(), m_store->folders().at(1)); },
            [&] { return new TypesDialog({}); },
            [&] { return new DetectDialog(m_store.get()); },
            [&] { return new ExcludeDialog(m_dir->path(), {}); },
            [&] { return new SystemFoldersDialog(m_store.get(), {}); },
            [&] { return new FreeSpaceDialog(m_store.get(), m_monitor.get()); },
            [&] {
                return new CleanDetailsDialog(m_store.get(), m_monitor.get(), matching,
                                              CleanDetailsDialog::Tab::Items);
            },
        };
        for (const auto &make : dialogs) {
            const std::unique_ptr<QDialog> dialog(make());
            dialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(dialog.get()));
            QVERIFY2(dialog->height() >= dialog->layout()->totalHeightForWidth(dialog->width()),
                     dialog->metaObject()->className());
        }
    }

    // The window keeps one geometry per monitor setup, restored when a window is first shown.
    void geometryIsKeptPerMonitorSetup()
    {
        const QRect screen = m_window->screen()->availableGeometry();
        const QRect place(screen.topLeft() + QPoint(60, 80), QSize(480, 360));
        m_window->setGeometry(place);
        QTRY_COMPARE(m_window->geometry(), place);
        m_window->setHidesToTray(true);
        // Hiding saves it, as closing does.
        for (QAction *a : m_window->findChildren<QAction *>()) {
            if (a->text() == QStringLiteral("&Hide window"))
                a->trigger();
        }
        QVERIFY(!m_window->isVisible());

        QSettings settings;
        const QString setup = settings.value(QStringLiteral("window/lastSetup")).toString();
        QVERIFY(!setup.isEmpty());
        const QVariantMap entry =
            settings.value(QStringLiteral("window/placements/") + setup).toMap();
        QCOMPARE(entry.value(QStringLiteral("geometry")).toRect(), place);
        QCOMPARE(entry.value(QStringLiteral("maximized")).toBool(), false);

        // Not placed when created, which may be while hidden at sign-in, but when first shown.
        MainWindow other(m_store.get(), m_monitor.get());
        QVERIFY(other.geometry() != place);
        other.showAndFocus();
        QVERIFY(QTest::qWaitForWindowExposed(&other));
        QTRY_COMPARE(other.geometry(), place);
    }

    // A monitor that leaves while the window is hidden to the tray makes the system push the
    // window onto another one, and it does not move it back when the monitor returns. Shown
    // again, the window goes back where it was hidden, if a screen is there.
    void windowHiddenToTheTrayComesBackInPlace()
    {
        m_window->setHidesToTray(true);
        QAction *hide = nullptr;
        for (QAction *a : m_window->findChildren<QAction *>()) {
            if (a->text() == QStringLiteral("&Hide window"))
                hide = a;
        }
        QVERIFY(hide);
        const QRect screen = m_window->screen()->geometry();
        const QRect place(screen.topLeft() + QPoint(40, 30), QSize(500, 400));
        m_window->setGeometry(place);
        QTRY_COMPARE(m_window->geometry(), place);

        hide->trigger();
        QVERIFY(!m_window->isVisible());
        QVERIFY(!m_window->isMinimized());
        m_window->move(place.topLeft() + QPoint(150, 120));  // the system pushes it away
        m_window->showAndFocus();
        QVERIFY(m_window->isVisible());
        QTRY_COMPARE(m_window->geometry(), place);

        // Maximised, it comes back maximised, with its normal place kept.
        m_window->showMaximized();
        QTRY_VERIFY(m_window->isMaximized());
        hide->trigger();
        m_window->move(place.topLeft() + QPoint(150, 120));
        m_window->showAndFocus();
        QTRY_VERIFY(m_window->isMaximized());
        m_window->showNormal();
        QTRY_COMPARE(m_window->geometry(), place);

        // Without a screen at the place it was hidden at, it stays where the system put it.
        const QRect gone(screen.right() + 2000, screen.top() + 30, 500, 400);
        m_window->setGeometry(gone);
        QTRY_COMPARE(m_window->geometry(), gone);
        hide->trigger();
        m_window->setGeometry(place);
        m_window->showAndFocus();
        QTRY_COMPARE(m_window->geometry(), place);
    }

private:
    // Opens the dialog of Group > Clean the selected groups and hands it to `act`, which must close
    // it.
    void cleanSelectedGroups(const std::function<void(CleanAllDialog *)> &act)
    {
        QTimer::singleShot(0, this, [&act] {
            auto *dialog = qobject_cast<CleanAllDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            act(dialog);
            if (dialog->isVisible())
                dialog->reject();  // a check in `act` failed
        });
        // Not by its shortcut, which needs the window to be active again after a dialog.
        QAction *action = findAction(QStringLiteral("&Clean the selected groups…"),
                                     QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K));
        QVERIFY(action && action->isEnabled());
        action->trigger();
    }

    // The window's menu action with this text and shortcut.
    QAction *findAction(const QString &text, const QKeySequence &shortcut) const
    {
        for (QAction *a : m_window->findChildren<QAction *>()) {
            if (a->text() == text && a->shortcut() == shortcut)
                return a;
        }
        return nullptr;
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<Store> m_store;
    std::unique_ptr<Monitor> m_monitor;
    std::unique_ptr<MainWindow> m_window;
    FolderListView *m_list = nullptr;
    GroupListView *m_groups = nullptr;
};

QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
