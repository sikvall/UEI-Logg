# UEI-Logg 1.7.0 – Release Notes

*Also available in English: [RELEASENOTES.en.md](RELEASENOTES.en.md)*

**Utgivningsdatum:** 2026-12-24
**Version:** `1.7.0`

UEI-Logg 1.7.0 introducerar **fullt flerspråkigt stöd (svenska och engelska)** i hela programmet, hjälpen och dokumentationen, tillsammans med en omfattande **bughunt (Prio 1–3)** för trådsäkerhet, LAN-synk, UTF-8/i18n och gränssnittsstabilitet samt förbättrad klusteruppstart på Multi-op LAN.

---

## Höjdpunkter i 1.7.0

### Flerspråkigt stöd (svenska och engelska)
- **Trådsäker språkmodul (`i18n`)**: Central X-makrokatalog med verifierad formatsträngsparitet och fallback till svenska.
- **Direktbyte utan omstart**: Byt språk under **`F12` → Utseende & Gränssnitt → Språk** (sparas som `LANGUAGE=sv|en` i `station.conf`, svenska är standard) eller tillfälligt per körning med `--lang sv` / `--lang en` på både `ueilogg` och `dxcc`.
- **Lokaliserade DXCC-landnamn**: Visningsnamn för DXCC-länder följer valt språk medan lagrade QSO-poster och ADIF-exporter alltid behåller oförändrade värden.
- **Komplett täckning**: Huvud-TUI, bottenlist (80 och 60 kolumner), `F12`-inställningar, statistikvy/Markdown-rapport, CSV-rubrik, dialoger, statusrader, logg, Contest Mode, CLI, trådade bakgrundstjänster (QRZ/CAT/LAN-synk/rymdväder) samt samtliga 9 flikar i onlinehjälpen (`F9`).
- **Tvåspråkig dokumentation**: `README.md` & `README.en.md`, användarmanualer (`UEI-Logg-manual-sv.pdf` & `UEI-Logg-manual-en.pdf`), mansidor enligt Unix-konvention (`man1/` engelska, `sv/man1/` svenska) samt lokaliserad skrivbordsgenväg (`ueilogg.desktop`).

### Stabilitet, trådsäkerhet & buggfixar (Prio 1–3)
- **Multi-op LAN & DX-kluster**: Klustret väntar ut LAN-upptäckten (8 s) innan första telnet-inloggningen och noder skickar sin klusterstatus direkt efter handskakning så att klustret inte fastnar i *Byter...*. Åtgärdat tömning av `POLLIN` före `POLLHUP`, koordinatorcheck på `SERIAL_REQ`/`CLUSTER_SPOT`, icke-blockerande DNS-uppslag utanför `node->mu`, `CLOCK_MONOTONIC` för STX-väntan, LAN-broadcast vid batch-QRZ (`Ctrl+L`) och äldre QSO, samt dubblettuppdatering och STX-parsning i SQLite.
- **Trådsäkerhet & gränssnitt**: Åtgärdat datarace i `format_quj_display()`, `tui_poll_get_wch()` i portskannern, `F9`/`F10`/`Ctrl+Q` i Cabrillo- och radiomodaler, UTF-8-säker klippning i temaeditorn/contest/modaler, bevarat `[RING]` vid bandval, Display Mode-synk vid `Ctrl+V`, horisontell scroll i contestfält samt åtgärdat kvarvarande oöversatta strängar och `dxcc lookup`-paritet på portabelsignaler.
- **Kodstädning**: Rensat oanvända funktioner, write-only-fält, döda kodgrenar och `-Wlogical-op`-varningar.

### Tester
- **296 automatiserade tester** (`make check`), inklusive komplett testning av `i18n`-katalog, formatsträngsparitet, `LANGUAGE`-persistering, `--lang`-flagga, lokaliserade DXCC-namn, tvåspråkig bottenlist och `F9`-hjälp samt klustrets uppstartsfördröjning på LAN.

---

## Uppgraderingsnoteringar

- **Databas**: Befintliga SQLite-databaser i `~/.ueilogg/` uppgraderas automatiskt vid start. Ta gärna en backup via `F12` → *Backup DB* innan uppgradering.
- **Konfiguration (`station.conf`)**: Svenska fortsätter vara standard om `LANGUAGE` saknas. Inställningen sparas automatiskt när språk ändras i `F12`.
- **Multi-op LAN**: Protokollversion 1 gäller fortfarande. Loggsynk fungerar tillsammans med noder från 1.6.x, och delat DX-kluster fungerar med 1.6.1+.
- **Mansidor**: Enligt Unix-konvention installeras engelska mansidor i `man1/` och svenska i `sv/man1/` (visas automatiskt på svenska när `LANG=sv_SE.UTF-8`).
- **CAT-radiostyrning**: Kräver Hamlib 4 (`libhamlib4` / `libhamlib4t64`) vid körning; laddas mjukt via `dlopen` så programmet fungerar även utan Hamlib.

---

## Medföljande filer & paket

| Fil / Paket | Plattform | Innehåll |
|---|---|---|
| `ueilogg_1.7.0_amd64.deb` | Debian / Ubuntu / Mint | Färdigt `.deb`-paket med binärer, mansidor (en + sv), `.desktop`, `contests/`, `dxcc.txt` och dokumentation |
| `ueilogg-1.7.0-linux-x86_64.tar.gz` | Alla Linux (x86_64) | Portabel binärdistribution med `install.sh`, binärer (`ueilogg`, `dxcc`), mansidor (en + sv), `.desktop`, `contests/`, `dxcc.txt` och manualer |
| `ueilogg-1.7.0.tar.gz` | Alla Linux / BSD (källkod) | Komplett källkod, `./configure`, `Makefile`, `install_dependencies.sh` samt paketeringsrecept för Debian, RPM, Arch och Alpine |
| `release-1.7.0.tar.gz` | Samlad release | Alla binärer, paket, källkod, manualer (`UEI-Logg-manual-sv.pdf`, `UEI-Logg-manual-en.pdf`, `protocol.pdf`), mansidor och `SHA256SUMS` |
| `UEI-Logg-manual-sv.pdf` / `UEI-Logg-manual-en.pdf` / `protocol.pdf` | Alla | Svensk och engelsk användarmanual samt protokollbeskrivning för Multi-op LAN |
| `SHA256SUMS` | Alla | SHA-256-kontrollsummor för verifiering av alla releasefiler |

---

## Snabbinstallation

### Debian / Ubuntu / Linux Mint
```bash
sudo apt install ./ueilogg_1.7.0_amd64.deb
```

### Portabel binärdistribution (valfri x86_64 Linux)
```bash
tar -xzf ueilogg-1.7.0-linux-x86_64.tar.gz
cd ueilogg-1.7.0-linux-x86_64
sudo ./install.sh
```
*(Installera utan root för egen användare: `./install.sh --prefix="$HOME/.local"`.)*

### Bygg från källkod (alla arkitekturer/distributioner)
```bash
tar -xzf ueilogg-1.7.0.tar.gz
cd ueilogg-1.7.0
./install_dependencies.sh
./configure
make
make check
sudo make install
```

### Verifiera kontrollsummor
```bash
sha256sum -c SHA256SUMS
```

Fullständig ändringshistorik finns i [CHANGELOG.md](CHANGELOG.md).
