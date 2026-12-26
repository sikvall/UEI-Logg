/**
 * @file rig_cat.c
 * @brief CAT-bakgrundstråd: anslutning, poll, snapshot och QSY.
 *
 * S-meter, mode, debugring, portlås och Hamlib-dlopen ligger i
 * rig_cat_smeter.c, rig_cat_mode.c, rig_cat_debug.c, rig_cat_lock.c
 * och rig_cat_hamlib.c.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "rig_cat.h"
#include "qsolog.h"
#include "util.h"
#include "rig_cat_internal.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>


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

typedef enum {
	RIG_STAT_DISABLED = 0,
	RIG_STAT_NO_HAMLIB,
	RIG_STAT_USB_DISCONNECTED,
	RIG_STAT_LOCKED_PID,
	RIG_STAT_LOCKED,
	RIG_STAT_WAIT_SERIAL,
	RIG_STAT_CONNECTING,
	RIG_STAT_CONNECTED,
	RIG_STAT_LOST_CONN,
	RIG_STAT_ERR_ACCESS,
	RIG_STAT_ERR_INIT,
	RIG_STAT_ERR_BUSY,
	RIG_STAT_ERR_OPEN
} RigStatusKind;

typedef struct {
	RigStatusKind kind;
	char s1[64];
	char s2[64];
	long l1;
} RigStatusRecord;

static RigStatusRecord g_rig_status_rec;

static void rig_set_status_rec_locked(RigStatusKind kind, const char *s1, const char *s2, long l1)
{
	memset(&g_rig_status_rec, 0, sizeof(g_rig_status_rec));
	g_rig_status_rec.kind = kind;
	if (s1) copy_str(g_rig_status_rec.s1, sizeof(g_rig_status_rec.s1), s1);
	if (s2) copy_str(g_rig_status_rec.s2, sizeof(g_rig_status_rec.s2), s2);
	g_rig_status_rec.l1 = l1;
}

static void rig_format_status_rec(const RigStatusRecord *rec, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!rec) return;

	switch (rec->kind) {
	case RIG_STAT_DISABLED:
		copy_str(out, out_sz, i18n(MSG_RIG_DBG_OFF));
		break;
	case RIG_STAT_NO_HAMLIB:
		copy_str(out, out_sz, i18n(MSG_RIG_STAT_NO_HAMLIB));
		break;
	case RIG_STAT_USB_DISCONNECTED:
		copy_str(out, out_sz, i18n(MSG_RIG_STAT_USB_DISC));
		break;
	case RIG_STAT_LOCKED_PID:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_LOCKED_PID), rec->l1);
		break;
	case RIG_STAT_LOCKED:
		copy_str(out, out_sz, i18n(MSG_RIG_STAT_LOCKED));
		break;
	case RIG_STAT_WAIT_SERIAL:
		copy_str(out, out_sz, i18n(MSG_RIG_STAT_WAIT_SERIAL));
		break;
	case RIG_STAT_CONNECTING:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_CONNECTING), rec->s1);
		break;
	case RIG_STAT_CONNECTED:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_CONNECTED), rec->s1);
		break;
	case RIG_STAT_LOST_CONN:
		copy_str(out, out_sz, i18n(MSG_RIG_STAT_LOST_CONN));
		break;
	case RIG_STAT_ERR_ACCESS:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_ERR_ACCESS), rec->s1, rec->s2);
		break;
	case RIG_STAT_ERR_INIT:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_ERR_INIT), rec->l1);
		break;
	case RIG_STAT_ERR_BUSY:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_ERR_BUSY), rec->s1);
		break;
	case RIG_STAT_ERR_OPEN:
		snprintf(out, out_sz, i18n(MSG_RIG_STAT_ERR_OPEN), rec->s1, rec->s2);
		break;
	default:
		copy_str(out, out_sz, i18n(MSG_RIG_DBG_OFF));
		break;
	}
}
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
static RIG *open_rig_from_config(const RigConfig *cfg, RigStatusRecord *err_rec, int *perm_denied_out)
{
	if (perm_denied_out) *perm_denied_out = 0;
	if (err_rec) memset(err_rec, 0, sizeof(*err_rec));
	if (!g_hl.loaded || !cfg) {
		if (err_rec) err_rec->kind = RIG_STAT_NO_HAMLIB;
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
			if (err_rec) {
				err_rec->kind = RIG_STAT_ERR_ACCESS;
				copy_str(err_rec->s1, sizeof(err_rec->s1), cfg->port);
				copy_str(err_rec->s2, sizeof(err_rec->s2), (usr && usr[0]) ? usr : "USERNAME");
			}
			return NULL;
		}
	}

	RIG *rig = g_hl.rig_init((rig_model_t)eff_model);
	if (!rig) {
		if (err_rec) {
			err_rec->kind = RIG_STAT_ERR_INIT;
			err_rec->l1 = eff_model;
		}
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
		const char *hl_err = g_hl.rigerror ? g_hl.rigerror(rc) : "rig_open";
		if (rc == -RIG_EIO &&
		    (saved_errno == EACCES ||
		     (cfg->conn_type == RIG_CONN_TYPE_SERIAL && cfg->port[0] == '/' &&
		      access(cfg->port, R_OK | W_OK) != 0 && errno == EACCES))) {
			if (perm_denied_out) *perm_denied_out = 1;
		}
		if (err_rec) {
			if (saved_errno == EBUSY) {
				err_rec->kind = RIG_STAT_ERR_BUSY;
				copy_str(err_rec->s1, sizeof(err_rec->s1), cfg->port[0] ? cfg->port : "-");
			} else {
				err_rec->kind = RIG_STAT_ERR_OPEN;
				copy_str(err_rec->s1, sizeof(err_rec->s1), cfg->port[0] ? cfg->port : "-");
				copy_str(err_rec->s2, sizeof(err_rec->s2), hl_err);
				trim_newline(err_rec->s2);
			}
		}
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
			debug_log(RIG_DIR_INFO, i18n(MSG_RIG_DBG_ATU_STARTED),
				  reason ? reason : "RIG_OP_TUNE",
				  (attempt > 0) ? i18n(MSG_RIG_DBG_AFTER_RETRY) : "");
			return RIG_OK;
		}
		if (trc == -RIG_ENIMPL || trc == -RIG_ENAVAIL || trc == -RIG_EIO) {
			break;
		}
	}
	debug_log(RIG_DIR_ERROR, i18n(MSG_RIG_DBG_ATU_ERR),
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
		/* Behåll köad QSY/tune tills radion är öppen igen efter omkonfigurering. */
		if (!need_reconf && rig != NULL) {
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
				debug_log(RIG_DIR_INFO, "%s", i18n(MSG_RIG_DBG_CLOSED_PREV));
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
				rig_set_status_rec_locked(g_hl.loaded ? RIG_STAT_DISABLED : RIG_STAT_NO_HAMLIB,
							  NULL, NULL, 0);
			} else {
				g_rig_snap.state = RIG_CONN_CONNECTING;
				rig_set_status_rec_locked(RIG_STAT_CONNECTING, NULL, NULL, 0);
			}
			g_rig_snap.seq++;
			pthread_mutex_unlock(&g_rig_mutex);
		}

		/* Kontrollera omedelbart om USB/serieporten dragits ur så fd:n släpps direkt */
		if (rig != NULL && is_serial_dev && active_port[0] == '/') {
			struct stat st_cur;
			if (stat(active_port, &st_cur) != 0 ||
			    (have_active_rdev && st_cur.st_rdev != active_rdev)) {
				debug_log(RIG_DIR_ERROR, i18n(MSG_RIG_DBG_PORT_LOST),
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
				rig_set_status_rec_locked(RIG_STAT_USB_DISCONNECTED, NULL, NULL, 0);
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
				RigStatusRecord lrec;
				memset(&lrec, 0, sizeof(lrec));
				lrec.kind = (owner_pid > 0) ? RIG_STAT_LOCKED_PID : RIG_STAT_LOCKED;
				lrec.l1 = owner_pid;
				if (!logged_locked || logged_lock_pid != owner_pid) {
					char lock_msg[128];
					rig_format_status_rec(&lrec, lock_msg, sizeof(lock_msg));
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
				g_rig_status_rec = lrec;
				if (changed) {
					g_rig_snap.seq++;
				}
				pthread_mutex_unlock(&g_rig_mutex);
			} else if (!port_ready) {
				logged_locked = 0;
				logged_lock_pid = -1;
				if (!logged_port_missing) {
					debug_log(RIG_DIR_ERROR, i18n(MSG_RIG_DBG_WAIT_PORT),
						  local_cfg.port);
					logged_port_missing = 1;
				}
				pthread_mutex_lock(&g_rig_mutex);
				g_rig_snap.state = RIG_CONN_ERROR;
				g_rig_snap.perm_denied = 0;
				g_rig_snap.lock_owner_pid = 0;
				rig_set_status_rec_locked(RIG_STAT_WAIT_SERIAL, NULL, NULL, 0);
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
				rig_set_status_rec_locked(RIG_STAT_CONNECTING, cached_model_name, NULL, 0);
				pthread_mutex_unlock(&g_rig_mutex);

				RigConfig open_cfg = local_cfg;
				if (try_port && try_port[0] != '\0') {
					copy_str(open_cfg.port, sizeof(open_cfg.port), try_port);
				}

				RigStatusRecord err_rec;
				memset(&err_rec, 0, sizeof(err_rec));
				int perm_denied = 0;
				rig = open_rig_from_config(&open_cfg, &err_rec, &perm_denied);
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
					/* Porten är öppen. Grönt väntar på första svar från radion. */
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.state = RIG_CONN_CONNECTING;
					g_rig_snap.perm_denied = 0;
					g_rig_snap.lock_owner_pid = 0;
					rig_set_status_rec_locked(RIG_STAT_CONNECTING,
								  cached_model_name, NULL, 0);
					pthread_mutex_unlock(&g_rig_mutex);
				} else {
					char err_buf[128];
					rig_format_status_rec(&err_rec, err_buf, sizeof(err_buf));
					debug_log(RIG_DIR_ERROR, "%s", err_buf);
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.state = RIG_CONN_ERROR;
					g_rig_snap.perm_denied = perm_denied;
					g_rig_snap.lock_owner_pid = 0;
					g_rig_snap.seq++;
					g_rig_status_rec = err_rec;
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
					g_rig_snap.last_qsy_failed = 0;
					g_rig_snap.seq++;
					pthread_mutex_unlock(&g_rig_mutex);
				} else {
					debug_log(RIG_DIR_ERROR, i18n(MSG_RIG_DBG_SET_FREQ_ERR),
						  g_hl.rigerror ? g_hl.rigerror(rc) : "fel");
					pthread_mutex_lock(&g_rig_mutex);
					g_rig_snap.last_qsy_failed = 1;
					g_rig_snap.seq++;
					pthread_mutex_unlock(&g_rig_mutex);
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
						debug_log(RIG_DIR_ERROR, i18n(MSG_RIG_DBG_SET_MODE_ERR),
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

				int became_live = 0;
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
				}
				if (g_rig_snap.state != RIG_CONN_CONNECTED) {
					g_rig_snap.state = RIG_CONN_CONNECTED;
					g_rig_snap.perm_denied = 0;
					g_rig_snap.lock_owner_pid = 0;
					rig_set_status_rec_locked(RIG_STAT_CONNECTED,
								  cached_model_name, NULL, 0);
					became_live = 1;
				}
				if (changed || became_live) {
					last_khz = khz;
					if (mstr && mstr[0]) {
						copy_str(last_raw_mode, sizeof(last_raw_mode), mstr);
					}
					g_rig_snap.seq++;
				}
				pthread_mutex_unlock(&g_rig_mutex);
				if (became_live) {
					debug_log(RIG_DIR_INFO, i18n(MSG_RIG_DBG_CONNECTED),
						  cached_model_name,
						  active_port[0] ? active_port : "dummy");
				}
			} else {
				/* Hårt I/O-fel (urdragen USB/död fd) kopplar ned omedelbart;
				 * vanliga timeouts (t.ex. under TX/PTT) tolereras upp till 3 gånger. */
				if (frc == -RIG_EIO || frc == -RIG_EINTERNAL) {
					consec_errors = 4;
				} else {
					consec_errors++;
				}
				if (consec_errors >= 3) {
					debug_log(RIG_DIR_ERROR, i18n(MSG_RIG_DBG_LOST_CONTACT),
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
					rig_set_status_rec_locked(RIG_STAT_LOST_CONN, NULL, NULL, 0);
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
		if (atomic_load(&g_rig_running) && !g_rig_reconfigure &&
		    !(rig != NULL && (g_cmd_pending || g_tune_pending)) &&
		    g_rig_cond_inited) {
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
	rig_set_status_rec_locked(RIG_STAT_DISABLED, NULL, NULL, 0);
	pthread_mutex_unlock(&g_rig_mutex);

#ifdef HAVE_HAMLIB
	load_hamlib_runtime();
	if (!g_hl.loaded) {
		pthread_mutex_lock(&g_rig_mutex);
		rig_set_status_rec_locked(RIG_STAT_NO_HAMLIB, NULL, NULL, 0);
		pthread_mutex_unlock(&g_rig_mutex);
	}
#else
	pthread_mutex_lock(&g_rig_mutex);
	rig_set_status_rec_locked(RIG_STAT_NO_HAMLIB, NULL, NULL, 0);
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
		rig_set_status_rec_locked(RIG_STAT_NO_HAMLIB, NULL, NULL, 0);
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
		rig_set_status_rec_locked(RIG_STAT_DISABLED, NULL, NULL, 0);
		pthread_mutex_unlock(&g_rig_mutex);
	}
}

/**
 * @brief Stoppar CAT-tråden och stänger laddat Hamlib-bibliotek (dlclose).
 */
void rig_cat_cleanup(void)
{
	rig_cat_stop();
	rig_cat_hamlib_unload();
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
	RigStatusRecord srec = g_rig_status_rec;
	pthread_mutex_unlock(&g_rig_mutex);
	rig_format_status_rec(&srec, out->status_msg, sizeof(out->status_msg));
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

