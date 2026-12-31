#include "ProcessAlive.h"

#include <cerrno>
#include <limits>

#include <signal.h>
#include <sys/types.h>

namespace ProcessAlive {

State state(qint64 pid)
{
    // 0 and negative numbers stand for groups of processes.
    if (pid <= 0 || pid > std::numeric_limits<pid_t>::max())
        return State::Unknown;
    // Signal 0 only asks. EPERM: it runs, but as another user.
    if (kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM)
        return State::Running;
    return errno == ESRCH ? State::Gone : State::Unknown;
}

} // namespace ProcessAlive
