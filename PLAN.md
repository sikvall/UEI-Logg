# 1. Utvecklingsplan för UEI-Logg (Generellt)

Buggfixar har alltid prioritet så de kommer släppas successivt under
ökande patchlevels på main, här finns också grenen *bughunt* som
innebär lite större rundröjning i koden med risk att något går
sönder på riktigt. 

Vanlig utveckling sker annars på grenen *dev* som mergas till main
med jämna mellanrum även mellan releaser. Main kan sägas vara en
"nightly" men det beror förstås på hur ofta jag har lust att
uppdatera den.


# 2. Buggar som ska åtgärdas

## 2.1 Prio 0 - Otroligt viktiga att lösa snabbt

## 2.2 Prio 1 - Viktiga att de löses inom kort
 
## 2.3 Prio 2 - Viktiga men kan vänta

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid


<<<<<<< HEAD
# 3. Planer för nya funktioner
=======
### 2.1 ~~**Automatisk backup av sqlite-databasen**~~ *(Klart)*
    - [x] Automatisk WAL-säker SQLite-backup vid start (`.1`–`.5`, raderar `.6`) via SQLite Online Backup API
    - [x] Manuell backup-funktion på inställningssidan (`F12` → *Backup DB*)
>>>>>>> 05a109c (Mer robust ./configure och byggsystem.)

## 3.1 Enkla förbättringar
    - [x] Sömlöst gå mellan contest- och DX-mode, genom att använda en funktionstangent (Ctrl+M)
    - [ ] Fixa så alla fält kan ändras i Contest-läge
    - [ ] Poäng per rad i contestläge för loggraderna, ska utgå från reglerna för respektive tävling

## 3.2 Uppladdning till andra loggböcker
- [ ] Direktuppladdning eller smidig export mot t.ex. 
    - [ ] Club Log, 
    - [ ] eQSL och 
    - [ ] LoTW (via `tqsl`) 

## 3.3 Teman - gör dem mer generella och återanvändningsbara

SYNOPS: Idén är att vi ska kunna exportera och importera teman
mellan olika applikationer som har liknande TUI. Detta innebär att
temafilerna bör vara rena textfiler men beskrivna tydligt så att
både en människa och en agent enkelt kan skriva en importör för dem
och återanvända dem enkelt. På så vis kan vi flytta temafiler mellan
applikationer, enkelt skapa nya och justera dem utan att ändra i
källkoden. När man väljer tema läser vi in filerna från
temakatalogen och låter användaren applicera valt tema.

<<<<<<< HEAD
### 3.3.1 Skapa ett särskilt temaspråk
=======
### 2.6 ~~**Export i Cabrillo 3.0-format (`.cbr` / `.log`)**~~ *(Klart)*
    - [x] **Cabrillo 3.0** (`START-OF-LOG: 3.0`) med frekvens/band- och mode-mappning (`PH`/`CW`/`FM`/`RY`/`DG`).
    - [x] Egen 2-kolumns exportdialog (`F12` → *Exp. Cabrillo*) förifylld från `station.conf` + `contest_meta`.
    - [x] Valbara Cabrillo-kategorier (`CATEGORY-OPERATOR`, `BAND`, `POWER`, `MODE`, `ASSISTED`, `STATION`, `TRANSMITTER`) samt `CLUB`, `EMAIL`, `CLAIMED-SCORE`, `SOAPBOX`.
    - [x] Sparar valda parametrar i databasens `contest_meta`-tabell före fildialog och export.
>>>>>>> 05a109c (Mer robust ./configure och byggsystem.)

Språket ska vara enkelt att förstå, ha enkla nyckelord på engelska och vara fritt utbytbart mellan applikationer och enkelt att begripa vad varje värde egentligen innebär. KEYWORD=VALUE är ett föredraget sätt. Rader som börjar med # ska behandlas som rena kommentarer och ignoreras, även om det finns whitespace 

<<<<<<< HEAD
### 3.3.2 Temafärger skall gå att utbyta mellan olika applikationer med liknande typ av TUI
=======
### 2.8 ~~**Kapitalisering av Klubb (klubbsignal)**~~ *(Klart)*
    - [x] Kapitalisera fältet *Klubb* (`CLUB` i `station.conf`, `F12` och Cabrillo-exportdialogen) automatiskt till versaler på samma sätt som `Signal`, `Lokator` och `Län` (t.ex. `sk5lw` → `SK5LW`).
>>>>>>> 05a109c (Mer robust ./configure och byggsystem.)

Färgerna måste vara enkelt relaterbara och därmed ha nyckelord som kan tänkas betyda samma sak i olika applikationer, exempelvis BACKGROUND_COLOR eller NORMAL_TEXT liksom HEADER eller HIGHLIGHT. Dessa är bara exempel, du får hitta på erforderliga nyckelord så det fungerar.

## 3. Övriga förbättringar

<<<<<<< HEAD
### 3.3.3 Beskriv temaspråket väl i själva temafilen så att det också kan tolkas av agenter och människor samt användas i andra applikationer
=======
- **Ökad portabilitet (macOS, FreeBSD/OpenBSD/NetBSD, Alpine/musl & ARM64)**:
  - Ersätt GNU-specifika och äldre anrop (`_GNU_SOURCE`, `strcasestr`, `timegm`, `usleep`) med ren POSIX.1-2008 (`nanosleep` och egna små hjälpfunktioner) samt fallback om `<stdatomic.h>` saknas.
  - Plattformsoberoende laddning av Hamlib (`.dylib` på macOS, `.so` på BSD), portskanner för `/dev/cu.*` (macOS) och `/dev/cuaU*` (BSD) samt OS-anpassad gruppkontroll (`dialout` / `dialer` / macOS).
  - Portabel upplösning av programmets sökväg (ersätt Linux-specifik `/proc/self/exe`), `SO_NOSIGPIPE` på macOS/BSD samt plattformsanpassning i `Makefile` (`ncursesw`-fallback, `pkg-config`/`pkgconf` och arkitekturkontroll för `lib/libcurl.a` är nu infört i `configure`).
- **Automatisk CI (GitHub Actions)**: Bygg och kör hela testsviten (`make check` med `-Werror`) automatiskt med GCC, Clang och Alpine/musl vid varje push.
- **Minnes- och sanitizertestning**: Stöd för AddressSanitizer och UndefinedBehaviorSanitizer finns nu i `./configure --enable-sanitize` (`-fsanitize=address,undefined`); komplettera ev. med eget kortkommando `make sanitize` i `Makefile` och CI-körning.
- **Miljövariabler (`NO_COLOR`)**: Respektera standarden `NO_COLOR` vid start genom att automatiskt välja monokromt tema om variabeln är satt.
>>>>>>> 05a109c (Mer robust ./configure och byggsystem.)

I temafilen är det viktigt att beskriva vad värdena egentligen är, min och max-värden eller vad som nu är okej eller inte. Det kan göras som tillägg till nyckelordet exempelvis PERCENT[0-100]=66 indikerar att värdet KAN vara 0-100 men är just nu 66. 

För textsträngar bör värdet i stället indikera en maximal förväntad längd. Beskrivningar i filen bör vara som kommentarer och inledas med # 

### 3.3.4 Exportera nuvarande teman till separata filer i temaspråket

Vi provar här att extrahera teman från att vara direkt beskrivna i källkoden till separata temafiler i det språket som vi skapat. Språket ska också dokumenteras i en egen dokumentationsfil themelang.md som ska fungerar som input till en AI-modell eller dokumentation för en människa som ska jobba med det.

### 3.3.5 Implementera inläsning av teman vid uppstart

Inläsningen kan vänta tills användaren behöver välja tema. Dels ska temafilerna har rimliga namn men även inne i tema-filen ska det finnas ett NAME=uei-tema eller liknande som visar vad namnet som ska visas är.

### 3.3.6 Låt programmet skriva ner standardteman

Vi avslutar med att exportera alla temainställningarna till dessa filer och vid installationen ska de installeras i antingen användares .ueilogg/theme eller på ett lämpligt ställe för alla användare i systemet. Dokumentera detta.

Provkör och bygg. 

## 3.4 Framtida utbyggnad av Contestläget

### 3.4.1 Poängberäkningsregler

I contest-filerna som beskriver respektive contest ska vi lägga till reglerna för hur poäng beräknas. Det innebär att vi kan automatiskt under contest beräkna poäng för varje rad, multiplier och liknande som vi får och hålla koll på poängen hela tiden, fylla i POINTS CLAIMED och liknande för cabrilloexport.

- [ ] Gå igenom regelfilerna och leta upp reglerna
- [ ] Implementera reglerna för poängberäkning i filerna
- [ ] Implementera inläsning och automatiskt poängberäkning i contestläge
- [ ] Visa vilken poäng vi skulle få för varje signal vi loggar i loggrutan
- [ ] Visa poäng för varje rad i QSO-loggen

### 3.4.2 EDI Export

EDI (REG1TEST)-export (`.edi`): För nordiska och europeiska VHF/UHF-tester (som NAC). Se till att beskriva detta väl i mansida, onlinehjälp och manualen i LaTeX.

### 3.4.3 Efterinmatningsläge (Post-contest)

<<<<<<< HEAD
Låst datum/tid mellan QSO:n för snabb inknappning från papperslogg.
=======
**Hur man enklast redigerar och dokumenterar regelfilerna**:
1. **Redigering direkt i UEI-Logg eller valfri editor**:
   - Redigera direkt med t.ex. `nano ~/.ueilogg/contests/nac.contest`.
   - I tävlingsmenyn (`F12` → Tävling) finns **`[E] Redigera regelfil`** (pausar TUI:t, öppnar filen i `$EDITOR` / `nano` / `vi` och laddar automatiskt om reglerna när editorn stängs) samt **`[N] Ny regelfil`** (kopierar `TEMPLATE.contest` till ett nytt namn och öppnar den direkt).
   - Vid inläsning valideras filen med tydlig varning (filnamn + radnummer) om något värde är felstavat, utan att programmet kraschar.
2. **Dokumentation i tre lager**:
   - **`TEMPLATE.contest`** i `~/.ueilogg/contests/` fungerar som både mall och alltid tillgänglig fusklapp med alla nycklar och nyckelord.
   - **Inbyggd hjälp (`F9`)**: Egen flik `[9] Contest` som listar alla nyckelord, kortkommandon och sökvägen till regelfilerna.
   - **Manualen (`manual/manual.tex`) & `man ueilogg`**: Kort referensavsnitt för `.contest`-formatet.
>>>>>>> 05a109c (Mer robust ./configure och byggsystem.)

### 3.4.4 Fler standardregelfiler i `contests/`

Det finns förstås oräkneligt antal tester, se till att contestfilerna är så väldokumenterade att det är enkelt att skapa egna! Gå igenom regler för poängberäkning för de contests vi har och försök införa dem i regelfilerna så att det fungerar som tänktn.

Finns det fler som vi borde ha med här?

    - [ ] `cq-wpx.contest`, 
    - [ ] `iaru-hf.contest`, 
    - [ ] `ssa-mt.contest`, 

## 3.5 Gui-förbättringar

### 3.5.1 Lägga till en S-meter

Först ska vi undersöka om detta går att implementera:

Vi skulle kunna lägga till en S-meter kanske som läses från radion men bara visas om det finns en CAT-anslutning. Om det gör det, och det samtidigt går att läsa S-meterdata från radion så kan vi göra det. S-metern ska gå från S0-S9 och med röda markeringar för +10, +20, +40 och +60 dB över.

Indikering ska visa ett kvarhängande maxvärde medan själva mätaren visar i realtid vad som tas mot.

Om det går att implementera gör följande:

    - [ ] Dynamisk S-meter som bara visas om CAT-anslutning finns och S-värde kan läsas från radion
    - [ ] Graderas 0-9 samt 10, 20, 40 och 60 dB över som röda värden
    - [ ] Placera mätaren vid inmatningsrutan, en ny rad under de andra raderna, ta bort raden helt om den inte kan visas, ingen CAT-förbindelse finns eller värdet inte kan läsas från radion.


<<<<<<< HEAD
=======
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
- **Automatiskt löpnummer (`NR`) & smart markörplacering**: När regelfilens `SENT=` innehåller `NR` sätts löpnumret som standard först (`001`, `002`, ...) – eller på den position `NR` har i mallen – och förtrycks automatiskt i `Sänt`. Efter inmatning av `Signal` placeras markören automatiskt **efter det förtryckta löpnumret** (i `Sänt` vid `Tab`, respektive direkt i `Mott` efter ev. förtryckt `59`/`599` vid `Space`) så man aldrig råkar skriva över löpnumret. Efter varje sparat QSO räknas `NR` upp med `+1` utifrån `max(NR) + 1` i databasen (så omstart eller radering av tidigare rader aldrig ger dubbletter), och vid mode-byte (`SSB` ↔ `CW`) uppdateras `59`/`599` automatiskt med bibehållet `NR`.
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
- **Genomförandeordning**: `2.1` (databasbackup, *klart*) → `2.2` + `2.5` (städad 2-kolumns `F12` + utökade stationsdata, *klart*) → `2.6` (Cabrillo 3.0-export, *klart*) → `4` (Contest Mode, *klart*).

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
>>>>>>> 05a109c (Mer robust ./configure och byggsystem.)
