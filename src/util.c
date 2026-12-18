/**
 * @file util.c
 * @brief Implementation av hjälpfunktioner för strängar, UTF-8, datum, tid, frekvenser och band.
 */

#include "util.h"
#include <ctype.h>
#include <errno.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>

void copy_upper_str(char *dst, size_t dst_sz, const char *src)
{
	if (dst == NULL || dst_sz == 0) return;
	copy_str(dst, dst_sz, src ? src : "");
	trim_str(dst);
	to_upper_str(dst);
}

/**
 * @brief cURL callback som dynamiskt ackumulerar nedladdade bytes till en CurlBuf-struktur.
 * @param ptr Pekare till inkommande data från libcurl.
 * @param size Storlek på varje dataelement.
 * @param nmemb Antal element.
 * @param userdata Pekare till vår CurlBuf-struktur.
 * @return Antal bytes som hanterades (totalt = size * nmemb).
 */
size_t curl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
	if (ptr == NULL || userdata == NULL) return 0;
	if (size != 0 && nmemb > ((size_t)8 * 1024 * 1024) / size) return 0;
	size_t total = size * nmemb;
	CurlBuf *buf = (CurlBuf *)userdata;
	if (buf->len > ((size_t)8 * 1024 * 1024) || total > ((size_t)8 * 1024 * 1024) - buf->len) {
		return 0;
	}
	char *grown = realloc(buf->data, buf->len + total + 1);
	if (grown == NULL) return 0;
	buf->data = grown;
	memcpy(buf->data + buf->len, ptr, total);
	buf->len += total;
	buf->data[buf->len] = '\0';
	return total;
}

/**
 * @brief Säker strängkopiering med garanterad null-terminering och bufferskydd.
 * @param dest Målbuffer.
 * @param dest_size Storlek på målbuffer i bytes.
 * @param src Källsträng (kan vara NULL).
 */
void copy_str(char *dest, size_t dest_size, const char *src)
{
	if (dest == NULL || dest_size == 0) return;
	if (src == NULL) {
		dest[0] = '\0';
		return;
	}
	size_t i = 0;
	while (i + 1 < dest_size && src[i] != '\0') {
		dest[i] = src[i];
		i++;
	}
	dest[i] = '\0';
}

/**
 * @brief Tar bort radbrytningstecken (\\r och \\n) från slutet av en sträng.
 * @param str Strängen som ska trimmas.
 */
void trim_newline(char *str)
{
	if (str == NULL) return;
	size_t len = strlen(str);
	while (len > 0 && (str[len - 1] == '\n' || str[len - 1] == '\r')) {
		str[len - 1] = '\0';
		len--;
	}
}

/**
 * @brief Tar bort inledande och avslutande mellanslag och tabbar.
 * @param str Strängen som ska trimmas.
 */
void trim_str(char *str)
{
	if (str == NULL) return;
	char *start = str;
	while (*start == ' ' || *start == '\t') start++;
	if (start != str) {
		memmove(str, start, strlen(start) + 1);
	}
	size_t len = strlen(str);
	while (len > 0 && (str[len - 1] == ' ' || str[len - 1] == '\t' || str[len - 1] == '\r' || str[len - 1] == '\n')) {
		str[len - 1] = '\0';
		len--;
	}
}

/**
 * @brief Konverterar en ASCII-sträng till versaler (in-place).
 * @param str Strängen som ska omvandlas.
 */
void to_upper_str(char *str)
{
	if (str == NULL) return;
	for (char *p = str; *p; ++p) {
		*p = (char)toupper((unsigned char)*p);
	}
}

/**
 * @brief Hämtar basnamnet för en sökväg (filnamnet efter sista snedstrecket).
 * @param path Sökvägen.
 * @return Pekare till basnamnet i sökvägen.
 */
const char *get_path_basename(const char *path)
{
	if (path == NULL) return "";
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

/**
 * @brief Locale-oberoende flyttalsparser som alltid använder punkt '.' som decimaltecken.
 * @param str Indatasträng.
 * @param endptr Valfri pekare till första tecknet efter parsat tal.
 * @return Parsat flyttal, eller 0.0 om inget tal hittades.
 */
double parse_double_c(const char *str, char **endptr)
{
	if (endptr) *endptr = (char *)str;
	if (!str) return 0.0;

	const char *p = str;
	while (*p && isspace((unsigned char)*p)) p++;

	int neg = 0;
	if (*p == '-') {
		neg = 1;
		p++;
	} else if (*p == '+') {
		p++;
	}

	double val = 0.0;
	int any_digit = 0;
	while (*p >= '0' && *p <= '9') {
		val = val * 10.0 + (double)(*p - '0');
		any_digit = 1;
		p++;
	}

	if (*p == '.' || *p == ',') {
		p++;
		double scale = 0.1;
		while (*p >= '0' && *p <= '9') {
			val += (double)(*p - '0') * scale;
			scale *= 0.1;
			any_digit = 1;
			p++;
		}
	}

	if (!any_digit) {
		if (endptr) *endptr = (char *)str;
		return 0.0;
	}

	if (*p == 'e' || *p == 'E') {
		const char *exp_start = p;
		p++;
		int exp_neg = 0;
		if (*p == '-') {
			exp_neg = 1;
			p++;
		} else if (*p == '+') {
			p++;
		}
		int exp_val = 0;
		int exp_digits = 0;
		while (*p >= '0' && *p <= '9') {
			if (exp_val < 1000) exp_val = exp_val * 10 + (*p - '0');
			exp_digits = 1;
			p++;
		}
		if (exp_digits) {
			double factor = pow(10.0, exp_neg ? -exp_val : exp_val);
			val *= factor;
		} else {
			p = exp_start;
		}
	}

	if (endptr) *endptr = (char *)p;
	return neg ? -val : val;
}

/**
 * @brief Locale-oberoende flyttalsformatering med garanterad punkt '.' som decimaltecken.
 */
void format_double_c(char *out, size_t out_sz, double val, int decimals)
{
	if (!out || out_sz == 0) return;
	if (decimals < 0) decimals = 0;
	if (decimals > 6) decimals = 6;
	snprintf(out, out_sz, "%.*f", decimals, val);
	for (char *p = out; *p != '\0'; ++p) {
		if (*p == ',') *p = '.';
	}
}

/**
 * @brief Beräknar den synliga kolumnbredden för en UTF-8-sträng i terminalen (wcwidth).
 * @param str UTF-8-sträng.
 * @return Antal synliga kolumner.
 */
int utf8_display_width(const char *str)
{
	if (str == NULL) return 0;
	int width = 0;
	const char *p = str;
	mbstate_t ps;
	memset(&ps, 0, sizeof(ps));
	while (*p != '\0') {
		wchar_t wc;
		size_t len = mbrtowc(&wc, p, MB_CUR_MAX, &ps);
		if (len == (size_t)-1 || len == (size_t)-2 || len == 0) {
			if (len == (size_t)-1 || len == (size_t)-2) {
				p++;
				width += 1;
				memset(&ps, 0, sizeof(ps));
			} else {
				break;
			}
		} else {
			int w = wcwidth(wc);
			width += (w >= 0) ? w : 1;
			p += len;
		}
	}
	return width;
}

/**
 * @brief Konverterar en teckenposition (antal unicode-tecken) till byte-offset i en UTF-8-sträng.
 * @param str UTF-8-sträng.
 * @param char_pos Antal tecken från början.
 * @return Byte-offset i strängen.
 */
size_t utf8_char_to_byte(const char *str, int char_pos)
{
	if (str == NULL || char_pos <= 0) return 0;
	size_t byte_idx = 0;
	int cur_char = 0;
	mbstate_t ps;
	memset(&ps, 0, sizeof(ps));
	while (str[byte_idx] != '\0' && cur_char < char_pos) {
		wchar_t wc;
		size_t len = mbrtowc(&wc, str + byte_idx, MB_CUR_MAX, &ps);
		if (len == (size_t)-1 || len == (size_t)-2 || len == 0) {
			byte_idx++;
			memset(&ps, 0, sizeof(ps));
		} else {
			byte_idx += len;
		}
		cur_char++;
	}
	return byte_idx;
}

/**
 * @brief Raderar tecknet omedelbart till vänster om markören i en UTF-8-sträng (backspace).
 * @param str Strängen som redigeras.
 * @param char_pos Pekare till markörens aktuella teckenposition (minskas med 1).
 */
void utf8_backspace_at(char *str, int *char_pos)
{
	if (str == NULL || char_pos == NULL || *char_pos <= 0) return;
	size_t left_byte = utf8_char_to_byte(str, *char_pos - 1);
	size_t cur_byte  = utf8_char_to_byte(str, *char_pos);
	if (cur_byte > left_byte) {
		size_t rest_len = strlen(str + cur_byte);
		memmove(str + left_byte, str + cur_byte, rest_len + 1);
		(*char_pos)--;
	}
}

/**
 * @brief Infogar en fullständig UTF-8-teckensekvens (1-4 bytes) vid angiven markörposition.
 * Markörens teckenposition (char_pos) ökas med exakt 1 oavsett antal bytes.
 */
void utf8_insert_char_at(char *str, size_t max_size, int *char_pos, const char *utf8_seq, size_t seq_len)
{
	if (str == NULL || char_pos == NULL || utf8_seq == NULL || seq_len == 0) return;
	if (*char_pos < 0) *char_pos = 0;
	size_t cur_len = strlen(str);
	if (cur_len + seq_len >= max_size) return;
	size_t byte_idx = utf8_char_to_byte(str, *char_pos);
	memmove(str + byte_idx + seq_len, str + byte_idx, cur_len - byte_idx + 1);
	memcpy(str + byte_idx, utf8_seq, seq_len);
	(*char_pos)++;
}

/**
 * @brief Överskriver UTF-8-tecknet vid given teckenposition (OVR-läge).
 */
void utf8_overwrite_char_at(char *str, size_t max_size, int *char_pos,
			    const char *u8, size_t u8_len)
{
	if (!str || !char_pos || !u8 || u8_len == 0 || max_size < 2) return;
	int cur_w = utf8_display_width(str);
	if (*char_pos >= cur_w) {
		utf8_insert_char_at(str, max_size, char_pos, u8, u8_len);
		return;
	}
	size_t b_start = utf8_char_to_byte(str, *char_pos);
	size_t b_end = utf8_char_to_byte(str, *char_pos + 1);
	size_t total_len = strlen(str);
	size_t old_char_len = (b_end > b_start) ? (b_end - b_start) : 0;
	if (total_len - old_char_len + u8_len + 1 > max_size) return;

	memmove(str + b_start + u8_len, str + b_end, total_len - b_end + 1);
	memcpy(str + b_start, u8, u8_len);
	(*char_pos)++;
}

/**
 * @brief Returnerar aktuell UTC-epoktid i millisekunder (CLOCK_REALTIME).
 */
int64_t utc_epoch_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
	return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

/**
 * @brief Kodar ett bredtecken (wchar_t) till en nollterminerad UTF-8-sekvens.
 * @return Antal skrivna bytes (exkl. nollbyte), eller 0 vid fel.
 */
size_t utf8_encode_wchar(wchar_t wch, char *out, size_t out_sz)
{
	if (out == NULL || out_sz < 2) return 0;
	mbstate_t ps;
	memset(&ps, 0, sizeof(ps));
	char tmp[MB_LEN_MAX + 1];
	size_t u8_len = wcrtomb(tmp, wch, &ps);
	if (u8_len != (size_t)-1 && u8_len > 0) {
		if (u8_len >= out_sz) return 0;
		memcpy(out, tmp, u8_len);
		out[u8_len] = '\0';
		return u8_len;
	}
	if (wch >= 0 && wch < 128) {
		out[0] = (char)wch;
		out[1] = '\0';
		return 1;
	}
	return 0;
}

/**
 * @brief Avkodar vanliga XML/HTML-entiteter (&amp;, &lt;, &gt;, &quot;, &apos;, &#39;) på plats.
 */
void xml_unescape_str(char *str)
{
	if (str == NULL) return;
	static const struct {
		const char *entity;
		size_t len;
		char ch;
	} entities[] = {
		{ "&amp;",  5, '&' },
		{ "&quot;", 6, '"' },
		{ "&apos;", 6, '\'' },
		{ "&#039;", 6, '\'' },
		{ "&#39;",  5, '\'' },
		{ "&lt;",   4, '<' },
		{ "&gt;",   4, '>' }
	};
	char *p = str;
	char *w = str;
	while (*p) {
		if (*p == '&') {
			int matched = 0;
			for (size_t i = 0; i < sizeof(entities) / sizeof(entities[0]); ++i) {
				if (strncmp(p, entities[i].entity, entities[i].len) == 0) {
					*w++ = entities[i].ch;
					p += entities[i].len;
					matched = 1;
					break;
				}
			}
			if (!matched) {
				*w++ = *p++;
			}
		} else {
			*w++ = *p++;
		}
	}
	*w = '\0';
}

/**
 * @brief Infogar en byte/ett ASCII-tecken vid angiven markörposition i en UTF-8-sträng.
 * @param str Strängen som redigeras.
 * @param max_size Maximal storlek på strängens buffer i bytes.
 * @param char_pos Pekare till markörens aktuella teckenposition (ökas med 1 för startbyte).
 * @param ch Tecknet som ska infogas.
 */
void utf8_insert_byte_at(char *str, size_t max_size, int *char_pos, char ch)
{
	if (str == NULL || char_pos == NULL) return;
	if (*char_pos < 0) *char_pos = 0;
	size_t cur_len = strlen(str);
	if (cur_len + 1 >= max_size) return;
	size_t byte_idx = utf8_char_to_byte(str, *char_pos);
	memmove(str + byte_idx + 1, str + byte_idx, cur_len - byte_idx + 1);
	str[byte_idx] = ch;
	if (((unsigned char)ch & 0xC0) != 0x80) {
		(*char_pos)++;
	}
}

/**
 * @brief Skiftlägesokänslig sökning (case-insensitive substring check) för UTF-8-strängar.
 * @param haystack Strängen att söka i.
 * @param needle Delsträngen att söka efter.
 * @return 1 om delsträngen finns, annars 0.
 */
int utf8_contains_ci(const char *haystack, const char *needle)
{
	if (haystack == NULL || needle == NULL) return 0;
	if (needle[0] == '\0') return 1;

	size_t hlen = strlen(haystack);
	size_t nlen = strlen(needle);
	if (nlen > hlen) return 0;

	wchar_t hay_stack[256];
	wchar_t ndl_stack[128];
	wchar_t *w_hay = (hlen + 1 <= 256) ? hay_stack : malloc((hlen + 1) * sizeof(wchar_t));
	wchar_t *w_ndl = (nlen + 1 <= 128) ? ndl_stack : malloc((nlen + 1) * sizeof(wchar_t));
	if (w_hay != NULL && w_ndl != NULL) {
		size_t w_hlen = mbstowcs(w_hay, haystack, hlen + 1);
		size_t w_nlen = mbstowcs(w_ndl, needle, nlen + 1);
		if (w_hlen != (size_t)-1 && w_nlen != (size_t)-1 && w_nlen <= w_hlen) {
			for (size_t i = 0; i < w_hlen; ++i) w_hay[i] = towlower(w_hay[i]);
			for (size_t i = 0; i < w_nlen; ++i) w_ndl[i] = towlower(w_ndl[i]);
			int found = (wcsstr(w_hay, w_ndl) != NULL);
			if (w_hay != hay_stack) free(w_hay);
			if (w_ndl != ndl_stack) free(w_ndl);
			return found;
		}
	}
	if (w_hay != hay_stack) free(w_hay);
	if (w_ndl != ndl_stack) free(w_ndl);

	/* Reservfall för ren ASCII eller om bredteckenkonvertering fallerar */
	for (size_t i = 0; i <= hlen - nlen; ++i) {
		size_t j = 0;
		while (j < nlen && tolower((unsigned char)haystack[i + j]) == tolower((unsigned char)needle[j])) {
			j++;
		}
		if (j == nlen) return 1;
	}
	return 0;
}


/* Frekvens/band: util_freq.c. Sökvägar/seed: util_path.c. */

/**
 * @brief Extraherar endast siffror från en datumsträng för ADIF YYYYMMDD.
 * @param in Rå datumsträng (t.ex. "2026-11-10").
 * @param out Normaliserad datumsträng (t.ex. "20261110").
 * @param out_sz Storlek på målbuffer.
 */
void normalize_date_adif(const char *in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	size_t oj = 0;
	for (const char *p = in ? in : ""; *p != '\0' && oj < out_sz - 1; ++p) {
		if (isdigit((unsigned char)*p)) {
			out[oj++] = *p;
		}
	}
	out[oj] = '\0';
}

/**
 * @brief Extraherar endast siffror från en tidssträng för ADIF HHMM (eller HHMMSS).
 * @param in Rå tidssträng (t.ex. "21:30").
 * @param out Normaliserad tidssträng (t.ex. "2130").
 * @param out_sz Storlek på målbuffer.
 */
void normalize_time_adif(const char *in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	char clean[16];
	size_t cj = 0;
	for (const char *p = in ? in : ""; *p != '\0' && cj < sizeof(clean) - 1; ++p) {
		if (isdigit((unsigned char)*p)) {
			clean[cj++] = *p;
		}
	}
	clean[cj] = '\0';
	if (cj >= 4) {
		clean[4] = '\0';
		copy_str(out, out_sz, clean);
	} else if (cj == 3) {
		snprintf(out, out_sz, "0%s", clean);
	} else {
		copy_str(out, out_sz, in ? in : "");
	}
}

/**
 * @brief Formaterar rått datum till YYYY-MM-DD för visning i UI.
 * @param raw Inkommande datumsträng (t.ex. "20261110").
 * @param out Utdatabuffer (t.ex. "2026-11-10").
 * @param out_sz Storlek på målbuffer.
 */
void format_date_yyyy_mm_dd(const char *raw, char *out, size_t out_sz)
{
	char digits[16];
	normalize_date_adif(raw, digits, sizeof(digits));
	if (strlen(digits) == 8) {
		snprintf(out, out_sz, "%.4s-%.2s-%.2s", digits, digits + 4, digits + 6);
	} else {
		copy_str(out, out_sz, raw ? raw : "");
	}
}

/**
 * @brief Formaterar rå tid till HH:MM för visning i UI.
 * @param raw Inkommande tidssträng (t.ex. "2130").
 * @param out Utdatabuffer (t.ex. "21:30").
 * @param out_sz Storlek på målbuffer.
 */
void format_time_hh_mm(const char *raw, char *out, size_t out_sz)
{
	char digits[16];
	normalize_time_adif(raw, digits, sizeof(digits));
	if (strlen(digits) >= 4) {
		snprintf(out, out_sz, "%.2s:%.2s", digits, digits + 2);
	} else {
		copy_str(out, out_sz, raw ? raw : "");
	}
}

/**
 * @brief Tolkar tidszon-offset från inställningar (t.ex. "+0100", "+02:00", "+1", "-0500", "UTC+2").
 * @param tz_str Tidszonsträng.
 * @param offset_sec_out Pekare till variabel som tar emot offset i sekunder.
 * @return 1 om giltig offset hittades, annars 0.
 */
int parse_tz_offset_seconds(const char *tz_str, long *offset_sec_out)
{
	if (tz_str == NULL || offset_sec_out == NULL) return 0;
	const char *p = tz_str;
	while (*p == ' ' || *p == '\t') p++;
	int had_utc = 0;
	if (strncasecmp(p, "UTC", 3) == 0 || strncasecmp(p, "GMT", 3) == 0) {
		had_utc = 1;
		p += 3;
		while (*p == ' ' || *p == '\t') p++;
	}
	if (*p == '\0') {
		if (had_utc) {
			*offset_sec_out = 0;
			return 1;
		}
		return 0;
	}

	int sign = 1;
	if (*p == '+') {
		sign = 1;
		p++;
	} else if (*p == '-') {
		sign = -1;
		p++;
	}

	if (!isdigit((unsigned char)*p)) return 0;

	int hours = 0, mins = 0;
	const char *colon = strchr(p, ':');
	if (colon != NULL) {
		hours = atoi(p);
		mins  = atoi(colon + 1);
	} else {
		char digits[8];
		size_t dj = 0;
		while (isdigit((unsigned char)p[dj]) && dj < sizeof(digits) - 1) {
			digits[dj] = p[dj];
			dj++;
		}
		digits[dj] = '\0';
		if (dj == 0) return 0;
		if (dj <= 2) {
			hours = atoi(digits);
			mins  = 0;
		} else {
			int val = atoi(digits);
			hours = val / 100;
			mins  = val % 100;
		}
	}

	if (hours > 14 || mins < 0 || mins >= 60) return 0;
	*offset_sec_out = (long)sign * ((long)hours * 3600L + (long)mins * 60L);
	return 1;
}

/**
 * @brief Genererar aktuella UTC-strängar för datum (YYYY-MM-DD), tid (HH:MM) och statusrad.
 * @param date_buf Buffer för datum.
 * @param date_sz Storlek på datumbuffert.
 * @param time_buf Buffer för tid.
 * @param time_sz Storlek på tidsbuffert.
 * @param top_buf Buffer för statusfält i överkant.
 * @param top_sz Storlek på statusbuffert.
 */
void get_utc_strings(char *date_buf, size_t date_sz,
		     char *time_buf, size_t time_sz,
		     char *top_buf, size_t top_sz)
{
	time_t now = time(NULL);
	struct tm utc_tm;
	if (gmtime_r(&now, &utc_tm) != NULL) {
		if (date_buf) strftime(date_buf, date_sz, "%Y-%m-%d", &utc_tm);
		if (time_buf) strftime(time_buf, time_sz, "%H:%M", &utc_tm);
		if (top_buf)  strftime(top_buf, top_sz, "%Y-%m-%d %H:%M UTC", &utc_tm);
	}
}

/**
 * @brief Sanerar en sträng till giltig UTF-8 och lagar dubbelkodad UTF-8 samt Latin-1-bytes.
 */
static void trim_trailing_incomplete_utf8(char *buf, size_t *len_inout)
{
	if (!buf || !len_inout || *len_inout == 0) return;
	size_t len = *len_inout;
	size_t back = 0;
	while (back < len && back < 3 && ((unsigned char)buf[len - 1 - back] & 0xC0) == 0x80) {
		back++;
	}
	if (back < len) {
		unsigned char lead = (unsigned char)buf[len - 1 - back];
		size_t need = 1;
		if ((lead & 0xE0) == 0xC0) need = 2;
		else if ((lead & 0xF0) == 0xE0) need = 3;
		else if ((lead & 0xF8) == 0xF0) need = 4;
		if (need > 1 && (back + 1) < need) {
			len -= (back + 1);
			buf[len] = '\0';
			*len_inout = len;
		}
	}
}

void sanitize_to_utf8(const char *src, char *dest, size_t dest_sz)
{
	if (dest == NULL || dest_sz == 0) return;
	dest[0] = '\0';
	if (src == NULL || src[0] == '\0') return;

	char temp[512];
	size_t slen = strlen(src);
	int truncated_src = 0;
	if (slen >= sizeof(temp)) {
		slen = sizeof(temp) - 1;
		truncated_src = 1;
	}
	memcpy(temp, src, slen);
	temp[slen] = '\0';
	if (truncated_src) {
		trim_trailing_incomplete_utf8(temp, &slen);
	}

	char buf2[512];
	size_t b2_idx = 0;
	for (size_t i = 0; i < slen && b2_idx + 4 < sizeof(buf2);) {
		/* Generell avkodning av dubbelkodad UTF-8 (Latin-1 U+0080..U+00FF):
		0xC3 0x83 0xC2 [0x80..0xBF] -> 0xC3 [0x80..0xBF]
		0xC3 0x82 0xC2 [0x80..0xBF] -> 0xC2 [0x80..0xBF] */
		if (i + 4 <= slen &&
		    (unsigned char)temp[i] == 0xC3 &&
		    ((unsigned char)temp[i + 1] == 0x83 || (unsigned char)temp[i + 1] == 0x82) &&
		    (unsigned char)temp[i + 2] == 0xC2 &&
		    ((unsigned char)temp[i + 3] & 0xC0) == 0x80) {
			buf2[b2_idx++] = ((unsigned char)temp[i + 1] == 0x83) ? (char)0xC3 : (char)0xC2;
			buf2[b2_idx++] = temp[i + 3];
			i += 4;
		} else if (i + 3 <= slen && memcmp(temp + i, "\xc3\x83\xc2", 3) == 0) {
			i += 3;
		} else {
			buf2[b2_idx++] = temp[i++];
		}
	}
	buf2[b2_idx] = '\0';

	while (b2_idx > 0) {
		if (b2_idx >= 2 && (unsigned char)buf2[b2_idx - 2] == 0xC3 && (unsigned char)buf2[b2_idx - 1] == 0x83) {
			b2_idx -= 2;
			buf2[b2_idx] = '\0';
		} else if ((unsigned char)buf2[b2_idx - 1] == 0xC2 || (unsigned char)buf2[b2_idx - 1] == 0xC3) {
			b2_idx -= 1;
			buf2[b2_idx] = '\0';
		} else {
			break;
		}
	}

	int is_valid_utf8 = 1;
	size_t idx = 0;
	while (idx < b2_idx) {
		unsigned char c = (unsigned char)buf2[idx];
		if (c < 0x80) {
			idx++;
		} else if ((c & 0xE0) == 0xC0) {
			if (idx + 1 >= b2_idx || ((unsigned char)buf2[idx + 1] & 0xC0) != 0x80) {
				is_valid_utf8 = 0;
				break;
			}
			idx += 2;
		} else if ((c & 0xF0) == 0xE0) {
			if (idx + 2 >= b2_idx ||
			    ((unsigned char)buf2[idx + 1] & 0xC0) != 0x80 ||
			    ((unsigned char)buf2[idx + 2] & 0xC0) != 0x80) {
				is_valid_utf8 = 0;
				break;
			}
			idx += 3;
		} else if ((c & 0xF8) == 0xF0) {
			if (idx + 3 >= b2_idx ||
			    ((unsigned char)buf2[idx + 1] & 0xC0) != 0x80 ||
			    ((unsigned char)buf2[idx + 2] & 0xC0) != 0x80 ||
			    ((unsigned char)buf2[idx + 3] & 0xC0) != 0x80) {
				is_valid_utf8 = 0;
				break;
			}
			idx += 4;
		} else {
			is_valid_utf8 = 0;
			break;
		}
	}

	if (is_valid_utf8) {
		copy_str(dest, dest_sz, buf2);
		size_t dlen = strlen(dest);
		if (dlen < b2_idx) {
			trim_trailing_incomplete_utf8(dest, &dlen);
		}
		return;
	}

	size_t d_idx = 0;
	for (size_t i = 0; i < b2_idx; ++i) {
		unsigned char b = (unsigned char)buf2[i];
		size_t need = (b < 0x80) ? 1 : 2;
		if (d_idx + need >= dest_sz) break;
		if (b < 0x80) {
			dest[d_idx++] = (char)b;
		} else {
			dest[d_idx++] = (char)(0xC0 | (b >> 6));
			dest[d_idx++] = (char)(0x80 | (b & 0x3F));
		}
	}
	dest[d_idx] = '\0';
}

/**
 * @brief Kontrollerar om enbart blanksteg/tabbar återstår före nästa ADIF-tagg eller radslut.
 */
static int only_ws_before_next_tag(const char *s)
{
	while (*s != '\0' && *s != '<' && *s != '\r' && *s != '\n') {
		if (*s != ' ' && *s != '\t') {
			return 0;
		}
		s++;
	}
	return 1;
}

/**
 * @brief Returnerar antalet bytes (1..4) för UTF-8-tecknet som börjar på s.
 */
static size_t utf8_char_byte_len(const char *s)
{
	unsigned char b0 = (unsigned char)s[0];
	if ((b0 & 0x80) == 0) return 1;
	if ((b0 & 0xE0) == 0xC0 && ((unsigned char)s[1] & 0xC0) == 0x80) return 2;
	if ((b0 & 0xF0) == 0xE0 &&
	    ((unsigned char)s[1] & 0xC0) == 0x80 &&
	    ((unsigned char)s[2] & 0xC0) == 0x80) return 3;
	if ((b0 & 0xF8) == 0xF0 &&
	    ((unsigned char)s[1] & 0xC0) == 0x80 &&
	    ((unsigned char)s[2] & 0xC0) == 0x80 &&
	    ((unsigned char)s[3] & 0xC0) == 0x80) return 4;
	return 1;
}

/**
 * @brief Beräknar verklig byte-längd för ett ADIF-fält när fältlängden angetts i tecken (UTF-8/mojibake).
 */
static size_t scan_adif_char_len(const char *val_start, int declared_len, size_t byte_len, int merge_mojibake)
{
	size_t pos = 0;
	for (int c = 0; c < declared_len && val_start[pos] != '\0'; ++c) {
		if (pos >= byte_len &&
		    (val_start[pos] == '<' || val_start[pos] == '\r' || val_start[pos] == '\n')) {
			break;
		}
		if (merge_mojibake) {
			unsigned char b0 = (unsigned char)val_start[pos];
			unsigned char b1 = (unsigned char)val_start[pos + 1];
			if (b0 == 0xC3 && (b1 == 0x83 || b1 == 0x82) &&
			    (unsigned char)val_start[pos + 2] == 0xC2 &&
			    ((unsigned char)val_start[pos + 3] & 0xC0) == 0x80) {
				pos += 4;
				continue;
			}
		}
		pos += utf8_char_byte_len(val_start + pos);
	}
	return pos;
}

/**
 * @brief Extraherar ett ADIF-fältvärde med tolerans för både byte- och UTF-8-teckenräknade fältlängder.
 * @return Antal konsumerade bytes i val_start.
 */
size_t adif_extract_field_value(const char *val_start, int declared_len, char *out_buf, size_t out_buf_sz)
{
	if (out_buf != NULL && out_buf_sz > 0) {
		out_buf[0] = '\0';
	}
	if (val_start == NULL || declared_len <= 0 || val_start[0] == '\0') {
		return 0;
	}

	size_t byte_len = strnlen(val_start, (size_t)declared_len);

	/* Beräkna längd om fältlängden räknades i UTF-8-tecken (vanligt i QRZ.COM ADIF)
	samt om dubbelkodad UTF-8 (4 bytes per tecken) räknades som 1 logiskt tecken. */
	size_t u8_pos = scan_adif_char_len(val_start, declared_len, byte_len, 0);
	size_t moji_pos = scan_adif_char_len(val_start, declared_len, byte_len, 1);

	size_t actual_len = byte_len;
	if (u8_pos > byte_len) {
		int byte_splits_utf8 = (((unsigned char)val_start[byte_len] & 0xC0) == 0x80);
		if (byte_splits_utf8 || !only_ws_before_next_tag(val_start + byte_len)) {
			if (moji_pos > u8_pos && !only_ws_before_next_tag(val_start + u8_pos) &&
			    only_ws_before_next_tag(val_start + moji_pos)) {
				actual_len = moji_pos;
			} else {
				actual_len = u8_pos;
			}
		}
	}

	if (out_buf != NULL && out_buf_sz > 0) {
		size_t copy_len = actual_len < (out_buf_sz - 1) ? actual_len : (out_buf_sz - 1);
		memcpy(out_buf, val_start, copy_len);
		out_buf[copy_len] = '\0';
	}

	return actual_len;
}

/**
 * @brief Klipper eller paddar en UTF-8-sträng till exakt kolumnbredd (wcwidth) utan att klyva multibyte-tecken.
 */
void utf8_pad_or_clip(char *dest, size_t dest_sz, const char *src, int target_width, int align_right)
{
	if (dest == NULL || dest_sz == 0) return;
	dest[0] = '\0';
	if (target_width <= 0) return;

	if (src == NULL) src = "";

	char clean[512];
	sanitize_to_utf8(src, clean, sizeof(clean));

	char clipped[512];
	size_t c_idx = 0;
	int cur_w = 0;
	const char *p = clean;
	mbstate_t ps;
	memset(&ps, 0, sizeof(ps));

	while (*p != '\0' && cur_w < target_width && c_idx + 4 < sizeof(clipped)) {
		wchar_t wc;
		size_t len = mbrtowc(&wc, p, MB_CUR_MAX, &ps);
		if (len == (size_t)-1 || len == (size_t)-2 || len == 0) {
			p++;
			memset(&ps, 0, sizeof(ps));
		} else {
			int w = wcwidth(wc);
			if (w < 0) w = 1;
			if (cur_w + w > target_width) {
				break;
			}
			memcpy(clipped + c_idx, p, len);
			c_idx += len;
			cur_w += w;
			p += len;
		}
	}
	clipped[c_idx] = '\0';

	int pad = target_width - cur_w;
	if (pad < 0) pad = 0;

	size_t d_idx = 0;
	if (align_right && pad > 0) {
		for (int i = 0; i < pad && d_idx + 1 < dest_sz; ++i) {
			dest[d_idx++] = ' ';
		}
	}

	size_t clip_len = strlen(clipped);
	if (d_idx + 1 < dest_sz) {
		size_t avail = dest_sz - 1 - d_idx;
		if (clip_len > avail) {
			/* Klipp på hel UTF-8-teckengräns så vi aldrig lämnar trasig sekvens */
			size_t safe_len = avail;
			while (safe_len > 0 && ((unsigned char)clipped[safe_len] & 0xC0) == 0x80) {
				safe_len--;
			}
			clip_len = safe_len;
		}
		memcpy(dest + d_idx, clipped, clip_len);
		d_idx += clip_len;
	}

	if (!align_right && pad > 0) {
		for (int i = 0; i < pad && d_idx + 1 < dest_sz; ++i) {
			dest[d_idx++] = ' ';
		}
	}
	dest[d_idx] = '\0';
}

/**
 * @brief Formaterar ett datum (YYYY-MM-DD eller YYYYMMDD) till kompakt YYMMDD-format.
 */
void format_date_yymmdd(const char *date_in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	out[0] = '\0';
	if (date_in == NULL || date_in[0] == '\0') return;

	size_t len = strlen(date_in);
	if (len == 10 && date_in[4] == '-' && date_in[7] == '-') {
		snprintf(out, out_sz, "%c%c%c%c%c%c",
			 date_in[2], date_in[3], date_in[5], date_in[6], date_in[8], date_in[9]);
		return;
	}
	if (len == 8 && strchr(date_in, '-') == NULL) {
		snprintf(out, out_sz, "%.6s", date_in + 2);
		return;
	}
	copy_str(out, out_sz, date_in);
	if (strlen(out) > 6) out[6] = '\0';
}

/**
 * @brief Formaterar en tidssträng till kompakt 4-teckens HHMM-format.
 */
void format_time_hhmm(const char *time_in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	out[0] = '\0';
	if (time_in == NULL || time_in[0] == '\0') return;

	char digits[16];
	normalize_time_adif(time_in, digits, sizeof(digits));
	if (strlen(digits) >= 4) {
		snprintf(out, out_sz, "%.4s", digits);
		return;
	}
	copy_str(out, out_sz, time_in);
	if (strlen(out) > 4) out[4] = '\0';
}

/**
 * @brief Kombinerar sänd och mottagen RST-rapport till "sänd/mottagen" (med '-' vid tomt värde).
 */
void format_rst_combined(const char *rst_sent, const char *rst_rcvd, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	const char *s = (rst_sent && rst_sent[0] != '\0') ? rst_sent : "-";
	const char *r = (rst_rcvd && rst_rcvd[0] != '\0') ? rst_rcvd : "-";
	snprintf(out, out_sz, "%s/%s", s, r);
}
