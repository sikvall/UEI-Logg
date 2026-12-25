/**
 * @file settings.c
 * @brief Inställningsmodalen (F12), sparande, databasbyte och zonifyllnad.
 */

#include "settings.h"
#include "db.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "qrz.h"
#include "tui.h"
#include "util.h"
#include "file_dialog.h"
#include "help.h"
#include "theme_editor.h"
#include "rig_cat.h"
#include "rig_settings.h"
#include "local_spot.h"
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include <wctype.h>

/* Ritning, tema-dropdown och export-dialog ligger i settings_ui.c.
 * Tävlingssetup och Cabrillo-export ligger i settings_contest_ui.c.
 * Multi-op LAN-modalen ligger i settings_net_ui.c.
 * station.conf (läs/skriv/checksumma/backup) ligger i settings_store.c.
 * ADIF/CSV/Cabrillo-utbyte och QRZ-loggsynk ligger i settings_exchange.c. */

/**
 * @brief Returnerar 1 om sökvägens katalog är ~/.ueilogg/ (databaser lagras där som filnamn).
 */
static int chosen_db_in_app_dir(const char *path)
{
	char dir[PATH_MAX];
	copy_str(dir, sizeof(dir), path);
	char *slash = strrchr(dir, '/');
	if (slash == NULL) return 0;
	if (slash == dir)
		dir[1] = '\0';
	else
		*slash = '\0';

	char resolved_dir[PATH_MAX];
	char resolved_app[PATH_MAX];
	if (realpath(dir, resolved_dir) == NULL) return 0;
	if (realpath(get_app_data_dir(), resolved_app) == NULL) return 0;
	return strcmp(resolved_dir, resolved_app) == 0;
}

/**
 * @brief Öppnar fildialogen för att välja eller skapa en .sq3-databas i ~/.ueilogg/.
 * @return 1 om edit->db_name sattes till valt filnamn, 0 vid avbrott eller ogiltig plats.
 */
static int pick_database_with_dialog(StationSettings *edit, char *status_msg, size_t status_sz)
{
	ensure_app_data_dir();
	char chosen[PATH_MAX];
	chosen[0] = '\0';
	const char *def = (edit->db_name[0] != '\0') ? edit->db_name : DEFAULT_LOG_NAME;
	int ok = run_file_dialog(i18n(MSG_SET_PICK_DB_TITLE), get_app_data_dir(), ".sq3",
				 chosen, sizeof(chosen), 1, def);
	if (!ok || chosen[0] == '\0') {
		if (status_msg && status_sz > 0)
			copy_str(status_msg, status_sz, i18n(MSG_SET_DB_CANCELLED));
		return 0;
	}
	if (!chosen_db_in_app_dir(chosen)) {
		if (status_msg && status_sz > 0)
			copy_str(status_msg, status_sz, i18n(MSG_SET_DB_WRONG_DIR));
		return 0;
	}
	char norm[128];
	normalize_db_name(get_path_basename(chosen), norm, sizeof(norm));
	copy_str(edit->db_name, sizeof(edit->db_name), norm);
	return 1;
}

/**
 * @brief Returnerar markörens slutposition (antal tecken) för angivet textfält i inställningarna.
 */
static int settings_field_cursor_end(const StationSettings *edit, int active)
{
	switch (active) {
	case SET_FLD_CALL:     return utf8_display_width(edit->call);
	case SET_FLD_NAME:     return utf8_display_width(edit->name);
	case SET_FLD_QTH:      return utf8_display_width(edit->qth);
	case SET_FLD_GRID:     return utf8_display_width(edit->gridsquare);
	case SET_FLD_TIMEZONE: return utf8_display_width(edit->timezone);
	case SET_FLD_CQ_ZONE:  return utf8_display_width(edit->cq_zone);
	case SET_FLD_ITU_ZONE: return utf8_display_width(edit->itu_zone);
	case SET_FLD_STATE:    return utf8_display_width(edit->state);
	case SET_FLD_DISTRICT: return utf8_display_width(edit->district);
	case SET_FLD_COUNTY:   return utf8_display_width(edit->county);
	case SET_FLD_CLUB:     return utf8_display_width(edit->club);
	case SET_FLD_EMAIL:    return utf8_display_width(edit->email);
	case SET_FLD_QRZ_USER: return utf8_display_width(edit->qrz_username);
	case SET_FLD_QRZ_PASS: return utf8_display_width(edit->qrz_password);
	case SET_FLD_QRZ_API:  return utf8_display_width(edit->qrz_api_key);
	default: return 0;
	}
}

/**
 * @brief Återställer redigeringsindex (editing_index) efter en import/synk som sorterat om loggen.
 */
static void restore_editing_index_after_import(const QSOList *log_list, QSO *qso,
					       int *editing_index, int had_edit,
					       const QSO *orig_edited)
{
	if (!had_edit || !editing_index || !log_list || !orig_edited) return;
	int found_new_idx = -1;
	for (size_t k = 0; k < log_list->count; ++k) {
		const QSO *item = &log_list->items[k];
		if (strcasecmp(item->call, orig_edited->call) == 0 &&
		    strcmp(item->date, orig_edited->date) == 0 &&
		    strcmp(item->time_utc, orig_edited->time_utc) == 0 &&
		    strcasecmp(item->band, orig_edited->band) == 0) {
			found_new_idx = (int)k;
			break;
		}
	}
	*editing_index = found_new_idx;
	if (found_new_idx >= 0 && qso) {
		qso->id = log_list->items[found_new_idx].id;
	}
}

/**
 * @brief Byter aktiv SQLite3-databas, laddar om QSO-listan och nollställer markör-/redigeringstillstånd.
 * @return 0 vid framgång, -1 vid fel (återöppnar tidigare databas).
 */
int switch_station_database(StationSettings *st, QSO *qso, int *editing_index,
			    QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
			    const char *new_db_name, char *status_msg, size_t status_sz)
{
	if (st == NULL) return -1;

	char norm_name[128];
	normalize_db_name(new_db_name, norm_name, sizeof(norm_name));

	char new_path[PATH_MAX];
	resolve_db_path(norm_name, new_path, sizeof(new_path));

	char old_path[PATH_MAX];
	char old_db_name[128];
	copy_str(old_path, sizeof(old_path), LOG_FILE);
	copy_str(old_db_name, sizeof(old_db_name), st->db_name);

	ensure_app_data_dir();
	db_close();
	if (db_open(new_path) != 0) {
		if (old_path[0] != '\0') {
			db_open(old_path);
		}
		if (status_msg && status_sz > 0) {
			snprintf(status_msg, status_sz, i18n(MSG_SET_DB_OPEN_ERR), norm_name);
		}
		return -1;
	}

	copy_str(g_log_filename, sizeof(g_log_filename), new_path);
	copy_str(st->db_name, sizeof(st->db_name), norm_name);

	if (log_list != NULL) {
		log_list->count = 0;
		if (db_load_all_qsos(log_list) < 0) {
			db_close();
			if (old_path[0] != '\0') {
				(void)db_open(old_path);
			}
			copy_str(g_log_filename, sizeof(g_log_filename), old_path);
			copy_str(st->db_name, sizeof(st->db_name), old_db_name);
			log_list->count = 0;
			if (old_path[0] != '\0') {
				(void)db_load_all_qsos(log_list);
			}
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, i18n(MSG_SET_DB_LOAD_ERR),
					 norm_name);
			}
			return -1;
		}
		update_all_missing_qrbs(st, log_list);
	}
	invalidate_log_stats_cache();
	local_spot_clear();
	if (editing_index) *editing_index = -1;
	if (selected_log_pos) *selected_log_pos = 0;
	if (log_scroll_offset) *log_scroll_offset = 0;
	if (qso) qso->id = 0;

	if (status_msg && status_sz > 0) {
		snprintf(status_msg, status_sz, i18n(MSG_SET_DB_SWITCHED),
			 st->db_name, log_list ? log_list->count : 0);
	}
	return 0;
}

static const char *zone_source_label(ZoneGuessSource src)
{
	switch (src) {
	case ZONE_SRC_DXCC_CALL:        return i18n(MSG_SET_ZONE_SRC_CALL);
	case ZONE_SRC_DXCC_LOCATOR:     return i18n(MSG_SET_ZONE_SRC_CALL_LOC);
	case ZONE_SRC_PORTABLE_LOCATOR: return i18n(MSG_SET_ZONE_SRC_PORTABLE);
	case ZONE_SRC_LOCATOR_ONLY:     return i18n(MSG_SET_ZONE_SRC_LOC);
	default:                        return i18n(MSG_SET_ZONE_SRC_OFFLINE);
	}
}

static int autofill_station_zones_masked(StationSettings *st,
					 int allow_cq, int allow_itu,
					 int *auto_cq, int *auto_itu,
					 int clear_if_unknown,
					 char *status_out, size_t status_sz)
{
	if (st == NULL) return 0;

	char cq_trimmed[sizeof(st->cq_zone)];
	char itu_trimmed[sizeof(st->itu_zone)];
	copy_str(cq_trimmed, sizeof(cq_trimmed), st->cq_zone);
	copy_str(itu_trimmed, sizeof(itu_trimmed), st->itu_zone);
	trim_str(cq_trimmed);
	trim_str(itu_trimmed);

	int cq_empty = (cq_trimmed[0] == '\0');
	int itu_empty = (itu_trimmed[0] == '\0');
	int can_fill_cq = allow_cq && (cq_empty || (auto_cq != NULL && *auto_cq));
	int can_fill_itu = allow_itu && (itu_empty || (auto_itu != NULL && *auto_itu));

	if (!can_fill_cq && !can_fill_itu) return 0;

	ZoneGuessResult guess;
	int ok = guess_cq_itu_zones(st->call, st->gridsquare, &guess);
	int changed = 0;

	if (!ok) {
		if (clear_if_unknown) {
			if (!cq_empty && allow_cq && auto_cq && *auto_cq) {
				st->cq_zone[0] = '\0';
				*auto_cq = 0;
				changed = 1;
			}
			if (!itu_empty && allow_itu && auto_itu && *auto_itu) {
				st->itu_zone[0] = '\0';
				*auto_itu = 0;
				changed = 1;
			}
			if (changed && status_out && status_sz > 0) {
				copy_str(status_out, status_sz, i18n(MSG_SET_ZONE_CLEARED));
			}
		}
		return changed;
	}

	char cq_str[8], itu_str[8];
	snprintf(cq_str, sizeof(cq_str), "%d", guess.cq_zone);
	snprintf(itu_str, sizeof(itu_str), "%d", guess.itu_zone);

	int updated_cq = 0, updated_itu = 0;
	if (can_fill_cq) {
		if (strcmp(cq_trimmed, cq_str) != 0) {
			copy_str(st->cq_zone, sizeof(st->cq_zone), cq_str);
			changed = 1;
			updated_cq = 1;
		}
		if (auto_cq) *auto_cq = 1;
	}
	if (can_fill_itu) {
		if (strcmp(itu_trimmed, itu_str) != 0) {
			copy_str(st->itu_zone, sizeof(st->itu_zone), itu_str);
			changed = 1;
			updated_itu = 1;
		}
		if (auto_itu) *auto_itu = 1;
	}

	if (changed && status_out && status_sz > 0) {
		const char *src_txt = zone_source_label(guess.source);
		char ctry_sfx[80] = "";
		if (guess.country[0] != '\0') {
			snprintf(ctry_sfx, sizeof(ctry_sfx), " (%s)", dxcc_display_name(guess.country));
		}
		if (updated_cq && updated_itu) {
			snprintf(status_out, status_sz,
				 i18n(MSG_SET_ZONE_FILLED_BOTH),
				 cq_str, itu_str, src_txt, ctry_sfx);
		} else if (updated_cq) {
			snprintf(status_out, status_sz,
				 i18n(MSG_SET_ZONE_FILLED_CQ),
				 cq_str, src_txt, ctry_sfx);
		} else if (updated_itu) {
			snprintf(status_out, status_sz,
				 i18n(MSG_SET_ZONE_FILLED_ITU),
				 itu_str, src_txt, ctry_sfx);
		}
	}

	return changed;
}

int autofill_station_zones(StationSettings *st, int *auto_cq, int *auto_itu,
			   int clear_if_unknown,
			   char *status_out, size_t status_sz)
{
	return autofill_station_zones_masked(st, 1, 1, auto_cq, auto_itu,
					     clear_if_unknown,
					     status_out, status_sz);
}

/**
 * @brief Sparar ändrade stationsinställningar till station.conf och applicerar databas-, tema-, mus- och CAT-ändringar.
 */
int save_and_apply_settings(StationSettings *st, StationSettings *edit,
				    const char *orig_db_name,
				    QSO *qso, int *editing_index,
				    QSOList *log_list, int *selected_log_pos,
				    int *log_scroll_offset,
				    char *status_msg, size_t status_sz)
{
	trim_str(edit->call);
	to_upper_str(edit->call);
	if (edit->operator_call[0] != '\0' &&
	    ((st->call[0] != '\0' && strcasecmp(edit->operator_call, st->call) == 0) ||
	     (edit->call[0] != '\0' && strcasecmp(edit->operator_call, edit->call) == 0))) {
		edit->operator_call[0] = '\0';
	}
	to_upper_str(edit->gridsquare);
	to_upper_str(edit->state);
	trim_str(edit->club);
	to_upper_str(edit->club);
	trim_str(edit->cq_zone);
	trim_str(edit->itu_zone);
	trim_str(edit->district);
	trim_str(edit->email);
	normalize_db_name(edit->db_name, edit->db_name, sizeof(edit->db_name));

	int db_changed = (orig_db_name != NULL && strcmp(edit->db_name, orig_db_name) != 0);
	char target_db[128];
	copy_str(target_db, sizeof(target_db), edit->db_name);

	int rig_changed = (memcmp(&st->rig, &edit->rig, sizeof(RigConfig)) != 0);
	int lang_changed = (st->language != edit->language);

	/* Behåll föregående db_name i *st tills databasbytet har bekräftats */
	*st = *edit;
	if (db_changed && orig_db_name != NULL) {
		copy_str(st->db_name, sizeof(st->db_name), orig_db_name);
	}
	tui_apply_color_theme(st->theme);
	tui_set_mouse_enabled(st->mouse_enabled);
	if (lang_changed) {
		i18n_set_lang(st->language);
	}

	if (rig_changed) {
		if (st->rig.enabled && rig_cat_has_hamlib()) {
			rig_cat_start(&st->rig);
		} else {
			rig_cat_stop();
		}
	}

	if (db_changed) {
		int rc = switch_station_database(st, qso, editing_index, log_list,
						 selected_log_pos, log_scroll_offset,
						 target_db, status_msg, status_sz);
		int save_rc = save_station_settings(CONFIG_FILE, st);
		if (rc == 0 && status_msg && status_sz > 0) {
			if (save_rc != 0) {
				copy_str(status_msg, status_sz, i18n(MSG_SET_WARN_DB_CONF_SAVE));
			} else {
				snprintf(status_msg, status_sz, i18n(MSG_SET_SAVED_AND_DB),
					 st->db_name, log_list ? log_list->count : 0);
			}
		}
		if (rc != 0) return rc;
		return (save_rc != 0) ? -2 : 0;
	} else {
		if (save_station_settings(CONFIG_FILE, st) != 0) {
			copy_str(status_msg, status_sz, i18n(MSG_SET_ERR_SAVE_CONF));
			return -2;
		}
		copy_str(status_msg, status_sz, i18n(MSG_SET_SAVED));
		return 0;
	}
}

/**
 * @brief Kopierar ett F12-reglagefält från källa till mål utan att röra övriga fält.
 */
static void copy_settings_toggle_field(StationSettings *dst, const StationSettings *src, int field)
{
	if (dst == NULL || src == NULL) return;
	switch (field) {
	case SET_FLD_QRZ_MODE:
		dst->qrz_enabled = src->qrz_enabled;
		break;
	case SET_FLD_QRZ_LOG:
		dst->qrz_log_enabled = src->qrz_log_enabled;
		break;
	case SET_FLD_AUTO_RST:
		dst->auto_rst_59 = src->auto_rst_59;
		break;
	case SET_FLD_FILTER_LOG:
		dst->filter_log = src->filter_log;
		break;
	case SET_FLD_SHOW_STATS:
		dst->show_stats = src->show_stats;
		break;
	case SET_FLD_SHOW_SW:
		dst->show_space_weather = src->show_space_weather;
		break;
	case SET_FLD_SHOW_SMETER:
		dst->show_smeter = src->show_smeter;
		break;
	case SET_FLD_MOUSE:
		dst->mouse_enabled = src->mouse_enabled;
		break;
	case SET_FLD_LANGUAGE:
		dst->language = src->language;
		break;
	default:
		break;
	}
}

/**
 * @brief Sparar endast det nyss växlade F12-reglaget och lämnar osparade textfält orörda.
 */
static void persist_settings_toggle(StationSettings *st, const StationSettings *edit, int field,
				    char *status_msg, size_t status_sz)
{
	StationSettings disk;

	if (st == NULL || edit == NULL) return;
	disk = *st;
	copy_settings_toggle_field(&disk, edit, field);
	copy_settings_toggle_field(st, edit, field);
	if (field == SET_FLD_MOUSE) {
		tui_set_mouse_enabled(st->mouse_enabled);
	}
	if (field == SET_FLD_LANGUAGE) {
		i18n_set_lang(st->language);
	}
	if (save_station_settings(CONFIG_FILE, &disk) != 0) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_SET_ERR_SAVE_CONF));
		}
	}
}

/**
 * @brief Sparar tema och eget färgschema från senast sparade inställningar.
 * @return 0 vid framgång, -1 vid skrivfel.
 */
static int persist_settings_theme(StationSettings *st, const StationSettings *edit,
				  char *status_msg, size_t status_sz)
{
	StationSettings disk;

	if (st == NULL || edit == NULL) return -1;
	disk = *st;
	disk.theme = edit->theme;
	disk.custom_theme = edit->custom_theme;
	st->theme = edit->theme;
	st->custom_theme = edit->custom_theme;
	tui_set_custom_theme(&st->custom_theme);
	tui_apply_color_theme(st->theme);
	if (save_station_settings(CONFIG_FILE, &disk) != 0) {
		if (status_msg && status_sz > 0) {
			copy_str(status_msg, status_sz, i18n(MSG_SET_ERR_SAVE_CONF));
		}
		return -1;
	}
	return 0;
}

static void save_and_exit_settings(StationSettings *st, StationSettings *edit,
				   const char *orig_db_name,
				   QSO *qso, int *editing_index,
				   QSOList *log_list, int *selected_log_pos,
				   int *log_scroll_offset,
				   int auto_cq, int auto_itu,
				   const char *zone_notice,
				   char *status_msg, size_t status_sz)
{
	save_and_apply_settings(st, edit, orig_db_name, qso, editing_index,
				log_list, selected_log_pos, log_scroll_offset,
				status_msg, status_sz);
	if (status_msg && status_sz > 0 &&
	    strcmp(status_msg, i18n(MSG_SET_SAVED)) == 0 &&
	    (auto_cq || auto_itu) &&
	    zone_notice && zone_notice[0] != '\0' &&
	    (st->cq_zone[0] != '\0' || st->itu_zone[0] != '\0')) {
		snprintf(status_msg, status_sz, i18n(MSG_SET_SAVED_NOTE), zone_notice);
	}
}

/**
 * @brief Hanterar inställningsdialogen (F12) där användaren kan redigera min stations signal, namn, QTH,
 * lokator, tidszon, färgschema, databas, autofyll samt utföra import (F5), export (F6) och loggtömning.
 * @param st Stationsinställningar.
 * @param qso Aktuellt QSO i huvudfönstret.
 * @param editing_index Index för redigerat QSO (-1 vid nytt).
 * @param log_list Logglistan.
 * @param selected_log_pos Pekare till vald rad i loggen.
 * @param log_scroll_offset Pekare till loggens rullningsposition.
 * @param status_msg Buffer för statusmeddelande.
 * @param status_sz Storlek på statusbuffert.
 */
void run_settings_modal(StationSettings *st, QSO *qso, int *editing_index,
			QSOList *log_list, int *selected_log_pos, int *log_scroll_offset,
			char *status_msg, size_t status_sz)
{
	StationSettings edit = *st;
	trim_str(edit.club);
	to_upper_str(edit.club);
	normalize_db_name(edit.db_name, edit.db_name, sizeof(edit.db_name));
	char orig_db_name[128];
	copy_str(orig_db_name, sizeof(orig_db_name), edit.db_name);

	int had_qrz_creds = (st->qrz_username[0] != '\0' && st->qrz_password[0] != '\0');
	int user_changed_qrz_log = 0;
	int auto_cq = 0;
	int auto_itu = 0;
	int user_cleared_cq = 0;
	int user_cleared_itu = 0;
	char zone_notice[192] = "";
	int active = SET_FLD_CALL;
	int cursor_pos = utf8_display_width(edit.call);

	if (autofill_station_zones_masked(&edit, 1, 1, &auto_cq, &auto_itu, 0,
					  zone_notice, sizeof(zone_notice))) {
		copy_str(status_msg, status_sz, zone_notice);
	}

	while (1) {
		if (tui_quit_requested()) {
			return;
		}
		int cur_y = 3, cur_x = 20;
		draw_settings_dialog_view(&edit, active, cursor_pos, log_list, status_msg, &cur_y, &cur_x);
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == KEY_F(10) || ch == 17) {
			save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
					       log_list, selected_log_pos, log_scroll_offset,
					       auto_cq, auto_itu, zone_notice,
					       status_msg, status_sz);
			tui_request_quit();
			return;
		}
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
				if (fk != ERR && (mev.bstate & (BUTTON1_CLICKED | BUTTON1_PRESSED))) {
					ch = fk;
				} else if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					int clicked_fld = settings_hit_test(mev.y, mev.x);
					if (clicked_fld >= 0) {
						active = clicked_fld;
						cursor_pos = settings_field_cursor_end(&edit, active);
						if (!is_settings_text_field(clicked_fld)) {
							ch = '\n';
						} else {
							continue;
						}
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == ERR) {
			continue;
		} else if (ch == KEY_F(12)) {
			save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
					       log_list, selected_log_pos, log_scroll_offset,
					       auto_cq, auto_itu, zone_notice,
					       status_msg, status_sz);
			(void)tui_consume_settings_request();
			return;
		} else if (ch == 27) {
			/* Esc avbryter utan att spara osparade ändringar i edit */
			tui_apply_color_theme(st->theme);
			if (status_msg && status_sz > 0) {
				copy_str(status_msg, status_sz, i18n(MSG_SET_CLOSED_UNSAVED));
			}
			(void)tui_consume_settings_request();
			return;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(&edit, 5);
			(void)tui_consume_settings_request();
			tui_apply_color_theme(edit.theme);
			continue;
		} else if ((active == SET_FLD_DB_PICK || active == SET_FLD_DB_NAME) &&
			   (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int picked = pick_database_with_dialog(&edit, status_msg, status_sz);
			if (picked && strcmp(edit.db_name, orig_db_name) != 0) {
				save_and_apply_settings(st, &edit, orig_db_name, qso, editing_index,
							log_list, selected_log_pos, log_scroll_offset,
							status_msg, status_sz);
				copy_str(orig_db_name, sizeof(orig_db_name), st->db_name);
				edit = *st;
			} else if (picked && status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, i18n(MSG_SET_DB_ALREADY_ACTIVE), edit.db_name);
			}
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_DB_BACKUP && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (db_is_open() && db_backup_rotate(LOG_FILE) == 0) {
				snprintf(status_msg, status_sz, i18n(MSG_SET_BACKUP_OK),
					 get_path_basename(LOG_FILE));
			} else {
				copy_str(status_msg, status_sz, i18n(MSG_SET_BACKUP_ERR));
			}
			continue;
		} else if (active == SET_FLD_CONTEST_MODE && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (run_contest_setup_modal(st, &edit, orig_db_name, qso, editing_index,
						    log_list, selected_log_pos, log_scroll_offset,
						    status_msg, status_sz)) {
				edit = *st;
				break;
			}
			continue;
		} else if (active == SET_FLD_CUSTOM_THEME && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int changed = run_color_theme_editor(&edit);
			if (changed) {
				edit.theme = THEME_CUSTOM;
				tui_set_custom_theme(&edit.custom_theme);
				tui_apply_color_theme(THEME_CUSTOM);
				if (persist_settings_theme(st, &edit, status_msg, status_sz) == 0) {
					copy_str(status_msg, status_sz, i18n(MSG_SET_CUSTOM_THEME_SAVED));
				}
			} else {
				tui_set_custom_theme(&edit.custom_theme);
				tui_apply_color_theme(edit.theme);
			}
			continue;
		} else if (active == SET_FLD_IMPORT_ADIF && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			char chosen_path[PATH_MAX] = {0};
			int chosen = run_file_dialog(i18n(MSG_SET_ADIF_IMPORT_TITLE), ".", ".adi;.adif", chosen_path, sizeof(chosen_path), 0, NULL);
			if (chosen && chosen_path[0] != '\0') {
				QSO orig_edited;
				int had_edit = 0;
				if (editing_index && *editing_index >= 0 && log_list && (size_t)*editing_index < log_list->count) {
					orig_edited = log_list->items[*editing_index];
					had_edit = 1;
				}
				int added = import_qsos_from_adif(chosen_path, log_list, &edit);
				if (added < 0) {
					snprintf(status_msg, status_sz, i18n(MSG_SET_ADIF_READ_ERR), get_path_basename(chosen_path));
				} else if (added == 0) {
					snprintf(status_msg, status_sz, i18n(MSG_SET_ADIF_NO_NEW), get_path_basename(chosen_path));
				} else {
					snprintf(status_msg, status_sz, i18n(MSG_SET_ADIF_IMPORTED), added, get_path_basename(chosen_path));
					restore_editing_index_after_import(log_list, qso, editing_index, had_edit, &orig_edited);
					if (selected_log_pos && log_list && log_list->count > 0) {
						*selected_log_pos = 0;
					}
				}
			} else {
				copy_str(status_msg, status_sz, i18n(MSG_SET_ADIF_CANCELLED));
			}
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_EXPORT_ADIF && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			run_export_dialog(&edit, qso, editing_index, log_list, 0, status_msg, status_sz);
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_EXPORT_CSV && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			run_export_dialog(&edit, qso, editing_index, log_list, 1, status_msg, status_sz);
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_EXPORT_CABRILLO && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			run_cabrillo_export_modal(&edit, log_list, status_msg, status_sz);
			if (tui_quit_requested()) return;
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_QRZ_SYNC_UP && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			sync_unhandled_qsos_to_qrz(log_list, &edit, status_msg, status_sz);
			if (qso && editing_index && *editing_index >= 0 && log_list && (size_t)*editing_index < log_list->count) {
				qso->handled = log_list->items[*editing_index].handled;
			}
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_QRZ_SYNC_DOWN && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (edit.qrz_api_key[0] == '\0') {
				copy_str(status_msg, status_sz, i18n(MSG_SET_QRZ_NO_KEY));
				tui_apply_color_theme(edit.theme);
				continue;
			}

			draw_progress_modal(i18n(MSG_SET_QRZ_SYNC_TITLE), i18n(MSG_SET_QRZ_FETCHING));

			QSO orig_edited;
			int had_edit = 0;
			if (editing_index && *editing_index >= 0 && log_list && (size_t)*editing_index < log_list->count) {
				orig_edited = log_list->items[*editing_index];
				had_edit = 1;
			}

			char err_buf[256] = "";
			char *adif_data = NULL;
			size_t adif_sz = 0;
			int fetch_ok = qrz_logbook_fetch(edit.qrz_api_key, &adif_data, &adif_sz, err_buf, sizeof(err_buf));
			if (!fetch_ok) {
				snprintf(status_msg, status_sz, i18n(MSG_SET_QRZ_FAIL), err_buf[0] ? err_buf : i18n(MSG_SET_UNKNOWN_ERR));
			} else {
				int added = import_qsos_from_memory(adif_data ? adif_data : "", adif_sz, log_list, &edit, 1, i18n(MSG_SET_QRZ_SYNCING_FROM));
				if (added < 0) {
					copy_str(status_msg, status_sz, i18n(MSG_SET_QRZ_PARSE_ERR));
				} else if (added == 0) {
					copy_str(status_msg, status_sz, i18n(MSG_SET_QRZ_NO_NEW));
				} else {
					snprintf(status_msg, status_sz, i18n(MSG_SET_QRZ_SYNCED_FROM), added);
					restore_editing_index_after_import(log_list, qso, editing_index, had_edit, &orig_edited);
					if (selected_log_pos && log_list && log_list->count > 0) {
						*selected_log_pos = 0;
					}
				}
			}
			if (adif_data) free(adif_data);
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_RIG_CAT && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (!rig_cat_has_hamlib()) {
				copy_str(status_msg, status_sz, i18n(MSG_SET_NO_HAMLIB_MSG));
			} else {
				StationSettings rig_st = *st;
				rig_st.rig = edit.rig;
				if (run_rig_settings_editor(&rig_st, status_msg, status_sz)) {
					st->rig = rig_st.rig;
					edit.rig = rig_st.rig;
				}
			}
			(void)tui_consume_settings_request();
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_NET_SYNC && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			if (run_net_sync_settings_modal(&edit, status_msg, status_sz)) {
				st->net_sync = edit.net_sync;
				if (save_station_settings(CONFIG_FILE, st) != 0) {
					copy_str(status_msg, status_sz, i18n(MSG_SET_ERR_SAVE_CONF));
				}
			}
			tui_apply_color_theme(edit.theme);
			continue;
		} else if (active == SET_FLD_THEME && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int ret = run_theme_dropdown(&edit, log_list, status_msg);
			if (ret == 4) {
				save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
						       log_list, selected_log_pos, log_scroll_offset,
						       auto_cq, auto_itu, zone_notice,
						       status_msg, status_sz);
				return;
			} else if (ret > 0) {
				(void)persist_settings_theme(st, &edit, status_msg, status_sz);
				if (ret == 2) {
					active = (active + 1) % STATION_FIELD_COUNT;
				} else if (ret == 3) {
					active = (active + STATION_FIELD_COUNT - 1) % STATION_FIELD_COUNT;
				}
			}
			continue;
		} else if (active == SET_FLD_CLEAR_LOG && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			int confirm = 0;
			while (1) {
				int box_h = 7, box_w = 46;
				int by = (LINES - box_h) / 2;
				int bx = (COLS - box_w) / 2;
				attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
				for (int r = 0; r < box_h; ++r) {
					mvhline(by + r, bx, ' ', box_w);
				}
				mvprintw(by + 1, bx + 2, "%s", i18n(MSG_SET_CLEAR_WARN1));
				mvprintw(by + 2, bx + 2, "%s", i18n(MSG_SET_CLEAR_WARN2));
				attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

				attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				mvprintw(by + 4, bx + 4, "%s", i18n(MSG_SET_CLEAR_PROMPT));
				attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				refresh();

				wint_t cwch = 0;
				int cres = tui_poll_get_wch(-1, &cwch);
				int cch = (cres == ERR) ? ERR : ((cres == KEY_CODE_YES || cwch < 256) ? (int)cwch : -2);
				if (cch == KEY_MOUSE) {
					MEVENT mev;
					(void)getmouse(&mev);
					continue;
				}
				if (cch == 'j' || cch == 'J' || cch == 'y' || cch == 'Y' ||
				    cch == 'k' || cch == 'K' || cch == 's' || cch == 'S' ||
				    cch == 'o' || cch == 'O') {
					confirm = 1;
					break;
				} else if (cch == 'n' || cch == 'N' || cch == 'e' || cch == 'E' ||
					   cch == 27 || cch == KEY_F(12)) {
					confirm = 0;
					break;
				}
			}
			if (confirm) {
				if (clear_log_book(log_list, st) == 0) {
					if (qso) qso->id = 0;
					if (editing_index) *editing_index = -1;
					if (selected_log_pos) *selected_log_pos = 0;
					if (log_scroll_offset) *log_scroll_offset = 0;
					copy_str(status_msg, status_sz, i18n(MSG_SET_CLEAR_OK));
				} else {
					copy_str(status_msg, status_sz, i18n(MSG_SET_CLEAR_ERR));
				}
				tui_apply_color_theme(st->theme);
				tui_set_mouse_enabled(st->mouse_enabled);
				return;
			} else {
				tui_apply_color_theme(edit.theme);
				tui_set_mouse_enabled(st->mouse_enabled);
			}
			continue;
		} else if (is_settings_toggle_field(active) &&
			   (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ' || ch == '\n' || ch == '\r' || ch == KEY_ENTER)) {
			if (active == SET_FLD_QRZ_MODE) {
				edit.qrz_enabled = (ch == KEY_LEFT) ? (edit.qrz_enabled + 2) % 3 : (edit.qrz_enabled + 1) % 3;
			} else if (active == SET_FLD_QRZ_LOG) {
				user_changed_qrz_log = 1;
				edit.qrz_log_enabled = (ch == KEY_LEFT) ? (edit.qrz_log_enabled + 2) % 3 : (edit.qrz_log_enabled + 1) % 3;
			} else if (active == SET_FLD_AUTO_RST) {
				edit.auto_rst_59 = !edit.auto_rst_59;
			} else if (active == SET_FLD_FILTER_LOG) {
				edit.filter_log = !edit.filter_log;
			} else if (active == SET_FLD_SHOW_STATS) {
				edit.show_stats = !edit.show_stats;
			} else if (active == SET_FLD_SHOW_SW) {
				edit.show_space_weather = !edit.show_space_weather;
			} else if (active == SET_FLD_SHOW_SMETER) {
				int sm = (edit.show_smeter >= 0 && edit.show_smeter <= 3) ? edit.show_smeter : SMETER_MODE_DX;
				edit.show_smeter = (ch == KEY_LEFT) ? (sm + 3) % 4 : (sm + 1) % 4;
			} else if (active == SET_FLD_MOUSE) {
				edit.mouse_enabled = !edit.mouse_enabled;
			} else if (active == SET_FLD_LANGUAGE) {
				edit.language = (ch == KEY_LEFT)
					? (I18nLang)((edit.language + I18N_LANG_COUNT - 1) % I18N_LANG_COUNT)
					: (I18nLang)((edit.language + 1) % I18N_LANG_COUNT);
			}
			persist_settings_toggle(st, &edit, active, status_msg, status_sz);
			continue;
		} else if (ch == 19 || (is_settings_text_field(active) && (ch == '\n' || ch == '\r' || ch == KEY_ENTER))) {
			save_and_exit_settings(st, &edit, orig_db_name, qso, editing_index,
					       log_list, selected_log_pos, log_scroll_offset,
					       auto_cq, auto_itu, zone_notice,
					       status_msg, status_sz);
			(void)tui_consume_settings_request();
			return;
		} else if (ch == '\t' || ch == KEY_DOWN) {
			active = (active + 1) % STATION_FIELD_COUNT;
			cursor_pos = settings_field_cursor_end(&edit, active);
		} else if (ch == KEY_BTAB || ch == KEY_UP) {
			active = (active + STATION_FIELD_COUNT - 1) % STATION_FIELD_COUNT;
			cursor_pos = settings_field_cursor_end(&edit, active);
		} else if (!is_settings_text_field(active) && !is_settings_toggle_field(active) &&
			   COLS >= 92 && (ch == KEY_LEFT || ch == KEY_RIGHT)) {
			/* Snabbhopp mellan vänster och höger kolumn på åtgärdsrader */
			if (active < SET_LEFT_COL_COUNT && ch == KEY_RIGHT) {
				int target = SET_LEFT_COL_COUNT + active;
				if (target >= STATION_FIELD_COUNT) target = STATION_FIELD_COUNT - 1;
				active = target;
			} else if (active >= SET_LEFT_COL_COUNT && ch == KEY_LEFT) {
				int target = active - SET_LEFT_COL_COUNT;
				if (target >= SET_LEFT_COL_COUNT) target = SET_LEFT_COL_COUNT - 1;
				active = target;
			}
			cursor_pos = settings_field_cursor_end(&edit, active);
		} else if (is_settings_text_field(active)) {
			char *buf = (active == SET_FLD_CALL) ? edit.call :
				    (active == SET_FLD_NAME) ? edit.name :
				    (active == SET_FLD_QTH) ? edit.qth :
				    (active == SET_FLD_GRID) ? edit.gridsquare :
				    (active == SET_FLD_TIMEZONE) ? edit.timezone :
				    (active == SET_FLD_CQ_ZONE) ? edit.cq_zone :
				    (active == SET_FLD_ITU_ZONE) ? edit.itu_zone :
				    (active == SET_FLD_STATE) ? edit.state :
				    (active == SET_FLD_DISTRICT) ? edit.district :
				    (active == SET_FLD_COUNTY) ? edit.county :
				    (active == SET_FLD_CLUB) ? edit.club :
				    (active == SET_FLD_EMAIL) ? edit.email :
				    (active == SET_FLD_QRZ_USER) ? edit.qrz_username :
				    (active == SET_FLD_QRZ_PASS) ? edit.qrz_password : edit.qrz_api_key;
			size_t max_len = (active == SET_FLD_CALL) ? sizeof(edit.call) :
					 (active == SET_FLD_NAME) ? sizeof(edit.name) :
					 (active == SET_FLD_QTH) ? sizeof(edit.qth) :
					 (active == SET_FLD_GRID) ? sizeof(edit.gridsquare) :
					 (active == SET_FLD_TIMEZONE) ? sizeof(edit.timezone) :
					 (active == SET_FLD_CQ_ZONE) ? sizeof(edit.cq_zone) :
					 (active == SET_FLD_ITU_ZONE) ? sizeof(edit.itu_zone) :
					 (active == SET_FLD_STATE) ? sizeof(edit.state) :
					 (active == SET_FLD_DISTRICT) ? sizeof(edit.district) :
					 (active == SET_FLD_COUNTY) ? sizeof(edit.county) :
					 (active == SET_FLD_CLUB) ? sizeof(edit.club) :
					 (active == SET_FLD_EMAIL) ? sizeof(edit.email) :
					 (active == SET_FLD_QRZ_API) ? sizeof(edit.qrz_api_key) : 33;

			int text_modified = 0;
			if (ch == KEY_LEFT) {
				if (cursor_pos > 0) cursor_pos--;
			} else if (ch == KEY_RIGHT) {
				int total_c = utf8_display_width(buf);
				if (cursor_pos < total_c) cursor_pos++;
			} else if (ch == KEY_HOME) {
				cursor_pos = 0;
			} else if (ch == KEY_END) {
				cursor_pos = utf8_display_width(buf);
			} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(buf, &cursor_pos);
				text_modified = 1;
			} else if (ch == KEY_DC) {
				buf[0] = '\0';
				cursor_pos = 0;
				text_modified = 1;
			} else if (input_res == OK && wch >= 32 && wch != 127) {
				if ((active == SET_FLD_QRZ_USER || active == SET_FLD_QRZ_PASS) && strlen(buf) >= 32) {
					continue;
				}
				if ((active == SET_FLD_CQ_ZONE || active == SET_FLD_ITU_ZONE) &&
				    (wch < '0' || wch > '9' || strlen(buf) >= 2)) {
					continue;
				}
				if (active == SET_FLD_CALL || active == SET_FLD_GRID ||
				    active == SET_FLD_STATE || active == SET_FLD_CLUB) {
					wch = towupper(wch);
				}
				char u8[8];
				size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(buf, max_len, &cursor_pos, u8, u8_len);
				text_modified = 1;
				if ((active == SET_FLD_QRZ_USER || active == SET_FLD_QRZ_PASS) &&
				    !had_qrz_creds && !user_changed_qrz_log &&
				    edit.qrz_username[0] != '\0' && edit.qrz_password[0] != '\0' &&
				    edit.qrz_log_enabled == QRZ_LOG_OFF) {
					edit.qrz_log_enabled = QRZ_LOG_MANUAL;
				}
			}

			if (text_modified) {
				if (active == SET_FLD_CQ_ZONE) {
					auto_cq = 0;
					user_cleared_cq = (edit.cq_zone[0] == '\0');
				} else if (active == SET_FLD_ITU_ZONE) {
					auto_itu = 0;
					user_cleared_itu = (edit.itu_zone[0] == '\0');
				} else if (active == SET_FLD_CALL || active == SET_FLD_GRID) {
					char znote[192] = "";
					if (autofill_station_zones_masked(&edit,
									  !user_cleared_cq,
									  !user_cleared_itu,
									  &auto_cq, &auto_itu, 1,
									  znote, sizeof(znote))) {
						copy_str(zone_notice, sizeof(zone_notice), znote);
						copy_str(status_msg, status_sz, znote);
					}
				}
			}
		}
	}
}
