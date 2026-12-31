# Changelog

All notable changes to this project are documented in this file. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [1.13.0] - 2026-12-31

### Added

- **Add > Apps** also finds Gradle on macOS. It cleans the archives of JDKs that Gradle downloaded and installed more than 30 days ago. JDKs and Gradle versions that were not used for 30 days are listed for you to choose from. A running version is kept, and so are the downloaded dependencies of your projects.
- **Add > Apps** also finds npx on macOS. It cleans the packages that `npx` downloaded and that were not used for 30 days. A package that is running, such as an MCP server, is kept.
- In the folder list, click the tag beside a folder's name to take the folder out of the warnings or put it back. Point at a row to see the tag **in warnings**. **Folder > Include in warnings** and the right-click menu do the same.
- The toolbar and the status bar show the size of all watch-only folders together, under **Watch only**.

### Changed

- In the folder list, the space to choose from in an app is always below the space to clean, so the two no longer look alike. "Nothing to clean" is dimmed.

### Fixed

- In a narrow window, the toolbar leaves out its last sizes instead of hiding all of them.

## [1.12.0] - 2026-12-31

### Added

- **Add a tool cache** also offers the uv cache and the browsers that Playwright and Puppeteer downloaded. The app says what to know about each when you add it and before you clean it: you have to download the browsers again yourself, and uv must not be running.
- **Add > Apps** also finds Node.js versions on macOS. It cleans what nvm downloaded for versions that are installed already, and lists the versions that were not used for 30 days, about 200 MB each, for you to choose from.
- **Add > Apps** also finds Rust toolchains on macOS. It lists the Rust versions that rustup installed and that were not used for 30 days, 1 to 2 GB each, for you to choose from. rustup deletes them for good and can download them again.
- **Add > Apps** also finds VS Code on macOS. Its caches and what is left of removed extensions are cleaned. What it stored for projects that no longer exist is listed for you to choose from. Everything is kept while VS Code runs.
- Xcode in **Add > Apps** also lists device support files, which can take several GB for each system version of your devices, and archives, for you to choose from. If you added Xcode before, turn on the two new parts in its settings.

### Changed

- **Clean everything** and **Clean the selected groups** start with nothing checked, so only what you check goes.
- The row of an app such as Xcode shows on its right how much space you can choose to clean.

## [1.11.0] - 2026-12-31

### Added

- **Add > Apps** also finds Android emulators on macOS. It lists the snapshots of your virtual devices, which can take several GB each, and devices not used for 30 days, for you to choose from. What is left of deleted devices is cleaned, and running devices are kept.
- Apps such as Xcode and Claude have the tag "app" in the folder list, so they are not mistaken for folders.
- **Add > Apps** also finds Docker Desktop on macOS. It lists the build cache, images that no container uses and containers stopped more than 30 days ago, for you to choose from. Volumes are never deleted. Docker has to run.
- The list of what cleaning deletes says at its top which Claude profiles are kept because Claude is running with them.

### Changed

- **Clean everything** and **Clean the selected groups** now list every item they would remove, each with a check box, so you can choose what goes. **Select all** and **Select none** check or uncheck the whole list.

### Fixed

- The dialog that shows what cleaning deletes says when a cleaning is running, and then what it did.

## [1.10.0] - 2026-12-31

### Added

- **Add > Apps** finds apps on this computer whose data can be cleaned item by item. The first is Xcode, on macOS: derived data of projects that no longer exist is cleaned, and data of projects not used for 30 days is listed for you to choose from.
- **Add > Apps** also finds the Claude desktop app on macOS. It cleans the web caches of every profile, and lists the Cowork virtual machine of profiles without Cowork sessions for you to choose. A profile that Claude is running with is left alone.
- The Xcode entry in **Add > Apps** also lists simulators and simulator runtimes not used for 30 days, for you to choose from. Xcode's own tool deletes them for good, and the ones in use are kept. If you added Xcode before, turn the new parts on in its **Edit** dialog.

### Changed

- On macOS a click on the Dock icon and Cmd+Tab go to the desktop that the window is on, as for other apps. The menu bar icon still brings the window to the desktop you are on.

### Fixed

- Cleaning never deletes files on a disk that is mounted inside a folder, such as a connected iPhone or iPad in `~/Library/Developer`, and the sizes no longer count them.

## [1.9.0] - 2026-12-28

### Added

- A whole folder can become watch only, and the other way round, under **Kind** in the folder's
  settings.
- Whole folders, system folders included, can list their subfolders with a Clean button for each, such
  as a cache with one folder per app. Turn on **Show and clean subfolders one by one** when you add
  the folder or in its settings.
- Watch-only folders can show the size of each subfolder. Turn on **Show the size of each
  subfolder** in the folder's settings.

### Changed

- On macOS, a Trash that the app is not allowed to read is now shown as blocked by macOS, in the folder
  list and in **Add system folders**, instead of "The folder cannot be read". Point at the folder to
  see why.

### Fixed

- The list of subfolders is updated after the whole folder is cleaned from the same window.

## [1.8.0] - 2026-12-28

### Added

- Folders can be added as watch-only (**Add > Watch-only folder**). The app shows how much space the
  folder takes on the disk and can warn when it grows past a limit, and never deletes anything in
  it.

### Fixed

- The totals and the Clean buttons update as soon as a scan or a cleaning ends, also when a disk is
  slow to answer.

## [1.7.1] - 2026-12-21

### Fixed

- A slow disk, such as a network drive that sleeps, no longer freezes the window while the app reads the free space of the disks.

## [1.7.0] - 2026-12-21

### Fixed

- The window opens where it was on the monitors connected now: it keeps one place for each monitor setup, instead of opening on another monitor after one was switched away by a KVM or HDMI switch, or woke late at sign-in.
- Dialogs open on the monitor that holds the window, also when a monitor came on after the app started.
- The Settings dialog is tall enough for its wrapped hints, so its buttons are no longer cut off.
- The window, shown again from the tray, returns to its own monitor after that monitor was switched off or taken by a KVM switch while the window was hidden, instead of showing on another one.

## [1.6.1] - 2026-12-16

### Added

- Test mode: `dev-asset-cleaner --data <folder>` runs a copy beside the installed app, with its
  own data and settings in that folder, "test" and the folder in its title and tray, and no
  change to starting at sign-in.

## [1.6.0] - 2026-12-16

### Added

- The app tells you when a newer version is released, at most once a day, and offers to
  download it. Turn it off in Settings, or check now with Help > Check for updates.

## [1.5.0] - 2026-11-26

### Changed

- On macOS, the menu bar icon stays black and white when there is a warning: only the warning
  badges are in colour.

## [1.4.0] - 2026-11-26

### Changed

- The warnings in the tray menu and tooltip show the current amount beside the limit it passed:
  the space to clean in all folders, in each large folder, and the free space on each low disk.
- On macOS the folder filter sits above the folder list, as on Windows, so the toolbar fits in
  a normal window width.

### Fixed

- Showing the window from another virtual desktop (Windows) or Space (macOS) brings it and its
  dialogs to the current one, instead of leaving them out of sight. On Windows, a tray click
  shows a window that is on another desktop instead of hiding it.

[Unreleased]: https://github.com/rrgmc/dev-asset-cleaner/compare/v1.5.0...HEAD
[1.5.0]: https://github.com/rrgmc/dev-asset-cleaner/compare/v1.4.0...v1.5.0
[1.4.0]: https://github.com/rrgmc/dev-asset-cleaner/compare/v1.3.0...v1.4.0
