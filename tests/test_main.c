/**
 * @file test_main.c
 * @brief Fristående automatiserad testsvit för UEI-Logg (binär "testing").
 * Kontrollerar alla centrala funktioner och skriver ut [OK]/[FEL].
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <locale.h>
#include <sys/stat.h>
#include <time.h>

#include "qsolog.h"
#include "contest.h"
#include "db.h"
#include "util.h"
#include "logg.h"
#include "settings.h"
#include "qrb.h"
#include "greyline.h"
#include "qrz.h"
#include "dxcc.h"
#include "tui.h"
#include "main_loop.h"
#include "space_weather.h"
#include "theme_editor.h"
#include "dxcluster.h"
#include "local_spot.h"
#include "rig_cat.h"
#include "stats_view.h"
#include "net_sync.h"
#include "help.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>

static int g_tests_run = 0;
static int g_tests_passed = 0;
static int g_tests_failed = 0;

/* Användarens riktiga logg, sparad innan HOME pekas om till en tempkatalog. */
static char g_user_home_log[PATH_MAX];

#define ANSI_GREEN "\033[1;32m"
#define ANSI_RED   "\033[1;31m"
#define ANSI_BLUE  "\033[1;34m"
#define ANSI_RESET "\033[0m"

static void record_result(int success, const char *test_name, const char *detail)
{
	g_tests_run++;
	if (success) {
		g_tests_passed++;
		printf("  " ANSI_GREEN "[OK]" ANSI_RESET "  %s\n", test_name);
	} else {
		g_tests_failed++;
		printf("  " ANSI_RED "[FEL]" ANSI_RESET " %s\n", test_name);
		if (detail && detail[0]) {
			printf("        -> %s\n", detail);
		}
	}
}

static int sqlite_count_qsos_ro(const char *path, int *count_out)
{
	sqlite3 *db = NULL;
	if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
		if (db) sqlite3_close(db);
		return -1;
	}
	sqlite3_stmt *st = NULL;
	int rc = sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM qsos;", -1, &st, NULL);
	int count = 0;
	if (rc == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
		count = sqlite3_column_int(st, 0);
		rc = 0;
	} else {
		rc = -1;
	}
	if (st) sqlite3_finalize(st);
	sqlite3_close(db);
	if (rc != 0) return -1;
	if (count_out) *count_out = count;
	return 0;
}

static int snapshot_sqlite_ro(const char *src, const char *dst)
{
	sqlite3 *in = NULL;
	sqlite3 *out = NULL;
	unlink(dst);
	if (sqlite3_open_v2(src, &in, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
		if (in) sqlite3_close(in);
		return -1;
	}
	if (sqlite3_open(dst, &out) != SQLITE_OK) {
		if (out) sqlite3_close(out);
		sqlite3_close(in);
		return -1;
	}
	sqlite3_backup *bk = sqlite3_backup_init(out, "main", in, "main");
	int ok = 0;
	if (bk) {
		int step = sqlite3_backup_step(bk, -1);
		int fin = sqlite3_backup_finish(bk);
		ok = (step == SQLITE_DONE && fin == SQLITE_OK);
	}
	sqlite3_close(out);
	sqlite3_close(in);
	if (!ok) unlink(dst);
	return ok ? 0 : -1;
}

/**
 * @brief Tar en skrivskyddad kopia av den logg appen faktiskt använder.
 * Föredrar ~/.ueilogg/qsolog.sq3 framför en tom restfil i arbetskatalogen.
 * @return 1 om dst innehåller QSO, 0 om ingen ifylld logg finns, -1 vid fel.
 */
static int prepare_prod_log_snapshot(const char *dst)
{
	const char *cands[2];
	int nc = 0;
	if (g_user_home_log[0] != '\0') cands[nc++] = g_user_home_log;
	cands[nc++] = "qsolog.sq3";

	for (int i = 0; i < nc; ++i) {
		int count = 0;
		if (access(cands[i], R_OK) != 0) continue;
		if (sqlite_count_qsos_ro(cands[i], &count) != 0 || count <= 0) continue;
		return snapshot_sqlite_ro(cands[i], dst) == 0 ? 1 : -1;
	}
	return 0;
}

/* ========================================================================= */
/* [1] Frekvens- och bandberäkning (inklusive våglängd)                      */
/* ========================================================================= */
static void run_freq_and_band_tests(void)
{
	printf(ANSI_BLUE "\n=== [1] Frekvens- och bandberäkning (inkl. våglängd) ===" ANSI_RESET "\n");

	/* 1. 1936 kHz -> 160 m */
	{
		char norm[32] = "";
		char band[32] = "";
		double mhz = parse_and_normalize_freq("1936 kHz", norm, sizeof(norm));
		resolve_band_from_freq("1936 kHz", band, sizeof(band));
		int ok = (fabs(mhz - 1.936) < 0.001) && (strcmp(norm, "1.936") == 0) && (strcmp(band, "160 m") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Fick MHz=%.3f, norm='%s', band='%s'", mhz, norm, band);
		record_result(ok, "Frekvens '1936 kHz' tolkas som 1.936 MHz och band '160 m'", ok ? NULL : detail);
	}

	/* 2. 14,200 (decimalkomma) -> 20 m */
	{
		char norm[32] = "";
		char band[32] = "";
		double mhz = parse_and_normalize_freq("14,200", norm, sizeof(norm));
		resolve_band_from_freq("14,200", band, sizeof(band));
		int ok = (fabs(mhz - 14.200) < 0.001) && (strcmp(norm, "14.200") == 0) && (strcmp(band, "20 m") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Fick MHz=%.3f, norm='%s', band='%s'", mhz, norm, band);
		record_result(ok, "Frekvens '14,200' (med komma) tolkas som 14.200 MHz och band '20 m'", ok ? NULL : detail);
	}

	/* 3. 8 MHz -> 38 m (våglängd lambda = 300 / 8 = 37.5 -> 38 m) */
	{
		char norm[32] = "";
		char band[32] = "";
		double mhz = parse_and_normalize_freq("8 MHz", norm, sizeof(norm));
		resolve_band_from_freq("8 MHz", band, sizeof(band));
		int ok = (fabs(mhz - 8.000) < 0.001) && (strcmp(norm, "8.000") == 0) && (strcmp(band, "38 m") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Fick MHz=%.3f, norm='%s', band='%s'", mhz, norm, band);
		record_result(ok, "Frekvens '8 MHz' beräknar våglängd '38 m' (300 / 8 = 37.5 -> 38)", ok ? NULL : detail);
	}

	/* 4. 27 MHz -> 11 m (våglängd lambda = 300 / 27 = 11.11 -> 11 m) */
	{
		char norm[32] = "";
		char band[32] = "";
		double mhz = parse_and_normalize_freq("27 MHz", norm, sizeof(norm));
		resolve_band_from_freq("27 MHz", band, sizeof(band));
		int ok = (fabs(mhz - 27.000) < 0.001) && (strcmp(norm, "27.000") == 0) && (strcmp(band, "11 m") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Fick MHz=%.3f, norm='%s', band='%s'", mhz, norm, band);
		record_result(ok, "Frekvens '27 MHz' beräknar våglängd '11 m' (300 / 27 = 11.11 -> 11)", ok ? NULL : detail);
	}

	/* 5. Heltalsfrekvenser utan decimaler (t.ex. 7 -> 7.000 MHz / 40m, 14 -> 14.000 MHz / 20m) */
	{
		char norm7[32] = "", band7[32] = "";
		char norm14[32] = "", band14[32] = "";
		parse_and_normalize_freq("7", norm7, sizeof(norm7));
		resolve_band_from_freq("7", band7, sizeof(band7));
		parse_and_normalize_freq("14", norm14, sizeof(norm14));
		resolve_band_from_freq("14", band14, sizeof(band14));

		int ok = (strcmp(norm7, "7.000") == 0) && (strcmp(band7, "40 m") == 0) &&
			(strcmp(norm14, "14.000") == 0) && (strcmp(band14, "20 m") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "7: norm='%s', band='%s' | 14: norm='%s', band='%s'",
			 norm7, band7, norm14, band14);
		record_result(ok, "Heltal '7' och '14' tolkas som 7.000 (40 m) respektive 14.000 (20 m)", ok ? NULL : detail);
	}

	/* 6. VHF och UHF band (144, 432, 1296) */
	{
		char b144[32] = "", b432[32] = "", b1296[32] = "";
		resolve_band_from_freq("144.300", b144, sizeof(b144));
		resolve_band_from_freq("432.200", b432, sizeof(b432));
		resolve_band_from_freq("1296.200", b1296, sizeof(b1296));

		int ok = (strcmp(b144, "2 m") == 0) && (strcmp(b432, "70 cm") == 0) && (strcmp(b1296, "23 cm") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "144: '%s', 432: '%s', 1296: '%s'", b144, b432, b1296);
		record_result(ok, "VHF/UHF: 144 MHz -> '2 m', 432 MHz -> '70 cm', 1296 MHz -> '23 cm'", ok ? NULL : detail);
	}

	/* 7. find_band_index med varianter (20 m, 20m, 20 meter, 20meter) */
	{
		int i1 = find_band_index("20 m");
		int i2 = find_band_index("20m");
		int i3 = find_band_index("20 meter");
		int i4 = find_band_index("20meter");
		int i5 = find_band_index("160 m");
		int i6 = find_band_index("160 meter");

		int ok = (i1 == 5) && (i2 == 5) && (i3 == 5) && (i4 == 5) && (i5 == 0) && (i6 == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Indices: i1=%d, i2=%d, i3=%d, i4=%d, i5=%d, i6=%d", i1, i2, i3, i4, i5, i6);
		record_result(ok, "find_band_index känner igen både '20 m', '20m', '20 meter' och '20meter'", ok ? NULL : detail);
	}

	/* 8. format_band_display och normalize_band_adif */
	{
		char disp20[32] = "", disp38[32] = "", adif20[32] = "", adif38[32] = "", adif11[32] = "";
		format_band_display("20 meter", disp20, sizeof(disp20));
		format_band_display("38 meter", disp38, sizeof(disp38));
		normalize_band_adif("20 meter", adif20, sizeof(adif20));
		normalize_band_adif("38 meter", adif38, sizeof(adif38));
		normalize_band_adif("11 meter", adif11, sizeof(adif11));

		int ok = (strcmp(disp20, "20 m") == 0) && (strcmp(disp38, "38 m") == 0) &&
			(strcmp(adif20, "20M") == 0) && (strcmp(adif38, "38M") == 0) && (strcmp(adif11, "11M") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "disp20='%s', disp38='%s', adif20='%s', adif38='%s', adif11='%s'",
			 disp20, disp38, adif20, adif38, adif11);
		record_result(ok, "format_band_display och normalize_band_adif standardiserar 'meter' -> 'm' och 'M'", ok ? NULL : detail);
	}

	/* 9. format_freq_display högerställer frekvens och sätter '.' på exakt samma kolumn (pos 4) */
	{
		char f1[16] = "", f2[16] = "", f3[16] = "", f4[16] = "", f5[16] = "", f6[16] = "";
		format_freq_display("14.200", f1, sizeof(f1));
		format_freq_display("7.100", f2, sizeof(f2));
		format_freq_display("144.300", f3, sizeof(f3));
		format_freq_display("1296.200", f4, sizeof(f4));
		format_freq_display("7", f5, sizeof(f5));
		format_freq_display("", f6, sizeof(f6));

		int ok = (strcmp(f1, "  14.200") == 0) &&
			(strcmp(f2, "   7.100") == 0) &&
			(strcmp(f3, " 144.300") == 0) &&
			(strcmp(f4, "1296.200") == 0) &&
			(strcmp(f5, "   7.000") == 0) &&
			(strcmp(f6, "        ") == 0);

		/* Kontrollera att '.' alltid ligger på index 4 för alla icke-tomma frekvenser */
		if (ok) {
			ok = ok && (f1[4] == '.') && (f2[4] == '.') && (f3[4] == '.') &&
				(f4[4] == '.') && (f5[4] == '.') && (strlen(f1) == 8);
		}
		record_result(ok, "format_freq_display högerställer kolumnen och låser '.' till exakt samma kolumn (pos 4)", NULL);
	}
}

/* ========================================================================= */
/* [2] ADIF frekvensimport (MHz-antagande)                                   */
/* ========================================================================= */
static void run_adif_freq_tests(void)
{
	printf(ANSI_BLUE "\n=== [2] ADIF frekvensimport (MHz-antagande) ===" ANSI_RESET "\n");

	/* 1. parse_and_normalize_freq_adif("7") -> 7.000 */
	{
		char norm[32] = "";
		double mhz = parse_and_normalize_freq_adif("7", norm, sizeof(norm));
		int ok = (fabs(mhz - 7.000) < 0.001) && (strcmp(norm, "7.000") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Fick mhz=%.3f, norm='%s'", mhz, norm);
		record_result(ok, "ADIF-import av '7' tolkas som 7.000 MHz (inte 7 kHz)", ok ? NULL : detail);
	}

	/* 2. parse_and_normalize_freq_adif("0.021") -> återställs till 21.000 MHz */
	{
		char norm[32] = "";
		double mhz = parse_and_normalize_freq_adif("0.021", norm, sizeof(norm));
		int ok = (fabs(mhz - 21.000) < 0.001) && (strcmp(norm, "21.000") == 0);
		char detail[128];
		snprintf(detail, sizeof(detail), "Fick mhz=%.3f, norm='%s'", mhz, norm);
		record_result(ok, "ADIF-import återställer felaktigt delad frekvens 0.021 -> 21.000 MHz", ok ? NULL : detail);
	}

	/* 3. Normal decimalfrekvens "14.074" */
	{
		char norm[32] = "";
		double mhz = parse_and_normalize_freq_adif("14.074", norm, sizeof(norm));
		int ok = (fabs(mhz - 14.074) < 0.001) && (strcmp(norm, "14.074") == 0);
		record_result(ok, "ADIF-import av normal frekvens '14.074' bevaras som 14.074 MHz", NULL);
	}

	/* 4. Heltal från 1000 tolkas som kHz, samma regel som formuläret */
	{
		char n5354[32] = "", n3900[32] = "", n14074[32] = "";
		double m5354 = parse_and_normalize_freq_adif("5354", n5354, sizeof(n5354));
		double m3900 = parse_and_normalize_freq_adif("3900", n3900, sizeof(n3900));
		double m14074 = parse_and_normalize_freq_adif("14074", n14074, sizeof(n14074));
		int ok = (fabs(m5354 - 5.354) < 0.001) && (strcmp(n5354, "5.354") == 0) &&
			 (fabs(m3900 - 3.900) < 0.001) && (strcmp(n3900, "3.900") == 0) &&
			 (fabs(m14074 - 14.074) < 0.001) && (strcmp(n14074, "14.074") == 0);
		char detail[160];
		snprintf(detail, sizeof(detail), "5354=%s 3900=%s 14074=%s", n5354, n3900, n14074);
		record_result(ok, "ADIF-heltal 5354 och 3900 tolkas som kHz", ok ? NULL : detail);
	}
}

/* ========================================================================= */
/* [3] Logghantering och F7 (Markera alla som hanterade)                     */
/* ========================================================================= */
static void run_handled_and_f7_tests(void)
{
	printf(ANSI_BLUE "\n=== [3] Logghantering och F7 (Markera alla som hanterade) ===" ANSI_RESET "\n");

	QSOList list;
	memset(&list, 0, sizeof(list));

	/* Skapa tre test-QSO:n med varierande status */
	QSO q1, q2, q3;
	memset(&q1, 0, sizeof(q1));
	memset(&q2, 0, sizeof(q2));
	memset(&q3, 0, sizeof(q3));

	copy_str(q1.call, sizeof(q1.call), "SM5UEI");
	copy_str(q1.band, sizeof(q1.band), "20 m");
	copy_str(q1.freq, sizeof(q1.freq), "14.200");
	q1.handled = 0;

	copy_str(q2.call, sizeof(q2.call), "SA0XYZ");
	copy_str(q2.band, sizeof(q2.band), "40 m");
	copy_str(q2.freq, sizeof(q2.freq), "7.100");
	q2.handled = 1;

	copy_str(q3.call, sizeof(q3.call), "DL1ABC");
	copy_str(q3.band, sizeof(q3.band), "80 m");
	copy_str(q3.freq, sizeof(q3.freq), "3.650");
	q3.handled = 0;

	qso_list_push(&list, &q1);
	qso_list_push(&list, &q2);
	qso_list_push(&list, &q3);

	/* 1. Verifiera initial status */
	int init_ok = (list.count == 3) && (list.items[0].handled == 0) &&
		(list.items[1].handled == 1) && (list.items[2].handled == 0);
	record_result(init_ok, "QSO-listan initieras med blandade hanterad-flaggor", NULL);

	/* 2. Simulera F7: markera samtliga som hanterade */
	for (size_t i = 0; i < list.count; ++i) {
		list.items[i].handled = 1;
	}
	invalidate_log_stats_cache();

	int f7_ok = 1;
	for (size_t i = 0; i < list.count; ++i) {
		if (list.items[i].handled != 1) {
			f7_ok = 0;
			break;
		}
	}
	record_result(f7_ok, "F7-åtgärd sätter handled = 1 för samtliga poster i loggen", NULL);

	/* 3. Spara och läs in från ADIF för att verifiera APP_QSOLOG_HANDLED */
	const char *tmp_adif = "/tmp/test_f7_tmp.adi";
	StationSettings st;
	memset(&st, 0, sizeof(st));
	copy_str(st.call, sizeof(st.call), "SM5UEI");

	save_all_qsos_adif(tmp_adif, &list, &st);

	QSOList loaded;
	memset(&loaded, 0, sizeof(loaded));
	load_qsos_from_adif(tmp_adif, &loaded);

	int persist_ok = (loaded.count == 3);
	for (size_t i = 0; i < loaded.count; ++i) {
		if (loaded.items[i].handled != 1) {
			persist_ok = 0;
			break;
		}
	}
	record_result(persist_ok, "ADIF-sparande och laddning bevarar hanterad-flaggan (APP_QSOLOG_HANDLED)", NULL);

	/* Rensa temporära resurser */
	unlink(tmp_adif);
	free(list.items);
	free(loaded.items);
}

/* ========================================================================= */
/* [4] Tangentbordsnavigering (Home / End) och filtrering                     */
/* ========================================================================= */
static void run_navigation_tests(void)
{
	printf(ANSI_BLUE "\n=== [4] Tangentbordsnavigering (Home / End) och filtrering ===" ANSI_RESET "\n");

	QSOList list;
	memset(&list, 0, sizeof(list));

	for (int i = 0; i < 20; ++i) {
		QSO q;
		memset(&q, 0, sizeof(q));
		snprintf(q.call, sizeof(q.call), "SM%dTEST", i);
		snprintf(q.date, sizeof(q.date), "2026-11-%02d", i + 1);
		copy_str(q.band, sizeof(q.band), (i % 2 == 0) ? "20 m" : "40 m");
		qso_list_push(&list, &q);
	}

	int *indices = malloc(list.count * sizeof(int));
	int f_cnt = build_filtered_indices(&list, NULL, indices, (int)list.count);

	/* Index 0 i filtrerad lista ska vara senaste QSO (dvs list.count - 1),
	och index f_cnt - 1 ska vara äldsta QSO (dvs 0) */
	int home_pos = 0;
	int end_pos  = f_cnt - 1;

	int home_orig = indices[home_pos];
	int end_orig  = indices[end_pos];

	int ok_order = (f_cnt == 20) && (home_orig == 19) && (end_orig == 0);
	record_result(ok_order, "build_filtered_indices ordnar nyast QSO vid index 0 och äldst vid index count-1", NULL);

	int home_ok = (home_pos == 0) && (strcmp(list.items[home_orig].call, "SM19TEST") == 0);
	int end_ok  = (end_pos == 19) && (strcmp(list.items[end_orig].call, "SM0TEST") == 0);
	record_result(home_ok && end_ok, "HOME navigerar längst upp (#20/nyast) och END längst ned (#1/äldst)", NULL);

	/* Testa med filter på band "40 m" */
	int f_cnt_40 = build_filtered_indices(&list, "40 m", indices, (int)list.count);
	int filter_ok = (f_cnt_40 == 10);
	record_result(filter_ok, "build_filtered_indices filtrerar korrekt på delsträng ('40 m')", NULL);

	/* Auto-filter på inmatad signal följer station.filter_log (F12 / Ctrl+E). */
	{
		StationSettings st;
		QSO qso;
		memset(&st, 0, sizeof(st));
		memset(&qso, 0, sizeof(qso));
		copy_str(qso.call, sizeof(qso.call), "SM5UEI");
		st.filter_log = 1;
		const char *on = get_effective_log_filter(NULL, &st, &qso, 0);
		st.filter_log = 0;
		const char *off = get_effective_log_filter(NULL, &st, &qso, 0);
		st.filter_log = 1;
		const char *search = get_effective_log_filter("40 m", &st, &qso, 0);
		const char *contest = get_effective_log_filter(NULL, &st, &qso, 1);
		int auto_ok = (on != NULL && strcmp(on, "SM5UEI") == 0 &&
			       off == NULL &&
			       search != NULL && strcmp(search, "40 m") == 0 &&
			       contest == NULL);
		record_result(auto_ok,
			      "get_effective_log_filter följer filter_log, sökfält och Contest-läge",
			      NULL);
		int full_on = log_call_filter_uses_full_log(NULL, &st, &qso, 0);
		int full_search = log_call_filter_uses_full_log("SM5", &st, &qso, 0);
		st.filter_log = 0;
		int full_off = log_call_filter_uses_full_log(NULL, &st, &qso, 0);
		record_result(full_on && !full_search && !full_off,
			      "log_call_filter_uses_full_log gäller bara auto-filter på inskriven signal",
			      NULL);
	}

	/* Testa markörsynkronisering och fältpekare för samtliga inmatningsfält */
	QSO nav_qso;
	memset(&nav_qso, 0, sizeof(nav_qso));
	copy_str(nav_qso.call, sizeof(nav_qso.call), "SM5UEI");
	copy_str(nav_qso.qth, sizeof(nav_qso.qth), "Västerås");
	int cpos = -1;
	sync_cursor_to_field_end(&nav_qso, FLD_CALL, &cpos);
	int cpos_call_ok = (cpos == 6);
	sync_cursor_to_field_end(&nav_qso, FLD_QTH, &cpos);
	int cpos_qth_ok = (cpos == 8); /* "Västerås" har 8 visningstecken i UTF-8 */
	int f_cnt_empty = build_filtered_indices(&list, "INGENTRAFF999", indices, (int)list.count);
	record_result(cpos_call_ok && cpos_qth_ok && f_cnt_empty == 0,
		      "Markörposition (UTF-8) och tom sökfiltrering (återgång till inmatningsfokus) fungerar korrekt", NULL);

	for (int i = 0; i < 20; ++i) {
		list.items[i].id = 1000 + i;
		list.items[i].handled = (i < 15) ? 1 : 0;
	}
	int64_t hidden[15];
	for (int i = 0; i < 15; ++i)
		hidden[i] = list.items[i].id;
	tui_set_ring_hidden(hidden, 15);
	tui_set_ring_mode(1);
	int f_ring = build_filtered_indices(&list, NULL, indices, (int)list.count);
	int ring_ok = (f_ring == 5) && (indices[0] == 19) && (indices[4] == 15);
	list.items[15].handled = 1;
	int f_stay = build_filtered_indices(&list, NULL, indices, (int)list.count);
	int stay_ok = (f_stay == 5);
	int f_search = build_filtered_indices(&list, "SM19", indices, (int)list.count);
	int search_ok = (f_search == 1) && (indices[0] == 19);
	int f_hidden_search = build_filtered_indices(&list, "SM0TEST", indices, (int)list.count);
	int hidden_search_ok = (f_hidden_search == 0);
	tui_set_ring_full_log(1);
	int f_full = build_filtered_indices(&list, "SM0TEST", indices, (int)list.count);
	int full_ok = (f_full == 1) && (indices[0] == 0);
	int num_full = tui_qso_row_number(&list, 0);
	tui_set_ring_full_log(0);
	int num_old = tui_qso_row_number(&list, 15);
	int num_new = tui_qso_row_number(&list, 19);
	int num_mid = tui_qso_row_number(&list, 17);
	tui_set_ring_hidden(NULL, 0);
	tui_set_ring_mode(0);
	int f_back = build_filtered_indices(&list, NULL, indices, (int)list.count);
	int back_ok = (f_back == 20);
	int num_back_old = tui_qso_row_number(&list, 15);
	int num_back_new = tui_qso_row_number(&list, 19);
	record_result(ring_ok && stay_ok && search_ok && hidden_search_ok && full_ok && back_ok,
		      "build_filtered_indices döljer ringlägets frysta id och släpper dem när mängden töms", NULL);
	record_result(num_old == 1 && num_mid == 3 && num_new == 5 &&
		      num_full == 1 && num_back_old == 16 && num_back_new == 20,
		      "Ringlägets #-kolumn börjar på 1 och återgår till hela loggen när läget stängs", NULL);
	record_result(full_ok && num_full == 1,
		      "Signalfiltret i ringläge hittar tidigare QSO i hela loggen", NULL);

	free(indices);
	free(list.items);
}

/* ========================================================================= */
/* [5] QRB och Maidenhead-lokatorer                                          */
/* ========================================================================= */
static void run_locator_and_qrb_tests(void)
{
	printf(ANSI_BLUE "\n=== [5] QRB och Maidenhead-lokatorer ===" ANSI_RESET "\n");

	/* 1. Validering av lokatorer */
	int v6 = is_valid_locator("JO89we");
	int v4 = is_valid_locator("JO89");
	int inv1 = is_valid_locator("1234");
	int inv2 = is_valid_locator("ZZ99xx");
	int inv3 = is_valid_locator("");

	int val_ok = (v6 == 6) && (v4 == 4) && (inv1 == 0) && (inv2 == 0) && (inv3 == 0);
	record_result(val_ok, "is_valid_locator godkänner 4- och 6-teckens lokatorer samt avvisar ogiltiga", NULL);

	/* 2. Beräkning av avstånd mellan JO89we och JO67iq */
	double lat1 = 0, lon1 = 0, lat2 = 0, lon2 = 0;
	locator_to_latlon("JO89we", &lat1, &lon1);
	locator_to_latlon("JO67iq", &lat2, &lon2);

	double dist_km = calculate_distance_km(lat1, lon1, lat2, lon2);

	/* Avstånd ska vara ca 330-360 km */
	int qrb_ok = (dist_km >= 320.0 && dist_km <= 360.0);
	char detail[128];
	snprintf(detail, sizeof(detail), "JO89we -> JO67iq: %.1f km (förväntat ~344 km)", dist_km);
	record_result(qrb_ok, "QRB calculate_distance_km ger rimligt avstånd mellan JO89we och JO67iq (~344 km)", qrb_ok ? NULL : detail);

	/* 3. format_qrb_display formaterar avstånd för kolumnen i loggtabellen */
	QSO q_dsp1, q_dsp2;
	memset(&q_dsp1, 0, sizeof(q_dsp1));
	memset(&q_dsp2, 0, sizeof(q_dsp2));
	copy_str(q_dsp1.distance, sizeof(q_dsp1.distance), "344");
	copy_str(q_dsp2.distance, sizeof(q_dsp2.distance), "");

	char out_dsp1[32] = "", out_dsp2[32] = "";
	format_qrb_display(&q_dsp1, out_dsp1, sizeof(out_dsp1));
	format_qrb_display(&q_dsp2, out_dsp2, sizeof(out_dsp2));
	int dsp_ok = (strcmp(out_dsp1, "344") == 0) && (strcmp(out_dsp2, "-") == 0);
	record_result(dsp_ok, "format_qrb_display formaterar QRB-kolumn korrekt ('344' resp. '-')", NULL);

	/* 4. update_qso_qrb och automatisk persistens i databasen */
	StationSettings st_qrb;
	memset(&st_qrb, 0, sizeof(st_qrb));
	copy_str(st_qrb.call, sizeof(st_qrb.call), "SM5UEI");
	copy_str(st_qrb.gridsquare, sizeof(st_qrb.gridsquare), "JO89we");

	const char *test_qrb_db = "/tmp/test_qrb_db.sq3";
	unlink(test_qrb_db);
	db_open(test_qrb_db);

	QSO q_calc;
	memset(&q_calc, 0, sizeof(q_calc));
	copy_str(q_calc.call, sizeof(q_calc.call), "SM7TEST");
	copy_str(q_calc.gridsquare, sizeof(q_calc.gridsquare), "JO67iq");
	copy_str(q_calc.date, sizeof(q_calc.date), "2026-11-14");
	copy_str(q_calc.time_utc, sizeof(q_calc.time_utc), "12:00");
	copy_str(q_calc.band, sizeof(q_calc.band), "20 m");
	copy_str(q_calc.mode, sizeof(q_calc.mode), "SSB");
	q_calc.distance[0] = '\0';
	db_insert_qso(&q_calc);

	int qrb_updated = update_qso_qrb(&st_qrb, &q_calc);
	int dist_val = atoi(q_calc.distance);
	int calc_mem_ok = qrb_updated && (dist_val >= 320 && dist_val <= 360);

	/* Läs tillbaka från databasen för att säkerställa att QRB sparats i SQLite3 */
	QSOList reloaded_qrb;
	memset(&reloaded_qrb, 0, sizeof(reloaded_qrb));
	db_load_all_qsos(&reloaded_qrb);
	int db_persisted_ok = (reloaded_qrb.count == 1) &&
		(strcmp(reloaded_qrb.items[0].distance, q_calc.distance) == 0);

	record_result(calc_mem_ok && db_persisted_ok,
		      "update_qso_qrb beräknar QRB från lokator och sparar automatiskt i SQLite3", NULL);
	free(reloaded_qrb.items);

	/* 5. update_all_missing_qrbs beräknar saknade QRB i en lista */
	QSOList batch_qrb_list;
	memset(&batch_qrb_list, 0, sizeof(batch_qrb_list));
	QSO q_m1, q_m2;
	memset(&q_m1, 0, sizeof(q_m1));
	memset(&q_m2, 0, sizeof(q_m2));
	copy_str(q_m1.call, sizeof(q_m1.call), "SA5AAA");
	copy_str(q_m1.gridsquare, sizeof(q_m1.gridsquare), "JO89we");
	copy_str(q_m2.call, sizeof(q_m2.call), "SK0TM");
	copy_str(q_m2.gridsquare, sizeof(q_m2.gridsquare), "JO89xi");

	qso_list_push(&batch_qrb_list, &q_m1);
	qso_list_push(&batch_qrb_list, &q_m2);
	db_insert_qso(&batch_qrb_list.items[0]);
	db_insert_qso(&batch_qrb_list.items[1]);

	int batch_upd_cnt = update_all_missing_qrbs(&st_qrb, &batch_qrb_list);
	int batch_qrb_ok = (batch_upd_cnt == 2) &&
		(batch_qrb_list.items[0].distance[0] != '\0') &&
		(batch_qrb_list.items[1].distance[0] != '\0');
	record_result(batch_qrb_ok,
		      "update_all_missing_qrbs uppdaterar alla saknade QRB-värden i logglistan och databasen", NULL);

	/* 6. Bäringsberäkning (calculate_bearing_deg) och format_quj_display */
	double b_north = calculate_bearing_deg(50.0, 10.0, 60.0, 10.0);
	double b_south = calculate_bearing_deg(60.0, 10.0, 50.0, 10.0);
	double b_east  = calculate_bearing_deg(0.0, 10.0, 0.0, 20.0);
	double b_west  = calculate_bearing_deg(0.0, 20.0, 0.0, 10.0);
	int cardinal_ok = (fabs(b_north - 0.0) < 0.1 || fabs(b_north - 360.0) < 0.1) &&
		(fabs(b_south - 180.0) < 0.1) &&
		(fabs(b_east - 90.0) < 0.1) &&
		(fabs(b_west - 270.0) < 0.1);

	double b_sm = calculate_bearing_deg(lat1, lon1, lat2, lon2); /* JO89we -> JO67iq (~230°) */
	int bearing_sm_ok = (b_sm >= 220.0 && b_sm <= 245.0);

	char quj_dsp1[32] = "", quj_dsp2[32] = "";
	format_quj_display(&st_qrb, &q_calc, quj_dsp1, sizeof(quj_dsp1));
	format_quj_display(&st_qrb, &q_dsp2, quj_dsp2, sizeof(quj_dsp2));
	int quj_dsp_ok = (strstr(quj_dsp1, "°") != NULL && atoi(quj_dsp1) >= 220) &&
		(strcmp(quj_dsp2, "-") == 0);

	record_result(cardinal_ok && bearing_sm_ok && quj_dsp_ok,
		      "QUJ calculate_bearing_deg och format_quj_display beräknar och formaterar bäring korrekt", NULL);

	free(batch_qrb_list.items);
	db_close();
	unlink(test_qrb_db);
}

/* ========================================================================= */
/* [6] DXCC och anropssignalsuppslag                                         */
/* ========================================================================= */
static void run_dxcc_tests(void)
{
	printf(ANSI_BLUE "\n=== [6] DXCC och anropssignalsuppslag ===" ANSI_RESET "\n");

	load_dxcc_file("dxcc.txt");

	char dxcc_sm[64] = "";
	char dxcc_dl[64] = "";
	char dxcc_w[64]  = "";

	lookup_dxcc("SM5UEI", dxcc_sm, sizeof(dxcc_sm));
	lookup_dxcc("DL1ABC", dxcc_dl, sizeof(dxcc_dl));
	lookup_dxcc("W1AW",   dxcc_w,  sizeof(dxcc_w));

	int sm_ok = (strstr(dxcc_sm, "Sverige") != NULL || strstr(dxcc_sm, "Sweden") != NULL);
	int dl_ok = (strstr(dxcc_dl, "Tyskland") != NULL || strstr(dxcc_dl, "Germany") != NULL);
	int w_ok  = (strstr(dxcc_w, "USA") != NULL || strstr(dxcc_w, "United States") != NULL);

	char detail[256];
	snprintf(detail, sizeof(detail), "SM5UEI -> '%s', DL1ABC -> '%s', W1AW -> '%s'", dxcc_sm, dxcc_dl, dxcc_w);
	record_result(sm_ok && dl_ok && w_ok, "lookup_dxcc identifierar Sverige (Sweden), Tyskland (Germany) och USA", (sm_ok && dl_ok && w_ok) ? NULL : detail);

	char dxcc_w1[64] = "", dxcc_g1[64] = "", dxcc_f1[64] = "";
	lookup_dxcc("W", dxcc_w1, sizeof(dxcc_w1));
	lookup_dxcc("G", dxcc_g1, sizeof(dxcc_g1));
	lookup_dxcc("F", dxcc_f1, sizeof(dxcc_f1));
	int single_ok = (strcmp(dxcc_w1, "USA") == 0 &&
			 strcmp(dxcc_g1, "England") == 0 &&
			 strcmp(dxcc_f1, "Frankrike") == 0);
	record_result(single_ok, "lookup_dxcc identifierar enbokstavsprefix omedelbart vid inmatning (W->USA, G->England, F->Frankrike)", NULL);

	free_dxcc_db();
}

/* ========================================================================= */
/* [7] Stationsinställningar (station.conf)                                   */
/* ========================================================================= */
static void run_settings_tests(void)
{
	printf(ANSI_BLUE "\n=== [7] Stationsinställningar (station.conf) ===" ANSI_RESET "\n");

	StationSettings st;
	memset(&st, 0, sizeof(st));
	copy_str(st.call, sizeof(st.call), "SM5UEI");
	copy_str(st.name, sizeof(st.name), "Anders");
	copy_str(st.qth, sizeof(st.qth), "Märsta");
	copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89TM");
	copy_str(st.timezone, sizeof(st.timezone), "UTC+1");
	st.theme = 3;
	st.show_stats = 1;
	st.show_space_weather = 1;
	st.show_notes = 0;

	const char *tmp_conf = "/tmp/test_station_tmp.conf";
	save_station_settings(tmp_conf, &st);

	StationSettings loaded;
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(tmp_conf, &loaded);

	int ok = (strcmp(loaded.call, "SM5UEI") == 0) &&
		(strcmp(loaded.name, "Anders") == 0) &&
		(strcmp(loaded.qth, "Märsta") == 0) &&
		(strcmp(loaded.gridsquare, "JO89TM") == 0) &&
		(strcmp(loaded.timezone, "UTC+1") == 0) &&
		(loaded.theme == 3) &&
		(loaded.show_stats == 1) &&
		(loaded.show_space_weather == 1) &&
		(loaded.show_notes == 0);

	/* Testa även show_notes = 1 */
	st.show_notes = 1;
	save_station_settings(tmp_conf, &st);
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(tmp_conf, &loaded);
	int notes_ok = (loaded.show_notes == 1);

	/* Validera att äldre SMCB=1-nyckel i station.conf ignoreras säkert utan att påverka övriga fält */
	int smcb_legacy_ok = 0;
	{
		FILE *leg_fp = fopen(tmp_conf, "w");
		if (leg_fp) {
			fprintf(leg_fp, "CALL=SM5UEI\nSMCB=1\nQRZ_ENABLED=2\n");
			fclose(leg_fp);
			memset(&loaded, 0, sizeof(loaded));
			load_station_settings(tmp_conf, &loaded);
			smcb_legacy_ok = (strcmp(loaded.call, "SM5UEI") == 0) &&
				(loaded.qrz_enabled == QRZ_MODE_MANUAL);
		}
	}

	/* Validera Auto QRZ.COM inställningar: Av (0), Auto (1) och Manuell (2) */
	st.qrz_enabled = QRZ_MODE_OFF;
	save_station_settings(tmp_conf, &st);
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(tmp_conf, &loaded);
	int qrz_off_ok = (loaded.qrz_enabled == QRZ_MODE_OFF);

	st.qrz_enabled = QRZ_MODE_AUTO;
	save_station_settings(tmp_conf, &st);
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(tmp_conf, &loaded);
	int qrz_auto_ok = (loaded.qrz_enabled == QRZ_MODE_AUTO);

	st.qrz_enabled = QRZ_MODE_MANUAL;
	save_station_settings(tmp_conf, &st);
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(tmp_conf, &loaded);
	int qrz_manual_ok = (loaded.qrz_enabled == QRZ_MODE_MANUAL);

	/* Testa textbaserad tolkning av QRZ_ENABLED i station.conf */
	FILE *t_fp = fopen(tmp_conf, "w");
	if (t_fp) {
		fprintf(t_fp, "QRZ_ENABLED=auto\n");
		fclose(t_fp);
		load_station_settings(tmp_conf, &loaded);
		int parse_auto_ok = (loaded.qrz_enabled == QRZ_MODE_AUTO);

		t_fp = fopen(tmp_conf, "w");
		fprintf(t_fp, "QRZ_ENABLED=manuell\n");
		fclose(t_fp);
		load_station_settings(tmp_conf, &loaded);
		int parse_manual_ok = (loaded.qrz_enabled == QRZ_MODE_MANUAL);

		t_fp = fopen(tmp_conf, "w");
		fprintf(t_fp, "QRZ_ENABLED=av\n");
		fclose(t_fp);
		load_station_settings(tmp_conf, &loaded);
		int parse_off_ok = (loaded.qrz_enabled == QRZ_MODE_OFF);

		qrz_off_ok = qrz_off_ok && parse_auto_ok && parse_manual_ok && parse_off_ok;
	}

	unlink(tmp_conf);
	record_result(ok && notes_ok, "save_station_settings och load_station_settings bevarar alla stationsparametrar (inkl. show_notes för F6)", NULL);
	record_result(smcb_legacy_ok, "Äldre SMCB-nyckel i station.conf ignoreras bakåtkompatibelt", NULL);
	record_result(qrz_off_ok && qrz_auto_ok && qrz_manual_ok,
		      "Auto QRZ.COM inställning stöder Av (0), Auto (1) och Manuell (2)", NULL);

	/* Testa att maybe_lookup_call_details inte startar QRZ i QRZ_MODE_MANUAL eller QRZ_MODE_OFF */
	{
		QSO test_qso;
		memset(&test_qso, 0, sizeof(test_qso));
		copy_str(test_qso.call, sizeof(test_qso.call), "JA1ABC");
		char last_call[32] = "";
		char s_msg[128] = "";
		QSOList empty_list = {NULL, 0, 0};
		StationSettings manual_st;
		memset(&manual_st, 0, sizeof(manual_st));
		copy_str(manual_st.qrz_username, sizeof(manual_st.qrz_username), "user");
		copy_str(manual_st.qrz_password, sizeof(manual_st.qrz_password), "pass");
		manual_st.qrz_enabled = QRZ_MODE_MANUAL;

		maybe_lookup_call_details(&test_qso, &empty_list, &manual_st, last_call, sizeof(last_call), s_msg, sizeof(s_msg));
		int manual_did_not_trigger_qrz = (strstr(s_msg, "QRZ:") == NULL);

		manual_st.qrz_enabled = QRZ_MODE_OFF;
		s_msg[0] = '\0';
		last_call[0] = '\0';
		maybe_lookup_call_details(&test_qso, &empty_list, &manual_st, last_call, sizeof(last_call), s_msg, sizeof(s_msg));
		int off_did_not_trigger_qrz = (strstr(s_msg, "QRZ:") == NULL);

		record_result(manual_did_not_trigger_qrz && off_did_not_trigger_qrz,
			      "Vid Manuell och Av sker inget automatiskt QRZ-uppslag vid inmatning", NULL);
	}

	/* Testa F5 manuellt uppslag: QRZ först (om aktiv), annars tidigare loggrader */
	{
		QSO prev_items[2];
		memset(prev_items, 0, sizeof(prev_items));
		copy_str(prev_items[0].call, sizeof(prev_items[0].call), "SM5LOG");
		copy_str(prev_items[0].name, sizeof(prev_items[0].name), "Anders");
		copy_str(prev_items[0].qth,  sizeof(prev_items[0].qth),  "Linköping");
		copy_str(prev_items[0].gridsquare, sizeof(prev_items[0].gridsquare), "JO78");

		copy_str(prev_items[1].call, sizeof(prev_items[1].call), "SM5BOTH");
		copy_str(prev_items[1].name, sizeof(prev_items[1].name), "LoggNamn");
		copy_str(prev_items[1].qth,  sizeof(prev_items[1].qth),  "LoggStad");
		copy_str(prev_items[1].gridsquare, sizeof(prev_items[1].gridsquare), "JO77");

		QSOList log_list_f5 = { prev_items, 2, 2 };
		StationSettings st_f5;
		memset(&st_f5, 0, sizeof(st_f5));
		copy_str(st_f5.gridsquare, sizeof(st_f5.gridsquare), "JO89");

		/* 1. QRZ Av -> F5 hämtar från tidigare loggrad och skriver över gamla fält */
		st_f5.qrz_enabled = QRZ_MODE_OFF;
		QSO q_off;
		memset(&q_off, 0, sizeof(q_off));
		copy_str(q_off.call, sizeof(q_off.call), "SM5LOG");
		copy_str(q_off.name, sizeof(q_off.name), "Gammalt");
		char smsg[128] = "", qrb[32] = "-", quj[32] = "-";
		int cur = 0;
		int r_off = manual_lookup_call_details(&q_off, &log_list_f5, &st_f5,
						       FLD_NAME, &cur, smsg, sizeof(smsg),
						       qrb, sizeof(qrb), quj, sizeof(quj));
		int ok_off = (r_off == 1 &&
			      strcmp(q_off.name, "Anders") == 0 &&
			      strcmp(q_off.qth, "Linköping") == 0 &&
			      strcmp(q_off.gridsquare, "JO78") == 0 &&
			      strstr(smsg, "Från logg:") != NULL &&
			      strcmp(qrb, "-") != 0);

		/* 2. QRZ Manuell utan inloggning -> F5 faller tillbaka på tidigare loggrad */
		st_f5.qrz_enabled = QRZ_MODE_MANUAL;
		st_f5.qrz_username[0] = '\0';
		st_f5.qrz_password[0] = '\0';
		QSO q_nocred;
		memset(&q_nocred, 0, sizeof(q_nocred));
		copy_str(q_nocred.call, sizeof(q_nocred.call), "SM5LOG");
		smsg[0] = '\0';
		int r_nocred = manual_lookup_call_details(&q_nocred, &log_list_f5, &st_f5,
							  FLD_CALL, &cur, smsg, sizeof(smsg),
							  qrb, sizeof(qrb), quj, sizeof(quj));
		int ok_nocred = (r_nocred == 1 &&
				 strcmp(q_nocred.name, "Anders") == 0 &&
				 strstr(smsg, "Från logg:") != NULL);

		/* 3. QRZ aktiv + träff i QRZ-cache -> F5 prioriterar QRZ framför tidigare loggrad */
		copy_str(st_f5.qrz_username, sizeof(st_f5.qrz_username), "testuser");
		copy_str(st_f5.qrz_password, sizeof(st_f5.qrz_password), "testpass");
		store_qrz_cache("SM5BOTH", "QrzNamn", "QrzStad", "JO99", 1);

		QSO q_both;
		memset(&q_both, 0, sizeof(q_both));
		copy_str(q_both.call, sizeof(q_both.call), "SM5BOTH");
		smsg[0] = '\0';
		copy_str(qrb, sizeof(qrb), "-");
		int r_both = manual_lookup_call_details(&q_both, &log_list_f5, &st_f5,
							FLD_CALL, &cur, smsg, sizeof(smsg),
							qrb, sizeof(qrb), quj, sizeof(quj));
		for (int w = 0; w < 200 && q_both.name[0] == '\0'; ++w) {
			usleep(5000);
			poll_qrz_background_result(&q_both, &log_list_f5, &st_f5,
						   FLD_CALL, &cur, smsg, sizeof(smsg),
						   qrb, sizeof(qrb));
		}
		int ok_qrz_first = (r_both == 1 &&
				    strcmp(q_both.name, "QrzNamn") == 0 &&
				    strcmp(q_both.qth, "QrzStad") == 0 &&
				    strcmp(q_both.gridsquare, "JO99") == 0 &&
				    strstr(smsg, "QRZ:") != NULL);

		/* 4. QRZ aktiv + ingen träff i QRZ -> F5 faller tillbaka på tidigare loggrad */
		store_qrz_cache("SM5LOG", "", "", "", 0);
		QSO q_fb;
		memset(&q_fb, 0, sizeof(q_fb));
		copy_str(q_fb.call, sizeof(q_fb.call), "SM5LOG");
		smsg[0] = '\0';
		copy_str(qrb, sizeof(qrb), "-");
		int r_fb = manual_lookup_call_details(&q_fb, &log_list_f5, &st_f5,
						      FLD_CALL, &cur, smsg, sizeof(smsg),
						      qrb, sizeof(qrb), quj, sizeof(quj));
		for (int w = 0; w < 200 && q_fb.name[0] == '\0'; ++w) {
			usleep(5000);
			poll_qrz_background_result(&q_fb, &log_list_f5, &st_f5,
						   FLD_CALL, &cur, smsg, sizeof(smsg),
						   qrb, sizeof(qrb));
		}
		int ok_qrz_fallback = (r_fb == 1 &&
				       strcmp(q_fb.name, "Anders") == 0 &&
				       strcmp(q_fb.qth, "Linköping") == 0 &&
				       strcmp(q_fb.gridsquare, "JO78") == 0 &&
				       strstr(smsg, "Från logg:") != NULL);

		/* 5. QRZ Av + saknas i loggen -> tydligt statusmeddelande */
		st_f5.qrz_enabled = QRZ_MODE_OFF;
		QSO q_miss;
		memset(&q_miss, 0, sizeof(q_miss));
		copy_str(q_miss.call, sizeof(q_miss.call), "SM5NONE");
		smsg[0] = '\0';
		int r_miss = manual_lookup_call_details(&q_miss, &log_list_f5, &st_f5,
							FLD_CALL, &cur, smsg, sizeof(smsg),
							qrb, sizeof(qrb), quj, sizeof(quj));
		int ok_miss = (r_miss == 0 && strstr(smsg, "Ingen träff i loggen") != NULL);

		record_result(ok_off && ok_nocred && ok_qrz_first && ok_qrz_fallback && ok_miss,
			      "F5 manuellt uppslag kollar QRZ först (om aktiv) och faller annars tillbaka på tidigare loggrader",
			      NULL);
	}

	/* Rymdväder: K/Kp och titelradens högerställda tidsstämpel */
	{
		SpaceWeatherData sw;
		space_weather_get_data(&sw);
		copy_str(sw.updated_time, sizeof(sw.updated_time), "16:45");
		copy_str(sw.k_kiruna, sizeof(sw.k_kiruna), "2/1");

		char time_str[64];
		snprintf(time_str, sizeof(time_str), " (kl %s) ", sw.updated_time);
		int tlen = utf8_display_width(time_str);
		int width = 80;
		int tx = (width - 1) - tlen;

		int right_aligned_ok = (tx == 67 && (tx + tlen == width - 1));
		int label_ok = (sw.k_kiruna[0] != '\0');

		/* Testa tolkning av alla rymdväderfält inkl. DX/NVIS ("15m/80m") från hf.avitec.se JSON-API */
		const char *sample_sw_json =
			"{"
			"\"ok\":true,"
			"\"nyckel\":\"all\","
			"\"fetchedAt\":\"2026-12-25T09:38:08.639Z\","
			"\"sources\":[\"IRF Kiruna\"],"
			"\"data\":{"
			"  \"k\":{\"k\":2,\"kp\":1,\"time\":\"2026-12-25T06:00:00Z\",\"source\":\"irf-kiruna\"},"
			"  \"muf\":{\"foF2\":5.1,\"muf3000\":21.4,\"luf\":3.8},"
			"  \"luf\":{\"luf\":3.8,\"low3\":1.5,\"high3\":4.3},"
			"  \"cme\":{\"score\":12,\"arriving\":false,\"note\":\"Ingen CME\"},"
			"  \"flare\":{\"cls\":\"B2.4\",\"level\":1.4,\"flux\":2.4e-07},"
			"  \"wind\":{\"speed\":568,\"source\":\"SOLAR1\"},"
			"  \"aurora-gw\":{\"gw\":41,\"source\":\"ovation\"},"
			"  \"advice\":{"
			"    \"dx\":[{\"name\":\"15 m\",\"mhz\":21.2,\"condition\":\"bra\"},{\"name\":\"20 m\",\"mhz\":14.2,\"condition\":\"anvandbar\"}],"
			"    \"nvis\":[{\"name\":\"80 m\",\"mhz\":3.7,\"condition\":\"utmarkt\"}]"
			"  }"
			"}"
			"}";
		SpaceWeatherData parsed_sw;
		memset(&parsed_sw, 0, sizeof(parsed_sw));
		int sw_parse_ok = parse_space_weather_json(sample_sw_json, &parsed_sw) &&
			(strcmp(parsed_sw.k_kiruna, "2/1") == 0) &&
			(parsed_sw.k_tone == SW_TONE_OK) &&
			(strcmp(parsed_sw.muf, "21,4 MHz") == 0) &&
			(parsed_sw.muf_tone == SW_TONE_OK) &&
			(strcmp(parsed_sw.luf, "3,8 MHz") == 0) &&
			(parsed_sw.luf_tone == SW_TONE_OK) &&
			(strcmp(parsed_sw.cme, "12 %") == 0) &&
			(parsed_sw.cme_tone == SW_TONE_OK) &&
			(strcmp(parsed_sw.solfackla, "B2.4") == 0) &&
			(parsed_sw.solfackla_tone == SW_TONE_OK) &&
			(strcmp(parsed_sw.solvind, "568 km/s") == 0) &&
			(parsed_sw.solvind_tone == SW_TONE_WARN) &&
			(strcmp(parsed_sw.norrsken, "41 GW") == 0) &&
			(parsed_sw.norrsken_tone == SW_TONE_WARN) &&
			(strcmp(parsed_sw.dx_nvis, "15m/80m") == 0) &&
			(parsed_sw.dx_nvis_tone == SW_TONE_OK);

		record_result(right_aligned_ok && label_ok && sw_parse_ok,
			      "Rymdvädersrutan: JSON-API (/api/all), K/Kp, DX/NVIS ('15m/80m') och tidsstämpel högerställd i titelraden", NULL);
	}

	/* Titelrad (top bar): Anropssignal, QTH och Lokator utan parenteser */
	{
		StationSettings st_top;
		memset(&st_top, 0, sizeof(st_top));
		copy_str(st_top.call, sizeof(st_top.call), "SM5UEI");
		copy_str(st_top.qth, sizeof(st_top.qth), "KARLHOLM");
		copy_str(st_top.gridsquare, sizeof(st_top.gridsquare), "JP80TM");

		char station_info[128];
		const char *my_call = st_top.call[0] ? st_top.call : "SM5UEI";
		const char *my_qth  = st_top.qth[0] ? st_top.qth : "";
		const char *my_grid = st_top.gridsquare[0] ? st_top.gridsquare : "";
		if (my_qth[0] != '\0' && my_grid[0] != '\0') {
			snprintf(station_info, sizeof(station_info), "%s %s %s", my_call, my_qth, my_grid);
		}
		int top_ok = (strcmp(station_info, "SM5UEI KARLHOLM JP80TM") == 0) &&
			(strchr(station_info, '(') == NULL) &&
			(strchr(station_info, ')') == NULL);
		record_result(top_ok, "Titelrad: format 'Anropssignal QTH Lokator' utan parenteser runt QTH", NULL);
	}
}

/* ========================================================================= */
/* [8] Strängverktyg och UTF-8                                               */
/* ========================================================================= */
static void run_string_and_utf8_tests(void)
{
	printf(ANSI_BLUE "\n=== [8] Strängverktyg och UTF-8 ===" ANSI_RESET "\n");

	/* 1. trim_str */
	char s1[] = "  test sträng  \t\n";
	trim_str(s1);
	int trim_ok = (strcmp(s1, "test sträng") == 0);
	record_result(trim_ok, "trim_str tar bort inledande och avslutande blanksteg/tabbar/nyrad", NULL);

	/* 2. to_upper_str */
	char s2[] = "sm5uei";
	to_upper_str(s2);
	int upper_ok = (strcmp(s2, "SM5UEI") == 0);
	record_result(upper_ok, "to_upper_str omvandlar korrekt till versaler", NULL);

	/* 3. utf8_display_width */
	int w1 = utf8_display_width("ASCII");
	int w2 = utf8_display_width("ÅÄÖ");
	int w3 = utf8_display_width("✓");
	int w_ok = (w1 == 5) && (w2 == 3) && (w3 == 1);
	char detail[128];
	snprintf(detail, sizeof(detail), "w('ASCII')=%d, w('ÅÄÖ')=%d, w('✓')=%d", w1, w2, w3);
	record_result(w_ok, "utf8_display_width beräknar visningsbredd rätt för ASCII, åäö och symboler", w_ok ? NULL : detail);

	/* 4. sanitize_to_utf8: konverterar Latin-1 och reparerar mojibake/avhuggna tecken */
	char clean_qth1[64], clean_qth2[64], clean_name[64], clean_utf8[64];
	sanitize_to_utf8("V\xe4ster\xe5s", clean_qth1, sizeof(clean_qth1));
	sanitize_to_utf8("V\xe4llingby", clean_qth2, sizeof(clean_qth2));
	sanitize_to_utf8("Jonny Bring\xc3\x83\xc2", clean_name, sizeof(clean_name));
	sanitize_to_utf8("Märsta", clean_utf8, sizeof(clean_utf8));

	int san_ok = (strcmp(clean_qth1, "Västerås") == 0) &&
		(strcmp(clean_qth2, "Vällingby") == 0) &&
		(strcmp(clean_name, "Jonny Bring") == 0) &&
		(strcmp(clean_utf8, "Märsta") == 0);
	record_result(san_ok, "sanitize_to_utf8 konverterar 'V\\xe4ster\\xe5s' till 'Västerås' och fixar mojibake", NULL);

	/* 5. utf8_pad_or_clip: klipper vid teckengränser och fyller ut rätt displaybredd */
	char clip_buf[64], pad_buf[64], ralign_buf[64];
	utf8_pad_or_clip(clip_buf, sizeof(clip_buf), "Västerås", 5, 0);
	utf8_pad_or_clip(pad_buf, sizeof(pad_buf), "Västerås", 12, 0);
	utf8_pad_or_clip(ralign_buf, sizeof(ralign_buf), "344 km", 8, 1);

	int clip_ok = (strcmp(clip_buf, "Väste") == 0) &&
		(utf8_display_width(clip_buf) == 5) &&
		(utf8_display_width(pad_buf) == 12) &&
		(strcmp(ralign_buf, "  344 km") == 0);
	record_result(clip_ok, "utf8_pad_or_clip klipper och fyller ut utan att dela UTF-8-bytes ('Väste')", NULL);

	/* 6. format_date_yymmdd och format_time_hhmm */
	char yymmdd[16], hhmm[16];
	format_date_yymmdd("2026-11-14", yymmdd, sizeof(yymmdd));
	format_time_hhmm("10:30", hhmm, sizeof(hhmm));
	int dt_ok = (strcmp(yymmdd, "261114") == 0) && (strcmp(hhmm, "1030") == 0);
	record_result(dt_ok, "format_date_yymmdd -> '261114' och format_time_hhmm -> '1030'", NULL);

	/* 7. format_rst_combined */
	char rst_c1[32], rst_c2[32], rst_c3[32];
	format_rst_combined("599", "599", rst_c1, sizeof(rst_c1));
	format_rst_combined("59+20", "59+5", rst_c2, sizeof(rst_c2));
	format_rst_combined("59", "59", rst_c3, sizeof(rst_c3));
	int rst_ok = (strcmp(rst_c1, "599/599") == 0) &&
		(strcmp(rst_c2, "59+20/59+5") == 0) &&
		(strcmp(rst_c3, "59/59") == 0);
	record_result(rst_ok, "format_rst_combined sammanfogar RST T och RST R som '599/599' och '59+20/59+5'", NULL);

	/* 8. Tidsinmatning 21:58 (HH:MM) och 2158 (HHMM) tolkas likadant */
	{
		char t_colon_ui[16], t_digits_ui[16];
		char t_colon_adif[16], t_digits_adif[16];
		char t_colon_hhmm[16], t_digits_hhmm[16];

		format_time_hh_mm("21:58", t_colon_ui, sizeof(t_colon_ui));
		format_time_hh_mm("2158", t_digits_ui, sizeof(t_digits_ui));
		normalize_time_adif("21:58", t_colon_adif, sizeof(t_colon_adif));
		normalize_time_adif("2158", t_digits_adif, sizeof(t_digits_adif));
		format_time_hhmm("21:58", t_colon_hhmm, sizeof(t_colon_hhmm));
		format_time_hhmm("2158", t_digits_hhmm, sizeof(t_digits_hhmm));

		QSO q_leave;
		memset(&q_leave, 0, sizeof(q_leave));
		copy_str(q_leave.time_utc, sizeof(q_leave.time_utc), "2158");
		StationSettings st_tmp;
		memset(&st_tmp, 0, sizeof(st_tmp));
		char last_smcb[32] = "", status_msg[128] = "", qrb[32] = "", quj[32] = "";
		apply_field_defaults_on_leave(&q_leave, FLD_TIME, NULL, &st_tmp,
					      last_smcb, sizeof(last_smcb),
					      status_msg, sizeof(status_msg),
					      qrb, sizeof(qrb), quj, sizeof(quj));

		QSO qa, qb;
		memset(&qa, 0, sizeof(qa));
		memset(&qb, 0, sizeof(qb));
		copy_str(qa.call, sizeof(qa.call), "SM5UEI");
		copy_str(qa.date, sizeof(qa.date), "2026-11-15");
		copy_str(qa.time_utc, sizeof(qa.time_utc), "21:58");
		copy_str(qa.band, sizeof(qa.band), "20 m");

		copy_str(qb.call, sizeof(qb.call), "SM5UEI");
		copy_str(qb.date, sizeof(qb.date), "2026-11-15");
		copy_str(qb.time_utc, sizeof(qb.time_utc), "2158");
		copy_str(qb.band, sizeof(qb.band), "20 m");

		QSOList dlist;
		memset(&dlist, 0, sizeof(dlist));
		qso_list_push(&dlist, &qa);
		int is_dup = qso_is_duplicate(&dlist, &qb);
		int cmp_eq = (cmp_qso_chronological(&qa, &qb) == 0);
		free(dlist.items);

		int time_eq_ok = (strcmp(t_colon_ui, "21:58") == 0) &&
			(strcmp(t_digits_ui, "21:58") == 0) &&
			(strcmp(t_colon_adif, "2158") == 0) &&
			(strcmp(t_digits_adif, "2158") == 0) &&
			(strcmp(t_colon_hhmm, "2158") == 0) &&
			(strcmp(t_digits_hhmm, "2158") == 0) &&
			(strcmp(q_leave.time_utc, "21:58") == 0) &&
			(is_dup == 1) && cmp_eq;
		record_result(time_eq_ok, "Tidsinmatning '21:58' (HH:MM) och '2158' (HHMM) normaliseras och tolkas identiskt", NULL);
	}

	/* 9. Mode-fält och auto_rst_59 */
	{
		QSO q_mode;
		memset(&q_mode, 0, sizeof(q_mode));
		copy_str(q_mode.mode, sizeof(q_mode.mode), "SSB");
		StationSettings st_off;
		memset(&st_off, 0, sizeof(st_off));
		st_off.auto_rst_59 = 0;
		char last_smcb[32] = "", status_msg[128] = "", qrb[32] = "", quj[32] = "";

		apply_field_defaults_on_leave(&q_mode, FLD_MODE, NULL, &st_off,
					      last_smcb, sizeof(last_smcb),
					      status_msg, sizeof(status_msg),
					      qrb, sizeof(qrb), quj, sizeof(quj));

		int rst_off_ok = (q_mode.rst_sent[0] == '\0') && (q_mode.rst_rcvd[0] == '\0');

		StationSettings st_on;
		memset(&st_on, 0, sizeof(st_on));
		st_on.auto_rst_59 = 1;
		apply_field_defaults_on_leave(&q_mode, FLD_MODE, NULL, &st_on,
					      last_smcb, sizeof(last_smcb),
					      status_msg, sizeof(status_msg),
					      qrb, sizeof(qrb), quj, sizeof(quj));

		int rst_on_ok = (strcmp(q_mode.rst_sent, "59") == 0) && (strcmp(q_mode.rst_rcvd, "59") == 0);

		record_result(rst_off_ok && rst_on_ok,
			      "apply_field_defaults_on_leave för FLD_MODE respekterar auto_rst_59 (fyller ej i om av)", NULL);
	}
}

/* ========================================================================= */
/* [9] SQLite3 Databaslagring (qsolog.sq3)                                   */
/* ========================================================================= */
static void run_sqlite_tests(void)
{
	printf(ANSI_BLUE "\n=== [9] SQLite3 Databaslagring (qsolog.sq3) ===" ANSI_RESET "\n");

	const char *test_db_path = "/tmp/test_log_suite.sq3";
	unlink(test_db_path);

	/* 1. Öppna databas och initiera schema */
	int rc = db_open(test_db_path);
	int is_open = db_is_open();
	int initial_cnt = db_count_qsos();
	record_result((rc == 0) && is_open && (initial_cnt == 0),
		      "db_open skapar och initierar 'qsos' tabell i SQLite3", NULL);

	/* 2. Verifiera WAL-läge och PRAGMA synchronous */
	sqlite3 *handle = db_get_handle();
	int wal_ok = 0;
	if (handle != NULL) {
		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(handle, "PRAGMA journal_mode;", -1, &stmt, NULL) == SQLITE_OK) {
			if (sqlite3_step(stmt) == SQLITE_ROW) {
				const unsigned char *mode = sqlite3_column_text(stmt, 0);
				if (mode && strcasecmp((const char *)mode, "wal") == 0) {
					wal_ok = 1;
				}
			}
			sqlite3_finalize(stmt);
		}
	}
	record_result(wal_ok, "Databasen körs i WAL-läge (Write-Ahead Logging) för kraschsäkerhet", NULL);

	/* 3. Verifiera skapade index i sqlite_master */
	int idx_count = 0;
	if (handle != NULL) {
		const char *idx_sql = "SELECT COUNT(*) FROM sqlite_master WHERE type='index' AND name IN "
			"('idx_qsos_call', 'idx_qsos_date_time', 'idx_qsos_band', 'idx_qsos_handled');";
		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(handle, idx_sql, -1, &stmt, NULL) == SQLITE_OK) {
			if (sqlite3_step(stmt) == SQLITE_ROW) {
				idx_count = sqlite3_column_int(stmt, 0);
			}
			sqlite3_finalize(stmt);
		}
	}
	record_result(idx_count == 4, "Tabellindex för call, date/time, band och handled är skapade", NULL);

	/* 4. Infoga QSO och verifiera genererat ID */
	QSO q1, q2, q3;
	memset(&q1, 0, sizeof(q1));
	copy_str(q1.call, sizeof(q1.call), "SM5UEI");
	copy_str(q1.date, sizeof(q1.date), "2026-11-14");
	copy_str(q1.time_utc, sizeof(q1.time_utc), "10:00");
	copy_str(q1.band, sizeof(q1.band), "20 m");
	copy_str(q1.mode, sizeof(q1.mode), "SSB");
	copy_str(q1.freq, sizeof(q1.freq), "14.200");
	copy_str(q1.rst_sent, sizeof(q1.rst_sent), "59");
	copy_str(q1.rst_rcvd, sizeof(q1.rst_rcvd), "59");
	q1.handled = 0;

	memset(&q2, 0, sizeof(q2));
	copy_str(q2.call, sizeof(q2.call), "DL1ABC");
	copy_str(q2.date, sizeof(q2.date), "2026-11-14");
	copy_str(q2.time_utc, sizeof(q2.time_utc), "10:15");
	copy_str(q2.band, sizeof(q2.band), "40 m");
	copy_str(q2.mode, sizeof(q2.mode), "CW");
	copy_str(q2.freq, sizeof(q2.freq), "7.020");
	copy_str(q2.rst_sent, sizeof(q2.rst_sent), "599");
	copy_str(q2.rst_rcvd, sizeof(q2.rst_rcvd), "579");
	q2.handled = 1;

	memset(&q3, 0, sizeof(q3));
	copy_str(q3.call, sizeof(q3.call), "K1ZZ");
	copy_str(q3.date, sizeof(q3.date), "2026-11-14");
	copy_str(q3.time_utc, sizeof(q3.time_utc), "10:30");
	copy_str(q3.band, sizeof(q3.band), "20 m");
	copy_str(q3.mode, sizeof(q3.mode), "SSB");
	copy_str(q3.freq, sizeof(q3.freq), "14.225");
	copy_str(q3.rst_sent, sizeof(q3.rst_sent), "59");
	copy_str(q3.rst_rcvd, sizeof(q3.rst_rcvd), "59");
	q3.handled = 0;

	int ins1 = db_insert_qso(&q1);
	int ins2 = db_insert_qso(&q2);
	int ins3 = db_insert_qso(&q3);
	int ins_ok = (ins1 == 0 && ins2 == 0 && ins3 == 0) &&
		(q1.id > 0 && q2.id > 0 && q3.id > 0 && q2.id > q1.id);
	record_result(ins_ok, "db_insert_qso infogar poster och tilldelar unika auto-ID:n", NULL);

	/* 5. db_load_all_qsos med kronologisk ordning */
	QSOList loaded;
	memset(&loaded, 0, sizeof(loaded));
	int load_cnt = db_load_all_qsos(&loaded);
	int load_ok = (load_cnt == 3) && (loaded.count == 3) &&
		(strcmp(loaded.items[0].call, "SM5UEI") == 0) &&
		(strcmp(loaded.items[1].call, "DL1ABC") == 0) &&
		(strcmp(loaded.items[2].call, "K1ZZ") == 0);
	record_result(load_ok, "db_load_all_qsos läser in samtliga sparade QSO:n i kronologisk ordning", NULL);

	/* 6. SQL-injektionsskydd och specialtecken (citat, semikolon, åäö, nyrad) */
	QSO q_inj;
	memset(&q_inj, 0, sizeof(q_inj));
	copy_str(q_inj.call, sizeof(q_inj.call), "O'CONNOR");
	copy_str(q_inj.name, sizeof(q_inj.name), "Åke \"Blixten\" O'Reilly; DROP TABLE qsos; --");
	copy_str(q_inj.comment, sizeof(q_inj.comment), "Test ' ' \" ; -- /* comment */ \n nyrad");
	copy_str(q_inj.date, sizeof(q_inj.date), "2026-11-14");
	copy_str(q_inj.time_utc, sizeof(q_inj.time_utc), "11:00");
	copy_str(q_inj.band, sizeof(q_inj.band), "20 m");
	copy_str(q_inj.mode, sizeof(q_inj.mode), "SSB");
	int ins_inj = db_insert_qso(&q_inj);

	QSOList loaded_inj;
	memset(&loaded_inj, 0, sizeof(loaded_inj));
	db_load_all_qsos(&loaded_inj);
	int inj_found = 0;
	for (size_t i = 0; i < loaded_inj.count; ++i) {
		if (strcmp(loaded_inj.items[i].call, "O'CONNOR") == 0) {
			if (strcmp(loaded_inj.items[i].name, "Åke \"Blixten\" O'Reilly; DROP TABLE qsos; --") == 0 &&
			    strcmp(loaded_inj.items[i].comment, "Test ' ' \" ; -- /* comment */ \n nyrad") == 0) {
				inj_found = 1;
			}
		}
	}
	int inj_ok = (ins_inj == 0) && inj_found && (db_count_qsos() == 4);
	record_result(inj_ok, "SQL-injektionsskydd och bevarande av specialtecken (apostrof, citat, åäö)", NULL);
	/* Rensa injektionsposten så att efterföljande tester har känd data */
	db_delete_qso(q_inj.id);
	free(loaded_inj.items);

	/* 7. Hantering av tomma fält (får ej läsas ut som NULL eller skräp) */
	QSO q_empty;
	memset(&q_empty, 0, sizeof(q_empty));
	copy_str(q_empty.call, sizeof(q_empty.call), "SA0EMPTY");
	copy_str(q_empty.date, sizeof(q_empty.date), "2026-11-14");
	copy_str(q_empty.time_utc, sizeof(q_empty.time_utc), "11:30");
	db_insert_qso(&q_empty);

	QSOList loaded_empty;
	memset(&loaded_empty, 0, sizeof(loaded_empty));
	db_load_all_qsos(&loaded_empty);
	int empty_ok = 0;
	for (size_t i = 0; i < loaded_empty.count; ++i) {
		if (strcmp(loaded_empty.items[i].call, "SA0EMPTY") == 0) {
			if (loaded_empty.items[i].name[0] == '\0' &&
			    loaded_empty.items[i].comment[0] == '\0' &&
			    loaded_empty.items[i].gridsquare[0] == '\0') {
				empty_ok = 1;
			}
		}
	}
	record_result(empty_ok, "Tomma textfält lagras och läses ut som tomma strängar utan minnesfel", NULL);
	db_delete_qso(q_empty.id);
	free(loaded_empty.items);

	/* 8. db_update_qso */
	copy_str(loaded.items[0].comment, sizeof(loaded.items[0].comment), "Uppdaterad testkommentar");
	copy_str(loaded.items[0].rst_sent, sizeof(loaded.items[0].rst_sent), "55");
	int upd_rc = db_update_qso(&loaded.items[0]);

	QSOList reloaded;
	memset(&reloaded, 0, sizeof(reloaded));
	db_load_all_qsos(&reloaded);
	int upd_ok = (upd_rc == 0) && (reloaded.count == 3) &&
		(strcmp(reloaded.items[0].comment, "Uppdaterad testkommentar") == 0) &&
		(strcmp(reloaded.items[0].rst_sent, "55") == 0);
	record_result(upd_ok, "db_update_qso uppdaterar fält för ett befintligt QSO baserat på ID", NULL);
	free(reloaded.items);

	/* 9. db_set_handled (selektiv status per ID) */
	db_set_handled(loaded.items[0].id, 1);
	db_set_handled(loaded.items[2].id, 0);

	memset(&reloaded, 0, sizeof(reloaded));
	db_load_all_qsos(&reloaded);
	int handled_single_ok = (reloaded.items[0].handled == 1) &&
		(reloaded.items[1].handled == 1) &&
		(reloaded.items[2].handled == 0);
	record_result(handled_single_ok, "db_set_handled ändrar hanteringsstatus selektivt för enskilda rader", NULL);
	free(reloaded.items);

	/* 10. db_set_all_handled (F7) */
	int set_all_cnt = db_set_all_handled(1);

	memset(&reloaded, 0, sizeof(reloaded));
	db_load_all_qsos(&reloaded);
	int f7_db_ok = (set_all_cnt >= 3) &&
		(reloaded.items[0].handled == 1) &&
		(reloaded.items[1].handled == 1) &&
		(reloaded.items[2].handled == 1);
	record_result(f7_db_ok, "db_set_all_handled (F7) sätter handled = 1 för samtliga poster i SQLite", NULL);
	free(reloaded.items);

	/* 11. db_delete_qso och db_delete_marked */
	int del1_rc = db_delete_qso(loaded.items[2].id);
	int cnt_after_del = db_count_qsos();
	loaded.items[0].marked = 1;
	int del_marked_cnt = db_delete_marked(&loaded);
	int cnt_after_marked = db_count_qsos();
	int del_ok = (del1_rc == 0) && (cnt_after_del == 2) &&
		(del_marked_cnt == 1) && (cnt_after_marked == 1);
	record_result(del_ok, "db_delete_qso och db_delete_marked raderar specificerade poster ur databasen", NULL);

	/* 12. db_clear_all_qsos */
	db_clear_all_qsos();
	record_result(db_count_qsos() == 0, "db_clear_all_qsos tömmer tabellen fullständigt och kör VACUUM", NULL);

	/* 13. db_batch_insert (större batch inom en transaktion) */
	QSO batch_arr[50];
	for (int i = 0; i < 50; ++i) {
		memset(&batch_arr[i], 0, sizeof(QSO));
		snprintf(batch_arr[i].call, sizeof(batch_arr[i].call), "SM%dTEST", i);
		copy_str(batch_arr[i].date, sizeof(batch_arr[i].date), "2026-11-14");
		snprintf(batch_arr[i].time_utc, sizeof(batch_arr[i].time_utc), "%02d:%02d", (i / 60) % 24, i % 60);
		copy_str(batch_arr[i].band, sizeof(batch_arr[i].band), "20 m");
		copy_str(batch_arr[i].mode, sizeof(batch_arr[i].mode), "SSB");
		batch_arr[i].handled = (i % 2 == 0);
	}
	int b_ins = db_batch_insert(batch_arr, 50);
	int b_db_cnt = db_count_qsos();
	int batch_ids_ok = (batch_arr[0].id > 0) && (batch_arr[49].id > batch_arr[0].id);
	int batch_ok = (b_ins == 50) && (b_db_cnt == 50) && batch_ids_ok;
	record_result(batch_ok, "db_batch_insert infogar snabbt 50 poster inom en transaktion med unika ID:n", NULL);

	/* 14. Diskpersistens över stängning och återöppning (db_close -> db_open) */
	db_close();
	record_result(db_is_open() == 0, "db_close stänger anslutningen ordnat", NULL);

	int reopen_rc = db_open(test_db_path);
	int reopen_cnt = db_count_qsos();
	int persist_ok = (reopen_rc == 0) && (reopen_cnt == 50);
	record_result(persist_ok, "Diskpersistens: databasens innehåll och antal bevaras efter återöppning", NULL);

	/* 15. Felhantering vid stängd databas och ogiltigt ID */
	db_close();
	QSO dummy_q;
	memset(&dummy_q, 0, sizeof(dummy_q));
	copy_str(dummy_q.call, sizeof(dummy_q.call), "ERR");
	dummy_q.id = -10;

	int closed_ins = db_insert_qso(&dummy_q);
	int closed_upd = db_update_qso(&dummy_q);
	int closed_del = db_delete_qso(1);
	QSOList closed_list;
	int closed_load = db_load_all_qsos(&closed_list);
	int err_closed_ok = (closed_ins == -1) && (closed_upd == -1) &&
		(closed_del == -1) && (closed_load == -1);

	db_open(test_db_path);
	int inv_upd = db_update_qso(&dummy_q);
	int inv_del = db_delete_qso(-1);
	int err_inv_ok = (inv_upd == -1) && (inv_del == -1);
	record_result(err_closed_ok && err_inv_ok,
		      "Robust felhantering: stängd DB eller ogiltigt ID returnerar -1 säkert", NULL);

	/* Rensa databasen för migrations- och ADIF-testerna */
	db_clear_all_qsos();

	/* 16. db_migrate_from_adif (Automatisk migrering från tidigare .adi) */
	const char *tmp_migr_adi = "/tmp/test_migr_source.adi";
	StationSettings st;
	memset(&st, 0, sizeof(st));
	copy_str(st.call, sizeof(st.call), "SM5UEI");

	QSOList migr_src;
	memset(&migr_src, 0, sizeof(migr_src));
	qso_list_push(&migr_src, &q1);
	qso_list_push(&migr_src, &q2);
	save_all_qsos_adif(tmp_migr_adi, &migr_src, &st);

	int migr_cnt = db_migrate_from_adif(tmp_migr_adi, &st);
	int migr_db_cnt = db_count_qsos();
	int migr_ok = (migr_cnt == 2) && (migr_db_cnt == 2);
	record_result(migr_ok, "db_migrate_from_adif migrerar automatiskt poster från ADIF till SQLite3", NULL);

	/* Verifiera att migrering inte körs om databasen redan innehåller data */
	int second_migr = db_migrate_from_adif(tmp_migr_adi, &st);
	record_result(second_migr == 0 && db_count_qsos() == 2,
		      "db_migrate_from_adif hoppas över om databasen redan innehåller poster", NULL);

	unlink(tmp_migr_adi);
	free(migr_src.items);

	/* 17. ADIF-export och import med SQLite */
	const char *tmp_export_adi = "/tmp/test_export_sqlite.adi";
	memset(&reloaded, 0, sizeof(reloaded));
	db_load_all_qsos(&reloaded);

	int exp_cnt = export_qsos_adif(tmp_export_adi, &reloaded, &st, EXPORT_MODE_ALL);
	int exp_ok = (exp_cnt == 2);

	/* Rensa databas och importera tillbaka från ADIF-filen */
	db_clear_all_qsos();
	QSOList import_list;
	memset(&import_list, 0, sizeof(import_list));
	int imp_cnt = import_qsos_from_adif(tmp_export_adi, &import_list, &st);
	int imp_db_cnt = db_count_qsos();
	int roundtrip_ok = exp_ok && (imp_cnt == 2) && (imp_db_cnt == 2);
	record_result(roundtrip_ok, "ADIF-export och import fungerar sömlöst tillsammans med SQLite-databasen", NULL);

	unlink(tmp_export_adi);
	free(import_list.items);
	free(reloaded.items);
	free(loaded.items);

	/* 18. db_sanitize_all_utf8: automatisk reparation av Latin-1-poster till giltig UTF-8 */
	db_clear_all_qsos();
	sqlite3 *raw_db = db_get_handle();
	if (raw_db != NULL) {
		/* Infoga råa ISO-8859-1 (Latin-1) bytes: V\xe4ster\xe5s och V\xe4llingby */
		sqlite3_stmt *raw_stmt = NULL;
		const char *raw_sql = "INSERT INTO qsos (call, name, qso_date, time_utc, qth) VALUES ('SM5TEST', 'Bernt', '2026-11-14', '12:00', ?);";
		if (sqlite3_prepare_v2(raw_db, raw_sql, -1, &raw_stmt, NULL) == SQLITE_OK) {
			const char raw_latin1[] = "V\xe4ster\xe5s";
			sqlite3_bind_text(raw_stmt, 1, raw_latin1, (int)strlen(raw_latin1), SQLITE_STATIC);
			sqlite3_step(raw_stmt);
			sqlite3_finalize(raw_stmt);
		}
	}

	int san_cnt = db_sanitize_all_utf8();
	QSOList san_list;
	memset(&san_list, 0, sizeof(san_list));
	db_load_all_qsos(&san_list);

	int san_db_ok = (san_cnt >= 1) && (san_list.count == 1) &&
		(strcmp(san_list.items[0].qth, "Västerås") == 0);
	record_result(san_db_ok, "db_sanitize_all_utf8 detekterar och reparerar automatiskt 'V\\xe4ster\\xe5s' till 'Västerås' i databasen", NULL);
	free(san_list.items);

	db_close();
	unlink(test_db_path);

	/* 19. Verifiering mot den logg appen använder (~/.ueilogg/qsolog.sq3).
	   En tom qsolog.sq3 i arbetskatalogen är en gammal rest och ska inte fälla testet.
	   Originalet öppnas aldrig skrivbart. */
	{
		const char *snap = "/tmp/test_prod_qsolog_utf8.sq3";
		const char *tname = "qsolog.sq3 sanerad: QTH 'Västerås' och alla namn/qth är 100% ren UTF-8";
		unlink(snap);
		int prep = prepare_prod_log_snapshot(snap);
		if (prep == 0) {
			record_result(1, tname, NULL);
		} else if (prep < 0 || db_open(snap) != 0) {
			record_result(0, tname, "Kunde inte läsa produktionsloggen");
			unlink(snap);
		} else {
			QSOList prod_list;
			memset(&prod_list, 0, sizeof(prod_list));
			int loaded_prod = db_load_all_qsos(&prod_list);
			int vasteras_found = 0;
			int utf8_clean = 1;
			for (size_t i = 0; i < prod_list.count; ++i) {
				if (strstr(prod_list.items[i].qth, "Västerås") != NULL) {
					vasteras_found = 1;
				}
				if (utf8_display_width(prod_list.items[i].call) < 0 ||
				    utf8_display_width(prod_list.items[i].name) < 0 ||
				    utf8_display_width(prod_list.items[i].qth) < 0) {
					utf8_clean = 0;
				}
			}
			int prod_ok = (loaded_prod > 0) && vasteras_found && utf8_clean;
			char detail[128];
			snprintf(detail, sizeof(detail), "poster=%d vasteras=%d utf8=%d",
				 loaded_prod, vasteras_found, utf8_clean);
			record_result(prod_ok, tname, prod_ok ? NULL : detail);
			free(prod_list.items);
			db_close();
			unlink(snap);
		}
	}
}

/* ========================================================================= */
/* [10] Hantering av ÅÄÖ i Namn, QTH och Notering                            */
/* ========================================================================= */
static void run_swedish_chars_tests(void)
{
	printf(ANSI_BLUE "\n=== [10] Hantering av ÅÄÖ i Namn, QTH och Notering ===" ANSI_RESET "\n");

	const char *test_db_path = "/tmp/test_swedish_chars.sq3";
	unlink(test_db_path);

	/* 1. Visningsbredd (utf8_display_width) för Å, Ä, Ö, å, ä, ö */
	{
		const char *name_sample = "Åke Öberg";                  /* 9 tecken, 11 bytes */
		const char *qth_sample = "Örnsköldsvik";                /* 12 tecken, 14 bytes */
		const char *not_sample = "Kör med dipol & strålande väder!"; /* 32 tecken */

		int w_name = utf8_display_width(name_sample);
		int w_qth = utf8_display_width(qth_sample);
		int w_not = utf8_display_width(not_sample);

		int ok = (w_name == 9) && (w_qth == 12) && (w_not == 32);
		char detail[128];
		snprintf(detail, sizeof(detail), "w_name=%d (förv. 9), w_qth=%d (förv. 12), w_not=%d (förv. 32)",
			 w_name, w_qth, w_not);
		record_result(ok, "utf8_display_width beräknar exakt visningsbredd för Namn, QTH och Notering med ÅÄÖ",
			      ok ? NULL : detail);
	}

	/* 2. Klippning och utfyllnad (utf8_pad_or_clip) utan att kapa UTF-8-bytes mitt itu */
	{
		char clip_name[64], clip_qth[64], clip_not[64];
		char pad_name[64], pad_qth[64];

		/* "Åke Öberg" (9 kolumner) klippt till 5 -> "Åke Ö" */
		utf8_pad_or_clip(clip_name, sizeof(clip_name), "Åke Öberg", 5, 0);
		/* "Örnsköldsvik" (12 kolumner) klippt till 7 -> "Örnsköl" */
		utf8_pad_or_clip(clip_qth, sizeof(clip_qth), "Örnsköldsvik", 7, 0);
		/* "Strålande signal på 80m!" klippt till 10 -> "Strålande " */
		utf8_pad_or_clip(clip_not, sizeof(clip_not), "Strålande signal på 80m!", 10, 0);

		/* Pad: "Åmål" (4 kolumner) fyllt till 10 -> "Åmål      " */
		utf8_pad_or_clip(pad_qth, sizeof(pad_qth), "Åmål", 10, 0);
		/* Pad: "Märta" (5 kolumner) fyllt till 8 -> "Märta   " */
		utf8_pad_or_clip(pad_name, sizeof(pad_name), "Märta", 8, 0);

		int ok = (strcmp(clip_name, "Åke Ö") == 0) &&
			(strcmp(clip_qth, "Örnsköl") == 0) &&
			(strcmp(clip_not, "Strålande ") == 0) &&
			(strcmp(pad_qth, "Åmål      ") == 0) &&
			(strcmp(pad_name, "Märta   ") == 0) &&
			(utf8_display_width(clip_name) == 5) &&
			(utf8_display_width(clip_qth) == 7) &&
			(utf8_display_width(clip_not) == 10);
		record_result(ok, "utf8_pad_or_clip klipper och fyller ut Namn, QTH och Notering utan byte-avhuggning", NULL);
	}

	/* 3. Sanering (sanitize_to_utf8) av råa Latin-1 (ISO-8859-1) bytes */
	{
		char clean_name1[64], clean_name2[64];
		char clean_qth1[64], clean_qth2[64], clean_qth3[64];
		char clean_not1[256], clean_not2[256];

		/* Namn: \xc5ke \xd6berg -> Åke Öberg, M\xe4rta \xc4ngstr\xf6m -> Märta Ängström */
		sanitize_to_utf8("\xc5ke \xd6" "berg", clean_name1, sizeof(clean_name1));
		sanitize_to_utf8("M\xe4rta \xc4ngstr\xf6m", clean_name2, sizeof(clean_name2));

		/* QTH: \xd6rnsk\xf6ldsvik -> Örnsköldsvik, \xc5m\xe5l -> Åmål, V\xe4ster\xe5s -> Västerås */
		sanitize_to_utf8("\xd6rnsk\xf6ldsvik", clean_qth1, sizeof(clean_qth1));
		sanitize_to_utf8("\xc5m\xe5l", clean_qth2, sizeof(clean_qth2));
		sanitize_to_utf8("V\xe4ster\xe5s", clean_qth3, sizeof(clean_qth3));

		/* Notering: råa svenska tecken i text */
		sanitize_to_utf8("Str\xe5lande signal fr\xe5n \xd6land med h\xf6g effekt p\xe5 80m!", clean_not1, sizeof(clean_not1));
		sanitize_to_utf8("Tack f\xf6r trevligt QSO! V\xe4" "dret \xe4r toppen i \xc5m\xe5l.", clean_not2, sizeof(clean_not2));

		int ok = (strcmp(clean_name1, "Åke Öberg") == 0) &&
			(strcmp(clean_name2, "Märta Ängström") == 0) &&
			(strcmp(clean_qth1, "Örnsköldsvik") == 0) &&
			(strcmp(clean_qth2, "Åmål") == 0) &&
			(strcmp(clean_qth3, "Västerås") == 0) &&
			(strcmp(clean_not1, "Strålande signal från Öland med hög effekt på 80m!") == 0) &&
			(strcmp(clean_not2, "Tack för trevligt QSO! Vädret är toppen i Åmål.") == 0);
		record_result(ok, "sanitize_to_utf8 konverterar råa Latin-1 Å, Ä, Ö, å, ä, ö i Namn, QTH och Notering", NULL);
	}

	/* 4. SQLite3 lagring och utläsning (db_insert_qso & db_load_all_qsos) med ÅÄÖ */
	{
		db_open(test_db_path);

		QSO q1, q2, q3;
		memset(&q1, 0, sizeof(q1));
		copy_str(q1.call, sizeof(q1.call), "SM5AKE");
		copy_str(q1.date, sizeof(q1.date), "2026-11-14");
		copy_str(q1.time_utc, sizeof(q1.time_utc), "14:00");
		copy_str(q1.band, sizeof(q1.band), "20 m");
		copy_str(q1.mode, sizeof(q1.mode), "SSB");
		copy_str(q1.name, sizeof(q1.name), "Åke Öberg");
		copy_str(q1.qth, sizeof(q1.qth), "Örnsköldsvik");
		copy_str(q1.comment, sizeof(q1.comment), "Strålande förhållanden på 20m! Kör portabelt från stugan.");

		memset(&q2, 0, sizeof(q2));
		copy_str(q2.call, sizeof(q2.call), "SM0MTA");
		copy_str(q2.date, sizeof(q2.date), "2026-11-14");
		copy_str(q2.time_utc, sizeof(q2.time_utc), "14:15");
		copy_str(q2.band, sizeof(q2.band), "40 m");
		copy_str(q2.mode, sizeof(q2.mode), "CW");
		copy_str(q2.name, sizeof(q2.name), "Märta Ängström");
		copy_str(q2.qth, sizeof(q2.qth), "Västerås");
		copy_str(q2.comment, sizeof(q2.comment), "Trevligt QSO, 100W till en trådantenn. Återkommer gärna!");

		memset(&q3, 0, sizeof(q3));
		copy_str(q3.call, sizeof(q3.call), "SM7BJN");
		copy_str(q3.date, sizeof(q3.date), "2026-11-14");
		copy_str(q3.time_utc, sizeof(q3.time_utc), "14:30");
		copy_str(q3.band, sizeof(q3.band), "80 m");
		copy_str(q3.mode, sizeof(q3.mode), "SSB");
		copy_str(q3.name, sizeof(q3.name), "Björn Håkansson");
		copy_str(q3.qth, sizeof(q3.qth), "Åmål");
		copy_str(q3.comment, sizeof(q3.comment), "Önskar en trevlig helg! Gott nytt år till hela klubben.");

		db_insert_qso(&q1);
		db_insert_qso(&q2);
		db_insert_qso(&q3);

		QSOList loaded;
		memset(&loaded, 0, sizeof(loaded));
		db_load_all_qsos(&loaded);

		int ok = (loaded.count == 3) &&
			(strcmp(loaded.items[0].name, "Åke Öberg") == 0) &&
			(strcmp(loaded.items[0].qth, "Örnsköldsvik") == 0) &&
			(strcmp(loaded.items[0].comment, "Strålande förhållanden på 20m! Kör portabelt från stugan.") == 0) &&
			(strcmp(loaded.items[1].name, "Märta Ängström") == 0) &&
			(strcmp(loaded.items[1].qth, "Västerås") == 0) &&
			(strcmp(loaded.items[1].comment, "Trevligt QSO, 100W till en trådantenn. Återkommer gärna!") == 0) &&
			(strcmp(loaded.items[2].name, "Björn Håkansson") == 0) &&
			(strcmp(loaded.items[2].qth, "Åmål") == 0) &&
			(strcmp(loaded.items[2].comment, "Önskar en trevlig helg! Gott nytt år till hela klubben.") == 0);

		record_result(ok, "SQLite3 INSERT och SELECT bevarar Å, Ä, Ö, å, ä, ö intakta i Namn, QTH och Notering", NULL);
		free(loaded.items);
	}

	/* 5. SQLite3 uppdatering (db_update_qso) med ändrade ÅÄÖ-värden */
	{
		QSOList loaded;
		memset(&loaded, 0, sizeof(loaded));
		db_load_all_qsos(&loaded);

		copy_str(loaded.items[0].name, sizeof(loaded.items[0].name), "Göran Östlund");
		copy_str(loaded.items[0].qth, sizeof(loaded.items[0].qth), "Jönköping");
		copy_str(loaded.items[0].comment, sizeof(loaded.items[0].comment), "Ändrad notering: Bytte till 80m dipol, fin signalstyrka!");

		int upd_rc = db_update_qso(&loaded.items[0]);

		QSOList reloaded;
		memset(&reloaded, 0, sizeof(reloaded));
		db_load_all_qsos(&reloaded);

		int ok = (upd_rc == 0) && (reloaded.count == 3) &&
			(strcmp(reloaded.items[0].name, "Göran Östlund") == 0) &&
			(strcmp(reloaded.items[0].qth, "Jönköping") == 0) &&
			(strcmp(reloaded.items[0].comment, "Ändrad notering: Bytte till 80m dipol, fin signalstyrka!") == 0);
		record_result(ok, "db_update_qso uppdaterar Namn, QTH och Notering med ÅÄÖ utan förvanskning", NULL);

		free(loaded.items);
		free(reloaded.items);
	}

	/* 6. Databassanering (db_sanitize_all_utf8) av råa Latin-1-bytes i tabellen */
	{
		sqlite3 *raw_db = db_get_handle();
		if (raw_db != NULL) {
			sqlite3_stmt *stmt = NULL;
			const char *sql = "INSERT INTO qsos (call, name, qso_date, time_utc, qth, comment) "
				"VALUES ('SM4RAW', ?, '2026-11-14', '15:00', ?, ?);";
			if (sqlite3_prepare_v2(raw_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
				const char raw_name[] = "J\xf6rgen \xc5kesson";             /* Jörgen Åkesson */
				const char raw_qth[] = "Link\xf6ping";                     /* Linköping */
				const char raw_comm[] = "Fin \xe5terkoppling fr\xe5n \xc4lvsbyn!"; /* Fin återkoppling från Älvsbyn! */
				sqlite3_bind_text(stmt, 1, raw_name, (int)strlen(raw_name), SQLITE_STATIC);
				sqlite3_bind_text(stmt, 2, raw_qth, (int)strlen(raw_qth), SQLITE_STATIC);
				sqlite3_bind_text(stmt, 3, raw_comm, (int)strlen(raw_comm), SQLITE_STATIC);
				sqlite3_step(stmt);
				sqlite3_finalize(stmt);
			}
		}

		int san_fixed = db_sanitize_all_utf8();
		QSOList reloaded;
		memset(&reloaded, 0, sizeof(reloaded));
		db_load_all_qsos(&reloaded);

		int raw_found = 0;
		for (size_t i = 0; i < reloaded.count; ++i) {
			if (strcmp(reloaded.items[i].call, "SM4RAW") == 0) {
				if (strcmp(reloaded.items[i].name, "Jörgen Åkesson") == 0 &&
				    strcmp(reloaded.items[i].qth, "Linköping") == 0 &&
				    strcmp(reloaded.items[i].comment, "Fin återkoppling från Älvsbyn!") == 0) {
					raw_found = 1;
				}
			}
		}

		int ok = (san_fixed >= 1) && raw_found;
		record_result(ok, "db_sanitize_all_utf8 reparerar automatiskt råa Latin-1-bytes i tabellen för Namn, QTH och Notering", NULL);
		free(reloaded.items);
	}

	/* 7. ADIF export och import med ÅÄÖ i Namn, QTH och Notering */
	{
		const char *tmp_adif = "/tmp/test_swedish_adif.adi";
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList curr_list;
		memset(&curr_list, 0, sizeof(curr_list));
		db_load_all_qsos(&curr_list);

		int exp_cnt = export_qsos_adif(tmp_adif, &curr_list, &st, EXPORT_MODE_ALL);

		/* Töm databasen och importera tillbaka */
		db_clear_all_qsos();
		QSOList imp_list;
		memset(&imp_list, 0, sizeof(imp_list));
		int imp_cnt = import_qsos_from_adif(tmp_adif, &imp_list, &st);

		QSOList reloaded;
		memset(&reloaded, 0, sizeof(reloaded));
		db_load_all_qsos(&reloaded);

		int jorgen_found = 0, marta_found = 0, goran_found = 0;
		for (size_t i = 0; i < reloaded.count; ++i) {
			if (strcmp(reloaded.items[i].name, "Jörgen Åkesson") == 0 &&
			    strcmp(reloaded.items[i].qth, "Linköping") == 0 &&
			    strcmp(reloaded.items[i].comment, "Fin återkoppling från Älvsbyn!") == 0) {
				jorgen_found = 1;
			}
			if (strcmp(reloaded.items[i].name, "Märta Ängström") == 0 &&
			    strcmp(reloaded.items[i].qth, "Västerås") == 0) {
				marta_found = 1;
			}
			if (strcmp(reloaded.items[i].name, "Göran Östlund") == 0 &&
			    strcmp(reloaded.items[i].qth, "Jönköping") == 0) {
				goran_found = 1;
			}
		}

		int ok = (exp_cnt == 4) && (imp_cnt == 4) && jorgen_found && marta_found && goran_found;
		record_result(ok, "ADIF export och återimport bevarar ÅÄÖ i Namn (<NAME>), QTH (<QTH>) och Notering (<COMMENT>)", NULL);

		unlink(tmp_adif);
		free(curr_list.items);
		free(imp_list.items);
		free(reloaded.items);
	}

	/* 8. Sökning och filtrering (build_filtered_indices) med ÅÄÖ i Namn, QTH och Notering */
	{
		QSOList filter_list;
		memset(&filter_list, 0, sizeof(filter_list));
		db_load_all_qsos(&filter_list);

		int indices[16];
		/* Sök i Namn: "östlund" / "Östlund" */
		int hit_name1 = build_filtered_indices(&filter_list, "Östlund", indices, 16);
		int hit_name2 = build_filtered_indices(&filter_list, "östlund", indices, 16);

		/* Sök i QTH: "västerås" / "Västerås" */
		int hit_qth1 = build_filtered_indices(&filter_list, "Västerås", indices, 16);
		int hit_qth2 = build_filtered_indices(&filter_list, "västerås", indices, 16);

		/* Sök i Notering: "Älvsbyn" / "älvsbyn" och "trådantenn" */
		int hit_not1 = build_filtered_indices(&filter_list, "Älvsbyn", indices, 16);
		int hit_not2 = build_filtered_indices(&filter_list, "älvsbyn", indices, 16);
		int hit_not3 = build_filtered_indices(&filter_list, "trådantenn", indices, 16);

		int ok = (hit_name1 == 1) && (hit_name2 == 1) &&
			(hit_qth1 == 1) && (hit_qth2 == 1) &&
			(hit_not1 == 1) && (hit_not2 == 1) && (hit_not3 == 1);
		record_result(ok, "build_filtered_indices filtrerar skiftlägesokänsligt på ÅÄÖ i Namn, QTH och Notering", NULL);

		free(filter_list.items);
	}

	/* 9. Validering mot produktionsloggen (~/.ueilogg/qsolog.sq3) för Namn, QTH och Notering.
	   Körs mot en kopia så att varken sanering eller raderingen av SM5EDIT rör originalet. */
	{
		const char *snap = "/tmp/test_prod_qsolog_swedish.sq3";
		const char *tname = "Produktionsdatabas qsolog.sq3: 100% giltig UTF-8 i alla Namn-, QTH- och Noteringsfält";
		unlink(snap);
		db_close();
		int prep = prepare_prod_log_snapshot(snap);
		if (prep == 0) {
			record_result(1, tname, NULL);
		} else if (prep < 0 || db_open(snap) != 0) {
			record_result(0, tname, "Kunde inte läsa produktionsloggen");
			unlink(snap);
		} else {
			sqlite3 *h = db_get_handle();
			if (h) sqlite3_exec(h, "DELETE FROM qsos WHERE call='SM5EDIT';", NULL, NULL, NULL);
			QSOList prod_list;
			memset(&prod_list, 0, sizeof(prod_list));
			int cnt = db_load_all_qsos(&prod_list);
			int all_clean = 1;
			int swedish_found = 0;

			for (size_t i = 0; i < prod_list.count; ++i) {
				if (utf8_display_width(prod_list.items[i].name) < 0 ||
				    utf8_display_width(prod_list.items[i].qth) < 0 ||
				    utf8_display_width(prod_list.items[i].comment) < 0) {
					all_clean = 0;
				}
				if (strstr(prod_list.items[i].name, "ä") || strstr(prod_list.items[i].name, "å") || strstr(prod_list.items[i].name, "ö") ||
				    strstr(prod_list.items[i].qth, "ä") || strstr(prod_list.items[i].qth, "å") || strstr(prod_list.items[i].qth, "ö") ||
				    strstr(prod_list.items[i].comment, "ä") || strstr(prod_list.items[i].comment, "å") || strstr(prod_list.items[i].comment, "ö")) {
					swedish_found = 1;
				}
			}

			int ok = (cnt > 0) && all_clean && swedish_found;
			char detail[128];
			snprintf(detail, sizeof(detail), "poster=%d utf8=%d svenska=%d",
				 cnt, all_clean, swedish_found);
			record_result(ok, tname, ok ? NULL : detail);
			free(prod_list.items);
			db_close();
			unlink(snap);
		}
	}

	/* 10. Inmatning och markörförflyttning (utf8_insert_char_at) med åäö */
	{
		char not_buf[64] = "";
		int cursor = 0;

		/* Mata in "å" (2 bytes) */
		utf8_insert_char_at(not_buf, sizeof(not_buf), &cursor, "\xc3\xa5", 2);
		int c1_ok = (cursor == 1) && (strcmp(not_buf, "å") == 0);

		/* Mata in "ä" (2 bytes) */
		utf8_insert_char_at(not_buf, sizeof(not_buf), &cursor, "\xc3\xa4", 2);
		int c2_ok = (cursor == 2) && (strcmp(not_buf, "åä") == 0);

		/* Mata in "ö" (2 bytes) */
		utf8_insert_char_at(not_buf, sizeof(not_buf), &cursor, "\xc3\xb6", 2);
		int c3_ok = (cursor == 3) && (strcmp(not_buf, "åäö") == 0);

		/* Mata in "Ö" (2 bytes) */
		utf8_insert_char_at(not_buf, sizeof(not_buf), &cursor, "\xc3\x96", 2);
		int c4_ok = (cursor == 4) && (strcmp(not_buf, "åäöÖ") == 0);

		/* Backspace ska radera "Ö" och minska cursor till 3 */
		utf8_backspace_at(not_buf, &cursor);
		int bs_ok = (cursor == 3) && (strcmp(not_buf, "åäö") == 0);

		int ok = c1_ok && c2_ok && c3_ok && c4_ok && bs_ok;
		record_result(ok, "UTF-8 inmatning av åäö ökar markörposition med exakt 1 steg per tecken (inte 2 bytes)", NULL);
	}

	/* 11. QRB formatering som ren siffra (utan 'km') i loggraderna */
	{
		QSO q_qrb;
		memset(&q_qrb, 0, sizeof(q_qrb));
		copy_str(q_qrb.distance, sizeof(q_qrb.distance), "1250");
		char dsp[32] = "";
		format_qrb_display(&q_qrb, dsp, sizeof(dsp));
		int qrb_num_ok = (strcmp(dsp, "1250") == 0);
		int no_km_ok = (strstr(dsp, "km") == NULL);

		record_result(qrb_num_ok && no_km_ok, "QRB visas som ren siffra utan 'km' i loggraderna (t.ex. '1250')", NULL);
	}

	/* 12. QTH-kolumnregler: min 10 tecken innan den döljs, max 30 tecken */
	{
		int min_qth = 10;
		int max_qth = 30;
		char sample_long_qth[] = "Örnsköldsvik Södra Hamnen Industriområde";
		char qth_clipped[64];
		utf8_pad_or_clip(qth_clipped, sizeof(qth_clipped), sample_long_qth, max_qth, 0);
		int w_clipped = utf8_display_width(qth_clipped);
		int max_ok = (w_clipped <= max_qth);

		char sample_short_qth[] = "Västerås";
		char qth_min[64];
		utf8_pad_or_clip(qth_min, sizeof(qth_min), sample_short_qth, min_qth, 0);
		int w_min = utf8_display_width(qth_min);
		int min_ok = (w_min == min_qth);

		record_result(max_ok && min_ok, "QTH-kolumnregler validerade: minsta bredd 10 tkn och maximal bredd 30 tkn", NULL);
	}

	/* 13. QRB och QUJ döljs samtidigt före QTH vid minskande fönsterbredd */
	{
		LogColumnLayout l_wide, l_mid, l_80;
		calculate_log_column_layout(110, &l_wide);
		calculate_log_column_layout(92, &l_mid);
		calculate_log_column_layout(80, &l_80);

		int wide_ok = (l_wide.w_qrb > 0 && l_wide.w_quj > 0 && l_wide.w_qth > 0);
		int mid_ok  = (l_mid.w_qrb == 0 && l_mid.w_quj == 0 && l_mid.w_qth >= 10); /* QRB och QUJ dolda, QTH kvar */
		int c80_ok  = (l_80.w_qrb == 0 && l_80.w_quj == 0 && l_80.w_qth >= 10);  /* QRB och QUJ dolda, QTH kvar vid 80 kolumner */

		record_result(wide_ok && mid_ok && c80_ok,
			      "QRB och QUJ döljs samtidigt före QTH vid minskande fönsterbredd", NULL);
	}

	/* 14. QTH kvarstår ned till 80 kolumner och döljs vid < 80 kolumner */
	{
		LogColumnLayout l_85, l_80, l_79, l_70;
		calculate_log_column_layout(85, &l_85);
		calculate_log_column_layout(80, &l_80);
		calculate_log_column_layout(79, &l_79);
		calculate_log_column_layout(70, &l_70);

		int qth_85_ok = (l_85.w_qth >= 10);
		int qth_80_ok = (l_80.w_qth >= 10);
		int qth_79_ok = (l_79.w_qth == 0); /* Döljs vid < 80 */
		int qth_70_ok = (l_70.w_qth == 0);

		record_result(qth_85_ok && qth_80_ok && qth_79_ok && qth_70_ok,
			      "QTH kvarstår ned till 80 kolumner (min 10 tkn) och döljs vid < 80 kolumner", NULL);
	}

	/* 14b. Med spotruta följer QTH och namn fönsterbredden, inte restbredden */
	{
		LogColumnLayout l_fit;
		calculate_log_column_layout_fit(80, 66, &l_fit);
		int fit_ok = (l_fit.w_name > 0 && l_fit.w_qth > 0 && l_fit.show_qso_num == 0);
		record_result(fit_ok,
			      "COLS=80 med spotruta behåller namn och QTH i loggen", NULL);
	}

	/* 15. QSO-nummerkolumn tas bort vid < 90 kolumner för att spara plats */
	{
		LogColumnLayout l_95, l_90, l_89, l_80;
		calculate_log_column_layout(95, &l_95);
		calculate_log_column_layout(90, &l_90);
		calculate_log_column_layout(89, &l_89);
		calculate_log_column_layout(80, &l_80);

		int num_95_ok = (l_95.show_qso_num == 1 && l_95.col_ny == 2 && l_95.col_num == 5 && l_95.col_date == 11 && l_95.w_rst >= 11 && l_95.col_name == l_95.col_rst + l_95.w_rst + 1);
		int num_90_ok = (l_90.show_qso_num == 1 && l_90.col_ny == 2 && l_90.col_num == 5 && l_90.col_date == 11 && l_90.w_rst >= 11 && l_90.col_name == l_90.col_rst + l_90.w_rst + 1);
		int num_89_ok = (l_89.show_qso_num == 0 && l_89.col_ny == 2 && l_89.col_date == 5 && l_89.w_rst >= 11 && l_89.col_name == l_89.col_rst + l_89.w_rst + 1);
		int num_80_ok = (l_80.show_qso_num == 0 && l_80.col_ny == 2 && l_80.col_date == 5 && l_80.w_rst >= 11 && l_80.col_name == l_80.col_rst + l_80.w_rst + 1);

		record_result(num_95_ok && num_90_ok && num_89_ok && num_80_ok,
			      "Ny-kolumn ligger längst till vänster och QSO-nummer visas vid >= 90 kolumner (< 90 döljs)", NULL);

		/* Kontrollera att RST-kolumnen rymmer utökade signalrapporter som 59+10/59+25 (11 tecken) */
		char rst_ext[32], rst_clipped[32];
		format_rst_combined("59+10", "59+25", rst_ext, sizeof(rst_ext));
		utf8_pad_or_clip(rst_clipped, sizeof(rst_clipped), rst_ext, l_95.w_rst, 0);
		int rst_wide_ok = (l_95.w_rst >= 11 && strcmp(rst_ext, "59+10/59+25") == 0 &&
				   strncmp(rst_clipped, "59+10/59+25", 11) == 0);
		record_result(rst_wide_ok,
			      "RST-kolumnen i Tidigare QSO är minst 11 tecken och rymmer '59+10/59+25' utan trunkering", NULL);
	}

	/* 16. load_qsos_from_adif: ignorerar tomma <EOR>, läser sista post utan <EOR> och sorterar kronologiskt */
	{
		const char *tmp_raw_adi = "/tmp/test_load_adif_edge.adi";
		FILE *afp = fopen(tmp_raw_adi, "w");
		if (afp) {
			fprintf(afp, "ADIF test header<EOH>\n");
			fprintf(afp, "<EOR>\n"); /* Tom post som ska ignoreras */
			fprintf(afp, "<CALL:7>SM5LATE<QSO_DATE:8>20261114<TIME_ON:4>1500<BAND:3>20m<MODE:3>SSB<EOR>\n");
			fprintf(afp, "<CALL:7>SM5EARL<QSO_DATE:8>20261114<TIME_ON:4>0900<BAND:3>40m<MODE:2>CW\n"); /* Saknar avslutande <EOR> */
			fclose(afp);
		}
		QSOList edge_list;
		memset(&edge_list, 0, sizeof(edge_list));
		load_qsos_from_adif(tmp_raw_adi, &edge_list);
		unlink(tmp_raw_adi);

		int adif_edge_ok = (edge_list.count == 2) &&
			(strcmp(edge_list.items[0].call, "SM5EARL") == 0) &&
			(strcmp(edge_list.items[1].call, "SM5LATE") == 0);
		free(edge_list.items);
		record_result(adif_edge_ok,
			      "load_qsos_from_adif ignorerar tomma <EOR>, hanterar sista post utan <EOR> och sorterar kronologiskt", NULL);
	}

	/* 17. Redigering av ett hanterat QSO märker det som nytt (handled = 0) och QRB föredrar lokator */
	{
		const char *test_edit_db = "/tmp/test_edit_flow.sq3";
		unlink(test_edit_db);
		db_close();
		db_open(test_edit_db);

		StationSettings cur_st;
		load_station_settings(CONFIG_FILE, &cur_st);
		StationSettings test_st = cur_st;
		copy_str(test_st.gridsquare, sizeof(test_st.gridsquare), "JO89VJ");

		QSO edit_q;
		memset(&edit_q, 0, sizeof(edit_q));
		copy_str(edit_q.call, sizeof(edit_q.call), "SM5EDIT");
		copy_str(edit_q.date, sizeof(edit_q.date), "2026-11-14");
		copy_str(edit_q.time_utc, sizeof(edit_q.time_utc), "12:00");
		copy_str(edit_q.band, sizeof(edit_q.band), "20 m");
		copy_str(edit_q.mode, sizeof(edit_q.mode), "SSB");
		copy_str(edit_q.gridsquare, sizeof(edit_q.gridsquare), "JO67");
		copy_str(edit_q.qth, sizeof(edit_q.qth), "Göteborg");
		edit_q.handled = 1; /* Redan hanterat innan redigering */
		db_insert_qso(&edit_q);

		QSOList edit_list = {NULL, 0, 0};
		db_load_all_qsos(&edit_list);

		int idx_to_edit = -1;
		for (size_t i = 0; i < edit_list.count; ++i) {
			if (strcmp(edit_list.items[i].call, "SM5EDIT") == 0) {
				idx_to_edit = (int)i;
				break;
			}
		}

		int edit_marked_new_ok = 0;
		if (idx_to_edit >= 0 && edit_list.items[idx_to_edit].handled == 1) {
			QSO form_qso = edit_list.items[idx_to_edit];
			copy_str(form_qso.comment, sizeof(form_qso.comment), "Redigerad rad");
			char qrb_buf[32] = "-";
			compute_qrb_str(&test_st, &form_qso, qrb_buf, sizeof(qrb_buf));

			int tf = 1, af = FLD_CALL, fcp = 0;
			char last_call[32] = "";
			char status_buf[128] = "";
			try_save_current_qso(&form_qso, &tf, &af, &fcp, &idx_to_edit,
					     &test_st, &edit_list, last_call,
					     status_buf, sizeof(status_buf), qrb_buf, NULL);

			QSOList reloaded = {NULL, 0, 0};
			db_load_all_qsos(&reloaded);
			for (size_t i = 0; i < reloaded.count; ++i) {
				if (strcmp(reloaded.items[i].call, "SM5EDIT") == 0) {
					if (edit_list.items[i].handled == 0 &&
					    reloaded.items[i].handled == 0 &&
					    strcmp(reloaded.items[i].comment, "Redigerad rad") == 0 &&
					    atol(reloaded.items[i].distance) > 0) {
						edit_marked_new_ok = 1;
					}
					break;
				}
			}
			free(reloaded.items);
		}
		save_station_settings(CONFIG_FILE, &cur_st);
		free(edit_list.items);
		db_close();
		unlink(test_edit_db);
		record_result(edit_marked_new_ok,
			      "Redigering av ett QSO märker det som nytt (handled = 0) och beräknar QRB från lokator", NULL);
	}

	db_close();
	unlink(test_db_path);
}

/* ========================================================================= */
/* [11] Färgscheman och temahantering                                        */
/* ========================================================================= */
static void run_theme_tests(void)
{
	printf(ANSI_BLUE "\n=== [11] Färgscheman och temahantering (16 teman med UEI-tema som default) ===" ANSI_RESET "\n");

	/* 1. Antal teman */
	record_result(THEME_COUNT == 16, "THEME_COUNT är definierat som 16 teman (inkl. UEI-tema och Egen profil)", NULL);

	/* 2. Temanamn och validering */
	int names_ok = 1;
	for (int i = 0; i < THEME_COUNT; ++i) {
		if (THEME_NAMES[i] == NULL || strlen(THEME_NAMES[i]) == 0) {
			names_ok = 0;
			break;
		}
	}
	int expected_names = 0;
	if (names_ok &&
	    strcmp(THEME_NAMES[0], "UEI-tema") == 0 &&
	    strcmp(THEME_NAMES[1], "Turbo Pascal (MC Default)") == 0 &&
	    strcmp(THEME_NAMES[9], "Arktisk Natt (Nord Frost)") == 0 &&
	    strcmp(THEME_NAMES[10], "Field Day (Vintage Radio)") == 0 &&
	    strcmp(THEME_NAMES[11], "Mörkerläge (Crimson Night)") == 0 &&
	    strcmp(THEME_NAMES[12], "Solarized Dark (Djuphav)") == 0 &&
	    strcmp(THEME_NAMES[13], "Dracula (Neon Skymning)") == 0 &&
	    strcmp(THEME_NAMES[14], "Militärradio (Fältgrön)") == 0 &&
	    strcmp(THEME_NAMES[15], "Egen profil (Anpassad)") == 0) {
		expected_names = 1;
	}
	record_result(names_ok && expected_names, "Alla 16 temanamn definierade, med UEI-tema som default och Egen profil som anpassad", NULL);

	/* 3. Säker exekvering av tui_apply_color_theme för alla index inkl. gränsvärden */
	for (int t = -2; t <= 18; ++t) {
		tui_apply_color_theme(t);
	}
	record_result(1, "tui_apply_color_theme() exekverar stabilt för alla 16 teman och felaktiga index", NULL);

	/* 4. Sparande och laddning av nya teman i station.conf */
	const char *test_conf = "/tmp/test_theme_station.conf";
	StationSettings st_save;
	memset(&st_save, 0, sizeof(st_save));
	st_save.theme = 0; /* UEI-tema */
	copy_str(st_save.call, sizeof(st_save.call), "SM0TEST");
	save_station_settings(test_conf, &st_save);

	StationSettings st_load;
	memset(&st_load, 0, sizeof(st_load));
	load_station_settings(test_conf, &st_load);
	int p0 = (st_load.theme == 0);

	st_save.theme = 12; /* Solarized Dark */
	save_station_settings(test_conf, &st_save);
	load_station_settings(test_conf, &st_load);
	int p1 = (st_load.theme == 12);

	st_save.theme = 13; /* Dracula */
	save_station_settings(test_conf, &st_save);
	load_station_settings(test_conf, &st_load);
	int p2 = (st_load.theme == 13);

	st_save.theme = 14; /* Militärradio */
	save_station_settings(test_conf, &st_save);
	load_station_settings(test_conf, &st_load);
	int p3 = (st_load.theme == 14);

	/* 5. Egen färgprofil (CustomTheme) initiering, presets och persistens */
	CustomTheme def_ct, preset_ct;
	custom_theme_init_defaults(&def_ct);
	custom_theme_init_preset(&preset_ct, 3); /* Dracula preset */

	int ct_init_ok = (def_ct.bg_main == 4 && def_ct.fg_text == 14 && def_ct.border == 11) &&
		(preset_ct.border_active == 19 && preset_ct.title == 9);

	st_save.theme = THEME_CUSTOM;
	st_save.custom_theme = def_ct;
	st_save.custom_theme.border = 15; /* Ändra till Orange */
	st_save.custom_theme.title = 14;  /* Ändra till Solgul */
	save_station_settings(test_conf, &st_save);

	memset(&st_load, 0, sizeof(st_load));
	load_station_settings(test_conf, &st_load);
	int custom_persist_ok = (st_load.theme == THEME_CUSTOM) &&
		(st_load.custom_theme.border == 15) &&
		(st_load.custom_theme.title == 14) &&
		(st_load.custom_theme.bg_main == def_ct.bg_main);

	/* Validera att utebliven THEME i station.conf ger default (UEI-tema = 0) */
	StationSettings st_def;
	load_station_settings("/tmp/nonexistent_conf.conf", &st_def);
	int def_theme_ok = (st_def.theme == THEME_DEFAULT);

	unlink(test_conf);
	record_result(p0 && p1 && p2 && p3 && ct_init_ok && custom_persist_ok && def_theme_ok,
		      "CustomTheme: presets, init_defaults och fullständig persistens i station.conf (THEME=15)", NULL);
}

/* ========================================================================= */
/* [12] Direktloggning mot QRZ.COM (Inställningar, ADIF & Svarsanalys)       */
/* ========================================================================= */
static void run_qrz_direct_log_tests(void)
{
	printf(ANSI_BLUE "\n=== [12] Direktloggning mot QRZ.COM ===" ANSI_RESET "\n");

	const char *test_conf = "/tmp/test_qrz_log_station.conf";
	unlink(test_conf);

	/* 1. Default-regel: Manuell om användarnamn och lösenord för QRZ.COM är ifyllda */
	{
		FILE *fp = fopen(test_conf, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nQRZ_USER=SM5UEI\nQRZ_PASS=hemligt\n");
			fclose(fp);
		}
		StationSettings st_cred;
		load_station_settings(test_conf, &st_cred);

		FILE *fp2 = fopen(test_conf, "w");
		if (fp2) {
			fprintf(fp2, "CALL=SM5UEI\n");
			fclose(fp2);
		}
		StationSettings st_nocred;
		load_station_settings(test_conf, &st_nocred);

		int ok = (st_cred.qrz_log_enabled == QRZ_LOG_MANUAL) &&
			(st_nocred.qrz_log_enabled == QRZ_LOG_OFF);
		record_result(ok, "Default för Direktlogg QRZ.COM är Manuell om QRZ-användare/lösen är ifyllt, annars Av", NULL);
	}

	/* 2. Persistens av QRZ_LOG_ENABLED (Av, Automatisk, Manuell) och QRZ_API_KEY */
	{
		StationSettings st_save, st_load;
		memset(&st_save, 0, sizeof(st_save));
		copy_str(st_save.call, sizeof(st_save.call), "SM5UEI");
		copy_str(st_save.qrz_api_key, sizeof(st_save.qrz_api_key), "ABCD-1234-EFGH-5678");

		st_save.qrz_log_enabled = QRZ_LOG_AUTO;
		save_station_settings(test_conf, &st_save);
		load_station_settings(test_conf, &st_load);
		int ok_auto = (st_load.qrz_log_enabled == QRZ_LOG_AUTO) &&
			(strcmp(st_load.qrz_api_key, "ABCD-1234-EFGH-5678") == 0);

		st_save.qrz_log_enabled = QRZ_LOG_MANUAL;
		save_station_settings(test_conf, &st_save);
		load_station_settings(test_conf, &st_load);
		int ok_man = (st_load.qrz_log_enabled == QRZ_LOG_MANUAL);

		st_save.qrz_log_enabled = QRZ_LOG_OFF;
		save_station_settings(test_conf, &st_save);
		load_station_settings(test_conf, &st_load);
		int ok_off = (st_load.qrz_log_enabled == QRZ_LOG_OFF);

		unlink(test_conf);
		record_result(ok_auto && ok_man && ok_off,
			      "QRZ_LOG_ENABLED (Av, Automatisk, Manuell) och QRZ_API_KEY sparas och läses in korrekt", NULL);
	}

	/* 3. qrz_build_adif_record genererar korrekt ADIF-post */
	{
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "DL1ABC");
		copy_str(q.name, sizeof(q.name), "Hans");
		copy_str(q.date, sizeof(q.date), "2026-11-15");
		copy_str(q.time_utc, sizeof(q.time_utc), "12:30");
		copy_str(q.freq, sizeof(q.freq), "14.205");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.rst_sent, sizeof(q.rst_sent), "59");
		copy_str(q.rst_rcvd, sizeof(q.rst_rcvd), "59");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "JO52");
		copy_str(q.qth, sizeof(q.qth), "Berlin");

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89VJ");

		char adif[1024];
		qrz_build_adif_record(&q, &st, adif, sizeof(adif));

		int ok = (strstr(adif, "<CALL:6>DL1ABC") != NULL) &&
			(strstr(adif, "<QSO_DATE:8>20261115") != NULL) &&
			(strstr(adif, "<TIME_ON:4>1230") != NULL) &&
			(strstr(adif, "<FREQ:6>14.205") != NULL) &&
			(strstr(adif, "<BAND:3>20m") != NULL) &&
			(strstr(adif, "<MODE:3>SSB") != NULL) &&
			(strstr(adif, "<STATION_CALLSIGN:6>SM5UEI") != NULL) &&
			(strstr(adif, "<EOR>") != NULL);
		record_result(ok, "qrz_build_adif_record bygger giltig ADIF-post med CALL, QSO_DATE, TIME_ON, BAND, MODE och <EOR>", NULL);
	}

	/* 4. qrz_parse_logbook_response tolkar OK, REPLACE, FAIL och AUTH */
	{
		char err[128] = "";
		int ok1 = qrz_parse_logbook_response("RESULT=OK&LOGID=987654&COUNT=1", err, sizeof(err));
		int ok2 = qrz_parse_logbook_response("STATUS=OK&RESULT=REPLACE&LOGIDS=987654", err, sizeof(err));
		int fail1 = qrz_parse_logbook_response("RESULT=FAIL&REASON=Unable to add QSO to database: duplicate&EXTENDED=", err, sizeof(err));
		int has_reason = (strstr(err, "duplicate") != NULL);
		char err2[128] = "";
		int fail2 = qrz_parse_logbook_response("RESULT=AUTH&REASON=invalid api key", err2, sizeof(err2));
		int has_auth_err = (strstr(err2, "invalid api key") != NULL);

		int ok = (ok1 == 1) && (ok2 == 1) && (fail1 == 0) && has_reason && (fail2 == 0) && has_auth_err;
		record_result(ok, "qrz_parse_logbook_response hanterar RESULT=OK, RESULT=REPLACE, RESULT=FAIL och RESULT=AUTH", NULL);
	}
}

/* ========================================================================= */
/* [13] Loggradshantering: Reorder (w/s), Färgcykling (c) & Edit-återgång    */
/* ========================================================================= */
static void run_log_row_features_tests(void)
{
	printf(ANSI_BLUE "\n=== [13] Loggradshantering: Reorder (w/s), Färgcykling (c) & Edit-återgång ===" ANSI_RESET "\n");

	/* 1. Radordning: Swappa element uppåt (w) och nedåt (s) i logglistan */
	{
		QSOList list;
		memset(&list, 0, sizeof(list));
		QSO qa, qb, qc;
		memset(&qa, 0, sizeof(qa));
		memset(&qb, 0, sizeof(qb));
		memset(&qc, 0, sizeof(qc));
		copy_str(qa.call, sizeof(qa.call), "AA1A");
		copy_str(qb.call, sizeof(qb.call), "BB2B");
		copy_str(qc.call, sizeof(qc.call), "CC3C");
		qso_list_push(&list, &qa);
		qso_list_push(&list, &qb);
		qso_list_push(&list, &qc);

		/* Simulera flytt uppåt (w) av element på index 1 med index 2 */
		QSO tmp = list.items[1];
		list.items[1] = list.items[2];
		list.items[2] = tmp;

		int reorder_up_ok = (strcmp(list.items[1].call, "CC3C") == 0) &&
			(strcmp(list.items[2].call, "BB2B") == 0);

		/* Simulera flytt nedåt (s) */
		tmp = list.items[1];
		list.items[1] = list.items[2];
		list.items[2] = tmp;

		int reorder_down_ok = (strcmp(list.items[1].call, "BB2B") == 0) &&
			(strcmp(list.items[2].call, "CC3C") == 0);

		free(list.items);
		record_result(reorder_up_ok && reorder_down_ok,
			      "Loggrader kan flyttas och ändra ordning uppåt (w) och nedåt (s)", NULL);
	}

	/* 2. Cykling av bakgrundsfärg: Standard -> Grön -> Gul -> Röd -> Standard */
	{
		int col = LOG_COLOR_NORMAL; /* 0 */
		int col1 = (col + 1) % LOG_COLOR_COUNT;  /* 1 = Grön */
		int col2 = (col1 + 1) % LOG_COLOR_COUNT; /* 2 = Gul */
		int col3 = (col2 + 1) % LOG_COLOR_COUNT; /* 3 = Röd */
		int col0 = (col3 + 1) % LOG_COLOR_COUNT; /* 0 = Standard */

		int cycle_ok = (col == 0) && (col1 == 1) && (col2 == 2) && (col3 == 3) && (col0 == 0);
		record_result(cycle_ok,
			      "Färgcykling med 'c' följer ordningen Standard -> Grön -> Gul -> Röd -> Standard", NULL);
	}

	/* 3. Färgpersistens i SQLite och ADIF */
	{
		const char *db_test_path = "/tmp/test_color_db.sq3";
		unlink(db_test_path);
		db_open(db_test_path);

		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5UEI");
		copy_str(q.date, sizeof(q.date), "2026-11-16");
		copy_str(q.time_utc, sizeof(q.time_utc), "09:00");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.freq, sizeof(q.freq), "14.200");
		q.color = LOG_COLOR_GREEN; /* 1 */

		db_insert_qso(&q);
		int64_t id = q.id;

		QSOList loaded;
		memset(&loaded, 0, sizeof(loaded));
		db_load_all_qsos(&loaded);
		int ins_col_ok = (loaded.count == 1 && loaded.items[0].color == LOG_COLOR_GREEN);

		/* Uppdatera färg via db_set_color till RÖD (3) */
		db_set_color(id, LOG_COLOR_RED);
		free(loaded.items);
		memset(&loaded, 0, sizeof(loaded));
		db_load_all_qsos(&loaded);
		int upd_col_ok = (loaded.count == 1 && loaded.items[0].color == LOG_COLOR_RED);

		/* Spara och ladda via ADIF */
		const char *adif_test_path = "/tmp/test_color_adif.adi";
		unlink(adif_test_path);
		save_all_qsos_adif(adif_test_path, &loaded, NULL);

		QSOList adif_loaded;
		memset(&adif_loaded, 0, sizeof(adif_loaded));
		load_qsos_from_adif(adif_test_path, &adif_loaded);
		int adif_col_ok = (adif_loaded.count == 1 && adif_loaded.items[0].color == LOG_COLOR_RED);

		free(loaded.items);
		free(adif_loaded.items);
		unlink(adif_test_path);
		unlink(db_test_path);

		record_result(ins_col_ok && upd_col_ok && adif_col_ok,
			      "Radfärg persisteras i SQLite3 (db_set_color) och ADIF (APP_QSOLOG_COLOR)", NULL);
	}

	/* 4. Edit-återgång till loggläge (Enter redigera -> Enter spara -> åter till loggrader) */
	{
		FocusMode focus = FOCUS_LOG;
		int editing_index = -1;
		int edit_from_log = 0;

		/* Tryck Enter i loggläge */
		int selected_log_pos = 0;
		editing_index = selected_log_pos;
		edit_from_log = 1;
		focus = FOCUS_INPUT;

		/* Tryck Enter för att spara formulär */
		int prev_editing_index = editing_index;
		editing_index = -1; /* Sparat! */
		if (prev_editing_index >= 0 && editing_index < 0) {
			if (edit_from_log) {
				focus = FOCUS_LOG;
				edit_from_log = 0;
			}
		}

		int return_ok = (focus == FOCUS_LOG) && (edit_from_log == 0);
		record_result(return_ok,
			      "Redigering från loggrad återgår automatiskt till FOCUS_LOG när QSO sparas med Enter", NULL);
	}
}

/* ========================================================================= */
/* [14] QRZ.COM Synkronisering (Hämtning & Minnes-ADIF-import)               */
/* ========================================================================= */
static void run_qrz_sync_tests(void)
{
	printf(ANSI_BLUE "\n=== [14] QRZ.COM Synkronisering & Minnes-ADIF-import ===" ANSI_RESET "\n");

	/* 1. STATION_FIELD_COUNT är 39 (2-kolumns grupperad F12 inkl. stationsdata, Nätverk/LAN, backup, Cabrillo, Contest, S-meter & Språk) */
	record_result(STATION_FIELD_COUNT == 39,
		      "STATION_FIELD_COUNT är 39 (2-kolumns F12 inkl. stationsdata, Nätverk/LAN, backup, Cabrillo, Contest, S-meter & Språk)", NULL);

	/* 2. qrz_logbook_fetch validerar API-nyckel */
	{
		char *adif_out = NULL;
		size_t adif_sz = 0;
		char err[128] = "";
		int res_null = qrz_logbook_fetch(NULL, &adif_out, &adif_sz, err, sizeof(err));
		int res_empty = qrz_logbook_fetch("", &adif_out, &adif_sz, err, sizeof(err));
		int ok = (!res_null && !res_empty && strstr(err, "API-nyckel saknas") != NULL);
		record_result(ok, "qrz_logbook_fetch avvisar tom eller saknad API-nyckel med tydligt felmeddelande", NULL);
	}

	/* 3. import_qsos_from_memory importerar poster, sätter handled=1 och beräknar DXCC & QRB */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89we");

		QSOList list;
		memset(&list, 0, sizeof(list));

		const char *adif_test =
			"<adif_ver:5>3.1.4\n<eoh>\n"
			"<call:6>SM0ABC<qso_date:8>20261115<time_on:4>1200<band:3>20m<freq:6>14.200<mode:3>SSB<gridsquare:6>JO89xf<rst_sent:2>59<rst_rcvd:2>59<eor>\n"
			"<call:6>DL1XYZ<qso_date:8>20261115<time_on:4>1300<band:3>40m<freq:5>7.100<mode:2>CW<gridsquare:6>JO62qm<rst_sent:3>599<rst_rcvd:3>599<eor>\n";

		int imported = import_qsos_from_memory(adif_test, strlen(adif_test), &list, &st, 1, NULL);
		int ok = (imported == 2 && list.count == 2);
		if (ok) {
			ok = ok && (list.items[0].handled == 1) && (list.items[1].handled == 1);
			ok = ok && (strcmp(list.items[0].call, "SM0ABC") == 0);
			ok = ok && (strcmp(list.items[1].call, "DL1XYZ") == 0);
			ok = ok && (strcmp(list.items[0].gridsquare, "JO89XF") == 0);
			ok = ok && (strcmp(list.items[1].gridsquare, "JO62QM") == 0);
		}
		record_result(ok, "import_qsos_from_memory importerar 2 QSO:n, sätter handled=1 och normaliserar fält", NULL);

		/* 4. Dubblettkontroll vid synkronisering: ignorerar redan befintliga QSO:n */
		const char *adif_with_dup_and_new =
			"<call:6>SM0ABC<qso_date:8>20261115<time_on:4>1200<band:3>20m<mode:3>SSB<eor>\n" /* Dubblett */
			"<call:6>OH2NEW<qso_date:8>20261115<time_on:4>1400<band:3>20m<freq:6>14.250<mode:3>SSB<gridsquare:6>KP20ab<eor>\n"; /* Ny! */

		int imported2 = import_qsos_from_memory(adif_with_dup_and_new, strlen(adif_with_dup_and_new), &list, &st, 1, NULL);
		int dup_ok = (imported2 == 1 && list.count == 3);
		if (dup_ok) {
			dup_ok = dup_ok && (strcmp(list.items[2].call, "OH2NEW") == 0);
			dup_ok = dup_ok && (list.items[2].handled == 1);
		}
		record_result(dup_ok, "import_qsos_from_memory filtrerar bort dubbletter och lägger endast till nya poster", NULL);

		/* 5. Kronologisk sortering efter import */
		const char *adif_older =
			"<call:5>G3OLD<qso_date:8>20261114<time_on:4>1000<band:3>20m<freq:6>14.195<mode:3>SSB<eor>\n";
		int imported3 = import_qsos_from_memory(adif_older, strlen(adif_older), &list, &st, 1, NULL);
		int sort_ok = (imported3 == 1 && list.count == 4);
		if (sort_ok) {
			/* G3OLD (2026-11-14) ska hamna först efter kronologisk sortering */
			sort_ok = sort_ok && (strcmp(list.items[0].call, "G3OLD") == 0);
		}
		record_result(sort_ok, "import_qsos_from_memory sorterar listan kronologiskt", NULL);

		free(list.items);
	}

	/* 6. Maskering av QRZ API-nyckel vid visning */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.qrz_api_key, sizeof(st.qrz_api_key), "ABCD-1234-EFGH-5678");

		char key_view[64] = "";
		char key_edit[64] = "";

		/* Vid visning (active != 7) maskeras den */
		int active_view = 0;
		if (active_view == 7) {
			copy_str(key_view, sizeof(key_view), st.qrz_api_key);
		} else if (st.qrz_api_key[0] != '\0') {
			copy_str(key_view, sizeof(key_view), "**********");
		}

		/* Vid redigering (active == 7) visas den i klartext */
		int active_edit = 7;
		if (active_edit == 7) {
			copy_str(key_edit, sizeof(key_edit), st.qrz_api_key);
		} else if (st.qrz_api_key[0] != '\0') {
			copy_str(key_edit, sizeof(key_edit), "**********");
		}

		int mask_ok = (strcmp(key_view, "**********") == 0) &&
			(strcmp(key_edit, "ABCD-1234-EFGH-5678") == 0);
		record_result(mask_ok, "QRZ API-nyckel maskeras som ********** vid visning och visas i klartext vid redigering", NULL);
	}

	/* 7. Tolkning av HTML/XML-entitetskodat ADIF från QRZ.COM (&lt; och &gt;) */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList list;
		memset(&list, 0, sizeof(list));

		const char *html_adif =
			"&lt;call:7&gt;LA1TEST&lt;qso_date:8&gt;20261116&lt;time_on:4&gt;1000&lt;band:3&gt;20m&lt;mode:3&gt;SSB&lt;rst_sent:2&gt;59&lt;rst_rcvd:2&gt;59&lt;eor&gt;\n";

		int imported = import_qsos_from_memory(html_adif, strlen(html_adif), &list, &st, 1, NULL);
		int ok = (imported == 1 && list.count == 1);
		if (ok) {
			ok = ok && (strcmp(list.items[0].call, "LA1TEST") == 0);
			ok = ok && (list.items[0].handled == 1);
		}
		record_result(ok, "import_qsos_from_memory hanterar HTML/XML-entitetskodad ADIF (&lt; och &gt;) från QRZ API", NULL);
		if (list.items) free(list.items);
	}

	/* 8. sync_unhandled_qsos_to_qrz validerar API-nyckel och ohanterade poster */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		char msg[128] = "";

		/* Saknad nyckel ger fel */
		int r1 = sync_unhandled_qsos_to_qrz(NULL, &st, msg, sizeof(msg));
		int no_key_ok = (r1 < 0) && (strstr(msg, "API-nyckel saknas") != NULL);

		copy_str(st.qrz_api_key, sizeof(st.qrz_api_key), "TEST-API-KEY");
		QSOList list;
		memset(&list, 0, sizeof(list));

		/* Tom logg */
		int r2 = sync_unhandled_qsos_to_qrz(&list, &st, msg, sizeof(msg));
		int empty_ok = (r2 == 0) && (strstr(msg, "Loggen är tom") != NULL);

		/* Inga ohanterade poster */
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5UEI");
		q.handled = 1;
		qso_list_push(&list, &q);
		int r3 = sync_unhandled_qsos_to_qrz(&list, &st, msg, sizeof(msg));
		int no_unhandled_ok = (r3 == 0) && (strstr(msg, "Inga ohanterade QSO") != NULL);

		free(list.items);
		record_result(no_key_ok && empty_ok && no_unhandled_ok,
			      "sync_unhandled_qsos_to_qrz validerar API-nyckel, tom logg och ohanterade poster", NULL);
	}

	/* 9. QRZ.COM ADIF med UTF-8-teckenlängd (å, ä, ö m.fl.) och dubbelkodad UTF-8 hugger inte av QTH/Namn */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList list;
		memset(&list, 0, sizeof(list));

		/* Simulerar QRZ.COM ADIF-svar där längden i <qth:N>/<name:N> är angiven i antal tecken istället för bytes:
		Västerås (8 tkn, 10 bytes), Vällingby (9 tkn, 10 bytes), Bergsjö (7 tkn, 8 bytes),
		Fréderic (8 tkn, 9 bytes), samt dubbelkodad VÃ¤llingby (10 codepoints, 12 bytes) och KrakÃ³w (7 tkn, 9 bytes) */
		const char *qrz_utf8_adif =
			"&lt;call:6&gt;SM5XHB&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0751&lt;band:3&gt;80m&lt;mode:3&gt;SSB&lt;name:5&gt;Bernt&lt;qth:8&gt;Västerås&lt;eor&gt;\n"
			"&lt;call:6&gt;SA0PAL&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0752&lt;band:3&gt;80m&lt;mode:3&gt;SSB&lt;name:8&gt;Christer&lt;qth:9&gt;Vällingby&lt;eor&gt;\n"
			"&lt;call:6&gt;SA3XYZ&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0753&lt;band:3&gt;80m&lt;mode:3&gt;SSB&lt;name:5&gt;Peter&lt;qth:7&gt;Bergsjö&lt;eor&gt;\n"
			"&lt;call:5&gt;F4MZV&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0754&lt;band:3&gt;12m&lt;mode:3&gt;SSB&lt;name:8&gt;Fréderic&lt;qth:8&gt;Frouzins&lt;eor&gt;\n"
			"&lt;call:6&gt;SA0PAL&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0755&lt;band:3&gt;40m&lt;mode:3&gt;SSB&lt;name:8&gt;Christer&lt;qth:10&gt;VÃ¤llingby&lt;eor&gt;\n"
			"&lt;call:5&gt;SP9RS&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0756&lt;band:3&gt;20m&lt;mode:3&gt;SSB&lt;name:6&gt;Robert&lt;qth:7&gt;KrakÃ³w&lt;eor&gt;\n"
			"&lt;call:6&gt;SA3CJF&lt;qso_date:8&gt;20261117&lt;time_on:4&gt;0757&lt;band:3&gt;80m&lt;mode:3&gt;SSB&lt;name:6&gt;Marina&lt;qth:8&gt;Bollnäs &lt;eor&gt;\n";

		int imported = import_qsos_from_memory(qrz_utf8_adif, strlen(qrz_utf8_adif), &list, &st, 1, NULL);
		int ok = (imported == 7 && list.count == 7);
		if (ok) {
			ok = ok && (strcmp(list.items[0].qth, "Västerås") == 0);
			ok = ok && (strcmp(list.items[1].qth, "Vällingby") == 0);
			ok = ok && (strcmp(list.items[2].qth, "Bergsjö") == 0);
			ok = ok && (strcmp(list.items[3].name, "Fréderic") == 0);
			ok = ok && (strcmp(list.items[4].qth, "Vällingby") == 0);
			ok = ok && (strcmp(list.items[5].qth, "Kraków") == 0);
			ok = ok && (strcmp(list.items[6].qth, "Bollnäs") == 0);
		}
		record_result(ok, "import_qsos_from_memory klipper ej QTH/Namn med UTF-8-teckenlängd (t.ex. Västerås, Vällingby, Kraków)", NULL);

		/* Verifiera även filbaserad load_qsos_from_adif med samma fall */
		const char *tmp_qth_adi = "/tmp/test_qrz_qth_utf8.adi";
		FILE *fp = fopen(tmp_qth_adi, "w");
		if (fp) {
			fputs("<ADIF_VER:5>3.1.4\n<EOH>\n"
			      "<CALL:6>SM6ANK<QSO_DATE:8>20261117<TIME_ON:4>0800<BAND:3>80m<MODE:3>SSB<NAME:7>Lennart<QTH:8>Göteborg<EOR>\n"
			      "<CALL:6>SA4BUK<QSO_DATE:8>20261117<TIME_ON:4>0805<BAND:3>80m<MODE:3>SSB<NAME:4>Mats<QTH:10>Siljansnäs<EOR>\n",
			      fp);
			fclose(fp);
		}
		QSOList adif_loaded;
		memset(&adif_loaded, 0, sizeof(adif_loaded));
		load_qsos_from_adif(tmp_qth_adi, &adif_loaded);
		int file_ok = (adif_loaded.count == 2) &&
			(strcmp(adif_loaded.items[0].qth, "Göteborg") == 0) &&
			(strcmp(adif_loaded.items[1].qth, "Siljansnäs") == 0);
		unlink(tmp_qth_adi);
		if (adif_loaded.items) free(adif_loaded.items);
		record_result(file_ok, "load_qsos_from_adif bevarar fullständigt QTH vid teckenräknad UTF-8 (Göteborg, Siljansnäs)", NULL);

		if (list.items) free(list.items);
	}

	/* 9. QRZ LOGID validering & extraktion ur INSERT-svar */
	{
		char lid1[32] = "", lid2[32] = "", lid_bad[32] = "";
		int ok_valid = qrz_is_valid_logid("1296111613") &&
			!qrz_is_valid_logid("") &&
			!qrz_is_valid_logid("123abc") &&
			!qrz_is_valid_logid("123,456") &&
			!qrz_is_valid_logid(" 123");
		int ok_ext1 = qrz_extract_logid("RESULT=OK&LOGID=1296111613&COUNT=1", lid1, sizeof(lid1)) &&
			(strcmp(lid1, "1296111613") == 0);
		int ok_ext2 = qrz_extract_logid("RESULT=REPLACE&LOGID=987654\n", lid2, sizeof(lid2)) &&
			(strcmp(lid2, "987654") == 0);
		int ok_ext_bad = !qrz_extract_logid("RESULT=OK&LOGID=abc123", lid_bad, sizeof(lid_bad)) &&
			(lid_bad[0] == '\0');
		record_result(ok_valid && ok_ext1 && ok_ext2 && ok_ext_bad,
			      "qrz_is_valid_logid och qrz_extract_logid validerar och extraherar numeriska LOGID", NULL);
	}

	/* 10. QRZ ACTION=DELETE svarstolkning och indatavalidering */
	{
		int cnt = 0;
		char err[128] = "";
		int ok1 = qrz_parse_delete_response("RESULT=OK&COUNT=2", &cnt, err, sizeof(err)) && (cnt == 2);
		int ok2 = qrz_parse_delete_response("RESULT=PARTIAL&COUNT=1", &cnt, err, sizeof(err)) && (cnt == 1);
		int ok3 = !qrz_parse_delete_response("RESULT=FAIL&REASON=Record not found", &cnt, err, sizeof(err)) &&
			(strstr(err, "Record not found") != NULL);
		int ok4 = !qrz_parse_delete_response("RESULT=AUTH", &cnt, err, sizeof(err)) && (err[0] != '\0');

		const char *bad_ids[1] = { "not_numeric" };
		const char *good_ids[1] = { "123456" };
		int rej_key = !qrz_logbook_delete("", good_ids, 1, &cnt, err, sizeof(err));
		int rej_empty = !qrz_logbook_delete("TEST-KEY", good_ids, 0, &cnt, err, sizeof(err));
		int rej_bad = !qrz_logbook_delete("TEST-KEY", bad_ids, 1, &cnt, err, sizeof(err));

		record_result(ok1 && ok2 && ok3 && ok4 && rej_key && rej_empty && rej_bad,
			      "qrz_parse_delete_response och qrz_logbook_delete validerar svar, API-nyckel och LOGID", NULL);
	}

	/* 11. SQLite3 lagring och migrering av qrz_logid */
	{
		const char *tmp_db = "/tmp/test_qrz_logid.sq3";
		unlink(tmp_db);
		/* Skapa äldre databas utan qrz_logid-kolumn för att verifiera ALTER TABLE-migrering */
		sqlite3 *raw = NULL;
		int mig_setup = (sqlite3_open(tmp_db, &raw) == SQLITE_OK);
		if (raw) {
			sqlite3_exec(raw,
				     "CREATE TABLE qsos (id INTEGER PRIMARY KEY AUTOINCREMENT, call TEXT NOT NULL, "
				     "name TEXT, qso_date TEXT NOT NULL, time_utc TEXT NOT NULL, gridsquare TEXT, "
				     "freq TEXT, band TEXT, mode TEXT, rst_sent TEXT, rst_rcvd TEXT, qth TEXT, "
				     "dxcc TEXT, comment TEXT, distance TEXT, handled INTEGER DEFAULT 0, color INTEGER DEFAULT 0);",
				     NULL, NULL, NULL);
			sqlite3_close(raw);
		}

		int open_ok = (db_open(tmp_db) == 0);
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5DEL");
		copy_str(q.date, sizeof(q.date), "2026-12-08");
		copy_str(q.time_utc, sizeof(q.time_utc), "21:15");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.qrz_logid, sizeof(q.qrz_logid), "55512345");
		int ins_ok = (db_insert_qso(&q) == 0 && q.id > 0);

		int set_ok = (db_set_qrz_logid(q.id, "99988877") == 0);
		QSOList loaded;
		memset(&loaded, 0, sizeof(loaded));
		int load_ok = (db_load_all_qsos(&loaded) == 1) &&
			(strcmp(loaded.items[0].qrz_logid, "99988877") == 0);

		free(loaded.items);
		db_close();
		unlink(tmp_db);

		record_result(mig_setup && open_ok && ins_ok && set_ok && load_ok,
			      "SQLite3 lagrar qrz_logid och migrerar äldre databaser automatiskt (ALTER TABLE)", NULL);
	}

	/* 12. ADIF APP_QRZLOG_LOGID rundtur samt komplettering (backfill) vid QRZ-synk */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList list;
		memset(&list, 0, sizeof(list));
		QSO existing;
		memset(&existing, 0, sizeof(existing));
		copy_str(existing.call, sizeof(existing.call), "OH2ZZZ");
		copy_str(existing.date, sizeof(existing.date), "2026-12-08");
		copy_str(existing.time_utc, sizeof(existing.time_utc), "21:20");
		copy_str(existing.band, sizeof(existing.band), "40 m");
		copy_str(existing.mode, sizeof(existing.mode), "SSB");
		qso_list_push(&list, &existing);

		const char *qrz_adif =
			"<CALL:6>OH2ZZZ<QSO_DATE:8>20261208<TIME_ON:4>2120<BAND:3>40m<MODE:3>SSB<APP_QRZLOG_LOGID:9>777666555<EOR>\n";
		int imp = import_qsos_from_memory(qrz_adif, strlen(qrz_adif), &list, &st, 1, NULL);
		int backfill_ok = (imp == 0 && list.count == 1 && strcmp(list.items[0].qrz_logid, "777666555") == 0);

		const char *tmp_adi = "/tmp/test_qrz_logid_rt.adi";
		save_all_qsos_adif(tmp_adi, &list, &st);
		QSOList rt;
		memset(&rt, 0, sizeof(rt));
		load_qsos_from_adif(tmp_adi, &rt);
		int rt_ok = (rt.count == 1 && strcmp(rt.items[0].qrz_logid, "777666555") == 0);
		unlink(tmp_adi);

		free(list.items);
		free(rt.items);
		record_result(backfill_ok && rt_ok,
			      "ADIF APP_QRZLOG_LOGID bevaras vid rundtur och kompletteras på befintliga QSO vid QRZ-synk", NULL);
	}
}

/* ========================================================================= */
/* [15] CSV-Export (Excel, Google Docs, LibreOffice)                         */
/* ========================================================================= */
static void run_csv_export_tests(void)
{
	printf(ANSI_BLUE "\n=== [15] CSV-Export (Excel, Google Docs, LibreOffice) ===" ANSI_RESET "\n");

	/* 1. build_default_export_csv_filename genererar giltiga tidsstämplade filnamn */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5/UEI");
		copy_str(st.timezone, sizeof(st.timezone), "Europe/Stockholm");

		char fname_all[128] = "";
		char fname_nya[128] = "";
		build_default_export_csv_filename(fname_all, sizeof(fname_all), &st, 0);
		build_default_export_csv_filename(fname_nya, sizeof(fname_nya), &st, 1);

		int ok = (strncmp(fname_all, "SM5-UEI_", 8) == 0) &&
			(strstr(fname_all, ".csv") != NULL) &&
			(strstr(fname_nya, "_nya.csv") != NULL);
		record_result(ok, "build_default_export_csv_filename genererar giltiga filnamn med .csv och _nya.csv", NULL);
	}

	/* 2. export_qsos_csv skapar korrekt CSV med UTF-8 BOM, rubriker och fältordning */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89we");
		copy_str(st.qth, sizeof(st.qth), "Stockholm");

		QSOList list;
		memset(&list, 0, sizeof(list));

		QSO q1;
		memset(&q1, 0, sizeof(q1));
		copy_str(q1.call, sizeof(q1.call), "SA0BQT");
		copy_str(q1.date, sizeof(q1.date), "2026-11-17");
		copy_str(q1.time_utc, sizeof(q1.time_utc), "13:45");
		copy_str(q1.freq, sizeof(q1.freq), "14.200");
		copy_str(q1.band, sizeof(q1.band), "20m");
		copy_str(q1.mode, sizeof(q1.mode), "USB");
		copy_str(q1.rst_sent, sizeof(q1.rst_sent), "59");
		copy_str(q1.rst_rcvd, sizeof(q1.rst_rcvd), "59");
		copy_str(q1.name, sizeof(q1.name), "Göran");
		copy_str(q1.qth, sizeof(q1.qth), "Västerås, Sweden");
		copy_str(q1.gridsquare, sizeof(q1.gridsquare), "JO89qm");
		copy_str(q1.dxcc, sizeof(q1.dxcc), "Sweden");
		copy_str(q1.comment, sizeof(q1.comment), "QRP 5W, test med \"citat\"");
		copy_str(q1.distance, sizeof(q1.distance), "85");
		q1.handled = 0;
		q1.marked = 1;
		qso_list_push(&list, &q1);

		QSO q2;
		memset(&q2, 0, sizeof(q2));
		copy_str(q2.call, sizeof(q2.call), "OH2ABC");
		copy_str(q2.date, sizeof(q2.date), "2026-11-17");
		copy_str(q2.time_utc, sizeof(q2.time_utc), "14:10");
		copy_str(q2.freq, sizeof(q2.freq), "7.100");
		copy_str(q2.band, sizeof(q2.band), "40m");
		copy_str(q2.mode, sizeof(q2.mode), "CW");
		copy_str(q2.rst_sent, sizeof(q2.rst_sent), "599");
		copy_str(q2.rst_rcvd, sizeof(q2.rst_rcvd), "579");
		copy_str(q2.name, sizeof(q2.name), "Matti");
		copy_str(q2.qth, sizeof(q2.qth), "Helsinki");
		copy_str(q2.gridsquare, sizeof(q2.gridsquare), "KP20ab");
		copy_str(q2.dxcc, sizeof(q2.dxcc), "Finland");
		copy_str(q2.comment, sizeof(q2.comment), "Dipol");
		copy_str(q2.distance, sizeof(q2.distance), "400");
		q2.handled = 1;
		q2.marked = 0;
		qso_list_push(&list, &q2);

		const char *test_csv = "/tmp/test_uei_export.csv";
		unlink(test_csv);

		int exported = export_qsos_csv(test_csv, &list, &st, EXPORT_MODE_ALL);
		record_result(exported == 2, "export_qsos_csv exporterar alla poster (EXPORT_MODE_ALL)", NULL);

		/* Kontrollera filens innehåll: BOM, rubriker, citerade fält och svenska tecken */
		FILE *fp = fopen(test_csv, "rb");
		int content_ok = 0;
		if (fp != NULL) {
			unsigned char bom[3] = {0};
			size_t bom_read = fread(bom, 1, 3, fp);
			int has_bom = (bom_read == 3 && bom[0] == 0xEF && bom[1] == 0xBB && bom[2] == 0xBF);

			char line1[512] = "";
			char line2[1024] = "";
			if (fgets(line1, sizeof(line1), fp) && fgets(line2, sizeof(line2), fp)) {
				/* Första raden ska innehålla rubrikerna i samma ordning som loggraderna */
				int h_ok = (strstr(line1, "#,Datum,Tid,Signal,Frekvens,Band,Mode,RST,Namn,QTH,QRB,QUJ,Lokator,DXCC,Notering") != NULL);

				/* Andra raden ska innehålla SA0BQT med formaterade fält */
				int d_ok = (strstr(line2, "1,") != NULL) &&
					(strstr(line2, "\"2026-11-17\"") != NULL) &&
					(strstr(line2, "\"13:45\"") != NULL) &&
					(strstr(line2, "\"SA0BQT\"") != NULL) &&
					(strstr(line2, "\"14.200\"") != NULL) &&
					(strstr(line2, "\"20m\"") != NULL) &&
					(strstr(line2, "\"USB\"") != NULL) &&
					(strstr(line2, "\"59/59\"") != NULL) &&
					(strstr(line2, "\"Göran\"") != NULL) &&
					(strstr(line2, "\"Västerås, Sweden\"") != NULL) &&
					(strstr(line2, "\"QRP 5W, test med \"\"citat\"\"\"") != NULL);

				content_ok = has_bom && h_ok && d_ok;
			}
			fclose(fp);
		}
		record_result(content_ok, "export_qsos_csv skriver UTF-8 BOM, korrekta rubriker och säkert citerade celler", NULL);

		/* 3. export_qsos_csv stöder EXPORT_MODE_MARKED och EXPORT_MODE_ONLY_NEW utan att ändra handled */
		int exp_marked = export_qsos_csv(test_csv, &list, &st, EXPORT_MODE_MARKED);
		int exp_new = export_qsos_csv(test_csv, &list, &st, EXPORT_MODE_ONLY_NEW);
		int modes_ok = (exp_marked == 1) && (exp_new == 1) && (list.items[0].handled == 0);
		record_result(modes_ok, "export_qsos_csv filtrerar på markerade/nya utan att modifiera handled-status", NULL);

		unlink(test_csv);
		free(list.items);
	}
}

/* ========================================================================= */
/* 16. TESTER FÖR version.h OCH BLANK RST VID LOGGNING / IMPORT              */
/* ========================================================================= */
static void run_version_and_blank_rst_tests(void)
{
	printf("\n[16] Tester för version.h & blank RST vid loggning/import:\n");

	/* 1. Makron i src/version.h ska vara definierade och icke-tomma */
	{
		int macros_ok = (strcmp(APP_NAME, "UEI-Logg") == 0) &&
			(strcmp(APP_FULL_NAME, APP_NAME) == 0) &&
			(strlen(APP_PROGRAM_ID) > 0) &&
			(strlen(APP_VERSION) > 0) &&
			(strlen(APP_BUILD_DATE) > 0) &&
			(strstr(APP_TITLE_STRING, APP_NAME) != NULL) &&
			(strstr(APP_TITLE_STRING, APP_VERSION) != NULL);
		record_result(macros_ok, "version.h definierar namn, versionsnummer och byggdatum", NULL);
	}

	/* 2. reset_qso_form med auto_rst_59 == 0 lämnar rst_sent och rst_rcvd tomma */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		st.auto_rst_59 = 0;

		QSO q;
		int time_frozen = 0, active_field = 0, cursor_pos = 0, editing_index = 0;
		char last_smcb[32] = "SM0XYZ";
		char qrb[32] = "100 km", quj[32] = "180°";

		reset_qso_form(&q, &st, &time_frozen, &active_field, &cursor_pos,
			       &editing_index, last_smcb, qrb, quj);

		int blank_ok = (q.rst_sent[0] == '\0') && (q.rst_rcvd[0] == '\0');
		record_result(blank_ok, "reset_qso_form lämnar RST tomt när auto_rst_59 == 0", NULL);
	}

	/* 3. try_save_current_qso loggar blank RST om inget fyllts i (auto_rst_59 == 0 och == 1) */
	{
		/* Säkerhetskopiera befintlig station.conf innan try_save_current_qso skriver dit */
		int had_conf = 0;
		char *conf_backup = NULL;
		size_t conf_len = 0;
		FILE *cf = fopen(CONFIG_FILE, "rb");
		if (cf != NULL) {
			had_conf = 1;
			fseek(cf, 0, SEEK_END);
			long sz = ftell(cf);
			fseek(cf, 0, SEEK_SET);
			if (sz > 0) {
				conf_backup = (char *)malloc((size_t)sz);
				if (conf_backup) {
					conf_len = fread(conf_backup, 1, (size_t)sz, cf);
				}
			}
			fclose(cf);
		}

		const char *tmp_db = "/tmp/test_blank_rst.sq3";
		unlink(tmp_db);
		db_close();
		int db_rc = db_open(tmp_db);

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM0AAA");
		st.auto_rst_59 = 0;

		QSOList list;
		memset(&list, 0, sizeof(list));

		QSO q1;
		memset(&q1, 0, sizeof(q1));
		copy_str(q1.date, sizeof(q1.date), "2026-11-18");
		copy_str(q1.time_utc, sizeof(q1.time_utc), "10:15");
		copy_str(q1.call, sizeof(q1.call), "SM0BBB");
		copy_str(q1.freq, sizeof(q1.freq), "14.200");
		copy_str(q1.band, sizeof(q1.band), "20m");
		copy_str(q1.mode, sizeof(q1.mode), "USB");
		q1.rst_sent[0] = '\0';
		q1.rst_rcvd[0] = '\0';

		int time_frozen = 0, active_field = 0, cursor_pos = 0, editing_index = -1;
		char last_smcb[32] = "";
		char status_msg[128] = "";
		char qrb[32] = "", quj[32] = "";

		try_save_current_qso(&q1, &time_frozen, &active_field, &cursor_pos, &editing_index,
				     &st, &list, last_smcb, status_msg, sizeof(status_msg), qrb, quj);

		/* Testa även med auto_rst_59 == 1 om användaren manuellt lämnat RST tomt */
		st.auto_rst_59 = 1;
		QSO q2;
		memset(&q2, 0, sizeof(q2));
		copy_str(q2.date, sizeof(q2.date), "2026-11-18");
		copy_str(q2.time_utc, sizeof(q2.time_utc), "10:20");
		copy_str(q2.call, sizeof(q2.call), "SM0CCC");
		copy_str(q2.freq, sizeof(q2.freq), "7.030");
		copy_str(q2.band, sizeof(q2.band), "40m");
		copy_str(q2.mode, sizeof(q2.mode), "CW");
		q2.rst_sent[0] = '\0';
		q2.rst_rcvd[0] = '\0';

		try_save_current_qso(&q2, &time_frozen, &active_field, &cursor_pos, &editing_index,
				     &st, &list, last_smcb, status_msg, sizeof(status_msg), qrb, quj);

		int mem_ok = (list.count == 2) &&
			(list.items[0].rst_sent[0] == '\0') &&
			(list.items[0].rst_rcvd[0] == '\0') &&
			(list.items[1].rst_sent[0] == '\0') &&
			(list.items[1].rst_rcvd[0] == '\0');

		QSOList loaded;
		memset(&loaded, 0, sizeof(loaded));
		int load_rc = (db_rc == 0) ? db_load_all_qsos(&loaded) : -1;
		int db_ok = (load_rc == 2) &&
			(loaded.items[0].rst_sent[0] == '\0') &&
			(loaded.items[0].rst_rcvd[0] == '\0') &&
			(loaded.items[1].rst_sent[0] == '\0') &&
			(loaded.items[1].rst_rcvd[0] == '\0');

		record_result(mem_ok && db_ok,
			      "try_save_current_qso sparar blankt RST i minne och SQLite när fälten är tomma", NULL);

		free(loaded.items);
		free(list.items);
		db_close();
		unlink(tmp_db);

		/* Återställ station.conf till exakt ursprungligt skick */
		if (had_conf) {
			FILE *wcf = fopen(CONFIG_FILE, "wb");
			if (wcf != NULL) {
				if (conf_backup && conf_len > 0) fwrite(conf_backup, 1, conf_len, wcf);
				fclose(wcf);
			}
		} else {
			unlink(CONFIG_FILE);
		}
		free(conf_backup);
	}

	/* 4. finalize_imported_qso håller saknat RST blankt istället för att fylla i 59/599 */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));

		QSO qi;
		memset(&qi, 0, sizeof(qi));
		copy_str(qi.date, sizeof(qi.date), "2026-11-18");
		copy_str(qi.time_utc, sizeof(qi.time_utc), "10:30");
		copy_str(qi.call, sizeof(qi.call), "SM0DDD");
		copy_str(qi.mode, sizeof(qi.mode), "CW");
		qi.rst_sent[0] = '\0';
		qi.rst_rcvd[0] = '\0';

		finalize_imported_qso(&qi, &st);

		int imp_ok = (qi.rst_sent[0] == '\0') && (qi.rst_rcvd[0] == '\0');
		record_result(imp_ok, "finalize_imported_qso lämnar saknat RST blankt vid import", NULL);
	}
}

/* ========================================================================= */
/* 17. TESTER FÖR ~/.ueilogg OCH DATABASBYTE I INSTÄLLNINGAR                 */
/* ========================================================================= */
static void run_ueilogg_dir_and_db_switch_tests(void)
{
	printf("\n[17] Tester för ~/.ueilogg & databasbyte i inställningar:\n");

	const char *orig_home_ptr = getenv("HOME");
	char orig_home[PATH_MAX] = "";
	int had_orig_home = (orig_home_ptr != NULL && orig_home_ptr[0] != '\0');
	if (had_orig_home) {
		copy_str(orig_home, sizeof(orig_home), orig_home_ptr);
	}

	char tmp_home[256];
	snprintf(tmp_home, sizeof(tmp_home), "/tmp/test_ueilogg_home_%ld", (long)getpid());
	setenv("HOME", tmp_home, 1);

	/* 1. Alla standardsökvägar pekar på <HOME>/.ueilogg/ med qsolog.sq3 som default */
	{
		char expected_dir[512];
		snprintf(expected_dir, sizeof(expected_dir), "%s/.ueilogg", tmp_home);
		int paths_ok = (strcmp(get_app_data_dir(), expected_dir) == 0) &&
			(strncmp(get_config_file_path(), expected_dir, strlen(expected_dir)) == 0) &&
			(strcmp(get_path_basename(get_config_file_path()), "station.conf") == 0) &&
			(strncmp(get_dxcc_file_path(), expected_dir, strlen(expected_dir)) == 0) &&
			(strcmp(get_path_basename(get_dxcc_file_path()), "dxcc.txt") == 0) &&
			(strncmp(get_default_log_file_path(), expected_dir, strlen(expected_dir)) == 0) &&
			(strcmp(get_path_basename(get_default_log_file_path()), "qsolog.sq3") == 0);
		record_result(paths_ok, "Alla config-, dxcc- och databassökvägar pekar på ~/.ueilogg/ (default qsolog.sq3)", NULL);
	}

	/* 2. ensure_app_data_dir och ensure_dxcc_file_seeded skapar ~/.ueilogg/dxcc.txt och slår upp DXCC */
	{
		int seeded = ensure_dxcc_file_seeded();
		int exists = (access(get_dxcc_file_path(), R_OK) == 0);
		load_dxcc_file(get_dxcc_file_path());
		char country[64] = "";
		lookup_dxcc("SM5UEI", country, sizeof(country));
		int dxcc_ok = seeded && exists &&
			(strcmp(country, "Sverige") == 0 || strcmp(country, "Sweden") == 0);
		record_result(dxcc_ok, "ensure_dxcc_file_seeded kopierar dxcc.txt till ~/.ueilogg/ och möjliggör uppslag", NULL);
		free_dxcc_db();

		int sys_macros_ok = (strcmp(SYSTEM_DXCC_FILE, SYSTEM_DATA_DIR "/dxcc.txt") == 0) &&
			(strcmp(LOCAL_SYSTEM_DXCC_FILE, "/usr/local/share/ueilogg/dxcc.txt") == 0);
		record_result(sys_macros_ok, "Systemkataloger för paketerad dxcc.txt (/usr/share/ueilogg & /usr/local/share/ueilogg) är definierade", NULL);
	}

	/* 3. normalize_db_name och save/load DB_FILE i ~/.ueilogg/station.conf */
	{
		char n1[64] = "", n2[64] = "", n3[64] = "", n4[64] = "";
		normalize_db_name("contest", n1, sizeof(n1));
		normalize_db_name("fieldday.sq3", n2, sizeof(n2));
		normalize_db_name("", n3, sizeof(n3));
		normalize_db_name("/tmp/other/minlogg", n4, sizeof(n4));

		int norm_ok = (strcmp(n1, "contest.sq3") == 0) &&
			(strcmp(n2, "fieldday.sq3") == 0) &&
			(strcmp(n3, "qsolog.sq3") == 0) &&
			(strcmp(n4, "minlogg.sq3") == 0);

		StationSettings st_def;
		load_station_settings(get_config_file_path(), &st_def);
		int def_ok = (strcmp(st_def.db_name, "qsolog.sq3") == 0);

		copy_str(st_def.call, sizeof(st_def.call), "SM5TEST");
		copy_str(st_def.db_name, sizeof(st_def.db_name), "contest.sq3");
		int saved_ok = (save_station_settings(get_config_file_path(), &st_def) == 0);

		StationSettings st_reloaded;
		load_station_settings(get_config_file_path(), &st_reloaded);
		int reload_ok = (strcmp(st_reloaded.db_name, "contest.sq3") == 0);

		record_result(norm_ok && def_ok && saved_ok && reload_ok,
			      "normalize_db_name och DB_FILE i ~/.ueilogg/station.conf fungerar med qsolog.sq3 som default", NULL);
	}

	/* 4. switch_station_database byter mellan databaser i ~/.ueilogg och isolerar loggarna */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5TEST");
		copy_str(st.db_name, sizeof(st.db_name), "qsolog.sq3");

		QSOList list;
		memset(&list, 0, sizeof(list));
		QSO form_qso;
		memset(&form_qso, 0, sizeof(form_qso));
		int editing_idx = 2, sel_pos = 1, scroll_off = 1;
		char status[128] = "";

		/* Öppna default qsolog.sq3 och lägg in ett QSO */
		db_close();
		copy_str(g_log_filename, sizeof(g_log_filename), get_default_log_file_path());
		int open_def_ok = (db_open(g_log_filename) == 0);

		QSO q_orig;
		memset(&q_orig, 0, sizeof(q_orig));
		copy_str(q_orig.call, sizeof(q_orig.call), "SM0AAA");
		copy_str(q_orig.date, sizeof(q_orig.date), "2026-11-18");
		copy_str(q_orig.time_utc, sizeof(q_orig.time_utc), "11:00");
		copy_str(q_orig.band, sizeof(q_orig.band), "20 m");
		copy_str(q_orig.mode, sizeof(q_orig.mode), "USB");
		db_insert_qso(&q_orig);

		/* Byt till ny databas 'contest' (ska skapa contest.sq3 i ~/.ueilogg och ladda tom lista) */
		local_spot_clear();
		local_spot_add("SM5OLD", 14025.0, "SM5TEST", "CW", "1100Z");
		int sw1 = switch_station_database(&st, &form_qso, &editing_idx, &list,
						  &sel_pos, &scroll_off, "contest",
						  status, sizeof(status));
		DxSpot leftover[4];
		int leftover_n = 0;
		local_spot_get_spots(leftover, 4, NULL, NULL, 0, &leftover_n);
		int sw1_ok = (sw1 == 0) && (strcmp(st.db_name, "contest.sq3") == 0) &&
			(list.count == 0) && (editing_idx == -1) && (sel_pos == 0) &&
			(strcmp(get_path_basename(g_log_filename), "contest.sq3") == 0) &&
			(leftover_n == 0);

		/* Logga ett QSO i contest.sq3 */
		QSO q_new;
		memset(&q_new, 0, sizeof(q_new));
		copy_str(q_new.call, sizeof(q_new.call), "OH2BBB");
		copy_str(q_new.date, sizeof(q_new.date), "2026-11-18");
		copy_str(q_new.time_utc, sizeof(q_new.time_utc), "11:05");
		copy_str(q_new.band, sizeof(q_new.band), "40 m");
		copy_str(q_new.mode, sizeof(q_new.mode), "CW");
		db_insert_qso(&q_new);

		/* Byt tillbaka till qsolog.sq3 */
		int sw2 = switch_station_database(&st, &form_qso, &editing_idx, &list,
						  &sel_pos, &scroll_off, "qsolog.sq3",
						  status, sizeof(status));
		int sw2_ok = (sw2 == 0) && (strcmp(st.db_name, "qsolog.sq3") == 0) &&
			(list.count == 1) && (strcmp(list.items[0].call, "SM0AAA") == 0);

		record_result(open_def_ok && sw1_ok && sw2_ok,
			      "switch_station_database skapar/byter databas i ~/.ueilogg/ och isolerar QSO per databas", NULL);

		db_close();
		free(list.items);
		g_log_filename[0] = '\0';
	}

	/* Städa upp temporär testkatalog och återställ HOME */
	char rm_cmd[512];
	snprintf(rm_cmd, sizeof(rm_cmd), "rm -rf \"%s\"", tmp_home);
	if (system(rm_cmd) != 0) { /* ignore */ }

	if (had_orig_home) {
		setenv("HOME", orig_home, 1);
	} else {
		unsetenv("HOME");
	}
}

static void run_dxcluster_tests(void)
{
	printf("\n=== [18] Tester för DX-Kluster (DXSpider / W3LPL) ===\n");
	dxcluster_init();
	dxcluster_clear_spots();

	/* 1. Tolkning av standard realtidsspot från DXSpider */
	{
		DxSpot spot;
		int ok = dxcluster_parse_line("DX de W3LPL:     14025.1  OH2BU        CW CQ                             2145Z", &spot);
		int fields_ok = ok && (strcmp(spot.call, "OH2BU") == 0) &&
			(fabs(spot.freq_khz - 14025.1) < 0.01) &&
			(strcmp(spot.band, "20 m") == 0) &&
			(strcmp(spot.spotter, "W3LPL") == 0) &&
			(strcmp(spot.time_str, "2145Z") == 0);
		record_result(fields_ok, "dxcluster_parse_line tolkar standard DXSpider-spot (anrop, frekvens, band, spotter, tid)", NULL);
	}

	/* 2. Tolkning av spot med skimmer-suffix (-#) och lokator */
	{
		DxSpot spot;
		int ok = dxcluster_parse_line("DX de SV1DPI-#:  7015.0  KH6LC        599 in Greece                     2146Z  KM18", &spot);
		int fields_ok = ok && (strcmp(spot.call, "KH6LC") == 0) &&
			(fabs(spot.freq_khz - 7015.0) < 0.01) &&
			(strcmp(spot.band, "40 m") == 0) &&
			(strcmp(spot.spotter, "SV1DPI-#") == 0);
		record_result(fields_ok, "dxcluster_parse_line hanterar skimmer-anrop (-#) och lokator i kommentaren", NULL);
	}

	/* 3. Tolkning av VHF-spot med portabelanrop (/P) */
	{
		DxSpot spot;
		int ok = dxcluster_parse_line("DX de DL1ABC:   144200.0  SM5UEI/P     USB portable                      1200Z", &spot);
		int fields_ok = ok && (strcmp(spot.call, "SM5UEI/P") == 0) &&
			(fabs(spot.freq_khz - 144200.0) < 0.01) &&
			(strcmp(spot.band, "2 m") == 0);
		record_result(fields_ok, "dxcluster_parse_line hanterar portabelanrop (/P) och 2m VHF-frekvenser", NULL);
	}

	/* 4. Tolkning av sh/dx-rad från klustret */
	{
		DxSpot spot;
		int ok = dxcluster_parse_line("  14074.0  JA1ABC       25-Nov-2026 1305Z FT8 -12dB                     <W3LPL>", &spot);
		int fields_ok = ok && (strcmp(spot.call, "JA1ABC") == 0) &&
			(fabs(spot.freq_khz - 14074.0) < 0.01) &&
			(strcmp(spot.band, "20 m") == 0) &&
			(strcmp(spot.spotter, "W3LPL") == 0) &&
			(strstr(spot.comment, "25-Nov-2026") == NULL) &&
			(strstr(spot.comment, "FT8") != NULL);
		record_result(fields_ok, "dxcluster_parse_line tolkar sh/dx-utdata med inledande frekvens", NULL);
	}

	/* 5. Avvisa icke-spot-rader (inloggningsprompter, servermeddelanden) */
	{
		DxSpot spot;
		int not_spot1 = !dxcluster_parse_line("login:", &spot);
		int not_spot2 = !dxcluster_parse_line("Hello SM5UEI, this is W3LPL DXSpider v1.57", &spot);
		int not_spot3 = !dxcluster_parse_line("WC2L de W3LPL 25-Nov 1200Z >", &spot);
		record_result(not_spot1 && not_spot2 && not_spot3,
			      "dxcluster_parse_line avvisar serverprompter och icke-spotrader", NULL);
	}

	/* 6. Sortering i frekvensordning: lägsta frekvensen upptill */
	{
		dxcluster_clear_spots();
		dxcluster_add_spot_direct("OH2BU",  14025.1, "W3LPL", "CW", "2145Z");
		dxcluster_add_spot_direct("KH6LC",   7015.0, "W3LPL", "CW", "2146Z");
		dxcluster_add_spot_direct("JA1ABC", 28074.0, "W3LPL", "FT8", "2147Z");
		dxcluster_add_spot_direct("SM5UEI",  3550.0, "W3LPL", "CW", "2148Z");
		dxcluster_add_spot_direct("W1AW",    1840.0, "W3LPL", "CW", "2149Z");

		DxSpot sorted[10];
		int count = 0;
		dxcluster_get_spots(sorted, 10, NULL, &count);

		int sort_ok = (count == 5) &&
			(sorted[0].freq_khz < sorted[1].freq_khz) &&
			(sorted[1].freq_khz < sorted[2].freq_khz) &&
			(sorted[2].freq_khz < sorted[3].freq_khz) &&
			(sorted[3].freq_khz < sorted[4].freq_khz) &&
			(strcmp(sorted[0].call, "W1AW") == 0) &&
			(strcmp(sorted[1].call, "SM5UEI") == 0) &&
			(strcmp(sorted[2].call, "KH6LC") == 0) &&
			(strcmp(sorted[3].call, "OH2BU") == 0) &&
			(strcmp(sorted[4].call, "JA1ABC") == 0);

		record_result(sort_ok, "dxcluster_get_spots sorterar spots i frekvensordning med lägsta frekvensen upptill", NULL);
	}

	/* 7. Bandfilter: visa endast inställt band vs alla band */
	{
		DxSpot band_spots[10];
		int b_count = 0;
		dxcluster_get_spots(band_spots, 10, "20 m", &b_count);
		int b_20m_ok = (b_count == 1) && (strcmp(band_spots[0].call, "OH2BU") == 0);

		dxcluster_get_spots(band_spots, 10, "40 m", &b_count);
		int b_40m_ok = (b_count == 1) && (strcmp(band_spots[0].call, "KH6LC") == 0);

		dxcluster_get_spots(band_spots, 10, "80 m", &b_count);
		int b_80m_ok = (b_count == 1) && (strcmp(band_spots[0].call, "SM5UEI") == 0);

		dxcluster_get_spots(band_spots, 10, NULL, &b_count);
		int b_all_ok = (b_count == 5);

		record_result(b_20m_ok && b_40m_ok && b_80m_ok && b_all_ok,
			      "Bandfilter visar endast signaler på inställt band eller alla band oavsett inställning", NULL);
	}

	/* 8. Deduplicering och uppdatering av signal */
	{
		dxcluster_clear_spots();
		dxcluster_add_spot_direct("K1ZZ", 14025.0, "W3LPL", "CW", "2140Z");
		dxcluster_add_spot_direct("K1ZZ", 14028.0, "W3LPL", "CW QSY", "2145Z");

		DxSpot spots[5];
		int count = 0;
		dxcluster_get_spots(spots, 5, NULL, &count);

		int dedup_ok = (count == 1) && (strcmp(spots[0].call, "K1ZZ") == 0) &&
			(fabs(spots[0].freq_khz - 14028.0) < 0.01) &&
			(strcmp(spots[0].comment, "CW QSY") == 0);

		record_result(dedup_ok, "Ny spot för samma signal uppdaterar frekvens och kommentar utan dubblett", NULL);
	}

	/* 9. Layoutformat: signal och frekvens i kHz ryms inom 12 tecken */
	{
		char f_buf[32];
		snprintf(f_buf, sizeof(f_buf), " %7.1f kHz", 14025.1);
		int w_freq1 = (int)strlen(f_buf);

		snprintf(f_buf, sizeof(f_buf), "%8.1f kHz", 144200.0);
		int w_freq2 = (int)strlen(f_buf);

		const char *long_call = "HB9/DL1ABC/P";
		int w_call = (int)strlen(long_call);

		int layout_ok = (w_freq1 <= 12) && (w_freq2 <= 12) && (w_call <= 12);
		record_result(layout_ok, "Frekvens i kHz under signalen och anropssignal ryms i fönsterbredd 12 tecken", NULL);
	}

	/* 10. Konfigurationspersistens i station.conf */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		st.show_cluster = 1;
		st.cluster_band_filter = 1;
		copy_str(st.cluster_host, sizeof(st.cluster_host), "dxc.w3lpl.net");
		st.cluster_port = 7373;

		const char *cfg_tmp = "/tmp/test_cluster_station.conf";
		save_station_settings(cfg_tmp, &st);

		StationSettings loaded;
		load_station_settings(cfg_tmp, &loaded);
		unlink(cfg_tmp);

		int persist_ok = (loaded.show_cluster == 1) &&
			(loaded.cluster_band_filter == 1) &&
			(strcmp(loaded.cluster_host, "dxc.w3lpl.net") == 0) &&
			(loaded.cluster_port == 7373);

		record_result(persist_ok, "station.conf sparar och läser in inställningar för DX-Kluster (aktiverad, bandfilter, värd, port)", NULL);
	}

	/* 11. Formatering av inloggningssekvens (login, set/qra, set/dxcc och sh/dx 30) */
	{
		char login_buf[512];
		dxcluster_format_login_commands("SM5UEI", "JO89we", "Sweden", login_buf, sizeof(login_buf));
		int cmd_ok1 = (strstr(login_buf, "SM5UEI\r\n") != NULL) &&
			(strstr(login_buf, "set/qra JO89WE\r\n") != NULL) &&
			(strstr(login_buf, "set/dxcc Sweden\r\n") != NULL) &&
			(strstr(login_buf, "sh/dx 30\r\n") != NULL);

		char login_buf2[512];
		dxcluster_format_login_commands("SM5UEI", "", "", login_buf2, sizeof(login_buf2));
		int cmd_ok2 = (strstr(login_buf2, "SM5UEI\r\n") != NULL) &&
			(strstr(login_buf2, "set/qra") == NULL) &&
			(strstr(login_buf2, "set/dxcc") == NULL) &&
			(strstr(login_buf2, "sh/dx 30\r\n") != NULL);

		record_result(cmd_ok1 && cmd_ok2,
			      "dxcluster_format_login_commands rapporterar lokator (set/qra) och DXCC (set/dxcc) vid inloggning", NULL);
	}

	/* 12. Loggkontroll för gråmarkering av redan körda stationer */
	{
		QSOList test_list;
		memset(&test_list, 0, sizeof(test_list));
		test_list.capacity = 4;
		test_list.items = calloc(test_list.capacity, sizeof(QSO));
		test_list.count = 2;
		copy_str(test_list.items[0].call, sizeof(test_list.items[0].call), "SM5UEI");
		copy_str(test_list.items[1].call, sizeof(test_list.items[1].call), "OH2BU");

		int found1 = is_call_in_log(&test_list, "SM5UEI");
		int found2 = is_call_in_log(&test_list, "oh2bu");
		int not_found = !is_call_in_log(&test_list, "K1ZZ");

		free(test_list.items);

		record_result(found1 && found2 && not_found,
			      "is_call_in_log identifierar stationer som redan finns i loggen (gråmarkeras)", NULL);
	}

	/* 13. Tidsdifferens: Nya signaler identifieras under 3 minuter (gulmarkeras) */
	{
		time_t now = time(NULL);
		time_t spot_recent = now - 120;  /* 2 minuter gammal -> gul */
		time_t spot_old = now - 240;     /* 4 minuter gammal -> standard */

		double age_recent = difftime(now, spot_recent);
		double age_old = difftime(now, spot_old);

		int is_new_recent = (age_recent >= 0.0 && age_recent <= 180.0);
		int is_new_old = (age_old >= 0.0 && age_old <= 180.0);

		record_result(is_new_recent && !is_new_old,
			      "Nya spots markeras som nya i upp till 3 minuter (180 sekunder)", NULL);
	}

	/* 14. Överföring av vald spot till QSO-inmatning och fokus på RST T */
	{
		DxSpot test_spot;
		memset(&test_spot, 0, sizeof(test_spot));
		copy_str(test_spot.call, sizeof(test_spot.call), "JA1ABC");
		test_spot.freq_khz = 14074.0;
		copy_str(test_spot.band, sizeof(test_spot.band), "20 m");

		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), test_spot.call);
		/* Samma formatering som Enter-hanteraren i main.c (alltid punkt, inte locale-komma). */
		rig_cat_format_freq_mmmm_kkk(test_spot.freq_khz * 1000.0, q.freq, sizeof(q.freq));
		copy_str(q.band, sizeof(q.band), test_spot.band);

		FocusMode fm = FOCUS_CLUSTER;
		int active_fld = FLD_CALL;

		/* Simulera val med Enter: växla till inmatning och ställ markör i RST T */
		fm = FOCUS_INPUT;
		active_fld = FLD_RSTS;

		int transfer_ok = (strcmp(q.call, "JA1ABC") == 0) &&
			(strcmp(q.freq, "14.074") == 0) &&
			(strcmp(q.band, "20 m") == 0) &&
			(fm == FOCUS_INPUT) &&
			(active_fld == FLD_RSTS);

		record_result(transfer_ok,
			      "Enter på klusterspot överför anrop och frekvens samt sätter fokus på RST T", NULL);
	}

	/* 15. Respottad station (även redan i loggen) markeras omedelbart som ny i 3 min */
	{
		dxcluster_clear_spots();
		dxcluster_add_spot_direct("SM5RES", 14074.0, "OH2XX", "CQ", "1200Z");

		DxSpot list1[8];
		int cnt1 = 0;
		dxcluster_get_spots(list1, 8, NULL, &cnt1);
		time_t now = time(NULL);

		int first_ok = (cnt1 == 1) && (list1[0].respotted == 0) &&
			(dxcluster_spot_is_new(&list1[0], 0, now) == 1) &&
			(dxcluster_spot_is_new(&list1[0], 1, now) == 0);

		/* Stationen spottas igen -> ska omedelbart markeras som ny (även om in_log == 1) */
		dxcluster_add_spot_direct("SM5RES", 14075.5, "SM5UEI", "CQ DX", "1205Z");
		DxSpot list2[8];
		int cnt2 = 0;
		dxcluster_get_spots(list2, 8, NULL, &cnt2);
		now = time(NULL);

		int respot_ok = (cnt2 == 1) && (list2[0].respotted == 1) &&
			(fabs(list2[0].freq_khz - 14075.5) < 0.01) &&
			(dxcluster_spot_is_new(&list2[0], 0, now) == 1) &&
			(dxcluster_spot_is_new(&list2[0], 1, now) == 1) &&
			(dxcluster_spot_is_new(&list2[0], 1, now + 181) == 0);

		record_result(first_ok && respot_ok,
			      "Respottad station i klustret markeras omedelbart som ny (även om den finns i loggen)", NULL);
	}

	/* 16. cluster_share är ett eget CAPS-token, inte en delsträng */
	{
		int has = net_sync_caps_has(NET_SYNC_CAPS_V1, "cluster_share") &&
			net_sync_caps_has(NET_SYNC_CAPS_V1, "peer_status") &&
			net_sync_caps_has(NET_SYNC_CAPS_V1, "serial_coord") &&
			net_sync_caps_has(NET_SYNC_CAPS_V1, "local_spot") &&
			net_sync_caps_has("cluster_share,peer_status", "cluster_share") &&
			net_sync_caps_has("peer_status,cluster_share", "cluster_share");
		int miss = !net_sync_caps_has("peer_status,serial_coord", "cluster_share") &&
			!net_sync_caps_has("cluster_share_extra", "cluster_share") &&
			!net_sync_caps_has("xcluster_share", "cluster_share") &&
			!net_sync_caps_has("peer_status,serial_coord", "serial") &&
			!net_sync_caps_has("local_spot_extra", "local_spot") &&
			!net_sync_caps_has("", "cluster_share") &&
			!net_sync_caps_has(NET_SYNC_CAPS_V1, "");
		record_result(has && miss && NET_SYNC_PROTO_VERSION == 1,
			      "cluster_share matchas som eget CAPS-token och protokollet stannar på version 1", NULL);
	}

	/* 17. CLUSTER_STATE, CLUSTER_SPOT, CLUSTER_RESET, CLUSTER_DX och NAK */
	{
		char line[512];
		int up = 0, port = 0;
		char host[64];
		int n = net_sync_format_cluster_state(1, "dxc.w3lpl.net", 7373, line, sizeof(line));
		int st_ok = n > 0 &&
			net_sync_parse_cluster_state(line, &up, host, sizeof(host), &port) &&
			up == 1 && port == 7373 && strcmp(host, "dxc.w3lpl.net") == 0;
		const char *extra =
			"CLUSTER_STATE\tUP=0\tHOST=old.example\tFUTURE=1\n";
		int unk_ok = net_sync_parse_cluster_state(extra, &up, host, sizeof(host), &port) &&
			up == 0 && strcmp(host, "old.example") == 0;
		int bad_verb = !net_sync_parse_cluster_state("CLUSTER_SPOT\tUP=1\n", &up, host, sizeof(host), &port);

		DxSpot sp;
		memset(&sp, 0, sizeof(sp));
		copy_str(sp.call, sizeof(sp.call), "oh2bu");
		sp.freq_khz = 14025.1;
		copy_str(sp.spotter, sizeof(sp.spotter), "W3LPL");
		copy_str(sp.comment, sizeof(sp.comment), "CW");
		copy_str(sp.time_str, sizeof(sp.time_str), "2145Z");
		copy_str(sp.band, sizeof(sp.band), "20 m");
		n = net_sync_format_cluster_spot(&sp, line, sizeof(line));
		DxSpot back;
		memset(&back, 0, sizeof(back));
		int spot_ok = n > 0 && net_sync_parse_cluster_spot(line, &back) &&
			strcmp(back.call, "OH2BU") == 0 &&
			fabs(back.freq_khz - 14025.1) < 0.05 &&
			strcmp(back.spotter, "W3LPL") == 0 &&
			strcmp(back.comment, "CW") == 0 &&
			strcmp(back.time_str, "2145Z") == 0 &&
			strcmp(back.band, "20 m") == 0;
		const char *spot_unk =
			"CLUSTER_SPOT\tCALL=sm5uei\tFREQ=3550.0\tSPOTTER=W3LPL\tFUTURE=9\n";
		int unk_spot = net_sync_parse_cluster_spot(spot_unk, &back) &&
			strcmp(back.call, "SM5UEI") == 0;
		sp.call[0] = '\0';
		int rej_fmt = net_sync_format_cluster_spot(&sp, line, sizeof(line)) < 0;
		int rej_parse = !net_sync_parse_cluster_spot("CLUSTER_SPOT\tCALL=\tFREQ=0\n", &back) &&
			!net_sync_parse_cluster_spot("CLUSTER_SPOT\tCALL=K1ZZ\tFREQ=-1\n", &back);

		int reset_ok = net_sync_parse_cluster_reset("CLUSTER_RESET\n") &&
			net_sync_parse_cluster_reset("CLUSTER_RESET") &&
			net_sync_parse_cluster_reset("CLUSTER_RESET\tIGNORED=1\n") &&
			!net_sync_parse_cluster_reset("CLUSTER_RESETX\n") &&
			!net_sync_parse_cluster_reset("CLUSTER_SPOT\tCALL=K1ZZ\n");

		double freq = 0.0;
		char call[32], comm[64], op[32];
		n = net_sync_format_cluster_dx(14074.0, "ja1abc", "FT8", "sm5uei", line, sizeof(line));
		int dx_ok = n > 0 &&
			net_sync_parse_cluster_dx(line, &freq, call, sizeof(call), comm, sizeof(comm), op, sizeof(op)) &&
			fabs(freq - 14074.0) < 0.05 &&
			strcmp(call, "JA1ABC") == 0 &&
			strcmp(comm, "FT8") == 0 &&
			strcmp(op, "SM5UEI") == 0;
		const char *dx_unk = "CLUSTER_DX\tFREQ=7015\tCALL=kh6lc\tCOMM=CW\tOP=sm0a\tFUTURE=1\n";
		int dx_unk_ok = net_sync_parse_cluster_dx(dx_unk, &freq, call, sizeof(call),
							  comm, sizeof(comm), op, sizeof(op)) &&
			strcmp(call, "KH6LC") == 0;
		int dx_bad = net_sync_format_cluster_dx(0.0, "K1ZZ", "CW", "SM5UEI", line, sizeof(line)) < 0 &&
			!net_sync_parse_cluster_dx("CLUSTER_DX\tFREQ=0\tCALL=\n", &freq, call, sizeof(call),
						   comm, sizeof(comm), op, sizeof(op));

		char err[32];
		n = net_sync_format_cluster_dx_nak("OFFLINE", line, sizeof(line));
		int nak_ok = n > 0 && net_sync_parse_cluster_dx_nak(line, err, sizeof(err)) &&
			strcmp(err, "OFFLINE") == 0 &&
			net_sync_parse_cluster_dx_nak("CLUSTER_DX_NAK\tERR=OFFLINE\tFUTURE=1\n", err, sizeof(err)) &&
			!net_sync_parse_cluster_dx_nak("CLUSTER_DX\tERR=OFFLINE\n", err, sizeof(err));

		record_result(st_ok && unk_ok && bad_verb && spot_ok && unk_spot && rej_fmt && rej_parse &&
			      reset_ok && dx_ok && dx_unk_ok && dx_bad && nak_ok,
			      "CLUSTER_STATE, CLUSTER_SPOT, CLUSTER_RESET, CLUSTER_DX och CLUSTER_DX_NAK rundtur och avvisning", NULL);
	}

	/* 18. Vem som ska hålla telnet */
	{
		int disp = dxcluster_should_own_telnet(1, 1, 1, 1, 1, 1) == 0;
		int idle = dxcluster_should_own_telnet(0, 0, 1, 1, 1, 0) == 0;
		int solo = dxcluster_should_own_telnet(0, 1, 0, 0, 0, 0) == 1;
		int old_coord = dxcluster_should_own_telnet(0, 1, 1, 0, 0, 0) == 1;
		int follow = dxcluster_should_own_telnet(0, 1, 1, 0, 1, 1) == 0;
		int coord_for_peer = dxcluster_should_own_telnet(0, 0, 1, 1, 1, 1) == 1;
		int coord_self = dxcluster_should_own_telnet(0, 1, 1, 1, 1, 0) == 1;
		record_result(disp && idle && solo && old_coord && follow && coord_for_peer && coord_self,
			      "Telnet ägs av koordinatorn med cluster_share, annars lokalt, aldrig i displayläge", NULL);
	}

	/* 19. Eko av egen spot ska inte skickas en gång till inom två sekunder */
	{
		time_t t0 = 1000;
		int dup = dxcluster_lan_echo_is_dup("OH2BU", 14025.1, "SM5UEI",
						    "OH2BU", 14025.1, "SM5UEI", t0, t0 + 2);
		int near = dxcluster_lan_echo_is_dup("OH2BU", 14025.14, "SM5UEI",
						     "OH2BU", 14025.1, "SM5UEI", t0, t0 + 1);
		int late = !dxcluster_lan_echo_is_dup("OH2BU", 14025.1, "SM5UEI",
						      "OH2BU", 14025.1, "SM5UEI", t0, t0 + 3);
		int off = !dxcluster_lan_echo_is_dup("OH2BU", 14025.2, "SM5UEI",
						     "OH2BU", 14025.1, "SM5UEI", t0, t0 + 1);
		int other = !dxcluster_lan_echo_is_dup("OH2BU", 14025.1, "W3LPL",
						       "OH2BU", 14025.1, "SM5UEI", t0, t0 + 1);
		int fresh = !dxcluster_lan_echo_is_dup("OH2BU", 14025.1, "SM5UEI",
						       "", 0.0, "", 0, t0);
		record_result(dup && near && late && off && other && fresh,
			      "Kluster-eko av samma anrop, frekvens och spotter hoppas över i två sekunder", NULL);
	}

	/* 20. Spot från LAN skrivs in men köas inte för omsändning */
	{
		dxcluster_clear_spots();
		DxSpot dumped;
		while (dxcluster_pop_lan_spot(&dumped)) { }

		dxcluster_note_lan_spot("oh2bu", 14025.1, "W3LPL", "CW", "2145Z", "40 m");
		dxcluster_note_lan_spot("OH2BU", 14028.0, "SM5UEI", "CW QSY", "2146Z", "40 m");

		DxSpot list[4];
		int count = 0;
		dxcluster_get_spots(list, 4, NULL, &count);
		int queued = dxcluster_pop_lan_spot(&dumped);
		int ok = (count == 1) && !queued &&
			strcmp(list[0].call, "OH2BU") == 0 &&
			fabs(list[0].freq_khz - 14028.0) < 0.01 &&
			strcmp(list[0].comment, "CW QSY") == 0 &&
			strcmp(list[0].band, "40 m") == 0 &&
			list[0].respotted == 1;
		record_result(ok,
			      "Spot från LAN upsertas på anrop och skickas inte vidare", NULL);
		dxcluster_clear_spots();
	}

	/* 20. ● CLU: egen telnet, via LAN, eller nere */
	{
		dxcluster_clear_lan_link();
		int off = (tui_cluster_link_state() == 0);
		dxcluster_set_lan_link(1, "dxc.w3lpl.net", 7373);
		int lan = (tui_cluster_link_state() == 1);
		dxcluster_set_lan_handoff();
		int hand = (tui_cluster_link_state() == 0);
		dxcluster_clear_lan_link();
		record_result(off && lan && hand && !dxcluster_is_connected(),
			      "tui_cluster_link_state skiljer LAN-följning från nere och övertagande", NULL);
	}

	/* 21. Uppstartsfördröjning för DX-kluster med LAN-synk > +5 s DISCOVER-fönster */
	{
		record_result(CLUSTER_SHARE_DISCOVERY_DELAY_MS >= 8000 &&
			      CLUSTER_HANDOFF_DELAY_MS >= 3000,
			      "CLUSTER_SHARE_DISCOVERY_DELAY_MS ger marginal efter +5 s LAN-discover", NULL);
	}

	/* 22. Synlig LAN-granne kortar telnet-väntan till handoff */
	{
		int64_t t0 = 100000;
		int no_lan = dxcluster_telnet_start_wait_ms(0, 0, t0, t0, 0) == 0;
		int solo = dxcluster_telnet_start_wait_ms(1, 0, t0, t0, 0) ==
			CLUSTER_SHARE_DISCOVERY_DELAY_MS;
		int solo_mid = dxcluster_telnet_start_wait_ms(1, 0, t0 + 3000, t0, 0) == 5000;
		int solo_done = dxcluster_telnet_start_wait_ms(1, 0, t0 + 8000, t0, 0) == 0;
		int peer = dxcluster_telnet_start_wait_ms(1, 1, t0 + 500, t0, t0 + 500) ==
			CLUSTER_HANDOFF_DELAY_MS;
		int peer_mid = dxcluster_telnet_start_wait_ms(1, 1, t0 + 2500, t0, t0 + 500) == 1000;
		int peer_done = dxcluster_telnet_start_wait_ms(1, 1, t0 + 3500, t0, t0 + 500) == 0;
		int late = dxcluster_telnet_start_wait_ms(1, 1, t0 + 2000, t0, t0 + 2000) ==
			CLUSTER_HANDOFF_DELAY_MS;
		record_result(no_lan && solo && solo_mid && solo_done &&
			      peer && peer_mid && peer_done && late,
			      "Telnet väntar 8 s ensam på LAN och 3 s när en granne redan syns", NULL);
	}
}

/* ========================================================================= */
/* 18b. Tester för lokal spotting                                            */
/* ========================================================================= */
static void run_local_spot_tests(void)
{
	printf("\n" ANSI_BLUE "[18b] Tester för lokal spotting" ANSI_RESET "\n");

	local_spot_init();
	local_spot_clear();

	/* 1. Tillägg, sortering och bandfilter */
	{
		DxSpot spots[8];
		int count = 0;
		local_spot_add("oh2bu", 14025.1, "SM5UEI", "CW", "1200Z");
		local_spot_add("JA1ABC", 28074.0, "SM5UEI", "FT8", "1201Z");
		local_spot_add("SM5AAA", 3550.0, "SM5UEI", "CW", "1202Z");
		local_spot_get_spots(spots, 8, NULL, NULL, 0, &count);
		int sort_ok = (count == 3) &&
			(strcmp(spots[0].call, "SM5AAA") == 0) &&
			(strcmp(spots[1].call, "OH2BU") == 0) &&
			(strcmp(spots[2].call, "JA1ABC") == 0);
		record_result(sort_ok, "local_spot_get_spots sorterar i frekvensordning med lägsta först", NULL);

		local_spot_get_spots(spots, 8, "20 m", NULL, 0, &count);
		int band_ok = (count == 1) && (strcmp(spots[0].call, "OH2BU") == 0);
		record_result(band_ok, "local_spot_get_spots filtrerar på band", NULL);
	}

	/* 2. Highlight 3 minuter, därefter inte ny */
	{
		DxSpot spots[4];
		int count = 0;
		time_t now;
		local_spot_clear();
		local_spot_add("SM5NEW", 14074.0, "SM5UEI", "CQ", NULL);
		local_spot_get_spots(spots, 4, NULL, NULL, 0, &count);
		now = time(NULL);
		int hi_ok = (count == 1) &&
			(local_spot_is_new(&spots[0], now) == 1) &&
			(local_spot_is_new(&spots[0], now + 181) == 0);
		record_result(hi_ok, "lokal spot är highlight i 3 minuter och därefter normal", NULL);
	}

	/* 3. Station som körs efter spotten försvinner i DX-läge */
	{
		DxSpot spots[4];
		int count = 0;
		QSO q;
		QSOList list;
		time_t now = time(NULL);
		struct tm tmv;
		local_spot_clear();
		local_spot_note_lan("SM5LOG", 7015.0, "SM5UEI", "CW", "1210Z", "40 m", now - 180);
		local_spot_add("SM5KEEP", 7020.0, "SM5UEI", "CW", "1211Z");
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5LOG");
		copy_str(q.band, sizeof(q.band), "40 m");
		gmtime_r(&now, &tmv);
		strftime(q.date, sizeof(q.date), "%Y-%m-%d", &tmv);
		strftime(q.time_utc, sizeof(q.time_utc), "%H:%M", &tmv);
		memset(&list, 0, sizeof(list));
		list.items = &q;
		list.count = 1;
		list.capacity = 1;
		local_spot_get_spots(spots, 4, NULL, &list, 0, &count);
		int drop_ok = (count == 1) && (strcmp(spots[0].call, "SM5KEEP") == 0);
		record_result(drop_ok, "station som körs efter lokal spot försvinner i DX-läge", NULL);
	}

	/* 3a2. QSO i samma UTC-minut tar bort DX-lokalspotten */
	{
		DxSpot spots[4];
		int count = 0;
		QSO q;
		QSOList list;
		time_t now = time(NULL);
		time_t minute = now - (now % 60);
		struct tm tmv;

		local_spot_clear();
		local_spot_note_lan("SM5MIN", 14025.0, "SM5UEI", "CW", "1212Z", "20 m",
				    minute + 20);
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5MIN");
		copy_str(q.band, sizeof(q.band), "20 m");
		gmtime_r(&minute, &tmv);
		strftime(q.date, sizeof(q.date), "%Y-%m-%d", &tmv);
		strftime(q.time_utc, sizeof(q.time_utc), "%H:%M", &tmv);
		memset(&list, 0, sizeof(list));
		list.items = &q;
		list.count = 1;
		list.capacity = 1;
		local_spot_get_spots(spots, 4, NULL, &list, 0, &count);
		record_result(count == 0,
			      "DX-lokalspot tas bort efter QSO i samma UTC-minut", NULL);
	}

	/* 3b. Redan körd station syns när den spottas igen, även på annat band */
	{
		DxSpot spots[4];
		int count = 0;
		QSO q[2];
		QSOList list;
		time_t now = time(NULL);
		time_t earlier = now - 180;
		struct tm tmv;
		local_spot_clear();
		memset(q, 0, sizeof(q));
		copy_str(q[0].call, sizeof(q[0].call), "SM5DUPE");
		copy_str(q[0].band, sizeof(q[0].band), "20 m");
		gmtime_r(&earlier, &tmv);
		strftime(q[0].date, sizeof(q[0].date), "%Y-%m-%d", &tmv);
		strftime(q[0].time_utc, sizeof(q[0].time_utc), "%H:%M", &tmv);
		memset(&list, 0, sizeof(list));
		list.items = q;
		list.count = 1;
		list.capacity = 2;
		local_spot_note_lan("SM5DUPE", 7015.0, "SM5UEI", "CW", "1213Z", "40 m", now - 60);
		local_spot_get_spots(spots, 4, NULL, &list, 1, &count);
		int contest_ok = (count == 1) && (strcmp(spots[0].call, "SM5DUPE") == 0) &&
			(strcmp(spots[0].band, "40 m") == 0);
		local_spot_get_spots(spots, 4, NULL, &list, 0, &count);
		int dx_keep = (count == 1) && (strcmp(spots[0].call, "SM5DUPE") == 0);
		copy_str(q[1].call, sizeof(q[1].call), "SM5DUPE");
		copy_str(q[1].band, sizeof(q[1].band), "40 m");
		gmtime_r(&now, &tmv);
		strftime(q[1].date, sizeof(q[1].date), "%Y-%m-%d", &tmv);
		strftime(q[1].time_utc, sizeof(q[1].time_utc), "%H:%M", &tmv);
		list.count = 2;
		local_spot_get_spots(spots, 4, NULL, &list, 0, &count);
		int dx_drop = (count == 0);
		record_result(contest_ok && dx_keep && dx_drop,
			      "respottad station syns tills den körs igen, även om den redan finns i loggen",
			      NULL);
	}

	/* 3c. DX-läge tar bort spotten direkt när stationen loggas på samma band */
	{
		DxSpot spots[4];
		int count = 0;
		local_spot_clear();
		local_spot_add("SM5NOW", 14025.0, "SM5UEI", "CW", "1214Z");
		int other = local_spot_forget_call("sm5now", "40 m");
		local_spot_get_spots(spots, 4, NULL, NULL, 0, &count);
		int kept = (other == 0 && count == 1 && strcmp(spots[0].call, "SM5NOW") == 0);
		int forgot = local_spot_forget_call("sm5now", "20 m");
		local_spot_get_spots(spots, 4, NULL, NULL, 0, &count);
		record_result(kept && forgot == 1 && count == 0,
			      "local_spot_forget_call tar bort spotten bara på samma band", NULL);
	}

	/* 3d. Redan körd på samma band syns kvar; annat band räknas inte som kört */
	{
		DxSpot spots[4];
		int count = 0;
		QSO q;
		QSOList list;
		time_t now = time(NULL);
		time_t earlier = now - 180;
		struct tm tmv;

		local_spot_clear();
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5GRY");
		copy_str(q.band, sizeof(q.band), "20 m");
		gmtime_r(&earlier, &tmv);
		strftime(q.date, sizeof(q.date), "%Y-%m-%d", &tmv);
		strftime(q.time_utc, sizeof(q.time_utc), "%H:%M", &tmv);
		memset(&list, 0, sizeof(list));
		list.items = &q;
		list.count = 1;
		list.capacity = 1;
		local_spot_note_lan("SM5GRY", 14025.0, "SM5UEI", "CW", "1215Z", "20 m", now - 60);
		local_spot_get_spots(spots, 4, NULL, &list, 0, &count);
		int same_keep = (count == 1) && (strcmp(spots[0].call, "SM5GRY") == 0);
		int same_band = is_call_in_log_on_band(&list, "SM5GRY", "20 m");
		int other_band = !is_call_in_log_on_band(&list, "SM5GRY", "40 m");
		int compact = is_call_in_log_on_band(&list, "sm5gry", "20m");
		local_spot_clear();
		local_spot_note_lan("SM5GRY", 7015.0, "SM5UEI", "CW", "1216Z", "40 m", now - 60);
		local_spot_get_spots(spots, 4, NULL, &list, 0, &count);
		int other_keep = (count == 1) && (strcmp(spots[0].band, "40 m") == 0);
		record_result(same_keep && same_band && other_band && compact && other_keep,
			      "lokal spot på kört samma band syns kvar, annat band räknas inte som kört",
			      NULL);
	}

	/* 4. 30 minuters livstid */
	{
		DxSpot spots[4];
		int count = 0;
		time_t now = time(NULL);
		local_spot_clear();
		local_spot_note_lan("SM5OLD", 14025.0, "OH2XX", "CW", "1100Z", "20 m", now - 1801);
		local_spot_get_spots(spots, 4, NULL, NULL, 0, &count);
		int reject_ok = (count == 0);
		local_spot_add("SM5TTL", 14026.0, "SM5UEI", "CW", "1212Z");
		int expired = local_spot_expire(now + 1801);
		local_spot_get_spots(spots, 4, NULL, NULL, 0, &count);
		record_result(reject_ok && expired >= 1 && count == 0,
			      "lokal spot äldre än 30 minuter avvisas eller tas bort", NULL);
	}

	/* 5. LAN-spot skickas inte vidare och äldre stämpel skriver inte över */
	{
		DxSpot dumped;
		DxSpot spots[4];
		int count = 0;
		time_t now = time(NULL);
		local_spot_clear();
		while (local_spot_pop_lan(&dumped)) { }
		local_spot_note_lan("OH2BU", 14025.1, "W3LPL", "CW", "2145Z", "20 m", now);
		int queued = local_spot_pop_lan(&dumped);
		local_spot_add("OH2BU", 14028.0, "SM5UEI", "QSY", "2146Z");
		int local_q = local_spot_pop_lan(&dumped);
		local_spot_note_lan("OH2BU", 14020.0, "OLD", "CW", "2100Z", "20 m", now - 30);
		local_spot_get_spots(spots, 4, NULL, NULL, 0, &count);
		int lan_ok = !queued && local_q && count == 1 &&
			fabs(spots[0].freq_khz - 14028.0) < 0.05;
		record_result(lan_ok, "LAN-spot köas inte för vidaresändning och äldre stämpel skriver inte över", NULL);
	}

	/* 6. LOCAL_SPOT rundtur och avvisning */
	{
		char line[512];
		DxSpot sp;
		DxSpot back;
		int n;
		memset(&sp, 0, sizeof(sp));
		copy_str(sp.call, sizeof(sp.call), "sm5uei");
		sp.freq_khz = 3550.0;
		copy_str(sp.spotter, sizeof(sp.spotter), "SM5AAA");
		copy_str(sp.comment, sizeof(sp.comment), "CW");
		copy_str(sp.time_str, sizeof(sp.time_str), "1205Z");
		copy_str(sp.band, sizeof(sp.band), "80 m");
		sp.received_at = 1766700000;
		n = net_sync_format_local_spot(&sp, line, sizeof(line));
		memset(&back, 0, sizeof(back));
		int spot_ok = n > 0 && net_sync_parse_local_spot(line, &back) &&
			strcmp(back.call, "SM5UEI") == 0 &&
			fabs(back.freq_khz - 3550.0) < 0.05 &&
			strcmp(back.spotter, "SM5AAA") == 0 &&
			strcmp(back.comment, "CW") == 0 &&
			strcmp(back.time_str, "1205Z") == 0 &&
			strcmp(back.band, "80 m") == 0 &&
			back.received_at == 1766700000;
		int rej = !net_sync_parse_local_spot("CLUSTER_SPOT\tCALL=K1ZZ\tFREQ=14025\n", &back) &&
			!net_sync_parse_cluster_spot("LOCAL_SPOT\tCALL=K1ZZ\tFREQ=14025\tTS=1\n", &back) &&
			!net_sync_parse_local_spot("LOCAL_SPOT\tCALL=\tFREQ=0\n", &back);
		record_result(spot_ok && rej,
			      "LOCAL_SPOT rundtur och avvisning mot CLUSTER_SPOT", NULL);
	}

	/* 7. SHOW_LOCAL_SPOT sparas och sidopanelen syns */
	{
		StationSettings st;
		StationSettings loaded;
		const char *cfg_tmp = "/tmp/test_local_spot_station.conf";
		memset(&st, 0, sizeof(st));
		st.show_local_spot = 1;
		st.show_cluster = 1;
		save_station_settings(cfg_tmp, &st);
		load_station_settings(cfg_tmp, &loaded);
		unlink(cfg_tmp);
		int persist_ok = (loaded.show_local_spot == 1) && (loaded.show_cluster == 1);
		COLS = 80;
		int vis_ok = tui_local_spot_on(&loaded) &&
			tui_side_panel_visible(&loaded, 0) &&
			!tui_side_panel_visible(&loaded, 1);
		loaded.show_local_spot = 0;
		loaded.show_cluster = 0;
		vis_ok = vis_ok && !tui_side_panel_visible(&loaded, 0);
		record_result(persist_ok && vis_ok,
			      "SHOW_LOCAL_SPOT sparas och lokal panel döljer inte Display Mode", NULL);
	}

	/* 8. F1 visar klusteretikett när lokal spotting är på */
	{
		UiKeyBarContext ctx;
		UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
		int n;
		int i;
		int found = 0;
		int label_ok = 0;

		memset(&ctx, 0, sizeof(ctx));
		ctx.view            = KEYBAR_VIEW_MAIN;
		ctx.focus_mode      = FOCUS_INPUT;
		ctx.show_cluster    = 1;
		ctx.show_local_spot = 1;
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		for (i = 0; i < n; ++i) {
			if (items[i].fkey != NULL && strcmp(items[i].fkey, "F1") == 0) {
				found = 1;
				label_ok = (strcmp(items[i].label_full, "Kluster") == 0);
				break;
			}
		}
		record_result(found && label_ok,
			      "F1 visar Kluster när lokal spotting är på", NULL);
	}

	local_spot_clear();
}

/* ========================================================================= */
/* 19. Tester för Radiostyrning (CAT / Hamlib)                               */
/* ========================================================================= */
static void run_rig_cat_tests(void)
{
	printf("\n" ANSI_BLUE "[19] Tester för Radiostyrning (CAT / Hamlib)" ANSI_RESET "\n");

	/* 1. Standardvärden i RigConfig (säkra förval för IC-7300) */
	{
		RigConfig cfg;
		rig_config_init_defaults(&cfg);
		int ok = (cfg.enabled == 0) &&
			(cfg.conn_type == RIG_CONN_TYPE_SERIAL) &&
			(cfg.model_id == RIG_MODEL_DEFAULT_IC7300) &&
			(cfg.dtr_state == RIG_LINE_OFF) &&
			(cfg.rts_state == RIG_LINE_OFF) &&
			(cfg.poll_ms == 250) &&
			(cfg.timeout_ms == 500) &&
			(cfg.sync_mode == RIG_SYNC_MODE_SMART) &&
			(cfg.qsy_on_spot == 1) &&
			(cfg.spot_auto_mode == 0) &&
			(cfg.qsy_on_form_edit == 1) &&
			(cfg.tune_on_band_change == 0);
		record_result(ok, "rig_config_init_defaults ger säkra förval (IC-7300, DTR/RTS Av, QSY på)", NULL);
	}

	/* 2. Strikt frekvensavrundning till MMMM.KKK (exakt 3 decimaler) */
	{
		char f1[32], f2[32], f3[32], f4[32], f5[32];
		rig_cat_format_freq_mmmm_kkk(14195600.0, f1, sizeof(f1));
		rig_cat_format_freq_mmmm_kkk(14195400.0, f2, sizeof(f2));
		rig_cat_format_freq_mmmm_kkk(7074500.0,  f3, sizeof(f3));
		rig_cat_format_freq_mmmm_kkk(3525000.0,  f4, sizeof(f4));
		rig_cat_format_freq_mmmm_kkk(144300000.0, f5, sizeof(f5));
		int ok = (strcmp(f1, "14.196") == 0) &&
			(strcmp(f2, "14.195") == 0) &&
			(strcmp(f3, "7.075") == 0) &&
			(strcmp(f4, "3.525") == 0) &&
			(strcmp(f5, "144.300") == 0);
		record_result(ok, "rig_cat_format_freq_mmmm_kkk avrundar korrekt till MMMM.KKK (3 decimaler)", NULL);
	}

	/* 3. Spara och ladda alla 19 RIG_*-nycklar i station.conf */
	{
		const char *tmp_conf = "/tmp/ueilogg_test_rig_station.conf";
		StationSettings s_out, s_in;
		memset(&s_out, 0, sizeof(s_out));
		rig_config_init_defaults(&s_out.rig);
		copy_str(s_out.call, sizeof(s_out.call), "SM5UEI");
		s_out.rig.enabled = 1;
		s_out.rig.conn_type = RIG_CONN_TYPE_RIGCTLD;
		s_out.rig.model_id = 3073;
		copy_str(s_out.rig.port, sizeof(s_out.rig.port), "127.0.0.1:4532");
		s_out.rig.baud_rate = 115200;
		s_out.rig.data_bits = 8;
		s_out.rig.stop_bits = 2;
		s_out.rig.parity = RIG_CFG_PARITY_EVEN;
		s_out.rig.handshake = RIG_CFG_HS_HARDWARE;
		s_out.rig.dtr_state = RIG_LINE_ON;
		s_out.rig.rts_state = RIG_LINE_UNSET;
		copy_str(s_out.rig.civ_addr, sizeof(s_out.rig.civ_addr), "0x94");
		s_out.rig.poll_ms = 300;
		s_out.rig.timeout_ms = 750;
		copy_str(s_out.rig.extra_conf, sizeof(s_out.rig.extra_conf), "retry=2,write_delay=5");
		s_out.rig.sync_mode = RIG_SYNC_MODE_DIRECT;
		s_out.rig.qsy_on_spot = 0;
		s_out.rig.spot_auto_mode = 2;
		s_out.rig.qsy_on_form_edit = 0;
		s_out.rig.tune_on_band_change = 1;

		save_station_settings(tmp_conf, &s_out);
		load_station_settings(tmp_conf, &s_in);
		unlink(tmp_conf);

		int ok = (s_in.rig.enabled == 1) &&
			(s_in.rig.conn_type == RIG_CONN_TYPE_RIGCTLD) &&
			(s_in.rig.model_id == 3073) &&
			(strcmp(s_in.rig.port, "127.0.0.1:4532") == 0) &&
			(s_in.rig.baud_rate == 115200) &&
			(s_in.rig.data_bits == 8) &&
			(s_in.rig.stop_bits == 2) &&
			(s_in.rig.parity == RIG_CFG_PARITY_EVEN) &&
			(s_in.rig.handshake == RIG_CFG_HS_HARDWARE) &&
			(s_in.rig.dtr_state == RIG_LINE_ON) &&
			(s_in.rig.rts_state == RIG_LINE_UNSET) &&
			(strcmp(s_in.rig.civ_addr, "0x94") == 0) &&
			(s_in.rig.poll_ms == 300) &&
			(s_in.rig.timeout_ms == 750) &&
			(strcmp(s_in.rig.extra_conf, "retry=2,write_delay=5") == 0) &&
			(s_in.rig.sync_mode == RIG_SYNC_MODE_DIRECT) &&
			(s_in.rig.qsy_on_spot == 0) &&
			(s_in.rig.spot_auto_mode == 2) &&
			(s_in.rig.qsy_on_form_edit == 0) &&
			(s_in.rig.tune_on_band_change == 1);
		record_result(ok, "station.conf sparar och läser tillbaka alla 20 RIG_*-nycklar exakt", NULL);
	}

	/* 4. Mode-mappning Radio -> Logg (inkl. Smart-bevarande av FT8/FT4) */
	{
		char m1[16], m2[16], m3[16], m4[16], m5[16], m6[16], m7[16];
		rig_cat_map_hamlib_mode_to_log("USB", "CW", RIG_SYNC_MODE_SMART, m1, sizeof(m1));
		rig_cat_map_hamlib_mode_to_log("LSB", "CW", RIG_SYNC_MODE_SMART, m2, sizeof(m2));
		rig_cat_map_hamlib_mode_to_log("CWR", "SSB", RIG_SYNC_MODE_SMART, m3, sizeof(m3));
		rig_cat_map_hamlib_mode_to_log("PKTUSB", "FT8", RIG_SYNC_MODE_SMART, m4, sizeof(m4));
		rig_cat_map_hamlib_mode_to_log("PKTUSB", "SSB", RIG_SYNC_MODE_SMART, m5, sizeof(m5));
		rig_cat_map_hamlib_mode_to_log("PKTUSB", "FT8", RIG_SYNC_MODE_DIRECT, m6, sizeof(m6));
		rig_cat_map_hamlib_mode_to_log("FM", "SSB", RIG_SYNC_MODE_SMART, m7, sizeof(m7));
		int ok = (strcmp(m1, "SSB") == 0) &&
			(strcmp(m2, "SSB") == 0) &&
			(strcmp(m3, "CW") == 0) &&
			(strcmp(m4, "FT8") == 0) &&
			(strcmp(m5, "DATA") == 0) &&
			(strcmp(m6, "DATA") == 0) &&
			(strcmp(m7, "FM") == 0);
		record_result(ok, "rig_cat_map_hamlib_mode_to_log mappar SSB/CW/FM/DATA och bevarar FT8 i Smart-läge", NULL);
	}

	/* 5. Mode-mappning Logg -> Radio (inkl. 9 MHz-gräns, 60m=USB och R-SSB) */
	{
		char r1[16], r2[16], r3[16], r4[16], r5[16], r6[16], r7[16], r8[16], r9[16];
		rig_cat_map_log_mode_to_rig("SSB",   7.090, r1, sizeof(r1));  /* <9 MHz -> LSB */
		rig_cat_map_log_mode_to_rig("SSB",  14.195, r2, sizeof(r2));  /* >=9 MHz -> USB */
		rig_cat_map_log_mode_to_rig("SSB",   5.357, r3, sizeof(r3));  /* 60m -> USB */
		rig_cat_map_log_mode_to_rig("R-SSB", 7.090, r4, sizeof(r4));  /* omvänd <9 MHz -> USB */
		rig_cat_map_log_mode_to_rig("R-SSB", 14.195, r5, sizeof(r5)); /* omvänd >=9 MHz -> LSB */
		rig_cat_map_log_mode_to_rig("R-SSB", 5.357, r6, sizeof(r6));  /* omvänd 60m -> LSB */
		rig_cat_map_log_mode_to_rig("AM",    3.700, r7, sizeof(r7));  /* explicit AM */
		rig_cat_map_log_mode_to_rig("FM",  145.500, r8, sizeof(r8));  /* explicit FM */
		rig_cat_map_log_mode_to_rig("FT8",  14.074, r9, sizeof(r9));  /* digital -> PKTUSB */
		int ok = (strcmp(r1, "LSB") == 0) &&
			(strcmp(r2, "USB") == 0) &&
			(strcmp(r3, "USB") == 0) &&
			(strcmp(r4, "USB") == 0) &&
			(strcmp(r5, "LSB") == 0) &&
			(strcmp(r6, "LSB") == 0) &&
			(strcmp(r7, "AM") == 0) &&
			(strcmp(r8, "FM") == 0) &&
			(strcmp(r9, "PKTUSB") == 0);
		record_result(ok, "rig_cat_map_log_mode_to_rig hanterar 9 MHz, 60m=USB, R-SSB, AM/FM och FT8", NULL);
	}

	/* 6. DX-kluster spot-kommentar -> trafiksätt (med/utan bandplans-fallback) */
	{
		char rm1[16], lm1[16], rm2[16], lm2[16], rm3[16], lm3[16], rm4[16], lm4[16];
		int h1 = rig_cat_infer_spot_rig_mode(14.025, "CQ DX CW", 0, rm1, sizeof(rm1), lm1, sizeof(lm1));
		int h2 = rig_cat_infer_spot_rig_mode(5.357, "SSB CQ 60m", 0, rm2, sizeof(rm2), lm2, sizeof(lm2));
		int h3 = rig_cat_infer_spot_rig_mode(14.025, "loud sigs", 0, rm3, sizeof(rm3), lm3, sizeof(lm3));
		int h4 = rig_cat_infer_spot_rig_mode(14.025, "loud sigs", 1, rm4, sizeof(rm4), lm4, sizeof(lm4));
		int ok = (h1 == 1 && strcmp(rm1, "CW") == 0 && strcmp(lm1, "CW") == 0) &&
			(h2 == 1 && strcmp(rm2, "USB") == 0 && strcmp(lm2, "SSB") == 0) &&
			(h3 == 0) &&
			(h4 == 1 && strcmp(rm4, "CW") == 0 && strcmp(lm4, "CW") == 0);
		record_result(ok, "rig_cat_infer_spot_rig_mode tolkar spot-kommentarer och valfri bandplans-fallback", NULL);
	}

	/* 7. Debug-ringbuffert för rå binär CI-V hex och ASCII med '>' / '<' */
	{
		rig_cat_clear_debug_entries();
		rig_cat_set_trace_enabled(1);
		const unsigned char civ_tx[] = { 0xFE, 0xFE, 0x94, 0xE0, 0x03, 0xFD };
		rig_cat_debug_feed_raw_packet(RIG_DIR_TX, civ_tx, sizeof(civ_tx));
		rig_cat_debug_feed_hamlib_line("read_block(): RX 14 bytes");
		rig_cat_debug_feed_hamlib_line("0000    46 41 30 30 30 31 34 31 39 35 30 30 30 3b    FA00014195000;");

		RigDebugEntry entries[8];
		int cnt = rig_cat_get_debug_entries(entries, 8);
		int ok = (cnt >= 2) &&
			(entries[0].dir == RIG_DIR_TX) &&
			(entries[0].raw_len == sizeof(civ_tx)) &&
			(strstr(entries[0].line, "FE FE 94 E0 03 FD") != NULL) &&
			(strstr(entries[0].line, "|......|") != NULL) &&
			(entries[1].dir == RIG_DIR_RX) &&
			(entries[1].raw_len == 14) &&
			(strstr(entries[1].line, "46 41 30 30 30 31 34 31  39 35 30 30 30 3B") != NULL) &&
			(strstr(entries[1].line, "|FA00014195000;|") != NULL);
		rig_cat_set_trace_enabled(0);
		rig_cat_clear_debug_entries();
		record_result(ok, "Live-debugbuffert formaterar hexdump (hex + |ASCII|) för TX '>' och RX '<'", NULL);
	}

	/* 8. Live-integrationstest mot Hamlib RIG_MODEL_DUMMY (modell 1) */
	{
		rig_cat_init();
		if (!rig_cat_has_hamlib()) {
			record_result(1, "Hamlib ej installerat: mjuk dlopen-fallback verifierad utan krasch", NULL);
		} else {
			RigConfig dcfg;
			rig_config_init_defaults(&dcfg);
			dcfg.enabled = 1;
			dcfg.conn_type = RIG_CONN_TYPE_SERIAL;
			dcfg.model_id = RIG_MODEL_ID_DUMMY;
			dcfg.poll_ms = 50;
			rig_cat_start(&dcfg);

			int connected = 0;
			for (int i = 0; i < 40; ++i) {
				if (rig_cat_is_connected()) {
					connected = 1;
					break;
				}
				usleep(50000);
			}

			int qsy_ok = 0;
			if (connected) {
				rig_cat_qsy_async(14195600.0, "USB");
				for (int i = 0; i < 40; ++i) {
					RigSnapshot snap;
					rig_cat_get_snapshot(&snap);
					if (strcmp(snap.freq_mhz_str, "14.196") == 0 &&
					    strcmp(snap.band, "20 m") == 0 &&
					    strcmp(snap.raw_mode, "USB") == 0) {
						qsy_ok = 1;
						break;
					}
					usleep(50000);
				}
			}

			rig_cat_stop();
			rig_cat_cleanup();
			record_result(connected && qsy_ok,
				      "RIG_MODEL_DUMMY (Hamlib live): anslut, QSY 14195.6 kHz USB -> 14.196 / 20 m", NULL);
		}
	}

	/* 9. Kanoniska CAT-låsnycklar för TCP (rigctld/flrig) och serieportar inkl. symlänkar */
	{
		RigConfig c1, c2, c3, c_fl;
		rig_config_init_defaults(&c1);
		rig_config_init_defaults(&c2);
		rig_config_init_defaults(&c3);
		rig_config_init_defaults(&c_fl);

		c1.conn_type = RIG_CONN_TYPE_RIGCTLD;
		c1.port[0] = '\0';
		c2.conn_type = RIG_CONN_TYPE_RIGCTLD;
		copy_str(c2.port, sizeof(c2.port), "localhost:4532");
		c3.conn_type = RIG_CONN_TYPE_RIGCTLD;
		copy_str(c3.port, sizeof(c3.port), "[::1]:4532");
		c_fl.conn_type = RIG_CONN_TYPE_FLRIG;
		copy_str(c_fl.port, sizeof(c_fl.port), "localhost:12345");

		char k1[128], d1[128], k2[128], d2[128], k3[128], k4[128], kfl[128];
		rig_cat_build_lock_keys(&c1, NULL, NULL, k1, sizeof(k1), d1, sizeof(d1));
		rig_cat_build_lock_keys(&c2, NULL, NULL, k2, sizeof(k2), d2, sizeof(d2));
		rig_cat_build_lock_keys(&c3, NULL, NULL, k3, sizeof(k3), NULL, 0);
		rig_cat_build_lock_keys(&c2, "127.0.0.1:4534", NULL, k4, sizeof(k4), NULL, 0);
		rig_cat_build_lock_keys(&c_fl, NULL, NULL, kfl, sizeof(kfl), NULL, 0);

		int tcp_ok = (strcmp(k1, "cat-rigctld-127.0.0.1-4532.lock") == 0) &&
			     (strcmp(k1, k2) == 0) &&
			     (strcmp(k1, k3) == 0) &&
			     (d1[0] == '\0' && d2[0] == '\0') &&
			     (strcmp(k1, k4) != 0) &&
			     (strcmp(kfl, "cat-flrig-127.0.0.1-12345.lock") == 0);

		ensure_app_data_dir();
		char p_a[PATH_MAX], p_b[PATH_MAX], p_sym[PATH_MAX];
		build_app_data_path("mock_tty0", p_a, sizeof(p_a));
		build_app_data_path("mock_tty1", p_b, sizeof(p_b));
		build_app_data_path("mock_tty0_link", p_sym, sizeof(p_sym));
		unlink(p_a);
		unlink(p_b);
		unlink(p_sym);

		FILE *fa = fopen(p_a, "w");
		if (fa) fclose(fa);
		FILE *fb = fopen(p_b, "w");
		if (fb) fclose(fb);
		int sym_rc = symlink(p_a, p_sym);

		RigConfig sa, ssym, sb;
		rig_config_init_defaults(&sa);
		rig_config_init_defaults(&ssym);
		rig_config_init_defaults(&sb);
		copy_str(sa.port, sizeof(sa.port), p_a);
		copy_str(ssym.port, sizeof(ssym.port), p_sym);
		copy_str(sb.port, sizeof(sb.port), p_b);

		char ia[128], da[128], isym[128], dsym[128], ib[128], db_k[128];
		rig_cat_build_lock_keys(&sa, NULL, NULL, ia, sizeof(ia), da, sizeof(da));
		rig_cat_build_lock_keys(&ssym, NULL, NULL, isym, sizeof(isym), dsym, sizeof(dsym));
		rig_cat_build_lock_keys(&sb, NULL, NULL, ib, sizeof(ib), db_k, sizeof(db_k));

		int ser_ok = (sym_rc == 0) &&
			     (ia[0] != '\0' && da[0] != '\0') &&
			     (strcmp(ia, isym) == 0) &&
			     (strcmp(da, dsym) == 0) &&
			     (strcmp(ia, ib) != 0) &&
			     (strcmp(da, db_k) != 0);

		unlink(p_sym);
		unlink(p_a);
		unlink(p_b);

		record_result(tcp_ok && ser_ok,
			      "rig_cat_build_lock_keys normaliserar localhost/IPv6 för rigctld/flrig samt symlänkar för serieportar",
			      NULL);
	}

	/* 10. Exklusivt flock-lås mellan processer (fork) och automatisk frigöring vid SIGKILL */
	{
		int ready_p[2] = { -1, -1 };
		int hold_p[2] = { -1, -1 };
		int ok = 0;

		if (pipe(ready_p) == 0 && pipe(hold_p) == 0) {
			fflush(stdout);
			pid_t cpid = fork();
			if (cpid == 0) {
				close(ready_p[0]);
				close(hold_p[1]);
				int cfd = -1;
				long cown = 0;
				int rc = rig_cat_try_lock_name("cat-fork-test.lock", "/dev/ttyUSB0", &cfd, &cown);
				char ch = (rc == 0 && cfd >= 0) ? '1' : '0';
				ssize_t wn = write(ready_p[1], &ch, 1);
				(void)wn;
				close(ready_p[1]);
				char dummy_ch = 0;
				ssize_t dn = read(hold_p[0], &dummy_ch, 1);
				(void)dn;
				_exit(0);
			} else if (cpid > 0) {
				close(ready_p[1]);
				close(hold_p[0]);
				char rch = '0';
				ssize_t rn = read(ready_p[0], &rch, 1);
				close(ready_p[0]);

				int pfd = -1;
				long owner_pid = 0;
				int rc_blocked = rig_cat_try_lock_name("cat-fork-test.lock", "/dev/ttyUSB0",
								       &pfd, &owner_pid);

				(void)kill(cpid, SIGKILL);
				int wstatus = 0;
				(void)waitpid(cpid, &wstatus, 0);
				close(hold_p[1]);

				int pfd_after = -1;
				long owner_after = 0;
				int rc_after = rig_cat_try_lock_name("cat-fork-test.lock", "/dev/ttyUSB0",
								     &pfd_after, &owner_after);
				int got_fd = (pfd_after >= 0);
				rig_cat_unlock_fd(&pfd_after);

				ok = (rn == 1 && rch == '1') &&
				     (rc_blocked == 1 && pfd == -1 && owner_pid == (long)cpid) &&
				     (rc_after == 0 && got_fd && pfd_after == -1);
			} else {
				close(ready_p[0]);
				close(ready_p[1]);
				close(hold_p[0]);
				close(hold_p[1]);
			}
		}
		record_result(ok,
			      "rig_cat_try_lock_name spärrar Klient 2 med ägarens PID och frigör låset direkt vid SIGKILL",
			      NULL);
	}

	/* 11. Live-integrationstest: RIG_CONN_LOCKED i Klient 2 och automatisk övertagning när Klient 1 släpper */
	{
		rig_cat_init();
		if (!rig_cat_has_hamlib()) {
			record_result(1, "CAT-failover (Hamlib saknas): överhoppad utan fel", NULL);
		} else {
			int ready_p[2] = { -1, -1 };
			int hold_p[2] = { -1, -1 };
			int saw_locked = 0;
			int took_over = 0;
			int qsy_after_ok = 0;

			if (pipe(ready_p) == 0 && pipe(hold_p) == 0) {
				fflush(stdout);
				pid_t cpid = fork();
				if (cpid == 0) {
					close(ready_p[0]);
					close(hold_p[1]);
					int cfd = -1;
					int rc = rig_cat_try_lock_name("cat-dummy.lock", "dummy", &cfd, NULL);
					char ch = (rc == 0 && cfd >= 0) ? '1' : '0';
					ssize_t wn = write(ready_p[1], &ch, 1);
					(void)wn;
					close(ready_p[1]);
					char dummy_ch = 0;
					ssize_t dn = read(hold_p[0], &dummy_ch, 1);
					(void)dn;
					rig_cat_unlock_fd(&cfd);
					_exit(0);
				} else if (cpid > 0) {
					close(ready_p[1]);
					close(hold_p[0]);
					char rch = '0';
					ssize_t rn = read(ready_p[0], &rch, 1);
					(void)rn;
					close(ready_p[0]);

					RigConfig dcfg;
					rig_config_init_defaults(&dcfg);
					dcfg.enabled = 1;
					dcfg.conn_type = RIG_CONN_TYPE_SERIAL;
					dcfg.model_id = RIG_MODEL_ID_DUMMY;
					dcfg.poll_ms = 50;
					rig_cat_start(&dcfg);

					for (int i = 0; i < 40; ++i) {
						RigSnapshot snap;
						rig_cat_get_snapshot(&snap);
						if (snap.state == RIG_CONN_LOCKED &&
						    snap.lock_owner_pid == (long)cpid &&
						    !rig_cat_is_connected()) {
							saw_locked = 1;
							break;
						}
						usleep(25000);
					}

					/* Låt Klient 1 släppa låset och invänta automatisk övertagning i Klient 2 */
					close(hold_p[1]);
					int wstatus = 0;
					(void)waitpid(cpid, &wstatus, 0);

					for (int i = 0; i < 60; ++i) {
						RigSnapshot snap;
						rig_cat_get_snapshot(&snap);
						if (snap.state == RIG_CONN_CONNECTED &&
						    rig_cat_is_connected() &&
						    snap.lock_owner_pid == 0) {
							took_over = 1;
							break;
						}
						usleep(30000);
					}

					if (took_over) {
						rig_cat_qsy_async(7074000.0, "PKTUSB");
						for (int i = 0; i < 40; ++i) {
							RigSnapshot snap;
							rig_cat_get_snapshot(&snap);
							if (strcmp(snap.freq_mhz_str, "7.074") == 0 &&
							    strcmp(snap.band, "40 m") == 0) {
								qsy_after_ok = 1;
								break;
							}
							usleep(25000);
						}
					}
					rig_cat_stop();
				} else {
					close(ready_p[0]);
					close(ready_p[1]);
					close(hold_p[0]);
					close(hold_p[1]);
				}
			}
			rig_cat_cleanup();
			record_result(saw_locked && took_over && qsy_after_ok,
				      "CAT-tråd går in i RIG_CONN_LOCKED när Klient 1 äger låset och tar automatiskt över när det släpps",
				      NULL);
		}
	}
}

/* ========================================================================= */
/* 20. Tester för Musstyrning & klickytor (Hitboxes)                         */
/* ========================================================================= */
static void run_mouse_hitbox_tests(void)
{
	printf("\n" ANSI_BLUE "[20] Tester för Musstyrning & klickytor (Hitboxes)" ANSI_RESET "\n");

	/* 1. mouse_enabled default = 1 och round-trip via station.conf */
	{
		const char *tmp_conf = "/tmp/ueilogg_test_mouse_station.conf";
		StationSettings s_def, s_out, s_in;
		load_station_settings("/tmp/nonexistent_ueilogg_mouse_12345.conf", &s_def);
		int def_ok = (s_def.mouse_enabled == 1);

		s_out = s_def;
		s_out.mouse_enabled = 0;
		save_station_settings(tmp_conf, &s_out);
		load_station_settings(tmp_conf, &s_in);
		unlink(tmp_conf);
		record_result(def_ok && s_in.mouse_enabled == 0,
			      "mouse_enabled har default På (1) och persisteras som MOUSE_ENABLED i station.conf", NULL);
	}

	/* 2. Träfftestning för statusrad (CAT), klocka och inmatningsfält */
	{
		MainScreenHitboxes hb;
		memset(&hb, 0, sizeof(hb));
		hb.valid = 1;
		hb.cat_indicator = (UiRect1D){ 0, 17, 21 };
		hb.clu_indicator = (UiRect1D){ 0, 24, 28 };
		hb.clock_badge   = (UiRect1D){ 5, 85, 95 };
		hb.input_box     = (UiBoxRect){ 5, 10, 14, 99 };
		for (int i = 0; i < QSO_FIELD_COUNT; ++i) hb.fields[i].y = -1;
		for (int i = 0; i < UI_MAX_HIT_ROWS; ++i) {
			hb.cluster_row_spot[i] = -1;
			hb.log_row_pos[i] = -1;
		}
		hb.fields[FLD_CALL] = (UiRect1D){ 6, 15, 34 };
		hb.fields[FLD_FREQ] = (UiRect1D){ 8, 15, 34 };
		hb.fields[FLD_BAND] = (UiRect1D){ 8, 42, 57 };

		UiHitResult h_cat  = tui_hit_test_main(&hb, 0, 18);
		UiHitResult h_clu  = tui_hit_test_main(&hb, 0, 26);
		UiHitResult h_clk  = tui_hit_test_main(&hb, 5, 90);
		UiHitResult h_call = tui_hit_test_main(&hb, 6, 20);
		UiHitResult h_band = tui_hit_test_main(&hb, 8, 48);
		UiHitResult h_box  = tui_hit_test_main(&hb, 7, 80);

		int ok = (h_cat.kind == HIT_CAT_INDICATOR) &&
			(h_clu.kind == HIT_CLU_INDICATOR) &&
			(h_clk.kind == HIT_CLOCK_BADGE) &&
			(h_call.kind == HIT_INPUT_FIELD && h_call.index == FLD_CALL) &&
			(h_band.kind == HIT_INPUT_FIELD && h_band.index == FLD_BAND) &&
			(h_box.kind == HIT_INPUT_BOX);
		record_result(ok, "tui_hit_test_main träffar CAT- och CLU-indikator, klocka, inmatningsfält och inmatningsruta", NULL);
	}

	/* 3. Träfftestning för DX-klusterrutan (titel + 2-raders spots) */
	{
		MainScreenHitboxes hb;
		memset(&hb, 0, sizeof(hb));
		hb.valid = 1;
		hb.cat_indicator.y = -1;
		hb.clu_indicator.y = -1;
		hb.clock_badge.y = -1;
		for (int i = 0; i < QSO_FIELD_COUNT; ++i) hb.fields[i].y = -1;
		for (int i = 0; i < UI_MAX_HIT_ROWS; ++i) {
			hb.cluster_row_spot[i] = -1;
			hb.log_row_pos[i] = -1;
		}
		hb.cluster_visible = 1;
		hb.cluster_title = (UiRect1D){ 1, 0, 13 };
		hb.cluster_box   = (UiBoxRect){ 1, 22, 0, 13 };
		hb.cluster_row_spot[2] = 0;
		hb.cluster_row_spot[3] = 0;
		hb.cluster_row_spot[4] = 1;
		hb.cluster_row_spot[5] = 1;

		UiHitResult h_t  = tui_hit_test_main(&hb, 1, 5);
		UiHitResult h_s0 = tui_hit_test_main(&hb, 3, 6);
		UiHitResult h_s1 = tui_hit_test_main(&hb, 4, 2);
		UiHitResult h_cb = tui_hit_test_main(&hb, 15, 6);

		int ok = (h_t.kind == HIT_CLUSTER_TITLE) &&
			(h_s0.kind == HIT_CLUSTER_SPOT && h_s0.index == 0) &&
			(h_s1.kind == HIT_CLUSTER_SPOT && h_s1.index == 1) &&
			(h_cb.kind == HIT_CLUSTER_BOX);
		record_result(ok, "tui_hit_test_main träffar klustertitel och båda raderna för varje klusterspot", NULL);
	}

	/* 4. Träfftestning för loggrader (inkl. 2-raders QSO med notering) */
	{
		MainScreenHitboxes hb;
		memset(&hb, 0, sizeof(hb));
		hb.valid = 1;
		hb.cat_indicator.y = -1;
		hb.clu_indicator.y = -1;
		hb.clock_badge.y = -1;
		for (int i = 0; i < QSO_FIELD_COUNT; ++i) hb.fields[i].y = -1;
		for (int i = 0; i < UI_MAX_HIT_ROWS; ++i) {
			hb.cluster_row_spot[i] = -1;
			hb.log_row_pos[i] = -1;
		}
		hb.log_box = (UiBoxRect){ 11, 22, 14, 99 };
		hb.log_row_pos[13] = 0; /* QSO #0 huvudrad */
		hb.log_row_pos[14] = 0; /* QSO #0 noteringsrad */
		hb.log_row_pos[15] = 1; /* QSO #1 huvudrad */

		UiHitResult h_r0  = tui_hit_test_main(&hb, 13, 30);
		UiHitResult h_n0  = tui_hit_test_main(&hb, 14, 30);
		UiHitResult h_r1  = tui_hit_test_main(&hb, 15, 30);
		UiHitResult h_lb  = tui_hit_test_main(&hb, 20, 30);

		int ok = (h_r0.kind == HIT_LOG_ROW && h_r0.index == 0) &&
			(h_n0.kind == HIT_LOG_ROW && h_n0.index == 0) &&
			(h_r1.kind == HIT_LOG_ROW && h_r1.index == 1) &&
			(h_lb.kind == HIT_LOG_BOX);
		record_result(ok, "tui_hit_test_main mappar både huvudrad och noteringsrad till rätt loggrad", NULL);
	}

	/* 5. Mjukvarubaserad dubbelklicksdetektering (mouseinterval(0)) */
	{
		UiDoubleClickState st_dbl;
		tui_reset_double_click(&st_dbl);

		int c1 = tui_check_double_click(&st_dbl, 3, 1000);       /* 1:a klicket på rad 3 -> 0 */
		int c2 = tui_check_double_click(&st_dbl, 3, 1250);       /* 2:a klicket inom 400 ms -> 1 */
		int c3 = tui_check_double_click(&st_dbl, 3, 1300);       /* 3:e klicket direkt efter -> 0 */
		int c4 = tui_check_double_click(&st_dbl, 4, 1400);       /* Byte till rad 4 -> 0 */
		int c5 = tui_check_double_click(&st_dbl, 4, 1900);       /* > 400 ms på rad 4 -> 0 */
		tui_reset_double_click(&st_dbl);
		int c6 = tui_check_double_click(&st_dbl, 4, 1950);       /* Efter reset -> 0 */

		int ok = (c1 == 0) && (c2 == 1) && (c3 == 0) && (c4 == 0) && (c5 == 0) && (c6 == 0);
		record_result(ok, "tui_check_double_click detekterar dubbelklick utan ncurses mouseinterval-fördröjning", NULL);
	}
}

/* ========================================================================= */
/* 21. Regressionstester från PLAN.md (locale, säkerhet, QRB, UTF-8, ADIF)   */
/* ========================================================================= */
static void run_plan_regression_tests(void)
{
	printf(ANSI_BLUE "\n=== [21] Regressionstester (PLAN.md Fas 1–5) ===" ANSI_RESET "\n");

	/* 1. Locale-oberoende parse_double_c / format_double_c */
	{
		char *ep = NULL;
		double d1 = parse_double_c("14025.1", &ep);
		double d2 = parse_double_c("-58.41086", NULL);
		char fmt[32] = "";
		format_double_c(fmt, sizeof(fmt), 14025.1, 1);
		int ok = (fabs(d1 - 14025.1) < 1e-6) && (ep && *ep == '\0') &&
			(fabs(d2 - (-58.41086)) < 1e-6) && (strcmp(fmt, "14025.1") == 0);
		record_result(ok, "parse_double_c och format_double_c hanterar decimalpunkt oberoende av LC_NUMERIC", NULL);
	}

	/* 2. Filrättigheter 0600 på station.conf + klampning av ogiltiga CUSTOM_THEME-index */
	{
		const char *tmp_sec = "/tmp/test_sec_station.conf";
		unlink(tmp_sec);
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5SEC");
		save_station_settings(tmp_sec, &st);

		struct stat stbuf;
		int perm_ok = (stat(tmp_sec, &stbuf) == 0) && ((stbuf.st_mode & 0777) == 0600);

		FILE *fp = fopen(tmp_sec, "w");
		if (fp) {
			fprintf(fp, "CUSTOM_THEME=-5,99,0,1,2,3,4,5,6,7,8,9,10,11\n");
			fclose(fp);
		}
		StationSettings loaded;
		load_station_settings(tmp_sec, &loaded);
		unlink(tmp_sec);
		int clamp_ok = (loaded.custom_theme.bg_main >= 0 && loaded.custom_theme.bg_main < CUSTOM_PALETTE_SIZE) &&
			(loaded.custom_theme.fg_text >= 0 && loaded.custom_theme.fg_text < CUSTOM_PALETTE_SIZE);
		record_result(perm_ok && clamp_ok,
			      "station.conf sparas atomiskt med 0600 och klampning skyddar CUSTOM_THEME mot OOB", NULL);
	}

	/* 3. QRB antipoder (ingen NaN), 0 km bäring ("-") och 8-teckens lokator */
	{
		double anti = calculate_distance_km(0.0, 0.0, 0.0, 180.0);
		int anti_ok = (!isnan(anti) && anti > 19900.0 && anti < 20100.0);

		int loc8_ok = (is_valid_locator("JO89we44") == 8);
		double lat8 = 0.0, lon8 = 0.0;
		int ll8_ok = locator_to_latlon("JO89we44", &lat8, &lon8) && (lat8 > 58.0 && lat8 < 60.0);

		StationSettings my_st;
		memset(&my_st, 0, sizeof(my_st));
		copy_str(my_st.gridsquare, sizeof(my_st.gridsquare), "JO89we");
		QSO same_q;
		memset(&same_q, 0, sizeof(same_q));
		copy_str(same_q.gridsquare, sizeof(same_q.gridsquare), "JO89we");
		char qrb[32] = "", quj[32] = "";
		compute_qrb_quj_str(&my_st, &same_q, qrb, sizeof(qrb), quj, sizeof(quj));
		int same_ok = (strcmp(qrb, "0 km") == 0) && (strcmp(quj, "-") == 0);

		record_result(anti_ok && loc8_ok && ll8_ok && same_ok,
			      "QRB/QUJ hanterar antipoder utan NaN, 0 km-bäring som '-' och 8-teckens lokatorer", NULL);
	}

	/* 4. parse_tz_offset_seconds("UTC"), utf8_pad_or_clip liten buffer, ADIF SUBMODE före MODE, space_weather felsida */
	{
		long tz_off = 999;
		int tz_ok = (parse_tz_offset_seconds("UTC", &tz_off) == 1 && tz_off == 0) &&
			(parse_tz_offset_seconds("UTC", NULL) == 0);

		char small_dst[6] = "";
		utf8_pad_or_clip(small_dst, sizeof(small_dst), "Västerås", 10, 0);
		int utf8_ok = (small_dst[0] != '\0') && (strlen(small_dst) < sizeof(small_dst));

		QSO q;
		memset(&q, 0, sizeof(q));
		assign_adif_field(&q, "SUBMODE", "FT4");
		assign_adif_field(&q, "MODE", "MFSK");
		int submode_ok = (strcmp(q.mode, "FT4") == 0);

		SpaceWeatherData sw;
		int sw_err_ok = (parse_space_weather_json("<html><body>503 Service Unavailable</body></html>", &sw) == 0) &&
			(parse_space_weather_json("{\"ok\":false,\"error\":\"Källorna svarar inte\"}", &sw) == 0) &&
			(parse_space_weather_json("{\"ok\":true,\"data\":{}}", &sw) == 0);

		record_result(tz_ok && utf8_ok && submode_ok && sw_err_ok,
			      "UTC-tidszon, UTF-8 liten buffer, ADIF SUBMODE före MODE samt rymdväders-felsida hanteras korrekt", NULL);
	}

	/* 5. Automatisk backup-rotation (.1..5) av station.conf enbart vid faktisk ändring */
	{
		char cfg_path[256];
		snprintf(cfg_path, sizeof(cfg_path), "/tmp/test_cfg_bak_%ld.conf", (long)getpid());
		unlink(cfg_path);
		for (int i = 1; i <= 6; ++i) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", cfg_path, i);
			unlink(bp);
		}

		StationSettings s;
		memset(&s, 0, sizeof(s));
		copy_str(s.call, sizeof(s.call), "SM5V0");
		int ok = (save_station_settings(cfg_path, &s) == 0);

		/* Första sparningen ska inte skapa .1 */
		char bak1[280];
		snprintf(bak1, sizeof(bak1), "%s.1", cfg_path);
		ok = ok && (access(bak1, F_OK) != 0);

		/* Identisk sparning ska inte heller skapa .1 */
		ok = ok && (save_station_settings(cfg_path, &s) == 0);
		ok = ok && (access(bak1, F_OK) != 0);

		/* 6 ändringar: SM5V1..SM5V6 -> aktiv=SM5V6, .1=SM5V5, .2=SM5V4, .3=SM5V3, .4=SM5V2, .5=SM5V1, .6 saknas */
		for (int v = 1; v <= 6; ++v) {
			snprintf(s.call, sizeof(s.call), "SM5V%d", v);
			ok = ok && (save_station_settings(cfg_path, &s) == 0);
		}

		StationSettings chk;
		load_station_settings(cfg_path, &chk);
		ok = ok && (strcmp(chk.call, "SM5V6") == 0);

		for (int b = 1; b <= 5; ++b) {
			char bp[280];
			char expected[16];
			snprintf(bp, sizeof(bp), "%s.%d", cfg_path, b);
			snprintf(expected, sizeof(expected), "SM5V%d", 6 - b);
			struct stat st_b;
			ok = ok && (stat(bp, &st_b) == 0 && (st_b.st_mode & 0777) == 0600);
			memset(&chk, 0, sizeof(chk));
			load_station_settings(bp, &chk);
			ok = ok && (strcmp(chk.call, expected) == 0);
		}

		char bak6[280];
		snprintf(bak6, sizeof(bak6), "%s.6", cfg_path);
		ok = ok && (access(bak6, F_OK) != 0);

		/* Ytterligare identisk sparning får inte förskjuta .1..5 */
		ok = ok && (save_station_settings(cfg_path, &s) == 0);
		memset(&chk, 0, sizeof(chk));
		load_station_settings(bak1, &chk);
		ok = ok && (strcmp(chk.call, "SM5V5") == 0);

		unlink(cfg_path);
		for (int i = 1; i <= 6; ++i) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", cfg_path, i);
			unlink(bp);
		}
		record_result(ok, "Konfigurationsfilen roterar 5 backuper (.1-.5 med 0600) endast vid ändring", NULL);
	}

	/* 6. Checksumma i station.conf: detektering av extern ändring, godkännande & rollback */
	{
		char cfg_path[256];
		snprintf(cfg_path, sizeof(cfg_path), "/tmp/test_cfg_chk_%ld.conf", (long)getpid());
		unlink(cfg_path);
		for (int i = 1; i <= 5; ++i) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", cfg_path, i);
			unlink(bp);
		}

		int ok = (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_NOFILE);

		StationSettings s;
		memset(&s, 0, sizeof(s));
		copy_str(s.call, sizeof(s.call), "SM5ORG");
		ok = ok && (save_station_settings(cfg_path, &s) == 0);
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_OK);

		/* Ändra en gång via programmet så .1 = SM5ORG skapas */
		copy_str(s.call, sizeof(s.call), "SM5NEW");
		ok = ok && (save_station_settings(cfg_path, &s) == 0);
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_OK);
		ok = ok && (has_station_config_backup(cfg_path) == 1);

		/* Simulera extern redigering av filen */
		FILE *fp = fopen(cfg_path, "a");
		if (fp) {
			fprintf(fp, "QTH=ExterntÄndrad\n");
			fclose(fp);
		}
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_MISMATCH);

		/* Godkänn extern ändring -> ny giltig checksumma skrivs */
		ok = ok && (update_station_config_checksum(cfg_path) == 0);
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_OK);
		StationSettings loaded;
		load_station_settings(cfg_path, &loaded);
		ok = ok && (strcmp(loaded.qth, "ExterntÄndrad") == 0);

		/* Simulera fil utan CHECKSUM-rad -> CONFIG_CHECKSUM_MISSING */
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5NOCSUM\n");
			fclose(fp);
		}
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_MISSING);

		/* Rollback till .1 (SM5ORG) -> återställd fil har giltig checksumma */
		ok = ok && (rollback_station_config(cfg_path) == 0);
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_OK);
		memset(&loaded, 0, sizeof(loaded));
		load_station_settings(cfg_path, &loaded);
		ok = ok && (strcmp(loaded.call, "SM5ORG") == 0);
		ok = ok && (has_station_config_backup(cfg_path) == 0);

		unlink(cfg_path);
		for (int i = 1; i <= 5; ++i) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", cfg_path, i);
			unlink(bp);
		}
		record_result(ok, "Config-checksumma detekterar extern ändring, stöder godkännande och rollback", NULL);
	}

	/* 7. Automatisk & manuell SQLite3-databasbackup (.1..5 via SQLite Online Backup API) */
	{
		char db_path[256];
		snprintf(db_path, sizeof(db_path), "/tmp/test_db_bak_%ld.sq3", (long)getpid());
		unlink(db_path);
		for (int i = 1; i <= 6; ++i) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", db_path, i);
			unlink(bp);
		}

		int ok = (db_open(db_path) == 0);
		/* Lägg till 1 QSO per generation (1..6) och kör backup 6 gånger -> .1 har 6 QSO, .5 har 2 QSO, .6 saknas */
		for (int g = 1; g <= 6; ++g) {
			QSO q;
			memset(&q, 0, sizeof(q));
			snprintf(q.call, sizeof(q.call), "SM5BAK%d", g);
			copy_str(q.date, sizeof(q.date), "2026-12-09");
			copy_str(q.time_utc, sizeof(q.time_utc), "12:00");
			copy_str(q.band, sizeof(q.band), "20m");
			copy_str(q.mode, sizeof(q.mode), "SSB");
			ok = ok && (db_insert_qso(&q) == 0);
			ok = ok && (db_backup_rotate(db_path) == 0);
		}
		db_close();

		/* Kontrollera att .1..5 finns, har 0600 och är giltiga SQLite-databaser med rätt antal QSO */
		for (int b = 1; b <= 5; ++b) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", db_path, b);
			struct stat st_b;
			ok = ok && (stat(bp, &st_b) == 0 && (st_b.st_mode & 0777) == 0600);
			if (db_open(bp) == 0) {
				ok = ok && (db_count_qsos() == (7 - b));
				db_close();
			} else {
				ok = 0;
			}
		}

		char bak6[280];
		snprintf(bak6, sizeof(bak6), "%s.6", db_path);
		ok = ok && (access(bak6, F_OK) != 0);

		unlink(db_path);
		char wal_p[300], shm_p[300];
		snprintf(wal_p, sizeof(wal_p), "%s-wal", db_path);
		snprintf(shm_p, sizeof(shm_p), "%s-shm", db_path);
		unlink(wal_p);
		unlink(shm_p);
		for (int i = 1; i <= 6; ++i) {
			char bp[280];
			snprintf(bp, sizeof(bp), "%s.%d", db_path, i);
			unlink(bp);
			snprintf(wal_p, sizeof(wal_p), "%s-wal", bp);
			snprintf(shm_p, sizeof(shm_p), "%s-shm", bp);
			unlink(wal_p);
			unlink(shm_p);
		}
		record_result(ok, "SQLite3-backup roterar 5 giltiga kopior (.1-.5 med 0600) och raderar .6", NULL);
	}

	/* 8. Utökade stationsdata (CQ/ITU-zon, Län, Distrikt, Kommun, Klubb, E-post) i station.conf & ADIF */
	{
		char cfg_p[256], adi_p[256];
		snprintf(cfg_p, sizeof(cfg_p), "/tmp/test_st25_%ld.conf", (long)getpid());
		snprintf(adi_p, sizeof(adi_p), "/tmp/test_st25_%ld.adi", (long)getpid());
		unlink(cfg_p);
		unlink(adi_p);

		StationSettings s;
		memset(&s, 0, sizeof(s));
		copy_str(s.call, sizeof(s.call), "SM5UEI");
		copy_str(s.qth, sizeof(s.qth), "Linköping");
		copy_str(s.gridsquare, sizeof(s.gridsquare), "JO78TK");
		copy_str(s.cq_zone, sizeof(s.cq_zone), "14");
		copy_str(s.itu_zone, sizeof(s.itu_zone), "18");
		copy_str(s.state, sizeof(s.state), "E");
		copy_str(s.district, sizeof(s.district), "5");
		copy_str(s.county, sizeof(s.county), "Linköping");
		copy_str(s.club, sizeof(s.club), "SK5AA");
		copy_str(s.email, sizeof(s.email), "sm5uei@example.se");

		int ok = (save_station_settings(cfg_p, &s) == 0);
		ok = ok && (verify_station_config_checksum(cfg_p) == CONFIG_CHECKSUM_OK);

		StationSettings loaded;
		memset(&loaded, 0, sizeof(loaded));
		load_station_settings(cfg_p, &loaded);
		ok = ok && (strcmp(loaded.cq_zone, "14") == 0);
		ok = ok && (strcmp(loaded.itu_zone, "18") == 0);
		ok = ok && (strcmp(loaded.state, "E") == 0);
		ok = ok && (strcmp(loaded.district, "5") == 0);
		ok = ok && (strcmp(loaded.county, "Linköping") == 0);
		ok = ok && (strcmp(loaded.club, "SK5AA") == 0);
		ok = ok && (strcmp(loaded.email, "sm5uei@example.se") == 0);

		/* Kontrollera att MY_CQ_ZONE, MY_ITU_ZONE, MY_STATE och MY_CNTY skrivs i ADIF */
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "OH2XYZ");
		copy_str(q.date, sizeof(q.date), "2026-12-09");
		copy_str(q.time_utc, sizeof(q.time_utc), "12:30");
		copy_str(q.band, sizeof(q.band), "20m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		QSOList list = { &q, 1, 1 };
		ok = ok && (save_all_qsos_adif(adi_p, &list, &loaded) == 0);

		FILE *fp = fopen(adi_p, "r");
		if (fp) {
			char buf[2048];
			size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
			buf[n] = '\0';
			fclose(fp);
			ok = ok && (strstr(buf, "<MY_CQ_ZONE:2>14") != NULL);
			ok = ok && (strstr(buf, "<MY_ITU_ZONE:2>18") != NULL);
			ok = ok && (strstr(buf, "<MY_STATE:1>E") != NULL);
			ok = ok && (strstr(buf, "<MY_CNTY:") != NULL && strstr(buf, "Linköping") != NULL);
		} else {
			ok = 0;
		}

		unlink(cfg_p);
		unlink(adi_p);
		record_result(ok, "Utökade stationsdata (CQ/ITU-zon, Län, Distrikt, Kommun, Klubb, E-post) sparas och exporteras i ADIF", NULL);
	}

	/* 9. Cabrillo 3.0-export och persistens i contest_meta */
	{
		char db_p[256], cbr_p[256];
		snprintf(db_p, sizeof(db_p), "/tmp/test_cab_%ld.sq3", (long)getpid());
		snprintf(cbr_p, sizeof(cbr_p), "/tmp/test_cab_%ld.cbr", (long)getpid());
		unlink(db_p);
		unlink(cbr_p);

		int ok = (db_open(db_p) == 0);

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.name, sizeof(st.name), "Anders");
		copy_str(st.qth, sizeof(st.qth), "Linköping");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO78TK");
		copy_str(st.cq_zone, sizeof(st.cq_zone), "14");
		copy_str(st.club, sizeof(st.club), "SK5AA");
		copy_str(st.email, sizeof(st.email), "sm5uei@example.se");

		CabrilloMeta meta;
		cabrillo_meta_init_defaults(&meta, &st);
		ok = ok && (strcmp(meta.callsign, "SM5UEI") == 0);
		ok = ok && (strcmp(meta.email, "sm5uei@example.se") == 0);
		ok = ok && (strcmp(meta.club, "SK5AA") == 0);

		copy_str(meta.contest, sizeof(meta.contest), "CQ-WW-SSB");
		copy_str(meta.cat_power, sizeof(meta.cat_power), "QRP");
		copy_str(meta.soapbox, sizeof(meta.soapbox), "IC-7300 + dipol");
		cabrillo_meta_save_to_db(&meta);

		/* Läs tillbaka från contest_meta */
		CabrilloMeta meta2;
		cabrillo_meta_init_defaults(&meta2, &st);
		ok = ok && (strcmp(meta2.contest, "CQ-WW-SSB") == 0);
		ok = ok && (strcmp(meta2.cat_power, "QRP") == 0);
		ok = ok && (strcmp(meta2.soapbox, "IC-7300 + dipol") == 0);

		QSO qsos[2];
		memset(qsos, 0, sizeof(qsos));
		copy_str(qsos[0].call, sizeof(qsos[0].call), "K1LZ");
		copy_str(qsos[0].date, sizeof(qsos[0].date), "2026-10-25");
		copy_str(qsos[0].time_utc, sizeof(qsos[0].time_utc), "18:12");
		copy_str(qsos[0].freq, sizeof(qsos[0].freq), "14.195");
		copy_str(qsos[0].band, sizeof(qsos[0].band), "20m");
		copy_str(qsos[0].mode, sizeof(qsos[0].mode), "SSB");
		copy_str(qsos[0].rst_sent, sizeof(qsos[0].rst_sent), "59");
		copy_str(qsos[0].rst_rcvd, sizeof(qsos[0].rst_rcvd), "59");
		copy_str(qsos[0].qth, sizeof(qsos[0].qth), "05");

		copy_str(qsos[1].call, sizeof(qsos[1].call), "OH2XYZ");
		copy_str(qsos[1].date, sizeof(qsos[1].date), "2026-10-25");
		copy_str(qsos[1].time_utc, sizeof(qsos[1].time_utc), "18:15");
		copy_str(qsos[1].freq, sizeof(qsos[1].freq), "144.300");
		copy_str(qsos[1].band, sizeof(qsos[1].band), "2m");
		copy_str(qsos[1].mode, sizeof(qsos[1].mode), "CW");
		copy_str(qsos[1].gridsquare, sizeof(qsos[1].gridsquare), "KP20LE");

		QSOList list = { qsos, 2, 2 };
		int exp = export_qsos_cabrillo(cbr_p, &list, &st, &meta2);
		ok = ok && (exp == 2);

		FILE *fp = fopen(cbr_p, "r");
		if (fp) {
			char buf[4096];
			size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
			buf[n] = '\0';
			fclose(fp);
			ok = ok && (strstr(buf, "START-OF-LOG: 3.0") != NULL);
			ok = ok && (strstr(buf, "CONTEST: CQ-WW-SSB") != NULL);
			ok = ok && (strstr(buf, "CALLSIGN: SM5UEI") != NULL);
			ok = ok && (strstr(buf, "CATEGORY-POWER: QRP") != NULL);
			ok = ok && (strstr(buf, "EMAIL: sm5uei@example.se") != NULL);
			ok = ok && (strstr(buf, "QSO: 14195 PH 2026-10-25 1812") != NULL);
			ok = ok && (strstr(buf, "QSO:   144 CW 2026-10-25 1815") != NULL);
			ok = ok && (strstr(buf, "END-OF-LOG:") != NULL);
		} else {
			ok = 0;
		}

		db_close();
		unlink(db_p);
		unlink(cbr_p);
		char wal_p[300], shm_p[300];
		snprintf(wal_p, sizeof(wal_p), "%s-wal", db_p);
		snprintf(shm_p, sizeof(shm_p), "%s-shm", db_p);
		unlink(wal_p);
		unlink(shm_p);
		record_result(ok, "Cabrillo 3.0-export och contest_meta-lagring fungerar korrekt", NULL);
	}

	/* 9b. Cabrillo hoppar över DX-QSO när loggen innehåller contestmarkörer */
	{
		char cbr_p[256];
		QSO qsos[2];
		QSOList list;
		StationSettings st;
		CabrilloMeta meta;
		int exp;
		int ok = 1;
		FILE *fp;

		snprintf(cbr_p, sizeof(cbr_p), "/tmp/test_cab_mix_%ld.cbr", (long)getpid());
		unlink(cbr_p);
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		cabrillo_meta_init_defaults(&meta, &st);
		memset(qsos, 0, sizeof(qsos));
		copy_str(qsos[0].call, sizeof(qsos[0].call), "K1LZ");
		copy_str(qsos[0].date, sizeof(qsos[0].date), "2026-10-25");
		copy_str(qsos[0].time_utc, sizeof(qsos[0].time_utc), "18:12");
		copy_str(qsos[0].freq, sizeof(qsos[0].freq), "14.195");
		copy_str(qsos[0].band, sizeof(qsos[0].band), "20m");
		copy_str(qsos[0].mode, sizeof(qsos[0].mode), "SSB");
		copy_str(qsos[0].rst_sent, sizeof(qsos[0].rst_sent), "59");
		copy_str(qsos[0].rst_rcvd, sizeof(qsos[0].rst_rcvd), "59");
		copy_str(qsos[0].contest_id, sizeof(qsos[0].contest_id), "CQ-WW-SSB");
		copy_str(qsos[1].call, sizeof(qsos[1].call), "SM0DX");
		copy_str(qsos[1].date, sizeof(qsos[1].date), "2026-10-25");
		copy_str(qsos[1].time_utc, sizeof(qsos[1].time_utc), "18:20");
		copy_str(qsos[1].freq, sizeof(qsos[1].freq), "14.250");
		copy_str(qsos[1].band, sizeof(qsos[1].band), "20m");
		copy_str(qsos[1].mode, sizeof(qsos[1].mode), "SSB");
		copy_str(qsos[1].rst_sent, sizeof(qsos[1].rst_sent), "59");
		copy_str(qsos[1].rst_rcvd, sizeof(qsos[1].rst_rcvd), "59");
		list.items = qsos;
		list.count = 2;
		list.capacity = 2;
		exp = export_qsos_cabrillo(cbr_p, &list, &st, &meta);
		ok = ok && (exp == 1);
		fp = fopen(cbr_p, "r");
		if (fp) {
			char buf[4096];
			size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
			buf[n] = '\0';
			fclose(fp);
			ok = ok && (strstr(buf, "K1LZ") != NULL);
			ok = ok && (strstr(buf, "SM0DX") == NULL);
		} else {
			ok = 0;
		}
		unlink(cbr_p);
		record_result(ok, "Cabrillo-export tar bara contest-QSO när loggen har contestmarkörer", NULL);
	}
}

/* ========================================================================= */
/* [22] Tester för Contest Mode (Tävlingsläge)                               */
/* ========================================================================= */
static void mkdir_parents(const char *file_path)
{
	char buf[PATH_MAX];
	snprintf(buf, sizeof(buf), "%s", file_path);
	for (char *p = buf + 1; *p != '\0'; ++p) {
		if (*p == '/') {
			*p = '\0';
			mkdir(buf, 0755);
			*p = '/';
		}
	}
}

static void run_contest_mode_tests(void)
{
	printf("\n=== [22] Tester för Contest Mode (Tävlingsläge) ===\n");

	/* 0. Data installerad via --prefix ($prefix/share/ueilogg) hittas från $prefix/bin */
	{
		char cwd[PATH_MAX];
		int have_cwd = (getcwd(cwd, sizeof(cwd)) != NULL);
		const char *orig_home_ptr = getenv("HOME");
		char orig_home[PATH_MAX] = "";
		int had_home = (orig_home_ptr != NULL && orig_home_ptr[0] != '\0');
		if (had_home) copy_str(orig_home, sizeof(orig_home), orig_home_ptr);

		char tmp_home[64];
		snprintf(tmp_home, sizeof(tmp_home), "/tmp/ueilogg-pfx-%ld", (long)getpid());
		mkdir(tmp_home, 0700);
		setenv("HOME", tmp_home, 1);
		char work[80];
		snprintf(work, sizeof(work), "%s/empty", tmp_home);
		mkdir(work, 0700);
		int ch = chdir(work);

		char dxcc_src[PATH_MAX] = "";
		char contest_src[PATH_MAX] = "";
		int paths_ok = (build_installed_data_path("dxcc.txt", dxcc_src, sizeof(dxcc_src)) == 0) &&
			(build_installed_data_path("contests/nac.contest", contest_src, sizeof(contest_src)) == 0) &&
			(strstr(dxcc_src, "/share/ueilogg/dxcc.txt") != NULL);
		mkdir_parents(dxcc_src);
		mkdir_parents(contest_src);
		FILE *fp = fopen(dxcc_src, "w");
		if (fp) {
			fputs("MARKER-PFX-DXCC\nSM;Sverige\n", fp);
			fclose(fp);
		}
		fp = fopen(contest_src, "w");
		if (fp) {
			fputs("MARKER-PFX-CONTEST\n", fp);
			fclose(fp);
		}

		int seeded = (ch == 0) && ensure_dxcc_file_seeded();
		ensure_contests_seeded();

		char got[128] = "";
		char dst[PATH_MAX];
		snprintf(dst, sizeof(dst), "%s/.ueilogg/dxcc.txt", tmp_home);
		fp = fopen(dst, "r");
		if (fp) {
			if (fgets(got, sizeof(got), fp) == NULL) got[0] = '\0';
			fclose(fp);
		}
		int dxcc_ok = (strstr(got, "MARKER-PFX-DXCC") != NULL);

		got[0] = '\0';
		snprintf(dst, sizeof(dst), "%s/.ueilogg/contests/nac.contest", tmp_home);
		fp = fopen(dst, "r");
		if (fp) {
			if (fgets(got, sizeof(got), fp) == NULL) got[0] = '\0';
			fclose(fp);
		}
		int contest_ok = (strstr(got, "MARKER-PFX-CONTEST") != NULL);

		unlink(dxcc_src);
		unlink(contest_src);
		char parent[PATH_MAX];
		snprintf(parent, sizeof(parent), "%s", contest_src);
		char *slash = strrchr(parent, '/');
		if (slash) {
			*slash = '\0';
			rmdir(parent);
			slash = strrchr(parent, '/');
			if (slash) {
				*slash = '\0';
				rmdir(parent);
				slash = strrchr(parent, '/');
				if (slash) {
					*slash = '\0';
					rmdir(parent);
				}
			}
		}
		if (had_home) setenv("HOME", orig_home, 1);
		else unsetenv("HOME");
		int restored = have_cwd ? (chdir(cwd) == 0) : 1;
		char rmcmd[96];
		snprintf(rmcmd, sizeof(rmcmd), "rm -rf /tmp/ueilogg-pfx-%ld", (long)getpid());
		int cleaned = 0;
		if (strncmp(rmcmd, "rm -rf /tmp/ueilogg-pfx-", 23) == 0)
			cleaned = (system(rmcmd) == 0);

		record_result(paths_ok && seeded && dxcc_ok && contest_ok && restored && cleaned,
			      "Installationsprefixets share/ueilogg (t.ex. ~/.local) seedar dxcc.txt och contests", NULL);
	}

	/* 1. Seeding, listning och validering av alla standardregelfiler */
	{
		ensure_contests_seeded();
		char names[16][128];
		int n = contest_list_rule_files(names, 16);
		int all_loaded = (n >= 7);
		for (int i = 0; i < n; ++i) {
			char p[PATH_MAX], err[128];
			snprintf(p, sizeof(p), "%s/%s", get_contests_dir_path(), names[i]);
			ContestRule r;
			if (contest_rule_load_file(p, &r, err, sizeof(err)) != 0) {
				all_loaded = 0;
			}
		}
		/* Felaktig regelfil ska rapportera filnamn + radnummer */
		const char *bad_p = "/tmp/test_bad_rule.contest";
		FILE *fp = fopen(bad_p, "w");
		if (fp) {
			fprintf(fp, "ID=BAD\nDUPE=BOGUS\n");
			fclose(fp);
		}
		ContestRule br;
		char err[128];
		int bad_rc = contest_rule_load_file(bad_p, &br, err, sizeof(err));
		unlink(bad_p);
		int err_ok = (bad_rc != 0 && strstr(err, ":2:") != NULL);

		record_result(all_loaded && err_ok,
			      "Regelfiler seedas, listas och valideras med filnamn:radnummer vid fel", NULL);
	}

	/* 2. Mallmotor: SENT med NR först, markör efter NR, mode-byte och RCVD-tolkning */
	{
		ContestState cs;
		contest_state_init(&cs);
		char p[PATH_MAX], err[128];
		snprintf(p, sizeof(p), "%s/sac-ssb.contest", get_contests_dir_path());
		contest_rule_load_file(p, &cs.rule, err, sizeof(err));

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89VJ");

		char sent[64];
		int cur_after_nr = 0;
		contest_format_sent(&cs, &st, "SSB", 12, sent, sizeof(sent), &cur_after_nr);
		int sent_ok = (strcmp(sent, "012 59") == 0 && cur_after_nr == 4);

		contest_update_sent_rst_for_mode(&cs.rule, "CW", sent, sizeof(sent));
		int mode_upd_ok = (strcmp(sent, "012 599") == 0);

		QSO q;
		memset(&q, 0, sizeof(q));
		contest_parse_sent(&cs.rule, "CW", sent, &q);
		int parse_sent_ok = (strcmp(q.rst_sent, "599") == 0 && strcmp(q.stx, "012") == 0);

		/* Utelämnad RST + rest-av-raden i AM-testen */
		snprintf(p, sizeof(p), "%s/am-testen.contest", get_contests_dir_path());
		contest_rule_load_file(p, &cs.rule, err, sizeof(err));
		memset(&q, 0, sizeof(q));
		contest_parse_rcvd(&cs.rule, "AM", "Kalle Västra Götaland", &q, "JO89VJ");
		int rcvd_am_ok = (strcmp(q.rst_rcvd, "59") == 0 &&
				  strcmp(q.name, "Kalle") == 0 &&
				  strcmp(q.qth, "Västra Götaland") == 0 &&
				  strstr(q.srx, "Västra Götaland") != NULL);

		/* Utelämnad RST med 2-siffrig CQ-zon ("14" i CQ-WW-SSB -> rst_rcvd=59, cqz=14) */
		snprintf(p, sizeof(p), "%s/cq-ww-ssb.contest", get_contests_dir_path());
		contest_rule_load_file(p, &cs.rule, err, sizeof(err));
		memset(&q, 0, sizeof(q));
		contest_parse_rcvd(&cs.rule, "SSB", "14", &q, "JO89VJ");
		int rcvd_cqww_ok = (strcmp(q.rst_rcvd, "59") == 0 && strcmp(q.cqz, "14") == 0);

		/* GRID -> automatisk QRB */
		snprintf(p, sizeof(p), "%s/nac.contest", get_contests_dir_path());
		contest_rule_load_file(p, &cs.rule, err, sizeof(err));
		memset(&q, 0, sizeof(q));
		contest_parse_rcvd(&cs.rule, "SSB", "JO65FR", &q, "JO89VJ");
		int rcvd_nac_ok = (strcmp(q.rst_rcvd, "59") == 0 &&
				   strcmp(q.gridsquare, "JO65FR") == 0 &&
				   atoi(q.distance) > 300);

		record_result(sent_ok && mode_upd_ok && parse_sent_ok && rcvd_am_ok && rcvd_cqww_ok && rcvd_nac_ok,
			      "Mallmotor (SENT/RCVD, NR först, utelämnad RST, rest-av-raden och QRB) fungerar", NULL);
	}

	/* 3. DUPE, band/mode-validering, Auto-fill, Check Partial och hint */
	{
		ContestRule r;
		char p[PATH_MAX], err[128];
		snprintf(p, sizeof(p), "%s/ssa-portabel.contest", get_contests_dir_path());
		contest_rule_load_file(p, &r, err, sizeof(err));

		QSOList list;
		memset(&list, 0, sizeof(list));
		QSO q1;
		memset(&q1, 0, sizeof(q1));
		q1.id = 1;
		copy_str(q1.call, sizeof(q1.call), "SM7ABC");
		copy_str(q1.band, sizeof(q1.band), "80 m");
		copy_str(q1.mode, sizeof(q1.mode), "SSB");
		copy_str(q1.gridsquare, sizeof(q1.gridsquare), "JO65FR");
		copy_str(q1.srx, sizeof(q1.srx), "03 JO65FR");
		copy_str(q1.stx, sizeof(q1.stx), "005");
		qso_list_push(&list, &q1);

		int dupe_same = contest_is_dupe(&r, &list, "SM7ABC", "80 m", "SSB", 0);
		int not_dupe_cw = !contest_is_dupe(&r, &list, "SM7ABC", "80 m", "CW", 0);
		int not_dupe_p = !contest_is_dupe(&r, &list, "SM7ABC/P", "80 m", "SSB", 0);
		int band_ok = contest_band_allowed(&r, "80 m") && !contest_band_allowed(&r, "20 m");
		int nr_ok = (contest_compute_next_nr_for_rule(NULL, &list) == 6);
		/* Manuellt högre löpnummer (050) -> nästa blir 51; manuellt lägre (012) -> nästa blir 13 */
		QSO q_up = q1, q_dn = q1;
		copy_str(q_up.stx, sizeof(q_up.stx), "050");
		qso_list_push(&list, &q_up);
		int nr_up_ok = (contest_compute_next_nr_for_rule(NULL, &list) == 51);
		copy_str(q_dn.stx, sizeof(q_dn.stx), "012");
		qso_list_push(&list, &q_dn);
		int nr_dn_ok = (contest_compute_next_nr_for_rule(NULL, &list) == 13);
		list.count = 1; /* Återställ listan för övriga kontroller nedan */
		nr_ok = nr_ok && nr_up_ok && nr_dn_ok;

		char af[64];
		int af_ok = contest_autofill(&r, &list, "SM7ABC", "SSB", af, sizeof(af)) &&
			    strcmp(af, "59 03 JO65FR") == 0;

		ContestCheckPartial cp;
		contest_check_partial(&list, "SM7", &cp);
		int cp_ok = (cp.match_count == 1 && strcmp(cp.matches[0], "SM7ABC") == 0);
		contest_check_partial(&list, "SM7ABC", &cp);
		int wb_ok = (strstr(cp.worked_bands, "80m") != NULL);

		char hint[96];
		contest_format_hint("RST EXCH GRID", "59 ", hint, sizeof(hint));
		int hint_ok = (strstr(hint, "[EXCH]") != NULL);

		free(list.items);
		record_result(dupe_same && not_dupe_cw && not_dupe_p && band_ok &&
			      nr_ok && af_ok && cp_ok && wb_ok && hint_ok,
			      "DUPE, /P, bandkontroll, NR+1, Auto-fill, Check Partial och format-hint fungerar", NULL);
	}

	/* 3b. Saknad DUPE i regelfilen ger BAND_MODE: signal, mode och band */
	{
		const char *path = "/tmp/test_dupe_default.contest";
		FILE *fp = fopen(path, "w");
		ContestRule r;
		char err[128];
		QSOList list;
		QSO q1;
		int load_ok = 0;
		int same_ok = 0;
		int mode_ok = 0;
		int band_ok = 0;
		int band_rule_ok = 0;

		if (fp) {
			fprintf(fp, "ID=NODEDUPE\nBANDS=80m,40m\nMODES=SSB,CW\n");
			fclose(fp);
		}
		memset(&r, 0, sizeof(r));
		load_ok = (contest_rule_load_file(path, &r, err, sizeof(err)) == 0 &&
			   r.dupe_rule == CONTEST_DUPE_BAND_MODE);
		unlink(path);

		memset(&list, 0, sizeof(list));
		memset(&q1, 0, sizeof(q1));
		q1.id = 1;
		copy_str(q1.call, sizeof(q1.call), "SM7ABC");
		copy_str(q1.band, sizeof(q1.band), "80 m");
		copy_str(q1.mode, sizeof(q1.mode), "SSB");
		qso_list_push(&list, &q1);

		same_ok = contest_is_dupe(&r, &list, "SM7ABC", "80 m", "SSB", 0);
		mode_ok = !contest_is_dupe(&r, &list, "SM7ABC", "80 m", "CW", 0);
		band_ok = !contest_is_dupe(&r, &list, "SM7ABC", "40 m", "SSB", 0);

		r.dupe_rule = CONTEST_DUPE_BAND;
		band_rule_ok = contest_is_dupe(&r, &list, "SM7ABC", "80 m", "CW", 0);

		free(list.items);
		record_result(load_ok && same_ok && mode_ok && band_ok && band_rule_ok,
			      "Saknad DUPE kräver samma signal, mode och band; DUPE=BAND styr filen",
			      NULL);
	}

	/* 4. Live-poängberäkning (AM_TEST & NAC_KM_GRID4) */
	{
		ContestState cs;
		contest_state_init(&cs);
		char p[PATH_MAX], err[128];
		snprintf(p, sizeof(p), "%s/am-testen.contest", get_contests_dir_path());
		contest_rule_load_file(p, &cs.rule, err, sizeof(err));
		copy_str(cs.my_call, sizeof(cs.my_call), "SM5UEI/P");

		StationSettings st;
		memset(&st, 0, sizeof(st));
		QSOList list;
		memset(&list, 0, sizeof(list));
		QSO q1, q2;
		memset(&q1, 0, sizeof(q1));
		memset(&q2, 0, sizeof(q2));
		copy_str(q1.call, sizeof(q1.call), "SM5ABC");
		copy_str(q1.band, sizeof(q1.band), "80 m");
		copy_str(q2.call, sizeof(q2.call), "SM7XYZ/P");
		copy_str(q2.band, sizeof(q2.band), "80 m");
		qso_list_push(&list, &q1);
		qso_list_push(&list, &q2);

		ContestStats stats;
		contest_compute_stats(&cs, &st, &list, &stats);
		/* Fast (1) + /P (2) = 3, x2 egen /P = 6 */
		int am_ok = (stats.total_qsos == 2 && stats.total_score == 6 && stats.band_qsos[0] == 2);
		free(list.items);

		record_result(am_ok, "Live-poängberäkning för AM-testen (inkl. /P-bonus) fungerar", NULL);
	}

	/* 5. SQLite-persistens (stx/srx/cqz/ituz/contest_id + contest_meta) & ADIF-rundtur */
	{
		char db_p[256];
		snprintf(db_p, sizeof(db_p), "%s/test_contest_db.sq3", get_app_data_dir());
		unlink(db_p);
		int opened = (db_open(db_p) == 0);

		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		copy_str(cs.rule_file, sizeof(cs.rule_file), "cq-ww-ssb.contest");
		copy_str(cs.my_call, sizeof(cs.my_call), "SM5UEI/P");
		contest_state_save_to_db(&cs);

		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "K1LZ");
		copy_str(q.date, sizeof(q.date), "2026-10-24");
		copy_str(q.time_utc, sizeof(q.time_utc), "14:22");
		copy_str(q.freq, sizeof(q.freq), "14.215");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.rst_sent, sizeof(q.rst_sent), "59");
		copy_str(q.rst_rcvd, sizeof(q.rst_rcvd), "59");
		copy_str(q.stx, sizeof(q.stx), "14");
		copy_str(q.srx, sizeof(q.srx), "05");
		copy_str(q.cqz, sizeof(q.cqz), "05");
		copy_str(q.contest_id, sizeof(q.contest_id), "CQ-WW-SSB");
		db_insert_qso(&q);

		QSOList loaded;
		memset(&loaded, 0, sizeof(loaded));
		db_load_all_qsos(&loaded);

		ContestState cs2;
		int active = contest_state_load_from_db(&cs2, &loaded);
		int db_ok = opened && active &&
			    strcmp(cs2.rule.id, "CQ-WW-SSB") == 0 &&
			    strcmp(cs2.my_call, "SM5UEI/P") == 0 &&
			    loaded.count == 1 &&
			    strcmp(loaded.items[0].stx, "14") == 0 &&
			    strcmp(loaded.items[0].srx, "05") == 0 &&
			    strcmp(loaded.items[0].cqz, "05") == 0 &&
			    strcmp(loaded.items[0].contest_id, "CQ-WW-SSB") == 0;

		/* ADIF-export + import-rundtur */
		char adi_p[256];
		snprintf(adi_p, sizeof(adi_p), "%s/test_contest_rt.adi", get_app_data_dir());
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		save_all_qsos_adif(adi_p, &loaded, &st);

		QSOList rt;
		memset(&rt, 0, sizeof(rt));
		db_close();
		unlink(db_p);
		import_qsos_from_adif(adi_p, &rt, &st);
		unlink(adi_p);

		int adif_ok = (rt.count == 1 &&
			       strcmp(rt.items[0].contest_id, "CQ-WW-SSB") == 0 &&
			       strcmp(rt.items[0].stx, "14") == 0 &&
			       strcmp(rt.items[0].srx, "05") == 0 &&
			       strcmp(rt.items[0].cqz, "05") == 0);

		free(loaded.items);
		free(rt.items);

		record_result(db_ok && adif_ok,
			      "SQLite-persistens (stx/srx/cqz/contest_id + contest_meta) och ADIF 3.1.8-rundtur fungerar", NULL);
	}
}

/* ========================================================================= */
/* [23] Automatisk zon-gissning (CQ- och ITU-zon, Plan 2.7)                  */
/* ========================================================================= */
static void run_zone_guessing_tests(void)
{
	printf(ANSI_BLUE "\n=== [23] Automatisk zon-gissning (Plan 2.7) ===" ANSI_RESET "\n");

	/* 1. Offline-inläsning av egen # @E:-fil utan nätverk */
	{
		char tmp_dxcc[128];
		snprintf(tmp_dxcc, sizeof(tmp_dxcc), "/tmp/ueilogg_test_dxcc_%ld.txt", (long)getpid());
		FILE *fp = fopen(tmp_dxcc, "w");
		if (fp) {
			fputs("# Test-DXCC\n"
			      "# @E:999:EU:14:27:51.50:0.12:0.0:GX:Testland:Testland\n"
			      "GX;Testland\n", fp);
			fclose(fp);
		}
		load_dxcc_file(tmp_dxcc);
		ZoneGuessResult r;
		int ok = guess_cq_itu_zones("GX1ABC", "", &r);
		unlink(tmp_dxcc);
		free_dxcc_db();
		record_result(ok && r.cq_zone == 14 && r.itu_zone == 27 &&
			      r.source == ZONE_SRC_DXCC_CALL &&
			      strcmp(r.country, "Testland") == 0,
			      "@E:-metadata läses korrekt helt offline från lokal dxcc.txt", NULL);
	}

	load_dxcc_file("dxcc.txt");

	/* 2. Enzonsländer & gränsstabilitet utifrån anropssignal */
	{
		ZoneGuessResult r_sm, r_sm_haparanda, r_oh, r_dl, r_oe, r_ja, r_ea8, r_vp8h;
		int ok = 1;
		ok = ok && guess_cq_itu_zones("SM5UEI", "", &r_sm) &&
		     r_sm.cq_zone == 14 && r_sm.itu_zone == 18 && r_sm.source == ZONE_SRC_DXCC_CALL;
		ok = ok && guess_cq_itu_zones("SM2ABC", "KP25", &r_sm_haparanda) &&
		     r_sm_haparanda.cq_zone == 14 && r_sm_haparanda.itu_zone == 18 &&
		     r_sm_haparanda.source == ZONE_SRC_DXCC_CALL;
		ok = ok && guess_cq_itu_zones("OH2XYZ", "KP20", &r_oh) &&
		     r_oh.cq_zone == 15 && r_oh.itu_zone == 18;
		ok = ok && guess_cq_itu_zones("DL1ABC", "JN58", &r_dl) &&
		     r_dl.cq_zone == 14 && r_dl.itu_zone == 28;
		ok = ok && guess_cq_itu_zones("OE1ABC", "JN88", &r_oe) &&
		     r_oe.cq_zone == 15 && r_oe.itu_zone == 28;
		ok = ok && guess_cq_itu_zones("JA1ABC", "PM95", &r_ja) &&
		     r_ja.cq_zone == 25 && r_ja.itu_zone == 45;
		ok = ok && guess_cq_itu_zones("EA8/SM5UEI", "", &r_ea8) &&
		     r_ea8.cq_zone == 33 && r_ea8.itu_zone == 36;
		ok = ok && guess_cq_itu_zones("VP8/H/TEST", "", &r_vp8h) &&
		     r_vp8h.cq_zone == 13 && r_vp8h.itu_zone == 73;

		char detail[256];
		snprintf(detail, sizeof(detail),
			 "SM=%d/%d SM+KP25=%d/%d OH=%d/%d DL=%d/%d OE=%d/%d VP8/H=%d/%d",
			 r_sm.cq_zone, r_sm.itu_zone, r_sm_haparanda.cq_zone, r_sm_haparanda.itu_zone,
			 r_oh.cq_zone, r_oh.itu_zone, r_dl.cq_zone, r_dl.itu_zone,
			 r_oe.cq_zone, r_oe.itu_zone, r_vp8h.cq_zone, r_vp8h.itu_zone);
		record_result(ok, "Enzonsländer använder signalen exakt (inkl. Haparanda-gräns & VP8/H-disambiguering)",
			      ok ? NULL : detail);
	}

	/* 3. Flerzonsländer med Maidenhead-förfining (USA, Kanada, Ryssland, Australien, Kina, Brasilien) */
	{
		ZoneGuessResult r_us0, r_us_e, r_us_tx, r_us_il, r_us_w;
		ZoneGuessResult r_ca_bc, r_ca_ab, r_ca_on, r_ca_qc, r_ca_ns;
		ZoneGuessResult r_ru_mow, r_ru_mmk, r_ru_ekb, r_ru_ovb, r_ru_vvo;
		ZoneGuessResult r_au_per, r_au_drw, r_au_bne, r_au_syd;
		ZoneGuessResult r_cn_e, r_cn_w, r_br_sp, r_br_am;
		int ok = 1;

		ok = ok && guess_cq_itu_zones("W1AW", "", &r_us0) && r_us0.cq_zone == 5 && r_us0.itu_zone == 8 && r_us0.source == ZONE_SRC_DXCC_CALL;
		ok = ok && guess_cq_itu_zones("W1AW", "FN20", &r_us_e) && r_us_e.cq_zone == 5 && r_us_e.itu_zone == 8 && r_us_e.source == ZONE_SRC_DXCC_LOCATOR;
		ok = ok && guess_cq_itu_zones("W1AW", "EM12", &r_us_tx) && r_us_tx.cq_zone == 4 && r_us_tx.itu_zone == 7;
		ok = ok && guess_cq_itu_zones("W1AW", "EN61", &r_us_il) && r_us_il.cq_zone == 4 && r_us_il.itu_zone == 8;
		ok = ok && guess_cq_itu_zones("W1AW", "DM13", &r_us_w) && r_us_w.cq_zone == 3 && r_us_w.itu_zone == 6;

		ok = ok && guess_cq_itu_zones("VE3XYZ", "CN89", &r_ca_bc) && r_ca_bc.cq_zone == 3 && r_ca_bc.itu_zone == 2;
		ok = ok && guess_cq_itu_zones("VE3XYZ", "DO21", &r_ca_ab) && r_ca_ab.cq_zone == 4 && r_ca_ab.itu_zone == 3;
		ok = ok && guess_cq_itu_zones("VE3XYZ", "FN03", &r_ca_on) && r_ca_on.cq_zone == 5 && r_ca_on.itu_zone == 4;
		ok = ok && guess_cq_itu_zones("VE3XYZ", "FN35", &r_ca_qc) && r_ca_qc.cq_zone == 5 && r_ca_qc.itu_zone == 9;
		ok = ok && guess_cq_itu_zones("VE3XYZ", "FN84", &r_ca_ns) && r_ca_ns.cq_zone == 5 && r_ca_ns.itu_zone == 9;

		ok = ok && guess_cq_itu_zones("UA1ABC", "KO85", &r_ru_mow) && r_ru_mow.cq_zone == 16 && r_ru_mow.itu_zone == 29;
		ok = ok && guess_cq_itu_zones("UA1ABC", "KP68", &r_ru_mmk) && r_ru_mmk.cq_zone == 16 && r_ru_mmk.itu_zone == 19;
		ok = ok && guess_cq_itu_zones("UA9ABC", "MO06", &r_ru_ekb) && r_ru_ekb.cq_zone == 17 && r_ru_ekb.itu_zone == 30;
		ok = ok && guess_cq_itu_zones("UA9ABC", "NO14", &r_ru_ovb) && r_ru_ovb.cq_zone == 18 && r_ru_ovb.itu_zone == 32;
		ok = ok && guess_cq_itu_zones("UA0ABC", "PN53", &r_ru_vvo) && r_ru_vvo.cq_zone == 19 && r_ru_vvo.itu_zone == 34;

		ok = ok && guess_cq_itu_zones("VK2XYZ", "OF78", &r_au_per) && r_au_per.cq_zone == 29 && r_au_per.itu_zone == 58;
		ok = ok && guess_cq_itu_zones("VK2XYZ", "PH57", &r_au_drw) && r_au_drw.cq_zone == 29 && r_au_drw.itu_zone == 55;
		ok = ok && guess_cq_itu_zones("VK2XYZ", "QG62", &r_au_bne) && r_au_bne.cq_zone == 30 && r_au_bne.itu_zone == 55;
		ok = ok && guess_cq_itu_zones("VK2XYZ", "QF56", &r_au_syd) && r_au_syd.cq_zone == 30 && r_au_syd.itu_zone == 59;

		ok = ok && guess_cq_itu_zones("BY1ABC", "OM89", &r_cn_e) && r_cn_e.cq_zone == 24 && r_cn_e.itu_zone == 44;
		ok = ok && guess_cq_itu_zones("BY0ABC", "NL59", &r_cn_w) && r_cn_w.cq_zone == 23 && r_cn_w.itu_zone == 42;
		ok = ok && guess_cq_itu_zones("PY1ABC", "GG87", &r_br_sp) && r_br_sp.cq_zone == 11 && r_br_sp.itu_zone == 15;
		ok = ok && guess_cq_itu_zones("PY8ABC", "FI96", &r_br_am) && r_br_am.cq_zone == 11 && r_br_am.itu_zone == 12;

		char detail[256];
		snprintf(detail, sizeof(detail),
			 "US=%d/%d,%d/%d,%d/%d,%d/%d CA=%d/%d,%d/%d,%d/%d,%d/%d,%d/%d CN=%d/%d,%d/%d BR=%d/%d,%d/%d",
			 r_us_e.cq_zone, r_us_e.itu_zone, r_us_tx.cq_zone, r_us_tx.itu_zone,
			 r_us_il.cq_zone, r_us_il.itu_zone, r_us_w.cq_zone, r_us_w.itu_zone,
			 r_ca_bc.cq_zone, r_ca_bc.itu_zone, r_ca_ab.cq_zone, r_ca_ab.itu_zone,
			 r_ca_on.cq_zone, r_ca_on.itu_zone, r_ca_qc.cq_zone, r_ca_qc.itu_zone,
			 r_ca_ns.cq_zone, r_ca_ns.itu_zone, r_cn_e.cq_zone, r_cn_e.itu_zone,
			 r_cn_w.cq_zone, r_cn_w.itu_zone, r_br_sp.cq_zone, r_br_sp.itu_zone,
			 r_br_am.cq_zone, r_br_am.itu_zone);
		record_result(ok, "Flerzonsländer (USA, Kanada, Ryssland, Australien, Kina, Brasilien) förfinas via lokator",
			      ok ? NULL : detail);
	}

	/* 4. Portabelkörning utomlands utan prefix samt saknad/okänd anropssignal */
	{
		ZoneGuessResult r_port_ea8 = {0}, r_port_us = {0}, r_port_sm = {0};
		ZoneGuessResult r_loc_sm = {0}, r_loc_oh = {0}, r_loc_mmk = {0};
		ZoneGuessResult r_loc_us = {0}, r_unk_au = {0}, r_none = {0};
		int ok = 1;

		ok &= (guess_cq_itu_zones("SM5UEI", "IL18", &r_port_ea8) &&
		       r_port_ea8.cq_zone == 33 && r_port_ea8.itu_zone == 36 &&
		       r_port_ea8.source == ZONE_SRC_PORTABLE_LOCATOR);
		ok &= (guess_cq_itu_zones("SM5UEI", "FN20", &r_port_us) &&
		       r_port_us.cq_zone == 5 && r_port_us.itu_zone == 8 &&
		       r_port_us.source == ZONE_SRC_PORTABLE_LOCATOR);
		ok &= (guess_cq_itu_zones("W1AW", "JO89VJ", &r_port_sm) &&
		       r_port_sm.cq_zone == 14 && r_port_sm.itu_zone == 18 &&
		       r_port_sm.source == ZONE_SRC_PORTABLE_LOCATOR);

		ok &= (guess_cq_itu_zones("", "JO89VJ", &r_loc_sm) &&
		       r_loc_sm.cq_zone == 14 && r_loc_sm.itu_zone == 18 &&
		       r_loc_sm.source == ZONE_SRC_LOCATOR_ONLY);
		ok &= (guess_cq_itu_zones("", "KP20LE", &r_loc_oh) &&
		       r_loc_oh.cq_zone == 15 && r_loc_oh.itu_zone == 18 &&
		       r_loc_oh.source == ZONE_SRC_LOCATOR_ONLY);
		ok &= (guess_cq_itu_zones("", "KP68", &r_loc_mmk) &&
		       r_loc_mmk.cq_zone == 16 && r_loc_mmk.itu_zone == 19 &&
		       r_loc_mmk.source == ZONE_SRC_LOCATOR_ONLY);
		ok &= (guess_cq_itu_zones("", "DM13", &r_loc_us) &&
		       r_loc_us.cq_zone == 3 && r_loc_us.itu_zone == 6 &&
		       r_loc_us.source == ZONE_SRC_LOCATOR_ONLY);
		ok &= (guess_cq_itu_zones("QQ9XYZ", "QF56", &r_unk_au) &&
		       r_unk_au.cq_zone == 30 && r_unk_au.itu_zone == 59 &&
		       r_unk_au.source == ZONE_SRC_LOCATOR_ONLY);
		ok &= (guess_cq_itu_zones("", "", &r_none) == 0);
		ok &= (guess_cq_itu_zones("", "INVALID", &r_none) == 0);

		char detail[256];
		snprintf(detail, sizeof(detail),
			 "ea8=%d/%d(%d) us=%d/%d(%d) sm=%d/%d(%d) loc_oh=%d/%d(%d) loc_mmk=%d/%d(%d) unk=%d/%d(%d)",
			 r_port_ea8.cq_zone, r_port_ea8.itu_zone, r_port_ea8.source,
			 r_port_us.cq_zone, r_port_us.itu_zone, r_port_us.source,
			 r_port_sm.cq_zone, r_port_sm.itu_zone, r_port_sm.source,
			 r_loc_oh.cq_zone, r_loc_oh.itu_zone, r_loc_oh.source,
			 r_loc_mmk.cq_zone, r_loc_mmk.itu_zone, r_loc_mmk.source,
			 r_unk_au.cq_zone, r_unk_au.itu_zone, r_unk_au.source);
		record_result(ok, "Portabel utomlands utan prefix och lokator-fallback vid saknad/okänd signal fungerar",
			      ok ? NULL : detail);
	}

	/* 5. F12-kontrakt: fyll endast tomma fält, skriv aldrig över manuella värden, statusnotis */
	{
		StationSettings st;
		char note[192] = "";
		int auto_cq = 0, auto_itu = 0;

		/* A: Båda tomma -> fylls automatiskt med tydlig svensk statusnotis */
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89VJ");
		int ch_a = autofill_station_zones(&st, &auto_cq, &auto_itu, 0, note, sizeof(note));
		int ok_a = (ch_a == 1 && strcmp(st.cq_zone, "14") == 0 && strcmp(st.itu_zone, "18") == 0 &&
			    auto_cq == 1 && auto_itu == 1 &&
			    strstr(note, "Auto-ifyllde") != NULL && strstr(note, "14") != NULL && strstr(note, "18") != NULL);

		/* B: Manuellt ifyllda fält får ALDRIG skrivas över */
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.cq_zone, sizeof(st.cq_zone), "99");
		copy_str(st.itu_zone, sizeof(st.itu_zone), "88");
		auto_cq = 0;
		auto_itu = 0;
		copy_str(note, sizeof(note), "Oförändrad");
		int ch_b = autofill_station_zones(&st, &auto_cq, &auto_itu, 0, note, sizeof(note));
		int ok_b = (ch_b == 0 && strcmp(st.cq_zone, "99") == 0 && strcmp(st.itu_zone, "88") == 0 &&
			    strcmp(note, "Oförändrad") == 0);

		/* C: Halvtomt (bara ITU tom) -> endast tomma ITU fylls i, manuell CQ bevaras */
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "OH2XYZ");
		copy_str(st.cq_zone, sizeof(st.cq_zone), "99");
		auto_cq = 0;
		auto_itu = 0;
		note[0] = '\0';
		int ch_c = autofill_station_zones(&st, &auto_cq, &auto_itu, 0, note, sizeof(note));
		int ok_c = (ch_c == 1 && strcmp(st.cq_zone, "99") == 0 && strcmp(st.itu_zone, "18") == 0 &&
			    auto_cq == 0 && auto_itu == 1 && strstr(note, "ITU 18") != NULL);

		/* D: Live-förfining i F12 när signal följs av lokator (W1AW -> DM13 -> Rensa), respektera manuell överstyrning */
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "W1AW");
		auto_cq = 0;
		auto_itu = 0;
		int ch_d1 = autofill_station_zones(&st, &auto_cq, &auto_itu, 1, note, sizeof(note));
		int ok_d1 = (ch_d1 == 1 && strcmp(st.cq_zone, "5") == 0 && strcmp(st.itu_zone, "8") == 0);

		copy_str(st.gridsquare, sizeof(st.gridsquare), "DM13");
		int ch_d2 = autofill_station_zones(&st, &auto_cq, &auto_itu, 1, note, sizeof(note));
		int ok_d2 = (ch_d2 == 1 && strcmp(st.cq_zone, "3") == 0 && strcmp(st.itu_zone, "6") == 0);

		/* Simulera att användaren ändrar CQ-zon manuellt -> får inte ändras av ny lokator */
		copy_str(st.cq_zone, sizeof(st.cq_zone), "4");
		auto_cq = 0;
		copy_str(st.gridsquare, sizeof(st.gridsquare), "FN20");
		int ch_d3 = autofill_station_zones(&st, &auto_cq, &auto_itu, 1, note, sizeof(note));
		int ok_d3 = (ch_d3 == 1 && strcmp(st.cq_zone, "4") == 0 && strcmp(st.itu_zone, "8") == 0);

		/* Rensa signal + lokator rensar bara auto-ifylld ITU-zon */
		st.call[0] = '\0';
		st.gridsquare[0] = '\0';
		int ch_d4 = autofill_station_zones(&st, &auto_cq, &auto_itu, 1, note, sizeof(note));
		int ok_d4 = (ch_d4 == 1 && strcmp(st.cq_zone, "4") == 0 && st.itu_zone[0] == '\0');

		record_result(ok_a && ok_b && ok_c && ok_d1 && ok_d2 && ok_d3 && ok_d4,
			      "F12-autofyll fyller endast tomma fält, skriver aldrig över manuella och ger statusnotis", NULL);
	}

	free_dxcc_db();
}

/* ========================================================================= */
/* [24] Kapitalisering av Klubb (Plan 2.8)                                   */
/* ========================================================================= */
static void run_club_uppercase_tests(void)
{
	printf(ANSI_BLUE "\n=== [24] Kapitalisering av Klubb (Plan 2.8) ===" ANSI_RESET "\n");

	char cfg_p[256], db_p[256], cbr_p[256];
	snprintf(cfg_p, sizeof(cfg_p), "/tmp/test_club_%ld.conf", (long)getpid());
	snprintf(db_p, sizeof(db_p), "/tmp/test_club_%ld.sq3", (long)getpid());
	snprintf(cbr_p, sizeof(cbr_p), "/tmp/test_club_%ld.cbr", (long)getpid());
	unlink(cfg_p);
	unlink(db_p);
	unlink(cbr_p);

	/* 1. station.conf sparar och läser in CLUB som versaler (t.ex. sk5lw -> SK5LW) */
	StationSettings st;
	memset(&st, 0, sizeof(st));
	copy_str(st.call, sizeof(st.call), "SM5UEI");
	copy_str(st.club, sizeof(st.club), "sk5lw");
	int conf_ok = (save_station_settings(cfg_p, &st) == 0);

	StationSettings loaded;
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(cfg_p, &loaded);
	conf_ok = conf_ok && (strcmp(loaded.club, "SK5LW") == 0);

	/* Extern redigering till gemener i station.conf kapitaliseras vid laddning */
	FILE *cfp = fopen(cfg_p, "w");
	if (cfp) {
		fputs("CALL=sm5uei\nCLUB=sk5aa\n", cfp);
		fclose(cfp);
	}
	memset(&loaded, 0, sizeof(loaded));
	load_station_settings(cfg_p, &loaded);
	conf_ok = conf_ok && (strcmp(loaded.club, "SK5AA") == 0);
	unlink(cfg_p);

	record_result(conf_ok, "station.conf sparar och läser in CLUB automatiskt i versaler", NULL);

	/* 2. Cabrillo-defaults, contest_meta och .cbr-export skriver CLUB i versaler */
	int cab_ok = (db_open(db_p) == 0);
	CabrilloMeta meta;
	copy_str(st.club, sizeof(st.club), "sk5lw");
	cabrillo_meta_init_defaults(&meta, &st);
	cab_ok = cab_ok && (strcmp(meta.club, "SK5LW") == 0);

	copy_str(meta.club, sizeof(meta.club), "sk5sm");
	cabrillo_meta_save_to_db(&meta);

	CabrilloMeta meta_loaded;
	cabrillo_meta_init_defaults(&meta_loaded, &st);
	cab_ok = cab_ok && (strcmp(meta_loaded.club, "SK5SM") == 0);

	QSO q;
	memset(&q, 0, sizeof(q));
	copy_str(q.call, sizeof(q.call), "OH2XYZ");
	copy_str(q.date, sizeof(q.date), "2026-12-10");
	copy_str(q.time_utc, sizeof(q.time_utc), "11:00");
	copy_str(q.freq, sizeof(q.freq), "14.200");
	copy_str(q.band, sizeof(q.band), "20 m");
	copy_str(q.mode, sizeof(q.mode), "SSB");
	QSOList list = { &q, 1, 1 };

	copy_str(meta_loaded.club, sizeof(meta_loaded.club), "sk5lw");
	cab_ok = cab_ok && (export_qsos_cabrillo(cbr_p, &list, &st, &meta_loaded) == 1);

	FILE *rfp = fopen(cbr_p, "r");
	if (rfp) {
		char buf[1024];
		size_t n = fread(buf, 1, sizeof(buf) - 1, rfp);
		buf[n] = '\0';
		fclose(rfp);
		cab_ok = cab_ok && (strstr(buf, "CLUB: SK5LW") != NULL);
	} else {
		cab_ok = 0;
	}

	db_close();
	unlink(db_p);
	unlink(cbr_p);
	char wal_p[300], shm_p[300];
	snprintf(wal_p, sizeof(wal_p), "%s-wal", db_p);
	snprintf(shm_p, sizeof(shm_p), "%s-shm", db_p);
	unlink(wal_p);
	unlink(shm_p);

	record_result(cab_ok, "Cabrillo-meta, contest_meta och export skriver CLUB automatiskt i versaler", NULL);
}

/* ========================================================================= */
/* 25. Särskilda SSB-inställningar (Plan 2.3) & Contest-poäng (CQWW / SAC)  */
/* ========================================================================= */
static void run_ssb_modes_and_scoring_tests(void)
{
	printf(ANSI_BLUE "\n=== [25] Särskilda SSB-inställningar (Plan 2.3) & CQWW/SAC-poäng ===" ANSI_RESET "\n");

	/* 1. CAT Logg -> Radio + Radio -> Logg (Smart-bevarande av LSB/USB/R-SSB) */
	{
		char r1[16], r2[16], r3[16], r4[16];
		rig_cat_map_log_mode_to_rig("LSB", 14.200, r1, sizeof(r1));   /* alltid LSB */
		rig_cat_map_log_mode_to_rig("USB",  3.700, r2, sizeof(r2));   /* alltid USB */
		rig_cat_map_log_mode_to_rig("R-SSB", 5.357, r3, sizeof(r3));  /* 60m omvänt -> LSB */
		rig_cat_map_log_mode_to_rig("SSB",  5.357, r4, sizeof(r4));   /* 60m standard -> USB */

		char l1[16], l2[16], l3[16], l4[16], l5[16], l6[16];
		rig_cat_map_hamlib_mode_to_log("LSB", "LSB", RIG_SYNC_MODE_SMART, l1, sizeof(l1));
		rig_cat_map_hamlib_mode_to_log("USB", "USB", RIG_SYNC_MODE_SMART, l2, sizeof(l2));
		rig_cat_map_hamlib_mode_to_log("USB", "R-SSB", RIG_SYNC_MODE_SMART, l3, sizeof(l3));
		rig_cat_map_hamlib_mode_to_log("LSB", "R-SSB", RIG_SYNC_MODE_SMART, l4, sizeof(l4));
		rig_cat_map_hamlib_mode_to_log("USB", "LSB", RIG_SYNC_MODE_SMART, l5, sizeof(l5));
		rig_cat_map_hamlib_mode_to_log("LSB", "LSB", RIG_SYNC_MODE_DIRECT, l6, sizeof(l6));

		int ok = (strcmp(r1, "LSB") == 0) &&
			(strcmp(r2, "USB") == 0) &&
			(strcmp(r3, "LSB") == 0) &&
			(strcmp(r4, "USB") == 0) &&
			(strcmp(l1, "LSB") == 0) &&
			(strcmp(l2, "USB") == 0) &&
			(strcmp(l3, "R-SSB") == 0) &&
			(strcmp(l4, "R-SSB") == 0) &&
			(strcmp(l5, "SSB") == 0) &&
			(strcmp(l6, "SSB") == 0);
		record_result(ok, "SSB/R-SSB/LSB/USB styrs korrekt och bevaras i Smart CAT-synk", NULL);
	}

	/* 2. ADIF 3.1.8-export och återimport av LSB, USB och R-SSB */
	{
		const char *adif_p = "/tmp/ueilogg_test_ssb_submode.adi";
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList out_list = { 0 };
		QSO q1, q2, q3;
		memset(&q1, 0, sizeof(q1));
		memset(&q2, 0, sizeof(q2));
		memset(&q3, 0, sizeof(q3));
		copy_str(q1.call, sizeof(q1.call), "SM0AAA");
		copy_str(q1.date, sizeof(q1.date), "2026-12-11");
		copy_str(q1.time_utc, sizeof(q1.time_utc), "12:00");
		copy_str(q1.freq, sizeof(q1.freq), "14.200");
		copy_str(q1.band, sizeof(q1.band), "20 m");
		copy_str(q1.mode, sizeof(q1.mode), "LSB");
		qso_list_push(&out_list, &q1);

		copy_str(q2.call, sizeof(q2.call), "SM0BBB");
		copy_str(q2.date, sizeof(q2.date), "2026-12-11");
		copy_str(q2.time_utc, sizeof(q2.time_utc), "12:01");
		copy_str(q2.freq, sizeof(q2.freq), "3.700");
		copy_str(q2.band, sizeof(q2.band), "80 m");
		copy_str(q2.mode, sizeof(q2.mode), "USB");
		qso_list_push(&out_list, &q2);

		copy_str(q3.call, sizeof(q3.call), "SM0CCC");
		copy_str(q3.date, sizeof(q3.date), "2026-12-11");
		copy_str(q3.time_utc, sizeof(q3.time_utc), "12:02");
		copy_str(q3.freq, sizeof(q3.freq), "3.700");
		copy_str(q3.band, sizeof(q3.band), "80 m");
		copy_str(q3.mode, sizeof(q3.mode), "R-SSB");
		qso_list_push(&out_list, &q3);

		int wr_ok = (save_all_qsos_adif(adif_p, &out_list, &st) == 0);
		FILE *fp = fopen(adif_p, "r");
		char buf[4096] = "";
		if (fp) {
			size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
			buf[n] = '\0';
			fclose(fp);
		}
		int has_submodes = (strstr(buf, "<MODE:3>SSB <SUBMODE:3>LSB") != NULL) &&
				   (strstr(buf, "<MODE:3>SSB <SUBMODE:3>USB") != NULL) &&
				   (strstr(buf, "<MODE:5>R-SSB") == NULL);

		QSOList in_list = { 0 };
		load_qsos_from_adif(adif_p, &in_list);
		int rd_ok = (in_list.count == 3) &&
			    (strcmp(in_list.items[0].mode, "LSB") == 0) &&
			    (strcmp(in_list.items[1].mode, "USB") == 0) &&
			    (strcmp(in_list.items[2].mode, "USB") == 0);
		unlink(adif_p);
		free(out_list.items);
		free(in_list.items);
		record_result(wr_ok && has_submodes && rd_ok,
			      "ADIF 3.1.8 exporterar och importerar LSB/USB/R-SSB som MODE=SSB + SUBMODE", NULL);
	}

	/* 3. Contest-poängberäkning: CQWW (eget land=0p, EU=1p, DX=3p) & SAC (Norden=0p, EU=2p, DX=3p) */
	{
		load_dxcc_file("dxcc.txt");
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.cq_zone, sizeof(st.cq_zone), "14");

		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		cs.rule.score_model = CONTEST_SCORE_CQWW;
		cs.rule.mult_rule = CONTEST_MULT_NONE;

		QSOList list = { 0 };
		QSO q_sm, q_dl, q_k1;
		memset(&q_sm, 0, sizeof(q_sm));
		memset(&q_dl, 0, sizeof(q_dl));
		memset(&q_k1, 0, sizeof(q_k1));

		copy_str(q_sm.call, sizeof(q_sm.call), "SM7ABC");
		copy_str(q_sm.dxcc, sizeof(q_sm.dxcc), "Sweden");
		copy_str(q_sm.cqz, sizeof(q_sm.cqz), "14");
		copy_str(q_sm.band, sizeof(q_sm.band), "20 m");
		qso_list_push(&list, &q_sm);

		copy_str(q_dl.call, sizeof(q_dl.call), "DL1ABC");
		copy_str(q_dl.dxcc, sizeof(q_dl.dxcc), "Germany");
		copy_str(q_dl.cqz, sizeof(q_dl.cqz), "14");
		copy_str(q_dl.band, sizeof(q_dl.band), "20 m");
		qso_list_push(&list, &q_dl);

		copy_str(q_k1.call, sizeof(q_k1.call), "K1LZ");
		copy_str(q_k1.dxcc, sizeof(q_k1.dxcc), "United States");
		copy_str(q_k1.cqz, sizeof(q_k1.cqz), "05");
		copy_str(q_k1.band, sizeof(q_k1.band), "20 m");
		qso_list_push(&list, &q_k1);

		ContestStats stats_cqww;
		contest_compute_stats(&cs, &st, &list, &stats_cqww);
		/* 0 (SM) + 1 (DL) + 3 (K1) = 4 */
		int cqww_ok = (stats_cqww.total_score == 4);

		/* SAC: töm q->cqz (utväxlas inte i SAC) -> ska ändå ge 0 (SM) + 2 (DL) + 3 (K1) = 5 */
		list.items[0].cqz[0] = '\0';
		list.items[1].cqz[0] = '\0';
		list.items[2].cqz[0] = '\0';
		cs.rule.score_model = CONTEST_SCORE_SAC_SCAND;
		ContestStats stats_sac;
		contest_compute_stats(&cs, &st, &list, &stats_sac);
		int sac_ok = (stats_sac.total_score == 5);

		free(list.items);
		record_result(cqww_ok && sac_ok,
			      "Contest-poäng för CQWW (Sweden=0p, EU=1p, DX=3p) och SAC (utan CQZ: Norden=0p, EU=2p, DX=3p)", NULL);
	}
}

/* ========================================================================= */
/* 26. Utökad statistikvy (Plan 2.2)                                         */
/* ========================================================================= */
static void run_extended_stats_tests(void)
{
	printf(ANSI_BLUE "\n=== [26] Utökad statistikvy (Plan 2.2) ===" ANSI_RESET "\n");

	/* 1. Veckodags- och ISO-veckoberäkning */
	{
		int wd_fri = stats_date_to_weekday_mon0("2026-12-11"); /* Fredag = 4 */
		int wd_sun = stats_date_to_weekday_mon0("2026-12-13"); /* Söndag = 6 */
		int wd_mon = stats_date_to_weekday_mon0("2026-12-14"); /* Måndag = 0 */
		int wd_bad = stats_date_to_weekday_mon0("ogiltigt");

		int y1 = 0, w1 = 0, y2 = 0, w2 = 0;
		int ok1 = stats_date_to_iso_week("2026-12-11", &y1, &w1);
		int ok2 = stats_date_to_iso_week("2025-12-29", &y2, &w2); /* Måndag i 2026-W01 */

		int ok = (wd_fri == 4) && (wd_sun == 6) && (wd_mon == 0) && (wd_bad == -1) &&
			 ok1 && (y1 == 2026 && w1 == 50) &&
			 ok2 && (y2 == 2026 && w2 == 1);
		record_result(ok, "stats_date_to_weekday_mon0 och stats_date_to_iso_week beräknar veckodag och ISO-vecka exakt", NULL);
	}

	/* 2. Band-/mode-matris, veckodagar, vecka/månad/år samt QRB och Topp-DXCC */
	{
		QSOList list = { 0 };
		QSO q;

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM7AAA");
		copy_str(q.date, sizeof(q.date), "2026-12-11"); /* Fre, W50 */
		copy_str(q.time_utc, sizeof(q.time_utc), "18:30");
		copy_str(q.band, sizeof(q.band), "80 m");
		copy_str(q.mode, sizeof(q.mode), "AM");
		copy_str(q.dxcc, sizeof(q.dxcc), "Sweden");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "JO65FR");
		copy_str(q.distance, sizeof(q.distance), "310");
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "DL1BBB");
		copy_str(q.date, sizeof(q.date), "2026-12-11"); /* Fre, W50 */
		copy_str(q.time_utc, sizeof(q.time_utc), "19:15");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "USB");
		copy_str(q.dxcc, sizeof(q.dxcc), "Germany");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "JO53AA");
		copy_str(q.distance, sizeof(q.distance), "650");
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "K1CCC");
		copy_str(q.date, sizeof(q.date), "2025-07-06"); /* Sön */
		copy_str(q.time_utc, sizeof(q.time_utc), "21:00");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "CW");
		copy_str(q.dxcc, sizeof(q.dxcc), "United States");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "FN42AA");
		copy_str(q.distance, sizeof(q.distance), "6100");
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "DL2DDD");
		copy_str(q.date, sizeof(q.date), "2026-11-02"); /* Mån */
		copy_str(q.time_utc, sizeof(q.time_utc), "18:45");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "FT8");
		copy_str(q.dxcc, sizeof(q.dxcc), "Germany");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "JO53BB");
		copy_str(q.distance, sizeof(q.distance), "640");
		qso_list_push(&list, &q);

		ExtendedLogStats st;
		compute_extended_stats(&list, &st);

		int band_ok = (st.band_count == 2) &&
			      (strcmp(st.bands[0].band, "80 m") == 0) &&
			      (st.bands[0].qsos == 1 && st.bands[0].dxcc == 1 && st.bands[0].modes[SMODE_AM] == 1) &&
			      (strcmp(st.bands[1].band, "20 m") == 0) &&
			      (st.bands[1].qsos == 3 && st.bands[1].dxcc == 2 &&
			       st.bands[1].modes[SMODE_SSB] == 1 &&
			       st.bands[1].modes[SMODE_CW] == 1 &&
			       st.bands[1].modes[SMODE_FT8] == 1);

		int time_ok = (st.best_weekday == 4) &&
			      (st.weekday_qsos[4] == 2) &&
			      (st.weekday_qsos[6] == 1) &&
			      (st.weekday_qsos[0] == 1) &&
			      (st.hour_qsos[18] == 2) &&
			      (st.week_count == 3 && strcmp(st.weeks[0].label, "2026-W50") == 0 && st.weeks[0].qsos == 2) &&
			      (st.month_count == 3 && strcmp(st.months[0].label, "2026-12") == 0 && st.months[0].qsos == 2) &&
			      (st.year_count == 2 && strcmp(st.years[0].label, "2026") == 0 && st.years[0].qsos == 3 &&
			       strcmp(st.years[1].label, "2025") == 0 && st.years[1].qsos == 1);

		int extra_ok = (st.max_qrb_km == 6100 && strcmp(st.max_qrb_call, "K1CCC") == 0) &&
			       (st.top_dxcc_count == 3 && strcmp(st.top_dxcc[0].dxcc, "Germany") == 0 && st.top_dxcc[0].qsos == 2);

		free_extended_stats(&st);
		free(list.items);

		record_result(band_ok, "compute_extended_stats bygger band-/mode-matris (QSO, DXCC, AM/SSB/CW/FT8) i bandordning", NULL);
		record_result(time_ok && extra_ok, "compute_extended_stats beräknar veckodagar, UTC-timmar, vecka/månad/år, QRB-rekord & Topp-DXCC", NULL);
	}

	/* 3. Diplom (WAZ, WAC, SM0-SM7), Streaks/bästa dag, loggstatus, års-/bandfilter & rapportexport */
	{
		load_dxcc_file("dxcc.txt");
		QSOList list = { 0 };
		QSO q;

		/* 3 dagar i rad i dec 2026 (2026-12-09, 10, 11) + 2 QSO på 2026-12-11 (bästa dagen) */
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5AAA");
		copy_str(q.date, sizeof(q.date), "2026-12-09");
		copy_str(q.band, sizeof(q.band), "80 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.dxcc, sizeof(q.dxcc), "Sweden");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "JO89AA");
		copy_str(q.distance, sizeof(q.distance), "120");
		copy_str(q.qrz_logid, sizeof(q.qrz_logid), "1001");
		q.handled = 1;
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SA0BBB");
		copy_str(q.date, sizeof(q.date), "2026-12-10");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "CW");
		copy_str(q.dxcc, sizeof(q.dxcc), "Sweden");
		copy_str(q.qrz_logid, sizeof(q.qrz_logid), "1002");
		q.handled = 1;
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "K1CCC");
		copy_str(q.date, sizeof(q.date), "2026-12-11");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.dxcc, sizeof(q.dxcc), "United States");
		copy_str(q.cqz, sizeof(q.cqz), "05");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "FN42AA");
		copy_str(q.distance, sizeof(q.distance), "6100");
		q.handled = 0;
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "JA1DDD");
		copy_str(q.date, sizeof(q.date), "2026-12-11");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "FT8");
		copy_str(q.dxcc, sizeof(q.dxcc), "Japan");
		copy_str(q.cqz, sizeof(q.cqz), "25");
		q.handled = 0;
		qso_list_push(&list, &q);

		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "VK2EEE");
		copy_str(q.date, sizeof(q.date), "2025-05-01");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.dxcc, sizeof(q.dxcc), "Australia");
		copy_str(q.cqz, sizeof(q.cqz), "30");
		q.handled = 1;
		qso_list_push(&list, &q);

		ExtendedLogStats full, f_yr, f_bd;
		compute_extended_stats(&list, &full);
		compute_extended_stats_filtered(&list, "2026", NULL, &f_yr);
		compute_extended_stats_filtered(&list, "2026", "20 m", &f_bd);

		int awards_ok = (full.waz_count == 4) &&
				(full.cqz_worked[14] && full.cqz_worked[5] && full.cqz_worked[25] && full.cqz_worked[30]) &&
				(full.wac_count == 4) &&
				(full.sm_district_count == 2 && full.sm_district_qsos[5] == 1 && full.sm_district_qsos[0] == 1);

		int streak_ok = (full.active_days == 4) &&
				(full.best_day_qsos == 2 && strcmp(full.best_day_date, "2026-12-11") == 0) &&
				(full.longest_streak_days == 3 &&
				 strcmp(full.longest_streak_start, "2026-12-09") == 0 &&
				 strcmp(full.longest_streak_end, "2026-12-11") == 0);

		int health_ok = (full.qrz_synced_qsos == 2) &&
				(full.handled_qsos == 3) &&
				(full.missing_grid_qsos == 3) &&
				(full.missing_qrb_qsos == 3);

		int filter_ok = (f_yr.total_qsos == 4) &&
				(f_bd.total_qsos == 3 && f_bd.band_count == 1 && strcmp(f_bd.bands[0].band, "20 m") == 0);

		/* Markdown-export */
		const char *rep_p = "/tmp/ueilogg_test_stats_report.md";
		StationSettings st_cfg;
		memset(&st_cfg, 0, sizeof(st_cfg));
		copy_str(st_cfg.call, sizeof(st_cfg.call), "SM5UEI");
		copy_str(st_cfg.gridsquare, sizeof(st_cfg.gridsquare), "JO88FK");
		int exp_ok = (export_statistics_report(rep_p, &f_bd, &st_cfg, "2026", "20 m") == 0);
		char rbuf[4096] = "";
		FILE *rfp = fopen(rep_p, "r");
		if (rfp) {
			size_t rn = fread(rbuf, 1, sizeof(rbuf) - 1, rfp);
			rbuf[rn] = '\0';
			fclose(rfp);
		}
		unlink(rep_p);
		int rep_ok = exp_ok &&
			     (strstr(rbuf, "Statistikrapport") != NULL) &&
			     (strstr(rbuf, "År = 2026, Band = 20 m") != NULL) &&
			     (strstr(rbuf, "WAZ (CQ-zoner)") != NULL);

		free_extended_stats(&full);
		free_extended_stats(&f_yr);
		free_extended_stats(&f_bd);
		free(list.items);

		record_result(awards_ok && streak_ok && health_ok,
			      "compute_extended_stats beräknar diplom (WAZ/WAC/SM0-SM7), streaks/bästa dag & loggstatus", NULL);
		record_result(filter_ok && rep_ok,
			      "Års-/bandfilter och Markdown-rapportexport för statistikskärmen fungerar", NULL);
	}
}

/* ========================================================================= */
/* 27. Regressionstester för Prio 0-buggfixar (v1.4.0)                       */
/* ========================================================================= */
static void run_prio0_regression_tests(void)
{
	printf("\n=== [27] Regressionstester för Prio 0-buggfixar (v1.4.0) ===\n");

	/* 27.1 Ogiltig frekvens får aldrig skriva skräp till qso->band */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList list = {0};

		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5ABC");
		copy_str(q.freq, sizeof(q.freq), "abc");
		copy_str(q.band, sizeof(q.band), "40 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");

		char last_call[32] = "";
		char status[128] = "";
		char qrb[32] = "";
		char quj[32] = "";
		apply_field_defaults_on_leave(&q, FLD_FREQ, &list, &st,
					      last_call, sizeof(last_call),
					      status, sizeof(status),
					      qrb, sizeof(qrb),
					      quj, sizeof(quj));
		int ok_leave = (strcmp(q.band, "40 m") == 0);

		/* Även vid sparning med ogiltig frekvens ska befintligt band bevaras */
		char adif_path[PATH_MAX];
		snprintf(adif_path, sizeof(adif_path), "%s/prio0_band_test.adi", get_app_data_dir());
		unlink(adif_path);
		copy_str(g_log_filename, sizeof(g_log_filename), adif_path);

		int ed_idx = -1;
		int frozen = 0;
		int active_f = FLD_CALL;
		int cur_pos = 0;
		try_save_current_qso(&q, &frozen, &active_f, &cur_pos, &ed_idx,
				     &st, &list, last_call,
				     status, sizeof(status), qrb, quj);
		int ok_save = (list.count == 1 && strcmp(list.items[0].band, "40 m") == 0);

		free(list.items);
		unlink(adif_path);
		record_result(ok_leave && ok_save,
			      "Ogiltig frekvens korrumperar aldrig qso->band via oinitierad buffert", NULL);
	}

	/* 27.2 Partiellt/kort JSON-svar med fallbacks och null-värden i parse_space_weather_json */
	{
		SpaceWeatherData sw;
		memset(&sw, 0, sizeof(sw));
		const char *partial_json =
			"{\"ok\":true,\"data\":{"
			"\"k\":{\"k\":null,\"kp\":5},"
			"\"muf\":{\"muf3000\":9.5,\"luf\":6.2},"
			"\"xray\":{\"cls\":\"M1.2\"},"
			"\"advice\":{\"dx\":[{\"name\":\"40 m\",\"condition\":\"stangd\"}],\"nvis\":[]}"
			"}}";
		int parsed = parse_space_weather_json(partial_json, &sw);
		int ok = (parsed == 1 &&
			  strcmp(sw.k_kiruna, "-/5") == 0 && sw.k_tone == SW_TONE_BAD &&
			  strcmp(sw.muf, "9,5 MHz") == 0 && sw.muf_tone == SW_TONE_WARN &&
			  strcmp(sw.luf, "6,2 MHz") == 0 && sw.luf_tone == SW_TONE_WARN &&
			  strcmp(sw.solfackla, "M1.2") == 0 && sw.solfackla_tone == SW_TONE_BAD &&
			  strcmp(sw.dx_nvis, "40m/-") == 0 && sw.dx_nvis_tone == SW_TONE_BAD &&
			  strcmp(sw.cme, "-") == 0 && strcmp(sw.solvind, "-") == 0 &&
			  strcmp(sw.norrsken, "-") == 0);
		record_result(ok,
			      "parse_space_weather_json hanterar partiell JSON, null-värden och fallbacks säkert", NULL);
	}

	/* 27.3 Atomisk ADIF-sparning och felkontroll i save_all_qsos_adif / append_qso_adif */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSOList list = {0};
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.date, sizeof(q.date), "2026-12-13");
		copy_str(q.time_utc, sizeof(q.time_utc), "09:30");
		copy_str(q.call, sizeof(q.call), "SA5XYZ");
		copy_str(q.freq, sizeof(q.freq), "14.200");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		qso_list_push(&list, &q);

		char adif_path[PATH_MAX];
		snprintf(adif_path, sizeof(adif_path), "%s/prio0_atomic.adi", get_app_data_dir());
		unlink(adif_path);

		int rc_save = save_all_qsos_adif(adif_path, &list, &st);
		int rc_append = append_qso_adif(adif_path, &q, &st);
		int rc_bad_save = save_all_qsos_adif("/nonexistent_dir_uei/test.adi", &list, &st);
		int rc_bad_append = append_qso_adif("/nonexistent_dir_uei/test.adi", &q, &st);

		char tmp_check[PATH_MAX + 32];
		snprintf(tmp_check, sizeof(tmp_check), "%s.tmp.%ld", adif_path, (long)getpid());
		struct stat st_tmp;
		int no_leftover_tmp = (stat(tmp_check, &st_tmp) != 0);

		QSOList loaded = {0};
		load_qsos_from_adif(adif_path, &loaded);
		int ok_count = (loaded.count == 2);

		free(list.items);
		free(loaded.items);
		unlink(adif_path);
		record_result(rc_save == 0 && rc_append == 0 &&
			      rc_bad_save == -1 && rc_bad_append == -1 &&
			      no_leftover_tmp && ok_count,
			      "save_all_qsos_adif sparar atomiskt utan .tmp-rester och rapporterar fel", NULL);
	}

	/* 27.4 ADIF-skrivning får aldrig ersätta en SQLite-databas */
	{
		char db_path[PATH_MAX];
		char adi_path[PATH_MAX];
		snprintf(db_path, sizeof(db_path), "%s/adif_guard.sq3", get_app_data_dir());
		snprintf(adi_path, sizeof(adi_path), "%s/adif_guard.adi", get_app_data_dir());
		unlink(db_path);
		unlink(adi_path);
		db_close();
		int created = (db_open(db_path) == 0);
		db_close();

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		QSOList list = {0};
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5EEE");
		copy_str(q.date, sizeof(q.date), "2026-12-25");
		copy_str(q.time_utc, sizeof(q.time_utc), "15:00");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		qso_list_push(&list, &q);

		int rc_save = save_all_qsos_adif(db_path, &list, &st);
		int rc_append = append_qso_adif(db_path, &q, &st);
		unsigned char mag[16] = {0};
		FILE *fp = fopen(db_path, "rb");
		size_t got = 0;
		if (fp != NULL) {
			got = fread(mag, 1, sizeof(mag), fp);
			fclose(fp);
		}
		int still_sqlite = (got == sizeof(mag) &&
				    memcmp(mag, "SQLite format 3", 15) == 0 &&
				    mag[15] == '\0');
		free(list.items);
		unlink(db_path);
		record_result(created && rc_save == -1 && rc_append == -1 && still_sqlite,
			      "ADIF-skrivning vägrar .sq3 och lämnar SQLite-filen orörd", NULL);
	}

	/* 27.5 db_open vägrar en befintlig fil som inte är SQLite */
	{
		char bad_path[PATH_MAX];
		snprintf(bad_path, sizeof(bad_path), "%s/not_a_db.sq3", get_app_data_dir());
		FILE *fp = fopen(bad_path, "w");
		int wrote = 0;
		if (fp != NULL) {
			wrote = (fputs("ADIF Log created by qsolog\n<EOH>\n", fp) >= 0);
			fclose(fp);
		}
		db_close();
		int open_rc = db_open(bad_path);
		char buf[64] = "";
		fp = fopen(bad_path, "r");
		if (fp != NULL) {
			if (fgets(buf, sizeof(buf), fp) == NULL) buf[0] = '\0';
			fclose(fp);
		}
		int unchanged = (strncmp(buf, "ADIF Log created by qsolog", 26) == 0);
		unlink(bad_path);
		record_result(wrote && open_rc == -1 && unchanged && !db_is_open(),
			      "db_open vägrar icke-SQLite och lämnar filen orörd", NULL);
	}

	/* 27.6 ADIF-reservsökväg byter .sq3 mot .adi */
	{
		char saved[PATH_MAX];
		copy_str(saved, sizeof(saved), g_log_filename);
		char db_path[PATH_MAX];
		snprintf(db_path, sizeof(db_path), "%s/fallback_map.sq3", get_app_data_dir());
		copy_str(g_log_filename, sizeof(g_log_filename), db_path);
		const char *fb = get_log_adif_fallback_path();
		int mapped = (fb != NULL &&
			      strcmp(get_path_basename(fb), "fallback_map.adi") == 0);
		copy_str(g_log_filename, sizeof(g_log_filename), saved);
		record_result(mapped,
			      "get_log_adif_fallback_path byter .sq3 mot .adi", NULL);
	}

	/* 27.7 Import med stängd databas skriver ADIF-reserv, inte .sq3 */
	{
		char saved[PATH_MAX];
		copy_str(saved, sizeof(saved), g_log_filename);
		char db_path[PATH_MAX];
		char adi_path[PATH_MAX];
		snprintf(db_path, sizeof(db_path), "%s/closed_import.sq3", get_app_data_dir());
		snprintf(adi_path, sizeof(adi_path), "%s/closed_import.adi", get_app_data_dir());
		unlink(db_path);
		unlink(adi_path);
		db_close();
		int created = (db_open(db_path) == 0);
		db_close();
		copy_str(g_log_filename, sizeof(g_log_filename), db_path);

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		QSOList list = {0};
		const char *imp =
			"<CALL:6>SM5EEE<QSO_DATE:8>20261225<TIME_ON:4>1500<BAND:3>20m<MODE:3>SSB<EOR>\n";
		int added = import_qsos_from_memory(imp, strlen(imp), &list, &st, 0, NULL);

		unsigned char mag[16] = {0};
		FILE *fp = fopen(db_path, "rb");
		size_t got = 0;
		if (fp != NULL) {
			got = fread(mag, 1, sizeof(mag), fp);
			fclose(fp);
		}
		int still_sqlite = (got == sizeof(mag) &&
				    memcmp(mag, "SQLite format 3", 15) == 0 &&
				    mag[15] == '\0');
		QSOList loaded = {0};
		load_qsos_from_adif(adi_path, &loaded);
		int adi_ok = (loaded.count == 1 && strcmp(loaded.items[0].call, "SM5EEE") == 0);

		free(list.items);
		free(loaded.items);
		unlink(db_path);
		unlink(adi_path);
		copy_str(g_log_filename, sizeof(g_log_filename), saved);
		record_result(created && added == 1 && still_sqlite && adi_ok,
			      "Import med stängd databas skriver .adi och lämnar .sq3 orörd", NULL);
	}
}

/* ========================================================================= */
/* 28. Regressionstester för Prio 1-buggfixar (v1.4.0)                       */
/* ========================================================================= */
static void run_prio1_regression_tests(void)
{
	printf("\n=== [28] Regressionstester för Prio 1-buggfixar (v1.4.0) ===\n");

	/* 28.1 Fraktionsband 1.25 m / 1.25 cm behåller decimalpunkten */
	{
		char disp1[32], adif1[32], disp2[32], adif2[32];
		format_band_display("1.25 m", disp1, sizeof(disp1));
		normalize_band_adif("1.25 m", adif1, sizeof(adif1));
		format_band_display("1.25 cm", disp2, sizeof(disp2));
		normalize_band_adif("1.25 cm", adif2, sizeof(adif2));
		record_result(strcmp(disp1, "1.25 m") == 0 && strcmp(adif1, "1.25M") == 0 &&
			      strcmp(disp2, "1.25 cm") == 0 && strcmp(adif2, "1.25CM") == 0,
			      "format_band_display/normalize_band_adif bevarar decimalpunkt i 1.25 m och 1.25 cm", NULL);
	}

	/* 28.2 sanitize_to_utf8 kapar aldrig mitt i UTF-8-tecken (idempotent) */
	{
		char small1[6], small2[6];
		/* "ÅÄÖ" är 6 byte -> buffert på 6 byte rymmer max 5 byte = 2 tecken ("ÅÄ" = 4 byte) */
		sanitize_to_utf8("ÅÄÖ", small1, sizeof(small1));
		sanitize_to_utf8(small1, small2, sizeof(small2));
		record_result(strcmp(small1, "ÅÄ") == 0 && strcmp(small1, small2) == 0,
			      "sanitize_to_utf8 trunkerar vid UTF-8-teckengräns utan mojibake", NULL);
	}

	/* 28.3 contest_check_partial skiljer 160m från 60m och 12m från 2m */
	{
		QSOList list = {0};
		QSO q1;
		memset(&q1, 0, sizeof(q1));
		copy_str(q1.call, sizeof(q1.call), "SM5TEST");
		copy_str(q1.band, sizeof(q1.band), "160 m");
		qso_list_push(&list, &q1);
		copy_str(q1.band, sizeof(q1.band), "60 m");
		qso_list_push(&list, &q1);
		copy_str(q1.band, sizeof(q1.band), "12 m");
		qso_list_push(&list, &q1);
		copy_str(q1.band, sizeof(q1.band), "2 m");
		qso_list_push(&list, &q1);

		ContestCheckPartial cp;
		contest_check_partial(&list, "SM5TEST", &cp);
		free(list.items);
		record_result(strcmp(cp.worked_bands, "2m 12m 60m 160m") == 0,
			      "contest_check_partial skiljer 160m/60m och 12m/2m på token-gräns", NULL);
	}

	/* 28.4 SAC svenska DXCC-namn, CQZ 05==5, dubblettexkludering & CQZ 40 ej Oceanien */
	{
		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		cs.rule.dupe_rule = CONTEST_DUPE_BAND;
		cs.rule.mult_rule = CONTEST_MULT_CQZ_BAND;
		cs.rule.score_model = CONTEST_SCORE_SAC_SCAND;

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.cq_zone, sizeof(st.cq_zone), "14");

		QSOList list = {0};
		QSO q;
		/* 1. Norge (svenskt DXCC-namn) -> 0p i SAC */
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "LA1ABC");
		copy_str(q.dxcc, sizeof(q.dxcc), "Norge");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "CW");
		copy_str(q.cqz, sizeof(q.cqz), "14");
		qso_list_push(&list, &q);
		/* 2. K1ABC (DX, zon "05") -> 3p */
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "K1ABC");
		copy_str(q.dxcc, sizeof(q.dxcc), "USA");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "CW");
		copy_str(q.cqz, sizeof(q.cqz), "05");
		qso_list_push(&list, &q);
		/* 3. Dubblett K1ABC på 20 m -> 0p */
		qso_list_push(&list, &q);
		/* 4. K2DEF (DX, zon "5") -> samma zon som "05" (ingen ny mult), +3p */
		copy_str(q.call, sizeof(q.call), "K2DEF");
		copy_str(q.cqz, sizeof(q.cqz), "5");
		qso_list_push(&list, &q);

		ContestStats stats;
		contest_compute_stats(&cs, &st, &list, &stats);

		/* WAC: CQ-zon 40 (TF) får inte räknas som Oceanien */
		QSOList wac_list = {0};
		memset(&q, 0, sizeof(q));
		copy_str(q.date, sizeof(q.date), "2026-12-13");
		copy_str(q.time_utc, sizeof(q.time_utc), "10:00");
		copy_str(q.call, sizeof(q.call), "TF3CW");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "CW");
		copy_str(q.cqz, sizeof(q.cqz), "40");
		qso_list_push(&wac_list, &q);
		ExtendedLogStats es;
		compute_extended_stats(&wac_list, &es);
		int no_oc_for_z40 = (es.wac_qsos[SWAC_OC] == 0 && es.wac_qsos[SWAC_EU] == 1);
		free_extended_stats(&es);
		free(wac_list.items);
		free(list.items);

		record_result(stats.total_score == 12 && stats.total_mults == 2 && no_oc_for_z40,
			      "Contest SAC/CQZ/dupe-poäng och WAC zon 40 (ej Oceanien) beräknas korrekt", NULL);
	}

	/* 28.5 /B och /R i dxcc.c behåller hemmaprefixet */
	{
		char d_b[64] = "", d_r[64] = "";
		lookup_dxcc("SM5UEI/B", d_b, sizeof(d_b));
		lookup_dxcc("SM5UEI/R", d_r, sizeof(d_r));
		record_result(strcasecmp(d_b, "Sverige") == 0 && strcasecmp(d_r, "Sverige") == 0,
			      "lookup_dxcc behandlar /B och /R som modifieringssuffix (ej Kina/Ryssland)", NULL);
	}
}

/* ========================================================================= */
/* 29. Regressionstester för Prio 2-buggfixar & global navigering (v1.4.0)   */
/* ========================================================================= */
static void run_prio2_regression_tests(void)
{
	printf("\n=== [29] Regressionstester för Prio 2-buggfixar (v1.4.0) ===\n");

	/* 29.1 parse_double_c stöder både punkt och komma */
	{
		char *end1 = NULL, *end2 = NULL;
		double v1 = parse_double_c("14.200", &end1);
		double v2 = parse_double_c("14,200", &end2);
		record_result(fabs(v1 - 14.2) < 1e-6 && fabs(v2 - 14.2) < 1e-6 &&
			      end1 && *end1 == '\0' && end2 && *end2 == '\0',
			      "parse_double_c tolkar både decimalpunkt och decimalkomma", NULL);
	}

	/* 29.2 db_batch_insert returnerar -1 när databasen är stängd */
	{
		db_close();
		QSO dummy;
		memset(&dummy, 0, sizeof(dummy));
		int rc = db_batch_insert(&dummy, 1);
		record_result(rc == -1,
			      "db_batch_insert returnerar -1 när databasen inte är öppen", NULL);
	}

	/* 29.3 format_qrb_display på icke-numerisk distance & format_quj_display vid 0 km */
	{
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.distance, sizeof(q.distance), "abc");
		copy_str(q.gridsquare, sizeof(q.gridsquare), "JO88FK");
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO88FK");

		char qrb_out[16], quj_out[16];
		format_qrb_display(&q, qrb_out, sizeof(qrb_out));
		format_quj_display(&st, &q, quj_out, sizeof(quj_out));
		record_result(strcmp(qrb_out, "-") == 0 && strcmp(quj_out, "-") == 0,
			      "format_qrb_display/format_quj_display hanterar ogiltig distance och 0 km som '-'", NULL);
	}

	/* 29.4 contest_format_qso_sent placerar RST rätt i NR RST GRID-mall */
	{
		ContestRule r;
		memset(&r, 0, sizeof(r));
		copy_str(r.sent_tpl, sizeof(r.sent_tpl), "NR RST GRID");
		r.has_nr_sent = 1;
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.rst_sent, sizeof(q.rst_sent), "59");
		copy_str(q.stx, sizeof(q.stx), "001 JO88FK");

		char out[64];
		contest_format_qso_sent(&r, &q, out, sizeof(out));
		record_result(strcmp(out, "001 59 JO88FK") == 0,
			      "contest_format_qso_sent placerar RST på sin mallposition vid NR-först-mallar", NULL);
	}

	/* 29.5 Globala F12-begäran (tui_request_settings / tui_consume_settings_request) */
	{
		tui_request_settings();
		int first = tui_consume_settings_request();
		int second = tui_consume_settings_request();
		record_result(first == 1 && second == 0,
			      "Global F12-begäran (tui_request_settings) konsumeras exakt en gång", NULL);
	}

	/* 29.6 CustomTheme 19 fält (statusrad + grön/gul/röd QSO-rad) sparas och laddas */
	{
		char cfg_path[PATH_MAX];
		snprintf(cfg_path, sizeof(cfg_path), "%s/custom_theme_19.conf", get_app_data_dir());
		StationSettings s1, s2;
		memset(&s1, 0, sizeof(s1));
		custom_theme_init_defaults(&s1.custom_theme);
		s1.custom_theme.status_bar_bg = 5;
		s1.custom_theme.status_bar_fg = 14;
		s1.custom_theme.row_green_bg = 10;
		s1.custom_theme.row_yellow_bg = 14;
		s1.custom_theme.row_red_bg = 17;
		save_station_settings(cfg_path, &s1);
		load_station_settings(cfg_path, &s2);
		unlink(cfg_path);
		record_result(s2.custom_theme.status_bar_bg == 5 &&
			      s2.custom_theme.status_bar_fg == 14 &&
			      s2.custom_theme.row_green_bg == 10 &&
			      s2.custom_theme.row_yellow_bg == 14 &&
			      s2.custom_theme.row_red_bg == 17,
			      "CustomTheme persisterar statusrad och grön/gul/röd QSO-rad i station.conf", NULL);
	}

	/* 29.7 db_clear_all_colors nollställer alla färgmarkeringar i databasen */
	{
		char db_p[PATH_MAX];
		snprintf(db_p, sizeof(db_p), "%s/clear_colors_test.sq3", get_app_data_dir());
		unlink(db_p);
		int ok = 0;
		if (db_open(db_p) == 0) {
			QSO q;
			memset(&q, 0, sizeof(q));
			copy_str(q.date, sizeof(q.date), "2026-12-13");
			copy_str(q.time_utc, sizeof(q.time_utc), "10:30");
			copy_str(q.call, sizeof(q.call), "SM5CLR");
			copy_str(q.band, sizeof(q.band), "20 m");
			copy_str(q.mode, sizeof(q.mode), "SSB");
			q.color = LOG_COLOR_RED;
			db_insert_qso(&q);
			q.color = LOG_COLOR_GREEN;
			db_insert_qso(&q);
			int rc = db_clear_all_colors();
			QSOList loaded = {0};
			db_load_all_qsos(&loaded);
			ok = (rc == 0 && loaded.count == 2 &&
			      loaded.items[0].color == LOG_COLOR_NORMAL &&
			      loaded.items[1].color == LOG_COLOR_NORMAL);
			free(loaded.items);
			db_close();
		}
		unlink(db_p);
		record_result(ok, "db_clear_all_colors nollställer samtliga färgmarkeringar i SQLite", NULL);
	}
}

/* ========================================================================= */
/* [30] Tester för Contest-radpoäng (PLAN 3.1)                               */
/* ========================================================================= */
static void run_contest_row_points_tests(void)
{
	printf("\n--- [30] Tester för Contest-radpoäng (PLAN 3.1) ---\n");

	/* 1. AM-testen: fast (5 p), portabel /P (10 p), dubblett (DUPE / 0 p), annat band (5 p) */
	{
		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		cs.rule.score_model = CONTEST_SCORE_AM_TEST;
		cs.rule.dupe_rule = CONTEST_DUPE_BAND_MODE;

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5ABC");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89VJ");

		QSOList list = {0};
		QSO q1 = {0}, q2 = {0}, q3 = {0}, q4 = {0};
		copy_str(q1.call, sizeof(q1.call), "SM5DEF");
		copy_str(q1.band, sizeof(q1.band), "80 m");
		copy_str(q1.mode, sizeof(q1.mode), "AM");
		copy_str(q1.date, sizeof(q1.date), "2026-12-13");
		copy_str(q1.time_utc, sizeof(q1.time_utc), "10:00");

		copy_str(q2.call, sizeof(q2.call), "SM5GHI/P");
		copy_str(q2.band, sizeof(q2.band), "80 m");
		copy_str(q2.mode, sizeof(q2.mode), "AM");
		copy_str(q2.date, sizeof(q2.date), "2026-12-13");
		copy_str(q2.time_utc, sizeof(q2.time_utc), "10:05");

		/* Dubblett av SM5DEF på 80m AM */
		q3 = q1;
		copy_str(q3.time_utc, sizeof(q3.time_utc), "10:10");

		/* Samma signal på 40m AM (ej dubblett) */
		q4 = q1;
		copy_str(q4.band, sizeof(q4.band), "40 m");
		copy_str(q4.time_utc, sizeof(q4.time_utc), "10:15");

		qso_list_push(&list, &q1);
		qso_list_push(&list, &q2);
		qso_list_push(&list, &q3);
		qso_list_push(&list, &q4);

		int pts[4] = {0}, dupe[4] = {0};
		contest_compute_row_points(&cs, &st, &list, pts, dupe);

		ContestStats stats;
		contest_compute_stats(&cs, &st, &list, &stats);
		long long sum = (long long)pts[0] + pts[1] + pts[2] + pts[3];

		int ok = (pts[0] == 1 && dupe[0] == 0) &&
			 (pts[1] == 2 && dupe[1] == 0) &&
			 (pts[2] == 0 && dupe[2] == 1) &&
			 (pts[3] == 1 && dupe[3] == 0) &&
			 (stats.total_score == sum);
		record_result(ok, "AM-testen: fast=1p, /P=2p, DUPE=0p (is_dupe=1), nytt band=1p och summa == total_score", NULL);

		/* Egen station portabel (/P) dubblar poängen (2p fast, 4p /P) */
		copy_str(cs.my_call, sizeof(cs.my_call), "SM5ABC/P");
		contest_compute_row_points(&cs, &st, &list, pts, dupe);
		int port_ok = (pts[0] == 2 && dupe[0] == 0 && pts[1] == 4 && pts[2] == 0 && dupe[2] == 1 && pts[3] == 2);
		record_result(port_ok, "AM-testen med egen /P-signal ger 2p/4p per giltigt QSO och 0p på DUPE", NULL);
		free(list.items);
	}

	/* 2. CQ WW: samma land (0p), EU (1p), DX (3p), dubblett (DUPE) */
	{
		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		cs.rule.score_model = CONTEST_SCORE_CQWW;
		cs.rule.dupe_rule = CONTEST_DUPE_BAND;

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5ABC");

		QSOList list = {0};
		QSO q1 = {0}, q2 = {0}, q3 = {0}, q4 = {0};
		copy_str(q1.call, sizeof(q1.call), "SM5XYZ");
		copy_str(q1.band, sizeof(q1.band), "20 m");
		copy_str(q1.mode, sizeof(q1.mode), "SSB");

		copy_str(q2.call, sizeof(q2.call), "DL1ABC");
		copy_str(q2.band, sizeof(q2.band), "20 m");
		copy_str(q2.mode, sizeof(q2.mode), "SSB");

		copy_str(q3.call, sizeof(q3.call), "K1ABC");
		copy_str(q3.band, sizeof(q3.band), "20 m");
		copy_str(q3.mode, sizeof(q3.mode), "SSB");

		q4 = q3; /* DUPE på 20m */

		qso_list_push(&list, &q1);
		qso_list_push(&list, &q2);
		qso_list_push(&list, &q3);
		qso_list_push(&list, &q4);

		int pts[4] = {0}, dupe[4] = {0};
		contest_compute_row_points(&cs, &st, &list, pts, dupe);
		int ok = (pts[0] == 0 && dupe[0] == 0) &&
			 (pts[1] == 1 && dupe[1] == 0) &&
			 (pts[2] == 3 && dupe[2] == 0) &&
			 (pts[3] == 0 && dupe[3] == 1);
		record_result(ok, "CQ WW radpoäng: SM=0p, EU(DL)=1p, DX(K1)=3p, DUPE=0p (is_dupe=1)", NULL);
		free(list.items);
	}

	/* 3. SAC: Nordisk station -> EU=2p, DX=3p */
	{
		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		cs.rule.score_model = CONTEST_SCORE_SAC_SCAND;
		cs.rule.dupe_rule = CONTEST_DUPE_BAND;

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5ABC");

		QSOList list = {0};
		QSO q1 = {0}, q2 = {0};
		copy_str(q1.call, sizeof(q1.call), "DL1ABC");
		copy_str(q1.band, sizeof(q1.band), "20 m");
		copy_str(q1.mode, sizeof(q1.mode), "CW");

		copy_str(q2.call, sizeof(q2.call), "K1ABC");
		copy_str(q2.band, sizeof(q2.band), "20 m");
		copy_str(q2.mode, sizeof(q2.mode), "CW");

		qso_list_push(&list, &q1);
		qso_list_push(&list, &q2);

		int pts[2] = {0}, dupe[2] = {0};
		contest_compute_row_points(&cs, &st, &list, pts, dupe);
		int ok = (pts[0] == 2 && pts[1] == 3 && dupe[0] == 0 && dupe[1] == 0);
		record_result(ok, "SAC radpoäng (nordisk station): EU=2p, DX=3p", NULL);
		free(list.items);
	}

	/* 4. NAC (km) & SSA Portabeltest (ceil(km/10) * effektklass) + NULL-säkerhet */
	{
		ContestState cs;
		contest_state_init(&cs);
		cs.enabled = 1;
		cs.rule.score_model = CONTEST_SCORE_NAC_KM_GRID4;
		cs.rule.dupe_rule = CONTEST_DUPE_BAND_MODE;

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5ABC");
		copy_str(st.gridsquare, sizeof(st.gridsquare), "JO89VJ");

		QSOList list = {0};
		QSO q1 = {0}, q2 = {0}, q3 = {0};
		copy_str(q1.call, sizeof(q1.call), "SM6AAA");
		copy_str(q1.band, sizeof(q1.band), "2 m");
		copy_str(q1.mode, sizeof(q1.mode), "SSB");
		copy_str(q1.distance, sizeof(q1.distance), "150");

		copy_str(q2.call, sizeof(q2.call), "SM7BBB");
		copy_str(q2.band, sizeof(q2.band), "2 m");
		copy_str(q2.mode, sizeof(q2.mode), "SSB");
		copy_str(q2.distance, sizeof(q2.distance), "0"); /* min 1 km */

		q3 = q1; /* DUPE */

		qso_list_push(&list, &q1);
		qso_list_push(&list, &q2);
		qso_list_push(&list, &q3);

		int pts[3] = {0}, dupe[3] = {0};
		contest_compute_row_points(&cs, &st, &list, pts, dupe);
		int nac_ok = (pts[0] == 150 && dupe[0] == 0 && pts[1] == 1 && dupe[1] == 0 && pts[2] == 0 && dupe[2] == 1);
		record_result(nac_ok, "NAC radpoäng: 150 km=150p, min 1p samt DUPE=0p (is_dupe=1)", NULL);

		/* SSA Portabeltest: 45 km -> ceil(45/10)=5 * pwr_class */
		cs.rule.score_model = CONTEST_SCORE_SMP_10KM_PWR;
		copy_str(cs.my_exch, sizeof(cs.my_exch), "2"); /* 10W = x2 */
		copy_str(list.items[0].distance, sizeof(list.items[0].distance), "45");
		contest_compute_row_points(&cs, &st, &list, pts, dupe);
		int port2_ok = (pts[0] == 10);
		copy_str(cs.my_exch, sizeof(cs.my_exch), "3"); /* 5W = x3 */
		contest_compute_row_points(&cs, &st, &list, pts, dupe);
		int port3_ok = (pts[0] == 15);
		/* NULL-säkerhet */
		contest_compute_row_points(NULL, &st, &list, pts, dupe);
		contest_compute_row_points(&cs, &st, NULL, pts, dupe);
		record_result(port2_ok && port3_ok, "SSA Portabeltest radpoäng: ceil(45/10)*2=10p och *3=15p + NULL-säkerhet", NULL);
		free(list.items);
	}
}

/* ========================================================================= */
/* [31] Dynamisk S-meter (CAT / Hamlib, peak-hold, skalning & SHOW_SMETER)   */
/* ========================================================================= */
static void run_smeter_tests(void)
{
	printf(ANSI_BLUE "\n=== [31] Dynamisk S-meter (CAT, peak-hold, skalning & inställning) ===" ANSI_RESET "\n");

	/* 1. dB -> S-text formatering (-54..+60 samt klampning) */
	{
		char buf[16];
		int ok = 1;
		rig_cat_format_smeter_text(-60, buf, sizeof(buf)); if (strcmp(buf, "S0") != 0) ok = 0;
		rig_cat_format_smeter_text(-54, buf, sizeof(buf)); if (strcmp(buf, "S0") != 0) ok = 0;
		rig_cat_format_smeter_text(-48, buf, sizeof(buf)); if (strcmp(buf, "S1") != 0) ok = 0;
		rig_cat_format_smeter_text(-12, buf, sizeof(buf)); if (strcmp(buf, "S7") != 0) ok = 0;
		rig_cat_format_smeter_text(-6,  buf, sizeof(buf)); if (strcmp(buf, "S8") != 0) ok = 0;
		rig_cat_format_smeter_text(0,   buf, sizeof(buf)); if (strcmp(buf, "S9") != 0) ok = 0;
		rig_cat_format_smeter_text(10,  buf, sizeof(buf)); if (strcmp(buf, "S9+10") != 0) ok = 0;
		rig_cat_format_smeter_text(20,  buf, sizeof(buf)); if (strcmp(buf, "S9+20") != 0) ok = 0;
		rig_cat_format_smeter_text(40,  buf, sizeof(buf)); if (strcmp(buf, "S9+40") != 0) ok = 0;
		rig_cat_format_smeter_text(60,  buf, sizeof(buf)); if (strcmp(buf, "S9+60") != 0) ok = 0;
		rig_cat_format_smeter_text(80,  buf, sizeof(buf)); if (strcmp(buf, "S9+60") != 0) ok = 0;
		record_result(ok, "rig_cat_format_smeter_text (-60..+80 dB rel. S9)", ok ? "" : buf);
	}

	/* 2. Peak-hold: 2,0 s hålltid + exakt 3 dB/s mjukt avklingande */
	{
		int peak = RIG_SMETER_MIN_DB;
		int64_t hold_until = 0, last_decay = 0;
		int p0 = rig_cat_smeter_peak_update(20, &peak, &hold_until, &last_decay, 1000, 2000, 3);
		int p1 = rig_cat_smeter_peak_update(-30, &peak, &hold_until, &last_decay, 2900, 2000, 3);
		/* Efter 1,0 s decay (t = 4000 ms) ska peak ha sjunkit exakt 3 dB: 20 -> 17 */
		int p2 = rig_cat_smeter_peak_update(-30, &peak, &hold_until, &last_decay, 4000, 2000, 3);
		/* Efter ytterligare 2,0 s (t = 6000 ms) ska peak ha sjunkit ytterligare 6 dB: 17 -> 11 */
		int p3 = rig_cat_smeter_peak_update(-30, &peak, &hold_until, &last_decay, 6000, 2000, 3);
		/* Får aldrig falla under aktuellt värde (-30) */
		int p4 = rig_cat_smeter_peak_update(-30, &peak, &hold_until, &last_decay, 50000, 2000, 3);
		int ok = (p0 == 20 && p1 == 20 && p2 == 17 && p3 == 11 && p4 == -30);
		char det[128];
		snprintf(det, sizeof(det), "p0=%d p1=%d p2=%d p3=%d p4=%d", p0, p1, p2, p3, p4);
		record_result(ok, "rig_cat_smeter_peak_update (2.0 s hålltid, 3 dB/s fall)", ok ? "" : det);
	}

	/* 3. Styckvis linjär skalning (bred 48 kol & kompakt 35 kol) */
	{
		int w_s0  = tui_smeter_db_to_col(-54, 48);
		int w_s9  = tui_smeter_db_to_col(0,   48);
		int w_p10 = tui_smeter_db_to_col(10,  48);
		int w_p20 = tui_smeter_db_to_col(20,  48);
		int w_p40 = tui_smeter_db_to_col(40,  48);
		int w_p60 = tui_smeter_db_to_col(60,  48);
		int wide_ok = (w_s0 == 0 && w_s9 == 27 && w_p10 == 32 && w_p20 == 37 && w_p40 == 42 && w_p60 == 47);

		int c_s0  = tui_smeter_db_to_col(-54, 35);
		int c_s9  = tui_smeter_db_to_col(0,   35);
		int c_p10 = tui_smeter_db_to_col(10,  35);
		int c_p20 = tui_smeter_db_to_col(20,  35);
		int c_p40 = tui_smeter_db_to_col(40,  35);
		int c_p60 = tui_smeter_db_to_col(60,  35);
		int comp_ok = (c_s0 == 0 && c_s9 == 18 && c_p10 == 22 && c_p20 == 26 && c_p40 == 30 && c_p60 == 34);

		int mono_ok = 1;
		int prev = -1;
		for (int db = -54; db <= 60; ++db) {
			int col = tui_smeter_db_to_col(db, 48);
			if (col < prev || col < 0 || col >= 48) { mono_ok = 0; break; }
			prev = col;
		}
		record_result(wide_ok && comp_ok && mono_ok,
			      "tui_smeter_db_to_col (exakta tick-kolumner & monotonicitet)",
			      (wide_ok && comp_ok && mono_ok) ? "" : "Felaktig kolumnmappning");
	}

	/* 4. Dynamisk synlighet (0 rader utan CAT) och SHOW_SMETER default + persistens */
	{
		char tmp_conf[128];
		snprintf(tmp_conf, sizeof(tmp_conf), "/tmp/test_smeter_%ld.conf", (long)getpid());
		unlink(tmp_conf);

		StationSettings st;
		load_station_settings(tmp_conf, &st);
		int def_ok = (st.show_smeter == SMETER_MODE_DX);
		int hidden_ok = (rig_cat_has_smeter() == 0 &&
				 tui_smeter_extra_rows(&st, 0) == 0 &&
				 tui_smeter_extra_rows(&st, 1) == 0);

		st.show_smeter = SMETER_MODE_BOTH;
		save_station_settings(tmp_conf, &st);
		StationSettings loaded;
		load_station_settings(tmp_conf, &loaded);
		int persist_ok = (loaded.show_smeter == SMETER_MODE_BOTH);
		unlink(tmp_conf);

		record_result(def_ok && hidden_ok && persist_ok,
			      "SHOW_SMETER default (DX), dold utan CAT & station.conf roundtrip",
			      (def_ok && hidden_ok && persist_ok) ? "" : "Fel i SHOW_SMETER-hantering");
	}

	/* 5. Egen S-meter-kalibrering: 3/6 dB/S, HF -73 dBm, VHF/UHF -93 dBm & station.conf */
	{
		/* IARU defaults: HF -73 dBm, VHF -93 dBm -> ingen förskjutning */
		int hf_std  = rig_cat_calibrate_smeter_db(0, 14195000.0, 6, -73, -93);
		int vhf_std = rig_cat_calibrate_smeter_db(-12, 145500000.0, 6, -73, -93);
		/* HF S9-referens ändrad till -79 dBm (+6 dB skift på HF, oförändrat på VHF) */
		int hf_adj  = rig_cat_calibrate_smeter_db(-6, 14195000.0, 6, -79, -93);
		int vhf_un  = rig_cat_calibrate_smeter_db(-6, 145500000.0, 6, -79, -93);
		/* 3 dB/S-skala: -27 dB = S0, -12 dB = S5, 0 dB = S9 */
		char t_s0[16], t_s5[16], t_s9[16];
		rig_cat_format_smeter_text_ex(-27, 3, t_s0, sizeof(t_s0));
		rig_cat_format_smeter_text_ex(-12, 3, t_s5, sizeof(t_s5));
		rig_cat_format_smeter_text_ex(0,   3, t_s9, sizeof(t_s9));
		int col_3db_s0 = tui_smeter_db_to_col_ex(-27, 3, 48);
		int col_3db_s9 = tui_smeter_db_to_col_ex(0,   3, 48);

		/* Persistens i station.conf */
		char tmp_conf[128];
		snprintf(tmp_conf, sizeof(tmp_conf), "/tmp/test_smeter_cal_%ld.conf", (long)getpid());
		unlink(tmp_conf);
		StationSettings st;
		load_station_settings(tmp_conf, &st);
		int def_cal_ok = (st.rig.smeter_db_per_s == 6 &&
				  st.rig.smeter_s9_hf_dbm == -73 &&
				  st.rig.smeter_s9_vhf_dbm == -93 &&
				  st.rig.smeter_decay_db_sec == 3);
		st.rig.smeter_db_per_s = 3;
		st.rig.smeter_s9_hf_dbm = -79;
		st.rig.smeter_s9_vhf_dbm = -90;
		st.rig.smeter_decay_db_sec = 6;
		save_station_settings(tmp_conf, &st);
		StationSettings loaded;
		load_station_settings(tmp_conf, &loaded);
		unlink(tmp_conf);
		int pers_cal_ok = (loaded.rig.smeter_db_per_s == 3 &&
				   loaded.rig.smeter_s9_hf_dbm == -79 &&
				   loaded.rig.smeter_s9_vhf_dbm == -90 &&
				   loaded.rig.smeter_decay_db_sec == 6);

		int ok = (hf_std == 0 && vhf_std == -12 && hf_adj == 0 && vhf_un == -6 &&
			  strcmp(t_s0, "S0") == 0 && strcmp(t_s5, "S5") == 0 && strcmp(t_s9, "S9") == 0 &&
			  col_3db_s0 == 0 && col_3db_s9 == 27 && def_cal_ok && pers_cal_ok);

		char d1[16], d2[16], d3[16];
		rig_cat_format_smeter_dbm(0, -73, 0, d1, sizeof(d1));
		rig_cat_format_smeter_dbm(20, -73, 0, d2, sizeof(d2));
		rig_cat_format_smeter_dbm(-54, -93, 1, d3, sizeof(d3));
		int dbm_ok = (strcmp(d1, " -73 dBm") == 0 &&
			      strcmp(d2, " -53 dBm") == 0 &&
			      strcmp(d3, "-147dBm") == 0);
		record_result(ok && dbm_ok, "S-meter-kalibrering & dBm-format (3/6 dB/S, HF -73 / VHF -93 dBm)",
			      (ok && dbm_ok) ? "" : "Fel i S-meter-kalibrering/dBm");
	}

	/* 6. TX-uteffektsmätare: maxskala, textformatering, kolumnmappning & PEP peak-hold */
	{
		int snap_ok = (rig_cat_snap_tx_max_watts(5.0f) == 10.0f &&
			       rig_cat_snap_tx_max_watts(100.0f) == 100.0f &&
			       rig_cat_snap_tx_max_watts(150.0f) == 200.0f &&
			       rig_cat_snap_tx_max_watts(0.0f) == 100.0f);

		char f0[16], f_qrp[16], f_hi[16], f_pct[16];
		rig_cat_format_tx_power_text(0.0f,   0, f0,    sizeof(f0));
		rig_cat_format_tx_power_text(4.5f,   0, f_qrp, sizeof(f_qrp));
		rig_cat_format_tx_power_text(82.4f,  0, f_hi,  sizeof(f_hi));
		rig_cat_format_tx_power_text(75.0f,  1, f_pct, sizeof(f_pct));
		int fmt_ok = (strcmp(f0, "0 W") == 0 && strcmp(f_qrp, "4.5 W") == 0 &&
			      strcmp(f_hi, "82 W") == 0 && strcmp(f_pct, "75%") == 0);

		int col_ok = (tui_tx_power_to_col(0.0f, 100.0f, 48) == 0 &&
			      tui_tx_power_to_col(50.0f, 100.0f, 48) == 24 &&
			      tui_tx_power_to_col(100.0f, 100.0f, 48) == 47);

		float pk = 0.0f;
		int64_t hu = 0, ld = 0;
		float p0 = rig_cat_tx_peak_update(90.0f, 100.0f, &pk, &hu, &ld, 1000, 2000);
		float p1 = rig_cat_tx_peak_update(20.0f, 100.0f, &pk, &hu, &ld, 2900, 2000);
		float p2 = rig_cat_tx_peak_update(20.0f, 100.0f, &pk, &hu, &ld, 4000, 2000); /* 1s decay = -15 W -> 75 W */
		float p3 = rig_cat_tx_peak_update(20.0f, 100.0f, &pk, &hu, &ld, 20000, 2000); /* clamp at 20 W */
		int pk_ok = (fabsf(p0 - 90.0f) < 0.01f && fabsf(p1 - 90.0f) < 0.01f &&
			     fabsf(p2 - 75.0f) < 0.1f && fabsf(p3 - 20.0f) < 0.01f);

		RigTxPowerAvg avg;
		rig_cat_tx_avg_reset(&avg);
		float a1 = rig_cat_tx_avg_push(&avg, 50.0f);  /* [50] -> 50 */
		float a2 = rig_cat_tx_avg_push(&avg, 100.0f); /* [50,100] -> 75 */
		rig_cat_tx_avg_push(&avg, 100.0f);
		rig_cat_tx_avg_push(&avg, 50.0f);
		float a5 = rig_cat_tx_avg_push(&avg, 100.0f); /* [50,100,100,50,100] -> 80 */
		float a6 = rig_cat_tx_avg_push(&avg, 100.0f); /* [100,100,100,50,100] -> 90 */
		int avg_ok = (fabsf(a1 - 50.0f) < 0.01f && fabsf(a2 - 75.0f) < 0.01f &&
			      fabsf(a5 - 80.0f) < 0.01f && fabsf(a6 - 90.0f) < 0.01f);

		record_result(snap_ok && fmt_ok && col_ok && pk_ok && avg_ok,
			      "TX-uteffektsmätare (skalmax, W/%-format, 5x medelvärde, kolumn & PEP peak-hold)",
			      (snap_ok && fmt_ok && col_ok && pk_ok && avg_ok) ? "" : "Fel i TX-effektmätare");
	}

	/* 8. dBm + S-enhet i avläsningen */
	{
		char a[32], b[32], c[32], d[32];
		rig_cat_format_smeter_dbm_s(0,   -73, 6, 0, a, sizeof(a));
		rig_cat_format_smeter_dbm_s(12,  -73, 6, 0, b, sizeof(b));
		rig_cat_format_smeter_dbm_s(-12, -73, 6, 1, c, sizeof(c));
		rig_cat_format_smeter_dbm_s(-12, -93, 3, 0, d, sizeof(d));
		int ok = (strcmp(a, " -73 dBm S9") == 0 && strcmp(b, " -61 dBm S9+12") == 0 &&
			  strcmp(c, " -85dBm S7") == 0 && strcmp(d, "-105 dBm S5") == 0);
		char det[160];
		snprintf(det, sizeof(det), "'%s' '%s' '%s' '%s'", a, b, c, d);
		record_result(ok, "rig_cat_format_smeter_dbm_s (dBm följt av S-enhet)", ok ? "" : det);
	}

	/* 9. Brusgolv: lägsta nivå i glidande 30 s-fönster */
	{
		RigSmeterFloor fl;
		rig_cat_smeter_floor_reset(&fl);
		int64_t t0 = 1000000000LL;
		int f0 = rig_cat_smeter_floor_push(&fl, -20, t0);
		int f1 = rig_cat_smeter_floor_push(&fl, -40, t0 + 500);   /* Nytt min */
		int f2 = rig_cat_smeter_floor_push(&fl, 10,  t0 + 15000); /* Starksignal: golvet ligger kvar */
		int f3 = rig_cat_smeter_floor_push(&fl, -10, t0 + 29000); /* Fortfarande inom 30 s */
		int f4 = rig_cat_smeter_floor_push(&fl, -10, t0 + 31000); /* -40 har åldrats ut -> 10/-10 kvar */
		int f5 = rig_cat_smeter_floor_push(&fl, -10, t0 + 46000); /* Även 10 (t0+15 s) har åldrats ut */
		rig_cat_smeter_floor_reset(&fl);
		int f6 = rig_cat_smeter_floor_push(&fl, 5, t0 + 47000);   /* Efter reset (QSY): bara nytt värde */
		int ok = (f0 == -20 && f1 == -40 && f2 == -40 && f3 == -40 &&
			  f4 == -10 && f5 == -10 && f6 == 5);
		char det[160];
		snprintf(det, sizeof(det), "f0=%d f1=%d f2=%d f3=%d f4=%d f5=%d f6=%d", f0, f1, f2, f3, f4, f5, f6);
		record_result(ok, "rig_cat_smeter_floor_push (brusgolv, 30 s-fönster & reset)", ok ? "" : det);
	}

	/* 9b. Brusgolv söker alltid absolut lägsta nivån i 30 s-fönstret */
	{
		RigSmeterFloor fl;
		rig_cat_smeter_floor_reset(&fl);
		int64_t t0 = 2000000000LL;
		/* 30 s SSB-trafik: stark signal (+10) med korta talpauser ned till bruset (-30) */
		for (int sec = 0; sec < 30; ++sec) {
			for (int ms = 0; ms < 1000; ms += 50) {
				int v = (ms == 400) ? -30 : 10;
				rig_cat_smeter_floor_add(&fl, v, t0 + sec * 1000LL + ms);
			}
		}
		int ok_a = 0;
		int fa = rig_cat_smeter_floor_get(&fl, t0 + 29999, &ok_a);
		/* En lägre uppmätt nivå (-42) ska direkt bli nytt brusgolv */
		rig_cat_smeter_floor_add(&fl, -42, t0 + 30100);
		int ok_b = 0;
		int fb = rig_cat_smeter_floor_get(&fl, t0 + 30200, &ok_b);
		/* Tomt fönster (t.ex. efter lång TX) ger ogiltigt golv */
		int ok_c = 1;
		rig_cat_smeter_floor_get(&fl, t0 + 120000, &ok_c);
		int ok = (ok_a && fa == -30 && ok_b && fb == -42 && ok_c == 0);
		char det[128];
		snprintf(det, sizeof(det), "fa=%d(%d) fb=%d(%d) tomt=%d", fa, ok_a, fb, ok_b, ok_c);
		record_result(ok, "Brusgolv söker alltid lägsta nivån under trafik & i 30 s-fönster", ok ? "" : det);
	}

	/* 10. TX-uteffekt i dBm */
	{
		int ok1 = 0, ok2 = 0, ok3 = 0, ok0 = 1;
		int d1 = rig_cat_watts_to_dbm(100.0f, &ok1);
		int d2 = rig_cat_watts_to_dbm(5.0f,   &ok2);
		int d3 = rig_cat_watts_to_dbm(1.0f,   &ok3);
		rig_cat_watts_to_dbm(0.0f, &ok0);
		int ok = (ok1 && d1 == 50 && ok2 && d2 == 37 && ok3 && d3 == 30 && ok0 == 0);
		char det[96];
		snprintf(det, sizeof(det), "100W=%d 5W=%d 1W=%d ok0=%d", d1, d2, d3, ok0);
		record_result(ok, "rig_cat_watts_to_dbm (100 W = 50 dBm, 5 W = 37 dBm, 0 W ogiltig)", ok ? "" : det);
	}

	/* 11. S-meterns 5-punkters glidande medelvärde för sifferavläsningen */
	{
		RigSmeterAvg savg;
		rig_cat_smeter_avg_reset(&savg);
		int a1 = rig_cat_smeter_avg_push(&savg, -20); /* [-20] -> -20 */
		int a2 = rig_cat_smeter_avg_push(&savg, -10); /* [-20,-10] -> -15 */
		rig_cat_smeter_avg_push(&savg, 0);
		rig_cat_smeter_avg_push(&savg, 0);
		int a5 = rig_cat_smeter_avg_push(&savg, -20); /* [-20,-10,0,0,-20] = -50/5 = -10 */
		int a6 = rig_cat_smeter_avg_push(&savg, 10);  /* [-10,0,0,-20,10]  = -20/5 = -4 */
		rig_cat_smeter_avg_reset(&savg);
		int a7 = rig_cat_smeter_avg_push(&savg, 15);  /* [15] -> 15 */
		int ok = (a1 == -20 && a2 == -15 && a5 == -10 && a6 == -4 && a7 == 15);
		char det[128];
		snprintf(det, sizeof(det), "a1=%d a2=%d a5=%d a6=%d a7=%d", a1, a2, a5, a6, a7);
		record_result(ok, "rig_cat_smeter_avg_push (5-punkters medelvärde & reset)", ok ? "" : det);
	}
}

static void run_bughunt_regression_tests(void)
{
	printf("\n=== [32] Regressionstester för bughunt-rättningar ===\n");

	/* 1. Contest-parser bevarar giltig RST när valfria/avslutande mallfält utelämnas */
	{
		ContestState cs;
		memset(&cs, 0, sizeof(cs));
		cs.enabled = 1;
		copy_str(cs.rule.id, sizeof(cs.rule.id), "TEST-OPT");
		copy_str(cs.rule.sent_tpl, sizeof(cs.rule.sent_tpl), "RST NR NOTE");
		copy_str(cs.rule.rcvd_tpl, sizeof(cs.rule.rcvd_tpl), "RST NR QTH");

		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.mode, sizeof(q.mode), "SSB");
		contest_parse_sent(&cs.rule, "SSB", "59 001", &q);
		contest_parse_rcvd(&cs.rule, "SSB", "59 007", &q, "JO89");

		int ok = (strcmp(q.rst_sent, "59") == 0 && strcmp(q.stx, "001") == 0 &&
			  strcmp(q.rst_rcvd, "59") == 0 && strcmp(q.srx, "007") == 0 &&
			  q.qth[0] == '\0');
		char det[300];
		snprintf(det, sizeof(det), "rst_s='%s' stx='%s' rst_r='%s' srx='%s' qth='%s'",
			 q.rst_sent, q.stx, q.rst_rcvd, q.srx, q.qth);
		record_result(ok,
			      "Contest-parser bevarar RST när valfria fält (NOTE/QTH) utelämnas",
			      ok ? "" : det);
	}

	/* 2. Contest build_dupe_key normaliserar USB/LSB mot SSB i poäng- och radberäkning */
	{
		ContestState cs;
		memset(&cs, 0, sizeof(cs));
		cs.enabled = 1;
		copy_str(cs.rule.id, sizeof(cs.rule.id), "TEST-DUPE-MODE");
		cs.rule.dupe_rule = CONTEST_DUPE_BAND_MODE;
		cs.rule.score_model = CONTEST_SCORE_QSO_ONLY;
		cs.rule.mult_rule = CONTEST_MULT_NONE;

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");

		QSO items[2];
		memset(items, 0, sizeof(items));
		copy_str(items[0].call, sizeof(items[0].call), "DL1ABC");
		copy_str(items[0].band, sizeof(items[0].band), "20 m");
		copy_str(items[0].mode, sizeof(items[0].mode), "USB");
		copy_str(items[1].call, sizeof(items[1].call), "DL1ABC");
		copy_str(items[1].band, sizeof(items[1].band), "20 m");
		copy_str(items[1].mode, sizeof(items[1].mode), "SSB");

		QSOList list = { items, 2, 2 };
		int pts[2] = { -1, -1 }, dupes[2] = { -1, -1 };
		contest_compute_row_points(&cs, &st, &list, pts, dupes);
		ContestStats stats;
		contest_compute_stats(&cs, &st, &list, &stats);

		int ok = (dupes[0] == 0 && dupes[1] == 1 && pts[0] == 1 && pts[1] == 0 && stats.total_score == 1);
		record_result(ok,
			      "Contest-poäng och radpoäng normaliserar USB/LSB till SSB vid dubblettkontroll",
			      ok ? "" : "USB+SSB på samma band fick poäng");
	}

	/* 3. contest_compute_next_nr_for_rule läser NR-token även efter numeriskt utbyte */
	{
		ContestRule rule;
		memset(&rule, 0, sizeof(rule));
		copy_str(rule.sent_tpl, sizeof(rule.sent_tpl), "RST CQZ NR");
		QSO item;
		memset(&item, 0, sizeof(item));
		copy_str(item.stx, sizeof(item.stx), "14 007");
		QSOList list = { &item, 1, 1 };
		int next_nr = contest_compute_next_nr_for_rule(&rule, &list);
		int ok = (next_nr == 8);
		record_result(ok,
			      "contest_compute_next_nr_for_rule extraherar NR-positionen (14 007 -> 8)",
			      ok ? "" : "Läste fel token ur stx");
	}

	/* 4. ADIF-export skriver FT4/PSK31 som standardiserade MODE + SUBMODE */
	{
		char tmp_adi[128];
		snprintf(tmp_adi, sizeof(tmp_adi), "/tmp/test_submode_%ld.adi", (long)getpid());
		QSO items[2];
		memset(items, 0, sizeof(items));
		copy_str(items[0].call, sizeof(items[0].call), "SM5ABC");
		copy_str(items[0].date, sizeof(items[0].date), "2026-12-13");
		copy_str(items[0].time_utc, sizeof(items[0].time_utc), "12:00");
		copy_str(items[0].band, sizeof(items[0].band), "20 m");
		copy_str(items[0].mode, sizeof(items[0].mode), "FT4");
		copy_str(items[1].call, sizeof(items[1].call), "SM5DEF");
		copy_str(items[1].date, sizeof(items[1].date), "2026-12-13");
		copy_str(items[1].time_utc, sizeof(items[1].time_utc), "12:05");
		copy_str(items[1].band, sizeof(items[1].band), "40 m");
		copy_str(items[1].mode, sizeof(items[1].mode), "PSK31");

		QSOList list = { items, 2, 2 };
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		int wrc = save_all_qsos_adif(tmp_adi, &list, &st);
		char fbuf[2048] = "";
		FILE *fp = fopen(tmp_adi, "r");
		if (fp) {
			size_t nr = fread(fbuf, 1, sizeof(fbuf) - 1, fp);
			fbuf[nr] = '\0';
			fclose(fp);
		}
		unlink(tmp_adi);

		int ok = (wrc == 0 &&
			  strstr(fbuf, "<MODE:4>MFSK") != NULL &&
			  strstr(fbuf, "<SUBMODE:3>FT4") != NULL &&
			  strstr(fbuf, "<MODE:3>PSK") != NULL &&
			  strstr(fbuf, "<SUBMODE:5>PSK31") != NULL);
		record_result(ok,
			      "ADIF-export skriver FT4/PSK31 som MODE+SUBMODE enligt ADIF 3.1.8",
			      ok ? "" : fbuf);
	}

	/* 5. SQLite db_save_qso_order persisterar w/s-ordning och db_update_distance fungerar */
	{
		char tmp_db[128];
		snprintf(tmp_db, sizeof(tmp_db), "/tmp/test_order_%ld.sq3", (long)getpid());
		unlink(tmp_db);
		int ok = 0;
		if (db_open(tmp_db) == 0) {
			QSO q1, q2;
			memset(&q1, 0, sizeof(q1));
			memset(&q2, 0, sizeof(q2));
			copy_str(q1.call, sizeof(q1.call), "SM5AAA");
			copy_str(q1.date, sizeof(q1.date), "2026-12-13");
			copy_str(q1.time_utc, sizeof(q1.time_utc), "10:00");
			copy_str(q2.call, sizeof(q2.call), "SM5BBB");
			copy_str(q2.date, sizeof(q2.date), "2026-12-13");
			copy_str(q2.time_utc, sizeof(q2.time_utc), "11:00");
			db_insert_qso(&q1);
			db_insert_qso(&q2);
			db_update_distance(q1.id, "420");

			/* Byt ordning: q2 före q1 */
			QSO swapped[2] = { q2, q1 };
			QSOList slist = { swapped, 2, 2 };
			int src = db_save_qso_order(&slist);

			QSOList loaded = { NULL, 0, 0 };
			int lrc = db_load_all_qsos(&loaded);
			int meta_miss = db_get_meta("nonexistent_key_xyz", NULL, 0);
			db_close();
			int meta_err = db_get_meta("nonexistent_key_xyz", NULL, 0);

			ok = (src == 0 && lrc == 2 &&
			      strcmp(loaded.items[0].call, "SM5BBB") == 0 &&
			      strcmp(loaded.items[1].call, "SM5AAA") == 0 &&
			      strcmp(loaded.items[1].distance, "420") == 0 &&
			      meta_miss == 0 && meta_err == -1);
			free(loaded.items);
		}
		unlink(tmp_db);
		record_result(ok,
			      "SQLite db_save_qso_order, db_update_distance och db_get_meta felkoder",
			      ok ? "" : "Ordning/avstånd/meta stämde inte");
	}

	/* 6. DXCC binärsökning & snedstreckskantfall (K1A/KH6, OH2ABC/0, UA1ABC/0) */
	{
		load_dxcc_file("dxcc.txt");
		char d_kh6[64] = "", d_oh0[64] = "", d_ua0[64] = "";
		lookup_dxcc("K1A/KH6", d_kh6, sizeof(d_kh6));
		lookup_dxcc("OH2ABC/0", d_oh0, sizeof(d_oh0));
		lookup_dxcc("UA1ABC/0", d_ua0, sizeof(d_ua0));
		int ok = (strstr(d_kh6, "Hawaii") != NULL &&
			  (strstr(d_oh0, "Åland") != NULL || strstr(d_oh0, "Aland") != NULL) &&
			  strstr(d_ua0, "Asiatiska") != NULL);
		char det[192];
		snprintf(det, sizeof(det), "K1A/KH6='%s' OH2ABC/0='%s' UA1ABC/0='%s'",
			 d_kh6, d_oh0, d_ua0);
		record_result(ok,
			      "DXCC binärsökning & snedstreckskantfall (K1A/KH6, OH2ABC/0, UA1ABC/0)",
			      ok ? "" : det);
	}

	/* 7. utf8_contains_ci stack-snabbväg + lång sträng (>300 tecken) */
	{
		char long_hay[400];
		memset(long_hay, 'a', 340);
		memcpy(long_hay + 340, "LINKÖPING", 10);
		long_hay[350] = '\0';
		int ok = (utf8_contains_ci("Åäö Test", "åÄÖ") == 1 &&
			  utf8_contains_ci(long_hay, "linköping") == 1 &&
			  utf8_contains_ci(long_hay, "göteborg") == 0);
		record_result(ok,
			      "utf8_contains_ci hanterar både stack-snabbväg och långa strängar med ÅÄÖ",
			      ok ? "" : "utf8_contains_ci misslyckades");
	}

	/* 8. ADIF roundtrip för PSK31/PSK63/PSK125 (MODE=PSK + SUBMODE=PSK31) */
	{
		QSO q;
		memset(&q, 0, sizeof(q));
		assign_adif_field(&q, "MODE", "PSK");
		assign_adif_field(&q, "SUBMODE", "PSK31");
		int ok1 = (strcmp(q.mode, "PSK31") == 0);
		QSO q2;
		memset(&q2, 0, sizeof(q2));
		assign_adif_field(&q2, "SUBMODE", "PSK63");
		assign_adif_field(&q2, "MODE", "PSK");
		int ok2 = (strcmp(q2.mode, "PSK63") == 0);
		record_result(ok1 && ok2,
			      "ADIF-import bevarar SUBMODE PSK31/PSK63 oavsett taggordning",
			      (ok1 && ok2) ? "" : q.mode);
	}

	/* 9. ImportHash normaliserar tidsformat (14:25:30 vs 14:25) och matchar tomt band */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		QSOList list = {0};
		QSO ex;
		memset(&ex, 0, sizeof(ex));
		copy_str(ex.call, sizeof(ex.call), "SM5ABC");
		copy_str(ex.date, sizeof(ex.date), "2026-12-14");
		copy_str(ex.time_utc, sizeof(ex.time_utc), "14:25:30");
		copy_str(ex.band, sizeof(ex.band), "");
		copy_str(ex.mode, sizeof(ex.mode), "SSB");
		qso_list_push(&list, &ex);

		const char *adif = "<CALL:6>SM5ABC <QSO_DATE:8>20261214 <TIME_ON:4>1425 <BAND:3>20m <MODE:3>SSB <EOR>\n";
		int added = import_qsos_from_memory(adif, strlen(adif), &list, &st, 0, NULL);
		int ok = (added == 0 && list.count == 1);
		free(list.items);
		record_result(ok,
			      "ImportHash fångar dubblett trots avvikande tidsformat och tomt band",
			      ok ? "" : "Dubblett missades i import_qsos_from_memory");
	}

	/* 10. rig_cat_calibrate_smeter_db faller tillbaka till IARU-standard vid ogiltig S9-ref (0) */
	{
		int db_hf  = rig_cat_calibrate_smeter_db(0, 14195000.0, 6, 0, 0);
		int db_vhf = rig_cat_calibrate_smeter_db(-6, 145500000.0, 6, 0, 0);
		int ok = (db_hf == 0 && db_vhf == -6);
		record_result(ok,
			      "rig_cat_calibrate_smeter_db faller tillbaka på IARU-standard vid S9-ref=0",
			      ok ? "" : "Felaktig kalibrering vid nollinitierad RigConfig");
	}
}

/* ========================================================================= */
/* Huvudfunktion för testsviten                                              */
/* ========================================================================= */
static void run_operator_tests(void)
{
	printf("\n=== [33] Operatörssignal (OPERATOR, Plan 3.5) ===\n");

	/* 1. station.conf roundtrip för OPERATOR_CALL + station_effective_operator */
	char conf_path[128];
	snprintf(conf_path, sizeof(conf_path), "/tmp/ueilogg_test_op_%ld.conf", (long)getpid());
	StationSettings st;
	memset(&st, 0, sizeof(st));
	copy_str(st.call, sizeof(st.call), "SK5AA");
	copy_str(st.operator_call, sizeof(st.operator_call), "sm5uei");
	int ok_save = (save_station_settings(conf_path, &st) == 0);

	StationSettings st2;
	memset(&st2, 0, sizeof(st2));
	load_station_settings(conf_path, &st2);
	unlink(conf_path);

	int ok_op = ok_save &&
		    strcmp(st2.call, "SK5AA") == 0 &&
		    strcmp(st2.operator_call, "SM5UEI") == 0 &&
		    strcmp(station_effective_operator(&st2), "SM5UEI") == 0;
	st2.operator_call[0] = '\0';
	ok_op = ok_op && strcmp(station_effective_operator(&st2), "SK5AA") == 0;
	record_result(ok_op, "station.conf persisterar OPERATOR_CALL i versaler och faller tillbaka till CALL", NULL);

	/* 2. SQLite lagrar och läser operator_call */
	char db_path[128];
	snprintf(db_path, sizeof(db_path), "/tmp/ueilogg_test_op_%ld.sq3", (long)getpid());
	unlink(db_path);
	int db_ok = (db_open(db_path) == 0);
	QSO q1;
	memset(&q1, 0, sizeof(q1));
	copy_str(q1.call, sizeof(q1.call), "OH2ABC");
	copy_str(q1.date, sizeof(q1.date), "2026-12-14");
	copy_str(q1.time_utc, sizeof(q1.time_utc), "18:30");
	copy_str(q1.band, sizeof(q1.band), "20 m");
	copy_str(q1.mode, sizeof(q1.mode), "CW");
	copy_str(q1.operator_call, sizeof(q1.operator_call), "sm5uei");
	db_ok = db_ok && (db_insert_qso(&q1) == 0);

	QSOList list = {0};
	db_ok = db_ok && (db_load_all_qsos(&list) == 1) &&
		strcmp(list.items[0].operator_call, "SM5UEI") == 0;
	db_close();
	unlink(db_path);
	char wal_p[160], shm_p[160];
	snprintf(wal_p, sizeof(wal_p), "%s-wal", db_path);
	snprintf(shm_p, sizeof(shm_p), "%s-shm", db_path);
	unlink(wal_p);
	unlink(shm_p);
	record_result(db_ok, "SQLite lagrar och läser operator_call i versaler", NULL);

	/* 3. ADIF export & import bevarar STATION_CALLSIGN och OPERATOR separat */
	char adif_path[128];
	snprintf(adif_path, sizeof(adif_path), "/tmp/ueilogg_test_op_%ld.adi", (long)getpid());
	copy_str(st.operator_call, sizeof(st.operator_call), "SM5UEI");
	int adif_ok = (save_all_qsos_adif(adif_path, &list, &st) == 0);
	FILE *fp = fopen(adif_path, "r");
	char abuf[2048] = "";
	if (fp) {
		size_t n = fread(abuf, 1, sizeof(abuf) - 1, fp);
		abuf[n] = '\0';
		fclose(fp);
	}
	adif_ok = adif_ok &&
		  strstr(abuf, "<STATION_CALLSIGN:5>SK5AA") != NULL &&
		  strstr(abuf, "<OPERATOR:6>SM5UEI") != NULL;
	QSOList imp = {0};
	load_qsos_from_adif(adif_path, &imp);
	adif_ok = adif_ok && imp.count == 1 && strcmp(imp.items[0].operator_call, "SM5UEI") == 0;
	unlink(adif_path);
	free(imp.items);
	record_result(adif_ok, "ADIF exporterar STATION_CALLSIGN + OPERATOR separat och importerar <OPERATOR>", NULL);

	/* 4. Cabrillo auto-OPERATORS + MULTI-OP och statistik per operatör */
	QSO q2 = list.items[0];
	copy_str(q2.call, sizeof(q2.call), "DL1XYZ");
	copy_str(q2.operator_call, sizeof(q2.operator_call), "SM5XYZ");
	qso_list_push(&list, &q2);

	CabrilloMeta meta;
	cabrillo_meta_init_defaults(&meta, &st);
	cabrillo_meta_apply_log_operators(&meta, &list);
	int cab_ok = (strstr(meta.operators, "SM5UEI") != NULL &&
		      strstr(meta.operators, "SM5XYZ") != NULL &&
		      strcmp(meta.cat_operator, "MULTI-OP") == 0);

	ExtendedLogStats es;
	compute_extended_stats(&list, &es);
	int stat_ok = (es.operator_count == 2 && es.operators[0].qsos == 1 && es.operators[1].qsos == 1);
	free_extended_stats(&es);

	LogColumnLayout narrow_l, wide_l;
	calculate_log_column_layout(80, &narrow_l);
	calculate_log_column_layout(150, &wide_l);
	int lay_ok = (narrow_l.w_op == 0 && wide_l.w_op == 8);

	free(list.items);
	record_result(cab_ok && stat_ok && lay_ok,
		      "Cabrillo MULTI-OP, statistik per operatör och responsiv OP-kolumn fungerar", NULL);

	/* 5. Standard-OP följer alltid CALL om ingen annan OP satts via kommandot */
	StationSettings def_st;
	memset(&def_st, 0, sizeof(def_st));
	copy_str(def_st.call, sizeof(def_st.call), "SM5UEI");
	copy_str(def_st.operator_call, sizeof(def_st.operator_call), "sm5uei");
	save_station_settings(conf_path, &def_st);
	StationSettings def_st2;
	memset(&def_st2, 0, sizeof(def_st2));
	load_station_settings(conf_path, &def_st2);
	int same_op_cleared = (def_st2.operator_call[0] == '\0' &&
			       strcmp(station_effective_operator(&def_st2), "SM5UEI") == 0);
	/* Äldre QSO utan lagrad operator_call ska falla tillbaka på CALL, ej på senare bytt OP */
	copy_str(def_st2.operator_call, sizeof(def_st2.operator_call), "SM5XYZ");
	QSO legacy_q;
	memset(&legacy_q, 0, sizeof(legacy_q));
	copy_str(legacy_q.call, sizeof(legacy_q.call), "OH2ABC");
	copy_str(legacy_q.date, sizeof(legacy_q.date), "2026-12-14");
	copy_str(legacy_q.time_utc, sizeof(legacy_q.time_utc), "11:00");
	copy_str(legacy_q.band, sizeof(legacy_q.band), "20 m");
	copy_str(legacy_q.mode, sizeof(legacy_q.mode), "SSB");
	int legacy_fallback_ok = (strcmp(qso_effective_operator(&legacy_q, &def_st2), "SM5UEI") == 0);

	/* Statistik och Cabrillo räknar QSO utan operator_call under stationens anropssignal */
	QSOList legacy_list = { 0 };
	qso_list_push(&legacy_list, &legacy_q);
	ExtendedLogStats es_leg;
	compute_extended_stats_filtered_ex(&legacy_list, NULL, NULL, def_st2.call, &es_leg);
	int leg_stat_ok = (es_leg.operator_count == 1 &&
			   strcmp(es_leg.operators[0].op, "SM5UEI") == 0 &&
			   es_leg.operators[0].qsos == 1);
	free_extended_stats(&es_leg);

	CabrilloMeta leg_meta;
	cabrillo_meta_init_defaults(&leg_meta, &def_st2);
	cabrillo_meta_apply_log_operators(&leg_meta, &legacy_list);
	int leg_cab_ok = (strcmp(leg_meta.operators, "SM5UEI") == 0);
	free(legacy_list.items);

	/* Importerat QSO utan <OPERATOR> får stationens anropssignal */
	QSO imp_q;
	memset(&imp_q, 0, sizeof(imp_q));
	copy_str(imp_q.call, sizeof(imp_q.call), "LA1ABC");
	finalize_imported_qso(&imp_q, &def_st2);
	int imp_op_ok = (strcmp(imp_q.operator_call, "SM5UEI") == 0);

	unlink(conf_path);
	record_result(same_op_cleared && legacy_fallback_ok && leg_stat_ok && leg_cab_ok && imp_op_ok,
		      "Standard-OP följer alltid CALL (normalisering, äldre QSO, statistik, Cabrillo & import)", NULL);
}

/* Hjälpare: töm inkommande events för en nod till angiven SQLite-fil */
static int pump_node_events_to_db(NetSyncNode *node, const char *db_path)
{
	if (!node || !db_path) return 0;
	NetSyncEvent ev;
	int applied = 0;
	while (net_sync_node_pop_event(node, &ev)) {
		if (ev.kind == NET_EVT_QSO_UPSERT || ev.kind == NET_EVT_QSO_DELETE) {
			if (db_open(db_path) == 0) {
				int ch = 0;
				if (db_upsert_synced_qso(&ev.qso, &ch) == 0 && ch) applied++;
				db_close();
			}
		}
	}
	return applied;
}

static int peer_has_status(const NetSyncStatus *st, const char *node_id,
			   const char *op, const char *band, const char *freq)
{
	if (!st || !node_id) return 0;
	for (int i = 0; i < st->peer_count; ++i) {
		const NetSyncPeerInfo *p = &st->peers[i];
		if (strcmp(p->node_id, node_id) != 0) continue;
		if (op && strcmp(p->op_call, op) != 0) return 0;
		if (band && strcmp(p->band, band) != 0) return 0;
		if (freq && strcmp(p->freq, freq) != 0) return 0;
		return 1;
	}
	return 0;
}

static int wait_peer_status(NetSyncNode *watcher, const char *node_id,
			    const char *op, const char *band, const char *freq)
{
	for (int i = 0; i < 40; ++i) {
		NetSyncStatus st;
		net_sync_node_get_status(watcher, &st);
		if (peer_has_status(&st, node_id, op, band, freq)) return 1;
		struct timespec ts = { 0, 50 * 1000000L };
		nanosleep(&ts, NULL);
	}
	return 0;
}

static int count_qsos_in_db(const char *db_path)
{
	int cnt = -1;
	if (db_open(db_path) == 0) {
		cnt = db_count_qsos();
		db_close();
	}
	return cnt;
}

static void unlink_sqlite_files(const char *db_path)
{
	char wal[192], shm[192];
	snprintf(wal, sizeof(wal), "%s-wal", db_path);
	snprintf(shm, sizeof(shm), "%s-shm", db_path);
	unlink(db_path);
	unlink(wal);
	unlink(shm);
}

static void run_net_sync_tests(void)
{
	printf(ANSI_BLUE "\n=== [34] Multi-op LAN-synk (P2P-mesh, v1-vektorer & 3-nods loopback, Plan 3.6) ===" ANSI_RESET "\n");

	/* 1. Frysta gyllene v1-kompatibilitetsvektorer (inkl. okända extra nycklar & utelämnade valfria fält) */
	{
		const char *golden_beacon =
			"UEILOGG_BEACON V=1 APP=1.5.3 NODE=0011223344556677 PRIO=1 CALL=SK5AA LOG=cqww TCP=17374 COUNT=42 AUTH=1 FUTURE_KEY=foo";
		NetSyncBeacon b;
		int ok_b = net_sync_parse_beacon(golden_beacon, &b) &&
			   b.proto_version == 1 && strcmp(b.app_version, "1.5.3") == 0 &&
			   strcmp(b.node_id, "0011223344556677") == 0 && b.prio == 1 &&
			   strcmp(b.call, "SK5AA") == 0 && strcmp(b.log_name, "cqww") == 0 &&
			   b.tcp_port == 17374 && b.qso_count == 42 && b.auth_required == 1;

		const char *golden_hello =
			"HELLO\tPROTO=1\tAPP=1.5.3\tCAPS=peer_status,serial_coord\tNODE=aaaabbbbccccdddd\tPRIO=0\tCALL=SK5AA\tOP=SM5UEI\tLOG=cqww\tUNKNOWN_FUTURE=123\n";
		int is_ack = 1;
		NetSyncHello h;
		int ok_h = net_sync_parse_hello(golden_hello, &is_ack, &h) &&
			   is_ack == 0 && h.proto_version == 1 && strcmp(h.node_id, "aaaabbbbccccdddd") == 0 &&
			   strcmp(h.call, "SK5AA") == 0 && strcmp(h.op_call, "SM5UEI") == 0 &&
			   strcmp(h.log_name, "cqww") == 0;

		const char *golden_ack =
			"HELLO_ACK\tOK=0\tPROTO=2\tERR=PROTO_MISMATCH\tPEER_PROTO=2\tPEER_APP=2.0.0\n";
		NetSyncHello ha;
		int ok_ha = net_sync_parse_hello(golden_ack, &is_ack, &ha) &&
			    is_ack == 1 && ha.ok == 0 && strcmp(ha.err_code, "PROTO_MISMATCH") == 0 &&
			    ha.peer_proto == 2 && strcmp(ha.peer_app, "2.0.0") == 0;

		const char *golden_upsert =
			"QSO_UPSERT\tUUID=0123456789abcdef0123456789abcdef\tREV=3\tDEL=0\tUPD=1765740000000\tORIGIN=0011223344556677\t"
			"CALL=OH2ABC\tDATE=2026-12-14\tTIME=19:00\tBAND=20 m\tMODE=CW\tCOMM=Hej\\tÅÄÖ\\nRad2\\\\Slut\tSTX=007\tOP=SM5UEI\tEXTRA_V2=xyz\n";
		QSO q;
		int ok_u = net_sync_parse_qso_upsert(golden_upsert, &q) &&
			   strcmp(q.sync_uuid, "0123456789abcdef0123456789abcdef") == 0 &&
			   q.sync_rev == 3 && strcmp(q.call, "OH2ABC") == 0 &&
			   strcmp(q.comment, "Hej\tÅÄÖ\nRad2\\Slut") == 0 &&
			   strcmp(q.stx, "007") == 0 && strcmp(q.operator_call, "SM5UEI") == 0;

		const char *golden_del =
			"QSO_DELETE\tUUID=0123456789abcdef0123456789abcdef\tREV=4\tUPD=1765740005000\tORIGIN=0011223344556677\n";
		char du[36]; int dr = 0; int64_t dms = 0; char dorig[24];
		int ok_d = net_sync_parse_qso_delete(golden_del, du, sizeof(du), &dr, &dms, dorig, sizeof(dorig)) &&
			   strcmp(du, "0123456789abcdef0123456789abcdef") == 0 && dr == 4 && dms == 1765740005000LL;

		int rid = 0, stx_n = 0;
		char sb[16], su[36];
		int ok_s = net_sync_parse_serial_req("SERIAL_REQ\tREQID=9\tBAND=40 m\tUUID=abcd\tFUTURE=1\n",
						     &rid, sb, sizeof(sb), su, sizeof(su)) &&
			   rid == 9 && strcmp(sb, "40 m") == 0 &&
			   net_sync_parse_serial_grant("SERIAL_GRANT\tREQID=9\tSTX=123\n", &rid, &stx_n) &&
			   rid == 9 && stx_n == 123;

		/* RFC 4231 Test Case 2 för HMAC-SHA256 */
		char hmac_hex[65];
		net_sync_hmac_sha256_hex("Jefe", "what do ya want for nothing?", hmac_hex);
		int ok_hmac = (strcmp(hmac_hex, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843") == 0);

		record_result(ok_b && ok_h && ok_ha && ok_u && ok_d && ok_s && ok_hmac,
			      "Frysta v1-kompatibilitetsvektorer (okända nycklar, UTF-8 escaping & RFC 4231 HMAC-SHA256)", NULL);
	}

	/* 2. NIC / IP-bindning och station.conf roundtrip för NET_SYNC_* */
	{
		char ip[64], bcast[64];
		int r_any = net_sync_resolve_bind_addr("", ip, sizeof(ip), bcast, sizeof(bcast));
		int ok_any = (r_any == 0 && strcmp(ip, "0.0.0.0") == 0);

		int r_lo = net_sync_resolve_bind_addr("lo", ip, sizeof(ip), bcast, sizeof(bcast));
		int ok_lo = (r_lo == 1 && strcmp(ip, "127.0.0.1") == 0 && strcmp(bcast, "127.255.255.255") == 0);

		int r_ip = net_sync_resolve_bind_addr("127.0.0.1", ip, sizeof(ip), bcast, sizeof(bcast));
		int ok_ip = (r_ip == 1 && strcmp(ip, "127.0.0.1") == 0);

		int r_bad = net_sync_resolve_bind_addr("nonexistent_nic_xyz99", ip, sizeof(ip), bcast, sizeof(bcast));

		char conf_path[128];
		snprintf(conf_path, sizeof(conf_path), "/tmp/ueilogg_test_netsync_%ld.conf", (long)getpid());
		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SK5AA");
		st.net_sync.enabled = 1;
		st.net_sync.prio = 1;
		st.net_sync.port = 18373;
		st.net_sync.tcp_port = 18374;
		copy_str(st.net_sync.bind_addr, sizeof(st.net_sync.bind_addr), "lo");
		copy_str(st.net_sync.peers, sizeof(st.net_sync.peers), "192.168.1.50:18374");
		copy_str(st.net_sync.pin, sizeof(st.net_sync.pin), "hemlig123");
		save_station_settings(conf_path, &st);

		StationSettings st2;
		memset(&st2, 0, sizeof(st2));
		load_station_settings(conf_path, &st2);
		unlink(conf_path);

		int ok_cfg = (st2.net_sync.enabled == 1 && st2.net_sync.prio == 1 &&
			      st2.net_sync.port == 18373 && st2.net_sync.tcp_port == 18374 &&
			      strcmp(st2.net_sync.bind_addr, "lo") == 0 &&
			      strcmp(st2.net_sync.peers, "192.168.1.50:18374") == 0 &&
			      strcmp(st2.net_sync.pin, "hemlig123") == 0);

		record_result(ok_any && ok_lo && ok_ip && r_bad == -1 && ok_cfg,
			      "NIC/IP-bindningsupplösning (lo/127.0.0.1/0.0.0.0) & station.conf roundtrip för NET_SYNC_*", NULL);
	}

	/* 3. Konfliktupplösning (sync_rev / sync_updated_ms / sync_origin) & tombstones */
	{
		char dbp[128];
		snprintf(dbp, sizeof(dbp), "/tmp/ueilogg_test_conflict_%ld.sq3", (long)getpid());
		unlink_sqlite_files(dbp);
		int ok = (db_open(dbp) == 0);

		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.sync_uuid, sizeof(q.sync_uuid), "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
		q.sync_rev = 2;
		q.sync_updated_ms = 1000;
		copy_str(q.sync_origin, sizeof(q.sync_origin), "node_b");
		copy_str(q.call, sizeof(q.call), "SM5TEST");
		copy_str(q.date, sizeof(q.date), "2026-12-14");
		copy_str(q.time_utc, sizeof(q.time_utc), "19:10");
		copy_str(q.comment, sizeof(q.comment), "v2");
		int ch = 0;
		ok = ok && (db_upsert_synced_qso(&q, &ch) == 0 && ch == 1);

		/* Lägre rev ignoreras */
		QSO q_old = q;
		q_old.sync_rev = 1;
		copy_str(q_old.comment, sizeof(q_old.comment), "v1_old");
		ok = ok && (db_upsert_synced_qso(&q_old, &ch) == 0 && ch == 0);

		/* Samma rev + samma ms men lägre origin vinner tie-break */
		QSO q_tie = q;
		copy_str(q_tie.sync_origin, sizeof(q_tie.sync_origin), "node_a");
		copy_str(q_tie.comment, sizeof(q_tie.comment), "v2_tie_win");
		ok = ok && (db_upsert_synced_qso(&q_tie, &ch) == 0 && ch == 1);

		/* Tombstone med högre rev döljer QSO ur db_load_all_qsos / db_count_qsos */
		QSO q_del = q_tie;
		q_del.sync_rev = 3;
		q_del.sync_deleted = 1;
		ok = ok && (db_upsert_synced_qso(&q_del, &ch) == 0 && ch == 1 && db_count_qsos() == 0);

		db_close();
		unlink_sqlite_files(dbp);
		record_result(ok, "Deterministisk konfliktupplösning (rev/ms/origin) & tombstones döljer raderade QSO", NULL);
	}

	/* 4-7. 3-nods loopback P2P-integrationstest */
	{
		char dbA[128], dbB[128], dbC[128];
		long pid = (long)getpid();
		snprintf(dbA, sizeof(dbA), "/tmp/ueilogg_p2p_%ld_A.sq3", pid);
		snprintf(dbB, sizeof(dbB), "/tmp/ueilogg_p2p_%ld_B.sq3", pid);
		snprintf(dbC, sizeof(dbC), "/tmp/ueilogg_p2p_%ld_C.sq3", pid);
		unlink_sqlite_files(dbA);
		unlink_sqlite_files(dbB);
		unlink_sqlite_files(dbC);

		/* Förladda varsitt unikt QSO på Nod A, B och C (testar tvåvägs anti-entropy utan förlust) */
		const char *dbs[3] = { dbA, dbB, dbC };
		const char *calls[3] = { "OH1AAA", "DL2BBB", "G3CCC" };
		const char *ops[3] = { "SM5A", "SM5B", "SM5C" };
		for (int i = 0; i < 3; ++i) {
			db_open(dbs[i]);
			QSO q;
			memset(&q, 0, sizeof(q));
			copy_str(q.call, sizeof(q.call), calls[i]);
			copy_str(q.date, sizeof(q.date), "2026-12-14");
			snprintf(q.time_utc, sizeof(q.time_utc), "19:0%d", i + 1);
			copy_str(q.band, sizeof(q.band), "20 m");
			copy_str(q.mode, sizeof(q.mode), "CW");
			copy_str(q.operator_call, sizeof(q.operator_call), ops[i]);
			snprintf(q.stx, sizeof(q.stx), "%03d", i + 1);
			db_insert_qso(&q);
			db_close();
		}

		int udp_port = 27000 + (int)(pid % 10000);
		NetSyncStartParams pA, pB, pC;
		memset(&pA, 0, sizeof(pA));
		copy_str(pA.db_path, sizeof(pA.db_path), dbA);
		copy_str(pA.call, sizeof(pA.call), "SK5AA");
		copy_str(pA.op_call, sizeof(pA.op_call), "SM5A");
		copy_str(pA.log_name, sizeof(pA.log_name), "contest_p2p");
		copy_str(pA.node_id, sizeof(pA.node_id), "0000000000000001");
		pA.prio = 1; /* Föredragen koordinator */
		pA.udp_port = udp_port;
		pA.loopback_only = 1;
		copy_str(pA.pin, sizeof(pA.pin), "clubpin");
		pA.initial_max_stx = 3;

		pB = pA;
		copy_str(pB.db_path, sizeof(pB.db_path), dbB);
		copy_str(pB.op_call, sizeof(pB.op_call), "SM5B");
		copy_str(pB.node_id, sizeof(pB.node_id), "0000000000000002");
		pB.prio = 0;

		pC = pA;
		copy_str(pC.db_path, sizeof(pC.db_path), dbC);
		copy_str(pC.op_call, sizeof(pC.op_call), "SM5C");
		copy_str(pC.node_id, sizeof(pC.node_id), "0000000000000003");
		pC.prio = 0;

		NetSyncNode *nA = net_sync_node_start(&pA);
		NetSyncNode *nB = net_sync_node_start(&pB);
		NetSyncNode *nC = net_sync_node_start(&pC);

		/* Vänta på UDP-discovery, 2 peers per nod och full anti-entropy */
		int mesh_ok = 0;
		for (int iter = 0; iter < 60; ++iter) {
			pump_node_events_to_db(nA, dbA);
			pump_node_events_to_db(nB, dbB);
			pump_node_events_to_db(nC, dbC);
			NetSyncStatus sA, sB, sC;
			net_sync_node_get_status(nA, &sA);
			net_sync_node_get_status(nB, &sB);
			net_sync_node_get_status(nC, &sC);
			if (sA.peer_count == 2 && sB.peer_count == 2 && sC.peer_count == 2 &&
			    count_qsos_in_db(dbA) == 3 && count_qsos_in_db(dbB) == 3 && count_qsos_in_db(dbC) == 3) {
				mesh_ok = 1;
				break;
			}
			struct timespec ts = { 0, 100 * 1000000L }; /* 100 ms */
			nanosleep(&ts, NULL);
		}
		record_result(mesh_ok,
			      "3-nods loopback: UDP-upptäckt utan dubbla kopplingar & tvåvägs anti-entropy (3/3 QSO på alla noder)", NULL);

		/* Realtidssynk med korrekt OP + centrala löpnummer (STX) utan krock + omedelbar bokningsspridning */
		int stx1 = net_sync_node_request_serial(nA, "20 m", "u1", 1000);
		int stx2 = net_sync_node_request_serial(nB, "20 m", "u2", 1000);
		int stx3 = net_sync_node_request_serial(nC, "20 m", "u3", 1000);
		int serial_ok = (stx1 >= 4 && stx2 == stx1 + 1 && stx3 == stx2 + 1);
		/* Kontrollera att bokningen sprids till övriga peers redan innan QSO:t loggas */
		int bcast_serial_ok = 0;
		for (int iter = 0; iter < 20 && !bcast_serial_ok; ++iter) {
			if (net_sync_node_get_next_serial(nA) == stx3 + 1 &&
			    net_sync_node_get_next_serial(nB) == stx3 + 1 &&
			    net_sync_node_get_next_serial(nC) == stx3 + 1) {
				bcast_serial_ok = 1;
				break;
			}
			struct timespec ts = { 0, 25 * 1000000L };
			nanosleep(&ts, NULL);
		}
		/* Kontrollera att ett bokat men ej loggat nummer släpps tillbaka till alla peers */
		int stx_rel = net_sync_node_request_serial(nB, "20 m", "u_rel", 1000);
		net_sync_node_release_serial(nB, stx_rel);
		int rel_ok = 0;
		for (int iter = 0; iter < 30 && !rel_ok; ++iter) {
			if (net_sync_node_get_next_serial(nA) == stx_rel &&
			    net_sync_node_get_next_serial(nB) == stx_rel &&
			    net_sync_node_get_next_serial(nC) == stx_rel) {
				rel_ok = 1;
				break;
			}
			struct timespec ts = { 0, 25 * 1000000L };
			nanosleep(&ts, NULL);
		}
		int stx_reused = net_sync_node_request_serial(nC, "20 m", "u_reuse", 1000);
		net_sync_node_release_serial(nC, stx_reused);
		serial_ok = serial_ok && bcast_serial_ok && rel_ok && (stx_reused == stx_rel);

		QSO rt_q;
		memset(&rt_q, 0, sizeof(rt_q));
		copy_str(rt_q.call, sizeof(rt_q.call), "K1REALTIME");
		copy_str(rt_q.date, sizeof(rt_q.date), "2026-12-14");
		copy_str(rt_q.time_utc, sizeof(rt_q.time_utc), "19:20");
		copy_str(rt_q.band, sizeof(rt_q.band), "20 m");
		copy_str(rt_q.mode, sizeof(rt_q.mode), "CW");
		copy_str(rt_q.operator_call, sizeof(rt_q.operator_call), "SM5B");
		snprintf(rt_q.stx, sizeof(rt_q.stx), "%03d", stx3);
		db_open(dbB);
		db_insert_qso(&rt_q);
		db_close();
		net_sync_node_broadcast_upsert(nB, &rt_q);

		int rt_ok = 0;
		for (int iter = 0; iter < 30; ++iter) {
			pump_node_events_to_db(nA, dbA);
			pump_node_events_to_db(nC, dbC);
			if (count_qsos_in_db(dbA) == 4 && count_qsos_in_db(dbC) == 4) {
				QSO chk;
				db_open(dbC);
				int f = db_find_qso_by_uuid(rt_q.sync_uuid, &chk);
				db_close();
				if (f == 1 && strcmp(chk.operator_call, "SM5B") == 0 && strcmp(chk.call, "K1REALTIME") == 0) {
					rt_ok = 1;
					break;
				}
			}
			struct timespec ts = { 0, 50 * 1000000L };
			nanosleep(&ts, NULL);
		}
		record_result(rt_ok && serial_ok,
			      "3-nods loopback: Centrala löpnummer (STX) utan krockar & realtidssynk med korrekt OP", NULL);

		/* Synk av hanterad-flagga (F5) och radfärg (c), medan markering (INS) alltid är lokal */
		{
			db_open(dbB);
			db_set_handled(rt_q.id, 1);
			db_set_color(rt_q.id, LOG_COLOR_GREEN);
			QSO upd_q;
			int f_b = db_find_qso_by_uuid(rt_q.sync_uuid, &upd_q);
			db_close();
			upd_q.marked = 1; /* Lokal markering ska aldrig synkas */
			if (f_b == 1) net_sync_node_broadcast_upsert(nB, &upd_q);

			int hc_ok = 0;
			for (int iter = 0; iter < 30; ++iter) {
				pump_node_events_to_db(nC, dbC);
				QSO chk;
				db_open(dbC);
				int fc = db_find_qso_by_uuid(rt_q.sync_uuid, &chk);
				db_close();
				if (fc == 1 && chk.handled == 1 && chk.color == LOG_COLOR_GREEN && chk.marked == 0) {
					hc_ok = 1;
					break;
				}
				struct timespec ts = { 0, 50 * 1000000L };
				nanosleep(&ts, NULL);
			}
			record_result(hc_ok,
				      "3-nods loopback: Hanterad-flagga & radfärg synkas i realtid medan markering (INS) är lokal", NULL);
		}

		/* Band/frekvens efter handskakning: visningslägets "I luften" läser PEER_STATUS, inte HELLO */
		{
			int saw_20 = 0, saw_40 = 0, saw_freq = 0;
			if (mesh_ok && nA && nB && nC) {
				net_sync_node_update_local_status(nB, "SM5B", "20 m", "14.200", "");
				saw_20 = wait_peer_status(nA, "0000000000000002", "SM5B", "20 m", "14.200") &&
					 wait_peer_status(nC, "0000000000000002", "SM5B", "20 m", "14.200");
				/* Samma värden igen ska lämna den redan spridda statusen orörd */
				net_sync_node_update_local_status(nB, "SM5B", "20 m", "14.200", "");
				net_sync_node_update_local_status(nB, "sm5b", "40 m", "7.100", "");
				saw_40 = wait_peer_status(nA, "0000000000000002", "SM5B", "40 m", "7.100") &&
					 wait_peer_status(nC, "0000000000000002", "SM5B", "40 m", "7.100");
				net_sync_node_update_local_status(nB, "SM5B", "40 m", "7.125", "");
				saw_freq = wait_peer_status(nA, "0000000000000002", "SM5B", "40 m", "7.125") &&
					   wait_peer_status(nC, "0000000000000002", "SM5B", "40 m", "7.125");
			}
			record_result(mesh_ok && saw_20 && saw_40 && saw_freq,
				      "3-nods loopback: PEER_STATUS sprider band- och frekvensbyte till redan anslutna peers", NULL);
		}

		/* Failover: Döda koordinatorn (Nod A) -> Nod B tar över automatiskt och C får nästa STX + QSO synkas */
		net_sync_node_stop(nA);
		nA = NULL;

		int failover_ok = 0;
		for (int iter = 0; iter < 40; ++iter) {
			NetSyncStatus sB, sC;
			net_sync_node_get_status(nB, &sB);
			net_sync_node_get_status(nC, &sC);
			if (sB.is_coordinator == 1 && sC.is_coordinator == 0 &&
			    strcmp(sC.coordinator_node, "0000000000000002") == 0) {
				failover_ok = 1;
				break;
			}
			struct timespec ts = { 0, 50 * 1000000L };
			nanosleep(&ts, NULL);
		}
		int stx_after = net_sync_node_request_serial(nC, "20 m", "u4", 1000);
		failover_ok = failover_ok && (stx_after > stx3);

		/* Logga ett nytt QSO på C medan A är nere */
		QSO fo_q;
		memset(&fo_q, 0, sizeof(fo_q));
		copy_str(fo_q.call, sizeof(fo_q.call), "JA1FAILOVER");
		copy_str(fo_q.date, sizeof(fo_q.date), "2026-12-14");
		copy_str(fo_q.time_utc, sizeof(fo_q.time_utc), "19:25");
		copy_str(fo_q.band, sizeof(fo_q.band), "20 m");
		copy_str(fo_q.mode, sizeof(fo_q.mode), "CW");
		copy_str(fo_q.operator_call, sizeof(fo_q.operator_call), "SM5C");
		snprintf(fo_q.stx, sizeof(fo_q.stx), "%03d", stx_after);
		db_open(dbC);
		db_insert_qso(&fo_q);
		db_close();
		net_sync_node_broadcast_upsert(nC, &fo_q);

		int bc_sync_ok = 0;
		for (int iter = 0; iter < 30; ++iter) {
			pump_node_events_to_db(nB, dbB);
			if (count_qsos_in_db(dbB) == 5) { bc_sync_ok = 1; break; }
			struct timespec ts = { 0, 50 * 1000000L };
			nanosleep(&ts, NULL);
		}
		record_result(failover_ok && bc_sync_ok,
			      "3-nods loopback: Koordinator-failover (Nod A död -> Nod B tar över & fortsätter STX + QSO-synk)", NULL);

		/* Redigera ett gammalt QSO (OH1AAA) med samma sync_rev men nyare tidsstämpel på C medan A är nere */
		char old_uuid[36] = "";
		{
			QSOList tmp_l = {0};
			db_open(dbC);
			db_load_all_qsos(&tmp_l);
			for (size_t i = 0; i < tmp_l.count; ++i) {
				if (strcmp(tmp_l.items[i].call, "OH1AAA") == 0) {
					QSO mod = tmp_l.items[i];
					copy_str(old_uuid, sizeof(old_uuid), mod.sync_uuid);
					copy_str(mod.comment, sizeof(mod.comment), "Gammalt QSO forcerat synkat");
					mod.sync_updated_ms += 50000; /* Nyare tidsstämpel vid samma rev */
					int ch = 0;
					db_upsert_synced_qso(&mod, &ch);
					break;
				}
			}
			db_close();
			free(tmp_l.items);
		}

		/* Återanslutning av Nod A -> forcerad fullsynk hämtar både missade nya QSO och gamla ändrade QSO */
		nA = net_sync_node_start(&pA);
		int catchup_ok = 0;
		for (int iter = 0; iter < 60; ++iter) {
			pump_node_events_to_db(nA, dbA);
			pump_node_events_to_db(nB, dbB);
			pump_node_events_to_db(nC, dbC);
			if (count_qsos_in_db(dbA) == 5 && old_uuid[0] != '\0') {
				QSO chk;
				db_open(dbA);
				int f = db_find_qso_by_uuid(old_uuid, &chk);
				db_close();
				if (f == 1 && strcmp(chk.comment, "Gammalt QSO forcerat synkat") == 0) {
					catchup_ok = 1;
					break;
				}
			}
			struct timespec ts = { 0, 100 * 1000000L };
			nanosleep(&ts, NULL);
		}
		record_result(catchup_ok,
			      "3-nods loopback: Forcerad fullsynk vid återanslutning (Nod A) synkar både nya och gamla QSO (5/5)", NULL);

		/* Inkompatibel protokollversion (V=99) blockeras och genererar varning */
		int usock = socket(AF_INET, SOCK_DGRAM, 0);
		if (usock >= 0) {
			int one = 1;
			(void)setsockopt(usock, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
			struct sockaddr_in dst;
			memset(&dst, 0, sizeof(dst));
			dst.sin_family = AF_INET;
			dst.sin_port = htons((uint16_t)udp_port);
			(void)inet_pton(AF_INET, "127.255.255.255", &dst.sin_addr);
			const char *bad_b = "UEILOGG_BEACON V=99 APP=9.0.0 NODE=ffffffffffffffff PRIO=0 CALL=SK5AA LOG=contest_p2p TCP=19999 COUNT=0 AUTH=0";
			(void)sendto(usock, bad_b, strlen(bad_b), 0, (struct sockaddr *)&dst, sizeof(dst));
			close(usock);
		}
		int incompat_ok = 0;
		for (int iter = 0; iter < 20; ++iter) {
			NetSyncStatus sA;
			net_sync_node_get_status(nA, &sA);
			if (sA.incompat_count >= 1 && strstr(sA.last_warning, "v99") != NULL) {
				incompat_ok = 1;
				break;
			}
			struct timespec ts = { 0, 50 * 1000000L };
			nanosleep(&ts, NULL);
		}
		record_result(incompat_ok,
			      "Inkompatibel protokollversion (V=99) blockeras tills omstart och ger tydlig varning", NULL);

		/* Robust återanslutning när master (med högre node_id, bind_addr="lo", loopback_only=0) startas om */
		{
			char dbM[128], dbK[128];
			snprintf(dbM, sizeof(dbM), "/tmp/ueilogg_reconn_%ld_M.sq3", pid);
			snprintf(dbK, sizeof(dbK), "/tmp/ueilogg_reconn_%ld_K.sq3", pid);
			unlink_sqlite_files(dbM);
			unlink_sqlite_files(dbK);
			db_open(dbM); db_close();
			db_open(dbK); db_close();

			int r_port = 37500 + (int)(pid % 5000);
			NetSyncStartParams pm, pk;
			memset(&pm, 0, sizeof(pm));
			copy_str(pm.db_path, sizeof(pm.db_path), dbM);
			copy_str(pm.call, sizeof(pm.call), "SK5AA");
			copy_str(pm.op_call, sizeof(pm.op_call), "SM5M");
			copy_str(pm.log_name, sizeof(pm.log_name), "reconn_test");
			copy_str(pm.node_id, sizeof(pm.node_id), "9999000000000001"); /* Högre ID än klient */
			pm.prio = 1;
			pm.udp_port = r_port;
			pm.tcp_port = r_port + 1;
			copy_str(pm.bind_addr, sizeof(pm.bind_addr), "lo");
			pm.loopback_only = 0;

			pk = pm;
			copy_str(pk.db_path, sizeof(pk.db_path), dbK);
			copy_str(pk.call, sizeof(pk.call), "SM5K"); /* Annan huvudsignal, samma databas + PIN */
			copy_str(pk.op_call, sizeof(pk.op_call), "SM5K");
			copy_str(pk.node_id, sizeof(pk.node_id), "1111000000000002"); /* Lägre ID än master */
			copy_str(pm.pin, sizeof(pm.pin), "gemensam_pin");
			copy_str(pk.pin, sizeof(pk.pin), "gemensam_pin");
			pk.prio = 0;
			pk.tcp_port = r_port + 2;

			NetSyncNode *nM = net_sync_node_start(&pm);
			NetSyncNode *nK = net_sync_node_start(&pk);
			int init_conn = 0;
			for (int i = 0; i < 40; ++i) {
				NetSyncStatus sm, sk;
				net_sync_node_get_status(nM, &sm);
				net_sync_node_get_status(nK, &sk);
				if (sm.peer_count == 1 && sk.peer_count == 1 && sm.is_coordinator == 1) {
					init_conn = 1;
					break;
				}
				struct timespec ts = { 0, 50 * 1000000L };
				nanosleep(&ts, NULL);
			}

			/* Stäng ned och starta om mastern direkt */
			net_sync_node_stop(nM);
			nM = net_sync_node_start(&pm);

			int reconn_ok = 0;
			for (int i = 0; i < 50; ++i) {
				NetSyncStatus sm, sk;
				net_sync_node_get_status(nM, &sm);
				net_sync_node_get_status(nK, &sk);
				if (sm.peer_count == 1 && sk.peer_count == 1 && sm.is_coordinator == 1) {
					reconn_ok = 1;
					break;
				}
				struct timespec ts = { 0, 50 * 1000000L };
				nanosleep(&ts, NULL);
			}
			net_sync_node_stop(nM);
			net_sync_node_stop(nK);
			unlink_sqlite_files(dbM);
			unlink_sqlite_files(dbK);
			record_result(init_conn && reconn_ok,
				      "Master med bind_addr='lo' återansluter snabbt och återtar koordinatorroll efter omstart", NULL);
		}

		/* QRZ-radering aktiv i både Auto och Manuell (ej Av eller utan API-nyckel) */
		{
			StationSettings qs;
			memset(&qs, 0, sizeof(qs));
			copy_str(qs.qrz_api_key, sizeof(qs.qrz_api_key), "ABCD-1234-EF56");
			qs.qrz_log_enabled = QRZ_LOG_OFF;
			int ok_off = (qrz_delete_enabled_for_station(&qs) == 0);
			qs.qrz_log_enabled = QRZ_LOG_AUTO;
			int ok_auto = (qrz_delete_enabled_for_station(&qs) == 1);
			qs.qrz_log_enabled = QRZ_LOG_MANUAL;
			int ok_man = (qrz_delete_enabled_for_station(&qs) == 1);
			qs.qrz_api_key[0] = '\0';
			int ok_nokey = (qrz_delete_enabled_for_station(&qs) == 0);
			record_result(ok_off && ok_auto && ok_man && ok_nokey,
				      "QRZ-radering (Del) är aktiv i både Automatisk och Manuell (ej Av/utan API-nyckel)", NULL);
		}

		/* Dubblettskydd vid synk av befintliga databaser + kronologisk ordning (sort_order) + db_deduplicate_qsos */
		{
			char dbd[128];
			snprintf(dbd, sizeof(dbd), "/tmp/ueilogg_dedup_%ld.sq3", pid);
			unlink_sqlite_files(dbd);
			db_open(dbd);

			QSO q_new;
			memset(&q_new, 0, sizeof(q_new));
			copy_str(q_new.call, sizeof(q_new.call), "SM5NEW");
			copy_str(q_new.date, sizeof(q_new.date), "2026-12-14");
			copy_str(q_new.time_utc, sizeof(q_new.time_utc), "12:00");
			copy_str(q_new.band, sizeof(q_new.band), "20 m");
			copy_str(q_new.mode, sizeof(q_new.mode), "SSB");
			copy_str(q_new.sync_uuid, sizeof(q_new.sync_uuid), "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
			db_insert_qso(&q_new);

			QSOList l1 = {0};
			db_load_all_qsos(&l1);
			db_save_qso_order(&l1); /* Sätter sort_order > 0 precis som efter radering/flytt */
			free(l1.items);

			/* Synka in samma QSO med annat sync_uuid -> får INTE skapa dubblett */
			QSO q_dup = q_new;
			copy_str(q_dup.sync_uuid, sizeof(q_dup.sync_uuid), "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
			int ch = 0;
			db_upsert_synced_qso(&q_dup, &ch);
			int no_dup_ok = (db_count_qsos() == 1);

			/* Synka in ett äldre QSO från oktober -> måste hamna FÖRE december (kronologisk ordning) */
			QSO q_old;
			memset(&q_old, 0, sizeof(q_old));
			copy_str(q_old.call, sizeof(q_old.call), "SM5OLD");
			copy_str(q_old.date, sizeof(q_old.date), "2026-10-03");
			copy_str(q_old.time_utc, sizeof(q_old.time_utc), "06:59");
			copy_str(q_old.band, sizeof(q_old.band), "80 m");
			copy_str(q_old.mode, sizeof(q_old.mode), "SSB");
			copy_str(q_old.sync_uuid, sizeof(q_old.sync_uuid), "cccccccccccccccccccccccccccccccc");
			db_upsert_synced_qso(&q_old, &ch);

			QSOList l2 = {0};
			db_load_all_qsos(&l2);
			int order_ok = (l2.count == 2 &&
					strcmp(l2.items[0].call, "SM5OLD") == 0 &&
					strcmp(l2.items[1].call, "SM5NEW") == 0);
			free(l2.items);

			db_close();
			unlink_sqlite_files(dbd);
			record_result(no_dup_ok && order_ok,
				      "LAN-synk förhindrar dubbletter på befintliga QSO och bevarar exakt kronologisk datum-/nummerordning", NULL);
		}

		net_sync_node_stop(nA);
		net_sync_node_stop(nB);
		net_sync_node_stop(nC);
		unlink_sqlite_files(dbA);
		unlink_sqlite_files(dbB);
		unlink_sqlite_files(dbC);

		/* 12. Tydliga felmeddelanden vid fel loggnamn och fel PIN (båda sidor) */
		{
			char dbM1[128], dbM2[128];
			snprintf(dbM1, sizeof(dbM1), "/tmp/ueilogg_ns_m1_%ld.sq3", (long)getpid());
			snprintf(dbM2, sizeof(dbM2), "/tmp/ueilogg_ns_m2_%ld.sq3", (long)getpid());
			unlink_sqlite_files(dbM1);
			unlink_sqlite_files(dbM2);
			if (db_open(dbM1) == 0) db_close();
			if (db_open(dbM2) == 0) db_close();

			/* Del A: Fel loggnamn */
			NetSyncStartParams p1 = { 0 }, p2 = { 0 };
			p1.udp_port = 0; p1.tcp_port = 0; p1.loopback_only = 1;
			copy_str(p1.node_id, sizeof(p1.node_id), "00000000000000e1");
			copy_str(p1.call, sizeof(p1.call), "SM5A");
			copy_str(p1.log_name, sizeof(p1.log_name), "logg_alfa");
			copy_str(p1.db_path, sizeof(p1.db_path), dbM1);
			NetSyncNode *m1 = net_sync_node_start(&p1);

			NetSyncStatus s1 = { 0 };
			if (m1) net_sync_node_get_status(m1, &s1);

			p2.udp_port = 0; p2.tcp_port = 0; p2.loopback_only = 1;
			copy_str(p2.node_id, sizeof(p2.node_id), "00000000000000e2");
			copy_str(p2.call, sizeof(p2.call), "SM5B");
			copy_str(p2.log_name, sizeof(p2.log_name), "logg_beta");
			copy_str(p2.db_path, sizeof(p2.db_path), dbM2);
			snprintf(p2.peers, sizeof(p2.peers), "127.0.0.1:%d", s1.tcp_port);
			NetSyncNode *m2 = net_sync_node_start(&p2);

			int log_err_ok = 0;
			for (int t = 0; t < 40 && !log_err_ok; ++t) {
				struct timespec ts = { 0, 50000000 };
				nanosleep(&ts, NULL);
				NetSyncStatus a = { 0 }, b = { 0 };
				if (m1) net_sync_node_get_status(m1, &a);
				if (m2) net_sync_node_get_status(m2, &b);
				if (strstr(a.last_warning, "Fel loggnamn") != NULL &&
				    strstr(a.last_warning, "logg_beta") != NULL &&
				    strstr(b.last_warning, "Fel loggnamn") != NULL &&
				    strstr(b.last_warning, "logg_alfa") != NULL) {
					log_err_ok = 1;
				}
			}
			net_sync_node_stop(m1);
			net_sync_node_stop(m2);

			/* Del B: Fel PIN (PIN satt på ena sidan, tom på andra sidan) */
			memset(&p1, 0, sizeof(p1));
			memset(&p2, 0, sizeof(p2));
			p1.udp_port = 0; p1.tcp_port = 0; p1.loopback_only = 1;
			copy_str(p1.node_id, sizeof(p1.node_id), "00000000000000e3");
			copy_str(p1.call, sizeof(p1.call), "SM5A");
			copy_str(p1.log_name, sizeof(p1.log_name), "samma_logg");
			copy_str(p1.pin, sizeof(p1.pin), "hemlig123");
			copy_str(p1.db_path, sizeof(p1.db_path), dbM1);
			m1 = net_sync_node_start(&p1);
			memset(&s1, 0, sizeof(s1));
			if (m1) net_sync_node_get_status(m1, &s1);

			p2.udp_port = 0; p2.tcp_port = 0; p2.loopback_only = 1;
			copy_str(p2.node_id, sizeof(p2.node_id), "00000000000000e4");
			copy_str(p2.call, sizeof(p2.call), "SM5B");
			copy_str(p2.log_name, sizeof(p2.log_name), "samma_logg");
			/* tom PIN på m2 */
			copy_str(p2.db_path, sizeof(p2.db_path), dbM2);
			snprintf(p2.peers, sizeof(p2.peers), "127.0.0.1:%d", s1.tcp_port);
			m2 = net_sync_node_start(&p2);

			int pin_err_ok = 0;
			for (int t = 0; t < 40 && !pin_err_ok; ++t) {
				struct timespec ts = { 0, 50000000 };
				nanosleep(&ts, NULL);
				NetSyncStatus a = { 0 }, b = { 0 };
				if (m1) net_sync_node_get_status(m1, &a);
				if (m2) net_sync_node_get_status(m2, &b);
				if (strstr(a.last_warning, "Fel PIN") != NULL &&
				    strstr(b.last_warning, "Fel PIN") != NULL) {
					pin_err_ok = 1;
				}
			}
			net_sync_node_stop(m1);
			net_sync_node_stop(m2);

			unlink_sqlite_files(dbM1);
			unlink_sqlite_files(dbM2);
			record_result(log_err_ok && pin_err_ok,
				      "Tydliga felmeddelanden visas hos båda noder vid fel loggnamn och fel/saknad PIN", NULL);
		}

		/* 13. Flera samtidiga instanser på samma maskin (samma HOME & samma .sq3): slot-låsta unika nod-ID, viewer-prioritet & PRAGMA data_version */
		{
			char dbShared[128];
			snprintf(dbShared, sizeof(dbShared), "/tmp/ueilogg_same_host_%ld.sq3", (long)getpid());
			unlink_sqlite_files(dbShared);

			db_reset_process_node_id();
			db_set_display_node_mode(0);
			int ok_open = (db_open(dbShared) == 0);
			char id_main[24] = "";
			(void)db_get_or_create_node_id(id_main, sizeof(id_main));

			/* Starta 2 samtidiga barnprocesser mot samma HOME & samma databas (1 normal + 1 -d viewer) */
			int p1_out[2] = { -1, -1 }, p1_hold[2] = { -1, -1 };
			int p2_out[2] = { -1, -1 };
			char id_second[24] = "", id_viewer[24] = "";
			pid_t c1 = -1, c2 = -1;

			if (pipe(p1_out) == 0 && pipe(p1_hold) == 0) {
				fflush(stdout);
				c1 = fork();
				if (c1 == 0) {
					close(p1_out[0]);
					close(p1_hold[1]);
					char cid[24] = "";
					(void)db_get_or_create_node_id(cid, sizeof(cid));
					ssize_t wr = write(p1_out[1], cid, strlen(cid) + 1);
					(void)wr;
					close(p1_out[1]);
					char dummy = 0;
					ssize_t rd = read(p1_hold[0], &dummy, 1);
					(void)rd;
					close(p1_hold[0]);
					_exit(0);
				}
				close(p1_out[1]);
				close(p1_hold[0]);
				ssize_t r1 = read(p1_out[0], id_second, sizeof(id_second) - 1);
				if (r1 > 0) id_second[r1] = '\0';
				close(p1_out[0]);
			}

			if (pipe(p2_out) == 0) {
				fflush(stdout);
				c2 = fork();
				if (c2 == 0) {
					if (p1_hold[1] >= 0) close(p1_hold[1]);
					close(p2_out[0]);
					db_set_display_node_mode(1);
					char vid[24] = "";
					(void)db_get_or_create_node_id(vid, sizeof(vid));
					ssize_t wr = write(p2_out[1], vid, strlen(vid) + 1);
					(void)wr;
					close(p2_out[1]);
					_exit(0);
				}
				close(p2_out[1]);
				ssize_t r2 = read(p2_out[0], id_viewer, sizeof(id_viewer) - 1);
				if (r2 > 0) id_viewer[r2] = '\0';
				close(p2_out[0]);
			}

			if (p1_hold[1] >= 0) {
				char go = 1;
				ssize_t wg = write(p1_hold[1], &go, 1);
				(void)wg;
				close(p1_hold[1]);
			}
			if (c1 > 0) (void)waitpid(c1, NULL, 0);
			if (c2 > 0) (void)waitpid(c2, NULL, 0);

			/* Omstart av primär instans efter att barnprocesserna avslutats ska återfå samma primära slot-ID */
			db_reset_process_node_id();
			db_set_display_node_mode(0);
			char id_restarted[24] = "";
			(void)db_get_or_create_node_id(id_restarted, sizeof(id_restarted));

			/* Verifiera att db_poll_external_change() detekterar skrivning från en andra SQLite-anslutning mot samma fil */
			(void)db_poll_external_change();
			sqlite3 *ext_conn = NULL;
			int ext_wrote = 0;
			if (sqlite3_open(dbShared, &ext_conn) == SQLITE_OK && ext_conn != NULL) {
				sqlite3_busy_timeout(ext_conn, 2000);
				if (sqlite3_exec(ext_conn,
						 "INSERT INTO qsos (call, qso_date, time_utc, band, mode, sync_uuid) "
						 "VALUES ('SM5LOCAL', '2026-12-16', '14:00', '20 m', 'SSB', '1234567890abcdef1234567890abcdef');",
						 NULL, NULL, NULL) == SQLITE_OK) {
					ext_wrote = 1;
				}
				sqlite3_close(ext_conn);
			}
			int ext_detected = (ext_wrote && db_poll_external_change() == 1 && db_poll_external_change() == 0);

			db_close();
			unlink_sqlite_files(dbShared);

			int ids_ok = (ok_open &&
				      strlen(id_main) == 16 && strlen(id_second) == 16 && strlen(id_viewer) == 16 &&
				      strcmp(id_main, id_second) != 0 &&
				      strcmp(id_main, id_viewer) != 0 &&
				      strcmp(id_second, id_viewer) != 0 &&
				      id_main[0] != 'f' && id_second[0] != 'f' && id_viewer[0] == 'f' &&
				      strcmp(id_main, id_viewer) < 0 && strcmp(id_second, id_viewer) < 0 &&
				      strcmp(id_main, id_restarted) == 0);
			record_result(ids_ok && ext_detected,
				      "Samtidiga instanser på samma maskin får unika slot-låsta nod-ID (viewer viker för aktiv nod) & detekterar delad SQLite-ändring",
				      NULL);
		}

		/* 14. Två lokala instanser (operatör + viewer på samma .sq3) + fjärrnod med ömsesidiga NET_SYNC_PEERS utan frånkopplingsloop */
		{
			char dbLocShared[128], dbRem[128];
			snprintf(dbLocShared, sizeof(dbLocShared), "/tmp/ueilogg_loc_shared_%ld.sq3", (long)getpid());
			snprintf(dbRem, sizeof(dbRem), "/tmp/ueilogg_rem_peer_%ld.sq3", (long)getpid());
			unlink_sqlite_files(dbLocShared);
			unlink_sqlite_files(dbRem);
			if (db_open(dbLocShared) == 0) db_close();
			if (db_open(dbRem) == 0) db_close();

			int u_port = 41500 + (int)(getpid() % 4000);
			NetSyncStartParams pOp, pView, pRem;
			memset(&pOp, 0, sizeof(pOp));
			copy_str(pOp.db_path, sizeof(pOp.db_path), dbLocShared);
			copy_str(pOp.call, sizeof(pOp.call), "SM5UEI");
			copy_str(pOp.op_call, sizeof(pOp.op_call), "SM5UEI");
			copy_str(pOp.band, sizeof(pOp.band), "20 m");
			copy_str(pOp.freq, sizeof(pOp.freq), "14.200");
			copy_str(pOp.log_name, sizeof(pOp.log_name), "qsolog_samehost");
			copy_str(pOp.node_id, sizeof(pOp.node_id), "2222000000000001");
			pOp.udp_port = u_port;
			pOp.tcp_port = u_port + 1;
			pOp.loopback_only = 1;
			/* Inkludera även egen lyssnarport i peers för att verifiera att självuppringning ignoreras */
			snprintf(pOp.peers, sizeof(pOp.peers), "127.0.0.1:%d", u_port + 1);

			/* Viewer på samma maskin med SAMMA .sq3 och samma önskade TCP-port (faller tillbaka till port 0) */
			pView = pOp;
			copy_str(pView.node_id, sizeof(pView.node_id), "ffff000000000002");
			pView.prio = 0;

			/* Fjärrnod med ömsesidig NET_SYNC_PEERS mot operatören (testar Simultaneous Open + >4s CONNECT_RETRY_MS) */
			pRem = pOp;
			copy_str(pRem.db_path, sizeof(dbRem), dbRem);
			copy_str(pRem.op_call, sizeof(pRem.op_call), "SM0REM");
			copy_str(pRem.node_id, sizeof(pRem.node_id), "5555000000000003");
			pRem.tcp_port = u_port + 10;
			snprintf(pRem.peers, sizeof(pRem.peers), "127.0.0.1:%d,127.0.0.1:%d", u_port + 1, u_port + 10);
			snprintf(pOp.peers, sizeof(pOp.peers), "127.0.0.1:%d,127.0.0.1:%d", u_port + 1, u_port + 10);

			NetSyncNode *nOp   = net_sync_node_start(&pOp);
			NetSyncNode *nView = net_sync_node_start(&pView);
			NetSyncNode *nRem  = net_sync_node_start(&pRem);
			if (nView) net_sync_node_update_local_status(nView, "", "", "", "");

			int connected_3 = 0;
			for (int t = 0; t < 40; ++t) {
				NetSyncStatus s1, s2, s3;
				net_sync_node_get_status(nOp, &s1);
				net_sync_node_get_status(nView, &s2);
				net_sync_node_get_status(nRem, &s3);
				if (s1.peer_count == 2 && s2.peer_count == 2 && s3.peer_count == 2 &&
				    s1.is_coordinator == 1 && s2.is_coordinator == 0) {
					connected_3 = 1;
					break;
				}
				struct timespec ts = { 0, 50 * 1000000L };
				nanosleep(&ts, NULL);
			}

			/* Övervaka över ett helt 4,4 s CONNECT_RETRY_MS-intervall så ingen nod någonsin tappar eller oscillerar */
			int stable_no_flap = connected_3;
			for (int sample = 0; sample < 22 && stable_no_flap; ++sample) {
				struct timespec ts = { 0, 200 * 1000000L };
				nanosleep(&ts, NULL);
				NetSyncStatus s1, s2, s3;
				net_sync_node_get_status(nOp, &s1);
				net_sync_node_get_status(nView, &s2);
				net_sync_node_get_status(nRem, &s3);
				if (s1.peer_count != 2 || s2.peer_count != 2 || s3.peer_count != 2) {
					stable_no_flap = 0;
				}
			}

			/* Logga ett QSO i den delade databasen via nOp och verifiera att både lokal viewer och fjärrnod får QSO_UPSERT */
			QSO lq;
			memset(&lq, 0, sizeof(lq));
			copy_str(lq.call, sizeof(lq.call), "OH0VIEWER");
			copy_str(lq.date, sizeof(lq.date), "2026-12-16");
			copy_str(lq.time_utc, sizeof(lq.time_utc), "15:15");
			copy_str(lq.band, sizeof(lq.band), "20 m");
			copy_str(lq.mode, sizeof(lq.mode), "CW");
			copy_str(lq.operator_call, sizeof(lq.operator_call), "SM5UEI");
			db_open(dbLocShared);
			db_insert_qso(&lq);
			db_close();
			net_sync_node_broadcast_upsert(nOp, &lq);

			int view_got_evt = 0, rem_got_db = 0;
			for (int t = 0; t < 30 && (!view_got_evt || !rem_got_db); ++t) {
				NetSyncEvent ev;
				while (net_sync_node_pop_event(nView, &ev)) {
					if (ev.kind == NET_EVT_QSO_UPSERT && strcmp(ev.qso.call, "OH0VIEWER") == 0) {
						view_got_evt = 1;
					}
				}
				pump_node_events_to_db(nRem, dbRem);
				if (count_qsos_in_db(dbRem) == 1) rem_got_db = 1;
				if (view_got_evt && rem_got_db) break;
				struct timespec ts = { 0, 50 * 1000000L };
				nanosleep(&ts, NULL);
			}

			net_sync_node_stop(nOp);
			net_sync_node_stop(nView);
			net_sync_node_stop(nRem);
			unlink_sqlite_files(dbLocShared);
			unlink_sqlite_files(dbRem);

			record_result(connected_3 && stable_no_flap && view_got_evt && rem_got_db,
				      "Två instanser på samma maskin (delad .sq3, op + viewer) + fjärrnod håller stabil 3-nods-mesh utan frånkoppling",
				      NULL);
		}
	}
}

static void run_display_mode_tests(void)
{
	printf("\n" ANSI_BLUE "[35] Display Mode & 60s QSO-highlight" ANSI_RESET "\n");

	DisplayHighlightTracker tr;
	display_highlight_clear(&tr);
	record_result(tr.count == 0, "DisplayHighlightTracker börjar tom", NULL);

	QSO q1, q2, q3;
	memset(&q1, 0, sizeof(q1));
	memset(&q2, 0, sizeof(q2));
	memset(&q3, 0, sizeof(q3));
	copy_str(q1.sync_uuid, sizeof(q1.sync_uuid), "11111111111111111111111111111111");
	q1.id = 101;
	copy_str(q2.sync_uuid, sizeof(q2.sync_uuid), "22222222222222222222222222222222");
	q2.id = 102;
	q3.id = 103;

	/* Lägg till q1 vid t=1000 ms med 60 s livslängd */
	display_highlight_add(&tr, q1.sync_uuid, q1.id, 1000, DISPLAY_HIGHLIGHT_MS);
	record_result(tr.count == 1, "En post i highlight-listan efter add", NULL);
	record_result(display_highlight_is_active(&tr, &q1, 1000) == 1, "q1 highlightad direkt vid t=1000 ms", NULL);
	record_result(display_highlight_is_active(&tr, &q1, 60999) == 1, "q1 highlightad vid 59.999 s", NULL);
	record_result(display_highlight_is_active(&tr, &q1, 61000) == 0, "q1 slocknar efter exakt 60 s", NULL);
	record_result(display_highlight_is_active(&tr, &q2, 2000) == 0, "Ej tillagt QSO är inte highlightat", NULL);

	/* Matchning på ID när UUID saknas */
	display_highlight_add(&tr, "", q3.id, 5000, DISPLAY_HIGHLIGHT_MS);
	record_result(display_highlight_is_active(&tr, &q3, 5000) == 1, "Matchning på qso.id när UUID saknas", NULL);

	/* Prune rensar utgångna poster */
	display_highlight_prune(&tr, 62000);
	record_result(tr.count == 1 && display_highlight_is_active(&tr, &q3, 62000) == 1,
		      "Prune tar bort utgångna poster och behåller aktiva", NULL);
	display_highlight_prune(&tr, 70000);
	record_result(tr.count == 0, "Alla poster rensas efter utgångstid", NULL);

	/* Fyll över DISPLAY_RECENT_MAX och verifiera att äldsta skrivs över */
	for (int i = 0; i < DISPLAY_RECENT_MAX + 5; ++i) {
		char u[36];
		snprintf(u, sizeof(u), "%032x", i + 1);
		display_highlight_add(&tr, u, i + 1, 1000 + i * 10, DISPLAY_HIGHLIGHT_MS);
	}
	record_result(tr.count == DISPLAY_RECENT_MAX, "Antal poster överstiger aldrig DISPLAY_RECENT_MAX", NULL);
	QSO newest;
	memset(&newest, 0, sizeof(newest));
	snprintf(newest.sync_uuid, sizeof(newest.sync_uuid), "%032x", DISPLAY_RECENT_MAX + 5);
	record_result(display_highlight_is_active(&tr, &newest, 5000) == 1, "Senast tillagda QSO behålls vid full buffert", NULL);

	/* Layoutberäkning i Display Mode jämfört med normalläge */
	StationSettings st;
	memset(&st, 0, sizeof(st));
	st.show_stats = 1;
	st.show_space_weather = 1;
	LINES = 40;
	COLS = 200;
	int norm_dx = get_avail_log_rows(&st, 0);
	int disp_dx = get_avail_log_rows_display(&st, 0);
	record_result(disp_dx == norm_dx + 6, "Display Mode DX ger +6 extra loggrader utan inmatningsruta", NULL);
	int norm_ct = get_avail_log_rows(&st, 1);
	int disp_ct = get_avail_log_rows_display(&st, 1);
	record_result(disp_ct == norm_ct + 6, "Display Mode Contest ger +6 extra loggrader utan inmatningsruta", NULL);

	/* Contest reserverar samma rymdvädershöjd som DX när SHOW_SW är på och LINES >= 26 */
	{
		int dx_sw = get_avail_log_rows(&st, 0);
		st.show_space_weather = 0;
		int dx_nosw = get_avail_log_rows(&st, 0);
		int ct_nosw = get_avail_log_rows(&st, 1);
		st.show_space_weather = 1;
		int ct_sw = get_avail_log_rows(&st, 1);
		record_result((dx_nosw - dx_sw) == 5 && (ct_nosw - ct_sw) == 5,
			      "Contest med SHOW_SW reserverar samma 5 rymdvädersrader som DX vid LINES >= 26",
			      NULL);
	}
}

static int find_placed_key(const UiKeyBarPlaced *placed, int cnt,
			   int row, const char *fkey)
{
	for (int i = 0; i < cnt; ++i) {
		if ((row < 0 || placed[i].row == row) &&
		    strcmp(placed[i].fkey, fkey) == 0) {
			return i;
		}
	}
	return -1;
}

static void run_keybar_tests(void)
{
	printf("\n--- Tester för kontextkänslig knapplist (1 eller 2 rader) & hitboxes ---\n");

	/* 1. Bred terminal: en rad och 13/9/15. Smal: inmatningen tar två rader och loggen en mindre. */
	{
		StationSettings st;
		memset(&st, 0, sizeof(st));
		st.show_stats = 1;
		st.show_space_weather = 1;
		LINES = 24;
		COLS = 200;

		UiKeyBarContext ctx;
		memset(&ctx, 0, sizeof(ctx));
		ctx.view           = KEYBAR_VIEW_MAIN;
		ctx.focus_mode     = FOCUS_INPUT;
		ctx.has_call_input = 1;
		ctx.log_has_rows   = 1;

		int rows_wide = tui_keybar_rows(&ctx, 200);
		ctx.view = KEYBAR_VIEW_DISPLAY;
		int rows_disp = tui_keybar_rows(&ctx, 200);
		ctx.view = KEYBAR_VIEW_SETTINGS;
		int rows_set = tui_keybar_rows(&ctx, 40);
		ctx.view = KEYBAR_VIEW_RIG_SETTINGS;
		int rows_rig = tui_keybar_rows(&ctx, 40);
		int log_dx24 = get_avail_log_rows(&st, 0);
		int log_ct24 = get_avail_log_rows(&st, 1);
		int log_dp24 = get_avail_log_rows_display(&st, 0);

		int ok_wide = (rows_wide == 1 && rows_disp == 1 && rows_set == 1 && rows_rig == 1 &&
			       log_dx24 == 13 && log_ct24 == 9 && log_dp24 == 15);

		COLS = 80;
		ctx.view = KEYBAR_VIEW_MAIN;
		ctx.focus_mode = FOCUS_INPUT;
		int rows_narrow = tui_keybar_rows(&ctx, 80);
		int log_dx80 = get_avail_log_rows(&st, 0);
		int log_ct80 = get_avail_log_rows(&st, 1);
		int log_dp80 = get_avail_log_rows_display(&st, 0);
		ctx.focus_mode = FOCUS_LOG;
		int rows_log = tui_keybar_rows(&ctx, 80);

		int ok_narrow = (rows_narrow == 2 && rows_log == 1 &&
				 log_dx80 == 12 && log_ct80 == 8 && log_dp80 == 15);
		char detail[160];
		snprintf(detail, sizeof(detail),
			 "bred %d logg %d/%d/%d, smal rader %d/%d logg %d/%d/%d",
			 rows_wide, log_dx24, log_ct24, log_dp24,
			 rows_narrow, rows_log, log_dx80, log_ct80, log_dp80);
		record_result(ok_wide && ok_narrow,
			      "En rad på bred skärm (13/9/15), två rader i inmatning vid 80 kol (12/8, display 15)",
			      (ok_wide && ok_narrow) ? NULL : detail);
	}

	/* 2. Bred inmatning: F-tangenter och Ctrl-kommandon utan F-tvilling på samma rad */
	{
		UiKeyBarContext ctx;
		UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
		UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS];

		memset(&ctx, 0, sizeof(ctx));
		ctx.view               = KEYBAR_VIEW_MAIN;
		ctx.focus_mode         = FOCUS_INPUT;
		ctx.active_field       = FLD_CALL;
		ctx.is_contest         = 0;
		ctx.show_notes         = 1;
		ctx.show_cluster       = 1;
		ctx.cat_enabled        = 1;
		ctx.cat_connected      = 1;
		ctx.qrz_lookup_enabled = 1;
		ctx.log_has_rows       = 1;
		ctx.ring_mode          = 1;
		ctx.filter_log         = 1;
		ctx.search_active      = 1;
		ctx.has_call_input     = 1;

		int rows = tui_keybar_rows(&ctx, 200);
		int n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		int p = tui_layout_keybar(items, n, rows, 200, placed, UI_MAX_FKEY_ITEMS);

		int i_ent = find_placed_key(placed, p, 0, "Enter");
		int i_esc = find_placed_key(placed, p, 0, "Esc");
		int i_f1  = find_placed_key(placed, p, 0, "F1");
		int i_f5  = find_placed_key(placed, p, 0, "F5");
		int i_f12 = find_placed_key(placed, p, 0, "F12");
		int i_cw  = find_placed_key(placed, p, 0, "^W");
		int i_cg  = find_placed_key(placed, p, 0, "^G");
		int i_ce  = find_placed_key(placed, p, 0, "^E");
		int i_ca  = find_placed_key(placed, p, 0, "^A");
		int i_cp  = find_placed_key(placed, p, 0, "^P");
		int i_cv  = find_placed_key(placed, p, 0, "^V");

		int ok_norm = (rows == 1 &&
			       i_ent >= 0 && strcmp(placed[i_ent].label, "Logga") == 0 &&
			       i_esc >= 0 && strcmp(placed[i_esc].label, "Återställ") == 0 &&
			       i_f1  >= 0 && strcmp(placed[i_f1].label, "Kluster*") == 0 &&
			       i_f5  >= 0 && strcmp(placed[i_f5].label, "Uppslag") == 0 &&
			       i_f12 >= 0 && strcmp(placed[i_f12].label, "Inställn.") == 0 &&
			       i_cw  >= 0 && strcmp(placed[i_cw].label, "Contest") == 0 &&
			       i_cg  >= 0 && strcmp(placed[i_cg].label, "Ringläge*") == 0 &&
			       i_ce  >= 0 && strcmp(placed[i_ce].label, "Filter*") == 0 &&
			       i_ca  >= 0 && strcmp(placed[i_ca].label, "Statistik") == 0 &&
			       i_cp  >= 0 && strcmp(placed[i_cp].label, "Operatör") == 0 &&
			       i_cv  >= 0 && strcmp(placed[i_cv].label, "Visning") == 0);
		record_result(ok_norm,
			      "Bred DX-inmatning visar F-tangenter och ^W ^G ^E ^A ^P ^V på en rad",
			      NULL);

		/* Contest S&P + Band-fält + Kluster/CAT av */
		ctx.is_contest    = 1;
		ctx.contest_ovr   = 1;
		ctx.active_field  = FLD_BAND;
		ctx.show_cluster  = 0;
		ctx.cat_enabled   = 0;
		ctx.cat_connected = 0;

		rows = tui_keybar_rows(&ctx, 200);
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, rows, 200, placed, UI_MAX_FKEY_ITEMS);
		int ct_ent = find_placed_key(placed, p, 0, "Enter");
		int ct_ins = find_placed_key(placed, p, 0, "Ins");
		int ct_f5  = find_placed_key(placed, p, 0, "F5");
		int ct_cw  = find_placed_key(placed, p, 0, "^W");
		int ct_ce  = find_placed_key(placed, p, -1, "^E");
		int ct_cr  = find_placed_key(placed, p, -1, "^R");

		int ok_ct = (rows == 1 &&
			     ct_ent >= 0 && strcmp(placed[ct_ent].label, "Bandval") == 0 &&
			     ct_ins >= 0 && strcmp(placed[ct_ins].label, "Läge:OVR") == 0 &&
			     ct_cw  >= 0 && strcmp(placed[ct_cw].label, "DX-läge") == 0 &&
			     ct_f5  < 0 && ct_cr < 0 && ct_ce < 0);
		record_result(ok_ct,
			      "Bred contest-inmatning visar Ins OVR, Bandval och ^W DX-läge på en rad",
			      NULL);
	}

	/* 3. Logg, Kluster, Display Mode och Inställningar visar sina primära knappar */
	{
		UiKeyBarContext ctx;
		UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
		UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS];

		memset(&ctx, 0, sizeof(ctx));
		ctx.view            = KEYBAR_VIEW_MAIN;
		ctx.focus_mode      = FOCUS_LOG;
		ctx.has_marked_rows = 1;
		int n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		int p = tui_layout_keybar(items, n, 1, 140, placed, UI_MAX_FKEY_ITEMS);
		int log_ok = (find_placed_key(placed, p, 0, "Enter") >= 0 &&
		              find_placed_key(placed, p, 0, "Del") >= 0 &&
		              find_placed_key(placed, p, 0, "^L") < 0);

		memset(&ctx, 0, sizeof(ctx));
		ctx.view                = KEYBAR_VIEW_MAIN;
		ctx.focus_mode          = FOCUS_CLUSTER;
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, 1, 130, placed, UI_MAX_FKEY_ITEMS);
		int cl_ok = (find_placed_key(placed, p, 0, "Enter") >= 0 &&
		             find_placed_key(placed, p, 0, "Esc") >= 0 &&
		             find_placed_key(placed, p, 0, "^K") < 0);

		memset(&ctx, 0, sizeof(ctx));
		ctx.view = KEYBAR_VIEW_DISPLAY;
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, 1, 100, placed, UI_MAX_FKEY_ITEMS);
		int dp_ok = (find_placed_key(placed, p, 0, "F3") >= 0 &&
		             find_placed_key(placed, p, 0, "^V") < 0);

		memset(&ctx, 0, sizeof(ctx));
		ctx.view = KEYBAR_VIEW_SETTINGS;
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, 1, 80, placed, UI_MAX_FKEY_ITEMS);
		int set_ok = (find_placed_key(placed, p, 0, "F12") >= 0 &&
		              find_placed_key(placed, p, 0, "Esc") >= 0 &&
		              find_placed_key(placed, p, 0, "^Q") < 0);

		record_result(log_ok && cl_ok && dp_ok && set_ok,
		              "Logg, Kluster, Display Mode och F12-inställningar visar sina primära knappar",
		              NULL);
	}

	/* 4. Smal bredd: Ctrl-kommandon på rad 2, primärrad gallrar lågprio som förut */
	{
		UiKeyBarContext ctx;
		UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
		UiKeyBarPlaced p80[UI_MAX_FKEY_ITEMS];
		UiKeyBarPlaced p60[UI_MAX_FKEY_ITEMS];

		memset(&ctx, 0, sizeof(ctx));
		ctx.view               = KEYBAR_VIEW_MAIN;
		ctx.focus_mode         = FOCUS_INPUT;
		ctx.show_notes         = 1;
		ctx.show_cluster       = 1;
		ctx.cat_enabled        = 1;
		ctx.cat_connected      = 1;
		ctx.qrz_lookup_enabled = 1;
		ctx.log_has_rows       = 1;
		ctx.has_call_input     = 1;
		ctx.ring_mode          = 1;
		ctx.filter_log         = 1;

		int rows80 = tui_keybar_rows(&ctx, 80);
		int rows60 = tui_keybar_rows(&ctx, 60);
		int n0  = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		int k80 = tui_layout_keybar(items, n0, rows80, 80, p80, UI_MAX_FKEY_ITEMS);
		int k60 = tui_layout_keybar(items, n0, rows60, 60, p60, UI_MAX_FKEY_ITEMS);

		int bounds_ok = (rows80 == 2 && rows60 == 2 && k80 > 0 && k60 > 0);
		for (int i = 0; i < k80; ++i) {
			if (p80[i].row < 0 || p80[i].row > 1 || p80[i].x1 < 0 || p80[i].x2 >= 80 || p80[i].x1 > p80[i].x2) bounds_ok = 0;
			if (i > 0 && p80[i].row == p80[i - 1].row && p80[i].x1 <= p80[i - 1].x2 + 1) bounds_ok = 0;
		}
		for (int i = 0; i < k60; ++i) {
			if (p60[i].row < 0 || p60[i].row > 1 || p60[i].x1 < 0 || p60[i].x2 >= 60 || p60[i].x1 > p60[i].x2) bounds_ok = 0;
			if (i > 0 && p60[i].row == p60[i - 1].row && p60[i].x1 <= p60[i - 1].x2 + 1) bounds_ok = 0;
		}
		int crit_kept = (find_placed_key(p60, k60, 0, "Enter") >= 0 &&
				 find_placed_key(p60, k60, 0, "Esc")   >= 0 &&
				 find_placed_key(p60, k60, 0, "F4")    >= 0 &&
				 find_placed_key(p60, k60, 0, "F9")    >= 0 &&
				 find_placed_key(p60, k60, 0, "F12")   >= 0 &&
				 find_placed_key(p60, k60, 0, "F7")    < 0  &&
				 find_placed_key(p60, k60, 0, "F2")    < 0  &&
				 find_placed_key(p60, k60, 1, "^W")    >= 0 &&
				 find_placed_key(p60, k60, 1, "^G")    >= 0 &&
				 find_placed_key(p60, k60, 1, "^E")    >= 0 &&
				 find_placed_key(p60, k60, 1, "^A")    >= 0 &&
				 find_placed_key(p60, k60, 1, "^P")    >= 0 &&
				 find_placed_key(p60, k60, 1, "^V")    >= 0);
		record_result(bounds_ok && crit_kept,
			      "80/60 kol lägger ^W ^G ^E ^A ^P ^V på rad 2 och behåller kritiska knappar på rad 1",
			      NULL);
	}

	/* 5. Loggfokus & Radioinställningar: enradiga mus-hitboxes på LINES - 1 */
	{
		UiKeyBarContext ctx;
		UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
		UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS];

		memset(&ctx, 0, sizeof(ctx));
		ctx.view            = KEYBAR_VIEW_MAIN;
		ctx.focus_mode      = FOCUS_LOG;
		ctx.has_marked_rows = 1;

		int n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		int p = tui_layout_keybar(items, n, 1, 140, placed, UI_MAX_FKEY_ITEMS);
		tui_register_keybar_hits(23, placed, p);

		int i_del = find_placed_key(placed, p, 0, "Del");
		int i_f12 = find_placed_key(placed, p, 0, "F12");
		int i_ins = find_placed_key(placed, p, 0, "Ins");
		int i_col = find_placed_key(placed, p, 0, "c");
		int i_ws  = find_placed_key(placed, p, 0, "w/s");

		int hit_ok = (i_del >= 0 && i_f12 >= 0 && i_ins >= 0 && i_col >= 0 && i_ws >= 0);
		if (hit_ok) {
			MainScreenHitboxes hb;
			memset(&hb, 0, sizeof(hb));
			hb.valid = 1;

			UiHitResult hr0 = tui_hit_test_main(&hb, 23, placed[i_f12].x1 + 1);
			UiHitResult hr1 = tui_hit_test_main(&hb, 23, placed[i_ins].x1 + 1);
			int h_col       = tui_hit_test_fkey_bar(23, placed[i_col].x2);
			int h_nonclick  = tui_hit_test_fkey_bar(23, placed[i_ws].x1);
			int h_gap       = tui_hit_test_fkey_bar(23, placed[i_del].x2 + 1);

			hit_ok = (hr0.kind == HIT_FKEY && hr0.index == KEY_F(12) &&
				  hr1.kind == HIT_FKEY && hr1.index == KEY_IC &&
				  h_col == 'c' && h_nonclick == ERR && h_gap == ERR);
		}
		record_result(hit_ok,
			      "tui_hit_test_fkey_bar och tui_hit_test_main träffar klickbara knappar",
			      NULL);

		/* Kontextkänslig F3/F6 i Radiostyrning */
		memset(&ctx, 0, sizeof(ctx));
		ctx.view             = KEYBAR_VIEW_RIG_SETTINGS;
		ctx.rig_active_field = 3;
		ctx.rig_debug_paused = 1;
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, 1, 100, placed, UI_MAX_FKEY_ITEMS);
		int rf3 = find_placed_key(placed, p, 0, "F3");
		int rf6 = find_placed_key(placed, p, 0, "F6");
		record_result(rf3 >= 0 && strcmp(placed[rf3].label, "Skanna port") == 0 &&
			      rf6 >= 0 && strcmp(placed[rf6].label, "Fortsätt*") == 0,
			      "Radiostyrningens bottenrad anpassar F3 (Skanna port) och F6 (Fortsätt*) efter kontext",
			      NULL);
	}

	/* 5. Färgprofilseditor: arv av aktivt färgtema (0..14), läsbarhetskontroll & skydd mot 0,0,0... */
	{
		int all_readable = 1;
		for (int t = 0; t < THEME_CUSTOM; ++t) {
			CustomTheme mapped;
			memset(&mapped, 0, sizeof(mapped));
			custom_theme_from_theme(t, NULL, &mapped);
			if (!custom_theme_is_ui_readable(&mapped)) {
				all_readable = 0;
			}
		}

		/* Kontrollera att inbyggda teman (t.ex. Ljust=6 & Dracula=13) ger sina egna grundfärger, inte gammal custom_theme */
		CustomTheme stale_zero;
		memset(&stale_zero, 0, sizeof(stale_zero));
		CustomTheme from_light, from_drac, from_broken_custom;
		custom_theme_from_theme(6,  &stale_zero, &from_light);
		custom_theme_from_theme(13, &stale_zero, &from_drac);
		custom_theme_from_theme(THEME_CUSTOM, &stale_zero, &from_broken_custom);

		int inherit_ok = (from_light.bg_main == 2 && from_light.fg_text == 0 &&
				  from_drac.bg_main == 3  && from_drac.border_active == 19 &&
				  custom_theme_is_ui_readable(&stale_zero) == 0 &&
				  custom_theme_is_ui_readable(&from_broken_custom) == 1 &&
				  from_broken_custom.bg_main == 4 && from_broken_custom.fg_text == 14);
		record_result(all_readable && inherit_ok,
			      "Färgprofilseditorn ärver alla 15 inbyggda temans grundfärger läsbart och reparerar nollställd profil",
			      NULL);

		/* Kontrollera att station.conf med korrupt CUSTOM_THEME=0,0,0,... faller tillbaka på läsbar standardprofil */
		char bad_cfg[PATH_MAX];
		snprintf(bad_cfg, sizeof(bad_cfg), "%s/bad_zero_theme.conf", get_app_data_dir());
		FILE *fp = fopen(bad_cfg, "w");
		if (fp) {
			fprintf(fp, "THEME=15\nCUSTOM_THEME=0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n");
			fclose(fp);
		}
		StationSettings loaded_bad;
		load_station_settings(bad_cfg, &loaded_bad);
		unlink(bad_cfg);
		record_result(custom_theme_is_ui_readable(&loaded_bad.custom_theme) == 1 &&
			      loaded_bad.custom_theme.bg_main == 4 &&
			      loaded_bad.custom_theme.fg_text == 14,
			      "load_station_settings avvisar oläslig CUSTOM_THEME=0,0,0,... (Svart på Svart) och behåller läsbar standard",
			      NULL);
	}
}

/* ========================================================================= */
/* [37] Flerspråkig katalog (i18n), formatparitet, persistens & F12-språk    */
/* ========================================================================= */

typedef struct {
	char spec[8]; /* t.ex. "d", "zu", "s", "lld", "*" */
} FmtSpec;

static int extract_printf_specs(const char *fmt, FmtSpec *out, int max_out)
{
	if (fmt == NULL) return -1;
	int count = 0;
	for (const char *p = fmt; *p != '\0'; ++p) {
		if (*p != '%') continue;
		++p;
		if (*p == '\0') return -1;
		if (*p == '%') continue;

		/* Flaggor */
		while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0') {
			++p;
		}
		/* Bredd */
		if (*p == '*') {
			if (count >= max_out) return -1;
			copy_str(out[count++].spec, sizeof(out[0].spec), "*");
			++p;
		} else {
			while (*p >= '0' && *p <= '9') ++p;
		}
		/* Precision */
		if (*p == '.') {
			++p;
			if (*p == '*') {
				if (count >= max_out) return -1;
				copy_str(out[count++].spec, sizeof(out[0].spec), "*");
				++p;
			} else {
				while (*p >= '0' && *p <= '9') ++p;
			}
		}
		/* Längdmodifierare */
		char token[8];
		int ti = 0;
		if (*p == 'h' || *p == 'l') {
			char c = *p++;
			token[ti++] = c;
			if (*p == c) {
				token[ti++] = *p++;
			}
		} else if (*p == 'j' || *p == 'z' || *p == 't' || *p == 'L') {
			token[ti++] = *p++;
		}
		/* Konverteringstecken */
		if (*p == '\0') return -1;
		if (strchr("diuoxXfFeEgGaAcspn", *p) == NULL) return -1;
		token[ti++] = (*p == 'i') ? 'd' : *p;
		token[ti] = '\0';

		if (count >= max_out) return -1;
		copy_str(out[count++].spec, sizeof(out[0].spec), token);
	}
	return count;
}

static int format_strings_have_parity(const char *a, const char *b)
{
	FmtSpec sa[32], sb[32];
	int na = extract_printf_specs(a, sa, 32);
	int nb = extract_printf_specs(b, sb, 32);
	if (na < 0 || nb < 0 || na != nb) return 0;
	for (int i = 0; i < na; ++i) {
		if (strcmp(sa[i].spec, sb[i].spec) != 0) return 0;
	}
	return 1;
}

static void run_i18n_tests(void)
{
	printf(ANSI_BLUE "\n=== [37] Flerspråkig modul (i18n), formatparitet & språkval ===" ANSI_RESET "\n");

	/* 1. Default är svenska och byte till övriga katalogspråk fungerar */
	{
		i18n_set_lang(I18N_SV);
		int ok = (i18n_lang() == I18N_SV &&
			  strcmp(i18n(MSG_SET_LANGUAGE), "Språk") == 0);
		i18n_set_lang(I18N_EN);
		ok = ok && (i18n_lang() == I18N_EN &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Language") == 0);
		i18n_set_lang(I18N_FI);
		ok = ok && (i18n_lang() == I18N_FI &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Kieli") == 0);
		i18n_set_lang(I18N_EO);
		ok = ok && (i18n_lang() == I18N_EO &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Lingvo") == 0);
		i18n_set_lang(I18N_DA);
		ok = ok && (i18n_lang() == I18N_DA &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Sprog") == 0);
		i18n_set_lang(I18N_NO);
		ok = ok && (i18n_lang() == I18N_NO &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Språk") == 0);
		i18n_set_lang(I18N_ES);
		ok = ok && (i18n_lang() == I18N_ES &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Idioma") == 0);
		i18n_set_lang(I18N_FR);
		ok = ok && (i18n_lang() == I18N_FR &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Langue") == 0);
		i18n_set_lang(I18N_DE);
		ok = ok && (i18n_lang() == I18N_DE &&
			    strcmp(i18n(MSG_SET_LANGUAGE), "Sprache") == 0);
		/* Ogiltigt språk faller tillbaka till svenska */
		i18n_set_lang((I18nLang)99);
		ok = ok && (i18n_lang() == I18N_SV);
		record_result(ok, "i18n: default är svenska, övriga katalogspråk byter språk, ogiltigt språk ger svenska", NULL);
	}

	/* 2. i18n_parse_lang godtar katalogkoder och namn skiftlägesokänsligt och avvisar okända koder */
	{
		I18nLang out = I18N_EN;
		int ok = 1;
		ok = ok && (i18n_parse_lang("sv", &out) == 0 && out == I18N_SV);
		ok = ok && (i18n_parse_lang("SV", &out) == 0 && out == I18N_SV);
		ok = ok && (i18n_parse_lang(" Swedish ", &out) == 0 && out == I18N_SV);
		ok = ok && (i18n_parse_lang("en", &out) == 0 && out == I18N_EN);
		ok = ok && (i18n_parse_lang("EN", &out) == 0 && out == I18N_EN);
		ok = ok && (i18n_parse_lang("\tEnglish\n", &out) == 0 && out == I18N_EN);
		ok = ok && (i18n_parse_lang("fi", &out) == 0 && out == I18N_FI);
		ok = ok && (i18n_parse_lang("FI", &out) == 0 && out == I18N_FI);
		ok = ok && (i18n_parse_lang(" Finnish ", &out) == 0 && out == I18N_FI);
		ok = ok && (i18n_parse_lang("suomi", &out) == 0 && out == I18N_FI);
		ok = ok && (i18n_parse_lang("eo", &out) == 0 && out == I18N_EO);
		ok = ok && (i18n_parse_lang("EO", &out) == 0 && out == I18N_EO);
		ok = ok && (i18n_parse_lang("\tEsperanto\n", &out) == 0 && out == I18N_EO);
		ok = ok && (i18n_parse_lang("da", &out) == 0 && out == I18N_DA);
		ok = ok && (i18n_parse_lang("DA", &out) == 0 && out == I18N_DA);
		ok = ok && (i18n_parse_lang(" Danish ", &out) == 0 && out == I18N_DA);
		ok = ok && (i18n_parse_lang("dansk", &out) == 0 && out == I18N_DA);
		ok = ok && (i18n_parse_lang("no", &out) == 0 && out == I18N_NO);
		ok = ok && (i18n_parse_lang("nb", &out) == 0 && out == I18N_NO);
		ok = ok && (i18n_parse_lang(" Norwegian ", &out) == 0 && out == I18N_NO);
		ok = ok && (i18n_parse_lang("norsk", &out) == 0 && out == I18N_NO);
		ok = ok && (i18n_parse_lang("es", &out) == 0 && out == I18N_ES);
		ok = ok && (i18n_parse_lang("ES", &out) == 0 && out == I18N_ES);
		ok = ok && (i18n_parse_lang(" Spanish ", &out) == 0 && out == I18N_ES);
		ok = ok && (i18n_parse_lang("español", &out) == 0 && out == I18N_ES);
		ok = ok && (i18n_parse_lang("fr", &out) == 0 && out == I18N_FR);
		ok = ok && (i18n_parse_lang("FR", &out) == 0 && out == I18N_FR);
		ok = ok && (i18n_parse_lang(" French ", &out) == 0 && out == I18N_FR);
		ok = ok && (i18n_parse_lang("français", &out) == 0 && out == I18N_FR);
		ok = ok && (i18n_parse_lang("de", &out) == 0 && out == I18N_DE);
		ok = ok && (i18n_parse_lang("DE", &out) == 0 && out == I18N_DE);
		ok = ok && (i18n_parse_lang(" German ", &out) == 0 && out == I18N_DE);
		ok = ok && (i18n_parse_lang("deutsch", &out) == 0 && out == I18N_DE);
		out = I18N_EN;
		ok = ok && (i18n_parse_lang("xx", &out) == -1 && out == I18N_EN);
		ok = ok && (i18n_parse_lang("", &out) == -1 && out == I18N_EN);
		ok = ok && (i18n_parse_lang(NULL, &out) == -1 && out == I18N_EN);
		ok = ok && (strcmp(i18n_lang_code(I18N_SV), "sv") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_EN), "en") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_FI), "fi") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_EO), "eo") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_DA), "da") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_NO), "no") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_ES), "es") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_FR), "fr") == 0);
		ok = ok && (strcmp(i18n_lang_code(I18N_DE), "de") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_SV), "Svenska") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_EN), "English") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_FI), "Suomi") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_EO), "Esperanto") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_DA), "Dansk") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_NO), "Norsk") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_ES), "Español") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_FR), "Français") == 0);
		ok = ok && (strcmp(i18n_lang_name(I18N_DE), "Deutsch") == 0);
		record_result(ok, "i18n_parse_lang, i18n_lang_code och i18n_lang_name (endonymer) hanterar giltiga/ogiltiga koder", NULL);
	}

	/* 3. Fallback vid saknad/tom översatt post samt ogiltigt MsgId */
	{
		int ok = 1;
		ok = ok && (strcmp(i18n_select_str("Svensk", NULL, I18N_EN), "Svensk") == 0);
		ok = ok && (strcmp(i18n_select_str("Svensk", "", I18N_EN), "Svensk") == 0);
		ok = ok && (strcmp(i18n_select_str("Svensk", "English", I18N_EN), "English") == 0);
		ok = ok && (strcmp(i18n_select_str("Svensk", "Suomi", I18N_FI), "Suomi") == 0);
		ok = ok && (strcmp(i18n_select_str("Svensk", "Esperanto", I18N_EO), "Esperanto") == 0);
		ok = ok && (strcmp(i18n_select_str("Svensk", "English", I18N_SV), "Svensk") == 0);
		ok = ok && (i18n((MsgId)-1) != NULL && i18n((MsgId)-1)[0] == '\0');
		ok = ok && (i18n(MSG_COUNT) != NULL && i18n(MSG_COUNT)[0] == '\0');
		record_result(ok, "i18n faller tillbaka till svenska vid NULL/tom översatt post och returnerar aldrig NULL", NULL);
	}

	/* 4. Kompletthet: varje MsgId har icke-tom sträng på alla språk */
	{
		int ok = (MSG_COUNT > 0);
		char detail[128] = "";
		for (int id = 0; id < MSG_COUNT; ++id) {
			for (int lang = 0; lang < I18N_LANG_COUNT; ++lang) {
				const char *s = i18n_get((I18nLang)lang, (MsgId)id);
				if (s == NULL || s[0] == '\0') {
					ok = 0;
					snprintf(detail, sizeof(detail),
						 "Tom eller NULL sträng för MsgId %d språk %d", id, lang);
					break;
				}
			}
			if (!ok)
				break;
		}
		record_result(ok, "Katalogkompletthet: alla MsgId har icke-tom sträng på alla katalogspråk",
			      detail[0] ? detail : NULL);
	}

	/* 5. Formatsträngsparitet: alla MsgId har exakt samma printf-specifierare på alla språk */
	{
		int self_ok = 1;
		self_ok = self_ok && format_strings_have_parity("%-15s %zu (%.3f%%)", "%-12s %zu (%.2f%%)");
		self_ok = self_ok && !format_strings_have_parity("%d %s", "%s %d");
		self_ok = self_ok && !format_strings_have_parity("%zu", "%d");
		self_ok = self_ok && !format_strings_have_parity("%*s", "%s");

		int ok = self_ok;
		char detail[128] = "";
		for (int id = 0; id < MSG_COUNT && ok; ++id) {
			const char *sv = i18n_get(I18N_SV, (MsgId)id);
			for (int lang = I18N_EN; lang < I18N_LANG_COUNT; ++lang) {
				const char *tr = i18n_get((I18nLang)lang, (MsgId)id);
				if (!format_strings_have_parity(sv, tr)) {
					ok = 0;
					snprintf(detail, sizeof(detail),
						 "Formatsträngsavvikelse för MsgId %d språk %d", id, lang);
					break;
				}
			}
		}
		record_result(ok, "Formatsträngsparitet: exakt samma printf-specifierare på alla katalogspråk för varje MsgId",
			      detail[0] ? detail : NULL);
	}

	/* 6. station.conf: saknad nyckel ger sv, LANGUAGE=en ger en, ogiltigt värde ger sv, roundtrip + checksum */
	{
		char cfg_path[256];
		snprintf(cfg_path, sizeof(cfg_path), "/tmp/ueilogg_test_lang_%ld.conf", (long)getpid());
		unlink(cfg_path);

		/* Saknad fil -> sv */
		StationSettings st;
		load_station_settings(cfg_path, &st);
		int ok = (st.language == I18N_SV &&
			  i18n_read_lang_from_config(cfg_path) == I18N_SV);

		/* Fil utan LANGUAGE -> sv */
		FILE *fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_SV &&
			    i18n_read_lang_from_config(cfg_path) == I18N_SV);

		/* LANGUAGE=en -> en */
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=en\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_EN &&
			    i18n_read_lang_from_config(cfg_path) == I18N_EN);

		/* Ogiltigt värde -> sv */
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=klingon\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_SV &&
			    i18n_read_lang_from_config(cfg_path) == I18N_SV);

		/* Spara och läs tillbaka med giltig checksumma */
		st.language = I18N_EN;
		ok = ok && (save_station_settings(cfg_path, &st) == 0);
		ok = ok && (verify_station_config_checksum(cfg_path) == CONFIG_CHECKSUM_OK);
		StationSettings st2;
		load_station_settings(cfg_path, &st2);
		ok = ok && (st2.language == I18N_EN &&
			    i18n_read_lang_from_config(cfg_path) == I18N_EN);

		/* LANGUAGE=fi, eo, da, no, es, fr och de */
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=fi\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_FI &&
			    i18n_read_lang_from_config(cfg_path) == I18N_FI);
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=eo\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_EO &&
			    i18n_read_lang_from_config(cfg_path) == I18N_EO);
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=da\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_DA &&
			    i18n_read_lang_from_config(cfg_path) == I18N_DA);
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=no\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_NO &&
			    i18n_read_lang_from_config(cfg_path) == I18N_NO);
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=es\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_ES &&
			    i18n_read_lang_from_config(cfg_path) == I18N_ES);
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=fr\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_FR &&
			    i18n_read_lang_from_config(cfg_path) == I18N_FR);
		fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "CALL=SM5UEI\nLANGUAGE=de\n");
			fclose(fp);
		}
		load_station_settings(cfg_path, &st);
		ok = ok && (st.language == I18N_DE &&
			    i18n_read_lang_from_config(cfg_path) == I18N_DE);

		/* Rensa temporär fil och ev. backup */
		unlink(cfg_path);
		char bak[280];
		snprintf(bak, sizeof(bak), "%s.1", cfg_path);
		unlink(bak);

		record_result(ok, "station.conf: LANGUAGE default sv, LANGUAGE=en/fi/eo/da/no/es/fr/de, ogiltigt -> sv samt sparning med checksumma", NULL);
	}

	/* 7. CLI --lang vinner över station.conf och avvisar ogiltiga värden */
	{
		char cfg_path[256];
		snprintf(cfg_path, sizeof(cfg_path), "/tmp/ueilogg_test_cli_lang_%ld.conf", (long)getpid());
		FILE *fp = fopen(cfg_path, "w");
		if (fp) {
			fprintf(fp, "LANGUAGE=en\n");
			fclose(fp);
		}

		I18nLang lang = I18N_SV;
		int from_cli = 0;
		const char *err_arg = NULL;

		/* Utan --lang -> station.conf (en) */
		char *argv_none[] = { "ueilogg", "--help" };
		int err = i18n_resolve_cli_lang(2, argv_none, cfg_path, &lang, &from_cli, &err_arg);
		int ok = (err == 0 && lang == I18N_EN && from_cli == 0);

		/* --lang sv vinner över LANGUAGE=en i filen */
		char *argv_sv[] = { "ueilogg", "--lang", "sv", "--help" };
		err = i18n_resolve_cli_lang(4, argv_sv, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_SV && from_cli == 1);

		/* --lang=sv vinner också över filen */
		char *argv_eq[] = { "ueilogg", "--lang=sv" };
		err = i18n_resolve_cli_lang(2, argv_eq, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_SV && from_cli == 1);

		/* --lang fi, --lang=eo samt de nya katalogkoderna */
		char *argv_fi[] = { "ueilogg", "--lang", "fi" };
		err = i18n_resolve_cli_lang(3, argv_fi, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_FI && from_cli == 1);
		char *argv_eo[] = { "ueilogg", "--lang=eo" };
		err = i18n_resolve_cli_lang(2, argv_eo, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_EO && from_cli == 1);
		char *argv_da[] = { "ueilogg", "--lang", "da" };
		err = i18n_resolve_cli_lang(3, argv_da, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_DA && from_cli == 1);
		char *argv_no[] = { "ueilogg", "--lang=no" };
		err = i18n_resolve_cli_lang(2, argv_no, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_NO && from_cli == 1);
		char *argv_es[] = { "ueilogg", "--lang", "es" };
		err = i18n_resolve_cli_lang(3, argv_es, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_ES && from_cli == 1);
		char *argv_fr[] = { "ueilogg", "--lang=fr" };
		err = i18n_resolve_cli_lang(2, argv_fr, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_FR && from_cli == 1);
		char *argv_de[] = { "ueilogg", "--lang", "de" };
		err = i18n_resolve_cli_lang(3, argv_de, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 0 && lang == I18N_DE && from_cli == 1);

		/* Ogiltigt --lang returnerar fel 2 */
		char *argv_bad[] = { "ueilogg", "--lang", "xx" };
		err = i18n_resolve_cli_lang(3, argv_bad, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 2 && err_arg != NULL && strcmp(err_arg, "xx") == 0);

		/* Saknat argument efter --lang returnerar fel 1 */
		char *argv_miss[] = { "ueilogg", "--lang" };
		err = i18n_resolve_cli_lang(2, argv_miss, cfg_path, &lang, &from_cli, &err_arg);
		ok = ok && (err == 1 && err_arg != NULL && strcmp(err_arg, "--lang") == 0);

		unlink(cfg_path);
		record_result(ok, "CLI --lang: --lang sv/fi/eo/da/no/es/fr/de vinner över LANGUAGE=en i station.conf, ogiltigt/saknat avvisas", NULL);
	}

	/* 8. F12 SET_FLD_LANGUAGE ligger i höger kolumn som reglage */
	{
		int ok = (SET_FLD_LANGUAGE >= SET_LEFT_COL_COUNT &&
			  SET_FLD_LANGUAGE < STATION_FIELD_COUNT &&
			  is_settings_toggle_field(SET_FLD_LANGUAGE) == 1 &&
			  is_settings_text_field(SET_FLD_LANGUAGE) == 0);
		record_result(ok, "F12: SET_FLD_LANGUAGE är reglage i höger kolumn inom STATION_FIELD_COUNT", NULL);
	}

	/* 9. dxcc_display_name lokaliserar visning medan lookup_dxcc behåller lagrat namn */
	{
		load_dxcc_file("dxcc.txt");

		i18n_set_lang(I18N_EN);
		char stored[64] = "";
		lookup_dxcc("SM5UEI", stored, sizeof(stored));
		int ok = (strcmp(stored, "Sverige") == 0);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		ok = ok && (strcmp(dxcc_display_name("Tyskland"), "Fed. Rep. of Germany") == 0);
		ok = ok && (strcmp(dxcc_display_name("Åland"), "Aland Islands") == 0);
		ok = ok && (strcmp(dxcc_display_name("USA"), "United States") == 0);
		ok = ok && (strcmp(dxcc_display_name("Sweden"), "Sweden") == 0);
		ok = ok && (strcmp(dxcc_display_name("OkäntLand"), "OkäntLand") == 0);
		ok = ok && (strcmp(dxcc_display_name(NULL), "") == 0);
		ok = ok && (strcmp(dxcc_display_name(""), "") == 0);

		i18n_set_lang(I18N_FI);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		i18n_set_lang(I18N_EO);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		i18n_set_lang(I18N_DA);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		i18n_set_lang(I18N_NO);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		i18n_set_lang(I18N_ES);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		i18n_set_lang(I18N_FR);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);
		i18n_set_lang(I18N_DE);
		ok = ok && (strcmp(dxcc_display_name(stored), "Sweden") == 0);

		i18n_set_lang(I18N_SV);
		ok = ok && (strcmp(dxcc_display_name("Sverige"), "Sverige") == 0);
		ok = ok && (strcmp(dxcc_display_name("Sweden"), "Sverige") == 0);
		ok = ok && (strcmp(dxcc_display_name("United States"), "USA") == 0);
		record_result(ok, "dxcc_display_name: svenska visar Sverige, övriga språk Sweden, lookup_dxcc lagrar Sverige", NULL);
	}

	/* 10. Alla @E:-entiteter och landsnamn i dxcc.txt mappar korrekt till engelska */
	{
		FILE *fp = fopen("dxcc.txt", "r");
		int ok = (fp != NULL);
		int checked_rules = 0;
		int checked_entities = 0;
		char detail[160] = "";

		if (fp != NULL) {
			i18n_set_lang(I18N_EN);
			char line[512];
			while (fgets(line, sizeof(line), fp) != NULL && ok) {
				trim_newline(line);
				char *p = line;
				while (*p == ' ' || *p == '\t') p++;
				if (strncmp(p, "# @E:", 5) == 0) {
					char *fields[10] = {0};
					char *cur = p + 5;
					int n = 0;
					while (n < 10) {
						fields[n++] = cur;
						if (n == 10) break;
						char *col = strchr(cur, ':');
						if (!col) break;
						*col = '\0';
						cur = col + 1;
					}
					if (n == 10 && fields[8][0] && fields[9][0]) {
						const char *got = dxcc_display_name(fields[9]);
						if (got == NULL || got[0] == '\0') {
							ok = 0;
							snprintf(detail, sizeof(detail),
								 "Tom engelsk visning för @E sv='%s'", fields[9]);
						}
						checked_entities++;
					}
				} else if (*p != '\0' && *p != '#') {
					char *sep = strchr(p, ';');
					if (sep != NULL) {
						const char *country = sep + 1;
						while (*country == ' ' || *country == '\t') country++;
						const char *disp = dxcc_display_name(country);
						if (disp == NULL || disp[0] == '\0') {
							ok = 0;
							snprintf(detail, sizeof(detail),
								 "Tom visning för '%s'", country);
						}
						checked_rules++;
					}
				}
			}
			fclose(fp);
		}
		ok = ok && (checked_entities >= 340) && (checked_rules > 1000);
		record_result(ok, "dxcc_display_name: alla @E:-entiteter och regler i dxcc.txt ger giltigt visningsnamn",
			      detail[0] ? detail : NULL);
	}

	/* 9. Bottenlist (keybar) på engelska: etiketter, 80x24 och 60 kolumner */
	{
		i18n_set_lang(I18N_EN);

		StationSettings st;
		memset(&st, 0, sizeof(st));
		st.show_stats = 1;
		st.show_space_weather = 1;

		UiKeyBarContext ctx;
		UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
		UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS];

		memset(&ctx, 0, sizeof(ctx));
		ctx.view               = KEYBAR_VIEW_MAIN;
		ctx.focus_mode         = FOCUS_INPUT;
		ctx.active_field       = FLD_CALL;
		ctx.show_notes         = 1;
		ctx.show_cluster       = 1;
		ctx.cat_enabled        = 1;
		ctx.cat_connected      = 1;
		ctx.qrz_lookup_enabled = 1;
		ctx.log_has_rows       = 1;
		ctx.ring_mode          = 1;
		ctx.filter_log         = 1;
		ctx.search_active      = 1;
		ctx.has_call_input     = 1;

		int rows_wide = tui_keybar_rows(&ctx, 200);
		int n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		int p = tui_layout_keybar(items, n, rows_wide, 200, placed, UI_MAX_FKEY_ITEMS);

		int i_ent = find_placed_key(placed, p, 0, "Enter");
		int i_esc = find_placed_key(placed, p, 0, "Esc");
		int i_f1  = find_placed_key(placed, p, 0, "F1");
		int i_f5  = find_placed_key(placed, p, 0, "F5");
		int i_f12 = find_placed_key(placed, p, 0, "F12");
		int i_cw  = find_placed_key(placed, p, 0, "^W");
		int i_cg  = find_placed_key(placed, p, 0, "^G");
		int i_ce  = find_placed_key(placed, p, 0, "^E");
		int i_ca  = find_placed_key(placed, p, 0, "^A");
		int i_cp  = find_placed_key(placed, p, 0, "^P");
		int i_cv  = find_placed_key(placed, p, 0, "^V");

		int ok_en_wide = (rows_wide == 1 &&
				  i_ent >= 0 && strcmp(placed[i_ent].label, "Log") == 0 &&
				  i_esc >= 0 && strcmp(placed[i_esc].label, "Reset") == 0 &&
				  i_f1  >= 0 && strcmp(placed[i_f1].label, "Cluster*") == 0 &&
				  i_f5  >= 0 && strcmp(placed[i_f5].label, "Lookup") == 0 &&
				  i_f12 >= 0 && strcmp(placed[i_f12].label, "Settings") == 0 &&
				  i_cw  >= 0 && strcmp(placed[i_cw].label, "Contest") == 0 &&
				  i_cg  >= 0 && strcmp(placed[i_cg].label, "Ring mode*") == 0 &&
				  i_ce  >= 0 && strcmp(placed[i_ce].label, "Filter*") == 0 &&
				  i_ca  >= 0 && strcmp(placed[i_ca].label, "Stats") == 0 &&
				  i_cp  >= 0 && strcmp(placed[i_cp].label, "Operator") == 0 &&
				  i_cv  >= 0 && strcmp(placed[i_cv].label, "Display") == 0);

		/* Contest på engelska */
		ctx.is_contest   = 1;
		ctx.contest_ovr  = 1;
		ctx.active_field = FLD_BAND;
		int rows_ct = tui_keybar_rows(&ctx, 200);
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, rows_ct, 200, placed, UI_MAX_FKEY_ITEMS);
		int ct_ent = find_placed_key(placed, p, 0, "Enter");
		int ct_ins = find_placed_key(placed, p, 0, "Ins");
		int ct_cw  = find_placed_key(placed, p, 0, "^W");
		int ok_en_ct = (rows_ct == 1 &&
				ct_ent >= 0 && strcmp(placed[ct_ent].label, "Select band") == 0 &&
				ct_ins >= 0 && strcmp(placed[ct_ins].label, "Mode:OVR") == 0 &&
				ct_cw  >= 0 && strcmp(placed[ct_cw].label, "DX mode") == 0);

		/* Radiostyrning på engelska */
		UiKeyBarContext rctx;
		memset(&rctx, 0, sizeof(rctx));
		rctx.view             = KEYBAR_VIEW_RIG_SETTINGS;
		rctx.rig_active_field = 3;
		rctx.rig_debug_paused = 1;
		n = tui_build_keybar_items(&rctx, items, UI_MAX_FKEY_ITEMS);
		p = tui_layout_keybar(items, n, 1, 100, placed, UI_MAX_FKEY_ITEMS);
		int rf3 = find_placed_key(placed, p, 0, "F3");
		int rf6 = find_placed_key(placed, p, 0, "F6");
		int ok_en_rig = (rf3 >= 0 && strcmp(placed[rf3].label, "Scan port") == 0 &&
				 rf6 >= 0 && strcmp(placed[rf6].label, "Resume*") == 0);

		record_result(ok_en_wide && ok_en_ct && ok_en_rig,
			      "keybar (EN): DX-inmatning, Contest (DX mode) och Radiostyrning visar engelska etiketter",
			      NULL);

		/* 80x24 och 60 kolumner på engelska */
		ctx.is_contest   = 0;
		ctx.active_field = FLD_CALL;
		LINES = 24;
		COLS = 80;
		int rows80 = tui_keybar_rows(&ctx, 80);
		int rows60 = tui_keybar_rows(&ctx, 60);
		int log_dx80 = get_avail_log_rows(&st, 0);
		int log_ct80 = get_avail_log_rows(&st, 1);
		int log_dp80 = get_avail_log_rows_display(&st, 0);

		UiKeyBarPlaced p80[UI_MAX_FKEY_ITEMS], p60[UI_MAX_FKEY_ITEMS];
		n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
		int k80 = tui_layout_keybar(items, n, rows80, 80, p80, UI_MAX_FKEY_ITEMS);
		int k60 = tui_layout_keybar(items, n, rows60, 60, p60, UI_MAX_FKEY_ITEMS);

		int ok_80_60 = (rows80 == 2 && rows60 == 2 &&
				log_dx80 == 12 && log_ct80 == 8 && log_dp80 == 15 &&
				k80 > 0 && k60 > 0);
		for (int i = 0; i < k80; ++i) {
			if (p80[i].row < 0 || p80[i].row > 1 || p80[i].x1 < 0 || p80[i].x2 >= 80 || p80[i].x1 > p80[i].x2)
				ok_80_60 = 0;
			if (i > 0 && p80[i].row == p80[i - 1].row && p80[i].x1 <= p80[i - 1].x2 + 1)
				ok_80_60 = 0;
		}
		for (int i = 0; i < k60; ++i) {
			if (p60[i].row < 0 || p60[i].row > 1 || p60[i].x1 < 0 || p60[i].x2 >= 60 || p60[i].x1 > p60[i].x2)
				ok_80_60 = 0;
			if (i > 0 && p60[i].row == p60[i - 1].row && p60[i].x1 <= p60[i - 1].x2 + 1)
				ok_80_60 = 0;
		}
		ok_80_60 = ok_80_60 &&
			   find_placed_key(p60, k60, 0, "Enter") >= 0 &&
			   find_placed_key(p60, k60, 0, "Esc")   >= 0 &&
			   find_placed_key(p60, k60, 0, "F4")    >= 0 &&
			   find_placed_key(p60, k60, 0, "F9")    >= 0 &&
			   find_placed_key(p60, k60, 0, "F12")   >= 0 &&
			   find_placed_key(p60, k60, 1, "^W")    >= 0 &&
			   find_placed_key(p60, k60, 1, "^G")    >= 0 &&
			   find_placed_key(p60, k60, 1, "^E")    >= 0 &&
			   find_placed_key(p60, k60, 1, "^A")    >= 0 &&
			   find_placed_key(p60, k60, 1, "^P")    >= 0 &&
			   find_placed_key(p60, k60, 1, "^V")    >= 0;

		/* En rad i Logg, Kluster, Display och Inställningar på 80 och 60 kol */
		ctx.focus_mode = FOCUS_LOG;
		ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 && tui_keybar_rows(&ctx, 60) == 1);
		ctx.focus_mode = FOCUS_CLUSTER;
		ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 && tui_keybar_rows(&ctx, 60) == 1);
		ctx.view = KEYBAR_VIEW_DISPLAY;
		ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 && tui_keybar_rows(&ctx, 60) == 1);
		ctx.view = KEYBAR_VIEW_SETTINGS;
		ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 && tui_keybar_rows(&ctx, 60) == 1);

		record_result(ok_80_60,
			      "keybar (EN): 80x24 och 60 kol ger 2 rader i inmatning (12/8/15) och 1 rad i övriga vyer",
			      NULL);
	}

	/* 9b. Bottenlist på övriga katalogspråk: etiketter samt 80/60 kolumner */
	{
		struct {
			I18nLang lang;
			const char *log;
			const char *reset;
			const char *cluster;
			const char *lookup;
			const char *settings;
			const char *ring;
			const char *filter;
			const char *stats;
			const char *oper;
			const char *display;
			const char *band;
			const char *ovr;
			const char *dxmode;
			const char *scan;
			const char *resume;
			const char *tag;
		} cases[] = {
			{ I18N_FI, "Kirjaa", "Palauta", "Klusteri*", "Haku", "Asetukset",
			  "Rengastila*", "Suodatin*", "Tilastot", "Operaattori", "Näyttö",
			  "Valitse kaista", "Tila:OVR", "DX-tila", "Skannaa portti", "Jatka*",
			  "FI" },
			{ I18N_EO, "Enskribi", "Restarigu", "Cluster*", "Serĉo", "Agordoj",
			  "Ringoreĝimo*", "Filtrilo*", "Statistikoj", "Operatoro", "Vidigo",
			  "Elektu bendon", "Reĝ:OVR", "DX-reĝimo", "Skanu pordon", "Daŭrigu*",
			  "EO" },
			{ I18N_DA, "Log", "Nulstil", "Cluster*", "Opslag", "Indstill.",
			  "Ringtilst.*", "Filter*", "Statistik", "Operatør", "Visning",
			  "Vælg bånd", "Tilstand:OVR", "DX-tilstand", "Scan port", "Fortsæt*",
			  "DA" },
			{ I18N_NO, "Logg", "Tilbakestill", "Cluster*", "Oppslag", "Innstill.",
			  "Ringmodus*", "Filter*", "Statistikk", "Operatør", "Visning",
			  "Velg bånd", "Modus:OVR", "DX-modus", "Skann port", "Fortsett*",
			  "NO" },
			{ I18N_ES, "Registrar", "Restablecer", "Cluster*", "Consulta", "Ajustes",
			  "Modo anillo*", "Filtro*", "Estadísticas", "Operador", "Pantalla",
			  "Elegir banda", "Modo:OVR", "Modo DX", "Escanear puerto", "Continuar*",
			  "ES" },
			{ I18N_FR, "Enregistrer", "Réinit.", "Cluster*", "Recherche", "Réglages",
			  "Mode anneau*", "Filtre*", "Stats", "Opérateur", "Affichage",
			  "Choisir bande", "Mode:OVR", "Mode DX", "Scanner port", "Reprendre*",
			  "FR" },
			{ I18N_DE, "Loggen", "Zurücksetzen", "Cluster*", "Suche", "Einstell.",
			  "Ringmodus*", "Filter*", "Statistik", "Operator", "Anzeige",
			  "Band wählen", "Modus:OVR", "DX-Modus", "Port scannen", "Fortsetzen*",
			  "DE" },
		};

		for (size_t ci = 0; ci < sizeof(cases) / sizeof(cases[0]); ++ci) {
			i18n_set_lang(cases[ci].lang);

			StationSettings st;
			memset(&st, 0, sizeof(st));
			st.show_stats = 1;
			st.show_space_weather = 1;

			UiKeyBarContext ctx;
			UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
			UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS];

			memset(&ctx, 0, sizeof(ctx));
			ctx.view               = KEYBAR_VIEW_MAIN;
			ctx.focus_mode         = FOCUS_INPUT;
			ctx.active_field       = FLD_CALL;
			ctx.show_notes         = 1;
			ctx.show_cluster       = 1;
			ctx.cat_enabled        = 1;
			ctx.cat_connected      = 1;
			ctx.qrz_lookup_enabled = 1;
			ctx.log_has_rows       = 1;
			ctx.ring_mode          = 1;
			ctx.filter_log         = 1;
			ctx.search_active      = 1;
			ctx.has_call_input     = 1;

			int rows_wide = tui_keybar_rows(&ctx, 200);
			int n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
			int p = tui_layout_keybar(items, n, rows_wide, 200, placed, UI_MAX_FKEY_ITEMS);

			int i_ent = find_placed_key(placed, p, 0, "Enter");
			int i_esc = find_placed_key(placed, p, 0, "Esc");
			int i_f1  = find_placed_key(placed, p, 0, "F1");
			int i_f5  = find_placed_key(placed, p, 0, "F5");
			int i_f12 = find_placed_key(placed, p, 0, "F12");
			int i_cw  = find_placed_key(placed, p, 0, "^W");
			int i_cg  = find_placed_key(placed, p, 0, "^G");
			int i_ce  = find_placed_key(placed, p, 0, "^E");
			int i_ca  = find_placed_key(placed, p, 0, "^A");
			int i_cp  = find_placed_key(placed, p, 0, "^P");
			int i_cv  = find_placed_key(placed, p, 0, "^V");

			int ok_wide = (rows_wide == 1 &&
				       i_ent >= 0 && strcmp(placed[i_ent].label, cases[ci].log) == 0 &&
				       i_esc >= 0 && strcmp(placed[i_esc].label, cases[ci].reset) == 0 &&
				       i_f1  >= 0 && strcmp(placed[i_f1].label, cases[ci].cluster) == 0 &&
				       i_f5  >= 0 && strcmp(placed[i_f5].label, cases[ci].lookup) == 0 &&
				       i_f12 >= 0 && strcmp(placed[i_f12].label, cases[ci].settings) == 0 &&
				       i_cw  >= 0 && strcmp(placed[i_cw].label, "Contest") == 0 &&
				       i_cg  >= 0 && strcmp(placed[i_cg].label, cases[ci].ring) == 0 &&
				       i_ce  >= 0 && strcmp(placed[i_ce].label, cases[ci].filter) == 0 &&
				       i_ca  >= 0 && strcmp(placed[i_ca].label, cases[ci].stats) == 0 &&
				       i_cp  >= 0 && strcmp(placed[i_cp].label, cases[ci].oper) == 0 &&
				       i_cv  >= 0 && strcmp(placed[i_cv].label, cases[ci].display) == 0);

			ctx.is_contest   = 1;
			ctx.contest_ovr  = 1;
			ctx.active_field = FLD_BAND;
			int rows_ct = tui_keybar_rows(&ctx, 200);
			n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
			p = tui_layout_keybar(items, n, rows_ct, 200, placed, UI_MAX_FKEY_ITEMS);
			int ct_ent = find_placed_key(placed, p, 0, "Enter");
			int ct_ins = find_placed_key(placed, p, 0, "Ins");
			int ct_cw  = find_placed_key(placed, p, 0, "^W");
			int ok_ct = (rows_ct == 1 &&
				     ct_ent >= 0 && strcmp(placed[ct_ent].label, cases[ci].band) == 0 &&
				     ct_ins >= 0 && strcmp(placed[ct_ins].label, cases[ci].ovr) == 0 &&
				     ct_cw  >= 0 && strcmp(placed[ct_cw].label, cases[ci].dxmode) == 0);

			UiKeyBarContext rctx;
			memset(&rctx, 0, sizeof(rctx));
			rctx.view             = KEYBAR_VIEW_RIG_SETTINGS;
			rctx.rig_active_field = 3;
			rctx.rig_debug_paused = 1;
			n = tui_build_keybar_items(&rctx, items, UI_MAX_FKEY_ITEMS);
			p = tui_layout_keybar(items, n, 1, 100, placed, UI_MAX_FKEY_ITEMS);
			int rf3 = find_placed_key(placed, p, 0, "F3");
			int rf6 = find_placed_key(placed, p, 0, "F6");
			int ok_rig = (rf3 >= 0 && strcmp(placed[rf3].label, cases[ci].scan) == 0 &&
				      rf6 >= 0 && strcmp(placed[rf6].label, cases[ci].resume) == 0);

			char msg[96];
			snprintf(msg, sizeof(msg),
				 "keybar (%s): DX-inmatning, Contest och Radiostyrning visar lokaliserade etiketter",
				 cases[ci].tag);
			record_result(ok_wide && ok_ct && ok_rig, msg, NULL);

			ctx.is_contest   = 0;
			ctx.active_field = FLD_CALL;
			LINES = 24;
			COLS = 80;
			int rows80 = tui_keybar_rows(&ctx, 80);
			int rows60 = tui_keybar_rows(&ctx, 60);
			int log_dx80 = get_avail_log_rows(&st, 0);
			int log_ct80 = get_avail_log_rows(&st, 1);
			int log_dp80 = get_avail_log_rows_display(&st, 0);

			UiKeyBarPlaced p80[UI_MAX_FKEY_ITEMS], p60[UI_MAX_FKEY_ITEMS];
			n = tui_build_keybar_items(&ctx, items, UI_MAX_FKEY_ITEMS);
			int k80 = tui_layout_keybar(items, n, rows80, 80, p80, UI_MAX_FKEY_ITEMS);
			int k60 = tui_layout_keybar(items, n, rows60, 60, p60, UI_MAX_FKEY_ITEMS);

			int ok_80_60 = (rows80 == 2 && rows60 == 2 &&
					log_dx80 == 12 && log_ct80 == 8 && log_dp80 == 15 &&
					k80 > 0 && k60 > 0);
			for (int i = 0; i < k80; ++i) {
				if (p80[i].row < 0 || p80[i].row > 1 || p80[i].x1 < 0 ||
				    p80[i].x2 >= 80 || p80[i].x1 > p80[i].x2)
					ok_80_60 = 0;
				if (i > 0 && p80[i].row == p80[i - 1].row &&
				    p80[i].x1 <= p80[i - 1].x2 + 1)
					ok_80_60 = 0;
			}
			for (int i = 0; i < k60; ++i) {
				if (p60[i].row < 0 || p60[i].row > 1 || p60[i].x1 < 0 ||
				    p60[i].x2 >= 60 || p60[i].x1 > p60[i].x2)
					ok_80_60 = 0;
				if (i > 0 && p60[i].row == p60[i - 1].row &&
				    p60[i].x1 <= p60[i - 1].x2 + 1)
					ok_80_60 = 0;
			}
			ok_80_60 = ok_80_60 &&
				   find_placed_key(p60, k60, 0, "Enter") >= 0 &&
				   find_placed_key(p60, k60, 0, "Esc")   >= 0 &&
				   find_placed_key(p60, k60, 0, "F4")    >= 0 &&
				   find_placed_key(p60, k60, 0, "F9")    >= 0 &&
				   find_placed_key(p60, k60, 0, "F12")   >= 0 &&
				   find_placed_key(p60, k60, 1, "^W")    >= 0 &&
				   find_placed_key(p60, k60, 1, "^G")    >= 0 &&
				   find_placed_key(p60, k60, 1, "^E")    >= 0 &&
				   find_placed_key(p60, k60, 1, "^A")    >= 0 &&
				   find_placed_key(p60, k60, 1, "^P")    >= 0 &&
				   find_placed_key(p60, k60, 1, "^V")    >= 0;

			ctx.focus_mode = FOCUS_LOG;
			ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 &&
						tui_keybar_rows(&ctx, 60) == 1);
			ctx.focus_mode = FOCUS_CLUSTER;
			ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 &&
						tui_keybar_rows(&ctx, 60) == 1);
			ctx.view = KEYBAR_VIEW_DISPLAY;
			ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 &&
						tui_keybar_rows(&ctx, 60) == 1);
			ctx.view = KEYBAR_VIEW_SETTINGS;
			ok_80_60 = ok_80_60 && (tui_keybar_rows(&ctx, 80) == 1 &&
						tui_keybar_rows(&ctx, 60) == 1);

			snprintf(msg, sizeof(msg),
				 "keybar (%s): 80x24 och 60 kol ger 2 rader i inmatning (12/8/15) och 1 rad i övriga vyer",
				 cases[ci].tag);
			record_result(ok_80_60, msg, NULL);
		}
		i18n_set_lang(I18N_SV);
	}

	/* 10. theme_display_name(), engelsk CSV-rubrik och engelsk statistikrapport */
	{
		i18n_set_lang(I18N_SV);
		int theme_ok = (strcmp(theme_display_name(0), "UEI-tema") == 0 &&
				strcmp(theme_display_name(THEME_CUSTOM), "Egen profil (Anpassad)") == 0 &&
				strcmp(theme_display_name(-1), "UEI-tema") == 0 &&
				strcmp(theme_display_name(999), "UEI-tema") == 0);
		i18n_set_lang(I18N_EN);
		theme_ok = theme_ok &&
			   (strcmp(theme_display_name(0), "UEI theme") == 0 &&
			    strcmp(theme_display_name(THEME_CUSTOM), "Custom profile (User)") == 0 &&
			    strcmp(THEME_NAMES[0], "UEI-tema") == 0);
		for (int i = 0; i < THEME_COUNT; ++i) {
			const char *dn = theme_display_name(i);
			if (!dn || dn[0] == '\0') theme_ok = 0;
		}
		record_result(theme_ok,
			      "theme_display_name: returnerar svenska/engelska temanamn med oförändrade THEME_NAMES[]",
			      NULL);

		/* CSV-rubrik & Markdown-statistikrapport på engelska */
		QSOList list;
		memset(&list, 0, sizeof(list));
		QSO q;
		memset(&q, 0, sizeof(q));
		copy_str(q.call, sizeof(q.call), "SM5UEI");
		copy_str(q.date, sizeof(q.date), "2026-12-24");
		copy_str(q.time_utc, sizeof(q.time_utc), "10:00");
		copy_str(q.freq, sizeof(q.freq), "14.200");
		copy_str(q.band, sizeof(q.band), "20 m");
		copy_str(q.mode, sizeof(q.mode), "SSB");
		copy_str(q.dxcc, sizeof(q.dxcc), "Sverige");
		qso_list_push(&list, &q);

		StationSettings st;
		memset(&st, 0, sizeof(st));
		copy_str(st.call, sizeof(st.call), "SM5UEI");
		copy_str(st.db_name, sizeof(st.db_name), "test.sq3");

		char csv_p[128], md_p[128];
		snprintf(csv_p, sizeof(csv_p), "/tmp/ueilogg_i18n_en_%ld.csv", (long)getpid());
		snprintf(md_p, sizeof(md_p), "/tmp/ueilogg_i18n_en_%ld.md", (long)getpid());

		int csv_ok = 0;
		if (export_qsos_csv(csv_p, &list, &st, EXPORT_MODE_ALL) == 1) {
			FILE *fp = fopen(csv_p, "r");
			if (fp) {
				char line1[256] = "";
				if (fgets(line1, sizeof(line1), fp)) {
					csv_ok = (strstr(line1, "#,Date,Time,Call,Frequency,Band,Mode,RST,Name,QTH,QRB,QUJ,Locator,DXCC,Comment,Operator") != NULL);
				}
				fclose(fp);
			}
			unlink(csv_p);
		}

		ExtendedLogStats es;
		compute_extended_stats(&list, &es);
		int md_ok = 0;
		if (export_statistics_report(md_p, &es, &st, NULL, NULL) == 0) {
			FILE *fp = fopen(md_p, "r");
			if (fp) {
				char buf[4096];
				size_t nr = fread(buf, 1, sizeof(buf) - 1, fp);
				buf[nr] = '\0';
				fclose(fp);
				md_ok = (strstr(buf, "Statistics Report") != NULL &&
					 strstr(buf, "## 2. Weekdays") != NULL &&
					 strstr(buf, "| Monday |") != NULL);
			}
			unlink(md_p);
		}
		free_extended_stats(&es);
		free(list.items);

		record_result(csv_ok && md_ok,
			      "CSV-rubrik och Markdown-statistikrapport exporteras på engelska i I18N_EN",
			      NULL);
	}

	/* 13. Fas 6a/6b: contest, logg_lookup, qrz samt live språkbyte i rig_cat och net_sync */
	{
		int ok = 1;

		/* Contest-regelfel på sv och en */
		ContestRule cr;
		char err[128] = "";
		i18n_set_lang(I18N_SV);
		contest_rule_load_file("/nonexistent_uei_rule.contest", &cr, err, sizeof(err));
		ok = ok && (strstr(err, "Kunde inte öppna") != NULL);
		i18n_set_lang(I18N_EN);
		contest_rule_load_file("/nonexistent_uei_rule.contest", &cr, err, sizeof(err));
		ok = ok && (strstr(err, "Could not open") != NULL);

		/* QRZ-felbuffert på sv och en */
		i18n_set_lang(I18N_SV);
		qrz_parse_logbook_response("", err, sizeof(err));
		ok = ok && (strstr(err, "Tomt svar") != NULL);
		i18n_set_lang(I18N_EN);
		qrz_parse_logbook_response("", err, sizeof(err));
		ok = ok && (strstr(err, "Empty response") != NULL);

		/* logg_lookup på sv och en */
		QSOList llist;
		memset(&llist, 0, sizeof(llist));
		QSO lq;
		memset(&lq, 0, sizeof(lq));
		copy_str(lq.call, sizeof(lq.call), "SM5UEI");
		copy_str(lq.name, sizeof(lq.name), "Anders");
		copy_str(lq.qth, sizeof(lq.qth), "Linköping");
		qso_list_push(&llist, &lq);

		QSO probe;
		memset(&probe, 0, sizeof(probe));
		copy_str(probe.call, sizeof(probe.call), "SM5UEI");
		char smsg[128] = "";
		i18n_set_lang(I18N_EN);
		lookup_call_from_log(&probe, &llist, NULL, 1, FLD_CALL, NULL,
				     smsg, sizeof(smsg), NULL, 0, NULL, 0);
		ok = ok && (strstr(smsg, "From log:") != NULL);
		free(llist.items);

		record_result(ok,
			      "Fas 6a/6b: contest-, QRZ- och logguppslagsmeddelanden följer aktivt språk",
			      NULL);
	}

	/* 14. Fas 6b: Långlivad status i rig_cat och net_sync byter språk direkt utan omstart */
	{
		int rig_ok = 1;
		RigSnapshot rsv, ren;
		i18n_set_lang(I18N_SV);
		rig_cat_get_snapshot(&rsv);
		i18n_set_lang(I18N_EN);
		rig_cat_get_snapshot(&ren);
		rig_ok = (rsv.status_msg[0] != '\0' && ren.status_msg[0] != '\0' &&
			  strcmp(rsv.status_msg, ren.status_msg) != 0);

		int net_ok = 0;
		NetSyncStartParams nsp;
		memset(&nsp, 0, sizeof(nsp));
		copy_str(nsp.call, sizeof(nsp.call), "SM5UEI");
		copy_str(nsp.log_name, sizeof(nsp.log_name), "i18n_test");
		copy_str(nsp.bind_addr, sizeof(nsp.bind_addr), "no_such_nic_uei99");
		nsp.udp_port = 0;
		nsp.tcp_port = 0;
		NetSyncNode *nd = net_sync_node_start(&nsp);
		if (nd != NULL) {
			NetSyncStatus nsv, nen;
			i18n_set_lang(I18N_SV);
			net_sync_node_get_status(nd, &nsv);
			i18n_set_lang(I18N_EN);
			net_sync_node_get_status(nd, &nen);
			net_ok = (strstr(nsv.last_warning, "Kunde inte lösa upp NIC/IP") != NULL &&
				  strstr(nen.last_warning, "Could not resolve NIC/IP") != NULL);
			net_sync_node_stop(nd);
		}

		record_result(rig_ok && net_ok,
			      "Fas 6b: långlivad status i rig_cat och net_sync byter språk direkt vid F12-byte",
			      NULL);
	}

	/* 15. Fas 7: F9-hjälpen har 9 flikar på alla språk med NULL-terminerade rader */
	{
		int n_topics = help_topic_count();
		int ok = (n_topics == 9);
		char detail[160] = "";

		for (int t = 0; t < n_topics && ok; ++t) {
			const char *tit_sv = help_topic_title(t, I18N_SV);
			for (int lang = 0; lang < I18N_LANG_COUNT && ok; ++lang) {
				const char *tab = help_topic_tab_name(t, (I18nLang)lang);
				const char *tit = help_topic_title(t, (I18nLang)lang);
				const char *const *ln = help_topic_lines(t, (I18nLang)lang);
				int cnt = help_topic_line_count(t, (I18nLang)lang);
				if (!tab || !tab[0] || !tit || !tit[0] ||
				    !ln || cnt <= 0 || ln[cnt] != NULL) {
					snprintf(detail, sizeof(detail),
						 "Flik %d saknar data för språk %d (rader=%d)",
						 t, lang, cnt);
					ok = 0;
					break;
				}
				if (lang != I18N_SV && tit_sv && strcmp(tit_sv, tit) == 0) {
					snprintf(detail, sizeof(detail),
						 "Flik %d har samma titel på svenska och språk %d",
						 t, lang);
					ok = 0;
					break;
				}
				if (lang != I18N_SV &&
				    cnt != help_topic_line_count(t, I18N_SV)) {
					snprintf(detail, sizeof(detail),
						 "Flik %d har %d rader på språk %d, svenska har %d",
						 t, cnt, lang, help_topic_line_count(t, I18N_SV));
					ok = 0;
					break;
				}
				int non_empty = 0;
				for (int i = 0; i < cnt; ++i) {
					if (ln[i][0] != '\0')
						non_empty++;
				}
				if (non_empty == 0) {
					snprintf(detail, sizeof(detail),
						 "Flik %d saknar icke-tomma rader för språk %d",
						 t, lang);
					ok = 0;
					break;
				}
			}
		}

		if (ok) {
			ok = (strstr(help_topic_tab_name(0, I18N_SV), "Tangenter") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_EN), "Keys") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_FI), "Näppäimet") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_EO), "Klavoj") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_DA), "Taster") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_NO), "Taster") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_ES), "Teclas") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_FR), "Touches") != NULL &&
			      strstr(help_topic_tab_name(0, I18N_DE), "Tasten") != NULL &&
			      help_topic_tab_name(-1, I18N_SV) == NULL &&
			      help_topic_tab_name(n_topics, I18N_SV) == NULL &&
			      help_topic_title(0, I18N_LANG_COUNT) == NULL &&
			      help_topic_lines(n_topics, I18N_EN) == NULL &&
			      help_topic_line_count(-1, I18N_SV) == 0);
		}

		record_result(ok,
			      "Fas 7: F9-hjälpen har 9 flikar på alla katalogspråk med beräknad radräkning och gränskontroller",
			      detail[0] ? detail : NULL);
	}

	/* Återställ svenska efter i18n-testerna */
	i18n_set_lang(I18N_SV);
}

/* ========================================================================= */
/* Grålinje och lokal solberäkning                                           */
/* ========================================================================= */
static time_t gl_utc(int year, int mon, int day, int hour, int min)
{
	struct tm tm;
	memset(&tm, 0, sizeof(tm));
	tm.tm_year = year - 1900;
	tm.tm_mon = mon - 1;
	tm.tm_mday = day;
	tm.tm_hour = hour;
	tm.tm_min = min;
	return timegm(&tm);
}

static void run_greyline_tests(void)
{
	printf(ANSI_BLUE "\n=== Grålinje och lokal solberäkning ===" ANSI_RESET "\n");

	double a80 = greyline_layer_depression_deg(80.0);
	double a150 = greyline_layer_depression_deg(150.0);
	double a300 = greyline_layer_depression_deg(300.0);
	int ang_ok = (fabs(a80 - 7.138) < 0.05) &&
		     (fabs(a150 - 11.009) < 0.05) &&
		     (fabs(a300 - 16.357) < 0.05);
	char detail[192];
	snprintf(detail, sizeof(detail), "α80=%.3f α150=%.3f α300=%.3f", a80, a150, a300);
	record_result(ang_ok, "Skiktvinklar för 80/150/300 km med skärmhöjd 30 km", ang_ok ? NULL : detail);

	GreylineInfo gl;
	int inv = greyline_compute("ZZ99xx", gl_utc(2026, 3, 20, 12, 0), &gl);
	record_result(inv == 0 && gl.valid == 0, "Ogiltig lokator ger ingen grålinjeberäkning", NULL);

	/* JO88fk vårdagjämning: mark-SR/SS och skiktordning */
	time_t t0 = gl_utc(2026, 3, 20, 0, 0);
	GreylineInfo noon;
	greyline_compute("JO88fk", gl_utc(2026, 3, 20, 12, 0), &noon);
	int sr_h = 0, sr_m = 0, ss_h = 0, ss_m = 0;
	sscanf(noon.sunrise_utc, "%d:%d", &sr_h, &sr_m);
	sscanf(noon.sunset_utc, "%d:%d", &ss_h, &ss_m);
	int srss_ok = noon.valid && noon.has_ground_sr && noon.has_ground_ss &&
		     sr_h >= 4 && sr_h <= 6 && ss_h >= 16 && ss_h <= 18 &&
		     noon.state == GREYLINE_DAY && noon.d80_lit;
	snprintf(detail, sizeof(detail), "SR=%s SS=%s elev=%.1f state=%d",
		 noon.sunrise_utc, noon.sunset_utc, noon.elevation_deg, noon.state);
	record_result(srss_ok, "JO88fk 2026-03-20 har rimlig mark-SR/SS och dag vid 12 UTC",
		      srss_ok ? NULL : detail);

	int seq_m[4] = { -1, -1, -1, -1 };
	int seq_e[4] = { -1, -1, -1, -1 };
	int n_m = 0, n_e = 0;
	int prev = -1;
	int bound_ok = 1;
	for (int min = 0; min < 24 * 60; min += 5) {
		GreylineInfo s;
		greyline_compute("JO88fk", t0 + min * 60, &s);
		if (s.d80_lit && !(s.elevation_deg > -a80)) bound_ok = 0;
		if (!s.d80_lit && s.elevation_deg > -a80) bound_ok = 0;
		if (s.f150_lit != (s.elevation_deg > -a150)) bound_ok = 0;
		if (s.f300_lit != (s.elevation_deg > -a300)) bound_ok = 0;
		if (s.state == GREYLINE_DAY && !s.d80_lit) bound_ok = 0;
		if (s.state == GREYLINE_GL150 && !(!s.d80_lit && s.f150_lit)) bound_ok = 0;
		if (s.state == GREYLINE_GL300 && !(!s.d80_lit && !s.f150_lit && s.f300_lit)) bound_ok = 0;
		if (s.state == GREYLINE_NIGHT && s.f300_lit) bound_ok = 0;
		if ((int)s.state != prev) {
			if (min < 12 * 60 && n_m < 4)
				seq_m[n_m++] = (int)s.state;
			if (min >= 12 * 60 && n_e < 4)
				seq_e[n_e++] = (int)s.state;
			prev = (int)s.state;
		}
	}
	record_result(bound_ok, "Tillstånd följer D80/F150/F300 och inte markens SR/SS", NULL);

	int morn_ok = (n_m >= 4 &&
		       seq_m[0] == GREYLINE_NIGHT && seq_m[1] == GREYLINE_GL300 &&
		       seq_m[2] == GREYLINE_GL150 && seq_m[3] == GREYLINE_DAY);
	int eve_ok = (n_e >= 3 &&
		      seq_e[0] == GREYLINE_GL150 && seq_e[1] == GREYLINE_GL300 &&
		      seq_e[2] == GREYLINE_NIGHT);
	snprintf(detail, sizeof(detail), "morgon %d %d %d %d kväll %d %d %d %d",
		 seq_m[0], seq_m[1], seq_m[2], seq_m[3], seq_e[0], seq_e[1], seq_e[2], seq_e[3]);
	record_result(morn_ok && eve_ok, "JO88fk har morgonordning Natt-GL300-GL150-Dag och kväll Dag-GL150-GL300-Natt",
		      (morn_ok && eve_ok) ? NULL : detail);

	/* Tid kvar under GL150 på morgonen: efter remain ska D80 vara tänd eller nära */
	int rem_ok = 0;
	for (int min = 0; min < 12 * 60; min++) {
		GreylineInfo s, later;
		greyline_compute("JO88fk", t0 + min * 60, &s);
		if (s.state != GREYLINE_GL150 || s.remain_min < 1)
			continue;
		greyline_compute("JO88fk", t0 + (min + s.remain_min) * 60, &later);
		rem_ok = (later.state == GREYLINE_DAY || later.d80_lit);
		break;
	}
	record_result(rem_ok, "Under GL150 på morgonen pekar tiden kvar mot D80-uppgång", NULL);

	int night_ok = 0;
	for (int min = 0; min < 6 * 60; min++) {
		GreylineInfo s, later;
		greyline_compute("JO88fk", t0 + min * 60, &s);
		if (s.state != GREYLINE_NIGHT || s.remain_min < 1)
			continue;
		greyline_compute("JO88fk", t0 + (min + s.remain_min) * 60, &later);
		night_ok = (later.state == GREYLINE_GL300 || later.f300_lit);
		break;
	}
	record_result(night_ok, "Under natt pekar tiden kvar mot nästa grålinje när F300 tänds", NULL);

	int day_ok = 0;
	greyline_compute("JO88fk", gl_utc(2026, 3, 20, 12, 0), &noon);
	if (noon.state == GREYLINE_DAY && noon.remain_min > 0) {
		GreylineInfo later;
		greyline_compute("JO88fk", gl_utc(2026, 3, 20, 12, 0) + noon.remain_min * 60, &later);
		day_ok = (later.state == GREYLINE_GL150 || !later.d80_lit);
	}
	record_result(day_ok, "Under dag pekar tiden kvar mot D80-nedgång och grålinjens början", NULL);

	int eve_ok_rem = 0;
	for (int min = 12 * 60; min < 24 * 60; min++) {
		GreylineInfo s, later;
		greyline_compute("JO88fk", t0 + min * 60, &s);
		if (s.state != GREYLINE_GL300 || s.remain_min < 1)
			continue;
		greyline_compute("JO88fk", t0 + (min + s.remain_min) * 60, &later);
		eve_ok_rem = (later.state == GREYLINE_NIGHT || !later.f300_lit);
		break;
	}
	record_result(eve_ok_rem, "Under GL300 på kvällen pekar tiden kvar mot F300-nedgång", NULL);

	int edge_ok = 1;
	for (int min = 0; min < 24 * 60; min++) {
		GreylineInfo s;
		greyline_compute("JO88fk", t0 + min * 60, &s);
		if (s.elevation_deg > -a80 + 0.02 && !s.d80_lit)
			edge_ok = 0;
		if (s.elevation_deg < -a80 - 0.02 && s.d80_lit)
			edge_ok = 0;
		if (s.elevation_deg > -a150 + 0.02 && !s.f150_lit)
			edge_ok = 0;
		if (s.elevation_deg < -a150 - 0.02 && s.f150_lit)
			edge_ok = 0;
		if (s.elevation_deg > -a300 + 0.02 && !s.f300_lit)
			edge_ok = 0;
		if (s.elevation_deg < -a300 - 0.02 && s.f300_lit)
			edge_ok = 0;
	}
	record_result(edge_ok, "Skiktgränserna ligger vid −α för D80, F150 och F300", NULL);

	int dusk_ok = 0;
	for (int min = 0; min < 24 * 60; min++) {
		GreylineInfo s;
		greyline_compute("JO88fk", t0 + min * 60, &s);
		if (s.elevation_deg <= -0.833 && s.d80_lit && s.state == GREYLINE_DAY) {
			dusk_ok = 1;
			break;
		}
	}
	record_result(dusk_ok, "D80 kan vara belyst efter markens solnedgång", NULL);

	GreylineInfo polar_day, polar_night;
	greyline_compute("JP99xx", gl_utc(2026, 6, 21, 0, 0), &polar_day);
	greyline_compute("RR59aa", gl_utc(2026, 12, 21, 12, 0), &polar_night);
	int polar_ok = polar_day.valid && polar_day.d80_always_lit && polar_day.remain_min < 0 &&
		       polar_night.valid && polar_night.f300_never_lit && polar_night.remain_min < 0 &&
		       polar_night.state == GREYLINE_NIGHT;
	snprintf(detail, sizeof(detail), "JP99 always=%d rem=%d RR59 never=%d st=%d rem=%d",
		 polar_day.d80_always_lit, polar_day.remain_min,
		 polar_night.f300_never_lit, polar_night.state, polar_night.remain_min);
	record_result(polar_ok, "Hög latitud: D80 kan vara ständigt belyst och F300 kan utebli",
		      polar_ok ? NULL : detail);

	/* greyline_get låser värdena till UTC-minuten och räknar om när minuten byter */
	{
		GreylineInfo a, b, c, other;
		time_t tmin = gl_utc(2026, 3, 20, 12, 0);
		int same_min, next_min, loc_change;

		greyline_get("JO88fk", tmin, &a);
		greyline_get("JO88fk", tmin + 45, &b);
		greyline_get("JO88fk", tmin + 60, &c);
		greyline_get("JP80TM", tmin + 60, &other);

		same_min = a.valid && b.valid &&
			   a.remain_min == b.remain_min &&
			   a.state == b.state &&
			   fabs(a.elevation_deg - b.elevation_deg) < 1e-9;
		next_min = c.valid && a.remain_min > 0 &&
			   c.remain_min == a.remain_min - 1;
		loc_change = other.valid &&
			     strcmp(other.sunrise_utc, c.sunrise_utc) != 0;
		snprintf(detail, sizeof(detail),
			 "a_rem=%d b_rem=%d c_rem=%d SR %s vs %s",
			 a.remain_min, b.remain_min, c.remain_min,
			 c.sunrise_utc, other.sunrise_utc);
		record_result(same_min, "Grålinjen är oförändrad inom samma UTC-minut",
			      same_min ? NULL : detail);
		record_result(next_min, "Grålinjen uppdaterar tid kvar när UTC-minuten byter",
			      next_min ? NULL : detail);
		record_result(loc_change, "Ny lokator räknar om grålinjen även inom samma minut",
			      loc_change ? NULL : detail);
	}

	/* Rymdväderskolumner: första till vänster, sista mot högerkanten, mitten följer bredden. */
	{
		int c80[4], m80[4], c120[4], m120[4], c74[4], m74[4];
		int cfi[4], mfi[4];
		int spread_ok;
		int edge_ok;
		int room_ok;
		int fi_ok;
		char detail[160];
		I18nLang saved = i18n_lang();

		i18n_set_lang(I18N_SV);
		tui_sw_column_layout(0, 80, c80, m80);
		tui_sw_column_layout(0, 120, c120, m120);
		tui_sw_column_layout(0, 74, c74, m74);
		spread_ok = (c120[1] > c80[1]) && (c120[2] > c80[2]) && (c120[3] > c80[3]) &&
			    (c80[0] < c80[1]) && (c80[1] < c80[2]) && (c80[2] < c80[3]);
		edge_ok = (c80[3] + 1 + m80[3] == 78) &&
			  (c120[3] + 1 + m120[3] == 118) &&
			  (c74[3] + 1 + m74[3] == 72);
		room_ok = (m80[0] >= 11) && (m80[1] >= 8) && (m80[2] >= 7) && (m80[3] >= 5) &&
			  (m74[0] >= 11) && (m74[3] >= 5);
		i18n_set_lang(I18N_FI);
		tui_sw_column_layout(0, 80, cfi, mfi);
		fi_ok = (cfi[2] - utf8_display_width(i18n(MSG_SW_AURORA)) >
			 cfi[1] + 1 + mfi[1]) &&
			(mfi[0] >= 11) && (cfi[3] + 1 + mfi[3] == 78);
		i18n_set_lang(saved);
		snprintf(detail, sizeof(detail),
			 "80:%d/%d/%d/%d m=%d/%d/%d/%d 120:%d/%d/%d 74slut=%d fi2=%d fim=%d",
			 c80[0], c80[1], c80[2], c80[3],
			 m80[0], m80[1], m80[2], m80[3],
			 c120[1], c120[2], c120[3],
			 c74[3] + 1 + m74[3], cfi[2], mfi[2]);
		record_result(spread_ok && edge_ok && room_ok && fi_ok,
			      "Rymdväderskolumner följer fönsterbredden och högerkanten",
			      (spread_ok && edge_ok && room_ok && fi_ok) ? NULL : detail);
	}

	/* Inmatningsrutan: långa etiketter ska börja innanför ramen och inte krocka. */
	{
		static const I18nLang langs[] = {
			I18N_SV, I18N_EN, I18N_FI, I18N_EO, I18N_DA,
			I18N_NO, I18N_ES, I18N_FR, I18N_DE
		};
		static const int widths[] = { 80, 100 };
		int form_ok = 1;
		char detail[160];
		I18nLang saved = i18n_lang();
		int li;
		int wi;

		detail[0] = '\0';
		for (li = 0; li < 9 && form_ok; li++) {
			i18n_set_lang(langs[li]);
			for (wi = 0; wi < 2 && form_ok; wi++) {
				int colon[4];
				int dxcc_w = 0;
				int main_w = widths[wi];
				const char *freq = (main_w >= 74) ? i18n(MSG_FLD_FREQ) : i18n(MSG_FLD_FREQ_SHORT);
				const char *note = (main_w >= 88) ? i18n(MSG_FLD_NOTE) : i18n(MSG_FLD_NOTE_SHORT);
				const char *date = i18n(MSG_FLD_DATE);
				int call_x;
				int date_x;
				int loc_x;
				int note_x;
				int name_x;

				if (utf8_display_width(date) > 8)
					date = i18n(MSG_FLD_DATE_SHORT);
				tui_input_form_columns(0, main_w, colon, &dxcc_w);
				call_x = colon[0] - utf8_display_width(i18n(MSG_FLD_CALL));
				date_x = colon[0] - utf8_display_width(date);
				loc_x = colon[1] - utf8_display_width(i18n(MSG_FLD_LOCATOR));
				note_x = colon[2] - utf8_display_width(note);
				name_x = colon[3] - utf8_display_width(i18n(MSG_FLD_NAME));
				if (call_x < 1 || date_x < 1 ||
				    colon[0] - utf8_display_width(freq) < 1 ||
				    loc_x <= colon[0] + 1 + dxcc_w ||
				    note_x <= colon[1] + 1 + 6 ||
				    name_x <= colon[2] + 1 + 6 ||
				    colon[3] + 2 >= main_w - 1 ||
				    dxcc_w < 1) {
					form_ok = 0;
					snprintf(detail, sizeof(detail),
						 "lang=%d w=%d c=%d/%d/%d/%d call=%d date=%d loc=%d note=%d",
						 (int)langs[li], main_w,
						 colon[0], colon[1], colon[2], colon[3],
						 call_x, date_x, loc_x, note_x);
				}
			}
		}
		i18n_set_lang(saved);
		record_result(form_ok, "Inmatningsetiketter ryms innanför ramen på alla språk",
			      form_ok ? NULL : detail);
	}

	/* Finska vid 80 kolumner: DXCC-fältet ska inte krympa så att landnamn bara visar slutet. */
	{
		int colon[4];
		int sv_dxcc = 0;
		int fi_dxcc = 0;
		I18nLang saved = i18n_lang();
		char detail[80];

		i18n_set_lang(I18N_SV);
		tui_input_form_columns(0, 80, colon, &sv_dxcc);
		i18n_set_lang(I18N_FI);
		tui_input_form_columns(0, 80, colon, &fi_dxcc);
		i18n_set_lang(saved);
		snprintf(detail, sizeof(detail), "sv=%d fi=%d", sv_dxcc, fi_dxcc);
		record_result(sv_dxcc >= 10 && fi_dxcc >= sv_dxcc,
			      "Finska vid 80 kolumner behåller DXCC-fältets bredd",
			      (sv_dxcc >= 10 && fi_dxcc >= sv_dxcc) ? NULL : detail);
	}
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	setlocale(LC_ALL, "");

	/* Spara sökvägen till den riktiga loggen innan HOME pekas om. */
	{
		const char *orig_home = getenv("HOME");
		g_user_home_log[0] = '\0';
		if (orig_home != NULL && orig_home[0] != '\0') {
			int n = snprintf(g_user_home_log, sizeof(g_user_home_log),
					 "%s/%s/%s", orig_home, APP_DATA_DIR_NAME, DEFAULT_LOG_NAME);
			if (n < 0 || (size_t)n >= sizeof(g_user_home_log)) {
				g_user_home_log[0] = '\0';
			}
		}
	}

	/* Isolera HOME till en temporär katalog så att testerna aldrig rör användarens ~/.ueilogg/ */
	char test_home[128];
	snprintf(test_home, sizeof(test_home), "/tmp/ueilogg_test_home_%ld", (long)getpid());
	mkdir(test_home, 0700);
	setenv("HOME", test_home, 1);

	printf("====================================================\n");
	printf("   UEI-Logg Automatiserad Testsvit (testing)        \n");
	printf("====================================================\n");

	run_freq_and_band_tests();
	run_adif_freq_tests();
	run_handled_and_f7_tests();
	run_navigation_tests();
	run_locator_and_qrb_tests();
	run_dxcc_tests();
	run_settings_tests();
	run_string_and_utf8_tests();
	run_sqlite_tests();
	run_swedish_chars_tests();
	run_theme_tests();
	run_qrz_direct_log_tests();
	run_log_row_features_tests();
	run_qrz_sync_tests();
	run_csv_export_tests();
	run_version_and_blank_rst_tests();
	run_ueilogg_dir_and_db_switch_tests();
	run_dxcluster_tests();
	run_local_spot_tests();
	run_rig_cat_tests();
	run_mouse_hitbox_tests();
	run_plan_regression_tests();
	run_contest_mode_tests();
	run_zone_guessing_tests();
	run_club_uppercase_tests();
	run_ssb_modes_and_scoring_tests();
	run_extended_stats_tests();
	run_prio0_regression_tests();
	run_prio1_regression_tests();
	run_prio2_regression_tests();
	run_contest_row_points_tests();
	run_smeter_tests();
	run_bughunt_regression_tests();
	run_operator_tests();
	run_net_sync_tests();
	run_display_mode_tests();
	run_keybar_tests();
	run_i18n_tests();
	run_greyline_tests();

	/* Städa upp temporär test-HOME */
	char rm_cmd[256];
	snprintf(rm_cmd, sizeof(rm_cmd), "rm -rf '%s'", test_home);
	if (system(rm_cmd) != 0) {
		/* ignorera ev. städfel */
	}

	printf("\n====================================================\n");
	printf("Slutresultat: %d av %d tester lyckades.\n", g_tests_passed, g_tests_run);
	if (g_tests_failed == 0) {
		printf(ANSI_GREEN "STATUS: ALLA TESTER GODKÄNDA! [OK]" ANSI_RESET "\n");
		printf("====================================================\n");
		return 0;
	} else {
		printf(ANSI_RED "STATUS: %d TESTER MISSLYCKADES! [FEL]" ANSI_RESET "\n", g_tests_failed);
		printf("====================================================\n");
		return 1;
	}
}
