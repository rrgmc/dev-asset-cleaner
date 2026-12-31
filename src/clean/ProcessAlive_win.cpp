#include "ProcessAlive.h"

#include <limits>

#include <windows.h>

namespace ProcessAlive {

State state(qint64 pid)
{
    if (pid <= 0 || pid > (std::numeric_limits<quint32>::max)())
        return State::Unknown;
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process) {
        const DWORD error = GetLastError();
        if (error == ERROR_ACCESS_DENIED)
            return State::Running;
        return error == ERROR_INVALID_PARAMETER ? State::Gone : State::Unknown;
    }
    // A process that has ended stays known while another program holds a handle to it.
    const DWORD answer = WaitForSingleObject(process, 0);
    CloseHandle(process);
    if (answer == WAIT_TIMEOUT)
        return State::Running;
    return answer == WAIT_OBJECT_0 ? State::Gone : State::Unknown;
}

} // namespace ProcessAlive
