# Utvecklingsplan för UEI-Logg

I den här filen presenteras ideer och sådant som kan komma att bli
verklighet och utvecklas, det beror på lite vad som kommer först och
prioriteringen avgörs rätt mycket om jag saknar något själv eller
så. 

Buggfixar har alltid prioritet så de kommer släppas successivt under
ökande patchlevels på main, här finns också grenen *bughunt* som
innebär lite större rundröjning i koden med risk att något går
sönder på riktigt. 

Vanlig utveckling sker annars på grenen dev som mergas till main med
jämna mellanrum även mellan releaser. Main kan sägas vara en
"nightly" men det beror förstås på hur ofta jag har lust att
uppdatera den.

## 1. Buggar som ska åtgärdas

### 1.1 Prio 0 - Otroligt viktia att lösa snabbt

### 1.2 Prio 1 - Viktiga att de löses inom kort
 
### 1.3 Prio 2 - Viktiga men kan vänta

### 1.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid

## 2. Planer för nya funktioner

### 2.1 ~~**Automatisk backup av sqlite-databasen**~~ *(Klart)*
    - [x] Automatisk WAL-säker SQLite-backup vid start (`.1`–`.5`, raderar `.6`) via SQLite Online Backup API
    - [x] Manuell backup-funktion på inställningssidan (`F12` -> *Backup DB*)

### 2.2 ~~Inställningssidan (`F12`)~~ *(Klart)*
    - [x] Städa upp den så den blir snyggare, mer homogen och enklare
    - [x] Ta bort alla F-tangenter som hoppar till olika fält, bara onödigt plottrigt
    - [x] Gå att välja fält med musen
    - [x] Gör den till två kolumner
    - [x] Dela upp den i logiska undergrupper

### 2.3 - **Stöd för fler loggtjänster**: Direktuppladdning eller smidig export mot t.ex. Club Log, eQSL och LoTW (via `tqsl`) som komplement till QRZ.COM.

### 2.4 **Utökad statistikvy**: Separat statistikskärm med band-/mode-matris (antal QSO och körda DXCC per band och trafiksätt).

### 2.5 ~~Stationsdata som saknas i stationsinställningarna~~ *(Klart)*
    - [x] ITU zon (`MY_ITU_ZONE` i ADIF, t.ex. `18`)
    - [x] CQ zon (`MY_CQ_ZONE` i ADIF, t.ex. `14`)
    - [x] E-post (`EMAIL` i Cabrillo 3.0)
    - [x] Klubb (`CLUB` i Cabrillo 3.0)
    - [x] Län (`MY_STATE` i ADIF, t.ex. `AB`, `E`, `O`, `M`)
    - [x] Distrikt (SM-distrikt `0`–`7`)
    - [x] Kommun (`MY_CNTY` i ADIF, t.ex. för svenska diplom och tester)

### 2.6 ~~**Export i Cabrillo 3.0-format (`.cbr` / `.log`)**~~ *(Klart)*
    - [x] **Cabrillo 3.0** (`START-OF-LOG: 3.0`) med frekvens/band- och mode-mappning (`PH`/`CW`/`FM`/`RY`/`DG`).
    - [x] Egen 2-kolumns exportdialog (`F12` $\rightarrow$ *Exp. Cabrillo*) förifylld från `station.conf` + `contest_meta`.
    - [x] Valbara Cabrillo-kategorier (`CATEGORY-OPERATOR`, `BAND`, `POWER`, `MODE`, `ASSISTED`, `STATION`, `TRANSMITTER`) samt `CLUB`, `EMAIL`, `CLAIMED-SCORE`, `SOAPBOX`.
    - [x] Sparar valda parametrar i databasens `contest_meta`-tabell före fildialog och export.

### 2.7 ~~**Automatisk gissning av CQ-zon och ITU-zon**~~ *(Klart)*
    - [x] Läs in CQ- och ITU-zoner från `@E:`-raderna i `dxcc.txt` (helt offline) och använd användarens anropssignal som exakt grund för enzonsländer.
    - [x] Använd Maidenhead-lokatorn (`locator_to_latlon()`) som förfining för flerzonsländer (t.ex. USA, Kanada, Ryssland, Australien), vid portabelkörning utomlands eller om signal saknas.
    - [x] Fyll endast i `CQ-zon` och `ITU-zon` automatiskt i `F12` när fälten är tomma (skriv aldrig över manuellt inmatade värden) med tydlig statusnotis.

### 2.8 ~~**Kapitalisering av Klubb (klubbsignal)**~~ *(Klart)*
    - [x] Kapitalisera fältet *Klubb* (`CLUB` i `station.conf`, `F12` och Cabrillo-exportdialogen) automatiskt till versaler på samma sätt som `Signal`, `Lokator` och `Län` (t.ex. `sk5lw` $\rightarrow$ `SK5LW`).

## 3. Övriga förbättringar

- **Ökad portabilitet (macOS, FreeBSD/OpenBSD/NetBSD, Alpine/musl & ARM64)**:
  - Ersätt GNU-specifika och äldre anrop (`_GNU_SOURCE`, `strcasestr`, `timegm`, `usleep`) med ren POSIX.1-2008 (`nanosleep` och egna små hjälpfunktioner) samt fallback om `<stdatomic.h>` saknas.
  - Plattformsoberoende laddning av Hamlib (`.dylib` på macOS, `.so` på BSD), portskanner för `/dev/cu.*` (macOS) och `/dev/cuaU*` (BSD) samt OS-anpassad gruppkontroll (`dialout` / `dialer` / macOS).
  - Portabel upplösning av programmets sökväg (ersätt Linux-specifik `/proc/self/exe`), `ncursesw`-headerdetektering, `SO_NOSIGPIPE` på macOS/BSD samt `pkg-config`- och arkitekturkontroll i `Makefile` och `configure`.
- **Automatisk CI (GitHub Actions)**: Bygg och kör hela testsviten (`make check` med `-Werror`) automatiskt med GCC, Clang och Alpine/musl vid varje push.
- **Minnes- och sanitizertestning**: Lägg till ett byggmål (t.ex. `make sanitize`) med AddressSanitizer och UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`) mot testsviten.
- **Miljövariabler (`NO_COLOR`)**: Respektera standarden `NO_COLOR` vid start genom att automatiskt välja monokromt tema om variabeln är satt.

---

## 4. ~~Plan för Contest Mode (Tävlingsläge)~~ *(Klart i v1.3.0)*

*(Implementerat i `src/contest.h`/`src/contest.c`, `contests/*.contest`, `src/tui.c`, `src/main.c`, `src/settings.c`, `src/help.c` samt testavsnitt `[22]`.)*

### 4.1 Grundidé & avgränsning (v1)
Ett snabbt, avskalat och datadrivet tävlingsläge (**Contest-mode**) som är knutet till respektive SQLite-databas (`.sq3`). När en tävlingsdatabas öppnas aktiveras Contest-mode automatiskt med rätt tävlingsprofil och löpnummer, medan den vanliga loggboken (`qsolog.sq3`) förblir i **DX-mode** (det vanliga vardagsläget).

- **Sömlös växling mellan Contest-mode och DX-mode**: Byter man från Contest-mode tillbaka till **DX-mode** (på samma databas eller efter byte/import till `qsolog.sq3`) visas samtliga loggrader som vanligt i DX-mode med **bästa möjliga match** mot all sparad data (`RST`, `Namn`, `QTH`, `Lokator`, `QRB`/`QUJ`, `DXCC`, `Notering` m.m.), medan extra tävlingsdata (`contest_id`, `stx`, `srx`, `cqz`, `ituz`) bevaras intakt i databasen.
- **Ingår i v1**: En egen regelfil per tävling (`~/.ueilogg/contests/*.contest` inkl. AM-testen, CQ WW, NAC, SAC och SSA Portabeltest), utökad databasmodell, kompakt inmatningsruta (2 inmatningsrader + integrerad Check-remsa), förenklad 1-raders loggtabell, DUPE-kontroll, Auto-fill, Check Partial, snabbkorrigering med `Upp`-pil samt "Starta ny tävling"-guide.
- **Avvaktar till v2**: Export till EDI (REG1TEST) samt ev. CW-nyckling (`cwdaemon`/Winkeyer). Vanlig ADIF 3.1.8-export med alla nya tävlingsfält och Cabrillo 3.0-export (`2.6`, redan klart) fungerar direkt i v1.

### 4.2 En egen regelfil per tävling (`~/.ueilogg/contests/*.contest`)
Istället för en enda stor fil får **varje tävling sin egen självdokumenterande regelfil** i katalogen `~/.ueilogg/contests/`:
- `am-testen.contest`
- `cq-ww-ssb.contest`
- `cq-ww-cw.contest`
- `nac.contest`
- `sac-ssb.contest`
- `sac-cw.contest`
- `ssa-portabel.contest`
- `TEMPLATE.contest` *(kommenterad mall & fusklapp för egna tävlingar)*

**Varför 1 fil per tävling i enkelt `NYCKEL=VÄRDE`-format?**
- Samma bekanta syntax som `station.conf` (inga JSON/YAML-fällor, fritt med `#`-kommentarer).
- Lätt att dela mellan radioamatörer – bara lägg en `.contest`-fil i `~/.ueilogg/contests/`.
- Standardfiler kopieras från `contests/` (eller `/usr/share/ueilogg/contests/`) endast om filen saknas, så användarens egna ändringar skrivs aldrig över.

**Exempel på komplett regelfil (`~/.ueilogg/contests/ssa-portabel.contest`)**:

```ini
# =========================================================
# SSA Portabeltest (SMP)
# Tid: 3:e hela helgen i maj & aug, söndag 07:00-11:00 UTC
# Band: 80 m (CW 3525-3575, SSB 3600-3670)
#       40 m (CW 7010-7040, SSB 7060-7130)
# Effektklass (MY_EXCH):
#   01 = >20 W, 02 = 5-20 W, 03 = 1-5 W, 04 = <1 W
# =========================================================

ID=SSA-PORTABEL
NAME=SSA Portabeltest (SMP)
BANDS=80m,40m
MODES=CW,SSB
DEFAULT_BAND=80m
DEFAULT_MODE=SSB

# Nyckelord: RST, NR, GRID/LOC, QTH, NAME, CQZ, ITUZ, EXCH, NOTE
SENT=RST EXCH GRID
RCVD=RST EXCH GRID
MY_EXCH=02

# Dubblettregel: BAND_MODE | BAND | ONCE
DUPE=BAND_MODE

# Multiplikator: NONE | DXCC_BAND | GRID4 | EXCH_BAND | CQZ_BAND
MULT=NONE

# Poängmodell: NONE | QSO_ONLY | QSO_X_MULT | AM_TEST | CQWW | NAC_KM_GRID4 | SAC_SCAND | SMP_10KM_PWR
SCORE=SMP_10KM_PWR
```

**Färdiga standardfiler som ingår i projektet (`contests/`)**:

| Filnamn | `DEFAULT_BAND` / `MODE` | `SENT` / `RCVD` | `DUPE` | `MULT` | `SCORE` |
|---|---|---|---|---|---|
| `am-testen.contest` | `80m` / `AM` | `RST NAME QTH` | `BAND` | `NONE` | `AM_TEST` *(1 p fast, 2 p `/P`, ×2 vid egen `/P`)* |
| `cq-ww-ssb.contest` | `20m` / `SSB` | `RST CQZ` | `BAND` | `DXCC_BAND+CQZ_BAND` | `CQWW` *(3 p annan kontinent, 1 p samma kontinent/annat land, 0 p eget land × DXCC+Zon/band)* |
| `cq-ww-cw.contest` | `20m` / `CW` | `RST CQZ` | `BAND` | `DXCC_BAND+CQZ_BAND` | `CQWW` *(3 p annan kontinent, 1 p samma kontinent/annat land, 0 p eget land × DXCC+Zon/band)* |
| `nac.contest` | `2m` / `SSB` | `RST GRID` | `BAND` | `GRID4` | `NAC_KM_GRID4` *(1 p/km × bandmult + 500 p/ny storlokator)* |
| `sac-ssb.contest` | `20m` / `SSB` | `RST NR` | `BAND` | `DXCC_BAND` | `SAC_SCAND` *(2 p EU ej Norden, 3 p DX × DXCC/band)* |
| `sac-cw.contest` | `20m` / `CW` | `RST NR` | `BAND` | `DXCC_BAND` | `SAC_SCAND` *(2 p EU ej Norden, 3 p DX × DXCC/band)* |
| `ssa-portabel.contest` | `80m` / `SSB` | `RST EXCH GRID` | `BAND_MODE` | `NONE` | `SMP_10KM_PWR` *(1 p/påbörjad 10 km × effektklass 1–4)* |

**Hur man enklast redigerar och dokumenterar regelfilerna**:
1. **Redigering direkt i UEI-Logg eller valfri editor**:
   - Redigera direkt med t.ex. `nano ~/.ueilogg/contests/nac.contest`.
   - I tävlingsmenyn (`F12` $\rightarrow$ Tävling) finns **`[E] Redigera regelfil`** (pausar TUI:t, öppnar filen i `$EDITOR` / `nano` / `vi` och laddar automatiskt om reglerna när editorn stängs) samt **`[N] Ny regelfil`** (kopierar `TEMPLATE.contest` till ett nytt namn och öppnar den direkt).
   - Vid inläsning valideras filen med tydlig varning (filnamn + radnummer) om något värde är felstavat, utan att programmet kraschar.
2. **Dokumentation i tre lager**:
   - **`TEMPLATE.contest`** i `~/.ueilogg/contests/` fungerar som både mall och alltid tillgänglig fusklapp med alla nycklar och nyckelord.
   - **Inbyggd hjälp (`F9`)**: Egen flik `[9] Contest` som listar alla nyckelord, kortkommandon och sökvägen till regelfilerna.
   - **Manualen (`manual/manual.tex`) & `man ueilogg`**: Kort referensavsnitt för `.contest`-formatet.

**Fördefinierade nyckelord** *(skiftlägesokänsliga)*:

| Nyckelord | Förifylls automatiskt i `Sänt` | Mappas till i loggboken från `Mottaget` |
|---|---|---|
| **`RST`** | `59` (SSB/AM/FM) eller `599` (CW/RTTY/DIGI) | `rst_rcvd` *(valfritt att skriva – fylls i automatiskt om utelämnat)* |
| **`NR`** | Nästa löpnummer (`001`, `002`, ...) | `srx` (`stx` från `Sänt`) |
| **`GRID`** / **`LOC`** | Egen lokator från `station.conf` | `gridsquare` (versaler) + automatisk **QRB (km) & QUJ (°)** samt `srx` |
| **`QTH`** | Eget QTH från `station.conf` (eller `MY_EXCH`) | `qth` samt `srx` |
| **`NAME`** | Eget namn från `station.conf` | `name` samt `srx` |
| **`CQZ`** | Egen CQ-zon från `station.conf` (ev. override via `MY_EXCH`) | `cqz` samt `srx` |
| **`ITUZ`** | Egen ITU-zon från `station.conf` (ev. override via `MY_EXCH`) | `ituz` samt `srx` |
| **`EXCH`** | Fast eget utbyte från `MY_EXCH` (t.ex. `AB`, `1E`, `SE-0012`) | `srx` |
| **`LAN`** | Eget län från `station.conf` | `srx` (t.ex. länsbokstav i svenska tester) |
| **`KOMMUN`** | Egen kommun från `station.conf` | `srx` (t.ex. kommunkod/namn i svenska tester) |
| **`NOTE`** | Fast text / tomt | `comment` |

**Tolkningsregler (förlustfritt – inget tappas bort)**:
- Ord i `SENT`-mallen som inte är kända nyckelord (t.ex. `SENT=RST NR SM5`) står kvar ordagrant som fast text (`59 001 SM5`).
- Allt i `Mottaget` som inte hör till ett nyckelord (eller extra ord som skrivs efter mallen) står kvar oförändrat i meddelandefältet (`srx`).
- Om mallen slutar med `QTH`, `NAME`, `EXCH` eller `NOTE` får det fältet hela resten av raden (så att t.ex. `59 014 Västra Götaland` inte klipps vid mellanslag).
- **Automatisk split/merge**: I UI:t skriver och ser man ett enda fält (`Sänt`/`Mott`, och om man hoppar över `59`/`599` fylls standard-RST i automatiskt); vid sparning delas det upp i standardkolumnerna (`rst_sent`/`rst_rcvd`, `stx`/`srx`, `gridsquare`, `qth`, `name`, `cqz`, `ituz`, `comment`) och slås ihop igen vid redigering.
- **Profilinställningar**: `DEFAULT_BAND` och `DEFAULT_MODE` sätter startband/mode när ny tävling startas; `SCORE=` styr live-poängräkningen i statistikrutan (`AM_TEST`, `CQWW`, `NAC_KM_GRID4`, `SAC_SCAND`, `SMP_10KM_PWR`, `QSO_X_MULT` m.fl.).

### 4.3 Databasändringar (SQLite3 & ADIF 3.1.8)
Befintliga kolumner (`rst_sent`, `rst_rcvd`, `gridsquare`, `qth`, `name`, `comment`, `distance`) återanvänds direkt. Utöver dem läggs **5 nya kolumner** till i `qsos` (med automatisk och bakåtkompatibel `ALTER TABLE`-migrering):
- `stx` – sänt tävlingsutbyte / meddelande (`ADIF: STX` / `STX_STRING`)
- `srx` – mottaget tävlingsutbyte / meddelande (`ADIF: SRX` / `SRX_STRING`)
- `cqz` – mottagen CQ-zon (`ADIF: CQZ`)
- `ituz` – mottagen ITU-zon (`ADIF: ITUZ`)
- `contest_id` – tävlings-ID (`ADIF: CONTEST_ID`)

**ADIF 3.1.8-export & import**:
- Vanliga QSO:n utan tävlingsdata påverkas inte alls (tomma fält skrivs inte ut).
- `<RST_SENT>` / `<RST_RCVD>` innehåller alltid enbart den rena rapporten (`59`/`599`), så QRZ.COM, LoTW och Club Log accepterar filen utan varningar.
- Tolkade standardfält skrivs i sina rätta ADIF-taggar (`<GRIDSQUARE>`, `<DISTANCE>`, `<QTH>`, `<NAME>`, `<COMMENT>`, `<CQZ>`, `<ITUZ>`).
- För `stx`/`srx` används `<STX>`/`<SRX>` när värdet är rent numeriskt (t.ex. `001`) och `<STX_STRING>`/`<SRX_STRING>` när det innehåller text eller flera delar (t.ex. `02 JO89VJ`).
- En tävlingslogg kan exporteras till ADIF och importeras förlustfritt in i huvudloggen (`qsolog.sq3`) eller laddas upp till QRZ.COM/LoTW.

Exempel på exporterade ADIF-rader:
```text
# SAC-SSB
<CALL:6>OH2XYZ ... <RST_SENT:2>59 <RST_RCVD:2>59 <CONTEST_ID:7>SAC-SSB <STX:3>143 <SRX:3>088 <EOR>

# CQ WW SSB
<CALL:4>K1LZ ... <RST_SENT:2>59 <RST_RCVD:2>59 <CONTEST_ID:9>CQ-WW-SSB <STX_STRING:2>14 <SRX_STRING:2>05 <CQZ:2>05 <EOR>

# SSA Portabeltest
<CALL:6>SM7ABC ... <RST_SENT:2>59 <RST_RCVD:2>59 <GRIDSQUARE:6>JO65FR <DISTANCE:3>312 <CONTEST_ID:12>SSA-PORTABEL <STX_STRING:9>02 JO89VJ <SRX_STRING:9>03 JO65FR <EOR>

# AM-testen
<CALL:6>SM5XYZ ... <MODE:2>AM <RST_SENT:2>59 <RST_RCVD:2>58 <NAME:5>Kalle <QTH:6>Arboga <CONTEST_ID:9>AM-TESTEN <STX_STRING:16>Anders Stockholm <SRX_STRING:12>Kalle Arboga <EOR>
```

Dessutom skapas en liten metadata-tabell `contest_meta (key TEXT PRIMARY KEY, value TEXT)` per `.sq3`-databas som lagrar databasens egna tävlingsinställningar (`enabled`, vald profil, `my_exch`, `work_mode`, valfria tillfälliga portabel-overrides `my_call`/`my_grid`/`my_qth` så `station.conf` inte behöver ändras vid fältkörning, samt sparade Cabrillo-parametrar).

### 4.4 Skärmlayout i Contest Mode (helhetsskiss)
Inspirerad av etablerade tävlingsprogram (**TLF**, **N1MM+**, **DXLog**, **YFKtest**) hålls allt beslutsunderlag i samma blickfång – med **Sänt** och **Mott** som ersätter `RST S`/`RST R`, färgkodning direkt på `Signal`, integrerad Check Partial-rad, bandfördelning i statistikrutan och nyaste QSO överst i loggtabellen:

```text
┌─ Contest-statistik (SAC-SSB) ─────────────────────────────────────────┐
│ QSO: 142   Mults: 38   Poäng: 12 464   Rate: 72/54/h          [RUN]  │
│ Band: 80m(18)  40m(44)  [20m(62)]  15m(14)  10m(4)                    │
└───────────────────────────────────────────────────────────────────────┘
┌─ Contest: SAC-SSB [RUN] ─────────────────────────────── [NY MULT!] ───┐
│ Signal: [OH2XYZ   ]  Sänt: [59 143       ]  Mott: [59 088        ]    │
│ Band: [20 m ]  Frekv: [14.215  ]  Mode: [SSB]  Finland         21:42  │
│ Match: OH2XYZ (40m)  OH2XYA (80m)             Körd på: 40m            │
└───────────────────────────────────────────────────────────────────────┘
┌─ Logg (sac-ssb_2026-10.sq3) ──────────────────────────────────────────┐
│ #   Datum   Tid   Signal    Band Mode  Sänt            Mottaget       │
│ 142 261010  2141  LA1K      20m  SSB   59 142          59 005         │
│ 141 261010  2140  SM7ABC    20m  SSB   59 141          59 014         │
└───────────────────────────────────────────────────────────────────────┘
```

- **Contest-statistikrutan (2 rader)**: Rad 1 visar `QSO`, `Mults`, live-`Poäng` (enligt `SCORE=`), `Rate 10m`, `Rate 60m` och `RUN`/`S&P`. Rad 2 visar antal QSO per band med aktivt band markerat.
- **Inmatningsrutan**:
  - **Rad 1**: `Signal`, `Sänt` (förifylls automatiskt enligt mallen), `Mott`. Själva `Signal`-fältet färgkodas i realtid (**Röd** = `DUPE!`, **Grön/Gul** = `NY MULT!`, **Normal** = nytt giltigt QSO) utöver ram-badgen. När `Mott` är tomt visas en **nedtonad format-hint** direkt i fältet utifrån regelfilens `RCVD=` (t.ex. `RST EXCH GRID` eller `RST NAME QTH`).
  - **Rad 2**: `Band`, `Frekvens`, `Mode`, **live QRB & bäring** (t.ex. `312 km 215°` när `GRID`/`LOC` används) eller **DXCC** (i HF-tävlingar), samt kompakt `Tid UTC`.
  - **Rad 3 (Check-remsa & fälthint)**: Vid fokus i `Signal` visas partiella träffar (`Match:`) samt vilka band stationen redan körts på (`Körd på:`). Vid fokus i `Sänt`/`Mott` visas **ordningshint från regelfilen** med nästa förväntade fält markerat (t.ex. `Format: RST  [EXCH]  GRID`).

### 4.5 Förenklad loggtabell (1 rad per QSO, nyaste överst)
I Contest Mode döljs noteringsrader, QRZ-flaggor och överflödiga kolumner så att varje QSO alltid tar exakt 1 rad och visar enbart det viktigaste – med **senast loggade QSO överst** direkt intill inmatningsrutan:

```text
#   Datum   Tid   Signal    Band Mode  Sänt            Mottaget          QRB
 2  261208  2141  OH2XYZ    2m   SSB   59 JO89VJ       59 KP20LE       398 km
 1  261208  2140  SM7ABC    2m   SSB   59 JO89VJ       59 JO65FR       312 km
```

*(Kolumnen `QRB` visas automatiskt när tävlingsprofilen innehåller `GRID`/`LOC`; annars visas `#`, `Datum`, `Tid`, `Signal`, `Band`, `Mode`, `Sänt`, `Mottaget`.)*

### 4.6 Arbetsflöde & smarta tävlingshjälpmedel
- **Automatiskt löpnummer (`NR`) & smart markörplacering**: När regelfilens `SENT=` innehåller `NR` sätts löpnumret som standard först (`001`, `002`, ...) – eller på den position `NR` har i mallen – och förtrycks automatiskt i `Sänt`. Efter inmatning av `Signal` placeras markören automatiskt **efter det förtryckta löpnumret** (i `Sänt` vid `Tab`, respektive direkt i `Mott` efter ev. förtryckt `59`/`599` vid `Space`) så man aldrig råkar skriva över löpnumret. Efter varje sparat QSO räknas `NR` upp med `+1` utifrån `max(NR) + 1` i databasen (så omstart eller radering av tidigare rader aldrig ger dubbletter), och vid mode-byte (`SSB` $\leftrightarrow$ `CW`) uppdateras `59`/`599` automatiskt med bibehållet `NR`.
- **`Space`, `Tab` & sömlös `Backspace`**: I `Signal` hoppar `Space` direkt till `Mott` (förbi auto-fyllda `Sänt`). I `Mott` (och `Sänt`) skriver `Space` ett vanligt mellanslag mellan orden (t.ex. `014 JO65FR` eller `Kalle Arboga`). `Backspace` i ett tomt `Mott`-fält hoppar direkt tillbaka till slutet av `Signal`, och `Tab`/`Shift+Tab` stegar genom alla redigerbara fält (`Signal`, `Sänt`, `Mott`, `Band`, `Frekv`, `Mode`).
- **Redigering i fältet (Överskrivning som default)**: I Contest-mode flyttar **Pil vänster/höger** markören inom det aktiva fältet, och inmatningsläget är **överskrivning (`OVR`)** som standard (så man blixtsnabbt kan skriva över felaktiga tecken/siffror utan att radera först; `Insert` kan växla till `INS` vid behov).
- **DUPE-varning & `/P`-hantering i realtid**: Kontrolleras direkt när signalen skrivs in (enligt `DUPE=BAND_MODE`, `BAND` eller `ONCE`; `SM5ABC` och `SM5ABC/P` räknas som separata stationer, och `/P` ger automatiskt 2 poäng i AM-testen). `Enter` på en DUPE kräver bekräftelse.
- **Auto-fill från tidigare band**: Om stationen redan körts på ett annat band i samma tävling förifylls dess fasta utbytesfält (`GRID`, `QTH`, `NAME`, `CQZ`, `ITUZ`, `EXCH`) automatiskt i `Mott`, medan `NR` lämnas tomt.
- **Check Partial & "Körd på"-band**: Visas direkt på Rad 3 i inmatningsrutan (vid 3+ tecken i `Signal`) så ögonen aldrig behöver lämna inmatningsområdet.
- **Snabbkorrigering av senaste QSO**: När `Signal`-fältet är tomt öppnar **`Upp`-pil** direkt det senast loggade QSO:t (raden precis under inmatningsrutan) för snabb rättning, och `Enter` tar dig tillbaka till nästa nya QSO.
- **`RUN` / `S&P` (`Ctrl+R`) & VFO-wipe**: I `S&P`-läge töms `Signal` automatiskt om radions VFO (via CAT) flyttas mer än ~500 Hz.
- **Lugn bakgrund**: QRZ auto-uppslag och QRZ auto-direktloggning pausas automatiskt i Contest Mode.
- **Snabbt frekvens-/bandbyte direkt i `Signal`-fältet**: Skriv en frekvens i kHz eller MHz (t.ex. `3650` eller `14.215`) i `Signal` och tryck `Enter` för att direkt byta frekvens/band (och QSY:a radion om CAT är på) utan att lämna Rad 1.
- **Varning med blink & pling vid ogiltigt tävlingsband (och mode)**: Om man byter till ett band (via formulär, kluster eller CAT/VFO) som inte ingår i regelfilens `BANDS=` (t.ex. WARC-band i SAC/CQ WW eller 20 m i AM-testen) varnar systemet direkt med **pling** (`beep()`) och **blinkande röd varning** (`[OGILTIGT BAND!]`) på Band-fältet/ram-badgen. (Samma varning om man växlar till ogiltigt `MODES=`.)
- **DX-kluster i Contest Mode**: Klick/`Enter` på en spot QSY:ar och fyller i signalen som vanligt; DUPE-spots tonas ned och nya multiplikatorer framhävs tydligt.
- **Genomförandeordning**: `2.1` (databasbackup, *klart*) $\rightarrow$ `2.2` + `2.5` (städad 2-kolumns `F12` + utökade stationsdata, *klart*) $\rightarrow$ `2.6` (Cabrillo 3.0-export, *klart*) $\rightarrow$ `4` (Contest Mode, *klart*).

### 4.7 "Starta ny tävling"-guide
I inställningsmenyn (`F12`) läggs ett enkelt tävlingsval in:
- Välj regelfil ur `~/.ueilogg/contests/*.contest` (med `[E]` för att redigera vald fil och `[N]` för att skapa ny från `TEMPLATE.contest`).
- Programmet föreslår ett färdigt databasnamn (t.ex. `nac_2026-12.sq3`), låter dig vid behov ange tillfällig portabel signal/lokator/QTH (t.ex. `SM5UEI/P`, `JO88AA`) som sparas enbart i den databasens `contest_meta`, skapar databasen och växlar direkt in i Contest-mode.
- När tävlingen är över byter man bara tillbaka till `qsolog.sq3` (eller slår om till **DX-mode**), så visas loggraderna som vanligt med bästa möjliga match mot lagrad data.

### 4.8 Planerade källkodsfiler & tester
- **Nya filer**: `src/contest.h`, `src/contest.c` (ren, `ncurses`-fri tävlingsmotor) samt katalogen `contests/` med `am-testen.contest`, `cq-ww-ssb.contest`, `cq-ww-cw.contest`, `nac.contest`, `sac-ssb.contest`, `sac-cw.contest`, `ssa-portabel.contest` och `TEMPLATE.contest`.
- **Ändringar**: `src/qsolog.h`, `src/db.c`/`db.h`, `src/logg.c`, `src/tui.c`/`tui.h`, `src/main.c`, `src/settings.c`, `src/help.c`, `Makefile`.
- **Tester (`bin/testing`)**: Nytt avsnitt `[22] Contest Mode` som täcker inläsning & validering av `.contest`-filer, SQLite-migrering, `contest_meta`, mallmotor (`SENT`/`RCVD`, mellanslag i sista fält, icke-nyckelord, utelämnad RST), `NR`-uppräkning, DUPE, Auto-fill, Check Partial, QRB från `GRID`/`LOC`, live-poäng samt ADIF-rundtur.

### 4.9 Framtida utbyggnad (v2 – avvaktar)
- ~~**Cabrillo 3.0-export (`.cbr`/`.log`)**~~ *(Klart i `2.6` – utökas automatiskt med `stx`/`srx` när Contest Mode införs).*
- **EDI (REG1TEST)-export (`.edi`)**: För nordiska och europeiska VHF/UHF-tester (som NAC).
- **CW-nyckling (`cwdaemon` / Winkeyer)**: Enkla F-knappsmakron (`CQ`, `599 TU` osv.) för CW-operatörer.
- **Efterinmatningsläge (Post-contest)**: Låst datum/tid mellan QSO:n för snabb inknappning från papperslogg.
- **Fler standardregelfiler i `contests/`**: T.ex. `cq-wpx.contest`, `iaru-hf.contest`, `ssa-mt.contest`, `pota.contest` och `field-day.contest`.
