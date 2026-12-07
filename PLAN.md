# PLAN.md – Buggrapport & Åtgärdsplan för UEI-Logg (v1.2.1)

Detta dokument sammanställer samtliga verifierade buggar som identifierats vid en fullständig rad-för-rad-genomgång av källkod, byggsystem och paketeringsskript i **UEI-Logg**, samt en prioriterad åtgärds- och verifieringsplan.

---

## 1. Översikt

| Allvarlighetsgrad | Antal | Fokusområde |
|---|---:|---|
| **Kritisk** | 5 | Trasig frekvensparsning/spottning i svensk locale, oinitierade stackpekare (`SIGSEGV`), destruktiv databasöverskrivning & dataförlust |
| **Hög** | 24 | Trådsäkerhet/UAF vid avslut, TUI-frysning, out-of-bounds-läsningar, Unicode/tangentkollisioner (`get_wch`), Hamlib ABI, filrättigheter, trasig DXCC/CSV/hjälp/layout |
| **Medel** | 38 | Databas-/filfelhantering, nätverk/reconnect, ADIF/QRB/UTF-8-kantfall, UI-layout & fokus, bygg-/paketeringsfel |
| **Låg** | 16 | Mindre logik-/visningsbuggar, edge cases och header-/API-inkonsekvenser |

> [!IMPORTANT]
> Samtliga punkter nedan är verifierade direkt mot källkoden i `v1.2.1`. Åtgärderna är indelade i **5 genomförandefaser** efter risk och användarpåverkan.

---

## 2. Fas 1 – Kritiska buggar, kraschskydd & dataförlust (P0)

### 1.1 Locale-beroende `strtod()`/`atof()`/`snprintf("%.1f")` efter `setlocale(LC_ALL, "")`
- **Allvarlighetsgrad:** Kritisk
- **Filer & rader:**
  - `src/main.c:282` (`setlocale(LC_ALL, "")`)
  - `src/dxcluster.c:277, 322, 383`
  - `src/qrb.c:264-265`
  - `src/space_weather.c:33-49`
- **Problem:** `setlocale(LC_ALL, "")` sätter `LC_NUMERIC` till användarens locale (t.ex. `sv_SE.UTF-8`, där decimaltecknet är `,`).
  - I `dxcluster_parse_line()` stannar `strtod()` vid `.` i t.ex. `14025.1`, vilket gör att `dx_call` läser `".1"` och **alla** DX-spots med decimalpunkt förkastas. `dxcluster_send_spot()` skickar dessutom `dx 14025,1 ...` med kommatecken.
  - I `geocode_qth_osm()` (`qrb.c`) trunkerar `atof()` Nominatims JSON-koordinater (`"58.41086"` $\rightarrow$ `58.0`), vilket ger 50–100 km fel i QRB och felaktig bäring (QUJ).
  - I `parse_first_double()` (`space_weather.c`) byts `,` till `.` innan `atof()`, varpå decimaldelen klipps bort och ger fel tröskelvärdesfärger (t.ex. LUF `5,5` $\rightarrow$ `5.0`).
- **Åtgärd:**
  1. Inför centrala locale-oberoende hjälpfunktioner i `src/util.c` (`parse_double_c()` och `format_double_c()`, t.ex. via `strtod_l(..., C_locale)` eller egen ASCII-parser, alternativt `setlocale(LC_NUMERIC, "C")` direkt efter `setlocale(LC_ALL, "")` i `main.c` om kommatecken aldrig ska krävas av `printf`/`strtod`).
  2. Använd alltid punkt (`.`) vid nätverksprotokoll, JSON, ADIF och DX-kluster.

### 1.2 Oinitierade stackpekare vid CSV/metadata-parsning (`SIGSEGV`)
- **Allvarlighetsgrad:** Kritisk
- **Filer & rader:** `src/dxcc_tool.c:447-475` (`cmd_update`) och `src/dxcc_tool.c:763-783` (`cmd_stat`)
- **Problem:** `char *f[10];` och `char *tokens[10];` är inte nollinitierade. Om en rad har färre än 9 kommatecken/kolon avbryts parsningsloopen med `break`, vilket lämnar mellanliggande pekare som oinitierat stackskräp som sedan skickas till `atoi()`/`atof()`/`strcasecmp()`.
- **Åtgärd:** Nollinitiera `char *f[10] = {0};` och `char *tokens[10] = {0};` samt verifiera att exakt 9 avgränsare hittades innan raden används.

### 1.3 Destruktiv ADIF-fallback skriver över `.sq3`-databasen vid `db_open()`-fel
- **Allvarlighetsgrad:** Kritisk
- **Filer & rader:** `src/main.c:306-319` (samt fallback-anrop till `save_all_qsos_adif(LOG_FILE, ...)` på rad `64, 74, 995, 1017, 1045, 1058, 1110, 1124, 1143, 1169, 1188, 1290`)
- **Problem:** `LOG_FILE` expanderar till `g_log_filename` (dvs. `~/.ueilogg/qsolog.sq3`). Om `db_open()` misslyckas (t.ex. låst/tillfälligt otillgänglig databas) faller programmet tillbaka på `load_qsos_from_adif(LOG_FILE, ...)` och skriver senare över den binära `.sq3`-filen med ADIF-text via `save_all_qsos_adif(LOG_FILE, ...)`.
- **Åtgärd:** Skriv aldrig ADIF till en `.sq3`-sökväg. Vid `db_open()`-fel: rapportera tydligt fel och avsluta utan att modifiera filen (eller använd uttryckligen `get_default_adif_file_path()` som fallback).

### 1.4 Risk för total dataförlust vid ADIF-import/QRZ-synk och okontrollerade SQLite-transaktioner
- **Allvarlighetsgrad:** Kritisk
- **Filer & rader:**
  - `src/settings.c:537-545` (`import_qsos_from_memory`)
  - `src/db.c:266-293` (`db_delete_marked`), `src/db.c:360-386` (`db_batch_insert`), `src/db.c:439-501` (`db_sanitize_all_utf8`)
- **Problem:**
  - `import_qsos_from_memory()` anropar `db_clear_all_qsos()` följt av `db_batch_insert()` utan gemensam transaktion och utan felkontroll. Ett fel eller krasch däremellan raderar hela loggen permanent.
  - I `db.c` ignoreras returvärden från `BEGIN TRANSACTION`, `sqlite3_step()` och `COMMIT`. Vid fel görs ingen `ROLLBACK`, vilket lämnar SQLite-anslutningen i ett låst transaktionstillstånd och returnerar framgång trots partiellt/misslyckat skrivresultat.
- **Åtgärd:**
  1. Kontrollera samtliga returvärden i `db_delete_marked`, `db_batch_insert` och `db_sanitize_all_utf8`; kör `ROLLBACK` och returnera `-1` vid fel.
  2. Skriv om `import_qsos_from_memory()` så att den enbart infogar nya poster i en atomisk transaktion (eller kör rensning + insättning i samma transaktion med `ROLLBACK` vid fel).

### 1.5 Out-of-bounds-läsningar med kraschrisk i `theme_editor.c` och `tui.c`
- **Allvarlighetsgrad:** Hög
- **Filer & rader:**
  - `src/settings.c:94-109` & `src/theme_editor.c:387-388, 446-451`
  - `src/tui.c:2062-2085`
- **Problem:**
  - `CUSTOM_THEME` i `station.conf` parsas med `sscanf()` utan kontroll av returvärde (`== 14`) eller intervall `[0, CUSTOM_PALETTE_SIZE - 1]`. `theme_editor.c:388` indexerar `PALETTE[color_idx].name` direkt utan gränskontroll.
  - `draw_main_screen()` läser `filtered_indices[idx]` i `while (*log_scroll_offset < selected_log_pos)` **innan** `*log_scroll_offset` och `selected_log_pos` klampas mot `[0, filtered_count - 1]`.
- **Åtgärd:**
  1. Validera `sscanf == 14` och klampa alla 14 färgindex vid inläsning i `settings.c` samt i `get_slot_val()` / använd `custom_theme_get_color_name()` i `theme_editor.c`.
  2. Klampa både `*log_scroll_offset` och `selected_log_pos` till `[0, filtered_count - 1]` före loopen på `src/tui.c:2062`.

---

## 3. Fas 2 – Trådsäkerhet, livscykel, säkerhet & Hamlib ABI (P1)

### 2.1 Detached bakgrundstrådar och `curl_global_cleanup()` (Use-After-Free vid avslut)
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/callbook.c:55, 424, 471-474, 575-578`, `src/qrz.c:54, 59-62, 625, 667-675`, `src/main.c:1838-1846`
- **Problem:** Både `callbook.c` och `qrz.c` skapar `PTHREAD_CREATE_DETACHED`-trådar och sätter bara en oskyddad `g_*_abort = 1` vid cleanup utan att invänta trådarna. `main()` kör därefter `curl_global_cleanup()` medan `curl_easy_perform()` fortfarande kan köra.
- **Åtgärd:** Inför `CURLOPT_XFERINFOFUNCTION` för omedelbar avbrytning på atomisk/mutex-skyddad `abort`-flagga, och vänta in aktiva trådar (via persistent worker-tråd med `pthread_join()` eller aktiv trådräknare + `pthread_cond_wait()`) innan `curl_global_cleanup()`.

### 2.2 `g_qrz_mutex` hålls låst över blockerande `curl_easy_perform()` (fryser TUI)
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/qrz.c:345-401, 554-567, 576-583, 698`
- **Problem:** `qrz_login_locked()` kör ett 6-sekunders nätverksanrop medan `g_qrz_mutex` är låst. Huvudtråden låser samma mutex i `poll_qrz_background_result()` varje frame.
- **Åtgärd:** Släpp `g_qrz_mutex` före `curl_easy_perform()` i inloggningen (använd en separat `g_qrz_login_mutex` eller lokal session-kopia) så att UI-tråden aldrig blockeras.

### 2.3 Blockerande nätverksanrop vid avslutning i `dxcluster.c` och `space_weather.c`
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/dxcluster.c:465, 469, 514-519, 534-567, 688, 740-756`, `src/space_weather.c:349-354, 376, 400, 439-451`
- **Problem:**
  - `dxcluster_stop()` kan blockera i 10–30+ s under `getaddrinfo()` och 5s `poll()` per IP-adress i `connect()`-loopen; flera `send()`-anrop saknar `MSG_DONTWAIT | MSG_NOSIGNAL`.
  - `space_weather_cleanup()` kan blockera i upp till 12 s på `curl_easy_perform()` som saknar `CURLOPT_XFERINFOFUNCTION`.
- **Åtgärd:** Dela upp `connect`-`poll()` i korta intervall (200 ms) med kontroll av stoppflagga, lägg till `MSG_DONTWAIT | MSG_NOSIGNAL` på alla `send()`, och lägg till `CURLOPT_XFERINFOFUNCTION` i `space_weather.c`.

### 2.4 Data races & ignorerade returvärden från `pthread_create()`
- **Allvarlighetsgrad:** Hög
- **Filer & rader:**
  - `src/rig_cat.c:792-817, 841, 1200` + `src/rig_settings.c:299, 681, 725, 898` + `src/settings.c:1180`: `g_hl.backends_loaded`, `rig_load_all_backends()`, `rig_list_foreach()` och `rig_set_debug()` anropas samtidigt från UI- och CAT-tråd utan mutex.
  - `src/rig_cat.c:56, 346, 1587-1591`: `g_trace_enabled` läses olåst i callback.
  - `src/dxcluster.c:36, 288, 622, 649, 714-728`: `g_my_call`, `g_my_grid`, `g_my_dxcc` och `g_cluster_running` läses/skrivs utan synkronisering.
  - `src/dxcluster.c:733-737` & `src/space_weather.c:429-434`: returvärdet från `pthread_create()` ignoreras (risk för `pthread_join()` på oinitierad `pthread_t`).
  - `src/space_weather.c:25, 382, 398, 446`: `g_sw_running` läses utan mutex/atomic.
  - `src/callbook.c:428-438`: `g_smcb_async.active = 0` ligger utanför `req_id`-kontrollen.
  - `src/qrz.c:609-620, 659-675`: trådargument skickas via delad struct i stället för allokerad per-tråd-argumentstruct.
- **Åtgärd:** Skydda Hamlib-modellistan med en dedikerad mutex (och cacha listan vid initiering), kopiera strängar under mutex i `dxcluster.c`, använd `_Atomic int` eller mutex för samtliga körflaggor, skicka per-tråd-argument i `qrz.c`, flytta `active = 0` in i `req_id`-blocket i `callbook.c`, och kontrollera returvärdet från alla `pthread_create()`-anrop.

### 2.5 Osäker ABI-fallback till oversionerad `libhamlib.so`
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/rig_cat.c:360-362`
- **Problem:** Om `libhamlib.so.4` saknas laddas oversionerad `libhamlib.so`, som kan peka på Hamlib 3 (32-bitars `rmode_t`) eller framtida Hamlib 5 med inkompatibel `struct rig_caps`-layout.
- **Åtgärd:** Ta bort fallbacken till oversionerad `libhamlib.so` (ladda enbart `"libhamlib.so.4"`), eller verifiera att `hamlib_version2` finns och börjar med `"Hamlib 4."`.

### 2.6 Världsläsbara filrättigheter (`0644`) på `station.conf` (QRZ-lösenord & API-nyckel)
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/settings.c:246-310` och `src/util.c:1452`
- **Problem:** `station.conf` skapas med `fopen(..., "w")` (`0644` med standard-umask) i `~/.ueilogg` (`0755`), vilket gör `QRZ_PASS` och `QRZ_API_KEY` läsbara för andra lokala användare.
- **Åtgärd:** Skapa `~/.ueilogg` med `0700`, skriv `station.conf` atomiskt via temporär fil öppnad med `open(..., O_WRONLY|O_CREAT|O_EXCL, 0600)` + `fchmod(fd, 0600)` + `rename()`, och skärp rättigheter på befintlig `station.conf` med `chmod(..., 0600)`.

---

## 4. Fas 3 – Inmatning, fil-/databasrobusthet & logikbuggar (P1/P2)

### 3.1 `get_wch()` saknar `KEY_CODE_YES`-kontroll (Unicode-tecken triggar funktionstangenter)
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/main.c:442-444` (och `KEY_*`-grenarna på rad `480..1765`), `src/file_dialog.c:418-514`, `src/theme_editor.c:424-458`, `src/tui.c:2313-2342`
- **Problem:** `input_res == KEY_CODE_YES` kontrolleras inte före jämförelse mot `KEY_*` (258–410). Vanliga Unicode-tecken i `U+0102–U+019A` tolkas som styrkommandon — t.ex. `Ē` (`U+0112` = `KEY_F(10)`) **avslutar programmet**, `ć` = Backspace, `č` = `F5`, `Č` = `F4`, `š` = `Shift+Tab`, `Ŋ` = `DEL`.
- **Åtgärd:** Inför `int is_key = (input_res == KEY_CODE_YES);` i samtliga inmatningsloopar (och sätt `is_key` korrekt för syntetiserade mushändelser) och kräv `is_key` vid alla `KEY_*`-kontroller.

### 3.2 `callbook.c`: `if (res_found)` sväljer `-1` (död fallback-kod & förgiftad cache) + URL-encoding
- **Allvarlighetsgrad:** Hög
- **Filer & rader:** `src/callbook.c:137-145, 265-293, 329-331, 361-367, 426, 523-562`
- **Problem:**
  - `if (res_found)` är sant även för `-1` (SSA-blockering), vilket gör `else if (res_found == -1)` (fallback till QRZ) till oåtkomlig död kod, visar trasig status `"SMCB: , "` och förgiftar cachen i `lookup_smcb_cache()`.
  - `query_call` (inkl. `alt_call` från HTML) och Base64-strängen `token_b64` interpoleras i URL:en utan `curl_easy_escape()`.
  - Tillfälliga nätverksfel cachas permanent som "Ingen träff" (samma mönster finns i `src/qrz.c:447-450, 571-594` och `src/qrb.c:256-275`).
- **Åtgärd:** Ändra till `if (res_found == 1)` i både `poll_smcb_background_result()` och `lookup_smcb_cache()`, URL-koda parametrar med `curl_easy_escape()` (samt validera `alt_call`), och cacha aldrig negativa resultat vid nätverksfel/timeout/HTTP-fel i `callbook.c`, `qrz.c` och `qrb.c`.

### 3.3 `dxcc_tool.c`: trasig `~tz~`-strippning, trunkerade alias > 4095 B, destruktiv skrivning m.m.
- **Allvarlighetsgrad:** Hög / Medel
- **Filer & rader:** `src/dxcc_tool.c:381-383, 484-492, 561-648, 758-761, 1074-1107`
- **Problem:**
  - `clean_token()` saknar `src++` efter `*src == '~'`, så `while (*src && *src != '~')` körs 0 gånger och tidszonsvärdet blir kvar i nyckeln (t.ex. `VO1~-3.5~` $\rightarrow$ `VO1-3.5`).
  - `aliases_buf[4096]` trunkerar stora entiteter (t.ex. `K`, `UA`) tyst mitt i ett token.
  - `cmd_update()` kontrollerar inte att `entity_count > 0`, flyttar `dxcc.txt` till `.bak` innan ny fil öppnats och kontrollerar varken `ferror()` eller `fclose()`.
  - `cmd_lookup()` saknar versalkonvertering och snedstrecks-/portabelhantering (`SM5UEI/OH0` $\rightarrow$ Sverige).
  - `cmd_stat()` kontrollerar `strncmp(p, "# Källa:", 8)` fast strängen är 9 bytes i UTF-8 (`ä` = 2 bytes), vilket lämnar kvar ett kolon.
- **Åtgärd:** Lägg till `src++;` i `~`-grenen, allokera aliasbufferten dynamiskt, skriv atomiskt via `.tmp` med `entity_count > 0` + `ferror()`/`fclose()`-kontroll, återanvänd `dxcc.c`-logik i `cmd_lookup()` och byt längd `8` till `9` i `cmd_stat()`.

### 3.4 `file_dialog.c`: `.adi` tvingas på CSV-filer + oläsbar katalog + `qsort`-komparator
- **Allvarlighetsgrad:** Hög / Medel
- **Filer & rader:** `src/file_dialog.c:44-45, 485, 541-549, 564-572`
- **Problem:**
  - `ensure_adif_extension()` lägger alltid till `.adi` även när `ext_filter` är `".csv"` (från CSV-export i `settings.c:1734`).
  - Vid byte till oläsbar katalog (`EACCES`) lyckas `realpath()`, varpå gamla objekt frigörs och `load_dir_items()` misslyckas utan återställning — användaren fastnar utan `".."`.
  - `cmp_file_dialog_item()` bryter mot irreflexivitet för `".."` (`cmp("..", "..") == -1`).
- **Åtgärd:** Ersätt `ensure_adif_extension()` med generell `ensure_default_extension(..., ext_filter)`, ladda ny katalog i temporära variabler före byte, och returnera `0` när båda posterna är `".."`.

### 3.5 `db.c`, `logg.c`, `settings.c` & `dxcc.c`: databas-, fil- och ADIF-robusthet
- **Allvarlighetsgrad:** Hög / Medel
- **Filer & rader:**
  - `src/db.c:55-84, 132-160, 388-402, 415-418`: Saknad `sqlite3_busy_timeout()`, `db_load_all_qsos()` kontrollerar inte `rc == SQLITE_DONE`, `db_count_qsos()` returnerar `0` vid step-fel vilket kan trigga dubblettmigrering i `db_migrate_from_adif()`.
  - `src/logg.c:334-380, 411-416, 446-457, 544-552, 1082-1099` & `src/logg.h:91-102`: Saknad `ferror`/`fclose`-kontroll och icke-atomisk skrivning i ADIF-sparning; `try_save_current_qso()` skriver över minneslistan innan `db_update_qso()` lyckats; blind `<EOH>`-sökning i headerlösa ADIF-filer; `MODE` skriver över tidigare `SUBMODE`; `qso_list_push()` sväljer OOM; fel returvärdesdok i `logg.h`.
  - `src/settings.c:70-77, 246-310, 326-327, 422-514, 568-574, 603-640, 671-764, 2111-2119` & `src/settings.h:28, 100`: Icke-atomisk skrivning och saknad `ferror`/`fclose`-kontroll i `save_station_settings()`, `export_qsos_adif()` (markerar `handled = 1` före skrivfelkontroll) och `export_qsos_csv()`; radlängdsgräns 255 B och saknad nyradssanering i `station.conf`; `import_qsos_from_memory()` ignorerar `content_len` och sväljer OOM; `import_qsos_from_adif()` maskerar `ftell() < 0`; `clear_log_book()` ignorerar DB-fel och nollställer inte `qso->id`.
  - `src/dxcc.c:242-248, 268-273`: Slash-prefixmatchning saknar gränskontroll (`3D2/CA1ABC` matchar `3D2/C`) och `match_exact_dxcc()` hoppas över för slash-delar.
- **Åtgärd:** Inför `sqlite3_busy_timeout(s_db, 5000)`, strikt felkontroll i `db_load_all_qsos`/`db_count_qsos`/`db_migrate_from_adif`, atomisk skrivning + `ferror`/`fclose`-kontroll i alla filskrivare, korrekt ADIF `<EOH>`/`SUBMODE`/`content_len`-hantering, `qso_list_push()` returvärde, samt gränskontroll på slash-prefix och `match_exact_dxcc()` i `dxcc.c`.

### 3.6 `rig_cat.c` & `rig_settings.c`: `/dev/serial/by-id/`-trunkering, väggklocka & CAT-logik
- **Allvarlighetsgrad:** Hög / Medel
- **Filer & rader:**
  - `src/rig_cat.h:66`, `src/rig_cat.c:1030-1035, 1078` & `src/rig_settings.c:480, 496-497`: `%.100s` i `char[128]` trunkerar långa `/dev/serial/by-id/`-namn så `stat()`/`rig_open()` misslyckas med `ENOENT`.
  - `src/rig_cat.c:1004-1009, 1279, 1339-1352, 1420-1432`: `gettimeofday()` och `CLOCK_REALTIME` i `pthread_cond_timedwait()` kan frysa CAT-pollning vid NTP-tidshopp bakåt.
  - `src/rig_cat.c:265, 274`: Negativt tal från `atoi()` blir `SIZE_MAX` i `g_parse_expected`.
  - `src/rig_cat.c:1112-1114, 1200, 1357-1405`: `eff_m <= 0` normaliseras inte före modelluppslag; `frc == RIG_OK && freq <= 0` loggar `"Command completed successfully"`.
  - `src/rig_settings.c:70-77, 111-119, 189-254, 656, 893-904, 1008-1020` & `src/rig_settings.h:24`: Fel port behålls vid växling `rigctld` $\rightarrow$ `flrig` och `localhost:*` $\rightarrow$ `SERIAL`; `draw_rig_debug_box()` fyller `vis[128]` framifrån och klipper de nyaste paketen; `Esc` ångrar inte ändringar (strider mot `rig_settings.h:24`); `find_timing_idx()` faller tillbaka till index `1` (`50 ms`) i stället för `3` (`250 ms`).
- **Åtgärd:** Utöka portbuffertar till minst `256` bytes (och `512`/`PATH_MAX` i skanner), byt till `CLOCK_MONOTONIC` för både `now_ms()` och `g_rig_cond`, validera `exp > 0`, bygg `vis` bakifrån i `draw_rig_debug_box()`, fixa portbyte vid `conn_type`-växling, och samordna `Esc`-beteende/dokumentation.

### 3.7 Nätverks-, protokoll- och beräkningsbuggar (`dxcluster.c`, `qrz.c`, `space_weather.c`, `qrb.c`)
- **Allvarlighetsgrad:** Hög / Medel / Låg
- **Filer & rader:**
  - `src/dxcluster.c:277-278, 447-489, 514-579, 608-685`: `POLLERR`/`POLLHUP` utan `POLLIN` ger 100% CPU busy-loop; port 23-fallback körs bara vid DNS-fel i stället för `connect()`-fel; ignorerade `send()`-returvärden & 1-slots utbuffert; tillståndslös Telnet IAC-parser hanterar inte delade paket eller `IAC SB ... IAC SE`.
  - `src/qrz.c:840-842, 934-955`: `post_fields[2560]` kan tyst trunkera URL-kodad ADIF och `qrz_build_adif_record()` kan utelämna `<EOR>`.
  - `src/space_weather.c:155-158, 209-330, 308, 358-360`: `parse_space_weather_html()` returnerar alltid `1` även på felsidor (skriver över giltig data med `"-"` och sätter 10 min retry); UB i `sec + 800`; `dx_nvis_tone` sätter `SW_TONE_WARN` i stället för `SW_TONE_BAD`.
  - `src/qrb.c:44, 115-118, 129-141, 242-243, 322-333, 383-385, 471-474`: Haversine utan clamping av `a <= 1.0` ger `NaN` (`0 km`) vid antipoder; `url[256]` trunkerar QTH med UTF-8-tecken; samma punkt ger falsk bäring `"0°"`; 8-teckens lokatorer avvisas.
- **Åtgärd:** Hantera `POLLERR|POLLHUP|POLLNVAL` och flytta port 23-fallback till efter `connect()` i `dxcluster.c`; dynamisk `post_fields` och reserverat `<EOR>` i `qrz.c`; HTTP 200-kontroll och validering i `space_weather.c`; klampa `a` till `[0.0, 1.0]`, öka `url` till `512` B, hantera 0 km-bäring och 8-teckens lokatorer i `qrb.c`.

---

## 5. Fas 4 – Gränssnitt, UTF-8, fokus & layoutbuggar (P2/P3)

### 4.1 Hjälpdialogen (`src/help.c`)
- **Allvarlighetsgrad:** Hög / Medel
- **Filer & rader:** `src/help.c:70, 134, 166, 200, 250, 284, 367-372, 399-414, 423-475, 503-513`
- **Problem:**
  - Hårdkodade `line_count`-värden i `HELP_TOPICS` är för låga på 4 flikar (klipper bort dokumentation) och för höga på 2 flikar (blankrader & fel skrollprocent).
  - Flikarna `[6] Inställningar`, `[7] Rymdväder` och `[8] Radio` får aldrig plats i den 86-kolumners breda flikraden (varken synliga eller klickbara), och `strlen()` används i stället för `utf8_display_width()`.
  - Byte-baserad UTF-8-klippning (`%-.*s`) och oklippt bottenrad som skriver över högra ramen / `[100%]` på 80-kolumners terminal.
- **Åtgärd:** Räkna rader dynamiskt till `NULL`-sentinel, använd `utf8_display_width()` och skrollande/tvåradig flikrad med matchande mus-hitboxes, samt använd `utf8_pad_or_clip()` och klampa dialogstorlek mot `COLS`/`LINES`.

### 4.2 Huvudskärm, fokus, dropdown & hitboxes (`src/main.c`, `src/tui.c`)
- **Allvarlighetsgrad:** Hög / Medel / Låg
- **Filer & rader:**
  - `src/main.c:418-426, 710-724`: Fokus fastnar i `FOCUS_CLUSTER` när DX-klustret döljs eller terminalen krymps (`COLS < 74`).
  - `src/main.c:1567-1574`: Band-dropdown placeras 14 kolumner för långt åt vänster när DX-klustret är synligt.
  - `src/main.c:1754-1764, 1828-1834`: Backspace vid position 0 nollställer `field_fresh`; avslutning under QSO-redigering skriver över `last_freq`/`last_band`/`last_mode`.
  - `src/tui.c:1419-1479, 1885-1940`: Både `draw_space_weather_box()` och inmatningsformuläret ritar utanför ramen/terminalen på smala skärmar (`60–80` kolumner, särskilt med DX-kluster aktivt).
  - `src/tui.c:1841-1865`: `clock_badge`-hitbox är förskjuten 2 kolumner åt höger.
  - `src/tui.c:994-995, 1879, 2123, 2134, 2143`: Byte-baserad UTF-8-klippning av `status_msg`; saknad maxbredd för `call`, `mode` och QSO-nummer `>= 1000`; för liten `clipped[64]` i `draw_progress_modal()`.
  - `src/tui.c:303, 926-934`: `CP_TOPBAR_CAT_OFF` blir vit på vit (osynlig) i tema 1 på 8-färgers terminal.
- **Åtgärd:** Återställ `focus_mode` när klustret döljs/krymps, använd delad `main_x`/`main_w`-beräkning för band-dropdown, anpassa kolumnpositioner och klippning i `draw_space_weather_box()`/formulär/loggtabell, korrigera `clock_badge.x1`, öka `clipped[256]`, och skydda `cat_off_fg == tb_bg`.

### 4.3 UTF-8- och verktygsfunktioner (`src/util.c`)
- **Allvarlighetsgrad:** Medel / Låg
- **Filer & rader:** `src/util.c:39-50, 550-557, 723-730, 1018-1027, 1097-1186, 1326-1330`
- **Problem:**
  - `sanitize_to_utf8()` klipper på rå byte-gräns vid `copy_str` och kan dubbelkoda långa giltiga UTF-8-strängar (>511 B) vid avklippta 3-/4-bytessekvenser.
  - `utf8_pad_or_clip()` lämnar tom utbuffert om `d_idx + clip_len >= dest_sz`.
  - `parse_tz_offset_seconds()` avvisar `"UTC"`/`"GMT"` utan offset (och saknar NULL-kontroll för `offset_sec_out`).
  - Stora frekvenstal ger UB vid `(unsigned long)mhz`; `curl_write_cb()` saknar NULL-kontroll, overflow-skydd och maxgräns.
- **Åtgärd:** Backa bort ofullständiga UTF-8-sekvenser i `sanitize_to_utf8()`, kopiera teckenvis upp till `dest_sz` i `utf8_pad_or_clip()`, acceptera ren `"UTC"`/`"GMT"`, gränskontrollera `mhz` och sätt maxgräns (t.ex. 8 MB) i `curl_write_cb()`.

### 4.4 Inställningar, radioinställningar, färgprofilseditor & fildialog
- **Allvarlighetsgrad:** Medel / Låg
- **Filer & rader:**
  - `src/settings.c:921-956, 985-1001, 1068-1074, 1232-1262, 1285-1312, 1477-1515, 1972-1985, 2071-2075`: Överlappande rader mot status/footer och oklippt text; `run_theme_dropdown()` ignorerar scroll/skärmhöjd; saknad NULL-kontroll efter `strdup()` i `run_db_picker_dropdown()`; `orig_db_name` uppdateras inte efter F7 och `edit` sparas i förtid vid F4.
  - `src/rig_settings.c:310-389, 530-604, 612, 750-803`: Portskannern saknar vertikal scrollning; 20 Hz onödig omfiltrering/omritning i modaler; sökfältet ritar över ramen på smal terminal; fält överlappar dialout-rad vid `LINES < 20`.
  - `src/theme_editor.c:225-354, 371-420, 471-487`: `apply_custom_theme_pairs()` uppdaterar inte `CP_TOPBAR_CAT_ON/OFF`; vänster/höger panel och bottenrad överlappar på `80x24`-terminaler.
  - `src/file_dialog.c:256-265, 280-289, 318, 366-369, 398-409, 483-495`: Negativa koordinater vid liten terminal, överlappande bottenrad, byte-baserad UTF-8-klippning av sökvägar/filnamn och kvarstående `fname_cursor_pos` efter `trim_str()`.
- **Åtgärd:** Inför scrollning i portskannern, `need_redraw`-flaggor i modaler, konsekvent `utf8_pad_or_clip()` + bredd-/höjdklampning i samtliga dialoger, NULL-kontroller på `strdup()`, synkad `orig_db_name` och CAT-färgpar i `apply_custom_theme_pairs()`.

---

## 6. Fas 5 – Byggsystem, portabilitet & paketering (P2/P3)

- **`configure:340, 533-534, 562` (Hög):** `mktemp` med suffix efter `XXXXXX` kraschar på BusyBox/Alpine. $\rightarrow$ Byt till en gemensam `mktemp -d` + `trap 'rm -rf "$_tmp_dir"' EXIT INT TERM`.
- **`Makefile:37` (Hög):** Icke-portabel GNU `sed`-syntax (`\+`) i `APP_VERSION` ger tom version på BusyBox/BSD. $\rightarrow$ Byt `\+` till POSIX `\{1,\}` (som i `configure:31`).
- **`packaging/deb/control.in:7` (Medel):** `libhamlib4t64 | libhamlib4` ligger i `Depends:` trots mjuk `dlopen`-laddning. $\rightarrow$ Flytta till `Recommends:`.
- **`configure:453-461, 647` (Medel):** `--enable-debug` ignoreras tyst om `CFLAGS` är satt i miljön. $\rightarrow$ Lägg till `-g -O0 -DDEBUG` även när `CFLAGS` är satt (eller varna).
- **`Makefile:44, 105-108, 118, 158-163` & `configure:607-612` (Medel):** Ocitierad `$(RPM_TOPDIR)` (kraschar vid mellanslag i sökväg); `make install` strippar alltid (även vid debug) och `config.mk` låser `BINDIR` m.fl. så `make install PREFIX=...` ignoreras. $\rightarrow$ Citera `$(RPM_TOPDIR)`, flytta `$(STRIP)` till `install-strip`, och referera till `$(EXEC_PREFIX)`/`$(DATAROOTDIR)` i `config.mk`.
- **`install_dependencies.sh:293, 298, 455` (Medel):** Hårda paketkrav på `pkgconf-pkg-config` (saknas på RHEL 7), `hamlib-devel` (EPEL) och `hamlib-dev` (Alpine community) avbryter hela installationen. $\rightarrow$ Kontrollera tillgänglighet och installera Hamlib som valfritt separat steg.
- **`packaging/install.sh:108-119, 280-286` (Medel/Låg):** `--user --prefix=/custom` splittrar datafiler till `~/.local/share` (och `--uninstall` kan radera fel filer); `ldconfig` hittas inte utan `/sbin` i `PATH`. $\rightarrow$ Sätt `XDG_DATA="$PREFIX/share"` när `--prefix` angivits och kolla `/sbin/ldconfig`.
- **`configure:248-257, 490-491, 521-522` (Låg):** Tillåt inte inledande siffra i `VAR=VÄRDE` (`[0-9]*`); placera användarens `LDFLAGS` före `-l`-biblioteken.

---

## 7. Verifierings- och testplan

Efter genomförda åtgärder ska följande verifiering utföras:

1. **Kompilering med strikta varningar & sanitizers:**
   - Bygg och kör testsviten med `-fsanitize=address,undefined` (ASan/UBSan) samt `-fsanitize=thread` (TSan) för att verifiera frånvaro av minnesfel, UB och data races.
   - Kompilera med `-Wall -Wextra -Wshadow -Wformat=2 -Wnull-dereference`.
2. **Nya automatiserade regressionstester i `tests/test_main.c`:**
   - `LC_NUMERIC=sv_SE.UTF-8` (komma-locale): verifiera `dxcluster_parse_line()`, `dxcluster_send_spot()`, `parse_first_double()` och OSM-koordinatparsning.
   - `dxcc_tool`: `clean_token()` med `~tz~`, trasiga CSV/`@E:`-rader med färre än 9 fält, `cmd_lookup()` med portabelsignaler (`SM5UEI/OH0`).
   - `db.c` & `settings.c`: transaktionsrollback vid fel, `db_count_qsos()`/`db_migrate_from_adif()`, ogiltiga `CUSTOM_THEME`-index (`-1`, `99`), filrättigheter `0600` på `station.conf`.
   - `callbook.c`: `res_found == -1` triggar QRZ-fallback och förgiftar inte cachen.
   - `logg.c` & `dxcc.c`: ADIF `SUBMODE` före `MODE`, headerlös ADIF med `<EOH>` i kommentar, `3D2/CA1ABC` vs `3D2/C`.
   - `qrb.c`: antipodiska koordinater (ingen `NaN`/`0 km`), samma punkt (`quj == "-"`), 8-teckens lokatorer.
   - `util.c`: `sanitize_to_utf8()` på avklippta 3-/4-bytessekvenser, `utf8_pad_or_clip()` med liten målbuffer, `parse_tz_offset_seconds("UTC")`.
   - `help.c`: verifiera att samtliga flikars radantal och bredd hanteras dynamiskt utan trunkering.
3. **Manuell TUI-verifiering:**
   - Testa i terminalstorlekar `60x24`, `80x24` och `120x35` både med och utan DX-kluster öppet (huvudskärm, Inställningar `F12`, Radio `F4`, Färgprofilseditor `F7`, Fildialog, Hjälp `F9`).
   - Mata in Unicode-tecken i `U+0102–U+019A` (t.ex. `Ē`, `ć`, `č`, `š`) i QSO-formuläret och fildialogen och bekräfta att inga funktionstangenter utlöses.
   - Testa snabb avstängning (`F10`) medan DX-kluster, rymdväder, QRZ och CAT-tråd är aktiva.
