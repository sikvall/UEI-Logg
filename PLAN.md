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
  - Alla `.theme`-filer skrivs i **ren 7-bitars ASCII** med `LF`-radslut (parsern accepterar både `LF` och `CRLF` för full Windows-portabilitet).
  - Tecknet `#` inleder alltid kommentar: allt från och med `#` till radslut ignoreras (även mitt på en rad). Tomma rader ignoreras.
  - Varje `.theme`-fil innehåller en kort kommentarsheader som beskriver formatet samt sektions- och nyckelkommentarer som visar exakt hur respektive färg används i gränssnittet.
  - Formatet hålls helt platt (`KEYWORD=VALUE` eller självdokumenterande `KEYWORD[constraint]=VALUE`) utan variabler/makron, vilket gör det trivialt att tolka i valfritt programmeringsspråk.
  - Exempel på inbäddade begränsningar i nyckeln (skrivs ut av exportören/mallar, valfria vid inläsning så enkel `KEY=VALUE` alltid accepteras):
    - Sträng med maxlängd: `NAME[max:48]=UEI Theme`
    - Enum-val: `VARIANT[dark|light|mono]=dark`
    - Boolesk flagga: `HIDDEN[true|false]=false` (används t.ex. på `TEMPLATE.theme` så den inte dyker upp i temaväljaren)
    - Heltalsintervall: `FORMAT_VERSION[1..1]=1`
    - Färgvärde: `BACKGROUND[color]=17/blue  # Deep navy background`
- **Begriplig och portabel färgsyntax (`[color]`):**
  - Värdena ska vara direkt begripliga utan att man behöver slå upp kryptiska koder, samtidigt som de fungerar i 8-färgers, 256-färgers, truecolor- och monokroma terminaler. *(Observera: `#RRGGBB` används medvetet **inte** så att `#` aldrig krockar med inline-kommentarer.)*
    1. **Standardnamn (ANSI / beskrivande namn):** `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, `default` (terminalens egen bakgrund/transparens via `use_default_colors()`) samt ett litet portabelt set namngivna nyanser (t.ex. `dark_gray`, `light_gray`, `navy`, `orange`, `amber`, `forest_green`, `crimson`, `frost_blue`) definierade i `themelang.md`.
    2. **256-färg + explicit 8-färgsfallback:** `<0..255>/<ansi8>`, t.ex. `17/blue`, `208/yellow`, `236/black`, `255/white` – så 8-färgsterminaler alltid får en medveten fallback.
    3. **RGB / Hex utan `#`:** `rgb(40,42,54)` eller `hex:282a36` (kvantiseras deterministiskt till närmaste xterm-256 + ANSI-8 i ncurses, och kan användas direkt i truecolor-TUI:er).
  - **Valfria textattribut:** Färgvärden kan valfritt följas av `+bold`, `+dim`, `+underline` eller `+reverse` (t.ex. `HEADER[color]=white +bold`, `TEXT_MUTED[color]=light_gray +dim`), vilket även ger tydlig hierarki i monokroma lägen.
  - Varje genererad/exporterad `.theme`-fil har en kort `#`-kommentar vid varje färgnyckel som förklarar rollen (t.ex. `# Active input field background`).
- **Applikationsneutrala semantiska färgnycklar (kärnuppsättning):**
  - **Metadata:** `FORMAT_VERSION`, `NAME`, `DESCRIPTION`, `AUTHOR`, `VARIANT` (`dark` | `light` | `mono`), `HIDDEN` (`true` | `false`). *(Kanoniskt tema-ID kommer alltid från filnamnsstammen, t.ex. `uei` för `uei.theme`, och valideras strikt mot `[a-z0-9_-]`.)*
  - **Ytor & text:** `BACKGROUND`, `BACKGROUND_ALT` (subtil avvikande bakgrund, t.ex. nya/markanta rader), `TEXT`, `TEXT_MUTED`.
  - **Ramar & rubriker:** `BORDER`, `BORDER_ACTIVE`, `HEADER`, `TABLE_HEADER`, `LABEL`.
  - **Topplist & funktionstangenter:** `TOPBAR_BG`, `TOPBAR_FG`, `TOPBAR_ACCENT`, `FKEY_NUM_BG`, `FKEY_NUM_FG`, `FKEY_LABEL_BG`, `FKEY_LABEL_FG`.
  - **Inmatning, fokus & markering:** `INPUT_BG`, `INPUT_FG`, `INPUT_ACTIVE_BG`, `INPUT_ACTIVE_FG`, `SELECTED_BG`, `SELECTED_FG`, `MARKED_BG`, `MARKED_FG`.
  - **Semantisk status & märken (badges):** `STATUS_OK`, `STATUS_WARN`, `STATUS_ERROR`, `STATUS_SEVERE`, `STATUS_BAR_BG`, `STATUS_BAR_FG`, `BADGE_INFO_BG`, `BADGE_INFO_FG`, `BADGE_OK_BG`, `BADGE_OK_FG`, `BADGE_WARN_BG`, `BADGE_WARN_FG`.
  - **Generella radmarkeringar:** `ROW_GREEN_BG`, `ROW_GREEN_FG`, `ROW_YELLOW_BG`, `ROW_YELLOW_FG`, `ROW_RED_BG`, `ROW_RED_FG` (`FG` kan utelämnas eller sättas till `auto` för automatisk kontrastfärg).
  - **Applikationsspecifika tillägg (valfria, round-trip-bevarade):** `EXT.<app>.<nyckel>=<värde>` (t.ex. `EXT.ueilogg.CLUSTER_NEW[color]=255/white`, `EXT.ueilogg.CAT_ON[color]=46/green`). Andra applikationer ignorerar okända `EXT.*`-nycklar vid rendering men **bevarar dem oförändrade vid sparning**, så ett tema kan redigeras i ett program utan att tappa tillägg för ett annat.
- **Härledningsregler (fallbacks):**
  - Endast en liten kärna (`NAME`, `BACKGROUND`, `TEXT`) krävs för ett giltigt tema; alla utelämnade nycklar härleds deterministiskt från kärnfärgerna (t.ex. `BACKGROUND_ALT` som ljusare/mörkare nyans av `BACKGROUND`, `INPUT_BG = BACKGROUND`, `TABLE_HEADER = HEADER`). Detta dokumenteras exakt i `themelang.md`.
- **Dokumentation och gyllene testvektorer (`themelang.md` + `tests/fixtures/`):**
  - Egen fristående specifikationsfil `themelang.md` (installerad i `$(DOCDIR)/themelang.md`) med: formell EBNF-grammatik, komplett nyckeltabell med beskrivning och standardhärledning, färgkonverteringsregler, minimalt exempel, fullständigt referensexempel samt en särskild sektion *"Guide för AI-agenter och portning till andra TUI-program"*.
  - Gyllene testvektorer i `modules/tui_theme/tests/fixtures/` (minimalt tema, komplett tema, `EXT.*`-tema, ogiltigt tema med förväntade felrader) så utvecklare och AI-agenter i valfritt språk (C, Python, Rust, Go) kan verifiera sin parser mot samma facit.

---

### 3.3.3 Arkitektur för den fristående modulen (`modules/tui_theme/`)

För att modulen enkelt ska kunna kopieras, länkas som statiskt bibliotek eller senare brytas ut till ett eget git-repo/submodul byggs den helt utan beroenden till UEI-Logg (`src/`). Den har egen minimal `Makefile` och `README.md` så den kan byggas och testas helt fristående (`make -C modules/tui_theme test`).

```text
modules/tui_theme/
├── README.md              # Snabbguide för integration i valfritt C/ncurses-projekt
├── Makefile               # Fristående bygge av statiskt bibliotek (libtuitheme.a) + testsvit
├── tui_theme.h            # Publikt kärn-API: TuiColor, TuiTheme, parser & serialiserare (100 % ISO C11)
├── tui_theme.c            # Plattformsoberoende parser, validerare, RGB-kvantisering & writer (FILE*/buffert)
├── tui_theme_fs.h         # Publikt filsystems-API: katalogskanning, prioritetsordning, seeding & atomisk sparning
├── tui_theme_fs.c         # Tunn OS-abstraktion (POSIX/Windows) för kataloger och säker .tmp+rename-skrivning
├── tui_theme_ncurses.h    # Publikt ncurses-API: generiska TUI_CP_* färgpar, apply, NO_COLOR & default-färg
├── tui_theme_ncurses.c    # Mappar TuiTheme -> ncurses init_pair() med 256/8/monokrom-fallback & kontrast
├── tui_theme_ui.h         # Publikt UI-API: temaväljare, interaktiv färg-editor, temakonfigurationssida & i18n
├── tui_theme_ui.c         # Självständig ncurses-väljare, editor & konfigurationssida (egna UTF-8/box-hjälpare)
├── tools/
│   └── tuitheme_edit.c    # Litet fristående TUI-verktyg (tuitheme-edit) för att skapa & testa .theme-filer
└── tests/
    ├── test_tui_theme.c   # Fristående enhetstester för parser, validering, fallback, EXT-roundtrip & FS
    └── fixtures/          # Gyllene testfiler (.theme) refererade från themelang.md
```

**Viktiga designprinciper för portabilitet och återanvändbarhet:**
1. **Fyra tydliga, fristående lager + fristående verktyg:**
   - En applikation utan ncurses eller med eget filsystemslager kan inkludera enbart `tui_theme.{h,c}` (ren ISO C11).
   - Lägg till `tui_theme_fs.{h,c}` för katalogupptäckt och atomisk sparning.
   - Lägg till `tui_theme_ncurses.{h,c}` för ncurses-färgpar (inkl. `NO_COLOR`-stöd, `!has_colors()`-fallback och `use_default_colors()` för `default`).
   - Lägg till `tui_theme_ui.{h,c}` för tre färdiga drop-in-komponenter:
     - `tui_theme_run_picker()` – lättvikts rullgardinsmeny med live-förhandsgranskning.
     - `tui_theme_run_editor()` – vår nuvarande interaktiva färg-editor generaliserad med realtidsförhandsgranskning och mallval.
     - `tui_theme_run_config_page()` – komplett **temakonfigurationssida / temahanterare** i ett funktionsanrop: bläddra & förhandsgranska teman, `[N]` skapa nytt tema från mall, `[E]` öppna färg-editorn, `[C]` kopiera / `[Del]` radera egna temafiler (systemteman är skrivskyddade), `[G]` dela till `~/.config/tui-themes/` samt `[T]` öppna rå `.theme`-fil i `$EDITOR` (säkert via `fork`/`execlp`) med automatisk omladdning.
   - `tools/tuitheme_edit.c` bygger ett litet fristående verktyg (`tuitheme-edit`) ovanpå `tui_theme_run_config_page()` så man kan skapa och förhandsgranska `.theme`-filer direkt i terminalen utan att starta UEI-Logg.
2. **Callbacks och språkoberoende texter (`TuiThemeUiCallbacks` + `TuiThemeUiStrings`):**
   - Valfria funktionspekare: `draw_background(void *ctx)`, `draw_topbar(void *ctx)`, `draw_preview(int y, int x, int w, int h, const TuiTheme *preview, int preview_pair_base, void *ctx)`, `on_help(void *ctx)`, `on_quit(void *ctx)`. Om `NULL` används generiska standardritare.
   - `TuiThemeUiStrings` låter värdprogrammet injicera översättningar (t.ex. svenska i UEI-Logg) medan modulen har engelska standardtexter som default.
3. **Konfigurerbar färgpar-bas (`pair_base` / `preview_pair_base`):**
   - Modulen krockar aldrig med värdprogrammets egna ncurses-färgpar.
4. **Enhetlig renderingsväg och tunn adapter i UEI-Logg (`src/ueilogg_theme.{h,c}`):**
   - Även det inkompilerade nödfallstemat (UEI-standard) fyller exakt samma `TuiTheme`-struct som parsern producerar – aldrig en separat kodväg.
   - Adaptern mappar `TuiTheme` till UEI-Loggs befintliga `CP_*`-enum (och härleder applikationsspecifika par som `CP_SW_*`, `CP_FLAG_*`, `CP_TOPBAR_CAT_*` samt en ny `CP_CLUSTER_NEW` som ersätter hårdkodade `s_active_theme == 0`).
   - Därmed behöver övriga vyer i UEI-Logg (`tui.c`, `stats_view.c`, `rig_settings.c`, `file_dialog.c`, `help.c`) i princip **inte** ändras i sina `COLOR_PAIR(CP_*)`-anrop!

---

### 3.3.4 Katalogstruktur, lagring och upptäckt av temafiler

- **Separata temafiler i temakataloger (med tydlig prioritetsordning):**
  1. **Miljövariabel (högst prioritet, valfri):** `$TUI_THEMES_DIR/*.theme` – smidigt för synkade teman mellan datorer och isolerade tester.
  2. **Applikationens användarkatalog (skrivbar):** `~/.ueilogg/themes/*.theme`
  3. **Delad användarkatalog för alla TUI-program (valfri, läsbar):** `~/.config/tui-themes/*.theme` (eller `$XDG_CONFIG_HOME/tui-themes/`) – gör att ett tema sparat i ett TUI-program automatiskt dyker upp i övriga TUI-program!
  4. **Systemkatalog (läsbar fallback):** `$(DATADIR)/themes/*.theme` (t.ex. `/usr/share/ueilogg/themes/` eller `/usr/local/share/ueilogg/themes/`).
  - Om samma kanoniska `ID` (filnamnsstammen, sanerad till `[a-z0-9_-]`) finns på flera nivåer vinner den högst prioriterade nivån.
  - Filer med `HIDDEN=true` (t.ex. `TEMPLATE.theme`) döljs i temaväljaren men finns kvar som mall/referens på disk.
- **Standardteman som exporteras till `themes/` i repot:**
  - Samtliga 15 nuvarande teman extraheras ur `src/tui.c` till egna väldokumenterade `.theme`-filer i `themes/`:
    `uei.theme`, `turbo-pascal.theme`, `mc-darkfar.theme`, `mc-gotar.theme`, `mc-sand.theme`, `mc-matrix.theme`, `light.theme`, `monochrome.theme`, `amber-crt.theme`, `arctic-night.theme`, `field-day.theme`, `crimson-night.theme`, `solarized-dark.theme`, `dracula.theme`, `military-radio.theme` samt `TEMPLATE.theme`.
- **Säker seeding, atomisk sparning och fallback:**
  - Vid behov kopieras saknade standardfiler till `~/.ueilogg/themes/` (samma mönster som `ensure_contests_seeded()` i `src/util.c`), utan att någonsin skriva över användarens egna redigerade temafiler.
  - All sparning av `.theme`-filer sker atomiskt (`<fil>.tmp.<pid>` + `ferror`/`fclose`-kontroll + `rename()`), och filnamn valideras strikt mot path traversal (`..`, `/`, `\`).
  - VIKTIGT: Ett minimalt inkompilerat nödfallstema (UEI-standard via samma `TuiTheme`-struct) behålls i C-koden enbart om samtliga temakataloger saknas eller är oläsbara.
- **Lättviktsuppstart & lat inläsning:**
  - Vid programstart laddas enbart den aktiva temafilen (`THEME_ID` i `station.conf`, t.ex. `THEME_ID=uei`).
  - Fullständig skanning av temakatalogerna sker först när användaren öppnar temaväljaren eller temaeditorn i `F12`, vilket håller uppstarten snabb och gör att nya `.theme`-filer plockas upp direkt utan omstart.
- **Redigering och sparning som ny temafil:**
  - I temaeditorn kan användaren redigera valfritt tema (eller skapa en kopia från mall) och spara som en separat `.theme`-fil i `~/.ueilogg/themes/` (t.ex. `my-theme.theme` med eget `NAME=...`), i stället för att vara låst till en enda `CUSTOM_THEME`-rad i `station.conf`.
- **Bakåtkompatibilitet med befintlig `station.conf`:**
  - Ny nyckel: `THEME_ID=<id>` (t.ex. `THEME_ID=uei`).
  - Äldre `THEME=0..14` mappas automatiskt till motsvarande `THEME_ID` vid inläsning.
  - Äldre `THEME=15` + `CUSTOM_THEME=<19 heltal>` migreras automatiskt en gång till `~/.ueilogg/themes/custom.theme` och aktiveras som `THEME_ID=custom`.

---

### 3.3.5 Stegvis genomförandeplan

- [ ] **Steg 1 – Specifikation (`themelang.md`) & gyllene testvektorer:** Skriv den fullständiga specifikationen för `.theme`-språket (ren ASCII, `#`-kommentarer, EBNF-grammatik, `KEY[constraint]=VALUE`, färgsyntax med namngivna färger/`<256>/<ansi8>`/`rgb(...)`/`hex:...` + attribut, semantiska nycklar, fallback-regler, `EXT.*`-tillägg och guide för människor + AI-agenter) samt skapa referensfiler i `modules/tui_theme/tests/fixtures/`.
- [ ] **Steg 2 – Kärnmodul & FS-lager (`modules/tui_theme/tui_theme.{h,c}` + `tui_theme_fs.{h,c}`):** Implementera ISO C11-kärnan (`TuiColor`, `TuiTheme`, parser med radnumrerad felrapportering, `EXT.*`-bevarande serialiserare, RGB-kvantisering) samt FS-lagret (katalogskanning inkl. `$TUI_THEMES_DIR`, ID-sanering, seeding, atomisk sparning). Skapa modulens egna `Makefile`, `README.md` och enhetstester.
- [ ] **Steg 3 – ncurses-backend (`modules/tui_theme/tui_theme_ncurses.{h,c}`):** Implementera generisk `TUI_CP_*`-initiering, kontrastberäkning, `default`-färg (`use_default_colors()`), `NO_COLOR`/monokrom fallback och färgupplösningshjälpare utan beroende till `qsolog.h`.
- [ ] **Steg 4 – Återanvändbart UI & verktyg (`modules/tui_theme/tui_theme_ui.{h,c}` + `tools/tuitheme_edit.c`):**
  - Flytta ut och generalisera temaväljaren (`tui_theme_run_picker()`) och vår befintliga interaktiva färg-editor (`tui_theme_run_editor()`) med callbacks, `TuiThemeUiStrings` (engelska default + injicerbar översättning), egen UTF-8/box-ritning och `HIDDEN=true`-filtrering. Rätta samtidigt preset-snabbvalsbuggen (`apply_preview_pairs`).
  - Bygg den kompletta temakonfigurationssidan (`tui_theme_run_config_page()`) med nytt tema, färg-editor, kopiera/radera egna teman, dela till `~/.config/tui-themes/` och säker `$EDITOR`-redigering (`fork`/`execlp`) med omladdning.
  - Lägg till det lilla fristående verktyget `tools/tuitheme_edit.c` (`tuitheme-edit`) i modulens `Makefile`.
- [ ] **Steg 5 – Exportera standardteman (`themes/*.theme`):** Konvertera alla 15 nuvarande teman från `src/tui.c` + skapa `themes/TEMPLATE.theme` (`HIDDEN=true`) i ren ASCII med tydliga kommentarer. Verifiera visuellt att varje exporterat tema matchar det ursprungliga utseendet.
- [ ] **Steg 6 – Integrera i UEI-Logg (`src/ueilogg_theme.{h,c}`):**
  - Skapa tunn adapter som mappar `TuiTheme` → UEI-Loggs `CP_*` (inkl. `CP_CLUSTER_NEW` som tar bort `s_active_theme == 0`-specialfallet i `src/tui.c`) och kopplar in svenska `TuiThemeUiStrings` + UEI-förhandsgranskning via callback.
  - Rensa bort den 680-raders hårdkodade `switch`-satsen ur `src/tui.c`, ta bort `CustomTheme`/`THEME_NAMES`/`THEME_COUNT` ur `src/qsolog.h` och ersätt `src/theme_editor.{h,c}` med modulens UI (`tui_theme_run_picker()` och `tui_theme_run_config_page()`).
  - Uppdatera `src/settings.c` för `THEME_ID` + automatisk migrering av äldre `THEME`/`CUSTOM_THEME`.
  - Uppdatera `src/util.c`/`src/main.c` för `themes/`-katalog och seeding.
- [ ] **Steg 7 – Bygge, paketering, tester och dokumentation:**
  - Uppdatera `Makefile` (bygg/länka `modules/tui_theme/`, kör modulens tester i `make test`, installera `themes/*.theme` i `$(DATADIR)/themes/` och `themelang.md` i `$(DOCDIR)/`, inkludera i `dist`, `deb`, `rpm`, `arch`, `alpine`, `release`).
  - Uppdatera `tests/test_main.c` med integrationstester för UEI-adaptern och migrering av gammal `station.conf`.
  - Uppdatera onlinehjälpen (`src/help.c`), manualen (`manual/manual.tex`) och `man/ueilogg.1`.
  - Bygg, kör `make test` och provkör i 256-färgers terminal, 8-färgers terminal (`TERM=xterm`) och med `NO_COLOR=1`.
- [ ] **Steg 8 – Lyft ut till eget fristående git-repo (t.ex. `tui-theme`):**
  - När API:et, `themelang.md`, standardteman och testerna har stabiliserats mot UEI-Logg, lyft ut `modules/tui_theme/` (inkl. `themelang.md`, gyllene testvektorer och standardteman) med bibehållen historik via `git subtree split` till ett eget git-repo med egen versionering (`v1.0.0`) och licens.
  - Integrera tillbaka i UEI-Logg via `git subtree` (eller synkad vendored kopia) snarare än `git submodule`, så att `git clone`, `make dist` och paketering (`.deb`/`.rpm`/tarball) fortsätter fungera utan extra flaggor.

## 3.4 Framtida utbyggnad av Contestläget

### 3.4.1 Poängberäkningsregler

I contest-filerna som beskriver respektive contest ska vi lägga till reglerna för hur poäng beräknas. Det innebär att vi kan automatiskt under contest beräkna poäng för varje rad, multiplier och liknande som vi får och hålla koll på poängen hela tiden, fylla i POINTS CLAIMED och liknande för cabrilloexport.

- [ ] Gå igenom regelfilerna och leta upp reglerna online och implementera dem i contestregelspråket
- [ ] Implementera reglerna för poängberäkning i filerna vi redan har
- [ ] Implementera inläsning och automatiskt poängberäkning i contestläge
- [ ] Visa vilken poäng vi skulle få för varje signal vi loggar i loggrutan
- [ ] Visa poäng för varje rad i QSO-loggen när de loggats (eller DUP) om duplikat

### 3.4.2 EDI Export

- [ ] EDI (REG1TEST)-export (`.edi`): 
    - För nordiska och europeiska VHF/UHF-tester (som NAC). 
    - Se till att beskriva detta väl i mansida, onlinehjälp och manualen i LaTeX.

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

Det finns förstås oräkneligt antal tester, 
- se till att contestfilerna är så väldokumenterade att det är enkelt att skapa egna! 
- Gå igenom regler för poängberäkning för de contests vi har och 
- försök införa dem i regelfilerna så att det fungerar som tänktn.


## 3.5 Gui-förbättringar

### 3.5.1 Lägga till en S-meter

**Förstudie & slutsats (genomförbarhet):**
- **Ja, fullt genomförbart utan nya beroenden.** UEI-Logg laddar redan `libhamlib.so.4` dynamiskt via `dlopen()` i `src/rig_cat.c` och kör en dedikerad bakgrundstråd (`rig_cat_thread_fn`), samtidigt som huvudloopen i `src/main.c` redan anpassar ncurses-timeouten (40–250 ms) efter `station.rig.poll_ms`.
- **Kalibrering via Hamlib (`RIG_LEVEL_STRENGTH`):** I stället för råa ADC-värden (`RIG_LEVEL_RAWSTR`) används Hamlibs förkalibrerade `rig_get_level(rig, RIG_VFO_CURR, RIG_LEVEL_STRENGTH, &val)` tillsammans med `rig_has_get_level(rig, RIG_LEVEL_STRENGTH)`. Varje Hamlib-radiobackend (Icom, Yaesu, Kenwood, Elecraft, `rigctld`, `flrig` m.fl.) har modellspecifika kalibreringstabeller (`str_cal`) som direkt levererar signalstyrkan i **dB relativt S9** (`-54 dB` = S0, `0 dB` = S9, `+10..+60 dB` = S9+10..S9+60). Ingen manuell kalibrering krävs. Kan även testas utan fysisk radio via Hamlib Dummy (modell #1).
- **Säker förmågedetektering:** Vid anslutning kontrolleras `rig_has_get_level(..., RIG_LEVEL_STRENGTH)` och minst en lyckad `RIG_OK`-avläsning krävs innan S-metern tänds. Svarar radion `-RIG_ENIMPL`/`-RIG_ENAVAIL`/`-RIG_EINVAL` stängs S-meter-pollning av för den anslutningen så seriebussen aldrig belastas i onödan. Vid nedkoppling eller urdragen USB försvinner S-metern direkt.

**Fastställda designval & visuellt utseende (Alternativ A – 2 rader):**
- **Placering & dynamisk höjd:** 2-raders mätare utan vänsteretikett. Vid `≤ 140` kolumner vänsterställs den längst ned i inmatningsrutan (`input_h = 8`); vid `> 140` kolumner flyttas den automatiskt till höger om inmatningsfälten (centrerad vertikalt och horisontellt bakom en vertikal skiljelinje) så inmatningsrutan krymper tillbaka 2 rader (`input_h = 6`). När mätaren är avstängd, CAT saknas eller radion inte lämnar mätdata tas den bort helt. Live även under pågående inmatning och med fryst klocka.
- **dBm-avläsning & TX-uteffekt:** Visar realtidsvärde och peak-hold i **dBm** rakt ovanför varandra i olika färger till höger om S-metern (kalibrerbar i `F12 -> Radiostyrning`: 6 eller 3 dB/S samt S9-referens HF `-73 dBm` / VHF `-93 dBm`). Under sändning (PTT via `rig_get_ptt`) växlar samma mätare automatiskt till **TX-uteffekt** i watt med 5-punkters glidande medelvärde och eget PEP peak-hold.
- **Inställning i `F12` (*Utseende & Gränssnitt*, `SHOW_SMETER` i `station.conf`):** Cyklar mellan:
  - `0` = `Av`
  - `1` = `På för DX` *(default)*
  - `2` = `På för Contest`
  - `3` = `På för båda`
- **Gradering & färgkodning:** `0..9` (grön `CP_SW_OK` för S0–S7, gul `CP_SW_WARN` för S8–S9) samt **`+10, +20, +40, +60`** i **rött + fetstil** (`CP_SW_BAD | A_BOLD`). Styckvis linjär skalning gör att stapel och peak-nål alltid hamnar exakt under respektive siffra oavsett fönsterbredd (ner till 60 kolumner).
- **Peak-hold (kvarhängande maxvärde):** Visas som en tydlig markör (`┃`) på stapeln + numeriskt maxvärde (`Max: S9+25`). **2,0 sekunders hålltid** vid toppvärde, därefter mjukt fall med **3 dB/s**, samt direkt nollställning vid QSY / frekvensbyte (> 5 kHz).

```text
┌─ QSO-inmatning ─────────────────────────────────────────────── [LIVE UTC] ─┐
│  Signal: SM5UEI          RST T: 59          RST R: 59       Namn: Anders   │
│    DXCC: Sweden        Lokator: JO89        QRB: 0 km        QTH: Linköp.  │
│Frekvens: 14.195           Band: [20 m]       Mode: SSB       QUJ: -        │
│   Datum: 2026-12-13        UTC: 19:47    Notering:                         │
│ S-meter: 0  1  2  3  4  5  6  7  8  9  +10  +20  +40  +60    S9+10         │
│          ███████████████████████████████░░░░░░░░┃░░░░░░░░░   Max: S9+25    │
└────────────────────────────────────────────────────────────────────────────┘
```

**Genomförandeplan:**
- [x] **CAT / Hamlib (`src/rig_cat.h`, `src/rig_cat.c`):**
  - Ladda `rig_has_get_level` och `rig_get_level` valfritt via `dlsym` i `load_hamlib_runtime()`.
  - Utöka `RigSnapshot` med `smeter_supported`, `smeter_valid`, `smeter_db` och `smeter_peak_db` (utan att stega `seq` vid rena S-meteruppdateringar så frekvens-/mode-synk i `main.c` inte påverkas).
  - Implementera säker runtime-probing, peak-hold (2,0 s hålltid, 3 dB/s fall, QSY-reset > 5 kHz) samt testbara hjälpfunktioner (`rig_cat_has_smeter()`, `rig_cat_format_smeter_text()`, `rig_cat_smeter_peak_update()`).
- [x] **Inställningar (`src/qsolog.h`, `src/settings.c`):**
  - Lägg till `SMETER_MODE_OFF/DX/CONTEST/BOTH` och `show_smeter` i `StationSettings` (default `SMETER_MODE_DX`), persistens via `SHOW_SMETER=<0..3>` i `station.conf` samt cyklande fält `S-meter` under *Utseende & Gränssnitt* i `F12`.
- [x] **TUI & layout (`src/tui.h`, `src/tui.c`):**
  - Implementera `tui_smeter_extra_rows(st, is_contest)` (0 eller 2 rader), uppdatera `get_avail_log_rows()` samt styckvis linjär `tui_smeter_db_to_col()`.
  - Implementera `draw_smeter_widget()` (2 rader: skalarad med röda `+10/+20/+40/+60` + realtidsstapel med peak-hold-nål `┃` och numeriska värden) och koppla in i både `draw_main_screen()` (DX) och `draw_contest_main_screen()` (Contest).
- [x] **Tester & dokumentation (`tests/test_main.c`, `src/help.c`, `manual/manual.tex`, `man/ueilogg.1`):**
  - Enhetstester för dB→S-text, peak-hold/decay (2 s / 3 dB/s), styckvis linjär kolumnmappning och dynamisk synlighet.
  - Provkör med `make test`, Hamlib Dummy (#1) samt fysisk radio/rigctld i 80×24, 100×30 och olika färgteman (UEI, Ljus, Monokrom).
  - Dokumentera S-metern och `SHOW_SMETER`-inställningen i onlinehjälp, manual och man-sida.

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


