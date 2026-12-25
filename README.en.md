# UEI-Logg

*Also available in Swedish: [README.md](README.md)*

**UEI-Logg** (`v1.7.1`) is a fast, lightweight text-based amateur radio logbook (TUI). It runs directly in the terminal in **English, Swedish, Finnish, Esperanto, Danish, Norwegian, Spanish, French or German** with full UTF-8 support, controllable with both keyboard and mouse.

---

## Features

- **Fast QSO Logging, Operator (`OPERATOR`) & Contest Mode**: Compact 4-row DX form with live UTC clock, DXCC lookup, offline CQ/ITU zone guessing and QRB/QUJ calculation, quick operator switch (`Ctrl+P` / `OP <call>`) with responsive `OP` column — plus full **Contest Mode** (`F12` → *Contest Settings*) with bundled `.contest` rule files, automatic serial numbers, DUPE/Auto-fill/Check Partial and live scoring.
- **Multi-op LAN Sync (P2P Mesh) & Display Mode (`-d` / `Ctrl+V`)**: Zero-config UDP discovery + TCP sync between multiple computers on a local network (`F12` → *Contest Settings* → *Multi-op LAN*) with separate UDP/TCP ports, NIC/IP binding, matching by database name + shared PIN (independent of station callsign), forced full sync on reconnect (`[S]` in the `● LAN` modal), real-time sync of handled status and row colors (local `INS` marks), and an automatic serial number coordinator with failover. The coordinator can also hold the shared DX cluster telnet login while other nodes receive spots via LAN. With **Display Mode** (`ueilogg -d` / `--display` or `Ctrl+V`), a LAN-connected client becomes a read-only information screen without cluster or input form — showing statistics (Contest or DX, automatically following active contests over LAN), the log list with **1-minute highlight on newly arrived QSOs**, an inset **On Air** box showing connected peers' **OP** and **band**, and space weather at the bottom.
- **Ring Mode (`Ctrl+G`)**: Session view for amateur radio nets/rings. Hides log rows that were already marked handled when enabled. Rows that were New and QSOs logged afterwards remain visible. Column `#` starts at 1 for visible rows. Pressing `Ctrl+G` again restores the full log. Nothing is deleted and the mode is not persisted. Top bar shows `[RING]`.
- **QRZ.COM Integration**: Automatic or manual callsign lookup (`F5`), real-time direct logging, two-way logbook sync (`F12`), and safe deletion with confirmation (`Del`).
- **Radio Control (CAT) & Dynamic S-meter / TX Power**: Supports over 400 radio models (e.g. Icom IC-7300) plus `rigctld`/`flrig` via Hamlib — reads frequency/band/mode in real time, QSYs directly from the form and DX cluster, and displays a dynamic 2-row **S-meter** (`S0–S9` + red `+10/+20/+40/+60 dB`, peak-hold, 30 s noise-floor marker and numeric dBm + S-unit readout, e.g. `-73 dBm S9`) that automatically switches on TX/PTT to **TX output power** in watts and dBm (5x average). Configurable for DX/Contest in `F12` and calibratable in `F12 -> Radio Control`.
- **Built-in DX Cluster (`F1`)**: Real-time list of DX spots sorted by frequency, band filter (`Ctrl+B`) and spotting (`Ctrl+S`). Top bar shows `● CLU` (green own telnet, yellow via LAN, gray disconnected).
- **Local spotting (`Ctrl+N`)**: Same left-hand panel as the cluster, but spots are shared only over LAN. In DX mode the spot stays until the station is worked on the same band after the spot. A station already worked on the same band is shown in gray. On another band the spot is shown normally. In Contest Mode the spot stays and is marked DUPE according to the contest rule. New spots stay highlighted for 3 minutes and disappear after 30 minutes.
- **Live Statistics, Extended Statistics (`Ctrl+A`) & Space Weather**: Live log summary at the top, dedicated 5-tab statistics screen with band/mode matrix, weekdays/UTC hours, week/month/year, streaks, awards (`DXCC`/`WAZ`/`WAC`/`SM0`–`SM7`), filters (`y`/`b`) and Markdown export (`e`), plus live HF propagation conditions at the bottom. The space weather box also shows local greyline (`Day`/`GL150`/`GL300`/`Night`) from your locator and UTC, with remaining time, solar elevation and Sunrise/Sunset. The sun row updates every minute. The same box is shown in Contest Mode.
- **Import, Export & Multiple Logbooks**: SQLite databases in `~/.ueilogg/` (with automatic backup rotation), full support for ADIF 3.1.8, CSV (Excel/LibreOffice) and **Cabrillo 3.0**, plus 16 color themes and a custom 19-zone theme editor.
- **Multilingual Interface (English, Swedish, Finnish, Esperanto, Danish, Norwegian, Spanish, French & German)**: Switch language live without restarting under **`F12` → Appearance & Interface → Language** (saved as `LANGUAGE=en|sv|fi|eo|da|no|es|fr|de` in `station.conf`, default Swedish) or override per run with `--lang en` / `--lang sv` / `--lang fi` / `--lang eo` / `--lang da` / `--lang no` / `--lang es` / `--lang fr` / `--lang de` on both `ueilogg` and `dxcc`. Displayed DXCC country names are Swedish in Swedish and English in the other languages, while stored QSOs and ADIF exports keep unchanged values.
- **Mouse & Keyboard**: Click fields, spots and log rows or drive everything from the keyboard. Built-in help (9 tabs) follows the selected language and is always available on **`F9`**.

---

## Quick Start

### 1. Install Build Dependencies

The easiest way is to run the included script, which detects your Linux distribution and checks all library versions and headers:

```bash
./install_dependencies.sh
```

*(Flags: `--latex -y` also installs LaTeX incl. `newpx` for PDF manuals, `--static` adds packages for partially static builds, `--all` installs everything, and `--check` checks the existing environment without root.)*

Or install manually:

- **Ubuntu / Debian / Mint / Raspberry Pi OS**:
  ```bash
  sudo apt update
  sudo apt install -y build-essential pkg-config ca-certificates libncurses-dev libcurl4-openssl-dev libsqlite3-dev libhamlib-dev
  ```
- **Fedora / RHEL / Rocky / AlmaLinux**:
  ```bash
  sudo dnf install -y gcc make pkgconf-pkg-config ca-certificates ncurses-devel libcurl-devel sqlite-devel hamlib-devel
  ```
- **Arch Linux / Manjaro**:
  ```bash
  sudo pacman -Syu --needed base-devel pkgconf ca-certificates ncurses curl sqlite hamlib
  ```
- **openSUSE**:
  ```bash
  sudo zypper install -y gcc make pkg-config ca-certificates ncurses-devel libcurl-devel sqlite3-devel hamlib-devel
  ```

> **Requirements & Hamlib**: GCC ≥ 4.9 / Clang ≥ 3.6 (C11 + `<stdatomic.h>`), GNU Make ≥ 3.81, `ncursesw` ≥ 5.9 (recommended ≥ 6.0), `libcurl` ≥ 7.32.0 with SSL/HTTPS and `sqlite3` ≥ 3.7.0. Hamlib (`4.x`, `libhamlib.so.4`) is optional — UEI-Logg builds and runs fine without radio control.

### 2. Compile

`./configure` automatically checks compiler, tools, library versions, SSL/HTTPS support, Hamlib 4.x ABI (`dlopen`) and LaTeX packages:

```bash
./configure
make
```

*(Useful `./configure` flags: `--enable-partial-static` for statically linked ncurses/curl/sqlite3 while keeping Hamlib support, `--enable-hardening --enable-lto` for hardened optimized builds, `--enable-debug --enable-sanitize --enable-werror` for development, or `--with-hamlib=DIR` for a custom Hamlib path. Run `./configure --help` for all options.)*

This builds:
- `bin/ueilogg` – the logbook application
- `bin/dxcc` – CLI tool for updating and querying the DXCC database
- `bin/testing` – automated test suite (run with `make check`)

To install system-wide (including English man pages in `$(MANDIR)/man1/` and Swedish man pages in `$(MANDIR)/sv/man1/`):

```bash
sudo make install
```

*(Uninstall with `sudo make uninstall`. Build a distribution package for your host with `make package`.)*

### 3. Launch

```bash
./bin/ueilogg --lang en
```

*(Or just `ueilogg` after `make install`, and save **Language = English** in `F12`.)*

First time you launch:
1. Press **`F12`** to open Settings.
2. Under **Appearance & Interface**, set **Language** to **English** (takes effect immediately without restart).
3. Fill in your **callsign**, **name**, **QTH**, **locator**, and optional **club** and **QRZ.COM** credentials. Empty **CQ zone** / **ITU zone** fields are guessed automatically offline (via `@E:` data in `dxcc.txt` and your locator) without overwriting manual values, and **Call**, **Locator**, **State** and **Club** are uppercased automatically.
4. Save with **`F12`** (or `Enter`). You are ready to log!

You can also open a specific database file directly, override language per run, or start in read-only **Display Mode**:

```bash
./bin/ueilogg -l contest2026.sq3
./bin/ueilogg --lang en
./bin/ueilogg --display -l contest2026.sq3
```

---

## Connecting Your Radio (CAT)

1. Grant your user access to USB/serial ports on Linux (one-time step):
   ```bash
   sudo usermod -aG dialout $USER
   newgrp dialout
   ```
2. Open **`F12`** → **Radio Control (CAT)** (or click **`● CAT`** in the top bar).
3. Pick your radio model with **`F3`** (e.g. `Icom IC-7300`) and scan USB/serial ports with **`F3`** on *Device/Address*.
4. Enable CAT — frequency and band update live, traffic is shown in the debug window, and if your radio supports calibrated signal strength (`RIG_LEVEL_STRENGTH`) a dynamic 2-row S-meter (switching to TX power on PTT) is displayed.

Want to share the radio with WSJT-X? Start `rigctld` and select connection type `rigctld (TCP)` (`127.0.0.1:4532`).

---

## Key Shortcuts

| Key | Action |
|---|---|
| **Enter** | Save QSO (in form) / Open QSO for editing (in log list) |
| **Esc** | Clear form or cancel/return |
| **F1** / **Ctrl+D** | Show/hide DX Cluster panel. In local mode: turn local spotting off and the cluster on |
| **Ctrl+N** | Toggle the local spotting panel instead of the DX Cluster |
| **F2** | Restart live UTC clock in form |
| **F3** / **Ctrl+F** | Search and filter log |
| **Ctrl+E** | Toggle **Filter log** (same On/Off as F12). In DX mode shows only rows matching the callsign in the form |
| **F4** / **Ctrl+O** | Switch focus between input form and log rows |
| **F5** | QRZ lookup (in form) / Toggle New `✗` and Handled `✓` (in log) |
| **F6** | Compact log view (show/hide comment rows) |
| **F7** | Recalculate QRB/bearing (in form) / Mark all rows handled (in log) |
| **Del** | Delete selected or marked rows (with confirmation, also on QRZ.COM in Auto/Manual) |
| **F9** | Open built-in help in the selected language (works everywhere) |
| **F10** / **Ctrl+Q** | Exit safely (works everywhere) |
| **F12** | Settings (2 columns: station, CAT, DB/backup, Contest Settings incl. Multi-op LAN, QRZ, themes/19-zone color editor, Language, ADIF/CSV/Cabrillo) |
| **Ctrl+P** | Quick-switch active operator callsign (`OP`) without interrupting CAT, cluster or contest |
| **Ctrl+A** | Open extended statistics screen (5 tabs, `y`=Year, `b`=Band, `e`=Export report) |
| **Ctrl+W** | Switch seamlessly between DX mode and Contest mode in the input form |
| **Ctrl+V** | Toggle read-only **Display Mode** (LAN screen with stats, log, 60 s new-QSO highlight, **On Air** box & space weather) |
| **Ctrl+G** | **Ring mode**: hide already handled QSOs. New rows and subsequent QSOs stay visible. `#` starts at 1. Press again to restore full log |
| **Ctrl+L** | Upload QSO directly to QRZ.COM |
| **Ctrl+K** / **Ctrl+B** / **Ctrl+S** | Jump to the spot panel / Band filter / Spot active station (locally over LAN when `Ctrl+N` is on) |
| **Ctrl+Arrows** / **Ctrl+T** | Step frequency (`±1` / `±5 kHz`) / Trigger ATU Tune |
| **Insert** / **w** / **s** / **c** / **r** | Mark row / Move row up/down / Cycle row color / Clear all color & row marks (in log mode) |

*(Hold `Shift` while dragging with the mouse for standard terminal copy/paste.)*

---

## Updating the DXCC List

Use the `dxcc` CLI tool to update your DXCC database or look up callsigns directly in the terminal:

```bash
./bin/dxcc update                  # Download latest DXCC list online
./bin/dxcc --lang en lookup SM5UEI # Look up a callsign in English (shows Sweden)
./bin/dxcc --lang en stat          # Show DXCC database statistics
```

---

## Files and Backups

All user files are stored under **`~/.ueilogg/`**:
- **`station.conf`** – your settings (keeps up to 5 rotated backups `station.conf.1`–`.5` on edits, with checksum protection against external changes).
- **`qsolog.sq3`** – your default SQLite3 logbook (multiple logbooks can be created/switched in `F12`). A WAL-safe backup with up to 5 rotated versions (`qsolog.sq3.1`–`.5`) is taken automatically on startup, and manual backups can be run via *Backup DB* in `F12`. If the database is closed, the ADIF fallback is written to `qsolog.adi`. A `.sq3` file is never overwritten with ADIF.
- **`dxcc.txt`** – local DXCC prefix database (including `@E:` zone metadata for offline CQ/ITU zone guessing).

---

## Further Documentation & License

- **Built-in help**: Press **`F9`** anywhere in the application (9 tabs, follows the selected language).
- **Man pages**: `man ueilogg` and `man dxcc` (installed in `$(MANDIR)/man1/` for English and `$(MANDIR)/sv/man1/` for Swedish).
- **User Manuals (PDF)**: Built with `make manual` (`manual/UEI-Logg-manual-en.pdf` and `manual/UEI-Logg-manual-sv.pdf`).
- **Multi-op LAN Protocol Manual (PDF, Swedish)**: Built with `make protocol` (`manual/protocol.pdf`, source `manual/protocol.tex`).
- **Changelog**: [CHANGELOG.md](CHANGELOG.md)
- **License**: MIT – see [LICENSE](LICENSE).
