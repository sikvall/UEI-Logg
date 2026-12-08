# Ändringslogg (CHANGELOG)

Alla betydande ändringar i **UEI-Logg** dokumenteras i denna fil.
Formatet baseras på [Keep a Changelog](https://keepachangelog.com/sv/1.1.0/) och projektet följer [Semantic Versioning](https://semver.org/lang/sv/).

---

## [1.2.2] - 2026-12-08

### Tillagt
- **Säker radering (`F8`) med bekräftelsedialog & QRZ.COM `ACTION=DELETE`**: `F8` i loggraderna (enskild rad eller flera rader markerade med `INS`) visar nu alltid en tydlig bekräftelsedialog (`[J]` radera, `[L]` endast lokalt vid QRZ-radering, `[N/Esc]` avbryt). När `Direktlogg QRZ.COM = Automatisk` är aktivt raderas motsvarande poster även på QRZ.COM via lagrat `qrz_logid` (`APP_QRZLOG_LOGID`). Vid nätverks-/API-fel avbryts även den lokala raderingen så inget `LOGID` går förlorat.

### Åtgärdat
- **Tillförlitligare musklick i DX-klustret och hela gränssnittet**: Ersatte `ncurses` `mouseinterval(160)` med `mouseinterval(0)` och mjukvarubaserad dubbelklicksdetektering (`UiDoubleClickState` / `tui_check_double_click()`) så att enkelklick aldrig fördröjs eller tappas vid smårörelser eller långsamma klick.
- **Klusterbuffert för upp till 256 spots**: Ökade klusterbufferten i `src/main.c` från 64 till `MAX_CLUSTER_SPOTS` (256) för både mushjulsskrollning och spotval.
- **Autodetektering av Hamlib i `Makefile`**: Byggen utan `./configure` (`config.mk`) detekterar nu automatiskt `/usr/include/hamlib/rig.h` och aktiverar `-DHAVE_HAMLIB=1`.

### Ändrat
- **Respottade stationer markeras omedelbart som nya**: När en station som redan finns i klustret spottas på nytt (inkl. egna spots via `Ctrl+S`) markeras den omedelbart som ny i 3 minuter även om signalen finns i loggen.
- **Kodrensning & struktur**: Införde `MainScreenView` för `draw_main_screen()`, tog bort oanvänd SM Callbook-kod (`callbook.c/h`, `smcb_enabled`) samt 9 oanvända hjälpfunktioner och kompilatorvarningar (`-Werror`-rent).
- Utökade testsviten till **142/142** godkända tester och höjde versionsnumret till `1.2.2`.

---

## [1.2.1] - 2026-12-07

### Tillagt
- **`Ctrl+T` för manuell ATU-tuning**: I inmatningsrutan skickar `Ctrl+T` nu ett asynkront ATU Tune-kommando (`RIG_OP_TUNE`) direkt till radion när CAT är aktiverat och anslutet (`rig_cat_tune_async()`).
- **Frekvensstegning med `Ctrl+Piltangenter`**: I inmatningsrutan stegar `Ctrl+Höger` / `Ctrl+Vänster` frekvensen `+1 kHz` / `-1 kHz` och `Ctrl+Upp` / `Ctrl+Ned` `+5 kHz` / `-5 kHz`, samt skickar QSY till radion när CAT/CI-V är anslutet.
- **Utökad onlinehjälp (`F9`) för CAT/CI-V & kontextuell öppning**: Fliken `[8] Radio` dokumenterar nu samtliga 15 fält på inställningssidan för radiostyrning, synkronisering, `Ctrl+T`, USB-hotplug och live-debug. `F9` är nu tillgängligt direkt både i Inställningar (`F12`, öppnar `[6] Inställningar`) och i Radio/CAT-inställningar (`F12` → `F4`, öppnar `[8] Radio`).
- **Hexdump-visning (`hex |ASCII|`) i live-debugrutan**: All TX/RX-trafik i Radio/CAT-debugrutan visas nu med hexkoder till vänster och motsvarande justerad ASCII-kolumn (`|...|`) till höger som i ett hexdump-program, anpassad efter terminalfönstrets bredd.

### Ändrat
- **DX-kluster highlight i tre nivåer (3 minuter)**: Nya spots (inklusive när signaler laddas första gången) visas tydligt ljusare (kritvit fet text i UEI-tema, ljus fet highlight i övriga teman) under 3 minuter (180 s); efter 3 minuter får de normal (ej fet) färg, och stationer som redan finns i loggen tonas ned (grå/dim).
- Höjt versionsnummer till `1.2.1`.

### Åtgärdat
- **Tillförlitligare ATU-avstämning vid bandbyte**: Ökad stabiliseringstid efter bandbyte (`300 ms` före `RIG_OP_TUNE`, `50 ms` före `rig_set_mode`), upp till 3 automatiska omförsök (`250 ms` mellanrum) om radion svarar upptagen/CI-V NG, direkt frekvensavläsning om `prev_band` saknas direkt efter anslutning samt `2000 ms` pollpaus under pågående avstämning.

---

## [1.2.0] - 2026-12-07

### Hamlibsupport för rigstyrning
- Kan nu pratat CAT/CI-V med alla radioapparater som HamLib stöder.
- Nya funktioner, enter på klusterrad ställer in radion till rätt frekvens
- Ändra frekvens, mode mm på radion så ställer logprogrammet in sig efter det
- Byter du band kan du också slå på en ATU tuningsignal så radion automatiskt tunar
- Ny inställningssida för att prata med radion där du kan fylla i det som behövs för att få kontakt.

### Support för mus
- Enkel mussupport, klicka på loggrader, inmatningsfält eller i klusterlistan
- Klicka på spot i klustret och data förs över till inmatningsfältet
- Dubbelklicka på loggrad så förs den över för redigering
- Högerklicka på loggrad för att växla mellan Ny/Hanterad

### Buggfixar
- Som vanligt ett helt gäng med olika buggfixar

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
