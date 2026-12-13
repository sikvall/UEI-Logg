# Ändringslogg (Changelog)

Här listas de viktigaste nyheterna och förbättringarna i **UEI-Logg**.

## [Osläppt – bughunt] - 2026-12-13

### Prio 0 & Prio 1-buggfixar
- **`Esc` i Inställningar (`F12`) ångrar nu osparade ändringar**: `Esc` stänger inställningsdialogen och återställer färgtemat utan att skriva osparade fält till `station.conf` eller utlösa databasbyte (`F12` sparar och stänger).
- **Contest-parsern bevarar giltig RST vid utelämnade valfria fält**: `contest_parse_sent()` och `contest_parse_rcvd()` misstolkar inte längre t.ex. `"59 001"` mot `"RST NR QTH"` eller `"RST NR NOTE"`.
- **Icke-blockerande geokodning, DNS & QRZ-uppslag**: Nominatim-geokodning (`src/qrb.c`) körs nu asynkront på bakgrundstråd med 60 s offline-backoff; `dxcluster_stop()` kan avbryta pågående `getaddrinfo()` inom 100 ms; `F5` QRZ-uppslag använder återanvändbar bakgrundstråd (högst 1 tråd i taget) och QRZ Logbook-anrop stöder nedstängningsavbrott via `qrz_xferinfo_cb`.
- **DX-kluster stabilitet & protokoll**: Socketen behålls icke-blockerande efter `connect()`, `recv()` hanterar `EINTR`/`EAGAIN`, alla `send()`-anrop (inloggning, spots, Telnet IAC) hanterar delskrivningar via `send_all_nonblock()`, `dxcluster_start()` omkonfigurerar aktiv tråd vid ändrad host/port/signal, och utgående spots köas i en 16-platsers ringbuffert.
- **Inställningar, Temaeditor, Radiostyrning & Modaler**: `F12` → `Radiostyrning` skriver inte längre ned osparade F12-fält eller roterar backuper dubbelt; temaeditorns snabbval `1–8` uppdaterar nu förhandsgranskningen (`apply_preview_pairs`); `rig_settings.c` kontrollerar `KEY_CODE_YES` så Unicode inte tolkas som `KEY_*`; `tui_poll_get_wch()` och utökad `mousemask` skyddar även modaler mot musfrys och tömmer `KEY_MOUSE`-kön; `w`/`s` loggradsflytt persisteras nu till SQLite via `sort_order`.
- **Contest-dubbletter & löpnummer**: `build_dupe_key()` normaliserar nu `USB`/`LSB`/`R-SSB` till `SSB` precis som `contest_is_dupe()`; `contest_compute_next_nr_for_rule()` läser `NR`-positionen i `SENT`-mallen även efter numeriska utbytesfält.

### Prio 2 & Prio 3-buggfixar
- **ADIF 3.1.8-submoder**: `write_qso_record_adif()` exporterar nu `FT4`/`JS8`/`Q65`/`FST4`/`FST4W` som `<MODE:4>MFSK` + `<SUBMODE:...>` och `PSK31`/`PSK63`/`PSK125` som `<MODE:3>PSK` + `<SUBMODE:...>`.
- **SQLite-robusthet**: `db_batch_insert()`/`db_replace_all_qsos()` skriver inte tillbaka `qso->id` förrän efter lyckad `COMMIT`; `db_backup_rotate()` kräver `SQLITE_DONE` med omförsök vid `SQLITE_BUSY`/`SQLITE_LOCKED`; `db_get_meta()` returnerar `-1` vid databasfel; `contest_state_save_to_db()` använder en enda transaktion med felkontroll.
- **TUI & Modaler**: `get_avail_log_rows_ex()` tar hänsyn till Contest-layout; `UEI-tema` (tema 0) behåller sina egna QSO-radfärger; `KEY_RESIZE` hanteras i bekräftelse-/dropdown-modaler och `stats_view`; `F9` i Contest-setup öppnar flik `[9] Contest`; `F3`-hjälp och `F12`-flagga hanteras rent.
- **Monotona klockor, QRZ-cache & DXCC**: `CLOCK_MONOTONIC` i rymdväder, DX-kluster och `rig_cat`; FIFO-eviction i QRZ-cachen (128 poster), sessionsinvalidering vid byte av QRZ-inloggning, strikt nyckelgräns för `DATA=`/`ADIF=` i `qrz_logbook_fetch()` och korrekt `COUNT=0`-hantering i `qrz_logbook_delete()`; C-locale decimalpunkt i `dxcc_tool.c` `# @E:`; förbättrade snedstreckskantfall (`K1A/KH6`, `OH2ABC/0`, `UA1ABC/0`) i `dxcc.c`; `errno`-hantering, nollinitiering och condvar-init i `rig_cat.c` samt trunkeringskontroll före `unlink()` i `save_station_settings()`.

### Prestanda & lägre CPU-belastning
- **Viloläge & huvudloop**: Huvudloopen ritar bara om när något faktiskt ändrats (UTC-sekund, CAT/mätare, klustergeneration, fönsterstorlek eller tangenttryck); modaler blockerar med 0 % CPU i vila i stället för att ärva 40 ms timeout; `utf8_contains_ci()` använder stackbuffert utan `malloc`/`free` för normala strängar.
- **Snabbare Contest, DXCC, Import & SQLite**: Hash-baserad `O(N)`-beräkning + fingeravtryckscache i `contest_compute_stats()`/`contest_compute_row_points()`; `O(log N)` binärsökning i `dxcc.c`; `O(N+M)` hash-dubblettkontroll i `import_qsos_from_memory()`; enkeltransaktioner för `update_all_missing_qrbs()`, `export_qsos_adif()` och `sync_unhandled_qsos_to_qrz()`; engångs-UTF-8-sanering vid `db_open()`; cachade klusterspots, modellnamn, `rig_power2mW()`-maxeffekt och `StatsLineBuf`; parallell nedstängning av alla 5 bakgrundstrådar.

## [1.5.1] - 2026-12-13

### Nyheter & förbättringar
- **TX-uteffektsmätare under sändning (PTT)**: Samma 2-raders mätare växlar nu automatiskt från S-meter till uteffekt i watt under sändning (`rig_get_ptt` + `RIG_LEVEL_RFPOWER_METER_WATTS`, med fallback till `RIG_LEVEL_RFPOWER_METER` + `rig_power2mW` eller `%`), med automatisk maxskala (`10–1000 W`), **5-punkters glidande medelvärde** för lugn avläsning och eget PEP peak-hold.
- **Renare layout & högerjusterad dBm-avläsning**: S-meter/TX-mätaren ligger alltid vänsterställd under inmatningsfälten utan `"S-meter:"`-etikett, med realtids- och peak-värde i **dBm** (`%4d dBm`) rakt ovanför varandra i olika färger.
- **Valbar återgångshastighet för peak-hold**: Ny inställning **`S-meter återgång`** (`RIG_SMETER_DECAY_DB_SEC`) under `F12` → `Radiostyrning` för att välja **`3 dB/s`** (standard) eller **`6 dB/s`** (snabb).

### Buggfixar
- **Fryst UI/S-meter efter musklick åtgärdad**: Lade till `BUTTON1_RELEASED | BUTTON3_RELEASED` i `mousemask` (`src/tui.c`) och POSIX `poll(STDIN_FILENO)` före `get_wch()` i huvudloopen (`src/main.c`) så att `libncursesw` aldrig kan blockera timeout-uppdateringen efter musklick i DX-klustret eller inmatningsfälten.
- **S-meter/TX-pollning under QSY/ATU**: Mätarpollningen i `src/rig_cat.c` fortsätter nu kontinuerligt även under QSY/ATU-debounce och stänger aldrig av en redan bekräftad mätare vid tillfälliga fel under bandreläomslag.

## [1.5.0] - 2026-12-13

### Nyheter
- **Dynamisk S-meter via CAT/Hamlib med egen kalibrering**: Visar automatiskt en 2-raders S-meter i inmatningsrutan (live även under pågående inmatning och med fryst klocka) när en ansluten radio stöder kalibrerad signalstyrka (`RIG_LEVEL_STRENGTH` via `rig_has_get_level`/`rig_get_level`). Graderad `S0–S9` (grön/gul) samt `+10`, `+20`, `+40` och `+60 dB` i rött, med realtidsstapel, kvarhängande peak-hold (`┃`, 2,0 s hålltid, 3 dB/s avklingande, direkt nollställning vid QSY > 5 kHz) och styckvis linjär skalning ned till 60 kolumners terminalbredd. Tas bort helt när CAT saknas eller radion inte lämnar S-meterdata. Visningsläge styrs via **`F12` → `S-meter`** (`SHOW_SMETER`: *Av*, *På för DX* [default], *På för Contest*, *På för båda*), och kalibreringen kan anpassas under **`F12` → `Radiostyrning`**: skalsteg **`6 dB/S`** (IARU-standard, default) eller **`3 dB/S`**, samt S9-referensnivå i dBm för **HF (< 30 MHz, default `-73 dBm`)** och **VHF/UHF (≥ 30 MHz, default `-93 dBm`)** (`RIG_SMETER_DB_PER_S`, `RIG_SMETER_S9_HF_DBM`, `RIG_SMETER_S9_VHF_DBM`).

## [1.4.0] - 2026-12-13

### Säkerhet & Prio 0-buggfixar
- **Shell-fri editorstart (`contest_open_in_editor`)**: Ersatte `system()` med `fork()` + `execlp()` + `waitpid()` för att eliminera risk för shell-kommandoinjektion via filnamn eller `$EDITOR`/`$VISUAL`.
- **Oinitierade bandbuffertar åtgärdade**: Nollställde lokala bandbuffertar så att ogiltiga frekvenser aldrig kan läsa oinitierat stackminne.
- **Säker pekararitmetik i rymdvädersparsern**: Åtgärdade out-of-bounds-pekare (`html + 250`) på korta HTML-svar i `extract_card_value()`.
- **Atomisk ADIF-sparning & skrivfelshantering**: `save_all_qsos_adif()` skriver nu till temporärfil och byter atomärt via `rename()`, och både `save_all_qsos_adif()` och `append_qso_adif()` kontrollerar `ferror()`/`fclose()`.
- **Atomisk backup/uppdatering i `dxcc update`**: Skapar backup via hårdlänk/kopia innan atomär `rename()` så att befintlig `dxcc.txt` aldrig försvinner vid fel.

### Prio 1 & Prio 2-buggfixar samt förbättringar
- **Globala funktions- och snabbtangenter**: `Ctrl+Q`/`F10` (avsluta), `F9` (hjälp) och `F12` (inställningar) fungerar nu konsekvent från samtliga vyer och modaler i programmet.
- **Färgprofilseditorn (19 zoner & isolerad förhandsgranskning)**: Editorn behåller nu aktivt läsbart färgtema för sina egna menyer medan högerpanelens live-förhandsgranskning ritas med egna isolerade färgpar. Utökad med 5 nya zoner: `Statusrad (Bakgrund)`, `Statusrad (Text)` samt `Grön`, `Gul` och `Röd QSO-rad (Bakgrund)` (bakåtkompatibel med äldre 14-fälts `CUSTOM_THEME=` i `station.conf`).
- **Rensa alla färg- och radmarkeringar (`r` i loggraderna)**: Tryck `r` i `FOCUS_LOG` för att nollställa alla färgmarkeringar (`db_clear_all_colors()`) och vanliga `INS`-markeringar i hela loggen på en gång.
- **Contest Mode – alla fält redigerbara & radpoäng i loggtabellen**: Utökade Contest-inmatningsrutan med `Datum` och `Not` (notering) så att alla fält kan ändras direkt (`Tab`/`Shift+Tab` stegar genom 9 fält), lade till `Home`/`End` inom fält samt `Pil Vänster`/`Höger` för bandbyte på `Band`, och lade till en högerställd `Poäng`-kolumn i Contest-loggtabellen som beräknar poäng per QSO enligt aktiv `.contest`-regelfil (dubbletter visas som `DUPE`).
- **Huvudloop & Contest-flöde**: Tog bort blockerande per-tick Nominatim-anrop vid saknad bäring, skyddade S&P VFO-wipe mot programmatisk QSY och återställde `time_frozen`, rättade musklick i Contest-läge, F12-öppning/stängning, felhantering vid misslyckat QSO-sparande samt enhetlig `filter_log`-hantering.
- **Contest-poäng, DXCC & Statistik**: Lade till svenska DXCC-namn i SAC-poäng, fixade CQ-zon 40 (ej Oceanien) och exakt DXCC-kontinentuppslag i både Contest och WAC-statistik, token-gränser i `contest_check_partial()` (`160m`/`60m`, `12m`/`2m`), CQZ-normalisering (`"05"` == `"5"`), dubblettexkludering i poängberäkning, `/B`- och `/R`-suffix i `dxcc.c` samt snedstrecksprefix/siffersuffix i `dxcc_tool.c`.
- **Inställningar, TUI, CAT & Nätverk**: Rättade `orig_db_name`-synk och `KEY_CODE_YES` i F12, `Tab`-växling och ram/UTF-8 i fildialog och temaeditor, `O(N²)`-ADIF-inläsning, UTF-8-klippning i `sanitize_to_utf8()` och TUI, decimalpunkt i fraktionsband (`1.25 m`/`1.25 cm`), `log_h - 3` off-by-one och smal terminallayout, `active_port[256]` och `CLOCK_MONOTONIC` i CAT, portskanner-scroll och ringbuffert i CAT-debugrutan, dynamisk POST-buffert och HTTP-statuskontroll i QRZ Logbook, HTTPS-begränsade omdirigeringar i libcurl, tillståndsbaserad Telnet IAC/NUL-filtrering i DX-klustret samt `Makefile`/`configure`-fixar (`dxcc.txt`, `-DSYSTEM_DATA_DIR`, `LDFLAGS`).
- **Doxygen-dokumentation**: Kompletterade saknade Doxygen-kommentarer i `contest.h`, `qsolog.h` och `rig_cat.h` samt rättade felaktiga `@return`-beskrivningar i `settings.h` och `logg.h`.

## [1.3.2] - 2026-12-11

### Nyheter
- Utökad statistikskärm (`Ctrl+A`), Separat flikbaserad helskärmsvy med band dagar, vecka, månad, år, rekort och diplom. Matris över band och moder samt diverse annat lull som är trevligt!
- Snabbväxling DX -> Contest (`Ctrl+W`) - Växla sömlöst mellan DX-läge och Contest-läge direkt i inmatningsrutan (sparas per databas i `contest_meta`).

### Förbättringar & fixar
- **Särskilda SSB-inställningar (`SSB`, `R-SSB`, `LSB`, `USB`)**: Smart CAT-synk bevarar nu manuellt angivna `LSB`, `USB` och `R-SSB` mellan bandbyten, och ADIF 3.1.8-export/import hanterar dem korrekt som `MODE=SSB` + `SUBMODE=LSB`/`USB`.
- **Poängberäkning i Contest Mode (CQ WW & SAC)**: Dynamiskt uppslag av eget land och kontinent i CQ WW samt automatisk CQ-zon/kontinent-härledning via `dxcc.txt` i SAC (0 p Norden, 2 p EU, 3 p DX).
- **Paketering & release**: Standardregelfilerna i `contests/*.contest` inkluderas nu i källkodstarboll (`make dist`), releasepaket (`make release`), `packaging/install.sh` samt RPM-paketet.

## [1.3.1] - 2026-12-10

### Nyheter
- **Automatisk gissning av CQ-zon och ITU-zon (helt offline)**: Läser in CQ- och ITU-zoner samt koordinater från `# @E:`-raderna i `dxcc.txt` och använder anropssignalen som exakt grund för enzonsländer. Förfinar automatiskt med Maidenhead-lokator (`locator_to_latlon()`) för flerzonsländer (bl.a. USA, Kanada, Ryssland, Australien, Kina och Brasilien), vid portabelkörning utomlands eller om anropssignal saknas. I `F12` fylls endast tomma zonfält i (manuellt inmatade värden skrivs aldrig över) tillsammans med en tydlig statusnotis.
- **Automatisk versalisering av Klubb (`CLUB`)**: Fältet *Klubb* (klubbsignal, t.ex. `sk5lw` → `SK5LW`) kapitaliseras nu automatiskt till versaler på samma sätt som *Signal*, *Lokator* och *Län* i `F12`, `station.conf` samt Cabrillo 3.0-exportdialogen.

### Förbättringar & fixar
- **Utbyggt och härdat `./configure`**: Noggrann kontroll av kompilatorversion (GCC ≥ 4.9 / Clang ≥ 3.6) med C11 `<stdatomic.h>`, GNU Make (≥ 3.81), `ncursesw` (bredteckenstöd + version ≥ 5.9, varning vid < 6.0), `libcurl` (≥ 7.32.0 + SSL/HTTPS-stöd), `sqlite3` (≥ 3.7.0), `Hamlib` (4.x ABI + runtime `dlopen("libhamlib.so.4")` och symbolkontroll) samt `kpsewhich`-kontroll av LaTeX-paket för PDF-manualen. Fixade citering i `config.status --recheck`, arkitekturvalidering av `lib/libcurl.a` samt nya flaggor (`--enable-sanitize`, `--enable-lto`, `--enable-hardening`, `--enable-native`, `--disable-strip`, `--enable-strict-versions`, `--enable-color` och `--with-ncurses`/`--with-curl`/`--with-sqlite`/`--with-hamlib`).
- **Kompletterat `install_dependencies.sh`**: Lade till saknade paket för PDF-manualen (`texlive-fonts-extra` / `newpx`), `ca-certificates`, `tar`/`gzip`/`findutils`, nya flaggor (`--static`, `--all`, `--check`) samt utökad efterkontroll av `<stdatomic.h>`, `<dlfcn.h>`, `<hamlib/rig.h>` och biblioteksversioner.
- **AM-testen & manual**: Uppdaterade frekvensband för AM-testens `.contest`-regler samt utökad tävlingsdokumentation i användarmanualen.
- **Uppdaterad dokumentation & testsvit**: Uppdaterade onlinehjälp (`F9`), man-sidor (`ueilogg.1`, `dxcc.1`), användarmanual (`manual.pdf`), `README.md` och `PLAN.md` samt utökade `bin/testing` med testavsnitt `[23]` och `[24]` (totalt 169 tester i 24 avsnitt).

## [1.3.0] - 2026-12-09

### Nyheter
- **Automatisk databasbackup**: Vid varje start skapas en säker backup av din aktiva loggdatabas med 5 sparade versioner bakåt (`.1`–`.5`), och du kan även ta en backup när som helst inne i inställningarna.
- **Ny, städad inställningssida (`F12`)**: Omarbetad till två överskådliga kolumner med tydliga grupper, fullt musstöd i båda kolumnerna och i rullgardinsmenyer samt utan plottriga F-genvägar.
- **Utökade stationsdata**: Stöd för egen CQ-zon, ITU-zon, län, distrikt, kommun, klubb och e-post i inställningarna och i ADIF-export.
- **Cabrillo 3.0-export**: Ny exportdialog i inställningarna som förifylls med dina stationsdata och sparar valda tävlingskategorier per databas.
- **Contest Mode (Tävlingsläge)**: Komplett tävlingsläge knutet per databas med egna `.contest`-regelfiler (AM-testen, CQ WW, NAC, SAC, SSA Portabeltest m.fl.), 3-facksinmatning med överskrivningsläge, automatiska löpnummer, DUPE/Auto-fill/Check Partial, live-poäng, blink/pling vid ogiltigt band, `RUN`/`S&P` med VFO-wipe samt ADIF 3.1.8-stöd.

### Förbättringar & fixar
- **Uppdaterad dokumentation**: Onlinehjälp (`F9`), användarmanual (`manual.pdf`), man-sidor och `README.md` helt uppdaterade för v1.3.0.
- **Stabilare inställningssida**: Förhindrar onödig backup-rotation vid navigering mellan textfält i `F12` och lägger till rullningsindikatorer för låga terminaler.

## [1.2.2] - 2026-12-08

### Nyheter
- **Säker radering även på QRZ.COM**: Radering med `F8` kräver nu bekräftelse och kan även radera kontakten direkt i din QRZ-loggbok när automatisk loggning är aktiv.
- **Automatisk backup & skydd av inställningar**: Vid ändringar i inställningsfilen sparas automatiskt upp till 5 tidigare versioner, och en checksumma varnar om filen ändrats utanför programmet med möjlighet att godkänna eller rulla tillbaka.
- **Bredare paketstöd**: Stöd för att bygga paket till fler Linux-distributioner (RPM, Arch och Alpine).

### Förbättringar & fixar
- **Snabbare mus & bättre DX-kluster**: Omedelbar respons vid musklick och dubbelklick, större plats för klusterspots (256 st) samt tydligare markering av nya och omspottade stationer.
- **Högre stabilitet & säkerhet**: Bättre skydd för inloggningsuppgifter, säkrare databaslagring, stabilare avslut av bakgrundstjänster samt en stor genomgång av småbuggar.

## [1.2.1] - 2026-12-04

### Nyheter
- **Musstyrning**: Klicka direkt på fält, knappar, DX-kluster och loggrader samt skrolla med mushjulet.
- **Fler radiofunktioner**: Manuell och automatisk antenntuner (ATU), frekvensstegning med `Ctrl+Pilar` samt snabbare realtidsuppdatering från radion.
- **Fler bygg- och releaseval**: Stöd för delvis statiska byggen och färdiga releasepaket med installationsskript.

### Förbättringar & fixar
- **Robust USB-anslutning**: Radion återansluts automatiskt om USB-kabeln dras ur och sätts tillbaka.
- **Bättre band- och sidbandshantering**: Korrekt sidband på 60 m och smartare hantering av digitala trafiksätt.

## [1.2.0] - 2026-12-02

### Nyheter
- **Radiostyrning (CAT)**: Stöd för över 400 radiomodeller (bl.a. Icom IC-7300) samt fjärrstyrning via nätverk, med egen inställningssida, modellväljare, portskanner och live-trafikvy.
- **Installation & manualsidor**: Nytt konfigurationsskript, Debian-paket och inbyggda manualsidor.

### Förbättringar & fixar
- **Fler färgteman**: Utökat till 16 teman (inklusive varmt Ambra-tema) och förbättrad UTC-klocka.

## [1.1.1] - 2026-11-30

### Nyheter
- **Inbyggt DX-kluster**: Realtidslista med DX-spots, bandfilter och möjlighet att skicka egna spots direkt från programmet.
- **Flera loggböcker**: Samlad lagring i `~/.ueilogg/` med enkelt byte mellan olika loggdatabaser.

### Förbättringar & fixar
- **Smidigare inmatning**: Valbart automatiskt 59/59 och snabb omräkning av avstånd och bäring med `F7`.

## [1.1.0] - 2026-11-18

### Nyheter
- **SQLite-databas**: Snabbare och säkrare lagring med automatisk överföring från gamla ADIF-loggar.
- **QRZ.COM-loggning & synk**: Logga direkt till QRZ.COM i realtid och synkronisera loggboken åt båda håll.
- **CSV-export & egen färgprofil**: Exportera loggen till Excel/LibreOffice och designa egna färgteman med live-förhandsgranskning.

### Förbättringar & fixar
- **Flexibel loggvy**: Sortera rader, färgkoda kontakter, kompakt vy och snygg anpassning till smala terminalfönster.
- **Svenska tecken**: Automatisk rättning av `Å`, `Ä` och `Ö` vid import och synkronisering.

## [1.0.1] - 2026-11-01

### Nyheter
- **Live-statistik & rymdväder**: Löpande loggstatistik överst och aktuella HF-konditioner längst ned.
- **Kompaktare QSO-formulär**: Mer utrymme för logghistoriken och fler färgteman.

### Förbättringar & fixar
- **Bättre frekvensinmatning**: Enklare inmatning av både kHz och MHz.

## [1.0.0] - 2026-10-15

### Nyheter
- **Första utgåvan av UEI-Logg**: Komplett terminalbaserad amatörradiologg med ADIF-stöd, QRZ- och DXCC-uppslag, avstånds- och bäringsberäkning, fildialog, inbyggd hjälp och användarmanual i PDF.
