#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// Apple's command-line tool for simulators, simctl. Their data must be deleted through it, because
// macOS keeps its own records of them.
namespace Simctl {

struct Result
{
    bool ok = false;
    QByteArray output;
    QString error;  // why it failed, for the user
};

// Runs simctl of the selected Xcode with these arguments and waits for it. Fails without Xcode;
// never asks the user to install it. Call it on a worker thread.
Result run(const QStringList &arguments);

} // namespace Simctl
