/**
 * @file net_sync_handlers.c
 * @brief Tolkning av inkommande TCP-rader från en peer.
 *
 * handle_peer_line_locked körs under node->mu. Okända meddelandetyper ignoreras.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net_sync_internal.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void note_cluster_cap_locked(NetSyncNode *node, PeerConn *p)
{
	if (net_sync_caps_has(p->caps, "cluster_share")) {
		/* Skicka aktuellt SHOW_CL direkt efter handskakning så koordinatorn vet om grannen vill ha kluster. */
		if (node->local_show_cluster >= 0) {
			char line[512];
			size_t off = (size_t)snprintf(line, sizeof(line), "PEER_STATUS");
			(void)net_sync_append_kv(line, sizeof(line), &off, "OP", node->local_op);
			(void)net_sync_append_kv(line, sizeof(line), &off, "BAND", node->local_band);
			(void)net_sync_append_kv(line, sizeof(line), &off, "FREQ", node->local_freq);
			(void)net_sync_append_kv(line, sizeof(line), &off, "CONTEST", node->local_contest);
			(void)net_sync_append_kv_int(line, sizeof(line), &off, "SHOW_CL",
						     node->local_show_cluster ? 1 : 0);
			if (off + 2 <= sizeof(line)) {
				line[off++] = '\n';
				line[off] = '\0';
				peer_queue_str(p, line);
			}
		}
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_CLUSTER_PEER;
		copy_str(ev.peer_node, sizeof(ev.peer_node), p->node_id);
		push_event_locked(node, &ev);
		return;
	}
	if (p->caps[0] == '\0') return;
	const char *who = p->op_call[0] ? p->op_call : p->ip;
	NetSyncWarnRecord wr;
	memset(&wr, 0, sizeof(wr));
	wr.kind = NET_WARN_NO_CLUSTER_SHARE;
	copy_str(wr.s1, sizeof(wr.s1), who);
	set_warning_rec_locked(node, &wr, 1);
}

static int ro_db_get_rev(sqlite3 *ro_db, const char *uuid, int *rev_out)
{
	if (!ro_db || !uuid || !uuid[0]) return 0;
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(ro_db, "SELECT COALESCE(sync_rev, 1) FROM qsos WHERE sync_uuid = ? LIMIT 1;",
			       -1, &stmt, NULL) != SQLITE_OK) return 0;
	sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
	int found = 0;
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		if (rev_out) *rev_out = sqlite3_column_int(stmt, 0);
		found = 1;
	}
	sqlite3_finalize(stmt);
	return found;
}

static int ro_db_load_qso_by_uuid(sqlite3 *ro_db, const char *uuid, QSO *out)
{
	if (!ro_db || !uuid || !uuid[0] || !out) return 0;
	const char *sql =
		"SELECT id, call, name, qso_date, time_utc, gridsquare, freq, band, mode, "
		"rst_sent, rst_rcvd, qth, dxcc, comment, distance, handled, color, qrz_logid, "
		"stx, srx, cqz, ituz, contest_id, operator, "
		"sync_uuid, sync_rev, sync_deleted, sync_updated_ms, sync_origin "
		"FROM qsos WHERE sync_uuid = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(ro_db, sql, -1, &stmt, NULL) != SQLITE_OK) return 0;
	sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
	int found = 0;
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		memset(out, 0, sizeof(*out));
		out->id = sqlite3_column_int64(stmt, 0);
		const unsigned char *t;
		#define RD_TXT(col, dst) do { t = sqlite3_column_text(stmt, (col)); copy_str((dst), sizeof(dst), t ? (const char *)t : ""); } while (0)
		RD_TXT(1, out->call);
		RD_TXT(2, out->name);
		RD_TXT(3, out->date);
		RD_TXT(4, out->time_utc);
		RD_TXT(5, out->gridsquare);
		RD_TXT(6, out->freq);
		RD_TXT(7, out->band);
		RD_TXT(8, out->mode);
		RD_TXT(9, out->rst_sent);
		RD_TXT(10, out->rst_rcvd);
		RD_TXT(11, out->qth);
		RD_TXT(12, out->dxcc);
		RD_TXT(13, out->comment);
		RD_TXT(14, out->distance);
		out->handled = sqlite3_column_int(stmt, 15);
		out->color = sqlite3_column_int(stmt, 16);
		RD_TXT(17, out->qrz_logid);
		RD_TXT(18, out->stx);
		RD_TXT(19, out->srx);
		RD_TXT(20, out->cqz);
		RD_TXT(21, out->ituz);
		RD_TXT(22, out->contest_id);
		RD_TXT(23, out->operator_call);
		RD_TXT(24, out->sync_uuid);
		out->sync_rev = sqlite3_column_int(stmt, 25);
		out->sync_deleted = sqlite3_column_int(stmt, 26);
		out->sync_updated_ms = sqlite3_column_int64(stmt, 27);
		RD_TXT(28, out->sync_origin);
		#undef RD_TXT
		found = 1;
	}
	sqlite3_finalize(stmt);
	return found;
}

void handle_peer_line_locked(NetSyncNode *node, int p_idx, const char *line, sqlite3 *ro_db, int *drop_peer)
{
	PeerConn *p = &node->peers[p_idx];
	p->last_rx_ms = mono_now_ms();

	/* 1. Handshake: HELLO / HELLO_ACK */
	if (strncmp(line, "HELLO\t", 6) == 0 || strncmp(line, "HELLO_ACK\t", 10) == 0) {
		int is_ack = 0;
		NetSyncHello h;
		if (!net_sync_parse_hello(line, &is_ack, &h)) return;

		if (is_ack) {
			if (!h.ok) {
				if (strcmp(h.err_code, "PROTO_MISMATCH") == 0) {
					mark_incompat_locked(node, h.node_id, p->ip,
							     h.peer_proto > 0 ? h.peer_proto : h.proto_version,
							     h.peer_app[0] ? h.peer_app : h.app_version);
				} else if (strcmp(h.err_code, "AUTH_FAIL") == 0) {
					NetSyncWarnRecord wr;
					memset(&wr, 0, sizeof(wr));
					wr.kind = (node->cfg.pin[0] == '\0') ? NET_WARN_PIN_LOCAL_EMPTY : NET_WARN_PIN_MISMATCH;
					copy_str(wr.s1, sizeof(wr.s1), p->ip);
					set_warning_rec_locked(node, &wr, 1);
				} else if (strcmp(h.err_code, "LOG_MISMATCH") == 0) {
					NetSyncWarnRecord wr;
					memset(&wr, 0, sizeof(wr));
					if (h.log_name[0] != '\0') {
						wr.kind = NET_WARN_LOG_OUT;
						copy_str(wr.s1, sizeof(wr.s1), p->ip);
						copy_str(wr.s2, sizeof(wr.s2), node->cfg.log_name);
						copy_str(wr.s3, sizeof(wr.s3), h.log_name);
					} else {
						wr.kind = NET_WARN_LOG_OUT_DIFF;
						copy_str(wr.s1, sizeof(wr.s1), p->ip);
					}
					set_warning_rec_locked(node, &wr, 1);
				}
				*drop_peer = 1;
				return;
			}
			if (h.proto_version != NET_SYNC_PROTO_VERSION) {
				mark_incompat_locked(node, h.node_id, p->ip, h.proto_version, h.app_version);
				*drop_peer = 1;
				return;
			}
			if (node->cfg.pin[0] != '\0') {
				char payload[128], expected[65];
				snprintf(payload, sizeof(payload), "%s|%s", h.node_id, node->cfg.log_name);
				net_sync_hmac_sha256_hex(node->cfg.pin, payload, expected);
				if (strcmp(expected, h.auth_hex) != 0) {
					NetSyncWarnRecord wr;
					memset(&wr, 0, sizeof(wr));
					wr.kind = (h.auth_hex[0] == '\0') ? NET_WARN_PIN_PEER_MISSING : NET_WARN_PIN_MISMATCH;
					copy_str(wr.s1, sizeof(wr.s1), p->ip);
					set_warning_rec_locked(node, &wr, 1);
					*drop_peer = 1;
					return;
				}
			}
			bind_dial_target_node_id_locked(node, p, h.node_id);
			if (strcmp(h.node_id, node->cfg.node_id) == 0 ||
			    resolve_duplicate_peer_locked(node, p_idx, h.node_id) != 0) {
				*drop_peer = 1;
				return;
			}
			copy_str(p->node_id, sizeof(p->node_id), h.node_id);
			p->prio = h.prio;
			copy_str(p->app_version, sizeof(p->app_version), h.app_version);
			copy_str(p->op_call, sizeof(p->op_call), h.op_call);
			copy_str(p->band, sizeof(p->band), h.band);
			copy_str(p->freq, sizeof(p->freq), h.freq);
			copy_str(p->contest_id, sizeof(p->contest_id), h.contest_id);
			copy_str(p->caps, sizeof(p->caps), h.caps);
			p->handshake_done = 1;
			p->force_full_sync = 1; /* Forcerad fullsynk av alla QSO vid anslutning/återanslutning */
			if (node->incompat_count == 0) clear_warning_locked(node);
			recompute_coordinator_locked(node, ro_db);
			send_sync_inv_to_peer(p, ro_db);
			if (node->local_contest[0] && h.contest_id[0] &&
			    strcasecmp(node->local_contest, h.contest_id) != 0) {
				NetSyncWarnRecord wr;
				memset(&wr, 0, sizeof(wr));
				wr.kind = NET_WARN_OTHER_CONTEST;
				copy_str(wr.s1, sizeof(wr.s1), p->ip);
				copy_str(wr.s2, sizeof(wr.s2), h.contest_id);
				copy_str(wr.s3, sizeof(wr.s3), node->local_contest);
				set_warning_rec_locked(node, &wr, 1);
			}
			note_cluster_cap_locked(node, p);
			{
				NetSyncEvent lev;
				memset(&lev, 0, sizeof(lev));
				lev.kind = NET_EVT_LOCAL_PEER;
				copy_str(lev.peer_node, sizeof(lev.peer_node), p->node_id);
				push_event_locked(node, &lev);
			}
			return;
		}

		/* Inkommande HELLO */
		if (h.proto_version != NET_SYNC_PROTO_VERSION) {
			send_hello_to_peer_locked(node, p, 1, 0, "PROTO_MISMATCH", NET_SYNC_PROTO_VERSION, APP_VERSION);
			mark_incompat_locked(node, h.node_id, p->ip, h.proto_version, h.app_version);
			*drop_peer = 1;
			return;
		}
		if (strcmp(h.log_name, node->cfg.log_name) != 0) {
			NetSyncWarnRecord wr;
			memset(&wr, 0, sizeof(wr));
			wr.kind = NET_WARN_LOG_IN;
			copy_str(wr.s1, sizeof(wr.s1), p->ip);
			copy_str(wr.s2, sizeof(wr.s2), node->cfg.log_name);
			copy_str(wr.s3, sizeof(wr.s3), h.log_name);
			set_warning_rec_locked(node, &wr, 1);
			send_hello_to_peer_locked(node, p, 1, 0, "LOG_MISMATCH", 0, NULL);
			*drop_peer = 1;
			return;
		}
		if (node->cfg.pin[0] != '\0') {
			char payload[128], expected[65];
			snprintf(payload, sizeof(payload), "%s|%s", h.node_id, h.log_name);
			net_sync_hmac_sha256_hex(node->cfg.pin, payload, expected);
			if (strcmp(expected, h.auth_hex) != 0) {
				NetSyncWarnRecord wr;
				memset(&wr, 0, sizeof(wr));
				wr.kind = (h.auth_hex[0] == '\0') ? NET_WARN_PIN_IN_PEER_MISSING : NET_WARN_PIN_IN_MISMATCH;
				copy_str(wr.s1, sizeof(wr.s1), p->ip);
				set_warning_rec_locked(node, &wr, 1);
				send_hello_to_peer_locked(node, p, 1, 0, "AUTH_FAIL", 0, NULL);
				*drop_peer = 1;
				return;
			}
		} else if (h.auth_hex[0] != '\0') {
			NetSyncWarnRecord wr;
			memset(&wr, 0, sizeof(wr));
			wr.kind = NET_WARN_PIN_IN_LOCAL_EMPTY;
			copy_str(wr.s1, sizeof(wr.s1), p->ip);
			set_warning_rec_locked(node, &wr, 1);
			send_hello_to_peer_locked(node, p, 1, 0, "AUTH_FAIL", 0, NULL);
			*drop_peer = 1;
			return;
		}
		if (strcmp(h.node_id, node->cfg.node_id) == 0) {
			for (int di = 0; di < node->dial_count; ++di) {
				if (is_own_listener_endpoint(node, node->dial_targets[di].ip, node->dial_targets[di].tcp_port)) {
					copy_str(node->dial_targets[di].node_id, sizeof(node->dial_targets[di].node_id), h.node_id);
				}
			}
			*drop_peer = 1;
			return;
		}
		if (resolve_duplicate_peer_locked(node, p_idx, h.node_id) != 0) {
			*drop_peer = 1;
			return;
		}

		copy_str(p->node_id, sizeof(p->node_id), h.node_id);
		p->prio = h.prio;
		copy_str(p->app_version, sizeof(p->app_version), h.app_version);
		copy_str(p->op_call, sizeof(p->op_call), h.op_call);
		copy_str(p->band, sizeof(p->band), h.band);
		copy_str(p->freq, sizeof(p->freq), h.freq);
		copy_str(p->contest_id, sizeof(p->contest_id), h.contest_id);
		copy_str(p->caps, sizeof(p->caps), h.caps);
		p->handshake_done = 1;
		p->force_full_sync = 1; /* Forcerad fullsynk av alla QSO vid anslutning/återanslutning */
		if (node->incompat_count == 0) clear_warning_locked(node);

		send_hello_to_peer_locked(node, p, 1, 1, NULL, 0, NULL);
		recompute_coordinator_locked(node, ro_db);
		send_sync_inv_to_peer(p, ro_db);
		note_cluster_cap_locked(node, p);
		{
			NetSyncEvent lev;
			memset(&lev, 0, sizeof(lev));
			lev.kind = NET_EVT_LOCAL_PEER;
			copy_str(lev.peer_node, sizeof(lev.peer_node), p->node_id);
			push_event_locked(node, &lev);
		}
		return;
	}

	if (!p->handshake_done) return;

	/* 2. Keepalive: PING / PONG */
	if (strncmp(line, "PING", 4) == 0) {
		char resp[64];
		const char *ts = strstr(line, "TS=");
		snprintf(resp, sizeof(resp), "PONG\t%s\n", ts ? ts : "TS=0");
		peer_queue_str(p, resp);
		return;
	}
	if (strncmp(line, "PONG", 4) == 0) {
		return;
	}

	/* 3. Anti-entropy: SYNC_INV / SYNC_INV_END / SYNC_GET / SYNC_DONE */
	if (strncmp(line, "SYNC_INV\tITEMS=", 15) == 0) {
		char buf[2048];
		copy_str(buf, sizeof(buf), line + 15);
		trim_newline(buf);
		char *sp = NULL;
		for (char *tok = strtok_r(buf, ",", &sp); tok != NULL; tok = strtok_r(NULL, ",", &sp)) {
			char *colon = strchr(tok, ':');
			if (!colon) continue;
			*colon = '\0';
			const char *uuid = tok;
			int peer_rev = atoi(colon + 1);
			if (p->force_full_sync) {
				/* Forcerad fullsynk vid anslutning/återanslutning: begär samtliga QSO inkl. gamla */
				peer_add_need_uuid(p, uuid);
			} else {
				int loc_rev = 0;
				int exists = ro_db_get_rev(ro_db, uuid, &loc_rev);
				if (!exists || peer_rev >= loc_rev) {
					peer_add_need_uuid(p, uuid);
				}
			}
		}
		return;
	}
	if (strcmp(line, "SYNC_INV_END") == 0) {
		p->force_full_sync = 0;
		peer_flush_sync_get(p);
		return;
	}
	if (strncmp(line, "SYNC_GET\tUUIDS=", 15) == 0) {
		char buf[2048];
		copy_str(buf, sizeof(buf), line + 15);
		trim_newline(buf);
		char *sp = NULL;
		for (char *uuid = strtok_r(buf, ",", &sp); uuid != NULL; uuid = strtok_r(NULL, ",", &sp)) {
			QSO q;
			if (ro_db_load_qso_by_uuid(ro_db, uuid, &q)) {
				if (!q.sync_deleted && q.operator_call[0] == '\0') {
					const char *def_op = node->cfg.call[0] ? node->cfg.call : node->local_op;
					if (def_op[0] != '\0') {
						copy_upper_str(q.operator_call, sizeof(q.operator_call), def_op);
					}
				}
				char msg[4096];
				int n = q.sync_deleted
					? net_sync_format_qso_delete(q.sync_uuid, q.sync_rev, q.sync_updated_ms, q.sync_origin, msg, sizeof(msg))
					: net_sync_format_qso_upsert(&q, msg, sizeof(msg));
				if (n > 0) peer_queue_bytes(p, msg, (size_t)n);
			}
		}
		peer_queue_str(p, "SYNC_DONE\n");
		return;
	}
	if (strcmp(line, "SYNC_DONE") == 0) {
		p->synced = 1;
		atomic_fetch_add(&node->gen, 1);
		return;
	}

	/* 4. Realtidssynk: QSO_UPSERT / QSO_DELETE */
	if (strncmp(line, "QSO_UPSERT\t", 11) == 0) {
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		if (net_sync_parse_qso_upsert(line, &ev.qso)) {
			ev.kind = NET_EVT_QSO_UPSERT;
			int stx_v = extract_stx_int(ev.qso.stx);
			if (stx_v > 0) {
				if (stx_v > node->logged_max_stx) node->logged_max_stx = stx_v;
				coord_remove_released_locked(node, stx_v);
				if (stx_v > node->max_stx) {
					node->max_stx = stx_v;
					if (node->next_serial <= node->max_stx) node->next_serial = node->max_stx + 1;
				}
			}
			push_event_locked(node, &ev);
		}
		return;
	}
	if (strncmp(line, "QSO_DELETE\t", 11) == 0) {
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		if (net_sync_parse_qso_delete(line, ev.qso.sync_uuid, sizeof(ev.qso.sync_uuid),
					      &ev.qso.sync_rev, &ev.qso.sync_updated_ms,
					      ev.qso.sync_origin, sizeof(ev.qso.sync_origin))) {
			ev.kind = NET_EVT_QSO_DELETE;
			ev.qso.sync_deleted = 1;
			push_event_locked(node, &ev);
		}
		return;
	}

	/* 5. Löpnummer-koordinator: SERIAL_REQ / SERIAL_GRANT / SERIAL_RELEASE / SERIAL_SYNC */
	if (strncmp(line, "SERIAL_REQ\t", 11) == 0) {
		if (!node->is_coordinator) return;
		int req_id = 0;
		char band[16], uuid[36];
		if (net_sync_parse_serial_req(line, &req_id, band, sizeof(band), uuid, sizeof(uuid))) {
			int granted = coord_alloc_serial_locked(node);
			char resp[64];
			int n = net_sync_format_serial_grant(req_id, granted, resp, sizeof(resp));
			if (n > 0) peer_queue_bytes(p, resp, (size_t)n);
			/* Meddela alla övriga anslutna peers direkt att nästa lediga nummer uppdaterats */
			int next_avail = coord_next_display_serial_locked(node);
			char bcast[64];
			int bn = snprintf(bcast, sizeof(bcast), "SERIAL_SYNC\tNEXT=%d\n", next_avail);
			if (bn > 0 && (size_t)bn < sizeof(bcast)) {
				for (int oi = 0; oi < node->peer_count; ++oi) {
					if (oi != p_idx && node->peers[oi].handshake_done) {
						peer_queue_bytes(&node->peers[oi], bcast, (size_t)bn);
					}
				}
			}
			atomic_fetch_add(&node->gen, 1);
		}
		return;
	}
	if (strncmp(line, "SERIAL_GRANT\t", 13) == 0) {
		int req_id = 0, stx_nr = 0;
		if (net_sync_parse_serial_grant(line, &req_id, &stx_nr)) {
			if (stx_nr > node->max_stx) {
				node->max_stx = stx_nr;
				if (node->next_serial <= node->max_stx) node->next_serial = node->max_stx + 1;
				atomic_fetch_add(&node->gen, 1);
			}
			if (req_id > 0 && req_id == node->serial_pending_id) {
				node->serial_grant_id = req_id;
				node->serial_grant_val = stx_nr;
				pthread_cond_broadcast(&node->serial_cv);
			}
		}
		return;
	}
	if (strncmp(line, "SERIAL_RELEASE\tSTX=", 19) == 0) {
		int rel_stx = atoi(line + 19);
		if (node->is_coordinator && coord_release_serial_locked(node, rel_stx)) {
			broadcast_serial_sync_locked(node, coord_next_display_serial_locked(node));
		}
		return;
	}
	if (strncmp(line, "SERIAL_SYNC\tNEXT=", 17) == 0) {
		int next_nr = atoi(line + 17);
		if (next_nr >= 1) {
			int min_next = node->logged_max_stx + 1;
			if (next_nr < min_next) next_nr = min_next;
			node->next_serial = next_nr;
			node->max_stx = next_nr - 1;
			atomic_fetch_add(&node->gen, 1);
		}
		return;
	}

	/* 6. Peer-statusuppdatering: PEER_STATUS */
	if (strncmp(line, "PEER_STATUS\t", 12) == 0) {
		char buf[512];
		copy_str(buf, sizeof(buf), line + 12);
		trim_newline(buf);
		char *q = buf;
		while (q && *q) {
			char *tab = strchr(q, '\t');
			if (tab) *tab = '\0';
			char *eq = strchr(q, '=');
			if (eq) {
				*eq = '\0';
				char val[128];
				net_sync_unescape_val(eq + 1, val, sizeof(val));
				if (strcmp(q, "OP") == 0) copy_upper_str(p->op_call, sizeof(p->op_call), val);
				else if (strcmp(q, "BAND") == 0) copy_str(p->band, sizeof(p->band), val);
				else if (strcmp(q, "FREQ") == 0) copy_str(p->freq, sizeof(p->freq), val);
				else if (strcmp(q, "CONTEST") == 0) copy_str(p->contest_id, sizeof(p->contest_id), val);
				else if (strcmp(q, "SHOW_CL") == 0) p->show_cluster = atoi(val) ? 1 : 0;
			}
			q = tab ? (tab + 1) : NULL;
		}
		atomic_fetch_add(&node->gen, 1);
		return;
	}
	/* 7. Delat DX-kluster (PROTO=1, okänt för äldre noder) */
	if (strncmp(line, "CLUSTER_STATE\t", 14) == 0) {
		if (node->is_coordinator) return;
		if (node->coordinator_node[0] && strcmp(p->node_id, node->coordinator_node) != 0) return;
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_CLUSTER_STATE;
		if (!net_sync_parse_cluster_state(line, &ev.cl_up, ev.cl_host, sizeof(ev.cl_host), &ev.cl_port)) return;
		push_event_locked(node, &ev);
		return;
	}
	if (strncmp(line, "CLUSTER_SPOT\t", 13) == 0) {
		if (node->is_coordinator) return;
		if (node->coordinator_node[0] && strcmp(p->node_id, node->coordinator_node) != 0) return;
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_CLUSTER_SPOT;
		if (!net_sync_parse_cluster_spot(line, &ev.spot)) return;
		push_event_locked(node, &ev);
		return;
	}
	if (net_sync_parse_cluster_reset(line)) {
		if (node->is_coordinator) return;
		if (node->coordinator_node[0] && strcmp(p->node_id, node->coordinator_node) != 0) return;
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_CLUSTER_RESET;
		push_event_locked(node, &ev);
		return;
	}
	if (strncmp(line, "CLUSTER_DX\t", 11) == 0) {
		if (!node->is_coordinator) return;
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_CLUSTER_DX;
		copy_str(ev.peer_node, sizeof(ev.peer_node), p->node_id);
		if (!net_sync_parse_cluster_dx(line, &ev.spot.freq_khz, ev.spot.call, sizeof(ev.spot.call),
					       ev.spot.comment, sizeof(ev.spot.comment),
					       NULL, 0)) return;
		push_event_locked(node, &ev);
		return;
	}
	if (strncmp(line, "CLUSTER_DX_NAK\t", 15) == 0) {
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_CLUSTER_DX_NAK;
		if (!net_sync_parse_cluster_dx_nak(line, ev.cl_err, sizeof(ev.cl_err))) return;
		push_event_locked(node, &ev);
		return;
	}
	if (strncmp(line, "LOCAL_SPOT\t", 11) == 0) {
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_LOCAL_SPOT;
		if (!net_sync_parse_local_spot(line, &ev.spot)) return;
		push_event_locked(node, &ev);
		return;
	}
	/* Okända icke-kritiska meddelandetyper ignoreras tyst (PROTO=1 framåtkompatibilitet) */
}
