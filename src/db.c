/**
 * @file db.c
 * @brief Implementering av SQLite3-databaslagret för UEI-Logg (qsolog.sq3).
 */

#include "db.h"
#include "i18n.h"
#include "logg.h"
#include "net_sync.h"
#include "util.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DB_BACKUP_COUNT   5
#define DB_MAX_NODE_SLOTS 32

static sqlite3 *s_db = NULL;
static char s_db_path[PATH_MAX] = "";
static int64_t s_last_data_version = -1;

static int db_deduplicate_qsos(void);

/**
 * @brief Kontrollerar om en befintlig fil får öppnas som SQLite.
 *        Saknad fil och tom fil får skapas. Icke-SQLite lämnas orörd.
 * @return 1 om öppning får ske, annars 0.
 */
static int db_path_is_openable_sqlite(const char *path)
{
	struct stat st;
	if (path == NULL || path[0] == '\0') return 0;
	if (stat(path, &st) != 0) {
		return 1;
	}
	if (!S_ISREG(st.st_mode)) {
		return 0;
	}
	if (st.st_size == 0) {
		return 1;
	}
	FILE *fp = fopen(path, "rb");
	if (fp == NULL) return 0;
	unsigned char mag[16];
	size_t n = fread(mag, 1, sizeof(mag), fp);
	fclose(fp);
	return (n == sizeof(mag) &&
		memcmp(mag, "SQLite format 3", 15) == 0 &&
		mag[15] == '\0');
}

static int64_t db_read_data_version(void)
{
	if (s_db == NULL) return -1;
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, "PRAGMA data_version;", -1, &stmt, NULL) != SQLITE_OK) {
		return -1;
	}
	int64_t ver = -1;
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		ver = sqlite3_column_int64(stmt, 0);
	}
	sqlite3_finalize(stmt);
	return ver;
}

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
	"    contest_id TEXT DEFAULT '',\n"
	"    operator TEXT DEFAULT '',\n"
	"    sync_uuid TEXT DEFAULT '',\n"
	"    sync_rev INTEGER DEFAULT 1,\n"
	"    sync_deleted INTEGER DEFAULT 0,\n"
	"    sync_updated_ms INTEGER DEFAULT 0,\n"
	"    sync_origin TEXT DEFAULT ''\n"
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

	if (!db_path_is_openable_sqlite(path)) {
		fprintf(stderr, i18n(MSG_DB_ERR_NOT_SQLITE), path);
		return -1;
	}

	int rc = sqlite3_open(path, &s_db);
	if (rc != SQLITE_OK) {
		fprintf(stderr, i18n(MSG_DB_ERR_OPEN),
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
		fprintf(stderr, i18n(MSG_DB_ERR_SCHEMA),
			errmsg ? errmsg : i18n(MSG_DB_ERR_UNKNOWN));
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
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN operator TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "CREATE INDEX IF NOT EXISTS idx_qsos_operator ON qsos(operator);", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN sync_uuid TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN sync_rev INTEGER DEFAULT 1;", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN sync_deleted INTEGER DEFAULT 0;", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN sync_updated_ms INTEGER DEFAULT 0;", NULL, NULL, NULL);
	sqlite3_exec(s_db, "ALTER TABLE qsos ADD COLUMN sync_origin TEXT DEFAULT '';", NULL, NULL, NULL);
	sqlite3_exec(s_db, "CREATE UNIQUE INDEX IF NOT EXISTS idx_qsos_sync_uuid ON qsos(sync_uuid) WHERE sync_uuid != '';", NULL, NULL, NULL);

	/* Sanera UTF-8 endast en gång per databas (undvik full-tabell skrivlås vid varje uppstart) */
	char utf8_done[16] = "";
	if (db_get_meta("utf8_sanitized_v2", utf8_done, sizeof(utf8_done)) != 1 ||
	    strcmp(utf8_done, "1") != 0) {
		if (db_sanitize_all_utf8() >= 0) {
			(void)db_set_meta("utf8_sanitized_v2", "1");
		}
	}

	/* Slå ihop rader med samma icke-tomma sync_uuid och återställ kronologisk ordning vid behov */
	(void)db_deduplicate_qsos();

	copy_str(s_db_path, sizeof(s_db_path), path);
	s_last_data_version = db_read_data_version();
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
	s_last_data_version = -1;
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
		"stx, srx, cqz, ituz, contest_id, operator, "
		"sync_uuid, sync_rev, sync_deleted, sync_updated_ms, sync_origin "
		"FROM qsos WHERE COALESCE(sync_deleted, 0) = 0 "
		"ORDER BY CASE WHEN sort_order > 0 THEN 0 ELSE 1 END, sort_order ASC, qso_date ASC, time_utc ASC, id ASC;";

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		fprintf(stderr, i18n(MSG_DB_ERR_PREPARE_LOAD), sqlite3_errmsg(s_db));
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
		read_column_text(stmt, 23, q.operator_call, sizeof(q.operator_call));
		read_column_text(stmt, 24, q.sync_uuid, sizeof(q.sync_uuid));
		q.sync_rev = sqlite3_column_int(stmt, 25);
		if (q.sync_rev < 1) q.sync_rev = 1;
		q.sync_deleted = sqlite3_column_int(stmt, 26);
		q.sync_updated_ms = sqlite3_column_int64(stmt, 27);
		read_column_text(stmt, 28, q.sync_origin, sizeof(q.sync_origin));
		q.marked = 0;

		if (!qso_list_push(list, &q)) {
			sqlite3_finalize(stmt);
			return -1;
		}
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
	"stx, srx, cqz, ituz, contest_id, operator, "
	"sync_uuid, sync_rev, sync_deleted, sync_updated_ms, sync_origin) "
	"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

/**
 * @brief Binder alla 28 QSO-fält till ett förberett INSERT/UPDATE-uttryck med UTF-8-sanering.
 */
static int bind_qso_params(sqlite3_stmt *stmt, const QSO *qso)
{
	char s_call[64], s_name[128], s_qth[128], s_comm[512], s_dxcc[128], s_grid[32];
	char s_date[16], s_time[16], s_stx[128], s_srx[128], s_cid[128], s_op[64];
	sanitize_to_utf8(qso->call, s_call, sizeof(s_call));
	sanitize_to_utf8(qso->name, s_name, sizeof(s_name));
	sanitize_to_utf8(qso->qth, s_qth, sizeof(s_qth));
	sanitize_to_utf8(qso->comment, s_comm, sizeof(s_comm));
	sanitize_to_utf8(qso->dxcc, s_dxcc, sizeof(s_dxcc));
	sanitize_to_utf8(qso->gridsquare, s_grid, sizeof(s_grid));
	sanitize_to_utf8(qso->stx, s_stx, sizeof(s_stx));
	sanitize_to_utf8(qso->srx, s_srx, sizeof(s_srx));
	sanitize_to_utf8(qso->contest_id, s_cid, sizeof(s_cid));
	copy_upper_str(s_op, sizeof(s_op), qso->operator_call);
	format_date_yyyy_mm_dd(qso->date, s_date, sizeof(s_date));
	format_time_hh_mm(qso->time_utc, s_time, sizeof(s_time));

	int rev = (qso->sync_rev > 0) ? qso->sync_rev : 1;
	int64_t upd = (qso->sync_updated_ms > 0) ? qso->sync_updated_ms : db_now_epoch_ms();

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
	sqlite3_bind_text(stmt, 23, s_op, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 24, qso->sync_uuid, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 25, rev);
	sqlite3_bind_int(stmt, 26, qso->sync_deleted ? 1 : 0);
	sqlite3_bind_int64(stmt, 27, upd);
	sqlite3_bind_text(stmt, 28, qso->sync_origin, -1, SQLITE_TRANSIENT);
	return SQLITE_OK;
}

/**
 * @brief Infogar ett nytt QSO i databasen och skriver tillbaka tilldelat id i qso->id.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_insert_qso(QSO *qso)
{
	if (s_db == NULL || qso == NULL) return -1;

	if (qso->sync_uuid[0] == '\0' || qso->id > 0) {
		db_generate_uuid_hex(qso->sync_uuid, sizeof(qso->sync_uuid));
		qso->sync_rev = 1;
		qso->sync_deleted = 0;
	}
	if (qso->sync_rev < 1) qso->sync_rev = 1;
	if (qso->sync_updated_ms <= 0) qso->sync_updated_ms = db_now_epoch_ms();
	if (qso->sync_origin[0] == '\0') {
		(void)db_get_or_create_node_id(qso->sync_origin, sizeof(qso->sync_origin));
	}

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, INSERT_SQL, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		fprintf(stderr, i18n(MSG_DB_ERR_PREPARE_INSERT), sqlite3_errmsg(s_db));
		return -1;
	}

	bind_qso_params(stmt, qso);

	rc = sqlite3_step(stmt);
	if (rc != SQLITE_DONE) {
		fprintf(stderr, i18n(MSG_DB_ERR_INSERT), sqlite3_errmsg(s_db));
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

	QSO tmp = *qso;
	if (tmp.sync_uuid[0] == '\0') {
		db_generate_uuid_hex(tmp.sync_uuid, sizeof(tmp.sync_uuid));
	}
	tmp.sync_rev = (tmp.sync_rev > 0) ? (tmp.sync_rev + 1) : 2;
	tmp.sync_updated_ms = db_now_epoch_ms();
	(void)db_get_or_create_node_id(tmp.sync_origin, sizeof(tmp.sync_origin));

	const char *sql =
		"UPDATE qsos SET call=?, name=?, qso_date=?, time_utc=?, gridsquare=?, "
		"freq=?, band=?, mode=?, rst_sent=?, rst_rcvd=?, qth=?, dxcc=?, comment=?, "
		"distance=?, handled=?, color=?, qrz_logid=?, stx=?, srx=?, cqz=?, ituz=?, "
		"contest_id=?, operator=?, sync_uuid=?, sync_rev=?, sync_deleted=?, "
		"sync_updated_ms=?, sync_origin=? WHERE id=?;";

	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		fprintf(stderr, i18n(MSG_DB_ERR_PREPARE_UPDATE), sqlite3_errmsg(s_db));
		return -1;
	}

	bind_qso_params(stmt, &tmp);
	sqlite3_bind_int64(stmt, 29, tmp.id);

	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (rc != SQLITE_DONE) return -1;
	return (sqlite3_changes(s_db) > 0) ? 0 : -1;
}

/**
 * @brief Raderar ett enskilt QSO (soft-delete tombstone för LAN-synk) utifrån primärnyckeln id.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_delete_qso(int64_t id)
{
	if (s_db == NULL || id <= 0) return -1;

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();

	const char *sql =
		"UPDATE qsos SET sync_deleted = 1, "
		"sync_rev = COALESCE(sync_rev, 1) + 1, "
		"sync_updated_ms = ?, sync_origin = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	int rc = sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) return -1;

	sqlite3_bind_int64(stmt, 1, now_ms);
	sqlite3_bind_text(stmt, 2, node_id, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 3, id);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (rc != SQLITE_DONE) return -1;
	return (sqlite3_changes(s_db) > 0) ? 0 : -1;
}

/**
 * @brief Raderar samtliga markerade QSO-poster atomärt i en transaktion (soft-delete tombstones).
 * @return Antal raderade poster, eller -1 vid fel (med ROLLBACK).
 */
int db_delete_marked(const QSOList *list)
{
	if (s_db == NULL || list == NULL) return -1;

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();

	if (sqlite3_exec(s_db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
		return -1;
	}

	const char *sql =
		"UPDATE qsos SET sync_deleted = 1, "
		"sync_rev = COALESCE(sync_rev, 1) + 1, "
		"sync_updated_ms = ?, sync_origin = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
		sqlite3_exec(s_db, "ROLLBACK;", NULL, NULL, NULL);
		return -1;
	}

	int del_cnt = 0;
	for (size_t i = 0; i < list->count; ++i) {
		if (list->items[i].marked && list->items[i].id > 0) {
			sqlite3_reset(stmt);
			sqlite3_bind_int64(stmt, 1, now_ms);
			sqlite3_bind_text(stmt, 2, node_id, -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(stmt, 3, list->items[i].id);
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

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();

	const char *sql =
		"UPDATE qsos SET handled = ?, "
		"sync_rev = COALESCE(sync_rev, 1) + 1, "
		"sync_updated_ms = ?, sync_origin = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_int(stmt, 1, handled ? 1 : 0);
	sqlite3_bind_int64(stmt, 2, now_ms);
	sqlite3_bind_text(stmt, 3, node_id, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 4, id);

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

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();

	const char *sql =
		"UPDATE qsos SET color = ?, "
		"sync_rev = COALESCE(sync_rev, 1) + 1, "
		"sync_updated_ms = ?, sync_origin = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_int(stmt, 1, color);
	sqlite3_bind_int64(stmt, 2, now_ms);
	sqlite3_bind_text(stmt, 3, node_id, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 4, id);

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

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();

	const char *sql =
		"UPDATE qsos SET color = 0, "
		"sync_rev = COALESCE(sync_rev, 1) + 1, "
		"sync_updated_ms = ?, sync_origin = ? WHERE color != 0;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
	sqlite3_bind_int64(stmt, 1, now_ms);
	sqlite3_bind_text(stmt, 2, node_id, -1, SQLITE_TRANSIENT);
	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

/**
 * @brief Sparar eller rensar QRZ.COM-logg-ID (qrz_logid) för ett enskilt QSO.
 */
int db_set_qrz_logid(int64_t id, const char *logid)
{
	if (s_db == NULL || id <= 0) return -1;

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();

	const char *sql =
		"UPDATE qsos SET qrz_logid = ?, "
		"sync_rev = COALESCE(sync_rev, 1) + 1, "
		"sync_updated_ms = ?, sync_origin = ? WHERE id = ?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_text(stmt, 1, logid ? logid : "", -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 2, now_ms);
	sqlite3_bind_text(stmt, 3, node_id, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(stmt, 4, id);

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

	char node_id[24] = "";
	(void)db_get_or_create_node_id(node_id, sizeof(node_id));
	int64_t now_ms = db_now_epoch_ms();
	int hv = handled ? 1 : 0;

	const char *sql =
		"UPDATE qsos SET handled = ?, "
		"sync_rev = CASE WHEN COALESCE(handled, 0) != ? THEN COALESCE(sync_rev, 1) + 1 ELSE COALESCE(sync_rev, 1) END, "
		"sync_updated_ms = CASE WHEN COALESCE(handled, 0) != ? THEN ? ELSE sync_updated_ms END, "
		"sync_origin = CASE WHEN COALESCE(handled, 0) != ? THEN ? ELSE sync_origin END "
		"WHERE COALESCE(sync_deleted, 0) = 0;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;

	sqlite3_bind_int(stmt, 1, hv);
	sqlite3_bind_int(stmt, 2, hv);
	sqlite3_bind_int(stmt, 3, hv);
	sqlite3_bind_int64(stmt, 4, now_ms);
	sqlite3_bind_int(stmt, 5, hv);
	sqlite3_bind_text(stmt, 6, node_id, -1, SQLITE_TRANSIENT);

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
		if (qsos[i].sync_uuid[0] == '\0') {
			db_generate_uuid_hex(qsos[i].sync_uuid, sizeof(qsos[i].sync_uuid));
		}
		if (qsos[i].sync_rev < 1) qsos[i].sync_rev = 1;
		if (qsos[i].sync_updated_ms <= 0) qsos[i].sync_updated_ms = db_now_epoch_ms();
		if (qsos[i].sync_origin[0] == '\0') {
			(void)db_get_or_create_node_id(qsos[i].sync_origin, sizeof(qsos[i].sync_origin));
		}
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
	/* Behåll LAN-tombstones så att raderade UUID inte kan synkas tillbaka. */
	if (sqlite3_exec(s_db,
			 "DELETE FROM qsos WHERE COALESCE(sync_deleted, 0) = 0;",
			 NULL, NULL, NULL) != SQLITE_OK) {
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
			if (qsos[i].sync_uuid[0] == '\0') {
				db_generate_uuid_hex(qsos[i].sync_uuid, sizeof(qsos[i].sync_uuid));
			}
			if (qsos[i].sync_rev < 1) qsos[i].sync_rev = 1;
			if (qsos[i].sync_origin[0] == '\0') {
				(void)db_get_or_create_node_id(qsos[i].sync_origin, sizeof(qsos[i].sync_origin));
			}
			if (qsos[i].sync_updated_ms <= 0) qsos[i].sync_updated_ms = db_now_epoch_ms();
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

	const char *sql = "SELECT COUNT(*) FROM qsos WHERE COALESCE(sync_deleted, 0) = 0;";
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

/* ========================================================================= */
/* Multi-op LAN-synk hjälpfunktioner (Plan 3.6)                              */
/* ========================================================================= */

const char *db_get_path(void)
{
	return s_db_path;
}

static void fill_random_bytes(unsigned char *buf, size_t len)
{
	size_t got = 0;
	FILE *fp = fopen("/dev/urandom", "rb");
	if (fp != NULL) {
		got = fread(buf, 1, len, fp);
		fclose(fp);
	}
	if (got < len) {
		struct timespec ts;
		clock_gettime(CLOCK_REALTIME, &ts);
		uint64_t seed = (uint64_t)ts.tv_nsec ^ ((uint64_t)ts.tv_sec << 20) ^ ((uint64_t)getpid() << 8) ^ (uintptr_t)buf;
		for (size_t i = got; i < len; ++i) {
			seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
			buf[i] = (unsigned char)(seed >> 33);
		}
	}
}

void db_generate_uuid_hex(char *out, size_t out_sz)
{
	static const char HEX[] = "0123456789abcdef";
	if (out == NULL || out_sz < 33) {
		if (out && out_sz > 0) out[0] = '\0';
		return;
	}
	unsigned char rnd[16];
	fill_random_bytes(rnd, sizeof(rnd));
	rnd[6] = (unsigned char)((rnd[6] & 0x0f) | 0x40); /* UUIDv4 */
	rnd[8] = (unsigned char)((rnd[8] & 0x3f) | 0x80); /* variant 1 */
	for (int i = 0; i < 16; ++i) {
		out[i * 2]     = HEX[(rnd[i] >> 4) & 0x0f];
		out[i * 2 + 1] = HEX[rnd[i] & 0x0f];
	}
	out[32] = '\0';
}

void db_generate_node_id(char *out, size_t out_sz)
{
	static const char HEX[] = "0123456789abcdef";
	if (out == NULL || out_sz < 17) {
		if (out && out_sz > 0) out[0] = '\0';
		return;
	}
	unsigned char rnd[8];
	fill_random_bytes(rnd, sizeof(rnd));
	for (int i = 0; i < 8; ++i) {
		out[i * 2]     = HEX[(rnd[i] >> 4) & 0x0f];
		out[i * 2 + 1] = HEX[rnd[i] & 0x0f];
	}
	out[16] = '\0';
}

int64_t db_now_epoch_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
		return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
	}
	return (int64_t)time(NULL) * 1000LL;
}

static pthread_mutex_t s_node_id_mu = PTHREAD_MUTEX_INITIALIZER;
static char  s_proc_node_id[24] = "";
static char  s_proc_node_dir[PATH_MAX] = "";
static int   s_proc_node_lock_fd = -1;
static int   s_proc_display_mode = 0;
static pid_t s_proc_node_pid = 0;

static int is_valid_typed_node_id(const char *s, int display_mode)
{
	if (s == NULL) return 0;
	for (int i = 0; i < 16; ++i) {
		unsigned char c = (unsigned char)s[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
			return 0;
		}
	}
	if (s[16] != '\0') return 0;
	if (display_mode) {
		return (s[0] == 'f') ? 1 : 0;
	}
	return (s[0] != 'f') ? 1 : 0;
}

static void generate_typed_node_id(int display_mode, char *out, size_t out_sz)
{
	static const char NORM_FIRST[] = "0123456789abcde";
	db_generate_node_id(out, out_sz);
	if (out == NULL || out_sz < 17) return;
	if (display_mode) {
		out[0] = 'f';
	} else if (out[0] == 'f') {
		unsigned char b = 0;
		fill_random_bytes(&b, 1);
		out[0] = NORM_FIRST[b % 15];
	}
}

void db_set_display_node_mode(int display_mode)
{
	int want = display_mode ? 1 : 0;
	pthread_mutex_lock(&s_node_id_mu);
	if (s_proc_display_mode != want) {
		if (s_proc_node_lock_fd >= 0) {
			close(s_proc_node_lock_fd);
			s_proc_node_lock_fd = -1;
		}
		s_proc_node_id[0] = '\0';
		s_proc_node_dir[0] = '\0';
		s_proc_display_mode = want;
	}
	pthread_mutex_unlock(&s_node_id_mu);
}

void db_reset_process_node_id(void)
{
	pthread_mutex_lock(&s_node_id_mu);
	if (s_proc_node_lock_fd >= 0) {
		close(s_proc_node_lock_fd);
		s_proc_node_lock_fd = -1;
	}
	s_proc_node_id[0] = '\0';
	s_proc_node_dir[0] = '\0';
	s_proc_node_pid = 0;
	pthread_mutex_unlock(&s_node_id_mu);
}

int db_get_or_create_node_id(char *out, size_t out_sz)
{
	if (out == NULL || out_sz < 17) return -1;
	out[0] = '\0';

	const char *app_dir = get_app_data_dir();
	pid_t cur_pid = getpid();

	pthread_mutex_lock(&s_node_id_mu);
	if (s_proc_node_id[0] != '\0' &&
	    s_proc_node_pid == cur_pid &&
	    strcmp(s_proc_node_dir, app_dir) == 0) {
		copy_str(out, out_sz, s_proc_node_id);
		pthread_mutex_unlock(&s_node_id_mu);
		return 0;
	}

	if (s_proc_node_lock_fd >= 0) {
		close(s_proc_node_lock_fd);
		s_proc_node_lock_fd = -1;
	}
	s_proc_node_id[0] = '\0';

	(void)ensure_app_data_dir();
	int disp = s_proc_display_mode;
	char locked_ids[DB_MAX_NODE_SLOTS][24];
	int locked_cnt = 0;

	for (int slot = 0; slot < DB_MAX_NODE_SLOTS; ++slot) {
		char slot_path[PATH_MAX];
		int sn = snprintf(slot_path, sizeof(slot_path), "%s/.net_node_%s%d.id",
				  app_dir, disp ? "v" : "", slot);
		if (sn < 0 || (size_t)sn >= sizeof(slot_path)) continue;

		int fd = open(slot_path, O_RDWR | O_CREAT, 0600);
		if (fd < 0) continue;
		(void)fchmod(fd, 0600);
		int fd_fl = fcntl(fd, F_GETFD, 0);
		if (fd_fl >= 0) (void)fcntl(fd, F_SETFD, fd_fl | FD_CLOEXEC);

		struct flock fl;
		memset(&fl, 0, sizeof(fl));
		fl.l_type = F_WRLCK;
		fl.l_whence = SEEK_SET;
		fl.l_start = 0;
		fl.l_len = 0;

		if (fcntl(fd, F_SETLK, &fl) != 0) {
			/* Upptagen av annan körande ueilogg-instans på samma maskin */
			char other_buf[32];
			ssize_t or_n = read(fd, other_buf, sizeof(other_buf) - 1);
			if (or_n > 0) {
				other_buf[or_n] = '\0';
				trim_str(other_buf);
				if (other_buf[0] != '\0' && locked_cnt < DB_MAX_NODE_SLOTS) {
					copy_str(locked_ids[locked_cnt++], sizeof(locked_ids[0]), other_buf);
				}
			}
			close(fd);
			continue;
		}

		char buf[32] = "";
		ssize_t rn = read(fd, buf, sizeof(buf) - 1);
		if (rn > 0) {
			buf[rn] = '\0';
			trim_str(buf);
		}
		int dup_of_locked = 0;
		for (int j = 0; j < locked_cnt; ++j) {
			if (strcmp(buf, locked_ids[j]) == 0) {
				dup_of_locked = 1;
				break;
			}
		}
		if (!is_valid_typed_node_id(buf, disp) || dup_of_locked) {
			for (int tries = 0; tries < 8; ++tries) {
				generate_typed_node_id(disp, buf, sizeof(buf));
				dup_of_locked = 0;
				for (int j = 0; j < locked_cnt; ++j) {
					if (strcmp(buf, locked_ids[j]) == 0) {
						dup_of_locked = 1;
						break;
					}
				}
				if (!dup_of_locked) break;
			}
			if (ftruncate(fd, 0) == 0 && lseek(fd, 0, SEEK_SET) >= 0) {
				char wbuf[24];
				int wn = snprintf(wbuf, sizeof(wbuf), "%s\n", buf);
				if (wn > 0) {
					ssize_t wr = write(fd, wbuf, (size_t)wn);
					(void)wr;
				}
			}
		}

		s_proc_node_lock_fd = fd;
		copy_str(s_proc_node_id, sizeof(s_proc_node_id), buf);
		copy_str(s_proc_node_dir, sizeof(s_proc_node_dir), app_dir);
		s_proc_node_pid = cur_pid;
		break;
	}

	if (s_proc_node_id[0] == '\0') {
		/* Fallback om >32 samtidiga instanser körs eller filsystemet saknar fcntl-lås */
		generate_typed_node_id(disp, s_proc_node_id, sizeof(s_proc_node_id));
		copy_str(s_proc_node_dir, sizeof(s_proc_node_dir), app_dir);
		s_proc_node_pid = cur_pid;
	}

	copy_str(out, out_sz, s_proc_node_id);
	pthread_mutex_unlock(&s_node_id_mu);
	return 0;
}

int db_poll_external_change(void)
{
	if (s_db == NULL) return 0;
	int64_t cur = db_read_data_version();
	if (cur < 0) return 0;
	if (s_last_data_version < 0) {
		s_last_data_version = cur;
		return 0;
	}
	if (cur != s_last_data_version) {
		s_last_data_version = cur;
		return 1;
	}
	return 0;
}

static void make_deterministic_qso_uuid(const char *call, const char *date,
					const char *time_utc, const char *band,
					const char *mode, char out[36])
{
	char c_up[32], d_fmt[16], t_fmt[16], b_up[16], m_up[16];
	copy_upper_str(c_up, sizeof(c_up), call ? call : "");
	format_date_yyyy_mm_dd(date ? date : "", d_fmt, sizeof(d_fmt));
	format_time_hh_mm(time_utc ? time_utc : "", t_fmt, sizeof(t_fmt));
	copy_upper_str(b_up, sizeof(b_up), band ? band : "");
	copy_upper_str(m_up, sizeof(m_up), mode ? mode : "");
	char payload[160];
	snprintf(payload, sizeof(payload), "%s|%s|%s|%s|%s", c_up, d_fmt, t_fmt, b_up, m_up);
	char hex64[65];
	net_sync_hmac_sha256_hex("ueilogg-qso-uuid-v1", payload, hex64);
	memcpy(out, hex64, 32);
	out[32] = '\0';
}

int db_backfill_sync_uuids(const char *node_id)
{
	if (s_db == NULL) return -1;
	char eff_node[24] = "";
	if (node_id != NULL && node_id[0] != '\0') {
		copy_str(eff_node, sizeof(eff_node), node_id);
	} else {
		(void)db_get_or_create_node_id(eff_node, sizeof(eff_node));
	}

	sqlite3_stmt *sel = NULL;
	if (sqlite3_prepare_v2(s_db,
			       "SELECT id, call, qso_date, time_utc, band, mode FROM qsos WHERE sync_uuid IS NULL OR sync_uuid = '';",
			       -1, &sel, NULL) != SQLITE_OK) {
		return -1;
	}
	typedef struct {
		int64_t id;
		char uuid[36];
	} BackfillRow;
	BackfillRow *rows = NULL;
	size_t cnt = 0, cap = 0;
	while (sqlite3_step(sel) == SQLITE_ROW) {
		if (cnt >= cap) {
			size_t ncap = (cap == 0) ? 64 : cap * 2;
			BackfillRow *nr = (BackfillRow *)realloc(rows, ncap * sizeof(BackfillRow));
			if (!nr) { free(rows); sqlite3_finalize(sel); return -1; }
			rows = nr;
			cap = ncap;
		}
		rows[cnt].id = sqlite3_column_int64(sel, 0);
		const char *c = (const char *)sqlite3_column_text(sel, 1);
		const char *d = (const char *)sqlite3_column_text(sel, 2);
		const char *t = (const char *)sqlite3_column_text(sel, 3);
		const char *b = (const char *)sqlite3_column_text(sel, 4);
		const char *m = (const char *)sqlite3_column_text(sel, 5);
		make_deterministic_qso_uuid(c, d, t, b, m, rows[cnt].uuid);
		cnt++;
	}
	sqlite3_finalize(sel);
	if (cnt == 0) {
		free(rows);
		return 0;
	}

	if (db_begin_transaction() != 0) {
		free(rows);
		return -1;
	}
	sqlite3_stmt *upd = NULL;
	if (sqlite3_prepare_v2(s_db,
			       "UPDATE qsos SET sync_uuid = ?, sync_rev = CASE WHEN sync_rev < 1 THEN 1 ELSE sync_rev END, "
			       "sync_updated_ms = CASE WHEN sync_updated_ms <= 0 THEN ? ELSE sync_updated_ms END, "
			       "sync_origin = CASE WHEN sync_origin IS NULL OR sync_origin = '' THEN ? ELSE sync_origin END "
			       "WHERE id = ?;",
			       -1, &upd, NULL) != SQLITE_OK) {
		db_rollback_transaction();
		free(rows);
		return -1;
	}
	int64_t now_ms = db_now_epoch_ms();
	int updated = 0;
	for (size_t i = 0; i < cnt; ++i) {
		sqlite3_reset(upd);
		sqlite3_bind_text(upd, 1, rows[i].uuid, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(upd, 2, now_ms);
		sqlite3_bind_text(upd, 3, eff_node, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(upd, 4, rows[i].id);
		if (sqlite3_step(upd) == SQLITE_DONE) {
			updated++;
		} else {
			/* Fallback till slump-UUID om samma nyckel redan fanns i samma DB */
			char rnd_uuid[36];
			db_generate_uuid_hex(rnd_uuid, sizeof(rnd_uuid));
			sqlite3_reset(upd);
			sqlite3_bind_text(upd, 1, rnd_uuid, -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(upd, 2, now_ms);
			sqlite3_bind_text(upd, 3, eff_node, -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(upd, 4, rows[i].id);
			if (sqlite3_step(upd) == SQLITE_DONE) updated++;
		}
	}
	sqlite3_finalize(upd);
	free(rows);
	if (db_commit_transaction() != 0) {
		db_rollback_transaction();
		return -1;
	}
	return updated;
}

static int db_deduplicate_qsos(void)
{
	if (s_db == NULL) return -1;

	/* Slå bara ihop rader som delar samma icke-tomma sync_uuid.
	 * Två giltiga QSO i samma minut (call/date/time/band/mode) får finnas kvar. */
	const char *sql =
		"DELETE FROM qsos WHERE sync_uuid IS NOT NULL AND sync_uuid != '' AND id NOT IN ("
		"  SELECT id FROM ("
		"    SELECT id, ROW_NUMBER() OVER ("
		"      PARTITION BY sync_uuid "
		"      ORDER BY CASE WHEN COALESCE(sync_deleted, 0) = 0 THEN 0 ELSE 1 END, "
		"               CASE WHEN COALESCE(qrz_logid,'') != '' THEN 0 ELSE 1 END, "
		"               COALESCE(handled,0) DESC, COALESCE(sync_rev,1) DESC, id ASC"
		"    ) AS rn FROM qsos WHERE sync_uuid IS NOT NULL AND sync_uuid != ''"
		"  ) WHERE rn = 1"
		");";
	if (sqlite3_exec(s_db, sql, NULL, NULL, NULL) != SQLITE_OK) {
		return 0; /* Äldre SQLite utan fönsterfunktioner: hoppa över säkert */
	}
	int removed = sqlite3_changes(s_db);
	if (removed > 0) {
		/* Återställ kronologisk sortering så datum och QSO-numrering blir exakta */
		(void)sqlite3_exec(s_db, "UPDATE qsos SET sort_order = 0 WHERE sort_order != 0;", NULL, NULL, NULL);
	}
	return removed;
}

int db_find_qso_by_uuid(const char *sync_uuid, QSO *out)
{
	if (s_db == NULL || sync_uuid == NULL || sync_uuid[0] == '\0' || out == NULL) return -1;
	const char *sql =
		"SELECT id, call, name, qso_date, time_utc, gridsquare, freq, band, mode, "
		"rst_sent, rst_rcvd, qth, dxcc, comment, distance, handled, color, qrz_logid, "
		"stx, srx, cqz, ituz, contest_id, operator, "
		"sync_uuid, sync_rev, sync_deleted, sync_updated_ms, sync_origin "
		"FROM qsos WHERE sync_uuid = ? LIMIT 1;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
	sqlite3_bind_text(stmt, 1, sync_uuid, -1, SQLITE_TRANSIENT);
	int rc = sqlite3_step(stmt);
	if (rc == SQLITE_ROW) {
		memset(out, 0, sizeof(*out));
		out->id = sqlite3_column_int64(stmt, 0);
		read_column_text(stmt, 1, out->call, sizeof(out->call));
		read_column_text(stmt, 2, out->name, sizeof(out->name));
		read_column_text(stmt, 3, out->date, sizeof(out->date));
		read_column_text(stmt, 4, out->time_utc, sizeof(out->time_utc));
		read_column_text(stmt, 5, out->gridsquare, sizeof(out->gridsquare));
		read_column_text(stmt, 6, out->freq, sizeof(out->freq));
		read_column_text(stmt, 7, out->band, sizeof(out->band));
		read_column_text(stmt, 8, out->mode, sizeof(out->mode));
		read_column_text(stmt, 9, out->rst_sent, sizeof(out->rst_sent));
		read_column_text(stmt, 10, out->rst_rcvd, sizeof(out->rst_rcvd));
		read_column_text(stmt, 11, out->qth, sizeof(out->qth));
		read_column_text(stmt, 12, out->dxcc, sizeof(out->dxcc));
		read_column_text(stmt, 13, out->comment, sizeof(out->comment));
		read_column_text(stmt, 14, out->distance, sizeof(out->distance));
		out->handled = sqlite3_column_int(stmt, 15);
		out->color = sqlite3_column_int(stmt, 16);
		read_column_text(stmt, 17, out->qrz_logid, sizeof(out->qrz_logid));
		read_column_text(stmt, 18, out->stx, sizeof(out->stx));
		read_column_text(stmt, 19, out->srx, sizeof(out->srx));
		read_column_text(stmt, 20, out->cqz, sizeof(out->cqz));
		read_column_text(stmt, 21, out->ituz, sizeof(out->ituz));
		read_column_text(stmt, 22, out->contest_id, sizeof(out->contest_id));
		read_column_text(stmt, 23, out->operator_call, sizeof(out->operator_call));
		read_column_text(stmt, 24, out->sync_uuid, sizeof(out->sync_uuid));
		out->sync_rev = sqlite3_column_int(stmt, 25);
		out->sync_deleted = sqlite3_column_int(stmt, 26);
		out->sync_updated_ms = sqlite3_column_int64(stmt, 27);
		read_column_text(stmt, 28, out->sync_origin, sizeof(out->sync_origin));
		sqlite3_finalize(stmt);
		return 1;
	}
	sqlite3_finalize(stmt);
	return (rc == SQLITE_DONE) ? 0 : -1;
}

static int incoming_beats_local(int inc_rev, int64_t inc_ms, const char *inc_orig,
				int loc_rev, int64_t loc_ms, const char *loc_orig)
{
	if (inc_rev != loc_rev) return inc_rev > loc_rev;
	if (inc_ms != loc_ms) return inc_ms > loc_ms;
	return strcmp(inc_orig ? inc_orig : "", loc_orig ? loc_orig : "") < 0;
}

int db_upsert_synced_qso(const QSO *q, int *changed_out)
{
	if (changed_out) *changed_out = 0;
	if (s_db == NULL || q == NULL || q->sync_uuid[0] == '\0') return -1;

	QSO existing;
	int found = db_find_qso_by_uuid(q->sync_uuid, &existing);
	if (found < 0) return -1;

	if (found == 0) {
		/* Förhindra dubbletter när två redan existerande databaser synkas för första gången:
		 * kontrollera om ett aktivt QSO med exakt samma (call, date, time, band, mode) redan finns. */
		if (!q->sync_deleted && q->call[0] != '\0' && q->date[0] != '\0' && q->time_utc[0] != '\0') {
			char s_date[16], s_time[16];
			format_date_yyyy_mm_dd(q->date, s_date, sizeof(s_date));
			format_time_hh_mm(q->time_utc, s_time, sizeof(s_time));
			const char *dup_sql =
				"SELECT id, sync_uuid, sync_rev, sync_updated_ms, sync_origin "
				"FROM qsos WHERE COALESCE(sync_deleted, 0) = 0 "
				"AND UPPER(TRIM(call)) = UPPER(TRIM(?)) "
				"AND TRIM(qso_date) = ? AND TRIM(time_utc) = ? "
				"AND UPPER(TRIM(COALESCE(band,''))) = UPPER(TRIM(?)) "
				"AND UPPER(TRIM(COALESCE(mode,''))) = UPPER(TRIM(?)) LIMIT 1;";
			sqlite3_stmt *dstmt = NULL;
			if (sqlite3_prepare_v2(s_db, dup_sql, -1, &dstmt, NULL) == SQLITE_OK) {
				sqlite3_bind_text(dstmt, 1, q->call, -1, SQLITE_TRANSIENT);
				sqlite3_bind_text(dstmt, 2, s_date, -1, SQLITE_TRANSIENT);
				sqlite3_bind_text(dstmt, 3, s_time, -1, SQLITE_TRANSIENT);
				sqlite3_bind_text(dstmt, 4, q->band, -1, SQLITE_TRANSIENT);
				sqlite3_bind_text(dstmt, 5, q->mode, -1, SQLITE_TRANSIENT);
				if (sqlite3_step(dstmt) == SQLITE_ROW) {
					int64_t dup_id = sqlite3_column_int64(dstmt, 0);
					const unsigned char *lu = sqlite3_column_text(dstmt, 1);
					char loc_uuid[36] = "";
					if (lu) copy_str(loc_uuid, sizeof(loc_uuid), (const char *)lu);
					int loc_rev = sqlite3_column_int(dstmt, 2);
					int64_t loc_ms = sqlite3_column_int64(dstmt, 3);
					const unsigned char *lo = sqlite3_column_text(dstmt, 4);
					char loc_orig[24] = "";
					if (lo) copy_str(loc_orig, sizeof(loc_orig), (const char *)lo);
					sqlite3_finalize(dstmt);

					/* Konvergera båda noderna till lexikografiskt lägst sync_uuid så de framöver matchar direkt */
					int inc_wins = incoming_beats_local(q->sync_rev > 0 ? q->sync_rev : 1,
									    q->sync_updated_ms, q->sync_origin,
									    loc_rev, loc_ms, loc_orig);
					if (loc_uuid[0] == '\0' || strcmp(q->sync_uuid, loc_uuid) < 0) {
						QSO merged = *q;
						if (merged.sync_rev < loc_rev) merged.sync_rev = loc_rev;
						if (merged.sync_updated_ms < loc_ms) merged.sync_updated_ms = loc_ms;
						if (inc_wins) {
							const char *usql =
								"UPDATE qsos SET call=?, name=?, qso_date=?, time_utc=?, gridsquare=?, "
								"freq=?, band=?, mode=?, rst_sent=?, rst_rcvd=?, qth=?, dxcc=?, comment=?, "
								"distance=?, handled=?, color=?, qrz_logid=?, stx=?, srx=?, cqz=?, ituz=?, "
								"contest_id=?, operator=?, sync_uuid=?, sync_rev=?, sync_deleted=?, "
								"sync_updated_ms=?, sync_origin=? WHERE id=?;";
							sqlite3_stmt *ustmt = NULL;
							if (sqlite3_prepare_v2(s_db, usql, -1, &ustmt, NULL) == SQLITE_OK) {
								bind_qso_params(ustmt, &merged);
								sqlite3_bind_int64(ustmt, 29, dup_id);
								if (sqlite3_step(ustmt) == SQLITE_DONE && changed_out) *changed_out = 1;
								sqlite3_finalize(ustmt);
							}
						} else {
							const char *usql =
								"UPDATE qsos SET sync_uuid = ?, sync_rev = ?, sync_updated_ms = ? WHERE id = ?;";
							sqlite3_stmt *ustmt = NULL;
							if (sqlite3_prepare_v2(s_db, usql, -1, &ustmt, NULL) == SQLITE_OK) {
								sqlite3_bind_text(ustmt, 1, merged.sync_uuid, -1, SQLITE_TRANSIENT);
								sqlite3_bind_int(ustmt, 2, merged.sync_rev);
								sqlite3_bind_int64(ustmt, 3, merged.sync_updated_ms);
								sqlite3_bind_int64(ustmt, 4, dup_id);
								(void)sqlite3_step(ustmt);
								sqlite3_finalize(ustmt);
							}
						}
					} else if (inc_wins) {
						/* Lokal UUID är lägre men inkommande revision är nyare: uppdatera fält med bibehållen lokal UUID */
						QSO merged = *q;
						copy_str(merged.sync_uuid, sizeof(merged.sync_uuid), loc_uuid);
						const char *usql =
							"UPDATE qsos SET call=?, name=?, qso_date=?, time_utc=?, gridsquare=?, "
							"freq=?, band=?, mode=?, rst_sent=?, rst_rcvd=?, qth=?, dxcc=?, comment=?, "
							"distance=?, handled=?, color=?, qrz_logid=?, stx=?, srx=?, cqz=?, ituz=?, "
							"contest_id=?, operator=?, sync_uuid=?, sync_rev=?, sync_deleted=?, "
							"sync_updated_ms=?, sync_origin=? WHERE id=?;";
						sqlite3_stmt *ustmt = NULL;
						if (sqlite3_prepare_v2(s_db, usql, -1, &ustmt, NULL) == SQLITE_OK) {
							bind_qso_params(ustmt, &merged);
							sqlite3_bind_int64(ustmt, 29, dup_id);
							if (sqlite3_step(ustmt) == SQLITE_DONE && changed_out) *changed_out = 1;
							sqlite3_finalize(ustmt);
						}
					}
					return 0;
				}
				sqlite3_finalize(dstmt);
			}
		}

		sqlite3_stmt *stmt = NULL;
		if (sqlite3_prepare_v2(s_db, INSERT_SQL, -1, &stmt, NULL) != SQLITE_OK) return -1;
		bind_qso_params(stmt, q);
		int rc = sqlite3_step(stmt);
		sqlite3_finalize(stmt);
		if (rc != SQLITE_DONE) return -1;
		/* Säkerställ ren kronologisk ordning (qso_date, time_utc) så datum och QSO-numrering aldrig blir omkastade */
		(void)sqlite3_exec(s_db, "UPDATE qsos SET sort_order = 0 WHERE sort_order != 0;", NULL, NULL, NULL);
		if (changed_out) *changed_out = 1;
		return 0;
	}

	int inc_rev = (q->sync_rev > 0) ? q->sync_rev : 1;
	if (!incoming_beats_local(inc_rev, q->sync_updated_ms, q->sync_origin,
				  existing.sync_rev, existing.sync_updated_ms, existing.sync_origin)) {
		return 0; /* Idempotent: lokal version är nyare eller lika */
	}

	const char *sql =
		"UPDATE qsos SET call=?, name=?, qso_date=?, time_utc=?, gridsquare=?, "
		"freq=?, band=?, mode=?, rst_sent=?, rst_rcvd=?, qth=?, dxcc=?, comment=?, "
		"distance=?, handled=?, color=?, qrz_logid=?, stx=?, srx=?, cqz=?, ituz=?, "
		"contest_id=?, operator=?, sync_uuid=?, sync_rev=?, sync_deleted=?, "
		"sync_updated_ms=?, sync_origin=? WHERE id=?;";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
	bind_qso_params(stmt, q);
	sqlite3_bind_int64(stmt, 29, existing.id);
	int rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (rc != SQLITE_DONE) return -1;
	if (changed_out) *changed_out = 1;
	return 0;
}

int db_get_max_stx_number(void)
{
	if (s_db == NULL) return 0;
	const char *sql = "SELECT stx FROM qsos WHERE COALESCE(sync_deleted, 0) = 0 AND stx != '';";
	sqlite3_stmt *stmt = NULL;
	if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) != SQLITE_OK) return 0;
	int max_nr = 0;
	while (sqlite3_step(stmt) == SQLITE_ROW) {
		const unsigned char *s = sqlite3_column_text(stmt, 0);
		if (!s) continue;
		const char *p = (const char *)s;
		while (*p) {
			while (*p && isspace((unsigned char)*p)) p++;
			if (!*p) break;
			const char *tok = p;
			int all_digits = 1;
			while (*p && !isspace((unsigned char)*p)) {
				if (!isdigit((unsigned char)*p)) all_digits = 0;
				p++;
			}
			if (all_digits && p > tok) {
				int v = atoi(tok);
				if (v > max_nr) max_nr = v;
			}
		}
	}
	sqlite3_finalize(stmt);
	return max_nr;
}
