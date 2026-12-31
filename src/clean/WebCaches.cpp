#include "WebCaches.h"

#include <QDir>

namespace WebCaches {

QStringList in(const QString &folder)
{
    static const QStringList names{
        QStringLiteral("Cache"),             QStringLiteral("Cache.noindex"),
        QStringLiteral("Code Cache"),        QStringLiteral("Code Cache.noindex"),
        QStringLiteral("GPUCache"),          QStringLiteral("GPUPersistentCache"),
        QStringLiteral("DawnCache"),         QStringLiteral("DawnGraphiteCache"),
        QStringLiteral("DawnWebGPUCache"),   QStringLiteral("GraphiteDawnCache"),
        QStringLiteral("Shared Dictionary"),
    };
    QStringList found;
    for (const QString &name : names) {
        const QDir cache(folder + QLatin1Char('/') + name);
        if (cache.exists() && !cache.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
            found.append(name);
    }
    return found;
}

} // namespace WebCaches
