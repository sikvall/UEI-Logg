/**
 * @file rig_settings.c
 * @brief Dedikerad inställningssida för radiostyrning (CAT / Hamlib) med live-debugruta (> / <).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "rig_settings.h"
#include "rig_cat.h"
#include "settings.h"
#include "help.h"
#include "i18n.h"
#include "tui.h"
#include "util.h"

#include <dirent.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define RIG_SETTINGS_FIELDS 19

static const int BAUD_OPTIONS[] = { 0, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200 };
#define BAUD_OPTION_COUNT 9

typedef struct {
	const char *label;
	MsgId       label_id;
	int         data_bits;
	int         parity;
	int         stop_bits;
} FramePreset;

static const FramePreset FRAME_PRESETS[] = {
	{ NULL,                 MSG_RIG_MODEL_STD_AUTO, 0, RIG_CFG_PARITY_AUTO, 0 },
	{ "8N1 (Icom/Kenwood)", MSG_COUNT,              8, RIG_CFG_PARITY_NONE, 1 },
	{ NULL,                 MSG_RIG_FRAME_8N2,      8, RIG_CFG_PARITY_NONE, 2 },
	{ "8E1",                MSG_COUNT,              8, RIG_CFG_PARITY_EVEN, 1 },
	{ "8O1",                MSG_COUNT,              8, RIG_CFG_PARITY_ODD,  1 },
	{ "7E1",                MSG_COUNT,              7, RIG_CFG_PARITY_EVEN, 1 }
};
#define FRAME_PRESET_COUNT 6

typedef struct {
	const char *label;
	MsgId       label_id;
	int         dtr;
	int         rts;
} LinePreset;

static const LinePreset LINE_PRESETS[] = {
	{ NULL,       MSG_RIG_LINE_SAFE, RIG_LINE_OFF,   RIG_LINE_OFF   },
	{ NULL,       MSG_RIG_LINE_CIV,  RIG_LINE_ON,    RIG_LINE_OFF   },
	{ "OFF / ON", MSG_COUNT,         RIG_LINE_OFF,   RIG_LINE_ON    },
	{ "ON / ON",  MSG_COUNT,         RIG_LINE_ON,    RIG_LINE_ON    },
	{ NULL,       MSG_RIG_LINE_AUTO, RIG_LINE_UNSET, RIG_LINE_UNSET }
};
#define LINE_PRESET_COUNT 5

typedef struct {
	MsgId label_id;
	int   poll_ms;
	int   timeout_ms;
} TimingPreset;

static const TimingPreset TIMING_PRESETS[] = {
	{ MSG_RIG_TIMING_RT,      20,   300  },
	{ MSG_RIG_TIMING_FASTEST, 50,   400  },
	{ MSG_RIG_TIMING_FAST,    100,  500  },
	{ MSG_RIG_TIMING_STD,     250,  500  },
	{ MSG_RIG_TIMING_CALM,    500,  500  },
	{ MSG_RIG_TIMING_OLD,     1000, 1000 }
};
#define TIMING_PRESET_COUNT 6

/**
 * @brief Söker upp index i BAUD_OPTIONS för angiven baudrate (fallback 0 = Auto).
 */
static int find_baud_idx(int baud)
{
	for (int i = 0; i < BAUD_OPTION_COUNT; ++i) {
		if (BAUD_OPTIONS[i] == baud) return i;
	}
	return 0;
}

/**
 * @brief Söker upp index i FRAME_PRESETS för angivna databitar/paritet/stoppbitar.
 */
static int find_frame_idx(const RigConfig *cfg)
{
	for (int i = 0; i < FRAME_PRESET_COUNT; ++i) {
		if (FRAME_PRESETS[i].data_bits == cfg->data_bits &&
		    FRAME_PRESETS[i].parity == cfg->parity &&
		    FRAME_PRESETS[i].stop_bits == cfg->stop_bits) {
			return i;
		}
	}
	return 0;
}

/**
 * @brief Söker upp index i LINE_PRESETS för angiven DTR/RTS-kombination.
 */
static int find_line_idx(const RigConfig *cfg)
{
	for (int i = 0; i < LINE_PRESET_COUNT; ++i) {
		if (LINE_PRESETS[i].dtr == cfg->dtr_state &&
		    LINE_PRESETS[i].rts == cfg->rts_state) {
			return i;
		}
	}
	return 0;
}

/**
 * @brief Söker upp index i TIMING_PRESETS för angivet pollningsintervall (standard: 250 ms).
 */
static int find_timing_idx(const RigConfig *cfg)
{
	for (int i = 0; i < TIMING_PRESET_COUNT; ++i) {
		if (TIMING_PRESETS[i].poll_ms == cfg->poll_ms) {
			return i;
		}
	}
	return 3; /* Standard: 250 ms */
}

/**
 * @brief Ritar live-debugrutan med hexdump (> TX / < RX) och aktuell anslutningsstatus.
 */
static void draw_rig_debug_box(int top_y, int left_x, int box_h, int box_w,
			       int paused, const RigSnapshot *snap)
{
	if (box_h < 5 || box_w < 24) return;

	const char *title = paused ?
		i18n(MSG_RIG_DBG_TITLE_PAUSED) :
		i18n(MSG_RIG_DBG_TITLE);
	draw_box_with_title(top_y, left_x, box_h, box_w, title, 0);

	int inner_w = box_w - 2;
	int log_rows = box_h - 4; /* 2 rader längst ned för live-status + avläst frekvens */
	if (log_rows < 1) log_rows = 1;

	/* Rensa insidan */
	attron(COLOR_PAIR(CP_MAIN_BG));
	for (int r = 0; r < box_h - 2; ++r) {
		mvhline(top_y + 1 + r, left_x + 1, ' ', inner_w);
	}
	attroff(COLOR_PAIR(CP_MAIN_BG));

	RigDebugEntry entries[64];
	int max_req = (log_rows < 64) ? log_rows : 64;
	int cnt = rig_cat_get_debug_entries(entries, max_req);

	if (cnt == 0) {
		attron(COLOR_PAIR(CP_BORDER));
		char empty_buf[128];
		utf8_pad_or_clip(empty_buf, sizeof(empty_buf),
				 i18n(MSG_RIG_DBG_EMPTY),
				 inner_w - 1, 0);
		mvprintw(top_y + 1, left_x + 2, "%s", empty_buf);
		attroff(COLOR_PAIR(CP_BORDER));
	} else {
		int show_ts = (inner_w >= 40);
		int prefix_len = show_ts ? 15 : 2;
		int avail = inner_w - prefix_len;
		size_t bpl = 8;
		int mid_gap = 0;
		int ascii_gap = 2;

		if (avail >= 68) {
			bpl = 16;
			mid_gap = 1;
			ascii_gap = 2;
		} else if (avail >= 51) {
			bpl = 12;
			mid_gap = 0;
			ascii_gap = 2;
		} else if (avail >= 50) {
			bpl = 12;
			mid_gap = 0;
			ascii_gap = 1;
		} else if (avail >= 35) {
			bpl = 8;
			mid_gap = 0;
			ascii_gap = 2;
		} else if (avail >= 34) {
			bpl = 8;
			mid_gap = 0;
			ascii_gap = 1;
		} else {
			int calc = (avail - 2) / 4;
			bpl = (size_t)((calc >= 4) ? calc : 4);
			mid_gap = 0;
			ascii_gap = 1;
		}

		struct {
			int  pair;
			int  attr;
			char text[224];
		} vis[128];
		int vtotal = 0;
		const int VCAP = 128;

		for (int i = 0; i < cnt; ++i) {
			const RigDebugEntry *e = &entries[i];
			char prefix = '*';
			int pair = CP_BORDER;
			int attr = 0;
			if (e->dir == RIG_DIR_TX) {
				prefix = '>';
				pair = CP_TITLE;
				attr = A_BOLD;
			} else if (e->dir == RIG_DIR_RX) {
				prefix = '<';
				pair = CP_SW_OK;
				attr = A_BOLD;
			} else if (e->dir == RIG_DIR_ERROR) {
				prefix = '!';
				pair = CP_STATUS_WARN;
				attr = A_BOLD;
			}

			if (e->raw_len > 0) {
				for (size_t off = 0; off < e->raw_len; off += bpl) {
					size_t chunk = e->raw_len - off;
					if (chunk > bpl) chunk = bpl;
					char hex_line[160];
					rig_cat_format_hexdump_line(e->raw + off, chunk, bpl,
								    mid_gap, ascii_gap,
								    hex_line, sizeof(hex_line));
					int slot = vtotal % VCAP;
					vis[slot].pair = pair;
					vis[slot].attr = attr;
					if (off == 0) {
						if (show_ts) {
							snprintf(vis[slot].text, sizeof(vis[slot].text),
								 "%.12s %c %s", e->time_str, prefix, hex_line);
						} else {
							snprintf(vis[slot].text, sizeof(vis[slot].text),
								 "%c %s", prefix, hex_line);
						}
					} else {
						snprintf(vis[slot].text, sizeof(vis[slot].text),
							 "%*s%s", prefix_len, "", hex_line);
					}
					vtotal++;
				}
			} else {
				int slot = vtotal % VCAP;
				vis[slot].pair = pair;
				vis[slot].attr = attr;
				if (show_ts) {
					snprintf(vis[slot].text, sizeof(vis[slot].text),
						 "%.12s %c %.180s", e->time_str, prefix, e->line);
				} else {
					snprintf(vis[slot].text, sizeof(vis[slot].text),
						 "%c %.180s", prefix, e->line);
				}
				vtotal++;
			}
		}

		int kept = (vtotal < VCAP) ? vtotal : VCAP;
		int show_n = (kept < log_rows) ? kept : log_rows;
		int first_idx = vtotal - show_n;
		for (int r = 0; r < show_n; ++r) {
			int slot = (first_idx + r) % VCAP;
			char clipped[224];
			utf8_pad_or_clip(clipped, sizeof(clipped),
					 vis[slot].text, inner_w, 0);
			attron(COLOR_PAIR(vis[slot].pair) | vis[slot].attr);
			mvprintw(top_y + 1 + r, left_x + 1, "%s", clipped);
			attroff(COLOR_PAIR(vis[slot].pair) | vis[slot].attr);
		}
	}

	/* Live-status längst ned i debugrutan */
	int st_y = top_y + box_h - 3;
	int fr_y = top_y + box_h - 2;
	if (st_y > top_y && fr_y < top_y + box_h - 1) {
		char st_line[160];
		int st_pair = (snap->state == RIG_CONN_CONNECTED) ? CP_SW_OK :
			      (snap->state == RIG_CONN_CONNECTING) ? CP_SW_WARN :
			      (snap->state == RIG_CONN_ERROR || snap->state == RIG_CONN_LOCKED) ?
			      CP_STATUS_WARN : CP_LABEL;
		snprintf(st_line, sizeof(st_line), " Status: %s",
			 snap->status_msg[0] ? snap->status_msg : i18n(MSG_RIG_DBG_OFF));
		char clip[160];
		utf8_pad_or_clip(clip, sizeof(clip), st_line, inner_w, 0);
		attron(COLOR_PAIR(st_pair) | A_BOLD);
		mvprintw(st_y, left_x + 1, "%s", clip);
		attroff(COLOR_PAIR(st_pair) | A_BOLD);

		char fr_line[160];
		if (snap->state == RIG_CONN_CONNECTED && snap->freq_mhz_str[0] != '\0') {
			snprintf(fr_line, sizeof(fr_line), i18n(MSG_RIG_DBG_READ_FMT),
				 snap->freq_mhz_str,
				 snap->band[0] ? snap->band : "-",
				 snap->raw_mode[0] ? snap->raw_mode : "-");
		} else {
			copy_str(fr_line, sizeof(fr_line), i18n(MSG_RIG_DBG_READ_NONE));
		}
		utf8_pad_or_clip(clip, sizeof(clip), fr_line, inner_w, 0);
		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(fr_y, left_x + 1, "%s", clip);
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
	}
}

/**
 * @brief Öppnar en sökbar modal lista över samtliga Hamlib-radiomodeller och uppdaterar cfg.
 */
static void run_model_picker_modal(RigConfig *cfg)
{
	RigModelInfo *models = NULL;
	int total = 0;
	if (rig_cat_list_models(&models, &total) != 0 || !models || total <= 0) {
		if (models) free(models);
		return;
	}

	int *filtered = malloc((size_t)total * sizeof(int));
	if (!filtered) {
		free(models);
		return;
	}

	char query[32] = "";
	int sel = 0;
	int scroll = 0;

	/* Förvälj aktuell modell */
	for (int i = 0; i < total; ++i) {
		if (models[i].model_id == cfg->model_id) {
			sel = i;
			break;
		}
	}

	curs_set(1);
	timeout(-1);
	UiDoubleClickState model_dbl;
	tui_reset_double_click(&model_dbl);

	while (1) {
		int fcnt = 0;
		for (int i = 0; i < total; ++i) {
			if (query[0] == '\0') {
				filtered[fcnt++] = i;
			} else {
				char comb[96];
				snprintf(comb, sizeof(comb), "%d %s %s",
					 models[i].model_id, models[i].mfg_name, models[i].model_name);
				if (utf8_contains_ci(comb, query)) {
					filtered[fcnt++] = i;
				}
			}
		}
		if (sel >= fcnt) sel = (fcnt > 0) ? fcnt - 1 : 0;
		if (sel < 0) sel = 0;

		int box_w = (COLS >= 66) ? 62 : COLS - 4;
		if (box_w < 20) box_w = 20;
		if (box_w > COLS) box_w = COLS;
		int box_h = (LINES >= 20) ? LINES - 6 : LINES - 2;
		if (box_h < 8) box_h = 8;
		if (box_h > LINES) box_h = LINES;
		int bx = (COLS - box_w) / 2;
		int by = (LINES - box_h) / 2;
		if (bx < 0) bx = 0;
		if (by < 0) by = 0;
		int vis = box_h - 4;
		if (vis < 1) vis = 1;

		if (sel < scroll) scroll = sel;
		if (sel >= scroll + vis) scroll = sel - vis + 1;
		if (scroll < 0) scroll = 0;

		draw_box_with_title(by, bx, box_h, box_w, i18n(MSG_RIG_PICK_MODEL_TITLE), 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h - 2; ++r) {
			mvhline(by + 1 + r, bx + 1, ' ', box_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
		mvprintw(by + 1, bx + 2, i18n(MSG_RIG_PICK_SEARCH_FMT), fcnt);
		attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
		int qx = bx + 22;
		int qfield_w = (bx + box_w - 2) - qx;
		if (qfield_w > 26) qfield_w = 26;
		int qinner_w = (qfield_w > 2) ? (qfield_w - 2) : 0;
		if (qinner_w > 0) {
			char qclip[64];
			int qdisp = utf8_display_width(query);
			const char *qview = query;
			if (qdisp > qinner_w) {
				size_t off = utf8_char_to_byte(query, qdisp - qinner_w);
				qview = query + off;
			}
			utf8_pad_or_clip(qclip, sizeof(qclip), qview, qinner_w, 0);
			attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
			mvprintw(by + 1, qx, " %s ", qclip);
			attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		}

		for (int i = 0; i < vis; ++i) {
			int idx = scroll + i;
			if (idx >= fcnt) break;
			const RigModelInfo *m = &models[filtered[idx]];
			char row_txt[96];
			snprintf(row_txt, sizeof(row_txt), "%5d  %-16.16s  %s",
				 m->model_id, m->mfg_name, m->model_name);
			char clip[96];
			utf8_pad_or_clip(clip, sizeof(clip), row_txt, box_w - 4, 0);
			int pair = (idx == sel) ? CP_LOG_SELECTED : CP_LOG_ROW;
			int attr = (idx == sel) ? A_BOLD : 0;
			attron(COLOR_PAIR(pair) | attr);
			mvprintw(by + 3 + i, bx + 2, "%s", clip);
			attroff(COLOR_PAIR(pair) | attr);
		}

		if (qinner_w > 0) {
			int qdisp = utf8_display_width(query);
			int qcur = (qdisp > qinner_w) ? qinner_w : qdisp;
			move(by + 1, qx + 1 + qcur);
		}
		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		int ch = (res == ERR) ? ERR :
			 ((res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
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
					if (mev.y >= by + 3 && mev.y < by + 3 + vis &&
					    mev.x >= bx && mev.x < bx + box_w) {
						int idx = scroll + (mev.y - (by + 3));
						if (idx >= 0 && idx < fcnt) {
							sel = idx;
							if ((mev.bstate & BUTTON1_DOUBLE_CLICKED) ||
							    tui_check_double_click(&model_dbl, idx, tui_now_ms())) {
								ch = '\n';
							} else {
								continue;
							}
						} else {
							tui_reset_double_click(&model_dbl);
							continue;
						}
					} else if (mev.y < by || mev.y >= by + box_h ||
						   mev.x < bx || mev.x >= bx + box_w) {
						tui_reset_double_click(&model_dbl);
						ch = 27;
					} else {
						tui_reset_double_click(&model_dbl);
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
			break;
		} else if (ch == 27) {
			break;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
			if (fcnt > 0 && sel >= 0 && sel < fcnt) {
				cfg->model_id = models[filtered[sel]].model_id;
			}
			break;
		} else if (ch == KEY_UP) {
			if (sel > 0) sel--;
		} else if (ch == KEY_DOWN) {
			if (sel + 1 < fcnt) sel++;
		} else if (ch == KEY_PPAGE) {
			sel -= vis;
			if (sel < 0) sel = 0;
		} else if (ch == KEY_NPAGE) {
			sel += vis;
			if (sel >= fcnt) sel = (fcnt > 0) ? fcnt - 1 : 0;
		} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
			size_t qlen = strlen(query);
			if (qlen > 0) {
				query[qlen - 1] = '\0';
				sel = 0;
				scroll = 0;
			}
		} else if (res == OK && wch >= 32 && wch < 127) {
			size_t qlen = strlen(query);
			if (qlen + 1 < sizeof(query)) {
				query[qlen] = (char)wch;
				query[qlen + 1] = '\0';
				sel = 0;
				scroll = 0;
			}
		}
	}

	timeout(50);
	free(filtered);
	free(models);
}

/**
 * @brief Lägger till en unik port-/adresskandidat i listan för portskannern.
 */
static void add_port_candidate(char ports[][256], int *cnt, int max_cnt, const char *path)
{
	if (*cnt >= max_cnt || !path || path[0] == '\0') return;
	for (int i = 0; i < *cnt; ++i) {
		if (strcmp(ports[i], path) == 0) return;
	}
	copy_str(ports[*cnt], 256, path);
	(*cnt)++;
}

/**
 * @brief Skannar tillgängliga USB-/serieportar eller TCP-adresser och låter användaren välja en.
 */
static void run_port_scanner_modal(RigConfig *cfg)
{
	char ports[48][256];
	int cnt = 0;

	if (cfg->conn_type == RIG_CONN_TYPE_RIGCTLD) {
		add_port_candidate(ports, &cnt, 48, "127.0.0.1:4532");
		add_port_candidate(ports, &cnt, 48, "localhost:4532");
	} else if (cfg->conn_type == RIG_CONN_TYPE_FLRIG) {
		add_port_candidate(ports, &cnt, 48, "127.0.0.1:12345");
		add_port_candidate(ports, &cnt, 48, "localhost:12345");
	} else {
		/* 1. /dev/serial/by-id/ (stabila sökvägar, visar IC-7300 tydligt!) */
		DIR *d = opendir("/dev/serial/by-id");
		if (d) {
			struct dirent *de;
			while ((de = readdir(d)) != NULL) {
				if (de->d_name[0] == '.') continue;
				char full[PATH_MAX];
				snprintf(full, sizeof(full), "/dev/serial/by-id/%s", de->d_name);
				add_port_candidate(ports, &cnt, 48, full);
			}
			closedir(d);
		}
		/* 2. /dev/ttyUSB* och /dev/ttyACM* */
		d = opendir("/dev");
		if (d) {
			struct dirent *de;
			while ((de = readdir(d)) != NULL) {
				if (strncmp(de->d_name, "ttyUSB", 6) == 0 ||
				    strncmp(de->d_name, "ttyACM", 6) == 0) {
					char full[256];
					snprintf(full, sizeof(full), "/dev/%.100s", de->d_name);
					add_port_candidate(ports, &cnt, 48, full);
				}
			}
			closedir(d);
		}
		add_port_candidate(ports, &cnt, 48, "/dev/ttyUSB0");
		add_port_candidate(ports, &cnt, 48, "/dev/ttyUSB1");
		add_port_candidate(ports, &cnt, 48, "/dev/ttyACM0");
	}

	int sel = 0;
	int scroll = 0;
	for (int i = 0; i < cnt; ++i) {
		if (strcmp(ports[i], cfg->port) == 0) {
			sel = i;
			break;
		}
	}

	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (COLS >= 74) ? 70 : COLS - 4;
		int vis = (cnt < LINES - 6) ? cnt : LINES - 6;
		if (vis < 3) vis = 3;
		if (sel < scroll) scroll = sel;
		if (sel >= scroll + vis) scroll = sel - vis + 1;
		if (scroll < 0) scroll = 0;
		if (cnt > vis && scroll > cnt - vis) scroll = cnt - vis;
		int box_h = vis + 2;
		int bx = (COLS - box_w) / 2;
		int by = (LINES - box_h) / 2;

		draw_box_with_title(by, bx, box_h, box_w, i18n(MSG_RIG_PICK_PORT_TITLE), 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < vis; ++r) {
			mvhline(by + 1 + r, bx + 1, ' ', box_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		for (int i = 0; i < vis && scroll + i < cnt; ++i) {
			int idx = scroll + i;
			char clip[128];
			utf8_pad_or_clip(clip, sizeof(clip), ports[idx], box_w - 4, 0);
			int pair = (idx == sel) ? CP_LOG_SELECTED : CP_LOG_ROW;
			int attr = (idx == sel) ? A_BOLD : 0;
			attron(COLOR_PAIR(pair) | attr);
			mvprintw(by + 1 + i, bx + 2, "%s", clip);
			attroff(COLOR_PAIR(pair) | attr);
		}
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(250, &wch);
		if (input_res == ERR) continue;
		int ch = (input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2;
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
					if (mev.y >= by + 1 && mev.y < by + 1 + vis &&
					    mev.x >= bx && mev.x < bx + box_w) {
						int idx = scroll + (mev.y - (by + 1));
						if (idx >= 0 && idx < cnt) {
							sel = idx;
							ch = '\n';
						} else {
							continue;
						}
					} else if (mev.y < by || mev.y >= by + box_h ||
						   mev.x < bx || mev.x >= bx + box_w) {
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
			break;
		} else if (ch == 27) {
			break;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			if (cnt > 0 && sel >= 0 && sel < cnt) {
				copy_str(cfg->port, sizeof(cfg->port), ports[sel]);
			}
			break;
		} else if (ch == KEY_UP || ch == 'k') {
			sel = (sel - 1 + cnt) % cnt;
		} else if (ch == KEY_DOWN || ch == 'j') {
			sel = (sel + 1) % cnt;
		}
	}
	timeout(50);
	curs_set(1);
}

/**
 * @brief Ritar en valrad ([ värde ]) i radioinställningssidan.
 */
static void draw_rig_toggle_row(int row, int colon_col, int fcol, int val_w,
				const char *label, const char *val, int is_active,
				int *cur_y, int *cur_x)
{
	if (row < 2 || row >= LINES - 2) return;
	attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
	int llen = utf8_display_width(label);
	mvprintw(row, colon_col - llen, "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

	char buf[96];
	utf8_pad_or_clip(buf, sizeof(buf), val, val_w, 0);
	int pair = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(pair) | (is_active ? A_BOLD : 0));
	mvprintw(row, fcol, "[ %s ]", buf);
	attroff(COLOR_PAIR(pair) | (is_active ? A_BOLD : 0));

	if (is_active && cur_y && cur_x) {
		*cur_y = row;
		*cur_x = fcol + 2;
	}
}

/**
 * @brief Returnerar pekare till textfältet i RigConfig för angivet fältindex (port, CI-V eller extra_conf).
 */
static char *get_rig_text_field_ptr(RigConfig *cfg, int idx, size_t *max_len)
{
	if (idx == 3) {
		if (max_len) *max_len = sizeof(cfg->port);
		return cfg->port;
	}
	if (idx == 8) {
		if (max_len) *max_len = sizeof(cfg->civ_addr);
		return cfg->civ_addr;
	}
	if (idx == 10) {
		if (max_len) *max_len = sizeof(cfg->extra_conf);
		return cfg->extra_conf;
	}
	return NULL;
}

/**
 * @brief Startar om eller stoppar CAT-tråden enligt aktuella radioinställningar och sparar station.conf.
 */
static int apply_and_save_rig_settings(const StationSettings *st)
{
	if (!st) return -1;
	if (st->rig.enabled && rig_cat_has_hamlib()) {
		rig_cat_start(&st->rig);
	} else {
		rig_cat_stop();
	}
	return save_station_settings(CONFIG_FILE, st);
}

/**
 * @brief Kör helskärmseditorn för Radiostyrning / CAT (F12 -> F4) med live-debugruta.
 * @return 1 om inställningar redigerades, annars 0.
 */
int run_rig_settings_editor(StationSettings *edit, char *status_msg, size_t status_sz)
{
	if (!edit) return 0;

	if (!rig_cat_has_hamlib()) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_SET_NO_HAMLIB_MSG));
		}
		return 0;
	}

	int active = 0;
	int cursor_pos = 0;
	int debug_paused = 0;
	int text_dirty = 0;
	int save_failed = 0;
	int has_dialout = rig_cat_user_in_dialout();
	uint64_t last_dbg_seq = 0;
	uint64_t last_snap_seq = 0;
	int need_full_redraw = 1;

	/* Slå på Hamlib TX/RX-spårning för live-debugrutan */
	rig_cat_set_trace_enabled(1);
	timeout(50);

	int cur_y = 3, cur_x = 22;

	while (1) {
		int side_by_side = (COLS >= 96 && LINES >= 21);
		int colon_col = 18;
		int fcol = colon_col + 2;
		int val_w = side_by_side ? 26 : ((COLS - fcol - 8 > 32) ? 32 : COLS - fcol - 8);
		if (val_w < 16) val_w = 16;

		int dbg_y, dbg_x, dbg_h, dbg_w;
		if (side_by_side) {
			dbg_x = fcol + val_w + 5;
			dbg_w = COLS - dbg_x - 2;
			dbg_y = 2;
			dbg_h = LINES - 6;
		} else {
			dbg_x = 2;
			dbg_w = COLS - 4;
			dbg_y = 21;
			dbg_h = LINES - dbg_y - 3;
		}

		RigSnapshot snap;
		rig_cat_get_snapshot(&snap);

		if (need_full_redraw) {
			erase();
			draw_top_bar(edit);

			char box_title[96];
			snprintf(box_title, sizeof(box_title),
				 i18n(MSG_RIG_TITLE_FMT),
				 rig_cat_hamlib_version());
			draw_box_with_title(1, 0, LINES - 2, COLS, box_title, 1);

			int r0 = 2;
			char model_label[64];
			int disp_model = (edit->rig.conn_type == RIG_CONN_TYPE_RIGCTLD) ? RIG_MODEL_ID_NETRIGCTL :
					 (edit->rig.conn_type == RIG_CONN_TYPE_FLRIG) ? RIG_MODEL_ID_FLRIG :
					 edit->rig.model_id;
			char mname[48];
			rig_cat_lookup_model_name(disp_model, mname, sizeof(mname));
			snprintf(model_label, sizeof(model_label), "%d: %s", disp_model, mname);

			const char *conn_str =
				(edit->rig.conn_type == RIG_CONN_TYPE_RIGCTLD) ? "Hamlib rigctld (TCP)" :
				(edit->rig.conn_type == RIG_CONN_TYPE_FLRIG) ? "flrig (TCP)" :
				i18n(MSG_RIG_CONN_SERIAL);

			char baud_str[32];
			if (edit->rig.baud_rate <= 0) copy_str(baud_str, sizeof(baud_str), i18n(MSG_RIG_MODEL_STD_AUTO));
			else snprintf(baud_str, sizeof(baud_str), "%d baud", edit->rig.baud_rate);

			const char *hs_str =
				(edit->rig.handshake == RIG_CFG_HS_NONE) ? i18n(MSG_RIG_HS_NONE) :
				(edit->rig.handshake == RIG_CFG_HS_HARDWARE) ? i18n(MSG_RIG_HS_HW) :
				(edit->rig.handshake == RIG_CFG_HS_XONXOFF) ? i18n(MSG_RIG_HS_SW) :
				i18n(MSG_RIG_MODEL_STD_AUTO);

			const char *sm_str =
				(edit->rig.sync_mode == RIG_SYNC_MODE_OFF) ? i18n(MSG_RIG_SYNC_OFF) :
				(edit->rig.sync_mode == RIG_SYNC_MODE_DIRECT) ? i18n(MSG_RIG_SYNC_DIRECT) :
				i18n(MSG_RIG_SYNC_SMART);

			const char *spot_str = edit->rig.qsy_on_spot ? i18n(MSG_RIG_SPOT_ON) : i18n(MSG_SET_VAL_OFF);

			int fidx = find_frame_idx(&edit->rig);
			const char *frame_str = FRAME_PRESETS[fidx].label ?
				FRAME_PRESETS[fidx].label : i18n(FRAME_PRESETS[fidx].label_id);
			int lidx = find_line_idx(&edit->rig);
			const char *line_str = LINE_PRESETS[lidx].label ?
				LINE_PRESETS[lidx].label : i18n(LINE_PRESETS[lidx].label_id);
			const char *timing_str = i18n(TIMING_PRESETS[find_timing_idx(&edit->rig)].label_id);

			draw_rig_toggle_row(r0 + 0, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_CTRL),
					    edit->rig.enabled ? i18n(MSG_SET_VAL_ON) : i18n(MSG_SET_VAL_OFF),
					    active == 0, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 1, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_CONN),
					    conn_str, active == 1, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 2, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_MODEL),
					    model_label, active == 2, &cur_y, &cur_x);
			draw_field_aligned(r0 + 3, colon_col, i18n(MSG_RIG_LBL_PORT),
					   edit->rig.port, val_w + 4, active == 3, cursor_pos, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 4, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_BAUD),
					    baud_str, active == 4, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 5, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_FRAME),
					    frame_str, active == 5, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 6, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_HS),
					    hs_str, active == 6, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 7, colon_col, fcol, val_w, "DTR / RTS",
					    line_str, active == 7, &cur_y, &cur_x);
			draw_field_aligned(r0 + 8, colon_col, i18n(MSG_RIG_LBL_CIV),
					   edit->rig.civ_addr, val_w + 4, active == 8, cursor_pos, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 9, colon_col, fcol, val_w, "Poll / Timeout",
					    timing_str, active == 9, &cur_y, &cur_x);
			draw_field_aligned(r0 + 10, colon_col, "Extra conf",
					   edit->rig.extra_conf, val_w + 4, active == 10, cursor_pos, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 11, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_SYNC_MODE),
					    sm_str, active == 11, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 12, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_QSY_SPOT),
					    spot_str, active == 12, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 13, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_QSY_FORM),
					    edit->rig.qsy_on_form_edit ? i18n(MSG_RIG_VAL_QSY_FORM_ON) : i18n(MSG_SET_VAL_OFF),
					    active == 13, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 14, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_ATU),
					    edit->rig.tune_on_band_change ? i18n(MSG_RIG_VAL_ATU_ON) : i18n(MSG_SET_VAL_OFF),
					    active == 14, &cur_y, &cur_x);

			char sm_step_str[32], sm_hf_str[32], sm_vhf_str[32];
			int cur_step = (edit->rig.smeter_db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
			snprintf(sm_step_str, sizeof(sm_step_str), "%d dB/S%s",
				 cur_step, (cur_step == 6) ? " (IARU std)" : "");
			if (edit->rig.smeter_s9_hf_dbm == RIG_SMETER_IARU_S9_HF_DBM) {
				snprintf(sm_hf_str, sizeof(sm_hf_str), "%d dBm (IARU std)",
					 edit->rig.smeter_s9_hf_dbm);
			} else {
				snprintf(sm_hf_str, sizeof(sm_hf_str), "%d dBm (std %d)",
					 edit->rig.smeter_s9_hf_dbm, RIG_SMETER_IARU_S9_HF_DBM);
			}
			if (edit->rig.smeter_s9_vhf_dbm == RIG_SMETER_IARU_S9_VHF_DBM) {
				snprintf(sm_vhf_str, sizeof(sm_vhf_str), "%d dBm (IARU std)",
					 edit->rig.smeter_s9_vhf_dbm);
			} else {
				snprintf(sm_vhf_str, sizeof(sm_vhf_str), "%d dBm (std %d)",
					 edit->rig.smeter_s9_vhf_dbm, RIG_SMETER_IARU_S9_VHF_DBM);
			}
			draw_rig_toggle_row(r0 + 15, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_SM_STEP),
					    sm_step_str, active == 15, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 16, colon_col, fcol, val_w, "S9 ref HF (<30M)",
					    sm_hf_str, active == 16, &cur_y, &cur_x);
			draw_rig_toggle_row(r0 + 17, colon_col, fcol, val_w, "S9 ref VHF/UHF",
					    sm_vhf_str, active == 17, &cur_y, &cur_x);
			int cur_dec = (edit->rig.smeter_decay_db_sec == 6) ? 6 : RIG_SMETER_DECAY_DB_SEC;
			draw_rig_toggle_row(r0 + 18, colon_col, fcol, val_w, i18n(MSG_RIG_LBL_SM_DECAY),
					    (cur_dec == 6) ? i18n(MSG_RIG_VAL_DECAY_FAST) : i18n(MSG_RIG_VAL_DECAY_STD),
					    active == 18, &cur_y, &cur_x);

			/* Permanent dialout-påminnelse (visas endast när fönstret rymmer alla 19 fält utan krock) */
			if (LINES >= 24) {
				const char *usr = getenv("USER");
				char dial_msg[160];
				int warn_dial = (!has_dialout && edit->rig.conn_type == RIG_CONN_TYPE_SERIAL) || snap.perm_denied;
				if (warn_dial) {
					snprintf(dial_msg, sizeof(dial_msg),
						 i18n(MSG_RIG_DIALOUT_WARN),
						 (usr && usr[0]) ? usr : "USERNAME");
				} else {
					copy_str(dial_msg, sizeof(dial_msg), i18n(MSG_RIG_DIALOUT_TIP));
				}
				char clip_dial[160];
				utf8_pad_or_clip(clip_dial, sizeof(clip_dial), dial_msg, COLS - 4, 0);
				attron(COLOR_PAIR(warn_dial ? CP_STATUS_WARN : CP_BORDER) | (warn_dial ? A_BOLD : 0));
				mvprintw(LINES - 3, 2, "%s", clip_dial);
				attroff(COLOR_PAIR(warn_dial ? CP_STATUS_WARN : CP_BORDER) | (warn_dial ? A_BOLD : 0));
			}

			/* Live-debugruta */
			draw_rig_debug_box(dbg_y, dbg_x, dbg_h, dbg_w, debug_paused, &snap);
			last_dbg_seq = rig_cat_get_debug_seq();
			last_snap_seq = snap.seq;

			/* Kontextkänslig funktionsknappsrad längst ned */
			UiKeyBarContext rig_kb;
			memset(&rig_kb, 0, sizeof(rig_kb));
			rig_kb.view             = KEYBAR_VIEW_RIG_SETTINGS;
			rig_kb.rig_active_field = active;
			rig_kb.rig_debug_paused = debug_paused;
			tui_draw_keybar(&rig_kb);

			curs_set((get_rig_text_field_ptr(&edit->rig, active, NULL) != NULL) ? 1 : 0);
			move(cur_y, cur_x);
			refresh();
			need_full_redraw = 0;
		}

		wint_t wch = 0;
		int res = tui_poll_get_wch(50, &wch);
		int ch = (res == ERR) ? ERR :
			 ((res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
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
					int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
					if (fk != ERR) {
						ch = fk;
					} else if (mev.y >= 2 && mev.y < 2 + RIG_SETTINGS_FIELDS &&
						   mev.y < LINES - 2 &&
						   (!side_by_side || mev.x < dbg_x)) {
						int clicked = mev.y - 2;
						if (text_dirty && clicked != active) {
							if (apply_and_save_rig_settings(edit) != 0) {
								save_failed = 1;
							}
							text_dirty = 0;
						}
						active = clicked;
						char *fp = get_rig_text_field_ptr(&edit->rig, active, NULL);
						cursor_pos = fp ? utf8_display_width(fp) : 0;
						need_full_redraw = 1;
						if (fp == NULL) {
							ch = ' ';
						} else {
							continue;
						}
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
		if (ch == ERR) {
			/* Flimmerfri partiell uppdatering av debugrutan */
			int did_update = 0;
			uint64_t cur_dbg = rig_cat_get_debug_seq();
			rig_cat_get_snapshot(&snap);
			if (!debug_paused && (cur_dbg != last_dbg_seq || snap.seq != last_snap_seq)) {
				draw_rig_debug_box(dbg_y, dbg_x, dbg_h, dbg_w, debug_paused, &snap);
				last_dbg_seq = cur_dbg;
				last_snap_seq = snap.seq;
				did_update = 1;
			}
			if (did_update) {
				move(cur_y, cur_x);
				refresh();
			}
			continue;
		}

		if (ch == KEY_RESIZE) {
			need_full_redraw = 1;
			continue;
		} else if (ch == 27 || ch == KEY_F(2) || ch == KEY_F(12)) {
			if (text_dirty) {
				if (apply_and_save_rig_settings(edit) != 0) {
					save_failed = 1;
				}
				text_dirty = 0;
			}
			rig_cat_set_trace_enabled(0);
			timeout(250);
			curs_set(1);
			if (status_msg && status_sz > 0) {
				copy_str(status_msg, status_sz,
					 save_failed ? i18n(MSG_SET_ERR_SAVE_CONF)
						     : i18n(MSG_RIG_SAVED));
			}
			return 1;
		} else if (ch == KEY_F(5)) {
			/* Återanslut / testa live direkt på sidan */
			edit->rig.enabled = 1;
			text_dirty = 0;
			if (apply_and_save_rig_settings(edit) != 0) {
				save_failed = 1;
			}
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_F(6)) {
			debug_paused = !debug_paused;
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_F(7)) {
			rig_cat_clear_debug_entries();
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_F(10) || ch == 17) {
			if (text_dirty) {
				if (apply_and_save_rig_settings(edit) != 0) {
					save_failed = 1;
				}
				text_dirty = 0;
			}
			rig_cat_set_trace_enabled(0);
			timeout(250);
			curs_set(1);
			if (save_failed && status_msg && status_sz > 0) {
				copy_str(status_msg, status_sz, i18n(MSG_SET_ERR_SAVE_CONF));
			}
			tui_request_quit();
			return 1;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(edit, 7);
			(void)tui_consume_settings_request();
			if (tui_quit_requested()) {
				rig_cat_set_trace_enabled(0);
				timeout(250);
				curs_set(1);
				return 1;
			}
			timeout(50);
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_F(3)) {
			if (active == 2 || (active != 3 && edit->rig.conn_type == RIG_CONN_TYPE_SERIAL && active < 3)) {
				int prev_m = edit->rig.model_id;
				run_model_picker_modal(&edit->rig);
				if (edit->rig.model_id != prev_m) {
					if (apply_and_save_rig_settings(edit) != 0) {
						save_failed = 1;
					}
				}
			} else {
				char prev_p[sizeof(edit->rig.port)];
				copy_str(prev_p, sizeof(prev_p), edit->rig.port);
				run_port_scanner_modal(&edit->rig);
				if (strcmp(prev_p, edit->rig.port) != 0) {
					text_dirty = 0;
					if (apply_and_save_rig_settings(edit) != 0) {
						save_failed = 1;
					}
				}
				if (active == 3) cursor_pos = utf8_display_width(edit->rig.port);
			}
			if (tui_quit_requested()) {
				rig_cat_set_trace_enabled(0);
				timeout(250);
				curs_set(1);
				return 1;
			}
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_UP || ch == KEY_BTAB) {
			if (text_dirty) {
				if (apply_and_save_rig_settings(edit) != 0) {
					save_failed = 1;
				}
				text_dirty = 0;
			}
			active = (active - 1 + RIG_SETTINGS_FIELDS) % RIG_SETTINGS_FIELDS;
			char *fp = get_rig_text_field_ptr(&edit->rig, active, NULL);
			cursor_pos = fp ? utf8_display_width(fp) : 0;
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_DOWN || ch == '\t') {
			if (text_dirty) {
				if (apply_and_save_rig_settings(edit) != 0) {
					save_failed = 1;
				}
				text_dirty = 0;
			}
			active = (active + 1) % RIG_SETTINGS_FIELDS;
			char *fp = get_rig_text_field_ptr(&edit->rig, active, NULL);
			cursor_pos = fp ? utf8_display_width(fp) : 0;
			need_full_redraw = 1;
			continue;
		}

		/* Hantera textfält (3=Port, 8=CI-V, 10=Extra conf) */
		size_t max_len = 0;
		char *tptr = get_rig_text_field_ptr(&edit->rig, active, &max_len);
		if (tptr != NULL) {
			if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				if (apply_and_save_rig_settings(edit) != 0) {
					save_failed = 1;
				}
				text_dirty = 0;
			} else if (ch == KEY_LEFT) {
				if (cursor_pos > 0) cursor_pos--;
			} else if (ch == KEY_RIGHT) {
				if (cursor_pos < utf8_display_width(tptr)) cursor_pos++;
			} else if (ch == KEY_HOME) {
				cursor_pos = 0;
			} else if (ch == KEY_END) {
				cursor_pos = utf8_display_width(tptr);
			} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(tptr, &cursor_pos);
				text_dirty = 1;
			} else if (ch == KEY_DC) {
				tptr[0] = '\0';
				cursor_pos = 0;
				text_dirty = 1;
			} else if (res == OK && wch >= 32 && wch < 127) {
				char u8[8];
				size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(tptr, max_len, &cursor_pos, u8, u8_len);
				text_dirty = 1;
			}
			need_full_redraw = 1;
			continue;
		}

		/* Snabb återställning av S9-referens (HF/VHF) till IARU-standard med r/Backspace/Del */
		if ((active == 16 || active == 17) &&
		    (ch == 'r' || ch == 'R' || ch == KEY_BACKSPACE || ch == 127 || ch == KEY_DC)) {
			if (active == 16) edit->rig.smeter_s9_hf_dbm = RIG_SMETER_IARU_S9_HF_DBM;
			else edit->rig.smeter_s9_vhf_dbm = RIG_SMETER_IARU_S9_VHF_DBM;
			if (apply_and_save_rig_settings(edit) != 0) {
				save_failed = 1;
			}
			need_full_redraw = 1;
			continue;
		}

		/* Hantera val-/cykelfält */
		int step = 0;
		if (ch == ' ' || ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == KEY_RIGHT || ch == '+') step = 1;
		else if (ch == KEY_LEFT || ch == '-') step = -1;

		if (step != 0) {
			switch (active) {
			case 0:
				edit->rig.enabled = !edit->rig.enabled;
				break;
			case 1:
				edit->rig.conn_type = (edit->rig.conn_type + step + 3) % 3;
				if (edit->rig.conn_type == RIG_CONN_TYPE_RIGCTLD &&
				    (strncmp(edit->rig.port, "/dev/", 5) == 0 ||
				     strcmp(edit->rig.port, "127.0.0.1:12345") == 0 ||
				     strcmp(edit->rig.port, "localhost:12345") == 0)) {
					copy_str(edit->rig.port, sizeof(edit->rig.port), "127.0.0.1:4532");
				} else if (edit->rig.conn_type == RIG_CONN_TYPE_FLRIG &&
					   (strncmp(edit->rig.port, "/dev/", 5) == 0 ||
					    strcmp(edit->rig.port, "127.0.0.1:4532") == 0 ||
					    strcmp(edit->rig.port, "localhost:4532") == 0)) {
					copy_str(edit->rig.port, sizeof(edit->rig.port), "127.0.0.1:12345");
				} else if (edit->rig.conn_type == RIG_CONN_TYPE_SERIAL &&
					   (strncmp(edit->rig.port, "127.", 4) == 0 ||
					    strncmp(edit->rig.port, "localhost:", 10) == 0)) {
					copy_str(edit->rig.port, sizeof(edit->rig.port), "/dev/ttyUSB0");
				}
				break;
			case 2:
				run_model_picker_modal(&edit->rig);
				break;
			case 4: {
				int idx = (find_baud_idx(edit->rig.baud_rate) + step + BAUD_OPTION_COUNT) % BAUD_OPTION_COUNT;
				edit->rig.baud_rate = BAUD_OPTIONS[idx];
				break;
			}
			case 5: {
				int idx = (find_frame_idx(&edit->rig) + step + FRAME_PRESET_COUNT) % FRAME_PRESET_COUNT;
				edit->rig.data_bits = FRAME_PRESETS[idx].data_bits;
				edit->rig.parity = FRAME_PRESETS[idx].parity;
				edit->rig.stop_bits = FRAME_PRESETS[idx].stop_bits;
				break;
			}
			case 6:
				edit->rig.handshake = (edit->rig.handshake + step + 4) % 4;
				break;
			case 7: {
				int idx = (find_line_idx(&edit->rig) + step + LINE_PRESET_COUNT) % LINE_PRESET_COUNT;
				edit->rig.dtr_state = LINE_PRESETS[idx].dtr;
				edit->rig.rts_state = LINE_PRESETS[idx].rts;
				break;
			}
			case 9: {
				int idx = (find_timing_idx(&edit->rig) + step + TIMING_PRESET_COUNT) % TIMING_PRESET_COUNT;
				edit->rig.poll_ms = TIMING_PRESETS[idx].poll_ms;
				edit->rig.timeout_ms = TIMING_PRESETS[idx].timeout_ms;
				break;
			}
			case 11:
				edit->rig.sync_mode = (edit->rig.sync_mode + step + 3) % 3;
				break;
			case 12:
				edit->rig.qsy_on_spot = !edit->rig.qsy_on_spot;
				break;
			case 13:
				edit->rig.qsy_on_form_edit = !edit->rig.qsy_on_form_edit;
				break;
			case 14:
				edit->rig.tune_on_band_change = !edit->rig.tune_on_band_change;
				break;
			case 15:
				edit->rig.smeter_db_per_s = (edit->rig.smeter_db_per_s == 3) ? 6 : 3;
				break;
			case 16:
				edit->rig.smeter_s9_hf_dbm += step;
				if (edit->rig.smeter_s9_hf_dbm < -120) edit->rig.smeter_s9_hf_dbm = -120;
				if (edit->rig.smeter_s9_hf_dbm > -40) edit->rig.smeter_s9_hf_dbm = -40;
				break;
			case 17:
				edit->rig.smeter_s9_vhf_dbm += step;
				if (edit->rig.smeter_s9_vhf_dbm < -120) edit->rig.smeter_s9_vhf_dbm = -120;
				if (edit->rig.smeter_s9_vhf_dbm > -40) edit->rig.smeter_s9_vhf_dbm = -40;
				break;
			case 18:
				edit->rig.smeter_decay_db_sec = (edit->rig.smeter_decay_db_sec == 6) ? 3 : 6;
				break;
			default:
				break;
			}
			if (apply_and_save_rig_settings(edit) != 0) {
				save_failed = 1;
			}
			need_full_redraw = 1;
		}
	}
}
