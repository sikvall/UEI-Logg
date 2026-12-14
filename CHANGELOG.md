# Ändringslogg (Changelog)

Här listas de viktigaste nyheterna och förbättringarna i **UEI-Logg**.

## [1.6.0] - 2026-12-14

### Nyheter
- **Operatörssignal (`OPERATOR`, Plan 3.5)**: Skiljer nu på stationssignal (`STATION_CALLSIGN`) och aktiv operatörssignal (`OPERATOR` / `OPERATOR_CALL` i `station.conf`).
  - **Snabbyte av operatör**: Tryck `Ctrl+P`, klicka på anropssignalen/`OP:` i topplisten, eller skriv `OP <signal>` (eller `OP` för att återställa till stationssignalen) i signal-fältet i både DX- och Contest-läget för att byta operatör i realtid utan att avbryta CAT, DX-kluster eller tävling (`Ctrl+O` behålls som alias för `F4`). Om ingen avvikande operatör är satt följer `OP` alltid stationens anropssignal (`CALL`) i loggning, visning, import/export, statistik och LAN-synk.
  - **Gränssnitt & SQLite**: Responsiv `OP`-kolumn i både DX- och Contest-loggtabellen (döljs automatiskt på smala terminaler), topplistvisning `CALL (OP: XXX)` samt bakåtkompatibel SQLite-kolumn `operator` + index (redigering bevarar QSO:ts ursprungliga operatör).
  - **Export, QRZ & statistik**: ADIF exporterar/importerar `<OPERATOR>`, CSV inkluderar kolumnen `Operatör`, QRZ-direktloggning skickar QSO:ts `OPERATOR`, Cabrillo 3.0 samlar automatiskt unika operatörer till `OPERATORS:` (och föreslår `MULTI-OP`), och statistikvyn (`Ctrl+A`) visar QSO-fördelning per operatör.
- **Multi-op LAN-synk — P2P-mesh över UDP/TCP (Plan 3.6)**:
  - Ny fristående P2P-mesh-modul (`src/net_sync.{h,c}`) med fryst protokollversion `1`, självständig HMAC-SHA256 (`NET_SYNC_PIN`), UDP-discovery var 30:e s (`getifaddrs` + `DISCOVER`), deterministisk TCP-ihopkoppling, tvåvägs anti-entropy över RO-SQLite, realtidssynk med tombstones (`sync_uuid`/`sync_rev`/`sync_deleted`/`sync_origin`), blockering av inkompatibla protokollversioner tills omstart samt automatisk löpnummer-koordinator (`SERIAL_REQ`/`SERIAL_GRANT`) med failover.
  - **Matchning på databasnamn + delad PIN**: Peers ansluter oberoende av lokal huvudsignal (`CALL`) så länge databasnamnet (`LOG`) och eventuell delad PIN (`NET_SYNC_PIN`, ömsesidig HMAC-SHA256 i `HELLO`/`HELLO_ACK`) stämmer överens.
  - **Forcerad fullsynk vid återanslutning & `[S]` i statusmodalen**: Vid varje anslutning och återanslutning begärs automatiskt en forcerad fullsynk av samtliga QSO (inklusive alla gamla QSO och poster med lika `sync_rev`) samlat i en enda SQLite-transaktion så att hela loggboken garanterat konvergerar. Kan även triggas manuellt med `[S]` i nätverksstatusmodalen (`net_sync_force_full_sync()`).
  - **Robust återanslutning & tydliga felmeddelanden**: Broadcast-svar på `DISCOVER` (inkl. `127.255.255.255` för lokala instanser), `DISCOVER`+`BEACON` vid +0/2/5 s, ersättning av gamla inaktiva TCP-sessioner vid omstartad master/peer, `SO_KEEPALIVE`, fallback vid otillgänglig bind-IP samt tydliga felmeddelanden hos båda noder (i statusrad, topplist `● LAN (0)!` och radbruten varning i `● LAN`-modalen inkl. visning av aktuellt loggnamn och PIN-status) vid fel/olika loggnamn eller fel/saknad PIN — både vid UDP-discovery och TCP-handskakning.
  - **Synk av hanterad-status, radfärg & förhandsbokning av Sänt-NR i Contest**: Ändringar av hanterad-flagga (`F5`, `F7`, `Ctrl+L`) och radfärg (`c`, `r`) räknar upp `sync_rev` och synkas i realtid mellan alla peers, medan `INS`-markering (`marked`) alltid förblir strikt lokal och bevaras vid inkommande synk. I Contest-läget bokas och låses löpnumret (`NR`) direkt hos koordinatorn enligt N1MM+/DXLog-modellen — i **RUN-läge** på 2:a tecknet i anropssignalen och i **S&P-läge** först när man lämnar Signal-fältet (`Tab`/`Space`/klick, så DUPE-koll i S&P aldrig bokar nummer i onödan) — samtidigt som övriga passiva klienters förifyllda Sänt-meddelande hoppar fram direkt via `SERIAL_SYNC`. Avbryts/rensas signalen utan att QSO:t loggas skickas `SERIAL_RELEASE` så koordinatorn omedelbart släpper och återanvänder numret på alla klienter.
  - **Tävlingsinställningar i `F12` & port-/NIC-bindning**: Egen sektion **Tävlingsinställningar** i `F12` som samlar `Tävling/Contest` och `Multi-op LAN` med konfiguration för separat UDP-port (`NET_SYNC_PORT`), TCP-lyssnarport (`NET_SYNC_TCP_PORT`), lokal NIC eller IPv4-bindning (`NET_SYNC_BIND`, t.ex. `eth0`, `192.168.1.10` eller tomt för alla), koordinatorprioritet, manuella peers och delad PIN.
  - **UI & dokumentation**: Klickbar topplistindikator `● LAN (N)` (`*` för aktiv koordinator), live nätverksstatusmodal, tydlig hjälptext i `F12` om gemensam PIN + databasnamn, fullständig v1-protokollspecifikation i `src/net_sync.h` samt uppdaterad manual (`manual/manual.tex`), mansida (`man/ueilogg.1`) och onlinehjälp (`F9`) — inklusive guide för **Manuella peers** (kommaseparerade `IP:17374` för multipla peers över VLAN/subnät och WSL2/NAT samt `networkingMode=mirrored`).
- **Display Mode för LAN-klient (`-d` / `--display` & `Ctrl+V`)**: Nytt skrivskyddat visningsläge för en LAN-ansluten dator/skärm som döljer DX-klustret och inmatningsrutan (och inte startar kluster eller CAT) och istället visar topplist (`[DISPLAY]` + `● LAN`), **Statistik** (Contest- eller DX-versionen), **logglistan** över full frigjord höjd samt **rymdväder längst ned** (i både DX- och Contest-läge).
  - **1-minuts highlight på nya QSO**: Nyanlända QSO:n över LAN (samt nyligen loggade QSO:n < 60 s vid växling till Display Mode) markeras tydligt (`CP_LOG_GREEN | A_BOLD` + `+`) i 60 sekunder och slocknar automatiskt när minuten gått (äldre historiska QSO:n från initial fullsynk triggar inte falsk highlight).
  - **Automatisk LAN Contest-följning & säker drift**: Följer automatiskt aktivt `CONTEST`-ID som annonseras av anslutna LAN-peers, ställer koordinatorprioritet till `0` (bokar aldrig löpnummer) och stöder bläddring (pilar/`PgUp`/`PgDn`/`Home`/`End`/mushjul), sökning (`F3`), noter (`F6`), utökad statistik (`Ctrl+A`), LAN-status (`● LAN`), hjälp (`F9`) och inställningar (`F12`).
- **QRZ.COM-radering vid `F8` i både Automatisk och Manuell**: Radering av enskilda eller markerade QSO:n (`F8`) raderar nu även på QRZ.COM (med bekräftelse och val `[L]` för enbart lokalt) när *Direktlogg QRZ.COM* är satt till antingen **Automatisk** eller **Manuell** (tidigare endast Automatisk).

### Buggfixar
- **LAN-synk — dubblettskydd, kronologisk ordning & automatisk deduplicering**: `db_backfill_sync_uuids()` tilldelar nu deterministiska UUID:n för befintliga QSO:n, `db_upsert_synced_qso()` matchar befintliga QSO på `(call, qso_date, time_utc, band, mode)` för att aldrig skapa dubbletter mellan två redan existerande loggböcker samt återställer `sort_order = 0` så datum (`YYMMDD`) och QSO-numrering alltid förblir strikt kronologiska. `db_deduplicate_qsos()` rensar dessutom automatiskt bort eventuella befintliga dubbletter vid databasöppning.
- **Bredare QSO-nummerkolumn (`#`)**: Utökade `#`-kolumnen i både DX- och Contest-loggtabellen med 2 tecken (`%5d`, upp till 99 999 QSO) så att fyrsiffriga QSO-nummer aldrig flyter ihop med datumkolumnen (`YYMMDD`).
- **Turbo Pascal-temat & topplistindikatorer**: Rättade färgschemat *Turbo Pascal (MC Default)* i `src/tui.c` till exakta 256-färgskoder (klassisk Borland djupblå `19`/`20`, klargul text `226`, ljusgrå menylist `252`, skarp cyan markering `44` och högkontrast-flaggor) så att temat inte längre förvrängs av terminalens ANSI-8-palett, samt kontrastanpassade `● CAT` / `● LAN`-indikatorerna för ljusa topplister.

### Tester
- 18 nya automatiserade tester för `OPERATOR` (avsnitt `[33]`, inkl. standard-OP = `CALL`), frysta v1-vektorer, NIC/IP-bindning, konfliktupplösning/tombstones, synk av hanterad/färg (med lokal markering), QRZ-radering i Auto/Manuell, omstart av master med `bind_addr='lo'`, dubblettskydd/kronologisk ordning, tydliga felmeddelanden vid fel loggnamn/PIN, komplett 3-nods loopback P2P-integrationstest inkl. koordinator-failover och återanslutnings-catch-up (avsnitt `[34]`) samt 13 enhetstester för Display Mode, 60 s highlight-livscykel och layoutberäkning (avsnitt `[35]`, totalt **248/248 tester godkända**).

## [1.5.3] - 2026-12-14

### Nyheter
- **S-enheter bakom dBm-avläsningen & 5x medelvärde på sifferavläsningen**: S-meterns sifferavläsning på rad 1 visar nu ett 5-punkters glidande medelvärde i dBm följt av S-enhet (t.ex. `-73 dBm S9`), medan visaren (stapeln `█`/`░`) och peak-hold (`┃` + rad 2, t.ex. `-61 dBm S9+12`) fortsatt arbetar helt i ofiltrerad realtid. S-enheten följer vald kalibrering (`3` eller `6 dB/S`), och i smala terminaler krymper texten automatiskt till kompakt form och till sist enbart dBm.
- **Brusgolvsmarkör**: En tunn markör (`│`) i S-meterstapeln söker alltid den lägsta uppmätta nivån under de senaste **30 sekunderna** (ett minvärde per sekund, så bruset hittas även under pågående trafik). S0-avläsningar (tyst mottagare under TX/ATU) räknas aldrig in, och inmatningen pausas 2 s efter PTT, 4 s efter ATU-tune och 1,5 s efter tyst mottagare så att markören inte fastnar på S0 efter sändning. Brusgolvet nollställs tillsammans med peak-hold vid QSY > 5 kHz och ny anslutning.
- **dBm vid sändning**: TX-uteffektsmätaren visar nu även uteffekten i dBm, t.ex. `TX 100 W 50 dBm` med PEP-värdet rakt under. Om radion bara lämnar relativ effekt (`%`) visas ingen dBm.

### Buggfixar
- **Stabilitet, CAT & TUI**: Åtgärdade ett antal buggar inom QRB-trådsäkerhet, QRZ-inloggning och `F5`-uppslag, CAT/PTT-hantering och modellnamn vid anslutning, mätarformatering, radioinställningar vid låg terminalhöjd, DX-klusterutkö, ADIF-import (`PSK31`/`PSK63` samt dubblettkontroll), DXCC-prefixprioritet och tävlingsstatistik.

### Tester
- Nya tester för S-meter/brusgolv/dBm samt regressionstester för buggfixarna (totalt 217 tester).

## [1.5.2] - 2026-12-13

### Buggfixar
- **Inställningar & gränssnitt**: `Esc` i `F12` ångrar nu osparade ändringar (i stället för att spara), `F12 -> Radiostyrning` skriver inte längre över osparade fält, `w`/`s` loggradsflytt sparas i databasen, temaeditorns snabbval `1–8` uppdaterar förhandsgranskningen, `UEI-tema` behåller sina radfärger, och modaler hanterar fönsterändring, Unicode och musklick utan frysningar.
- **Contest & ADIF**: Bättre tolkning av förkortade utbyten när valfria fält utelämnas, konsekvent dubblettkontroll mellan `USB`/`LSB` och `SSB`, korrekt löpnummerberäkning efter numeriska fält, rätt sidhöjd vid rullning i Contest-läge samt ADIF 3.1.8-export av digitala submoder (`FT4`, `JS8`, `Q65`, `PSK31` m.fl.).
- **Nätverk, QRZ, DX-kluster & CAT**: Icke-blockerande geokodning, DNS-uppslag och `F5` QRZ-uppslag så att gränssnittet aldrig fryser vid dåligt nät/offline, stabilare DX-klusteranslutning med utgående spotkö och live-omkonfigurering, bättre QRZ-cache och sessionshantering samt säkrare SQLite-transaktioner och DXCC-snedstrecksuppslag.

### Prestanda
- **Lägre CPU och snabbare logghantering**: Huvudloopen och modaler ritar inte längre om i onödan i viloläge, snabbare Contest-poängberäkning, binärsökning i DXCC, snabbare ADIF-import, samlade SQLite-transaktioner vid bulkuppdateringar samt parallell nedstängning av bakgrundstrådar.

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
