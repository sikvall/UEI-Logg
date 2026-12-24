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
samt i manual/UEI-Logg-manual-sv.tex i man/ueilogg.1 och i onlinehjälpen.
Changelog ska vara överskåglig och inte ha så många detaljer. 

Gå även tillbaka och uppdatera PLAN.md genom att ta bort det som är
genomfört när det är testat för att vara säker på att det inte
hänger kvar i onödan

##  1.2 Coding style
Vi följer Linux-kernelns coding style i detta projekt. Tab för
indrag, rader ska helst vara < 100 tecken, braces enligt standard
och så vidare.

## 1.3 Bughunt
Efter varje pass ska vi gå igenom koden som är skriven och göra en
bughunt på den. Hittade buggar måste inte åtgärdas direkt men läggs
is tället in i avsnitt 2 i denna fil för senare åtgärder.


# 2. Buggar som ska åtgärdas

## 2.2 Prio 1 - Viktiga att de löses inom kort

- [ ] **Datarace på `g_qth_cache` i `format_quj_display()` (`src/qrb.c:665-680`)**
  `format_quj_display()` anropar `lookup_qth_cache()` (rad 670 och 678) utan att låsa `g_qth_mutex`, samtidigt som bakgrundstråden (`qrb_geo_worker_fn` → `store_qth_cache`) och `invalidate_qth_cache()` modifierar cachen under `g_qth_mutex`. (Jämför `update_qso_qrb()` på rad 580-597 som låser korrekt.)

- [ ] **`POLLHUP` stänger peer innan `POLLIN` tömts (`src/net_sync.c:447-468`)**
  I `net_sync_thread_fn()` sätter `if (p->fd < 0 || (rev & (POLLERR | POLLHUP | POLLNVAL))) drop = 1;` flaggan *före* `if (!drop && (rev & POLLIN))`. När en fjärrnod skickar `HELLO_ACK` med fel (`ERR=AUTH_FAIL`, `ERR=LOG_MISMATCH`, `ERR=PROTO_MISMATCH`) eller en sista `QSO_UPSERT` och stänger direkt kommer `POLLIN | POLLHUP` samtidigt, vilket gör att felet/raden aldrig läses. Töm `POLLIN` innan `POLLHUP` leder till `drop` (samma mönster som `src/dxcluster.c:892-944`).

- [ ] **`SERIAL_REQ` kontrollerar inte `node->is_coordinator` (`src/net_sync_handlers.c:398-420`)**
  Till skillnad från `SERIAL_RELEASE` och `CLUSTER_DX` saknas `if (!node->is_coordinator) return;` i `SERIAL_REQ`-hanteraren. Under ett koordinatorbyte kan en avgående koordinator fortfarande dela ut STX-nummer från sin gamla räknare och orsaka dubbletter i contest.

- [ ] **Blockerande `getaddrinfo()` hålls under `node->mu` (`src/net_sync_peer.c:506-522`)**
  `initiate_tcp_connect_locked()` anropar synkron `getaddrinfo()` medan `node->mu` är låst när en manuell peer anges med värdnamn i stället för IPv4. Vid långsam eller frånvarande DNS fryser både `net_sync`-tråden och huvudtråden (TUI) i 5–30 sekunder. Slå upp värdnamn utanför `node->mu`.

- [ ] **Batch-uppladdning till QRZ (`Ctrl+L` på markerade rader) synkas inte över LAN (`src/main_input_log.c:716-745`)**
  Enkel `log_qso_to_qrz()` anropar `sync_broadcast_qso_from_db()` efter `db_set_handled()`/`db_set_qrz_logid()`, men batch-loopen för markerade rader saknar detta anrop. Andra LAN-noder får aldrig uppdaterad `handled`/`qrz_logid` och lokal RAM-`sync_rev` hamnar ur synk med SQLite.

- [ ] **`run_port_scanner_modal()` använder blockerande `getch()` i stället för `tui_poll_get_wch()` (`src/rig_settings.c:611`)**
  Övriga modaler använder `tui_poll_get_wch()` för att undvika att ncurses fastnar/stannar efter `KEY_MOUSE` (enligt `src/tui.h:67`).

- [ ] **Cabrillo-exportmodalen ignorerar `F9` (Hjälp), `F10` och `Ctrl+Q` (`src/settings_contest_ui.c:558-671`)**
  Bottenlisten (`KEYBAR_VIEW_CABRILLO`) visar klickbar `F9`-knapp, men `run_cabrillo_export_modal()` hanterar bara `Esc` och `F12` — `KEY_F(9)`, `KEY_F(10)` och `Ctrl+Q` gör ingenting.

## 2.3 Prio 2 - Viktiga men kan vänta

- [ ] **LAN-synk tappar nyare QSO-fält vid dubblettmatchning när `q->sync_uuid < loc_uuid` (`src/db.c:1645-1662`)**
  I `db_upsert_synced_qso()` uppdaterar grenen `loc_uuid[0] == '\0' || strcmp(q->sync_uuid, loc_uuid) < 0` enbart `sync_uuid`/`sync_rev`/`sync_updated_ms` och aldrig själva QSO-kolumnerna eller `*changed_out`, även om `incoming_beats_local()` är sann.

- [ ] **Redigering av äldre QSO utan `sync_uuid` hoppar över RAM-refresh och LAN-broadcast (`src/logg.c:564-574`, `src/db.c:519-532`)**
  `try_save_current_qso()` laddar bara om `fresh` och sänder `net_sync_broadcast_upsert()` om `prev.sync_uuid[0] != '\0'`. Om `db_update_qso()` nyss genererade ett `sync_uuid` synkas inte ändringen. Dessutom sätter `db_update_qso()` bara `sync_origin` om det är tomt (och `db_batch_insert()`/`db_replace_all_qsos()` sätter aldrig `sync_origin`).

- [ ] **`db_get_max_stx_number()` plockar siffror ur lokatorer (`src/db.c:1721-1743`)**
  Funktionen skannar alla sifferserier i `stx`, även mitt i bokstäver (t.ex. `"001 JO89VJ"` → returnerar `89` i stället för `1`), vilket kan få LAN-synkens löpnummer att hoppa. Tolka bara fristående siffertokens (som `parse_positive_int()` i `src/contest.c`).

- [ ] **CLI `dxcc lookup` skiljer sig från `dxcc.c` på portabel-/distriktssignaler (`src/dxcc_tool.c:1340-1375`)**
  `cmd_lookup()` har tre avvikelser mot `src/dxcc.c`: ensiffriga distriktssuffix (t.ex. `OH2ABC/0`) tolkas som modifierare i stället för `OH0` (Åland), liklånga delar (t.ex. `K1A/KH6`) väljer alltid vänster del i stället för den som slutar på siffra, och slash-prefixmatchningen saknar gränskontroll (`\0` eller `/`).

- [ ] **Display Mode-växling med `Ctrl+V` uppdaterar inte `db_set_display_node_mode()` eller LAN-prioritet (`src/main_input_global.c:60-99`)**
  Vid start med `--display` sätts `db_set_display_node_mode(1)` och `prio = 0`, men `Ctrl+V` i körning växlar bara `*ctx->display_mode`. En nod som växlas till Display Mode kan förbli LAN-koordinator, och en `-d`-nod som växlas tillbaka fastnar med `prio = 0`.

- [ ] **Avslut under redigering av gammalt QSO skriver över `station.conf` med det gamla QSO:ts frekvens/band/mode (`src/main.c:1209-1225`)**
  `persist_qso_radio_settings(&current_qso, &station)` anropas ovillkorligt vid exit även när `editing_index >= 0`.

- [ ] **Vald rad i temaeditorn använder byte-baserad `%-*.*s` / `%-13.13s` på UTF-8 (`src/theme_editor.c:830-835`)**
  Svenska namn med `å/ä/ö` gör att `[ < ... > ]`-kolumnen förskjuts och kan klippas mitt i ett UTF-8-tecken (ovald rad på rad 838–848 använder `utf8_pad_or_clip`).

- [ ] **Bandväljarens 250 ms-timeout raderar `[RING]`-märket i topplisten (`src/tui_form.c:529`)**
  Anropar `draw_top_bar(st)` i stället för `draw_top_bar_ex(st, 0, tui_get_ring_mode())`.

- [ ] **`F10`/`Ctrl+Q` ignoreras efter portskannern och saknas i modellväljaren (`src/rig_settings.c:498-525, 1084-1094`)**
  `run_rig_settings_editor()` kollar inte `tui_quit_requested()` efter `run_port_scanner_modal()`, och `run_model_picker_modal()` saknar hantering av `KEY_F(10)`/`Ctrl+Q`.

- [ ] **Sökrutan i `run_model_picker_modal()` kan rita utanför modalens högerkant (`src/rig_settings.c:453, 467`)**
  `query[32]` ritas med fast `" %-24s "` på `bx + 22` även när `box_w` är smal (ner till 20 kolumner) eller när >24 tecken skrivs.

- [ ] **Läckande STX-reservation om `try_save_current_qso()` misslyckas i contest (`src/main_input_contest.c:461-469`)**
  Om `net_sync_request_serial()` tilldelar ett centralt löpnummer sparas det inte i `*ctx->contest_reserved_nr`; om sparningen avvisas (t.ex. ogiltigt datum/tid) släpps aldrig numret och nästa försök begär ett nytt.

- [ ] **`DEL` (`KEY_DC`) i Contest `FLD_CALL` rensar inte `current_qso.dxcc` (`src/main_input_contest.c:365-372`)**
  Backspace uppdaterar/rensar `dxcc`, men `KEY_DC` tömmer bara `call`.

- [ ] **Snabb-QSY i Contest `FLD_CALL` skriver direkt över status/fel från `rig_qsy_from_form()` (`src/main_input_contest.c:409-411`)**
  `snprintf(ctx->status_msg, ...)` direkt efter `rig_qsy_from_form()` kastar eventuella CAT-felmeddelanden.

- [ ] **ADIF-import och QRZ-nedladdning hoppar till äldsta QSO i stället för nyaste (`src/settings.c:560, 623`)**
  Sätter `*selected_log_pos = (int)log_list->count - 1` trots att loggen sorteras nyast först (`0` = nyast).

- [ ] **Byte-baserad `%.*s`-klippning på UTF-8-strängar (`src/tui_contest.c:41`, `src/tui_modal.c:588`, `src/settings_contest_ui.c:159, 161, 181`)**
  Kan kapa svenska strängar mitt i en multibyte-sekvens på smala terminaler. Byt till `utf8_pad_or_clip()`.

- [ ] **Kvarhängande `tui_request_settings()`-flagga läcker ut ur nästlade modaler (`src/file_dialog.c:529-532`, `src/stats_view.c:1572`, `src/settings.c:777`)**
  Tryck på `F12` i en fildialog från statistikvyn eller från F12-inställningarna lämnar flaggan satt så att F12 öppnas oväntat efteråt.

- [ ] **`Ctrl+E` är aktiv i skrivskyddat Display Mode (`src/main_input_global.c:126`)**
  Hanteras före `if (*ctx->display_mode)` och ändrar samt sparar `station.filter_log` till `station.conf`.

- [ ] **Hårdkodade svenska strängar som missats i i18n**
  - `src/rig_cat_hamlib.c:282`: `"Modell #%d"` visas i CAT-statusraden även på engelska.
  - `src/rig_cat.c:519, 543, 552, 614, 642, 691, 714, 780, 785, 859, 933, 962, 971, 1043, 1046`: användarsynliga meddelanden i F12 CAT-felsökningsfönstret är hårdkodad svenska.
  - `src/db.c:351, 486, 494, 543`: fyra `fprintf(stderr, "Fel vid ...")` i stället för `i18n(MSG_...)`.
  - `src/stats_view.c:1563, 1568`: standardfilnamn `"ueilogg_statistik_..."` även i engelskt läge (hjälpen anger `ueilogg_stats_...`).
  - `src/settings_exchange.c:726`: suffixet `"_nya"` i exporterat filnamn följer inte valt språk.

- [ ] **Locale-beroende `strtod()` i `net_sync_proto.c` (`src/net_sync_proto.c:780, 834`)**
  `net_sync_parse_cluster_spot()` och `net_sync_parse_cluster_dx()` använder `strtod()` i stället för `parse_double_c()`, vilket kapar decimaler om anroparen inte har `LC_NUMERIC=C`.

- [ ] **`CLUSTER_SPOT` kontrollerar inte att avsändaren är aktiv koordinator (`src/net_sync_handlers.c:499-505`)**
  `CLUSTER_STATE` och `CLUSTER_RESET` verifierar `node->coordinator_node`, men `CLUSTER_SPOT` kollar bara `if (node->is_coordinator) return;`.

- [ ] **Osynkroniserad läsning av `node->local_op` i `net_sync_node_broadcast_upsert()` (`src/net_sync.c:821`)**
  `node->local_op` skrivs under `node->mu`, men läses utan lås i `net_sync_node_broadcast_upsert()`.

- [ ] **Saknade NULL-kontroller i `maybe_lookup_call_details()` (`src/logg_lookup.c:85-145`)**
  Derefererar `qso`, `st`, `last_lookup_call` och `status_msg` utan NULL-kontroll trots att `apply_field_defaults_on_leave()` i `src/logg.c:447` behandlar `st` som potentiellt NULL.

- [ ] **`contest_compute_stats()` saknar DXCC/CQZ-fallback när fält är tomma (`src/contest.c:1750-1763`)**
  `score_single_qso()` faller tillbaka på `lookup_dxcc()`/`resolve_qso_cqz()`, men `contest_compute_stats()` hoppar över multiplikatorer om `q->dxcc` eller `q->cqz` är tom.

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid

- [ ] **Kompilatorvarningar vid `-Wlogical-op` (`EAGAIN || EWOULDBLOCK`)**
  `src/dxcluster.c:93`, `src/net_sync.c:496`, `src/rig_cat_lock.c:250` har `errno == EAGAIN || errno == EWOULDBLOCK` (samma värde på Linux, ger GCC-varning med `-Wlogical-op`).

- [ ] **1 byte för tidig trunkering i `net_sync_escape_val()` (`src/net_sync_proto.c:167`)**
  Villkoret `o + 2 < dst_sz` avbryter en byte tidigt även för tecken som inte escape:as.

- [ ] **`CLOCK_REALTIME` i stället för `CLOCK_MONOTONIC` för `node->serial_cv` (`src/net_sync.c:650, 914`)**
  Gör `net_sync_node_request_serial()` känslig för systemklockhopp/NTP (till skillnad från `rig_cat.c` och `space_weather.c`).

- [ ] **`prev_status_qrz[128]` är hälften så stor som `status_msg[256]` (`src/main.c:628`)**
  Om statusmeddelandet är >= 128 byte blir `strcmp()` alltid skilt från 0 och orsakar onödig omritning varje loopvarv.

- [ ] **`draw_contest_slot()` saknar horisontell scroll (`src/tui_contest.c:130-143`)**
  Långa kommentarer/utbyten klipps utan att följa markören när `cursor_pos >= width`.

- [ ] **Okonsumerad `KEY_MOUSE` i nätverksmodaler (`src/tui_modal.c:616`, `src/settings_net_ui.c:130`)**
  Anropar inte `getmouse(&mev)` vid `KEY_MOUSE`.

- [ ] **Kommatecken vid tomt QRZ-namn eller QTH (`src/logg_lookup.c:128-132`)**
  Kan visa t.ex. `"QRZ: , Stockholm"` när namn saknas.

- [ ] **Skör `fseek(fp, -1, SEEK_CUR)` i Markdown-export (`src/stats_view.c:756-766`)**
  Backar filpekaren över `\n` för att lägga till `)` i stället för att skriva ut `)` direkt på samma rad.

- [ ] **Doxygen-fel för `contest_state_load_from_db()` (`src/contest.h:162` vs `src/contest.c:432-473`)**
  Header anger returvärde `0`/`-1`, men funktionen returnerar `1` (aktiv) eller `0` (ej aktiv).

- [ ] **Små defensiva brister och städning**
  - `src/net_sync.c:280, 357`: `flen`/`clen` nollställs inte per varv i `recvfrom()`/`accept()`-looparna.
  - `src/space_weather.c:405, 417`: dubblett av `curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);`.
  - `src/space_weather.c:459`: fallback-grenen läser icke-atomär `g_sw_trigger` utanför `g_sw_mutex`.
  - `src/qrz.c:481-482`: redundanta skiftlägeskänsliga kontroller intill skiftlägesokänsliga (`"/SK"` + `"/sk"`, `"Silent Key"` + `"Silent key"`).
  - `src/net_sync_proto.c:845`: `net_sync_parse_cluster_dx()` tillåter NULL under parsning men returnerar ändå 0 om `call == NULL || freq_khz == NULL`.
  - `src/tui.c:105`: `reset_main_hitboxes()` sätter inte `g_main_hb.op_indicator.y = -1`.
  - `src/main_input_cluster.c:75`: saknar `>= 0`-kontroll på `*ctx->selected_cluster_pos`.
  - `src/main_input_mouse.c:72-82`: redundant fallthrough i Display Mode `HIT_FKEY` (kontrollerar `mev.bstate`/`HIT_FKEY` två gånger).
  - `src/util.c:309, 535, 550` & `src/qrb.c:407-408, 466-467`: saknar negativa-index-/NULL-kontroller (`utf8_overwrite_char_at`, `format_date_yyyy_mm_dd`, `format_time_hh_mm`, `geocode_qth_osm`).

## 2.5 Oanvänd kod och städning (kan tas bort eller göras `static`)

- [ ] **Helt oanvända funktioner, konstanter och döda grenar (kan tas bort)**
  - `tui_get_ring_full_log()` (`src/tui.h:395`, `src/tui_log_view.c:92-95`) — 0 anrop i hela kodbasen och testerna.
  - `ZONE_SRC_NONE` (`src/dxcc.h:20`) — oanvänd enum-konstant.
  - `src/qrb.c:534-536` — onåbar copy-paste-kontroll i `compute_qrb_quj_str()` inne i `else`-grenen till samma villkor (`dist_km < 0.05`).
  - `src/settings.c:83, 795, 811` — döda grenar för `SET_FLD_DB_NAME` (är en åtgärdsrad, `is_settings_text_field()` är alltid 0).
  - `src/file_dialog.c:611-612` — onåbar `else if (is_save_mode)` på `KEY_UP` (hanteras redan med `continue;` på rad 553–556).
  - Backupfiler i arbetskatalogen (ignorerade av git): `PLAN.md~`, `CHANGELOG.md~`.

- [ ] **Oanvända / write-only struct-fält (kan tas bort)**
  - `UiKeyBarContext.contest_sp`, `.cluster_band_filter`, `.qrz_log_enabled` (`src/tui.h:545, 555, 559`; skrivs i `src/tui_keybar.c:112, 122, 126`, läses aldrig).
  - `IncompatPeer.proto_ver`, `.app_ver` (`src/net_sync_internal.h:77-78`; skrivs i `src/net_sync_peer.c:90-91`, läses aldrig).
  - `NetSyncEvent.cl_op` (`src/net_sync.h:207`; skrivs i `src/net_sync_handlers.c:518`, läses aldrig).
  - `RigSnapshot.passband_hz` (`src/rig_cat.h:131`; skrivs i `src/rig_cat.c:654, 1027, 1455`, läses aldrig).
  - `QrzAsyncState.res_id` (`src/qrz.c:55`; skrivs i `src/qrz.c:735`, läses aldrig).

- [ ] **Äldre funktioner som bara anropas från enhetstester (överspelade i appen)**
  - `utf8_insert_byte_at()` (`src/util.h:159`, `src/util.c:419`) — ersatt av `utf8_insert_char_at()`.
  - `contest_compute_next_nr()` (`src/contest.h:182`, `src/contest.c:558`) — ersatt av `contest_compute_next_nr_for_rule()`.

- [ ] **Icke-`static` funktioner som bara används internt i sin egen `.c`-fil (kan göras `static` och tas bort ur headers)**
  - `net_sync_format_warning()` (`src/net_sync_internal.h:198`, `src/net_sync.c:83`)
  - `is_incompat_locked()` (`src/net_sync_internal.h:210`, `src/net_sync_peer.c:74`)
  - `db_deduplicate_qsos()` (`src/db.h:238`, `src/db.c:1516`)
  - `find_call_in_log()` (`src/logg.h:138`, `src/logg_lookup.c:34`)
  - `geocode_qth_osm()` (`src/qrb.h:59`, `src/qrb.c:386`)
  - `get_amateur_band_mhz()` (`src/util.h:193`, `src/util_freq.c:183`)
  - `contest_effective_call()`, `contest_effective_qth()`, `contest_effective_exch()`, `contest_default_rst_for_mode()` (`src/contest.h:167-176`, `src/contest.c`)
  - `draw_stats_box()`, `draw_top_bar_ex()` (`src/tui.h:466, 482`, `src/tui.c`)
  - `tui_smeter_is_visible()` (`src/tui.h:239`, `src/tui_meter.c:16`)
  - `net_sync_append_kv_i64()`, `net_sync_escape_val()` (`src/net_sync.h:253, 263`, `src/net_sync_proto.c`)
  - `net_sync_node_broadcast_delete()`, `net_sync_node_force_full_sync()`, `net_sync_node_get_generation()`, `net_sync_node_note_stx()`, `net_sync_node_signal_stop()` (`src/net_sync.h`, `src/net_sync.c` — om de inte behövs som publikt test-/biblioteks-API).


# 3. Planer för nya funktioner

## 3.1 Flerspråkig implementation
Vi ska göra applikationen flerspråkig så att den även kan köras på
andra språk. Språk som ska stödjas i 1.7.0 är:

- [x] Svenska som är det språk vi har i dag
- [x] Engelska som är ett nytt språk vi ska lägga till

### 3.1.1 Nuläge

Hela användarytan är hårdkodad svenska. Det finns ingen språkmodul, ingen
`gettext`/`libintl` och inget språkfält i `station.conf`. `setlocale(LC_ALL, "")`
sätts i `src/main.c` och `src/dxcc_tool.c` bara för UTF-8 och teckenbredd.
`LC_NUMERIC` låses till `C` så flyttal alltid använder punkt.

Ungefär tusen citerade strängar i `src/` är svenska eller blandat svenska.
Tyngdpunkterna är:

- `src/help.c`: nio F9-flikar, cirka 360 hjälprader, handräknad `line_count`
  per flik (37/41/22/42/32/60/26/62/42). Testerna kontrollerar inte hjälpen.
  `src/help.h` är inaktuell (anger 6 flikar / index 0..7).
- `src/tui_keybar.c`: varje knapp har full och kort etikett. Layouten väljer
  1 eller 2 rader efter `utf8_display_width`. Testerna kräver bland annat
  `Contest`, `Statistik`, `Operatör`, `Visning` och `DX-läge`.
- Formulär, logg och statistik i `src/tui.c`, `src/tui_form.c`,
  `src/tui_log_view.c`, `src/tui_contest.c`, `src/stats_view.c`:
  etiketter som `Namn`, `Lokator`, `Frekvens`, `Notering`/`Not`. Kolonläget
  räknas från etikettens visningsbredd. `Frekvens` är 8 tecken, `Frequency` 9.
- F12 och dialoger i `src/settings*.c`, `src/rig_settings.c`, `src/file_dialog.c`,
  `src/theme_editor.c`, `src/tui_theme.c`: `STATION_FIELD_COUNT` är 38.
  Tester låser både det talet och namnen i `THEME_NAMES[]`. Högerkolumnens
  grupp *Utseende & Gränssnitt* har 8 fält.
- Statusrader, bakgrundstjänster och bekräftelser i `src/main.c`,
  `src/main_input_*.c`, `src/qrz.c`, `src/dxcluster.c`, `src/net_sync*.c`,
  `src/rig_cat*.c`, `src/rig_form.c`, `src/space_weather.c`, `src/ring_mode.c`,
  `src/logg*.c`, `src/contest.c`.
- CLI: `ueilogg --help` i `src/main.c` skrivs innan `station.conf` läses.
  `dxcc help` i `src/dxcc_tool.c` är svenska.
- DXCC: `PREFIX;LAND` i `dxcc.txt` lagrar svenska namn (`Sverige`).
  `@E:`-raderna har både engelskt (`name_en`) och svenskt (`name_sv`) namn
  (346 `@E:`-poster mot 343 unika landsnamn). `lookup_dxcc()` returnerar
  det lagrade namnet, som skrivs till `QSO.dxcc` och ADIF `COUNTRY`.
  Contest jämför landsnamn och känner redan igen `Sweden`/`Sverige`.
- Paketering och dokumentation: `packaging/ueilogg.desktop`, `README.md`,
  `manual/UEI-Logg-manual-sv.tex` (`babel` svenska), `manual/protocol.tex`, `man/ueilogg.1`,
  `man/dxcc.1` och `packaging/install.sh` är svenska.
- Källkommentarer och doxygen är svenska. Det ska de förbli.

Ham-termer som redan är internationella lämnas: `RST`, `QTH`, `DXCC`, `QRB`,
`QUJ`, `CAT`, `CLU`, `LAN`, `OP`, bandnamn (`20 m`) och ADIF/Cabrillo-nycklar.

### 3.1.2 Mål och avgränsning för 1.7.0

1.7.0 ska kunna köras på svenska och engelska. Svenska är standardspråk, så
en befintlig `station.conf` utan språknyckel ger samma yta som i dag.

Ingår i 1.7.0:

- All text som operatören ser i `ueilogg`: formulär, logg, kluster, Display Mode,
  statistik, rymdväder, F12, dialoger, bottenlist, statusrad, bekräftelser och F9.
- `ueilogg --help` / `--version`-fel och `dxcc help` samt `dxcc`-utskrifter.
- DXCC-landets visningsnamn följer valt språk. Lagrat och exporterat namn ändras inte.
- Lokaliserad `packaging/ueilogg.desktop` (`Comment` / `Comment[sv]`,
  `GenericName` / `GenericName[sv]`).
- Tester för språkval, katalogkompletthet, formatsträngsparitet, bottenlist på
  båda språken och oförändrad DXCC-lagring.
- Svensk dokumentation uppdateras med språkvalet. Engelsk användarmanual,
  engelska mansidor och engelsk README tas fram i samma utgåva om tiden räcker;
  annars ligger de som sista fas i 3.1 och får inte blockera den engelska TUI:n.

Ingår inte i 1.7.0:

- Fler språk än svenska och engelska. Katalogen ska ändå tåla ett tredje språk
  utan ny arkitektur.
- Översättning av källkommentarer, doxygen, `PLAN.md`, `CHANGELOG.md` och
  LAN-protokollet (`PROTO=1`, verb, `CAPS`).
- Översättning av `.contest`-nyckelord (`RST`, `NR`, `GRID`, `DUPE`, `SCORE`).
  Kommentarerna i mallfilerna kan få en engelsk kopia senare.
- `gettext`, `.po`-filer och nytt bibliotek. Projektet ska fortsätta bygga med
  ncursesw, sqlite, curl och valfri Hamlib.
- Att följa `LANG`/`LC_MESSAGES` automatiskt. Många svenska stationer kör
  engelsk systemlocale; då skulle ytan byta språk utan att operatören bett om det.
* Webscraping och all access mot externa siter som qrz.com ska INTE
  översättas då det kommer leda till fel.
* Inga nycklar till API eller liknande ska översättas då det kommer
  leda till fel.

### 3.1.3 Arkitektur: X-makrokatalog i stället för gettext

Bygg en liten modul `src/i18n.h`, `src/i18n.c` och en strängdefinition i
`src/i18n_strings.def`.

- **En enda sanningskälla (X-makro):** Alla UI-, status- och CLI-strängar
  definieras i `src/i18n_strings.def` med svenska och engelska sida vid sida:
  ```c
  I18N_MSG(MSG_KB_STATS,       "Statistik", "Stats")
  I18N_MSG(MSG_KB_STATS_SHORT, "Stat",      "Stat")
  ```
  `src/i18n.h` genererar `enum MsgId { ..., MSG_COUNT }` ur `.def`-filen, och
  `src/i18n.c` genererar tabellen `static const char *const i18n_table[I18N_LANG_COUNT][MSG_COUNT]`.
  Det eliminerar tre synkroniserade listor, förhindrar indexglidning, gör
  översättningsgranskning trivial och låter ett tredje språk läggas till som en
  extra kolumn i makrot.
- `enum I18nLang { I18N_SV = 0, I18N_EN = 1, I18N_LANG_COUNT }`.
- **Trådsäkert språkval:** Aktuellt språk lagras i en `_Atomic int` (`<stdatomic.h>`,
  standard C11). Eftersom `i18n()` bara läser en atomär indexvariabel och
  returnerar pekare till statiska strängliteraler är anropet helt fritt från
  datarace och heap-allokeringar.
- API:
  - `void i18n_set_lang(I18nLang lang);`
  - `I18nLang i18n_lang(void);`
  - `const char *i18n(MsgId id);` — ogiltigt id, `NULL` eller tom engelsk post
    faller tillbaka till svenska (aldrig `NULL`).
  - `const char *i18n_get(I18nLang lang, MsgId id);` — läser specifikt språk
    (används av enhetstester för kompletthet och formatparitet).
  - `int i18n_parse_lang(const char *s, I18nLang *out);` — godtar `sv`, `en`,
    `swedish`, `english`, skiftlägesokänsligt.
  - `const char *i18n_lang_code(I18nLang lang);` — ger `"sv"` eller `"en"`.
- Anropsställena använder `i18n(MSG_...)`. Ingen `_()`-makro som döljer id:t.
- **Formatsträngar:** Formaterade meningar byggs med `snprintf` och `i18n(MSG_...)`.
  Eftersom GCC:s `-Wformat` inte kontrollerar icke-literala formatsträngar
  måste enhetstestet parsa varje `printf`-specifierare (`%d`, `%u`, `%zu`,
  `%.3f`, `%s`, `%-15s`, `%%` osv.) i både svenska och engelska för varje
  `MsgId` och kräva exakt samma antal, ordning och typ. Där ordföljden skiljer
  sig skrivs två hela formatsträngar, aldrig hopplockade fragment.
- **F9-hjälpen ligger utanför `i18n_strings.def`:** De ~360 hjälpraderna hålls
  i `src/help.c` som egna per-språk-tabeller (se 3.1.8) så att inte varje
  textjustering i hjälpen tvingar omkompilering av hela projektet.
- Plural behövs sällan. Där det behövs (`1 QSO` / `2 QSO`) räcker samma form
  på båda språken, eller två id.
- `src/i18n.c` läggs i `Makefile` `SRCS` och i `DXCC_OBJS`, eftersom `dxcc`
  också ska tala valt språk.
- Byte av språk i F12 anropar `i18n_set_lang` direkt, så nästa omritning visar
  det nya språket utan omstart.

Varför inte gettext: TUI:n behöver korta och långa etiketter, samma korta ord
kan betyda olika saker i olika vyer, testerna ska kunna byta språk utan
installerade locale-filer och projektet ska inte ta in ett nytt biblioteksberoende.

### 3.1.4 Språkval, persistens och startordning

- Ny nyckel `LANGUAGE=sv` eller `LANGUAGE=en` i `station.conf`.
- Saknad eller ogiltig nyckel betyder `I18N_SV`. `load_station_settings` sätter
  default innan filen läses, samma mönster som `FILTER_LOG`.
- Nytt fält i `StationSettings`: `I18nLang language` (typsäkert enum i stället
  för rå textsträng; `settings_store.c` använder `i18n_parse_lang()` vid läsning
  och `i18n_lang_code()` vid sparning).
- Nytt F12-fält `SET_FLD_LANGUAGE` i gruppen *Utseende & Gränssnitt*.
  `STATION_FIELD_COUNT` går från 38 till 39. Högerkolumnen får ett fält till.
  Tester som låser 38 och kolumnindelningen uppdateras i samma steg.
  Etikett: `Språk` / `Language`. Värdet visas alltid som endonym
  (`Svenska` / `English`), oberoende av aktivt språk, så operatören alltid
  hittar tillbaka.
- CLI: `--lang sv|en` (och `--lang=sv|en`) på `ueilogg` och `dxcc`. Flaggan
  gäller den körningen och skriver inte över `station.conf`.
- Startordning i `src/main.c`:
  1. Läs `--lang` ur `argv` (spara värdet, skriv inte hjälp eller fel ännu).
  2. `setlocale`.
  3. Läs `station.conf`.
  4. `i18n_set_lang`: `--lang` om satt, annars `st.language`, annars `I18N_SV`.
  5. Därefter `--help`, `--version`, felutskrifter och TUI.
- `dxcc` läser `~/.ueilogg/station.conf` om den finns, med samma fallback till
  svenska. `dxcc --lang` vinner över filen.
- `LANGUAGE` ingår i checksumman för `station.conf` som övriga nycklar.

### 3.1.5 Vad som översätts och vad som lämnas

Översätts:

- Etiketter, rubriker, knappar, status, fel, bekräftelser, tomlägen
  (`Via LAN`, `Byter...`, `Lyssnar...`, `Ej ansluten`).
- F9-fliknamn, titlar och hjälprader.
- Rymdvädrets **visningsetiketter** (`Solfackla` → `Solar flare` / `Flare`,
  `Solvind` → `Solar wind` / `Wind`, `Norrsken` → `Aurora`).
- Temanamnen via en ny hjälpfunktion `theme_display_name(int idx)` (`UEI-tema`
  → `UEI theme`, `Egen profil` → `Custom profile`). Index och `THEME=` i
  `station.conf` ändras inte, och befintliga `THEME_NAMES[]` kan behållas som
  kanonisk/svensk tabell tills 3.2 ersätter dem med `.theme`-filer.
- `Ja`/`Nej`, `På`/`Av`, `Manuell`, `Automatisk` i F12.
- Kolumnrubriker i logg, statistik (inkl. Markdown-export), LAN-modal och
  CSV-exportens rubrikrad. ADIF- och Cabrillo-fältnamn lämnas.

Lämnas oförändrat:

- Anropssignaler, lokatorer, frekvenser, band, mode, RST.
- HTML-skrapningsnycklar i `src/space_weather.c` (`"Solfackla"`, `"Solvind"`,
  `"Norrsken"`, `"Bandval just nu"` mot `hf.avitec.se`) — dessa är externa
  protokollsträngar, inte UI-text.
- Protokoll på LAN, DX-kluster och QRZ.
- `station.conf`-nycklar (`CALL`, `FILTER_LOG`, `LANGUAGE`).
- Lagrade QSO-fält, inklusive `dxcc`.
- Funktionsnamn, loggfiler och ren CAT-hexdump; CAT-dialogens knappar och
  status översätts.

### 3.1.6 Layout, teckenbredd och bottenlist

All mätning går redan via `utf8_display_width`. Översättningen får inte införa
`strlen` för layout.

- Formuläret: `draw_field_aligned` placerar etiketten efter visningsbredd.
  Kontrollera 80 och 60 kolumner när `Frequency`, `Locator`, `Comment` och
  `Notes` ersätter de svenska etiketterna. `Notering`/`Not` blir
  `Comment`/`Note` med samma breddvillkor (`main_w >= 88`).
- F12 och LAN-modalen använder fasta kolumnbredder (`%-15s` i nätverksmodalen).
  Engelska etiketter som `Manual peers:` måste rymmas, annars breddas kolumnen
  efter det längsta av de två språken.
- Statistikrutan: `Stationer`/`Stat.` och `Lokatorer`/`Lok.` får engelska
  motsvarigheter med samma breddtröskel (`width >= 75`).
- Bottenlisten behåller full och kort etikett per språk. Engelska korta
  etiketter ska vara högst lika breda som dagens svenska korta etiketter,
  så 80- och 60-kolumnersfallen fortfarande ger två rader i inmatning och
  en rad i logg, kluster, Display Mode och dialoger.
- Befintliga keybar-tester körs först på svenska (oförändrade förväntningar)
  och därefter på engelska med egna förväntade etiketter (`Stats`, `Operator`,
  `Display`, `DX mode`).
- Hjälptext i F9 får radbrytas som i dag. Engelska rader ska hållas inom
  samma ungefärliga längd så modalen inte kräver ny scroll-logik.

### 3.1.7 DXCC-namn: visa på valt språk, lagra som i dag

`lookup_dxcc()` ska fortsätta returnera det namn som står i `PREFIX;LAND`
(svenska). Det namnet sparas i loggen och exporteras som ADIF `COUNTRY`.
Annars blandas `Sverige` och `Sweden` i samma databas, och contestjämförelsen
är bara aliasad för just det paret.

Visningen lokaliseras med en ren, nollkopierande hjälpfunktion i `src/dxcc.h`:
`const char *dxcc_display_name(const char *stored)`:

- Om `stored == NULL` eller `stored[0] == '\0'`: returnera `""`.
- Svenska (`I18N_SV`): slå upp om `stored` matchar `name_en` (t.ex. från
  importerad ADIF) och returnera då `name_sv`, annars returnera `stored`.
- Engelska (`I18N_EN`): slå upp entitet via `name_sv` och returnera `name_en`.
  Saknas träff returneras `stored`.
- Pekaren pekar direkt på statisk/laddad entitet i DXCC-tabellen eller på
  `stored`, så anropsställena slipper extra buffertar.

Använd `dxcc_display_name()` i formulärets DXCC-fält, loggkolumnen,
klusterspots, statistikvyn och `dxcc lookup`/`dxcc stat`. Zongissning och
contestpoäng fortsätter på lagrat namn. Testerna för `lookup_dxcc` behåller
`Sverige`/`Sweden` som i dag; nya tester kontrollerar att alla landsnamn i
`dxcc.txt` får korrekt engelsk motsvarighet via `@E:`.

### 3.1.8 F9-hjälpen

`HELP_TOPICS` är i dag en statisk tabell med svenska strängar och handskriven
`line_count`. Gör om den så att varje flik har en svensk och en engelsk
`NULL`-terminerad radarray direkt i `src/help.c` (utan att belasta `enum MsgId`):

- `line_count` beräknas vid behov ur den `NULL`-terminerade arrayen (ingen
  handräknad siffra som kan driva iväg).
- Fliknamnen (`[1] Tangenter` / `[1] Keys`) läses via `i18n(MSG_...)` eller ur
  flikelementets `title_sv`/`title_en`.
- Byt språk medan hjälpen är stängd; nästa F9 öppnar på aktivt språk.
- `src/help.h` rättas i samma pass: uppdatera doxygen från 6 flikar / index
  0..7 till de faktiska 9 flikarna (0..8).
- Enhetstest kontrollerar att alla 9 flikar har både svensk och engelsk text,
  icke-tomma rader och samma antal flikar.
- När F9-texten ändras ska `man/ueilogg.1` och `manual/UEI-Logg-manual-sv.tex` följa
  med, enligt 1.1.

### 3.1.9 Genomförande i faser (vertikala skivor)

I stället för en stor separat inventeringsfas med oanvända `MSG_*`-id:n
migreras kodbasen i vertikala skivor: varje fas flyttar sina strängar till
`src/i18n_strings.def` med **både svenska och engelska på en gång**. Varje fas
ska bygga rent och lämna `make check` grön innan nästa fas börjar. Svenska är
default, så ofärdiga faser får inte ändra den svenska ytan.

- [x] **Fas 1 – Modul och grundtester.** Lägg till `src/i18n.h`, `src/i18n.c`
  och `src/i18n_strings.def` med X-makro, `_Atomic` språkval, fallback och
  `i18n_parse_lang`. Tester i `tests/test_main.c`: default svenska, `en` väljer
  engelska, okänd kod avvisas, saknad/tom engelsk post ger svenska, kompletthet
  (inga tomma strängar) och **formatsträngsparitet** (exakt samma `%`-typer i
  `sv` och `en` för varje `MsgId`). Lägg till `src/i18n.c` i `Makefile` `SRCS`
  och `DXCC_OBJS`.

- [x] **Fas 2 – Persistens, CLI och F12-språkväljare.** `LANGUAGE` i
  `settings_store.c`, `I18nLang language` i `StationSettings`, `--lang` på
  `ueilogg` och `dxcc`, startordning enligt 3.1.4 samt `SET_FLD_LANGUAGE` i F12
  (`STATION_FIELD_COUNT` 38 → 39, uppdatera kolumn-/hitboxtester). Då kan
  språkbyte testas live direkt i programmet under alla efterföljande faser.
  Test: saknad nyckel ger svenska, `LANGUAGE=en` ger engelska, `--lang sv`
  vinner över filen, ogiltigt värde ger svenska.

- [x] **Fas 3 – CLI och DXCC.** Översätt `ueilogg --help` / `--version` och
  `src/dxcc_tool.c`. Inför `dxcc_display_name()` i `src/dxcc.{h,c}` med tester
  mot `dxcc.txt`. `dxcc lookup SM5UEI` visar `Sweden` på engelska och `Sverige`
  på svenska medan `lookup_dxcc()` är oförändrad.

- [x] **Fas 4 – Huvud-TUI.** Migrera `src/tui.c`, `src/tui_form.c`,
  `src/tui_log_view.c`, `src/tui_contest.c`, `src/tui_display.c`,
  `src/tui_modal.c`, `src/tui_meter.c`, `src/tui_keybar.c` och `src/ring_mode.c`.
  Lägg till keybar-tester för engelska och kontrollera 80×24 samt 60 kolumner
  på båda språken.

- [x] **Fas 5 – F12, statistik, filer och teman.** Migrera `src/settings.c`,
  `src/settings_ui.c`, `src/settings_contest_ui.c`, `src/settings_net_ui.c`,
  `src/settings_exchange.c`, `src/rig_settings.c`, `src/stats_view.c`,
  `src/file_dialog.c`, `src/theme_editor.c` och `src/tui_theme.c` (via
  `theme_display_name()`, med oförändrade temaindex).

- [x] **Fas 6a – Huvudloop, inmatning, logg och contest.** Migrera `src/main.c`,
  `src/main_input_*.c`, `src/logg.c`, `src/logg_adif.c`, `src/logg_lookup.c`
  och `src/contest.c` (statusrad, bekräftelser, import/export, CSV-rubriker och
  contestmeddelanden).

- [x] **Fas 6b – Trådade bakgrundstjänster.** Migrera `src/qrz.c`,
  `src/dxcluster.c`, `src/net_sync*.c`, `src/rig_cat*.c`, `src/rig_form.c` och
  `src/space_weather.c` (bara visningsetiketter, aldrig HTML-skrapningsnycklarna).
  *Regel för trådar:* långlivade statusfält i bakgrundstjänster (`rig_cat`,
  `dxcluster`, `net_sync`) lagrar tillståndskod/`MsgId` och formateras i
  huvudtråden vid ritning så att även befintlig status byter språk direkt.
  Kortlivade synkrona felbuffertar (`qrz.c`) kan anropa `i18n()` direkt
  (trådsäkert via `_Atomic`).

- [x] **Fas 7 – F9-hjälpen.** Tvåspråkiga `NULL`-terminerade fliktabeller i
  `src/help.c`, beräknad radräkning, rättad `src/help.h` och enhetstest för
  samtliga 9 flikar.

- [x] **Fas 8 – Svensk dokumentation och paketering.** Uppdatera
  `packaging/ueilogg.desktop` med engelska grundfält + `[sv]`-fält. Uppdatera
  `README.md`, `manual/UEI-Logg-manual-sv.tex`, `man/ueilogg.1`, `man/dxcc.1` och F9 med
  `LANGUAGE`, `--lang` och F12-fältet. Kort 1.7.0-post i `CHANGELOG.md`.
  Protokollmanualen nämner inte programspråk; `APP` är fortfarande versionssträngen.

- [x] **Fas 9 – Genomgång och bughunt.** `make check`, kontroll att inga
  oanvända `MSG_*`-id:n finns kvar i `src/i18n_strings.def` och att inga
  hårdkodade svenska UI-strängar smitit förbi. Manuell körning på svenska och
  engelska i 80 och 60 kolumner, F12-byte utan omstart, saknad `LANGUAGE`,
  `--lang en`, DXCC-visning mot lagrat `Sverige`, oförändrad ADIF-export och
  fungerande rymdvädershämtning. Bughunt enligt 1.3. Bocka av svenska och
  engelska i 3.1 när allt är testat.

- [x] **Fas 10 – Engelsk användardokumentation.** `README.en.md`,
  `manual/UEI-Logg-manual-en.tex` och engelska mansidor enligt Unix-konvention
  (`$(MANDIR)/man1/{ueilogg,dxcc}.1` för engelska och
  `$(MANDIR)/sv/man1/{ueilogg,dxcc}.1` för svenska, dokumenterat i `Makefile`,
  `README.md` och `README.en.md`). Protokollmanualen förblir svensk i 1.7.0.

### 3.1.10 Risker

- **Layout.** Engelska etiketter är ibland längre. Mät med
  `utf8_display_width`, inte med ögonmått i en bred terminal.
- **Formatsträngar utan `-Wformat`.** `snprintf(..., i18n(MSG_...), ...)`
  kontrolleras inte av kompilatorn. Formatparitetstestet måste därför jämföra
  både antal, ordning och konverteringstyp (`%d`/`%zu`/`%s` osv.) för varje
  `MsgId`, och nya anrop granskas extra noga i bughunt.
- **HTML-skrapning i rymdvädret.** Om `"Solfackla"`/`"Solvind"`/`"Norrsken"`
  råkar bytas ut i `extract_card_value()` slutar `hf.avitec.se`-hämtningen
  fungera på engelska.
- **Tester som läser etiketter.** Keybar-testerna, `THEME_NAMES[]` och
  `STATION_FIELD_COUNT == 38` går sönder om de inte körs på svenska eller
  uppdateras medvetet.
- **DXCC i loggen.** Om `lookup_dxcc` börjar returnera engelska namn
  ändras både nya QSO och contest. Visning och lagring ska vara skilda.
- **Kvarhängande status efter språkbyte.** Om en bakgrundstråd formaterar en
  långlivad statussträng i förväg blir den kvar på gamla språket efter byte i
  F12. Lagra kod/`MsgId` för bestående status och formatera vid ritning.
- **Ofullständig engelska.** Fallback till svenska är praktisk under arbetet,
  men 1.7.0 är inte klar förrän kompletthetstestet kräver icke-tom engelska
  för varje `MsgId`.
- **F12-storlek.** Ett fält till kan flytta kolumner. Mus-hitboxarna i
  `settings_ui.c` följer `STATION_FIELD_COUNT` och måste räknas om.

### 3.1.11 Klart när

- [x] `LANGUAGE` saknas: ytan är svenska, samma som 1.6.1.
- [x] `LANGUAGE=en` eller `--lang en`: TUI, F9, status, F12, statistik och CLI är engelska.
- [x] F12 byter språk utan omstart (inkl. aktiv CAT/kluster/LAN-status) och sparar nyckeln.
- [x] Bottenlisten får plats på 80 och 60 kolumner på båda språken.
- [x] Logg och ADIF behåller lagrade DXCC-namn; engelsk visning säger `Sweden`.
- [x] Rymdvädret hämtar fortsatt från `hf.avitec.se` och visar engelska etiketter i engelskt läge.
- [x] `make check` är grön, inklusive språk-, kompletthets-, formatparitets- och hjälptester.
- [x] `packaging/ueilogg.desktop`, svensk README, manual, mansida och F9 beskriver språkvalet.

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
  - Uppdatera onlinehjälpen (`src/help.c`), manualen (`manual/UEI-Logg-manual-sv.tex`) och `man/ueilogg.1`.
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

Multi-op LAN-synken (P2P-mesh, protokoll v1), ringläget (`Ctrl+G`) och delat DX-kluster över LAN är införda. Klusterdelningen stannar på protokollversion 1. Beteendet står i `manual/UEI-Logg-manual-sv.tex` och den normativa texten i `manual/protocol.tex`, avsnittet *Delat DX-kluster*. Kvar:

- [ ] **Per-band-löpnummer (`SERIAL_SCOPE = GLOBAL | PER_BAND`):** Stöd i `.contest`-regelfiler och koordinatorn för separata nummerserier per band (krävs i t.ex. CQ WPX M/2 & M/M, tillåtet i SAC Multi-Op). `BAND=` skickas redan i `SERIAL_REQ`.
- [ ] **WAN-synk:** HTTP/3 / QUIC passar inte det lokala P2P-meshet. Vid behov senare: WireGuard/Tailscale, eller lättviktig symmetrisk kryptering (ChaCha20-Poly1305) ovanpå befintligt TCP v1.
- [ ] **Ringläge och inkommande LAN-QSO:** Ett QSO som anländer över LAN medan ringläget är på får ett nytt lokalt `id` och visas. Hur den kanten ska bete sig är inte avgjord.

---

## 3.7 Statistikrutan i display mode

- [ ] Statistiken ska delas upp per operatör i rutan ovanför
      QSO-loggen. Där ska visas Antal QSO, Nuvarande Rate
- [ ] Gör en kolumn för varje operatör med rubrikerna QSO och Rate
      sen en  avdelare till nästa operatör.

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


