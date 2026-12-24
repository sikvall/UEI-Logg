/**
 * @file util_freq.c
 * @brief Frekvens- och bandtolkning, normalisering och visningsformatering.
 */

#include "util.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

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
static const char *get_amateur_band_mhz(double f)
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
static const char *guess_band_from_freq(const char *freq_str)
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
