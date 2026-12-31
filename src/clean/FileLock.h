#pragma once

#include <QString>

// Tells whether a running program holds a lock on a file, which apps use to mark their data as in
// use.
namespace FileLock {

enum class State {
    Free,
    Held,
    Unknown,  // the file is missing or cannot be read, or this system cannot say
};

// Only asks; never takes the lock, which could keep the app from starting.
State state(const QString &path);

} // namespace FileLock
