/**
 * @file main_input_cluster.c
 * @brief Tangenthantering när fokus ligger i DX-klustret.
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
 * @brief Hanterar tangenter när fokus ligger i DX-klustret.
 * @param ctx Loop-tillstånd som hanteraren läser och skriver.
 * @return APP_INPUT_CONTINUE, APP_INPUT_NEXT eller APP_INPUT_BREAK.
 */
AppInputAction main_input_cluster(AppLoopCtx *ctx)
{
	/* FOKUS I KLUSTERRUTAN (FOCUS_CLUSTER) */
	if ((*ctx->focus_mode) == FOCUS_CLUSTER) {
		DxSpot cspots[MAX_CLUSTER_SPOTS];
		int cspot_cnt = 0;
		tui_side_panel_get_spots(&(*ctx->station), &(*ctx->current_qso), &(*ctx->log_list),
					 (*ctx->contest).enabled,
					 cspots, MAX_CLUSTER_SPOTS, &cspot_cnt);

		if (cspot_cnt <= 0) {
			(*ctx->selected_cluster_pos) = 0;
		} else {
			if ((*ctx->selected_cluster_pos) < 0)
				(*ctx->selected_cluster_pos) = 0;
			if ((*ctx->selected_cluster_pos) >= cspot_cnt)
				(*ctx->selected_cluster_pos) = cspot_cnt - 1;
		}

		if ((*ctx->ch) == KEY_UP || (*ctx->ch) == 'k' || (*ctx->ch) == 'K') {
			if ((*ctx->selected_cluster_pos) > 0) {
				(*ctx->selected_cluster_pos)--;
			}
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_DOWN || (*ctx->ch) == 'j' || (*ctx->ch) == 'J') {
			if ((*ctx->selected_cluster_pos) + 1 < cspot_cnt) {
				(*ctx->selected_cluster_pos)++;
			}
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_PPAGE) {
			(*ctx->selected_cluster_pos) -= 5;
			if ((*ctx->selected_cluster_pos) < 0) (*ctx->selected_cluster_pos) = 0;
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_NPAGE) {
			(*ctx->selected_cluster_pos) += 5;
			if ((*ctx->selected_cluster_pos) >= cspot_cnt) (*ctx->selected_cluster_pos) = (cspot_cnt > 0) ? cspot_cnt - 1 : 0;
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_HOME || (*ctx->ch) == KEY_SHOME || (*ctx->ch) == KEY_CTRL_HOME) {
			(*ctx->selected_cluster_pos) = 0;
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_END || (*ctx->ch) == KEY_SEND || (*ctx->ch) == KEY_CTRL_END) {
			(*ctx->selected_cluster_pos) = (cspot_cnt > 0) ? cspot_cnt - 1 : 0;
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == '\n' || (*ctx->ch) == '\r' || (*ctx->ch) == KEY_ENTER) {
			if ((*ctx->editing_index) >= 0 || (*ctx->time_frozen) > 0) {
				copy_str((ctx->status_msg), ctx->status_sz,
					 i18n(MSG_IN_CLU_QSO_IN_PROGRESS));
				return APP_INPUT_CONTINUE;
			}
			if (cspot_cnt > 0 && (*ctx->selected_cluster_pos) >= 0 && (*ctx->selected_cluster_pos) < cspot_cnt) {
				DxSpot *chosen = &cspots[(*ctx->selected_cluster_pos)];

				/* Rensa ev. tidigare överförd spots fält så nästa spot visas helt rent */
				(*ctx->current_qso).name[0] = '\0';
				(*ctx->current_qso).qth[0] = '\0';
				(*ctx->current_qso).gridsquare[0] = '\0';
				(*ctx->current_qso).dxcc[0] = '\0';
				(*ctx->current_qso).comment[0] = '\0';
				(*ctx->current_qso).distance[0] = '\0';
				(*ctx->current_qso).rst_sent[0] = '\0';
				(*ctx->current_qso).rst_rcvd[0] = '\0';
				(ctx->last_lookup_call)[0] = '\0';
				copy_str((ctx->current_qrb), ctx->qrb_sz, "-");
				copy_str((ctx->current_quj), ctx->quj_sz, "-");

				copy_str((*ctx->current_qso).call, sizeof((*ctx->current_qso).call), chosen->call);
				trim_str((*ctx->current_qso).call);
				to_upper_str((*ctx->current_qso).call);

				/* Frekvens i MHz avrundad till exakt 3 decimaler (MMMM.KKK) */
				double mhz = chosen->freq_khz / 1000.0;
				rig_cat_format_freq_mmmm_kkk(chosen->freq_khz * 1000.0,
							     (*ctx->current_qso).freq, sizeof((*ctx->current_qso).freq));

				/* Amatörband från spot eller gissat */
				if (chosen->band[0] != '\0') {
					copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), chosen->band);
				} else {
					const char *gb = guess_band_from_mhz(mhz);
					if (gb) copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), gb);
				}

				/* Slå upp DXCC och eventuellt tidigare information (pausa QRZ i Contest Mode) */
				lookup_dxcc((*ctx->current_qso).call, (*ctx->current_qso).dxcc, sizeof((*ctx->current_qso).dxcc));
				if (!(*ctx->contest).enabled) {
					maybe_lookup_call_details(&(*ctx->current_qso), &(*ctx->log_list), &(*ctx->station), (ctx->last_lookup_call), ctx->lookup_sz, (ctx->status_msg), ctx->status_sz);
				}

				/* Beräkna QRB och QUJ om lokator finns */
				compute_qrb_quj_str(&(*ctx->station), &(*ctx->current_qso), (ctx->current_qrb), ctx->qrb_sz, (ctx->current_quj), ctx->quj_sz);

				/* Styr radion (QSY) om CAT är ansluten; mode följer spot_auto_mode. */
				int did_qsy = 0;
				if ((*ctx->station).rig.enabled && (*ctx->station).rig.qsy_on_spot &&
				    rig_cat_is_connected()) {
					const char *qsy_mode = NULL;
					char rig_mode[16] = "";
					char log_mode[16] = "";
					int auto_mode = (*ctx->station).rig.spot_auto_mode;

					if (auto_mode == 1 || auto_mode == 2) {
						if (rig_cat_infer_spot_rig_mode(mhz, chosen->comment,
										auto_mode == 2,
										rig_mode, sizeof(rig_mode),
										log_mode, sizeof(log_mode))) {
							qsy_mode = rig_mode;
							if (log_mode[0] != '\0') {
								copy_str((*ctx->current_qso).mode,
									 sizeof((*ctx->current_qso).mode),
									 log_mode);
							}
						}
					}
					rig_form_issue_qsy(chosen->freq_khz * 1000.0, qsy_mode);
					did_qsy = 1;
				}

				/* Återgå till inmatningsrutan: i Contest Mode direkt till Mott (med Auto-fill), i DX-mode till RST T */
				(*ctx->focus_mode) = FOCUS_INPUT;
				if ((*ctx->contest).enabled) {
					(ctx->contest_rcvd)[0] = '\0';
					contest_autofill(&(*ctx->contest).rule, &(*ctx->log_list), (*ctx->current_qso).call,
							 (*ctx->current_qso).mode, (ctx->contest_rcvd), ctx->rcvd_sz);
					(*ctx->active_field) = FLD_RSTR;
					(*ctx->field_cursor_pos) = utf8_display_width((ctx->contest_rcvd));
					(*ctx->field_fresh) = 0;
				} else {
					(*ctx->active_field) = FLD_RSTS;
					(*ctx->field_cursor_pos) = 0;
					(*ctx->field_fresh) = 1;
				}

				if (did_qsy) {
					snprintf((ctx->status_msg), ctx->status_sz,
						 i18n(MSG_IN_CLU_QSY_SPOT),
						 chosen->call, chosen->freq_khz);
				} else {
					snprintf((ctx->status_msg), ctx->status_sz,
						 i18n(MSG_IN_CLU_SEL_SPOT),
						 chosen->call, chosen->freq_khz);
				}
			}
			return APP_INPUT_CONTINUE;
		}
		return APP_INPUT_CONTINUE;
	}
	return APP_INPUT_NEXT;
}
