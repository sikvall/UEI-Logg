# Ändringslogg (Changelog)

Här listas de viktigaste nyheterna och förbättringarna i **UEI-Logg**.

## [1.3.2] - 2026-12-11

### Nyheter
- **Utökad statistikskärm (`Ctrl+A`)**: Separat flikbaserad helskärmsvy med 5 flikar (`Band`, `Dagar`, `Vecka/Mån`, `År/Rekord` och `Diplom`): band-/mode-matris (QSO, DXCC och trafiksätt per band), veckodags- och UTC-timfördelning, statistik per månad, ISO-vecka och år, aktivitetsrekord/streaks, QRB-rekord, Topp 10 DXCC, diplomframsteg (`DXCC`, `WAZ` 40 CQ-zoner med zonkarta, `WAC` 6 kontinenter, svenska `SM0`–`SM7`-distrikt), logg-/QRZ-status samt interaktivt årsfilter (`y`), bandfilter (`b`), återställning (`r`) och export av Markdown-rapport (`e`).
- **Snabbväxling DX -> Contest (`Ctrl+W`)**: Växla
  sömlöst mellan DX-läge och Contest-läge direkt i inmatningsrutan (sparas per databas i `contest_meta`).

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
