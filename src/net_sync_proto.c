/**
 * @file net_sync_proto.c
 * @brief LAN-synkens protokollkärna: SHA-256/HMAC samt formattering och tolkning (PROTO=1).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "net_sync.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void net_sync_escape_val(const char *src, char *dst, size_t dst_sz)
{
	if (!dst || dst_sz == 0) return;
	size_t o = 0;
	if (src) {
		for (const char *p = src; *p; ++p) {
			if (*p == '\\' || *p == '\t' || *p == '\n' || *p == '\r') {
				if (o + 2 >= dst_sz) break;
				dst[o++] = '\\';
				dst[o++] = (*p == '\\') ? '\\' : (*p == '\t') ? 't' : (*p == '\n') ? 'n' : 'r';
			} else {
				if (o + 1 >= dst_sz) break;
				dst[o++] = *p;
			}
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

int net_sync_append_kv(char *buf, size_t buf_sz, size_t *off, const char *key, const char *val)
{
	char esc[768];
	net_sync_escape_val(val ? val : "", esc, sizeof(esc));
	int n = snprintf(buf + *off, buf_sz - *off, "\t%s=%s", key, esc);
	if (n < 0 || (size_t)n >= buf_sz - *off) return -1;
	*off += (size_t)n;
	return 0;
}

int net_sync_append_kv_int(char *buf, size_t buf_sz, size_t *off, const char *key, int val)
{
	int n = snprintf(buf + *off, buf_sz - *off, "\t%s=%d", key, val);
	if (n < 0 || (size_t)n >= buf_sz - *off) return -1;
	*off += (size_t)n;
	return 0;
}

static int net_sync_append_kv_i64(char *buf, size_t buf_sz, size_t *off, const char *key, int64_t val)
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

	if (net_sync_append_kv_int(out, out_sz, &off, "PROTO", h->proto_version > 0 ? h->proto_version : NET_SYNC_PROTO_VERSION) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "APP", h->app_version[0] ? h->app_version : APP_VERSION) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CAPS", h->caps[0] ? h->caps : NET_SYNC_CAPS_V1) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "NODE", h->node_id) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "PRIO", h->prio ? 1 : 0) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CALL", h->call) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "OP", h->op_call) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "LOG", h->log_name) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CONTEST", h->contest_id) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "BAND", h->band) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "FREQ", h->freq) != 0) return -1;
	if (h->auth_hex[0]) {
		if (net_sync_append_kv(out, out_sz, &off, "AUTH", h->auth_hex) != 0) return -1;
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

	if (net_sync_append_kv_int(out, out_sz, &off, "OK", h->ok ? 1 : 0) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "PROTO", h->proto_version > 0 ? h->proto_version : NET_SYNC_PROTO_VERSION) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "APP", h->app_version[0] ? h->app_version : APP_VERSION) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CAPS", h->caps[0] ? h->caps : NET_SYNC_CAPS_V1) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "NODE", h->node_id) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "PRIO", h->prio ? 1 : 0) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "OP", h->op_call) != 0) return -1;
	if (h->log_name[0]) {
		if (net_sync_append_kv(out, out_sz, &off, "LOG", h->log_name) != 0) return -1;
	}
	if (net_sync_append_kv(out, out_sz, &off, "CONTEST", h->contest_id) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "BAND", h->band) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "FREQ", h->freq) != 0) return -1;
	if (h->auth_hex[0]) {
		if (net_sync_append_kv(out, out_sz, &off, "AUTH", h->auth_hex) != 0) return -1;
	}
	if (h->err_code[0]) {
		if (net_sync_append_kv(out, out_sz, &off, "ERR", h->err_code) != 0) return -1;
	}
	if (h->peer_proto > 0) {
		if (net_sync_append_kv_int(out, out_sz, &off, "PEER_PROTO", h->peer_proto) != 0) return -1;
	}
	if (h->peer_app[0]) {
		if (net_sync_append_kv(out, out_sz, &off, "PEER_APP", h->peer_app) != 0) return -1;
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

	if (net_sync_append_kv(out, out_sz, &off, "UUID", q->sync_uuid) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "REV", q->sync_rev > 0 ? q->sync_rev : 1) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "DEL", q->sync_deleted ? 1 : 0) != 0) return -1;
	if (net_sync_append_kv_i64(out, out_sz, &off, "UPD", q->sync_updated_ms) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "ORIGIN", q->sync_origin) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CALL", q->call) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "NAME", q->name) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "DATE", q->date) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "TIME", q->time_utc) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "GRID", q->gridsquare) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "FREQ", q->freq) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "BAND", q->band) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "MODE", q->mode) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "RSTS", q->rst_sent) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "RSTR", q->rst_rcvd) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "QTH", q->qth) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "DXCC", q->dxcc) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "COMM", q->comment) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "DIST", q->distance) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "HANDLED", q->handled ? 1 : 0) != 0) return -1;
	if (net_sync_append_kv_int(out, out_sz, &off, "COLOR", q->color) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "QRZ", q->qrz_logid) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "STX", q->stx) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "SRX", q->srx) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CQZ", q->cqz) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "ITUZ", q->ituz) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CONTEST", q->contest_id) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "OP", q->operator_call) != 0) return -1;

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

int net_sync_caps_has(const char *caps, const char *name)
{
	if (!caps || !name || !name[0]) return 0;
	size_t n = strlen(name);
	const char *p = caps;
	while ((p = strstr(p, name)) != NULL) {
		int start_ok = (p == caps) || (p[-1] == ',');
		char end = p[n];
		int end_ok = (end == '\0' || end == ',');
		if (start_ok && end_ok) return 1;
		p += n;
	}
	return 0;
}

int net_sync_format_cluster_state(int up, const char *host, int port, char *out, size_t out_sz)
{
	if (!out || out_sz < 24) return -1;
	size_t off = 0;
	int n = snprintf(out, out_sz, "CLUSTER_STATE");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;
	if (net_sync_append_kv_int(out, out_sz, &off, "UP", up ? 1 : 0) != 0) return -1;
	if (up && host && host[0]) {
		if (net_sync_append_kv(out, out_sz, &off, "HOST", host) != 0) return -1;
		if (net_sync_append_kv_int(out, out_sz, &off, "PORT", port) != 0) return -1;
	}
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_cluster_state(const char *line, int *up, char *host, size_t host_sz, int *port)
{
	if (!line || strncmp(line, "CLUSTER_STATE\t", 14) != 0) return 0;
	if (up) *up = 0;
	if (host && host_sz > 0) host[0] = '\0';
	if (port) *port = 0;
	int got_up = 0;

	char buf[256];
	copy_str(buf, sizeof(buf), line + 14);
	trim_newline(buf);
	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			char val[128];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(p, "UP") == 0) {
				if (up) *up = atoi(val) ? 1 : 0;
				got_up = 1;
			} else if (strcmp(p, "HOST") == 0) {
				if (host) copy_str(host, host_sz, val);
			} else if (strcmp(p, "PORT") == 0) {
				if (port) *port = atoi(val);
			}
		}
		p = tab ? (tab + 1) : NULL;
	}
	return got_up;
}

int net_sync_format_cluster_spot(const DxSpot *spot, char *out, size_t out_sz)
{
	if (!spot || !out || out_sz < 32 || spot->call[0] == '\0' || spot->freq_khz <= 0.0) return -1;
	char freq[32];
	format_double_c(freq, sizeof(freq), spot->freq_khz, 1);
	size_t off = 0;
	int n = snprintf(out, out_sz, "CLUSTER_SPOT");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;
	if (net_sync_append_kv(out, out_sz, &off, "CALL", spot->call) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "FREQ", freq) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "SPOTTER", spot->spotter) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "COMM", spot->comment) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "TIME", spot->time_str) != 0) return -1;
	if (spot->band[0] && net_sync_append_kv(out, out_sz, &off, "BAND", spot->band) != 0) return -1;
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_cluster_spot(const char *line, DxSpot *spot)
{
	if (!line || !spot || strncmp(line, "CLUSTER_SPOT\t", 13) != 0) return 0;
	memset(spot, 0, sizeof(*spot));

	char buf[512];
	copy_str(buf, sizeof(buf), line + 13);
	trim_newline(buf);
	char *p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			char val[128];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(p, "CALL") == 0) copy_upper_str(spot->call, sizeof(spot->call), val);
			else if (strcmp(p, "FREQ") == 0) spot->freq_khz = parse_double_c(val, NULL);
			else if (strcmp(p, "SPOTTER") == 0) copy_str(spot->spotter, sizeof(spot->spotter), val);
			else if (strcmp(p, "COMM") == 0) copy_str(spot->comment, sizeof(spot->comment), val);
			else if (strcmp(p, "TIME") == 0) copy_str(spot->time_str, sizeof(spot->time_str), val);
			else if (strcmp(p, "BAND") == 0) copy_str(spot->band, sizeof(spot->band), val);
		}
		p = tab ? (tab + 1) : NULL;
	}
	if (spot->call[0] == '\0' || spot->freq_khz <= 0.0) return 0;
	return 1;
}

int net_sync_parse_cluster_reset(const char *line)
{
	if (!line || strncmp(line, "CLUSTER_RESET", 13) != 0) return 0;
	char end = line[13];
	return (end == '\0' || end == '\n' || end == '\r' || end == '\t') ? 1 : 0;
}

int net_sync_format_cluster_dx(double freq_khz, const char *call, const char *comment,
			       const char *op, char *out, size_t out_sz)
{
	if (!call || call[0] == '\0' || freq_khz <= 0.0 || !out || out_sz < 32) return -1;
	char freq[32];
	format_double_c(freq, sizeof(freq), freq_khz, 1);
	size_t off = 0;
	int n = snprintf(out, out_sz, "CLUSTER_DX");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;
	if (net_sync_append_kv(out, out_sz, &off, "FREQ", freq) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "CALL", call) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "COMM", comment ? comment : "") != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "OP", op ? op : "") != 0) return -1;
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_cluster_dx(const char *line, double *freq_khz, char *call, size_t call_sz,
			      char *comment, size_t comment_sz, char *op, size_t op_sz)
{
	if (!line || !freq_khz || !call || call_sz == 0 || strncmp(line, "CLUSTER_DX\t", 11) != 0) return 0;
	*freq_khz = 0.0;
	call[0] = '\0';
	if (comment && comment_sz > 0) comment[0] = '\0';
	if (op && op_sz > 0) op[0] = '\0';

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
			char val[128];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(p, "FREQ") == 0) {
				if (freq_khz) *freq_khz = parse_double_c(val, NULL);
			} else if (strcmp(p, "CALL") == 0) {
				if (call) copy_upper_str(call, call_sz, val);
			} else if (strcmp(p, "COMM") == 0) {
				if (comment) copy_str(comment, comment_sz, val);
			} else if (strcmp(p, "OP") == 0) {
				if (op) copy_upper_str(op, op_sz, val);
			}
		}
		p = tab ? (tab + 1) : NULL;
	}
	if (!call || call[0] == '\0' || !freq_khz || *freq_khz <= 0.0) return 0;
	return 1;
}

int net_sync_format_cluster_dx_nak(const char *err, char *out, size_t out_sz)
{
	if (!out || out_sz < 24) return -1;
	size_t off = 0;
	int n = snprintf(out, out_sz, "CLUSTER_DX_NAK");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;
	if (net_sync_append_kv(out, out_sz, &off, "ERR", (err && err[0]) ? err : "OFFLINE") != 0) return -1;
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_cluster_dx_nak(const char *line, char *err, size_t err_sz)
{
	if (!line || strncmp(line, "CLUSTER_DX_NAK\t", 15) != 0) return 0;
	if (err && err_sz > 0) err[0] = '\0';
	char buf[128];
	copy_str(buf, sizeof(buf), line + 15);
	trim_newline(buf);
	char *p = buf;
	int got = 0;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = '\0';
			char val[64];
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(p, "ERR") == 0) {
				if (err) copy_str(err, err_sz, val);
				got = 1;
			}
		}
		p = tab ? (tab + 1) : NULL;
	}
	return got;
}

int net_sync_format_local_spot(const DxSpot *spot, char *out, size_t out_sz)
{
	char freq[32];
	char ts[32];
	size_t off = 0;
	int n;

	if (!spot || !out || out_sz < 32 || spot->call[0] == '\0' || spot->freq_khz <= 0.0) return -1;
	format_double_c(freq, sizeof(freq), spot->freq_khz, 1);
	snprintf(ts, sizeof(ts), "%lld", (long long)spot->received_at);
	n = snprintf(out, out_sz, "LOCAL_SPOT");
	if (n < 0 || (size_t)n >= out_sz) return -1;
	off = (size_t)n;
	if (net_sync_append_kv(out, out_sz, &off, "CALL", spot->call) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "FREQ", freq) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "SPOTTER", spot->spotter) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "COMM", spot->comment) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "TIME", spot->time_str) != 0) return -1;
	if (spot->band[0] && net_sync_append_kv(out, out_sz, &off, "BAND", spot->band) != 0) return -1;
	if (net_sync_append_kv(out, out_sz, &off, "TS", ts) != 0) return -1;
	if (off + 2 > out_sz) return -1;
	out[off++] = '\n';
	out[off] = '\0';
	return (int)off;
}

int net_sync_parse_local_spot(const char *line, DxSpot *spot)
{
	char buf[512];
	char *p;

	if (!line || !spot || strncmp(line, "LOCAL_SPOT\t", 11) != 0) return 0;
	memset(spot, 0, sizeof(*spot));
	copy_str(buf, sizeof(buf), line + 11);
	trim_newline(buf);
	p = buf;
	while (p && *p) {
		char *tab = strchr(p, '\t');
		if (tab) *tab = '\0';
		char *eq = strchr(p, '=');
		if (eq) {
			char val[128];
			*eq = '\0';
			net_sync_unescape_val(eq + 1, val, sizeof(val));
			if (strcmp(p, "CALL") == 0) copy_upper_str(spot->call, sizeof(spot->call), val);
			else if (strcmp(p, "FREQ") == 0) spot->freq_khz = parse_double_c(val, NULL);
			else if (strcmp(p, "SPOTTER") == 0) copy_str(spot->spotter, sizeof(spot->spotter), val);
			else if (strcmp(p, "COMM") == 0) copy_str(spot->comment, sizeof(spot->comment), val);
			else if (strcmp(p, "TIME") == 0) copy_str(spot->time_str, sizeof(spot->time_str), val);
			else if (strcmp(p, "BAND") == 0) copy_str(spot->band, sizeof(spot->band), val);
			else if (strcmp(p, "TS") == 0) spot->received_at = (time_t)atoll(val);
		}
		p = tab ? (tab + 1) : NULL;
	}
	if (spot->call[0] == '\0' || spot->freq_khz <= 0.0) return 0;
	return 1;
}
