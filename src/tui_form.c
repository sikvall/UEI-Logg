/**
 * @file tui_form.c
 * @brief QSO-inmatningsformulär: fältritning, navigering, återställning och interaktiva val.
 *
 * Hanterar ritning av enskilda fält, bandväljarens drop-down, sökfältet,
 * fältnavigering med piltangenter samt formulärets initiering och återställning.
 */

#include "tui.h"
#include "i18n.h"
#include "logg.h"
#include "help.h"
#include "settings.h"
#include "util.h"
#include <string.h>

/**
 * @brief Återställer LAST_FREQ/BAND/MODE efter bandval när ett gammalt QSO redigeras.
 */
static void restore_radio_defaults_if_editing(StationSettings *st, int editing_index,
					      const char *save_freq, const char *save_band,
					      const char *save_mode)
{
	if (st == NULL || editing_index < 0)
		return;
	if (strcmp(save_freq, st->last_freq) == 0 &&
	    strcmp(save_band, st->last_band) == 0 &&
	    strcmp(save_mode, st->last_mode) == 0) {
		return;
	}
	copy_str(st->last_freq, sizeof(st->last_freq), save_freq);
	copy_str(st->last_band, sizeof(st->last_band), save_band);
	copy_str(st->last_mode, sizeof(st->last_mode), save_mode);
	save_station_settings(CONFIG_FILE, st);
}

/**
 * @brief Ritar ett högerställt etiketterat inmatningsfält med markörposition och rullning.
 */
void draw_field_aligned(int row, int colon_col, const char *label, const char *val,
			int width, int is_active, int cursor_pos,
			int *cur_y, int *cur_x)
{
	int lbl_attr = is_active ? (COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD) : COLOR_PAIR(CP_LABEL);
	attron(lbl_attr);
	int llen = utf8_display_width(label);
	mvprintw(row, colon_col - llen, "%s:", label);
	attroff(lbl_attr);

	int val_col = colon_col + 2;
	int color = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr  = is_active ? A_BOLD : 0;

	attron(COLOR_PAIR(color) | attr);
	for (int i = 0; i < width; ++i) {
		mvaddch(row, val_col + i, ' ');
	}

	int val_w = utf8_display_width(val);
	if (cursor_pos < 0) cursor_pos = 0;
	if (cursor_pos > val_w) cursor_pos = val_w;

	int scroll_chars = 0;
	/* Aktiv inmatning följer markören. Annars visas början av namn, QTH och DXCC. */
	if (is_active && cursor_pos >= width) {
		scroll_chars = cursor_pos - width + 1;
	}

	size_t start_byte = utf8_char_to_byte(val, scroll_chars);
	size_t end_byte   = utf8_char_to_byte(val, scroll_chars + width);
	mvprintw(row, val_col, "%.*s", (int)(end_byte - start_byte), val + start_byte);
	attroff(COLOR_PAIR(color) | attr);

	if (is_active) {
		int c_offset = cursor_pos - scroll_chars;
		if (c_offset < 0) c_offset = 0;
		if (c_offset >= width) c_offset = width - 1;

		attron(COLOR_PAIR(color) | A_BOLD | A_UNDERLINE);
		if (cursor_pos < val_w) {
			size_t cb_start = utf8_char_to_byte(val, cursor_pos);
			size_t cb_end   = utf8_char_to_byte(val, cursor_pos + 1);
			mvprintw(row, val_col + c_offset, "%.*s", (int)(cb_end - cb_start), val + cb_start);
		} else {
			mvaddch(row, val_col + c_offset, ' ');
		}
		attroff(COLOR_PAIR(color) | A_BOLD | A_UNDERLINE);

		if (cur_y) *cur_y = row;
		if (cur_x) *cur_x = val_col + c_offset;
	}
}

/**
 * @brief Ritar det anpassade bandvalsfältet.
 */
void draw_band_selector_aligned(int row, int colon_col, const char *val,
				int is_active, int band_selecting,
				int *cur_y, int *cur_x)
{
	int lbl_attr = is_active ? (COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD) : COLOR_PAIR(CP_LABEL);
	attron(lbl_attr);
	int llen = utf8_display_width("Band");
	mvprintw(row, colon_col - llen, "Band:");
	attroff(lbl_attr);

	int val_col = colon_col + 2;
	int width = 8;

	char formatted[16];
	format_band_display(val, formatted, sizeof(formatted));

	int color = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr  = is_active ? A_BOLD : 0;
	if (band_selecting) {
		attr |= A_REVERSE;
	}

	attron(COLOR_PAIR(color) | attr);
	for (int i = 0; i < width; ++i) {
		mvaddch(row, val_col + i, ' ');
	}
	mvprintw(row, val_col, "%-8s", formatted);
	attroff(COLOR_PAIR(color) | attr);

	if (is_active) {
		*cur_y = row;
		*cur_x = val_col;
	}
}

/**
 * @brief Hämtar pekare och maxlängd för det strängfält i QSO-strukturen som motsvarar ett fältindex.
 * @param qso Det aktuella QSO:t.
 * @param idx Fältindex (FLD_CALL, FLD_NAME, etc.).
 * @param max_len Utdatapekare för fältets maximala bufferstorlek.
 * @return Pekare till fältets textsträng, eller NULL vid ogiltigt index.
 */
char *get_qso_field_ptr(QSO *qso, int idx, size_t *max_len)
{
	if (qso == NULL) return NULL;
	switch (idx) {
	case FLD_CALL: if (max_len) *max_len = sizeof(qso->call);       return qso->call;
	case FLD_NAME: if (max_len) *max_len = sizeof(qso->name);       return qso->name;
	case FLD_RSTS: if (max_len) *max_len = sizeof(qso->rst_sent);   return qso->rst_sent;
	case FLD_RSTR: if (max_len) *max_len = sizeof(qso->rst_rcvd);   return qso->rst_rcvd;
	case FLD_QTH:  if (max_len) *max_len = sizeof(qso->qth);        return qso->qth;
	case FLD_GRID: if (max_len) *max_len = sizeof(qso->gridsquare); return qso->gridsquare;
	case FLD_DXCC: if (max_len) *max_len = sizeof(qso->dxcc);       return qso->dxcc;
	case FLD_DATE: if (max_len) *max_len = sizeof(qso->date);       return qso->date;
	case FLD_TIME: if (max_len) *max_len = sizeof(qso->time_utc);   return qso->time_utc;
	case FLD_FREQ: if (max_len) *max_len = sizeof(qso->freq);       return qso->freq;
	case FLD_BAND: if (max_len) *max_len = sizeof(qso->band);       return qso->band;
	case FLD_MODE: if (max_len) *max_len = sizeof(qso->mode);       return qso->mode;
	case FLD_COMM: if (max_len) *max_len = sizeof(qso->comment);    return qso->comment;
	default:       if (max_len) *max_len = 0; return NULL;
	}
}

/**
 * @brief Synkroniserar markörpositionen till slutet av fältets aktuella text.
 * @param qso Det aktuella QSO:t.
 * @param active_field Fältindex.
 * @param cursor_pos Pekare till markörpositionen.
 */
void sync_cursor_to_field_end(QSO *qso, int active_field, int *cursor_pos)
{
	if (cursor_pos == NULL) return;
	char *p = get_qso_field_ptr(qso, active_field, NULL);
	*cursor_pos = (p != NULL) ? utf8_display_width(p) : 0;
}

/**
 * @brief Returnerar förvald visningskolumn (0..4) för ett inmatningsfält.
 * @param fld Fältindex.
 * @return Kolumnindex.
 */
int field_default_col(int fld)
{
	switch (fld) {
	case FLD_CALL: case FLD_DXCC: case FLD_FREQ: case FLD_DATE: return 0;
	case FLD_RSTS: case FLD_GRID: case FLD_BAND: case FLD_TIME: return 1;
	case FLD_RSTR:                case FLD_MODE:                return 2;
	case FLD_NAME: case FLD_QTH:                                return 3;
	case FLD_COMM:                                              return 2;
	default: return 0;
	}
}

/**
 * @brief Returnerar formulärrad (0..2) i inmatningsformuläret för ett givet fält.
 * @param fld Fältindex.
 * @return Radindex.
 */
int field_row_index(int fld)
{
	switch (fld) {
	case FLD_CALL: case FLD_RSTS: case FLD_RSTR: case FLD_NAME: return 0;
	case FLD_DXCC: case FLD_GRID: case FLD_QTH:                 return 1;
	case FLD_FREQ: case FLD_BAND: case FLD_MODE:                return 2;
	case FLD_DATE: case FLD_TIME: case FLD_COMM:                return 3;
	default: return 0;
	}
}

/**
 * @brief Beräknar nästa fältindex vid vertikal navigering med upp/ned-pilar.
 * @param current_field Aktuellt fält.
 * @param dir Riktning (-1 för uppåt, +1 för nedåt).
 * @param pref_col Föredragen kolumn.
 * @return Nytt fältindex.
 */
int step_field_vertical(int current_field, int dir, int pref_col)
{
	static const int grid[4][4] = {
		{ FLD_CALL, FLD_RSTS, FLD_RSTR, FLD_NAME },
		{ FLD_DXCC, FLD_GRID, FLD_QTH,  FLD_QTH  },
		{ FLD_FREQ, FLD_BAND, FLD_MODE, FLD_MODE },
		{ FLD_DATE, FLD_TIME, FLD_COMM, FLD_COMM }
	};
	int r = field_row_index(current_field);
	int nr = (r + dir + 4) % 4;
	int c = pref_col;
	if (c < 0) c = 0;
	if (c > 3) c = 3;
	return grid[nr][c];
}

/**
 * @brief Återställer formuläret inför inmatning av ett nytt QSO.
 * Fyller i senast använda frekvens, band, mode och sätter klockan i live-läge.
 * @param qso Det QSO som återställs.
 * @param st Min stations inställningar.
 * @param time_frozen Pekare till frystidsflaggan (sätts till 0).
 * @param active_field Pekare till aktivt fält (sätts till FLD_CALL).
 * @param field_cursor_pos Pekare till markörpositionen (sätts till 0).
 * @param editing_index Pekare till redigeringsindex (sätts till -1).
 * @param last_lookup_call Buffer för senast uppslagna signal.
 * @param current_qrb Buffer för QRB.
 * @param current_quj Buffer för QUJ.
 */
void reset_qso_form(QSO *qso, const StationSettings *st, int *time_frozen, int *active_field,
		    int *field_cursor_pos, int *editing_index, char *last_lookup_call,
		    char *current_qrb, char *current_quj)
{
	memset(qso, 0, sizeof(*qso));
	if (st != NULL) {
		copy_str(qso->band, sizeof(qso->band), st->last_band);
		copy_str(qso->freq, sizeof(qso->freq), st->last_freq);
		copy_str(qso->mode, sizeof(qso->mode), st->last_mode);
		if (st->auto_rst_59) {
			const char *def_rst = (strcmp(qso->mode, "CW") == 0) ? "599" : "59";
			copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
			copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
		}
	}
	*time_frozen = 0;
	*active_field = FLD_CALL;
	*field_cursor_pos = 0;
	*editing_index = -1;
	if (last_lookup_call) last_lookup_call[0] = '\0';
	if (current_qrb) copy_str(current_qrb, 32, "-");
	if (current_quj) copy_str(current_quj, 32, "-");

	get_utc_strings(qso->date, sizeof(qso->date),
			qso->time_utc, sizeof(qso->time_utc),
			NULL, 0);
}

/**
 * @brief Visar och hanterar en sökdialog i fönstrets nederkant för att filtrera loggrader (F3).
 * @param st Min stations inställningar.
 * @param search_filter Sökfilterbuffer.
 * @param filter_sz Storlek på målbuffer.
 * @return 1 om sökningen bekräftades med Enter, 0 om den avbröts med Esc/F3.
 */
int run_search_bar(const StationSettings *st, char *search_filter, size_t filter_sz)
{
	(void)st;
	char buf[64];
	copy_str(buf, sizeof(buf), search_filter);
	int cursor_pos = utf8_display_width(buf);
	curs_set(1);
	timeout(-1);

	while (1) {
		int y = LINES - 2;
		const char *prompt = (COLS >= 76)
			? i18n(MSG_SEARCH_PROMPT_FULL)
			: i18n(MSG_SEARCH_PROMPT_SHORT);
		int prompt_len = 2 + utf8_display_width(prompt);

		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(y, 0, ' ', COLS);
		mvprintw(y, 2, "%s", prompt);

		attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		int field_w = COLS - prompt_len - 4;
		if (field_w > 34) field_w = 34;
		if (field_w < 5) field_w = 5;
		for (int i = 0; i < field_w; ++i) mvaddch(y, prompt_len + i, ' ');
		int sc = 0;
		if (cursor_pos >= field_w) sc = cursor_pos - field_w + 1;
		size_t sb = utf8_char_to_byte(buf, sc);
		size_t eb = utf8_char_to_byte(buf, sc + field_w);
		mvprintw(y, prompt_len, "%.*s", (int)(eb - sb), buf + sb);
		attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		UiKeyBarContext s_ctx;
		memset(&s_ctx, 0, sizeof(s_ctx));
		s_ctx.view = KEYBAR_VIEW_SEARCH;
		tui_draw_keybar(&s_ctx);

		int cur_x_pos = prompt_len + (cursor_pos - sc);
		curs_set(1);
		move(y, cur_x_pos);
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR :
			 ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK &&
			    (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED))) {
				int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
				if (fk != ERR) {
					ch = fk;
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			return 0;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal(NULL);
			if (tui_quit_requested()) return 0;
			/* Hjälpdialogen rensade skärmen med erase(): avsluta sökraden så huvudskärmen ritas om */
			return 0;
		} else if (ch == 27 || ch == KEY_F(3)) {
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
			trim_str(buf);
			copy_str(search_filter, filter_sz, buf);
			return 1;
		} else if (ch == KEY_LEFT) {
			if (cursor_pos > 0) cursor_pos--;
		} else if (ch == KEY_RIGHT) {
			int total_c = utf8_display_width(buf);
			if (cursor_pos < total_c) cursor_pos++;
		} else if (ch == KEY_HOME) {
			cursor_pos = 0;
		} else if (ch == KEY_END) {
			cursor_pos = utf8_display_width(buf);
		} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
			utf8_backspace_at(buf, &cursor_pos);
		} else if (ch == KEY_DC) {
			buf[0] = '\0';
			cursor_pos = 0;
		} else if (input_res == OK && wch >= 32 && wch != 127) {
			char u8[8];
			size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
			utf8_insert_char_at(buf, sizeof(buf), &cursor_pos, u8, u8_len);
		}
	}
}

/**
 * @brief Visar och kör den interaktiva rullgardinsmenyn (drop-down) för bandval.
 *
 * Placeras direkt under bandfältet (rad band_row + 1). Användaren kan navigera
 * med piltangenter upp/ned, PgUp/PgDn, Home/End eller siffror. Enter eller Mellanslag
 * bekräftar valet. Esc avbryter utan att ändra aktuellt band eller rensa formuläret.
 * Tab / Shift-Tab bekräftar och indikerar fältflytt.
 *
 * @return 0 vid avbryt (Esc), 1 vid val (Enter/Mellanslag), 2 vid Tab, 3 vid Shift-Tab.
 */
int run_band_dropdown(StationSettings *st, QSO *qso,
		      FocusMode focus_mode, int active_field,
		      int field_cursor_pos, int *time_frozen, int editing_index,
		      QSOList *log_list, int selected_log_pos, int *log_scroll_offset,
		      const char *search_filter, char *status_msg, size_t status_sz,
		      const char *qrb_str, const char *quj_str, int band_row, int colon_col,
		      const ContestState *contest, const char *contest_sent,
		      const char *contest_rcvd)
{
	(void)time_frozen;
	int cur_idx = find_band_index(qso->band);
	char save_freq[32] = "";
	char save_band[16] = "";
	char save_mode[16] = "";
	if (cur_idx < 0) cur_idx = 0;
	int sel_idx = cur_idx;

	if (st != NULL) {
		copy_str(save_freq, sizeof(save_freq), st->last_freq);
		copy_str(save_band, sizeof(save_band), st->last_band);
		copy_str(save_mode, sizeof(save_mode), st->last_mode);
	}

	int list_w = 14;
	int pop_x = colon_col;
	if (pop_x + list_w >= COLS) {
		pop_x = COLS - list_w - 1;
	}
	if (pop_x < 1) pop_x = 1;

	int pop_y = band_row + 1;
	int kb_rows0 = tui_keybar_rows_cache();
	int avail_h = (LINES - kb_rows0) - pop_y;
	int visible_items = BAND_OPTION_COUNT;
	if (visible_items + 2 > avail_h) {
		visible_items = avail_h - 2;
		if (visible_items < 4) visible_items = 4;
	}
	int list_h = visible_items + 2;

	int scroll_offset = 0;
	int need_full_redraw = 1;
	int need_popup_redraw = 1;
	curs_set(0);

	while (1) {
		MainScreenView mv = {
			.st = st,
			.qso = qso,
			.focus_mode = focus_mode,
			.active_field = active_field,
			.band_selecting = 1,
			.field_cursor_pos = field_cursor_pos,
			.time_frozen = *time_frozen,
			.editing_index = editing_index,
			.log_list = log_list,
			.selected_log_pos = selected_log_pos,
			.log_scroll_offset = log_scroll_offset,
			.search_filter = search_filter,
			.status_msg = status_msg,
			.qrb_str = qrb_str,
			.quj_str = quj_str,
			.selected_cluster_pos = 0,
			.cluster_scroll_offset = NULL,
			.contest = contest,
			.contest_sent = contest_sent,
			.contest_rcvd = contest_rcvd,
			.ring_mode = tui_get_ring_mode(),
		};

		{
			UiKeyBarContext kb;
			tui_populate_main_keybar_context(&kb, &mv);
			int rows = tui_keybar_rows(&kb, COLS);
			int new_avail = (LINES - rows) - pop_y;
			if (new_avail != avail_h) {
				avail_h = new_avail;
				visible_items = BAND_OPTION_COUNT;
				if (visible_items + 2 > avail_h) {
					visible_items = avail_h - 2;
					if (visible_items < 4) visible_items = 4;
				}
				list_h = visible_items + 2;
				need_popup_redraw = 1;
			}
		}

		if (sel_idx < scroll_offset) {
			scroll_offset = sel_idx;
		} else if (sel_idx >= scroll_offset + visible_items) {
			scroll_offset = sel_idx - visible_items + 1;
		}
		if (scroll_offset < 0) scroll_offset = 0;
		if (scroll_offset + visible_items > BAND_OPTION_COUNT) {
			scroll_offset = BAND_OPTION_COUNT - visible_items;
			if (scroll_offset < 0) scroll_offset = 0;
		}

		if (need_full_redraw) {
			int cur_y = 0, cur_x = 0;
			draw_main_screen(&mv, &cur_y, &cur_x);
			need_full_redraw = 0;
			need_popup_redraw = 1;
		}

		if (need_popup_redraw) {
			/* Rita popup-ram */
			draw_box_with_title(pop_y, pop_x, list_h, list_w, "Band", 1);

			/* Rita rullningsindikatorer i ramen om listan är beskuren */
			if (scroll_offset > 0) {
				mvprintw(pop_y, pop_x + list_w - 2, "^");
			}
			if (scroll_offset + visible_items < BAND_OPTION_COUNT) {
				mvprintw(pop_y + list_h - 1, pop_x + list_w - 2, "v");
			}

			/* Rita alternativen */
			for (int i = 0; i < visible_items; ++i) {
				int item_idx = scroll_offset + i;
				if (item_idx >= BAND_OPTION_COUNT) break;
				int r = pop_y + 1 + i;
				int is_sel = (item_idx == sel_idx);

				if (is_sel) {
					attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
					mvprintw(r, pop_x + 1, " > %-6s < ", BAND_OPTIONS[item_idx]);
					attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_FIELD_INACTIVE));
					mvprintw(r, pop_x + 1, "   %-6s   ", BAND_OPTIONS[item_idx]);
					attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
				}
			}

			refresh();
			need_popup_redraw = 0;
		}

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(250, &wch);
		int ch = (input_res == ERR) ? ERR :
			 ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) {
			draw_top_bar_ex(st, 0, tui_get_ring_mode());
			refresh();
			continue;
		}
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
						if (idx >= 0 && idx < BAND_OPTION_COUNT) {
							sel_idx = idx;
							ch = '\n';
						} else {
							continue;
						}
					} else {
						ch = 27; /* Klick utanför stänger dropdownen */
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal(st);
			if (tui_quit_requested()) {
				curs_set(1);
				return 0;
			}
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_RESIZE) {
			pop_x = colon_col;
			if (pop_x + list_w >= COLS) {
				pop_x = COLS - list_w - 1;
			}
			if (pop_x < 1) pop_x = 1;
			need_full_redraw = 1;
			continue;
		}

		if (ch == 27) {
			/* Avbryt bandval utan att ändra något */
			copy_str(status_msg, status_sz, i18n(MSG_BAND_SELECT_CANCELLED));
			curs_set(1);
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			/* Bekräfta val (bandbyte fryser inte UTC-klockan och räknas inte som påbörjat QSO) */
			set_band_choice(qso, st, sel_idx);
			restore_radio_defaults_if_editing(st, editing_index, save_freq, save_band, save_mode);
			snprintf(status_msg, status_sz, i18n(MSG_BAND_SELECTED_FMT), qso->band, qso->freq);
			curs_set(1);
			return 1;
		} else if (ch == '\t') {
			/* Bekräfta och gå framåt */
			set_band_choice(qso, st, sel_idx);
			restore_radio_defaults_if_editing(st, editing_index, save_freq, save_band, save_mode);
			snprintf(status_msg, status_sz, i18n(MSG_BAND_SELECTED_FMT), qso->band, qso->freq);
			curs_set(1);
			return 2;
		} else if (ch == KEY_BTAB) {
			/* Bekräfta och gå bakåt */
			set_band_choice(qso, st, sel_idx);
			restore_radio_defaults_if_editing(st, editing_index, save_freq, save_band, save_mode);
			snprintf(status_msg, status_sz, i18n(MSG_BAND_SELECTED_FMT), qso->band, qso->freq);
			curs_set(1);
			return 3;
		} else if (ch == KEY_UP || ch == 'k') {
			sel_idx = (sel_idx - 1 + BAND_OPTION_COUNT) % BAND_OPTION_COUNT;
			need_popup_redraw = 1;
		} else if (ch == KEY_DOWN || ch == 'j') {
			sel_idx = (sel_idx + 1) % BAND_OPTION_COUNT;
			need_popup_redraw = 1;
		} else if (ch == KEY_PPAGE) {
			sel_idx -= visible_items;
			if (sel_idx < 0) sel_idx = 0;
			need_popup_redraw = 1;
		} else if (ch == KEY_NPAGE) {
			sel_idx += visible_items;
			if (sel_idx >= BAND_OPTION_COUNT) sel_idx = BAND_OPTION_COUNT - 1;
			need_popup_redraw = 1;
		} else if (ch == KEY_HOME) {
			sel_idx = 0;
			need_popup_redraw = 1;
		} else if (ch == KEY_END) {
			sel_idx = BAND_OPTION_COUNT - 1;
			need_popup_redraw = 1;
		} else if (ch >= '0' && ch <= '9') {
			for (int b = 0; b < BAND_OPTION_COUNT; ++b) {
				if (BAND_OPTIONS[b][0] == (char)ch) {
					sel_idx = b;
					need_popup_redraw = 1;
					break;
				}
			}
		}
	}
}
