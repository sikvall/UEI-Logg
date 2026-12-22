/**
 * @file main_loop.h
 * @brief Privat brygga mellan huvudloopen och tangent-/mushanterarna.
 *
 * main() äger tillståndet. AppLoopCtx bär bara pekare till de fält
 * hanterarna faktiskt läser och skriver – inte hela programmet.
 */

#ifndef MAIN_LOOP_H
#define MAIN_LOOP_H

#include "settings.h"
#include "tui.h"
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vad huvudloopen ska göra efter en tangenthanterare.
 */
typedef enum {
	APP_INPUT_NEXT = 0, /**< Nyckeln är inte förbrukad; prova nästa hanterare. */
	APP_INPUT_CONTINUE, /**< Nyckeln är hanterad; börja nästa varv i loopen. */
	APP_INPUT_BREAK     /**< Avsluta huvudloopen (F10 eller Ctrl+Q). */
} AppInputAction;

/**
 * @brief Pekare och per-tangentvärden som fokus- och tangethanterna delar.
 *
 * Skalärer och structar som main() äger ligger bakom pekare så att
 * tilldelningar syns i loopen. Teckenbuffertar är pekare till main():s
 * arrayer tillsammans med deras storlek (sizeof på pekaren är fel).
 */
typedef struct AppLoopCtx {
	int *ch;
	wint_t wch;
	int input_res;
	const char *active_filter;
	int c_is_dupe;

	MainScreenView *view;
	int *cur_y;
	int *cur_x;

	int *display_mode;
	StationSettings *station;
	QSO *current_qso;
	QSOList *log_list;
	ContestState *contest;
	FocusMode *focus_mode;
	FocusMode *prev_focus_mode;
	int *active_field;
	int *band_selecting;
	int *preferred_col;
	int *field_cursor_pos;
	int *field_fresh;
	int *editing_index;
	int *edit_from_log;
	int *time_frozen;
	int *selected_log_pos;
	int *log_scroll_offset;
	int *selected_cluster_pos;
	int *cluster_scroll_offset;
	UiDoubleClickState *log_dbl;

	char *search_filter;
	size_t search_sz;
	char *last_lookup_call;
	size_t lookup_sz;
	char *status_msg;
	size_t status_sz;
	char *current_qrb;
	size_t qrb_sz;
	char *current_quj;
	size_t quj_sz;
	char *contest_sent;
	size_t sent_sz;
	char *contest_rcvd;
	size_t rcvd_sz;

	int *contest_sent_cursor_after_nr;
	int *contest_reserved_nr;
	int *display_auto_contest;
	DisplayHighlightTracker *display_hl;
	int *need_redraw;
} AppLoopCtx;

/**
 * @brief Initierar Display Mode-highlights från QSO som loggats inom senaste minuten.
 */
void seed_display_highlights_from_log(DisplayHighlightTracker *tr, const QSOList *list);

/**
 * @brief Returnerar nästa eller föregående fält i Contest Modes fältordning.
 */
int contest_step_field(int cur_field, int dir);

/**
 * @brief Väljer aktiv loggfiltersträng (sökfält, eller auto-filter på call i DX-läge).
 */
const char *get_effective_log_filter(const char *search_filter,
				    const StationSettings *station,
				    const QSO *qso,
				    int contest_enabled);

/**
 * @brief 1 när auto-filtret på inskriven signal ska söka hela loggen.
 */
int log_call_filter_uses_full_log(const char *search_filter,
				  const StationSettings *station,
				  const QSO *qso,
				  int contest_enabled);

/**
 * @brief Normaliserar, sparar och skickar ev. CAT-QSY när användaren lämnar ett fält i Contest Mode.
 */
void contest_commit_field_on_leave(QSO *qso, int leaving_field, int field_was_edited,
				  int editing_index, ContestState *cs,
				  StationSettings *st, const QSOList *log_list,
				  char *contest_sent, size_t sent_sz,
				  char *contest_rcvd, size_t rcvd_sz,
				  char *status_msg, size_t status_sz);

/**
 * @brief Flyttar fokus från inmatningsrutan till QSO-listan om minst en loggrad finns synlig.
 * @return 1 om fokus flyttades till FOCUS_LOG, annars 0.
 */
int enter_log_focus_from_input(const QSOList *log_list, const StationSettings *station,
			      const QSO *current_qso, const char *search_filter,
			      int contest_enabled, FocusMode *focus_mode,
			      int *selected_log_pos, int *log_scroll_offset,
			      char *status_msg, size_t status_sz);

/**
 * @brief Förbereder Sänt/Mott-buffertar och nästa löpnummer inför ett nytt Contest-QSO.
 */
void contest_prepare_new_entry(ContestState *cs, const StationSettings *st,
			      const QSOList *list, const QSO *qso,
			      char *sent_buf, size_t sent_sz,
			      char *rcvd_buf, size_t rcvd_sz,
			      int *cursor_after_nr);

/**
 * @brief Loggar ett sparat QSO vid index qso_idx direkt mot QRZ.COM Logbook API.
 * @return 1 vid lyckad loggning, annars 0.
 */
int log_qso_to_qrz(int qso_idx, const MainScreenView *view,
		  char *status_msg, size_t status_sz);

/**
 * @brief Mushantering på huvudskärmen. Kan skriva om ctx->ch och släppa vidare nyckeln.
 */
AppInputAction main_input_mouse(AppLoopCtx *ctx);

/**
 * @brief Globala funktionstangenter (Ctrl+V, Ctrl+E, Esc, F-tangenter, klusterkommandon, F12).
 */
AppInputAction main_input_global(AppLoopCtx *ctx);

/**
 * @brief Tangenter när fokus ligger i DX-klustret.
 */
AppInputAction main_input_cluster(AppLoopCtx *ctx);

/**
 * @brief Tangenter när fokus ligger i loggraderna.
 */
AppInputAction main_input_log(AppLoopCtx *ctx);

/**
 * @brief Tangenter i inmatningsrutan. Contest-flödet delegeras till main_input_contest().
 */
AppInputAction main_input_form(AppLoopCtx *ctx);

/**
 * @brief Contest Modes snabba 3-facksflöde (OVR, Space/Tab/Backspace, pilar).
 */
AppInputAction main_input_contest(AppLoopCtx *ctx);

#ifdef __cplusplus
}
#endif

#endif /* MAIN_LOOP_H */
