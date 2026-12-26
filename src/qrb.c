/**
 * @file qrb.c
 * @brief Implementation av Maidenhead-lokatorberäkning, OpenStreetMap-geokodning och QRB-avstånd.
 */

#include "qrb.h"
#include "contest.h"
#include "db.h"
#include "util.h"
#include <ctype.h>
#include <curl/curl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Cache för QTH -> geografiska koordinater så att inte onödiga HTTP-anrop görs */
typedef struct {
	char qth[64];
	double lat;
	double lon;
	int valid;
} QthCoordCache;

static QthCoordCache g_qth_cache[64];
static size_t g_qth_cache_count = 0;
static pthread_mutex_t g_qth_mutex = PTHREAD_MUTEX_INITIALIZER;
static int64_t g_qth_net_backoff_until_ms = 0;

/* Bakgrundstråd för asynkron QTH-geokodning så UI-tråden aldrig fryser */
#define QRB_GEO_QUEUE_CAP 8
static char g_geo_queue[QRB_GEO_QUEUE_CAP][64];
static int g_geo_q_head = 0;
static int g_geo_q_tail = 0;
static int g_geo_q_count = 0;
static char g_geo_in_flight[64] = "";
static pthread_t g_geo_thread;
static int g_geo_thread_started = 0;
static pthread_cond_t g_geo_cond = PTHREAD_COND_INITIALIZER;
static atomic_int g_geo_stop = 0;
static atomic_int g_geo_updated = 0;

static int64_t qrb_now_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
	}
	return 0;
}

static int qrb_curl_xferinfo_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
				curl_off_t ultotal, curl_off_t ulnow)
{
	(void)clientp; (void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
	return atomic_load(&g_geo_stop) ? 1 : 0;
}

/**
 * @brief Kontrollerar om en sträng är en giltig och komplett Maidenhead-lokator (4, 6 eller 8 tecken).
 * Exempel: "JO89" (4 tecken), "JO89xi" (6 tecken) eller "JO89xi12" (8 tecken).
 * @param loc Lokatorsträng.
 * @return 4, 6 eller 8 vid giltig lokator, annars 0.
 */
int is_valid_locator(const char *loc)
{
	if (loc == NULL) return 0;
	while (*loc == ' ' || *loc == '\t') loc++;
	size_t len = strlen(loc);
	while (len > 0 && (loc[len - 1] == ' ' || loc[len - 1] == '\t' || loc[len - 1] == '\r' || loc[len - 1] == '\n')) len--;
	if (len != 4 && len != 6 && len != 8) return 0;

	char l0 = (char)toupper((unsigned char)loc[0]);
	char l1 = (char)toupper((unsigned char)loc[1]);
	char l2 = loc[2];
	char l3 = loc[3];

	if (l0 < 'A' || l0 > 'R' || l1 < 'A' || l1 > 'R') return 0;
	if (!isdigit((unsigned char)l2) || !isdigit((unsigned char)l3)) return 0;

	if (len >= 6) {
		char l4 = (char)toupper((unsigned char)loc[4]);
		char l5 = (char)toupper((unsigned char)loc[5]);
		if (l4 < 'A' || l4 > 'X' || l5 < 'A' || l5 > 'X') return 0;
	}
	if (len == 8) {
		if (!isdigit((unsigned char)loc[6]) || !isdigit((unsigned char)loc[7])) return 0;
	}
	return (int)len;
}

/**
 * @brief Konverterar Maidenhead-lokator (4, 6 eller 8 tecken) till latitud och longitud i decimalgrader.
 * Punkten placeras i centrum av rutan.
 * @param loc Lokatorsträng.
 * @param lat_out Pekare till variabel för latitud.
 * @param lon_out Pekare till variabel för longitud.
 * @return 1 om giltig lokator, annars 0.
 */
int locator_to_latlon(const char *loc, double *lat_out, double *lon_out)
{
	int vlen = is_valid_locator(loc);
	if (!vlen) return 0;

	while (*loc == ' ' || *loc == '\t') loc++;
	char l0 = (char)toupper((unsigned char)loc[0]);
	char l1 = (char)toupper((unsigned char)loc[1]);
	char l2 = loc[2];
	char l3 = loc[3];

	double lon = (l0 - 'A') * 20.0 - 180.0 + (l2 - '0') * 2.0;
	double lat = (l1 - 'A') * 10.0 - 90.0 + (l3 - '0') * 1.0;

	if (vlen == 8) {
		char l4 = (char)toupper((unsigned char)loc[4]);
		char l5 = (char)toupper((unsigned char)loc[5]);
		lon += (l4 - 'A') * (5.0 / 60.0) + (loc[6] - '0') * (0.5 / 60.0) + (0.25 / 60.0);
		lat += (l5 - 'A') * (2.5 / 60.0) + (loc[7] - '0') * (0.25 / 60.0) + (0.125 / 60.0);
	} else if (vlen == 6) {
		char l4 = (char)toupper((unsigned char)loc[4]);
		char l5 = (char)toupper((unsigned char)loc[5]);
		lon += (l4 - 'A') * (5.0 / 60.0) + (2.5 / 60.0);
		lat += (l5 - 'A') * (2.5 / 60.0) + (1.25 / 60.0);
	} else {
		lon += 1.0;
		lat += 0.5;
	}

	if (lat_out) *lat_out = lat;
	if (lon_out) *lon_out = lon;
	return 1;
}

/**
 * @brief Beräknar storcirkelavstånd (haversine-formeln) i kilometer mellan två geografiska punkter.
 * @param lat1 Latitud punkt 1 (grader).
 * @param lon1 Longitud punkt 1 (grader).
 * @param lat2 Latitud punkt 2 (grader).
 * @param lon2 Longitud punkt 2 (grader).
 * @return Avståndet i kilometer.
 */
double calculate_distance_km(double lat1, double lon1, double lat2, double lon2)
{
	double rad = M_PI / 180.0;
	double dlat = (lat2 - lat1) * rad;
	double dlon = (lon2 - lon1) * rad;
	double rlat1 = lat1 * rad;
	double rlat2 = lat2 * rad;

	double a = sin(dlat / 2.0) * sin(dlat / 2.0) +
		cos(rlat1) * cos(rlat2) * sin(dlon / 2.0) * sin(dlon / 2.0);
	if (a < 0.0) a = 0.0;
	if (a > 1.0) a = 1.0;
	double c = 2.0 * atan2(sqrt(a), sqrt(1.0 - a));
	return 6371.0 * c;
}

/**
 * @brief Beräknar storcirkelbäring (azimuth i grader, 0-359) från punkt 1 till punkt 2.
 * @param lat1 Latitud punkt 1 (grader).
 * @param lon1 Longitud punkt 1 (grader).
 * @param lat2 Latitud punkt 2 (grader).
 * @param lon2 Longitud punkt 2 (grader).
 * @return Bäring i hela grader (0-359).
 */
double calculate_bearing_deg(double lat1, double lon1, double lat2, double lon2)
{
	double rad = M_PI / 180.0;
	double rlat1 = lat1 * rad;
	double rlat2 = lat2 * rad;
	double dlon = (lon2 - lon1) * rad;

	double y = sin(dlon) * cos(rlat2);
	double x = cos(rlat1) * sin(rlat2) - sin(rlat1) * cos(rlat2) * cos(dlon);
	double b = atan2(y, x) * (180.0 / M_PI);
	double deg = fmod(b + 360.0, 360.0);
	return deg;
}

/**
 * @brief Slår upp koordinater i minnescachen för orter (QTH).
 * @param qth Ortens namn.
 * @param lat Pekare för latitud.
 * @param lon Pekare för longitud.
 * @return 1 om träff, 0 om känd ogiltig, -1 om saknas i cachen.
 */
static int lookup_qth_cache(const char *qth, double *lat, double *lon)
{
	for (size_t i = 0; i < g_qth_cache_count; ++i) {
		if (strcasecmp(g_qth_cache[i].qth, qth) == 0) {
			if (g_qth_cache[i].valid) {
				*lat = g_qth_cache[i].lat;
				*lon = g_qth_cache[i].lon;
				return 1;
			}
			return 0;
		}
	}
	return -1;
}

/**
 * @brief Sparar en orts koordinater i minnescachen.
 * @param qth Ortens namn.
 * @param lat Latitud.
 * @param lon Longitud.
 * @param valid 1 om giltiga koordinater, 0 om ingen träff.
 */
static void store_qth_cache(const char *qth, double lat, double lon, int valid)
{
	for (size_t i = 0; i < g_qth_cache_count; ++i) {
		if (strcasecmp(g_qth_cache[i].qth, qth) == 0) {
			g_qth_cache[i].lat = lat;
			g_qth_cache[i].lon = lon;
			g_qth_cache[i].valid = valid;
			return;
		}
	}
	static size_t g_qth_cache_next = 0;
	size_t cap = sizeof(g_qth_cache) / sizeof(g_qth_cache[0]);
	size_t slot;
	if (g_qth_cache_count < cap) {
		slot = g_qth_cache_count++;
	} else {
		slot = g_qth_cache_next;
		g_qth_cache_next = (g_qth_cache_next + 1) % cap;
	}
	copy_str(g_qth_cache[slot].qth, sizeof(g_qth_cache[0].qth), qth);
	g_qth_cache[slot].lat = lat;
	g_qth_cache[slot].lon = lon;
	g_qth_cache[slot].valid = valid;
}

/**
 * @brief Ogiltigförklarar geokodningscachen för angivet QTH (eller hela cachen om qth är NULL/tom).
 * @param qth Ortsnamn att rensa, eller NULL/"" för att tömma hela cachen.
 */
void invalidate_qth_cache(const char *qth)
{
	pthread_mutex_lock(&g_qth_mutex);
	g_qth_net_backoff_until_ms = 0;
	if (qth == NULL || qth[0] == '\0') {
		g_qth_cache_count = 0;
		pthread_mutex_unlock(&g_qth_mutex);
		return;
	}
	while (*qth == ' ' || *qth == '\t') qth++;
	for (size_t i = 0; i < g_qth_cache_count; ) {
		if (strcasecmp(g_qth_cache[i].qth, qth) == 0) {
			for (size_t j = i; j + 1 < g_qth_cache_count; ++j) {
				g_qth_cache[j] = g_qth_cache[j + 1];
			}
			g_qth_cache_count--;
		} else {
			++i;
		}
	}
	pthread_mutex_unlock(&g_qth_mutex);
}

static int geocode_qth_osm(const char *qth, double *lat_out, double *lon_out);

static void *qrb_geo_worker_fn(void *arg)
{
	(void)arg;
	while (!atomic_load(&g_geo_stop)) {
		char job[64] = "";
		pthread_mutex_lock(&g_qth_mutex);
		while (!atomic_load(&g_geo_stop) && g_geo_q_count == 0) {
			pthread_cond_wait(&g_geo_cond, &g_qth_mutex);
		}
		if (atomic_load(&g_geo_stop)) {
			pthread_mutex_unlock(&g_qth_mutex);
			break;
		}
		copy_str(job, sizeof(job), g_geo_queue[g_geo_q_head]);
		g_geo_q_head = (g_geo_q_head + 1) % QRB_GEO_QUEUE_CAP;
		g_geo_q_count--;
		copy_str(g_geo_in_flight, sizeof(g_geo_in_flight), job);
		pthread_mutex_unlock(&g_qth_mutex);

		double lat = 0.0, lon = 0.0;
		if (geocode_qth_osm(job, &lat, &lon)) {
			atomic_store(&g_geo_updated, 1);
		}

		pthread_mutex_lock(&g_qth_mutex);
		g_geo_in_flight[0] = '\0';
		pthread_mutex_unlock(&g_qth_mutex);
	}
	return NULL;
}

static int geocode_qth_cached_or_queue(const char *qth, double *lat_out, double *lon_out)
{
	if (qth == NULL || qth[0] == '\0') return 0;
	while (*qth == ' ' || *qth == '\t') qth++;
	if (qth[0] == '\0') return 0;

	pthread_mutex_lock(&g_qth_mutex);
	double clat = 0.0, clon = 0.0;
	int cstatus = lookup_qth_cache(qth, &clat, &clon);
	if (cstatus == 1) {
		pthread_mutex_unlock(&g_qth_mutex);
		*lat_out = clat;
		*lon_out = clon;
		return 1;
	} else if (cstatus == 0) {
		pthread_mutex_unlock(&g_qth_mutex);
		return 0;
	}

	/* Om vi nyligen haft nätverksfel/offline, undvik att köa nya anrop under backoff-perioden */
	int64_t now = qrb_now_ms();
	if (atomic_load(&g_geo_stop) || (g_qth_net_backoff_until_ms > 0 && now < g_qth_net_backoff_until_ms)) {
		pthread_mutex_unlock(&g_qth_mutex);
		return 0;
	}

	/* Undvik dubbletter i kö eller pågående jobb */
	int already = (g_geo_in_flight[0] != '\0' && strcasecmp(g_geo_in_flight, qth) == 0);
	for (int i = 0; !already && i < g_geo_q_count; ++i) {
		int idx = (g_geo_q_head + i) % QRB_GEO_QUEUE_CAP;
		if (strcasecmp(g_geo_queue[idx], qth) == 0) already = 1;
	}
	if (!already && g_geo_q_count < QRB_GEO_QUEUE_CAP) {
		copy_str(g_geo_queue[g_geo_q_tail], sizeof(g_geo_queue[0]), qth);
		g_geo_q_tail = (g_geo_q_tail + 1) % QRB_GEO_QUEUE_CAP;
		g_geo_q_count++;
		if (!g_geo_thread_started) {
			if (pthread_create(&g_geo_thread, NULL, qrb_geo_worker_fn, NULL) == 0) {
				g_geo_thread_started = 1;
			}
		}
		pthread_cond_signal(&g_geo_cond);
	}
	pthread_mutex_unlock(&g_qth_mutex);
	return 0;
}

int qrb_poll_geocode_update(void)
{
	return atomic_exchange(&g_geo_updated, 0);
}

void qrb_signal_stop(void)
{
	atomic_store(&g_geo_stop, 1);
	pthread_mutex_lock(&g_qth_mutex);
	pthread_cond_broadcast(&g_geo_cond);
	pthread_mutex_unlock(&g_qth_mutex);
}

void qrb_cleanup(void)
{
	qrb_signal_stop();
	pthread_t thr;
	int started = 0;
	pthread_mutex_lock(&g_qth_mutex);
	if (g_geo_thread_started) {
		thr = g_geo_thread;
		g_geo_thread_started = 0;
		started = 1;
	}
	g_geo_q_head = g_geo_q_tail = g_geo_q_count = 0;
	pthread_mutex_unlock(&g_qth_mutex);
	if (started) {
		pthread_join(thr, NULL);
	}
	atomic_store(&g_geo_stop, 0);
}

/**
 * @brief Slår upp koordinater för en ort (QTH) via OpenStreetMap Nominatim API.
 * @param qth Ortens namn.
 * @param lat_out Pekare till målvariabel för latitud.
 * @param lon_out Pekare till målvariabel för longitud.
 * @return 1 om koordinater hittades, annars 0.
 */
static int geocode_qth_osm(const char *qth, double *lat_out, double *lon_out)
{
	if (qth == NULL || qth[0] == '\0' || lat_out == NULL || lon_out == NULL) return 0;
	while (*qth == ' ' || *qth == '\t') qth++;
	if (qth[0] == '\0') return 0;

	double clat = 0, clon = 0;
	pthread_mutex_lock(&g_qth_mutex);
	int cstatus = lookup_qth_cache(qth, &clat, &clon);
	int64_t now = qrb_now_ms();
	int in_backoff = (g_qth_net_backoff_until_ms > 0 && now < g_qth_net_backoff_until_ms);
	pthread_mutex_unlock(&g_qth_mutex);

	if (cstatus == 1) {
		*lat_out = clat;
		*lon_out = clon;
		return 1;
	} else if (cstatus == 0 || in_backoff || atomic_load(&g_geo_stop)) {
		return 0;
	}

	CURL *curl = curl_easy_init();
	if (!curl) return 0;

	char *escaped = curl_easy_escape(curl, qth, 0);
	if (!escaped) {
		curl_easy_cleanup(curl);
		return 0;
	}

	char url[512];
	snprintf(url, sizeof(url), "https://nominatim.openstreetmap.org/search?q=%s&format=json&limit=1", escaped);
	curl_free(escaped);

	CurlBuf buf = {NULL, 0};
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, APP_PROGRAM_ID "-uei/" APP_VERSION " (amateur radio log; contact: sm5uei@avitec.se)");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 3L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 2L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, qrb_curl_xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

	CURLcode res = curl_easy_perform(curl);
	long http_code = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
	curl_easy_cleanup(curl);

	int found = 0;
	int net_ok = (res == CURLE_OK && http_code == 200 && buf.data != NULL);
	if (net_ok) {
		char *lat_str = strstr(buf.data, "\"lat\":\"");
		char *lon_str = strstr(buf.data, "\"lon\":\"");
		if (lat_str && lon_str) {
			double lat_val = parse_double_c(lat_str + 7, NULL);
			double lon_val = parse_double_c(lon_str + 7, NULL);
			if (lat_val != 0.0 || lon_val != 0.0) {
				*lat_out = lat_val;
				*lon_out = lon_val;
				found = 1;
			}
		}
	}
	free(buf.data);

	pthread_mutex_lock(&g_qth_mutex);
	if (net_ok) {
		g_qth_net_backoff_until_ms = 0;
		store_qth_cache(qth, found ? *lat_out : 0.0, found ? *lon_out : 0.0, found);
	} else if (!atomic_load(&g_geo_stop)) {
		/* Offline/nätverksfel: pausa geokodning i 60 s så UI/tråd inte hamrar nätet */
		g_qth_net_backoff_until_ms = qrb_now_ms() + 60000LL;
	}
	pthread_mutex_unlock(&g_qth_mutex);
	return found;
}

/**
 * @brief Hämtar hemma-lokator för QRB: tävlingens portabla grid när Contest är aktivt.
 * @param my_st Stationsinställningar.
 * @param out Buffert som fylls med effektiv lokator.
 * @param out_sz Storlek på out.
 */
static void qrb_home_locator(const StationSettings *my_st, char *out, size_t out_sz)
{
	ContestState cs;
	const char *grid;

	if (out == NULL || out_sz == 0) return;
	out[0] = '\0';
	if (my_st == NULL) return;

	contest_state_init(&cs);
	if (db_is_open()) {
		char meta[32];
		if (db_get_meta("contest_enabled", meta, sizeof(meta)) == 1 && atoi(meta) == 1) {
			cs.enabled = 1;
			if (db_get_meta("contest_my_grid", cs.my_grid, sizeof(cs.my_grid)) != 1) {
				cs.my_grid[0] = '\0';
			}
		}
	}
	grid = cs.enabled ? contest_effective_grid(&cs, my_st) : my_st->gridsquare;
	copy_str(out, out_sz, grid ? grid : "");
}

/**
 * @brief Beräknar både QRB (avstånd i km) och QUJ (bäring i grader) mellan egen station och motstationen.
 * 1. Använder i första hand Maidenhead-lokator om motstationen har komplett lokator (4, 6 eller 8 tecken).
 * 2. Om lokator saknas och QTH finns, geokodas motstationens ort via OpenStreetMap.
 * @param my_st Min stations inställningar med lokator och/eller QTH.
 * @param target_qso Motstationens QSO-data med lokator och/eller QTH.
 * @param qrb_out Buffer för formaterat avstånd (t.ex. "342 km" eller "-"), eller NULL.
 * @param qrb_sz Storlek på qrb_out.
 * @param quj_out Buffer för formaterad bäring (t.ex. "145°" eller "-"), eller NULL.
 * @param quj_sz Storlek på quj_out.
 */
void compute_qrb_quj_str(const StationSettings *my_st, const QSO *target_qso,
			 char *qrb_out, size_t qrb_sz,
			 char *quj_out, size_t quj_sz)
{
	if (qrb_out && qrb_sz > 0) copy_str(qrb_out, qrb_sz, "-");
	if (quj_out && quj_sz > 0) copy_str(quj_out, quj_sz, "-");

	if (my_st == NULL || target_qso == NULL) return;

	double my_lat = 0, my_lon = 0;
	int have_my_pos = 0;
	char my_grid[16];

	qrb_home_locator(my_st, my_grid, sizeof(my_grid));
	if (locator_to_latlon(my_grid, &my_lat, &my_lon)) {
		have_my_pos = 1;
	} else if (my_st->qth[0] != '\0' && geocode_qth_cached_or_queue(my_st->qth, &my_lat, &my_lon)) {
		have_my_pos = 1;
	}
	if (!have_my_pos) return;

	double tg_lat = 0, tg_lon = 0;
	int have_tg_pos = 0;

	if (locator_to_latlon(target_qso->gridsquare, &tg_lat, &tg_lon)) {
		have_tg_pos = 1;
	} else if (target_qso->qth[0] != '\0') {
		if (geocode_qth_cached_or_queue(target_qso->qth, &tg_lat, &tg_lon)) {
			have_tg_pos = 1;
		}
	}
	if (!have_tg_pos) return;

	double dist_km = calculate_distance_km(my_lat, my_lon, tg_lat, tg_lon);
	if (qrb_out && qrb_sz > 0) {
		long rounded_km = (long)(dist_km + 0.5);
		if (rounded_km < 0) rounded_km = 0;
		snprintf(qrb_out, qrb_sz, "%ld km", rounded_km);
	}

	if (quj_out && quj_sz > 0) {
		if (dist_km < 0.05) {
			copy_str(quj_out, quj_sz, "-");
		} else {
			double b = calculate_bearing_deg(my_lat, my_lon, tg_lat, tg_lon);
			long deg = ((long)(b + 0.5)) % 360;
			if (deg < 0) deg += 360;
			snprintf(quj_out, quj_sz, "%ld°", deg);
		}
	}
}

/**
 * @brief Beräknar enbart formaterat avstånd (QRB) mellan egen station och motstation.
 */
void compute_qrb_str(const StationSettings *my_st, const QSO *target_qso, char *out, size_t out_sz)
{
	compute_qrb_quj_str(my_st, target_qso, out, out_sz, NULL, 0);
}

/**
 * @brief Beräknar enbart formaterad bäring (QUJ) mellan egen station och motstation.
 */
void compute_quj_str(const StationSettings *my_st, const QSO *target_qso, char *out, size_t out_sz)
{
	compute_qrb_quj_str(my_st, target_qso, NULL, 0, out, out_sz);
}

/**
 * @brief Uppdaterar QRB för ett enskilt QSO om det kan beräknas, och sparar till databasen om det ändrats.
 * @param my_st Min stations inställningar (innehåller egen lokator).
 * @param target_qso Motstationens QSO-post.
 * @return 1 om QRB beräknades och sparades, annars 0.
 */
int update_qso_qrb(const StationSettings *my_st, QSO *target_qso)
{
	if (my_st == NULL || target_qso == NULL) return 0;

	/* Om avstånd redan är sparat (ej tomt eller "-"), behöver vi inte göra något */
	if (target_qso->distance[0] != '\0' && strcmp(target_qso->distance, "-") != 0) {
		return 0;
	}

	double my_lat = 0, my_lon = 0;
	int have_my_pos = 0;
	char my_grid[16];

	qrb_home_locator(my_st, my_grid, sizeof(my_grid));
	if (locator_to_latlon(my_grid, &my_lat, &my_lon)) {
		have_my_pos = 1;
	} else if (my_st->qth[0] != '\0') {
		pthread_mutex_lock(&g_qth_mutex);
		int hit = lookup_qth_cache(my_st->qth, &my_lat, &my_lon);
		pthread_mutex_unlock(&g_qth_mutex);
		if (hit == 1) {
			have_my_pos = 1;
		}
	}
	if (!have_my_pos) return 0;

	double tg_lat = 0, tg_lon = 0;
	int have_tg_pos = 0;
	if (locator_to_latlon(target_qso->gridsquare, &tg_lat, &tg_lon)) {
		have_tg_pos = 1;
	} else if (target_qso->gridsquare[0] == '\0' && target_qso->qth[0] != '\0') {
		pthread_mutex_lock(&g_qth_mutex);
		int hit = lookup_qth_cache(target_qso->qth, &tg_lat, &tg_lon);
		pthread_mutex_unlock(&g_qth_mutex);
		if (hit == 1) {
			have_tg_pos = 1;
		}
	}
	if (!have_tg_pos) return 0;

	double dist_km = calculate_distance_km(my_lat, my_lon, tg_lat, tg_lon);
	long rounded_km = (long)(dist_km + 0.5);
	if (rounded_km < 0) rounded_km = 0;

	char dist_str[32];
	snprintf(dist_str, sizeof(dist_str), "%ld", rounded_km);

	if (strcmp(target_qso->distance, dist_str) != 0) {
		copy_str(target_qso->distance, sizeof(target_qso->distance), dist_str);
		if (db_is_open() && target_qso->id > 0) {
			db_update_distance(target_qso->id, dist_str);
		}
		return 1;
	}
	return 0;
}

/**
 * @brief Går igenom en logglista och beräknar saknade QRB-värden samt sparar dem till databasen.
 * @param my_st Min stations inställningar.
 * @param list Logglista vars poster kontrolleras och uppdateras.
 * @return Antal uppdaterade poster.
 */
int update_all_missing_qrbs(const StationSettings *my_st, QSOList *list)
{
	if (my_st == NULL || list == NULL || list->items == NULL) return 0;
	int in_tx = (db_is_open() && db_begin_transaction() == 0);
	int count = 0;
	for (size_t i = 0; i < list->count; ++i) {
		if (list->items[i].distance[0] == '\0' || strcmp(list->items[i].distance, "-") == 0) {
			if (update_qso_qrb(my_st, &list->items[i])) {
				count++;
			}
		}
	}
	if (in_tx) {
		if (db_commit_transaction() != 0) {
			db_rollback_transaction();
		}
	}
	return count;
}

/**
 * @brief Formaterar avstånd för visning i loggtabellens QRB-kolumn (t.ex. "344 km" eller "-").
 * @param qso QSO-post att formatera QRB för.
 * @param out Målbuffer.
 * @param out_sz Storlek på målbuffer.
 */
void format_qrb_display(const QSO *qso, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	copy_str(out, out_sz, "-");
	if (qso == NULL) return;

	if (qso->distance[0] != '\0' && strcmp(qso->distance, "-") != 0) {
		char *endp = NULL;
		long d = strtol(qso->distance, &endp, 10);
		if (endp != qso->distance && d >= 0) {
			snprintf(out, out_sz, "%ld", d);
		}
	}
}

/**
 * @brief Formaterar bäring för visning i loggtabellens QUJ-kolumn (t.ex. "145°" eller "-").
 * @param my_st Min stations inställningar.
 * @param qso QSO-post att formatera QUJ för.
 * @param out Målbuffer.
 * @param out_sz Storlek på målbuffer.
 */
void format_quj_display(const StationSettings *my_st, const QSO *qso, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	copy_str(out, out_sz, "-");
	if (my_st == NULL || qso == NULL) return;

	double my_lat = 0, my_lon = 0;
	int have_my_pos = 0;
	char my_grid[16];

	qrb_home_locator(my_st, my_grid, sizeof(my_grid));
	if (locator_to_latlon(my_grid, &my_lat, &my_lon)) {
		have_my_pos = 1;
	} else if (my_st->qth[0] != '\0') {
		pthread_mutex_lock(&g_qth_mutex);
		if (lookup_qth_cache(my_st->qth, &my_lat, &my_lon) == 1) {
			have_my_pos = 1;
		}
		pthread_mutex_unlock(&g_qth_mutex);
	}
	if (!have_my_pos) return;

	double tg_lat = 0, tg_lon = 0;
	int have_tg_pos = 0;
	if (locator_to_latlon(qso->gridsquare, &tg_lat, &tg_lon)) {
		have_tg_pos = 1;
	} else if (qso->qth[0] != '\0') {
		pthread_mutex_lock(&g_qth_mutex);
		if (lookup_qth_cache(qso->qth, &tg_lat, &tg_lon) == 1) {
			have_tg_pos = 1;
		}
		pthread_mutex_unlock(&g_qth_mutex);
	}
	if (!have_tg_pos) return;

	if (calculate_distance_km(my_lat, my_lon, tg_lat, tg_lon) < 0.05) {
		return;
	}

	double b = calculate_bearing_deg(my_lat, my_lon, tg_lat, tg_lon);
	long deg = ((long)(b + 0.5)) % 360;
	if (deg < 0) deg += 360;
	snprintf(out, out_sz, "%ld°", deg);
}
