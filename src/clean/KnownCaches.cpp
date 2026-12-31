#include "KnownCaches.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("KnownCaches", text);
}

QString home(const QString &relative)
{
    return QDir::home().filePath(relative);
}

QString env(const char *name)
{
    return QDir::fromNativeSeparators(qEnvironmentVariable(name));
}

// %LOCALAPPDATA% on Windows; empty elsewhere.
QString localAppData(const QString &relative)
{
    const QString base = env("LOCALAPPDATA");
    return base.isEmpty() ? QString() : QDir(base).filePath(relative);
}

} // namespace

namespace KnownCaches {

QList<KnownCache> find()
{
    // Each cache lists its candidate folders; the first that exists wins.
    struct Candidate
    {
        QString name;
        QStringList paths;
        QString note = {};
    };
    const QString goPath = env("GOPATH").section(QDir::listSeparator(), 0, 0);
    const QString xdgCache = env("XDG_CACHE_HOME");
    const QList<Candidate> candidates = {
        {tr("Go module cache"),
         {env("GOMODCACHE"), goPath.isEmpty() ? QString() : goPath + QStringLiteral("/pkg/mod"),
          home(QStringLiteral("go/pkg/mod"))}},
        {tr("Go build cache"),
         {env("GOCACHE"), home(QStringLiteral("Library/Caches/go-build")),
          home(QStringLiteral(".cache/go-build")), localAppData(QStringLiteral("go-build"))}},
        {tr("Cargo registry"),
         {env("CARGO_HOME").isEmpty() ? QString() : env("CARGO_HOME") + QStringLiteral("/registry"),
          home(QStringLiteral(".cargo/registry"))}},
        {tr("npm cache"),
         {home(QStringLiteral(".npm/_cacache")), localAppData(QStringLiteral("npm-cache"))}},
        {tr("Yarn cache"),
         {home(QStringLiteral("Library/Caches/Yarn")), home(QStringLiteral(".cache/yarn")),
          localAppData(QStringLiteral("Yarn/Cache"))}},
        {tr("pnpm store"),
         {home(QStringLiteral("Library/pnpm/store")), home(QStringLiteral(".local/share/pnpm/store")),
          localAppData(QStringLiteral("pnpm/store"))}},
        {tr("pip cache"),
         {home(QStringLiteral("Library/Caches/pip")), home(QStringLiteral(".cache/pip")),
          localAppData(QStringLiteral("pip/Cache"))}},
        {tr("uv cache"),
         {env("UV_CACHE_DIR"), xdgCache.isEmpty() ? QString() : xdgCache + QStringLiteral("/uv"),
          home(QStringLiteral(".cache/uv")), localAppData(QStringLiteral("uv/cache"))},
         tr("Do not clean it while uv is running, or a program that uv run or uvx started: they use "
            "the files in it.")},
        {tr("Playwright browsers"),
         // The value 0 keeps the browsers in each project; it is no absolute path.
         {env("PLAYWRIGHT_BROWSERS_PATH"), home(QStringLiteral("Library/Caches/ms-playwright")),
          home(QStringLiteral(".cache/ms-playwright")),
          localAppData(QStringLiteral("ms-playwright"))},
         tr("Tests that use Playwright fail until you download its browsers again with "
            "\"npx playwright install\".")},
        {tr("Puppeteer browsers"),
         {env("PUPPETEER_CACHE_DIR"), home(QStringLiteral(".cache/puppeteer"))},
         tr("Programs that use Puppeteer fail until you download its browsers again with "
            "\"npx puppeteer browsers install\".")},
        {tr("Gradle caches"), {home(QStringLiteral(".gradle/caches"))}},
        {tr("Maven repository"), {home(QStringLiteral(".m2/repository"))}},
        {tr("NuGet packages"), {home(QStringLiteral(".nuget/packages"))}},
        {tr("ccache"),
         {env("CCACHE_DIR"), home(QStringLiteral("Library/Caches/ccache")),
          home(QStringLiteral(".cache/ccache")), home(QStringLiteral(".ccache")),
          localAppData(QStringLiteral("ccache"))}},
        {tr("Xcode derived data"), {home(QStringLiteral("Library/Developer/Xcode/DerivedData"))}},
        {tr("Homebrew downloads"), {home(QStringLiteral("Library/Caches/Homebrew"))}},
    };

    QList<KnownCache> found;
    for (const Candidate &c : candidates) {
        for (const QString &path : c.paths) {
            if (QDir::isAbsolutePath(path) && QFileInfo(path).isDir()) {
                found.append(KnownCache{c.name, QDir::cleanPath(path), c.note});
                break;
            }
        }
    }
    return found;
}

QString note(const QString &path)
{
    for (const KnownCache &cache : find()) {
        if (cache.path == path)
            return cache.note;
    }
    return {};
}

} // namespace KnownCaches
