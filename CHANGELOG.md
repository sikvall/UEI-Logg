# Ändringslogg (CHANGELOG)

Alla betydande ändringar i **UEI-Logg** dokumenteras i denna fil.
Formatet baseras på [Keep a Changelog](https://keepachangelog.com/sv/1.1.0/) och projektet följer [Semantic Versioning](https://semver.org/lang/sv/).

---

## [1.2.0] - 2026-12-07

### Tillagt
- **Radiostyrning (CAT) via Hamlib**:
  - Bakgrundstråd (`src/rig_cat.c`/`h`) med mjuk dynamisk laddning av `libhamlib.so.4` via `dlopen()` så att `ueilogg` alltid startar och fungerar även utan Hamlib (gråas då ut som `"Hamlib saknas"` i `F12`), medan `.deb`-paketet inkluderar `libhamlib4t64 | libhamlib4` i `Depends`.
  - Realtidssynk Radio $\rightarrow$ Logg med strikt frekvensavrundning till `MMMM.KKK` (exakt 3 decimaler), valbara pollningsintervall ända ned till `20 ms (Realtid)` och `50 ms (Jättesnabb)` med dynamisk UI-uppdateringstakt, skydd mot överskrivning vid redigering av befintliga QSO samt omedelbar återställning efter redigering.
  - Asynkron frekvens-QSY från DX-klustret (enkelklick eller `Enter`, exakt Hz till radion, lämnar trafiksättet orört), manuell QSY från QSO-formuläret med `Enter`/`Tab`/pilar eller bandväljare (aldrig vid redigering av befintligt QSO, sprider aldrig `USB-D`/`DATA` automatiskt vid band-/frekvensbyte), valfri automatisk antennavstämning (`ATU vid bandbyte` via `RIG_OP_TUNE`, default avstängt) samt exakt 0,1 kHz vid spottning (`Ctrl+S`).
  - Kompletta trafiksättsregler: `LSB`, `USB`, `CW`, `AM`, `FM`, `RTTY`, digitala moder (`FT8`/`FT4` $\rightarrow$ `PKTUSB` med `USB`-fallback), `SSB` (`< 9 MHz` $\rightarrow$ `LSB`, `>= 9 MHz` $\rightarrow$ `USB`, **60 m** alltid `USB` som standard) samt `R-SSB` (omvänt sidband).
  - Robust USB-hotplug och återanslutning: stänger av Hamlib-cachen (`cache_timeout=0`), övervakar serieportens enhetsnod (`stat`/`st_rdev`) och hårda I/O-fel för omedelbar nedkoppling vid urdragen USB-kabel samt återansluter automatiskt varje sekund med `/dev/serial/by-id/`-fallback (hittar tillbaka även om Linux byter `/dev/ttyUSB0` $\rightarrow$ `/dev/ttyUSB1`).
  - Dedikerad helskärmssida för Radioinställningar (`src/rig_settings.c`/`h`, nås via `F12` $\rightarrow$ `F4` eller klick på `● CAT`) med sökbar modellväljare (`F3`), enhetsskanner (`F3` på `Enhet/Adress`), IC-7300 som förvald referensmodell (`3073`), hexadecimalt tolkad CI-V-adress (`94`, `94h`, `0x94`), `rigctld`/`flrig`-stöd, `dialout`/`newgrp dialout`-kontroll och flimmerfri live-debugruta (`>` skickat, `<` mottaget, `F5`/`F6`/`F7`).
  - Radioindikator (`● CAT`) i översta statusraden med grön plupp när radion är ansluten och grå plupp när den inte är ansluten, anpassad för alla 16 färgteman + eget tema.
  - Ny `F9`-hjälpflik `[8] Radio`, uppdaterade `configure`, `install_dependencies.sh`, `packaging/deb/control.in`, `packaging/install.sh`, `README.md`, `man/ueilogg.1`, `manual/manual.tex` samt 8 nya enhets- och `RIG_MODEL_DUMMY`-integrationstester (totalt 136 tester i `bin/testing`).
- **Fullständig musstyrning (kan slås av/på i `F12`, default på)**:
  - Klick på valfritt fält i QSO-inmatningen, `● CAT` i statusraden (öppnar Radioinställningar), `[TID FRYST]`/`[LIVE UTC]` (startar klockan live) samt samtliga funktionstangenter i bottenraden.
  - **DX-Klustret**: Enkelklick väljer direkt spot och QSY:ar radion; klick på titelraden togglar bandfiltret; mushjul skrollar.
  - **Tidigare QSO**: Enkelklick markerar rad, dubbelklick plockar upp QSO:t i formuläret för redigering, **högerklick** togglar mellan Ny (`✗`) och Hanterad (`✓`), mushjul bläddrar loggen.
  - Enhetligt musstöd även i bandväljaren, inställningar (`F12`), Radioinställningar (`F4`) inkl. modellväljare/portskanner, hjälpdialog (`F9`) och fildialog.
  - Ny inställning `Musstyrning` (`MOUSE_ENABLED=1|0` i `~/.ueilogg/station.conf`) samt 4 nya hitbox-/mus-enhetstester (totalt 140 tester i `bin/testing`).
- Portabelt POSIX-installationsskript (`packaging/install.sh`) inkluderat i `make release` och `make tarball` med automatisk system-/XDG-/FHS-/BSD-detektering, `--uninstall` och `ldd`-kontroll.
- Arkitektur- och specifikationsdokument ([PROJECT.md](PROJECT.md)) för radiostyrning (CAT) via Hamlib.

### Ändrat
- **Omedelbar applicering på inställningssidorna**: Ändrade val och reglage i både huvudinställningarna (`F12`) och Radioinställningarna (`F12` $\rightarrow$ `F4`) appliceras och sparas nu omedelbart till `~/.ueilogg/station.conf` utan att vänta på `F2` eller `F12`.
- Omformaterat samtliga `.c`- och `.h`-filer enligt Linux Kernel Coding Style (tabbindrag, K&R-klammerparenteser, `switch`/`case`-justering).
- Höjt versionsnummer till `1.2.0` inför ny minor-utgåva.

### Rättat
- Isolerat `bin/testing` (`make check`) till en temporär `HOME`-katalog så att automatiserade tester aldrig kan röra eller skriva över användarens `~/.ueilogg/station.conf` eller databaser.
- Bandbyte i bandväljaren (`run_band_dropdown`) fryser inte längre UTC-klockan och räknas inte som ett påbörjat QSO; eliminerade även flimmer ("flappande") i bandväljaren.
- Föregående DX-klusterspots fält rensas nu rent när man klickar på nästa spot så länge man inte börjat skriva i formuläret.

---

## [1.1.1] - 2026-12-05

### Ändrat
- **Utvidgad RST-kolumn i Tidigare QSO**: RST-kolumnen är nu 11 tecken bred så att utökade signalrapporter som `59+10/59+25` visas utan trunkering.
- **Ny/Hanterad-markering längst till vänster**: Flyttade `Ny`-kolumnen (`✓`/`✗`) till första kolumnen till vänster om QSO-numreringen (`#`) i Tidigare QSO och frigjorde motsvarande utrymme på högerkanten.
- **Tydligare markering av nya QSO**: Nya/ohanterade QSO (`handled == 0`) har nu en diskret ljusare bakgrundsfärg i logglistan (inkl. statusmarkör och eventuell noteringsrad) i samtliga 16 färgteman.
- Höjt versionsnummer till `1.1.1`.

---

## [1.1.0] - 2026-11-25

### Tillagt
- **Inbyggt DX-Kluster (DXSpider / W3LPL)**:
  - Vertikal sidopanel till vänster (12 teckens innerbredd för anropssignaler och frekvens i kHz).
  - Toggla visning med **F1** eller **Ctrl+D** (kopplar upp vid aktivering och kopplar ned vid stängning).
  - **Fokus och navigering med Ctrl+K**: Hoppa till klusterfönstret för att bläddra upp och ned bland spots med piltangenterna, och tryck **Ctrl+K** eller **Esc** för att återgå dit man kom ifrån.
  - **Direktöverföring med Enter**: Tryck **Enter** på en markerad spot för att överföra anropssignal och frekvens direkt till QSO-inmatningen och ställa markören i RST T-fältet.
  - **Enhetligt färgschema**: Klusterrutan använder samma färgschema och markeringsfärg som i QSO-tabellen (`CP_LOG_ROW` och `CP_LOG_SELECTED`), med gråmarkering för körda stationer och gulmarkering under 5 minuter för nya stationer.
  - **Spottning & flödesstyrning**: Inaktiverat XON/XOFF mjukvaruflödesstyrning (`IXON`) i terminalen så att **Ctrl+S** inte fryser terminalen, och gjort nätverkssändning asynkron (`MSG_DONTWAIT | MSG_NOSIGNAL`) utan låsblockering.
  - Asynkron telnet-anslutning (`dxc.w3lpl.net`, primär port 7373, fallback port 23) med automatisk inloggning med stationens anropssignal och bakgrundstråd (`pthread`).
  - Automatisk rapportering av egen Maidenhead-lokator (`set/qra`) och DXCC (`set/dxcc`) vid inloggning om de är ifyllda i stationsinställningarna.
  - Automatisk återanslutning med återförsök vid timeout eller tappad förbindelse.
  - Visar spottade anropssignaler sorterade i frekvensordning med lägsta frekvensen överst och frekvens under varje signal.
  - Tangenten **Ctrl+B** togglar bandfilter (endast aktuellt band i loggen vs. alla band).
  - Tangenten **Ctrl+S** spottar aktuell inmatad anropssignal och frekvens direkt till DX-Klustret.
  - Inställningar i `station.conf` för visning, bandfilter, klustervärd och port (`SHOW_CLUSTER`, `CLUSTER_BAND_FILTER`, `CLUSTER_HOST`, `CLUSTER_PORT`).
  - Utökad testsvit med automatiserade enhetstester för telnet- och spot-parsning, frekvenssortering, färgregler, bandfiltrering, login-kommandon och spot-överföring.

### Ändrat
- Höjt versionsnummer till 1.1.0.
- Flyttat bygginformation (byggdatum, kompilator) från den översta menyraden till inställningsfönstret (F12) för en renare titelrad.
- Uppdaterat den inbyggda hjälpdialogen (F9) med en dedikerad flik för DX-Klustret samt manualen och manualsidan (man 1 ueilogg).

---

## [1.0.1] - 2026-11-23

### Tillagt
- **GNU-kompatibel konfigurering (`./configure`)**:
  - Stöder standardflaggor enligt GNU Coding Standards (`--prefix`, `--exec-prefix`, `--bindir`, `--datarootdir`, `--datadir`, `--docdir`, `--mandir`, `--enable-debug`, `--enable-werror`, `--enable-static`/`--disable-static`, `--enable-manual`/`--disable-manual` samt miljövariabler som `CC`, `CFLAGS`, `CPPFLAGS`, `LDFLAGS`, `PKG_CONFIG`, `STRIP`, `PDFLATEX`).
  - Kontrollerar C11-kompilator, `pkg-config`-flaggor (`ncursesw`, `libcurl`, `sqlite3`), headers, länkning och `pdflatex`.
  - Genererar `config.mk`, `config.status` (`--recheck`) och `config.log`.
- **Paketering för flera Linux-distributioner (`dist/`)**:
  - `make package` / `make pkg`: Identifierar automatiskt plattformens paketeringsverktyg (`dpkg-deb`, `rpmbuild`, `makepkg`, `abuild` eller portabel tarball).
  - `make deb`: Debian / Ubuntu / Linux Mint (`.deb`, inkl. dynamiska runtime-beroenden i `packaging/deb/control.in`).
  - `make rpm`: RHEL / Fedora / Rocky Linux / AlmaLinux / CentOS / openSUSE (`.rpm` och `.src.rpm` via `packaging/rpm/ueilogg.spec.in`).
  - `make archpkg`: Arch Linux / Manjaro / EndeavourOS (`.pkg.tar.*` via `packaging/arch/PKGBUILD.in`).
  - `make apk`: Alpine Linux (`.apk` via `packaging/alpine/APKBUILD.in`).
  - `make dist` och `make tarball`: Ren källkodstarboll respektive portabel binärtarboll.
- **Installation & skrivbordsgenväg**:
  - Lagt till `make install`, `make install-strip`, `make uninstall` och skrivbordsfilen `packaging/ueilogg.desktop`.
- **Lagring och databasval i `~/.ueilogg/`**:
  - Samlar användarspecifika filer (`station.conf`, `dxcc.txt`, `qsolog.sq3`) i `~/.ueilogg/`.
  - Ny inställning för att välja eller skapa ny SQLite3-databas direkt i inställningsmenyn (`F12` och `F3`), med automatisk migrering och isolering per databas.
- **Centraliserad versionshantering (`src/version.h`)**:
  - Applikationsnamn, versionsnummer (`APP_VERSION`) och byggdatum (`APP_BUILD_DATE`) visas enhetligt i titelrad, CLI (`--version`) och byggskript.
- **Ändringslogg**: Lagt till denna `CHANGELOG.md` och inkluderat den i dokumentationsinstallation och källkodstarboll.
- **Manualsidor (`man`)**: Lagt till riktiga manualsidor i sektion 1 ([man/ueilogg.1](man/ueilogg.1) och [man/dxcc.1](man/dxcc.1)) med installation till `$(MANDIR)/man1` samt stöd i paketmålen (`.deb`, `.rpm`, Arch, Alpine, tarball och `make dist`).

### Ändrat
- **Utdata till `bin/`**: Flyttade kompilerade binärer till `bin/ueilogg`, `bin/dxcc` och `bin/testing` (med bibehållna bekvämlighetsmål `make ueilogg`, `make dxcc`, `make testing` samt `make check` och `make distclean`).
- **Dynamisk länkning som standard i `Makefile`**: Växlat från `-static` till dynamisk systemlänkning (`-lncursesw -lcurl -lsqlite3 -lm -pthread -ldl`) för bred kompatibilitet på bl.a. RHEL, Fedora, Arch och openSUSE.
- **Utökat beroendeskript (`install_dependencies.sh`)**: Stöd för Debian/Ubuntu, Red Hat/Fedora/RHEL/Rocky/AlmaLinux, Arch/Manjaro, openSUSE/SLES, Alpine och Void Linux (inkl. `pkg-config`/`pkgconf`, `--dry-run`, `--latex` och verifiering av byggmiljö).
- **Tomma RST-fält sparas blankt**: När `Auto RST 59/59` är avstängt (eller fält lämnas tomma) sparas och importeras blankt RST utan tvångsifyllning.
- **Refaktorisering & dokumentation**: Dedup-städning av hjälpfunktioner i `src/` samt uppdaterade `README.md` och `manual/manual.tex` (totalt 113 automatiserade enhetstester i `bin/testing`).

### Rättat
- **UTF-8/QTH vid QRZ-import**: Rättade trunkering av QTH och andra UTF-8-fält (t.ex. Å, Ä, Ö) vid import av ADIF från QRZ.COM.

---

## [1.0.0] - 2026-11-17

### Tillagt
- **Terminalgränssnitt (TUI) i C11 & `ncursesw`**:
  - Fullt UTF-8-stöd (inkl. svenska Å, Ä, Ö med teckenbaserad markörpositionering och klippning).
  - Kompakt 4-raders QSO-inmatningsformulär med snabbnavigering (`Tab`, `Shift+Tab`, pilar, `Home`/`End`, `Del` för rensning och automatisk rensning av förifyllt fält vid skrivning).
  - Responsiv loggradstabell med dynamisk kolumnprioritering och QTH-expansion beroende på terminalbredd.
  - Live-statistikruta (antal QSO, unika signaler, DXCC, 4-teckens lokatorer, bandland, QSO/h) samt rymdvädersbox från `hf.avitec.se` med K/Kp, SFI, SSN, solvind, röntgenflöde och DX/NVIS-rekommenderade band.
- **SQLite3 & ADIF 3.1.8 & CSV-export**:
  - Persistent SQLite3-lagring med Write-Ahead Logging (WAL), indexering, automatisk ADIF-migrering och automatisk Latin-1-till-UTF-8-sanering.
  - ADIF-import och -export (`F5`/`F6` i inställningar) med interaktiv fildialog (`src/file_dialog.c`), dubblettkontroll och exportlägen för alla, endast nya eller markerade rader (`Ins`).
  - **CSV-export**: Exporterar fälten i exakt samma ordning som loggraderna (`#`, `Datum`, `Tid`, `Signal`, `Frekvens`, `Band`, `Mode`, `RST`, `Namn`, `QTH`, `QRB`, `QUJ`, `Lokator`, `DXCC`, `Notering`) med UTF-8 BOM och RFC 4180-citering för Excel, Google Docs och LibreOffice.
- **QRZ.COM-integration**:
  - Asynkront signaluppslag via XML Data Service med lägen `Av`, `Auto` och `Manuell` (`F5`).
  - Direktloggning mot QRZ.COM Logbook API (`Av`, `Automatisk` vid Enter, `Manuell` via `Ctrl+L`).
  - Tvåvägssynkronisering i inställningsmenyn: **Synka till QRZ.COM** (laddar upp ohanterade QSO) och **Synka från QRZ (`F8`)** (hämtar, XML/HTML-avkodar och sammanfogar utan dubbletter).
- **DXCC, QRB & QUJ**:
  - Realtidsuppslag av DXCC-entitet från `dxcc.txt` samt fristående CLI-verktyg `dxcc` (`update`, `stat`, `lookup`, `version`, `help`).
  - Avståndsberäkning (`QRB` i km) och kompassbäring (`QUJ` i grader) från Maidenhead-lokator eller QTH, med omräkning via `F7`.
- **Färgteman & profilereditor**:
  - 16 färgteman (med **UEI-tema** som default, inklusive Ambra, Solarized Dark, Dracula, Militärradio och Monokrom gråskala) samt interaktiv färgprofilseditor (`F7` i inställningar).
- **Logghantering & dokumentation**:
  - Ändra ordning på loggrader (`w`/`s`), cykla radbakgrundsfärg (`c`), markera alla som hanterade (`F7`), flervalsmarkering (`Ins`) och fritextfiltrering (`F3`/`Ctrl+F`, `Esc`).
  - Inbyggd hjälpdialog (`F9`), komplett användarmanual i LaTeX/PDF (`manual/manual.tex`) och fristående automatiserad testsvit (`tests/test_main.c`).

### Ändrat & Rättat
- Högerställd frekvenskolumn i loggtabellen med låst decimalpunkt på fast kolumnposition, samt stöd för både `HH:MM` och `HHMM` vid tidsinmatning och omstart av UTC-klockan med `F2`.
- Maskering av QRZ-lösenord och QRZ API-nyckel som `**********` i inställningsvyn när de inte redigeras.
- Rättade att `auto_rst_59`-inställningen respekteras när man lämnar `Mode`-fältet.
- Rättade rymdvädershämtningen från `hf.avitec.se` (tvingad IPv4-uppslagning, `Accept-Encoding` samt snabbare 30-sekunders omförsök vid initialt fel).
- Tog bort kvarvarande referenser till SM Callbook från gränssnitt och dokumentation.
