# Contributing

Thanks for wanting to help! Contributions of any size are welcome — from a one-line description of
a cache folder to support for a new distribution.

This fork is a native **Cutefish Toolkit** rewrite whose behaviour and safety rules follow the
original [cyb3rl00m/safe-disk-cleaner](https://github.com/cyb3rl00m/safe-disk-cleaner).

## Easiest way to help: explain a cache folder

Folders in `~/.cache` that the app doesn't recognise are shown as "Usually safe" and are never
pre-selected. If you know what one of them is, either
[open an issue](../../issues/new?template=cache_folder.yml) or add one entry to
[`src/core/cache_info.cpp`](src/core/cache_info.cpp):

```cpp
{"folder-name", {"Friendly name", "What is stored there and what happens if it is deleted.", Risk::Safe,
                 {"process-name"}}},
```

The risk is `Risk::Safe`, `Risk::Caution` (usually safe) or `Risk::Review` (review first). The last
part lists process names: while one of them is running, the folder is locked so it can't be deleted
mid-use.

## Running from source

Requirements: a C++20 compiler, CMake 3.16+, `pkexec` and the Cutefish Toolkit
(`CutefishToolkit` CMake package).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
./build/safe-disk-cleaner            # the app
./build/safe-disk-cleaner --report   # read-only text report
```

On a real Cutefish session, `./build/safe-disk-cleaner` opens the window. Without a display, the UI
test drives the same window in the toolkit's headless platform and writes screenshots:

```bash
./build/safe-disk-cleaner-uitest build/capturas
```

## Tests

```bash
ctest --test-dir build --output-on-failure
```

- `safe-disk-cleaner-coretest` (`tests/coretest.cpp`) covers the safety rules (kernels, parsers,
  deletion limits, planning, the helper's file and package rules, journal settings) and fuzzes the
  helper's operation loop with hostile requests.
- `safe-disk-cleaner-uitest` (`tests/uitest.cpp`) exercises the Cutefish Toolkit window: sidebar and
  page navigation, checkboxes and row clicks, Select all / Unselect all, the confirmation dialog,
  a real user-side clean, the progress dialog and the asynchronous scan.

Please make sure everything passes before opening a pull request.

## Project layout

| Path | What it does |
|---|---|
| `src/core/model.{h,cpp}` | Categories, items, choices, settings and risk labels |
| `src/core/scanners.{h,cpp}` | Finds reclaimable space and holds all explanation texts. **Read-only.** |
| `src/core/cache_info.{h,cpp}` | Descriptions of well-known `~/.cache` folders |
| `src/core/policy.{h,cpp}` | Rules shared by app and helper: kernel keep-rule, validators, parsers, command previews |
| `src/core/cleaner.{h,cpp}` | Turns your selection into a plan and runs it (user deletes + the `pkexec` helper) |
| `src/core/helper_ops.{h,cpp}` | Privileged operations (run as root) — re-validate everything |
| `src/helper/main.cpp` | The root helper entry point (`safe-disk-cleaner-helper`) |
| `src/core/util.{h,cpp}`, `report.{h,cpp}` | Processes, filesystems, disk usage, sizes, `--report` |
| `src/views/` | Cutefish Toolkit interface (`MainWindow`, widgets, icons) |
| `src/version.{h,cpp}` | Name, version and website |
| `tests/` | Core, helper fuzz and headless UI tests |
| `packaging/build-deb.sh` | Builds the `.deb` |

## Rules for code that runs as root

`src/core/helper_ops.cpp` and `src/core/policy.cpp` decide what may be deleted as root. Changes there
must:

1. accept only values from a whitelist or a strict regular expression,
2. re-check the system's current state instead of trusting what the app sends,
3. come with a test that tries to misuse the new code.

## Building the .deb

```bash
bash packaging/build-deb.sh       # → dist/safe-disk-cleaner_<version>_<arch>.deb
```

The version comes from `src/version.cpp`. The package is built natively for the machine's
architecture and depends on `cutefish-toolkit` at runtime.
