/**
 * @file settings.c
 * @brief Stationsinställningar, ADIF-import och -export, fildialog samt inställningsmodalen (F12).
 */

#include "settings.h"
#include "net_sync.h"
#include "contest.h"
#include "db.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "qrz.h"
#include "tui.h"
#include "util.h"
#include "file_dialog.h"
#include "help.h"
#include "theme_editor.h"
#include "rig_cat.h"
#include "rig_settings.h"
#include "version.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

/**
 * @brief Läser in stationsinställningar från station.conf vid programstart.
 * @param filename Sökväg till konfigurationsfilen (station.conf).
 * @param st Struktur som fylls med inställningar.
 */
void load_station_settings(const char *filename, StationSettings *st)
{
	memset(st, 0, sizeof(*st));
	st->qrz_enabled = QRZ_MODE_OFF;
	st->qrz_log_enabled = QRZ_LOG_OFF;
	st->show_stats = 1;
	st->show_space_weather = 1;
	st->show_smeter = SMETER_MODE_DX;
	st->mouse_enabled = 1;
	st->show_notes = 1;
	st->show_cluster = 0;
	st->cluster_band_filter = 0;
	copy_str(st->cluster_host, sizeof(st->cluster_host), "dxc.w3lpl.net");
	st->cluster_port = 7373;
	st->theme = THEME_DEFAULT;
	st->qrz_username[0] = '\0';
	st->qrz_password[0] = '\0';
	st->qrz_api_key[0] = '\0';
	custom_theme_init_defaults(&st->custom_theme);
	copy_str(st->last_band, sizeof(st->last_band), "20 m");
	copy_str(st->last_freq, sizeof(st->last_freq), "14.200");
	copy_str(st->last_mode, sizeof(st->last_mode), "SSB");
	copy_str(st->db_name, sizeof(st->db_name), DEFAULT_LOG_NAME);
	rig_config_init_defaults(&st->rig);
	memset(&st->net_sync, 0, sizeof(st->net_sync));
	st->net_sync.port = NET_SYNC_DEFAULT_PORT;

	FILE *fp = fopen(filename, "r");
	if (fp == NULL) {
		set_custom_theme(&st->custom_theme);
		return;
	}

	int has_qrz_log_setting = 0;
	char line[1024];
	while (fgets(line, sizeof(line), fp) != NULL) {
		trim_newline(line);
		char *eq = strchr(line, '=');
		if (eq == NULL) continue;
		*eq = '\0';
		const char *key = line;
		const char *val = eq + 1;

		if (strcasecmp(key, "CALL") == 0) {
			copy_str(st->call, sizeof(st->call), val);
		} else if (strcasecmp(key, "OPERATOR_CALL") == 0) {
			copy_upper_str(st->operator_call, sizeof(st->operator_call), val);
			trim_str(st->operator_call);
		} else if (strcasecmp(key, "NAME") == 0) {
			copy_str(st->name, sizeof(st->name), val);
		} else if (strcasecmp(key, "QTH") == 0) {
			copy_str(st->qth, sizeof(st->qth), val);
		} else if (strcasecmp(key, "GRIDSQUARE") == 0) {
			copy_str(st->gridsquare, sizeof(st->gridsquare), val);
		} else if (strcasecmp(key, "TIMEZONE") == 0) {
			copy_str(st->timezone, sizeof(st->timezone), val);
		} else if (strcasecmp(key, "CQ_ZONE") == 0) {
			copy_str(st->cq_zone, sizeof(st->cq_zone), val);
		} else if (strcasecmp(key, "ITU_ZONE") == 0) {
			copy_str(st->itu_zone, sizeof(st->itu_zone), val);
		} else if (strcasecmp(key, "STATE") == 0) {
			copy_str(st->state, sizeof(st->state), val);
		} else if (strcasecmp(key, "DISTRICT") == 0) {
			copy_str(st->district, sizeof(st->district), val);
		} else if (strcasecmp(key, "COUNTY") == 0) {
			copy_str(st->county, sizeof(st->county), val);
		} else if (strcasecmp(key, "CLUB") == 0) {
			copy_upper_str(st->club, sizeof(st->club), val);
		} else if (strcasecmp(key, "EMAIL") == 0) {
			copy_str(st->email, sizeof(st->email), val);
		} else if (strcasecmp(key, "THEME") == 0) {
			int t = atoi(val);
			if (t >= 0 && t < THEME_COUNT) {
				st->theme = t;
			}
		} else if (strcasecmp(key, "CUSTOM_THEME") == 0) {
			CustomTheme ct_tmp;
			custom_theme_init_defaults(&ct_tmp);
			int parsed = sscanf(val, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
					    &ct_tmp.bg_main,
					    &ct_tmp.fg_text,
					    &ct_tmp.border,
					    &ct_tmp.border_active,
					    &ct_tmp.title,
					    &ct_tmp.label,
					    &ct_tmp.field_act_bg,
					    &ct_tmp.field_act_fg,
					    &ct_tmp.sel_bg,
					    &ct_tmp.sel_fg,
					    &ct_tmp.topbar_bg,
					    &ct_tmp.topbar_fg,
					    &ct_tmp.status_ok,
					    &ct_tmp.status_warn,
					    &ct_tmp.status_bar_bg,
					    &ct_tmp.status_bar_fg,
					    &ct_tmp.row_green_bg,
					    &ct_tmp.row_yellow_bg,
					    &ct_tmp.row_red_bg);
			if (parsed == 14 || parsed == 19) {
				int *fields[19] = {
					&ct_tmp.bg_main, &ct_tmp.fg_text, &ct_tmp.border, &ct_tmp.border_active,
					&ct_tmp.title, &ct_tmp.label, &ct_tmp.field_act_bg, &ct_tmp.field_act_fg,
					&ct_tmp.sel_bg, &ct_tmp.sel_fg, &ct_tmp.topbar_bg, &ct_tmp.topbar_fg,
					&ct_tmp.status_ok, &ct_tmp.status_warn, &ct_tmp.status_bar_bg,
					&ct_tmp.status_bar_fg, &ct_tmp.row_green_bg, &ct_tmp.row_yellow_bg,
					&ct_tmp.row_red_bg
				};
				for (int ci = 0; ci < 19; ++ci) {
					if (*fields[ci] < 0 || *fields[ci] >= CUSTOM_PALETTE_SIZE) {
						*fields[ci] = 0;
					}
				}
				st->custom_theme = ct_tmp;
			}
		} else if (strcasecmp(key, "SMCB") == 0) {
			/* Bakåtkompatibilitet: ignorera äldre SMCB-nyckel i station.conf */
		} else if (strcasecmp(key, "QRZ_USER") == 0) {
			copy_str(st->qrz_username, sizeof(st->qrz_username), val);
		} else if (strcasecmp(key, "QRZ_PASS") == 0) {
			copy_str(st->qrz_password, sizeof(st->qrz_password), val);
		} else if (strcasecmp(key, "QRZ_API_KEY") == 0) {
			copy_str(st->qrz_api_key, sizeof(st->qrz_api_key), val);
		} else if (strcasecmp(key, "QRZ_ENABLED") == 0) {
			if (strcasecmp(val, "auto") == 0 || strcmp(val, "1") == 0) {
				st->qrz_enabled = QRZ_MODE_AUTO;
			} else if (strcasecmp(val, "manual") == 0 || strcasecmp(val, "manuell") == 0 || strcmp(val, "2") == 0) {
				st->qrz_enabled = QRZ_MODE_MANUAL;
			} else {
				st->qrz_enabled = QRZ_MODE_OFF;
			}
		} else if (strcasecmp(key, "QRZ_LOG_ENABLED") == 0) {
			has_qrz_log_setting = 1;
			if (strcasecmp(val, "auto") == 0 || strcasecmp(val, "automatisk") == 0 || strcmp(val, "1") == 0) {
				st->qrz_log_enabled = QRZ_LOG_AUTO;
			} else if (strcasecmp(val, "manual") == 0 || strcasecmp(val, "manuell") == 0 || strcmp(val, "2") == 0) {
				st->qrz_log_enabled = QRZ_LOG_MANUAL;
			} else {
				st->qrz_log_enabled = QRZ_LOG_OFF;
			}
		} else if (strcasecmp(key, "AUTO_RST") == 0) {
			st->auto_rst_59 = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "FILTER_LOG") == 0) {
			st->filter_log = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_STATS") == 0 || strcasecmp(key, "STATS") == 0) {
			st->show_stats = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_SW") == 0 || strcasecmp(key, "SHOW_SPACE_WEATHER") == 0 || strcasecmp(key, "SPACE_WEATHER") == 0) {
			st->show_space_weather = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_SMETER") == 0 || strcasecmp(key, "SMETER") == 0) {
			int sm = atoi(val);
			if (sm < SMETER_MODE_OFF || sm > SMETER_MODE_BOTH) sm = SMETER_MODE_DX;
			st->show_smeter = sm;
		} else if (strcasecmp(key, "MOUSE_ENABLED") == 0 || strcasecmp(key, "MOUSE") == 0) {
			st->mouse_enabled = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_NOTES") == 0 || strcasecmp(key, "NOTES") == 0) {
			st->show_notes = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_CLUSTER") == 0 || strcasecmp(key, "CLUSTER") == 0) {
			st->show_cluster = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "CLUSTER_BAND_FILTER") == 0 || strcasecmp(key, "CLUSTER_FILTER") == 0) {
			st->cluster_band_filter = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "CLUSTER_HOST") == 0 && val[0] != '\0') {
			copy_str(st->cluster_host, sizeof(st->cluster_host), val);
		} else if (strcasecmp(key, "CLUSTER_PORT") == 0 && val[0] != '\0') {
			int p = atoi(val);
			if (p > 0 && p < 65536) st->cluster_port = p;
		} else if (strcasecmp(key, "FREQ") == 0 && val[0] != '\0') {
			char norm[32];
			parse_and_normalize_freq(val, norm, sizeof(norm));
			copy_str(st->last_freq, sizeof(st->last_freq), norm[0] ? norm : val);
		} else if (strcasecmp(key, "BAND") == 0 && val[0] != '\0') {
			format_band_display(val, st->last_band, sizeof(st->last_band));
		} else if (strcasecmp(key, "MODE") == 0 && val[0] != '\0') {
			copy_str(st->last_mode, sizeof(st->last_mode), val);
			to_upper_str(st->last_mode);
		} else if ((strcasecmp(key, "DB_FILE") == 0 || strcasecmp(key, "DATABASE") == 0) && val[0] != '\0') {
			normalize_db_name(val, st->db_name, sizeof(st->db_name));
		} else if (strcasecmp(key, "RIG_ENABLED") == 0) {
			st->rig.enabled = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "NET_SYNC_ENABLED") == 0) {
			st->net_sync.enabled = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "NET_SYNC_PRIO") == 0) {
			st->net_sync.prio = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "NET_SYNC_PORT") == 0 || strcasecmp(key, "NET_SYNC_UDP_PORT") == 0) {
			int p = atoi(val);
			if (p > 0 && p < 65535) st->net_sync.port = p;
		} else if (strcasecmp(key, "NET_SYNC_TCP_PORT") == 0) {
			int p = atoi(val);
			if (p >= 0 && p <= 65535) st->net_sync.tcp_port = p;
		} else if (strcasecmp(key, "NET_SYNC_BIND") == 0) {
			copy_str(st->net_sync.bind_addr, sizeof(st->net_sync.bind_addr), val);
			trim_str(st->net_sync.bind_addr);
		} else if (strcasecmp(key, "NET_SYNC_PEERS") == 0) {
			copy_str(st->net_sync.peers, sizeof(st->net_sync.peers), val);
		} else if (strcasecmp(key, "NET_SYNC_PIN") == 0) {
			copy_str(st->net_sync.pin, sizeof(st->net_sync.pin), val);
		} else if (strcasecmp(key, "RIG_CONN_TYPE") == 0) {
			int ct = atoi(val);
			if (ct >= 0 && ct <= 2) st->rig.conn_type = ct;
		} else if (strcasecmp(key, "RIG_MODEL") == 0 && val[0] != '\0') {
			int m = atoi(val);
			if (m > 0) st->rig.model_id = m;
		} else if (strcasecmp(key, "RIG_PORT") == 0) {
			copy_str(st->rig.port, sizeof(st->rig.port), val);
		} else if (strcasecmp(key, "RIG_BAUD") == 0) {
			int b = atoi(val);
			if (b >= 0) st->rig.baud_rate = b;
		} else if (strcasecmp(key, "RIG_DATA_BITS") == 0) {
			int d = atoi(val);
			if (d == 0 || d == 7 || d == 8) st->rig.data_bits = d;
		} else if (strcasecmp(key, "RIG_STOP_BITS") == 0) {
			int s = atoi(val);
			if (s == 0 || s == 1 || s == 2) st->rig.stop_bits = s;
		} else if (strcasecmp(key, "RIG_PARITY") == 0) {
			int p = atoi(val);
			if (p >= 0 && p <= 3) st->rig.parity = p;
		} else if (strcasecmp(key, "RIG_HANDSHAKE") == 0) {
			int h = atoi(val);
			if (h >= 0 && h <= 3) st->rig.handshake = h;
		} else if (strcasecmp(key, "RIG_DTR") == 0) {
			int d = atoi(val);
			if (d >= 0 && d <= 2) st->rig.dtr_state = d;
		} else if (strcasecmp(key, "RIG_RTS") == 0) {
			int r = atoi(val);
			if (r >= 0 && r <= 2) st->rig.rts_state = r;
		} else if (strcasecmp(key, "RIG_CIV_ADDR") == 0) {
			copy_str(st->rig.civ_addr, sizeof(st->rig.civ_addr), val);
		} else if (strcasecmp(key, "RIG_POLL_MS") == 0) {
			int pm = atoi(val);
			if (pm >= 20 && pm <= 5000) st->rig.poll_ms = pm;
		} else if (strcasecmp(key, "RIG_TIMEOUT_MS") == 0) {
			int tm = atoi(val);
			if (tm >= 100 && tm <= 10000) st->rig.timeout_ms = tm;
		} else if (strcasecmp(key, "RIG_EXTRA_CONF") == 0) {
			copy_str(st->rig.extra_conf, sizeof(st->rig.extra_conf), val);
		} else if (strcasecmp(key, "RIG_SYNC_MODE") == 0) {
			int sm = atoi(val);
			if (sm >= 0 && sm <= 2) st->rig.sync_mode = sm;
		} else if (strcasecmp(key, "RIG_QSY_ON_SPOT") == 0) {
			st->rig.qsy_on_spot = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "RIG_SPOT_AUTO_MODE") == 0) {
			int am = atoi(val);
			if (am >= 0 && am <= 2) st->rig.spot_auto_mode = am;
		} else if (strcasecmp(key, "RIG_QSY_ON_FORM_EDIT") == 0) {
			st->rig.qsy_on_form_edit = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "RIG_TUNE_ON_BAND_CHANGE") == 0) {
			st->rig.tune_on_band_change = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "RIG_SMETER_DB_PER_S") == 0) {
			int step = atoi(val);
			st->rig.smeter_db_per_s = (step == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
		} else if (strcasecmp(key, "RIG_SMETER_S9_HF_DBM") == 0) {
			int dbm = atoi(val);
			if (dbm >= -120 && dbm <= -40) st->rig.smeter_s9_hf_dbm = dbm;
		} else if (strcasecmp(key, "RIG_SMETER_S9_VHF_DBM") == 0) {
			int dbm = atoi(val);
			if (dbm >= -120 && dbm <= -40) st->rig.smeter_s9_vhf_dbm = dbm;
		} else if (strcasecmp(key, "RIG_SMETER_DECAY_DB_SEC") == 0) {
			int dec = atoi(val);
			st->rig.smeter_decay_db_sec = (dec == 6) ? 6 : RIG_SMETER_DECAY_DB_SEC;
		}
	}
	fclose(fp);
	if (st->operator_call[0] != '\0' && st->call[0] != '\0' &&
	    strcasecmp(st->operator_call, st->call) == 0) {
		st->operator_call[0] = '\0';
	}
	if (!has_qrz_log_setting) {
		if (st->qrz_username[0] != '\0' && st->qrz_password[0] != '\0') {
			st->qrz_log_enabled = QRZ_LOG_MANUAL;
		} else {
			st->qrz_log_enabled = QRZ_LOG_OFF;
		}
	}
	set_custom_theme(&st->custom_theme);
}

#define CONFIG_BACKUP_COUNT 5

/**
 * @brief Uppdaterar en 64-bitars FNV-1a-hash med angivna bytes.
 */
static uint64_t fnv1a64_update(uint64_t hash, const unsigned char *data, size_t len)
{
	for (size_t i = 0; i < len; ++i) {
		hash ^= (uint64_t)data[i];
		hash *= 1099511628211ULL;
	}
	return hash;
}

/**
 * @brief Beräknar 64-bitars checksumma över alla rader utom CHECKSUM= i en öppen konfigurationsfil.
 */
static int compute_config_checksum_fp(FILE *fp, uint64_t *out_hash,
				      char *found_checksum, size_t found_sz,
				      int *out_has_checksum)
{
	if (fp == NULL || out_hash == NULL) return -1;
	if (found_checksum && found_sz > 0) found_checksum[0] = '\0';
	if (out_has_checksum) *out_has_checksum = 0;

	uint64_t hash = 14695981039346656037ULL;
	char line[1024];
	while (fgets(line, sizeof(line), fp) != NULL) {
		trim_newline(line);
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (strncasecmp(p, "CHECKSUM=", 9) == 0) {
			if (out_has_checksum) *out_has_checksum = 1;
			if (found_checksum && found_sz > 0) {
				copy_str(found_checksum, found_sz, p + 9);
				trim_str(found_checksum);
			}
			continue;
		}
		hash = fnv1a64_update(hash, (const unsigned char *)line, strlen(line));
		unsigned char nl = '\n';
		hash = fnv1a64_update(hash, &nl, 1);
	}
	if (ferror(fp)) return -1;
	*out_hash = hash;
	return 0;
}

/**
 * @brief Kontrollerar om konfigurationsfilens CHECKSUM-rad stämmer med filinnehållet.
 */
ConfigChecksumStatus verify_station_config_checksum(const char *filename)
{
	if (filename == NULL || filename[0] == '\0') return CONFIG_CHECKSUM_NOFILE;
	if (access(filename, F_OK) != 0) return CONFIG_CHECKSUM_NOFILE;

	FILE *fp = fopen(filename, "r");
	if (fp == NULL) return CONFIG_CHECKSUM_MISMATCH;

	uint64_t hash = 0;
	char found[64] = "";
	int has_checksum = 0;
	int rc = compute_config_checksum_fp(fp, &hash, found, sizeof(found), &has_checksum);
	fclose(fp);
	if (rc != 0) return CONFIG_CHECKSUM_MISMATCH;
	if (!has_checksum || found[0] == '\0') return CONFIG_CHECKSUM_MISSING;

	char expected[32];
	snprintf(expected, sizeof(expected), "%016llX", (unsigned long long)hash);
	return (strcasecmp(expected, found) == 0) ? CONFIG_CHECKSUM_OK : CONFIG_CHECKSUM_MISMATCH;
}

/**
 * @brief Skriver uppdaterad giltig CHECKSUM-rad till en accepterad konfigurationsfil (atomärt med 0600).
 */
int update_station_config_checksum(const char *filename)
{
	if (filename == NULL || filename[0] == '\0') return -1;
	FILE *in = fopen(filename, "r");
	if (in == NULL) return -1;

	char tmp_path[PATH_MAX];
	int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.chk.%ld", filename, (long)getpid());
	if (tn < 0 || tn >= (int)sizeof(tmp_path)) {
		fclose(in);
		return -1;
	}
	unlink(tmp_path);
	int fd = open(tmp_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) {
		fclose(in);
		return -1;
	}
	(void)fchmod(fd, 0600);
	FILE *out = fdopen(fd, "w");
	if (out == NULL) {
		close(fd);
		unlink(tmp_path);
		fclose(in);
		return -1;
	}

	uint64_t hash = 14695981039346656037ULL;
	char line[1024];
	while (fgets(line, sizeof(line), in) != NULL) {
		trim_newline(line);
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (strncasecmp(p, "CHECKSUM=", 9) == 0) {
			continue;
		}
		hash = fnv1a64_update(hash, (const unsigned char *)line, strlen(line));
		unsigned char nl = '\n';
		hash = fnv1a64_update(hash, &nl, 1);
		fprintf(out, "%s\n", line);
	}
	int read_err = ferror(in);
	fclose(in);

	fprintf(out, "CHECKSUM=%016llX\n", (unsigned long long)hash);
	int write_err = ferror(out);
	if (fclose(out) != 0 || read_err || write_err) {
		unlink(tmp_path);
		return -1;
	}
	if (rename(tmp_path, filename) != 0) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(filename, 0600);
	return 0;
}

/**
 * @brief Returnerar 1 om minst en backupfil (.1) finns för konfigurationsfilen, annars 0.
 */
int has_station_config_backup(const char *filename)
{
	if (filename == NULL || filename[0] == '\0') return 0;
	char bak1[PATH_MAX];
	int n = snprintf(bak1, sizeof(bak1), "%s.1", filename);
	if (n < 0 || n >= (int)sizeof(bak1)) return 0;
	return (access(bak1, F_OK) == 0) ? 1 : 0;
}

/**
 * @brief Jämför två filer byte för byte och returnerar 1 om de är identiska, annars 0.
 */
static int config_files_identical(const char *path_a, const char *path_b)
{
	FILE *fa = fopen(path_a, "rb");
	if (fa == NULL) return 0;
	FILE *fb = fopen(path_b, "rb");
	if (fb == NULL) {
		fclose(fa);
		return 0;
	}

	unsigned char ba[4096];
	unsigned char bb[4096];
	int same = 1;
	while (1) {
		size_t na = fread(ba, 1, sizeof(ba), fa);
		size_t nb = fread(bb, 1, sizeof(bb), fb);
		if (na != nb || (na > 0 && memcmp(ba, bb, na) != 0)) {
			same = 0;
			break;
		}
		if (na == 0) {
			if (ferror(fa) || ferror(fb)) same = 0;
			break;
		}
	}

	fclose(fa);
	fclose(fb);
	return same;
}

/**
 * @brief Kopierar en konfigurationsfil med restriktiva rättigheter (0600).
 */
static int copy_config_backup_file(const char *src_path, const char *dst_path)
{
	FILE *in = fopen(src_path, "rb");
	if (in == NULL) return -1;

	unlink(dst_path);
	int fd = open(dst_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) {
		fclose(in);
		return -1;
	}
	(void)fchmod(fd, 0600);

	FILE *out = fdopen(fd, "wb");
	if (out == NULL) {
		close(fd);
		unlink(dst_path);
		fclose(in);
		return -1;
	}

	unsigned char buf[4096];
	size_t n;
	int err = 0;
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
		if (fwrite(buf, 1, n, out) != n) {
			err = 1;
			break;
		}
	}
	if (ferror(in)) err = 1;
	fclose(in);
	if (fclose(out) != 0) err = 1;
	if (err) {
		unlink(dst_path);
		return -1;
	}
	(void)chmod(dst_path, 0600);
	return 0;
}

/**
 * @brief Roterar befintliga backupfiler (.1 .. .5) och säkerhetskopierar aktuell konfigurationsfil till .1.
 */
static void rotate_config_backups(const char *filename)
{
	char src_path[PATH_MAX];
	char dst_path[PATH_MAX];

	for (int i = CONFIG_BACKUP_COUNT - 1; i >= 1; --i) {
		int n1 = snprintf(src_path, sizeof(src_path), "%s.%d", filename, i);
		int n2 = snprintf(dst_path, sizeof(dst_path), "%s.%d", filename, i + 1);
		if (n1 < 0 || n1 >= (int)sizeof(src_path) ||
		    n2 < 0 || n2 >= (int)sizeof(dst_path)) {
			continue;
		}
		if (access(src_path, F_OK) == 0) {
			(void)rename(src_path, dst_path);
		}
	}

	int n1 = snprintf(dst_path, sizeof(dst_path), "%s.1", filename);
	if (n1 > 0 && n1 < (int)sizeof(dst_path)) {
		(void)copy_config_backup_file(filename, dst_path);
	}
}

/**
 * @brief Återställer konfigurationsfilen från närmaste backup (.1) och skiftar .2..5 ett steg framåt.
 */
int rollback_station_config(const char *filename)
{
	if (filename == NULL || filename[0] == '\0') return -1;

	char bak1[PATH_MAX];
	int n1 = snprintf(bak1, sizeof(bak1), "%s.1", filename);
	if (n1 < 0 || n1 >= (int)sizeof(bak1) || access(bak1, F_OK) != 0) {
		return -1;
	}

	char tmp_path[PATH_MAX];
	int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.rb.%ld", filename, (long)getpid());
	if (tn < 0 || tn >= (int)sizeof(tmp_path)) return -1;

	if (copy_config_backup_file(bak1, tmp_path) != 0) {
		return -1;
	}
	if (rename(tmp_path, filename) != 0) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(filename, 0600);

	/* Skifta .2 -> .1, .3 -> .2, ... så att upprepad rollback kan stega vidare bakåt */
	unlink(bak1);
	char src_path[PATH_MAX];
	char dst_path[PATH_MAX];
	for (int i = 2; i <= CONFIG_BACKUP_COUNT; ++i) {
		int a = snprintf(src_path, sizeof(src_path), "%s.%d", filename, i);
		int b = snprintf(dst_path, sizeof(dst_path), "%s.%d", filename, i - 1);
		if (a < 0 || a >= (int)sizeof(src_path) ||
		    b < 0 || b >= (int)sizeof(dst_path)) {
			continue;
		}
		if (access(src_path, F_OK) == 0) {
			(void)rename(src_path, dst_path);
		}
	}
	return 0;
}

/**
 * @brief Sparar stationsinställningar till station.conf på disk och roterar upp till 5 backuper (.1-.5) vid ändring.
 * @param filename Sökväg till konfigurationsfilen (station.conf).
 * @param st Struktur med aktuella inställningar.
 * @return 0 vid framgång, -1 vid fel.
 */
int save_station_settings(const char *filename, const StationSettings *st)
{
	if (filename == NULL || filename[0] == '\0' || st == NULL) return -1;
	const char *app_dir = get_app_data_dir();
	if (strncmp(filename, app_dir, strlen(app_dir)) == 0) {
		ensure_app_data_dir();
	}

	char tmp_path[PATH_MAX];
	int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", filename, (long)getpid());
	if (tn < 0 || tn >= (int)sizeof(tmp_path)) return -1;
	unlink(tmp_path);
	int fd = open(tmp_path, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd < 0) return -1;
	(void)fchmod(fd, 0600);

	FILE *fp = fdopen(fd, "w+");
	if (fp == NULL) {
		close(fd);
		unlink(tmp_path);
		return -1;
	}
	fprintf(fp, "CALL=%s\n", st->call);
	if (st->operator_call[0] != '\0' && strcasecmp(st->operator_call, st->call) != 0) {
		char op_up[sizeof(st->operator_call)];
		copy_upper_str(op_up, sizeof(op_up), st->operator_call);
		trim_str(op_up);
		if (op_up[0] != '\0' && strcasecmp(op_up, st->call) != 0) {
			fprintf(fp, "OPERATOR_CALL=%s\n", op_up);
		}
	}
	fprintf(fp, "NAME=%s\n", st->name);
	fprintf(fp, "QTH=%s\n", st->qth);
	fprintf(fp, "GRIDSQUARE=%s\n", st->gridsquare);
	fprintf(fp, "TIMEZONE=%s\n", st->timezone);
	fprintf(fp, "CQ_ZONE=%s\n", st->cq_zone);
	fprintf(fp, "ITU_ZONE=%s\n", st->itu_zone);
	fprintf(fp, "STATE=%s\n", st->state);
	fprintf(fp, "DISTRICT=%s\n", st->district);
	fprintf(fp, "COUNTY=%s\n", st->county);
	char club_up[sizeof(st->club)];
	copy_upper_str(club_up, sizeof(club_up), st->club);
	fprintf(fp, "CLUB=%s\n", club_up);
	fprintf(fp, "EMAIL=%s\n", st->email);
	fprintf(fp, "THEME=%d\n", st->theme);
	fprintf(fp, "CUSTOM_THEME=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
		st->custom_theme.bg_main,
		st->custom_theme.fg_text,
		st->custom_theme.border,
		st->custom_theme.border_active,
		st->custom_theme.title,
		st->custom_theme.label,
		st->custom_theme.field_act_bg,
		st->custom_theme.field_act_fg,
		st->custom_theme.sel_bg,
		st->custom_theme.sel_fg,
		st->custom_theme.topbar_bg,
		st->custom_theme.topbar_fg,
		st->custom_theme.status_ok,
		st->custom_theme.status_warn,
		st->custom_theme.status_bar_bg,
		st->custom_theme.status_bar_fg,
		st->custom_theme.row_green_bg,
		st->custom_theme.row_yellow_bg,
		st->custom_theme.row_red_bg);
	fprintf(fp, "QRZ_USER=%s\n", st->qrz_username);
	fprintf(fp, "QRZ_PASS=%s\n", st->qrz_password);
	fprintf(fp, "QRZ_API_KEY=%s\n", st->qrz_api_key);
	fprintf(fp, "QRZ_ENABLED=%d\n", st->qrz_enabled);
	fprintf(fp, "QRZ_LOG_ENABLED=%d\n", st->qrz_log_enabled);
	fprintf(fp, "AUTO_RST=%d\n", st->auto_rst_59 ? 1 : 0);
	fprintf(fp, "FILTER_LOG=%d\n", st->filter_log ? 1 : 0);
	fprintf(fp, "SHOW_STATS=%d\n", st->show_stats ? 1 : 0);
	fprintf(fp, "SHOW_SW=%d\n", st->show_space_weather ? 1 : 0);
	fprintf(fp, "SHOW_SMETER=%d\n",
		(st->show_smeter >= SMETER_MODE_OFF && st->show_smeter <= SMETER_MODE_BOTH) ?
		st->show_smeter : SMETER_MODE_DX);
	fprintf(fp, "MOUSE_ENABLED=%d\n", st->mouse_enabled ? 1 : 0);
	fprintf(fp, "SHOW_NOTES=%d\n", st->show_notes ? 1 : 0);
	fprintf(fp, "SHOW_CLUSTER=%d\n", st->show_cluster ? 1 : 0);
	fprintf(fp, "CLUSTER_BAND_FILTER=%d\n", st->cluster_band_filter ? 1 : 0);
	fprintf(fp, "CLUSTER_HOST=%s\n", st->cluster_host[0] ? st->cluster_host : "dxc.w3lpl.net");
	fprintf(fp, "CLUSTER_PORT=%d\n", st->cluster_port > 0 ? st->cluster_port : 7373);
	fprintf(fp, "FREQ=%s\n", st->last_freq);
	fprintf(fp, "BAND=%s\n", st->last_band);
	fprintf(fp, "MODE=%s\n", st->last_mode);
	fprintf(fp, "DB_FILE=%s\n", st->db_name[0] ? st->db_name : DEFAULT_LOG_NAME);
	fprintf(fp, "RIG_ENABLED=%d\n", st->rig.enabled ? 1 : 0);
	fprintf(fp, "NET_SYNC_ENABLED=%d\n", st->net_sync.enabled ? 1 : 0);
	fprintf(fp, "NET_SYNC_PRIO=%d\n", st->net_sync.prio ? 1 : 0);
	fprintf(fp, "NET_SYNC_PORT=%d\n", st->net_sync.port > 0 ? st->net_sync.port : NET_SYNC_DEFAULT_PORT);
	fprintf(fp, "NET_SYNC_TCP_PORT=%d\n", st->net_sync.tcp_port >= 0 ? st->net_sync.tcp_port : 0);
	fprintf(fp, "NET_SYNC_BIND=%s\n", st->net_sync.bind_addr);
	fprintf(fp, "NET_SYNC_PEERS=%s\n", st->net_sync.peers);
	fprintf(fp, "NET_SYNC_PIN=%s\n", st->net_sync.pin);
	fprintf(fp, "RIG_CONN_TYPE=%d\n", st->rig.conn_type);
	fprintf(fp, "RIG_MODEL=%d\n", st->rig.model_id);
	fprintf(fp, "RIG_PORT=%s\n", st->rig.port);
	fprintf(fp, "RIG_BAUD=%d\n", st->rig.baud_rate);
	fprintf(fp, "RIG_DATA_BITS=%d\n", st->rig.data_bits);
	fprintf(fp, "RIG_STOP_BITS=%d\n", st->rig.stop_bits);
	fprintf(fp, "RIG_PARITY=%d\n", st->rig.parity);
	fprintf(fp, "RIG_HANDSHAKE=%d\n", st->rig.handshake);
	fprintf(fp, "RIG_DTR=%d\n", st->rig.dtr_state);
	fprintf(fp, "RIG_RTS=%d\n", st->rig.rts_state);
	fprintf(fp, "RIG_CIV_ADDR=%s\n", st->rig.civ_addr);
	fprintf(fp, "RIG_POLL_MS=%d\n", st->rig.poll_ms);
	fprintf(fp, "RIG_TIMEOUT_MS=%d\n", st->rig.timeout_ms);
	fprintf(fp, "RIG_EXTRA_CONF=%s\n", st->rig.extra_conf);
	fprintf(fp, "RIG_SYNC_MODE=%d\n", st->rig.sync_mode);
	fprintf(fp, "RIG_QSY_ON_SPOT=%d\n", st->rig.qsy_on_spot ? 1 : 0);
	fprintf(fp, "RIG_SPOT_AUTO_MODE=%d\n", st->rig.spot_auto_mode);
	fprintf(fp, "RIG_QSY_ON_FORM_EDIT=%d\n", st->rig.qsy_on_form_edit ? 1 : 0);
	fprintf(fp, "RIG_TUNE_ON_BAND_CHANGE=%d\n", st->rig.tune_on_band_change ? 1 : 0);
	fprintf(fp, "RIG_SMETER_DB_PER_S=%d\n",
		(st->rig.smeter_db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S);
	fprintf(fp, "RIG_SMETER_S9_HF_DBM=%d\n", st->rig.smeter_s9_hf_dbm);
	fprintf(fp, "RIG_SMETER_S9_VHF_DBM=%d\n", st->rig.smeter_s9_vhf_dbm);
	fprintf(fp, "RIG_SMETER_DECAY_DB_SEC=%d\n",
		(st->rig.smeter_decay_db_sec == 6) ? 6 : RIG_SMETER_DECAY_DB_SEC);

	/* Beräkna och lägg till CHECKSUM-rad sist i filen */
	uint64_t checksum = 0;
	if (fflush(fp) == 0) {
		rewind(fp);
		if (compute_config_checksum_fp(fp, &checksum, NULL, 0, NULL) == 0) {
			if (fseek(fp, 0, SEEK_END) == 0) {
				fprintf(fp, "CHECKSUM=%016llX\n", (unsigned long long)checksum);
			}
		}
	}

	int write_err = ferror(fp);
	if (fclose(fp) != 0 || write_err) {
		unlink(tmp_path);
		return -1;
	}
	if (access(filename, F_OK) == 0) {
		if (config_files_identical(filename, tmp_path)) {
			unlink(tmp_path);
			(void)chmod(filename, 0600);
			return 0;
		}
		rotate_config_backups(filename);
	}
	if (rename(tmp_path, filename) != 0) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(filename, 0600);
	return 0;
}

/**
 * @brief Rensa hela loggboken i minnet och på disk (qsolog.adi skrivs över med tom ADIF 3.1.8-header).
 * @param log_list Logglistan.
 * @param st Stationsinställningar.
 * @return 0 vid framgång, -1 vid fel.
 */
int clear_log_book(QSOList *log_list, const StationSettings *st)
{
	(void)st;
	if (log_list != NULL) {
		log_list->count = 0;
	}
	invalidate_log_stats_cache();
	if (db_is_open()) {
		db_clear_all_qsos();
	} else {
		FILE *fp = fopen(LOG_FILE, "w");
		if (fp == NULL) return -1;
		write_adif_header(fp);
		fclose(fp);
	}
	return 0;
}

/**
 * @brief Slutbehandlar ett importerat QSO:
 * Normaliserar versaler, datum, tid, frekvens, band, standard-RST, DXCC och beräknar QRB.
 * Sätter handled = 0 (importerade rader markeras alltid som nya).
 * @param current Det importerade QSO:t.
 * @param st Stationsinställningar.
 */
void finalize_imported_qso(QSO *current, const StationSettings *st)
{
	to_upper_str(current->call);
	to_upper_str(current->gridsquare);

	/* Formatera datum och tid */
	if (current->date[0] != '\0') {
		format_date_yyyy_mm_dd(current->date, current->date, sizeof(current->date));
	}
	if (current->time_utc[0] != '\0') {
		format_time_hh_mm(current->time_utc, current->time_utc, sizeof(current->time_utc));
	}

	/* Frekvens och band */
	if (current->freq[0] != '\0') {
		char norm_freq[32];
		parse_and_normalize_freq_adif(current->freq, norm_freq, sizeof(norm_freq));
		if (norm_freq[0] != '\0') {
			copy_str(current->freq, sizeof(current->freq), norm_freq);
		}
	}
	if (current->band[0] != '\0') {
		format_band_display(current->band, current->band, sizeof(current->band));
	} else if (current->freq[0] != '\0') {
		resolve_band_from_freq(current->freq, current->band, sizeof(current->band));
	}
	if (current->band[0] == '\0') {
		copy_str(current->band, sizeof(current->band), "20 m");
	}
	if (current->freq[0] == '\0') {
		int bidx = find_band_index(current->band);
		if (bidx >= 0) copy_str(current->freq, sizeof(current->freq), BAND_DEFAULT_FREQ[bidx]);
		else copy_str(current->freq, sizeof(current->freq), "14.200");
	}

	/* Trafiksätt */
	if (current->mode[0] == '\0') {
		copy_str(current->mode, sizeof(current->mode), "SSB");
	}
	to_upper_str(current->mode);

	/* DXCC */
	if (current->dxcc[0] == '\0' && current->call[0] != '\0') {
		lookup_dxcc(current->call, current->dxcc, sizeof(current->dxcc));
	}

	/* Avstånd (QRB i hela kilometer) */
	if (current->distance[0] == '\0' && st != NULL) {
		char calc_qrb[32];
		compute_qrb_str(st, current, calc_qrb, sizeof(calc_qrb));
		if (calc_qrb[0] != '\0' && strcmp(calc_qrb, "-") != 0) {
			int d_val = (int)atol(calc_qrb);
			if (d_val > 0) {
				snprintf(current->distance, sizeof(current->distance), "%d", d_val);
			}
		}
	} else if (current->distance[0] != '\0') {
		int d_val = (int)atol(current->distance);
		if (d_val > 0) {
			snprintf(current->distance, sizeof(current->distance), "%d", d_val);
		}
	}

	/* Operatör: om ADIF saknar <OPERATOR> används stationens anropssignal */
	if (current->operator_call[0] == '\0' && st != NULL && st->call[0] != '\0') {
		copy_upper_str(current->operator_call, sizeof(current->operator_call), st->call);
		trim_str(current->operator_call);
	} else if (current->operator_call[0] != '\0') {
		to_upper_str(current->operator_call);
		trim_str(current->operator_call);
	}

	/* Rader som importeras markeras alltid som nya (handled = 0) */
	current->handled = 0;
}

/**
 * @brief Importerar och slår samman ADIF-poster från en minnesbuffert till aktuell logg.
 * Sorterar listan kronologiskt och sparar till databasen.
 * @param content Pekare till minnesbuffert innehållande ADIF-data.
 * @param content_len Storlek på bufferten.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @param mark_as_handled 1 om de importerade QSO:na ska markeras som hanterade (handled=1), 0 för nya.
 * @param progress_title Titel för förloppsrutan (eller NULL för tyst läge utan UI-uppritning).
 * @return Antal importerade poster, eller -1 vid fel.
 */
static void backfill_qrz_logid_if_missing(QSOList *list, const QSO *incoming)
{
	if (!list || !incoming || incoming->qrz_logid[0] == '\0') return;
	for (size_t i = 0; i < list->count; ++i) {
		QSO *ex = &list->items[i];
		if (ex->qrz_logid[0] != '\0') continue;
		if (strcasecmp(ex->call, incoming->call) == 0 &&
		    strcmp(ex->date, incoming->date) == 0 &&
		    strcmp(ex->time_utc, incoming->time_utc) == 0 &&
		    strcasecmp(ex->band, incoming->band) == 0) {
			copy_str(ex->qrz_logid, sizeof(ex->qrz_logid), incoming->qrz_logid);
			if (db_is_open() && ex->id > 0) {
				db_set_qrz_logid(ex->id, ex->qrz_logid);
			}
			break;
		}
	}
}

static uint32_t import_qso_hash(const QSO *q)
{
	char norm_t[16];
	normalize_time_adif(q->time_utc, norm_t, sizeof(norm_t));

	uint32_t h = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)q->call; *p; ++p) {
		h ^= (uint32_t)toupper(*p); h *= 16777619u;
	}
	h ^= 0xFFu; h *= 16777619u;
	for (const unsigned char *p = (const unsigned char *)q->date; *p; ++p) {
		h ^= *p; h *= 16777619u;
	}
	h ^= 0xFFu; h *= 16777619u;
	for (const unsigned char *p = (const unsigned char *)norm_t; *p; ++p) {
		h ^= *p; h *= 16777619u;
	}
	return h;
}

typedef struct {
	size_t *buckets;
	size_t mask;
	size_t count;
} ImportHash;

static int import_hash_init(ImportHash *ih, size_t expected)
{
	size_t cap = 64;
	while (cap < expected * 2 + 16) cap <<= 1;
	ih->buckets = (size_t *)malloc(cap * sizeof(size_t));
	if (!ih->buckets) {
		ih->mask = 0;
		ih->count = 0;
		return 0;
	}
	for (size_t i = 0; i < cap; ++i) ih->buckets[i] = (size_t)-1;
	ih->mask = cap - 1;
	ih->count = 0;
	return 1;
}

static void import_hash_insert(ImportHash *ih, const QSOList *list, size_t idx)
{
	if (!ih->buckets) return;
	if ((ih->count + 1) * 2 > ih->mask + 1) {
		size_t ncap = (ih->mask + 1) * 2;
		size_t *nb = (size_t *)malloc(ncap * sizeof(size_t));
		if (!nb) {
			free(ih->buckets);
			ih->buckets = NULL;
			ih->mask = 0;
			ih->count = 0;
			return;
		}
		for (size_t i = 0; i < ncap; ++i) nb[i] = (size_t)-1;
		size_t nmask = ncap - 1;
		for (size_t i = 0; i <= ih->mask; ++i) {
			if (ih->buckets[i] != (size_t)-1) {
				size_t pos = (size_t)import_qso_hash(&list->items[ih->buckets[i]]) & nmask;
				while (nb[pos] != (size_t)-1) pos = (pos + 1) & nmask;
				nb[pos] = ih->buckets[i];
			}
		}
		free(ih->buckets);
		ih->buckets = nb;
		ih->mask = nmask;
	}
	size_t pos = (size_t)import_qso_hash(&list->items[idx]) & ih->mask;
	while (ih->buckets[pos] != (size_t)-1) pos = (pos + 1) & ih->mask;
	ih->buckets[pos] = idx;
	ih->count++;
}

static int import_hash_find_dup_and_backfill(const ImportHash *ih, QSOList *list,
					     const QSO *incoming, int *backfilled_out)
{
	if (!ih->buckets) {
		if (qso_is_duplicate(list, incoming)) {
			backfill_qrz_logid_if_missing(list, incoming);
			return 1;
		}
		return 0;
	}
	char in_t[16];
	normalize_time_adif(incoming->time_utc, in_t, sizeof(in_t));

	size_t pos = (size_t)import_qso_hash(incoming) & ih->mask;
	while (ih->buckets[pos] != (size_t)-1) {
		QSO *ex = &list->items[ih->buckets[pos]];
		char ex_t[16];
		normalize_time_adif(ex->time_utc, ex_t, sizeof(ex_t));
		int band_match = (ex->band[0] == '\0' || incoming->band[0] == '\0' ||
				  strcasecmp(ex->band, incoming->band) == 0 ||
				  (ex->freq[0] != '\0' && incoming->freq[0] != '\0' &&
				   strcmp(ex->freq, incoming->freq) == 0));
		if (strcasecmp(ex->call, incoming->call) == 0 &&
		    strcmp(ex->date, incoming->date) == 0 &&
		    strcmp(ex_t, in_t) == 0 &&
		    band_match) {
			if (ex->qrz_logid[0] == '\0' && incoming->qrz_logid[0] != '\0') {
				copy_str(ex->qrz_logid, sizeof(ex->qrz_logid), incoming->qrz_logid);
				if (backfilled_out) *backfilled_out = 1;
			}
			return 1;
		}
		pos = (pos + 1) & ih->mask;
	}
	return 0;
}

/**
 * @brief Importerar ADIF-poster ur en minnesbuffer till logglistan med O(N+M) dubblettkontroll och QRZ LOGID-backfill.
 * @return Antal nyimporterade poster, eller -1 vid fel.
 */
int import_qsos_from_memory(const char *content, size_t content_len, QSOList *list,
			    const StationSettings *st, int mark_as_handled,
			    const char *progress_title)
{
	if (content == NULL || list == NULL) return -1;
	if (content_len == 0) return 0;

	char *unescaped_copy = NULL;
	if (strchr(content, '<') == NULL && strstr(content, "&lt;") != NULL) {
		unescaped_copy = strdup(content);
		if (unescaped_copy != NULL) {
			xml_unescape_str(unescaped_copy);
			content = unescaped_copy;
			content_len = strlen(unescaped_copy);
		}
	}

	const char *p = content;
	const char *cursor = content;
	while ((cursor = strchr(cursor, '<')) != NULL) {
		if (strncasecmp(cursor, "<EOH>", 5) == 0) {
			p = cursor + 5;
			break;
		}
		cursor++;
	}
	if (p == NULL) p = content;

	ImportHash ih = { NULL, 0, 0 };
	import_hash_init(&ih, list->count + 64);
	for (size_t i = 0; i < list->count; ++i) {
		import_hash_insert(&ih, list, i);
	}
	int any_backfilled = 0;

	int imported_count = 0;
	QSO current;
	memset(&current, 0, sizeof(current));

	int lines_processed = 0;
	const char *line_scan = content;
	time_t last_status_update = 0;

	while ((p = strchr(p, '<')) != NULL) {
		while (line_scan < p) {
			if (*line_scan == '\n') lines_processed++;
			line_scan++;
		}

		time_t now = time(NULL);
		if (progress_title != NULL && now != last_status_update) {
			last_status_update = now;
			int percent = (content_len > 0) ? (int)(((size_t)(p - content) * 100) / content_len) : 0;
			if (percent > 100) percent = 100;
			char stat_str[64];
			snprintf(stat_str, sizeof(stat_str), "Processat: %d rader (%d%%)", lines_processed, percent);
			draw_progress_modal(progress_title, stat_str);
		}

		const char *end_tag = strchr(p, '>');
		if (end_tag == NULL) break;

		char tag_buf[64];
		size_t tag_len = (size_t)(end_tag - (p + 1));
		if (tag_len >= sizeof(tag_buf)) tag_len = sizeof(tag_buf) - 1;
		memcpy(tag_buf, p + 1, tag_len);
		tag_buf[tag_len] = '\0';

		if (strcasecmp(tag_buf, "EOR") == 0) {
			if (current.call[0] != '\0') {
				finalize_imported_qso(&current, st);
				if (mark_as_handled) {
					current.handled = 1;
				}
				if (!import_hash_find_dup_and_backfill(&ih, list, &current, &any_backfilled)) {
					size_t prev_cnt = list->count;
					qso_list_push(list, &current);
					if (list->count > prev_cnt) {
						import_hash_insert(&ih, list, list->count - 1);
						imported_count++;
					}
				}
			}
			memset(&current, 0, sizeof(current));
			p = end_tag + 1;
			continue;
		}

		char *colon = strchr(tag_buf, ':');
		if (colon != NULL) {
			*colon = '\0';
			int val_len = atoi(colon + 1);
			if (val_len < 0) val_len = 0;
			const char *val_start = end_tag + 1;

			char val_buf[512];
			size_t consumed = adif_extract_field_value(val_start, val_len, val_buf, sizeof(val_buf));

			assign_adif_field(&current, tag_buf, val_buf);
			p = val_start + consumed;
		} else {
			p = end_tag + 1;
		}
	}

	if (current.call[0] != '\0') {
		finalize_imported_qso(&current, st);
		if (mark_as_handled) {
			current.handled = 1;
		}
		if (!import_hash_find_dup_and_backfill(&ih, list, &current, &any_backfilled)) {
			size_t prev_cnt = list->count;
			qso_list_push(list, &current);
			if (list->count > prev_cnt) {
				import_hash_insert(&ih, list, list->count - 1);
				imported_count++;
			}
		}
	}
	free(ih.buckets);

	if (any_backfilled && imported_count == 0 && db_is_open()) {
		int in_tx = (db_begin_transaction() == 0);
		for (size_t i = 0; i < list->count; ++i) {
			if (list->items[i].id > 0 && list->items[i].qrz_logid[0] != '\0') {
				db_set_qrz_logid(list->items[i].id, list->items[i].qrz_logid);
			}
		}
		if (in_tx) {
			if (db_commit_transaction() != 0) db_rollback_transaction();
		}
	}

	if (progress_title != NULL && stdscr != NULL && !isendwin()) {
		while (line_scan < content + content_len) {
			if (*line_scan == '\n') lines_processed++;
			line_scan++;
		}
		char stat_str[64];
		snprintf(stat_str, sizeof(stat_str), "Processat: %d rader (100%%)", lines_processed);
		draw_progress_modal(progress_title, stat_str);
	}

	if (imported_count > 0) {
		qsort(list->items, list->count, sizeof(QSO), cmp_qso_chronological);
		if (db_is_open()) {
			if (db_replace_all_qsos(list->items, list->count) < 0) {
				if (unescaped_copy != NULL) {
					free(unescaped_copy);
				}
				return -1;
			}
		} else {
			save_all_qsos_adif(LOG_FILE, list, st);
		}
	}

	if (unescaped_copy != NULL) {
		free(unescaped_copy);
	}

	return imported_count;
}

/**
 * @brief Importerar och slår samman ADIF-poster från en extern fil till aktuell logg.
 * Sorterar listan kronologiskt och sparar till qsolog.adi.
 * @param filename Sökvägen till ADIF-filen som ska importeras.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @return Antal importerade poster, eller -1 vid filfel.
 */
int import_qsos_from_adif(const char *filename, QSOList *list, const StationSettings *st)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	FILE *fp = fopen(filename, "r");
	if (fp == NULL) return -1;

	fseek(fp, 0, SEEK_END);
	long fsize = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (fsize < 0) {
		fclose(fp);
		return -1;
	}
	if (fsize == 0) {
		fclose(fp);
		return 0;
	}

	char *content = malloc((size_t)fsize + 1);
	if (content == NULL) {
		fclose(fp);
		return -1;
	}
	size_t read_bytes = fread(content, 1, (size_t)fsize, fp);
	content[read_bytes] = '\0';
	fclose(fp);

	int res = import_qsos_from_memory(content, read_bytes, list, st, 0, "ADIF-import");
	free(content);
	return res;
}

/**
 * @brief Exporterar QSO till en extern ADIF-fil.
 * export_mode:
 *   EXPORT_MODE_ALL (0)      = alla QSO i listan
 *   EXPORT_MODE_MARKED (1)   = endast markerade poster (marked == 1)
 *   EXPORT_MODE_ONLY_NEW (2) = endast nya poster (handled == 0)
 * Rader som exporteras markeras som hanterade (handled = 1).
 * @param filename Sökvägen till målfilen.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @param export_mode Exportläge.
 * @return Antal exporterade poster, eller -1 vid fel.
 */
int export_qsos_adif(const char *filename, QSOList *list, const StationSettings *st, int export_mode)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	FILE *fp = fopen(filename, "w");
	if (fp == NULL) return -1;

	write_adif_header(fp);

	int count = 0;
	for (size_t i = 0; i < list->count; ++i) {
		int should_export = 0;
		if (export_mode == EXPORT_MODE_MARKED) {
			should_export = list->items[i].marked;
		} else if (export_mode == EXPORT_MODE_ONLY_NEW) {
			should_export = (list->items[i].handled == 0);
		} else {
			should_export = 1;
		}

		if (should_export) {
			write_qso_record_adif(fp, &list->items[i], st);
			count++;
		}
	}

	int write_err = ferror(fp);
	if (fclose(fp) != 0 || write_err) {
		return -1;
	}

	/* Markera rader som hanterade inom en enda SQLite-transaktion */
	int in_tx = (db_is_open() && db_begin_transaction() == 0);
	for (size_t i = 0; i < list->count; ++i) {
		int should_export = 0;
		if (export_mode == EXPORT_MODE_MARKED) {
			should_export = list->items[i].marked;
		} else if (export_mode == EXPORT_MODE_ONLY_NEW) {
			should_export = (list->items[i].handled == 0);
		} else {
			should_export = 1;
		}
		if (should_export && list->items[i].handled == 0) {
			list->items[i].handled = 1;
			if (db_is_open() && list->items[i].id > 0) {
				db_set_handled(list->items[i].id, 1);
			}
		}
	}
	if (in_tx) {
		if (db_commit_transaction() != 0) db_rollback_transaction();
	}

	/* Spara loggen om databas inte är öppen (fallback till ADIF) */
	if (count > 0 && !db_is_open()) {
		save_all_qsos_adif(LOG_FILE, list, st);
	}

	return count;
}

/**
 * @brief Skriver en RFC 4180-citerad CSV-cell till filströmmen.
 */
static void write_csv_cell(FILE *fp, const char *val, int is_first)
{
	if (!is_first) {
		fputc(',', fp);
	}
	if (val == NULL || val[0] == '\0') {
		return;
	}
	fputc('"', fp);
	for (const char *p = val; *p != '\0'; ++p) {
		if (*p == '"') {
			fputc('"', fp);
			fputc('"', fp);
		} else {
			fputc(*p, fp);
		}
	}
	fputc('"', fp);
}

/**
 * @brief Exporterar QSO till en extern CSV-fil (Excel, Google Docs, LibreOffice).
 * Skriver UTF-8 BOM för korrekt å, ä, ö-visning i kalkylprogram och fältnamn på första raden.
 * @param filename Sökvägen till målfilen.
 * @param list Logglistan.
 * @param st Stationsinställningar.
 * @param export_mode Exportläge (EXPORT_MODE_ALL, EXPORT_MODE_MARKED, EXPORT_MODE_ONLY_NEW).
 * @return Antal exporterade poster, eller -1 vid fel.
 */
int export_qsos_csv(const char *filename, QSOList *list, const StationSettings *st, int export_mode)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL) return -1;
	FILE *fp = fopen(filename, "w");
	if (fp == NULL) return -1;

	/* Skriv UTF-8 BOM (\xEF\xBB\xBF) så att Excel, Google Docs och LibreOffice automatiskt läser UTF-8 */
	fputs("\xEF\xBB\xBF", fp);

	/* Första raden: Fältnamnen i samma ordning som de visas i loggraderna */
	fputs("#,Datum,Tid,Signal,Frekvens,Band,Mode,RST,Namn,QTH,QRB,QUJ,Lokator,DXCC,Notering,Operatör\r\n", fp);

	int count = 0;
	for (size_t i = 0; i < list->count; ++i) {
		QSO *item = &list->items[i];
		int should_export = 0;
		if (export_mode == EXPORT_MODE_MARKED) {
			should_export = item->marked;
		} else if (export_mode == EXPORT_MODE_ONLY_NEW) {
			should_export = (item->handled == 0);
		} else {
			should_export = 1;
		}

		if (!should_export) {
			continue;
		}

		count++;

		/* 1. # (Radnummer / QSO-nummer) */
		fprintf(fp, "%d", count);

		/* 2. Datum */
		char d_buf[32] = "";
		format_date_yyyy_mm_dd(item->date, d_buf, sizeof(d_buf));
		write_csv_cell(fp, d_buf, 0);

		/* 3. Tid */
		char t_buf[32] = "";
		format_time_hh_mm(item->time_utc, t_buf, sizeof(t_buf));
		write_csv_cell(fp, t_buf, 0);

		/* 4. Signal */
		write_csv_cell(fp, item->call, 0);

		/* 5. Frekvens */
		write_csv_cell(fp, item->freq, 0);

		/* 6. Band */
		write_csv_cell(fp, item->band, 0);

		/* 7. Mode */
		write_csv_cell(fp, item->mode, 0);

		/* 8. RST */
		char rst_buf[32] = "";
		format_rst_combined(item->rst_sent, item->rst_rcvd, rst_buf, sizeof(rst_buf));
		write_csv_cell(fp, rst_buf, 0);

		/* 9. Namn */
		write_csv_cell(fp, item->name, 0);

		/* 10. QTH */
		write_csv_cell(fp, item->qth, 0);

		/* 11. QRB */
		if (item->distance[0] == '\0' || strcmp(item->distance, "-") == 0) {
			update_qso_qrb(st, item);
		}
		char qrb_buf[32] = "";
		format_qrb_display(item, qrb_buf, sizeof(qrb_buf));
		write_csv_cell(fp, qrb_buf, 0);

		/* 12. QUJ */
		char quj_buf[32] = "";
		format_quj_display(st, item, quj_buf, sizeof(quj_buf));
		write_csv_cell(fp, quj_buf, 0);

		/* 13. Lokator */
		write_csv_cell(fp, item->gridsquare, 0);

		/* 14. DXCC */
		write_csv_cell(fp, item->dxcc, 0);

		/* 15. Notering */
		write_csv_cell(fp, item->comment, 0);

		/* 16. Operatör */
		const char *op_str = qso_effective_operator(item, st);
		write_csv_cell(fp, op_str, 0);

		fputs("\r\n", fp);
	}

	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) return -1;
	return count;
}

/**
 * @brief Bygger standardiserat filnamn för export:
 * <stationssignal>_<YYMMDD>_<HHMMSS>[_nya].adi
 * @param out Buffer för filnamnet.
 * @param out_sz Storlek på målbuffer.
 * @param st Stationsinställningar.
 * @param only_new 1 om endast nya rader exporteras (lägger till "_nya" före filändelsen).
 */
static void build_default_export_filename_with_ext(char *out, size_t out_sz,
						   const StationSettings *st, int only_new,
						   const char *ext)
{
	if (out == NULL || out_sz == 0) return;

	char clean_call[32];
	if (st != NULL && st->call[0] != '\0') {
		copy_str(clean_call, sizeof(clean_call), st->call);
	} else {
		copy_str(clean_call, sizeof(clean_call), "QSOLOG");
	}
	to_upper_str(clean_call);
	trim_str(clean_call);
	if (clean_call[0] == '\0') {
		copy_str(clean_call, sizeof(clean_call), "QSOLOG");
	}

	for (char *c = clean_call; *c; ++c) {
		if (!isalnum((unsigned char)*c) && *c != '-') {
			*c = '-';
		}
	}

	time_t now = time(NULL);
	struct tm exp_tm;
	memset(&exp_tm, 0, sizeof(exp_tm));
	long offset_sec = 0;
	if (st != NULL && parse_tz_offset_seconds(st->timezone, &offset_sec)) {
		time_t adj = now + offset_sec;
		if (!gmtime_r(&adj, &exp_tm)) {
			gmtime_r(&now, &exp_tm);
		}
	} else {
		if (!localtime_r(&now, &exp_tm)) {
			gmtime_r(&now, &exp_tm);
		}
	}

	char dt_buf[32];
	strftime(dt_buf, sizeof(dt_buf), "%y%m%d_%H%M%S", &exp_tm);

	snprintf(out, out_sz, "%s_%s%s.%s", clean_call, dt_buf, only_new ? "_nya" : "", ext);
}

/**
 * @brief Bygger standardiserat filnamn för CSV-export: <signal>_<YYMMDD>_<HHMMSS>[_nya].csv.
 */
void build_default_export_csv_filename(char *out, size_t out_sz, const StationSettings *st, int only_new)
{
	build_default_export_filename_with_ext(out, out_sz, st, only_new, "csv");
}

/**
 * @brief Initierar CabrilloMeta med stationsdata från StationSettings samt ev. sparad contest_meta.
 */
void cabrillo_meta_init_defaults(CabrilloMeta *meta, const StationSettings *st)
{
	if (meta == NULL) return;
	memset(meta, 0, sizeof(*meta));

	copy_str(meta->contest, sizeof(meta->contest), "SAC-SSB");
	if (st != NULL) {
		copy_str(meta->callsign, sizeof(meta->callsign), st->call);
		to_upper_str(meta->callsign);
		copy_str(meta->name, sizeof(meta->name), st->name);
		copy_str(meta->address_city, sizeof(meta->address_city), st->qth);
		copy_str(meta->grid_locator, sizeof(meta->grid_locator), st->gridsquare);
		to_upper_str(meta->grid_locator);
		copy_str(meta->email, sizeof(meta->email), st->email);
		copy_upper_str(meta->club, sizeof(meta->club), st->club);
		copy_str(meta->operators, sizeof(meta->operators), meta->callsign);
	}

	copy_str(meta->cat_operator, sizeof(meta->cat_operator), "SINGLE-OP");
	copy_str(meta->cat_band, sizeof(meta->cat_band), "ALL");
	copy_str(meta->cat_power, sizeof(meta->cat_power), "LOW");
	copy_str(meta->cat_mode, sizeof(meta->cat_mode),
		 (st && st->last_mode[0] && strcasecmp(st->last_mode, "CW") == 0) ? "CW" : "SSB");
	copy_str(meta->cat_assisted, sizeof(meta->cat_assisted),
		 (st && st->show_cluster) ? "ASSISTED" : "NON-ASSISTED");
	copy_str(meta->cat_station, sizeof(meta->cat_station), "FIXED");
	copy_str(meta->cat_transmitter, sizeof(meta->cat_transmitter), "ONE");

	/* Läs in eventuella tidigare sparade Cabrillo-val från aktiv databas */
	if (db_is_open()) {
		char v[128];
		if (db_get_meta("cabrillo_contest", v, sizeof(v)) == 1 && v[0]) copy_str(meta->contest, sizeof(meta->contest), v);
		if (db_get_meta("cabrillo_callsign", v, sizeof(v)) == 1 && v[0]) copy_str(meta->callsign, sizeof(meta->callsign), v);
		if (db_get_meta("cabrillo_name", v, sizeof(v)) == 1 && v[0]) copy_str(meta->name, sizeof(meta->name), v);
		if (db_get_meta("cabrillo_city", v, sizeof(v)) == 1 && v[0]) copy_str(meta->address_city, sizeof(meta->address_city), v);
		if (db_get_meta("cabrillo_grid", v, sizeof(v)) == 1 && v[0]) copy_str(meta->grid_locator, sizeof(meta->grid_locator), v);
		if (db_get_meta("cabrillo_email", v, sizeof(v)) == 1 && v[0]) copy_str(meta->email, sizeof(meta->email), v);
		if (db_get_meta("cabrillo_club", v, sizeof(v)) == 1 && v[0]) copy_upper_str(meta->club, sizeof(meta->club), v);
		if (db_get_meta("cabrillo_operators", v, sizeof(v)) == 1 && v[0]) copy_str(meta->operators, sizeof(meta->operators), v);
		if (db_get_meta("cabrillo_cat_operator", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_operator, sizeof(meta->cat_operator), v);
		if (db_get_meta("cabrillo_cat_band", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_band, sizeof(meta->cat_band), v);
		if (db_get_meta("cabrillo_cat_power", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_power, sizeof(meta->cat_power), v);
		if (db_get_meta("cabrillo_cat_mode", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_mode, sizeof(meta->cat_mode), v);
		if (db_get_meta("cabrillo_cat_assisted", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_assisted, sizeof(meta->cat_assisted), v);
		if (db_get_meta("cabrillo_cat_station", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_station, sizeof(meta->cat_station), v);
		if (db_get_meta("cabrillo_cat_tx", v, sizeof(v)) == 1 && v[0]) copy_str(meta->cat_transmitter, sizeof(meta->cat_transmitter), v);
		if (db_get_meta("cabrillo_score", v, sizeof(v)) == 1 && v[0]) copy_str(meta->claimed_score, sizeof(meta->claimed_score), v);
		if (db_get_meta("cabrillo_soapbox", v, sizeof(v)) == 1 && v[0]) copy_str(meta->soapbox, sizeof(meta->soapbox), v);
	}
}

void cabrillo_meta_apply_log_operators(CabrilloMeta *meta, const QSOList *list)
{
	if (meta == NULL || list == NULL || list->count == 0) return;

	char ops[32][32];
	int op_cnt = 0;
	for (size_t i = 0; i < list->count; ++i) {
		const char *op = list->items[i].operator_call[0]
				 ? list->items[i].operator_call
				 : meta->callsign;
		if (op[0] == '\0') continue;
		char up[32];
		copy_upper_str(up, sizeof(up), op);
		trim_str(up);
		if (up[0] == '\0') continue;
		int found = 0;
		for (int j = 0; j < op_cnt; ++j) {
			if (strcmp(ops[j], up) == 0) { found = 1; break; }
		}
		if (!found && op_cnt < 32) {
			copy_str(ops[op_cnt++], sizeof(ops[0]), up);
		}
	}
	if (op_cnt == 0) return;

	char joined[128] = "";
	size_t off = 0;
	for (int i = 0; i < op_cnt; ++i) {
		int n = snprintf(joined + off, sizeof(joined) - off, "%s%s", (i > 0) ? " " : "", ops[i]);
		if (n < 0 || (size_t)n >= sizeof(joined) - off) break;
		off += (size_t)n;
	}
	if (joined[0] != '\0') {
		copy_str(meta->operators, sizeof(meta->operators), joined);
	}
	if (op_cnt > 1) {
		copy_str(meta->cat_operator, sizeof(meta->cat_operator), "MULTI-OP");
	}
}

/**
 * @brief Sparar valda Cabrillo-parametrar till aktiv databas (contest_meta).
 */
void cabrillo_meta_save_to_db(const CabrilloMeta *meta)
{
	if (meta == NULL || !db_is_open()) return;
	db_set_meta("cabrillo_contest", meta->contest);
	db_set_meta("cabrillo_callsign", meta->callsign);
	db_set_meta("cabrillo_name", meta->name);
	db_set_meta("cabrillo_city", meta->address_city);
	db_set_meta("cabrillo_grid", meta->grid_locator);
	db_set_meta("cabrillo_email", meta->email);
	char club_up[sizeof(meta->club)];
	copy_upper_str(club_up, sizeof(club_up), meta->club);
	db_set_meta("cabrillo_club", club_up);
	db_set_meta("cabrillo_operators", meta->operators);
	db_set_meta("cabrillo_cat_operator", meta->cat_operator);
	db_set_meta("cabrillo_cat_band", meta->cat_band);
	db_set_meta("cabrillo_cat_power", meta->cat_power);
	db_set_meta("cabrillo_cat_mode", meta->cat_mode);
	db_set_meta("cabrillo_cat_assisted", meta->cat_assisted);
	db_set_meta("cabrillo_cat_station", meta->cat_station);
	db_set_meta("cabrillo_cat_tx", meta->cat_transmitter);
	db_set_meta("cabrillo_score", meta->claimed_score);
	db_set_meta("cabrillo_soapbox", meta->soapbox);
}

/**
 * @brief Formaterar ett QSO:s frekvens/band enligt Cabrillo 3.0 (kHz på HF, bandkod på VHF/UHF).
 */
static void cabrillo_format_freq(const QSO *q, char *out, size_t out_sz)
{
	double mhz = (q && q->freq[0]) ? parse_double_c(q->freq, NULL) : 0.0;
	if (mhz > 0.0) {
		if (mhz < 30.0) {
			long khz = (long)(mhz * 1000.0 + 0.5);
			snprintf(out, out_sz, "%ld", khz);
			return;
		} else if (mhz >= 50.0 && mhz < 54.0) {
			copy_str(out, out_sz, "50");
			return;
		} else if (mhz >= 70.0 && mhz < 71.0) {
			copy_str(out, out_sz, "70");
			return;
		} else if (mhz >= 144.0 && mhz < 148.0) {
			copy_str(out, out_sz, "144");
			return;
		} else if (mhz >= 430.0 && mhz < 440.0) {
			copy_str(out, out_sz, "432");
			return;
		} else if (mhz >= 1240.0 && mhz < 1300.0) {
			copy_str(out, out_sz, "1.2G");
			return;
		}
	}
	if (q && q->band[0]) {
		char b[16];
		normalize_band_adif(q->band, b, sizeof(b));
		if (strcasecmp(b, "160m") == 0) { copy_str(out, out_sz, "1800"); return; }
		if (strcasecmp(b, "80m") == 0)  { copy_str(out, out_sz, "3500"); return; }
		if (strcasecmp(b, "60m") == 0)  { copy_str(out, out_sz, "5350"); return; }
		if (strcasecmp(b, "40m") == 0)  { copy_str(out, out_sz, "7000"); return; }
		if (strcasecmp(b, "30m") == 0)  { copy_str(out, out_sz, "10100"); return; }
		if (strcasecmp(b, "20m") == 0)  { copy_str(out, out_sz, "14000"); return; }
		if (strcasecmp(b, "17m") == 0)  { copy_str(out, out_sz, "18068"); return; }
		if (strcasecmp(b, "15m") == 0)  { copy_str(out, out_sz, "21000"); return; }
		if (strcasecmp(b, "12m") == 0)  { copy_str(out, out_sz, "24890"); return; }
		if (strcasecmp(b, "10m") == 0)  { copy_str(out, out_sz, "28000"); return; }
		if (strcasecmp(b, "6m") == 0)   { copy_str(out, out_sz, "50"); return; }
		if (strcasecmp(b, "4m") == 0)   { copy_str(out, out_sz, "70"); return; }
		if (strcasecmp(b, "2m") == 0)   { copy_str(out, out_sz, "144"); return; }
		if (strcasecmp(b, "70cm") == 0) { copy_str(out, out_sz, "432"); return; }
	}
	copy_str(out, out_sz, "14000");
}

/**
 * @brief Mappar QSO-mode till 2-teckens Cabrillo 3.0-mode (CW, PH, FM, RY, DG).
 */
static const char *cabrillo_map_mode(const char *mode)
{
	if (!mode || mode[0] == '\0') return "PH";
	if (strcasecmp(mode, "CW") == 0 || strcasecmp(mode, "CWR") == 0) return "CW";
	if (strcasecmp(mode, "FM") == 0 || strcasecmp(mode, "NFM") == 0) return "FM";
	if (strcasecmp(mode, "RTTY") == 0 || strcasecmp(mode, "RTTYR") == 0) return "RY";
	if (strcasecmp(mode, "FT8") == 0 || strcasecmp(mode, "FT4") == 0 ||
	    strcasecmp(mode, "JS8") == 0 || strcasecmp(mode, "DATA") == 0 ||
	    strcasecmp(mode, "DIGI") == 0 || strncasecmp(mode, "PSK", 3) == 0) {
		return "DG";
	}
	return "PH";
}

/**
 * @brief Exporterar QSO-listan i Cabrillo 3.0-format (START-OF-LOG: 3.0).
 */
int export_qsos_cabrillo(const char *filename, const QSOList *list,
			 const StationSettings *st, const CabrilloMeta *meta)
{
	if (filename == NULL || filename[0] == '\0' || list == NULL || meta == NULL) return -1;
	FILE *fp = fopen(filename, "w");
	if (fp == NULL) return -1;

	const char *my_call = (meta->callsign[0] != '\0') ? meta->callsign :
			      (st && st->call[0] != '\0') ? st->call : "N0CALL";

	fprintf(fp, "START-OF-LOG: 3.0\r\n");
	fprintf(fp, "CREATED-BY: %s\r\n", APP_TITLE_STRING);
	if (meta->contest[0])         fprintf(fp, "CONTEST: %s\r\n", meta->contest);
	fprintf(fp, "CALLSIGN: %s\r\n", my_call);
	if (meta->cat_operator[0])    fprintf(fp, "CATEGORY-OPERATOR: %s\r\n", meta->cat_operator);
	if (meta->cat_band[0])        fprintf(fp, "CATEGORY-BAND: %s\r\n", meta->cat_band);
	if (meta->cat_power[0])       fprintf(fp, "CATEGORY-POWER: %s\r\n", meta->cat_power);
	if (meta->cat_mode[0])        fprintf(fp, "CATEGORY-MODE: %s\r\n", meta->cat_mode);
	if (meta->cat_assisted[0])    fprintf(fp, "CATEGORY-ASSISTED: %s\r\n", meta->cat_assisted);
	if (meta->cat_station[0])     fprintf(fp, "CATEGORY-STATION: %s\r\n", meta->cat_station);
	if (meta->cat_transmitter[0]) fprintf(fp, "CATEGORY-TRANSMITTER: %s\r\n", meta->cat_transmitter);
	if (meta->claimed_score[0])   fprintf(fp, "CLAIMED-SCORE: %s\r\n", meta->claimed_score);
	if (meta->club[0]) {
		char club_up[sizeof(meta->club)];
		copy_upper_str(club_up, sizeof(club_up), meta->club);
		if (club_up[0]) fprintf(fp, "CLUB: %s\r\n", club_up);
	}
	if (meta->email[0])           fprintf(fp, "EMAIL: %s\r\n", meta->email);
	if (meta->grid_locator[0])    fprintf(fp, "GRID-LOCATOR: %s\r\n", meta->grid_locator);
	if (meta->name[0])            fprintf(fp, "NAME: %s\r\n", meta->name);
	if (meta->address_city[0])    fprintf(fp, "ADDRESS-CITY: %s\r\n", meta->address_city);
	if (meta->operators[0])       fprintf(fp, "OPERATORS: %s\r\n", meta->operators);
	if (meta->soapbox[0])         fprintf(fp, "SOAPBOX: %s\r\n", meta->soapbox);

	int count = 0;
	for (size_t i = 0; i < list->count; ++i) {
		const QSO *q = &list->items[i];
		if (q->call[0] == '\0') continue;

		char freq_s[16];
		cabrillo_format_freq(q, freq_s, sizeof(freq_s));
		const char *cmode = cabrillo_map_mode(q->mode);
		int is_3digit_rst = (strcmp(cmode, "CW") == 0 || strcmp(cmode, "RY") == 0 || strcmp(cmode, "DG") == 0);
		const char *def_rst = is_3digit_rst ? "599" : "59";

		char date_s[16];
		format_date_yyyy_mm_dd(q->date, date_s, sizeof(date_s));
		char time_s[16];
		format_time_hhmm(q->time_utc, time_s, sizeof(time_s));

		const char *rst_s = (q->rst_sent[0] != '\0') ? q->rst_sent : def_rst;
		const char *rst_r = (q->rst_rcvd[0] != '\0') ? q->rst_rcvd : def_rst;

		char exch_s[64];
		if (q->stx[0] != '\0') {
			copy_str(exch_s, sizeof(exch_s), q->stx);
		} else if (st && st->cq_zone[0] != '\0' && strstr(meta->contest, "CQ-WW") != NULL) {
			copy_str(exch_s, sizeof(exch_s), st->cq_zone);
		} else if (meta->grid_locator[0] != '\0' && strstr(meta->contest, "NAC") != NULL) {
			copy_str(exch_s, sizeof(exch_s), meta->grid_locator);
		} else {
			snprintf(exch_s, sizeof(exch_s), "%03d", count + 1);
		}

		const char *exch_r = (q->srx[0] != '\0') ? q->srx :
				     (q->cqz[0] != '\0') ? q->cqz :
				     (q->gridsquare[0] != '\0') ? q->gridsquare :
				     (q->qth[0] != '\0') ? q->qth : "000";

		fprintf(fp, "QSO: %5s %2s %10s %4s %-13s %3s %-14s %-13s %3s %s\r\n",
			freq_s, cmode, date_s, time_s,
			my_call, rst_s, exch_s,
			q->call, rst_r, exch_r);
		count++;
	}

	fprintf(fp, "END-OF-LOG:\r\n");
	int werr = ferror(fp);
	if (fclose(fp) != 0 || werr) {
		return -1;
	}
	return count;
}

/**
 * @brief Synkroniserar alla ej hanterade QSO (handled == 0) direkt mot QRZ.COM Logbook API.
 * Lyckade poster markeras som hanterade (handled = 1) i minnet och SQLite/ADIF.
 * @param log_list Logglistan med QSO.
 * @param st Stationsinställningar (innehåller QRZ API-nyckel).
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusmeddelandebuffert.
 * @return Antal framgångsrikt synkade QSO, 0 om inga behövde synkas, eller negativt vid fel/saknad nyckel.
 */
int sync_unhandled_qsos_to_qrz(QSOList *log_list, const StationSettings *st,
			       char *status_msg, size_t status_sz)
{
	if (st == NULL || st->qrz_api_key[0] == '\0') {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, "QRZ API-nyckel saknas i inställningar.");
		}
		return -1;
	}

	if (log_list == NULL || log_list->count == 0) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, "Loggen är tom.");
		}
		return 0;
	}

	int unhandled_count = 0;
	for (size_t i = 0; i < log_list->count; ++i) {
		if (log_list->items[i].handled == 0) {
			unhandled_count++;
		}
	}

	if (unhandled_count == 0) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, "Inga ohanterade QSO att synka mot QRZ.COM.");
		}
		return 0;
	}

	int ok_cnt = 0;
	int fail_cnt = 0;
	int step = 0;
	char last_err[192] = "";

	for (size_t i = 0; i < log_list->count; ++i) {
		if (log_list->items[i].handled != 0) continue;
		step++;

		char stat_str[128];
		snprintf(stat_str, sizeof(stat_str), "Skickar %d/%d (%s)...",
			 step, unhandled_count, log_list->items[i].call);
		draw_progress_modal("QRZ.COM Synk", stat_str);

		char err_buf[192] = "";
		char logid_buf[32] = "";
		int ok = qrz_logbook_insert_ex(st->qrz_api_key, &log_list->items[i], st,
					       logid_buf, sizeof(logid_buf),
					       err_buf, sizeof(err_buf));
		if (ok) {
			log_list->items[i].handled = 1;
			if (logid_buf[0] != '\0') {
				copy_str(log_list->items[i].qrz_logid, sizeof(log_list->items[i].qrz_logid), logid_buf);
			}
			ok_cnt++;
		} else {
			fail_cnt++;
			if (last_err[0] == '\0' && err_buf[0] != '\0') {
				copy_str(last_err, sizeof(last_err), err_buf);
			}
		}
	}

	if (ok_cnt > 0 && db_is_open()) {
		int in_tx = (db_begin_transaction() == 0);
		for (size_t i = 0; i < log_list->count; ++i) {
			if (log_list->items[i].handled && log_list->items[i].id > 0) {
				db_set_handled(log_list->items[i].id, 1);
				if (log_list->items[i].qrz_logid[0] != '\0') {
					db_set_qrz_logid(log_list->items[i].id, log_list->items[i].qrz_logid);
				}
			}
		}
		if (in_tx) {
			if (db_commit_transaction() != 0) db_rollback_transaction();
		}
	}

	if (!db_is_open()) {
		save_all_qsos_adif(LOG_FILE, log_list, st);
	}

	if (status_msg && status_sz > 0) {
		if (fail_cnt == 0) {
			snprintf(status_msg, status_sz, "Synkade %d QSO till QRZ.COM (✓)!", ok_cnt);
		} else if (ok_cnt > 0) {
			snprintf(status_msg, status_sz, "Synkade %d QSO till QRZ.COM, %d misslyckades: %s",
				 ok_cnt, fail_cnt, last_err[0] ? last_err : "Fel");
		} else {
			snprintf(status_msg, status_sz, "QRZ-synk misslyckades: %s",
				 last_err[0] ? last_err : "Okänt fel");
		}
	}

	return ok_cnt;
}

/* Fildialogen är utbruten till file_dialog.c / file_dialog.h */

/* Index för samtliga fält i den grupperade 2-kolumns inställningsdialogen (F12) */
enum {
	/* Vänster kolumn: Min Station (12 fält) */
	SET_FLD_CALL = 0,
	SET_FLD_NAME,
	SET_FLD_QTH,
	SET_FLD_GRID,
	SET_FLD_TIMEZONE,
	SET_FLD_CQ_ZONE,
	SET_FLD_ITU_ZONE,
	SET_FLD_STATE,
	SET_FLD_DISTRICT,
	SET_FLD_COUNTY,
	SET_FLD_CLUB,
	SET_FLD_EMAIL,
	/* Vänster kolumn: Radio (CAT) (1 fält) */
	SET_FLD_RIG_CAT,
	/* Vänster kolumn: Databas & Backup (3 fält) */
	SET_FLD_DB_NAME,
	SET_FLD_DB_PICK,
	SET_FLD_DB_BACKUP,
	/* Vänster kolumn: Tävlingsinställningar (2 fält) */
	SET_FLD_CONTEST_MODE,
	SET_FLD_NET_SYNC,
	/* Höger kolumn: QRZ.COM (7 fält) */
	SET_FLD_QRZ_USER,
	SET_FLD_QRZ_PASS,
	SET_FLD_QRZ_API,
	SET_FLD_QRZ_MODE,
	SET_FLD_QRZ_LOG,
	SET_FLD_QRZ_SYNC_UP,
	SET_FLD_QRZ_SYNC_DOWN,
	/* Höger kolumn: Utseende & Gränssnitt (8 fält) */
	SET_FLD_THEME,
	SET_FLD_CUSTOM_THEME,
	SET_FLD_AUTO_RST,
	SET_FLD_FILTER_LOG,
	SET_FLD_SHOW_STATS,
	SET_FLD_SHOW_SW,
	SET_FLD_SHOW_SMETER,
	SET_FLD_MOUSE,
	/* Höger kolumn: Import, Export & Logg (5 fält) */
	SET_FLD_IMPORT_ADIF,
	SET_FLD_EXPORT_ADIF,
	SET_FLD_EXPORT_CSV,
	SET_FLD_EXPORT_CABRILLO,
	SET_FLD_CLEAR_LOG
};

#define SET_LEFT_COL_COUNT 18 /* Fält 0..17 i vänster kolumn, 18..37 i höger kolumn */

static UiBoxRect s_settings_hit[STATION_FIELD_COUNT];

/**
 * @brief Returnerar 1 om angivet fältindex i F12 är ett redigerbart textfält.
 */
static int is_settings_text_field(int idx)
{
	return (idx >= SET_FLD_CALL && idx <= SET_FLD_EMAIL) ||
	       idx == SET_FLD_DB_NAME ||
	       (idx >= SET_FLD_QRZ_USER && idx <= SET_FLD_QRZ_API);
}

/**
 * @brief Returnerar 1 om angivet fältindex i F12 är ett reglage (< värde >).
 */
static int is_settings_toggle_field(int idx)
{
	return idx == SET_FLD_QRZ_MODE || idx == SET_FLD_QRZ_LOG ||
	       (idx >= SET_FLD_AUTO_RST && idx <= SET_FLD_MOUSE);
}

/**
 * @brief Ritar en grupprubrik (t.ex. "── Min Station ──") i en kolumn på inställningssidan.
 */
static void draw_settings_group_header(int y, int x1, int col_w, const char *title)
{
	if (y < 2 || y >= LINES - 2 || col_w < 12) return;
	attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
	mvhline(y, x1, ACS_HLINE, col_w);
	int tlen = utf8_display_width(title);
	if (tlen + 4 <= col_w) {
		mvprintw(y, x1 + 2, " %s ", title);
	}
	attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
}

/**
 * @brief Ritar en reglagerad (< värde >) med dynamisk fältbredd i inställningsdialogen (F12).
 */
static void draw_settings_toggle_row(int y, int colon_col, int fcol, int val_w,
				     const char *label, const char *value,
				     int is_active, int *cur_y, int *cur_x)
{
	if (y < 0) return;
	attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
	mvprintw(y, colon_col - utf8_display_width(label), "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

	int inner_w = val_w - 4;
	if (inner_w < 6) inner_w = 6;
	char clipped[64];
	utf8_pad_or_clip(clipped, sizeof(clipped), value, inner_w, 0);

	int pair = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(pair) | A_BOLD);
	mvprintw(y, fcol, "< %s >", clipped);
	attroff(COLOR_PAIR(pair) | A_BOLD);
	if (is_active) {
		*cur_y = y;
		*cur_x = fcol + 2;
	}
}

/**
 * @brief Ritar en åtgärdsrad ([ text ]) med dynamisk fältbredd i inställningsdialogen (F12).
 */
static void draw_settings_action_row(int y, int colon_col, int fcol, int val_w,
				     const char *label, const char *hint,
				     int is_active, int warn_when_active,
				     int *cur_y, int *cur_x)
{
	if (y < 0) return;
	attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
	mvprintw(y, colon_col - utf8_display_width(label), "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

	int inner_w = val_w - 4;
	if (inner_w < 6) inner_w = 6;
	char clipped[96];
	utf8_pad_or_clip(clipped, sizeof(clipped), hint, inner_w, 0);

	int pair = is_active ? (warn_when_active ? CP_STATUS_WARN : CP_FIELD_ACTIVE) : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(pair) | A_BOLD);
	mvprintw(y, fcol, "[ %s ]", clipped);
	attroff(COLOR_PAIR(pair) | A_BOLD);
	if (is_active) {
		*cur_y = y;
		*cur_x = fcol + 2;
	}
}

/**
 * @brief Ritar ett enskilt fält (idx 0..STATION_FIELD_COUNT-1) på given rad och kolumngeometri.
 */
static void draw_settings_field_item(int idx, int y, int col_x, int col_w,
				     int colon_col, int fcol, int fw,
				     const StationSettings *edit, int active, int cursor_pos,
				     const QSOList *log_list, int marked_count,
				     int new_count, int unhandled_count,
				     int *cur_y, int *cur_x)
{
	if (y < 2 || y >= LINES - 2) return;

	if (idx >= 0 && idx < STATION_FIELD_COUNT) {
		s_settings_hit[idx].y1 = y;
		s_settings_hit[idx].y2 = y;
		s_settings_hit[idx].x1 = col_x;
		s_settings_hit[idx].x2 = col_x + col_w - 1;
	}

	int is_act = (active == idx);
	switch (idx) {
	case SET_FLD_CALL:
		draw_field_aligned(y, colon_col, "Signal", edit->call, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_NAME:
		draw_field_aligned(y, colon_col, "Namn", edit->name, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_QTH:
		draw_field_aligned(y, colon_col, "QTH", edit->qth, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_GRID:
		draw_field_aligned(y, colon_col, "Lokator", edit->gridsquare, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_TIMEZONE:
		draw_field_aligned(y, colon_col, "Tidszon", edit->timezone, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_CQ_ZONE:
		draw_field_aligned(y, colon_col, "CQ-zon", edit->cq_zone, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_ITU_ZONE:
		draw_field_aligned(y, colon_col, "ITU-zon", edit->itu_zone, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_STATE:
		draw_field_aligned(y, colon_col, "Län", edit->state, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_DISTRICT:
		draw_field_aligned(y, colon_col, "Distrikt", edit->district, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_COUNTY:
		draw_field_aligned(y, colon_col, "Kommun", edit->county, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_CLUB:
		draw_field_aligned(y, colon_col, "Klubb", edit->club, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_EMAIL:
		draw_field_aligned(y, colon_col, "E-post", edit->email, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_QRZ_USER:
		draw_field_aligned(y, colon_col, "Användare", edit->qrz_username, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_QRZ_PASS: {
		char disp[64] = "";
		if (is_act) copy_str(disp, sizeof(disp), edit->qrz_password);
		else if (edit->qrz_password[0] != '\0') copy_str(disp, sizeof(disp), "**********");
		draw_field_aligned(y, colon_col, "Lösenord", disp, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_API: {
		char disp[64] = "";
		if (is_act) copy_str(disp, sizeof(disp), edit->qrz_api_key);
		else if (edit->qrz_api_key[0] != '\0') copy_str(disp, sizeof(disp), "**********");
		draw_field_aligned(y, colon_col, "API-nyckel", disp, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_MODE: {
		const char *txt = (edit->qrz_enabled == QRZ_MODE_AUTO) ? "Auto" :
				  (edit->qrz_enabled == QRZ_MODE_MANUAL) ? "Manuell" : "Av";
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Auto-uppslag", txt, is_act, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_LOG: {
		const char *txt = (edit->qrz_log_enabled == QRZ_LOG_AUTO) ? "Automatisk" :
				  (edit->qrz_log_enabled == QRZ_LOG_MANUAL) ? "Manuell" : "Av";
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Direktlogg", txt, is_act, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_SYNC_UP: {
		char hint[64];
		snprintf(hint, sizeof(hint), "Synka %d nya QSO...", unhandled_count);
		draw_settings_action_row(y, colon_col, fcol, fw, "Skicka QRZ", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_QRZ_SYNC_DOWN:
		draw_settings_action_row(y, colon_col, fcol, fw, "Hämta QRZ", "Hämta nya QSO...", is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_RIG_CAT: {
		if (!rig_cat_has_hamlib()) {
			draw_settings_action_row(y, colon_col, fcol, fw, "Radio (CAT)", "Av (Hamlib saknas)", is_act, 0, cur_y, cur_x);
		} else if (edit->rig.enabled) {
			int dm = (edit->rig.conn_type == RIG_CONN_TYPE_RIGCTLD) ? RIG_MODEL_ID_NETRIGCTL :
				 (edit->rig.conn_type == RIG_CONN_TYPE_FLRIG) ? RIG_MODEL_ID_FLRIG :
				 edit->rig.model_id;
			char mname[48];
			rig_cat_lookup_model_name(dm, mname, sizeof(mname));
			char hint[96];
			snprintf(hint, sizeof(hint), "På: %s", mname);
			draw_settings_action_row(y, colon_col, fcol, fw, "Radio (CAT)", hint, is_act, 0, cur_y, cur_x);
		} else {
			draw_settings_action_row(y, colon_col, fcol, fw, "Radio (CAT)", "Av – Konfigurera...", is_act, 0, cur_y, cur_x);
		}
		break;
	}
	case SET_FLD_NET_SYNC: {
		char hint[96];
		if (edit->net_sync.enabled) {
			int udp_p = edit->net_sync.port > 0 ? edit->net_sync.port : NET_SYNC_DEFAULT_PORT;
			int tcp_p = edit->net_sync.tcp_port > 0 ? edit->net_sync.tcp_port : (udp_p + 1);
			if (edit->net_sync.bind_addr[0]) {
				snprintf(hint, sizeof(hint), "På (%s:%d/%d)", edit->net_sync.bind_addr, udp_p, tcp_p);
			} else {
				snprintf(hint, sizeof(hint), "På (UDP %d / TCP %d)", udp_p, tcp_p);
			}
		} else {
			copy_str(hint, sizeof(hint), "Av – Konfigurera...");
		}
		draw_settings_action_row(y, colon_col, fcol, fw, "Multi-op LAN", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_THEME: {
		int t_idx = (edit->theme >= 0 && edit->theme < THEME_COUNT) ? edit->theme : THEME_DEFAULT;
		char hint[64];
		snprintf(hint, sizeof(hint), "%s v", THEME_NAMES[t_idx]);
		draw_settings_action_row(y, colon_col, fcol, fw, "Färgschema", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_CUSTOM_THEME:
		draw_settings_action_row(y, colon_col, fcol, fw, "Färgprofil", "Öppna editor...", is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_AUTO_RST:
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Auto RST 59", edit->auto_rst_59 ? "På" : "Av", is_act, cur_y, cur_x);
		break;
	case SET_FLD_FILTER_LOG:
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Filtrera logg", edit->filter_log ? "På" : "Av", is_act, cur_y, cur_x);
		break;
	case SET_FLD_SHOW_STATS:
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Statistikruta", edit->show_stats ? "På" : "Av", is_act, cur_y, cur_x);
		break;
	case SET_FLD_SHOW_SW:
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Rymdväder", edit->show_space_weather ? "På" : "Av", is_act, cur_y, cur_x);
		break;
	case SET_FLD_SHOW_SMETER: {
		const char *sm_txt = (edit->show_smeter == SMETER_MODE_OFF) ? "Av" :
				     (edit->show_smeter == SMETER_MODE_DX) ? "På för DX" :
				     (edit->show_smeter == SMETER_MODE_CONTEST) ? "På för Contest" :
				     "På för båda";
		draw_settings_toggle_row(y, colon_col, fcol, fw, "S-meter", sm_txt, is_act, cur_y, cur_x);
		break;
	}
	case SET_FLD_MOUSE:
		draw_settings_toggle_row(y, colon_col, fcol, fw, "Musstyrning", edit->mouse_enabled ? "På" : "Av", is_act, cur_y, cur_x);
		break;
	case SET_FLD_DB_NAME:
		draw_field_aligned(y, colon_col, "Aktiv databas", edit->db_name, fw, is_act, cursor_pos, cur_y, cur_x);
		break;
	case SET_FLD_DB_PICK:
		draw_settings_action_row(y, colon_col, fcol, fw, "Byt databas", "Välj i ~/.ueilogg...", is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_DB_BACKUP:
		draw_settings_action_row(y, colon_col, fcol, fw, "Backup DB", "Skapa backup (.1-.5)", is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_CONTEST_MODE: {
		char cm_en[16] = "", cm_rule[128] = "", hint[64];
		if (db_is_open() && db_get_meta("contest_enabled", cm_en, sizeof(cm_en)) == 1 && atoi(cm_en) == 1) {
			db_get_meta("contest_rule", cm_rule, sizeof(cm_rule));
			snprintf(hint, sizeof(hint), "Aktiv: %.22s", cm_rule[0] ? cm_rule : "Contest");
		} else {
			copy_str(hint, sizeof(hint), "Starta / växla Contest...");
		}
		draw_settings_action_row(y, colon_col, fcol, fw, "Tävling/Contest", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_IMPORT_ADIF:
		draw_settings_action_row(y, colon_col, fcol, fw, "Importera ADIF", "Bläddra efter fil...", is_act, 0, cur_y, cur_x);
		break;
	case SET_FLD_EXPORT_ADIF: {
		char hint[64];
		if (marked_count > 0) snprintf(hint, sizeof(hint), "%d markerade QSO...", marked_count);
		else if (log_list && log_list->count > 0 && new_count > 0 && new_count < (int)log_list->count)
			snprintf(hint, sizeof(hint), "%d nya / %zu totalt...", new_count, log_list->count);
		else snprintf(hint, sizeof(hint), "Alla (%zu QSO)...", log_list ? log_list->count : 0);
		draw_settings_action_row(y, colon_col, fcol, fw, "Exportera ADIF", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_EXPORT_CSV: {
		char hint[64];
		if (marked_count > 0) snprintf(hint, sizeof(hint), "%d markerade till CSV...", marked_count);
		else snprintf(hint, sizeof(hint), "Alla (%zu QSO) till CSV...", log_list ? log_list->count : 0);
		draw_settings_action_row(y, colon_col, fcol, fw, "Exportera CSV", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_EXPORT_CABRILLO: {
		char hint[64];
		snprintf(hint, sizeof(hint), "Cabrillo 3.0 (%zu QSO)...", log_list ? log_list->count : 0);
		draw_settings_action_row(y, colon_col, fcol, fw, "Exp. Cabrillo", hint, is_act, 0, cur_y, cur_x);
		break;
	}
	case SET_FLD_CLEAR_LOG:
		draw_settings_action_row(y, colon_col, fcol, fw, "Töm loggbok", "Radera alla QSO...", is_act, 1, cur_y, cur_x);
		break;
	default:
		break;
	}
}

/**
 * @brief Ritar inställningsfönstret (F12) i 2 kolumner med logiska undergrupper (eller 1 kolumn vid smal terminal).
 */
static void draw_settings_dialog_view(const StationSettings *edit, int active, int cursor_pos,
				      const QSOList *log_list, const char *status_msg,
				      int *cur_y, int *cur_x)
{
	int dummy_y = 3, dummy_x = 20;
	if (!cur_y) cur_y = &dummy_y;
	if (!cur_x) cur_x = &dummy_x;

	for (int i = 0; i < STATION_FIELD_COUNT; ++i) {
		s_settings_hit[i].y1 = -1;
		s_settings_hit[i].y2 = -1;
		s_settings_hit[i].x1 = -1;
		s_settings_hit[i].x2 = -1;
	}

	erase();

	if (COLS < MIN_COLS || LINES < MIN_LINES) {
		mvprintw(LINES / 2, 2, "Minsta fönsterstorlek är %dx%d.", MIN_COLS, MIN_LINES);
		return;
	}

	draw_top_bar(edit);
	draw_box_with_title(1, 0, LINES - 2, COLS, "Inställningar", 1);

	int marked_count = 0, new_count = 0, unhandled_count = 0;
	if (log_list != NULL) {
		for (size_t i = 0; i < log_list->count; ++i) {
			if (log_list->items[i].marked) marked_count++;
			if (log_list->items[i].handled == 0) {
				new_count++;
				unhandled_count++;
			}
		}
	}

	int footer_rows = (LINES >= 27) ? 3 : (LINES >= 24) ? 2 : 1;
	int content_top = (LINES >= 26) ? 3 : 2;
	int content_bottom = LINES - 2 - footer_rows;
	int avail_rows = content_bottom - content_top + 1;
	if (avail_rows < 1) avail_rows = 1;

	int two_cols = (COLS >= 92);

	if (two_cols) {
		/* 2-kolumnslayout med vertikal skiljelinje och logiska grupprubriker */
		int mid_x = COLS / 2;
		int left_x = 2;
		int left_w = mid_x - 3;
		int right_x = mid_x + 2;
		int right_w = COLS - right_x - 2;

		int label_w = 15;
		int l_colon = left_x + label_w;
		int l_fcol = l_colon + 2;
		int l_fw = left_w - label_w - 3;
		if (l_fw > 30) l_fw = 30;
		if (l_fw < 14) l_fw = 14;

		int r_colon = right_x + label_w;
		int r_fcol = r_colon + 2;
		int r_fw = right_w - label_w - 3;
		if (r_fw > 30) r_fw = 30;
		if (r_fw < 14) r_fw = 14;

		/* Rita subtil vertikal skiljelinje mellan kolumnerna */
		attron(COLOR_PAIR(CP_BORDER));
		for (int ry = content_top; ry <= content_bottom; ++ry) {
			mvaddch(ry, mid_x, ACS_VLINE);
		}
		attroff(COLOR_PAIR(CP_BORDER));

		int gap = (avail_rows >= 23) ? 1 : 0;

		/* Vänster kolumn: Min Station, Radio (CAT), Databas & Backup */
		typedef struct {
			int field_idx;      /* -1 = grupprubrik, -2 = tom rad */
			const char *title;
		} ColRow;

		ColRow left_rows[28];
		int lc = 0;
		left_rows[lc++] = (ColRow){ -1, "Min Station" };
		for (int i = SET_FLD_CALL; i <= SET_FLD_EMAIL; ++i) left_rows[lc++] = (ColRow){ i, NULL };
		if (gap) left_rows[lc++] = (ColRow){ -2, NULL };
		left_rows[lc++] = (ColRow){ -1, "Radio (CAT)" };
		left_rows[lc++] = (ColRow){ SET_FLD_RIG_CAT, NULL };
		if (gap) left_rows[lc++] = (ColRow){ -2, NULL };
		left_rows[lc++] = (ColRow){ -1, "Databas & Backup" };
		for (int i = SET_FLD_DB_NAME; i <= SET_FLD_DB_BACKUP; ++i) left_rows[lc++] = (ColRow){ i, NULL };
		if (gap) left_rows[lc++] = (ColRow){ -2, NULL };
		left_rows[lc++] = (ColRow){ -1, "Tävlingsinställningar" };
		left_rows[lc++] = (ColRow){ SET_FLD_CONTEST_MODE, NULL };
		left_rows[lc++] = (ColRow){ SET_FLD_NET_SYNC, NULL };

		int l_scroll = 0;
		if (active < SET_LEFT_COL_COUNT && lc > avail_rows) {
			for (int r = 0; r < lc; ++r) {
				if (left_rows[r].field_idx == active) {
					if (r >= avail_rows) l_scroll = r - avail_rows + 1;
					break;
				}
			}
		}
		for (int r = 0; r < avail_rows && (l_scroll + r) < lc; ++r) {
			int y = content_top + r;
			ColRow cr = left_rows[l_scroll + r];
			if (cr.field_idx == -1) {
				draw_settings_group_header(y, left_x, left_w, cr.title);
			} else if (cr.field_idx >= 0) {
				draw_settings_field_item(cr.field_idx, y, left_x, left_w,
							 l_colon, l_fcol, l_fw,
							 edit, active, cursor_pos, log_list,
							 marked_count, new_count, unhandled_count,
							 cur_y, cur_x);
			}
		}
		if (l_scroll > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(1, mid_x - 4, " ^ ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
		if (l_scroll + avail_rows < lc) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(content_bottom + 1, mid_x - 4, " v ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}

		/* Höger kolumn: QRZ.COM, Utseende & Gränssnitt, Import, Export & Logg */
		ColRow right_rows[28];
		int rc = 0;
		right_rows[rc++] = (ColRow){ -1, "QRZ.COM" };
		for (int i = SET_FLD_QRZ_USER; i <= SET_FLD_QRZ_SYNC_DOWN; ++i) right_rows[rc++] = (ColRow){ i, NULL };
		if (gap) right_rows[rc++] = (ColRow){ -2, NULL };
		right_rows[rc++] = (ColRow){ -1, "Utseende & Gränssnitt" };
		for (int i = SET_FLD_THEME; i <= SET_FLD_MOUSE; ++i) right_rows[rc++] = (ColRow){ i, NULL };
		if (gap) right_rows[rc++] = (ColRow){ -2, NULL };
		right_rows[rc++] = (ColRow){ -1, "Import, Export & Logg" };
		for (int i = SET_FLD_IMPORT_ADIF; i <= SET_FLD_CLEAR_LOG; ++i) right_rows[rc++] = (ColRow){ i, NULL };

		int r_scroll = 0;
		if (active >= SET_LEFT_COL_COUNT && rc > avail_rows) {
			for (int r = 0; r < rc; ++r) {
				if (right_rows[r].field_idx == active) {
					if (r >= avail_rows) r_scroll = r - avail_rows + 1;
					break;
				}
			}
		}
		for (int r = 0; r < avail_rows && (r_scroll + r) < rc; ++r) {
			int y = content_top + r;
			ColRow cr = right_rows[r_scroll + r];
			if (cr.field_idx == -1) {
				draw_settings_group_header(y, right_x, right_w, cr.title);
			} else if (cr.field_idx >= 0) {
				draw_settings_field_item(cr.field_idx, y, right_x, right_w,
							 r_colon, r_fcol, r_fw,
							 edit, active, cursor_pos, log_list,
							 marked_count, new_count, unhandled_count,
							 cur_y, cur_x);
			}
		}
		if (r_scroll > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(1, COLS - 5, " ^ ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
		if (r_scroll + avail_rows < rc) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(content_bottom + 1, COLS - 5, " v ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
	} else {
		/* Smal terminal (< 92 kolumner): 1 kolumn med grupprubriker och vertikal skroll */
		typedef struct {
			int field_idx;
			const char *title;
		} FlatRow;

		FlatRow rows[48];
		int cnt = 0;
		rows[cnt++] = (FlatRow){ -1, "Min Station" };
		for (int i = SET_FLD_CALL; i <= SET_FLD_EMAIL; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, "Radio (CAT)" };
		rows[cnt++] = (FlatRow){ SET_FLD_RIG_CAT, NULL };
		rows[cnt++] = (FlatRow){ -1, "Databas & Backup" };
		for (int i = SET_FLD_DB_NAME; i <= SET_FLD_DB_BACKUP; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, "Tävlingsinställningar" };
		rows[cnt++] = (FlatRow){ SET_FLD_CONTEST_MODE, NULL };
		rows[cnt++] = (FlatRow){ SET_FLD_NET_SYNC, NULL };
		rows[cnt++] = (FlatRow){ -1, "QRZ.COM" };
		for (int i = SET_FLD_QRZ_USER; i <= SET_FLD_QRZ_SYNC_DOWN; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, "Utseende & Gränssnitt" };
		for (int i = SET_FLD_THEME; i <= SET_FLD_MOUSE; ++i) rows[cnt++] = (FlatRow){ i, NULL };
		rows[cnt++] = (FlatRow){ -1, "Import, Export & Logg" };
		for (int i = SET_FLD_IMPORT_ADIF; i <= SET_FLD_CLEAR_LOG; ++i) rows[cnt++] = (FlatRow){ i, NULL };

		int active_row = 0;
		for (int r = 0; r < cnt; ++r) {
			if (rows[r].field_idx == active) {
				active_row = r;
				break;
			}
		}
		int scroll_offset = 0;
		if (cnt > avail_rows && active_row >= avail_rows) {
			scroll_offset = active_row - avail_rows + 1;
		}

		int col_x = 2;
		int col_w = COLS - 4;
		int colon_col = 19;
		int fcol = colon_col + 2;
		int fw = COLS - fcol - 3;
		if (fw > 34) fw = 34;
		if (fw < 14) fw = 14;

		for (int r = 0; r < avail_rows && (scroll_offset + r) < cnt; ++r) {
			int y = content_top + r;
			FlatRow fr = rows[scroll_offset + r];
			if (fr.field_idx == -1) {
				draw_settings_group_header(y, col_x, col_w, fr.title);
			} else if (fr.field_idx >= 0) {
				draw_settings_field_item(fr.field_idx, y, col_x, col_w,
							 colon_col, fcol, fw,
							 edit, active, cursor_pos, log_list,
							 marked_count, new_count, unhandled_count,
							 cur_y, cur_x);
			}
		}

		if (scroll_offset > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(1, COLS - 5, " ^ ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
		if (scroll_offset + avail_rows < cnt) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(LINES - 2, COLS - 5, " v ");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
	}

	/* Visa status, bygginformation och kompakt hjälprad nederst i rutan */
	char build_info[128];
#if defined(__clang__)
	snprintf(build_info, sizeof(build_info), "Version: %s | Byggdatum: %s | Kompilator: Clang %s",
		 APP_VERSION, APP_BUILD_DATE, __clang_version__);
#elif defined(__GNUC__)
	snprintf(build_info, sizeof(build_info), "Version: %s | Byggdatum: %s | Kompilator: GCC %d.%d.%d",
		 APP_VERSION, APP_BUILD_DATE, __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
	snprintf(build_info, sizeof(build_info), "Version: %s | Byggdatum: %s",
		 APP_VERSION, APP_BUILD_DATE);
#endif

	const char *footer_hint =
		"Pilar/Tab/Mus: Välj fält  |  Enter/Mellanslag: Ändra/Kör  |  F12: Spara & stäng  |  Esc: Stäng";

	int max_foot_w = COLS - 6;
	if (max_foot_w < 10) max_foot_w = 10;
	char clip_buf[256];

	if (LINES >= 27) {
		if (status_msg != NULL && status_msg[0] != '\0') {
			char sline[256];
			snprintf(sline, sizeof(sline), "Status: %s", status_msg);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), sline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(LINES - 4, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}
		char bline[160];
		snprintf(bline, sizeof(bline), "Bygginfo: %s", build_info);
		utf8_pad_or_clip(clip_buf, sizeof(clip_buf), bline, max_foot_w, 0);
		attron(COLOR_PAIR(CP_BORDER));
		mvprintw(LINES - 3, 3, "%s", clip_buf);
		attroff(COLOR_PAIR(CP_BORDER));

		utf8_pad_or_clip(clip_buf, sizeof(clip_buf), footer_hint, max_foot_w, 0);
		mvprintw(LINES - 2, 3, "%s", clip_buf);
	} else if (LINES >= 24) {
		if (status_msg != NULL && status_msg[0] != '\0') {
			char sline[256];
			snprintf(sline, sizeof(sline), "Status: %s", status_msg);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), sline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(LINES - 3, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		} else {
			char bline[160];
			snprintf(bline, sizeof(bline), "Bygginfo: %s", build_info);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), bline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_BORDER));
			mvprintw(LINES - 3, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_BORDER));
		}
		utf8_pad_or_clip(clip_buf, sizeof(clip_buf), footer_hint, max_foot_w, 0);
		mvprintw(LINES - 2, 3, "%s", clip_buf);
	} else {
		if (status_msg != NULL && status_msg[0] != '\0') {
			char sline[256];
			snprintf(sline, sizeof(sline), "Status: %s", status_msg);
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), sline, max_foot_w, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(LINES - 2, 3, "%s", clip_buf);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		} else if (LINES >= 17) {
			utf8_pad_or_clip(clip_buf, sizeof(clip_buf), footer_hint, max_foot_w, 0);
			mvprintw(LINES - 2, 3, "%s", clip_buf);
		}
	}

	draw_bottom_fkey_bar(1, FOCUS_INPUT, NULL, 0);
	curs_set(is_settings_text_field(active) ? 1 : 0);
	move(*cur_y, *cur_x);
}

/**
 * @brief Visar en interaktiv rullgardinsmeny (drop-down lista) för val av färgschema (THEME_COUNT teman).
 * Förhandsgranskar schemat i realtid vid navigering. Bekräfta med Enter/Mellanslag, avbryt med Esc.
 * @param edit Pekare till stationsinställningar som uppdateras vid val.
 * @param log_list Logglistan för bakgrundsritning.
 * @param status_msg Statusmeddelande.
 * @return 0 vid Esc/avbryt, 1 vid bekräftat val (Enter/Mellanslag), 2 vid Tab, 3 vid Shift-Tab.
 */
static int run_theme_dropdown(StationSettings *edit, const QSOList *log_list, const char *status_msg)
{
	int orig_theme = edit->theme;
	if (orig_theme < 0 || orig_theme >= THEME_COUNT) {
		orig_theme = THEME_DEFAULT;
	}
	int sel_idx = orig_theme;

	int scroll_offset = 0;
	curs_set(0);

	while (1) {
		int list_w = 35;
		int pop_x = (COLS >= 92) ? (COLS / 2 + 4) : (COLS - list_w) / 2;
		if (pop_x + list_w >= COLS) pop_x = COLS - list_w - 1;
		if (pop_x < 1) pop_x = 1;

		int avail_h = LINES - 6;
		int visible_items = THEME_COUNT;
		if (visible_items + 2 > avail_h) {
			visible_items = avail_h - 2;
			if (visible_items < 4) visible_items = 4;
			if (visible_items > THEME_COUNT) visible_items = THEME_COUNT;
		}
		int list_h = visible_items + 2;
		int pop_y = (LINES - list_h) / 2;
		if (pop_y < 2) pop_y = 2;

		if (sel_idx < scroll_offset) {
			scroll_offset = sel_idx;
		} else if (sel_idx >= scroll_offset + visible_items) {
			scroll_offset = sel_idx - visible_items + 1;
		}
		if (scroll_offset < 0) scroll_offset = 0;
		if (scroll_offset + visible_items > THEME_COUNT) {
			scroll_offset = THEME_COUNT - visible_items;
			if (scroll_offset < 0) scroll_offset = 0;
		}

		draw_settings_dialog_view(edit, SET_FLD_THEME, 0, log_list, status_msg, NULL, NULL);
		curs_set(0);

		/* Rita popup-ram */
		draw_box_with_title(pop_y, pop_x, list_h, list_w, "Färgscheman", 1);

		if (scroll_offset > 0) {
			mvprintw(pop_y, pop_x + list_w - 2, "^");
		}
		if (scroll_offset + visible_items < THEME_COUNT) {
			mvprintw(pop_y + list_h - 1, pop_x + list_w - 2, "v");
		}

		for (int i = 0; i < visible_items; ++i) {
			int item_idx = scroll_offset + i;
			if (item_idx >= THEME_COUNT) break;
			int r = pop_y + 1 + i;
			int is_sel = (item_idx == sel_idx);

			char item_buf[64];
			utf8_pad_or_clip(item_buf, sizeof(item_buf), THEME_NAMES[item_idx], 27, 0);

			if (is_sel) {
				attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				mvprintw(r, pop_x + 1, " > %s < ", item_buf);
				attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
			} else {
				attron(COLOR_PAIR(CP_FIELD_INACTIVE));
				mvprintw(r, pop_x + 1, "   %s   ", item_buf);
				attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
			}
		}

		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y >= pop_y + 1 && mev.y < pop_y + 1 + visible_items &&
					    mev.x >= pop_x && mev.x < pop_x + list_w) {
						int idx = scroll_offset + (mev.y - (pop_y + 1));
						if (idx >= 0 && idx < THEME_COUNT) {
							sel_idx = idx;
							apply_color_theme(sel_idx);
							ch = '\n';
						} else {
							continue;
						}
					} else if (mev.y < pop_y || mev.y >= pop_y + list_h ||
						   mev.x < pop_x || mev.x >= pop_x + list_w) {
						ch = 27;
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == 27) {
			edit->theme = orig_theme;
			apply_color_theme(orig_theme);
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(12)) {
			edit->theme = sel_idx;
			apply_color_theme(sel_idx);
			curs_set(1);
			return 4;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			edit->theme = sel_idx;
			apply_color_theme(sel_idx);
			curs_set(1);
			return 1;
		} else if (ch == '\t') {
			edit->theme = sel_idx;
			apply_color_theme(sel_idx);
			curs_set(1);
			return 2;
		} else if (ch == KEY_BTAB) {
			edit->theme = sel_idx;
			apply_color_theme(sel_idx);
			curs_set(1);
			return 3;
		} else if (ch == KEY_UP || ch == 'k' || ch == 'K') {
			if (sel_idx > 0) sel_idx--;
			else sel_idx = THEME_COUNT - 1;
			apply_color_theme(sel_idx);
		} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
			if (sel_idx + 1 < THEME_COUNT) sel_idx++;
			else sel_idx = 0;
			apply_color_theme(sel_idx);
		} else if (ch == KEY_HOME) {
			sel_idx = 0;
			apply_color_theme(sel_idx);
		} else if (ch == KEY_END) {
			sel_idx = THEME_COUNT - 1;
			apply_color_theme(sel_idx);
		} else if (ch == KEY_PPAGE) {
			sel_idx -= visible_items;
			if (sel_idx < 0) sel_idx = 0;
			apply_color_theme(sel_idx);
		} else if (ch == KEY_NPAGE) {
			sel_idx += visible_items;
			if (sel_idx >= THEME_COUNT) sel_idx = THEME_COUNT - 1;
			apply_color_theme(sel_idx);
		} else if (ch >= '1' && ch <= '9') {
			int target = ch - '1';
			if (target < THEME_COUNT) {
				sel_idx = target;
				apply_color_theme(sel_idx);
			}
		}
	}
}

/**
 * @brief Jämförelsefunktion för skiftlägesokänslig sortering av databasnamn i qsort().
 */
static int cmp_db_names(const void *a, const void *b)
{
	const char *sa = *(const char * const *)a;
	const char *sb = *(const char * const *)b;
	return strcasecmp(sa, sb);
}

/**
 * @brief Visar en popup-lista med befintliga SQLite-databaser (.sq3) i ~/.ueilogg/ samt val att ange nytt namn.
 * @return 0 vid Esc, 1 om befintlig databas valdes, 2 om '< Nytt databasnamn... >' valdes.
 */
static int run_db_picker_dropdown(StationSettings *edit, const QSOList *log_list, const char *status_msg)
{
	ensure_app_data_dir();
	const char *app_dir = get_app_data_dir();

	char **items = NULL;
	int count = 0;
	int cap = 0;
	int has_default = 0;

	DIR *dp = opendir(app_dir);
	if (dp != NULL) {
		struct dirent *ent;
		while ((ent = readdir(dp)) != NULL) {
			const char *name = ent->d_name;
			size_t len = strlen(name);
			if (len > 4 && strcasecmp(name + len - 4, ".sq3") == 0) {
				char full[PATH_MAX];
				build_app_data_path(name, full, sizeof(full));
				struct stat st_f;
				if (stat(full, &st_f) == 0 && S_ISREG(st_f.st_mode)) {
					if (count >= cap) {
						int ncap = cap ? cap * 2 : 16;
						char **tmp = realloc(items, (size_t)ncap * sizeof(char *));
						if (!tmp) break;
						items = tmp;
						cap = ncap;
					}
					char *dup = strdup(name);
					if (dup) {
						items[count++] = dup;
						if (strcmp(name, DEFAULT_LOG_NAME) == 0) has_default = 1;
					}
				}
			}
		}
		closedir(dp);
	}

	if (!has_default) {
		if (count >= cap) {
			int ncap = cap ? cap * 2 : 16;
			char **tmp = realloc(items, (size_t)ncap * sizeof(char *));
			if (tmp) {
				items = tmp;
				cap = ncap;
			}
		}
		if (count < cap) {
			char *dup = strdup(DEFAULT_LOG_NAME);
			if (dup) items[count++] = dup;
		}
	}
	if (count > 1) {
		qsort(items, (size_t)count, sizeof(char *), cmp_db_names);
	}

	/* Lägg till val för att skapa ny databas sist */
	const char *new_label = "< Nytt databasnamn... >";
	if (count >= cap) {
		int ncap = cap ? cap * 2 : 16;
		char **tmp = realloc(items, (size_t)ncap * sizeof(char *));
		if (tmp) {
			items = tmp;
			cap = ncap;
		}
	}
	int create_idx = -1;
	if (count < cap) {
		char *dup = strdup(new_label);
		if (dup) {
			create_idx = count;
			items[count++] = dup;
		}
	}

	int sel_idx = 0;
	for (int i = 0; i < count; ++i) {
		if (i != create_idx && strcmp(items[i], edit->db_name) == 0) {
			sel_idx = i;
			break;
		}
	}

	int scroll_offset = 0;
	int result = 0;
	curs_set(0);

	while (1) {
		int list_w = 38;
		int pop_x = (COLS >= 92) ? 4 : (COLS - list_w) / 2;
		if (pop_x + list_w >= COLS) pop_x = COLS - list_w - 1;
		if (pop_x < 1) pop_x = 1;
		int max_vis = LINES - 6;
		if (max_vis < 4) max_vis = 4;
		int visible_items = (count < max_vis) ? count : max_vis;
		int list_h = visible_items + 2;
		int pop_y = (LINES - list_h) / 2;
		if (pop_y < 2) pop_y = 2;

		if (sel_idx < scroll_offset) scroll_offset = sel_idx;
		else if (sel_idx >= scroll_offset + visible_items) scroll_offset = sel_idx - visible_items + 1;

		draw_settings_dialog_view(edit, SET_FLD_DB_PICK, 0, log_list, status_msg, NULL, NULL);
		curs_set(0);
		draw_box_with_title(pop_y, pop_x, list_h, list_w, "Välj databas (~/.ueilogg)", 1);

		for (int i = 0; i < visible_items; ++i) {
			int idx = scroll_offset + i;
			if (idx >= count) break;
			char disp[64];
			utf8_pad_or_clip(disp, sizeof(disp), items[idx], list_w - 8, 0);
			int r = pop_y + 1 + i;
			if (idx == sel_idx) {
				attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				mvprintw(r, pop_x + 1, " > %s < ", disp);
				attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
			} else {
				attron(COLOR_PAIR(CP_FIELD_INACTIVE));
				mvprintw(r, pop_x + 1, "   %s   ", disp);
				attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
			}
		}
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y >= pop_y + 1 && mev.y < pop_y + 1 + visible_items &&
					    mev.x >= pop_x && mev.x < pop_x + list_w) {
						int idx = scroll_offset + (mev.y - (pop_y + 1));
						if (idx >= 0 && idx < count) {
							sel_idx = idx;
							ch = '\n';
						} else {
							continue;
						}
					} else if (mev.y < pop_y || mev.y >= pop_y + list_h ||
						   mev.x < pop_x || mev.x >= pop_x + list_w) {
						ch = 27;
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == 27) {
			result = 0;
			break;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			if (sel_idx == create_idx) {
				result = 2;
			} else {
				copy_str(edit->db_name, sizeof(edit->db_name), items[sel_idx]);
				result = 1;
			}
			break;
		} else if (ch == KEY_UP || ch == 'k' || ch == 'K') {
			sel_idx = (sel_idx > 0) ? sel_idx - 1 : count - 1;
		} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
			sel_idx = (sel_idx + 1 < count) ? sel_idx + 1 : 0;
		} else if (ch == KEY_HOME) {
			sel_idx = 0;
		} else if (ch == KEY_END) {
			sel_idx = count - 1;
		}
	}

	for (int i = 0; i < count; ++i) free(items[i]);
	free(items);
	curs_set(1);
	return result;
}

/**
 * @brief Returnerar markörens slutposition (antal tecken) för angivet textfält i inställningarna.
 */
static int settings_field_cursor_end(const StationSettings *edit, int active)
{
	switch (active) {
	case SET_FLD_CALL:     return utf8_display_width(edit->call);
	case SET_FLD_NAME:     return utf8_display_width(edit->name);
	case SET_FLD_QTH:      return utf8_display_width(edit->qth);
	case SET_FLD_GRID:     return utf8_display_width(edit->gridsquare);
	case SET_FLD_TIMEZONE: return utf8_display_width(edit->timezone);
	case SET_FLD_CQ_ZONE:  return utf8_display_width(edit->cq_zone);
	case SET_FLD_ITU_ZONE: return utf8_display_width(edit->itu_zone);
	case SET_FLD_STATE:    return utf8_display_width(edit->state);
	case SET_FLD_DISTRICT: return utf8_display_width(edit->district);
	case SET_FLD_COUNTY:   return utf8_display_width(edit->county);
	case SET_FLD_CLUB:     return utf8_display_width(edit->club);
	case SET_FLD_EMAIL:    return utf8_display_width(edit->email);
	case SET_FLD_QRZ_USER: return utf8_display_width(edit->qrz_username);
	case SET_FLD_QRZ_PASS: return utf8_display_width(edit->qrz_password);
	case SET_FLD_QRZ_API:  return utf8_display_width(edit->qrz_api_key);
	case SET_FLD_DB_NAME:  return utf8_display_width(edit->db_name);
	default: return 0;
	}
}

/**
 * @brief Återställer redigeringsindex (editing_index) efter en import/synk som sorterat om loggen.
 */
static void restore_editing_index_after_import(const QSOList *log_list, QSO *qso,
					       int *editing_index, int had_edit,
					       const QSO *orig_edited)
{
	if (!had_edit || !editing_index || !log_list || !orig_edited) return;
	int found_new_idx = -1;
	for (size_t k = 0; k < log_list->count; ++k) {
		const QSO *item = &log_list->items[k];
		if (strcasecmp(item->call, orig_edited->call) == 0 &&
		    strcmp(item->date, orig_edited->date) == 0 &&
		    strcmp(item->time_utc, orig_edited->time_utc) == 0 &&
		    strcasecmp(item->band, orig_edited->band) == 0) {
			found_new_idx = (int)k;
			break;
		}
	}
	*editing_index = found_new_idx;
	if (found_new_idx >= 0 && qso) {
		qso->id = log_list->items[found_new_idx].id;
	}
}

/**
 * @brief Kör gemensamt exportflöde för ADIF (is_csv=0) och CSV (is_csv=1).
 */
static void run_export_dialog(const StationSettings *edit, QSO *qso, const int *editing_index,
			      QSOList *log_list, int is_csv,
			      char *status_msg, size_t status_sz)
{
	const char *fmt_name = is_csv ? "CSV" : "ADIF";
	if (log_list == NULL || log_list->count == 0) {
		copy_str(status_msg, status_sz, "Loggen är tom – inget att exportera.");
		return;
	}

	int m_cnt = 0, m_new_cnt = 0, new_cnt = 0, handled_cnt = 0;
	for (size_t i = 0; i < log_list->count; ++i) {
		if (log_list->items[i].marked) {
			m_cnt++;
			if (log_list->items[i].handled == 0) m_new_cnt++;
		}
		if (log_list->items[i].handled == 0) new_cnt++;
		else handled_cnt++;
	}

	int exp_mode = EXPORT_MODE_ALL;
	int only_new = 0;
	char diag_title[128];

	if (m_cnt > 0) {
		exp_mode = EXPORT_MODE_MARKED;
		only_new = (m_new_cnt == m_cnt);
		snprintf(diag_title, sizeof(diag_title), "Exportera %d markerade QSO till %s", m_cnt, fmt_name);
	} else if (new_cnt > 0 && handled_cnt > 0) {
		int choice = 0;
		char box_title[64];
		snprintf(box_title, sizeof(box_title), "Exportera till %s", fmt_name);
		while (1) {
			int box_h = 8, box_w = 48;
			int by = (LINES - box_h) / 2;
			int bx = (COLS - box_w) / 2;
			attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
			for (int r = 0; r < box_h; ++r) {
				mvhline(by + r, bx, ' ', box_w);
			}
			draw_box_with_title(by, bx, box_h, box_w, box_title, 1);
			attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
			mvprintw(by + 2, bx + 4, "[N] Exportera endast nya  (%d QSO)", new_cnt);
			mvprintw(by + 3, bx + 4, "[A] Exportera hela loggen (%zu QSO)", log_list->count);
			mvprintw(by + 5, bx + 4, "[Esc] Avbryt");
			attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
			refresh();

			wint_t kwch = 0;
			int kres = tui_poll_get_wch(-1, &kwch);
			int k = (kres == ERR) ? ERR : ((kres == KEY_CODE_YES || kwch < 256) ? (int)kwch : -2);
			if (k == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
				continue;
			}
			if (k == 'n' || k == 'N' || k == '\n' || k == '\r' || k == KEY_ENTER) {
				choice = 1;
				break;
			} else if (k == 'a' || k == 'A' || k == 'h' || k == 'H') {
				choice = 2;
				break;
			} else if (k == 27 || k == KEY_F(10) || k == KEY_F(12)) {
				choice = 0;
				break;
			}
		}
		if (choice == 0) {
			snprintf(status_msg, status_sz, "%s-export avbröts.", fmt_name);
			return;
		}
		if (choice == 1) {
			exp_mode = EXPORT_MODE_ONLY_NEW;
			only_new = 1;
			snprintf(diag_title, sizeof(diag_title), "Exportera %d nya QSO till %s", new_cnt, fmt_name);
		} else {
			exp_mode = EXPORT_MODE_ALL;
			only_new = 0;
			snprintf(diag_title, sizeof(diag_title), "Exportera hela loggen (%zu QSO) till %s", log_list->count, fmt_name);
		}
	} else if (new_cnt > 0) {
		exp_mode = EXPORT_MODE_ALL;
		only_new = 1;
		snprintf(diag_title, sizeof(diag_title), "Exportera alla (%zu nya QSO) till %s", log_list->count, fmt_name);
	} else {
		exp_mode = EXPORT_MODE_ALL;
		only_new = 0;
		snprintf(diag_title, sizeof(diag_title), "Exportera hela loggen (%zu QSO) till %s", log_list->count, fmt_name);
	}

	char def_name[PATH_MAX];
	build_default_export_filename_with_ext(def_name, sizeof(def_name), edit, only_new, is_csv ? "csv" : "adi");

	char chosen_path[PATH_MAX] = {0};
	int chosen = run_file_dialog(diag_title, ".", is_csv ? ".csv" : ".adi;.adif", chosen_path, sizeof(chosen_path), 1, def_name);
	if (!chosen || chosen_path[0] == '\0') {
		snprintf(status_msg, status_sz, "%s-export avbröts.", fmt_name);
		return;
	}

	char final_path[PATH_MAX];
	copy_str(final_path, sizeof(final_path), chosen_path);
	if (is_csv) {
		const char *ext = strrchr(final_path, '.');
		if (!ext || strcasecmp(ext, ".csv") != 0) {
			if (strlen(final_path) + 4 < sizeof(final_path)) {
				strcat(final_path, ".csv");
			}
		}
	}

	int exported = is_csv ? export_qsos_csv(final_path, log_list, edit, exp_mode)
	: export_qsos_adif(final_path, log_list, edit, exp_mode);
	if (exported < 0) {
		snprintf(status_msg, status_sz, "Kunde inte spara till filen: %s", get_path_basename(final_path));
		return;
	}

	if (!is_csv && qso && editing_index && *editing_index >= 0 && (size_t)*editing_index < log_list->count) {
		qso->handled = log_list->items[*editing_index].handled;
	}
	if (exp_mode == EXPORT_MODE_ONLY_NEW) {
		snprintf(status_msg, status_sz, "Exporterade %d nya QSO till %s!", exported, get_path_basename(final_path));
	} else if (exp_mode == EXPORT_MODE_MARKED) {
		snprintf(status_msg, status_sz, "Exporterade %d markerade QSO till %s!", exported, get_path_basename(final_path));
	} else {
		snprintf(status_msg, status_sz, "Exporterade %d QSO till %s!", exported, get_path_basename(final_path));
	}
}

/**
 * @brief Öppnar en interaktiv dialog för Cabrillo 3.0-export, förifylld från station.conf + contest_meta.
 */
/**
 * @brief Öppnar en .contest-fil i extern terminal-editor ($EDITOR / nano / vi) och återställer TUI.
 */
static int run_editor_exec(const char *editor, const char *file_path)
{
	pid_t pid = fork();
	if (pid < 0) return -1;
	if (pid == 0) {
		execlp(editor, editor, file_path, (char *)NULL);
		_exit(127);
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) return -1;
	}
	if (WIFEXITED(status)) return WEXITSTATUS(status);
	return -1;
}

static void contest_open_in_editor(const char *file_path)
{
	if (!file_path || file_path[0] == '\0') return;
	const char *ed = getenv("EDITOR");
	if (!ed || ed[0] == '\0') ed = getenv("VISUAL");
	if (!ed || ed[0] == '\0') ed = "nano";

	def_prog_mode();
	endwin();
	int rc = run_editor_exec(ed, file_path);
	if (rc != 0 && strcmp(ed, "vi") != 0) {
		(void)run_editor_exec("vi", file_path);
	}
	reset_prog_mode();
	refresh();
}

/**
 * @brief Föreslår ett databasnamn utifrån vald tävlingsprofil och aktuell månad (t.ex. nac_2026-12.sq3).
 */
static void suggest_contest_db_name(const char *rule_file, char *out, size_t out_sz)
{
	char base[64];
	copy_str(base, sizeof(base), rule_file ? rule_file : "contest");
	char *dot = strrchr(base, '.');
	if (dot) *dot = '\0';

	time_t now = time(NULL);
	struct tm tm_u;
	gmtime_r(&now, &tm_u);
	snprintf(out, out_sz, "%s_%04d-%02d.sq3", base, tm_u.tm_year + 1900, tm_u.tm_mon + 1);
}

static int save_and_apply_settings(StationSettings *st, StationSettings *edit,
				    const char *orig_db_name, QSO *qso, int *editing_index,
				    QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
				    char *status_msg, size_t status_sz);

/**
 * @brief Interaktiv "Starta ny tävling / Contest Mode"-dialog i F12.
 * @return 1 om Contest/DX-mode ändrades eller ny tävlingsdatabas startades, 0 vid Esc.
 */
static int run_contest_setup_modal(StationSettings *st, StationSettings *edit,
				   char *orig_db_name, QSO *qso, int *editing_index,
				   QSOList *log_list, int *selected_log_pos,
				   int *log_scroll_offset,
				   char *status_msg, size_t status_sz)
{
	char rule_files[32][128];
	int rule_count = contest_list_rule_files(rule_files, 32);
	if (rule_count == 0) {
		copy_str(status_msg, status_sz, "Hittade inga .contest-filer i ~/.ueilogg/contests/.");
		return 0;
	}

	ContestState cur_cs;
	contest_state_load_from_db(&cur_cs, log_list);

	int rule_idx = 0;
	if (cur_cs.rule_file[0] != '\0') {
		for (int i = 0; i < rule_count; ++i) {
			if (strcasecmp(rule_files[i], cur_cs.rule_file) == 0) {
				rule_idx = i;
				break;
			}
		}
	}

	ContestRule sel_rule;
	char load_err[128] = "";
	char full_p[PATH_MAX + 160];
	snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
	contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err));

	char db_name[128];
	if (cur_cs.enabled) {
		copy_str(db_name, sizeof(db_name), edit->db_name);
	} else {
		suggest_contest_db_name(rule_files[rule_idx], db_name, sizeof(db_name));
	}
	char my_exch[64];
	copy_str(my_exch, sizeof(my_exch), cur_cs.my_exch[0] ? cur_cs.my_exch : sel_rule.my_exch);
	char my_call[32];
	copy_str(my_call, sizeof(my_call), cur_cs.my_call);
	char my_grid[16];
	copy_str(my_grid, sizeof(my_grid), cur_cs.my_grid);
	char my_qth[64];
	copy_str(my_qth, sizeof(my_qth), cur_cs.my_qth);

	enum {
		CS_RULE = 0, CS_DB = 1, CS_EXCH = 2, CS_CALL = 3,
		CS_GRID = 4, CS_QTH = 5, CS_START = 6, CS_DX = 7, CS_COUNT = 8
	};
	int active = 0;
	int cursor_pos = 0;
	char modal_note[128] = "";

	while (1) {
		erase();
		int dw = (COLS >= 80) ? 74 : COLS - 4;
		if (dw < 54) dw = COLS - 2;
		int dh = 20;
		if (dh > LINES - 2) dh = LINES - 2;
		int ty = (LINES - dh) / 2;
		int lx = (COLS - dw) / 2;

		draw_box_with_title(ty, lx, dh, dw, "Tävling / Contest Mode", 1);

		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(ty + 1, lx + 3, "Nuvarande läge: %s%s",
			 cur_cs.enabled ? "CONTEST-MODE " : "DX-MODE (normal)",
			 cur_cs.enabled ? cur_cs.rule.id : "");
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

		int colon_x = lx + 21;
		int fw = dw - 25;
		if (fw < 16) fw = 16;
		int cy = ty + 3, cx = colon_x + 2;

		char rule_disp[96];
		snprintf(rule_disp, sizeof(rule_disp), "< %s >", rule_files[rule_idx]);
		draw_settings_action_row(ty + 3, colon_x, colon_x + 2, fw, "Tävlingsprofil",
					 rule_disp, (active == CS_RULE), 0, &cy, &cx);

		attron(COLOR_PAIR(load_err[0] ? CP_STATUS_WARN : CP_LABEL));
		if (load_err[0]) {
			mvprintw(ty + 4, lx + 3, "Fel i regelfil: %.*s", dw - 22, load_err);
		} else {
			mvprintw(ty + 4, lx + 3, "%.*s  (Sänt: %s | Mott: %s)",
				 dw - 32, sel_rule.name, sel_rule.sent_tpl, sel_rule.rcvd_tpl);
		}
		attroff(COLOR_PAIR(load_err[0] ? CP_STATUS_WARN : CP_LABEL));

		draw_field_aligned(ty + 6,  colon_x, "Databas (.sq3)",   db_name, fw, active == CS_DB,   cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 7,  colon_x, "Eget utbyte",      my_exch, fw, active == CS_EXCH, cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 8,  colon_x, "Portabel signal",  my_call, fw, active == CS_CALL, cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 9,  colon_x, "Portabel lokator", my_grid, fw, active == CS_GRID, cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 10, colon_x, "Portabelt QTH",    my_qth,  fw, active == CS_QTH,  cursor_pos, &cy, &cx);

		draw_settings_action_row(ty + 12, colon_x, colon_x + 2, fw, "Starta Contest",
					 "Aktivera & öppna tävlingsdatabas", active == CS_START, 0, &cy, &cx);
		draw_settings_action_row(ty + 13, colon_x, colon_x + 2, fw, "DX-mode",
					 "Byt tillbaka till normal DX-vy", active == CS_DX, 0, &cy, &cx);

		if (modal_note[0]) {
			attron(COLOR_PAIR(CP_STATUS_OK) | A_BOLD);
			mvprintw(ty + dh - 4, lx + 3, "%.*s", dw - 6, modal_note);
			attroff(COLOR_PAIR(CP_STATUS_OK) | A_BOLD);
		}
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(ty + dh - 2, lx + 3, "V/H: Byt profil  E: Redigera fil  N: Ny från mall  Esc: Avbryt");
		attroff(COLOR_PAIR(CP_LABEL));

		int is_text = (active >= CS_DB && active <= CS_QTH);
		curs_set(is_text ? 1 : 0);
		if (is_text) move(cy, cx);
		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		int ch = (res == ERR) ? ERR : ((res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			(void)getmouse(&mev);
			continue;
		}
		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(edit, 8);
			(void)tui_consume_settings_request();
			if (tui_quit_requested()) return 0;
			continue;
		} else if (ch == 27 || ch == KEY_F(12)) {
			return 0;
		} else if (ch == KEY_UP || ch == KEY_BTAB) {
			active = (active + CS_COUNT - 1) % CS_COUNT;
			cursor_pos = 0;
		} else if (ch == KEY_DOWN || ch == '\t') {
			active = (active + 1) % CS_COUNT;
			cursor_pos = 0;
		} else if (active == CS_RULE && (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ')) {
			if (rule_count <= 0) continue;
			int step = (ch == KEY_LEFT) ? -1 : +1;
			rule_idx = (rule_idx + step + rule_count) % rule_count;
			snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
			contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err));
			suggest_contest_db_name(rule_files[rule_idx], db_name, sizeof(db_name));
			copy_str(my_exch, sizeof(my_exch), sel_rule.my_exch);
		} else if (active == CS_RULE && (ch == 'e' || ch == 'E')) {
			if (rule_count <= 0) continue;
			snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
			contest_open_in_editor(full_p);
			if (contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err)) == 0) {
				snprintf(modal_note, sizeof(modal_note), "Laddade om %s.", rule_files[rule_idx]);
			}
		} else if (active == CS_RULE && (ch == 'n' || ch == 'N')) {
			char new_name[64];
			char src_tpl[PATH_MAX + 64], dst_new[PATH_MAX + 96];
			snprintf(src_tpl, sizeof(src_tpl), "%s/TEMPLATE.contest", get_contests_dir_path());
			int seq_n = rule_count + 1;
			do {
				snprintf(new_name, sizeof(new_name), "egen-tavling-%d.contest", seq_n++);
				snprintf(dst_new, sizeof(dst_new), "%s/%s", get_contests_dir_path(), new_name);
			} while (access(dst_new, F_OK) == 0 && seq_n < 10000);
			FILE *in = fopen(src_tpl, "r");
			FILE *out = in ? fopen(dst_new, "w") : NULL;
			if (in && out) {
				char buf[512];
				size_t n;
				while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
				fclose(out);
				fclose(in);
				contest_open_in_editor(dst_new);
				rule_count = contest_list_rule_files(rule_files, 32);
				if (rule_count <= 0) {
					copy_str(modal_note, sizeof(modal_note), "Inga regelfiler hittades.");
					continue;
				}
				if (rule_idx >= rule_count) rule_idx = 0;
				for (int i = 0; i < rule_count; ++i) {
					if (strcasecmp(rule_files[i], new_name) == 0) {
						rule_idx = i;
						break;
					}
				}
				snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
				contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err));
				suggest_contest_db_name(rule_files[rule_idx], db_name, sizeof(db_name));
				copy_str(my_exch, sizeof(my_exch), sel_rule.my_exch);
				snprintf(modal_note, sizeof(modal_note), "Skapade & laddade %s.", new_name);
			} else {
				if (in) fclose(in);
				if (out) fclose(out);
			}
		} else if ((active == CS_START || active == CS_RULE) &&
			   (ch == '\n' || ch == '\r' || ch == KEY_ENTER)) {
			if (active == CS_RULE) {
				active = CS_START;
				continue;
			}
			if (rule_count <= 0 || load_err[0] != '\0') {
				snprintf(modal_note, sizeof(modal_note), "Åtgärda fel i regelfilen först.");
				continue;
			}
			trim_str(db_name);
			if (db_name[0] != '\0') {
				normalize_db_name(db_name, edit->db_name, sizeof(edit->db_name));
			}
			if (save_and_apply_settings(st, edit, orig_db_name, qso, editing_index,
						    log_list, selected_log_pos, log_scroll_offset,
						    status_msg, status_sz) != 0) {
				snprintf(modal_note, sizeof(modal_note), "Kunde inte byta till databas %.80s.", edit->db_name);
				continue;
			}
			ContestState new_cs;
			contest_state_init(&new_cs);
			new_cs.enabled = 1;
			copy_str(new_cs.rule_file, sizeof(new_cs.rule_file), rule_files[rule_idx]);
			new_cs.rule = sel_rule;
			copy_str(new_cs.my_exch, sizeof(new_cs.my_exch), my_exch);
			to_upper_str(my_call);
			to_upper_str(my_grid);
			copy_str(new_cs.my_call, sizeof(new_cs.my_call), my_call);
			copy_str(new_cs.my_grid, sizeof(new_cs.my_grid), my_grid);
			copy_str(new_cs.my_qth, sizeof(new_cs.my_qth), my_qth);
			contest_state_save_to_db(&new_cs);
			snprintf(status_msg, status_sz, "Contest Mode aktiverat: %s (%s)",
				 sel_rule.id, st->db_name);
			return 1;
		} else if (active == CS_DX && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			save_and_apply_settings(st, edit, orig_db_name, qso, editing_index,
						log_list, selected_log_pos, log_scroll_offset,
						status_msg, status_sz);
			cur_cs.enabled = 0;
			contest_state_save_to_db(&cur_cs);
			copy_str(status_msg, status_sz, "Växlade tillbaka till DX-mode.");
			return 1;
		} else if (is_text) {
			char *buf = (active == CS_DB) ? db_name :
				    (active == CS_EXCH) ? my_exch :
				    (active == CS_CALL) ? my_call :
				    (active == CS_GRID) ? my_grid : my_qth;
			size_t bsz = (active == CS_DB) ? sizeof(db_name) :
				     (active == CS_EXCH) ? sizeof(my_exch) :
				     (active == CS_CALL) ? sizeof(my_call) :
				     (active == CS_GRID) ? sizeof(my_grid) : sizeof(my_qth);
			if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(buf, &cursor_pos);
			} else if (ch == KEY_DC) {
				buf[0] = '\0';
				cursor_pos = 0;
			} else if (ch == KEY_LEFT && cursor_pos > 0) {
				cursor_pos--;
			} else if (ch == KEY_RIGHT && cursor_pos < utf8_display_width(buf)) {
				cursor_pos++;
			} else if (res == OK && wch >= 32 && wch != 127) {
				if (active == CS_CALL || active == CS_GRID) wch = towupper(wch);
				char u8[8];
				size_t u8l = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(buf, bsz, &cursor_pos, u8, u8l);
			}
		}
	}
}

static void run_cabrillo_export_modal(const StationSettings *edit, const QSOList *log_list,
				      char *status_msg, size_t status_sz)
{
	if (log_list == NULL || log_list->count == 0) {
		copy_str(status_msg, status_sz, "Loggen är tom – inget att exportera till Cabrillo.");
		return;
	}

	static const char * const CAT_OP_OPTS[]   = { "SINGLE-OP", "MULTI-OP", "CHECKLOG" };
	static const char * const CAT_BAND_OPTS[] = { "ALL", "160M", "80M", "40M", "20M", "15M", "10M", "6M", "2M" };
	static const char * const CAT_PWR_OPTS[]  = { "HIGH", "LOW", "QRP" };
	static const char * const CAT_MODE_OPTS[] = { "SSB", "CW", "MIXED", "FM", "RTTY", "DIGI" };
	static const char * const CAT_ASS_OPTS[]  = { "NON-ASSISTED", "ASSISTED" };
	static const char * const CAT_ST_OPTS[]   = { "FIXED", "PORTABLE", "MOBILE" };
	static const char * const CAT_TX_OPTS[]   = { "ONE", "TWO", "UNLIMITED" };

	CabrilloMeta meta;
	cabrillo_meta_init_defaults(&meta, edit);
	{
		char saved_ops[128] = "";
		if (!db_is_open() || db_get_meta("cabrillo_operators", saved_ops, sizeof(saved_ops)) != 1 || saved_ops[0] == '\0') {
			cabrillo_meta_apply_log_operators(&meta, log_list);
		}
	}

	enum {
		CAB_CONTEST = 0,
		CAB_CALLSIGN,
		CAB_NAME,
		CAB_CITY,
		CAB_GRID,
		CAB_EMAIL,
		CAB_CLUB,
		CAB_OPERATORS,
		CAB_SCORE,
		CAB_SOAPBOX,
		CAB_CAT_OP,
		CAB_CAT_BAND,
		CAB_CAT_PWR,
		CAB_CAT_MODE,
		CAB_CAT_ASS,
		CAB_CAT_ST,
		CAB_CAT_TX,
		CAB_EXPORT_BTN,
		CAB_FIELD_COUNT
	};

	UiBoxRect hits[CAB_FIELD_COUNT];
	int active = CAB_CONTEST;
	int cursor_pos = utf8_display_width(meta.contest);

	while (1) {
		for (int i = 0; i < CAB_FIELD_COUNT; ++i) {
			hits[i] = (UiBoxRect){ -1, -1, -1, -1 };
		}

		erase();
		draw_top_bar(edit);
		draw_box_with_title(1, 0, LINES - 2, COLS, "Exportera Cabrillo 3.0", 1);

		int cur_y = 3, cur_x = 20;
		int two_cols = (COLS >= 90);
		int content_top = (LINES >= 25) ? 3 : 2;
		int content_bottom = LINES - 4;
		int avail = content_bottom - content_top + 1;
		if (avail < 1) avail = 1;

		int mid_x = COLS / 2;
		int lx = 2, lw = two_cols ? (mid_x - 3) : (COLS - 4);
		int rx = mid_x + 2, rw = COLS - rx - 2;
		int label_w = 14;
		int l_colon = lx + label_w, l_fcol = l_colon + 2;
		int l_fw = lw - label_w - 3;
		if (l_fw > 30) l_fw = 30;
		if (l_fw < 14) l_fw = 14;

		int r_colon = rx + label_w, r_fcol = r_colon + 2;
		int r_fw = rw - label_w - 3;
		if (r_fw > 26) r_fw = 26;
		if (r_fw < 14) r_fw = 14;

		if (two_cols) {
			attron(COLOR_PAIR(CP_BORDER));
			for (int ry = content_top; ry <= content_bottom; ++ry) {
				mvaddch(ry, mid_x, ACS_VLINE);
			}
			attroff(COLOR_PAIR(CP_BORDER));
		}

		/* Vänster: Stations- & tävlingsuppgifter (0..9) */
		const char *l_labels[10] = {
			"Tävling", "Signal", "Namn", "Ort", "Lokator",
			"E-post", "Klubb", "Operatörer", "Poäng", "Kommentar"
		};
		char *l_ptrs[10] = {
			meta.contest, meta.callsign, meta.name, meta.address_city, meta.grid_locator,
			meta.email, meta.club, meta.operators, meta.claimed_score, meta.soapbox
		};
		size_t l_maxs[10] = {
			sizeof(meta.contest), sizeof(meta.callsign), sizeof(meta.name),
			sizeof(meta.address_city), sizeof(meta.grid_locator), sizeof(meta.email),
			sizeof(meta.club), sizeof(meta.operators), sizeof(meta.claimed_score),
			sizeof(meta.soapbox)
		};

		/* Höger: Cabrillo-kategorier (10..16) + Exportknapp (17) */
		const char *r_labels[7] = {
			"Operatör", "Band", "Effekt", "Mode", "Assistans", "Station", "Sändare"
		};
		char *r_ptrs[7] = {
			meta.cat_operator, meta.cat_band, meta.cat_power, meta.cat_mode,
			meta.cat_assisted, meta.cat_station, meta.cat_transmitter
		};

		if (two_cols) {
			draw_settings_group_header(content_top, lx, lw, "Station & Tävling");
			for (int i = 0; i < 10 && (content_top + 1 + i) <= content_bottom; ++i) {
				int y = content_top + 1 + i;
				hits[i] = (UiBoxRect){ y, y, lx, lx + lw - 1 };
				draw_field_aligned(y, l_colon, l_labels[i], l_ptrs[i], l_fw,
						   active == i, cursor_pos, &cur_y, &cur_x);
			}

			draw_settings_group_header(content_top, rx, rw, "Cabrillo-kategorier");
			for (int i = 0; i < 7 && (content_top + 1 + i) <= content_bottom; ++i) {
				int idx = CAB_CAT_OP + i;
				int y = content_top + 1 + i;
				hits[idx] = (UiBoxRect){ y, y, rx, rx + rw - 1 };
				draw_settings_toggle_row(y, r_colon, r_fcol, r_fw, r_labels[i],
							 r_ptrs[i], active == idx, &cur_y, &cur_x);
			}
			int btn_y = content_top + 9;
			if (btn_y <= content_bottom) {
				hits[CAB_EXPORT_BTN] = (UiBoxRect){ btn_y, btn_y, rx, rx + rw - 1 };
				draw_settings_action_row(btn_y, r_colon, r_fcol, r_fw, "Exportera",
							 "Spara Cabrillo 3.0...",
							 active == CAB_EXPORT_BTN, 0, &cur_y, &cur_x);
			}
		} else {
			int scroll = (active >= avail) ? (active - avail + 1) : 0;
			for (int i = 0; i < avail && (scroll + i) < CAB_FIELD_COUNT; ++i) {
				int idx = scroll + i;
				int y = content_top + i;
				hits[idx] = (UiBoxRect){ y, y, lx, lx + lw - 1 };
				if (idx < 10) {
					draw_field_aligned(y, l_colon, l_labels[idx], l_ptrs[idx], l_fw,
							   active == idx, cursor_pos, &cur_y, &cur_x);
				} else if (idx < CAB_EXPORT_BTN) {
					draw_settings_toggle_row(y, l_colon, l_fcol, l_fw,
								 r_labels[idx - CAB_CAT_OP],
								 r_ptrs[idx - CAB_CAT_OP],
								 active == idx, &cur_y, &cur_x);
				} else {
					draw_settings_action_row(y, l_colon, l_fcol, l_fw, "Exportera",
								 "Spara Cabrillo 3.0...",
								 active == idx, 0, &cur_y, &cur_x);
				}
			}
		}

		{
			char fclip[160];
			utf8_pad_or_clip(fclip, sizeof(fclip),
					 "Pilar/Tab/Mus: Välj fält  |  Vänster/Höger/Space: Byt kategori  |  F12: Exportera  |  Esc: Avbryt",
					 (COLS > 6) ? (COLS - 6) : 1, 0);
			mvprintw(LINES - 3, 3, "%s", fclip);
		}
		draw_bottom_fkey_bar(1, FOCUS_INPUT, NULL, 0);
		curs_set(active < 10 ? 1 : 0);
		move(cur_y, cur_x);
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;

		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
				if (fk != ERR && (mev.bstate & (BUTTON1_CLICKED | BUTTON1_PRESSED))) {
					ch = fk;
				} else if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					int hit = -1;
					for (int i = 0; i < CAB_FIELD_COUNT; ++i) {
						if (hits[i].y1 >= 0 && mev.y >= hits[i].y1 && mev.y <= hits[i].y2 &&
						    mev.x >= hits[i].x1 && mev.x <= hits[i].x2) {
							hit = i;
							break;
						}
					}
					if (hit >= 0) {
						active = hit;
						cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
						if (active >= 10) ch = '\n';
						else continue;
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == 27) {
			copy_str(status_msg, status_sz, "Cabrillo-export avbröts.");
			return;
		} else if (ch == KEY_F(12) || (active == CAB_EXPORT_BTN && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' '))) {
			to_upper_str(meta.contest);
			to_upper_str(meta.callsign);
			to_upper_str(meta.grid_locator);
			trim_str(meta.club);
			to_upper_str(meta.club);
			to_upper_str(meta.operators);
			cabrillo_meta_save_to_db(&meta);

			char def_name[128];
			snprintf(def_name, sizeof(def_name), "%s_%s.cbr",
				 meta.callsign[0] ? meta.callsign : "QSOLOG",
				 meta.contest[0] ? meta.contest : "CONTEST");
			for (char *p = def_name; *p; ++p) {
				if (*p == '/' || *p == ' ' || *p == '\\') *p = '-';
			}

			char chosen_path[PATH_MAX] = {0};
			int chosen = run_file_dialog("Exportera Cabrillo 3.0", ".", ".cbr;.log",
						     chosen_path, sizeof(chosen_path), 1, def_name);
			if (!chosen || chosen_path[0] == '\0') {
				copy_str(status_msg, status_sz, "Cabrillo-export avbröts.");
				return;
			}

			int exported = export_qsos_cabrillo(chosen_path, log_list, edit, &meta);
			if (exported < 0) {
				snprintf(status_msg, status_sz, "Kunde inte spara Cabrillo-fil: %s",
					 get_path_basename(chosen_path));
			} else {
				snprintf(status_msg, status_sz, "Exporterade %d QSO till Cabrillo 3.0 (%s)!",
					 exported, get_path_basename(chosen_path));
			}
			return;
		} else if (ch == '\t' || ch == KEY_DOWN) {
			active = (active + 1) % CAB_FIELD_COUNT;
			cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
		} else if (ch == KEY_BTAB || ch == KEY_UP) {
			active = (active + CAB_FIELD_COUNT - 1) % CAB_FIELD_COUNT;
			cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
		} else if (active >= CAB_CAT_OP && active <= CAB_CAT_TX &&
			   (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ' || ch == '\n' || ch == '\r' || ch == KEY_ENTER)) {
			const char * const *opts = NULL;
			int opt_cnt = 0;
			size_t dst_sz = 32;
			char *dst = r_ptrs[active - CAB_CAT_OP];
			switch (active) {
			case CAB_CAT_OP:   opts = CAT_OP_OPTS;   opt_cnt = 3; dst_sz = sizeof(meta.cat_operator); break;
			case CAB_CAT_BAND: opts = CAT_BAND_OPTS; opt_cnt = 9; dst_sz = sizeof(meta.cat_band); break;
			case CAB_CAT_PWR:  opts = CAT_PWR_OPTS;  opt_cnt = 3; dst_sz = sizeof(meta.cat_power); break;
			case CAB_CAT_MODE: opts = CAT_MODE_OPTS; opt_cnt = 6; dst_sz = sizeof(meta.cat_mode); break;
			case CAB_CAT_ASS:  opts = CAT_ASS_OPTS;  opt_cnt = 2; dst_sz = sizeof(meta.cat_assisted); break;
			case CAB_CAT_ST:   opts = CAT_ST_OPTS;   opt_cnt = 3; dst_sz = sizeof(meta.cat_station); break;
			case CAB_CAT_TX:   opts = CAT_TX_OPTS;   opt_cnt = 3; dst_sz = sizeof(meta.cat_transmitter); break;
			default: break;
			}
			if (opts && opt_cnt > 0) {
				int cur = 0;
				for (int k = 0; k < opt_cnt; ++k) {
					if (strcasecmp(dst, opts[k]) == 0) { cur = k; break; }
				}
				cur = (ch == KEY_LEFT) ? (cur + opt_cnt - 1) % opt_cnt : (cur + 1) % opt_cnt;
				copy_str(dst, dst_sz, opts[cur]);
			}
		} else if (active < 10) {
			char *buf = l_ptrs[active];
			size_t max_len = l_maxs[active];
			if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				active = (active + 1) % CAB_FIELD_COUNT;
				cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
			} else if (ch == KEY_LEFT) {
				if (cursor_pos > 0) cursor_pos--;
			} else if (ch == KEY_RIGHT) {
				int tot = utf8_display_width(buf);
				if (cursor_pos < tot) cursor_pos++;
			} else if (ch == KEY_HOME) {
				cursor_pos = 0;
			} else if (ch == KEY_END) {
				cursor_pos = utf8_display_width(buf);
			} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(buf, &cursor_pos);
			} else if (ch == KEY_DC) {
				buf[0] = '\0';
				cursor_pos = 0;
			} else if (input_res == OK && wch >= 32 && wch != 127) {
				if (active == CAB_CONTEST || active == CAB_CALLSIGN ||
				    active == CAB_GRID || active == CAB_CLUB ||
				    active == CAB_OPERATORS) {
					wch = towupper(wch);
				}
				char u8[8];
				size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(buf, max_len, &cursor_pos, u8, u8_len);
			}
		}
	}
}

/**
 * @brief Byter aktiv SQLite3-databas, laddar om QSO-listan och nollställer markör-/redigeringstillstånd.
 * @return 0 vid framgång, -1 vid fel (återöppnar tidigare databas).
 */
int switch_station_database(StationSettings *st, QSO *qso, int *editing_index,
			    QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
			    const char *new_db_name, char *status_msg, size_t status_sz)
{
	if (st == NULL) return -1;

	char norm_name[128];
	normalize_db_name(new_db_name, norm_name, sizeof(norm_name));

	char new_path[PATH_MAX];
	resolve_db_path(norm_name, new_path, sizeof(new_path));

	char old_path[PATH_MAX];
	copy_str(old_path, sizeof(old_path), LOG_FILE);

	ensure_app_data_dir();
	db_close();
	if (db_open(new_path) != 0) {
		if (old_path[0] != '\0') {
			db_open(old_path);
		}
		if (status_msg && status_sz > 0) {
			snprintf(status_msg, status_sz, "Kunde inte öppna databasen '%s'.", norm_name);
		}
		return -1;
	}

	copy_str(g_log_filename, sizeof(g_log_filename), new_path);
	copy_str(st->db_name, sizeof(st->db_name), norm_name);

	if (log_list != NULL) {
		log_list->count = 0;
		db_load_all_qsos(log_list);
		update_all_missing_qrbs(st, log_list);
	}
	invalidate_log_stats_cache();
	if (editing_index) *editing_index = -1;
	if (selected_log_pos) *selected_log_pos = 0;
	if (log_scroll_offset) *log_scroll_offset = 0;
	if (qso) qso->id = 0;

	if (status_msg && status_sz > 0) {
		snprintf(status_msg, status_sz, "Bytte databas till %s (%zu QSO).",
			 st->db_name, log_list ? log_list->count : 0);
	}
	return 0;
}

static const char *zone_source_label(ZoneGuessSource src)
{
	switch (src) {
	case ZONE_SRC_DXCC_CALL:        return "signal";
	case ZONE_SRC_DXCC_LOCATOR:     return "signal + lokator";
	case ZONE_SRC_PORTABLE_LOCATOR: return "lokator (portabel utomlands)";
	case ZONE_SRC_LOCATOR_ONLY:     return "lokator";
	default:                        return "offline-data";
	}
}

static int autofill_station_zones_masked(StationSettings *st,
					 int allow_cq, int allow_itu,
					 int *auto_cq, int *auto_itu,
					 int clear_if_unknown,
					 char *status_out, size_t status_sz)
{
	if (st == NULL) return 0;

	char cq_trimmed[sizeof(st->cq_zone)];
	char itu_trimmed[sizeof(st->itu_zone)];
	copy_str(cq_trimmed, sizeof(cq_trimmed), st->cq_zone);
	copy_str(itu_trimmed, sizeof(itu_trimmed), st->itu_zone);
	trim_str(cq_trimmed);
	trim_str(itu_trimmed);

	int cq_empty = (cq_trimmed[0] == '\0');
	int itu_empty = (itu_trimmed[0] == '\0');
	int can_fill_cq = allow_cq && (cq_empty || (auto_cq != NULL && *auto_cq));
	int can_fill_itu = allow_itu && (itu_empty || (auto_itu != NULL && *auto_itu));

	if (!can_fill_cq && !can_fill_itu) return 0;

	ZoneGuessResult guess;
	int ok = guess_cq_itu_zones(st->call, st->gridsquare, &guess);
	int changed = 0;

	if (!ok) {
		if (clear_if_unknown) {
			if (!cq_empty && allow_cq && auto_cq && *auto_cq) {
				st->cq_zone[0] = '\0';
				*auto_cq = 0;
				changed = 1;
			}
			if (!itu_empty && allow_itu && auto_itu && *auto_itu) {
				st->itu_zone[0] = '\0';
				*auto_itu = 0;
				changed = 1;
			}
			if (changed && status_out && status_sz > 0) {
				copy_str(status_out, status_sz,
					 "Rensade auto-ifylld zon (signal/lokator saknar zonträff).");
			}
		}
		return changed;
	}

	char cq_str[8], itu_str[8];
	snprintf(cq_str, sizeof(cq_str), "%d", guess.cq_zone);
	snprintf(itu_str, sizeof(itu_str), "%d", guess.itu_zone);

	int updated_cq = 0, updated_itu = 0;
	if (can_fill_cq) {
		if (strcmp(cq_trimmed, cq_str) != 0) {
			copy_str(st->cq_zone, sizeof(st->cq_zone), cq_str);
			changed = 1;
			updated_cq = 1;
		}
		if (auto_cq) *auto_cq = 1;
	}
	if (can_fill_itu) {
		if (strcmp(itu_trimmed, itu_str) != 0) {
			copy_str(st->itu_zone, sizeof(st->itu_zone), itu_str);
			changed = 1;
			updated_itu = 1;
		}
		if (auto_itu) *auto_itu = 1;
	}

	if (changed && status_out && status_sz > 0) {
		const char *src_txt = zone_source_label(guess.source);
		char ctry_sfx[80] = "";
		if (guess.country[0] != '\0') {
			snprintf(ctry_sfx, sizeof(ctry_sfx), " (%s)", guess.country);
		}
		if (updated_cq && updated_itu) {
			snprintf(status_out, status_sz,
				 "Auto-ifyllde CQ %s / ITU %s från %s%s.",
				 cq_str, itu_str, src_txt, ctry_sfx);
		} else if (updated_cq) {
			snprintf(status_out, status_sz,
				 "Auto-ifyllde CQ %s från %s%s.",
				 cq_str, src_txt, ctry_sfx);
		} else if (updated_itu) {
			snprintf(status_out, status_sz,
				 "Auto-ifyllde ITU %s från %s%s.",
				 itu_str, src_txt, ctry_sfx);
		}
	}

	return changed;
}

int autofill_station_zones(StationSettings *st, int *auto_cq, int *auto_itu,
			   int clear_if_unknown,
			   char *status_out, size_t status_sz)
{
	return autofill_station_zones_masked(st, 1, 1, auto_cq, auto_itu,
					     clear_if_unknown,
					     status_out, status_sz);
}

/**
 * @brief Sparar ändrade stationsinställningar till station.conf och applicerar databas-, tema-, mus- och CAT-ändringar.
 */
static int save_and_apply_settings(StationSettings *st, StationSettings *edit,
				    const char *orig_db_name,
				    QSO *qso, int *editing_index,
				    QSOList *log_list, int *selected_log_pos,
				    int *log_scroll_offset,
				    char *status_msg, size_t status_sz)
{
	trim_str(edit->call);
	to_upper_str(edit->call);
	if (edit->operator_call[0] != '\0' &&
	    ((st->call[0] != '\0' && strcasecmp(edit->operator_call, st->call) == 0) ||
	     (edit->call[0] != '\0' && strcasecmp(edit->operator_call, edit->call) == 0))) {
		edit->operator_call[0] = '\0';
	}
	to_upper_str(edit->gridsquare);
	to_upper_str(edit->state);
	trim_str(edit->club);
	to_upper_str(edit->club);
	trim_str(edit->cq_zone);
	trim_str(edit->itu_zone);
	trim_str(edit->district);
	trim_str(edit->email);
	normalize_db_name(edit->db_name, edit->db_name, sizeof(edit->db_name));

	int db_changed = (orig_db_name != NULL && strcmp(edit->db_name, orig_db_name) != 0);
	char target_db[128];
	copy_str(target_db, sizeof(target_db), edit->db_name);

	int rig_changed = (memcmp(&st->rig, &edit->rig, sizeof(RigConfig)) != 0);

	/* Behåll föregående db_name i *st tills databasbytet har bekräftats */
	*st = *edit;
	if (db_changed && orig_db_name != NULL) {
		copy_str(st->db_name, sizeof(st->db_name), orig_db_name);
	}
	apply_color_theme(st->theme);
	tui_set_mouse_enabled(st->mouse_enabled);

	if (rig_changed) {
		if (st->rig.enabled && rig_cat_has_hamlib()) {
			rig_cat_start(&st->rig);
		} else {
			rig_cat_stop();
		}
	}

	if (db_changed) {
		int rc = switch_station_database(st, qso, editing_index, log_list,
						 selected_log_pos, log_scroll_offset,
						 target_db, status_msg, status_sz);
		int save_rc = save_station_settings(CONFIG_FILE, st);
		if (rc == 0 && status_msg && status_sz > 0) {
			if (save_rc != 0) {
				copy_str(status_msg, status_sz, "Varning: Bytte databas men kunde inte spara station.conf.");
			} else {
				snprintf(status_msg, status_sz, "Inställningar sparade. Bytte databas till %s (%zu QSO).",
					 st->db_name, log_list ? log_list->count : 0);
			}
		}
		return rc;
	} else {
		if (save_station_settings(CONFIG_FILE, st) != 0) {
			copy_str(status_msg, status_sz, "Fel: Kunde inte spara station.conf!");
		} else {
			copy_str(status_msg, status_sz, "Inställningar sparade.");
		}
		return 0;
	}
}

static void save_and_exit_settings(StationSettings *st, StationSettings *edit,
				   const char *orig_db_name,
				   QSO *qso, int *editing_index,
				   QSOList *log_list, int *selected_log_pos,
				   int *log_scroll_offset,
				   int auto_cq, int auto_itu,
				   const char *zone_notice,
				   char *status_msg, size_t status_sz)
{
	save_and_apply_settings(st, edit, orig_db_name, qso, editing_index,
				log_list, selected_log_pos, log_scroll_offset,
				status_msg, status_sz);
	if (status_msg && status_sz > 0 &&
	    strcmp(status_msg, "Inställningar sparade.") == 0 &&
	    (auto_cq || auto_itu) &&
	    zone_notice && zone_notice[0] != '\0' &&
	    (st->cq_zone[0] != '\0' || st->itu_zone[0] != '\0')) {
		snprintf(status_msg, status_sz, "Inställningar sparade. %s", zone_notice);
	}
}

/**
 * @brief Hanterar inställningsdialogen (F12) där användaren kan redigera min stations signal, namn, QTH,
 * lokator, tidszon, färgschema, databas, autofyll samt utföra import (F5), export (F6) och loggtömning.
 * @param st Stationsinställningar.
 * @param qso Aktuellt QSO i huvudfönstret.
 * @param editing_index Index för redigerat QSO (-1 vid nytt).
 * @param log_list Logglistan.
 * @param selected_log_pos Pekare till vald rad i loggen.
 * @param log_scroll_offset Pekare till loggens rullningsposition.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbuffert.
 */
/**
 * @brief Konfigurationsmodal för Multi-op LAN-synk (P2P-mesh över UDP/TCP).
 * @return 1 om användaren sparade ändringar, 0 vid avbryt.
 */
static int run_net_sync_settings_modal(StationSettings *edit, char *status_msg, size_t status_sz)
{
	if (!edit) return 0;
	NetSyncConfig tmp = edit->net_sync;
	if (tmp.port <= 0) tmp.port = NET_SYNC_DEFAULT_PORT;
	char udp_port_str[16];
	char tcp_port_str[16];
	snprintf(udp_port_str, sizeof(udp_port_str), "%d", tmp.port);
	snprintf(tcp_port_str, sizeof(tcp_port_str), "%d", tmp.tcp_port > 0 ? tmp.tcp_port : (tmp.port + 1));

	int active = 0; /* 0=På/Av, 1=Prio, 2=UDP-port, 3=TCP-port, 4=NIC/Bind-IP, 5=Peers, 6=PIN */
	const int NUM_F = 7;

	while (1) {
		int win_w = 84;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 46) win_w = 46;
		int win_h = 16;
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, "Tävlingsinställningar – Multi-op LAN-synk", 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		const char *labels[7] = {
			"LAN-synk:",
			"Koordinator:",
			"UDP-port:",
			"TCP-port:",
			"NIC / Bind-IP:",
			"Manuella peers:",
			"Delad PIN:"
		};
		int fcol = left_x + 18;
		int fw = win_w - 21;
		if (fw < 12) fw = 12;

		for (int i = 0; i < NUM_F; ++i) {
			int y = top_y + 2 + i;
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(y, left_x + 2, "%-15s", labels[i]);
			attroff(COLOR_PAIR(CP_LABEL));

			int is_a = (i == active);
			attron(COLOR_PAIR(is_a ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE) | (is_a ? A_BOLD : 0));
			mvhline(y, fcol, ' ', fw);
			if (i == 0) {
				mvprintw(y, fcol, "< %s >", tmp.enabled ? "På (P2P-mesh)" : "Av");
			} else if (i == 1) {
				mvprintw(y, fcol, "< %s >", tmp.prio ? "Föredragen (prio 1)" : "Normal (prio 0)");
			} else if (i == 2) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, udp_port_str);
			} else if (i == 3) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tcp_port_str);
			} else if (i == 4) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tmp.bind_addr);
			} else if (i == 5) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tmp.peers);
			} else if (i == 6) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tmp.pin);
			}
			attroff(COLOR_PAIR(is_a ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE) | (is_a ? A_BOLD : 0));
		}

		{
			char hline_buf[256];
			int inner_w = win_w - 4;
			attron(COLOR_PAIR(CP_LABEL));
			utf8_pad_or_clip(hline_buf, sizeof(hline_buf),
					 "NIC/IP: t.ex. eth0, 192.168.1.10 eller tomt för alla gränssnitt",
					 inner_w, 0);
			mvprintw(top_y + 10, left_x + 2, "%s", hline_buf);
			char p_hint[128];
			snprintf(p_hint, sizeof(p_hint),
				 "Peers: host:port (tomt=auto UDP) | Protokoll v%d", NET_SYNC_PROTO_VERSION);
			utf8_pad_or_clip(hline_buf, sizeof(hline_buf), p_hint, inner_w, 0);
			mvprintw(top_y + 11, left_x + 2, "%s", hline_buf);
			attroff(COLOR_PAIR(CP_LABEL));

			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			utf8_pad_or_clip(hline_buf, sizeof(hline_buf),
					 "För att synk ska fungera måste PIN vara samma på alla datorer samt DATABASNAMNET",
					 inner_w, 0);
			mvprintw(top_y + 12, left_x + 2, "%s", hline_buf);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(top_y + win_h - 2, left_x + 2, "Enter=Spara   Space/Pilar=Växla   Esc=Avbryt");
			attroff(COLOR_PAIR(CP_LABEL));
		}

		curs_set((active >= 2) ? 1 : 0);
		if (active >= 2) {
			const char *cur_s = (active == 2) ? udp_port_str :
					    (active == 3) ? tcp_port_str :
					    (active == 4) ? tmp.bind_addr :
					    (active == 5) ? tmp.peers : tmp.pin;
			int cx = fcol + utf8_display_width(cur_s);
			if (cx > fcol + fw - 1) cx = fcol + fw - 1;
			move(top_y + 2 + active, cx);
		}
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(200, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (wch == 27) return 0;
		if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return 0;
		}
		if (wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			int up = atoi(udp_port_str);
			int tp = atoi(tcp_port_str);
			tmp.port = (up > 0 && up < 65535) ? up : NET_SYNC_DEFAULT_PORT;
			tmp.tcp_port = (tp > 0 && tp <= 65535) ? tp : 0;
			trim_str(tmp.bind_addr);
			trim_str(tmp.peers);
			trim_str(tmp.pin);
			edit->net_sync = tmp;
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, "Multi-op LAN-synk: %s (UDP %d / TCP %d%s%s).",
					 tmp.enabled ? "PÅ" : "AV", tmp.port,
					 tmp.tcp_port > 0 ? tmp.tcp_port : (tmp.port + 1),
					 tmp.bind_addr[0] ? ", bind " : "",
					 tmp.bind_addr);
			}
			return 1;
		}
		if ((rc == KEY_CODE_YES && wch == KEY_DOWN) || wch == '\t') {
			active = (active + 1) % NUM_F;
		} else if ((rc == KEY_CODE_YES && wch == KEY_UP) || (rc == KEY_CODE_YES && wch == KEY_BTAB)) {
			active = (active + NUM_F - 1) % NUM_F;
		} else if (active == 0 && (wch == ' ' || (rc == KEY_CODE_YES && (wch == KEY_LEFT || wch == KEY_RIGHT)))) {
			tmp.enabled = !tmp.enabled;
		} else if (active == 1 && (wch == ' ' || (rc == KEY_CODE_YES && (wch == KEY_LEFT || wch == KEY_RIGHT)))) {
			tmp.prio = !tmp.prio;
		} else if (active >= 2) {
			char *dst = (active == 2) ? udp_port_str :
				    (active == 3) ? tcp_port_str :
				    (active == 4) ? tmp.bind_addr :
				    (active == 5) ? tmp.peers : tmp.pin;
			size_t dsz = (active == 2) ? sizeof(udp_port_str) :
				     (active == 3) ? sizeof(tcp_port_str) :
				     (active == 4) ? sizeof(tmp.bind_addr) :
				     (active == 5) ? sizeof(tmp.peers) : sizeof(tmp.pin);
			size_t len = strlen(dst);
			if ((rc == KEY_CODE_YES && wch == KEY_BACKSPACE) || wch == 127 || wch == '\b') {
				if (len > 0) dst[len - 1] = '\0';
			} else if (rc == OK && wch >= 32 && wch < 127) {
				if ((active == 2 || active == 3) && !isdigit((int)wch)) continue;
				if (len + 1 < dsz) {
					dst[len] = (char)wch;
					dst[len + 1] = '\0';
				}
			}
		}
	}
}

void run_settings_modal(StationSettings *st, QSO *qso, int *editing_index,
			QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
			char *status_msg, size_t status_sz)
{
	StationSettings edit = *st;
	trim_str(edit.club);
	to_upper_str(edit.club);
	normalize_db_name(edit.db_name, edit.db_name, sizeof(edit.db_name));
	char orig_db_name[128];
	copy_str(orig_db_name, sizeof(orig_db_name), edit.db_name);

	int had_qrz_creds = (st->qrz_username[0] != '\0' && st->qrz_password[0] != '\0');
	int user_changed_qrz_log = 0;
	int auto_cq = 0;
	int auto_itu = 0;
	int user_cleared_cq = 0;
	int user_cleared_itu = 0;
	char zone_notice[192] = "";
	int active = SET_FLD_CALL;
	int cursor_pos = utf8_display_width(edit.call);

	if (autofill_station_zones_masked(&edit, 1, 1, &auto_cq, &auto_itu, 0,
					  zone_notice, sizeof(zone_notice))) {
		copy_str(status_msg, status_sz, zone_notice);
	}

	while (1) {
		if (tui_quit_requested()) {
			return;
		}
		int cur_y = 3, cur_x = 20;
		draw_settings_dialog_view(&edit, active, cursor_pos, log_list, status_msg, &cur_y, &cur_x);
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == KEY_F(10) || ch == 17) {
			save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
					       log_list, selected_log_pos, log_scroll_offset,
					       auto_cq, auto_itu, zone_notice,
					       status_msg, status_sz);
			tui_request_quit();
			return;
		}
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
				if (fk != ERR && (mev.bstate & (BUTTON1_CLICKED | BUTTON1_PRESSED))) {
					ch = fk;
				} else if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					int clicked_fld = -1;
					for (int i = 0; i < STATION_FIELD_COUNT; ++i) {
						if (s_settings_hit[i].y1 >= 0 &&
						    mev.y >= s_settings_hit[i].y1 && mev.y <= s_settings_hit[i].y2 &&
						    mev.x >= s_settings_hit[i].x1 && mev.x <= s_settings_hit[i].x2) {
							clicked_fld = i;
							break;
						}
					}
					if (clicked_fld >= 0) {
						active = clicked_fld;
						cursor_pos = settings_field_cursor_end(&edit, active);
						if (!is_settings_text_field(clicked_fld)) {
							ch = '\n';
						} else {
							continue;
						}
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == ERR) {
			continue;
		} else if (ch == KEY_F(12)) {
			save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
					       log_list, selected_log_pos, log_scroll_offset,
					       auto_cq, auto_itu, zone_notice,
					       status_msg, status_sz);
			(void)tui_consume_settings_request();
			return;
		} else if (ch == 27) {
			/* Esc avbryter utan att spara osparade ändringar i edit */
			apply_color_theme(st->theme);
			if (status_msg && status_sz > 0) {
				copy_str(status_msg, status_sz, "Inställningar stängda utan att spara.");
			}
			(void)tui_consume_settings_request();
			return;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(&edit, 5);
			(void)tui_consume_settings_request();
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_DB_PICK && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int pick = run_db_picker_dropdown(&edit, log_list, status_msg);
			if (pick == 2) {
				active = SET_FLD_DB_NAME;
				edit.db_name[0] = '\0';
				cursor_pos = 0;
			} else if (pick == 1) {
				save_and_apply_settings(st, &edit, orig_db_name, qso, editing_index,
							log_list, selected_log_pos, log_scroll_offset,
							status_msg, status_sz);
				copy_str(orig_db_name, sizeof(orig_db_name), st->db_name);
				edit = *st;
			}
			continue;
		} else if (active == SET_FLD_DB_BACKUP && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (db_is_open() && db_backup_rotate(LOG_FILE) == 0) {
				snprintf(status_msg, status_sz, "Backup skapad: %s.1 (sparar .1-.5).",
					 get_path_basename(LOG_FILE));
			} else {
				copy_str(status_msg, status_sz, "Kunde inte skapa databasbackup.");
			}
			continue;
		} else if (active == SET_FLD_CONTEST_MODE && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (run_contest_setup_modal(st, &edit, orig_db_name, qso, editing_index,
						    log_list, selected_log_pos, log_scroll_offset,
						    status_msg, status_sz)) {
				edit = *st;
				break;
			}
			continue;
		} else if (active == SET_FLD_CUSTOM_THEME && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int changed = run_color_theme_editor(&edit);
			if (changed) {
				edit.theme = THEME_CUSTOM;
				set_custom_theme(&edit.custom_theme);
				apply_color_theme(THEME_CUSTOM);
				save_and_apply_settings(st, &edit, orig_db_name, qso, editing_index,
							log_list, selected_log_pos, log_scroll_offset,
							status_msg, status_sz);
				copy_str(orig_db_name, sizeof(orig_db_name), st->db_name);
				copy_str(status_msg, status_sz, "Egen färgprofil sparad och aktiverad!");
			} else {
				apply_color_theme(edit.theme);
			}
			continue;
		} else if (active == SET_FLD_IMPORT_ADIF && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			char chosen_path[PATH_MAX] = {0};
			int chosen = run_file_dialog("Välj ADIF-fil att importera", ".", ".adi;.adif", chosen_path, sizeof(chosen_path), 0, NULL);
			if (chosen && chosen_path[0] != '\0') {
				QSO orig_edited;
				int had_edit = 0;
				if (editing_index && *editing_index >= 0 && log_list && (size_t)*editing_index < log_list->count) {
					orig_edited = log_list->items[*editing_index];
					had_edit = 1;
				}
				int added = import_qsos_from_adif(chosen_path, log_list, &edit);
				if (added < 0) {
					snprintf(status_msg, status_sz, "Kunde inte läsa filen: %s", get_path_basename(chosen_path));
				} else if (added == 0) {
					snprintf(status_msg, status_sz, "Import klar: Inga nya QSO hittades i %s.", get_path_basename(chosen_path));
				} else {
					snprintf(status_msg, status_sz, "Importerade %d QSO från %s!", added, get_path_basename(chosen_path));
					restore_editing_index_after_import(log_list, qso, editing_index, had_edit, &orig_edited);
					if (selected_log_pos && log_list && log_list->count > 0) {
						*selected_log_pos = (int)log_list->count - 1;
					}
				}
			} else {
				copy_str(status_msg, status_sz, "ADIF-import avbröts.");
			}
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_EXPORT_ADIF && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			run_export_dialog(&edit, qso, editing_index, log_list, 0, status_msg, status_sz);
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_EXPORT_CSV && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			run_export_dialog(&edit, qso, editing_index, log_list, 1, status_msg, status_sz);
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_EXPORT_CABRILLO && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			run_cabrillo_export_modal(&edit, log_list, status_msg, status_sz);
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_QRZ_SYNC_UP && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			sync_unhandled_qsos_to_qrz(log_list, &edit, status_msg, status_sz);
			if (qso && editing_index && *editing_index >= 0 && log_list && (size_t)*editing_index < log_list->count) {
				qso->handled = log_list->items[*editing_index].handled;
			}
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_QRZ_SYNC_DOWN && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (edit.qrz_api_key[0] == '\0') {
				copy_str(status_msg, status_sz, "QRZ API-nyckel saknas i inställningar.");
				apply_color_theme(edit.theme);
				continue;
			}

			draw_progress_modal("QRZ.COM Synk", "Hämtar loggbok från QRZ.COM...");

			QSO orig_edited;
			int had_edit = 0;
			if (editing_index && *editing_index >= 0 && log_list && (size_t)*editing_index < log_list->count) {
				orig_edited = log_list->items[*editing_index];
				had_edit = 1;
			}

			char err_buf[256] = "";
			char *adif_data = NULL;
			size_t adif_sz = 0;
			int fetch_ok = qrz_logbook_fetch(edit.qrz_api_key, &adif_data, &adif_sz, err_buf, sizeof(err_buf));
			if (!fetch_ok) {
				snprintf(status_msg, status_sz, "QRZ-synk misslyckades: %s", err_buf[0] ? err_buf : "Okänt fel");
			} else {
				int added = import_qsos_from_memory(adif_data ? adif_data : "", adif_sz, log_list, &edit, 1, "Synkar från QRZ.COM");
				if (added < 0) {
					copy_str(status_msg, status_sz, "Kunde inte tolka data från QRZ.COM.");
				} else if (added == 0) {
					copy_str(status_msg, status_sz, "Synk klar: Inga nya QSO hittades på QRZ.COM.");
				} else {
					snprintf(status_msg, status_sz, "Synkroniserade %d nya QSO från QRZ.COM!", added);
					restore_editing_index_after_import(log_list, qso, editing_index, had_edit, &orig_edited);
					if (selected_log_pos && log_list && log_list->count > 0) {
						*selected_log_pos = (int)log_list->count - 1;
					}
				}
			}
			if (adif_data) free(adif_data);
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_RIG_CAT && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (!rig_cat_has_hamlib()) {
				copy_str(status_msg, status_sz,
					 "Hamlib saknas på systemet (installera libhamlib4t64 / hamlib).");
			} else {
				StationSettings rig_st = *st;
				rig_st.rig = edit.rig;
				if (run_rig_settings_editor(&rig_st, status_msg, status_sz)) {
					st->rig = rig_st.rig;
					edit.rig = rig_st.rig;
				}
			}
			(void)tui_consume_settings_request();
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_NET_SYNC && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (run_net_sync_settings_modal(&edit, status_msg, status_sz)) {
				st->net_sync = edit.net_sync;
				save_station_settings(CONFIG_FILE, st);
			}
			apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_THEME && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int ret = run_theme_dropdown(&edit, log_list, status_msg);
			if (ret == 4) {
				save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
						       log_list, selected_log_pos, log_scroll_offset,
						       auto_cq, auto_itu, zone_notice,
						       status_msg, status_sz);
				return;
			} else if (ret > 0) {
				save_and_apply_settings(st, &edit, orig_db_name, qso, editing_index,
							log_list, selected_log_pos, log_scroll_offset,
							status_msg, status_sz);
				copy_str(orig_db_name, sizeof(orig_db_name), st->db_name);
				if (ret == 2) {
					active = (active + 1) % STATION_FIELD_COUNT;
				} else if (ret == 3) {
					active = (active + STATION_FIELD_COUNT - 1) % STATION_FIELD_COUNT;
				}
			}
			continue;
		} else if (active == SET_FLD_CLEAR_LOG && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int confirm = 0;
			while (1) {
				int box_h = 7, box_w = 46;
				int by = (LINES - box_h) / 2;
				int bx = (COLS - box_w) / 2;
				attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
				for (int r = 0; r < box_h; ++r) {
					mvhline(by + r, bx, ' ', box_w);
				}
				mvprintw(by + 1, bx + 2, "VARNING: Tömma hela loggboken?");
				mvprintw(by + 2, bx + 2, "Alla QSO kommer att raderas permanent!");
				attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

				attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				mvprintw(by + 4, bx + 4, "[J] Ja, radera allt    [N/Esc] Avbryt");
				attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				refresh();

				wint_t cwch = 0;
				int cres = tui_poll_get_wch(-1, &cwch);
				int cch = (cres == ERR) ? ERR : ((cres == KEY_CODE_YES || cwch < 256) ? (int)cwch : -2);
				if (cch == KEY_MOUSE) {
					MEVENT mev;
					(void)getmouse(&mev);
					continue;
				}
				if (cch == 'j' || cch == 'J') {
					confirm = 1;
					break;
				} else if (cch == 'n' || cch == 'N' || cch == 27 || cch == KEY_F(12)) {
					confirm = 0;
					break;
				}
			}
			if (confirm) {
				if (clear_log_book(log_list, st) == 0) {
					if (qso) qso->id = 0;
					if (editing_index) *editing_index = -1;
					if (selected_log_pos) *selected_log_pos = 0;
					if (log_scroll_offset) *log_scroll_offset = 0;
					copy_str(status_msg, status_sz, "Loggboken har tömts!");
				} else {
					copy_str(status_msg, status_sz, "Fel: Kunde inte tömma loggboken!");
				}
				apply_color_theme(st->theme);
				tui_set_mouse_enabled(st->mouse_enabled);
				return;
			} else {
				apply_color_theme(edit.theme);
				tui_set_mouse_enabled(st->mouse_enabled);
			}
			continue;
		} else if (is_settings_toggle_field(active) &&
			   (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ' || ch == '\n' || ch == '\r' || ch == KEY_ENTER)) {
			if (active == SET_FLD_QRZ_MODE) {
				edit.qrz_enabled = (ch == KEY_LEFT) ? (edit.qrz_enabled + 2) % 3 : (edit.qrz_enabled + 1) % 3;
			} else if (active == SET_FLD_QRZ_LOG) {
				user_changed_qrz_log = 1;
				edit.qrz_log_enabled = (ch == KEY_LEFT) ? (edit.qrz_log_enabled + 2) % 3 : (edit.qrz_log_enabled + 1) % 3;
			} else if (active == SET_FLD_AUTO_RST) {
				edit.auto_rst_59 = !edit.auto_rst_59;
			} else if (active == SET_FLD_FILTER_LOG) {
				edit.filter_log = !edit.filter_log;
			} else if (active == SET_FLD_SHOW_STATS) {
				edit.show_stats = !edit.show_stats;
			} else if (active == SET_FLD_SHOW_SW) {
				edit.show_space_weather = !edit.show_space_weather;
			} else if (active == SET_FLD_SHOW_SMETER) {
				int sm = (edit.show_smeter >= 0 && edit.show_smeter <= 3) ? edit.show_smeter : SMETER_MODE_DX;
				edit.show_smeter = (ch == KEY_LEFT) ? (sm + 3) % 4 : (sm + 1) % 4;
			} else if (active == SET_FLD_MOUSE) {
				edit.mouse_enabled = !edit.mouse_enabled;
			}
			save_and_apply_settings(st, &edit, orig_db_name, qso, editing_index,
						log_list, selected_log_pos, log_scroll_offset,
						status_msg, status_sz);
			copy_str(orig_db_name, sizeof(orig_db_name), st->db_name);
			continue;
		} else if (ch == 19 || (is_settings_text_field(active) && (ch == '\n' || ch == '\r' || ch == KEY_ENTER))) {
			save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
					       log_list, selected_log_pos, log_scroll_offset,
					       auto_cq, auto_itu, zone_notice,
					       status_msg, status_sz);
			return;
		} else if (ch == '\t' || ch == KEY_DOWN) {
			active = (active + 1) % STATION_FIELD_COUNT;
			cursor_pos = settings_field_cursor_end(&edit, active);
		} else if (ch == KEY_BTAB || ch == KEY_UP) {
			active = (active + STATION_FIELD_COUNT - 1) % STATION_FIELD_COUNT;
			cursor_pos = settings_field_cursor_end(&edit, active);
		} else if (!is_settings_text_field(active) && !is_settings_toggle_field(active) &&
			   COLS >= 92 && (ch == KEY_LEFT || ch == KEY_RIGHT)) {
			/* Snabbhopp mellan vänster och höger kolumn på åtgärdsrader */
			if (active < SET_LEFT_COL_COUNT && ch == KEY_RIGHT) {
				int target = SET_LEFT_COL_COUNT + active;
				if (target >= STATION_FIELD_COUNT) target = STATION_FIELD_COUNT - 1;
				active = target;
			} else if (active >= SET_LEFT_COL_COUNT && ch == KEY_LEFT) {
				int target = active - SET_LEFT_COL_COUNT;
				if (target >= SET_LEFT_COL_COUNT) target = SET_LEFT_COL_COUNT - 1;
				active = target;
			}
			cursor_pos = settings_field_cursor_end(&edit, active);
		} else if (is_settings_text_field(active)) {
			char *buf = (active == SET_FLD_CALL) ? edit.call :
				    (active == SET_FLD_NAME) ? edit.name :
				    (active == SET_FLD_QTH) ? edit.qth :
				    (active == SET_FLD_GRID) ? edit.gridsquare :
				    (active == SET_FLD_TIMEZONE) ? edit.timezone :
				    (active == SET_FLD_CQ_ZONE) ? edit.cq_zone :
				    (active == SET_FLD_ITU_ZONE) ? edit.itu_zone :
				    (active == SET_FLD_STATE) ? edit.state :
				    (active == SET_FLD_DISTRICT) ? edit.district :
				    (active == SET_FLD_COUNTY) ? edit.county :
				    (active == SET_FLD_CLUB) ? edit.club :
				    (active == SET_FLD_EMAIL) ? edit.email :
				    (active == SET_FLD_QRZ_USER) ? edit.qrz_username :
				    (active == SET_FLD_QRZ_PASS) ? edit.qrz_password :
				    (active == SET_FLD_QRZ_API) ? edit.qrz_api_key : edit.db_name;
			size_t max_len = (active == SET_FLD_CALL) ? sizeof(edit.call) :
					 (active == SET_FLD_NAME) ? sizeof(edit.name) :
					 (active == SET_FLD_QTH) ? sizeof(edit.qth) :
					 (active == SET_FLD_GRID) ? sizeof(edit.gridsquare) :
					 (active == SET_FLD_TIMEZONE) ? sizeof(edit.timezone) :
					 (active == SET_FLD_CQ_ZONE) ? sizeof(edit.cq_zone) :
					 (active == SET_FLD_ITU_ZONE) ? sizeof(edit.itu_zone) :
					 (active == SET_FLD_STATE) ? sizeof(edit.state) :
					 (active == SET_FLD_DISTRICT) ? sizeof(edit.district) :
					 (active == SET_FLD_COUNTY) ? sizeof(edit.county) :
					 (active == SET_FLD_CLUB) ? sizeof(edit.club) :
					 (active == SET_FLD_EMAIL) ? sizeof(edit.email) :
					 (active == SET_FLD_QRZ_API) ? sizeof(edit.qrz_api_key) :
					 (active == SET_FLD_DB_NAME) ? sizeof(edit.db_name) : 33;

			int text_modified = 0;
			if (ch == KEY_LEFT) {
				if (cursor_pos > 0) cursor_pos--;
			} else if (ch == KEY_RIGHT) {
				int total_c = utf8_display_width(buf);
				if (cursor_pos < total_c) cursor_pos++;
			} else if (ch == KEY_HOME) {
				cursor_pos = 0;
			} else if (ch == KEY_END) {
				cursor_pos = utf8_display_width(buf);
			} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(buf, &cursor_pos);
				text_modified = 1;
			} else if (ch == KEY_DC) {
				buf[0] = '\0';
				cursor_pos = 0;
				text_modified = 1;
			} else if (input_res == OK && wch >= 32 && wch != 127) {
				if ((active == SET_FLD_QRZ_USER || active == SET_FLD_QRZ_PASS) && strlen(buf) >= 32) {
					continue;
				}
				if ((active == SET_FLD_CQ_ZONE || active == SET_FLD_ITU_ZONE) &&
				    (wch < '0' || wch > '9' || strlen(buf) >= 2)) {
					continue;
				}
				if (active == SET_FLD_DB_NAME && (wch == '/' || wch == '\\')) {
					continue;
				}
				if (active == SET_FLD_CALL || active == SET_FLD_GRID ||
				    active == SET_FLD_STATE || active == SET_FLD_CLUB) {
					wch = towupper(wch);
				}
				char u8[8];
				size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(buf, max_len, &cursor_pos, u8, u8_len);
				text_modified = 1;
				if ((active == SET_FLD_QRZ_USER || active == SET_FLD_QRZ_PASS) &&
				    !had_qrz_creds && !user_changed_qrz_log &&
				    edit.qrz_username[0] != '\0' && edit.qrz_password[0] != '\0' &&
				    edit.qrz_log_enabled == QRZ_LOG_OFF) {
					edit.qrz_log_enabled = QRZ_LOG_MANUAL;
				}
			}

			if (text_modified) {
				if (active == SET_FLD_CQ_ZONE) {
					auto_cq = 0;
					user_cleared_cq = (edit.cq_zone[0] == '\0');
				} else if (active == SET_FLD_ITU_ZONE) {
					auto_itu = 0;
					user_cleared_itu = (edit.itu_zone[0] == '\0');
				} else if (active == SET_FLD_CALL || active == SET_FLD_GRID) {
					char znote[192] = "";
					if (autofill_station_zones_masked(&edit,
									  !user_cleared_cq,
									  !user_cleared_itu,
									  &auto_cq, &auto_itu, 1,
									  znote, sizeof(znote))) {
						copy_str(zone_notice, sizeof(zone_notice), znote);
						copy_str(status_msg, status_sz, znote);
					}
				}
			}
		}
	}
}
