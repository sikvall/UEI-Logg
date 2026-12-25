/**
 * @file main.c
 * @brief Huvudprogram och händelseloop för qsolog – ett modernt TUI-loggprogram för amatörradio.
 *
 * Tangent- och mushantering ligger i main_input_*.c. main() initierar, pollar,
 * ritar och skickar tangenterna vidare till hanterarna.
 */

#include "qsolog.h"
#include "contest.h"
#include "db.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "qrz.h"
#include "settings.h"
#include "space_weather.h"
#include "stats_view.h"
#include "dxcluster.h"
#include "local_spot.h"
#include "rig_cat.h"
#include "rig_form.h"
#include "rig_settings.h"
#include "ring_mode.h"
#include "net_sync.h"
#include "tui.h"
#include "util.h"
#include "help.h"
#include "main_loop.h"
#include <curl/curl.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

/**
 * @brief Letar upp ett QSO i minneslistan via sync_uuid.
 */
static const QSO *find_qso_in_list_by_uuid(const QSOList *list, const char *uuid)
{
	if (!list || !uuid || !uuid[0]) return NULL;
	for (size_t i = 0; i < list->count; ++i) {
		if (strcmp(list->items[i].sync_uuid, uuid) == 0) {
			return &list->items[i];
		}
	}
	return NULL;
}

/**
 * @brief Laddar om logglistan från SQLite och behåller marked-flaggor samt redigeringsindex.
 */
static void reload_log_list_preserving_state(QSOList *log_list, ContestState *contest,
					     int *editing_index, const char *edit_uuid)
{
	if (!log_list || !db_is_open()) return;

	char (*marked_uuids)[36] = NULL;
	size_t marked_cnt = 0;
	for (size_t mi = 0; mi < log_list->count; ++mi) {
		if (log_list->items[mi].marked && log_list->items[mi].sync_uuid[0] != '\0') {
			marked_cnt++;
		}
	}
	if (marked_cnt > 0) {
		marked_uuids = malloc(marked_cnt * sizeof(*marked_uuids));
		if (marked_uuids) {
			size_t k = 0;
			for (size_t mi = 0; mi < log_list->count && k < marked_cnt; ++mi) {
				if (log_list->items[mi].marked && log_list->items[mi].sync_uuid[0] != '\0') {
					copy_str(marked_uuids[k++], 36, log_list->items[mi].sync_uuid);
				}
			}
		}
	}

	db_load_all_qsos(log_list);
	(void)db_poll_external_change();

	if (marked_uuids) {
		for (size_t mi = 0; mi < log_list->count; ++mi) {
			for (size_t k = 0; k < marked_cnt; ++k) {
				if (strcmp(log_list->items[mi].sync_uuid, marked_uuids[k]) == 0) {
					log_list->items[mi].marked = 1;
					break;
				}
			}
		}
		free(marked_uuids);
	}

	invalidate_log_stats_cache();
	if (contest && contest->enabled) {
		contest->next_nr = contest_compute_next_nr_for_rule(&contest->rule, log_list);
		int net_nr = net_sync_get_next_serial();
		if (net_nr > contest->next_nr) contest->next_nr = net_nr;
	}
	if (editing_index && edit_uuid && edit_uuid[0] != '\0') {
		int new_eidx = -1;
		for (size_t ei = 0; ei < log_list->count; ++ei) {
			if (strcmp(log_list->items[ei].sync_uuid, edit_uuid) == 0) {
				new_eidx = (int)ei;
				break;
			}
		}
		*editing_index = new_eidx;
	}
}

/**
 * @brief Letar upp och laddar en .contest-regel vars ID matchar contest_id (skiftlägesokänsligt).
 * @return 1 om regeln hittades och laddades in i cs, annars 0.
 */
static int find_and_load_contest_by_id(const char *contest_id, ContestState *cs, const QSOList *log_list)
{
	if (!contest_id || contest_id[0] == '\0' || !cs) return 0;
	char rnames[64][128];
	int rcnt = contest_list_rule_files(rnames, 64);
	for (int i = 0; i < rcnt; ++i) {
		char rpath[PATH_MAX];
		snprintf(rpath, sizeof(rpath), "%.3900s/%.127s", get_contests_dir_path(), rnames[i]);
		ContestRule tmp;
		if (contest_rule_load_file(rpath, &tmp, NULL, 0) == 0 &&
		    strcasecmp(tmp.id, contest_id) == 0) {
			cs->rule = tmp;
			copy_str(cs->rule_file, sizeof(cs->rule_file), rnames[i]);
			cs->enabled = 1;
			cs->next_nr = contest_compute_next_nr_for_rule(&cs->rule, log_list);
			return 1;
		}
	}
	return 0;
}

/**
 * @brief Följer automatiskt Contest Mode som annonseras av anslutna LAN-peers i Display Mode.
 * Mutera endast ContestState i minnet (skrivskyddat mot lokal databas).
 * @return 1 om visningsläget (DX <-> Contest eller tävlingsregel) ändrades, annars 0.
 */
static int display_sync_contest_from_lan(int *display_auto_contest, ContestState *cs,
					 const QSOList *log_list)
{
	if (!display_auto_contest || !cs || !net_sync_is_running()) return 0;
	NetSyncStatus nst;
	net_sync_get_status(&nst);
	if (!nst.running || nst.peer_count <= 0) return 0;

	const char *peer_cid = NULL;
	for (int i = 0; i < nst.peer_count && i < NET_SYNC_MAX_PEERS; ++i) {
		if (nst.peers[i].contest_id[0] != '\0') {
			peer_cid = nst.peers[i].contest_id;
			break;
		}
	}

	if (peer_cid != NULL) {
		if (!cs->enabled || (*display_auto_contest && strcasecmp(cs->rule.id, peer_cid) != 0)) {
			if (find_and_load_contest_by_id(peer_cid, cs, log_list)) {
				*display_auto_contest = 1;
				return 1;
			}
		}
	} else if (*display_auto_contest && cs->enabled) {
		cs->enabled = 0;
		*display_auto_contest = 0;
		return 1;
	}
	return 0;
}

/**
 * @brief Returnerar 1 om anropet ska boka tävlingslöpnummer (inte OP-/frekvensgenväg).
 */
static int contest_call_should_reserve_nr(const char *call)
{
	if (!call) return 0;
	size_t len = strlen(call);
	if (len < 2) return 0;
	/* Ignorera snabbkommandot OP / OP <signal> */
	if (strcasecmp(call, "OP") == 0 || strncasecmp(call, "OP ", 3) == 0) return 0;
	/* Kräv minst en bokstav så rena frekvensinmatningar (t.ex. 3650 / 14.215) inte bokar NR */
	for (size_t i = 0; i < len; ++i) {
		unsigned char c = (unsigned char)call[i];
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return 1;
	}
	return 0;
}

static int64_t cluster_mono_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000L;
}

/**
 * @brief Lokator som skickas till DX-klustret.
 * Contest-portabel lokator används bara när Contest Mode är på.
 */
static const char *cluster_login_grid(const ContestState *cs, const StationSettings *st)
{
	if (cs && cs->enabled)
		return contest_effective_grid(cs, st);
	if (st)
		return st->gridsquare;
	return "";
}

/**
 * @brief Startar eller stänger DX-klustrets telnet utifrån vem som är LAN-koordinator.
 * Huvudtråden äger dxcluster_start och dxcluster_stop.
 */
static void sync_cluster_session(const StationSettings *st, const ContestState *cs,
				 int display_mode)
{
	static int was_own = 0;
	static int was_coord = 0;
	static int was_conn = 0;
	static int saw_net = 0;
	static int64_t net_t0 = 0;
	static int64_t not_before = 0;

	int show = (st && st->show_cluster) ? 1 : 0;
	int net_on = net_sync_is_running();
	int64_t now = cluster_mono_ms();
	if (net_on && !saw_net) {
		saw_net = 1;
		net_t0 = now;
	}
	if (!net_on) saw_net = 0;

	net_sync_set_show_cluster(show && !display_mode);

	NetSyncStatus ns;
	memset(&ns, 0, sizeof(ns));
	if (net_on) net_sync_get_status(&ns);
	int share = net_on ? net_sync_coordinator_has_cluster_share() : 0;
	int peers_want = net_on ? net_sync_cluster_peers_want() : 0;
	int own = dxcluster_should_own_telnet(display_mode, show, net_on,
					       ns.is_coordinator, share, peers_want);
	int running = dxcluster_is_running();

	if (!net_on && (dxcluster_lan_is_up() || dxcluster_lan_is_handoff()))
		dxcluster_clear_lan_link();

	if (!own) {
		if (was_own) {
			if (running) dxcluster_stop();
			if (!net_on) {
				dxcluster_clear_lan_link();
			} else if (!display_mode && show && share && !ns.is_coordinator) {
				if (!dxcluster_lan_is_up())
					dxcluster_set_lan_handoff();
			} else if (!dxcluster_lan_is_up()) {
				dxcluster_clear_lan_link();
			}
		}
		not_before = 0;
	} else if (!running) {
		if (not_before == 0) {
			if (!net_on) {
				not_before = now;
			} else if (net_t0 > 0 && now < net_t0 + CLUSTER_SHARE_DISCOVERY_DELAY_MS) {
				not_before = net_t0 + CLUSTER_SHARE_DISCOVERY_DELAY_MS;
			} else if (!was_coord && ns.is_coordinator) {
				not_before = now + CLUSTER_HANDOFF_DELAY_MS;
			} else {
				not_before = now;
			}
		}
		if (now >= not_before && st) {
			char dxcc[64] = "";
			lookup_dxcc(st->call, dxcc, sizeof(dxcc));
			dxcluster_clear_lan_link();
			dxcluster_start(st->cluster_host, st->cluster_port, st->call,
					cluster_login_grid(cs, st), dxcc);
			not_before = 0;
		}
	} else if (st) {
		char dxcc[64] = "";
		lookup_dxcc(st->call, dxcc, sizeof(dxcc));
		dxcluster_start(st->cluster_host, st->cluster_port, st->call,
				cluster_login_grid(cs, st), dxcc);
		not_before = 0;
	} else {
		not_before = 0;
	}

	int conn = own && dxcluster_is_connected();
	if (conn && !was_conn) {
		DxSpot spots[MAX_CLUSTER_SPOTS];
		int n = 0;
		char host[64];
		int port = 0;
		DxSpot drop_sp;
		dxcluster_get_spots(spots, MAX_CLUSTER_SPOTS, NULL, &n);
		dxcluster_get_endpoint(host, sizeof(host), &port);
		net_sync_cluster_replay(spots, n, NULL);
		net_sync_cluster_state(1, host, port);
		/* Replay täcker kön. Töm den så samma spot inte skickas två gånger. */
		while (dxcluster_pop_lan_spot(&drop_sp))
			;
	} else if (!conn && was_conn && net_on) {
		net_sync_cluster_state(0, NULL, 0);
	}

	if (conn && net_on) {
		DxSpot out_sp;
		while (dxcluster_peek_lan_spot(&out_sp)) {
			net_sync_cluster_spot(&out_sp);
			if (!dxcluster_pop_lan_spot(&out_sp))
				break;
		}
	} else if (!net_on) {
		DxSpot drop_sp;
		while (dxcluster_pop_lan_spot(&drop_sp))
			;
	}

	was_conn = conn;
	was_own = own;
	was_coord = ns.is_coordinator;
}

/**
 * @brief Håller den lokala spottinglistan aktuell och speglar nya spots på LAN.
 */
static void sync_local_spots(const QSOList *log_list, int contest_mode)
{
	DxSpot out_sp;

	local_spot_expire(time(NULL));
	if (!contest_mode)
		local_spot_drop_logged(log_list);
	while (local_spot_pop_lan(&out_sp)) {
		if (net_sync_is_running())
			net_sync_local_spot(&out_sp);
	}
}

int main(int argc, char *argv[])
{
	int cli_logfile_set = 0;
	const char *cli_logfile_arg = NULL;
	int display_mode = 0;
	int cli_lang_set = 0;
	I18nLang startup_lang = I18N_SV;
	const char *cli_lang_err_arg = NULL;

	/* Steg 1–4: Sätt locale, tolka --lang och läs station.conf innan hjälp/fel skrivs */
	setlocale(LC_ALL, "");
	setlocale(LC_NUMERIC, "C");

	int cli_lang_err = i18n_resolve_cli_lang(argc, argv, CONFIG_FILE,
						 &startup_lang, &cli_lang_set,
						 &cli_lang_err_arg);
	i18n_set_lang(startup_lang);

	if (cli_lang_err == 1) {
		fprintf(stderr, i18n(MSG_CLI_LANG_MISSING_ARG), cli_lang_err_arg);
		return 1;
	} else if (cli_lang_err == 2) {
		fprintf(stderr, i18n(MSG_CLI_LANG_INVALID), cli_lang_err_arg);
		return 1;
	}

	/* Steg 5: Behandla övriga kommandoradsargument */
	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--lang") == 0) {
			++i;
		} else if (strncmp(argv[i], "--lang=", 7) == 0) {
			/* redan hanterad */
		} else if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "--logfile") == 0) {
			if (i + 1 < argc) {
				cli_logfile_arg = argv[++i];
				cli_logfile_set = 1;
			} else {
				fprintf(stderr, i18n(MSG_CLI_LOGFILE_MISSING_ARG), argv[i]);
				return 1;
			}
		} else if (strncmp(argv[i], "--logfile=", 10) == 0) {
			cli_logfile_arg = argv[i] + 10;
			cli_logfile_set = 1;
		} else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--display") == 0) {
			display_mode = 1;
		} else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			printf(i18n(MSG_CLI_HELP), DEFAULT_LOG_NAME);
			return 0;
		} else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
			printf(i18n(MSG_CLI_VERSION), APP_TITLE_STRING, APP_BUILD_DATE);
			return 0;
		} else {
			fprintf(stderr, i18n(MSG_CLI_UNKNOWN_ARG), argv[i]);
			return 1;
		}
	}

	db_set_display_node_mode(display_mode);

	/* Säkerställ att ~/.ueilogg finns och seed:a dxcc.txt vid första start */
	ensure_app_data_dir();
	ensure_dxcc_file_seeded();

	/* Initiera globala nätverksresurser (libcurl) */
	curl_global_init(CURL_GLOBAL_DEFAULT);

	/* Läs in DXCC-tabellen från ~/.ueilogg/dxcc.txt vid programstart */
	load_dxcc_file(DXCC_FILE);

	/* Verifiera checksumma på ~/.ueilogg/station.conf före inläsning */
	int tui_started = 0;
	char startup_status[160] = "";
	char rollback_note[160] = "";
	int did_rollback = 0;

	while (1) {
		ConfigChecksumStatus cstat = verify_station_config_checksum(CONFIG_FILE);
		if (cstat == CONFIG_CHECKSUM_OK || cstat == CONFIG_CHECKSUM_NOFILE) {
			if (did_rollback) {
				copy_str(startup_status, sizeof(startup_status),
					 i18n(MSG_MAIN_CFG_RESTORED));
			}
			break;
		}
		if (!tui_started) {
			tui_init();
			tui_apply_color_theme(THEME_DEFAULT);
			tui_started = 1;
		}
		int can_rb = has_station_config_backup(CONFIG_FILE);
		ConfigCheckChoice choice = run_config_checksum_modal(
			cstat == CONFIG_CHECKSUM_MISSING, can_rb,
			rollback_note[0] ? rollback_note : NULL);
		if (choice == CONFIG_CHOICE_YES) {
			if (update_station_config_checksum(CONFIG_FILE) == 0) {
				copy_str(startup_status, sizeof(startup_status),
					 i18n(MSG_MAIN_CFG_ACCEPTED));
			}
			break;
		} else if (choice == CONFIG_CHOICE_ROLLBACK && can_rb) {
			if (rollback_station_config(CONFIG_FILE) == 0) {
				did_rollback = 1;
				copy_str(rollback_note, sizeof(rollback_note),
					 i18n(MSG_MAIN_CFG_RB_BAD_SUM));
			} else {
				copy_str(rollback_note, sizeof(rollback_note),
					 i18n(MSG_MAIN_CFG_RB_FAIL));
			}
			continue;
		} else {
			tui_cleanup();
			free_dxcc_db();
			curl_global_cleanup();
			return 1;
		}
	}

	/* Läs in min stations inställningar från ~/.ueilogg/station.conf */
	StationSettings station;
	load_station_settings(CONFIG_FILE, &station);
	if (!cli_lang_set) {
		i18n_set_lang(station.language);
	}

	/* Välj databas (kommandoradsflagga har företräde före inställningen i station.conf) */
	if (cli_logfile_set && cli_logfile_arg != NULL && cli_logfile_arg[0] != '\0') {
		resolve_db_path(cli_logfile_arg, g_log_filename, sizeof(g_log_filename));
	} else {
		resolve_db_path(station.db_name, g_log_filename, sizeof(g_log_filename));
	}

	/* Öppna eller skapa SQLite3-databasen för lokal lagring (skriv aldrig ADIF över .sq3 vid fel!) */
	if (db_open(g_log_filename) != 0) {
		if (tui_started) tui_cleanup();
		fprintf(stderr, i18n(MSG_CLI_DB_OPEN_ERR), g_log_filename);
		free_dxcc_db();
		curl_global_cleanup();
		return 1;
	}

	/* Om standarddatabasen är tom och ~/.ueilogg/qsolog.adi finns, migrera automatiskt */
	if (strcmp(g_log_filename, DEFAULT_LOG_FILE) == 0) {
		db_migrate_from_adif(get_default_adif_file_path(), &station);
	}

	/* Skapa automatisk backup (.1..5) av aktiv SQLite-databas vid uppstart (ej för skrivskyddad viewer) */
	if (!display_mode && db_count_qsos() > 0) {
		(void)db_backup_rotate(g_log_filename);
	}

	/* Läs in loggboken från databasen */
	QSOList log_list = {NULL, 0, 0};
	if (db_load_all_qsos(&log_list) < 0) {
		if (tui_started) tui_cleanup();
		fprintf(stderr, i18n(MSG_CLI_DB_LOAD_ERR), g_log_filename);
		free(log_list.items);
		db_close();
		free_dxcc_db();
		curl_global_cleanup();
		return 1;
	}

	/* Beräkna och spara QRB för eventuella poster som saknar detta */
	update_all_missing_qrbs(&station, &log_list);

	/* Ladda Contest Mode innan klustret startar så set/qra får portabel lokator. */
	ContestState contest;
	ensure_contests_seeded();
	contest_state_load_from_db(&contest, &log_list);

	/* Starta asynkron inhämtning av rymdväder från https://hf.avitec.se */
	space_weather_init();
	dxcluster_init();
	local_spot_init();
	if (station.show_cluster && !display_mode && !station.net_sync.enabled) {
		char my_dxcc[64] = "";
		lookup_dxcc(station.call, my_dxcc, sizeof(my_dxcc));
		dxcluster_start(station.cluster_host, station.cluster_port, station.call,
				cluster_login_grid(&contest, &station), my_dxcc);
	}

	/* Initiera CAT-radiostyrning (Hamlib laddas dynamiskt via dlopen; ej i Display Mode) */
	rig_cat_init();
	if (station.rig.enabled && !display_mode && rig_cat_has_hamlib()) {
		rig_cat_start(&station.rig);
	}

	/* Initiera Multi-op LAN-synk (P2P-mesh) om aktiverat */
	net_sync_init();
	if (station.net_sync.enabled) {
		StationSettings ns_st = station;
		if (display_mode) ns_st.net_sync.prio = 0;
		net_sync_start(&ns_st, db_get_path(),
			       "",
			       display_mode ? "" : station.last_band,
			       display_mode ? "" : station.last_freq,
			       db_get_max_stx_number());
		if (display_mode) {
			net_sync_update_local_status("", "", "", "");
		}
	}

	/* Initiera terminalgränssnittet (ncurses) och aktivera valt tema & mus */
	if (!tui_started) {
		tui_init();
	}
	tui_apply_color_theme(station.theme);
	tui_set_mouse_enabled(station.mouse_enabled);

	/* Tillstånd för aktiv inmatning */
	QSO current_qso;
	memset(&current_qso, 0, sizeof(current_qso));
	copy_str(current_qso.freq, sizeof(current_qso.freq), station.last_freq);
	copy_str(current_qso.band, sizeof(current_qso.band), station.last_band);
	copy_str(current_qso.mode, sizeof(current_qso.mode), station.last_mode);

	int time_frozen = 0;
	int active_field = FLD_CALL;
	int band_selecting = 0;
	int preferred_col = 0;
	int field_cursor_pos = 0;
	int field_fresh = 1;
	int editing_index = -1;
	int prev_editing_index = -1;
	uint64_t last_rig_seq = 0;
	uint64_t last_qsy_fail_seq = 0;
	RigConnState prev_cat_state = RIG_CONN_DISABLED;
	int edit_from_log = 0;
	int idle_ticks_on_call = 0;
	int idle_ticks_on_qth = 0;
	int idle_ticks_on_grid = 0;
	char current_qrb[32] = "-";
	char current_quj[32] = "-";
	FocusMode focus_mode = FOCUS_INPUT;
	FocusMode prev_focus_mode = FOCUS_INPUT;
	int selected_log_pos = 0;
	int log_scroll_offset = 0;
	int selected_cluster_pos = 0;
	int cluster_scroll_offset = 0;
	UiDoubleClickState log_dbl;
	tui_reset_double_click(&log_dbl);
	char search_filter[32] = "";
	char last_lookup_call[32] = "";
	char status_msg[256] = "";
	if (startup_status[0] != '\0') {
		copy_str(status_msg, sizeof(status_msg), startup_status);
	} else if (strcmp(g_log_filename, DEFAULT_LOG_FILE) != 0) {
		snprintf(status_msg, sizeof(status_msg), i18n(MSG_MAIN_DB_LOADED),
			 120, get_path_basename(g_log_filename), log_list.count);
	}

	reset_qso_form(&current_qso, &station, &time_frozen, &active_field, &field_cursor_pos, &editing_index, last_lookup_call, current_qrb, current_quj);

	/* Contest Mode laddades före klusterstart. Fyll formuläret om läget är aktivt. */
	char contest_sent[96] = "";
	char contest_rcvd[96] = "";
	int contest_sent_cursor_after_nr = 0;
	int contest_reserved_nr = 0; /**< Bokat & låst löpnummer (STX) för påbörjat Contest-QSO (0 = ej bokat) */
	int prev_band_invalid = 0;
	int prev_mode_invalid = 0;
	double last_cat_freq_hz = 0.0;
	char prev_contest_mode[16] = "";

	if (contest.enabled) {
		if (current_qso.band[0] == '\0' && contest.rule.default_band[0] != '\0') {
			copy_str(current_qso.band, sizeof(current_qso.band), contest.rule.default_band);
		}
		if (current_qso.mode[0] == '\0' && contest.rule.default_mode[0] != '\0') {
			copy_str(current_qso.mode, sizeof(current_qso.mode), contest.rule.default_mode);
		}
		copy_str(prev_contest_mode, sizeof(prev_contest_mode), current_qso.mode);
		contest_prepare_new_entry(&contest, &station, &log_list, &current_qso,
					  contest_sent, sizeof(contest_sent),
					  contest_rcvd, sizeof(contest_rcvd),
					  &contest_sent_cursor_after_nr);
		if (!display_mode) {
			net_sync_update_local_status(station_effective_operator(&station),
						     current_qso.band, current_qso.freq,
						     contest.rule.id);
		}
	}

	/* HUVUDLOOP */
	DisplayHighlightTracker display_hl;
	display_highlight_clear(&display_hl);
	int display_auto_contest = 0;
	if (display_mode) {
		seed_display_highlights_from_log(&display_hl, &log_list);
	}

	int *focus_log_idx_buf = NULL;
	size_t focus_log_idx_cap = 0;
	int need_redraw = 1;
	time_t last_drawn_sec = 0;
	time_t last_ext_db_sec = 0;
	unsigned int last_drawn_cluster_gen = 0;
	unsigned int last_drawn_net_gen = 0;
	uint64_t last_drawn_rig_seq = (uint64_t)-1;
	int last_drawn_smeter_db = -999;
	int last_drawn_smeter_peak = -999;
	int last_drawn_tx_active = -1;
	int last_drawn_tx_w_d = -1;
	int last_drawn_tx_pk_d = -1;
	int last_drawn_lines = 0, last_drawn_cols = 0;

	while (1) {
		if (tui_quit_requested()) {
			break;
		}
		/* Uppdatera kontinuerligt UTC-tid och datum om formuläret inte är fryst */
		if (time_frozen <= 0 && (editing_index < 0 || time_frozen == -1)) {
			get_utc_strings(current_qso.date, sizeof(current_qso.date),
					current_qso.time_utc, sizeof(current_qso.time_utc),
					NULL, 0);
		}

		/* Kontrollera om bakgrundsgeokodning (Nominatim) har blivit klar */
		if (qrb_poll_geocode_update()) {
			compute_qrb_quj_str(&station, &current_qso,
					    current_qrb, sizeof(current_qrb),
					    current_quj, sizeof(current_quj));
			need_redraw = 1;
		}

		/* Kontrollera om bakgrundssökningen i QRZ.COM har blivit klar */
		char prev_qrb[32];
		copy_str(prev_qrb, sizeof(prev_qrb), current_qrb);
		char prev_status_qrz[sizeof(status_msg)];
		copy_str(prev_status_qrz, sizeof(prev_status_qrz), status_msg);
		poll_qrz_background_result(&current_qso, &log_list, &station,
					   active_field, &field_cursor_pos,
					   status_msg, sizeof(status_msg),
					   current_qrb, sizeof(current_qrb));
		if (strcmp(prev_qrb, current_qrb) != 0) {
			need_redraw = 1;
			if (current_qrb[0] != '-') {
				compute_quj_str(&station, &current_qso, current_quj, sizeof(current_quj));
			} else {
				copy_str(current_quj, sizeof(current_quj), "-");
			}
		} else if (strcmp(prev_status_qrz, status_msg) != 0) {
			need_redraw = 1;
		}

		/* Poll inkommande händelser från Multi-op LAN-synk (skriver alltid SQLite i huvudtråden) */
		{
			NetSyncEvent nev;
			int any_db_change = 0;
			int in_sync_tx = 0;
			char edit_uuid[36] = "";
			if (editing_index >= 0 && (size_t)editing_index < log_list.count) {
				copy_str(edit_uuid, sizeof(edit_uuid), log_list.items[editing_index].sync_uuid);
			}
			while (net_sync_pop_event(&nev)) {
				if (nev.kind == NET_EVT_WARNING) {
					copy_str(status_msg, sizeof(status_msg), nev.warning);
					need_redraw = 1;
				} else if (nev.kind == NET_EVT_CLUSTER_RESET) {
					dxcluster_clear_spots();
					need_redraw = 1;
				} else if (nev.kind == NET_EVT_CLUSTER_SPOT) {
					dxcluster_note_lan_spot(nev.spot.call, nev.spot.freq_khz, nev.spot.spotter,
								nev.spot.comment, nev.spot.time_str, nev.spot.band);
					need_redraw = 1;
				} else if (nev.kind == NET_EVT_CLUSTER_STATE) {
					dxcluster_set_lan_link(nev.cl_up, nev.cl_host, nev.cl_port);
					need_redraw = 1;
				} else if (nev.kind == NET_EVT_CLUSTER_DX) {
					if (!dxcluster_is_connected() ||
					    dxcluster_send_spot(nev.spot.freq_khz, nev.spot.call, nev.spot.comment) != 0) {
						net_sync_cluster_dx_nak(nev.peer_node, "OFFLINE");
					}
				} else if (nev.kind == NET_EVT_CLUSTER_DX_NAK) {
					snprintf(status_msg, sizeof(status_msg), i18n(MSG_MAIN_CLU_SPOT_REJECTED),
						 nev.cl_err[0] ? nev.cl_err : "OFFLINE");
					need_redraw = 1;
				} else if (nev.kind == NET_EVT_CLUSTER_PEER) {
					if (dxcluster_is_connected()) {
						DxSpot spots[MAX_CLUSTER_SPOTS];
						int n = 0;
						char host[64];
						int port = 0;
						dxcluster_get_spots(spots, MAX_CLUSTER_SPOTS, NULL, &n);
						dxcluster_get_endpoint(host, sizeof(host), &port);
						net_sync_cluster_replay(spots, n, nev.peer_node);
						net_sync_cluster_state(1, host, port);
					}
				} else if (nev.kind == NET_EVT_LOCAL_SPOT) {
					local_spot_note_lan(nev.spot.call, nev.spot.freq_khz, nev.spot.spotter,
							    nev.spot.comment, nev.spot.time_str, nev.spot.band,
							    nev.spot.received_at);
					need_redraw = 1;
				} else if (nev.kind == NET_EVT_LOCAL_PEER) {
					DxSpot spots[MAX_LOCAL_SPOTS];
					int n = 0;
					local_spot_get_live(spots, MAX_LOCAL_SPOTS, &n);
					net_sync_local_replay(spots, n, nev.peer_node);
				} else if (nev.kind == NET_EVT_QSO_UPSERT || nev.kind == NET_EVT_QSO_DELETE) {
					if (db_is_open()) {
						const QSO *mem_q = find_qso_in_list_by_uuid(&log_list, nev.qso.sync_uuid);
						int inc_del = (nev.kind == NET_EVT_QSO_DELETE || nev.qso.sync_deleted != 0);
						int inc_rev = (nev.qso.sync_rev > 0) ? nev.qso.sync_rev : 1;

						/* Snabbväg: om vår RAM-lista redan har lika ny eller nyare aktiv post krävs inget SQLite-lås */
						if (mem_q != NULL && !inc_del) {
							int mem_newer_or_eq = 0;
							if (mem_q->sync_rev != inc_rev) {
								mem_newer_or_eq = (mem_q->sync_rev > inc_rev);
							} else if (mem_q->sync_updated_ms != nev.qso.sync_updated_ms) {
								mem_newer_or_eq = (mem_q->sync_updated_ms > nev.qso.sync_updated_ms);
							} else {
								mem_newer_or_eq = (strcmp(mem_q->sync_origin, nev.qso.sync_origin) <= 0);
							}
							if (mem_newer_or_eq) continue;
						}

						if (!in_sync_tx) {
							in_sync_tx = (db_begin_transaction() == 0);
						}
						int changed = 0;
						int up_rc = db_upsert_synced_qso(&nev.qso, &changed);
						int mem_needs_reload = 0;
						int is_new_active_qso = 0;
						if (up_rc == 0 && !changed) {
							/* Om två instanser på samma maskin delar samma .sq3-fil har avsändaren redan
							 * skrivit posten på disk (changed == 0), men mottagarens RAM-lista är utdaterad. */
							QSO db_q;
							int in_db = db_find_qso_by_uuid(nev.qso.sync_uuid, &db_q);
							if (in_db == 1 && !db_q.sync_deleted) {
								if (mem_q == NULL) {
									mem_needs_reload = 1;
									is_new_active_qso = 1;
								} else if (mem_q->sync_rev != db_q.sync_rev ||
									   mem_q->sync_updated_ms != db_q.sync_updated_ms ||
									   strcmp(mem_q->sync_origin, db_q.sync_origin) != 0) {
									mem_needs_reload = 1;
								}
							} else if (mem_q != NULL) {
								mem_needs_reload = 1;
							}
						}
						if (up_rc == 0 && (changed || mem_needs_reload)) {
							any_db_change = 1;
							if (mem_q == NULL && !contest.enabled &&
							    nev.kind == NET_EVT_QSO_UPSERT && !nev.qso.sync_deleted &&
							    nev.qso.sync_updated_ms > 0) {
								int64_t now_ep = utc_epoch_ms();
								/* Bara nyss loggade QSO tar bort spotten. Historisk LAN-synk
								 * lämnar en respottad station kvar tills drop_logged jämför tiderna. */
								if (now_ep > 0 &&
								    llabs(now_ep - nev.qso.sync_updated_ms) <= 120000) {
									local_spot_forget_call(nev.qso.call, nev.qso.band);
								}
							}
							if ((changed || is_new_active_qso) &&
							    nev.kind == NET_EVT_QSO_UPSERT && !nev.qso.sync_deleted) {
								int64_t now_ep = utc_epoch_ms();
								int64_t diff_ms = (nev.qso.sync_updated_ms > 0 && now_ep > 0)
										  ? llabs(now_ep - nev.qso.sync_updated_ms) : 0;
								if (diff_ms <= 120000) {
									display_highlight_add(&display_hl, nev.qso.sync_uuid,
											      nev.qso.id, tui_now_ms(),
											      DISPLAY_HIGHLIGHT_MS);
								}
							}
						}
					}
				}
			}
			if (in_sync_tx) {
				db_commit_transaction();
			}
			if (any_db_change && db_is_open()) {
				reload_log_list_preserving_state(&log_list, &contest, &editing_index, edit_uuid);
				need_redraw = 1;
			} else {
				/* Bevaka även direkta SQLite-ändringar från en annan lokal instans (t.ex. när LAN-synk är av eller vid bulkimport) */
				time_t now_ext = time(NULL);
				if (now_ext != last_ext_db_sec) {
					last_ext_db_sec = now_ext;
					if (db_is_open() && db_poll_external_change()) {
						reload_log_list_preserving_state(&log_list, &contest, &editing_index, edit_uuid);
						if (display_mode) {
							seed_display_highlights_from_log(&display_hl, &log_list);
						}
						need_redraw = 1;
					}
				}
			}
		}

		sync_cluster_session(&station, &contest, display_mode);
		sync_local_spots(&log_list, contest.enabled);

		/* Display Mode: rensa utgångna 1-minuts highlights & följ ev. Contest Mode från LAN */
		if (display_mode) {
			display_highlight_prune(&display_hl, tui_now_ms());
			if (net_sync_is_running() &&
			    display_sync_contest_from_lan(&display_auto_contest, &contest, &log_list)) {
				need_redraw = 1;
			}
		}

		/* Contest Mode: Boka löpnummer direkt när man börjar skriva en anropssignal och
		 * håll det bokade numret låst tills QSO:t sparas eller rensas. För passiva klienter
		 * (utan aktiv bokning) uppdateras det förifyllda Sänt-numret omedelbart. */
		if (!display_mode && contest.enabled && contest.rule.has_nr_sent) {
			if (editing_index >= 0) {
				if (contest_reserved_nr > 0) {
					net_sync_release_serial(contest_reserved_nr);
					contest_reserved_nr = 0;
				}
			} else if (current_qso.call[0] == '\0') {
				int was_reserved = (contest_reserved_nr > 0);
				if (was_reserved) {
					net_sync_release_serial(contest_reserved_nr);
					contest_reserved_nr = 0;
				}
				int avail_nr = contest_compute_next_nr_for_rule(&contest.rule, &log_list);
				int net_nr = net_sync_get_next_serial();
				if (net_nr > avail_nr) avail_nr = net_nr;
				if (avail_nr != contest.next_nr || was_reserved) {
					contest.next_nr = avail_nr;
					contest_format_sent(&contest, &station, current_qso.mode,
							    contest.next_nr, contest_sent, sizeof(contest_sent),
							    &contest_sent_cursor_after_nr);
					if (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS) {
						field_cursor_pos = contest_sent_cursor_after_nr;
					}
					need_redraw = 1;
				}
			} else {
				/* RUN-läge: boka & lås direkt vid 2:a tecknet i anropssignalen.
				 * S&P-läge: boka först när operatören lämnat Signal-fältet (Tab/Space/klick),
				 * så man kan kolla DUPE i S&P utan att boka nummer i onödan. */
				int should_reserve = contest_call_should_reserve_nr(current_qso.call) &&
						     (contest.work_mode != CONTEST_WORK_SP || active_field != FLD_CALL);
				if (contest_reserved_nr == 0 && should_reserve) {
					/* Boka löpnumret nu så ingen annan klient tar det medan QSO:t pågår */
					int avail_nr = contest_compute_next_nr_for_rule(&contest.rule, &log_list);
					int net_nr = net_sync_get_next_serial();
					if (net_nr > avail_nr) avail_nr = net_nr;
					int got_nr = avail_nr;
					if (net_sync_is_running()) {
						if (current_qso.sync_uuid[0] == '\0') {
							db_generate_uuid_hex(current_qso.sync_uuid, sizeof(current_qso.sync_uuid));
						}
						int central_nr = net_sync_request_serial(current_qso.band, current_qso.sync_uuid, 500);
						if (central_nr > 0) got_nr = central_nr;
					}
					contest_reserved_nr = got_nr;
					contest.next_nr = got_nr;
					contest_format_sent(&contest, &station, current_qso.mode,
							    contest_reserved_nr, contest_sent, sizeof(contest_sent),
							    &contest_sent_cursor_after_nr);
					if (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS) {
						field_cursor_pos = contest_sent_cursor_after_nr;
					}
					need_redraw = 1;
				} else if (contest_reserved_nr == 0) {
					/* Ingen aktiv bokning (t.ex. S&P DUPE-koll i Signal-fältet eller 1 tecken):
					 * håll förifyllt Sänt-NR synkat med övriga klienters bokningar/loggningar. */
					int avail_nr = contest_compute_next_nr_for_rule(&contest.rule, &log_list);
					int net_nr = net_sync_get_next_serial();
					if (net_nr > avail_nr) avail_nr = net_nr;
					if (avail_nr != contest.next_nr) {
						contest.next_nr = avail_nr;
						contest_format_sent(&contest, &station, current_qso.mode,
								    contest.next_nr, contest_sent, sizeof(contest_sent),
								    &contest_sent_cursor_after_nr);
						need_redraw = 1;
					}
				}
			}
		} else if (contest_reserved_nr > 0) {
			net_sync_release_serial(contest_reserved_nr);
			contest_reserved_nr = 0;
		}

		/* Uppdatera frekvens, band och mode från ansluten radio (CAT) */
		char pre_cat_mode[16];
		copy_str(pre_cat_mode, sizeof(pre_cat_mode), current_qso.mode);
		if (!display_mode) {
			poll_rig_cat_updates(&current_qso, &station, focus_mode, active_field,
					     field_fresh, editing_index,
					     &prev_editing_index, &last_rig_seq);
			if (station.rig.enabled) {
				RigSnapshot qsy_snap;

				rig_cat_get_snapshot(&qsy_snap);
				if (qsy_snap.last_qsy_failed &&
				    qsy_snap.seq != last_qsy_fail_seq) {
					copy_str(status_msg, sizeof(status_msg),
						 i18n(MSG_RIG_QSY_FAIL));
					last_qsy_fail_seq = qsy_snap.seq;
					need_redraw = 1;
				}
			}
		}

		/* Contest Mode: VFO-wipe i S&P-läge (>500 Hz) och automatisk 59<->599 vid modebyte */
		if (!display_mode && contest.enabled) {
			if (station.rig.enabled && rig_cat_is_connected()) {
				RigSnapshot csnap;
				rig_cat_get_snapshot(&csnap);
				if (csnap.freq_hz > 0.0) {
					int suppress_wipe = 0;
					if (rig_form_pending_qsy_blocks_wipe(csnap.freq_hz)) {
						suppress_wipe = 1;
					}
					if (!suppress_wipe &&
					    last_cat_freq_hz > 0.0 &&
					    contest.work_mode == CONTEST_WORK_SP &&
					    editing_index < 0 &&
					    fabs(csnap.freq_hz - last_cat_freq_hz) > 500.0 &&
					    current_qso.call[0] != '\0') {
						current_qso.call[0] = '\0';
						current_qso.dxcc[0] = '\0';
						contest_rcvd[0] = '\0';
						time_frozen = 0;
						active_field = FLD_CALL;
						field_cursor_pos = 0;
						field_fresh = 1;
						copy_str(status_msg, sizeof(status_msg), i18n(MSG_MAIN_SP_VFO_WIPE));
					}
					last_cat_freq_hz = csnap.freq_hz;
				}
			}
			if (strcasecmp(pre_cat_mode, current_qso.mode) != 0 ||
			    strcasecmp(prev_contest_mode, current_qso.mode) != 0) {
				int old_sent_w = utf8_display_width(contest_sent);
				contest_update_sent_rst_for_mode(&contest.rule, current_qso.mode,
								 contest_sent, sizeof(contest_sent));
				int new_sent_w = utf8_display_width(contest_sent);
				contest_sent_cursor_after_nr += (new_sent_w - old_sent_w);
				if (contest_sent_cursor_after_nr < 0) contest_sent_cursor_after_nr = 0;
				if (contest_sent_cursor_after_nr > new_sent_w) contest_sent_cursor_after_nr = new_sent_w;
				copy_str(prev_contest_mode, sizeof(prev_contest_mode), current_qso.mode);
			}
		}

		/* Contest Mode: validera band/mode (pling + blinkande varning) samt DUPE / NY MULT */
		int c_is_dupe = 0;
		int c_is_new_mult = 0;
		int c_invalid_band = 0;
		int c_invalid_mode = 0;
		if (!display_mode && contest.enabled) {
			c_invalid_band = !contest_band_allowed(&contest.rule, current_qso.band);
			c_invalid_mode = !contest_mode_allowed(&contest.rule, current_qso.mode);
			if ((c_invalid_band && !prev_band_invalid) ||
			    (c_invalid_mode && !prev_mode_invalid)) {
				beep();
				if (c_invalid_band) {
					snprintf(status_msg, sizeof(status_msg),
						 i18n(MSG_MAIN_INVALID_BAND), current_qso.band, contest.rule.id);
				} else {
					snprintf(status_msg, sizeof(status_msg),
						 i18n(MSG_MAIN_INVALID_MODE), current_qso.mode, contest.rule.id);
				}
			}
			prev_band_invalid = c_invalid_band;
			prev_mode_invalid = c_invalid_mode;

			if (current_qso.call[0] != '\0') {
				int64_t ign_id = (editing_index >= 0 && (size_t)editing_index < log_list.count)
						 ? log_list.items[editing_index].id : 0;
				c_is_dupe = contest_is_dupe(&contest.rule, &log_list,
							    current_qso.call, current_qso.band,
							    current_qso.mode, ign_id);
				if (!c_is_dupe) {
					QSO tmp_q = current_qso;
					contest_parse_rcvd(&contest.rule, current_qso.mode,
							   contest_rcvd, &tmp_q,
							   contest_effective_grid(&contest, &station));
					c_is_new_mult = contest_is_new_mult(&contest.rule, &log_list,
									    tmp_q.call, tmp_q.band,
									    tmp_q.dxcc, tmp_q.gridsquare,
									    tmp_q.cqz, tmp_q.srx);
				}
			}
		}

		/* Rita huvudfönstret */
		int cur_y = 2, cur_x = 16;
		const char *active_filter = display_mode
					    ? (search_filter[0] ? search_filter : NULL)
					    : get_effective_log_filter(search_filter, &station, &current_qso, contest.enabled);
		tui_set_ring_full_log(!display_mode &&
				      log_call_filter_uses_full_log(search_filter, &station, &current_qso,
								    contest.enabled));
		if (focus_mode == FOCUS_CLUSTER && !tui_side_panel_visible(&station, display_mode)) {
			focus_mode = FOCUS_INPUT;
		}
		{
			size_t need_cap = (log_list.count > 0) ? log_list.count : 1;
			if (need_cap > focus_log_idx_cap) {
				int *nb = (int *)realloc(focus_log_idx_buf, need_cap * sizeof(int));
				if (nb) {
					focus_log_idx_buf = nb;
					focus_log_idx_cap = need_cap;
				}
			}
			int f_cnt = (focus_log_idx_buf && focus_log_idx_cap >= need_cap)
				    ? build_filtered_indices(&log_list, active_filter, focus_log_idx_buf, (int)focus_log_idx_cap)
				    : 0;
			if (f_cnt <= 0) {
				selected_log_pos = 0;
				if (focus_mode == FOCUS_LOG) {
					focus_mode = FOCUS_INPUT;
					need_redraw = 1;
				}
			} else {
				if (selected_log_pos < 0)
					selected_log_pos = 0;
				if (selected_log_pos >= f_cnt)
					selected_log_pos = f_cnt - 1;
			}
		}
		{
			DxSpot cspots[MAX_CLUSTER_SPOTS];
			int ccnt = 0;
			tui_side_panel_get_spots(&station, &current_qso, &log_list,
						 contest.enabled, cspots,
						 MAX_CLUSTER_SPOTS, &ccnt);
			if (ccnt <= 0) {
				selected_cluster_pos = 0;
			} else {
				if (selected_cluster_pos < 0)
					selected_cluster_pos = 0;
				if (selected_cluster_pos >= ccnt)
					selected_cluster_pos = ccnt - 1;
			}
		}
		RigSnapshot frame_snap;
		memset(&frame_snap, 0, sizeof(frame_snap));
		if (station.rig.enabled) {
			rig_cat_get_snapshot(&frame_snap);
		}
		publish_on_air_status(display_mode, &station, &current_qso, editing_index,
				      focus_mode, active_field, field_fresh, &contest, &frame_snap);
		if (!display_mode && station.rig.enabled) {
			if (frame_snap.state == RIG_CONN_LOCKED && prev_cat_state != RIG_CONN_LOCKED) {
				if (frame_snap.lock_owner_pid > 0) {
					snprintf(status_msg, sizeof(status_msg),
						 i18n(MSG_MAIN_CAT_LOCKED_PID),
						 frame_snap.lock_owner_pid);
				} else {
					copy_str(status_msg, sizeof(status_msg),
						 i18n(MSG_MAIN_CAT_LOCKED));
				}
				need_redraw = 1;
			} else if (frame_snap.state == RIG_CONN_CONNECTED &&
				   prev_cat_state == RIG_CONN_LOCKED) {
				copy_str(status_msg, sizeof(status_msg),
					 i18n(MSG_MAIN_CAT_TAKEN_OVER));
				need_redraw = 1;
			}
			prev_cat_state = frame_snap.state;
		} else {
			prev_cat_state = RIG_CONN_DISABLED;
		}

		MainScreenView view = {
			.st = &station,
			.qso = &current_qso,
			.focus_mode = focus_mode,
			.active_field = active_field,
			.band_selecting = band_selecting,
			.field_cursor_pos = field_cursor_pos,
			.time_frozen = time_frozen,
			.editing_index = editing_index,
			.log_list = &log_list,
			.selected_log_pos = selected_log_pos,
			.log_scroll_offset = &log_scroll_offset,
			.search_filter = active_filter,
			.status_msg = status_msg,
			.qrb_str = current_qrb,
			.quj_str = current_quj,
			.selected_cluster_pos = selected_cluster_pos,
			.cluster_scroll_offset = &cluster_scroll_offset,
			.contest = &contest,
			.contest_sent = contest_sent,
			.contest_rcvd = contest_rcvd,
			.contest_is_dupe = c_is_dupe,
			.contest_is_new_mult = c_is_new_mult,
			.contest_invalid_band = c_invalid_band,
			.contest_invalid_mode = c_invalid_mode,
			.display_mode = display_mode,
			.ring_mode = ring_mode_is_on(),
			.display_highlights = &display_hl
		};

		/* Rita endast om skärmen när något faktiskt har ändrats (UTC-sekund, CAT/mätare, kluster, storlek eller input) */
		time_t cur_sec = time(NULL);
		unsigned int cur_cgen = station.show_local_spot ? local_spot_get_generation()
					: (station.show_cluster ? dxcluster_get_generation() : 0);
		unsigned int cur_ngen = net_sync_get_generation();
		int cur_sm_db = frame_snap.smeter_valid ? frame_snap.smeter_db : -999;
		int cur_sm_pk = frame_snap.smeter_valid ? frame_snap.smeter_peak_db : -999;
		int cur_tx_w_d = frame_snap.tx_power_valid ? (int)(frame_snap.tx_power_w * 10.0f) : -1;
		int cur_tx_pk_d = frame_snap.tx_power_valid ? (int)(frame_snap.tx_power_peak_w * 10.0f) : -1;

		if (need_redraw ||
		    cur_sec != last_drawn_sec || cur_cgen != last_drawn_cluster_gen ||
		    cur_ngen != last_drawn_net_gen ||
		    frame_snap.seq != last_drawn_rig_seq ||
		    cur_sm_db != last_drawn_smeter_db || cur_sm_pk != last_drawn_smeter_peak ||
		    frame_snap.tx_active != last_drawn_tx_active ||
		    cur_tx_w_d != last_drawn_tx_w_d || cur_tx_pk_d != last_drawn_tx_pk_d ||
		    LINES != last_drawn_lines || COLS != last_drawn_cols) {
			draw_main_screen(&view, &cur_y, &cur_x);
			need_redraw = 0;
			last_drawn_sec = cur_sec;
			last_drawn_cluster_gen = cur_cgen;
			last_drawn_net_gen = cur_ngen;
			last_drawn_rig_seq = frame_snap.seq;
			last_drawn_smeter_db = cur_sm_db;
			last_drawn_smeter_peak = cur_sm_pk;
			last_drawn_tx_active = frame_snap.tx_active;
			last_drawn_tx_w_d = cur_tx_w_d;
			last_drawn_tx_pk_d = cur_tx_pk_d;
			last_drawn_lines = LINES;
			last_drawn_cols = COLS;
		}

		/* Anpassa väntetid för mjuk realtidsuppdatering (S-meter, TX-effekt, VFO, UTC).
		 * Använd tui_poll_get_wch() så att ncurses get_wch() aldrig kan blockera efter KEY_MOUSE. */
		int ui_tmo = 250;
		if (station.rig.enabled && frame_snap.state == RIG_CONN_CONNECTED && station.rig.poll_ms < ui_tmo) {
			ui_tmo = (station.rig.poll_ms < 40) ? 40 : station.rig.poll_ms;
		}

		/* Läs in användartangent med garanterad timeout (skilj på KEY_CODE_YES och Unicode >= 256) */
		int input_res = ERR;
		wint_t wch = 0;
		int ch = ERR;
		if (tui_consume_settings_request()) {
			ch = KEY_F(12);
		} else {
			input_res = tui_poll_get_wch(ui_tmo, &wch);
			ch = (input_res == ERR) ? ERR :
			     ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		}
		if (ch != ERR) {
			need_redraw = 1;
		}
		if (ch == ERR) {
			if (display_mode) continue;
			int call_idle_target = (500 + ui_tmo - 1) / ui_tmo;
			int geo_idle_target  = (750 + ui_tmo - 1) / ui_tmo;
			/* Paus i inmatning: utför automatiska uppslag när användaren stannar upp (pausas i Contest Mode) */
			if (!contest.enabled && focus_mode == FOCUS_INPUT && active_field == FLD_CALL && current_qso.call[0] != '\0') {
				idle_ticks_on_call++;
				if (idle_ticks_on_call == call_idle_target) {
					maybe_lookup_call_details(&current_qso, &log_list, &station,
								  last_lookup_call, sizeof(last_lookup_call),
								  status_msg, sizeof(status_msg));
					compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
					need_redraw = 1;
				}
			}
			if (focus_mode == FOCUS_INPUT && active_field == FLD_QTH && current_qso.qth[0] != '\0') {
				idle_ticks_on_qth++;
				if (idle_ticks_on_qth == geo_idle_target) {
					compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
					need_redraw = 1;
				}
			}
			if (focus_mode == FOCUS_INPUT && active_field == FLD_GRID && current_qso.gridsquare[0] != '\0') {
				idle_ticks_on_grid++;
				if (idle_ticks_on_grid == geo_idle_target) {
					if (is_valid_locator(current_qso.gridsquare)) {
						compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
						need_redraw = 1;
					}
				}
			}
			continue;
		}

		idle_ticks_on_call = 0;
		idle_ticks_on_qth = 0;
		idle_ticks_on_grid = 0;

		/* Mus, globala funktionstangenter och fokuslägen */
		{
			AppLoopCtx inctx = {
				.ch = &ch,
				.wch = wch,
				.input_res = input_res,
				.active_filter = active_filter,
				.c_is_dupe = c_is_dupe,
				.view = &view,
				.cur_y = &cur_y,
				.cur_x = &cur_x,
				.display_mode = &display_mode,
				.station = &station,
				.current_qso = &current_qso,
				.log_list = &log_list,
				.contest = &contest,
				.focus_mode = &focus_mode,
				.prev_focus_mode = &prev_focus_mode,
				.active_field = &active_field,
				.band_selecting = &band_selecting,
				.preferred_col = &preferred_col,
				.field_cursor_pos = &field_cursor_pos,
				.field_fresh = &field_fresh,
				.editing_index = &editing_index,
				.edit_from_log = &edit_from_log,
				.time_frozen = &time_frozen,
				.selected_log_pos = &selected_log_pos,
				.log_scroll_offset = &log_scroll_offset,
				.selected_cluster_pos = &selected_cluster_pos,
				.cluster_scroll_offset = &cluster_scroll_offset,
				.log_dbl = &log_dbl,
				.search_filter = search_filter,
				.search_sz = sizeof(search_filter),
				.last_lookup_call = last_lookup_call,
				.lookup_sz = sizeof(last_lookup_call),
				.status_msg = status_msg,
				.status_sz = sizeof(status_msg),
				.current_qrb = current_qrb,
				.qrb_sz = sizeof(current_qrb),
				.current_quj = current_quj,
				.quj_sz = sizeof(current_quj),
				.contest_sent = contest_sent,
				.sent_sz = sizeof(contest_sent),
				.contest_rcvd = contest_rcvd,
				.rcvd_sz = sizeof(contest_rcvd),
				.contest_sent_cursor_after_nr = &contest_sent_cursor_after_nr,
				.contest_reserved_nr = &contest_reserved_nr,
				.display_auto_contest = &display_auto_contest,
				.display_hl = &display_hl,
				.need_redraw = &need_redraw,
			};
			AppInputAction act = APP_INPUT_NEXT;

			if (ch == KEY_MOUSE) {
				act = main_input_mouse(&inctx);
			}
			if (act == APP_INPUT_NEXT) {
				act = main_input_global(&inctx);
			}
			if (act == APP_INPUT_BREAK) {
				break;
			}
			if (act == APP_INPUT_CONTINUE) {
				continue;
			}
			if (act == APP_INPUT_NEXT) {
				act = main_input_cluster(&inctx);
			}
			if (act == APP_INPUT_CONTINUE) {
				continue;
			}
			if (act == APP_INPUT_NEXT) {
				act = main_input_log(&inctx);
			}
			if (act == APP_INPUT_CONTINUE) {
				continue;
			}
			if (act == APP_INPUT_NEXT) {
				act = main_input_form(&inctx);
			}
			if (act == APP_INPUT_BREAK) {
				break;
			}
			if (act == APP_INPUT_CONTINUE) {
				continue;
			}
		}

	}

	/* Spara eventuella radioinställningar vid avslut (ej om ett historiskt QSO redigeras) */
	if (editing_index < 0) {
		if (active_field == FLD_FREQ && current_qso.freq[0] != '\0') {
			char nf[32];
			if (parse_and_normalize_freq(current_qso.freq, nf, sizeof(nf)) > 0.0) {
				copy_str(current_qso.freq, sizeof(current_qso.freq), nf);
			}
			char nb[16] = "";
			resolve_band_from_freq(current_qso.freq, nb, sizeof(nb));
			if (nb[0] != '\0') {
				copy_str(current_qso.band, sizeof(current_qso.band), nb);
			}
		} else if (active_field == FLD_MODE && current_qso.mode[0] != '\0') {
			trim_str(current_qso.mode);
			to_upper_str(current_qso.mode);
		}
		persist_qso_radio_settings(&current_qso, &station);
	}

	/* Rensa resurser och stäng alla bakgrundstrådar parallellt */
	free(focus_log_idx_buf);
	rig_cat_signal_stop();
	net_sync_signal_stop();
	qrz_signal_stop();
	dxcluster_signal_stop();
	space_weather_signal_stop();
	qrb_signal_stop();
	tui_cleanup();

	rig_cat_cleanup();
	net_sync_stop();
	qrz_cleanup();
	dxcluster_stop();
	space_weather_cleanup();
	qrb_cleanup();
	free(log_list.items);
	free_dxcc_db();
	db_close();
	curl_global_cleanup();

	return 0;
}
