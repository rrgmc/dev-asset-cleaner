#include "FileLock.h"

#include <QFile>

#include <fcntl.h>
#include <unistd.h>

namespace FileLock {

State state(const QString &path)
{
    const int fd = open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return State::Unknown;
    // On macOS this sees the locks of flock() as well as those of fcntl().
    struct flock lock = {};
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    const int answer = fcntl(fd, F_GETLK, &lock);
    close(fd);
    if (answer != 0)
        return State::Unknown;
    return lock.l_type == F_UNLCK ? State::Free : State::Held;
}

} // namespace FileLock
