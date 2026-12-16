#include "clean/Monitor.h"
#include "model/Store.h"
#include "model/TestMode.h"
#include "platform/SingleInstance.h"
#include "ui/AppInfo.h"
#include "ui/Icons.h"
#include "ui/Desktop.h"
#include "ui/LoginItem.h"
#include "ui/MainWindow.h"
#include "ui/UpdateNotifier.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMessageBox>

namespace {

// Loads the store. A file that cannot be parsed is renamed aside so it is never overwritten,
// and the app starts empty.
void loadStore(Store &store)
{
    QString error;
    if (store.load(&error))
        return;
    const QString backup = store.filePath() + QStringLiteral(".broken-")
                           + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QFile::rename(store.filePath(), backup);
    QMessageBox::warning(nullptr, AppInfo::displayName(),
                         QCoreApplication::translate("main",
                                                     "%1 could not be read (%2). It was renamed to "
                                                     "%3 and the app starts with an empty list.")
                             .arg(QDir::toNativeSeparators(store.filePath()), error,
                                  QDir::toNativeSeparators(backup)));
    store.load();
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("dev-asset-cleaner"));
    QApplication::setApplicationDisplayName(AppInfo::displayName());
    QApplication::setOrganizationName(QStringLiteral("dev-asset-cleaner"));
    QApplication::setApplicationVersion(QStringLiteral(DAC_VERSION));
    QApplication::setWindowIcon(Icons::appIcon());
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    const QCommandLineOption help = parser.addHelpOption();
    const QCommandLineOption hiddenOption(
        QStringLiteral("hidden"), QStringLiteral("Start in the tray without the window, as at sign-in."));
    const QCommandLineOption dataOption(
        QStringLiteral("data"),
        QStringLiteral("Test mode: keep the data and the settings in <folder>, and run beside the "
                       "installed app."),
        QStringLiteral("folder"));
    parser.addOption(hiddenOption);
    parser.addOption(dataOption);
    // parse(), not process(): an argument the app does not know is no reason to stop.
    parser.parse(app.arguments());
    if (parser.isSet(help))
        parser.showHelp();
    // Before the lock and before any QSettings: a test copy has its own of both.
    TestMode::setUp(parser.value(dataOption));
    if (TestMode::isOn())
        QApplication::setApplicationDisplayName(TestMode::appTitle(AppInfo::displayName()));

    SingleInstance instance;
    if (!instance.start())
        return 0;

    Store store(TestMode::isOn() ? TestMode::dataFile() : Store::defaultFilePath());
    loadStore(store);
    if (store.isNew())
        store.save();
    QObject::connect(&app, &QApplication::aboutToQuit, &store, &Store::flush);

    Monitor monitor(&store);
    // Stop scans and deletions before the store and the window go away.
    QObject::connect(&app, &QApplication::aboutToQuit, &monitor, &Monitor::cancelAll);

    MainWindow window(&store, &monitor);
    QObject::connect(&instance, &SingleInstance::showRequested, &window, &MainWindow::showAndFocus);

    // New releases: at most once a day while the setting is on, and from Help > Check for updates.
    // Made here, not in MainWindow, so the GUI tests never touch the network.
    UpdateNotifier updates(&store, &window);
    QObject::connect(&window, &MainWindow::checkForUpdatesRequested, &updates,
                     &UpdateNotifier::checkNow);
    updates.start();

    // Clicking the Dock icon while the window is hidden brings it back.
    Desktop::setUpApplication([&window] {
        if (!window.isVisible())
            window.showAndFocus();
    });

    // Starting at sign-in keeps the app in the tray until it is called. Windows passes
    // --hidden; macOS passes no arguments, so LoginItem reads it from the launch event.
    const bool hidden = parser.isSet(hiddenOption);
    LoginItem::whenLaunched([&window, hidden](bool atSignIn) {
        if (!hidden && !atSignIn)
            window.showAndFocus();
    });
    return app.exec();
}
