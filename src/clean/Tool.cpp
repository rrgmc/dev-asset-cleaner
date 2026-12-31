#include "Tool.h"

#include <QProcess>

namespace Tool {

constexpr int TimeoutMs = 5 * 60 * 1000;  // deleting a large simulator takes a while

Result run(const QString &program, const QStringList &arguments,
           const QProcessEnvironment &environment)
{
    Result result;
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

} // namespace Tool
