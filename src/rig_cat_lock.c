/**
 * @file rig_cat_lock.c
 * @brief Exklusiva kärnlås (flock) så bara en lokal instans äger en radio.
 */

#include "rig_cat_internal.h"
#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @brief Hittar motsvarande stabil /dev/serial/by-id/-länk för en öppen serieport
 * (t.ex. /dev/ttyUSB0) så att återanslutning och låsning matchar även om Linux byter ttyUSB-nummer.
 */
void find_by_id_for_port(const char *port, char *out, size_t out_sz)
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
#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
		if (e == EWOULDBLOCK || e == EAGAIN) {
#else
		if (e == EAGAIN) {
#endif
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
