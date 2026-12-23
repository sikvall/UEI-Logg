# Körplan för Release 1.6.1 av UEI-Logg (`RELPLAN.md`)

Denna körplan beskriver steg för steg hur **UEI-Logg v1.6.1** förbereds, byggs, paketeras, verifieras och publiceras med alla paket, binärdistribution, manualer, mansidor, tävlingsfiler och kontrollsummor som krävs för att installera programvaran på en målplattform.

---

## Översikt av leverabler (Release 1.6.1)

### 1. Distributionspaket & arkiv
| Artefakt | Filnamn | Plattform / Syfte | Byggverktyg |
|---|---|---|---|
| **Debian/Ubuntu-paket** | `dist/ueilogg_1.6.1_amd64.deb` | Debian, Ubuntu, Linux Mint, Pop!_OS | `dpkg-deb` (`make deb`) |
| **Portabel binärdistribution** | `dist/ueilogg-1.6.1-linux-x86_64.tar.gz` | Valfri x86_64 Linux (Void, Gentoo, Slackware m.fl.) inkl. `install.sh` | `tar`/`gzip` (`make tarball`) |
| **Källkodstarboll** | `dist/ueilogg-1.6.1.tar.gz` | Alla Linux/BSD-plattformar & bas för RPM/Arch/Alpine | `tar`/`gzip` (`make dist`) |
| **Samlad release-tarboll** | `release-1.6.1.tar.gz` | Komplett releasekatalog (`release-1.6.1/`) + `SHA256SUMS` | `make release` |
| **RPM-paket (valfritt)** | `dist/ueilogg-1.6.1-1.*.rpm` | Fedora, RHEL, Rocky, AlmaLinux, openSUSE | `rpmbuild` (`make rpm`) |
| **Arch-paket (valfritt)** | `dist/ueilogg-1.6.1-1-*.pkg.tar.*` | Arch Linux, Manjaro, EndeavourOS | `makepkg` (`make archpkg`) |
| **Alpine-paket (valfritt)** | `dist/ueilogg-1.6.1-r0.apk` | Alpine Linux | `abuild` (`make apk`) |

### 2. Innehåll i en komplett plattformsinstallation
Varje binärpaket / portabel distribution ska innehålla allt som behövs för drift och dokumentation:
- **Binärer (strippade):**
  - `bin/ueilogg` – huvudprogrammet (byggt med `-DHAVE_HAMLIB=1` så CAT/S-meter fungerar när `libhamlib4` finns på målsystemet)
  - `bin/dxcc` – fristående CLI-verktyg för DXCC-uppslag och uppdatering av `dxcc.txt`
- **Manualer & dokumentation:**
  - `RELEASENOTES.md` – versionsspecifika release notes och installationsguide för 1.6.1
  - `README.md` – snabbstart och översikt
  - `CHANGELOG.md` – fullständig ändringslogg
  - `LICENSE` / `copyright` – licensfil
  - `manual/manual.pdf` (samt `manual/manual.tex` i release/källkod) – komplett användarmanual
  - `manual/protocol.pdf` (samt `manual/protocol.tex` i release/källkod) – protokollbeskrivning för Multi-op LAN v1
- **Mansidor:**
  - `man/man1/ueilogg.1`
  - `man/man1/dxcc.1`
- **Data- och integrationsfiler:**
  - `share/ueilogg/dxcc.txt` – färsk DXCC-tabell (hämtad via `./bin/dxcc update`)
  - `share/ueilogg/contests/*.contest` – alla 8 medföljande tävlingsregelfiler (`TEMPLATE`, `am-testen`, `cq-ww-cw`, `cq-ww-ssb`, `nac`, `sac-cw`, `sac-ssb`, `ssa-portabel`)
  - `share/applications/ueilogg.desktop` – skrivbordsgenväg
  - `install.sh` – installations- och avinstallationsskript (i portabel binärtarboll och `release-1.6.1/`)
- **Paketeringsrecept i källkodstarbollen (`packaging/`):**
  - `packaging/deb/control.in`
  - `packaging/rpm/ueilogg.spec.in`
  - `packaging/arch/PKGBUILD.in`
  - `packaging/alpine/APKBUILD.in`
  - `packaging/install.sh`
  - `packaging/ueilogg.desktop`
- **Integritetskontroll:**
  - `SHA256SUMS` – SHA-256-kontrollsummor för samtliga filer i `release-1.6.1/`

---

## Fas 1 – Förutsättningar & byggmiljö

Innan slutligt releasebygge ska byggmaskinen (Ubuntu/Debian) ha både **Hamlib-headers** (för CAT-stöd) och **TeX Live** (för PDF-manualerna).

### 1.1 Kontrollera nuvarande byggmiljö
```bash
./install_dependencies.sh --check
```

Kontrollera särskilt:
- [ ] `gcc`, `make`, `strip`, `pkg-config`, `dpkg-deb`, `sha256sum`, `tar`, `gzip` finns.
- [ ] `/usr/include/hamlib/rig.h` finns (krävs för att `-DHAVE_HAMLIB=1` ska aktiveras i release-binären!).
- [ ] `pdflatex` + svenska/typsnittspaket finns (krävs för `manual/manual.pdf` och `manual/protocol.pdf`).

### 1.2 Installera saknade beroenden (vid behov)
```bash
# Installerar bl.a. libhamlib-dev samt TeX Live för manual.pdf och protocol.pdf:
./install_dependencies.sh --latex -y
```
*(Eller manuellt på Ubuntu/Debian: `sudo apt update && sudo apt install -y libhamlib-dev texlive-latex-base texlive-latex-recommended texlive-latex-extra texlive-lang-european texlive-fonts-recommended texlive-fonts-extra`.)*

---

## Fas 2 – Version, dokumentation & DXCC-data

### 2.1 Verifiera versionsnummer och dokumentation
- [ ] Kontrollera `src/version.h`: `APP_VERSION` ska vara `"1.6.1"`.
- [ ] Kontrollera `RELEASENOTES.md`: höjdpunkter, uppgraderingsnoteringar, filtabell och installationskommandon för `1.6.1`.
- [ ] Kontrollera `CHANGELOG.md`: avsnitt `## [1.6.1] - 2026-12-24` är komplett (inkl. 278 tester, delat DX-kluster, `Ctrl+E` och `● CLU`).
- [ ] Kontrollera `README.md`, `man/ueilogg.1`, `man/dxcc.1` och `src/help.c` så att `1.6.1` och nya funktioner stämmer överens.
- [ ] Kontrollera att arbetskatalogen inte har oönskade temporära filer (`git status`).

### 2.2 Hämta färsk `dxcc.txt` för paketering
För att systeminstallationer (`.deb` och portabel tarball) ska inkludera en aktuell `dxcc.txt` i `share/ueilogg/dxcc.txt`:
```bash
make dxcc
./bin/dxcc update
cp ~/.ueilogg/dxcc.txt ./dxcc.txt
./bin/dxcc stat
```
*(Obs: `dxcc.txt` ska ligga i projektroten under paketeringen men inte nödvändigtvis committas i git om den är ignorerad i `.gitignore`.)*

---

## Fas 3 – Rent bygge, manualer & automatiserade tester

### 3.1 Rensa och konfigurera på nytt
```bash
make distclean
./configure --prefix=/usr --enable-hardening
```
Verifiera i utskriften och i `config.mk`:
- [ ] `CFLAGS` innehåller **`-DHAVE_HAMLIB=1`** och **`-DSYSTEM_DATA_DIR=\"/usr/share/ueilogg\"`**.
- [ ] `BUILD_MANUAL = 1`.

### 3.2 Bygg binärer, manualer och kör hela testsviten
```bash
make all protocol
make check
```
Kontrollpunkter:
- [ ] Kompilering helt utan varningar (`-Wall -Wextra`).
- [ ] `bin/ueilogg`, `bin/dxcc`, `bin/testing` skapade.
- [ ] `manual/manual.pdf` och `manual/protocol.pdf` genererade utan LaTeX-fel.
- [ ] `make check` rapporterar **278 av 278 tester godkända `[OK]`**.
- [ ] Verifiera dynamiska beroenden och CAT-stöd:
  ```bash
  ldd bin/ueilogg
  ./bin/ueilogg --version
  ./bin/dxcc --version
  ```

---

## Fas 4 – Bygg alla paket & komplett release-arkiv

### 4.1 Bygg komplett release lokalt (Ubuntu/Debian)
```bash
make release
```
Detta bygger automatiskt:
1. `release-1.6.1/bin/ueilogg` och `release-1.6.1/bin/dxcc` (strippade)
2. `release-1.6.1/man/man1/ueilogg.1` och `dxcc.1`
3. `release-1.6.1/manual/manual.pdf`, `protocol.pdf`, `manual.tex`, `protocol.tex`
4. `release-1.6.1/doc/RELEASENOTES.md`, `README.md`, `CHANGELOG.md`, `LICENSE`
5. `release-1.6.1/share/dxcc.txt`, `ueilogg.desktop`, `contests/*.contest`
6. `release-1.6.1/install.sh`
7. `dist/ueilogg-1.6.1.tar.gz` (källkodstarboll)
8. `dist/ueilogg-1.6.1-linux-x86_64.tar.gz` (portabel binärtarboll)
9. `dist/ueilogg_1.6.1_amd64.deb` (Debian/Ubuntu-paket)
10. `release-1.6.1/SHA256SUMS` samt `release-1.6.1.tar.gz`

### 4.2 Valfritt: Bygg paket för övriga Linux-distributioner
Källkodstarbollen `dist/ueilogg-1.6.1.tar.gz` innehåller alla paketeringsmallar under `packaging/`. Om RPM-, Arch- eller Alpine-paket ska bifogas i releasen, bygg dem på respektive plattform eller i container:

- **Fedora / RHEL / Rocky / AlmaLinux / openSUSE (`.rpm`):**
  ```bash
  # Kräver rpm-build + byggberoenden (gcc, make, pkgconf, ncurses-devel, libcurl-devel, sqlite-devel, hamlib-devel)
  make rpm
  ```
- **Arch Linux / Manjaro / EndeavourOS (`.pkg.tar.zst`):**
  ```bash
  # Körs som vanlig (icke-root) användare med base-devel + hamlib
  make archpkg
  ```
- **Alpine Linux (`.apk`):**
  ```bash
  # Kräver alpine-sdk
  make apk
  ```
Om extra paket byggs i efterhand, kopiera in dem i `release-1.6.1/packages/`, regenerera `SHA256SUMS` och packa om `release-1.6.1.tar.gz`:
```bash
(cd release-1.6.1 && find . -type f ! -name SHA256SUMS | sort | sed 's|^\./||' | xargs sha256sum > SHA256SUMS)
tar -czf release-1.6.1.tar.gz release-1.6.1
```

---

## Fas 5 – Verifiering av paket & installation på målplattform

### 5.1 Kontrollera `.deb`-paketet
```bash
dpkg-deb -I dist/ueilogg_1.6.1_amd64.deb
dpkg-deb -c dist/ueilogg_1.6.1_amd64.deb
```
Verifiera att följande finns i paketet:
- [ ] `Version: 1.6.1`, `Architecture: amd64`, korrekta `Depends` och `Recommends: libhamlib4t64 | libhamlib4`.
- [ ] `/usr/bin/ueilogg`, `/usr/bin/dxcc`
- [ ] `/usr/share/ueilogg/dxcc.txt` och `/usr/share/ueilogg/contests/*.contest` (8 filer)
- [ ] `/usr/share/man/man1/ueilogg.1`, `/usr/share/man/man1/dxcc.1`
- [ ] `/usr/share/applications/ueilogg.desktop`
- [ ] `/usr/share/doc/ueilogg/{README.md,CHANGELOG.md,RELEASENOTES.md,manual.pdf,protocol.pdf,copyright}`

Testa skarp installation (gärna i en ren Ubuntu/Debian-VM eller container):
```bash
sudo apt install ./dist/ueilogg_1.6.1_amd64.deb
ueilogg --version
dxcc stat
man -w ueilogg
man -w dxcc
```

### 5.2 Kontrollera portabel binärdistribution (`install.sh`)
```bash
rm -rf /tmp/ueilogg-bin-test /tmp/ueilogg-stage
mkdir -p /tmp/ueilogg-bin-test
tar -xzf dist/ueilogg-1.6.1-linux-x86_64.tar.gz -C /tmp/ueilogg-bin-test
/tmp/ueilogg-bin-test/ueilogg-1.6.1-linux-x86_64/install.sh --prefix=/tmp/ueilogg-stage
/tmp/ueilogg-stage/bin/ueilogg --version
/tmp/ueilogg-stage/bin/dxcc lookup SM5UEI
/tmp/ueilogg-bin-test/ueilogg-1.6.1-linux-x86_64/install.sh --prefix=/tmp/ueilogg-stage --uninstall
rm -rf /tmp/ueilogg-bin-test /tmp/ueilogg-stage
```

### 5.3 Kontrollera källkodstarbollen
```bash
rm -rf /tmp/ueilogg-src-test
mkdir -p /tmp/ueilogg-src-test
tar -xzf dist/ueilogg-1.6.1.tar.gz -C /tmp/ueilogg-src-test
(cd /tmp/ueilogg-src-test/ueilogg-1.6.1 && ./configure && make && make check)
rm -rf /tmp/ueilogg-src-test
```

### 5.4 Verifiera kontrollsummor
```bash
(cd release-1.6.1 && sha256sum -c SHA256SUMS)
```

### 5.5 Snabb funktionstest (smoke test) i terminalen
- [ ] Starta `ueilogg` i ny/temporär databas (`ueilogg -l test161.sq3`), kontrollera att titelraden visar `UEI-Logg v1.6.1`.
- [ ] Testa `F5`-uppslag (QRZ / tidigare loggrad), `Ctrl+P` (OP-byte), `Ctrl+G` (Ringläge), `Ctrl+E` (Filtrera logg), `Ctrl+V` (Display Mode), bottenlist med `^W`/`^G`/`^E` och `F9` (hjälp). Kontrollera `● CLU` i topplisten.
- [ ] Kontrollera `F12` → *Radiostyrning (CAT)* så att CAT-stöd är inkompilerat.
- [ ] Rensa temporär testdatabas `~/.ueilogg/test161.sq3` efter testet.

---

## Fas 6 – Git-taggning & publicering (avvaktas tills beslut tas)

> **Beslutspunkt innan taggning:** `main` och `dev` pekar på samma commit. Tagga `v1.6.1` först när releaseförberedelserna är committade och paketen är verifierade.

### 6.1 Commit av releaseförberedelser
```bash
git status
git add RELPLAN.md RELEASENOTES.md CHANGELOG.md Makefile packaging/
git commit -m "Förbered release 1.6.1 (RELEASENOTES, körplan och paketering)."
git push
```

### 6.2 Taggning (när mål-gren är bestämd)
```bash
# Alternativ A: Tagga på aktuell gren (dev)
git tag -a v1.6.1 -m "UEI-Logg 1.6.1"
git push origin v1.6.1

# Alternativ B: Merga dev -> main först och tagga på main
# git checkout main && git merge dev && git push origin main
# git tag -a v1.6.1 -m "UEI-Logg 1.6.1" && git push origin v1.6.1
```

### 6.3 Publicera GitHub Release (`v1.6.1`)
1. Skapa en ny Release på GitHub för taggen **`v1.6.1`** med titel **`UEI-Logg 1.6.1`**.
2. Klistra in innehållet från **`RELEASENOTES.md`** som releasebeskrivning.
3. Ladda upp följande artefakter som release-filer:
   - `dist/ueilogg_1.6.1_amd64.deb`
   - `dist/ueilogg-1.6.1-linux-x86_64.tar.gz`
   - `dist/ueilogg-1.6.1.tar.gz`
   - `release-1.6.1.tar.gz`
   - `release-1.6.1/manual/manual.pdf`
   - `release-1.6.1/manual/protocol.pdf`
   - `release-1.6.1/SHA256SUMS`
   - *(samt ev. byggda `.rpm` / `.pkg.tar.zst` / `.apk`-paket)*
4. Städa byggartefakter efter publicering vid behov (`make clean`).
