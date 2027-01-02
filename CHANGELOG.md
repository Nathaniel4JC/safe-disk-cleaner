# Changelog

## 2.0.1 — 2027-01-02

- **Fixed: administrator tasks were skipped with "The privileged helper is not installed"** when the
  app had been installed with `install.sh` or the `.deb`. The installed helper path was only compiled
  into the executable, while the lookup code lives in the core library, so the app only found a helper
  sitting next to the binary (as in the build folder). The path is now compiled into the core library
  too, and the lookup also checks `<prefix>/libexec/safe-disk-cleaner-helper` next to the installed
  `<prefix>/bin/safe-disk-cleaner` and `/usr/libexec/safe-disk-cleaner-helper`.
- Rebuilt release package: `dist/safe-disk-cleaner_2.0.1_amd64.deb`.

## 2.0.0 — 2026-12-30 (Cutefish Toolkit remake)

- **Native C++20 rewrite with the [Cutefish Toolkit](https://github.com/cutefishos/cutefish-toolkit).**
  The window, sidebar, category pages, explanation cards, item rows, choice/setting drop-downs,
  confirmation dialog, progress log and toasts are drawn by the Cutefish Toolkit instead of
  Python + GTK 4 + libadwaita.
- **Cutefish-native window layout**, following Cutefish Settings and Files: a full-height frosted
  sidebar with the window controls at its top left, grouped navigation with monochrome line icons
  ("System" and "Personal"), a draggable sidebar divider, a refresh button in the sidebar's top-right
  corner, the page title and back button in the content header, and `HeaderBackdrop` blur over
  scrolled pages.
- **The bottom bar floats** as a glass bar inside the main content area only, with a shadow and
  blurred backdrop, like Cutefish's player bar.
- **About moved to the application menu** ("About Safe Disk Cleaner") next to the desktop's Hide and
  Quit entries, as in Cutefish Files; the About panel shows this fork's name, version and repository
  link (`https://github.com/Nathaniel4JC/safe-disk-cleaner`).
- **All twelve categories and their explanations are kept**: old kernels, downloaded update files,
  packages no longer needed, old Snap versions, unused Flatpak runtimes, system journal, crash reports
  and core dumps, old log files, picture previews, app caches in your home, Flatpak/Snap app caches and
  Trash. Every entry still has its own risk label and "What is it? / Why does it get so big? /
  Is it safe to delete? / What will this app do?" cards.
- **The root helper is a native binary** (`safe-disk-cleaner-helper`, started via `pkexec`). It keeps
  all re-validation rules: running/newest/held kernels are never removed, APT/pacman dry runs must
  match the selection exactly, Snap revisions must still be disabled, Flatpak checks unused runtimes
  as the invoking user, files are only deleted inside `/var/crash`, `/var/lib/systemd/coredump` and
  `/var/log` with `O_NOFOLLOW`, and live logs are skipped.
- **Same safety rules for your home folder**: deletions stay inside each item's folder, never follow
  symlinks, lock caches of running apps, keep previews of files on unplugged drives and only select
  *Safe* items by default.
- **Tests**: the safety, parser, kernel, planning, helper-attack fuzz tests and the thumbnail, journal
  and cache-locking tests were ported to CTest. A new headless Cutefish Toolkit UI test drives clicks,
  dialogs and a real user-side clean, and saves screenshots of every screen.
- **Command line**: `safe-disk-cleaner --report`, `--version` and `--help` keep working.
- Build system is now CMake; `install.sh`, `uninstall.sh` and `packaging/build-deb.sh` build the
  native app. AppImage and upstream CI packaging scripts were removed from this fork.

Older releases below are from the original project by [cyb3rl00m](https://github.com/cyb3rl00m).

## 1.1.3 — 2026-11-05

Thanks again to @Kayxue for testing 1.1.2 and for both reports
([#7](https://github.com/cyb3rl00m/safe-disk-cleaner/issues/7), [#8](https://github.com/cyb3rl00m/safe-disk-cleaner/issues/8)).

- **Fixed (Arch and other pacman systems): "Packages no longer needed" could never be removed.**
  The safety dry run combined two pacman options that pacman doesn't allow together
  (`--nosave` and `--print`), so it always failed and nothing was removed.
- Unneeded packages are now removed with `pacman -R` instead of `pacman -Rn`: config files you
  changed are kept as `.pacsave` backups, the same way APT keeps them.
- **Fixed: the app icon was missing in the About window** when running the AppImage, or when installed
  with `install.sh` into a custom `PREFIX`. The app now also looks for its icon next to itself.
- A PNG version of the icon is now included as well, for systems that can't display SVG icons.

## 1.1.2 — 2026-11-03

Thanks to @Kayxue for the report ([#7](https://github.com/cyb3rl00m/safe-disk-cleaner/issues/7)).

- **Fixed: unused Flatpak runtimes installed system-wide could not be removed** ("Flatpak could not list
  unused runtimes"), on every distribution. Before removing anything, the app asks Flatpak again which
  runtimes are unused. Flatpak answers that question with exit code 1 whenever there *is* something
  unused, and the app wrongly treated that as an error. Real errors are still refused, now with
  Flatpak's own message.
- **pacman (Arch):** when pacman's safety dry run fails, the message now includes pacman's own reason
  instead of an empty "pacman would remove more than selected:". Packages are still never removed
  unless the dry run succeeds and matches your selection exactly.
- **ARM:** the AppImage is now also built for 64-bit ARM (`aarch64`) — thanks to @steals
  ([#4](https://github.com/cyb3rl00m/safe-disk-cleaner/issues/4)).
- Tests now use Flatpak's real exit codes and pacman's real error output.

## 1.1.1 — 2026-10-19

Thanks to @dmaglio for the precise report and analysis ([#3](https://github.com/cyb3rl00m/safe-disk-cleaner/issues/3)).

- **Fixed:** titles containing `&` — "Crash reports & core dumps", "Flatpak & Snap app caches" — were
  rejected as broken markup and not shown, with a GTK warning in the terminal. The same could happen
  to items with `&` or `<` in their name, such as a file in the Trash called "Tom & Jerry.mp4", and to
  error messages in notifications. All rows and notifications now show their text literally.
- A test makes sure every row and notification is created the safe way from now on.

## 1.1.0 — 2026-10-18

- **AppImage:** a single ~1 MB file that runs on any distribution with GTK 4 and libadwaita —
  no installation needed. AppImage managers (Gear Lever, AppImageUpdate) can update it automatically.
- If GTK 4 or libadwaita are missing, the AppImage shows a window with the exact install command
  for your distribution instead of failing silently.
- The root helper no longer writes `.pyc` files when run from the source folder.

## 1.0.1 — 2026-10-17

Thanks to @fastrizwaan for reporting both of these ([#1](https://github.com/cyb3rl00m/safe-disk-cleaner/issues/1)).

- **Back button:** a "←" button in the header returns from a category to the Overview.
  Alt+← and the mouse's back button work too.
- **`install.sh` now installs into `/usr/local`** instead of `/usr`, which belongs to the package
  manager. An existing install in `/usr` from version 1.0.0 is moved automatically. Choose another
  place with `sudo PREFIX=… bash install.sh`. `uninstall.sh` cleans up both locations.
- `install.sh` refuses to run when the `.deb` is installed, so the two can't get mixed up.
- The `.deb` package still installs into `/usr`, as packages should.

## 1.0.0 — 2026-10-16

First release.

- 12 categories: old kernels, package download cache, orphaned packages, old Snap revisions,
  unused Flatpak runtimes, system journal, crash reports & core dumps, rotated logs, picture
  previews, ~/.cache folders, Flatpak/Snap app caches, Trash.
- Plain-language explanation for every category and every known cache folder.
- Root helper through pkexec that re-validates every operation.
- Permanent journal size limit and Snap `refresh.retain` setting.
- `--report` mode for the terminal.
- Arch: `install.sh` also installs `pacman-contrib` (needed to clean the pacman cache safely).
- `.deb` package (`packaging/build-deb.sh`), built and attached to GitHub releases automatically.
- Overview: a checkbox for every category (with a “partly selected” state), live “Selected to clean”
  total, a 3-step how-to, and clearer “all selected / not selected” labels in the sidebar.
- Safety audit: kernels on hold are always kept; orphaned packages are removed (not purged) so
  edited configs survive; Flatpak "unused" re-check runs as the real user; logs written in the
  last hour are never touched; the root helper rejects malformed requests cleanly. Attack test
  suite added.
