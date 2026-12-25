/**
 * @file help.h
 * @brief Interaktiv hjälpdialog med dokumentation av UEI-Loggs alla funktioner och kortkommandon.
 */

#ifndef HELP_H
#define HELP_H

#include "i18n.h"
#include "qsolog.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Visar och kör den interaktiva hjälpdialogen (F9).
 *
 * Innehåller flikuppdelad och detaljerad hjälp på svenska, engelska, finska, esperanto, danska, norska, spanska, franska och tyska för:
 * 1. Globala tangenter & kortkommandon
 * 2. QSO-inmatning, fältrensning/redigeringsregler & statistik (Ctrl+A)
 * 3. Uppslag (Lokal logg, QRZ.COM, DXCC)
 * 4. Loggrader, redigering & statusmarkering
 * 5. DX-Kluster (DXSpider / W3LPL)
 * 6. Inställningar, fildialog & ADIF/CSV/Cabrillo import/export
 * 7. Rymdväder, K-index & HF-konditioner
 * 8. Radiostyrning (CAT / Hamlib)
 * 9. Contest Mode (Tävlingsläge & .contest-regelfiler)
 *
 * @param st Min stations inställningar.
 */
void run_help_modal(const StationSettings *st);

/**
 * @brief Visar den interaktiva hjälpdialogen (F9) direkt på en specifik flik (0-baserat index).
 * @param st Min stations inställningar.
 * @param initial_topic Flikindex (0..8), t.ex. 5 för Inställningar, 7 för CAT/CI-V eller 8 för Contest.
 */
void run_help_modal_topic(const StationSettings *st, int initial_topic);

/**
 * @brief Returnerar antalet hjälpflikar (9).
 */
int help_topic_count(void);

/**
 * @brief Returnerar fliknamnet för angiven hjälpflik och språk.
 * @param topic_idx Flikindex (0..help_topic_count()-1).
 * @param lang Språk (I18N_SV, I18N_EN, I18N_FI, I18N_EO, I18N_DA, I18N_NO, I18N_ES, I18N_FR eller I18N_DE).
 * @return Fliknamn, eller NULL vid ogiltigt index/språk.
 */
const char *help_topic_tab_name(int topic_idx, I18nLang lang);

/**
 * @brief Returnerar rubriken för angiven hjälpflik och språk.
 * @param topic_idx Flikindex (0..help_topic_count()-1).
 * @param lang Språk (I18N_SV, I18N_EN, I18N_FI, I18N_EO, I18N_DA, I18N_NO, I18N_ES, I18N_FR eller I18N_DE).
 * @return Rubrik, eller NULL vid ogiltigt index/språk.
 */
const char *help_topic_title(int topic_idx, I18nLang lang);

/**
 * @brief Returnerar pekare till NULL-terminerad radarray för angiven hjälpflik och språk.
 * @param topic_idx Flikindex (0..help_topic_count()-1).
 * @param lang Språk (I18N_SV, I18N_EN, I18N_FI, I18N_EO, I18N_DA, I18N_NO, I18N_ES, I18N_FR eller I18N_DE).
 * @return NULL-terminerad radarray, eller NULL vid ogiltigt index/språk.
 */
const char *const *help_topic_lines(int topic_idx, I18nLang lang);

/**
 * @brief Beräknar antalet hjälprader i angiven flik och språk ur dess NULL-terminerade array.
 * @param topic_idx Flikindex (0..help_topic_count()-1).
 * @param lang Språk (I18N_SV, I18N_EN, I18N_FI, I18N_EO, I18N_DA, I18N_NO, I18N_ES, I18N_FR eller I18N_DE).
 * @return Antal rader (>= 0), eller 0 vid ogiltigt index/språk.
 */
int help_topic_line_count(int topic_idx, I18nLang lang);

#ifdef __cplusplus
}
#endif

#endif /* HELP_H */
