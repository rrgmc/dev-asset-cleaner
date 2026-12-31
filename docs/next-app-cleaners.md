# App cleaners to build next

This document describes the apps that Dev Asset Cleaner does not clean yet. Each section holds what
an `AppCleaner` for that app needs: where the data is, what each item is, its verdict, how to delete
it, how to tell that the app is running, and what to test. A cleaner should be buildable from its
section without researching the app again.

The facts were checked in December 2026 on macOS 27, against the folders of installed apps and the
apps' own documentation or source code. **Not checked** marks what still needs a look. Nothing here
was checked on Windows or Linux: paths for them come from documentation.

## Order

| Order | App | Why | Work |
|---|---|---|---|
| 1 | [Known caches](#known-caches) | Playwright, Puppeteer and uv | Three entries in `KnownCaches` |
| 2 | [Claude Code](#claude-code) | Cleans up after itself, except for sessions of the desktop app | New cleaner, small gain |
| 3 | [Gradle](#gradle) | Cleans up after itself after 30 days | Probably not worth a cleaner |
| 4 | [JetBrains IDEs](#jetbrains-ides) | Deletes old caches itself; what stays is small | Probably not worth a cleaner |

## Rules for every cleaner

These come from `AppCleaner.h`, `AppCleaner.cpp` and the existing cleaners.

- `Verdict::Unused` goes with every Clean button. Use it only when nothing can need the item.
- `Verdict::Choice` is for what is probably not needed, or what costs the user something to lose.
- `Verdict::Kept` is for what is in use, and for every format the cleaner does not recognize.
- An item that the app's own tool deletes has a `toolId`. `AppCleaners::scan` makes it `Choice` at
  most, because it goes for good. `removeByTool` must check the id again before it runs the tool.
- An item that is not a file, such as an image inside Docker's disk image, has `Finding::isFile` off.
  The cleaner gives its size, and `path` is a name for the user.
- `AppCleaners::scan` drops links and paths outside `root()` and `otherFolders()`, except for items
  with a `toolId`.
- "Not used for a while" means more than 30 days (`RecentDays`), as in the other cleaners.
- `root()` returns an empty string on a system until the paths and the running check were tried
  there. The sorting must still build and be tested on every system.
- Use `AppCleaners::presence` for a path that another file names. It tells a deleted path from one
  on a disk that is not connected.
- Replace each external tool and each lock or process check by a function in the constructor, so
  that tests never touch the real app.
- With each cleaner: add it to `AppCleaners::all`, to `CMakeLists.txt`, to `tst_appcleaner`, to the
  README (both places that name the apps), to `site/index.html` and to `CLAUDE.md`, and add a
  changelog fragment.

## Known caches

These need no cleaner. Add them to `KnownCaches::find`, which offers them in the Add menu as folders
whose whole contents can go.

| Name | Candidates, in order |
|---|---|
| Playwright browsers | `PLAYWRIGHT_BROWSERS_PATH` (skip the value `0`), `~/Library/Caches/ms-playwright`, `~/.cache/ms-playwright`, `%LOCALAPPDATA%\ms-playwright` |
| Puppeteer browsers | `PUPPETEER_CACHE_DIR`, `~/.cache/puppeteer` (every system) |
| uv cache | `UV_CACHE_DIR`, `$XDG_CACHE_HOME/uv`, `~/.cache/uv`, `%LOCALAPPDATA%\uv\cache` |

- Tests that use Playwright or Puppeteer fail until their browsers are downloaded again
  (`npx playwright install`, `npx puppeteer browsers install`). They are not downloaded by themselves
  when a test runs.
- uv's documentation says never to change the cache's files directly, and to use `uv cache clean`. The
  danger is a uv command that runs at the same time. Offer it only with that note, or run
  `uv cache clean` through a cleaner. `uv cache prune` removes only unused entries.

## Claude Code

Suggested id `claude-code`. It is separate from `ClaudeCleaner`, which covers the desktop app.

Claude Code cleans up after itself, so the gain is small:

- It deletes sessions after `cleanupPeriodDays`, 30 days by default, with their subagents, tool results
  and file history.
- The exception is sessions from the desktop app's Code tab. It keeps those at any age unless
  `desktopSessionCleanupPeriodDays` is set in `settings.json`. Telling the user about that setting may
  serve them better than a cleaner.
- The installer deletes old versions, but keeps the two newest, the current one and the running ones.

### Folders

| What | Where |
|---|---|
| Root | `~/.claude`, moved by `CLAUDE_CONFIG_DIR`; a user can have several |
| Sessions | `projects/<project>/<session id>.jsonl`, and a folder `projects/<project>/<session id>` with `subagents` and `tool-results` |
| Replaced sessions | Names with `.superseded-<milliseconds>` or `.orphaned-<timestamp>-<suffix>` |
| Running sessions | `sessions/<process id>.json`, with `pid`, `sessionId`, `cwd` and `updatedAt` |
| Versions | `~/.local/share/claude/versions`: links named `<version>` to `bundles/<version>@<hash>`; older installations have a file named `<version>` |
| Current version | The link `~/.local/bin/claude` |

### Verdicts

- A replaced session is `Choice` when it is older than 30 days. The app no longer shows it, but it can
  be the only copy of a conversation.
- A session not changed for 90 days is `Choice`, never `Unused`: it is the user's conversation. List
  them by project, not one by one, because there can be hundreds. Show the project's path from `cwd`
  in the first lines of a session; the folder name cannot be turned back into a path, because
  `/`, `.` and other characters all become `-`.
- A session that a file in `sessions` names is `Kept` while that process runs. `ProcessAlive` answers
  that. When it cannot be decided, keep it.
- Leave the versions to the installer.

### Keep

`projects/<project>/memory` (what Claude remembers about a project), `settings.json`, `plugins`,
`skills`, `agents`, `commands`, `hooks`, `CLAUDE.md`, `history.jsonl` and `~/.claude.json`. For a whole
project there is the command `claude purge`, which also has a dry run.

## Gradle

Gradle's user folder is `~/.gradle` (moved by `GRADLE_USER_HOME`). The Add menu already offers
`~/.gradle/caches`. Gradle cleans the folder once a day, when a daemon (its background process) stops:

| What | Deleted by Gradle after |
|---|---|
| `caches/<version>` and `wrapper/dists/gradle-<version>-*` of a version not used | 30 days (7 for snapshots) |
| Downloaded dependencies in `caches/modules-2` | 30 days without use |
| Files made locally, such as transforms, and `caches/build-cache-1` | 7 days without use |
| Logs in `daemon/<version>` | 14 days |
| `jdks` | Never |

So a cleaner would find only these:

- `jdks/<vendor>-<version>-<system>`, a JDK that Gradle downloaded, with a file `.ready` or
  `provisioned.ok`. `Choice`: Gradle downloads it again when a project asks for it.
- An archive `jdks/*.tar.gz` or `*.zip` beside an unpacked JDK. `Unused`, with its `.lock` file in
  `Finding::with`.
- `caches/<version>` without a matching folder in `wrapper/dists`. `Choice`, because a Gradle installed
  another way, such as by Homebrew, uses the same folder.

Is it running? A daemon's process has `GradleDaemon` in its command line. `daemon/<version>/registry.bin`
lists daemons in a binary format; do not read it. **Not checked:** whether a daemon holds a lock on
`caches/modules-2/modules-2.lock` for as long as it runs, which `FileLock` could then read.

A user who turned Gradle's own cleanup off, with an init script in `~/.gradle/init.d`, gains more.

## JetBrains IDEs

| What | macOS | Windows | Linux |
|---|---|---|---|
| Settings and plugins | `~/Library/Application Support/JetBrains/<product><version>` | `%APPDATA%\JetBrains\<product><version>` | `~/.config/JetBrains/<product><version>` |
| Caches and indexes | `~/Library/Caches/JetBrains/<product><version>` | `%LOCALAPPDATA%\JetBrains\<product><version>` | `~/.cache/JetBrains/<product><version>` |
| Logs | `~/Library/Logs/JetBrains/<product><version>` | `log` in the caches folder | `log` in the caches folder |

A new major version starts new folders, and deletes the caches and logs of versions that were not
updated for 180 days. The settings and plugins of old versions stay forever, but were small where this
was checked. The plugins of the
current versions take the most space, and they are in use.

If it is built anyway: a folder is old when a newer `<version>` of the same `<product>` exists and it was
not changed for 180 days. Caches and logs are then `Unused`. Settings are `Choice`, because a new
version can import them. The IDEs have the same function under **Help > Delete Leftover IDE
Directories**. **Not checked:** how to tell that an IDE runs.

Android Studio uses the same layout under `Google/AndroidStudio<version>` in place of
`JetBrains/<product><version>`. **Not checked** on a computer that has it.

## Editors made from VS Code

VS Code Insiders, VSCodium, Cursor and Antigravity use the same code with other folder names, so
`VsCodeCleaner` could cover them. The extensions folder is `dataFolderName` in the app's
`Contents/Resources/app/product.json`. **Not checked:** their folder names, and whether they keep the
layout and `code.lock`.

## Sources

- Playwright: <https://playwright.dev/docs/browsers>
- Puppeteer: <https://pptr.dev/guides/configuration>
- uv: <https://docs.astral.sh/uv/concepts/cache/>
- Claude Code: <https://code.claude.com/docs/en/claude-directory>,
  <https://code.claude.com/docs/en/settings-reference> and <https://code.claude.com/docs/en/setup>
- Gradle: <https://docs.gradle.org/current/userguide/directory_layout.html>
- JetBrains:
  <https://www.jetbrains.com/help/idea/directories-used-by-the-ide-to-store-settings-caches-plugins-and-logs.html>
