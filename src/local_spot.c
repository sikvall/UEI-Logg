/**
 * @file local_spot.c
 * @brief Lokal spottinglista: 3 minuters highlight, 30 minuters livstid och LAN-kö.
 */

#include "local_spot.h"
#include "logg.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static DxSpot g_spots[MAX_LOCAL_SPOTS];
static int    g_spot_count = 0;
static DxSpot g_lan_out[64];
static int    g_lan_out_count = 0;
static unsigned int g_gen = 1;

static int compare_spots_freq_asc(const void *a, const void *b)
{
	const DxSpot *sa = (const DxSpot *)a;
	const DxSpot *sb = (const DxSpot *)b;

	if (sa->freq_khz < sb->freq_khz) return -1;
	if (sa->freq_khz > sb->freq_khz) return 1;
	return strcmp(sa->call, sb->call);
}

static void bump_gen(void)
{
	g_gen++;
	if (g_gen == 0) g_gen = 1;
}

static void sort_spots(void)
{
	if (g_spot_count > 1) {
		qsort(g_spots, (size_t)g_spot_count, sizeof(DxSpot), compare_spots_freq_asc);
	}
}

static void lan_publish(const DxSpot *s)
{
	if (!s) return;
	if (g_lan_out_count >= 64) {
		memmove(&g_lan_out[0], &g_lan_out[1], 63 * sizeof(DxSpot));
		g_lan_out_count = 63;
	}
	g_lan_out[g_lan_out_count++] = *s;
}

static int find_call(const char *call)
{
	int i;

	for (i = 0; i < g_spot_count; ++i) {
		if (strcmp(g_spots[i].call, call) == 0) return i;
	}
	return -1;
}

static void remove_at(int idx)
{
	if (idx < 0 || idx >= g_spot_count) return;
	if (idx + 1 < g_spot_count) {
		memmove(&g_spots[idx], &g_spots[idx + 1],
			(size_t)(g_spot_count - idx - 1) * sizeof(DxSpot));
	}
	g_spot_count--;
}

static time_t normalize_received_at(time_t received_at, time_t now)
{
	if (received_at <= 0) return now;
	if (received_at > now + 60) return now;
	return received_at;
}

static void fill_band(DxSpot *s, const char *band_override)
{
	if (band_override && band_override[0] != '\0') {
		copy_str(s->band, sizeof(s->band), band_override);
		return;
	}
	{
		const char *guessed = guess_band_from_mhz(s->freq_khz / 1000.0);
		if (guessed && guessed[0] != '\0') {
			copy_str(s->band, sizeof(s->band), guessed);
		} else {
			snprintf(s->band, sizeof(s->band), "%.0f kHz", s->freq_khz);
		}
	}
}

static void add_internal(const char *call, double freq_khz, const char *spotter,
			 const char *comment, const char *time_str, const char *band,
			 time_t received_at, int publish_lan)
{
	char clean_call[32];
	time_t now = time(NULL);
	time_t stamp;
	int existing;
	int target;
	DxSpot *s;

	if (!call || call[0] == '\0' || freq_khz <= 0.0) return;

	copy_str(clean_call, sizeof(clean_call), call);
	trim_str(clean_call);
	to_upper_str(clean_call);
	if (clean_call[0] == '\0') return;

	stamp = normalize_received_at(received_at, now);
	if (difftime(now, stamp) > (double)LOCAL_SPOT_TTL_SEC) return;

	existing = find_call(clean_call);
	if (existing >= 0 && g_spots[existing].received_at > stamp && !publish_lan) {
		return;
	}

	target = existing;
	if (target < 0) {
		if (g_spot_count < MAX_LOCAL_SPOTS) {
			target = g_spot_count++;
		} else {
			int oldest = 0;
			int i;
			for (i = 1; i < g_spot_count; ++i) {
				if (g_spots[i].received_at < g_spots[oldest].received_at) {
					oldest = i;
				}
			}
			target = oldest;
		}
	}

	s = &g_spots[target];
	memset(s, 0, sizeof(*s));
	copy_str(s->call, sizeof(s->call), clean_call);
	s->freq_khz = freq_khz;
	fill_band(s, band);
	copy_str(s->spotter, sizeof(s->spotter), spotter ? spotter : "");
	copy_str(s->comment, sizeof(s->comment), comment ? comment : "");
	if (time_str && time_str[0] != '\0') {
		copy_str(s->time_str, sizeof(s->time_str), time_str);
	} else {
		struct tm tmv;
		if (gmtime_r(&stamp, &tmv) != NULL) {
			strftime(s->time_str, sizeof(s->time_str), "%H%MZ", &tmv);
		}
	}
	s->received_at = stamp;
	s->respotted = (existing >= 0) ? 1 : 0;
	sort_spots();
	if (publish_lan) {
		int i;
		DxSpot published = *s;
		for (i = 0; i < g_spot_count; ++i) {
			if (strcmp(g_spots[i].call, clean_call) == 0) {
				published = g_spots[i];
				break;
			}
		}
		lan_publish(&published);
	}
	bump_gen();
}

void local_spot_init(void)
{
	g_spot_count = 0;
	g_lan_out_count = 0;
	bump_gen();
}

void local_spot_add(const char *call, double freq_khz, const char *spotter,
		    const char *comment, const char *time_str)
{
	add_internal(call, freq_khz, spotter, comment, time_str, NULL, time(NULL), 1);
}

void local_spot_note_lan(const char *call, double freq_khz, const char *spotter,
			 const char *comment, const char *time_str, const char *band,
			 time_t received_at)
{
	add_internal(call, freq_khz, spotter, comment, time_str, band, received_at, 0);
}

int local_spot_pop_lan(DxSpot *out)
{
	if (!out || g_lan_out_count <= 0) return 0;
	*out = g_lan_out[0];
	g_lan_out_count--;
	if (g_lan_out_count > 0) {
		memmove(&g_lan_out[0], &g_lan_out[1], (size_t)g_lan_out_count * sizeof(DxSpot));
	}
	return 1;
}

/**
 * @brief Jämför två bandnamn efter visningsnormalisering.
 * @return 1 om banden är samma, annars 0.
 */
static int bands_equal(const char *a, const char *b)
{
	char na[16];
	char nb[16];

	if (!a || a[0] == '\0' || !b || b[0] == '\0')
		return 0;
	format_band_display(a, na, sizeof(na));
	format_band_display(b, nb, sizeof(nb));
	return strcasecmp(na, nb) == 0;
}

static int band_matches(const DxSpot *spot, const char *band_filter)
{
	if (!band_filter || band_filter[0] == '\0')
		return 1;
	return bands_equal(spot->band, band_filter);
}

int local_spot_get_spots(DxSpot *out_spots, int max_out, const char *band_filter,
			 const QSOList *log_list, int contest_mode, int *out_count)
{
	int match = 0;
	int i;
	time_t now = time(NULL);

	if (!out_spots || max_out <= 0 || !out_count) return -1;
	local_spot_expire(now);
	if (!contest_mode)
		local_spot_drop_logged(log_list);

	for (i = 0; i < g_spot_count && match < max_out; ++i) {
		if (!band_matches(&g_spots[i], band_filter)) continue;
		out_spots[match++] = g_spots[i];
	}
	*out_count = match;
	return 0;
}

int local_spot_get_live(DxSpot *out_spots, int max_out, int *out_count)
{
	int match = 0;
	int i;
	time_t now = time(NULL);

	if (!out_spots || max_out <= 0 || !out_count) return -1;
	local_spot_expire(now);
	for (i = 0; i < g_spot_count && match < max_out; ++i) {
		out_spots[match++] = g_spots[i];
	}
	*out_count = match;
	return 0;
}

int local_spot_is_new(const DxSpot *spot, time_t now)
{
	double age;

	if (!spot) return 0;
	age = difftime(now, spot->received_at);
	if (age < 0.0 || age > (double)LOCAL_SPOT_HIGHLIGHT_SEC) return 0;
	return 1;
}

/**
 * @brief Tolkar QSO-datum och UTC-tid till Unix-tid.
 * @return Unix-tid, eller 0 om datum eller tid saknas eller är ogiltig.
 */
static time_t qso_time_utc(const QSO *q)
{
	int year = 0, mon = 0, day = 0;
	int hour = 0, min = 0, sec = 0;
	struct tm tm_utc;

	if (!q || q->date[0] == '\0' || q->time_utc[0] == '\0')
		return 0;
	if (sscanf(q->date, "%d-%d-%d", &year, &mon, &day) != 3) {
		if (sscanf(q->date, "%4d%2d%2d", &year, &mon, &day) != 3)
			return 0;
	}
	if (strchr(q->time_utc, ':') != NULL) {
		if (sscanf(q->time_utc, "%d:%d:%d", &hour, &min, &sec) < 2)
			return 0;
	} else if (strlen(q->time_utc) >= 4) {
		if (sscanf(q->time_utc, "%2d%2d", &hour, &min) != 2)
			return 0;
	} else {
		return 0;
	}

	memset(&tm_utc, 0, sizeof(tm_utc));
	tm_utc.tm_year = year - 1900;
	tm_utc.tm_mon = mon - 1;
	tm_utc.tm_mday = day;
	tm_utc.tm_hour = hour;
	tm_utc.tm_min = min;
	tm_utc.tm_sec = sec;
	return timegm(&tm_utc);
}

/**
 * @brief Senaste loggade UTC-tid för en signal på ett visst band.
 * @return Unix-tid, eller 0 om signalen saknas på bandet eller tiden inte kan tolkas.
 */
static time_t latest_qso_time_for_call_on_band(const QSOList *log_list,
					      const char *call, const char *band)
{
	time_t latest = 0;
	size_t i;

	if (!log_list || !call || call[0] == '\0' || !band || band[0] == '\0')
		return 0;
	for (i = 0; i < log_list->count; ++i) {
		time_t t;

		if (strcasecmp(log_list->items[i].call, call) != 0)
			continue;
		if (!bands_equal(log_list->items[i].band, band))
			continue;
		t = qso_time_utc(&log_list->items[i]);
		if (t > latest)
			latest = t;
	}
	return latest;
}

int local_spot_forget_call(const char *call, const char *band)
{
	char clean[32];
	int idx;

	if (!call || call[0] == '\0')
		return 0;
	copy_str(clean, sizeof(clean), call);
	trim_str(clean);
	to_upper_str(clean);
	idx = find_call(clean);
	if (idx < 0)
		return 0;
	if (!bands_equal(g_spots[idx].band, band))
		return 0;
	remove_at(idx);
	bump_gen();
	return 1;
}

int local_spot_drop_logged(const QSOList *log_list)
{
	int removed = 0;
	int i = 0;

	if (!log_list) return 0;
	while (i < g_spot_count) {
		time_t latest = latest_qso_time_for_call_on_band(log_list, g_spots[i].call,
								g_spots[i].band);

		/* En tidigare körning, även på samma band, lämnar spotten kvar så att
		 * den kan gråas. QSO-tiden lagras som HH:MM, så hela QSO-minuten
		 * räknas: spotten tas bort när QSO-minutens slut är efter mottagningen.
		 * Ett QSO från föregående minut lämnar spotten kvar. Annat band
		 * lämnar spotten synlig. */
		if (latest > 0 && latest + 60 > g_spots[i].received_at) {
			remove_at(i);
			removed++;
			continue;
		}
		i++;
	}
	if (removed > 0) bump_gen();
	return removed;
}

int local_spot_expire(time_t now)
{
	int removed = 0;
	int i = 0;

	while (i < g_spot_count) {
		if (difftime(now, g_spots[i].received_at) > (double)LOCAL_SPOT_TTL_SEC) {
			remove_at(i);
			removed++;
			continue;
		}
		i++;
	}
	if (removed > 0) bump_gen();
	return removed;
}

void local_spot_clear(void)
{
	g_spot_count = 0;
	g_lan_out_count = 0;
	bump_gen();
}

unsigned int local_spot_get_generation(void)
{
	return g_gen;
}
