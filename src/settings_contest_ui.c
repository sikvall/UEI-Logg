/**
 * @file settings_contest_ui.c
 * @brief Tävlingssetup och Cabrillo-export från inställningsdialogen (F12).
 */

#include "settings.h"
#include "contest.h"
#include "db.h"
#include "i18n.h"
#include "tui.h"
#include "util.h"
#include "file_dialog.h"
#include "help.h"
#include <errno.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

/**
 * @brief Öppnar en interaktiv dialog för Cabrillo 3.0-export, förifylld från station.conf + contest_meta.
 */
/**
 * @brief Öppnar en .contest-fil i extern terminal-editor ($EDITOR / nano / vi) och återställer TUI.
 */
static int run_editor_exec(const char *editor, const char *file_path)
{
	pid_t pid = fork();
	if (pid < 0) return -1;
	if (pid == 0) {
		execlp(editor, editor, file_path, (char *)NULL);
		_exit(127);
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) return -1;
	}
	if (WIFEXITED(status)) return WEXITSTATUS(status);
	return -1;
}

static void contest_open_in_editor(const char *file_path)
{
	if (!file_path || file_path[0] == '\0') return;
	const char *ed = getenv("EDITOR");
	if (!ed || ed[0] == '\0') ed = getenv("VISUAL");
	if (!ed || ed[0] == '\0') ed = "nano";

	def_prog_mode();
	endwin();
	int rc = run_editor_exec(ed, file_path);
	if (rc != 0 && strcmp(ed, "vi") != 0) {
		(void)run_editor_exec("vi", file_path);
	}
	reset_prog_mode();
	refresh();
}

/**
 * @brief Föreslår ett databasnamn utifrån vald tävlingsprofil och aktuell månad (t.ex. nac_2026-12.sq3).
 */
static void suggest_contest_db_name(const char *rule_file, char *out, size_t out_sz)
{
	char base[64];
	copy_str(base, sizeof(base), rule_file ? rule_file : "contest");
	char *dot = strrchr(base, '.');
	if (dot) *dot = '\0';

	time_t now = time(NULL);
	struct tm tm_u;
	gmtime_r(&now, &tm_u);
	snprintf(out, out_sz, "%s_%04d-%02d.sq3", base, tm_u.tm_year + 1900, tm_u.tm_mon + 1);
}

/**
 * @brief Interaktiv "Starta ny tävling / Contest Mode"-dialog i F12.
 * @return 1 om Contest/DX-mode ändrades eller ny tävlingsdatabas startades, 0 vid Esc.
 */
int run_contest_setup_modal(StationSettings *st, StationSettings *edit,
				   char *orig_db_name, QSO *qso, int *editing_index,
				   QSOList *log_list, int *selected_log_pos,
				   int *log_scroll_offset,
				   char *status_msg, size_t status_sz)
{
	char rule_files[32][128];
	int rule_count = contest_list_rule_files(rule_files, 32);
	if (rule_count == 0) {
		copy_str(status_msg, status_sz, i18n(MSG_CTSET_NO_RULES));
		return 0;
	}

	ContestState cur_cs;
	contest_state_load_from_db(&cur_cs, log_list);

	int rule_idx = 0;
	if (cur_cs.rule_file[0] != '\0') {
		for (int i = 0; i < rule_count; ++i) {
			if (strcasecmp(rule_files[i], cur_cs.rule_file) == 0) {
				rule_idx = i;
				break;
			}
		}
	}

	ContestRule sel_rule;
	char load_err[128] = "";
	char full_p[PATH_MAX + 160];
	snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
	contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err));

	char db_name[128];
	char suggested_db[128];
	char suggested_exch[64];
	suggested_db[0] = '\0';
	suggested_exch[0] = '\0';
	if (cur_cs.enabled) {
		copy_str(db_name, sizeof(db_name), edit->db_name);
	} else {
		suggest_contest_db_name(rule_files[rule_idx], db_name, sizeof(db_name));
		copy_str(suggested_db, sizeof(suggested_db), db_name);
	}
	char my_exch[64];
	copy_str(my_exch, sizeof(my_exch), cur_cs.my_exch[0] ? cur_cs.my_exch : sel_rule.my_exch);
	copy_str(suggested_exch, sizeof(suggested_exch), sel_rule.my_exch);
	char my_call[32];
	copy_str(my_call, sizeof(my_call), cur_cs.my_call);
	char my_grid[16];
	copy_str(my_grid, sizeof(my_grid), cur_cs.my_grid);
	char my_qth[64];
	copy_str(my_qth, sizeof(my_qth), cur_cs.my_qth);

	enum {
		CS_RULE = 0, CS_DB = 1, CS_EXCH = 2, CS_CALL = 3,
		CS_GRID = 4, CS_QTH = 5, CS_START = 6, CS_DX = 7, CS_COUNT = 8
	};
	int active = 0;
	int cursor_pos = 0;
	char modal_note[128] = "";

	while (1) {
		erase();
		int dw = (COLS >= 80) ? 74 : COLS - 4;
		if (dw < 54) dw = COLS - 2;
		int dh = 20;
		if (dh > LINES - 2) dh = LINES - 2;
		int ty = (LINES - dh) / 2;
		int lx = (COLS - dw) / 2;

		draw_box_with_title(ty, lx, dh, dw, i18n(MSG_CTSET_TITLE), 1);

		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(ty + 1, lx + 3, i18n(MSG_CTSET_CUR_MODE),
			 cur_cs.enabled ? "CONTEST-MODE " : i18n(MSG_CTSET_MODE_DX),
			 cur_cs.enabled ? cur_cs.rule.id : "");
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

		int colon_x = lx + 21;
		int fw = dw - 25;
		if (fw < 16) fw = 16;
		int cy = ty + 3, cx = colon_x + 2;

		char rule_disp[96];
		snprintf(rule_disp, sizeof(rule_disp), "< %s >", rule_files[rule_idx]);
		draw_settings_action_row(ty + 3, colon_x, colon_x + 2, fw, i18n(MSG_CTSET_LBL_PROFILE),
					 rule_disp, (active == CS_RULE), 0, &cy, &cx);

		attron(COLOR_PAIR(load_err[0] ? CP_STATUS_WARN : CP_LABEL));
		if (load_err[0]) {
			char err_clip[160];
			utf8_pad_or_clip(err_clip, sizeof(err_clip), load_err, (dw > 22) ? (dw - 22) : 1, 0);
			mvprintw(ty + 4, lx + 3, i18n(MSG_CTSET_RULE_ERR), (int)strlen(err_clip), err_clip);
		} else {
			char name_clip[160];
			utf8_pad_or_clip(name_clip, sizeof(name_clip), sel_rule.name, (dw > 32) ? (dw - 32) : 1, 0);
			mvprintw(ty + 4, lx + 3, i18n(MSG_CTSET_RULE_INFO),
				 (int)strlen(name_clip), name_clip, sel_rule.sent_tpl, sel_rule.rcvd_tpl);
		}
		attroff(COLOR_PAIR(load_err[0] ? CP_STATUS_WARN : CP_LABEL));

		draw_field_aligned(ty + 6,  colon_x, i18n(MSG_CTSET_LBL_DB),    db_name, fw, active == CS_DB,   cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 7,  colon_x, i18n(MSG_CTSET_LBL_EXCH),  my_exch, fw, active == CS_EXCH, cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 8,  colon_x, i18n(MSG_CTSET_LBL_PCALL), my_call, fw, active == CS_CALL, cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 9,  colon_x, i18n(MSG_CTSET_LBL_PGRID), my_grid, fw, active == CS_GRID, cursor_pos, &cy, &cx);
		draw_field_aligned(ty + 10, colon_x, i18n(MSG_CTSET_LBL_PQTH),  my_qth,  fw, active == CS_QTH,  cursor_pos, &cy, &cx);

		draw_settings_action_row(ty + 12, colon_x, colon_x + 2, fw, i18n(MSG_CTSET_LBL_START),
					 i18n(MSG_CTSET_HINT_START), active == CS_START, 0, &cy, &cx);
		draw_settings_action_row(ty + 13, colon_x, colon_x + 2, fw, i18n(MSG_CTSET_LBL_DX),
					 i18n(MSG_CTSET_HINT_DX), active == CS_DX, 0, &cy, &cx);

		if (modal_note[0]) {
			char note_clip[160];
			utf8_pad_or_clip(note_clip, sizeof(note_clip), modal_note, (dw > 6) ? (dw - 6) : 1, 0);
			attron(COLOR_PAIR(CP_STATUS_OK) | A_BOLD);
			mvprintw(ty + dh - 4, lx + 3, "%s", note_clip);
			attroff(COLOR_PAIR(CP_STATUS_OK) | A_BOLD);
		}
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(ty + dh - 2, lx + 3, "%s", i18n(MSG_CTSET_FOOTER));
		attroff(COLOR_PAIR(CP_LABEL));

		int is_text = (active >= CS_DB && active <= CS_QTH);
		curs_set(is_text ? 1 : 0);
		if (is_text) move(cy, cx);
		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		int ch = (res == ERR) ? ERR : ((res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			(void)getmouse(&mev);
			continue;
		}
		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(edit, 8);
			(void)tui_consume_settings_request();
			if (tui_quit_requested()) return 0;
			continue;
		} else if (ch == 27 || ch == KEY_F(12)) {
			return 0;
		} else if (ch == KEY_UP || ch == KEY_BTAB) {
			active = (active + CS_COUNT - 1) % CS_COUNT;
			cursor_pos = 0;
		} else if (ch == KEY_DOWN || ch == '\t') {
			active = (active + 1) % CS_COUNT;
			cursor_pos = 0;
		} else if (active == CS_RULE && (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ')) {
			if (rule_count <= 0) continue;
			int step = (ch == KEY_LEFT) ? -1 : +1;
			rule_idx = (rule_idx + step + rule_count) % rule_count;
			snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
			contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err));
			if (!cur_cs.enabled) {
				if (db_name[0] == '\0' || strcmp(db_name, suggested_db) == 0) {
					suggest_contest_db_name(rule_files[rule_idx], db_name,
								sizeof(db_name));
					copy_str(suggested_db, sizeof(suggested_db), db_name);
				}
				if (my_exch[0] == '\0' || strcmp(my_exch, suggested_exch) == 0) {
					copy_str(my_exch, sizeof(my_exch), sel_rule.my_exch);
					copy_str(suggested_exch, sizeof(suggested_exch),
						 sel_rule.my_exch);
				}
			}
		} else if (active == CS_RULE && (ch == 'e' || ch == 'E')) {
			if (rule_count <= 0) continue;
			snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
			contest_open_in_editor(full_p);
			if (contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err)) == 0) {
				snprintf(modal_note, sizeof(modal_note), i18n(MSG_CTSET_RELOADED), rule_files[rule_idx]);
			}
		} else if (active == CS_RULE && (ch == 'n' || ch == 'N')) {
			char new_name[64];
			char src_tpl[PATH_MAX + 64], dst_new[PATH_MAX + 96];
			snprintf(src_tpl, sizeof(src_tpl), "%s/TEMPLATE.contest", get_contests_dir_path());
			int seq_n = rule_count + 1;
			do {
				snprintf(new_name, sizeof(new_name), "egen-tavling-%d.contest", seq_n++);
				snprintf(dst_new, sizeof(dst_new), "%s/%s", get_contests_dir_path(), new_name);
			} while (access(dst_new, F_OK) == 0 && seq_n < 10000);
			FILE *in = fopen(src_tpl, "r");
			FILE *out = in ? fopen(dst_new, "w") : NULL;
			if (in && out) {
				char buf[512];
				size_t n;
				while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
				fclose(out);
				fclose(in);
				contest_open_in_editor(dst_new);
				rule_count = contest_list_rule_files(rule_files, 32);
				if (rule_count <= 0) {
					copy_str(modal_note, sizeof(modal_note), i18n(MSG_CTSET_NO_RULES_SHORT));
					continue;
				}
				if (rule_idx >= rule_count) rule_idx = 0;
				for (int i = 0; i < rule_count; ++i) {
					if (strcasecmp(rule_files[i], new_name) == 0) {
						rule_idx = i;
						break;
					}
				}
				snprintf(full_p, sizeof(full_p), "%s/%s", get_contests_dir_path(), rule_files[rule_idx]);
				contest_rule_load_file(full_p, &sel_rule, load_err, sizeof(load_err));
				if (!cur_cs.enabled) {
					if (db_name[0] == '\0' || strcmp(db_name, suggested_db) == 0) {
						suggest_contest_db_name(rule_files[rule_idx], db_name,
									sizeof(db_name));
						copy_str(suggested_db, sizeof(suggested_db), db_name);
					}
					if (my_exch[0] == '\0' ||
					    strcmp(my_exch, suggested_exch) == 0) {
						copy_str(my_exch, sizeof(my_exch), sel_rule.my_exch);
						copy_str(suggested_exch, sizeof(suggested_exch),
							 sel_rule.my_exch);
					}
				}
				snprintf(modal_note, sizeof(modal_note), i18n(MSG_CTSET_CREATED), new_name);
			} else {
				if (in) fclose(in);
				if (out) fclose(out);
			}
		} else if ((active == CS_START || active == CS_RULE) &&
			   (ch == '\n' || ch == '\r' || ch == KEY_ENTER)) {
			if (active == CS_RULE) {
				active = CS_START;
				continue;
			}
			if (rule_count <= 0 || load_err[0] != '\0') {
				copy_str(modal_note, sizeof(modal_note), i18n(MSG_CTSET_FIX_RULE_FIRST));
				continue;
			}
			trim_str(db_name);
			if (db_name[0] != '\0') {
				normalize_db_name(db_name, edit->db_name, sizeof(edit->db_name));
			}
			{
				int apply_rc = save_and_apply_settings(st, edit, orig_db_name, qso,
								       editing_index, log_list,
								       selected_log_pos,
								       log_scroll_offset,
								       status_msg, status_sz);
				if (apply_rc != 0) {
					if (apply_rc == -2) {
						copy_str(modal_note, sizeof(modal_note),
							 i18n(MSG_SET_ERR_SAVE_CONF));
					} else {
						snprintf(modal_note, sizeof(modal_note),
							 i18n(MSG_CTSET_DB_ERR), edit->db_name);
					}
					continue;
				}
			}
			ContestState new_cs;
			contest_state_init(&new_cs);
			new_cs.enabled = 1;
			copy_str(new_cs.rule_file, sizeof(new_cs.rule_file), rule_files[rule_idx]);
			new_cs.rule = sel_rule;
			copy_str(new_cs.my_exch, sizeof(new_cs.my_exch), my_exch);
			to_upper_str(my_call);
			to_upper_str(my_grid);
			copy_str(new_cs.my_call, sizeof(new_cs.my_call), my_call);
			copy_str(new_cs.my_grid, sizeof(new_cs.my_grid), my_grid);
			copy_str(new_cs.my_qth, sizeof(new_cs.my_qth), my_qth);
			new_cs.overwrite_mode = cur_cs.overwrite_mode;
			if (contest_state_save_to_db(&new_cs) != 0) {
				copy_str(modal_note, sizeof(modal_note), i18n(MSG_CT_STATE_SAVE_ERR));
				continue;
			}
			snprintf(status_msg, status_sz, i18n(MSG_CTSET_ACTIVATED),
				 sel_rule.id, st->db_name);
			return 1;
		} else if (active == CS_DX && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ')) {
			{
				int apply_rc = save_and_apply_settings(st, edit, orig_db_name, qso,
								       editing_index, log_list,
								       selected_log_pos,
								       log_scroll_offset,
								       status_msg, status_sz);
				if (apply_rc != 0) {
					if (apply_rc == -2) {
						copy_str(modal_note, sizeof(modal_note),
							 i18n(MSG_SET_ERR_SAVE_CONF));
					} else {
						snprintf(modal_note, sizeof(modal_note),
							 i18n(MSG_CTSET_DB_ERR), edit->db_name);
					}
					continue;
				}
			}
			cur_cs.enabled = 0;
			if (contest_state_save_to_db(&cur_cs) != 0) {
				cur_cs.enabled = 1;
				copy_str(modal_note, sizeof(modal_note), i18n(MSG_CT_STATE_SAVE_ERR));
				continue;
			}
			copy_str(status_msg, status_sz, i18n(MSG_CTSET_BACK_TO_DX));
			return 1;
		} else if (is_text) {
			char *buf = (active == CS_DB) ? db_name :
				    (active == CS_EXCH) ? my_exch :
				    (active == CS_CALL) ? my_call :
				    (active == CS_GRID) ? my_grid : my_qth;
			size_t bsz = (active == CS_DB) ? sizeof(db_name) :
				     (active == CS_EXCH) ? sizeof(my_exch) :
				     (active == CS_CALL) ? sizeof(my_call) :
				     (active == CS_GRID) ? sizeof(my_grid) : sizeof(my_qth);
			if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(buf, &cursor_pos);
			} else if (ch == KEY_DC) {
				buf[0] = '\0';
				cursor_pos = 0;
			} else if (ch == KEY_LEFT && cursor_pos > 0) {
				cursor_pos--;
			} else if (ch == KEY_RIGHT && cursor_pos < utf8_display_width(buf)) {
				cursor_pos++;
			} else if (res == OK && wch >= 32 && wch != 127) {
				if (active == CS_CALL || active == CS_GRID) wch = towupper(wch);
				char u8[8];
				size_t u8l = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(buf, bsz, &cursor_pos, u8, u8l);
			}
		}
	}
}

void run_cabrillo_export_modal(const StationSettings *edit, const QSOList *log_list,
				      char *status_msg, size_t status_sz)
{
	if (log_list == NULL || log_list->count == 0) {
		copy_str(status_msg, status_sz, i18n(MSG_CAB_EMPTY_LOG));
		return;
	}

	static const char * const CAT_OP_OPTS[]   = { "SINGLE-OP", "MULTI-OP", "CHECKLOG" };
	static const char * const CAT_BAND_OPTS[] = { "ALL", "160M", "80M", "40M", "20M", "15M", "10M", "6M", "2M" };
	static const char * const CAT_PWR_OPTS[]  = { "HIGH", "LOW", "QRP" };
	static const char * const CAT_MODE_OPTS[] = { "SSB", "CW", "MIXED", "FM", "RTTY", "DIGI" };
	static const char * const CAT_ASS_OPTS[]  = { "NON-ASSISTED", "ASSISTED" };
	static const char * const CAT_ST_OPTS[]   = { "FIXED", "PORTABLE", "MOBILE" };
	static const char * const CAT_TX_OPTS[]   = { "ONE", "TWO", "UNLIMITED" };

	CabrilloMeta meta;
	cabrillo_meta_init_defaults(&meta, edit);
	{
		char saved_ops[128] = "";
		if (!db_is_open() || db_get_meta("cabrillo_operators", saved_ops, sizeof(saved_ops)) != 1 || saved_ops[0] == '\0') {
			cabrillo_meta_apply_log_operators(&meta, log_list);
		}
	}

	enum {
		CAB_CONTEST = 0,
		CAB_CALLSIGN,
		CAB_NAME,
		CAB_CITY,
		CAB_GRID,
		CAB_EMAIL,
		CAB_CLUB,
		CAB_OPERATORS,
		CAB_SCORE,
		CAB_SOAPBOX,
		CAB_CAT_OP,
		CAB_CAT_BAND,
		CAB_CAT_PWR,
		CAB_CAT_MODE,
		CAB_CAT_ASS,
		CAB_CAT_ST,
		CAB_CAT_TX,
		CAB_EXPORT_BTN,
		CAB_FIELD_COUNT
	};

	UiBoxRect hits[CAB_FIELD_COUNT];
	int active = CAB_CONTEST;
	int cursor_pos = utf8_display_width(meta.contest);

	while (1) {
		for (int i = 0; i < CAB_FIELD_COUNT; ++i) {
			hits[i] = (UiBoxRect){ -1, -1, -1, -1 };
		}

		erase();
		draw_top_bar(edit);
		draw_box_with_title(1, 0, LINES - 2, COLS, i18n(MSG_CAB_TITLE), 1);

		int cur_y = 3, cur_x = 20;
		int two_cols = (COLS >= 90);
		int content_top = (LINES >= 25) ? 3 : 2;
		int content_bottom = LINES - 4;
		int avail = content_bottom - content_top + 1;
		if (avail < 1) avail = 1;

		int mid_x = COLS / 2;
		int lx = 2, lw = two_cols ? (mid_x - 3) : (COLS - 4);
		int rx = mid_x + 2, rw = COLS - rx - 2;
		int label_w = 14;
		int l_colon = lx + label_w, l_fcol = l_colon + 2;
		int l_fw = lw - label_w - 3;
		if (l_fw > 30) l_fw = 30;
		if (l_fw < 14) l_fw = 14;

		int r_colon = rx + label_w, r_fcol = r_colon + 2;
		int r_fw = rw - label_w - 3;
		if (r_fw > 26) r_fw = 26;
		if (r_fw < 14) r_fw = 14;

		if (two_cols) {
			attron(COLOR_PAIR(CP_BORDER));
			for (int ry = content_top; ry <= content_bottom; ++ry) {
				mvaddch(ry, mid_x, ACS_VLINE);
			}
			attroff(COLOR_PAIR(CP_BORDER));
		}

		/* Vänster: Stations- & tävlingsuppgifter (0..9) */
		const char *l_labels[10] = {
			i18n(MSG_CAB_LBL_CONTEST), i18n(MSG_FLD_CALL), i18n(MSG_FLD_NAME),
			i18n(MSG_CAB_LBL_CITY), i18n(MSG_FLD_LOCATOR), i18n(MSG_SET_LBL_EMAIL),
			i18n(MSG_SET_LBL_CLUB), i18n(MSG_CAB_LBL_OPERATORS),
			i18n(MSG_CAB_LBL_SCORE), i18n(MSG_CAB_LBL_SOAPBOX)
		};
		char *l_ptrs[10] = {
			meta.contest, meta.callsign, meta.name, meta.address_city, meta.grid_locator,
			meta.email, meta.club, meta.operators, meta.claimed_score, meta.soapbox
		};
		size_t l_maxs[10] = {
			sizeof(meta.contest), sizeof(meta.callsign), sizeof(meta.name),
			sizeof(meta.address_city), sizeof(meta.grid_locator), sizeof(meta.email),
			sizeof(meta.club), sizeof(meta.operators), sizeof(meta.claimed_score),
			sizeof(meta.soapbox)
		};

		/* Höger: Cabrillo-kategorier (10..16) + Exportknapp (17) */
		const char *r_labels[7] = {
			i18n(MSG_KB_OPERATOR), "Band", i18n(MSG_CAB_LBL_POWER), "Mode",
			i18n(MSG_CAB_LBL_ASSISTED), "Station", i18n(MSG_CAB_LBL_TX)
		};
		char *r_ptrs[7] = {
			meta.cat_operator, meta.cat_band, meta.cat_power, meta.cat_mode,
			meta.cat_assisted, meta.cat_station, meta.cat_transmitter
		};

		if (two_cols) {
			draw_settings_group_header(content_top, lx, lw, i18n(MSG_CAB_GRP_STATION));
			for (int i = 0; i < 10 && (content_top + 1 + i) <= content_bottom; ++i) {
				int y = content_top + 1 + i;
				hits[i] = (UiBoxRect){ y, y, lx, lx + lw - 1 };
				draw_field_aligned(y, l_colon, l_labels[i], l_ptrs[i], l_fw,
						   active == i, cursor_pos, &cur_y, &cur_x);
			}

			draw_settings_group_header(content_top, rx, rw, i18n(MSG_CAB_GRP_CATS));
			for (int i = 0; i < 7 && (content_top + 1 + i) <= content_bottom; ++i) {
				int idx = CAB_CAT_OP + i;
				int y = content_top + 1 + i;
				hits[idx] = (UiBoxRect){ y, y, rx, rx + rw - 1 };
				draw_settings_toggle_row(y, r_colon, r_fcol, r_fw, r_labels[i],
							 r_ptrs[i], active == idx, &cur_y, &cur_x);
			}
			int btn_y = content_top + 9;
			if (btn_y <= content_bottom) {
				hits[CAB_EXPORT_BTN] = (UiBoxRect){ btn_y, btn_y, rx, rx + rw - 1 };
				draw_settings_action_row(btn_y, r_colon, r_fcol, r_fw, i18n(MSG_KB_EXPORT),
							 i18n(MSG_CAB_BTN_SAVE),
							 active == CAB_EXPORT_BTN, 0, &cur_y, &cur_x);
			}
		} else {
			int scroll = (active >= avail) ? (active - avail + 1) : 0;
			for (int i = 0; i < avail && (scroll + i) < CAB_FIELD_COUNT; ++i) {
				int idx = scroll + i;
				int y = content_top + i;
				hits[idx] = (UiBoxRect){ y, y, lx, lx + lw - 1 };
				if (idx < 10) {
					draw_field_aligned(y, l_colon, l_labels[idx], l_ptrs[idx], l_fw,
							   active == idx, cursor_pos, &cur_y, &cur_x);
				} else if (idx < CAB_EXPORT_BTN) {
					draw_settings_toggle_row(y, l_colon, l_fcol, l_fw,
								 r_labels[idx - CAB_CAT_OP],
								 r_ptrs[idx - CAB_CAT_OP],
								 active == idx, &cur_y, &cur_x);
				} else {
					draw_settings_action_row(y, l_colon, l_fcol, l_fw, i18n(MSG_KB_EXPORT),
								 i18n(MSG_CAB_BTN_SAVE),
								 active == idx, 0, &cur_y, &cur_x);
				}
			}
		}

		{
			char fclip[160];
			utf8_pad_or_clip(fclip, sizeof(fclip),
					 i18n(MSG_CAB_FOOTER),
					 (COLS > 6) ? (COLS - 6) : 1, 0);
			mvprintw(LINES - 3, 3, "%s", fclip);
		}
		{
			UiKeyBarContext cb_ctx;
			memset(&cb_ctx, 0, sizeof(cb_ctx));
			cb_ctx.view = KEYBAR_VIEW_CABRILLO;
			tui_draw_keybar(&cb_ctx);
		}
		curs_set(active < 10 ? 1 : 0);
		move(cur_y, cur_x);
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR : ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;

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
					int hit = -1;
					for (int i = 0; i < CAB_FIELD_COUNT; ++i) {
						if (hits[i].y1 >= 0 && mev.y >= hits[i].y1 && mev.y <= hits[i].y2 &&
						    mev.x >= hits[i].x1 && mev.x <= hits[i].x2) {
							hit = i;
							break;
						}
					}
					if (hit >= 0) {
						active = hit;
						cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
						if (active >= 10) ch = '\n';
						else continue;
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

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			return;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(edit, 8);
			if (tui_quit_requested()) return;
			continue;
		} else if (ch == 27) {
			copy_str(status_msg, status_sz, i18n(MSG_CAB_CANCELLED));
			return;
		} else if (ch == KEY_F(12) || (active == CAB_EXPORT_BTN && (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' '))) {
			to_upper_str(meta.contest);
			to_upper_str(meta.callsign);
			to_upper_str(meta.grid_locator);
			trim_str(meta.club);
			to_upper_str(meta.club);
			to_upper_str(meta.operators);
			cabrillo_meta_save_to_db(&meta);

			char def_name[128];
			snprintf(def_name, sizeof(def_name), "%s_%s.cbr",
				 meta.callsign[0] ? meta.callsign : "QSOLOG",
				 meta.contest[0] ? meta.contest : "CONTEST");
			for (char *p = def_name; *p; ++p) {
				if (*p == '/' || *p == ' ' || *p == '\\') *p = '-';
			}

			char chosen_path[PATH_MAX] = {0};
			int chosen = run_file_dialog(i18n(MSG_CAB_TITLE), ".", ".cbr;.log",
						     chosen_path, sizeof(chosen_path), 1, def_name);
			if (!chosen || chosen_path[0] == '\0') {
				copy_str(status_msg, status_sz, i18n(MSG_CAB_CANCELLED));
				return;
			}

			int exported = export_qsos_cabrillo(chosen_path, log_list, edit, &meta);
			if (exported < 0) {
				snprintf(status_msg, status_sz, i18n(MSG_CAB_SAVE_ERR),
					 get_path_basename(chosen_path));
			} else {
				snprintf(status_msg, status_sz, i18n(MSG_CAB_EXPORTED),
					 exported, get_path_basename(chosen_path));
			}
			return;
		} else if (ch == '\t' || ch == KEY_DOWN) {
			active = (active + 1) % CAB_FIELD_COUNT;
			cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
		} else if (ch == KEY_BTAB || ch == KEY_UP) {
			active = (active + CAB_FIELD_COUNT - 1) % CAB_FIELD_COUNT;
			cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
		} else if (active >= CAB_CAT_OP && active <= CAB_CAT_TX &&
			   (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ' || ch == '\n' || ch == '\r' || ch == KEY_ENTER)) {
			const char * const *opts = NULL;
			int opt_cnt = 0;
			size_t dst_sz = 32;
			char *dst = r_ptrs[active - CAB_CAT_OP];
			switch (active) {
			case CAB_CAT_OP:   opts = CAT_OP_OPTS;   opt_cnt = 3; dst_sz = sizeof(meta.cat_operator); break;
			case CAB_CAT_BAND: opts = CAT_BAND_OPTS; opt_cnt = 9; dst_sz = sizeof(meta.cat_band); break;
			case CAB_CAT_PWR:  opts = CAT_PWR_OPTS;  opt_cnt = 3; dst_sz = sizeof(meta.cat_power); break;
			case CAB_CAT_MODE: opts = CAT_MODE_OPTS; opt_cnt = 6; dst_sz = sizeof(meta.cat_mode); break;
			case CAB_CAT_ASS:  opts = CAT_ASS_OPTS;  opt_cnt = 2; dst_sz = sizeof(meta.cat_assisted); break;
			case CAB_CAT_ST:   opts = CAT_ST_OPTS;   opt_cnt = 3; dst_sz = sizeof(meta.cat_station); break;
			case CAB_CAT_TX:   opts = CAT_TX_OPTS;   opt_cnt = 3; dst_sz = sizeof(meta.cat_transmitter); break;
			default: break;
			}
			if (opts && opt_cnt > 0) {
				int cur = 0;
				for (int k = 0; k < opt_cnt; ++k) {
					if (strcasecmp(dst, opts[k]) == 0) { cur = k; break; }
				}
				cur = (ch == KEY_LEFT) ? (cur + opt_cnt - 1) % opt_cnt : (cur + 1) % opt_cnt;
				copy_str(dst, dst_sz, opts[cur]);
			}
		} else if (active < 10) {
			char *buf = l_ptrs[active];
			size_t max_len = l_maxs[active];
			if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
				active = (active + 1) % CAB_FIELD_COUNT;
				cursor_pos = (active < 10) ? utf8_display_width(l_ptrs[active]) : 0;
			} else if (ch == KEY_LEFT) {
				if (cursor_pos > 0) cursor_pos--;
			} else if (ch == KEY_RIGHT) {
				int tot = utf8_display_width(buf);
				if (cursor_pos < tot) cursor_pos++;
			} else if (ch == KEY_HOME) {
				cursor_pos = 0;
			} else if (ch == KEY_END) {
				cursor_pos = utf8_display_width(buf);
			} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
				utf8_backspace_at(buf, &cursor_pos);
			} else if (ch == KEY_DC) {
				buf[0] = '\0';
				cursor_pos = 0;
			} else if (input_res == OK && wch >= 32 && wch != 127) {
				if (active == CAB_CONTEST || active == CAB_CALLSIGN ||
				    active == CAB_GRID || active == CAB_CLUB ||
				    active == CAB_OPERATORS) {
					wch = towupper(wch);
				}
				char u8[8];
				size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
				utf8_insert_char_at(buf, max_len, &cursor_pos, u8, u8_len);
			}
		}
	}
}
