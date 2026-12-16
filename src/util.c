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
#include <wchar.h>
#include <wctype.h>

/* Tillåtna amatörradioband i bandlistan och deras standardanropsfrekvenser */
const char * const BAND_OPTIONS[] = {
	"160 m", "80 m", "60 m", "40 m", "30 m",
	"20 m",  "17 m", "15 m", "12 m", "10 m",
	"6 m",   "2 m",  "70 cm", "23 cm"
};

const char * const BAND_DEFAULT_FREQ[] = {
	"1.840", "3.650", "5.354", "7.100", "10.120",
	"14.200", "18.120", "21.200", "24.940", "28.500",
	"50.150", "144.200", "432.200", "1296.200"
};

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

typedef enum {
	FREQ_UNIT_NONE = 0,
	FREQ_UNIT_HZ,
	FREQ_UNIT_KHZ,
	FREQ_UNIT_MHZ,
	FREQ_UNIT_GHZ
} FreqUnit;

/**
 * @brief Identifierar eventuell frekvensenhet (Hz, kHz, MHz, GHz) i en inmatad frekvenssträng.
 */
static FreqUnit detect_freq_unit(const char *str)
{
	if (!str) return FREQ_UNIT_NONE;
	for (const char *p = str; *p; ++p) {
		if (isalpha((unsigned char)*p)) {
			if (strncasecmp(p, "ghz", 3) == 0) return FREQ_UNIT_GHZ;
			if (strncasecmp(p, "mhz", 3) == 0) return FREQ_UNIT_MHZ;
			if (strncasecmp(p, "khz", 3) == 0 || strncasecmp(p, "kc", 2) == 0) return FREQ_UNIT_KHZ;
			if (strncasecmp(p, "hz", 2) == 0) return FREQ_UNIT_HZ;
			if (*p == 'g' || *p == 'G') return FREQ_UNIT_GHZ;
			if (*p == 'k' || *p == 'K') return FREQ_UNIT_KHZ;
			if (*p == 'm' || *p == 'M') return FREQ_UNIT_MHZ;
		}
	}
	return FREQ_UNIT_NONE;
}

/**
 * @brief Tolkar och normaliserar frekvensinmatning till MHz med 3 decimaler (t.ex. "14.200" eller "14200" -> "14.200").
 * Hanterar även explicita enheter som "1936 kHz", "8 MHz", "27 MHz" samt decimalkomma "14,200".
 * @param in Indatasträng med frekvens.
 * @param norm_out Buffer för normaliserat MHz-värde (kan vara NULL).
 * @param out_sz Storlek på målbuffer.
 * @return Frekvensen som double i MHz.
 */
double parse_and_normalize_freq(const char *in, char *norm_out, size_t out_sz)
{
	if (in == NULL) {
		if (norm_out && out_sz > 0) norm_out[0] = '\0';
		return 0.0;
	}

	while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
	if (*in == '\0') {
		if (norm_out && out_sz > 0) norm_out[0] = '\0';
		return 0.0;
	}

	FreqUnit unit = detect_freq_unit(in);

	const char *sep = NULL;
	for (const char *p = in; *p != '\0'; ++p) {
		if (*p == '.' || *p == ',') {
			sep = p;
			break;
		}
	}

	double mhz = 0.0;

	if (sep != NULL) {
		char int_digits[16];
		size_t ij = 0;
		for (const char *p = in; p < sep && ij < sizeof(int_digits) - 1; ++p) {
			if (isdigit((unsigned char)*p)) {
				int_digits[ij++] = *p;
			}
		}
		int_digits[ij] = '\0';
		unsigned long int_part = (ij > 0) ? strtoul(int_digits, NULL, 10) : 0;

		char frac_digits[16];
		size_t fj = 0;
		for (const char *p = sep + 1; *p != '\0' && fj < sizeof(frac_digits) - 1; ++p) {
			if (isdigit((unsigned char)*p)) {
				frac_digits[fj++] = *p;
			} else if (isalpha((unsigned char)*p) || isspace((unsigned char)*p)) {
				break;
			}
		}
		frac_digits[fj] = '\0';

		double frac_val = 0.0;
		double scale = 0.1;
		for (size_t i = 0; i < fj; ++i) {
			frac_val += (frac_digits[i] - '0') * scale;
			scale *= 0.1;
		}
		double val = (double)int_part + frac_val;

		if (unit == FREQ_UNIT_GHZ) {
			mhz = val * 1000.0;
		} else if (unit == FREQ_UNIT_MHZ) {
			mhz = val;
		} else if (unit == FREQ_UNIT_KHZ) {
			mhz = val / 1000.0;
		} else if (unit == FREQ_UNIT_HZ) {
			mhz = val / 1000000.0;
		} else {
			/* Ingen enhet: decimaltal antas vara i MHz */
			mhz = val;
		}
	} else {
		char num_digits[24];
		size_t dj = 0;
		for (const char *p = in; *p != '\0' && dj < sizeof(num_digits) - 1; ++p) {
			if (isdigit((unsigned char)*p)) {
				num_digits[dj++] = *p;
			} else if (isalpha((unsigned char)*p) || isspace((unsigned char)*p)) {
				if (dj > 0) break;
			}
		}
		num_digits[dj] = '\0';

		if (dj > 0) {
			double val = atof(num_digits);
			if (unit == FREQ_UNIT_GHZ) {
				mhz = val * 1000.0;
			} else if (unit == FREQ_UNIT_MHZ) {
				mhz = val;
			} else if (unit == FREQ_UNIT_KHZ) {
				mhz = val / 1000.0;
			} else if (unit == FREQ_UNIT_HZ) {
				mhz = val / 1000000.0;
			} else {
				/* Ingen enhet och inga decimaler */
				if (val >= 1000.0 && !(val >= 1240.0 && val <= 1300.0)) {
					mhz = val / 1000.0;
				} else {
					mhz = val;
				}
			}
		}
	}

	if (norm_out && out_sz > 0) {
		if (mhz > 0.0 && mhz < 1e12) {
			unsigned long whole = (unsigned long)mhz;
			unsigned long frac = (unsigned long)((mhz - (double)whole) * 1000.0 + 0.5);
			if (frac >= 1000) {
				whole += frac / 1000;
				frac %= 1000;
			}
			snprintf(norm_out, out_sz, "%lu.%03lu", whole, frac);
		} else {
			norm_out[0] = '\0';
		}
	}

	return mhz;
}

/**
 * @brief Identifierar officiellt amatörradioband för en frekvens i MHz.
 * @param f Frekvens i MHz.
 * @return Pekare till konstant bandnamn, eller NULL om utanför amatörbanden.
 */
const char *get_amateur_band_mhz(double f)
{
	if (f <= 0.0) return NULL;

	if (f >= 0.1357  && f <= 0.1378)  return "2190 m";
	if (f >= 0.472   && f <= 0.479)   return "630 m";
	if (f >= 1.800   && f <= 2.000)   return "160 m";
	if (f >= 3.500   && f <= 4.000)   return "80 m";
	if (f >= 5.250   && f <= 5.450)   return "60 m";
	if (f >= 7.000   && f <= 7.300)   return "40 m";
	if (f >= 10.100  && f <= 10.150)  return "30 m";
	if (f >= 14.000  && f <= 14.350)  return "20 m";
	if (f >= 18.068  && f <= 18.168)  return "17 m";
	if (f >= 21.000  && f <= 21.450)  return "15 m";
	if (f >= 24.890  && f <= 24.990)  return "12 m";
	if (f >= 28.000  && f <= 29.700)  return "10 m";
	if (f >= 50.000  && f <= 54.000)  return "6 m";
	if (f >= 70.000  && f <= 70.500)  return "4 m";
	if (f >= 144.000 && f <= 148.000) return "2 m";
	if (f >= 222.000 && f <= 225.000) return "1.25 m";
	if (f >= 430.000 && f <= 450.000) return "70 cm";
	if (f >= 902.000 && f <= 928.000) return "33 cm";
	if (f >= 1240.0  && f <= 1300.0)  return "23 cm";
	if (f >= 2300.0  && f <= 2450.0)  return "13 cm";
	if (f >= 3300.0  && f <= 3500.0)  return "9 cm";
	if (f >= 5650.0  && f <= 5925.0)  return "6 cm";
	if (f >= 10000.0 && f <= 10500.0) return "3 cm";
	if (f >= 24000.0 && f <= 24250.0) return "1.25 cm";

	return NULL;
}

/**
 * @brief Gissar amatörband utifrån ett numeriskt frekvensvärde i MHz, eller beräknar våglängden.
 * Utanför amatörband beräknas våglängden enligt lambda = 300 / f_MHz (t.ex. 8 MHz -> 38 m, 27 MHz -> 11 m).
 * @param f Frekvens i MHz.
 * @return Pekare till bandnamn eller våglängd.
 */
const char *guess_band_from_mhz(double f)
{
	if (f <= 0.0) return NULL;

	const char *ham = get_amateur_band_mhz(f);
	if (ham != NULL) {
		return ham;
	}

	/* Beräkna våglängd: lambda = 300 / f_MHz */
	static _Thread_local char s_calc_band[32];
	double lambda_m = 300.0 / f;
	if (lambda_m >= 1e12) return NULL;

	if (lambda_m >= 1.0) {
		long wl = (long)(lambda_m + 0.5);
		snprintf(s_calc_band, sizeof(s_calc_band), "%ld m", wl);
		return s_calc_band;
	} else if (lambda_m >= 0.01) {
		long wl_cm = (long)(lambda_m * 100.0 + 0.5);
		snprintf(s_calc_band, sizeof(s_calc_band), "%ld cm", wl_cm);
		return s_calc_band;
	} else {
		long wl_mm = (long)(lambda_m * 1000.0 + 0.5);
		snprintf(s_calc_band, sizeof(s_calc_band), "%ld mm", wl_mm);
		return s_calc_band;
	}
}

/**
 * @brief Tolkar och normaliserar frekvens vid ADIF-import till MHz med decimaler (t.ex. "7" -> "7.000").
 * Vid import antas frekvensen vara i MHz enligt ADIF-standarden.
 * @param in Inmatad frekvenssträng från ADIF.
 * @param norm_out Buffer för normaliserad sträng ("7.000").
 * @param out_sz Storlek på målbuffer.
 * @return Frekvensen som flyttal i MHz, eller 0.0 vid ogiltig inmatning.
 */
double parse_and_normalize_freq_adif(const char *in, char *norm_out, size_t out_sz)
{
	if (norm_out && out_sz > 0) norm_out[0] = '\0';
	if (in == NULL) return 0.0;

	while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
	if (*in == '\0') return 0.0;

	const char *sep = NULL;
	for (const char *p = in; *p != '\0'; ++p) {
		if (*p == '.' || *p == ',') {
			sep = p;
			break;
		}
	}

	double mhz = 0.0;

	if (sep != NULL) {
		char int_digits[16];
		size_t ij = 0;
		for (const char *p = in; p < sep && ij < sizeof(int_digits) - 1; ++p) {
			if (isdigit((unsigned char)*p)) {
				int_digits[ij++] = *p;
			}
		}
		int_digits[ij] = '\0';
		unsigned long int_part = (ij > 0) ? strtoul(int_digits, NULL, 10) : 0;

		char frac_digits[16];
		size_t fj = 0;
		for (const char *p = sep + 1; *p != '\0' && fj < sizeof(frac_digits) - 1; ++p) {
			if (isdigit((unsigned char)*p)) {
				frac_digits[fj++] = *p;
			}
		}
		frac_digits[fj] = '\0';

		double frac_val = 0.0;
		double scale = 0.1;
		for (size_t i = 0; i < fj; ++i) {
			frac_val += (frac_digits[i] - '0') * scale;
			scale *= 0.1;
		}
		mhz = (double)int_part + frac_val;

		/* Återställning om frekvensen tidigare felaktigt delats med 1000 (t.ex. 0.021 -> 21.000) */
		if (mhz > 0.0 && mhz < 1.0) {
			double test_mhz = mhz * 1000.0;
			if (get_amateur_band_mhz(test_mhz) != NULL) {
				mhz = test_mhz;
			}
		}
	} else {
		/* Inget decimaltecken: Vid import ska antas att frekvensen är i MHz med decimaler (t.ex. 7 -> 7.000) */
		char digits[24];
		size_t dj = 0;
		for (const char *p = in; *p != '\0' && dj < sizeof(digits) - 1; ++p) {
			if (isdigit((unsigned char)*p)) {
				digits[dj++] = *p;
			}
		}
		digits[dj] = '\0';

		if (dj > 0) {
			double val_num = atof(digits);
			if (val_num >= 10000.0 ||
			    (val_num >= 1800.0 && val_num <= 2000.0) ||
			    (val_num >= 3500.0 && val_num <= 3800.0) ||
			    (val_num >= 7000.0 && val_num <= 7300.0)) {
				mhz = val_num / 1000.0;
			} else {
				mhz = val_num;
			}
		}
	}

	if (norm_out && out_sz > 0) {
		if (mhz > 0.0 && mhz < 1e12) {
			unsigned long whole = (unsigned long)mhz;
			unsigned long frac = (unsigned long)((mhz - (double)whole) * 1000.0 + 0.5);
			if (frac >= 1000) {
				whole += frac / 1000;
				frac %= 1000;
			}
			snprintf(norm_out, out_sz, "%lu.%03lu", whole, frac);
		} else {
			norm_out[0] = '\0';
		}
	}

	return mhz;
}

/**
 * @brief Gissar amatörradioband (t.ex. "20 m", "80 m", "70 cm") utifrån frekvens i MHz.
 * @param freq_str Frekvenssträng.
 * @return Pekare till konstant bandnamn, eller NULL om utanför standardbanden.
 */
const char *guess_band_from_freq(const char *freq_str)
{
	double f = parse_and_normalize_freq(freq_str, NULL, 0);
	return guess_band_from_mhz(f);
}

/**
 * @brief Avgör och sätter bandnamn utifrån frekvenssträng, med fallback.
 * @param freq_str Frekvens i MHz.
 * @param band_out Utdatabuffer för bandnamn.
 * @param out_sz Storlek på utdatabuffert.
 */
void resolve_band_from_freq(const char *freq_str, char *band_out, size_t out_sz)
{
	if (band_out == NULL || out_sz == 0) return;
	const char *guessed = guess_band_from_freq(freq_str);
	if (guessed != NULL) {
		copy_str(band_out, out_sz, guessed);
	}
}

/**
 * @brief Hitta index för ett givet band i BAND_OPTIONS-arrayen (0..BAND_OPTION_COUNT-1).
 * Hanterar både former med och utan mellanslag (t.ex. "80m" och "80 m").
 * @param band_str Bandnamn.
 * @return Index i BAND_OPTIONS, eller -1 om inte hittat.
 */
int find_band_index(const char *band_str)
{
	if (band_str == NULL || band_str[0] == '\0') return -1;
	char clean[16];
	size_t cj = 0;
	for (const char *p = band_str; *p != '\0' && cj < sizeof(clean) - 1; ++p) {
		if (!isspace((unsigned char)*p)) {
			clean[cj++] = (char)tolower((unsigned char)*p);
		}
	}
	clean[cj] = '\0';

	size_t clen = strlen(clean);
	if (clen > 5 && strcmp(clean + clen - 5, "meter") == 0) {
		clean[clen - 4] = '\0'; /* t.ex. "20meter" -> "20m" */
	}

	for (int i = 0; i < BAND_OPTION_COUNT; ++i) {
		char opt_clean[16];
		size_t oj = 0;
		for (const char *p = BAND_OPTIONS[i]; *p != '\0' && oj < sizeof(opt_clean) - 1; ++p) {
			if (!isspace((unsigned char)*p)) {
				opt_clean[oj++] = (char)tolower((unsigned char)*p);
			}
		}
		opt_clean[oj] = '\0';

		if (strcmp(clean, opt_clean) == 0) {
			return i;
		}
	}
	return -1;
}

/**
 * @brief Formaterar en frekvenssträng för loggradsvisning (högerställd på 8 tecken med punkten fixerad på pos 4).
 * @param in Rå frekvenssträng.
 * @param out Målbuffer.
 * @param out_sz Målbufferns storlek.
 */
void format_freq_display(const char *in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	out[0] = '\0';

	if (in == NULL || in[0] == '\0') {
		snprintf(out, out_sz, "%8s", "");
		return;
	}

	char clean[32];
	copy_str(clean, sizeof(clean), in);
	trim_str(clean);
	if (clean[0] == '\0') {
		snprintf(out, out_sz, "%8s", "");
		return;
	}

	/* Normalisera frekvensen via parse_and_normalize_freq ifall giltigt flyttal */
	char norm[32];
	double mhz = parse_and_normalize_freq(clean, norm, sizeof(norm));
	const char *src = (mhz > 0.0 && norm[0] != '\0') ? norm : clean;

	/* Extrahera heltalsdel och decimaldel */
	char int_part[16] = "";
	char frac_part[16] = "";
	const char *dot = strchr(src, '.');
	if (!dot) dot = strchr(src, ',');

	if (dot != NULL) {
		size_t int_len = (size_t)(dot - src);
		if (int_len >= sizeof(int_part)) int_len = sizeof(int_part) - 1;
		memcpy(int_part, src, int_len);
		int_part[int_len] = '\0';
		copy_str(frac_part, sizeof(frac_part), dot + 1);
	} else {
		copy_str(int_part, sizeof(int_part), src);
		copy_str(frac_part, sizeof(frac_part), "000");
	}

	/* Ta endast siffertecken i frac_part och fyll ut till minst 3 tecken */
	char clean_frac[16];
	size_t cj = 0;
	for (const char *fp = frac_part; *fp != '\0' && cj < sizeof(clean_frac) - 1; ++fp) {
		if (isdigit((unsigned char)*fp)) {
			clean_frac[cj++] = *fp;
		}
	}
	clean_frac[cj] = '\0';

	while (cj < 3) {
		clean_frac[cj++] = '0';
		clean_frac[cj] = '\0';
	}
	if (cj > 3) {
		clean_frac[3] = '\0';
	}

	/* Heltalsdelen högerställs på 4 tecken (pos 0..3), punkten hamnar på pos 4, decimaler på pos 5..7 */
	snprintf(out, out_sz, "%4s.%-3s", int_part, clean_frac);
}

/**
 * @brief Formaterar bandnamn för visning med mellanslag mellan siffra och enhet (t.ex. "80 m", "70 cm").
 * @param in Inkommande bandsträng.
 * @param out Målbuffer.
 * @param out_sz Storlek på målbuffer.
 */
void format_band_display(const char *in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	if (in == NULL || in[0] == '\0') {
		out[0] = '\0';
		return;
	}
	int idx = find_band_index(in);
	if (idx >= 0 && idx < BAND_OPTION_COUNT) {
		copy_str(out, out_sz, BAND_OPTIONS[idx]);
		return;
	}
	char digits[16] = "";
	char unit[16] = "";
	size_t dj = 0, uj = 0;
	for (const char *p = in; *p != '\0'; ++p) {
		if (isdigit((unsigned char)*p) || (*p == '.' && dj > 0 && strchr(digits, '.') == NULL)) {
			if (dj < sizeof(digits) - 1) digits[dj++] = *p;
		} else if (isalpha((unsigned char)*p)) {
			if (uj < sizeof(unit) - 1) unit[uj++] = (char)tolower((unsigned char)*p);
		}
	}
	digits[dj] = '\0';
	unit[uj] = '\0';
	if (strcmp(unit, "meter") == 0) {
		copy_str(unit, sizeof(unit), "m");
	}
	if (dj > 0 && uj > 0) {
		snprintf(out, out_sz, "%s %s", digits, unit);
	} else {
		copy_str(out, out_sz, in);
	}
}

/**
 * @brief Normaliserar bandnamn för ADIF-export enligt specifikation (utan mellanslag, t.ex. "80M").
 * @param in Visningsnamn (t.ex. "80 m").
 * @param out ADIF-format (t.ex. "80M").
 * @param out_sz Storlek på buffer.
 */
void normalize_band_adif(const char *in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	char disp[32];
	format_band_display(in, disp, sizeof(disp));
	size_t oj = 0;
	for (const char *p = disp; *p != '\0' && oj < out_sz - 1; ++p) {
		if (!isspace((unsigned char)*p)) {
			out[oj++] = (char)toupper((unsigned char)*p);
		}
	}
	out[oj] = '\0';
}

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
