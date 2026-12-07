/**
 * @file help.h
 * @brief Interaktiv hjälpdialog med dokumentation av UEI-Loggs alla funktioner och kortkommandon.
 */

#ifndef HELP_H
#define HELP_H

#include "qsolog.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Visar och kör den interaktiva hjälpdialogen (F9).
 *
 * Innehåller flikuppdelad och detaljerad hjälp för:
 * 1. Globala tangenter & kortkommandon
 * 2. QSO-inmatning & navigering
 * 3. Uppslag (Lokal logg, QRZ.COM, DXCC)
 * 4. Loggrader & redigering / hantering
 * 5. Inställningar, ADIF-import/export & färgscheman
 * 6. Rymdväder & HF-konditioner
 *
 * @param st Min stations inställningar.
 */
void run_help_modal(const StationSettings *st);

/**
 * @brief Visar den interaktiva hjälpdialogen (F9) direkt på en specifik flik (0-baserat index).
 * @param st Min stations inställningar.
 * @param initial_topic Flikindex (0..7), t.ex. 5 för Inställningar eller 7 för CAT/CI-V.
 */
void run_help_modal_topic(const StationSettings *st, int initial_topic);

#ifdef __cplusplus
}
#endif

#endif /* HELP_H */
