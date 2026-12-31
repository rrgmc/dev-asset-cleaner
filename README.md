# Dev Asset Cleaner

Programming tools leave large folders behind: Rust's `target`, `node_modules`, CMake build
folders, package caches. Dev Asset Cleaner keeps track of how much space they take and frees it
with one click. It runs on Windows and macOS.

Website and downloads: <https://rrgmc.github.io/dev-asset-cleaner/>

![The Dev Asset Cleaner window on macOS](docs/screenshot-macos.png)

![The Dev Asset Cleaner window on Windows](docs/screenshot.png)

## Install

Download the latest version from the
[releases page](https://github.com/rrgmc/dev-asset-cleaner/releases):

- **Windows:** run `dev-asset-cleaner-<version>-win64.exe`. On its last page, the setup can
  start the app when you sign in.
- **macOS:** open `dev-asset-cleaner-<version>-macos.dmg` and drag the app onto the
  Applications folder.

## Getting started

1. Click **Add** and choose what to watch:
   - **Matching folders** for a folder of projects. The app searches it, shows which kinds of
     project it found and how much each would free, and adds the folder with the ones you keep.
   - **Folder** for a folder whose whole contents can go, such as a cache or a downloads folder.
   - **Watch-only folder** for a folder to keep an eye on and never clean, such as disk images or
     an app's data.
   - A tool cache it found on this computer, such as the npm, Go, uv or Gradle cache, or the browsers
     that Playwright and Puppeteer downloaded.
   - **Apps** for apps on this computer whose data the app understands, today Android
     emulators, Claude, Docker, Gradle, npx, Node.js versions, Rust toolchains, VS Code and Xcode on macOS. It lists the ones it finds and what each could free.
   - **Add system folders** for the Recycle Bin or Trash and other system caches that are safe
     to empty.
2. Each row shows how much space cleaning would free, or how much a watch-only folder uses. Click its **Clean** button.
3. The app asks first, and **Show items** lists what will be removed.

To clean several folders at once, use **Clean everything** in the Tools menu or the tray menu, or
**Clean the selected groups**. The app lists every item it could remove, with nothing checked.
Check what should go, or start from **Select all** and uncheck what you want to keep.

Close the window and the app keeps running in the system tray (the menu bar on macOS). It
scans your folders again every 30 minutes.

## What gets deleted

Each folder is one of four kinds, chosen when you add it. A whole folder can become watch only
later, and the other way round, under **Kind** in the folder's settings.

- **Matching folders:** only the build outputs and dependencies of the projects inside are
  deleted, at any depth. Your source files stay.
- **Whole folder:** everything inside is deleted, but the folder itself stays. The app refuses
  to do this to a drive's root, your home folder or any folder above it.
- **Watch only:** nothing is ever deleted. The row shows the space the folder takes on the disk
  and has no Clean button, and **Clean everything** leaves the folder alone. The toolbar shows the
  size of all watch-only folders together. In a narrow window, only the status bar has room for it.
- **App:** only what the app no longer needs is deleted, see [Apps](#apps).

To keep a project untouched, add it to the folder's **excludes** in the folder's settings.

Cleaning moves items to the trash (the Recycle Bin on Windows), so you can undo it. The space
is freed when you empty the trash. To delete at once, hold Shift when you click Clean, or turn
on **Cleaning deletes directly** in Settings.

### Recognised projects

- Rust
- C and C++ (CMake)
- JavaScript and TypeScript
- Python
- Java and Kotlin (Gradle, Maven)
- .NET
- Go
- Swift
- Dart and Flutter
- Zig
- Haskell

Only build outputs and dependencies inside a project are deleted, so a `target` folder outside
a Rust project is left alone. To add your own rules, open **Tools > Cleaner types**.

### Apps

An app such as Xcode mixes data that is in use with data that nothing needs any more. For an app,
Dev Asset Cleaner checks each item and says why it can go or must stay. The list tags its row "app",
because cleaning never deletes the whole folder shown there:

- **Unused:** nothing uses it any more. The Clean button deletes these.
- **Your choice:** probably not needed, but the app cannot be sure. Double-click the row, check the
  items you want to delete, and click **Clean** there. The row shows how much space these take, below the space to clean.
- **Kept:** in use, or not understood. These are never deleted.

**Android emulators** (macOS): the snapshots of your virtual devices are your choice. The emulator saves
one when it closes, to start faster, and each can take several GB. Without it the next start is
slower. Installed apps and saved data stay, but open apps and changes not saved yet are lost. A device
not used for 30 days is your choice as a whole, with its apps and data. What is left of a deleted
device is unused after 30 days. A running device is kept. The Android SDK is not looked at.

**Claude** (macOS): the desktop app's web caches are unused, in every profile it finds, such as those of
several accounts. The Cowork virtual machine is kept in a profile with Cowork sessions, and your choice
in the others. Claude downloads it again when it needs it. Quit Claude first: everything in the profile
of a running Claude is kept, and a line above the items names that profile. Conversations, settings and
Claude Code's history are never listed.

**Docker** (macOS): the build cache, images that no container uses, and containers stopped more than 30
days ago are your choice. Docker Desktop has to run, because everything is inside its disk image. Docker
itself deletes the items, so they never go to the trash: a container goes for good with the files written
in it. You can download or build most images again. An image's size leaves out what it shares with other
images. Volumes are shown, but never deleted. Only Docker Desktop on this computer is looked at.

**Gradle** (macOS): the archive of a JDK (a Java version) that Gradle downloaded is unused after 30 days,
because Gradle needs it only to install the JDK. JDKs and Gradle versions not used for 30 days are your
choice, the caches of each version, too. Gradle downloads or makes them again when a project needs them.
A version that is running is kept. What the versions share, such as the dependencies of your projects,
is not looked at: to empty that, add the Gradle cache as a tool cache. Only Gradle's usual folder,
`~/.gradle`, is read.

**npx** (macOS): packages that you or your tools ran with `npx` and that were not used for 30 days are
unused. npm never deletes them, but `npx` downloads them again when you run them. A package that is
running, such as an MCP server, is kept, however long ago it started. The date of the last use comes from
npm's download cache, so a package also counts as used when npm asked for it for another reason. After
you empty that cache, packages can be kept for up to 30 days more. If you added `~/.npm/_npx` as a folder
before, remove that one, because its **Clean** button deletes every package, also those that are running.
Only npm's usual folder, `~/.npm`, is read.

**Node.js versions** (macOS): what nvm downloaded for versions that are installed already is unused.
Versions that were not used for 30 days are your choice, about 200 MB each. The programs you installed for
a version with `npm install -g` go with it, and the app names them. The default version is kept. Only nvm's
usual folder, `~/.nvm`, is read.

**Rust toolchains** (macOS): the Rust versions that rustup installed and that were not used for 30 days
are your choice. Each takes 1 to 2 GB. The default toolchain and one that rustup has set for a folder are
kept. rustup deletes them, so they never go to the trash, but it can download them again when a project
asks for one. A folder set with `RUSTUP_HOME` is not read.

**VS Code** (macOS): its caches, removed extensions that are still on the disk, and installations of
extensions that did not finish within 30 days are unused. VS Code also stores data for each project you
open, such as indexes and chats, and never deletes it. What it stored for projects that no longer exist
is your choice, because the chats go with it. A project on another computer or on a disk that is not
connected is kept. Quit VS Code first: everything is kept while it runs. Settings, the local file
history and files not saved yet are never listed.

**Xcode** (macOS): the derived data of projects that no longer exist is unused. Projects not used for
30 days, data that does not say which project it is for, and Xcode's shared caches are your choice. A
project on a disk that is not connected is kept. A derived data location set in Xcode's settings is
not read.

Simulators and simulator runtimes not used for 30 days are your choice. One that is running, or a
runtime that a simulator in use needs, is kept. Xcode's own tool deletes them, so they never go to the
trash: a simulator goes for good with the apps and data in it. Xcode can download a runtime again.

Device support files and archives are always your choice. Device support files are debug symbols that
Xcode copies from a device, several GB for each system version. Xcode copies them again when you connect
a device with that version. An archive is an app as you sent it to the App Store or to testers. Without
it, crash reports of that version cannot be read, and it cannot be made again exactly. An archive
location set in Xcode's settings is not read.

## More features

- **Groups.** Sort your folders into groups, shown on the left. Drag a folder onto a group to
  move it. Select several groups to see and clean their folders together.
- **See what goes.** Double-click a folder, or choose **Folder > Show what cleaning deletes**,
  to list the items from its last scan. For a folder that is emptied whole, it shows only the
  space and the number of items. The window's **Clean** button cleans the folder and then shows
  what is left.
- **One project at a time.** **Folder > Clean subfolders** lists each project in a folder of
  projects, with its own Clean button.
- **One subfolder at a time.** For a whole folder, such as a cache with one folder per app, turn
  on **Show and clean subfolders one by one** in its settings, or when you add it. **Clean
  subfolders** then lists each folder directly inside, with its own Clean button. For a
  watch-only folder, **Show the size of each subfolder** adds the same list with sizes only. Both
  are off at first.
- **Warnings.** Two warnings watch the space to clean in all folders and the free space on each
  disk. Each has three levels, Low, Medium and High, shown in yellow, orange and red. Set where
  each level starts, and the level from which you get a notification, in Settings. The tray
  icon shows the space to clean as a circle on the left and free space as a triangle on the
  right, in the colour of the level, and its menu lists the reasons at the top. A folder can
  also have its own limit: on its space to clean, or on its size when it is watch-only. To leave a folder out of the warnings, point at its row and
  click the tag **in warnings** beside its name, or clear **Folder > Include in warnings**. The tag
  then says "not in warnings", and a click on it puts the folder back. The toolbar adds
  the space to clean in the folders that count. **Free space** shows
  the free space on each disk; uncheck a disk there to leave it out of the warning.
- **Sorting.** Order groups and folders by name, by space to clean, or in your own order by
  dragging them.
- **Start when I sign in.** Turn it on in Settings (macOS 13 and later). The app then starts
  hidden in the tray.
- **New versions.** Once a day the app checks for a newer release and offers to download it.
  Turn it off in Settings, or check now with **Help > Check for updates**.

## Good to know

- macOS blocks the app from reading the Trash. The list and **Add system folders** say so; empty the
  Trash in Finder instead. Only Full Disk Access lifts the block, and it gives the app access to
  all your data.
- An item that cannot be moved to the trash, for example on a network drive, is left in place
  and reported.
- Your groups, folders and settings are saved in
  `%APPDATA%\dev-asset-cleaner\dev-asset-cleaner\dev-asset-cleaner.json` on Windows and
  `~/Library/Application Support/dev-asset-cleaner/dev-asset-cleaner/dev-asset-cleaner.json`
  on macOS.
- The update check keeps the time of the last check and a skipped version with the window
  position (the registry on Windows, `~/Library/Preferences` on macOS). It fetches
  `https://github.com/rrgmc/dev-asset-cleaner/releases/latest/download/update.json`, which each
  release attaches, and sends nothing about you.

## Building from source

See [BUILDING.md](BUILDING.md).

## License

Dev Asset Cleaner is released under the [MIT License](LICENSE).

## Author

Rangel Reale (realerangel@gmail.com)
