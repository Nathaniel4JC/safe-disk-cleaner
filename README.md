<div align="center">

<img src="data/icons/hicolor/scalable/apps/io.github.cyb3rl00m.SafeDiskCleaner.svg" width="128" height="128" alt="Safe Disk Cleaner icon">

# Safe Disk Cleaner

**See where your disk space went — and understand what is safe to delete.**

A native **Cutefish Toolkit** (C++20 / CMake) remake of
[cyb3rl00m/safe-disk-cleaner](https://github.com/cyb3rl00m/safe-disk-cleaner), for the Cutefish desktop.

[![License: MIT](https://img.shields.io/badge/license-MIT-3584e4)](LICENSE)
![Platform](https://img.shields.io/badge/platform-Linux-555555?logo=linux&logoColor=white)
![Cutefish Toolkit](https://img.shields.io/badge/Cutefish-Toolkit-1a76ff)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599c)

[Install](#install) · [What it cleans](#what-it-cleans) · [How it keeps your system safe](#how-it-keeps-your-system-safe) · [Credits](#credits)

<br>

<img src="docs/screenshot.png" width="860" alt="Safe Disk Cleaner showing what could be freed, with a checkbox for each category">

</div>

<br>

Linux quietly keeps gigabytes you'll never need: old kernels, downloaded update files, old Snap
versions, Flatpak runtimes nothing uses anymore, years of picture previews for files you deleted
long ago. Most cleaners show you a wall of checkboxes and hope you know what they mean.

**Safe Disk Cleaner explains every single item** — what it is, why it grew, whether deleting it is
safe, and exactly which command will run — and then lets *you* decide.

## A Cutefish remake

This fork keeps the original app's behaviour, explanations and safety rules, but replaces the
Python / GTK 4 / libadwaita implementation with a native application built on the
[Cutefish Toolkit](https://github.com/cutefishos/cutefish-toolkit):

| | Original | This fork |
|---|---|---|
| Interface | Python + GTK 4 + libadwaita | C++20 + Cutefish Toolkit (`ui::Window`, `ScrollView`, `Label`, `TextArea`, `DialogWindow`, `Toast`…) |
| Core, scanners, helper rules | Python | C++20 static library (`safe-disk-cleaner-core`) |
| Root helper | Python script through `pkexec` | Native `safe-disk-cleaner-helper` binary through `pkexec` |
| Build | `install.sh` / `.deb` / AppImage | CMake + `install.sh` / `.deb` |
| Tests | `unittest` (safety + attack fuzzing) | CTest: core safety, parser, planning, helper fuzz tests + headless UI test with screenshots |

The original project and its author are credited below. The MIT licence is unchanged.

## Highlights

- **Explains everything in plain language.** Every category answers four questions: *What is it?
  Why does it get so big? Is it safe to delete? What will this app do?*
- **Safe by design.** Only items marked *Safe* are pre-selected. The kernel you're running and a
  fallback kernel are always kept. Nothing is deleted until you confirm.
- **Smarter, not just wider.** It reads every picture preview and removes only those whose file no
  longer exists. Previews of USB drives that aren't plugged in are kept.
- **Made for modern Linux.** Old Snap revisions and unused Flatpak runtimes — often several GB on
  Ubuntu — are first-class categories.
- **Locks apps that are running.** Firefox's cache can't be deleted while Firefox is open.
- **Stops the problem from coming back.** One click caps the journal size for good, or sets how
  many Snap versions are kept.
- **Shows real results.** After cleaning it reports how much free space your disks actually gained.
- **Nothing hidden.** The confirmation dialog shows the exact commands before anything runs.

## What it cleans

| Category | What it is | Label |
|---|---|---|
| **Old kernels** | Previous Linux kernels left behind by updates | Safe |
| **Downloaded update files** | Package files APT / DNF / pacman / zypper kept after installing | Safe |
| **Packages no longer needed** | Dependencies nothing uses anymore | Usually safe |
| **Old Snap versions** | Disabled revisions kept only for `snap revert` | Safe |
| **Unused Flatpak runtimes** | Runtimes no installed app needs | Safe |
| **System journal** | Old entries of the system log — shrink it and cap it permanently | Safe |
| **Crash reports & core dumps** | Memory snapshots of crashed programs | Safe |
| **Old log files** | Rotated copies like `syslog.1` and `kern.log.2.gz` | Safe |
| **Picture previews** | Thumbnails — especially of files that no longer exist | Safe |
| **App caches in your home** | Every folder in `~/.cache`, each explained on its own | Per folder |
| **Flatpak & Snap app caches** | Caches of sandboxed apps | Usually safe |
| **Trash** | Every item with its original location and deletion date | Review first |

**What the labels mean**

- **Safe** — nothing you need is lost; it is recreated or re-downloaded if it's ever needed again.
- **Usually safe** — nothing personal is lost, but something is slower or re-downloaded once.
- **Review first** — could contain something you still want. Look through the list first.

## Install

### From source into `/usr/local` (Cutefish / any distro with the toolkit)

Requirements: a C++20 compiler, CMake 3.16+, `pkexec` (polkit) and the Cutefish Toolkit
(`CutefishToolkit` CMake package, `cutefish-toolkit` on Cutefish).

```bash
git clone https://github.com/Nathaniel4JC/safe-disk-cleaner.git
cd safe-disk-cleaner
sudo bash install.sh
```

`install.sh` builds with CMake in `build-install/`, installs the app, the root helper, the desktop
file, icons and polkit policy, and removes the build folder afterwards. Use
`sudo PREFIX=/opt/safe-disk-cleaner bash install.sh` for another prefix.

Manual build:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build --prefix /usr
```

### Debian package

On a Cutefish/Debian system with the toolkit installed:

```bash
bash packaging/build-deb.sh        # → dist/safe-disk-cleaner_<version>_<arch>.deb
```

### Try it without installing

```bash
cmake -S . -B build && cmake --build build
./build/safe-disk-cleaner            # open the app
./build/safe-disk-cleaner --report   # read-only report in the terminal
```

### Uninstall

```bash
sudo apt remove safe-disk-cleaner     # if you installed the .deb
sudo bash uninstall.sh                # if you used install.sh
```

## How to use it

1. **Tick** what you want to remove — a whole category on the Overview, or single items inside it.
2. **Click a row** to read what it is and why it's safe.
3. **Press “Clean Selected…”**, read the summary (and the exact commands), and confirm.

You'll be asked for your password once if anything system-wide is selected.

## How it keeps your system safe

All system-level work goes through the separate `safe-disk-cleaner-helper` binary started with
`pkexec`. The helper **does not trust the app** — it re-checks everything against the system's
current state before acting:

| Rule | Why it matters |
|---|---|
| The running kernel, the newest kernel and any kernel on hold are never removed; at least two always stay | You can always boot |
| Packages are removed only if APT's dry run removes **nothing** beyond your selection | No surprise removals |
| Orphaned packages are *removed*, not purged | Config files you edited in `/etc` are kept |
| Snap revisions are removed only if snapd still reports them as disabled | The version you use is never touched |
| Flatpak runtimes are removed only if Flatpak itself — checked as *you* — reports them unused | Your apps keep their runtimes |
| Files are deleted only inside `/var/crash`, `/var/lib/systemd/coredump` and `/var/log`, walked with `O_NOFOLLOW` | Symlinks can't redirect a delete |
| Log files written in the last hour are never deleted | Logs in use stay intact |
| Every value (journal sizes, package names, refs…) is checked against a whitelist | Garbage input is refused |

In your home folder, deletions stay inside the folder each item belongs to and never follow symlinks.

The test suite includes **attack tests** that fuzz the helper's operation loop with hostile requests
(`/etc/passwd`, `../` tricks, symlinks, fake package names) and check that nothing outside the
whitelist is ever deleted or run.

## Supported systems

Built for systems that ship the Cutefish Toolkit (developed against **Cutefish 1.0**). The system
cleanup categories apply to systemd-based distributions in general: Ubuntu/Debian (APT, Snap,
Flatpak), Fedora (DNF, Flatpak), Arch (pacman, Flatpak) and openSUSE (zypper, Flatpak). Categories
that don't apply to your system — for example *Old Snap versions* where Snap isn't installed — are
shown as *Not needed on this system*.

## FAQ

<details>
<summary><b>Can it delete my personal files?</b></summary>

No. It never touches your documents, photos, music, downloads or projects. The only things it removes
from your home folder are caches, picture previews and — only if you tick them — items already in your
Trash.
</details>

<details>
<summary><b>Why does it ask for my password?</b></summary>

Kernels, package caches, Snap versions and system logs belong to the system. Removing them needs
administrator rights. The app asks once per clean, through the normal system password prompt.
</details>

<details>
<summary><b>Does it run in the background or clean automatically?</b></summary>

No. It does nothing until you open it, and deletes nothing until you press *Clean Selected…* and
confirm.
</details>

<details>
<summary><b>I'm troubleshooting a crash. What should I keep?</b></summary>

Leave *System journal* and *Crash reports & core dumps* unticked until the problem is solved — that's
where the evidence is.
</details>

<details>
<summary><b>A folder in ~/.cache says it's unknown. Is it safe?</b></summary>

Unknown folders are marked *Usually safe* and are never pre-selected. If you know what one is,
[tell us](../../issues/new?template=cache_folder.yml) and it will get a proper explanation.
</details>

## Credits

Safe Disk Cleaner is a collaboration between a human developer and an AI assistant.

| | |
|---|---|
| **[cyb3rl00m](https://github.com/cyb3rl00m)** — creator & maintainer of the original app | Came up with the idea and the goal, designed the explanations and safety rules, tested every version on real hardware and kept the project going. |
| **[Claude](https://claude.ai)** by Anthropic — AI pair programmer | Helped cyb3rl00m debug the original Python/GTK code and performed safety checks. |
| **Cutefish Toolkit remake** | Native C++20 port of the app, core, helper and tests, made with the [Cutefish Toolkit](https://github.com/cutefishos/cutefish-toolkit) for Cutefish. |

## Contributing

Bug reports, ideas and pull requests are very welcome — see [CONTRIBUTING.md](CONTRIBUTING.md).
Found a security problem? Please see [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE) © 2026 cyb3rl00m — Cutefish Toolkit remake in this fork as well, under the same licence.
