/**
 * @file local_spot.h
 * @brief Lokal spottinglista som delas över LAN och aldrig går till ett DX-kluster.
 */

#ifndef LOCAL_SPOT_H
#define LOCAL_SPOT_H

#include "dxcluster.h"
#include "qsolog.h"
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_LOCAL_SPOTS 256
#define LOCAL_SPOT_HIGHLIGHT_SEC 180
#define LOCAL_SPOT_TTL_SEC 1800

/**
 * @brief Nollställer den lokala spottinglistan.
 */
void local_spot_init(void);

/**
 * @brief Lägger till eller uppdaterar en lokal spot och köar den för LAN-sändning.
 * @param call Anropssignal.
 * @param freq_khz Frekvens i kHz.
 * @param spotter Den som spottade.
 * @param comment Kommentar eller mode.
 * @param time_str UTC-tid, till exempel "1205Z".
 */
void local_spot_add(const char *call, double freq_khz, const char *spotter,
		    const char *comment, const char *time_str);

/**
 * @brief Lägger in en spot som kom via LAN. Skickas inte vidare.
 * @param received_at Avsändarens tidsstämpel. 0 betyder aktuell tid.
 */
void local_spot_note_lan(const char *call, double freq_khz, const char *spotter,
			 const char *comment, const char *time_str, const char *band,
			 time_t received_at);

/**
 * @brief Tar nästa lokala spot som ska speglas på LAN.
 * @return 1 om en spot fanns.
 */
int local_spot_pop_lan(DxSpot *out);

/**
 * @brief Hämtar synliga spots: inte äldre än 30 minuter, lägst frekvens först.
 * I DX-läge ligger en spot kvar tills signalen körs på samma band i samma
 * minut som spotten eller senare, eller tills timeout. En tidigare körning
 * på samma band lämnar spotten synlig så att den kan gråas. Körning på
 * annat band döljer den inte.
 * I Contest Mode ligger spotten kvar så att DUPE kan färgas per band.
 * @param log_list Loggen som avgör vilka signaler som redan är körda. Får vara NULL.
 * @param contest_mode 1 om Contest Mode är aktivt.
 */
int local_spot_get_spots(DxSpot *out_spots, int max_out, const char *band_filter,
			 const QSOList *log_list, int contest_mode, int *out_count);

/**
 * @brief Hämtar alla ännu giltiga spots för LAN-återspelning, även redan loggade.
 */
int local_spot_get_live(DxSpot *out_spots, int max_out, int *out_count);

/**
 * @brief 1 om spotten är högst 3 minuter gammal.
 */
int local_spot_is_new(const DxSpot *spot, time_t now);

/**
 * @brief Tar bort spots vars signal loggats på samma band i QSO-minuten eller senare.
 * QSO-tiden är HH:MM, så hela minuten räknas. Används i DX-läge.
 * Körning på annat band lämnar spotten kvar.
 * @return Antal borttagna poster.
 */
int local_spot_drop_logged(const QSOList *log_list);

/**
 * @brief Tar bort spotten om signalen just körts på samma band som spotten.
 * @param call Anropssignal.
 * @param band Band för det loggade QSO:t.
 * @return 1 om en spot togs bort.
 */
int local_spot_forget_call(const char *call, const char *band);

/**
 * @brief Tar bort spots äldre än 30 minuter.
 * @return Antal borttagna poster.
 */
int local_spot_expire(time_t now);

/**
 * @brief Tömmer listan.
 */
void local_spot_clear(void);

/**
 * @brief Generationsräknare som ändras när listan ändras.
 */
unsigned int local_spot_get_generation(void);

#ifdef __cplusplus
}
#endif

#endif /* LOCAL_SPOT_H */
