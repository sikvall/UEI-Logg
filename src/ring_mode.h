/**
 * @file ring_mode.h
 * @brief Ringläge (Ctrl+G): fryser synliga QSO och döljer hanterade rader i listan.
 */

#ifndef RING_MODE_H
#define RING_MODE_H

#include "qsolog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Stänger av ringläget och rensar dolda id:n i TUI.
 */
void ring_mode_clear(void);

/**
 * @brief Aktiverar ringläge och döljer alla hanterade QSO i listan.
 * @param list Aktuell logglista (kan vara NULL).
 * @return Antal dolda id:n, eller -1 vid allokeringsfel.
 */
int ring_mode_arm(const QSOList *list);

/**
 * @brief Stänger av ringläget vid databasbyte och uppdaterar status/sel/scroll.
 * @param before Databasnamn före bytet.
 * @param after  Databasnamn efter bytet.
 * @param status Statusbuffer (kan vara NULL).
 * @param status_sz Storlek på statusbuffer.
 * @param sel Vald loggrad (nollställs, kan vara NULL).
 * @param scroll Scroll-offset (nollställs, kan vara NULL).
 */
void ring_note_db_switch(const char *before, const char *after,
			 char *status, size_t status_sz,
			 int *sel, int *scroll);

/**
 * @brief Returnerar 1 om ringläget är aktivt, annars 0.
 */
int ring_mode_is_on(void);

#ifdef __cplusplus
}
#endif

#endif /* RING_MODE_H */
