# UEI-Logg 1.7.0 – Release Notes

*Also available in Swedish: [RELEASENOTES.md](RELEASENOTES.md)*

**Release Date:** 2026-12-24
**Version:** `1.7.0`

UEI-Logg 1.7.0 introduces **full bilingual support (English and Swedish)** across the entire application, built-in help, and documentation, along with a comprehensive **bughunt (Prio 1–3)** covering thread safety, Multi-op LAN sync, UTF-8/i18n, UI stability, and improved DX cluster startup on LAN.

---

## Highlights in 1.7.0

### Bilingual Support (English & Swedish)
- **Thread-safe `i18n` module**: Central X-macro string catalog with verified printf format-string parity and Swedish fallback.
- **Instant language switch without restart**: Switch language under **`F12` → Appearance & Interface → Language** (persisted as `LANGUAGE=en|sv` in `station.conf`, default Swedish) or override per run with `--lang en` / `--lang sv` on both `ueilogg` and `dxcc`.
- **Localized DXCC country names**: Displayed DXCC country names follow the active language while stored QSO records and ADIF exports always retain unchanged values.
- **Complete UI coverage**: Main TUI, key bar (80 and 60 columns), `F12` settings, statistics view and Markdown export, CSV header, modals, status lines, log view, Contest Mode, CLI, threaded background services (QRZ/CAT/LAN sync/space weather), and all 9 tabs of the built-in `F9` help.
- **Bilingual documentation**: `README.en.md` & `README.md`, user manuals (`UEI-Logg-manual-en.pdf` & `UEI-Logg-manual-sv.pdf`), Unix-convention man pages (`man1/` English, `sv/man1/` Swedish), and localized desktop entry (`ueilogg.desktop`).

### Stability, Thread Safety & Bug Fixes (Prio 1–3)
- **Multi-op LAN & DX Cluster**: Cluster now waits for LAN discovery (8 s) before the initial telnet login, and nodes send cluster status immediately after handshake so the panel does not get stuck in *Switching...*. Fixed draining `POLLIN` before `POLLHUP`, coordinator checks on `SERIAL_REQ`/`CLUSTER_SPOT`, non-blocking DNS lookup outside `node->mu`, `CLOCK_MONOTONIC` for STX waits, LAN broadcast on batch QRZ (`Ctrl+L`) and older QSOs, and duplicate update / STX parsing in SQLite.
- **Thread safety & UI**: Fixed data race in `format_quj_display()`, `tui_poll_get_wch()` in the serial port scanner, `F9`/`F10`/`Ctrl+Q` handling in Cabrillo and radio modals, UTF-8-safe truncation in the theme editor/contest/modals, preserved `[RING]` badge on band selection, Display Mode sync on `Ctrl+V`, horizontal scrolling in contest fields, remaining untranslated strings, and `dxcc lookup` parity for portable callsigns.
- **Code cleanup**: Removed unused functions, write-only fields, dead code branches, and `-Wlogical-op` warnings.

### Testing
- **296 automated tests** (`make check`), including full verification of the `i18n` catalog, format-string parity, `LANGUAGE` persistence, `--lang` CLI override, localized DXCC display names, bilingual key bar and `F9` help, and LAN cluster startup delay.

---

## Upgrade Notes

- **Database**: Existing SQLite databases in `~/.ueilogg/` are upgraded automatically on startup. Taking a backup via `F12` → *Backup DB* before upgrading is always recommended.
- **Configuration (`station.conf`)**: Swedish remains the default when `LANGUAGE` is not set. Set **Language = English** in `F12` or launch with `ueilogg --lang en`.
- **Multi-op LAN**: Protocol version 1 remains unchanged. Log sync is compatible with 1.6.x nodes, and shared DX cluster works with 1.6.1+.
- **Man pages**: Following Unix convention, English man pages are installed in `man1/` and Swedish man pages in `sv/man1/`.
- **CAT Radio Control**: Requires Hamlib 4 (`libhamlib4` / `libhamlib4t64`) at runtime; loaded softly via `dlopen` so UEI-Logg runs fine even without Hamlib.

---

## Included Files & Packages

| File / Package | Platform | Contents |
|---|---|---|
| `ueilogg_1.7.0_amd64.deb` | Debian / Ubuntu / Mint | Pre-built `.deb` package with binaries, man pages (en + sv), `.desktop`, `contests/`, `dxcc.txt`, and documentation |
| `ueilogg-1.7.0-linux-x86_64.tar.gz` | Any Linux (x86_64) | Portable binary distribution with `install.sh`, binaries (`ueilogg`, `dxcc`), man pages (en + sv), `.desktop`, `contests/`, `dxcc.txt`, and manuals |
| `ueilogg-1.7.0.tar.gz` | Any Linux / BSD (source) | Complete source code, `./configure`, `Makefile`, `install_dependencies.sh`, and packaging recipes for Debian, RPM, Arch, and Alpine |
| `release-1.7.0.tar.gz` | Combined release | All binaries, packages, source tarball, PDF manuals (`UEI-Logg-manual-en.pdf`, `UEI-Logg-manual-sv.pdf`, `protocol.pdf`), man pages, and `SHA256SUMS` |
| `UEI-Logg-manual-en.pdf` / `UEI-Logg-manual-sv.pdf` / `protocol.pdf` | All | English and Swedish user manuals plus Multi-op LAN protocol specification |
| `SHA256SUMS` | All | SHA-256 checksums for verifying all release files |

---

## Quick Installation

### Debian / Ubuntu / Linux Mint
```bash
sudo apt install ./ueilogg_1.7.0_amd64.deb
```

### Portable Binary Distribution (any x86_64 Linux)
```bash
tar -xzf ueilogg-1.7.0-linux-x86_64.tar.gz
cd ueilogg-1.7.0-linux-x86_64
sudo ./install.sh
```
*(Install without root for the current user: `./install.sh --prefix="$HOME/.local"`.)*

### Build from Source (all architectures / distributions)
```bash
tar -xzf ueilogg-1.7.0.tar.gz
cd ueilogg-1.7.0
./install_dependencies.sh
./configure
make
make check
sudo make install
```

### Verify Checksums
```bash
sha256sum -c SHA256SUMS
```

See [CHANGELOG.md](CHANGELOG.md) for the complete change history.
