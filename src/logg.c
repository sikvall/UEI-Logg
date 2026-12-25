/**
 * @file logg.c
 * @brief QSO-listor, loggstatistik, fältstandard och sparande.
 *
 * ADIF-läsning och -skrivning ligger i logg_adif.c.
 * Uppslag av anropssignaler ligger i logg_lookup.c.
 */

#include "logg.h"
#include "net_sync.h"
#include "contest.h"
#include "db.h"
#include "dxcc.h"
#include "local_spot.h"
#include "qrb.h"
#include "settings.h"
#include "tui.h"
#include "util.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static LogStats s_cached_stats;
static size_t s_cached_count = (size_t)-1;
static time_t s_cached_minute = 0;
static const QSOList *s_cached_ptr = NULL;

char g_log_filename[PATH_MAX] = "";

/**
 * @brief Returnerar ADIF-reservsökvägen för den aktiva loggen.
 *        .sq3 byts mot .adi så att reservskrivning aldrig träffar SQLite-filen.
 */
const char *get_log_adif_fallback_path(void)
{
	static _Thread_local char s_path[PATH_MAX];
	copy_str(s_path, sizeof(s_path), LOG_FILE);
	size_t n = strlen(s_path);
	if (n >= 4 && strcasecmp(s_path + n - 4, ".sq3") == 0) {
		s_path[n - 3] = 'a';
		s_path[n - 2] = 'd';
		s_path[n - 1] = 'i';
	}
	return s_path;
}

/**
 * @brief Ogiltigförklarar den cachade loggstatistiken så att den räknas om vid nästa anrop.
 */
void invalidate_log_stats_cache(void)
{
	s_cached_count = (size_t)-1;
	s_cached_minute = 0;
	s_cached_ptr = NULL;
}

/**
 * @brief Jämförelsefunktion för qsort() på arrayer av C-strängpekare.
 */
static int cmp_str_ptrs(const void *a, const void *b)
{
	const char * const *sa = (const char * const *)a;
	const char * const *sb = (const char * const *)b;
	return strcmp(*sa, *sb);
}

/**
 * @brief Tolkar QSO-datum och UTC-tid till Unix-tidsstämpel (UTC).
 * @param date_str Datum i formatet YYYY-MM-DD eller YYYYMMDD.
 * @param time_str Tid i formatet HH:MM(:SS) eller HHMM.
 * @return Unix-tid i sekunder, eller 0 vid ogiltig indata.
 */
static time_t parse_qso_time_utc(const char *date_str, const char *time_str)
{
	if (!date_str || !time_str || date_str[0] == '\0' || time_str[0] == '\0') return 0;
	int year = 0, mon = 0, day = 0;
	if (sscanf(date_str, "%d-%d-%d", &year, &mon, &day) != 3) {
		if (sscanf(date_str, "%4d%2d%2d", &year, &mon, &day) != 3) {
			return 0;
		}
	}
	int hour = 0, min = 0, sec = 0;
	if (strchr(time_str, ':') != NULL) {
		if (sscanf(time_str, "%d:%d:%d", &hour, &min, &sec) < 2) {
			if (sscanf(time_str, "%d:%d", &hour, &min) != 2) return 0;
		}
	} else {
		if (strlen(time_str) >= 4) {
			if (sscanf(time_str, "%2d%2d", &hour, &min) != 2) return 0;
		} else {
			return 0;
		}
	}
	struct tm tm_utc;
	memset(&tm_utc, 0, sizeof(tm_utc));
	tm_utc.tm_year = year - 1900;
	tm_utc.tm_mon  = mon - 1;
	tm_utc.tm_mday = day;
	tm_utc.tm_hour = hour;
	tm_utc.tm_min  = min;
	tm_utc.tm_sec  = sec;
	return timegm(&tm_utc);
}

/**
 * @brief Beräknar sammanfattande loggstatistik (antal QSO, unika stationer, DXCC, lokatorer, bandland och QSO-takt).
 * @param list QSO-lista att analysera.
 * @param stats Målstruktur för beräknad statistik.
 */
void compute_log_stats(const QSOList *list, LogStats *stats)
{
	if (!stats) return;
	memset(stats, 0, sizeof(LogStats));
	if (!list) return;

	time_t now = time(NULL);
	time_t cur_minute = now / 60;

	if (list == s_cached_ptr && list->count == s_cached_count && cur_minute == s_cached_minute) {
		*stats = s_cached_stats;
		return;
	}

	size_t n = list->count;
	stats->total_qsos = (int)n;
	if (n == 0) {
		s_cached_stats = *stats;
		s_cached_count = 0;
		s_cached_minute = cur_minute;
		s_cached_ptr = list;
		return;
	}

	char (*calls)[32] = malloc(n * sizeof(*calls));
	const char **call_ptrs = malloc(n * sizeof(char *));
	size_t call_cnt = 0;

	char (*dxccs)[64] = malloc(n * sizeof(*dxccs));
	const char **dxcc_ptrs = malloc(n * sizeof(char *));
	size_t dxcc_cnt = 0;

	char (*grids)[8] = malloc(n * sizeof(*grids));
	const char **grid_ptrs = malloc(n * sizeof(char *));
	size_t grid_cnt = 0;

	char (*bandlands)[96] = malloc(n * sizeof(*bandlands));
	const char **bandland_ptrs = malloc(n * sizeof(char *));
	size_t bandland_cnt = 0;

	int rate_cnt = 0;

	for (size_t i = 0; i < n; ++i) {
		const QSO *q = &list->items[i];

		/* Station (unik signal) */
		if (calls && call_ptrs && q->call[0] != '\0') {
			copy_str(calls[call_cnt], sizeof(calls[0]), q->call);
			trim_str(calls[call_cnt]);
			to_upper_str(calls[call_cnt]);
			if (calls[call_cnt][0] != '\0') {
				call_ptrs[call_cnt] = calls[call_cnt];
				call_cnt++;
			}
		}

		/* DXCC */
		char ent[64] = "";
		if (q->dxcc[0] != '\0') {
			copy_str(ent, sizeof(ent), q->dxcc);
		} else if (q->call[0] != '\0') {
			lookup_dxcc(q->call, ent, sizeof(ent));
		}
		trim_str(ent);
		to_upper_str(ent);

		if (dxccs && dxcc_ptrs && ent[0] != '\0' && strcmp(ent, "-") != 0) {
			copy_str(dxccs[dxcc_cnt], sizeof(dxccs[0]), ent);
			dxcc_ptrs[dxcc_cnt] = dxccs[dxcc_cnt];
			dxcc_cnt++;
		}

		/* Lokatorruta (4 tecken, t.ex. JO65) */
		if (grids && grid_ptrs && q->gridsquare[0] != '\0') {
			if (is_valid_locator(q->gridsquare) >= 4) {
				const char *p = q->gridsquare;
				while (*p == ' ' || *p == '\t') p++;
				grids[grid_cnt][0] = (char)toupper((unsigned char)p[0]);
				grids[grid_cnt][1] = (char)toupper((unsigned char)p[1]);
				grids[grid_cnt][2] = p[2];
				grids[grid_cnt][3] = p[3];
				grids[grid_cnt][4] = '\0';
				grid_ptrs[grid_cnt] = grids[grid_cnt];
				grid_cnt++;
			}
		}

		/* Bandland (DXCC + Band) */
		if (bandlands && bandland_ptrs && ent[0] != '\0' && strcmp(ent, "-") != 0 && q->band[0] != '\0') {
			char bnd[16];
			copy_str(bnd, sizeof(bnd), q->band);
			trim_str(bnd);
			to_upper_str(bnd);
			if (bnd[0] != '\0') {
				snprintf(bandlands[bandland_cnt], sizeof(bandlands[0]), "%s#%s", ent, bnd);
				bandland_ptrs[bandland_cnt] = bandlands[bandland_cnt];
				bandland_cnt++;
			}
		}

		/* Rate: antalet loggade QSO de senaste 60 minuterna */
		time_t qt = parse_qso_time_utc(q->date, q->time_utc);
		if (qt > 0) {
			double diff = difftime(now, qt);
			if (diff >= -120.0 && diff <= 3600.0) {
				rate_cnt++;
			}
		}
	}

	/* Sortera och räkna unika element */
	if (call_ptrs && call_cnt > 0) {
		qsort(call_ptrs, call_cnt, sizeof(char *), cmp_str_ptrs);
		int u = 0;
		for (size_t i = 0; i < call_cnt; ++i) {
			if (i == 0 || strcmp(call_ptrs[i], call_ptrs[i - 1]) != 0) u++;
		}
		stats->unique_stations = u;
	}

	if (dxcc_ptrs && dxcc_cnt > 0) {
		qsort(dxcc_ptrs, dxcc_cnt, sizeof(char *), cmp_str_ptrs);
		int u = 0;
		for (size_t i = 0; i < dxcc_cnt; ++i) {
			if (i == 0 || strcmp(dxcc_ptrs[i], dxcc_ptrs[i - 1]) != 0) u++;
		}
		stats->unique_dxcc = u;
	}

	if (grid_ptrs && grid_cnt > 0) {
		qsort(grid_ptrs, grid_cnt, sizeof(char *), cmp_str_ptrs);
		int u = 0;
		for (size_t i = 0; i < grid_cnt; ++i) {
			if (i == 0 || strcmp(grid_ptrs[i], grid_ptrs[i - 1]) != 0) u++;
		}
		stats->unique_grids = u;
	}

	if (bandland_ptrs && bandland_cnt > 0) {
		qsort(bandland_ptrs, bandland_cnt, sizeof(char *), cmp_str_ptrs);
		int u = 0;
		for (size_t i = 0; i < bandland_cnt; ++i) {
			if (i == 0 || strcmp(bandland_ptrs[i], bandland_ptrs[i - 1]) != 0) u++;
		}
		stats->unique_bandland = u;
	}

	stats->rate_last_hour = rate_cnt;

	free(calls);
	free(call_ptrs);
	free(dxccs);
	free(dxcc_ptrs);
	free(grids);
	free(grid_ptrs);
	free(bandlands);
	free(bandland_ptrs);

	s_cached_stats = *stats;
	s_cached_count = n;
	s_cached_minute = cur_minute;
	s_cached_ptr = list;
}

/**
 * @brief Skjuter in ett nytt QSO i slutet av en dynamisk QSO-lista.
 * @param list Listan.
 * @param qso QSO:t som ska läggas till.
 * @return 1 vid framgång, 0 vid minnesfel eller ogiltig indata.
 */
int qso_list_push(QSOList *list, const QSO *qso)
{
	if (list == NULL || qso == NULL) return 0;
	if (list->count >= list->capacity) {
		size_t new_cap = (list->capacity == 0) ? 32 : list->capacity * 2;
		QSO *new_items = realloc(list->items, new_cap * sizeof(QSO));
		if (new_items == NULL) return 0;
		list->items = new_items;
		list->capacity = new_cap;
	}
	list->items[list->count++] = *qso;
	invalidate_log_stats_cache();
	return 1;
}

/**
 * @brief Raderar ett QSO vid ett givet index i QSO-listan.
 * @param list Listan.
 * @param index Index på raden som ska raderas.
 */
void qso_list_delete_at(QSOList *list, size_t index)
{
	if (index >= list->count) return;
	for (size_t i = index; i + 1 < list->count; ++i) {
		list->items[i] = list->items[i + 1];
	}
	list->count--;
	invalidate_log_stats_cache();
}

/**
 * @brief Raderar alla markerade QSO:n (marked == 1) i en lista.
 * @param list Listan.
 * @return Antal rader som raderades.
 */
int qso_list_delete_marked(QSOList *list)
{
	size_t write_idx = 0;
	int deleted = 0;
	for (size_t read_idx = 0; read_idx < list->count; ++read_idx) {
		if (list->items[read_idx].marked) {
			deleted++;
		} else {
			if (write_idx != read_idx) {
				list->items[write_idx] = list->items[read_idx];
			}
			write_idx++;
		}
	}
	list->count = write_idx;
	invalidate_log_stats_cache();
	return deleted;
}

/**
 * @brief Kontrollerar om ett QSO redan existerar i listan baserat på signal, datum, tid och band/frekvens.
 * @param list Listan.
 * @param q Det nya QSO:t.
 * @return 1 om dubblett, annars 0.
 */
int qso_is_duplicate(const QSOList *list, const QSO *q)
{
	if (q->call[0] == '\0') return 0;
	char q_time[16];
	normalize_time_adif(q->time_utc, q_time, sizeof(q_time));
	for (size_t i = 0; i < list->count; ++i) {
		const QSO *ex = &list->items[i];
		char ex_time[16];
		normalize_time_adif(ex->time_utc, ex_time, sizeof(ex_time));
		if (strcasecmp(ex->call, q->call) == 0 &&
		    strcmp(ex->date, q->date) == 0 &&
		    strcmp(ex_time, q_time) == 0) {
			if (ex->band[0] == '\0' || q->band[0] == '\0' || strcasecmp(ex->band, q->band) == 0 ||
			    (ex->freq[0] != '\0' && q->freq[0] != '\0' && strcmp(ex->freq, q->freq) == 0)) {
				return 1;
			}
		}
	}
	return 0;
}

/**
 * @brief Jämförelsefunktion för qsort som sorterar QSO kronologiskt efter datum och tid UTC.
 * @param a_ptr Pekare till första QSO.
 * @param b_ptr Pekare till andra QSO.
 * @return Negativt om a < b, positivt om a > b, 0 om lika.
 */
int cmp_qso_chronological(const void *a_ptr, const void *b_ptr)
{
	const QSO *a = (const QSO *)a_ptr;
	const QSO *b = (const QSO *)b_ptr;
	int c = strcmp(a->date, b->date);
	if (c != 0) return c;
	char a_time[16], b_time[16];
	normalize_time_adif(a->time_utc, a_time, sizeof(a_time));
	normalize_time_adif(b->time_utc, b_time, sizeof(b_time));
	return strcmp(a_time, b_time);
}

/**
 * @brief Sparar senast valda frekvens, band och trafiksätt till station.conf så att de minns till nästa start.
 * @param qso Aktuellt QSO med radioinställningar.
 * @param st Stationsinställningar.
 */
void persist_qso_radio_settings(const QSO *qso, StationSettings *st)
{
	if (qso == NULL || st == NULL) return;
	int changed = 0;
	if (qso->freq[0] != '\0' && strcmp(st->last_freq, qso->freq) != 0) {
		copy_str(st->last_freq, sizeof(st->last_freq), qso->freq);
		changed = 1;
	}
	if (qso->band[0] != '\0' && strcmp(st->last_band, qso->band) != 0) {
		copy_str(st->last_band, sizeof(st->last_band), qso->band);
		changed = 1;
	}
	if (qso->mode[0] != '\0' && strcmp(st->last_mode, qso->mode) != 0) {
		copy_str(st->last_mode, sizeof(st->last_mode), qso->mode);
		changed = 1;
	}
	if (changed) {
		save_station_settings(CONFIG_FILE, st);
	}
}

/**
 * @brief Uppdaterar automatiska förslag och härledda värden när användaren lämnar ett inmatningsfält.
 * @param qso Aktuellt QSO.
 * @param leaving_field Fältet som användaren lämnade.
 * @param log_list Logglistan.
 * @param st Stationsinställningar.
 * @param last_lookup_call Buffer för senast uppslagna signal.
 * @param last_lookup_sz Storlek på last_lookup_call.
 * @param status_msg Statusmeddelandebuffer.
 * @param status_sz Storlek på statusbuffert.
 * @param current_qrb Buffer för QRB-avståndet.
 * @param qrb_sz Storlek på QRB-buffert.
 * @param current_quj Buffer för bäringen (QUJ).
 * @param quj_sz Storlek på QUJ-buffert.
 */
void apply_field_defaults_on_leave(QSO *qso, int leaving_field,
				   const QSOList *log_list,
				   StationSettings *st,
				   char *last_lookup_call, size_t last_lookup_sz,
				   char *status_msg, size_t status_sz,
				   char *current_qrb, size_t qrb_sz,
				   char *current_quj, size_t quj_sz)
{
	if (leaving_field == FLD_CALL) {
		if (qso->call[0] != '\0') {
			lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
		}
		maybe_lookup_call_details(qso, log_list, st, last_lookup_call, last_lookup_sz, status_msg, status_sz);
		compute_qrb_quj_str(st, qso, current_qrb, qrb_sz, current_quj, quj_sz);
	}
	if (leaving_field == FLD_QTH || leaving_field == FLD_GRID) {
		compute_qrb_quj_str(st, qso, current_qrb, qrb_sz, current_quj, quj_sz);
	}
	if (leaving_field == FLD_FREQ && qso->freq[0] != '\0') {
		char norm_freq[32];
		parse_and_normalize_freq(qso->freq, norm_freq, sizeof(norm_freq));
		if (norm_freq[0] != '\0') {
			copy_str(qso->freq, sizeof(qso->freq), norm_freq);
		}
		char calc_band[16] = "";
		resolve_band_from_freq(qso->freq, calc_band, sizeof(calc_band));
		if (calc_band[0] != '\0') {
			copy_str(qso->band, sizeof(qso->band), calc_band);
		}
		/* Redigering av ett befintligt QSO (id > 0) ska inte byta LAST_*. */
		if (qso->id <= 0) {
			persist_qso_radio_settings(qso, st);
		}
	}
	if (leaving_field == FLD_MODE && qso->mode[0] != '\0') {
		to_upper_str(qso->mode);
		if (st != NULL && st->auto_rst_59) {
			const char *def_rst = (strcmp(qso->mode, "CW") == 0) ? "599" : "59";
			if (qso->rst_sent[0] == '\0') copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
			if (qso->rst_rcvd[0] == '\0') copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
		}
		if (qso->id <= 0) {
			persist_qso_radio_settings(qso, st);
		}
	}
	if (leaving_field == FLD_DATE && qso->date[0] != '\0') {
		format_date_yyyy_mm_dd(qso->date, qso->date, sizeof(qso->date));
	}
	if (leaving_field == FLD_TIME && qso->time_utc[0] != '\0') {
		format_time_hh_mm(qso->time_utc, qso->time_utc, sizeof(qso->time_utc));
	}
}

/**
 * @brief Sätter band och standardfrekvens givet index i BAND_OPTIONS (0..BAND_OPTION_COUNT-1).
 * @param qso Aktuellt QSO.
 * @param st Stationsinställningar.
 * @param idx Index i BAND_OPTIONS.
 */
void set_band_choice(QSO *qso, StationSettings *st, int idx)
{
	if (idx >= 0 && idx < BAND_OPTION_COUNT) {
		copy_str(qso->band, sizeof(qso->band), BAND_OPTIONS[idx]);
		copy_str(qso->freq, sizeof(qso->freq), BAND_DEFAULT_FREQ[idx]);
		if (qso->id <= 0) {
			persist_qso_radio_settings(qso, st);
		}
	}
}

/**
 * @brief Loggar eller uppdaterar aktuellt QSO, sparar till ADIF-filen och återställer formuläret.
 * @param qso Aktuellt QSO.
 * @param time_frozen Flagga för om tiden är fryst.
 * @param active_field Aktivt fält.
 * @param field_cursor_pos Markörposition.
 * @param editing_index Index för redigerat QSO (-1 vid nytt).
 * @param st Stationsinställningar.
 * @param log_list Logglistan.
 * @param last_lookup_call Senast uppslagna anropssignal.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbuffert.
 * @param current_qrb Buffer för QRB-avstånd.
 * @param current_quj Buffer för QUJ-bäring (eller NULL).
 */
void try_save_current_qso(QSO *qso, int *time_frozen, int *active_field,
			  int *field_cursor_pos, int *editing_index,
			  StationSettings *st, QSOList *log_list,
			  char *last_lookup_call,
			  char *status_msg, size_t status_sz,
			  char *current_qrb, char *current_quj)
{
	if (qso->call[0] == '\0') {
		copy_str(status_msg, status_sz, i18n(MSG_LOGG_NEED_CALL));
		*active_field = FLD_CALL;
		*field_cursor_pos = 0;
		return;
	}

	to_upper_str(qso->call);
	to_upper_str(qso->mode);
	to_upper_str(qso->gridsquare);

	if (qso->dxcc[0] == '\0') {
		lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
	}

	format_date_yyyy_mm_dd(qso->date, qso->date, sizeof(qso->date));
	format_time_hh_mm(qso->time_utc, qso->time_utc, sizeof(qso->time_utc));

	if (qso->freq[0] != '\0') {
		char norm_freq[32];
		parse_and_normalize_freq(qso->freq, norm_freq, sizeof(norm_freq));
		if (norm_freq[0] != '\0') {
			copy_str(qso->freq, sizeof(qso->freq), norm_freq);
		}
		char calc_band[16] = "";
		resolve_band_from_freq(qso->freq, calc_band, sizeof(calc_band));
		if (calc_band[0] != '\0') {
			copy_str(qso->band, sizeof(qso->band), calc_band);
		}
	}
	if (qso->band[0] == '\0') {
		copy_str(qso->band, sizeof(qso->band), "20 m");
	} else if (find_band_index(qso->band) >= 0) {
		copy_str(qso->band, sizeof(qso->band), BAND_OPTIONS[find_band_index(qso->band)]);
	}

	if (qso->mode[0] == '\0') {
		copy_str(qso->mode, sizeof(qso->mode), "SSB");
	}

	/* Avstånd (ADIF: DISTANCE) i hela kilometer */
	int contest_on = 0;
	ContestState cs;
	contest_state_init(&cs);
	if (db_is_open()) {
		contest_on = contest_state_load_from_db(&cs, log_list);
	}

	int d_val = -1;
	if (contest_on) {
		/* current_qrb kan vara räknat mot hemmalokatorn; använd tävlingslokatorn. */
		if (qso->distance[0] != '\0' && isdigit((unsigned char)qso->distance[0])) {
			d_val = (int)atol(qso->distance);
		}
		if (st != NULL) {
			StationSettings tmp_st = *st;
			const char *cgrid = contest_effective_grid(&cs, st);
			if (cgrid != NULL) {
				copy_str(tmp_st.gridsquare, sizeof(tmp_st.gridsquare), cgrid);
			}
			char temp_qrb[32];
			compute_qrb_str(&tmp_st, qso, temp_qrb, sizeof(temp_qrb));
			if (temp_qrb[0] != '\0' && strcmp(temp_qrb, "-") != 0) {
				d_val = (int)atol(temp_qrb);
			}
		}
	} else {
		if (current_qrb != NULL && current_qrb[0] != '\0' &&
		    strcmp(current_qrb, "-") != 0) {
			d_val = (int)atol(current_qrb);
		}
		if (d_val < 0 && qso->distance[0] != '\0' &&
		    isdigit((unsigned char)qso->distance[0])) {
			d_val = (int)atol(qso->distance);
		}
		if (d_val < 0) {
			char temp_qrb[32];
			compute_qrb_str(st, qso, temp_qrb, sizeof(temp_qrb));
			if (temp_qrb[0] != '\0' && strcmp(temp_qrb, "-") != 0) {
				d_val = (int)atol(temp_qrb);
			}
		}
	}
	if (d_val >= 0) {
		snprintf(qso->distance, sizeof(qso->distance), "%d", d_val);
	} else {
		qso->distance[0] = '\0';
	}

	if (*editing_index < 0) {
		persist_qso_radio_settings(qso, st);
	}

	if (*editing_index >= 0 && (size_t)(*editing_index) < log_list->count) {
		int idx = *editing_index;
		QSO prev = log_list->items[idx];
		qso->id = prev.id;
		qso->handled = 0;
		if (qso->operator_call[0] == '\0') {
			const char *fallback_op = qso_effective_operator(&prev, st);
			copy_upper_str(qso->operator_call, sizeof(qso->operator_call),
				       fallback_op[0] ? fallback_op : station_effective_operator(st));
		} else {
			to_upper_str(qso->operator_call);
		}
		log_list->items[idx] = *qso;
		invalidate_log_stats_cache();
		int ok = 0;
		if (db_is_open()) {
			if (qso->sync_uuid[0] == '\0') {
				db_generate_uuid_hex(qso->sync_uuid, sizeof(qso->sync_uuid));
				log_list->items[idx] = *qso;
			}
			ok = (db_update_qso(qso) == 0);
			if (ok && qso->sync_uuid[0] != '\0') {
				QSO fresh;
				if (db_find_qso_by_uuid(qso->sync_uuid, &fresh) == 1) {
					log_list->items[idx] = fresh;
					net_sync_broadcast_upsert(&fresh);
				}
			}
		} else {
			ok = (save_all_qsos_adif(get_log_adif_fallback_path(), log_list, st) == 0);
		}
		if (ok) {
			if (!contest_on) {
				local_spot_forget_call(qso->call, qso->band);
			}
			snprintf(status_msg, status_sz, i18n(MSG_LOGG_UPDATED_QSO),
				 tui_qso_row_number(log_list, idx), qso->call);
			reset_qso_form(qso, st, time_frozen, active_field, field_cursor_pos, editing_index, last_lookup_call, current_qrb, current_quj);
		} else {
			log_list->items[idx] = prev;
			invalidate_log_stats_cache();
			copy_str(status_msg, status_sz, i18n(MSG_LOGG_SAVE_EDIT_ERR));
		}
	} else {
		if (qso->operator_call[0] == '\0') {
			copy_upper_str(qso->operator_call, sizeof(qso->operator_call),
				       station_effective_operator(st));
		} else {
			to_upper_str(qso->operator_call);
		}
		int ok = 0;
		if (db_is_open()) {
			ok = (db_insert_qso(qso) == 0);
			if (ok) {
				net_sync_broadcast_upsert(qso);
			}
		} else {
			ok = (append_qso_adif(get_log_adif_fallback_path(), qso, st) == 0);
		}
		if (ok) {
			char logged_call[32];
			char logged_band[16];

			copy_str(logged_call, sizeof(logged_call), qso->call);
			copy_str(logged_band, sizeof(logged_band), qso->band);
			if (!qso_list_push(log_list, qso)) {
				copy_str(status_msg, status_sz, i18n(MSG_LOGG_SAVE_NEW_ERR));
				return;
			}
			snprintf(status_msg, status_sz, i18n(MSG_LOGG_LOGGED_QSO),
				 qso->call, qso->band, qso->mode);
			reset_qso_form(qso, st, time_frozen, active_field, field_cursor_pos, editing_index, last_lookup_call, current_qrb, current_quj);
			if (!contest_on)
				local_spot_forget_call(logged_call, logged_band);
		} else {
			copy_str(status_msg, status_sz, i18n(MSG_LOGG_SAVE_NEW_ERR));
		}
	}
}
