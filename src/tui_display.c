/**
 * @file tui_display.c
 * @brief Display Mode-specifika funktioner: highlight-spårning, peer-inset och radräkning.
 *
 * Hanterar spårning av nyanlända QSO:n för 1-minuts highlight, ritning av
 * infälld peer-ruta och beräkning av tillgängliga loggrader i Display Mode.
 */

#include "tui.h"
#include "i18n.h"
#include "net_sync.h"
#include "util.h"
#include <string.h>

/**
 * @brief Nollställer highlight-spåraren.
 */
void display_highlight_clear(DisplayHighlightTracker *tr)
{
	if (!tr) return;
	memset(tr, 0, sizeof(*tr));
}

/**
 * @brief Rensar utgångna poster ur highlight-spåraren.
 */
void display_highlight_prune(DisplayHighlightTracker *tr, int64_t now_ms)
{
	if (!tr || tr->count <= 0) return;
	int dst = 0;
	for (int i = 0; i < tr->count && i < DISPLAY_RECENT_MAX; ++i) {
		if (tr->entries[i].expires_ms > now_ms) {
			if (dst != i) tr->entries[dst] = tr->entries[i];
			dst++;
		}
	}
	tr->count = dst;
}

/**
 * @brief Lägger till eller uppdaterar en highlight-post för ett nytt QSO.
 */
void display_highlight_add(DisplayHighlightTracker *tr, const char *sync_uuid,
			   int64_t qso_id, int64_t now_ms, int64_t duration_ms)
{
	if (!tr || duration_ms <= 0) return;
	if ((!sync_uuid || sync_uuid[0] == '\0') && qso_id <= 0) return;

	display_highlight_prune(tr, now_ms);

	int64_t exp = now_ms + duration_ms;
	for (int i = 0; i < tr->count; ++i) {
		int match_uuid = (sync_uuid && sync_uuid[0] != '\0' &&
				  tr->entries[i].uuid[0] != '\0' &&
				  strcmp(tr->entries[i].uuid, sync_uuid) == 0);
		int match_id   = (qso_id > 0 && tr->entries[i].id == qso_id);
		if (match_uuid || match_id) {
			if (sync_uuid && sync_uuid[0] != '\0') {
				copy_str(tr->entries[i].uuid, sizeof(tr->entries[i].uuid), sync_uuid);
			}
			if (qso_id > 0) tr->entries[i].id = qso_id;
			if (exp > tr->entries[i].expires_ms) tr->entries[i].expires_ms = exp;
			return;
		}
	}

	int slot = tr->count;
	if (slot >= DISPLAY_RECENT_MAX) {
		/* Byt ut äldsta posten (tidigast utgångstid) */
		slot = 0;
		for (int i = 1; i < DISPLAY_RECENT_MAX; ++i) {
			if (tr->entries[i].expires_ms < tr->entries[slot].expires_ms) {
				slot = i;
			}
		}
	} else {
		tr->count++;
	}
	memset(&tr->entries[slot], 0, sizeof(tr->entries[slot]));
	if (sync_uuid && sync_uuid[0] != '\0') {
		copy_str(tr->entries[slot].uuid, sizeof(tr->entries[slot].uuid), sync_uuid);
	}
	tr->entries[slot].id = qso_id;
	tr->entries[slot].expires_ms = exp;
}

/**
 * @brief Returnerar 1 om ett QSO är aktivt highlightat (nyligen synkat), annars 0.
 */
int display_highlight_is_active(const DisplayHighlightTracker *tr,
				const QSO *qso, int64_t now_ms)
{
	if (!tr || !qso || tr->count <= 0) return 0;
	for (int i = 0; i < tr->count && i < DISPLAY_RECENT_MAX; ++i) {
		if (tr->entries[i].expires_ms <= now_ms) continue;
		if (qso->sync_uuid[0] != '\0' && tr->entries[i].uuid[0] != '\0' &&
		    strcmp(tr->entries[i].uuid, qso->sync_uuid) == 0) {
			return 1;
		}
		if (qso->id > 0 && tr->entries[i].id > 0 && tr->entries[i].id == qso->id) {
			return 1;
		}
	}
	return 0;
}

/**
 * @brief Beräknar tillgängligt antal synliga loggrader i Display Mode.
 */
int get_avail_log_rows_display(const StationSettings *st, int is_contest)
{
	(void)st;
	(void)is_contest;
	int stats_reserved = (LINES >= 24) ? 4 : 0;
	int sw_reserved    = (LINES >= 25) ? 4 : 0;
	int top_reserved   = 1 + stats_reserved;
	int bot_reserved   = TUI_MAIN_FKEY_ROWS;
	int log_h          = LINES - top_reserved - bot_reserved - sw_reserved;
	int avail          = log_h - 3;
	return (avail > 0) ? avail : 1;
}

/**
 * @brief Jämför två peers för scoreboarden: koordinator först, sedan OP.
 */
static int display_peer_before(const NetSyncPeerInfo *a, const NetSyncPeerInfo *b)
{
	if (a->is_coordinator != b->is_coordinator) {
		return a->is_coordinator > b->is_coordinator;
	}
	return strcmp(a->op_call, b->op_call) < 0;
}

/**
 * @brief Ritar en infälld ruta nere till höger i loggen med anslutna peers OP och band.
 * Rutan visas bara när LAN-synk är igång. Klick på rutan väljer ingen loggrad.
 */
void draw_display_peer_inset(int log_top, int log_h, int main_x, int main_w)
{
	const int op_w = 10;
	const int band_w = 6;
	const int box_w = op_w + band_w + 3;
	NetSyncStatus ns;
	int order[NET_SYNC_MAX_PEERS];
	int n;
	int max_box_h;
	int max_body;
	int body;
	int extra;
	int shown;
	int box_h;
	int box_x;
	int box_y;
	int row;
	char cell[64];
	char band_dsp[16];

	MainScreenHitboxes *hb = tui_main_hitboxes();
	hb->peer_inset.y1 = -1;
	hb->peer_inset.y2 = -1;
	net_sync_get_status(&ns);
	if (!ns.running) return;
	if (log_h < 7 || main_w < box_w + 4) return;

	n = 0;
	for (int i = 0; i < ns.peer_count && i < NET_SYNC_MAX_PEERS; ++i) {
		/* Dölj passiva visningsklienter (Display Mode) som inte sänder i luften */
		if (ns.peers[i].op_call[0] == '\0' &&
		    ns.peers[i].band[0] == '\0' &&
		    ns.peers[i].freq[0] == '\0') {
			continue;
		}
		order[n++] = i;
	}
	for (int i = 1; i < n; ++i) {
		int v = order[i];
		int j = i;
		while (j > 0 && display_peer_before(&ns.peers[v], &ns.peers[order[j - 1]])) {
			order[j] = order[j - 1];
			--j;
		}
		order[j] = v;
	}

	/* Rutan får täcka nederkanten men inte kolumnrubriken. */
	max_box_h = log_h - 3;
	max_body = max_box_h - 3;
	if (max_body > 8) max_body = 8;
	if (max_body < 1) return;

	extra = 0;
	shown = n;
	if (n == 0) {
		body = 1;
	} else if (n > max_body) {
		if (max_body >= 2) {
			shown = max_body - 1;
			extra = n - shown;
		} else {
			shown = 1;
		}
		body = shown + (extra ? 1 : 0);
	} else {
		body = n;
	}
	box_h = 3 + body;
	box_x = main_x + main_w - 2 - box_w + 1;
	box_y = log_top + log_h - 2 - box_h + 1;
	if (box_y <= log_top + 1) return;

	draw_box_with_title(box_y, box_x, box_h, box_w, i18n(MSG_DISPLAY_ON_AIR), 0);
	attron(COLOR_PAIR(CP_MAIN_BG));
	for (int r = 1; r < box_h - 1; ++r) {
		mvhline(box_y + r, box_x + 1, ' ', box_w - 2);
	}
	attroff(COLOR_PAIR(CP_MAIN_BG));

	row = box_y + 1;
	attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	utf8_pad_or_clip(cell, sizeof(cell), "OP", op_w, 0);
	mvprintw(row, box_x + 1, "%s", cell);
	utf8_pad_or_clip(cell, sizeof(cell), "Band", band_w, 0);
	mvprintw(row, box_x + 2 + op_w, "%s", cell);
	attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	row++;

	if (n == 0) {
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(row, box_x + 1, "%s", i18n(MSG_DISPLAY_NO_PEERS));
		attroff(COLOR_PAIR(CP_LABEL));
	} else {
		for (int i = 0; i < shown; ++i) {
			const NetSyncPeerInfo *p = &ns.peers[order[i]];
			const char *op = p->op_call[0] ? p->op_call : "-";
			int attr = p->is_coordinator ? A_BOLD : 0;

			if (p->band[0] != '\0') {
				format_band_display(p->band, band_dsp, sizeof(band_dsp));
			} else {
				band_dsp[0] = '\0';
			}
			utf8_pad_or_clip(cell, sizeof(cell), op, op_w, 0);
			attron(COLOR_PAIR(CP_LOG_ROW) | attr);
			mvprintw(row, box_x + 1, "%s", cell);
			attroff(COLOR_PAIR(CP_LOG_ROW) | attr);
			utf8_pad_or_clip(cell, sizeof(cell), band_dsp[0] ? band_dsp : "-", band_w, 0);
			attron(COLOR_PAIR(CP_LOG_ROW));
			mvprintw(row, box_x + 2 + op_w, "%s", cell);
			attroff(COLOR_PAIR(CP_LOG_ROW));
			row++;
		}
		if (extra > 0) {
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(row, box_x + 1, "+%d", extra);
			attroff(COLOR_PAIR(CP_LABEL));
		}
	}

	hb->peer_inset.y1 = box_y;
	hb->peer_inset.y2 = box_y + box_h - 1;
	hb->peer_inset.x1 = box_x;
	hb->peer_inset.x2 = box_x + box_w - 1;
}
