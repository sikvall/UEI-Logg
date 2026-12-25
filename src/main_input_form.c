/**
 * @file main_input_form.c
 * @brief DX-inmatning: frekvenssteg, fältnavigation och tecken i QSO-formuläret.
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
 * @brief Lämnar ett DX-fält och återställer LAST_FREQ/BAND/MODE vid redigering av gammalt QSO.
 */
static void apply_dx_field_leave(AppLoopCtx *ctx)
{
	char save_freq[32];
	char save_band[16];
	char save_mode[16];
	int editing = ((*ctx->editing_index) >= 0);

	if (editing) {
		copy_str(save_freq, sizeof(save_freq), (*ctx->station).last_freq);
		copy_str(save_band, sizeof(save_band), (*ctx->station).last_band);
		copy_str(save_mode, sizeof(save_mode), (*ctx->station).last_mode);
	}
	apply_field_defaults_on_leave(&(*ctx->current_qso), (*ctx->active_field), &(*ctx->log_list),
				      &(*ctx->station), (ctx->last_lookup_call), ctx->lookup_sz,
				      (ctx->status_msg), ctx->status_sz,
				      (ctx->current_qrb), ctx->qrb_sz,
				      (ctx->current_quj), ctx->quj_sz);
	if (editing &&
	    (strcmp(save_freq, (*ctx->station).last_freq) != 0 ||
	     strcmp(save_band, (*ctx->station).last_band) != 0 ||
	     strcmp(save_mode, (*ctx->station).last_mode) != 0)) {
		copy_str((*ctx->station).last_freq, sizeof((*ctx->station).last_freq), save_freq);
		copy_str((*ctx->station).last_band, sizeof((*ctx->station).last_band), save_band);
		copy_str((*ctx->station).last_mode, sizeof((*ctx->station).last_mode), save_mode);
		save_station_settings(CONFIG_FILE, &(*ctx->station));
	}
}

/**
 * @brief Hanterar tangenter i inmatningsrutan, inklusive delegering till Contest Mode.
 * @param ctx Loop-tillstånd som hanteraren läser och skriver.
 * @return APP_INPUT_CONTINUE, APP_INPUT_NEXT eller APP_INPUT_BREAK.
 */
AppInputAction main_input_form(AppLoopCtx *ctx)
{
	/* FOKUS I INMATNINGSFÄLTEN (FOCUS_INPUT) */
	if ((*ctx->ch) == KEY_CTRL_RIGHT || (*ctx->ch) == KEY_CTRL_LEFT ||
	    (*ctx->ch) == KEY_CTRL_UP || (*ctx->ch) == KEY_CTRL_DOWN) {
		/* Ctrl+Höger/Vänster (+/-1 kHz) och Ctrl+Upp/Ned (+/-5 kHz) */
		int step_khz = ((*ctx->ch) == KEY_CTRL_RIGHT) ? 1 :
			       ((*ctx->ch) == KEY_CTRL_LEFT)  ? -1 :
			       ((*ctx->ch) == KEY_CTRL_UP)    ? 5 : -5;
		(*ctx->band_selecting) = 0;
		double cur_mhz = parse_and_normalize_freq((*ctx->current_qso).freq, NULL, 0);
		if (cur_mhz <= 0.0) {
			int bidx = find_band_index((*ctx->current_qso).band);
			if (bidx >= 0) {
				cur_mhz = parse_and_normalize_freq(BAND_DEFAULT_FREQ[bidx], NULL, 0);
			}
		}
		if (cur_mhz > 0.0) {
			long long new_khz = llround(cur_mhz * 1000.0) + (long long)step_khz;
			if (new_khz < 1) new_khz = 1;
			snprintf((*ctx->current_qso).freq, sizeof((*ctx->current_qso).freq),
				 "%lld.%03lld", new_khz / 1000LL, new_khz % 1000LL);
			const char *gb = guess_band_from_mhz((double)new_khz / 1000.0);
			if (gb && gb[0] != '\0') {
				copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), gb);
			}
			if ((*ctx->active_field) == FLD_FREQ) {
				(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).freq);
				(*ctx->field_fresh) = 1;
			}
			int sent_cat = 0;
			if ((*ctx->editing_index) < 0 && (*ctx->station).rig.enabled &&
			    (*ctx->station).rig.qsy_on_form_edit && rig_cat_is_connected()) {
				if (rig_form_issue_qsy((double)new_khz * 1000.0, NULL) == 0) {
					sent_cat = 1;
				}
			}
			snprintf((ctx->status_msg), ctx->status_sz,
				 i18n(MSG_IN_FREQ_STEP),
				 step_khz, (*ctx->current_qso).freq, sent_cat ? " (CAT)" : "");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 20) {
		/* Ctrl+T: Skicka ATU Tune-kommando (RIG_OP_TUNE) till radion om CAT är ansluten */
		(*ctx->band_selecting) = 0;
		if (!(*ctx->station).rig.enabled || !rig_cat_has_hamlib()) {
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_CAT_NOT_ENABLED));
		} else if (!rig_cat_is_connected()) {
			RigSnapshot tsnap;
			rig_cat_get_snapshot(&tsnap);
			if (tsnap.state == RIG_CONN_LOCKED) {
				copy_str((ctx->status_msg), ctx->status_sz,
					 i18n(MSG_IN_CAT_LOCKED_OTHER));
			} else {
				copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_CAT_NOT_CONNECTED));
			}
		} else if (rig_cat_tune_async() == 0) {
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_ATU_SENT));
		} else {
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_ATU_ERR));
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(2)) {
		/* F2: Starta UTC-klockan igen så att den kör live även om inmatning börjat */
		(*ctx->band_selecting) = 0;
		(*ctx->time_frozen) = -1;
		get_utc_strings((*ctx->current_qso).date, sizeof((*ctx->current_qso).date),
				(*ctx->current_qso).time_utc, sizeof((*ctx->current_qso).time_utc),
				NULL, 0);
		if ((*ctx->active_field) == FLD_DATE || (*ctx->active_field) == FLD_TIME) {
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
		}
		copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_UTC_STARTED));
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(5)) {
		/* F5: Manuellt uppslag – kollar QRZ.COM först (om aktiv), annars tidigare loggrader */
		(*ctx->band_selecting) = 0;
		manual_lookup_call_details(&(*ctx->current_qso), &(*ctx->log_list), &(*ctx->station),
					   (*ctx->active_field), &(*ctx->field_cursor_pos),
					   (ctx->status_msg), ctx->status_sz,
					   (ctx->current_qrb), ctx->qrb_sz,
					   (ctx->current_quj), ctx->quj_sz);
		(*ctx->need_redraw) = 1;
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(7)) {
		/* F7 i inmatningsfältet: Ny beräkning av QRB & QUJ för angiven lokator (föredras) och om den saknas i stället QTH */
		StationSettings qrb_st = (*ctx->station);
		QSO qrb_qso = (*ctx->current_qso);

		(*ctx->band_selecting) = 0;
		trim_str((*ctx->current_qso).gridsquare);
		to_upper_str((*ctx->current_qso).gridsquare);
		trim_str((*ctx->current_qso).qth);
		qrb_qso = (*ctx->current_qso);

		if ((*ctx->contest).enabled) {
			const char *home_grid = contest_effective_grid(&(*ctx->contest),
								      &(*ctx->station));

			if (home_grid != NULL && home_grid[0] != '\0') {
				copy_str(qrb_st.gridsquare, sizeof(qrb_st.gridsquare), home_grid);
			}
			if (qrb_qso.gridsquare[0] == '\0' && (ctx->contest_rcvd)[0] != '\0') {
				contest_parse_rcvd(&(*ctx->contest).rule, qrb_qso.mode,
						   (ctx->contest_rcvd), &qrb_qso, home_grid);
			}
		}

		if (is_valid_locator(qrb_qso.gridsquare)) {
			compute_qrb_quj_str(&qrb_st, &qrb_qso, (ctx->current_qrb), ctx->qrb_sz, (ctx->current_quj), ctx->quj_sz);
			if ((ctx->current_qrb)[0] != '\0' && strcmp((ctx->current_qrb), "-") != 0) {
				snprintf((*ctx->current_qso).distance, sizeof((*ctx->current_qso).distance), "%ld", atol((ctx->current_qrb)));
				snprintf((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_FROM_GRID),
					 qrb_qso.gridsquare, (ctx->current_qrb), (ctx->current_quj));
			} else {
				(*ctx->current_qso).distance[0] = '\0';
				copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_GRID_ERR));
			}
		} else if ((*ctx->current_qso).qth[0] != '\0') {
			invalidate_qth_cache((*ctx->current_qso).qth);
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_CALC_QTH));
			(*ctx->view).band_selecting = (*ctx->band_selecting);
			draw_main_screen(&(*ctx->view), &(*ctx->cur_y), &(*ctx->cur_x));
			refresh();

			compute_qrb_quj_str(&qrb_st, &(*ctx->current_qso), (ctx->current_qrb), ctx->qrb_sz, (ctx->current_quj), ctx->quj_sz);
			if ((ctx->current_qrb)[0] != '\0' && strcmp((ctx->current_qrb), "-") != 0) {
				snprintf((*ctx->current_qso).distance, sizeof((*ctx->current_qso).distance), "%ld", atol((ctx->current_qrb)));
				snprintf((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_FROM_QTH),
					 (*ctx->current_qso).qth, (ctx->current_qrb), (ctx->current_quj));
			} else {
				(*ctx->current_qso).distance[0] = '\0';
				snprintf((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_QTH_ERR),
					 (*ctx->current_qso).qth);
			}
		} else if (qrb_qso.gridsquare[0] != '\0') {
			copy_str((ctx->current_qrb), ctx->qrb_sz, "-");
			copy_str((ctx->current_quj), ctx->quj_sz, "-");
			(*ctx->current_qso).distance[0] = '\0';
			snprintf((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_BAD_GRID),
				 qrb_qso.gridsquare);
		} else {
			copy_str((ctx->current_qrb), ctx->qrb_sz, "-");
			copy_str((ctx->current_quj), ctx->quj_sz, "-");
			(*ctx->current_qso).distance[0] = '\0';
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRB_NEED_INPUT));
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->active_field) == FLD_BAND && ((*ctx->ch) == '\n' || (*ctx->ch) == '\r' || (*ctx->ch) == KEY_ENTER || (*ctx->ch) == ' ' || ((*ctx->ch) >= '0' && (*ctx->ch) <= '9'))) {
		if ((*ctx->ch) >= '0' && (*ctx->ch) <= '9') {
			for (int b = 0; b < BAND_OPTION_COUNT; ++b) {
				if (BAND_OPTIONS[b][0] == (char)(*ctx->ch)) {
					copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), BAND_OPTIONS[b]);
					break;
				}
			}
		}
		int stat_h = (*ctx->contest).enabled ? ((LINES >= 24) ? 4 : 0)
					     : (((*ctx->station).show_stats && LINES >= 30) ? 4 : 0);
		int cluster_w = tui_side_panel_visible(&(*ctx->station), (*ctx->display_mode)) ? 14 : 0;
		int main_w = COLS - cluster_w;
		int band_row = (*ctx->contest).enabled ? (1 + stat_h + 2) : (1 + stat_h + 3);
		int band_col;
		int colon[4];
		int dxcc_w = 0;

		if ((*ctx->contest).enabled) {
			/* Contest Band-värdet följer senast ritade Band-fält. */
			band_col = tui_contest_band_value_col();
		} else {
			tui_input_form_columns(cluster_w, main_w, colon, &dxcc_w);
			band_col = colon[1];
		}
		int ret = run_band_dropdown(&(*ctx->station), &(*ctx->current_qso), (*ctx->focus_mode), (*ctx->active_field),
					    (*ctx->field_cursor_pos), &(*ctx->time_frozen), (*ctx->editing_index),
					    &(*ctx->log_list), (*ctx->selected_log_pos), &(*ctx->log_scroll_offset),
					    (ctx->active_filter), (ctx->status_msg), ctx->status_sz,
					    (ctx->current_qrb), (ctx->current_quj), band_row, band_col,
					    &(*ctx->contest), (ctx->contest_sent), (ctx->contest_rcvd));
		if (ret > 0) {
			rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), FLD_BAND,
					    (*ctx->editing_index), 1,
					    (ctx->status_msg), ctx->status_sz);
		}
		if (ret == 2) {
			(*ctx->active_field) = (*ctx->contest).enabled ? contest_step_field((*ctx->active_field), +1)
						       : (((*ctx->active_field) + 1) % QSO_FIELD_COUNT);
			(*ctx->preferred_col) = field_default_col((*ctx->active_field));
			if ((*ctx->contest).enabled && (*ctx->active_field) == FLD_RSTS) {
				(*ctx->field_cursor_pos) = (*ctx->contest_sent_cursor_after_nr);
				(*ctx->field_fresh) = 0;
			} else if ((*ctx->contest).enabled && (*ctx->active_field) == FLD_RSTR) {
				(*ctx->field_cursor_pos) = utf8_display_width((ctx->contest_rcvd));
				(*ctx->field_fresh) = 0;
			} else if ((*ctx->contest).enabled && (*ctx->active_field) == FLD_CALL) {
				(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).call);
				(*ctx->field_fresh) = 0;
			} else {
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
			}
		} else if (ret == 3) {
			(*ctx->active_field) = (*ctx->contest).enabled ? contest_step_field((*ctx->active_field), -1)
						       : (((*ctx->active_field) + QSO_FIELD_COUNT - 1) % QSO_FIELD_COUNT);
			(*ctx->preferred_col) = field_default_col((*ctx->active_field));
			if ((*ctx->contest).enabled && (*ctx->active_field) == FLD_RSTS) {
				(*ctx->field_cursor_pos) = (*ctx->contest_sent_cursor_after_nr);
				(*ctx->field_fresh) = 0;
			} else if ((*ctx->contest).enabled && (*ctx->active_field) == FLD_RSTR) {
				(*ctx->field_cursor_pos) = utf8_display_width((ctx->contest_rcvd));
				(*ctx->field_fresh) = 0;
			} else if ((*ctx->contest).enabled && (*ctx->active_field) == FLD_CALL) {
				(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).call);
				(*ctx->field_fresh) = 0;
			} else {
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
			}
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->contest).enabled) {
		return main_input_contest(ctx);
	} else if ((*ctx->ch) == '\n' || (*ctx->ch) == '\r' || (*ctx->ch) == KEY_ENTER || (*ctx->ch) == 12) {
		/* Enter loggar lokalt (och mot QRZ vid Automatisk); Ctrl+L (ch == 12) loggar lokalt + mot QRZ */
		(*ctx->band_selecting) = 0;
		/* Snabbyte av operatör via "OP <signal>" eller återställning via "OP" även i DX-läget */
		if ((*ctx->ch) != 12 && (*ctx->editing_index) < 0 && (*ctx->active_field) == FLD_CALL &&
		    (strcasecmp((*ctx->current_qso).call, "OP") == 0 ||
		     strncasecmp((*ctx->current_qso).call, "OP ", 3) == 0)) {
			char new_op[32] = "";
			if (strncasecmp((*ctx->current_qso).call, "OP ", 3) == 0) {
				copy_upper_str(new_op, sizeof(new_op), (*ctx->current_qso).call + 3);
			}
			trim_str(new_op);
			if (new_op[0] == '\0' || strcasecmp(new_op, (*ctx->station).call) == 0) {
				(*ctx->station).operator_call[0] = '\0';
			} else {
				copy_str((*ctx->station).operator_call, sizeof((*ctx->station).operator_call), new_op);
			}
			save_station_settings(CONFIG_FILE, &(*ctx->station));
			net_sync_update_local_status(station_effective_operator(&(*ctx->station)),
						     (*ctx->current_qso).band, (*ctx->current_qso).freq,
						     (*ctx->contest).enabled ? (*ctx->contest).rule.id : "");
			if ((*ctx->station).operator_call[0] == '\0') {
				snprintf((ctx->status_msg), ctx->status_sz,
					 i18n(MSG_IN_OP_RESET),
					 station_effective_operator(&(*ctx->station)));
			} else {
				snprintf((ctx->status_msg), ctx->status_sz,
					 i18n(MSG_IN_OP_CHANGED),
					 station_effective_operator(&(*ctx->station)));
			}
			(*ctx->current_qso).call[0] = '\0';
			(*ctx->current_qso).dxcc[0] = '\0';
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
			return APP_INPUT_CONTINUE;
		}
		if ((*ctx->ch) == 12 && (*ctx->station).qrz_log_enabled == QRZ_LOG_OFF) {
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_QRZ_DIRECT_OFF));
			return APP_INPUT_CONTINUE;
		}
		int was_edited = !(*ctx->field_fresh);
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), was_edited,
				    (ctx->status_msg), ctx->status_sz);
		if ((*ctx->ch) != 12 && was_edited && (*ctx->editing_index) < 0 &&
		    ((*ctx->active_field) == FLD_FREQ || (*ctx->active_field) == FLD_MODE) &&
		    (*ctx->current_qso).call[0] == '\0') {
			(*ctx->field_fresh) = 1;
			return APP_INPUT_CONTINUE;
		}
		int prev_editing_index = (*ctx->editing_index);
		size_t count_before = (*ctx->log_list).count;
		try_save_current_qso(&(*ctx->current_qso), &(*ctx->time_frozen), &(*ctx->active_field),
				     &(*ctx->field_cursor_pos), &(*ctx->editing_index),
				     &(*ctx->station), &(*ctx->log_list), (ctx->last_lookup_call), (ctx->status_msg), ctx->status_sz,
				     (ctx->current_qrb), (ctx->current_quj));
		int saved_idx = -1;
		if (prev_editing_index >= 0 && (*ctx->editing_index) < 0 && (size_t)prev_editing_index < (*ctx->log_list).count) {
			saved_idx = prev_editing_index;
			if ((*ctx->edit_from_log)) {
				(*ctx->focus_mode) = FOCUS_LOG;
				(*ctx->edit_from_log) = 0;
			}
		} else if ((*ctx->log_list).count > count_before) {
			saved_idx = (int)(*ctx->log_list).count - 1;
			(*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) = 0;
		}
		if (saved_idx >= 0 && ((*ctx->ch) == 12 || (*ctx->station).qrz_log_enabled == QRZ_LOG_AUTO)) {
			(*ctx->view).focus_mode = (*ctx->focus_mode);
			(*ctx->view).active_field = (*ctx->active_field);
			(*ctx->view).field_cursor_pos = (*ctx->field_cursor_pos);
			(*ctx->view).time_frozen = (*ctx->time_frozen);
			(*ctx->view).editing_index = (*ctx->editing_index);
			(*ctx->view).selected_log_pos = (*ctx->selected_log_pos);
			log_qso_to_qrz(saved_idx, &(*ctx->view), (ctx->status_msg), ctx->status_sz);
		}
		(*ctx->preferred_col) = field_default_col((*ctx->active_field));
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == '\t' || (*ctx->ch) == KEY_RIGHT) {
		/* Tab / Högerpil stegar till nästa inmatningsfält */
		(*ctx->band_selecting) = 0;
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), !(*ctx->field_fresh),
				    (ctx->status_msg), ctx->status_sz);
		(*ctx->active_field) = ((*ctx->active_field) + 1) % QSO_FIELD_COUNT;
		(*ctx->preferred_col) = field_default_col((*ctx->active_field));
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == KEY_BTAB || (*ctx->ch) == KEY_LEFT) {
		/* Shift-Tab / Vänsterpil stegar till föregående fält */
		(*ctx->band_selecting) = 0;
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), !(*ctx->field_fresh),
				    (ctx->status_msg), ctx->status_sz);
		(*ctx->active_field) = ((*ctx->active_field) + QSO_FIELD_COUNT - 1) % QSO_FIELD_COUNT;
		(*ctx->preferred_col) = field_default_col((*ctx->active_field));
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == KEY_DOWN) {
		/* Pil ned går till fältet rakt under, eller till QSO-listan från nedersta raden */
		(*ctx->band_selecting) = 0;
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), !(*ctx->field_fresh),
				    (ctx->status_msg), ctx->status_sz);
		if (field_row_index((*ctx->active_field)) == 3 &&
		    enter_log_focus_from_input(&(*ctx->log_list), &(*ctx->station), &(*ctx->current_qso),
					       (ctx->search_filter), (*ctx->contest).enabled,
					       &(*ctx->focus_mode), &(*ctx->selected_log_pos),
					       &(*ctx->log_scroll_offset),
					       (ctx->status_msg), ctx->status_sz)) {
			return APP_INPUT_CONTINUE;
		}
		(*ctx->preferred_col) = field_default_col((*ctx->active_field));
		(*ctx->active_field) = step_field_vertical((*ctx->active_field), +1, (*ctx->preferred_col));
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == KEY_UP) {
		/* Pil upp går till fältet rakt ovanför */
		(*ctx->band_selecting) = 0;
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), !(*ctx->field_fresh),
				    (ctx->status_msg), ctx->status_sz);
		(*ctx->preferred_col) = field_default_col((*ctx->active_field));
		(*ctx->active_field) = step_field_vertical((*ctx->active_field), -1, (*ctx->preferred_col));
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == KEY_HOME || (*ctx->ch) == KEY_SHOME || (*ctx->ch) == KEY_A1 || (*ctx->ch) == KEY_CTRL_HOME) {
		/* Home: hoppa till Signal (FLD_CALL) */
		(*ctx->band_selecting) = 0;
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), !(*ctx->field_fresh),
				    (ctx->status_msg), ctx->status_sz);
		(*ctx->active_field) = FLD_CALL;
		(*ctx->preferred_col) = 0;
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == KEY_END || (*ctx->ch) == KEY_SEND || (*ctx->ch) == KEY_LL || (*ctx->ch) == KEY_C1 || (*ctx->ch) == KEY_CTRL_END) {
		/* End: hoppa till Not (FLD_COMM) */
		(*ctx->band_selecting) = 0;
		apply_dx_field_leave(ctx);
		rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
				    (*ctx->editing_index), !(*ctx->field_fresh),
				    (ctx->status_msg), ctx->status_sz);
		(*ctx->active_field) = FLD_COMM;
		(*ctx->preferred_col) = 4;
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	} else if ((*ctx->ch) == KEY_PPAGE) {
		/* PgUp: bläddra loggraderna uppåt */
		const char *cur_filter = get_effective_log_filter((ctx->search_filter), &(*ctx->station),
								  &(*ctx->current_qso),
								  (*ctx->contest).enabled);
		int max_entries = (int)(*ctx->log_list).count > 0 ? (int)(*ctx->log_list).count : 1;
		int *tmp_f = malloc((size_t)max_entries * sizeof(int));
		int max_f = tmp_f ? build_filtered_indices(&(*ctx->log_list), cur_filter, tmp_f, max_entries) : 0;
		int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);

		if (tmp_f) free(tmp_f);
		if (max_f <= 0) {
			(*ctx->selected_log_pos) = 0;
		} else if ((*ctx->selected_log_pos) >= max_f) {
			(*ctx->selected_log_pos) = max_f - 1;
		}
		(*ctx->log_scroll_offset) -= avail;
		if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
		(*ctx->selected_log_pos) -= avail;
		if ((*ctx->selected_log_pos) < 0) (*ctx->selected_log_pos) = 0;
	} else if ((*ctx->ch) == KEY_NPAGE) {
		/* PgDown: bläddra loggraderna nedåt */
		const char *cur_filter = get_effective_log_filter((ctx->search_filter), &(*ctx->station), &(*ctx->current_qso), (*ctx->contest).enabled);
		int max_entries = (int)(*ctx->log_list).count > 0 ? (int)(*ctx->log_list).count : 1;
		int *tmp_f = malloc((size_t)max_entries * sizeof(int));
		int max_f = tmp_f ? build_filtered_indices(&(*ctx->log_list), cur_filter, tmp_f, max_entries) : 0;
		if (tmp_f) free(tmp_f);

		int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);
		if (max_f <= 0) {
			(*ctx->selected_log_pos) = 0;
		} else if ((*ctx->selected_log_pos) >= max_f) {
			(*ctx->selected_log_pos) = max_f - 1;
		}
		(*ctx->log_scroll_offset) += avail;
		if ((*ctx->log_scroll_offset) + avail > max_f) {
			(*ctx->log_scroll_offset) = max_f - avail;
			if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
		}
		(*ctx->selected_log_pos) += avail;
		if ((*ctx->selected_log_pos) >= max_f) (*ctx->selected_log_pos) = max_f > 0 ? max_f - 1 : 0;
	} else if ((*ctx->active_field) != FLD_BAND && ((*ctx->ch) == KEY_BACKSPACE || (*ctx->ch) == 127 || (*ctx->ch) == '\b')) {
		size_t max_len = 0;
		char *field_ptr = get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), &max_len);
		if (field_ptr != NULL) {
			(*ctx->field_fresh) = 0;
			utf8_backspace_at(field_ptr, &(*ctx->field_cursor_pos));
			update_qso_derived_after_removal(&(*ctx->current_qso), (*ctx->active_field), &(*ctx->station),
							 (ctx->last_lookup_call),
							 (ctx->current_qrb), ctx->qrb_sz,
							 (ctx->current_quj), ctx->quj_sz, 0);
		}
	} else if ((*ctx->active_field) != FLD_BAND && (*ctx->ch) == KEY_DC) {
		/* Trycka DEL i ett inmatningsfält ska rensa hela fältet */
		size_t max_len = 0;
		char *field_ptr = get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), &max_len);
		if (field_ptr != NULL) {
			field_ptr[0] = '\0';
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 0;
			update_qso_derived_after_removal(&(*ctx->current_qso), (*ctx->active_field), &(*ctx->station),
							 (ctx->last_lookup_call),
							 (ctx->current_qrb), ctx->qrb_sz,
							 (ctx->current_quj), ctx->quj_sz, 1);
		}
	} else if ((*ctx->active_field) != FLD_BAND && (ctx->input_res) == OK && (ctx->wch) >= 32 && (ctx->wch) != 127) {
		/* Frys datum och tid när användaren börjar mata in i ett fält (eller redigerar datum/tid manuellt) */
		if ((*ctx->time_frozen) == 0 || (*ctx->active_field) == FLD_DATE || (*ctx->active_field) == FLD_TIME) {
			if ((*ctx->time_frozen) <= 0) {
				get_utc_strings((*ctx->current_qso).date, sizeof((*ctx->current_qso).date),
						(*ctx->current_qso).time_utc, sizeof((*ctx->current_qso).time_utc),
						NULL, 0);
				(*ctx->time_frozen) = 1;
				copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_TIME_LOCKED));
			}
		}

		size_t max_len = 0;
		char *field_ptr = get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), &max_len);
		if (field_ptr != NULL) {
			/* När man börjar skriva i ett fält ska fältet rensas innan första bokstaven visas */
			if ((*ctx->field_fresh)) {
				field_ptr[0] = '\0';
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 0;
				if ((*ctx->active_field) == FLD_CALL) {
					(ctx->last_lookup_call)[0] = '\0';
					(*ctx->current_qso).dxcc[0] = '\0';
				}
			}

			if ((*ctx->active_field) == FLD_CALL || (*ctx->active_field) == FLD_MODE || (*ctx->active_field) == FLD_GRID) {
				(ctx->wch) = towupper((ctx->wch));
			}

			char u8[8];
			size_t u8_len = utf8_encode_wchar((wchar_t)(ctx->wch), u8, sizeof(u8));
			utf8_insert_char_at(field_ptr, max_len, &(*ctx->field_cursor_pos), u8, u8_len);

			if ((*ctx->active_field) == FLD_CALL) {
				(ctx->last_lookup_call)[0] = '\0';
				lookup_dxcc((*ctx->current_qso).call, (*ctx->current_qso).dxcc, sizeof((*ctx->current_qso).dxcc));
			}
			if ((*ctx->active_field) == FLD_FREQ) {
				resolve_band_from_freq((*ctx->current_qso).freq, (*ctx->current_qso).band, sizeof((*ctx->current_qso).band));
			}
			if ((*ctx->active_field) == FLD_GRID) {
				if (is_valid_locator((*ctx->current_qso).gridsquare) == 6) {
					compute_qrb_quj_str(&(*ctx->station), &(*ctx->current_qso), (ctx->current_qrb), ctx->qrb_sz, (ctx->current_quj), ctx->quj_sz);
				}
			}
		}
	}
	return APP_INPUT_CONTINUE;
}
