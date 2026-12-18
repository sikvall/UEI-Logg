/**
 * @file net_sync_coord.c
 * @brief Koordinatorval och tilldelning av contest-löpnummer (STX).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net_sync_internal.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int extract_stx_int(const char *stx)
{
	if (!stx || !stx[0]) return 0;
	int best = 0;
	const char *p = stx;
	while (*p) {
		if (isdigit((unsigned char)*p)) {
			int v = atoi(p);
			if (v > best) best = v;
			while (isdigit((unsigned char)*p)) p++;
		} else {
			p++;
		}
	}
	return best;
}

int ro_db_max_stx(sqlite3 *ro_db)
{
	if (!ro_db) return 0;
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(ro_db,
			       "SELECT stx FROM qsos WHERE COALESCE(sync_deleted, 0) = 0 AND stx != '';",
			       -1, &stmt, NULL) != SQLITE_OK) {
		return 0;
	}
	int max_nr = 0;
	while (sqlite3_step(stmt) == SQLITE_ROW) {
		const unsigned char *s = sqlite3_column_text(stmt, 0);
		int v = extract_stx_int((const char *)s);
		if (v > max_nr) max_nr = v;
	}
	sqlite3_finalize(stmt);
	return max_nr;
}

void recompute_coordinator_locked(NetSyncNode *node, sqlite3 *ro_db)
{
	int was_coord = node->is_coordinator;
	int best_prio = node->cfg.prio ? 1 : 0;
	char best_node[24];
	copy_str(best_node, sizeof(best_node), node->cfg.node_id);

	for (int i = 0; i < node->peer_count; ++i) {
		PeerConn *p = &node->peers[i];
		if (!p->handshake_done || p->node_id[0] == '\0') continue;
		int pp = p->prio ? 1 : 0;
		if (pp > best_prio || (pp == best_prio && strcmp(p->node_id, best_node) < 0)) {
			best_prio = pp;
			copy_str(best_node, sizeof(best_node), p->node_id);
		}
	}

	node->is_coordinator = (strcmp(best_node, node->cfg.node_id) == 0) ? 1 : 0;
	copy_str(node->coordinator_node, sizeof(node->coordinator_node), best_node);

	if (node->is_coordinator) {
		if (!was_coord && ro_db) {
			int db_max = ro_db_max_stx(ro_db);
			if (db_max > node->max_stx) node->max_stx = db_max;
		}
		if (node->next_serial <= node->max_stx) {
			node->next_serial = node->max_stx + 1;
		}
	}
	atomic_fetch_add(&node->gen, 1);
}

/* Hjälpare för bokning/återlämning av löpnummer på koordinatorn (under node->mu) */
void coord_remove_released_locked(NetSyncNode *node, int stx_nr)
{
	for (int i = 0; i < node->released_cnt; ) {
		if (node->released_stx[i] == stx_nr || node->released_stx[i] <= node->logged_max_stx) {
			node->released_stx[i] = node->released_stx[--node->released_cnt];
		} else {
			i++;
		}
	}
}

int coord_alloc_serial_locked(NetSyncNode *node)
{
	/* Återanvänd lägsta återlämnade nummer först om något bokat nummer släpptes */
	int best_idx = -1;
	for (int i = 0; i < node->released_cnt; ) {
		if (node->released_stx[i] <= node->logged_max_stx) {
			node->released_stx[i] = node->released_stx[--node->released_cnt];
			continue;
		}
		if (best_idx < 0 || node->released_stx[i] < node->released_stx[best_idx]) {
			best_idx = i;
		}
		i++;
	}
	if (best_idx >= 0) {
		int granted = node->released_stx[best_idx];
		node->released_stx[best_idx] = node->released_stx[--node->released_cnt];
		if (granted > node->max_stx) node->max_stx = granted;
		return granted;
	}
	if (node->next_serial <= node->max_stx) node->next_serial = node->max_stx + 1;
	int granted = node->next_serial++;
	if (granted > node->max_stx) node->max_stx = granted;
	return granted;
}

int coord_next_display_serial_locked(const NetSyncNode *node)
{
	int next_nr = node->max_stx + 1;
	if (node->next_serial > next_nr) next_nr = node->next_serial;
	for (int i = 0; i < node->released_cnt; ++i) {
		if (node->released_stx[i] > node->logged_max_stx && node->released_stx[i] < next_nr) {
			next_nr = node->released_stx[i];
		}
	}
	return next_nr;
}

int coord_release_serial_locked(NetSyncNode *node, int stx_nr)
{
	if (stx_nr <= 0 || stx_nr <= node->logged_max_stx) return 0;
	if (stx_nr == node->next_serial - 1) {
		node->next_serial = stx_nr;
		/* Rulla även tillbaka eventuella direkt underliggande släppta nummer */
		int shrunk = 1;
		while (shrunk && node->next_serial - 1 > node->logged_max_stx) {
			shrunk = 0;
			int cand = node->next_serial - 1;
			for (int i = 0; i < node->released_cnt; ++i) {
				if (node->released_stx[i] == cand) {
					node->released_stx[i] = node->released_stx[--node->released_cnt];
					node->next_serial = cand;
					shrunk = 1;
					break;
				}
			}
		}
		node->max_stx = node->next_serial - 1;
		if (node->max_stx < node->logged_max_stx) node->max_stx = node->logged_max_stx;
		return 1;
	}
	if (stx_nr < node->next_serial - 1) {
		for (int i = 0; i < node->released_cnt; ++i) {
			if (node->released_stx[i] == stx_nr) return 0;
		}
		if (node->released_cnt < 16) {
			node->released_stx[node->released_cnt++] = stx_nr;
			return 1;
		}
	}
	return 0;
}

void broadcast_serial_sync_locked(NetSyncNode *node, int next_nr)
{
	char msg[64];
	int n = snprintf(msg, sizeof(msg), "SERIAL_SYNC\tNEXT=%d\n", next_nr);
	if (n <= 0 || (size_t)n >= sizeof(msg)) return;
	for (int oi = 0; oi < node->peer_count; ++oi) {
		if (node->peers[oi].handshake_done) {
			peer_queue_bytes(&node->peers[oi], msg, (size_t)n);
		}
	}
	atomic_fetch_add(&node->gen, 1);
}
