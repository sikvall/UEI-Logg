/**
 * @file stats_view.c
 * @brief Implementering av utökad statistikberäkning och separat statistikskärm (Ctrl+A).
 *
 * Visar en flikbaserad helskärmsvy med års-/bandfilter och rapportexport:
 *   [1] Band & Mode     – QSO, DXCC och trafiksätt (SSB, CW, AM, FM, FT8, FT4, RTTY, Övr) per band
 *   [2] Veckodagar      – Aktivitet måndag–söndag med stapeldiagram + aktivitet per UTC-timme
 *   [3] Vecka & Månad   – Statistik per månad (YYYY-MM) och ISO-vecka (YYYY-Www)
 *   [4] År & Rekord     – Statistik per år, aktivitetsrekord/streaks, QRB-rekord & Topp-DXCC
 *   [5] Diplom & Status – DXCC, WAZ (40 CQ-zoner), WAC (6 kontinenter), SM0–SM7 & logg-/QRZ-status
 */

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#include "stats_view.h"
#include "dxcc.h"
#include "file_dialog.h"
#include "help.h"
#include "tui.h"
#include "util.h"

#include <ctype.h>
#include <curses.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* ========================================================================= */
/* Datum-, JDN- och ISO-veckohjälpare (tidszonsoberoende gregoriansk matte)  */
/* ========================================================================= */

static int is_leap_year(int y)
{
	return ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
}

static int days_in_month(int y, int m)
{
	static const int dm[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (m < 1 || m > 12) return 0;
	if (m == 2 && is_leap_year(y)) return 29;
	return dm[m - 1];
}

static int parse_ymd(const char *s, int *y_out, int *m_out, int *d_out)
{
	if (!s || strlen(s) < 10) return 0;
	int y = 0, m = 0, d = 0;
	if (sscanf(s, "%d-%d-%d", &y, &m, &d) != 3) return 0;
	if (y < 1900 || y > 2999 || m < 1 || m > 12) return 0;
	if (d < 1 || d > days_in_month(y, m)) return 0;
	*y_out = y;
	*m_out = m;
	*d_out = d;
	return 1;
}

static long ymd_to_jdn(int y, int m, int d)
{
	int a = (14 - m) / 12;
	int yy = y + 4800 - a;
	int mm = m + 12 * a - 3;
	return (long)d + (153L * mm + 2L) / 5L + 365L * yy + yy / 4L - yy / 100L + yy / 400L - 32045L;
}

static int day_of_week_sun0(int y, int m, int d)
{
	static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
	if (m < 3) y -= 1;
	return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static int iso_weeks_in_year(int y)
{
	int jan1 = day_of_week_sun0(y, 1, 1); /* 4 = torsdag, 3 = onsdag */
	if (jan1 == 4 || (jan1 == 3 && is_leap_year(y))) return 53;
	return 52;
}

int stats_date_to_weekday_mon0(const char *yyyy_mm_dd)
{
	int y, m, d;
	if (!parse_ymd(yyyy_mm_dd, &y, &m, &d)) return -1;
	int sun0 = day_of_week_sun0(y, m, d);
	return (sun0 + 6) % 7;
}

int stats_date_to_iso_week(const char *yyyy_mm_dd, int *iso_year, int *iso_week)
{
	int y, m, d;
	if (!parse_ymd(yyyy_mm_dd, &y, &m, &d)) return 0;

	int yday = d;
	for (int mi = 1; mi < m; ++mi) {
		yday += days_in_month(y, mi);
	}
	int dow_iso = ((day_of_week_sun0(y, m, d) + 6) % 7) + 1; /* 1=Mån .. 7=Sön */
	int w = (yday - dow_iso + 10) / 7;
	int iy = y;
	if (w < 1) {
		iy = y - 1;
		w = iso_weeks_in_year(iy);
	} else if (w > iso_weeks_in_year(y)) {
		iy = y + 1;
		w = 1;
	}
	if (iso_year) *iso_year = iy;
	if (iso_week) *iso_week = w;
	return 1;
}

/* ========================================================================= */
/* Trafiksätt, diplom- och sorteringshjälpare                                */
/* ========================================================================= */

static StatsModeCol classify_mode_col(const char *mode)
{
	if (!mode || mode[0] == '\0') return SMODE_OTHER;
	if (strcasecmp(mode, "SSB") == 0 || strcasecmp(mode, "USB") == 0 ||
	    strcasecmp(mode, "LSB") == 0 || strcasecmp(mode, "R-SSB") == 0 ||
	    strcasecmp(mode, "RSSB") == 0) {
		return SMODE_SSB;
	}
	if (strcasecmp(mode, "CW") == 0 || strcasecmp(mode, "CWR") == 0) {
		return SMODE_CW;
	}
	if (strcasecmp(mode, "AM") == 0 || strcasecmp(mode, "SAM") == 0) {
		return SMODE_AM;
	}
	if (strcasecmp(mode, "FM") == 0 || strcasecmp(mode, "NFM") == 0 ||
	    strcasecmp(mode, "WFM") == 0) {
		return SMODE_FM;
	}
	if (strcasecmp(mode, "FT8") == 0) return SMODE_FT8;
	if (strcasecmp(mode, "FT4") == 0) return SMODE_FT4;
	if (strcasecmp(mode, "RTTY") == 0 || strcasecmp(mode, "RTTYR") == 0) {
		return SMODE_RTTY;
	}
	return SMODE_OTHER;
}

static int cqz_to_wac_index(int cqz)
{
	if ((cqz >= 14 && cqz <= 16) || cqz == 40) return SWAC_EU;
	if (cqz >= 1 && cqz <= 8) return SWAC_NA;
	if (cqz >= 9 && cqz <= 13) return SWAC_SA;
	if (cqz >= 33 && cqz <= 39) return SWAC_AF;
	if (cqz >= 17 && cqz <= 26) return SWAC_AS;
	if (cqz >= 27 && cqz <= 32) return SWAC_OC;
	return -1;
}

static int cont_code_to_wac_index(const char *cc)
{
	if (!cc || cc[0] == '\0') return -1;
	if (strcasecmp(cc, "EU") == 0) return SWAC_EU;
	if (strcasecmp(cc, "NA") == 0) return SWAC_NA;
	if (strcasecmp(cc, "SA") == 0) return SWAC_SA;
	if (strcasecmp(cc, "AF") == 0) return SWAC_AF;
	if (strcasecmp(cc, "AS") == 0) return SWAC_AS;
	if (strcasecmp(cc, "OC") == 0) return SWAC_OC;
	return -1;
}

/**
 * @brief Returnerar svenskt distrikt (0..7) om anropssignalen tillhör SA–SM, 7S eller 8S, annars -1.
 */
static int parse_sm_district(const char *call)
{
	if (!call || call[0] == '\0') return -1;
	char up[32];
	copy_str(up, sizeof(up), call);
	trim_str(up);
	to_upper_str(up);
	if (strlen(up) < 3) return -1;

	/* Kontrollera både prefix före ev. '/' (t.ex. SM5/DL1ABC) och vanlig signal (t.ex. SA6XYZ/P) */
	if (up[0] == 'S' && up[1] >= 'A' && up[1] <= 'M' && up[2] >= '0' && up[2] <= '7') {
		return up[2] - '0';
	}
	if ((up[0] == '7' || up[0] == '8') && up[1] == 'S' && up[2] >= '0' && up[2] <= '7') {
		return up[2] - '0';
	}
	return -1;
}

static void normalize_band_for_stats(const char *band_in, char *out, size_t out_sz)
{
	if (!band_in || band_in[0] == '\0') {
		copy_str(out, out_sz, "Övrigt");
		return;
	}
	int bidx = find_band_index(band_in);
	if (bidx >= 0 && bidx < BAND_OPTION_COUNT) {
		copy_str(out, out_sz, BAND_OPTIONS[bidx]);
	} else {
		format_band_display(band_in, out, out_sz);
	}
}

static int cmp_str_ci(const void *a, const void *b)
{
	const char *sa = *(const char *const *)a;
	const char *sb = *(const char *const *)b;
	return strcasecmp(sa, sb);
}

static int count_unique_ptrs(const char **arr, size_t n)
{
	if (!arr || n == 0) return 0;
	qsort(arr, n, sizeof(const char *), cmp_str_ci);
	int uniq = 1;
	for (size_t i = 1; i < n; ++i) {
		if (strcasecmp(arr[i], arr[i - 1]) != 0) uniq++;
	}
	return uniq;
}

static int cmp_period_desc(const void *a, const void *b)
{
	const StatsPeriodRow *pa = (const StatsPeriodRow *)a;
	const StatsPeriodRow *pb = (const StatsPeriodRow *)b;
	return strcmp(pb->label, pa->label);
}

static int cmp_dxcc_top_desc(const void *a, const void *b)
{
	const StatsDxccTopRow *da = (const StatsDxccTopRow *)a;
	const StatsDxccTopRow *db = (const StatsDxccTopRow *)b;
	if (db->qsos != da->qsos) return db->qsos - da->qsos;
	return strcasecmp(da->dxcc, db->dxcc);
}

typedef struct {
	char key[16];
	int qso_idx;
} PeriodTag;

static int cmp_period_tag(const void *a, const void *b)
{
	const PeriodTag *pa = (const PeriodTag *)a;
	const PeriodTag *pb = (const PeriodTag *)b;
	int c = strcmp(pb->key, pa->key); /* Nyaste perioden först */
	if (c != 0) return c;
	return pa->qso_idx - pb->qso_idx;
}

typedef struct {
	char date[16];
	long jdn;
} DayTag;

static int cmp_day_tag_asc(const void *a, const void *b)
{
	const DayTag *da = (const DayTag *)a;
	const DayTag *db = (const DayTag *)b;
	if (da->jdn < db->jdn) return -1;
	if (da->jdn > db->jdn) return 1;
	return 0;
}

static void aggregate_periods(const QSOList *list, PeriodTag *tags, size_t tag_cnt,
			      StatsPeriodRow **rows_out, int *count_out)
{
	*rows_out = NULL;
	*count_out = 0;
	if (!list || !tags || tag_cnt == 0) return;

	qsort(tags, tag_cnt, sizeof(PeriodTag), cmp_period_tag);

	int periods = 1;
	for (size_t i = 1; i < tag_cnt; ++i) {
		if (strcmp(tags[i].key, tags[i - 1].key) != 0) periods++;
	}

	StatsPeriodRow *rows = calloc((size_t)periods, sizeof(StatsPeriodRow));
	const char **call_tmp = malloc(tag_cnt * sizeof(const char *));
	const char **dxcc_tmp = malloc(tag_cnt * sizeof(const char *));
	if (!rows || !call_tmp || !dxcc_tmp) {
		free(rows);
		free(call_tmp);
		free(dxcc_tmp);
		return;
	}

	int p_idx = 0;
	size_t start = 0;
	while (start < tag_cnt) {
		size_t end = start + 1;
		while (end < tag_cnt && strcmp(tags[end].key, tags[start].key) == 0) {
			end++;
		}
		StatsPeriodRow *r = &rows[p_idx++];
		copy_str(r->label, sizeof(r->label), tags[start].key);
		r->qsos = (int)(end - start);

		size_t c_cnt = 0, d_cnt = 0;
		for (size_t j = start; j < end; ++j) {
			const QSO *q = &list->items[tags[j].qso_idx];
			if (q->call[0] != '\0') call_tmp[c_cnt++] = q->call;
			if (q->dxcc[0] != '\0') dxcc_tmp[d_cnt++] = q->dxcc;
		}
		r->unique_calls = count_unique_ptrs(call_tmp, c_cnt);
		r->dxcc = count_unique_ptrs(dxcc_tmp, d_cnt);
		start = end;
	}

	qsort(rows, (size_t)p_idx, sizeof(StatsPeriodRow), cmp_period_desc);
	free(call_tmp);
	free(dxcc_tmp);
	*rows_out = rows;
	*count_out = p_idx;
}

static void compute_streaks_and_best_day(DayTag *days, size_t day_cnt, ExtendedLogStats *out)
{
	if (!days || day_cnt == 0 || !out) return;
	qsort(days, day_cnt, sizeof(DayTag), cmp_day_tag_asc);

	int unique_days = 0;
	int best_cnt = 0;
	char best_date[16] = "";

	int cur_run = 0;
	int best_run = 0;
	char cur_start[16] = "";
	char best_start[16] = "";
	char best_end[16] = "";
	long prev_jdn = LONG_MIN;

	/* Dagens UTC-JDN för pågående svit */
	time_t now = time(NULL);
	struct tm tm_now;
	gmtime_r(&now, &tm_now);
	long today_jdn = ymd_to_jdn(tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday);

	size_t i = 0;
	while (i < day_cnt) {
		size_t j = i + 1;
		while (j < day_cnt && days[j].jdn == days[i].jdn) j++;
		int cnt_this_day = (int)(j - i);
		unique_days++;

		if (cnt_this_day > best_cnt) {
			best_cnt = cnt_this_day;
			copy_str(best_date, sizeof(best_date), days[i].date);
		}

		if (prev_jdn != LONG_MIN && days[i].jdn == prev_jdn + 1) {
			cur_run++;
		} else {
			cur_run = 1;
			copy_str(cur_start, sizeof(cur_start), days[i].date);
		}
		if (cur_run > best_run) {
			best_run = cur_run;
			copy_str(best_start, sizeof(best_start), cur_start);
			copy_str(best_end, sizeof(best_end), days[i].date);
		}
		prev_jdn = days[i].jdn;
		i = j;
	}

	out->active_days = unique_days;
	if (unique_days > 0) {
		out->avg_qsos_per_active_day = (double)out->total_qsos / (double)unique_days;
	}
	out->best_day_qsos = best_cnt;
	copy_str(out->best_day_date, sizeof(out->best_day_date), best_date);
	out->longest_streak_days = best_run;
	copy_str(out->longest_streak_start, sizeof(out->longest_streak_start), best_start);
	copy_str(out->longest_streak_end, sizeof(out->longest_streak_end), best_end);

	/* Pågående svit gäller om senaste aktiva dagen är idag eller igår (UTC) */
	if (prev_jdn == today_jdn || prev_jdn == today_jdn - 1) {
		out->current_streak_days = cur_run;
	} else {
		out->current_streak_days = 0;
	}
}

/* ========================================================================= */
/* Huvudberäkning av utökad loggstatistik (med valfritt års-/bandfilter)     */
/* ========================================================================= */

void compute_extended_stats(const QSOList *list, ExtendedLogStats *out)
{
	compute_extended_stats_filtered_ex(list, NULL, NULL, NULL, out);
}

void compute_extended_stats_filtered(const QSOList *list,
				     const char *year_filter,
				     const char *band_filter,
				     ExtendedLogStats *out)
{
	compute_extended_stats_filtered_ex(list, year_filter, band_filter, NULL, out);
}

void compute_extended_stats_filtered_ex(const QSOList *list,
					const char *year_filter,
					const char *band_filter,
					const char *default_op,
					ExtendedLogStats *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	out->best_weekday = -1;
	if (!list || list->count == 0) return;

	int use_yr = (year_filter != NULL && year_filter[0] != '\0');
	int use_bd = (band_filter != NULL && band_filter[0] != '\0');
	char norm_bf[16] = "";
	if (use_bd) {
		normalize_band_for_stats(band_filter, norm_bf, sizeof(norm_bf));
	}

	size_t n = list->count;
	const char **calls = malloc(n * sizeof(const char *));
	const char **dxccs = malloc(n * sizeof(const char *));
	char (*grids)[8] = malloc(n * sizeof(*grids));
	const char **grid_ptrs = malloc(n * sizeof(const char *));
	char (*band_dxccs)[80] = malloc(n * sizeof(*band_dxccs));
	const char **band_dxcc_ptrs = malloc(n * sizeof(const char *));
	PeriodTag *week_tags = malloc(n * sizeof(PeriodTag));
	PeriodTag *month_tags = malloc(n * sizeof(PeriodTag));
	PeriodTag *year_tags = malloc(n * sizeof(PeriodTag));
	DayTag *day_tags = malloc(n * sizeof(DayTag));
	int *matched_indices = malloc(n * sizeof(int));

	if (!calls || !dxccs || !grids || !grid_ptrs || !band_dxccs ||
	    !band_dxcc_ptrs || !week_tags || !month_tags || !year_tags ||
	    !day_tags || !matched_indices) {
		free(calls);
		free(dxccs);
		free(grids);
		free(grid_ptrs);
		free(band_dxccs);
		free(band_dxcc_ptrs);
		free(week_tags);
		free(month_tags);
		free(year_tags);
		free(day_tags);
		free(matched_indices);
		return;
	}

	size_t c_cnt = 0, d_cnt = 0, g_cnt = 0, bd_cnt = 0;
	size_t wk_cnt = 0, mo_cnt = 0, yr_cnt = 0, day_cnt = 0;
	size_t match_cnt = 0;
	long long qrb_sum = 0;
	int qrb_cnt = 0;

	for (size_t i = 0; i < n; ++i) {
		const QSO *q = &list->items[i];

		char b_disp[16];
		normalize_band_for_stats(q->band, b_disp, sizeof(b_disp));

		if (use_yr && strncmp(q->date, year_filter, 4) != 0) continue;
		if (use_bd && strcasecmp(b_disp, norm_bf) != 0) continue;

		matched_indices[match_cnt++] = (int)i;
		out->total_qsos++;

		if (q->call[0] != '\0') calls[c_cnt++] = q->call;
		if (q->dxcc[0] != '\0') {
			dxccs[d_cnt++] = q->dxcc;
		} else {
			out->missing_dxcc_qsos++;
		}
		if (strlen(q->gridsquare) >= 4) {
			for (int k = 0; k < 4; ++k) {
				grids[g_cnt][k] = (char)toupper((unsigned char)q->gridsquare[k]);
			}
			grids[g_cnt][4] = '\0';
			grid_ptrs[g_cnt] = grids[g_cnt];
			g_cnt++;
		} else {
			out->missing_grid_qsos++;
		}

		/* Logg- & synkstatus */
		if (q->qrz_logid[0] != '\0') out->qrz_synced_qsos++;
		if (q->handled) out->handled_qsos++;

		/* Operatörsfördelning (OP): tom operator_call faller tillbaka på default_op (stationens call) */
		const char *op_raw = (q->operator_call[0] != '\0') ? q->operator_call : default_op;
		if (op_raw != NULL && op_raw[0] != '\0') {
			char op_up[32];
			copy_upper_str(op_up, sizeof(op_up), op_raw);
			trim_str(op_up);
			if (op_up[0] != '\0') {
				int oi = -1;
				for (int k = 0; k < out->operator_count; ++k) {
					if (strcmp(out->operators[k].op, op_up) == 0) {
						oi = k;
						break;
					}
				}
				if (oi >= 0) {
					out->operators[oi].qsos++;
				} else if (out->operator_count < STATS_MAX_OPERATORS) {
					copy_str(out->operators[out->operator_count].op,
						 sizeof(out->operators[0].op), op_up);
					out->operators[out->operator_count].qsos = 1;
					out->operator_count++;
				}
			}
		}

		if (q->dxcc[0] != '\0') {
			snprintf(band_dxccs[bd_cnt], sizeof(band_dxccs[bd_cnt]), "%s|%s", b_disp, q->dxcc);
			band_dxcc_ptrs[bd_cnt] = band_dxccs[bd_cnt];
			bd_cnt++;
		}

		/* Hitta eller skapa bandrad */
		int row_i = -1;
		for (int b = 0; b < out->band_count; ++b) {
			if (strcasecmp(out->bands[b].band, b_disp) == 0) {
				row_i = b;
				break;
			}
		}
		if (row_i < 0 && out->band_count < STATS_MAX_BANDS) {
			row_i = out->band_count++;
			copy_str(out->bands[row_i].band, sizeof(out->bands[row_i].band), b_disp);
		}
		StatsModeCol mc = classify_mode_col(q->mode);
		out->mode_totals[mc]++;
		if (row_i >= 0) {
			out->bands[row_i].qsos++;
			out->bands[row_i].modes[mc]++;
		}

		/* QRB-statistik */
		int km = (q->distance[0] != '\0' && isdigit((unsigned char)q->distance[0])) ? atoi(q->distance) : 0;
		if (km > 0) {
			qrb_sum += km;
			qrb_cnt++;
			if (km > out->max_qrb_km) {
				out->max_qrb_km = km;
				copy_str(out->max_qrb_call, sizeof(out->max_qrb_call), q->call);
				copy_str(out->max_qrb_band, sizeof(out->max_qrb_band), b_disp);
				copy_str(out->max_qrb_mode, sizeof(out->max_qrb_mode), q->mode);
				copy_str(out->max_qrb_grid, sizeof(out->max_qrb_grid), q->gridsquare);
			}
		} else {
			out->missing_qrb_qsos++;
		}

		/* Diplom: WAZ (CQ-zoner) & WAC (kontinenter) */
		int cqz = 0;
		if (q->cqz[0] != '\0') {
			cqz = atoi(q->cqz);
		}
		if (cqz < 1 || cqz > 40) {
			ZoneGuessResult zr;
			if (guess_cq_itu_zones(q->call, q->gridsquare, &zr) &&
			    zr.cq_zone >= 1 && zr.cq_zone <= 40) {
				cqz = zr.cq_zone;
			}
		}
		if (cqz >= 1 && cqz <= 40) {
			if (!out->cqz_worked[cqz]) {
				out->cqz_worked[cqz] = 1;
				out->waz_count++;
			}
		}
		int wac_i = -1;
		char wac_cc[8] = "";
		if (q->call[0] != '\0' && lookup_dxcc_continent(q->call, wac_cc, sizeof(wac_cc))) {
			wac_i = cont_code_to_wac_index(wac_cc);
		}
		if (wac_i < 0 && cqz >= 1 && cqz <= 40) {
			wac_i = cqz_to_wac_index(cqz);
		}
		if (wac_i >= 0 && wac_i < SWAC_COUNT) {
			if (out->wac_qsos[wac_i] == 0) out->wac_count++;
			out->wac_qsos[wac_i]++;
		}

		/* Diplom: Svenska SM-distrikt (SM0–SM7) */
		int sm_d = parse_sm_district(q->call);
		if (sm_d >= 0 && sm_d < 8) {
			if (out->sm_district_qsos[sm_d] == 0) out->sm_district_count++;
			out->sm_district_qsos[sm_d]++;
		}

		/* Veckodag, vecka, månad, år och kalenderdag för streaks */
		int wd = stats_date_to_weekday_mon0(q->date);
		if (wd >= 0 && wd < 7) {
			out->weekday_qsos[wd]++;
		}
		int iy = 0, iw = 0;
		if (stats_date_to_iso_week(q->date, &iy, &iw)) {
			snprintf(week_tags[wk_cnt].key, sizeof(week_tags[wk_cnt].key), "%04d-W%02d", iy, iw);
			week_tags[wk_cnt].qso_idx = (int)i;
			wk_cnt++;
		}
		int py = 0, pm = 0, pd = 0;
		if (parse_ymd(q->date, &py, &pm, &pd)) {
			snprintf(month_tags[mo_cnt].key, sizeof(month_tags[mo_cnt].key), "%04d-%02d", py, pm);
			month_tags[mo_cnt].qso_idx = (int)i;
			mo_cnt++;

			snprintf(year_tags[yr_cnt].key, sizeof(year_tags[yr_cnt].key), "%04d", py);
			year_tags[yr_cnt].qso_idx = (int)i;
			yr_cnt++;

			snprintf(day_tags[day_cnt].date, sizeof(day_tags[day_cnt].date), "%04d-%02d-%02d", py, pm, pd);
			day_tags[day_cnt].jdn = ymd_to_jdn(py, pm, pd);
			day_cnt++;
		}

		/* UTC-timme */
		if (strlen(q->time_utc) >= 2 && isdigit((unsigned char)q->time_utc[0]) &&
		    isdigit((unsigned char)q->time_utc[1])) {
			int hh = (q->time_utc[0] - '0') * 10 + (q->time_utc[1] - '0');
			if (hh >= 0 && hh < 24) {
				out->hour_qsos[hh]++;
			}
		}
	}

	/* Sortera bandrader enligt BAND_OPTIONS-ordningen (160 m -> 23 cm -> övriga) */
	for (int i = 0; i < out->band_count; ++i) {
		for (int j = i + 1; j < out->band_count; ++j) {
			int bi = find_band_index(out->bands[i].band);
			int bj = find_band_index(out->bands[j].band);
			if (bi < 0) bi = 1000;
			if (bj < 0) bj = 1000;
			if (bj < bi || (bi == bj && strcasecmp(out->bands[j].band, out->bands[i].band) < 0)) {
				StatsBandRow tmp = out->bands[i];
				out->bands[i] = out->bands[j];
				out->bands[j] = tmp;
			}
		}
	}

	/* Beräkna unika DXCC per band (enbart på filtrerade QSO:n) */
	const char **per_band_dxcc = malloc((match_cnt > 0 ? match_cnt : 1) * sizeof(const char *));
	if (per_band_dxcc) {
		for (int b = 0; b < out->band_count; ++b) {
			size_t cnt = 0;
			for (size_t k = 0; k < match_cnt; ++k) {
				const QSO *q = &list->items[matched_indices[k]];
				if (q->dxcc[0] == '\0') continue;
				char b_disp[16];
				normalize_band_for_stats(q->band, b_disp, sizeof(b_disp));
				if (strcasecmp(b_disp, out->bands[b].band) == 0) {
					per_band_dxcc[cnt++] = q->dxcc;
				}
			}
			out->bands[b].dxcc = count_unique_ptrs(per_band_dxcc, cnt);
			if (out->bands[b].dxcc >= 100) {
				out->dxcc_100_bands++;
			}
		}
		free(per_band_dxcc);
	}

	out->unique_calls = count_unique_ptrs(calls, c_cnt);
	out->unique_grids = count_unique_ptrs(grid_ptrs, g_cnt);
	out->unique_band_dxcc = count_unique_ptrs(band_dxcc_ptrs, bd_cnt);

	/* Unika DXCC + Topp-DXCC */
	if (d_cnt > 0) {
		qsort(dxccs, d_cnt, sizeof(const char *), cmp_str_ci);
		StatsDxccTopRow *all_dx = calloc(d_cnt, sizeof(StatsDxccTopRow));
		int u_dx = 0;
		size_t s = 0;
		while (s < d_cnt) {
			size_t e = s + 1;
			while (e < d_cnt && strcasecmp(dxccs[e], dxccs[s]) == 0) e++;
			if (all_dx) {
				copy_str(all_dx[u_dx].dxcc, sizeof(all_dx[u_dx].dxcc), dxccs[s]);
				all_dx[u_dx].qsos = (int)(e - s);
			}
			u_dx++;
			s = e;
		}
		out->unique_dxcc = u_dx;
		if (all_dx && u_dx > 0) {
			qsort(all_dx, (size_t)u_dx, sizeof(StatsDxccTopRow), cmp_dxcc_top_desc);
			int take = (u_dx < STATS_MAX_TOP_DXCC) ? u_dx : STATS_MAX_TOP_DXCC;
			for (int i = 0; i < take; ++i) {
				out->top_dxcc[i] = all_dx[i];
			}
			out->top_dxcc_count = take;
		}
		free(all_dx);
	}

	if (qrb_cnt > 0) {
		out->avg_qrb_km = (int)((qrb_sum + qrb_cnt / 2) / qrb_cnt);
	}

	int best_wd_cnt = 0;
	for (int d = 0; d < 7; ++d) {
		if (out->weekday_qsos[d] > best_wd_cnt) {
			best_wd_cnt = out->weekday_qsos[d];
			out->best_weekday = d;
		}
	}

	compute_streaks_and_best_day(day_tags, day_cnt, out);
	aggregate_periods(list, week_tags, wk_cnt, &out->weeks, &out->week_count);
	aggregate_periods(list, month_tags, mo_cnt, &out->months, &out->month_count);
	aggregate_periods(list, year_tags, yr_cnt, &out->years, &out->year_count);

	free(calls);
	free(dxccs);
	free(grids);
	free(grid_ptrs);
	free(band_dxccs);
	free(band_dxcc_ptrs);
	free(week_tags);
	free(month_tags);
	free(year_tags);
	free(day_tags);
	free(matched_indices);
}

void free_extended_stats(ExtendedLogStats *stats)
{
	if (!stats) return;
	free(stats->weeks);
	free(stats->months);
	free(stats->years);
	stats->weeks = NULL;
	stats->months = NULL;
	stats->years = NULL;
	stats->week_count = 0;
	stats->month_count = 0;
	stats->year_count = 0;
}

/* ========================================================================= */
/* Export av statistikrapport i Markdown-/textformat                         */
/* ========================================================================= */

int export_statistics_report(const char *filename,
			     const ExtendedLogStats *st,
			     const StationSettings *station,
			     const char *year_filter,
			     const char *band_filter)
{
	if (!filename || filename[0] == '\0' || !st) return -1;
	FILE *fp = fopen(filename, "w");
	if (!fp) return -1;

	static const char *DAY_NAMES[7] = {
		"Måndag", "Tisdag", "Onsdag", "Torsdag",
		"Fredag", "Lördag", "Söndag"
	};
	static const char *WAC_NAMES[SWAC_COUNT] = {
		"EU (Europa)", "NA (Nordamerika)", "SA (Sydamerika)",
		"AF (Afrika)", "AS (Asien)", "OC (Oceanien)"
	};

	time_t now = time(NULL);
	struct tm tm_u;
	gmtime_r(&now, &tm_u);

	fprintf(fp, "# %s – Statistikrapport\n\n", APP_TITLE_STRING);
	fprintf(fp, "- **Genererad**: %04d-%02d-%02d %02d:%02d UTC\n",
		tm_u.tm_year + 1900, tm_u.tm_mon + 1, tm_u.tm_mday,
		tm_u.tm_hour, tm_u.tm_min);
	if (station && station->call[0] != '\0') {
		fprintf(fp, "- **Station**: %s%s%s\n",
			station->call,
			station->gridsquare[0] ? " (" : "",
			station->gridsquare[0] ? station->gridsquare : "");
		if (station->gridsquare[0]) {
			/* avsluta parentes */
			fseek(fp, -1, SEEK_CUR);
			fprintf(fp, ")\n");
		}
	}
	if (station && station->db_name[0] != '\0') {
		fprintf(fp, "- **Databas**: `%s`\n", station->db_name);
	}
	fprintf(fp, "- **Filter**: År = %s, Band = %s\n\n",
		(year_filter && year_filter[0]) ? year_filter : "Alla",
		(band_filter && band_filter[0]) ? band_filter : "Alla");

	fprintf(fp, "## 1. Översikt & Band/Mode\n\n");
	fprintf(fp, "- **Totalt QSO**: %d | **Stationer**: %d | **DXCC**: %d | **Lokatorer**: %d | **Bandland**: %d\n",
		st->total_qsos, st->unique_calls, st->unique_dxcc, st->unique_grids, st->unique_band_dxcc);
	if (st->avg_qrb_km > 0) {
		fprintf(fp, "- **Medel-QRB**: %d km | **Längsta QRB**: %d km (%s, %s %s)\n",
			st->avg_qrb_km, st->max_qrb_km, st->max_qrb_call, st->max_qrb_band, st->max_qrb_mode);
	}
	fprintf(fp, "\n| Band | QSO | DXCC | SSB | CW | AM | FM | FT8 | FT4 | RTTY | Övr |\n");
	fprintf(fp, "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n");
	for (int b = 0; b < st->band_count; ++b) {
		const StatsBandRow *r = &st->bands[b];
		fprintf(fp, "| %s | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d |\n",
			r->band, r->qsos, r->dxcc,
			r->modes[SMODE_SSB], r->modes[SMODE_CW], r->modes[SMODE_AM],
			r->modes[SMODE_FM], r->modes[SMODE_FT8], r->modes[SMODE_FT4],
			r->modes[SMODE_RTTY], r->modes[SMODE_OTHER]);
	}
	fprintf(fp, "| **Totalt** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** |\n\n",
		st->total_qsos, st->unique_dxcc,
		st->mode_totals[SMODE_SSB], st->mode_totals[SMODE_CW], st->mode_totals[SMODE_AM],
		st->mode_totals[SMODE_FM], st->mode_totals[SMODE_FT8], st->mode_totals[SMODE_FT4],
		st->mode_totals[SMODE_RTTY], st->mode_totals[SMODE_OTHER]);

	fprintf(fp, "## 2. Veckodagar\n\n");
	int wd_sum = 0;
	for (int d = 0; d < 7; ++d) wd_sum += st->weekday_qsos[d];
	fprintf(fp, "| Veckodag | QSO | Andel |\n|---|---:|---:|\n");
	for (int d = 0; d < 7; ++d) {
		double pct = wd_sum > 0 ? (100.0 * st->weekday_qsos[d] / wd_sum) : 0.0;
		fprintf(fp, "| %s | %d | %.1f%% |\n", DAY_NAMES[d], st->weekday_qsos[d], pct);
	}
	fprintf(fp, "\n");

	fprintf(fp, "## 3. Per år, månad & ISO-vecka\n\n");
	if (st->year_count > 0) {
		fprintf(fp, "### Per år\n\n| År | QSO | Stationer | DXCC |\n|---|---:|---:|---:|\n");
		for (int i = 0; i < st->year_count; ++i) {
			fprintf(fp, "| %s | %d | %d | %d |\n",
				st->years[i].label, st->years[i].qsos,
				st->years[i].unique_calls, st->years[i].dxcc);
		}
		fprintf(fp, "\n");
	}
	if (st->month_count > 0) {
		fprintf(fp, "### Per månad\n\n| Månad | QSO | Stationer | DXCC |\n|---|---:|---:|---:|\n");
		for (int i = 0; i < st->month_count; ++i) {
			fprintf(fp, "| %s | %d | %d | %d |\n",
				st->months[i].label, st->months[i].qsos,
				st->months[i].unique_calls, st->months[i].dxcc);
		}
		fprintf(fp, "\n");
	}
	if (st->week_count > 0) {
		fprintf(fp, "### Per ISO-vecka\n\n| Vecka | QSO | Stationer | DXCC |\n|---|---:|---:|---:|\n");
		for (int i = 0; i < st->week_count; ++i) {
			fprintf(fp, "| %s | %d | %d | %d |\n",
				st->weeks[i].label, st->weeks[i].qsos,
				st->weeks[i].unique_calls, st->weeks[i].dxcc);
		}
		fprintf(fp, "\n");
	}

	fprintf(fp, "## 4. Aktivitetsrekord & Streaks\n\n");
	fprintf(fp, "- **Aktiva dagar**: %d (snitt %.1f QSO/aktiv dag)\n",
		st->active_days, st->avg_qsos_per_active_day);
	if (st->best_day_qsos > 0) {
		fprintf(fp, "- **Bästa dagen**: %d QSO (%s)\n", st->best_day_qsos, st->best_day_date);
	}
	if (st->longest_streak_days > 0) {
		fprintf(fp, "- **Längsta svit (streak)**: %d dagar i rad (%s – %s)\n",
			st->longest_streak_days, st->longest_streak_start, st->longest_streak_end);
	}
	fprintf(fp, "- **Pågående svit**: %d dagar\n\n", st->current_streak_days);

	fprintf(fp, "## 5. Diplom & Loggstatus\n\n");
	fprintf(fp, "- **DXCC**: %d / 100 (band med >= 100 DXCC: %d)\n", st->unique_dxcc, st->dxcc_100_bands);
	fprintf(fp, "- **WAZ (CQ-zoner)**: %d / 40\n", st->waz_count);
	fprintf(fp, "- **WAC (Kontinenter)**: %d / 6\n", st->wac_count);
	for (int c = 0; c < SWAC_COUNT; ++c) {
		fprintf(fp, "  - %s: %d QSO\n", WAC_NAMES[c], st->wac_qsos[c]);
	}
	fprintf(fp, "- **Svenska SM-distrikt (SM0–SM7)**: %d / 8\n", st->sm_district_count);
	fprintf(fp, "- **QRZ-synkade**: %d / %d (%.1f%%)\n",
		st->qrz_synced_qsos, st->total_qsos,
		st->total_qsos > 0 ? (100.0 * st->qrz_synced_qsos / st->total_qsos) : 0.0);
	fprintf(fp, "- **Hanterade**: %d / %d (ohanterade: %d)\n",
		st->handled_qsos, st->total_qsos, st->total_qsos - st->handled_qsos);
	fprintf(fp, "- **Saknar lokator**: %d | **Saknar QRB**: %d | **Saknar DXCC**: %d\n",
		st->missing_grid_qsos, st->missing_qrb_qsos, st->missing_dxcc_qsos);

	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) return -1;
	return 0;
}

/* ========================================================================= */
/* TUI-rendering av den separata statistikskärmen                            */
/* ========================================================================= */

typedef enum {
	SLINE_NORMAL = 0,
	SLINE_SECTION,
	SLINE_HEADER,
	SLINE_ACCENT,
	SLINE_TOTAL,
	SLINE_WARN
} StatsLineStyle;

typedef struct {
	char text[256];
	StatsLineStyle style;
} StatsDisplayLine;

typedef struct {
	StatsDisplayLine *items;
	int count;
	int cap;
} StatsLineBuf;

static void linebuf_push(StatsLineBuf *lb, StatsLineStyle style, const char *text)
{
	if (!lb || !text) return;
	if (lb->count >= lb->cap) {
		int new_cap = (lb->cap == 0) ? 64 : lb->cap * 2;
		StatsDisplayLine *ni = realloc(lb->items, (size_t)new_cap * sizeof(StatsDisplayLine));
		if (!ni) return;
		lb->items = ni;
		lb->cap = new_cap;
	}
	copy_str(lb->items[lb->count].text, sizeof(lb->items[lb->count].text), text);
	lb->items[lb->count].style = style;
	lb->count++;
}

static void make_bar(int val, int max_val, int max_w, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (max_val <= 0 || val <= 0 || max_w <= 0) return;
	int len = (int)((double)val / (double)max_val * (double)max_w + 0.5);
	if (len < 1 && val > 0) len = 1;
	if (len > max_w) len = max_w;
	size_t pos = 0;
	for (int i = 0; i < len && pos + 4 < out_sz; ++i) {
		/* UTF-8 full block U+2588 (█) */
		out[pos++] = (char)0xE2;
		out[pos++] = (char)0x96;
		out[pos++] = (char)0x88;
	}
	out[pos] = '\0';
}

static void build_tab_lines(int tab, const ExtendedLogStats *st, int inner_w, StatsLineBuf *lb)
{
	char buf[256];
	int bar_w = inner_w - 44;
	if (bar_w < 8) bar_w = 8;
	if (bar_w > 34) bar_w = 34;

	if (st->total_qsos == 0) {
		linebuf_push(lb, SLINE_NORMAL, "Inga QSO matchar nuvarande filter (tryck 'r' för att återställa filter).");
		return;
	}

	if (tab == 0) {
		/* Flik 1: Band & Mode */
		snprintf(buf, sizeof(buf),
			 "Totalt: %d QSO   Stationer: %d   DXCC: %d   Lokatorer: %d   Bandland: %d",
			 st->total_qsos, st->unique_calls, st->unique_dxcc,
			 st->unique_grids, st->unique_band_dxcc);
		linebuf_push(lb, SLINE_ACCENT, buf);
		if (st->avg_qrb_km > 0) {
			snprintf(buf, sizeof(buf),
				 "Medel-QRB: %d km   Längsta QRB: %d km (%s, %s %s)",
				 st->avg_qrb_km, st->max_qrb_km,
				 st->max_qrb_call, st->max_qrb_band, st->max_qrb_mode);
			linebuf_push(lb, SLINE_NORMAL, buf);
		}
		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_HEADER,
			     "Band     QSO  DXCC   SSB    CW    AM    FM   FT8   FT4  RTTY   Övr");
		linebuf_push(lb, SLINE_NORMAL,
			     "------ ----- ----- ----- ----- ----- ----- ----- ----- ----- -----");
		for (int b = 0; b < st->band_count; ++b) {
			const StatsBandRow *r = &st->bands[b];
			snprintf(buf, sizeof(buf),
				 "%-6s %5d %5d %5d %5d %5d %5d %5d %5d %5d %5d",
				 r->band, r->qsos, r->dxcc,
				 r->modes[SMODE_SSB], r->modes[SMODE_CW],
				 r->modes[SMODE_AM], r->modes[SMODE_FM],
				 r->modes[SMODE_FT8], r->modes[SMODE_FT4],
				 r->modes[SMODE_RTTY], r->modes[SMODE_OTHER]);
			linebuf_push(lb, SLINE_NORMAL, buf);
		}
		linebuf_push(lb, SLINE_NORMAL,
			     "------ ----- ----- ----- ----- ----- ----- ----- ----- ----- -----");
		snprintf(buf, sizeof(buf),
			 "%-6s %5d %5d %5d %5d %5d %5d %5d %5d %5d %5d",
			 "Totalt", st->total_qsos, st->unique_dxcc,
			 st->mode_totals[SMODE_SSB], st->mode_totals[SMODE_CW],
			 st->mode_totals[SMODE_AM], st->mode_totals[SMODE_FM],
			 st->mode_totals[SMODE_FT8], st->mode_totals[SMODE_FT4],
			 st->mode_totals[SMODE_RTTY], st->mode_totals[SMODE_OTHER]);
		linebuf_push(lb, SLINE_TOTAL, buf);
	} else if (tab == 1) {
		/* Flik 2: Veckodagar & UTC-timmar */
		static const char *DAY_NAMES[7] = {
			"Måndag", "Tisdag", "Onsdag", "Torsdag",
			"Fredag", "Lördag", "Söndag"
		};
		int max_wd = 0;
		int wd_sum = 0;
		for (int d = 0; d < 7; ++d) {
			if (st->weekday_qsos[d] > max_wd) max_wd = st->weekday_qsos[d];
			wd_sum += st->weekday_qsos[d];
		}

		if (st->best_weekday >= 0) {
			snprintf(buf, sizeof(buf),
				 "Mest aktiv veckodag: %s (%d QSO, %.1f%%)",
				 DAY_NAMES[st->best_weekday],
				 st->weekday_qsos[st->best_weekday],
				 wd_sum > 0 ? (100.0 * st->weekday_qsos[st->best_weekday] / wd_sum) : 0.0);
			linebuf_push(lb, SLINE_ACCENT, buf);
		}
		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_HEADER, "Veckodag     QSO   Andel  Fördelning");
		linebuf_push(lb, SLINE_NORMAL, "---------  -----  ------  ------------------------------------");
		for (int d = 0; d < 7; ++d) {
			char bar[160];
			make_bar(st->weekday_qsos[d], max_wd, bar_w, bar, sizeof(bar));
			double pct = wd_sum > 0 ? (100.0 * st->weekday_qsos[d] / wd_sum) : 0.0;
			char day_pad[24];
			utf8_pad_or_clip(day_pad, sizeof(day_pad), DAY_NAMES[d], 9, 1);
			snprintf(buf, sizeof(buf), "%s  %5d  %5.1f%%  %s%s",
				 day_pad, st->weekday_qsos[d], pct, bar,
				 (d == st->best_weekday && st->weekday_qsos[d] > 0) ? " *" : "");
			linebuf_push(lb, (d == st->best_weekday && st->weekday_qsos[d] > 0) ? SLINE_ACCENT : SLINE_NORMAL, buf);
		}

		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_SECTION, "Aktivitet per UTC-timme (00–23 UTC):");
		int max_h = 0;
		for (int h = 0; h < 24; ++h) {
			if (st->hour_qsos[h] > max_h) max_h = st->hour_qsos[h];
		}
		int hbar_w = (inner_w >= 72) ? 14 : 8;
		for (int h = 0; h < 12; ++h) {
			char b1[64], b2[64];
			make_bar(st->hour_qsos[h], max_h, hbar_w, b1, sizeof(b1));
			make_bar(st->hour_qsos[h + 12], max_h, hbar_w, b2, sizeof(b2));
			char b1_pad[64];
			utf8_pad_or_clip(b1_pad, sizeof(b1_pad), b1, hbar_w, 1);
			snprintf(buf, sizeof(buf), "  %02d UTC %4d  %s   |   %02d UTC %4d  %s",
				 h, st->hour_qsos[h], b1_pad,
				 h + 12, st->hour_qsos[h + 12], b2);
			linebuf_push(lb, SLINE_NORMAL, buf);
		}
	} else if (tab == 2) {
		/* Flik 3: Vecka & Månad */
		linebuf_push(lb, SLINE_SECTION, "Per månad (YYYY-MM, nyaste överst):");
		linebuf_push(lb, SLINE_HEADER, "Månad       QSO  Sign.  DXCC  Fördelning");
		linebuf_push(lb, SLINE_NORMAL, "--------  -----  -----  ----  ----------------------------------");
		int max_mo = 0;
		for (int i = 0; i < st->month_count; ++i) {
			if (st->months[i].qsos > max_mo) max_mo = st->months[i].qsos;
		}
		for (int i = 0; i < st->month_count; ++i) {
			const StatsPeriodRow *r = &st->months[i];
			char bar[160];
			make_bar(r->qsos, max_mo, bar_w, bar, sizeof(bar));
			snprintf(buf, sizeof(buf), "%-8s  %5d  %5d  %4d  %s",
				 r->label, r->qsos, r->unique_calls, r->dxcc, bar);
			linebuf_push(lb, SLINE_NORMAL, buf);
		}

		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_SECTION, "Per ISO-vecka (YYYY-Www, nyaste överst):");
		linebuf_push(lb, SLINE_HEADER, "Vecka       QSO  Sign.  DXCC  Fördelning");
		linebuf_push(lb, SLINE_NORMAL, "--------  -----  -----  ----  ----------------------------------");
		int max_wk = 0;
		for (int i = 0; i < st->week_count; ++i) {
			if (st->weeks[i].qsos > max_wk) max_wk = st->weeks[i].qsos;
		}
		for (int i = 0; i < st->week_count; ++i) {
			const StatsPeriodRow *r = &st->weeks[i];
			char bar[160];
			make_bar(r->qsos, max_wk, bar_w, bar, sizeof(bar));
			snprintf(buf, sizeof(buf), "%-8s  %5d  %5d  %4d  %s",
				 r->label, r->qsos, r->unique_calls, r->dxcc, bar);
			linebuf_push(lb, SLINE_NORMAL, buf);
		}
	} else if (tab == 3) {
		/* Flik 4: År & Rekord (inkl. Aktivitetsrekord & Streaks) */
		linebuf_push(lb, SLINE_SECTION, "Per år (nyaste överst):");
		linebuf_push(lb, SLINE_HEADER, "År          QSO  Sign.  DXCC  Fördelning");
		linebuf_push(lb, SLINE_NORMAL, "--------  -----  -----  ----  ----------------------------------");
		int max_yr = 0;
		for (int i = 0; i < st->year_count; ++i) {
			if (st->years[i].qsos > max_yr) max_yr = st->years[i].qsos;
		}
		for (int i = 0; i < st->year_count; ++i) {
			const StatsPeriodRow *r = &st->years[i];
			char bar[160];
			make_bar(r->qsos, max_yr, bar_w, bar, sizeof(bar));
			snprintf(buf, sizeof(buf), "%-8s  %5d  %5d  %4d  %s",
				 r->label, r->qsos, r->unique_calls, r->dxcc, bar);
			linebuf_push(lb, SLINE_NORMAL, buf);
		}

		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_SECTION, "Aktivitetsrekord & Streaks:");
		snprintf(buf, sizeof(buf), "  Aktiva dagar:   %d dagar   (snitt %.1f QSO / aktiv dag)",
			 st->active_days, st->avg_qsos_per_active_day);
		linebuf_push(lb, SLINE_NORMAL, buf);
		if (st->best_day_qsos > 0) {
			snprintf(buf, sizeof(buf), "  Bästa dagen:    %d QSO (%s)",
				 st->best_day_qsos, st->best_day_date);
			linebuf_push(lb, SLINE_ACCENT, buf);
		}
		if (st->longest_streak_days > 0) {
			snprintf(buf, sizeof(buf), "  Längsta svit:   %d dagar i rad (%s – %s)",
				 st->longest_streak_days, st->longest_streak_start, st->longest_streak_end);
			linebuf_push(lb, SLINE_ACCENT, buf);
		}
		snprintf(buf, sizeof(buf), "  Pågående svit:  %d dagar i rad", st->current_streak_days);
		linebuf_push(lb, SLINE_NORMAL, buf);

		if (st->max_qrb_km > 0) {
			linebuf_push(lb, SLINE_NORMAL, "");
			linebuf_push(lb, SLINE_SECTION, "Avståndsrekord (QRB):");
			snprintf(buf, sizeof(buf), "  Längsta QSO: %d km – %s (%s %s%s%s)   Medel-QRB: %d km",
				 st->max_qrb_km, st->max_qrb_call,
				 st->max_qrb_band, st->max_qrb_mode,
				 st->max_qrb_grid[0] ? ", " : "",
				 st->max_qrb_grid[0] ? st->max_qrb_grid : "",
				 st->avg_qrb_km);
			linebuf_push(lb, SLINE_ACCENT, buf);
		}

		if (st->top_dxcc_count > 0) {
			linebuf_push(lb, SLINE_NORMAL, "");
			linebuf_push(lb, SLINE_SECTION, "Mest körda DXCC-länder (Topp 10):");
			int max_dx = st->top_dxcc[0].qsos;
			for (int i = 0; i < st->top_dxcc_count; ++i) {
				char bar[128];
				make_bar(st->top_dxcc[i].qsos, max_dx, bar_w > 24 ? 24 : bar_w, bar, sizeof(bar));
				char name_pad[32];
				utf8_pad_or_clip(name_pad, sizeof(name_pad), st->top_dxcc[i].dxcc, 22, 1);
				snprintf(buf, sizeof(buf), "  %2d. %s %5d  %s",
					 i + 1, name_pad, st->top_dxcc[i].qsos, bar);
				linebuf_push(lb, SLINE_NORMAL, buf);
			}
		}
	} else {
		/* Flik 5: Diplom & Loggstatus */
		static const char *WAC_LABELS[SWAC_COUNT] = {
			"EU", "NA", "SA", "AF", "AS", "OC"
		};

		linebuf_push(lb, SLINE_SECTION, "Diplom & utmärkelser:");
		char b_dxcc[80], b_waz[80], b_wac[80], b_sm[80];
		make_bar(st->unique_dxcc > 100 ? 100 : st->unique_dxcc, 100, 20, b_dxcc, sizeof(b_dxcc));
		make_bar(st->waz_count, 40, 20, b_waz, sizeof(b_waz));
		make_bar(st->wac_count, 6, 20, b_wac, sizeof(b_wac));
		make_bar(st->sm_district_count, 8, 20, b_sm, sizeof(b_sm));

		char b_dxcc_pad[80];
		utf8_pad_or_clip(b_dxcc_pad, sizeof(b_dxcc_pad), b_dxcc, 20, 0);
		snprintf(buf, sizeof(buf), "  DXCC (100):     %3d / 100  %s  (band med >=100 DXCC: %d)",
			 st->unique_dxcc, b_dxcc_pad, st->dxcc_100_bands);
		linebuf_push(lb, st->unique_dxcc >= 100 ? SLINE_ACCENT : SLINE_NORMAL, buf);

		snprintf(buf, sizeof(buf), "  WAZ (CQ-zoner):  %2d /  40  %s", st->waz_count, b_waz);
		linebuf_push(lb, st->waz_count >= 40 ? SLINE_ACCENT : SLINE_NORMAL, buf);

		snprintf(buf, sizeof(buf), "  WAC (Kont.):      %d /   6  %s", st->wac_count, b_wac);
		linebuf_push(lb, st->wac_count >= 6 ? SLINE_ACCENT : SLINE_NORMAL, buf);

		snprintf(buf, sizeof(buf), "  SM-distrikt:      %d /   8  %s", st->sm_district_count, b_sm);
		linebuf_push(lb, st->sm_district_count >= 8 ? SLINE_ACCENT : SLINE_NORMAL, buf);

		/* WAC-detaljer på en rad */
		linebuf_push(lb, SLINE_NORMAL, "");
		snprintf(buf, sizeof(buf),
			 "  Kontinenter:  %s:%d  %s:%d  %s:%d  %s:%d  %s:%d  %s:%d",
			 WAC_LABELS[0], st->wac_qsos[0], WAC_LABELS[1], st->wac_qsos[1],
			 WAC_LABELS[2], st->wac_qsos[2], WAC_LABELS[3], st->wac_qsos[3],
			 WAC_LABELS[4], st->wac_qsos[4], WAC_LABELS[5], st->wac_qsos[5]);
		linebuf_push(lb, SLINE_NORMAL, buf);

		/* SM-distrikt på en rad */
		snprintf(buf, sizeof(buf),
			 "  SM-distrikt:  SM0:%d  SM1:%d  SM2:%d  SM3:%d  SM4:%d  SM5:%d  SM6:%d  SM7:%d",
			 st->sm_district_qsos[0], st->sm_district_qsos[1],
			 st->sm_district_qsos[2], st->sm_district_qsos[3],
			 st->sm_district_qsos[4], st->sm_district_qsos[5],
			 st->sm_district_qsos[6], st->sm_district_qsos[7]);
		linebuf_push(lb, SLINE_NORMAL, buf);

		/* Kompakt WAZ-zonkarta (2 rader: 01–20 och 21–40) */
		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_SECTION, "WAZ-zonkarta (körda CQ-zoner markeras med nummer, '..' = saknas):");
		for (int row = 0; row < 2; ++row) {
			char zline[128] = "  ";
			for (int z = row * 20 + 1; z <= (row + 1) * 20; ++z) {
				char cell[8];
				if (st->cqz_worked[z]) {
					snprintf(cell, sizeof(cell), "%02d ", z);
				} else {
					copy_str(cell, sizeof(cell), ".. ");
				}
				strncat(zline, cell, sizeof(zline) - strlen(zline) - 1);
			}
			linebuf_push(lb, SLINE_NORMAL, zline);
		}

		/* Logg- & synkstatus */
		linebuf_push(lb, SLINE_NORMAL, "");
		linebuf_push(lb, SLINE_SECTION, "Logg- & synkstatus:");
		double qrz_pct = st->total_qsos > 0 ? (100.0 * st->qrz_synced_qsos / st->total_qsos) : 0.0;
		double hnd_pct = st->total_qsos > 0 ? (100.0 * st->handled_qsos / st->total_qsos) : 0.0;
		int unh = st->total_qsos - st->handled_qsos;

		snprintf(buf, sizeof(buf), "  QRZ.COM-synkade:  %5d / %d  (%5.1f%%)",
			 st->qrz_synced_qsos, st->total_qsos, qrz_pct);
		linebuf_push(lb, SLINE_NORMAL, buf);

		snprintf(buf, sizeof(buf), "  Hanterade QSO:    %5d / %d  (%5.1f%%)   Ohanterade (Ny): %d",
			 st->handled_qsos, st->total_qsos, hnd_pct, unh);
		linebuf_push(lb, unh > 0 ? SLINE_WARN : SLINE_ACCENT, buf);

		snprintf(buf, sizeof(buf), "  Saknar lokator:   %5d     Saknar QRB: %d     Saknar DXCC: %d",
			 st->missing_grid_qsos, st->missing_qrb_qsos, st->missing_dxcc_qsos);
		linebuf_push(lb, (st->missing_grid_qsos > 0 || st->missing_qrb_qsos > 0) ? SLINE_WARN : SLINE_NORMAL, buf);

		if (st->operator_count > 0) {
			linebuf_push(lb, SLINE_NORMAL, "");
			linebuf_push(lb, SLINE_SECTION, "QSO per operatör (OP):");
			for (int oi = 0; oi < st->operator_count; ++oi) {
				double pct = st->total_qsos > 0 ? (100.0 * st->operators[oi].qsos / st->total_qsos) : 0.0;
				snprintf(buf, sizeof(buf), "  %-14s %5d QSO  (%5.1f%%)",
					 st->operators[oi].op, st->operators[oi].qsos, pct);
				linebuf_push(lb, SLINE_NORMAL, buf);
			}
		}
	}
}

void show_statistics_view(const QSOList *log_list, const StationSettings *station)
{
	static const char *TAB_NAMES[5] = {
		"[1] Band",
		"[2] Dagar",
		"[3] Vecka/Mån",
		"[4] År/Rekord",
		"[5] Diplom"
	};
	static const char *TAB_TITLES[5] = {
		"Statistik per band – QSO, DXCC & trafiksätt",
		"Aktivitet per veckodag & UTC-timme",
		"Statistik per månad och ISO-vecka",
		"Statistik per år, aktivitetsrekord, streaks & Topp-DXCC",
		"Diplom (DXCC, WAZ, WAC, SM0–SM7) & Logg-/QRZ-status"
	};
	const int NUM_TABS = 5;

	/* Hämta tillgängliga år och band från ofiltrerad logg för filtercykling */
	const char *default_op = (station != NULL && station->call[0] != '\0') ? station->call : NULL;
	ExtendedLogStats base_stats;
	compute_extended_stats_filtered_ex(log_list, NULL, NULL, default_op, &base_stats);

	char avail_years[32][8];
	int avail_year_cnt = 0;
	for (int i = 0; i < base_stats.year_count && avail_year_cnt < 32; ++i) {
		copy_str(avail_years[avail_year_cnt++], sizeof(avail_years[0]), base_stats.years[i].label);
	}
	char avail_bands[STATS_MAX_BANDS][16];
	int avail_band_cnt = 0;
	for (int i = 0; i < base_stats.band_count && avail_band_cnt < STATS_MAX_BANDS; ++i) {
		copy_str(avail_bands[avail_band_cnt++], sizeof(avail_bands[0]), base_stats.bands[i].band);
	}

	int year_idx = -1; /* -1 = Alla år */
	int band_idx = -1; /* -1 = Alla band */

	ExtendedLogStats stats = base_stats;
	int current_tab = 0;
	int scroll_offset = 0;
	char info_msg[128] = "";

	curs_set(0);
	timeout(-1);

	StatsLineBuf cached_lb = { 0 };
	int cached_tab = -1;
	int cached_inner_w = -1;
	int cached_year_idx = -2;
	int cached_band_idx = -2;

	while (1) {
		if (LINES < 12 || COLS < 40) {
			erase();
			mvprintw(0, 0, "Fönstret för litet (%dx%d). Förstora eller Esc.", COLS, LINES);
			refresh();
			wint_t swch = 0;
			int sres = tui_poll_get_wch(-1, &swch);
			int sch = (sres == ERR) ? ERR : ((sres == KEY_CODE_YES || swch < 256) ? (int)swch : -2);
			if (sch == KEY_F(10) || sch == 17) {
				tui_request_quit();
				break;
			}
			if (sch == 27 || sch == 'q' || sch == 'Q') break;
			continue;
		}
		erase();
		int dialog_h = LINES - 2;
		int dialog_w = COLS - 4;
		if (dialog_h < 18) dialog_h = LINES;
		if (dialog_w < 74) dialog_w = COLS;
		if (dialog_w > 108) dialog_w = 108;
		if (dialog_h > 38) dialog_h = 38;
		if (dialog_w > COLS) dialog_w = COLS;
		if (dialog_h > LINES) dialog_h = LINES;

		int top_y = (LINES - dialog_h) / 2;
		int left_x = (COLS - dialog_w) / 2;
		if (top_y < 0) top_y = 0;
		if (left_x < 0) left_x = 0;

		/* Fyll dialogyta */
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y; r < top_y + dialog_h; ++r) {
			mvhline(r, left_x, ' ', dialog_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		/* Ram och titel med aktivt filter */
		const char *cur_yr = (year_idx >= 0 && year_idx < avail_year_cnt) ? avail_years[year_idx] : NULL;
		const char *cur_bd = (band_idx >= 0 && band_idx < avail_band_cnt) ? avail_bands[band_idx] : NULL;

		char box_title[224];
		if (cur_yr || cur_bd) {
			snprintf(box_title, sizeof(box_title),
				 "%s – Statistik [År:%s Band:%s]",
				 APP_NAME, cur_yr ? cur_yr : "Alla", cur_bd ? cur_bd : "Alla");
		} else if (station && station->db_name[0] != '\0') {
			snprintf(box_title, sizeof(box_title),
				 "%s – Utökad statistik (%.64s)", APP_NAME, station->db_name);
		} else {
			snprintf(box_title, sizeof(box_title), "%s – Utökad statistik", APP_NAME);
		}
		draw_box_with_title(top_y, left_x, dialog_h, dialog_w, box_title, 1);

		/* Flikrad */
		int tab_y = top_y + 1;
		int tab_x1[5] = { 0 }, tab_x2[5] = { 0 };
		int cur_tx = left_x + 2;
		int max_tx = left_x + dialog_w - 2;
		for (int t = 0; t < NUM_TABS; ++t) {
			int tlen = utf8_display_width(TAB_NAMES[t]);
			tab_x1[t] = cur_tx;
			tab_x2[t] = cur_tx + tlen + 1;
			if (cur_tx + tlen + 2 <= max_tx) {
				if (t == current_tab) {
					attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
					mvprintw(tab_y, cur_tx, " %s ", TAB_NAMES[t]);
					attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_FIELD_INACTIVE));
					mvprintw(tab_y, cur_tx, " %s ", TAB_NAMES[t]);
					attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
				}
			}
			cur_tx += tlen + 2;
		}

		/* Avgränsningslinje */
		int sep_y = top_y + 2;
		attron(COLOR_PAIR(CP_BORDER));
		mvhline(sep_y, left_x + 1, ACS_HLINE, dialog_w - 2);
		attroff(COLOR_PAIR(CP_BORDER));

		/* Underrubrik + ev. statusnotis */
		char title_clip[128];
		utf8_pad_or_clip(title_clip, sizeof(title_clip),
				 info_msg[0] ? info_msg : TAB_TITLES[current_tab],
				 dialog_w - 6, 0);
		attron(COLOR_PAIR(info_msg[0] ? CP_STATUS_OK : CP_STATUS_WARN) | A_BOLD);
		mvprintw(sep_y + 1, left_x + 3, "%s", title_clip);
		attroff(COLOR_PAIR(info_msg[0] ? CP_STATUS_OK : CP_STATUS_WARN) | A_BOLD);

		/* Bygg (eller återanvänd cachade) innehållsrader för aktuell flik */
		int inner_w = dialog_w - 6;
		if (inner_w < 20) inner_w = 20;
		if (cached_tab != current_tab || cached_inner_w != inner_w ||
		    cached_year_idx != year_idx || cached_band_idx != band_idx) {
			free(cached_lb.items);
			memset(&cached_lb, 0, sizeof(cached_lb));
			build_tab_lines(current_tab, &stats, inner_w, &cached_lb);
			cached_tab = current_tab;
			cached_inner_w = inner_w;
			cached_year_idx = year_idx;
			cached_band_idx = band_idx;
		}
		StatsLineBuf *lbp = &cached_lb;

		int avail_rows = dialog_h - 7;
		if (avail_rows < 1) avail_rows = 1;
		if (scroll_offset + avail_rows > lbp->count) {
			scroll_offset = lbp->count - avail_rows;
		}
		if (scroll_offset < 0) scroll_offset = 0;

		for (int i = 0; i < avail_rows; ++i) {
			int idx = scroll_offset + i;
			int row_y = sep_y + 2 + i;
			if (idx < lbp->count) {
				char clip[256];
				utf8_pad_or_clip(clip, sizeof(clip), lbp->items[idx].text, inner_w, 0);
				int attr = COLOR_PAIR(CP_LOG_ROW);
				switch (lbp->items[idx].style) {
				case SLINE_SECTION:
					attr = COLOR_PAIR(CP_TITLE) | A_BOLD;
					break;
				case SLINE_HEADER:
					attr = COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD;
					break;
				case SLINE_ACCENT:
					attr = COLOR_PAIR(CP_SW_OK) | A_BOLD;
					break;
				case SLINE_TOTAL:
					attr = COLOR_PAIR(CP_LABEL) | A_BOLD;
					break;
				case SLINE_WARN:
					attr = COLOR_PAIR(CP_SW_WARN) | A_BOLD;
					break;
				case SLINE_NORMAL:
				default:
					attr = COLOR_PAIR(CP_LOG_ROW);
					break;
				}
				attron(attr);
				mvprintw(row_y, left_x + 3, "%s", clip);
				attroff(attr);
			}
		}

		/* Bottenlinje och instruktioner */
		int bot_line_y = top_y + dialog_h - 3;
		attron(COLOR_PAIR(CP_BORDER));
		mvhline(bot_line_y, left_x + 1, ACS_HLINE, dialog_w - 2);
		attroff(COLOR_PAIR(CP_BORDER));

		int footer_w = dialog_w - 14;
		if (footer_w < 10) footer_w = 10;
		char footer_clip[160];
		utf8_pad_or_clip(footer_clip, sizeof(footer_clip),
				 "1-5/Tab: Flik  y: År  b: Band  r: Nollställ  e: Exportera  Esc/^A: Stäng",
				 footer_w, 0);
		attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
		mvprintw(bot_line_y + 1, left_x + 3, "%s", footer_clip);
		attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

		if (lbp->count > avail_rows) {
			int pct = (int)((double)(scroll_offset + avail_rows) / (double)lbp->count * 100.0);
			if (pct > 100) pct = 100;
			attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
			mvprintw(bot_line_y + 1, left_x + dialog_w - 10, "[%3d%%]", pct);
			attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		}

		int total_lines = lbp->count;
		refresh();

		wint_t wch = 0;
		int ires = tui_poll_get_wch(-1, &wch);
		int ch = (ires == ERR) ? ERR : ((ires == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		info_msg[0] = '\0';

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
					if (scroll_offset + avail_rows > total_lines) {
						scroll_offset = total_lines - avail_rows;
					}
					if (scroll_offset < 0) scroll_offset = 0;
					continue;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y == tab_y) {
						for (int t = 0; t < NUM_TABS; ++t) {
							if (mev.x >= tab_x1[t] && mev.x <= tab_x2[t]) {
								current_tab = t;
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
			break;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			break;
		} else if (ch == KEY_F(9)) {
			run_help_modal(station);
			if (tui_quit_requested()) break;
			curs_set(0);
			timeout(-1);
			continue;
		} else if (ch == 27 || ch == 1 || ch == 'q' || ch == 'Q') {
			break;
		} else if (ch >= '1' && ch <= '0' + NUM_TABS) {
			current_tab = ch - '1';
			scroll_offset = 0;
		} else if (ch == KEY_LEFT || ch == KEY_BTAB) {
			current_tab = (current_tab + NUM_TABS - 1) % NUM_TABS;
			scroll_offset = 0;
		} else if (ch == KEY_RIGHT || ch == '\t') {
			current_tab = (current_tab + 1) % NUM_TABS;
			scroll_offset = 0;
		} else if (ch == 'y' || ch == 'Y') {
			if (avail_year_cnt > 0) {
				year_idx++;
				if (year_idx >= avail_year_cnt) year_idx = -1;
				free_extended_stats(&stats);
				compute_extended_stats_filtered_ex(
					log_list,
					(year_idx >= 0) ? avail_years[year_idx] : NULL,
					(band_idx >= 0) ? avail_bands[band_idx] : NULL,
					default_op,
					&stats);
				scroll_offset = 0;
				snprintf(info_msg, sizeof(info_msg), "Årsfilter: %s",
					 (year_idx >= 0) ? avail_years[year_idx] : "Alla år");
			}
		} else if (ch == 'b' || ch == 'B') {
			if (avail_band_cnt > 0) {
				band_idx++;
				if (band_idx >= avail_band_cnt) band_idx = -1;
				free_extended_stats(&stats);
				compute_extended_stats_filtered_ex(
					log_list,
					(year_idx >= 0) ? avail_years[year_idx] : NULL,
					(band_idx >= 0) ? avail_bands[band_idx] : NULL,
					default_op,
					&stats);
				scroll_offset = 0;
				snprintf(info_msg, sizeof(info_msg), "Bandfilter: %s",
					 (band_idx >= 0) ? avail_bands[band_idx] : "Alla band");
			}
		} else if (ch == 'r' || ch == 'R' || ch == '0') {
			if (year_idx != -1 || band_idx != -1) {
				year_idx = -1;
				band_idx = -1;
				free_extended_stats(&stats);
				compute_extended_stats_filtered_ex(log_list, NULL, NULL, default_op, &stats);
				scroll_offset = 0;
				copy_str(info_msg, sizeof(info_msg), "Filter återställt (Alla år, Alla band).");
			}
		} else if (ch == 'e' || ch == 'E') {
			char def_name[64];
			if (cur_yr) {
				snprintf(def_name, sizeof(def_name), "ueilogg_statistik_%s.md", cur_yr);
			} else {
				time_t now_t = time(NULL);
				struct tm tm_u;
				gmtime_r(&now_t, &tm_u);
				snprintf(def_name, sizeof(def_name), "ueilogg_statistik_%04d-%02d-%02d.md",
					 tm_u.tm_year + 1900, tm_u.tm_mon + 1, tm_u.tm_mday);
			}
			char out_path[PATH_MAX] = "";
			if (run_file_dialog("Exportera statistikrapport (Markdown/Text)", ".",
					    ".md;.txt", out_path, sizeof(out_path), 1, def_name)) {
				if (export_statistics_report(out_path, &stats, station, cur_yr, cur_bd) == 0) {
					snprintf(info_msg, sizeof(info_msg), "Exporterade rapport till %s!",
						 get_path_basename(out_path));
				} else {
					copy_str(info_msg, sizeof(info_msg), "Fel: Kunde inte spara statistikrapport!");
				}
			}
			if (tui_quit_requested()) break;
			curs_set(0);
			timeout(-1);
		} else if (ch == KEY_UP) {
			if (scroll_offset > 0) scroll_offset--;
		} else if (ch == KEY_DOWN) {
			if (scroll_offset + avail_rows < total_lines) scroll_offset++;
		} else if (ch == KEY_PPAGE) {
			scroll_offset -= avail_rows;
			if (scroll_offset < 0) scroll_offset = 0;
		} else if (ch == KEY_NPAGE) {
			scroll_offset += avail_rows;
			if (scroll_offset + avail_rows > total_lines) {
				scroll_offset = total_lines - avail_rows;
			}
			if (scroll_offset < 0) scroll_offset = 0;
		} else if (ch == KEY_HOME) {
			scroll_offset = 0;
		} else if (ch == KEY_END) {
			scroll_offset = total_lines - avail_rows;
			if (scroll_offset < 0) scroll_offset = 0;
		}
	}

	timeout(250);
	curs_set(1);
	free(cached_lb.items);
	free_extended_stats(&stats);
}
