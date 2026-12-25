/**
 * @file main_input_contest.c
 * @brief Contest Modes snabba 3-facksflöde och fältsteg mellan synliga tävlingsfält.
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
int contest_step_field(int cur_field, int dir)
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
	if (!tui_contest_date_visible() && ORDER[idx] == FLD_DATE)
		idx = (idx + dir + 9) % 9;
	return ORDER[idx];
}

/**
 * @brief Normaliserar, sparar och skickar ev. CAT-QSY när användaren lämnar ett fält i Contest Mode.
 */
void contest_commit_field_on_leave(QSO *qso, int leaving_field, int field_was_edited,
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
		if (editing_index < 0)
			persist_qso_radio_settings(qso, st);
		rig_qsy_from_form(qso, st, FLD_FREQ, editing_index, field_was_edited,
				    status_msg, status_sz);
	} else if (leaving_field == FLD_MODE && qso->mode[0] != '\0') {
		trim_str(qso->mode);
		to_upper_str(qso->mode);
		if (editing_index < 0)
			persist_qso_radio_settings(qso, st);
		if (contest_sent && sent_sz > 0) {
			contest_update_sent_rst_for_mode(&cs->rule, qso->mode, contest_sent, sent_sz);
		}
		rig_qsy_from_form(qso, st, FLD_MODE, editing_index, field_was_edited,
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
 * @brief Förbereder Sänt/Mott-buffertar och nästa löpnummer inför ett nytt Contest-QSO.
 */
void contest_prepare_new_entry(ContestState *cs, const StationSettings *st,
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
 * @brief Hanterar Contest Modes snabba 3-facksflöde.
 * @param ctx Loop-tillstånd som hanteraren läser och skriver.
 * @return APP_INPUT_CONTINUE, APP_INPUT_NEXT eller APP_INPUT_BREAK.
 */
AppInputAction main_input_contest(AppLoopCtx *ctx)
{
	/* === CONTEST MODE: Snabbt 3-facksflöde (OVR default, Space/Tab/Backspace, Upp-pil) === */
	if (!tui_contest_date_visible() && (*ctx->active_field) == FLD_DATE) {
		(*ctx->active_field) = FLD_TIME;
		(*ctx->field_cursor_pos) = 0;
		(*ctx->field_fresh) = 1;
	}
	if ((*ctx->ch) == KEY_IC) {
		(*ctx->contest).overwrite_mode = !(*ctx->contest).overwrite_mode;
		if (contest_state_save_to_db(&(*ctx->contest)) != 0) {
			(*ctx->contest).overwrite_mode = !(*ctx->contest).overwrite_mode;
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_CT_STATE_SAVE_ERR));
			return APP_INPUT_CONTINUE;
		}
		snprintf((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_CT_INPUT_MODE),
			 (*ctx->contest).overwrite_mode ? i18n(MSG_IN_CT_OVR) : i18n(MSG_IN_CT_INS));
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_LEFT) {
		if ((*ctx->active_field) == FLD_BAND) {
			int bi = 0;
			for (int i = 0; i < BAND_OPTION_COUNT; ++i) {
				if (strcasecmp(BAND_OPTIONS[i], (*ctx->current_qso).band) == 0) {
					bi = i;
					break;
				}
			}
			bi = (bi - 1 + BAND_OPTION_COUNT) % BAND_OPTION_COUNT;
			copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), BAND_OPTIONS[bi]);
			if ((*ctx->editing_index) < 0)
				persist_qso_radio_settings(&(*ctx->current_qso), &(*ctx->station));
			rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), FLD_BAND,
					    (*ctx->editing_index), 1,
					    (ctx->status_msg), ctx->status_sz);
		} else if ((*ctx->field_cursor_pos) > 0) {
			(*ctx->field_cursor_pos)--;
			(*ctx->field_fresh) = 0;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_RIGHT) {
		if ((*ctx->active_field) == FLD_BAND) {
			int bi = 0;
			for (int i = 0; i < BAND_OPTION_COUNT; ++i) {
				if (strcasecmp(BAND_OPTIONS[i], (*ctx->current_qso).band) == 0) {
					bi = i;
					break;
				}
			}
			bi = (bi + 1) % BAND_OPTION_COUNT;
			copy_str((*ctx->current_qso).band, sizeof((*ctx->current_qso).band), BAND_OPTIONS[bi]);
			if ((*ctx->editing_index) < 0)
				persist_qso_radio_settings(&(*ctx->current_qso), &(*ctx->station));
			rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), FLD_BAND,
					    (*ctx->editing_index), 1,
					    (ctx->status_msg), ctx->status_sz);
		} else {
			const char *fp = ((*ctx->active_field) == FLD_RSTS) ? (ctx->contest_sent) :
					 ((*ctx->active_field) == FLD_RSTR) ? (ctx->contest_rcvd) :
					 get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), NULL);
			int max_w = fp ? utf8_display_width(fp) : 0;
			if ((*ctx->field_cursor_pos) < max_w) {
				(*ctx->field_cursor_pos)++;
				(*ctx->field_fresh) = 0;
			}
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_HOME || (*ctx->ch) == KEY_SHOME || (*ctx->ch) == KEY_A1) {
		if ((*ctx->active_field) != FLD_BAND) {
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 0;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_END || (*ctx->ch) == KEY_SEND || (*ctx->ch) == KEY_LL || (*ctx->ch) == KEY_C1) {
		if ((*ctx->active_field) != FLD_BAND) {
			const char *fp = ((*ctx->active_field) == FLD_RSTS) ? (ctx->contest_sent) :
					 ((*ctx->active_field) == FLD_RSTR) ? (ctx->contest_rcvd) :
					 get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), NULL);
			(*ctx->field_cursor_pos) = fp ? utf8_display_width(fp) : 0;
			(*ctx->field_fresh) = 0;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_UP) {
		if ((*ctx->active_field) == FLD_CALL && (*ctx->current_qso).call[0] == '\0' &&
		    (*ctx->editing_index) < 0 && (*ctx->log_list).count > 0) {
			/* Snabbkorrigering av senast loggade QSO */
			int last_i = (int)(*ctx->log_list).count - 1;
			(*ctx->current_qso) = (*ctx->log_list).items[last_i];
			(*ctx->editing_index) = last_i;
			(*ctx->edit_from_log) = 0;
			(*ctx->time_frozen) = 1;
			contest_format_qso_sent(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_sent), ctx->sent_sz);
			contest_format_qso_rcvd(&(*ctx->contest).rule, &(*ctx->current_qso), (ctx->contest_rcvd), ctx->rcvd_sz);
			(*ctx->active_field) = FLD_CALL;
			(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).call);
			(*ctx->field_fresh) = 0;
			snprintf((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_CT_QUICK_EDIT),
				 tui_qso_row_number(&(*ctx->log_list), last_i), (*ctx->current_qso).call);
		} else {
			contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
						      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
						      (ctx->contest_sent), ctx->sent_sz,
						      (ctx->contest_rcvd), ctx->rcvd_sz,
						      (ctx->status_msg), ctx->status_sz);
			(*ctx->active_field) = contest_step_field((*ctx->active_field), -1);
			(*ctx->field_cursor_pos) = ((*ctx->active_field) == FLD_RSTS) ? (*ctx->contest_sent_cursor_after_nr) : 0;
			(*ctx->field_fresh) = ((*ctx->active_field) == FLD_RSTS || (*ctx->active_field) == FLD_RSTR) ? 0 : 1;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_DOWN) {
		if ((*ctx->active_field) == FLD_COMM) {
			contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
						      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
						      (ctx->contest_sent), ctx->sent_sz,
						      (ctx->contest_rcvd), ctx->rcvd_sz,
						      (ctx->status_msg), ctx->status_sz);
			if (enter_log_focus_from_input(&(*ctx->log_list), &(*ctx->station), &(*ctx->current_qso),
						       (ctx->search_filter), (*ctx->contest).enabled,
						       &(*ctx->focus_mode), &(*ctx->selected_log_pos),
						       &(*ctx->log_scroll_offset),
						       (ctx->status_msg), ctx->status_sz)) {
				return APP_INPUT_CONTINUE;
			}
		} else if ((*ctx->active_field) == FLD_BAND || (*ctx->active_field) == FLD_FREQ ||
			   (*ctx->active_field) == FLD_MODE || (*ctx->active_field) == FLD_DATE ||
			   (*ctx->active_field) == FLD_TIME) {
			contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
						      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
						      (ctx->contest_sent), ctx->sent_sz,
						      (ctx->contest_rcvd), ctx->rcvd_sz,
						      (ctx->status_msg), ctx->status_sz);
			(*ctx->active_field) = FLD_COMM;
			(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).comment);
			(*ctx->field_fresh) = 0;
			return APP_INPUT_CONTINUE;
		} else {
			contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
						      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
						      (ctx->contest_sent), ctx->sent_sz,
						      (ctx->contest_rcvd), ctx->rcvd_sz,
						      (ctx->status_msg), ctx->status_sz);
		}
		(*ctx->active_field) = contest_step_field((*ctx->active_field), +1);
		(*ctx->field_cursor_pos) = ((*ctx->active_field) == FLD_RSTS) ? (*ctx->contest_sent_cursor_after_nr) : 0;
		(*ctx->field_fresh) = ((*ctx->active_field) == FLD_RSTS || (*ctx->active_field) == FLD_RSTR) ? 0 : 1;
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == '\t' || (*ctx->ch) == KEY_BTAB) {
		int dir = ((*ctx->ch) == '\t') ? +1 : -1;
		contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
					      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
					      (ctx->contest_sent), ctx->sent_sz,
					      (ctx->contest_rcvd), ctx->rcvd_sz,
					      (ctx->status_msg), ctx->status_sz);
		(*ctx->active_field) = contest_step_field((*ctx->active_field), dir);
		if ((*ctx->active_field) == FLD_RSTS) {
			(*ctx->field_cursor_pos) = (*ctx->contest_sent_cursor_after_nr);
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) == FLD_RSTR) {
			(*ctx->field_cursor_pos) = utf8_display_width((ctx->contest_rcvd));
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) == FLD_CALL) {
			(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).call);
			(*ctx->field_fresh) = 0;
		} else {
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == ' ' && (*ctx->active_field) == FLD_CALL) {
		/* Space i Signal hoppar direkt till Mott (förbi auto-fyllda Sänt) */
		if ((*ctx->current_qso).call[0] != '\0') {
			lookup_dxcc((*ctx->current_qso).call, (*ctx->current_qso).dxcc, sizeof((*ctx->current_qso).dxcc));
			if ((ctx->contest_rcvd)[0] == '\0') {
				contest_autofill(&(*ctx->contest).rule, &(*ctx->log_list), (*ctx->current_qso).call,
						 (*ctx->current_qso).mode, (ctx->contest_rcvd), ctx->rcvd_sz);
			}
		}
		(*ctx->active_field) = FLD_RSTR;
		(*ctx->field_cursor_pos) = utf8_display_width((ctx->contest_rcvd));
		(*ctx->field_fresh) = 0;
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_BACKSPACE || (*ctx->ch) == 127 || (*ctx->ch) == '\b') {
		if ((*ctx->active_field) == FLD_RSTR && (ctx->contest_rcvd)[0] == '\0') {
			/* Backspace i tomt Mott hoppar direkt tillbaka till slutet av Signal */
			(*ctx->active_field) = FLD_CALL;
			(*ctx->field_cursor_pos) = utf8_display_width((*ctx->current_qso).call);
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) == FLD_RSTS) {
			utf8_backspace_at((ctx->contest_sent), &(*ctx->field_cursor_pos));
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) == FLD_RSTR) {
			utf8_backspace_at((ctx->contest_rcvd), &(*ctx->field_cursor_pos));
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) != FLD_BAND) {
			if ((*ctx->active_field) == FLD_DATE || (*ctx->active_field) == FLD_TIME) {
				(*ctx->time_frozen) = 1;
			}
			char *fp = get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), NULL);
			if (fp) {
				utf8_backspace_at(fp, &(*ctx->field_cursor_pos));
				(*ctx->field_fresh) = 0;
				if ((*ctx->active_field) == FLD_CALL) {
					lookup_dxcc((*ctx->current_qso).call, (*ctx->current_qso).dxcc, sizeof((*ctx->current_qso).dxcc));
				}
			}
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == KEY_DC) {
		if ((*ctx->active_field) == FLD_RSTS) {
			(ctx->contest_sent)[0] = '\0';
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) == FLD_RSTR) {
			(ctx->contest_rcvd)[0] = '\0';
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 0;
		} else if ((*ctx->active_field) != FLD_BAND) {
			if ((*ctx->active_field) == FLD_DATE || (*ctx->active_field) == FLD_TIME) {
				(*ctx->time_frozen) = 1;
			}
			char *fp = get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), NULL);
			if (fp) {
				fp[0] = '\0';
				if ((*ctx->active_field) == FLD_CALL) {
					(*ctx->current_qso).dxcc[0] = '\0';
				}
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 0;
			}
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->ch) == '\n' || (*ctx->ch) == '\r' || (*ctx->ch) == KEY_ENTER) {
		/* Snabbyte av operatör via "OP <signal>" eller återställning via "OP" i Contest-läget */
		if ((*ctx->editing_index) < 0 &&
		    (strcasecmp((*ctx->current_qso).call, "OP") == 0 ||
		     strncasecmp((*ctx->current_qso).call, "OP ", 3) == 0)) {
			char new_op[32] = "";
			if (strncasecmp((*ctx->current_qso).call, "OP ", 3) == 0) {
				copy_upper_str(new_op, sizeof(new_op), (*ctx->current_qso).call + 3);
			} else if ((ctx->contest_rcvd)[0] != '\0') {
				copy_upper_str(new_op, sizeof(new_op), (ctx->contest_rcvd));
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
			(ctx->contest_rcvd)[0] = '\0';
			(*ctx->active_field) = FLD_CALL;
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
			return APP_INPUT_CONTINUE;
		}
		/* Snabbt frekvens-/bandbyte direkt i Signal-fältet (t.ex. 3650 eller 14.215) */
		if ((*ctx->active_field) == FLD_CALL && is_freq_shortcut_string((*ctx->current_qso).call)) {
			char nf[32];
			if (parse_and_normalize_freq((*ctx->current_qso).call, nf, sizeof(nf)) > 0.0) {
				copy_str((*ctx->current_qso).freq, sizeof((*ctx->current_qso).freq), nf);
				resolve_band_from_freq((*ctx->current_qso).freq, (*ctx->current_qso).band, sizeof((*ctx->current_qso).band));
				copy_str((*ctx->station).last_freq, sizeof((*ctx->station).last_freq), (*ctx->current_qso).freq);
				copy_str((*ctx->station).last_band, sizeof((*ctx->station).last_band), (*ctx->current_qso).band);
				(ctx->status_msg)[0] = '\0';
				rig_qsy_from_form(&(*ctx->current_qso), &(*ctx->station), FLD_FREQ, -1, 1,
						    (ctx->status_msg), ctx->status_sz);
				if ((ctx->status_msg)[0] == '\0') {
					snprintf((ctx->status_msg), ctx->status_sz, "QSY -> %s MHz (%s)",
						 (*ctx->current_qso).freq, (*ctx->current_qso).band);
				}
			}
			(*ctx->current_qso).call[0] = '\0';
			(*ctx->current_qso).dxcc[0] = '\0';
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
			return APP_INPUT_CONTINUE;
		}
		if ((*ctx->active_field) == FLD_FREQ || (*ctx->active_field) == FLD_MODE ||
		    (*ctx->active_field) == FLD_DATE || (*ctx->active_field) == FLD_TIME ||
		    (*ctx->active_field) == FLD_COMM) {
			contest_commit_field_on_leave(&(*ctx->current_qso), (*ctx->active_field), !(*ctx->field_fresh),
						      (*ctx->editing_index), &(*ctx->contest), &(*ctx->station), &(*ctx->log_list),
						      (ctx->contest_sent), ctx->sent_sz,
						      (ctx->contest_rcvd), ctx->rcvd_sz,
						      (ctx->status_msg), ctx->status_sz);
			if ((*ctx->current_qso).call[0] == '\0') {
				(*ctx->active_field) = FLD_CALL;
				(*ctx->field_cursor_pos) = 0;
				(*ctx->field_fresh) = 1;
				return APP_INPUT_CONTINUE;
			}
		}
		if ((*ctx->current_qso).call[0] == '\0') {
			copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_CT_NEED_CALL));
			(*ctx->active_field) = FLD_CALL;
			return APP_INPUT_CONTINUE;
		}
		/* DUPE-bekräftelse */
		if ((ctx->c_is_dupe) && (*ctx->editing_index) < 0) {
			char l1[128];
			snprintf(l1, sizeof(l1), i18n(MSG_IN_CT_DUPE_LINE),
				 (*ctx->current_qso).call, (*ctx->current_qso).band, (*ctx->current_qso).mode);
			ConfirmChoice dc = run_delete_confirm_modal(
				i18n(MSG_IN_CT_DUPE_TITLE), l1,
				i18n(MSG_IN_CT_DUPE_PROMPT), 0);
			if (dc != CONFIRM_YES) {
				copy_str((ctx->status_msg), ctx->status_sz, i18n(MSG_IN_CT_DUPE_CANCELLED));
				return APP_INPUT_CONTINUE;
			}
		}
		/* Centralt löpnummer (STX) från LAN-synk koordinator i Multi-op Contest-läge:
		 * Om numret redan bokades när signalen började skrivas används det låsta numret;
		 * annars (t.ex. 1-teckens signal) begärs ett centralt nummer som fallback. */
		if ((*ctx->editing_index) < 0 && (*ctx->contest).rule.has_nr_sent && net_sync_is_running() &&
		    (*ctx->contest_reserved_nr) <= 0) {
			if ((*ctx->current_qso).sync_uuid[0] == '\0') {
				db_generate_uuid_hex((*ctx->current_qso).sync_uuid, sizeof((*ctx->current_qso).sync_uuid));
			}
			int central_nr = net_sync_request_serial((*ctx->current_qso).band, (*ctx->current_qso).sync_uuid, 500);
			if (central_nr > 0) {
				(*ctx->contest_reserved_nr) = central_nr;
				contest_format_sent(&(*ctx->contest), &(*ctx->station), (*ctx->current_qso).mode, central_nr,
						    (ctx->contest_sent), ctx->sent_sz, NULL);
			}
		}
		/* Tolka Sänt/Mott enligt regelfilens mallar och spara QSO */
		contest_parse_sent(&(*ctx->contest).rule, (*ctx->current_qso).mode, (ctx->contest_sent), &(*ctx->current_qso));
		contest_parse_rcvd(&(*ctx->contest).rule, (*ctx->current_qso).mode, (ctx->contest_rcvd), &(*ctx->current_qso),
				   contest_effective_grid(&(*ctx->contest), &(*ctx->station)));
		copy_str((*ctx->current_qso).contest_id, sizeof((*ctx->current_qso).contest_id), (*ctx->contest).rule.id);

		int prev_ed = (*ctx->editing_index);
		size_t count_before = (*ctx->log_list).count;
		try_save_current_qso(&(*ctx->current_qso), &(*ctx->time_frozen), &(*ctx->active_field),
				     &(*ctx->field_cursor_pos), &(*ctx->editing_index),
				     &(*ctx->station), &(*ctx->log_list), (ctx->last_lookup_call),
				     (ctx->status_msg), ctx->status_sz,
				     (ctx->current_qrb), (ctx->current_quj));
		int saved_ok = (prev_ed >= 0 && (*ctx->editing_index) < 0) || ((*ctx->log_list).count > count_before);
		if (saved_ok) {
			(*ctx->contest_reserved_nr) = 0;
			if (prev_ed >= 0 && (*ctx->editing_index) < 0 && (*ctx->edit_from_log)) {
				(*ctx->focus_mode) = FOCUS_LOG;
				(*ctx->edit_from_log) = 0;
			} else {
				(*ctx->selected_log_pos) = 0;
				(*ctx->log_scroll_offset) = 0;
			}
			contest_prepare_new_entry(&(*ctx->contest), &(*ctx->station), &(*ctx->log_list), &(*ctx->current_qso),
						  (ctx->contest_sent), ctx->sent_sz,
						  (ctx->contest_rcvd), ctx->rcvd_sz,
						  &(*ctx->contest_sent_cursor_after_nr));
			(*ctx->active_field) = FLD_CALL;
			(*ctx->field_cursor_pos) = 0;
			(*ctx->field_fresh) = 1;
		}
		return APP_INPUT_CONTINUE;
	}
	if ((*ctx->active_field) != FLD_BAND && (ctx->input_res) == OK && (ctx->wch) >= 32 && (ctx->wch) != 127) {
		if ((*ctx->time_frozen) == 0) {
			get_utc_strings((*ctx->current_qso).date, sizeof((*ctx->current_qso).date),
					(*ctx->current_qso).time_utc, sizeof((*ctx->current_qso).time_utc),
					NULL, 0);
			(*ctx->time_frozen) = 1;
		}
		char *target_buf = NULL;
		size_t target_sz = 0;
		if ((*ctx->active_field) == FLD_RSTS) {
			target_buf = (ctx->contest_sent);
			target_sz = ctx->sent_sz;
		} else if ((*ctx->active_field) == FLD_RSTR) {
			target_buf = (ctx->contest_rcvd);
			target_sz = ctx->rcvd_sz;
		} else {
			target_buf = get_qso_field_ptr(&(*ctx->current_qso), (*ctx->active_field), &target_sz);
		}
		if (target_buf != NULL) {
			if ((*ctx->field_fresh) && (*ctx->active_field) != FLD_RSTS && (*ctx->active_field) != FLD_RSTR) {
				target_buf[0] = '\0';
				(*ctx->field_cursor_pos) = 0;
			}
			(*ctx->field_fresh) = 0;
			if ((*ctx->active_field) == FLD_CALL || (*ctx->active_field) == FLD_MODE) {
				(ctx->wch) = towupper((ctx->wch));
			}
			char u8[8];
			size_t u8_len = utf8_encode_wchar((wchar_t)(ctx->wch), u8, sizeof(u8));
			if ((*ctx->contest).overwrite_mode) {
				utf8_overwrite_char_at(target_buf, target_sz, &(*ctx->field_cursor_pos), u8, u8_len);
			} else {
				utf8_insert_char_at(target_buf, target_sz, &(*ctx->field_cursor_pos), u8, u8_len);
			}
			if ((*ctx->active_field) == FLD_CALL) {
				lookup_dxcc((*ctx->current_qso).call, (*ctx->current_qso).dxcc, sizeof((*ctx->current_qso).dxcc));
			} else if ((*ctx->active_field) == FLD_FREQ) {
				resolve_band_from_freq((*ctx->current_qso).freq, (*ctx->current_qso).band, sizeof((*ctx->current_qso).band));
			} else if ((*ctx->active_field) == FLD_RSTR && (*ctx->contest).rule.has_grid_rcvd) {
				QSO tmp_q = (*ctx->current_qso);
				contest_parse_rcvd(&(*ctx->contest).rule, (*ctx->current_qso).mode, (ctx->contest_rcvd), &tmp_q,
						   contest_effective_grid(&(*ctx->contest), &(*ctx->station)));
				if (tmp_q.gridsquare[0] != '\0') {
					StationSettings tmp_st = (*ctx->station);
					copy_str(tmp_st.gridsquare, sizeof(tmp_st.gridsquare),
						 contest_effective_grid(&(*ctx->contest), &(*ctx->station)));
					compute_qrb_quj_str(&tmp_st, &tmp_q, (ctx->current_qrb), ctx->qrb_sz,
							    (ctx->current_quj), ctx->quj_sz);
				}
			}
		}
		return APP_INPUT_CONTINUE;
	}
	return APP_INPUT_CONTINUE;
}
