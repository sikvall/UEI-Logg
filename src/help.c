/**
 * @file help.c
 * @brief Implementering av den interaktiva hjälpdialogen (F9) i UEI-Logg.
 *
 * Visar omfattande flerspråkig hjälp (svenska, engelska, finska, esperanto, danska, norska, spanska, franska och tyska) indelad i nio flikar:
 * 1. Globala snabbkommandon
 * 2. QSO-inmatning, fältrensning/redigeringsregler & statistik (Ctrl+A)
 * 3. Uppslagsfunktioner (Logg -> QRZ.COM -> DXCC)
 * 4. Loggrader, redigering och statusmarkering
 * 5. DX-Kluster (DXSpider / W3LPL)
 * 6. Inställningar, fildialog och ADIF/CSV/Cabrillo import/export
 * 7. Rymdväder, K-index och HF-konditioner
 * 8. Radiostyrning (CAT / Hamlib)
 * 9. Contest Mode (Tävlingsläge & .contest-regelfiler)
 */

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#include "help.h"
#include "i18n.h"
#include "tui.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <curses.h>

/* Hjälptexten (fliknamn, rubriker och rader) ligger i src/lang/i18n_helptext.def. */

/**
 * @brief Flerspråkig hjälpsektion / flik.
 */
typedef struct {
	const char *tab_name[I18N_LANG_COUNT];
	const char *title[I18N_LANG_COUNT];
	const char *const *lines[I18N_LANG_COUNT];
} HelpTopic;

#include "lang/i18n_helptext.def"

static const int NUM_HELP_TOPICS = (int)(sizeof(HELP_TOPICS) / sizeof(HELP_TOPICS[0]));

int help_topic_count(void)
{
	return NUM_HELP_TOPICS;
}

const char *help_topic_tab_name(int topic_idx, I18nLang lang)
{
	if (topic_idx < 0 || topic_idx >= NUM_HELP_TOPICS)
		return NULL;
	if ((int)lang < 0 || (int)lang >= I18N_LANG_COUNT)
		return NULL;
	return HELP_TOPICS[topic_idx].tab_name[lang];
}

const char *help_topic_title(int topic_idx, I18nLang lang)
{
	if (topic_idx < 0 || topic_idx >= NUM_HELP_TOPICS)
		return NULL;
	if ((int)lang < 0 || (int)lang >= I18N_LANG_COUNT)
		return NULL;
	return HELP_TOPICS[topic_idx].title[lang];
}

const char *const *help_topic_lines(int topic_idx, I18nLang lang)
{
	if (topic_idx < 0 || topic_idx >= NUM_HELP_TOPICS)
		return NULL;
	if ((int)lang < 0 || (int)lang >= I18N_LANG_COUNT)
		return NULL;
	return HELP_TOPICS[topic_idx].lines[lang];
}

int help_topic_line_count(int topic_idx, I18nLang lang)
{
	const char *const *lines = help_topic_lines(topic_idx, lang);
	if (lines == NULL)
		return 0;
	int count = 0;
	while (lines[count] != NULL)
		count++;
	return count;
}

/**
 * @brief 1 om hjälpraden är en rubrik som ska ritas fet.
 */
static int help_line_is_heading(const char *line)
{
	return (line != NULL && line[0] != '\0' && line[0] != ' ' && line[0] != '*');
}

/**
 * @brief Tar nästa visningsrad från en hjälprad, med radbrytning vid given bredd.
 * @param cursor Pekare in i källraden. Flyttas framåt.
 * @param width Tillgänglig kolumnbredd.
 * @param out Mottagare för visningsraden.
 * @param out_sz Storlek på out.
 * @return 1 om en visningsrad skrevs, annars 0 när källraden är slut.
 */
static int help_next_wrap_row(const char **cursor, int width, char *out, size_t out_sz)
{
	const char *p;
	const char *row_start;
	const char *break_at;
	const char *last_space;
	int cur_w;
	mbstate_t ps;

	if (cursor == NULL || *cursor == NULL || out == NULL || out_sz == 0)
		return 0;
	if (width < 1)
		width = 1;

	p = *cursor;
	if (*p == '\0') {
		out[0] = '\0';
		return 0;
	}

	row_start = p;
	break_at = p;
	last_space = NULL;
	cur_w = 0;
	memset(&ps, 0, sizeof(ps));

	while (*p != '\0') {
		const char *char_start = p;
		wchar_t wc;
		size_t len = mbrtowc(&wc, p, MB_CUR_MAX, &ps);
		int w;

		if (len == (size_t)-1 || len == (size_t)-2 || len == 0) {
			if (len == 0)
				break;
			p++;
			w = 1;
			memset(&ps, 0, sizeof(ps));
		} else {
			w = wcwidth(wc);
			if (w < 0)
				w = 1;
			p += len;
		}

		if (cur_w + w > width) {
			if (last_space != NULL && last_space > row_start) {
				break_at = last_space;
			} else if (char_start > row_start) {
				break_at = char_start;
			} else {
				/* Ett enda tecken bredare än raden: ta med det ändå. */
				break_at = p;
			}
			break;
		}

		cur_w += w;
		break_at = p;
		if (w == 1 && p > row_start && p[-1] == ' ')
			last_space = p;
	}

	{
		size_t n = (size_t)(break_at - row_start);
		if (n >= out_sz)
			n = out_sz - 1;
		memcpy(out, row_start, n);
		out[n] = '\0';
		while (n > 0 && out[n - 1] == ' ') {
			out[--n] = '\0';
		}
	}

	p = break_at;
	while (*p == ' ')
		p++;
	if (p == row_start && *p != '\0')
		p++;
	*cursor = p;
	return 1;
}

/**
 * @brief Antal visningsrader efter radbrytning för en hjälpflik.
 */
static int help_topic_display_rows(const char *const *lines, int line_count, int width)
{
	int total = 0;
	int i;

	if (lines == NULL || line_count <= 0)
		return 0;
	for (i = 0; i < line_count; ++i) {
		const char *cursor = lines[i] ? lines[i] : "";
		char row[512];
		int rows = 0;

		if (cursor[0] == '\0') {
			total++;
			continue;
		}
		while (help_next_wrap_row(&cursor, width, row, sizeof(row)))
			rows++;
		if (rows < 1)
			rows = 1;
		total += rows;
	}
	return total;
}

/* ============================================================================
 *  Interaktiv hjälpdialog (F9)
 * ============================================================================ */

/**
 * @brief Visar och kör den interaktiva hjälpdialogen (F9).
 * @param st Min stations inställningar.
 */
void run_help_modal(const StationSettings *st)
{
	run_help_modal_topic(st, 0);
}

/**
 * @brief Öppnar hjälpdialogen direkt på angiven ämnesflik.
 * @param st Min stations inställningar.
 * @param initial_topic Flikindex att öppna (0..NUM_HELP_TOPICS-1).
 */
void run_help_modal_topic(const StationSettings *st, int initial_topic)
{
	(void)st;
	int current_topic = (initial_topic >= 0 && initial_topic < NUM_HELP_TOPICS) ? initial_topic : 0;
	int scroll_offset = 0;
	curs_set(0);

	while (1) {
		I18nLang lang = i18n_lang();
		erase();
		int dialog_w = COLS - 4;
		if (dialog_w > 86) dialog_w = 86;
		if (dialog_w < 56) dialog_w = 56;
		if (dialog_w > COLS) dialog_w = COLS;

		int dialog_h = LINES - 2;
		if (dialog_h > 26) dialog_h = 26;
		if (dialog_h < 16) dialog_h = 16;
		if (dialog_h > LINES) dialog_h = LINES;

		int top_y = (LINES - dialog_h) / 2;
		int left_x = (COLS - dialog_w) / 2;
		if (top_y < 0) top_y = 0;
		if (left_x < 0) left_x = 0;

		/* Bakgrundsfyllning */
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < dialog_h; ++r) {
			mvhline(top_y + r, left_x, ' ', dialog_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		/* Fönsterram med rubrik (inklusive version och byggdatum) */
		char help_title[128];
		snprintf(help_title, sizeof(help_title),
			 i18n(MSG_HELP_TITLE_LONG), APP_TITLE_STRING, APP_BUILD_DATE);
		if (utf8_display_width(help_title) + 4 > dialog_w) {
			snprintf(help_title, sizeof(help_title),
				 i18n(MSG_HELP_TITLE_SHORT), APP_TITLE_STRING, APP_BUILD_DATE);
		}
		draw_box_with_title(top_y, left_x, dialog_h, dialog_w, help_title, 1);

		/* Tvåradig flikrad så att alla 9 flikar alltid är synliga och klickbara */
		int tab_y1 = top_y + 1;
		int tab_y2 = top_y + 2;
		int tab_row[NUM_HELP_TOPICS];
		int tab_x1[NUM_HELP_TOPICS];
		int tab_x2[NUM_HELP_TOPICS];
		int cur_ty = tab_y1;
		int cur_tx = left_x + 2;
		int max_tx = left_x + dialog_w - 2;
		for (int t = 0; t < NUM_HELP_TOPICS; ++t) {
			const char *tname = help_topic_tab_name(t, lang);
			if (tname == NULL)
				tname = help_topic_tab_name(t, I18N_SV);
			int tlen = utf8_display_width(tname);
			if (cur_tx + tlen + 2 > max_tx && cur_ty == tab_y1) {
				cur_ty = tab_y2;
				cur_tx = left_x + 2;
			}
			if (cur_tx + tlen + 2 <= max_tx) {
				tab_row[t] = cur_ty;
				tab_x1[t] = cur_tx;
				tab_x2[t] = cur_tx + tlen + 1;
				if (t == current_topic) {
					attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
					mvprintw(cur_ty, cur_tx, " %s ", tname);
					attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_FIELD_INACTIVE));
					mvprintw(cur_ty, cur_tx, " %s ", tname);
					attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
				}
			} else {
				tab_row[t] = -1;
				tab_x1[t] = -1;
				tab_x2[t] = -1;
			}
			cur_tx += tlen + 3;
		}

		/* Avgränsningslinje under flikarna */
		int sep_y = top_y + 3;
		attron(COLOR_PAIR(CP_BORDER));
		mvhline(sep_y, left_x + 1, ACS_HLINE, dialog_w - 2);
		attroff(COLOR_PAIR(CP_BORDER));

		/* Avsnittets underrubrik */
		const char *topic_title = help_topic_title(current_topic, lang);
		if (topic_title == NULL)
			topic_title = help_topic_title(current_topic, I18N_SV);
		char title_clip[128];
		utf8_pad_or_clip(title_clip, sizeof(title_clip), topic_title, dialog_w - 6, 0);
		attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		mvprintw(sep_y + 1, left_x + 3, "%s", title_clip);
		attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

		/* Textinnehåll: källrader bryts till visningsrader så att hela texten syns. */
		int avail_text_rows = dialog_h - 8;
		if (avail_text_rows < 1) avail_text_rows = 1;

		const char *const *lines = help_topic_lines(current_topic, lang);
		int src_lines = help_topic_line_count(current_topic, lang);
		int text_w = dialog_w - 6;
		int total_lines;
		if (lines == NULL || src_lines == 0) {
			lines = help_topic_lines(current_topic, I18N_SV);
			src_lines = help_topic_line_count(current_topic, I18N_SV);
		}
		if (text_w < 1) text_w = 1;
		total_lines = help_topic_display_rows(lines, src_lines, text_w);

		if (scroll_offset + avail_text_rows > total_lines) {
			scroll_offset = total_lines - avail_text_rows;
		}
		if (scroll_offset < 0) scroll_offset = 0;

		{
			int display_idx = 0;
			int drawn = 0;
			int src_i;

			for (src_i = 0; src_i < src_lines && drawn < avail_text_rows; ++src_i) {
				const char *src = (lines[src_i] != NULL) ? lines[src_i] : "";
				const char *cursor = src;
				int heading = help_line_is_heading(src);
				char row[512];

				if (src[0] == '\0') {
					if (display_idx >= scroll_offset) {
						int row_y = sep_y + 2 + drawn;
						attron(COLOR_PAIR(CP_LOG_ROW));
						mvprintw(row_y, left_x + 3, "%s", "");
						attroff(COLOR_PAIR(CP_LOG_ROW));
						drawn++;
					}
					display_idx++;
					continue;
				}

				while (help_next_wrap_row(&cursor, text_w, row, sizeof(row))) {
					if (display_idx >= scroll_offset && drawn < avail_text_rows) {
						int row_y = sep_y + 2 + drawn;
						char line_clip[256];
						utf8_pad_or_clip(line_clip, sizeof(line_clip), row, text_w, 0);
						if (heading) {
							attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
							mvprintw(row_y, left_x + 3, "%s", line_clip);
							attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
						} else {
							attron(COLOR_PAIR(CP_LOG_ROW));
							mvprintw(row_y, left_x + 3, "%s", line_clip);
							attroff(COLOR_PAIR(CP_LOG_ROW));
						}
						drawn++;
					}
					display_idx++;
					if (drawn >= avail_text_rows && display_idx > scroll_offset)
						break;
				}
			}
		}

		/* Avgränsningslinje över bottenraden */
		int bot_line_y = top_y + dialog_h - 3;
		attron(COLOR_PAIR(CP_BORDER));
		mvhline(bot_line_y, left_x + 1, ACS_HLINE, dialog_w - 2);
		attroff(COLOR_PAIR(CP_BORDER));

		/* Navigeringsinstruktioner längst ned (UTF-8-klippt så den ej krockar med [100%]) */
		int footer_w = dialog_w - 16;
		if (footer_w < 10) footer_w = 10;
		char footer_clip[128];
		utf8_pad_or_clip(footer_clip, sizeof(footer_clip),
				 i18n(MSG_HELP_FOOTER), footer_w, 0);
		attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
		mvprintw(bot_line_y + 1, left_x + 3, "%s", footer_clip);
		attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

		/* Rullningsindikator om innehållet är längre än fönstret */
		if (total_lines > avail_text_rows) {
			int pct = (int)((double)(scroll_offset + avail_text_rows) / (double)total_lines * 100.0);
			if (pct > 100) pct = 100;
			attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
			mvprintw(bot_line_y + 1, left_x + dialog_w - 12, "[%3d%%]", pct);
			attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		}

		refresh();

		wint_t wch = 0;
		int ires = tui_poll_get_wch(-1, &wch);
		int ch = (ires == ERR) ? ERR : ((ires == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					if (scroll_offset > 0) scroll_offset -= 3;
					if (scroll_offset < 0) scroll_offset = 0;
					continue;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					scroll_offset += 3;
					if (scroll_offset + avail_text_rows > total_lines) {
						scroll_offset = total_lines - avail_text_rows;
					}
					if (scroll_offset < 0) scroll_offset = 0;
					continue;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y == tab_y1 || mev.y == tab_y2) {
						for (int t = 0; t < NUM_HELP_TOPICS; ++t) {
							if (mev.y == tab_row[t] && mev.x >= tab_x1[t] && mev.x <= tab_x2[t]) {
								current_topic = t;
								scroll_offset = 0;
								break;
							}
						}
						continue;
					} else if (mev.y < top_y || mev.y >= top_y + dialog_h ||
						   mev.x < left_x || mev.x >= left_x + dialog_w) {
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

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			curs_set(1);
			break;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			curs_set(1);
			break;
		} else if (ch == 27 || ch == KEY_F(9) || ch == 'q' || ch == 'Q' || ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
			curs_set(1);
			break;
		} else if (ch >= '1' && ch <= '0' + NUM_HELP_TOPICS) {
			current_topic = ch - '1';
			scroll_offset = 0;
		} else if (ch == KEY_LEFT || ch == KEY_BTAB) {
			current_topic = (current_topic + NUM_HELP_TOPICS - 1) % NUM_HELP_TOPICS;
			scroll_offset = 0;
		} else if (ch == KEY_RIGHT || ch == '\t') {
			current_topic = (current_topic + 1) % NUM_HELP_TOPICS;
			scroll_offset = 0;
		} else if (ch == KEY_UP) {
			if (scroll_offset > 0) scroll_offset--;
		} else if (ch == KEY_DOWN) {
			if (scroll_offset + avail_text_rows < total_lines) scroll_offset++;
		} else if (ch == KEY_PPAGE) {
			scroll_offset -= avail_text_rows;
			if (scroll_offset < 0) scroll_offset = 0;
		} else if (ch == KEY_NPAGE) {
			scroll_offset += avail_text_rows;
			if (scroll_offset + avail_text_rows > total_lines) {
				scroll_offset = total_lines - avail_text_rows;
			}
			if (scroll_offset < 0) scroll_offset = 0;
		} else if (ch == KEY_HOME) {
			scroll_offset = 0;
		} else if (ch == KEY_END) {
			scroll_offset = total_lines - avail_text_rows;
			if (scroll_offset < 0) scroll_offset = 0;
		}
	}
}
