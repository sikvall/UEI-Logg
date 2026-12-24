/**
 * @file net_sync_internal.h
 * @brief Interna meshtyper och hjälpfunktioner för LAN-synken. Ej publikt API.
 *
 * NetSyncNode är opak i net_sync.h. Definitionen delas av tråden, peer-lagret,
 * koordinatorn och radtolken.
 */

#ifndef NET_SYNC_INTERNAL_H
#define NET_SYNC_INTERNAL_H

#include "net_sync.h"

#include <pthread.h>
#include <sqlite3.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define PEER_IN_BUF_SZ        32768
#define BEACON_INTERVAL_MS    30000LL
#define PING_INTERVAL_MS      5000LL
#define PEER_TIMEOUT_MS       12000LL
#define CONNECT_RETRY_MS      4000LL

/* ========================================================================= */
/* Meshtyper                                                                  */
/* ========================================================================= */

typedef struct {
	char node_id[24];
	char *line;
} ClusterTx;

typedef struct {
	int   fd;
	char  ip[64];
	int   tcp_port;
	int   outbound;
	int   connecting;
	int   handshake_done;
	int   synced;
	int   force_full_sync;
	char  node_id[24];
	int   prio;
	char  app_version[32];
	char  op_call[32];
	char  band[16];
	char  freq[32];
	char  contest_id[64];
	char  caps[128];
	int   show_cluster;
	int64_t last_rx_ms;
	int64_t last_ping_ms;
	int64_t connected_ms;

	char  in_buf[PEER_IN_BUF_SZ];
	size_t in_len;

	char  *out_buf;
	size_t out_len;
	size_t out_cap;

	char  (*need_uuids)[36];
	size_t need_cnt;
	size_t need_cap;
} PeerConn;

typedef struct {
	char  ip[64];
	int   tcp_port;
	char  node_id[24];
	int64_t last_attempt_ms;
} DialTarget;

typedef struct {
	char  node_id[24];
	char  ip[64];
	int   proto_ver;
	char  app_ver[32];
} IncompatPeer;

typedef enum {
	NET_WARN_NONE = 0,
	NET_WARN_LOG_BEACON,
	NET_WARN_PIN_PEER_MISSING,
	NET_WARN_PIN_LOCAL_EMPTY,
	NET_WARN_PIN_MISMATCH,
	NET_WARN_LOG_OUT,
	NET_WARN_LOG_OUT_DIFF,
	NET_WARN_OTHER_CONTEST,
	NET_WARN_LOG_IN,
	NET_WARN_PIN_IN_PEER_MISSING,
	NET_WARN_PIN_IN_MISMATCH,
	NET_WARN_PIN_IN_LOCAL_EMPTY,
	NET_WARN_NO_CLUSTER_SHARE,
	NET_WARN_CONNECT_ERR,
	NET_WARN_BIND_RESOLVE,
	NET_WARN_BIND_UNAVAIL,
	NET_WARN_UDP_BIND,
	NET_WARN_INCOMPAT_PEER,
	NET_WARN_RESOLVE_HOST,
	NET_WARN_CONNECT_FAIL
} NetSyncWarnKind;

typedef struct {
	NetSyncWarnKind kind;
	char s1[64];
	char s2[64];
	char s3[64];
	int  i1;
	int  i2;
} NetSyncWarnRecord;

struct NetSyncNode {
	NetSyncStartParams cfg;
	int udp_fd;
	int udp_tx_fd;
	int tcp_listen_fd;
	int tcp_port_actual;
	char bind_ip[64];
	char bind_bcast[64];
	int  has_specific_bind;
	int wakeup_pipe[2];

	pthread_t thread;
	int       thread_started;
	_Atomic int running;
	_Atomic unsigned int gen;

	pthread_mutex_t mu;
	pthread_cond_t  serial_cv;

	PeerConn peers[NET_SYNC_MAX_PEERS];
	int      peer_count;

	DialTarget dial_targets[NET_SYNC_MAX_PEERS];
	int        dial_count;

	IncompatPeer incompat[NET_SYNC_MAX_INCOMPAT];
	int          incompat_count;
	NetSyncWarnRecord last_warn;
	int64_t      last_beacon_warn_ms;

	/* Lokal status (kan uppdateras från huvudtråden) */
	char local_op[32];
	char local_band[16];
	char local_freq[32];
	char local_contest[64];
	int  local_show_cluster; /* -1 tills första annons, sedan 0 eller 1 */

	/* CLUSTER_* till peers med cap (node_id tomt = alla sådana) */
	ClusterTx *cl_tx;
	size_t     cl_cnt;
	size_t     cl_cap;

	/* Koordinator & löpnummer */
	int  is_coordinator;
	char coordinator_node[24];
	int  logged_max_stx;
	int  max_stx;
	int  next_serial;
	int  released_stx[16];
	int  released_cnt;

	/* Pågående synkron SERIAL_REQ från huvudtråden */
	int  serial_req_seq;
	int  serial_pending_id;
	int  serial_grant_id;
	int  serial_grant_val;
	int  serial_req_failed;

	/* Utgående broadcast-kö (från huvudtråd -> poll-tråd) */
	char  **tx_lines;
	size_t  tx_cnt;
	size_t  tx_cap;

	/* Inkommande händelsekö (från poll-tråd -> huvudtråd) */
	NetSyncEvent *evt_q;
	size_t        evt_head;
	size_t        evt_cnt;
	size_t        evt_cap;

	/* Direktkö för SERIAL_REQ-rad till aktiv koordinator */
	char serial_tx_line[192];
	int  serial_tx_pending;

	/* Begäran om forcerad fullsynk mot alla anslutna peers */
	int  force_resync_pending;
};

/* ========================================================================= */
/* Tid och händelsekö (net_sync.c)                                            */
/* ========================================================================= */

int64_t mono_now_ms(void);
void push_event_locked(NetSyncNode *node, const NetSyncEvent *ev);
void net_sync_format_warning(const NetSyncWarnRecord *rec, char *out, size_t out_sz);
void set_warning_rec_locked(NetSyncNode *node, const NetSyncWarnRecord *rec, int push_evt);
void clear_warning_locked(NetSyncNode *node);

/* ========================================================================= */
/* Peer, kö, UDP och uppringning (net_sync_peer.c)                            */
/* ========================================================================= */

void set_nonblock(int fd);
void peer_queue_bytes(PeerConn *p, const char *data, size_t len);
void peer_queue_str(PeerConn *p, const char *s);
void peer_close_cleanup(PeerConn *p);
int is_incompat_locked(const NetSyncNode *node, const char *node_id, const char *ip);
void mark_incompat_locked(NetSyncNode *node, const char *node_id, const char *ip,
				 int peer_proto, const char *peer_app);
void send_hello_to_peer_locked(NetSyncNode *node, PeerConn *p, int is_ack, int ok, const char *err_code, int peer_proto, const char *peer_app);
void send_sync_inv_to_peer(PeerConn *p, sqlite3 *ro_db);
void peer_add_need_uuid(PeerConn *p, const char *uuid);
void peer_flush_sync_get(PeerConn *p);
void send_beacon(NetSyncNode *node, sqlite3 *ro_db, const char *direct_ip);
void send_discover(NetSyncNode *node);
int has_peer_node_locked(const NetSyncNode *node, const char *peer_node_id, int skip_idx);
int has_peer_endpoint_locked(const NetSyncNode *node, const char *ip, int port);
int is_local_host_ip(const NetSyncNode *node, const char *ip);
int is_own_listener_endpoint(const NetSyncNode *node, const char *ip, int tcp_port);
int peer_socket_is_dead(int fd);
void retire_duplicate_peer_slot_locked(PeerConn *old);
void bind_dial_target_node_id_locked(NetSyncNode *node, const PeerConn *p, const char *peer_node_id);
int resolve_duplicate_peer_locked(NetSyncNode *node, int p_idx, const char *peer_node_id);
void initiate_tcp_connect_locked(NetSyncNode *node, const char *ip, int tcp_port, const char *known_node_id);
void record_dial_target_locked(NetSyncNode *node, const char *ip, int tcp_port, const char *node_id);
void remove_peer_locked(NetSyncNode *node, int idx, sqlite3 *ro_db);
void parse_manual_peers_locked(NetSyncNode *node);

/* ========================================================================= */
/* Koordinator och STX (net_sync_coord.c)                                     */
/* ========================================================================= */

int extract_stx_int(const char *stx);
int ro_db_max_stx(sqlite3 *ro_db);
void recompute_coordinator_locked(NetSyncNode *node, sqlite3 *ro_db);
void coord_remove_released_locked(NetSyncNode *node, int stx_nr);
int coord_alloc_serial_locked(NetSyncNode *node);
int coord_next_display_serial_locked(const NetSyncNode *node);
int coord_release_serial_locked(NetSyncNode *node, int stx_nr);
void broadcast_serial_sync_locked(NetSyncNode *node, int next_nr);

/* ========================================================================= */
/* Inkommande TCP-rad (net_sync_handlers.c)                                   */
/* ========================================================================= */

void handle_peer_line_locked(NetSyncNode *node, int p_idx, const char *line, sqlite3 *ro_db, int *drop_peer);

#endif /* NET_SYNC_INTERNAL_H */
