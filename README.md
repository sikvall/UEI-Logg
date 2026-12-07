# UEI-Logg

**UEI-Logg** (v1.2.1) är ett snabbt, modernt och textbaserat loggboksprogram (TUI) skrivet i C11 för radioamatörer. Programmet är anpassat för både svenska och internationella amatörradiokontakter och fungerar i alla Linux- och Unix-terminaler med stöd för UTF-8.

---

## Innehållsförteckning

- [Funktioner](#funktioner)
- [Statistikruta och Rymdvädersruta](#statistikruta-och-rymdvädersruta)
- [Radiostyrning (CAT) via Hamlib](#radiostyrning-cat-via-hamlib)
- [Systemkrav och förutsättningar](#systemkrav-och-förutsättningar)
- [Installation av nödvändiga utvecklingspaket](#installation-av-nödvändiga-utvecklingspaket)
- [Kompilering och bygge](#kompilering-och-bygge)
- [Start och användning](#start-och-användning)
- [Hjälpprogrammet dxcc](#hjälpprogrammet-dxcc)
- [Kortkommandon](#kortkommandon)
- [Filer och konfiguration](#filer-och-konfiguration)
- [Licens](#licens)

---

## Funktioner

- **4-raders QSO-inmatning**: Optimerat och kompakt inmatningsformulär (Signal, RST T, RST R, Namn, DXCC, Lokator, QRB, QTH, Frekvens, Band, Mode, QUJ, Datum, UTC, Notering). Tomma RST-fält sparas blanka när `Auto RST 59/59` är avstängt (default) eller när inget fyllts i. Flexibel tidsinmatning som accepterar både `HH:MM` (t.ex. `21:58`) och `HHMM` (`2158`). Tangenten `F2` startar UTC-klockan igen så att den rullar live även om inmatning påbörjats. `F7` i inmatningsläget beräknar om QRB och QUJ (bäring) från angiven lokator (föredras) eller QTH. Vid redigering av ett tidigare sparat QSO märks det automatiskt som nytt (`Ny = ✗`).
- **Titelrad med namn, version och stationsinfo**: Översta listen visar applikationens namn och versionsnummer från `src/version.h` (`UEI-Logg v1.2.1`), centrerad stationsinfo (`Anropssignal QTH Lokator` utan parenteser runt QTH) samt aktuell UTC-tid (`YYYY-MM-DD HH:MM UTC`). Fullständig bygginformation (byggdatum, kompilator och version) finns i inställningsrutan (`F12`).
- **Musstyrning (På/Av i `F12`, default På)**: Klicka direkt på fält i inmatningsrutan, F-knappar i bottenraden, `● CAT` i översta statusraden eller på en spot i DX-klustret (enkelklick väljer spot och QSY:ar radion). I logglistan markerar enkelklick en rad, dubbelklick öppnar raden för redigering och **högerklick** togglar mellan Ny (`✗`) och Hanterad (`✓`). Mushjul skrollar i logg, kluster, fildialog och hjälp. *(Håll ned `Shift` vid musmarkering för vanlig terminal-kopiering.)*
- **Radiostyrning (CAT) via Hamlib**: Stöder över 400 radiomodeller (Icom, Yaesu, Kenwood, Elecraft m.fl., med **Icom IC-7300** som förvald referensmodell) samt nätverksdaemons (`rigctld`, `flrig`). Läser frekvens, band och valfritt trafiksätt kontinuerligt i bakgrunden (strikt avrundat till `MMMM.KKK`), styr radion (QSY) vid `Enter` i DX-klustret samt vid manuell ändring i QSO-formuläret (aldrig vid redigering av ett befintligt QSO). Dedikerad helskärmsinställningssida (`F12` -> `F4`) med sökbar modellväljare, portskanner och flimmerfri **live-debugruta** (`>` skickat, `<` mottaget). Hamlib laddas dynamiskt via `dlopen` så att `ueilogg` alltid startar och fungerar även på datorer utan `libhamlib4`.
- **Inbyggt DX-Kluster (DXSpider / W3LPL)**: Vertikal ruta på vänster sida i systemet (12 teckens innerbredd) som togglas med **F1** eller **Ctrl+D**. Ansluter asynkront via telnet till DXSpider hos W3LPL (`dxc.w3lpl.net:7373`, fallback port `23`), loggar in med operatörens anropssignal och sätter automatiskt lokator (`set/qra`) och DXCC (`set/dxcc`) om ifyllda. Visar spottade anropssignaler sorterade i frekvensordning med lägsta frekvensen upptill och frekvensen i kHz formaterad under varje signal. Stationer som redan finns loggade tonas ned i grått, nya stationer (inkl. vid första inläsningen) framhävs tydligt ljusare i 3 minuter, och äldre signaler (>3 min) visas i normal färg. Tangenten **Ctrl+B** togglar mellan att visa alla band eller endast signaler på loggens inställda band. Med **Ctrl+S** spottas aktuell inmatad signal och frekvens direkt till klustret. Kopplingen stängs automatiskt när rutan döljs och återansluter automatiskt vid avbrott.
- **SQLite3 Databas i `~/.ueilogg/` med WAL-läge**: Persistent och kraschsäker databaslagring i `~/.ueilogg/qsolog.sq3` (default). På inställningssidan (`F12`) går det att byta eller skapa en ny databas med valfritt namn (eller välja befintlig `.sq3` med `F3`). Loggrutan visar alltid aktiv databas (`Tidigare QSO (<databas>)`). Automatisk engångsmigrering från `~/.ueilogg/qsolog.adi` och sanering av UTF-8 (Å, Ä, Ö).
- **Live-statistikruta**: Visar antal loggade QSO, unika anropssignaler (`Stationer`), unika `DXCC`, unika 4-teckens `Lokatorer`, körda `Bandland` samt QSO-takt per timme (`Rate`). Kan stängas av via inställningsmenyn (`F12`).
- **Rymdväder och solförhållanden**: Integrerad rymdvädersruta med realtidsdata från Avitec HF (`hf.avitec.se`: K/Kp, MUF, LUF, CME, Solfackla, Solvind, Norrsken samt DX/NVIS bästa band t.ex. `15m/80m`).
- **Automatiska och manuella uppslag**:
  - DXCC-land slås automatiskt upp i realtid direkt ur `~/.ueilogg/dxcc.txt` när anropssignalen skrivs in.
  - **Auto QRZ.COM**: Tre valbara lägen i inställningarna (`F12`) – `Av`, `Auto` och `Manuell`. Vid `Auto` görs uppslag automatiskt i bakgrunden vid inmatning och paus; vid `Manuell` sker uppslag endast när operatören trycker **F5** i inmatningsformuläret; vid `Av` är QRZ-uppslag helt avslaget.
  - Automatisk detektering av Silent Keys (visas med `-SK-` och `SILENT KEY`).
- **QRZ.COM Direktloggning & Synkronisering**:
  - **Direktloggning i realtid**: Direktlogga till ditt QRZ Logbook-konto via HTTPS API (`Av`, `Automatisk` vid sparning med Enter, eller `Manuell` via **Ctrl+L**).
  - **Tvåvägssynkronisering**: Synka upp ohanterade QSO:n eller hämta nya QSO:n från QRZ.COM (`F8`) via inställningsmenyn (`F12`). Avkodar automatiskt XML/HTML-entiteter och filtrerar bort dubbletter.
  - **Säker API-nyckel**: QRZ API-nyckeln och lösenordet maskeras som `**********` vid visning i inställningarna och visas i klartext först vid redigering.
- **Geografiska beräkningar**: Automatisk beräkning av avstånd (QRB i kilometer som ren siffra i loggraderna) och bäring (QUJ i grader, t.ex. `145°`) via Maidenhead-lokatorer eller OpenStreetMap.
- **ADIF 3.1.8- och CSV-stöd**: Fullt stöd för ADIF-import (`F5` i `F12`), ADIF-export (`F6` i `F12`) samt CSV-export för Excel, Google Kalkylark/Docs och LibreOffice (med UTF-8 BOM och kolumnordning enligt loggraderna). Export kan ske av hela loggen, markerade rader eller endast nya/ohanterade kontakter.
- **Högerställd frekvenskolumn med fixerad decimalpunkt**: Frekvenskolumnen i loggtabellen är högerställd och decimalpunkten `.` är låst till samma kolumnposition.
- **Responsiv och flexibel logglayout**: Vid smalare terminalfönster döljs kolumner automatiskt (först DXCC, därefter Lokator, därefter QRB och QUJ samtidigt). QTH kvarstår ända ned till 80 kolumner (minst 10 tecken, max 30 tecken). Vid fönsterbredd under 90 kolumner tas kolumnen med QSO-nummer (`#`) automatiskt bort för att ge plats åt signal och ort.
- **Interaktiv loggradshantering**: Flytta loggrader uppåt med **w** och nedåt med **s**, cykla bakgrundsfärgen med **c** (`Standard` $\rightarrow$ `Grön` $\rightarrow$ `Gul` $\rightarrow$ `Röd`), och återgå automatiskt till loggraderna när en redigering sparats med Enter.
- **Kompakt tabellvy med F6**: Snabbväxling av extra noteringsrader på/av i loggraderna så att varje QSO ryms på en rad.
- **16 Färgscheman och egen färgprofilseditor**: Standardtemat är **UEI-tema** (marinblå bas, solgula accenter, skogsgröna ramar och bärnstensfokus). Välj mellan 16 färdiga teman (inkl. Borland Turbo Pascal, Midnight Commander, Monokrom, **Ambra** i varm orange/bärnsten på svart botten, Grön CRT/Matrix, Arktisk Natt, Field Day, Mörkerläge, Solarized Dark, Dracula, Militärradio m.fl.) eller skapa en egen anpassad färgprofil via den inbyggda färgprofilseditorn (`F7` i inställningar) med realtidsförhandsgranskning. Spara och avsluta smidigt med `F12`.

---

## Statistikruta och Rymdvädersruta

UEI-Logg har två specialkomponenter i användargränssnittet som presenterar realtidsinformation och automatiskt anpassar sig efter terminalfönstrets höjd och användarens inställningar:

### 1. Live-statistikrutan (övre delen)

Statistikrutan är placerad högst upp i programmet, direkt ovanför QSO-inmatningsfältet, och ger operatören en samlad översikt över loggbokens innehåll och aktivitet i realtid.

- **Visningsvillkor**: Visas när terminalfönstret har minst 30 rader (`LINES >= 30`) och reglaget **Statistikruta** är aktiverat i inställningsdialogen (F12). Om terminalen är mindre än 30 rader eller om reglaget stängs av, döljs rutan automatiskt så att logghistoriken får maximalt utrymme (4 extra rader).
- **Innehåll och fält**:
  - **QSO**: Totalt antal loggade kontakter i den aktuella loggboken.
  - **Stationer**: Antal unika anropssignaler (stationer) som körts.
  - **DXCC**: Antal unika DXCC-entiteter och länder som bekräftats i loggen.
  - **Lokatorer**: Antal unika 4-teckens Maidenhead-rutor (t.ex. `JO65`, `JP80`).
  - **Bandland**: Antal unika kombinationer av DXCC-land och amatörband (t.ex. Sverige på 80 m räknas separat från Sverige på 20 m).
  - **Rate**: Genomsnittlig QSO-takt, beräknad som antalet loggade QSO under de senaste 60 minuterna (uppdateras dynamiskt varje minut i bakgrunden).

### 2. Rymdvädersrutan (nedre delen)

Rymdvädersrutan är placerad längst ner i terminalfönstret (ovanför funktionstangentraden) och presenterar aktuella jonosfäriska, sol- och geomagnetiska förhållanden för HF-amatörbanden. Tidpunkten för senaste datahämtning visas högerställt i rutans titelrad (t.ex. `(kl 16:45)`).

- **Visningsvillkor**: Visas när terminalfönstret har minst 25 rader (`LINES >= 25`). Vid lägre fönsterhöjder döljs den automatiskt så att formulär och logghistorik prioriteras.
- **Asynkron datahämtning**: Data hämtas i bakgrunden via en separat POSIX-tråd från `hf.avitec.se` och uppdateras automatiskt utan att störa eller fördröja pågående QSO-inmatning.
- **Presentation och nyckelvärden**:
  - **K/Kp**: Lokalt och planetärt geomagnetiskt index för de senaste 3 timmarna (skala 0–9):
    - *0–2 (Grönt)*: Lugna och stabila geomagnetiska förhållanden. Mycket goda HF-signaler och lågt atmosfäriskt brus.
    - *3–4 (Gult)*: Oroligt/aktiverat magnetfält. Risk för fading och dämpning, särskilt på polar- och nordliga signalvägar.
    - *5–9 (Rött)*: Geomagnetisk storm (G1–G5). Kraftig absorption, störd polarkalott och radioutslag (men ger möjlighet till polarskensreflektion/aurorastuds på 6 m och 2 m).
  - **DX/NVIS**: Rekommendationer för optimala amatörradioband just nu för interkontinentala DX-förbindelser respektive marknära regionala NVIS-kontakter (t.ex. `15m/80m`).
  - **Solflares (Röntgenstrålning)**: Senaste solutbrott i klasserna A, B, C, M och X. Kraftiga M- och X-flares kan orsaka omedelbar D-skiktsabsorption (Radio Blackout) på dagssidan.
  - **HF-konditioner per band**: Färgkodad sammanställning av aktuella signalförhållanden (*Bra* / *Måttlig* / *Dålig*) uppdelat på dag och natt för:
    - 80 m – 40 m
    - 30 m – 20 m
    - 17 m – 15 m
    - 12 m – 10 m

---

## Radiostyrning (CAT) via Hamlib

UEI-Logg har inbyggt CAT-stöd via **Hamlib** (`libhamlib4`, laddat mjukt vid körning via `dlopen` så att programmet alltid startar även om Hamlib saknas på maskinen):

- **Radio $\rightarrow$ Logg**: Bakgrundstråden läser frekvens, band och (valfritt) trafiksätt i realtid (valbara pollningsintervall ända ned till **`20 ms (Realtid)`** och **`50 ms (Jättesnabb)`**). Frekvensen avrundas och formateras alltid till **`MMMM.KKK`** (exakt 3 decimaler). Vid redigering av ett gammalt QSO skrivs fälten aldrig över, och så snart redigeringen avslutas återställs radions live-frekvens direkt.
- **DX-Kluster $\rightarrow$ Radio**: Enkelklick eller `Enter` på en spot i DX-klustret skickar asynkron frekvens-QSY med exakt Hz till radion (medan loggformuläret visar `MMMM.KKK`) utan att ändra trafiksätt. Så länge du inte börjat skriva i formuläret kan du klicka vidare på nästa spot direkt (bandbyte räknas inte som påbörjat QSO).
- **Formulär $\rightarrow$ Radio, ATU, Frekvensstegning & Spottning**: Manuell ändring av frekvens, band eller trafiksätt i QSO-formuläret (med `Enter`, `Tab`, pilar eller bandväljare) styr radion (aldrig vid redigering av befintligt QSO, och sprider aldrig `USB-D`/`DATA` vid vanligt band-/frekvensbyte). I inmatningsrutan stegar **`Ctrl+Höger`/`Ctrl+Vänster`** frekvensen **`+1 kHz`/`-1 kHz`** och **`Ctrl+Upp`/`Ctrl+Ned`** **`+5 kHz`/`-5 kHz`** (och skickar direkt QSY till radion när CAT är anslutet). Valfri **ATU vid bandbyte** (`RIG_OP_TUNE`, default Av, med `300 ms` stabiliseringstid och upp till 3 automatiska omförsök) kan aktiveras på Radio-sidan, och **`Ctrl+T`** i inmatningsrutan skickar ett manuellt ATU Tune-kommando när CAT är anslutet. Vid spottning med `Ctrl+S` skickas radions exakta 0,1 kHz-frekvens när CAT är anslutet.
- **Trafiksättsregler**: Explicita moder styr exakt (`LSB`, `USB`, `CW`, `AM`, `FM`, `RTTY`, `FT8`/`FT4` $\rightarrow$ `PKTUSB`). För `SSB` används `LSB` under 9 MHz och `USB` från 9 MHz – med undantag för **60 m (`5.25–5.45 MHz`)** som alltid har **`USB`** som standard. **`R-SSB`** vänder sidbandet (`USB` under 9 MHz utom 60 m $\rightarrow$ `LSB`, `LSB` från 9 MHz).
- **Statusindikator & robust USB-hotplug**: Översta statusraden visar **`● CAT`** (grön plupp = ansluten, grå plupp = ej ansluten; klick öppnar Radioinställningarna). Vid urdragen USB-kabel släpps porten direkt och återanslutning sker automatiskt varje sekund med `/dev/serial/by-id/`-fallback (hittar tillbaka även om Linux byter `/dev/ttyUSB0` $\rightarrow$ `/dev/ttyUSB1`).
- **Inställningssida & Live-debugruta (`F12` $\rightarrow$ `F4`)**: Ändringar appliceras och sparas omedelbart. Sökbar modellväljare (`F3`), enhetsskanner (`F3` på **`Enhet/Adress`** för `/dev/serial/by-id/*`, `/dev/ttyUSB*`, `/dev/ttyACM*`), hexadecimalt tolkad CI-V-adress (`94`, `94h`, `0x94`), baudrate, DTR/RTS (säkert förval `Av`) samt en flimmerfri live-debugruta i **hexdump-format** (`hex |ASCII|`, `>` skickat, `<` mottaget, breddanpassad efter terminalen) med `F5` (återanslut live), `F6` (pausa), `F7` (rensa) och `F9` (kontextuell hjälp direkt på fliken `[8] Radio`).

### Serieportsbehörighet i Linux (`dialout`)

För att `ueilogg` ska kunna öppna USB-/serieportar (t.ex. `/dev/serial/by-id/usb-Silicon_Labs_CP2102_...` för Icom IC-7300) utan `root`-rättigheter måste din användare tillhöra gruppen `dialout`:

```bash
sudo usermod -aG dialout USERNAME
newgrp dialout
```

*(Byt ut `USERNAME` mot ditt användarnamn. `newgrp dialout` aktiverar gruppen direkt i aktuell terminal; logga ut och in igen om du vill att ändringen ska gälla i alla terminaler och fönster.)*

### Tips för Icom IC-7300 (USB) och `rigctld`

- **Direkt USB (IC-7300)**: Öppna `F12` $\rightarrow$ `F4` (eller klicka på `● CAT`), välj modell **3073 (`Icom IC-7300`)**, välj `/dev/serial/by-id/...` via `F3` på **`Enhet/Adress`**, kontrollera baudrate (`Auto` / `19200` / `115200` beroende på radions *CI-V USB Baud Rate*), `CI-V = 94h` (eller `0x94`), `DTR = Av`, `RTS = Av` — ändringar appliceras direkt och trafiken rullar live i debugrutan.
- **Dela radion med WSJT-X / JS8Call (`rigctld`)**: Starta `rigctld -m 3073 -r /dev/ttyUSB0 -s 115200` och välj anslutningstyp `rigctld (TCP)` med port `127.0.0.1:4532` i `F12` $\rightarrow$ `F4`.

---

## Systemkrav och förutsättningar

För att kompilera och köra UEI-Logg krävs följande:

1. **Operativsystem**: Linux eller POSIX-kompatibelt operativsystem med UTF-8 locale.
2. **Kompilator**: GCC eller Clang med stöd för C11 (`-std=c11`).
3. **Byggverktyg**: GNU Make (`make`).
4. **Externa bibliotek**:
   - **ncursesw** (ncurses med bredteckenstöd / UTF-8): Terminalgränssnitt och fönsterhantering (`libncursesw5-dev` eller `libncurses-dev`).
   - **libcurl**: HTTP- och HTTPS-förfrågningar för rymdväder, QRZ.COM och DXCC-uppdateringar (`libcurl4-openssl-dev`).
   - **sqlite3**: Databasmotorn för lokal lagring i `~/.ueilogg/qsolog.sq3` (`libsqlite3-dev`).
   - **Hamlib (valfritt, rekommenderas)**: Radiostyrning (CAT) via `libhamlib-dev` / `libhamlib4` (laddas dynamiskt vid körning via `dlopen`).
   - **libm**: Standard C matematikbibliotek för QRB- och storcirkelberäkningar.
   - **pthread**: POSIX-trådar för bakgrundshämtning utan att frysa terminalgränssnittet.
   - **pdfLaTeX (valfritt)**: TeX Live för att kompilera användarmanualen till PDF (`make manual`).

---

## Installation av nödvändiga utvecklingspaket

### Automatisk installation via hjälpskript (rekommenderas)

Projektet inkluderar ett installationsskript som automatiskt känner av din Linux-distribution och installerar samtliga nödvändiga utvecklingspaket:

```bash
# Kör installationsskriptet
./install_dependencies.sh

# För att installera allt automatiskt inkl. LaTeX för PDF-manualen:
./install_dependencies.sh --latex -y
```

### Manuell installation per distribution

Installera kompilator och utvecklingsbibliotek via din distributions pakethanterare:

### Ubuntu / Debian / Linux Mint / Raspberry Pi OS

Kör följande exakta kommandon för att installera allt som krävs:

```bash
# 1. Uppdatera paketlistorna
sudo apt update

# 2. Installera nödvändiga utvecklingspaket för att bygga ueilogg, dxcc och testing
sudo apt install -y build-essential libncursesw5-dev libcurl4-openssl-dev libsqlite3-dev libhamlib-dev

# 3. (Valfritt) Installera LaTeX-paket för att kunna bygga användarmanualen (manual/manual.pdf)
sudo apt install -y texlive-latex-base texlive-latex-extra texlive-lang-european
```

### Fedora / RHEL / CentOS / AlmaLinux / Rocky Linux

```bash
sudo dnf install -y gcc make ncurses-devel libcurl-devel sqlite-devel hamlib-devel
```

### Arch Linux / Manjaro

```bash
sudo pacman -Syu --needed base-devel ncurses curl sqlite hamlib
```

### openSUSE

```bash
sudo zypper refresh
sudo zypper install -y gcc make ncurses-devel libcurl-devel sqlite3-devel hamlib-devel
```

---

## Kompilering och bygge

Projektet stöder GNU-konfigurering (`./configure`) och byggs med GNU Make.

### Konfigurera (valfritt) och bygg alla mål

```bash
# Konfigurera installationssökvägar och kompilator (t.ex. --prefix=/usr)
./configure

# Bygg huvudprogram, dxcc, testbinär och (om pdflatex finns) manual
make
# eller
make all
```

Detta skapar följande byggda filer i projektkatalogen:
- **`bin/ueilogg`**: Det huvudsakliga TUI-loggboksprogrammet.
- **`bin/dxcc`**: Hjälpverktyg för uppdatering och analys av DXCC-databasen (`~/.ueilogg/dxcc.txt`).
- **`bin/testing`**: Fristående automatiserad testsvit för enhets- och regressionstester (140 tester).
- **`manual/manual.pdf`**: Komplett användarmanual i PDF-format.

### Bygg enskilda mål

```bash
# Bygg endast UEI-Logg (bin/ueilogg)
make ueilogg

# Bygg endast DXCC-verktyget (bin/dxcc)
make dxcc

# Bygg och kör testsviten (make test eller GNU-standard make check)
make check

# Bygg användarmanualen
make manual

# Installera / avinstallera lokalt (standard: /usr/local eller valt --prefix)
sudo make install
sudo make uninstall

# Skapa inbyggt paket för din aktuella distribution automatiskt (dist/)
make package

# Skapa Debian/Ubuntu-paket (.deb) i dist/
make deb
sudo apt install ./dist/ueilogg_<version>_<arkitektur>.deb

# Skapa RPM-paket (.rpm) för RHEL / Fedora / Rocky / Alma / openSUSE i dist/
make rpm
sudo dnf install ./dist/ueilogg-<version>-1.*.rpm

# Skapa Arch Linux / Manjaro-paket (.pkg.tar.zst) i dist/
make archpkg
sudo pacman -U ./dist/ueilogg-<version>-1-*.pkg.tar.*

# Skapa Alpine Linux-paket (.apk) eller portabel binär-/källkodstarboll i dist/
make apk
make tarball
make dist
```

### Rensa byggfiler

För att ta bort kompilerade objektfiler (`*.o`), `bin/`, `build/`, `dist/` och temporära LaTeX-filer:

```bash
make clean

# Ta även bort genererade konfigurationsfiler (config.mk, config.log, config.status)
make distclean
```

---

## Start och användning

### Starta loggboken

Starta programmet i din terminal (konfiguration och databaser skapas automatiskt i `~/.ueilogg/`):

```bash
./bin/ueilogg
```

Efter installation med `make install` (eller via paket) finns även vanliga Linux-manualsidor tillgängliga:

```bash
man ueilogg
man dxcc
```

### Kommandoradsflaggor

UEI-Logg stöder valfri databasfil via kommandoraden:

```bash
# Använd en specifik databas i ~/.ueilogg/ (skapas automatiskt om den saknas)
./bin/ueilogg -l contest2026.sq3
./bin/ueilogg --logfile=/path/to/my_log.sq3

# Visa hjälpinformation
./bin/ueilogg --help

# Visa programversion
./bin/ueilogg --version
```

---

## Hjälpprogrammet dxcc

Projektet inkluderar det fristående verktyget `dxcc` för hantering av `~/.ueilogg/dxcc.txt` (kopieras vid behov från [dxcc.txt](file:///home/anders/Documents/UEI-Logg/dxcc.txt)):

```bash
# Visa hjälp och tillgängliga kommandon
./bin/dxcc help

# Visa version
./bin/dxcc version

# Uppdatera ~/.ueilogg/dxcc.txt från Jim Reisert AD1C:s Country Files online
./bin/dxcc update

# Presentera detaljerad statistik och formaterade tabeller över databasen
./bin/dxcc stat

# Slå upp DXCC-entitet för en anropssignal direkt i terminalen
./bin/dxcc lookup SM5UEI
./bin/dxcc lookup OH0
```

---

## Kortkommandon

När `ueilogg` körs är följande tangenter tillgängliga:

| Tangent | Beskrivning |
|---|---|
| **F1** / **Ctrl+D** | Toggla visning av DX-Kluster (vertikal sidoruta till vänster; ansluter/kopplar ned) |
| **Esc** | Rensa formulär och återstarta UTC-klocka, återställ sökning eller lämna loggläge |
| **F2** | I inmatningsläge: Starta UTC-klockan igen så att den kör live även om inmatning påbörjats |
| **Enter** | I inmatningsläge: Spara och logga aktuellt QSO till aktiv SQLite-databas (samt QRZ.COM vid Automatisk).<br>I loggläge: Ladda markerat QSO till formuläret för redigering (sparas med Enter i formuläret, återgår därefter till loggraderna) |
| **Ctrl+L** | Direktlogga mot QRZ.COM (i inmatningsformuläret eller vald/markerade loggrader) |
| **w** / **s** | I loggläge: Ändra ordning på loggraderna (flytta vald rad uppåt med **w** eller nedåt med **s**) |
| **c** | I loggläge: Cykla bakgrundsfärg på aktuell loggrad (Standard -> Grön -> Gul -> Röd -> Standard) |
| **F3** / **Ctrl+F** | Sök och filtrera i logghistoriken på signal eller fritext (`F3` i inställningar väljer databas i `~/.ueilogg/`) |
| **F4** / **Ctrl+O** | Växla fokus mellan inmatningsformulär och loggrader |
| **F5** | I inmatningsläge: Manuellt uppslag mot QRZ.COM (vid Auto eller Manuell)<br>I loggläge: Växla status mellan Hanterad (✓) och Ny (✗) |
| **F6** | Växla visning av noteringar i loggraderna (på/av för kompakt tabell) |
| **F7** | I inmatningsläge: Ny beräkning av QRB och bäring (QUJ) för angiven lokator (föredras) eller QTH<br>I loggläge: Markera samtliga loggrader som Hanterade (✓) |
| **F8** | I loggläge: Radera vald eller markerade rader ur loggen (med bekräftelse)<br>I inställningar: Synka nya QSO från QRZ.COM |
| **F9** | Öppna den interaktiva hjälpdialogen (tillgänglig i huvudfönstret, Inställningar `F12` och Radio/CAT-inställningar `F4`) |
| **Ctrl+K** | Hoppa till DX-Klusterrutan för att bläddra bland spots, eller tillbaka dit du kom ifrån |
| **Enter (i kluster)** | Välj markerad spot: anropssignal och frekvens överförs till formuläret och markören ställs i RST T |
| **Ctrl+B** | Toggla DX-Kluster filter: endast aktuellt band eller alla band |
| **Ctrl+S** | "Spotta" aktuell anropssignal och frekvens till DX-Klustret |
| **Ctrl+T** | I inmatningsläge: Skicka ATU Tune-kommando (`RIG_OP_TUNE`) till radion om CAT är aktiverat och anslutet |
| **Ctrl+Vänster / Ctrl+Höger** | I inmatningsläge: Stega frekvens `-1 kHz` / `+1 kHz` (och uppdatera radion om CAT/CI-V är anslutet) |
| **Ctrl+Upp / Ctrl+Ned** | I inmatningsläge: Stega frekvens `+5 kHz` / `-5 kHz` (och uppdatera radion om CAT/CI-V är anslutet) |
| **F12** | Öppna och spara inställningar (Min Station, Databas i `~/.ueilogg/`, QRZ, direktlogg, synkronisering [F8], **Radiostyrning / CAT [F4]**, färgteman, egen färgprofilseditor [F7], ADIF/CSV-export, ADIF-import, reglage m.m.) |
| **F10** / **Ctrl+Q** | Avsluta programmet |
| **Tab** / **Skift+Tab** | Stega framåt / bakåt mellan inmatningsfälten |
| **Pilar Upp/Ned/Vänster/Höger** | Navigera i formulär, fält och menyer |
| **Insert (INS)** | Markera / avmarkera enskild rad i loggen för gruppåtgärder |
| **Delete (DEL)** | Tömmer hela det aktiva inmatningsfältet |
| **Page Up** / **Page Down** | Bläddra en sida i taget i logghistoriken |
| **Home** / **End** | Gå till början (Signal) eller slutet (Notering) i formuläret |
| **Ctrl+Home** / **Ctrl+End** | Gå till första eller sista posten i hela loggen |

---

## Filer och konfiguration

Alla användarspecifika konfigurations-, databas- och DXCC-filer sparas i användarens katalog `~/.ueilogg/` (oavsett vilken katalog programmet startas ifrån):

- **`~/.ueilogg/station.conf`**: Konfigurationsfil för stationen (anropssignal, operatörsnamn, QTH, lokator, tidszon, QRZ-inloggning, färgtema, vald databas, reglage för noteringar, statistikruta m.m.).
- **`~/.ueilogg/qsolog.sq3`**: Primär standarddatabas i SQLite3 (med Write-Ahead Logging). Via inställningsmenyn (`F12`) går det att byta databas eller skapa en ny databas med valfritt namn i `~/.ueilogg/`.
- **`~/.ueilogg/qsolog.adi`**: Standardfil i ADIF-format för automatisk engångsmigrering om standarddatabasen saknas.
- **`~/.ueilogg/dxcc.txt`**: DXCC-prefix- och undantagsdatabas (kopieras automatiskt från levererad `dxcc.txt` vid första start och uppdateras via `dxcc update`).
- **`~/.ueilogg/dxcc.txt.bak`**: Automatisk säkerhetskopia som skapas vid körning av `./dxcc update`.

---

## Licens

UEI-Logg är utvecklat för radioamatörer och distribueras fritt under MIT-licensen ([LICENSE](LICENSE)). Se [CHANGELOG.md](CHANGELOG.md) för versionshistorik.
