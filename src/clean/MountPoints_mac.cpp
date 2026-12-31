#include "MountPoints.h"

#include <QFile>

#include <sys/mount.h>
#include <sys/param.h>

#include <vector>

QStringList MountPoints::ofSystem()
{
    // MNT_NOWAIT answers from what the system knows, without asking network drives.
    const int count = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count <= 0)
        return {};
    // Room for a few more, mounted since the count.
    std::vector<struct statfs> mounts(static_cast<size_t>(count) + 8);
    const int found = getfsstat(mounts.data(),
                                static_cast<int>(mounts.size() * sizeof(struct statfs)), MNT_NOWAIT);
    QStringList paths;
    for (int i = 0; i < found; ++i)
        paths.append(QFile::decodeName(mounts[static_cast<size_t>(i)].f_mntonname));
    return paths;
}
