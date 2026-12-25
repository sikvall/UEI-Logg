/**
 * @file tui_contest.c
 * @brief Contest-huvudskärm: statistikruta, inmatningsfack och loggtabell.
 */

#include "tui.h"
#include "dxcc.h"
#include "i18n.h"
#include "qrb.h"
#include "rig_cat.h"
#include "util.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 1 om datumfältet ritades vid senaste contest-formuläret. */
static int s_contest_date_visible = 1;
/* Kolumn där Contest-bandvärdet senast ritades. */
static int s_contest_band_value_col = 8;

/**
 * @brief Returnerar 1 om Contest-datumfältet ritades vid senaste contest-utritningen.
 */
int tui_contest_date_visible(void)
{
	return s_contest_date_visible;
}

/**
 * @brief Returnerar kolumnen där Contest-bandvärdet ritades senast.
 */
int tui_contest_band_value_col(void)
{
	return s_contest_band_value_col;
}

/**
 * @brief Ritar 2-raders Contest-statistikruta (QSO, Mults, Poäng, Rate 10m/60m, RUN/S&P samt bandfördelning).
 */
static void draw_contest_stats_box(int top_y, int left_x, int width,
				   const ContestState *cs, const StationSettings *st,
				   const QSOList *log_list, const char *current_band)
{
	if (!cs || width < 40) return;

	ContestStats stats;
	contest_compute_stats(cs, st, log_list, &stats);

	char title[96];
	snprintf(title, sizeof(title), i18n(MSG_CONTEST_STATS_TITLE), cs->rule.id);
	draw_box_with_title(top_y, left_x, 4, width, title, 0);

	/* Rad 1: QSO, Mults, Poäng, Rate 10m/60m + [RUN]/[S&P] & [OVR]/[INS] */
	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(top_y + 1, left_x + 1, ' ', width - 2);
	mvhline(top_y + 2, left_x + 1, ' ', width - 2);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	char line1[160], line1_clip[160];
	snprintf(line1, sizeof(line1), i18n(MSG_CONTEST_STATS_LINE1),
		 stats.total_qsos, stats.total_mults, stats.total_score,
		 stats.rate_10m, stats.rate_60m);
	utf8_pad_or_clip(line1_clip, sizeof(line1_clip), line1, (width > 18) ? (width - 18) : 1, 0);
	attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
	mvprintw(top_y + 1, left_x + 2, "%s", line1_clip);
	attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

	const char *wm_tag = (cs->work_mode == CONTEST_WORK_SP) ? "[S&P]" : "[RUN]";
	const char *im_tag = cs->overwrite_mode ? "[OVR]" : "[INS]";
	int wm_color = (cs->work_mode == CONTEST_WORK_SP) ? CP_STATUS_WARN : CP_STATUS_OK;
	if (width >= 56) {
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 1, left_x + width - 14, "%s", im_tag);
		attroff(COLOR_PAIR(CP_LABEL));
		attron(COLOR_PAIR(wm_color) | A_BOLD);
		mvprintw(top_y + 1, left_x + width - 8, "%s", wm_tag);
		attroff(COLOR_PAIR(wm_color) | A_BOLD);
	}

	/* Rad 2: Bandfördelning med aktivt band markerat i [...] */
	int bx = left_x + 2;
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(top_y + 2, bx, "Band: ");
	attroff(COLOR_PAIR(CP_LABEL));
	bx += 6;

	char cur_bk[16] = "";
	if (current_band) {
		size_t j = 0;
		for (size_t i = 0; current_band[i] && j + 1 < sizeof(cur_bk); ++i) {
			if (!isspace((unsigned char)current_band[i])) {
				cur_bk[j++] = (char)tolower((unsigned char)current_band[i]);
			}
		}
		cur_bk[j] = '\0';
	}

	for (int b = 0; b < cs->rule.band_count && b < CONTEST_MAX_BANDS; ++b) {
		char bk[16] = "";
		size_t j = 0;
		for (size_t i = 0; cs->rule.bands[b][i] && j + 1 < sizeof(bk); ++i) {
			if (!isspace((unsigned char)cs->rule.bands[b][i])) {
				bk[j++] = (char)tolower((unsigned char)cs->rule.bands[b][i]);
			}
		}
		bk[j] = '\0';
		int is_cur = (cur_bk[0] != '\0' && strcmp(bk, cur_bk) == 0);
		char seg[32];
		if (is_cur) {
			snprintf(seg, sizeof(seg), "[%s(%d)]", bk, stats.band_qsos[b]);
		} else {
			snprintf(seg, sizeof(seg), "%s(%d)", bk, stats.band_qsos[b]);
		}
		int sw = (int)strlen(seg);
		if (bx + sw + 2 >= left_x + width - 1) break;
		if (is_cur) {
			attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
			mvprintw(top_y + 2, bx, "%s", seg);
			attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		} else {
			attron(COLOR_PAIR(CP_LOG_ROW));
			mvprintw(top_y + 2, bx, "%s", seg);
			attroff(COLOR_PAIR(CP_LOG_ROW));
		}
		bx += sw + 2;
	}
}

/**
 * @brief Ritar ett kompakt Contest-inmatningsfält med valfri färgkodning och placeholder-hint.
 */
static void draw_contest_slot(int row, int x, const char *label, const char *val,
			      const char *placeholder, int width, int is_active,
			      int cursor_pos, int force_color, int force_attr,
			      int *cur_y, int *cur_x)
{
	int lbl_w = utf8_display_width(label);
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(row, x, "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL));

	int fx = x + lbl_w + 2;
	int use_ph = (!val || val[0] == '\0') && (placeholder && placeholder[0] != '\0') && !is_active;
	const char *txt = use_ph ? placeholder : (val ? val : "");

	int pair = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr = is_active ? A_BOLD : (use_ph ? A_DIM : 0);
	if (force_color > 0) {
		pair = force_color;
		attr = force_attr;
	}

	char buf[128];
	int scroll_off = 0;
	if (is_active && width > 1 && cursor_pos >= width) {
		scroll_off = cursor_pos - width + 1;
	}
	const char *view_txt = txt;
	if (scroll_off > 0) {
		view_txt = txt + utf8_char_to_byte(txt, scroll_off);
	}
	utf8_pad_or_clip(buf, sizeof(buf), view_txt, width, 0);
	attron(COLOR_PAIR(pair) | attr);
	mvprintw(row, fx, "%s", buf);
	attroff(COLOR_PAIR(pair) | attr);

	if (is_active && cur_y && cur_x) {
		int cpos = cursor_pos - scroll_off;
		if (cpos < 0) cpos = 0;
		if (cpos >= width) cpos = width - 1;
		*cur_y = row;
		*cur_x = fx + cpos;
	}
}

/**
 * @brief Ritar hela huvudskärmen i Contest Mode (3-facksinmatning, Check-remsa & 1-raders loggtabell).
 */
void draw_contest_main_screen(const MainScreenView *view, int main_x, int main_w,
				     int *cur_y, int *cur_x)
{
	MainScreenHitboxes *hb = tui_main_hitboxes();
	const StationSettings *st = view->st;
	const QSO *qso = view->qso;
	const ContestState *cs = view->contest;
	FocusMode focus_mode = view->focus_mode;
	int active_field = view->active_field;
	int band_selecting = view->band_selecting;
	int field_cursor_pos = view->field_cursor_pos;
	int editing_index = view->editing_index;
	QSOList *log_list = view->log_list;
	int selected_log_pos = view->selected_log_pos;
	int *log_scroll_offset = view->log_scroll_offset;
	const char *search_filter = view->search_filter;
	const char *status_msg = view->status_msg;

	/* 1. Contest-statistikruta (4 rader) */
	int stat_h = (LINES >= 24) ? 4 : 0;
	if (stat_h > 0) {
		draw_contest_stats_box(1, main_x, main_w, cs, st, log_list, qso->band);
	}

	/* 2. Contest-inmatningsruta (döljs helt i Display Mode) */
	int input_top = 1 + stat_h;
	int smeter_rows = view->display_mode ? 0 : tui_smeter_extra_rows(st, 1);
	int input_h = view->display_mode ? 0 : (6 + smeter_rows);
	if (!view->display_mode) {
	int form_w = main_w;
	char box_title[96];
	snprintf(box_title, sizeof(box_title), "Contest: %s [%s]",
		 cs->rule.id, cs->work_mode == CONTEST_WORK_SP ? "S&P" : "RUN");
	draw_box_with_title(input_top, main_x, input_h, main_w, box_title, (focus_mode == FOCUS_INPUT));

	/* Högerställd statusbadge i inmatningsramen */
	char badge[48] = "[LIVE UTC]";
	int badge_pair = CP_LIVE_BADGE;
	int badge_attr = A_BOLD;
	if (view->contest_invalid_band) {
		copy_str(badge, sizeof(badge), i18n(MSG_CONTEST_BADGE_INV_BAND));
		badge_pair = CP_STATUS_WARN;
		badge_attr = A_BOLD | A_BLINK;
	} else if (view->contest_invalid_mode) {
		copy_str(badge, sizeof(badge), i18n(MSG_CONTEST_BADGE_INV_MODE));
		badge_pair = CP_STATUS_WARN;
		badge_attr = A_BOLD | A_BLINK;
	} else if (view->contest_is_dupe) {
		copy_str(badge, sizeof(badge), "[DUPE!]");
		badge_pair = CP_SW_BAD;
		badge_attr = A_BOLD;
	} else if (view->contest_is_new_mult) {
		copy_str(badge, sizeof(badge), i18n(MSG_CONTEST_BADGE_NEW_MULT));
		badge_pair = CP_STATUS_OK;
		badge_attr = A_BOLD;
	} else if (editing_index >= 0) {
		snprintf(badge, sizeof(badge), i18n(MSG_CONTEST_BADGE_EDIT), tui_qso_row_number(log_list, editing_index));
		badge_pair = CP_EDIT_BADGE;
	} else if (view->time_frozen > 0) {
		copy_str(badge, sizeof(badge), i18n(MSG_BADGE_TIME_FROZEN));
		badge_pair = CP_FROZEN_BADGE;
	}

	int badge_w = utf8_display_width(badge) + 2;
	attron(COLOR_PAIR(badge_pair) | badge_attr);
	mvprintw(input_top, main_x + main_w - badge_w, "%s", badge);
	attroff(COLOR_PAIR(badge_pair) | badge_attr);

	hb->valid = 1;
	hb->input_box = (UiBoxRect){ input_top, input_top + input_h - 1, main_x, main_x + main_w - 1 };
	hb->clock_badge = (UiRect1D){ input_top, main_x + main_w - badge_w, main_x + main_w - 2 };

	if (status_msg && status_msg[0] != '\0') {
		int stat_col = main_x + utf8_display_width(box_title) + 6;
		int max_msg = (main_x + main_w - badge_w) - stat_col - 2;
		if (max_msg > 4) {
			int is_err = (strstr(status_msg, "Fel:") != NULL ||
				      strstr(status_msg, "Error:") != NULL ||
				      strstr(status_msg, "VARNING") != NULL ||
				      strstr(status_msg, "WARNING") != NULL ||
				      strstr(status_msg, "DUPE") != NULL ||
				      strstr(status_msg, "OGILTIGT") != NULL ||
				      strstr(status_msg, "INVALID") != NULL);
			char msg_clip[160];
			utf8_pad_or_clip(msg_clip, sizeof(msg_clip), status_msg, max_msg, 0);
			attron(COLOR_PAIR(is_err ? CP_STATUS_WARN : CP_STATUS_OK) | A_BOLD);
			mvprintw(input_top, stat_col, " %s ", msg_clip);
			attroff(COLOR_PAIR(is_err ? CP_STATUS_WARN : CP_STATUS_OK) | A_BOLD);
		}
	}

	/* Inre rad 1: 3 fack (Signal, Sänt, Mott) */
	const char *lbl_call = i18n(MSG_FLD_CALL);
	const char *lbl_sent = i18n(MSG_FLD_SENT);
	const char *lbl_rcvd = i18n(MSG_FLD_RCVD_SHORT);
	int lw_call = utf8_display_width(lbl_call) + 2;
	int lw_sent = utf8_display_width(lbl_sent) + 2;
	int lw_rcvd = utf8_display_width(lbl_rcvd) + 2;

	int w_call = 11;
	int x_call = main_x + 2;
	int inner_right = main_x + form_w - 2;
	int rem_w;
	int w_sent;
	int w_rcvd;
	int x_sent;
	int x_rcvd;

	/* Kvarvarande bredd för Sänt/Mott-värden; tvinga inte fram mer än som ryms. */
	rem_w = (inner_right + 1) - (x_call + lw_call + w_call + 2 + lw_sent + 2 + lw_rcvd);
	if (rem_w < 0)
		rem_w = 0;
	if (w_call > 8 && rem_w < 8) {
		int shrink = 8 - rem_w;
		if (shrink > w_call - 6)
			shrink = w_call - 6;
		if (shrink > 0) {
			w_call -= shrink;
			rem_w += shrink;
		}
	}
	w_sent = rem_w / 2;
	w_rcvd = rem_w - w_sent;
	if (w_sent > 20)
		w_sent = 20;
	if (w_rcvd > 24)
		w_rcvd = 24;
	if (w_sent + w_rcvd > rem_w) {
		w_sent = rem_w / 2;
		w_rcvd = rem_w - w_sent;
	}

	x_sent = x_call + lw_call + w_call + 2;
	x_rcvd = x_sent + lw_sent + w_sent + 2;
	if (x_rcvd + lw_rcvd + w_rcvd - 1 > inner_right) {
		int overflow = (x_rcvd + lw_rcvd + w_rcvd - 1) - inner_right;
		if (overflow > 0 && w_rcvd > 1) {
			if (overflow > w_rcvd - 1)
				overflow = w_rcvd - 1;
			w_rcvd -= overflow;
		}
	}

	int call_force_c = 0, call_force_a = 0;
	if (view->contest_is_dupe) {
		call_force_c = (focus_mode == FOCUS_INPUT && active_field == FLD_CALL) ? CP_LOG_RED_SEL : CP_SW_BAD;
		call_force_a = A_BOLD;
	} else if (view->contest_is_new_mult && !(focus_mode == FOCUS_INPUT && active_field == FLD_CALL)) {
		call_force_c = CP_STATUS_OK;
		call_force_a = A_BOLD;
	}

	draw_contest_slot(input_top + 1, x_call, lbl_call, qso->call, "", w_call,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_CALL),
			  field_cursor_pos, call_force_c, call_force_a, cur_y, cur_x);
	draw_contest_slot(input_top + 1, x_sent, lbl_sent, view->contest_sent, cs->rule.sent_tpl, w_sent,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS),
			  field_cursor_pos, 0, 0, cur_y, cur_x);
	draw_contest_slot(input_top + 1, x_rcvd, lbl_rcvd, view->contest_rcvd, cs->rule.rcvd_tpl, w_rcvd,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_RSTR),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	/* Inre rad 2: Band, Frekv, Mode, Datum, Tid */
	const char *lbl_freq = i18n(MSG_FLD_FREQ_SHORT);
	const char *lbl_date = i18n(MSG_FLD_DATE_SHORT);
	const char *lbl_time = i18n(MSG_FLD_TIME);
	int w_band_val = 6;
	int w_freq_val = 9;
	int w_mode_val = 5;
	int time_total = utf8_display_width(lbl_time) + 2 + 5;
	int date_total = utf8_display_width(lbl_date) + 2 + 10;
	int slot_band = 4 + 2 + w_band_val;
	int slot_freq = utf8_display_width(lbl_freq) + 2 + w_freq_val;
	int slot_mode = 4 + 2 + w_mode_val;
	int gap = 1;
	int x_band = main_x + 2;
	int x_time = main_x + form_w - 2 - time_total;
	int x_freq;
	int x_mode;
	int x_date;
	int row2_right = main_x + form_w - 2;

	/* Packa raden så kort datumetikett ryms även vid COLS=80 med spotruta. */
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		gap = 0;
	}
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		if (w_freq_val > 8) {
			w_freq_val = 8;
			slot_freq = utf8_display_width(lbl_freq) + 2 + w_freq_val;
		}
	}
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		if (w_band_val > 5) {
			w_band_val = 5;
			slot_band = 4 + 2 + w_band_val;
		}
	}
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		if (w_mode_val > 4) {
			w_mode_val = 4;
			slot_mode = 4 + 2 + w_mode_val;
		}
	}
	/* Sista kolumnen innanför ramen får användas om datumet annars inte ryms. */
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		x_time = main_x + form_w - 1 - time_total;
	}
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		x_band = main_x + 1;
	}
	if (x_band + slot_band + gap + slot_freq + gap + slot_mode + gap + date_total > x_time) {
		if (w_freq_val > 7) {
			w_freq_val = 7;
			slot_freq = utf8_display_width(lbl_freq) + 2 + w_freq_val;
		}
	}

	x_freq = x_band + slot_band + gap;
	x_mode = x_freq + slot_freq + gap;
	x_date = x_mode + slot_mode + gap;
	s_contest_band_value_col = x_band + 4 + 2;
	s_contest_date_visible = (x_date + date_total <= x_time &&
				  x_date + date_total - 1 <= row2_right) ? 1 : 0;

	int band_fc = view->contest_invalid_band ? CP_SW_BAD : 0;
	int band_fa = view->contest_invalid_band ? (A_BOLD | A_BLINK) : 0;
	draw_contest_slot(input_top + 2, x_band, "Band", qso->band, "", w_band_val,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_BAND),
			  0, band_fc, band_fa, cur_y, cur_x);
	draw_contest_slot(input_top + 2, x_freq, lbl_freq, qso->freq, "", w_freq_val,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_FREQ),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	int mode_fc = view->contest_invalid_mode ? CP_SW_BAD : 0;
	int mode_fa = view->contest_invalid_mode ? (A_BOLD | A_BLINK) : 0;
	draw_contest_slot(input_top + 2, x_mode, "Mode", qso->mode, "", w_mode_val,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_MODE),
			  field_cursor_pos, mode_fc, mode_fa, cur_y, cur_x);

	if (s_contest_date_visible) {
		draw_contest_slot(input_top + 2, x_date, lbl_date, qso->date, "", 10,
				  (focus_mode == FOCUS_INPUT && active_field == FLD_DATE),
				  field_cursor_pos, 0, 0, cur_y, cur_x);
	}

	draw_contest_slot(input_top + 2, x_time, lbl_time, qso->time_utc, "", 5,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_TIME),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	/* Inre rad 3: Notering (FLD_COMM) + QRB/bäring eller DXCC till höger */
	char info_txt[64] = "";
	int info_attr = COLOR_PAIR(CP_LOG_ROW);
	if (cs->rule.has_grid_rcvd && view->qrb_str && strcmp(view->qrb_str, "-") != 0) {
		if (view->quj_str && strcmp(view->quj_str, "-") != 0) {
			snprintf(info_txt, sizeof(info_txt), "%s %s", view->qrb_str, view->quj_str);
		} else {
			copy_str(info_txt, sizeof(info_txt), view->qrb_str);
		}
		info_attr = COLOR_PAIR(CP_STATUS_OK) | A_BOLD;
	} else {
		copy_str(info_txt, sizeof(info_txt), dxcc_display_name(qso->dxcc));
		info_attr = COLOR_PAIR(CP_LOG_ROW);
	}
	int info_w = utf8_display_width(info_txt);
	int info_max = form_w / 3;
	if (info_max > 24) info_max = 24;
	if (info_w > info_max) info_w = info_max;

	const char *lbl_note = i18n(MSG_FLD_NOTE_SHORT);
	int lw_note = utf8_display_width(lbl_note) + 2;
	int x_comm = main_x + 2;
	int w_comm = form_w - 4 - lw_note - (info_w > 0 ? info_w + 2 : 0);
	if (w_comm < 8) w_comm = 8;
	if (w_comm > 64) w_comm = 64;
	draw_contest_slot(input_top + 3, x_comm, lbl_note, qso->comment, "", w_comm,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_COMM),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	if (info_w > 0 && x_comm + lw_note + w_comm + 2 <= main_x + form_w - 2 - info_w) {
		char info_clip[64];
		utf8_pad_or_clip(info_clip, sizeof(info_clip), info_txt, info_w, 0);
		attron(info_attr);
		mvprintw(input_top + 3, main_x + form_w - 2 - info_w, "%s", info_clip);
		attroff(info_attr);
	}

	/* Inre rad 4: Check Partial / Körd på, eller ordningshint vid fokus i Sänt/Mott */
	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(input_top + 4, main_x + 1, ' ', form_w - 2);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	if (focus_mode == FOCUS_INPUT && (active_field == FLD_RSTS || active_field == FLD_RSTR)) {
		char hint[128];
		contest_format_hint(active_field == FLD_RSTS ? cs->rule.sent_tpl : cs->rule.rcvd_tpl,
				    active_field == FLD_RSTS ? view->contest_sent : view->contest_rcvd,
				    hint, sizeof(hint));
		char hclip[160];
		utf8_pad_or_clip(hclip, sizeof(hclip), hint, form_w - 4, 0);
		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(input_top + 4, main_x + 2, "%s", hclip);
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
	} else {
		ContestCheckPartial cp;
		contest_check_partial(log_list, qso->call, &cp);
		char left_line[160] = "";
		if (cp.match_count > 0) {
			copy_str(left_line, sizeof(left_line), "Match: ");
			for (int m = 0; m < cp.match_count; ++m) {
				char seg[64];
				if (cp.match_bands[m][0]) {
					snprintf(seg, sizeof(seg), "%s(%s) ", cp.matches[m], cp.match_bands[m]);
				} else {
					snprintf(seg, sizeof(seg), "%s ", cp.matches[m]);
				}
				size_t cur_l = strlen(left_line);
				if (cur_l + strlen(seg) + 1 < sizeof(left_line)) {
					copy_str(left_line + cur_l, sizeof(left_line) - cur_l, seg);
				}
			}
		} else {
			snprintf(left_line, sizeof(left_line), i18n(MSG_CONTEST_HINT_LINE),
				 cs->rule.rcvd_tpl);
		}
		char wb_str[128] = "";
		int wb_w = 0;
		if (cp.worked_bands[0] != '\0') {
			snprintf(wb_str, sizeof(wb_str), i18n(MSG_CONTEST_WORKED_ON), cp.worked_bands);
			wb_w = utf8_display_width(wb_str);
		}
		int right_res = (wb_w > 0) ? (wb_w + 3) : 0;
		int max_left = form_w - 4 - right_res;
		if (max_left > 4) {
			char lclip[160];
			utf8_pad_or_clip(lclip, sizeof(lclip), left_line, max_left, 0);
			attron(COLOR_PAIR(cp.match_count > 0 ? CP_TITLE : CP_LABEL));
			mvprintw(input_top + 4, main_x + 2, "%s", lclip);
			attroff(COLOR_PAIR(cp.match_count > 0 ? CP_TITLE : CP_LABEL));
		}
		if (wb_w > 0 && form_w > 30) {
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(input_top + 4, main_x + form_w - 2 - wb_w, "%s", wb_str);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}
	}

	/* Dynamisk S-meter / TX-effektmätare i Contest-läge */
	if (smeter_rows > 0) {
		RigSnapshot rsnap;
		rig_cat_get_snapshot(&rsnap);
		draw_smeter_widget(input_top + 5, main_x, main_w, &rsnap);
	}

	/* Registrera klickytor för Contest-fälten */
	hb->fields[FLD_CALL] = (UiRect1D){ input_top + 1, x_call, x_call + lw_call + w_call };
	hb->fields[FLD_RSTS] = (UiRect1D){ input_top + 1, x_sent, x_sent + lw_sent + w_sent };
	hb->fields[FLD_RSTR] = (UiRect1D){ input_top + 1, x_rcvd, x_rcvd + lw_rcvd + w_rcvd };
	hb->fields[FLD_BAND] = (UiRect1D){ input_top + 2, x_band, x_band + slot_band };
	hb->fields[FLD_FREQ] = (UiRect1D){ input_top + 2, x_freq, x_freq + slot_freq };
	hb->fields[FLD_MODE] = (UiRect1D){ input_top + 2, x_mode, x_mode + slot_mode };
	if (s_contest_date_visible) {
		hb->fields[FLD_DATE] = (UiRect1D){ input_top + 2, x_date, x_date + date_total };
	} else {
		hb->fields[FLD_DATE].y = -1;
	}
	hb->fields[FLD_TIME] = (UiRect1D){ input_top + 2, x_time, x_time + time_total };
	hb->fields[FLD_COMM] = (UiRect1D){ input_top + 3, x_comm, x_comm + lw_note + w_comm };
	} else {
		hb->valid = 1;
	}

	/* 3. Förenklad 1-raders Contest-loggtabell (senast loggade QSO överst) */
	UiKeyBarContext kb_rows_ctx;
	tui_populate_main_keybar_context(&kb_rows_ctx, view);
	int keybar_rows = tui_keybar_rows(&kb_rows_ctx, COLS);
	int show_sw = view->display_mode ? 1 : (st == NULL || st->show_space_weather);
	int sw_reserved = (show_sw && LINES >= 26) ? 5 : 0;
	int log_top = input_top + input_h;
	int log_h = LINES - log_top - keybar_rows - sw_reserved;
	if (log_h < 4) log_h = 4;

	char log_title[128];
	const char *db_base = get_path_basename(LOG_FILE);
	if (search_filter && search_filter[0] != '\0') {
		snprintf(log_title, sizeof(log_title), i18n(MSG_CONTEST_LOG_TITLE_FLT), db_base, search_filter);
	} else {
		snprintf(log_title, sizeof(log_title), i18n(MSG_CONTEST_LOG_TITLE), db_base);
	}
	draw_box_with_title(log_top, main_x, log_h, main_w, log_title, (!view->display_mode && focus_mode == FOCUS_LOG));
	hb->log_box = (UiBoxRect){ log_top, log_top + log_h - 1, main_x, main_x + main_w - 1 };

	int max_entries = (int)log_list->count > 0 ? (int)log_list->count : 1;
	int *filtered_indices = malloc((size_t)max_entries * sizeof(int));
	int filtered_count = filtered_indices ? build_filtered_indices(log_list, search_filter, filtered_indices, max_entries) : 0;

	int log_avail_rows = log_h - 3;
	if (log_avail_rows < 1) log_avail_rows = 1;

	if (filtered_count <= 0) {
		*log_scroll_offset = 0;
		selected_log_pos = 0;
	} else {
		if (selected_log_pos < 0) selected_log_pos = 0;
		if (selected_log_pos >= filtered_count) selected_log_pos = filtered_count - 1;
		if (*log_scroll_offset < 0) *log_scroll_offset = 0;
		if (*log_scroll_offset >= filtered_count) *log_scroll_offset = filtered_count - 1;
		if (focus_mode == FOCUS_LOG) {
			if (selected_log_pos < *log_scroll_offset) *log_scroll_offset = selected_log_pos;
			if (selected_log_pos >= *log_scroll_offset + log_avail_rows) {
				*log_scroll_offset = selected_log_pos - log_avail_rows + 1;
			}
		}
	}

	int show_qrb = cs->rule.has_grid_rcvd && (main_w >= 72);
	int show_pts = (cs->rule.score_model != CONTEST_SCORE_NONE) && (main_w >= 68);
	int show_op  = (main_w >= 86);
	int col_num  = main_x + 2;
	int col_date = col_num + 7;
	int col_time = col_date + 7;
	int col_call = col_time + 5;
	int col_band = col_call + 11;
	int col_mode = col_band + 6;
	int col_sent = col_mode + 5;

	/* Dynamisk kolumnbredd för Sänt & Mottaget utifrån faktiskt innehåll; ledigt utrymme samlas till höger */
	int max_sent_w = 6; /* minst plats för "Sänt" + marginal */
	int max_rcvd_w = 8; /* minst plats för "Mottaget" */
	int scan_start = (filtered_count <= 2000) ? 0 : *log_scroll_offset;
	int scan_end = (filtered_count <= 2000) ? filtered_count : (*log_scroll_offset + log_avail_rows);
	if (scan_end > filtered_count) scan_end = filtered_count;
	for (int si = scan_start; si < scan_end; ++si) {
		const QSO *item = &log_list->items[filtered_indices[si]];
		char s_tmp[96], r_tmp[96];
		contest_format_qso_sent(&cs->rule, item, s_tmp, sizeof(s_tmp));
		contest_format_qso_rcvd(&cs->rule, item, r_tmp, sizeof(r_tmp));
		int sw = utf8_display_width(s_tmp);
		int rw = utf8_display_width(r_tmp);
		if (sw > max_sent_w) max_sent_w = sw;
		if (rw > max_rcvd_w) max_rcvd_w = rw;
	}

	int qrb_res = show_qrb ? 9 : 0; /* 2 blanksteg + 7 tecken QRB */
	int pts_res = show_pts ? 7 : 0; /* 2 blanksteg + 5 tecken Poäng */
	int op_res  = show_op  ? 10 : 0; /* 2 blanksteg + 8 tecken OP */
	int avail_exch = (main_x + main_w - 2 - qrb_res - pts_res - op_res) - col_sent;
	if (avail_exch < 0)
		avail_exch = 0;

	int col_gap = 2;
	int w_col_sent = max_sent_w;
	int w_col_rcvd = max_rcvd_w;
	if (w_col_sent + col_gap + w_col_rcvd > avail_exch) {
		int budget = avail_exch - col_gap;
		int total_req;

		if (budget < 2)
			budget = (avail_exch > 0) ? avail_exch : 0;
		total_req = w_col_sent + w_col_rcvd;
		w_col_sent = (total_req > 0) ? (w_col_sent * budget / total_req) : (budget / 2);
		if (w_col_sent < 1)
			w_col_sent = (budget > 0) ? 1 : 0;
		w_col_rcvd = budget - w_col_sent;
		if (w_col_rcvd < 1 && budget > 1) {
			w_col_rcvd = 1;
			w_col_sent = budget - 1;
		}
		if (w_col_sent < 0)
			w_col_sent = 0;
		if (w_col_rcvd < 0)
			w_col_rcvd = 0;
	}
	int col_rcvd = col_sent + w_col_sent + col_gap;
	int col_pts  = main_x + main_w - 2 - 5;
	int col_op   = show_pts ? (col_pts - 2 - 8) : (main_x + main_w - 2 - 8);
	int qrb_right_limit = show_op ? (col_op - 2) : (show_pts ? (col_pts - 2) : (main_x + main_w - 2));
	int col_qrb  = col_rcvd + w_col_rcvd + col_gap;
	if (show_qrb && col_qrb + 7 > qrb_right_limit) {
		/* Dra inte QRB vänster över mottaget utbyte; dölj hellre kolumnen. */
		if (col_rcvd + w_col_rcvd + col_gap + 7 <= qrb_right_limit)
			col_qrb = qrb_right_limit - 7;
		else
			show_qrb = 0;
	}
	if (show_qrb && col_qrb < col_rcvd + w_col_rcvd)
		show_qrb = 0;

	int *row_pts = NULL;
	int *row_dupe = NULL;
	if (show_pts && log_list->count > 0) {
		row_pts = calloc(log_list->count, sizeof(int));
		row_dupe = calloc(log_list->count, sizeof(int));
		if (row_pts && row_dupe) {
			contest_compute_row_points(cs, st, log_list, row_pts, row_dupe);
		}
	}

	attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	mvhline(log_top + 1, main_x + 1, ' ', main_w - 2);
	mvprintw(log_top + 1, col_num,  "    #");
	{
		char date_hdr[16];
		int date_gap = col_time - col_date;

		if (date_gap < 1)
			date_gap = 1;
		utf8_pad_or_clip(date_hdr, sizeof(date_hdr), i18n(MSG_FLD_DATE_SHORT), date_gap, 0);
		mvprintw(log_top + 1, col_date, "%s", date_hdr);
	}
	mvprintw(log_top + 1, col_time, "%s", i18n(MSG_FLD_TIME));
	mvprintw(log_top + 1, col_call, "%s", i18n(MSG_FLD_CALL));
	mvprintw(log_top + 1, col_band, "Band");
	mvprintw(log_top + 1, col_mode, "Mode");
	{
		char hdr_s[64], hdr_r[64];
		utf8_pad_or_clip(hdr_s, sizeof(hdr_s), i18n(MSG_FLD_SENT), w_col_sent, 1);
		utf8_pad_or_clip(hdr_r, sizeof(hdr_r), i18n(MSG_FLD_RCVD), w_col_rcvd, 1);
		mvprintw(log_top + 1, col_sent, "%s", hdr_s);
		mvprintw(log_top + 1, col_rcvd, "%s", hdr_r);
	}
	if (show_qrb) mvprintw(log_top + 1, col_qrb, "%7s", "QRB");
	if (show_op)  mvprintw(log_top + 1, col_op,  "%-8s", "OP");
	if (show_pts) {
		char hdr_p[32];
		utf8_pad_or_clip(hdr_p, sizeof(hdr_p), i18n(MSG_CONTEST_COL_PTS), 5, 1);
		mvprintw(log_top + 1, col_pts, "%s", hdr_p);
	}
	attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);

	int64_t hl_now_ms = view->display_mode ? tui_now_ms() : 0;
	int row_i = 0;
	for (int f_idx = *log_scroll_offset; row_i < log_avail_rows && f_idx < filtered_count; ++f_idx, ++row_i) {
		int row_y = log_top + 2 + row_i;
		if (row_y >= 0 && row_y < UI_MAX_HIT_ROWS) hb->log_row_pos[row_y] = f_idx;
		int actual_idx = filtered_indices[f_idx];
		const QSO *item = &log_list->items[actual_idx];

		int is_sel = (!view->display_mode && focus_mode == FOCUS_LOG && f_idx == selected_log_pos);
		int is_mrk = (!view->display_mode && item->marked);
		int is_hl  = (view->display_mode && display_highlight_is_active(view->display_highlights, item, hl_now_ms));
		int r_col = is_sel ? CP_LOG_SELECTED : (is_hl ? CP_LOG_GREEN : (is_mrk ? CP_LOG_MARKED : CP_LOG_ROW));
		int r_attr = (is_sel || is_mrk || is_hl) ? A_BOLD : 0;

		attron(COLOR_PAIR(r_col) | r_attr);
		mvhline(row_y, main_x + 1, ' ', main_w - 2);
		mvprintw(row_y, main_x + 1, "%c", is_hl ? '+' : (is_mrk ? '*' : (is_sel ? '>' : ' ')));
		mvprintw(row_y, col_num, "%5d", tui_qso_row_number(log_list, actual_idx));

		char d_str[16], t_str[16], s_str[96], r_str[96], cell[96];
		format_date_yymmdd(item->date, d_str, sizeof(d_str));
		format_time_hhmm(item->time_utc, t_str, sizeof(t_str));
		contest_format_qso_sent(&cs->rule, item, s_str, sizeof(s_str));
		contest_format_qso_rcvd(&cs->rule, item, r_str, sizeof(r_str));

		mvprintw(row_y, col_date, "%-6s", d_str);
		mvprintw(row_y, col_time, "%-4s", t_str);
		mvprintw(row_y, col_call, "%-10.10s", item->call);
		mvprintw(row_y, col_band, "%-5.5s", item->band);
		mvprintw(row_y, col_mode, "%-4.4s", item->mode);
		utf8_pad_or_clip(cell, sizeof(cell), s_str, w_col_sent, 0);
		mvprintw(row_y, col_sent, "%s", cell);
		utf8_pad_or_clip(cell, sizeof(cell), r_str, w_col_rcvd, 0);
		mvprintw(row_y, col_rcvd, "%s", cell);
		if (show_qrb) {
			char qrb_d[16];
			format_qrb_display(item, qrb_d, sizeof(qrb_d));
			mvprintw(row_y, col_qrb, "%7.7s", qrb_d);
		}
		if (show_op) {
			const char *op_d = qso_effective_operator(item, st);
			mvprintw(row_y, col_op, "%-8.8s", op_d);
		}
		if (show_pts && row_pts && row_dupe) {
			if (row_dupe[actual_idx]) {
				if (!is_sel) {
					attroff(COLOR_PAIR(r_col) | r_attr);
					attron(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
					mvprintw(row_y, col_pts, "%5s", "DUPE");
					attroff(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
					attron(COLOR_PAIR(r_col) | r_attr);
				} else {
					mvprintw(row_y, col_pts, "%5s", "DUPE");
				}
			} else {
				mvprintw(row_y, col_pts, "%5d", row_pts[actual_idx]);
			}
		}
		attroff(COLOR_PAIR(r_col) | r_attr);

		if (is_sel) {
			*cur_y = row_y;
			*cur_x = main_x + 1;
		}
	}

	while (row_i < log_avail_rows) {
		attron(COLOR_PAIR(CP_MAIN_BG));
		mvhline(log_top + 2 + row_i, main_x + 1, ' ', main_w - 2);
		attroff(COLOR_PAIR(CP_MAIN_BG));
		row_i++;
	}
	if (row_pts) free(row_pts);
	if (row_dupe) free(row_dupe);
	if (filtered_indices) free(filtered_indices);

	if (view->display_mode) {
		draw_display_peer_inset(log_top, log_h, main_x, main_w);
	}

	if (sw_reserved > 0) {
		int sw_top = log_top + log_h;
		draw_space_weather_box(sw_top, main_x, main_w,
				       contest_effective_grid(cs, st));
	}

	UiKeyBarContext kb_ctx;
	tui_populate_main_keybar_context(&kb_ctx, view);
	tui_draw_keybar(&kb_ctx);
	curs_set((view->display_mode || band_selecting || focus_mode == FOCUS_CLUSTER) ? 0 : 1);
	move(*cur_y, *cur_x);
	refresh();
}
