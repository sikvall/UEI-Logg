/**
 * @file settings_exchange.c
 * @brief Loggutbyte: tömning, ADIF-import, ADIF/CSV/Cabrillo-export och QRZ-loggsynk.
 */

#include "settings.h"
#include "i18n.h"
#include "db.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "qrz.h"
#include "tui.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/**
 * @brief Rensa hela loggboken i minnet och på disk.
 *        När databasen är stängd skrivs ADIF-reservfilen, aldrig .sq3.
 * @param log_list Logglistan.
 * @param st Stationsinställningar.
 * @return 0 vid framgång, -1 vid fel.
 */
int clear_log_book(QSOList *log_list, const StationSettings *st)
{
	(void)st;
	if (db_is_open()) {
		if (db_clear_all_qsos() != 0) {
			return -1;
		}
	} else {
		FILE *fp = fopen(get_log_adif_fallback_path(), "w");
		if (fp == NULL) return -1;
		write_adif_header(fp);
		if (fclose(fp) != 0) return -1;
	}
	if (log_list != NULL) {
		log_list->count = 0;
	}
	invalidate_log_stats_cache();
	return 0;
}

/**
 * @brief Slutbehandlar ett importerat QSO:
 * Normaliserar versaler, datum, tid, frekvens, band, standard-RST, DXCC och beräknar QRB.
 * Sätter handled = 0 (importerade rader markeras alltid som nya).
 * @param current Det importerade QSO:t.
 * @param st Stationsinställningar.
 */
void finalize_imported_qso(QSO *current, const StationSettings *st)
{
	to_upper_str(current->call);
	to_upper_str(current->gridsquare);

	/* Formatera datum och tid */
	if (current->date[0] != '\0') {
		format_date_yyyy_mm_dd(current->date, current->date, sizeof(current->date));
	}
	if (current->time_utc[0] != '\0') {
		format_time_hh_mm(current->time_utc, current->time_utc, sizeof(current->time_utc));
	}

	/* Frekvens och band */
	if (current->freq[0] != '\0') {
		char norm_freq[32];
		parse_and_normalize_freq_adif(current->freq, norm_freq, sizeof(norm_freq));
		if (norm_freq[0] != '\0') {
			copy_str(current->freq, sizeof(current->freq), norm_freq);
		}
	}
	if (current->band[0] != '\0') {
		format_band_display(current->band, current->band, sizeof(current->band));
	} else if (current->freq[0] != '\0') {
		resolve_band_from_freq(current->freq, current->band, sizeof(current->band));
	}
	if (current->freq[0] == '\0' && current->band[0] != '\0') {
		int bidx = find_band_index(current->band);
		if (bidx >= 0) {
			copy_str(current->freq, sizeof(current->freq), BAND_DEFAULT_FREQ[bidx]);
		}
	}

	/* Trafiksätt */
	if (current->mode[0] == '\0') {
		copy_str(current->mode, sizeof(current->mode), "SSB");
	}
	to_upper_str(current->mode);

	/* DXCC */
	if (current->dxcc[0] == '\0' && current->call[0] != '\0') {
		lookup_dxcc(current->call, current->dxcc, sizeof(current->dxcc));
	}

	/* Avstånd (QRB i hela kilometer) */
	if (current->distance[0] == '\0' && st != NULL) {
		char calc_qrb[32];
		compute_qrb_str(st, current, calc_qrb, sizeof(calc_qrb));
		if (calc_qrb[0] != '\0' && strcmp(calc_qrb, "-") != 0) {
			int d_val = (int)atol(calc_qrb);
			if (d_val > 0) {
				snprintf(current->distance, sizeof(current->distance), "%d", d_val);
			}
		}
	} else if (current->distance[0] != '\0') {
		int d_val = (int)atol(current->distance);
		if (d_val > 0) {
			snprintf(current->distance, sizeof(current->distance), "%d", d_val);
		}
	}

	/* Operatör: om ADIF saknar <OPERATOR> används stationens anropssignal */
	if (current->operator_call[0] == '\0' && st != NULL && st->call[0] != '\0') {
		copy_upper_str(current->operator_call, sizeof(current->operator_call), st->call);
		trim_str(current->operator_call);
	} else if (current->operator_call[0] != '\0') {
		to_upper_str(current->operator_call);
		trim_str(current->operator_call);
	}

	/* Rader som importeras markeras alltid som nya (handled = 0) */
	current->handled = 0;
}

/**
 * @brief Importerar och slår samman ADIF-poster från en minnesbuffert till aktuell logg.
 * Sorterar listan kronologiskt och sparar till databasen.
 * @param content Pekare till minnesbuffert innehållande ADIF-data.
 * @param content_len Storlek på bufferten.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @param mark_as_handled 1 om de importerade QSO:na ska markeras som hanterade (handled=1), 0 för nya.
 * @param progress_title Titel för förloppsrutan (eller NULL för tyst läge utan UI-uppritning).
 * @return Antal importerade poster, eller -1 vid fel.
 */
static void import_time_digits(const char *in, char *out, size_t out_sz)
{
	size_t j = 0;

	if (out == NULL || out_sz == 0) return;
	out[0] = '\0';
	for (const char *p = in ? in : ""; *p != '\0' && j + 1 < out_sz; ++p) {
		if (isdigit((unsigned char)*p)) {
			out[j++] = *p;
			if (j >= 6) break;
		}
	}
	out[j] = '\0';
}

/**
 * @brief 1 om två TIME_ON-värden identifierar samma QSO.
 * Om båda har sekunder jämförs HHMMSS, annars bara minuten.
 */
static int import_times_same_qso(const char *a, const char *b)
{
	char da[8], db[8];
	char na[16], nb[16];

	import_time_digits(a, da, sizeof(da));
	import_time_digits(b, db, sizeof(db));
	if (strlen(da) >= 6 && strlen(db) >= 6) {
		return strncmp(da, db, 6) == 0;
	}
	normalize_time_adif(a, na, sizeof(na));
	normalize_time_adif(b, nb, sizeof(nb));
	return strcmp(na, nb) == 0;
}

static void backfill_qrz_logid_if_missing(QSOList *list, const QSO *incoming,
					  const char *incoming_time,
					  char (*orig_times)[16], int *backfilled_out)
{
	if (!list || !incoming || incoming->qrz_logid[0] == '\0') return;
	for (size_t i = 0; i < list->count; ++i) {
		QSO *ex = &list->items[i];
		const char *ex_t = (orig_times && orig_times[i][0] != '\0') ?
				   orig_times[i] : ex->time_utc;
		const char *in_t = (incoming_time && incoming_time[0] != '\0') ?
				   incoming_time : incoming->time_utc;
		if (ex->qrz_logid[0] != '\0') continue;
		if (strcasecmp(ex->call, incoming->call) == 0 &&
		    strcmp(ex->date, incoming->date) == 0 &&
		    import_times_same_qso(ex_t, in_t) &&
		    strcasecmp(ex->band, incoming->band) == 0) {
			copy_str(ex->qrz_logid, sizeof(ex->qrz_logid), incoming->qrz_logid);
			if (backfilled_out) *backfilled_out = 1;
			break;
		}
	}
}

static uint32_t import_qso_hash(const QSO *q)
{
	char norm_t[16];
	normalize_time_adif(q->time_utc, norm_t, sizeof(norm_t));

	uint32_t h = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)q->call; *p; ++p) {
		h ^= (uint32_t)toupper(*p); h *= 16777619u;
	}
	h ^= 0xFFu; h *= 16777619u;
	for (const unsigned char *p = (const unsigned char *)q->date; *p; ++p) {
		h ^= *p; h *= 16777619u;
	}
	h ^= 0xFFu; h *= 16777619u;
	for (const unsigned char *p = (const unsigned char *)norm_t; *p; ++p) {
		h ^= *p; h *= 16777619u;
	}
	return h;
}

typedef struct {
	size_t *buckets;
	size_t mask;
	size_t count;
} ImportHash;

static int import_hash_init(ImportHash *ih, size_t expected)
{
	size_t cap = 64;
	while (cap < expected * 2 + 16) cap <<= 1;
	ih->buckets = (size_t *)malloc(cap * sizeof(size_t));
	if (!ih->buckets) {
		ih->mask = 0;
		ih->count = 0;
		return 0;
	}
	for (size_t i = 0; i < cap; ++i) ih->buckets[i] = (size_t)-1;
	ih->mask = cap - 1;
	ih->count = 0;
	return 1;
}

static void import_hash_insert(ImportHash *ih, const QSOList *list, size_t idx)
{
	if (!ih->buckets) return;
	if ((ih->count + 1) * 2 > ih->mask + 1) {
		size_t ncap = (ih->mask + 1) * 2;
		size_t *nb = (size_t *)malloc(ncap * sizeof(size_t));
		if (!nb) {
			free(ih->buckets);
			ih->buckets = NULL;
			ih->mask = 0;
			ih->count = 0;
			return;
		}
		for (size_t i = 0; i < ncap; ++i) nb[i] = (size_t)-1;
		size_t nmask = ncap - 1;
		for (size_t i = 0; i <= ih->mask; ++i) {
			if (ih->buckets[i] != (size_t)-1) {
				size_t pos = (size_t)import_qso_hash(&list->items[ih->buckets[i]]) & nmask;
				while (nb[pos] != (size_t)-1) pos = (pos + 1) & nmask;
				nb[pos] = ih->buckets[i];
			}
		}
		free(ih->buckets);
		ih->buckets = nb;
		ih->mask = nmask;
	}
	size_t pos = (size_t)import_qso_hash(&list->items[idx]) & ih->mask;
	while (ih->buckets[pos] != (size_t)-1) pos = (pos + 1) & ih->mask;
	ih->buckets[pos] = idx;
	ih->count++;
}

static int import_hash_find_dup_and_backfill(const ImportHash *ih, QSOList *list,
					     const QSO *incoming, const char *incoming_time,
					     char (*orig_times)[16], int *backfilled_out)
{
	const char *in_src = (incoming_time && incoming_time[0] != '\0') ?
			     incoming_time : incoming->time_utc;

	if (!ih->buckets) {
		for (size_t i = 0; i < list->count; ++i) {
			const QSO *ex = &list->items[i];
			const char *ex_t = (orig_times && orig_times[i][0] != '\0') ?
					   orig_times[i] : ex->time_utc;
			int band_match = (ex->band[0] == '\0' || incoming->band[0] == '\0' ||
					  strcasecmp(ex->band, incoming->band) == 0 ||
					  (ex->freq[0] != '\0' && incoming->freq[0] != '\0' &&
					   strcmp(ex->freq, incoming->freq) == 0));
			if (strcasecmp(ex->call, incoming->call) == 0 &&
			    strcmp(ex->date, incoming->date) == 0 &&
			    import_times_same_qso(ex_t, in_src) &&
			    band_match) {
				backfill_qrz_logid_if_missing(list, incoming, incoming_time,
							      orig_times, backfilled_out);
				return 1;
			}
		}
		return 0;
	}

	size_t pos = (size_t)import_qso_hash(incoming) & ih->mask;
	while (ih->buckets[pos] != (size_t)-1) {
		size_t idx = ih->buckets[pos];
		QSO *ex = &list->items[idx];
		const char *ex_t = (orig_times && orig_times[idx][0] != '\0') ?
				   orig_times[idx] : ex->time_utc;
		int band_match = (ex->band[0] == '\0' || incoming->band[0] == '\0' ||
				  strcasecmp(ex->band, incoming->band) == 0 ||
				  (ex->freq[0] != '\0' && incoming->freq[0] != '\0' &&
				   strcmp(ex->freq, incoming->freq) == 0));
		if (strcasecmp(ex->call, incoming->call) == 0 &&
		    strcmp(ex->date, incoming->date) == 0 &&
		    import_times_same_qso(ex_t, in_src) &&
		    band_match) {
			if (ex->qrz_logid[0] == '\0' && incoming->qrz_logid[0] != '\0') {
				copy_str(ex->qrz_logid, sizeof(ex->qrz_logid), incoming->qrz_logid);
				if (backfilled_out) *backfilled_out = 1;
			}
			return 1;
		}
		pos = (pos + 1) & ih->mask;
	}
	return 0;
}

/**
 * @brief Importerar ADIF-poster ur en minnesbuffer till logglistan med O(N+M) dubblettkontroll och QRZ LOGID-backfill.
 * @return Antal nyimporterade poster, eller -1 vid fel.
 */
int import_qsos_from_memory(const char *content, size_t content_len, QSOList *list,
			    const StationSettings *st, int mark_as_handled,
			    const char *progress_title)
{
	if (content == NULL || list == NULL) return -1;
	if (content_len == 0) return 0;

	char *unescaped_copy = NULL;
	if (strchr(content, '<') == NULL && strstr(content, "&lt;") != NULL) {
		unescaped_copy = strdup(content);
		if (unescaped_copy != NULL) {
			xml_unescape_str(unescaped_copy);
			content = unescaped_copy;
			content_len = strlen(unescaped_copy);
		}
	}

	/* Hoppa bara över <EOH> om den kommer före första <EOR>. */
	const char *p = content;
	const char *cursor = content;
	while ((cursor = strchr(cursor, '<')) != NULL) {
		if (strncasecmp(cursor, "<EOR>", 5) == 0) {
			break;
		}
		if (strncasecmp(cursor, "<EOH>", 5) == 0) {
			p = cursor + 5;
			break;
		}
		cursor++;
	}

	QSO *snap_items = NULL;
	size_t snap_count = list->count;
	if (snap_count > 0) {
		snap_items = (QSO *)malloc(snap_count * sizeof(QSO));
		if (snap_items == NULL) {
			if (unescaped_copy != NULL) free(unescaped_copy);
			return -1;
		}
		memcpy(snap_items, list->items, snap_count * sizeof(QSO));
	}

	size_t orig_cap = list->count + 64;
	char (*orig_times)[16] = (char (*)[16])calloc(orig_cap, sizeof(*orig_times));
	if (orig_times == NULL) {
		free(snap_items);
		if (unescaped_copy != NULL) free(unescaped_copy);
		return -1;
	}
	for (size_t i = 0; i < list->count; ++i) {
		copy_str(orig_times[i], sizeof(orig_times[i]), list->items[i].time_utc);
	}

	ImportHash ih = { NULL, 0, 0 };
	import_hash_init(&ih, list->count + 64);
	for (size_t i = 0; i < list->count; ++i) {
		import_hash_insert(&ih, list, i);
	}
	int any_backfilled = 0;
	int64_t *backfill_ids = NULL;
	size_t backfill_n = 0;
	size_t backfill_cap = 0;

	int imported_count = 0;
	int import_failed = 0;
	QSO current;
	char rec_time_on[32] = "";
	memset(&current, 0, sizeof(current));

	int lines_processed = 0;
	const char *line_scan = content;
	time_t last_status_update = 0;

	while ((p = strchr(p, '<')) != NULL) {
		while (line_scan < p) {
			if (*line_scan == '\n') lines_processed++;
			line_scan++;
		}

		time_t now = time(NULL);
		if (progress_title != NULL && now != last_status_update) {
			last_status_update = now;
			int percent = (content_len > 0) ? (int)(((size_t)(p - content) * 100) / content_len) : 0;
			if (percent > 100) percent = 100;
			char stat_str[64];
			snprintf(stat_str, sizeof(stat_str), i18n(MSG_EXCH_PROCESSED_PCT), lines_processed, percent);
			draw_progress_modal(progress_title, stat_str);
		}

		const char *end_tag = strchr(p, '>');
		if (end_tag == NULL) break;

		char tag_buf[64];
		size_t tag_len = (size_t)(end_tag - (p + 1));
		if (tag_len >= sizeof(tag_buf)) tag_len = sizeof(tag_buf) - 1;
		memcpy(tag_buf, p + 1, tag_len);
		tag_buf[tag_len] = '\0';

		if (strcasecmp(tag_buf, "EOR") == 0) {
			if (current.call[0] != '\0') {
				finalize_imported_qso(&current, st);
				if (mark_as_handled) {
					current.handled = 1;
				}
				if (!import_hash_find_dup_and_backfill(&ih, list, &current,
								      rec_time_on, orig_times,
								      &any_backfilled)) {
					if (list->count >= orig_cap) {
						size_t ncap = orig_cap * 2;
						char (*nt)[16] = (char (*)[16])realloc(orig_times,
										      ncap * sizeof(*orig_times));
						if (nt == NULL) {
							import_failed = 1;
							break;
						}
						orig_times = nt;
						orig_cap = ncap;
					}
					if (!qso_list_push(list, &current)) {
						import_failed = 1;
						break;
					}
					copy_str(orig_times[list->count - 1],
						 sizeof(orig_times[0]),
						 rec_time_on[0] ? rec_time_on : current.time_utc);
					import_hash_insert(&ih, list, list->count - 1);
					imported_count++;
				} else if (any_backfilled) {
					for (size_t bi = 0; bi < list->count; ++bi) {
						if (list->items[bi].id <= 0) continue;
						if (snap_items != NULL && bi < snap_count &&
						    strcmp(list->items[bi].qrz_logid,
							   snap_items[bi].qrz_logid) == 0) {
							continue;
						}
						if (list->items[bi].qrz_logid[0] == '\0') continue;
						int seen = 0;
						for (size_t k = 0; k < backfill_n; ++k) {
							if (backfill_ids[k] == list->items[bi].id) {
								seen = 1;
								break;
							}
						}
						if (seen) continue;
						if (backfill_n >= backfill_cap) {
							size_t ncap = (backfill_cap == 0) ? 8 : backfill_cap * 2;
							int64_t *nb = (int64_t *)realloc(backfill_ids,
											 ncap * sizeof(int64_t));
							if (nb == NULL) break;
							backfill_ids = nb;
							backfill_cap = ncap;
						}
						backfill_ids[backfill_n++] = list->items[bi].id;
					}
				}
			}
			memset(&current, 0, sizeof(current));
			rec_time_on[0] = '\0';
			p = end_tag + 1;
			continue;
		}

		char *colon = strchr(tag_buf, ':');
		if (colon != NULL) {
			*colon = '\0';
			int val_len = atoi(colon + 1);
			if (val_len < 0) val_len = 0;
			const char *val_start = end_tag + 1;

			char val_buf[512];
			size_t consumed = adif_extract_field_value(val_start, val_len, val_buf, sizeof(val_buf));

			if (strcasecmp(tag_buf, "TIME_ON") == 0) {
				copy_str(rec_time_on, sizeof(rec_time_on), val_buf);
			}
			assign_adif_field(&current, tag_buf, val_buf);
			p = val_start + consumed;
		} else {
			p = end_tag + 1;
		}
	}

	if (!import_failed && current.call[0] != '\0') {
		finalize_imported_qso(&current, st);
		if (mark_as_handled) {
			current.handled = 1;
		}
		if (!import_hash_find_dup_and_backfill(&ih, list, &current, rec_time_on,
						      orig_times, &any_backfilled)) {
			if (list->count >= orig_cap) {
				size_t ncap = orig_cap * 2;
				char (*nt)[16] = (char (*)[16])realloc(orig_times,
								      ncap * sizeof(*orig_times));
				if (nt == NULL) {
					import_failed = 1;
				} else {
					orig_times = nt;
					orig_cap = ncap;
				}
			}
			if (!import_failed && !qso_list_push(list, &current)) {
				import_failed = 1;
			} else if (!import_failed) {
				copy_str(orig_times[list->count - 1], sizeof(orig_times[0]),
					 rec_time_on[0] ? rec_time_on : current.time_utc);
				import_hash_insert(&ih, list, list->count - 1);
				imported_count++;
			}
		}
	}
	free(ih.buckets);
	free(orig_times);

	if (import_failed) {
		if (snap_items != NULL) {
			memcpy(list->items, snap_items, snap_count * sizeof(QSO));
		}
		list->count = snap_count;
		free(snap_items);
		free(backfill_ids);
		if (unescaped_copy != NULL) free(unescaped_copy);
		return -1;
	}

	if (any_backfilled && imported_count == 0 && db_is_open()) {
		int in_tx = (db_begin_transaction() == 0);
		for (size_t n = 0; n < backfill_n; ++n) {
			for (size_t i = 0; i < list->count; ++i) {
				if (list->items[i].id == backfill_ids[n]) {
					db_set_qrz_logid(list->items[i].id, list->items[i].qrz_logid);
					break;
				}
			}
		}
		if (in_tx) {
			if (db_commit_transaction() != 0) db_rollback_transaction();
		}
	}
	free(backfill_ids);

	if (progress_title != NULL && stdscr != NULL && !isendwin()) {
		while (line_scan < content + content_len) {
			if (*line_scan == '\n') lines_processed++;
			line_scan++;
		}
		char stat_str[64];
		snprintf(stat_str, sizeof(stat_str), i18n(MSG_EXCH_PROCESSED_100), lines_processed);
		draw_progress_modal(progress_title, stat_str);
	}

	if (imported_count > 0) {
		qsort(list->items, list->count, sizeof(QSO), cmp_qso_chronological);
		if (db_is_open()) {
			if (db_replace_all_qsos(list->items, list->count) < 0) {
				if (snap_items != NULL) {
					memcpy(list->items, snap_items, snap_count * sizeof(QSO));
				}
				list->count = snap_count;
				free(snap_items);
				if (unescaped_copy != NULL) {
					free(unescaped_copy);
				}
				return -1;
			}
		} else if (save_all_qsos_adif(get_log_adif_fallback_path(), list, st) != 0) {
			if (snap_items != NULL) {
				memcpy(list->items, snap_items, snap_count * sizeof(QSO));
			}
			list->count = snap_count;
			free(snap_items);
			if (unescaped_copy != NULL) {
				free(unescaped_copy);
			}
			return -1;
		}
	}

	free(snap_items);
	if (unescaped_copy != NULL) {
		free(unescaped_copy);
	}

	return imported_count;
}

/**
 * @brief Importerar och slår samman ADIF-poster från en extern fil till aktuell logg.
 * Sorterar listan kronologiskt och sparar till qsolog.adi.
 * @param filename Sökvägen till ADIF-filen som ska importeras.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @return Antal importerade poster, eller -1 vid filfel.
 */
int import_qsos_from_adif(const char *filename, QSOList *list, const StationSettings *st)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	FILE *fp = fopen(filename, "r");
	if (fp == NULL) return -1;

	fseek(fp, 0, SEEK_END);
	long fsize = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (fsize < 0) {
		fclose(fp);
		return -1;
	}
	if (fsize == 0) {
		fclose(fp);
		return 0;
	}

	char *content = malloc((size_t)fsize + 1);
	if (content == NULL) {
		fclose(fp);
		return -1;
	}
	size_t read_bytes = fread(content, 1, (size_t)fsize, fp);
	content[read_bytes] = '\0';
	fclose(fp);

	int res = import_qsos_from_memory(content, read_bytes, list, st, 0, i18n(MSG_EXCH_ADIF_IMPORT_TITLE));
	free(content);
	return res;
}

/**
 * @brief Exporterar QSO till en extern ADIF-fil.
 * export_mode:
 *   EXPORT_MODE_ALL (0)      = alla QSO i listan
 *   EXPORT_MODE_MARKED (1)   = endast markerade poster (marked == 1)
 *   EXPORT_MODE_ONLY_NEW (2) = endast nya poster (handled == 0)
 * Rader som exporteras markeras som hanterade (handled = 1).
 * @param filename Sökvägen till målfilen.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @param export_mode Exportläge.
 * @return Antal exporterade poster, eller -1 vid fel.
 */
int export_qsos_adif(const char *filename, QSOList *list, const StationSettings *st, int export_mode)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	FILE *fp = fopen(filename, "w");
	if (fp == NULL) return -1;

	write_adif_header(fp);

	int count = 0;
	for (size_t i = 0; i < list->count; ++i) {
		int should_export = 0;
		if (export_mode == EXPORT_MODE_MARKED) {
			should_export = list->items[i].marked;
		} else if (export_mode == EXPORT_MODE_ONLY_NEW) {
			should_export = (list->items[i].handled == 0);
		} else {
			should_export = 1;
		}

		if (should_export) {
			write_qso_record_adif(fp, &list->items[i], st);
			count++;
		}
	}

	int write_err = ferror(fp);
	if (fclose(fp) != 0 || write_err) {
		return -1;
	}

	/* Markera rader som hanterade inom en enda SQLite-transaktion */
	int in_tx = (db_is_open() && db_begin_transaction() == 0);
	for (size_t i = 0; i < list->count; ++i) {
		int should_export = 0;
		if (export_mode == EXPORT_MODE_MARKED) {
			should_export = list->items[i].marked;
		} else if (export_mode == EXPORT_MODE_ONLY_NEW) {
			should_export = (list->items[i].handled == 0);
		} else {
			should_export = 1;
		}
		if (should_export && list->items[i].handled == 0) {
			list->items[i].handled = 1;
			if (db_is_open() && list->items[i].id > 0) {
				db_set_handled(list->items[i].id, 1);
			}
		}
	}
	if (in_tx) {
		if (db_commit_transaction() != 0) db_rollback_transaction();
	}

	/* Spara loggen om databas inte är öppen (fallback till ADIF) */
	if (count > 0 && !db_is_open()) {
		save_all_qsos_adif(get_log_adif_fallback_path(), list, st);
	}

	return count;
}

/**
 * @brief Skriver en RFC 4180-citerad CSV-cell till filströmmen.
 */
static void write_csv_cell(FILE *fp, const char *val, int is_first)
{
	if (!is_first) {
		fputc(',', fp);
	}
	if (val == NULL || val[0] == '\0') {
		return;
	}
	fputc('"', fp);
	for (const char *p = val; *p != '\0'; ++p) {
		if (*p == '"') {
			fputc('"', fp);
			fputc('"', fp);
		} else {
			fputc(*p, fp);
		}
	}
	fputc('"', fp);
}

/**
 * @brief Exporterar QSO till en extern CSV-fil (Excel, Google Docs, LibreOffice).
 * Skriver UTF-8 BOM för korrekt å, ä, ö-visning i kalkylprogram och fältnamn på första raden.
 * @param filename Sökvägen till målfilen.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @param export_mode Exportläge (EXPORT_MODE_ALL, EXPORT_MODE_MARKED, EXPORT_MODE_ONLY_NEW).
 * @return Antal exporterade poster, eller -1 vid fel.
 */
int export_qsos_csv(const char *filename, QSOList *list, const StationSettings *st, int export_mode)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	FILE *fp = fopen(filename, "w");
	if (fp == NULL) return -1;

	/* Skriv UTF-8 BOM (\xEF\xBB\xBF) så att Excel, Google Docs och LibreOffice automatiskt läser UTF-8 */
	fputs("\xEF\xBB\xBF", fp);

	/* Första raden: Fältnamnen i samma ordning som de visas i loggraderna */
	fputs(i18n(MSG_EXCH_CSV_HEADER), fp);

	int count = 0;
	for (size_t i = 0; i < list->count; ++i) {
		QSO *item = &list->items[i];
		int should_export = 0;
		if (export_mode == EXPORT_MODE_MARKED) {
			should_export = item->marked;
		} else if (export_mode == EXPORT_MODE_ONLY_NEW) {
			should_export = (item->handled == 0);
		} else {
			should_export = 1;
		}

		if (!should_export) {
			continue;
		}

		count++;

		/* 1. # (Radnummer / QSO-nummer) */
		fprintf(fp, "%d", count);

		/* 2. Datum */
		char d_buf[32] = "";
		format_date_yyyy_mm_dd(item->date, d_buf, sizeof(d_buf));
		write_csv_cell(fp, d_buf, 0);

		/* 3. Tid */
		char t_buf[32] = "";
		format_time_hh_mm(item->time_utc, t_buf, sizeof(t_buf));
		write_csv_cell(fp, t_buf, 0);

		/* 4. Signal */
		write_csv_cell(fp, item->call, 0);

		/* 5. Frekvens */
		write_csv_cell(fp, item->freq, 0);

		/* 6. Band */
		write_csv_cell(fp, item->band, 0);

		/* 7. Mode */
		write_csv_cell(fp, item->mode, 0);

		/* 8. RST */
		char rst_buf[32] = "";
		format_rst_combined(item->rst_sent, item->rst_rcvd, rst_buf, sizeof(rst_buf));
		write_csv_cell(fp, rst_buf, 0);

		/* 9. Namn */
		write_csv_cell(fp, item->name, 0);

		/* 10. QTH */
		write_csv_cell(fp, item->qth, 0);

		/* 11. QRB */
		if (item->distance[0] == '\0' || strcmp(item->distance, "-") == 0) {
			update_qso_qrb(st, item);
		}
		char qrb_buf[32] = "";
		format_qrb_display(item, qrb_buf, sizeof(qrb_buf));
		write_csv_cell(fp, qrb_buf, 0);

		/* 12. QUJ */
		char quj_buf[32] = "";
		format_quj_display(st, item, quj_buf, sizeof(quj_buf));
		write_csv_cell(fp, quj_buf, 0);

		/* 13. Lokator */
		write_csv_cell(fp, item->gridsquare, 0);

		/* 14. DXCC */
		write_csv_cell(fp, item->dxcc, 0);

		/* 15. Notering */
		write_csv_cell(fp, item->comment, 0);

		/* 16. Operatör */
		const char *op_str = qso_effective_operator(item, st);
		write_csv_cell(fp, op_str, 0);

		fputs("\r\n", fp);
	}

	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) return -1;
	return count;
}

/**
 * @brief Bygger standardiserat filnamn för export:
 * <stationssignal>_<YYMMDD>_<HHMMSS>[_nya].adi
 * @param out Buffer för filnamnet.
 * @param out_sz Storlek på målbuffer.
 * @param st Stationsinställningar.
 * @param only_new 1 om endast nya rader exporteras (lägger till "_nya" före filändelsen).
 */
void build_default_export_filename_with_ext(char *out, size_t out_sz,
						   const StationSettings *st, int only_new,
						   const char *ext)
{
	if (out == NULL || out_sz == 0) return;

	char clean_call[32];
	if (st != NULL && st->call[0] != '\0') {
		copy_str(clean_call, sizeof(clean_call), st->call);
	} else {
		copy_str(clean_call, sizeof(clean_call), "QSOLOG");
	}
	to_upper_str(clean_call);
	trim_str(clean_call);
	if (clean_call[0] == '\0') {
		copy_str(clean_call, sizeof(clean_call), "QSOLOG");
	}

	for (char *c = clean_call; *c; ++c) {
		if (!isalnum((unsigned char)*c) && *c != '-') {
			*c = '-';
		}
	}

	time_t now = time(NULL);
	struct tm exp_tm;
	memset(&exp_tm, 0, sizeof(exp_tm));
	long offset_sec = 0;
	if (st != NULL && parse_tz_offset_seconds(st->timezone, &offset_sec)) {
		time_t adj = now + offset_sec;
		if (!gmtime_r(&adj, &exp_tm)) {
			gmtime_r(&now, &exp_tm);
		}
	} else {
		if (!localtime_r(&now, &exp_tm)) {
			gmtime_r(&now, &exp_tm);
		}
	}

	char dt_buf[32];
	strftime(dt_buf, sizeof(dt_buf), "%y%m%d_%H%M%S", &exp_tm);

	snprintf(out, out_sz, "%s_%s%s.%s", clean_call, dt_buf, only_new ? i18n(MSG_EXP_NEW_SUFFIX) : "", ext);
}

/**
 * @brief Bygger standardiserat filnamn för CSV-export: <signal>_<YYMMDD>_<HHMMSS>[_nya].csv.
 */
void build_default_export_csv_filename(char *out, size_t out_sz, const StationSettings *st, int only_new)
{
	build_default_export_filename_with_ext(out, out_sz, st, only_new, "csv");
}

/**
 * @brief Initierar CabrilloMeta med stationsdata från StationSettings samt ev. sparad contest_meta.
 */
void cabrillo_meta_init_defaults(CabrilloMeta *meta, const StationSettings *st)
{
	if (meta == NULL) return;
	memset(meta, 0, sizeof(*meta));

	copy_str(meta->contest, sizeof(meta->contest), "SAC-SSB");
	if (st != NULL) {
		copy_str(meta->callsign, sizeof(meta->callsign), st->call);
		to_upper_str(meta->callsign);
		copy_str(meta->name, sizeof(meta->name), st->name);
		copy_str(meta->address_city, sizeof(meta->address_city), st->qth);
		copy_str(meta->grid_locator, sizeof(meta->grid_locator), st->gridsquare);
		to_upper_str(meta->grid_locator);
		copy_str(meta->email, sizeof(meta->email), st->email);
		copy_upper_str(meta->club, sizeof(meta->club), st->club);
		copy_str(meta->operators, sizeof(meta->operators), meta->callsign);
	}

	copy_str(meta->cat_operator, sizeof(meta->cat_operator), "SINGLE-OP");
	copy_str(meta->cat_band, sizeof(meta->cat_band), "ALL");
	copy_str(meta->cat_power, sizeof(meta->cat_power), "LOW");
	copy_str(meta->cat_mode, sizeof(meta->cat_mode),
		 (st && st->last_mode[0] && strcasecmp(st->last_mode, "CW") == 0) ? "CW" : "SSB");
	copy_str(meta->cat_assisted, sizeof(meta->cat_assisted),
		 (st && st->show_cluster) ? "ASSISTED" : "NON-ASSISTED");
	copy_str(meta->cat_station, sizeof(meta->cat_station), "FIXED");
	copy_str(meta->cat_transmitter, sizeof(meta->cat_transmitter), "ONE");

	/* Läs in eventuella tidigare sparade Cabrillo-val från aktiv databas */
	if (db_is_open()) {
		char v[128];
		if (db_get_meta("cabrillo_contest", v, sizeof(v)) == 1 && v[0]) copy_str(meta->contest, sizeof(meta->contest), v);
		if (db_get_meta("cabrillo_callsign", v, sizeof(v)) == 1 && v[0]) copy_str(meta->callsign, sizeof(meta->callsign), v);
		if (db_get_meta("cabrillo_name", v, sizeof(v)) == 1 && v[0]) copy_str(meta->name, sizeof(meta->name), v);
		if (db_get_meta("cabrillo_city", v, sizeof(v)) == 1 && v[0]) copy_str(meta->address_city, sizeof(meta->address_city), v);
		if (db_get_meta("cabrillo_grid", v, sizeof(v)) == 1 && v[0]) copy_str(meta->grid_locator, sizeof(meta->grid_locator), v);
		if (db_get_meta("cabrillo_email", v, sizeof(v)) == 1 && v[0]) copy_str(meta->email, sizeof(meta->email), v);
		if (db_get_meta("cabrillo_club", v, sizeof(v)) == 1 && v[0]) copy_upper_str(meta->club, sizeof(meta->club), v);
		if (db_get_meta("cabrillo_operators", v, sizeof(v)) == 1 && v[0]) copy_str(meta->operators, sizeof(meta->operators), v);
		if (db_get_meta("cabrillo_cat_operator", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_operator, sizeof(meta->cat_operator), v);
		if (db_get_meta("cabrillo_cat_band", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_band, sizeof(meta->cat_band), v);
		if (db_get_meta("cabrillo_cat_power", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_power, sizeof(meta->cat_power), v);
		if (db_get_meta("cabrillo_cat_mode", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_mode, sizeof(meta->cat_mode), v);
		if (db_get_meta("cabrillo_cat_assisted", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_assisted, sizeof(meta->cat_assisted), v);
		if (db_get_meta("cabrillo_cat_station", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_station, sizeof(meta->cat_station), v);
		if (db_get_meta("cabrillo_cat_tx", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_transmitter, sizeof(meta->cat_transmitter), v);
		if (db_get_meta("cabrillo_score", v, sizeof(v)) == 1 && v[0]) copy_str(meta->claimed_score, sizeof(meta->claimed_score), v);
		if (db_get_meta("cabrillo_soapbox", v, sizeof(v)) == 1 && v[0]) copy_str(meta->soapbox, sizeof(meta->soapbox), v);
	}
}

void cabrillo_meta_apply_log_operators(CabrilloMeta *meta, const QSOList *list)
{
	if (meta == NULL || list == NULL || list->count == 0) return;

	char ops[32][32];
	int op_cnt = 0;
	for (size_t i = 0; i < list->count; ++i) {
		const char *op = list->items[i].operator_call[0]
				 ? list->items[i].operator_call
				 : meta->callsign;
		if (op[0] == '\0') continue;
		char up[32];
		copy_upper_str(up, sizeof(up), op);
		trim_str(up);
		if (up[0] == '\0') continue;
		int found = 0;
		for (int j = 0; j < op_cnt; ++j) {
			if (strcmp(ops[j], up) == 0) { found = 1; break; }
		}
		if (!found && op_cnt < 32) {
			copy_str(ops[op_cnt++], sizeof(ops[0]), up);
		}
	}
	if (op_cnt == 0) return;

	char joined[128] = "";
	size_t off = 0;
	for (int i = 0; i < op_cnt; ++i) {
		int n = snprintf(joined + off, sizeof(joined) - off, "%s%s", (i > 0) ? " " : "", ops[i]);
		if (n < 0 || (size_t)n >= sizeof(joined) - off) break;
		off += (size_t)n;
	}
	if (joined[0] != '\0') {
		copy_str(meta->operators, sizeof(meta->operators), joined);
	}
	if (op_cnt > 1) {
		copy_str(meta->cat_operator, sizeof(meta->cat_operator), "MULTI-OP");
	}
}

/**
 * @brief Sparar valda Cabrillo-parametrar till aktiv databas (contest_meta).
 */
void cabrillo_meta_save_to_db(const CabrilloMeta *meta)
{
	if (meta == NULL || !db_is_open()) return;
	db_set_meta("cabrillo_contest", meta->contest);
	db_set_meta("cabrillo_callsign", meta->callsign);
	db_set_meta("cabrillo_name", meta->name);
	db_set_meta("cabrillo_city", meta->address_city);
	db_set_meta("cabrillo_grid", meta->grid_locator);
	db_set_meta("cabrillo_email", meta->email);
	char club_up[sizeof(meta->club)];
	copy_upper_str(club_up, sizeof(club_up), meta->club);
	db_set_meta("cabrillo_club", club_up);
	db_set_meta("cabrillo_operators", meta->operators);
	db_set_meta("cabrillo_cat_operator", meta->cat_operator);
	db_set_meta("cabrillo_cat_band", meta->cat_band);
	db_set_meta("cabrillo_cat_power", meta->cat_power);
	db_set_meta("cabrillo_cat_mode", meta->cat_mode);
	db_set_meta("cabrillo_cat_assisted", meta->cat_assisted);
	db_set_meta("cabrillo_cat_station", meta->cat_station);
	db_set_meta("cabrillo_cat_tx", meta->cat_transmitter);
	db_set_meta("cabrillo_score", meta->claimed_score);
	db_set_meta("cabrillo_soapbox", meta->soapbox);
}

/**
 * @brief Formaterar ett QSO:s frekvens/band enligt Cabrillo 3.0 (kHz på HF, bandkod på VHF/UHF).
 */
static void cabrillo_format_freq(const QSO *q, char *out, size_t out_sz)
{
	double mhz = (q && q->freq[0]) ? parse_double_c(q->freq, NULL) : 0.0;
	if (mhz > 0.0) {
		if (mhz < 30.0) {
			long khz = (long)(mhz * 1000.0 + 0.5);
			snprintf(out, out_sz, "%ld", khz);
			return;
		} else if (mhz >= 50.0 && mhz < 54.0) {
			copy_str(out, out_sz, "50");
			return;
		} else if (mhz >= 70.0 && mhz < 71.0) {
			copy_str(out, out_sz, "70");
			return;
		} else if (mhz >= 144.0 && mhz < 148.0) {
			copy_str(out, out_sz, "144");
			return;
		} else if (mhz >= 430.0 && mhz < 440.0) {
			copy_str(out, out_sz, "432");
			return;
		} else if (mhz >= 1240.0 && mhz < 1300.0) {
			copy_str(out, out_sz, "1.2G");
			return;
		}
	}
	if (q && q->band[0]) {
		char b[16];
		normalize_band_adif(q->band, b, sizeof(b));
		if (strcasecmp(b, "160m") == 0) { copy_str(out, out_sz, "1800"); return; }
		if (strcasecmp(b, "80m") == 0)  { copy_str(out, out_sz, "3500"); return; }
		if (strcasecmp(b, "60m") == 0)  { copy_str(out, out_sz, "5350"); return; }
		if (strcasecmp(b, "40m") == 0)  { copy_str(out, out_sz, "7000"); return; }
		if (strcasecmp(b, "30m") == 0)  { copy_str(out, out_sz, "10100"); return; }
		if (strcasecmp(b, "20m") == 0)  { copy_str(out, out_sz, "14000"); return; }
		if (strcasecmp(b, "17m") == 0)  { copy_str(out, out_sz, "18068"); return; }
		if (strcasecmp(b, "15m") == 0)  { copy_str(out, out_sz, "21000"); return; }
		if (strcasecmp(b, "12m") == 0)  { copy_str(out, out_sz, "24890"); return; }
		if (strcasecmp(b, "10m") == 0)  { copy_str(out, out_sz, "28000"); return; }
		if (strcasecmp(b, "6m") == 0)   { copy_str(out, out_sz, "50"); return; }
		if (strcasecmp(b, "4m") == 0)   { copy_str(out, out_sz, "70"); return; }
		if (strcasecmp(b, "2m") == 0)   { copy_str(out, out_sz, "144"); return; }
		if (strcasecmp(b, "70cm") == 0) { copy_str(out, out_sz, "432"); return; }
	}
	copy_str(out, out_sz, "14000");
}

/**
 * @brief Mappar QSO-mode till 2-teckens Cabrillo 3.0-mode (CW, PH, FM, RY, DG).
 */
static const char *cabrillo_map_mode(const char *mode)
{
	if (!mode || mode[0] == '\0') return "PH";
	if (strcasecmp(mode, "CW") == 0 || strcasecmp(mode, "CWR") == 0) return "CW";
	if (strcasecmp(mode, "FM") == 0 || strcasecmp(mode, "NFM") == 0) return "FM";
	if (strcasecmp(mode, "RTTY") == 0 || strcasecmp(mode, "RTTYR") == 0) return "RY";
	if (strcasecmp(mode, "FT8") == 0 || strcasecmp(mode, "FT4") == 0 ||
	    strcasecmp(mode, "JS8") == 0 || strcasecmp(mode, "DATA") == 0 ||
	    strcasecmp(mode, "DIGI") == 0 || strncasecmp(mode, "PSK", 3) == 0) {
		return "DG";
	}
	return "PH";
}

/**
 * @brief Returnerar 1 om QSO:t är loggat som tävlingskontakt.
 * Contest-ID, sänt utbyte eller mottaget utbyte räcker som markör.
 */
static int cabrillo_qso_is_contest(const QSO *q)
{
	if (q == NULL)
		return 0;
	return q->contest_id[0] != '\0' || q->stx[0] != '\0' || q->srx[0] != '\0';
}

/**
 * @brief Exporterar QSO-listan i Cabrillo 3.0-format (START-OF-LOG: 3.0).
 * Om loggen innehåller tävlings-QSO tas bara de med, så DX-QSO i samma
 * databas inte hamnar i .cbr-filen. En logg utan tävlingsmarkörer exporteras
 * i sin helhet, så äldre tävlingsloggar utan contest_id fortfarande går att
 * lämna in.
 */
int export_qsos_cabrillo(const char *filename, const QSOList *list,
			 const StationSettings *st, const CabrilloMeta *meta)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL || meta == NULL) return -1;
	FILE *fp = fopen(filename, "w");
	if (fp == NULL) return -1;

	const char *my_call = (meta->callsign[0] != '\0') ? meta->callsign :
			      (st && st->call[0] != '\0') ? st->call : "N0CALL";

	fprintf(fp, "START-OF-LOG: 3.0\r\n");
	fprintf(fp, "CREATED-BY: %s\r\n", APP_TITLE_STRING);
	if (meta->contest[0])         fprintf(fp, "CONTEST: %s\r\n", meta->contest);
	fprintf(fp, "CALLSIGN: %s\r\n", my_call);
	if (meta->cat_operator[0])    fprintf(fp, "CATEGORY-OPERATOR: %s\r\n", meta->cat_operator);
	if (meta->cat_band[0])        fprintf(fp, "CATEGORY-BAND: %s\r\n", meta->cat_band);
	if (meta->cat_power[0])       fprintf(fp, "CATEGORY-POWER: %s\r\n", meta->cat_power);
	if (meta->cat_mode[0])        fprintf(fp, "CATEGORY-MODE: %s\r\n", meta->cat_mode);
	if (meta->cat_assisted[0])    fprintf(fp, "CATEGORY-ASSISTED: %s\r\n", meta->cat_assisted);
	if (meta->cat_station[0])     fprintf(fp, "CATEGORY-STATION: %s\r\n", meta->cat_station);
	if (meta->cat_transmitter[0]) fprintf(fp, "CATEGORY-TRANSMITTER: %s\r\n", meta->cat_transmitter);
	if (meta->claimed_score[0])   fprintf(fp, "CLAIMED-SCORE: %s\r\n", meta->claimed_score);
	if (meta->club[0]) {
		char club_up[sizeof(meta->club)];
		copy_upper_str(club_up, sizeof(club_up), meta->club);
		if (club_up[0]) fprintf(fp, "CLUB: %s\r\n", club_up);
	}
	if (meta->email[0])           fprintf(fp, "EMAIL: %s\r\n", meta->email);
	if (meta->grid_locator[0])    fprintf(fp, "GRID-LOCATOR: %s\r\n", meta->grid_locator);
	if (meta->name[0])            fprintf(fp, "NAME: %s\r\n", meta->name);
	if (meta->address_city[0])    fprintf(fp, "ADDRESS-CITY: %s\r\n", meta->address_city);
	if (meta->operators[0])       fprintf(fp, "OPERATORS: %s\r\n", meta->operators);
	if (meta->soapbox[0])         fprintf(fp, "SOAPBOX: %s\r\n", meta->soapbox);

	int have_contest = 0;
	int count = 0;

	for (size_t i = 0; i < list->count; ++i) {
		if (cabrillo_qso_is_contest(&list->items[i])) {
			have_contest = 1;
			break;
		}
	}

	for (size_t i = 0; i < list->count; ++i) {
		const QSO *q = &list->items[i];
		if (q->call[0] == '\0') continue;
		if (have_contest && !cabrillo_qso_is_contest(q)) continue;

		char freq_s[16];
		cabrillo_format_freq(q, freq_s, sizeof(freq_s));
		const char *cmode = cabrillo_map_mode(q->mode);
		int is_3digit_rst = (strcmp(cmode, "CW") == 0 || strcmp(cmode, "RY") == 0 || strcmp(cmode, "DG") == 0);
		const char *def_rst = is_3digit_rst ? "599" : "59";

		char date_s[16];
		format_date_yyyy_mm_dd(q->date, date_s, sizeof(date_s));
		char time_s[16];
		format_time_hhmm(q->time_utc, time_s, sizeof(time_s));

		const char *rst_s = (q->rst_sent[0] != '\0') ? q->rst_sent : def_rst;
		const char *rst_r = (q->rst_rcvd[0] != '\0') ? q->rst_rcvd : def_rst;

		char exch_s[64];
		if (q->stx[0] != '\0') {
			copy_str(exch_s, sizeof(exch_s), q->stx);
		} else if (st && st->cq_zone[0] != '\0' && strstr(meta->contest, "CQ-WW") != NULL) {
			copy_str(exch_s, sizeof(exch_s), st->cq_zone);
		} else if (meta->grid_locator[0] != '\0' && strstr(meta->contest, "NAC") != NULL) {
			copy_str(exch_s, sizeof(exch_s), meta->grid_locator);
		} else {
			snprintf(exch_s, sizeof(exch_s), "%03d", count + 1);
		}

		const char *exch_r = (q->srx[0] != '\0') ? q->srx :
				     (q->cqz[0] != '\0') ? q->cqz :
				     (q->gridsquare[0] != '\0') ? q->gridsquare :
				     (q->qth[0] != '\0') ? q->qth : "000";

		fprintf(fp, "QSO: %5s %2s %10s %4s %-13s %3s %-14s %-13s %3s %s\r\n",
			freq_s, cmode, date_s, time_s,
			my_call, rst_s, exch_s,
			q->call, rst_r, exch_r);
		count++;
	}

	fprintf(fp, "END-OF-LOG:\r\n");
	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) {
		return -1;
	}
	return count;
}

/**
 * @brief Synkroniserar alla ej hanterade QSO (handled == 0) direkt mot QRZ.COM Logbook API.
 * Lyckade poster markeras som hanterade (handled = 1) i minnet och SQLite/ADIF.
 * Bara de rader som lyckades i det här anropet skrivs till databasen. Redan
 * hanterade rader lämnas orörda, så deras synkrevision inte höjs.
 * @param log_list Logglistan med QSO.
 * @param st Stationsinställningar (innehåller QRZ API-nyckel).
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusmeddelandebuffert.
 * @return Antal framgångsrikt synkade QSO, 0 om inga behövde synkas, eller negativt vid fel/saknad nyckel.
 */
int sync_unhandled_qsos_to_qrz(QSOList *log_list, const StationSettings *st,
			       char *status_msg, size_t status_sz)
{
	if (st == NULL || st->qrz_api_key[0] == '\0') {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_SET_QRZ_NO_KEY));
		}
		return -1;
	}

	if (log_list == NULL || log_list->count == 0) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_EXCH_LOG_EMPTY));
		}
		return 0;
	}

	int unhandled_count = 0;
	for (size_t i = 0; i < log_list->count; ++i) {
		if (log_list->items[i].handled == 0) {
			unhandled_count++;
		}
	}

	if (unhandled_count == 0) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_EXCH_QRZ_NO_UNHANDLED));
		}
		return 0;
	}

	int ok_cnt = 0;
	int fail_cnt = 0;
	int step = 0;
	char last_err[192] = "";
	size_t *synced_idx = malloc((size_t)unhandled_count * sizeof(*synced_idx));
	size_t synced_n = 0;
	if (synced_idx == NULL) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_EXCH_QRZ_ALLOC_ERR));
		}
		return -1;
	}

	for (size_t i = 0; i < log_list->count; ++i) {
		if (log_list->items[i].handled != 0) continue;
		step++;

		char stat_str[128];
		snprintf(stat_str, sizeof(stat_str), i18n(MSG_EXCH_QRZ_SENDING),
			 step, unhandled_count, log_list->items[i].call);
		draw_progress_modal(i18n(MSG_SET_QRZ_SYNC_TITLE), stat_str);

		char err_buf[192] = "";
		char logid_buf[32] = "";
		int ok = qrz_logbook_insert_ex(st->qrz_api_key, &log_list->items[i], st,
					       logid_buf, sizeof(logid_buf),
					       err_buf, sizeof(err_buf));
		if (ok && logid_buf[0] != '\0') {
			copy_str(log_list->items[i].qrz_logid, sizeof(log_list->items[i].qrz_logid), logid_buf);
			log_list->items[i].handled = 1;
			if (synced_n < (size_t)unhandled_count) {
				synced_idx[synced_n++] = i;
			}
			ok_cnt++;
		} else if (ok) {
			fail_cnt++;
			if (last_err[0] == '\0') {
				snprintf(last_err, sizeof(last_err),
					 i18n(MSG_LOG_QRZ_NO_LOGID),
					 log_list->items[i].call);
			}
		} else {
			fail_cnt++;
			if (last_err[0] == '\0' && err_buf[0] != '\0') {
				copy_str(last_err, sizeof(last_err), err_buf);
			}
		}
	}

	if (ok_cnt > 0 && db_is_open()) {
		int in_tx = (db_begin_transaction() == 0);
		for (size_t n = 0; n < synced_n; ++n) {
			QSO *q = &log_list->items[synced_idx[n]];
			if (q->id > 0) {
				if (q->qrz_logid[0] != '\0') {
					db_set_qrz_logid(q->id, q->qrz_logid);
					db_set_handled(q->id, 1);
				}
			}
		}
		if (in_tx) {
			if (db_commit_transaction() != 0) db_rollback_transaction();
		}
	}
	free(synced_idx);

	if (!db_is_open()) {
		save_all_qsos_adif(get_log_adif_fallback_path(), log_list, st);
	}

	if (status_msg && status_sz > 0) {
		if (fail_cnt == 0) {
			snprintf(status_msg, status_sz, i18n(MSG_EXCH_QRZ_SYNCED_OK), ok_cnt);
		} else if (ok_cnt > 0) {
			snprintf(status_msg, status_sz, i18n(MSG_EXCH_QRZ_SYNCED_PART),
				 ok_cnt, fail_cnt, last_err[0] ? last_err : i18n(MSG_EXCH_ERR_WORD));
		} else {
			snprintf(status_msg, status_sz, i18n(MSG_SET_QRZ_FAIL),
				 last_err[0] ? last_err : i18n(MSG_SET_UNKNOWN_ERR));
		}
	}

	return ok_cnt;
}
