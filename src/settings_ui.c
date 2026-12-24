/**
 * @file settings_ui.c
 * @brief Ritning av F12-dialogen, tema-dropdown och export-dialog.
 *
 * Fältindex (SET_FLD_*) och de hjälpfunktioner som inställningsmodalen
 * anropar är deklarerade i settings.h.
 */

#include "settings.h"
#include "db.h"
#include "net_sync.h"
#include "rig_cat.h"
#include "tui.h"
#include "util.h"
#include "file_dialog.h"
#include "version.h"
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static UiBoxRect s_settings_hit[STATION_FIELD_COUNT];

/**
 * @brief Returnerar fältindex för en musposition i F12, eller -1 om ingen träff.
 */
int settings_hit_test(int y, int x)
{
	for (int i = 0; i < STATION_FIELD_COUNT; ++i) {
		if (s_settings_hit[i].y1 >= 0 &&
		    y >= s_settings_hit[i].y1 && y <= s_settings_hit[i].y2 &&
		    x >= s_settings_hit[i].x1 && x <= s_settings_hit[i].x2) {
			return i;
		}
	}
	return -1;
}


/**
 * @brief Returnerar 1 om angivet fältindex i F12 är ett redigerbart textfält.
 */
int is_settings_text_field(int idx)
{
	return (idx >= SET_FLD_CALL && idx <= SET_FLD_EMAIL) ||
	       (idx >= SET_FLD_QRZ_USER && idx <= SET_FLD_QRZ_API);
}

/**
 * @brief Returnerar 1 om angivet fältindex i F12 är ett reglage (< värde >).
 */
int is_settings_toggle_field(int idx)
{
	return idx == SET_FLD_QRZ_MODE || idx == SET_FLD_QRZ_LOG ||
	       (idx >= SET_FLD_AUTO_RST && idx <= SET_FLD_LANGUAGE);
}

/**
 * @brief Ritar en grupprubrik (t.ex. "── Min Station ──") i en kolumn på inställningssidan.
 */
void draw_settings_group_header(int y, int x1, int col_w, const char *title)
{
	if (y < 2 || y >= LINES - 2 || col_w < 12) return;
	attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
	mvhline(y, x1, ACS_HLINE, col_w);
	int tlen = utf8_display_width(title);
	if (tlen + 4 <= col_w) {
		mvprintw(y, x1 + 2, " %s ", title);
	}
	attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
}

/**
 * @brief Ritar en reglagerad (< värde >) med dynamisk fältbredd i inställningsdialogen (F12).
 */
void draw_settings_toggle_row(int y, int colon_col, int fcol, int val_w,
				     const char *label, const char *value,
				     int is_active, int *cur_y, int *cur_x)
{
	if (y < 0) return;
	attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
	mvprintw(y, colon_col - utf8_display_width(label), "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

	int inner_w = val_w - 4;
	if (inner_w < 6) inner_w = 6;
	char clipped[64];
	utf8_pad_or_clip(clipped, sizeof(clipped), value, inner_w, 0);

	int pair = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(pair) | A_BOLD);
	mvprintw(y, fcol, "< %s >", clipped);
	attroff(COLOR_PAIR(pair) | A_BOLD);
	if (is_active) {
		*cur_y = y;
		*cur_x = fcol + 2;
	}
}

/**
 * @brief Ritar en åtgärdsrad ([ text ]) med dynamisk fältbredd i inställningsdialogen (F12).
 */
void draw_settings_action_row(int y, int colon_col, int fcol, int val_w,
				     const char *label, const char *hint,
				     int is_active, int warn_when_active,
				     int *cur_y, int *cur_x)
{
	if (y < 0) return;
	attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
	mvprintw(y, colon_col - utf8_display_width(label), "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

	int inner_w = val_w - 4;
	if (inner_w < 6) inner_w = 6;
	char clipped[96];
	utf8_pad_or_clip(clipped, sizeof(clipped), hint, inner_w, 0);

	int pair = is_active ? (warn_when_active ? CP_STATUS_WARN : CP_FIELD_ACTIVE) : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(pair) | A_BOLD);
	mvprintw(y, fcol, "[ %s ]", clipped);
	attroff(COLOR_PAIR(pair) | A_BOLD);
	if (is_active) {
		*cur_y = y;
		*cur_x = fcol + 2;
	}
}

/**
 * @brief Ritar ett enskilt fält (idx 0..STATION_FIELD_COUNT-1) på given rad och kolumngeometri.
 */
static void draw_settings_field_item(int idx, int y, int col_x, int col_w,
				     int colon_col, int fcol, int fw,
				     const StationSettings *edit, int active, int cursor_pos,
				     const QSOList *log_list, int marked_count,
				     int new_count, int unhandled_count,
				     int *cur_y, int *cur_x)
{
	if (y < 2 || y >= LINES - 2) return;

	if (idx >= 0 && idx < STATION_FIELD_COUNT) {
		s_settings_hit[idx].y1 = y;
		s_settings_hit[idx].y2 = y;
		s_settings_hit[idx].x1 = col_x;
		s_settings_hit[idx].x2 = col_x + col_w - 1;
	}

	int is_act = (active == idx);
	switch (idx) {
	case SET_FLD_CALL:
		draw_field_aligned(y, colon_col, i18n(MSG_FLD_CALL), edit->call, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_NAME:
		draw_field_aligned(y, colon_col, i18n(MSG_FLD_NAME), edit->name, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_QTH:
		draw_field_aligned(y, colon_col, "QTH", edit->qth, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_GRID:
		draw_field_aligned(y, colon_col, i18n(MSG_FLD_LOCATOR), edit->gridsquare, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_TIMEZONE:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_TIMEZONE), edit->timezone, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_CQ_ZONE:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_CQ_ZONE), edit->cq_zone, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_ITU_ZONE:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_ITU_ZONE), edit->itu_zone, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_STATE:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_STATE), edit->state, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_DISTRICT:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_DISTRICT), edit->district, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_COUNTY:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_COUNTY), edit->county, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_CLUB:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_CLUB), edit->club, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_EMAIL:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_EMAIL), edit->email, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_QRZ_USER:
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_USER), edit->qrz_username, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_QRZ_PASS: {
		char disp[64] = "";
		if (is_act) copy_str(disp, sizeof(disp), edit->qrz_password);
		else if (edit->qrz_password[0] != '\0') copy_str(disp, sizeof(disp), "**********");
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_PASS), disp, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_API: {
		char disp[64] = "";
		if (is_act) copy_str(disp, sizeof(disp), edit->qrz_api_key);
		else if (edit->qrz_api_key[0] != '\0') copy_str(disp, sizeof(disp), "**********");
		draw_field_aligned(y, colon_col, i18n(MSG_SET_LBL_API_KEY), disp, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_MODE: {
		const char *txt = (edit->qrz_enabled == QRZ_MODE_AUTO) ? "Auto" :
				  (edit->qrz_enabled == QRZ_MODE_MANUAL) ? i18n(MSG_SET_VAL_MANUAL) : i18n(MSG_SET_VAL_OFF);
		draw_settings_toggle_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_AUTO_LOOKUP), txt, is_act, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_LOG: {
		const char *txt = (edit->qrz_log_enabled == QRZ_LOG_AUTO) ? i18n(MSG_SET_VAL_AUTO) :
				  (edit->qrz_log_enabled == QRZ_LOG_MANUAL) ? i18n(MSG_SET_VAL_MANUAL) : i18n(MSG_SET_VAL_OFF);
		draw_settings_toggle_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_DIRECT_LOG), txt, is_act, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_SYNC_UP: {
		char hint[64];
		snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_QRZ_UP), unhandled_count);
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_QRZ_UP), hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_SYNC_DOWN:
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_QRZ_DOWN), i18n(MSG_SET_HINT_QRZ_DOWN), is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_RIG_CAT: {
		if (!rig_cat_has_hamlib()) {
			draw_settings_action_row(y, colon_col, fcol, fw, "Radio (CAT)", i18n(MSG_SET_HINT_NO_HAMLIB), is_act, 0, cur_y, cur_x);
		} else if (edit->rig.enabled) {
			int dm = (edit->rig.conn_type == RIG_CONN_TYPE_RIGCTLD) ? RIG_MODEL_ID_NETRIGCTL :
				 (edit->rig.conn_type == RIG_CONN_TYPE_FLRIG) ? RIG_MODEL_ID_FLRIG :
				 edit->rig.model_id;
			char mname[48];
			rig_cat_lookup_model_name(dm, mname, sizeof(mname));
			RigSnapshot rsnap;
			rig_cat_get_snapshot(&rsnap);
			char hint[96];
			if (rsnap.state == RIG_CONN_LOCKED) {
				snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_CAT_LOCKED), mname);
			} else {
				snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_CAT_ON), mname);
			}
			draw_settings_action_row(y, colon_col, fcol, fw, "Radio (CAT)", hint, is_act, 0, cur_y, cur_x);
		} else {
			draw_settings_action_row(y, colon_col, fcol, fw, "Radio (CAT)", i18n(MSG_SET_HINT_OFF_CFG), is_act, 0, cur_y, cur_x);
		}
		break;
	}
	case SET_FLD_NET_SYNC: {
		char hint[96];
		if (edit->net_sync.enabled) {
			int udp_p = edit->net_sync.port > 0 ? edit->net_sync.port : NET_SYNC_DEFAULT_PORT;
			int tcp_p = edit->net_sync.tcp_port > 0 ? edit->net_sync.tcp_port : (udp_p + 1);
			if (edit->net_sync.bind_addr[0]) {
				snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_LAN_BIND), edit->net_sync.bind_addr, udp_p, tcp_p);
			} else {
				snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_LAN_ON), udp_p, tcp_p);
			}
		} else {
			copy_str(hint, sizeof(hint), i18n(MSG_SET_HINT_OFF_CFG));
		}
		draw_settings_action_row(y, colon_col, fcol, fw, "Multi-op LAN", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_THEME: {
		int t_idx = (edit->theme >= 0 && edit->theme < THEME_COUNT) ? edit->theme : THEME_DEFAULT;
		char hint[64];
		snprintf(hint, sizeof(hint), "%s v", theme_display_name(t_idx));
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_THEME), hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_CUSTOM_THEME:
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_CUSTOM_THEME), i18n(MSG_SET_HINT_OPEN_EDITOR), is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_AUTO_RST:
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Auto RST 59", edit->auto_rst_59 ? i18n(MSG_SET_VAL_ON) : i18n(MSG_SET_VAL_OFF), is_act, cur_y, cur_x);
		break;
	case SET_FLD_FILTER_LOG:
		draw_settings_toggle_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_FILTER_LOG), edit->filter_log ? i18n(MSG_SET_VAL_ON) : i18n(MSG_SET_VAL_OFF), is_act, cur_y, cur_x);
		break;
	case SET_FLD_SHOW_STATS:
		draw_settings_toggle_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_STATS_BOX), edit->show_stats ? i18n(MSG_SET_VAL_ON) : i18n(MSG_SET_VAL_OFF), is_act, cur_y, cur_x);
		break;
	case SET_FLD_SHOW_SW:
		draw_settings_toggle_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_SW), edit->show_space_weather ? i18n(MSG_SET_VAL_ON) : i18n(MSG_SET_VAL_OFF), is_act, cur_y, cur_x);
		break;
	case SET_FLD_SHOW_SMETER: {
		const char *sm_txt = (edit->show_smeter == SMETER_MODE_OFF) ? i18n(MSG_SET_VAL_OFF) :
				     (edit->show_smeter == SMETER_MODE_DX) ? i18n(MSG_SET_VAL_SMETER_DX) :
				     (edit->show_smeter == SMETER_MODE_CONTEST) ? i18n(MSG_SET_VAL_SMETER_CT) :
				     i18n(MSG_SET_VAL_SMETER_BOTH);
		draw_settings_toggle_row(y, colon_col, fcol, fw, "S-meter", sm_txt, is_act, cur_y, cur_x);
		break;
	}
	case SET_FLD_MOUSE:
		draw_settings_toggle_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_MOUSE), edit->mouse_enabled ? i18n(MSG_SET_VAL_ON) : i18n(MSG_SET_VAL_OFF), is_act, cur_y, cur_x);
		break;
	case SET_FLD_LANGUAGE:
		draw_settings_toggle_row(y, colon_col, fcol, fw,
					 i18n(MSG_SET_LANGUAGE),
					 i18n_lang_name(edit->language),
					 is_act, cur_y, cur_x);
		break;
	case SET_FLD_DB_NAME:
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_ACTIVE_DB),
					 edit->db_name[0] ? edit->db_name : DEFAULT_LOG_NAME,
					 is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_DB_PICK:
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_SWITCH_DB), i18n(MSG_SET_HINT_BROWSE), is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_DB_BACKUP:
		draw_settings_action_row(y, colon_col, fcol, fw, "Backup DB", i18n(MSG_SET_HINT_BACKUP), is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_CONTEST_MODE: {
		char cm_en[16] = "", cm_rule[128] = "", hint[64];
		if (db_is_open() && db_get_meta("contest_enabled", cm_en, sizeof(cm_en)) == 1 && atoi(cm_en) == 1) {
			db_get_meta("contest_rule", cm_rule, sizeof(cm_rule));
			snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_CONTEST_ON), cm_rule[0] ? cm_rule : "Contest");
		} else {
			copy_str(hint, sizeof(hint), i18n(MSG_SET_HINT_CONTEST_OFF));
		}
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_CONTEST), hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_IMPORT_ADIF:
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_IMPORT_ADIF), i18n(MSG_SET_HINT_BROWSE_FILE), is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_EXPORT_ADIF: {
		char hint[64];
		if (marked_count > 0) snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_EXP_MARKED), marked_count);
		else if (log_list && log_list->count > 0 && new_count > 0 && new_count < (int)log_list->count)
			snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_EXP_NEW_TOT), new_count, log_list->count);
		else snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_EXP_ALL), log_list ? log_list->count : 0);
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_EXPORT_ADIF), hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_EXPORT_CSV: {
		char hint[64];
		if (marked_count > 0) snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_CSV_MARKED), marked_count);
		else snprintf(hint, sizeof(hint), i18n(MSG_SET_HINT_CSV_ALL), log_list ? log_list->count : 0);
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_EXPORT_CSV), hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_EXPORT_CABRILLO: {
		char hint[64];
		snprintf(hint, sizeof(hint), "Cabrillo 3.0 (%zu QSO)...", log_list ? log_list->count : 0);
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_EXPORT_CAB), hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_CLEAR_LOG:
		draw_settings_action_row(y, colon_col, fcol, fw, i18n(MSG_SET_LBL_CLEAR_LOG), i18n(MSG_SET_HINT_CLEAR_LOG), is_act, 1, cur_y, cur_x);
		break;
	default:
		break;
	}
}

/**
 * @brief Ritar inställningsfönstret (F12) i 2 kolumner med logiska undergrupper (eller 1 kolumn vid smal terminal).
 */
void draw_settings_dialog_view(const StationSettings *edit, int active, int cursor_pos,
				      const QSOList *log_list, const char *status_msg,
				      int *cur_y, int *cur_x)
{
	int dummy_y = 3, dummy_x = 20;
	if (!cur_y) cur_y = &dummy_y;
	if (!cur_x) cur_x = &dummy_x;

	for (int i = 0; i < STATION_FIELD_COUNT; ++i) {
		s_settings_hit[i].y1 = -1;
		s_settings_hit[i].y2 = -1;
		s_settings_hit[i].x1 = -1;
		s_settings_hit[i].x2 = -1;
	}

	erase();

	if (COLS < MIN_COLS || LINES < MIN_LINES) {
		mvprintw(LINES / 2, 2, i18n(MSG_SET_MIN_SIZE), MIN_COLS, MIN_LINES);
		return;
	}

	draw_top_bar(edit);
	draw_box_with_title(1, 0, LINES - 2, COLS, i18n(MSG_SET_TITLE), 1);

	int marked_count = 0, new_count = 0, unhandled_count = 0;
	if (log_list != NULL) {
		for (size_t i = 0; i < log_list->count; ++i) {
			if (log_list->items[i].marked) marked_count++;
			if (log_list->items[i].handled == 0) {
				new_count++;
				unhandled_count++;
			}
		}
	}

	int footer_rows = (LINES >= 27) ? 3 : (LINES >= 24) ? 2 : 1;
	int content_top = (LINES >= 26) ? 3 : 2;
	int content_bottom = LINES - 2 - footer_rows;
	int avail_rows = content_bottom - content_top + 1;
	if (avail_rows < 1) avail_rows = 1;

	int two_cols = (COLS >= 92);

	if (two_cols) {
		/* 2-kolumnslayout med vertikal skiljelinje och logiska grupprubriker */
		int mid_x = COLS / 2;
		int left_x = 2;
		int left_w = mid_x - 3;
		int right_x = mid_x + 2;
		int right_w = COLS - right_x - 2;

		int label_w = 15;
		int l_colon = left_x + label_w;
		int l_fcol = l_colon + 2;
		int l_fw = left_w - label_w - 3;
		if (l_fw > 30) l_fw = 30;
		if (l_fw < 14) l_fw = 14;

		int r_colon = right_x + label_w;
		int r_fcol = r_colon + 2;
		int r_fw = right_w - label_w - 3;
		if (r_fw > 30) r_fw = 30;
		if (r_fw < 14) r_fw = 14;

		/* Rita subtil vertikal skiljelinje mellan kolumnerna */
		attron(COLOR_PAIR(CP_BORDER));
		for (int ry = content_top; ry <= content_bottom; ++ry) {
			mvaddch(ry, mid_x, ACS_VLINE);
		}
		attroff(COLOR_PAIR(CP_BORDER));

		int gap = (avail_rows >= 23) ? 1 : 0;

		/* Vänster kolumn: Min Station, Radio (CAT), Databas & Backup */
		typedef struct {
			int field_idx;      /* -1 = grupprubrik, -2 = tom rad */
			const char *title;
		} ColRow;

		ColRow left_rows[28];
		int lc = 0;
		left_rows[lc++] = (ColRow){ -1, i18n(MSG_SET_GRP_STATION) };
		for (int i = SET_FLD_CALL; i <= SET_FLD_EMAIL; ++i) left_rows[lc++] = (ColRow){ i, NULL };
		if (gap) left_rows[lc++] = (ColRow){ -2, NULL };
		left_rows[lc++] = (ColRow){ -1, "Radio (CAT)" };
		left_rows[lc++] = (ColRow){ SET_FLD_RIG_CAT, NULL };
		if (gap) left_rows[lc++] = (ColRow){ -2, NULL };
		left_rows[lc++] = (ColRow){ -1, i18n(MSG_SET_GRP_DB) };
		for (int i = SET_FLD_DB_NAME; i <= SET_FLD_DB_BACKUP; ++i) left_rows[lc++] = (ColRow){ i, NULL };
		if (gap) left_rows[lc++] = (ColRow){ -2, NULL };
		left_rows[lc++] = (ColRow){ -1, i18n(MSG_SET_GRP_CONTEST) };
		left_rows[lc++] = (ColRow){ SET_FLD_CONTEST_MODE, NULL };
		left_rows[lc++] = (ColRow){ SET_FLD_NET_SYNC, NULL };

		int l_scroll = 0;
		if (active < SET_LEFT_COL_COUNT && lc > avail_rows) {
			for (int r = 0; r < lc; ++r) {
				if (left_rows[r].field_idx == active) {
					if (r >= avail_rows) l_scroll = r - avail_rows + 1;
					break;
				}
			}
		}
		for (int r = 0; r < avail_rows && (l_scroll + r) < lc; ++r) {
			int y = content_top + r;
			ColRow cr = left_rows[l_scroll + r];
			if (cr.field_idx == -1) {
				draw_settings_group_header(y, left_x, left_w, cr.title);
			} else if (cr.field_idx >= 0) {
				draw_settings_field_item(cr.field_idx, y, left_x, left_w,
							 l_colon, l_fcol, l_fw,
							 edit, active, cursor_pos, log_list,
							 marked_count, new_count, unhandled_count,
							 cur_y, cur_x);
			}
		}
		if (l_scroll > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(1, mid_x - 4, " ^ ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
		if (l_scroll + avail_rows < lc) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(content_bottom + 1, mid_x - 4, " v ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}

		/* Höger kolumn: QRZ.COM, Utseende & Gränssnitt, Import, Export & Logg */
		ColRow right_rows[28];
		int rc = 0;
		right_rows[rc++] = (ColRow){ -1, "QRZ.COM" };
		for (int i = SET_FLD_QRZ_USER; i <= SET_FLD_QRZ_SYNC_DOWN; ++i) right_rows[rc++] = (ColRow){ i, NULL };
		if (gap) right_rows[rc++] = (ColRow){ -2, NULL };
		right_rows[rc++] = (ColRow){ -1, i18n(MSG_SET_GRP_UI) };
		for (int i = SET_FLD_THEME; i <= SET_FLD_LANGUAGE; ++i) right_rows[rc++] = (ColRow){ i, NULL };
		if (gap) right_rows[rc++] = (ColRow){ -2, NULL };
		right_rows[rc++] = (ColRow){ -1, i18n(MSG_SET_GRP_IO) };
		for (int i = SET_FLD_IMPORT_ADIF; i <= SET_FLD_CLEAR_LOG; ++i) right_rows[rc++] = (ColRow){ i, NULL };

		int r_scroll = 0;
		if (active >= SET_LEFT_COL_COUNT && rc > avail_rows) {
			for (int r = 0; r < rc; ++r) {
				if (right_rows[r].field_idx == active) {
					if (r >= avail_rows) r_scroll = r - avail_rows + 1;
					break;
				}
			}
		}
		for (int r = 0; r < avail_rows && (r_scroll + r) < rc; ++r) {
			int y = content_top + r;
			ColRow cr = right_rows[r_scroll + r];
			if (cr.field_idx == -1) {
				draw_settings_group_header(y, right_x, right_w, cr.title);
			} else if (cr.field_idx >= 0) {
				draw_settings_field_item(cr.field_idx, y, right_x, right_w,
							 r_colon, r_fcol, r_fw,
							 edit, active, cursor_pos, log_list,
							 marked_count, new_count, unhandled_count,
							 cur_y, cur_x);
			}
		}
		if (r_scroll > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(1, COLS - 5, " ^ ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
		if (r_scroll + avail_rows < rc) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(content_bottom + 1, COLS - 5, " v ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
	} else {
		/* Smal terminal (< 92 kolumner): 1 kolumn med grupprubriker och vertikal skroll */
		typedef struct {
			int field_idx;
			const char *title;
		} FlatRow;

		FlatRow rows[48];
		int cnt = 0;
		rows[cnt++] = (FlatRow){ -1, i18n(MSG_SET_GRP_STATION) };
		for (int i = SET_FLD_CALL; i <= SET_FLD_EMAIL; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, "Radio (CAT)" };
		rows[cnt++] = (FlatRow){ SET_FLD_RIG_CAT, NULL };
		rows[cnt++] = (FlatRow){ -1, i18n(MSG_SET_GRP_DB) };
		for (int i = SET_FLD_DB_NAME; i <= SET_FLD_DB_BACKUP; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, i18n(MSG_SET_GRP_CONTEST) };
		rows[cnt++] = (FlatRow){ SET_FLD_CONTEST_MODE, NULL };
		rows[cnt++] = (FlatRow){ SET_FLD_NET_SYNC, NULL };
		rows[cnt++] = (FlatRow){ -1, "QRZ.COM" };
		for (int i = SET_FLD_QRZ_USER; i <= SET_FLD_QRZ_SYNC_DOWN; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, i18n(MSG_SET_GRP_UI) };
		for (int i = SET_FLD_THEME; i <= SET_FLD_LANGUAGE; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, i18n(MSG_SET_GRP_IO) };
		for (int i = SET_FLD_IMPORT_ADIF; i <= SET_FLD_CLEAR_LOG; ++i) rows[cnt++] = (FlatRow){ i, NULL };

		int active_row = 0;
		for (int r = 0; r < cnt; ++r) {
			if (rows[r].field_idx == active) {
				active_row = r;
				break;
			}
		}
		int scroll_offset = 0;
		if (cnt > avail_rows && active_row >= avail_rows) {
			scroll_offset = active_row - avail_rows + 1;
		}

		int col_x = 2;
		int col_w = COLS - 4;
		int colon_col = 19;
		int fcol = colon_col + 2;
		int fw = COLS - fcol - 3;
		if (fw > 34) fw = 34;
		if (fw < 14) fw = 14;

		for (int r = 0; r < avail_rows && (scroll_offset + r) < cnt; ++r) {
			int y = content_top + r;
			FlatRow fr = rows[scroll_offset + r];
			if (fr.field_idx == -1) {
				draw_settings_group_header(y, col_x, col_w, fr.title);
			} else if (fr.field_idx >= 0) {
				draw_settings_field_item(fr.field_idx, y, col_x, col_w,
							 colon_col, fcol, fw,
							 edit, active, cursor_pos, log_list,
							 marked_count, new_count, unhandled_count,
							 cur_y, cur_x);
			}
		}

		if (scroll_offset > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(1, COLS - 5, " ^ ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
		if (scroll_offset + avail_rows < cnt) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(LINES - 2, COLS - 5, " v ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
	}

	/* Visa status, bygginformation och kompakt hjälprad nederst i rutan */
	char build_info[128];
#if defined(__clang__)
	snprintf(build_info, sizeof(build_info), i18n(MSG_SET_BUILD_CLANG),
		 APP_VERSION, APP_BUILD_DATE, __clang_version__);
#elif defined(__GNUC__)
	snprintf(build_info, sizeof(build_info), i18n(MSG_SET_BUILD_GCC),
		 APP_VERSION, APP_BUILD_DATE, __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
	snprintf(build_info, sizeof(build_info), i18n(MSG_SET_BUILD_OTHER),
		 APP_VERSION, APP_BUILD_DATE);
#endif

	const char *footer_hint = i18n(MSG_SET_FOOTER_HINT);

	int max_foot_w = COLS - 6;
	if (max_foot_w < 10) max_foot_w = 10;
	char clip_buf[256];

	if (LINES >= 27) {
		if (status_msg != NULL && status_msg[0] != '\0') {
			char sline[256];
			snprintf(sline, sizeof(sline), "Status: %s", status_msg);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), sline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(LINES - 4, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}
		char bline[160];
		snprintf(bline, sizeof(bline), i18n(MSG_SET_BUILD_PREFIX), build_info);
		utf8_pad_or_clip(clip_buf, sizeof(clip_buf), bline, max_foot_w, 0);
		attron(COLOR_PAIR(CP_BORDER));
		mvprintw(LINES - 3, 3, "%s", clip_buf);
		attroff(COLOR_PAIR(CP_BORDER));

		utf8_pad_or_clip(clip_buf, sizeof(clip_buf), footer_hint, max_foot_w, 0);
		mvprintw(LINES - 2, 3, "%s", clip_buf);
	} else if (LINES >= 24) {
		if (status_msg != NULL && status_msg[0] != '\0') {
			char sline[256];
			snprintf(sline, sizeof(sline), "Status: %s", status_msg);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), sline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(LINES - 3, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		} else {
			char bline[160];
			snprintf(bline, sizeof(bline), i18n(MSG_SET_BUILD_PREFIX), build_info);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), bline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_BORDER));
			mvprintw(LINES - 3, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_BORDER));
		}
		utf8_pad_or_clip(clip_buf, sizeof(clip_buf), footer_hint, max_foot_w, 0);
		mvprintw(LINES - 2, 3, "%s", clip_buf);
	} else {
		if (status_msg != NULL && status_msg[0] != '\0') {
			char sline[256];
			snprintf(sline, sizeof(sline), "Status: %s", status_msg);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), sline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(LINES - 2, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		} else if (LINES >= 17) {
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), footer_hint, max_foot_w, 0);
			mvprintw(LINES - 2, 3, "%s", clip_buf);
		}
	}

	UiKeyBarContext kb_ctx;
	memset(&kb_ctx, 0, sizeof(kb_ctx));
	kb_ctx.view = KEYBAR_VIEW_SETTINGS;
	tui_draw_keybar(&kb_ctx);
	curs_set(is_settings_text_field(active) ? 1 : 0);
	move(*cur_y, *cur_x);
}

/**
 * @brief Visar en interaktiv rullgardinsmeny (drop-down lista) för val av färgschema (THEME_COUNT teman).
 * Förhandsgranskar schemat i realtid vid navigering. Bekräfta med Enter/Mellanslag, avbryt med Esc.
 * @param edit Pekare till stationsinställningar som uppdateras vid val.
 * @param log_list Logglistan för bakgrundsritning.
 * @param status_msg Statusmeddelande.
 * @return 0 vid Esc/avbryt, 1 vid bekräftat val (Enter/Mellanslag), 2 vid Tab, 3 vid Shift-Tab.
 */
int run_theme_dropdown(StationSettings *edit, const QSOList *log_list, const char *status_msg)
{
	int orig_theme = edit->theme;
	if (orig_theme < 0 || orig_theme >= THEME_COUNT) {
		orig_theme = THEME_DEFAULT;
	}
	int sel_idx = orig_theme;

	int scroll_offset = 0;
	curs_set(0);

	while (1) {
		int list_w = 35;
		int pop_x = (COLS >= 92) ? (COLS / 2 + 4) : (COLS - list_w) / 2;
		if (pop_x + list_w >= COLS) pop_x = COLS - list_w - 1;
		if (pop_x < 1) pop_x = 1;

		int avail_h = LINES - 6;
		int visible_items = THEME_COUNT;
		if (visible_items + 2 > avail_h) {
			visible_items = avail_h - 2;
			if (visible_items < 4) visible_items = 4;
			if (visible_items > THEME_COUNT) visible_items = THEME_COUNT;
		}
		int list_h = visible_items + 2;
		int pop_y = (LINES - list_h) / 2;
		if (pop_y < 2) pop_y = 2;

		if (sel_idx < scroll_offset) {
			scroll_offset = sel_idx;
		} else if (sel_idx >= scroll_offset + visible_items) {
			scroll_offset = sel_idx - visible_items + 1;
		}
		if (scroll_offset < 0) scroll_offset = 0;
		if (scroll_offset + visible_items > THEME_COUNT) {
			scroll_offset = THEME_COUNT - visible_items;
			if (scroll_offset < 0) scroll_offset = 0;
		}

		draw_settings_dialog_view(edit, SET_FLD_THEME, 0, log_list, status_msg, NULL, NULL);
		curs_set(0);

		/* Rita popup-ram */
		draw_box_with_title(pop_y, pop_x, list_h, list_w, i18n(MSG_SET_THEME_POPUP_TITLE), 1);

		if (scroll_offset > 0) {
			mvprintw(pop_y, pop_x + list_w - 2, "^");
		}
		if (scroll_offset + visible_items < THEME_COUNT) {
			mvprintw(pop_y + list_h - 1, pop_x + list_w - 2, "v");
		}

		for (int i = 0; i < visible_items; ++i) {
			int item_idx = scroll_offset + i;
			if (item_idx >= THEME_COUNT) break;
			int r = pop_y + 1 + i;
			int is_sel = (item_idx == sel_idx);

			char item_buf[64];
			utf8_pad_or_clip(item_buf, sizeof(item_buf), theme_display_name(item_idx), 27, 0);

			if (is_sel) {
				attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				mvprintw(r, pop_x + 1, " > %s < ", item_buf);
				attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
			} else {
				attron(COLOR_PAIR(CP_FIELD_INACTIVE));
				mvprintw(r, pop_x + 1, "   %s   ", item_buf);
				attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
			}
		}

		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y >= pop_y + 1 && mev.y < pop_y + 1 + visible_items &&
					    mev.x >= pop_x && mev.x < pop_x + list_w) {
						int idx = scroll_offset + (mev.y - (pop_y + 1));
						if (idx >= 0 && idx < THEME_COUNT) {
							sel_idx = idx;
							tui_apply_color_theme(sel_idx);
							ch = '\n';
						} else {
							continue;
						}
					} else if (mev.y < pop_y || mev.y >= pop_y + list_h ||
						   mev.x < pop_x || mev.x >= pop_x + list_w) {
						ch = 27;
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == 27) {
			edit->theme = orig_theme;
			tui_apply_color_theme(orig_theme);
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(12)) {
			edit->theme = sel_idx;
			tui_apply_color_theme(sel_idx);
			curs_set(1);
			return 4;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			edit->theme = sel_idx;
			tui_apply_color_theme(sel_idx);
			curs_set(1);
			return 1;
		} else if (ch == '\t') {
			edit->theme = sel_idx;
			tui_apply_color_theme(sel_idx);
			curs_set(1);
			return 2;
		} else if (ch == KEY_BTAB) {
			edit->theme = sel_idx;
			tui_apply_color_theme(sel_idx);
			curs_set(1);
			return 3;
		} else if (ch == KEY_UP || ch == 'k' || ch == 'K') {
			if (sel_idx > 0) sel_idx--;
			else sel_idx = THEME_COUNT - 1;
			tui_apply_color_theme(sel_idx);
		} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
			if (sel_idx + 1 < THEME_COUNT) sel_idx++;
			else sel_idx = 0;
			tui_apply_color_theme(sel_idx);
		} else if (ch == KEY_HOME) {
			sel_idx = 0;
			tui_apply_color_theme(sel_idx);
		} else if (ch == KEY_END) {
			sel_idx = THEME_COUNT - 1;
			tui_apply_color_theme(sel_idx);
		} else if (ch == KEY_PPAGE) {
			sel_idx -= visible_items;
			if (sel_idx < 0) sel_idx = 0;
			tui_apply_color_theme(sel_idx);
		} else if (ch == KEY_NPAGE) {
			sel_idx += visible_items;
			if (sel_idx >= THEME_COUNT) sel_idx = THEME_COUNT - 1;
			tui_apply_color_theme(sel_idx);
		} else if (ch >= '1' && ch <= '9') {
			int target = ch - '1';
			if (target < THEME_COUNT) {
				sel_idx = target;
				tui_apply_color_theme(sel_idx);
			}
		}
	}
}

/**
 * @brief Kör gemensamt exportflöde för ADIF (is_csv=0) och CSV (is_csv=1).
 */
void run_export_dialog(const StationSettings *edit, QSO *qso, const int *editing_index,
			      QSOList *log_list, int is_csv,
			      char *status_msg, size_t status_sz)
{
	const char *fmt_name = is_csv ? "CSV" : "ADIF";
	if (log_list == NULL || log_list->count == 0) {
		copy_str(status_msg, status_sz, i18n(MSG_EXP_EMPTY_LOG));
		return;
	}

	int m_cnt = 0, m_new_cnt = 0, new_cnt = 0, handled_cnt = 0;
	for (size_t i = 0; i < log_list->count; ++i) {
		if (log_list->items[i].marked) {
			m_cnt++;
			if (log_list->items[i].handled == 0) m_new_cnt++;
		}
		if (log_list->items[i].handled == 0) new_cnt++;
		else handled_cnt++;
	}

	int exp_mode = EXPORT_MODE_ALL;
	int only_new = 0;
	char diag_title[128];

	if (m_cnt > 0) {
		exp_mode = EXPORT_MODE_MARKED;
		only_new = (m_new_cnt == m_cnt);
		snprintf(diag_title, sizeof(diag_title), i18n(MSG_EXP_TITLE_MARKED), m_cnt, fmt_name);
	} else if (new_cnt > 0 && handled_cnt > 0) {
		int choice = 0;
		char box_title[64];
		snprintf(box_title, sizeof(box_title), i18n(MSG_EXP_TITLE_FMT), fmt_name);
		while (1) {
			int box_h = 8, box_w = 48;
			int by = (LINES - box_h) / 2;
			int bx = (COLS - box_w) / 2;
			attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
			for (int r = 0; r < box_h; ++r) {
				mvhline(by + r, bx, ' ', box_w);
			}
			draw_box_with_title(by, bx, box_h, box_w, box_title, 1);
			attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
			mvprintw(by + 2, bx + 4, i18n(MSG_EXP_OPT_NEW), new_cnt);
			mvprintw(by + 3, bx + 4, i18n(MSG_EXP_OPT_ALL), log_list->count);
			mvprintw(by + 5, bx + 4, "%s", i18n(MSG_EXP_OPT_CANCEL));
			attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
			refresh();

			wint_t kwch = 0;
			int kres = tui_poll_get_wch(-1, &kwch);
			int k = (kres == ERR) ? ERR : ((kres == KEY_CODE_YES || kwch < 256) ? (int)kwch : -2);
			if (k == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
				continue;
			}
			if (k == 'n' || k == 'N' || k == '\n' || k == '\r' || k == KEY_ENTER) {
				choice = 1;
				break;
			} else if (k == 'a' || k == 'A' || k == 'h' || k == 'H') {
				choice = 2;
				break;
			} else if (k == 27 || k == KEY_F(10) || k == KEY_F(12)) {
				choice = 0;
				break;
			}
		}
		if (choice == 0) {
			snprintf(status_msg, status_sz, i18n(MSG_EXP_CANCELLED), fmt_name);
			return;
		}
		if (choice == 1) {
			exp_mode = EXPORT_MODE_ONLY_NEW;
			only_new = 1;
			snprintf(diag_title, sizeof(diag_title), i18n(MSG_EXP_TITLE_NEW), new_cnt, fmt_name);
		} else {
			exp_mode = EXPORT_MODE_ALL;
			only_new = 0;
			snprintf(diag_title, sizeof(diag_title), i18n(MSG_EXP_TITLE_ALL), log_list->count, fmt_name);
		}
	} else if (new_cnt > 0) {
		exp_mode = EXPORT_MODE_ALL;
		only_new = 1;
		snprintf(diag_title, sizeof(diag_title), i18n(MSG_EXP_TITLE_ALL_NEW), log_list->count, fmt_name);
	} else {
		exp_mode = EXPORT_MODE_ALL;
		only_new = 0;
		snprintf(diag_title, sizeof(diag_title), i18n(MSG_EXP_TITLE_ALL), log_list->count, fmt_name);
	}

	char def_name[PATH_MAX];
	build_default_export_filename_with_ext(def_name, sizeof(def_name), edit, only_new, is_csv ? "csv" : "adi");

	char chosen_path[PATH_MAX] = {0};
	int chosen = run_file_dialog(diag_title, ".", is_csv ? ".csv" : ".adi;.adif", chosen_path, sizeof(chosen_path), 1, def_name);
	if (!chosen || chosen_path[0] == '\0') {
		snprintf(status_msg, status_sz, i18n(MSG_EXP_CANCELLED), fmt_name);
		return;
	}

	char final_path[PATH_MAX];
	copy_str(final_path, sizeof(final_path), chosen_path);
	if (is_csv) {
		const char *ext = strrchr(final_path, '.');
		if (!ext || strcasecmp(ext, ".csv") != 0) {
			if (strlen(final_path) + 4 < sizeof(final_path)) {
				strcat(final_path, ".csv");
			}
		}
	}

	int exported = is_csv ? export_qsos_csv(final_path, log_list, edit, exp_mode)
	: export_qsos_adif(final_path, log_list, edit, exp_mode);
	if (exported < 0) {
		snprintf(status_msg, status_sz, i18n(MSG_EXP_SAVE_ERR), get_path_basename(final_path));
		return;
	}

	if (!is_csv && qso && editing_index && *editing_index >= 0 && (size_t)*editing_index < log_list->count) {
		qso->handled = log_list->items[*editing_index].handled;
	}
	if (exp_mode == EXPORT_MODE_ONLY_NEW) {
		snprintf(status_msg, status_sz, i18n(MSG_EXP_DONE_NEW), exported, get_path_basename(final_path));
	} else if (exp_mode == EXPORT_MODE_MARKED) {
		snprintf(status_msg, status_sz, i18n(MSG_EXP_DONE_MARKED), exported, get_path_basename(final_path));
	} else {
		snprintf(status_msg, status_sz, i18n(MSG_EXP_DONE_ALL), exported, get_path_basename(final_path));
	}
}
