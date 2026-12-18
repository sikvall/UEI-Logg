/**
 * @file rig_cat_mode.c
 * @brief Översättning mellan Hamlib-mode, logg-mode och gissning från en DX-spot.
 */

#include "rig_cat_internal.h"
#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/**
 * @brief Returnerar 1 om ett logg-mode är ett digitalt trafiksätt (FT8, FT4, JS8, PSK, DATA m.fl.).
 */
static int is_digital_log_mode(const char *m)
{
	if (!m || m[0] == '\0') return 0;
	if (strcasecmp(m, "FT8") == 0 || strcasecmp(m, "FT4") == 0 ||
	    strcasecmp(m, "JS8") == 0 || strcasecmp(m, "JT65") == 0 ||
	    strcasecmp(m, "JT9") == 0 || strcasecmp(m, "MFSK") == 0 ||
	    strcasecmp(m, "OLIVIA") == 0 || strcasecmp(m, "CONTESTI") == 0 ||
	    strcasecmp(m, "DOMINO") == 0 || strcasecmp(m, "HELL") == 0 ||
	    strcasecmp(m, "SSTV") == 0 || strcasecmp(m, "VARAC") == 0 ||
	    strcasecmp(m, "DATA") == 0 || strcasecmp(m, "DIGI") == 0 ||
	    strcasecmp(m, "PKTUSB") == 0 || strcasecmp(m, "PKTLSB") == 0 ||
	    strncasecmp(m, "PSK", 3) == 0) {
		return 1;
	}
	return 0;
}

/**
 * @brief Översätter Hamlibs rå-mode (t.ex. USB/PKTUSB) till loggbokens trafiksätt enligt synkpolicy.
 */
void rig_cat_map_hamlib_mode_to_log(const char *raw_mode, const char *current_log_mode,
				    int sync_mode_policy, char *out_mode, size_t out_sz)
{
	if (!out_mode || out_sz == 0) return;
	if (!raw_mode || raw_mode[0] == '\0' || sync_mode_policy == RIG_SYNC_MODE_OFF) {
		if (current_log_mode && current_log_mode != out_mode) {
			copy_str(out_mode, out_sz, current_log_mode);
		}
		return;
	}

	if (strcasecmp(raw_mode, "USB") == 0 || strcasecmp(raw_mode, "LSB") == 0) {
		if (sync_mode_policy == RIG_SYNC_MODE_SMART &&
		    current_log_mode != NULL && current_log_mode[0] != '\0') {
			if (strcasecmp(current_log_mode, "R-SSB") == 0 ||
			    strcasecmp(current_log_mode, "RSSB") == 0) {
				copy_str(out_mode, out_sz, "R-SSB");
				return;
			}
			if (strcasecmp(current_log_mode, raw_mode) == 0) {
				copy_str(out_mode, out_sz,
					 strcasecmp(raw_mode, "USB") == 0 ? "USB" : "LSB");
				return;
			}
		}
		copy_str(out_mode, out_sz, "SSB");
	} else if (strcasecmp(raw_mode, "CW") == 0 || strcasecmp(raw_mode, "CWR") == 0) {
		copy_str(out_mode, out_sz, "CW");
	} else if (strcasecmp(raw_mode, "PKTUSB") == 0 || strcasecmp(raw_mode, "PKTLSB") == 0 ||
		   strcasecmp(raw_mode, "DIGU") == 0 || strcasecmp(raw_mode, "DIGL") == 0) {
		if (sync_mode_policy == RIG_SYNC_MODE_SMART && is_digital_log_mode(current_log_mode)) {
			if (current_log_mode != out_mode) {
				copy_str(out_mode, out_sz, current_log_mode);
			}
		} else {
			copy_str(out_mode, out_sz, "DATA");
		}
	} else if (strcasecmp(raw_mode, "RTTY") == 0 || strcasecmp(raw_mode, "RTTYR") == 0) {
		copy_str(out_mode, out_sz, "RTTY");
	} else if (strcasecmp(raw_mode, "FM") == 0 || strcasecmp(raw_mode, "PKTFM") == 0 ||
		   strcasecmp(raw_mode, "WFM") == 0 || strcasecmp(raw_mode, "FMN") == 0) {
		copy_str(out_mode, out_sz, "FM");
	} else if (strcasecmp(raw_mode, "AM") == 0 || strcasecmp(raw_mode, "SAM") == 0 ||
		   strcasecmp(raw_mode, "AMN") == 0) {
		copy_str(out_mode, out_sz, "AM");
	} else {
		copy_str(out_mode, out_sz, raw_mode);
		to_upper_str(out_mode);
	}
}

/**
 * @brief Returnerar 1 om frekvensen ligger inom 60-metersbandet (5.25–5.45 MHz).
 */
static int is_60m_band(double freq_mhz)
{
	return (freq_mhz >= 5.25 && freq_mhz <= 5.45);
}

/**
 * @brief Returnerar standardiserat sidband (USB >= 9 MHz eller 60 m, annars LSB; omvänt vid reversed).
 */
static const char *default_ssb_sideband(double freq_mhz, int reversed)
{
	int normal_usb = (freq_mhz >= 9.0 || is_60m_band(freq_mhz)) ? 1 : 0;
	if (reversed) normal_usb = !normal_usb;
	return normal_usb ? "USB" : "LSB";
}

/**
 * @brief Översätter loggbokens trafiksätt och frekvens till motsvarande Hamlib-mode för QSY.
 */
void rig_cat_map_log_mode_to_rig(const char *log_mode, double freq_mhz,
				 char *out_rig_mode, size_t out_sz)
{
	if (!out_rig_mode || out_sz == 0) return;

	char m[32] = "";
	if (log_mode) {
		copy_str(m, sizeof(m), log_mode);
		trim_str(m);
		to_upper_str(m);
	}

	/* Explicita overrides oavsett frekvens */
	if (strcmp(m, "LSB") == 0) {
		copy_str(out_rig_mode, out_sz, "LSB");
		return;
	}
	if (strcmp(m, "USB") == 0) {
		copy_str(out_rig_mode, out_sz, "USB");
		return;
	}
	if (strcmp(m, "CW") == 0 || strcmp(m, "CWR") == 0) {
		copy_str(out_rig_mode, out_sz, "CW");
		return;
	}
	if (strcmp(m, "FM") == 0 || strcmp(m, "NFM") == 0 || strcmp(m, "WFM") == 0) {
		copy_str(out_rig_mode, out_sz, "FM");
		return;
	}
	if (strcmp(m, "AM") == 0 || strcmp(m, "SAM") == 0) {
		copy_str(out_rig_mode, out_sz, "AM");
		return;
	}
	if (strcmp(m, "RTTY") == 0 || strcmp(m, "RTTYR") == 0) {
		copy_str(out_rig_mode, out_sz, "RTTY");
		return;
	}
	if (is_digital_log_mode(m)) {
		copy_str(out_rig_mode, out_sz, "PKTUSB");
		return;
	}
	if (strcmp(m, "R-SSB") == 0 || strcmp(m, "RSSB") == 0) {
		copy_str(out_rig_mode, out_sz, default_ssb_sideband(freq_mhz, 1));
		return;
	}

	/* SSB, tomt eller okänd fritext -> säker amatörradiokutym kring 9 MHz (60 m = USB) */
	copy_str(out_rig_mode, out_sz, default_ssb_sideband(freq_mhz, 0));
}

/**
 * @brief Kontrollerar skiftlägesokänsligt om word förekommer som helt ord i spotkommentaren.
 */
static int comment_has_word_ci(const char *comment, const char *word)
{
	if (!comment || !word || word[0] == '\0') return 0;
	size_t wlen = strlen(word);
	const char *p = comment;
	while (*p != '\0') {
		if (strncasecmp(p, word, wlen) == 0) {
			int left_ok = (p == comment) || !isalnum((unsigned char)p[-1]);
			int right_ok = (p[wlen] == '\0') || !isalnum((unsigned char)p[wlen]);
			if (left_ok && right_ok) return 1;
		}
		p++;
	}
	return 0;
}

/**
 * @brief Härleder lämpligt radio- och logg-mode utifrån en DX-spots kommentar och/eller bandplan.
 */
int rig_cat_infer_spot_rig_mode(double freq_mhz, const char *spot_comment,
				int allow_bandplan_fallback,
				char *out_rig_mode, size_t out_rig_sz,
				char *out_log_mode, size_t out_log_sz)
{
	if (out_rig_mode && out_rig_sz > 0) out_rig_mode[0] = '\0';
	if (out_log_mode && out_log_sz > 0) out_log_mode[0] = '\0';

	/* Steg 1: Kontrollera explicit mode-information i spotkommentaren */
	if (spot_comment && spot_comment[0] != '\0') {
		const char *rig_m = NULL;
		const char *log_m = NULL;

		if (comment_has_word_ci(spot_comment, "R-SSB") || comment_has_word_ci(spot_comment, "RSSB")) {
			rig_m = default_ssb_sideband(freq_mhz, 1);
			log_m = "R-SSB";
		} else if (comment_has_word_ci(spot_comment, "FT8")) {
			rig_m = "PKTUSB"; log_m = "FT8";
		} else if (comment_has_word_ci(spot_comment, "FT4")) {
			rig_m = "PKTUSB"; log_m = "FT4";
		} else if (comment_has_word_ci(spot_comment, "JS8")) {
			rig_m = "PKTUSB"; log_m = "JS8";
		} else if (comment_has_word_ci(spot_comment, "PSK31")) {
			rig_m = "PKTUSB"; log_m = "PSK31";
		} else if (comment_has_word_ci(spot_comment, "PSK")) {
			rig_m = "PKTUSB"; log_m = "PSK";
		} else if (comment_has_word_ci(spot_comment, "RTTY")) {
			rig_m = "RTTY"; log_m = "RTTY";
		} else if (comment_has_word_ci(spot_comment, "CW")) {
			rig_m = "CW"; log_m = "CW";
		} else if (comment_has_word_ci(spot_comment, "USB")) {
			rig_m = "USB"; log_m = "USB";
		} else if (comment_has_word_ci(spot_comment, "LSB")) {
			rig_m = "LSB"; log_m = "LSB";
		} else if (comment_has_word_ci(spot_comment, "SSB")) {
			rig_m = default_ssb_sideband(freq_mhz, 0);
			log_m = "SSB";
		} else if (comment_has_word_ci(spot_comment, "FM")) {
			rig_m = "FM"; log_m = "FM";
		} else if (comment_has_word_ci(spot_comment, "AM")) {
			rig_m = "AM"; log_m = "AM";
		} else if (comment_has_word_ci(spot_comment, "DIGI") || comment_has_word_ci(spot_comment, "DATA")) {
			rig_m = "PKTUSB"; log_m = "DATA";
		}

		if (rig_m != NULL) {
			if (out_rig_mode && out_rig_sz > 0) copy_str(out_rig_mode, out_rig_sz, rig_m);
			if (out_log_mode && out_log_sz > 0) copy_str(out_log_mode, out_log_sz, log_m);
			return 1;
		}
	}

	if (!allow_bandplan_fallback || freq_mhz <= 0.0) {
		return 0;
	}

	/* Steg 2: Valfri IARU Region 1 bandplansfallback */
	const char *rig_m = default_ssb_sideband(freq_mhz, 0);
	const char *log_m = "SSB";

	if (freq_mhz >= 1.800 && freq_mhz <= 2.000) {
		if (freq_mhz <= 1.838) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 1.843) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "LSB"; log_m = "SSB"; }
	} else if (freq_mhz >= 3.500 && freq_mhz <= 3.800) {
		if (freq_mhz <= 3.570) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 3.600) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "LSB"; log_m = "SSB"; }
	} else if (is_60m_band(freq_mhz)) {
		if (freq_mhz <= 5.354) { rig_m = "CW"; log_m = "CW"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 7.000 && freq_mhz <= 7.200) {
		if (freq_mhz <= 7.040) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 7.080) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "LSB"; log_m = "SSB"; }
	} else if (freq_mhz >= 10.100 && freq_mhz <= 10.150) {
		if (freq_mhz <= 10.130) { rig_m = "CW"; log_m = "CW"; }
		else { rig_m = "PKTUSB"; log_m = "DATA"; }
	} else if (freq_mhz >= 14.000 && freq_mhz <= 14.350) {
		if (freq_mhz <= 14.070) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 14.100) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 18.068 && freq_mhz <= 18.168) {
		if (freq_mhz <= 18.095) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 18.110) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 21.000 && freq_mhz <= 21.450) {
		if (freq_mhz <= 21.070) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 21.149) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 24.890 && freq_mhz <= 24.990) {
		if (freq_mhz <= 24.915) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 24.929) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 28.000 && freq_mhz <= 29.700) {
		if (freq_mhz <= 28.070) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz <= 28.190) { rig_m = "PKTUSB"; log_m = "DATA"; }
		else if (freq_mhz >= 29.510) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 50.000 && freq_mhz <= 52.000) {
		if (freq_mhz <= 50.100) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz >= 51.000) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 144.000 && freq_mhz <= 146.000) {
		if (freq_mhz <= 144.150) { rig_m = "CW"; log_m = "CW"; }
		else if (freq_mhz >= 145.000) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	} else if (freq_mhz >= 430.000 && freq_mhz <= 440.000) {
		if (freq_mhz >= 433.000) { rig_m = "FM"; log_m = "FM"; }
		else { rig_m = "USB"; log_m = "SSB"; }
	}

	if (out_rig_mode && out_rig_sz > 0) copy_str(out_rig_mode, out_rig_sz, rig_m);
	if (out_log_mode && out_log_sz > 0) copy_str(out_log_mode, out_log_sz, log_m);
	return 1;
}
