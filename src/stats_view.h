/**
 * @file stats_view.h
 * @brief Utökad statistikberäkning och separat helskärmsvy (Ctrl+A) för UEI-Logg.
 */

#ifndef STATS_VIEW_H
#define STATS_VIEW_H

#include "qsolog.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STATS_MAX_BANDS 24
#define STATS_MAX_TOP_DXCC 10
#define STATS_MAX_OPERATORS 32

/**
 * @brief Trafiksättskolumner i band-/mode-matrisen.
 */
typedef enum {
	SMODE_SSB = 0,
	SMODE_CW,
	SMODE_AM,
	SMODE_FM,
	SMODE_FT8,
	SMODE_FT4,
	SMODE_RTTY,
	SMODE_OTHER,
	SMODE_COUNT
} StatsModeCol;

/**
 * @brief Kontinenter för WAC-diplom.
 */
typedef enum {
	SWAC_EU = 0,
	SWAC_NA,
	SWAC_SA,
	SWAC_AF,
	SWAC_AS,
	SWAC_OC,
	SWAC_COUNT
} StatsContinent;

/**
 * @brief Bandrad i band-/mode-matrisen.
 */
typedef struct {
	char band[16];
	int qsos;
	int dxcc;
	int modes[SMODE_COUNT];
} StatsBandRow;

/**
 * @brief Tidsperiodrad (ISO-vecka, månad eller år).
 */
typedef struct {
	char label[16];
	int qsos;
	int unique_calls;
	int dxcc;
} StatsPeriodRow;

/**
 * @brief Topplisterad för mest körda DXCC-länder.
 */
typedef struct {
	char dxcc[64];
	int qsos;
} StatsDxccTopRow;

/**
 * @brief Fördelning av antal QSO per operatörssignal (OP).
 */
typedef struct {
	char op[32];
	int qsos;
} StatsOperatorRow;

/**
 * @brief Komplett utökad loggstatistik (med stöd för års-/bandfilter, diplom, streaks & logghälsa).
 */
typedef struct {
	int total_qsos;
	int unique_calls;
	int unique_dxcc;
	int unique_grids;
	int unique_band_dxcc;
	int avg_qrb_km;
	int max_qrb_km;
	char max_qrb_call[32];
	char max_qrb_band[16];
	char max_qrb_mode[16];
	char max_qrb_grid[16];

	StatsBandRow bands[STATS_MAX_BANDS];
	int band_count;
	int mode_totals[SMODE_COUNT];

	int weekday_qsos[7];   /**< 0=Måndag .. 6=Söndag */
	int best_weekday;      /**< 0..6 eller -1 om inga giltiga datum */
	int hour_qsos[24];     /**< 00..23 UTC */

	StatsPeriodRow *weeks;
	int week_count;
	StatsPeriodRow *months;
	int month_count;
	StatsPeriodRow *years;
	int year_count;

	StatsDxccTopRow top_dxcc[STATS_MAX_TOP_DXCC];
	int top_dxcc_count;

	/* Aktivitetsrekord & Streaks */
	int active_days;
	double avg_qsos_per_active_day;
	int best_day_qsos;
	char best_day_date[16];
	int longest_streak_days;
	char longest_streak_start[16];
	char longest_streak_end[16];
	int current_streak_days;

	/* Diplom & utmärkelser */
	uint8_t cqz_worked[41];     /**< Index 1..40: 1 om CQ-zonen är körd */
	int waz_count;              /**< Antal körda CQ-zoner (0..40) */
	int wac_qsos[SWAC_COUNT];   /**< Antal QSO per kontinent (EU, NA, SA, AF, AS, OC) */
	int wac_count;              /**< Antal körda kontinenter (0..6) */
	int sm_district_qsos[8];    /**< Antal QSO per svenskt distrikt SM0..SM7 */
	int sm_district_count;      /**< Antal körda SM-distrikt (0..8) */
	int dxcc_100_bands;         /**< Antal band med >= 100 körda DXCC */

	/* Logg- & synkstatus */
	int qrz_synced_qsos;
	int handled_qsos;
	int missing_grid_qsos;
	int missing_qrb_qsos;
	int missing_dxcc_qsos;

	/* Operatörsfördelning (OP) */
	StatsOperatorRow operators[STATS_MAX_OPERATORS];
	int operator_count;
} ExtendedLogStats;

/**
 * @brief Returnerar veckodag (0=Måndag .. 6=Söndag) för datum i format YYYY-MM-DD, eller -1 vid fel.
 */
int stats_date_to_weekday_mon0(const char *yyyy_mm_dd);

/**
 * @brief Beräknar ISO-8601-år och ISO-vecka (1..53) för datum YYYY-MM-DD.
 * @return 1 vid framgång, 0 vid ogiltigt datum.
 */
int stats_date_to_iso_week(const char *yyyy_mm_dd, int *iso_year, int *iso_week);

/**
 * @brief Beräknar fullständig utökad loggstatistik ur en QSO-lista (utan filter).
 */
void compute_extended_stats(const QSOList *list, ExtendedLogStats *out);

/**
 * @brief Beräknar utökad loggstatistik filtrerad på valfritt år (t.ex. "2026") och/eller band (t.ex. "20 m").
 * Passera NULL eller "" för att inte filtrera på respektive dimension.
 */
void compute_extended_stats_filtered(const QSOList *list,
				     const char *year_filter,
				     const char *band_filter,
				     ExtendedLogStats *out);

/**
 * @brief Som compute_extended_stats_filtered(), men låter QSO utan lagrad operator_call
 * räknas under default_op (t.ex. stationens anropssignal).
 */
void compute_extended_stats_filtered_ex(const QSOList *list,
					const char *year_filter,
					const char *band_filter,
					const char *default_op,
					ExtendedLogStats *out);

/**
 * @brief Frigör dynamiskt allokerade periodtabeller i ExtendedLogStats.
 */
void free_extended_stats(ExtendedLogStats *stats);

/**
 * @brief Exporterar aktuell statistik som en strukturerad Markdown-/textrapport.
 * @return 0 vid framgång, -1 vid filfel.
 */
int export_statistics_report(const char *filename,
			     const ExtendedLogStats *stats,
			     const StationSettings *station,
			     const char *year_filter,
			     const char *band_filter);

/**
 * @brief Visar den separata flikbaserade statistikskärmen i ncurses (Ctrl+A).
 */
void show_statistics_view(const QSOList *log_list, const StationSettings *station);

#ifdef __cplusplus
}
#endif

#endif /* STATS_VIEW_H */
