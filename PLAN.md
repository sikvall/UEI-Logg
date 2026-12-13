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

# 3. Planer för nya funktioner

## 3.1 Enkla förbättringar

## 3.2 Uppladdning till andra loggböcker
- [ ] Direktuppladdning eller smidig export mot t.ex. 
    - [ ] Club Log, 
    - [ ] eQSL och 
    - [ ] LoTW (via `tqsl`) 

## 3.3 Teman – bryt ut till fristående TUI-modul och portabelt temaspråk

**SYNOPS:** Målet är att helt bryta ut temahanteringen (färgmodell, temaspråk, inläsning/sparning, ncurses-färgpar, temaväljare och temaeditor) ur UEI-Logg till en **fristående, återanvändbar modul** utan beroenden till UEI-Logg (`qsolog.h`, `StationSettings`, `QSO`, `help.h` m.fl.). Samtidigt definieras ett **öppet, självdokumenterande temaspråk** (`.theme`-filer + specifikationen `themelang.md`) som både människor och AI-agenter enkelt kan förstå, validera och återanvända i andra TUI-program (i C eller andra språk). Alla temakonfigurationer sparas som separata `.theme`-filer i en dedikerad temakatalog.

---

### 3.3.1 Nulägesanalys – kopplingar i dagens kodbas

Vid genomgång av koden identifieras följande kopplingar som behöver lösas upp:

1. **Hårdkodade teman och datatyper i kärnan:**
   - `src/qsolog.h:120-160`: `THEME_NAMES[]`, `THEME_COUNT` (16), `THEME_DEFAULT` (0), `THEME_CUSTOM` (15) och `CustomTheme` (19 heltal som indexerar en låst 22-färgspalett) ligger i applikationens globala header och är inbäddade direkt i `StationSettings` (`theme` + `custom_theme`).
   - `src/tui.c:25-45, 341-1026`: `apply_color_theme()` innehåller en ~680 rader lång `switch (theme_idx)` med 15 hårdkodade teman och direktanrop till `init_pair()`, plus globala tillståndsvariabler (`g_custom_theme`, `s_active_theme`).
   - `src/tui.c:2063, 2078`: Dold specialkoppling i DX-klustret: `(s_active_theme == 0) ? CP_TITLE : CP_SW_WARN` kontrollerar direkt om UEI-temat är aktivt.
2. **Blandning av generella och applikationsspecifika färgpar (`src/tui.h:21-68`):**
   - Totalt 46 `CP_*`-par blandas i samma enum: generella TUI-roller (`CP_MAIN_BG`, `CP_TOPBAR`, `CP_BORDER`, `CP_BORDER_ACTIVE`, `CP_TITLE`, `CP_LABEL`, `CP_FIELD_ACTIVE`, `CP_LOG_SELECTED`, `CP_STATUS_OK`, `CP_STATUS_WARN` m.fl.) samt UEI-Logg-specifika par (`CP_SW_*`, `CP_FLAG_*`, `CP_TOPBAR_CAT_*`, `CP_FROZEN_BADGE`, `CP_LIVE_BADGE`).
3. **Temaeditorn är hårt knuten till UEI-Logg (`src/theme_editor.h`, `src/theme_editor.c`):**
   - Tar `StationSettings *edit` som parameter, inkluderar `qsolog.h`, `help.h`, `tui.h`, `util.h`.
   - Anropar `draw_top_bar(edit)`, `run_help_modal_topic(edit, 5)`, `tui_request_quit()`, `draw_box_with_title()` och ritar hårdkodad radioamatör-förhandsgranskning (`"SM5UEI"`, `"QSO-inmatning"`, `"Loggtabell"`).
   - Begränsad till en statisk 22-färgspalett och kan bara redigera *en enda* `CUSTOM_THEME`-rad i `station.conf`.
   - *(Mindre befintlig bugg att rätta vid utbrytning: `src/theme_editor.c:778` anropar `apply_custom_theme_pairs(&temp)` i stället för `apply_preview_pairs(&temp)` vid snabbval `1`–`8` i mallpopupen.)*
4. **Inställningar och persistens (`src/settings.c`):**
   - `station.conf` lagrar `THEME=<0..15>` och `CUSTOM_THEME=<19 kommateckenseparerade palettindex>` (`src/settings.c:114-157, 615-635`).
   - `run_theme_dropdown()` (`src/settings.c:2263-2434`) itererar över det statiska antalet `THEME_COUNT` och `THEME_NAMES[]`.

---

### 3.3.2 Design av temaspråket (`.theme`) och specifikationen `themelang.md`

**Huvudfokus: portabilitet.** Temaspråket ska vara **ren 7-bitars ASCII** (inga teckenkodnings- eller locale-problem mellan olika OS, terminaler, editorer eller kompilatorer), ha begripliga värden på engelska och innehålla tydliga `#`-kommentarer i själva filen som förklarar hur varje nyckel används. Det gör filerna direkt läsbara för människor och entydiga för både parsers och AI-agenter i godtyckliga TUI-projekt (oavsett språk eller ramverk).

- **Teckenkodning och syntax (ren ASCII, `KEY=VALUE` med självdokumenterande begränsningar):**
  - Alla `.theme`-filer skrivs i **ren 7-bitars ASCII** (LF radslut).
  - Rader där tecknet # används så ignoreras allt efter tecknet på samma rad.
  - Varje `.theme`-fil innehåller en kort kommentarsheader som beskriver formatet samt sektions- och nyckelkommentarer som visar exakt hur respektive färg används i gränssnittet.
  - Format: `KEYWORD=VALUE` eller självdokumenterande `KEYWORD[constraint]=VALUE`.
  - Exempel på inbäddade begränsningar i nyckeln (skrivs ut av exportören/mallar, valfria vid inläsning så enkel `KEY=VALUE` alltid accepteras):
    - Sträng med maxlängd: `NAME[max:48]=UEI Theme`
    - Enum-val: `VARIANT[dark|light|mono]=dark`
    - Heltalsintervall: `FORMAT_VERSION[1..1]=1`
    - Färgvärde: `BACKGROUND[color]=17/blue` (med kommentar t.ex. `# Deep navy background (256-color 17, 8-color fallback: blue)`)
- **Begriplig och portabel färgsyntax (`[color]`):**
  - Värdena ska vara direkt begripliga utan att man behöver slå upp kryptiska koder, samtidigt som de fungerar i 8-färgers, 256-färgers och truecolor-terminaler:
    1. **Standardnamn (ANSI / beskrivande namn):** `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, `default` samt ett litet portabelt set namngivna nyanser (t.ex. `dark_gray`, `light_gray`, `navy`, `orange`, `amber`, `forest_green`, `crimson`, `frost_blue`) definierade i `themelang.md`.
    2. **256-färg + explicit 8-färgsfallback:** `<0..255>/<ansi8>`, t.ex. `17/blue`, `208/yellow`, `236/black`, `255/white` – så 8-färgsterminaler alltid får en medveten fallback.
    3. **Hex-RGB (`#RRGGBB`):** t.ex. `#282a36` (kvantiseras deterministiskt till närmaste xterm-256 + ANSI-8 i ncurses, och kan användas direkt i truecolor-TUI:er).
  - Varje genererad/exporterad `.theme`-fil kan även ha en kort kommentar vid varje färgnyckel som förklarar rollen (t.ex. `# Active input field background`).
- **Applikationsneutrala semantiska färgnycklar (kärnuppsättning):**
  - **Metadata:** `FORMAT_VERSION`, `ID` (filstams-ID, t.ex. `uei`), `NAME`, `DESCRIPTION`, `AUTHOR`, `VARIANT` (`dark` | `light` | `mono`).
  - **Ytor & text:** `BACKGROUND`, `BACKGROUND_ALT` (subtil avvikande bakgrund, t.ex. nya/markanta rader), `TEXT`, `TEXT_MUTED`.
  - **Ramar & rubriker:** `BORDER`, `BORDER_ACTIVE`, `HEADER`, `TABLE_HEADER`, `LABEL`.
  - **Topplist & funktionstangenter:** `TOPBAR_BG`, `TOPBAR_FG`, `TOPBAR_ACCENT`, `FKEY_NUM_BG`, `FKEY_NUM_FG`, `FKEY_LABEL_BG`, `FKEY_LABEL_FG`.
  - **Inmatning, fokus & markering:** `INPUT_BG`, `INPUT_FG`, `INPUT_ACTIVE_BG`, `INPUT_ACTIVE_FG`, `SELECTED_BG`, `SELECTED_FG`, `MARKED_BG`, `MARKED_FG`.
  - **Semantisk status & märken (badges):** `STATUS_OK`, `STATUS_WARN`, `STATUS_ERROR`, `STATUS_SEVERE`, `STATUS_BAR_BG`, `STATUS_BAR_FG`, `BADGE_INFO_BG`, `BADGE_INFO_FG`, `BADGE_OK_BG`, `BADGE_OK_FG`, `BADGE_WARN_BG`, `BADGE_WARN_FG`.
  - **Generella radmarkeringar:** `ROW_GREEN_BG`, `ROW_GREEN_FG`, `ROW_YELLOW_BG`, `ROW_YELLOW_FG`, `ROW_RED_BG`, `ROW_RED_FG` (`FG` kan utelämnas eller sättas till `auto` för automatisk kontrastfärg).
  - **Applikationsspecifika tillägg (valfria):** `EXT.<app>.<nyckel>=<värde>` (t.ex. `EXT.ueilogg.CLUSTER_NEW[color]=255/white`, `EXT.ueilogg.CAT_ON[color]=46/green`). Andra applikationer ignorerar okända `EXT.*`-nycklar utan fel, vilket bevarar full korskompatibilitet.
- **Härledningsregler (fallbacks):**
  - Endast en liten kärna (t.ex. `NAME`, `BACKGROUND`, `TEXT`) krävs för ett giltigt tema; alla utelämnade nycklar härleds deterministiskt från kärnfärgerna (t.ex. `BACKGROUND_ALT` som ljusare/mörkare nyans av `BACKGROUND`, `INPUT_BG = BACKGROUND`, `TABLE_HEADER = HEADER`). Detta dokumenteras exakt i `themelang.md`.
- **Dokumentation (`themelang.md`):**
  - Egen fristående specifikationsfil i projektroten (och installerad i `$(DOCDIR)/themelang.md`) med: formell grammatik, komplett nyckeltabell med beskrivning och standardhärledning, färgkonverteringsregler, minimalt exempel, fullständigt referensexempel samt en särskild sektion *"Guide för AI-agenter och portning till andra TUI-program"*.

---

### 3.3.3 Arkitektur för den fristående modulen (`modules/tui_theme/`)

För att modulen enkelt ska kunna kopieras, länkas som statiskt bibliotek eller läggas in som git-submodul i andra TUI-projekt byggs den helt utan beroenden till UEI-Logg (`src/`). Enda externa beroendet för UI-delen är `ncursesw`; kärnparsern är 100 % standard C11 (POSIX för katalogskanning).

```text
modules/tui_theme/
├── tui_theme.h            # Publikt kärn-API: TuiColor, TuiTheme, parser, writer, katalogregister (ingen ncurses!)
├── tui_theme.c            # Implementation av .theme-parser, validerare, serialiserare, katalogskanning & seeding
├── tui_theme_ncurses.h    # Publikt ncurses-API: generiska TUI_CP_* färgpar, apply & färgupplösning
├── tui_theme_ncurses.c    # Mappar TuiTheme -> ncurses init_pair() med 256/8-färgsfallback & kontrastberäkning
├── tui_theme_ui.h         # Publikt UI-API: temaväljare (dropdown/lista) och interaktiv temaeditor
├── tui_theme_ui.c         # Självständig ncurses-väljare & editor (med egna UTF-8/box-hjälpare + callbacks)
└── tests/                 # Fristående enhetstester för parser, validering, fallback och round-trip sparning
```

**Viktiga designprinciper för återanvändbarhet:**
1. **Tre separata lager:** En annan applikation som inte använder ncurses kan använda enbart `tui_theme.h/.c`. En ncurses-applikation lägger till `tui_theme_ncurses.h/.c` och valfritt `tui_theme_ui.h/.c`.
2. **Callbacks i stället för hård koppling i UI-lagret:**
   - `TuiThemeUiCallbacks` med valfria funktionspekare: `draw_background(void *ctx)`, `draw_topbar(void *ctx)`, `draw_preview(int y, int x, int w, int h, const TuiTheme *preview, int preview_pair_base, void *ctx)`, `on_help(void *ctx)`, `on_quit(void *ctx)`.
   - Om callbacks är `NULL` använder modulen inbyggda generiska standardritare (generisk förhandsgranskning med formulär, tabell och statusrad).
3. **Konfigurerbar färgpar-bas (`pair_base` / `preview_pair_base`):**
   - Modulen krockar aldrig med värdprogrammets egna ncurses-färgpar.
4. **Tunn adapter i UEI-Logg (`src/ueilogg_theme.h` / `src/ueilogg_theme.c`):**
   - Mappar `TuiTheme` till UEI-Loggs befintliga `CP_*`-enum (och härleder applikationsspecifika par som `CP_SW_*`, `CP_FLAG_*`, `CP_TOPBAR_CAT_*` samt en ny `CP_CLUSTER_NEW` som ersätter hårdkodade `s_active_theme == 0`).
   - Därmed behöver övriga vyer i UEI-Logg (`tui.c`, `stats_view.c`, `rig_settings.c`, `file_dialog.c`, `help.c`) i princip **inte** ändras i sina `COLOR_PAIR(CP_*)`-anrop!

---

### 3.3.4 Katalogstruktur, lagring och upptäckt av temafiler

- **Separata temafiler i temakataloger (med tydlig prioritetsordning):**
  1. **Applikationens användarkatalog (högst prioritet, skrivbar):** `~/.ueilogg/themes/*.theme`
  2. **Delad användarkatalog för alla TUI-program (valfri, läsbar):** `~/.config/tui-themes/*.theme` (eller `$XDG_CONFIG_HOME/tui-themes/`) – gör att ett tema sparat i ett TUI-program automatiskt dyker upp i övriga TUI-program!
  3. **Systemkatalog (läsbar fallback):** `$(DATADIR)/themes/*.theme` (t.ex. `/usr/share/ueilogg/themes/` eller `/usr/local/share/ueilogg/themes/`).
  - Om samma `ID` (filnamnsstam) finns på flera nivåer vinner användarens egen version.
- **Standardteman som exporteras till `themes/` i repot:**
  - Samtliga 15 nuvarande teman extraheras ur `src/tui.c` till egna väldokumenterade `.theme`-filer i `themes/`:
    `uei.theme`, `turbo-pascal.theme`, `mc-darkfar.theme`, `mc-gotar.theme`, `mc-sand.theme`, `mc-matrix.theme`, `light.theme`, `monochrome.theme`, `amber-crt.theme`, `arctic-night.theme`, `field-day.theme`, `crimson-night.theme`, `solarized-dark.theme`, `dracula.theme`, `military-radio.theme` samt `TEMPLATE.theme`.
- **Säker seeding och fallback:**
  - Vid behov kopieras saknade standardfiler till `~/.ueilogg/themes/` (samma mönster som `ensure_contests_seeded()` i `src/util.c`), utan att någonsin skriva över användarens egna redigerade temafiler.
  - VIKTIGT: Ett minimalt inkompilerat nödfallstema (UEI-standard) behålls i C-koden enbart om samtliga temakataloger saknas eller är oläsbara.
- **Lättviktsuppstart & lat inläsning:**
  - Vid programstart laddas enbart den aktiva temafilen (`THEME_ID` i `station.conf`, t.ex. `THEME_ID=uei`).
  - Fullständig skanning av temakatalogerna sker först när användaren öppnar temaväljaren eller temaeditorn i `F12`, vilket håller uppstarten snabb och gör att nya `.theme`-filer plockas upp direkt utan omstart.
- **Redigering och sparning som ny temafil:**
  - I temaeditorn kan användaren redigera valfritt tema (eller skapa en kopia från mall) och spara som en separat `.theme`-fil i `~/.ueilogg/themes/` (t.ex. `mitt-tema.theme` med eget `NAME=...`), i stället för att vara låst till en enda `CUSTOM_THEME`-rad i `station.conf`.
- **Bakåtkompatibilitet med befintlig `station.conf`:**
  - Ny nyckel: `THEME_ID=<id>` (t.ex. `THEME_ID=uei`).
  - Äldre `THEME=0..14` mappas automatiskt till motsvarande `THEME_ID` vid inläsning.
  - Äldre `THEME=15` + `CUSTOM_THEME=<19 heltal>` migreras automatiskt en gång till `~/.ueilogg/themes/custom.theme` och aktiveras som `THEME_ID=custom`.

---

### 3.3.5 Stegvis genomförandeplan

- [ ] **Steg 1 – Specifikation (`themelang.md`):** Skriv den fullständiga specifikationen för `.theme`-språket (grammatik, `KEY[constraint]=VALUE`, färgsyntax, semantiska nycklar, fallback-regler, `EXT.*`-tillägg och guide för människor + AI-agenter).
- [ ] **Steg 2 – Kärnmodul (`modules/tui_theme/tui_theme.{h,c}`):** Implementera datastrukturer (`TuiColor`, `TuiTheme`, `TuiThemeList`), parser med radnumrerad felrapportering, serialiserare (skriver självdokumenterande `.theme`-filer), färgkvantisering (`#RRGGBB` → 256/8) och katalogskanning/seeding. Skriv enhetstester.
- [ ] **Steg 3 – ncurses-backend (`modules/tui_theme/tui_theme_ncurses.{h,c}`):** Implementera generisk `TUI_CP_*`-initiering, kontrastberäkning och färgupplösningshjälpare utan beroende till `qsolog.h`.
- [ ] **Steg 4 – Återanvändbart UI (`modules/tui_theme/tui_theme_ui.{h,c}`):** Flytta ut och generalisera temaväljaren och temaeditorn med callbacks, egen UTF-8/box-ritning, stöd för full 256-färgspalett + snabbpalett samt "Spara / Spara som ny `.theme`-fil". Rätta samtidigt preset-snabbvalsbuggen (`apply_preview_pairs`).
- [ ] **Steg 5 – Exportera standardteman (`themes/*.theme`):** Konvertera alla 15 nuvarande teman från `src/tui.c` + skapa `themes/TEMPLATE.theme`. Verifiera visuellt att varje exporterat tema matchar det ursprungliga utseendet.
- [ ] **Steg 6 – Integrera i UEI-Logg (`src/ueilogg_theme.{h,c}`):**
  - Skapa tunn adapter som mappar `TuiTheme` → UEI-Loggs `CP_*` (inkl. `CP_CLUSTER_NEW` som tar bort `s_active_theme == 0`-specialfallet i `src/tui.c`).
  - Rensa bort den 680-raders hårdkodade `switch`-satsen ur `src/tui.c`, ta bort `CustomTheme`/`THEME_NAMES`/`THEME_COUNT` ur `src/qsolog.h` och ersätt `src/theme_editor.{h,c}` med modulens UI.
  - Uppdatera `src/settings.c` för `THEME_ID` + automatisk migrering av äldre `THEME`/`CUSTOM_THEME`.
  - Uppdatera `src/util.c`/`src/main.c` för `themes/`-katalog och seeding.
- [ ] **Steg 7 – Bygge, paketering, tester och dokumentation:**
  - Uppdatera `Makefile` (kompilera `modules/tui_theme/*.c`, bygg ev. fristående testmål, installera `themes/*.theme` i `$(DATADIR)/themes/` och `themelang.md` i `$(DOCDIR)/`, inkludera i `dist`, `deb`, `rpm`, `arch`, `alpine`, `release`).
  - Uppdatera `tests/test_main.c` med tester för `.theme`-parser, round-trip sparning, katalogprioritet och migrering av gammal `station.conf`.
  - Uppdatera onlinehjälpen (`src/help.c`), manualen (`manual/manual.tex`) och `man/ueilogg.1`.
  - Bygg, kör `make test` och provkör i både 256-färgers och 8-färgers terminal (`TERM=xterm`).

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

Låst datum/tid mellan QSO:n för snabb inknappning från papperslogg.

**Hur man enklast redigerar och dokumenterar regelfilerna**:
1. **Redigering direkt i UEI-Logg eller valfri editor**:
   - Redigera direkt med t.ex. `nano ~/.ueilogg/contests/nac.contest`.
   - I tävlingsmenyn (`F12` → Tävling) finns **`[E] Redigera regelfil`** (pausar TUI:t, öppnar filen i `$EDITOR` / `nano` / `vi` och laddar automatiskt om reglerna när editorn stängs) samt **`[N] Ny regelfil`** (kopierar `TEMPLATE.contest` till ett nytt namn och öppnar den direkt).
   - Vid inläsning valideras filen med tydlig varning (filnamn + radnummer) om något värde är felstavat, utan att programmet kraschar.
2. **Dokumentation i tre lager**:
   - **`TEMPLATE.contest`** i `~/.ueilogg/contests/` fungerar som både mall och alltid tillgänglig fusklapp med alla nycklar och nyckelord.
   - **Inbyggd hjälp (`F9`)**: Egen flik `[9] Contest` som listar alla nyckelord, kortkommandon och sökvägen till regelfilerna.
   - **Manualen (`manual/manual.tex`) & `man ueilogg`**: Kort referensavsnitt för `.contest`-formatet.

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

## 3.6 Kontextkänslig hjälp (F9)

SYNOPS: När användaren trycker `F9` ska hjälpdialogen automatiskt öppnas direkt på det avsnitt (flik + ev. förscrollad sektion) som motsvarar den vy eller panel där fokus befinner sig. Användaren ska fortfarande kunna bläddra fritt mellan alla övriga flikar med `1–9`, `Tab` och piltangenter.

### 3.6.1 Inventering av kontexter och motsvarande hjälpflikar
Definiera en tydlig `HelpContext`-enum i `src/help.h` som mappar varje del av gränssnittet till rätt hjälpflik (och valfri sektion/ankare):
- [ ] **Inmatningsrutan (DX-läge)** (`HELP_CTX_INPUT_DX`): Flik *Inmatning & QSO* – fältnavigering, RST, lokator/QRB/QUJ, bandval, `F5` QRZ-uppslag, `Enter` spara.
- [ ] **Inmatningsrutan (Contest-läge)** (`HELP_CTX_INPUT_CONTEST`): Dedikerad flik *Contest Mode* – `Ctrl+W`, `Ctrl+R` (RUN/S&P), S&P VFO-wipe, utbytesmallar, DUPE/Check Partial, löpnummer och live-poäng.
- [ ] **Loggraderna (`FOCUS_LOG`)** (`HELP_CTX_LOG`): Flik *Loggrader & sökning* – `w/s` flytta, `c` färg, `Ins` markera, `Ctrl+L` QRZ-uppladdning, `F5` Hanterad/Ny, `F6` noter, `F7` filtrera/alla, `F8` radera, `Enter` redigera, `F3` sök.
- [ ] **DX-Klustret (`FOCUS_CLUSTER`)** (`HELP_CTX_CLUSTER`): Flik *DX-Kluster* – navigering, `Enter`/klick för QSY + ifyllnad, `Ctrl+S` spotta station, färgmarkering av nya/körda spots och bandfilter.
- [ ] **Rymdvädret** (`HELP_CTX_SPACE_WEATHER`): Flik *Rymdväder* (inkl. klick/högerklick på rymdvädersrutan + egen sektion i hjälpen) – förklaring av `K/Kp`, `MUF`, `LUF`, `CME`, `Solfackla`, `Solvind`, `Norrsken`, `DX/NVIS` och färgskalan.
- [ ] **Inställningar (`F12`)** (`HELP_CTX_SETTINGS`): Flik *Inställningar* – stationsdata, QRZ-nycklar, databasbyte/backup, import/export (ADIF/CSV/Cabrillo) och teman.
- [ ] **Statistikvyn (`Ctrl+A`)** (`HELP_CTX_STATS`): Flik *Statistik & Diplom* – förklaring av flikarna Band/Dagar/Vecka/År/Diplom (`DXCC`, `WAZ`, `WAC`, `SM0–SM7`), filter (`y`/`b`/`r`) och Markdown-export (`e`).
- [ ] **Radiostyrning / CAT (`F12 -> Radio`)** (`HELP_CTX_RIG_CAT`): Flik *Radio/CAT* – Hamlib, modellval, serieport/`rigctld`/`flrig`, DTR/RTS, `Ctrl+T` ATU-tuning och live-debug.
- [ ] **Fildialog & Temaeditor** (`HELP_CTX_FILE_DIALOG`, `HELP_CTX_THEME_EDITOR`): Öppnar relevant hjälpflik för import/export resp. färgteman.

### 3.6.2 Implementation i `src/help.h` och `src/help.c`
- [ ] Inför `typedef enum { ... } HelpContext;` och funktionen `void run_help_modal_context(const StationSettings *st, HelpContext ctx);` (behåll `run_help_modal()` och `run_help_modal_topic()` som tunna wrappers för bakåtkompatibilitet).
- [ ] Utöka `NUM_HELP_TOPICS` vid behov (t.ex. separata flikar för *Contest Mode*, *Statistik & Diplom* och *Rymdväder*) och se till att flikraden bryts snyggt på smala terminaler.
- [ ] Stöd valfri initial scroll-position (t.ex. om två kontexter delar flik) så användaren hamnar direkt på rätt rubrik.

### 3.6.3 Koppling i samtliga vyer och huvudloopen
- [ ] I `src/main.c` (`KEY_F(9)`): välj `HelpContext` utifrån `focus_mode` (`FOCUS_LOG` → `HELP_CTX_LOG`, `FOCUS_CLUSTER` → `HELP_CTX_CLUSTER`, `FOCUS_INPUT` + `contest.enabled` → `HELP_CTX_INPUT_CONTEST`, annars `HELP_CTX_INPUT_DX`).
- [ ] Lägg till klick-hitbox för rymdvädersrutan (t.ex. klick på `?` eller högerklick på rymdväderstiteln → `HELP_CTX_SPACE_WEATHER`) samt kortkommando/menyval.
- [ ] Koppla `run_help_modal_context()` i `src/stats_view.c`, `src/settings.c`, `src/rig_settings.c`, `src/theme_editor.c` och `src/file_dialog.c`.
- [ ] Verifiera med enhetstester att varje `HelpContext` mappar till ett giltigt flikindex (`0 <= tab < NUM_HELP_TOPICS`) och uppdatera manual/man-sida.


