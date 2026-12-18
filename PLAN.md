# 1. Utvecklingsplan för UEI-Logg (Generellt)

Buggfixar har alltid prioritet så de kommer släppas successivt under
ökande patchlevels på main, här finns också grenen *bughunt* som
innebär lite större rundröjning i koden med risk att något går
sönder på riktigt. 

Vanlig utveckling sker annars på grenen *dev* som mergas till main
med jämna mellanrum även mellan releaser. Main kan sägas vara en
"nightly" men det beror förstås på hur ofta jag har lust att
uppdatera den.

## 1.1 Uppdatera dokumentation efter varje session

Det är väldigt viktigt att dokumentera varje session i CHANGELOG.md
samt i manual/manual.tex i man/ueilogg.1 och i onlinehjälpen.
Changelog ska vara överskåglig och inte ha så många detaljer. 

Gå även tillbaka och uppdatera PLAN.md genom att ta bort det som är
genomfört när det är testat för att vara säker på att det inte
hänger kvar i onödan

##  1.2 Coding style
Vi följer Linux-kernelns coding style i detta projekt. Tab för
indrag, rader ska helst vara < 100 tecken, braces enligt standard
och så vidare.


# 2. Buggar som ska åtgärdas

## 2.2 Prio 1 - Viktiga att de löses inom kort

- [ ] **QRZ-status och hanterad-flagga lämnar inte noden på flera vägar.** Enskild uppladdning via `log_qso_to_qrz` (`src/main.c`) läser tillbaka raden och broadcastar. Det gör inte Ctrl+L på markerade rader (`src/main.c`, samma fil, grenen med `m_cnt > 0`), inte ADIF-export som sätter `handled = 1` (`export_qsos_adif` i `src/settings_exchange.c`) och inte backfill av `qrz_logid` vid import när inga nya rader tillkom. SQLite-revisionen höjs, minnets `sync_rev` ligger kvar. F8 räknar sedan tombstonens revision från minnet (`sync_rev + 1`) innan `db_delete_qso` höjer databasens värde. Grannen kan avslå raderingen. En annan nod med autoläge av ser raden som ohanterad och laddar upp den till QRZ en gång till.

- [ ] **Tömning, import och dubblettrensning raderar på riktigt i stället för att lämna gravstenar.** `clear_log_book` anropar `db_clear_all_qsos`, som gör `DELETE FROM qsos` och inte skickar `QSO_DELETE`. `import_qsos_from_memory` ersätter hela tabellen via `db_replace_all_qsos` när minst en rad är ny, och broadcastar inte de nya raderna. `db_deduplicate_qsos` körs vid varje `db_open` och hårdraderar dubbletter. Gravstenarna försvinner ur inventeringen. Grannen, som fortfarande har raden, blir tillfrågad vid nästa `SYNC_INV` och QSO:t kommer tillbaka.

- [ ] **En redigering som pågår kan skriva över en nyare synkad revision.** Inkommande LAN-rad laddar om logglistan men rör inte formuläret (`src/main.c`, kommentaren vid matchning på `edit_uuid`). `db_update_qso` sätter revisionen till formulärets `sync_rev + 1`, inte till max av databas och formulär. Har grannen hunnit till en högre revision blir den lokala sparningen lägre, broadcasten underkänns, och nästa inventering skriver tillbaka grannens version. Den lokala ändringen försvinner.

- [ ] **Första mötet mellan två UUID för samma QSO tappar den nyare texten.**
  I `db_upsert_synced_qso` (`src/db.c`), när samma anrop, datum, tid, band och trafiksätt redan finns under ett annat UUID och det inkommande UUID:t är lägre, uppdateras bara UUID, revision och tidsstämpel. Fälten lämnas. Revision och tid höjs till max, så den inkommande posten kan sedan inte vinna `incoming_beats_local`. `changed` sätts inte, minnet behåller det gamla UUID:t, och en senare lokal redigering kan skriva tillbaka det.

- [ ] **Backfill av UUID syns inte i den redan inlästa loggen.**
  `main` läser in alla QSO innan `net_sync_start`. Backfillen, `db_backfill_sync_uuids`, körs först där och skriver deterministiska UUID i SQLite. Minnesraderna har fortfarande tomt `sync_uuid`. `sync_broadcast_qso_from_db` och redigeringsbroadcasten i `try_save_current_qso` (`src/logg.c`) avbryter då. `db_update_qso` mintar ett nytt slump-UUID när fältet är tomt och skriver över backfillen. Grannen som redan sett det deterministiska UUID:t får en andra kopia.

- [ ] **Tävlingsläget loggar inte mot QRZ, varken automatiskt eller med Ctrl+L i formuläret.**
  Enter i contest-grenen (`src/main.c`) anropar `try_save_current_qso` och gör sedan `continue`. Den når aldrig `log_qso_to_qrz`, som DX-läget anropar när `qrz_log_enabled == QRZ_LOG_AUTO`. Samma `continue` ligger sist i contest-grenen, så Ctrl+L i inmatningsrutan slukas också. Ctrl+L från logglistan fungerar. Tävlings-QSO blir kvar som ohanterade.

- [ ] **Ett tävlingsnummer kan delas ut två gånger när koordinatorn inte svarar, och ett ledigt hål kan sänka räknaren.**
  Timeout i `net_sync_request_serial` (500 ms) lämnar det lokalt gissade numret i `contest_reserved_nr` (`src/main.c`). Sparningen begär ett nytt nummer bara när `contest_reserved_nr <= 0`, så gissningen loggas. Avbryts anropet skickas `SERIAL_RELEASE` för samma nummer, även om koordinatorn aldrig bokade det. `SERIAL_SYNC` sätter mottagarens `next_serial` till `NEXT` och `max_stx` till `NEXT - 1` (`src/net_sync.c`). `NEXT` är lägsta återlämnade hål, inte högsta utdelade nummer. Efter ett koordinatorbyte utgår den nya koordinatorn från det sänkta `max_stx` och från loggade nummer, och kan ge ut ett nummer som redan är bokat men inte loggat. `SERIAL_REQ` delar dessutom ut ett nummer utan att titta på `is_coordinator`, så en nod som just slutat vara koordinator kan både ge ut numret och sända ett sänkande `SERIAL_SYNC`.

## 2.3 Prio 2 - Viktiga men kan vänta

- [ ] **Redigering nollställer hanterad-flaggan och QRZ-anropet saknar befintligt LOGID.**
  `try_save_current_qso` sätter `handled = 0` på varje ändring (`src/logg.c`). I DX-läge med QRZ auto följer en `ACTION=INSERT&OPTION=REPLACE` (`qrz_logbook_insert_ex`). `qrz_build_adif_record` tar inte med `qrz_logid`. QRZ matchar då anrop, datum, tid, band och trafiksätt. Ändras något av dem blir det en andra post, och det gamla LOGID skrivs över lokalt. I tävlingsläge sker ingen ny uppladdning, men `handled = 0` synkas, så en senare synk av ohanterade laddar upp samma QSO igen.

- [ ] **QRZ-radering av fler än 50 QSO kan lämna ett halvfärdigt resultat.**
  `qrz_logbook_delete` (`src/qrz.c`) skickar 50 LOGID i taget. Misslyckas en senare omgång returnerar funktionen 0 efter att de tidigare redan raderats hos QRZ. F8 avbryter då den lokala raderingen och säger att inget raderades. De QSO som försvunnit på QRZ ligger kvar i loggen.

- [ ] **Bokat tävlingsnummer släpps inte om Sänt-fältet ändras, och reservbokningen vid Enter följs inte upp.**
  Vid lyckat sparande i contest-läget nollställs `contest_reserved_nr` utan `net_sync_release_serial` och utan att jämföras med det nummer `contest_parse_sent` faktiskt skrev. Avviker fältet från bokningen ligger numret kvar hos koordinatorn och återanvänds inte. Reservvägen, när inget nummer var bokat, begär ett centralt nummer men sparar det inte i `contest_reserved_nr`. Misslyckas sparningen finns numret varken i loggen eller i en bokning som kan släppas.

- [ ] **LAN-dialogen gör om automatisk TCP-port till en fast port.**
  `tcp_port == 0` betyder följ UDP-porten. `run_net_sync_settings_modal` (`src/settings.c`) visar då `udp_port + 1`. Enter sparar det visade talet så fort det är större än 0. Nästa byte av UDP-porten lämnar TCP kvar på det gamla värdet.

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid

- [ ] **Det sjuttonde återlämnade tävlingsnumret försvinner.**
  `coord_release_serial_locked` (`src/net_sync.c`) rymmer 16 hål i `released_stx`. Ett äldre hål utöver det returneras utan att läggas i listan och utan att räknaren backas. Numret hoppas över.

- [ ] **UDP-port 65535 godtas inte.**
  Dialogen och inläsningen av `NET_SYNC_PORT` kräver `port < 65535` (`src/settings.c`, `src/settings_store.c`). TCP-porten bredvid använder `<= 65535`. 65535 är en giltig port och faller tyst tillbaka till standardporten.

- [ ] **Temaeditorn förhandsvisar fel funktionspekare vid snabbval.**
  Redan noterad under 3.2: `src/theme_editor.c` anropar `apply_custom_theme_pairs` i stället för `apply_preview_pairs` vid mallsnabbval `1`–`8`.

# 3. Planer för nya funktioner

## 3.1 Uppladdning till andra loggböcker
- [ ] Direktuppladdning eller smidig export mot t.ex. 
    - [ ] Club Log, 
    - [ ] eQSL och 
    - [ ] LoTW (via `tqsl`) 

## 3.2 Teman – bryt ut till fristående TUI-modul och portabelt temaspråk

**SYNOPS:** Målet är att helt bryta ut temahanteringen (färgmodell, temaspråk, inläsning/sparning, ncurses-färgpar, temaväljare och temaeditor) ur UEI-Logg till en **fristående, återanvändbar modul** utan beroenden till UEI-Logg (`qsolog.h`, `StationSettings`, `QSO`, `help.h` m.fl.). Samtidigt definieras ett **öppet, självdokumenterande temaspråk** (`.theme`-filer + specifikationen `themelang.md`) som både människor och AI-agenter enkelt kan förstå, validera och återanvända i andra TUI-program (i C eller andra språk). Alla temakonfigurationer sparas som separata `.theme`-filer i en dedikerad temakatalog.

---

### 3.2.1 Nulägesanalys – kopplingar i dagens kodbas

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

### 3.2.2 Design av temaspråket (`.theme`) och specifikationen `themelang.md`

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

### 3.2.3 Arkitektur för den fristående modulen (`modules/tui_theme/`)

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

### 3.2.4 Katalogstruktur, lagring och upptäckt av temafiler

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

### 3.2.5 Stegvis genomförandeplan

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

## 3.3 Framtida utbyggnad av Contestläget

### 3.3.1 Poängberäkningsregler

I contest-filerna som beskriver respektive contest ska vi lägga till reglerna för hur poäng beräknas. Det innebär att vi kan automatiskt under contest beräkna poäng för varje rad, multiplier och liknande som vi får och hålla koll på poängen hela tiden, fylla i POINTS CLAIMED och liknande för cabrilloexport.

- [ ] Gå igenom regelfilerna och leta upp reglerna online och implementera dem i contestregelspråket
- [ ] Implementera reglerna för poängberäkning i filerna vi redan har
- [ ] Implementera inläsning och automatiskt poängberäkning i contestläge
- [ ] Visa vilken poäng vi skulle få för varje signal vi loggar i loggrutan
- [ ] Visa poäng för varje rad i QSO-loggen när de loggats (eller DUP) om duplikat

### 3.3.2 EDI Export

- [ ] EDI (REG1TEST)-export (`.edi`): 
    - För nordiska och europeiska VHF/UHF-tester (som NAC). 
    - Se till att beskriva detta väl i mansida, onlinehjälp och manualen i LaTeX.

### 3.3.3 Efterinmatningsläge (Post-contest)

- [ ] Låst datum/tid mellan QSO:n för snabb inknappning från papperslogg. Datum och tid ska kunna hållas stilla från ett QSO till nästa, i stället för att varje ny rad får aktuell UTC.

### 3.3.4 Fler standardregelfiler i `contests/`

Det finns förstås oräkneligt antal tester, 
- se till att contestfilerna är så väldokumenterade att det är enkelt att skapa egna! 
- Gå igenom regler för poängberäkning för de contests vi har och 
- försök införa dem i regelfilerna så att det fungerar som tänkt.

## 3.4 Kontextkänslig hjälp (F9)

SYNOPS: När användaren trycker `F9` ska hjälpdialogen automatiskt öppnas direkt på det avsnitt (flik + ev. förscrollad sektion) som motsvarar den vy eller panel där fokus befinner sig. Användaren ska fortfarande kunna bläddra fritt mellan alla övriga flikar med `1–9`, `Tab` och piltangenter.

### 3.4.1 Inventering av kontexter och motsvarande hjälpflikar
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

### 3.4.2 Implementation i `src/help.h` och `src/help.c`
- [ ] Inför `typedef enum { ... } HelpContext;` och funktionen `void run_help_modal_context(const StationSettings *st, HelpContext ctx);` (behåll `run_help_modal()` och `run_help_modal_topic()` som tunna wrappers för bakåtkompatibilitet).
- [ ] Utöka `NUM_HELP_TOPICS` vid behov (t.ex. separata flikar för *Contest Mode*, *Statistik & Diplom* och *Rymdväder*) och se till att flikraden bryts snyggt på smala terminaler.
- [ ] Stöd valfri initial scroll-position (t.ex. om två kontexter delar flik) så användaren hamnar direkt på rätt rubrik.

### 3.4.3 Koppling i samtliga vyer och huvudloopen
- [ ] I `src/main.c` (`KEY_F(9)`): välj `HelpContext` utifrån `focus_mode` (`FOCUS_LOG` → `HELP_CTX_LOG`, `FOCUS_CLUSTER` → `HELP_CTX_CLUSTER`, `FOCUS_INPUT` + `contest.enabled` → `HELP_CTX_INPUT_CONTEST`, annars `HELP_CTX_INPUT_DX`).
- [ ] Lägg till klick-hitbox för rymdvädersrutan (t.ex. klick på `?` eller högerklick på rymdväderstiteln → `HELP_CTX_SPACE_WEATHER`) samt kortkommando/menyval.
- [ ] Koppla `run_help_modal_context()` i `src/stats_view.c`, `src/settings.c`, `src/rig_settings.c`, `src/theme_editor.c` och `src/file_dialog.c`.
- [ ] Verifiera med enhetstester att varje `HelpContext` mappar till ett giltigt flikindex (`0 <= tab < NUM_HELP_TOPICS`) och uppdatera manual/man-sida.

---

## 3.5 Individuella operatörsprofiler

**SYNOPS:** Operatörssignalen (`OPERATOR`) är införd. Kvar är att varje operatör ska kunna ha egna personliga inställningar ovanpå den gemensamma stationen.

Konfigurationen delas i två lager:
- **Stationslager (`~/.ueilogg/station.conf` – delat för datorn/klubben):** `CALL`, `QTH`, `GRIDSQUARE`, `CQ_ZONE`, `ITU_ZONE`, `STATE`, `DISTRICT`, `COUNTY`, `CLUB`, `RIG_*`, `CLUSTER_HOST/PORT`, `NET_SYNC_*`, klubbens `QRZ_*`, databasval.
- **Operatörslager (`~/.ueilogg/operators/<CALL>.conf` – personlig överlagring):** `THEME`, `CUSTOM_THEME`, `AUTO_RST_59`, `SHOW_STATS`, `SHOW_SMETER`, `SHOW_SPACE_WEATHER`, `SHOW_NOTES`, `SHOW_CLUSTER`, `CLUSTER_BAND_FILTER`, `MOUSE_ENABLED`, `FILTER_LOG`, samt personligt `NAME`/`EMAIL`.
- [ ] Vid operatörsbyte (`Ctrl+P`) laddas operatörens profilfil automatiskt ovanpå stationsinställningarna (om den finns) och applicerar färgtema och UI-inställningar direkt live.

---

## 3.6 Kvar från Multi-op och ringläge

Multi-op LAN-synken (P2P-mesh, protokoll v1), ringläget (`Ctrl+G`) och delat DX-kluster över LAN är införda. Klusterdelningen stannar på protokollversion 1. Beteendet står i `manual/manual.tex` och den normativa texten i `manual/protocol.tex`, avsnittet *Delat DX-kluster*. Kvar:

- [ ] **Per-band-löpnummer (`SERIAL_SCOPE = GLOBAL | PER_BAND`):** Stöd i `.contest`-regelfiler och koordinatorn för separata nummerserier per band (krävs i t.ex. CQ WPX M/2 & M/M, tillåtet i SAC Multi-Op). `BAND=` skickas redan i `SERIAL_REQ`.
- [ ] **WAN-synk:** HTTP/3 / QUIC passar inte det lokala P2P-meshet. Vid behov senare: WireGuard/Tailscale, eller lättviktig symmetrisk kryptering (ChaCha20-Poly1305) ovanpå befintligt TCP v1.
- [ ] **Ringläge och inkommande LAN-QSO:** Ett QSO som anländer över LAN medan ringläget är på får ett nytt lokalt `id` och visas. Hur den kanten ska bete sig är inte avgjord.

---

# 4. Kodstruktur, stil och dokumentation

Inventering 2026-04-18. Redan utbrutet som förebild: `tui_theme`/`tui_meter`/`tui_contest`,
`settings_store`/`settings_exchange`/`file_dialog`, `net_sync_proto`, `rig_settings`.
Lived stil är nära Linux kernel C (tabbar, `{` på egen rad för funktioner, `snake_case`,
PascalCase-typer). Dokumentation är doxygen (`@brief`/`@param`, svenska) — behåll det,
konvertera inte till kerneldoc.

**Inriktning:** fasvis. Fas 1 först. Konservativa namnbyten (static/interna + uppenbart
historiska publika namn). Ingen storbang av `main()`-loopen i fas 1. `make check` efter
varje utbrytning. Föredra ett publikt `foo.h` med sektionsbanners + `foo_bar.c`-hjälpare
(som `net_sync`/`settings`), inte många små publika headers om det inte behövs för include-isolering.

## 4.1 Principer

- [ ] Tab-indent, kernel-brace-stil, radlängd helst ≤100.
- [ ] Nya/ändrade publika funktioner får doxygen i `.h`; `.c` får kort `@brief` när det tillför något (undvik drift mellan .h och .c).
- [ ] `draw_*` = måla, `run_*` = modal/loop, `tui_*` / `rig_cat_*` / `net_sync_*` = infrastruktur.
- [ ] Buggfixar (kapitel 2) har alltid företräde framför denna sektion.

## 4.2 Fas 1 — högst värde, lägst risk

### main.c (~3800; ~25 hjälpfunktioner + jätteloop)

- [x] Flytta `#include` så att de kommer före första funktionen.
- [x] Bryt ut `ring_mode.c` / `ring_mode.h`: `ring_mode_clear`/`arm`/`note_db_switch` + `s_ring_*`.
- [x] Bryt ut `rig_form.c` / `rig_form.h`: QSY/poll/on-air (`rig_form_issue_qsy`, `rig_qsy_from_form`,
      `poll_rig_cat_updates`, `publish_on_air_status`).
- [x] Flytta `utf8_overwrite_char_at` och `utc_epoch_ms` till `util`.
- [ ] Överväg `contest_*`-sessionhjälpare till `contest.c` eller `contest_session.c`
      (`find_and_load_contest_by_id`, `contest_step_field`, `contest_prepare_new_entry`,
      `contest_call_should_reserve_nr`, `contest_commit_field_on_leave` med QSY-hook).
- [x] Fyll saknade `@brief` på ring/reload/QSY-hjälpare; rätta felkopplad kommentar ovanför `s_ring_ids`.

*Senare (inte fas 1):* extrahera fokusblock ur `main()` till t.ex. `main_input_log.c`,
`main_input_form.c`, `main_input_contest.c`, `main_input_global.c` bakom delad kontext —
när 2–3 hjälpmoduler redan är ute.

### tui.c (~3800)

- [x] `tui_keybar.c` — keybar build/layout/draw.
- [x] `tui_modal.c` — progress/delete/checksum/operator/net-sync-status-modaler.
- [x] `tui_display.c` — `display_highlight_*`, peer-inset, `get_avail_log_rows_display`.
- [x] `tui_log_view.c` — kolumnlayout, `build_filtered_indices`, ring-TUI-state.
- [x] `tui_form.c` — fältwidgets, banddropdown, sökfält, `reset_qso_form` / field-nav.
- [ ] Valfritt: `tui_cluster.c`, `tui_chrome.c` (topbar/stats/rymväder).
- [x] Kvar i `tui.c`: init/cleanup, poll/mus, `draw_box_with_title`, `draw_main_screen`, layoutlim (~1570 rader).
- [x] Rätta doxygen-drift: felkopplade briefs, `CONFIRM_YES`, field-intervall, `display_highlight_*`.

### util.c (~1900)

- [x] `util_path.c` — appdatakatalog, seed DXCC/contests, `resolve_db_path`.
- [x] `util_freq.c` — frekvens/band parse/normalize/display.
- [ ] Ev. `util_utf8.c` / `util_time.c` om path+freq inte räcker.
- [ ] Överväg `curl_util.h` så att `util.h` inte drar in libcurl överallt.
- [ ] `adif_extract_field_value` närmare ADIF (`logg` / exchange) när ADIF rörs ändå.

### Små stil-/API-puts (fas 1, konservativt)

- [x] Byt bort historiskt `_ex` där inget syskon finns (`get_avail_log_rows_ex` → `get_avail_log_rows`).
- [x] Tema: `apply_color_theme` / `set_custom_theme` → `tui_apply_color_theme` / `tui_set_custom_theme`.
- [x] Föråldrad `tui_poll_get_wch_keybar` fanns redan inte kvar.

## 4.3 Fas 2 — när fas 1 sitter

### settings.c (~2700 UI kvar)

- [x] `settings_ui.c` — fältenum, draw, tema-dropdown, export-dialog-UI.
- [x] `settings_contest_ui.c` — contest-setup + Cabrillo-export-modaler.
- [x] `settings_net_ui.c` — `run_net_sync_settings_modal`.
- [x] Kvar i `settings.c`: `run_settings_modal`, save/apply, DB-byte, zonifyllnad (~875 rader).
- [ ] Ev. dela `settings.h` i store/exchange-sektioner eller egna headers.

### rig_cat.c (~3000)

- [x] Först rena hjälpmoduler (inte tråden): `rig_cat_smeter.c`, `rig_cat_mode.c`,
      `rig_cat_debug.c`, `rig_cat_lock.c`, `rig_cat_hamlib.c` (+ `rig_cat_internal.h`).
- [x] Kvar i `rig_cat.c`: tråd + start/stop/snapshot/QSY (~1494; tråden själv ~790).
- [ ] Harmoniera `rig_config_*` vs `rig_cat_*` där det är förvirrande; dokumentera lock-API i `.c` eller lita konsekvent på `.h`.

### net_sync.c (~2400)

- [x] Privat `net_sync_internal.h` för `NetSyncNode` / `PeerConn`.
- [x] `net_sync_handlers.c` — `handle_peer_line_locked`.
- [x] `net_sync_peer.c` — kö/dial/UDP/beacon (+ bind-addr).
- [x] `net_sync_coord.c` — koordinator + STX.
- [x] Flytta `net_sync_resolve_bind_addr` ut ur proto till `net_sync_peer.c`.
- [ ] Bestäm policy: doxygen endast i `.h` (nuvarande) eller spegla korta briefs i `.c` som övriga moduler.

### logg.c (~1300)

- [x] `logg_adif.c` — ADIF read/write + `assign_adif_field`.
- [x] `logg_lookup.c` — call-lookup-stegen (log → QRZ auto → manual).
- [x] Dokumentera lookup-ordningen på ett ställe (`logg_lookup.c`-header).

## 4.4 Fas 3 — main-loopen

- [x] Tunn delad kontext: `AppLoopCtx` i `main_loop.h` (pekare in i `main()`-lokaler).
- [x] Bryt ut: mushantering, globala tangenter, `FOCUS_CLUSTER`, `FOCUS_LOG`, `FOCUS_INPUT` (DX), contest 3-facksflöde
      (`main_input_mouse/global/cluster/log/form/contest.c`). `main.c` ~1094 rader (init/poll/draw/dispatch/shutdown).
- [ ] Ev. bryta ut poll/redraw och idle-lookup ytterligare om `main()` växer igen.

## 4.5 Förbättringsförslag (backlog, ej måste i fas 1)

- [ ] Konvergera ADIF-vägarna `load_qsos_from_adif` (`logg`) och `import_qsos_from_memory` (`settings_exchange`) bakom en parser.
- [ ] Data-drivna temtabeller i `tui_theme.c` i stället för jätte-`apply_color_theme` (kopplar till 3.2).
- [ ] Sektionsbanners i stora `.c`-filer i samma stil som `net_sync.c`.
- [ ] Aggressiv prefixharmonisering av alla `draw_*`/`get_*` under `tui_*` — bara om vi medvetet tar API-svepet.


