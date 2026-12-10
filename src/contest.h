/**
 * @file contest.h
 * @brief Tävlingsmotor (Contest Mode) för UEI-Logg — ren C11-logik utan ncurses-beroende.
 *
 * Hanterar inläsning och validering av .contest-regelfiler i ~/.ueilogg/contests/,
 * malltolkning (SENT/RCVD), automatiskt löpnummer (NR), DUPE- och multiplikatorkontroll,
 * Auto-fill, Check Partial, live-poängberäkning samt persistens i SQLite-tabellen contest_meta.
 */

#ifndef CONTEST_H
#define CONTEST_H

#include "qsolog.h"
#include <stddef.h>
#include <stdint.h>

#define CONTEST_MAX_BANDS 16
#define CONTEST_MAX_MODES 16
#define CONTEST_MAX_TOKENS 12
#define CONTEST_MAX_PARTIAL 6

/**
 * @brief Dubblettregel för en tävling.
 */
typedef enum {
	CONTEST_DUPE_BAND_MODE = 0, /**< En gång per band och trafiksätt */
	CONTEST_DUPE_BAND      = 1, /**< En gång per band oavsett mode */
	CONTEST_DUPE_ONCE      = 2  /**< Endast en gång i hela tävlingen */
} ContestDupeRule;

/**
 * @brief Multiplikatorregel för en tävling.
 */
typedef enum {
	CONTEST_MULT_NONE          = 0, /**< Inga multiplikatorer */
	CONTEST_MULT_DXCC_BAND     = 1, /**< Unika DXCC per band */
	CONTEST_MULT_GRID4         = 2, /**< Unika 4-teckens lokatorrutor */
	CONTEST_MULT_EXCH_BAND     = 3, /**< Unikt utbyte per band */
	CONTEST_MULT_CQZ_BAND      = 4, /**< Unika CQ-zoner per band */
	CONTEST_MULT_DXCC_CQZ_BAND = 5  /**< Både DXCC/band och CQ-zon/band (CQ WW) */
} ContestMultRule;

/**
 * @brief Poängberäkningsmodell för en tävling.
 */
typedef enum {
	CONTEST_SCORE_NONE         = 0,
	CONTEST_SCORE_QSO_ONLY     = 1,
	CONTEST_SCORE_QSO_X_MULT   = 2,
	CONTEST_SCORE_AM_TEST      = 3, /**< 1 p fast, 2 p /P (x2 vid egen /P) */
	CONTEST_SCORE_CQWW         = 4, /**< 3 p annan kontinent, 1 p annat land, x mult */
	CONTEST_SCORE_NAC_KM_GRID4 = 5, /**< 1 p/km + 500 p/ny 4-teckens lokator */
	CONTEST_SCORE_SAC_SCAND    = 6, /**< 2 p EU, 3 p DX, x DXCC/band */
	CONTEST_SCORE_SMP_10KM_PWR = 7  /**< 1 p per påbörjad 10 km x effektklass (1-4) */
} ContestScoreModel;

/**
 * @brief Operatörsläge i Contest Mode (växlas med Ctrl+R).
 */
typedef enum {
	CONTEST_WORK_RUN = 0, /**< RUN (ropar CQ på fast frekvens) */
	CONTEST_WORK_SP  = 1  /**< S&P (Search & Pounce, VFO-wipe aktiverad) */
} ContestWorkMode;

/**
 * @brief Inläst och validerad tävlingsprofil (.contest-fil).
 */
typedef struct {
	char id[64];
	char name[96];
	char filename[128];
	char bands[CONTEST_MAX_BANDS][16];
	int  band_count;
	char modes[CONTEST_MAX_MODES][16];
	int  mode_count;
	char default_band[16];
	char default_mode[16];
	char sent_tpl[96];
	char rcvd_tpl[96];
	char my_exch[64];
	ContestDupeRule   dupe_rule;
	ContestMultRule   mult_rule;
	ContestScoreModel score_model;
	int has_nr_sent;
	int has_grid_rcvd;
	int has_cqz_rcvd;
} ContestRule;

/**
 * @brief Aktivt tävlingstillstånd för öppen loggdatabas.
 */
typedef struct {
	int  enabled;          /**< 0 = DX-mode (normal), 1 = Contest-mode */
	char rule_file[128];   /**< Basnamn för vald .contest-fil */
	ContestRule rule;      /**< Aktiv inläst tävlingsregel */
	int  work_mode;        /**< CONTEST_WORK_RUN eller CONTEST_WORK_SP */
	char my_exch[64];      /**< Eget fast utbyte (override från contest_meta) */
	char my_call[32];      /**< Valfri tillfällig portabel signal (override) */
	char my_grid[16];      /**< Valfri tillfällig portabel lokator (override) */
	char my_qth[64];       /**< Valfritt tillfälligt portabelt QTH (override) */
	int  next_nr;          /**< Nästa löpnummer (max(NR) + 1) */
	int  overwrite_mode;   /**< 1 = Överskrivning (default i Contest), 0 = Insert */
} ContestState;

/**
 * @brief Realtidsstatistik för Contest-statistikrutan.
 */
typedef struct {
	int total_qsos;
	int total_mults;
	long long total_score;
	int rate_10m;
	int rate_60m;
	int band_qsos[CONTEST_MAX_BANDS];
} ContestStats;

/**
 * @brief Resultat av Check Partial & "Körd på"-sökning.
 */
typedef struct {
	char matches[CONTEST_MAX_PARTIAL][24];
	char match_bands[CONTEST_MAX_PARTIAL][32];
	int  match_count;
	char worked_bands[96];
} ContestCheckPartial;

void contest_state_init(ContestState *cs);
int  contest_rule_load_file(const char *path, ContestRule *rule, char *err_buf, size_t err_sz);
int  contest_list_rule_files(char names[][128], int max_names);

int  contest_state_load_from_db(ContestState *cs, const QSOList *list);
int  contest_state_save_to_db(const ContestState *cs);

const char *contest_effective_call(const ContestState *cs, const StationSettings *st);
const char *contest_effective_grid(const ContestState *cs, const StationSettings *st);
const char *contest_effective_qth(const ContestState *cs, const StationSettings *st);
const char *contest_effective_exch(const ContestState *cs);

const char *contest_default_rst_for_mode(const char *mode);
int  contest_band_allowed(const ContestRule *rule, const char *band);
int  contest_mode_allowed(const ContestRule *rule, const char *mode);
int  contest_compute_next_nr(const QSOList *list);

void contest_format_sent(const ContestState *cs, const StationSettings *st,
			 const char *mode, int nr,
			 char *out, size_t out_sz, int *cursor_after_nr);
void contest_update_sent_rst_for_mode(const ContestRule *rule, const char *mode,
				      char *sent_buf, size_t buf_sz);

void contest_parse_sent(const ContestRule *rule, const char *mode,
			const char *sent_text, QSO *qso);
void contest_parse_rcvd(const ContestRule *rule, const char *mode,
			const char *rcvd_text, QSO *qso, const char *my_grid);

void contest_format_qso_sent(const ContestRule *rule, const QSO *qso, char *out, size_t out_sz);
void contest_format_qso_rcvd(const ContestRule *rule, const QSO *qso, char *out, size_t out_sz);
void contest_format_hint(const char *tpl, const char *current_input, char *out, size_t out_sz);

int  contest_is_dupe(const ContestRule *rule, const QSOList *list,
		     const char *call, const char *band, const char *mode, int64_t ignore_id);
int  contest_is_new_mult(const ContestRule *rule, const QSOList *list,
			 const char *call, const char *band, const char *dxcc,
			 const char *grid, const char *cqz, const char *srx);
int  contest_autofill(const ContestRule *rule, const QSOList *list,
		      const char *call, const char *mode, char *rcvd_out, size_t rcvd_sz);
void contest_check_partial(const QSOList *list, const char *prefix, ContestCheckPartial *out);
void contest_compute_stats(const ContestState *cs, const StationSettings *st,
			   const QSOList *list, ContestStats *stats);

#endif /* CONTEST_H */
