/**
 * @file rig_cat_smeter.c
 * @brief S-meter och TX-effekt: kalibrering, peak-hold, brusgolv och textformat.
 *
 * Rena hjälpfunktioner. CAT-tråden äger mätvärdena och anropar dessa utan att
 * dela deras tillstånd.
 */

#include "rig_cat_internal.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief Normaliserar dB per S-enhet till giltigt steg (3 eller 6 dB).
 */
int norm_db_per_s(int db_per_s)
{
	return (db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
}

/**
 * @brief Normaliserar peak-hold återgångshastighet till 3 eller 6 dB/s.
 */
int norm_decay_db_sec(int decay_db_sec)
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
