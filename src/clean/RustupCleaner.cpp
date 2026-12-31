#include "RustupCleaner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QStringDecoder>

#include <algorithm>
#include <optional>
#include <utility>

using AppCleaners::Presence;

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("RustupCleaner", text);
}

QString toolchainsPart()
{
    return QStringLiteral("toolchains");
}

// The start of a Finding::toolId; the rest is the toolchain's name.
const QLatin1String ToolchainTool("toolchain:");

QString toolchainsFolder(const QString &home)
{
    return home + QStringLiteral("/toolchains");
}

// Whether rustup installed a toolchain with this name, as <channel>[-<date>]-<system>. Others are
// linked or copied by the user, and rustup cannot download them. No such name can be read as an
// option of the program.
bool isOfficial(const QString &name)
{
    static const QRegularExpression pattern(QStringLiteral(
        "\\A(stable|beta|nightly|[0-9]+\\.[0-9]+(\\.[0-9]+)?(-beta(\\.[0-9]+)?)?)"
        "(-[0-9]{4}-[0-9]{2}-[0-9]{2})?(-[a-z0-9_]+){2,4}\\z"));
    return pattern.match(name).hasMatch();
}

// What rustup's settings.toml says about toolchains in use. The names can be without the system,
// such as "stable".
struct Settings
{
    QString defaultToolchain;  // empty when there is none
    QList<std::pair<QString, QString>> overrides;  // a folder and its toolchain
};

// Reads the TOML string at the start of `text` and takes it off. Nothing when there is none.
std::optional<QString> takeString(QString &text)
{
    if (text.isEmpty() || (text.front() != QLatin1Char('"') && text.front() != QLatin1Char('\'')))
        return std::nullopt;
    const QChar quote = text.front();
    QString value;
    for (qsizetype i = 1; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == quote) {
            text = text.mid(i + 1).trimmed();
            return value;
        }
        if (c != QLatin1Char('\\') || quote == QLatin1Char('\'')) {
            value += c;
            continue;
        }
        // Other escapes do not occur in paths and names worth guessing at.
        if (++i >= text.size() || (text.at(i) != quote && text.at(i) != QLatin1Char('\\')))
            return std::nullopt;
        value += text.at(i);
    }
    return std::nullopt;
}

// Reads the part of TOML that rustup writes. Nothing when the file cannot be read, has another
// version, or has something in these places that is not understood.
std::optional<Settings> readSettings(const QString &home)
{
    QFile file(home + QStringLiteral("/settings.toml"));
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    QStringDecoder decode(QStringDecoder::Utf8);
    const QString content = decode(file.readAll());
    if (decode.hasError())
        return std::nullopt;

    Settings settings;
    QString version;
    QString section;
    for (const QString &rawLine : content.split(QLatin1Char('\n'))) {
        QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        if (line.startsWith(QLatin1Char('['))) {
            if (!line.endsWith(QLatin1Char(']')))
                return std::nullopt;
            section = line.sliced(1, line.size() - 2).trimmed();
            continue;
        }
        if (section == QLatin1String("overrides")) {
            const std::optional<QString> folder = takeString(line);
            if (!folder || !line.startsWith(QLatin1Char('=')))
                return std::nullopt;
            line = line.mid(1).trimmed();
            const std::optional<QString> toolchain = takeString(line);
            if (!toolchain || toolchain->isEmpty() || !line.isEmpty())
                return std::nullopt;
            settings.overrides.append({*folder, *toolchain});
        } else if (section.isEmpty()) {
            const qsizetype equals = line.indexOf(QLatin1Char('='));
            if (equals <= 0)
                return std::nullopt;
            const QString key = line.left(equals).trimmed();
            // An inline table is another way to write the section.
            if (key.startsWith(QLatin1String("overrides")))
                return std::nullopt;
            if (key != QLatin1String("version") && key != QLatin1String("default_toolchain"))
                continue;
            line = line.mid(equals + 1).trimmed();
            const std::optional<QString> value = takeString(line);
            if (!value || !line.isEmpty())
                return std::nullopt;
            (key == QLatin1String("version") ? version : settings.defaultToolchain) = *value;
        }
    }
    if (version != QLatin1String("12"))
        return std::nullopt;
    return settings;
}

// Whether a name in the settings stands for the toolchain. "stable" does for
// "stable-aarch64-apple-darwin".
bool names(const QString &setting, const QString &toolchain)
{
    return !setting.isEmpty()
           && (toolchain == setting || toolchain.startsWith(setting + QLatin1Char('-')));
}

// When one of the toolchain's programs last ran, or else when it was installed. The system notes the
// time of each run. A search or a backup can change it, too, so it is never too early.
QDateTime lastUsed(const QString &toolchain)
{
    QDateTime last = QFileInfo(toolchain).lastModified();
    for (const char *name : {"rustc", "cargo"}) {
        for (const char *suffix : {"", ".exe"}) {
            const QFileInfo file(toolchain + QStringLiteral("/bin/") + QLatin1String(name)
                                 + QLatin1String(suffix));
            if (file.exists())
                last = std::max({last, file.lastRead(), file.lastModified()});
        }
    }
    return last;
}

void judge(Finding &f, const std::optional<Settings> &settings, bool hasProgram)
{
    if (!isOfficial(f.name)) {
        f.reason = tr("rustup did not install it, so it cannot download it again.");
        return;
    }
    if (!settings) {
        f.reason = tr("rustup's settings were not recognized, so whether it is in use cannot be "
                      "checked.");
        return;
    }
    if (names(settings->defaultToolchain, f.name)) {
        f.reason = tr("The default toolchain.");
        return;
    }
    for (const auto &[folder, toolchain] : settings->overrides) {
        if (names(toolchain, f.name) && AppCleaners::presence(folder) != Presence::Gone) {
            f.reason = tr("Set for the folder %1.").arg(QDir::toNativeSeparators(folder));
            return;
        }
    }
    const QDateTime used = lastUsed(f.path);
    const QString date = QLocale().toString(used.date(), QLocale::ShortFormat);
    if (used.daysTo(QDateTime::currentDateTime()) <= RustupCleaner::RecentDays) {
        f.reason = tr("In use, last on %1.").arg(date);
        return;
    }
    if (!hasProgram) {
        f.reason = tr("Not used since %1. Only rustup can delete it, and it was not found.").arg(date);
        return;
    }
    f.verdict = Verdict::Choice;
    f.reason = tr("Not used since %1. If a project asks for it, rustup can download it again.")
                   .arg(date);
}

// Where rustup installs itself, and where Homebrew puts it. An app does not see a shell's PATH.
QStringList usualPrograms()
{
    return {QDir::home().filePath(QStringLiteral(".cargo/bin/rustup")),
            QStringLiteral("/opt/homebrew/bin/rustup"),
            QStringLiteral("/opt/homebrew/opt/rustup/bin/rustup"),
            QStringLiteral("/usr/local/bin/rustup"),
            QStringLiteral("/usr/local/opt/rustup/bin/rustup")};
}

QString usualHome()
{
    return QDir::home().filePath(QStringLiteral(".rustup"));
}

} // namespace

RustupCleaner::RustupCleaner()
    : RustupCleaner(usualHome(), usualPrograms(),
                    [](const QString &program, const QStringList &arguments) {
                        // It must work on the folder that was scanned.
                        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
                        environment.insert(QStringLiteral("RUSTUP_HOME"), usualHome());
                        environment.remove(QStringLiteral("RUSTUP_TOOLCHAIN"));
                        return Tool::run(program, arguments, environment);
                    })
{
}

RustupCleaner::RustupCleaner(const QString &home, const QStringList &programs, Runner run)
    : m_home(home)
    , m_programs(programs)
    , m_run(std::move(run))
{
}

QString RustupCleaner::id() const
{
    return QStringLiteral("rustup");
}

QString RustupCleaner::name() const
{
    return QStringLiteral("Rust toolchains");
}

QString RustupCleaner::description() const
{
    return tr("Lists the Rust versions that rustup installed and that were not used for a while, for "
              "you to choose from. The default one is kept. rustup deletes them for good, and can "
              "download them again.");
}

QList<AppCleaner::Part> RustupCleaner::parts() const
{
    return {{toolchainsPart(), tr("Toolchains"),
             tr("Installed versions of Rust, 1 to 2 GB each. Deleting one is for good, but rustup can "
                "download it again.")}};
}

QString RustupCleaner::root(System system) const
{
    // Only on macOS yet: how the dates of the last use behave has not been checked elsewhere.
    return system == System::MacOS ? m_home : QString();
}

bool RustupCleaner::hasData(const QString &root) const
{
    return QFileInfo(toolchainsFolder(root)).isDir();
}

QString RustupCleaner::program() const
{
    const auto it = std::find_if(m_programs.cbegin(), m_programs.cend(), [](const QString &path) {
        const QFileInfo file(path);
        return file.isFile() && file.isExecutable();
    });
    return it == m_programs.cend() ? QString() : *it;
}

QList<Finding> RustupCleaner::find(const QString &root, const QStringList &parts,
                                   const CancelCheck &canceled) const
{
    QList<Finding> findings;
    if (!parts.contains(toolchainsPart()))
        return findings;
    const std::optional<Settings> settings = readSettings(root);
    const bool hasProgram = !program().isEmpty();
    // Without links: `rustup toolchain link` makes one to a toolchain elsewhere.
    for (const QFileInfo &folder :
         QDir(toolchainsFolder(root))
             .entryInfoList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                            QDir::Name)) {
        if (canceled && canceled())
            break;
        Finding f;
        f.path = folder.filePath();
        f.name = folder.fileName();
        f.toolId = ToolchainTool + f.name;
        judge(f, settings, hasProgram);
        findings.append(f);
    }
    return findings;
}

bool RustupCleaner::removeByTool(const QString &toolId, QString *error) const
{
    const auto fail = [error](const QString &reason) {
        if (error)
            *error = reason;
        return false;
    };
    const QString name = toolId.mid(ToolchainTool.size());
    const QString folder = toolchainsFolder(m_home) + QLatin1Char('/') + name;
    if (!toolId.startsWith(ToolchainTool) || !isOfficial(name) || !QFileInfo(folder).isDir())
        return fail(tr("Not recognized."));
    const QString rustup = program();
    if (rustup.isEmpty())
        return fail(tr("rustup was not found."));
    const Tool::Result answer = m_run(
        rustup, {QStringLiteral("toolchain"), QStringLiteral("uninstall"), name});
    if (!answer.ok)
        return fail(answer.error.isEmpty() ? tr("rustup failed.") : answer.error);
    // rustup also succeeds when it does not know the toolchain.
    if (AppCleaners::presence(folder) != Presence::Gone)
        return fail(tr("rustup did not delete it."));
    return true;
}
