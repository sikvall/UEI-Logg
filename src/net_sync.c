/**
 * @file net_sync.c
 * @brief LAN-synkens bakgrundstråd, NetSyncNode-API och globala wrappers.
 *
 * Peer och UDP ligger i net_sync_peer.c, koordinator och STX i
 * net_sync_coord.c, inkommande TCP-rader i net_sync_handlers.c och
 * protokollkärnan i net_sync_proto.c.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net_sync.h"
#include "net_sync_internal.h"
#include "db.h"
#include "util.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif


int64_t mono_now_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
	}
	return (int64_t)time(NULL) * 1000LL;
}

static void wake_thread(NetSyncNode *node)
{
	if (node && node->wakeup_pipe[1] >= 0) {
		char b = 1;
		ssize_t r = write(node->wakeup_pipe[1], &b, 1);
		(void)r;
	}
}

void push_event_locked(NetSyncNode *node, const NetSyncEvent *ev)
{
	if (node->evt_cnt >= node->evt_cap) {
		size_t ncap = (node->evt_cap == 0) ? 64 : node->evt_cap * 2;
		NetSyncEvent *nq = (NetSyncEvent *)malloc(ncap * sizeof(NetSyncEvent));
		if (!nq) return;
		for (size_t i = 0; i < node->evt_cnt; ++i) {
			nq[i] = node->evt_q[(node->evt_head + i) % node->evt_cap];
		}
		free(node->evt_q);
		node->evt_q = nq;
		node->evt_head = 0;
		node->evt_cap = ncap;
	}
	size_t tail = (node->evt_head + node->evt_cnt) % node->evt_cap;
	node->evt_q[tail] = *ev;
	node->evt_cnt++;
	atomic_fetch_add(&node->gen, 1);
}

static void net_sync_format_warning(const NetSyncWarnRecord *rec, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!rec || rec->kind == NET_WARN_NONE) return;

	switch (rec->kind) {
	case NET_WARN_LOG_BEACON:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_LOG_BEACON), rec->s1, rec->s2, rec->s3);
		break;
	case NET_WARN_PIN_PEER_MISSING:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_PIN_PEER_MISS), rec->s1);
		break;
	case NET_WARN_PIN_LOCAL_EMPTY:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_PIN_LOC_EMPTY), rec->s1);
		break;
	case NET_WARN_PIN_MISMATCH:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_PIN_MISMATCH), rec->s1);
		break;
	case NET_WARN_LOG_OUT:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_LOG_OUT), rec->s1, rec->s2, rec->s3);
		break;
	case NET_WARN_LOG_OUT_DIFF:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_LOG_OUT_DIFF), rec->s1);
		break;
	case NET_WARN_OTHER_CONTEST:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_OTHER_CT), rec->s1, rec->s2, rec->s3);
		break;
	case NET_WARN_LOG_IN:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_LOG_IN), rec->s1, rec->s2, rec->s3);
		break;
	case NET_WARN_PIN_IN_PEER_MISSING:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_PIN_IN_MISS), rec->s1);
		break;
	case NET_WARN_PIN_IN_MISMATCH:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_PIN_IN_MIS), rec->s1);
		break;
	case NET_WARN_PIN_IN_LOCAL_EMPTY:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_PIN_IN_EMPTY), rec->s1);
		break;
	case NET_WARN_NO_CLUSTER_SHARE:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_NO_CLU_SHARE), rec->s1);
		break;
	case NET_WARN_CONNECT_ERR:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_CONNECT_ERR), rec->s1, rec->i1, rec->s2);
		break;
	case NET_WARN_BIND_RESOLVE:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_BIND_RESOLVE), rec->s1);
		break;
	case NET_WARN_BIND_UNAVAIL:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_BIND_UNAVAIL), rec->s1);
		break;
	case NET_WARN_UDP_BIND:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_UDP_BIND), rec->i1, rec->s1);
		break;
	case NET_WARN_INCOMPAT_PEER:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_INCOMPAT),
			 rec->s1, rec->i1,
			 rec->s2[0] ? rec->s2 : i18n(MSG_NET_WARN_UNKNOWN_VER),
			 rec->i2);
		break;
	case NET_WARN_RESOLVE_HOST:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_RESOLVE_HOST), rec->s1);
		break;
	case NET_WARN_CONNECT_FAIL:
		snprintf(out, out_sz, i18n(MSG_NET_WARN_CONNECT_FAIL), rec->s1, rec->i1, rec->s2);
		break;
	case NET_WARN_NONE:
	default:
		break;
	}
}

void set_warning_rec_locked(NetSyncNode *node, const NetSyncWarnRecord *rec, int push_evt)
{
	if (!node || !rec || rec->kind == NET_WARN_NONE) return;
	node->last_warn = *rec;
	if (push_evt) {
		NetSyncEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.kind = NET_EVT_WARNING;
		net_sync_format_warning(rec, ev.warning, sizeof(ev.warning));
		push_event_locked(node, &ev);
	}
}

void clear_warning_locked(NetSyncNode *node)
{
	if (!node) return;
	memset(&node->last_warn, 0, sizeof(node->last_warn));
}


/* ========================================================================= */
/* 3. P2P-mesh bakgrundstråd (UDP-discovery, TCP, anti-entropy, failover)    */
/* ========================================================================= */

static void *net_sync_thread_fn(void *arg)
{
	NetSyncNode *node = (NetSyncNode *)arg;
	sqlite3 *ro_db = NULL;
	if (node->cfg.db_path[0] != '\0') {
		if (sqlite3_open_v2(node->cfg.db_path, &ro_db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
			sqlite3_busy_timeout(ro_db, 2000);
		} else {
			if (ro_db) sqlite3_close(ro_db);
			ro_db = NULL;
		}
	}

	pthread_mutex_lock(&node->mu);
	if (ro_db) {
		int db_max = ro_db_max_stx(ro_db);
		if (db_max > node->max_stx) node->max_stx = db_max;
	}
	recompute_coordinator_locked(node, ro_db);
	parse_manual_peers_locked(node);
	pthread_mutex_unlock(&node->mu);

	int64_t start_ms = mono_now_ms();
	int64_t last_beacon_ms = 0;
	int discover_stage = 0; /* 0 -> direkt, 1 -> +2s, 2 -> +5s, 3 -> klart */

	send_discover(node);
	send_beacon(node, ro_db, NULL);
	last_beacon_ms = start_ms;
	discover_stage = 1;

	while (atomic_load(&node->running)) {
		struct pollfd pfds[NET_SYNC_MAX_PEERS + 3];
		int nfds = 0;
		int idx_wake = -1, idx_udp = -1, idx_tcp = -1;

		pfds[nfds].fd = node->wakeup_pipe[0];
		pfds[nfds].events = POLLIN;
		pfds[nfds].revents = 0;
		idx_wake = nfds++;

		if (node->udp_fd >= 0) {
			pfds[nfds].fd = node->udp_fd;
			pfds[nfds].events = POLLIN;
			pfds[nfds].revents = 0;
			idx_udp = nfds++;
		}
		if (node->tcp_listen_fd >= 0) {
			pfds[nfds].fd = node->tcp_listen_fd;
			pfds[nfds].events = POLLIN;
			pfds[nfds].revents = 0;
			idx_tcp = nfds++;
		}

		int peer_pfd_idx[NET_SYNC_MAX_PEERS];
		pthread_mutex_lock(&node->mu);

		/* Töm utgående broadcast-kö till alla handskakade peers */
		if (node->tx_cnt > 0) {
			for (size_t t = 0; t < node->tx_cnt; ++t) {
				for (int i = 0; i < node->peer_count; ++i) {
					if (node->peers[i].handshake_done) {
						peer_queue_str(&node->peers[i], node->tx_lines[t]);
					}
				}
				free(node->tx_lines[t]);
			}
			node->tx_cnt = 0;
		}
		if (node->cl_cnt > 0) {
			for (size_t t = 0; t < node->cl_cnt; ++t) {
				for (int i = 0; i < node->peer_count; ++i) {
					PeerConn *cp = &node->peers[i];
					if (!cp->handshake_done) continue;
					if (!net_sync_caps_has(cp->caps, "cluster_share")) continue;
					if (node->cl_tx[t].node_id[0] &&
					    strcmp(node->cl_tx[t].node_id, cp->node_id) != 0) continue;
					peer_queue_str(cp, node->cl_tx[t].line);
				}
				free(node->cl_tx[t].line);
			}
			node->cl_cnt = 0;
		}
		if (node->ls_cnt > 0) {
			for (size_t t = 0; t < node->ls_cnt; ++t) {
				for (int i = 0; i < node->peer_count; ++i) {
					PeerConn *cp = &node->peers[i];
					if (!cp->handshake_done) continue;
					if (node->ls_tx[t].node_id[0] &&
					    strcmp(node->ls_tx[t].node_id, cp->node_id) != 0) continue;
					peer_queue_str(cp, node->ls_tx[t].line);
				}
				free(node->ls_tx[t].line);
			}
			node->ls_cnt = 0;
		}
		/* Skicka ev. väntande forcerad fullsynk till alla anslutna peers */
		if (node->force_resync_pending) {
			node->force_resync_pending = 0;
			for (int i = 0; i < node->peer_count; ++i) {
				if (node->peers[i].handshake_done) {
					node->peers[i].synced = 0;
					node->peers[i].force_full_sync = 1;
					send_sync_inv_to_peer(&node->peers[i], ro_db);
				}
			}
		}

		/* Skicka ev. väntande SERIAL_REQ till aktiv koordinator */
		if (node->serial_tx_pending) {
			int sent_req = 0;
			for (int i = 0; i < node->peer_count; ++i) {
				if (node->peers[i].handshake_done &&
				    strcmp(node->peers[i].node_id, node->coordinator_node) == 0) {
					peer_queue_str(&node->peers[i], node->serial_tx_line);
					sent_req = 1;
					break;
				}
			}
			node->serial_tx_pending = 0;
			if (!sent_req && node->serial_pending_id > 0) {
				node->serial_req_failed = 1;
				pthread_cond_broadcast(&node->serial_cv);
			}
		}

		int pcnt_snap = node->peer_count;
		for (int i = 0; i < pcnt_snap; ++i) {
			peer_pfd_idx[i] = nfds;
			pfds[nfds].fd = node->peers[i].fd;
			pfds[nfds].events = POLLIN;
			if (node->peers[i].connecting || node->peers[i].out_len > 0) {
				pfds[nfds].events |= POLLOUT;
			}
			pfds[nfds].revents = 0;
			nfds++;
		}
		pthread_mutex_unlock(&node->mu);

		int pr = poll(pfds, (nfds_t)nfds, 250);
		if (pr < 0) {
			if (errno == EINTR) continue;
			break;
		}

		/* 1. Wakeup pipe */
		if (idx_wake >= 0 && (pfds[idx_wake].revents & POLLIN)) {
			char drain[64];
			while (read(node->wakeup_pipe[0], drain, sizeof(drain)) > 0) {}
		}

		int64_t now = mono_now_ms();

		/* 2. UDP discovery (BEACON / DISCOVER) */
		if (idx_udp >= 0 && (pfds[idx_udp].revents & POLLIN)) {
			char ubuf[513];
			struct sockaddr_in from;
			socklen_t flen;
			ssize_t r;
			while ((flen = sizeof(from),
				r = recvfrom(node->udp_fd, ubuf, sizeof(ubuf) - 1, MSG_DONTWAIT,
					     (struct sockaddr *)&from, &flen)) > 0) {
				ubuf[r] = '\0';
				char ip_str[64] = "";
				inet_ntop(AF_INET, &from.sin_addr, ip_str, sizeof(ip_str));

				NetSyncBeacon b;
				if (net_sync_parse_beacon(ubuf, &b)) {
					if (strcmp(b.node_id, node->cfg.node_id) == 0) continue;
					pthread_mutex_lock(&node->mu);
					if (b.proto_version != NET_SYNC_PROTO_VERSION) {
						mark_incompat_locked(node, b.node_id, ip_str, b.proto_version, b.app_version);
						pthread_mutex_unlock(&node->mu);
						continue;
					}
					if (strcmp(b.log_name, node->cfg.log_name) != 0) {
						if (node->last_beacon_warn_ms == 0 ||
						    (now - node->last_beacon_warn_ms) >= 10000) {
							node->last_beacon_warn_ms = now;
							NetSyncWarnRecord wr;
							memset(&wr, 0, sizeof(wr));
							wr.kind = NET_WARN_LOG_BEACON;
							copy_str(wr.s1, sizeof(wr.s1), ip_str);
							copy_str(wr.s2, sizeof(wr.s2), node->cfg.log_name);
							copy_str(wr.s3, sizeof(wr.s3), b.log_name);
							set_warning_rec_locked(node, &wr, 1);
						}
						pthread_mutex_unlock(&node->mu);
						continue;
					}
					int local_has_pin = (node->cfg.pin[0] != '\0');
					if ((b.auth_required != 0) != local_has_pin) {
						if (node->last_beacon_warn_ms == 0 ||
						    (now - node->last_beacon_warn_ms) >= 10000) {
							node->last_beacon_warn_ms = now;
							NetSyncWarnRecord wr;
							memset(&wr, 0, sizeof(wr));
							wr.kind = local_has_pin ? NET_WARN_PIN_PEER_MISSING : NET_WARN_PIN_LOCAL_EMPTY;
							copy_str(wr.s1, sizeof(wr.s1), ip_str);
							set_warning_rec_locked(node, &wr, 1);
						}
						pthread_mutex_unlock(&node->mu);
						continue;
					}
					if (strcmp(node->cfg.node_id, b.node_id) < 0) {
						/* Deterministisk koppling: lägst node_id initierar TCP.
						 * Om peern startat om på ny lyssnarport eller gammal socket är död, uppdatera direkt. */
						const char *dial_ip = ip_str;
						if (!node->has_specific_bind &&
						    strncmp(ip_str, "127.", 4) != 0 &&
						    is_local_host_ip(node, ip_str)) {
							dial_ip = "127.0.0.1";
						}
						for (int ei = 0; ei < node->peer_count; ++ei) {
							if (strcmp(node->peers[ei].node_id, b.node_id) == 0 &&
							    ((node->peers[ei].outbound && node->peers[ei].tcp_port != b.tcp_port) ||
							     peer_socket_is_dead(node->peers[ei].fd) ||
							     (!node->peers[ei].handshake_done && now - node->peers[ei].connected_ms > 2000))) {
								retire_duplicate_peer_slot_locked(&node->peers[ei]);
							}
						}
						record_dial_target_locked(node, dial_ip, b.tcp_port, b.node_id);
						initiate_tcp_connect_locked(node, dial_ip, b.tcp_port, b.node_id);
					}
					pthread_mutex_unlock(&node->mu);
					continue;
				}
				int d_ver = 0;
				char d_node[24], d_call[32], d_log[64];
				if (net_sync_parse_discover(ubuf, &d_ver, d_node, sizeof(d_node),
							    d_call, sizeof(d_call), d_log, sizeof(d_log))) {
					if (strcmp(d_node, node->cfg.node_id) == 0) continue;
					if (strcmp(d_log, node->cfg.log_name) == 0) {
						/* Svara alltid med broadcast så lokala SO_REUSEPORT-instanser & LAN får svaret */
						send_beacon(node, ro_db, NULL);
						if (!node->cfg.loopback_only && strncmp(ip_str, "127.", 4) != 0) {
							send_beacon(node, ro_db, ip_str);
						}
					}
				}
			}
		}

		/* 3. Inkommande TCP accept() */
		if (idx_tcp >= 0 && (pfds[idx_tcp].revents & POLLIN)) {
			struct sockaddr_in cli;
			socklen_t clen;
			int cfd;
			while ((clen = sizeof(cli),
				cfd = accept(node->tcp_listen_fd, (struct sockaddr *)&cli, &clen)) >= 0) {
				set_nonblock(cfd);
				int one = 1;
				(void)setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
				(void)setsockopt(cfd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
				char ip_str[64] = "";
				inet_ntop(AF_INET, &cli.sin_addr, ip_str, sizeof(ip_str));

				pthread_mutex_lock(&node->mu);
				if (node->peer_count >= NET_SYNC_MAX_PEERS) {
					close(cfd);
				} else {
					PeerConn *p = &node->peers[node->peer_count++];
					memset(p, 0, sizeof(*p));
					p->fd = cfd;
					copy_str(p->ip, sizeof(p->ip), ip_str);
					p->tcp_port = ntohs(cli.sin_port);
					p->outbound = 0;
					p->connected_ms = now;
					p->last_rx_ms = now;
					p->last_ping_ms = now;
				}
				pthread_mutex_unlock(&node->mu);
			}
		}

		/* 4. Peer socket I/O + timeouts + keepalive */
		pthread_mutex_lock(&node->mu);
		for (int i = pcnt_snap - 1; i >= 0; --i) {
			if (i >= node->peer_count) continue;
			short rev = pfds[peer_pfd_idx[i]].revents;
			PeerConn *p = &node->peers[i];
			int drop = 0;

			if (p->fd < 0 || (rev & POLLNVAL)) {
				drop = 1;
			}
			if (!drop && p->connecting && (rev & (POLLOUT | POLLERR | POLLHUP))) {
				int so_err = 0;
				socklen_t sl = sizeof(so_err);
				if (getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &so_err, &sl) != 0 || so_err != 0) {
					NetSyncWarnRecord wr;
					memset(&wr, 0, sizeof(wr));
					wr.kind = NET_WARN_CONNECT_ERR;
					copy_str(wr.s1, sizeof(wr.s1), p->ip);
					wr.i1 = p->tcp_port;
					copy_str(wr.s2, sizeof(wr.s2), strerror(so_err ? so_err : errno));
					set_warning_rec_locked(node, &wr, 1);
					drop = 1;
				} else {
					p->connecting = 0;
					send_hello_to_peer_locked(node, p, 0, 1, NULL, 0, NULL);
				}
			}
			if (!drop && (rev & POLLIN)) {
				for (;;) {
					size_t space = sizeof(p->in_buf) - 1 - p->in_len;
					if (space == 0) { drop = 1; break; }
					ssize_t n = recv(p->fd, p->in_buf + p->in_len, space, MSG_DONTWAIT);
					if (n > 0) {
						p->in_len += (size_t)n;
						p->in_buf[p->in_len] = '\0';
						char *nl;
						while ((nl = memchr(p->in_buf, '\n', p->in_len)) != NULL) {
							size_t llen = (size_t)(nl - p->in_buf);
							*nl = '\0';
							if (llen > 0 && p->in_buf[llen - 1] == '\r') {
								p->in_buf[llen - 1] = '\0';
							}
							handle_peer_line_locked(node, i, p->in_buf, ro_db, &drop);
							size_t rem = p->in_len - (llen + 1);
							if (rem > 0) memmove(p->in_buf, nl + 1, rem);
							p->in_len = rem;
							p->in_buf[p->in_len] = '\0';
							if (drop) break;
						}
						if (drop) break;
					} else if (n == 0) {
						drop = 1;
						break;
					} else {
						if (errno == EINTR) continue;
#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
						if (errno == EAGAIN || errno == EWOULDBLOCK) break;
#else
						if (errno == EAGAIN) break;
#endif
						drop = 1;
						break;
					}
				}
			}
			if (!drop && (rev & (POLLERR | POLLHUP))) {
				drop = 1;
			}
			if (!drop && p->out_len > 0 && (rev & POLLOUT)) {
				ssize_t n = send(p->fd, p->out_buf, p->out_len, MSG_DONTWAIT | MSG_NOSIGNAL);
				if (n > 0) {
					if ((size_t)n < p->out_len) {
						memmove(p->out_buf, p->out_buf + n, p->out_len - (size_t)n);
					}
					p->out_len -= (size_t)n;
				} else if (n < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
					drop = 1;
				}
			}

			/* Keepalive & timeout */
			if (!drop && now - p->last_rx_ms > PEER_TIMEOUT_MS) {
				drop = 1;
			} else if (!drop && p->handshake_done && now - p->last_ping_ms >= PING_INTERVAL_MS) {
				char ping[48];
				snprintf(ping, sizeof(ping), "PING\tTS=%lld\n", (long long)now);
				peer_queue_str(p, ping);
				p->last_ping_ms = now;
			}

			if (drop) {
				if (p->out_len > 0 && p->fd >= 0 && !p->connecting) {
					(void)send(p->fd, p->out_buf, p->out_len, MSG_DONTWAIT | MSG_NOSIGNAL);
				}
				remove_peer_locked(node, i, ro_db);
			}
		}

		/* 5. Återanslut kända/manuella dial-targets vid behov */
		for (int d = 0; d < node->dial_count; ++d) {
			DialTarget *dt = &node->dial_targets[d];
			if (now - dt->last_attempt_ms < CONNECT_RETRY_MS) continue;
			if (dt->node_id[0] && strcmp(dt->node_id, node->cfg.node_id) == 0) continue;
			if (is_own_listener_endpoint(node, dt->ip, dt->tcp_port)) continue;
			if (dt->node_id[0] && has_peer_node_locked(node, dt->node_id, -1)) continue;
			if (has_peer_endpoint_locked(node, dt->ip, dt->tcp_port)) continue;
			dt->last_attempt_ms = now;
			initiate_tcp_connect_locked(node, dt->ip, dt->tcp_port, dt->node_id);
		}
		pthread_mutex_unlock(&node->mu);

		/* 6. Periodiska UDP-beacons (var 30:e s) & uppstarts-DISCOVER+BEACON (+2s, +5s) */
		if (discover_stage == 1 && now - start_ms >= 2000) {
			send_discover(node);
			send_beacon(node, ro_db, NULL);
			discover_stage = 2;
		} else if (discover_stage == 2 && now - start_ms >= 5000) {
			send_discover(node);
			send_beacon(node, ro_db, NULL);
			discover_stage = 3;
		}
		if (now - last_beacon_ms >= BEACON_INTERVAL_MS) {
			send_beacon(node, ro_db, NULL);
			last_beacon_ms = now;
		}
	}

	if (ro_db) sqlite3_close(ro_db);
	return NULL;
}

/* ========================================================================= */
/* 4. Multi-instans NetSyncNode API                                          */
/* ========================================================================= */

NetSyncNode *net_sync_node_start(const NetSyncStartParams *params)
{
	if (!params) return NULL;
	NetSyncNode *node = (NetSyncNode *)calloc(1, sizeof(NetSyncNode));
	if (!node) return NULL;

	node->cfg = *params;
	if (node->cfg.node_id[0] == '\0') {
		db_generate_node_id(node->cfg.node_id, sizeof(node->cfg.node_id));
	}
	if (node->cfg.log_name[0] == '\0') {
		net_sync_extract_log_stem(node->cfg.db_path, node->cfg.log_name, sizeof(node->cfg.log_name));
	}
	copy_upper_str(node->cfg.call, sizeof(node->cfg.call), node->cfg.call);
	copy_upper_str(node->local_op, sizeof(node->local_op),
		       node->cfg.op_call[0] ? node->cfg.op_call : node->cfg.call);
	copy_str(node->local_band, sizeof(node->local_band), node->cfg.band);
	copy_str(node->local_freq, sizeof(node->local_freq), node->cfg.freq);
	copy_str(node->local_contest, sizeof(node->local_contest), node->cfg.contest_id);
	node->local_show_cluster = -1;

	node->logged_max_stx = params->initial_max_stx;
	node->max_stx = params->initial_max_stx;
	node->next_serial = node->max_stx + 1;
	node->udp_fd = -1;
	node->udp_tx_fd = -1;
	node->tcp_listen_fd = -1;
	node->wakeup_pipe[0] = node->wakeup_pipe[1] = -1;

	/* Lös upp eventuell lokal NIC / IPv4-bindning */
	if (node->cfg.loopback_only) {
		copy_str(node->bind_ip, sizeof(node->bind_ip), "127.0.0.1");
		copy_str(node->bind_bcast, sizeof(node->bind_bcast), "127.255.255.255");
		node->has_specific_bind = 1;
	} else {
		int bres = net_sync_resolve_bind_addr(node->cfg.bind_addr,
						      node->bind_ip, sizeof(node->bind_ip),
						      node->bind_bcast, sizeof(node->bind_bcast));
		if (bres == 1) {
			node->has_specific_bind = 1;
		} else if (bres < 0) {
			NetSyncWarnRecord wr;
			memset(&wr, 0, sizeof(wr));
			wr.kind = NET_WARN_BIND_RESOLVE;
			copy_str(wr.s1, sizeof(wr.s1), node->cfg.bind_addr);
			node->last_warn = wr;
		}
	}

	pthread_mutex_init(&node->mu, NULL);
	{
		pthread_condattr_t cattr;
		if (pthread_condattr_init(&cattr) == 0) {
			if (pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC) == 0 &&
			    pthread_cond_init(&node->serial_cv, &cattr) == 0) {
				node->serial_cv_monotonic = 1;
			} else {
				pthread_cond_init(&node->serial_cv, NULL);
			}
			pthread_condattr_destroy(&cattr);
		} else {
			pthread_cond_init(&node->serial_cv, NULL);
		}
	}
	atomic_store(&node->gen, 1);

	if (pipe(node->wakeup_pipe) != 0) {
		net_sync_node_stop(node);
		return NULL;
	}
	set_nonblock(node->wakeup_pipe[0]);
	set_nonblock(node->wakeup_pipe[1]);

	/* TCP-lyssnare: försök önskad port, fall tillbaka till port 0 (OS-vald ledig port) */
	node->tcp_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (node->tcp_listen_fd < 0) {
		net_sync_node_stop(node);
		return NULL;
	}
	set_nonblock(node->tcp_listen_fd);
	int one = 1;
	(void)setsockopt(node->tcp_listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

	struct sockaddr_in taddr;
	memset(&taddr, 0, sizeof(taddr));
	taddr.sin_family = AF_INET;
	if (node->has_specific_bind && inet_pton(AF_INET, node->bind_ip, &taddr.sin_addr) == 1) {
		/* Bunden till specifik lokal IPv4/NIC */
	} else {
		taddr.sin_addr.s_addr = htonl(INADDR_ANY);
	}
	int want_tcp = (node->cfg.tcp_port > 0) ? node->cfg.tcp_port
		     : ((node->cfg.udp_port > 0) ? (node->cfg.udp_port + 1) : 0);
	taddr.sin_port = htons((uint16_t)want_tcp);
	if (bind(node->tcp_listen_fd, (struct sockaddr *)&taddr, sizeof(taddr)) != 0) {
		int first_err = errno;
		if (node->has_specific_bind && first_err == EADDRNOTAVAIL) {
			NetSyncWarnRecord wr;
			memset(&wr, 0, sizeof(wr));
			wr.kind = NET_WARN_BIND_UNAVAIL;
			copy_str(wr.s1, sizeof(wr.s1), node->bind_ip);
			node->last_warn = wr;
			taddr.sin_addr.s_addr = htonl(INADDR_ANY);
			copy_str(node->bind_ip, sizeof(node->bind_ip), "0.0.0.0");
			node->has_specific_bind = 0;
		}
		taddr.sin_port = 0;
		if (bind(node->tcp_listen_fd, (struct sockaddr *)&taddr, sizeof(taddr)) != 0) {
			net_sync_node_stop(node);
			return NULL;
		}
	}
	socklen_t tlen = sizeof(taddr);
	if (getsockname(node->tcp_listen_fd, (struct sockaddr *)&taddr, &tlen) == 0) {
		node->tcp_port_actual = ntohs(taddr.sin_port);
	}
	if (listen(node->tcp_listen_fd, 16) != 0) {
		net_sync_node_stop(node);
		return NULL;
	}

	/* UDP-discovery socket (SO_REUSEADDR + SO_REUSEPORT + SO_BROADCAST) */
	if (node->cfg.udp_port > 0) {
		node->udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
		if (node->udp_fd >= 0) {
			set_nonblock(node->udp_fd);
			(void)setsockopt(node->udp_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
			(void)setsockopt(node->udp_fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
			(void)setsockopt(node->udp_fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));

			struct sockaddr_in uaddr;
			memset(&uaddr, 0, sizeof(uaddr));
			uaddr.sin_family = AF_INET;
			/* Bind UDP-lyssnaren till INADDR_ANY så att broadcast (inkl. 127.255.255.255) når alla lokala sockets */
			uaddr.sin_addr.s_addr = htonl(INADDR_ANY);
			uaddr.sin_port = htons((uint16_t)node->cfg.udp_port);
			if (bind(node->udp_fd, (struct sockaddr *)&uaddr, sizeof(uaddr)) != 0) {
				NetSyncWarnRecord wr;
				memset(&wr, 0, sizeof(wr));
				wr.kind = NET_WARN_UDP_BIND;
				wr.i1 = node->cfg.udp_port;
				copy_str(wr.s1, sizeof(wr.s1), strerror(errno));
				node->last_warn = wr;
				close(node->udp_fd);
				node->udp_fd = -1;
			}
		}
		/* Vid specifik NIC/IP-bindning: öppna dedikerad sänd-socket bunden till vald lokal IP */
		if (node->has_specific_bind && !node->cfg.loopback_only) {
			node->udp_tx_fd = socket(AF_INET, SOCK_DGRAM, 0);
			if (node->udp_tx_fd >= 0) {
				set_nonblock(node->udp_tx_fd);
				(void)setsockopt(node->udp_tx_fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
				struct sockaddr_in saddr;
				memset(&saddr, 0, sizeof(saddr));
				saddr.sin_family = AF_INET;
				saddr.sin_port = 0;
				if (inet_pton(AF_INET, node->bind_ip, &saddr.sin_addr) != 1 ||
				    bind(node->udp_tx_fd, (struct sockaddr *)&saddr, sizeof(saddr)) != 0) {
					close(node->udp_tx_fd);
					node->udp_tx_fd = -1;
				}
			}
		}
	}

	atomic_store(&node->running, 1);
	if (pthread_create(&node->thread, NULL, net_sync_thread_fn, node) != 0) {
		atomic_store(&node->running, 0);
		net_sync_node_stop(node);
		return NULL;
	}
	node->thread_started = 1;
	return node;
}

void net_sync_node_signal_stop(NetSyncNode *node)
{
	if (!node) return;
	atomic_store(&node->running, 0);
	pthread_mutex_lock(&node->mu);
	node->serial_req_failed = 1;
	pthread_cond_broadcast(&node->serial_cv);
	pthread_mutex_unlock(&node->mu);
	wake_thread(node);
}

void net_sync_node_stop(NetSyncNode *node)
{
	if (!node) return;
	net_sync_node_signal_stop(node);
	if (node->thread_started) {
		pthread_join(node->thread, NULL);
		node->thread_started = 0;
	}
	for (int i = 0; i < node->peer_count; ++i) {
		peer_close_cleanup(&node->peers[i]);
	}
	if (node->udp_fd >= 0) close(node->udp_fd);
	if (node->udp_tx_fd >= 0) close(node->udp_tx_fd);
	if (node->tcp_listen_fd >= 0) close(node->tcp_listen_fd);
	if (node->wakeup_pipe[0] >= 0) close(node->wakeup_pipe[0]);
	if (node->wakeup_pipe[1] >= 0) close(node->wakeup_pipe[1]);
	for (size_t i = 0; i < node->tx_cnt; ++i) free(node->tx_lines[i]);
	free(node->tx_lines);
	for (size_t i = 0; i < node->cl_cnt; ++i) free(node->cl_tx[i].line);
	free(node->cl_tx);
	for (size_t i = 0; i < node->ls_cnt; ++i) free(node->ls_tx[i].line);
	free(node->ls_tx);
	free(node->evt_q);
	pthread_cond_destroy(&node->serial_cv);
	pthread_mutex_destroy(&node->mu);
	free(node);
}

static void queue_tx_line(NetSyncNode *node, const char *line)
{
	if (!node || !line || !line[0] || !atomic_load(&node->running)) return;
	char *dup = strdup(line);
	if (!dup) return;
	pthread_mutex_lock(&node->mu);
	if (node->tx_cnt >= node->tx_cap) {
		size_t ncap = (node->tx_cap == 0) ? 32 : node->tx_cap * 2;
		char **nl = (char **)realloc(node->tx_lines, ncap * sizeof(char *));
		if (!nl) {
			pthread_mutex_unlock(&node->mu);
			free(dup);
			return;
		}
		node->tx_lines = nl;
		node->tx_cap = ncap;
	}
	node->tx_lines[node->tx_cnt++] = dup;
	pthread_mutex_unlock(&node->mu);
	wake_thread(node);
}

static void queue_cluster_line(NetSyncNode *node, const char *target, const char *line)
{
	if (!node || !line || !line[0] || !atomic_load(&node->running)) return;
	char *dup = strdup(line);
	if (!dup) return;
	pthread_mutex_lock(&node->mu);
	if (node->cl_cnt >= node->cl_cap) {
		size_t ncap = (node->cl_cap == 0) ? 32 : node->cl_cap * 2;
		ClusterTx *nl = (ClusterTx *)realloc(node->cl_tx, ncap * sizeof(ClusterTx));
		if (!nl) {
			pthread_mutex_unlock(&node->mu);
			free(dup);
			return;
		}
		node->cl_tx = nl;
		node->cl_cap = ncap;
	}
	ClusterTx *slot = &node->cl_tx[node->cl_cnt++];
	memset(slot, 0, sizeof(*slot));
	if (target && target[0]) copy_str(slot->node_id, sizeof(slot->node_id), target);
	slot->line = dup;
	pthread_mutex_unlock(&node->mu);
	wake_thread(node);
}

static void queue_local_line(NetSyncNode *node, const char *target, const char *line)
{
	if (!node || !line || !line[0] || !atomic_load(&node->running)) return;
	char *dup = strdup(line);
	if (!dup) return;
	pthread_mutex_lock(&node->mu);
	if (node->ls_cnt >= node->ls_cap) {
		size_t ncap = (node->ls_cap == 0) ? 32 : node->ls_cap * 2;
		ClusterTx *nl = (ClusterTx *)realloc(node->ls_tx, ncap * sizeof(ClusterTx));
		if (!nl) {
			pthread_mutex_unlock(&node->mu);
			free(dup);
			return;
		}
		node->ls_tx = nl;
		node->ls_cap = ncap;
	}
	ClusterTx *slot = &node->ls_tx[node->ls_cnt++];
	memset(slot, 0, sizeof(*slot));
	if (target && target[0]) copy_str(slot->node_id, sizeof(slot->node_id), target);
	slot->line = dup;
	pthread_mutex_unlock(&node->mu);
	wake_thread(node);
}

void net_sync_node_broadcast_upsert(NetSyncNode *node, const QSO *qso)
{
	if (!node || !qso || qso->sync_uuid[0] == '\0') return;
	int stx_v = extract_stx_int(qso->stx);
	if (stx_v > 0) net_sync_node_note_stx(node, stx_v);
	QSO tmp = *qso;
	if (!tmp.sync_deleted && tmp.operator_call[0] == '\0') {
		char def_op[32] = "";
		if (node->cfg.call[0] != '\0') {
			copy_str(def_op, sizeof(def_op), node->cfg.call);
		} else {
			pthread_mutex_lock(&node->mu);
			copy_str(def_op, sizeof(def_op), node->local_op);
			pthread_mutex_unlock(&node->mu);
		}
		if (def_op[0] != '\0') {
			copy_upper_str(tmp.operator_call, sizeof(tmp.operator_call), def_op);
		}
	}
	char line[4096];
	if (net_sync_format_qso_upsert(&tmp, line, sizeof(line)) > 0) {
		queue_tx_line(node, line);
	}
}

void net_sync_node_broadcast_delete(NetSyncNode *node, const char *sync_uuid,
				    int sync_rev, int64_t updated_ms, const char *origin)
{
	if (!node || !sync_uuid || sync_uuid[0] == '\0') return;
	char line[256];
	if (net_sync_format_qso_delete(sync_uuid, sync_rev, updated_ms, origin, line, sizeof(line)) > 0) {
		queue_tx_line(node, line);
	}
}

void net_sync_node_update_local_status(NetSyncNode *node, const char *op_call,
				       const char *band, const char *freq, const char *contest_id)
{
	if (!node) return;
	pthread_mutex_lock(&node->mu);

	/* Jämför mot den trunkerade formen som faktiskt lagras, så ett oförändrat
	 * anrop (t.ex. varje TUI-varv) inte skickar en ny PEER_STATUS. */
	int changed = 0;
	if (op_call) {
		char norm[sizeof(node->local_op)];
		copy_upper_str(norm, sizeof(norm), op_call);
		if (strcmp(node->local_op, norm) != 0) {
			copy_str(node->local_op, sizeof(node->local_op), norm);
			changed = 1;
		}
	}
	if (band) {
		char norm[sizeof(node->local_band)];
		copy_str(norm, sizeof(norm), band);
		if (strcmp(node->local_band, norm) != 0) {
			copy_str(node->local_band, sizeof(node->local_band), norm);
			changed = 1;
		}
	}
	if (freq) {
		char norm[sizeof(node->local_freq)];
		copy_str(norm, sizeof(norm), freq);
		if (strcmp(node->local_freq, norm) != 0) {
			copy_str(node->local_freq, sizeof(node->local_freq), norm);
			changed = 1;
		}
	}
	if (contest_id) {
		char norm[sizeof(node->local_contest)];
		copy_str(norm, sizeof(norm), contest_id);
		if (strcmp(node->local_contest, norm) != 0) {
			copy_str(node->local_contest, sizeof(node->local_contest), norm);
			changed = 1;
		}
	}
	if (!changed) {
		pthread_mutex_unlock(&node->mu);
		return;
	}

	char line[512];
	size_t off = (size_t)snprintf(line, sizeof(line), "PEER_STATUS");
	(void)net_sync_append_kv(line, sizeof(line), &off, "OP", node->local_op);
	(void)net_sync_append_kv(line, sizeof(line), &off, "BAND", node->local_band);
	(void)net_sync_append_kv(line, sizeof(line), &off, "FREQ", node->local_freq);
	(void)net_sync_append_kv(line, sizeof(line), &off, "CONTEST", node->local_contest);
	if (node->local_show_cluster >= 0) {
		(void)net_sync_append_kv_int(line, sizeof(line), &off, "SHOW_CL", node->local_show_cluster ? 1 : 0);
	}
	if (off + 2 <= sizeof(line)) { line[off++] = '\n'; line[off] = '\0'; }
	pthread_mutex_unlock(&node->mu);

	queue_tx_line(node, line);
}

void net_sync_node_note_stx(NetSyncNode *node, int stx_nr)
{
	if (!node || stx_nr <= 0) return;
	pthread_mutex_lock(&node->mu);
	if (stx_nr > node->logged_max_stx) node->logged_max_stx = stx_nr;
	coord_remove_released_locked(node, stx_nr);
	if (stx_nr > node->max_stx) node->max_stx = stx_nr;
	if (node->next_serial <= node->max_stx) node->next_serial = node->max_stx + 1;
	pthread_mutex_unlock(&node->mu);
}

int net_sync_node_request_serial(NetSyncNode *node, const char *band,
				 const char *pending_uuid, int timeout_ms)
{
	if (!node || !atomic_load(&node->running)) return -1;
	if (timeout_ms <= 0) timeout_ms = 500;

	for (int attempt = 0; attempt < 2; ++attempt) {
		pthread_mutex_lock(&node->mu);
		if (node->is_coordinator) {
			int granted = coord_alloc_serial_locked(node);
			int next_avail = coord_next_display_serial_locked(node);
			atomic_fetch_add(&node->gen, 1);
			pthread_mutex_unlock(&node->mu);
			/* Meddela övriga peers att numret är bokat så deras förifyllda Sänt-NR hoppar fram */
			char bcast[64];
			if (snprintf(bcast, sizeof(bcast), "SERIAL_SYNC\tNEXT=%d\n", next_avail) > 0) {
				queue_tx_line(node, bcast);
			}
			return granted;
		}

		int req_id = ++node->serial_req_seq;
		node->serial_pending_id = req_id;
		node->serial_grant_id = 0;
		node->serial_grant_val = 0;
		node->serial_req_failed = 0;
		net_sync_format_serial_req(req_id, band, pending_uuid,
					   node->serial_tx_line, sizeof(node->serial_tx_line));
		node->serial_tx_pending = 1;
		wake_thread(node);

		struct timespec ts;
		clock_gettime(node->serial_cv_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME, &ts);
		ts.tv_sec += timeout_ms / 1000;
		ts.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
		if (ts.tv_nsec >= 1000000000L) {
			ts.tv_sec += 1;
			ts.tv_nsec -= 1000000000L;
		}

		int wait_rc = 0;
		while (node->serial_grant_id != req_id && !node->serial_req_failed &&
		       atomic_load(&node->running) && wait_rc == 0) {
			wait_rc = pthread_cond_timedwait(&node->serial_cv, &node->mu, &ts);
		}
		int got_val = (node->serial_grant_id == req_id) ? node->serial_grant_val : -1;
		int failed = node->serial_req_failed;
		node->serial_pending_id = 0;
		pthread_mutex_unlock(&node->mu);

		if (got_val > 0) return got_val;
		if (!failed) break; /* Timeout utan failover — ge upp */
		/* Koordinator föll bort under begäran: försök en gång till mot ny koordinator */
	}
	return -1;
}

int net_sync_node_get_next_serial(NetSyncNode *node)
{
	if (!node || !atomic_load(&node->running)) return 0;
	pthread_mutex_lock(&node->mu);
	int next_nr = coord_next_display_serial_locked(node);
	pthread_mutex_unlock(&node->mu);
	return next_nr;
}

void net_sync_node_release_serial(NetSyncNode *node, int stx_nr)
{
	if (!node || stx_nr <= 0 || !atomic_load(&node->running)) return;
	pthread_mutex_lock(&node->mu);
	if (node->is_coordinator) {
		if (coord_release_serial_locked(node, stx_nr)) {
			int next_avail = coord_next_display_serial_locked(node);
			atomic_fetch_add(&node->gen, 1);
			pthread_mutex_unlock(&node->mu);
			char bcast[64];
			if (snprintf(bcast, sizeof(bcast), "SERIAL_SYNC\tNEXT=%d\n", next_avail) > 0) {
				queue_tx_line(node, bcast);
			}
			return;
		}
		pthread_mutex_unlock(&node->mu);
		return;
	}
	pthread_mutex_unlock(&node->mu);

	/* Peer skickar SERIAL_RELEASE till koordinatorn (via broadcast-kö; endast koordinatorn agerar) */
	char line[64];
	if (snprintf(line, sizeof(line), "SERIAL_RELEASE\tSTX=%d\n", stx_nr) > 0) {
		queue_tx_line(node, line);
	}
}

int net_sync_node_pop_event(NetSyncNode *node, NetSyncEvent *out)
{
	if (!node || !out) return 0;
	pthread_mutex_lock(&node->mu);
	if (node->evt_cnt == 0) {
		pthread_mutex_unlock(&node->mu);
		return 0;
	}
	*out = node->evt_q[node->evt_head];
	node->evt_head = (node->evt_head + 1) % node->evt_cap;
	node->evt_cnt--;
	pthread_mutex_unlock(&node->mu);
	return 1;
}

void net_sync_node_get_status(NetSyncNode *node, NetSyncStatus *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!node) return;
	pthread_mutex_lock(&node->mu);
	out->running = atomic_load(&node->running);
	copy_str(out->node_id, sizeof(out->node_id), node->cfg.node_id);
	out->prio = node->cfg.prio ? 1 : 0;
	out->udp_port = node->cfg.udp_port;
	out->tcp_port = node->tcp_port_actual;
	copy_str(out->bind_addr, sizeof(out->bind_addr), node->bind_ip[0] ? node->bind_ip : "0.0.0.0");
	out->is_coordinator = node->is_coordinator;
	copy_str(out->coordinator_node, sizeof(out->coordinator_node), node->coordinator_node);
	out->incompat_count = node->incompat_count;
	NetSyncWarnRecord warn_copy = node->last_warn;

	int cnt = 0;
	for (int i = 0; i < node->peer_count && cnt < NET_SYNC_MAX_PEERS; ++i) {
		const PeerConn *p = &node->peers[i];
		if (!p->handshake_done) continue;
		NetSyncPeerInfo *pi = &out->peers[cnt++];
		copy_str(pi->node_id, sizeof(pi->node_id), p->node_id);
		copy_str(pi->ip, sizeof(pi->ip), p->ip);
		pi->tcp_port = p->tcp_port;
		pi->prio = p->prio;
		copy_str(pi->app_version, sizeof(pi->app_version), p->app_version);
		copy_str(pi->op_call, sizeof(pi->op_call), p->op_call);
		copy_str(pi->band, sizeof(pi->band), p->band);
		copy_str(pi->freq, sizeof(pi->freq), p->freq);
		copy_str(pi->contest_id, sizeof(pi->contest_id), p->contest_id);
		pi->is_coordinator = (strcmp(p->node_id, node->coordinator_node) == 0) ? 1 : 0;
		pi->synced = p->synced;
	}
	out->peer_count = cnt;
	pthread_mutex_unlock(&node->mu);
	net_sync_format_warning(&warn_copy, out->last_warning, sizeof(out->last_warning));
}

unsigned int net_sync_node_get_generation(NetSyncNode *node)
{
	return node ? atomic_load(&node->gen) : 0;
}

void net_sync_node_force_full_sync(NetSyncNode *node)
{
	if (!node || !atomic_load(&node->running)) return;
	pthread_mutex_lock(&node->mu);
	node->force_resync_pending = 1;
	pthread_mutex_unlock(&node->mu);
	wake_thread(node);
}

/* ========================================================================= */
/* 5. Globala bekvämlighetswrappers för UEI-Logg                             */
/* ========================================================================= */

static NetSyncNode *g_net_node = NULL;

void net_sync_init(void)
{
	g_net_node = NULL;
}

int net_sync_start(const StationSettings *st, const char *db_path,
		   const char *contest_id, const char *band, const char *freq,
		   int initial_max_stx)
{
	net_sync_stop();
	if (!st || !st->net_sync.enabled) return 0;

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	(void)db_backfill_sync_uuids(node_id);

	NetSyncStartParams p;
	memset(&p, 0, sizeof(p));
	copy_str(p.db_path, sizeof(p.db_path), db_path ? db_path : "");
	copy_str(p.call, sizeof(p.call), st->call);
	copy_str(p.op_call, sizeof(p.op_call), station_effective_operator(st));
	net_sync_extract_log_stem(p.db_path, p.log_name, sizeof(p.log_name));
	copy_str(p.contest_id, sizeof(p.contest_id), contest_id ? contest_id : "");
	copy_str(p.band, sizeof(p.band), band ? band : "");
	copy_str(p.freq, sizeof(p.freq), freq ? freq : "");
	copy_str(p.node_id, sizeof(p.node_id), node_id);
	p.prio = st->net_sync.prio ? 1 : 0;
	p.udp_port = (st->net_sync.port > 0) ? st->net_sync.port : NET_SYNC_DEFAULT_PORT;
	p.tcp_port = (st->net_sync.tcp_port > 0) ? st->net_sync.tcp_port : (p.udp_port + 1);
	copy_str(p.bind_addr, sizeof(p.bind_addr), st->net_sync.bind_addr);
	copy_str(p.peers, sizeof(p.peers), st->net_sync.peers);
	copy_str(p.pin, sizeof(p.pin), st->net_sync.pin);
	p.initial_max_stx = initial_max_stx;

	g_net_node = net_sync_node_start(&p);
	return g_net_node ? 0 : -1;
}

void net_sync_signal_stop(void)
{
	if (g_net_node) net_sync_node_signal_stop(g_net_node);
}

void net_sync_stop(void)
{
	if (g_net_node) {
		net_sync_node_stop(g_net_node);
		g_net_node = NULL;
	}
}

int net_sync_is_running(void)
{
	return (g_net_node != NULL && atomic_load(&g_net_node->running)) ? 1 : 0;
}

void net_sync_broadcast_upsert(const QSO *qso)
{
	if (g_net_node) net_sync_node_broadcast_upsert(g_net_node, qso);
}

void net_sync_broadcast_delete(const char *sync_uuid, int sync_rev, int64_t updated_ms, const char *origin)
{
	if (g_net_node) net_sync_node_broadcast_delete(g_net_node, sync_uuid, sync_rev, updated_ms, origin);
}

void net_sync_update_local_status(const char *op_call, const char *band,
				  const char *freq, const char *contest_id)
{
	if (g_net_node) net_sync_node_update_local_status(g_net_node, op_call, band, freq, contest_id);
}

void net_sync_force_full_sync(void)
{
	if (g_net_node) net_sync_node_force_full_sync(g_net_node);
}

int net_sync_request_serial(const char *band, const char *pending_uuid, int timeout_ms)
{
	return g_net_node ? net_sync_node_request_serial(g_net_node, band, pending_uuid, timeout_ms) : -1;
}

int net_sync_get_next_serial(void)
{
	return g_net_node ? net_sync_node_get_next_serial(g_net_node) : 0;
}

void net_sync_release_serial(int stx_nr)
{
	if (g_net_node) net_sync_node_release_serial(g_net_node, stx_nr);
}

int net_sync_pop_event(NetSyncEvent *out)
{
	return g_net_node ? net_sync_node_pop_event(g_net_node, out) : 0;
}

void net_sync_get_status(NetSyncStatus *out)
{
	if (g_net_node) net_sync_node_get_status(g_net_node, out);
	else if (out) memset(out, 0, sizeof(*out));
}

unsigned int net_sync_get_generation(void)
{
	return g_net_node ? net_sync_node_get_generation(g_net_node) : 0;
}

void net_sync_set_show_cluster(int on)
{
	NetSyncNode *node = g_net_node;
	if (!node || !atomic_load(&node->running)) return;
	on = on ? 1 : 0;
	pthread_mutex_lock(&node->mu);
	if (node->local_show_cluster == on) {
		pthread_mutex_unlock(&node->mu);
		return;
	}
	node->local_show_cluster = on;
	char line[512];
	size_t off = (size_t)snprintf(line, sizeof(line), "PEER_STATUS");
	(void)net_sync_append_kv(line, sizeof(line), &off, "OP", node->local_op);
	(void)net_sync_append_kv(line, sizeof(line), &off, "BAND", node->local_band);
	(void)net_sync_append_kv(line, sizeof(line), &off, "FREQ", node->local_freq);
	(void)net_sync_append_kv(line, sizeof(line), &off, "CONTEST", node->local_contest);
	(void)net_sync_append_kv_int(line, sizeof(line), &off, "SHOW_CL", on);
	if (off + 2 <= sizeof(line)) { line[off++] = '\n'; line[off] = '\0'; }
	pthread_mutex_unlock(&node->mu);
	queue_tx_line(node, line);
}

int net_sync_coordinator_has_cluster_share(void)
{
	NetSyncNode *node = g_net_node;
	if (!node || !atomic_load(&node->running)) return 0;
	pthread_mutex_lock(&node->mu);
	int yes = 0;
	if (node->is_coordinator) {
		yes = 1;
	} else if (node->coordinator_node[0]) {
		for (int i = 0; i < node->peer_count; ++i) {
			PeerConn *p = &node->peers[i];
			if (!p->handshake_done) continue;
			if (strcmp(p->node_id, node->coordinator_node) != 0) continue;
			yes = net_sync_caps_has(p->caps, "cluster_share");
			break;
		}
	}
	pthread_mutex_unlock(&node->mu);
	return yes;
}

int net_sync_cluster_peers_want(void)
{
	NetSyncNode *node = g_net_node;
	if (!node || !atomic_load(&node->running)) return 0;
	pthread_mutex_lock(&node->mu);
	int n = 0;
	for (int i = 0; i < node->peer_count; ++i) {
		PeerConn *p = &node->peers[i];
		if (!p->handshake_done) continue;
		if (!net_sync_caps_has(p->caps, "cluster_share")) continue;
		if (p->show_cluster) n++;
	}
	pthread_mutex_unlock(&node->mu);
	return n;
}

void net_sync_cluster_state(int up, const char *host, int port)
{
	char line[256];
	if (net_sync_format_cluster_state(up, host, port, line, sizeof(line)) > 0) {
		queue_cluster_line(g_net_node, NULL, line);
	}
}

void net_sync_cluster_spot(const DxSpot *spot)
{
	char line[512];
	if (net_sync_format_cluster_spot(spot, line, sizeof(line)) > 0) {
		queue_cluster_line(g_net_node, NULL, line);
	}
}

void net_sync_cluster_replay(const DxSpot *spots, int count, const char *only_node)
{
	char line[512];
	if (snprintf(line, sizeof(line), "CLUSTER_RESET\n") > 0) {
		queue_cluster_line(g_net_node, only_node, line);
	}
	if (!spots || count <= 0) return;
	for (int i = 0; i < count; ++i) {
		if (net_sync_format_cluster_spot(&spots[i], line, sizeof(line)) > 0) {
			queue_cluster_line(g_net_node, only_node, line);
		}
	}
}

void net_sync_cluster_dx(double freq_khz, const char *call, const char *comment, const char *op)
{
	char line[512];
	if (net_sync_format_cluster_dx(freq_khz, call, comment, op, line, sizeof(line)) > 0) {
		queue_cluster_line(g_net_node, NULL, line);
	}
}

void net_sync_cluster_dx_nak(const char *node_id, const char *err)
{
	char line[128];
	if (!node_id || !node_id[0]) return;
	if (net_sync_format_cluster_dx_nak(err, line, sizeof(line)) > 0) {
		queue_cluster_line(g_net_node, node_id, line);
	}
}

void net_sync_local_spot(const DxSpot *spot)
{
	char line[512];
	if (net_sync_format_local_spot(spot, line, sizeof(line)) > 0) {
		queue_local_line(g_net_node, NULL, line);
	}
}

void net_sync_local_replay(const DxSpot *spots, int count, const char *only_node)
{
	char line[512];
	int i;

	if (!spots || count <= 0) return;
	for (i = 0; i < count; ++i) {
		if (net_sync_format_local_spot(&spots[i], line, sizeof(line)) > 0) {
			queue_local_line(g_net_node, only_node, line);
		}
	}
}
