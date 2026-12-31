#pragma once

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

// Runs the command-line tools of apps whose data must be deleted through them.
namespace Tool {

struct Result
{
    bool ok = false;
    QByteArray output;
    QString error;  // why it failed, for the user
};

// Runs a program and waits for it, for at most five minutes. Call it on a worker thread.
Result run(const QString &program, const QStringList &arguments,
           const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment());

} // namespace Tool
