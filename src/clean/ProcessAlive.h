#pragma once

#include <QtGlobal>

// Tells whether a process still runs. Apps that write their process id to a file when they start
// leave the file behind when they crash.
namespace ProcessAlive {

enum class State {
    Running,
    Gone,
    Unknown,  // not a process id, or the system does not say
};

// Another program can have the id of one that has ended, so Running may be wrong; Gone is not.
State state(qint64 pid);

} // namespace ProcessAlive
