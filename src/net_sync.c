/**
 * @file net_sync.c
 * @brief Implementation av Multi-op LAN-synkronisering (P2P-mesh över UDP + TCP/IP) för UEI-Logg.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net_sync.h"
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

#define PEER_IN_BUF_SZ        32768
#define BEACON_INTERVAL_MS    30000LL
#define PING_INTERVAL_MS      5000LL
#define PEER_TIMEOUT_MS       12000LL
#define CONNECT_RETRY_MS      4000LL

/* ========================================================================= */
/* 1. Självständig SHA-256 & HMAC-SHA256 (ren C11, inga externa bibliotek)   */
/* ========================================================================= */

typedef struct {
	uint32_t state[8];
	uint64_t bitlen;
	uint8_t  data[64];
	size_t   datalen;
} Sha256Ctx;

static const uint32_t SHA256_K[64] = {
	0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
	0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
	0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
	0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
	0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
	0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
	0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
	0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

static inline uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32U - n)); }

static void sha256_transform(Sha256Ctx *ctx, const uint8_t data[64])
{
	uint32_t m[64];
	for (int i = 0, j = 0; i < 16; ++i, j += 4) {
		m[i] = ((uint32_t)data[j] << 24) | ((uint32_t)data[j + 1] << 16) |
		       ((uint32_t)data[j + 2] << 8) | ((uint32_t)data[j + 3]);
	}
	for (int i = 16; i < 64; ++i) {
		uint32_t s0 = rotr32(m[i - 15], 7) ^ rotr32(m[i - 15], 18) ^ (m[i - 15] >> 3);
		uint32_t s1 = rotr32(m[i - 2], 17) ^ rotr32(m[i - 2], 19) ^ (m[i - 2] >> 10);
		m[i] = m[i - 16] + s0 + m[i - 7] + s1;
	}
	uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
	uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
	for (int i = 0; i < 64; ++i) {
		uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		uint32_t ch = (e & f) ^ ((~e) & g);
		uint32_t t1 = h + S1 + ch + SHA256_K[i] + m[i];
		uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		uint32_t t2 = S0 + maj;
		h = g; g = f; f = e; e = d + t1;
		d = c; c = b; b = a; a = t1 + t2;
	}
	ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
	ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_init(Sha256Ctx *ctx)
{
	ctx->datalen = 0;
	ctx->bitlen = 0;
	ctx->state[0] = 0x6a09e667; ctx->state[1] = 0xbb67ae85;
	ctx->state[2] = 0x3c6ef372; ctx->state[3] = 0xa54ff53a;
	ctx->state[4] = 0x510e527f; ctx->state[5] = 0x9b05688c;
	ctx->state[6] = 0x1f83d9ab; ctx->state[7] = 0x5be0cd19;
}

static void sha256_update(Sha256Ctx *ctx, const uint8_t *data, size_t len)
{
	for (size_t i = 0; i < len; ++i) {
		ctx->data[ctx->datalen++] = data[i];
		if (ctx->datalen == 64) {
			sha256_transform(ctx, ctx->data);
			ctx->bitlen += 512;
			ctx->datalen = 0;
		}
	}
}

static void sha256_final(Sha256Ctx *ctx, uint8_t hash[32])
{
	size_t i = ctx->datalen;
	ctx->data[i++] = 0x80;
	if (i > 56) {
		while (i < 64) ctx->data[i++] = 0;
		sha256_transform(ctx, ctx->data);
		i = 0;
	}
	while (i < 56) ctx->data[i++] = 0;
	ctx->bitlen += (uint64_t)ctx->datalen * 8ULL;
	for (int j = 7; j >= 0; --j) {
		ctx->data[56 + (7 - j)] = (uint8_t)((ctx->bitlen >> (j * 8)) & 0xff);
	}
	sha256_transform(ctx, ctx->data);
	for (int j = 0; j < 8; ++j) {
		hash[j * 4 + 0] = (uint8_t)((ctx->state[j] >> 24) & 0xff);
		hash[j * 4 + 1] = (uint8_t)((ctx->state[j] >> 16) & 0xff);
		hash[j * 4 + 2] = (uint8_t)((ctx->state[j] >> 8) & 0xff);
		hash[j * 4 + 3] = (uint8_t)(ctx->state[j] & 0xff);
	}
}

void net_sync_hmac_sha256_hex(const char *key, const char *msg, char out_hex[65])
{
	static const char HEX[] = "0123456789abcdef";
	uint8_t kpad[64];
	memset(kpad, 0, sizeof(kpad));
	size_t klen = key ? strlen(key) : 0;
	if (klen > 64) {
		Sha256Ctx kctx;
		sha256_init(&kctx);
		sha256_update(&kctx, (const uint8_t *)key, klen);
		sha256_final(&kctx, kpad);
	} else if (klen > 0) {
		memcpy(kpad, key, klen);
	}

	uint8_t ipad[64], opad[64];
	for (int i = 0; i < 64; ++i) {
		ipad[i] = kpad[i] ^ 0x36;
		opad[i] = kpad[i] ^ 0x5c;
	}

	uint8_t inner[32], digest[32];
	Sha256Ctx ictx;
	sha256_init(&ictx);
	sha256_update(&ictx, ipad, 64);
	if (msg && msg[0]) sha256_update(&ictx, (const uint8_t *)msg, strlen(msg));
	sha256_final(&ictx, inner);

	Sha256Ctx octx;
	sha256_init(&octx);
	sha256_update(&octx, opad, 64);
	sha256_update(&octx, inner, 32);
	sha256_final(&octx, digest);

	for (int i = 0; i < 32; ++i) {
		out_hex[i * 2]     = HEX[(digest[i] >> 4) & 0x0f];
		out_hex[i * 2 + 1] = HEX[digest[i] & 0x0f];
	}
	out_hex[64] = '\0';
}

/* ========================================================================= */
/* 2. Protokollkärna: Escaping, formatterare & parser (PROTO=1)              */
/* ========================================================================= */

void net_sync_extract_log_stem(const char *db_path, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!db_path || db_path[0] == '\0') {
		copy_str(out, out_sz, "qsolog");
		return;
	}
	const char *base = strrchr(db_path, '/');
	base = base ? (base + 1) : db_path;
	copy_str(out, out_sz, base);
	size_t len = strlen(out);
	if (len > 4 && strcasecmp(out + len - 4, ".sq3") == 0) {
		out[len - 4] = '\0';
	} else if (len > 3 && strcasecmp(out + len - 3, ".db") == 0) {
		out[len - 3] = '\0';
	}
	/* Sanera mellanslag/tabbar så UDP-beacon alltid är ren token */
	for (char *p = out; *p; ++p) {
		if (isspace((unsigned char)*p)) *p = '_';
	}
	if (out[0] == '\0') copy_str(out, out_sz, "qsolog");
}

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

void net_sync_escape_val(const char *src, char *dst, size_t dst_sz)
{
	if (!dst || dst_sz == 0) return;
	size_t o = 0;
	if (src) {
		for (const char *p = src; *p && o + 2 < dst_sz; ++p) {
			if (*p == '\\') { dst[o++] = '\\'; dst[o++] = '\\'; }
			else if (*p == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
			else if (*p == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
			else if (*p == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
			else { dst[o++] = *p; }
		}
	}
	dst[o] = '\0';
}

void net_sync_unescape_val(const char *src, char *dst, size_t dst_sz)
{
	if (!dst || dst_sz == 0) return;
	size_t o = 0;
	if (src) {
		for (const char *p = src; *p && o + 1 < dst_sz; ++p) {
			if (*p == '\\' && p[1] != '\0') {
				p++;
				if (*p == 't') dst[o++] = '\t';
				else if (*p == 'n') dst[o++] = '\n';
				else if (*p == 'r') dst[o++] = '\r';
				else if (*p == '\\') dst[o++] = '\\';
				else dst[o++] = *p;
			} else {
				dst[o++] = *p;
			}
		}
	}
	dst[o] = '\0';
}

static int append_kv_tab(char *buf, size_t buf_sz, size_t *off, const char *key, const char *val)
{
	char esc[768];
	net_sync_escape_val(val ? val : "", esc, sizeof(esc));
	int n = snprintf(buf + *off, buf_sz - *off, "\t%s=%s", key, esc);
	if (n < 0 || (size_t)n >= buf_sz - *off) return -1;
	*off += (size_t)n;
	return 0;
}

static int append_kv_int(char *buf, size_t buf_sz, size_t *off, const char *key, int val)
{
	int n = snprintf(buf + *off, buf_sz - *off, "\t%s=%d", key, val);
	if (n < 0 || (size_t)n >= buf_sz - *off) return -1;
	*off += (size_t)n;
	return 0;
}

static int append_kv_i64(char *buf, size_t buf_sz, size_t *off, const char *key, int64_t val)
{
	int n = snprintf(buf + *off, buf_sz - *off, "\t%s=%lld", key, (long long)val);
	if (n < 0 || (size_t)n >= buf_sz - *off) return -1;
	*off += (size_t)n;
	return 0;
}

int net_sync_format_beacon(const NetSyncBeacon *b, char *out, size_t out_sz)
{
	if (!b || !out || out_sz < 64) return -1;
	int n = snprintf(out, out_sz,
			 "UEILOGG_BEACON V=%d APP=%s NODE=%s PRIO=%d CALL=%s LOG=%s TCP=%d COUNT=%d AUTH=%d",
			 b->proto_version > 0 ? b->proto_version : NET_SYNC_PROTO_VERSION,
			 b->app_version[0] ? b->app_version : APP_VERSION,
			 b->node_id,
			 b->prio ? 1 : 0,
			 b->call[0] ? b->call : "UNKNOWN",
			 b->log_name[0] ? b->log_name : "qsolog",
			 b->tcp_port,
			 b->qso_count,
			 b->auth_required ? 1 : 0);
	return (n > 0 && (size_t)n < out_sz) ? n : -1;
}

int net_sync_parse_beacon(const char *line, NetSyncBeacon *out)
{
	if (!line || !out) return 0;
	if (strncmp(line, "UEILOGG_BEACON ", 15) != 0) return 0;
	memset(out, 0, sizeof(*out));
	char buf[512];
	copy_str(buf, sizeof(buf), line + 15);
	trim_newline(buf);

	char *saveptr = NULL;
	for (char *tok = strtok_r(buf, " \t", &saveptr); tok != NULL; tok = strtok_r(NULL, " \t", &saveptr)) {
		char *eq = strchr(tok, '=');
		if (!eq) continue;
		*eq = '\0';
		const char *k = tok;
		const char *v = eq + 1;
		if (strcmp(k, "V") == 0) out->proto_version = atoi(v);
		else if (strcmp(k, "APP") == 0) copy_str(out->app_version, sizeof(out->app_version), v);
		else if (strcmp(k, "NODE") == 0) copy_str(out->node_id, sizeof(out->node_id), v);
		else if (strcmp(k, "PRIO") == 0) out->prio = atoi(v) ? 1 : 0;
		else if (strcmp(k, "CALL") == 0) copy_upper_str(out->call, sizeof(out->call), v);
		else if (strcmp(k, "LOG") == 0) copy_str(out->log_name, sizeof(out->log_name), v);
		else if (strcmp(k, "TCP") == 0) out->tcp_port = atoi(v);
		else if (strcmp(k, "COUNT") == 0) out->qso_count = atoi(v);
		else if (strcmp(k, "AUTH") == 0) out->auth_required = atoi(v) ? 1 : 0;
		/* Okända nycklar ignoreras tyst för framåtkompatibilitet */
	}
	return (out->proto_version > 0 && out->node_id[0] != '\0' && out->tcp_port > 0) ? 1 : 0;
}

int net_sync_format_discover(int proto_ver, const char *node_id, const char *call,
			     const char *log_name, char *out, size_t out_sz)
{
	if (!node_id || !out || out_sz < 48) return -1;
	int n = snprintf(out, out_sz, "UEILOGG_DISCOVER V=%d NODE=%s CALL=%s LOG=%s",
			 proto_ver > 0 ? proto_ver : NET_SYNC_PROTO_VERSION,
			 node_id,
			 (call && call[0]) ? call : "UNKNOWN",
			 (log_name && log_name[0]) ? log_name : "qsolog");
	return (n > 0 && (size_t)n < out_sz) ? n : -1;
}

int net_sync_parse_discover(const char *line, int *proto_ver, char *node_id, size_t node_sz,
			    char *call, size_t call_sz, char *log_name, size_t log_sz)
{
	if (!line || strncmp(line, "UEILOGG_DISCOVER ", 17) != 0) return 0;
	if (proto_ver) *proto_ver = 0;
	if (node_id && node_sz > 0) node_id[0] = '\0';
	if (call && call_sz > 0) call[0] = '\0';
	if (log_name && log_sz > 0) log_name[0] = '\0';

	char buf[512];
	copy_str(buf, sizeof(buf), line + 17);
	trim_newline(buf);
	int got_v = 0, got_node = 0;
	char *saveptr = NULL;
	for (char *tok = strtok_r(buf, " \t", &saveptr); tok != NULL; tok = strtok_r(NULL, " \t", &saveptr)) {
		char *eq = strchr(tok, '=');
		if (!eq) continue;
		*eq = '\0';
		const char *k = tok, *v = eq + 1;
		if (strcmp(k, "V") == 0) { if (proto_ver) *proto_ver = atoi(v); got_v = 1; }
		else if (strcmp(k, "NODE") == 0) { if (node_id) copy_str(node_id, node_sz, v); got_node = 1; }
		else if (strcmp(k, "CALL") == 0) { if (call) copy_upper_str(call, call_sz, v); }
		else if (strcmp(k, "LOG") == 0) { if (log_name) copy_str(log_name, log_sz, v); }
	}
	return (got_v && got_node) ? 1 : 0;
}

int net_sync_format_hello(const NetSyncHello *h, char *out, size_t out_sz)
{
	if (!h || !out || out_sz < 64) return -1;
	size_t off = 0;
	int n = snprintf(out, out_sz, "HELLO");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;

	if (append_kv_int(out, out_sz, &off, "PROTO", h->proto_version > 0 ? h->proto_version : NET_SYNC_PROTO_VERSION) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "APP", h->app_version[0] ? h->app_version : APP_VERSION) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CAPS", h->caps[0] ? h->caps : NET_SYNC_CAPS_V1) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "NODE", h->node_id) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "PRIO", h->prio ? 1 : 0) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CALL", h->call) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "OP", h->op_call) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "LOG", h->log_name) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CONTEST", h->contest_id) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "BAND", h->band) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "FREQ", h->freq) != 0) return -1;
	if (h->auth_hex[0]) {
		if (append_kv_tab(out, out_sz, &off, "AUTH", h->auth_hex) != 0) return -1;
	}
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_format_hello_ack(const NetSyncHello *h, char *out, size_t out_sz)
{
	if (!h || !out || out_sz < 64) return -1;
	size_t off = 0;
	int n = snprintf(out, out_sz, "HELLO_ACK");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;

	if (append_kv_int(out, out_sz, &off, "OK", h->ok ? 1 : 0) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "PROTO", h->proto_version > 0 ? h->proto_version : NET_SYNC_PROTO_VERSION) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "APP", h->app_version[0] ? h->app_version : APP_VERSION) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CAPS", h->caps[0] ? h->caps : NET_SYNC_CAPS_V1) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "NODE", h->node_id) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "PRIO", h->prio ? 1 : 0) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "OP", h->op_call) != 0) return -1;
	if (h->log_name[0]) {
		if (append_kv_tab(out, out_sz, &off, "LOG", h->log_name) != 0) return -1;
	}
	if (append_kv_tab(out, out_sz, &off, "CONTEST", h->contest_id) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "BAND", h->band) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "FREQ", h->freq) != 0) return -1;
	if (h->auth_hex[0]) {
		if (append_kv_tab(out, out_sz, &off, "AUTH", h->auth_hex) != 0) return -1;
	}
	if (h->err_code[0]) {
		if (append_kv_tab(out, out_sz, &off, "ERR", h->err_code) != 0) return -1;
	}
	if (h->peer_proto > 0) {
		if (append_kv_int(out, out_sz, &off, "PEER_PROTO", h->peer_proto) != 0) return -1;
	}
	if (h->peer_app[0]) {
		if (append_kv_tab(out, out_sz, &off, "PEER_APP", h->peer_app) != 0) return -1;
	}
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_hello(const char *line, int *is_ack_out, NetSyncHello *out)
{
	if (!line || !out) return 0;
	int is_ack = 0;
	const char *rest = NULL;
	if (strncmp(line, "HELLO_ACK\t", 10) == 0) {
		is_ack = 1;
		rest = line + 10;
	} else if (strncmp(line, "HELLO\t", 6) == 0) {
		is_ack = 0;
		rest = line + 6;
	} else {
		return 0;
	}
	if (is_ack_out) *is_ack_out = is_ack;
	memset(out, 0, sizeof(*out));
	if (!is_ack) out->ok = 1;

	char buf[2048];
	copy_str(buf, sizeof(buf), rest);
	trim_newline(buf);

	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			const char *k = p;
			char val[512];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(k, "OK") == 0) out->ok = atoi(val) ? 1 : 0;
			else if (strcmp(k, "PROTO") == 0) out->proto_version = atoi(val);
			else if (strcmp(k, "APP") == 0) copy_str(out->app_version, sizeof(out->app_version), val);
			else if (strcmp(k, "CAPS") == 0) copy_str(out->caps, sizeof(out->caps), val);
			else if (strcmp(k, "NODE") == 0) copy_str(out->node_id, sizeof(out->node_id), val);
			else if (strcmp(k, "PRIO") == 0) out->prio = atoi(val) ? 1 : 0;
			else if (strcmp(k, "CALL") == 0) copy_upper_str(out->call, sizeof(out->call), val);
			else if (strcmp(k, "OP") == 0) copy_upper_str(out->op_call, sizeof(out->op_call), val);
			else if (strcmp(k, "LOG") == 0) copy_str(out->log_name, sizeof(out->log_name), val);
			else if (strcmp(k, "CONTEST") == 0) copy_str(out->contest_id, sizeof(out->contest_id), val);
			else if (strcmp(k, "BAND") == 0) copy_str(out->band, sizeof(out->band), val);
			else if (strcmp(k, "FREQ") == 0) copy_str(out->freq, sizeof(out->freq), val);
			else if (strcmp(k, "AUTH") == 0) copy_str(out->auth_hex, sizeof(out->auth_hex), val);
			else if (strcmp(k, "ERR") == 0) copy_str(out->err_code, sizeof(out->err_code), val);
			else if (strcmp(k, "PEER_PROTO") == 0) out->peer_proto = atoi(val);
			else if (strcmp(k, "PEER_APP") == 0) copy_str(out->peer_app, sizeof(out->peer_app), val);
		}
		p = tab ? (tab + 1) : NULL;
	}
	return (out->proto_version > 0 || (is_ack && !out->ok)) ? 1 : 0;
}

int net_sync_format_qso_upsert(const QSO *q, char *out, size_t out_sz)
{
	if (!q || !out || out_sz < 128 || q->sync_uuid[0] == '\0') return -1;
	size_t off = 0;
	int n = snprintf(out, out_sz, "QSO_UPSERT");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;

	if (append_kv_tab(out, out_sz, &off, "UUID", q->sync_uuid) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "REV", q->sync_rev > 0 ? q->sync_rev : 1) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "DEL", q->sync_deleted ? 1 : 0) != 0) return -1;
	if (append_kv_i64(out, out_sz, &off, "UPD", q->sync_updated_ms) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "ORIGIN", q->sync_origin) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CALL", q->call) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "NAME", q->name) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "DATE", q->date) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "TIME", q->time_utc) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "GRID", q->gridsquare) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "FREQ", q->freq) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "BAND", q->band) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "MODE", q->mode) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "RSTS", q->rst_sent) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "RSTR", q->rst_rcvd) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "QTH", q->qth) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "DXCC", q->dxcc) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "COMM", q->comment) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "DIST", q->distance) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "HANDLED", q->handled ? 1 : 0) != 0) return -1;
	if (append_kv_int(out, out_sz, &off, "COLOR", q->color) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "QRZ", q->qrz_logid) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "STX", q->stx) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "SRX", q->srx) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CQZ", q->cqz) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "ITUZ", q->ituz) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "CONTEST", q->contest_id) != 0) return -1;
	if (append_kv_tab(out, out_sz, &off, "OP", q->operator_call) != 0) return -1;

	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_qso_upsert(const char *line, QSO *out)
{
	if (!line || !out || strncmp(line, "QSO_UPSERT\t", 11) != 0) return 0;
	memset(out, 0, sizeof(*out));
	out->sync_rev = 1;

	char buf[4096];
	copy_str(buf, sizeof(buf), line + 11);
	trim_newline(buf);

	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			const char *k = p;
			char val[512];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(k, "UUID") == 0) copy_str(out->sync_uuid, sizeof(out->sync_uuid), val);
			else if (strcmp(k, "REV") == 0) { out->sync_rev = atoi(val); if (out->sync_rev < 1) out->sync_rev = 1; }
			else if (strcmp(k, "DEL") == 0) out->sync_deleted = atoi(val) ? 1 : 0;
			else if (strcmp(k, "UPD") == 0) out->sync_updated_ms = strtoll(val, NULL, 10);
			else if (strcmp(k, "ORIGIN") == 0) copy_str(out->sync_origin, sizeof(out->sync_origin), val);
			else if (strcmp(k, "CALL") == 0) copy_str(out->call, sizeof(out->call), val);
			else if (strcmp(k, "NAME") == 0) copy_str(out->name, sizeof(out->name), val);
			else if (strcmp(k, "DATE") == 0) copy_str(out->date, sizeof(out->date), val);
			else if (strcmp(k, "TIME") == 0) copy_str(out->time_utc, sizeof(out->time_utc), val);
			else if (strcmp(k, "GRID") == 0) copy_str(out->gridsquare, sizeof(out->gridsquare), val);
			else if (strcmp(k, "FREQ") == 0) copy_str(out->freq, sizeof(out->freq), val);
			else if (strcmp(k, "BAND") == 0) copy_str(out->band, sizeof(out->band), val);
			else if (strcmp(k, "MODE") == 0) copy_str(out->mode, sizeof(out->mode), val);
			else if (strcmp(k, "RSTS") == 0) copy_str(out->rst_sent, sizeof(out->rst_sent), val);
			else if (strcmp(k, "RSTR") == 0) copy_str(out->rst_rcvd, sizeof(out->rst_rcvd), val);
			else if (strcmp(k, "QTH") == 0) copy_str(out->qth, sizeof(out->qth), val);
			else if (strcmp(k, "DXCC") == 0) copy_str(out->dxcc, sizeof(out->dxcc), val);
			else if (strcmp(k, "COMM") == 0) copy_str(out->comment, sizeof(out->comment), val);
			else if (strcmp(k, "DIST") == 0) copy_str(out->distance, sizeof(out->distance), val);
			else if (strcmp(k, "HANDLED") == 0) out->handled = atoi(val) ? 1 : 0;
			else if (strcmp(k, "COLOR") == 0) {
				out->color = atoi(val);
				if (out->color < 0 || out->color >= LOG_COLOR_COUNT) out->color = 0;
			}
			else if (strcmp(k, "QRZ") == 0) copy_str(out->qrz_logid, sizeof(out->qrz_logid), val);
			else if (strcmp(k, "STX") == 0) copy_str(out->stx, sizeof(out->stx), val);
			else if (strcmp(k, "SRX") == 0) copy_str(out->srx, sizeof(out->srx), val);
			else if (strcmp(k, "CQZ") == 0) copy_str(out->cqz, sizeof(out->cqz), val);
			else if (strcmp(k, "ITUZ") == 0) copy_str(out->ituz, sizeof(out->ituz), val);
			else if (strcmp(k, "CONTEST") == 0) copy_str(out->contest_id, sizeof(out->contest_id), val);
			else if (strcmp(k, "OP") == 0) copy_upper_str(out->operator_call, sizeof(out->operator_call), val);
			/* Okända nycklar ignoreras tyst */
		}
		p = tab ? (tab + 1) : NULL;
	}
	return (out->sync_uuid[0] != '\0' && (out->sync_deleted || out->call[0] != '\0')) ? 1 : 0;
}

int net_sync_format_qso_delete(const char *uuid, int rev, int64_t updated_ms,
			       const char *origin, char *out, size_t out_sz)
{
	if (!uuid || uuid[0] == '\0' || !out || out_sz < 64) return -1;
	int n = snprintf(out, out_sz, "QSO_DELETE\tUUID=%s\tREV=%d\tUPD=%lld\tORIGIN=%s\n",
			 uuid, rev > 0 ? rev : 1, (long long)updated_ms, origin ? origin : "");
	return (n > 0 && (size_t)n < out_sz) ? n : -1;
}

int net_sync_parse_qso_delete(const char *line, char *uuid, size_t uuid_sz,
			      int *rev, int64_t *updated_ms, char *origin, size_t origin_sz)
{
	if (!line || strncmp(line, "QSO_DELETE\t", 11) != 0) return 0;
	if (uuid && uuid_sz > 0) uuid[0] = '\0';
	if (rev) *rev = 1;
	if (updated_ms) *updated_ms = 0;
	if (origin && origin_sz > 0) origin[0] = '\0';

	char buf[512];
	copy_str(buf, sizeof(buf), line + 11);
	trim_newline(buf);
	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			const char *k = p, *v = eq + 1;
			if (strcmp(k, "UUID") == 0 && uuid) copy_str(uuid, uuid_sz, v);
			else if (strcmp(k, "REV") == 0 && rev) *rev = atoi(v);
			else if (strcmp(k, "UPD") == 0 && updated_ms) *updated_ms = strtoll(v, NULL, 10);
			else if (strcmp(k, "ORIGIN") == 0 && origin) copy_str(origin, origin_sz, v);
		}
		p = tab ? (tab + 1) : NULL;
	}
	return (uuid && uuid[0] != '\0') ? 1 : 0;
}

int net_sync_format_serial_req(int req_id, const char *band, const char *uuid, char *out, size_t out_sz)
{
	if (!out || out_sz < 48) return -1;
	char eb[32], eu[48];
	net_sync_escape_val(band ? band : "", eb, sizeof(eb));
	net_sync_escape_val(uuid ? uuid : "", eu, sizeof(eu));
	int n = snprintf(out, out_sz, "SERIAL_REQ\tREQID=%d\tBAND=%s\tUUID=%s\n", req_id, eb, eu);
	return (n > 0 && (size_t)n < out_sz) ? n : -1;
}

int net_sync_parse_serial_req(const char *line, int *req_id, char *band, size_t band_sz,
			      char *uuid, size_t uuid_sz)
{
	if (!line || strncmp(line, "SERIAL_REQ\t", 11) != 0) return 0;
	if (req_id) *req_id = 0;
	if (band && band_sz > 0) band[0] = '\0';
	if (uuid && uuid_sz > 0) uuid[0] = '\0';

	char buf[256];
	copy_str(buf, sizeof(buf), line + 11);
	trim_newline(buf);
	int got_id = 0;
	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			const char *k = p;
			char val[64];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(k, "REQID") == 0) { if (req_id) *req_id = atoi(val); got_id = 1; }
			else if (strcmp(k, "BAND") == 0 && band) copy_str(band, band_sz, val);
			else if (strcmp(k, "UUID") == 0 && uuid) copy_str(uuid, uuid_sz, val);
		}
		p = tab ? (tab + 1) : NULL;
	}
	return got_id;
}

int net_sync_format_serial_grant(int req_id, int stx_nr, char *out, size_t out_sz)
{
	if (!out || out_sz < 32) return -1;
	int n = snprintf(out, out_sz, "SERIAL_GRANT\tREQID=%d\tSTX=%d\n", req_id, stx_nr);
	return (n > 0 && (size_t)n < out_sz) ? n : -1;
}

int net_sync_parse_serial_grant(const char *line, int *req_id, int *stx_nr)
{
	if (!line || strncmp(line, "SERIAL_GRANT\t", 13) != 0) return 0;
	if (req_id) *req_id = 0;
	if (stx_nr) *stx_nr = 0;

	char buf[128];
	copy_str(buf, sizeof(buf), line + 13);
	trim_newline(buf);
	int got_id = 0, got_stx = 0;
	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			const char *k = p, *v = eq + 1;
			if (strcmp(k, "REQID") == 0) { if (req_id) *req_id = atoi(v); got_id = 1; }
			else if (strcmp(k, "STX") == 0) { if (stx_nr) *stx_nr = atoi(v); got_stx = 1; }
		}
		p = tab ? (tab + 1) : NULL;
	}
	return (got_id && got_stx && (!stx_nr || *stx_nr > 0)) ? 1 : 0;
}

/* ========================================================================= */
/* 3. P2P-mesh bakgrundstråd (UDP-discovery, TCP, anti-entropy, failover)    */
/* ========================================================================= */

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
	char         last_warning[256];
	int64_t      last_beacon_warn_ms;

	/* Lokal status (kan uppdateras från huvudtråden) */
	char local_op[32];
	char local_band[16];
	char local_freq[32];
	char local_contest[64];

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

static int64_t mono_now_ms(void)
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

static void set_nonblock(int fd)
{
	int fl = fcntl(fd, F_GETFL, 0);
	if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void peer_queue_bytes(PeerConn *p, const char *data, size_t len)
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

static void peer_queue_str(PeerConn *p, const char *s)
{
	if (s) peer_queue_bytes(p, s, strlen(s));
}

static void peer_close_cleanup(PeerConn *p)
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

static void push_event_locked(NetSyncNode *node, const NetSyncEvent *ev)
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

static void push_warning_locked(NetSyncNode *node, const char *msg)
{
	if (!msg || !msg[0]) return;
	copy_str(node->last_warning, sizeof(node->last_warning), msg);
	NetSyncEvent ev;
	memset(&ev, 0, sizeof(ev));
	ev.kind = NET_EVT_WARNING;
	copy_str(ev.warning, sizeof(ev.warning), msg);
	push_event_locked(node, &ev);
}

static int is_incompat_locked(const NetSyncNode *node, const char *node_id, const char *ip)
{
	for (int i = 0; i < node->incompat_count; ++i) {
		if (node_id && node_id[0] && strcmp(node->incompat[i].node_id, node_id) == 0) return 1;
		if ((!node_id || !node_id[0]) && ip && ip[0] && strcmp(node->incompat[i].ip, ip) == 0) return 1;
	}
	return 0;
}

static void mark_incompat_locked(NetSyncNode *node, const char *node_id, const char *ip,
				 int peer_proto, const char *peer_app)
{
	if (is_incompat_locked(node, node_id, ip)) return;
	if (node->incompat_count < NET_SYNC_MAX_INCOMPAT) {
		IncompatPeer *ic = &node->incompat[node->incompat_count++];
		memset(ic, 0, sizeof(*ic));
		copy_str(ic->node_id, sizeof(ic->node_id), node_id ? node_id : "");
		copy_str(ic->ip, sizeof(ic->ip), ip ? ip : "");
		ic->proto_ver = peer_proto;
		copy_str(ic->app_ver, sizeof(ic->app_ver), peer_app ? peer_app : "");
	}
	char warn[256];
	snprintf(warn, sizeof(warn),
		 "Inkompatibel peer (%s): protokoll v%d (UEI-Logg %s), denna nod kör v%d — ansluter ej förrän omstart.",
		 (ip && ip[0]) ? ip : (node_id ? node_id : "?"),
		 peer_proto,
		 (peer_app && peer_app[0]) ? peer_app : "okänd",
		 NET_SYNC_PROTO_VERSION);
	push_warning_locked(node, warn);
}

static int extract_stx_int(const char *stx)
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

static int ro_db_max_stx(sqlite3 *ro_db)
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

static void recompute_coordinator_locked(NetSyncNode *node, sqlite3 *ro_db)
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

static void send_hello_to_peer_locked(NetSyncNode *node, PeerConn *p, int is_ack, int ok, const char *err_code, int peer_proto, const char *peer_app)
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

static void send_sync_inv_to_peer(PeerConn *p, sqlite3 *ro_db)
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

static void peer_add_need_uuid(PeerConn *p, const char *uuid)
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

static void peer_flush_sync_get(PeerConn *p)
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

	/* 255.255.255.255 + 127.255.255.255 (lokala instanser) + alla aktiva IPv4-gränssnitts broadcast */
	struct sockaddr_in bcast;
	memset(&bcast, 0, sizeof(bcast));
	bcast.sin_family = AF_INET;
	bcast.sin_port = htons((uint16_t)node->cfg.udp_port);
	bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
	(void)sendto(tx_fd, payload, len, MSG_NOSIGNAL,
		     (struct sockaddr *)&bcast, sizeof(bcast));
	(void)inet_pton(AF_INET, "127.255.255.255", &bcast.sin_addr);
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

static void send_beacon(NetSyncNode *node, sqlite3 *ro_db, const char *direct_ip)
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

static void send_discover(NetSyncNode *node)
{
	char msg[256];
	int n = net_sync_format_discover(NET_SYNC_PROTO_VERSION, node->cfg.node_id,
					 node->cfg.call, node->cfg.log_name, msg, sizeof(msg));
	if (n > 0) send_udp_packet(node, msg, (size_t)n, NULL);
}

static int has_peer_node_locked(const NetSyncNode *node, const char *peer_node_id, int skip_idx)
{
	if (!peer_node_id || !peer_node_id[0]) return 0;
	for (int i = 0; i < node->peer_count; ++i) {
		if (i == skip_idx) continue;
		if (strcmp(node->peers[i].node_id, peer_node_id) == 0) return 1;
	}
	return 0;
}

static int has_peer_endpoint_locked(const NetSyncNode *node, const char *ip, int port)
{
	for (int i = 0; i < node->peer_count; ++i) {
		if (strcmp(node->peers[i].ip, ip) == 0 && node->peers[i].tcp_port == port) return 1;
	}
	return 0;
}

static void initiate_tcp_connect_locked(NetSyncNode *node, const char *ip, int tcp_port, const char *known_node_id)
{
	if (node->peer_count >= NET_SYNC_MAX_PEERS) return;
	if (is_incompat_locked(node, known_node_id, ip)) return;
	if (known_node_id && known_node_id[0] && has_peer_node_locked(node, known_node_id, -1)) return;
	if (has_peer_endpoint_locked(node, ip, tcp_port)) return;

	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return;
	set_nonblock(fd);
	int one = 1;
	(void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	(void)setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));

	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)tcp_port);
	if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
		struct addrinfo hints, *res = NULL;
		memset(&hints, 0, sizeof(hints));
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		if (getaddrinfo(ip, NULL, &hints, &res) != 0 || !res) {
			char w[256];
			snprintf(w, sizeof(w), "LAN-synk: Kunde inte lösa upp värdnamnet '%s'.", ip);
			push_warning_locked(node, w);
			close(fd);
			return;
		}
		addr.sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
		freeaddrinfo(res);
	}

	int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
	if (rc < 0 && errno != EINPROGRESS) {
		char w[256];
		snprintf(w, sizeof(w), "LAN-synk: Anslutning till %s:%d misslyckades (%s).",
			 ip, tcp_port, strerror(errno));
		push_warning_locked(node, w);
		close(fd);
		return;
	}

	PeerConn *p = &node->peers[node->peer_count++];
	memset(p, 0, sizeof(*p));
	p->fd = fd;
	copy_str(p->ip, sizeof(p->ip), ip);
	p->tcp_port = tcp_port;
	p->outbound = 1;
	p->connecting = (rc < 0) ? 1 : 0;
	if (known_node_id && known_node_id[0]) copy_str(p->node_id, sizeof(p->node_id), known_node_id);
	p->connected_ms = mono_now_ms();
	p->last_rx_ms = p->connected_ms;
	p->last_ping_ms = p->connected_ms;

	if (!p->connecting) {
		send_hello_to_peer_locked(node, p, 0, 1, NULL, 0, NULL);
	}
}

static void record_dial_target_locked(NetSyncNode *node, const char *ip, int tcp_port, const char *node_id)
{
	for (int i = 0; i < node->dial_count; ++i) {
		if ((node_id && node_id[0] && strcmp(node->dial_targets[i].node_id, node_id) == 0) ||
		    (strcmp(node->dial_targets[i].ip, ip) == 0 && node->dial_targets[i].tcp_port == tcp_port)) {
			copy_str(node->dial_targets[i].ip, sizeof(node->dial_targets[i].ip), ip);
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

/* Hjälpare för bokning/återlämning av löpnummer på koordinatorn (under node->mu) */
static void coord_remove_released_locked(NetSyncNode *node, int stx_nr)
{
	for (int i = 0; i < node->released_cnt; ) {
		if (node->released_stx[i] == stx_nr || node->released_stx[i] <= node->logged_max_stx) {
			node->released_stx[i] = node->released_stx[--node->released_cnt];
		} else {
			i++;
		}
	}
}

static int coord_alloc_serial_locked(NetSyncNode *node)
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

static int coord_next_display_serial_locked(const NetSyncNode *node)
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

static int coord_release_serial_locked(NetSyncNode *node, int stx_nr)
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

static void broadcast_serial_sync_locked(NetSyncNode *node, int next_nr)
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

static void handle_peer_line_locked(NetSyncNode *node, int p_idx, const char *line, sqlite3 *ro_db, int *drop_peer)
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
					char w[256];
					if (node->cfg.pin[0] == '\0') {
						snprintf(w, sizeof(w),
							 "LAN-synk: Fel PIN mot %s — peer kräver PIN, men din PIN är tom!",
							 p->ip);
					} else {
						snprintf(w, sizeof(w),
							 "LAN-synk: Fel PIN mot %s — delad PIN stämmer inte!",
							 p->ip);
					}
					push_warning_locked(node, w);
				} else if (strcmp(h.err_code, "LOG_MISMATCH") == 0) {
					char w[256];
					if (h.log_name[0] != '\0') {
						snprintf(w, sizeof(w),
							 "LAN-synk: Fel loggnamn mot %s (din: '%s', peer: '%s')!",
							 p->ip, node->cfg.log_name, h.log_name);
					} else {
						snprintf(w, sizeof(w),
							 "LAN-synk: Fel loggnamn mot %s (olika databasnamn)!",
							 p->ip);
					}
					push_warning_locked(node, w);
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
					char w[256];
					if (h.auth_hex[0] == '\0') {
						snprintf(w, sizeof(w),
							 "LAN-synk: Fel PIN mot %s — du har PIN satt, men peer saknar PIN!",
							 p->ip);
					} else {
						snprintf(w, sizeof(w),
							 "LAN-synk: Fel PIN mot %s — delad PIN stämmer inte!",
							 p->ip);
					}
					push_warning_locked(node, w);
					*drop_peer = 1;
					return;
				}
			}
			if (strcmp(h.node_id, node->cfg.node_id) == 0 ||
			    has_peer_node_locked(node, h.node_id, p_idx)) {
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
			p->handshake_done = 1;
			p->force_full_sync = 1; /* Forcerad fullsynk av alla QSO vid anslutning/återanslutning */
			if (node->incompat_count == 0) node->last_warning[0] = '\0';
			recompute_coordinator_locked(node, ro_db);
			send_sync_inv_to_peer(p, ro_db);
			if (node->local_contest[0] && h.contest_id[0] &&
			    strcasecmp(node->local_contest, h.contest_id) != 0) {
				char w[256];
				snprintf(w, sizeof(w), "Varning: Peer %s kör annan tävling (%s vs %s).",
					 p->ip, h.contest_id, node->local_contest);
				push_warning_locked(node, w);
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
			char w[256];
			snprintf(w, sizeof(w),
				 "LAN-synk: Fel loggnamn från %s (din: '%s', peer: '%s')!",
				 p->ip, node->cfg.log_name, h.log_name);
			push_warning_locked(node, w);
			send_hello_to_peer_locked(node, p, 1, 0, "LOG_MISMATCH", 0, NULL);
			*drop_peer = 1;
			return;
		}
		if (node->cfg.pin[0] != '\0') {
			char payload[128], expected[65];
			snprintf(payload, sizeof(payload), "%s|%s", h.node_id, h.log_name);
			net_sync_hmac_sha256_hex(node->cfg.pin, payload, expected);
			if (strcmp(expected, h.auth_hex) != 0) {
				char w[256];
				if (h.auth_hex[0] == '\0') {
					snprintf(w, sizeof(w),
						 "LAN-synk: Fel PIN från %s — du har PIN satt, men peer saknar PIN!",
						 p->ip);
				} else {
					snprintf(w, sizeof(w),
						 "LAN-synk: Fel PIN från %s — delad PIN stämmer inte!",
						 p->ip);
				}
				push_warning_locked(node, w);
				send_hello_to_peer_locked(node, p, 1, 0, "AUTH_FAIL", 0, NULL);
				*drop_peer = 1;
				return;
			}
		} else if (h.auth_hex[0] != '\0') {
			char w[256];
			snprintf(w, sizeof(w),
				 "LAN-synk: Fel PIN från %s — peer har PIN satt, men din PIN är tom!",
				 p->ip);
			push_warning_locked(node, w);
			send_hello_to_peer_locked(node, p, 1, 0, "AUTH_FAIL", 0, NULL);
			*drop_peer = 1;
			return;
		}
		if (strcmp(h.node_id, node->cfg.node_id) == 0) {
			*drop_peer = 1;
			return;
		}
		/* Om samma node_id redan finns (t.ex. omstartad master/peer innan gammal socket hann tima ut):
		 * ersätt den gamla anslutningen om den inte nyligen haft trafik, annars avbryt dubblett. */
		for (int ei = 0; ei < node->peer_count; ++ei) {
			if (ei == p_idx) continue;
			if (strcmp(node->peers[ei].node_id, h.node_id) == 0) {
				int64_t age = mono_now_ms() - node->peers[ei].last_rx_ms;
				if (!node->peers[ei].handshake_done || age > 1500) {
					/* Markera gamla för borttagning genom att stänga dess fd och rensa node_id */
					node->peers[ei].node_id[0] = '\0';
					node->peers[ei].handshake_done = 0;
					node->peers[ei].last_rx_ms = 0;
				} else {
					*drop_peer = 1;
					return;
				}
			}
		}

		copy_str(p->node_id, sizeof(p->node_id), h.node_id);
		p->prio = h.prio;
		copy_str(p->app_version, sizeof(p->app_version), h.app_version);
		copy_str(p->op_call, sizeof(p->op_call), h.op_call);
		copy_str(p->band, sizeof(p->band), h.band);
		copy_str(p->freq, sizeof(p->freq), h.freq);
		copy_str(p->contest_id, sizeof(p->contest_id), h.contest_id);
		p->handshake_done = 1;
		p->force_full_sync = 1; /* Forcerad fullsynk av alla QSO vid anslutning/återanslutning */
		if (node->incompat_count == 0) node->last_warning[0] = '\0';

		send_hello_to_peer_locked(node, p, 1, 1, NULL, 0, NULL);
		recompute_coordinator_locked(node, ro_db);
		send_sync_inv_to_peer(p, ro_db);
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
			}
			q = tab ? (tab + 1) : NULL;
		}
		atomic_fetch_add(&node->gen, 1);
		return;
	}
	/* Okända icke-kritiska meddelandetyper ignoreras tyst (PROTO=1 framåtkompatibilitet) */
}

static void remove_peer_locked(NetSyncNode *node, int idx, sqlite3 *ro_db)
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

static void parse_manual_peers_locked(NetSyncNode *node)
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
			socklen_t flen = sizeof(from);
			ssize_t r;
			while ((r = recvfrom(node->udp_fd, ubuf, sizeof(ubuf) - 1, MSG_DONTWAIT,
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
							char w[256];
							snprintf(w, sizeof(w),
								 "LAN-synk: Fel loggnamn hos %s (din: '%s', peer: '%s')!",
								 ip_str, node->cfg.log_name, b.log_name);
							push_warning_locked(node, w);
						}
						pthread_mutex_unlock(&node->mu);
						continue;
					}
					int local_has_pin = (node->cfg.pin[0] != '\0');
					if ((b.auth_required != 0) != local_has_pin) {
						if (node->last_beacon_warn_ms == 0 ||
						    (now - node->last_beacon_warn_ms) >= 10000) {
							node->last_beacon_warn_ms = now;
							char w[256];
							if (local_has_pin) {
								snprintf(w, sizeof(w),
									 "LAN-synk: Fel PIN mot %s — du har PIN satt, men peer saknar PIN!",
									 ip_str);
							} else {
								snprintf(w, sizeof(w),
									 "LAN-synk: Fel PIN mot %s — peer kräver PIN, men din PIN är tom!",
									 ip_str);
							}
							push_warning_locked(node, w);
						}
						pthread_mutex_unlock(&node->mu);
						continue;
					}
					if (strcmp(node->cfg.node_id, b.node_id) < 0) {
						/* Deterministisk koppling: lägst node_id initierar TCP.
						 * Om peern startat om på ny port eller gammal socket är död, uppdatera direkt. */
						for (int ei = 0; ei < node->peer_count; ++ei) {
							if (strcmp(node->peers[ei].node_id, b.node_id) == 0 &&
							    (node->peers[ei].tcp_port != b.tcp_port ||
							     (!node->peers[ei].handshake_done && now - node->peers[ei].connected_ms > 2000))) {
								node->peers[ei].node_id[0] = '\0';
								node->peers[ei].last_rx_ms = 0;
							}
						}
						record_dial_target_locked(node, ip_str, b.tcp_port, b.node_id);
						initiate_tcp_connect_locked(node, ip_str, b.tcp_port, b.node_id);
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
			socklen_t clen = sizeof(cli);
			int cfd;
			while ((cfd = accept(node->tcp_listen_fd, (struct sockaddr *)&cli, &clen)) >= 0) {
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

			if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
				drop = 1;
			}
			if (!drop && p->connecting && (rev & POLLOUT)) {
				int so_err = 0;
				socklen_t sl = sizeof(so_err);
				if (getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &so_err, &sl) != 0 || so_err != 0) {
					char w[256];
					snprintf(w, sizeof(w), "LAN-synk: Kunde inte ansluta till %s:%d (%s).",
						 p->ip, p->tcp_port, strerror(so_err ? so_err : errno));
					push_warning_locked(node, w);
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
						if (errno == EAGAIN || errno == EWOULDBLOCK) break;
						drop = 1;
						break;
					}
				}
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
			snprintf(node->last_warning, sizeof(node->last_warning),
				 "LAN-synk: Kunde inte lösa upp NIC/IP '%s' — använder alla gränssnitt (0.0.0.0).",
				 node->cfg.bind_addr);
		}
	}

	pthread_mutex_init(&node->mu, NULL);
	pthread_cond_init(&node->serial_cv, NULL);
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
			snprintf(node->last_warning, sizeof(node->last_warning),
				 "LAN-synk: Bind-IP %s ej tillgänglig — lyssnar på alla gränssnitt (0.0.0.0).",
				 node->bind_ip);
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
				snprintf(node->last_warning, sizeof(node->last_warning),
					 "LAN-synk: Kunde inte binda UDP-port %d (%s) — auto-upptäckt inaktiv.",
					 node->cfg.udp_port, strerror(errno));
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

void net_sync_node_broadcast_upsert(NetSyncNode *node, const QSO *qso)
{
	if (!node || !qso || qso->sync_uuid[0] == '\0') return;
	int stx_v = extract_stx_int(qso->stx);
	if (stx_v > 0) net_sync_node_note_stx(node, stx_v);
	QSO tmp = *qso;
	if (!tmp.sync_deleted && tmp.operator_call[0] == '\0') {
		const char *def_op = node->cfg.call[0] ? node->cfg.call : node->local_op;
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
	if (op_call) copy_upper_str(node->local_op, sizeof(node->local_op), op_call);
	if (band) copy_str(node->local_band, sizeof(node->local_band), band);
	if (freq) copy_str(node->local_freq, sizeof(node->local_freq), freq);
	if (contest_id) copy_str(node->local_contest, sizeof(node->local_contest), contest_id);

	char line[512];
	size_t off = (size_t)snprintf(line, sizeof(line), "PEER_STATUS");
	(void)append_kv_tab(line, sizeof(line), &off, "OP", node->local_op);
	(void)append_kv_tab(line, sizeof(line), &off, "BAND", node->local_band);
	(void)append_kv_tab(line, sizeof(line), &off, "FREQ", node->local_freq);
	(void)append_kv_tab(line, sizeof(line), &off, "CONTEST", node->local_contest);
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
		clock_gettime(CLOCK_REALTIME, &ts);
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
	copy_str(out->last_warning, sizeof(out->last_warning), node->last_warning);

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

void net_sync_note_stx(int stx_nr)
{
	if (g_net_node) net_sync_node_note_stx(g_net_node, stx_nr);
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
