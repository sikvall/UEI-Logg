/**
 * @file main.c
 * @brief Huvudprogram och händelseloop för qsolog – ett modernt TUI-loggprogram för amatörradio.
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
#include "rig_cat.h"
#include "rig_settings.h"
#include "net_sync.h"

/**
 * @brief Läser tillbaka uppdaterad synk-metadata (sync_rev/updated_ms/origin) från SQLite
 * och broadcastar QSO:t över LAN-synk med bibehållen lokal marked-flagga.
 */
static void sync_broadcast_qso_from_db(QSO *item)
{
	if (!item || !db_is_open() || item->sync_uuid[0] == '\0') return;
	int local_marked = item->marked;
	QSO fresh;
	if (db_find_qso_by_uuid(item->sync_uuid, &fresh) == 1) {
		*item = fresh;
		item->marked = local_marked;
		net_sync_broadcast_upsert(&fresh);
	}
}
#include "tui.h"
#include "util.h"
#include "help.h"
#include <curl/curl.h>
#include <errno.h>
#include <locale.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

/**
 * @brief Returnerar aktuell UTC-epoktid i millisekunder (CLOCK_REALTIME).
 */
static int64_t current_utc_epoch_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
	return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

/**
 * @brief Initierar 1-minuts highlight-listan i Display Mode med eventuella QSO:n som loggats < 60 s sedan.
 */
static int64_t *s_ring_ids;
static int s_ring_on;

static void ring_mode_clear(void)
{
	free(s_ring_ids);
	s_ring_ids = NULL;
	s_ring_on = 0;
	tui_set_ring_hidden(NULL, 0);
	tui_set_ring_mode(0);
}

static int ring_mode_arm(const QSOList *list)
{
	int n = 0;
	if (list != NULL) {
		for (size_t i = 0; i < list->count; ++i) {
			if (list->items[i].handled != 0 && list->items[i].id > 0)
				n++;
		}
	}
	int64_t *ids = NULL;
	if (n > 0) {
		ids = malloc((size_t)n * sizeof(*ids));
		if (ids == NULL)
			return -1;
		int k = 0;
		for (size_t i = 0; i < list->count; ++i) {
			if (list->items[i].handled != 0 && list->items[i].id > 0)
				ids[k++] = list->items[i].id;
		}
	}
	free(s_ring_ids);
	s_ring_ids = ids;
	s_ring_on = 1;
	tui_set_ring_hidden(ids, n);
	tui_set_ring_mode(1);
	return n;
}

static void ring_note_db_switch(const char *before, const char *after,
				char *status, size_t status_sz,
				int *sel, int *scroll)
{
	if (!s_ring_on || before == NULL || after == NULL || strcmp(before, after) == 0)
		return;
	ring_mode_clear();
	if (sel != NULL)
		*sel = 0;
	if (scroll != NULL)
		*scroll = 0;
	if (status != NULL && status_sz > 0) {
		size_t len = strlen(status);
		const char *note = " Ringläge avstängt.";
		if (len + strlen(note) + 1 <= status_sz)
			memcpy(status + len, note, strlen(note) + 1);
	}
}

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

static void seed_display_highlights_from_log(DisplayHighlightTracker *tr, const QSOList *list)
{
	if (!tr || !list || list->count == 0) return;
	int64_t now_epoch = current_utc_epoch_ms();
	int64_t now_mono  = tui_now_ms();
	if (now_epoch <= 0) return;
	for (size_t i = 0; i < list->count; ++i) {
		const QSO *q = &list->items[i];
		if (q->sync_updated_ms <= 0) continue;
		int64_t age_ms = now_epoch - q->sync_updated_ms;
		if (age_ms >= -5000 && age_ms < DISPLAY_HIGHLIGHT_MS) {
			int64_t rem = DISPLAY_HIGHLIGHT_MS - (age_ms > 0 ? age_ms : 0);
			display_highlight_add(tr, q->sync_uuid, q->id, now_mono, rem);
		}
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
 * @brief Överskrivning av ett UTF-8-tecken på given teckenposition (OVR-läge i Contest Mode).
 */
static void utf8_overwrite_char_at(char *str, size_t max_size, int *char_pos,
				   const char *u8, size_t u8_len)
{
	if (!str || !char_pos || !u8 || u8_len == 0 || max_size < 2) return;
	int cur_w = utf8_display_width(str);
	if (*char_pos >= cur_w) {
		utf8_insert_char_at(str, max_size, char_pos, u8, u8_len);
		return;
	}
	size_t b_start = utf8_char_to_byte(str, *char_pos);
	size_t b_end = utf8_char_to_byte(str, *char_pos + 1);
	size_t total_len = strlen(str);
	size_t old_char_len = (b_end > b_start) ? (b_end - b_start) : 0;
	if (total_len - old_char_len + u8_len + 1 > max_size) return;

	memmove(str + b_start + u8_len, str + b_end, total_len - b_end + 1);
	memcpy(str + b_start, u8, u8_len);
	(*char_pos)++;
}

/**
 * @brief Kontrollerar om en sträng i Signal-fältet är en ren frekvens (kHz eller MHz, t.ex. 3650 eller 14.215).
 */
static int is_freq_shortcut_string(const char *s)
{
	if (!s || s[0] == '\0') return 0;
	int digits = 0, dots = 0;
	for (const char *p = s; *p != '\0'; ++p) {
		if (isdigit((unsigned char)*p)) digits++;
		else if (*p == '.' || *p == ',') dots++;
		else return 0;
	}
	return (digits >= 3 && dots <= 1);
}

/**
 * @brief Returnerar nästa/föregående fält i Contest Modes 7-fältsordning
 * (alla synliga fält i inmatningsrutan: Signal, Sänt, Mott, Band, Frekv, Mode, Datum, Tid, Not).
 */
static int contest_step_field(int cur_field, int dir)
{
	static const int ORDER[9] = {
		FLD_CALL, FLD_RSTS, FLD_RSTR,
		FLD_BAND, FLD_FREQ, FLD_MODE, FLD_DATE, FLD_TIME,
		FLD_COMM
	};
	int idx = 0;
	for (int i = 0; i < 9; ++i) {
		if (ORDER[i] == cur_field) {
			idx = i;
			break;
		}
	}
	idx = (idx + dir + 9) % 9;
	return ORDER[idx];
}

static double g_pending_qsy_target_hz = 0.0;
static time_t g_pending_qsy_until = 0;

static int issue_programmatic_qsy(double target_hz, const char *rig_mode)
{
	int rc = rig_cat_qsy_async(target_hz, rig_mode);
	if (rc == 0 && target_hz > 0.0) {
		g_pending_qsy_target_hz = target_hz;
		g_pending_qsy_until = time(NULL) + 3;
	}
	return rc;
}

static const char *get_effective_log_filter(const char *search_filter,
					    const StationSettings *station,
					    const QSO *qso,
					    int contest_enabled)
{
	if (search_filter && search_filter[0] != '\0') return search_filter;
	if (!contest_enabled && station && station->filter_log &&
	    qso && qso->call[0] != '\0') {
		return qso->call;
	}
	return NULL;
}

static void maybe_qsy_from_form(const QSO *current_qso, const StationSettings *station,
				int left_field, int editing_index, int field_was_edited,
				char *status_msg, size_t status_sz);

/**
 * @brief Normaliserar, sparar och skickar ev. CAT-QSY när användaren lämnar ett fält i Contest Mode.
 */
static void contest_commit_field_on_leave(QSO *qso, int leaving_field, int field_was_edited,
					  int editing_index, ContestState *cs,
					  StationSettings *st, const QSOList *log_list,
					  char *contest_sent, size_t sent_sz,
					  char *contest_rcvd, size_t rcvd_sz,
					  char *status_msg, size_t status_sz)
{
	if (!qso || !cs || !st) return;
	if (leaving_field == FLD_CALL && qso->call[0] != '\0') {
		lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
		if (contest_rcvd && contest_rcvd[0] == '\0') {
			contest_autofill(&cs->rule, log_list, qso->call,
					 qso->mode, contest_rcvd, rcvd_sz);
		}
	} else if (leaving_field == FLD_FREQ && qso->freq[0] != '\0') {
		char nf[32];
		if (parse_and_normalize_freq(qso->freq, nf, sizeof(nf)) > 0.0) {
			copy_str(qso->freq, sizeof(qso->freq), nf);
		}
		char nb[16] = "";
		resolve_band_from_freq(qso->freq, nb, sizeof(nb));
		if (nb[0] != '\0') {
			copy_str(qso->band, sizeof(qso->band), nb);
		}
		persist_qso_radio_settings(qso, st);
		maybe_qsy_from_form(qso, st, FLD_FREQ, editing_index, field_was_edited,
				    status_msg, status_sz);
	} else if (leaving_field == FLD_MODE && qso->mode[0] != '\0') {
		trim_str(qso->mode);
		to_upper_str(qso->mode);
		persist_qso_radio_settings(qso, st);
		if (contest_sent && sent_sz > 0) {
			contest_update_sent_rst_for_mode(&cs->rule, qso->mode, contest_sent, sent_sz);
		}
		maybe_qsy_from_form(qso, st, FLD_MODE, editing_index, field_was_edited,
				    status_msg, status_sz);
	} else if (leaving_field == FLD_DATE && qso->date[0] != '\0') {
		format_date_yyyy_mm_dd(qso->date, qso->date, sizeof(qso->date));
	} else if (leaving_field == FLD_TIME && qso->time_utc[0] != '\0') {
		format_time_hh_mm(qso->time_utc, qso->time_utc, sizeof(qso->time_utc));
	} else if (leaving_field == FLD_COMM) {
		trim_str(qso->comment);
	}
}

/**
 * @brief Flyttar fokus från inmatningsrutan till QSO-listan om minst en loggrad finns synlig.
 * @return 1 om fokus flyttades till FOCUS_LOG, annars 0.
 */
static int enter_log_focus_from_input(const QSOList *log_list, const StationSettings *station,
				      const QSO *current_qso, const char *search_filter,
				      int contest_enabled, FocusMode *focus_mode,
				      int *selected_log_pos, int *log_scroll_offset,
				      char *status_msg, size_t status_sz)
{
	if (!log_list || log_list->count == 0) {
		return 0;
	}
	const char *cur_filter = get_effective_log_filter(search_filter, station, current_qso, contest_enabled);
	int max_f = (int)log_list->count;
	int *tmp = malloc((size_t)max_f * sizeof(int));
	int f_cnt = tmp ? build_filtered_indices(log_list, cur_filter, tmp, max_f) : 0;
	free(tmp);
	if (f_cnt <= 0) {
		return 0;
	}
	*focus_mode = FOCUS_LOG;
	*selected_log_pos = 0;
	*log_scroll_offset = 0;
	copy_str(status_msg, status_sz,
		 "Loggrader: w/s=Flytta, c=Färg, r=Rensa färg/märk, Ins=Märk, ^L=QRZ, F5=Hant/Ny, F6=Noter, F7=Alla, F8=Radera, Enter=Redigera.");
	return 1;
}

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

/**
 * @brief Förbereder Sänt/Mott-buffertar och nästa löpnummer inför ett nytt Contest-QSO.
 */
static void contest_prepare_new_entry(ContestState *cs, const StationSettings *st,
				      const QSOList *list, const QSO *qso,
				      char *sent_buf, size_t sent_sz,
				      char *rcvd_buf, size_t rcvd_sz,
				      int *cursor_after_nr)
{
	if (!cs || !cs->enabled) return;
	cs->next_nr = contest_compute_next_nr_for_rule(&cs->rule, list);
	int net_nr = net_sync_get_next_serial();
	if (net_nr > cs->next_nr) cs->next_nr = net_nr;
	contest_format_sent(cs, st, qso ? qso->mode : cs->rule.default_mode,
			    cs->next_nr, sent_buf, sent_sz, cursor_after_nr);
	if (rcvd_buf && rcvd_sz > 0) rcvd_buf[0] = '\0';
}

/**
 * @brief Loggar ett sparat QSO vid index qso_idx direkt mot QRZ.COM Logbook API,
 * uppdaterar statusfältet under och efter sändning samt sätter handled = 1 vid OK
 * eller låter raden vara kvar som ny (handled = 0) vid fel.
 */
static int log_qso_to_qrz(int qso_idx, const MainScreenView *view,
			  char *status_msg, size_t status_sz)
{
	if (!view || !view->log_list || !view->st ||
	    qso_idx < 0 || (size_t)qso_idx >= view->log_list->count) {
		return 0;
	}
	QSOList *log_list = view->log_list;
	const StationSettings *station = view->st;
	QSO *target = &log_list->items[qso_idx];

	snprintf(status_msg, status_sz, "Loggar %s (%s %s) till QRZ.COM...",
		 target->call, target->band, target->mode);
	int cur_y = 2, cur_x = 16;
	MainScreenView draw_v = *view;
	draw_v.status_msg = status_msg;
	draw_main_screen(&draw_v, &cur_y, &cur_x);
	refresh();

	char err_buf[192] = "";
	char logid_buf[32] = "";
	int ok = qrz_logbook_insert_ex(station->qrz_api_key, target, station,
				       logid_buf, sizeof(logid_buf),
				       err_buf, sizeof(err_buf));
	if (ok) {
		target->handled = 1;
		if (logid_buf[0] != '\0') {
			copy_str(target->qrz_logid, sizeof(target->qrz_logid), logid_buf);
		}
		if (db_is_open() && target->id > 0) {
			db_set_handled(target->id, 1);
			if (logid_buf[0] != '\0') {
				db_set_qrz_logid(target->id, logid_buf);
			}
			sync_broadcast_qso_from_db(target);
		} else if (!db_is_open()) {
			save_all_qsos_adif(LOG_FILE, log_list, station);
		}
		snprintf(status_msg, status_sz, "Loggade %s (%s %s) – QRZ.COM OK (✓)",
			 target->call, target->band, target->mode);
		return 1;
	} else {
		target->handled = 0;
		if (db_is_open() && target->id > 0) {
			db_set_handled(target->id, 0);
			sync_broadcast_qso_from_db(target);
		} else if (!db_is_open()) {
			save_all_qsos_adif(LOG_FILE, log_list, station);
		}
		snprintf(status_msg, status_sz, "Fel: QRZ.COM (%s): %s (kvar som ny ✗)",
			 target->call, err_buf[0] ? err_buf : "Misslyckades");
		return 0;
	}
}

/**
 * @brief Uppdaterar härledda QSO-fält (DXCC, band, QRB, QUJ) efter radering/backspace i ett inmatningsfält.
 */
static void update_qso_derived_after_removal(QSO *qso, int active_field,
					     const StationSettings *st,
					     char *last_lookup_call,
					     char *current_qrb, size_t qrb_sz,
					     char *current_quj, size_t quj_sz,
					     int clear_qrb_on_call)
{
	if (active_field == FLD_CALL) {
		if (last_lookup_call) last_lookup_call[0] = '\0';
		lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
		if (clear_qrb_on_call) {
			copy_str(current_qrb, qrb_sz, "-");
			copy_str(current_quj, quj_sz, "-");
		}
	} else if (active_field == FLD_FREQ && qso->freq[0] != '\0') {
		resolve_band_from_freq(qso->freq, qso->band, sizeof(qso->band));
	} else if (active_field == FLD_GRID) {
		if ((qso->gridsquare[0] == '\0' && qso->qth[0] != '\0') ||
		    is_valid_locator(qso->gridsquare) == 6) {
			compute_qrb_quj_str(st, qso, current_qrb, qrb_sz, current_quj, quj_sz);
		} else {
			copy_str(current_qrb, qrb_sz, "-");
			copy_str(current_quj, quj_sz, "-");
		}
	} else if (active_field == FLD_QTH && qso->qth[0] == '\0') {
		if (is_valid_locator(qso->gridsquare)) {
			compute_qrb_quj_str(st, qso, current_qrb, qrb_sz, current_quj, quj_sz);
		} else {
			copy_str(current_qrb, qrb_sz, "-");
			copy_str(current_quj, quj_sz, "-");
		}
	}
}

/**
 * @brief Pollar senaste CAT-tillståndet från bakgrundstråden och uppdaterar formuläret.
 * Skriver aldrig över fält vid redigering av ett befintligt QSO (editing_index >= 0),
 * men återställer radions live-frekvens direkt när redigeringen avslutas.
 */
static void poll_rig_cat_updates(QSO *current_qso, StationSettings *station,
				 FocusMode focus_mode, int active_field,
				 int field_fresh, int editing_index,
				 int *prev_editing_index, uint64_t *last_rig_seq)
{
	if (!current_qso || !station || !prev_editing_index || !last_rig_seq) {
		return;
	}
	if (*prev_editing_index >= 0 && editing_index < 0) {
		/* Redigering avslutades: tvinga omedelbar återställning till radions frekvens */
		*last_rig_seq = 0;
	}
	*prev_editing_index = editing_index;

	if (!station->rig.enabled || !rig_cat_has_hamlib()) {
		return;
	}

	RigSnapshot snap;
	rig_cat_get_snapshot(&snap);
	if (snap.state != RIG_CONN_CONNECTED || snap.seq == 0 || snap.seq == *last_rig_seq) {
		return;
	}

	if (editing_index >= 0) {
		/* Aldrig överskriv ett befintligt QSO som redigeras */
		*last_rig_seq = snap.seq;
		return;
	}

	if (focus_mode == FOCUS_INPUT && !field_fresh &&
	    (active_field == FLD_FREQ || active_field == FLD_BAND || active_field == FLD_MODE)) {
		/* Vänta tills användaren lämnar fältet som just redigeras manuellt */
		return;
	}

	if (snap.freq_mhz_str[0] != '\0') {
		copy_str(current_qso->freq, sizeof(current_qso->freq), snap.freq_mhz_str);
		copy_str(station->last_freq, sizeof(station->last_freq), snap.freq_mhz_str);
	}
	if (snap.band[0] != '\0') {
		copy_str(current_qso->band, sizeof(current_qso->band), snap.band);
		copy_str(station->last_band, sizeof(station->last_band), snap.band);
	}
	if (station->rig.sync_mode != RIG_SYNC_MODE_OFF && snap.raw_mode[0] != '\0') {
		char mapped_mode[16];
		rig_cat_map_hamlib_mode_to_log(snap.raw_mode, current_qso->mode,
					       station->rig.sync_mode,
					       mapped_mode, sizeof(mapped_mode));
		if (mapped_mode[0] != '\0') {
			copy_str(current_qso->mode, sizeof(current_qso->mode), mapped_mode);
			copy_str(station->last_mode, sizeof(station->last_mode), mapped_mode);
		}
	}

	*last_rig_seq = snap.seq;
}

/**
 * @brief Sprider stationens aktuella OP/band/frekvens/tävling till anslutna peers.
 *
 * HELLO bär med startvärdena, men rutan "I luften" i visningsläget läser därefter
 * bara PEER_STATUS. Bandbyte via CAT, bandväljare, pilar, frekvensgenväg eller
 * klusterspot måste därför annonseras här. Oförändrade värden skickas inte om.
 * Visningsläget annonserar inget (tom status = passiv skärm). Halvfärdig
 * frekvensinmatning och redigering av ett redan loggat QSO är inte "i luften"
 * när ingen radio är ansluten.
 */
static void publish_on_air_status(int display_mode, const StationSettings *st,
				  const QSO *qso, int editing_index,
				  FocusMode focus_mode, int active_field, int field_fresh,
				  const ContestState *contest, const RigSnapshot *snap)
{
	const char *band;
	const char *freq;
	const char *cid;
	int cat_live;

	if (display_mode || !st || !qso || !net_sync_is_running()) return;

	band = qso->band;
	freq = qso->freq;
	cat_live = (st->rig.enabled && snap && snap->state == RIG_CONN_CONNECTED &&
		    (snap->band[0] != '\0' || snap->freq_mhz_str[0] != '\0'));
	if (cat_live) {
		if (snap->band[0] != '\0') band = snap->band;
		if (snap->freq_mhz_str[0] != '\0') freq = snap->freq_mhz_str;
	} else if (editing_index >= 0 ||
		   (focus_mode == FOCUS_INPUT && !field_fresh &&
		    (active_field == FLD_FREQ || active_field == FLD_BAND))) {
		return;
	}

	cid = (contest && contest->enabled) ? contest->rule.id : "";
	net_sync_update_local_status(station_effective_operator(st), band, freq, cid);
}

/**
 * @brief Skickar QSY till radion när användaren manuellt ändrat frekvens, band eller mode
 * i QSO-formuläret (aldrig vid redigering av ett befintligt QSO).
 */
static void maybe_qsy_from_form(const QSO *current_qso, const StationSettings *station,
				int left_field, int editing_index, int field_was_edited,
				char *status_msg, size_t status_sz)
{
	if (!current_qso || !station || editing_index >= 0 || !field_was_edited) {
		return;
	}
	if (!station->rig.enabled || !station->rig.qsy_on_form_edit || !rig_cat_is_connected()) {
		return;
	}
	if (left_field != FLD_FREQ && left_field != FLD_BAND && left_field != FLD_MODE) {
		return;
	}

	double mhz = parse_and_normalize_freq(current_qso->freq, NULL, 0);
	if (mhz <= 0.0) {
		return;
	}

	char rig_mode[16] = "";
	if (left_field == FLD_MODE || station->rig.sync_mode != RIG_SYNC_MODE_OFF) {
		const char *eff_mode = current_qso->mode;
		if (left_field != FLD_MODE &&
		    (strcasecmp(eff_mode, "DATA") == 0 ||
		     strcasecmp(eff_mode, "PKTUSB") == 0 ||
		     strcasecmp(eff_mode, "PKTLSB") == 0)) {
			/* Sprid aldrig USB-D/LSB-D (DATA) automatiskt vid vanligt band-/frekvensbyte */
			eff_mode = "SSB";
		}
		rig_cat_map_log_mode_to_rig(eff_mode, mhz, rig_mode, sizeof(rig_mode));
	}

	RigSnapshot snap;
	rig_cat_get_snapshot(&snap);
	double target_hz = mhz * 1000000.0;
	double diff_hz = snap.freq_hz - target_hz;
	if (diff_hz < 0.0) {
		diff_hz = -diff_hz;
	}

	int freq_changed = (diff_hz >= 500.0);
	int mode_changed = (rig_mode[0] != '\0' && strcmp(snap.raw_mode, rig_mode) != 0);
	if (!freq_changed && !mode_changed) {
		return;
	}

	issue_programmatic_qsy(target_hz, rig_mode[0] ? rig_mode : NULL);
	if (status_msg && status_sz > 0) {
		if (rig_mode[0] != '\0') {
			snprintf(status_msg, status_sz, "CAT QSY -> %.3f MHz (%s)", mhz, rig_mode);
		} else {
			snprintf(status_msg, status_sz, "CAT QSY -> %.3f MHz", mhz);
		}
	}
}

/**
 * @brief Programmets huvudfunktion: initierar delsystem, laddar data och driver händelseloopen.
 * @return 0 vid normal avslutning.
 */
int main(int argc, char *argv[])
{
	int cli_logfile_set = 0;
	const char *cli_logfile_arg = NULL;
	int display_mode = 0;

	/* Behandla kommandoradsargument */
	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "--logfile") == 0) {
			if (i + 1 < argc) {
				cli_logfile_arg = argv[++i];
				cli_logfile_set = 1;
			} else {
				fprintf(stderr, "Fel: %s kräver ett filnamn som argument.\n", argv[i]);
				return 1;
			}
		} else if (strncmp(argv[i], "--logfile=", 10) == 0) {
			cli_logfile_arg = argv[i] + 10;
			cli_logfile_set = 1;
		} else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--display") == 0) {
			display_mode = 1;
		} else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			printf("Användning: ueilogg [alternativ]\n\n"
			       "Alternativ:\n"
			       "  -l, --logfile <filnamn>  Använd angiven databasfil som loggbok (default: ~/.ueilogg/%s)\n"
			       "  -d, --display            Starta i skrivskyddat visningsläge (Display Mode, ruta I luften)\n"
			       "  -h, --help               Visa denna hjälpinformation\n"
			       "  -v, --version            Visa versionsinformation\n",
			       DEFAULT_LOG_NAME);
			return 0;
		} else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
			printf("%s (byggd %s)\n", APP_TITLE_STRING, APP_BUILD_DATE);
			return 0;
		} else {
			fprintf(stderr, "Okänt argument: %s\nKör 'ueilogg --help' för information om tillåtna argument.\n", argv[i]);
			return 1;
		}
	}

	/* Sätt UTF-8 locale för korrekt teckenbredd, men håll LC_NUMERIC på "C" (alltid '.' i flyttal) */
	setlocale(LC_ALL, "");
	setlocale(LC_NUMERIC, "C");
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
					 "Konfiguration återställd från tidigare backup.");
			}
			break;
		}
		if (!tui_started) {
			tui_init();
			apply_color_theme(THEME_DEFAULT);
			tui_started = 1;
		}
		int can_rb = has_station_config_backup(CONFIG_FILE);
		ConfigCheckChoice choice = run_config_checksum_modal(
			cstat == CONFIG_CHECKSUM_MISSING, can_rb,
			rollback_note[0] ? rollback_note : NULL);
		if (choice == CONFIG_CHOICE_YES) {
			if (update_station_config_checksum(CONFIG_FILE) == 0) {
				copy_str(startup_status, sizeof(startup_status),
					 "Konfigurationsfil accepterad – ny checksumma sparad.");
			}
			break;
		} else if (choice == CONFIG_CHOICE_ROLLBACK && can_rb) {
			if (rollback_station_config(CONFIG_FILE) == 0) {
				did_rollback = 1;
				copy_str(rollback_note, sizeof(rollback_note),
					 "Rollback utförd, men återställd fil har också ogiltig checksumma.");
			} else {
				copy_str(rollback_note, sizeof(rollback_note),
					 "Kunde inte utföra rollback till tidigare version.");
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

	/* Välj databas (kommandoradsflagga har företräde före inställningen i station.conf) */
	if (cli_logfile_set && cli_logfile_arg != NULL && cli_logfile_arg[0] != '\0') {
		resolve_db_path(cli_logfile_arg, g_log_filename, sizeof(g_log_filename));
	} else {
		resolve_db_path(station.db_name, g_log_filename, sizeof(g_log_filename));
	}

	/* Öppna eller skapa SQLite3-databasen för lokal lagring (skriv aldrig ADIF över .sq3 vid fel!) */
	if (db_open(g_log_filename) != 0) {
		if (tui_started) tui_cleanup();
		fprintf(stderr, "Fel: Kunde inte öppna SQLite3-databasen '%s'. Avbryter för att skydda databasfilen.\n",
			g_log_filename);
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
		fprintf(stderr, "Fel: Kunde inte läsa in QSO från SQLite3-databasen '%s'.\n", g_log_filename);
		free(log_list.items);
		db_close();
		free_dxcc_db();
		curl_global_cleanup();
		return 1;
	}

	/* Beräkna och spara QRB för eventuella poster som saknar detta */
	update_all_missing_qrbs(&station, &log_list);

	/* Starta asynkron inhämtning av rymdväder från https://hf.avitec.se */
	space_weather_init();
	dxcluster_init();
	if (station.show_cluster && !display_mode) {
		char my_dxcc[64] = "";
		lookup_dxcc(station.call, my_dxcc, sizeof(my_dxcc));
		dxcluster_start(station.cluster_host, station.cluster_port, station.call, station.gridsquare, my_dxcc);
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
	apply_color_theme(station.theme);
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
		snprintf(status_msg, sizeof(status_msg), "Databas: %.*s (%zu QSO inlästa).",
			 120, get_path_basename(g_log_filename), log_list.count);
	}

	reset_qso_form(&current_qso, &station, &time_frozen, &active_field, &field_cursor_pos, &editing_index, last_lookup_call, current_qrb, current_quj);

	/* Ladda Contest Mode-tillstånd från öppen SQLite-databas (DX-mode om ej aktiverat) */
	ContestState contest;
	char contest_sent[96] = "";
	char contest_rcvd[96] = "";
	int contest_sent_cursor_after_nr = 0;
	int contest_reserved_nr = 0; /**< Bokat & låst löpnummer (STX) för påbörjat Contest-QSO (0 = ej bokat) */
	int prev_band_invalid = 0;
	int prev_mode_invalid = 0;
	double last_cat_freq_hz = 0.0;
	char prev_contest_mode[16] = "";

	ensure_contests_seeded();
	contest_state_load_from_db(&contest, &log_list);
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
	int last_drawn_ctrl = -1;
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
		char prev_status_qrz[128];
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
							if ((changed || is_new_active_qso) &&
							    nev.kind == NET_EVT_QSO_UPSERT && !nev.qso.sync_deleted) {
								int64_t now_ep = current_utc_epoch_ms();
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
		}

		/* Contest Mode: VFO-wipe i S&P-läge (>500 Hz) och automatisk 59<->599 vid modebyte */
		if (!display_mode && contest.enabled) {
			if (station.rig.enabled && rig_cat_is_connected()) {
				RigSnapshot csnap;
				rig_cat_get_snapshot(&csnap);
				if (csnap.freq_hz > 0.0) {
					int suppress_wipe = 0;
					if (g_pending_qsy_target_hz > 0.0) {
						suppress_wipe = 1;
						if (fabs(csnap.freq_hz - g_pending_qsy_target_hz) <= 500.0 ||
						    time(NULL) > g_pending_qsy_until) {
							g_pending_qsy_target_hz = 0.0;
						}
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
						copy_str(status_msg, sizeof(status_msg), "S&P VFO-wipe: Signal rensad.");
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
						 "OGILTIGT BAND (%s) i %s!", current_qso.band, contest.rule.id);
				} else {
					snprintf(status_msg, sizeof(status_msg),
						 "OGILTIGT MODE (%s) i %s!", current_qso.mode, contest.rule.id);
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
		if (focus_mode == FOCUS_CLUSTER && (display_mode || !station.show_cluster || COLS < 74)) {
			focus_mode = FOCUS_INPUT;
		}
		if (focus_mode == FOCUS_LOG) {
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
			if (f_cnt == 0) {
				focus_mode = FOCUS_INPUT;
				need_redraw = 1;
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
						 "CAT upptagen av annan UEI-Logg (PID %ld) – väntar tills den släpps.",
						 frame_snap.lock_owner_pid);
				} else {
					copy_str(status_msg, sizeof(status_msg),
						 "CAT upptagen av annan UEI-Logg – väntar tills den släpps.");
				}
				need_redraw = 1;
			} else if (frame_snap.state == RIG_CONN_CONNECTED &&
				   prev_cat_state == RIG_CONN_LOCKED) {
				copy_str(status_msg, sizeof(status_msg),
					 "CAT-anslutning övertagen – radion är nu ansluten.");
				need_redraw = 1;
			}
			prev_cat_state = frame_snap.state;
		} else {
			prev_cat_state = RIG_CONN_DISABLED;
		}

		int cur_ctrl = tui_is_ctrl_pressed();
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
			.ring_mode = s_ring_on,
			.ctrl_pressed = cur_ctrl,
			.display_highlights = &display_hl
		};

		/* Rita endast om skärmen när något faktiskt har ändrats (UTC-sekund, Ctrl, CAT/mätare, kluster, storlek eller input) */
		time_t cur_sec = time(NULL);
		unsigned int cur_cgen = station.show_cluster ? dxcluster_get_generation() : 0;
		unsigned int cur_ngen = net_sync_get_generation();
		int cur_sm_db = frame_snap.smeter_valid ? frame_snap.smeter_db : -999;
		int cur_sm_pk = frame_snap.smeter_valid ? frame_snap.smeter_peak_db : -999;
		int cur_tx_w_d = frame_snap.tx_power_valid ? (int)(frame_snap.tx_power_w * 10.0f) : -1;
		int cur_tx_pk_d = frame_snap.tx_power_valid ? (int)(frame_snap.tx_power_peak_w * 10.0f) : -1;

		if (need_redraw || cur_ctrl != last_drawn_ctrl ||
		    cur_sec != last_drawn_sec || cur_cgen != last_drawn_cluster_gen ||
		    cur_ngen != last_drawn_net_gen ||
		    frame_snap.seq != last_drawn_rig_seq ||
		    cur_sm_db != last_drawn_smeter_db || cur_sm_pk != last_drawn_smeter_peak ||
		    frame_snap.tx_active != last_drawn_tx_active ||
		    cur_tx_w_d != last_drawn_tx_w_d || cur_tx_pk_d != last_drawn_tx_pk_d ||
		    LINES != last_drawn_lines || COLS != last_drawn_cols) {
			draw_main_screen(&view, &cur_y, &cur_x);
			need_redraw = 0;
			last_drawn_ctrl = cur_ctrl;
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

		/* Anpassa väntetid för mjuk realtidsuppdatering (Ctrl-detektor, S-meter, TX-effekt, VFO, UTC).
		 * Använd tui_poll_get_wch() så att ncurses get_wch() aldrig kan blockera efter KEY_MOUSE. */
		int ui_tmo = 250;
		if (tui_has_live_ctrl_detector() && ui_tmo > 50) {
			ui_tmo = 50;
		}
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

		/* MUSHANTERING PÅ HUVUDSKÄRMEN */
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) != OK) {
				continue;
			}
			UiHitResult hit = tui_hit_test_main(tui_get_main_hitboxes(), mev.y, mev.x);

			/* Mushjul upp/ned */
			int wheel_dir = 0;
			if (mev.bstate & BUTTON4_PRESSED) {
				wheel_dir = -1;
			}
#ifdef BUTTON5_PRESSED
			else if (mev.bstate & BUTTON5_PRESSED) {
				wheel_dir = +1;
			}
#endif
			if (display_mode) {
				if (wheel_dir != 0 && log_list.count > 0) {
					int max_e = (int)log_list.count;
					int *tmp_f = malloc((size_t)max_e * sizeof(int));
					int f_cnt = tmp_f ? build_filtered_indices(&log_list, active_filter, tmp_f, max_e) : 0;
					free(tmp_f);
					if (f_cnt > 0) {
						int avail = get_avail_log_rows_display(&station, contest.enabled);
						log_scroll_offset += wheel_dir * 3;
						if (log_scroll_offset + avail > f_cnt) log_scroll_offset = f_cnt - avail;
						if (log_scroll_offset < 0) log_scroll_offset = 0;
					}
					continue;
				}
				if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (hit.kind == HIT_FKEY && hit.index != ERR) {
						ch = hit.index;
					} else if (hit.kind == HIT_LAN_INDICATOR) {
						run_net_sync_status_modal(&station);
						continue;
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else if (wheel_dir != 0) {
				if (hit.kind == HIT_CLUSTER_SPOT || hit.kind == HIT_CLUSTER_BOX ||
				    hit.kind == HIT_CLUSTER_TITLE) {
					DxSpot cspots[MAX_CLUSTER_SPOTS];
					int ccnt = 0;
					dxcluster_get_spots(cspots, MAX_CLUSTER_SPOTS,
							    station.cluster_band_filter ? current_qso.band : NULL,
							    &ccnt);
					selected_cluster_pos += wheel_dir * 2;
					if (selected_cluster_pos < 0) selected_cluster_pos = 0;
					if (selected_cluster_pos >= ccnt) selected_cluster_pos = (ccnt > 0) ? ccnt - 1 : 0;
					cluster_scroll_offset += wheel_dir * 2;
					if (cluster_scroll_offset < 0) cluster_scroll_offset = 0;
					if (ccnt > 0 && cluster_scroll_offset >= ccnt) cluster_scroll_offset = ccnt - 1;
				} else if (log_list.count > 0) {
					int max_e = (int)log_list.count;
					int *tmp_f = malloc((size_t)max_e * sizeof(int));
					int f_cnt = tmp_f ? build_filtered_indices(&log_list, active_filter, tmp_f, max_e) : 0;
					free(tmp_f);
					if (f_cnt > 0) {
						selected_log_pos += wheel_dir * 3;
						if (selected_log_pos < 0) selected_log_pos = 0;
						if (selected_log_pos >= f_cnt) selected_log_pos = f_cnt - 1;
						int avail = get_avail_log_rows_ex(&station, contest.enabled);
						log_scroll_offset += wheel_dir * 3;
						if (log_scroll_offset + avail > f_cnt) log_scroll_offset = f_cnt - avail;
						if (log_scroll_offset < 0) log_scroll_offset = 0;
					}
				}
				continue;
			}

			/* Högerklick på en loggrad: toggla mellan Ny (✗) och Hanterad (✓) */
			if ((mev.bstate & (BUTTON3_CLICKED | BUTTON3_PRESSED)) &&
			    hit.kind == HIT_LOG_ROW && hit.index >= 0) {
				focus_mode = FOCUS_LOG;
				selected_log_pos = hit.index;
				ch = KEY_F(5);
			} else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
				if (hit.kind != HIT_LOG_ROW) {
					tui_reset_double_click(&log_dbl);
				}
				if (hit.kind == HIT_FKEY && hit.index != ERR) {
					ch = hit.index;
				} else if (hit.kind == HIT_CAT_INDICATOR) {
					if (!rig_cat_has_hamlib()) {
						copy_str(status_msg, sizeof(status_msg),
							 "Hamlib saknas på systemet (installera libhamlib4t64 / hamlib).");
					} else {
						run_rig_settings_editor(&station, status_msg, sizeof(status_msg));
						apply_color_theme(station.theme);
					}
					continue;
				} else if (hit.kind == HIT_LAN_INDICATOR) {
					run_net_sync_status_modal(&station);
					continue;
				} else if (hit.kind == HIT_OP_INDICATOR) {
					if (run_operator_switch_modal(&station, &log_list, status_msg, sizeof(status_msg))) {
						save_station_settings(CONFIG_FILE, &station);
						net_sync_update_local_status(station_effective_operator(&station),
									     current_qso.band, current_qso.freq,
									     contest.enabled ? contest.rule.id : "");
					}
					continue;
				} else if (hit.kind == HIT_CLOCK_BADGE) {
					focus_mode = FOCUS_INPUT;
					ch = KEY_F(2);
				} else if (hit.kind == HIT_CLUSTER_TITLE) {
					ch = 2; /* Ctrl+B: toggla bandfilter */
				} else if (hit.kind == HIT_CLUSTER_SPOT && hit.index >= 0) {
					if (editing_index >= 0 || time_frozen > 0) {
						copy_str(status_msg, sizeof(status_msg),
							 "Pågående QSO påbörjat – tryck Esc för att rensa innan ny klusterspot väljs.");
						continue;
					}
					/* Enkelklick i DX-klustret väljer spot direkt och QSY:ar radion */
					prev_focus_mode = focus_mode;
					focus_mode = FOCUS_CLUSTER;
					selected_cluster_pos = hit.index;
					ch = '\n';
				} else if (hit.kind == HIT_CLUSTER_BOX) {
					if (focus_mode != FOCUS_CLUSTER) {
						prev_focus_mode = focus_mode;
						focus_mode = FOCUS_CLUSTER;
					}
					continue;
				} else if (hit.kind == HIT_INPUT_FIELD &&
					   hit.index >= 0 && hit.index < QSO_FIELD_COUNT) {
					if (focus_mode == FOCUS_INPUT && active_field != hit.index) {
						if (contest.enabled) {
							int old_sent_w = utf8_display_width(contest_sent);
							contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
										      editing_index, &contest, &station, &log_list,
										      contest_sent, sizeof(contest_sent),
										      contest_rcvd, sizeof(contest_rcvd),
										      status_msg, sizeof(status_msg));
							int new_sent_w = utf8_display_width(contest_sent);
							contest_sent_cursor_after_nr += (new_sent_w - old_sent_w);
							if (contest_sent_cursor_after_nr < 0) contest_sent_cursor_after_nr = 0;
							if (contest_sent_cursor_after_nr > new_sent_w) contest_sent_cursor_after_nr = new_sent_w;
						} else {
							apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
										      last_lookup_call, sizeof(last_lookup_call),
										      status_msg, sizeof(status_msg),
										      current_qrb, sizeof(current_qrb),
										      current_quj, sizeof(current_quj));
							maybe_qsy_from_form(&current_qso, &station, active_field,
									    editing_index, !field_fresh,
									    status_msg, sizeof(status_msg));
						}
					}
					focus_mode = FOCUS_INPUT;
					active_field = hit.index;
					preferred_col = field_default_col(active_field);
					if (contest.enabled && active_field == FLD_RSTS) {
						field_cursor_pos = contest_sent_cursor_after_nr;
						field_fresh = 0;
					} else if (contest.enabled && active_field == FLD_RSTR) {
						field_cursor_pos = utf8_display_width(contest_rcvd);
						field_fresh = 0;
					} else if (contest.enabled && active_field == FLD_CALL) {
						field_cursor_pos = utf8_display_width(current_qso.call);
						field_fresh = 0;
					} else {
						field_cursor_pos = 0;
						field_fresh = 1;
					}
					if (active_field == FLD_BAND) {
						ch = '\n';
					} else {
						continue;
					}
				} else if (hit.kind == HIT_INPUT_BOX) {
					focus_mode = FOCUS_INPUT;
					continue;
				} else if (hit.kind == HIT_LOG_ROW && hit.index >= 0) {
					focus_mode = FOCUS_LOG;
					selected_log_pos = hit.index;
					if ((mev.bstate & BUTTON1_DOUBLE_CLICKED) ||
					    tui_check_double_click(&log_dbl, hit.index, tui_now_ms())) {
						ch = '\n';
					} else {
						continue;
					}
				} else if (hit.kind == HIT_LOG_BOX) {
					if (log_list.count > 0) {
						focus_mode = FOCUS_LOG;
					}
					continue;
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		/* GLOBALA FUNKTIONSTANGENTER */
		if (ch == 22) {
			/* Ctrl+V (^V): Växla skrivskyddat Display Mode (visningsläge för LAN-skärm) */
			band_selecting = 0;
			display_mode = !display_mode;
			if (display_mode) {
				if (contest_reserved_nr > 0) {
					net_sync_release_serial(contest_reserved_nr);
					contest_reserved_nr = 0;
				}
				if (station.show_cluster) {
					dxcluster_stop();
				}
				if (station.rig.enabled) {
					rig_cat_stop();
				}
				net_sync_update_local_status("", "", "", "");
				focus_mode = FOCUS_INPUT;
				selected_log_pos = 0;
				log_scroll_offset = 0;
				seed_display_highlights_from_log(&display_hl, &log_list);
			} else {
				if (display_auto_contest) {
					display_auto_contest = 0;
					contest_state_load_from_db(&contest, &log_list);
				}
				focus_mode = FOCUS_INPUT;
				selected_log_pos = 0;
				log_scroll_offset = 0;
				if (station.show_cluster) {
					char my_dxcc[64] = "";
					lookup_dxcc(station.call, my_dxcc, sizeof(my_dxcc));
					dxcluster_start(station.cluster_host, station.cluster_port,
							station.call, station.gridsquare, my_dxcc);
				}
				if (station.rig.enabled && rig_cat_has_hamlib() && !rig_cat_is_connected()) {
					rig_cat_start(&station.rig);
				}
				net_sync_update_local_status(station_effective_operator(&station),
							     current_qso.band, current_qso.freq,
							     contest.enabled ? contest.rule.id : "");
				copy_str(status_msg, sizeof(status_msg),
					 "Åter i normalt loggläge (Ctrl+V för visningsläge).");
			}
			continue;
		}
		if (ch == 7) {
			/* Ctrl+G: ringläge. Globalt, även i Display Mode och Contest. */
			band_selecting = 0;
			if (s_ring_on) {
				ring_mode_clear();
				copy_str(status_msg, sizeof(status_msg),
					 "Ringläge av: hela loggen visas.");
			} else {
				int n = ring_mode_arm(&log_list);
				if (n < 0) {
					copy_str(status_msg, sizeof(status_msg),
						 "Fel: kunde inte slå på ringläget.");
				} else if (n == 0) {
					copy_str(status_msg, sizeof(status_msg),
						 "Ringläge på: inga tidigare hanterade QSO att dölja. Ctrl+G visar hela loggen.");
				} else {
					snprintf(status_msg, sizeof(status_msg),
						 "Ringläge på: %d tidigare hanterade QSO dolda. Ctrl+G visar hela loggen.",
						 n);
				}
			}
			selected_log_pos = 0;
			log_scroll_offset = 0;
			continue;
		}
		if (display_mode) {
			/* Skrivskyddat visningsläge: endast bläddring, sökning, noter, statistik, hjälp, F12 & avslut */
			if (ch == 27) {
				if (search_filter[0] != '\0') {
					search_filter[0] = '\0';
					log_scroll_offset = 0;
				}
				continue;
			} else if (ch == KEY_F(3) || ch == 6) {
				run_search_bar(&station, search_filter, sizeof(search_filter));
				log_scroll_offset = 0;
				continue;
			} else if (ch == KEY_F(6)) {
				station.show_notes = !station.show_notes;
				save_station_settings(CONFIG_FILE, &station);
				continue;
			} else if (ch == 1) {
				show_statistics_view(&log_list, &station);
				continue;
			} else if (ch == KEY_F(9)) {
				run_help_modal(&station);
				continue;
			} else if (ch == KEY_F(10) || ch == 17) {
				break;
			} else if (ch == KEY_F(12)) {
				char db_before[128];
				copy_str(db_before, sizeof(db_before), station.db_name);
				run_settings_modal(&station, &current_qso, &editing_index, &log_list,
						   &selected_log_pos, &log_scroll_offset,
						   status_msg, sizeof(status_msg));
				ring_note_db_switch(db_before, station.db_name, status_msg, sizeof(status_msg),
						    &selected_log_pos, &log_scroll_offset);
				display_auto_contest = 0;
				contest_state_load_from_db(&contest, &log_list);
				if (station.net_sync.enabled) {
					StationSettings ns_st = station;
					ns_st.net_sync.prio = 0;
					net_sync_start(&ns_st, db_get_path(),
						       "", "", "",
						       db_get_max_stx_number());
					net_sync_update_local_status("", "", "", "");
				} else {
					net_sync_stop();
				}
				dxcluster_stop();
				rig_cat_stop();
				continue;
			} else if (ch == KEY_UP || ch == KEY_DOWN || ch == KEY_PPAGE || ch == KEY_NPAGE ||
				   ch == KEY_HOME || ch == KEY_SHOME || ch == KEY_A1 || ch == KEY_CTRL_HOME ||
				   ch == KEY_END  || ch == KEY_SEND  || ch == KEY_LL || ch == KEY_C1 || ch == KEY_CTRL_END) {
				int max_f = (int)log_list.count > 0 ? (int)log_list.count : 1;
				int *f_idx = malloc((size_t)max_f * sizeof(int));
				int f_cnt = f_idx ? build_filtered_indices(&log_list, active_filter, f_idx, max_f) : 0;
				int avail = get_avail_log_rows_display(&station, contest.enabled);
				if (f_cnt > 0) {
					if (ch == KEY_UP) {
						if (log_scroll_offset > 0) log_scroll_offset--;
					} else if (ch == KEY_DOWN) {
						if (log_scroll_offset + 1 < f_cnt) log_scroll_offset++;
					} else if (ch == KEY_PPAGE) {
						log_scroll_offset -= avail;
						if (log_scroll_offset < 0) log_scroll_offset = 0;
					} else if (ch == KEY_NPAGE) {
						log_scroll_offset += avail;
						if (log_scroll_offset + avail > f_cnt) log_scroll_offset = f_cnt - avail;
						if (log_scroll_offset < 0) log_scroll_offset = 0;
					} else if (ch == KEY_HOME || ch == KEY_SHOME || ch == KEY_A1 || ch == KEY_CTRL_HOME) {
						log_scroll_offset = 0;
					} else {
						int max_off = f_cnt - avail;
						log_scroll_offset = (max_off > 0) ? max_off : 0;
					}
				}
				free(f_idx);
				continue;
			}
			continue;
		}
		if (ch == 27) {
			if (focus_mode == FOCUS_CLUSTER) {
				focus_mode = prev_focus_mode;
				copy_str(status_msg, sizeof(status_msg),
					 (focus_mode == FOCUS_LOG) ? "Tillbaka till loggraderna." : "Tillbaka till inmatningsfälten.");
				continue;
			}
			/* ESC: Återställ sökning om aktiv, annars lämna loggläge eller rensa formulär */
			if (search_filter[0] != '\0') {
				search_filter[0] = '\0';
				selected_log_pos = 0;
				log_scroll_offset = 0;
				copy_str(status_msg, sizeof(status_msg),
					 s_ring_on ? "Sökning återställd."
						   : "Sökning återställd – hela loggen visas.");
				continue;
			}
			if (focus_mode == FOCUS_LOG) {
				focus_mode = FOCUS_INPUT;
				field_cursor_pos = 0;
				field_fresh = 1;
				copy_str(status_msg, sizeof(status_msg), "Åter i inmatningsfälten.");
				continue;
			}
			focus_mode = FOCUS_INPUT;
			band_selecting = 0;
			edit_from_log = 0;
			reset_qso_form(&current_qso, &station, &time_frozen, &active_field, &field_cursor_pos, &editing_index, last_lookup_call, current_qrb, current_quj);
			if (contest.enabled) {
				contest_prepare_new_entry(&contest, &station, &log_list, &current_qso,
							  contest_sent, sizeof(contest_sent),
							  contest_rcvd, sizeof(contest_rcvd),
							  &contest_sent_cursor_after_nr);
			}
			field_fresh = 1;
			preferred_col = 0;
			copy_str(status_msg, sizeof(status_msg), "Formulär rensat – UTC-klockan tickar igen.");
			continue;
		} else if (ch == KEY_F(3) || ch == 6) {
			/* F3 eller Ctrl+F: Sök i logglistan */
			band_selecting = 0;
			int confirmed = run_search_bar(&station, search_filter, sizeof(search_filter));
			selected_log_pos = 0;
			log_scroll_offset = 0;
			if (confirmed) {
				if (search_filter[0] != '\0') {
					int max_f = (int)log_list.count > 0 ? (int)log_list.count : 1;
					int *tmp = malloc((size_t)max_f * sizeof(int));
					int hits = tmp ? build_filtered_indices(&log_list, search_filter, tmp, max_f) : 0;
					free(tmp);
					snprintf(status_msg, sizeof(status_msg), "Sökning '%s': %d träffar. (Esc återställer)", search_filter, hits);
				} else {
					copy_str(status_msg, sizeof(status_msg),
						 s_ring_on ? "Sökning återställd."
							   : "Sökning återställd – hela loggen visas.");
				}
			}
			continue;
		} else if (ch == KEY_F(4) || ch == 15) {
			/* F4 eller Ctrl+O: Växla fokus mellan inmatningsfält och loggrader */
			band_selecting = 0;
			if (focus_mode == FOCUS_CLUSTER) {
				focus_mode = prev_focus_mode;
				copy_str(status_msg, sizeof(status_msg),
					 (focus_mode == FOCUS_LOG) ? "Tillbaka till loggraderna." : "Tillbaka till inmatningsfälten.");
				continue;
			}
			const char *cur_filter = get_effective_log_filter(search_filter, &station, &current_qso, contest.enabled);
			if (focus_mode == FOCUS_INPUT) {
				int max_f = (int)log_list.count > 0 ? (int)log_list.count : 1;
				int *tmp = malloc((size_t)max_f * sizeof(int));
				int f_cnt = tmp ? build_filtered_indices(&log_list, cur_filter, tmp, max_f) : 0;
				free(tmp);

				if (f_cnt > 0) {
					focus_mode = FOCUS_LOG;
					if (selected_log_pos >= f_cnt) selected_log_pos = 0;
					copy_str(status_msg, sizeof(status_msg), "Loggrader: w/s=Flytta, c=Färg, r=Rensa färg/märk, Ins=Märk, ^L=QRZ, F5=Hant/Ny, F6=Noter, F7=Alla, F8=Radera, Enter=Redigera.");
				} else {
					copy_str(status_msg, sizeof(status_msg), "Inga loggrader att välja ännu.");
				}
			} else {
				focus_mode = FOCUS_INPUT;
				edit_from_log = 0;
				field_cursor_pos = 0;
				field_fresh = 1;
				copy_str(status_msg, sizeof(status_msg), "Åter i inmatningsfälten.");
			}
			continue;
		} else if (ch == KEY_F(6)) {
			/* F6: Växla visning av noteringar i loggraderna (på/av) */
			station.show_notes = !station.show_notes;
			save_station_settings(CONFIG_FILE, &station);
			snprintf(status_msg, sizeof(status_msg), "Noteringar i loggen: %s",
				 station.show_notes ? "PÅ" : "AV");
			continue;
		} else if (ch == 1) {
			/* Ctrl+A (^A): Utökad statistikskärm (globalt) */
			show_statistics_view(&log_list, &station);
			continue;
		} else if (ch == 16) {
			/* Ctrl+P (^P): Snabbyte av aktiv operatörssignal (OP) */
			if (run_operator_switch_modal(&station, &log_list, status_msg, sizeof(status_msg))) {
				save_station_settings(CONFIG_FILE, &station);
				net_sync_update_local_status(station_effective_operator(&station),
							     current_qso.band, current_qso.freq,
							     contest.enabled ? contest.rule.id : "");
			}
			continue;
		} else if (ch == KEY_F(9)) {
			/* F9: Visa tangentbordshjälp */
			run_help_modal(&station);
			continue;
		} else if (ch == KEY_F(10) || ch == 17) {
			/* F10 eller Ctrl+Q: Avsluta programmet */
			break;
		} else if (ch == KEY_F(1) || ch == KEY_F(11) || ch == 4) {
			/* F1, F11 eller Ctrl+D: Toggla DX-Kluster (vertikal ruta på vänster sida) */
			station.show_cluster = !station.show_cluster;
			save_station_settings(CONFIG_FILE, &station);
			if (station.show_cluster) {
				char my_dxcc[64] = "";
				lookup_dxcc(station.call, my_dxcc, sizeof(my_dxcc));
				dxcluster_start(station.cluster_host, station.cluster_port, station.call, station.gridsquare, my_dxcc);
				snprintf(status_msg, sizeof(status_msg), "DX-Kluster PÅ (%s:%d). F1/^D=Dölj, ^B=Filter, ^S=Spotta",
					 station.cluster_host, station.cluster_port);
			} else {
				dxcluster_stop();
				copy_str(status_msg, sizeof(status_msg), "DX-Kluster AV (frånkopplat).");
			}
			continue;
		} else if (ch == 2) {
			/* Ctrl+B: Toggla bandfilter för DX-Klustret */
			station.cluster_band_filter = !station.cluster_band_filter;
			save_station_settings(CONFIG_FILE, &station);
			if (station.cluster_band_filter) {
				snprintf(status_msg, sizeof(status_msg), "DX-Kluster: Visar endast inställt band (%s).",
					 current_qso.band[0] ? current_qso.band : "Alla");
			} else {
				copy_str(status_msg, sizeof(status_msg), "DX-Kluster: Visar alla band oavsett inställning.");
			}
			continue;
		} else if (ch == 11) {
			/* Ctrl+K: Hoppa till klusterrutan eller tillbaka där man kom ifrån */
			if (focus_mode == FOCUS_CLUSTER) {
				focus_mode = prev_focus_mode;
				copy_str(status_msg, sizeof(status_msg),
					 (focus_mode == FOCUS_LOG) ? "Tillbaka till loggraderna." : "Tillbaka till inmatningsfälten.");
			} else {
				if (COLS < 74) {
					copy_str(status_msg, sizeof(status_msg), "Fönstret är för smalt för DX-Kluster (minst 74 kolumner).");
					continue;
				}
				if (!station.show_cluster) {
					station.show_cluster = 1;
					save_station_settings(CONFIG_FILE, &station);
					char my_dxcc[64] = "";
					lookup_dxcc(station.call, my_dxcc, sizeof(my_dxcc));
					dxcluster_start(station.cluster_host, station.cluster_port, station.call, station.gridsquare, my_dxcc);
				}
				prev_focus_mode = focus_mode;
				focus_mode = FOCUS_CLUSTER;
				copy_str(status_msg, sizeof(status_msg), "DX-Kluster fokus: Pilar=Bläddra, Enter=Välj signal, Esc/^K=Återgå.");
			}
			continue;
		} else if (ch == 19) {
			/* Ctrl+S: Spotta inställd anropssignal på klustret */
			if (current_qso.call[0] == '\0') {
				copy_str(status_msg, sizeof(status_msg), "Ange en anropssignal först för att spotta.");
				continue;
			}
			double mhz = parse_and_normalize_freq(current_qso.freq, NULL, 0);
			if (mhz <= 0.0) {
				copy_str(status_msg, sizeof(status_msg), "Ange en giltig frekvens först för att spotta.");
				continue;
			}
			double khz = mhz * 1000.0;
			if (rig_cat_is_connected()) {
				RigSnapshot rsnap;
				rig_cat_get_snapshot(&rsnap);
				if (rsnap.freq_hz > 0.0 &&
				    strcmp(rsnap.freq_mhz_str, current_qso.freq) == 0) {
					khz = rsnap.freq_hz / 1000.0;
				}
			}
			char sp_comment[128] = "";
			if (current_qso.mode[0] != '\0' && current_qso.comment[0] != '\0') {
				snprintf(sp_comment, sizeof(sp_comment), "%.30s %.60s", current_qso.mode, current_qso.comment);
			} else if (current_qso.mode[0] != '\0') {
				copy_str(sp_comment, sizeof(sp_comment), current_qso.mode);
			} else if (current_qso.comment[0] != '\0') {
				copy_str(sp_comment, sizeof(sp_comment), current_qso.comment);
			} else {
				copy_str(sp_comment, sizeof(sp_comment), "UEI-Logg");
			}

			int s_res = dxcluster_send_spot(khz, current_qso.call, sp_comment);
			if (s_res == 0) {
				snprintf(status_msg, sizeof(status_msg), "Spottade %s på %.1f kHz på klustret (%s)!",
					 current_qso.call, khz, station.cluster_host);
			} else {
				snprintf(status_msg, sizeof(status_msg), "Kunde inte spotta (klustret ej anslutet – F11/^D för att ansluta).");
			}
			continue;
		} else if (ch == 23 && focus_mode == FOCUS_INPUT) {
			/* Ctrl+W i inmatningsrutan: Växla sömlöst mellan DX-mode och Contest-mode */
			band_selecting = 0;
			if (contest.enabled) {
				contest.enabled = 0;
				contest_state_save_to_db(&contest);
				snprintf(status_msg, sizeof(status_msg),
					 "Växlade till DX-läge (Ctrl+W för att återgå till %s).",
					 contest.rule.id[0] ? contest.rule.id : "Contest");
				net_sync_update_local_status(station_effective_operator(&station),
							     current_qso.band, current_qso.freq, "");
			} else {
				if (contest.rule_file[0] == '\0') {
					char rnames[16][128];
					int rcnt = contest_list_rule_files(rnames, 16);
					if (rcnt > 0) {
						copy_str(contest.rule_file, sizeof(contest.rule_file), rnames[0]);
					}
				}
				if (contest.rule_file[0] == '\0') {
					copy_str(status_msg, sizeof(status_msg),
						 "Ingen tävlingsprofil hittades – välj i F12 -> Tävling.");
					continue;
				}
				if (contest.rule.id[0] == '\0') {
					char rpath[PATH_MAX], rerr[128] = "";
					snprintf(rpath, sizeof(rpath), "%s/%s", get_contests_dir_path(), contest.rule_file);
					if (contest_rule_load_file(rpath, &contest.rule, rerr, sizeof(rerr)) != 0) {
						snprintf(status_msg, sizeof(status_msg),
							 "Kunde inte ladda %s: %s", contest.rule_file, rerr);
						continue;
					}
				}
				contest.enabled = 1;
				contest_state_save_to_db(&contest);
				if (editing_index >= 0) {
					contest_format_qso_sent(&contest.rule, &current_qso, contest_sent, sizeof(contest_sent));
					contest_format_qso_rcvd(&contest.rule, &current_qso, contest_rcvd, sizeof(contest_rcvd));
				} else {
					contest_prepare_new_entry(&contest, &station, &log_list, &current_qso,
								  contest_sent, sizeof(contest_sent),
								  contest_rcvd, sizeof(contest_rcvd),
								  &contest_sent_cursor_after_nr);
				}
				if (active_field != FLD_CALL && active_field != FLD_RSTS &&
				    active_field != FLD_RSTR && active_field != FLD_BAND &&
				    active_field != FLD_FREQ && active_field != FLD_MODE &&
				    active_field != FLD_DATE && active_field != FLD_TIME &&
				    active_field != FLD_COMM) {
					active_field = FLD_CALL;
					field_cursor_pos = 0;
					field_fresh = 1;
				}
				snprintf(status_msg, sizeof(status_msg),
					 "Växlade till Contest-läge (%s). Ctrl+W för DX-läge.",
					 contest.rule.id[0] ? contest.rule.id : contest.rule_file);
				net_sync_update_local_status(station_effective_operator(&station),
							     current_qso.band, current_qso.freq,
							     contest.rule.id);
			}
			continue;
		} else if (ch == 18 && contest.enabled) {
			/* Ctrl+R i Contest Mode: Växla RUN <-> S&P */
			contest.work_mode = (contest.work_mode == CONTEST_WORK_RUN) ? CONTEST_WORK_SP : CONTEST_WORK_RUN;
			contest_state_save_to_db(&contest);
			snprintf(status_msg, sizeof(status_msg), "Contest-läge: %s%s",
				 contest.work_mode == CONTEST_WORK_SP ? "S&P" : "RUN",
				 contest.work_mode == CONTEST_WORK_SP ? " (VFO-wipe aktiv)" : "");
			continue;
		} else if (ch == KEY_F(12)) {
			/* F12: Inställningar, import och export */
			band_selecting = 0;
			int was_editing = (editing_index >= 0);
			int was_contest = contest.enabled;
			char prev_rule[128];
			char db_before[128];
			copy_str(prev_rule, sizeof(prev_rule), contest.rule_file);
			copy_str(db_before, sizeof(db_before), station.db_name);
			run_settings_modal(&station, &current_qso, &editing_index, &log_list,
					   &selected_log_pos, &log_scroll_offset,
					   status_msg, sizeof(status_msg));
			contest_state_load_from_db(&contest, &log_list);
			/* Starta om eller stoppa Multi-op LAN-synk vid ändrade inställningar / databasbyte */
			if (station.net_sync.enabled) {
				if (net_sync_start(&station, db_get_path(),
						   contest.enabled ? contest.rule.id : "",
						   current_qso.band, current_qso.freq,
						   db_get_max_stx_number()) != 0) {
					copy_str(status_msg, sizeof(status_msg),
						 "Fel: Kunde inte starta Multi-op LAN-synk (kontrollera port/NIC i F12).");
				}
			} else {
				net_sync_stop();
			}
			if (was_editing && editing_index < 0) {
				reset_qso_form(&current_qso, &station, &time_frozen, &active_field,
					       &field_cursor_pos, &editing_index, last_lookup_call, current_qrb, current_quj);
				field_fresh = 1;
			}
			int rule_or_mode_changed = (!was_contest || strcmp(prev_rule, contest.rule_file) != 0);
			if (contest.enabled) {
				if (editing_index >= 0) {
					if (rule_or_mode_changed) {
						contest_format_qso_sent(&contest.rule, &current_qso, contest_sent, sizeof(contest_sent));
						contest_format_qso_rcvd(&contest.rule, &current_qso, contest_rcvd, sizeof(contest_rcvd));
					}
				} else if (rule_or_mode_changed || was_editing) {
					if (contest.rule.default_band[0] != '\0' && rule_or_mode_changed) {
						copy_str(current_qso.band, sizeof(current_qso.band), contest.rule.default_band);
					}
					if (contest.rule.default_mode[0] != '\0' && rule_or_mode_changed) {
						copy_str(current_qso.mode, sizeof(current_qso.mode), contest.rule.default_mode);
					}
					contest_prepare_new_entry(&contest, &station, &log_list, &current_qso,
								  contest_sent, sizeof(contest_sent),
								  contest_rcvd, sizeof(contest_rcvd),
								  &contest_sent_cursor_after_nr);
					active_field = FLD_CALL;
					field_cursor_pos = 0;
					field_fresh = 1;
				}
			}
			if (focus_mode == FOCUS_LOG && log_list.count == 0) {
				focus_mode = FOCUS_INPUT;
			}
			compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
			update_all_missing_qrbs(&station, &log_list);
			if (station.show_space_weather) {
				space_weather_refresh_async();
			}
			ring_note_db_switch(db_before, station.db_name, status_msg, sizeof(status_msg),
					    &selected_log_pos, &log_scroll_offset);
			continue;
		}

		/* FOKUS I KLUSTERRUTAN (FOCUS_CLUSTER) */
		if (focus_mode == FOCUS_CLUSTER) {
			DxSpot cspots[MAX_CLUSTER_SPOTS];
			int cspot_cnt = 0;
			dxcluster_get_spots(cspots, MAX_CLUSTER_SPOTS, station.cluster_band_filter ? current_qso.band : NULL, &cspot_cnt);

			if (ch == KEY_UP || ch == 'k' || ch == 'K') {
				if (selected_cluster_pos > 0) {
					selected_cluster_pos--;
				}
				continue;
			} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
				if (selected_cluster_pos + 1 < cspot_cnt) {
					selected_cluster_pos++;
				}
				continue;
			} else if (ch == KEY_PPAGE) {
				selected_cluster_pos -= 5;
				if (selected_cluster_pos < 0) selected_cluster_pos = 0;
				continue;
			} else if (ch == KEY_NPAGE) {
				selected_cluster_pos += 5;
				if (selected_cluster_pos >= cspot_cnt) selected_cluster_pos = (cspot_cnt > 0) ? cspot_cnt - 1 : 0;
				continue;
			} else if (ch == KEY_HOME || ch == KEY_SHOME || ch == KEY_CTRL_HOME) {
				selected_cluster_pos = 0;
				continue;
			} else if (ch == KEY_END || ch == KEY_SEND || ch == KEY_CTRL_END) {
				selected_cluster_pos = (cspot_cnt > 0) ? cspot_cnt - 1 : 0;
				continue;
			} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				if (editing_index >= 0 || time_frozen > 0) {
					copy_str(status_msg, sizeof(status_msg),
						 "Pågående QSO påbörjat – tryck Esc för att rensa innan ny klusterspot väljs.");
					continue;
				}
				if (cspot_cnt > 0 && selected_cluster_pos < cspot_cnt) {
					DxSpot *chosen = &cspots[selected_cluster_pos];

					/* Rensa ev. tidigare överförd spots fält så nästa spot visas helt rent */
					current_qso.name[0] = '\0';
					current_qso.qth[0] = '\0';
					current_qso.gridsquare[0] = '\0';
					current_qso.dxcc[0] = '\0';
					current_qso.comment[0] = '\0';
					current_qso.distance[0] = '\0';
					current_qso.rst_sent[0] = '\0';
					current_qso.rst_rcvd[0] = '\0';
					last_lookup_call[0] = '\0';
					copy_str(current_qrb, sizeof(current_qrb), "-");
					copy_str(current_quj, sizeof(current_quj), "-");

					copy_str(current_qso.call, sizeof(current_qso.call), chosen->call);
					trim_str(current_qso.call);
					to_upper_str(current_qso.call);

					/* Frekvens i MHz avrundad till exakt 3 decimaler (MMMM.KKK) */
					double mhz = chosen->freq_khz / 1000.0;
					rig_cat_format_freq_mmmm_kkk(chosen->freq_khz * 1000.0,
								     current_qso.freq, sizeof(current_qso.freq));

					/* Amatörband från spot eller gissat */
					if (chosen->band[0] != '\0') {
						copy_str(current_qso.band, sizeof(current_qso.band), chosen->band);
					} else {
						const char *gb = guess_band_from_mhz(mhz);
						if (gb) copy_str(current_qso.band, sizeof(current_qso.band), gb);
					}

					/* Slå upp DXCC och eventuellt tidigare information (pausa QRZ i Contest Mode) */
					lookup_dxcc(current_qso.call, current_qso.dxcc, sizeof(current_qso.dxcc));
					if (!contest.enabled) {
						maybe_lookup_call_details(&current_qso, &log_list, &station, last_lookup_call, sizeof(last_lookup_call), status_msg, sizeof(status_msg));
					}

					/* Beräkna QRB och QUJ om lokator finns */
					compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));

					/* Styr radion (QSY, endast frekvens – ändrar ej mode) om CAT är ansluten */
					int did_qsy = 0;
					if (station.rig.enabled && station.rig.qsy_on_spot &&
					    rig_cat_is_connected()) {
						issue_programmatic_qsy(chosen->freq_khz * 1000.0, NULL);
						did_qsy = 1;
					}

					/* Återgå till inmatningsrutan: i Contest Mode direkt till Mott (med Auto-fill), i DX-mode till RST T */
					focus_mode = FOCUS_INPUT;
					if (contest.enabled) {
						contest_rcvd[0] = '\0';
						contest_autofill(&contest.rule, &log_list, current_qso.call,
								 current_qso.mode, contest_rcvd, sizeof(contest_rcvd));
						active_field = FLD_RSTR;
						field_cursor_pos = utf8_display_width(contest_rcvd);
						field_fresh = 0;
					} else {
						active_field = FLD_RSTS;
						field_cursor_pos = 0;
						field_fresh = 1;
					}

					if (did_qsy) {
						snprintf(status_msg, sizeof(status_msg),
							 "QSY -> %s (%.1f kHz) från klustret.",
							 chosen->call, chosen->freq_khz);
					} else {
						snprintf(status_msg, sizeof(status_msg),
							 "Valde %s (%.1f kHz) från klustret.",
							 chosen->call, chosen->freq_khz);
					}
				}
				continue;
			}
			continue;
		}

		/* FOKUS I LOGGRADSKOMPONENTEN (FOCUS_LOG) */
		if (focus_mode == FOCUS_LOG) {
			const char *cur_filter = get_effective_log_filter(search_filter, &station, &current_qso, contest.enabled);
			int max_f = (int)log_list.count > 0 ? (int)log_list.count : 1;
			int *f_idx = malloc((size_t)max_f * sizeof(int));
			int f_cnt = f_idx ? build_filtered_indices(&log_list, cur_filter, f_idx, max_f) : 0;

			if (ch == KEY_UP || ch == KEY_LEFT) {
				if (selected_log_pos > 0) {
					selected_log_pos--;
				} else if (ch == KEY_UP) {
					focus_mode = FOCUS_INPUT;
					edit_from_log = 0;
					field_cursor_pos = 0;
					field_fresh = 1;
					copy_str(status_msg, sizeof(status_msg), "Åter i inmatningsfälten.");
				}
			} else if (ch == KEY_DOWN || ch == KEY_RIGHT) {
				if (selected_log_pos + 1 < f_cnt) selected_log_pos++;
			} else if (ch == KEY_HOME || ch == KEY_SHOME || ch == KEY_A1 || ch == KEY_CTRL_HOME) {
				/* Home: gå längst upp i aktuell lista */
				selected_log_pos = 0;
				log_scroll_offset = 0;
			} else if (ch == KEY_END || ch == KEY_SEND || ch == KEY_LL || ch == KEY_C1 || ch == KEY_CTRL_END) {
				/* End: gå längst ned i aktuell lista */
				if (f_cnt > 0) {
					selected_log_pos = f_cnt - 1;
					int avail = get_avail_log_rows_ex(&station, contest.enabled);
					int lines = 0;
					int start_idx = f_cnt - 1;
					for (int idx = f_cnt - 1; idx >= 0; --idx) {
						int orig = f_idx[idx];
						int qso_lines = (station.show_notes && log_list.items[orig].comment[0] != '\0') ? 2 : 1;
						if (lines + qso_lines > avail && lines > 0) {
							break;
						}
						lines += qso_lines;
						start_idx = idx;
					}
					log_scroll_offset = start_idx;
				}
			} else if (ch == KEY_PPAGE) {
				/* PgUp: bläddra en sida uppåt */
				int avail = get_avail_log_rows_ex(&station, contest.enabled);
				selected_log_pos -= avail;
				if (selected_log_pos < 0) selected_log_pos = 0;
				log_scroll_offset -= avail;
				if (log_scroll_offset < 0) log_scroll_offset = 0;
			} else if (ch == KEY_NPAGE) {
				/* PgDown: bläddra en sida nedåt */
				int avail = get_avail_log_rows_ex(&station, contest.enabled);
				selected_log_pos += avail;
				if (selected_log_pos >= f_cnt) selected_log_pos = f_cnt > 0 ? f_cnt - 1 : 0;
				if (selected_log_pos < 0) selected_log_pos = 0;
				log_scroll_offset += avail;
				if (log_scroll_offset + avail > f_cnt) {
					log_scroll_offset = f_cnt - avail;
					if (log_scroll_offset < 0) log_scroll_offset = 0;
				}
			} else if (ch == 'w' || ch == 'W') {
				/* w: Flytta aktuell loggrad uppåt i listan */
				if (f_cnt > 1 && selected_log_pos > 0) {
					int orig_curr = f_idx[selected_log_pos];
					int orig_above = f_idx[selected_log_pos - 1];
					QSO tmp = log_list.items[orig_curr];
					log_list.items[orig_curr] = log_list.items[orig_above];
					log_list.items[orig_above] = tmp;

					if (editing_index == orig_curr) editing_index = orig_above;
					else if (editing_index == orig_above) editing_index = orig_curr;

					selected_log_pos--;
					if (selected_log_pos < log_scroll_offset) {
						log_scroll_offset = selected_log_pos;
					}
					if (db_is_open()) {
						db_save_qso_order(&log_list);
					} else {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					snprintf(status_msg, sizeof(status_msg), "Flyttade QSO med %s uppåt.", log_list.items[orig_above].call);
				}
			} else if (ch == 's' || ch == 'S') {
				/* s: Flytta aktuell loggrad nedåt i listan */
				if (f_cnt > 1 && selected_log_pos + 1 < f_cnt) {
					int orig_curr = f_idx[selected_log_pos];
					int orig_below = f_idx[selected_log_pos + 1];
					QSO tmp = log_list.items[orig_curr];
					log_list.items[orig_curr] = log_list.items[orig_below];
					log_list.items[orig_below] = tmp;

					if (editing_index == orig_curr) editing_index = orig_below;
					else if (editing_index == orig_below) editing_index = orig_curr;

					selected_log_pos++;
					int avail = get_avail_log_rows_ex(&station, contest.enabled);
					if (selected_log_pos >= log_scroll_offset + avail) {
						log_scroll_offset = selected_log_pos - avail + 1;
					}
					if (db_is_open()) {
						db_save_qso_order(&log_list);
					} else {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					snprintf(status_msg, sizeof(status_msg), "Flyttade QSO med %s nedåt.", log_list.items[orig_below].call);
				}
			} else if (ch == 'c' || ch == 'C') {
				/* c: Cykla bakgrundsfärgen på aktuell loggrad: Standard -> Grön -> Gul -> Röd -> Standard */
				if (f_cnt > 0 && selected_log_pos >= 0 && selected_log_pos < f_cnt) {
					int orig_idx = f_idx[selected_log_pos];
					static const char * const color_names[] = {"Standard", "Grön", "Gul", "Röd"};
					int m_cnt = 0;
					for (size_t mi = 0; mi < log_list.count; ++mi) {
						if (log_list.items[mi].marked) m_cnt++;
					}

					if (m_cnt > 0) {
						int new_color = (log_list.items[orig_idx].color + 1) % LOG_COLOR_COUNT;
						for (size_t mi = 0; mi < log_list.count; ++mi) {
							if (log_list.items[mi].marked) {
								log_list.items[mi].color = new_color;
								if (db_is_open() && log_list.items[mi].id > 0) {
									db_set_color(log_list.items[mi].id, new_color);
									sync_broadcast_qso_from_db(&log_list.items[mi]);
								}
							}
						}
						if (editing_index >= 0 && (size_t)editing_index < log_list.count && log_list.items[editing_index].marked) {
							current_qso.color = new_color;
						}
						if (!db_is_open()) {
							save_all_qsos_adif(LOG_FILE, &log_list, &station);
						}
						snprintf(status_msg, sizeof(status_msg),
							 "Bakgrundsfärg för %d markerade QSO: %s.", m_cnt, color_names[new_color]);
					} else {
						int new_color = (log_list.items[orig_idx].color + 1) % LOG_COLOR_COUNT;
						log_list.items[orig_idx].color = new_color;
						if (editing_index == orig_idx) {
							current_qso.color = new_color;
						}
						if (db_is_open() && log_list.items[orig_idx].id > 0) {
							db_set_color(log_list.items[orig_idx].id, new_color);
							sync_broadcast_qso_from_db(&log_list.items[orig_idx]);
						} else if (!db_is_open()) {
							save_all_qsos_adif(LOG_FILE, &log_list, &station);
						}
						snprintf(status_msg, sizeof(status_msg),
							 "Bakgrundsfärg för QSO med %s: %s.",
							 log_list.items[orig_idx].call, color_names[new_color]);
					}
				}
			} else if (ch == 'r' || ch == 'R') {
				/* r: Rensa alla färgmarkeringar och vanliga markeringar (INS) från samtliga loggrader */
				int cleared_colors = 0;
				int cleared_marks = 0;
				for (size_t mi = 0; mi < log_list.count; ++mi) {
					if (log_list.items[mi].color != LOG_COLOR_NORMAL) {
						log_list.items[mi].color = LOG_COLOR_NORMAL;
						cleared_colors++;
					}
					if (log_list.items[mi].marked) {
						log_list.items[mi].marked = 0;
						cleared_marks++;
					}
				}
				if (editing_index >= 0 && (size_t)editing_index < log_list.count) {
					current_qso.color = LOG_COLOR_NORMAL;
					current_qso.marked = 0;
				}
				if (cleared_colors > 0) {
					if (db_is_open()) {
						db_clear_all_colors();
						if (net_sync_is_running()) {
							for (size_t mi = 0; mi < log_list.count; ++mi) {
								sync_broadcast_qso_from_db(&log_list.items[mi]);
							}
						}
					} else {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
				}
				if (cleared_colors > 0 || cleared_marks > 0) {
					snprintf(status_msg, sizeof(status_msg),
						 "Rensade %d färgmarkeringar och %d markeringar.",
						 cleared_colors, cleared_marks);
				} else {
					copy_str(status_msg, sizeof(status_msg),
						 "Inga färg- eller radmarkeringar att rensa.");
				}
			} else if (ch == KEY_IC) {
				/* INS: Markera aktuell rad och flytta till nästa rad */
				if (f_cnt > 0 && selected_log_pos >= 0 && selected_log_pos < f_cnt) {
					int orig_idx = f_idx[selected_log_pos];
					log_list.items[orig_idx].marked = !log_list.items[orig_idx].marked;
					if (selected_log_pos + 1 < f_cnt) {
						selected_log_pos++;
					}
					int m_cnt = 0;
					for (size_t mi = 0; mi < log_list.count; ++mi) {
						if (log_list.items[mi].marked) m_cnt++;
					}
					snprintf(status_msg, sizeof(status_msg),
						 log_list.items[orig_idx].marked ?
						 "Markerade rad (QSO med %s) [%d markerade]" :
						 "Avmarkerade rad (QSO med %s) [%d markerade]",
						 log_list.items[orig_idx].call, m_cnt);
				}
			} else if (ch == KEY_F(5)) {
				/* F5: Växla status mellan hanterad (✓) och ny (✗) för markerade rader eller aktuell rad */
				int m_cnt = 0;
				for (size_t mi = 0; mi < log_list.count; ++mi) {
					if (log_list.items[mi].marked) m_cnt++;
				}
				if (m_cnt > 0) {
					int all_handled = 1;
					for (size_t mi = 0; mi < log_list.count; ++mi) {
						if (log_list.items[mi].marked && !log_list.items[mi].handled) {
							all_handled = 0;
							break;
						}
					}
					int new_status = all_handled ? 0 : 1;
					int in_tx = db_is_open() && (db_begin_transaction() == 0);
					for (size_t mi = 0; mi < log_list.count; ++mi) {
						if (log_list.items[mi].marked) {
							log_list.items[mi].handled = new_status;
							if (db_is_open() && log_list.items[mi].id > 0) {
								db_set_handled(log_list.items[mi].id, new_status);
							}
						}
					}
					if (in_tx) db_commit_transaction();
					if (net_sync_is_running() && db_is_open()) {
						for (size_t mi = 0; mi < log_list.count; ++mi) {
							if (log_list.items[mi].marked) {
								sync_broadcast_qso_from_db(&log_list.items[mi]);
							}
						}
					}
					if (editing_index >= 0 && (size_t)editing_index < log_list.count && log_list.items[editing_index].marked) {
						current_qso.handled = new_status;
					}
					if (!db_is_open()) {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					snprintf(status_msg, sizeof(status_msg),
						 new_status ? "Markerade %d rader som hanterade (✓)." : "Markerade %d rader som nya (✗).", m_cnt);
				} else if (f_cnt > 0 && selected_log_pos >= 0 && selected_log_pos < f_cnt) {
					int orig_idx = f_idx[selected_log_pos];
					int new_status = !log_list.items[orig_idx].handled;
					log_list.items[orig_idx].handled = new_status;
					if (editing_index == orig_idx) {
						current_qso.handled = new_status;
					}
					if (db_is_open() && log_list.items[orig_idx].id > 0) {
						db_set_handled(log_list.items[orig_idx].id, new_status);
						sync_broadcast_qso_from_db(&log_list.items[orig_idx]);
					} else if (!db_is_open()) {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					snprintf(status_msg, sizeof(status_msg),
						 new_status ? "Markerade QSO med %s som hanterat (✓)." : "Markerade QSO med %s som nytt (✗).",
						 log_list.items[orig_idx].call);
				}
			} else if (ch == KEY_F(7)) {
				/* F7: Markera ALLA loggrader som hanterade (✓) */
				if (log_list.count > 0) {
					for (size_t mi = 0; mi < log_list.count; ++mi) {
						log_list.items[mi].handled = 1;
					}
					if (editing_index >= 0 && (size_t)editing_index < log_list.count) {
						current_qso.handled = 1;
					}
					invalidate_log_stats_cache();
					if (db_is_open()) {
						db_set_all_handled(1);
						if (net_sync_is_running()) {
							for (size_t mi = 0; mi < log_list.count; ++mi) {
								sync_broadcast_qso_from_db(&log_list.items[mi]);
							}
						}
					} else {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					snprintf(status_msg, sizeof(status_msg), "Markerade alla %zu rader som hanterade (✓).", log_list.count);
				} else {
					copy_str(status_msg, sizeof(status_msg), "Loggen är tom.");
				}
			} else if (ch == KEY_F(8)) {
				/* F8: Radera markerade rader eller aktuell rad (alltid med bekräftelse,
				 * och även på QRZ.COM om Direktlogg QRZ.COM är Automatisk eller Manuell och LOGID finns) */
				int m_cnt = 0;
				for (size_t mi = 0; mi < log_list.count; ++mi) {
					if (log_list.items[mi].marked) m_cnt++;
				}
				int qrz_auto = qrz_delete_enabled_for_station(&station);

				if (m_cnt > 0) {
					const char **qrz_ids = malloc((size_t)m_cnt * sizeof(const char *));
					size_t qrz_id_cnt = 0;
					if (qrz_ids) {
						for (size_t mi = 0; mi < log_list.count; ++mi) {
							if (log_list.items[mi].marked &&
							    qrz_is_valid_logid(log_list.items[mi].qrz_logid)) {
								qrz_ids[qrz_id_cnt++] = log_list.items[mi].qrz_logid;
							}
						}
					}

					int will_del_qrz = (qrz_auto && qrz_id_cnt > 0);
					char line1[128], line2[128] = "";
					snprintf(line1, sizeof(line1), "Radera %d markerade QSO:n?", m_cnt);
					if (will_del_qrz) {
						snprintf(line2, sizeof(line2),
							 "OBS! %zu av %d raderas ÄVEN permanent på QRZ.COM!",
							 qrz_id_cnt, m_cnt);
					} else if (qrz_auto) {
						copy_str(line2, sizeof(line2),
							 "Saknar QRZ LOGID (äldre QSO) – raderas endast lokalt.");
					}

					ConfirmChoice choice = run_delete_confirm_modal(
						will_del_qrz ? "Bekräfta radering (+ QRZ.COM)" : "Bekräfta radering",
						line1, line2, will_del_qrz);
					if (choice == CONFIRM_CANCEL) {
						free(qrz_ids);
						copy_str(status_msg, sizeof(status_msg), "Radering avbruten.");
						free(f_idx);
						continue;
					}

					int did_qrz_del = 0;
					int qrz_del_cnt = 0;
					if (choice == CONFIRM_YES && will_del_qrz) {
						draw_progress_modal("QRZ.COM", "Raderar markerade QSO på QRZ.COM...");
						char qrz_err[192] = "";
						if (!qrz_logbook_delete(station.qrz_api_key, qrz_ids, qrz_id_cnt,
									&qrz_del_cnt, qrz_err, sizeof(qrz_err))) {
							free(qrz_ids);
							snprintf(status_msg, sizeof(status_msg),
								 "QRZ.COM radering misslyckades (%s) – inget raderades (F8 -> [L] för endast lokalt).",
								 qrz_err[0] ? qrz_err : "fel");
							free(f_idx);
							continue;
						}
						did_qrz_del = 1;
					}
					free(qrz_ids);

					int edit_was_marked = 0;
					int marked_before_edit = 0;
					if (editing_index >= 0 && (size_t)editing_index < log_list.count) {
						edit_was_marked = log_list.items[editing_index].marked;
						for (size_t mi = 0; mi < (size_t)editing_index; ++mi) {
							if (log_list.items[mi].marked) marked_before_edit++;
						}
					}
					if (db_is_open()) {
						int64_t del_ms = db_now_epoch_ms();
						char del_orig[24] = "";
						(void)db_get_or_create_node_id(del_orig, sizeof(del_orig));
						for (size_t mi = 0; mi < log_list.count; ++mi) {
							if (log_list.items[mi].marked && log_list.items[mi].sync_uuid[0] != '\0') {
								net_sync_broadcast_delete(log_list.items[mi].sync_uuid,
											  log_list.items[mi].sync_rev + 1,
											  del_ms, del_orig);
							}
						}
						db_delete_marked(&log_list);
					}
					int del_cnt = qso_list_delete_marked(&log_list);
					if (db_is_open()) {
						db_save_qso_order(&log_list);
					} else {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					if (editing_index >= 0) {
						if (edit_was_marked) {
							reset_qso_form(&current_qso, &station, &time_frozen, &active_field, &field_cursor_pos, &editing_index, last_lookup_call, current_qrb, current_quj);
						} else {
							editing_index -= marked_before_edit;
						}
					}
					if (did_qrz_del) {
						snprintf(status_msg, sizeof(status_msg),
							 "Raderade %d markerade QSO:n (även %d på QRZ.COM).",
							 del_cnt, qrz_del_cnt);
					} else {
						snprintf(status_msg, sizeof(status_msg),
							 "Raderade %d markerade QSO:n lokalt.", del_cnt);
					}
				} else if (f_cnt > 0 && selected_log_pos >= 0 && selected_log_pos < f_cnt) {
					int orig_idx = f_idx[selected_log_pos];
					QSO *target = &log_list.items[orig_idx];
					char del_call[32];
					copy_str(del_call, sizeof(del_call), target->call);
					int has_logid = qrz_is_valid_logid(target->qrz_logid);
					int will_del_qrz = (qrz_auto && has_logid);

					char line1[128], line2[128] = "";
					snprintf(line1, sizeof(line1), "Radera QSO med %s (%s %s, %s %s)?",
						 target->call, target->date, target->time_utc,
						 target->band, target->mode);
					if (will_del_qrz) {
						snprintf(line2, sizeof(line2),
							 "OBS! Raderas ÄVEN permanent på QRZ.COM (LOGID: %s)!",
							 target->qrz_logid);
					} else if (qrz_auto) {
						copy_str(line2, sizeof(line2),
							 "Saknar QRZ LOGID (äldre QSO) – raderas endast lokalt.");
					}

					ConfirmChoice choice = run_delete_confirm_modal(
						will_del_qrz ? "Bekräfta radering (+ QRZ.COM)" : "Bekräfta radering",
						line1, line2, will_del_qrz);
					if (choice == CONFIRM_CANCEL) {
						copy_str(status_msg, sizeof(status_msg), "Radering avbruten.");
						free(f_idx);
						continue;
					}

					int did_qrz_del = 0;
					if (choice == CONFIRM_YES && will_del_qrz) {
						draw_progress_modal("QRZ.COM", "Raderar QSO på QRZ.COM...");
						const char *one_id[1] = { target->qrz_logid };
						char qrz_err[192] = "";
						if (!qrz_logbook_delete(station.qrz_api_key, one_id, 1,
									NULL, qrz_err, sizeof(qrz_err))) {
							snprintf(status_msg, sizeof(status_msg),
								 "QRZ.COM radering misslyckades (%s) – inget raderades (F8 -> [L] för endast lokalt).",
								 qrz_err[0] ? qrz_err : "fel");
							free(f_idx);
							continue;
						}
						did_qrz_del = 1;
					}

					if (db_is_open() && target->id > 0) {
						char del_uuid[36] = "";
						int del_rev = target->sync_rev + 1;
						copy_str(del_uuid, sizeof(del_uuid), target->sync_uuid);
						db_delete_qso(target->id);
						if (del_uuid[0] != '\0') {
							char del_orig[24] = "";
							(void)db_get_or_create_node_id(del_orig, sizeof(del_orig));
							net_sync_broadcast_delete(del_uuid, del_rev, db_now_epoch_ms(), del_orig);
						}
					}
					qso_list_delete_at(&log_list, (size_t)orig_idx);
					if (db_is_open()) {
						db_save_qso_order(&log_list);
					} else {
						save_all_qsos_adif(LOG_FILE, &log_list, &station);
					}
					if (editing_index == orig_idx) {
						reset_qso_form(&current_qso, &station, &time_frozen, &active_field, &field_cursor_pos, &editing_index, last_lookup_call, current_qrb, current_quj);
					} else if (editing_index > orig_idx) {
						editing_index--;
					}
					if (did_qrz_del) {
						snprintf(status_msg, sizeof(status_msg),
							 "Raderade QSO med %s (även på QRZ.COM).", del_call);
					} else {
						snprintf(status_msg, sizeof(status_msg),
							 "Raderade QSO med %s lokalt.", del_call);
					}
				}
				if (log_list.count == 0) {
					selected_log_pos = 0;
					log_scroll_offset = 0;
					focus_mode = FOCUS_INPUT;
					copy_str(status_msg, sizeof(status_msg), "Loggen är nu tom.");
				} else {
					int max_f_new = (int)log_list.count;
					int *tmp_f = malloc((size_t)max_f_new * sizeof(int));
					int new_fcnt = tmp_f ? build_filtered_indices(&log_list, cur_filter, tmp_f, max_f_new) : 0;
					if (tmp_f) free(tmp_f);
					if (new_fcnt == 0) {
						selected_log_pos = 0;
						log_scroll_offset = 0;
						focus_mode = FOCUS_INPUT;
					} else if (selected_log_pos >= new_fcnt) {
						selected_log_pos = new_fcnt - 1;
					}
				}
				if (contest.enabled && editing_index < 0) {
					contest_prepare_new_entry(&contest, &station, &log_list, &current_qso,
								  contest_sent, sizeof(contest_sent),
								  contest_rcvd, sizeof(contest_rcvd),
								  &contest_sent_cursor_after_nr);
				}
			} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				/* Enter: Ladda valt QSO till formuläret för redigering */
				if (f_cnt > 0 && selected_log_pos >= 0 && selected_log_pos < f_cnt) {
					int orig_idx = f_idx[selected_log_pos];
					current_qso = log_list.items[orig_idx];
					current_qso.handled = 0;
					editing_index = orig_idx;
					edit_from_log = 1;
					time_frozen = 1;
					active_field = FLD_CALL;
					band_selecting = 0;
					preferred_col = 0;
					field_cursor_pos = 0;
					field_fresh = 1;
					focus_mode = FOCUS_INPUT;
					if (current_qso.dxcc[0] == '\0' && current_qso.call[0] != '\0') {
						lookup_dxcc(current_qso.call, current_qso.dxcc, sizeof(current_qso.dxcc));
					}
					if (contest.enabled) {
						contest_format_qso_sent(&contest.rule, &current_qso, contest_sent, sizeof(contest_sent));
						contest_format_qso_rcvd(&contest.rule, &current_qso, contest_rcvd, sizeof(contest_rcvd));
					}
					compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
					if (strcmp(current_qrb, "-") == 0 && current_qso.distance[0] != '\0') {
						snprintf(current_qrb, sizeof(current_qrb), "%s km", current_qso.distance);
					}
					snprintf(status_msg, sizeof(status_msg),
						 "Redigerar QSO #%d (%s) – Enter sparar ändring.",
						 orig_idx + 1, current_qso.call);
				}
			} else if (ch == 12) {
				/* Ctrl+L: Logga markerade rader eller vald loggrad direkt mot QRZ.COM */
				if (station.qrz_log_enabled == QRZ_LOG_OFF) {
					copy_str(status_msg, sizeof(status_msg), "Direktlogg mot QRZ.COM är avslagen i inställningarna (F12).");
				} else {
					int m_cnt = 0;
					for (size_t mi = 0; mi < log_list.count; ++mi) {
						if (log_list.items[mi].marked) m_cnt++;
					}
					if (m_cnt > 0) {
						int ok_cnt = 0;
						int step = 0;
						char last_err[192] = "";
						for (size_t mi = 0; mi < log_list.count; ++mi) {
							if (!log_list.items[mi].marked) continue;
							step++;
							snprintf(status_msg, sizeof(status_msg), "Loggar %d/%d (%s) till QRZ.COM...",
								 step, m_cnt, log_list.items[mi].call);
							view.search_filter = cur_filter;
							draw_main_screen(&view, &cur_y, &cur_x);
							refresh();

							char err_buf[192] = "";
							char logid_buf[32] = "";
							int ok = qrz_logbook_insert_ex(station.qrz_api_key, &log_list.items[mi], &station,
										       logid_buf, sizeof(logid_buf),
										       err_buf, sizeof(err_buf));
							if (ok) {
								log_list.items[mi].handled = 1;
								if (logid_buf[0] != '\0') {
									copy_str(log_list.items[mi].qrz_logid, sizeof(log_list.items[mi].qrz_logid), logid_buf);
								}
								if (db_is_open() && log_list.items[mi].id > 0) {
									db_set_handled(log_list.items[mi].id, 1);
									if (logid_buf[0] != '\0') {
										db_set_qrz_logid(log_list.items[mi].id, logid_buf);
									}
								}
								ok_cnt++;
							} else {
								log_list.items[mi].handled = 0;
								if (db_is_open() && log_list.items[mi].id > 0) {
									db_set_handled(log_list.items[mi].id, 0);
								}
								if (last_err[0] == '\0' && err_buf[0] != '\0') {
									copy_str(last_err, sizeof(last_err), err_buf);
								}
							}
							if (editing_index == (int)mi) {
								current_qso.handled = log_list.items[mi].handled;
							}
						}
						if (!db_is_open()) {
							save_all_qsos_adif(LOG_FILE, &log_list, &station);
						}
						if (ok_cnt == m_cnt) {
							snprintf(status_msg, sizeof(status_msg),
								 "QRZ.COM: Loggade %d markerade QSO OK (✓).", ok_cnt);
						} else {
							snprintf(status_msg, sizeof(status_msg),
								 "Fel: QRZ.COM (%d/%d OK): %s",
								 ok_cnt, m_cnt, last_err[0] ? last_err : "Misslyckades");
						}
					} else if (f_cnt > 0 && selected_log_pos >= 0 && selected_log_pos < f_cnt) {
						int orig_idx = f_idx[selected_log_pos];
						view.search_filter = cur_filter;
						log_qso_to_qrz(orig_idx, &view, status_msg, sizeof(status_msg));
						if (editing_index == orig_idx) {
							current_qso.handled = log_list.items[orig_idx].handled;
						}
					}
				}
			}
			free(f_idx);
			continue;
		}

		/* FOKUS I INMATNINGSFÄLTEN (FOCUS_INPUT) */
		if (ch == KEY_CTRL_RIGHT || ch == KEY_CTRL_LEFT ||
		    ch == KEY_CTRL_UP || ch == KEY_CTRL_DOWN) {
			/* Ctrl+Höger/Vänster (+/-1 kHz) och Ctrl+Upp/Ned (+/-5 kHz) */
			int step_khz = (ch == KEY_CTRL_RIGHT) ? 1 :
				       (ch == KEY_CTRL_LEFT)  ? -1 :
				       (ch == KEY_CTRL_UP)    ? 5 : -5;
			band_selecting = 0;
			double cur_mhz = parse_and_normalize_freq(current_qso.freq, NULL, 0);
			if (cur_mhz <= 0.0) {
				int bidx = find_band_index(current_qso.band);
				if (bidx >= 0) {
					cur_mhz = parse_and_normalize_freq(BAND_DEFAULT_FREQ[bidx], NULL, 0);
				}
			}
			if (cur_mhz > 0.0) {
				long long new_khz = llround(cur_mhz * 1000.0) + (long long)step_khz;
				if (new_khz < 1) new_khz = 1;
				snprintf(current_qso.freq, sizeof(current_qso.freq),
					 "%lld.%03lld", new_khz / 1000LL, new_khz % 1000LL);
				const char *gb = guess_band_from_mhz((double)new_khz / 1000.0);
				if (gb && gb[0] != '\0') {
					copy_str(current_qso.band, sizeof(current_qso.band), gb);
				}
				if (active_field == FLD_FREQ) {
					field_cursor_pos = utf8_display_width(current_qso.freq);
					field_fresh = 1;
				}
				int sent_cat = 0;
				if (editing_index < 0 && station.rig.enabled && rig_cat_is_connected()) {
					if (issue_programmatic_qsy((double)new_khz * 1000.0, NULL) == 0) {
						sent_cat = 1;
					}
				}
				snprintf(status_msg, sizeof(status_msg),
					 "Frekvens %+d kHz -> %s MHz%s",
					 step_khz, current_qso.freq, sent_cat ? " (CAT)" : "");
			}
			continue;
		} else if (ch == 20) {
			/* Ctrl+T: Skicka ATU Tune-kommando (RIG_OP_TUNE) till radion om CAT är ansluten */
			band_selecting = 0;
			if (!station.rig.enabled || !rig_cat_has_hamlib()) {
				copy_str(status_msg, sizeof(status_msg), "CAT-radiostyrning är inte aktiverad (F12 -> F4).");
			} else if (!rig_cat_is_connected()) {
				RigSnapshot tsnap;
				rig_cat_get_snapshot(&tsnap);
				if (tsnap.state == RIG_CONN_LOCKED) {
					copy_str(status_msg, sizeof(status_msg),
						 "CAT är låst av annan UEI-Logg-instans – väntar på att den släpps.");
				} else {
					copy_str(status_msg, sizeof(status_msg), "Radion är inte ansluten (CAT).");
				}
			} else if (rig_cat_tune_async() == 0) {
				copy_str(status_msg, sizeof(status_msg), "Skickade ATU Tune-kommando till radion (Ctrl+T).");
			} else {
				copy_str(status_msg, sizeof(status_msg), "Fel: Kunde inte skicka ATU Tune-kommando.");
			}
			continue;
		} else if (ch == KEY_F(2)) {
			/* F2: Starta UTC-klockan igen så att den kör live även om inmatning börjat */
			band_selecting = 0;
			time_frozen = -1;
			get_utc_strings(current_qso.date, sizeof(current_qso.date),
					current_qso.time_utc, sizeof(current_qso.time_utc),
					NULL, 0);
			if (active_field == FLD_DATE || active_field == FLD_TIME) {
				field_cursor_pos = 0;
				field_fresh = 1;
			}
			copy_str(status_msg, sizeof(status_msg), "UTC-klockan startad – tickar live.");
			continue;
		} else if (ch == KEY_F(5)) {
			/* F5: Manuellt uppslag – kollar QRZ.COM först (om aktiv), annars tidigare loggrader */
			band_selecting = 0;
			manual_lookup_call_details(&current_qso, &log_list, &station,
						   active_field, &field_cursor_pos,
						   status_msg, sizeof(status_msg),
						   current_qrb, sizeof(current_qrb),
						   current_quj, sizeof(current_quj));
			need_redraw = 1;
			continue;
		} else if (ch == KEY_F(7)) {
			/* F7 i inmatningsfältet: Ny beräkning av QRB & QUJ för angiven lokator (föredras) och om den saknas i stället QTH */
			band_selecting = 0;
			trim_str(current_qso.gridsquare);
			to_upper_str(current_qso.gridsquare);
			trim_str(current_qso.qth);

			if (is_valid_locator(current_qso.gridsquare)) {
				compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
				if (current_qrb[0] != '\0' && strcmp(current_qrb, "-") != 0) {
					snprintf(current_qso.distance, sizeof(current_qso.distance), "%ld", atol(current_qrb));
					snprintf(status_msg, sizeof(status_msg), "QRB/QUJ beräknat från lokator (%s): %s, %s",
						 current_qso.gridsquare, current_qrb, current_quj);
				} else {
					current_qso.distance[0] = '\0';
					copy_str(status_msg, sizeof(status_msg), "Fel: Kan ej beräkna QRB/QUJ (kontrollera egen lokator/QTH i F12).");
				}
			} else if (current_qso.qth[0] != '\0') {
				invalidate_qth_cache(current_qso.qth);
				copy_str(status_msg, sizeof(status_msg), "Beräknar QRB/QUJ från QTH...");
				view.band_selecting = band_selecting;
				draw_main_screen(&view, &cur_y, &cur_x);
				refresh();

				compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
				if (current_qrb[0] != '\0' && strcmp(current_qrb, "-") != 0) {
					snprintf(current_qso.distance, sizeof(current_qso.distance), "%ld", atol(current_qrb));
					snprintf(status_msg, sizeof(status_msg), "QRB/QUJ beräknat från QTH (%s): %s, %s",
						 current_qso.qth, current_qrb, current_quj);
				} else {
					current_qso.distance[0] = '\0';
					snprintf(status_msg, sizeof(status_msg), "Fel: Kunde inte beräkna QRB/QUJ för QTH '%s'.",
						 current_qso.qth);
				}
			} else if (current_qso.gridsquare[0] != '\0') {
				copy_str(current_qrb, sizeof(current_qrb), "-");
				copy_str(current_quj, sizeof(current_quj), "-");
				current_qso.distance[0] = '\0';
				snprintf(status_msg, sizeof(status_msg), "Fel: Ogiltig lokator '%s' (och QTH saknas).",
					 current_qso.gridsquare);
			} else {
				copy_str(current_qrb, sizeof(current_qrb), "-");
				copy_str(current_quj, sizeof(current_quj), "-");
				current_qso.distance[0] = '\0';
				copy_str(status_msg, sizeof(status_msg), "Ange lokator eller QTH först för att beräkna QRB och bäring.");
			}
			continue;
		} else if (active_field == FLD_BAND && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ' || (ch >= '0' && ch <= '9'))) {
			if (ch >= '0' && ch <= '9') {
				for (int b = 0; b < BAND_OPTION_COUNT; ++b) {
					if (BAND_OPTIONS[b][0] == (char)ch) {
						copy_str(current_qso.band, sizeof(current_qso.band), BAND_OPTIONS[b]);
						break;
					}
				}
			}
			int stat_h = contest.enabled ? ((LINES >= 24) ? 4 : 0)
						     : ((station.show_stats && LINES >= 30) ? 4 : 0);
			int cluster_w = (station.show_cluster && COLS >= 74) ? 14 : 0;
			int main_w = COLS - cluster_w;
			int band_row = contest.enabled ? (1 + stat_h + 2) : (1 + stat_h + 3);
			int band_col = contest.enabled ? (cluster_w + 8)
						       : (cluster_w + ((main_w >= 95) ? 33 : (main_w >= 85 ? 31 : 29)));
			int ret = run_band_dropdown(&station, &current_qso, focus_mode, active_field,
						    field_cursor_pos, &time_frozen, editing_index,
						    &log_list, selected_log_pos, &log_scroll_offset,
						    active_filter, status_msg, sizeof(status_msg),
						    current_qrb, current_quj, band_row, band_col,
						    &contest, contest_sent, contest_rcvd);
			if (ret > 0) {
				maybe_qsy_from_form(&current_qso, &station, FLD_BAND,
						    editing_index, 1,
						    status_msg, sizeof(status_msg));
			}
			if (ret == 2) {
				active_field = contest.enabled ? contest_step_field(active_field, +1)
							       : ((active_field + 1) % QSO_FIELD_COUNT);
				preferred_col = field_default_col(active_field);
				if (contest.enabled && active_field == FLD_RSTS) {
					field_cursor_pos = contest_sent_cursor_after_nr;
					field_fresh = 0;
				} else if (contest.enabled && active_field == FLD_RSTR) {
					field_cursor_pos = utf8_display_width(contest_rcvd);
					field_fresh = 0;
				} else if (contest.enabled && active_field == FLD_CALL) {
					field_cursor_pos = utf8_display_width(current_qso.call);
					field_fresh = 0;
				} else {
					field_cursor_pos = 0;
					field_fresh = 1;
				}
			} else if (ret == 3) {
				active_field = contest.enabled ? contest_step_field(active_field, -1)
							       : ((active_field + QSO_FIELD_COUNT - 1) % QSO_FIELD_COUNT);
				preferred_col = field_default_col(active_field);
				if (contest.enabled && active_field == FLD_RSTS) {
					field_cursor_pos = contest_sent_cursor_after_nr;
					field_fresh = 0;
				} else if (contest.enabled && active_field == FLD_RSTR) {
					field_cursor_pos = utf8_display_width(contest_rcvd);
					field_fresh = 0;
				} else if (contest.enabled && active_field == FLD_CALL) {
					field_cursor_pos = utf8_display_width(current_qso.call);
					field_fresh = 0;
				} else {
					field_cursor_pos = 0;
					field_fresh = 1;
				}
			}
			continue;
		} else if (contest.enabled) {
			/* === CONTEST MODE: Snabbt 3-facksflöde (OVR default, Space/Tab/Backspace, Upp-pil) === */
			if (ch == KEY_IC) {
				contest.overwrite_mode = !contest.overwrite_mode;
				snprintf(status_msg, sizeof(status_msg), "Inmatningsläge: %s",
					 contest.overwrite_mode ? "Överskrivning (OVR)" : "Infoga (INS)");
				continue;
			}
			if (ch == KEY_LEFT) {
				if (active_field == FLD_BAND) {
					int bi = 0;
					for (int i = 0; i < BAND_OPTION_COUNT; ++i) {
						if (strcasecmp(BAND_OPTIONS[i], current_qso.band) == 0) {
							bi = i;
							break;
						}
					}
					bi = (bi - 1 + BAND_OPTION_COUNT) % BAND_OPTION_COUNT;
					copy_str(current_qso.band, sizeof(current_qso.band), BAND_OPTIONS[bi]);
					persist_qso_radio_settings(&current_qso, &station);
					maybe_qsy_from_form(&current_qso, &station, FLD_BAND,
							    editing_index, 1,
							    status_msg, sizeof(status_msg));
				} else if (field_cursor_pos > 0) {
					field_cursor_pos--;
					field_fresh = 0;
				}
				continue;
			}
			if (ch == KEY_RIGHT) {
				if (active_field == FLD_BAND) {
					int bi = 0;
					for (int i = 0; i < BAND_OPTION_COUNT; ++i) {
						if (strcasecmp(BAND_OPTIONS[i], current_qso.band) == 0) {
							bi = i;
							break;
						}
					}
					bi = (bi + 1) % BAND_OPTION_COUNT;
					copy_str(current_qso.band, sizeof(current_qso.band), BAND_OPTIONS[bi]);
					persist_qso_radio_settings(&current_qso, &station);
					maybe_qsy_from_form(&current_qso, &station, FLD_BAND,
							    editing_index, 1,
							    status_msg, sizeof(status_msg));
				} else {
					const char *fp = (active_field == FLD_RSTS) ? contest_sent :
							 (active_field == FLD_RSTR) ? contest_rcvd :
							 get_qso_field_ptr(&current_qso, active_field, NULL);
					int max_w = fp ? utf8_display_width(fp) : 0;
					if (field_cursor_pos < max_w) {
						field_cursor_pos++;
						field_fresh = 0;
					}
				}
				continue;
			}
			if (ch == KEY_HOME || ch == KEY_SHOME || ch == KEY_A1) {
				if (active_field != FLD_BAND) {
					field_cursor_pos = 0;
					field_fresh = 0;
				}
				continue;
			}
			if (ch == KEY_END || ch == KEY_SEND || ch == KEY_LL || ch == KEY_C1) {
				if (active_field != FLD_BAND) {
					const char *fp = (active_field == FLD_RSTS) ? contest_sent :
							 (active_field == FLD_RSTR) ? contest_rcvd :
							 get_qso_field_ptr(&current_qso, active_field, NULL);
					field_cursor_pos = fp ? utf8_display_width(fp) : 0;
					field_fresh = 0;
				}
				continue;
			}
			if (ch == KEY_UP) {
				if (active_field == FLD_CALL && current_qso.call[0] == '\0' &&
				    editing_index < 0 && log_list.count > 0) {
					/* Snabbkorrigering av senast loggade QSO */
					int last_i = (int)log_list.count - 1;
					current_qso = log_list.items[last_i];
					editing_index = last_i;
					edit_from_log = 0;
					time_frozen = 1;
					contest_format_qso_sent(&contest.rule, &current_qso, contest_sent, sizeof(contest_sent));
					contest_format_qso_rcvd(&contest.rule, &current_qso, contest_rcvd, sizeof(contest_rcvd));
					active_field = FLD_CALL;
					field_cursor_pos = utf8_display_width(current_qso.call);
					field_fresh = 0;
					snprintf(status_msg, sizeof(status_msg), "Snabbredigerar senaste QSO #%d (%s) – Enter sparar.",
						 last_i + 1, current_qso.call);
				} else {
					contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
								      editing_index, &contest, &station, &log_list,
								      contest_sent, sizeof(contest_sent),
								      contest_rcvd, sizeof(contest_rcvd),
								      status_msg, sizeof(status_msg));
					active_field = contest_step_field(active_field, -1);
					field_cursor_pos = (active_field == FLD_RSTS) ? contest_sent_cursor_after_nr : 0;
					field_fresh = (active_field == FLD_RSTS || active_field == FLD_RSTR) ? 0 : 1;
				}
				continue;
			}
			if (ch == KEY_DOWN) {
				if (active_field == FLD_COMM) {
					contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
								      editing_index, &contest, &station, &log_list,
								      contest_sent, sizeof(contest_sent),
								      contest_rcvd, sizeof(contest_rcvd),
								      status_msg, sizeof(status_msg));
					if (enter_log_focus_from_input(&log_list, &station, &current_qso,
								       search_filter, contest.enabled,
								       &focus_mode, &selected_log_pos,
								       &log_scroll_offset,
								       status_msg, sizeof(status_msg))) {
						continue;
					}
				} else if (active_field == FLD_BAND || active_field == FLD_FREQ ||
					   active_field == FLD_MODE || active_field == FLD_DATE ||
					   active_field == FLD_TIME) {
					contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
								      editing_index, &contest, &station, &log_list,
								      contest_sent, sizeof(contest_sent),
								      contest_rcvd, sizeof(contest_rcvd),
								      status_msg, sizeof(status_msg));
					active_field = FLD_COMM;
					field_cursor_pos = utf8_display_width(current_qso.comment);
					field_fresh = 0;
					continue;
				} else {
					contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
								      editing_index, &contest, &station, &log_list,
								      contest_sent, sizeof(contest_sent),
								      contest_rcvd, sizeof(contest_rcvd),
								      status_msg, sizeof(status_msg));
				}
				active_field = contest_step_field(active_field, +1);
				field_cursor_pos = (active_field == FLD_RSTS) ? contest_sent_cursor_after_nr : 0;
				field_fresh = (active_field == FLD_RSTS || active_field == FLD_RSTR) ? 0 : 1;
				continue;
			}
			if (ch == '\t' || ch == KEY_BTAB) {
				int dir = (ch == '\t') ? +1 : -1;
				contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
							      editing_index, &contest, &station, &log_list,
							      contest_sent, sizeof(contest_sent),
							      contest_rcvd, sizeof(contest_rcvd),
							      status_msg, sizeof(status_msg));
				active_field = contest_step_field(active_field, dir);
				if (active_field == FLD_RSTS) {
					field_cursor_pos = contest_sent_cursor_after_nr;
					field_fresh = 0;
				} else if (active_field == FLD_RSTR) {
					field_cursor_pos = utf8_display_width(contest_rcvd);
					field_fresh = 0;
				} else if (active_field == FLD_CALL) {
					field_cursor_pos = utf8_display_width(current_qso.call);
					field_fresh = 0;
				} else {
					field_cursor_pos = 0;
					field_fresh = 1;
				}
				continue;
			}
			if (ch == ' ' && active_field == FLD_CALL) {
				/* Space i Signal hoppar direkt till Mott (förbi auto-fyllda Sänt) */
				if (current_qso.call[0] != '\0') {
					lookup_dxcc(current_qso.call, current_qso.dxcc, sizeof(current_qso.dxcc));
					if (contest_rcvd[0] == '\0') {
						contest_autofill(&contest.rule, &log_list, current_qso.call,
								 current_qso.mode, contest_rcvd, sizeof(contest_rcvd));
					}
				}
				active_field = FLD_RSTR;
				field_cursor_pos = utf8_display_width(contest_rcvd);
				field_fresh = 0;
				continue;
			}
			if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				if (active_field == FLD_RSTR && contest_rcvd[0] == '\0') {
					/* Backspace i tomt Mott hoppar direkt tillbaka till slutet av Signal */
					active_field = FLD_CALL;
					field_cursor_pos = utf8_display_width(current_qso.call);
					field_fresh = 0;
				} else if (active_field == FLD_RSTS) {
					utf8_backspace_at(contest_sent, &field_cursor_pos);
					field_fresh = 0;
				} else if (active_field == FLD_RSTR) {
					utf8_backspace_at(contest_rcvd, &field_cursor_pos);
					field_fresh = 0;
				} else if (active_field != FLD_BAND) {
					if (active_field == FLD_DATE || active_field == FLD_TIME) {
						time_frozen = 1;
					}
					char *fp = get_qso_field_ptr(&current_qso, active_field, NULL);
					if (fp) {
						utf8_backspace_at(fp, &field_cursor_pos);
						field_fresh = 0;
						if (active_field == FLD_CALL) {
							lookup_dxcc(current_qso.call, current_qso.dxcc, sizeof(current_qso.dxcc));
						}
					}
				}
				continue;
			}
			if (ch == KEY_DC) {
				if (active_field == FLD_RSTS) {
					contest_sent[0] = '\0';
					field_cursor_pos = 0;
					field_fresh = 0;
				} else if (active_field == FLD_RSTR) {
					contest_rcvd[0] = '\0';
					field_cursor_pos = 0;
					field_fresh = 0;
				} else if (active_field != FLD_BAND) {
					if (active_field == FLD_DATE || active_field == FLD_TIME) {
						time_frozen = 1;
					}
					char *fp = get_qso_field_ptr(&current_qso, active_field, NULL);
					if (fp) {
						fp[0] = '\0';
						field_cursor_pos = 0;
						field_fresh = 0;
					}
				}
				continue;
			}
			if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				/* Snabbyte av operatör via "OP <signal>" eller återställning via "OP" i Contest-läget */
				if (editing_index < 0 &&
				    (strcasecmp(current_qso.call, "OP") == 0 ||
				     strncasecmp(current_qso.call, "OP ", 3) == 0)) {
					char new_op[32] = "";
					if (strncasecmp(current_qso.call, "OP ", 3) == 0) {
						copy_upper_str(new_op, sizeof(new_op), current_qso.call + 3);
					} else if (contest_rcvd[0] != '\0') {
						copy_upper_str(new_op, sizeof(new_op), contest_rcvd);
					}
					trim_str(new_op);
					if (new_op[0] == '\0' || strcasecmp(new_op, station.call) == 0) {
						station.operator_call[0] = '\0';
					} else {
						copy_str(station.operator_call, sizeof(station.operator_call), new_op);
					}
					save_station_settings(CONFIG_FILE, &station);
					net_sync_update_local_status(station_effective_operator(&station),
								     current_qso.band, current_qso.freq,
								     contest.enabled ? contest.rule.id : "");
					if (station.operator_call[0] == '\0') {
						snprintf(status_msg, sizeof(status_msg),
							 "Aktiv operatör återställd till stationssignal: %s",
							 station_effective_operator(&station));
					} else {
						snprintf(status_msg, sizeof(status_msg),
							 "Aktiv operatör ändrad till: %s",
							 station_effective_operator(&station));
					}
					current_qso.call[0] = '\0';
					current_qso.dxcc[0] = '\0';
					contest_rcvd[0] = '\0';
					active_field = FLD_CALL;
					field_cursor_pos = 0;
					field_fresh = 1;
					continue;
				}
				/* Snabbt frekvens-/bandbyte direkt i Signal-fältet (t.ex. 3650 eller 14.215) */
				if (active_field == FLD_CALL && is_freq_shortcut_string(current_qso.call)) {
					char nf[32];
					if (parse_and_normalize_freq(current_qso.call, nf, sizeof(nf)) > 0.0) {
						copy_str(current_qso.freq, sizeof(current_qso.freq), nf);
						resolve_band_from_freq(current_qso.freq, current_qso.band, sizeof(current_qso.band));
						copy_str(station.last_freq, sizeof(station.last_freq), current_qso.freq);
						copy_str(station.last_band, sizeof(station.last_band), current_qso.band);
						maybe_qsy_from_form(&current_qso, &station, FLD_FREQ, -1, 1,
								    status_msg, sizeof(status_msg));
						snprintf(status_msg, sizeof(status_msg), "QSY -> %s MHz (%s)",
							 current_qso.freq, current_qso.band);
					}
					current_qso.call[0] = '\0';
					current_qso.dxcc[0] = '\0';
					field_cursor_pos = 0;
					field_fresh = 1;
					continue;
				}
				if (active_field == FLD_FREQ || active_field == FLD_MODE ||
				    active_field == FLD_DATE || active_field == FLD_TIME ||
				    active_field == FLD_COMM) {
					contest_commit_field_on_leave(&current_qso, active_field, !field_fresh,
								      editing_index, &contest, &station, &log_list,
								      contest_sent, sizeof(contest_sent),
								      contest_rcvd, sizeof(contest_rcvd),
								      status_msg, sizeof(status_msg));
					if (current_qso.call[0] == '\0') {
						active_field = FLD_CALL;
						field_cursor_pos = 0;
						field_fresh = 1;
						continue;
					}
				}
				if (current_qso.call[0] == '\0') {
					copy_str(status_msg, sizeof(status_msg), "Ange anropssignal innan du loggar.");
					active_field = FLD_CALL;
					continue;
				}
				/* DUPE-bekräftelse */
				if (c_is_dupe && editing_index < 0) {
					char l1[128];
					snprintf(l1, sizeof(l1), "%s är redan körd på %s (%s)!",
						 current_qso.call, current_qso.band, current_qso.mode);
					ConfirmChoice dc = run_delete_confirm_modal(
						"DUPE-varning", l1,
						"Logga dubblett ändå? [J]=Ja  [N/Esc]=Avbryt", 0);
					if (dc != CONFIRM_YES) {
						copy_str(status_msg, sizeof(status_msg), "DUPE avbruten.");
						continue;
					}
				}
				/* Centralt löpnummer (STX) från LAN-synk koordinator i Multi-op Contest-läge:
				 * Om numret redan bokades när signalen började skrivas används det låsta numret;
				 * annars (t.ex. 1-teckens signal) begärs ett centralt nummer som fallback. */
				if (editing_index < 0 && contest.rule.has_nr_sent && net_sync_is_running() &&
				    contest_reserved_nr <= 0) {
					if (current_qso.sync_uuid[0] == '\0') {
						db_generate_uuid_hex(current_qso.sync_uuid, sizeof(current_qso.sync_uuid));
					}
					int central_nr = net_sync_request_serial(current_qso.band, current_qso.sync_uuid, 500);
					if (central_nr > 0) {
						contest_format_sent(&contest, &station, current_qso.mode, central_nr,
								    contest_sent, sizeof(contest_sent), NULL);
					}
				}
				/* Tolka Sänt/Mott enligt regelfilens mallar och spara QSO */
				contest_parse_sent(&contest.rule, current_qso.mode, contest_sent, &current_qso);
				contest_parse_rcvd(&contest.rule, current_qso.mode, contest_rcvd, &current_qso,
						   contest_effective_grid(&contest, &station));
				copy_str(current_qso.contest_id, sizeof(current_qso.contest_id), contest.rule.id);

				int prev_ed = editing_index;
				size_t count_before = log_list.count;
				try_save_current_qso(&current_qso, &time_frozen, &active_field,
						     &field_cursor_pos, &editing_index,
						     &station, &log_list, last_lookup_call,
						     status_msg, sizeof(status_msg),
						     current_qrb, current_quj);
				int saved_ok = (prev_ed >= 0 && editing_index < 0) || (log_list.count > count_before);
				if (saved_ok) {
					contest_reserved_nr = 0;
					if (prev_ed >= 0 && editing_index < 0 && edit_from_log) {
						focus_mode = FOCUS_LOG;
						edit_from_log = 0;
					} else {
						selected_log_pos = 0;
						log_scroll_offset = 0;
					}
					contest_prepare_new_entry(&contest, &station, &log_list, &current_qso,
								  contest_sent, sizeof(contest_sent),
								  contest_rcvd, sizeof(contest_rcvd),
								  &contest_sent_cursor_after_nr);
					active_field = FLD_CALL;
					field_cursor_pos = 0;
					field_fresh = 1;
				}
				continue;
			}
			if (active_field != FLD_BAND && input_res == OK && wch >= 32 && wch != 127) {
				if (time_frozen == 0) {
					get_utc_strings(current_qso.date, sizeof(current_qso.date),
							current_qso.time_utc, sizeof(current_qso.time_utc),
							NULL, 0);
					time_frozen = 1;
				}
				char *target_buf = NULL;
				size_t target_sz = 0;
				if (active_field == FLD_RSTS) {
					target_buf = contest_sent;
					target_sz = sizeof(contest_sent);
				} else if (active_field == FLD_RSTR) {
					target_buf = contest_rcvd;
					target_sz = sizeof(contest_rcvd);
				} else {
					target_buf = get_qso_field_ptr(&current_qso, active_field, &target_sz);
				}
				if (target_buf != NULL) {
					if (field_fresh && active_field != FLD_RSTS && active_field != FLD_RSTR) {
						target_buf[0] = '\0';
						field_cursor_pos = 0;
					}
					field_fresh = 0;
					if (active_field == FLD_CALL || active_field == FLD_MODE) {
						wch = towupper(wch);
					}
					char u8[8];
					size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
					if (contest.overwrite_mode) {
						utf8_overwrite_char_at(target_buf, target_sz, &field_cursor_pos, u8, u8_len);
					} else {
						utf8_insert_char_at(target_buf, target_sz, &field_cursor_pos, u8, u8_len);
					}
					if (active_field == FLD_CALL) {
						lookup_dxcc(current_qso.call, current_qso.dxcc, sizeof(current_qso.dxcc));
					} else if (active_field == FLD_FREQ) {
						resolve_band_from_freq(current_qso.freq, current_qso.band, sizeof(current_qso.band));
					} else if (active_field == FLD_RSTR && contest.rule.has_grid_rcvd) {
						QSO tmp_q = current_qso;
						contest_parse_rcvd(&contest.rule, current_qso.mode, contest_rcvd, &tmp_q,
								   contest_effective_grid(&contest, &station));
						if (tmp_q.gridsquare[0] != '\0') {
							StationSettings tmp_st = station;
							copy_str(tmp_st.gridsquare, sizeof(tmp_st.gridsquare),
								 contest_effective_grid(&contest, &station));
							compute_qrb_quj_str(&tmp_st, &tmp_q, current_qrb, sizeof(current_qrb),
									    current_quj, sizeof(current_quj));
						}
					}
				}
				continue;
			}
			continue;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == 12) {
			/* Enter loggar lokalt (och mot QRZ vid Automatisk); Ctrl+L (ch == 12) loggar lokalt + mot QRZ */
			band_selecting = 0;
			/* Snabbyte av operatör via "OP <signal>" eller återställning via "OP" även i DX-läget */
			if (ch != 12 && editing_index < 0 && active_field == FLD_CALL &&
			    (strcasecmp(current_qso.call, "OP") == 0 ||
			     strncasecmp(current_qso.call, "OP ", 3) == 0)) {
				char new_op[32] = "";
				if (strncasecmp(current_qso.call, "OP ", 3) == 0) {
					copy_upper_str(new_op, sizeof(new_op), current_qso.call + 3);
				}
				trim_str(new_op);
				if (new_op[0] == '\0' || strcasecmp(new_op, station.call) == 0) {
					station.operator_call[0] = '\0';
				} else {
					copy_str(station.operator_call, sizeof(station.operator_call), new_op);
				}
				save_station_settings(CONFIG_FILE, &station);
				net_sync_update_local_status(station_effective_operator(&station),
							     current_qso.band, current_qso.freq,
							     contest.enabled ? contest.rule.id : "");
				if (station.operator_call[0] == '\0') {
					snprintf(status_msg, sizeof(status_msg),
						 "Aktiv operatör återställd till stationssignal: %s",
						 station_effective_operator(&station));
				} else {
					snprintf(status_msg, sizeof(status_msg),
						 "Aktiv operatör ändrad till: %s",
						 station_effective_operator(&station));
				}
				current_qso.call[0] = '\0';
				current_qso.dxcc[0] = '\0';
				field_cursor_pos = 0;
				field_fresh = 1;
				continue;
			}
			if (ch == 12 && station.qrz_log_enabled == QRZ_LOG_OFF) {
				copy_str(status_msg, sizeof(status_msg), "Direktlogg mot QRZ.COM är avslagen i inställningarna (F12).");
				continue;
			}
			int was_edited = !field_fresh;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, was_edited,
					    status_msg, sizeof(status_msg));
			if (ch != 12 && was_edited && editing_index < 0 &&
			    (active_field == FLD_FREQ || active_field == FLD_MODE) &&
			    current_qso.call[0] == '\0') {
				field_fresh = 1;
				continue;
			}
			int prev_editing_index = editing_index;
			size_t count_before = log_list.count;
			try_save_current_qso(&current_qso, &time_frozen, &active_field,
					     &field_cursor_pos, &editing_index,
					     &station, &log_list, last_lookup_call, status_msg, sizeof(status_msg),
					     current_qrb, current_quj);
			int saved_idx = -1;
			if (prev_editing_index >= 0 && editing_index < 0 && (size_t)prev_editing_index < log_list.count) {
				saved_idx = prev_editing_index;
				if (edit_from_log) {
					focus_mode = FOCUS_LOG;
					edit_from_log = 0;
				}
			} else if (log_list.count > count_before) {
				saved_idx = (int)log_list.count - 1;
				selected_log_pos = 0;
				log_scroll_offset = 0;
			}
			if (saved_idx >= 0 && (ch == 12 || station.qrz_log_enabled == QRZ_LOG_AUTO)) {
				view.focus_mode = focus_mode;
				view.active_field = active_field;
				view.field_cursor_pos = field_cursor_pos;
				view.time_frozen = time_frozen;
				view.editing_index = editing_index;
				view.selected_log_pos = selected_log_pos;
				log_qso_to_qrz(saved_idx, &view, status_msg, sizeof(status_msg));
			}
			preferred_col = field_default_col(active_field);
			field_fresh = 1;
		} else if (ch == '\t' || ch == KEY_RIGHT) {
			/* Tab / Högerpil stegar till nästa inmatningsfält */
			band_selecting = 0;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, !field_fresh,
					    status_msg, sizeof(status_msg));
			active_field = (active_field + 1) % QSO_FIELD_COUNT;
			preferred_col = field_default_col(active_field);
			field_cursor_pos = 0;
			field_fresh = 1;
		} else if (ch == KEY_BTAB || ch == KEY_LEFT) {
			/* Shift-Tab / Vänsterpil stegar till föregående fält */
			band_selecting = 0;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, !field_fresh,
					    status_msg, sizeof(status_msg));
			active_field = (active_field + QSO_FIELD_COUNT - 1) % QSO_FIELD_COUNT;
			preferred_col = field_default_col(active_field);
			field_cursor_pos = 0;
			field_fresh = 1;
		} else if (ch == KEY_DOWN) {
			/* Pil ned går till fältet rakt under, eller till QSO-listan från nedersta raden */
			band_selecting = 0;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, !field_fresh,
					    status_msg, sizeof(status_msg));
			if (field_row_index(active_field) == 3 &&
			    enter_log_focus_from_input(&log_list, &station, &current_qso,
						       search_filter, contest.enabled,
						       &focus_mode, &selected_log_pos,
						       &log_scroll_offset,
						       status_msg, sizeof(status_msg))) {
				continue;
			}
			preferred_col = field_default_col(active_field);
			active_field = step_field_vertical(active_field, +1, preferred_col);
			field_cursor_pos = 0;
			field_fresh = 1;
		} else if (ch == KEY_UP) {
			/* Pil upp går till fältet rakt ovanför */
			band_selecting = 0;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, !field_fresh,
					    status_msg, sizeof(status_msg));
			preferred_col = field_default_col(active_field);
			active_field = step_field_vertical(active_field, -1, preferred_col);
			field_cursor_pos = 0;
			field_fresh = 1;
		} else if (ch == KEY_HOME || ch == KEY_SHOME || ch == KEY_A1 || ch == KEY_CTRL_HOME) {
			/* Home: hoppa till Signal (FLD_CALL) */
			band_selecting = 0;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, !field_fresh,
					    status_msg, sizeof(status_msg));
			active_field = FLD_CALL;
			preferred_col = 0;
			field_cursor_pos = 0;
			field_fresh = 1;
		} else if (ch == KEY_END || ch == KEY_SEND || ch == KEY_LL || ch == KEY_C1 || ch == KEY_CTRL_END) {
			/* End: hoppa till Not (FLD_COMM) */
			band_selecting = 0;
			apply_field_defaults_on_leave(&current_qso, active_field, &log_list, &station,
						      last_lookup_call, sizeof(last_lookup_call),
						      status_msg, sizeof(status_msg),
						      current_qrb, sizeof(current_qrb),
						      current_quj, sizeof(current_quj));
			maybe_qsy_from_form(&current_qso, &station, active_field,
					    editing_index, !field_fresh,
					    status_msg, sizeof(status_msg));
			active_field = FLD_COMM;
			preferred_col = 4;
			field_cursor_pos = 0;
			field_fresh = 1;
		} else if (ch == KEY_PPAGE) {
			/* PgUp: bläddra loggraderna uppåt */
			int avail = get_avail_log_rows_ex(&station, contest.enabled);
			log_scroll_offset -= avail;
			if (log_scroll_offset < 0) log_scroll_offset = 0;
			selected_log_pos -= avail;
			if (selected_log_pos < 0) selected_log_pos = 0;
		} else if (ch == KEY_NPAGE) {
			/* PgDown: bläddra loggraderna nedåt */
			const char *cur_filter = get_effective_log_filter(search_filter, &station, &current_qso, contest.enabled);
			int max_entries = (int)log_list.count > 0 ? (int)log_list.count : 1;
			int *tmp_f = malloc((size_t)max_entries * sizeof(int));
			int max_f = tmp_f ? build_filtered_indices(&log_list, cur_filter, tmp_f, max_entries) : 0;
			if (tmp_f) free(tmp_f);

			int avail = get_avail_log_rows_ex(&station, contest.enabled);
			log_scroll_offset += avail;
			if (log_scroll_offset + avail > max_f) {
				log_scroll_offset = max_f - avail;
				if (log_scroll_offset < 0) log_scroll_offset = 0;
			}
			selected_log_pos += avail;
			if (selected_log_pos >= max_f) selected_log_pos = max_f > 0 ? max_f - 1 : 0;
		} else if (active_field != FLD_BAND && (ch == KEY_BACKSPACE || ch == 127 || ch == '\b')) {
			size_t max_len = 0;
			char *field_ptr = get_qso_field_ptr(&current_qso, active_field, &max_len);
			if (field_ptr != NULL) {
				field_fresh = 0;
				utf8_backspace_at(field_ptr, &field_cursor_pos);
				update_qso_derived_after_removal(&current_qso, active_field, &station,
								 last_lookup_call,
								 current_qrb, sizeof(current_qrb),
								 current_quj, sizeof(current_quj), 0);
			}
		} else if (active_field != FLD_BAND && ch == KEY_DC) {
			/* Trycka DEL i ett inmatningsfält ska rensa hela fältet */
			size_t max_len = 0;
			char *field_ptr = get_qso_field_ptr(&current_qso, active_field, &max_len);
			if (field_ptr != NULL) {
				field_ptr[0] = '\0';
				field_cursor_pos = 0;
				field_fresh = 0;
				update_qso_derived_after_removal(&current_qso, active_field, &station,
								 last_lookup_call,
								 current_qrb, sizeof(current_qrb),
								 current_quj, sizeof(current_quj), 1);
			}
		} else if (active_field != FLD_BAND && input_res == OK && wch >= 32 && wch != 127) {
			/* Frys datum och tid när användaren börjar mata in i ett fält (eller redigerar datum/tid manuellt) */
			if (time_frozen == 0 || active_field == FLD_DATE || active_field == FLD_TIME) {
				if (time_frozen <= 0) {
					get_utc_strings(current_qso.date, sizeof(current_qso.date),
							current_qso.time_utc, sizeof(current_qso.time_utc),
							NULL, 0);
					time_frozen = 1;
					copy_str(status_msg, sizeof(status_msg), "Tid & datum låsta för QSO.");
				}
			}

			size_t max_len = 0;
			char *field_ptr = get_qso_field_ptr(&current_qso, active_field, &max_len);
			if (field_ptr != NULL) {
				/* När man börjar skriva i ett fält ska fältet rensas innan första bokstaven visas */
				if (field_fresh) {
					field_ptr[0] = '\0';
					field_cursor_pos = 0;
					field_fresh = 0;
					if (active_field == FLD_CALL) {
						last_lookup_call[0] = '\0';
						current_qso.dxcc[0] = '\0';
					}
				}

				if (active_field == FLD_CALL || active_field == FLD_MODE || active_field == FLD_GRID) {
					wch = towupper(wch);
				}

				char u8[8];
				size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(field_ptr, max_len, &field_cursor_pos, u8, u8_len);

				if (active_field == FLD_CALL) {
					last_lookup_call[0] = '\0';
					lookup_dxcc(current_qso.call, current_qso.dxcc, sizeof(current_qso.dxcc));
				}
				if (active_field == FLD_FREQ) {
					resolve_band_from_freq(current_qso.freq, current_qso.band, sizeof(current_qso.band));
				}
				if (active_field == FLD_GRID) {
					if (is_valid_locator(current_qso.gridsquare) == 6) {
						compute_qrb_quj_str(&station, &current_qso, current_qrb, sizeof(current_qrb), current_quj, sizeof(current_quj));
					}
				}
			}
		}
	}

	/* Spara eventuella radioinställningar vid avslut (utan nätverksuppslag) */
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
