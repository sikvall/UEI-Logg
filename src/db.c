/**
 * @file db.c
 * @brief Implementering av SQLite3-databaslagret för UEI-Logg (qsolog.sq3).
 */

#include "db.h"
#include "logg.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DB_BACKUP_COUNT 5

static sqlite3 *s_db = NULL;
static char s_db_path[PATH_MAX] = "";

static const char *SCHEMA_SQL =
	"PRAGMA journal_mode = WAL;\n"
	"PRAGMA synchronous = NORMAL;\n"
	"CREATE TABLE IF NOT EXISTS qsos (\n"
	"    id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
	"    call TEXT NOT NULL,\n"
	"    name TEXT,\n"
	"    qso_date TEXT NOT NULL,\n"
	"    time_utc TEXT NOT NULL,\n"
	"    gridsquare TEXT,\n"
	"    freq TEXT,\n"
	"    band TEXT,\n"
	"    mode TEXT,\n"
	"    rst_sent TEXT,\n"
	"    rst_rcvd TEXT,\n"
	"    qth TEXT,\n"
	"    dxcc TEXT,\n"
	"    comment TEXT,\n"
	"    distance TEXT,\n"
	"    handled INTEGER DEFAULT 0,\n"
	"    color INTEGER DEFAULT 0,\n"
	"    qrz_logid TEXT DEFAULT '',\n"
	"    stx TEXT DEFAULT '',\n"
	"    srx TEXT DEFAULT '',\n"
	"    cqz TEXT DEFAULT '',\n"
	"    ituz TEXT DEFAULT '',\n"
	"    contest_id TEXT DEFAULT ''\n"
	");\n"
	"CREATE INDEX IF NOT EXISTS idx_qsos_call ON qsos(call);\n"
	"CREATE INDEX IF NOT EXISTS idx_qsos_date_time ON qsos(qso_date, time_utc);\n"
	"CREATE INDEX IF NOT EXISTS idx_qsos_band ON qsos(band);\n"
	"CREATE INDEX IF NOT EXISTS idx_qsos_handled ON qsos(handled);\n"
	"CREATE TABLE IF NOT EXISTS contest_meta (\n"
	"    key TEXT PRIMARY KEY,\n"
	"    value TEXT NOT NULL\n"
	");\n";

/**
 * @brief Öppnar eller skapar en SQLite3-databas i WAL-läge, kör schemamigrering och UTF-8-sanering.
 * @param path Sökväg till .sq3-filen (eller NULL för standarddatabas).
 * @return 0 vid framgång, -1 vid fel.
 */
int db_open(const char *path)
{
	if (s_db != NULL) {
		db_close();
	}
	if (path == NULL || path[0] == '\0') {
		path = DEFAULT_LOG_FILE;
	}
	const char *app_dir = get_app_data_dir();
	if (strncmp(path, app_dir, strlen(app_dir)) == 0) {
		ensure_app_data_dir();
	}

	int rc = sqlite3_open(path, &s_db);
	if (rc != SQLITE_OK) {
		fprintf(stderr, "Kunde inte öppna SQLite3-databasen '%s': %s\n",
			path, sqlite3_errmsg(s_db));
		if (s_db != NULL) {
			sqlite3_close(s_db);
			s_db = NULL;
		}
		return -1;
	}

	sqlite3_busy_timeout(s_db, 5000);

	char *errmsg = NULL;
	rc = sqlite3_exec(s_db, SCHEMA_SQL, NULL, NULL, &errmsg);
	if (rc != SQLITE_OK) {
		fprintf(stderr, "Fel vid initiering av databasschema: %s\n",
			errmsg ? errmsg : "okänt fel");
		sqlite3_free(errmsg);
		sqlite3_close(s_db);
		s_db = NULL;
		return -1;
	}

	/* Säkerställ bakåtkompatibilitet för äldre databasfiler */
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN color INTEGER DEFAULT 0;", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN qrz_logid TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN stx TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN srx TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN cqz TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN ituz TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN contest_id TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN sort_order INTEGER DEFAULT 0;", NULL, NULL, NULL);

	/* Sanera UTF-8 endast en gång per databas (undvik full-tabell skrivlås vid varje uppstart) */
	char utf8_done[16] = "";
	if (db_get_meta("utf8_sanitized_v2", utf8_done, sizeof(utf8_done)) != 1 ||
	    strcmp(utf8_done, "1") != 0) {
		if (db_sanitize_all_utf8() >= 0) {
			(void)db_set_meta("utf8_sanitized_v2", "1");
		}
	}

	copy_str(s_db_path, sizeof(s_db_path), path);
	return 0;
}

/**
 * @brief Stänger aktiv SQLite3-databasanslutning.
 */
void db_close(void)
{
	if (s_db != NULL) {
		sqlite3_close(s_db);
		s_db = NULL;
	}
	s_db_path[0] = '\0';
}

/**
 * @brief Skapar en WAL-säker backup av aktiv SQLite3-databas via SQLite Online Backup API
 * och roterar upp till 5 versioner (.1 .. .5).
 */
int db_backup_rotate(const char *db_path)
{
	if (s_db == NULL) return -1;
	const char *target = (db_path != NULL && db_path[0] != '\0') ? db_path : s_db_path;
	if (target == NULL || target[0] == '\0') return -1;

	char tmp_path[PATH_MAX];
	int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.bak.tmp.%ld", target, (long)getpid());
	if (tn < 0 || tn >= (int)sizeof(tmp_path)) return -1;
	unlink(tmp_path);

	sqlite3 *dst_db = NULL;
	if (sqlite3_open(tmp_path, &dst_db) != SQLITE_OK) {
		if (dst_db != NULL) sqlite3_close(dst_db);
		unlink(tmp_path);
		return -1;
	}

	sqlite3_backup *bak = sqlite3_backup_init(dst_db, "main", s_db, "main");
	if (bak == NULL) {
		sqlite3_close(dst_db);
		unlink(tmp_path);
		return -1;
	}

	int step_rc = SQLITE_OK;
	for (int tries = 0; tries < 40; ++tries) {
		step_rc = sqlite3_backup_step(bak, -1);
		if (step_rc == SQLITE_BUSY || step_rc == SQLITE_LOCKED) {
			sqlite3_sleep(50);
			continue;
		}
		break;
	}
	int fin_rc = sqlite3_backup_finish(bak);
	int close_rc = sqlite3_close(dst_db);
	if (step_rc != SQLITE_DONE || fin_rc != SQLITE_OK || close_rc != SQLITE_OK) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(tmp_path, 0600);

	/* Rotera befintliga backuper: .4 -> .5, .3 -> .4, .2 -> .3, .1 -> .2 */
	char src_path[PATH_MAX];
	char dst_path[PATH_MAX];
	for (int i = DB_BACKUP_COUNT - 1; i >= 1; --i) {
		int a = snprintf(src_path, sizeof(src_path), "%s.%d", target, i);
		int b = snprintf(dst_path, sizeof(dst_path), "%s.%d", target, i + 1);
		if (a < 0 || a >= (int)sizeof(src_path) ||
		    b < 0 || b >= (int)sizeof(dst_path)) {
			continue;
		}
		if (access(src_path, F_OK) == 0) {
			(void)rename(src_path, dst_path);
		}
	}

	/* Radera eventuell övertalig .6-fil om den skapats externt */
	int n6 = snprintf(dst_path, sizeof(dst_path), "%s.%d", target, DB_BACKUP_COUNT + 1);
	if (n6 > 0 && n6 < (int)sizeof(dst_path)) {
		unlink(dst_path);
	}

	int n1 = snprintf(dst_path, sizeof(dst_path), "%s.1", target);
	if (n1 < 0 || n1 >= (int)sizeof(dst_path)) {
		unlink(tmp_path);
		return -1;
	}
	if (rename(tmp_path, dst_path) != 0) {
		unlink(tmp_path);
		return -1;
	}
	(void)chmod(dst_path, 0600);
	return 0;
}

/**
 * @brief Hämtar ett sparat nyckel/värde-par ur databasens contest_meta-tabell.
 */
int db_get_meta(const char *key, char *out, size_t out_sz)
{
	if (out && out_sz > 0) out[0] = '\0';
	if (s_db == NULL || key == NULL || key[0] == '\0') return -1;

	const char *sql = "SELECT value FROM contest_meta WHERE key = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
	sqlite3_bind_text(stmt, 1, key, -1, SQLITE_TRANSIENT);

	int step_rc = sqlite3_step(stmt);
	int found = -1;
	if (step_rc == SQLITE_ROW) {
		const unsigned char *val = sqlite3_column_text(stmt, 0);
		if (val && out && out_sz > 0) {
			copy_str(out, out_sz, (const char *)val);
		}
		found = 1;
	} else if (step_rc == SQLITE_DONE) {
		found = 0;
	}
	sqlite3_finalize(stmt);
	return found;
}

/**
 * @brief Sparar eller uppdaterar ett nyckel/värde-par i databasens contest_meta-tabell.
 */
int db_set_meta(const char *key, const char *value)
{
	if (s_db == NULL || key == NULL || key[0] == '\0') return -1;

	const char *sql = "INSERT OR REPLACE INTO contest_meta (key, value) VALUES (?, ?);";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
	sqlite3_bind_text(stmt, 1, key, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, value ? value : "", -1, SQLITE_TRANSIENT);

	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Returnerar 1 om en SQLite3-databas för närvarande är öppen, annars 0.
 */
int db_is_open(void)
{
	return (s_db != NULL);
}

/**
 * @brief Returnerar råpekare till aktivt sqlite3-handtag (eller NULL om stängd).
 */
sqlite3 *db_get_handle(void)
{
	return s_db;
}

/**
 * @brief Läser en textkolumn från ett sqlite3_stmt och sanerar den till giltig UTF-8.
 */
static void read_column_text(sqlite3_stmt *stmt, int col, char *dest, size_t dest_sz)
{
	const unsigned char *text = sqlite3_column_text(stmt, col);
	if (text != NULL) {
		sanitize_to_utf8((const char *)text, dest, dest_sz);
	} else {
		if (dest_sz > 0) dest[0] = '\0';
	}
}

/**
 * @brief Laddar samtliga QSO-poster från databasen i kronologisk ordning till listan.
 * @return Antal inlästa poster, eller -1 vid fel.
 */
int db_load_all_qsos(QSOList *list)
{
	if (s_db == NULL || list == NULL) return -1;

	list->count = 0;

	const char *sql =
		"SELECT id, call, name, qso_date, time_utc, gridsquare, freq, band, mode, "
		"rst_sent, rst_rcvd, qth, dxcc, comment, distance, handled, color, qrz_logid, "
		"stx, srx, cqz, ituz, contest_id "
		"FROM qsos ORDER BY CASE WHEN sort_order > 0 THEN 0 ELSE 1 END, sort_order ASC, qso_date ASC, time_utc ASC, id ASC;";

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		fprintf(stderr, "Fel vid prepare i db_load_all_qsos: %s\n", sqlite3_errmsg(s_db));
		return -1;
	}

	int step_rc;
	while ((step_rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		QSO q;
		memset(&q, 0, sizeof(q));
		q.id = sqlite3_column_int64(stmt, 0);
		read_column_text(stmt, 1, q.call, sizeof(q.call));
		read_column_text(stmt, 2, q.name, sizeof(q.name));
		read_column_text(stmt, 3, q.date, sizeof(q.date));
		read_column_text(stmt, 4, q.time_utc, sizeof(q.time_utc));
		if (q.date[0] != '\0') format_date_yyyy_mm_dd(q.date, q.date, sizeof(q.date));
		if (q.time_utc[0] != '\0') format_time_hh_mm(q.time_utc, q.time_utc, sizeof(q.time_utc));
		read_column_text(stmt, 5, q.gridsquare, sizeof(q.gridsquare));
		read_column_text(stmt, 6, q.freq, sizeof(q.freq));
		read_column_text(stmt, 7, q.band, sizeof(q.band));
		read_column_text(stmt, 8, q.mode, sizeof(q.mode));
		read_column_text(stmt, 9, q.rst_sent, sizeof(q.rst_sent));
		read_column_text(stmt, 10, q.rst_rcvd, sizeof(q.rst_rcvd));
		read_column_text(stmt, 11, q.qth, sizeof(q.qth));
		read_column_text(stmt, 12, q.dxcc, sizeof(q.dxcc));
		read_column_text(stmt, 13, q.comment, sizeof(q.comment));
		read_column_text(stmt, 14, q.distance, sizeof(q.distance));
		q.handled = sqlite3_column_int(stmt, 15);
		q.color = sqlite3_column_int(stmt, 16);
		read_column_text(stmt, 17, q.qrz_logid, sizeof(q.qrz_logid));
		read_column_text(stmt, 18, q.stx, sizeof(q.stx));
		read_column_text(stmt, 19, q.srx, sizeof(q.srx));
		read_column_text(stmt, 20, q.cqz, sizeof(q.cqz));
		read_column_text(stmt, 21, q.ituz, sizeof(q.ituz));
		read_column_text(stmt, 22, q.contest_id, sizeof(q.contest_id));
		q.marked = 0;

		qso_list_push(list, &q);
	}

	sqlite3_finalize(stmt);
	if (step_rc != SQLITE_DONE) {
		return -1;
	}
	return (int)list->count;
}

static const char *INSERT_SQL =
	"INSERT INTO qsos (call, name, qso_date, time_utc, gridsquare, freq, band, mode, "
	"rst_sent, rst_rcvd, qth, dxcc, comment, distance, handled, color, qrz_logid, "
	"stx, srx, cqz, ituz, contest_id) "
	"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

/**
 * @brief Binder alla 22 QSO-fält till ett förberett INSERT/UPDATE-uttryck med UTF-8-sanering.
 */
static int bind_qso_params(sqlite3_stmt *stmt, const QSO *qso)
{
	char s_call[64], s_name[128], s_qth[128], s_comm[512], s_dxcc[128], s_grid[32];
	char s_date[16], s_time[16], s_stx[128], s_srx[128], s_cid[128];
	sanitize_to_utf8(qso->call, s_call, sizeof(s_call));
	sanitize_to_utf8(qso->name, s_name, sizeof(s_name));
	sanitize_to_utf8(qso->qth, s_qth, sizeof(s_qth));
	sanitize_to_utf8(qso->comment, s_comm, sizeof(s_comm));
	sanitize_to_utf8(qso->dxcc, s_dxcc, sizeof(s_dxcc));
	sanitize_to_utf8(qso->gridsquare, s_grid, sizeof(s_grid));
	sanitize_to_utf8(qso->stx, s_stx, sizeof(s_stx));
	sanitize_to_utf8(qso->srx, s_srx, sizeof(s_srx));
	sanitize_to_utf8(qso->contest_id, s_cid, sizeof(s_cid));
	format_date_yyyy_mm_dd(qso->date, s_date, sizeof(s_date));
	format_time_hh_mm(qso->time_utc, s_time, sizeof(s_time));

	sqlite3_bind_text(stmt, 1, s_call, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, s_name, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 3, s_date, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 4, s_time, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 5, s_grid, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 6, qso->freq, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 7, qso->band, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 8, qso->mode, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 9, qso->rst_sent, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 10, qso->rst_rcvd, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 11, s_qth, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 12, s_dxcc, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 13, s_comm, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 14, qso->distance, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 15, qso->handled);
	sqlite3_bind_int(stmt, 16, qso->color);
	sqlite3_bind_text(stmt, 17, qso->qrz_logid, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 18, s_stx, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 19, s_srx, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 20, qso->cqz, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 21, qso->ituz, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 22, s_cid, -1, SQLITE_TRANSIENT);
	return SQLITE_OK;
}

/**
 * @brief Infogar ett nytt QSO i databasen och skriver tillbaka tilldelat id i qso->id.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_insert_qso(QSO *qso)
{
	if (s_db == NULL || qso == NULL) return -1;

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, INSERT_SQL, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		fprintf(stderr, "Fel vid prepare i db_insert_qso: %s\n", sqlite3_errmsg(s_db));
		return -1;
	}

	bind_qso_params(stmt, qso);

	rc = sqlite3_step(stmt);
	if (rc != SQLITE_DONE) {
		fprintf(stderr, "Fel vid insert i db_insert_qso: %s\n", sqlite3_errmsg(s_db));
		sqlite3_finalize(stmt);
		return -1;
	}

	qso->id = sqlite3_last_insert_rowid(s_db);
	sqlite3_finalize(stmt);

	/* Om anpassad radordning används (sort_order > 0), lägg nya QSO:n sist i ordningen */
	sqlite3_stmt *ord_stmt = NULL;
	if (sqlite3_prepare_v2(s_db,
			       "UPDATE qsos SET sort_order = (SELECT MAX(sort_order) + 1 FROM qsos) "
			       "WHERE id = ? AND EXISTS (SELECT 1 FROM qsos WHERE sort_order > 0);",
			       -1, &ord_stmt, NULL) == SQLITE_OK) {
		sqlite3_bind_int64(ord_stmt, 1, qso->id);
		(void)sqlite3_step(ord_stmt);
		sqlite3_finalize(ord_stmt);
	}
	return 0;
}

/**
 * @brief Uppdaterar ett befintligt QSO i databasen utifrån qso->id.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_update_qso(const QSO *qso)
{
	if (s_db == NULL || qso == NULL || qso->id <= 0) return -1;

	const char *sql =
		"UPDATE qsos SET call=?, name=?, qso_date=?, time_utc=?, gridsquare=?, "
		"freq=?, band=?, mode=?, rst_sent=?, rst_rcvd=?, qth=?, dxcc=?, comment=?, "
		"distance=?, handled=?, color=?, qrz_logid=?, stx=?, srx=?, cqz=?, ituz=?, "
		"contest_id=? WHERE id=?;";

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		fprintf(stderr, "Fel vid prepare i db_update_qso: %s\n", sqlite3_errmsg(s_db));
		return -1;
	}

	bind_qso_params(stmt, qso);
	sqlite3_bind_int64(stmt, 23, qso->id);

	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Raderar ett enskilt QSO utifrån primärnyckeln id.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_delete_qso(int64_t id)
{
	if (s_db == NULL || id <= 0) return -1;

	const char *sql = "DELETE FROM qsos WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) return -1;

	sqlite3_bind_int64(stmt, 1, id);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Raderar samtliga markerade QSO-poster atomärt i en transaktion.
 * @return Antal raderade poster, eller -1 vid fel (med ROLLBACK).
 */
int db_delete_marked(const QSOList *list)
{
	if (s_db == NULL || list == NULL) return -1;

	if (sqlite3_exec(s_db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
		return -1;
	}

	const char *sql = "DELETE FROM qsos WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}

	int del_cnt = 0;
	for (size_t i = 0; i < list->count; ++i) {
		if (list->items[i].marked && list->items[i].id > 0) {
			sqlite3_reset(stmt);
			sqlite3_bind_int64(stmt, 1, list->items[i].id);
			if (sqlite3_step(stmt) != SQLITE_DONE) {
				sqlite3_finalize(stmt);
				sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
				return -1;
			}
			del_cnt++;
		}
	}

	sqlite3_finalize(stmt);
	if (sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}
	return del_cnt;
}

/**
 * @brief Sätter hanterad-flaggan (handled) för ett enskilt QSO.
 */
int db_set_handled(int64_t id, int handled)
{
	if (s_db == NULL || id <= 0) return -1;

	const char *sql = "UPDATE qsos SET handled = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_int(stmt, 1, handled ? 1 : 0);
	sqlite3_bind_int64(stmt, 2, id);

	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Sätter radfärgskoden (0..3) för ett enskilt QSO.
 */
int db_set_color(int64_t id, int color)
{
	if (s_db == NULL || id <= 0) return -1;

	const char *sql = "UPDATE qsos SET color = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_int(stmt, 1, color);
	sqlite3_bind_int64(stmt, 2, id);

	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Nollställer radfärgskoden (color = 0) för samtliga QSO:n i databasen.
 */
int db_clear_all_colors(void)
{
	if (s_db == NULL) return -1;
	return (sqlite3_exec(s_db, "UPDATE qsos SET color = 0 WHERE color != 0;",
			     NULL, NULL, NULL) == SQLITE_OK) ? 0 : -1;
}

/**
 * @brief Sparar eller rensar QRZ.COM-logg-ID (qrz_logid) för ett enskilt QSO.
 */
int db_set_qrz_logid(int64_t id, const char *logid)
{
	if (s_db == NULL || id <= 0) return -1;

	const char *sql = "UPDATE qsos SET qrz_logid = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_text(stmt, 1, logid ? logid : "", -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 2, id);

	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Sätter hanterad-flaggan på samtliga QSO-poster i databasen.
 * @return Antal påverkade rader, eller -1 vid fel.
 */
int db_set_all_handled(int handled)
{
	if (s_db == NULL) return -1;

	const char *sql = "UPDATE qsos SET handled = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_int(stmt, 1, handled ? 1 : 0);

	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (rc == SQLITE_DONE) {
		return sqlite3_changes(s_db);
	}
	return -1;
}

/**
 * @brief Raderar samtliga QSO-poster i databasen och kör VACUUM.
 */
int db_clear_all_qsos(void)
{
	if (s_db == NULL) return -1;

	char *errmsg = NULL;
	int rc = sqlite3_exec(s_db, "DELETE FROM qsos;", NULL, NULL, &errmsg);
	if (rc != SQLITE_OK) {
		if (errmsg) sqlite3_free(errmsg);
		return -1;
	}
	sqlite3_exec(s_db, "VACUUM;", NULL, NULL, NULL);
	return 0;
}

/**
 * @brief Infogar en hel array av QSO-poster atomärt i en enda transaktion.
 * @return Antal infogade poster, eller -1 vid fel (med ROLLBACK).
 */
int db_batch_insert(QSO *qsos, size_t count)
{
	if (s_db == NULL) return -1;
	if (count == 0) return 0;
	if (qsos == NULL) return -1;

	if (sqlite3_exec(s_db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
		return -1;
	}

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, INSERT_SQL, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}

	int64_t *new_ids = (int64_t *)malloc(count * sizeof(int64_t));
	if (new_ids == NULL) {
		sqlite3_finalize(stmt);
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}

	int inserted = 0;
	for (size_t i = 0; i < count; ++i) {
		sqlite3_reset(stmt);
		bind_qso_params(stmt, &qsos[i]);
		if (sqlite3_step(stmt) != SQLITE_DONE) {
			free(new_ids);
			sqlite3_finalize(stmt);
			sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
			return -1;
		}
		new_ids[i] = sqlite3_last_insert_rowid(s_db);
		inserted++;
	}

	sqlite3_finalize(stmt);
	if (sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
		free(new_ids);
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}
	for (size_t i = 0; i < count; ++i) {
		qsos[i].id = new_ids[i];
	}
	free(new_ids);
	return inserted;
}

/**
 * @brief Ersätter samtliga poster i qsos-tabellen atomärt inom en enda transaktion.
 * @return Antal infogade poster, eller -1 vid fel (med ROLLBACK).
 */
int db_replace_all_qsos(QSO *qsos, size_t count)
{
	if (s_db == NULL) return -1;
	if (count > 0 && qsos == NULL) return -1;

	if (sqlite3_exec(s_db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
		return -1;
	}
	if (sqlite3_exec(s_db, "DELETE FROM qsos;", NULL, NULL, NULL) != SQLITE_OK) {
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}

	int inserted = 0;
	int64_t *new_ids = NULL;
	if (count > 0) {
		new_ids = (int64_t *)malloc(count * sizeof(int64_t));
		if (new_ids == NULL) {
			sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
			return -1;
		}
		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(s_db, INSERT_SQL, -1, &stmt, NULL) != SQLITE_OK) {
			free(new_ids);
			sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
			return -1;
		}
		for (size_t i = 0; i < count; ++i) {
			sqlite3_reset(stmt);
			bind_qso_params(stmt, &qsos[i]);
			if (sqlite3_step(stmt) != SQLITE_DONE) {
				free(new_ids);
				sqlite3_finalize(stmt);
				sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
				return -1;
			}
			new_ids[i] = sqlite3_last_insert_rowid(s_db);
			inserted++;
		}
		sqlite3_finalize(stmt);
	}

	if (sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
		free(new_ids);
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}
	if (new_ids != NULL) {
		for (size_t i = 0; i < count; ++i) {
			qsos[i].id = new_ids[i];
		}
		free(new_ids);
	}
	return inserted;
}

/**
 * @brief Returnerar totalt antal QSO-poster i aktiv databas, eller -1 vid fel.
 */
int db_count_qsos(void)
{
	if (s_db == NULL) return -1;

	const char *sql = "SELECT COUNT(*) FROM qsos;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	int count = -1;
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		count = sqlite3_column_int(stmt, 0);
	}
	sqlite3_finalize(stmt);
	return count;
}

/**
 * @brief Utför engångsmigrering från en äldre ADIF-fil till en tom SQLite3-databas.
 * @return Antal migrerade poster, 0 om inget behövde migreras, eller -1 vid fel.
 */
int db_migrate_from_adif(const char *adif_path, const StationSettings *st)
{
	if (s_db == NULL || adif_path == NULL || adif_path[0] == '\0') return 0;

	/* Kontrollera om ADIF-filen faktiskt finns */
	FILE *fp = fopen(adif_path, "r");
	if (fp == NULL) {
		return 0; /* Ingen fil att migrera från */
	}
	fclose(fp);

	/* Kontrollera om databasen redan innehåller poster (eller vid databasfel) */
	int existing_cnt = db_count_qsos();
	if (existing_cnt != 0) {
		return (existing_cnt < 0) ? -1 : 0;
	}

	/* Läs in alla poster från ADIF-filen */
	QSOList adif_list = {NULL, 0, 0};
	load_qsos_from_adif(adif_path, &adif_list);

	if (adif_list.count == 0) {
		if (adif_list.items) free(adif_list.items);
		return 0;
	}

	(void)st;
	int migrated = db_batch_insert(adif_list.items, adif_list.count);

	if (adif_list.items) {
		free(adif_list.items);
	}

	return migrated;
}

/**
 * @brief Skannar alla textfält i databasen och reparerar eventuella Latin-1/ogiltiga UTF-8-sekvenser.
 * @return Antal uppdaterade rader, eller -1 vid fel.
 */
int db_sanitize_all_utf8(void)
{
	if (s_db == NULL) return -1;

	const char *sel_sql = "SELECT id, call, name, qth, comment, dxcc, gridsquare, stx, srx, contest_id FROM qsos;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sel_sql, -1, &stmt, NULL) != SQLITE_OK) {
		return -1;
	}

	const char *upd_sql =
		"UPDATE qsos SET call=?, name=?, qth=?, comment=?, dxcc=?, gridsquare=?, stx=?, srx=?, contest_id=? WHERE id=?;";
	sqlite3_stmt *upd_stmt = NULL;
	if (sqlite3_prepare_v2(s_db, upd_sql, -1, &upd_stmt, NULL) != SQLITE_OK) {
		sqlite3_finalize(stmt);
		return -1;
	}

	if (sqlite3_exec(s_db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
		sqlite3_finalize(upd_stmt);
		sqlite3_finalize(stmt);
		return -1;
	}

	int updated_rows = 0;
	int step_rc;
	while ((step_rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		int64_t id = sqlite3_column_int64(stmt, 0);
		const char *c_call = (const char *)sqlite3_column_text(stmt, 1);
		const char *c_name = (const char *)sqlite3_column_text(stmt, 2);
		const char *c_qth  = (const char *)sqlite3_column_text(stmt, 3);
		const char *c_comm = (const char *)sqlite3_column_text(stmt, 4);
		const char *c_dxcc = (const char *)sqlite3_column_text(stmt, 5);
		const char *c_grid = (const char *)sqlite3_column_text(stmt, 6);
		const char *c_stx  = (const char *)sqlite3_column_text(stmt, 7);
		const char *c_srx  = (const char *)sqlite3_column_text(stmt, 8);
		const char *c_cid  = (const char *)sqlite3_column_text(stmt, 9);

		char s_call[64], s_name[128], s_qth[128], s_comm[512], s_dxcc[128], s_grid[32];
		char s_stx[128], s_srx[128], s_cid[128];
		sanitize_to_utf8(c_call ? c_call : "", s_call, sizeof(s_call));
		sanitize_to_utf8(c_name ? c_name : "", s_name, sizeof(s_name));
		sanitize_to_utf8(c_qth  ? c_qth  : "", s_qth,  sizeof(s_qth));
		sanitize_to_utf8(c_comm ? c_comm : "", s_comm, sizeof(s_comm));
		sanitize_to_utf8(c_dxcc ? c_dxcc : "", s_dxcc, sizeof(s_dxcc));
		sanitize_to_utf8(c_grid ? c_grid : "", s_grid, sizeof(s_grid));
		sanitize_to_utf8(c_stx  ? c_stx  : "", s_stx,  sizeof(s_stx));
		sanitize_to_utf8(c_srx  ? c_srx  : "", s_srx,  sizeof(s_srx));
		sanitize_to_utf8(c_cid  ? c_cid  : "", s_cid,  sizeof(s_cid));

		if ((c_call && strcmp(c_call, s_call) != 0) ||
		    (c_name && strcmp(c_name, s_name) != 0) ||
		    (c_qth  && strcmp(c_qth,  s_qth)  != 0) ||
		    (c_comm && strcmp(c_comm, s_comm) != 0) ||
		    (c_dxcc && strcmp(c_dxcc, s_dxcc) != 0) ||
		    (c_grid && strcmp(c_grid, s_grid) != 0) ||
		    (c_stx  && strcmp(c_stx,  s_stx)  != 0) ||
		    (c_srx  && strcmp(c_srx,  s_srx)  != 0) ||
		    (c_cid  && strcmp(c_cid,  s_cid)  != 0)) {
			sqlite3_reset(upd_stmt);
			sqlite3_bind_text(upd_stmt, 1, s_call, -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 2, s_name, -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 3, s_qth,  -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 4, s_comm, -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 5, s_dxcc, -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 6, s_grid, -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 7, s_stx,  -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 8, s_srx,  -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(upd_stmt, 9, s_cid,  -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(upd_stmt, 10, id);
			if (sqlite3_step(upd_stmt) != SQLITE_DONE) {
				sqlite3_finalize(upd_stmt);
				sqlite3_finalize(stmt);
				sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
				return -1;
			}
			updated_rows++;
		}
	}

	sqlite3_finalize(upd_stmt);
	sqlite3_finalize(stmt);
	if (step_rc != SQLITE_DONE || sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}

	return updated_rows;
}

int db_begin_transaction(void)
{
	if (s_db == NULL) return -1;
	return (sqlite3_exec(s_db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) == SQLITE_OK) ? 0 : -1;
}

int db_commit_transaction(void)
{
	if (s_db == NULL) return -1;
	return (sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK) ? 0 : -1;
}

int db_rollback_transaction(void)
{
	if (s_db == NULL) return -1;
	return (sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL) == SQLITE_OK) ? 0 : -1;
}

int db_update_distance(int64_t id, const char *distance)
{
	if (s_db == NULL || id <= 0) return -1;
	const char *sql = "UPDATE qsos SET distance = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
	sqlite3_bind_text(stmt, 1, distance ? distance : "", -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 2, id);
	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

int db_save_qso_order(const QSOList *list)
{
	if (s_db == NULL || list == NULL) return -1;
	if (db_begin_transaction() != 0) return -1;

	const char *sql = "UPDATE qsos SET sort_order = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
		db_rollback_transaction();
		return -1;
	}

	for (size_t i = 0; i < list->count; ++i) {
		if (list->items[i].id <= 0) continue;
		sqlite3_reset(stmt);
		sqlite3_bind_int64(stmt, 1, (int64_t)(i + 1));
		sqlite3_bind_int64(stmt, 2, list->items[i].id);
		if (sqlite3_step(stmt) != SQLITE_DONE) {
			sqlite3_finalize(stmt);
			db_rollback_transaction();
			return -1;
		}
	}
	sqlite3_finalize(stmt);
	if (db_commit_transaction() != 0) {
		db_rollback_transaction();
		return -1;
	}
	return 0;
}
