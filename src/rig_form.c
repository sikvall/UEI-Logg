/**
 * @file rig_form.c
 * @brief Brygga mellan QSO-formulär och CAT: QSY, poll och on-air-status.
 */

#include "rig_form.h"
#include "net_sync.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static double g_pending_qsy_target_hz;
static time_t g_pending_qsy_until;

/**
 * @brief Skickar asynkron QSY och sparar målfrekvens så S&P VFO-wipe kan undertryckas kort.
 */
int rig_form_issue_qsy(double target_hz, const char *rig_mode)
{
	int rc = rig_cat_qsy_async(target_hz, rig_mode);
	if (rc == 0 && target_hz > 0.0) {
		g_pending_qsy_target_hz = target_hz;
		g_pending_qsy_until = time(NULL) + 3;
	}
	return rc;
}

/**
 * @brief Skickar QSY när användaren manuellt ändrat frekvens, band eller mode i formuläret.
 */
void rig_qsy_from_form(const QSO *current_qso, const StationSettings *station,
		       int left_field, int editing_index, int field_was_edited,
		       char *status_msg, size_t status_sz)
{
	if (!current_qso || !station || editing_index >= 0 || !field_was_edited) {
		return;
	}
	if (!station->rig.enabled || !station->rig.qsy_on_form_edit || !rig_cat_is_connected()) {
		return;
	}
	if (left_field != FLD_FREQ && left_field != FLD_BAND && left_field != FLD_MODE) {
		return;
	}

	double mhz = parse_and_normalize_freq(current_qso->freq, NULL, 0);
	if (mhz <= 0.0) {
		return;
	}

	char rig_mode[16] = "";
	if (left_field == FLD_MODE || station->rig.sync_mode != RIG_SYNC_MODE_OFF) {
		const char *eff_mode = current_qso->mode;
		if (left_field != FLD_MODE &&
		    (strcasecmp(eff_mode, "DATA") == 0 ||
		     strcasecmp(eff_mode, "PKTUSB") == 0 ||
		     strcasecmp(eff_mode, "PKTLSB") == 0)) {
			/* Sprid aldrig USB-D/LSB-D (DATA) automatiskt vid vanligt band-/frekvensbyte */
			eff_mode = "SSB";
		}
		rig_cat_map_log_mode_to_rig(eff_mode, mhz, rig_mode, sizeof(rig_mode));
	}

	RigSnapshot snap;
	rig_cat_get_snapshot(&snap);
	double target_hz = mhz * 1000000.0;
	double diff_hz = snap.freq_hz - target_hz;
	if (diff_hz < 0.0) {
		diff_hz = -diff_hz;
	}

	int freq_changed = (diff_hz >= 500.0);
	int mode_changed = (rig_mode[0] != '\0' && strcmp(snap.raw_mode, rig_mode) != 0);
	if (!freq_changed && !mode_changed) {
		return;
	}

	rig_form_issue_qsy(target_hz, rig_mode[0] ? rig_mode : NULL);
	if (status_msg && status_sz > 0) {
		if (rig_mode[0] != '\0') {
			snprintf(status_msg, status_sz, "CAT QSY -> %.3f MHz (%s)", mhz, rig_mode);
		} else {
			snprintf(status_msg, status_sz, "CAT QSY -> %.3f MHz", mhz);
		}
	}
}

/**
 * @brief Pollar senaste CAT-tillståndet och uppdaterar formuläret.
 */
void poll_rig_cat_updates(QSO *current_qso, StationSettings *station,
			  FocusMode focus_mode, int active_field,
			  int field_fresh, int editing_index,
			  int *prev_editing_index, uint64_t *last_rig_seq)
{
	if (!current_qso || !station || !prev_editing_index || !last_rig_seq) {
		return;
	}
	if (*prev_editing_index >= 0 && editing_index < 0) {
		/* Redigering avslutades: tvinga omedelbar återställning till radions frekvens */
		*last_rig_seq = 0;
	}
	*prev_editing_index = editing_index;

	if (!station->rig.enabled || !rig_cat_has_hamlib()) {
		return;
	}

	RigSnapshot snap;
	rig_cat_get_snapshot(&snap);
	if (snap.state != RIG_CONN_CONNECTED || snap.seq == 0 || snap.seq == *last_rig_seq) {
		return;
	}
	if (snap.last_qsy_failed) {
		/* QSY misslyckades: återställ formuläret från radions live-frekvens. */
		*last_rig_seq = 0;
	}

	if (editing_index >= 0) {
		/* Aldrig överskriv ett befintligt QSO som redigeras */
		*last_rig_seq = snap.seq;
		return;
	}

	if (focus_mode == FOCUS_INPUT && !field_fresh &&
	    (active_field == FLD_FREQ || active_field == FLD_BAND || active_field == FLD_MODE)) {
		/* Vänta tills användaren lämnar fältet som just redigeras manuellt */
		return;
	}

	if (snap.freq_mhz_str[0] != '\0') {
		copy_str(current_qso->freq, sizeof(current_qso->freq), snap.freq_mhz_str);
		copy_str(station->last_freq, sizeof(station->last_freq), snap.freq_mhz_str);
	}
	if (snap.band[0] != '\0') {
		copy_str(current_qso->band, sizeof(current_qso->band), snap.band);
		copy_str(station->last_band, sizeof(station->last_band), snap.band);
	}
	if (station->rig.sync_mode != RIG_SYNC_MODE_OFF && snap.raw_mode[0] != '\0') {
		char mapped_mode[16];
		rig_cat_map_hamlib_mode_to_log(snap.raw_mode, current_qso->mode,
					       station->rig.sync_mode,
					       mapped_mode, sizeof(mapped_mode));
		if (mapped_mode[0] != '\0') {
			copy_str(current_qso->mode, sizeof(current_qso->mode), mapped_mode);
			copy_str(station->last_mode, sizeof(station->last_mode), mapped_mode);
		}
	}

	*last_rig_seq = snap.seq;
}

/**
 * @brief Sprider stationens aktuella OP/band/frekvens/tävling till anslutna peers.
 */
void publish_on_air_status(int display_mode, const StationSettings *st,
			   const QSO *qso, int editing_index,
			   FocusMode focus_mode, int active_field, int field_fresh,
			   const ContestState *contest, const RigSnapshot *snap)
{
	const char *band;
	const char *freq;
	const char *cid;
	int cat_live;

	if (display_mode || !st || !qso || !net_sync_is_running()) return;

	band = qso->band;
	freq = qso->freq;
	cat_live = (st->rig.enabled && snap && snap->state == RIG_CONN_CONNECTED &&
		    (snap->band[0] != '\0' || snap->freq_mhz_str[0] != '\0'));
	if (cat_live) {
		if (snap->band[0] != '\0') band = snap->band;
		if (snap->freq_mhz_str[0] != '\0') freq = snap->freq_mhz_str;
	} else if (editing_index >= 0 ||
		   (focus_mode == FOCUS_INPUT && !field_fresh &&
		    (active_field == FLD_FREQ || active_field == FLD_BAND))) {
		return;
	}

	cid = (contest && contest->enabled) ? contest->rule.id : "";
	net_sync_update_local_status(station_effective_operator(st), band, freq, cid);
}

/**
 * @brief Undertrycker S&P VFO-wipe medan en programmatisk QSY fortfarande pågår.
 */
int rig_form_pending_qsy_blocks_wipe(double current_freq_hz)
{
	if (g_pending_qsy_target_hz <= 0.0)
		return 0;
	if (fabs(current_freq_hz - g_pending_qsy_target_hz) <= 500.0 ||
	    time(NULL) > g_pending_qsy_until) {
		g_pending_qsy_target_hz = 0.0;
		return 0;
	}
	return 1;
}
