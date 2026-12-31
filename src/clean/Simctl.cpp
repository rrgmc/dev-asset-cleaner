#include "Simctl.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcessEnvironment>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Simctl", text);
}

} // namespace

namespace Simctl {

Result run(const QStringList &arguments)
{
    // Not through xcrun, which offers to install Apple's tools when they are missing, nor through
    // the simctl script inside Xcode, which can start Xcode's first launch setup.
    const QString tool = QStringLiteral("/Library/Developer/PrivateFrameworks/CoreSimulator.framework"
                                        "/Versions/A/Resources/bin/simctl");
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const Result selected = QFileInfo(tool).isExecutable()
                                ? Tool::run(QStringLiteral("/usr/bin/xcode-select"),
                                            {QStringLiteral("-p")}, environment)
                                : Result{};
    const QString developer = QString::fromUtf8(selected.output).trimmed();
    // Apple's command line tools alone have no simulators.
    if (!selected.ok || !QFileInfo::exists(developer + QStringLiteral("/usr/bin/simctl")))
        return {false, {}, tr("Xcode is not installed or not selected.")};
    environment.insert(QStringLiteral("DEVELOPER_DIR"), developer);
    return Tool::run(tool, arguments, environment);
}

} // namespace Simctl
