/**
 * @file greyline.h
 * @brief Lokal grålinje- och solberäkning från Maidenhead-lokator och UTC.
 *
 * Grålinje för HF är när D-skiktet på 80 km ligger i skugga medan
 * F-skiktet på 150–300 km fortfarande är belyst.
 */

#ifndef GREYLINE_H
#define GREYLINE_H

#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/** D-skiktets höjd i km. */
#define GREYLINE_D80_KM    80.0
/** Undre F-skiktets höjd i km (F1). */
#define GREYLINE_F150_KM  150.0
/** Övre F-skiktets höjd i km. */
#define GREYLINE_F300_KM  300.0

/**
 * @brief Grålinjetillstånd för operatörens QTH.
 */
typedef enum {
	GREYLINE_INVALID = 0, /**< Ogiltig eller saknad lokator */
	GREYLINE_DAY,         /**< D80 belyst */
	GREYLINE_GL150,       /**< D80 mörkt, F150 belyst */
	GREYLINE_GL300,       /**< D80 mörkt, F300 belyst, F150 mörkt */
	GREYLINE_NIGHT        /**< F300 mörkt */
} GreylineState;

/**
 * @brief Resultat från greyline_compute().
 */
typedef struct {
	int valid;                 /**< 1 om beräkningen lyckades */
	GreylineState state;       /**< Dag, GL150, GL300 eller natt */
	double elevation_deg;      /**< Solhöjd i grader */
	int d80_lit;               /**< 1 om D-skiktet på 80 km är belyst */
	int f150_lit;              /**< 1 om F-skiktet på 150 km är belyst */
	int f300_lit;              /**< 1 om F-skiktet på 300 km är belyst */
	int d80_always_lit;        /**< 1 om D80 förblir belyst hela dygnet */
	int f300_never_lit;        /**< 1 om F300 aldrig tänds under dygnet */
	int has_ground_sr;         /**< 1 om mark-soluppgång finns */
	int has_ground_ss;         /**< 1 om mark-solnedgång finns */
	char sunrise_utc[8];       /**< Mark-sunrise som HH:MM UTC, eller "-" */
	char sunset_utc[8];        /**< Mark-sunset som HH:MM UTC, eller "-" */
	int remain_min;            /**< Minuter till grålinjens slut/början, eller -1 */
	int greyline_active;       /**< 1 om tillståndet är GL150 eller GL300 */
} GreylineInfo;

/**
 * @brief Depressionvinkel för ett skikt på given höjd.
 *
 * α(H) = arccos((R+S)/(R+H)) med R = 6371 km och skärmhöjd S = 30 km.
 * Skiktet är belyst när solhöjden är större än −α(H).
 *
 * @param height_km Skikthöjd i kilometer.
 * @return Depressionvinkel i grader.
 */
double greyline_layer_depression_deg(double height_km);

/**
 * @brief Beräknar solhöjd, skiktbelysning, grålinjetillstånd och tid kvar.
 * @param locator Maidenhead-lokator (4, 6 eller 8 tecken).
 * @param utc UTC-tidpunkt.
 * @param out Resultatstruktur.
 * @return 1 vid giltig lokator, annars 0.
 */
int greyline_compute(const char *locator, time_t utc, GreylineInfo *out);

/**
 * @brief Hämtar grålinjedata för aktuell UTC-minut.
 *
 * Beräkningen görs vid minutens början och återanvänds tills UTC-minuten
 * eller lokatorn ändras. Tid kvar räknas därmed ned i takt med UTC-klockan.
 *
 * @param locator Maidenhead-lokator (4, 6 eller 8 tecken).
 * @param utc UTC-tidpunkt.
 * @param out Resultatstruktur.
 * @return 1 vid giltig lokator, annars 0.
 */
int greyline_get(const char *locator, time_t utc, GreylineInfo *out);

#ifdef __cplusplus
}
#endif

#endif /* GREYLINE_H */
