/**
 * @file main_input_log.c
 * @brief Tangenthantering när fokus ligger i loggraderna, samt loggfilter och QRZ-loggning.
 */

#include "main_loop.h"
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
#include "rig_form.h"
#include "rig_settings.h"
#include "ring_mode.h"
#include "net_sync.h"
#include "tui.h"
#include "util.h"
#include "help.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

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

/**
 * @brief Väljer aktiv loggfiltersträng (sökfält, eller auto-filter på call i DX-läge).
 */
const char *get_effective_log_filter(const char *search_filter,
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

/**
 * @brief 1 när auto-filtret på inskriven signal ska söka hela loggen.
 * F3-sökning och Contest-läge lämnar ringlägets urval orört.
 */
int log_call_filter_uses_full_log(const char *search_filter,
				  const StationSettings *station,
				  const QSO *qso,
				  int contest_enabled)
{
	if (search_filter && search_filter[0] != '\0') return 0;
	if (contest_enabled || !station || !station->filter_log) return 0;
	if (!qso || qso->call[0] == '\0') return 0;
	return 1;
}

/**
 * @brief Flyttar fokus från inmatningsrutan till QSO-listan om minst en loggrad finns synlig.
 * @return 1 om fokus flyttades till FOCUS_LOG, annars 0.
 */
int enter_log_focus_from_input(const QSOList *log_list, const StationSettings *station,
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

/**
 * @brief Loggar ett sparat QSO vid index qso_idx direkt mot QRZ.COM Logbook API,
 * uppdaterar statusfältet under och efter sändning samt sätter handled = 1 vid OK
 * eller låter raden vara kvar som ny (handled = 0) vid fel.
 */
int log_qso_to_qrz(int qso_idx, const MainScreenView *view,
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
 * @brief Hanterar tangenter när fokus ligger i loggraderna.
 * @param ctx Loop-tillstånd som hanteraren läser och skriver.
 * @return APP_INPUT_CONTINUE, APP_INPUT_NEXT eller APP_INPUT_BREAK.
 */
AppInputAction main_input_log(AppLoopCtx *ctx)
{
	/* FOKUS I LOGGRADSKOMPONENTEN (FOCUS_LOG) */
	if ((*ctx->focus_mode) == FOCUS_LOG) {
		const char *cur_filter = get_effective_log_filter((ctx->search_filter), &(*ctx->station), &(*ctx->current_qso), (*ctx->contest).enabled);
		int max_f = (int)(*ctx->log_list).count > 0 ? (int)(*ctx->log_list).count : 1;
		int *f_idx = malloc((size_t)max_f * sizeof(int));
		int f_cnt = f_idx ? build_filtered_indices(&(*ctx->log_list), cur_filter, f_idx, max_f) : 0;

		if ((*ctx->ch) == KEY_UP || (*ctx->ch) == KEY_LEFT) {
			if ((*ctx->selected_log_pos) > 0) {
				(*ctx->selected_log_pos)--;
			} else if ((*ctx->ch) == KEY_UP) {
				(*ctx->focus_mode) = FOCUS_INPUT;
				(*ctx->edit_from_log) = 0;
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
				copy_str((ctx->status_msg), ctx->status_sz, "Åter i inmatningsfälten.");
			}
		} else if ((*ctx->ch) == KEY_DOWN || (*ctx->ch) == KEY_RIGHT) {
			if ((*ctx->selected_log_pos) + 1 < f_cnt) (*ctx->selected_log_pos)++;
		} else if ((*ctx->ch) == KEY_HOME || (*ctx->ch) == KEY_SHOME || (*ctx->ch) == KEY_A1 || (*ctx->ch) == KEY_CTRL_HOME) {
			/* Home: gå längst upp i aktuell lista */
			(*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) = 0;
		} else if ((*ctx->ch) == KEY_END || (*ctx->ch) == KEY_SEND || (*ctx->ch) == KEY_LL || (*ctx->ch) == KEY_C1 || (*ctx->ch) == KEY_CTRL_END) {
			/* End: gå längst ned i aktuell lista */
			if (f_cnt > 0) {
				(*ctx->selected_log_pos) = f_cnt - 1;
				int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);
				int lines = 0;
				int start_idx = f_cnt - 1;
				for (int idx = f_cnt - 1; idx >= 0; --idx) {
					int orig = f_idx[idx];
					int qso_lines = ((*ctx->station).show_notes && (*ctx->log_list).items[orig].comment[0] != '\0') ? 2 : 1;
					if (lines + qso_lines > avail && lines > 0) {
						break;
					}
					lines += qso_lines;
					start_idx = idx;
				}
				(*ctx->log_scroll_offset) = start_idx;
			}
		} else if ((*ctx->ch) == KEY_PPAGE) {
			/* PgUp: bläddra en sida uppåt */
			int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);
			(*ctx->selected_log_pos) -= avail;
			if ((*ctx->selected_log_pos) < 0) (*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) -= avail;
			if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
		} else if ((*ctx->ch) == KEY_NPAGE) {
			/* PgDown: bläddra en sida nedåt */
			int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);
			(*ctx->selected_log_pos) += avail;
			if ((*ctx->selected_log_pos) >= f_cnt) (*ctx->selected_log_pos) = f_cnt > 0 ? f_cnt - 1 : 0;
			if ((*ctx->selected_log_pos) < 0) (*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) += avail;
			if ((*ctx->log_scroll_offset) + avail > f_cnt) {
				(*ctx->log_scroll_offset) = f_cnt - avail;
				if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
			}
		} else if ((*ctx->ch) == 'w' || (*ctx->ch) == 'W') {
			/* w: Flytta aktuell loggrad uppåt i listan */
			if (f_cnt > 1 && (*ctx->selected_log_pos) > 0) {
				int orig_curr = f_idx[(*ctx->selected_log_pos)];
				int orig_above = f_idx[(*ctx->selected_log_pos) - 1];
				QSO tmp = (*ctx->log_list).items[orig_curr];
				(*ctx->log_list).items[orig_curr] = (*ctx->log_list).items[orig_above];
				(*ctx->log_list).items[orig_above] = tmp;

				if ((*ctx->editing_index) == orig_curr) (*ctx->editing_index) = orig_above;
				else if ((*ctx->editing_index) == orig_above) (*ctx->editing_index) = orig_curr;

				(*ctx->selected_log_pos)--;
				if ((*ctx->selected_log_pos) < (*ctx->log_scroll_offset)) {
					(*ctx->log_scroll_offset) = (*ctx->selected_log_pos);
				}
				if (db_is_open()) {
					db_save_qso_order(&(*ctx->log_list));
				} else {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				snprintf((ctx->status_msg), ctx->status_sz, "Flyttade QSO med %s uppåt.", (*ctx->log_list).items[orig_above].call);
			}
		} else if ((*ctx->ch) == 's' || (*ctx->ch) == 'S') {
			/* s: Flytta aktuell loggrad nedåt i listan */
			if (f_cnt > 1 && (*ctx->selected_log_pos) + 1 < f_cnt) {
				int orig_curr = f_idx[(*ctx->selected_log_pos)];
				int orig_below = f_idx[(*ctx->selected_log_pos) + 1];
				QSO tmp = (*ctx->log_list).items[orig_curr];
				(*ctx->log_list).items[orig_curr] = (*ctx->log_list).items[orig_below];
				(*ctx->log_list).items[orig_below] = tmp;

				if ((*ctx->editing_index) == orig_curr) (*ctx->editing_index) = orig_below;
				else if ((*ctx->editing_index) == orig_below) (*ctx->editing_index) = orig_curr;

				(*ctx->selected_log_pos)++;
				int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);
				if ((*ctx->selected_log_pos) >= (*ctx->log_scroll_offset) + avail) {
					(*ctx->log_scroll_offset) = (*ctx->selected_log_pos) - avail + 1;
				}
				if (db_is_open()) {
					db_save_qso_order(&(*ctx->log_list));
				} else {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				snprintf((ctx->status_msg), ctx->status_sz, "Flyttade QSO med %s nedåt.", (*ctx->log_list).items[orig_below].call);
			}
		} else if ((*ctx->ch) == 'c' || (*ctx->ch) == 'C') {
			/* c: Cykla bakgrundsfärgen på aktuell loggrad: Standard -> Grön -> Gul -> Röd -> Standard */
			if (f_cnt > 0 && (*ctx->selected_log_pos) >= 0 && (*ctx->selected_log_pos) < f_cnt) {
				int orig_idx = f_idx[(*ctx->selected_log_pos)];
				static const char * const color_names[] = {"Standard", "Grön", "Gul", "Röd"};
				int m_cnt = 0;
				for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
					if ((*ctx->log_list).items[mi].marked) m_cnt++;
				}

				if (m_cnt > 0) {
					int new_color = ((*ctx->log_list).items[orig_idx].color + 1) % LOG_COLOR_COUNT;
					for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
						if ((*ctx->log_list).items[mi].marked) {
							(*ctx->log_list).items[mi].color = new_color;
							if (db_is_open() && (*ctx->log_list).items[mi].id > 0) {
								db_set_color((*ctx->log_list).items[mi].id, new_color);
								sync_broadcast_qso_from_db(&(*ctx->log_list).items[mi]);
							}
						}
					}
					if ((*ctx->editing_index) >= 0 && (size_t)(*ctx->editing_index) < (*ctx->log_list).count && (*ctx->log_list).items[(*ctx->editing_index)].marked) {
						(*ctx->current_qso).color = new_color;
					}
					if (!db_is_open()) {
						save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
					}
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Bakgrundsfärg för %d markerade QSO: %s.", m_cnt, color_names[new_color]);
				} else {
					int new_color = ((*ctx->log_list).items[orig_idx].color + 1) % LOG_COLOR_COUNT;
					(*ctx->log_list).items[orig_idx].color = new_color;
					if ((*ctx->editing_index) == orig_idx) {
						(*ctx->current_qso).color = new_color;
					}
					if (db_is_open() && (*ctx->log_list).items[orig_idx].id > 0) {
						db_set_color((*ctx->log_list).items[orig_idx].id, new_color);
						sync_broadcast_qso_from_db(&(*ctx->log_list).items[orig_idx]);
					} else if (!db_is_open()) {
						save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
					}
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Bakgrundsfärg för QSO med %s: %s.",
						 (*ctx->log_list).items[orig_idx].call, color_names[new_color]);
				}
			}
		} else if ((*ctx->ch) == 'r' || (*ctx->ch) == 'R') {
			/* r: Rensa alla färgmarkeringar och vanliga markeringar (INS) från samtliga loggrader */
			int cleared_colors = 0;
			int cleared_marks = 0;
			for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
				if ((*ctx->log_list).items[mi].color != LOG_COLOR_NORMAL) {
					(*ctx->log_list).items[mi].color = LOG_COLOR_NORMAL;
					cleared_colors++;
				}
				if ((*ctx->log_list).items[mi].marked) {
					(*ctx->log_list).items[mi].marked = 0;
					cleared_marks++;
				}
			}
			if ((*ctx->editing_index) >= 0 && (size_t)(*ctx->editing_index) < (*ctx->log_list).count) {
				(*ctx->current_qso).color = LOG_COLOR_NORMAL;
				(*ctx->current_qso).marked = 0;
			}
			if (cleared_colors > 0) {
				if (db_is_open()) {
					db_clear_all_colors();
					if (net_sync_is_running()) {
						for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
							sync_broadcast_qso_from_db(&(*ctx->log_list).items[mi]);
						}
					}
				} else {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
			}
			if (cleared_colors > 0 || cleared_marks > 0) {
				snprintf((ctx->status_msg), ctx->status_sz,
					 "Rensade %d färgmarkeringar och %d markeringar.",
					 cleared_colors, cleared_marks);
			} else {
				copy_str((ctx->status_msg), ctx->status_sz,
					 "Inga färg- eller radmarkeringar att rensa.");
			}
		} else if ((*ctx->ch) == KEY_IC) {
			/* INS: Markera aktuell rad och flytta till nästa rad */
			if (f_cnt > 0 && (*ctx->selected_log_pos) >= 0 && (*ctx->selected_log_pos) < f_cnt) {
				int orig_idx = f_idx[(*ctx->selected_log_pos)];
				(*ctx->log_list).items[orig_idx].marked = !(*ctx->log_list).items[orig_idx].marked;
				if ((*ctx->selected_log_pos) + 1 < f_cnt) {
					(*ctx->selected_log_pos)++;
				}
				int m_cnt = 0;
				for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
					if ((*ctx->log_list).items[mi].marked) m_cnt++;
				}
				snprintf((ctx->status_msg), ctx->status_sz,
					 (*ctx->log_list).items[orig_idx].marked ?
					 "Markerade rad (QSO med %s) [%d markerade]" :
					 "Avmarkerade rad (QSO med %s) [%d markerade]",
					 (*ctx->log_list).items[orig_idx].call, m_cnt);
			}
		} else if ((*ctx->ch) == KEY_F(5)) {
			/* F5: Växla status mellan hanterad (✓) och ny (✗) för markerade rader eller aktuell rad */
			int m_cnt = 0;
			for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
				if ((*ctx->log_list).items[mi].marked) m_cnt++;
			}
			if (m_cnt > 0) {
				int all_handled = 1;
				for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
					if ((*ctx->log_list).items[mi].marked && !(*ctx->log_list).items[mi].handled) {
						all_handled = 0;
						break;
					}
				}
				int new_status = all_handled ? 0 : 1;
				int in_tx = db_is_open() && (db_begin_transaction() == 0);
				for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
					if ((*ctx->log_list).items[mi].marked) {
						(*ctx->log_list).items[mi].handled = new_status;
						if (db_is_open() && (*ctx->log_list).items[mi].id > 0) {
							db_set_handled((*ctx->log_list).items[mi].id, new_status);
						}
					}
				}
				if (in_tx) db_commit_transaction();
				if (net_sync_is_running() && db_is_open()) {
					for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
						if ((*ctx->log_list).items[mi].marked) {
							sync_broadcast_qso_from_db(&(*ctx->log_list).items[mi]);
						}
					}
				}
				if ((*ctx->editing_index) >= 0 && (size_t)(*ctx->editing_index) < (*ctx->log_list).count && (*ctx->log_list).items[(*ctx->editing_index)].marked) {
					(*ctx->current_qso).handled = new_status;
				}
				if (!db_is_open()) {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				snprintf((ctx->status_msg), ctx->status_sz,
					 new_status ? "Markerade %d rader som hanterade (✓)." : "Markerade %d rader som nya (✗).", m_cnt);
			} else if (f_cnt > 0 && (*ctx->selected_log_pos) >= 0 && (*ctx->selected_log_pos) < f_cnt) {
				int orig_idx = f_idx[(*ctx->selected_log_pos)];
				int new_status = !(*ctx->log_list).items[orig_idx].handled;
				(*ctx->log_list).items[orig_idx].handled = new_status;
				if ((*ctx->editing_index) == orig_idx) {
					(*ctx->current_qso).handled = new_status;
				}
				if (db_is_open() && (*ctx->log_list).items[orig_idx].id > 0) {
					db_set_handled((*ctx->log_list).items[orig_idx].id, new_status);
					sync_broadcast_qso_from_db(&(*ctx->log_list).items[orig_idx]);
				} else if (!db_is_open()) {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				snprintf((ctx->status_msg), ctx->status_sz,
					 new_status ? "Markerade QSO med %s som hanterat (✓)." : "Markerade QSO med %s som nytt (✗).",
					 (*ctx->log_list).items[orig_idx].call);
			}
		} else if ((*ctx->ch) == KEY_F(7)) {
			/* F7: Markera ALLA loggrader som hanterade (✓) */
			if ((*ctx->log_list).count > 0) {
				for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
					(*ctx->log_list).items[mi].handled = 1;
				}
				if ((*ctx->editing_index) >= 0 && (size_t)(*ctx->editing_index) < (*ctx->log_list).count) {
					(*ctx->current_qso).handled = 1;
				}
				invalidate_log_stats_cache();
				if (db_is_open()) {
					db_set_all_handled(1);
					if (net_sync_is_running()) {
						for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
							sync_broadcast_qso_from_db(&(*ctx->log_list).items[mi]);
						}
					}
				} else {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				snprintf((ctx->status_msg), ctx->status_sz, "Markerade alla %zu rader som hanterade (✓).", (*ctx->log_list).count);
			} else {
				copy_str((ctx->status_msg), ctx->status_sz, "Loggen är tom.");
			}
		} else if ((*ctx->ch) == KEY_F(8)) {
			/* F8: Radera markerade rader eller aktuell rad (alltid med bekräftelse,
			 * och även på QRZ.COM om Direktlogg QRZ.COM är Automatisk eller Manuell och LOGID finns) */
			int m_cnt = 0;
			for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
				if ((*ctx->log_list).items[mi].marked) m_cnt++;
			}
			int qrz_auto = qrz_delete_enabled_for_station(&(*ctx->station));

			if (m_cnt > 0) {
				const char **qrz_ids = malloc((size_t)m_cnt * sizeof(const char *));
				size_t qrz_id_cnt = 0;
				if (qrz_ids) {
					for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
						if ((*ctx->log_list).items[mi].marked &&
						    qrz_is_valid_logid((*ctx->log_list).items[mi].qrz_logid)) {
							qrz_ids[qrz_id_cnt++] = (*ctx->log_list).items[mi].qrz_logid;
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
					copy_str((ctx->status_msg), ctx->status_sz, "Radering avbruten.");
					free(f_idx);
					return APP_INPUT_CONTINUE;
				}

				int did_qrz_del = 0;
				int qrz_del_cnt = 0;
				if (choice == CONFIRM_YES && will_del_qrz) {
					draw_progress_modal("QRZ.COM", "Raderar markerade QSO på QRZ.COM...");
					char qrz_err[192] = "";
					if (!qrz_logbook_delete((*ctx->station).qrz_api_key, qrz_ids, qrz_id_cnt,
								&qrz_del_cnt, qrz_err, sizeof(qrz_err))) {
						free(qrz_ids);
						snprintf((ctx->status_msg), ctx->status_sz,
							 "QRZ.COM radering misslyckades (%s) – inget raderades (F8 -> [L] för endast lokalt).",
							 qrz_err[0] ? qrz_err : "fel");
						free(f_idx);
						return APP_INPUT_CONTINUE;
					}
					did_qrz_del = 1;
				}
				free(qrz_ids);

				int edit_was_marked = 0;
				int marked_before_edit = 0;
				if ((*ctx->editing_index) >= 0 && (size_t)(*ctx->editing_index) < (*ctx->log_list).count) {
					edit_was_marked = (*ctx->log_list).items[(*ctx->editing_index)].marked;
					for (size_t mi = 0; mi < (size_t)(*ctx->editing_index); ++mi) {
						if ((*ctx->log_list).items[mi].marked) marked_before_edit++;
					}
				}
				if (db_is_open()) {
					int64_t del_ms = db_now_epoch_ms();
					char del_orig[24] = "";
					(void)db_get_or_create_node_id(del_orig, sizeof(del_orig));
					for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
						if ((*ctx->log_list).items[mi].marked && (*ctx->log_list).items[mi].sync_uuid[0] != '\0') {
							net_sync_broadcast_delete((*ctx->log_list).items[mi].sync_uuid,
										  (*ctx->log_list).items[mi].sync_rev + 1,
										  del_ms, del_orig);
						}
					}
					db_delete_marked(&(*ctx->log_list));
				}
				int del_cnt = qso_list_delete_marked(&(*ctx->log_list));
				if (db_is_open()) {
					db_save_qso_order(&(*ctx->log_list));
				} else {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				if ((*ctx->editing_index) >= 0) {
					if (edit_was_marked) {
						reset_qso_form(&(*ctx->current_qso), &(*ctx->station), &(*ctx->time_frozen), &(*ctx->active_field), &(*ctx->field_cursor_pos), &(*ctx->editing_index), (ctx->last_lookup_call), (ctx->current_qrb), (ctx->current_quj));
					} else {
						(*ctx->editing_index) -= marked_before_edit;
					}
				}
				if (did_qrz_del) {
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Raderade %d markerade QSO:n (även %d på QRZ.COM).",
						 del_cnt, qrz_del_cnt);
				} else {
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Raderade %d markerade QSO:n lokalt.", del_cnt);
				}
			} else if (f_cnt > 0 && (*ctx->selected_log_pos) >= 0 && (*ctx->selected_log_pos) < f_cnt) {
				int orig_idx = f_idx[(*ctx->selected_log_pos)];
				QSO *target = &(*ctx->log_list).items[orig_idx];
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
					copy_str((ctx->status_msg), ctx->status_sz, "Radering avbruten.");
					free(f_idx);
					return APP_INPUT_CONTINUE;
				}

				int did_qrz_del = 0;
				if (choice == CONFIRM_YES && will_del_qrz) {
					draw_progress_modal("QRZ.COM", "Raderar QSO på QRZ.COM...");
					const char *one_id[1] = { target->qrz_logid };
					char qrz_err[192] = "";
					if (!qrz_logbook_delete((*ctx->station).qrz_api_key, one_id, 1,
								NULL, qrz_err, sizeof(qrz_err))) {
						snprintf((ctx->status_msg), ctx->status_sz,
							 "QRZ.COM radering misslyckades (%s) – inget raderades (F8 -> [L] för endast lokalt).",
							 qrz_err[0] ? qrz_err : "fel");
						free(f_idx);
						return APP_INPUT_CONTINUE;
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
				qso_list_delete_at(&(*ctx->log_list), (size_t)orig_idx);
				if (db_is_open()) {
					db_save_qso_order(&(*ctx->log_list));
				} else {
					save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
				}
				if ((*ctx->editing_index) == orig_idx) {
					reset_qso_form(&(*ctx->current_qso), &(*ctx->station), &(*ctx->time_frozen), &(*ctx->active_field), &(*ctx->field_cursor_pos), &(*ctx->editing_index), (ctx->last_lookup_call), (ctx->current_qrb), (ctx->current_quj));
				} else if ((*ctx->editing_index) > orig_idx) {
					(*ctx->editing_index)--;
				}
				if (did_qrz_del) {
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Raderade QSO med %s (även på QRZ.COM).", del_call);
				} else {
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Raderade QSO med %s lokalt.", del_call);
				}
			}
			if ((*ctx->log_list).count == 0) {
				(*ctx->selected_log_pos) = 0;
				(*ctx->log_scroll_offset) = 0;
				(*ctx->focus_mode) = FOCUS_INPUT;
				copy_str((ctx->status_msg), ctx->status_sz, "Loggen är nu tom.");
			} else {
				int max_f_new = (int)(*ctx->log_list).count;
				int *tmp_f = malloc((size_t)max_f_new * sizeof(int));
				int new_fcnt = tmp_f ? build_filtered_indices(&(*ctx->log_list), cur_filter, tmp_f, max_f_new) : 0;
				if (tmp_f) free(tmp_f);
				if (new_fcnt == 0) {
					(*ctx->selected_log_pos) = 0;
					(*ctx->log_scroll_offset) = 0;
					(*ctx->focus_mode) = FOCUS_INPUT;
				} else if ((*ctx->selected_log_pos) >= new_fcnt) {
					(*ctx->selected_log_pos) = new_fcnt - 1;
				}
			}
			if ((*ctx->contest).enabled && (*ctx->editing_index) < 0) {
				contest_prepare_new_entry(&(*ctx->contest), &(*ctx->station), &(*ctx->log_list), &(*ctx->current_qso),
							  (ctx->contest_sent), ctx->sent_sz,
							  (ctx->contest_rcvd), ctx->rcvd_sz,
							  &(*ctx->contest_sent_cursor_after_nr));
			}
		} else if ((*ctx->ch) == '\n' || (*ctx->ch) == '\r' || (*ctx->ch) == KEY_ENTER) {
			/* Enter: Ladda valt QSO till formuläret för redigering */
			if (f_cnt > 0 && (*ctx->selected_log_pos) >= 0 && (*ctx->selected_log_pos) < f_cnt) {
				int orig_idx = f_idx[(*ctx->selected_log_pos)];
				(*ctx->current_qso) = (*ctx->log_list).items[orig_idx];
				(*ctx->current_qso).handled = 0;
				(*ctx->editing_index) = orig_idx;
				(*ctx->edit_from_log) = 1;
				(*ctx->time_frozen) = 1;
				(*ctx->active_field) = FLD_CALL;
				(*ctx->band_selecting) = 0;
				(*ctx->preferred_col) = 0;
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
				(*ctx->focus_mode) = FOCUS_INPUT;
				if ((*ctx->current_qso).dxcc[0] == '\0' && (*ctx->current_qso).call[0] != '\0') {
					lookup_dxcc((*ctx->current_qso).call, (*ctx->current_qso).dxcc, sizeof((*ctx->current_qso).dxcc));
				}
				if ((*ctx->contest).enabled) {
					contest_format_qso_sent(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_sent), ctx->sent_sz);
					contest_format_qso_rcvd(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_rcvd), ctx->rcvd_sz);
				}
				compute_qrb_quj_str(&(*ctx->station), &(*ctx->current_qso), (ctx->current_qrb), ctx->qrb_sz, (ctx->current_quj), ctx->quj_sz);
				if (strcmp((ctx->current_qrb), "-") == 0 && (*ctx->current_qso).distance[0] != '\0') {
					snprintf((ctx->current_qrb), ctx->qrb_sz, "%s km", (*ctx->current_qso).distance);
				}
				snprintf((ctx->status_msg), ctx->status_sz,
					 "Redigerar QSO #%d (%s) – Enter sparar ändring.",
					 tui_qso_row_number(&(*ctx->log_list), orig_idx), (*ctx->current_qso).call);
			}
		} else if ((*ctx->ch) == 12) {
			/* Ctrl+L: Logga markerade rader eller vald loggrad direkt mot QRZ.COM */
			if ((*ctx->station).qrz_log_enabled == QRZ_LOG_OFF) {
				copy_str((ctx->status_msg), ctx->status_sz, "Direktlogg mot QRZ.COM är avslagen i inställningarna (F12).");
			} else {
				int m_cnt = 0;
				for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
					if ((*ctx->log_list).items[mi].marked) m_cnt++;
				}
				if (m_cnt > 0) {
					int ok_cnt = 0;
					int step = 0;
					char last_err[192] = "";
					for (size_t mi = 0; mi < (*ctx->log_list).count; ++mi) {
						if (!(*ctx->log_list).items[mi].marked) continue;
						step++;
						snprintf((ctx->status_msg), ctx->status_sz, "Loggar %d/%d (%s) till QRZ.COM...",
							 step, m_cnt, (*ctx->log_list).items[mi].call);
						(*ctx->view).search_filter = cur_filter;
						draw_main_screen(&(*ctx->view), &(*ctx->cur_y), &(*ctx->cur_x));
						refresh();

						char err_buf[192] = "";
						char logid_buf[32] = "";
						int ok = qrz_logbook_insert_ex((*ctx->station).qrz_api_key, &(*ctx->log_list).items[mi], &(*ctx->station),
									       logid_buf, sizeof(logid_buf),
									       err_buf, sizeof(err_buf));
						if (ok) {
							(*ctx->log_list).items[mi].handled = 1;
							if (logid_buf[0] != '\0') {
								copy_str((*ctx->log_list).items[mi].qrz_logid, sizeof((*ctx->log_list).items[mi].qrz_logid), logid_buf);
							}
							if (db_is_open() && (*ctx->log_list).items[mi].id > 0) {
								db_set_handled((*ctx->log_list).items[mi].id, 1);
								if (logid_buf[0] != '\0') {
									db_set_qrz_logid((*ctx->log_list).items[mi].id, logid_buf);
								}
							}
							ok_cnt++;
						} else {
							(*ctx->log_list).items[mi].handled = 0;
							if (db_is_open() && (*ctx->log_list).items[mi].id > 0) {
								db_set_handled((*ctx->log_list).items[mi].id, 0);
							}
							if (last_err[0] == '\0' && err_buf[0] != '\0') {
								copy_str(last_err, sizeof(last_err), err_buf);
							}
						}
						if ((*ctx->editing_index) == (int)mi) {
							(*ctx->current_qso).handled = (*ctx->log_list).items[mi].handled;
						}
					}
					if (!db_is_open()) {
						save_all_qsos_adif(LOG_FILE, &(*ctx->log_list), &(*ctx->station));
					}
					if (ok_cnt == m_cnt) {
						snprintf((ctx->status_msg), ctx->status_sz,
							 "QRZ.COM: Loggade %d markerade QSO OK (✓).", ok_cnt);
					} else {
						snprintf((ctx->status_msg), ctx->status_sz,
							 "Fel: QRZ.COM (%d/%d OK): %s",
							 ok_cnt, m_cnt, last_err[0] ? last_err : "Misslyckades");
					}
				} else if (f_cnt > 0 && (*ctx->selected_log_pos) >= 0 && (*ctx->selected_log_pos) < f_cnt) {
					int orig_idx = f_idx[(*ctx->selected_log_pos)];
					(*ctx->view).search_filter = cur_filter;
					log_qso_to_qrz(orig_idx, &(*ctx->view), (ctx->status_msg), ctx->status_sz);
					if ((*ctx->editing_index) == orig_idx) {
						(*ctx->current_qso).handled = (*ctx->log_list).items[orig_idx].handled;
					}
				}
			}
		}
		free(f_idx);
		return APP_INPUT_CONTINUE;
	}
	return APP_INPUT_NEXT;
}
