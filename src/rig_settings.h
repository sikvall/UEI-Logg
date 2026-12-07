/**
 * @file rig_settings.h
 * @brief Dedikerad inställningssida för radiostyrning (CAT / Hamlib) med live-debugruta (> / <).
 */

#ifndef RIG_SETTINGS_H
#define RIG_SETTINGS_H

#include "qsolog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Öppnar den dedikerade inställningssidan för radiostyrning (CAT / Hamlib) från F12.
 * Innehåller sökbar Hamlib-modellväljare, portskanner, seriella/CI-V-parametrar,
 * dialout-påminnelse samt en flimmerfri live-debugruta med '>' (sänt) och '<' (mottaget).
 *
 * @param edit Redigeringskopia av StationSettings.
 * @param status_msg Statusmeddelandebuffert för F12.
 * @param status_sz Storlek på status_msg.
 * @return 1 om inställningarna sparades, 0 om användaren avbröt med Esc.
 */
int run_rig_settings_editor(StationSettings *edit, char *status_msg, size_t status_sz);

#ifdef __cplusplus
}
#endif

#endif /* RIG_SETTINGS_H */
