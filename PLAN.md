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

*(Resultat från genomgång av ändringarna 2026-12-12 – 2026-12-14, `4e88d93..HEAD`. Körning av hela testsviten under AddressSanitizer + UndefinedBehaviorSanitizer visade 0 minnesfel och 0 odefinierat beteende i egen kod; 8 rapporterade 16-bytesallokeringar i LeakSanitizer härrör inifrån `libhamlib.so` vid `rig_init`.)*

## 2.1 Prio 0 - Otroligt viktiga att lösa snabbt
*(Inga öppna Prio 0-buggar identifierade.)*

## 2.2 Prio 1 - Viktiga att de löses inom kort
- [ ] **`src/qrb.c:567, 578` – Osynkroniserat datarace på `g_qth_cache`:** `update_qso_qrb()` anropar `lookup_qth_cache()` utan `g_qth_mutex` samtidigt som geokodningstråden (`qrb_geo_worker_fn`) skriver till `g_qth_cache[]`. *Fix:* Lås `g_qth_mutex` runt `lookup_qth_cache()`.
- [ ] **`src/qrz.c:402` – `qrz_login_fetch_key()` returnerar `-1` vid `curl_easy_init()`-fel:** Anroparna (`src/qrz.c:640, 671`) tolkar `!= 0` som lyckad inloggning, anropar med tom nyckel och förgiftar `g_qrz_cache` med falska negativa träffar. *Fix:* Returnera `0` på rad 402.
- [ ] **`src/rig_cat.c:1840-1841` – Modellnamn nollställs direkt efter lyckad anslutning:** Felindenterade copy-paste-rader rensar `cached_model_id` och `cached_model_name` inne i `if (rig)`, så statusmeddelandet blir `"Ansluten ()"`. *Fix:* Ta bort raderna `1840-1841`.
- [ ] **`src/rig_settings.c:755, 873-882, 899, 948` – Fält 16–18 krockar med dialout-raden vid `LINES` 21–23:** Dialout-raden på `LINES - 3` skriver över fält 18 (och fält 17–18 klipps bort vid 21–22 rader), medan musklick ändå aktiverar det överskrivna fältet. *Fix:* Göm dialout-raden när `LINES < 24` (eller lägg till enkel rullning) och begränsa mus-hitboxen till `mev.y < LINES - 2`.
- [ ] **`src/settings.c:863-878, 928-954` – `ImportHash` missar dubbletter vid avvikande tidsformat eller tomt band:** `import_qso_hash()` hashar rå `time_utc` utan `normalize_time_adif()` och kräver exakt bandmatchning (regression mot `qso_is_duplicate()`). *Fix:* Normalisera `time_utc` i både hash och jämförelse samt använd samma band-/frekvensfallback som `qso_is_duplicate()`.

## 2.3 Prio 2 - Viktiga men kan vänta
- [ ] **`src/rig_cat.c:2082-2093, 2173-2185` – Tillfälligt `rig_get_ptt()`-fel under TX avbryter TX-läget direkt:** En enda CAT-timeout under sändning nollställer TX-mätaren och pollar S-meter under pågående TX. *Fix:* Tolerera 1–2 missade PTT-polls innan TX avslutas.
- [ ] **`src/rig_cat.c:2083` – `rig_get_ptt()` pollas inte på radio utan TX-effektmätare (`tx_pwr_mode == 0`):** Brusgolvets 2 s TX-spärr aktiveras aldrig efter sändning på sådana riggar. *Fix:* Polla PTT även när `tx_pwr_mode == 0` (om S-meter finns) och aktivera TX-spärren vid TX→RX.
- [ ] **`src/tui.c:1618-1620` – `format_tx_reading()` trunkerar `"--- dBm"` till `"--- dB"` vid `txt_avail == 15`:** Extra mellanslag gör strängen 16 tecken i stället för 15 och förskjuter kolumnen. *Fix:* Ändra till `"%s%6s--- dBm"` (15 tecken) eller öka `SMETER_TXT_RESERVE` till 17 med tydliga avskiljare.
- [ ] **`src/tui.c:1880` vs `2748` – `get_avail_log_rows_ex()` och `draw_contest_main_screen()` oense om `show_stats`:** Ger 4 rader fel sidhöjd/scrollgräns i Contest-läge när `show_stats == 0`. *Fix:* Synkronisera villkoret mellan båda funktionerna.
- [ ] **`src/main.c:2179-2182, 704-720` – Regression i manuellt `F5` QRZ-uppslag:** Asynkront `F5` skriver inte längre över befintliga icke-tomma fält, hoppar över `lookup_dxcc()` vid tomt `dxcc`, och lämnar gammal bäring kvar i `current_quj` vid Silent Key (`-SK-`). *Fix:* Inför `force_overwrite`-flagga för manuella `F5`-uppslag och nollställ `current_quj` när `current_qrb[0] == '-'`.
- [ ] **`src/settings.c:905-925, 1035-1036, 1068-1069` – OOM-kantfall i `ImportHash` och `import_qsos_from_memory()`:** Underflow `(size_t)-1` om `qso_list_push` misslyckas vid tom lista, samt tyst avbruten rehash utan att invalidera hashtabellen. *Fix:* Kontrollera att `list->count` ökat samt frigör/invalidera `ih->buckets` vid rehash-OOM.
- [ ] **`src/dxcluster.c:811-827` – Köade spots skickas före inloggning vid återanslutning:** `g_out_queue` töms i sessionsloopen utan kontroll av `logged_in`. *Fix:* Kräv `if (logged_in)` före sändning ur utkön.
- [ ] **`src/logg.c:344-351` vs `497-512` – ADIF roundtrip-tapp för `PSK31`/`PSK63`/`PSK125`:** Exporteras som `MODE=PSK` + `SUBMODE=PSK31/63/125`, men ADIF-importen bevarar bara `SUBMODE` för `MFSK`, `DATA` och `SSB`. *Fix:* Lägg till `PSK` i `keep_sub` och `SUBMODE`-villkoret.
- [ ] **`src/space_weather.c:550-556` – `pthread_cond_broadcast` utan `g_sw_cond_inited`-kontroll:** Ger UB om `space_weather_refresh_async()` anropas före initiering. *Fix:* Skydda med `if (g_sw_cond_inited)`.
- [ ] **`src/dxcc.c:341-350` – Fel längdprioritet för `/`-prefix efter byte till alfabetisk sortering:** Linjär skanning returnerar första (kortaste) träffen i stället för längsta. *Fix:* Spåra `best`/`best_len` genom hela loopen.

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid
- [ ] **`src/contest.c:1357-1403` – Ofullständigt cache-fingeravtryck:** `contest_list_fingerprint()` saknar `st->cq_zone` samt `cs->rule.band_count`/`bands[]`. *Fix:* Mixa in dem i fingeravtrycket.
- [ ] **`src/contest.c:1630-1647, 1705-1743` – OOM i `keyset_init()` markerar alla QSO:n som dubbletter:** *Fix:* Kräv `dupe_set.keys != NULL` före `keyset_add()`.
- [ ] **`src/rig_cat.c:615-624` – Saknad intervallkontroll `[-120, -40]` på `s9_hf_dbm`/`s9_vhf_dbm` i `rig_cat_calibrate_smeter_db()`.**
- [ ] **`src/rig_cat.c:2123-2135` – `tx_pwr_mode == 2` (`RIG_LEVEL_RFPOWER_METER`) skalar inte upp `max_w` om `cur_w > max_w`.**
- [ ] **`src/tui.c:1648, 1756` – Off-by-one i gränsvillkoret `if (bar_x + bar_w > inner_right)`** (ska vara `bar_x + bar_w - 1 > inner_right`).
- [ ] **`src/main.c:919-947` – Saknad `need_redraw = 1` vid automatiska idle-uppslag** (fördröjer UI-uppdatering upp till ~1 s).
- [ ] **`src/main.c:1766-1768` – Onödigt `db_save_qso_order(&log_list)` (O(N) SQLite-skrivning) vid batch-växling av hanterad-status (`F5`).**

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
- [ ] **`QSO` (`src/qsolog.h`):** Lägg till `char operator_call[32];` (ADIF: `OPERATOR`, alltid versaler).
- [ ] **SQLite (`src/db.c`):** Bakåtkompatibel migrering i `db_open()`:
  - `ALTER TABLE qsos ADD COLUMN operator TEXT DEFAULT '';`
  - `CREATE INDEX IF NOT EXISTS idx_qsos_operator ON qsos(operator);`
  - Vid nytt QSO sätts `qso.operator_call` alltid till aktiv operatör (`st->operator_call[0] ? st->operator_call : st->call`).
  - Vid redigering av ett befintligt QSO bevaras QSO:ts ursprungliga `operator_call` (med möjlighet att ändra det vid behov) så att en annan operatör som rättar en felstavning inte råkar skriva över vem som körde QSO:t.
- [ ] **`StationSettings` (`src/qsolog.h`, `src/settings.c`):** Nytt fält `char operator_call[32];` och nyckel `OPERATOR_CALL=` i `station.conf`. Tom `OPERATOR_CALL` betyder att stationssignalen (`CALL`) även är operatör (zero-config för ensamoperatörer).

### 3.5.3 Gränssnitt: QSO-tabell, topplist och snabbt operatörsbyte
- [ ] **Egen `OP`-kolumn i QSO-tabellen (`src/tui.c`):**
  - Lägg till en dedikerad kolumn `OP` (ca 8–10 tecken) i huvudloggtabellen (både DX- och Contest-läge) så att man direkt ser vilken operatör som kört respektive QSO.
  - **Responsiv döljning:** Kolumnen `OP` döljs automatiskt om terminalfönstret blir för trångt (för att alltid prioritera Signal, Datum/Tid, Band/Frekvens, Mode och RST/Utbyte).
- [ ] **Topplist (`src/tui.c`):** När `st->operator_call` är satt och skiljer sig från `st->call`, visa tydligt t.ex. `SK5AA (OP: SM5UEI) JO89...` med egen mus-hitbox för operatörsbyte.
- [ ] **Snabbyte av operatör (`Ctrl+O`, klick på `OP:` i topplisten, samt `OP <signal>` i Contest-inmatningsfältet):**
  - Öppnar en snabb modal *"Byt operatör"* med lista över tidigare använda operatörer i loggen + fri inmatning.
  - Tryck `Enter` → byter aktiv `st->operator_call` omedelbart utan att avbryta CAT, DX-kluster eller pågående tävling.

### 3.5.4 Export, QRZ och statistik
- [ ] **ADIF (`src/logg.c`):** Exportera `STATION_CALLSIGN` = `st->call` och `OPERATOR` = `qso->operator_call[0] ? qso->operator_call : st->call`. Läs in `<OPERATOR:N>` vid ADIF-import.
- [ ] **Cabrillo 3.0 (`src/settings.c`):** Samla automatiskt alla unika `operator_call` i loggen som standardförslag för `OPERATORS:` och föreslå `CATEGORY-OPERATOR: MULTI-OP` om fler än en unik operatör förekommer.
- [ ] **CSV & QRZ (`src/settings.c`, `src/qrz.c`):** Lägg till kolumnen `OPERATOR` i CSV-export; skicka `qso->operator_call` som `OPERATOR` vid QRZ-direktloggning.
- [ ] **Statistik (`src/stats_view.c`):** Visa fördelning av antal QSO:n per operatör (samt valfritt operatörsfilter).

### 3.5.5 Framtida utbyggnad: Individuella operatörsprofiler (Fas 2)
För att varje operatör senare ska kunna ha sina egna inställningar delas konfigurationen i två lager:
- **Stationslager (`~/.ueilogg/station.conf` – delat för datorn/klubben):** `CALL`, `QTH`, `GRIDSQUARE`, `CQ_ZONE`, `ITU_ZONE`, `STATE`, `DISTRICT`, `COUNTY`, `CLUB`, `RIG_*`, `CLUSTER_HOST/PORT`, `NET_SYNC_*`, klubbens `QRZ_*`, databasval.
- **Operatörslager (`~/.ueilogg/operators/<CALL>.conf` – personlig överlagring/overlay):** `THEME`, `CUSTOM_THEME`, `AUTO_RST_59`, `SHOW_STATS`, `SHOW_SMETER`, `SHOW_SPACE_WEATHER`, `SHOW_NOTES`, `SHOW_CLUSTER`, `CLUSTER_BAND_FILTER`, `MOUSE_ENABLED`, `FILTER_LOG`, samt personligt `NAME`/`EMAIL`.
- [ ] Vid operatörsbyte (`Ctrl+O`) laddas operatörens profilfil automatiskt ovanpå stationsinställningarna (om den finns) och applicerar färgtema och UI-inställningar direkt live.

---

## 3.6 Nätverkssynkronisering – Multi-op LAN-synk över TCP/IP

**SYNOPS:** Gör det möjligt att på ett lokalt nätverk (t.ex. en radioklubb eller ett Multi-op-contestläger) koppla ihop flera UEI-Logg-instanser. En dator konfigureras explicit som **Master** och övriga som **Klienter**. Mastern annonserar sig automatiskt var 30:e sekund via UDP-broadcast, klienterna kopplar upp över TCP/IP, loggarna synkas fullständigt åt båda håll vid hopkoppling **utan att några QSO tappas**, centrala löpnummer delas ut av Mastern och varje nytt QSO syns omedelbart hos både Master och alla klienter – alltid med rätt operatörssignal (`OPERATOR`).

### 3.6.1 Arkitekturval: Varför hybrid (UDP-broadcast + TCP/IP) i stället för enbart blind UDP-broadcast?
Ett alternativ som övervägdes var att köra **enbart blind UDP-broadcast** där varje dator helt enkelt sänder ut loggade QSO:n som UDP-paket på nätet och den som vill lyssnar. En närmare analys visar dock att ren blind UDP-broadcast inte klarar kraven för en pålitlig klubb-/contestlogg:

| Egenskap | Enbart blind UDP-broadcast | Hybrid: UDP-broadcast (upptäckt) + TCP/IP (synk) |
| :--- | :--- | :--- |
| **Automatisk upptäckt på LAN** | Ja, ingen IP-konfiguration behövs | **Ja**, identiskt (UDP-broadcast var 30:e s) |
| **Tappade paket (Wi-Fi / RF-störning)** | Tyst QSO-förlust utan återhämtning | **Garanterad leverans** + kvittens (`QSO_ACK`) |
| **Full loggsynk vid hopkoppling / omstart** | Ej möjlig utan separat begäran/svar | **Full tvåvägs catch-up** (inga QSO tappas) |
| **Centrala löpnummer (`STX`)** | Risk för dubbletter och tappade svar | **Atomär tilldelning** från Master (`SERIAL_REQ/GRANT`) |
| **Split-brain-skydd (två mastrar)** | Svårt att samordna | **Direkt larm** när två `MASTER`-beacons hörs |

**Slutsats:** Vi använder **blind UDP-broadcast var 30:e sekund enbart för automatisk upptäckt och split-brain-detektering**, och så fort en klient hör Masterns broadcast upprättas en **persistent TCP/IP-anslutning** i stjärntopologi (`1 Master + N Klienter`) för all loggsynkronisering och löpnummertilldelning.

### 3.6.2 Datamodell: Globalt unika QSO-ID:n, tombstones & outbox
Eftersom SQLite `AUTOINCREMENT id` är lokalt per dator införs fyra bakåtkompatibla kolumner i `qsos` (`ALTER TABLE` i `db_open()`):
- `sync_uuid TEXT UNIQUE`: Globalt unikt ID per QSO (32 hex-tecken UUIDv4 via `getrandom()`/`/dev/urandom`). Backfillas automatiskt för befintliga QSO:n när LAN-synk aktiveras.
- `sync_rev INTEGER DEFAULT 1`: Monotont ökande revisionsnummer vid varje redigering (för deterministisk konfliktupplösning).
- `sync_deleted INTEGER DEFAULT 0`: Tombstone (soft-delete) så att raderingar synkas även till klienter som varit offline och inte återuppstår vid catch-up. `db_load_all()` filtrerar `WHERE sync_deleted = 0`.
- `sync_seq INTEGER DEFAULT 0`: Sekvensnummer tilldelat av Master (`1, 2, 3, ...`) för snabb inkrementell synk.

Metadata i `contest_meta` samt lokal offline-kö:
- `net_node_id`: Stabilt slump-ID (16 hex) för denna installation.
- `net_cluster_uuid`: Masterns databas-UUID (skickas i `WELCOME`; används för att veta om `net_last_seq` gäller samma databas eller om full synk krävs).
- `net_last_seq`: Senaste `sync_seq` mottaget från Master.
- `sync_outbox (id, sync_uuid, op_type, created_ms)`: Lokal buffert i SQLite så att QSO:n som loggas under tillfälliga nätverksavbrott automatiskt synkas ikapp till Master när anslutningen återkommer.

### 3.6.3 Automatisk upptäckt (UDP-broadcast var 30:e sekund) & split-brain-larm
- **Rollinställning (`F12` → `Nätverk / Multi-op`):** Explicit val: **`Av`** / **`Master`** / **`Klient`** (sparas som `NET_SYNC_MODE` i `station.conf`).
- **Portar:** Standard UDP `17373` (`NET_SYNC_PORT`) för broadcast och TCP `17374` (`NET_SYNC_PORT + 1`) på Master. Valfri manuell `NET_SYNC_HOST` för routade nät/VPN där broadcast inte går fram.
- **Masterns broadcast:**
  - Skickas var **30:e sekund** till `255.255.255.255` samt till varje aktivt IPv4-gränssnitts riktade broadcast-adress via `getifaddrs()` (så det fungerar även vid flera nätverkskort/Wi-Fi/Docker).
  - Format (ren ASCII, max 512 byte):
    `UEILOGG_BEACON V=1 ROLE=MASTER NODE=<id> CALL=<station> LOG=<db_namn> TCP=17374 SEQ=<seq> AUTH=<0|1>`
  - **Split-brain-larm:** Master lyssnar själv på UDP `17373`. Om den tar emot en `BEACON` med `ROLE=MASTER` från en annan `NODE` på samma nätverk visas ett **tydligt larm** i statusraden och i nätverksstatusmodalen (*"LARM: Två mastrar på nätverket! Annan Master hittad på <IP> (<CALL>/<LOG>)"*).
- **Klientens anslutning:**
  - Lyssnar på `0.0.0.0:17373` med `SO_REUSEADDR` + `SO_REUSEPORT` (binder *inte* TCP-porten).
  - Skickar även en direkt `UEILOGG_DISCOVER` vid uppstart (upprepas efter 2 s och 5 s) så att klienten slipper vänta upp till 30 s på nästa beacon; Master svarar direkt med unicast `BEACON`.
  - Matchar automatiskt på `CALL` (stationssignal) + `LOG` (databasens filnamnsstam, t.ex. `cqww` eller `qsolog`) så att olika loggar/tävlingar på klubben aldrig blandas ihop av misstag, och hämtar Masterns IP direkt från `recvfrom()`.

### 3.6.4 TCP-synkprotokoll, full tvåvägssynk & centrala löpnummer
Radbaserat UTF-8-protokoll över TCP (`\n`-terminerat, tab-separerade `NYCKEL=VÄRDE`-fält med enkel escaping av `\t`, `\n`, `\r`, `\\`, icke-blockerande `O_NONBLOCK`, `TCP_NODELAY` och `MSG_NOSIGNAL`):

1. **Handshake (`HELLO` → `WELCOME`):**
   - Klient skickar `NODE`, `CALL`, `OP` (aktiv operatör), `LOG` och valfri HMAC-autentisering om delad `NET_SYNC_PIN` används.
   - Master svarar med `OK=1`, `MASTER`, `CLUSTER` (`net_cluster_uuid`), `SEQ`, aktiv `CONTEST` (varnar om klienten inte har samma contest aktiv) samt antal anslutna peers.
2. **Fullständig tvåvägssynk vid hopkoppling (inga QSO tappas):**
   - **Fas A (Master → Klient):** Klienten skickar `SYNC_REQ SINCE=<net_last_seq>` (0 vid ny klient eller ändrat `CLUSTER`). Master strömmar alla QSO:n (`SYNC_QSO`, inkl. `UUID`, `REV`, `DEL`, `SEQ`, `OP`, `QRZ_LOGID`, samtliga QSO-fält) och avslutar med `SYNC_DONE`.
   - **Fas B (Klient → Master):** Klienten skickar direkt alla lokala QSO:n som saknar `sync_seq` eller ligger i `sync_outbox` (`QSO_UPSERT` / `QSO_DELETE`). Master gör union på `sync_uuid`, tilldelar `sync_seq`, sparar i sin databas och sprider dem vidare till alla övriga klienter. Resultatet efter hopkoppling är att **både Master och samtliga klienter har exakt samma kompletta logg utan förlust av några lokala QSO:n**.
3. **Realtidssynk av nya, redigerade och raderade QSO:n:**
   - Nytt eller redigerat QSO på klient → `QSO_UPSERT` till Master (alltid med QSO:ts `OP` = operatören som körde det). Master sparar, tilldelar `SEQ`, svarar avsändaren med `QSO_ACK` och skickar omedelbart ut `QSO_UPSERT` till alla andra anslutna klienter.
   - Nytt eller redigerat QSO på Master → Master sparar, tilldelar `SEQ` och skickar omedelbart ut `QSO_UPSERT` till samtliga anslutna klienter.
   - Radering → `QSO_DELETE` (tombstone `sync_deleted=1`) som sprids likadant.
   - Konfliktupplösning vid samtidig redigering av samma `sync_uuid`: högsta `sync_rev` vinner, med Masterns `sync_seq` som slutlig tie-breaker.
4. **Centrala löpnummer (`STX`) i Contest-läge:**
   - När en klient i Contest-läge ska logga ett QSO (eller vid begäran/reservering när anropet knappas in) skickar den `SERIAL_REQ NODE=<id> BAND=<band> UUID=<pending_uuid>` till Master.
   - Master räknar atomärt upp sitt centrala löpnummer (per tävling eller per band enligt regelfilen), svarar med `SERIAL_GRANT STX=<nr>` (låg latens, < 5 ms på LAN) och markerar numret som utdelat.
   - Vid tillfälligt nätverksavbrott faller klienten tillbaka på lokalt löpnummer med tydlig varning i statusraden så operatören aldrig blockeras från att logga.
5. **Keepalive & återanslutning:** `PING`/`PONG` var 10:e sekund; bruten anslutning stängs efter 25 s timeout och klienten återansluter automatiskt utan användaringripande.

### 3.6.5 Trådmodell, SQLite-säkerhet & integration i UEI-Logg
- [ ] **Ny modul `src/net_sync.h` / `src/net_sync.c`:** En enda bakgrundstråd (`net_sync_thread_fn`) med `poll()` över UDP-socket, TCP-lyssnare (endast Master), anslutna peer-sockets (max 32) och en intern `wakeup_pipe[2]` för omedelbar sändning och ren nedstängning (parallellt med `dxcluster` och `rig_cat`).
- [ ] **Strikt SQLite-trådsäkerhet:** `s_db` i `src/db.c` skrivs **uteslutande från huvudtråden** via `net_sync_poll_incoming()` i `src/main.c` (så att inga SQLite-trådkrockar kan uppstå). För Masterns `SYNC_REQ`-svar används en separat `SQLITE_OPEN_READONLY`-anslutning i WAL-läge (helt trådsäkert i SQLite).
- [ ] **Skydd av användarens UI-tillstånd:** När ett fjärr-QSO kommer in och sorteras in i `log_list` förblir inmatningsfälten (`current_qso`) orörda, och pågående redigering/markering matchas via stabilt `id`/`sync_uuid` (inte bara array-index) så att fel rad aldrig skrivs över. Loggtabellen, statistikrutan och contest-dubblettkontrollen uppdateras direkt (`need_redraw = 1`).
- [ ] **QRZ-dubblettskydd:** Synkade QSO:n från nätverket triggar **aldrig** automatisk QRZ-uppladdning på mottagande noder (endast ursprungsnoden/Mastern laddar upp, och `qrz_logid` synkas med i `QSO_UPSERT`).
- [ ] **Topplist & nätverksstatus (`src/tui.c`):** Indikator i topplisten när LAN-synk är aktiv, t.ex. `● LAN M(2)` (Master med 2 anslutna klienter) eller `● LAN C` (klient ansluten), röd blink/varning vid split-brain-larm, samt klickbar modal som listar anslutna klienter, deras aktiva `OP`, IP, band/frekvens och synkstatus.

### 3.6.6 Genomförandefaser & verifiering
- [ ] **Fas 1 (Förutsättning):** Implementera Avsnitt 3.5 (Operatörssignal `OPERATOR`) så att varje QSO har korrekt `operator_call` innan nätverkssynk byggs.
- [ ] **Fas 2 (Databas & protokollkärna):** Lägg till `sync_uuid`, `sync_rev`, `sync_deleted`, `sync_seq` och `sync_outbox` i `src/db.c`, plus radparser/serializer i `src/net_sync.c` med enhetstester.
- [ ] **Fas 3 (UDP-broadcast + TCP Master/Klient):** Implementera discovery (var 30:e s + `DISCOVER`), split-brain-larm, tvåvägs initial synk utan QSO-tapp samt realtidssynk (`QSO_UPSERT`/`QSO_DELETE`).
- [ ] **Fas 4 (Centrala löpnummer & UI):** Implementera `SERIAL_REQ`/`SERIAL_GRANT` i Contest-läge, topplistindikator, nätverksstatusmodal och inställningar under `F12`.
- [ ] **Fas 5 (Automatiserade integrationstester i `tests/test_main.c`):** Loopback-test med 1 Master + 2 Klienter i separata temporära SQLite-databaser som verifierar: (1) UDP-upptäckt, (2) tvåvägssynk vid hopkoppling med befintliga QSO:n på båda sidor utan förlust, (3) realtidssynk med korrekt `OP`, (4) centrala löpnummer utan krockar, (5) offline-outbox + catch-up efter avbrott och (6) split-brain-larm vid två mastrar.



