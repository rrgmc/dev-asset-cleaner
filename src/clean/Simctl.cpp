#include "Simctl.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>

namespace {

constexpr int TimeoutMs = 5 * 60 * 1000;  // deleting a large simulator takes a while

QString tr(const char *text)
{
    return QCoreApplication::translate("Simctl", text);
}

Simctl::Result runProgram(const QString &program, const QStringList &arguments,
                          const QProcessEnvironment &environment)
{
    Simctl::Result result;
    QProcess process;
    process.setProcessEnvironment(environment);
    process.start(program, arguments, QIODevice::ReadOnly);
    if (!process.waitForStarted() || !process.waitForFinished(TimeoutMs)) {
        result.error = process.errorString();
        process.kill();
        process.waitForFinished();
        return result;
    }
    result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    result.output = process.readAllStandardOutput();
    if (!result.ok)
        result.error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    return result;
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
                                ? runProgram(QStringLiteral("/usr/bin/xcode-select"),
                                             {QStringLiteral("-p")}, environment)
                                : Result{};
    const QString developer = QString::fromUtf8(selected.output).trimmed();
    // Apple's command line tools alone have no simulators.
    if (!selected.ok || !QFileInfo::exists(developer + QStringLiteral("/usr/bin/simctl")))
        return {false, {}, tr("Xcode is not installed or not selected.")};
    environment.insert(QStringLiteral("DEVELOPER_DIR"), developer);
    return runProgram(tool, arguments, environment);
}

} // namespace Simctl
