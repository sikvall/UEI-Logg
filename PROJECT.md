# PROJECT.md – Arkitektur & Teknisk Specifikation för UEI-Logg

Detta dokument utgör den tekniska arkitektur-, modul- och planeringsreferensen för **UEI-Logg** (`v1.7.2`).

---

## 1. Projektöversikt & nuvarande arkitektur

- **Applikation**: **UEI-Logg** (v1.7.2, byggdatum definieras centralt i `src/version.h`) – textbaserat (TUI) amatörradiologgprogram i C11 för Linux/POSIX-terminaler med fullt UTF-8-stöd (inkl. svenska Å, Ä, Ö).
- **Kodstil**: **Linux Kernel Coding Style** (Linus Torvalds) – tabbindrag (`8` kolumner), K&R-klammerparenteser (funktioners `{` på egen rad i kolumn 0), `case`/`default` på samma indragsnivå som `switch`, enbart C-kommentarer (`/* ... */`), inga avslutande blanksteg.
- **Kärnbibliotek & versionskrav**: `ncursesw` (≥ 5.9, rekommenderat ≥ 6.0 för ABI 6 / `BUTTON5_PRESSED`, UTF-8 TUI), `sqlite3` (≥ 3.7.0, lokal WAL-databas och Online Backup API i `~/.ueilogg/`), `libcurl` (≥ 7.32.0 med SSL/HTTPS-stöd för QRZ.COM, rymdväder och DXCC-uppdatering), `libhamlib4` (Hamlib 4.x ABI ≥ 4.0, < 5.0, valfritt, laddas mjukt vid körning via `dlopen("libhamlib.so.4")`), `pthread`, `libm`, `libdl` samt C11 `<stdatomic.h>` (GCC ≥ 4.9 / Clang ≥ 3.6).
- **Trådmodell**:
  - **Huvudtråd** (`src/main.c`, `src/tui.c`, `src/settings.c`, `src/rig_settings.c`, `src/local_spot.c`): Äger all `ncurses`-ritning, `get_wch()` samt musstyrning (`KEY_MOUSE` + hitbox-tabell `MainScreenHitboxes`). Får **aldrig** blockeras av nätverks- eller serieports-I/O. `src/local_spot.c` håller den lokala spottinglistan för `Ctrl+N` i huvudtråden. Spots delas över LAN med `LOCAL_SPOT` och går aldrig till ett DX-kluster. I DX-läge syns spotten tills stationen körs på samma band efteråt, även om den redan finns i loggen. Redan körd på samma band visas grå. På annat band visas spotten. I Contest Mode ligger spotten kvar och färgas DUPE enligt tävlingsregeln. Highlight varar 3 minuter och spotten försvinner efter 30 minuter. Databasbyte tömmer listan.
  - **Bakgrundstrådar**:
    - `src/space_weather.c` – asynkron hämtning av rymdväder och HF-konditioner från JSON-API:t på `https://hf.avitec.se/api/all`.
    - `src/dxcluster.c` – asynkron telnet-klient mot DXSpider/W3LPL (`dxc.w3lpl.net:7373`, fallback port `23`) med automatisk återanslutning och icke-blockerande spottning (`Ctrl+S`).
    - `src/qrz.c` – asynkrona anropssignalsuppslag (QRZ.COM XML Data Service) samt direktloggning och tvåvägssynkronisering mot QRZ Logbook API.
    - `src/net_sync.c` – Multi-op LAN-mesh. UDP-upptäckt, TCP-sessioner och löpnummerkoordinator körs i en bakgrundstråd. SQLite skrivs bara från huvudtråden. Protokollkodning och HMAC ligger i `src/net_sync_proto.c`.
    - `src/rig_cat.c` – Hamlib CAT/CI-V-bakgrundstråd med kontinuerlig pollning (ned till `20 ms`), kalibrerad S-meteravläsning (`RIG_LEVEL_STRENGTH`, 3/6 dB/S, HF `-73 dBm` / VHF `-93 dBm`) med peak-hold (2,0 s hålltid, 3 dB/s fall, QSY-reset > 5 kHz), brusgolvsmarkör (lägsta nivå i glidande 30 s-fönster) och avläsning i dBm + S-enhet, automatisk TX-uteffektsmätning (W och dBm) under PTT (`rig_get_ptt` + `RIG_LEVEL_RFPOWER_METER_WATTS`/`RIG_LEVEL_RFPOWER_METER` + `rig_power2mW`, 5-punkters glidande medelvärde och PEP peak-hold), asynkron QSY, `Ctrl+T` ATU-tuning (`RIG_OP_TUNE`), `Ctrl+Piltangenter` för frekvensstegning (`±1 kHz` / `±5 kHz`), USB-hotplug med `/dev/serial/by-id/`-fallback och flimmerfri hexdump-debugruta (`>` TX / `<` RX).
  - All datautväxling mellan bakgrundstrådar och huvudtråd sker via `pthread_mutex_t`-skyddade tillstånd och sekvensräknare.
- **Radiostyrning (CAT / Hamlib)**:
  - Stöder över 400 radiomodeller (förval: **Icom IC-7300**, modell `3073`) samt nätverksdaemons (`rigctld`, `flrig`).
  - Laddar `libhamlib.so.4` dynamiskt via `dlopen()` så att `ueilogg` alltid startar och fungerar även om Hamlib inte är installerat.
  - Dedikerad helskärmsinställningssida (`F12` → *Radiostyrning* / klick på `● CAT`) med sökbar modellväljare, serieportsskanner, CI-V-adress, DTR/RTS (säkert förval `Av`) och live-debugruta i hexdump-format (`hex |ASCII|`).
- **Integrerad musstyrning**:
  - Aktiveras/avaktiveras i `F12` (`MOUSE_ENABLED`, default `1`).
  - Bygger på en uppdaterad hitbox-tabell (`MainScreenHitboxes` i `src/tui.h` / `src/tui.c`) för klick på inmatningsfält, bottenlisten (en eller två rader beroende på bredd), `● CAT`-indikator, DX-klusterspots (enkelklick väljer och QSY:ar), loggrader (enkelklick markerar, dubbelklick redigerar, högerklick växlar Ny `✗` / Hanterad `✓`) samt mushjulsskrollning i logg, kluster, fildialog och hjälp.
- **Lagring & datamodell**:
  - Användardata lagras samlat i `~/.ueilogg/`:
    - `qsolog.sq3` (standarddatabas, valbar/bytbar i `F12` eller via `-l` / `--logfile`) – SQLite3 i **WAL-läge** (`PRAGMA journal_mode=WAL`) med `busy_timeout=5000 ms`, tabellen `qsos` (18 kolumner inkl. `handled`, `color` och `qrz_logid`) och index på `call`, `(qso_date, time_utc)`, `band` och `handled`. Automatisk engångsmigrering från `qsolog.adi` och Latin-1-till-UTF-8-sanering.
    - `station.conf` – nyckel=värde-konfiguration (sparas atomärt med rättighet `0600` i katalog `~/.ueilogg/` med `0700`) för egen station, QRZ.COM, 16 färgteman + egen färgprofil (`CustomTheme`), DX-kluster, gränssnittsreglage, aktiv databas och samtliga 20 `RIG_*`-nycklar.
    - `dxcc.txt` – lokal DXCC-prefixdatabas som seedas automatiskt från `/usr/share/ueilogg/dxcc.txt` eller `/usr/local/share/ueilogg/dxcc.txt`.
  - Import/export: ADIF 3.1.8 (import och export av alla, markerade eller nya QSO), CSV-export med UTF-8 BOM och RFC 4180-citering samt Cabrillo 3.0-export (`.cbr`/`.log`) med interaktiv dialog och per-databas `contest_meta`.
- **Bygg-, konfigurations-, test- & releasesystem**:
  - GNU-kompatibelt `./configure` → `config.mk` / `config.status` / `config.log` → `Makefile`.
  - **Versions-, ABI- och funktionskontroller i `./configure`**: Verifierar kompilatorversion (GCC ≥ 4.9 / Clang ≥ 3.6) och C11 + `<stdatomic.h>`, GNU Make (≥ 3.81), `ncursesw` (bredtecken `NCURSES_WIDECHAR=1`, version ≥ 5.9 samt varning vid < 6.0 / saknad `BUTTON5_PRESSED`), `libcurl` (≥ 7.32.0, `CURLOPT_XFERINFOFUNCTION` samt runtime/metadata-kontroll av SSL/HTTPS), `sqlite3` (≥ 3.7.0 inkl. runtime-kontroll), `Hamlib` (4.x ABI, headerkompatibilitet + runtime `dlopen("libhamlib.so.4")` av alla 18 `dlsym`-symboler) samt alla nödvändiga LaTeX-paket (`kpsewhich` inkl. `babel-swedish` och `newpxtext`/`newpxmath`) för `manual/UEI-Logg-manual-sv.tex`.
  - **Länkningslägen i `./configure`**:
    - *Dynamisk länkning* (standard): länkar dynamiskt mot systemets `.so`-bibliotek.
    - *Delvis statisk länkning* (`--enable-partial-static`, eller per bibliotek: `--enable-static-ncurses`, `--enable-static-curl`, `--enable-static-sqlite` med motsvarande `--disable-*` samt `--with-bundled-curl`/`--without-bundled-curl`): länkar valda applikationsbibliotek statiskt via `-Wl,-Bstatic ... -Wl,-Bdynamic` (verifierar arkitekturkompatibilitet för medföljande `lib/libcurl.a` innan användning), samtidigt som `glibc`/`libdl` och `OpenSSL` hålls dynamiska så att Hamlib `dlopen()` fungerar.
    - *Helt statisk länkning* (`--enable-static`): länkar med `-static` (varnar om Hamlib är aktiverat eftersom `glibc` `-static` begränsar `dlopen()`).
  - **Övriga flaggor i `./configure`**: `--prefix`, `--exec-prefix`, `--bindir`, `--datarootdir`, `--datadir`, `--docdir`, `--mandir`, `--enable-debug`, `--enable-werror`, `--enable-sanitize[=LIST]`, `--enable-lto`, `--enable-hardening`, `--enable-native`, `--enable-strip`/`--disable-strip`, `--enable-strict-versions`, `--enable-color`/`--disable-color`, `--enable-manual`/`--disable-manual` (`--with-manual`/`--without-manual`), `--enable-hamlib`/`--disable-hamlib` (`--with-hamlib[=DIR]`/`--without-hamlib`), `--with-ncurses=DIR`, `--with-curl=DIR`, `--with-sqlite=DIR`, `--with-pkg-config=PATH` samt miljövariabler (`CC`, `CFLAGS`, `CPPFLAGS`, `LDFLAGS`, `MAKE`, `PKG_CONFIG`, `STRIP`, `PDFLATEX`).
  - **Byggmål i `Makefile`**: `all`, `ueilogg` (`bin/ueilogg`), `dxcc` (`bin/dxcc`), `testing` (`bin/testing`), `check`/`test`, `manual` (`manual/UEI-Logg-manual-sv.pdf`), `protocol` (`manual/protocol.pdf`), `install`/`install-strip`/`uninstall`, `deb`, `tarball`, `dist`, `package`/`pkg`, `release` (bygger komplett releasekatalog + `.tar.gz` med `SHA256SUMS` och portabelt `install.sh`), `clean` och `distclean`.
  - **Automatiserad testsvit (`bin/testing`)**: **351 enhets- och regressionstester**, körda i isolerad temporär `HOME`-katalog (täcker frekvens/band, ADIF, logghantering, navigering/filter, QRB/Maidenhead, grålinje/solberäkning, lokal spotting, DXCC, `station.conf` inkl. backup-rotation, `SHOW_SMETER` och checksumma/rollback, UTF-8/ÅÄÖ, SQLite3 inkl. automatisk backup-rotation, `db_clear_all_colors` och `contest_meta`, 16 färgteman + 19-zoners egen färgprofil med temaarv/läsbarhetsskydd, QRZ-direktloggning, synk & radering via `LOGID`, radordning/färgcykling, CSV- & Cabrillo 3.0-export, `version.h`/blank RST, `~/.ueilogg`/databasbyte, DX-kluster inkl. respottning och LAN-uppstart, Hamlib CAT inkl. `RIG_MODEL_DUMMY`, exklusivt CAT-lås/failover och S-meter/peak-hold/brusgolv/skalning, mus-hitboxes/dubbelklick, enradig/tvåradig bottenlist med prioritetsgallring, locale-oberoende talparsning, offline CQ/ITU-zongissning, automatisk versalisering av `CLUB`, komplett Contest Mode-motor inkl. radpoäng, operatörssignal, Multi-op LAN-synk inkl. flera instanser på samma maskin, Display Mode, ringläge samt komplett flerspråkigt stöd `i18n` och `F9`-hjälp på svenska, engelska, finska, esperanto, danska, norska, spanska, franska och tyska).

---

## 2. Uppbyggnad av projektet

### 2.1 Källkodsträd

```text
UEI-Logg/
├── configure                 # GNU-kompatibelt konfigurationsskript med versions-/ABI-kontroller
├── Makefile                  # Bygg-, test-, installations-, paket- och releaseregler
├── install_dependencies.sh   # Distributionsoberoende installationsskript (+ --latex, --static, --all, --check)
├── dxcc.txt                  # Standarddatabas med DXCC-prefix och länder
├── LICENSE                   # Projektlicens
├── lib/
│   └── libcurl.a             # Statiskt libcurl-arkiv för --enable-static / --enable-partial-static / --enable-static-curl
├── src/
│   ├── main.c                # Huvudloop, CLI-flaggor (-l/--logfile, --help, --version) och samordning
│   ├── main_loop.h           # Privat brygga mellan huvudloopen och tangent-/mushanterarna
│   ├── main_input_*.c        # Mus, globala tangenter, kluster, logg, formulär och Contest-inmatning
│   ├── qsolog.h              # Globala konstanter, sökvägs-API och kärnstrukturer (QSO, QSOList, StationSettings, CustomTheme)
│   ├── version.h             # Central definition av APP_NAME, APP_VERSION ("1.7.2") och APP_BUILD_DATE
│   ├── tui.c / tui.h         # ncursesw-init, poll/mus, huvudskärm och hitboxes
│   ├── tui_theme.c           # Färgteman och aktivt tema
│   ├── tui_meter.c           # S-meter och TX-effektmätare
│   ├── tui_contest.c         # Contest-huvudskärm
│   ├── tui_keybar.c          # Bottenlist, en eller två rader beroende på bredd
│   ├── tui_modal.c           # Gemensamma modaler och bekräftelser
│   ├── tui_display.c         # Display Mode
│   ├── tui_log_view.c        # Logglista, kolumner och filtervisning
│   ├── tui_form.c            # Inmatningsformulär och fältnavigering
│   ├── logg.c / logg.h       # QSO-hantering i minne, validering och sparning
│   ├── logg_adif.c           # ADIF 3.1.8-läsning och -skrivning
│   ├── logg_lookup.c         # Anropssignalsuppslag i logg, QRZ och DXCC
│   ├── db.c / db.h           # SQLite3-databaslager (WAL-läge, CRUD, migrering från ADIF, databasbyte)
│   ├── settings.c / settings.h # F12-inställningar, spara/applicera och zonifyllnad
│   ├── settings_ui.c         # F12-fält, import/export-dialoger och mus
│   ├── settings_contest_ui.c # Contest-guide och Cabrillo-dialog
│   ├── settings_net_ui.c     # LAN-synkinställningar
│   ├── settings_store.c      # Inläsning och sparning av station.conf
│   ├── settings_exchange.c   # ADIF/CSV/Cabrillo-utbyte, tömning och QRZ-loggsynk
│   ├── contest.c / contest.h # ncurses-fri tävlingsmotor (.contest-parser, mallmotor, DUPE, Auto-fill, Check Partial & poäng)
│   ├── stats_view.c / stats_view.h # Utökad statistikberäkning och separat 5-fliks statistikskärm (Ctrl+A) med filter & Markdown-export
│   ├── rig_cat.c / rig_cat.h # Hamlib CAT/CI-V-klient via dlopen, bakgrundstråd, QSY, ATU-tuning
│   ├── rig_cat_*.c           # S-meter, mode, debugring, portlås och Hamlib-dlopen
│   ├── rig_form.c / rig_form.h # QSY från formulär, CAT-poll och on-air-status
│   ├── ring_mode.c / ring_mode.h # Ringläge
│   ├── rig_settings.c / rig_settings.h # Helskärmsinställningssida för Radio/CAT (F12 -> Radiostyrning), modellväljare, portskanner & live-debug
│   ├── net_sync.c / net_sync.h # Multi-op LAN-mesh, NetSyncNode-API och globala wrappers
│   ├── net_sync_peer.c       # UDP-upptäckt och TCP-sessioner
│   ├── net_sync_handlers.c   # Inkommande TCP-rader
│   ├── net_sync_coord.c      # Löpnummerkoordinator och STX
│   ├── net_sync_proto.c      # Protokollversion 1: kodning, HMAC-SHA256 och meddelanden
│   ├── dxcluster.c / dxcluster.h # Asynkron telnet-klient mot DXSpider/W3LPL, spot-parsning, frekvenssortering & spottning
│   ├── local_spot.c / local_spot.h # Lokal spottinglista, 3 min highlight, 30 min livstid och LAN-kö
│   ├── dxcc.c / dxcc.h       # Inläsning av dxcc.txt och realtidsuppslag av DXCC-land från anropssignal
│   ├── dxcc_tool.c           # Fristående CLI-verktyg (bin/dxcc) för update, stat, lookup och version
│   ├── qrz.c / qrz.h         # QRZ.COM XML-uppslag, direktloggning och tvåvägssynkronisering mot QRZ Logbook API
│   ├── qrb.c / qrb.h         # Maidenhead-lokatorer, avstånds- (QRB) och bäringsberäkning (QUJ) samt OSM-geokodning
│   ├── greyline.c / greyline.h # Lokal solhöjd, D/F-skiktbelysning och grålinjetillstånd från lokator och UTC
│   ├── space_weather.c / space_weather.h # Bakgrundshämtning och JSON-tolkning av rymdväder från hf.avitec.se/api/all
│   ├── file_dialog.c / file_dialog.h # Interaktiv modal filbläddrare i ncurses för ADIF/CSV/databasval
│   ├── theme_editor.c / theme_editor.h # Interaktiv färgprofilseditor (F12 -> Egen färgprofil) med realtidsförhandsgranskning
│   ├── help.c / help.h       # Inbyggd flerspråkig flikbaserad hjälpdialog (F9, 9 flikar) inkl. kontextuell öppning per vy
│   ├── lang/                 # Språkfiler: i18n_strings.def och i18n_helptext.def (sv/en/fi/eo/da/no/es/fr/de)
│   ├── i18n.c / i18n.h       # Trådsäker språkmodul med X-makrokatalog och formatsträngsparitet
│   ├── util.c / util.h       # UTF-8-strängverktyg, datum/tid och ADIF-hjälpare
│   ├── util_freq.c           # Frekvensnormalisering och bandtabeller
│   └── util_path.c           # Appdatakatalog, sökvägar och DXCC/contest-seedning
├── tests/
│   └── test_main.c           # Automatiserad testsvit (351 tester -> bin/testing)
├── contests/                 # Standardregelfiler (.contest) för AM-testen, CQ WW, NAC, SAC, SSA Portabeltest & TEMPLATE
├── packaging/
│   ├── deb/control.in        # Mall för Debian/Ubuntu .deb-paket (make deb)
│   ├── rpm/ueilogg.spec.in   # Mall för RPM-paket (make rpm)
│   ├── arch/PKGBUILD.in      # Mall för Arch Linux-paket (make archpkg)
│   ├── alpine/APKBUILD.in    # Mall för Alpine Linux-paket (make apk)
│   ├── install.sh            # Portabelt installations- och avinstallationsskript för release/tarball (--system/--user)
│   └── ueilogg.desktop       # Lokaliserad skrivbordsgenväg (.desktop) för Linux-skrivbordsmiljöer
├── man/
│   ├── ueilogg.1             # Svensk manualsida i sektion 1 för ueilogg (installeras i sv/man1/)
│   ├── dxcc.1                # Svensk manualsida i sektion 1 för dxcc (installeras i sv/man1/)
│   └── en/
│       ├── ueilogg.1         # Engelsk manualsida i sektion 1 för ueilogg (installeras i man1/)
│       └── dxcc.1            # Engelsk manualsida i sektion 1 för dxcc (installeras i man1/)
├── manual/
│   ├── UEI-Logg-manual-sv.tex # Källkod i LaTeX för svensk användarmanual
│   ├── UEI-Logg-manual-en.tex # Källkod i LaTeX för engelsk användarmanual
│   ├── protocol.tex          # Protokollbeskrivning för Multi-op LAN, version 1
│   ├── UEI-Logg-manual-sv.pdf # Genererad svensk PDF-manual (make manual)
│   ├── UEI-Logg-manual-en.pdf # Genererad engelsk PDF-manual (make manual)
│   └── protocol.pdf          # Genererad protokoll-PDF (make protocol)
└── bin/                      # Byggda binärer (genereras vid make: bin/ueilogg, bin/dxcc, bin/testing)
```

### 2.2 Dokumentation

Projektets dokumentation är uppdelad i sju sammanhängande delar:

1. **[README.md](README.md) & [README.en.md](README.en.md)** – Översiktlig användar- och utvecklardokumentation på svenska och engelska: funktionslista, statistik- och rymdvädersrutor, Hamlib CAT-guide (inkl. `dialout`-behörighet, Icom IC-7300 och `rigctld`), systemkrav, distributionsspecifik paketinstallation, bygg-/paketkommandon, CLI-flaggor (`--lang`, `-l`, `-d`), `dxcc`-verktyget och kortkommandon.
2. **[CHANGELOG.md](CHANGELOG.md)** – Kronologisk ändringslogg enligt *Keep a Changelog* och *Semantic Versioning* (täcker versionerna `1.0.0` till `1.7.2`).
3. **[PROJECT.md](PROJECT.md)** – Detta dokument: teknisk arkitektur, tråd- och datamodell, källkodsträd, bygg-/länkningsalternativ, planerade förbättringar och kända begränsningar.
4. **Användarmanualer i LaTeX/PDF ([manual/UEI-Logg-manual-sv.tex](manual/UEI-Logg-manual-sv.tex) & [manual/UEI-Logg-manual-en.tex](manual/UEI-Logg-manual-en.tex) → `manual/UEI-Logg-manual-{sv,en}.pdf`)** – Kompletta användarmanualer på svenska och engelska (Introduktion, Installation och Bygge, Gränssnittets layout, Tangentbordsnavigering, Inställningar & DX-Kluster/QRZ/Färgprofilseditor, SQLite3/ADIF/CSV/Cabrillo 3.0, Radiostyrning CAT via Hamlib, Musstyrning, Hjälpprogrammet `dxcc`, Rymdväder, Automatiserad testning, Filstruktur samt Operatörssignal, Multi-op LAN, Display Mode och ringläge). Byggs med `make manual` när `pdflatex` finns installerat.
5. **Protokollbeskrivning ([manual/protocol.tex](manual/protocol.tex) → `manual/protocol.pdf`)** – Multi-op LAN, protokollversion 1: UDP mot TCP, kodning, synk, koordinator och exempel på tråden. Byggs med `make protocol`.
6. **Linux-manualsidor ([man/en/ueilogg.1](man/en/ueilogg.1), [man/en/dxcc.1](man/en/dxcc.1), [man/ueilogg.1](man/ueilogg.1) & [man/dxcc.1](man/dxcc.1))** – Manualsidor i sektion 1 som installeras enligt Unix-konvention i `$(MANDIR)/man1` (engelska) och `$(MANDIR)/sv/man1` (svenska) via `make install`, `packaging/install.sh` och distributionspaketen (`man ueilogg`, `man dxcc`).
7. **Inbyggd flerspråkig onlinehjälp (`F9`, dialog i [src/help.c](src/help.c), text i [src/lang/i18n_helptext.def](src/lang/i18n_helptext.def))** – Flikbaserad hjälpdialog på svenska, engelska, finska, esperanto, danska, norska, spanska, franska och tyska (9 flikar) direkt i programmet med kontextuell öppning beroende på var användaren befinner sig (t.ex. `[6] Inställningar` från `F12` och `[8] Radio` från `F12` → *Radiostyrning*). Fliken Inställningar pekar på `manual/protocol.tex`.

---

## 3. Planerade förbättringar

- **Ökad portabilitet (Linux/musl, macOS, FreeBSD/OpenBSD/NetBSD, ARM64)**: Detaljerad analys och genomförandeplan finns i [PLAN.md](PLAN.md) (borttagning av GNU-specifika anrop som `strcasestr`/`timegm`/`usleep`, plattformsoberoende Hamlib-`dlopen` och serieportsskanning, `ncursesw`-inkludering, `MSG_NOSIGNAL`/`SIGPIPE`-hantering, `readlink("/proc/self/exe")` samt portabla bygg-/konfigurationsskript).
- **Stöd för fler loggtjänster**: Direktuppladdning eller smidig export mot Club Log, eQSL och LoTW (via `tqsl`), se [PLAN.md](PLAN.md) avsnitt 2.1.

---

## 4. Kända buggar

Öppna buggar följs i [PLAN.md](PLAN.md) avsnitt 2. De är inte en förteckning över sådant som redan är åtgärdat i v1.7.2.

### Kända tekniska begränsningar
- **Helt statisk länkning (`./configure --enable-static`) på moderna Linux-system**:
  - På nyare Debian/Ubuntu med OpenSSL 3 kan `-static` misslyckas om `libjitterentropy.a` saknas i systemet.
  - Helt statisk länkning mot `glibc` begränsar dessutom `dlopen()`, vilket gör att dynamisk laddning av `libhamlib4` inte fungerar i helt statiska binärer.
  - **Rekommenderad lösning**: Använd delvis statisk länkning (`./configure --enable-partial-static`) som länkar `ncursesw`, `libcurl` och `sqlite3` statiskt medan `glibc`/`libdl` och `OpenSSL` förblir dynamiska.



