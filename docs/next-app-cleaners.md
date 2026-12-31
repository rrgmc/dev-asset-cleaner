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
| 1 | [VS Code](#vs-code) | Never deletes its data for project folders that are gone | New cleaner, new process check |
| 2 | [Xcode, two more parts](#xcode-two-more-parts) | Device support files take several GB for each system version | Two parts in `XcodeCleaner` |
| 3 | [Rust toolchains](#rust-toolchains) | 1 to 2 GB for each toolchain, never deleted by rustup | New cleaner that runs `rustup` |
| 4 | [Node.js versions (nvm)](#nodejs-versions-nvm) | About 200 MB for each version, never deleted by nvm | New cleaner |
| 5 | [Known caches](#known-caches) | Playwright, Puppeteer and uv | Three entries in `KnownCaches` |
| 6 | [Claude Code](#claude-code) | Cleans up after itself, except for sessions of the desktop app | New cleaner, small gain |
| 7 | [Gradle](#gradle) | Cleans up after itself after 30 days | Probably not worth a cleaner |
| 8 | [JetBrains IDEs](#jetbrains-ides) | Deletes old caches itself; what stays is small | Probably not worth a cleaner |

## Rules for every cleaner

These come from `AppCleaner.h`, `AppCleaner.cpp` and the existing cleaners.

- `Verdict::Unused` goes with every Clean button. Use it only when nothing can need the item.
- `Verdict::Choice` is for what is probably not needed, or what costs the user something to lose.
- `Verdict::Kept` is for what is in use, and for every format the cleaner does not recognize.
- An item that the app's own tool deletes has a `toolId`. `AppCleaners::scan` makes it `Choice` at
  most, because it goes for good. `removeByTool` must check the id again before it runs the tool.
- An item that is not a file, such as an image inside Docker's disk image, has `Finding::isFile` off.
  The cleaner gives its size, and `path` is a name for the user.
- `AppCleaners::scan` drops links and paths outside `root()`, except for items with a `toolId`.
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

## VS Code

Suggested id `vscode`.

### Folders

VS Code has two folders. `root()` can return only one, so use the home folder as the root and join
the paths below it, or make the extensions part a second step.

| What | macOS | Windows | Linux |
|---|---|---|---|
| User data | `~/Library/Application Support/Code` | `%APPDATA%\Code` | `$XDG_CONFIG_HOME/Code` or `~/.config/Code` |
| Extensions | `~/.vscode/extensions` | `%USERPROFILE%\.vscode\extensions` | `~/.vscode/extensions` |

`VSCODE_APPDATA`, `VSCODE_PORTABLE`, `VSCODE_EXTENSIONS` and the `--user-data-dir` option move them.
An app started from the Dock does not see variables set in a shell, so ignore them.

Other editors use the same code with other folder names. The extensions folder is `dataFolderName`
in the app's `Contents/Resources/app/product.json`. VS Code Insiders, VSCodium, Cursor and
Antigravity are candidates. **Not checked:** their folder names, and whether they keep this layout.

### Is it running?

VS Code writes its process id as plain text to `code.lock` in the user data folder when it starts,
and deletes the file when it quits. After a crash the file stays with an old process id.

- No `code.lock`: not running.
- `code.lock` with the id of a running process: running. Keep everything and set `Finding::notice`.
- `code.lock` with the id of no process: not running.
- A file that cannot be read or holds no number: keep everything.

This needs a small helper in files of its own, such as `ProcessAlive_unix.cpp` (`kill(pid, 0)`, where
`EPERM` also means that it runs) and `ProcessAlive_win.cpp` (`OpenProcess`). `FileLock` does not fit,
because VS Code takes no lock on the file.

### Parts

| Part id | Item | Verdict |
|---|---|---|
| `web-caches` | In the user data folder: `Cache`, `Code Cache`, `GPUCache`, `DawnCache`, `DawnGraphiteCache`, `DawnWebGPUCache`, `Shared Dictionary` | Unused when not running |
| `web-caches` | `CachedData`: compiled code, one folder for each VS Code version | Unused when not running |
| `web-caches` | `CachedExtensionVSIXs`: extension downloads that were already installed | Unused when not running |
| `workspaces` | `User/workspaceStorage/<32 hex digits>` whose project folder is gone | Choice |
| `extensions` | `.<uuid>` folders in the extensions folder: installations that never finished | Unused when not running and older than 30 days |
| `extensions` | Folders whose name ends in `.vsctmp`: extensions being deleted | Unused when not running |
| `extensions` | Folders that `.obsolete` names and `extensions.json` does not | Unused when not running |

`ClaudeCleaner` already has the list of web caches of this kind of app; share it.

**Workspace storage.** This is usually the largest gain, because VS Code never deletes the folder of
a project that is gone. It only cleans up storage of windows without a folder. Extensions keep
their indexes here; the Java extension's can take hundreds of MB.

- Each folder holds a `workspace.json` with one key: `folder` for a folder, or `workspace` for a
  `.code-workspace` file. The value is a URI, such as `{"folder": "file:///path/to/project"}`.
- For a `file:` URI, read the path with `QUrl::toLocalFile` and ask `AppCleaners::presence`: `Gone`
  is a choice, `There` and `Unknown` are kept.
- Any other scheme, such as `vscode-remote:`, is kept: the folder is on another computer.
- A folder without `workspace.json`, or with other keys, is kept.
- It is a choice and not unused, because `chatSessions` and `chatEditingSessions` can hold
  conversations. Say in the reason that a project moved elsewhere gets new storage anyway.

**Extensions.** `extensions.json` is an array with one entry for each installed extension;
`relativeLocation` is the folder's name. `.obsolete` is an object with folder names as keys and
`true` as values, and may name folders that are already gone. Never touch a folder that
`extensions.json` names. A normal folder that neither file names is kept.

### Keep

`User` apart from the part above (settings, `History`, `globalStorage`, `snippets`, `profiles`),
`Backups` (files not saved yet), `Local Storage`, `Session Storage`, `WebStorage`, `Cookies`,
`Service Worker`, `Partitions`, `agentSessionData`, `agent-host`, `logs`.

### Test

A `workspace.json` with a missing folder, an existing one, one on a missing `/Volumes` disk, a remote
one, a broken one, and a path with escaped characters (`%20`). `code.lock` missing, alive, stale and
broken. An `.obsolete` entry that `extensions.json` also names.

## Xcode, two more parts

Both belong in the existing `XcodeCleaner`, whose root is `~/Library/Developer`. A new part is off in
the folders added before it. macOS only.

### Device support (`device-support`)

When a device is connected for the first time with a new system version, Xcode copies that system's
debug symbols, which take 3 GB or more. Xcode keeps the copies of old versions.

- Folders: `Xcode/iOS DeviceSupport/<name>`. Other systems have folders beside it, such as
  `watchOS DeviceSupport` and `tvOS DeviceSupport`; match every folder in `Xcode` whose name ends in
  ` DeviceSupport`. **Not checked:** the exact names for systems other than iOS.
- Current names are `<model> <version> (<build>)`, such as `iPhone15,2 26.1 (23B85)`. Older names have
  no model: `16.4 (20E247)`. Show the name as it is; do not depend on the format.
- A finished copy has a file `.finalized`. `.copying_lock` and `.processing_lock` stay after the copy, so
  they say nothing. Without `.finalized` the copy may still run: keep it, unless it was last changed
  more than 30 days ago.
- Verdict: `Choice`. There is no record of the last use. Give the date the copy was made
  (`DateCollected` is not in every version, so use the folder's date) and say that Xcode copies the
  symbols again from the device, which needs the device with that system version.
- Delete the folder as a normal item. No tool is needed, and it can go to the trash.

### Archives (`archives`)

An archive is the result of **Product > Archive**: the app as it was sent to the App Store, with the
debug symbols (dSYM files) that make its crash reports readable.

- Folders: `Xcode/Archives/<yyyy-mm-dd>/<name>.xcarchive`.
- `Info.plist` in it is an XML property list with `Name`, `SchemeName`, `CreationDate` and
  `ArchiveVersion` at the top level. `readPlist` in `XcodeCleaner.cpp` reads it and skips the nested
  `ApplicationProperties`, which holds the app's version.
- Verdict: `Choice`, always. Say that crash reports of that version can no longer be read without it,
  and that it cannot be made again exactly.
- An empty date folder stays behind. That is harmless.
- **Not checked:** an archive location set in Xcode's settings. Do not read it.

### Test

Device support with and without `.finalized`, with an old name, and of another system. An archive with
a normal, a missing and a binary `Info.plist` (show the folder's name then).

## Rust toolchains

Suggested id `rustup`. A toolchain is one installed version of Rust. `rustup` never deletes one.

### Folders

| What | Where |
|---|---|
| Root | `~/.rustup` (`%USERPROFILE%\.rustup` on Windows), moved by `RUSTUP_HOME` |
| Toolchains | `toolchains/<name>`, such as `stable-aarch64-apple-darwin` or `1.98.1-aarch64-apple-darwin` |
| Settings | `settings.toml` |
| Records | `update-hashes/<name>`, deleted by the tool with the toolchain |

`settings.toml` in version 12:

```toml
version = "12"
default_toolchain = "stable-aarch64-apple-darwin"
profile = "default"

[overrides]
"/path/to/project" = "nightly-aarch64-apple-darwin"
```

### Deleting

Run `rustup toolchain uninstall <name>`, because rustup keeps records of its own. Look for the program
in `~/.cargo/bin/rustup`, then `/opt/homebrew/bin/rustup` and `/usr/local/bin/rustup`: an app started from
the Dock does not have the shell's `PATH`. Set a time limit. Without the program, list the toolchains as
`Kept` with that reason.

Use the `toolId` `toolchain:<name>`. Before running the tool, check that the name matches
`^[A-Za-z0-9][A-Za-z0-9._-]*$` and that `toolchains/<name>` exists, so that it can never be read as an
option.

### Verdicts

| Toolchain | Verdict |
|---|---|
| `default_toolchain` | Kept |
| Named in `[overrides]` for a folder that is not `Gone` | Kept |
| A symbolic link (`rustup toolchain link`) | Not listed; `AppCleaners::scan` drops links |
| `settings.toml` is missing or its `version` is not `12` | Keep all |
| Any other | Choice |

- The date of the last use is the access time of `toolchains/<name>/bin/rustc`
  (`QFileInfo::lastRead`). A recent date within 30 days means `Kept`. Backup and search programs also
  change this time, so an old date is good evidence and a recent one is not. On Windows, access times
  can be off: use the date only when it is later than the file's modification time.
- A project can name a toolchain in `rust-toolchain.toml` or `rust-toolchain`. The cleaner cannot know
  every project, so say in the reason: "A project that asks for it makes rustup download it again."
  That is the default since `RUSTUP_AUTO_INSTALL` is 1.
- `RUSTUP_TOOLCHAIN` in a shell can also name one. It cannot be seen.

`~/.rustup/downloads` and `~/.rustup/tmp` are normally empty. Ignore them.

### Test

A default, an override for an existing and for a deleted folder, an unknown settings version, a link,
a name that starts with `-`, and a tool that fails.

## Node.js versions (nvm)

Suggested id `nvm`. macOS and Linux only: nvm-windows is another program with another layout.

### Folders

| What | Where |
|---|---|
| Root | `~/.nvm`, or `$XDG_CONFIG_HOME/nvm`, moved by `NVM_DIR` |
| Versions | `versions/node/v<version>`; very old ones directly in the root as `v0.*` (keep those) |
| Default | `alias/default`, a text file |
| Downloads | `.cache/bin/node-v<version>-<system>` and `.cache/src` |

### Verdicts

- `alias/default` holds a version (`v22.14.0`), a part of one (`22`), another alias (`lts/jod`), or
  `node` or `stable` for the newest. `alias/lts/<name>` holds a version, and `alias/lts/*` (a file whose
  name is an asterisk) holds the name of the newest LTS line. Follow aliases for at most 10 steps. A
  part of a version means the newest installed version that starts with it.
- The default version is `Kept`. When the default cannot be worked out, keep every version.
- A version whose `bin/node` was read within 30 days is `Kept`; see the note on access times
  [above](#verdicts). nvm itself runs several versions when it lists them, so expect false recent
  dates.
- Any other version is `Choice`. The reason must say that programs installed with `npm install -g` go
  with it, and that `.nvmrc` files can name it. List the global packages: the folders in
  `lib/node_modules` other than `npm` and `corepack`.
- `.cache` is `Unused`: these are downloads that were already installed.

### Deleting

`nvm uninstall` is a shell function, not a program. It deletes the version's folder and its downloads,
and the aliases that name the version. So delete `versions/node/v<version>` as a normal item, which can
go to the trash, and put alias files that name exactly this version in `Finding::with`.

Deleting a version that runs does not stop it on macOS or Linux, but its next `require` fails. The
30-day rule covers this.

Other version managers have other layouts and were **not checked**: fnm, Volta, asdf and mise.

### Test

Each form of the default alias, a loop of aliases, a default that is not installed, and global
packages.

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
- A session that a file in `sessions` names is `Kept` while that process runs. This needs the process
  check described under [VS Code](#is-it-running). When it cannot be decided, keep it.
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

## Sources

- VS Code source: `environmentMainService.ts` (`mainLockfile`), `extensionManagementService.ts`,
  `extensionDownloader.ts`, `codeCacheCleaner.ts` and `storageDataCleaner.ts` in
  <https://github.com/microsoft/vscode>
- rustup: <https://rust-lang.github.io/rustup/overrides.html> and
  <https://rust-lang.github.io/rustup/environment-variables.html>
- nvm: <https://github.com/nvm-sh/nvm>, `README.md` and `nvm.sh`
- Playwright: <https://playwright.dev/docs/browsers>
- Puppeteer: <https://pptr.dev/guides/configuration>
- uv: <https://docs.astral.sh/uv/concepts/cache/>
- Claude Code: <https://code.claude.com/docs/en/claude-directory>,
  <https://code.claude.com/docs/en/settings-reference> and <https://code.claude.com/docs/en/setup>
- Gradle: <https://docs.gradle.org/current/userguide/directory_layout.html>
- JetBrains:
  <https://www.jetbrains.com/help/idea/directories-used-by-the-ide-to-store-settings-caches-plugins-and-logs.html>
