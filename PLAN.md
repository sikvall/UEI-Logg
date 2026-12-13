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
- [x] **Shell-kommandoinjektion i `contest_open_in_editor()`** (`src/settings.c:2798-2819`): `system()` anropas med okvoterad `$EDITOR`/`$VISUAL` och `'%s'` runt `file_path`; enkelcitat i `$HOME` eller `.contest`-filnamn möjliggör godtycklig kommandoexekvering.
  - *Förslag:* Ersätt `system()` med `fork()` + `execlp(ed, ed, file_path, (char *)NULL)` (med fallback till `vi`) + `waitpid()`.
- [x] **Oinitierad stackbuffert (`calc_band[16]`) ger UB och korrupt banddata** (`src/logg.c:956-960`, `src/logg.c:1041-1045`, `src/util.c:786-793`): `resolve_band_from_freq()` lämnar `band_out` orörd vid ogiltig frekvens, så `calc_band[0] != '\0'` läser oinitierat stackminne och kan kopiera skräp till `qso->band`.
  - *Förslag:* Initiera `char calc_band[16] = "";` på båda ställena och nollställ `band_out[0] = '\0'` i `resolve_band_from_freq()` när `guessed == NULL`.
- [x] **Out-of-bounds pekararitmetik (C UB) i `extract_card_value()`** (`src/space_weather.c:86`): `pos > html + 250` bildar en pekare förbi strängens slut när `html` är kortare än 250 byte (UB / UBSan-krasch).
  - *Förslag:* Ändra till `((size_t)(pos - html) > 250) ? (pos - 250) : html`.
- [x] **Oskyddad skrivning och in-place-trunkering i ADIF-sparfunktioner** (`src/logg.c:385-431`): `save_all_qsos_adif()` öppnar loggfilen direkt med `"w"` (förstör befintlig logg vid krasch/full disk) och varken `save_all_qsos_adif()` eller `append_qso_adif()` kontrollerar `ferror(fp)` eller `fclose(fp)`.
  - *Förslag:* Skriv till temporärfil (`<fil>.tmp.<pid>`), kontrollera `ferror(fp)` och `fclose(fp) == 0` och byt ut atomärt via `rename()`. Kontrollera `ferror`/`fclose` även i `append_qso_adif()`.
- [x] **Icke-atomär backup/rename kan lämna användaren utan `dxcc.txt`** (`src/dxcc_tool.c:680-695`): `dxcc.txt` döps om till `.bak` innan `tmp_name` döps om till `dxcc.txt`. Om andra `rename()` misslyckas återställs aldrig `.bak`.
  - *Förslag:* Kopiera/hårdlänka backupen innan atomär `rename(tmp_name, dxcc_file)`, eller återställ `rename(bak_name, dxcc_file)` på felvägen.

## 2.2 Prio 1 - Viktiga att de löses inom kort
- [x] **Huvudloopen fryser UI 2–3 s varje tick vid misslyckad QTH-geokodning** (`src/main.c:730-734`): När `current_quj == "-"` och `current_qrb != "-"` anropas `compute_quj_str()` på varje loop-varv (40–250 ms), vilket blockerar på Nominatim HTTP-timeout vid offline/HTTP 429.
  - *Förslag:* Ta bort det ovillkorliga per-tick-anropet och beräkna i stället `current_quj` enbart när `current_qrb` faktiskt uppdateras (t.ex. via `poll_qrz_background_result()`).
- [x] **Contest S&P VFO-wipe raderar anropssignal direkt efter programmatisk QSY** (`src/main.c:665-679`, `1354-1359`, `1940-1944`): Val av DX-klusterspot, Ctrl+Pil eller formulär-QSY uppdaterar inte `last_cat_freq_hz`, så nästa CAT-poll triggar S&P VFO-wipe och tömmer anropssignalen.
  - *Förslag:* Uppdatera `last_cat_freq_hz` till målfrekvensen (eller undertryck VFO-wipe tills målfrekvensen nåtts) vid varje `rig_cat_qsy_async()`.
- [x] **Contest S&P VFO-wipe lämnar UTC-klockan frusen & CAT-modebyte ger fel markörposition** (`src/main.c:665-687`): VFO-wipe återställer inte `time_frozen = 0`, och `contest_update_sent_rst_for_mode()` uppdaterar inte `contest_sent_cursor_after_nr` när `59`/`599` ändrar längd.
  - *Förslag:* Sätt `time_frozen = 0` vid VFO-wipe och räkna om `contest_sent_cursor_after_nr` efter `contest_update_sent_rst_for_mode()`.
- [x] **Musklick på fält i Contest-läge kör DX-lägets leave-hanterare** (`src/main.c:919-930`): Anropar `apply_field_defaults_on_leave()` i stället för `contest_commit_field_on_leave()`, vilket triggar QRZ-uppslag och hoppar över contest-autofyll.
  - *Förslag:* Förgrena på `contest.enabled` så att `contest_commit_field_on_leave()` anropas i tävlingsläge.
- [x] **Öppna/stänga F12 i Contest-läge raderar påbörjad `contest_rcvd` / korrumperar redigerat QSO** (`src/main.c:1249-1263`): Villkoret `editing_index < 0` kör `contest_prepare_new_entry()` även när tävlingsläget redan var aktivt, och `!was_contest` skriver över ett redigerat QSO.
  - *Förslag:* Separera `editing_index >= 0` och `< 0` (som vid Ctrl+W) och kör endast `contest_prepare_new_entry()` vid faktisk regelförändring eller nytt läge när inget QSO redigeras.
- [x] **Contest-läge tömmer `contest_sent`/`contest_rcvd` även när `try_save_current_qso()` misslyckas** (`src/main.c:2345-2365`): Vid DB-fel bevaras `current_qso`, men contest-fälten nollställs ändå.
  - *Förslag:* Kontrollera om QSO:t faktiskt sparades (`log_list.count` ökade eller `editing_index` lämnade redigeringsläge) innan `contest_prepare_new_entry()` anropas.
- [x] **Inkonsekvent `filter_log`-kontroll i Contest-läge kastar ut `KEY_DOWN` ur `FOCUS_LOG`** (`src/main.c:150` vs `738-739`, `1041-1042`, `1393-1394`, `2579-2580`): `enter_log_focus_from_input()` stänger av `filter_log` i Contest-läge men huvudloopen gör det inte.
  - *Förslag:* Använd en gemensam hjälpfunktion med `!contest.enabled && station.filter_log` på alla fem ställen.
- [x] **`is_scandinavian_dxcc()` saknar svenska DXCC-namn (fel SAC-poäng)** (`src/contest.c:1272-1287`): `dxcc.txt` använder svenska namn (`Norge`, `Danmark`, `Åland`, `Märket`, `Island`, `Färöarna`, `Grönland`, `Björnön`), men funktionen kontrollerar mestadels engelska namn → nordiska QSO ger 2/3 p i stället för 0 p i SAC.
  - *Förslag:* Lägg till samtliga svenska namnvarianter i `is_scandinavian_dxcc()`.
- [x] **CQ-zon 40 mappas till Oceanien & zon 20 helt till Asien i Contest och WAC-statistik** (`src/contest.c:1250-1259`, `src/stats_view.c:150`): Zon 40 är Island/Grönland/Svalbard/Jan Mayen (EU/NA), aldrig Oceanien; zon 20 innehåller även europeiska länder (SV, LZ, YO m.fl.).
  - *Förslag:* Ta bort `|| cqz == 40` från Oceanien och använd exakt DXCC-kontinent (`# @E:` i `dxcc.c`) där tillgängligt.
- [x] **`contest_check_partial()` döljer `60m`, `2m` och `3cm` p.g.a. `strstr()` utan avgränsare** (`src/contest.c:1157`, `1179`): `"60m"` matchar inuti `"160m"`, `"2m"` i `"12m"` och `"3cm"` i `"13cm"`/`"23cm"`.
  - *Förslag:* Ersätt `strstr()` med en token-jämförelse som kontrollerar avgränsartecken.
- [x] **CQ-zon-multiplikatorer normaliserar inte inledande nollor (`"05"` vs `"5"`)** (`src/contest.c:1012`, `1378`): `"05"` och `"5"` på samma band räknas som två olika multiplikatorer.
  - *Förslag:* Tolka CQZ som heltal (`1..40`) före jämförelse och nyckelformatering (`"Z:%s:%d"`).
- [x] **`contest_compute_stats()` exkluderar inte dubblett-QSO:n från poängberäkningen** (`src/contest.c:1345-1453`): Dubbletter räknas in i `total_score` trots `rule->dupe_rule`.
  - *Förslag:* Håll reda på redan räknade QSO-nycklar enligt `rule->dupe_rule` och hoppa över poäng/multiplikatorer för dubbletter.
- [x] **`is_modifier_suffix()` saknar `/B` och `/R` i `dxcc.c`** (`src/dxcc.c:236-249`, `340-343`): `SM5UEI/B` matchas mot prefix `B` (Kina) och `SM5UEI/R` mot `R` (Ryssland).
  - *Förslag:* Lägg till `"B"`, `"R"` och `"T"` i `is_modifier_suffix()`.
- [x] **`dxcc_tool.c` hanterar inte snedstrecksprefix (`3D2/R`, `VP8/G`, `HK0/M`) eller numeriska suffix (`/0`–`/9`, `/J`)** (`src/dxcc_tool.c:1139-1193`): `cmd_lookup()` delar på `/` utan att först matcha regler med `/` och saknar siffersuffix i `is_mod`.
  - *Förslag:* Matcha `/`-regler före split (som i `dxcc.c:311-320`) och lägg till enskilda siffror samt `"J"` i `is_mod`.
- [x] **Inaktuell `orig_db_name` i `run_settings_modal()` bryter byte tillbaka till ursprungsdatabasen** (`src/settings.c:3650-3651`, `3767-3770`, `3878-3882`, `3949-3952`): `orig_db_name` uppdateras inte efter `save_and_apply_settings()` i tema-/toggle-hanterare, vilket kan lämna `station.conf` och öppen SQLite-DB helt osynkade.
  - *Förslag:* Uppdatera `orig_db_name` från `st->db_name` efter varje `save_and_apply_settings()`.
- [x] **`run_contest_setup_modal()` korrumperar gamla DB:n vid misslyckat DB-byte och tappar F12-ändringar vid DX-byte** (`src/settings.c:3027-3054`, `3753-3760`): `save_and_apply_settings()` returnerar `void`, så misslyckat DB-byte upptäcks inte och `contest_enabled=1` skrivs till fel databas.
  - *Förslag:* Låt `save_and_apply_settings()` returnera felstatus (`0`/`-1`), avbryt contest-aktivering vid fel, och spara/bevara F12-ändringar vid `CS_DX`.
- [x] **OOB/division med noll och tyst filöverskrivning vid ny tävling från mall** (`src/settings.c:2987-3016`): `rule_count == 0` ger `% 0` (SIGFPE), `rule_idx` klampas inte, `egen-tavling-N.contest` kan skriva över befintlig fil och `my_exch` uppdateras inte.
  - *Förslag:* Kontrollera `rule_count <= 0`, klampa `rule_idx`, välj första lediga filnamn (`access(..., F_OK) != 0`) och kopiera `sel_rule.my_exch`.
- [x] **Minnesläcka av `unescaped_copy` vid DB-fel i `import_qsos_from_memory()`** (`src/settings.c:831-839`, `945-956`).
  - *Förslag:* Anropa `free(unescaped_copy)` före `return -1` på rad 947.
- [x] **Saknad `KEY_CODE_YES`-kontroll på `get_wch()` i inställningsdialoger** (`src/settings.c:2319`, `2548`, `3242`, `3673`): Unicode-tecken i intervallet 258–511 kolliderar med ncurses `KEY_*` och utlöser navigering/radering/stängning.
  - *Förslag:* Kontrollera `input_res == KEY_CODE_YES || wch < 256` som i `run_contest_setup_modal()`.
- [x] **`Tab` i `run_file_dialog()` (Spara-läge) kan inte växla tillbaka från fillistan till filnamnsfältet** (`src/file_dialog.c:497-503`): Sätter alltid `focus_area = 1`.
  - *Förslag:* Växla `focus_area = 1 - focus_area` vid `ch == '\t'`.
- [x] **`O(N^2)`-prestandabugg vid inläsning av stora ADIF-filer** (`src/util.c:1302-1303`): `strlen(val_start)` skannar hela återstående filbufferten för varje enskild ADIF-tagg.
  - *Förslag:* Ersätt med `size_t byte_len = strnlen(val_start, (size_t)declared_len);`.
- [x] **`sanitize_to_utf8()` kapar mitt i flerbyte-UTF-8-tecken (orsakar mojibake)** (`src/util.c:1138-1142`, `1213-1219`): Rå byte-kapning lämnar ofullständiga UTF-8-sekvenser, som vid nästa körning utlöser Latin-1-fallback och dubbelkodar hela strängen.
  - *Förslag:* Trimma avslutande ofullständiga UTF-8-sekvenser efter kopiering och korrigera gränskontrollen i Latin-1-loopen.
- [x] **Fraktionsband (`1.25 m`, `1.25 cm`) korrumperas till `125 m`/`125M` och `125 cm`/`125CM`** (`src/util.c:921-961`): `format_band_display()` filtrerar bort decimalpunkten `'.'`.
  - *Förslag:* Tillåt en inre decimalpunkt `'.'` i sifferbufferten i `format_band_display()`.
- [x] **Off-by-one i loggtabellens radantal skriver över undre ramlinjen** (`src/tui.c:1420`, `2901`): `log_h - 2` används i stället för `log_h - 3` (som i contest-vyn), vilket skriver över ramens nederkant och gör PgUp/PgDn 1 rad för långt.
  - *Förslag:* Ändra `log_h - 2` till `log_h - 3` på båda ställena.
- [x] **Inmatningsformulär och rymdväderbox svämmar över högerkanten på smala terminaler** (`src/tui.c:1672-1732`, `2727-2780`): På 60–80 kolumner (särskilt med DX-kluster aktivt) ritas `Namn`/`QTH`/`QUJ` och kolumn 3 i rymdvädret utanför boxen/terminalen.
  - *Förslag:* Anpassa kolumnpositioner proportionellt för smala bredder, klampa aldrig fältbredd över tillgängligt utrymme och klipp alla värden med `utf8_pad_or_clip()`.
- [x] **`active_port[128]` / `fallback_by_id[128]` trunkerar långa `/dev/serial/by-id/`-sökvägar (oändlig reconnect-loop)** (`src/rig_cat.c:1208-1209`, `1277-1296`, `1350-1360`): `RigConfig.port` är 256 byte, men tråden kapar till 127 byte → `stat()` misslyckas direkt och kopplar ner/återansluter i evighet.
  - *Förslag:* Ändra buffertstorlekarna till `sizeof(local_cfg.port)` (256 byte).
- [x] **`run_port_scanner_modal()` saknar scrollning** (`src/rig_settings.c:551-634`): Portar med index `>= vis` ritas aldrig ut och kan inte väljas med mus eller ses med piltangenter.
  - *Förslag:* Lägg till `int scroll = 0` med samma scroll-logik som i `run_model_picker_modal()`.
- [x] **Tyst trunkering av ADIF och POST-body vid uppladdning till QRZ Logbook** (`src/qrz.c:836-847`, `905-907`, `1092-1115`): `adif_buf[1024]` expanderar upp till 3× vid URL-kodning (särskilt med `åäö`), vilket trunkerar `post_fields[2560]` och klipper `<EOR>` eller `%XX`.
  - *Förslag:* Allokera `post_fields` dynamiskt (`strlen(k) + strlen(a) + 64`), öka `adif_buf` till 2048 och reservera plats för `<EOR>` i `append_adif_tag_buf()`.
- [x] **`qrz_logbook_fetch()` tolkar HTTP-felsidor (HTML) som giltig ADIF och saknar OOM-kontroll på `strdup()`** (`src/qrz.c:1340-1434`): `CURLINFO_RESPONSE_CODE` kontrolleras inte; `<html>` matchas av `strchr(resp.data, '<')`, och `strdup()`-fel returnerar `NULL` med nollskild längd och status `1`.
  - *Förslag:* Kräv `http_code == 200`, verifiera giltig ADIF-struktur och kontrollera `strdup() != NULL`.
- [x] **Telnet NUL-byte (`\r\0`) och delade IAC-sekvenser klipper rader och tappar DX-spots** (`src/dxcluster.c:475-517`, `668-705`): `\0` släpps igenom till `line_acc`/`clean_buf` och trunkerar C-strängar; `handle_telnet_iac` saknar tillstånd över `recv()`-gränser och hanterar inte `IAC SB ... IAC SE`.
  - *Förslag:* Filtrera bort `\0` i `handle_telnet_iac` och radloopen, samt gör IAC-parsern tillståndsbaserad per anslutning inkl. subförhandling.
- [x] **`make dist` och `make release` faller när `dxcc.txt` saknas i rotkatalogen** (`Makefile:154`, `245`): Till skillnad från `install:` saknas `[ -f dxcc.txt ]`-skydd.
  - *Förslag:* Lägg till `@if [ -f dxcc.txt ]; then ... fi` i `dist:` och `release:`.
- [x] **Anpassad `--prefix`/`--datadir` skickas inte som `-DSYSTEM_DATA_DIR=...` till `CFLAGS`** (`configure:299`, `487`, `607`): Installerade datafiler under t.ex. `/opt/ueilogg` hittas inte vid körning.
  - *Förslag:* Lägg till `-DSYSTEM_DATA_DIR=\\\"${app_datadir}\\\"` i `FINAL_CFLAGS` (och motsvarande i `Makefile`).

## 2.3 Prio 2 - Viktiga men kan vänta
- [x] **Minne och DB hamnar i osynk om `db_update_qso()` / `save_all_qsos_adif()` misslyckas** (`src/logg.c:1081-1098`): `log_list->items[idx]` skrivs över innan DB-uppdateringen lyckats.
  - *Förslag:* Spara `QSO prev` och återställ vid fel, eller uppdatera minneslistan först efter lyckad DB-skrivning.
- [x] **`parse_double_c()` stödjer inte decimalkomma (`,`) trots kontraktet i `util.h`** (`src/util.c:165` vs `src/util.h:70`).
  - *Förslag:* Ändra `if (*p == '.')` till `if (*p == '.' || *p == ',')`.
- [x] **Float-till-heltal-overflow (UB) på extrema frekvenser** (`src/util.c:581-582`, `653-661`, `754-755`): `double` konverteras till `unsigned long`/`long` utan övre gränskontroll.
  - *Förslag:* Begränsa/avvisa orimliga frekvenser (`mhz < 1e12`, `lambda_m < 1e12`) före typkonvertering.
- [x] **`db_batch_insert()` returnerar `0` i stället för `-1` när DB är stängd** (`src/db.c:609`).
  - *Förslag:* Returnera `-1` om `s_db == NULL` eller `count > 0 && qsos == NULL`.
- [x] **Icke-trådsäkra `static`-buffertar i sökvägshjälpare och oskyddad `g_my_call`-läsning** (`src/util.c:1464-1729`, `src/dxcluster.c:293-312`).
  - *Förslag:* Märk statiska sökvägsbuffertar med `_Thread_local` och kopiera `g_my_call` under `g_cluster_mutex`.
- [x] **`utf8_encode_wchar()` skriver ogiltig UTF-8 om `out_sz < MB_CUR_MAX + 1`** (`src/util.c:320-335`).
  - *Förslag:* Koda först till lokal `char tmp[MB_LEN_MAX]` via `wcrtomb` och kopiera endast om resultatet ryms i `out_sz`.
- [x] **Obegränsad `CURLOPT_FOLLOWLOCATION` tillåter HTTPS→HTTP-nedgradering med inloggningsuppgifter** (`src/qrz.c:398, 467, 1129, 1261, 1338`, `src/space_weather.c:371`).
  - *Förslag:* Sätt `CURLOPT_REDIR_PROTOCOLS_STR` till `"https"` och `CURLOPT_MAXREDIRS` till `3L`.
- [x] **Race condition vid samtidig QRZ-sessionstimeout ogiltigförklarar ny sessionsnyckel** (`src/qrz.c:609-630`).
  - *Förslag:* Kontrollera under `g_qrz_login_mutex` om `g_qrz_session_key` redan uppdaterats jämfört med `active_key` innan ny inloggning görs.
- [x] **`dxcluster_get_spots()` stänger av bandfiltrering för band utanför `BAND_OPTIONS`** (`src/dxcluster.c:237-251`): T.ex. `630 m` eller `2200 m` ger `filter_band_idx == -1` och visar alla band.
  - *Förslag:* Fall tillbaka på `strcasecmp(g_spots[i].band, band_filter) != 0` när `band_filter` är icke-tom men inte finns i `BAND_OPTIONS`.
- [x] **Utgående DX-spots tappas vid `EAGAIN`/täta anrop och login-`send()`-fel ignoreras** (`src/dxcluster.c:626-678`).
  - *Förslag:* Kontrollera returvärden från `send()`, behåll ej skickat kommando vid `EAGAIN` och överväg en liten ringbuffert.
- [x] **Möjlig oändlig busy-loop vid fel från `pthread_cond_timedwait` i rymdväderstråden** (`src/space_weather.c:416-423`).
  - *Förslag:* Kontrollera returvärdet från `clock_gettime()` och bryt loopen vid valfritt `rc != 0`.
- [x] **`pthread_cond_timedwait` i `rig_cat.c` använder `CLOCK_REALTIME` i stället för `CLOCK_MONOTONIC`** (`src/rig_cat.c:42`, `1551-1563`): Bakåthopp i systemklockan (NTP) fryser CAT-pollingen.
  - *Förslag:* Initiera `g_rig_cond` med `pthread_condattr_setclock(..., CLOCK_MONOTONIC)`.
- [x] **`rig_cat_stop()` inkrementerar inte `seq` och rensar inte gamla snapshot-fält** (`src/rig_cat.c:1266-1273`, `1388-1401`, `1654-1658`): Kan missa UI-uppdatering och trigga oönskad `RIG_OP_TUNE` efter omkonfigurering.
  - *Förslag:* Öka `g_rig_snap.seq++` i `rig_cat_stop()` och nollställ frekvens-/band-/mode-fält vid stopp och `need_reconf`.
- [x] **`open_rig_from_config()` accepterar ogiltiga CI-V-adresser med efterföljande skräptecken** (`src/rig_cat.c:1093-1097`): T.ex. `"9G"` tolkas som `0x09`.
  - *Förslag:* Kräv `*endp == '\0'` efter `strtoul()`.
- [x] **CAT-debugbuffert tappar flerraders paket >256 byte och nyaste poster i `draw_rig_debug_box()`** (`src/rig_cat.c:302-353`, `src/rig_settings.c:204-268`).
  - *Förslag:* Klampa `g_parse_expected` till `sizeof(g_parse_buf)` i stället för `0`, och bygg de synliga raderna i `draw_rig_debug_box()` bakifrån (nyast först).
- [x] **Växling av `conn_type` lämnar fel port/adress & modell-/portmodaler ritar om i 20 Hz** (`src/rig_settings.c:344-409`, `560-587`, `1051-1063`).
  - *Förslag:* Byt standardport även mellan `rigctld` (`4532`) och `flrig` (`12345`) samt från `localhost:` till `/dev/ttyUSB0`; använd `timeout(-1)` (eller dirty-flagga) i modalerna.
- [x] **`load_station_settings()` använder `char line[256]` (för liten för `RIG_PORT=` på 256 tecken)** (`src/settings.c:79-80`).
  - *Förslag:* Öka till `char line[1024]` (som i checksumma-funktionerna).
- [x] **Okontrollerade skrivfel, `strdup()`-NULL och `SET_FLD_CLEAR_LOG`-tillstånd i `settings.c`** (`src/settings.c:1193-1194`, `2458-2496`, `3598-3604`, `3917-3930`): `export_qsos_csv()` och `save_and_apply_settings()` ignorerar skrivfel; `run_db_picker_dropdown()` saknar NULL-kontroll på `strdup()`; rensning av logg nollställer inte `qso->id` och avbryt återställer `st->theme` i stället för `edit.theme`.
  - *Förslag:* Kontrollera `ferror`/`fclose` och returvärden, kontrollera `strdup()`, nollställ `qso->id = 0` och använd `edit.theme` vid avbryt.
- [x] **`contest_format_qso_sent/rcvd()` placerar `RST` fel vid `NR`-först-mallar med >2 tokens & saknat `buf_sz == 0`-skydd** (`src/contest.c:599`, `849-894`).
  - *Förslag:* Emittera tokens i mallens faktiska ordning och lägg till `|| buf_sz == 0` på rad 599.
- [x] **QRB/QUJ-kantfall: `"0°"` vid 0 km, icke-numerisk `distance` → `"0"` och QTH-cache som aldrig evikterar** (`src/qrb.c:192-198`, `462-466`, `501-504`).
  - *Förslag:* Returnera `"-"` i `format_quj_display()` när avstånd `< 0.05` km, använd `strtol()` i `format_qrb_display()` och ringbuffert-eviktering i `store_qth_cache()`.
- [x] **Band-dropdown i Contest-läge ritar om DX-skärmen bakom popupen** (`src/tui.c:3205-3275`).
  - *Förslag:* Skicka med `const ContestState *contest` till `run_band_dropdown()` och sätt `mv.contest`.
- [x] **UTF-8 byte-trunkering (`%.*s` / `%-20s`) klipper flerbytetecken och förskjuter staplar** (`src/tui.c:2114, 2297, 2392, 2420, 2721`, `src/stats_view.c:1103-1104`).
  - *Förslag:* Använd `utf8_pad_or_clip()` för kolumnbaserad klippning och utfyllnad.
- [x] **`draw_progress_modal()` tappar färg/fetstil efter `draw_box_with_title()` & oklippta `call`/`mode` i loggtabell** (`src/tui.c:1046-1061`, `2982`, `2991`).
  - *Förslag:* Aktivera attribut igen före `mvprintw` i progressmodalen och använd precision (`%-10.10s`, `%-4.4s`, `%6.6s`) i loggtabellen.
- [x] **`show_statistics_view()` saknar skydd mot mycket små terminalfönster** (`src/stats_view.c:1217-1227`, `1354-1360`).
  - *Förslag:* Lägg till minimistorlekskontroll (`LINES < 12 || COLS < 40`) och klampa aldrig `inner_w` större än `dialog_w - 6`.
- [x] **Layout-, UTF-8- och trunkeringsbuggar i `file_dialog.c` och `theme_editor.c`** (`src/file_dialog.c:274-307, 384-428, 511-517, 609-613`, `src/theme_editor.c:310-377, 408-448, 500-516`): Undre ramlinje skrivs över, smala terminaler/resize hanteras inte, UTF-8 kapas på byte-gräns och för långa filsökvägar returneras tyst trunkerade.
  - *Förslag:* Justera `bot_y`, klampa mot `LINES`/`COLS`, använd `utf8_pad_or_clip()`, räkna om popup-koordinater i loopen och kontrollera `snprintf`-returvärde i `run_file_dialog()`.
- [x] **Contest-markör återställs vid fokusbyte & nätverksanrop kan triggas vid programavslut** (`src/main.c:993-999, 1056-1062, 1402-1408, 2118-2123, 2669-2674`).
  - *Förslag:* Använd en hjälpfunktion för contest-markör vid återkomst till `FOCUS_INPUT` och normalisera enbart `FLD_FREQ`/`FLD_BAND`/`FLD_MODE` vid avslut.
- [x] **Användarens `LDFLAGS` placeras efter `-l`-bibliotek i `configure`** (`configure:527-528`): Flaggar som `-Wl,--as-needed` får ingen verkan.
  - *Förslag:* Placera `${LDFLAGS:-}` före biblioteksflaggorna i `FINAL_LDFLAGS` och `FINAL_TOOL_LDFLAGS`.

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid
- [x] **Hårdkodad utvecklarsökväg (`/home/anders/Documents/UEI-Logg/dxcc.txt`) & förutsägbart tempfilsnamn** (`src/util.c:1652-1654, 1712`, `src/dxcc.c:158-160`).
  - *Förslag:* Ta bort den hårdkodade sökvägen och inkludera `getpid()` + längdkontroll i `copy_file_contents()`.
- [x] **`rig_cat_format_freq_mmmm_kkk()` saknar `isfinite()`-skydd mot `NaN`/`Inf`** (`src/rig_cat.c:546-556`).
  - *Förslag:* Ändra villkoret till `if (!isfinite(freq_hz) || freq_hz <= 0.0)`.
- [x] **Felaktig returvärdesdokumentation i headerfiler** (`src/settings.h:64, 180`, `src/logg.h:91, 100`): Dokumenterar `1/0` men koden returnerar `0/-1`.
  - *Förslag:* Uppdatera `@return`-kommentarerna till `0 vid framgång, -1 vid fel`.
- [x] **Oklippt fotrad i `run_cabrillo_export_modal()` svämmar över ram på smala terminaler** (`src/settings.c:3236`).
  - *Förslag:* Klipp med `utf8_pad_or_clip()` till `COLS - 6`.
- [x] **Header i genererad `dxcc.txt` anger regelantal före deduplicering** (`src/dxcc_tool.c:624-625`).
  - *Förslag:* Deduplicera (eller beräkna deduplicerat antal) innan headern skrivs.
- [x] **Mindre TUI-detaljer i `stats_view.c`, `tui.c` och `help.c`** (`src/stats_view.c:1504-1505`, `src/tui.c:2374`, `src/help.c:486-499`): `show_statistics_view()` återställer inte `timeout(250)`, `attroff` i `draw_contest_main_screen()` OR:ar två `COLOR_PAIR`-index och dolda hjälpflikar på smala terminaler förblir klickbara.
  - *Förslag:* Lägg till `timeout(250)`, spara valt attribut i en lokal variabel och sätt `tab_row[t] = -1` för ej utritade flikar.
- [x] **`log_list.items` frigörs inte på felvägen vid `db_load_all_qsos()`-fel** (`src/main.c:535-542`).
  - *Förslag:* Lägg till `free(log_list.items);` före `return 1;`.
- [x] **Kompilatorvarningar vid strikt bygge** (`src/main.c:1538`, `src/dxcc_tool.c:12`, `src/file_dialog.c:9`, `src/help.c:17`, `src/stats_view.c:13`): Redundant `ch == KEY_IC || ch == 331` (`-Wlogical-op`) och omdefinierad `_XOPEN_SOURCE` utan `#ifndef`.
  - *Förslag:* Ta bort det dubbla villkoret och skydda `#define _XOPEN_SOURCE 700` med `#ifndef _XOPEN_SOURCE`.


# 3. Planer för nya funktioner

## 3.1 Enkla förbättringar
    - [x] Sömlöst gå mellan contest- och DX-mode, genom att använda en funktionstangent (Ctrl+M)
    - [x] Fixa så alla fält kan ändras i Contest-läge
    - [x] Poäng per rad i contestläge för loggraderna, ska utgå från reglerna för respektive tävling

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

### 3.3.1 Skapa ett särskilt temaspråk

Språket ska vara enkelt att förstå, ha enkla nyckelord på engelska och vara fritt utbytbart mellan applikationer och enkelt att begripa vad varje värde egentligen innebär. KEYWORD=VALUE är ett föredraget sätt. Rader som börjar med # ska behandlas som rena kommentarer och ignoreras, även om det finns whitespace 

### 3.3.2 Temafärger skall gå att utbyta mellan olika applikationer med liknande typ av TUI

Färgerna måste vara enkelt relaterbara och därmed ha nyckelord som kan tänkas betyda samma sak i olika applikationer, exempelvis BACKGROUND_COLOR eller NORMAL_TEXT liksom HEADER eller HIGHLIGHT. Dessa är bara exempel, du får hitta på erforderliga nyckelord så det fungerar.

### 3.3.3 Beskriv temaspråket väl i själva temafilen så att det också kan tolkas av agenter och människor samt användas i andra applikationer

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


