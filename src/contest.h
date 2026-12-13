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

/**
 * @brief Nollställer ett ContestState till standardvärden (DX-läge, RUN, överskrivningsläge på).
 * @param cs Tävlingsstatus att initiera.
 */
void contest_state_init(ContestState *cs);

/**
 * @brief Läser in och validerar en tävlingsregelfil (.contest) från disk.
 * @param path    Fullständig sökväg till .contest-filen.
 * @param rule    Målstruktur som fylls med tolkade tävlingsregler.
 * @param err_buf Valfri buffert för felmeddelande med filnamn:radnummer (kan vara NULL).
 * @param err_sz  Storlek på err_buf.
 * @return 0 vid framgång, -1 vid läs- eller valideringsfel.
 */
int  contest_rule_load_file(const char *path, ContestRule *rule, char *err_buf, size_t err_sz);

/**
 * @brief Listar tillgängliga .contest-regelfiler i ~/.ueilogg/contests/ i bokstavsordning.
 * @param names     Array som fylls med filnamn (basnamn).
 * @param max_names Maximalt antal namn som får plats i names.
 * @return Antal hittade regelfiler.
 */
int  contest_list_rule_files(char names[][128], int max_names);

/**
 * @brief Laddar sparat tävlingstillstånd från aktiv SQLite-databas (contest_meta).
 * @param cs   Målstruktur för tävlingstillstånd.
 * @param list Befintlig QSO-lista som används för att beräkna nästa löpnummer (next_nr).
 * @return 0 vid framgång, -1 om databasen inte är öppen.
 */
int  contest_state_load_from_db(ContestState *cs, const QSOList *list);

/**
 * @brief Sparar aktivt tävlingstillstånd till öppen SQLite-databas (contest_meta).
 * @param cs Tävlingsstatus att spara.
 * @return 0 vid framgång, -1 vid databasfel.
 */
int  contest_state_save_to_db(const ContestState *cs);

/** @brief Returnerar effektiv egen signal (tävlingens override om satt, annars stationens). */
const char *contest_effective_call(const ContestState *cs, const StationSettings *st);
/** @brief Returnerar effektiv egen Maidenhead-lokator (tävlingens override om satt, annars stationens). */
const char *contest_effective_grid(const ContestState *cs, const StationSettings *st);
/** @brief Returnerar effektivt eget QTH (tävlingens override om satt, annars stationens). */
const char *contest_effective_qth(const ContestState *cs, const StationSettings *st);
/** @brief Returnerar effektivt eget utbyte (tävlingens override om satt, annars regelfilens MY_EXCH). */
const char *contest_effective_exch(const ContestState *cs);

/** @brief Returnerar standard-RST för ett givet trafiksätt ("599" för CW/RTTY/DATA, annars "59"). */
const char *contest_default_rst_for_mode(const char *mode);
/** @brief Kontrollerar om angivet band är tillåtet enligt tävlingsregeln (1 = tillåtet, 0 = otillåtet). */
int  contest_band_allowed(const ContestRule *rule, const char *band);
/** @brief Kontrollerar om angivet trafiksätt är tillåtet enligt tävlingsregeln (1 = tillåtet, 0 = otillåtet). */
int  contest_mode_allowed(const ContestRule *rule, const char *mode);
/** @brief Beräknar nästa löpnummer som max(befintligt sändnummer) + 1 (minst 1). */
int  contest_compute_next_nr(const QSOList *list);
int  contest_compute_next_nr_for_rule(const ContestRule *rule, const QSOList *list);

/**
 * @brief Formaterar förifyllt Sänt-utbyte enligt SENT-mallen (t.ex. "59 001" eller "599 14").
 * @param cs              Aktivt tävlingstillstånd.
 * @param st              Stationsinställningar.
 * @param mode            Aktuellt trafiksätt (styr 59 vs 599).
 * @param nr              Löpnummer att infoga för NR-platsen.
 * @param out             Utdatabuffert för formaterat Sänt-fält.
 * @param out_sz          Storlek på out.
 * @param cursor_after_nr Valfri utdatapekare för lämplig markörposition efter NR (kan vara NULL).
 */
void contest_format_sent(const ContestState *cs, const StationSettings *st,
			 const char *mode, int nr,
			 char *out, size_t out_sz, int *cursor_after_nr);

/**
 * @brief Uppdaterar RST-delen (59 <-> 599) i ett redan förifyllt Sänt-fält vid modebyte med bibehållet NR.
 * @param rule     Aktiv tävlingsregel.
 * @param mode     Nytt trafiksätt.
 * @param sent_buf Sänt-buffert som uppdateras på plats.
 * @param buf_sz   Storlek på sent_buf.
 */
void contest_update_sent_rst_for_mode(const ContestRule *rule, const char *mode,
				      char *sent_buf, size_t buf_sz);

/**
 * @brief Tolkar inmatad Sänt-sträng enligt SENT-mallen och fyller qso->rst_sent och qso->stx.
 * @param rule      Aktiv tävlingsregel.
 * @param mode      Trafiksätt (används som fallback för utelämnad RST).
 * @param sent_text Användarens inmatade Sänt-text.
 * @param qso       QSO-post som uppdateras.
 */
void contest_parse_sent(const ContestRule *rule, const char *mode,
			const char *sent_text, QSO *qso);

/**
 * @brief Tolkar inmatad Mott-sträng enligt RCVD-mallen och fyller RST, SRX, lokator, CQ-zon och QRB.
 * @param rule      Aktiv tävlingsregel.
 * @param mode      Trafiksätt (används som fallback för utelämnad RST).
 * @param rcvd_text Användarens inmatade Mott-text.
 * @param qso       QSO-post som uppdateras.
 * @param my_grid   Egen lokator för automatisk QRB-beräkning när GRID ingår i mallen.
 */
void contest_parse_rcvd(const ContestRule *rule, const char *mode,
			const char *rcvd_text, QSO *qso, const char *my_grid);

/** @brief Slår ihop qso->rst_sent och qso->stx enligt SENT-mallen för loggvisning och redigering. */
void contest_format_qso_sent(const ContestRule *rule, const QSO *qso, char *out, size_t out_sz);
/** @brief Slår ihop qso->rst_rcvd och qso->srx enligt RCVD-mallen för loggvisning och redigering. */
void contest_format_qso_rcvd(const ContestRule *rule, const QSO *qso, char *out, size_t out_sz);
/** @brief Bygger en hjälptext som markerar nästa förväntade fält i en utbytesmall. */
void contest_format_hint(const char *tpl, const char *current_input, char *out, size_t out_sz);

/**
 * @brief Kontrollerar om en anropssignal är en dubblett enligt tävlingens DUPE_RULE.
 * @param rule      Aktiv tävlingsregel.
 * @param list      Befintlig QSO-lista.
 * @param call      Anropssignal att kontrollera.
 * @param band      Aktuellt band.
 * @param mode      Aktuellt trafiksätt.
 * @param ignore_id Databas-ID att ignorera vid redigering av befintligt QSO (0 för nytt QSO).
 * @return 1 om dubblett, annars 0.
 */
int  contest_is_dupe(const ContestRule *rule, const QSOList *list,
		     const char *call, const char *band, const char *mode, int64_t ignore_id);

/**
 * @brief Kontrollerar om QSO:t ger en ny multiplikator enligt tävlingens MULT_RULE.
 * @return 1 om ny multiplikator, annars 0.
 */
int  contest_is_new_mult(const ContestRule *rule, const QSOList *list,
			 const char *call, const char *band, const char *dxcc,
			 const char *grid, const char *cqz, const char *srx);

/**
 * @brief Förifyller Mott-utbytet utifrån tidigare loggade QSO med samma motstation.
 * @return 1 om något fält kunde förifyllas, annars 0.
 */
int  contest_autofill(const ContestRule *rule, const QSOList *list,
		      const char *call, const char *mode, char *rcvd_out, size_t rcvd_sz);

/**
 * @brief Utför Check Partial (partiell signalsökning) och samlar vilka band exakt signal redan körts på.
 */
void contest_check_partial(const QSOList *list, const char *prefix, ContestCheckPartial *out);

/**
 * @brief Beräknar realtidsstatistik för pågående tävling (QSO, multiplikatorer, poäng, rate och bandfördelning).
 */
void contest_compute_stats(const ContestState *cs, const StationSettings *st,
			   const QSOList *list, ContestStats *stats);

/**
 * @brief Beräknar poäng och dubblettstatus för varje enskilt QSO i logglistan
 * utifrån aktiv tävlingsregels SCORE- och DUPE_RULE-regler.
 *
 * @param cs          Aktivt tävlingstillstånd.
 * @param st          Stationsinställningar (för egen signal/lokator/CQ-zon).
 * @param list        Logglistan med QSO:n.
 * @param points_out  Array (längd >= list->count) som fylls med poäng per QSO (0 för dubbletter).
 * @param is_dupe_out Valfri array (längd >= list->count) som sätts till 1 för dubbletter, annars 0.
 */
void contest_compute_row_points(const ContestState *cs, const StationSettings *st,
				const QSOList *list, int *points_out, int *is_dupe_out);

#endif /* CONTEST_H */
