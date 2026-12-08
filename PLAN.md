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

2.1 **Automatisk backup av sqlite-databasen**. Detta bör ske varje gång som programmet startas så görst en backup av sqlite3 databasen som är inställd. På sedvanligtvis så döps de till .1 .2 .3 osv. Bevara 5 äldre kopior, radera den 6e när den ska rotera bort. Lägg till en backupfunktion på inställningssidan också. 

2.2 Inställningssidan börjar bli plottrig, vi behöver göra följande
    - [ ] Städa upp den så den blir snyggare, mer honogen och enklare
    - [ ] Ta bort alla F-tangenter som hoppar till olika fält, bara onödigt plottrigt
    - [ ] Gå att välja fält med musen
    - [ ] Gör den till två kolumner
    - [ ] Dela upp den i logiska undergrupper

2.3 - **Stöd för fler loggtjänster**: Direktuppladdning eller smidig export mot t.ex. Club Log, eQSL och LoTW (via `tqsl`) som komplement till QRZ.COM.

2.4 **Utökad statistikvy**: Separat statistikskärm med band-/mode-matris (antal QSO och körda DXCC per band och trafiksätt).

## 3. Övriga förbättringar

- **Ökad portabilitet (macOS, FreeBSD/OpenBSD/NetBSD, Alpine/musl & ARM64)**:
  - Ersätt GNU-specifika och äldre anrop (`_GNU_SOURCE`, `strcasestr`, `timegm`, `usleep`) med ren POSIX.1-2008 (`nanosleep` och egna små hjälpfunktioner) samt fallback om `<stdatomic.h>` saknas.
  - Plattformsoberoende laddning av Hamlib (`.dylib` på macOS, `.so` på BSD), portskanner för `/dev/cu.*` (macOS) och `/dev/cuaU*` (BSD) samt OS-anpassad gruppkontroll (`dialout` / `dialer` / macOS).
  - Portabel upplösning av programmets sökväg (ersätt Linux-specifik `/proc/self/exe`), `ncursesw`-headerdetektering, `SO_NOSIGPIPE` på macOS/BSD samt `pkg-config`- och arkitekturkontroll i `Makefile` och `configure`.
- **Automatisk CI (GitHub Actions)**: Bygg och kör hela testsviten (`make check` med `-Werror`) automatiskt med GCC, Clang och Alpine/musl vid varje push.
- **Minnes- och sanitizertestning**: Lägg till ett byggmål (t.ex. `make sanitize`) med AddressSanitizer och UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`) mot testsviten.
- **Uppdatera PDF-manualen (`manual/manual.tex`)**: Komplettera manualen med nyheterna i v1.2.1–v1.2.2 (delvis statisk länkning, `F8`-bekräftelse med QRZ-radering samt backup-rotation och checksumma för `station.conf`).
- **Miljövariabler (`NO_COLOR`)**: Respektera standarden `NO_COLOR` vid start genom att automatiskt välja monokromt tema om variabeln är satt.
