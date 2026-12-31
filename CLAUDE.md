# Dev Asset Cleaner

A Qt 6 Widgets app (C++20, CMake) for Windows and macOS that watches the space folders use and
deletes build outputs and caches in them. `README.md` describes the app for users, and `BUILDING.md`
describes the build, packaging and releases. The build, packaging, release and platform code come from the sibling project favdir;
keep fixes to those parts in step with it.

## Worktrees

This repository requires git worktrees. Before the first edit, call `EnterWorktree` to make a
feature branch with its own checkout; do not branch in place with `git checkout -b`. Never
work in the main checkout's working tree, which stays on `master`.

- Worktrees go in `.claude/worktrees/` (gitignored).
- Each worktree has its own `build/` folder, so the first build in a new worktree configures
  from scratch.
- Qt is shared only through `QT_ROOT`. Without it, `scripts/setup.ps1` or `scripts/setup.sh`
  downloads Qt again into the worktree's own `.qt/`, so set `QT_ROOT` first.
- `master` is protected on GitHub: nobody, admins included, can push to it directly. Changes
  reach it only through a pull request that passes the `ci` check (see Packaging and releases).
  No approval is needed. Force pushes to `master` and deleting it are refused. Tags are not
  affected.
- To merge, push the branch, open a pull request and merge it on GitHub, deleting the remote
  branch. Then pull `master` in the main checkout, remove the worktree and delete the local
  branch.

## Build and test

- Qt is a prebuilt download, fetched by `scripts/setup.ps1` or `scripts/setup.sh` into the
  folder named by the `QT_ROOT` environment variable (a Qt folder shared between projects), or
  else into `.qt/` (gitignored). The presets give the folder below that root
  (`DAC_QT_SUBDIR`) and `CMakeLists.txt` adds the root. The Qt version is pinned in both
  scripts and in `CMakePresets.json`; change all three together. CMake caches the Qt it found,
  so configure with `--fresh` after changing `QT_ROOT`.
- Presets:
  - `windows`: Visual Studio 2022 generator. Use it for local work.
  - `windows-ninja`: Ninja Multi-Config with whatever MSVC is in the environment. CI and the
    release workflow use it; locally it needs a developer prompt (`vcvars64.bat`).
  - `macos`: Ninja Multi-Config, universal binary.
- `cmake --preset macos && cmake --build --preset macos && ctest --preset macos`.
- `Taskfile.yml` (go-task) wraps setup, build, test, run, install, package, icons and
  screenshot for the current platform's preset. Keep it in step with the commands here.
- Run tests through CTest, not the test executables directly. CTest sets
  `QT_QPA_PLATFORM=offscreen`, `QT_PLUGIN_PATH` and `PATH`. Tests log in TAP (`-o -,tap`)
  because Qt Test's plain-text logger prints nothing to a pipe on Windows.
- Starting the app while another instance runs only tells that instance to show itself
  (`SingleInstance`). Try a build in the real app with `task run` or
  `dev-asset-cleaner --data <folder>`: a test copy that runs beside the installed app, with its
  own data and settings. Never stop the installed one. Never point a test or a trial run at a real folder as a Whole folder: it
  deletes everything in it.

## Layout

- `src/model`: `CleanerType` (rules and the built-in types), `Group`, `Folder`, `Store` (JSON
  persistence, debounced atomic saves). No widgets. A folder's `Folder::Kind` says what
  cleaning deletes: everything in it (`Whole`), what its types match (`Matching`), nothing (`Watch`) or
  what an app no longer needs (`App`, with the cleaner's id in `Folder::app` and its enabled parts in
  `Folder::parts`). The kind is chosen when the folder is added (Add > Folder, Add > Watch-only folder,
  Add > Matching folders through `DetectDialog`, or Add > Apps through `AppsDialog`). `FolderDialog` changes a Whole folder to a
  Watch folder and back; a Matching folder keeps its kind and no other becomes one, so
  `DetectDialog` refuses the path of a folder of another kind. When a kind changes, `Monitor`
  drops the folder's result at once, stops its scan or cleaning and scans again.
  A Watch folder has a total size and never anything to clean: `Monitor::clean` refuses it and
  `CleanAllDialog` leaves it out. `Scanner::scanWatched` measures space on the disk (`DiskSize`), because
  sparse disk images report many times what they use. More kinds may come; each needs an entry in
  `Folder::kinds`, its id, name and description, its scan in `Monitor`'s `folderScan`, and a
  way to add it. An unknown kind id loads as `Matching`, which deletes
  nothing without types. Every folder belongs to a group
  (`Folder::groupId`); the file nests folders in their groups (version 2), and a version 1
  file's top-level folders load into a "Default" group. Version 3 added the kind; before it,
  "Folder contents" was a cleaner type (`contents`, or a custom type with mode `contents`),
  and `Store::load` turns folders that used it, or had no types, into Whole folders. A new file starts with an empty
  "Default" group, which is not special: deleting every group is kept.
- `src/clean`: `Scanner` (walks a folder, finds what its types match, deletes it; `detect`
  reports per type what each rule-based type would delete, for `DetectDialog`;
  `scanSubfolder` finds what `scan` would find in one first-level subfolder, and
  `scanWholeSubfolder` takes the subfolder itself, for Whole folders),
  `Monitor` (runs scans and cleans on a thread pool, keeps results, free space and warnings;
  reads the disks' free space on a thread of its own, one read at a time, as `QStorageInfo`
  can block on a network drive),
  `AppCleaner` (one subclass per app, listed in `AppCleaners::all`: `XcodeCleaner`, for
  derived data, simulators, simulator runtimes, device support files and archives, `ClaudeCleaner`, for the Claude desktop app's caches and Cowork VMs,
  `AndroidCleaner`, for the Android emulator's snapshots and virtual devices, `DockerCleaner`, for
  Docker Desktop's build cache, images and containers, `GradleCleaner`, for Gradle's JDKs and versions, `NpxCleaner`, for the packages that npx downloaded, `NvmCleaner`, for Node.js versions, `RustupCleaner`, for Rust toolchains, and `VsCodeCleaner`, for VS Code's caches,
  project storage and extension leftovers). A cleaner sorts what its app stores into `Verdict`s with a reason for the user:
  `Unused` goes into `ScanResult::items`, so every Clean button deletes it; `Choice` only through
  `Monitor::cleanChosen`; `Kept` never. `AppCleaners::scan` measures the findings and drops links
  and paths outside the root. A finding with a `toolId` is deleted only by the app's own tool
  (`AppCleaner::removeByTool`, for simulators `Simctl`; `Tool::run` starts the programs), for good even when cleaning moves to the
  trash, so it is `Choice` at most; it may be outside the root. `Simctl` runs CoreSimulator's binary
  directly: `xcrun` and Xcode's `simctl` script can start installations. Tests replace it and never
  touch real simulators. Device support and archives are always `Choice`: nothing records their last use,
  and an archive cannot be made again exactly. Device support without `.finalized` may still be copied, so
  it is `Kept` for 30 days. `AppCleaner::root(System)` says on which systems the app exists; the
  sorting itself must build and be tested on every system, and code that needs one system's API goes
  in its own file. A format it does not recognize is `Kept`, and `AppCleaners::presence` tells a
  deleted path from one it cannot check, such as on a disk that is not connected. A new part is off in
  the folders added before it. `ClaudeCleaner` keeps a whole profile unless `FileLock` says that
  nothing holds its `running-app.lock`; it is macOS only until the Windows data folder and lock have
  been checked. A Cowork VM is never `Unused`: Claude runs other things in it than Cowork sessions.
  `AndroidCleaner` keeps a device unless `FileLock` says that nothing holds its
  `multiinstance.lock`, a file that stays after the emulator stops; it is macOS only for the same
  reason. A snapshot is never `Unused`: what was only in the device's memory goes with it. A
  finding may be inside a `Kept` one, whose size then leaves it out, but `scan` drops one inside a
  finding that can be deleted. `Finding::with` names small files that go once the finding is gone,
  such as a device's `.ini` file.
  `DockerCleaner` asks Docker Desktop's engine through its socket (`DockerEngine`, HTTP 1.0 with a fixed
  API version), never through `DOCKER_HOST` or a context, which can name another computer. Its findings
  are inside Docker's disk image, so they have `Finding::isFile` off: `path` is a name, and the cleaner
  gives the size. It never uses the engine's `force` and never deletes a volume. Its root is `~/.docker`,
  because macOS protects `~/Library/Containers`.
  `GradleCleaner` keeps a Gradle version unless `FileLock` says that nothing holds its
  `caches/<version>/fileHashes/fileHashes.lock`, or there is no such file. A daemon holds it also while
  idle, but can let go when another one asks, so what was used within 30 days is kept, too; the file's
  date is the version's last use. That a version is not in `wrapper/dists` does not make it unused: a
  Gradle from Homebrew has only the caches. The cleaner leaves out what the versions share, such as
  `caches/modules-2`, which `KnownCaches` offers with the rest of `~/.gradle/caches`. It is macOS only
  until the locks and dates have been checked elsewhere.
  `NpxCleaner` takes a package's last use from the date of its entry in npm's download cache
  (`_cacache/index-v5`), which every `npx` run rewrites, checked with npm 8, 10 and 11. The read dates of
  its programs count too, but are not enough: macOS updates a script's read date only when the script was
  not in memory. Without an entry, the package can have been used until the index was started. It keeps
  everything when `ps` cannot list the running programs, and one whose folder is in a program's command
  line or environment. Tests replace that list. It is macOS only until `ps` has been replaced elsewhere.
  `NvmCleaner` deletes a version's folder itself, because `nvm uninstall` is a shell function. It follows
  nvm's aliases to the default version, and keeps every version when it cannot. The user's aliases that
  name exactly a deleted version go with it; those in `alias/lts` are nvm's own list and stay.
  `RustupCleaner` deletes a toolchain only through `rustup toolchain uninstall`, run with `RUSTUP_HOME` set
  to the scanned folder, and checks that the toolchain is gone. Never run `rustup --version` or another
  command that starts `rustc`: it changes the access time that says when a toolchain was last used, and can
  install one. The cleaner reads only the TOML that rustup writes, and keeps every toolchain when a line
  that matters is not understood.
  `VsCodeCleaner` keeps everything unless `code.lock` is missing or names a process that `ProcessAlive`
  says is gone. Its extensions are outside its root, so it names their folder in
  `AppCleaner::otherFolders`; keep such folders as narrow as possible. A removed extension is `Unused`
  only when no VS Code profile's `extensions.json` names it. The storage of a deleted project is never
  `Unused`, because it can hold chats. It is macOS only until the other systems have been checked.
  `docs/next-app-cleaners.md` describes the apps to add
  next; remove an app's section when its cleaner is built,
  `KnownCaches` (tool caches offered in the Add menu; a cache's `note` is shown when it is added and in the
  question before it alone is cleaned), `SystemFolders` (the OS's trash and
  cache folders that are safe to empty, offered by `SystemFoldersDialog`; keep browser caches
  and broad folders such as `~/Library/Caches` out of it; `blockedReason` tells a trash that
  macOS's privacy protection keeps from the app, by `EPERM`, from one without file permissions).
- `src/ui`: widgets. `MainWindow` holds a `GroupListView` over a `GroupModel` (several groups
  can be selected) beside a `FolderListView` over a `FolderModel`, which shows the selected
  groups' folders and is painted by `FolderDelegate`. Folders are dragged onto a group with
  the `GroupListView::folderMimeType` drag, which `FolderListView::startDrag` starts itself
  so that a Move drop never removes model rows. In manual order the same drag dropped within
  the folder list, and the `GroupListView::groupMimeType` drag within the group list, reorder
  the store (`Store::moveNextTo`, `moveGroupNextTo`); `ReorderDrop` finds the place and draws
  the style's drop indicator. "Clean all" and "Rescan all" act on the
  selected groups; Tools has the commands for every group. Cleaning several folders always goes
  through `CleanAllDialog`, a tree of groups, folders and items with check boxes, nothing checked
  at first, and Select all and Select none. Checking an item also checks the items inside it from
  another folder. `Monitor` has no way to clean every folder: the dialog's
  choice goes to `Monitor::cleanItems`, which deletes only the listed paths that the new scan still
  finds in `ScanResult::items`, so never an app's `Choice`. Keep it so: no command cleans several
  folders without letting the user choose. `FolderListView` derives from
  `CleanableListView`, which handles the Clean buttons and spinners of any model that answers
  `FolderModel`'s roles. `CleanDetailsDialog` has two tabs: Items, an `ItemsView` of the
  folder's last scan (Folder > Show what cleaning deletes, or a double click on the folder's
  row; Enter edits the folder), and Subfolders, a `SubfolderPanel` (Folder > Clean subfolders,
  only for a folder that `Folder::listsSubfolders`: every Matching folder, and a Whole or Watch
  folder with the setting `Folder::subfolders`, off by default, a check box in `FolderDialog` and
  `SystemFoldersDialog`), made when the tab is first shown; each menu opens its own tab. Its
  Clean button cleans the whole folder through `MainWindow::cleanFolder`, with the same
  question and `CleanChoice::method`, and is enabled under the same rule as the row's button
  (`CanCleanRole`). The dialog stays open and shows the rescan; a line
  above its buttons, with a spinner, says that the folder is being cleaned or scanned, and then
  what the cleaning did. `SubfolderPanel`
  lists a folder's first-level subfolders through `SubfolderModel`, which scans and cleans each
  one on its own thread pool, and asks `Monitor` to rescan the folder after each clean. In a
  Whole folder a clean deletes the subfolder itself, and `SubfolderModel::clean` checks
  `unsafeWholeReason` on the folder, not on the subfolder. For a Watch folder the dialog has the
  Subfolders tab alone, with sizes and nothing to clean.
  For a Whole folder the Items tab's `ItemsView` is in summary mode: the space and the
  number of items in large type, without the list, which can hold thousands of items.
  For an App folder the Items tab is a `FindingsView`, with a check box for each unused item and
  each choice, and the dialog's Clean button cleans what is checked. A `Finding::notice`, such as
  that Claude is running with a profile, is shown once above the list. `FolderDelegate` tags the
  row of an App folder "app" (`AppRole`) and shows on its right the space to choose
  (`ChoiceBytesRole`), always in the second line: the first says only what the Clean button frees.
  `ItemsDialog` shows an `ItemsView` alone, for a subfolder or the confirmation box (Show
  items, offered only for a Matching folder). `DetectDialog` runs `Scanner::detect` in the background and returns the
  chosen types. The tray menu and tooltip are rebuilt from `Monitor::summaryChanged`.
  `GroupModel` and `FolderModel` sort their own rows (`SortOrder`: manual, name, or space to
  clean), so row numbers from `idAt` and `rowOf` stay valid; a re-sort is a layout change that
  keeps the selection. View > Sort groups by / Sort folders by picks the order, kept in
  QSettings beside the window geometry, and Move up and down work only in manual order. The
  toolbar's two sort buttons open the same submenus; their icons are drawn in code on every
  platform (`Icons::sortGroupsIcon`, `sortFoldersIcon`).
  `UsagePanel`, in the toolbar right of the buttons, paints the space to clean in every
  folder in coral, plus in the folders in the warnings when that differs (in the clean level's
  `Icons::severityTextColor`, or the text colour without a warning), and in the selected groups
  when they are not all of them (in the text colour). Last comes the size of all Watch folders
  (`Monitor::watchedBytes`), when there are any. In a narrow toolbar it leaves out its last columns
  (`shownColumns`); without that, the toolbar hides the whole panel. `FreeSpaceDialog` (the Free space
  button) lists every disk that holds a monitored folder, with a check box that takes the disk
  out of the free space warning (`Settings::freeAlertOffDisks`); the status bar shows only the
  disks at a warning level, in the most serious level's colour. The UI shows only the
  space to clean, never a folder's total size, except for a Watch folder, which shows only its
  size (`WatchedBytesRole`). `Settings::cleanAlert` measures the space to clean, and
  `Folder::warnBytes` what `Monitor::measuredBytes` gives.
- Warnings: `Settings::cleanAlert` (space to clean in the folders in the warnings) and `freeAlert` (free space
  per disk) are each an `Alert` (`src/model/Alert.h`): three limits for the levels Low, Medium
  and High (0 turns a level off) and the level from which the tray notifies. Clean levels
  grow, free space levels shrink; `SettingsDialog` refuses levels out of order.
  `Monitor::warnings` gives each warning's level; a folder over its own `warnBytes` makes the
  clean level at least Low. A folder with `Folder::inWarnings` off (a check box in
  `FolderDialog`, on by default) counts in neither: `Monitor::warningCleanableBytes` leaves
  it out, the folder list tags its row "not in warnings" (`OutOfWarningsRole`; the tag is a switch, `CleanableListView::warningsTagClicked`, and a row that counts shows "in warnings" under the mouse) and does not
  colour it for its own limit. The tray icon shows the clean level as a circle at the bottom left
  and the free level as a triangle at the bottom right, in `Icons::severityColor`.
  `MainWindow::warningReasons` says why, one line per low disk, the total and each large
  folder; the tray menu lists them at its top and the tooltip repeats them. A
  notification comes when a level rises to the notify level or above while the window is
  hidden. A file without `cleanAlert` or `freeAlert` keeps a single old limit
  (`totalWarnBytes`, `freeWarnBytes`) as the Low level, except the old free space default.
- `UpdateNotifier` (`src/ui`, created in `main.cpp` so the GUI tests never touch the network)
  tells the user about a newer release: at most once a day while `Settings::checkForUpdates`
  is on, and from Help > Check for updates. It uses personal-ai-shared's `shared::update_check`
  (`FetchContent` at a tag in `CMakeLists.txt`; configuring needs the network once), which reads
  the `update.json` that `release.yml` attaches; its contract is `spec/update-check/` in that
  repository. The last check and a skipped version live in QSettings. `DAC_UPDATE_URL` points it
  at another URL or a local file; to try a local checkout of the module, configure with
  `-DFETCHCONTENT_SOURCE_DIR_PERSONAL_AI_SHARED=<folder>`. As in favdir.
- `src/platform`: `SingleInstance`.
- Libraries: `dac_core` (model and cleaning) and `dac_ui` (widgets), so tests can link them.
  `main.cpp` and `src/platform` belong only to the `dev-asset-cleaner` executable.
- `tests`: `tst_store`, `tst_scanner` (builds folder trees in a temporary folder and cleans
  them), `tst_mainwindow`, which drives the window on the offscreen platform,
  `tst_appcleaner`, which builds an app's data in a temporary folder and cleans it,
  `tst_updatenotifier`, which reads a local manifest through `DAC_UPDATE_URL`,
  `tst_windowplacement` and `tst_dialogscreens`, which place saved geometries and dialogs on
  made-up screens, and `tst_monitor`, which reads the disks through a reader that blocks
  (`Monitor::setVolumeReader`).

## Things to keep in mind

- Safety comes first. `Scanner::unsafeWholeReason` refuses a Whole folder on a drive root, the
  home folder and folders above it; `Monitor::clean` checks it. Nothing falls back to
  deleting everything: a Matching folder without types deletes nothing, and detection only
  makes Matching folders. `removeTree` never follows symbolic links or junctions. Cleaning
  scans again before it deletes, so it never deletes from an old result.
- A disk mounted below a folder is not part of it (`MountPoints`): scans leave out its files, and
  an item that holds one is sized but never deleted, by either method. macOS mounts the
  files of connected devices and running simulators in `~/Library/Developer/CoreDevice`. Any new walk over files needs the same check.
- Cleaning moves to the trash by default (`CleanMethod`). The UI picks the method when the
  cleaning starts, through `CleanChoice::method`: Delete when `Settings::deleteDirectly` is on
  or Shift is held, except during the Clean shortcuts (`ignoreShiftInShortcuts`). Items that
  `SystemFolders::isInTrash` places in a trash are always deleted, and a failed move never
  falls back to deleting. Tests that clean must use `CleanMethod::Delete` or set
  `deleteDirectly`, so that nothing reaches the real trash.
- A folder's `excludes` names first-level subfolders that `scan`, `scanWhole` and `detect`
  size but never match or delete, for every kind; `ExcludeDialog` edits them.
- Built-in types are code (`BuiltInTypes::all`), not data. Custom types are stored; a stored
  type with a built-in id is ignored. "All programming languages" is the union of the other
  built-in rules, and a test checks that.
- Missing JSON fields must keep old data loading: new fields need defaults in `fromJson` and
  `Store::load`. Sizes are stored as JSON numbers (doubles), exact up to 2^53 bytes.
- Sizes are file sizes in decimal units (`Format::bytes`), not disk blocks, except for Watch
  and App folders; hard links count once per link.
- The folder filter matches paths as well as names. Tests that filter must use text that
  cannot occur in a temporary folder name.
- Code that only one platform compiles goes in a file of its own behind one header:
  `<Thing>_win.cpp`, `<Thing>_mac.cpp` or `.mm`, and `<Thing>_none.cpp` for the rest
  (`_unix.cpp` when macOS and Linux share it), added by CMake's `if(WIN32)`/`if(APPLE)` source
  lists (`Desktop`, `Icons`, `ItemCheckStyle`, `SystemFolders`, `LoginItem`, `TrayIcon`).
  Shared files keep only `#ifdef`s that pick a value, so CI's `platforms` rules in `build.yml`
  can tell which platform a change affects; add a new platform file there if no pattern
  covers it.
- On macOS, Qt's `Ctrl` is the Command key and `Meta` is Control.
- The app icon is drawn in `src/ui/Icons.cpp`. `resources/dev-asset-cleaner.ico` and `.icns`
  are generated from it by the `make_icons` target and committed; regenerate them after
  changing the drawing. The tray's warning icon adds up to two badges to the same drawing
  (`Icons::trayBadges`, drawn by `TrayIcon::setIcon`). On macOS the drawing stays a monochrome
  template, tinted with the menu bar's text colour, and only the badges are in colour.
- `docs/screenshot-macos.png` and `docs/screenshot.png` (Windows) are drawn with made-up data
  by the `make_screenshot` target, through `Monitor::setResultForDisplay` and
  `setVolumesForDisplay`. Each is made on its own platform. The tool captures the real window
  with its title bar: with `PrintWindow` on Windows, and with ScreenCaptureKit on macOS
  (`tools/WindowCapture_mac.mm`; `screencapture -l` fails on macOS 27), which needs the Screen
  Recording permission. Claude Code's shell is refused that permission; run the tool from the
  Terminal panel.
- Qt 6.8 crashed on macOS 27 in two places, worked around as in favdir and kept with Qt 6.10.
  `TrayIcon` uses a native `NSStatusItem` instead of `QSystemTrayIcon` (fixed in Qt 6.12); its
  menu is rebuilt from the `QMenu` each time it opens. `Icons::toolIcon` draws the toolbar
  icons instead of using `QIcon::fromTheme` (not yet checked with Qt 6.10). Check both after
  upgrading Qt.
- The window keeps one geometry per monitor setup (`WindowPlacement`, QSettings
  `window/placements/<setup>` and `window/lastSetup`), restored on the first show, not at
  construction, and again on a show from hidden after the setup changed; a hidden window whose
  setup changed saves nothing, as Windows may have moved it. A setup never seen starts from the
  last one; settings from before read `window/geometry` once. `WindowPlacement::placed` keeps
  the rectangle on the screens there are. As in favdir.
- Hidden to the tray, the window keeps its `normalGeometry()` and maximised state, and
  `showAndFocus` sets them again (`returnToPlace`) if a screen is at the place: Windows pushes a
  hidden window onto the screens left when a monitor leaves and does not move it back when the
  monitor returns. Not `restoreGeometry()`, which picks the screen by its index in
  `QGuiApplication::screens()`. As in mirantepages.
- On macOS, hiding the window to the menu bar makes the app an accessory app (no Dock icon)
  and showing it makes it a regular app again, through `TrayIcon::setDockIconVisible`.
- "Start when I sign in" lives in the OS, not in the JSON file: the per-user Run key on
  Windows (the same value the installer writes) and `SMAppService.mainApp` on macOS
  (`LoginItem`).
- Dialogs run with `exec()` sit at AppKit's modal panel level, above other apps and the
  Screenshot controls, and Qt (6.8 to 6.10) leaves them there. `MacApp::attachModalDialogs`
  keeps each modal dialog at the normal level and attaches it to its owner window as a child
  window, as Mirante does, so it stays directly above that window.
- On Windows, a window hidden to the tray keeps its virtual desktop, so showing it from another
  desktop left it and its dialogs out of sight. `showAndFocus` moves the window to the current
  desktop (`WinDesktop::moveToCurrentDesktop` reads it from another app's window, or a probe
  window on an empty desktop), and `WinDesktop::keepDialogsWithOwner` moves each dialog that
  opens on another desktop to its owner's (`IVirtualDesktopManager`). `DialogScreens` centres
  a dialog on the screen that holds its window when Qt's record of that window's screen is
  stale, as after a monitor came on after sign-in. A tray click shows a
  window that is on another desktop instead of hiding it. On macOS,
  `MacApp::moveToActiveSpace` gives the window the move-to-active-Space behaviour instead, for
  2 s: left on it, a Dock click would move the window rather than go to its Space. As
  in favdir.
- Qt's macOS style (6.8 to 6.10) draws no usable check boxes in item views on macOS 27: at
  most a misplaced box on the first row. `ItemCheckStyle` replaces its
  `PE_IndicatorItemViewItemCheck` drawing, as in favdir; drawing after the style showed both. `ItemCheckStyle::apply`
  gives a view a style that paints them in code; use it on every view with checkable items.
- `site/` is the web page at https://rrgmc.github.io/dev-asset-cleaner/ (one static `index.html`).
  `pages.yml` publishes it on pushes to `master`, with `docs/screenshot*.png` copied in, so keep
  those names. To preview it, copy `site/` and the screenshots into one folder outside the tree
  and serve that over HTTP. Keep what it says in step with the README and `BuiltInTypes::all`.

## Packaging and releases

- `cmake --install` deploys the Qt runtime next to the app; the prefix must be absolute.
- `cpack -C Release` in a Windows build folder makes the NSIS setup, with the same patched
  NSIS template and finish page options as favdir. Configuring fails if the template's
  anchors change in a new CMake version.
- On macOS the bundle is `Dev Asset Cleaner.app`, from the executable's `OUTPUT_NAME`
  (`DAC_BUNDLE_NAME`); the target and the Windows executable keep the name
  `dev-asset-cleaner`. Quote paths to the bundle: the name has spaces. The data folder does not
  change with it, because `main.cpp` sets the application name.
- `cpack -C Release` in a macOS build folder makes the DragNDrop disk image. The install step
  signs the bundle after macdeployqt. `DAC_CODESIGN_IDENTITY` picks the identity: `-` (ad hoc,
  the default) or a Developer ID, which adds the hardened runtime and timestamp.
- `scripts/release-macos.sh <version> [--upload]` (bash) makes the notarised disk image, the
  same way as the sibling project dreame-control: the Developer ID Application identity found
  in the keychain (or `DAC_SIGN_IDENTITY`), and the shared notarytool keychain profile
  `mac-apps`, made from an App Store Connect API key (or the `DAC_NOTARY_KEY*` variables, which
  CI sets). It reads notarytool's JSON status, prints Apple's log on failure and retries
  stapling. The release job builds a temporary keychain from the `release` environment's secrets and exports
  those variables. That job holds secrets: keep its actions pinned to commits.
- `.github/workflows/build.yml` is tiered CI: a pull request builds and tests on Windows
  only, plus macOS when macOS's own files change (the `platforms` rule of its `changes` job) or
  the pull request has the label `ci:full`; pushes to `master`, the merge queue and release tags
  build both. A change to macOS-only blocks inside shared files (`Q_OS_MACOS`, `if(APPLE)`)
  needs `ci:full`. Documentation and the paths in the `changes` job's `ignore` build nothing;
  keep those rules in step with the tree. Its
  `changelog` job checks the `changelog.d/` fragments on pull requests. Its `ci` job passes
  when every other job passed or was skipped, and it is the only check that branch protection
  requires. Pull request runs are titled with the PR number. `release.yml` runs when a
  tag `vX.Y.Z` (or `vX.Y.Z-rc.N`, a prerelease built as `X.Y.Z`) is pushed: it runs
  `build.yml` on every platform, builds with that version (`-DDAC_VERSION`) the Windows setup
  and the macOS disk image, then publishes the GitHub release through personal-ai-rules'
  `release-publish.yml` with the version's `CHANGELOG.md` section as notes, both files, a
  `SHA256SUMS.txt` and `update.json` (keys `windows-x86_64` and `macos`, set in
  `update-assets`: renaming a file fails the release). An existing release gets its files
  replaced. The tag
  is the version; nothing in the tree is bumped for a release. Without `-DDAC_VERSION`,
  `CMakeLists.txt` takes the newest `vX.Y.Z` tag reachable from HEAD (0.0.0 without git or
  tags) and configures again when tags change. Help > About shows it.

## Public repository

The repository is public. Never commit local paths (drive letters, user folders, temp
folders) in code, docs or test data.
