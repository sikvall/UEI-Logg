/**
 * @file main_input_mouse.c
 * @brief Mushantering på huvudskärmen (klick, hjul, dubbelklick).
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
 * @brief Hanterar musklick, mushjul och dubbelklick på huvudskärmen.
 * @param ctx Loop-tillstånd som hanteraren läser och skriver.
 * @return APP_INPUT_CONTINUE, APP_INPUT_NEXT eller APP_INPUT_BREAK.
 */
AppInputAction main_input_mouse(AppLoopCtx *ctx)
{
	/* MUSHANTERING PÅ HUVUDSKÄRMEN */
	if ((*ctx->ch) == KEY_MOUSE) {
		MEVENT mev;
		if (getmouse(&mev) != OK) {
			return APP_INPUT_CONTINUE;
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
		if ((*ctx->display_mode)) {
			if (wheel_dir != 0 && (*ctx->log_list).count > 0) {
				int max_e = (int)(*ctx->log_list).count;
				int *tmp_f = malloc((size_t)max_e * sizeof(int));
				int f_cnt = tmp_f ? build_filtered_indices(&(*ctx->log_list), (ctx->active_filter), tmp_f, max_e) : 0;
				free(tmp_f);
				if (f_cnt > 0) {
					int avail = get_avail_log_rows_display(&(*ctx->station), (*ctx->contest).enabled);
					(*ctx->log_scroll_offset) += wheel_dir * 3;
					if ((*ctx->log_scroll_offset) + avail > f_cnt) (*ctx->log_scroll_offset) = f_cnt - avail;
					if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
				}
				return APP_INPUT_CONTINUE;
			}
			if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
				if (hit.kind == HIT_FKEY && hit.index != ERR) {
					(*ctx->ch) = hit.index;
				} else if (hit.kind == HIT_LAN_INDICATOR) {
					run_net_sync_status_modal(&(*ctx->station));
					return APP_INPUT_CONTINUE;
				} else {
					return APP_INPUT_CONTINUE;
				}
			} else {
				return APP_INPUT_CONTINUE;
			}
		} else if (wheel_dir != 0) {
			if (hit.kind == HIT_CLUSTER_SPOT || hit.kind == HIT_CLUSTER_BOX ||
			    hit.kind == HIT_CLUSTER_TITLE) {
				DxSpot cspots[MAX_CLUSTER_SPOTS];
				int ccnt = 0;
				dxcluster_get_spots(cspots, MAX_CLUSTER_SPOTS,
						    (*ctx->station).cluster_band_filter ? (*ctx->current_qso).band : NULL,
						    &ccnt);
				(*ctx->selected_cluster_pos) += wheel_dir * 2;
				if ((*ctx->selected_cluster_pos) < 0) (*ctx->selected_cluster_pos) = 0;
				if ((*ctx->selected_cluster_pos) >= ccnt) (*ctx->selected_cluster_pos) = (ccnt > 0) ? ccnt - 1 : 0;
				(*ctx->cluster_scroll_offset) += wheel_dir * 2;
				if ((*ctx->cluster_scroll_offset) < 0) (*ctx->cluster_scroll_offset) = 0;
				if (ccnt > 0 && (*ctx->cluster_scroll_offset) >= ccnt) (*ctx->cluster_scroll_offset) = ccnt - 1;
			} else if ((*ctx->log_list).count > 0) {
				int max_e = (int)(*ctx->log_list).count;
				int *tmp_f = malloc((size_t)max_e * sizeof(int));
				int f_cnt = tmp_f ? build_filtered_indices(&(*ctx->log_list), (ctx->active_filter), tmp_f, max_e) : 0;
				free(tmp_f);
				if (f_cnt > 0) {
					(*ctx->selected_log_pos) += wheel_dir * 3;
					if ((*ctx->selected_log_pos) < 0) (*ctx->selected_log_pos) = 0;
					if ((*ctx->selected_log_pos) >= f_cnt) (*ctx->selected_log_pos) = f_cnt - 1;
					int avail = get_avail_log_rows(&(*ctx->station), (*ctx->contest).enabled);
					(*ctx->log_scroll_offset) += wheel_dir * 3;
					if ((*ctx->log_scroll_offset) + avail > f_cnt) (*ctx->log_scroll_offset) = f_cnt - avail;
					if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
				}
			}
			return APP_INPUT_CONTINUE;
		}

		/* Högerklick på en loggrad: toggla mellan Ny (✗) och Hanterad (✓) */
		if ((mev.bstate & (BUTTON3_CLICKED | BUTTON3_PRESSED)) &&
		    hit.kind == HIT_LOG_ROW && hit.index >= 0) {
			(*ctx->focus_mode) = FOCUS_LOG;
			(*ctx->selected_log_pos) = hit.index;
			(*ctx->ch) = KEY_F(5);
		} else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
			if (hit.kind != HIT_LOG_ROW) {
				tui_reset_double_click(&(*ctx->log_dbl));
			}
			if (hit.kind == HIT_FKEY && hit.index != ERR) {
				(*ctx->ch) = hit.index;
			} else if (hit.kind == HIT_CAT_INDICATOR) {
				if (!rig_cat_has_hamlib()) {
					copy_str((ctx->status_msg), ctx->status_sz,
						 "Hamlib saknas på systemet (installera libhamlib4t64 / hamlib).");
				} else {
					run_rig_settings_editor(&(*ctx->station), (ctx->status_msg), ctx->status_sz);
					tui_apply_color_theme((*ctx->station).theme);
				}
				return APP_INPUT_CONTINUE;
			} else if (hit.kind == HIT_CLU_INDICATOR) {
				(*ctx->ch) = KEY_F(1);
			} else if (hit.kind == HIT_LAN_INDICATOR) {
				run_net_sync_status_modal(&(*ctx->station));
				return APP_INPUT_CONTINUE;
			} else if (hit.kind == HIT_OP_INDICATOR) {
				if (run_operator_switch_modal(&(*ctx->station), &(*ctx->log_list), (ctx->status_msg), ctx->status_sz)) {
					save_station_settings(CONFIG_FILE, &(*ctx->station));
					net_sync_update_local_status(station_effective_operator(&(*ctx->station)),
								     (*ctx->current_qso).band, (*ctx->current_qso).freq,
								     (*ctx->contest).enabled ? (*ctx->contest).rule.id : "");
				}
				return APP_INPUT_CONTINUE;
			} else if (hit.kind == HIT_CLOCK_BADGE) {
				(*ctx->focus_mode) = FOCUS_INPUT;
				(*ctx->ch) = KEY_F(2);
			} else if (hit.kind == HIT_CLUSTER_TITLE) {
				(*ctx->ch) = 2; /* Ctrl+B: toggla bandfilter */
			} else if (hit.kind == HIT_CLUSTER_SPOT && hit.index >= 0) {
				if ((*ctx->editing_index) >= 0 || (*ctx->time_frozen) > 0) {
					copy_str((ctx->status_msg), ctx->status_sz,
						 "Pågående QSO påbörjat – tryck Esc för att rensa innan ny klusterspot väljs.");
					return APP_INPUT_CONTINUE;
				}
				/* Enkelklick i DX-klustret väljer spot direkt och QSY:ar radion */
				(*ctx->prev_focus_mode) = (*ctx->focus_mode);
				(*ctx->focus_mode) = FOCUS_CLUSTER;
				(*ctx->selected_cluster_pos) = hit.index;
				(*ctx->ch) = '\n';
			} else if (hit.kind == HIT_CLUSTER_BOX) {
				if ((*ctx->focus_mode) != FOCUS_CLUSTER) {
					(*ctx->prev_focus_mode) = (*ctx->focus_mode);
					(*ctx->focus_mode) = FOCUS_CLUSTER;
				}
				return APP_INPUT_CONTINUE;
			} else if (hit.kind == HIT_INPUT_FIELD &&
				   hit.index >= 0 && hit.index < QSO_FIELD_COUNT) {
				if ((*ctx->focus_mode) == FOCUS_INPUT && (*ctx->active_field) != hit.index) {
					if ((*ctx->contest).enabled) {
						int old_sent_w = utf8_display_width((ctx->contest_sent));
						contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
									      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
									      (ctx->contest_sent), ctx->sent_sz,
									      (ctx->contest_rcvd), ctx->rcvd_sz,
									      (ctx->status_msg), ctx->status_sz);
						int new_sent_w = utf8_display_width((ctx->contest_sent));
						(*ctx->contest_sent_cursor_after_nr) += (new_sent_w - old_sent_w);
						if ((*ctx->contest_sent_cursor_after_nr) < 0) (*ctx->contest_sent_cursor_after_nr) = 0;
						if ((*ctx->contest_sent_cursor_after_nr) > new_sent_w) (*ctx->contest_sent_cursor_after_nr) = new_sent_w;
					} else {
						apply_field_defaults_on_leave(&(*ctx->current_qso), (*ctx->active_field), &(*ctx->log_list), &(*ctx->station),
									      (ctx->last_lookup_call), ctx->lookup_sz,
									      (ctx->status_msg), ctx->status_sz,
									      (ctx->current_qrb), ctx->qrb_sz,
									      (ctx->current_quj), ctx->quj_sz);
						rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), (*ctx->active_field),
								    (*ctx->editing_index), !(*ctx->field_fresh),
								    (ctx->status_msg), ctx->status_sz);
					}
				}
				(*ctx->focus_mode) = FOCUS_INPUT;
				(*ctx->active_field) = hit.index;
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
				if ((*ctx->active_field) == FLD_BAND) {
					(*ctx->ch) = '\n';
				} else {
					return APP_INPUT_CONTINUE;
				}
			} else if (hit.kind == HIT_INPUT_BOX) {
				(*ctx->focus_mode) = FOCUS_INPUT;
				return APP_INPUT_CONTINUE;
			} else if (hit.kind == HIT_LOG_ROW && hit.index >= 0) {
				(*ctx->focus_mode) = FOCUS_LOG;
				(*ctx->selected_log_pos) = hit.index;
				if ((mev.bstate & BUTTON1_DOUBLE_CLICKED) ||
				    tui_check_double_click(&(*ctx->log_dbl), hit.index, tui_now_ms())) {
					(*ctx->ch) = '\n';
				} else {
					return APP_INPUT_CONTINUE;
				}
			} else if (hit.kind == HIT_LOG_BOX) {
				if ((*ctx->log_list).count > 0) {
					(*ctx->focus_mode) = FOCUS_LOG;
				}
				return APP_INPUT_CONTINUE;
			} else {
				return APP_INPUT_CONTINUE;
			}
		} else {
			return APP_INPUT_CONTINUE;
		}
	}
	return APP_INPUT_NEXT;
}
