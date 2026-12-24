/**
 * @file tui_meter.c
 * @brief S-meter och TX-uteffektsmätare: synlighet, skalmappning och ritning.
 */

#include "tui.h"
#include "rig_cat.h"
#include "util.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief Returnerar 1 om S-metern/TX-effektmätaren ska visas för aktuellt läge.
 */
static int tui_smeter_is_visible(const StationSettings *st, int is_contest)
{
	if (!st || !st->rig.enabled) return 0;
	int mode = st->show_smeter;
	int allowed = (mode == SMETER_MODE_BOTH) ||
		      (mode == SMETER_MODE_DX && !is_contest) ||
		      (mode == SMETER_MODE_CONTEST && is_contest);
	if (!allowed) return 0;
	return rig_cat_has_smeter() ? 1 : 0;
}

/**
 * @brief Returnerar antal extra rader (0 eller 2) som S-metern kräver i inmatningsrutan.
 */
int tui_smeter_extra_rows(const StationSettings *st, int is_contest)
{
	return tui_smeter_is_visible(st, is_contest) ? 2 : 0;
}

/**
 * @brief Styckvis linjär interpolation från dB rel. S9 till kolumnindex [0..bar_w-1] med valbart dB/S-steg (3 eller 6).
 */
int tui_smeter_db_to_col_ex(int db_rel_s9, int db_per_s, int bar_w)
{
	if (bar_w <= 1) return 0;
	int step = (db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
	int min_db = -9 * step;
	int db = db_rel_s9;
	if (db < min_db) db = min_db;
	if (db > RIG_SMETER_MAX_DB) db = RIG_SMETER_MAX_DB;

	/* Exakta tick-kolumner för bred skala (48 kol) resp. kompakt skala (35 kol):
	 *   S0 (-9*step), S9 (0), +10 (+10), +20 (+20), +40 (+40), +60 (+60) */
	double c_s0, c_s9, c_p10, c_p20, c_p40, c_p60;
	if (bar_w >= 48) {
		c_s0  = 0.0;
		c_s9  = 27.0;
		c_p10 = 32.0;
		c_p20 = 37.0;
		c_p40 = 42.0;
		c_p60 = 47.0;
	} else {
		double scale = (double)(bar_w - 1) / 34.0;
		c_s0  = 0.0;
		c_s9  = 18.0 * scale;
		c_p10 = 22.0 * scale;
		c_p20 = 26.0 * scale;
		c_p40 = 30.0 * scale;
		c_p60 = 34.0 * scale;
	}

	double pos = 0.0;
	if (db <= 0) {
		pos = c_s0 + ((double)(db - min_db) / (double)(0 - min_db)) * (c_s9 - c_s0);
	} else if (db <= 10) {
		pos = c_s9 + ((double)db / 10.0) * (c_p10 - c_s9);
	} else if (db <= 20) {
		pos = c_p10 + ((double)(db - 10) / 10.0) * (c_p20 - c_p10);
	} else if (db <= 40) {
		pos = c_p20 + ((double)(db - 20) / 20.0) * (c_p40 - c_p20);
	} else {
		pos = c_p40 + ((double)(db - 40) / 20.0) * (c_p60 - c_p40);
	}

	int col = (int)(pos + 0.5);
	if (col < 0) col = 0;
	if (col >= bar_w) col = bar_w - 1;
	return col;
}

/**
 * @brief Styckvis linjär interpolation från dB rel. S9 (-54..+60 vid 6 dB/S) till kolumnindex [0..bar_w-1].
 */
int tui_smeter_db_to_col(int db_rel_s9, int bar_w)
{
	return tui_smeter_db_to_col_ex(db_rel_s9, RIG_SMETER_DEFAULT_DB_PER_S, bar_w);
}

/**
 * @brief Mappar TX-uteffekt (0..max_w) linjärt till kolumnindex [0..bar_w-1].
 */
int tui_tx_power_to_col(float power_w, float max_w, int bar_w)
{
	if (bar_w <= 1) return 0;
	if (!isfinite(max_w) || max_w <= 0.0f) max_w = 100.0f;
	if (!isfinite(power_w) || power_w <= 0.0f) return 0;
	float frac = power_w / max_w;
	if (frac > 1.0f) frac = 1.0f;
	int col = (int)(frac * (float)(bar_w - 1) + 0.5f);
	if (col < 0) col = 0;
	if (col >= bar_w) col = bar_w - 1;
	return col;
}

/**
 * @brief Formaterar en kort skaletikett för TX-effektmätaren (t.ex. "25", "7.5", "100W", "100%").
 */
static void format_tx_tick_label(float val, int with_unit, int is_pct, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	const char *unit = with_unit ? (is_pct ? "%" : "W") : "";
	int iv = (int)(val + 0.5f);
	if (fabsf(val - (float)iv) < 0.05f) {
		snprintf(out, out_sz, "%d%s", iv, unit);
	} else {
		format_double_c(out, out_sz, (double)val, 1);
		size_t n = strlen(out);
		if (unit[0] != '\0' && n + 1 < out_sz) {
			out[n] = unit[0];
			out[n + 1] = '\0';
		}
	}
}

/* Kolumner som reserveras till höger om mätarstapeln för numerisk avläsning
 * ("-120 dBm S9+60" = 14 tecken, "TX 100 W 50 dBm" = 15 tecken). */
#define SMETER_TXT_RESERVE 16

/**
 * @brief Formaterar en TX-avläsningsrad: "TX 100 W 50 dBm" (prefix "TX" eller "  ").
 */
static void format_tx_reading(const char *prefix, float power_w, int is_pct, int txt_avail,
			      char *out, size_t out_sz)
{
	char pw_txt[16];
	rig_cat_format_tx_power_text(power_w, is_pct, pw_txt, sizeof(pw_txt));
	int dbm_ok = 0;
	int dbm = rig_cat_watts_to_dbm(power_w, &dbm_ok);
	if (txt_avail >= 15 && !is_pct) {
		if (dbm_ok) snprintf(out, out_sz, "%s%6s%3d dBm", prefix, pw_txt, dbm);
		else        snprintf(out, out_sz, "%s%6s--- dBm", prefix, pw_txt);
	} else if (txt_avail >= 8) {
		snprintf(out, out_sz, "%s%6s", prefix, pw_txt);
	} else {
		snprintf(out, out_sz, "%*s", txt_avail, pw_txt);
	}
}

/**
 * @brief Ritar 2-raders TX-uteffektsmätare på angiven yta [region_left..region_right] (utan vänsteretikett).
 */
static void draw_tx_power_widget(int y, int region_left, int region_right, const RigSnapshot *snap)
{
	int inner_left = region_left;
	int inner_right = region_right;
	int region_w = inner_right - inner_left + 1;
	if (region_w < 36) return;

	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(y,     inner_left, ' ', region_w);
	mvhline(y + 1, inner_left, ' ', region_w);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	int bar_x = inner_left;
	int reserve_right = SMETER_TXT_RESERVE;
	int avail_bar = inner_right - bar_x - reserve_right;
	int wide = (avail_bar >= 48) ? 1 : 0;
	int bar_w = wide ? 48 : 35;
	if (bar_x + bar_w - 1 > inner_right) {
		bar_w = inner_right - bar_x + 1;
		if (bar_w < 14) return;
	}

	float max_w = (snap->tx_power_max_w > 0.0f) ? snap->tx_power_max_w : 100.0f;
	int is_pct = snap->tx_power_is_pct;
	if (is_pct) max_w = 100.0f;

	/* Rad 1: Skala 0, 25%, 50%, 75%, 100% (t.ex. 0  25  50  75  100W) */
	static const float FRACS[5] = { 0.0f, 0.25f, 0.50f, 0.75f, 1.0f };
	for (int i = 0; i < 5; ++i) {
		char lbl[16];
		format_tx_tick_label(max_w * FRACS[i], (i == 4), is_pct, lbl, sizeof(lbl));
		int llen = (int)strlen(lbl);
		int col = (int)(FRACS[i] * (float)(bar_w - 1) + 0.5f);
		if (i == 4) col = bar_w - llen;
		else if (i > 0) col -= llen / 2;
		if (col < 0) col = 0;
		if (col + llen > bar_w) col = bar_w - llen;
		if (col < 0) continue;

		int pair = (i == 4) ? CP_SW_BAD : CP_LABEL;
		int attr = (i == 4) ? A_BOLD : 0;
		attron(COLOR_PAIR(pair) | attr);
		mvprintw(y, bar_x + col, "%s", lbl);
		attroff(COLOR_PAIR(pair) | attr);
	}

	/* Rad 2: Realtidsstapel (█/░) + kvarhängande PEP peak-hold-markör (┃) */
	float cur_w = (snap->tx_power_w > 0.0f) ? snap->tx_power_w : 0.0f;
	float peak_w = (snap->tx_power_peak_w > cur_w) ? snap->tx_power_peak_w : cur_w;
	int cur_col  = tui_tx_power_to_col(cur_w, max_w, bar_w);
	int peak_col = tui_tx_power_to_col(peak_w, max_w, bar_w);
	int p50_col  = tui_tx_power_to_col(max_w * 0.50f, max_w, bar_w);
	int p85_col  = tui_tx_power_to_col(max_w * 0.85f, max_w, bar_w);

	for (int c = 0; c < bar_w; ++c) {
		int is_filled = (cur_w > 0.05f && c <= cur_col);
		int is_peak   = (peak_w > 0.05f &&
				 (peak_col > cur_col || cur_w <= 0.05f) &&
				 c == peak_col);

		if (is_peak) {
			int p_pair = (c > p85_col) ? CP_SW_BAD :
				     (c > p50_col) ? CP_SW_WARN : CP_TITLE;
			attron(COLOR_PAIR(p_pair) | A_BOLD);
			mvaddstr(y + 1, bar_x + c, "\xE2\x94\x83"); /* ┃ U+2503 */
			attroff(COLOR_PAIR(p_pair) | A_BOLD);
		} else if (is_filled) {
			int f_pair = (c > p85_col) ? CP_SW_BAD :
				     (c > p50_col) ? CP_SW_WARN : CP_SW_OK;
			int f_attr = (c > p85_col) ? A_BOLD : 0;
			attron(COLOR_PAIR(f_pair) | f_attr);
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x88"); /* █ U+2588 */
			attroff(COLOR_PAIR(f_pair) | f_attr);
		} else {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x91"); /* ░ U+2591 */
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	}

	/* Numerisk uteffekt till höger: TX + realtid på rad 1, peak på rad 2 (W/% och dBm exakt ovanför varandra) */
	int txt_x = bar_x + bar_w + (wide ? 2 : 1);
	int txt_avail = inner_right - txt_x + 1;
	if (txt_avail >= 4) {
		char tx_line[32], pk_line[32];
		format_tx_reading("TX", cur_w,  is_pct, txt_avail, tx_line, sizeof(tx_line));
		format_tx_reading("  ", peak_w, is_pct, txt_avail, pk_line, sizeof(pk_line));

		attron(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
		mvprintw(y, txt_x, "%-*.*s", txt_avail, txt_avail, tx_line);
		attroff(COLOR_PAIR(CP_SW_BAD) | A_BOLD);

		attron(COLOR_PAIR(CP_TITLE));
		mvprintw(y + 1, txt_x, "%-*.*s", txt_avail, txt_avail, pk_line);
		attroff(COLOR_PAIR(CP_TITLE));
	}
}

/**
 * @brief Ritar 2-raders S-meter (eller TX-effektmätare under PTT) på ytan [region_left..region_right] utan etikett.
 */
static void draw_smeter_widget_region(int y, int region_left, int region_right, const RigSnapshot *snap)
{
	if (!snap) return;
	if (snap->tx_active && snap->tx_power_supported && snap->tx_power_valid) {
		draw_tx_power_widget(y, region_left, region_right, snap);
		return;
	}
	if (!snap->smeter_supported || !snap->smeter_valid) return;
	int inner_left = region_left;
	int inner_right = region_right;
	int region_w = inner_right - inner_left + 1;
	if (region_w < 36) return;

	/* Rensa båda raderna med bakgrundsfärg */
	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(y,     inner_left, ' ', region_w);
	mvhline(y + 1, inner_left, ' ', region_w);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	int bar_x = inner_left;
	int reserve_right = SMETER_TXT_RESERVE;
	int avail_bar = inner_right - bar_x - reserve_right;
	int wide = (avail_bar >= 48) ? 1 : 0;
	int bar_w = wide ? 48 : 35;
	if (bar_x + bar_w - 1 > inner_right) {
		bar_w = inner_right - bar_x + 1;
		if (bar_w < 14) return;
	}

	/* Rad 1: Skala 0..9 samt röda +10, +20, +40, +60 */
	const char *scale_s0_s9 = wide ? "0  1  2  3  4  5  6  7  8  9" :
					 "0 1 2 3 4 5 6 7 8 9";
	const char *scale_over  = wide ? "  +10  +20  +40  +60" :
					 " +10 +20 +40 +60";
	int s0_s9_len = (int)strlen(scale_s0_s9);
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(y, bar_x, "%.*s", bar_w, scale_s0_s9);
	attroff(COLOR_PAIR(CP_LABEL));
	if (bar_w > s0_s9_len) {
		attron(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
		mvprintw(y, bar_x + s0_s9_len, "%.*s", bar_w - s0_s9_len, scale_over);
		attroff(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
	}

	/* Rad 2: Realtidsstapel (█/░) + kvarhängande peak-hold-markör (┃) + brusgolvsmarkör (│) */
	int db_per_s = (snap->smeter_db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
	int min_db   = -9 * db_per_s;
	int s7_db    = -2 * db_per_s;
	int cur_db   = snap->smeter_db;      /* Ofiltrerad realtid för visaren */
	int avg_db   = snap->smeter_avg_db;  /* 5-punkters medelvärde för sifferavläsningen */
	int peak_db  = snap->smeter_peak_db;
	if (peak_db < cur_db) peak_db = cur_db;

	int floor_db = snap->smeter_floor_valid ? snap->smeter_floor_db : min_db;

	int cur_col  = tui_smeter_db_to_col_ex(cur_db, db_per_s, bar_w);
	int peak_col = tui_smeter_db_to_col_ex(peak_db, db_per_s, bar_w);
	int floor_col = tui_smeter_db_to_col_ex(floor_db, db_per_s, bar_w);
	int s7_col   = tui_smeter_db_to_col_ex(s7_db, db_per_s, bar_w);
	int s9_col   = tui_smeter_db_to_col_ex(0, db_per_s, bar_w);

	for (int c = 0; c < bar_w; ++c) {
		int is_filled = (cur_db > min_db && c <= cur_col);
		int is_peak   = (peak_db > min_db &&
				 (peak_col > cur_col || cur_db <= min_db) &&
				 c == peak_col);
		int is_floor  = (!is_peak && floor_db > min_db && c == floor_col);

		if (is_floor) {
			/* Brusgolv: lägsta nivå senaste 30 s, tunn ljus markör som bryter den fyllda stapeln */
			int fl_attr = A_BOLD;
			attron(COLOR_PAIR(CP_LABEL) | fl_attr);
			mvaddstr(y + 1, bar_x + c, "\xE2\x94\x82"); /* │ U+2502 */
			attroff(COLOR_PAIR(CP_LABEL) | fl_attr);
		} else if (is_peak) {
			int p_pair = (c > s9_col) ? CP_SW_BAD :
				     (c > s7_col) ? CP_SW_WARN : CP_TITLE;
			attron(COLOR_PAIR(p_pair) | A_BOLD);
			mvaddstr(y + 1, bar_x + c, "\xE2\x94\x83"); /* ┃ U+2503 */
			attroff(COLOR_PAIR(p_pair) | A_BOLD);
		} else if (is_filled) {
			int f_pair = (c > s9_col) ? CP_SW_BAD :
				     (c > s7_col) ? CP_SW_WARN : CP_SW_OK;
			int f_attr = (c > s9_col) ? A_BOLD : 0;
			attron(COLOR_PAIR(f_pair) | f_attr);
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x88"); /* █ U+2588 */
			attroff(COLOR_PAIR(f_pair) | f_attr);
		} else {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x91"); /* ░ U+2591 */
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	}

	/* Numerisk avläsning i dBm + S-enhet till höger om mätaren (5x medel på rad 1, peak på rad 2, exakt ovanför varandra) */
	int txt_x = bar_x + bar_w + (wide ? 2 : 1);
	int txt_avail = inner_right - txt_x + 1;
	if (txt_avail >= 7) {
		int s9_ref = (snap->smeter_s9_ref_dbm >= -120 && snap->smeter_s9_ref_dbm <= -40) ?
			     snap->smeter_s9_ref_dbm : RIG_SMETER_IARU_S9_HF_DBM;
		int compact = (txt_avail < 8 || (txt_avail >= 13 && txt_avail < 14)) ? 1 : 0;
		int with_s  = (txt_avail >= 13) ? 1 : 0;
		char cur_txt[24], peak_txt[24];
		if (with_s) {
			rig_cat_format_smeter_dbm_s(avg_db,  s9_ref, db_per_s, compact, cur_txt,  sizeof(cur_txt));
			rig_cat_format_smeter_dbm_s(peak_db, s9_ref, db_per_s, compact, peak_txt, sizeof(peak_txt));
		} else {
			rig_cat_format_smeter_dbm(avg_db,  s9_ref, compact, cur_txt,  sizeof(cur_txt));
			rig_cat_format_smeter_dbm(peak_db, s9_ref, compact, peak_txt, sizeof(peak_txt));
		}

		int cur_pair = (avg_db > 0) ? CP_SW_BAD :
			       (avg_db > s7_db) ? CP_SW_WARN : CP_SW_OK;
		attron(COLOR_PAIR(cur_pair) | A_BOLD);
		mvprintw(y, txt_x, "%-*.*s", txt_avail, txt_avail, cur_txt);
		attroff(COLOR_PAIR(cur_pair) | A_BOLD);

		attron(COLOR_PAIR(CP_TITLE));
		mvprintw(y + 1, txt_x, "%-*.*s", txt_avail, txt_avail, peak_txt);
		attroff(COLOR_PAIR(CP_TITLE));
	}
}

/**
 * @brief Ritar 2-raders S-meter / TX-effektmätare vänsterställd nederst i inmatningsrutan.
 */
void draw_smeter_widget(int y, int main_x, int main_w, const RigSnapshot *snap)
{
	int inner_left = main_x + 2;
	int inner_right = main_x + main_w - 2;
	draw_smeter_widget_region(y, inner_left, inner_right, snap);
}
