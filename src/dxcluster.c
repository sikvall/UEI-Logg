/**
 * @file dxcluster.c
 * @brief Implementation av telnet-klient och spothantering för DXSpider (W3LPL).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "dxcluster.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <signal.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static pthread_mutex_t g_cluster_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t       g_cluster_thread;
static int             g_cluster_thread_started = 0;
static _Atomic int     g_cluster_running = 0;
static _Atomic int     g_cluster_reconfigure = 0;
static _Atomic unsigned int g_cluster_gen = 1;

static ClusterState    g_cluster_state = CLUSTER_DISCONNECTED;
static char            g_cluster_host[64] = DEFAULT_CLUSTER_HOST;
static int             g_cluster_port = DEFAULT_CLUSTER_PORT;
static char            g_my_call[32] = "";
static char            g_my_grid[16] = "";
static char            g_my_dxcc[64] = "";

static DxSpot          g_spots[MAX_CLUSTER_SPOTS];
static int             g_spot_band_idx[MAX_CLUSTER_SPOTS];
static int             g_spot_count = 0;

#define DXCLUSTER_OUT_Q_CAP 16
static char            g_out_queue[DXCLUSTER_OUT_Q_CAP][256];
static int             g_out_q_head = 0;
static int             g_out_q_tail = 0;
static int             g_out_q_count = 0;

#define DXCLUSTER_LAN_Q_CAP 64
static DxSpot          g_lan_out[DXCLUSTER_LAN_Q_CAP];
static int             g_lan_out_count = 0;
static char            g_echo_call[32];
static double          g_echo_freq = 0.0;
static char            g_echo_spotter[32];
static time_t          g_echo_at = 0;
static int             g_lan_up = 0;
static int             g_lan_handoff = 0;
static char            g_lan_host[64];
static int             g_lan_port = 0;

static int64_t cluster_now_sec(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (int64_t)ts.tv_sec;
	}
	return (int64_t)time(NULL);
}

/* Skickar hela bufferten på en icke-blockerande socket med poll(POLLOUT) och avbrottskontroll */
static int send_all_nonblock(int sock, const void *buf, size_t len)
{
	const unsigned char *p = (const unsigned char *)buf;
	size_t total = 0;
	int attempts = 0;
	while (total < len && atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure)) {
		ssize_t n = send(sock, p + total, len - total, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (n > 0) {
			total += (size_t)n;
			attempts = 0;
			continue;
		}
		if (n < 0 && errno == EINTR) continue;
#if defined(EWOULDBLOCK) && EWOULDBLOCK != EAGAIN
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
#else
		if (n < 0 && errno == EAGAIN) {
#endif
			if (++attempts > 25) return -1; /* ~5 s skrivtimeout */
			struct pollfd wpfd = { .fd = sock, .events = POLLOUT, .revents = 0 };
			int pr = poll(&wpfd, 1, 200);
			if (pr < 0 && errno != EINTR) return -1;
			if (pr > 0 && (wpfd.revents & (POLLERR | POLLHUP | POLLNVAL))) return -1;
			continue;
		}
		return -1;
	}
	return (total == len) ? 0 : -1;
}

/* Avbrytbar DNS-uppslagning så dxcluster_stop() aldrig hänger i getaddrinfo() */
typedef struct {
	char host[64];
	char port[16];
	struct addrinfo *res;
	int err;
	int done;
	int abandoned;
	pthread_mutex_t mu;
	pthread_cond_t cv;
} AsyncDnsReq;

static void *async_dns_thread_fn(void *arg)
{
	AsyncDnsReq *req = (AsyncDnsReq *)arg;
	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;

	struct addrinfo *res = NULL;
	int err = getaddrinfo(req->host, req->port, &hints, &res);

	pthread_mutex_lock(&req->mu);
	if (req->abandoned) {
		pthread_mutex_unlock(&req->mu);
		if (res) freeaddrinfo(res);
		pthread_cond_destroy(&req->cv);
		pthread_mutex_destroy(&req->mu);
		free(req);
		return NULL;
	}
	req->res = res;
	req->err = err;
	req->done = 1;
	pthread_cond_signal(&req->cv);
	pthread_mutex_unlock(&req->mu);
	return NULL;
}

static int resolve_host_interruptible(const char *host, const char *port, struct addrinfo **out_res)
{
	*out_res = NULL;
	AsyncDnsReq *req = (AsyncDnsReq *)calloc(1, sizeof(*req));
	if (!req) return -1;
	copy_str(req->host, sizeof(req->host), host);
	copy_str(req->port, sizeof(req->port), port);
	pthread_mutex_init(&req->mu, NULL);
	pthread_cond_init(&req->cv, NULL);

	pthread_t dt;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	int cr = pthread_create(&dt, &attr, async_dns_thread_fn, req);
	pthread_attr_destroy(&attr);
	if (cr != 0) {
		pthread_cond_destroy(&req->cv);
		pthread_mutex_destroy(&req->mu);
		free(req);
		return -1;
	}

	int ok = 0;
	for (int slice = 0; slice < 60; ++slice) { /* Max ~6 s per försök */
		pthread_mutex_lock(&req->mu);
		if (req->done) {
			ok = (req->err == 0 && req->res != NULL);
			*out_res = req->res;
			pthread_mutex_unlock(&req->mu);
			pthread_cond_destroy(&req->cv);
			pthread_mutex_destroy(&req->mu);
			free(req);
			return ok ? 0 : -1;
		}
		if (!atomic_load(&g_cluster_running) || atomic_load(&g_cluster_reconfigure)) {
			req->abandoned = 1;
			pthread_mutex_unlock(&req->mu);
			return -1;
		}
		struct timespec ts;
		if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
			ts.tv_nsec += 100000000L;
			if (ts.tv_nsec >= 1000000000L) {
				ts.tv_sec += 1;
				ts.tv_nsec -= 1000000000L;
			}
			(void)pthread_cond_timedwait(&req->cv, &req->mu, &ts);
		}
		pthread_mutex_unlock(&req->mu);
	}

	pthread_mutex_lock(&req->mu);
	if (req->done) {
		ok = (req->err == 0 && req->res != NULL);
		*out_res = req->res;
		pthread_mutex_unlock(&req->mu);
		pthread_cond_destroy(&req->cv);
		pthread_mutex_destroy(&req->mu);
		free(req);
		return ok ? 0 : -1;
	}
	req->abandoned = 1;
	pthread_mutex_unlock(&req->mu);
	return -1;
}

/**
 * @brief Formaterar inloggningskommandon (signal, set/qra, set/dxcc, sh/dx 30) för DXSpider.
 */
int dxcluster_format_login_commands(const char *call, const char *grid, const char *dxcc, char *out_buf, size_t out_sz)
{
	if (!out_buf || out_sz == 0) return 0;
	out_buf[0] = '\0';

	if (call && call[0] != '\0') {
		char clean_call[32];
		copy_str(clean_call, sizeof(clean_call), call);
		trim_str(clean_call);
		to_upper_str(clean_call);
		if (clean_call[0] != '\0') {
			snprintf(out_buf, out_sz, "%s\r\n", clean_call);
		}
	}

	if (grid && grid[0] != '\0') {
		char clean_grid[16];
		copy_str(clean_grid, sizeof(clean_grid), grid);
		trim_str(clean_grid);
		to_upper_str(clean_grid);
		if (clean_grid[0] != '\0') {
			char gcmd[64];
			snprintf(gcmd, sizeof(gcmd), "set/qra %s\r\n", clean_grid);
			strncat(out_buf, gcmd, out_sz - strlen(out_buf) - 1);
		}
	}

	if (dxcc && dxcc[0] != '\0') {
		char clean_dxcc[64];
		copy_str(clean_dxcc, sizeof(clean_dxcc), dxcc);
		trim_str(clean_dxcc);
		if (clean_dxcc[0] != '\0') {
			char dcmd[128];
			snprintf(dcmd, sizeof(dcmd), "set/dxcc %s\r\n", clean_dxcc);
			strncat(out_buf, dcmd, out_sz - strlen(out_buf) - 1);
		}
	}

	strncat(out_buf, "sh/dx 30\r\n", out_sz - strlen(out_buf) - 1);
	return (int)strlen(out_buf);
}

/* Jämförelsefunktion för att sortera spots i frekvensordning med lägsta frekvensen upptill */
static int compare_spots_freq_asc(const void *a, const void *b)
{
	const DxSpot *sa = (const DxSpot *)a;
	const DxSpot *sb = (const DxSpot *)b;
	if (sa->freq_khz < sb->freq_khz) return -1;
	if (sa->freq_khz > sb->freq_khz) return 1;
	return strcmp(sa->call, sb->call);
}

/**
 * @brief Initierar DX-klustermodulen och ignorerar SIGPIPE.
 */
void dxcluster_init(void)
{
	signal(SIGPIPE, SIG_IGN);
	pthread_mutex_lock(&g_cluster_mutex);
	g_spot_count = 0;
	g_cluster_state = CLUSTER_DISCONNECTED;
	g_out_q_head = g_out_q_tail = g_out_q_count = 0;
	g_lan_out_count = 0;
	g_echo_call[0] = '\0';
	g_echo_freq = 0.0;
	g_echo_spotter[0] = '\0';
	g_echo_at = 0;
	g_lan_up = 0;
	g_lan_handoff = 0;
	g_lan_host[0] = '\0';
	g_lan_port = 0;
	atomic_fetch_add(&g_cluster_gen, 1);
	pthread_mutex_unlock(&g_cluster_mutex);
}

/**
 * @brief Tömmer samtliga lagrade DX-spots i minnet.
 */
void dxcluster_clear_spots(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	g_spot_count = 0;
	atomic_fetch_add(&g_cluster_gen, 1);
	pthread_mutex_unlock(&g_cluster_mutex);
}

/**
 * @brief Returnerar 1 om klusterklienten är ansluten och inloggad, annars 0.
 */
int dxcluster_is_connected(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	int conn = (g_cluster_state == CLUSTER_CONNECTED);
	pthread_mutex_unlock(&g_cluster_mutex);
	return conn;
}

/**
 * @brief Lägger till eller uppdaterar en DX-spot i ringbufferten (trådsäkert).
 * @param force_respotted 1 för att markera spotten som respottad (ny även om i loggen).
 */
static void lan_publish_locked(const DxSpot *s)
{
	if (dxcluster_lan_echo_is_dup(s->call, s->freq_khz, s->spotter,
				      g_echo_call, g_echo_freq, g_echo_spotter,
				      g_echo_at, s->received_at)) {
		return;
	}
	copy_str(g_echo_call, sizeof(g_echo_call), s->call);
	g_echo_freq = s->freq_khz;
	copy_str(g_echo_spotter, sizeof(g_echo_spotter), s->spotter);
	g_echo_at = s->received_at;
	if (g_lan_out_count >= DXCLUSTER_LAN_Q_CAP) {
		memmove(&g_lan_out[0], &g_lan_out[1],
			(size_t)(DXCLUSTER_LAN_Q_CAP - 1) * sizeof(DxSpot));
		g_lan_out_count = DXCLUSTER_LAN_Q_CAP - 1;
	}
	g_lan_out[g_lan_out_count++] = *s;
}

static void add_spot_internal(const char *call, double freq_khz, const char *spotter,
			      const char *comment, const char *time_str, int force_respotted,
			      int publish_lan, const char *band_override)
{
	if (!call || call[0] == '\0' || freq_khz <= 0.0) return;

	pthread_mutex_lock(&g_cluster_mutex);

	char clean_call[32];
	copy_str(clean_call, sizeof(clean_call), call);
	trim_str(clean_call);
	to_upper_str(clean_call);

	/* Kontrollera om signalen redan finns i listan: uppdatera och markera som ny */
	int existing_idx = -1;
	for (int i = 0; i < g_spot_count; ++i) {
		if (strcmp(g_spots[i].call, clean_call) == 0) {
			existing_idx = i;
			break;
		}
	}

	int target_idx = existing_idx;
	if (target_idx < 0) {
		if (g_spot_count < MAX_CLUSTER_SPOTS) {
			target_idx = g_spot_count++;
		} else {
			/* Ersätt den äldsta mottagna posten */
			int oldest_idx = 0;
			time_t oldest_time = g_spots[0].received_at;
			for (int i = 1; i < g_spot_count; ++i) {
				if (g_spots[i].received_at < oldest_time) {
					oldest_time = g_spots[i].received_at;
					oldest_idx = i;
				}
			}
			target_idx = oldest_idx;
		}
	}

	DxSpot *s = &g_spots[target_idx];
	copy_str(s->call, sizeof(s->call), clean_call);
	s->freq_khz = freq_khz;

	if (band_override && band_override[0] != '\0') {
		copy_str(s->band, sizeof(s->band), band_override);
	} else {
		const char *guessed_band = guess_band_from_mhz(freq_khz / 1000.0);
		if (guessed_band && guessed_band[0] != '\0') {
			copy_str(s->band, sizeof(s->band), guessed_band);
		} else {
			snprintf(s->band, sizeof(s->band), "%.0f kHz", freq_khz);
		}
	}

	copy_str(s->spotter, sizeof(s->spotter), spotter ? spotter : "");
	copy_str(s->comment, sizeof(s->comment), comment ? comment : "");
	copy_str(s->time_str, sizeof(s->time_str), time_str ? time_str : "");
	/* Alla mottagna spots (även vid initial inläsning) får aktuell tidsstämpel
	 * så att de är tydligt highlightade i 3 minuter innan de övergår till normal färg.
	 * Om stationen redan fanns eller spottades av oss själva markeras den som respotted
	 * så att den omedelbart blir ny även om signalen finns i loggen. */
	s->received_at = time(NULL);
	s->respotted = (existing_idx >= 0 || force_respotted) ? 1 : 0;

	/* Håll g_spots sorterad i stigande frekvensordning vid skrivning och cacha bandindex */
	if (g_spot_count > 1) {
		qsort(g_spots, (size_t)g_spot_count, sizeof(DxSpot), compare_spots_freq_asc);
	}
	for (int i = 0; i < g_spot_count; ++i) {
		g_spot_band_idx[i] = find_band_index(g_spots[i].band);
	}
	if (publish_lan) {
		DxSpot published = *s;
		/* qsort kan ha flyttat posten; publicera fälten, inte pekaren. */
		for (int i = 0; i < g_spot_count; ++i) {
			if (strcmp(g_spots[i].call, clean_call) == 0) {
				published = g_spots[i];
				break;
			}
		}
		lan_publish_locked(&published);
	}
	atomic_fetch_add(&g_cluster_gen, 1);

	pthread_mutex_unlock(&g_cluster_mutex);
}

/**
 * @brief Lägger till en DX-spot direkt i bufferten (används bl.a. i testsviten).
 */
void dxcluster_add_spot_direct(const char *call, double freq_khz, const char *spotter,
			       const char *comment, const char *time_str)
{
	add_spot_internal(call, freq_khz, spotter, comment, time_str, 0, 0, NULL);
}

/**
 * @brief Avgör om en spot ska visas som ny/highlightad (inom 3 min och ej loggad eller respottad).
 */
int dxcluster_spot_is_new(const DxSpot *spot, int in_log, time_t now)
{
	if (!spot) return 0;
	double age_sec = difftime(now, spot->received_at);
	if (age_sec < 0.0 || age_sec > 180.0) return 0;
	return (!in_log || spot->respotted) ? 1 : 0;
}

/**
 * @brief Kopierar ut aktuella spots (ev. filtrerade på band), sorterade i stigande frekvensordning.
 */
int dxcluster_get_spots(DxSpot *out_spots, int max_out, const char *band_filter, int *out_count)
{
	if (!out_spots || max_out <= 0 || !out_count) return -1;

	pthread_mutex_lock(&g_cluster_mutex);

	int filter_band_idx = -1;
	if (band_filter && band_filter[0] != '\0') {
		filter_band_idx = find_band_index(band_filter);
	}

	int match_count = 0;
	for (int i = 0; i < g_spot_count && match_count < max_out; ++i) {
		if (band_filter && band_filter[0] != '\0') {
			if (filter_band_idx >= 0) {
				if (g_spot_band_idx[i] != filter_band_idx) {
					continue;
				}
			} else if (strcasecmp(g_spots[i].band, band_filter) != 0) {
				continue;
			}
		}
		out_spots[match_count++] = g_spots[i];
	}

	pthread_mutex_unlock(&g_cluster_mutex);

	*out_count = match_count;
	return 0;
}

/**
 * @brief Köar ett DX-spotkommando för asynkron sändning till klustret och speglar lokalt.
 */
int dxcluster_send_spot(double freq_khz, const char *call, const char *comment)
{
	if (!call || call[0] == '\0' || freq_khz <= 0.0) return -1;

	char clean_call[32];
	copy_str(clean_call, sizeof(clean_call), call);
	trim_str(clean_call);
	to_upper_str(clean_call);

	/* Sanera så anropssignalen inte innehåller blanksteg eller radbrytningar */
	char *sp_p = strpbrk(clean_call, " \t\r\n");
	if (sp_p) *sp_p = '\0';
	if (clean_call[0] == '\0') return -1;

	char clean_comm[64] = "";
	if (comment && comment[0] != '\0') {
		copy_str(clean_comm, sizeof(clean_comm), comment);
		trim_str(clean_comm);
		for (char *cp = clean_comm; *cp; ++cp) {
			if (*cp == '\r' || *cp == '\n') *cp = ' ';
		}
	}
	if (clean_comm[0] == '\0') {
		copy_str(clean_comm, sizeof(clean_comm), "UEI-Logg");
	}

	pthread_mutex_lock(&g_cluster_mutex);
	if (g_cluster_state != CLUSTER_CONNECTED) {
		pthread_mutex_unlock(&g_cluster_mutex);
		return -1;
	}

	char freq_str[32];
	format_double_c(freq_str, sizeof(freq_str), freq_khz, 1);
	if (g_out_q_count >= DXCLUSTER_OUT_Q_CAP) {
		g_out_q_head = (g_out_q_head + 1) % DXCLUSTER_OUT_Q_CAP;
		g_out_q_count--;
	}
	snprintf(g_out_queue[g_out_q_tail], sizeof(g_out_queue[0]), "dx %s %s %s\r\n", freq_str, clean_call, clean_comm);
	g_out_q_tail = (g_out_q_tail + 1) % DXCLUSTER_OUT_Q_CAP;
	g_out_q_count++;
	char local_my_call[32];
	copy_str(local_my_call, sizeof(local_my_call), g_my_call);
	pthread_mutex_unlock(&g_cluster_mutex);

	/* Spegla spotten lokalt direkt och markera den omedelbart som ny */
	char t_buf[16] = "";
	time_t now = time(NULL);
	struct tm tm_utc;
	if (gmtime_r(&now, &tm_utc)) {
		snprintf(t_buf, sizeof(t_buf), "%02d%02dZ", tm_utc.tm_hour, tm_utc.tm_min);
	}
	add_spot_internal(clean_call, freq_khz, local_my_call[0] ? local_my_call : "ME", clean_comm, t_buf, 1, 1, NULL);

	return 0;
}

/**
 * @brief Tolkar en inkommande textrad från DXSpider/AR-Cluster till en DxSpot-struktur.
 * @return 1 om en giltig spot tolkades, annars 0.
 */
int dxcluster_parse_line(const char *line, DxSpot *spot)
{
	if (!line || !spot) return 0;

	memset(spot, 0, sizeof(*spot));

	const char *p = line;
	while (*p && isspace((unsigned char)*p)) p++;
	if (!*p) return 0;

	/* Typ 1: Standard real-time spot: "DX de <spotter>: <freq> <dxcall> <comment> <time>Z" */
	if (strncasecmp(p, "DX de ", 6) == 0) {
		p += 6;
		while (*p && isspace((unsigned char)*p)) p++;

		const char *colon = strchr(p, ':');
		if (!colon) return 0;

		char spotter[32] = "";
		size_t sp_len = (size_t)(colon - p);
		if (sp_len >= sizeof(spotter)) sp_len = sizeof(spotter) - 1;
		memcpy(spotter, p, sp_len);
		spotter[sp_len] = '\0';
		trim_str(spotter);

		p = colon + 1;
		while (*p && isspace((unsigned char)*p)) p++;

		char *end_freq = NULL;
		double freq_val = parse_double_c(p, &end_freq);
		if (freq_val <= 0.0 || !end_freq || end_freq == p) return 0;
		p = end_freq;

		while (*p && isspace((unsigned char)*p)) p++;
		if (!*p) return 0;

		char dx_call[32] = "";
		size_t c_idx = 0;
		while (*p && !isspace((unsigned char)*p) && c_idx < sizeof(dx_call) - 1) {
			dx_call[c_idx++] = (char)toupper((unsigned char)*p);
			p++;
		}
		dx_call[c_idx] = '\0';
		if (c_idx < 3) return 0;

		while (*p && isspace((unsigned char)*p)) p++;

		char rest[128];
		copy_str(rest, sizeof(rest), p);
		trim_str(rest);

		/* Sök efter UTC-tid (t.ex. "2145Z") i slutet */
		char time_str[16] = "";
		size_t rlen = strlen(rest);
		if (rlen >= 5) {
			for (int i = (int)rlen - 5; i >= 0; --i) {
				if (isdigit((unsigned char)rest[i]) &&
				    isdigit((unsigned char)rest[i+1]) &&
				    isdigit((unsigned char)rest[i+2]) &&
				    isdigit((unsigned char)rest[i+3]) &&
				    (rest[i+4] == 'Z' || rest[i+4] == 'z')) {
					snprintf(time_str, sizeof(time_str), "%c%c%c%cZ",
						 rest[i], rest[i+1], rest[i+2], rest[i+3]);
					/* Klipp bort tiden och eventuell lokator efter den ur kommentaren */
					rest[i] = '\0';
					trim_str(rest);
					break;
				}
			}
		}

		spot->freq_khz = freq_val;
		copy_str(spot->call, sizeof(spot->call), dx_call);
		copy_str(spot->spotter, sizeof(spot->spotter), spotter);
		copy_str(spot->comment, sizeof(spot->comment), rest);
		copy_str(spot->time_str, sizeof(spot->time_str), time_str);

		const char *b = guess_band_from_mhz(freq_val / 1000.0);
		if (b && b[0] != '\0') {
			copy_str(spot->band, sizeof(spot->band), b);
		} else {
			snprintf(spot->band, sizeof(spot->band), "%.0f kHz", freq_val);
		}
		spot->received_at = time(NULL);
		return 1;
	}

	/* Typ 2: sh/dx output (t.ex. "  14025.1  OH2BU        25-Nov-2026 2145Z CW CQ <W3LPL>") */
	if (isdigit((unsigned char)*p)) {
		char *end_freq = NULL;
		double freq_val = parse_double_c(p, &end_freq);
		if (freq_val > 100.0 && end_freq && end_freq != p) {
			p = end_freq;
			while (*p && isspace((unsigned char)*p)) p++;

			char dx_call[32] = "";
			size_t c_idx = 0;
			while (*p && !isspace((unsigned char)*p) && c_idx < sizeof(dx_call) - 1) {
				dx_call[c_idx++] = (char)toupper((unsigned char)*p);
				p++;
			}
			dx_call[c_idx] = '\0';

			/* Validera att anropssignalen innehåller minst en siffra eller bokstav */
			int has_alpha = 0, has_digit = 0;
			for (size_t i = 0; i < c_idx; ++i) {
				if (isalpha((unsigned char)dx_call[i])) has_alpha = 1;
				if (isdigit((unsigned char)dx_call[i])) has_digit = 1;
			}

			if (c_idx >= 3 && has_alpha && has_digit) {
				while (*p && isspace((unsigned char)*p)) p++;

				char rest[128];
				copy_str(rest, sizeof(rest), p);
				trim_str(rest);

				char time_str[16] = "";
				char comment[64] = "";
				char spotter[32] = "";
				size_t rlen = strlen(rest);
				int time_at = -1;
				if (rlen >= 5) {
					for (int i = 0; i <= (int)rlen - 5; ++i) {
						if (isdigit((unsigned char)rest[i]) &&
						    isdigit((unsigned char)rest[i+1]) &&
						    isdigit((unsigned char)rest[i+2]) &&
						    isdigit((unsigned char)rest[i+3]) &&
						    (rest[i+4] == 'Z' || rest[i+4] == 'z')) {
							snprintf(time_str, sizeof(time_str), "%c%c%c%cZ",
								 rest[i], rest[i+1], rest[i+2], rest[i+3]);
							time_at = i;
							break;
						}
					}
				}

				/* sh/dx: datum, tid, kommentar och avslutande <spotter>. */
				{
					char after[128];
					char *lt;
					char *gt;

					if (time_at >= 0)
						copy_str(after, sizeof(after), rest + time_at + 5);
					else
						copy_str(after, sizeof(after), rest);
					trim_str(after);
					lt = strrchr(after, '<');
					gt = strrchr(after, '>');
					if (lt && gt && gt > lt && gt[1] == '\0') {
						size_t slen = (size_t)(gt - lt - 1);
						if (slen >= sizeof(spotter))
							slen = sizeof(spotter) - 1;
						memcpy(spotter, lt + 1, slen);
						spotter[slen] = '\0';
						trim_str(spotter);
						*lt = '\0';
						trim_str(after);
					}
					copy_str(comment, sizeof(comment), after);
				}

				spot->freq_khz = freq_val;
				copy_str(spot->call, sizeof(spot->call), dx_call);
				copy_str(spot->spotter, sizeof(spot->spotter), spotter);
				copy_str(spot->comment, sizeof(spot->comment), comment);
				copy_str(spot->time_str, sizeof(spot->time_str), time_str);

				const char *b = guess_band_from_mhz(freq_val / 1000.0);
				if (b && b[0] != '\0') {
					copy_str(spot->band, sizeof(spot->band), b);
				} else {
					snprintf(spot->band, sizeof(spot->band), "%.0f kHz", freq_val);
				}
				spot->received_at = time(NULL);
				return 1;
			}
		}
	}

	return 0;
}

/* Tillståndsbaserad Telnet IAC (0xFF) parser som hanterar delade paket, SB..SE och filtrerar NUL */
typedef struct {
	int state;          /* 0=normal, 1=IAC, 2=IAC+cmd(DO/DONT/WILL/WONT), 3=SB, 4=SB+IAC */
	unsigned char cmd;
} TelnetIacState;

static int handle_telnet_iac(int sock, TelnetIacState *st, const unsigned char *buf,
			     int len, char *clean_out, int max_clean)
{
	int clean_len = 0;

	for (int i = 0; i < len; ++i) {
		unsigned char b = buf[i];
		switch (st->state) {
		case 0:
			if (b == 255) { /* IAC */
				st->state = 1;
			} else if (b != '\0') { /* Filtrera bort Telnet NVT NUL (\r\0) */
				if (clean_len < max_clean - 1) {
					clean_out[clean_len++] = (char)b;
				}
			}
			break;
		case 1: /* Efter IAC */
			if (b == 255) { /* Escapad 0xFF */
				if (clean_len < max_clean - 1) {
					clean_out[clean_len++] = (char)255;
				}
				st->state = 0;
			} else if (b == 251 || b == 252 || b == 253 || b == 254) {
				st->cmd = b;
				st->state = 2;
			} else if (b == 250) { /* SB subförhandling */
				st->state = 3;
			} else {
				st->state = 0;
			}
			break;
		case 2: { /* Option efter WILL/WONT/DO/DONT */
			unsigned char resp[3];
			resp[0] = 255;
			if (st->cmd == 253) {        /* DO -> WONT */
				resp[1] = 252;
				resp[2] = b;
				(void)send_all_nonblock(sock, resp, 3);
			} else if (st->cmd == 251) { /* WILL -> DONT */
				resp[1] = 254;
				resp[2] = b;
				(void)send_all_nonblock(sock, resp, 3);
			}
			st->state = 0;
			break;
		}
		case 3: /* Inuti SB ... IAC SE */
			if (b == 255) st->state = 4;
			break;
		case 4: /* IAC inuti SB */
			if (b == 240) st->state = 0;      /* SE avslutar subförhandling */
			else if (b != 255) st->state = 3; /* Annan byte, fortsätt i SB */
			break;
		default:
			st->state = 0;
			break;
		}
	}
	clean_out[clean_len] = '\0';
	return clean_len;
}

/* Bakgrundstråd för telnet-anslutning mot W3LPL */
static void *dxcluster_worker_thread(void *arg)
{
	(void)arg;

	while (atomic_load(&g_cluster_running)) {
		atomic_store(&g_cluster_reconfigure, 0);
		pthread_mutex_lock(&g_cluster_mutex);
		g_cluster_state = CLUSTER_CONNECTING;
		atomic_fetch_add(&g_cluster_gen, 1);
		char host[64];
		copy_str(host, sizeof(host), g_cluster_host[0] ? g_cluster_host : DEFAULT_CLUSTER_HOST);
		int port = (g_cluster_port > 0) ? g_cluster_port : DEFAULT_CLUSTER_PORT;
		char call[32], grid[16], dxcc[64];
		copy_str(call, sizeof(call), g_my_call[0] ? g_my_call : "SM5UEI");
		copy_str(grid, sizeof(grid), g_my_grid);
		copy_str(dxcc, sizeof(dxcc), g_my_dxcc);
		pthread_mutex_unlock(&g_cluster_mutex);

		int ports_to_try[2] = { port, FALLBACK_CLUSTER_PORT };
		int port_attempts = (port != FALLBACK_CLUSTER_PORT) ? 2 : 1;
		int sock = -1;

		for (int pa = 0; pa < port_attempts && sock < 0 && atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure); ++pa) {
			struct addrinfo *res = NULL;
			char port_str[16];
			snprintf(port_str, sizeof(port_str), "%d", ports_to_try[pa]);
			if (resolve_host_interruptible(host, port_str, &res) != 0 || !res) {
				continue;
			}

			for (struct addrinfo *rp = res; rp != NULL && atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure); rp = rp->ai_next) {
				sock = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
				if (sock < 0) continue;

				/* Behåll socketen icke-blockerande genom hela sessionen */
				int flags = fcntl(sock, F_GETFL, 0);
				if (flags >= 0) fcntl(sock, F_SETFL, flags | O_NONBLOCK);

				int cres = connect(sock, rp->ai_addr, rp->ai_addrlen);
				if (cres < 0 && errno == EINPROGRESS) {
					int connected = 0;
					for (int slice = 0; slice < 25 && atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure); ++slice) {
						struct pollfd pfd;
						pfd.fd = sock;
						pfd.events = POLLOUT;
						int pr = poll(&pfd, 1, 200);
						if (pr > 0 && (pfd.revents & (POLLOUT | POLLERR | POLLHUP))) {
							int err = 0;
							socklen_t elen = sizeof(err);
							getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &elen);
							if (err == 0) {
								connected = 1;
							}
							break;
						}
					}
					if (connected) {
						break;
					}
					close(sock);
					sock = -1;
				} else if (cres == 0) {
					break;
				} else {
					close(sock);
					sock = -1;
				}
			}
			freeaddrinfo(res);
		}

		if (sock < 0) {
			pthread_mutex_lock(&g_cluster_mutex);
			g_cluster_state = CLUSTER_ERROR;
			atomic_fetch_add(&g_cluster_gen, 1);
			pthread_mutex_unlock(&g_cluster_mutex);

			for (int w = 0; w < 50 && atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure); ++w) {
				usleep(100000);
			}
			continue;
		}

		int keepalive = 1;
		setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));

		pthread_mutex_lock(&g_cluster_mutex);
		g_cluster_state = CLUSTER_LOGGING_IN;
		atomic_fetch_add(&g_cluster_gen, 1);
		pthread_mutex_unlock(&g_cluster_mutex);

		/* Huvudloop för ansluten session */
		char in_buf[1024];
		char line_acc[1024] = "";
		size_t acc_len = 0;
		TelnetIacState iac_state = {0, 0};
		int logged_in = 0;
		int64_t connect_time = cluster_now_sec();
		int64_t last_recv_time = connect_time;

		while (atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure)) {
			/* Skicka eventuellt köade utgående spotkommandon först när vi är inloggade (utanför mutex) */
			int send_failed = 0;
			while (logged_in) {
				char cmd_to_send[256] = "";
				pthread_mutex_lock(&g_cluster_mutex);
				if (g_out_q_count > 0) {
					copy_str(cmd_to_send, sizeof(cmd_to_send), g_out_queue[g_out_q_head]);
					g_out_q_head = (g_out_q_head + 1) % DXCLUSTER_OUT_Q_CAP;
					g_out_q_count--;
				}
				pthread_mutex_unlock(&g_cluster_mutex);
				if (cmd_to_send[0] == '\0') break;
				if (send_all_nonblock(sock, cmd_to_send, strlen(cmd_to_send)) != 0) {
					send_failed = 1;
					break;
				}
			}
			if (send_failed) break;

			struct pollfd pfd;
			pfd.fd = sock;
			pfd.events = POLLIN;
			int pr = poll(&pfd, 1, 250);

			if (!atomic_load(&g_cluster_running) || atomic_load(&g_cluster_reconfigure)) break;

			/* Om inloggningsprompt inte upptäckts inom 2 sekunder: skicka inloggningssekvensen */
			if (!logged_in && (cluster_now_sec() - connect_time >= 2)) {
				char cmds[512];
				dxcluster_format_login_commands(call, grid, dxcc, cmds, sizeof(cmds));
				if (send_all_nonblock(sock, cmds, strlen(cmds)) != 0) {
					break;
				}
				logged_in = 1;
				pthread_mutex_lock(&g_cluster_mutex);
				g_cluster_state = CLUSTER_CONNECTED;
				atomic_fetch_add(&g_cluster_gen, 1);
				pthread_mutex_unlock(&g_cluster_mutex);
				last_recv_time = cluster_now_sec();
			}

			if (pr > 0 && (pfd.revents & POLLIN)) {
				ssize_t n = recv(sock, in_buf, sizeof(in_buf) - 1, MSG_DONTWAIT);
				if (n < 0) {
					if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
						continue;
					}
					break;
				}
				if (n == 0) {
					/* Koppling bruten */
					break;
				}
				last_recv_time = cluster_now_sec();

				char clean_buf[1024];
				int c_len = handle_telnet_iac(sock, &iac_state, (unsigned char *)in_buf, (int)n, clean_buf, sizeof(clean_buf));

				/* Kontrollera inloggningsprompt */
				if (!logged_in) {
					if (strcasestr(clean_buf, "login:") ||
					    strcasestr(clean_buf, "call:") ||
					    strcasestr(clean_buf, "callsign:") ||
					    strcasestr(clean_buf, "enter your call")) {
						char cmds[512];
						dxcluster_format_login_commands(call, grid, dxcc, cmds, sizeof(cmds));
						if (send_all_nonblock(sock, cmds, strlen(cmds)) != 0) {
							break;
						}
						logged_in = 1;
						pthread_mutex_lock(&g_cluster_mutex);
						g_cluster_state = CLUSTER_CONNECTED;
						atomic_fetch_add(&g_cluster_gen, 1);
						pthread_mutex_unlock(&g_cluster_mutex);
					}
				}

				/* Ackumulera och dela upp i rader */
				for (int ci = 0; ci < c_len; ++ci) {
					char ch = clean_buf[ci];
					if (ch == '\r' || ch == '\0') continue;
					if (ch == '\n') {
						line_acc[acc_len] = '\0';
						if (acc_len > 0) {
							DxSpot sp;
							if (dxcluster_parse_line(line_acc, &sp)) {
								add_spot_internal(sp.call, sp.freq_khz, sp.spotter,
									  sp.comment, sp.time_str, 0, 1, sp.band);
							}
						}
						acc_len = 0;
					} else {
						if (acc_len < sizeof(line_acc) - 1) {
							line_acc[acc_len++] = ch;
						}
					}
				}
			} else if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
				break;
			} else if (pr < 0 && errno != EINTR) {
				break;
			}

			/* Timeout-kontroll vid inaktivitet (2 minuter utan data från klustret) */
			if (logged_in && (cluster_now_sec() - last_recv_time > 120)) {
				break;
			}
		}

		(void)send(sock, "bye\r\n", 5, MSG_DONTWAIT | MSG_NOSIGNAL);
		close(sock);

		pthread_mutex_lock(&g_cluster_mutex);
		g_cluster_state = CLUSTER_DISCONNECTED;
		atomic_fetch_add(&g_cluster_gen, 1);
		pthread_mutex_unlock(&g_cluster_mutex);

		if (atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure)) {
			for (int w = 0; w < 50 && atomic_load(&g_cluster_running) && !atomic_load(&g_cluster_reconfigure); ++w) {
				usleep(100000);
			}
		}
	}

	return NULL;
}

/**
 * @brief Startar bakgrundstråden som ansluter till DX-klustret (eller omkonfigurerar om den redan kör).
 */
void dxcluster_start(const char *host, int port, const char *my_call, const char *my_grid, const char *my_dxcc)
{
	pthread_mutex_lock(&g_cluster_mutex);
	char new_host[64], new_call[32], new_grid[16], new_dxcc[64];
	copy_str(new_host, sizeof(new_host), (host && host[0] != '\0') ? host : DEFAULT_CLUSTER_HOST);
	int new_port = (port > 0) ? port : DEFAULT_CLUSTER_PORT;
	copy_str(new_call, sizeof(new_call), (my_call && my_call[0] != '\0') ? my_call : g_my_call);
	copy_str(new_grid, sizeof(new_grid), (my_grid && my_grid[0] != '\0') ? my_grid : "");
	copy_str(new_dxcc, sizeof(new_dxcc), (my_dxcc && my_dxcc[0] != '\0') ? my_dxcc : "");

	int changed = (strcmp(g_cluster_host, new_host) != 0 ||
		       g_cluster_port != new_port ||
		       strcmp(g_my_call, new_call) != 0 ||
		       strcmp(g_my_grid, new_grid) != 0 ||
		       strcmp(g_my_dxcc, new_dxcc) != 0);

	copy_str(g_cluster_host, sizeof(g_cluster_host), new_host);
	g_cluster_port = new_port;
	copy_str(g_my_call, sizeof(g_my_call), new_call);
	copy_str(g_my_grid, sizeof(g_my_grid), new_grid);
	copy_str(g_my_dxcc, sizeof(g_my_dxcc), new_dxcc);

	if (g_cluster_thread_started) {
		if (changed) {
			atomic_store(&g_cluster_reconfigure, 1);
		}
		pthread_mutex_unlock(&g_cluster_mutex);
		return;
	}

	atomic_store(&g_cluster_running, 1);
	atomic_store(&g_cluster_reconfigure, 0);
	if (pthread_create(&g_cluster_thread, NULL, dxcluster_worker_thread, NULL) == 0) {
		g_cluster_thread_started = 1;
	} else {
		atomic_store(&g_cluster_running, 0);
	}
	pthread_mutex_unlock(&g_cluster_mutex);
}

unsigned int dxcluster_get_generation(void)
{
	return atomic_load(&g_cluster_gen);
}

void dxcluster_signal_stop(void)
{
	atomic_store(&g_cluster_running, 0);
}

/**
 * @brief Stoppar DX-klustrets bakgrundstråd och väntar in avslut med pthread_join().
 */
void dxcluster_stop(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	if (!g_cluster_thread_started) {
		g_lan_out_count = 0;
		pthread_mutex_unlock(&g_cluster_mutex);
		return;
	}
	atomic_store(&g_cluster_running, 0);
	pthread_mutex_unlock(&g_cluster_mutex);

	pthread_join(g_cluster_thread, NULL);

	pthread_mutex_lock(&g_cluster_mutex);
	g_cluster_thread_started = 0;
	g_cluster_state = CLUSTER_DISCONNECTED;
	g_out_q_head = g_out_q_tail = g_out_q_count = 0;
	g_lan_out_count = 0;
	atomic_fetch_add(&g_cluster_gen, 1);
	pthread_mutex_unlock(&g_cluster_mutex);
}

int dxcluster_is_running(void)
{
	return atomic_load(&g_cluster_running) ? 1 : 0;
}

int dxcluster_should_own_telnet(int display_mode, int show_cluster, int net_running,
				int is_coordinator, int coord_has_share, int peers_want)
{
	if (display_mode) return 0;
	if (!show_cluster && peers_want <= 0) return 0;
	if (!net_running) return show_cluster ? 1 : 0;
	if (!coord_has_share) return show_cluster ? 1 : 0;
	if (!is_coordinator) return 0;
	return (show_cluster || peers_want > 0) ? 1 : 0;
}

int64_t dxcluster_telnet_start_wait_ms(int net_on, int peer_count,
				       int64_t now_ms, int64_t net_t0_ms,
				       int64_t peers_seen_ms)
{
	int64_t remain;

	if (!net_on)
		return 0;
	if (peer_count <= 0) {
		if (net_t0_ms <= 0)
			return CLUSTER_SHARE_DISCOVERY_DELAY_MS;
		remain = net_t0_ms + (int64_t)CLUSTER_SHARE_DISCOVERY_DELAY_MS - now_ms;
		return remain > 0 ? remain : 0;
	}
	if (peers_seen_ms <= 0)
		peers_seen_ms = now_ms;
	remain = peers_seen_ms + (int64_t)CLUSTER_HANDOFF_DELAY_MS - now_ms;
	return remain > 0 ? remain : 0;
}

int dxcluster_lan_echo_is_dup(const char *call, double freq_khz, const char *spotter,
			      const char *prev_call, double prev_freq, const char *prev_spotter,
			      time_t prev_at, time_t now)
{
	if (!call || !prev_call || !prev_call[0] || prev_at == 0) return 0;
	if (strcmp(call, prev_call) != 0) return 0;
	if (strcmp(spotter ? spotter : "", prev_spotter ? prev_spotter : "") != 0) return 0;
	double d = freq_khz - prev_freq;
	if (d < 0) d = -d;
	if (d > 0.05) return 0;
	double age = difftime(now, prev_at);
	return (age >= 0.0 && age <= 2.0) ? 1 : 0;
}

void dxcluster_note_lan_spot(const char *call, double freq_khz, const char *spotter,
			     const char *comment, const char *time_str, const char *band)
{
	add_spot_internal(call, freq_khz, spotter, comment, time_str, 0, 0, band);
}

int dxcluster_peek_lan_spot(DxSpot *out)
{
	if (!out) return 0;
	pthread_mutex_lock(&g_cluster_mutex);
	if (g_lan_out_count <= 0) {
		pthread_mutex_unlock(&g_cluster_mutex);
		return 0;
	}
	*out = g_lan_out[0];
	pthread_mutex_unlock(&g_cluster_mutex);
	return 1;
}

int dxcluster_pop_lan_spot(DxSpot *out)
{
	if (!out) return 0;
	pthread_mutex_lock(&g_cluster_mutex);
	if (g_lan_out_count <= 0) {
		pthread_mutex_unlock(&g_cluster_mutex);
		return 0;
	}
	*out = g_lan_out[0];
	g_lan_out_count--;
	if (g_lan_out_count > 0) {
		memmove(&g_lan_out[0], &g_lan_out[1], (size_t)g_lan_out_count * sizeof(DxSpot));
	}
	pthread_mutex_unlock(&g_cluster_mutex);
	return 1;
}

void dxcluster_get_endpoint(char *host, size_t host_sz, int *port)
{
	pthread_mutex_lock(&g_cluster_mutex);
	if (host && host_sz > 0) copy_str(host, host_sz, g_cluster_host);
	if (port) *port = g_cluster_port;
	pthread_mutex_unlock(&g_cluster_mutex);
}

void dxcluster_set_lan_link(int up, const char *host, int port)
{
	pthread_mutex_lock(&g_cluster_mutex);
	if (up) {
		g_lan_up = 1;
		g_lan_handoff = 0;
		if (host) copy_str(g_lan_host, sizeof(g_lan_host), host);
		g_lan_port = port;
	} else {
		if (g_lan_up) g_lan_handoff = 1;
		g_lan_up = 0;
	}
	atomic_fetch_add(&g_cluster_gen, 1);
	pthread_mutex_unlock(&g_cluster_mutex);
}

void dxcluster_set_lan_handoff(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	g_lan_up = 0;
	g_lan_handoff = 1;
	atomic_fetch_add(&g_cluster_gen, 1);
	pthread_mutex_unlock(&g_cluster_mutex);
}

void dxcluster_clear_lan_link(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	g_lan_up = 0;
	g_lan_handoff = 0;
	g_lan_host[0] = '\0';
	g_lan_port = 0;
	atomic_fetch_add(&g_cluster_gen, 1);
	pthread_mutex_unlock(&g_cluster_mutex);
}

int dxcluster_lan_is_up(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	int up = g_lan_up;
	pthread_mutex_unlock(&g_cluster_mutex);
	return up;
}

int dxcluster_lan_is_handoff(void)
{
	pthread_mutex_lock(&g_cluster_mutex);
	int h = g_lan_handoff;
	pthread_mutex_unlock(&g_cluster_mutex);
	return h;
}

void dxcluster_get_lan_endpoint(char *host, size_t host_sz, int *port)
{
	pthread_mutex_lock(&g_cluster_mutex);
	if (host && host_sz > 0) copy_str(host, host_sz, g_lan_host);
	if (port) *port = g_lan_port;
	pthread_mutex_unlock(&g_cluster_mutex);
}
