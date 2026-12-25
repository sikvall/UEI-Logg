/**
 * @file settings_store.c
 * @brief Läsning, sparning, checksumma och roterande backup av station.conf.
 */

#include "settings.h"
#include "net_sync.h"
#include "rig_cat.h"
#include "theme_editor.h"
#include "tui.h"
#include "util.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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
	st->language = I18N_SV;
	st->show_notes = 1;
	st->show_cluster = 0;
	st->show_local_spot = 0;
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
		tui_set_custom_theme(&st->custom_theme);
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
				/* Skydda mot nollställd/korrupt CUSTOM_THEME=0,0,0,... (t.ex. Svart på Svart överallt) */
				int all_same = (ct_tmp.bg_main == ct_tmp.fg_text &&
						ct_tmp.bg_main == ct_tmp.title &&
						ct_tmp.bg_main == ct_tmp.label &&
						ct_tmp.sel_bg  == ct_tmp.sel_fg);
				if (!all_same) {
					st->custom_theme = ct_tmp;
				}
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
		} else if (strcasecmp(key, "LANGUAGE") == 0) {
			I18nLang parsed_lang;
			if (i18n_parse_lang(val, &parsed_lang) == 0) {
				st->language = parsed_lang;
			} else {
				st->language = I18N_SV;
			}
		} else if (strcasecmp(key, "SHOW_NOTES") == 0 || strcasecmp(key, "NOTES") == 0) {
			st->show_notes = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_CLUSTER") == 0 || strcasecmp(key, "CLUSTER") == 0) {
			st->show_cluster = (atoi(val) != 0) ? 1 : 0;
		} else if (strcasecmp(key, "SHOW_LOCAL_SPOT") == 0 || strcasecmp(key, "LOCAL_SPOT") == 0) {
			st->show_local_spot = (atoi(val) != 0) ? 1 : 0;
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
	tui_set_custom_theme(&st->custom_theme);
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

	char tmp_path[PATH_MAX];
	int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", dst_path, (long)getpid());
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

	FILE *out = fdopen(fd, "wb");
	if (out == NULL) {
		close(fd);
		unlink(tmp_path);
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
		unlink(tmp_path);
		return -1;
	}
	if (rename(tmp_path, dst_path) != 0) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(dst_path, 0600);
	return 0;
}

/**
 * @brief Roterar befintliga backupfiler (.1 .. .5) och lägger föregående konfiguration som .1.
 * @param filename Sökväg till konfigurationsfilen (station.conf).
 * @param prev_path Sökväg till den föregående konfigurationen som ska bli .1.
 */
static void rotate_config_backups(const char *filename, const char *prev_path)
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
	if (n1 > 0 && n1 < (int)sizeof(dst_path) && prev_path && prev_path[0] != '\0') {
		(void)copy_config_backup_file(prev_path, dst_path);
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
	fprintf(fp, "LANGUAGE=%s\n", i18n_lang_code(st->language));
	fprintf(fp, "SHOW_NOTES=%d\n", st->show_notes ? 1 : 0);
	fprintf(fp, "SHOW_CLUSTER=%d\n", st->show_cluster ? 1 : 0);
	fprintf(fp, "SHOW_LOCAL_SPOT=%d\n", st->show_local_spot ? 1 : 0);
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
	int checksum_written = 0;
	if (fflush(fp) == 0) {
		rewind(fp);
		if (compute_config_checksum_fp(fp, &checksum, NULL, 0, NULL) == 0) {
			if (fseek(fp, 0, SEEK_END) == 0) {
				if (fprintf(fp, "CHECKSUM=%016llX\n",
					    (unsigned long long)checksum) > 0 &&
				    fflush(fp) == 0) {
					checksum_written = 1;
				}
			}
		}
	}

	int write_err = ferror(fp);
	if (fclose(fp) != 0 || write_err || !checksum_written) {
		unlink(tmp_path);
		return -1;
	}
	if (access(filename, F_OK) == 0) {
		if (config_files_identical(filename, tmp_path)) {
			unlink(tmp_path);
			(void)chmod(filename, 0600);
			return 0;
		}

		char prev_path[PATH_MAX];
		int pn = snprintf(prev_path, sizeof(prev_path), "%s.prev.%ld",
				  filename, (long)getpid());
		if (pn < 0 || pn >= (int)sizeof(prev_path)) {
			unlink(tmp_path);
			return -1;
		}
		if (copy_config_backup_file(filename, prev_path) != 0) {
			unlink(tmp_path);
			return -1;
		}
		if (rename(tmp_path, filename) != 0) {
			unlink(tmp_path);
			unlink(prev_path);
			return -1;
		}
		(void)chmod(filename, 0600);
		rotate_config_backups(filename, prev_path);
		unlink(prev_path);
		return 0;
	}
	if (rename(tmp_path, filename) != 0) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(filename, 0600);
	return 0;
}
