/**
 * @file rig_cat_debug.c
 * @brief Debug-ringbuffert och tolkning av Hamlibs TX/RX-spårning.
 *
 * Egen mutex så Hamlibs debug-callback aldrig tar CAT-trådens lås.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "rig_cat_internal.h"
#include "util.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

/* Debugringbuffert (egen mutex så debug-callback aldrig deadlockar med g_rig_mutex) */
static pthread_mutex_t g_dbg_mutex = PTHREAD_MUTEX_INITIALIZER;
static RigDebugEntry   g_dbg_ring[RIG_DEBUG_RING_SIZE];
static int             g_dbg_head = 0;
static int             g_dbg_count = 0;
static uint64_t        g_dbg_seq = 0;
static _Atomic int     g_trace_enabled = 0;

/* Tillstånd för sammanslagning av Hamlibs flerradiga TX/RX hex-dumpar */
static RigDebugDir     g_parse_dir = RIG_DIR_INFO;
static unsigned char   g_parse_buf[256];
static size_t          g_parse_len = 0;
static size_t          g_parse_expected = 0;

/**
 * @brief Formaterar aktuell lokal tid som HH:MM:SS.mmm för debugloggen.
 */
static void format_now_hms_ms(char *out, size_t out_sz)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	struct tm tm_now;
	localtime_r(&tv.tv_sec, &tm_now);
	int ms = (int)((tv.tv_usec / 1000) % 1000);
	if (ms < 0) ms = 0;
	snprintf(out, out_sz, "%02d:%02d:%02d.%03d",
		 tm_now.tm_hour % 100, tm_now.tm_min % 100, tm_now.tm_sec % 100, ms);
}

/**
 * @brief Formaterar en rå byte-buffer som en klassisk hexdump-rad ("XX XX ... |ASCII|").
 */
void rig_cat_format_hexdump_line(const unsigned char *bytes, size_t len,
				 size_t width_bytes, int mid_gap, int ascii_gap,
				 char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!bytes || len == 0) return;
	if (width_bytes < len) width_bytes = len;

	size_t pos = 0;
	for (size_t i = 0; i < width_bytes; ++i) {
		if (i > 0 && pos + 1 < out_sz) {
			out[pos++] = ' ';
		}
		if (mid_gap && width_bytes >= 16 && i == 8 && pos + 1 < out_sz) {
			out[pos++] = ' ';
		}
		if (i < len) {
			if (pos + 2 < out_sz) {
				int w = snprintf(out + pos, out_sz - pos, "%02X",
						 (unsigned int)bytes[i]);
				if (w > 0) pos += (size_t)w;
			}
		} else {
			if (pos + 2 < out_sz) {
				out[pos++] = ' ';
				out[pos++] = ' ';
			}
		}
	}

	if (ascii_gap < 1) ascii_gap = 1;
	for (int s = 0; s < ascii_gap && pos + 1 < out_sz; ++s) {
		out[pos++] = ' ';
	}
	if (pos + 1 < out_sz) out[pos++] = '|';
	for (size_t i = 0; i < len && pos + 1 < out_sz; ++i) {
		unsigned char c = bytes[i];
		out[pos++] = (c >= 0x20 && c <= 0x7E) ? (char)c : '.';
	}
	if (pos + 1 < out_sz) out[pos++] = '|';
	out[pos] = '\0';
}

/**
 * @brief Lägger in en ny post i debug-ringbufferten (anroparen måste hålla g_dbg_mutex).
 */
static void debug_push_entry_locked(RigDebugDir dir, const char *text,
				    const unsigned char *raw, size_t raw_len)
{
	if (!text || text[0] == '\0') return;
	int idx = (g_dbg_head + g_dbg_count) % RIG_DEBUG_RING_SIZE;
	if (g_dbg_count == RIG_DEBUG_RING_SIZE) {
		idx = g_dbg_head;
		g_dbg_head = (g_dbg_head + 1) % RIG_DEBUG_RING_SIZE;
	} else {
		g_dbg_count++;
	}
	format_now_hms_ms(g_dbg_ring[idx].time_str, sizeof(g_dbg_ring[idx].time_str));
	g_dbg_ring[idx].dir = dir;
	copy_str(g_dbg_ring[idx].line, sizeof(g_dbg_ring[idx].line), text);
	if (raw && raw_len > 0) {
		size_t copy_len = (raw_len < sizeof(g_dbg_ring[idx].raw)) ?
				  raw_len : sizeof(g_dbg_ring[idx].raw);
		memcpy(g_dbg_ring[idx].raw, raw, copy_len);
		g_dbg_ring[idx].raw_len = copy_len;
	} else {
		g_dbg_ring[idx].raw_len = 0;
	}
	g_dbg_seq++;
}

#ifdef HAVE_HAMLIB
/**
 * @brief Lägger in en ren textrad i debug-ringbufferten (anroparen håller g_dbg_mutex).
 */
static void debug_push_locked(RigDebugDir dir, const char *text)
{
	debug_push_entry_locked(dir, text, NULL, 0);
}

/**
 * @brief Formaterar och loggar en textrad till debug-ringbufferten (trådsäkert).
 */
void debug_log(RigDebugDir dir, const char *fmt, ...)
{
	char buf[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	pthread_mutex_lock(&g_dbg_mutex);
	debug_push_locked(dir, buf);
	pthread_mutex_unlock(&g_dbg_mutex);
}
#endif

/**
 * @brief Skriver ut ackumulerat TX/RX-paket från Hamlibs spårning till ringbufferten.
 */
static void flush_parsed_packet_locked(void)
{
	if (g_parse_len == 0 || (g_parse_dir != RIG_DIR_TX && g_parse_dir != RIG_DIR_RX)) {
		g_parse_len = 0;
		g_parse_expected = 0;
		g_parse_dir = RIG_DIR_INFO;
		return;
	}

	char line[160];
	size_t chunk = (g_parse_len <= 16) ? g_parse_len : 16;
	rig_cat_format_hexdump_line(g_parse_buf, chunk, 16, 1, 2, line, sizeof(line));
	if (line[0] != '\0') {
		debug_push_entry_locked(g_parse_dir, line, g_parse_buf, g_parse_len);
	}

	g_parse_len = 0;
	g_parse_expected = 0;
	g_parse_dir = RIG_DIR_INFO;
}

/**
 * @brief Matar in ett komplett råpaket (TX/RX) direkt i debug-ringbufferten.
 */
void rig_cat_debug_feed_raw_packet(RigDebugDir dir, const unsigned char *bytes, size_t len)
{
	if (!bytes || len == 0) return;
	pthread_mutex_lock(&g_dbg_mutex);
	flush_parsed_packet_locked();
	g_parse_dir = dir;
	g_parse_len = (len < sizeof(g_parse_buf)) ? len : sizeof(g_parse_buf);
	memcpy(g_parse_buf, bytes, g_parse_len);
	g_parse_expected = g_parse_len;
	flush_parsed_packet_locked();
	pthread_mutex_unlock(&g_dbg_mutex);
}

/**
 * @brief Konverterar ett hexadecimalt ASCII-tecken till värdet 0..15, eller -1 vid ogiltigt tecken.
 */
static int hex_val(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

/**
 * @brief Tolkar en rad från Hamlibs debugström och extraherar TX/RX-paket till ringbufferten.
 */
void rig_cat_debug_feed_hamlib_line(const char *line)
{
	if (!line || line[0] == '\0') return;

	pthread_mutex_lock(&g_dbg_mutex);

	/* Detektera "TX N bytes/characters" eller "RX N bytes/characters" från Hamlibs iofunc.c */
	const char *tx_pos = strstr(line, "TX ");
	const char *rx_pos = strstr(line, "RX ");
	if (tx_pos != NULL &&
	    (strstr(tx_pos, "bytes") != NULL || strstr(tx_pos, "characters") != NULL)) {
		flush_parsed_packet_locked();
		int exp = atoi(tx_pos + 3);
		g_parse_dir = RIG_DIR_TX;
		g_parse_expected = (exp > 0) ? ((exp <= (int)sizeof(g_parse_buf)) ? (size_t)exp : sizeof(g_parse_buf)) : 0;
		g_parse_len = 0;
		pthread_mutex_unlock(&g_dbg_mutex);
		return;
	}
	if (rx_pos != NULL &&
	    (strstr(rx_pos, "bytes") != NULL || strstr(rx_pos, "characters") != NULL)) {
		flush_parsed_packet_locked();
		int exp = atoi(rx_pos + 3);
		g_parse_dir = RIG_DIR_RX;
		g_parse_expected = (exp > 0) ? ((exp <= (int)sizeof(g_parse_buf)) ? (size_t)exp : sizeof(g_parse_buf)) : 0;
		g_parse_len = 0;
		pthread_mutex_unlock(&g_dbg_mutex);
		return;
	}

	/* Tolka Hamlib hex-dumprad: "0000    fe fe 94 e0 03 fd    ......" */
	if ((g_parse_dir == RIG_DIR_TX || g_parse_dir == RIG_DIR_RX) &&
	    strlen(line) >= 8 &&
	    isxdigit((unsigned char)line[0]) && isxdigit((unsigned char)line[1]) &&
	    isxdigit((unsigned char)line[2]) && isxdigit((unsigned char)line[3]) &&
	    line[4] == ' ') {
		const char *p = line + 4;
		while (*p == ' ') p++;
		/* Hamlib skriver upp till 16 hex-bytes med 1 mellanslag, sedan >= 2 mellanslag före ASCII */
		int bytes_on_line = 0;
		while (*p != '\0' && bytes_on_line < 16) {
			if (p[0] == ' ' && p[1] == ' ') break;
			if (*p == ' ') {
				p++;
				continue;
			}
			int hi = hex_val(p[0]);
			int lo = hex_val(p[1]);
			if (hi >= 0 && lo >= 0 && (p[2] == ' ' || p[2] == '\0' || p[2] == '\r' || p[2] == '\n')) {
				if (g_parse_len < sizeof(g_parse_buf)) {
					g_parse_buf[g_parse_len++] = (unsigned char)((hi << 4) | lo);
				}
				bytes_on_line++;
				p += 2;
				if (g_parse_expected > 0 && g_parse_len >= g_parse_expected) {
					break;
				}
			} else {
				break;
			}
		}
		if (g_parse_expected == 0 || g_parse_len >= g_parse_expected) {
			flush_parsed_packet_locked();
		}
		pthread_mutex_unlock(&g_dbg_mutex);
		return;
	}

	/* Övriga rader: flusha ev. ofullständigt paket */
	if (g_parse_len > 0) {
		flush_parsed_packet_locked();
	}

	pthread_mutex_unlock(&g_dbg_mutex);
}

#ifdef HAVE_HAMLIB
/**
 * @brief Hamlib-callback som fångar upp bibliotekets logg- och spårningsrader utan att störa ncurses.
 */
int rig_hamlib_debug_cb(enum rig_debug_level_e debug_level,
			       rig_ptr_t user_data,
			       const char *fmt, va_list ap)
{
	(void)user_data;
	char buf[512];
	vsnprintf(buf, sizeof(buf), fmt, ap);

	/* Dela upp flerradiga utskrifter rad för rad */
	char *p = buf;
	while (*p != '\0') {
		char *nl = strchr(p, '\n');
		if (nl) *nl = '\0';
		trim_newline(p);
		if (p[0] != '\0') {
			if (debug_level == RIG_DEBUG_ERR) {
				if (strstr(p, "TX ") == NULL && strstr(p, "RX ") == NULL) {
					debug_log(RIG_DIR_ERROR, "%s", p);
				}
			} else if (atomic_load(&g_trace_enabled)) {
				rig_cat_debug_feed_hamlib_line(p);
			}
		}
		if (!nl) break;
		p = nl + 1;
	}
	return 0;
}

#endif

/**
 * @brief Slår på eller av detaljerad Hamlib-protokollspårning (RIG_DEBUG_TRACE) för debugrutan.
 */
void rig_cat_set_trace_enabled(int enabled)
{
	atomic_store(&g_trace_enabled, enabled ? 1 : 0);

#ifdef HAVE_HAMLIB
	if (g_hl.loaded && g_hl.rig_set_debug) {
		g_hl.rig_set_debug(enabled ? RIG_DEBUG_TRACE : RIG_DEBUG_ERR);
	}
#endif
}

/**
 * @brief Returnerar löpnumret för senaste tillagda posten i debug-ringbufferten.
 */
uint64_t rig_cat_get_debug_seq(void)
{
	pthread_mutex_lock(&g_dbg_mutex);
	uint64_t s = g_dbg_seq;
	pthread_mutex_unlock(&g_dbg_mutex);
	return s;
}

/**
 * @brief Kopierar ut de senaste posterna ur debug-ringbufferten i kronologisk ordning.
 */
int rig_cat_get_debug_entries(RigDebugEntry *out, int max_entries)
{
	if (!out || max_entries <= 0) return 0;
	pthread_mutex_lock(&g_dbg_mutex);
	int take = (g_dbg_count < max_entries) ? g_dbg_count : max_entries;
	int start = g_dbg_count - take;
	for (int i = 0; i < take; ++i) {
		int idx = (g_dbg_head + start + i) % RIG_DEBUG_RING_SIZE;
		out[i] = g_dbg_ring[idx];
	}
	pthread_mutex_unlock(&g_dbg_mutex);
	return take;
}

/**
 * @brief Tömmer debug-ringbufferten (F7 i radioinställningarna).
 */
void rig_cat_clear_debug_entries(void)
{
	pthread_mutex_lock(&g_dbg_mutex);
	g_dbg_head = 0;
	g_dbg_count = 0;
	g_parse_len = 0;
	g_parse_expected = 0;
	g_parse_dir = RIG_DIR_INFO;
	g_dbg_seq++;
	pthread_mutex_unlock(&g_dbg_mutex);
}
