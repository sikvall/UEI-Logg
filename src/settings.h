/**
 * @file settings.h
 * @brief Stationsinställningar, ADIF-import och -export samt inställningsmodalen (F12).
 */

#ifndef SETTINGS_H
#define SETTINGS_H

#include "qsolog.h"
#include "file_dialog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Resultat från kontroll av konfigurationsfilens checksumma.
 */
typedef enum {
	CONFIG_CHECKSUM_NOFILE = 0,   /* Filen finns inte ännu (ny installation) */
	CONFIG_CHECKSUM_OK = 1,       /* Checksumman stämmer */
	CONFIG_CHECKSUM_MISSING = 2,  /* Filen saknar CHECKSUM-rad */
	CONFIG_CHECKSUM_MISMATCH = 3  /* Filen har ändrats utanför programmet */
} ConfigChecksumStatus;

/**
 * @brief Kontrollerar om konfigurationsfilens CHECKSUM-rad stämmer med filinnehållet.
 * @param filename Sökväg till konfigurationsfilen (station.conf).
 * @return Statuskod (CONFIG_CHECKSUM_*).
 */
ConfigChecksumStatus verify_station_config_checksum(const char *filename);

/**
 * @brief Skriver uppdaterad giltig CHECKSUM-rad till en accepterad konfigurationsfil.
 * @param filename Sökväg till konfigurationsfilen (station.conf).
 * @return 0 vid framgång, -1 vid fel.
 */
int update_station_config_checksum(const char *filename);

/**
 * @brief Returnerar 1 om minst en backupfil (.1) finns för konfigurationsfilen, annars 0.
 */
int has_station_config_backup(const char *filename);

/**
 * @brief Återställer konfigurationsfilen från närmaste backup (.1) och skiftar .2..5 ett steg framåt.
 * @param filename Sökväg till konfigurationsfilen (station.conf).
 * @return 0 vid framgång, -1 om ingen backup finns eller vid fel.
 */
int rollback_station_config(const char *filename);

/**
 * @brief Läser in stationsinställningar från konfigurationsfil (station.conf).
 * @param filename Sökväg till konfigurationsfilen.
 * @param st Struktur som fylls med inställningar.
 */
void load_station_settings(const char *filename, StationSettings *st);

/**
 * @brief Sparar stationsinställningar till konfigurationsfil (station.conf).
 * @param filename Sökväg till konfigurationsfilen.
 * @param st Inställningar att spara.
 * @return 0 vid framgång, -1 vid skrivfel.
 */
int save_station_settings(const char *filename, const StationSettings *st);

/**
 * @brief Slutbehandlar ett importerat QSO: formaterar fält, sätter handled=0 (ny) och beräknar QRB/DXCC.
 * @param current Det importerade QSO:t.
 * @param st Min stations inställningar.
 */
void finalize_imported_qso(QSO *current, const StationSettings *st);

/**
 * @brief Importerar och slår samman ADIF-poster från en minnesbuffert till logglistan.
 * Kontrollerar dubbletter, beräknar QRB/DXCC, sparar i databasen och sorterar kronologiskt.
 * @param content Pekare till minnesbuffert innehållande ADIF-data.
 * @param content_len Storlek på bufferten.
 * @param list Logglistan där nya QSO:n läggs till.
 * @param st Min stations inställningar.
 * @param mark_as_handled 1 om de importerade QSO:na ska markeras som hanterade (handled=1), 0 för nya.
 * @param progress_title Titel för förloppsrutan (eller NULL för tyst läge utan UI-uppritning).
 * @return Antal importerade QSO:n, eller -1 vid fel.
 */
int import_qsos_from_memory(const char *content, size_t content_len, QSOList *list,
			    const StationSettings *st, int mark_as_handled,
			    const char *progress_title);

/**
 * @brief Importerar QSO:n från en extern ADIF-fil till logglistan med dubblettkontroll.
 * @param filename Sökväg till ADIF-filen som ska importeras.
 * @param list Logglistan där nya QSO:n läggs till.
 * @param st Min stations inställningar.
 * @return Antal importerade QSO:n, eller -1 vid läsfel.
 */
int import_qsos_from_adif(const char *filename, QSOList *list, const StationSettings *st);

/**
 * @brief Exporterar QSO:n till en extern ADIF-fil (alla, markerade eller endast nya).
 * @param filename Sökväg till målfilen.
 * @param list Logglistan att exportera ifrån.
 * @param st Min stations inställningar.
 * @param export_mode Exportläge (EXPORT_MODE_ALL, EXPORT_MODE_MARKED, EXPORT_MODE_ONLY_NEW).
 * @return Antal exporterade QSO:n, eller -1 vid fel.
 */
int export_qsos_adif(const char *filename, QSOList *list, const StationSettings *st, int export_mode);

/**
 * @brief Exporterar QSO:n till en extern CSV-fil (alla, markerade eller endast nya).
 * Första raden innehåller fältnamn i samma ordning som loggraderna.
 * @param filename Sökväg till målfilen.
 * @param list Logglistan att exportera ifrån.
 * @param st Min stations inställningar.
 * @param export_mode Exportläge (EXPORT_MODE_ALL, EXPORT_MODE_MARKED, EXPORT_MODE_ONLY_NEW).
 * @return Antal exporterade QSO:n, eller -1 vid fel.
 */
int export_qsos_csv(const char *filename, QSOList *list, const StationSettings *st, int export_mode);

/**
 * @brief Metadata och tävlingskategorier för Cabrillo 3.0-export.
 */
typedef struct {
	char contest[64];         /**< CONTEST (t.ex. SAC-SSB, CQ-WW-SSB, SSA-PORTABEL) */
	char callsign[32];        /**< CALLSIGN */
	char name[64];            /**< NAME */
	char address_city[64];    /**< ADDRESS-CITY */
	char grid_locator[16];    /**< GRID-LOCATOR */
	char email[96];           /**< EMAIL */
	char club[64];            /**< CLUB */
	char operators[96];       /**< OPERATORS */
	char cat_operator[32];    /**< SINGLE-OP, MULTI-OP, CHECKLOG */
	char cat_band[16];        /**< ALL, 160M, 80M, 40M, 20M, 15M, 10M, 6M, 2M */
	char cat_power[16];       /**< HIGH, LOW, QRP */
	char cat_mode[16];        /**< SSB, CW, MIXED, FM, RTTY, DIGI */
	char cat_assisted[24];    /**< NON-ASSISTED, ASSISTED */
	char cat_station[24];     /**< FIXED, PORTABLE, MOBILE */
	char cat_transmitter[24]; /**< ONE, TWO, UNLIMITED */
	char claimed_score[32];   /**< CLAIMED-SCORE (valfritt) */
	char soapbox[128];        /**< SOAPBOX (valfri kommentar) */
} CabrilloMeta;

/**
 * @brief Initierar CabrilloMeta med stationsdata från StationSettings samt ev. sparad contest_meta.
 */
void cabrillo_meta_init_defaults(CabrilloMeta *meta, const StationSettings *st);
/**
 * @brief Samlar unika operatörssignaler ur logglistan som förslag för OPERATORS:
 * och föreslår MULTI-OP när fler än en unik operatör förekommer.
 */
void cabrillo_meta_apply_log_operators(CabrilloMeta *meta, const QSOList *list);

/**
 * @brief Sparar valda Cabrillo-parametrar till aktiv databas (contest_meta).
 */
void cabrillo_meta_save_to_db(const CabrilloMeta *meta);

/**
 * @brief Exporterar QSO-listan i Cabrillo 3.0-format (START-OF-LOG: 3.0).
 * @param filename Sökväg till målfil (.cbr / .log).
 * @param list QSO-lista att exportera.
 * @param st Stationsinställningar.
 * @param meta Cabrillo-header och kategorier.
 * @return Antal exporterade QSO-rader, eller -1 vid fel.
 */
int export_qsos_cabrillo(const char *filename, const QSOList *list,
			 const StationSettings *st, const CabrilloMeta *meta);

/**
 * @brief Synkroniserar alla ej hanterade QSO (handled == 0) direkt mot QRZ.COM Logbook API.
 * Lyckade poster markeras som hanterade (handled = 1) i minnet och SQLite/ADIF.
 * @param log_list Logglistan med QSO.
 * @param st Stationsinställningar (innehåller QRZ API-nyckel).
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusmeddelandebuffert.
 * @return Antal framgångsrikt synkade QSO, 0 om inga behövde synkas, eller negativt vid fel/saknad nyckel.
 */
int sync_unhandled_qsos_to_qrz(QSOList *log_list, const StationSettings *st,
			       char *status_msg, size_t status_sz);

/**
 * @brief Tömmer hela loggboken på disk och i minnet.
 * @param log_list Logglistan som rensas.
 * @param st Min stations inställningar.
 * @return 0 vid framgång, -1 vid fel.
 */
int clear_log_book(QSOList *log_list, const StationSettings *st);

/**
 * @brief Skapar ett standardiserat exportfilnamn: <signal>_<YYMMDD>_<HHMMSS>[_nya].<ext>.
 * @param ext Filändelse utan punkt (t.ex. "adi" eller "csv").
 */
void build_default_export_filename_with_ext(char *out, size_t out_sz,
					     const StationSettings *st, int only_new,
					     const char *ext);

/**
 * @brief Skapar ett standardiserat CSV-exportfilnamn i formatet <signal>_<YYMMDD>_<HHMMSS>[_nya].csv.
 * @param out Buffer där filnamnet skrivs.
 * @param out_sz Storlek på målbuffer.
 * @param st Min stations inställningar.
 * @param only_new 1 om endast nya QSO:n exporteras, annars 0.
 */
void build_default_export_csv_filename(char *out, size_t out_sz, const StationSettings *st, int only_new);

/**
 * @brief Fyller automatiskt i tomma CQ- och/eller ITU-zonfält utifrån signal och lokator.
 *
 * Skriver aldrig över manuellt ifyllda värden (där fältet är icke-tomt och
 * motsvarande auto_*-flagga är 0). Om auto_*-flaggan är 1 kan värdet förfinas
 * vid ändring av signal eller lokator, eller rensas om clear_if_unknown är satt.
 *
 * @param st               Stationsinställningar som uppdateras.
 * @param auto_cq          In/ut-flagga: 1 om cq_zone auto-fyllts i sessionen (får vara NULL).
 * @param auto_itu         In/ut-flagga: 1 om itu_zone auto-fyllts i sessionen (får vara NULL).
 * @param clear_if_unknown 1 om tidigare auto-ifylld zon ska tömmas när gissning saknas.
 * @param status_out       Valfri buffer för tydlig svensk statusnotis (får vara NULL).
 * @param status_sz        Storlek på statusbuffert.
 * @return 1 om minst ett zonfält ändrades, annars 0.
 */
int autofill_station_zones(StationSettings *st, int *auto_cq, int *auto_itu,
			   int clear_if_unknown,
			   char *status_out, size_t status_sz);

/**
 * @brief Visar och hanterar inställningsdialogen (F12).
 * @param st Min stations inställningar.
 * @param qso Aktuellt QSO i formuläret.
 * @param editing_index Pågående redigeringsindex (-1 vid nytt QSO).
 * @param log_list Loggbokslistan.
 * @param selected_log_pos Pekare till vald rad i loggen.
 * @param log_scroll_offset Pekare till loggens rullningsposition.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbufferten.
 */
void run_settings_modal(StationSettings *st, QSO *qso, int *editing_index,
			QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
			char *status_msg, size_t status_sz);

/**
 * @brief Byter aktiv SQLite-databas i ~/.ueilogg/ till angivet databasnamn, laddar om QSO-listan och nollställer markör/redigering.
 * @param st Stationsinställningar (uppdaterar st->db_name vid framgång).
 * @param qso Aktuellt QSO-formulär (nollställer eventuellt gammalt DB-ID).
 * @param editing_index Pekare till pågående redigeringsindex (sätts till -1).
 * @param log_list Logglistan som laddas om från den nya databasen.
 * @param selected_log_pos Pekare till vald loggrad (sätts till 0).
 * @param log_scroll_offset Pekare till loggens rullningsposition (sätts till 0).
 * @param new_db_name Önskat databasnamn (t.ex. "contest" eller "qsolog.sq3").
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbufferten.
 * @return 0 vid framgång, -1 om nya databasen inte kunde öppnas.
 */
int switch_station_database(StationSettings *st, QSO *qso, int *editing_index,
			    QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
			    const char *new_db_name, char *status_msg, size_t status_sz);

#ifdef __cplusplus
}
#endif

#endif /* SETTINGS_H */
