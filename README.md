# Files

The file manager. Part of [Leven OS](https://github.com/Leven-OS).

![Files](docs/screenshot.png)

## What it does
- Browse folders with a sidebar, path bar and previews
- Copy, move, rename and compress; conflicts offer skip, keep both, merge or replace
- Trash with restore; extract archives, including password protected ones
- Search

## Layout
| Folder | Contents |
|---|---|
| `qml/` | window, sidebar, content, dialogs |
| `src/` | bridge between QML and the core, previews, selection |
| `core/` | Rust: listing, sorting, searching, file operations, trash, archives, drives |

Translations are in `translations/` folders; texts in code are English.

## Depends on
[design](https://github.com/Leven-OS/design) (elements and colours), [platform](https://github.com/Leven-OS/platform) (`services`).

## Install
Ubuntu 26.04. Download `leven-files` from [Releases](https://github.com/Leven-OS/files/releases) and `leven-design` from [design](https://github.com/Leven-OS/design/releases), then:

```bash
sudo apt install ./leven-design_*.deb ./leven-files_*.deb
```

Flatpak: no: a file manager needs the whole disk, drives, trash and other apps.

## Build and test
Ubuntu 26.04 with Qt 6 and KF6.

```bash
cmake -S . -B build -G Ninja && ninja -C build && ctest --test-dir build
```
The shared parts are downloaded from Leven-OS. To use local copies, add `-DPARTS=<folder with design and platform>`.
Click tests that need the whole system are in [leven](https://github.com/Leven-OS/leven).

## Before you change it
Look and behaviour: [9. Design language of the apps](https://github.com/Leven-OS/docs/blob/main/docs/specification/09-app-language.md). Shared elements belong to `design`, no private copies here.
Data safety first: a change to `core/src/operations.rs` or `trash.rs` needs a test.

Licence: GPL-3.0-or-later.
