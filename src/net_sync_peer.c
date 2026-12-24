/**
 * @file net_sync_peer.c
 * @brief Peer-kö, uppringning, UDP-beacon och bind-adress för LAN-synken.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net_sync_internal.h"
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

void set_nonblock(int fd)
{
	int fl = fcntl(fd, F_GETFL, 0);
	if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

void peer_queue_bytes(PeerConn *p, const char *data, size_t len)
{
	if (!p || !data || len == 0) return;
	if (p->out_len + len > p->out_cap) {
		size_t ncap = (p->out_cap == 0) ? 4096 : p->out_cap * 2;
		while (ncap < p->out_len + len) ncap *= 2;
		if (ncap > 32 * 1024 * 1024) return; /* Skydd mot obegränsad kö */
		char *nb = (char *)realloc(p->out_buf, ncap);
		if (!nb) return;
		p->out_buf = nb;
		p->out_cap = ncap;
	}
	memcpy(p->out_buf + p->out_len, data, len);
	p->out_len += len;
}

void peer_queue_str(PeerConn *p, const char *s)
{
	if (s) peer_queue_bytes(p, s, strlen(s));
}

void peer_close_cleanup(PeerConn *p)
{
	if (!p) return;
	if (p->fd >= 0) {
		close(p->fd);
		p->fd = -1;
	}
	free(p->out_buf);
	p->out_buf = NULL;
	p->out_len = p->out_cap = 0;
	free(p->need_uuids);
	p->need_uuids = NULL;
	p->need_cnt = p->need_cap = 0;
}

static int is_incompat_locked(const NetSyncNode *node, const char *node_id, const char *ip)
{
	for (int i = 0; i < node->incompat_count; ++i) {
		if (node_id && node_id[0] && strcmp(node->incompat[i].node_id, node_id) == 0) return 1;
		if ((!node_id || !node_id[0]) && ip && ip[0] && strcmp(node->incompat[i].ip, ip) == 0) return 1;
	}
	return 0;
}

void mark_incompat_locked(NetSyncNode *node, const char *node_id, const char *ip,
				 int peer_proto, const char *peer_app)
{
	if (is_incompat_locked(node, node_id, ip)) return;
	if (node->incompat_count < NET_SYNC_MAX_INCOMPAT) {
		IncompatPeer *ic = &node->incompat[node->incompat_count++];
		memset(ic, 0, sizeof(*ic));
		copy_str(ic->node_id, sizeof(ic->node_id), node_id ? node_id : "");
		copy_str(ic->ip, sizeof(ic->ip), ip ? ip : "");
	}
	NetSyncWarnRecord wr;
	memset(&wr, 0, sizeof(wr));
	wr.kind = NET_WARN_INCOMPAT_PEER;
	copy_str(wr.s1, sizeof(wr.s1), (ip && ip[0]) ? ip : (node_id ? node_id : "?"));
	wr.i1 = peer_proto;
	copy_str(wr.s2, sizeof(wr.s2), (peer_app && peer_app[0]) ? peer_app : "");
	wr.i2 = NET_SYNC_PROTO_VERSION;
	set_warning_rec_locked(node, &wr, 1);
}

static int ro_db_qso_count(sqlite3 *ro_db)
{
	if (!ro_db) return 0;
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(ro_db,
			       "SELECT COUNT(*) FROM qsos WHERE COALESCE(sync_deleted, 0) = 0;",
			       -1, &stmt, NULL) != SQLITE_OK) {
		return 0;
	}
	int cnt = 0;
	if (sqlite3_step(stmt) == SQLITE_ROW) cnt = sqlite3_column_int(stmt, 0);
	sqlite3_finalize(stmt);
	return cnt;
}

void send_hello_to_peer_locked(NetSyncNode *node, PeerConn *p, int is_ack, int ok, const char *err_code, int peer_proto, const char *peer_app)
{
	NetSyncHello h;
	memset(&h, 0, sizeof(h));
	h.ok = ok;
	h.proto_version = NET_SYNC_PROTO_VERSION;
	copy_str(h.app_version, sizeof(h.app_version), APP_VERSION);
	copy_str(h.caps, sizeof(h.caps), NET_SYNC_CAPS_V1);
	copy_str(h.node_id, sizeof(h.node_id), node->cfg.node_id);
	h.prio = node->cfg.prio ? 1 : 0;
	copy_str(h.call, sizeof(h.call), node->cfg.call);
	copy_str(h.op_call, sizeof(h.op_call), node->local_op);
	copy_str(h.log_name, sizeof(h.log_name), node->cfg.log_name);
	copy_str(h.contest_id, sizeof(h.contest_id), node->local_contest);
	copy_str(h.band, sizeof(h.band), node->local_band);
	copy_str(h.freq, sizeof(h.freq), node->local_freq);
	if (err_code && err_code[0]) copy_str(h.err_code, sizeof(h.err_code), err_code);
	h.peer_proto = peer_proto;
	if (peer_app && peer_app[0]) copy_str(h.peer_app, sizeof(h.peer_app), peer_app);

	if (node->cfg.pin[0] != '\0') {
		char payload[128];
		snprintf(payload, sizeof(payload), "%s|%s", h.node_id, h.log_name);
		net_sync_hmac_sha256_hex(node->cfg.pin, payload, h.auth_hex);
	}

	char line[1024];
	int n = is_ack ? net_sync_format_hello_ack(&h, line, sizeof(line))
		       : net_sync_format_hello(&h, line, sizeof(line));
	if (n > 0) peer_queue_bytes(p, line, (size_t)n);
}

void send_sync_inv_to_peer(PeerConn *p, sqlite3 *ro_db)
{
	if (!ro_db) {
		peer_queue_str(p, "SYNC_INV_END\n");
		return;
	}
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(ro_db,
			       "SELECT sync_uuid, COALESCE(sync_rev, 1) FROM qsos WHERE sync_uuid != '';",
			       -1, &stmt, NULL) != SQLITE_OK) {
		peer_queue_str(p, "SYNC_INV_END\n");
		return;
	}
	char line[2048];
	size_t off = 0;
	int batch = 0;
	while (sqlite3_step(stmt) == SQLITE_ROW) {
		const unsigned char *u = sqlite3_column_text(stmt, 0);
		int rev = sqlite3_column_int(stmt, 1);
		if (!u || !u[0]) continue;
		if (batch == 0) {
			off = (size_t)snprintf(line, sizeof(line), "SYNC_INV\tITEMS=");
		}
		int n = snprintf(line + off, sizeof(line) - off, "%s%s:%d",
				 (batch > 0) ? "," : "", (const char *)u, rev);
		if (n < 0 || off + (size_t)n + 2 >= sizeof(line)) {
			line[off++] = '\n';
			line[off] = '\0';
			peer_queue_bytes(p, line, off);
			off = (size_t)snprintf(line, sizeof(line), "SYNC_INV\tITEMS=%s:%d",
					       (const char *)u, rev);
			batch = 1;
		} else {
			off += (size_t)n;
			batch++;
			if (batch >= 25) {
				line[off++] = '\n';
				line[off] = '\0';
				peer_queue_bytes(p, line, off);
				batch = 0;
				off = 0;
			}
		}
	}
	if (batch > 0 && off > 0) {
		line[off++] = '\n';
		line[off] = '\0';
		peer_queue_bytes(p, line, off);
	}
	sqlite3_finalize(stmt);
	peer_queue_str(p, "SYNC_INV_END\n");
}

void peer_add_need_uuid(PeerConn *p, const char *uuid)
{
	if (!p || !uuid || !uuid[0]) return;
	if (p->need_cnt >= p->need_cap) {
		size_t ncap = (p->need_cap == 0) ? 32 : p->need_cap * 2;
		char (*nu)[36] = (char (*)[36])realloc(p->need_uuids, ncap * sizeof(*nu));
		if (!nu) return;
		p->need_uuids = nu;
		p->need_cap = ncap;
	}
	copy_str(p->need_uuids[p->need_cnt++], 36, uuid);
}

void peer_flush_sync_get(PeerConn *p)
{
	if (p->need_cnt == 0) {
		p->synced = 1;
		return;
	}
	char line[2048];
	size_t off = 0;
	int batch = 0;
	for (size_t i = 0; i < p->need_cnt; ++i) {
		if (batch == 0) {
			off = (size_t)snprintf(line, sizeof(line), "SYNC_GET\tUUIDS=");
		}
		int n = snprintf(line + off, sizeof(line) - off, "%s%s",
				 (batch > 0) ? "," : "", p->need_uuids[i]);
		if (n < 0 || off + (size_t)n + 2 >= sizeof(line)) {
			line[off++] = '\n';
			line[off] = '\0';
			peer_queue_bytes(p, line, off);
			off = (size_t)snprintf(line, sizeof(line), "SYNC_GET\tUUIDS=%s", p->need_uuids[i]);
			batch = 1;
		} else {
			off += (size_t)n;
			batch++;
			if (batch >= 20) {
				line[off++] = '\n';
				line[off] = '\0';
				peer_queue_bytes(p, line, off);
				batch = 0;
				off = 0;
			}
		}
	}
	if (batch > 0 && off > 0) {
		line[off++] = '\n';
		line[off] = '\0';
		peer_queue_bytes(p, line, off);
	}
	p->need_cnt = 0;
}

static void send_udp_packet(NetSyncNode *node, const char *payload, size_t len, const char *direct_ip)
{
	int tx_fd = (node->udp_tx_fd >= 0) ? node->udp_tx_fd : node->udp_fd;
	if (tx_fd < 0 || node->cfg.udp_port <= 0) return;

	if (direct_ip && direct_ip[0]) {
		struct sockaddr_in dst;
		memset(&dst, 0, sizeof(dst));
		dst.sin_family = AF_INET;
		dst.sin_port = htons((uint16_t)node->cfg.udp_port);
		if (inet_pton(AF_INET, direct_ip, &dst.sin_addr) == 1) {
			(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
				     (struct sockaddr *)&dst, sizeof(dst));
		}
		return;
	}

	if (node->cfg.loopback_only) {
		struct sockaddr_in dst;
		memset(&dst, 0, sizeof(dst));
		dst.sin_family = AF_INET;
		dst.sin_port = htons((uint16_t)node->cfg.udp_port);
		(void)inet_pton(AF_INET, "127.255.255.255", &dst.sin_addr);
		(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
			     (struct sockaddr *)&dst, sizeof(dst));
		return;
	}

	if (node->has_specific_bind && node->bind_bcast[0] != '\0') {
		struct sockaddr_in dst;
		memset(&dst, 0, sizeof(dst));
		dst.sin_family = AF_INET;
		dst.sin_port = htons((uint16_t)node->cfg.udp_port);
		if (inet_pton(AF_INET, node->bind_bcast, &dst.sin_addr) == 1) {
			(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
				     (struct sockaddr *)&dst, sizeof(dst));
		}
		return;
	}

	/* 127.255.255.255 först (så lokala instanser på samma maskin kopplar över loopback),
	 * därefter 255.255.255.255 + alla aktiva IPv4-gränssnitts broadcast */
	struct sockaddr_in bcast;
	memset(&bcast, 0, sizeof(bcast));
	bcast.sin_family = AF_INET;
	bcast.sin_port = htons((uint16_t)node->cfg.udp_port);
	(void)inet_pton(AF_INET, "127.255.255.255", &bcast.sin_addr);
	(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
		     (struct sockaddr *)&bcast, sizeof(bcast));
	bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
	(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
		     (struct sockaddr *)&bcast, sizeof(bcast));

	struct ifaddrs *ifap = NULL;
	if (getifaddrs(&ifap) == 0 && ifap != NULL) {
		for (struct ifaddrs *ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
			if (!ifa->ifa_broadaddr) continue;
			if (!(ifa->ifa_flags & IFF_UP) || !(ifa->ifa_flags & IFF_BROADCAST)) continue;
			if (ifa->ifa_broadaddr->sa_family != AF_INET) continue;
			struct sockaddr_in dst = *(struct sockaddr_in *)ifa->ifa_broadaddr;
			dst.sin_port = htons((uint16_t)node->cfg.udp_port);
			(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
				     (struct sockaddr *)&dst, sizeof(dst));
		}
		freeifaddrs(ifap);
	}
}

void send_beacon(NetSyncNode *node, sqlite3 *ro_db, const char *direct_ip)
{
	NetSyncBeacon b;
	memset(&b, 0, sizeof(b));
	b.proto_version = NET_SYNC_PROTO_VERSION;
	copy_str(b.app_version, sizeof(b.app_version), APP_VERSION);
	copy_str(b.node_id, sizeof(b.node_id), node->cfg.node_id);
	b.prio = node->cfg.prio ? 1 : 0;
	copy_str(b.call, sizeof(b.call), node->cfg.call);
	copy_str(b.log_name, sizeof(b.log_name), node->cfg.log_name);
	b.tcp_port = node->tcp_port_actual;
	b.qso_count = ro_db_qso_count(ro_db);
	b.auth_required = (node->cfg.pin[0] != '\0') ? 1 : 0;

	char msg[512];
	int n = net_sync_format_beacon(&b, msg, sizeof(msg));
	if (n > 0) send_udp_packet(node, msg, (size_t)n, direct_ip);
}

void send_discover(NetSyncNode *node)
{
	char msg[256];
	int n = net_sync_format_discover(NET_SYNC_PROTO_VERSION, node->cfg.node_id,
					 node->cfg.call, node->cfg.log_name, msg, sizeof(msg));
	if (n > 0) send_udp_packet(node, msg, (size_t)n, NULL);
}

int has_peer_node_locked(const NetSyncNode *node, const char *peer_node_id, int skip_idx)
{
	if (!peer_node_id || !peer_node_id[0]) return 0;
	for (int i = 0; i < node->peer_count; ++i) {
		if (i == skip_idx) continue;
		if (strcmp(node->peers[i].node_id, peer_node_id) == 0) return 1;
	}
	return 0;
}

int has_peer_endpoint_locked(const NetSyncNode *node, const char *ip, int port)
{
	for (int i = 0; i < node->peer_count; ++i) {
		if (strcmp(node->peers[i].ip, ip) == 0 && node->peers[i].tcp_port == port) return 1;
	}
	return 0;
}

int is_local_host_ip(const NetSyncNode *node, const char *ip)
{
	if (!ip || !ip[0]) return 0;
	if (strncmp(ip, "127.", 4) == 0 || strcasecmp(ip, "localhost") == 0) return 1;
	if (node && node->bind_ip[0] != '\0' &&
	    strcmp(node->bind_ip, "0.0.0.0") != 0 &&
	    strcmp(ip, node->bind_ip) == 0) {
		return 1;
	}
	struct in_addr target;
	if (inet_pton(AF_INET, ip, &target) != 1) return 0;

	int match = 0;
	struct ifaddrs *ifap = NULL;
	if (getifaddrs(&ifap) == 0 && ifap != NULL) {
		for (struct ifaddrs *ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
			if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
			if (!(ifa->ifa_flags & IFF_UP)) continue;
			struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
			if (sa->sin_addr.s_addr == target.s_addr) {
				match = 1;
				break;
			}
		}
		freeifaddrs(ifap);
	}
	return match;
}

int is_own_listener_endpoint(const NetSyncNode *node, const char *ip, int tcp_port)
{
	if (!node || node->tcp_port_actual <= 0 || tcp_port != node->tcp_port_actual) return 0;
	if (node->has_specific_bind && node->bind_ip[0] != '\0' && strcmp(node->bind_ip, "0.0.0.0") != 0) {
		return (ip && strcmp(ip, node->bind_ip) == 0) ? 1 : 0;
	}
	return is_local_host_ip(node, ip);
}

int peer_socket_is_dead(int fd)
{
	if (fd < 0) return 1;
	char c = 0;
	ssize_t r = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
	if (r == 0) return 1;
	if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return 1;
	return 0;
}

void retire_duplicate_peer_slot_locked(PeerConn *old)
{
	if (!old) return;
	if (old->fd >= 0) {
		close(old->fd);
		old->fd = -1;
	}
	old->node_id[0] = '\0';
	old->handshake_done = 0;
	old->connecting = 0;
	old->out_len = 0;
	old->last_rx_ms = 0;
}

void bind_dial_target_node_id_locked(NetSyncNode *node, const PeerConn *p, const char *peer_node_id)
{
	if (!node || !p || !peer_node_id || !peer_node_id[0] || !p->outbound) return;
	for (int i = 0; i < node->dial_count; ++i) {
		if (strcmp(node->dial_targets[i].ip, p->ip) == 0 &&
		    node->dial_targets[i].tcp_port == p->tcp_port) {
			copy_str(node->dial_targets[i].node_id, sizeof(node->dial_targets[i].node_id), peer_node_id);
		}
	}
}

/**
 * @brief Löser upp dubblettanslutningar mot samma peer_node_id deterministiskt och symmetriskt.
 * @return 0 om anslutning p_idx ska behållas, -1 om p_idx ska stängas till förmån för befintlig session.
 */
int resolve_duplicate_peer_locked(NetSyncNode *node, int p_idx, const char *peer_node_id)
{
	PeerConn *p = &node->peers[p_idx];
	int64_t now = mono_now_ms();
	int want_outbound = (strcmp(node->cfg.node_id, peer_node_id) < 0) ? 1 : 0;

	for (int ei = 0; ei < node->peer_count; ++ei) {
		if (ei == p_idx) continue;
		PeerConn *old = &node->peers[ei];
		if (strcmp(old->node_id, peer_node_id) != 0) continue;

		if (!old->handshake_done) {
			if (old->outbound == p->outbound || (now - old->connected_ms) > 1500 || peer_socket_is_dead(old->fd)) {
				retire_duplicate_peer_slot_locked(old);
			}
			/* Låt pågående motsatt handskakning slutföras eller tima ut (NAT-säkert) */
			continue;
		}

		int64_t age = now - old->last_rx_ms;
		if (peer_socket_is_dead(old->fd) ||
		    age > (PING_INTERVAL_MS + 1500) ||
		    old->outbound == p->outbound) {
			/* Gammal halvdöd socket eller omstartad peer i samma riktning: ersätt med ny */
			retire_duplicate_peer_slot_locked(old);
			continue;
		}

		/* Båda riktningarna är friska (Simultaneous Open): behåll kanonisk riktning på båda sidor */
		if (p->outbound == want_outbound) {
			retire_duplicate_peer_slot_locked(old);
		} else {
			return -1;
		}
	}
	return 0;
}

void initiate_tcp_connect_locked(NetSyncNode *node, const char *ip, int tcp_port, const char *known_node_id)
{
	if (node->peer_count >= NET_SYNC_MAX_PEERS) return;
	if (known_node_id && strcmp(known_node_id, node->cfg.node_id) == 0) return;
	if (is_own_listener_endpoint(node, ip, tcp_port)) return;
	if (is_incompat_locked(node, known_node_id, ip)) return;
	if (known_node_id && known_node_id[0] && has_peer_node_locked(node, known_node_id, -1)) return;
	if (has_peer_endpoint_locked(node, ip, tcp_port)) return;

	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return;
	set_nonblock(fd);
	int one = 1;
	(void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	(void)setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));

	char host_copy[64];
	char id_copy[24];
	copy_str(host_copy, sizeof(host_copy), ip);
	copy_str(id_copy, sizeof(id_copy), known_node_id ? known_node_id : "");

	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)tcp_port);
	if (inet_pton(AF_INET, host_copy, &addr.sin_addr) != 1) {
		struct addrinfo hints, *res = NULL;
		memset(&hints, 0, sizeof(hints));
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		/* Släpp node->mu under blockerande DNS-uppslag så TUI/synktråd inte fryser */
		pthread_mutex_unlock(&node->mu);
		int gai_rc = getaddrinfo(host_copy, NULL, &hints, &res);
		pthread_mutex_lock(&node->mu);
		if (gai_rc != 0 || !res) {
			if (res) freeaddrinfo(res);
			NetSyncWarnRecord wr;
			memset(&wr, 0, sizeof(wr));
			wr.kind = NET_WARN_RESOLVE_HOST;
			copy_str(wr.s1, sizeof(wr.s1), host_copy);
			set_warning_rec_locked(node, &wr, 1);
			close(fd);
			return;
		}
		addr.sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
		freeaddrinfo(res);
		/* Kontrollera tillståndet igen efter omlåsning */
		if (node->peer_count >= NET_SYNC_MAX_PEERS ||
		    is_incompat_locked(node, id_copy, host_copy) ||
		    (id_copy[0] && has_peer_node_locked(node, id_copy, -1)) ||
		    has_peer_endpoint_locked(node, host_copy, tcp_port)) {
			close(fd);
			return;
		}
	}

	int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
	if (rc < 0 && errno != EINPROGRESS) {
		NetSyncWarnRecord wr;
		memset(&wr, 0, sizeof(wr));
		wr.kind = NET_WARN_CONNECT_FAIL;
		copy_str(wr.s1, sizeof(wr.s1), host_copy);
		wr.i1 = tcp_port;
		copy_str(wr.s2, sizeof(wr.s2), strerror(errno));
		set_warning_rec_locked(node, &wr, 1);
		close(fd);
		return;
	}

	PeerConn *p = &node->peers[node->peer_count++];
	memset(p, 0, sizeof(*p));
	p->fd = fd;
	copy_str(p->ip, sizeof(p->ip), host_copy);
	p->tcp_port = tcp_port;
	p->outbound = 1;
	p->connecting = (rc < 0) ? 1 : 0;
	if (id_copy[0]) copy_str(p->node_id, sizeof(p->node_id), id_copy);
	p->connected_ms = mono_now_ms();
	p->last_rx_ms = p->connected_ms;
	p->last_ping_ms = p->connected_ms;

	if (!p->connecting) {
		send_hello_to_peer_locked(node, p, 0, 1, NULL, 0, NULL);
	}
}

void record_dial_target_locked(NetSyncNode *node, const char *ip, int tcp_port, const char *node_id)
{
	if (is_own_listener_endpoint(node, ip, tcp_port)) return;
	for (int i = 0; i < node->dial_count; ++i) {
		if ((node_id && node_id[0] && strcmp(node->dial_targets[i].node_id, node_id) == 0) ||
		    (strcmp(node->dial_targets[i].ip, ip) == 0 && node->dial_targets[i].tcp_port == tcp_port)) {
			/* Behåll 127.0.0.1 för lokala instanser när efterföljande LAN-broadcast kommer in */
			if (!(!node->has_specific_bind &&
			      strncmp(node->dial_targets[i].ip, "127.", 4) == 0 &&
			      strncmp(ip, "127.", 4) != 0 &&
			      is_local_host_ip(node, ip))) {
				copy_str(node->dial_targets[i].ip, sizeof(node->dial_targets[i].ip), ip);
			}
			node->dial_targets[i].tcp_port = tcp_port;
			if (node_id && node_id[0]) copy_str(node->dial_targets[i].node_id, sizeof(node->dial_targets[i].node_id), node_id);
			return;
		}
	}
	if (node->dial_count < NET_SYNC_MAX_PEERS) {
		DialTarget *d = &node->dial_targets[node->dial_count++];
		memset(d, 0, sizeof(*d));
		copy_str(d->ip, sizeof(d->ip), ip);
		d->tcp_port = tcp_port;
		if (node_id && node_id[0]) copy_str(d->node_id, sizeof(d->node_id), node_id);
	}
}

void remove_peer_locked(NetSyncNode *node, int idx, sqlite3 *ro_db)
{
	if (idx < 0 || idx >= node->peer_count) return;
	char dropped_id[24];
	copy_str(dropped_id, sizeof(dropped_id), node->peers[idx].node_id);
	int was_coord_peer = (dropped_id[0] && strcmp(dropped_id, node->coordinator_node) == 0);
	peer_close_cleanup(&node->peers[idx]);
	if (idx < node->peer_count - 1) {
		node->peers[idx] = node->peers[node->peer_count - 1];
	}
	node->peer_count--;
	/* Tillåt omedelbart återanslutningsförsök mot tappad peer */
	if (dropped_id[0]) {
		for (int d = 0; d < node->dial_count; ++d) {
			if (strcmp(node->dial_targets[d].node_id, dropped_id) == 0) {
				node->dial_targets[d].last_attempt_ms = 0;
			}
		}
	}
	recompute_coordinator_locked(node, ro_db);
	if (was_coord_peer && node->serial_pending_id > 0) {
		/* Väcker ev. väntande SERIAL_REQ så den kan göra failover direkt */
		node->serial_req_failed = 1;
		pthread_cond_broadcast(&node->serial_cv);
	}
}

void parse_manual_peers_locked(NetSyncNode *node)
{
	if (node->cfg.peers[0] == '\0') return;
	char buf[256];
	copy_str(buf, sizeof(buf), node->cfg.peers);
	char *sp = NULL;
	for (char *tok = strtok_r(buf, ",; ", &sp); tok != NULL; tok = strtok_r(NULL, ",; ", &sp)) {
		trim_str(tok);
		if (!tok[0]) continue;
		char host[64];
		int port = (node->cfg.udp_port > 0 ? node->cfg.udp_port : NET_SYNC_DEFAULT_PORT) + 1;
		char *colon = strrchr(tok, ':');
		if (colon) {
			*colon = '\0';
			int p = atoi(colon + 1);
			if (p > 0 && p <= 65535) port = p;
		}
		copy_str(host, sizeof(host), tok);
		record_dial_target_locked(node, host, port, NULL);
	}
}

/* ========================================================================= */
/* Bind-adress (NIC-namn eller IPv4) — inte en del av protokollkärnan.       */
/* ========================================================================= */

int net_sync_resolve_bind_addr(const char *bind_spec, char *out_ip, size_t ip_sz,
			       char *out_bcast, size_t bcast_sz)
{
	if (out_ip && ip_sz > 0) copy_str(out_ip, ip_sz, "0.0.0.0");
	if (out_bcast && bcast_sz > 0) out_bcast[0] = '\0';
	if (!bind_spec || bind_spec[0] == '\0') return 0;

	char spec[64];
	copy_str(spec, sizeof(spec), bind_spec);
	trim_str(spec);
	if (spec[0] == '\0' || strcmp(spec, "0.0.0.0") == 0 || strcmp(spec, "*") == 0) {
		return 0;
	}

	struct in_addr addr_in;
	int is_ip = (inet_pton(AF_INET, spec, &addr_in) == 1);

	struct ifaddrs *ifap = NULL;
	if (getifaddrs(&ifap) == 0 && ifap != NULL) {
		for (struct ifaddrs *ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
			if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
			if (!(ifa->ifa_flags & IFF_UP)) continue;
			struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
			char cur_ip[64] = "";
			inet_ntop(AF_INET, &sin->sin_addr, cur_ip, sizeof(cur_ip));

			int match = is_ip ? (sin->sin_addr.s_addr == addr_in.s_addr)
					  : (strcmp(ifa->ifa_name, spec) == 0);
			if (match) {
				if (out_ip && ip_sz > 0) copy_str(out_ip, ip_sz, cur_ip);
				if (out_bcast && bcast_sz > 0) {
					if (ifa->ifa_flags & IFF_LOOPBACK) {
						copy_str(out_bcast, bcast_sz, "127.255.255.255");
					} else if ((ifa->ifa_flags & IFF_BROADCAST) && ifa->ifa_broadaddr &&
						   ifa->ifa_broadaddr->sa_family == AF_INET) {
						struct sockaddr_in *bsin = (struct sockaddr_in *)ifa->ifa_broadaddr;
						inet_ntop(AF_INET, &bsin->sin_addr, out_bcast, (socklen_t)bcast_sz);
					} else {
						copy_str(out_bcast, bcast_sz, "255.255.255.255");
					}
				}
				freeifaddrs(ifap);
				return 1;
			}
		}
		freeifaddrs(ifap);
	}

	if (is_ip) {
		if (out_ip && ip_sz > 0) copy_str(out_ip, ip_sz, spec);
		if (out_bcast && bcast_sz > 0) {
			copy_str(out_bcast, bcast_sz,
				 (ntohl(addr_in.s_addr) == INADDR_LOOPBACK) ? "127.255.255.255" : "255.255.255.255");
		}
		return 1;
	}
	return -1;
}
