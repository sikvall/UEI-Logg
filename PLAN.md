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

- [ ] **QRZ-synk av ohanterade skriver om revisionen på hela den hanterade loggen.**
  `sync_unhandled_qsos_to_qrz` i `src/settings_exchange.c` laddar bara upp rader med `handled == 0`. När minst en lyckas går den sedan igenom *alla* rader som är hanterade i minnet och anropar `db_set_handled` och, om LOGID finns, `db_set_qrz_logid`. Båda höjer `sync_rev`, byter `sync_origin` och sätter ny tidsstämpel (`src/db.c`, `db_set_handled` / `db_set_qrz_logid`). En synk av ett enda nytt QSO kan alltså skriva om revisionen på tusentals oförändrade rader. Inget broadcast görs. Vid nästa inventering vinner de orörda kopiorna över en granne som hunnit redigera samma QSO, eftersom den lokala revisionen nu är högre.

## 2.2 Prio 1 - Viktiga att de löses inom kort

- [ ] **QRZ-status och hanterad-flagga lämnar inte noden på flera vägar.**
  Enskild uppladdning via `log_qso_to_qrz` (`src/main.c`) läser tillbaka raden och broadcastar. Det gör inte Ctrl+L på markerade rader (`src/main.c`, samma fil, grenen med `m_cnt > 0`), inte ADIF-export som sätter `handled = 1` (`export_qsos_adif` i `src/settings_exchange.c`) och inte backfill av `qrz_logid` vid import när inga nya rader tillkom. SQLite-revisionen höjs, minnets `sync_rev` ligger kvar. F8 räknar sedan tombstonens revision från minnet (`sync_rev + 1`) innan `db_delete_qso` höjer databasens värde. Grannen kan avslå raderingen. En annan nod med autoläge av ser raden som ohanterad och laddar upp den till QRZ en gång till.

- [ ] **Tömning, import och dubblettrensning raderar på riktigt i stället för att lämna gravstenar.**
  `clear_log_book` anropar `db_clear_all_qsos`, som gör `DELETE FROM qsos` och inte skickar `QSO_DELETE`. `import_qsos_from_memory` ersätter hela tabellen via `db_replace_all_qsos` när minst en rad är ny, och broadcastar inte de nya raderna. `db_deduplicate_qsos` körs vid varje `db_open` och hårdraderar dubbletter. Gravstenarna försvinner ur inventeringen. Grannen, som fortfarande har raden, blir tillfrågad vid nästa `SYNC_INV` och QSO:t kommer tillbaka.

- [ ] **En redigering som pågår kan skriva över en nyare synkad revision.**
  Inkommande LAN-rad laddar om logglistan men rör inte formuläret (`src/main.c`, kommentaren vid matchning på `edit_uuid`). `db_update_qso` sätter revisionen till formulärets `sync_rev + 1`, inte till max av databas och formulär. Har grannen hunnit till en högre revision blir den lokala sparningen lägre, broadcasten underkänns, och nästa inventering skriver tillbaka grannens version. Den lokala ändringen försvinner.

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

## 3.5 Operatörssignal (`OPERATOR`) och framtida operatörsprofiler

**SYNOPS:** Gör det möjligt att skilja på **stationssignal** (`STATION_CALLSIGN`, t.ex. klubbsignalen `SK5AA`) och **operatörssignal** (`OPERATOR`, t.ex. `SM5UEI`). När flera operatörer turas om vid samma dator – t.ex. på en radioklubb eller under en contest – ska man blixtsnabbt kunna byta aktiv operatör så att **varje loggat QSO alltid får rätt operatörssignal**, utan att röra klubbens huvudsignal. Arkitekturen förbereds samtidigt för att respektive operatör i ett senare steg ska kunna ha egna personliga inställningar i programmet.

### 3.5.1 Nulägesanalys
- Idag finns bara `st->call` i `StationSettings` (`src/qsolog.h:228`).
- Både ADIF-export (`src/logg.c:383-384`) och QRZ-direktloggning (`src/qrz.c:942-943`) skriver idag både `STATION_CALLSIGN` och `OPERATOR` från `st->call`.
- `QSO`-structen och SQLite-tabellen `qsos` (`src/db.c`) saknar kolumnen `operator`.
- Cabrillo-dialogen (`src/settings.c:1438, 1601`) har fältet `OPERATORS:`, men operatörerna måste skrivas in manuellt.

### 3.5.2 Datamodell, SQLite och inställningar
- [x] **`QSO` (`src/qsolog.h`):** Lade till `char operator_call[32];` samt inline-hjälparen `station_effective_operator()`.
- [x] **SQLite (`src/db.c`):** Bakåtkompatibel migrering i `db_open()` (`ALTER TABLE qsos ADD COLUMN operator TEXT DEFAULT '';` + `idx_qsos_operator`), samt stöd i `db_load_all_qsos`/`db_insert_qso`/`db_update_qso`. Nytt QSO får aktiv operatör; redigering bevarar befintlig `operator_call`.
- [x] **`StationSettings` (`src/qsolog.h`, `src/settings.c`):** Nytt fält `char operator_call[32];` och nyckel `OPERATOR_CALL=` i `station.conf` (versaler; rensas automatiskt när den matchar `CALL` så `OP` alltid följer stationens anropssignal om ingen annan OP satts via kommandot). Hjälpfunktionen `qso_effective_operator()` ser till att äldre QSO utan lagrad `operator_call` alltid faller tillbaka på `CALL` (inte en senare tillfälligt bytt `OP`) i tabell, export, redigering, statistik, Cabrillo och LAN-synk.

### 3.5.3 Gränssnitt: QSO-tabell, topplist och snabbt operatörsbyte
- [x] **Egen `OP`-kolumn i QSO-tabellen (`src/tui.c`):** Responsiv `OP`-kolumn (8 tecken) i både DX- och Contest-läge som döljs automatiskt på smalare terminaler.
- [x] **Topplist (`src/tui.c`):** Visar `CALL (OP: XXX)` med klick-hitbox (`HIT_OP_INDICATOR`) när aktiv operatör skiljer sig från stationssignalen.
- [x] **Snabbyte av operatör (`Ctrl+P`, klick på signal/`OP:` i topplisten, samt `OP <signal>` / `OP` i både DX- och Contest-inmatningsfältet):** Modal `run_operator_switch_modal()` med lista över tidigare operatörer i loggen + fri inmatning (`Ctrl+O` behölls som alias för `F4`). Ensamt `OP` återställer aktiv operatör till stationssignalen (`CALL`).

### 3.5.4 Export, QRZ och statistik
- [x] **ADIF (`src/logg.c`):** Exporterar `STATION_CALLSIGN` och `OPERATOR` separat; läser in `<OPERATOR:N>` vid ADIF-import.
- [x] **Cabrillo 3.0 (`src/settings.c`):** `cabrillo_meta_apply_log_operators()` samlar unika `operator_call` till `OPERATORS:` och föreslår `MULTI-OP` vid > 1 unik operatör.
- [x] **CSV & QRZ (`src/settings.c`, `src/qrz.c`):** Kolumnen `Operatör` tillagd i CSV-export; `qrz_format_adif_record()` skickar `qso->operator_call` som `OPERATOR`.
- [x] **Statistik (`src/stats_view.c`):** Visar fördelning av antal QSO per operatör (`QSO per operatör (OP)`) i statistikvyn (`Ctrl+A`).

### 3.5.5 Framtida utbyggnad: Individuella operatörsprofiler (Fas 2)
För att varje operatör senare ska kunna ha sina egna inställningar delas konfigurationen i två lager:
- **Stationslager (`~/.ueilogg/station.conf` – delat för datorn/klubben):** `CALL`, `QTH`, `GRIDSQUARE`, `CQ_ZONE`, `ITU_ZONE`, `STATE`, `DISTRICT`, `COUNTY`, `CLUB`, `RIG_*`, `CLUSTER_HOST/PORT`, `NET_SYNC_*`, klubbens `QRZ_*`, databasval.
- **Operatörslager (`~/.ueilogg/operators/<CALL>.conf` – personlig överlagring/overlay):** `THEME`, `CUSTOM_THEME`, `AUTO_RST_59`, `SHOW_STATS`, `SHOW_SMETER`, `SHOW_SPACE_WEATHER`, `SHOW_NOTES`, `SHOW_CLUSTER`, `CLUSTER_BAND_FILTER`, `MOUSE_ENABLED`, `FILTER_LOG`, samt personligt `NAME`/`EMAIL`.
- [ ] Vid operatörsbyte (`Ctrl+O`) laddas operatörens profilfil automatiskt ovanpå stationsinställningarna (om den finns) och applicerar färgtema och UI-inställningar direkt live.

---

## 3.6 Nätverkssynkronisering – Multi-op LAN-synk (Peer-to-Peer över TCP/IP)

**SYNOPS:** Gör det möjligt att på ett lokalt nätverk (t.ex. en radioklubb eller ett Multi-op-contestläger) koppla ihop flera UEI-Logg-instanser som **jämlika peers (P2P-mesh)** utan Single Point of Failure. Varje dator annonserar sig automatiskt var 30:e sekund via UDP-broadcast, kopplar ihop sig med alla matchande peers över TCP/IP och synkar loggarna fullständigt åt båda håll **utan att några QSO tappas**. Varje nytt QSO syns omedelbart hos alla anslutna datorer – alltid med rätt operatörssignal (`OPERATOR`). För centrala tävlingslöpnummer (`STX`) utses automatiskt en **löpnummer-koordinator** bland aktiva peers med sömlös **automatisk failover** om koordinatorn (eller vilken nod som helst) försvinner.

### 3.6.1 Arkitekturval: P2P-mesh (UDP-broadcast + TCP/IP) med automatisk koordinator
Tre arkitekturer jämfördes: (1) enbart blind UDP-broadcast, (2) fast Master/Klient, och (3) **P2P-mesh med automatisk löpnummer-koordinator**.

| Egenskap | Enbart blind UDP-broadcast | Fast Master/Klient | **Vald: P2P-mesh + auto-koordinator** |
| :--- | :--- | :--- | :--- |
| **Automatisk upptäckt på LAN** | Ja (UDP-broadcast var 30 s) | Ja (UDP-broadcast var 30 s) | **Ja** (UDP-broadcast var 30 s + `DISCOVER`) |
| **Tål att valfri nod försvinner** | Ja, men tappar paket | Nej om Master försvinner | **Ja – 0 avbrott för QSO-synk** |
| **Garanterad leverans (Wi-Fi/RF)** | Nej (tyst QSO-förlust) | Ja (TCP) | **Ja (TCP med kvittens)** |
| **Full loggsynk vid hopkoppling** | Nej | Ja | **Ja – tvåvägs union på `sync_uuid`** |
| **Centrala löpnummer (`STX`)** | Nej (krockrisk) | Ja (via Master) | **Ja – via auto-vald koordinator + failover** |
| **Konfiguration** | Enkel | Rollval + larm vid 2 mastrar | **Enkel: bara På/Av (+ valfri prio)** |

**Slutsats:** På ett lokalt nätverk med typiskt 2–16 datorer är full TCP-mesh helt trivialt för en enda `poll()`-tråd i C. **UDP-broadcast var 30:e sekund** används enbart för noll-konfigurerad upptäckt, medan **TCP/IP** sköter garanterad QSO-synk, anti-entropy catch-up och centrala löpnummer.

### 3.6.2 Datamodell: Globalt unika QSO-ID:n, tombstones & revisionshistorik
Eftersom SQLite `AUTOINCREMENT id` är lokalt per dator införs fyra bakåtkompatibla kolumner i `qsos` (`ALTER TABLE` i `db_open()`):
- `sync_uuid TEXT UNIQUE`: Globalt unikt ID per QSO (32 hex-tecken UUIDv4 via `getrandom()`/`/dev/urandom`). Backfillas automatiskt för befintliga QSO:n när LAN-synk aktiveras.
- `sync_rev INTEGER DEFAULT 1`: Monotont ökande revisionsnummer vid varje redigering (för deterministisk konfliktupplösning: högsta `sync_rev`, tie-break på `updated_ms`, sedan lägst `origin_node`).
- `sync_deleted INTEGER DEFAULT 0`: Tombstone (soft-delete) så att raderingar synkas även till noder som varit offline och inte återuppstår vid återanslutning. `db_load_all()` filtrerar `WHERE sync_deleted = 0`.
- `sync_origin TEXT DEFAULT ''`: `node_id` för den nod som skapade/senast ändrade posten (används för loop-skydd och tie-break).

Metadata i `contest_meta`:
- `net_node_id`: Stabilt slump-ID (16 hex) för denna installation (skapas en gång).
- `net_sync_prio`: Valfri koordinatorprioritet (`0` = normal, `1` = föredragen koordinator, t.ex. klubbens huvuddator).

### 3.6.3 Automatisk upptäckt (UDP-broadcast var 30:e sekund) & P2P-ihopkoppling
- **Inställning (`F12` → `Tävlingsinställningar` → `Multi-op LAN`):** Enkel på/av-växling (`NET_SYNC_ENABLED=0|1`), valfri koordinatorprioritet (`NET_SYNC_PRIO`), separat UDP-port (`NET_SYNC_PORT`, default `17373`), separat TCP-lyssnarport (`NET_SYNC_TCP_PORT`, default `17374`), lokal NIC/IPv4-bindning (`NET_SYNC_BIND`, t.ex. `eth0`, `192.168.1.10`, `lo` eller tomt för alla), valfri manuell peer-lista (`NET_SYNC_PEERS` för routade nät/VPN) och valfri delad PIN (`NET_SYNC_PIN`, ömsesidig HMAC-SHA256).
- **Portar:** Alla noder lyssnar på UDP-porten (`SO_REUSEADDR` + `SO_REUSEPORT`) och binder egen TCP-lyssnarport (med automatisk fallback till ledig port om upptagen — faktisk TCP-port annonseras alltid i UDP-beacon!).
- **Periodisk broadcast:**
  - Varje nod skickar en UDP-beacon var **30:e sekund** till `255.255.255.255`, `127.255.255.255` (lokala instanser) samt till varje aktivt IPv4-gränssnitts riktade broadcast-adress via `getifaddrs()` (eller enbart vald NIC:s broadcast när `NET_SYNC_BIND` är satt).
  - Vid uppstart skickas direkt `UEILOGG_DISCOVER` + `UEILOGG_BEACON` (upprepas efter 2 s och 5 s) så att övriga noder svarar omedelbart med broadcast-beacon.
  - Format (ren ASCII, max 512 byte):
    `UEILOGG_BEACON V=1 APP=<version> NODE=<id> PRIO=<0|1> CALL=<station> LOG=<db_namn> TCP=<port> COUNT=<qso_cnt> AUTH=<0|1>`
- **Deterministisk ihopkoppling (inga dubbla TCP-anslutningar):**
  - En nod ignorerar egna beacons (`NODE == my_node_id`) och matchar automatiskt på **`LOG` (databasens filnamnsstam)** samt eventuell **delad PIN (`NET_SYNC_PIN`)** — oberoende av lokal huvudsignal (`CALL`).
  - Peerns IP hämtas direkt från `recvfrom()`.
  - För att undvika att Nod A och Nod B samtidigt öppnar varsin TCP-anslutning mot varandra initierar alltid noden med **lägst `node_id`** (lexikografiskt) utgående TCP-anslutning till den andra noden (och om en krock ändå inträffar eller en omstartad nod ansluter innan gammal socket timat ut ersätts den inaktiva sessionen deterministiskt).

### 3.6.4 TCP-synkprotokoll, tvåvägs anti-entropy & automatisk löpnummer-koordinator
Radbaserat UTF-8-protokoll över TCP (`\n`-terminerat, tab-separerade `NYCKEL=VÄRDE`-fält med enkel escaping av `\t`, `\n`, `\r`, `\\`, icke-blockerande `O_NONBLOCK`, `TCP_NODELAY` och `MSG_NOSIGNAL`):

1. **Handshake (`HELLO` ↔ `HELLO_ACK`):**
   - Båda sidor utbyter `PROTO=1`, `APP=<APP_VERSION>`, `CAPS=<valfria kapabiliteter>`, `NODE`, `PRIO`, `CALL`, `OP` (aktiv operatör), `LOG`, aktiv `CONTEST` (varnar om två peers kör olika contest-regler) samt valfri HMAC-autentisering (`NET_SYNC_PIN`).
   - Vid oförenlig protokollversion svaras `HELLO_ACK OK=0 ERR=PROTO_MISMATCH PEER_PROTO=<n> PEER_APP=<ver>`.
2. **Fullständig tvåvägssynk vid hopkoppling/återanslutning (anti-entropy – inga QSO tappas):**
   - Direkt efter `HELLO_ACK` skickar båda sidor ett kompakt inventeringsmeddelande (`SYNC_INV`) med `(sync_uuid, sync_rev)` (eller blockhashar vid stora loggar) för sina kända poster.
   - Respektive sida jämför mot sin lokala databas och begär (`SYNC_GET`) enbart de QSO:n som saknas eller har högre `sync_rev` hos peern, varpå peern svarar med `QSO_UPSERT` / `QSO_DELETE` och avslutar med `SYNC_DONE`.
   - Resultatet är **100 % garanterad konvergens (union på `sync_uuid`)**: oavsett vilken dator som varit offline, kraschat eller startat sent får samtliga noder exakt samma kompletta logg utan att ett enda QSO någonsin tappas.
3. **Realtidssynk av nya, redigerade och raderade QSO:n:**
   - Nytt eller redigerat QSO på valfri nod → skickas omedelbart som `QSO_UPSERT` (inkl. `UUID`, `REV`, `DEL`, `ORIGIN`, `OP`, `QRZ_LOGID` och samtliga QSO-fält) till **alla** anslutna peers, som uppdaterar sin databas och ritar om loggtabellen direkt.
   - Radering → `QSO_DELETE` (tombstone `sync_deleted=1`) som sprids likadant.
   - Loop-skydd: mottagna QSO:n med oförändrad `(sync_uuid, sync_rev)` ignoreras direkt (idempotent).  
4. **Automatisk löpnummer-koordinator & failover (`STX` i Contest-läge):**
   - **Deterministiskt val utan extra trafik:** Varje nod känner till sin egen `(PRIO, NODE)` och alla anslutna peers `(PRIO, NODE)`. Den online-nod som har **högst `PRIO`** (och vid lika `PRIO`, **lägst `NODE`**) är automatiskt aktiv **löpnummer-koordinator**.
   - **Löpnummerutdelning:** När en nod i Contest-läge ska logga ett QSO skickar den `SERIAL_REQ BAND=<band> UUID=<pending_uuid>` till den aktiva koordinatorn, som atomärt räknar upp räknaren och svarar `SERIAL_GRANT STX=<nr>` (< 5 ms på LAN).
   - **Automatisk failover om koordinatorn försvinner:** Keepalive (`PING`/`PONG`) körs var 5:e sekund; om koordinatorn inte svarar inom ~10–12 s (eller TCP-kopplingen bryts) tas den bort ur aktiva peers. Alla kvarvarande noder räknar omedelbart fram **samma nya koordinator** (nästa nod i `(PRIO, NODE)`-ordningen), som initierar sin räknare från `max(alla kända STX i loggen) + 1` och fortsätter dela ut löpnummer sömlöst!
   - **Nätverksklyvning (switch-fel):** Om LAN:et delas i två isolerade halvor fortsätter båda halvorna logga med varsin koordinator. När switchen kommer tillbaka gör P2P-synken union på `sync_uuid` så inga QSO tappas, och eventuella dubblett-`STX` som uppstod under klyvningen flaggas tydligt i statusraden.
5. **Keepalive & automatisk återanslutning:** `PING`/`PONG` var 5:e sekund, timeout efter ~12 s, och automatisk återanslutning så fort noden hörs igen via UDP-beacon eller manuell peer-lista.

### 3.6.5 Protokollversionering & bakåtkompatibilitet
För att flera datorer på en klubb eller tävling alltid ska kunna kopplas ihop utan versionsstrul – även om olika datorer kör olika patchnivåer – gäller följande strikta kontrakt för nätverkskoden:
- **Separat protokollversion (`NET_SYNC_PROTO_VERSION`):** Protokollversionen är en egen heltalskonstant i `src/net_sync.h` (startar på `1`), helt frikopplad från applikationens `APP_VERSION` i `src/version.h`. `APP=<version>` skickas bara som läsbar information till nätverksstatusmodalen/loggar och används **aldrig** för kompatibilitetsbeslut.
- **Ingen brytning mellan patchnivåer eller i onödan:**
  - **Patchnivåer (`x.y.Z`) får aldrig införa inkompatibla ändringar** i UDP-beacon eller TCP-protokollet (`v1.6.0` och `v1.6.5` ska alltid fungera sömlöst ihop).
  - **Även minor-releaser (`x.Y.0`) ska behålla samma `PROTO`-version** genom rent additiva utökningar.
  - Befintliga meddelandetyper, nyckelnamn och deras semantik är **frysta** inom samma `PROTO`-version (får aldrig byta namn, typ eller betydelse).
- **Framåt- och bakåtkompatibel parsning:**
  - Okända `NYCKEL=VÄRDE`-fält i ett meddelande ignoreras tyst (avvisar aldrig meddelandet).
  - Utelämnade nya/valfria fält får alltid deterministiska standardvärden.
  - Okända icke-kritiska meddelandetyper loggas på debugnivå och ignoreras utan att koppla ned TCP-sessionen.
- **Kapabilitetsförhandling (`CAPS=`):** Nya frivilliga funktioner (t.ex. `peer_status`, `band_lock`, `chat`) annonseras som kommaseparerade nyckelord i `HELLO`/`HELLO_ACK` och aktiveras endast när *båda* sidor annonserar stöd – utan att höja `PROTO`.
- **Tydlig felhantering om `PROTO` någon gång måste höjas (sista utväg):**
  - Eftersom UDP-beacon alltid innehåller `V=<proto>` undviker noder att loop-ansluta mot en inkompatibel peer och visar i stället en tydlig varning i statusraden (t.ex. *"Inkompatibel peer på <IP>: protokoll v2 (UEI-Logg v2.0.0), denna nod kör v1"*).
  - Samma kontroll sker vid TCP-handskakning (`HELLO_ACK OK=0 ERR=PROTO_MISMATCH PEER_PROTO=<n> PEER_APP=<ver>`).
- **Frysta kompatibilitetstester ("gyllene v1-vektorer"):** I `tests/test_main.c` sparas frysta exempelsträngar för protokoll v1 (`BEACON`, `HELLO`, `HELLO_ACK`, `SYNC_INV`, `QSO_UPSERT`, `QSO_DELETE`, `SERIAL_REQ/GRANT`) – inkl. tester med extra okända nycklar och saknade valfria nycklar – så att `make test` omedelbart fångar varje oavsiktlig ändring som bryter bakåtkompatibiliteten.
- Protokollet ska beskrivas i manualen (och i headerfilen som hör till det) så noga att det kan enkelt återskapas. Här ska beteenden, portnummer, exakt hur de olika kommunikationstyperna som finns beskrivas och för vilken version och det ska hållas uppdaterat vid varje ändring.
- Vid eventuell inkompatibilitet ska information om detta visas på de klienter som försöker ansluta till någon av de andra att det inte kommer fungera. Den ska då inte göra vidare försök att ansluta annat än om den startas om.

### 3.6.6 Trådmodell, SQLite-säkerhet & integration i UEI-Logg
- [x] **Ny modul `src/net_sync.h` / `src/net_sync.c`:** En enda bakgrundstråd (`net_sync_thread_fn`) med `poll()` över UDP-socket, lokal TCP-lyssnare, anslutna peer-sockets (max 32) och `wakeup_pipe[2]`, plus självständig HMAC-SHA256 och komplett v1-protokollspecifikation i `src/net_sync.h`.
- [x] **Strikt SQLite-trådsäkerhet:** `s_db` skrivs uteslutande från huvudtråden via `net_sync_pop_event()` i `src/main.c`; bakgrundstråden använder separat `SQLITE_OPEN_READONLY`-anslutning i WAL-läge för `SYNC_INV`/`SYNC_GET`.
- [x] **Skydd av användarens UI-tillstånd:** Vid inkommande fjärr-QSO förblir `current_qso` orörd och pågående `editing_index` återställs via stabilt `sync_uuid`; loggtabell, statistikcache och `contest.next_nr` uppdateras direkt.
- [x] **QRZ-dubblettskydd:** Synkade QSO:n från nätverket triggar aldrig automatisk QRZ-uppladdning på mottagande noder (`qrz_logid` synkas med i `QSO_UPSERT`).
- [x] **Topplist, nätverksstatus & Tävlingsinställningar (`src/tui.c`, `src/settings.c`):** Klickbar topplistindikator `● LAN (N)` (+ `*` för koordinator), live statusmodal med peers/`OP`/`APP`/IP/band/bind-adress/koordinator, samt egen sektion **Tävlingsinställningar** i `F12` med `Tävling/Contest` och `Multi-op LAN` (inkl. separat `NET_SYNC_PORT` [UDP], `NET_SYNC_TCP_PORT` [TCP], `NET_SYNC_BIND` [NIC/IPv4], `NET_SYNC_PRIO`, `NET_SYNC_PEERS` och `NET_SYNC_PIN`).

### 3.6.7 Genomförandefaser & verifiering
- [x] **Fas 1 (Förutsättning):** Implementerade Avsnitt 3.5 (Operatörssignal `OPERATOR`) inkl. SQLite-migrering, `OPERATOR_CALL` i `station.conf`, responsiv `OP`-kolumn, topplist + `Ctrl+P`-modal, `OP <signal>` i Contest-läge, ADIF/CSV/QRZ/Cabrillo samt operatörsstatistik (221/221 tester godkända).
- [x] **Fas 2 (Databas & protokollkärna):** Lade till `sync_uuid`, `sync_rev`, `sync_deleted`, `sync_updated_ms`, `sync_origin` (inkl. partiellt `UNIQUE INDEX`, backfill, tombstones och deterministisk konfliktupplösning i `src/db.c`) samt komplett v1-protokollkärna + HMAC-SHA256 i `src/net_sync.{h,c}`.
- [x] **Fas 3 (UDP-discovery + P2P TCP-mesh & anti-entropy):** Implementerade `NetSyncNode` med UDP-broadcast var 30:e s (`255.255.255.255` + `getifaddrs()`), uppstarts-`DISCOVER` (+0/2/5 s), deterministisk peer-ihopkoppling, manuell peer-lista, RO-SQLite tvåvägs anti-entropy (`SYNC_INV`/`SYNC_GET`/`QSO_UPSERT`/`QSO_DELETE`/`SYNC_DONE`), keepalive (`PING`/`PONG`), blockering av inkompatibla protokollversioner samt löpnummer-koordinator med failover.
- [x] **Fas 4 (Automatisk löpnummer-koordinator, failover, Tävlingsinställningar & UI):** Integrerade central `SERIAL_REQ`/`SERIAL_GRANT` i Contest-läge, topplistindikator (`● LAN (N)` + `*`), klickbar statusmodal, egen sektion **Tävlingsinställningar** i `F12` med UDP-/TCP-portar och NIC/IP-bindning (`NET_SYNC_PORT`, `NET_SYNC_TCP_PORT`, `NET_SYNC_BIND`, `NET_SYNC_PRIO`, `NET_SYNC_PEERS`, `NET_SYNC_PIN`) + förklarande hjälptext om PIN och databasnamn, samt fullständig dokumentation i `src/help.c`, `man/ueilogg.1` och `manual/manual.tex` (inkl. **Manuella peers** för multipla peers över VLAN/subnät och WSL2/NAT).
- [x] **Fas 5 (Automatiserade integrationstester i `tests/test_main.c`):** Samtliga 12 tester i avsnitt `[34]` samt 5 tester i `[33]` passerar (totalt **234/234 tester godkända** i `v1.6.0`): standard-OP = `CALL` (normalisering, äldre QSO, statistik, Cabrillo & ADIF-import), frysta v1-kompatibilitetsvektorer inkl. okända nycklar & RFC 4231 HMAC-SHA256, NIC/IP-bindningsupplösning (`lo`/`127.0.0.1`/`0.0.0.0`) & `station.conf`-roundtrip, konfliktupplösning + tombstones, dubblettskydd + kronologisk ordning (`db_deduplicate_qsos`), komplett 3-nods loopback-test (UDP-upptäckt, tvåvägs anti-entropy, realtidssynk inkl. `OP`/hanterad/radfärg med lokal `INS`-markering, centrala löpnummer `STX`, koordinator-failover, forcerad fullsynk av både nya och gamla QSO vid återanslutning, blockering + varning vid `V=99`), omstart av master med `bind_addr='lo'` och olika huvudsignaler + gemensam databas/PIN, samt QRZ-radering (`F8`) i Auto/Manuell.
- [ ] **Framtida övervägande (WAN-synk):** Utvärderade HTTP/3 / QUIC — ej lämpligt för lokalt P2P-mesh (tunga beroenden, löser inte NAT/broadcast). Vid framtida WAN-behov prioriteras WireGuard/Tailscale eller lättviktig symmetrisk kryptering (ChaCha20-Poly1305) ovanpå befintligt TCP v1-protokoll.

### 3.6.8 Löpnummerstrategi i Multi-op Contest (Research & väg framåt)
Research mot branschledande tävlingsprogram (**N1MM Logger+**, **DXLog.net**, **Win-Test**) samt loggranskningsregler för **CQ WPX**, **SAC** och **IARU/SSA** visar tre tydliga principer:
1. **Exakt matchning & inga dubbletter:** Det nummer som skickas i luften måste exakt stämma med det loggade numret i Cabrillo-filen, och samma löpnummer får aldrig ges till två olika stationer inom samma nummerserie.
2. **Luckor & lätt omkastad tidsordning är helt lagliga:** Tävlingskommittéer straffar inte enstaka hoppade nummer (*skipped numbers*) eller att två operatörer loggar `046` några sekunder före `045`. Man ska aldrig numrera om en Cabrillo-fil i efterhand.
3. **Dynamisk bokning vs permanent förbokning per klient:** Permanent förbokning per klient (där varje dator alltid håller ett eget nummer direkt från start) undviks eftersom en passiv dator annars kan sitta på t.ex. `003` i flera timmar och skicka `003` mitt bland `450`. Branschstandard (N1MM+ / DXLog) är istället **dynamisk bokning med skillnad på RUN och S&P**:
   - [x] **RUN-läge:** Löpnumret (`NR`) bokas och låses direkt hos koordinatorn på 2:a tecknet i anropssignalen (ej frekvens eller `OP`), samtidigt som `SERIAL_SYNC` omedelbart flyttar fram övriga passiva klienters förifyllda `Sänt`-meddelande.
   - [x] **S&P-läge:** Löpnumret bokas och låses först när operatören lämnar `Signal`-fältet (`Tab`/`Space`/klick till `Mott`/`Sänt`), så man kan skriva in signaler och kolla **DUPE** i S&P utan att boka nummer i onödan.
   - [x] **Återlämning vid rensning (`SERIAL_RELEASE` / `SERIAL_SYNC`):** Rensas ett bokat men ej loggat QSO (Backspace, `Esc`, VFO-wipe) rullar koordinatorn tillbaka numret till alla peers eller återanvänder det direkt till nästa bokning.
   - [ ] **Per-band-löpnummer (`SERIAL_SCOPE = GLOBAL | PER_BAND`):** Stöd i `.contest`-regelfiler och koordinatorn för separata nummerserier per band (krävs i t.ex. CQ WPX M/2 & M/M, tillåtet i SAC Multi-Op) — nyttjar `BAND=` som redan skickas i `SERIAL_REQ`.

---

## 3.7 Ringläge

**SYNOPS:** När man talar i en amatörradio-ring börjar man med en lista på stationer och vill sedan se det som körs under ringen, utan att den gamla loggen ligger i vägen. Ringläget är en sessionsvy som tillfälligt döljer loggrader som redan var hanterade när läget slogs på. Rader som var Ny (✗) blir kvar, och varje QSO som loggas därefter visas. Avstängning visar hela loggen igen. Inget raderas, och läget sparas varken i `station.conf` eller i SQLite.

### 3.7.1 Vyregel

Filtret får inte följa den levande `handled`-flaggan. QRZ auto och F5 sätter `handled = 1` direkt när ett QSO loggas eller markeras, och då skulle den nya raden försvinna ur ringen. I stället fryses en ögonblicksbild av de rader som redan var hanterade:

- Vid påslag sparas SQLite-`id` (`QSO.id`, radens rowid) för varje rad med `handled != 0`. Rader med `handled == 0` (Ny, ✗) tas inte med.
- `build_filtered_indices` i `src/tui.c` hoppar över de sparade id:na. Samma lista driver ritning i DX, contest och Display Mode samt piltangenter och sökning i `src/main.c`.
- En rad som loggas efter påslag får ett nytt `id` och visas, även när QRZ auto eller F5 sätter `handled = 1` direkt. En Ny rad som redan syntes fortsätter synas om den senare markeras hanterad.
- Avslag tömmer mängden. Alla rader kommer tillbaka.
- F3-sökningen gäller ovanpå ringfiltret. Markering och scroll nollställs till översta synliga raden vid på och av.

### 3.7.2 Tangent, status och hjälp

- [ ] **Ctrl+G** växlar läget, från formulär, logglista, DX-läge och contest-läge. Ctrl+R är redan RUN/S&P i contest-läge. Handlern läggs bland de globala tangenterna i `src/main.c`, bredvid `ch == 18`.
- [ ] Statusraden talar om att ringläget slogs på eller av.
- [ ] Topplisten i `draw_top_bar_ex` (`src/tui.c`) visar `RING` när läget är på, via ett nytt fält på `MainScreenView`.
- [ ] Hjälptexten i `src/help.c` får en rad under globala tangenter och en kort notis under logghantering. Räknaren `line_count` uppdateras.

### 3.7.3 Kod

- [ ] Sessionsmängden ägs i `src/main.c`.
- [ ] `src/tui.h` får `tui_set_ring_hidden(const int64_t *ids, int count)`. `build_filtered_indices` läser den. Anropsställena behöver inget nytt argument.
- [ ] Tom mängd betyder avstängt läge och samma resultat som i dag.

### 3.7.4 Vad som lämnas orört

Statistik, DUPE, export, QRZ och LAN-synk läser hela `log_list`. En station som körts före ringen kan alltså fortfarande ge DUPE. Det är avsiktligt: bara loggpanelen döljer rader.

- [ ] Byte av aktiv databas stänger ringläget, eftersom `id` är radens rowid i just den filen.
- En QSO som kommer in över LAN under ringen och får ett nytt lokalt `id` visas. Den kanten lämnas till en senare version.



