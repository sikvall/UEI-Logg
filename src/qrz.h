/**
 * @file qrz.h
 * @brief Uppslagning av anropssignaler via QRZ.COM XML Data Service.
 */

#ifndef QRZ_H
#define QRZ_H

#include "qsolog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Slår upp en anropssignal synkront via QRZ.COM XML-tjänst.
 * @param username QRZ.COM användarnamn.
 * @param password QRZ.COM lösenord.
 * @param call_in Anropssignal att söka efter.
 * @param name_out Buffer för operatörens förnamn.
 * @param name_sz Storlek på namnbuffer.
 * @param qth_out Buffer för ort/land.
 * @param qth_sz Storlek på QTH-buffer.
 * @param grid_out Buffer för Maidenhead-lokator.
 * @param grid_sz Storlek på lokatorbuffer.
 * @return 1 om information hämtades med framgång, annars 0.
 */
int qrz_lookup(const char *username, const char *password, const char *call_in,
	       char *name_out, size_t name_sz,
	       char *qth_out, size_t qth_sz,
	       char *grid_out, size_t grid_sz);

/**
 * @brief Slår upp i intern minnescache för QRZ.COM.
 * @param call_in Anropssignal.
 * @param name_out Buffer för förnamn.
 * @param name_sz Storlek på namnbuffer.
 * @param qth_out Buffer för QTH.
 * @param qth_sz Storlek på QTH-buffer.
 * @param grid_out Buffer för lokator.
 * @param grid_sz Storlek på lokatorbuffer.
 * @param was_cached Sätts till 1 om signalen fanns i cachen.
 * @return 1 vid positiv träff i cachen, annars 0.
 */
int lookup_qrz_cache(const char *call_in,
		     char *name_out, size_t name_sz,
		     char *qth_out, size_t qth_sz,
		     char *grid_out, size_t grid_sz,
		     int *was_cached);

/**
 * @brief Sparar ett uppslagsresultat i den interna QRZ-cachen.
 * @param call_in Anropssignal.
 * @param name Operatörens förnamn.
 * @param qth Operatörens QTH.
 * @param grid Operatörens lokator.
 * @param found 1 om signalen gav träff, 0 om den saknades i QRZ.
 */
void store_qrz_cache(const char *call_in, const char *name, const char *qth, const char *grid, int found);

/**
 * @brief Startar asynkron uppslagning mot QRZ.COM i en bakgrundstråd.
 * @param username QRZ användarnamn.
 * @param password QRZ lösenord.
 * @param call_in Anropssignal att söka efter.
 */
void start_qrz_background_lookup(const char *username, const char *password, const char *call_in);

/**
 * @brief Startar asynkron QRZ.COM-uppslagning med valfri överskrivning av befintliga fält (t.ex. manuellt F5).
 */
void start_qrz_background_lookup_ex(const char *username, const char *password,
				    const char *call_in, int force_overwrite);

/**
 * @brief Kontrollerar om QRZ-bakgrundsuppslagningen har slutförts och uppdaterar formuläret.
 * Vid manuellt F5-uppslag som inte ger träff på QRZ.COM görs automatiskt återfall mot tidigare loggrader.
 * @param qso Det aktiva QSO:t.
 * @param log_list Loggbokslistan för återfall vid manuellt uppslag (kan vara NULL).
 * @param st Min stations inställningar.
 * @param active_field Det för tillfället aktiva formulärfältet.
 * @param cursor_pos Pekare till markörpositionen.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbufferten.
 * @param current_qrb Buffer för QRB.
 * @param qrb_sz Storlek på QRB-bufferten.
 */
void poll_qrz_background_result(QSO *qso, const QSOList *log_list,
				const StationSettings *st,
				int active_field, int *cursor_pos,
				char *status_msg, size_t status_sz,
				char *current_qrb, size_t qrb_sz);

/**
 * @brief Signalerar QRZ-bakgrundstråden att avbryta (icke-blockerande, för parallell nedstängning).
 */
void qrz_signal_stop(void);

/**
 * @brief Avbryter pågående QRZ-bakgrundstrådar och städar upp resurser.
 */
void qrz_cleanup(void);

/**
 * @brief Bygger en ADIF-post för ett enskilt QSO anpassad för QRZ.COM Logbook API.
 * @param qso QSO som ska formateras.
 * @param st Stationsinställningar (för egen signal, lokator m.m.).
 * @param out Målbuffer för ADIF-strängen.
 * @param out_sz Storlek på målbuffer.
 */
void qrz_build_adif_record(const QSO *qso, const StationSettings *st, char *out, size_t out_sz);

/**
 * @brief Tolkar svaret från QRZ.COM Logbook API.
 * @param resp Rå svarssträng från API:et.
 * @param err_out Buffer för felmeddelande vid misslyckande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid framgång (RESULT=OK eller RESULT=REPLACE), 0 vid fel.
 */
int qrz_parse_logbook_response(const char *resp, char *err_out, size_t err_sz);

/**
 * @brief Validerar att en sträng är ett giltigt numeriskt QRZ LOGID (enbart siffror 0-9).
 * @return 1 om giltigt, annars 0.
 */
int qrz_is_valid_logid(const char *s);

/**
 * @brief Extraherar och validerar LOGID ur ett svar från QRZ.COM Logbook API.
 * @return 1 om giltigt LOGID hittades, annars 0.
 */
int qrz_extract_logid(const char *resp, char *logid_out, size_t logid_sz);

/**
 * @brief Tolkar svaret från QRZ.COM Logbook API (ACTION=DELETE).
 * @param resp Rå svarssträng från API:et.
 * @param deleted_count_out Valfritt: antal raderade poster enligt COUNT=.
 * @param err_out Buffer för felmeddelande vid misslyckande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid framgång (RESULT=OK eller RESULT=PARTIAL), 0 vid fel.
 */
int qrz_parse_delete_response(const char *resp, int *deleted_count_out,
			      char *err_out, size_t err_sz);

/**
 * @brief Skickar ett QSO direkt till QRZ.COM Logbook via dess HTTPS API (ACTION=INSERT)
 * och returnerar valfritt tilldelat LOGID.
 * @param api_key QRZ Logbook API-nyckel.
 * @param qso QSO som ska loggas.
 * @param st Stationsinställningar.
 * @param logid_out Valfritt: buffer för returnerat QRZ LOGID.
 * @param logid_sz Storlek på logid_out.
 * @param err_out Buffer för felmeddelande vid misslyckande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid framgång, 0 vid fel.
 */
int qrz_logbook_insert_ex(const char *api_key, const QSO *qso, const StationSettings *st,
			  char *logid_out, size_t logid_sz,
			  char *err_out, size_t err_sz);

/**
 * @brief Skickar ett QSO direkt till QRZ.COM Logbook via dess HTTPS API (ACTION=INSERT).
 * @param api_key QRZ Logbook API-nyckel.
 * @param qso QSO som ska loggas.
 * @param st Stationsinställningar.
 * @param err_out Buffer för felmeddelande vid misslyckande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid framgång, 0 vid fel.
 */
int qrz_logbook_insert(const char *api_key, const QSO *qso, const StationSettings *st,
		       char *err_out, size_t err_sz);

/**
 * @brief Raderar ett eller flera QSO:n på QRZ.COM via ACTION=DELETE&LOGIDS=...
 * @param api_key QRZ Logbook API-nyckel.
 * @param logids Array av numeriska QRZ LOGID-strängar.
 * @param count Antal element i logids.
 * @param deleted_count_out Valfritt: totalt antal raderade poster enligt QRZ.
 * @param err_out Buffer för felmeddelande vid misslyckande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid framgång, 0 vid fel.
 */
/**
 * @brief Returnerar 1 om radering mot QRZ.COM ska vara aktiv (Direktlogg satt till Automatisk eller Manuell samt API-nyckel ifylld).
 */
int qrz_delete_enabled_for_station(const StationSettings *st);

int qrz_logbook_delete(const char *api_key, const char * const *logids, size_t count,
		       int *deleted_count_out, char *err_out, size_t err_sz);

/**
 * @brief Hämtar loggade QSO:n från QRZ.COM Logbook API (ACTION=FETCH).
 * @param api_key QRZ Logbook API-nyckel.
 * @param adif_out Pekare till dynamiskt allokerad sträng med ADIF-innehållet (anroparen frigör med free).
 * @param adif_sz Pekare till storlek på hämtat ADIF-innehåll.
 * @param err_out Buffer för felmeddelande vid misslyckande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid framgång, 0 vid fel.
 */
int qrz_logbook_fetch(const char *api_key, char **adif_out, size_t *adif_sz,
		      char *err_out, size_t err_sz);

#ifdef __cplusplus
}
#endif

#endif /* QRZ_H */
