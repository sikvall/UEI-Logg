/**
 * @file rig_form.h
 * @brief Brygga mellan QSO-formulär och CAT: QSY, poll och on-air-status.
 */

#ifndef RIG_FORM_H
#define RIG_FORM_H

#include "contest.h"
#include "qsolog.h"
#include "rig_cat.h"
#include "settings.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Skickar asynkron QSY och sparar målfrekvens så S&P VFO-wipe kan undertryckas kort.
 * @param target_hz Målfrekvens i Hz.
 * @param rig_mode Rig-mode (kan vara NULL).
 * @return 0 vid lyckad köning, annars felkod från rig_cat_qsy_async.
 */
int rig_form_issue_qsy(double target_hz, const char *rig_mode);

/**
 * @brief Skickar QSY när användaren manuellt ändrat frekvens, band eller mode i formuläret
 * (aldrig vid redigering av ett befintligt QSO).
 */
void rig_qsy_from_form(const QSO *current_qso, const StationSettings *station,
		       int left_field, int editing_index, int field_was_edited,
		       char *status_msg, size_t status_sz);

/**
 * @brief Pollar senaste CAT-tillståndet och uppdaterar formuläret.
 * Skriver aldrig över fält vid redigering av ett befintligt QSO (editing_index >= 0),
 * men återställer radions live-frekvens direkt när redigeringen avslutas.
 */
void poll_rig_cat_updates(QSO *current_qso, StationSettings *station,
			  FocusMode focus_mode, int active_field,
			  int field_fresh, int editing_index,
			  int *prev_editing_index, uint64_t *last_rig_seq);

/**
 * @brief Sprider stationens aktuella OP/band/frekvens/tävling till anslutna peers.
 *
 * HELLO bär startvärdena, men rutan "I luften" i visningsläget läser därefter
 * bara PEER_STATUS. Oförändrade värden skickas inte om. Visningsläget annonserar
 * inget. Halvfärdig frekvensinmatning och redigering av loggat QSO är inte
 * "i luften" när ingen radio är ansluten.
 */
void publish_on_air_status(int display_mode, const StationSettings *st,
			   const QSO *qso, int editing_index,
			   FocusMode focus_mode, int active_field, int field_fresh,
			   const ContestState *contest, const RigSnapshot *snap);

/**
 * @brief Undertrycker S&P VFO-wipe medan en programmatisk QSY fortfarande pågår.
 * Rensar pending när VFO nått målet (±500 Hz) eller timeout gått ut.
 * @param current_freq_hz Aktuell VFO-frekvens i Hz.
 * @return 1 om wipe ska undertryckas denna cykel, annars 0.
 */
int rig_form_pending_qsy_blocks_wipe(double current_freq_hz);

#ifdef __cplusplus
}
#endif

#endif /* RIG_FORM_H */
