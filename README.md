# UEI-Logg

*Also available in English: [README.en.md](README.en.md)*

**UEI-Logg** (`v1.7.1`) är ett snabbt och lättanvänt textbaserat loggboksprogram för radioamatörer. Det körs direkt i terminalen på **svenska, engelska, finska, esperanto, danska, norska, spanska, franska eller tyska** med fullt stöd för svenska tecken (`Å`, `Ä`, `Ö`), både med tangentbord och mus.

---

## Vad du får

- **Snabb QSO-loggning, Operatör (`OPERATOR`) & Contest Mode**: Kompakt 4-raders DX-formulär med live UTC-klocka, DXCC, offline CQ/ITU-zongissning och QRB/QUJ, snabb byte av operatörssignal (`Ctrl+P` / `OP <signal>`) med responsiv `OP`-kolumn — samt komplett **Contest Mode** (`F12` → *Tävlingsinställningar*) med färdiga `.contest`-regelfiler, automatiska löpnummer, DUPE/Auto-fill/Check Partial och live-poäng.
- **Multi-op LAN-synk (P2P-mesh) & Display Mode (`-d` / `Ctrl+V`)**: Nollkonfigurerad UDP-upptäckt + TCP-synk mellan flera datorer på lokalt nätverk (`F12` → *Tävlingsinställningar* → *Multi-op LAN*) med separat UDP-/TCP-port, val av NIC/IP-bindning, matchning på databasnamn + delad PIN (oberoende av huvudsignal), forcerad fullsynk vid återanslutning (`[S]` i `● LAN`-modalen), synk av hanterad-status och radfärg (lokal `INS`-markering) samt automatisk löpnummer-koordinator med failover. Koordinatorn kan också hålla den gemensamma DX-klusterinloggningen; övriga noder visar samma spots via LAN. Med **Display Mode** (`ueilogg -d` / `--display` eller `Ctrl+V`) förvandlas en LAN-ansluten klient till en skrivskyddad informationsskärm utan kluster eller inmatningsruta — visar statistik (Contest eller DX, följer automatiskt aktiv tävling över LAN), logglistan med **1 minuts highlight på nyanlända QSO**, en infälld ruta **I luften** med peers **OP** och **band**, samt rymdväder längst ned.
- **Ringläge (`Ctrl+G`)**: Sessionsvy för en amatörradio-ring. Döljer loggrader som redan var hanterade när läget slogs på. Rader som var Ny och QSO som loggas därefter syns kvar. Kolumnen `#` börjar på 1 för de synliga raderna. `Ctrl+G` igen visar hela loggen. Inget raderas och läget sparas inte. Topplisten visar `[RING]`.
- **QRZ.COM-integration**: Automatiskt eller manuellt signaluppslag (`F5`), direktloggning i realtid, tvåvägssynk (`F12`) och säker radering med bekräftelse (`Del`).
- **Radiostyrning (CAT) & dynamisk S-meter / TX-effekt**: Stöd för över 400 radiomodeller (t.ex. Icom IC-7300) samt `rigctld`/`flrig` via Hamlib – läser frekvens/band/mode i realtid, QSY:ar direkt från formulär och DX-kluster samt visar en dynamisk 2-raders **S-meter** (`S0–S9` + röda `+10/+20/+40/+60 dB`, peak-hold, brusgolvsmarkör för lägsta nivå senaste 30 s och avläsning i dBm + S-enhet, t.ex. `-73 dBm S9`) som under sändning (PTT) växlar automatiskt till **TX-uteffekt** i watt och dBm med 5x medelvärde (valbar för DX/Contest i `F12` och kalibrerbar i `F12 -> Radiostyrning`).
- **Inbyggt DX-kluster (`F1`)**: Realtidslista med DX-spots sorterade i frekvensordning, bandfilter (`Ctrl+B`) och spottning (`Ctrl+S`). Topplisten visar `● CLU` (grön egen telnet, gul via LAN, grå nere).
- **Lokal spotting (`Ctrl+N`)**: Samma vänsterruta som klustret, men spots delas bara över LAN. I DX-läge syns spotten tills stationen körs på samma band efteråt. Redan körd på samma band visas grå. På annat band visas spotten. I Contest Mode ligger spotten kvar och färgas DUPE enligt tävlingsregeln. Nya spots framhävs i 3 minuter och tas bort efter 30 minuter.
- **Live-statistik, utökad statistikvy (`Ctrl+A`) & rymdväder**: Löpande loggstatistik överst, separat 5-fliks statistikskärm med band-/mode-matris, veckodagar, vecka/månad/år, streaks, diplom (`DXCC`/`WAZ`/`WAC`/`SM0`–`SM7`), filter (`y`/`b`) och Markdown-export (`e`), samt aktuella HF-konditioner längst ned. Rymdvädersrutan visar också lokal grålinje (`Dag`/`GL150`/`GL300`/`Natt`) från din lokator och UTC, med tid kvar, solhöjd och markens soluppgång och solnedgång. Solraden uppdateras varje minut. Samma ruta syns i Contest Mode.
- **Import, export & flera loggböcker**: Lagring i SQLite-databaser i `~/.ueilogg/` (med automatisk backup), fullt stöd för ADIF 3.1.8, CSV (Excel/LibreOffice) och **Cabrillo 3.0** samt 16 färgteman och egen färgprofilseditor.
- **Flerspråkigt gränssnitt (svenska, engelska, finska, esperanto, danska, norska, spanska, franska & tyska)**: Byt språk direkt utan omstart under **`F12` → Utseende & Gränssnitt → Språk** (sparas som `LANGUAGE=sv|en|fi|eo|da|no|es|fr|de` i `station.conf`, svenska är standard) eller tillfälligt per körning med `--lang sv` / `--lang en` / `--lang fi` / `--lang eo` / `--lang da` / `--lang no` / `--lang es` / `--lang fr` / `--lang de` på både `ueilogg` och `dxcc`. Visade DXCC-landnamn är svenska på svenska och engelska på övriga språk, medan lagrade QSO och ADIF behåller oförändrade värden.
- **Mus & tangentbord**: Klicka på fält, spots och loggrader eller styr allt snabbt från tangentbordet. Inbyggd hjälp (9 flikar) på valt språk finns alltid på **`F9`**.

---

## Kom igång snabbt

### 1. Installera byggpaket

Enklast är att köra det medföljande skriptet som känner av din Linux-distribution och verifierar alla versioner och headers:

```bash
./install_dependencies.sh
```

*(Flaggor: `--latex -y` installerar även LaTeX inkl. `newpx` för PDF-manualen, `--static` lägger till paket för delvis statiska byggen, `--all` installerar allt och `--check` kontrollerar befintlig byggmiljö utan root.)*

Eller installera manuellt:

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

> **Versionskrav & Hamlib**: GCC ≥ 4.9 / Clang ≥ 3.6 (C11 + `<stdatomic.h>`), GNU Make ≥ 3.81, `ncursesw` ≥ 5.9 (rekommenderat ≥ 6.0), `libcurl` ≥ 7.32.0 med SSL/HTTPS samt `sqlite3` ≥ 3.7.0. Hamlib (`4.x`, `libhamlib.so.4`) är valfritt – programmet bygger och fungerar utmärkt även utan radiostyrning.

### 2. Kompilera

`./configure` kontrollerar automatiskt kompilator, verktyg, biblioteksversioner, SSL/HTTPS-stöd, Hamlib 4.x ABI (`dlopen`) och eventuella LaTeX-paket:

```bash
./configure
make
```

*( Användbara flaggor till `./configure`: `--enable-partial-static` för statiskt länkad ncurses/curl/sqlite3 med bibehållet Hamlib-stöd, `--enable-hardening --enable-lto` för härdat och optimerat bygge, `--enable-debug --enable-sanitize --enable-werror` vid utveckling eller `--with-hamlib=DIR` för egen Hamlib-sökväg. Se `./configure --help` för alla alternativ. )*

Detta skapar:
- `bin/ueilogg` – själva loggboksprogrammet
- `bin/dxcc` – verktyg för att uppdatera och slå upp i DXCC-listan
- `bin/testing` – automatiska tester (körs med `make check`)

Vill du installera programmet i systemet (inkl. `man ueilogg` och `man dxcc`):

```bash
sudo make install
```

*(Avinstallera med `sudo make uninstall`. För att skapa ett distributionspaket för din dator, kör `make package`.)*

### 3. Starta

```bash
./bin/ueilogg
```

*(Eller bara `ueilogg` om du kört `make install`.)*

Första gången du startar:
1. Tryck **`F12`** för att öppna inställningarna.
2. Fyll i din **anropssignal**, **namn**, **QTH**, **lokator** och ev. **klubb** och **QRZ.COM**-uppgifter. Tomma **CQ-zon**/**ITU-zon** fylls i automatiskt offline (via `@E:`-data i `dxcc.txt` och din lokator) utan att skriva över egna värden, och **Signal**, **Lokator**, **Län** samt **Klubb** (t.ex. `SK5LW`) omvandlas automatiskt till versaler.
3. Spara med **`F12`** (eller `Enter`). Nu är du redo att logga!

Du kan också starta med en egen databasfil direkt från terminalen, byta språk för en körning (`--lang sv|en|fi|eo|da|no|es|fr|de`) eller starta i skrivskyddat **Display Mode** för en LAN-ansluten informationsskärm:

```bash
./bin/ueilogg -l contest2026.sq3
./bin/ueilogg --lang en
./bin/ueilogg --display -l contest2026.sq3
```

---

## Koppla in radion (CAT)

1. Ge din användare tillgång till USB-/serieportar i Linux (behövs bara göras en gång):
   ```bash
   sudo usermod -aG dialout $USER
   newgrp dialout
   ```
2. Öppna **`F12`** → **Radiostyrning (CAT)** (eller klicka på **`● CAT`** uppe i hörnet).
3. Välj radiomodell med **`F3`** (t.ex. `Icom IC-7300`) och välj USB-port med **`F3`** på *Enhet/Adress*.
4. Aktivera CAT – frekvens och band börjar uppdateras direkt, trafiken syns live i debugrutan och om radion stöder kalibrerad signalstyrka (`RIG_LEVEL_STRENGTH`) visas en dynamisk 2-raders S-meter med avläsning i dBm + S-enhet, peak-hold och brusgolvsmarkör (som vid TX/PTT växlar till uteffekt i watt och dBm med 5x medelvärde). Visningsläge ställs under **`F12` → S-meter** (*Av*, *På för DX*, *På för Contest*, *På för båda*) och kalibrering (3/6 dB/S, HF `-73 dBm`, VHF `-93 dBm`) under **`F12` → Radiostyrning**.

Vill du dela radion med t.ex. WSJT-X? Starta `rigctld` och välj anslutningstyp `rigctld (TCP)` (`127.0.0.1:4532`).

---

## Viktigaste kortkommandon

| Tangent | Funktion |
|---|---|
| **Enter** | Spara QSO (i formuläret) / Öppna QSO för redigering (i logglistan) |
| **Esc** | Rensa formulär eller avbryt/gå tillbaka |
| **F1** / **Ctrl+D** | Visa/dölj DX-kluster. I lokalt läge: av lokal spotting och på klustret |
| **Ctrl+N** | Växla lokal spottingpanel i stället för DX-klustret |
| **F2** | Starta om live UTC-klocka i formuläret |
| **F3** / **Ctrl+F** | Sök och filtrera i loggen |
| **Ctrl+E** | Växla **Filtrera logg** (samma På/Av som F12). I DX-läge visas bara rader som matchar signalen i formuläret |
| **F4** / **Ctrl+O** | Växla mellan formulär och loggrader |
| **F5** | QRZ-uppslag (i formulär) / Växla Ny `✗` och Hanterad `✓` (i logg) |
| **F6** | Kompakt loggvy (visa/dölj noteringsrader) |
| **F7** | Räkna om QRB/bäring (i formulär) / Markera alla som hanterade (i logg) |
| **Del** | Radera vald eller markerade rader (med bekräftelse, även på QRZ.COM i Auto/Manuell) |
| **F9** | Öppna inbyggd hjälp (fungerar överallt i programmet) |
| **F10** / **Ctrl+Q** | Avsluta programmet säkert (fungerar överallt i programmet) |
| **F12** | Inställningar (2 kolumner: station, CAT, databas/backup, Tävlingsinställningar inkl. Multi-op LAN, QRZ, teman/19-zoners färgeditor, ADIF/CSV/Cabrillo) |
| **Ctrl+P** | Byt aktiv operatörssignal (`OP`) snabbt utan att avbryta CAT, kluster eller tävling |
| **Ctrl+A** | Öppna separat utökad statistikskärm (5 flikar, `y`=År, `b`=Band, `e`=Exportera rapport) |
| **Ctrl+W** | Växla sömlöst mellan DX-läge och Contest-läge direkt i inmatningsrutan |
| **Ctrl+V** | Växla skrivskyddat **Display Mode** (LAN-skärm med statistik, logg, 60 s highlight på nya QSO, rutan **I luften** & rymdväder) |
| **Ctrl+G** | **Ringläge**: dölj QSO som redan var hanterade. Nya rader och rader som var Ny syns. `#` börjar på 1. Ctrl+G igen visar hela loggen |
| **Ctrl+L** | Skicka QSO direkt till QRZ.COM |
| **Ctrl+K** / **Ctrl+B** / **Ctrl+S** | Hoppa till spotpanelen / Bandfilter / Spotta aktiv station (lokalt över LAN när `Ctrl+N` är på) |
| **Ctrl+Pilar** / **Ctrl+T** | Stega frekvens (`±1` / `±5 kHz`) / Starta ATU Tune |
| **Insert** / **w** / **s** / **c** / **r** | Markera rad / Flytta rad upp/ned / Byt radfärg / Rensa alla färg- & radmarkeringar (i loggläge) |

*(Håll ned `Shift` när du markerar med musen för vanlig terminal-kopiering.)*

---

## Uppdatera DXCC-listan

Med hjälpverktyget `dxcc` kan du uppdatera din DXCC-databas eller slå upp prefix direkt i terminalen:

```bash
./bin/dxcc update                  # Hämta senaste DXCC-listan online
./bin/dxcc lookup SM5UEI           # Slå upp en anropssignal
./bin/dxcc --lang en lookup SM5UEI # Slå upp på engelska (visar Sweden)
./bin/dxcc stat                    # Visa statistik över DXCC-databasen
```

---

## Filer och backuper

Alla dina filer sparas samlat i **`~/.ueilogg/`**:
- **`station.conf`** – dina inställningar (vid ändringar sparas automatiskt upp till 5 tidigare backuper, `station.conf.1`–`.5`, och en checksumma varnar om filen ändrats utanför programmet).
- **`qsolog.sq3`** – din standardloggbok (du kan skapa och byta mellan flera loggböcker i `F12`). Vid varje start tas automatiskt en säker backup med upp till 5 versioner (`qsolog.sq3.1`–`.5`), och du kan även ta backup manuellt via *Backup DB* i `F12`. Om databasen är stängd skrivs ADIF-reserven till `qsolog.adi`. En `.sq3`-fil skrivs aldrig över med ADIF.
- **`dxcc.txt`** – lokal DXCC-lista (inkl. `@E:`-zonmetadata för offline-gissning av CQ-/ITU-zon).

---

## Mer dokumentation & licens

- **Inbyggd hjälp**: Tryck **`F9`** var som helst i programmet (9 flikar, följer valt språk).
- **Mansidor**: `man ueilogg` och `man dxcc` (installeras enligt Unix-konvention i `$(MANDIR)/man1/` för engelska och `$(MANDIR)/sv/man1/` för svenska).
- **Användarmanualer (PDF)**: Byggs med `make manual` (`manual/UEI-Logg-manual-sv.pdf` och `manual/UEI-Logg-manual-en.pdf`).
- **Protokollbeskrivning för Multi-op LAN (PDF)**: Byggs med `make protocol` (`manual/protocol.pdf`). Källan är `manual/protocol.tex`.
- **Ändringslogg**: [CHANGELOG.md](CHANGELOG.md)
- **Teknisk översikt**: [PROJECT.md](PROJECT.md)
- **Utvecklingsplan**: [PLAN.md](PLAN.md)
- **Licens**: MIT – se [LICENSE](LICENSE).

