/**
 * @file tui_modal.c
 * @brief Modala dialoger: förloppsruta, bekräftelse, konfigurationsvarning,
 *        operatörsbyte och nätverksstatus.
 */

#include "tui.h"
#include "i18n.h"
#include "net_sync.h"
#include "util.h"
#include <string.h>

/**
 * @brief Ritar en centrerad förlopps-/statusruta mitt på skärmen under längre operationer.
 */
void draw_progress_modal(const char *title, const char *message)
{
	if (stdscr == NULL || isendwin()) return;
	int box_w = 46;
	int box_h = 5;
	int box_y = (LINES - box_h) / 2;
	int box_x = (COLS - box_w) / 2;
	if (box_y < 0) box_y = 0;
	if (box_x < 0) box_x = 0;

	attron(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	for (int r = 0; r < box_h; ++r) {
		mvhline(box_y + r, box_x, ' ', box_w);
	}
	attroff(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	draw_box_with_title(box_y, box_x, box_h, box_w, title, 1);
	if (message != NULL && message[0] != '\0') {
		char clipped[256];
		utf8_pad_or_clip(clipped, sizeof(clipped), message, box_w - 4, 0);
		size_t clen = strlen(clipped);
		while (clen > 0 && clipped[clen - 1] == ' ') clipped[--clen] = '\0';
		int slen = utf8_display_width(clipped);
		int msg_x = box_x + (box_w - slen) / 2;
		if (msg_x < box_x + 2) msg_x = box_x + 2;
		attron(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
		mvprintw(box_y + 2, msg_x, "%s", clipped);
		attroff(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	}
	refresh();
}

/**
 * @brief Visar en modal bekräftelsedialog inför radering av QSO (lokalt och/eller på QRZ.COM).
 * @param allow_local_only 1 för att erbjuda valet [L] Endast lokalt utöver [J] och [N/Esc].
 * @return Användarens val (CONFIRM_CANCEL, CONFIRM_YES eller CONFIRM_LOCAL_ONLY).
 */
ConfirmChoice run_delete_confirm_modal(const char *title,
				       const char *line1,
				       const char *line2,
				       int allow_local_only)
{
	if (stdscr == NULL || isendwin()) return CONFIRM_CANCEL;

	const char *prompt = allow_local_only
		? i18n(MSG_MODAL_DEL_PROMPT_QRZ)
		: i18n(MSG_MODAL_DEL_PROMPT);

	int need_w = utf8_display_width(prompt) + 6;
	if (line1) {
		int w1 = utf8_display_width(line1) + 6;
		if (w1 > need_w) need_w = w1;
	}
	if (line2) {
		int w2 = utf8_display_width(line2) + 6;
		if (w2 > need_w) need_w = w2;
	}
	if (need_w < 50) need_w = 50;
	if (need_w > 70) need_w = 70;
	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (need_w <= COLS - 2) ? need_w : (COLS - 2);
		if (box_w < 30) box_w = 30;
		if (box_w > COLS) box_w = COLS;
		int box_h = (line2 && line2[0] != '\0') ? 8 : 7;
		int by = (LINES - box_h) / 2;
		int bx = (COLS - box_w) / 2;
		if (by < 0) by = 0;
		if (bx < 0) bx = 0;

		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h; ++r) {
			mvhline(by + r, bx, ' ', box_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		draw_box_with_title(by, bx, box_h, box_w,
				    (title && title[0]) ? title : i18n(MSG_MODAL_DEL_TITLE), 1);

		if (line1 && line1[0] != '\0') {
			char c1[128];
			utf8_pad_or_clip(c1, sizeof(c1), line1, box_w - 4, 0);
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(by + 2, bx + 2, "%s", c1);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}

		if (line2 && line2[0] != '\0') {
			char c2[128];
			utf8_pad_or_clip(c2, sizeof(c2), line2, box_w - 4, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(by + 3, bx + 2, "%s", c2);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}

		int p_row = by + box_h - 3;
		char cp[128];
		utf8_pad_or_clip(cp, sizeof(cp), prompt, box_w - 4, 0);
		size_t clen = strlen(cp);
		while (clen > 0 && cp[clen - 1] == ' ') cp[--clen] = '\0';
		int pw = utf8_display_width(cp);
		int px = bx + (box_w - pw) / 2;
		if (px < bx + 2) px = bx + 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(p_row, bx + 1, ' ', box_w - 2);
		mvprintw(p_row, px, "%s", cp);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		if (res == ERR) continue;
		if (res == KEY_CODE_YES) {
			if (wch == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
			}
			continue;
		}
		if (wch == 'j' || wch == 'J' || wch == 'y' || wch == 'Y' ||
		    wch == 'k' || wch == 'K' || wch == 's' || wch == 'S' ||
		    wch == 'o' || wch == 'O') {
			return CONFIRM_YES;
		}
		if (allow_local_only && (wch == 'l' || wch == 'L')) {
			return CONFIRM_LOCAL_ONLY;
		}
		if (wch == 'n' || wch == 'N' || wch == 'e' || wch == 'E' || wch == 27) {
			return CONFIRM_CANCEL;
		}
	}
}

/**
 * @brief Visar en modal varningsdialog när station.conf har ändrats utanför programmet.
 * @param is_missing 1 om CHECKSUM-rad saknas, 0 om checksumman inte stämmer.
 * @param can_rollback 1 om tidigare backup (.1) finns för rollback.
 * @param note_line Valfri extra statusrad (t.ex. vid upprepad rollback), eller NULL.
 * @return Användarens val (CONFIG_CHOICE_YES, CONFIG_CHOICE_NO eller CONFIG_CHOICE_ROLLBACK).
 */
ConfigCheckChoice run_config_checksum_modal(int is_missing, int can_rollback,
					    const char *note_line)
{
	if (stdscr == NULL || isendwin()) return CONFIG_CHOICE_NO;

	const char *line1 = is_missing
		? i18n(MSG_MODAL_CFG_MISSING)
		: i18n(MSG_MODAL_CFG_MISMATCH);
	const char *line2 = i18n(MSG_MODAL_CFG_ASK);
	const char *prompt = can_rollback
		? i18n(MSG_MODAL_CFG_PROMPT_RB)
		: i18n(MSG_MODAL_CFG_PROMPT);

	int has_note = (note_line != NULL && note_line[0] != '\0');
	int need_w = utf8_display_width(prompt) + 6;
	int w1 = utf8_display_width(line1) + 6;
	int w2 = utf8_display_width(line2) + 6;
	if (w1 > need_w) need_w = w1;
	if (w2 > need_w) need_w = w2;
	if (has_note) {
		int wn = utf8_display_width(note_line) + 6;
		if (wn > need_w) need_w = wn;
	}
	if (need_w < 54) need_w = 54;
	if (need_w > 76) need_w = 76;

	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (need_w <= COLS - 2) ? need_w : (COLS - 2);
		if (box_w < 34) box_w = 34;
		if (box_w > COLS) box_w = COLS;
		int box_h = has_note ? 9 : 8;
		int by = (LINES - box_h) / 2;
		int bx = (COLS - box_w) / 2;
		if (by < 0) by = 0;
		if (bx < 0) bx = 0;

		erase();
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h; ++r) {
			mvhline(by + r, bx, ' ', box_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		draw_box_with_title(by, bx, box_h, box_w,
				    i18n(MSG_MODAL_CFG_TITLE), 1);

		char c1[256];
		utf8_pad_or_clip(c1, sizeof(c1), line1, box_w - 4, 0);
		attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		mvprintw(by + 2, bx + 2, "%s", c1);
		attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

		char c2[256];
		utf8_pad_or_clip(c2, sizeof(c2), line2, box_w - 4, 0);
		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(by + 3, bx + 2, "%s", c2);
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

		if (has_note) {
			char cn[256];
			utf8_pad_or_clip(cn, sizeof(cn), note_line, box_w - 4, 0);
			attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
			mvprintw(by + 4, bx + 2, "%s", cn);
			attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
		}

		int p_row = by + box_h - 3;
		char cp[256];
		utf8_pad_or_clip(cp, sizeof(cp), prompt, box_w - 4, 0);
		size_t clen = strlen(cp);
		while (clen > 0 && cp[clen - 1] == ' ') cp[--clen] = '\0';
		int pw = utf8_display_width(cp);
		int px = bx + (box_w - pw) / 2;
		if (px < bx + 2) px = bx + 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(p_row, bx + 1, ' ', box_w - 2);
		mvprintw(p_row, px, "%s", cp);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		if (res == ERR) continue;
		if (res == KEY_CODE_YES) {
			if (wch == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
			}
			continue;
		}
		if (wch == 'j' || wch == 'J' || wch == 'y' || wch == 'Y' ||
		    wch == 'k' || wch == 'K' || wch == 's' || wch == 'S' ||
		    wch == 'o' || wch == 'O') {
			return CONFIG_CHOICE_YES;
		}
		if (can_rollback && (wch == 'r' || wch == 'R')) {
			return CONFIG_CHOICE_ROLLBACK;
		}
		if (wch == 'n' || wch == 'N' || wch == 'e' || wch == 'E' ||
		    wch == 27 || wch == 'q' || wch == 'Q') {
			return CONFIG_CHOICE_NO;
		}
	}
}

/**
 * @brief Öppnar snabbmodal för byte av aktiv operatörssignal (Ctrl+P / klick i topplisten).
 * Visar lista över tidigare använda operatörer i loggen samt fri inmatning.
 * @return 1 om operatören ändrades, 0 vid avbryt.
 */
int run_operator_switch_modal(StationSettings *st, const QSOList *log_list,
			      char *status_msg, size_t status_sz)
{
	if (st == NULL) return 0;

	/* Samla unika tidigare operatörer från loggen (nyast först) + stationssignal */
	char ops[32][32];
	int op_counts[32];
	int op_cnt = 0;

	if (st->call[0] != '\0') {
		copy_upper_str(ops[op_cnt], sizeof(ops[0]), st->call);
		trim_str(ops[op_cnt]);
		op_counts[op_cnt] = 0;
		if (ops[op_cnt][0] != '\0') op_cnt++;
	}
	if (st->operator_call[0] != '\0') {
		char cur_op[32];
		copy_upper_str(cur_op, sizeof(cur_op), st->operator_call);
		trim_str(cur_op);
		int exists = 0;
		for (int i = 0; i < op_cnt; ++i) {
			if (strcmp(ops[i], cur_op) == 0) { exists = 1; break; }
		}
		if (!exists && cur_op[0] != '\0' && op_cnt < 32) {
			copy_str(ops[op_cnt], sizeof(ops[0]), cur_op);
			op_counts[op_cnt] = 0;
			op_cnt++;
		}
	}
	if (log_list != NULL) {
		for (size_t i = log_list->count; i > 0; --i) {
			const char *o = qso_effective_operator(&log_list->items[i - 1], st);
			if (o[0] == '\0') continue;
			char up[32];
			copy_upper_str(up, sizeof(up), o);
			trim_str(up);
			if (up[0] == '\0') continue;
			int idx = -1;
			for (int j = 0; j < op_cnt; ++j) {
				if (strcmp(ops[j], up) == 0) { idx = j; break; }
			}
			if (idx >= 0) {
				op_counts[idx]++;
			} else if (op_cnt < 32) {
				copy_str(ops[op_cnt], sizeof(ops[0]), up);
				op_counts[op_cnt] = 1;
				op_cnt++;
			}
		}
	}

	char input[32];
	copy_upper_str(input, sizeof(input), station_effective_operator(st));
	trim_str(input);
	int cursor = utf8_display_width(input);
	int sel = -1;
	int scroll = 0;

	while (1) {
		int list_rows = (op_cnt > 8) ? 8 : op_cnt;
		int win_w = 54;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 36) win_w = 36;
		int win_h = 9 + (list_rows > 0 ? list_rows + 1 : 0);
		if (win_h > LINES - 2) {
			list_rows = LINES - 12;
			if (list_rows < 0) list_rows = 0;
			win_h = 9 + (list_rows > 0 ? list_rows + 1 : 0);
		}
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, i18n(MSG_MODAL_OP_TITLE), 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 1, left_x + 2, "Station: ");
		attroff(COLOR_PAIR(CP_LABEL));
		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(top_y + 1, left_x + 11, "%s", st->call[0] ? st->call : "-");
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 3, left_x + 2, "%s", i18n(MSG_MODAL_OP_LABEL));
		attroff(COLOR_PAIR(CP_LABEL));

		int fld_x = left_x + 12;
		int fld_w = win_w - 15;
		if (fld_w > 24) fld_w = 24;
		if (fld_w < 10) fld_w = 10;
		attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		mvhline(top_y + 3, fld_x, ' ', fld_w);
		mvprintw(top_y + 3, fld_x, "%-*.*s", fld_w, fld_w, input);
		attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 4, left_x + 2, i18n(MSG_MODAL_OP_EMPTY_HINT), st->call[0] ? st->call : "");
		attroff(COLOR_PAIR(CP_LABEL));

		int list_y = top_y + 6;
		if (list_rows > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(list_y - 1, left_x + 2, "%s", i18n(MSG_MODAL_OP_PREV_HEADER));
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

			if (sel >= 0 && sel < scroll) scroll = sel;
			if (sel >= scroll + list_rows) scroll = sel - list_rows + 1;
			if (scroll < 0) scroll = 0;

			for (int i = 0; i < list_rows && (scroll + i) < op_cnt; ++i) {
				int idx = scroll + i;
				int is_s = (idx == sel);
				attron(COLOR_PAIR(is_s ? CP_LOG_SELECTED : CP_MAIN_BG) | (is_s ? A_BOLD : 0));
				mvhline(list_y + i, left_x + 2, ' ', win_w - 4);
				if (op_counts[idx] > 0) {
					mvprintw(list_y + i, left_x + 3, "%-14s (%d QSO)", ops[idx], op_counts[idx]);
				} else {
					mvprintw(list_y + i, left_x + 3, "%-14s (station)", ops[idx]);
				}
				attroff(COLOR_PAIR(is_s ? CP_LOG_SELECTED : CP_MAIN_BG) | (is_s ? A_BOLD : 0));
			}
		}

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + win_h - 2, left_x + 2, "%s", i18n(MSG_MODAL_OP_FOOTER));
		attroff(COLOR_PAIR(CP_LABEL));

		int cur_x = fld_x + cursor;
		if (cur_x > fld_x + fld_w - 1) cur_x = fld_x + fld_w - 1;
		curs_set(1);
		move(top_y + 3, cur_x);
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(200, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (rc == KEY_CODE_YES && wch == KEY_MOUSE) {
			MEVENT mev;
			(void)getmouse(&mev);
			continue;
		}
		if (rc == KEY_CODE_YES && wch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK && (mev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED))) {
				if (list_rows > 0 && mev.y >= list_y && mev.y < list_y + list_rows &&
				    mev.x >= left_x + 2 && mev.x < left_x + win_w - 2) {
					int idx = scroll + (mev.y - list_y);
					if (idx >= 0 && idx < op_cnt) {
						sel = idx;
						copy_str(input, sizeof(input), ops[idx]);
						cursor = utf8_display_width(input);
						/* Enkelklick väljer och bekräftar */
						wch = '\n';
						rc = OK;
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

		if (wch == 27) {
			return 0;
		} else if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return 0;
		} else if (wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			trim_str(input);
			to_upper_str(input);
			if (input[0] == '\0' || strcasecmp(input, st->call) == 0) {
				st->operator_call[0] = '\0';
			} else {
				copy_str(st->operator_call, sizeof(st->operator_call), input);
			}
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, i18n(MSG_MODAL_OP_CHANGED_FMT),
					 station_effective_operator(st));
			}
			return 1;
		} else if (rc == KEY_CODE_YES && wch == KEY_DOWN && op_cnt > 0) {
			sel = (sel + 1) % op_cnt;
			copy_str(input, sizeof(input), ops[sel]);
			cursor = utf8_display_width(input);
		} else if (rc == KEY_CODE_YES && wch == KEY_UP && op_cnt > 0) {
			sel = (sel <= 0) ? (op_cnt - 1) : (sel - 1);
			copy_str(input, sizeof(input), ops[sel]);
			cursor = utf8_display_width(input);
		} else if (rc == KEY_CODE_YES && wch == KEY_LEFT) {
			if (cursor > 0) cursor--;
		} else if (rc == KEY_CODE_YES && wch == KEY_RIGHT) {
			int len = utf8_display_width(input);
			if (cursor < len) cursor++;
		} else if (rc == KEY_CODE_YES && wch == KEY_HOME) {
			cursor = 0;
		} else if (rc == KEY_CODE_YES && wch == KEY_END) {
			cursor = utf8_display_width(input);
		} else if ((rc == KEY_CODE_YES && wch == KEY_BACKSPACE) || wch == 127 || wch == '\b') {
			if (cursor > 0) {
				size_t len = strlen(input);
				if ((size_t)cursor <= len) {
					memmove(input + cursor - 1, input + cursor, len - (size_t)cursor + 1);
					cursor--;
					sel = -1;
				}
			}
		} else if (rc == KEY_CODE_YES && wch == KEY_DC) {
			size_t len = strlen(input);
			if ((size_t)cursor < len) {
				memmove(input + cursor, input + cursor + 1, len - (size_t)cursor);
				sel = -1;
			}
		} else if (rc == OK && wch >= 32 && wch < 127 && !isspace((int)wch)) {
			size_t len = strlen(input);
			if (len + 1 < sizeof(input) && len < 20) {
				char c = (char)toupper((int)wch);
				memmove(input + cursor + 1, input + cursor, len - (size_t)cursor + 1);
				input[cursor++] = c;
				sel = -1;
			}
		}
	}
}

/**
 * @brief Visar nätverksstatusmodal för Multi-op LAN-synk med anslutna peers, OP, band och koordinator.
 */
void run_net_sync_status_modal(const StationSettings *st)
{
	while (1) {
		NetSyncStatus nst;
		net_sync_get_status(&nst);

		int win_w = 76;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 50) win_w = 50;
		int rows = (nst.peer_count > 0) ? nst.peer_count : 1;
		if (rows > 10) rows = 10;
		int has_warn = (nst.last_warning[0] != '\0');
		int warn_lines = 0;
		if (has_warn) {
			int wmax = win_w - 4;
			warn_lines = (wmax > 0 && utf8_display_width(nst.last_warning) > wmax) ? 2 : 1;
		}
		int win_h = 11 + rows + (warn_lines > 0 ? (warn_lines + 1) : 0);
		if (win_h > LINES - 2) win_h = LINES - 2;
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, i18n(MSG_MODAL_NET_TITLE), 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(top_y + 1, left_x + 2, i18n(MSG_MODAL_NET_HEADER_FMT),
			 nst.node_id[0] ? nst.node_id : "-",
			 nst.running ? i18n(MSG_MODAL_NET_ACTIVE) : i18n(MSG_MODAL_NET_OFF),
			 NET_SYNC_PROTO_VERSION);
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 2, left_x + 2, i18n(MSG_MODAL_NET_INFO_FMT),
			 nst.bind_addr[0] ? nst.bind_addr : "0.0.0.0",
			 nst.udp_port, nst.tcp_port,
			 station_effective_operator(st),
			 nst.is_coordinator ? i18n(MSG_MODAL_NET_ROLE_COORD) : "Peer");
		mvprintw(top_y + 3, left_x + 2, i18n(MSG_MODAL_NET_LOG_PIN_FMT),
			 (st && st->db_name[0]) ? st->db_name : "qsolog.sq3",
			 (st && st->net_sync.pin[0]) ? i18n(MSG_MODAL_NET_PIN_SET) : i18n(MSG_MODAL_NET_PIN_OFF));
		attroff(COLOR_PAIR(CP_LABEL));

		int y = top_y + 5;
		attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
		mvhline(y, left_x + 2, ' ', win_w - 4);
		mvprintw(y, left_x + 2, "%-15s %-9s %-14s %-8s %-7s %s",
			 i18n(MSG_MODAL_NET_COL_IP), "OP", i18n(MSG_MODAL_NET_COL_BANDFREQ),
			 "Version", i18n(MSG_MODAL_NET_COL_ROLE), i18n(MSG_MODAL_NET_COL_SYNC));
		attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
		y++;

		if (nst.peer_count == 0) {
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(y, left_x + 2, i18n(MSG_MODAL_NET_NO_PEERS), nst.udp_port);
			attroff(COLOR_PAIR(CP_LABEL));
			y++;
		} else {
			for (int i = 0; i < nst.peer_count && i < rows; ++i) {
				const NetSyncPeerInfo *p = &nst.peers[i];
				char bf[32];
				if (p->freq[0] && p->band[0]) snprintf(bf, sizeof(bf), "%s %s", p->band, p->freq);
				else if (p->band[0]) copy_str(bf, sizeof(bf), p->band);
				else copy_str(bf, sizeof(bf), "-");
				attron(COLOR_PAIR(CP_MAIN_BG));
				mvprintw(y++, left_x + 2, "%-15.15s %-9.9s %-14.14s %-8.8s %-7s %s",
					 p->ip,
					 p->op_call[0] ? p->op_call : i18n(MSG_MODAL_NET_VIEWER),
					 bf,
					 p->app_version[0] ? p->app_version : "-",
					 p->is_coordinator ? i18n(MSG_MODAL_NET_COORD_SHORT) : "Peer",
					 p->synced ? "OK" : "...");
				attroff(COLOR_PAIR(CP_MAIN_BG));
			}
		}

		if (has_warn && y + 1 < top_y + win_h - 2) {
			int wmax = win_w - 4;
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			if (wmax > 0 && utf8_display_width(nst.last_warning) <= wmax) {
				mvprintw(y + 1, left_x + 2, "%s", nst.last_warning);
			} else if (wmax > 10) {
				/* Radbryt varning över 2 rader vid mellanslag om möjligt */
				int split = 0;
				int last_sp = -1;
				int col_w = 0;
				for (int i = 0; nst.last_warning[i] != '\0'; ) {
					unsigned char c = (unsigned char)nst.last_warning[i];
					int clen = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
					if (col_w + 1 > wmax) break;
					if (c == ' ') last_sp = i;
					i += clen;
					split = i;
					col_w++;
				}
				int line1_end = (last_sp > wmax / 2) ? last_sp : split;
				mvprintw(y + 1, left_x + 2, "%.*s", line1_end, nst.last_warning);
				const char *rest = nst.last_warning + line1_end;
				while (*rest == ' ') rest++;
				if (*rest && y + 2 < top_y + win_h - 2) {
					char rest_clip[256];
					utf8_pad_or_clip(rest_clip, sizeof(rest_clip), rest, wmax, 0);
					mvprintw(y + 2, left_x + 2, "%s", rest_clip);
				}
			}
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + win_h - 2, left_x + 2, "%s", i18n(MSG_MODAL_NET_FOOTER));
		attroff(COLOR_PAIR(CP_LABEL));

		curs_set(0);
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(300, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (rc == KEY_CODE_YES && wch == KEY_MOUSE) {
			MEVENT mev;
			(void)getmouse(&mev);
			continue;
		}
		if (wch == 's' || wch == 'S') {
			net_sync_force_full_sync();
			continue;
		}
		if (wch == 27 || wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			return;
		}
		if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return;
		}
	}
}
