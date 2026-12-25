/**
 * @file greyline.c
 * @brief Solposition, skiktbelysning och grålinjetillstånd från lokator och UTC.
 */

#include "greyline.h"
#include "qrb.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define GL_EARTH_KM     6371.0
#define GL_SCREEN_KM      30.0
#define GL_GROUND_ZENITH  90.833

/**
 * @brief Omvandlar grader till radianer.
 */
static double deg2rad(double d)
{
	return d * M_PI / 180.0;
}

/**
 * @brief Omvandlar radianer till grader.
 */
static double rad2deg(double r)
{
	return r * 180.0 / M_PI;
}

/**
 * @brief Begränsar ett värde till intervallet [-1, 1] för acos/asin.
 */
static double clamp_unit(double x)
{
	if (x > 1.0) return 1.0;
	if (x < -1.0) return -1.0;
	return x;
}

/**
 * @brief Julianskt datum för en UTC-tidpunkt.
 */
static double julian_day(time_t utc)
{
	struct tm tm;
	double day_frac;

	if (gmtime_r(&utc, &tm) == NULL)
		return 0.0;

	day_frac = (tm.tm_hour + tm.tm_min / 60.0 + tm.tm_sec / 3600.0) / 24.0;
	{
		int y = tm.tm_year + 1900;
		int m = tm.tm_mon + 1;
		int d = tm.tm_mday;
		int a, b;

		if (m <= 2) {
			y -= 1;
			m += 12;
		}
		a = y / 100;
		b = 2 - a + a / 4;
		return floor(365.25 * (y + 4716)) + floor(30.6001 * (m + 1))
		       + d + b - 1524.5 + day_frac;
	}
}

/**
 * @brief NOAA-soldeklination och tidsekvation för ett julianskt datum.
 * @param jd Julianskt datum.
 * @param decl_deg Ut: deklination i grader.
 * @param eqtime_min Ut: tidsekvation i minuter.
 */
static void solar_decl_eqtime(double jd, double *decl_deg, double *eqtime_min)
{
	double t = (jd - 2451545.0) / 36525.0;
	double l0 = fmod(280.46646 + t * (36000.76983 + t * 0.0003032), 360.0);
	double m = 357.52911 + t * (35999.05029 - 0.0001537 * t);
	double e = 0.016708634 - t * (0.000042037 + 0.0000001267 * t);
	double m_rad = deg2rad(m);
	double c = sin(m_rad) * (1.914602 - t * (0.004817 + 0.000014 * t))
		 + sin(2.0 * m_rad) * (0.019993 - 0.000101 * t)
		 + sin(3.0 * m_rad) * 0.000289;
	double true_long = l0 + c;
	double omega = 125.04 - 1934.136 * t;
	double lambda = true_long - 0.00569 - 0.00478 * sin(deg2rad(omega));
	double eps0 = 23.0 + (26.0 + (21.448 - t * (46.815 + t * (0.00059 - t * 0.001813))) / 60.0) / 60.0;
	double eps = eps0 + 0.00256 * cos(deg2rad(omega));
	double y = tan(deg2rad(eps) / 2.0);
	double l0_rad = deg2rad(l0);

	y = y * y;
	if (decl_deg) {
		*decl_deg = rad2deg(asin(clamp_unit(sin(deg2rad(eps)) * sin(deg2rad(lambda)))));
	}
	if (eqtime_min) {
		*eqtime_min = 4.0 * rad2deg(y * sin(2.0 * l0_rad)
					    - 2.0 * e * sin(m_rad)
					    + 4.0 * e * y * sin(m_rad) * cos(2.0 * l0_rad)
					    - 0.5 * y * y * sin(4.0 * l0_rad)
					    - 1.25 * e * e * sin(2.0 * m_rad));
	}
}

/**
 * @brief Solhöjd i grader för lat/lon vid given UTC.
 */
static double solar_elevation_deg(double lat, double lon, time_t utc)
{
	double decl, eqtime, jd, minutes, tst, ha, lat_r, decl_r, ha_r, sin_el;

	jd = julian_day(utc);
	solar_decl_eqtime(jd, &decl, &eqtime);

	{
		struct tm tm;
		if (gmtime_r(&utc, &tm) == NULL)
			return -90.0;
		minutes = tm.tm_hour * 60.0 + tm.tm_min + tm.tm_sec / 60.0;
	}

	tst = minutes + eqtime + 4.0 * lon;
	while (tst < 0.0) tst += 1440.0;
	while (tst >= 1440.0) tst -= 1440.0;
	ha = tst / 4.0 - 180.0;

	lat_r = deg2rad(lat);
	decl_r = deg2rad(decl);
	ha_r = deg2rad(ha);
	sin_el = sin(lat_r) * sin(decl_r) + cos(lat_r) * cos(decl_r) * cos(ha_r);
	return rad2deg(asin(clamp_unit(sin_el)));
}

/**
 * @brief Timvinkelns cosinus för en given zenitvinkel.
 * @return 1 om händelsen finns, 0 vid polarfall. cos_ha_out får värdet.
 */
static int hour_angle_cos(double lat, double decl, double zenith_deg, double *cos_ha_out)
{
	double lat_r = deg2rad(lat);
	double decl_r = deg2rad(decl);
	double denom = cos(lat_r) * cos(decl_r);
	double cos_ha;

	if (fabs(denom) < 1e-12)
		return 0;
	cos_ha = (cos(deg2rad(zenith_deg)) - sin(lat_r) * sin(decl_r)) / denom;
	if (cos_ha_out)
		*cos_ha_out = cos_ha;
	return (cos_ha >= -1.0 && cos_ha <= 1.0) ? 1 : 0;
}

/**
 * @brief UTC-minuter från midnatt för upp- eller nedgång vid zenitvinkel.
 * @param sunrise 1 för uppgång, 0 för nedgång.
 * @return 1 om händelsen finns den UTC-dagen, annars 0.
 */
static int event_utc_minutes(double lat, double lon, int year, int mon, int day,
			     double zenith_deg, int sunrise, double *utc_min_out)
{
	struct tm tm;
	time_t noon;
	double decl, eqtime, cos_ha, ha, utc_min;
	int iter;

	memset(&tm, 0, sizeof(tm));
	tm.tm_year = year - 1900;
	tm.tm_mon = mon - 1;
	tm.tm_mday = day;
	tm.tm_hour = 12;
	noon = timegm(&tm);
	if (noon == (time_t)-1)
		return 0;

	solar_decl_eqtime(julian_day(noon), &decl, &eqtime);
	utc_min = 720.0;

	for (iter = 0; iter < 3; iter++) {
		time_t ev;
		if (!hour_angle_cos(lat, decl, zenith_deg, &cos_ha))
			return 0;
		ha = rad2deg(acos(clamp_unit(cos_ha)));
		if (sunrise)
			utc_min = 720.0 - 4.0 * (lon + ha) - eqtime;
		else
			utc_min = 720.0 - 4.0 * (lon - ha) - eqtime;

		memset(&tm, 0, sizeof(tm));
		tm.tm_year = year - 1900;
		tm.tm_mon = mon - 1;
		tm.tm_mday = day;
		ev = timegm(&tm);
		if (ev == (time_t)-1)
			return 0;
		ev += (time_t)llround(utc_min * 60.0);
		solar_decl_eqtime(julian_day(ev), &decl, &eqtime);
	}

	if (!hour_angle_cos(lat, decl, zenith_deg, &cos_ha))
		return 0;
	ha = rad2deg(acos(clamp_unit(cos_ha)));
	if (sunrise)
		utc_min = 720.0 - 4.0 * (lon + ha) - eqtime;
	else
		utc_min = 720.0 - 4.0 * (lon - ha) - eqtime;

	if (utc_min_out)
		*utc_min_out = utc_min;
	return 1;
}

/**
 * @brief Formaterar UTC-minuter som HH:MM, eller "-" om händelsen saknas.
 */
static void format_hhmm(int has_event, double utc_min, char *out, size_t out_sz)
{
	int total, hh, mm;

	if (!has_event) {
		snprintf(out, out_sz, "-");
		return;
	}
	total = (int)llround(utc_min);
	while (total < 0) total += 1440;
	while (total >= 1440) total -= 1440;
	hh = total / 60;
	mm = total % 60;
	snprintf(out, out_sz, "%02d:%02d", hh, mm);
}

/**
 * @brief Minuter tills ett skikt når önskad belysning enligt samma höjdtest som tillståndet.
 *
 * Timvinkelformeln kan landa en sekund före den höjd då e > −α(H). Nedräkningen
 * följer därför solhöjden, så att visat tillstånd och tid kvar byter samtidigt.
 *
 * @param alpha Depressionvinkel för skiktet i grader.
 * @param want_lit 1 om skiktet ska bli belyst, 0 om det ska bli mörkt.
 * @return Minuter till händelsen, eller -1 om den saknas inom 26 timmar.
 */
static int minutes_until_layer(double lat, double lon, time_t utc,
			       double alpha, int want_lit)
{
	int s;

	for (s = 1; s <= 26 * 3600; s++) {
		double e = solar_elevation_deg(lat, lon, utc + s);
		int lit = (e > -alpha) ? 1 : 0;

		if (lit == want_lit)
			return (s + 59) / 60;
	}
	return -1;
}

double greyline_layer_depression_deg(double height_km)
{
	double ratio;

	if (height_km <= GL_SCREEN_KM)
		return 0.0;
	ratio = (GL_EARTH_KM + GL_SCREEN_KM) / (GL_EARTH_KM + height_km);
	return rad2deg(acos(clamp_unit(ratio)));
}

int greyline_compute(const char *locator, time_t utc, GreylineInfo *out)
{
	double lat = 0.0, lon = 0.0;
	double a_d80, a_f150, a_f300;
	double z_d80, z_f300;
	double sr_min = 0.0, ss_min = 0.0;
	int has_sr, has_ss;
	struct tm tm;
	double el_later;

	if (out == NULL)
		return 0;
	memset(out, 0, sizeof(*out));
	out->state = GREYLINE_INVALID;
	out->remain_min = -1;
	snprintf(out->sunrise_utc, sizeof(out->sunrise_utc), "-");
	snprintf(out->sunset_utc, sizeof(out->sunset_utc), "-");

	if (!locator_to_latlon(locator, &lat, &lon))
		return 0;
	if (gmtime_r(&utc, &tm) == NULL)
		return 0;

	a_d80 = greyline_layer_depression_deg(GREYLINE_D80_KM);
	a_f150 = greyline_layer_depression_deg(GREYLINE_F150_KM);
	a_f300 = greyline_layer_depression_deg(GREYLINE_F300_KM);
	z_d80 = 90.0 + a_d80;
	z_f300 = 90.0 + a_f300;

	out->elevation_deg = solar_elevation_deg(lat, lon, utc);
	out->d80_lit = (out->elevation_deg > -a_d80) ? 1 : 0;
	out->f150_lit = (out->elevation_deg > -a_f150) ? 1 : 0;
	out->f300_lit = (out->elevation_deg > -a_f300) ? 1 : 0;

	if (out->d80_lit)
		out->state = GREYLINE_DAY;
	else if (out->f150_lit)
		out->state = GREYLINE_GL150;
	else if (out->f300_lit)
		out->state = GREYLINE_GL300;
	else
		out->state = GREYLINE_NIGHT;

	out->greyline_active = (out->state == GREYLINE_GL150 || out->state == GREYLINE_GL300);

	has_sr = event_utc_minutes(lat, lon, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
				   GL_GROUND_ZENITH, 1, &sr_min);
	has_ss = event_utc_minutes(lat, lon, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
				   GL_GROUND_ZENITH, 0, &ss_min);
	out->has_ground_sr = has_sr;
	out->has_ground_ss = has_ss;
	format_hhmm(has_sr, sr_min, out->sunrise_utc, sizeof(out->sunrise_utc));
	format_hhmm(has_ss, ss_min, out->sunset_utc, sizeof(out->sunset_utc));

	{
		double dummy;
		int d80_rises = event_utc_minutes(lat, lon, tm.tm_year + 1900, tm.tm_mon + 1,
						  tm.tm_mday, z_d80, 1, &dummy);
		int d80_sets = event_utc_minutes(lat, lon, tm.tm_year + 1900, tm.tm_mon + 1,
						 tm.tm_mday, z_d80, 0, &dummy);
		int f300_rises = event_utc_minutes(lat, lon, tm.tm_year + 1900, tm.tm_mon + 1,
						   tm.tm_mday, z_f300, 1, &dummy);
		out->d80_always_lit = (!d80_sets && out->d80_lit) ? 1 : 0;
		out->f300_never_lit = (!f300_rises && !out->f300_lit) ? 1 : 0;
		(void)d80_rises;
	}

	el_later = solar_elevation_deg(lat, lon, utc + 60);

	if (out->greyline_active) {
		if (el_later >= out->elevation_deg) {
			int to_d80 = minutes_until_layer(lat, lon, utc, a_d80, 1);

			/* Stigande sol: räkna mot D80 bara om skiktet faktiskt tänds.
			 * Annars tar fönstret slut när F300 slocknar. */
			if (to_d80 >= 0)
				out->remain_min = to_d80;
			else
				out->remain_min = minutes_until_layer(lat, lon, utc, a_f300, 0);
		} else {
			out->remain_min = minutes_until_layer(lat, lon, utc, a_f300, 0);
		}
	} else if (out->state == GREYLINE_DAY) {
		out->remain_min = minutes_until_layer(lat, lon, utc, a_d80, 0);
	} else if (out->state == GREYLINE_NIGHT) {
		out->remain_min = minutes_until_layer(lat, lon, utc, a_f300, 1);
	} else {
		out->remain_min = -1;
	}

	out->valid = 1;
	return 1;
}

/**
 * @brief Hämtar grålinjedata för aktuell UTC-minut.
 *
 * Värdena räknas vid minutens början och återanvänds tills UTC-minuten
 * eller lokatorn ändras.
 */
int greyline_get(const char *locator, time_t utc, GreylineInfo *out)
{
	static GreylineInfo cache;
	static char cache_loc[16];
	static time_t cache_minute = (time_t)-1;
	static int cache_ok;
	time_t minute;
	time_t snapped;

	if (out == NULL)
		return 0;

	minute = utc / 60;
	if (cache_ok && locator != NULL && cache_minute == minute &&
	    strcmp(cache_loc, locator) == 0) {
		*out = cache;
		return cache.valid;
	}

	snapped = utc - (utc % 60);
	if (!greyline_compute(locator, snapped, out)) {
		cache_ok = 0;
		memset(out, 0, sizeof(*out));
		out->state = GREYLINE_INVALID;
		out->remain_min = -1;
		return 0;
	}

	cache = *out;
	snprintf(cache_loc, sizeof(cache_loc), "%s", locator ? locator : "");
	cache_minute = minute;
	cache_ok = 1;
	return 1;
}
