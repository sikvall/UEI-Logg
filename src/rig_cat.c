/**
 * @file rig_cat.c
 * @brief Radiostyrning (CAT) via dynamiskt laddad Hamlib (dlopen), bakgrundstråd och live-debugruta.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "rig_cat.h"
#include "qsolog.h"
#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifdef HAVE_HAMLIB
#include <hamlib/rig.h>
/* Äldre Hamlib (< 4.5, t.ex. 4.3.1 i Ubuntu 22.04) har endast typedef long token_t,
 * medan nyare Hamlib 4.x definierar hamlib_token_t samt #define token_t hamlib_token_t. */
#if !defined(token_t) && !defined(hamlib_token_t)
typedef token_t hamlib_token_t;
#endif
#endif

/* Trådsäkert globalt tillstånd */
static pthread_mutex_t g_rig_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_rig_cond;
static int             g_rig_cond_inited = 0;
static int             g_rig_cond_monotonic = 0;
static pthread_t       g_rig_thread;
static int             g_rig_thread_started = 0;
static _Atomic int     g_rig_running = 0;
#ifdef HAVE_HAMLIB
static int             g_rig_reconfigure = 0;
#endif

static RigConfig       g_rig_cfg;
static RigSnapshot     g_rig_snap;
static int64_t         g_smeter_peak_hold_until_ms = 0;
static int64_t         g_smeter_peak_last_decay_ms = 0;
static int64_t         g_tx_peak_hold_until_ms = 0;
static int64_t         g_tx_peak_last_decay_ms = 0;
static RigSmeterFloor  g_smeter_floor;
#ifdef HAVE_HAMLIB
static int64_t         g_smeter_floor_block_until_ms = 0; /* Brusgolvet matas inte före denna tid (TX/ATU/mute) */
#endif

static int             g_cmd_pending = 0;
static double          g_cmd_freq_hz = 0.0;
static char            g_cmd_mode[16] = "";
static int             g_tune_pending = 0;

/* Debugringbuffert (egen mutex så debug-callback aldrig deadlockar med g_rig_mutex) */
static pthread_mutex_t g_dbg_mutex = PTHREAD_MUTEX_INITIALIZER;
static RigDebugEntry   g_dbg_ring[RIG_DEBUG_RING_SIZE];
static int             g_dbg_head = 0;
static int             g_dbg_count = 0;
static uint64_t        g_dbg_seq = 0;
static _Atomic int     g_trace_enabled = 0;
#ifdef HAVE_HAMLIB
static pthread_mutex_t g_hl_models_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

/* Tillstånd för sammanslagning av Hamlibs flerradiga TX/RX hex-dumpar */
static RigDebugDir     g_parse_dir = RIG_DIR_INFO;
static unsigned char   g_parse_buf[256];
static size_t          g_parse_len = 0;
static size_t          g_parse_expected = 0;

#ifdef HAVE_HAMLIB
/* Dynamiskt laddade Hamlib-symboler via dlopen/dlsym */
typedef RIG *(*fn_rig_init_t)(rig_model_t);
typedef int (*fn_rig_open_t)(RIG *);
typedef int (*fn_rig_close_t)(RIG *);
typedef int (*fn_rig_cleanup_t)(RIG *);
typedef hamlib_token_t (*fn_rig_token_lookup_t)(RIG *, const char *);
typedef int (*fn_rig_set_conf_t)(RIG *, hamlib_token_t, const char *);
typedef int (*fn_rig_get_freq_t)(RIG *, vfo_t, freq_t *);
typedef int (*fn_rig_set_freq_t)(RIG *, vfo_t, freq_t);
typedef int (*fn_rig_get_mode_t)(RIG *, vfo_t, rmode_t *, pbwidth_t *);
typedef int (*fn_rig_set_mode_t)(RIG *, vfo_t, rmode_t, pbwidth_t);
typedef rmode_t (*fn_rig_parse_mode_t)(const char *);
typedef const char *(*fn_rig_strrmode_t)(rmode_t);
typedef void (*fn_rig_set_debug_t)(enum rig_debug_level_e);
typedef vprintf_cb_t (*fn_rig_set_debug_cb_t)(vprintf_cb_t, rig_ptr_t);
typedef int (*fn_rig_load_all_backends_t)(void);
typedef int (*fn_rig_list_foreach_t)(int (*)(const struct rig_caps *, rig_ptr_t), rig_ptr_t);
typedef int (*fn_rig_vfo_op_t)(RIG *, vfo_t, vfo_op_t);
typedef setting_t (*fn_rig_has_get_level_t)(RIG *, setting_t);
typedef int (*fn_rig_get_level_t)(RIG *, vfo_t, setting_t, value_t *);
typedef int (*fn_rig_get_ptt_t)(RIG *, vfo_t, ptt_t *);
typedef int (*fn_rig_power2mW_t)(RIG *, unsigned int *, float, freq_t, rmode_t);
typedef const char *(*fn_rigerror_t)(int);

static struct {
	void                      *dl;
	int                        loaded;
	int                        backends_loaded;
	char                       version[32];
	fn_rig_init_t              rig_init;
	fn_rig_open_t              rig_open;
	fn_rig_close_t             rig_close;
	fn_rig_cleanup_t           rig_cleanup;
	fn_rig_token_lookup_t      rig_token_lookup;
	fn_rig_set_conf_t          rig_set_conf;
	fn_rig_get_freq_t          rig_get_freq;
	fn_rig_set_freq_t          rig_set_freq;
	fn_rig_get_mode_t          rig_get_mode;
	fn_rig_set_mode_t          rig_set_mode;
	fn_rig_parse_mode_t        rig_parse_mode;
	fn_rig_strrmode_t          rig_strrmode;
	fn_rig_set_debug_t         rig_set_debug;
	fn_rig_set_debug_cb_t      rig_set_debug_callback;
	fn_rig_load_all_backends_t rig_load_all_backends;
	fn_rig_list_foreach_t      rig_list_foreach;
	fn_rig_vfo_op_t            rig_vfo_op;
	fn_rig_has_get_level_t     rig_has_get_level;
	fn_rig_get_level_t         rig_get_level;
	fn_rig_get_ptt_t           rig_get_ptt;
	fn_rig_power2mW_t          rig_power2mW;
	fn_rigerror_t              rigerror;
} g_hl;
#endif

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
static void debug_log(RigDebugDir dir, const char *fmt, ...)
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
static int rig_hamlib_debug_cb(enum rig_debug_level_e debug_level,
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

/**
 * @brief Laddar libhamlib.so.4 dynamiskt via dlopen() och slår upp nödvändiga funktionspekare.
 */
static void load_hamlib_runtime(void)
{
	if (g_hl.loaded || g_hl.dl != NULL) return;

	/* Ladda enbart ABI-kompatibel Hamlib 4 (aldrig oversionerad libhamlib.so som kan vara Hamlib 3/5) */
	void *dl = dlopen("libhamlib.so.4", RTLD_LAZY);
	if (!dl) return;

	g_hl.rig_init               = (fn_rig_init_t)dlsym(dl, "rig_init");
	g_hl.rig_open               = (fn_rig_open_t)dlsym(dl, "rig_open");
	g_hl.rig_close              = (fn_rig_close_t)dlsym(dl, "rig_close");
	g_hl.rig_cleanup            = (fn_rig_cleanup_t)dlsym(dl, "rig_cleanup");
	g_hl.rig_token_lookup       = (fn_rig_token_lookup_t)dlsym(dl, "rig_token_lookup");
	g_hl.rig_set_conf           = (fn_rig_set_conf_t)dlsym(dl, "rig_set_conf");
	g_hl.rig_get_freq           = (fn_rig_get_freq_t)dlsym(dl, "rig_get_freq");
	g_hl.rig_set_freq           = (fn_rig_set_freq_t)dlsym(dl, "rig_set_freq");
	g_hl.rig_get_mode           = (fn_rig_get_mode_t)dlsym(dl, "rig_get_mode");
	g_hl.rig_set_mode           = (fn_rig_set_mode_t)dlsym(dl, "rig_set_mode");
	g_hl.rig_parse_mode         = (fn_rig_parse_mode_t)dlsym(dl, "rig_parse_mode");
	g_hl.rig_strrmode           = (fn_rig_strrmode_t)dlsym(dl, "rig_strrmode");
	g_hl.rig_set_debug          = (fn_rig_set_debug_t)dlsym(dl, "rig_set_debug");
	g_hl.rig_set_debug_callback = (fn_rig_set_debug_cb_t)dlsym(dl, "rig_set_debug_callback");
	g_hl.rig_load_all_backends  = (fn_rig_load_all_backends_t)dlsym(dl, "rig_load_all_backends");
	g_hl.rig_list_foreach       = (fn_rig_list_foreach_t)dlsym(dl, "rig_list_foreach");
	g_hl.rig_vfo_op             = (fn_rig_vfo_op_t)dlsym(dl, "rig_vfo_op");
	g_hl.rig_has_get_level      = (fn_rig_has_get_level_t)dlsym(dl, "rig_has_get_level");
	g_hl.rig_get_level          = (fn_rig_get_level_t)dlsym(dl, "rig_get_level");
	g_hl.rig_get_ptt            = (fn_rig_get_ptt_t)dlsym(dl, "rig_get_ptt");
	g_hl.rig_power2mW           = (fn_rig_power2mW_t)dlsym(dl, "rig_power2mW");
	g_hl.rigerror               = (fn_rigerror_t)dlsym(dl, "rigerror");

	if (!g_hl.rig_init || !g_hl.rig_open || !g_hl.rig_close || !g_hl.rig_cleanup ||
	    !g_hl.rig_token_lookup || !g_hl.rig_set_conf ||
	    !g_hl.rig_get_freq || !g_hl.rig_set_freq ||
	    !g_hl.rig_get_mode || !g_hl.rig_set_mode ||
	    !g_hl.rig_parse_mode || !g_hl.rig_strrmode) {
		dlclose(dl);
		memset(&g_hl, 0, sizeof(g_hl));
		return;
	}

	g_hl.dl = dl;
	g_hl.loaded = 1;

	const char **hl_ver = (const char **)dlsym(dl, "hamlib_version2");
	if (hl_ver && *hl_ver) {
		copy_str(g_hl.version, sizeof(g_hl.version), *hl_ver);
	} else {
		copy_str(g_hl.version, sizeof(g_hl.version), "4.x");
	}

	/* Koppla bort stderr-utskrifter så ncurses aldrig skrivs sönder */
	if (g_hl.rig_set_debug_callback) {
		g_hl.rig_set_debug_callback(rig_hamlib_debug_cb, NULL);
	}
	if (g_hl.rig_set_debug) {
		g_hl.rig_set_debug(RIG_DEBUG_ERR);
	}
}
#endif

/**
 * @brief Initierar RigConfig med säkra standardvärden (Icom IC-7300, DTR/RTS Av, 250 ms poll).
 */
void rig_config_init_defaults(RigConfig *cfg)
{
	if (!cfg) return;
	memset(cfg, 0, sizeof(*cfg));
	cfg->enabled          = 0;
	cfg->conn_type        = RIG_CONN_TYPE_SERIAL;
	cfg->model_id         = RIG_MODEL_DEFAULT_IC7300;
	copy_str(cfg->port, sizeof(cfg->port), "/dev/ttyUSB0");
	cfg->baud_rate        = 0;
	cfg->data_bits        = 0;
	cfg->stop_bits        = 0;
	cfg->parity           = RIG_CFG_PARITY_AUTO;
	cfg->handshake        = RIG_CFG_HS_AUTO;
	cfg->dtr_state        = RIG_LINE_OFF;
	cfg->rts_state        = RIG_LINE_OFF;
	cfg->civ_addr[0]      = '\0';
	cfg->poll_ms          = 250;
	cfg->timeout_ms       = 500;
	cfg->extra_conf[0]    = '\0';
	cfg->sync_mode        = RIG_SYNC_MODE_SMART;
	cfg->qsy_on_spot         = 1;
	cfg->spot_auto_mode      = 0;
	cfg->qsy_on_form_edit    = 1;
	cfg->tune_on_band_change = 0;
	cfg->smeter_db_per_s     = RIG_SMETER_DEFAULT_DB_PER_S;
	cfg->smeter_s9_hf_dbm    = RIG_SMETER_IARU_S9_HF_DBM;
	cfg->smeter_s9_vhf_dbm   = RIG_SMETER_IARU_S9_VHF_DBM;
	cfg->smeter_decay_db_sec = RIG_SMETER_DECAY_DB_SEC;
}

/**
 * @brief Returnerar 1 om Hamlib 4 finns inkompilerat och laddat vid körning, annars 0.
 */
int rig_cat_has_hamlib(void)
{
#ifdef HAVE_HAMLIB
	return g_hl.loaded ? 1 : 0;
#else
	return 0;
#endif
}

/**
 * @brief Returnerar versionssträng för laddad Hamlib, eller statusbeskrivning om det saknas.
 */
const char *rig_cat_hamlib_version(void)
{
#ifdef HAVE_HAMLIB
	return g_hl.loaded ? g_hl.version : "saknas";
#else
	return "ej inkompilerad";
#endif
}

/**
 * @brief Kontrollerar om aktuell användare tillhör gruppen dialout (eller uucp) för serieportsåtkomst.
 */
int rig_cat_user_in_dialout(void)
{
	struct group *gr = getgrnam("dialout");
	if (!gr) {
		/* Arch/vissa distros använder uucp istället */
		gr = getgrnam("uucp");
		if (!gr) return 1;
	}
	if (getegid() == gr->gr_gid) return 1;

	int ngroups = getgroups(0, NULL);
	if (ngroups <= 0) return 0;
	gid_t *groups = malloc((size_t)ngroups * sizeof(gid_t));
	if (!groups) return 0;

	int found = 0;
	if (getgroups(ngroups, groups) > 0) {
		for (int i = 0; i < ngroups; ++i) {
			if (groups[i] == gr->gr_gid) {
				found = 1;
				break;
			}
		}
	}
	free(groups);
	return found;
}

/**
 * @brief Returnerar monoton tid i millisekunder för debounce-, peak-hold- och pollningsfönster.
 */
static int64_t rig_now_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
	}
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (int64_t)tv.tv_sec * 1000LL + (int64_t)(tv.tv_usec / 1000);
}

/**
 * @brief Normaliserar dB per S-enhet till giltigt steg (3 eller 6 dB).
 */
static int norm_db_per_s(int db_per_s)
{
	return (db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
}

/**
 * @brief Normaliserar peak-hold återgångshastighet till 3 eller 6 dB/s.
 */
static int norm_decay_db_sec(int decay_db_sec)
{
	return (decay_db_sec == 6) ? 6 : RIG_SMETER_DECAY_DB_SEC;
}

/**
 * @brief Klampning av S-metervärde i dB rel. S9 till [-9 * db_per_s, +60].
 */
static int clamp_smeter_db_step(int db_rel_s9, int db_per_s)
{
	int min_db = -9 * norm_db_per_s(db_per_s);
	if (db_rel_s9 < min_db) return min_db;
	if (db_rel_s9 > RIG_SMETER_MAX_DB) return RIG_SMETER_MAX_DB;
	return db_rel_s9;
}

/**
 * @brief Beräknar kalibrerad S-meternivå (dB rel. S9) utifrån Hamlibs värde, frekvens och användarens S9-referens.
 */
int rig_cat_calibrate_smeter_db(int raw_db_rel_s9, double freq_hz,
				int db_per_s, int s9_hf_dbm, int s9_vhf_dbm)
{
	int is_vhf = (freq_hz >= RIG_SMETER_VHF_FREQ_HZ);
	int iaru_s9 = is_vhf ? RIG_SMETER_IARU_S9_VHF_DBM : RIG_SMETER_IARU_S9_HF_DBM;
	int user_s9 = is_vhf ? s9_vhf_dbm : s9_hf_dbm;
	if (user_s9 < -120 || user_s9 > -40) user_s9 = iaru_s9;
	int signal_dbm = iaru_s9 + raw_db_rel_s9;
	int adj_db = signal_dbm - user_s9;
	return clamp_smeter_db_step(adj_db, db_per_s);
}

/**
 * @brief Formaterar en S-meternivå (dB rel. S9) med angivet dB/S-steg (3 eller 6) till "S0".."S9+60".
 */
void rig_cat_format_smeter_text_ex(int db_rel_s9, int db_per_s, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	int step = norm_db_per_s(db_per_s);
	int db = clamp_smeter_db_step(db_rel_s9, step);
	if (db <= 0) {
		/* S9 = 0 dB, step dB per S-enhet ned till S0 = -9 * step dB */
		int s_unit = 9 + (2 * db - (db < 0 ? step : 0)) / (2 * step);
		if (s_unit < 0) s_unit = 0;
		if (s_unit > 9) s_unit = 9;
		snprintf(out, out_sz, "S%d", s_unit);
	} else {
		snprintf(out, out_sz, "S9+%d", db);
	}
}

/**
 * @brief Formaterar en S-meternivå (dB rel. S9, 6 dB/S) till läsbar text ("S0".."S9", "S9+10".."S9+60").
 */
void rig_cat_format_smeter_text(int db_rel_s9, char *out, size_t out_sz)
{
	rig_cat_format_smeter_text_ex(db_rel_s9, RIG_SMETER_DEFAULT_DB_PER_S, out, out_sz);
}

/**
 * @brief Formaterar en S-meternivå som absolut effekt i dBm utifrån aktiv S9-referens.
 */
void rig_cat_format_smeter_dbm(int db_rel_s9, int s9_ref_dbm, int compact, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	if (s9_ref_dbm < -120 || s9_ref_dbm > -40) s9_ref_dbm = RIG_SMETER_IARU_S9_HF_DBM;
	int dbm = s9_ref_dbm + db_rel_s9;
	if (compact) {
		snprintf(out, out_sz, "%4ddBm", dbm);
	} else {
		snprintf(out, out_sz, "%4d dBm", dbm);
	}
}

/**
 * @brief Formaterar en S-meternivå som "-73 dBm S9" / "-61 dBm S9+12" (dBm följt av S-enhet).
 */
void rig_cat_format_smeter_dbm_s(int db_rel_s9, int s9_ref_dbm, int db_per_s, int compact,
				 char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	char dbm_txt[16], s_txt[16];
	rig_cat_format_smeter_dbm(db_rel_s9, s9_ref_dbm, compact, dbm_txt, sizeof(dbm_txt));
	rig_cat_format_smeter_text_ex(db_rel_s9, db_per_s, s_txt, sizeof(s_txt));
	snprintf(out, out_sz, "%s %s", dbm_txt, s_txt);
}

/**
 * @brief Nollställer brusgolvsfönstret.
 */
void rig_cat_smeter_floor_reset(RigSmeterFloor *fl)
{
	if (!fl) return;
	for (int i = 0; i < RIG_SMETER_FLOOR_WINDOW_SEC; ++i) {
		fl->bucket_min_db[i] = RIG_SMETER_MAX_DB;
		fl->bucket_sec[i] = -1;
	}
}

/**
 * @brief Lägger till ett S-metervärde i brusgolvsfönstret (ett minvärde per sekund).
 *
 * Varje sekund sparar sitt lägsta värde. Även med pågående trafik på kanalen
 * (SSB-tal, CW) innehåller nästan varje sekund pauser där mottagaren ser bruset,
 * så sekundminimat följer brusgolvet i stället för signalen.
 */
void rig_cat_smeter_floor_add(RigSmeterFloor *fl, int cur_db, int64_t now_ms)
{
	if (!fl) return;
	if (now_ms < 0) now_ms = 0;
	int64_t sec = now_ms / 1000LL;
	int idx = (int)(sec % RIG_SMETER_FLOOR_WINDOW_SEC);
	if (fl->bucket_sec[idx] != sec) {
		fl->bucket_sec[idx] = sec;
		fl->bucket_min_db[idx] = cur_db;
	} else if (cur_db < fl->bucket_min_db[idx]) {
		fl->bucket_min_db[idx] = cur_db;
	}
}

/**
 * @brief Beräknar brusgolvet som absolut lägsta uppmätta nivå i det glidande 30 s-fönstret.
 */
int rig_cat_smeter_floor_get(const RigSmeterFloor *fl, int64_t now_ms, int *valid)
{
	if (valid) *valid = 0;
	if (!fl) return RIG_SMETER_MIN_DB;
	if (now_ms < 0) now_ms = 0;
	int64_t sec = now_ms / 1000LL;

	int found = 0;
	int min_db = RIG_SMETER_MAX_DB;
	for (int i = 0; i < RIG_SMETER_FLOOR_WINDOW_SEC; ++i) {
		int64_t bs = fl->bucket_sec[i];
		if (bs < 0 || bs > sec || sec - bs >= RIG_SMETER_FLOOR_WINDOW_SEC) continue;
		if (!found || fl->bucket_min_db[i] < min_db) {
			min_db = fl->bucket_min_db[i];
			found = 1;
		}
	}
	if (!found) return RIG_SMETER_MIN_DB;
	if (valid) *valid = 1;
	return min_db;
}

/**
 * @brief Matar in ett S-metervärde och returnerar aktuellt brusgolv (add + get).
 */
int rig_cat_smeter_floor_push(RigSmeterFloor *fl, int cur_db, int64_t now_ms)
{
	if (!fl) return cur_db;
	rig_cat_smeter_floor_add(fl, cur_db, now_ms);
	int ok = 0;
	int floor_db = rig_cat_smeter_floor_get(fl, now_ms, &ok);
	return ok ? floor_db : cur_db;
}

/**
 * @brief Nollställer 5-punkters medelvärdesfilter för S-meterns sifferavläsning.
 */
void rig_cat_smeter_avg_reset(RigSmeterAvg *avg)
{
	if (!avg) return;
	memset(avg, 0, sizeof(*avg));
}

/**
 * @brief Matar in ett nytt S-metervärde (dB rel. S9) och returnerar avrundat 5-punkters glidande medelvärde.
 */
int rig_cat_smeter_avg_push(RigSmeterAvg *avg, int sample_db)
{
	if (!avg) return sample_db;
	avg->samples[avg->idx] = sample_db;
	avg->idx = (avg->idx + 1) % RIG_SMETER_AVG_SAMPLES;
	if (avg->count < RIG_SMETER_AVG_SAMPLES) {
		avg->count++;
	}
	int sum = 0;
	for (int i = 0; i < avg->count; ++i) {
		sum += avg->samples[i];
	}
	return (avg->count > 0) ? (int)lround((double)sum / (double)avg->count) : sample_db;
}

/**
 * @brief Omvandlar uteffekt i watt till avrundade dBm (1 W = 30 dBm, 100 W = 50 dBm).
 */
int rig_cat_watts_to_dbm(float power_w, int *ok)
{
	if (!isfinite(power_w) || power_w <= 0.0f) {
		if (ok) *ok = 0;
		return 0;
	}
	if (ok) *ok = 1;
	double dbm = 10.0 * log10((double)power_w * 1000.0);
	return (int)lround(dbm);
}

/**
 * @brief Klampning av S-metervärde i dB rel. S9 till [-54, +60].
 */
static int clamp_smeter_db(int db_rel_s9)
{
	return clamp_smeter_db_step(db_rel_s9, RIG_SMETER_DEFAULT_DB_PER_S);
}

/**
 * @brief Uppdaterar peak-hold-tillståndet för S-metern (hålltid + mjukt avklingande i dB/s).
 */
int rig_cat_smeter_peak_update(int cur_db, int *peak_db,
			       int64_t *hold_until_ms, int64_t *last_decay_ms,
			       int64_t now_ms, int hold_ms, int decay_db_per_sec)
{
	int cur = clamp_smeter_db(cur_db);
	if (!peak_db || !hold_until_ms || !last_decay_ms) return cur;
	if (hold_ms < 0) hold_ms = 0;
	if (decay_db_per_sec <= 0) decay_db_per_sec = RIG_SMETER_DECAY_DB_SEC;

	int pk = clamp_smeter_db(*peak_db);
	if (cur >= pk) {
		pk = cur;
		*hold_until_ms = now_ms + hold_ms;
		*last_decay_ms = now_ms + hold_ms;
	} else if (now_ms > *hold_until_ms) {
		if (*last_decay_ms < *hold_until_ms) {
			*last_decay_ms = *hold_until_ms;
		}
		int64_t elapsed = now_ms - *last_decay_ms;
		if (elapsed > 0) {
			int64_t drop = (elapsed * (int64_t)decay_db_per_sec) / 1000LL;
			if (drop > 0) {
				pk -= (int)drop;
				if (pk < cur) {
					pk = cur;
					*last_decay_ms = now_ms;
				} else {
					*last_decay_ms += (drop * 1000LL) / (int64_t)decay_db_per_sec;
				}
			}
		}
	}

	*peak_db = pk;
	return pk;
}

/**
 * @brief Avrundar radions maxeffekt (W) uppåt till ett jämnt, lättläst skalmax.
 */
float rig_cat_snap_tx_max_watts(float max_w)
{
	if (!isfinite(max_w) || max_w <= 0.0f) return 100.0f;
	if (max_w <= 10.0f)  return 10.0f;
	if (max_w <= 25.0f)  return 25.0f;
	if (max_w <= 50.0f)  return 50.0f;
	if (max_w <= 100.0f) return 100.0f;
	if (max_w <= 200.0f) return 200.0f;
	if (max_w <= 500.0f) return 500.0f;
	return 1000.0f;
}

/**
 * @brief Formaterar uteffekt (W eller %) till kompakt text ("0 W", "4.5 W", "82 W", "75%").
 */
void rig_cat_format_tx_power_text(float power_w, int is_pct, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	if (!isfinite(power_w) || power_w < 0.0f) power_w = 0.0f;
	if (is_pct) {
		if (power_w > 100.0f) power_w = 100.0f;
		snprintf(out, out_sz, "%d%%", (int)(power_w + 0.5f));
	} else if (power_w > 0.0f && power_w < 10.0f) {
		char num[32];
		format_double_c(num, sizeof(num), (double)power_w, 1);
		snprintf(out, out_sz, "%s W", num);
	} else {
		snprintf(out, out_sz, "%d W", (int)(power_w + 0.5f));
	}
}

/**
 * @brief Uppdaterar peak-hold-tillståndet för TX-uteffekt (hålltid + mjukt fall 15% av maxskala/s).
 */
float rig_cat_tx_peak_update(float cur_w, float max_w, float *peak_w,
			     int64_t *hold_until_ms, int64_t *last_decay_ms,
			     int64_t now_ms, int hold_ms)
{
	if (!isfinite(cur_w) || cur_w < 0.0f) cur_w = 0.0f;
	if (!isfinite(max_w) || max_w <= 0.0f) max_w = 100.0f;
	if (!peak_w || !hold_until_ms || !last_decay_ms) return cur_w;
	if (hold_ms < 0) hold_ms = 0;

	float pk = (*peak_w < 0.0f || !isfinite(*peak_w)) ? 0.0f : *peak_w;
	if (cur_w >= pk) {
		pk = cur_w;
		*hold_until_ms = now_ms + hold_ms;
		*last_decay_ms = now_ms + hold_ms;
	} else if (now_ms > *hold_until_ms) {
		if (*last_decay_ms < *hold_until_ms) {
			*last_decay_ms = *hold_until_ms;
		}
		int64_t elapsed = now_ms - *last_decay_ms;
		if (elapsed > 0) {
			float decay_per_sec = max_w * 0.15f;
			float drop = ((float)elapsed / 1000.0f) * decay_per_sec;
			if (drop > 0.0f) {
				pk -= drop;
				if (pk < cur_w) pk = cur_w;
				*last_decay_ms = now_ms;
			}
		}
	}

	*peak_w = pk;
	return pk;
}

/**
 * @brief Nollställer 5-punkters medelvärdesfilter för TX-uteffekt.
 */
void rig_cat_tx_avg_reset(RigTxPowerAvg *avg)
{
	if (!avg) return;
	memset(avg, 0, sizeof(*avg));
}

/**
 * @brief Matar in ett nytt TX-effektvärde och returnerar 5-punkters glidande medelvärde.
 */
float rig_cat_tx_avg_push(RigTxPowerAvg *avg, float sample_w)
{
	if (!isfinite(sample_w) || sample_w < 0.0f) sample_w = 0.0f;
	if (!avg) return sample_w;
	avg->samples[avg->idx] = sample_w;
	avg->idx = (avg->idx + 1) % RIG_TX_PWR_AVG_SAMPLES;
	if (avg->count < RIG_TX_PWR_AVG_SAMPLES) {
		avg->count++;
	}
	float sum = 0.0f;
	for (int i = 0; i < avg->count; ++i) {
		sum += avg->samples[i];
	}
	return (avg->count > 0) ? (sum / (float)avg->count) : sample_w;
}

/**
 * @brief Formaterar en frekvens i Hz avrundad till närmaste kHz i formatet MMMM.KKK.
 */
void rig_cat_format_freq_mmmm_kkk(double freq_hz, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	if (!isfinite(freq_hz) || freq_hz <= 0.0) {
		out[0] = '\0';
		return;
	}
	long long khz = llround(freq_hz / 1000.0);
	if (khz < 0) khz = 0;
	snprintf(out, out_sz, "%lld.%03lld", khz / 1000, khz % 1000);
}

/**
 * @brief Returnerar 1 om ett logg-mode är ett digitalt trafiksätt (FT8, FT4, JS8, PSK, DATA m.fl.).
 */
static int is_digital_log_mode(const char *m)
{
	if (!m || m[0] == '\0') return 0;
	if (strcasecmp(m, "FT8") == 0 || strcasecmp(m, "FT4") == 0 ||
	    strcasecmp(m, "JS8") == 0 || strcasecmp(m, "JT65") == 0 ||
	    strcasecmp(m, "JT9") == 0 || strcasecmp(m, "MFSK") == 0 ||
	    strcasecmp(m, "OLIVIA") == 0 || strcasecmp(m, "CONTESTI") == 0 ||
	    strcasecmp(m, "DOMINO") == 0 || strcasecmp(m, "HELL") == 0 ||
	    strcasecmp(m, "SSTV") == 0 || strcasecmp(m, "VARAC") == 0 ||
	    strcasecmp(m, "DATA") == 0 || strcasecmp(m, "DIGI") == 0 ||
	    strcasecmp(m, "PKTUSB") == 0 || strcasecmp(m, "PKTLSB") == 0 ||
	    strncasecmp(m, "PSK", 3) == 0) {
		return 1;
	}
	return 0;
}

/**
 * @brief Översätter Hamlibs rå-mode (t.ex. USB/PKTUSB) till loggbokens trafiksätt enligt synkpolicy.
 */
void rig_cat_map_hamlib_mode_to_log(const char *raw_mode, const char *current_log_mode,
				    int sync_mode_policy, char *out_mode, size_t out_sz)
{
	if (!out_mode || out_sz == 0) return;
	if (!raw_mode || raw_mode[0] == '\0' || sync_mode_policy == RIG_SYNC_MODE_OFF) {
		if (current_log_mode && current_log_mode != out_mode) {
			copy_str(out_mode, out_sz, current_log_mode);
		}
		return;
	}

	if (strcasecmp(raw_mode, "USB") == 0 || strcasecmp(raw_mode, "LSB") == 0) {
		if (sync_mode_policy == RIG_SYNC_MODE_SMART &&
		    current_log_mode != NULL && current_log_mode[0] != '\0') {
			if (strcasecmp(current_log_mode, "R-SSB") == 0 ||
			    strcasecmp(current_log_mode, "RSSB") == 0) {
				copy_str(out_mode, out_sz, "R-SSB");
				return;
			}
			if (strcasecmp(current_log_mode, raw_mode) == 0) {
				copy_str(out_mode, out_sz,
					 strcasecmp(raw_mode, "USB") == 0 ? "USB" : "LSB");
				return;
			}
		}
		copy_str(out_mode, out_sz, "SSB");
	} else if (strcasecmp(raw_mode, "CW") == 0 || strcasecmp(raw_mode, "CWR") == 0) {
		copy_str(out_mode, out_sz, "CW");
	} else if (strcasecmp(raw_mode, "PKTUSB") == 0 || strcasecmp(raw_mode, "PKTLSB") == 0 ||
		   strcasecmp(raw_mode, "DIGU") == 0 || strcasecmp(raw_mode, "DIGL") == 0) {
		if (sync_mode_policy == RIG_SYNC_MODE_SMART && is_digital_log_mode(current_log_mode)) {
			if (current_log_mode != out_mode) {
				copy_str(out_mode, out_sz, current_log_mode);
			}
		} else {
			copy_str(out_mode, out_sz, "DATA");
		}
	} else if (strcasecmp(raw_mode, "RTTY") == 0 || strcasecmp(raw_mode, "RTTYR") == 0) {
		copy_str(out_mode, out_sz, "RTTY");
	} else if (strcasecmp(raw_mode, "FM") == 0 || strcasecmp(raw_mode, "PKTFM") == 0 ||
		   strcasecmp(raw_mode, "WFM") == 0 || strcasecmp(raw_mode, "FMN") == 0) {
		copy_str(out_mode, out_sz, "FM");
	} else if (strcasecmp(raw_mode, "AM") == 0 || strcasecmp(raw_mode, "SAM") == 0 ||
		   strcasecmp(raw_mode, "AMN") == 0) {
		copy_str(out_mode, out_sz, "AM");
	} else {
		copy_str(out_mode, out_sz, raw_mode);
		to_upper_str(out_mode);
	}
}

/**
 * @brief Returnerar 1 om frekvensen ligger inom 60-metersbandet (5.25–5.45 MHz).
 */
static int is_60m_band(double freq_mhz)
{
	return (freq_mhz >= 5.25 && freq_mhz <= 5.45);
}

/**
 * @brief Returnerar standardiserat sidband (USB >= 9 MHz eller 60 m, annars LSB; omvänt vid reversed).
 */
static const char *default_ssb_sideband(double freq_mhz, int reversed)
{
	int normal_usb = (freq_mhz >= 9.0 || is_60m_band(freq_mhz)) ? 1 : 0;
	if (reversed) normal_usb = !normal_usb;
	return normal_usb ? "USB" : "LSB";
}

/**
 * @brief Översätter loggbokens trafiksätt och frekvens till motsvarande Hamlib-mode för QSY.
 */
void rig_cat_map_log_mode_to_rig(const char *log_mode, double freq_mhz,
				 char *out_rig_mode, size_t out_sz)
{
	if (!out_rig_mode || out_sz == 0) return;

	char m[32] = "";
	if (log_mode) {
		copy_str(m, sizeof(m), log_mode);
		trim_str(m);
		to_upper_str(m);
	}

	/* Explicita overrides oavsett frekvens */
	if (strcmp(m, "LSB") == 0) {
		copy_str(out_rig_mode, out_sz, "LSB");
		return;
	}
	if (strcmp(m, "USB") == 0) {
		copy_str(out_rig_mode, out_sz, "USB");
		return;
	}
	if (strcmp(m, "CW") == 0 || strcmp(m, "CWR") == 0) {
		copy_str(out_rig_mode, out_sz, "CW");
		return;
	}
	if (strcmp(m, "FM") == 0 || strcmp(m, "NFM") == 0 || strcmp(m, "WFM") == 0) {
		copy_str(out_rig_mode, out_sz, "FM");
		return;
	}
	if (strcmp(m, "AM") == 0 || strcmp(m, "SAM") == 0) {
		copy_str(out_rig_mode, out_sz, "AM");
		return;
	}
	if (strcmp(m, "RTTY") == 0 || strcmp(m, "RTTYR") == 0) {
		copy_str(out_rig_mode, out_sz, "RTTY");
		return;
	}
	if (is_digital_log_mode(m)) {
		copy_str(out_rig_mode, out_sz, "PKTUSB");
		return;
	}
	if (strcmp(m, "R-SSB") == 0 || strcmp(m, "RSSB") == 0) {
		copy_str(out_rig_mode, out_sz, default_ssb_sideband(freq_mhz, 1));
		return;
	}

	/* SSB, tomt eller okänd fritext -> säker amatörradiokutym kring 9 MHz (60 m = USB) */
	copy_str(out_rig_mode, out_sz, default_ssb_sideband(freq_mhz, 0));
}

/**
 * @brief Kontrollerar skiftlägesokänsligt om word förekommer som helt ord i spotkommentaren.
 */
static int comment_has_word_ci(const char *comment, const char *word)
{
	if (!comment || !word || word[0] == '\0') return 0;
	size_t wlen = strlen(word);
	const char *p = comment;
	while (*p != '\0') {
		if (strncasecmp(p, word, wlen) == 0) {
			int left_ok = (p == comment) || !isalnum((unsigned char)p[-1]);
			int right_ok = (p[wlen] == '\0') || !isalnum((unsigned char)p[wlen]);
			if (left_ok && right_ok) return 1;
		}
		p++;
	}
	return 0;
}

/**
 * @brief Härleder lämpligt radio- och logg-mode utifrån en DX-spots kommentar och/eller bandplan.
 */
int rig_cat_infer_spot_rig_mode(double freq_mhz, const char *spot_comment,
				int allow_bandplan_fallback,
				char *out_rig_mode, size_t out_rig_sz,
				char *out_log_mode, size_t out_log_sz)
{
	if (out_rig_mode && out_rig_sz > 0) out_rig_mode[0] = '\0';
	if (out_log_mode && out_log_sz > 0) out_log_mode[0] = '\0';

	/* Steg 1: Kontrollera explicit mode-information i spotkommentaren */
	if (spot_comment && spot_comment[0] != '\0') {
		const char *rig_m = NULL;
		const char *log_m = NULL;

		if (comment_has_word_ci(spot_comment, "R-SSB") || comment_has_word_ci(spot_comment, "RSSB")) {
			rig_m = default_ssb_sideband(freq_mhz, 1);
			log_m = "R-SSB";
		} else if (comment_has_word_ci(spot_comment, "FT8")) {
			rig_m = "PKTUSB"; log_m = "FT8";
		} else if (comment_has_word_ci(spot_comment, "FT4")) {
			rig_m = "PKTUSB"; log_m = "FT4";
		} else if (comment_has_word_ci(spot_comment, "JS8")) {
			rig_m = "PKTUSB"; log_m = "JS8";
		} else if (comment_has_word_ci(spot_comment, "PSK31")) {
			rig_m = "PKTUSB"; log_m = "PSK31";
		} else if (comment_has_word_ci(spot_comment, "PSK")) {
			rig_m = "PKTUSB"; log_m = "PSK";
		} else if (comment_has_word_ci(spot_comment, "RTTY")) {
			rig_m = "RTTY"; log_m = "RTTY";
		} else if (comment_has_word_ci(spot_comment, "CW")) {
			rig_m = "CW"; log_m = "CW";
		} else if (comment_has_word_ci(spot_comment, "USB")) {
			rig_m = "USB"; log_m = "USB";
		} else if (comment_has_word_ci(spot_comment, "LSB")) {
			rig_m = "LSB"; log_m = "LSB";
		} else if (comment_has_word_ci(spot_comment, "SSB")) {
			rig_m = default_ssb_sideband(freq_mhz, 0);
			log_m = "SSB";
		} else if (comment_has_word_ci(spot_comment, "FM")) {
			rig_m = "FM"; log_m = "FM";
		} else if (comment_has_word_ci(spot_comment, "AM")) {
			rig_m = "AM"; log_m = "AM";
		} else if (comment_has_word_ci(spot_comment, "DIGI") || comment_has_word_ci(spot_comment, "DATA")) {
			rig_m = "PKTUSB"; log_m = "DATA";
		}

		if (rig_m != NULL) {
			if (out_rig_mode && out_rig_sz > 0) copy_str(out_rig_mode, out_rig_sz, rig_m);
			if (out_log_mode && out_log_sz > 0) copy_str(out_log_mode, out_log_sz, log_m);
			return 1;
		}
	}

	if (!allow_bandplan_fallback || freq_mhz <= 0.0) {
		return 0;
	}

	/* Steg 2: Valfri IARU Region 1 bandplansfallback */
	const char *rig_m = default_ssb_sideband(freq_mhz, 0);
	const char *log_m = "SSB";

	if (freq_mhz >= 1.800 && freq_mhz <= 2.000) {
		if (freq_mhz <= 1.838) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 1.843) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "LSB"; log_m = "SSB"; }
	} else if (freq_mhz >= 3.500 && freq_mhz <= 3.800) {
		if (freq_mhz <= 3.570) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 3.600) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "LSB"; log_m = "SSB"; }
	} else if (is_60m_band(freq_mhz)) {
		if (freq_mhz <= 5.354) { rig_m = "CW"; log_m = "CW"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 7.000 && freq_mhz <= 7.200) {
		if (freq_mhz <= 7.040) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 7.080) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "LSB"; log_m = "SSB"; }
	} else if (freq_mhz >= 10.100 && freq_mhz <= 10.150) {
		if (freq_mhz <= 10.130) { rig_m = "CW"; log_m = "CW"; }
		else { rig_m = "PKTUSB"; log_m = "DATA"; }
	} else if (freq_mhz >= 14.000 && freq_mhz <= 14.350) {
		if (freq_mhz <= 14.070) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 14.100) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 18.068 && freq_mhz <= 18.168) {
		if (freq_mhz <= 18.095) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 18.110) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 21.000 && freq_mhz <= 21.450) {
		if (freq_mhz <= 21.070) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 21.149) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 24.890 && freq_mhz <= 24.990) {
		if (freq_mhz <= 24.915) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 24.929) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 28.000 && freq_mhz <= 29.700) {
		if (freq_mhz <= 28.070) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 28.190) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else if (freq_mhz >= 29.510) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 50.000 && freq_mhz <= 52.000) {
		if (freq_mhz <= 50.100) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz >= 51.000) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 144.000 && freq_mhz <= 146.000) {
		if (freq_mhz <= 144.150) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz >= 145.000) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 430.000 && freq_mhz <= 440.000) {
		if (freq_mhz >= 433.000) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	}

	if (out_rig_mode && out_rig_sz > 0) copy_str(out_rig_mode, out_rig_sz, rig_m);
	if (out_log_mode && out_log_sz > 0) copy_str(out_log_mode, out_log_sz, log_m);
	return 1;
}

#ifdef HAVE_HAMLIB
typedef struct {
	RigModelInfo *items;
	int           count;
	int           cap;
} ModelCollector;

/**
 * @brief Callback till rig_list_foreach() som samlar in alla stödda Hamlib-radiomodeller.
 */
static int collect_model_cb(const struct rig_caps *caps, rig_ptr_t data)
{
	if (!caps || !data) return 1;
	ModelCollector *mc = (ModelCollector *)data;
	if (mc->count >= mc->cap) {
		int ncap = (mc->cap == 0) ? 512 : mc->cap * 2;
		RigModelInfo *narr = realloc(mc->items, (size_t)ncap * sizeof(RigModelInfo));
		if (!narr) return 0;
		mc->items = narr;
		mc->cap = ncap;
	}
	mc->items[mc->count].model_id = (int)caps->rig_model;
	copy_str(mc->items[mc->count].mfg_name, sizeof(mc->items[0].mfg_name),
		 caps->mfg_name ? caps->mfg_name : "");
	copy_str(mc->items[mc->count].model_name, sizeof(mc->items[0].model_name),
		 caps->model_name ? caps->model_name : "");
	mc->count++;
	return 1;
}

/**
 * @brief Sorteringsfunktion för qsort() på modellistan (IC-7300, rigctld och flrig högst upp).
 */
static int cmp_rig_models(const void *a, const void *b)
{
	const RigModelInfo *ma = (const RigModelInfo *)a;
	const RigModelInfo *mb = (const RigModelInfo *)b;
	/* Lägg IC-7300, rigctld och flrig högst upp som snabbval */
	int pa = (ma->model_id == RIG_MODEL_DEFAULT_IC7300) ? 0 :
		 (ma->model_id == RIG_MODEL_ID_NETRIGCTL) ? 1 :
		 (ma->model_id == RIG_MODEL_ID_FLRIG) ? 2 : 3;
	int pb = (mb->model_id == RIG_MODEL_DEFAULT_IC7300) ? 0 :
		 (mb->model_id == RIG_MODEL_ID_NETRIGCTL) ? 1 :
		 (mb->model_id == RIG_MODEL_ID_FLRIG) ? 2 : 3;
	if (pa != pb) return pa - pb;
	int c = strcasecmp(ma->mfg_name, mb->mfg_name);
	if (c != 0) return c;
	return strcasecmp(ma->model_name, mb->model_name);
}
#endif

/**
 * @brief Returnerar en nyallokerad, sorterad lista med alla tillgängliga Hamlib-radiomodeller.
 */
int rig_cat_list_models(RigModelInfo **out_list, int *out_count)
{
	if (!out_list || !out_count) return -1;
	*out_list = NULL;
	*out_count = 0;

#ifdef HAVE_HAMLIB
	if (!g_hl.loaded || !g_hl.rig_load_all_backends || !g_hl.rig_list_foreach) {
		return -1;
	}
	pthread_mutex_lock(&g_hl_models_mutex);
	if (!g_hl.backends_loaded) {
		g_hl.rig_load_all_backends();
		g_hl.backends_loaded = 1;
	}
	ModelCollector mc = { NULL, 0, 0 };
	g_hl.rig_list_foreach(collect_model_cb, &mc);
	pthread_mutex_unlock(&g_hl_models_mutex);
	if (mc.count > 1) {
		qsort(mc.items, (size_t)mc.count, sizeof(RigModelInfo), cmp_rig_models);
	}
	*out_list = mc.items;
	*out_count = mc.count;
	return 0;
#else
	return -1;
#endif
}

/**
 * @brief Slår upp läsbart tillverkar- och modellnamn för angivet Hamlib-modell-ID.
 */
void rig_cat_lookup_model_name(int model_id, char *out_buf, size_t out_sz)
{
	if (!out_buf || out_sz == 0) return;
	if (model_id == RIG_MODEL_DEFAULT_IC7300) {
		copy_str(out_buf, out_sz, "Icom IC-7300");
		return;
	}
	if (model_id == RIG_MODEL_ID_NETRIGCTL) {
		copy_str(out_buf, out_sz, "Hamlib rigctld (TCP)");
		return;
	}
	if (model_id == RIG_MODEL_ID_FLRIG) {
		copy_str(out_buf, out_sz, "flrig (TCP)");
		return;
	}
	if (model_id == RIG_MODEL_ID_DUMMY) {
		copy_str(out_buf, out_sz, "Hamlib Dummy");
		return;
	}

	RigModelInfo *list = NULL;
	int count = 0;
	if (rig_cat_list_models(&list, &count) == 0 && list != NULL) {
		for (int i = 0; i < count; ++i) {
			if (list[i].model_id == model_id) {
				snprintf(out_buf, out_sz, "%s %s", list[i].mfg_name, list[i].model_name);
				free(list);
				return;
			}
		}
		free(list);
	}
	snprintf(out_buf, out_sz, "Modell #%d", model_id);
}

/**
 * @brief Hittar motsvarande stabil /dev/serial/by-id/-länk för en öppen serieport
 * (t.ex. /dev/ttyUSB0) så att återanslutning och låsning matchar även om Linux byter ttyUSB-nummer.
 */
static void find_by_id_for_port(const char *port, char *out, size_t out_sz)
{
	if (!port || port[0] != '/' || !out || out_sz == 0) return;
	if (strncmp(port, "/dev/serial/by-id/", 18) == 0) {
		copy_str(out, out_sz, port);
		return;
	}
	struct stat target_st;
	if (stat(port, &target_st) != 0) return;

	DIR *d = opendir("/dev/serial/by-id");
	if (!d) return;
	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.') continue;
		char cand[PATH_MAX];
		snprintf(cand, sizeof(cand), "/dev/serial/by-id/%s", de->d_name);
		struct stat cst;
		if (stat(cand, &cst) == 0 && cst.st_rdev == target_st.st_rdev) {
			copy_str(out, out_sz, cand);
			break;
		}
	}
	closedir(d);
}

/**
 * @brief Beräknar 64-bitars FNV-1a-hash för stabila och filnamnssäkra serieportsnycklar.
 */
static uint64_t fnv1a64_str(const char *s)
{
	uint64_t h = 14695981039346656037ULL;
	if (!s) return h;
	while (*s != '\0') {
		h ^= (uint64_t)(unsigned char)(*s++);
		h *= 1099511628211ULL;
	}
	return h;
}

/**
 * @brief Normaliserar en TCP-slutpunkt (host:port) för rigctld eller flrig till ett säkert låsfilsnamn.
 */
static void build_tcp_lock_key(const char *prefix, const char *addr_in, int default_port,
			       char *out, size_t out_sz)
{
	char raw[256] = "";
	char host[128] = "127.0.0.1";
	int port = default_port;

	if (addr_in) {
		copy_str(raw, sizeof(raw), addr_in);
		trim_str(raw);
	}

	if (raw[0] == '[') {
		char *rb = strchr(raw + 1, ']');
		if (rb) {
			size_t hlen = (size_t)(rb - (raw + 1));
			if (hlen >= sizeof(host)) hlen = sizeof(host) - 1;
			memcpy(host, raw + 1, hlen);
			host[hlen] = '\0';
			if (rb[1] == ':' && isdigit((unsigned char)rb[2])) {
				int p = atoi(rb + 2);
				if (p > 0 && p <= 65535) port = p;
			}
		}
	} else if (raw[0] != '\0') {
		int colons = 0;
		const char *last_colon = NULL;
		int all_digits = 1;
		for (const char *c = raw; *c != '\0'; ++c) {
			if (*c == ':') {
				colons++;
				last_colon = c;
				all_digits = 0;
			} else if (!isdigit((unsigned char)*c)) {
				all_digits = 0;
			}
		}
		if (colons == 0) {
			if (all_digits) {
				int p = atoi(raw);
				if (p > 0 && p <= 65535) port = p;
			} else {
				copy_str(host, sizeof(host), raw);
			}
		} else if (colons == 1 && last_colon != NULL) {
			size_t hlen = (size_t)(last_colon - raw);
			if (hlen == 0) {
				copy_str(host, sizeof(host), "127.0.0.1");
			} else {
				if (hlen >= sizeof(host)) hlen = sizeof(host) - 1;
				memcpy(host, raw, hlen);
				host[hlen] = '\0';
			}
			if (isdigit((unsigned char)last_colon[1])) {
				int p = atoi(last_colon + 1);
				if (p > 0 && p <= 65535) port = p;
			}
		} else {
			copy_str(host, sizeof(host), raw);
		}
	}

	trim_str(host);
	for (char *c = host; *c != '\0'; ++c) {
		*c = (char)tolower((unsigned char)*c);
	}
	if (host[0] == '\0' ||
	    strcmp(host, "localhost") == 0 ||
	    strcmp(host, "localhost.") == 0 ||
	    strcmp(host, "::1") == 0 ||
	    strcmp(host, "0:0:0:0:0:0:0:1") == 0) {
		copy_str(host, sizeof(host), "127.0.0.1");
	}
	for (char *c = host; *c != '\0'; ++c) {
		unsigned char uc = (unsigned char)*c;
		if (!isalnum(uc) && uc != '.' && uc != '-') {
			*c = '_';
		}
	}
	host[64] = '\0';
	snprintf(out, out_sz, "cat-%s-%s-%d.lock", prefix, host, port);
}

void rig_cat_build_lock_keys(const RigConfig *cfg, const char *active_or_try_port,
			     const char *fallback_by_id,
			     char *out_id_name, size_t id_sz,
			     char *out_dev_name, size_t dev_sz)
{
	if (out_id_name && id_sz > 0) out_id_name[0] = '\0';
	if (out_dev_name && dev_sz > 0) out_dev_name[0] = '\0';
	if (!cfg || !out_id_name || id_sz == 0) return;

	const char *p = (active_or_try_port && active_or_try_port[0] != '\0') ?
			active_or_try_port : cfg->port;

	if (cfg->conn_type == RIG_CONN_TYPE_RIGCTLD ||
	    (cfg->conn_type == RIG_CONN_TYPE_SERIAL && cfg->model_id == RIG_MODEL_ID_NETRIGCTL)) {
		build_tcp_lock_key("rigctld", p, 4532, out_id_name, id_sz);
		return;
	}
	if (cfg->conn_type == RIG_CONN_TYPE_FLRIG ||
	    (cfg->conn_type == RIG_CONN_TYPE_SERIAL && cfg->model_id == RIG_MODEL_ID_FLRIG)) {
		build_tcp_lock_key("flrig", p, 12345, out_id_name, id_sz);
		return;
	}
	if (cfg->model_id == RIG_MODEL_ID_DUMMY) {
		copy_str(out_id_name, id_sz, "cat-dummy.lock");
		return;
	}

	char port_clean[256] = "";
	if (p) {
		copy_str(port_clean, sizeof(port_clean), p);
		trim_str(port_clean);
	}
	if (port_clean[0] == '\0') {
		copy_str(port_clean, sizeof(port_clean), "/dev/ttyUSB0");
	}

	char by_id[PATH_MAX] = "";
	if (strncmp(port_clean, "/dev/serial/by-id/", 18) == 0) {
		copy_str(by_id, sizeof(by_id), port_clean);
	} else {
		find_by_id_for_port(port_clean, by_id, sizeof(by_id));
		if (by_id[0] == '\0' && fallback_by_id &&
		    strncmp(fallback_by_id, "/dev/serial/by-id/", 18) == 0) {
			copy_str(by_id, sizeof(by_id), fallback_by_id);
		}
	}

	char resolved[PATH_MAX] = "";
	const char *id_str = port_clean;
	if (by_id[0] != '\0') {
		id_str = by_id;
	} else if (realpath(port_clean, resolved) != NULL) {
		id_str = resolved;
	}

	uint64_t h = fnv1a64_str(id_str);
	snprintf(out_id_name, id_sz, "cat-serid-%016llx.lock", (unsigned long long)h);

	if (out_dev_name && dev_sz > 0) {
		struct stat st;
		if (stat(port_clean, &st) == 0) {
			if (S_ISCHR(st.st_mode)) {
				snprintf(out_dev_name, dev_sz, "cat-serdev-chr-%llx.lock",
					 (unsigned long long)st.st_rdev);
			} else {
				snprintf(out_dev_name, dev_sz, "cat-serdev-ino-%llx-%llx.lock",
					 (unsigned long long)st.st_dev,
					 (unsigned long long)st.st_ino);
			}
		}
	}
}

int rig_cat_try_lock_name(const char *lock_name, const char *port_label,
			  int *out_fd, long *out_owner_pid)
{
	if (out_fd) *out_fd = -1;
	if (out_owner_pid) *out_owner_pid = 0;
	if (!lock_name || lock_name[0] == '\0' || !out_fd) return -1;
	if (strchr(lock_name, '/') != NULL || strstr(lock_name, "..") != NULL) return -1;

	ensure_app_data_dir();
	char locks_dir[PATH_MAX];
	build_app_data_path("locks", locks_dir, sizeof(locks_dir));
	(void)mkdir(locks_dir, 0700);
	(void)chmod(locks_dir, 0700);

	char lock_path[PATH_MAX];
	int plen = snprintf(lock_path, sizeof(lock_path), "%s/%s", locks_dir, lock_name);
	if (plen <= 0 || (size_t)plen >= sizeof(lock_path)) return -1;

	int flags = O_RDWR | O_CREAT | O_CLOEXEC;
#ifdef O_NOFOLLOW
	flags |= O_NOFOLLOW;
#endif
	int fd = open(lock_path, flags, 0600);
	if (fd < 0) return -1;

	if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
		int e = errno;
		if (e == EWOULDBLOCK || e == EAGAIN) {
			char buf[128];
			ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
			if (n > 0) {
				buf[n] = '\0';
				const char *pid_pos = strstr(buf, "pid=");
				if (pid_pos != NULL && out_owner_pid != NULL) {
					long pid = strtol(pid_pos + 4, NULL, 10);
					if (pid > 0) *out_owner_pid = pid;
				}
			}
			close(fd);
			return 1;
		}
		close(fd);
		return -1;
	}

	if (ftruncate(fd, 0) == 0) {
		char meta[320];
		int mlen = snprintf(meta, sizeof(meta), "pid=%ld\nport=%s\n",
				    (long)getpid(),
				    (port_label && port_label[0]) ? port_label : "-");
		if (mlen > 0) {
			if ((size_t)mlen >= sizeof(meta)) mlen = (int)(sizeof(meta) - 1);
			ssize_t wn = pwrite(fd, meta, (size_t)mlen, 0);
			(void)wn;
		}
	}
	*out_fd = fd;
	return 0;
}

void rig_cat_unlock_fd(int *fd_ptr)
{
	if (!fd_ptr || *fd_ptr < 0) return;
	if (ftruncate(*fd_ptr, 0) < 0) {
		/* Best-effort rensning av metadata före upplåsning */
	}
	(void)flock(*fd_ptr, LOCK_UN);
	close(*fd_ptr);
	*fd_ptr = -1;
}

#ifdef HAVE_HAMLIB
/**
 * @brief Sätter en enskild nyckel/värde-parameter i Hamlib via rig_token_lookup/rig_set_conf.
 */
static void apply_conf_str(RIG *rig, const char *key, const char *val)
{
	if (!rig || !key || !val || val[0] == '\0') return;
	hamlib_token_t tok = g_hl.rig_token_lookup(rig, key);
	if (tok != RIG_CONF_END) {
		g_hl.rig_set_conf(rig, tok, val);
	}
}

/**
 * @brief Tolkar och applicerar kommaseparerade nyckel=värde-par ur cfg->extra_conf.
 */
static void apply_extra_conf(RIG *rig, const char *extra)
{
	if (!rig || !extra || extra[0] == '\0') return;
	char copy[128];
	copy_str(copy, sizeof(copy), extra);
	char *saveptr = NULL;
	char *tok = strtok_r(copy, ",", &saveptr);
	while (tok) {
		char *eq = strchr(tok, '=');
		if (eq) {
			*eq = '\0';
			char *k = tok;
			char *v = eq + 1;
			trim_str(k);
			trim_str(v);
			if (k[0] != '\0' && v[0] != '\0') {
				apply_conf_str(rig, k, v);
			}
		}
		tok = strtok_r(NULL, ",", &saveptr);
	}
}

/**
 * @brief Initierar, konfigurerar (serieport, baudrate, CI-V, DTR/RTS) och öppnar en Hamlib-radio.
 */
static RIG *open_rig_from_config(const RigConfig *cfg, char *err_buf, size_t err_sz, int *perm_denied_out)
{
	if (perm_denied_out) *perm_denied_out = 0;
	if (!g_hl.loaded || !cfg) {
		copy_str(err_buf, err_sz, "Hamlib saknas");
		return NULL;
	}

	int eff_model = cfg->model_id;
	if (cfg->conn_type == RIG_CONN_TYPE_RIGCTLD) {
		eff_model = RIG_MODEL_ID_NETRIGCTL;
	} else if (cfg->conn_type == RIG_CONN_TYPE_FLRIG) {
		eff_model = RIG_MODEL_ID_FLRIG;
	}
	if (eff_model <= 0) eff_model = RIG_MODEL_DEFAULT_IC7300;

	/* Kontrollera skriv/läsrättighet i förväg för tydligt dialout-felmeddelande */
	if (cfg->conn_type == RIG_CONN_TYPE_SERIAL && cfg->port[0] == '/' &&
	    eff_model != RIG_MODEL_ID_DUMMY) {
		if (access(cfg->port, F_OK) == 0 && access(cfg->port, R_OK | W_OK) != 0 && errno == EACCES) {
			if (perm_denied_out) *perm_denied_out = 1;
			const char *usr = getenv("USER");
			snprintf(err_buf, err_sz, "Åtkomst nekad (%.32s). Kör: sudo usermod -aG dialout %.24s && newgrp dialout",
				 cfg->port, (usr && usr[0]) ? usr : "USERNAME");
			return NULL;
		}
	}

	RIG *rig = g_hl.rig_init((rig_model_t)eff_model);
	if (!rig) {
		snprintf(err_buf, err_sz, "rig_init misslyckades för modell %d", eff_model);
		return NULL;
	}

	if (cfg->port[0] != '\0' && eff_model != RIG_MODEL_ID_DUMMY) {
		apply_conf_str(rig, "rig_pathname", cfg->port);
	}

	char num_buf[32];
	int tmo = (cfg->timeout_ms > 0) ? cfg->timeout_ms : 500;
	snprintf(num_buf, sizeof(num_buf), "%d", tmo);
	apply_conf_str(rig, "timeout", num_buf);
	apply_conf_str(rig, "retry", "1");
	/* Stäng av Hamlib-cache så bortkopplad USB-kabel märks direkt */
	apply_conf_str(rig, "cache_timeout", "0");

	if (cfg->conn_type == RIG_CONN_TYPE_SERIAL && eff_model != RIG_MODEL_ID_DUMMY) {
		if (cfg->baud_rate > 0) {
			snprintf(num_buf, sizeof(num_buf), "%d", cfg->baud_rate);
			apply_conf_str(rig, "serial_speed", num_buf);
		}
		if (cfg->data_bits == 7 || cfg->data_bits == 8) {
			snprintf(num_buf, sizeof(num_buf), "%d", cfg->data_bits);
			apply_conf_str(rig, "data_bits", num_buf);
		}
		if (cfg->stop_bits == 1 || cfg->stop_bits == 2) {
			snprintf(num_buf, sizeof(num_buf), "%d", cfg->stop_bits);
			apply_conf_str(rig, "stop_bits", num_buf);
		}
		if (cfg->parity == RIG_CFG_PARITY_NONE) apply_conf_str(rig, "serial_parity", "None");
		else if (cfg->parity == RIG_CFG_PARITY_EVEN) apply_conf_str(rig, "serial_parity", "Even");
		else if (cfg->parity == RIG_CFG_PARITY_ODD) apply_conf_str(rig, "serial_parity", "Odd");

		if (cfg->handshake == RIG_CFG_HS_NONE) apply_conf_str(rig, "serial_handshake", "None");
		else if (cfg->handshake == RIG_CFG_HS_HARDWARE) apply_conf_str(rig, "serial_handshake", "Hardware");
		else if (cfg->handshake == RIG_CFG_HS_XONXOFF) apply_conf_str(rig, "serial_handshake", "XONXOFF");

		if (cfg->dtr_state == RIG_LINE_OFF) apply_conf_str(rig, "dtr_state", "OFF");
		else if (cfg->dtr_state == RIG_LINE_ON) apply_conf_str(rig, "dtr_state", "ON");

		if (cfg->handshake != RIG_CFG_HS_HARDWARE) {
			if (cfg->rts_state == RIG_LINE_OFF) apply_conf_str(rig, "rts_state", "OFF");
			else if (cfg->rts_state == RIG_LINE_ON) apply_conf_str(rig, "rts_state", "ON");
		}

		if (cfg->civ_addr[0] != '\0') {
			/* Icom CI-V-adresser anges alltid i hex (t.ex. "94", "94h", "0x94", "A4") */
			const char *p = cfg->civ_addr;
			while (*p == ' ' || *p == '\t') p++;
			if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
			char hexbuf[16];
			size_t hi = 0;
			while (*p != '\0' && hi + 1 < sizeof(hexbuf)) {
				if (*p == 'h' || *p == 'H' || *p == ' ' || *p == '\t') break;
				hexbuf[hi++] = *p++;
			}
			hexbuf[hi] = '\0';
			char *endp = NULL;
			unsigned long addr = strtoul(hexbuf, &endp, 16);
			if (endp != hexbuf && *endp == '\0' && addr > 0 && addr <= 0xFF) {
				char civ_norm[16];
				snprintf(civ_norm, sizeof(civ_norm), "0x%02lX", addr);
				apply_conf_str(rig, "civaddr", civ_norm);
			} else {
				apply_conf_str(rig, "civaddr", cfg->civ_addr);
			}
		}
	}

	apply_extra_conf(rig, cfg->extra_conf);

	int rc = g_hl.rig_open(rig);
	int saved_errno = errno;
	if (rc != RIG_OK) {
		const char *hl_err = g_hl.rigerror ? g_hl.rigerror(rc) : "rig_open fel";
		if (rc == -RIG_EIO &&
		    (saved_errno == EACCES ||
		     (cfg->conn_type == RIG_CONN_TYPE_SERIAL && cfg->port[0] == '/' &&
		      access(cfg->port, R_OK | W_OK) != 0 && errno == EACCES))) {
			if (perm_denied_out) *perm_denied_out = 1;
		}
		if (saved_errno == EBUSY) {
			snprintf(err_buf, err_sz, "Serieporten är upptagen av annat program (%.40s)",
				 cfg->port[0] ? cfg->port : "-");
		} else {
			snprintf(err_buf, err_sz, "Kunde inte öppna radio (%.40s): %.56s",
				 cfg->port[0] ? cfg->port : "-", hl_err);
		}
		trim_newline(err_buf);
		g_hl.rig_cleanup(rig);
		return NULL;
	}

	return rig;
}

/**
 * @brief Returnerar monoton tid i millisekunder för debounce- och pollningsfönster.
 */
static long long now_ms(void)
{
	return (long long)rig_now_ms();
}

/**
 * @brief Säkerställer att CAT-tråden håller exklusiva kärnlås för aktuell konfiguration.
 * @return 0 om låsen hålls, 1 om en annan lokal UEI-Logg-instans håller låset (*out_owner_pid sätts).
 */
static int sync_thread_cat_locks(const RigConfig *cfg, const char *try_port,
				 const char *fallback_by_id,
				 int *held_id_fd, char *held_id_key, size_t id_key_sz,
				 int *held_dev_fd, char *held_dev_key, size_t dev_key_sz,
				 long *out_owner_pid)
{
	if (out_owner_pid) *out_owner_pid = 0;

	char want_id[128] = "";
	char want_dev[128] = "";
	rig_cat_build_lock_keys(cfg, try_port, fallback_by_id,
				want_id, sizeof(want_id),
				want_dev, sizeof(want_dev));

	const char *label = (try_port && try_port[0] != '\0') ? try_port : cfg->port;

	if (*held_dev_fd >= 0 && strcmp(held_dev_key, want_dev) != 0) {
		rig_cat_unlock_fd(held_dev_fd);
		held_dev_key[0] = '\0';
	}

	if (*held_id_fd >= 0 && strcmp(held_id_key, want_id) != 0) {
		if (want_id[0] == '\0') {
			rig_cat_unlock_fd(held_id_fd);
			held_id_key[0] = '\0';
		} else {
			int new_fd = -1;
			long owner = 0;
			int rc = rig_cat_try_lock_name(want_id, label, &new_fd, &owner);
			rig_cat_unlock_fd(held_id_fd);
			held_id_key[0] = '\0';
			if (rc == 1) {
				rig_cat_unlock_fd(held_dev_fd);
				held_dev_key[0] = '\0';
				if (out_owner_pid) *out_owner_pid = owner;
				return 1;
			}
			if (rc == 0 && new_fd >= 0) {
				*held_id_fd = new_fd;
				copy_str(held_id_key, id_key_sz, want_id);
			}
		}
	} else if (*held_id_fd < 0 && want_id[0] != '\0') {
		long owner = 0;
		int rc = rig_cat_try_lock_name(want_id, label, held_id_fd, &owner);
		if (rc == 1) {
			rig_cat_unlock_fd(held_dev_fd);
			held_dev_key[0] = '\0';
			if (out_owner_pid) *out_owner_pid = owner;
			return 1;
		}
		if (rc == 0 && *held_id_fd >= 0) {
			copy_str(held_id_key, id_key_sz, want_id);
		}
	}

	if (*held_dev_fd < 0 && want_dev[0] != '\0' && strcmp(want_dev, held_id_key) != 0) {
		long owner = 0;
		int rc = rig_cat_try_lock_name(want_dev, label, held_dev_fd, &owner);
		if (rc == 1) {
			rig_cat_unlock_fd(held_id_fd);
			held_id_key[0] = '\0';
			if (out_owner_pid) *out_owner_pid = owner;
			return 1;
		}
		if (rc == 0 && *held_dev_fd >= 0) {
			copy_str(held_dev_key, dev_key_sz, want_dev);
		}
	}

	return 0;
}

static int rig_sleep_interruptible_ms(int total_ms)
{
	int rem = total_ms;
	while (rem > 0) {
		if (!atomic_load(&g_rig_running)) return 0;
		int step = (rem > 25) ? 25 : rem;
		usleep((useconds_t)step * 1000U);
		rem -= step;
	}
	return atomic_load(&g_rig_running) ? 1 : 0;
}

/**
 * @brief Spärrar inmatning till brusgolvet fram till until_ms (förlänger, kortar aldrig).
 */
static void smeter_floor_block(int64_t until_ms)
{
	pthread_mutex_lock(&g_rig_mutex);
	if (until_ms > g_smeter_floor_block_until_ms) g_smeter_floor_block_until_ms = until_ms;
	pthread_mutex_unlock(&g_rig_mutex);
}

/**
 * @brief Skickar ATU Tune (RIG_OP_TUNE) till radion efter stabiliseringstid med upp till 3 försök.
 */
static int rig_trigger_atu_tune(RIG *rig, const char *reason, int settle_ms)
{
	if (!rig || !g_hl.rig_vfo_op) return -1;
	if (settle_ms > 0 && !rig_sleep_interruptible_ms(settle_ms)) {
		return -RIG_EINTERNAL;
	}
	int trc = -RIG_EINTERNAL;
	for (int attempt = 0; attempt < 3; ++attempt) {
		if (!atomic_load(&g_rig_running)) return -RIG_EINTERNAL;
		if (attempt > 0 && !rig_sleep_interruptible_ms(250)) {
			return -RIG_EINTERNAL;
		}
		trc = g_hl.rig_vfo_op(rig, RIG_VFO_CURR, RIG_OP_TUNE);
		if (trc == RIG_OK) {
			debug_log(RIG_DIR_INFO, "ATU Tune startad (%s%s)",
				  reason ? reason : "RIG_OP_TUNE",
				  (attempt > 0) ? ", efter omförsök" : "");
			return RIG_OK;
		}
		if (trc == -RIG_ENIMPL || trc == -RIG_ENAVAIL || trc == -RIG_EIO) {
			break;
		}
	}
	debug_log(RIG_DIR_ERROR, "ATU Tune (RIG_OP_TUNE) fel: %s",
		  g_hl.rigerror ? g_hl.rigerror(trc) : "fel");
	return trc;
}

/**
 * @brief Bakgrundstråd som sköter CAT-anslutning, USB-hotplug, pollning, QSY och ATU-tuning.
 */
static void *rig_cat_thread_fn(void *arg)
{
	(void)arg;
	RIG *rig = NULL;
	RigConfig local_cfg;
	memset(&local_cfg, 0, sizeof(local_cfg));
	int consec_errors = 0;
	long long suppress_poll_until_ms = 0;
	long long last_khz = -1;
	double last_smeter_freq_hz = 0.0;
	int smeter_probe_state = 0; /* 0 = ej kontrollerad, 1 = stöds, -1 = stöds ej */
	int ptt_probe_state = 0;    /* 0 = ej kontrollerad, 1 = stöds, -1 = stöds ej */
	int tx_pwr_mode = 0;        /* 0 = ingen, 1 = RFPOWER_METER_WATTS, 2 = RFPOWER_METER (0..1) */
	int tx_pwr_confirmed = 0;   /* 1 när minst en lyckad TX-effektläsning gjorts */
	int prev_tx_active = 0;
	int ptt_miss_cnt = 0;
	rmode_t last_rmode = RIG_MODE_NONE;
	float tx_max_w_cached = 100.0f;
	double tx_max_w_freq_hz = -1.0;
	rmode_t tx_max_w_rmode = RIG_MODE_NONE;
	int cached_model_id = -1;
	char cached_model_name[64] = "";
	RigTxPowerAvg tx_pwr_avg;
	rig_cat_tx_avg_reset(&tx_pwr_avg);
	RigSmeterAvg smeter_avg;
	rig_cat_smeter_avg_reset(&smeter_avg);
	char last_raw_mode[16] = "";
	char active_port[sizeof(local_cfg.port)] = "";
	char fallback_by_id[sizeof(local_cfg.port)] = "";
	dev_t active_rdev = 0;
	int have_active_rdev = 0;
	int logged_port_missing = 0;
	int held_id_fd = -1;
	int held_dev_fd = -1;
	char held_id_key[128] = "";
	char held_dev_key[128] = "";
	int logged_locked = 0;
	long logged_lock_pid = -1;

	while (1) {
		int do_cmd = 0;
		double cmd_freq = 0.0;
		char cmd_mode[16] = "";
		int do_tune = 0;
		int need_reconf = 0;

		pthread_mutex_lock(&g_rig_mutex);
		if (!g_rig_running) {
			pthread_mutex_unlock(&g_rig_mutex);
			break;
		}
		if (g_rig_reconfigure) {
			local_cfg = g_rig_cfg;
			g_rig_reconfigure = 0;
			need_reconf = 1;
		}
		if (g_cmd_pending) {
			do_cmd = 1;
			cmd_freq = g_cmd_freq_hz;
			copy_str(cmd_mode, sizeof(cmd_mode), g_cmd_mode);
			g_cmd_pending = 0;
		}
		if (g_tune_pending) {
			do_tune = 1;
			g_tune_pending = 0;
		}
		pthread_mutex_unlock(&g_rig_mutex);

		int eff_m = (local_cfg.conn_type == RIG_CONN_TYPE_RIGCTLD) ? RIG_MODEL_ID_NETRIGCTL :
			    (local_cfg.conn_type == RIG_CONN_TYPE_FLRIG) ? RIG_MODEL_ID_FLRIG :
			    local_cfg.model_id;
		int is_serial_dev = (local_cfg.conn_type == RIG_CONN_TYPE_SERIAL &&
				     local_cfg.port[0] == '/' &&
				     eff_m != RIG_MODEL_ID_DUMMY);

		if (need_reconf) {
			if (rig) {
				g_hl.rig_close(rig);
				g_hl.rig_cleanup(rig);
				rig = NULL;
				debug_log(RIG_DIR_INFO, "Stängde tidigare radioanslutning");
			}
			consec_errors = 0;
			last_khz = -1;
			last_smeter_freq_hz = 0.0;
			smeter_probe_state = 0;
			ptt_probe_state = 0;
			tx_pwr_mode = 0;
			tx_pwr_confirmed = 0;
			prev_tx_active = 0;
			ptt_miss_cnt = 0;
			last_rmode = RIG_MODE_NONE;
			tx_max_w_cached = 100.0f;
			tx_max_w_freq_hz = -1.0;
			tx_max_w_rmode = RIG_MODE_NONE;
			cached_model_id = -1;
			cached_model_name[0] = '\0';
			rig_cat_tx_avg_reset(&tx_pwr_avg);
			rig_cat_smeter_avg_reset(&smeter_avg);
			last_raw_mode[0] = '\0';
			active_port[0] = '\0';
			fallback_by_id[0] = '\0';
			active_rdev = 0;
			have_active_rdev = 0;
			logged_port_missing = 0;
			logged_locked = 0;
			logged_lock_pid = -1;
			if (!local_cfg.enabled || !g_hl.loaded) {
				rig_cat_unlock_fd(&held_dev_fd);
				held_dev_key[0] = '\0';
				rig_cat_unlock_fd(&held_id_fd);
				held_id_key[0] = '\0';
			}

			pthread_mutex_lock(&g_rig_mutex);
			g_rig_snap.freq_hz = 0.0;
			g_rig_snap.freq_mhz_str[0] = '\0';
			g_rig_snap.band[0] = '\0';
			g_rig_snap.raw_mode[0] = '\0';
			g_rig_snap.log_mode[0] = '\0';
			g_rig_snap.passband_hz = 0;
			g_rig_snap.smeter_supported = 0;
			g_rig_snap.smeter_valid = 0;
			g_rig_snap.smeter_db_per_s = norm_db_per_s(local_cfg.smeter_db_per_s);
			g_rig_snap.smeter_s9_ref_dbm = local_cfg.smeter_s9_hf_dbm;
			g_rig_snap.smeter_decay_db_sec = norm_decay_db_sec(local_cfg.smeter_decay_db_sec);
			g_rig_snap.smeter_db = -9 * g_rig_snap.smeter_db_per_s;
			g_rig_snap.smeter_avg_db = g_rig_snap.smeter_db;
			g_rig_snap.smeter_peak_db = -9 * g_rig_snap.smeter_db_per_s;
			g_smeter_peak_hold_until_ms = 0;
			g_smeter_peak_last_decay_ms = 0;
			g_rig_snap.smeter_floor_valid = 0;
			rig_cat_smeter_floor_reset(&g_smeter_floor);
			g_rig_snap.tx_active = 0;
			g_rig_snap.tx_power_supported = 0;
			g_rig_snap.tx_power_valid = 0;
			g_rig_snap.tx_power_is_pct = 0;
			g_rig_snap.tx_power_w = 0.0f;
			g_rig_snap.tx_power_peak_w = 0.0f;
			g_rig_snap.tx_power_max_w = 100.0f;
			g_tx_peak_hold_until_ms = 0;
			g_tx_peak_last_decay_ms = 0;
			g_rig_snap.lock_owner_pid = 0;
			if (!local_cfg.enabled || !g_hl.loaded) {
				g_rig_snap.state = RIG_CONN_DISABLED;
				copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg),
					 g_hl.loaded ? "Avstängd" : "Hamlib saknas");
			}
			g_rig_snap.seq++;
			pthread_mutex_unlock(&g_rig_mutex);
		}

		/* Kontrollera omedelbart om USB/serieporten dragits ur så fd:n släpps direkt */
		if (rig != NULL && is_serial_dev && active_port[0] == '/') {
			struct stat st_cur;
			if (stat(active_port, &st_cur) != 0 ||
			    (have_active_rdev && st_cur.st_rdev != active_rdev)) {
				debug_log(RIG_DIR_ERROR, "USB/serieport (%s) bortkopplad – stänger och väntar på återanslutning...",
					  active_port);
				g_hl.rig_close(rig);
				g_hl.rig_cleanup(rig);
				rig = NULL;
				rig_cat_unlock_fd(&held_dev_fd);
				held_dev_key[0] = '\0';
				consec_errors = 0;
				have_active_rdev = 0;
				smeter_probe_state = 0;
				ptt_probe_state = 0;
				tx_pwr_mode = 0;
				tx_pwr_confirmed = 0;
				prev_tx_active = 0;
				ptt_miss_cnt = 0;
				last_rmode = RIG_MODE_NONE;
				last_smeter_freq_hz = 0.0;
				logged_port_missing = 1;
				pthread_mutex_lock(&g_rig_mutex);
				g_rig_snap.state = RIG_CONN_ERROR;
				g_rig_snap.smeter_supported = 0;
				g_rig_snap.smeter_valid = 0;
				g_rig_snap.smeter_db = RIG_SMETER_MIN_DB;
				g_rig_snap.smeter_avg_db = RIG_SMETER_MIN_DB;
				g_rig_snap.smeter_peak_db = RIG_SMETER_MIN_DB;
				g_smeter_peak_hold_until_ms = 0;
				g_smeter_peak_last_decay_ms = 0;
				g_rig_snap.smeter_floor_valid = 0;
				rig_cat_smeter_floor_reset(&g_smeter_floor);
				g_rig_snap.tx_active = 0;
				g_rig_snap.tx_power_supported = 0;
				g_rig_snap.tx_power_valid = 0;
				g_rig_snap.tx_power_w = 0.0f;
				g_rig_snap.tx_power_peak_w = 0.0f;
				g_tx_peak_hold_until_ms = 0;
				g_tx_peak_last_decay_ms = 0;
				g_rig_snap.seq++;
				copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg),
					 "USB bortkopplad – väntar på radio...");
				pthread_mutex_unlock(&g_rig_mutex);
			}
		}

		/* Öppna anslutning om aktiverad men inte öppen */
		if (local_cfg.enabled && g_hl.loaded && rig == NULL) {
			const char *try_port = local_cfg.port;
			int port_ready = 1;

			if (is_serial_dev) {
				if (access(local_cfg.port, F_OK) == 0) {
					try_port = local_cfg.port;
				} else if (fallback_by_id[0] != '\0' && access(fallback_by_id, F_OK) == 0) {
					try_port = fallback_by_id;
				} else {
					port_ready = 0;
				}
			}

			long owner_pid = 0;
			int is_locked = sync_thread_cat_locks(&local_cfg, try_port, fallback_by_id,
							      &held_id_fd, held_id_key, sizeof(held_id_key),
							      &held_dev_fd, held_dev_key, sizeof(held_dev_key),
							      &owner_pid);
			if (is_locked) {
				char lock_msg[128];
				if (owner_pid > 0) {
					snprintf(lock_msg, sizeof(lock_msg),
						 "Upptagen av annan UEI-Logg (PID %ld) – väntar",
						 owner_pid);
				} else {
					copy_str(lock_msg, sizeof(lock_msg),
						 "Upptagen av annan UEI-Logg – väntar");
				}
				if (!logged_locked || logged_lock_pid != owner_pid) {
					debug_log(RIG_DIR_ERROR, "%s", lock_msg);
					logged_locked = 1;
					logged_lock_pid = owner_pid;
				}
				pthread_mutex_lock(&g_rig_mutex);
				int changed = (g_rig_snap.state != RIG_CONN_LOCKED ||
					       g_rig_snap.lock_owner_pid != owner_pid);
				g_rig_snap.state = RIG_CONN_LOCKED;
				g_rig_snap.perm_denied = 0;
				g_rig_snap.lock_owner_pid = owner_pid;
				copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg), lock_msg);
				if (changed) {
					g_rig_snap.seq++;
				}
				pthread_mutex_unlock(&g_rig_mutex);
			} else if (!port_ready) {
				logged_locked = 0;
				logged_lock_pid = -1;
				if (!logged_port_missing) {
					debug_log(RIG_DIR_ERROR, "Väntar på USB/serieport (%s)...",
						  local_cfg.port);
					logged_port_missing = 1;
				}
				pthread_mutex_lock(&g_rig_mutex);
				g_rig_snap.state = RIG_CONN_ERROR;
				g_rig_snap.perm_denied = 0;
				g_rig_snap.lock_owner_pid = 0;
				copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg),
					 "Väntar på USB/serieport...");
				pthread_mutex_unlock(&g_rig_mutex);
			} else {
				logged_locked = 0;
				logged_lock_pid = -1;
				if (is_serial_dev && logged_port_missing) {
					/* Ge udev och USB-UART-chippet ett ögonblick efter återanslutning */
					if (!rig_sleep_interruptible_ms(300)) break;
				}

				if (cached_model_id != eff_m || cached_model_name[0] == '\0') {
					rig_cat_lookup_model_name(eff_m, cached_model_name, sizeof(cached_model_name));
					cached_model_id = eff_m;
				}

				pthread_mutex_lock(&g_rig_mutex);
				g_rig_snap.state = RIG_CONN_CONNECTING;
				g_rig_snap.lock_owner_pid = 0;
				snprintf(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg),
					 "Ansluter till %s...", cached_model_name);
				pthread_mutex_unlock(&g_rig_mutex);

				RigConfig open_cfg = local_cfg;
				if (try_port && try_port[0] != '\0') {
					copy_str(open_cfg.port, sizeof(open_cfg.port), try_port);
				}

				char err_buf[128] = "";
				int perm_denied = 0;
				rig = open_rig_from_config(&open_cfg, err_buf, sizeof(err_buf), &perm_denied);
				if (rig) {
					consec_errors = 0;
					logged_port_missing = 0;
					last_smeter_freq_hz = 0.0;
					if (g_hl.rig_get_level != NULL &&
					    (g_hl.rig_has_get_level == NULL ||
					     g_hl.rig_has_get_level(rig, RIG_LEVEL_STRENGTH) != 0)) {
						smeter_probe_state = 0; /* Redo att verifiera med första avläsning */
					} else {
						smeter_probe_state = -1; /* Radion saknar S-meterstöd */
					}
					ptt_probe_state = (g_hl.rig_get_ptt != NULL) ? 0 : -1;
					tx_pwr_mode = 0;
					tx_pwr_confirmed = 0;
					prev_tx_active = 0;
					ptt_miss_cnt = 0;
					last_rmode = RIG_MODE_NONE;
					tx_max_w_cached = 100.0f;
					tx_max_w_freq_hz = -1.0;
					tx_max_w_rmode = RIG_MODE_NONE;
					if (g_hl.rig_get_level != NULL && g_hl.rig_has_get_level != NULL) {
						if (g_hl.rig_has_get_level(rig, RIG_LEVEL_RFPOWER_METER_WATTS) != 0) {
							tx_pwr_mode = 1;
						} else if (g_hl.rig_has_get_level(rig, RIG_LEVEL_RFPOWER_METER) != 0) {
							tx_pwr_mode = 2;
						}
					}
					copy_str(active_port, sizeof(active_port), open_cfg.port);
					have_active_rdev = 0;
					if (is_serial_dev) {
						struct stat st_open;
						if (stat(active_port, &st_open) == 0) {
							active_rdev = st_open.st_rdev;
							have_active_rdev = 1;
						}
						find_by_id_for_port(active_port, fallback_by_id,
								    sizeof(fallback_by_id));
						if (fallback_by_id[0] != '\0') {
							(void)sync_thread_cat_locks(&local_cfg, active_port, fallback_by_id,
										    &held_id_fd, held_id_key, sizeof(held_id_key),
										    &held_dev_fd, held_dev_key, sizeof(held_dev_key),
										    NULL);
						}
					}
					debug_log(RIG_DIR_INFO, "Ansluten till %s (%s)", cached_model_name,
						  active_port[0] ? active_port : "dummy");
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.state = RIG_CONN_CONNECTED;
					g_rig_snap.perm_denied = 0;
					g_rig_snap.lock_owner_pid = 0;
					g_rig_snap.seq++;
					snprintf(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg),
						 "Ansluten (%s)", cached_model_name);
					pthread_mutex_unlock(&g_rig_mutex);
				} else {
					debug_log(RIG_DIR_ERROR, "%s", err_buf);
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.state = RIG_CONN_ERROR;
					g_rig_snap.perm_denied = perm_denied;
					g_rig_snap.lock_owner_pid = 0;
					g_rig_snap.seq++;
					copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg), err_buf);
					pthread_mutex_unlock(&g_rig_mutex);
				}
			}
		}

		/* Utför eventuellt väntande QSY-kommando omedelbart */
		if (do_cmd && rig != NULL) {
			char prev_band[16] = "";
			int band_changed_by_qsy = 0;
			char new_band_buf[16] = "";

			pthread_mutex_lock(&g_rig_mutex);
			copy_str(prev_band, sizeof(prev_band), g_rig_snap.band);
			pthread_mutex_unlock(&g_rig_mutex);

			/* Om första pollingen inte hunnit fylla prev_band ännu, läs av aktuell frekvens först */
			if (prev_band[0] == '\0' && cmd_freq > 0.0 && g_hl.rig_get_freq != NULL) {
				freq_t cur_f = 0.0;
				if (g_hl.rig_get_freq(rig, RIG_VFO_CURR, &cur_f) == RIG_OK && cur_f > 0.0) {
					const char *cb = guess_band_from_mhz((double)cur_f / 1000000.0);
					if (cb && cb[0] != '\0') {
						copy_str(prev_band, sizeof(prev_band), cb);
					}
				}
			}

			if (cmd_freq > 0.0) {
				int rc = g_hl.rig_set_freq(rig, RIG_VFO_CURR, (freq_t)cmd_freq);
				if (rc == RIG_OK) {
					char fstr[32];
					rig_cat_format_freq_mmmm_kkk(cmd_freq, fstr, sizeof(fstr));
					debug_log(RIG_DIR_INFO, "QSY -> %s MHz (%.1f kHz)",
						  fstr, cmd_freq / 1000.0);
					suppress_poll_until_ms = now_ms() + 300;
					last_khz = llround(cmd_freq / 1000.0);
					const char *band = guess_band_from_mhz(cmd_freq / 1000000.0);
					if (band && band[0] != '\0') {
						copy_str(new_band_buf, sizeof(new_band_buf), band);
						if (prev_band[0] != '\0' && strcmp(prev_band, new_band_buf) != 0) {
							band_changed_by_qsy = 1;
						}
					}
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.freq_hz = cmd_freq;
					copy_str(g_rig_snap.freq_mhz_str, sizeof(g_rig_snap.freq_mhz_str), fstr);
					if (band) copy_str(g_rig_snap.band, sizeof(g_rig_snap.band), band);
					g_rig_snap.seq++;
					pthread_mutex_unlock(&g_rig_mutex);
				} else {
					debug_log(RIG_DIR_ERROR, "rig_set_freq fel: %s",
						  g_hl.rigerror ? g_hl.rigerror(rc) : "fel");
				}
			}
			if (cmd_mode[0] != '\0') {
				if (band_changed_by_qsy) {
					/* Låt radion ladda färdigt nya bandregistret innan mode (och DATA=OFF) sätts */
					usleep(50000);
				}
				rmode_t rmode = g_hl.rig_parse_mode(cmd_mode);
				if (rmode != RIG_MODE_NONE) {
					int mrc = g_hl.rig_set_mode(rig, RIG_VFO_CURR, rmode, RIG_PASSBAND_NOCHANGE);
					if (mrc != RIG_OK && strcasecmp(cmd_mode, "PKTUSB") == 0) {
						/* Fallback för äldre radio utan PKTUSB */
						rmode = g_hl.rig_parse_mode("USB");
						mrc = g_hl.rig_set_mode(rig, RIG_VFO_CURR, rmode, RIG_PASSBAND_NOCHANGE);
					}
					if (mrc == RIG_OK) {
						const char *mstr = g_hl.rig_strrmode(rmode);
						if (mstr && mstr[0]) {
							copy_str(last_raw_mode, sizeof(last_raw_mode), mstr);
							pthread_mutex_lock(&g_rig_mutex);
							copy_str(g_rig_snap.raw_mode, sizeof(g_rig_snap.raw_mode), mstr);
							rig_cat_map_hamlib_mode_to_log(mstr, g_rig_snap.log_mode,
										       local_cfg.sync_mode,
										       g_rig_snap.log_mode,
										       sizeof(g_rig_snap.log_mode));
							g_rig_snap.seq++;
							pthread_mutex_unlock(&g_rig_mutex);
						}
					} else {
						debug_log(RIG_DIR_ERROR, "rig_set_mode(%s) fel: %s",
							  cmd_mode, g_hl.rigerror ? g_hl.rigerror(mrc) : "fel");
					}
				}
			}
			if (band_changed_by_qsy && local_cfg.tune_on_band_change &&
			    g_hl.rig_vfo_op != NULL) {
				/* Ge radion 300 ms att slå om bandrelä och bandstack innan ATU startar,
				 * med automatiska omförsök om radion svarar upptagen/NG. */
				char reason[64];
				snprintf(reason, sizeof(reason), "bandbyte %s -> %s",
					 prev_band, new_band_buf);
				if (rig_trigger_atu_tune(rig, reason, 300) == RIG_OK) {
					suppress_poll_until_ms = now_ms() + 2000;
					smeter_floor_block(rig_now_ms() + RIG_SMETER_FLOOR_ATU_GUARD_MS);
				}
			}
		}

		/* Utför manuellt ATU-tune-kommando (Ctrl+T) omedelbart */
		if (do_tune && rig != NULL && g_hl.rig_vfo_op != NULL) {
			if (rig_trigger_atu_tune(rig, "Ctrl+T", 0) == RIG_OK) {
				suppress_poll_until_ms = now_ms() + 2000;
				smeter_floor_block(rig_now_ms() + RIG_SMETER_FLOOR_ATU_GUARD_MS);
			}
		}

		/* Polla frekvens och mode om ansluten och ej i debounce-fönster */
		double meter_freq_hz = 0.0;
		pthread_mutex_lock(&g_rig_mutex);
		meter_freq_hz = g_rig_snap.freq_hz;
		pthread_mutex_unlock(&g_rig_mutex);

		if (rig != NULL && now_ms() >= suppress_poll_until_ms) {
			freq_t freq = 0.0;
			rmode_t rmode = RIG_MODE_NONE;
			pbwidth_t width = 0;
			int frc = g_hl.rig_get_freq(rig, RIG_VFO_CURR, &freq);
			if (frc == RIG_OK && freq > 0.0) {
				consec_errors = 0;
				meter_freq_hz = (double)freq;
				int mrc = g_hl.rig_get_mode(rig, RIG_VFO_CURR, &rmode, &width);
				if (mrc == RIG_OK && rmode != RIG_MODE_NONE) {
					last_rmode = rmode;
				}
				const char *mstr = (mrc == RIG_OK && rmode != RIG_MODE_NONE) ?
						   g_hl.rig_strrmode(rmode) : NULL;

				long long khz = llround((double)freq / 1000.0);
				int changed = (khz != last_khz) ||
					      (mstr && mstr[0] && strcmp(mstr, last_raw_mode) != 0);

				char fstr[32];
				rig_cat_format_freq_mmmm_kkk((double)freq, fstr, sizeof(fstr));
				const char *band = guess_band_from_mhz((double)freq / 1000000.0);

				pthread_mutex_lock(&g_rig_mutex);
				g_rig_snap.freq_hz = (double)freq;
				copy_str(g_rig_snap.freq_mhz_str, sizeof(g_rig_snap.freq_mhz_str), fstr);
				if (band) copy_str(g_rig_snap.band, sizeof(g_rig_snap.band), band);
				if (mstr && mstr[0]) {
					copy_str(g_rig_snap.raw_mode, sizeof(g_rig_snap.raw_mode), mstr);
					rig_cat_map_hamlib_mode_to_log(mstr, g_rig_snap.log_mode,
								       local_cfg.sync_mode,
								       g_rig_snap.log_mode,
								       sizeof(g_rig_snap.log_mode));
					g_rig_snap.passband_hz = (int)width;
				}
				if (changed) {
					last_khz = khz;
					if (mstr && mstr[0]) {
						copy_str(last_raw_mode, sizeof(last_raw_mode), mstr);
					}
					g_rig_snap.seq++;
				}
				pthread_mutex_unlock(&g_rig_mutex);
			} else {
				/* Hårt I/O-fel (urdragen USB/död fd) kopplar ned omedelbart;
				 * vanliga timeouts (t.ex. under TX/PTT) tolereras upp till 3 gånger. */
				if (frc == -RIG_EIO || frc == -RIG_EINTERNAL) {
					consec_errors = 4;
				} else {
					consec_errors++;
				}
				if (consec_errors >= 3) {
					debug_log(RIG_DIR_ERROR, "Tappade kontakt med radion (%s) – återansluter...",
						  g_hl.rigerror ? g_hl.rigerror(frc) : "timeout");
					g_hl.rig_close(rig);
					g_hl.rig_cleanup(rig);
					rig = NULL;
					consec_errors = 0;
					have_active_rdev = 0;
					smeter_probe_state = 0;
					ptt_probe_state = 0;
					tx_pwr_mode = 0;
					tx_pwr_confirmed = 0;
					prev_tx_active = 0;
					ptt_miss_cnt = 0;
					last_rmode = RIG_MODE_NONE;
					last_smeter_freq_hz = 0.0;
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.state = RIG_CONN_ERROR;
					g_rig_snap.smeter_supported = 0;
					g_rig_snap.smeter_valid = 0;
					g_rig_snap.smeter_db = RIG_SMETER_MIN_DB;
					g_rig_snap.smeter_avg_db = RIG_SMETER_MIN_DB;
					g_rig_snap.smeter_peak_db = RIG_SMETER_MIN_DB;
					g_smeter_peak_hold_until_ms = 0;
					g_smeter_peak_last_decay_ms = 0;
					g_rig_snap.smeter_floor_valid = 0;
					rig_cat_smeter_floor_reset(&g_smeter_floor);
					g_rig_snap.tx_active = 0;
					g_rig_snap.tx_power_supported = 0;
					g_rig_snap.tx_power_valid = 0;
					g_rig_snap.tx_power_w = 0.0f;
					g_rig_snap.tx_power_peak_w = 0.0f;
					g_tx_peak_hold_until_ms = 0;
					g_tx_peak_last_decay_ms = 0;
					g_rig_snap.seq++;
					copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg),
						 "Tappade kontakt – återansluter...");
					pthread_mutex_unlock(&g_rig_mutex);
				}
			}
		}

		/* Polla PTT + TX-effekt eller S-meter kontinuerligt (även under QSY/ATU-debounce) */
		if (rig != NULL) {
			int is_tx = 0;
			if (ptt_probe_state >= 0 && (tx_pwr_mode > 0 || smeter_probe_state >= 0) &&
			    g_hl.rig_get_ptt != NULL) {
				ptt_t ptt = RIG_PTT_OFF;
				int prc = g_hl.rig_get_ptt(rig, RIG_VFO_CURR, &ptt);
				if (prc == RIG_OK) {
					ptt_probe_state = 1;
					ptt_miss_cnt = 0;
					is_tx = (ptt != RIG_PTT_OFF) ? 1 : 0;
				} else if (ptt_probe_state == 0 &&
					   (prc == -RIG_ENIMPL || prc == -RIG_ENAVAIL || prc == -RIG_EINVAL)) {
					ptt_probe_state = -1;
					ptt_miss_cnt = 0;
				} else if (prev_tx_active && ++ptt_miss_cnt < 3) {
					/* Tolerera upp till 2 tillfälliga CAT-timeouts under pågående TX */
					is_tx = 1;
				}
			}

			if (is_tx && tx_pwr_mode > 0 && g_hl.rig_get_level != NULL) {
				value_t pval;
				memset(&pval, 0, sizeof(pval));
				setting_t lvl = (tx_pwr_mode == 1) ?
						RIG_LEVEL_RFPOWER_METER_WATTS :
						RIG_LEVEL_RFPOWER_METER;
				int lrc = g_hl.rig_get_level(rig, RIG_VFO_CURR, lvl, &pval);
				if (lrc == RIG_OK) {
					tx_pwr_confirmed = 1;
					float cur_w = 0.0f;
					int is_pct = 0;
					float max_w = tx_max_w_cached;
					if (g_hl.rig_power2mW != NULL && last_rmode != RIG_MODE_NONE && meter_freq_hz > 0.0 &&
					    (tx_max_w_rmode != last_rmode || fabs(tx_max_w_freq_hz - meter_freq_hz) > 50000.0)) {
						unsigned int max_mw = 0;
						if (g_hl.rig_power2mW(rig, &max_mw, 1.0f, (freq_t)meter_freq_hz, last_rmode) == RIG_OK && max_mw >= 1000U) {
							max_w = rig_cat_snap_tx_max_watts((float)max_mw / 1000.0f);
							tx_max_w_cached = max_w;
						}
						tx_max_w_freq_hz = meter_freq_hz;
						tx_max_w_rmode = last_rmode;
					}
					if (tx_pwr_mode == 1) {
						cur_w = (isfinite(pval.f) && pval.f > 0.0f) ? pval.f : 0.0f;
						if (cur_w > max_w) {
							max_w = rig_cat_snap_tx_max_watts(cur_w);
							tx_max_w_cached = max_w;
						}
					} else {
						float frac = (isfinite(pval.f) && pval.f > 0.0f) ? pval.f : 0.0f;
						if (frac > 1.0f) frac = 1.0f;
						unsigned int mw = 0;
						if (g_hl.rig_power2mW != NULL && last_rmode != RIG_MODE_NONE && meter_freq_hz > 0.0 &&
						    g_hl.rig_power2mW(rig, &mw, frac, (freq_t)meter_freq_hz, last_rmode) == RIG_OK) {
							cur_w = (float)mw / 1000.0f;
							if (cur_w > max_w) {
								max_w = rig_cat_snap_tx_max_watts(cur_w);
								tx_max_w_cached = max_w;
							}
						} else {
							cur_w = frac * 100.0f;
							max_w = 100.0f;
							is_pct = 1;
						}
					}
					int64_t tnow = rig_now_ms();
					int reset_tx_peak = (!prev_tx_active);
					if (reset_tx_peak) {
						rig_cat_tx_avg_reset(&tx_pwr_avg);
					}
					float avg_w = rig_cat_tx_avg_push(&tx_pwr_avg, cur_w);
					prev_tx_active = 1;

					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.tx_active = 1;
					g_rig_snap.tx_power_supported = 1;
					g_rig_snap.tx_power_valid = 1;
					g_rig_snap.tx_power_is_pct = is_pct;
					g_rig_snap.tx_power_w = avg_w;
					g_rig_snap.tx_power_max_w = max_w;
					if (reset_tx_peak) {
						g_rig_snap.tx_power_peak_w = avg_w;
						g_tx_peak_hold_until_ms = tnow + RIG_SMETER_PEAK_HOLD_MS;
						g_tx_peak_last_decay_ms = tnow + RIG_SMETER_PEAK_HOLD_MS;
					} else {
						rig_cat_tx_peak_update(avg_w, max_w,
								       &g_rig_snap.tx_power_peak_w,
								       &g_tx_peak_hold_until_ms,
								       &g_tx_peak_last_decay_ms,
								       tnow,
								       RIG_SMETER_PEAK_HOLD_MS);
					}
					pthread_mutex_unlock(&g_rig_mutex);
				} else if (!tx_pwr_confirmed &&
					   (lrc == -RIG_ENIMPL || lrc == -RIG_ENAVAIL || lrc == -RIG_EINVAL)) {
					if (tx_pwr_mode == 1 && g_hl.rig_has_get_level != NULL &&
					    g_hl.rig_has_get_level(rig, RIG_LEVEL_RFPOWER_METER) != 0) {
						tx_pwr_mode = 2;
					} else {
						tx_pwr_mode = 0;
					}
				}
			} else if (is_tx) {
				/* Radio utan TX-effektmätare sänder: hoppa över S-meter och aktivera TX-guard vid TX->RX */
				prev_tx_active = 1;
			} else {
				if (prev_tx_active) {
					prev_tx_active = 0;
					ptt_miss_cnt = 0;
					rig_cat_tx_avg_reset(&tx_pwr_avg);
					rig_cat_smeter_avg_reset(&smeter_avg);
					smeter_floor_block(rig_now_ms() + RIG_SMETER_FLOOR_TX_GUARD_MS);
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.tx_active = 0;
					g_rig_snap.tx_power_w = 0.0f;
					g_rig_snap.tx_power_peak_w = 0.0f;
					g_tx_peak_hold_until_ms = 0;
					g_tx_peak_last_decay_ms = 0;
					pthread_mutex_unlock(&g_rig_mutex);
				}

				/* Polla S-meter (RIG_LEVEL_STRENGTH) under RX om radion stöder det (stegar ej seq) */
				if (smeter_probe_state >= 0 && g_hl.rig_get_level != NULL) {
					value_t sval;
					memset(&sval, 0, sizeof(sval));
					int src = g_hl.rig_get_level(rig, RIG_VFO_CURR, RIG_LEVEL_STRENGTH, &sval);
					if (src == RIG_OK) {
						int step = norm_db_per_s(local_cfg.smeter_db_per_s);
						int cur_db = rig_cat_calibrate_smeter_db(sval.i, meter_freq_hz,
											 step,
											 local_cfg.smeter_s9_hf_dbm,
											 local_cfg.smeter_s9_vhf_dbm);
						int64_t tnow = rig_now_ms();
						int reset_peak = (smeter_probe_state == 0) ||
								 (last_smeter_freq_hz > 0.0 && meter_freq_hz > 0.0 &&
								  fabs(meter_freq_hz - last_smeter_freq_hz) > 5000.0);
						if (meter_freq_hz > 0.0) last_smeter_freq_hz = meter_freq_hz;
						smeter_probe_state = 1;

						if (reset_peak) {
							rig_cat_smeter_avg_reset(&smeter_avg);
						}
						int avg_db = rig_cat_smeter_avg_push(&smeter_avg, cur_db);
						int decay_sec = norm_decay_db_sec(local_cfg.smeter_decay_db_sec);
						pthread_mutex_lock(&g_rig_mutex);
						g_rig_snap.smeter_supported = 1;
						g_rig_snap.smeter_valid = 1;
						g_rig_snap.smeter_db_per_s = step;
						g_rig_snap.smeter_s9_ref_dbm = (meter_freq_hz >= RIG_SMETER_VHF_FREQ_HZ) ?
									       local_cfg.smeter_s9_vhf_dbm :
									       local_cfg.smeter_s9_hf_dbm;
						g_rig_snap.smeter_decay_db_sec = decay_sec;
						g_rig_snap.smeter_db = cur_db;
						g_rig_snap.smeter_avg_db = avg_db;
						if (reset_peak) {
							rig_cat_smeter_floor_reset(&g_smeter_floor);
							g_rig_snap.smeter_floor_valid = 0;
						}
						/* Brusgolv: mata aldrig in S0/tyst mottagare (TX, ATU-bärvåg, mute)
						 * och spärra en stund efter TX/ATU/mute så att AGC hinner återhämta sig. */
						if (cur_db <= -9 * step) {
							int64_t until = tnow + RIG_SMETER_FLOOR_MUTE_GUARD_MS;
							if (until > g_smeter_floor_block_until_ms) g_smeter_floor_block_until_ms = until;
						} else if (tnow >= g_smeter_floor_block_until_ms) {
							rig_cat_smeter_floor_add(&g_smeter_floor, cur_db, tnow);
						}
						{
							int fl_ok = 0;
							int fl_db = rig_cat_smeter_floor_get(&g_smeter_floor, tnow, &fl_ok);
							if (fl_ok) {
								g_rig_snap.smeter_floor_db = fl_db;
								g_rig_snap.smeter_floor_valid = 1;
							} else {
								g_rig_snap.smeter_floor_valid = 0;
							}
						}
						if (reset_peak) {
							g_rig_snap.smeter_peak_db = cur_db;
							g_smeter_peak_hold_until_ms = tnow + RIG_SMETER_PEAK_HOLD_MS;
							g_smeter_peak_last_decay_ms = tnow + RIG_SMETER_PEAK_HOLD_MS;
						} else {
							rig_cat_smeter_peak_update(cur_db,
										   &g_rig_snap.smeter_peak_db,
										   &g_smeter_peak_hold_until_ms,
										   &g_smeter_peak_last_decay_ms,
										   tnow,
										   RIG_SMETER_PEAK_HOLD_MS,
										   decay_sec);
						}
						pthread_mutex_unlock(&g_rig_mutex);
					} else if (smeter_probe_state == 0 &&
						   (src == -RIG_ENIMPL || src == -RIG_ENAVAIL || src == -RIG_EINVAL)) {
						smeter_probe_state = -1;
						pthread_mutex_lock(&g_rig_mutex);
						g_rig_snap.smeter_supported = 0;
						g_rig_snap.smeter_valid = 0;
						pthread_mutex_unlock(&g_rig_mutex);
					}
				}
			}
		}

		/* Vänta poll_ms (eller 1000 ms vid reconnect), väck direkt vid QSY/reconf/stop */
		int wait_ms = (rig != NULL) ? ((local_cfg.poll_ms >= 20) ? local_cfg.poll_ms : 250) :
			      1000;
		struct timespec ts;
		clockid_t clk = g_rig_cond_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME;
		clock_gettime(clk, &ts);
		ts.tv_sec += wait_ms / 1000;
		ts.tv_nsec += (long)(wait_ms % 1000) * 1000000L;
		if (ts.tv_nsec >= 1000000000L) {
			ts.tv_sec += 1;
			ts.tv_nsec -= 1000000000L;
		}

		pthread_mutex_lock(&g_rig_mutex);
		if (atomic_load(&g_rig_running) && !g_rig_reconfigure && !g_cmd_pending && !g_tune_pending && g_rig_cond_inited) {
			pthread_cond_timedwait(&g_rig_cond, &g_rig_mutex, &ts);
		}
		pthread_mutex_unlock(&g_rig_mutex);
	}

	if (rig) {
		g_hl.rig_close(rig);
		g_hl.rig_cleanup(rig);
	}
	rig_cat_unlock_fd(&held_dev_fd);
	rig_cat_unlock_fd(&held_id_fd);
	return NULL;
}
#endif

static void rig_cat_ensure_cond_inited(void)
{
	if (!g_rig_cond_inited) {
		pthread_condattr_t cattr;
		if (pthread_condattr_init(&cattr) == 0) {
			if (pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC) == 0 &&
			    pthread_cond_init(&g_rig_cond, &cattr) == 0) {
				g_rig_cond_inited = 1;
				g_rig_cond_monotonic = 1;
			}
			pthread_condattr_destroy(&cattr);
		}
		if (!g_rig_cond_inited) {
			pthread_cond_init(&g_rig_cond, NULL);
			g_rig_cond_inited = 1;
			g_rig_cond_monotonic = 0;
		}
	}
}

/**
 * @brief Initierar CAT-modulen och laddar libhamlib.so.4 vid körning om det finns tillgängligt.
 */
void rig_cat_init(void)
{
	pthread_mutex_lock(&g_rig_mutex);
	rig_cat_ensure_cond_inited();
	rig_config_init_defaults(&g_rig_cfg);
	memset(&g_rig_snap, 0, sizeof(g_rig_snap));
	g_rig_snap.state = RIG_CONN_DISABLED;
	g_rig_snap.smeter_db_per_s = RIG_SMETER_DEFAULT_DB_PER_S;
	g_rig_snap.smeter_s9_ref_dbm = RIG_SMETER_IARU_S9_HF_DBM;
	g_rig_snap.smeter_decay_db_sec = RIG_SMETER_DECAY_DB_SEC;
	g_rig_snap.smeter_db = RIG_SMETER_MIN_DB;
	g_rig_snap.smeter_avg_db = RIG_SMETER_MIN_DB;
	g_rig_snap.smeter_peak_db = RIG_SMETER_MIN_DB;
	g_smeter_peak_hold_until_ms = 0;
	g_smeter_peak_last_decay_ms = 0;
	g_rig_snap.smeter_floor_valid = 0;
	rig_cat_smeter_floor_reset(&g_smeter_floor);
	pthread_mutex_unlock(&g_rig_mutex);

#ifdef HAVE_HAMLIB
	load_hamlib_runtime();
	if (!g_hl.loaded) {
		pthread_mutex_lock(&g_rig_mutex);
		copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg), "Hamlib saknas");
		pthread_mutex_unlock(&g_rig_mutex);
	}
#else
	pthread_mutex_lock(&g_rig_mutex);
	copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg), "Hamlib saknas");
	pthread_mutex_unlock(&g_rig_mutex);
#endif
}

/**
 * @brief Startar eller omkonfigurerar CAT-bakgrundstråden med ny RigConfig.
 */
void rig_cat_start(const RigConfig *cfg)
{
	if (!cfg) return;
#ifdef HAVE_HAMLIB
	if (!g_hl.loaded) {
		load_hamlib_runtime();
	}
	if (!g_hl.loaded) {
		pthread_mutex_lock(&g_rig_mutex);
		g_rig_cfg = *cfg;
		g_rig_cfg.enabled = 0;
		g_rig_snap.state = RIG_CONN_DISABLED;
		copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg), "Hamlib saknas");
		pthread_mutex_unlock(&g_rig_mutex);
		return;
	}

	pthread_mutex_lock(&g_rig_mutex);
	rig_cat_ensure_cond_inited();
	g_rig_cfg = *cfg;
	g_rig_reconfigure = 1;
	if (!g_rig_thread_started && cfg->enabled) {
		atomic_store(&g_rig_running, 1);
		if (pthread_create(&g_rig_thread, NULL, rig_cat_thread_fn, NULL) == 0) {
			g_rig_thread_started = 1;
		} else {
			atomic_store(&g_rig_running, 0);
		}
	}
	if (g_rig_cond_inited) {
		pthread_cond_signal(&g_rig_cond);
	}
	pthread_mutex_unlock(&g_rig_mutex);
#else
	(void)cfg;
#endif
}

void rig_cat_signal_stop(void)
{
	pthread_mutex_lock(&g_rig_mutex);
	atomic_store(&g_rig_running, 0);
	g_cmd_pending = 0;
	g_tune_pending = 0;
	if (g_rig_cond_inited) {
		pthread_cond_signal(&g_rig_cond);
	}
	pthread_mutex_unlock(&g_rig_mutex);
}

/**
 * @brief Stoppar CAT-bakgrundstråden och väntar in avslut med pthread_join().
 */
void rig_cat_stop(void)
{
	pthread_mutex_lock(&g_rig_mutex);
	int was_started = g_rig_thread_started;
	atomic_store(&g_rig_running, 0);
	g_rig_cfg.enabled = 0;
	g_cmd_pending = 0;
	g_tune_pending = 0;
	if (g_rig_cond_inited) {
		pthread_cond_signal(&g_rig_cond);
	}
	pthread_mutex_unlock(&g_rig_mutex);

	if (was_started) {
		pthread_join(g_rig_thread, NULL);
		pthread_mutex_lock(&g_rig_mutex);
		g_rig_thread_started = 0;
		g_rig_snap.state = RIG_CONN_DISABLED;
		g_rig_snap.freq_hz = 0.0;
		g_rig_snap.freq_mhz_str[0] = '\0';
		g_rig_snap.band[0] = '\0';
		g_rig_snap.raw_mode[0] = '\0';
		g_rig_snap.log_mode[0] = '\0';
		g_rig_snap.passband_hz = 0;
		g_rig_snap.smeter_supported = 0;
		g_rig_snap.smeter_valid = 0;
		g_rig_snap.smeter_db = RIG_SMETER_MIN_DB;
		g_rig_snap.smeter_avg_db = RIG_SMETER_MIN_DB;
		g_rig_snap.smeter_peak_db = RIG_SMETER_MIN_DB;
		g_smeter_peak_hold_until_ms = 0;
		g_smeter_peak_last_decay_ms = 0;
		g_rig_snap.smeter_floor_valid = 0;
		rig_cat_smeter_floor_reset(&g_smeter_floor);
		g_rig_snap.tx_active = 0;
		g_rig_snap.tx_power_supported = 0;
		g_rig_snap.tx_power_valid = 0;
		g_rig_snap.tx_power_w = 0.0f;
		g_rig_snap.tx_power_peak_w = 0.0f;
		g_tx_peak_hold_until_ms = 0;
		g_tx_peak_last_decay_ms = 0;
		g_rig_snap.lock_owner_pid = 0;
		g_rig_snap.seq++;
		copy_str(g_rig_snap.status_msg, sizeof(g_rig_snap.status_msg), "Avstängd");
		pthread_mutex_unlock(&g_rig_mutex);
	}
}

/**
 * @brief Stoppar CAT-tråden och stänger laddat Hamlib-bibliotek (dlclose).
 */
void rig_cat_cleanup(void)
{
	rig_cat_stop();
#ifdef HAVE_HAMLIB
	if (g_hl.dl) {
		dlclose(g_hl.dl);
		memset(&g_hl, 0, sizeof(g_hl));
	}
#endif
}

/**
 * @brief Returnerar 1 om radion är ansluten via CAT, annars 0.
 */
int rig_cat_is_connected(void)
{
	pthread_mutex_lock(&g_rig_mutex);
	int ok = (g_rig_snap.state == RIG_CONN_CONNECTED);
	pthread_mutex_unlock(&g_rig_mutex);
	return ok;
}

/**
 * @brief Returnerar 1 om CAT är ansluten OCH radion kan lämna S-meterdata, annars 0.
 */
int rig_cat_has_smeter(void)
{
	pthread_mutex_lock(&g_rig_mutex);
	int ok = (g_rig_snap.state == RIG_CONN_CONNECTED &&
		  ((g_rig_snap.smeter_supported && g_rig_snap.smeter_valid) ||
		   (g_rig_snap.tx_active && g_rig_snap.tx_power_supported && g_rig_snap.tx_power_valid)));
	pthread_mutex_unlock(&g_rig_mutex);
	return ok;
}

/**
 * @brief Kopierar ut aktuell trådsäker ögonblicksbild (frekvens, band, mode, S-meter/TX-effekt, status) från CAT-tråden.
 */
void rig_cat_get_snapshot(RigSnapshot *out)
{
	if (!out) return;
	int64_t tnow = rig_now_ms();
	pthread_mutex_lock(&g_rig_mutex);
	if (g_rig_snap.state == RIG_CONN_CONNECTED) {
		if (g_rig_snap.tx_active && g_rig_snap.tx_power_supported && g_rig_snap.tx_power_valid) {
			rig_cat_tx_peak_update(g_rig_snap.tx_power_w,
					       g_rig_snap.tx_power_max_w,
					       &g_rig_snap.tx_power_peak_w,
					       &g_tx_peak_hold_until_ms,
					       &g_tx_peak_last_decay_ms,
					       tnow,
					       RIG_SMETER_PEAK_HOLD_MS);
		} else if (g_rig_snap.smeter_supported && g_rig_snap.smeter_valid) {
			rig_cat_smeter_peak_update(g_rig_snap.smeter_db,
						   &g_rig_snap.smeter_peak_db,
						   &g_smeter_peak_hold_until_ms,
						   &g_smeter_peak_last_decay_ms,
						   tnow,
						   RIG_SMETER_PEAK_HOLD_MS,
						   norm_decay_db_sec(g_rig_snap.smeter_decay_db_sec));
		}
	}
	*out = g_rig_snap;
	pthread_mutex_unlock(&g_rig_mutex);
}

/**
 * @brief Köar ett asynkront QSY-kommando (frekvens i Hz och valfritt mode) till CAT-tråden.
 */
int rig_cat_qsy_async(double freq_hz, const char *preferred_rig_mode)
{
	if (freq_hz <= 0.0) return -1;
	pthread_mutex_lock(&g_rig_mutex);
	if (!g_rig_thread_started || g_rig_snap.state != RIG_CONN_CONNECTED) {
		pthread_mutex_unlock(&g_rig_mutex);
		return -1;
	}
	g_cmd_freq_hz = freq_hz;
	if (preferred_rig_mode && preferred_rig_mode[0] != '\0') {
		copy_str(g_cmd_mode, sizeof(g_cmd_mode), preferred_rig_mode);
	} else {
		g_cmd_mode[0] = '\0';
	}
	g_cmd_pending = 1;
	pthread_cond_signal(&g_rig_cond);
	pthread_mutex_unlock(&g_rig_mutex);
	return 0;
}

/**
 * @brief Köar ett asynkront manuellt ATU Tune-kommando (Ctrl+T) till CAT-tråden.
 */
int rig_cat_tune_async(void)
{
#ifdef HAVE_HAMLIB
	if (!g_hl.loaded || g_hl.rig_vfo_op == NULL) return -1;
	pthread_mutex_lock(&g_rig_mutex);
	if (!g_rig_running || g_rig_snap.state != RIG_CONN_CONNECTED) {
		pthread_mutex_unlock(&g_rig_mutex);
		return -1;
	}
	g_tune_pending = 1;
	pthread_cond_signal(&g_rig_cond);
	pthread_mutex_unlock(&g_rig_mutex);
	return 0;
#else
	return -1;
#endif
}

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
