/**
 * @file logg_lookup.c
 * @brief Uppslagning av anropssignaler från logg och QRZ.
 *
 * Uppslagsordning:
 * 1. Logg — find_call_in_log och lookup_call_from_log (nyaste raden först).
 * 2. QRZ auto — maybe_lookup_call_details går vidare till QRZ-cache eller
 *    bakgrundsuppslag endast om signalen saknas i loggen och QRZ Auto är på.
 * 3. Manuell F5 — manual_lookup_call_details söker QRZ.COM först när
 *    inloggning finns, annars i tidigare loggrader.
 */

#include "logg.h"
#include "dxcc.h"
#include "qrb.h"
#include "qrz.h"
#include "util.h"
#include <string.h>
#include <strings.h>

/**
 * @brief Sök efter en signal i befintliga loggrader (nyaste raderna kontrolleras först).
 * Om signalen finns och har namn, QTH eller lokator kopieras dessa.
 * @param log_list Logglistan.
 * @param call_in Signalen.
 * @param name_out Buffer för namn.
 * @param name_sz Storlek på namnbuffer.
 * @param qth_out Buffer för QTH.
 * @param qth_sz Storlek på QTH-buffer.
 * @param grid_out Buffer för lokator.
 * @param grid_sz Storlek på lokatorbuffer.
 * @return 1 om minst ett fält hittades, annars 0.
 */
static int find_call_in_log(const QSOList *log_list, const char *call_in,
		     char *name_out, size_t name_sz,
		     char *qth_out, size_t qth_sz,
		     char *grid_out, size_t grid_sz)
{
	if (log_list == NULL || call_in == NULL || call_in[0] == '\0') return 0;
	for (int i = (int)log_list->count - 1; i >= 0; --i) {
		const QSO *q = &log_list->items[i];
		if (strcasecmp(q->call, call_in) == 0) {
			if (q->name[0] != '\0' || q->qth[0] != '\0' || q->gridsquare[0] != '\0') {
				if (name_out && name_sz > 0) copy_str(name_out, name_sz, q->name);
				if (qth_out && qth_sz > 0) copy_str(qth_out, qth_sz, q->qth);
				if (grid_out && grid_sz > 0) copy_str(grid_out, grid_sz, q->gridsquare);
				return 1;
			}
		}
	}
	return 0;
}

/**
 * @brief Kontrollerar skiftlägesokänsligt om en anropssignal redan förekommer i logglistan.
 * @param log_list QSO-lista att söka i.
 * @param call_in Anropssignal att leta efter.
 * @return 1 om signalen finns i loggen, annars 0.
 */
int is_call_in_log(const QSOList *log_list, const char *call_in)
{
	if (log_list == NULL || call_in == NULL || call_in[0] == '\0') return 0;
	for (size_t i = 0; i < log_list->count; ++i) {
		if (strcasecmp(log_list->items[i].call, call_in) == 0) return 1;
	}
	return 0;
}

/**
 * @brief Jämför två bandnamn efter visningsnormalisering.
 * @return 1 om banden är samma, annars 0.
 */
static int bands_equal(const char *a, const char *b)
{
	char na[16];
	char nb[16];

	if (!a || a[0] == '\0' || !b || b[0] == '\0')
		return 0;
	format_band_display(a, na, sizeof(na));
	format_band_display(b, nb, sizeof(nb));
	return strcasecmp(na, nb) == 0;
}

int is_call_in_log_on_band(const QSOList *log_list, const char *call_in, const char *band)
{
	size_t i;

	if (log_list == NULL || call_in == NULL || call_in[0] == '\0')
		return 0;
	if (band == NULL || band[0] == '\0')
		return 0;
	for (i = 0; i < log_list->count; ++i) {
		if (strcasecmp(log_list->items[i].call, call_in) != 0)
			continue;
		if (bands_equal(log_list->items[i].band, band))
			return 1;
	}
	return 0;
}

/**
 * @brief Utför automatisk uppslagning av namn och QTH för en anropssignal:
 * 1. Kontrollerar först tidigare loggrader.
 * 2. Om inte i loggen och QRZ Auto är aktivt, kontrolleras QRZ-cachen och annars startas bakgrundsuppslag.
 * @param qso Aktuellt QSO.
 * @param log_list Logglistan.
 * @param st Stationsinställningar.
 * @param last_lookup_call Senast efterfrågade signal (undviker dubbla anrop).
 * @param last_lookup_sz Storlek på last_lookup_call.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbuffert.
 */
void maybe_lookup_call_details(QSO *qso, const QSOList *log_list,
			       const StationSettings *st,
			       char *last_lookup_call, size_t last_lookup_sz,
			       char *status_msg, size_t status_sz)
{
	if (qso == NULL || qso->call[0] == '\0') return;

	/* 1. Sök i tidigare loggade rader */
	char log_name[64] = "", log_qth[64] = "", log_grid[16] = "";
	if (log_list != NULL &&
	    find_call_in_log(log_list, qso->call, log_name, sizeof(log_name),
			     log_qth, sizeof(log_qth), log_grid, sizeof(log_grid))) {
		if (strcmp(log_name, "-SK-") == 0) {
			copy_str(qso->name, sizeof(qso->name), "-SK-");
			qso->qth[0] = '\0';
			if (qso->comment[0] == '\0') {
				copy_str(qso->comment, sizeof(qso->comment), "SILENT KEY");
			}
			if (status_msg && status_sz > 0) {
				copy_str(status_msg, status_sz, i18n(MSG_LKUP_LOG_SK));
			}
			if (qso->dxcc[0] == '\0') {
				lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
			}
			return;
		}
		if (log_name[0] != '\0' && qso->name[0] == '\0') copy_str(qso->name, sizeof(qso->name), log_name);
		if (log_qth[0] != '\0' && qso->qth[0] == '\0')  copy_str(qso->qth, sizeof(qso->qth), log_qth);
		if (log_grid[0] != '\0' && qso->gridsquare[0] == '\0') copy_str(qso->gridsquare, sizeof(qso->gridsquare), log_grid);
		if (qso->dxcc[0] == '\0') {
			lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
		}
		if (status_msg && status_sz > 0) {
			snprintf(status_msg, status_sz, i18n(MSG_LKUP_LOG_NAME_QTH),
				 log_name, (log_name[0] && log_qth[0]) ? ", " : "", log_qth);
		}
		return;
	}

	/* 2. Slå upp i QRZ.COM om Auto är aktiverat */
	if (st != NULL && st->qrz_enabled == QRZ_MODE_AUTO && st->qrz_username[0] != '\0') {
		if (last_lookup_call != NULL && strcasecmp(qso->call, last_lookup_call) == 0) return;
		if (last_lookup_call != NULL && last_lookup_sz > 0) {
			copy_str(last_lookup_call, last_lookup_sz, qso->call);
		}

		int qrz_cached = 0;
		char q_name[64] = "", q_qth[64] = "", q_grid[16] = "";
		if (lookup_qrz_cache(qso->call, q_name, sizeof(q_name), q_qth, sizeof(q_qth), q_grid, sizeof(q_grid), &qrz_cached)) {
			if (strcmp(q_name, "-SK-") == 0) {
				copy_str(qso->name, sizeof(qso->name), "-SK-");
				qso->qth[0] = '\0';
				qso->gridsquare[0] = '\0';
				if (qso->comment[0] == '\0') {
					copy_str(qso->comment, sizeof(qso->comment), "SILENT KEY");
				}
				if (status_msg && status_sz > 0) {
					copy_str(status_msg, status_sz, i18n(MSG_LKUP_QRZ_SK));
				}
				return;
			}
			if (q_name[0] != '\0' && qso->name[0] == '\0') copy_str(qso->name, sizeof(qso->name), q_name);
			if (q_qth[0] != '\0' && qso->qth[0] == '\0')  copy_str(qso->qth, sizeof(qso->qth), q_qth);
			if (q_grid[0] != '\0' && qso->gridsquare[0] == '\0') copy_str(qso->gridsquare, sizeof(qso->gridsquare), q_grid);
			if (status_msg && status_sz > 0) {
				const char *sep = (q_name[0] && q_qth[0]) ? ", " : "";
				if (q_grid[0] != '\0') {
					snprintf(status_msg, status_sz, "QRZ: %s%s%s (%s)", q_name, sep, q_qth, q_grid);
				} else {
					snprintf(status_msg, status_sz, "QRZ: %s%s%s", q_name, sep, q_qth);
				}
			}
			return;
		}
		if (qrz_cached) {
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, i18n(MSG_LKUP_QRZ_NO_MATCH), qso->call);
			}
			return;
		}

		start_qrz_background_lookup(st->qrz_username, st->qrz_password, qso->call);
		if (status_msg && status_sz > 0) {
			snprintf(status_msg, status_sz, i18n(MSG_LKUP_QRZ_SEARCHING), qso->call);
		}
	}

	if (qso->dxcc[0] == '\0') {
		lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
	}
}

int lookup_call_from_log(QSO *qso, const QSOList *log_list,
			 const StationSettings *st,
			 int force_overwrite,
			 int active_field, int *cursor_pos,
			 char *status_msg, size_t status_sz,
			 char *current_qrb, size_t qrb_sz,
			 char *current_quj, size_t quj_sz)
{
	if (qso == NULL || qso->call[0] == '\0') return 0;

	char log_name[64] = "", log_qth[64] = "", log_grid[16] = "";
	if (!find_call_in_log(log_list, qso->call, log_name, sizeof(log_name),
			      log_qth, sizeof(log_qth), log_grid, sizeof(log_grid))) {
		return 0;
	}

	if (strcmp(log_name, "-SK-") == 0) {
		copy_str(qso->name, sizeof(qso->name), "-SK-");
		qso->qth[0] = '\0';
		qso->gridsquare[0] = '\0';
		if (qso->comment[0] == '\0') {
			copy_str(qso->comment, sizeof(qso->comment), "SILENT KEY");
		}
		if (qso->dxcc[0] == '\0') {
			lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
		}
		if (current_qrb && qrb_sz > 0) copy_str(current_qrb, qrb_sz, "-");
		if (current_quj && quj_sz > 0) copy_str(current_quj, quj_sz, "-");
		if (active_field == FLD_NAME && cursor_pos) *cursor_pos = 0;
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_LKUP_LOG_SK));
		}
		return 1;
	}

	if ((force_overwrite || qso->name[0] == '\0') && log_name[0] != '\0') {
		copy_str(qso->name, sizeof(qso->name), log_name);
		if (active_field == FLD_NAME && cursor_pos) {
			*cursor_pos = utf8_display_width(qso->name);
		}
	}
	if ((force_overwrite || qso->qth[0] == '\0') && log_qth[0] != '\0') {
		copy_str(qso->qth, sizeof(qso->qth), log_qth);
		if (active_field == FLD_QTH && cursor_pos) {
			*cursor_pos = utf8_display_width(qso->qth);
		}
	}
	if ((force_overwrite || qso->gridsquare[0] == '\0') && log_grid[0] != '\0') {
		copy_str(qso->gridsquare, sizeof(qso->gridsquare), log_grid);
		if (active_field == FLD_GRID && cursor_pos) {
			*cursor_pos = utf8_display_width(qso->gridsquare);
		}
	}
	if (qso->dxcc[0] == '\0') {
		lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
	}

	if (st != NULL) {
		if (current_qrb && qrb_sz > 0 && current_quj && quj_sz > 0) {
			compute_qrb_quj_str(st, qso, current_qrb, qrb_sz, current_quj, quj_sz);
		} else if (current_qrb && qrb_sz > 0) {
			compute_qrb_str(st, qso, current_qrb, qrb_sz);
		}
	}

	if (status_msg && status_sz > 0) {
		if (log_name[0] != '\0' || log_qth[0] != '\0') {
			if (log_grid[0] != '\0') {
				snprintf(status_msg, status_sz, i18n(MSG_LKUP_LOG_NAME_QTH_GRID),
					 log_name, (log_name[0] && log_qth[0]) ? ", " : "",
					 log_qth, log_grid);
			} else {
				snprintf(status_msg, status_sz, i18n(MSG_LKUP_LOG_NAME_QTH),
					 log_name, (log_name[0] && log_qth[0]) ? ", " : "",
					 log_qth);
			}
		} else {
			snprintf(status_msg, status_sz, i18n(MSG_LKUP_LOG_GRID_ONLY), log_grid);
		}
	}
	return 1;
}

int manual_lookup_call_details(QSO *qso, const QSOList *log_list,
			       const StationSettings *st,
			       int active_field, int *cursor_pos,
			       char *status_msg, size_t status_sz,
			       char *current_qrb, size_t qrb_sz,
			       char *current_quj, size_t quj_sz)
{
	if (qso == NULL || qso->call[0] == '\0') {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_LKUP_NEED_CALL));
		}
		return 0;
	}

	/* 1. Om QRZ.COM är aktivt (Auto eller Manuell) och inloggningsuppgifter finns: sök där först */
	int qrz_ready = (st != NULL) &&
			(st->qrz_enabled != QRZ_MODE_OFF) &&
			(st->qrz_username[0] != '\0') &&
			(st->qrz_password[0] != '\0');
	if (qrz_ready) {
		if (status_msg && status_sz > 0) {
			snprintf(status_msg, status_sz, i18n(MSG_LKUP_MANUAL_QRZ), qso->call);
		}
		start_qrz_background_lookup_ex(st->qrz_username, st->qrz_password, qso->call, 1);
		return 1;
	}

	/* 2. Annars: slå upp i tidigare loggrader */
	if (lookup_call_from_log(qso, log_list, st, 1, active_field, cursor_pos,
				 status_msg, status_sz,
				 current_qrb, qrb_sz, current_quj, quj_sz)) {
		return 1;
	}

	if (status_msg && status_sz > 0) {
		if (st != NULL && st->qrz_enabled != QRZ_MODE_OFF &&
		    (st->qrz_username[0] == '\0' || st->qrz_password[0] == '\0')) {
			snprintf(status_msg, status_sz,
				 i18n(MSG_LKUP_NO_MATCH_QRZ_CFG),
				 qso->call);
		} else {
			snprintf(status_msg, status_sz,
				 i18n(MSG_LKUP_NO_MATCH), qso->call);
		}
	}
	return 0;
}
