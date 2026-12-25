/**
 * @file space_weather.c
 * @brief Implementation av asynkron hämtning och tolkning av rymdvädersdata från JSON-API:t på https://hf.avitec.se/api/all.
 */

#include "space_weather.h"
#include "util.h"
#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define SW_URL "https://hf.avitec.se/api/all"
#define SW_REFRESH_INTERVAL_SEC 600 /* Uppdatera var 10:e minut */
#define SW_JSON_MAX_DEPTH 64

static SpaceWeatherData g_sw_data;
static pthread_mutex_t g_sw_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_sw_cond;
static int g_sw_cond_inited = 0;
static int g_sw_cond_monotonic = 0;
static pthread_t g_sw_thread;
static int g_sw_thread_started = 0;
static _Atomic int g_sw_running = 0;
static int g_sw_trigger = 0;

/**
 * @brief libcurl-progresscallback som avbryter pågående rymdvädershämtning vid nedstängning.
 */
static int sw_xferinfo_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
			  curl_off_t ultotal, curl_off_t ulnow)
{
	(void)clientp;
	(void)dltotal;
	(void)dlnow;
	(void)ultotal;
	(void)ulnow;
	return !atomic_load(&g_sw_running) ? 1 : 0;
}

/* ========================================================================= */
/* Minimal RFC 8259 JSON-navigering (utan externa bibliotek)                 */
/* ========================================================================= */

static const char *json_skip_ws(const char *p)
{
	if (p == NULL) return NULL;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
		p++;
	}
	return p;
}

static const char *json_skip_string(const char *p)
{
	if (p == NULL || *p != '"') return NULL;
	p++;
	while (*p != '\0') {
		if (*p == '\\') {
			p++;
			if (*p == '\0') return NULL;
			p++;
		} else if (*p == '"') {
			return p + 1;
		} else {
			p++;
		}
	}
	return NULL;
}

static const char *json_skip_value(const char *p, int depth);

static const char *json_skip_object(const char *p, int depth)
{
	if (p == NULL || *p != '{' || depth > SW_JSON_MAX_DEPTH) return NULL;
	p = json_skip_ws(p + 1);
	if (*p == '}') return p + 1;

	while (*p != '\0') {
		p = json_skip_string(p);
		if (p == NULL) return NULL;
		p = json_skip_ws(p);
		if (*p != ':') return NULL;
		p = json_skip_ws(p + 1);
		p = json_skip_value(p, depth + 1);
		if (p == NULL) return NULL;
		p = json_skip_ws(p);
		if (*p == ',') {
			p = json_skip_ws(p + 1);
		} else if (*p == '}') {
			return p + 1;
		} else {
			return NULL;
		}
	}
	return NULL;
}

static const char *json_skip_array(const char *p, int depth)
{
	if (p == NULL || *p != '[' || depth > SW_JSON_MAX_DEPTH) return NULL;
	p = json_skip_ws(p + 1);
	if (*p == ']') return p + 1;

	while (*p != '\0') {
		p = json_skip_value(p, depth + 1);
		if (p == NULL) return NULL;
		p = json_skip_ws(p);
		if (*p == ',') {
			p = json_skip_ws(p + 1);
		} else if (*p == ']') {
			return p + 1;
		} else {
			return NULL;
		}
	}
	return NULL;
}

static const char *json_skip_number(const char *p)
{
	if (p == NULL) return NULL;
	if (*p == '-') p++;
	if (!isdigit((unsigned char)*p)) return NULL;
	while (isdigit((unsigned char)*p)) p++;
	if (*p == '.') {
		p++;
		if (!isdigit((unsigned char)*p)) return NULL;
		while (isdigit((unsigned char)*p)) p++;
	}
	if (*p == 'e' || *p == 'E') {
		p++;
		if (*p == '+' || *p == '-') p++;
		if (!isdigit((unsigned char)*p)) return NULL;
		while (isdigit((unsigned char)*p)) p++;
	}
	return p;
}

static const char *json_skip_value(const char *p, int depth)
{
	if (p == NULL || depth > SW_JSON_MAX_DEPTH) return NULL;
	p = json_skip_ws(p);
	if (*p == '{') return json_skip_object(p, depth);
	if (*p == '[') return json_skip_array(p, depth);
	if (*p == '"') return json_skip_string(p);
	if (*p == '-' || isdigit((unsigned char)*p)) return json_skip_number(p);
	if (strncmp(p, "true", 4) == 0) return p + 4;
	if (strncmp(p, "false", 5) == 0) return p + 5;
	if (strncmp(p, "null", 4) == 0) return p + 4;
	return NULL;
}

static int json_parse_string(const char *p, char *out, size_t out_sz)
{
	if (p == NULL || out == NULL || out_sz == 0) return 0;
	out[0] = '\0';
	p = json_skip_ws(p);
	if (*p != '"') return 0;
	p++;

	size_t j = 0;
	while (*p != '\0') {
		if (*p == '"') {
			out[j] = '\0';
			return 1;
		}
		if (*p == '\\') {
			p++;
			if (*p == '\0') return 0;
			char c = *p;
			switch (*p) {
			case '"':  c = '"';  break;
			case '\\': c = '\\'; break;
			case '/':  c = '/';  break;
			case 'b':  c = '\b'; break;
			case 'f':  c = '\f'; break;
			case 'n':  c = '\n'; break;
			case 'r':  c = '\r'; break;
			case 't':  c = '\t'; break;
			default:   c = *p;   break;
			}
			if (j < out_sz - 1) out[j++] = c;
			p++;
		} else {
			if (j < out_sz - 1) out[j++] = *p;
			p++;
		}
	}
	out[0] = '\0';
	return 0;
}

static int json_parse_bool(const char *p, int *out)
{
	if (p == NULL || out == NULL) return 0;
	p = json_skip_ws(p);
	if (strncmp(p, "true", 4) == 0 &&
	    !isalnum((unsigned char)p[4]) && p[4] != '_') {
		*out = 1;
		return 1;
	}
	if (strncmp(p, "false", 5) == 0 &&
	    !isalnum((unsigned char)p[5]) && p[5] != '_') {
		*out = 0;
		return 1;
	}
	return 0;
}

static int json_parse_number(const char *p, double *out)
{
	if (p == NULL || out == NULL) return 0;
	p = json_skip_ws(p);
	const char *end = json_skip_number(p);
	if (end == NULL) return 0;

	char buf[64];
	size_t len = (size_t)(end - p);
	if (len == 0 || len >= sizeof(buf)) return 0;
	memcpy(buf, p, len);
	buf[len] = '\0';

	char *ep = NULL;
	double val = parse_double_c(buf, &ep);
	if (ep != NULL && (*ep == 'e' || *ep == 'E')) {
		int exp_val = atoi(ep + 1);
		val *= pow(10.0, (double)exp_val);
	}
	*out = val;
	return 1;
}

/**
 * @brief Slår upp ett direkt nyckelvärde i ett JSON-objekt (utan att gå in i underobjekt).
 */
static const char *json_obj_get(const char *obj, const char *target_key)
{
	if (obj == NULL || target_key == NULL) return NULL;
	const char *p = json_skip_ws(obj);
	if (*p != '{') return NULL;
	p = json_skip_ws(p + 1);
	if (*p == '}') return NULL;

	while (*p != '\0') {
		char key[64];
		if (!json_parse_string(p, key, sizeof(key))) return NULL;
		p = json_skip_string(p);
		if (p == NULL) return NULL;
		p = json_skip_ws(p);
		if (*p != ':') return NULL;
		p = json_skip_ws(p + 1);

		if (strcmp(key, target_key) == 0) {
			return p;
		}

		p = json_skip_value(p, 1);
		if (p == NULL) return NULL;
		p = json_skip_ws(p);
		if (*p == ',') {
			p = json_skip_ws(p + 1);
		} else {
			break;
		}
	}
	return NULL;
}

/**
 * @brief Hämtar element vid givet index i en JSON-array.
 */
static const char *json_arr_get(const char *arr, size_t index)
{
	if (arr == NULL) return NULL;
	const char *p = json_skip_ws(arr);
	if (*p != '[') return NULL;
	p = json_skip_ws(p + 1);
	if (*p == ']') return NULL;

	size_t cur = 0;
	while (*p != '\0') {
		if (cur == index) return p;
		p = json_skip_value(p, 1);
		if (p == NULL) return NULL;
		p = json_skip_ws(p);
		if (*p == ',') {
			p = json_skip_ws(p + 1);
			cur++;
		} else {
			break;
		}
	}
	return NULL;
}

/* ========================================================================= */
/* Formatering och tolkning av hf.avitec.se/api/all                          */
/* ========================================================================= */

static void format_sw_number(double val, int decimals, const char *unit,
			     char *out, size_t out_sz)
{
	char num[384];
	size_t n;

	if (out == NULL || out_sz == 0)
		return;
	if (decimals <= 0) {
		snprintf(num, sizeof(num), "%.0f", val);
	} else {
		snprintf(num, sizeof(num), "%.*f", decimals, val);
		for (char *p = num; *p != '\0'; ++p) {
			if (*p == '.') *p = ',';
		}
	}
	copy_str(out, out_sz, num);
	if (unit != NULL && unit[0] != '\0') {
		n = strlen(out);
		if (n + 1 < out_sz) {
			out[n++] = ' ';
			copy_str(out + n, out_sz - n, unit);
		}
	}
}

static void format_k_component(double val, char *out, size_t out_sz)
{
	double rounded = (val >= 0.0) ? (double)(long long)(val + 0.5)
				      : (double)(long long)(val - 0.5);
	if (fabs(val - rounded) < 0.05) {
		snprintf(out, out_sz, "%.0f", rounded);
	} else {
		format_sw_number(val, 1, NULL, out, out_sz);
	}
}

static SwTone condition_to_tone(const char *cond)
{
	if (cond == NULL) return SW_TONE_NORMAL;
	if (strcmp(cond, "utmarkt") == 0 || strcmp(cond, "bra") == 0) {
		return SW_TONE_OK;
	}
	if (strcmp(cond, "anvandbar") == 0 || strcmp(cond, "svag") == 0) {
		return SW_TONE_WARN;
	}
	if (strcmp(cond, "stangd") == 0) {
		return SW_TONE_BAD;
	}
	return SW_TONE_NORMAL;
}

static int extract_best_advice_band(const char *arr, char *band_out,
				    size_t band_sz, SwTone *tone_out)
{
	if (arr == NULL || band_out == NULL || band_sz == 0) return 0;
	band_out[0] = '\0';
	if (tone_out) *tone_out = SW_TONE_NORMAL;

	const char *first = json_arr_get(arr, 0);
	if (first == NULL) return 0;

	const char *name_val = json_obj_get(first, "name");
	char raw_name[32];
	if (!json_parse_string(name_val, raw_name, sizeof(raw_name))) return 0;

	/* Ta bort mellanslag (t.ex. "15 m" -> "15m") */
	size_t j = 0;
	for (const char *p = raw_name; *p != '\0' && j < band_sz - 1; ++p) {
		if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
			band_out[j++] = *p;
		}
	}
	band_out[j] = '\0';
	if (band_out[0] == '\0' || !isdigit((unsigned char)band_out[0])) {
		band_out[0] = '\0';
		return 0;
	}

	const char *cond_val = json_obj_get(first, "condition");
	char cond[32] = "";
	if (json_parse_string(cond_val, cond, sizeof(cond)) && tone_out != NULL) {
		*tone_out = condition_to_tone(cond);
	}
	return 1;
}

/**
 * @brief Tolkar JSON-svaret från https://hf.avitec.se/api/all och bygger upp SpaceWeatherData.
 * @param json Nedladdat JSON-svar.
 * @param out Pekare till struktur som ska fyllas i.
 * @return 1 om svaret har ok=true och minst ett mätvärde tolkades, annars 0.
 */
int parse_space_weather_json(const char *json, SpaceWeatherData *out)
{
	if (json == NULL || out == NULL) return 0;

	const char *root = json_skip_ws(json);
	if (root == NULL || *root != '{') return 0;

	int api_ok = 0;
	const char *ok_val = json_obj_get(root, "ok");
	if (ok_val != NULL && (!json_parse_bool(ok_val, &api_ok) || !api_ok)) {
		return 0;
	}

	const char *data = json_obj_get(root, "data");
	if (data == NULL) return 0;
	data = json_skip_ws(data);
	if (*data != '{') return 0;

	SpaceWeatherData temp;
	memset(&temp, 0, sizeof(temp));

	/* 1. K-index (Kiruna K / planetärt Kp) */
	const char *k_obj = json_obj_get(data, "k");
	double k_val = 0.0, kp_val = 0.0;
	int has_k  = (k_obj != NULL && json_parse_number(json_obj_get(k_obj, "k"), &k_val));
	int has_kp = (k_obj != NULL && json_parse_number(json_obj_get(k_obj, "kp"), &kp_val));
	if (has_k || has_kp) {
		char k_str[16], kp_str[16];
		if (has_k && has_kp) {
			format_k_component(k_val, k_str, sizeof(k_str));
			format_k_component(kp_val, kp_str, sizeof(kp_str));
			snprintf(temp.k_kiruna, sizeof(temp.k_kiruna), "%s/%s", k_str, kp_str);
		} else if (has_k) {
			format_k_component(k_val, temp.k_kiruna, sizeof(temp.k_kiruna));
		} else {
			format_k_component(kp_val, kp_str, sizeof(kp_str));
			snprintf(temp.k_kiruna, sizeof(temp.k_kiruna), "-/%s", kp_str);
		}
		double ref_k = has_k ? k_val : kp_val;
		if (ref_k <= 2.0)      temp.k_tone = SW_TONE_OK;
		else if (ref_k <= 4.0) temp.k_tone = SW_TONE_WARN;
		else                   temp.k_tone = SW_TONE_BAD;
	} else {
		copy_str(temp.k_kiruna, sizeof(temp.k_kiruna), "-");
		temp.k_tone = SW_TONE_NORMAL;
	}

	/* 2. MUF (muf.muf3000) */
	const char *muf_obj = json_obj_get(data, "muf");
	double muf_val = 0.0;
	if (muf_obj != NULL && json_parse_number(json_obj_get(muf_obj, "muf3000"), &muf_val)) {
		format_sw_number(muf_val, 1, "MHz", temp.muf, sizeof(temp.muf));
		temp.muf_tone = (muf_val < 10.0) ? SW_TONE_WARN : SW_TONE_OK;
	} else {
		copy_str(temp.muf, sizeof(temp.muf), "-");
		temp.muf_tone = SW_TONE_NORMAL;
	}

	/* 3. LUF (luf.luf med fallback till muf.luf) */
	const char *luf_obj = json_obj_get(data, "luf");
	double luf_val = 0.0;
	int has_luf = (luf_obj != NULL && json_parse_number(json_obj_get(luf_obj, "luf"), &luf_val));
	if (!has_luf && muf_obj != NULL) {
		has_luf = json_parse_number(json_obj_get(muf_obj, "luf"), &luf_val);
	}
	if (has_luf) {
		format_sw_number(luf_val, 1, "MHz", temp.luf, sizeof(temp.luf));
		if (luf_val <= 5.0)       temp.luf_tone = SW_TONE_OK;
		else if (luf_val <= 10.0) temp.luf_tone = SW_TONE_WARN;
		else                      temp.luf_tone = SW_TONE_BAD;
	} else {
		copy_str(temp.luf, sizeof(temp.luf), "-");
		temp.luf_tone = SW_TONE_NORMAL;
	}

	/* 4. CME (cme.score) */
	const char *cme_obj = json_obj_get(data, "cme");
	double cme_val = 0.0;
	if (cme_obj != NULL && json_parse_number(json_obj_get(cme_obj, "score"), &cme_val)) {
		format_sw_number(cme_val, 0, "%", temp.cme, sizeof(temp.cme));
		if (cme_val <= 25.0)      temp.cme_tone = SW_TONE_OK;
		else if (cme_val <= 55.0) temp.cme_tone = SW_TONE_WARN;
		else if (cme_val <= 70.0) temp.cme_tone = SW_TONE_BAD;
		else                      temp.cme_tone = SW_TONE_SEVERE;
	} else {
		copy_str(temp.cme, sizeof(temp.cme), "-");
		temp.cme_tone = SW_TONE_NORMAL;
	}

	/* 5. Solfackla (flare.cls med fallback till xray.cls) */
	const char *flare_obj = json_obj_get(data, "flare");
	const char *xray_obj  = json_obj_get(data, "xray");
	char flare_cls[32] = "";
	int has_flare = (flare_obj != NULL &&
			 json_parse_string(json_obj_get(flare_obj, "cls"), flare_cls, sizeof(flare_cls)) &&
			 flare_cls[0] != '\0');
	if (!has_flare && xray_obj != NULL) {
		has_flare = (json_parse_string(json_obj_get(xray_obj, "cls"), flare_cls, sizeof(flare_cls)) &&
			     flare_cls[0] != '\0');
	}
	if (has_flare) {
		trim_str(flare_cls);
		copy_str(temp.solfackla, sizeof(temp.solfackla), flare_cls);
		char cls = (char)toupper((unsigned char)temp.solfackla[0]);
		if (cls == 'A' || cls == 'B') temp.solfackla_tone = SW_TONE_OK;
		else if (cls == 'C')          temp.solfackla_tone = SW_TONE_WARN;
		else if (cls == 'M')          temp.solfackla_tone = SW_TONE_BAD;
		else if (cls == 'X')          temp.solfackla_tone = SW_TONE_SEVERE;
		else                          temp.solfackla_tone = SW_TONE_NORMAL;
	} else {
		copy_str(temp.solfackla, sizeof(temp.solfackla), "-");
		temp.solfackla_tone = SW_TONE_NORMAL;
	}

	/* 6. Solvind (wind.speed) */
	const char *wind_obj = json_obj_get(data, "wind");
	double v_val = 0.0;
	if (wind_obj != NULL && json_parse_number(json_obj_get(wind_obj, "speed"), &v_val)) {
		format_sw_number(v_val, 0, "km/s", temp.solvind, sizeof(temp.solvind));
		if (v_val < 450.0)       temp.solvind_tone = SW_TONE_OK;
		else if (v_val <= 600.0) temp.solvind_tone = SW_TONE_WARN;
		else if (v_val <= 800.0) temp.solvind_tone = SW_TONE_BAD;
		else                     temp.solvind_tone = SW_TONE_SEVERE;
	} else {
		copy_str(temp.solvind, sizeof(temp.solvind), "-");
		temp.solvind_tone = SW_TONE_NORMAL;
	}

	/* 7. Norrsken (aurora-gw.gw) */
	const char *aur_obj = json_obj_get(data, "aurora-gw");
	double n_val = 0.0;
	if (aur_obj != NULL && json_parse_number(json_obj_get(aur_obj, "gw"), &n_val)) {
		format_sw_number(n_val, 0, "GW", temp.norrsken, sizeof(temp.norrsken));
		if (n_val < 20.0)        temp.norrsken_tone = SW_TONE_OK;
		else if (n_val <= 50.0)  temp.norrsken_tone = SW_TONE_WARN;
		else if (n_val <= 200.0) temp.norrsken_tone = SW_TONE_BAD;
		else                     temp.norrsken_tone = SW_TONE_SEVERE;
	} else {
		copy_str(temp.norrsken, sizeof(temp.norrsken), "-");
		temp.norrsken_tone = SW_TONE_NORMAL;
	}

	/* 8. DX/NVIS bästa band just nu (advice.dx[0] / advice.nvis[0]) */
	const char *adv_obj = json_obj_get(data, "advice");
	char dx_band[16] = "";
	char nvis_band[16] = "";
	SwTone dx_tone = SW_TONE_NORMAL;
	SwTone nvis_tone = SW_TONE_NORMAL;
	int has_dx = (adv_obj != NULL &&
		      extract_best_advice_band(json_obj_get(adv_obj, "dx"),
					       dx_band, sizeof(dx_band), &dx_tone));
	int has_nvis = (adv_obj != NULL &&
			extract_best_advice_band(json_obj_get(adv_obj, "nvis"),
						 nvis_band, sizeof(nvis_band), &nvis_tone));

	if (has_dx && has_nvis) {
		snprintf(temp.dx_nvis, sizeof(temp.dx_nvis), "%s/%s", dx_band, nvis_band);
		temp.dx_nvis_tone = (dx_tone == SW_TONE_BAD || nvis_tone == SW_TONE_BAD) ? SW_TONE_BAD :
			(dx_tone == SW_TONE_WARN || nvis_tone == SW_TONE_WARN) ? SW_TONE_WARN : SW_TONE_OK;
	} else if (has_dx) {
		snprintf(temp.dx_nvis, sizeof(temp.dx_nvis), "%s/-", dx_band);
		temp.dx_nvis_tone = dx_tone;
	} else if (has_nvis) {
		snprintf(temp.dx_nvis, sizeof(temp.dx_nvis), "-/%s", nvis_band);
		temp.dx_nvis_tone = nvis_tone;
	} else {
		copy_str(temp.dx_nvis, sizeof(temp.dx_nvis), "-");
		temp.dx_nvis_tone = SW_TONE_NORMAL;
	}

	/* Verifiera att minst ett verkligt mätvärde tolkades (skriv ej över bra data med tomt/felaktigt svar) */
	if (strcmp(temp.k_kiruna, "-") == 0 && strcmp(temp.muf, "-") == 0 &&
	    strcmp(temp.luf, "-") == 0 && strcmp(temp.cme, "-") == 0 &&
	    strcmp(temp.solfackla, "-") == 0 && strcmp(temp.solvind, "-") == 0 &&
	    strcmp(temp.norrsken, "-") == 0 && strcmp(temp.dx_nvis, "-") == 0) {
		return 0;
	}

	time_t now = time(NULL);
	struct tm utc_tm;
	if (gmtime_r(&now, &utc_tm) != NULL) {
		strftime(temp.updated_time, sizeof(temp.updated_time), "%H:%M", &utc_tm);
	}
	temp.has_data = 1;

	*out = temp;
	return 1;
}

/**
 * @brief Hämtar data från https://hf.avitec.se/api/all via libcurl.
 * @param out Pekare till datastruktur.
 * @return 1 om lyckad hämtning och tolkning, annars 0.
 */
static int fetch_space_weather_online(SpaceWeatherData *out)
{
	CURL *curl = curl_easy_init();
	if (curl == NULL) return 0;

	CurlBuf buf = {NULL, 0};
	curl_easy_setopt(curl, CURLOPT_URL, SW_URL);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, APP_PROGRAM_ID "-uei/" APP_VERSION " (amateur radio log; space weather API reader)");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
	curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
	curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, sw_xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);

	CURLcode res = curl_easy_perform(curl);
	long http_code = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
	curl_easy_cleanup(curl);

	int ok = 0;
	if (res == CURLE_OK && http_code == 200 && buf.data != NULL) {
		ok = parse_space_weather_json(buf.data, out);
	}
	free(buf.data);
	return ok;
}

/**
 * @brief Bakgrundstråd som periodiskt uppdaterar rymdvädersdata.
 * @param arg Oanvänd.
 * @return NULL.
 */
static void *space_weather_worker_thread(void *arg)
{
	(void)arg;

	/* Första uppslagning direkt vid start */
	SpaceWeatherData fresh;
	if (fetch_space_weather_online(&fresh)) {
		pthread_mutex_lock(&g_sw_mutex);
		g_sw_data = fresh;
		pthread_mutex_unlock(&g_sw_mutex);
	}

	while (atomic_load(&g_sw_running)) {
		/* Sov i 10 minuter (eller 30 sekunder om ingen data erhållits än) eller tills vi väcks via konditionsvariabel */
		pthread_mutex_lock(&g_sw_mutex);
		if (!g_sw_trigger && atomic_load(&g_sw_running)) {
			struct timespec ts;
			clockid_t clk = g_sw_cond_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME;
			if (clock_gettime(clk, &ts) == 0) {
				int sleep_sec = (g_sw_data.has_data) ? SW_REFRESH_INTERVAL_SEC : 30;
				ts.tv_sec += sleep_sec;
				while (!g_sw_trigger && atomic_load(&g_sw_running)) {
					int rc = pthread_cond_timedwait(&g_sw_cond, &g_sw_mutex, &ts);
					if (rc != 0) break;
				}
			} else {
				for (int i = 0; i < 30 && !g_sw_trigger && atomic_load(&g_sw_running); ++i) {
					pthread_mutex_unlock(&g_sw_mutex);
					struct timespec slp = { 1, 0 };
					nanosleep(&slp, NULL);
					pthread_mutex_lock(&g_sw_mutex);
				}
			}
		}
		g_sw_trigger = 0;
		pthread_mutex_unlock(&g_sw_mutex);

		if (!atomic_load(&g_sw_running)) break;

		if (fetch_space_weather_online(&fresh)) {
			pthread_mutex_lock(&g_sw_mutex);
			g_sw_data = fresh;
			pthread_mutex_unlock(&g_sw_mutex);
		}
	}

	return NULL;
}

/**
 * @brief Initierar rymdvädersmodulen och startar bakgrundstråden.
 */
void space_weather_init(void)
{
	pthread_mutex_lock(&g_sw_mutex);
	if (g_sw_thread_started) {
		pthread_mutex_unlock(&g_sw_mutex);
		return;
	}
	memset(&g_sw_data, 0, sizeof(g_sw_data));
	copy_str(g_sw_data.k_kiruna, sizeof(g_sw_data.k_kiruna), "-");
	copy_str(g_sw_data.muf, sizeof(g_sw_data.muf), "-");
	copy_str(g_sw_data.luf, sizeof(g_sw_data.luf), "-");
	copy_str(g_sw_data.cme, sizeof(g_sw_data.cme), "-");
	copy_str(g_sw_data.solfackla, sizeof(g_sw_data.solfackla), "-");
	copy_str(g_sw_data.solvind, sizeof(g_sw_data.solvind), "-");
	copy_str(g_sw_data.norrsken, sizeof(g_sw_data.norrsken), "-");
	copy_str(g_sw_data.dx_nvis, sizeof(g_sw_data.dx_nvis), "-");
	if (!g_sw_cond_inited) {
		pthread_condattr_t cattr;
		if (pthread_condattr_init(&cattr) == 0) {
			if (pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC) == 0 &&
			    pthread_cond_init(&g_sw_cond, &cattr) == 0) {
				g_sw_cond_inited = 1;
				g_sw_cond_monotonic = 1;
			}
			pthread_condattr_destroy(&cattr);
		}
		if (!g_sw_cond_inited) {
			pthread_cond_init(&g_sw_cond, NULL);
			g_sw_cond_inited = 1;
			g_sw_cond_monotonic = 0;
		}
	}
	atomic_store(&g_sw_running, 1);
	g_sw_trigger = 0;
	if (pthread_create(&g_sw_thread, NULL, space_weather_worker_thread, NULL) == 0) {
		g_sw_thread_started = 1;
	} else {
		atomic_store(&g_sw_running, 0);
	}
	pthread_mutex_unlock(&g_sw_mutex);
}

void space_weather_signal_stop(void)
{
	pthread_mutex_lock(&g_sw_mutex);
	atomic_store(&g_sw_running, 0);
	if (g_sw_cond_inited) {
		pthread_cond_broadcast(&g_sw_cond);
	}
	pthread_mutex_unlock(&g_sw_mutex);
}

/**
 * @brief Avbryter bakgrundstråden och städar upp vid programavslut.
 */
void space_weather_cleanup(void)
{
	pthread_mutex_lock(&g_sw_mutex);
	if (!g_sw_thread_started) {
		pthread_mutex_unlock(&g_sw_mutex);
		return;
	}
	atomic_store(&g_sw_running, 0);
	if (g_sw_cond_inited) {
		pthread_cond_broadcast(&g_sw_cond);
	}
	pthread_mutex_unlock(&g_sw_mutex);

	pthread_join(g_sw_thread, NULL);

	pthread_mutex_lock(&g_sw_mutex);
	g_sw_thread_started = 0;
	pthread_mutex_unlock(&g_sw_mutex);
}

/**
 * @brief Hämtar en trådsäker kopia av aktuell rymdvädersdata.
 * @param out Pekare till mottagande SpaceWeatherData-struktur.
 */
void space_weather_get_data(SpaceWeatherData *out)
{
	if (out == NULL) return;
	pthread_mutex_lock(&g_sw_mutex);
	*out = g_sw_data;
	pthread_mutex_unlock(&g_sw_mutex);
}

/**
 * @brief Triggar en omedelbar asynkron uppdatering av rymdvädret.
 */
void space_weather_refresh_async(void)
{
	pthread_mutex_lock(&g_sw_mutex);
	g_sw_trigger = 1;
	if (g_sw_cond_inited) {
		pthread_cond_broadcast(&g_sw_cond);
	}
	pthread_mutex_unlock(&g_sw_mutex);
}
