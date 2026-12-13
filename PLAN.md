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
- [x] **`Esc` i Inställningar (`F12`) sparar i stället för att ångra** (`src/settings.c:3843-3848`): `Esc` (27) anropar `save_and_exit_settings()` precis som `F12` trots att hjälpen anger att `Esc` ska stänga utan att spara. Oavsiktliga ändringar i anropssignal, QRZ-nycklar eller databasnamn skrivs direkt till `station.conf` och kan utlösa databasbyte.
- [x] **Contest-parsern korrumperar RST/NR/QTH när valfria fält utelämnas** (`src/contest.c:654-684, 748-781`): Både `contest_parse_sent()` och `contest_parse_rcvd()` antar att RST utelämnats så snart antalet inmatade ord är färre än antalet mallfält (`nv < nt`). Exempel: `59 001` mot mallen `RST NR QTH` blir `NR=059, QTH=001` i stället för `RST=59, NR=001`, och `SENT = RST NR NOTE` korrumperar sin egen förifyllda sträng.
- [x] **[Låsning] Synkrona blockerande HTTPS-/DNS-anrop på UI-tråden fryser gränssnittet** (`src/qrb.c:237-303`, `src/qrz.c:835`, `src/main.c:1797, 1875, 1984, 2122`, `src/dxcluster.c:578, 822-833`):
  - Nominatim-geokodning (`geocode_qth_osm`, 2–3 s timeout, okachade nätverksfel) körs synkront på UI-tråden vid fältbyte, QSO-sparning och till och med inifrån `poll_qrz_background_result()` (upp till 6 s frys per QSO offline / `/P`).
  - `dxcluster_stop()` blockerar i `pthread_join()` medan arbetstråden sitter i oavbrytbar `getaddrinfo()` (5–30+ s frys vid långsam/trasig DNS).
  - `F5` QRZ-uppslag (upp till 18–24 s worst-case) samt batch-uppladdning/radering mot QRZ Logbook körs synkront på UI-tråden utan avbrytningsstöd.

## 2.2 Prio 1 - Viktiga att de löses inom kort
- [x] **DX-kluster: blockerande `recv()`, `EINTR`-avbrott och ej hanterade `send()`-fel/delskrivningar** (`src/dxcluster.c:524-528, 609-615, 665-726`): Socketen återställs till blockerande läge efter `connect()`; `recv()` kan blockera `pthread_join()` och saknar `errno == EINTR`-kontroll (t.ex. fönsterändring `SIGWINCH` kan bryta anslutningen). `send()` vid inloggning, spot och Telnet-IAC kontrollerar inte delskrivningar och markerar `CLUSTER_CONNECTED` även vid `EAGAIN`/fel.
- [x] **DX-kluster: `dxcluster_start()` ignorerar ändrad host/port/callsign om tråden redan kör** (`src/dxcluster.c:782-817`): Returnerar direkt när `g_cluster_thread_started == 1`, så nya klusterinställningar tar inte effekt förrän anslutningen tappas eller klustret stoppas manuellt.
- [x] **Radiostyrning från `F12` sparar osparade `F12`-ändringar och skriver sedan över dem igen** (`src/settings.c:3987-3990`, `src/rig_settings.c:706-715`): `run_rig_settings_editor(&edit)` sparar hela `edit` till `station.conf` vid varje ändring, varefter `settings.c` direkt skriver över `station.conf` med `st` och roterar `.1..5`-backuperna två gånger.
- [x] **Contest-poäng: `build_dupe_key()` normaliserar inte moder (`USB`/`LSB` vs `SSB`)** (`src/contest.c:1447-1463` jfr `956-982`): `contest_is_dupe()` normaliserar via `normalize_mode_key()`, men poäng-/multiplier-beräkningen gör bara `to_upper_str()`, vilket ger poäng och multiplier på duplikat när t.ex. CAT loggar `USB` och import/inmatning har `SSB`.
- [x] **Loggradsflytt med `w`/`s` i `FOCUS_LOG` sparas aldrig till SQLite** (`src/main.c:1544-1587`): Sparar bara om `!db_is_open()` (ADIF-fallback), så omordning försvinner alltid vid omstart eller omladdning.
- [x] **Temaeditorn: snabbval `1`–`8` i mallpopupen skriver över editorns eget UI i stället för förhandsgranskningen** (`src/theme_editor.c:775-780`): Anropar `apply_custom_theme_pairs(&temp)` i stället för `apply_preview_pairs(&temp)`.
- [x] **`rig_settings.c` misstolkar Unicode-tecken (`U+0102–U+0199`) som ncurses `KEY_*`-kommandon** (`src/rig_settings.c:413-416, 918-920`): Saknar `res == KEY_CODE_YES`-kontroll vid `get_wch()`.
- [x] **Modala dialoger saknar `poll()`-skydd mot musfrys och tömmer inte `KEY_MOUSE`-kön** (`src/tui.c:175-181, 1182, 3653`, `src/rig_settings.c:919`, `src/settings.c`, `src/theme_editor.c`): Mellanklick/`BUTTON4_RELEASED`/`BUTTON5_RELEASED` filtreras bort, `run_rig_settings_editor()` kan frysa på samma sätt som huvudloopen gjorde tidigare, och flera modaler saknar `getmouse()`-tömning.
- [x] **[Låsning] QRZ bakgrundsuppslag skapar obegränsat med detached-trådar och håller `g_qrz_login_mutex` över 6 s blockerande HTTPS-anrop** (`src/qrz.c:598-643, 746-755`): Vid snabb anropssignalsinmatning på långsamt nät ackumuleras trådar och både bakgrundstrådar och `F5` fastnar bakom inloggningslåset.
- [x] **[Prestanda] Kontinuerlig 4–25 Hz fullskärms-`erase()` + omritning i viloläge i huvudloop och modaler** (`src/main.c:793-893`, `src/settings.c:1933-2013, 3779-3790`, `src/util.c:410-445`): Global `timeout(40..250)` läcker från huvudloopen in i alla modaler (F12, Hjälp, Fildialog, Temaeditor). I `F12` körs SQLite-frågor och full loggskanning 4–25 ggr/sek i vila; i huvudloopen körs `build_filtered_indices()` två gånger per bildruta och `utf8_contains_ci()` gör 2 `malloc`/`free` per fält per QSO.
- [x] **[Prestanda] `O(N²)`-beräkning + okachad omberäkning + linjär DXCC-skanning varje bildruta i Contest-läge** (`src/contest.c:1257-1266, 1465-1626`, `src/dxcc.c:255-281`, `src/tui.c:2495, 2978`): `contest_compute_stats()` och `contest_compute_row_points()` saknar cache, gör linjär `strcasecmp` över alla tidigare nycklar och skannar osorterad `g_dxcc_db.exacts` (~3 000–5 000 poster) på varje tangenttryck/bildruta.

## 2.3 Prio 2 - Viktiga men kan vänta
- [x] **`get_avail_log_rows()` utgår alltid från DX-layouten** (`src/tui.c:1789-1801`): Ger 4–8 rader fel sidhöjd vid `PgUp`/`PgDn`/`End`/scrollhjul i Contest-läge.
- [x] **ADIF-export skriver submoder (`FT4`, `JS8`, `Q65`) som toppnivå `<MODE>`** (`src/logg.c:326-336`): Enligt ADIF 3.1.8 ska t.ex. `FT4` exporteras som `<MODE:4>MFSK <SUBMODE:3>FT4` för att accepteras av strikta loggböcker (LoTW/QRZ/Club Log).
- [x] **`contest_compute_next_nr()` läser första siffertoken i `stx` i stället för `NR`-fältet** (`src/contest.c:503-519`): Om ett numeriskt fält (t.ex. zon `"14"` eller effektklass `"2"`) står före `NR` i `SENT`-mallen blir `next_nr` felaktigt `15`/`3` efter varje QSO.
- [x] **Väggklocka (`CLOCK_REALTIME` / `time(NULL)`) styr intervall och timeouts i rymdväder och DX-kluster** (`src/space_weather.c:24, 423-429`, `src/dxcluster.c:649-650, 689, 757`): Byt till `CLOCK_MONOTONIC` så NTP-steg inte stannar rymdväder eller bryter klusteranslutningen.
- [x] **DX-kluster: ensam utgående spot-buffert tappar spots skickade inom 250 ms** (`src/dxcluster.c:49-50, 305-318, 656-684`): En andra spot inom `poll`-intervallet skriver över den första utan felmeddelande.
- [x] **QRZ-cache och sessionshantering** (`src/qrz.c:30-38, 343-351, 453-454, 591-613`): Cachen slutar helt cacha efter 128 anropssignaler (ingen FIFO/LRU-eviction), `curl_easy_init()`-fel returnerar `0` och cachas som "Not Found", och `g_qrz_session_key` nollställs inte när QRZ-inloggning ändras i inställningarna.
- [x] **`qrz_logbook_fetch()` söker `"DATA="` utan nyckelgräns före `"ADIF="`** (`src/qrz.c:1423-1430`): Om en QSO-kommentar innehåller strängen `DATA=` hoppar parsern in i kommentaren och tappar alla föregående QSO:n.
- [x] **SQLite-felhantering och transaktionssäkerhet** (`src/db.c:156-163, 213-222, 635-697`, `src/contest.c:415-429`):
  - `db_batch_insert()` och `db_replace_all_qsos()` lämnar fejkade `qso->id` i minnet efter `ROLLBACK`.
  - `db_backup_rotate()` godkänner `SQLITE_OK` (ofullständig backup) som klar och försöker inte om vid `SQLITE_BUSY`/`SQLITE_LOCKED`.
  - `db_get_meta()` maskerar SQLite-fel som `0` ("nyckel saknas") i stället för `-1`.
  - `contest_state_save_to_db()` ignorerar alla returvärden från `db_set_meta()` och kör 7–8 separata transaktioner.
- [x] **Modala fönster: `KEY_RESIZE`, `F3`-hjälp och kvarhängande `F12`-flagga** (`src/tui.c:1131-1137, 1229-1235, 3664-3666`, `src/settings.c:2306-2322, 2569-2578`, `src/stats_view.c:1240-1285`, `src/file_dialog.c:519-522`, `src/help.c:645-648`): Flera modaler räknar inte om koordinater vid `KEY_RESIZE`; `F9` inifrån `F3`-sökraden lämnar resten av skärmen tom och tappar `F10`/`Ctrl+Q`; `F12` inifrån Hjälp/Fildialog öppnad från Inställningar gör att `F12` återöppnas när Inställningar stängs.
- [x] **`UEI-tema` (tema 0) får sina egna QSO-radfärger direkt överskrivna** (`src/tui.c:363-387, 993-1026`): `if (theme_idx != THEME_CUSTOM)` skriver över `CP_LOG_*`/`CP_FLAG_*` som nyss sattes för tema 0.
- [x] **Fel hjälpflik i Contest-setup & saknad quit-propagering i liten `stats_view`** (`src/settings.c:3042`, `src/stats_view.c:1245-1246`): `F9` i Contest-setup öppnar flik `2` (Uppslag) i stället för `8` (Contest); `F10`/`Ctrl+Q` i liten `stats_view` anropar inte `tui_request_quit()`.
- [x] **[Låsning/Prestanda] `rig_cat_stop()` blockerar i oavbrytbara `usleep()`, och CAT-återanslutning bygger/sorterar hela Hamlib-modellistan varje sekund** (`src/rig_cat.c:1160-1225, 1427-1452, 1648-1652`): Cache:a modellnamnet vid `need_reconf` och gör ATU/USB-väntan avbrytbar via `g_rig_running`.
- [x] **[Prestanda] Per-rad SQLite-transaktioner vid bulkoperationer, full-tabell skrivlås vid `db_open()` och `O(M·(N+M))` ADIF-import** (`src/qrb.c:446-458`, `src/db.c:109, 763-838`, `src/settings.c:933-938, 1090-1105, 1583-1615`): Samla `update_all_missing_qrbs()`, `export_qsos_adif()` och `sync_unhandled_qsos_to_qrz()` i enstaka transaktioner; kör bara `db_sanitize_all_utf8()` vid migration/behov i stället för vid varje uppstart.
- [x] **[Prestanda] Redundant `rig_power2mW()` per TX-poll, 45 KB kopia + `qsort` av klusterspots + 4× `rig_cat_get_snapshot()` per bildruta, okachad `stats_view`-scroll samt sekventiell nedstängning** (`src/rig_cat.c:1945-1965`, `src/dxcluster.c:231-266`, `src/tui.c:2321-2377`, `src/stats_view.c:1326-1397`, `src/main.c:2902-2906`): Återanvänd `tx_max_w_cached`, inför generationsräknare för klusterspots, läs CAT-snapshot 1 gång per bildruta, cache:a `StatsLineBuf` vid scroll och signalera alla 4 bakgrundstrådar parallellt vid avslut.

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid
- [x] **`dxcc_tool.c` skriver locale-beroende decimalkomman i `dxcc.txt` `# @E:`-metadata** (`src/dxcc_tool.c:653-664, 1335`): Använd C-locale eller explicit punktformatering för portabel `dxcc.txt`.
- [x] **DXCC-kantfall med snedstreck** (`src/dxcc.c:233-248, 330-343`): Likalånga prefix/suffix (`K1A/KH6`, `G3A/EA8`) väljer alltid vänster sida, och ensiffriga suffix som ändrar DXCC (`OH2ABC/0` Åland, `UA1ABC/0` Asiatiska Ryssland) strippas som modifierare.
- [x] **`qrz_logbook_delete()` rapporterar hela batchen som raderad vid `RESULT=PARTIAL&COUNT=0`** (`src/qrz.c:1068-1074, 1325`).
- [x] **`rig_cat.c` småsaker** (`src/rig_cat.c:42, 1370-1375, 1511, 2080-2117`): `errno == EACCES` kan överskrivas av Hamlib/loggning innan kontrollen; `g_rig_cond` återinitieras utan `pthread_cond_destroy()`; nollinitiera `RigConfig local_cfg = {0}` (upptäckt av `gcc -fanalyzer`).
- [x] **Saknad `snprintf`-trunkeringskontroll före `unlink(tmp_path)` i `save_station_settings()`** (`src/settings.c:605-608`).
- [x] **[Prestanda] `persist_qso_radio_settings()` skriver om `station.conf` även när frekvens/band/mod inte ändrats** (`src/logg.c:925-932`).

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


