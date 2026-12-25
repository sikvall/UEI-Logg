/**
 * @file qrz.c
 * @brief Implementation av uppslagning mot QRZ.COM XML Data Service, sessionshantering, lokal cache och bakgrundstrådar.
 */

#include "qrz.h"
#include "contest.h"
#include "db.h"
#include "logg.h"
#include "qrb.h"
#include "dxcc.h"
#include "util.h"
#include <ctype.h>
#include <curl/curl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define QRZ_XML_URL "https://xmldata.qrz.com/xml/current/"
#define QRZ_AGENT   APP_PROGRAM_ID "/" APP_VERSION

/* Intern cache för QRZ-uppslag */
typedef struct {
	char call[32];
	char name[64];
	char qth[64];
	char grid[16];
	int  found;
} QrzCacheEntry;

static QrzCacheEntry g_qrz_cache[128];
static size_t g_qrz_cache_count = 0;
static size_t g_qrz_cache_next = 0;
static pthread_mutex_t g_qrz_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_qrz_login_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_qrz_work_cond = PTHREAD_COND_INITIALIZER;
static pthread_t       g_qrz_worker_thr;
static int             g_qrz_worker_started = 0;

/* Sparad aktiv sessionsnyckel samt tillhörande inloggningsuppgifter */
static char g_qrz_session_key[64] = "";
static char g_qrz_session_user[36] = "";
static char g_qrz_session_pass[36] = "";

/* Tillstånd för asynkront QRZ-uppslag i bakgrundstråd */
typedef struct {
	int  active;
	int  req_id;
	char req_call[32];

	int  has_result;
	int  res_found;
	char res_call[32];
	char res_name[64];
	char res_qth[64];
	char res_grid[16];
	int  res_force_overwrite;
	int  req_force_overwrite;
} QrzAsyncState;

typedef struct {
	int  req_id;
	int  force_overwrite;
	char user[36];
	char pass[36];
	char call[32];
} QrzWorkerArg;

static QrzAsyncState g_qrz_async;
static QrzWorkerArg  g_qrz_pending_job;
static int           g_qrz_has_pending_job = 0;
static _Atomic int g_qrz_abort = 0;

/**
 * @brief libcurl-progresscallback som avbryter pågående QRZ-anrop vid nedstängning.
 */
static int qrz_xferinfo_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
			   curl_off_t ultotal, curl_off_t ulnow)
{
	(void)clientp;
	(void)dltotal;
	(void)dlnow;
	(void)ultotal;
	(void)ulnow;
	return atomic_load(&g_qrz_abort) ? 1 : 0;
}

void qrz_signal_stop(void)
{
	atomic_store(&g_qrz_abort, 1);
	pthread_mutex_lock(&g_qrz_mutex);
	pthread_cond_broadcast(&g_qrz_work_cond);
	pthread_mutex_unlock(&g_qrz_mutex);
}

/**
 * @brief Avbryter bakgrundstråden och väntar in avslut före curl_global_cleanup().
 */
void qrz_cleanup(void)
{
	qrz_signal_stop();
	pthread_t thr;
	int started = 0;
	pthread_mutex_lock(&g_qrz_mutex);
	if (g_qrz_worker_started) {
		thr = g_qrz_worker_thr;
		g_qrz_worker_started = 0;
		started = 1;
	}
	g_qrz_has_pending_job = 0;
	pthread_mutex_unlock(&g_qrz_mutex);
	if (started) {
		pthread_join(thr, NULL);
	}
	atomic_store(&g_qrz_abort, 0);
}

/**
 * @brief Konverterar en sträng från ALL-CAPS till prydlig versal/gemen form (Title Case).
 * Hanterar även vanliga svenska tecken (Å, Ä, Ö).
 * @param s Sträng som modifieras på plats.
 */
static void format_title_case(char *s)
{
	if (!s || !*s) return;
	int is_first = 1;
	unsigned char *p = (unsigned char *)s;
	while (*p) {
		if (*p == ' ' || *p == '-' || *p == '/' || *p == '.' || *p == ',') {
			is_first = 1;
			p++;
			continue;
		}
		if (is_first) {
			if (*p >= 'a' && *p <= 'z') {
				*p = (unsigned char)toupper(*p);
				p++;
			} else if (*p == 0xC3 && *(p + 1) != '\0') {
				if (*(p + 1) == 0xA5) *(p + 1) = 0x85;      /* å -> Å */
				else if (*(p + 1) == 0xA4) *(p + 1) = 0x84; /* ä -> Ä */
				else if (*(p + 1) == 0xB6) *(p + 1) = 0x96; /* ö -> Ö */
				else if (*(p + 1) == 0xA9) *(p + 1) = 0x89; /* é -> É */
				p += 2;
			} else {
				p++;
			}
			is_first = 0;
		} else {
			if (*p >= 'A' && *p <= 'Z') {
				*p = (unsigned char)tolower(*p);
				p++;
			} else if (*p == 0xC3 && *(p + 1) != '\0') {
				if (*(p + 1) == 0x85) *(p + 1) = 0xA5;      /* Å -> å */
				else if (*(p + 1) == 0x84) *(p + 1) = 0xA4; /* Ä -> ä */
				else if (*(p + 1) == 0x96) *(p + 1) = 0xB6; /* Ö -> ö */
				else if (*(p + 1) == 0x89) *(p + 1) = 0xA9; /* É -> é */
				else if (*(p + 1) == 0x9C) *(p + 1) = 0xBC; /* Ü -> ü */
				p += 2;
			} else {
				p++;
			}
		}
	}
}

/**
 * @brief Konverterar strängen till Title Case om den saknar gemener (t.ex. från ALL-CAPS).
 */
static void normalize_case_if_all_caps(char *str)
{
	if (!str || !*str) return;
	int has_lower = 0;
	for (const unsigned char *cp = (const unsigned char *)str; *cp; ++cp) {
		if (*cp >= 'a' && *cp <= 'z') {
			has_lower = 1;
			break;
		}
		if (*cp == 0xC3 && (*(cp + 1) == 0xA5 || *(cp + 1) == 0xA4 || *(cp + 1) == 0xB6 || *(cp + 1) == 0xA9)) {
			has_lower = 1;
			break;
		}
	}
	if (!has_lower) {
		format_title_case(str);
	}
}

/**
 * @brief Extraherar innehållet mellan en XML-tagg, t.ex. <Key>...</Key> eller <fname>...</fname>.
 * @param xml Hela XML-texten.
 * @param tag Taggens namn (utan vinkelparenteser).
 * @param out Målbuffer.
 * @param out_sz Målbufferns storlek.
 * @return 1 om taggen hittades och extraherades, annars 0.
 */
static int extract_xml_tag(const char *xml, const char *tag, char *out, size_t out_sz)
{
	if (!xml || !tag || !out || out_sz == 0) return 0;
	out[0] = '\0';

	char open_tag[64], close_tag[64];
	snprintf(open_tag, sizeof(open_tag), "<%s>", tag);
	snprintf(close_tag, sizeof(close_tag), "</%s>", tag);

	const char *start = strcasestr(xml, open_tag);
	if (!start) {
		char open_prefix[64];
		snprintf(open_prefix, sizeof(open_prefix), "<%s ", tag);
		start = strcasestr(xml, open_prefix);
		if (start) {
			start = strchr(start, '>');
			if (start) start++;
		}
	} else {
		start += strlen(open_tag);
	}
	if (!start) return 0;

	const char *end = strcasestr(start, close_tag);
	if (!end) return 0;

	size_t len = (size_t)(end - start);
	if (len >= out_sz) len = out_sz - 1;
	memcpy(out, start, len);
	out[len] = '\0';
	trim_str(out);
	xml_unescape_str(out);
	return 1;
}

/**
 * @brief Rensar ett namn från QRZ: extraherar första namnet och konverterar versaler vid behov.
 * @param in Rånamn från XML.
 * @param out Målbuffer.
 * @param out_sz Målbufferns storlek.
 */
static void clean_qrz_name(const char *in, char *out, size_t out_sz)
{
	if (!in || !*in) {
		if (out && out_sz > 0) *out = '\0';
		return;
	}
	const char *p = in;
	while (*p == ' ' || *p == '\t') p++;

	/* Hämta första ordet (avsluta vid mellanslag, tab eller komma) */
	char tmp[64];
	size_t i = 0;
	while (*p != '\0' && *p != ' ' && *p != '\t' && *p != ',' && i < sizeof(tmp) - 1) {
		tmp[i++] = *p++;
	}
	tmp[i] = '\0';

	/* Ta bort eventuell avslutande punkt (t.ex. vid initialer) */
	while (i > 0 && tmp[i - 1] == '.') {
		tmp[--i] = '\0';
	}

	normalize_case_if_all_caps(tmp);
	copy_str(out, out_sz, tmp);
}

/**
 * @brief Rensar QTH/ort från QRZ: tar bort postnummerprefix och landsprefix (t.ex. "SE-172 38 ").
 * @param in Råtext från <addr2>.
 * @param out Målbuffer för ren ort.
 * @param out_sz Målbufferns storlek.
 */
static void clean_qrz_qth(const char *in, char *out, size_t out_sz)
{
	if (!in || !*in) {
		if (out && out_sz > 0) *out = '\0';
		return;
	}
	const char *p = in;
	while (*p == ' ' || *p == '\t') p++;

	/* Kontrollera eventuellt landsprefix (t.ex. "SE-", "D-", "FI-") följt av siffror */
	const char *q = p;
	int letters = 0;
	while (isalpha((unsigned char)*q)) {
		letters++;
		q++;
	}
	if (letters >= 1 && letters <= 3 && (*q == '-' || *q == ' ')) {
		const char *after_prefix = q + 1;
		while (*after_prefix == ' ') after_prefix++;
		if (isdigit((unsigned char)*after_prefix)) {
			p = after_prefix;
		}
	}

	/* Hoppa förbi postnummersiffror, bindestreck och mellanslag */
	while (*p != '\0' && (isdigit((unsigned char)*p) || *p == ' ' || *p == '-')) {
		p++;
	}

	char tmp[64];
	sanitize_to_utf8(p, tmp, sizeof(tmp));
	trim_str(tmp);

	normalize_case_if_all_caps(tmp);
	copy_str(out, out_sz, tmp);
}

/**
 * @brief Slår upp i intern minnescache för QRZ.
 * @param call_in Signalen som efterfrågas.
 * @param name_out Buffer för namn.
 * @param name_sz Storlek på namnbuffert.
 * @param qth_out Buffer för QTH.
 * @param qth_sz Storlek på QTH-buffert.
 * @param grid_out Buffer för lokator.
 * @param grid_sz Storlek på lokatorbuffert.
 * @param was_cached Sätts till 1 om signalen fanns i cachen (oavsett träff eller ej).
 * @return 1 om träff, 0 om ingen träff eller ej cachad.
 */
int lookup_qrz_cache(const char *call_in,
		     char *name_out, size_t name_sz,
		     char *qth_out, size_t qth_sz,
		     char *grid_out, size_t grid_sz,
		     int *was_cached)
{
	if (was_cached) *was_cached = 0;
	if (call_in == NULL || call_in[0] == '\0') return 0;

	pthread_mutex_lock(&g_qrz_mutex);
	for (size_t i = 0; i < g_qrz_cache_count; ++i) {
		if (strcasecmp(g_qrz_cache[i].call, call_in) == 0) {
			if (was_cached) *was_cached = 1;
			int found = g_qrz_cache[i].found;
			if (found) {
				if (name_out && name_sz > 0) copy_str(name_out, name_sz, g_qrz_cache[i].name);
				if (qth_out && qth_sz > 0)   copy_str(qth_out, qth_sz, g_qrz_cache[i].qth);
				if (grid_out && grid_sz > 0)  copy_str(grid_out, grid_sz, g_qrz_cache[i].grid);
			}
			pthread_mutex_unlock(&g_qrz_mutex);
			return found;
		}
	}
	pthread_mutex_unlock(&g_qrz_mutex);
	return 0;
}

/**
 * @brief Sparar resultat i QRZ-cachen.
 * @param call_in Signalen.
 * @param name Namn.
 * @param qth QTH.
 * @param grid Lokator.
 * @param found 1 vid träff, 0 vid ingen träff.
 */
void store_qrz_cache(const char *call_in, const char *name, const char *qth, const char *grid, int found)
{
	if (call_in == NULL || call_in[0] == '\0') return;

	pthread_mutex_lock(&g_qrz_mutex);
	for (size_t i = 0; i < g_qrz_cache_count; ++i) {
		if (strcasecmp(g_qrz_cache[i].call, call_in) == 0) {
			g_qrz_cache[i].found = found;
			copy_str(g_qrz_cache[i].name, sizeof(g_qrz_cache[i].name), name ? name : "");
			copy_str(g_qrz_cache[i].qth,  sizeof(g_qrz_cache[i].qth),  qth ? qth : "");
			copy_str(g_qrz_cache[i].grid, sizeof(g_qrz_cache[i].grid), grid ? grid : "");
			pthread_mutex_unlock(&g_qrz_mutex);
			return;
		}
	}

	size_t cap = sizeof(g_qrz_cache) / sizeof(g_qrz_cache[0]);
	size_t idx;
	if (g_qrz_cache_count < cap) {
		idx = g_qrz_cache_count++;
	} else {
		idx = g_qrz_cache_next;
		g_qrz_cache_next = (g_qrz_cache_next + 1) % cap;
	}
	copy_str(g_qrz_cache[idx].call, sizeof(g_qrz_cache[idx].call), call_in);
	to_upper_str(g_qrz_cache[idx].call);
	g_qrz_cache[idx].found = found;
	copy_str(g_qrz_cache[idx].name, sizeof(g_qrz_cache[idx].name), name ? name : "");
	copy_str(g_qrz_cache[idx].qth,  sizeof(g_qrz_cache[idx].qth),  qth ? qth : "");
	copy_str(g_qrz_cache[idx].grid, sizeof(g_qrz_cache[idx].grid), grid ? grid : "");
	pthread_mutex_unlock(&g_qrz_mutex);
}

/**
 * @brief Loggar in mot QRZ.COM och hämtar en ny sessionsnyckel.
 * @param username Användarnamn.
 * @param password Lösenord.
 * @param err_msg Buffer för felmeddelande.
 * @param err_sz Storlek på felmeddelandebuffert.
 * @return 1 vid lyckad inloggning, 0 vid fel.
 */
static int qrz_login_fetch_key(const char *username, const char *password,
			       char *key_out, size_t key_sz,
			       char *err_msg, size_t err_sz)
{
	if (key_out && key_sz > 0) key_out[0] = '\0';
	if (username == NULL || username[0] == '\0' || password == NULL || password[0] == '\0') {
		if (err_msg && err_sz > 0) copy_str(err_msg, err_sz, i18n(MSG_QRZ_ERR_MISSING_CREDS));
		return 0;
	}

	CURL *curl = curl_easy_init();
	if (!curl) return 0;

	char *enc_user = curl_easy_escape(curl, username, 0);
	char *enc_pass = curl_easy_escape(curl, password, 0);

	char url[512];
	snprintf(url, sizeof(url), "%s?username=%s;password=%s;agent=%s",
		 QRZ_XML_URL, enc_user ? enc_user : username, enc_pass ? enc_pass : password, QRZ_AGENT);

	if (enc_user) curl_free(enc_user);
	if (enc_pass) curl_free(enc_pass);

	CurlBuf resp = {malloc(1), 0};
	if (resp.data) resp.data[0] = '\0';

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, qrz_xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&resp);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, QRZ_AGENT);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 6L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 4L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif

	CURLcode res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);

	if (res != CURLE_OK || resp.data == NULL) {
		if (resp.data) free(resp.data);
		if (err_msg && err_sz > 0) copy_str(err_msg, err_sz, i18n(MSG_QRZ_ERR_LOGIN_NET));
		return 0;
	}

	char key[64] = "";
	char err[128] = "";
	extract_xml_tag(resp.data, "Key", key, sizeof(key));
	extract_xml_tag(resp.data, "Error", err, sizeof(err));
	free(resp.data);

	if (key[0] != '\0') {
		if (key_out && key_sz > 0) copy_str(key_out, key_sz, key);
		return 1;
	}

	if (err[0] != '\0' && err_msg && err_sz > 0) {
		copy_str(err_msg, err_sz, err);
	}
	return 0;
}

/**
 * @brief Gör en sökning mot QRZ.COM med en given sessionsnyckel.
 * @param session_key Aktiv sessionsnyckel.
 * @param call Signalen som efterfrågas.
 * @param name_out Buffer för namn.
 * @param name_sz Storlek på namnbuffert.
 * @param qth_out Buffer för QTH.
 * @param qth_sz Storlek på QTH-buffert.
 * @param grid_out Buffer för lokator.
 * @param grid_sz Storlek på lokatorbuffert.
 * @return 1 vid träff, 0 vid ingen träff/hittades ej, -2 vid sessionsfel (utgången sessionsnyckel).
 */
static int qrz_query_call(const char *session_key, const char *call,
			  char *name_out, size_t name_sz,
			  char *qth_out, size_t qth_sz,
			  char *grid_out, size_t grid_sz)
{
	if (session_key == NULL || session_key[0] == '\0' || call == NULL || call[0] == '\0') {
		return 0;
	}

	CURL *curl = curl_easy_init();
	if (!curl) return -1;

	char *enc_call = curl_easy_escape(curl, call, 0);
	char url[512];
	snprintf(url, sizeof(url), "%s?s=%s;callsign=%s", QRZ_XML_URL, session_key, enc_call ? enc_call : call);
	if (enc_call) curl_free(enc_call);

	CurlBuf resp = {malloc(1), 0};
	if (resp.data) resp.data[0] = '\0';

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, qrz_xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&resp);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, QRZ_AGENT);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 6L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 4L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif

	CURLcode res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);

	if (res != CURLE_OK || resp.data == NULL) {
		if (resp.data) free(resp.data);
		return -1;
	}

	char err[128] = "";
	extract_xml_tag(resp.data, "Error", err, sizeof(err));
	if (err[0] != '\0') {
		if (strcasestr(err, "Session Timeout") || strcasestr(err, "Invalid session key")) {
			free(resp.data);
			return -2; /* Sessionen har gått ut */
		}
		/* Annat fel, t.ex. "Not found" */
		free(resp.data);
		return 0;
	}

	/* Kontrollera om QRZ anger att signalen är Silent Key (t.ex. /SK2025 eller Silent Key) */
	char raw_call[64] = "";
	extract_xml_tag(resp.data, "call", raw_call, sizeof(raw_call));
	if (strcasestr(raw_call, "/sk") != NULL ||
	    utf8_contains_ci(resp.data, "Silent Key") ||
	    utf8_contains_ci(resp.data, "<fname>SK</fname>")) {
		if (name_out && name_sz > 0) copy_str(name_out, name_sz, "-SK-");
		if (qth_out && qth_sz > 0) qth_out[0] = '\0';
		if (grid_out && grid_sz > 0) grid_out[0] = '\0';
		free(resp.data);
		return 1;
	}

	char raw_fname[128] = "", raw_name[128] = "", raw_addr2[256] = "", raw_grid[16] = "";
	extract_xml_tag(resp.data, "fname", raw_fname, sizeof(raw_fname));
	extract_xml_tag(resp.data, "name", raw_name, sizeof(raw_name));
	extract_xml_tag(resp.data, "addr2", raw_addr2, sizeof(raw_addr2));
	extract_xml_tag(resp.data, "grid", raw_grid, sizeof(raw_grid));
	free(resp.data);

	/* Välj förnamn i första hand; om fname saknas ta name */
	char clean_name_buf[64] = "";
	if (raw_fname[0] != '\0') {
		clean_qrz_name(raw_fname, clean_name_buf, sizeof(clean_name_buf));
	} else if (raw_name[0] != '\0') {
		clean_qrz_name(raw_name, clean_name_buf, sizeof(clean_name_buf));
	}

	char clean_qth_buf[64] = "";
	if (raw_addr2[0] != '\0') {
		clean_qrz_qth(raw_addr2, clean_qth_buf, sizeof(clean_qth_buf));
	}

	char clean_grid_buf[16] = "";
	if (raw_grid[0] != '\0') {
		copy_str(clean_grid_buf, sizeof(clean_grid_buf), raw_grid);
		trim_str(clean_grid_buf);
		to_upper_str(clean_grid_buf);
		if (!is_valid_locator(clean_grid_buf)) {
			clean_grid_buf[0] = '\0';
		}
	}

	if (clean_name_buf[0] != '\0' || clean_qth_buf[0] != '\0' || clean_grid_buf[0] != '\0') {
		if (name_out && name_sz > 0) copy_str(name_out, name_sz, clean_name_buf);
		if (qth_out && qth_sz > 0)   copy_str(qth_out, qth_sz, clean_qth_buf);
		if (grid_out && grid_sz > 0)  copy_str(grid_out, grid_sz, clean_grid_buf);
		return 1;
	}

	return 0;
}

/**
 * @brief Slår upp anropssignal synkront via QRZ.COM XML Data Service.
 * Kontrollerar cachen, återanvänder aktiv session och loggar automatiskt in på nytt vid sessionsavbrott.
 * @param username QRZ.COM användarnamn.
 * @param password QRZ.COM lösenord.
 * @param call_in Signalen.
 * @param name_out Buffer för namn.
 * @param name_sz Storlek på namnbuffert.
 * @param qth_out Buffer för QTH.
 * @param qth_sz Storlek på QTH-buffert.
 * @param grid_out Buffer för lokator.
 * @param grid_sz Storlek på lokatorbuffert.
 * @return 1 vid träff, 0 vid ingen träff eller fel.
 */
static int qrz_lookup(const char *username, const char *password, const char *call_in,
	       char *name_out, size_t name_sz,
	       char *qth_out, size_t qth_sz,
	       char *grid_out, size_t grid_sz)
{
	if (call_in == NULL || call_in[0] == '\0') return 0;

	char clean_call[32];
	copy_str(clean_call, sizeof(clean_call), call_in);
	trim_str(clean_call);
	to_upper_str(clean_call);

	/* 1. Sök i intern cache */
	int was_cached = 0;
	if (lookup_qrz_cache(clean_call, name_out, name_sz, qth_out, qth_sz, grid_out, grid_sz, &was_cached)) {
		return 1;
	}
	if (was_cached) return 0;

	if (username == NULL || username[0] == '\0' || password == NULL || password[0] == '\0') {
		return 0;
	}

	char active_key[64] = "";
	pthread_mutex_lock(&g_qrz_mutex);
	if (strcmp(g_qrz_session_user, username) != 0 ||
	    strcmp(g_qrz_session_pass, password) != 0) {
		/* Inloggningsuppgifter har ändrats: kassera gammal sessionsnyckel */
		g_qrz_session_key[0] = '\0';
		copy_str(g_qrz_session_user, sizeof(g_qrz_session_user), username);
		copy_str(g_qrz_session_pass, sizeof(g_qrz_session_pass), password);
	}
	copy_str(active_key, sizeof(active_key), g_qrz_session_key);
	pthread_mutex_unlock(&g_qrz_mutex);

	/* 2. Logga in om sessionsnyckel saknas (aldrig under g_qrz_mutex så TUI aldrig fryser) */
	if (active_key[0] == '\0') {
		pthread_mutex_lock(&g_qrz_login_mutex);
		pthread_mutex_lock(&g_qrz_mutex);
		copy_str(active_key, sizeof(active_key), g_qrz_session_key);
		pthread_mutex_unlock(&g_qrz_mutex);

		if (active_key[0] == '\0') {
			char err[128] = "";
			if (qrz_login_fetch_key(username, password, active_key, sizeof(active_key), err, sizeof(err))) {
				pthread_mutex_lock(&g_qrz_mutex);
				copy_str(g_qrz_session_key, sizeof(g_qrz_session_key), active_key);
				pthread_mutex_unlock(&g_qrz_mutex);
			}
		}
		pthread_mutex_unlock(&g_qrz_login_mutex);
		if (active_key[0] == '\0') return 0;
	}

	/* 3. Gör sökningen */
	char res_name[64] = "", res_qth[64] = "", res_grid[16] = "";
	int status = qrz_query_call(active_key, clean_call, res_name, sizeof(res_name),
				    res_qth, sizeof(res_qth), res_grid, sizeof(res_grid));

	/* Om sessionen hade gått ut (-2), logga in på nytt och försök en gång till */
	if (status == -2) {
		pthread_mutex_lock(&g_qrz_login_mutex);
		int login_ok = 0;
		pthread_mutex_lock(&g_qrz_mutex);
		if (g_qrz_session_key[0] != '\0' && strcmp(g_qrz_session_key, active_key) != 0) {
			/* En annan tråd har redan förnyat sessionsnyckeln – återanvänd den */
			copy_str(active_key, sizeof(active_key), g_qrz_session_key);
			login_ok = 1;
		} else {
			g_qrz_session_key[0] = '\0';
		}
		pthread_mutex_unlock(&g_qrz_mutex);

		if (!login_ok) {
			char err[128] = "";
			login_ok = qrz_login_fetch_key(username, password, active_key, sizeof(active_key), err, sizeof(err));
			if (login_ok) {
				pthread_mutex_lock(&g_qrz_mutex);
				copy_str(g_qrz_session_key, sizeof(g_qrz_session_key), active_key);
				pthread_mutex_unlock(&g_qrz_mutex);
			}
		}
		pthread_mutex_unlock(&g_qrz_login_mutex);

		if (login_ok) {
			status = qrz_query_call(active_key, clean_call, res_name, sizeof(res_name),
						res_qth, sizeof(res_qth), res_grid, sizeof(res_grid));
		} else {
			status = -1;
		}
	}

	/* Cacha endast definitiva resultat (träff=1 eller saknas=0), aldrig nätverksfel (<0) */
	if (status >= 0) {
		store_qrz_cache(clean_call, res_name, res_qth, res_grid, status == 1);
	}

	if (status == 1) {
		if (name_out && name_sz > 0) copy_str(name_out, name_sz, res_name);
		if (qth_out && qth_sz > 0)   copy_str(qth_out, qth_sz, res_qth);
		if (grid_out && grid_sz > 0)  copy_str(grid_out, grid_sz, res_grid);
		return 1;
	}

	return 0;
}

/**
 * @brief Återanvändbar bakgrundstråd för QRZ.COM-uppslag (högst en tråd åt gången).
 */
static void *qrz_worker_thread(void *raw_arg)
{
	(void)raw_arg;
	while (!atomic_load(&g_qrz_abort)) {
		QrzWorkerArg job;
		memset(&job, 0, sizeof(job));
		pthread_mutex_lock(&g_qrz_mutex);
		while (!atomic_load(&g_qrz_abort) && !g_qrz_has_pending_job) {
			pthread_cond_wait(&g_qrz_work_cond, &g_qrz_mutex);
		}
		if (atomic_load(&g_qrz_abort)) {
			pthread_mutex_unlock(&g_qrz_mutex);
			break;
		}
		job = g_qrz_pending_job;
		g_qrz_has_pending_job = 0;
		pthread_mutex_unlock(&g_qrz_mutex);

		char name[64] = "", qth[64] = "", grid[16] = "";
		int hit = 0;
		if (!atomic_load(&g_qrz_abort)) {
			hit = qrz_lookup(job.user, job.pass, job.call,
					 name, sizeof(name), qth, sizeof(qth), grid, sizeof(grid));
		}

		pthread_mutex_lock(&g_qrz_mutex);
		if (!atomic_load(&g_qrz_abort) && g_qrz_async.req_id == job.req_id) {
			g_qrz_async.res_found = hit;
			g_qrz_async.res_force_overwrite = job.force_overwrite;
			copy_str(g_qrz_async.res_call, sizeof(g_qrz_async.res_call), job.call);
			copy_str(g_qrz_async.res_name, sizeof(g_qrz_async.res_name), name);
			copy_str(g_qrz_async.res_qth,  sizeof(g_qrz_async.res_qth),  qth);
			copy_str(g_qrz_async.res_grid, sizeof(g_qrz_async.res_grid), grid);
			g_qrz_async.has_result = 1;
			g_qrz_async.active = 0;
		}
		pthread_mutex_unlock(&g_qrz_mutex);
	}
	return NULL;
}

/**
 * @brief Köar en asynkron bakgrundssökning mot QRZ.COM på en återanvändbar arbetstråd.
 */
void start_qrz_background_lookup_ex(const char *username, const char *password,
				    const char *call_in, int force_overwrite)
{
	if (atomic_load(&g_qrz_abort)) return;
	if (username == NULL || username[0] == '\0' || password == NULL || password[0] == '\0') return;
	if (call_in == NULL || call_in[0] == '\0') return;

	pthread_mutex_lock(&g_qrz_mutex);
	if (g_qrz_async.active && strcasecmp(g_qrz_async.req_call, call_in) == 0 &&
	    (!force_overwrite || g_qrz_async.req_force_overwrite)) {
		pthread_mutex_unlock(&g_qrz_mutex);
		return;
	}

	g_qrz_async.req_id++;
	copy_str(g_qrz_async.req_call, sizeof(g_qrz_async.req_call), call_in);
	to_upper_str(g_qrz_async.req_call);
	g_qrz_async.req_force_overwrite = force_overwrite ? 1 : 0;
	g_qrz_async.has_result = 0;
	g_qrz_async.active = 1;

	g_qrz_pending_job.req_id = g_qrz_async.req_id;
	g_qrz_pending_job.force_overwrite = force_overwrite ? 1 : 0;
	copy_str(g_qrz_pending_job.user, sizeof(g_qrz_pending_job.user), username);
	copy_str(g_qrz_pending_job.pass, sizeof(g_qrz_pending_job.pass), password);
	copy_str(g_qrz_pending_job.call, sizeof(g_qrz_pending_job.call), g_qrz_async.req_call);
	g_qrz_has_pending_job = 1;

	if (!g_qrz_worker_started) {
		if (pthread_create(&g_qrz_worker_thr, NULL, qrz_worker_thread, NULL) == 0) {
			g_qrz_worker_started = 1;
		} else {
			g_qrz_async.active = 0;
			g_qrz_has_pending_job = 0;
		}
	}
	pthread_cond_signal(&g_qrz_work_cond);
	pthread_mutex_unlock(&g_qrz_mutex);
}

void start_qrz_background_lookup(const char *username, const char *password, const char *call_in)
{
	start_qrz_background_lookup_ex(username, password, call_in, 0);
}

/**
 * @brief Kontrollerar om QRZ-bakgrundsuppslagningen blivit klar och uppdaterar formuläret vid träff.
 * @param qso Aktuellt QSO.
 * @param st Stationsinställningar.
 * @param active_field Aktuellt inmatningsfält.
 * @param cursor_pos Pekare till markörposition.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbuffert.
 * @param current_qrb Buffer för QRB-sträng.
 * @param qrb_sz Storlek på QRB-buffert.
 */
void poll_qrz_background_result(QSO *qso, const QSOList *log_list,
				const StationSettings *st,
				int active_field, int *cursor_pos,
				char *status_msg, size_t status_sz,
				char *current_qrb, size_t qrb_sz)
{
	int has_result = 0;
	int res_found = 0;
	int res_force = 0;
	char res_call[32] = "", res_name[64] = "", res_qth[64] = "", res_grid[16] = "";

	pthread_mutex_lock(&g_qrz_mutex);
	if (g_qrz_async.has_result) {
		has_result = 1;
		res_found = g_qrz_async.res_found;
		res_force = g_qrz_async.res_force_overwrite;
		copy_str(res_call, sizeof(res_call), g_qrz_async.res_call);
		copy_str(res_name, sizeof(res_name), g_qrz_async.res_name);
		copy_str(res_qth,  sizeof(res_qth),  g_qrz_async.res_qth);
		copy_str(res_grid, sizeof(res_grid), g_qrz_async.res_grid);
		g_qrz_async.has_result = 0;
	}
	pthread_mutex_unlock(&g_qrz_mutex);

	if (!has_result) return;

	/* Kontrollera att det aktuella QSO:t fortfarande har samma signal */
	if (qso->call[0] == '\0' || strcasecmp(qso->call, res_call) != 0) {
		return;
	}

	if (res_found) {
		if (strcmp(res_name, "-SK-") == 0) {
			copy_str(qso->name, sizeof(qso->name), "-SK-");
			qso->qth[0] = '\0';
			qso->gridsquare[0] = '\0';
			if (qso->comment[0] == '\0') {
				copy_str(qso->comment, sizeof(qso->comment), "SILENT KEY");
			}
			if (current_qrb && qrb_sz > 0) copy_str(current_qrb, qrb_sz, "-");
			if (active_field == FLD_NAME && cursor_pos) *cursor_pos = 0;
			copy_str(status_msg, status_sz, i18n(MSG_LKUP_QRZ_SK));
			return;
		}

		int updated = 0;
		if ((res_force || qso->name[0] == '\0') && res_name[0] != '\0') {
			copy_str(qso->name, sizeof(qso->name), res_name);
			if (active_field == FLD_NAME && cursor_pos) {
				*cursor_pos = utf8_display_width(qso->name);
			}
			updated = 1;
		}
		if ((res_force || qso->qth[0] == '\0') && res_qth[0] != '\0') {
			copy_str(qso->qth, sizeof(qso->qth), res_qth);
			if (active_field == FLD_QTH && cursor_pos) {
				*cursor_pos = utf8_display_width(qso->qth);
			}
			updated = 1;
		}
		if ((res_force || qso->gridsquare[0] == '\0') && res_grid[0] != '\0') {
			copy_str(qso->gridsquare, sizeof(qso->gridsquare), res_grid);
			if (active_field == FLD_GRID && cursor_pos) {
				*cursor_pos = utf8_display_width(qso->gridsquare);
			}
			updated = 1;
		}
		if (qso->dxcc[0] == '\0' && qso->call[0] != '\0') {
			lookup_dxcc(qso->call, qso->dxcc, sizeof(qso->dxcc));
		}

		if (current_qrb && qrb_sz > 0) {
			compute_qrb_str(st, qso, current_qrb, qrb_sz);
		}

		if (updated || status_msg[0] == '\0' || strstr(status_msg, "QRZ")) {
			if (res_grid[0] != '\0') {
				snprintf(status_msg, status_sz, "QRZ: %s, %s (%s)", res_name, res_qth, res_grid);
			} else {
				snprintf(status_msg, status_sz, "QRZ: %s, %s", res_name, res_qth);
			}
		}
	} else {
		if (res_force && log_list != NULL &&
		    lookup_call_from_log(qso, log_list, st, 1, active_field, cursor_pos,
					 status_msg, status_sz,
					 current_qrb, qrb_sz, NULL, 0)) {
			return;
		}
		if (status_msg[0] == '\0' || strstr(status_msg, "QRZ")) {
			if (res_force && log_list != NULL) {
				snprintf(status_msg, status_sz,
					 i18n(MSG_QRZ_NO_MATCH_BOTH), res_call);
			} else {
				snprintf(status_msg, status_sz, i18n(MSG_LKUP_QRZ_NO_MATCH), res_call);
			}
		}
	}
}

#define QRZ_LOGBOOK_URL "https://logbook.qrz.com/api"

/**
 * @brief Hjälpfunktion för att lägga till en ADIF-tagg i en strängbuffert.
 */
static void append_adif_tag_buf(char *buf, size_t buf_sz, size_t *offset, const char *tag, const char *val)
{
	/* Reservera alltid 6 byte för avslutande "<EOR>" + NUL så att taggar aldrig klipps mitt itu */
	if (!buf || !offset || buf_sz <= 6 || *offset >= buf_sz - 6 || !tag || !val || val[0] == '\0') return;
	size_t avail = (buf_sz - 6) - *offset;
	int needed = snprintf(NULL, 0, "<%s:%zu>%s ", tag, strlen(val), val);
	if (needed <= 0 || (size_t)needed >= avail) return;
	int written = snprintf(buf + *offset, avail, "<%s:%zu>%s ", tag, strlen(val), val);
	if (written > 0 && (size_t)written < avail) {
		*offset += (size_t)written;
	}
}

/**
 * @brief Bygger en ADIF-post för ett enskilt QSO anpassad för QRZ.COM Logbook API.
 */
void qrz_build_adif_record(const QSO *qso, const StationSettings *st, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!qso) return;

	char clean_date[16] = "", clean_time[16] = "", clean_band[16] = "";
	normalize_date_adif(qso->date, clean_date, sizeof(clean_date));
	normalize_time_adif(qso->time_utc, clean_time, sizeof(clean_time));

	char raw_band[16] = "";
	if (qso->band[0] != '\0' && strcmp(qso->band, "?") != 0 && strcmp(qso->band, "-") != 0) {
		copy_str(raw_band, sizeof(raw_band), qso->band);
	} else if (qso->freq[0] != '\0') {
		resolve_band_from_freq(qso->freq, raw_band, sizeof(raw_band));
	}
	if (raw_band[0] != '\0' && strcmp(raw_band, "?") != 0 && strcmp(raw_band, "-") != 0) {
		normalize_band_adif(raw_band, clean_band, sizeof(clean_band));
		for (char *c = clean_band; *c != '\0'; ++c) {
			*c = (char)tolower((unsigned char)*c);
		}
	}

	char clean_freq[32] = "";
	copy_str(clean_freq, sizeof(clean_freq), qso->freq);
	for (char *c = clean_freq; *c != '\0'; ++c) {
		if (*c == ',') *c = '.';
	}

	size_t off = 0;
	append_adif_tag_buf(out, out_sz, &off, "CALL", qso->call);
	append_adif_tag_buf(out, out_sz, &off, "NAME", qso->name);
	append_adif_tag_buf(out, out_sz, &off, "QSO_DATE", clean_date);
	append_adif_tag_buf(out, out_sz, &off, "TIME_ON", clean_time);
	append_adif_tag_buf(out, out_sz, &off, "FREQ", clean_freq);
	append_adif_tag_buf(out, out_sz, &off, "BAND", clean_band);
	append_adif_tag_buf(out, out_sz, &off, "MODE", qso->mode);
	append_adif_tag_buf(out, out_sz, &off, "RST_SENT", qso->rst_sent);
	append_adif_tag_buf(out, out_sz, &off, "RST_RCVD", qso->rst_rcvd);
	append_adif_tag_buf(out, out_sz, &off, "GRIDSQUARE", qso->gridsquare);
	append_adif_tag_buf(out, out_sz, &off, "QTH", qso->qth);
	append_adif_tag_buf(out, out_sz, &off, "COUNTRY", qso->dxcc);
	append_adif_tag_buf(out, out_sz, &off, "COMMENT", qso->comment);
	append_adif_tag_buf(out, out_sz, &off, "DISTANCE", qso->distance);
	append_adif_tag_buf(out, out_sz, &off, "CONTEST_ID", qso->contest_id);
	if (qso->stx[0] != '\0') {
		int stx_digits = 1;
		for (const char *p = qso->stx; *p != '\0'; ++p) {
			if (*p < '0' || *p > '9') {
				stx_digits = 0;
				break;
			}
		}
		append_adif_tag_buf(out, out_sz, &off, stx_digits ? "STX" : "STX_STRING", qso->stx);
	}
	if (qso->srx[0] != '\0') {
		int srx_digits = 1;
		for (const char *p = qso->srx; *p != '\0'; ++p) {
			if (*p < '0' || *p > '9') {
				srx_digits = 0;
				break;
			}
		}
		append_adif_tag_buf(out, out_sz, &off, srx_digits ? "SRX" : "SRX_STRING", qso->srx);
	}
	append_adif_tag_buf(out, out_sz, &off, "CQZ", qso->cqz);
	append_adif_tag_buf(out, out_sz, &off, "ITUZ", qso->ituz);
	if (st != NULL) {
		append_adif_tag_buf(out, out_sz, &off, "STATION_CALLSIGN", st->call);
		const char *op = qso_effective_operator(qso, st);
		append_adif_tag_buf(out, out_sz, &off, "OPERATOR", op);
		append_adif_tag_buf(out, out_sz, &off, "MY_NAME", st->name);
		append_adif_tag_buf(out, out_sz, &off, "MY_CITY", st->qth);
		{
			char my_grid[16];
			copy_str(my_grid, sizeof(my_grid), st->gridsquare);
			if (db_is_open()) {
				char en[8] = "";
				if (db_get_meta("contest_enabled", en, sizeof(en)) == 1 &&
				    atoi(en) == 1) {
					ContestState cs;
					contest_state_load_from_db(&cs, NULL);
					if (cs.enabled) {
						copy_str(my_grid, sizeof(my_grid),
							 contest_effective_grid(&cs, st));
					}
				}
			}
			append_adif_tag_buf(out, out_sz, &off, "MY_GRIDSQUARE", my_grid);
		}
		append_adif_tag_buf(out, out_sz, &off, "MY_CQ_ZONE", st->cq_zone);
		append_adif_tag_buf(out, out_sz, &off, "MY_ITU_ZONE", st->itu_zone);
		append_adif_tag_buf(out, out_sz, &off, "MY_STATE", st->state);
		append_adif_tag_buf(out, out_sz, &off, "MY_CNTY", st->county);
	}
	if (off + 5 < out_sz) {
		memcpy(out + off, "<EOR>", 6);
	}
}

/**
 * @brief Extraherar värdet för en nyckel i QRZ Logbook API-svaret (t.ex. RESULT=... eller REASON=...).
 */
static int extract_kv_param(const char *resp, const char *key, char *out, size_t out_sz)
{
	if (!resp || !key || !out || out_sz == 0) return 0;
	out[0] = '\0';

	size_t klen = strlen(key);
	const char *p = resp;
	while (*p) {
		if ((p == resp || *(p - 1) == '&' || *(p - 1) == '\n' || *(p - 1) == '\r') &&
		    strncasecmp(p, key, klen) == 0 && p[klen] == '=') {
			const char *val_start = p + klen + 1;
			const char *val_end = val_start;
			while (*val_end && *val_end != '&' && *val_end != '\r' && *val_end != '\n') {
				val_end++;
			}
			size_t len = (size_t)(val_end - val_start);
			if (len >= out_sz) len = out_sz - 1;
			memcpy(out, val_start, len);
			out[len] = '\0';
			xml_unescape_str(out);
			trim_str(out);
			return 1;
		}
		p++;
	}
	return 0;
}

/**
 * @brief Tolkar svaret från QRZ.COM Logbook API.
 */
int qrz_parse_logbook_response(const char *resp, char *err_out, size_t err_sz)
{
	if (err_out && err_sz > 0) err_out[0] = '\0';
	if (!resp || resp[0] == '\0') {
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_EMPTY_RESP));
		return 0;
	}

	char result[64] = "";
	char status[64] = "";
	char reason[256] = "";
	extract_kv_param(resp, "RESULT", result, sizeof(result));
	extract_kv_param(resp, "STATUS", status, sizeof(status));
	extract_kv_param(resp, "REASON", reason, sizeof(reason));

	if (strcasecmp(result, "OK") == 0 || strcasecmp(result, "REPLACE") == 0) {
		return 1;
	}
	if (result[0] == '\0' && strcasecmp(status, "OK") == 0) {
		return 1;
	}

	if (err_out && err_sz > 0) {
		if (reason[0] != '\0') {
			copy_str(err_out, err_sz, reason);
		} else if (strcasecmp(result, "AUTH") == 0 || strcasecmp(status, "AUTH") == 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_AUTH));
		} else {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_FAILED));
		}
	}
	return 0;
}

/**
 * @brief Validerar att en sträng är ett numeriskt QRZ LOGID (1..31 siffror).
 * @param s Sträng att kontrollera.
 * @return 1 om giltigt LOGID, annars 0.
 */
int qrz_is_valid_logid(const char *s)
{
	if (!s || s[0] == '\0') return 0;
	size_t len = 0;
	for (const char *p = s; *p != '\0'; ++p) {
		if (*p < '0' || *p > '9') return 0;
		len++;
		if (len >= 32) return 0;
	}
	return 1;
}

/**
 * @brief Extraherar och validerar LOGID ur ett svarsmeddelande från QRZ Logbook API.
 * @param resp Råsvar från QRZ Logbook API.
 * @param logid_out Målbuffer för extraherat LOGID (kan vara NULL).
 * @param logid_sz Storlek på målbuffer.
 * @return 1 om giltigt LOGID hittades, annars 0.
 */
int qrz_extract_logid(const char *resp, char *logid_out, size_t logid_sz)
{
	if (logid_out && logid_sz > 0) logid_out[0] = '\0';
	if (!resp || resp[0] == '\0') return 0;

	char buf[32] = "";
	if (!extract_kv_param(resp, "LOGID", buf, sizeof(buf))) {
		return 0;
	}
	if (!qrz_is_valid_logid(buf)) {
		return 0;
	}
	if (logid_out && logid_sz > 0) {
		copy_str(logid_out, logid_sz, buf);
	}
	return 1;
}

/**
 * @brief Tolkar svar från QRZ Logbook API vid ACTION=DELETE.
 * @param resp Råsvar från QRZ Logbook API.
 * @param deleted_count_out Antal raderade poster enligt COUNT (kan vara NULL).
 * @param err_out Felmeddelande vid misslyckande (kan vara NULL).
 * @param err_sz Storlek på felbuffer.
 * @return 1 vid OK/PARTIAL, annars 0.
 */
int qrz_parse_delete_response(const char *resp, int *deleted_count_out,
			      char *err_out, size_t err_sz)
{
	if (deleted_count_out) *deleted_count_out = 0;
	if (err_out && err_sz > 0) err_out[0] = '\0';
	if (!resp || resp[0] == '\0') {
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_EMPTY_RESP));
		return 0;
	}

	char result[64] = "";
	char status[64] = "";
	char count_str[32] = "";
	char reason[256] = "";
	extract_kv_param(resp, "RESULT", result, sizeof(result));
	extract_kv_param(resp, "STATUS", status, sizeof(status));
	extract_kv_param(resp, "COUNT", count_str, sizeof(count_str));
	extract_kv_param(resp, "REASON", reason, sizeof(reason));

	if (strcasecmp(result, "OK") == 0 || strcasecmp(result, "PARTIAL") == 0 ||
	    (result[0] == '\0' && strcasecmp(status, "OK") == 0)) {
		if (deleted_count_out) {
			if (count_str[0] != '\0') {
				int c = atoi(count_str);
				*deleted_count_out = (c >= 0) ? c : 0;
			} else {
				*deleted_count_out = -1; /* COUNT saknas i svaret */
			}
		}
		return 1;
	}

	if (err_out && err_sz > 0) {
		if (reason[0] != '\0') {
			copy_str(err_out, err_sz, reason);
		} else if (strcasecmp(result, "AUTH") == 0 || strcasecmp(status, "AUTH") == 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_AUTH));
		} else {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_DEL_FAILED));
		}
	}
	return 0;
}

/**
 * @brief Skickar ett QSO direkt till QRZ.COM Logbook via dess HTTPS API (ACTION=INSERT)
 * och extraherar valfritt tilldelat LOGID.
 */
int qrz_logbook_insert_ex(const char *api_key, const QSO *qso, const StationSettings *st,
			  char *logid_out, size_t logid_sz,
			  char *err_out, size_t err_sz)
{
	if (logid_out && logid_sz > 0) logid_out[0] = '\0';
	if (err_out && err_sz > 0) err_out[0] = '\0';

	if (!api_key || api_key[0] == '\0') {
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_API_KEY));
		}
		return 0;
	}
	if (!qso || qso->call[0] == '\0') {
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_CALL));
		}
		return 0;
	}

	/* Om QSO:t redan har LOGID raderas den gamla QRZ-posten först, så att
	 * ändrad signal/band/datum/tid inte lämnar en föräldralös post. */
	if (qrz_is_valid_logid(qso->qrz_logid)) {
		const char *old_id[1] = { qso->qrz_logid };
		char del_err[192] = "";
		if (!qrz_logbook_delete(api_key, old_id, 1, NULL, del_err, sizeof(del_err))) {
			int gone = (strcasestr(del_err, "not found") != NULL ||
				    strcasestr(del_err, "no match") != NULL);
			if (!gone) {
				if (err_out && err_sz > 0) {
					copy_str(err_out, err_sz,
						 del_err[0] ? del_err : i18n(MSG_QRZ_ERR_DEL_FAILED));
				}
				return 0;
			}
		}
	}

	char adif_buf[4096];
	qrz_build_adif_record(qso, st, adif_buf, sizeof(adif_buf));

	CURL *curl = curl_easy_init();
	if (!curl) {
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_CURL_INIT));
		return 0;
	}

	char clean_key[64];
	copy_str(clean_key, sizeof(clean_key), api_key);
	trim_str(clean_key);

	char *enc_key = curl_easy_escape(curl, clean_key, 0);
	char *enc_adif = curl_easy_escape(curl, adif_buf, 0);

	const char *k_str = enc_key ? enc_key : clean_key;
	const char *a_str = enc_adif ? enc_adif : adif_buf;
	size_t post_sz = strlen(k_str) + strlen(a_str) + 64;
	char *post_fields = malloc(post_sz);
	if (!post_fields) {
		if (enc_key) curl_free(enc_key);
		if (enc_adif) curl_free(enc_adif);
		curl_easy_cleanup(curl);
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_OOM_UPLOAD));
		return 0;
	}
	snprintf(post_fields, post_sz,
		 "KEY=%s&ACTION=INSERT&OPTION=REPLACE&ADIF=%s",
		 k_str, a_str);

	if (enc_key) curl_free(enc_key);
	if (enc_adif) curl_free(enc_adif);

	CurlBuf resp = {malloc(1), 0};
	if (resp.data) resp.data[0] = '\0';

	curl_easy_setopt(curl, CURLOPT_URL, QRZ_LOGBOOK_URL);
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, qrz_xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&resp);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, QRZ_AGENT);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif

	CURLcode res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);
	free(post_fields);

	if (res != CURLE_OK || resp.data == NULL) {
		if (resp.data) free(resp.data);
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NET));
		}
		return 0;
	}

	int ok = qrz_parse_logbook_response(resp.data, err_out, err_sz);
	if (ok && logid_out && logid_sz > 0) {
		qrz_extract_logid(resp.data, logid_out, logid_sz);
	}
	free(resp.data);
	return ok;
}

int qrz_delete_enabled_for_station(const StationSettings *st)
{
	if (!st) return 0;
	return ((st->qrz_log_enabled == QRZ_LOG_AUTO ||
		 st->qrz_log_enabled == QRZ_LOG_MANUAL) &&
		st->qrz_api_key[0] != '\0') ? 1 : 0;
}

static void qrz_note_deleted_id(const char **deleted_ids_out, size_t deleted_ids_cap,
			       size_t *deleted_n, const char *id)
{
	if (!deleted_ids_out || !deleted_n || !id) return;
	if (*deleted_n >= deleted_ids_cap) return;
	deleted_ids_out[*deleted_n] = id;
	(*deleted_n)++;
}

static int qrz_csv_contains_id(const char *csv, const char *id)
{
	if (!csv || !id || id[0] == '\0') return 0;
	const char *p = csv;
	size_t idlen = strlen(id);
	while (*p) {
		while (*p == ' ' || *p == ',') p++;
		if (*p == '\0') break;
		if (strncmp(p, id, idlen) == 0 &&
		    (p[idlen] == '\0' || p[idlen] == ',' || p[idlen] == ' ')) {
			return 1;
		}
		while (*p && *p != ',') p++;
	}
	return 0;
}

int qrz_logbook_delete_collect(const char *api_key, const char * const *logids, size_t count,
			       const char **deleted_ids_out, size_t deleted_ids_cap,
			       size_t *deleted_ids_n_out,
			       int *deleted_count_out, char *err_out, size_t err_sz)
{
	if (deleted_count_out) *deleted_count_out = 0;
	if (deleted_ids_n_out) *deleted_ids_n_out = 0;
	if (err_out && err_sz > 0) err_out[0] = '\0';

	if (!api_key || api_key[0] == '\0') {
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_API_KEY));
		}
		return 0;
	}
	if (!logids || count == 0) {
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_LOGIDS));
		}
		return 0;
	}

	/* Filtrera fram giltiga och unika numeriska LOGID:n */
	const char **valid_ids = malloc(count * sizeof(const char *));
	if (!valid_ids) {
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_MEM));
		return 0;
	}
	size_t valid_cnt = 0;
	for (size_t i = 0; i < count; ++i) {
		if (!qrz_is_valid_logid(logids[i])) continue;
		int dup = 0;
		for (size_t j = 0; j < valid_cnt; ++j) {
			if (strcmp(valid_ids[j], logids[i]) == 0) {
				dup = 1;
				break;
			}
		}
		if (!dup) {
			valid_ids[valid_cnt++] = logids[i];
		}
	}

	if (valid_cnt == 0) {
		free(valid_ids);
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_VALID_IDS));
		}
		return 0;
	}

	char clean_key[64];
	copy_str(clean_key, sizeof(clean_key), api_key);
	trim_str(clean_key);

	int total_deleted = 0;
	size_t deleted_n = 0;
	int incomplete = 0;
	const size_t chunk_max = 50;

	for (size_t start = 0; start < valid_cnt; start += chunk_max) {
		size_t end = start + chunk_max;
		if (end > valid_cnt) end = valid_cnt;

		char csv[2048];
		size_t off = 0;
		csv[0] = '\0';
		for (size_t i = start; i < end; ++i) {
			size_t ilen = strlen(valid_ids[i]);
			size_t need = ilen + (i > start ? 1 : 0);
			if (off + need + 1 >= sizeof(csv)) break;
			if (i > start) csv[off++] = ',';
			memcpy(csv + off, valid_ids[i], ilen);
			off += ilen;
			csv[off] = '\0';
		}

		CURL *curl = curl_easy_init();
		if (!curl) {
			free(valid_ids);
			if (deleted_count_out) *deleted_count_out = total_deleted;
			if (deleted_ids_n_out) *deleted_ids_n_out = deleted_n;
			if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_CURL_INIT));
			return 0;
		}

		char *enc_key = curl_easy_escape(curl, clean_key, 0);
		char post_fields[2560];
		snprintf(post_fields, sizeof(post_fields),
			 "KEY=%s&ACTION=DELETE&LOGIDS=%s",
			 enc_key ? enc_key : clean_key,
			 csv);
		if (enc_key) curl_free(enc_key);

		CurlBuf resp = {malloc(1), 0};
		if (resp.data) resp.data[0] = '\0';

		curl_easy_setopt(curl, CURLOPT_URL, QRZ_LOGBOOK_URL);
		curl_easy_setopt(curl, CURLOPT_POST, 1L);
		curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields);
		curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
		curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, qrz_xferinfo_cb);
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&resp);
		curl_easy_setopt(curl, CURLOPT_USERAGENT, QRZ_AGENT);
		curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
		curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
		curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
		curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
		curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif

		CURLcode res = curl_easy_perform(curl);
		curl_easy_cleanup(curl);

		if (res != CURLE_OK || resp.data == NULL) {
			if (resp.data) free(resp.data);
			free(valid_ids);
			if (deleted_count_out) *deleted_count_out = total_deleted;
			if (deleted_ids_n_out) *deleted_ids_n_out = deleted_n;
			if (err_out && err_sz > 0) {
				copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NET));
			}
			return 0;
		}

		char result[64] = "";
		extract_kv_param(resp.data, "RESULT", result, sizeof(result));
		int chunk_del = -1;
		int ok = qrz_parse_delete_response(resp.data, &chunk_del, err_out, err_sz);
		if (!ok) {
			free(resp.data);
			free(valid_ids);
			if (deleted_count_out) *deleted_count_out = total_deleted;
			if (deleted_ids_n_out) *deleted_ids_n_out = deleted_n;
			return 0;
		}

		if (strcasecmp(result, "PARTIAL") == 0) {
			char resp_ids[2048] = "";
			int identified = extract_kv_param(resp.data, "LOGIDS", resp_ids, sizeof(resp_ids));
			if (!identified) {
				identified = extract_kv_param(resp.data, "LOGID", resp_ids, sizeof(resp_ids));
			}
			if (identified && resp_ids[0] != '\0') {
				for (size_t i = start; i < end; ++i) {
					if (qrz_csv_contains_id(resp_ids, valid_ids[i])) {
						qrz_note_deleted_id(deleted_ids_out, deleted_ids_cap,
								    &deleted_n, valid_ids[i]);
						total_deleted++;
					}
				}
			} else if (chunk_del >= 0) {
				total_deleted += chunk_del;
			}
			incomplete = 1;
			if (err_out && err_sz > 0 && err_out[0] == '\0') {
				copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_DEL_FAILED));
			}
			free(resp.data);
			break;
		}

		/* RESULT=OK: hela chunken räknas som raderad. */
		for (size_t i = start; i < end; ++i) {
			qrz_note_deleted_id(deleted_ids_out, deleted_ids_cap,
					    &deleted_n, valid_ids[i]);
		}
		total_deleted += (chunk_del >= 0) ? chunk_del : (int)(end - start);
		free(resp.data);
	}

	free(valid_ids);
	if (deleted_count_out) *deleted_count_out = total_deleted;
	if (deleted_ids_n_out) *deleted_ids_n_out = deleted_n;
	if (incomplete) return 0;
	return 1;
}

int qrz_logbook_delete(const char *api_key, const char * const *logids, size_t count,
		       int *deleted_count_out, char *err_out, size_t err_sz)
{
	return qrz_logbook_delete_collect(api_key, logids, count, NULL, 0, NULL,
					  deleted_count_out, err_out, err_sz);
}

/**
 * @brief Hämtar loggade QSO:n från QRZ.COM Logbook API (ACTION=FETCH).
 */
int qrz_logbook_fetch(const char *api_key, char **adif_out, size_t *adif_sz,
		      char *err_out, size_t err_sz)
{
	if (err_out && err_sz > 0) err_out[0] = '\0';
	if (adif_out) *adif_out = NULL;
	if (adif_sz) *adif_sz = 0;

	if (!api_key || api_key[0] == '\0') {
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_API_KEY));
		}
		return 0;
	}

	CURL *curl = curl_easy_init();
	if (!curl) {
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_CURL_INIT));
		return 0;
	}

	char clean_key[64];
	copy_str(clean_key, sizeof(clean_key), api_key);
	trim_str(clean_key);

	char *enc_key = curl_easy_escape(curl, clean_key, 0);

	char post_fields[256];
	snprintf(post_fields, sizeof(post_fields),
		 "KEY=%s&ACTION=FETCH&OPTION=TYPE:ADIF",
		 enc_key ? enc_key : clean_key);

	if (enc_key) curl_free(enc_key);

	CurlBuf resp = {malloc(1), 0};
	if (resp.data) resp.data[0] = '\0';

	curl_easy_setopt(curl, CURLOPT_URL, QRZ_LOGBOOK_URL);
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, qrz_xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&resp);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, QRZ_AGENT);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
#if LIBCURL_VERSION_NUM >= 0x075500
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif

	CURLcode res = curl_easy_perform(curl);
	long http_code = 0;
	if (res == CURLE_OK) {
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
	}

	if (res != CURLE_OK || resp.data == NULL || (http_code != 0 && http_code != 200)) {
		curl_easy_cleanup(curl);
		if (resp.data) free(resp.data);
		if (err_out && err_sz > 0) {
			if (res == CURLE_OK && http_code != 200) {
				snprintf(err_out, err_sz, i18n(MSG_QRZ_ERR_HTTP), http_code);
			} else {
				copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NET));
			}
		}
		return 0;
	}

	/* Kontrollera om QRZ svarade med ett felmeddelande (RESULT=FAIL, RESULT=AUTH osv.) */
	char result[64] = "";
	char status[64] = "";
	extract_kv_param(resp.data, "RESULT", result, sizeof(result));
	extract_kv_param(resp.data, "STATUS", status, sizeof(status));

	if (strcasecmp(result, "FAIL") == 0 || strcasecmp(result, "AUTH") == 0 ||
	    strcasecmp(status, "FAIL") == 0 || strcasecmp(status, "AUTH") == 0) {
		qrz_parse_logbook_response(resp.data, err_out, err_sz);
		free(resp.data);
		curl_easy_cleanup(curl);
		return 0;
	}

	/* Lokalisera ADIF-innehållet i svaret med strikt nyckelgräns (start, '&' eller radbrytning) */
	const char *adif_start = NULL;
	const char *p_data = NULL;
	for (const char *s = resp.data; (s = strstr(s, "DATA=")) != NULL; s += 5) {
		if (s == resp.data || s[-1] == '&' || s[-1] == '\n' || s[-1] == '\r') {
			p_data = s;
			break;
		}
	}
	const char *p_adif = NULL;
	for (const char *s = resp.data; (s = strstr(s, "ADIF=")) != NULL; s += 5) {
		if (s == resp.data || s[-1] == '&' || s[-1] == '\n' || s[-1] == '\r') {
			p_adif = s;
			break;
		}
	}
	if (p_data != NULL) {
		adif_start = p_data + 5;
	} else if (p_adif != NULL) {
		adif_start = p_adif + 5;
	} else if (strcasestr(resp.data, "<EOH>") != NULL ||
		   strcasestr(resp.data, "<EOR>") != NULL ||
		   strcasestr(resp.data, "<CALL:") != NULL ||
		   strcasestr(resp.data, "&lt;EOH&gt;") != NULL ||
		   strcasestr(resp.data, "&lt;EOR&gt;") != NULL ||
		   strcasestr(resp.data, "&lt;CALL:") != NULL) {
		adif_start = strchr(resp.data, '<');
		if (!adif_start) {
			adif_start = strstr(resp.data, "&lt;");
		}
	}

	if (!adif_start) {
		if (strcasecmp(result, "OK") == 0 || strcasecmp(status, "OK") == 0) {
			/* Inga QSO fanns på QRZ */
			if (adif_out) {
				*adif_out = strdup("");
				if (!*adif_out) {
					if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_OOM));
					free(resp.data);
					curl_easy_cleanup(curl);
					return 0;
				}
			}
			if (adif_sz) *adif_sz = 0;
			free(resp.data);
			curl_easy_cleanup(curl);
			return 1;
		}
		if (err_out && err_sz > 0) {
			copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_NO_ADIF));
		}
		free(resp.data);
		curl_easy_cleanup(curl);
		return 0;
	}

	while (*adif_start == ' ' || *adif_start == '\r' || *adif_start == '\n') {
		adif_start++;
	}

	/* Avkoda URL-encoding om QRZ har url-enkodat ADIF-innehållet */
	char *final_adif = NULL;
	size_t final_len = 0;
	if (adif_start[0] == '%' && (adif_start[1] == '3' || adif_start[1] == '2')) {
		int unescaped_len = 0;
		char *unescaped = curl_easy_unescape(curl, adif_start, 0, &unescaped_len);
		if (unescaped) {
			final_adif = strdup(unescaped);
			final_len = (size_t)unescaped_len;
			curl_free(unescaped);
		}
	}

	if (!final_adif) {
		final_adif = strdup(adif_start);
		final_len = strlen(adif_start);
	}

	if (!final_adif) {
		if (err_out && err_sz > 0) copy_str(err_out, err_sz, i18n(MSG_QRZ_ERR_OOM_ADIF));
		curl_easy_cleanup(curl);
		free(resp.data);
		return 0;
	}

	/* QRZ Logbook API returnerar ADIF XML/HTML-entitetskodat (&lt;...&gt;) */
	xml_unescape_str(final_adif);
	final_len = strlen(final_adif);

	curl_easy_cleanup(curl);
	free(resp.data);

	if (adif_out) *adif_out = final_adif;
	else free(final_adif);

	if (adif_sz) *adif_sz = final_len;
	return 1;
}
