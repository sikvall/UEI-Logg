/**
 * @file main_input_global.c
 * @brief Globala funktionstangenter och visningslägets tangentbord.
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
 * @brief Initierar Display Mode-highlights från QSO som loggats inom senaste minuten.
 */
void seed_display_highlights_from_log(DisplayHighlightTracker *tr, const QSOList *list)
{
	if (!tr || !list || list->count == 0) return;
	int64_t now_epoch = utc_epoch_ms();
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
 * @brief Hanterar globala funktionstangenter och visningslägets tangenter.
 * @param ctx Loop-tillstånd som hanteraren läser och skriver.
 * @return APP_INPUT_CONTINUE, APP_INPUT_NEXT eller APP_INPUT_BREAK.
 */
AppInputAction main_input_global(AppLoopCtx *ctx)
{
	/* GLOBALA FUNKTIONSTANGENTER */
	if ((*ctx->ch) == 22) {
		/* Ctrl+V (^V): Växla skrivskyddat Display Mode (visningsläge för LAN-skärm) */
		(*ctx->band_selecting) = 0;
		(*ctx->display_mode) = !(*ctx->display_mode);
		if ((*ctx->display_mode)) {
			if ((*ctx->contest_reserved_nr) > 0) {
				net_sync_release_serial((*ctx->contest_reserved_nr));
				(*ctx->contest_reserved_nr) = 0;
			}
			if ((*ctx->station).show_cluster) {
				dxcluster_stop();
			}
			if ((*ctx->station).rig.enabled) {
				rig_cat_stop();
			}
			net_sync_update_local_status("", "", "", "");
			(*ctx->focus_mode) = FOCUS_INPUT;
			(*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) = 0;
			seed_display_highlights_from_log(&(*ctx->display_hl), &(*ctx->log_list));
		} else {
			if ((*ctx->display_auto_contest)) {
				(*ctx->display_auto_contest) = 0;
				contest_state_load_from_db(&(*ctx->contest), &(*ctx->log_list));
			}
			(*ctx->focus_mode) = FOCUS_INPUT;
			(*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) = 0;
			/* Telnet startas av sync_cluster_session när den här noden ska äga sessionen. */
			if ((*ctx->station).rig.enabled && rig_cat_has_hamlib() && !rig_cat_is_connected()) {
				rig_cat_start(&(*ctx->station).rig);
			}
			net_sync_update_local_status(station_effective_operator(&(*ctx->station)),
						     (*ctx->current_qso).band, (*ctx->current_qso).freq,
						     (*ctx->contest).enabled ? (*ctx->contest).rule.id : "");
			copy_str((ctx->status_msg), ctx->status_sz,
				 "Åter i normalt loggläge (Ctrl+V för visningsläge).");
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == 7) {
		/* Ctrl+G: ringläge. Globalt, även i Display Mode och Contest. */
		(*ctx->band_selecting) = 0;
		if (ring_mode_is_on()) {
			ring_mode_clear();
			copy_str((ctx->status_msg), ctx->status_sz,
				 "Ringläge av: hela loggen visas.");
		} else {
			int n = ring_mode_arm(&(*ctx->log_list));
			if (n < 0) {
				copy_str((ctx->status_msg), ctx->status_sz,
					 "Fel: kunde inte slå på ringläget.");
			} else if (n == 0) {
				copy_str((ctx->status_msg), ctx->status_sz,
					 "Ringläge på: inga tidigare hanterade QSO att dölja. Ctrl+G visar hela loggen.");
			} else {
				snprintf((ctx->status_msg), ctx->status_sz,
					 "Ringläge på: %d tidigare hanterade QSO dolda. Ctrl+G visar hela loggen.",
					 n);
			}
		}
		(*ctx->selected_log_pos) = 0;
		(*ctx->log_scroll_offset) = 0;
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == 5) {
		/* Ctrl+E: växla automatisk loggfiltrering efter inmatad signal (samma som F12). */
		(*ctx->band_selecting) = 0;
		(*ctx->station).filter_log = !(*ctx->station).filter_log;
		save_station_settings(CONFIG_FILE, &(*ctx->station));
		snprintf((ctx->status_msg), ctx->status_sz, "Filtrera logg: %s",
			 (*ctx->station).filter_log ? "PÅ" : "AV");
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->display_mode)) {
		/* Skrivskyddat visningsläge: endast bläddring, sökning, noter, statistik, hjälp, F12 & avslut */
		if ((*ctx->ch) == 27) {
			if ((ctx->search_filter)[0] != '\0') {
				(ctx->search_filter)[0] = '\0';
				(*ctx->log_scroll_offset) = 0;
			}
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_F(3) || (*ctx->ch) == 6) {
			run_search_bar(&(*ctx->station), (ctx->search_filter), ctx->search_sz);
			(*ctx->log_scroll_offset) = 0;
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_F(6)) {
			(*ctx->station).show_notes = !(*ctx->station).show_notes;
			save_station_settings(CONFIG_FILE, &(*ctx->station));
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == 1) {
			show_statistics_view(&(*ctx->log_list), &(*ctx->station));
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_F(9)) {
			run_help_modal(&(*ctx->station));
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_F(10) || (*ctx->ch) == 17) {
			return APP_INPUT_BREAK;
		} else if ((*ctx->ch) == KEY_F(12)) {
			char db_before[128];
			copy_str(db_before, sizeof(db_before), (*ctx->station).db_name);
			run_settings_modal(&(*ctx->station), &(*ctx->current_qso), &(*ctx->editing_index), &(*ctx->log_list),
					   &(*ctx->selected_log_pos), &(*ctx->log_scroll_offset),
					   (ctx->status_msg), ctx->status_sz);
			ring_note_db_switch(db_before, (*ctx->station).db_name, (ctx->status_msg), ctx->status_sz,
					    &(*ctx->selected_log_pos), &(*ctx->log_scroll_offset));
			(*ctx->display_auto_contest) = 0;
			contest_state_load_from_db(&(*ctx->contest), &(*ctx->log_list));
			if ((*ctx->station).net_sync.enabled) {
				StationSettings ns_st = (*ctx->station);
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
			return APP_INPUT_CONTINUE;
		} else if ((*ctx->ch) == KEY_UP || (*ctx->ch) == KEY_DOWN || (*ctx->ch) == KEY_PPAGE || (*ctx->ch) == KEY_NPAGE ||
			   (*ctx->ch) == KEY_HOME || (*ctx->ch) == KEY_SHOME || (*ctx->ch) == KEY_A1 || (*ctx->ch) == KEY_CTRL_HOME ||
			   (*ctx->ch) == KEY_END  || (*ctx->ch) == KEY_SEND  || (*ctx->ch) == KEY_LL || (*ctx->ch) == KEY_C1 || (*ctx->ch) == KEY_CTRL_END) {
			int max_f = (int)(*ctx->log_list).count > 0 ? (int)(*ctx->log_list).count : 1;
			int *f_idx = malloc((size_t)max_f * sizeof(int));
			int f_cnt = f_idx ? build_filtered_indices(&(*ctx->log_list), (ctx->active_filter), f_idx, max_f) : 0;
			int avail = get_avail_log_rows_display(&(*ctx->station), (*ctx->contest).enabled);
			if (f_cnt > 0) {
				if ((*ctx->ch) == KEY_UP) {
					if ((*ctx->log_scroll_offset) > 0) (*ctx->log_scroll_offset)--;
				} else if ((*ctx->ch) == KEY_DOWN) {
					if ((*ctx->log_scroll_offset) + 1 < f_cnt) (*ctx->log_scroll_offset)++;
				} else if ((*ctx->ch) == KEY_PPAGE) {
					(*ctx->log_scroll_offset) -= avail;
					if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
				} else if ((*ctx->ch) == KEY_NPAGE) {
					(*ctx->log_scroll_offset) += avail;
					if ((*ctx->log_scroll_offset) + avail > f_cnt) (*ctx->log_scroll_offset) = f_cnt - avail;
					if ((*ctx->log_scroll_offset) < 0) (*ctx->log_scroll_offset) = 0;
				} else if ((*ctx->ch) == KEY_HOME || (*ctx->ch) == KEY_SHOME || (*ctx->ch) == KEY_A1 || (*ctx->ch) == KEY_CTRL_HOME) {
					(*ctx->log_scroll_offset) = 0;
				} else {
					int max_off = f_cnt - avail;
					(*ctx->log_scroll_offset) = (max_off > 0) ? max_off : 0;
				}
			}
			free(f_idx);
			return APP_INPUT_CONTINUE;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == 27) {
		if ((*ctx->focus_mode) == FOCUS_CLUSTER) {
			(*ctx->focus_mode) = (*ctx->prev_focus_mode);
			copy_str((ctx->status_msg), ctx->status_sz,
				 ((*ctx->focus_mode) == FOCUS_LOG) ? "Tillbaka till loggraderna." : "Tillbaka till inmatningsfälten.");
			return APP_INPUT_CONTINUE;
		}
		/* ESC: Återställ sökning om aktiv, annars lämna loggläge eller rensa formulär */
		if ((ctx->search_filter)[0] != '\0') {
			(ctx->search_filter)[0] = '\0';
			(*ctx->selected_log_pos) = 0;
			(*ctx->log_scroll_offset) = 0;
			copy_str((ctx->status_msg), ctx->status_sz,
				 ring_mode_is_on() ? "Sökning återställd."
					   : "Sökning återställd – hela loggen visas.");
			return APP_INPUT_CONTINUE;
		}
		if ((*ctx->focus_mode) == FOCUS_LOG) {
			(*ctx->focus_mode) = FOCUS_INPUT;
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
			copy_str((ctx->status_msg), ctx->status_sz, "Åter i inmatningsfälten.");
			return APP_INPUT_CONTINUE;
		}
		(*ctx->focus_mode) = FOCUS_INPUT;
		(*ctx->band_selecting) = 0;
		(*ctx->edit_from_log) = 0;
		reset_qso_form(&(*ctx->current_qso), &(*ctx->station), &(*ctx->time_frozen), &(*ctx->active_field), &(*ctx->field_cursor_pos), &(*ctx->editing_index), (ctx->last_lookup_call), (ctx->current_qrb), (ctx->current_quj));
		if ((*ctx->contest).enabled) {
			contest_prepare_new_entry(&(*ctx->contest), &(*ctx->station), &(*ctx->log_list), &(*ctx->current_qso),
						  (ctx->contest_sent), ctx->sent_sz,
						  (ctx->contest_rcvd), ctx->rcvd_sz,
						  &(*ctx->contest_sent_cursor_after_nr));
		}
		(*ctx->field_fresh) = 1;
		(*ctx->preferred_col) = 0;
		copy_str((ctx->status_msg), ctx->status_sz, "Formulär rensat – UTC-klockan tickar igen.");
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(3) || (*ctx->ch) == 6) {
		/* F3 eller Ctrl+F: Sök i logglistan */
		(*ctx->band_selecting) = 0;
		int confirmed = run_search_bar(&(*ctx->station), (ctx->search_filter), ctx->search_sz);
		(*ctx->selected_log_pos) = 0;
		(*ctx->log_scroll_offset) = 0;
		if (confirmed) {
			if ((ctx->search_filter)[0] != '\0') {
				int max_f = (int)(*ctx->log_list).count > 0 ? (int)(*ctx->log_list).count : 1;
				int *tmp = malloc((size_t)max_f * sizeof(int));
				int hits = tmp ? build_filtered_indices(&(*ctx->log_list), (ctx->search_filter), tmp, max_f) : 0;
				free(tmp);
				snprintf((ctx->status_msg), ctx->status_sz, "Sökning '%s': %d träffar. (Esc återställer)", (ctx->search_filter), hits);
			} else {
				copy_str((ctx->status_msg), ctx->status_sz,
					 ring_mode_is_on() ? "Sökning återställd."
						   : "Sökning återställd – hela loggen visas.");
			}
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(4) || (*ctx->ch) == 15) {
		/* F4 eller Ctrl+O: Växla fokus mellan inmatningsfält och loggrader */
		(*ctx->band_selecting) = 0;
		if ((*ctx->focus_mode) == FOCUS_CLUSTER) {
			(*ctx->focus_mode) = (*ctx->prev_focus_mode);
			copy_str((ctx->status_msg), ctx->status_sz,
				 ((*ctx->focus_mode) == FOCUS_LOG) ? "Tillbaka till loggraderna." : "Tillbaka till inmatningsfälten.");
			return APP_INPUT_CONTINUE;
		}
		const char *cur_filter = get_effective_log_filter((ctx->search_filter), &(*ctx->station), &(*ctx->current_qso), (*ctx->contest).enabled);
		if ((*ctx->focus_mode) == FOCUS_INPUT) {
			int max_f = (int)(*ctx->log_list).count > 0 ? (int)(*ctx->log_list).count : 1;
			int *tmp = malloc((size_t)max_f * sizeof(int));
			int f_cnt = tmp ? build_filtered_indices(&(*ctx->log_list), cur_filter, tmp, max_f) : 0;
			free(tmp);

			if (f_cnt > 0) {
				(*ctx->focus_mode) = FOCUS_LOG;
				if ((*ctx->selected_log_pos) >= f_cnt) (*ctx->selected_log_pos) = 0;
				copy_str((ctx->status_msg), ctx->status_sz, "Loggrader: w/s=Flytta, c=Färg, r=Rensa färg/märk, Ins=Märk, ^L=QRZ, F5=Hant/Ny, F6=Noter, F7=Alla, F8=Radera, Enter=Redigera.");
			} else {
				copy_str((ctx->status_msg), ctx->status_sz, "Inga loggrader att välja ännu.");
			}
		} else {
			(*ctx->focus_mode) = FOCUS_INPUT;
			(*ctx->edit_from_log) = 0;
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
			copy_str((ctx->status_msg), ctx->status_sz, "Åter i inmatningsfälten.");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(6)) {
		/* F6: Växla visning av noteringar i loggraderna (på/av) */
		(*ctx->station).show_notes = !(*ctx->station).show_notes;
		save_station_settings(CONFIG_FILE, &(*ctx->station));
		snprintf((ctx->status_msg), ctx->status_sz, "Noteringar i loggen: %s",
			 (*ctx->station).show_notes ? "PÅ" : "AV");
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 1) {
		/* Ctrl+A (^A): Utökad statistikskärm (globalt) */
		show_statistics_view(&(*ctx->log_list), &(*ctx->station));
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 16) {
		/* Ctrl+P (^P): Snabbyte av aktiv operatörssignal (OP) */
		if (run_operator_switch_modal(&(*ctx->station), &(*ctx->log_list), (ctx->status_msg), ctx->status_sz)) {
			save_station_settings(CONFIG_FILE, &(*ctx->station));
			net_sync_update_local_status(station_effective_operator(&(*ctx->station)),
						     (*ctx->current_qso).band, (*ctx->current_qso).freq,
						     (*ctx->contest).enabled ? (*ctx->contest).rule.id : "");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(9)) {
		/* F9: Visa tangentbordshjälp */
		run_help_modal(&(*ctx->station));
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(10) || (*ctx->ch) == 17) {
		/* F10 eller Ctrl+Q: Avsluta programmet */
		return APP_INPUT_BREAK;
	} else if ((*ctx->ch) == KEY_F(1) || (*ctx->ch) == KEY_F(11) || (*ctx->ch) == 4) {
		/* F1, F11 eller Ctrl+D: Toggla DX-Kluster (vertikal ruta på vänster sida) */
		(*ctx->station).show_cluster = !(*ctx->station).show_cluster;
		save_station_settings(CONFIG_FILE, &(*ctx->station));
		if ((*ctx->station).show_cluster) {
			copy_str((ctx->status_msg), ctx->status_sz,
				 "DX-klusterpanel på. F1/^D=Dölj, ^B=Filter, ^S=Spotta.");
		} else {
			copy_str((ctx->status_msg), ctx->status_sz, "DX-klusterpanel av.");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 2) {
		/* Ctrl+B: Toggla bandfilter för DX-Klustret */
		(*ctx->station).cluster_band_filter = !(*ctx->station).cluster_band_filter;
		save_station_settings(CONFIG_FILE, &(*ctx->station));
		if ((*ctx->station).cluster_band_filter) {
			snprintf((ctx->status_msg), ctx->status_sz, "DX-Kluster: Visar endast inställt band (%s).",
				 (*ctx->current_qso).band[0] ? (*ctx->current_qso).band : "Alla");
		} else {
			copy_str((ctx->status_msg), ctx->status_sz, "DX-Kluster: Visar alla band oavsett inställning.");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 11) {
		/* Ctrl+K: Hoppa till klusterrutan eller tillbaka där man kom ifrån */
		if ((*ctx->focus_mode) == FOCUS_CLUSTER) {
			(*ctx->focus_mode) = (*ctx->prev_focus_mode);
			copy_str((ctx->status_msg), ctx->status_sz,
				 ((*ctx->focus_mode) == FOCUS_LOG) ? "Tillbaka till loggraderna." : "Tillbaka till inmatningsfälten.");
		} else {
			if (COLS < 74) {
				copy_str((ctx->status_msg), ctx->status_sz, "Fönstret är för smalt för DX-Kluster (minst 74 kolumner).");
				return APP_INPUT_CONTINUE;
			}
			if (!(*ctx->station).show_cluster) {
				(*ctx->station).show_cluster = 1;
				save_station_settings(CONFIG_FILE, &(*ctx->station));
			}
			(*ctx->prev_focus_mode) = (*ctx->focus_mode);
			(*ctx->focus_mode) = FOCUS_CLUSTER;
			copy_str((ctx->status_msg), ctx->status_sz, "DX-Kluster fokus: Pilar=Bläddra, Enter=Välj signal, Esc/^K=Återgå.");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 19) {
		/* Ctrl+S: Spotta inställd anropssignal på klustret */
		if ((*ctx->current_qso).call[0] == '\0') {
			copy_str((ctx->status_msg), ctx->status_sz, "Ange en anropssignal först för att spotta.");
			return APP_INPUT_CONTINUE;
		}
		double mhz = parse_and_normalize_freq((*ctx->current_qso).freq, NULL, 0);
		if (mhz <= 0.0) {
			copy_str((ctx->status_msg), ctx->status_sz, "Ange en giltig frekvens först för att spotta.");
			return APP_INPUT_CONTINUE;
		}
		double khz = mhz * 1000.0;
		if (rig_cat_is_connected()) {
			RigSnapshot rsnap;
			rig_cat_get_snapshot(&rsnap);
			if (rsnap.freq_hz > 0.0 &&
			    strcmp(rsnap.freq_mhz_str, (*ctx->current_qso).freq) == 0) {
				khz = rsnap.freq_hz / 1000.0;
			}
		}
		char sp_comment[128] = "";
		if ((*ctx->current_qso).mode[0] != '\0' && (*ctx->current_qso).comment[0] != '\0') {
			snprintf(sp_comment, sizeof(sp_comment), "%.30s %.60s", (*ctx->current_qso).mode, (*ctx->current_qso).comment);
		} else if ((*ctx->current_qso).mode[0] != '\0') {
			copy_str(sp_comment, sizeof(sp_comment), (*ctx->current_qso).mode);
		} else if ((*ctx->current_qso).comment[0] != '\0') {
			copy_str(sp_comment, sizeof(sp_comment), (*ctx->current_qso).comment);
		} else {
			copy_str(sp_comment, sizeof(sp_comment), "UEI-Logg");
		}

		NetSyncStatus ns;
		memset(&ns, 0, sizeof(ns));
		if (net_sync_is_running()) net_sync_get_status(&ns);
		int via_lan = net_sync_is_running() && net_sync_coordinator_has_cluster_share() && !ns.is_coordinator;
		if (dxcluster_is_connected()) {
			int s_res = dxcluster_send_spot(khz, (*ctx->current_qso).call, sp_comment);
			if (s_res == 0) {
				snprintf((ctx->status_msg), ctx->status_sz, "Spottade %s på %.1f kHz på klustret (%s)!",
					 (*ctx->current_qso).call, khz, (*ctx->station).cluster_host);
			} else {
				snprintf((ctx->status_msg), ctx->status_sz, "Kunde inte spotta (klustret ej anslutet – F11/^D för att ansluta).");
			}
		} else if (via_lan) {
			net_sync_cluster_dx(khz, (*ctx->current_qso).call, sp_comment,
					    station_effective_operator(&(*ctx->station)));
			snprintf((ctx->status_msg), ctx->status_sz, "Skickade spot av %s på %.1f kHz via LAN.",
				 (*ctx->current_qso).call, khz);
		} else {
			snprintf((ctx->status_msg), ctx->status_sz, "Kunde inte spotta (klustret ej anslutet – F11/^D för att ansluta).");
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 23 && (*ctx->focus_mode) == FOCUS_INPUT) {
		/* Ctrl+W i inmatningsrutan: Växla sömlöst mellan DX-mode och Contest-mode */
		(*ctx->band_selecting) = 0;
		if ((*ctx->contest).enabled) {
			(*ctx->contest).enabled = 0;
			contest_state_save_to_db(&(*ctx->contest));
			snprintf((ctx->status_msg), ctx->status_sz,
				 "Växlade till DX-läge (Ctrl+W för att återgå till %s).",
				 (*ctx->contest).rule.id[0] ? (*ctx->contest).rule.id : "Contest");
			net_sync_update_local_status(station_effective_operator(&(*ctx->station)),
						     (*ctx->current_qso).band, (*ctx->current_qso).freq, "");
		} else {
			if ((*ctx->contest).rule_file[0] == '\0') {
				char rnames[16][128];
				int rcnt = contest_list_rule_files(rnames, 16);
				if (rcnt > 0) {
					copy_str((*ctx->contest).rule_file, sizeof((*ctx->contest).rule_file), rnames[0]);
				}
			}
			if ((*ctx->contest).rule_file[0] == '\0') {
				copy_str((ctx->status_msg), ctx->status_sz,
					 "Ingen tävlingsprofil hittades – välj i F12 -> Tävling.");
				return APP_INPUT_CONTINUE;
			}
			if ((*ctx->contest).rule.id[0] == '\0') {
				char rpath[PATH_MAX], rerr[128] = "";
				snprintf(rpath, sizeof(rpath), "%s/%s", get_contests_dir_path(), (*ctx->contest).rule_file);
				if (contest_rule_load_file(rpath, &(*ctx->contest).rule, rerr, sizeof(rerr)) != 0) {
					snprintf((ctx->status_msg), ctx->status_sz,
						 "Kunde inte ladda %s: %s", (*ctx->contest).rule_file, rerr);
					return APP_INPUT_CONTINUE;
				}
			}
			(*ctx->contest).enabled = 1;
			contest_state_save_to_db(&(*ctx->contest));
			if ((*ctx->editing_index) >= 0) {
				contest_format_qso_sent(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_sent), ctx->sent_sz);
				contest_format_qso_rcvd(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_rcvd), ctx->rcvd_sz);
			} else {
				contest_prepare_new_entry(&(*ctx->contest), &(*ctx->station), &(*ctx->log_list), &(*ctx->current_qso),
							  (ctx->contest_sent), ctx->sent_sz,
							  (ctx->contest_rcvd), ctx->rcvd_sz,
							  &(*ctx->contest_sent_cursor_after_nr));
			}
			if ((*ctx->active_field) != FLD_CALL && (*ctx->active_field) != FLD_RSTS &&
			    (*ctx->active_field) != FLD_RSTR && (*ctx->active_field) != FLD_BAND &&
			    (*ctx->active_field) != FLD_FREQ && (*ctx->active_field) != FLD_MODE &&
			    (*ctx->active_field) != FLD_DATE && (*ctx->active_field) != FLD_TIME &&
			    (*ctx->active_field) != FLD_COMM) {
				(*ctx->active_field) = FLD_CALL;
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
			}
			snprintf((ctx->status_msg), ctx->status_sz,
				 "Växlade till Contest-läge (%s). Ctrl+W för DX-läge.",
				 (*ctx->contest).rule.id[0] ? (*ctx->contest).rule.id : (*ctx->contest).rule_file);
			net_sync_update_local_status(station_effective_operator(&(*ctx->station)),
						     (*ctx->current_qso).band, (*ctx->current_qso).freq,
						     (*ctx->contest).rule.id);
		}
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == 18 && (*ctx->contest).enabled) {
		/* Ctrl+R i Contest Mode: Växla RUN <-> S&P */
		(*ctx->contest).work_mode = ((*ctx->contest).work_mode == CONTEST_WORK_RUN) ? CONTEST_WORK_SP : CONTEST_WORK_RUN;
		contest_state_save_to_db(&(*ctx->contest));
		snprintf((ctx->status_msg), ctx->status_sz, "Contest-läge: %s%s",
			 (*ctx->contest).work_mode == CONTEST_WORK_SP ? "S&P" : "RUN",
			 (*ctx->contest).work_mode == CONTEST_WORK_SP ? " (VFO-wipe aktiv)" : "");
		return APP_INPUT_CONTINUE;
	} else if ((*ctx->ch) == KEY_F(12)) {
		/* F12: Inställningar, import och export */
		(*ctx->band_selecting) = 0;
		int was_editing = ((*ctx->editing_index) >= 0);
		int was_contest = (*ctx->contest).enabled;
		char prev_rule[128];
		char db_before[128];
		copy_str(prev_rule, sizeof(prev_rule), (*ctx->contest).rule_file);
		copy_str(db_before, sizeof(db_before), (*ctx->station).db_name);
		run_settings_modal(&(*ctx->station), &(*ctx->current_qso), &(*ctx->editing_index), &(*ctx->log_list),
				   &(*ctx->selected_log_pos), &(*ctx->log_scroll_offset),
				   (ctx->status_msg), ctx->status_sz);
		contest_state_load_from_db(&(*ctx->contest), &(*ctx->log_list));
		/* Starta om eller stoppa Multi-op LAN-synk vid ändrade inställningar / databasbyte */
		if ((*ctx->station).net_sync.enabled) {
			if (net_sync_start(&(*ctx->station), db_get_path(),
					   (*ctx->contest).enabled ? (*ctx->contest).rule.id : "",
					   (*ctx->current_qso).band, (*ctx->current_qso).freq,
					   db_get_max_stx_number()) != 0) {
				copy_str((ctx->status_msg), ctx->status_sz,
					 "Fel: Kunde inte starta Multi-op LAN-synk (kontrollera port/NIC i F12).");
			}
		} else {
			net_sync_stop();
		}
		if (was_editing && (*ctx->editing_index) < 0) {
			reset_qso_form(&(*ctx->current_qso), &(*ctx->station), &(*ctx->time_frozen), &(*ctx->active_field),
				       &(*ctx->field_cursor_pos), &(*ctx->editing_index), (ctx->last_lookup_call), (ctx->current_qrb), (ctx->current_quj));
			(*ctx->field_fresh) = 1;
		}
		int rule_or_mode_changed = (!was_contest || strcmp(prev_rule, (*ctx->contest).rule_file) != 0);
		if ((*ctx->contest).enabled) {
			if ((*ctx->editing_index) >= 0) {
				if (rule_or_mode_changed) {
					contest_format_qso_sent(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_sent), ctx->sent_sz);
					contest_format_qso_rcvd(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_rcvd), ctx->rcvd_sz);
				}
			} else if (rule_or_mode_changed || was_editing) {
				if ((*ctx->contest).rule.default_band[0] != '\0' && rule_or_mode_changed) {
					copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), (*ctx->contest).rule.default_band);
				}
				if ((*ctx->contest).rule.default_mode[0] != '\0' && rule_or_mode_changed) {
					copy_str((*ctx->current_qso).mode, sizeof((*ctx->current_qso).mode), (*ctx->contest).rule.default_mode);
				}
				contest_prepare_new_entry(&(*ctx->contest), &(*ctx->station), &(*ctx->log_list), &(*ctx->current_qso),
							  (ctx->contest_sent), ctx->sent_sz,
							  (ctx->contest_rcvd), ctx->rcvd_sz,
							  &(*ctx->contest_sent_cursor_after_nr));
				(*ctx->active_field) = FLD_CALL;
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
			}
		}
		if ((*ctx->focus_mode) == FOCUS_LOG && (*ctx->log_list).count == 0) {
			(*ctx->focus_mode) = FOCUS_INPUT;
		}
		compute_qrb_quj_str(&(*ctx->station), &(*ctx->current_qso), (ctx->current_qrb), ctx->qrb_sz, (ctx->current_quj), ctx->quj_sz);
		update_all_missing_qrbs(&(*ctx->station), &(*ctx->log_list));
		if ((*ctx->station).show_space_weather) {
			space_weather_refresh_async();
		}
		ring_note_db_switch(db_before, (*ctx->station).db_name, (ctx->status_msg), ctx->status_sz,
				    &(*ctx->selected_log_pos), &(*ctx->log_scroll_offset));
		return APP_INPUT_CONTINUE;
	}
	return APP_INPUT_NEXT;
}
