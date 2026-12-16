/**
 * @file db.h
 * @brief SQLite3-databaslager för lokal logglagring i UEI-Logg (qsolog.sq3).
 */

#ifndef DB_H
#define DB_H

#include "qsolog.h"
#include <stdint.h>
#include <sqlite3.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Öppnar eller skapar SQLite3-databasen på angiven sökväg.
 * Initierar tabell 'qsos' och index samt sätter WAL-läge.
 * @param path Sökväg till databasfilen (t.ex. "qsolog.sq3").
 * @return 0 vid framgång, -1 vid fel.
 */
int db_open(const char *path);

/**
 * @brief Stänger den aktiva databasanslutningen.
 */
void db_close(void);

/**
 * @brief Kontrollerar om databasen är öppen och redo.
 * @return 1 om öppen, annars 0.
 */
int db_is_open(void);

/**
 * @brief Skapar en WAL-säker backup av aktiv SQLite3-databas via SQLite Online Backup API
 * och roterar upp till 5 versioner (.1 .. .5, där den äldsta skrivs över vid rotation).
 * @param db_path Sökväg till databasfilen (eller NULL för senast öppnade databas).
 * @return 0 vid framgång, -1 vid fel.
 */
int db_backup_rotate(const char *db_path);

/**
 * @brief Hämtar ett sparat nyckel/värde-par ur databasens contest_meta-tabell.
 * @param key Nyckelnamn (t.ex. "cabrillo_contest").
 * @param out Målbuffer för värdet.
 * @param out_sz Storlek på målbuffer.
 * @return 1 om nyckeln hittades, 0 om den saknas, -1 vid fel.
 */
int db_get_meta(const char *key, char *out, size_t out_sz);

/**
 * @brief Sparar eller uppdaterar ett nyckel/värde-par i databasens contest_meta-tabell.
 * @param key Nyckelnamn.
 * @param value Värde att spara.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_set_meta(const char *key, const char *value);

/**
 * @brief Startar, bekräftar eller rullar tillbaka en SQLite-transaktion för bulkuppdateringar.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_begin_transaction(void);
int db_commit_transaction(void);
int db_rollback_transaction(void);

/**
 * @brief Uppdaterar endast distance-kolumnen för ett QSO (lättviktsuppdatering vid QRB-beräkning).
 * @return 0 vid framgång, -1 vid fel.
 */
int db_update_distance(int64_t id, const char *distance);

/**
 * @brief Sparar aktuell radordning i listan till sort_order i databasen (används vid w/s-flytt).
 * @return 0 vid framgång, -1 vid fel.
 */
int db_save_qso_order(const QSOList *list);

/**
 * @brief Hämtar intern sqlite3-anslutningspekare.
 * @return Pekare till sqlite3, eller NULL om inte öppen.
 */
sqlite3 *db_get_handle(void);

/**
 * @brief Läser in samtliga loggade QSO:n från databasen till minneslistan (ordnade kronologiskt).
 * @param list Pekare till QSOList som fylls på.
 * @return Totalt antal inlästa poster, eller -1 vid databasfel.
 */
int db_load_all_qsos(QSOList *list);

/**
 * @brief Lägger till ett nytt QSO i databasen. Tilldelar qso->id det genererade rad-ID:t.
 * @param qso Pekare till QSO som ska sparas.
 * @return 0 vid framgång, -1 vid databasfel.
 */
int db_insert_qso(QSO *qso);

/**
 * @brief Uppdaterar ett befintligt QSO i databasen baserat på qso->id.
 * @param qso Pekare till det uppdaterade QSO:t.
 * @return 0 vid framgång, -1 vid fel eller om id saknas.
 */
int db_update_qso(const QSO *qso);

/**
 * @brief Raderar ett enskilt QSO ur databasen baserat på dess ID.
 * @param id Databasens primärnyckel.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_delete_qso(int64_t id);

/**
 * @brief Raderar alla poster som är markerade (marked == 1) i listan ur databasen inom en transaktion.
 * @param list Pekare till QSO-listan.
 * @return Antal raderade poster ur databasen.
 */
int db_delete_marked(const QSOList *list);

/**
 * @brief Sätter hanteringsstatus (handled) för ett enskilt QSO i databasen.
 * @param id Databasens primärnyckel.
 * @param handled 1 för hanterad (✓), 0 för ny (✗).
 * @return 0 vid framgång, -1 vid fel.
 */
int db_set_handled(int64_t id, int handled);

/**
 * @brief Sätter bakgrundsfärg (color) för ett enskilt QSO i databasen.
 * @param id Databasens primärnyckel.
 * @param color Färgindex: 0=Standard, 1=Grön, 2=Gul, 3=Röd.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_set_color(int64_t id, int color);

/**
 * @brief Nollställer radfärgskoden (color = 0) för samtliga QSO:n i databasen.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_clear_all_colors(void);

/**
 * @brief Sätter QRZ.COM Logbook LOGID (qrz_logid) för ett enskilt QSO i databasen.
 * @param id Databasens primärnyckel.
 * @param logid Numerisk QRZ LOGID-sträng (eller tom sträng).
 * @return 0 vid framgång, -1 vid fel.
 */
int db_set_qrz_logid(int64_t id, const char *logid);

/**
 * @brief Sätter hanteringsstatus (handled) för ALLA QSO:n i databasen (F7).
 * @param handled 1 för hanterad (✓), 0 för ny (✗).
 * @return Antal uppdaterade rader, eller -1 vid fel.
 */
int db_set_all_handled(int handled);

/**
 * @brief Tömmer hela QSO-tabellen i databasen.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_clear_all_qsos(void);

/**
 * @brief Infogar en uppsättning QSO-poster i databasen inom en enda transaktion.
 * Tilldelar qsos[i].id för samtliga infogade poster.
 * @param qsos Array med QSO-poster.
 * @param count Antal poster att infoga.
 * @return Antal infogade poster, eller -1 vid fel.
 */
int db_batch_insert(QSO *qsos, size_t count);

/**
 * @brief Ersätter samtliga QSO-poster i databasen atomiskt i en enda transaktion
 * (DELETE + INSERT med ROLLBACK vid fel).
 * @param qsos Array med QSO-poster.
 * @param count Antal poster.
 * @return Antal infogade poster, eller -1 vid fel (databasen förblir oförändrad).
 */
int db_replace_all_qsos(QSO *qsos, size_t count);

/**
 * @brief Räknar totalt antal QSO:n i databasen.
 * @return Antal rader, eller -1 vid fel.
 */
int db_count_qsos(void);

/**
 * @brief Migrerar automatiskt från en ADIF-fil till databasen om databasen är tom och filen finns.
 * @param adif_path Sökväg till befintlig ADIF-fil (t.ex. "qsolog.adi").
 * @param st Stationsinställningar.
 * @return Antal migrerade poster, eller 0 om ingen migrering utfördes, -1 vid fel.
 */
int db_migrate_from_adif(const char *adif_path, const StationSettings *st);

/**
 * @brief Reparerar och saniterar alla textkolumner i qsos-tabellen till ren UTF-8.
 * Konverterar kvardröjande ISO-8859-1 (Latin-1) tecken till UTF-8 och fixar mojibake.
 * @return Antal uppdaterade rader, eller -1 vid databasfel.
 */
int db_sanitize_all_utf8(void);

/* --- Multi-op LAN-synk (Plan 3.6) --- */

/** @brief Returnerar sökvägen till senast öppnad SQLite-databas (eller tom sträng). */
const char *db_get_path(void);

/** @brief Genererar ett kryptografiskt slumpat 32-teckens hex-UUID (UUIDv4). */
void db_generate_uuid_hex(char *out, size_t out_sz);

/** @brief Genererar ett stabilt 16-teckens hex nod-ID. */
void db_generate_node_id(char *out, size_t out_sz);

/** @brief Returnerar aktuell UTC-tidsstämpel i millisekunder sedan Unix epoch. */
int64_t db_now_epoch_ms(void);

/** @brief Sätter huruvida processen startats som dedikerad visningsklient (-d/--display) före nod-ID skapas. */
void db_set_display_node_mode(int display_mode);

/** @brief Släpper ev. låst nod-ID-slot i aktuell process (används vid flernods-/multiprocesstester). */
void db_reset_process_node_id(void);

/** @brief Läser eller skapar ett instansunikt, slot-låst nod-ID i ~/.ueilogg/. @return 0 vid framgång, -1 vid fel. */
int db_get_or_create_node_id(char *out, size_t out_sz);

/** @brief Kontrollerar via SQLite PRAGMA data_version om en annan lokal process har skrivit till databasfilen. @return 1 vid extern ändring, annars 0. */
int db_poll_external_change(void);

/** @brief Tilldelar deterministiskt sync_uuid/sync_rev/sync_origin för befintliga QSO:n som saknar sync_uuid. @return Antal uppdaterade eller -1. */
int db_backfill_sync_uuids(const char *node_id);

/**
 * @brief Rensar eventuella exakta dubbletter på (call, qso_date, time_utc, band, mode) bland aktiva QSO:n
 * och återställer kronologisk ordning (sort_order = 0) om dubbletter togs bort.
 * @return Antal borttagna dubbletter, eller -1 vid fel.
 */
int db_deduplicate_qsos(void);

/**
 * @brief Infogar eller uppdaterar ett synkat QSO (inkl. tombstones) med deterministisk konfliktupplösning:
 * högsta sync_rev vinner, tie-break på högst sync_updated_ms, sedan lägst sync_origin.
 * @param q Inkommande QSO-post (måste ha giltigt sync_uuid).
 * @param changed_out Sätts till 1 om databasen ändrades, 0 om posten var oförändrad/äldre.
 * @return 0 vid framgång, -1 vid fel.
 */
int db_upsert_synced_qso(const QSO *q, int *changed_out);

/** @brief Hämtar en QSO-post (inkl. ev. tombstone) baserat på sync_uuid. @return 1 om hittad, 0 om saknas, -1 vid fel. */
int db_find_qso_by_uuid(const char *sync_uuid, QSO *out);

/** @brief Returnerar högsta kända numeriska löpnummer (STX) i databasen (0 om inga). */
int db_get_max_stx_number(void);

#ifdef __cplusplus
}
#endif

#endif /* DB_H */
