/**
 * @file ring_mode.c
 * @brief Ringläge (Ctrl+G): tillstånd och aktivering mot TUI:ns dolda-id-lista.
 */

#include "ring_mode.h"
#include "i18n.h"
#include "tui.h"

#include <stdlib.h>
#include <string.h>

static int64_t *s_ring_ids;
static int s_ring_on;

/**
 * @brief Stänger av ringläget och rensar dolda id:n i TUI.
 */
void ring_mode_clear(void)
{
	free(s_ring_ids);
	s_ring_ids = NULL;
	s_ring_on = 0;
	tui_set_ring_hidden(NULL, 0);
	tui_set_ring_mode(0);
	tui_set_ring_full_log(0);
}

/**
 * @brief Aktiverar ringläge och döljer alla hanterade QSO i listan.
 */
int ring_mode_arm(const QSOList *list)
{
	int n = 0;
	if (list != NULL) {
		for (size_t i = 0; i < list->count; ++i) {
			if (list->items[i].handled != 0 && list->items[i].id > 0)
				n++;
		}
	}
	int64_t *ids = NULL;
	if (n > 0) {
		ids = malloc((size_t)n * sizeof(*ids));
		if (ids == NULL)
			return -1;
		int k = 0;
		for (size_t i = 0; i < list->count; ++i) {
			if (list->items[i].handled != 0 && list->items[i].id > 0)
				ids[k++] = list->items[i].id;
		}
	}
	free(s_ring_ids);
	s_ring_ids = ids;
	s_ring_on = 1;
	tui_set_ring_hidden(ids, n);
	tui_set_ring_mode(1);
	return n;
}

/**
 * @brief Stänger av ringläget vid databasbyte och uppdaterar status/sel/scroll.
 */
void ring_note_db_switch(const char *before, const char *after,
			 char *status, size_t status_sz,
			 int *sel, int *scroll)
{
	if (!s_ring_on || before == NULL || after == NULL || strcmp(before, after) == 0)
		return;
	ring_mode_clear();
	if (sel != NULL)
		*sel = 0;
	if (scroll != NULL)
		*scroll = 0;
	if (status != NULL && status_sz > 0) {
		size_t len = strlen(status);
		const char *note = i18n(MSG_RING_MODE_OFF_NOTE);
		if (len + strlen(note) + 1 <= status_sz)
			memcpy(status + len, note, strlen(note) + 1);
	}
}

/**
 * @brief Returnerar 1 om ringläget är aktivt, annars 0.
 */
int ring_mode_is_on(void)
{
	return s_ring_on;
}
