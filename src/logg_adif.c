/**
 * @file logg_adif.c
 * @brief ADIF-läsning och -skrivning samt tilldelning av ADIF-fält till QSO.
 */

#include "logg.h"
#include "contest.h"
#include "db.h"
#include "dxcc.h"
#include "qrz.h"
#include "tui.h"
#include "util.h"
#include "version.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/**
 * @brief Avgör om en sökväg är en SQLite-databas som ADIF inte får skriva över.
 *        .sq3-ändelse räcker. Befintlig fil med SQLite-huvud räknas också.
 */
static int adif_write_targets_sqlite(const char *filename)
{
	if (filename == NULL || filename[0] == '\0') return 1;
	size_t n = strlen(filename);
	if (n >= 4 && strcasecmp(filename + n - 4, ".sq3") == 0) {
		return 1;
	}
	FILE *fp = fopen(filename, "rb");
	if (fp == NULL) return 0;
	unsigned char mag[16];
	size_t got = fread(mag, 1, sizeof(mag), fp);
	fclose(fp);
	return (got == sizeof(mag) &&
		memcmp(mag, "SQLite format 3", 15) == 0 &&
		mag[15] == '\0');
}

/**
 * @brief Skriver en enskild ADIF-tagg till en fil om värdet inte är tomt.
 * Exempel: <CALL:6>SM5UEI
 * @param fp Filpekare.
 * @param tag ADIF-fältets namn (t.ex. "CALL").
 * @param val Fältets textvärde.
 */
static void write_adif_field(FILE *fp, const char *tag, const char *val)
{
	if (val != NULL && val[0] != '\0') {
		fprintf(fp, "<%s:%zu>%s ", tag, strlen(val), val);
	}
}

/**
 * @brief Skriver standard ADIF 3.1.8-huvud till en ny eller trunkerad loggfil.
 * @param fp Filpekare.
 */
void write_adif_header(FILE *fp)
{
	char created_ts[32];
	time_t now = time(NULL);
	struct tm tm_utc;
	gmtime_r(&now, &tm_utc);
	snprintf(created_ts, sizeof(created_ts), "%04d%02d%02d %02d%02d%02d",
		 tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
		 tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec);

	fprintf(fp, "ADIF Log created by %s\n", APP_PROGRAM_ID);
	fprintf(fp, "<ADIF_VER:5>3.1.8\n");
	fprintf(fp, "<CREATED_TIMESTAMP:%zu>%s\n", strlen(created_ts), created_ts);
	fprintf(fp, "<PROGRAMID:%zu>%s\n", strlen(APP_PROGRAM_ID), APP_PROGRAM_ID);
	fprintf(fp, "<PROGRAMVERSION:%zu>%s\n", strlen(APP_VERSION), APP_VERSION);
	fprintf(fp, "<EOH>\n\n");
}

static int is_pure_digits(const char *s)
{
	if (s == NULL || s[0] == '\0') return 0;
	for (const char *p = s; *p != '\0'; ++p) {
		if (!isdigit((unsigned char)*p)) return 0;
	}
	return 1;
}

/**
 * @brief Skriver ett fullständigt QSO-rekord till en ADIF-fil avslutad med <EOR>.
 * @param fp Filpekare.
 * @param qso Det QSO som ska skrivas.
 * @param st Min stations inställningar (för MY_NAME, STATION_CALLSIGN m.m.).
 */
void write_qso_record_adif(FILE *fp, const QSO *qso, const StationSettings *st)
{
	char clean_date[16], clean_time[16], clean_band[16];
	normalize_date_adif(qso->date, clean_date, sizeof(clean_date));
	normalize_time_adif(qso->time_utc, clean_time, sizeof(clean_time));
	normalize_band_adif(qso->band, clean_band, sizeof(clean_band));

	char clean_freq[32];
	copy_str(clean_freq, sizeof(clean_freq), qso->freq);
	for (char *c = clean_freq; *c != '\0'; ++c) {
		if (*c == ',') *c = '.';
	}

	write_adif_field(fp, "CALL", qso->call);
	write_adif_field(fp, "NAME", qso->name);
	write_adif_field(fp, "QSO_DATE", clean_date);
	write_adif_field(fp, "TIME_ON", clean_time);
	write_adif_field(fp, "FREQ", clean_freq);
	write_adif_field(fp, "BAND", clean_band);
	if (strcasecmp(qso->mode, "LSB") == 0 || strcasecmp(qso->mode, "USB") == 0) {
		write_adif_field(fp, "MODE", "SSB");
		write_adif_field(fp, "SUBMODE", strcasecmp(qso->mode, "USB") == 0 ? "USB" : "LSB");
	} else if (strcasecmp(qso->mode, "R-SSB") == 0 || strcasecmp(qso->mode, "RSSB") == 0) {
		double mhz = parse_and_normalize_freq(clean_freq, NULL, 0);
		int normal_usb = (mhz >= 9.0 || (mhz >= 5.25 && mhz <= 5.45)) ? 1 : 0;
		write_adif_field(fp, "MODE", "SSB");
		write_adif_field(fp, "SUBMODE", normal_usb ? "LSB" : "USB");
	} else if (strcasecmp(qso->mode, "FT4") == 0 ||
		   strcasecmp(qso->mode, "JS8") == 0 ||
		   strcasecmp(qso->mode, "Q65") == 0 ||
		   strcasecmp(qso->mode, "FST4") == 0 ||
		   strcasecmp(qso->mode, "FST4W") == 0) {
		char sub_up[16];
		copy_str(sub_up, sizeof(sub_up), qso->mode);
		to_upper_str(sub_up);
		write_adif_field(fp, "MODE", "MFSK");
		write_adif_field(fp, "SUBMODE", sub_up);
	} else if (strcasecmp(qso->mode, "PSK31") == 0 ||
		   strcasecmp(qso->mode, "PSK63") == 0 ||
		   strcasecmp(qso->mode, "PSK125") == 0) {
		char sub_up[16];
		copy_str(sub_up, sizeof(sub_up), qso->mode);
		to_upper_str(sub_up);
		write_adif_field(fp, "MODE", "PSK");
		write_adif_field(fp, "SUBMODE", sub_up);
	} else {
		write_adif_field(fp, "MODE", qso->mode);
	}
	write_adif_field(fp, "RST_SENT", qso->rst_sent);
	write_adif_field(fp, "RST_RCVD", qso->rst_rcvd);
	write_adif_field(fp, "GRIDSQUARE", qso->gridsquare);
	write_adif_field(fp, "QTH", qso->qth);
	write_adif_field(fp, "COUNTRY", qso->dxcc);
	write_adif_field(fp, "COMMENT", qso->comment);
	write_adif_field(fp, "DISTANCE", qso->distance);
	write_adif_field(fp, "CONTEST_ID", qso->contest_id);
	if (qso->stx[0] != '\0') {
		write_adif_field(fp, is_pure_digits(qso->stx) ? "STX" : "STX_STRING", qso->stx);
	}
	if (qso->srx[0] != '\0') {
		write_adif_field(fp, is_pure_digits(qso->srx) ? "SRX" : "SRX_STRING", qso->srx);
	}
	write_adif_field(fp, "CQZ", qso->cqz);
	write_adif_field(fp, "ITUZ", qso->ituz);
	if (qso->handled) {
		write_adif_field(fp, "APP_QSOLOG_HANDLED", "1");
	}
	if (qso->color > 0) {
		char col_str[16];
		snprintf(col_str, sizeof(col_str), "%d", qso->color);
		write_adif_field(fp, "APP_QSOLOG_COLOR", col_str);
	}
	if (qso->qrz_logid[0] != '\0') {
		write_adif_field(fp, "APP_QRZLOG_LOGID", qso->qrz_logid);
	}
	if (st != NULL) {
		write_adif_field(fp, "STATION_CALLSIGN", st->call);
		const char *op = qso_effective_operator(qso, st);
		write_adif_field(fp, "OPERATOR", op);
		write_adif_field(fp, "MY_NAME", st->name);
		write_adif_field(fp, "MY_CITY", st->qth);
		{
			char my_grid[16];
			copy_str(my_grid, sizeof(my_grid), st->gridsquare);
			if (db_is_open()) {
				char en[8] = "";
				if (db_get_meta("contest_enabled", en, sizeof(en)) == 1 &&
				    atoi(en) == 1) {
					ContestState cs;
					contest_state_load_from_db(&cs, NULL);
					if (cs.enabled) {
						copy_str(my_grid, sizeof(my_grid),
							 contest_effective_grid(&cs, st));
					}
				}
			}
			write_adif_field(fp, "MY_GRIDSQUARE", my_grid);
		}
		write_adif_field(fp, "MY_CQ_ZONE", st->cq_zone);
		write_adif_field(fp, "MY_ITU_ZONE", st->itu_zone);
		write_adif_field(fp, "MY_STATE", st->state);
		write_adif_field(fp, "MY_CNTY", st->county);
	}
	fprintf(fp, "<EOR>\n");
}

/**
 * @brief Lägger till ett enskilt QSO i slutet av en ADIF-fil.
 * Skriver filhuvud om filen är tom eller ny.
 * @param filename Sökväg till ADIF-filen.
 * @param qso QSO som ska läggas till.
 * @param st Stationsinställningar.
 * @return 0 vid framgång, -1 vid fel.
 */
int append_qso_adif(const char *filename, const QSO *qso, const StationSettings *st)
{
	if (adif_write_targets_sqlite(filename)) return -1;

	int need_header = 0;
	FILE *check = fopen(filename, "r");
	if (check == NULL) {
		need_header = 1;
	} else {
		fseek(check, 0, SEEK_END);
		if (ftell(check) == 0) {
			need_header = 1;
		}
		fclose(check);
	}

	FILE *fp = fopen(filename, "a");
	if (fp == NULL) return -1;

	if (need_header) {
		write_adif_header(fp);
	}

	write_qso_record_adif(fp, qso, st);
	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) return -1;
	return 0;
}

/**
 * @brief Sparar samtliga QSO i en lista till en ADIF-fil atomiskt via temporärfil.
 * @param filename Sökväg till filen.
 * @param list Listan med QSO:n.
 * @param st Stationsinställningar.
 * @return 0 vid framgång, -1 vid fel.
 */
int save_all_qsos_adif(const char *filename, const QSOList *list, const StationSettings *st)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	if (adif_write_targets_sqlite(filename)) return -1;

	char tmp_path[PATH_MAX];
	int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld",
			 filename, (long)getpid());
	if (n < 0 || (size_t)n >= sizeof(tmp_path)) return -1;

	FILE *fp = fopen(tmp_path, "w");
	if (fp == NULL) return -1;

	write_adif_header(fp);

	for (size_t i = 0; i < list->count; ++i) {
		write_qso_record_adif(fp, &list->items[i], st);
	}

	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) {
		unlink(tmp_path);
		return -1;
	}
	if (rename(tmp_path, filename) != 0) {
		unlink(tmp_path);
		return -1;
	}
	return 0;
}

/**
 * @brief Tilldelar ett inläst ADIF-taggvärde till motsvarande fält i en QSO-struktur.
 * @param qso Målstruktur.
 * @param tag ADIF-tagg (t.ex. "CALL", "FREQ", "MODE", "COMMENT").
 * @param val Fältets textvärde.
 */
void assign_adif_field(QSO *qso, const char *tag, const char *val)
{
	char clean_val[512];
	sanitize_to_utf8(val, clean_val, sizeof(clean_val));
	val = clean_val;
	if (strcasecmp(tag, "CALL") == 0) {
		copy_str(qso->call, sizeof(qso->call), val);
	} else if (strcasecmp(tag, "NAME") == 0) {
		copy_str(qso->name, sizeof(qso->name), val);
	} else if (strcasecmp(tag, "QSO_DATE") == 0) {
		format_date_yyyy_mm_dd(val, qso->date, sizeof(qso->date));
	} else if (strcasecmp(tag, "TIME_ON") == 0) {
		format_time_hh_mm(val, qso->time_utc, sizeof(qso->time_utc));
	} else if (strcasecmp(tag, "TIME_OFF") == 0) {
		if (qso->time_utc[0] == '\0') format_time_hh_mm(val, qso->time_utc, sizeof(qso->time_utc));
	} else if (strcasecmp(tag, "FREQ") == 0) {
		parse_and_normalize_freq_adif(val, qso->freq, sizeof(qso->freq));
	} else if (strcasecmp(tag, "FREQ_RX") == 0) {
		if (qso->freq[0] == '\0') {
			parse_and_normalize_freq_adif(val, qso->freq, sizeof(qso->freq));
		}
	} else if (strcasecmp(tag, "BAND") == 0) {
		format_band_display(val, qso->band, sizeof(qso->band));
	} else if (strcasecmp(tag, "MODE") == 0) {
		/* Bevara mer specifik SUBMODE (t.ex. FT4, PSK31, LSB, USB) om generell MODE kommer efter SUBMODE */
		int keep_sub = (strcasecmp(val, "MFSK") == 0 || strcasecmp(val, "DATA") == 0 ||
				strcasecmp(val, "PSK") == 0) ||
			       (strcasecmp(val, "SSB") == 0 &&
				(strcasecmp(qso->mode, "LSB") == 0 || strcasecmp(qso->mode, "USB") == 0));
		if (qso->mode[0] == '\0' || !keep_sub) {
			copy_str(qso->mode, sizeof(qso->mode), val);
		}
	} else if (strcasecmp(tag, "SUBMODE") == 0) {
		if (val[0] != '\0' &&
		    (qso->mode[0] == '\0' || strcasecmp(qso->mode, "MFSK") == 0 ||
		     strcasecmp(qso->mode, "DATA") == 0 || strcasecmp(qso->mode, "PSK") == 0 ||
		     (strcasecmp(qso->mode, "SSB") == 0 &&
		      (strcasecmp(val, "LSB") == 0 || strcasecmp(val, "USB") == 0)))) {
			copy_str(qso->mode, sizeof(qso->mode), val);
		}
	} else if (strcasecmp(tag, "RST_SENT") == 0) {
		copy_str(qso->rst_sent, sizeof(qso->rst_sent), val);
	} else if (strcasecmp(tag, "RST_RCVD") == 0) {
		copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), val);
	} else if (strcasecmp(tag, "GRIDSQUARE") == 0) {
		copy_str(qso->gridsquare, sizeof(qso->gridsquare), val);
	} else if (strcasecmp(tag, "QTH") == 0) {
		copy_str(qso->qth, sizeof(qso->qth), val);
	} else if (strcasecmp(tag, "COUNTRY") == 0) {
		copy_str(qso->dxcc, sizeof(qso->dxcc), val);
	} else if (strcasecmp(tag, "COMMENT") == 0) {
		copy_str(qso->comment, sizeof(qso->comment), val);
	} else if (strcasecmp(tag, "QSLMSG") == 0 || strcasecmp(tag, "NOTES") == 0) {
		if (qso->comment[0] == '\0') copy_str(qso->comment, sizeof(qso->comment), val);
	} else if (strcasecmp(tag, "DISTANCE") == 0) {
		copy_str(qso->distance, sizeof(qso->distance), val);
	} else if (strcasecmp(tag, "CONTEST_ID") == 0) {
		copy_str(qso->contest_id, sizeof(qso->contest_id), val);
	} else if (strcasecmp(tag, "OPERATOR") == 0) {
		copy_upper_str(qso->operator_call, sizeof(qso->operator_call), val);
		trim_str(qso->operator_call);
	} else if (strcasecmp(tag, "STX") == 0 || strcasecmp(tag, "STX_STRING") == 0) {
		if (qso->stx[0] == '\0' || strcasecmp(tag, "STX_STRING") == 0) {
			copy_str(qso->stx, sizeof(qso->stx), val);
		}
	} else if (strcasecmp(tag, "SRX") == 0 || strcasecmp(tag, "SRX_STRING") == 0) {
		if (qso->srx[0] == '\0' || strcasecmp(tag, "SRX_STRING") == 0) {
			copy_str(qso->srx, sizeof(qso->srx), val);
		}
	} else if (strcasecmp(tag, "CQZ") == 0) {
		copy_str(qso->cqz, sizeof(qso->cqz), val);
	} else if (strcasecmp(tag, "ITUZ") == 0) {
		copy_str(qso->ituz, sizeof(qso->ituz), val);
	} else if (strcasecmp(tag, "APP_QSOLOG_HANDLED") == 0) {
		qso->handled = (atoi(val) != 0 || strcasecmp(val, "Y") == 0 || strcasecmp(val, "YES") == 0 || strcasecmp(val, "TRUE") == 0);
	} else if (strcasecmp(tag, "APP_QSOLOG_COLOR") == 0) {
		qso->color = atoi(val);
		if (qso->color < 0 || qso->color >= LOG_COLOR_COUNT) qso->color = 0;
	} else if (strcasecmp(tag, "APP_QRZLOG_LOGID") == 0) {
		char lid[32];
		copy_str(lid, sizeof(lid), val);
		trim_str(lid);
		if (qrz_is_valid_logid(lid)) {
			copy_str(qso->qrz_logid, sizeof(qso->qrz_logid), lid);
		}
	}
}


/**
 * @brief Slutför normalisering av ett inläst ADIF-QSO (frekvens, band, DXCC, RST) och lägger till det i listan.
 */
static int finalize_adif_loaded_qso(QSOList *list, QSO *current)
{
	if (current->freq[0] != '\0') {
		char norm_freq[32];
		parse_and_normalize_freq_adif(current->freq, norm_freq, sizeof(norm_freq));
		if (norm_freq[0] != '\0') {
			copy_str(current->freq, sizeof(current->freq), norm_freq);
		}
	}
	if (current->band[0] == '\0' && current->freq[0] != '\0') {
		resolve_band_from_freq(current->freq, current->band, sizeof(current->band));
	}
	if (current->dxcc[0] == '\0') {
		lookup_dxcc(current->call, current->dxcc, sizeof(current->dxcc));
	}
	return qso_list_push(list, current);
}

/**
 * @brief Läser in samtliga QSO från en ADIF-fil till en dynamisk lista.
 * @param filename Sökvägen till ADIF-filen (t.ex. qsolog.adi).
 * @param list Mottagande lista.
 */
void load_qsos_from_adif(const char *filename, QSOList *list)
{
	list->count = 0;
	FILE *fp = fopen(filename, "r");
	if (fp == NULL) return;

	fseek(fp, 0, SEEK_END);
	long fsize = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (fsize <= 0) {
		fclose(fp);
		return;
	}

	char *content = malloc((size_t)fsize + 1);
	if (content == NULL) {
		fclose(fp);
		return;
	}
	size_t read_bytes = fread(content, 1, (size_t)fsize, fp);
	content[read_bytes] = '\0';
	fclose(fp);

	/* Hoppa bara över <EOH> om den uppträder före första <EOR> (headerlösa ADIF kan ha "<EOH>" i kommentarer) */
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

	QSO current;
	memset(&current, 0, sizeof(current));
	int has_fields = 0;

	int lines_processed = 0;
	const char *line_scan = content;
	time_t last_status_update = 0;

	while ((p = strchr(p, '<')) != NULL) {
		while (line_scan < p) {
			if (*line_scan == '\n') lines_processed++;
			line_scan++;
		}

		time_t now = time(NULL);
		if (now != last_status_update) {
			last_status_update = now;
			int percent = (fsize > 0) ? (int)(((size_t)(p - content) * 100) / (size_t)fsize) : 0;
			if (percent > 100) percent = 100;
			char stat_str[64];
			snprintf(stat_str, sizeof(stat_str), i18n(MSG_EXCH_PROCESSED_PCT), lines_processed, percent);
			draw_progress_modal(i18n(MSG_ADIF_READING_TITLE), stat_str);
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
				if (!finalize_adif_loaded_qso(list, &current)) {
					free(content);
					return;
				}
			}
			memset(&current, 0, sizeof(current));
			has_fields = 0;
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

			assign_adif_field(&current, tag_buf, val_buf);
			has_fields = 1;
			p = val_start + consumed;
		} else {
			p = end_tag + 1;
		}
	}

	if (has_fields && current.call[0] != '\0') {
		if (!finalize_adif_loaded_qso(list, &current)) {
			free(content);
			return;
		}
	}

	if (list->count > 1) {
		qsort(list->items, list->count, sizeof(QSO), cmp_qso_chronological);
	}

	while (line_scan < content + read_bytes) {
		if (*line_scan == '\n') lines_processed++;
		line_scan++;
	}
	{
		char stat_str[64];
		snprintf(stat_str, sizeof(stat_str), i18n(MSG_EXCH_PROCESSED_100), lines_processed);
		draw_progress_modal(i18n(MSG_ADIF_READING_TITLE), stat_str);
	}

	free(content);
	invalidate_log_stats_cache();
}
