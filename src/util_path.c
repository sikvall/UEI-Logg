/**
 * @file util_path.c
 * @brief Appdatakatalog, sökvägar, DXCC/contest-seedning och filkopiering.
 */

#include "util.h"
#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/**
 * @brief Hämtar användarens hemkatalog via $HOME med fallback till getpwuid_r() och ".".
 */
static const char *resolve_home_dir(void)
{
	static _Thread_local char s_home_buf[PATH_MAX];
	const char *env_home = getenv("HOME");
	if (env_home != NULL && env_home[0] != '\0') {
		copy_str(s_home_buf, sizeof(s_home_buf), env_home);
		return s_home_buf;
	}

	struct passwd pwd;
	struct passwd *res = NULL;
	char pwbuf[4096];
	if (getpwuid_r(getuid(), &pwd, pwbuf, sizeof(pwbuf), &res) == 0 &&
	    res != NULL && res->pw_dir != NULL && res->pw_dir[0] != '\0') {
		copy_str(s_home_buf, sizeof(s_home_buf), res->pw_dir);
		return s_home_buf;
	}
	copy_str(s_home_buf, sizeof(s_home_buf), ".");
	return s_home_buf;
}

/**
 * @brief Skapar en katalog och eventuella saknade föräldrakataloger (motsvarande mkdir -p).
 */
static int mkdir_p(const char *path, mode_t mode)
{
	if (path == NULL || path[0] == '\0') return -1;
	char tmp[PATH_MAX];
	copy_str(tmp, sizeof(tmp), path);
	size_t len = strlen(tmp);
	while (len > 1 && tmp[len - 1] == '/') {
		tmp[--len] = '\0';
	}
	for (char *p = tmp + 1; *p != '\0'; ++p) {
		if (*p == '/') {
			*p = '\0';
			if (mkdir(tmp, mode) != 0 && errno != EEXIST) {
				return -1;
			}
			*p = '/';
		}
	}
	if (mkdir(tmp, mode) != 0 && errno != EEXIST) {
		return -1;
	}
	struct stat st;
	if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
		return -1;
	}
	return 0;
}

/**
 * @brief Returnerar sökvägen till användarens applikationskatalog (~/.ueilogg).
 */
const char *get_app_data_dir(void)
{
	static _Thread_local char s_dir[PATH_MAX];
	char home[PATH_MAX];
	copy_str(home, sizeof(home), resolve_home_dir());
	size_t hlen = strlen(home);
	while (hlen > 1 && home[hlen - 1] == '/') {
		home[--hlen] = '\0';
	}
	if (strcmp(home, "/") == 0) {
		snprintf(s_dir, sizeof(s_dir), "/%s", APP_DATA_DIR_NAME);
	} else {
		snprintf(s_dir, sizeof(s_dir), "%s/%s", home, APP_DATA_DIR_NAME);
	}
	return s_dir;
}

/**
 * @brief Säkerställer att ~/.ueilogg finns och har restriktiva rättigheter (0700).
 */
int ensure_app_data_dir(void)
{
	const char *dir = get_app_data_dir();
	int rc = mkdir_p(dir, 0700);
	chmod(dir, 0700);
	return rc;
}

/**
 * @brief Bygger fullständig sökväg till en fil i ~/.ueilogg/.
 */
void build_app_data_path(const char *filename, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	if (filename == NULL || filename[0] == '\0') {
		copy_str(out, out_sz, get_app_data_dir());
		return;
	}
	snprintf(out, out_sz, "%s/%s", get_app_data_dir(), filename);
}

/**
 * @brief Returnerar standardsökvägen till primär SQLite3-databas (~/.ueilogg/qsolog.sq3).
 */
const char *get_default_log_file_path(void)
{
	static _Thread_local char s_path[PATH_MAX];
	build_app_data_path(DEFAULT_LOG_NAME, s_path, sizeof(s_path));
	return s_path;
}

/**
 * @brief Returnerar standardsökvägen till äldre ADIF-loggfil (~/.ueilogg/qsolog.adi).
 */
const char *get_default_adif_file_path(void)
{
	static _Thread_local char s_path[PATH_MAX];
	build_app_data_path(DEFAULT_ADIF_NAME, s_path, sizeof(s_path));
	return s_path;
}

/**
 * @brief Returnerar standardsökvägen till konfigurationsfilen (~/.ueilogg/station.conf).
 */
const char *get_config_file_path(void)
{
	static _Thread_local char s_path[PATH_MAX];
	build_app_data_path(CONFIG_FILE_NAME, s_path, sizeof(s_path));
	return s_path;
}

/**
 * @brief Returnerar standardsökvägen till användarens DXCC-databas (~/.ueilogg/dxcc.txt).
 */
const char *get_dxcc_file_path(void)
{
	static _Thread_local char s_path[PATH_MAX];
	build_app_data_path(DXCC_FILE_NAME, s_path, sizeof(s_path));
	return s_path;
}

/**
 * @brief Normaliserar ett angivet databasnamn (rensar sökvägar och lägger till .sq3 vid behov).
 */
void normalize_db_name(const char *input, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	char buf[128] = "";
	if (input != NULL) {
		copy_str(buf, sizeof(buf), input);
		trim_str(buf);
	}
	const char *base = get_path_basename(buf);
	if (base == NULL || base[0] == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
		copy_str(out, out_sz, DEFAULT_LOG_NAME);
		return;
	}
	char clean[128];
	copy_str(clean, sizeof(clean), base);
	if (strchr(clean, '.') == NULL && strlen(clean) + 4 < sizeof(clean)) {
		strcat(clean, ".sq3");
	}
	copy_str(out, out_sz, clean);
}

/**
 * @brief Översätter ett databasnamn eller en sökväg (inkl. ~/) till fullständig filsökväg.
 */
void resolve_db_path(const char *name_or_path, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	if (name_or_path == NULL || name_or_path[0] == '\0') {
		copy_str(out, out_sz, get_default_log_file_path());
		return;
	}
	if (strncmp(name_or_path, "~/", 2) == 0) {
		snprintf(out, out_sz, "%s/%s", resolve_home_dir(), name_or_path + 2);
		return;
	}
	if (strchr(name_or_path, '/') != NULL) {
		copy_str(out, out_sz, name_or_path);
		return;
	}
	char norm[128];
	normalize_db_name(name_or_path, norm, sizeof(norm));
	build_app_data_path(norm, out, out_sz);
}

/**
 * @brief Kopierar en fil atomärt via en temporär .tmp-fil och rename().
 */
static int copy_file_contents(const char *src, const char *dst)
{
	FILE *in = fopen(src, "rb");
	if (!in) return -1;
	char tmp_dst[PATH_MAX + 32];
	int tn = snprintf(tmp_dst, sizeof(tmp_dst), "%s.tmp.%ld", dst, (long)getpid());
	if (tn < 0 || (size_t)tn >= sizeof(tmp_dst)) {
		fclose(in);
		return -1;
	}
	FILE *out = fopen(tmp_dst, "wb");
	if (!out) {
		fclose(in);
		return -1;
	}
	char buf[8192];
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
		unlink(tmp_dst);
		return -1;
	}
	if (rename(tmp_dst, dst) != 0) {
		unlink(tmp_dst);
		return -1;
	}
	return 0;
}

/**
 * @brief `<exe>/../share/ueilogg/<rel>` så att --prefix=$HOME/.local och /usr hittar samma layout.
 * @return 0 om sökvägen fick plats, annars -1.
 */
int build_installed_data_path(const char *rel, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return -1;
	out[0] = '\0';
	char exe[PATH_MAX];
	ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if (len <= 0) return -1;
	exe[len] = '\0';
	char *slash = strrchr(exe, '/');
	if (slash == NULL) return -1;
	*slash = '\0';
	const char *leaf = (rel != NULL) ? rel : "";
	int n = snprintf(out, out_sz, "%s/../share/ueilogg/%s", exe, leaf);
	if (n < 0 || (size_t)n >= out_sz) {
		out[0] = '\0';
		return -1;
	}
	return 0;
}

/**
 * @brief Säkerställer att ~/.ueilogg/dxcc.txt finns genom att vid behov kopiera från system- eller byggkatalog.
 * @return 1 om filen finns eller kopierades, annars 0.
 */
int ensure_dxcc_file_seeded(void)
{
	ensure_app_data_dir();
	const char *dst = get_dxcc_file_path();
	if (access(dst, F_OK) == 0) {
		return 1;
	}

	char exe_dxcc[PATH_MAX] = "";
	ssize_t len = readlink("/proc/self/exe", exe_dxcc, sizeof(exe_dxcc) - 1);
	if (len > 0) {
		exe_dxcc[len] = '\0';
		char *slash = strrchr(exe_dxcc, '/');
		if (slash != NULL) {
			*(slash + 1) = '\0';
			strncat(exe_dxcc, DXCC_FILE_NAME, sizeof(exe_dxcc) - strlen(exe_dxcc) - 1);
		} else {
			exe_dxcc[0] = '\0';
		}
	}

	char prefix_dxcc[PATH_MAX] = "";
	build_installed_data_path(DXCC_FILE_NAME, prefix_dxcc, sizeof(prefix_dxcc));

	const char *candidates[5] = {
		exe_dxcc[0] ? exe_dxcc : NULL,
		DXCC_FILE_NAME,
		prefix_dxcc[0] ? prefix_dxcc : NULL,
		SYSTEM_DXCC_FILE,
		LOCAL_SYSTEM_DXCC_FILE
	};
	for (int i = 0; i < 5; ++i) {
		if (candidates[i] != NULL && access(candidates[i], R_OK) == 0) {
			if (copy_file_contents(candidates[i], dst) == 0) {
				return 1;
			}
		}
	}
	return 0;
}

/**
 * @brief Returnerar sökvägen till användarens tävlingsregelkatalog (~/.ueilogg/contests).
 */
const char *get_contests_dir_path(void)
{
	static _Thread_local char contests_path[PATH_MAX];
	build_app_data_path(CONTESTS_DIR_NAME, contests_path, sizeof(contests_path));
	return contests_path;
}

/**
 * @brief Säkerställer att ~/.ueilogg/contests/ finns och kopierar saknade .contest-standardfiler
 * utan att någonsin skriva över användarens egna redigerade regelfiler.
 * @return Antal nyskapade regelfiler (0 om alla redan fanns).
 */
int ensure_contests_seeded(void)
{
	static const char * const DEFAULT_CONTEST_FILES[] = {
		"am-testen.contest",
		"cq-ww-ssb.contest",
		"cq-ww-cw.contest",
		"nac.contest",
		"sac-ssb.contest",
		"sac-cw.contest",
		"ssa-portabel.contest",
		"TEMPLATE.contest"
	};
	ensure_app_data_dir();
	const char *dst_dir = get_contests_dir_path();
	(void)mkdir(dst_dir, 0700);

	char exe_contests_a[PATH_MAX] = "";
	char exe_contests_b[PATH_MAX + 32] = "";
	ssize_t len = readlink("/proc/self/exe", exe_contests_a, sizeof(exe_contests_a) - 1);
	if (len > 0) {
		exe_contests_a[len] = '\0';
		char *slash = strrchr(exe_contests_a, '/');
		if (slash != NULL) {
			*slash = '\0';
			snprintf(exe_contests_b, sizeof(exe_contests_b), "%s/../%s",
				 exe_contests_a, CONTESTS_DIR_NAME);
			strncat(exe_contests_a, "/" CONTESTS_DIR_NAME,
				sizeof(exe_contests_a) - strlen(exe_contests_a) - 1);
		} else {
			exe_contests_a[0] = '\0';
		}
	}

	char prefix_contests[PATH_MAX] = "";
	build_installed_data_path(CONTESTS_DIR_NAME, prefix_contests, sizeof(prefix_contests));

	const char *src_dirs[6] = {
		CONTESTS_DIR_NAME,
		exe_contests_a[0] ? exe_contests_a : NULL,
		prefix_contests[0] ? prefix_contests : NULL,
		exe_contests_b[0] ? exe_contests_b : NULL,
		SYSTEM_CONTESTS_DIR,
		LOCAL_SYSTEM_CONTESTS_DIR
	};

	int copied = 0;
	for (size_t f = 0; f < sizeof(DEFAULT_CONTEST_FILES) / sizeof(DEFAULT_CONTEST_FILES[0]); ++f) {
		char dst_file[PATH_MAX];
		int dn = snprintf(dst_file, sizeof(dst_file), "%s/%s", dst_dir, DEFAULT_CONTEST_FILES[f]);
		if (dn < 0 || dn >= (int)sizeof(dst_file)) continue;
		if (access(dst_file, F_OK) == 0) continue;

		for (int d = 0; d < 6; ++d) {
			if (src_dirs[d] == NULL) continue;
			char src_file[PATH_MAX];
			int sn = snprintf(src_file, sizeof(src_file), "%s/%s", src_dirs[d], DEFAULT_CONTEST_FILES[f]);
			if (sn < 0 || sn >= (int)sizeof(src_file)) continue;
			if (access(src_file, R_OK) == 0) {
				if (copy_file_contents(src_file, dst_file) == 0) {
					copied++;
					break;
				}
			}
		}
	}
	return copied;
}
