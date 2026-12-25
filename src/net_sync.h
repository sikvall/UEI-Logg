/**
 * @file net_sync.h
 * @brief Multi-op LAN-synkronisering (P2P-mesh över UDP-discovery + TCP/IP) för UEI-Logg.
 *
 * ============================================================================
 * UEI-LOGG P2P LAN-SYNKPROTOKOLL — SPECIFIKATION (PROTOKOLLVERSION 1)
 * ============================================================================
 *
 * 1. ÖVERSIKT & PORTAR
 *    - Protokollversion: NET_SYNC_PROTO_VERSION = 1 (frikopplad från APP_VERSION).
 *    - UDP-discoveryport (default): 17373 (SO_REUSEADDR + SO_REUSEPORT).
 *    - TCP-lyssnarport (default):   basport + 1 (17374), eller automatiskt vald
 *      ledig port (bind på port 0) om 17374 är upptagen (t.ex. flera instanser
 *      på samma dator). Den faktiska TCP-porten annonseras alltid i UDP-beacon.
 *    - Max anslutna peers: NET_SYNC_MAX_PEERS (32).
 *
 * 2. UPPTÄCKT (UDP, ren ASCII, max 512 byte)
 *    - Varje nod sänder UEILOGG_BEACON var 30:e sekund till 255.255.255.255
 *      samt till varje aktivt IPv4-gränssnitts broadcast-adress (getifaddrs).
 *    - Vid uppstart sänds UEILOGG_DISCOVER direkt (samt efter +2 s och +5 s);
 *      mottagande noder svarar omedelbart med sin UEILOGG_BEACON.
 *    - Format (mellanslagsseparerade NYCKEL=VÄRDE):
 *        UEILOGG_BEACON V=1 APP=<ver> NODE=<16hex> PRIO=<0|1> CALL=<station>
 *                       LOG=<db_stam> TCP=<port> COUNT=<qso_cnt> AUTH=<0|1>
 *        UEILOGG_DISCOVER V=1 NODE=<16hex> CALL=<station> LOG=<db_stam>
 *    - Matchning: Egna paket (NODE == my_node_id) ignoreras. En peer matchar
 *      om LOG (databasens filnamnsstam) stämmer överens samt om eventuell
 *      delad PIN (HMAC-SHA256) matchar (oberoende av lokal huvudsignal CALL).
 *    - Deterministisk TCP-uppkoppling: För att undvika dubbla TCP-sessioner
 *      initierar alltid noden med lägst NODE (strcmp < 0) utgående TCP-anslutning.
 *      Uppstår ändå krock stängs dubbletten deterministiskt.
 *
 * 3. TCP-PROTOKOLL (radbaserat UTF-8, '\n'-terminerat, TAB-separerade NYCKEL=VÄRDE)
 *    - Escaping i värden: '\\' -> "\\\\", '\t' -> "\\t", '\n' -> "\\n", '\r' -> "\\r".
 *    - Framåt-/bakåtkompatibilitet (fryst inom PROTO=1):
 *      * Okända NYCKEL=VÄRDE-fält ignoreras tyst.
 *      * Utelämnade valfria fält får deterministiska standardvärden.
 *      * Okända icke-kritiska meddelandetyper ignoreras utan nedkoppling.
 *    - Meddelandetyper (v1):
 *      * HELLO        PROTO=1 APP=<ver> CAPS=<csv> NODE=<id> PRIO=<0|1> CALL=<st>
 *                     OP=<op> LOG=<log> CONTEST=<id> BAND=<band> FREQ=<freq>
 *                     AUTH=<hmac_hex>
 *      * HELLO_ACK    OK=<1|0> PROTO=1 APP=<ver> CAPS=<csv> NODE=<id> PRIO=<0|1>
 *                     OP=<op> CONTEST=<id> BAND=<band> FREQ=<freq>
 *                     [ERR=PROTO_MISMATCH|AUTH_FAIL|LOG_MISMATCH] [PEER_PROTO=<n>]
 *                     [PEER_APP=<ver>]
 *      * SYNC_INV     ITEMS=<uuid:rev,uuid:rev,...>   (kan sändas i flera rader)
 *      * SYNC_INV_END (avslutar inventering)
 *      * SYNC_GET     UUIDS=<uuid,uuid,...>
 *      * QSO_UPSERT   UUID=<32hex> REV=<int> DEL=<0|1> UPD=<epoch_ms> ORIGIN=<id>
 *                     CALL=<c> NAME=<n> DATE=<YYYY-MM-DD> TIME=<HH:MM> GRID=<g>
 *                     FREQ=<f> BAND=<b> MODE=<m> RSTS=<rs> RSTR=<rr> QTH=<q>
 *                     DXCC=<d> COMM=<cm> DIST=<km> HANDLED=<0|1> COLOR=<0..3>
 *                     QRZ=<logid> STX=<stx> SRX=<srx> CQZ=<c> ITUZ=<i>
 *                     CONTEST=<cid> OP=<op>
 *      * QSO_DELETE   UUID=<32hex> REV=<int> UPD=<epoch_ms> ORIGIN=<id>
 *      * SYNC_DONE
 *      * SERIAL_REQ   REQID=<int> BAND=<band> UUID=<pending_uuid>
 *      * SERIAL_GRANT REQID=<int> STX=<int>
 *      * PEER_STATUS  OP=<op> BAND=<band> FREQ=<freq> CONTEST=<cid>
 *                     [SHOW_CL=<0|1>]
 *      * PING         TS=<ms>
 *      * PONG         TS=<ms>
 *      * CLUSTER_STATE  UP=<0|1> [HOST=<host>] [PORT=<port>]
 *      * CLUSTER_SPOT   CALL=<c> FREQ=<kHz> SPOTTER=<s> COMM=<c> TIME=<t> [BAND=<b>]
 *      * CLUSTER_RESET
 *      * CLUSTER_DX     FREQ=<kHz> CALL=<c> COMM=<c> OP=<op>
 *      * CLUSTER_DX_NAK ERR=OFFLINE
 *      * LOCAL_SPOT     CALL=<c> FREQ=<kHz> SPOTTER=<s> COMM=<c> TIME=<t> [BAND=<b>] TS=<epoch>
 *    - CLUSTER_* hör till PROTO=1 och skickas bara till peers med cap cluster_share.
 *      Äldre noder ignorerar verben. CAPS jämförs inte vid handskakningen.
 *    - LOCAL_SPOT hör till PROTO=1 och skickas till alla handskakade grannar.
 *      Spotten går aldrig till ett DX-kluster. Äldre noder ignorerar verbet.
 *
 * 4. KONFLIKTUPPLÖSNING & ANTI-ENTROPY
 *    - Varje QSO identifieras globalt av sync_uuid (32 hex UUIDv4).
 *    - Vid krock vinner högsta sync_rev; vid lika sync_rev vinner högst
 *      sync_updated_ms; vid lika tidsstämpel vinner lexikografiskt lägst sync_origin.
 *    - Raderingar sprids som tombstones (DEL=1 / QSO_DELETE) så raderade QSO:n
 *      inte återuppstår när en offline-nod återansluter.
 *
 * 5. AUTOMATISK LÖPNUMMER-KOORDINATOR & FAILOVER
 *    - Bland alla aktiva peers + egen nod väljs koordinatorn deterministiskt:
 *      högst PRIO vinner; vid lika PRIO vinner lägst NODE (strcmp < 0).
 *    - Keepalive PING/PONG var 5:e sekund; timeout ~12 s tar bort död nod ur
 *      aktiva peers, varpå samtliga kvarvarande noder direkt väljer samma nya
 *      koordinator (som initierar sin räknare från max(kända STX) + 1).
 *
 * 6. INKOMPATIBEL PROTOKOLLVERSION
 *    - Om en peer annonserar V != NET_SYNC_PROTO_VERSION eller svarar
 *      ERR=PROTO_MISMATCH registreras den i en blocklista (rensas först vid
 *      omstart/omkonfigurering), inga fler anslutningsförsök görs mot den, och
 *      en tydlig varning visas för användaren.
 */

#ifndef NET_SYNC_H
#define NET_SYNC_H

#include "qsolog.h"
#include "dxcluster.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Fryst protokollversion (frikopplad från APP_VERSION). */
#define NET_SYNC_PROTO_VERSION   1
#define NET_SYNC_DEFAULT_PORT    17373
#define NET_SYNC_MAX_PEERS       32
#define NET_SYNC_MAX_INCOMPAT    32
#define NET_SYNC_CAPS_V1         "peer_status,serial_coord,cluster_share,local_spot"

/**
 * @brief Tolkad UDP-beacon från en peer på LAN.
 */
typedef struct {
	int  proto_version;
	char app_version[32];
	char node_id[24];
	int  prio;
	char call[32];
	char log_name[64];
	int  tcp_port;
	int  qso_count;
	int  auth_required;
} NetSyncBeacon;

/**
 * @brief Tolkad HELLO / HELLO_ACK handskakning.
 */
typedef struct {
	int  ok;
	int  proto_version;
	char app_version[32];
	char caps[128];
	char node_id[24];
	int  prio;
	char call[32];
	char op_call[32];
	char log_name[64];
	char contest_id[64];
	char band[16];
	char freq[32];
	char auth_hex[72];
	char err_code[32];
	int  peer_proto;
	char peer_app[32];
} NetSyncHello;

/**
 * @brief Ögonblicksbild av en ansluten peer (för topplist och nätverksstatusmodal).
 */
typedef struct {
	char node_id[24];
	char ip[64];
	int  tcp_port;
	int  prio;
	char app_version[32];
	char op_call[32];
	char band[16];
	char freq[32];
	char contest_id[64];
	int  is_coordinator;
	int  synced;
} NetSyncPeerInfo;

/**
 * @brief Ögonblicksbild av lokal nätverkssynkstatus.
 */
typedef struct {
	int  running;
	char node_id[24];
	int  prio;
	int  udp_port;
	int  tcp_port;
	char bind_addr[64];
	int  peer_count;
	int  is_coordinator;
	char coordinator_node[24];
	int  incompat_count;
	char last_warning[256];
	NetSyncPeerInfo peers[NET_SYNC_MAX_PEERS];
} NetSyncStatus;

/**
 * @brief Inkommande händelse från bakgrundstråden till huvudtråden.
 */
typedef enum {
	NET_EVT_QSO_UPSERT = 1,
	NET_EVT_QSO_DELETE = 2,
	NET_EVT_WARNING    = 3,
	NET_EVT_CLUSTER_SPOT = 4,
	NET_EVT_CLUSTER_RESET = 5,
	NET_EVT_CLUSTER_STATE = 6,
	NET_EVT_CLUSTER_DX = 7,
	NET_EVT_CLUSTER_DX_NAK = 8,
	NET_EVT_CLUSTER_PEER = 9,
	NET_EVT_LOCAL_SPOT = 10,
	NET_EVT_LOCAL_PEER = 11
} NetSyncEventKind;

typedef struct {
	NetSyncEventKind kind;
	QSO  qso;
	char warning[256];
	DxSpot spot;
	int  cl_up;
	char cl_host[64];
	int  cl_port;
	char cl_err[32];
	char peer_node[24];
} NetSyncEvent;

/** Opak nodinstans (möjliggör multi-nod loopback-tester i samma process). */
typedef struct NetSyncNode NetSyncNode;

/**
 * @brief Startparametrar för en NetSyncNode.
 */
typedef struct {
	char db_path[PATH_MAX];  /**< Sökväg till lokal SQLite-databas (för RO-läsning i bakgrundstråd) */
	char call[32];           /**< Stationssignal (CALL) */
	char op_call[32];        /**< Aktiv operatörssignal (OP) */
	char log_name[64];       /**< Databasens filnamnsstam (t.ex. "qsolog") */
	char contest_id[64];     /**< Aktivt Contest-ID (eller tom) */
	char band[16];           /**< Aktivt band */
	char freq[32];           /**< Aktiv frekvens */
	char node_id[24];        /**< Stabilt 16-hex nod-ID (om tomt genereras ett) */
	int  prio;               /**< Koordinatorprioritet (0=normal, 1=föredragen) */
	int  udp_port;           /**< UDP-discoveryport (default 17373; 0 = inaktivera UDP) */
	int  tcp_port;           /**< Önskad TCP-port (0 = udp_port+1 / auto) */
	char bind_addr[64];      /**< Lokal NIC (t.ex. "eth0", "lo") eller IPv4 (tomt = alla) */
	int  loopback_only;      /**< 1 = skicka UDP-beacons till 127.0.0.1 (för automatiserade tester) */
	char peers[256];         /**< Valfri kommaseparerad lista host[:port] */
	char pin[64];            /**< Valfri delad PIN för HMAC-autentisering */
	int  initial_max_stx;    /**< Högsta kända STX i loggen vid uppstart */
} NetSyncStartParams;

/* ========================================================================= */
/* Protokollkärna (ren C11, inga sockets — direkt testbar)                   */
/* ========================================================================= */

/** @brief Extraherar filnamnsstam (utan katalog och .sq3) ur en databassökväg. */
void net_sync_extract_log_stem(const char *db_path, char *out, size_t out_sz);

/**
 * @brief Löser upp lokal bind-specifikation (tomt/"0.0.0.0"/"*", IPv4-adress eller NIC-namn t.ex. "eth0"/"lo")
 * till IPv4-adress samt tillhörande riktad broadcast-adress via getifaddrs().
 * @return 0 om alla gränssnitt (0.0.0.0), 1 om specifik NIC/IP löstes upp, -1 om okänd/ogiltig.
 */
int net_sync_resolve_bind_addr(const char *bind_spec, char *out_ip, size_t ip_sz,
			       char *out_bcast, size_t bcast_sz);

/** @brief Avkodar escape-sekvenser (\t, \n, \r, \\) tillbaka till UTF-8. */
void net_sync_unescape_val(const char *src, char *dst, size_t dst_sz);

/** @brief Lägger till \tNYCKEL=värde (escapad) i en protokollrad. @return 0 eller -1. */
int net_sync_append_kv(char *buf, size_t buf_sz, size_t *off, const char *key, const char *val);
/** @brief Lägger till \tNYCKEL=<heltal> i en protokollrad. @return 0 eller -1. */
int net_sync_append_kv_int(char *buf, size_t buf_sz, size_t *off, const char *key, int val);

/** @brief Beräknar HMAC-SHA256 (64 lowercase hex-tecken) för PIN-autentisering. */
void net_sync_hmac_sha256_hex(const char *key, const char *msg, char out_hex[65]);

/** @brief Formaterar en UEILOGG_BEACON UDP-rad. @return Skrivna bytes eller -1. */
int net_sync_format_beacon(const NetSyncBeacon *b, char *out, size_t out_sz);

/** @brief Tolkar en UEILOGG_BEACON UDP-rad (ignorerar okända nycklar tyst). @return 1 vid giltig beacon, 0 annars. */
int net_sync_parse_beacon(const char *line, NetSyncBeacon *out);

/** @brief Formaterar en UEILOGG_DISCOVER UDP-rad. @return Skrivna bytes eller -1. */
int net_sync_format_discover(int proto_ver, const char *node_id, const char *call,
			     const char *log_name, char *out, size_t out_sz);

/** @brief Tolkar en UEILOGG_DISCOVER UDP-rad. @return 1 vid giltig discover, 0 annars. */
int net_sync_parse_discover(const char *line, int *proto_ver, char *node_id, size_t node_sz,
			    char *call, size_t call_sz, char *log_name, size_t log_sz);

/** @brief Formaterar en HELLO-rad (\n-terminerad). @return Skrivna bytes eller -1. */
int net_sync_format_hello(const NetSyncHello *h, char *out, size_t out_sz);

/** @brief Formaterar en HELLO_ACK-rad (\n-terminerad). @return Skrivna bytes eller -1. */
int net_sync_format_hello_ack(const NetSyncHello *h, char *out, size_t out_sz);

/** @brief Tolkar en HELLO eller HELLO_ACK-rad. @return 1 om giltig, 0 annars. */
int net_sync_parse_hello(const char *line, int *is_ack_out, NetSyncHello *out);

/** @brief Formaterar en QSO_UPSERT-rad (\n-terminerad). @return Skrivna bytes eller -1. */
int net_sync_format_qso_upsert(const QSO *q, char *out, size_t out_sz);

/** @brief Tolkar en QSO_UPSERT-rad. @return 1 om giltig, 0 annars. */
int net_sync_parse_qso_upsert(const char *line, QSO *out);

/** @brief Formaterar en QSO_DELETE-rad (\n-terminerad). @return Skrivna bytes eller -1. */
int net_sync_format_qso_delete(const char *uuid, int rev, int64_t updated_ms,
			       const char *origin, char *out, size_t out_sz);

/** @brief Tolkar en QSO_DELETE-rad. @return 1 om giltig, 0 annars. */
int net_sync_parse_qso_delete(const char *line, char *uuid, size_t uuid_sz,
			      int *rev, int64_t *updated_ms, char *origin, size_t origin_sz);

/** @brief Formaterar SERIAL_REQ-rad. */
int net_sync_format_serial_req(int req_id, const char *band, const char *uuid, char *out, size_t out_sz);

/** @brief Tolkar SERIAL_REQ-rad. @return 1 om giltig, 0 annars. */
int net_sync_parse_serial_req(const char *line, int *req_id, char *band, size_t band_sz,
			      char *uuid, size_t uuid_sz);

/** @brief Formaterar SERIAL_GRANT-rad. */
int net_sync_format_serial_grant(int req_id, int stx_nr, char *out, size_t out_sz);

/** @brief Tolkar SERIAL_GRANT-rad. @return 1 om giltig, 0 annars. */
int net_sync_parse_serial_grant(const char *line, int *req_id, int *stx_nr);

/** @brief 1 om caps-listan innehåller namnet som eget kommaseparerat token. */
int net_sync_caps_has(const char *caps, const char *name);

/** @brief Formaterar CLUSTER_STATE. @return Skrivna bytes eller -1. */
int net_sync_format_cluster_state(int up, const char *host, int port, char *out, size_t out_sz);
/** @brief Tolkar CLUSTER_STATE. @return 1 om giltig, 0 annars. */
int net_sync_parse_cluster_state(const char *line, int *up, char *host, size_t host_sz, int *port);

/** @brief Formaterar CLUSTER_SPOT. @return Skrivna bytes eller -1. */
int net_sync_format_cluster_spot(const DxSpot *spot, char *out, size_t out_sz);
/** @brief Tolkar CLUSTER_SPOT. @return 1 om giltig, 0 annars. */
int net_sync_parse_cluster_spot(const char *line, DxSpot *spot);

/** @brief 1 om raden är CLUSTER_RESET. */
int net_sync_parse_cluster_reset(const char *line);

/** @brief Formaterar CLUSTER_DX. @return Skrivna bytes eller -1. */
int net_sync_format_cluster_dx(double freq_khz, const char *call, const char *comment,
			       const char *op, char *out, size_t out_sz);
/** @brief Tolkar CLUSTER_DX. @return 1 om giltig, 0 annars. */
int net_sync_parse_cluster_dx(const char *line, double *freq_khz, char *call, size_t call_sz,
			      char *comment, size_t comment_sz, char *op, size_t op_sz);

/** @brief Formaterar CLUSTER_DX_NAK. @return Skrivna bytes eller -1. */
int net_sync_format_cluster_dx_nak(const char *err, char *out, size_t out_sz);
/** @brief Tolkar CLUSTER_DX_NAK. @return 1 om giltig, 0 annars. */
int net_sync_parse_cluster_dx_nak(const char *line, char *err, size_t err_sz);

/** @brief Formaterar LOCAL_SPOT. @return Skrivna bytes eller -1. */
int net_sync_format_local_spot(const DxSpot *spot, char *out, size_t out_sz);
/** @brief Tolkar LOCAL_SPOT. @return 1 om giltig, 0 annars. */
int net_sync_parse_local_spot(const char *line, DxSpot *spot);

/* ========================================================================= */
/* Multi-instans P2P-nod API (för app + 3-nods loopback-tester)              */
/* ========================================================================= */

/** @brief Skapar och startar en fristående P2P-synknod med egen poll()-bakgrundstråd. */
NetSyncNode *net_sync_node_start(const NetSyncStartParams *params);

/** @brief Signalerar en nod att stänga ned (icke-blockerande). */
void net_sync_node_signal_stop(NetSyncNode *node);

/** @brief Stoppar bakgrundstråden, stänger sockets och frigör noden. */
void net_sync_node_stop(NetSyncNode *node);

/** @brief Publicerar ett lokalt nytt eller uppdaterat QSO till alla anslutna peers. */
void net_sync_node_broadcast_upsert(NetSyncNode *node, const QSO *qso);

/** @brief Publicerar en lokal radering (tombstone) till alla anslutna peers. */
void net_sync_node_broadcast_delete(NetSyncNode *node, const char *sync_uuid,
				    int sync_rev, int64_t updated_ms, const char *origin);

/**
 * @brief Uppdaterar nodens annonserade operatör/band/frekvens/contest.
 * Skickar PEER_STATUS bara när minst ett angivet fält faktiskt ändrats.
 * NULL-argument lämnar motsvarande fält orört.
 */
void net_sync_node_update_local_status(NetSyncNode *node, const char *op_call,
				       const char *band, const char *freq, const char *contest_id);

/** @brief Informerar nodens koordinator om ett observerat högsta STX-nummer. */
void net_sync_node_note_stx(NetSyncNode *node, int stx_nr);

/**
 * @brief Begär nästa centrala tävlingslöpnummer (STX) från aktiv koordinator.
 * Om denna nod själv är koordinator tilldelas numret atomärt lokalt.
 * @param timeout_ms Maximal väntetid i ms (t.ex. 500 ms).
 * @return Tilldelat STX (>= 1), eller -1 vid timeout/fel.
 */
int net_sync_node_request_serial(NetSyncNode *node, const char *band,
				 const char *pending_uuid, int timeout_ms);

/** @brief Returnerar nästa kända lediga löpnummer (max(max_stx + 1, next_serial)) i klustret, eller 0 om ej aktiv. */
int net_sync_node_get_next_serial(NetSyncNode *node);

/** @brief Släpper ett tidigare bokat men ej loggat löpnummer (STX) så det kan återanvändas direkt. */
void net_sync_node_release_serial(NetSyncNode *node, int stx_nr);

/** @brief Hämtar nästa inkommande händelse från kön (icke-blockerande). @return 1 om händelse hämtades, 0 om tom. */
int net_sync_node_pop_event(NetSyncNode *node, NetSyncEvent *out);

/** @brief Returnerar en trådsäker ögonblicksbild av nodens status och anslutna peers. */
void net_sync_node_get_status(NetSyncNode *node, NetSyncStatus *out);

/** @brief Begär omedelbar forcerad fullsynk av samtliga QSO (inkl. gamla poster) mot alla anslutna peers. */
void net_sync_node_force_full_sync(NetSyncNode *node);

/** @brief Returnerar monotont ökande generationsräknare som ökar vid ny händelse eller peer-ändring. */
unsigned int net_sync_node_get_generation(NetSyncNode *node);

/* ========================================================================= */
/* Globala bekvämlighetswrappers för UEI-Logg (src/main.c / src/tui.c)       */
/* ========================================================================= */

/** @brief Initierar det globala LAN-synklagret (anropas en gång vid programstart). */
void net_sync_init(void);

/**
 * @brief Startar (eller startar om) den globala P2P LAN-synknoden utifrån stationsinställningarna.
 * @param st Stationsinställningar (innehåller net_sync-konfiguration och aktiv operatör).
 * @param db_path Sökväg till aktiv SQLite-databas (för RO-läsning i bakgrundstråden).
 * @param contest_id Aktivt tävlings-ID (eller tom sträng i DX-läge).
 * @param band Aktuellt amatörband.
 * @param freq Aktuell frekvens i MHz.
 * @param initial_max_stx Högsta kända numeriska STX i loggen vid uppstart.
 * @return 0 vid framgång (eller om LAN-synk är avstängd), -1 vid fel.
 */
int  net_sync_start(const StationSettings *st, const char *db_path,
		    const char *contest_id, const char *band, const char *freq,
		    int initial_max_stx);

/** @brief Signalerar den globala bakgrundstråden att stänga ned (icke-blockerande). */
void net_sync_signal_stop(void);

/** @brief Stoppar den globala LAN-synknoden och frigör alla nätverksresurser. */
void net_sync_stop(void);

/** @brief Returnerar 1 om global LAN-synk är igång, annars 0. */
int  net_sync_is_running(void);

/** @brief Skickar ett lokalt nytt eller uppdaterat QSO (inkl. hanterad/färg) till alla anslutna peers. */
void net_sync_broadcast_upsert(const QSO *qso);

/** @brief Skickar en lokal radering (tombstone) till alla anslutna peers. */
void net_sync_broadcast_delete(const char *sync_uuid, int sync_rev, int64_t updated_ms, const char *origin);

/**
 * @brief Uppdaterar och sprider lokal operatörssignal, band, frekvens och tävlings-ID.
 * Identiska värden skickas inte igen.
 */
void net_sync_update_local_status(const char *op_call, const char *band,
				  const char *freq, const char *contest_id);

/** @brief Triggar omedelbar forcerad fullsynk av samtliga QSO mot alla anslutna peers. */
void net_sync_force_full_sync(void);

/** @brief Begär nästa centrala tävlingslöpnummer (STX) från aktiv koordinator. @return STX (>=1) eller -1. */
int  net_sync_request_serial(const char *band, const char *pending_uuid, int timeout_ms);

/** @brief Returnerar nästa kända lediga löpnummer (STX) i LAN-klustret, eller 0 om LAN-synk ej är aktiv. */
int  net_sync_get_next_serial(void);

/** @brief Släpper ett tidigare bokat men ej loggat löpnummer (STX) så att alla klienter återgår till rätt NR. */
void net_sync_release_serial(int stx_nr);

/** @brief Hämtar nästa inkommande nätverkshändelse för behandling i huvudtråden. @return 1 om händelse fanns, annars 0. */
int  net_sync_pop_event(NetSyncEvent *out);

/** @brief Hämtar trådsäker ögonblicksbild av lokal nodstatus och anslutna peers. */
void net_sync_get_status(NetSyncStatus *out);

/** @brief Returnerar monotont ökande generationsräknare för gränssnittsomritning. */
unsigned int net_sync_get_generation(void);

/** @brief Annonserar om den lokala klusterpanelen är på (PEER_STATUS SHOW_CL). */
void net_sync_set_show_cluster(int on);

/** @brief 1 om sittande koordinator annonserar cluster_share. Egen nod räknas som ja. */
int net_sync_coordinator_has_cluster_share(void);

/** @brief Antal handskakade grannar med cluster_share och SHOW_CL=1. */
int net_sync_cluster_peers_want(void);

/** @brief Skickar CLUSTER_STATE till grannar med cluster_share. */
void net_sync_cluster_state(int up, const char *host, int port);

/** @brief Skickar en CLUSTER_SPOT till grannar med cluster_share. */
void net_sync_cluster_spot(const DxSpot *spot);

/**
 * @brief CLUSTER_RESET följt av spots till en granne, eller till alla med cap om only_node är NULL.
 */
void net_sync_cluster_replay(const DxSpot *spots, int count, const char *only_node);

/** @brief Ber koordinatorn skicka en dx-spot (CLUSTER_DX). */
void net_sync_cluster_dx(double freq_khz, const char *call, const char *comment, const char *op);

/** @brief CLUSTER_DX_NAK till en bestämd granne. */
void net_sync_cluster_dx_nak(const char *node_id, const char *err);

/** @brief Skickar en LOCAL_SPOT till alla handskakade grannar. */
void net_sync_local_spot(const DxSpot *spot);

/**
 * @brief Återspelar lokala spots till en granne, eller till alla om only_node är NULL.
 */
void net_sync_local_replay(const DxSpot *spots, int count, const char *only_node);

#ifdef __cplusplus
}
#endif

#endif /* NET_SYNC_H */
