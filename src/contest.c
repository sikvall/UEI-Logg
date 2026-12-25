/**
 * @file contest.c
 * @brief Implementering av tävlingsmotorn (Contest Mode) för UEI-Logg.
 *
 * Ren C11-modul utan ncurses-beroende så att all tävlingslogik kan testas
 * deterministiskt i bin/testing.
 */

#include "contest.h"
#include "db.h"
#include "dxcc.h"
#include "qrb.h"
#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/**
 * @brief Normaliserar bandnamn till kompakt format utan mellanslag och i gemener (t.ex. "20 m" -> "20m").
 */
static void normalize_band_key(const char *in, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!in) return;
	size_t j = 0;
	for (size_t i = 0; in[i] != '\0' && j + 1 < out_sz; ++i) {
		if (!isspace((unsigned char)in[i])) {
			out[j++] = (char)tolower((unsigned char)in[i]);
		}
	}
	out[j] = '\0';
}

/**
 * @brief Grupperar trafiksätt till bred kategori vid DUPE- och mode-jämförelse (USB/LSB -> SSB).
 */
static void normalize_mode_key(const char *in, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!in) return;
	char tmp[16];
	copy_str(tmp, sizeof(tmp), in);
	trim_str(tmp);
	to_upper_str(tmp);
	if (strcmp(tmp, "USB") == 0 || strcmp(tmp, "LSB") == 0 || strcmp(tmp, "R-SSB") == 0) {
		copy_str(out, out_sz, "SSB");
	} else {
		copy_str(out, out_sz, tmp);
	}
}

/**
 * @brief Kontrollerar om en sträng ser ut som en signalrapport (2-3 siffror, t.ex. 59 eller 599).
 */
static int looks_like_rst(const char *tok)
{
	if (!tok || tok[0] == '\0') return 0;
	size_t len = strlen(tok);
	if (len < 2 || len > 3) return 0;
	for (size_t i = 0; i < len; ++i) {
		if (!isdigit((unsigned char)tok[i])) return 0;
	}
	/* Första siffran (readability) 1-5, andra (strength) 1-9 */
	if (tok[0] < '1' || tok[0] > '5') return 0;
	if (tok[1] < '1' || tok[1] > '9') return 0;
	if (len == 3 && (tok[2] < '1' || tok[2] > '9')) return 0;
	return 1;
}

/**
 * @brief Kontrollerar om en sträng är ett positivt heltal (för löpnummer).
 */
static int parse_positive_int(const char *s)
{
	if (!s || s[0] == '\0') return 0;
	for (const char *p = s; *p != '\0'; ++p) {
		if (!isdigit((unsigned char)*p)) return 0;
	}
	int v = atoi(s);
	return (v > 0) ? v : 0;
}

/**
 * @brief Delar en mellanslagsseparerad mallsträng i enskilda ord (tokens).
 */
static int split_tokens(const char *src, char tokens[][32], int max_tokens)
{
	if (!src || max_tokens <= 0) return 0;
	int count = 0;
	const char *p = src;
	while (*p != '\0' && count < max_tokens) {
		while (*p != '\0' && isspace((unsigned char)*p)) p++;
		if (*p == '\0') break;
		size_t j = 0;
		while (*p != '\0' && !isspace((unsigned char)*p) && j + 1 < 32) {
			tokens[count][j++] = *p++;
		}
		tokens[count][j] = '\0';
		while (*p != '\0' && !isspace((unsigned char)*p)) p++;
		count++;
	}
	return count;
}

/**
 * @brief Kontrollerar om ett nyckelord i mallen är ett känt reserverat nyckelord.
 */
static int is_keyword(const char *tok, const char *kw)
{
	return (tok && kw && strcasecmp(tok, kw) == 0);
}

static int is_grid_kw(const char *tok)
{
	return is_keyword(tok, "GRID") || is_keyword(tok, "LOC");
}

static int is_rest_of_line_kw(const char *tok)
{
	return is_keyword(tok, "QTH") || is_keyword(tok, "NAME") ||
	       is_keyword(tok, "EXCH") || is_keyword(tok, "NOTE");
}

/**
 * @brief Initierar ContestState till säkra standardvärden (DX-mode).
 */
void contest_state_init(ContestState *cs)
{
	if (!cs) return;
	memset(cs, 0, sizeof(*cs));
	cs->enabled = 0;
	cs->work_mode = CONTEST_WORK_RUN;
	cs->next_nr = 1;
	cs->overwrite_mode = 1;
}

/**
 * @brief Returnerar standard-RST utifrån trafiksätt ("599" för CW/RTTY/DIGI, annars "59").
 */
static const char *contest_default_rst_for_mode(const char *mode)
{
	if (!mode || mode[0] == '\0') return "59";
	if (strcasecmp(mode, "CW") == 0 || strcasecmp(mode, "RTTY") == 0 ||
	    strcasecmp(mode, "PSK31") == 0 || strcasecmp(mode, "DIGI") == 0 ||
	    strcasecmp(mode, "FT8") == 0 || strcasecmp(mode, "FT4") == 0) {
		return "599";
	}
	return "59";
}

/**
 * @brief Läser in och validerar en .contest-regelfil från disk.
 * @return 0 vid framgång, -1 vid fil- eller valideringsfel (meddelande i err_buf).
 */
int contest_rule_load_file(const char *path, ContestRule *rule, char *err_buf, size_t err_sz)
{
	if (err_buf && err_sz > 0) err_buf[0] = '\0';
	if (!path || !rule) {
		if (err_buf) copy_str(err_buf, err_sz, i18n(MSG_CT_ERR_BAD_PATH));
		return -1;
	}

	FILE *fp = fopen(path, "r");
	if (!fp) {
		if (err_buf) snprintf(err_buf, err_sz, i18n(MSG_CT_ERR_OPEN_FILE), get_path_basename(path));
		return -1;
	}

	memset(rule, 0, sizeof(*rule));
	copy_str(rule->filename, sizeof(rule->filename), get_path_basename(path));
	copy_str(rule->default_band, sizeof(rule->default_band), "20 m");
	copy_str(rule->default_mode, sizeof(rule->default_mode), "SSB");
	copy_str(rule->sent_tpl, sizeof(rule->sent_tpl), "NR RST");
	copy_str(rule->rcvd_tpl, sizeof(rule->rcvd_tpl), "NR RST");
	rule->dupe_rule = CONTEST_DUPE_BAND_MODE;
	rule->mult_rule = CONTEST_MULT_NONE;
	rule->score_model = CONTEST_SCORE_QSO_ONLY;

	char line[256];
	int lineno = 0;
	while (fgets(line, sizeof(line), fp) != NULL) {
		lineno++;
		trim_str(line);
		if (line[0] == '\0' || line[0] == '#' || line[0] == ';') continue;

		char *eq = strchr(line, '=');
		if (!eq) {
			if (err_buf) {
				snprintf(err_buf, err_sz, i18n(MSG_CT_ERR_MISSING_EQ), rule->filename, lineno);
			}
			fclose(fp);
			return -1;
		}
		*eq = '\0';
		char *key = line;
		char *val = eq + 1;
		trim_str(key);
		trim_str(val);

		if (strcasecmp(key, "ID") == 0) {
			copy_str(rule->id, sizeof(rule->id), val);
		} else if (strcasecmp(key, "NAME") == 0) {
			copy_str(rule->name, sizeof(rule->name), val);
		} else if (strcasecmp(key, "BANDS") == 0) {
			rule->band_count = 0;
			char tmp[256];
			copy_str(tmp, sizeof(tmp), val);
			char *saveptr = NULL;
			char *tok = strtok_r(tmp, ",;", &saveptr);
			while (tok && rule->band_count < CONTEST_MAX_BANDS) {
				trim_str(tok);
				if (tok[0] != '\0') {
					format_band_display(tok, rule->bands[rule->band_count],
							    sizeof(rule->bands[0]));
					rule->band_count++;
				}
				tok = strtok_r(NULL, ",;", &saveptr);
			}
		} else if (strcasecmp(key, "MODES") == 0) {
			rule->mode_count = 0;
			char tmp[256];
			copy_str(tmp, sizeof(tmp), val);
			char *saveptr = NULL;
			char *tok = strtok_r(tmp, ",;", &saveptr);
			while (tok && rule->mode_count < CONTEST_MAX_MODES) {
				trim_str(tok);
				if (tok[0] != '\0') {
					to_upper_str(tok);
					copy_str(rule->modes[rule->mode_count],
						 sizeof(rule->modes[0]), tok);
					rule->mode_count++;
				}
				tok = strtok_r(NULL, ",;", &saveptr);
			}
		} else if (strcasecmp(key, "DEFAULT_BAND") == 0) {
			format_band_display(val, rule->default_band, sizeof(rule->default_band));
		} else if (strcasecmp(key, "DEFAULT_MODE") == 0) {
			copy_str(rule->default_mode, sizeof(rule->default_mode), val);
			to_upper_str(rule->default_mode);
		} else if (strcasecmp(key, "SENT") == 0) {
			copy_str(rule->sent_tpl, sizeof(rule->sent_tpl), val);
		} else if (strcasecmp(key, "RCVD") == 0) {
			copy_str(rule->rcvd_tpl, sizeof(rule->rcvd_tpl), val);
		} else if (strcasecmp(key, "MY_EXCH") == 0) {
			copy_str(rule->my_exch, sizeof(rule->my_exch), val);
		} else if (strcasecmp(key, "DUPE") == 0) {
			if (strcasecmp(val, "BAND_MODE") == 0) rule->dupe_rule = CONTEST_DUPE_BAND_MODE;
			else if (strcasecmp(val, "BAND") == 0) rule->dupe_rule = CONTEST_DUPE_BAND;
			else if (strcasecmp(val, "ONCE") == 0) rule->dupe_rule = CONTEST_DUPE_ONCE;
			else {
				if (err_buf) {
					snprintf(err_buf, err_sz, i18n(MSG_CT_ERR_BAD_DUPE),
						 rule->filename, lineno, val);
				}
				fclose(fp);
				return -1;
			}
		} else if (strcasecmp(key, "MULT") == 0) {
			if (strcasecmp(val, "NONE") == 0) rule->mult_rule = CONTEST_MULT_NONE;
			else if (strcasecmp(val, "DXCC_BAND") == 0) rule->mult_rule = CONTEST_MULT_DXCC_BAND;
			else if (strcasecmp(val, "GRID4") == 0) rule->mult_rule = CONTEST_MULT_GRID4;
			else if (strcasecmp(val, "EXCH_BAND") == 0) rule->mult_rule = CONTEST_MULT_EXCH_BAND;
			else if (strcasecmp(val, "CQZ_BAND") == 0) rule->mult_rule = CONTEST_MULT_CQZ_BAND;
			else if (strcasecmp(val, "DXCC_BAND+CQZ_BAND") == 0) rule->mult_rule = CONTEST_MULT_DXCC_CQZ_BAND;
			else {
				if (err_buf) {
					snprintf(err_buf, err_sz, i18n(MSG_CT_ERR_BAD_MULT),
						 rule->filename, lineno, val);
				}
				fclose(fp);
				return -1;
			}
		} else if (strcasecmp(key, "SCORE") == 0) {
			if (strcasecmp(val, "NONE") == 0) rule->score_model = CONTEST_SCORE_NONE;
			else if (strcasecmp(val, "QSO_ONLY") == 0) rule->score_model = CONTEST_SCORE_QSO_ONLY;
			else if (strcasecmp(val, "QSO_X_MULT") == 0) rule->score_model = CONTEST_SCORE_QSO_X_MULT;
			else if (strcasecmp(val, "AM_TEST") == 0) rule->score_model = CONTEST_SCORE_AM_TEST;
			else if (strcasecmp(val, "CQWW") == 0) rule->score_model = CONTEST_SCORE_CQWW;
			else if (strcasecmp(val, "NAC_KM_GRID4") == 0) rule->score_model = CONTEST_SCORE_NAC_KM_GRID4;
			else if (strcasecmp(val, "SAC_SCAND") == 0) rule->score_model = CONTEST_SCORE_SAC_SCAND;
			else if (strcasecmp(val, "SMP_10KM_PWR") == 0) rule->score_model = CONTEST_SCORE_SMP_10KM_PWR;
			else {
				if (err_buf) {
					snprintf(err_buf, err_sz, i18n(MSG_CT_ERR_BAD_SCORE),
						 rule->filename, lineno, val);
				}
				fclose(fp);
				return -1;
			}
		}
	}
	fclose(fp);

	if (rule->id[0] == '\0') {
		copy_str(rule->id, sizeof(rule->id), rule->filename);
		char *dot = strrchr(rule->id, '.');
		if (dot) *dot = '\0';
		to_upper_str(rule->id);
	}
	if (rule->name[0] == '\0') {
		copy_str(rule->name, sizeof(rule->name), rule->id);
	}

	/* Skanna mallar för snabbflaggor */
	char toks[CONTEST_MAX_TOKENS][32];
	int n_sent = split_tokens(rule->sent_tpl, toks, CONTEST_MAX_TOKENS);
	for (int i = 0; i < n_sent; ++i) {
		if (is_keyword(toks[i], "NR")) rule->has_nr_sent = 1;
	}
	int n_rcvd = split_tokens(rule->rcvd_tpl, toks, CONTEST_MAX_TOKENS);
	for (int i = 0; i < n_rcvd; ++i) {
		if (is_grid_kw(toks[i])) rule->has_grid_rcvd = 1;
		if (is_keyword(toks[i], "CQZ")) rule->has_cqz_rcvd = 1;
	}
	return 0;
}

static int cmp_rule_name(const void *a, const void *b)
{
	return strcasecmp((const char *)a, (const char *)b);
}

/**
 * @brief Listar tillgängliga .contest-filer i ~/.ueilogg/contests/ (exkl. TEMPLATE.contest).
 * @return Antal hittade regelfiler.
 */
int contest_list_rule_files(char names[][128], int max_names)
{
	if (!names || max_names <= 0) return 0;
	ensure_contests_seeded();
	const char *dir_path = get_contests_dir_path();
	DIR *dir = opendir(dir_path);
	if (!dir) return 0;

	int count = 0;
	struct dirent *ent;
	while ((ent = readdir(dir)) != NULL && count < max_names) {
		const char *n = ent->d_name;
		if (n[0] == '.') continue;
		size_t len = strlen(n);
		if (len <= 8 || strcasecmp(n + len - 8, ".contest") != 0) continue;
		if (strcasecmp(n, "TEMPLATE.contest") == 0) continue;
		copy_str(names[count], 128, n);
		count++;
	}
	closedir(dir);

	if (count > 1) {
		qsort(names, (size_t)count, 128, cmp_rule_name);
	}
	return count;
}

/**
 * @brief Laddar ContestState från den öppna SQLite-databasens contest_meta-tabell.
 * @return 1 om Contest Mode är aktivt, 0 om DX-mode.
 */
int contest_state_load_from_db(ContestState *cs, const QSOList *list)
{
	if (!cs) return 0;
	contest_state_init(cs);
	if (!db_is_open()) return 0;

	char buf[128];
	if (db_get_meta("contest_enabled", buf, sizeof(buf)) == 1 && atoi(buf) == 1) {
		cs->enabled = 1;
	}
	if (db_get_meta("contest_rule", buf, sizeof(buf)) == 1) {
		copy_str(cs->rule_file, sizeof(cs->rule_file), buf);
	}
	if (db_get_meta("contest_my_exch", buf, sizeof(buf)) == 1) {
		copy_str(cs->my_exch, sizeof(cs->my_exch), buf);
	}
	if (db_get_meta("contest_work_mode", buf, sizeof(buf)) == 1) {
		cs->work_mode = (atoi(buf) == CONTEST_WORK_SP) ? CONTEST_WORK_SP : CONTEST_WORK_RUN;
	}
	if (db_get_meta("contest_my_call", buf, sizeof(buf)) == 1) {
		copy_str(cs->my_call, sizeof(cs->my_call), buf);
	}
	if (db_get_meta("contest_my_grid", buf, sizeof(buf)) == 1) {
		copy_str(cs->my_grid, sizeof(cs->my_grid), buf);
	}
	if (db_get_meta("contest_my_qth", buf, sizeof(buf)) == 1) {
		copy_str(cs->my_qth, sizeof(cs->my_qth), buf);
	}
	if (db_get_meta("contest_overwrite_mode", buf, sizeof(buf)) == 1) {
		cs->overwrite_mode = (atoi(buf) == 0) ? 0 : 1;
	}

	if (cs->rule_file[0] != '\0') {
		ensure_contests_seeded();
		char full_path[PATH_MAX];
		snprintf(full_path, sizeof(full_path), "%s/%s",
			 get_contests_dir_path(), cs->rule_file);
		char err[128];
		if (contest_rule_load_file(full_path, &cs->rule, err, sizeof(err)) != 0) {
			cs->enabled = 0;
		}
	} else {
		cs->enabled = 0;
	}

	cs->next_nr = contest_compute_next_nr_for_rule(&cs->rule, list);
	return cs->enabled;
}

/**
 * @brief Sparar aktivt ContestState till den öppna databasens contest_meta-tabell i en transaktion.
 */
int contest_state_save_to_db(const ContestState *cs)
{
	if (!cs || !db_is_open()) return -1;
	int in_tx = (db_begin_transaction() == 0);
	int rc = 0;
	if (db_set_meta("contest_enabled", cs->enabled ? "1" : "0") != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_rule", cs->rule_file) != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_my_exch", cs->my_exch) != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_work_mode", cs->work_mode == CONTEST_WORK_SP ? "1" : "0") != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_my_call", cs->my_call) != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_my_grid", cs->my_grid) != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_my_qth", cs->my_qth) != 0) rc = -1;
	if (rc == 0 && db_set_meta("contest_overwrite_mode",
				   cs->overwrite_mode ? "1" : "0") != 0) {
		rc = -1;
	}
	if (rc == 0 && cs->rule.id[0] != '\0') {
		if (db_set_meta("cab_contest", cs->rule.id) != 0) rc = -1;
	}
	if (in_tx) {
		if (rc == 0) {
			if (db_commit_transaction() != 0) {
				db_rollback_transaction();
				rc = -1;
			}
		} else {
			db_rollback_transaction();
		}
	}
	return rc;
}

static const char *contest_effective_call(const ContestState *cs, const StationSettings *st)
{
	if (cs && cs->my_call[0] != '\0') return cs->my_call;
	if (st && st->call[0] != '\0') return st->call;
	return "";
}

const char *contest_effective_grid(const ContestState *cs, const StationSettings *st)
{
	if (cs && cs->my_grid[0] != '\0') return cs->my_grid;
	if (st && st->gridsquare[0] != '\0') return st->gridsquare;
	return "";
}

static const char *contest_effective_qth(const ContestState *cs, const StationSettings *st)
{
	if (cs && cs->my_qth[0] != '\0') return cs->my_qth;
	if (st && st->qth[0] != '\0') return st->qth;
	return "";
}

static const char *contest_effective_exch(const ContestState *cs)
{
	if (cs && cs->my_exch[0] != '\0') return cs->my_exch;
	if (cs && cs->rule.my_exch[0] != '\0') return cs->rule.my_exch;
	return "";
}

/**
 * @brief Returnerar 1 om angivet band är tillåtet i tävlingsregeln (eller om BANDS är tom).
 */
int contest_band_allowed(const ContestRule *rule, const char *band)
{
	if (!rule || rule->band_count <= 0 || !band || band[0] == '\0') return 1;
	char target[16];
	normalize_band_key(band, target, sizeof(target));
	for (int i = 0; i < rule->band_count; ++i) {
		char allowed[16];
		normalize_band_key(rule->bands[i], allowed, sizeof(allowed));
		if (strcmp(target, allowed) == 0) return 1;
	}
	return 0;
}

/**
 * @brief Returnerar 1 om angivet trafiksätt är tillåtet i tävlingsregeln (eller om MODES är tom).
 */
int contest_mode_allowed(const ContestRule *rule, const char *mode)
{
	if (!rule || rule->mode_count <= 0 || !mode || mode[0] == '\0') return 1;
	char target[16], target_grp[16];
	copy_str(target, sizeof(target), mode);
	trim_str(target);
	to_upper_str(target);
	normalize_mode_key(target, target_grp, sizeof(target_grp));

	for (int i = 0; i < rule->mode_count; ++i) {
		char allowed[16], allowed_grp[16];
		copy_str(allowed, sizeof(allowed), rule->modes[i]);
		to_upper_str(allowed);
		normalize_mode_key(allowed, allowed_grp, sizeof(allowed_grp));
		if (strcmp(target, allowed) == 0 || strcmp(target_grp, allowed_grp) == 0) {
			return 1;
		}
	}
	return 0;
}

/**
 * @brief Beräknar nästa löpnummer utifrån senast loggade QSO:ts löpnummer + 1.
 * Gör att manuellt angivet löpnummer (både hopp uppåt och nedåt) styr efterföljande serie.
 */
int contest_compute_next_nr_for_rule(const ContestRule *rule, const QSOList *list)
{
	if (!list || list->count == 0) return 1;

	/* Hitta NR-positionen i SENT-mallen (exklusive RST som inte sparas i stx) */
	int nr_stx_idx = -1;
	if (rule && rule->sent_tpl[0] != '\0') {
		char tpl[CONTEST_MAX_TOKENS][32];
		int nt = split_tokens(rule->sent_tpl, tpl, CONTEST_MAX_TOKENS);
		int stx_pos = 0;
		for (int i = 0; i < nt; ++i) {
			if (is_keyword(tpl[i], "RST")) continue;
			if (is_keyword(tpl[i], "NR")) {
				nr_stx_idx = stx_pos;
				break;
			}
			stx_pos++;
		}
	}

	for (size_t i = list->count; i > 0; --i) {
		const char *stx = list->items[i - 1].stx;
		if (stx[0] == '\0') continue;
		char toks[CONTEST_MAX_TOKENS][32];
		int nt = split_tokens(stx, toks, CONTEST_MAX_TOKENS);
		if (nr_stx_idx >= 0 && nr_stx_idx < nt) {
			int v = parse_positive_int(toks[nr_stx_idx]);
			if (v > 0 && v < 100000) return v + 1;
		}
		/* Fallback: föredra 3+-siffrig nollutfylld token (t.ex. "001"), annars första positiva heltal */
		int first_v = 0;
		for (int t = 0; t < nt; ++t) {
			int v = parse_positive_int(toks[t]);
			if (v > 0 && v < 100000) {
				if (strlen(toks[t]) >= 3 && toks[t][0] == '0') return v + 1;
				if (first_v == 0) first_v = v;
			}
		}
		if (first_v > 0) return first_v + 1;
	}
	return 1;
}

/**
 * @brief Förifyller fältet "Sänt" enligt regelfilens SENT-mall och beräknar markörposition efter NR.
 */
void contest_format_sent(const ContestState *cs, const StationSettings *st,
			 const char *mode, int nr,
			 char *out, size_t out_sz, int *cursor_after_nr)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (cursor_after_nr) *cursor_after_nr = 0;
	if (!cs) return;

	char toks[CONTEST_MAX_TOKENS][32];
	int nt = split_tokens(cs->rule.sent_tpl, toks, CONTEST_MAX_TOKENS);
	int nr_end_pos = -1;

	for (int i = 0; i < nt; ++i) {
		char piece[64] = "";
		int is_nr = 0;
		if (is_keyword(toks[i], "RST")) {
			copy_str(piece, sizeof(piece), contest_default_rst_for_mode(mode));
		} else if (is_keyword(toks[i], "NR")) {
			snprintf(piece, sizeof(piece), "%03d", (nr > 0) ? nr : 1);
			is_nr = 1;
		} else if (is_grid_kw(toks[i])) {
			copy_str(piece, sizeof(piece), contest_effective_grid(cs, st));
			to_upper_str(piece);
		} else if (is_keyword(toks[i], "QTH")) {
			const char *q = contest_effective_qth(cs, st);
			copy_str(piece, sizeof(piece), q[0] ? q : contest_effective_exch(cs));
		} else if (is_keyword(toks[i], "NAME")) {
			copy_str(piece, sizeof(piece), (st && st->name[0]) ? st->name : "");
		} else if (is_keyword(toks[i], "CQZ")) {
			const char *ex = contest_effective_exch(cs);
			copy_str(piece, sizeof(piece), ex[0] ? ex : (st ? st->cq_zone : ""));
		} else if (is_keyword(toks[i], "ITUZ")) {
			const char *ex = contest_effective_exch(cs);
			copy_str(piece, sizeof(piece), ex[0] ? ex : (st ? st->itu_zone : ""));
		} else if (is_keyword(toks[i], "EXCH")) {
			copy_str(piece, sizeof(piece), contest_effective_exch(cs));
		} else if (is_keyword(toks[i], "LAN")) {
			copy_str(piece, sizeof(piece), st ? st->state : "");
		} else if (is_keyword(toks[i], "KOMMUN")) {
			copy_str(piece, sizeof(piece), st ? st->county : "");
		} else if (is_keyword(toks[i], "NOTE")) {
			piece[0] = '\0';
		} else {
			/* Okänt ord i SENT står kvar ordagrant som fast text */
			copy_str(piece, sizeof(piece), toks[i]);
		}

		if (piece[0] == '\0') continue;
		if (out[0] != '\0' && strlen(out) + 1 < out_sz) {
			strncat(out, " ", out_sz - strlen(out) - 1);
		}
		strncat(out, piece, out_sz - strlen(out) - 1);
		if (is_nr) {
			nr_end_pos = utf8_display_width(out);
		}
	}

	if (cursor_after_nr) {
		if (nr_end_pos >= 0) {
			/* Placera markör direkt efter löpnumret (inkl. efterföljande mellanslag om det finns) */
			int total_w = utf8_display_width(out);
			*cursor_after_nr = (nr_end_pos < total_w) ? nr_end_pos + 1 : nr_end_pos;
		} else {
			*cursor_after_nr = utf8_display_width(out);
		}
	}
}

/**
 * @brief Uppdaterar 59 <-> 599 i ett redan förifyllt Sänt-fält vid mode-byte, med bibehållet NR.
 */
void contest_update_sent_rst_for_mode(const ContestRule *rule, const char *mode,
				      char *sent_buf, size_t buf_sz)
{
	if (!rule || !sent_buf || buf_sz == 0 || sent_buf[0] == '\0') return;
	const char *want_rst = contest_default_rst_for_mode(mode);
	char tpl_toks[CONTEST_MAX_TOKENS][32];
	char val_toks[CONTEST_MAX_TOKENS][32];
	int nt = split_tokens(rule->sent_tpl, tpl_toks, CONTEST_MAX_TOKENS);
	int nv = split_tokens(sent_buf, val_toks, CONTEST_MAX_TOKENS);
	if (nt <= 0 || nv <= 0) return;

	int rst_idx = -1;
	for (int i = 0; i < nt; ++i) {
		if (is_keyword(tpl_toks[i], "RST")) {
			rst_idx = i;
			break;
		}
	}
	if (rst_idx < 0 || rst_idx >= nv) return;
	if (strcmp(val_toks[rst_idx], "59") == 0 || strcmp(val_toks[rst_idx], "599") == 0) {
		copy_str(val_toks[rst_idx], sizeof(val_toks[0]), want_rst);
		sent_buf[0] = '\0';
		for (int i = 0; i < nv; ++i) {
			if (i > 0) strncat(sent_buf, " ", buf_sz - strlen(sent_buf) - 1);
			strncat(sent_buf, val_toks[i], buf_sz - strlen(sent_buf) - 1);
		}
	}
}

/**
 * @brief Tolkar inmatat "Sänt"-fält enligt SENT-mallen till qso->rst_sent och qso->stx.
 */
void contest_parse_sent(const ContestRule *rule, const char *mode,
			const char *sent_text, QSO *qso)
{
	if (!qso) return;
	const char *def_rst = contest_default_rst_for_mode(mode);
	qso->rst_sent[0] = '\0';
	qso->stx[0] = '\0';

	if (!sent_text || sent_text[0] == '\0') {
		copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
		return;
	}

	char tpl_toks[CONTEST_MAX_TOKENS][32];
	int nt = rule ? split_tokens(rule->sent_tpl, tpl_toks, CONTEST_MAX_TOKENS) : 0;
	char val_toks[CONTEST_MAX_TOKENS][32];
	int nv = split_tokens(sent_text, val_toks, CONTEST_MAX_TOKENS);

	int rst_pos = -1;
	for (int i = 0; i < nt; ++i) {
		if (is_keyword(tpl_toks[i], "RST")) {
			rst_pos = i;
			break;
		}
	}

	/* RST är utelämnat om positionen saknas, inte ser ut som RST, eller om det enda
	 * angivna ordet i en 2-fälts "RST <X>"-mall (t.ex. "59" för "RST NR") avser utbytet */
	int rst_omitted = 0;
	if (rst_pos >= 0) {
		if (rst_pos >= nv || !looks_like_rst(val_toks[rst_pos])) {
			rst_omitted = 1;
		} else if (nv < nt && nv == 1 && nt == 2 && rst_pos == 0) {
			rst_omitted = 1;
		}
	}

	int vi = 0;
	for (int ti = 0; ti < nt; ++ti) {
		if (is_keyword(tpl_toks[ti], "RST")) {
			if (!rst_omitted && vi < nv && looks_like_rst(val_toks[vi])) {
				copy_str(qso->rst_sent, sizeof(qso->rst_sent), val_toks[vi++]);
			} else {
				copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
			}
		} else if (vi < nv) {
			char piece[32];
			if (is_keyword(tpl_toks[ti], "NR")) {
				int v = parse_positive_int(val_toks[vi]);
				if (v > 0 && v < 100000) {
					snprintf(piece, sizeof(piece), "%03d", v);
				} else {
					copy_str(piece, sizeof(piece), val_toks[vi]);
				}
			} else {
				copy_str(piece, sizeof(piece), val_toks[vi]);
			}
			vi++;
			if (qso->stx[0] != '\0') {
				strncat(qso->stx, " ", sizeof(qso->stx) - strlen(qso->stx) - 1);
			}
			strncat(qso->stx, piece, sizeof(qso->stx) - strlen(qso->stx) - 1);
		}
	}
	/* Eventuella överskjutande ord sparas förlustfritt i stx */
	while (vi < nv) {
		if (qso->stx[0] != '\0') {
			strncat(qso->stx, " ", sizeof(qso->stx) - strlen(qso->stx) - 1);
		}
		strncat(qso->stx, val_toks[vi++], sizeof(qso->stx) - strlen(qso->stx) - 1);
	}
	if (qso->rst_sent[0] == '\0') {
		copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
	}
}

/**
 * @brief Tolkar inmatat "Mott"-fält enligt RCVD-mallen till standardfält + qso->srx.
 *
 * Förlustfri tolkning:
 * - Om RST utelämnas fylls standard-RST (59/599) i automatiskt.
 * - Om mallen slutar med QTH, NAME, EXCH eller NOTE får det fältet hela resten av raden.
 * - Allt utbyte utöver RST sparas i qso->srx så inget tappas bort.
 * - Vid GRID/LOC beräknas QRB (distance) automatiskt mot my_grid.
 */
void contest_parse_rcvd(const ContestRule *rule, const char *mode,
			const char *rcvd_text, QSO *qso, const char *my_grid)
{
	if (!qso) return;
	const char *def_rst = contest_default_rst_for_mode(mode);
	qso->rst_rcvd[0] = '\0';
	qso->srx[0] = '\0';

	if (!rcvd_text || rcvd_text[0] == '\0') {
		copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
		return;
	}

	char tpl_toks[CONTEST_MAX_TOKENS][32];
	int nt = rule ? split_tokens(rule->rcvd_tpl, tpl_toks, CONTEST_MAX_TOKENS) : 0;

	/* Extrahera både tokens och deras startposition i originalsträngen för rest-av-raden */
	const char *tok_starts[CONTEST_MAX_TOKENS];
	char val_toks[CONTEST_MAX_TOKENS][32];
	int nv = 0;
	const char *p = rcvd_text;
	while (*p != '\0' && nv < CONTEST_MAX_TOKENS) {
		while (*p != '\0' && isspace((unsigned char)*p)) p++;
		if (*p == '\0') break;
		tok_starts[nv] = p;
		size_t j = 0;
		while (*p != '\0' && !isspace((unsigned char)*p) && j + 1 < 32) {
			val_toks[nv][j++] = *p++;
		}
		val_toks[nv][j] = '\0';
		while (*p != '\0' && !isspace((unsigned char)*p)) p++;
		nv++;
	}

	int rst_pos = -1;
	for (int i = 0; i < nt; ++i) {
		if (is_keyword(tpl_toks[i], "RST")) {
			rst_pos = i;
			break;
		}
	}

	int rst_omitted = 0;
	if (rst_pos >= 0) {
		if (rst_pos >= nv || !looks_like_rst(val_toks[rst_pos])) {
			rst_omitted = 1;
		} else if (nv < nt && nv == 1 && nt == 2 && rst_pos == 0) {
			/* Ensamt värde mot 2-fälts "RST <utbyte>" (t.ex. "14" för "RST CQZ" eller "59" för "RST NR") */
			rst_omitted = 1;
		}
	}

	int vi = 0;
	for (int ti = 0; ti < nt; ++ti) {
		const char *kw = tpl_toks[ti];
		if (is_keyword(kw, "RST")) {
			if (!rst_omitted && vi < nv && looks_like_rst(val_toks[vi])) {
				copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), val_toks[vi++]);
			} else {
				copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
			}
			continue;
		}
		if (vi >= nv) break;

		/* Om sista nyckelordet i mallen är QTH/NAME/EXCH/NOTE -> ta hela resten av raden */
		char value[128];
		int consumed_rest = 0;
		if (ti == nt - 1 && is_rest_of_line_kw(kw)) {
			copy_str(value, sizeof(value), tok_starts[vi]);
			trim_str(value);
			vi = nv;
			consumed_rest = 1;
		} else {
			copy_str(value, sizeof(value), val_toks[vi++]);
		}

		if (is_grid_kw(kw)) {
			to_upper_str(value);
			copy_str(qso->gridsquare, sizeof(qso->gridsquare), value);
			double lat1 = 0.0, lon1 = 0.0, lat2 = 0.0, lon2 = 0.0;
			if (my_grid && my_grid[0] != '\0' &&
			    is_valid_locator(my_grid) && is_valid_locator(qso->gridsquare) &&
			    locator_to_latlon(my_grid, &lat1, &lon1) &&
			    locator_to_latlon(qso->gridsquare, &lat2, &lon2)) {
				double dist = calculate_distance_km(lat1, lon1, lat2, lon2);
				if (dist >= 0.0) {
					snprintf(qso->distance, sizeof(qso->distance), "%.0f", dist);
				}
			}
		} else if (is_keyword(kw, "NR")) {
			int v = parse_positive_int(value);
			if (v > 0 && v < 100000) {
				snprintf(value, sizeof(value), "%03d", v);
			}
		} else if (is_keyword(kw, "QTH")) {
			copy_str(qso->qth, sizeof(qso->qth), value);
		} else if (is_keyword(kw, "NAME")) {
			copy_str(qso->name, sizeof(qso->name), value);
		} else if (is_keyword(kw, "CQZ")) {
			copy_str(qso->cqz, sizeof(qso->cqz), value);
		} else if (is_keyword(kw, "ITUZ")) {
			copy_str(qso->ituz, sizeof(qso->ituz), value);
		} else if (is_keyword(kw, "NOTE")) {
			copy_str(qso->comment, sizeof(qso->comment), value);
		}

		/* Spara även i srx (utom ren NOTE om den inte är enda fältet) */
		if (!is_keyword(kw, "NOTE") || qso->srx[0] == '\0') {
			size_t slen = strlen(qso->srx);
			if (slen > 0 && slen + 1 < sizeof(qso->srx)) {
				qso->srx[slen++] = ' ';
				qso->srx[slen] = '\0';
			}
			if (slen + 1 < sizeof(qso->srx)) {
				copy_str(qso->srx + slen, sizeof(qso->srx) - slen, value);
			}
		}
		if (consumed_rest) break;
	}

	/* Överskjutande ord som inte matchade något nyckelord sparas förlustfritt i srx */
	while (vi < nv) {
		if (qso->srx[0] != '\0') {
			strncat(qso->srx, " ", sizeof(qso->srx) - strlen(qso->srx) - 1);
		}
		strncat(qso->srx, val_toks[vi++], sizeof(qso->srx) - strlen(qso->srx) - 1);
	}

	if (qso->rst_rcvd[0] == '\0') {
		copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
	}
}

/**
 * @brief Slår ihop qso->rst_sent och qso->stx enligt SENT-mallen för visning i loggtabell/redigering.
 */
static void format_qso_exchange_by_tpl(const char *tpl, const char *rst, const char *exch,
				       char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';

	char toks[CONTEST_MAX_TOKENS][32];
	int nt = (tpl && tpl[0] != '\0') ? split_tokens(tpl, toks, CONTEST_MAX_TOKENS) : 0;
	int rst_pos = -1;
	for (int i = 0; i < nt; ++i) {
		if (is_keyword(toks[i], "RST")) {
			rst_pos = i;
			break;
		}
	}

	/* Om RST inte står först utan efter t.ex. NR (t.ex. NR RST GRID) infogas RST på sin mallposition */
	if (rst_pos > 0 && rst && rst[0] != '\0' && exch && exch[0] != '\0') {
		char etoks[CONTEST_MAX_TOKENS][32];
		int ne = split_tokens(exch, etoks, CONTEST_MAX_TOKENS);
		int e_idx = 0;
		for (int i = 0; i < nt; ++i) {
			const char *piece = NULL;
			if (i == rst_pos) {
				piece = rst;
			} else if (e_idx < ne) {
				piece = etoks[e_idx++];
			}
			if (piece && piece[0] != '\0') {
				if (out[0] != '\0') {
					strncat(out, " ", out_sz - strlen(out) - 1);
				}
				strncat(out, piece, out_sz - strlen(out) - 1);
			}
		}
		while (e_idx < ne) {
			if (out[0] != '\0') {
				strncat(out, " ", out_sz - strlen(out) - 1);
			}
			strncat(out, etoks[e_idx++], out_sz - strlen(out) - 1);
		}
		return;
	}

	if (rst && rst[0] && exch && exch[0]) {
		snprintf(out, out_sz, "%s %s", rst, exch);
	} else if (exch && exch[0]) {
		copy_str(out, out_sz, exch);
	} else if (rst) {
		copy_str(out, out_sz, rst);
	}
}

void contest_format_qso_sent(const ContestRule *rule, const QSO *qso, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!qso) return;
	format_qso_exchange_by_tpl(rule ? rule->sent_tpl : NULL, qso->rst_sent, qso->stx, out, out_sz);
}

/**
 * @brief Slår ihop qso->rst_rcvd och qso->srx enligt RCVD-mallen för visning i loggtabell/redigering.
 */
void contest_format_qso_rcvd(const ContestRule *rule, const QSO *qso, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!qso) return;
	format_qso_exchange_by_tpl(rule ? rule->rcvd_tpl : NULL, qso->rst_rcvd, qso->srx, out, out_sz);
}

/**
 * @brief Formaterar ordningshint utifrån en mall och nuvarande inmatning, med aktivt fält i [klamrar].
 * Exempel: "Format: RST  [EXCH]  GRID"
 */
void contest_format_hint(const char *tpl, const char *current_input, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	out[0] = '\0';
	if (!tpl || tpl[0] == '\0') return;

	char toks[CONTEST_MAX_TOKENS][32];
	int nt = split_tokens(tpl, toks, CONTEST_MAX_TOKENS);
	if (nt <= 0) return;

	/* Räkna hur många ord som redan matats in + om sista tecknet är mellanslag */
	int active_idx = 0;
	if (current_input && current_input[0] != '\0') {
		char in_toks[CONTEST_MAX_TOKENS][32];
		int nv = split_tokens(current_input, in_toks, CONTEST_MAX_TOKENS);
		size_t ilen = strlen(current_input);
		int ends_space = (ilen > 0 && isspace((unsigned char)current_input[ilen - 1]));
		active_idx = ends_space ? nv : (nv > 0 ? nv - 1 : 0);
	}
	if (active_idx >= nt) active_idx = nt - 1;

	copy_str(out, out_sz, "Format: ");
	for (int i = 0; i < nt; ++i) {
		char part[40];
		if (i == active_idx) {
			snprintf(part, sizeof(part), "[%s]", toks[i]);
		} else {
			snprintf(part, sizeof(part), "%s", toks[i]);
		}
		if (i > 0) strncat(out, "  ", out_sz - strlen(out) - 1);
		strncat(out, part, out_sz - strlen(out) - 1);
	}
}

/**
 * @brief Kontrollerar om ett QSO med given signal/band/mode är en dubblett enligt regeln.
 *
 * BAND_MODE kräver samma signal, band och mode. BAND kräver samma signal och band.
 * ONCE kräver bara samma signal.
 */
int contest_is_dupe(const ContestRule *rule, const QSOList *list,
		    const char *call, const char *band, const char *mode, int64_t ignore_id)
{
	if (!rule || !list || !call || call[0] == '\0') return 0;
	char b_key[16], m_key[16];
	normalize_band_key(band, b_key, sizeof(b_key));
	normalize_mode_key(mode, m_key, sizeof(m_key));

	for (size_t i = 0; i < list->count; ++i) {
		const QSO *q = &list->items[i];
		if (ignore_id > 0 && q->id == ignore_id) continue;
		if (strcasecmp(q->call, call) != 0) continue;

		if (rule->dupe_rule == CONTEST_DUPE_ONCE) return 1;

		char qb[16];
		normalize_band_key(q->band, qb, sizeof(qb));
		if (strcmp(qb, b_key) != 0) continue;

		if (rule->dupe_rule == CONTEST_DUPE_BAND) return 1;

		char qm[16];
		normalize_mode_key(q->mode, qm, sizeof(qm));
		if (strcmp(qm, m_key) == 0) return 1;
	}
	return 0;
}

/**
 * @brief Kontrollerar om angiven station/utbyte ger en ny multiplikator i tävlingen.
 */
int contest_is_new_mult(const ContestRule *rule, const QSOList *list,
			const char *call, const char *band, const char *dxcc,
			const char *grid, const char *cqz, const char *srx)
{
	(void)call;
	if (!rule || !list || rule->mult_rule == CONTEST_MULT_NONE) return 0;

	char b_key[16];
	normalize_band_key(band, b_key, sizeof(b_key));

	if (rule->mult_rule == CONTEST_MULT_DXCC_BAND ||
	    rule->mult_rule == CONTEST_MULT_DXCC_CQZ_BAND) {
		if (dxcc && dxcc[0] != '\0') {
			int seen = 0;
			for (size_t i = 0; i < list->count; ++i) {
				char qb[16];
				normalize_band_key(list->items[i].band, qb, sizeof(qb));
				if (strcmp(qb, b_key) == 0 &&
				    strcasecmp(list->items[i].dxcc, dxcc) == 0) {
					seen = 1;
					break;
				}
			}
			if (!seen) return 1;
		}
	}

	if (rule->mult_rule == CONTEST_MULT_CQZ_BAND ||
	    rule->mult_rule == CONTEST_MULT_DXCC_CQZ_BAND) {
		int target_z = (cqz && cqz[0] != '\0') ? atoi(cqz) : 0;
		if (target_z >= 1 && target_z <= 40) {
			int seen = 0;
			for (size_t i = 0; i < list->count; ++i) {
				char qb[16];
				normalize_band_key(list->items[i].band, qb, sizeof(qb));
				int qz = (list->items[i].cqz[0] != '\0') ? atoi(list->items[i].cqz) : 0;
				if (strcmp(qb, b_key) == 0 && qz == target_z) {
					seen = 1;
					break;
				}
			}
			if (!seen) return 1;
		}
	}

	if (rule->mult_rule == CONTEST_MULT_GRID4) {
		if (grid && strlen(grid) >= 4) {
			int seen = 0;
			for (size_t i = 0; i < list->count; ++i) {
				if (strlen(list->items[i].gridsquare) >= 4 &&
				    strncasecmp(list->items[i].gridsquare, grid, 4) == 0) {
					seen = 1;
					break;
				}
			}
			if (!seen) return 1;
		}
	}

	if (rule->mult_rule == CONTEST_MULT_EXCH_BAND) {
		if (srx && srx[0] != '\0') {
			int seen = 0;
			for (size_t i = 0; i < list->count; ++i) {
				char qb[16];
				normalize_band_key(list->items[i].band, qb, sizeof(qb));
				if (strcmp(qb, b_key) == 0 &&
				    strcasecmp(list->items[i].srx, srx) == 0) {
					seen = 1;
					break;
				}
			}
			if (!seen) return 1;
		}
	}

	return 0;
}

/**
 * @brief Auto-fill från tidigare band: förifyller fasta utbytesfält (GRID, QTH, NAME, CQZ, ITUZ, EXCH)
 * i Mott, medan löpnummer (NR) alltid lämnas tomt.
 * @return 1 om något fält förifylldes, annars 0.
 */
int contest_autofill(const ContestRule *rule, const QSOList *list,
		     const char *call, const char *mode, char *rcvd_out, size_t rcvd_sz)
{
	if (!rcvd_out || rcvd_sz == 0) return 0;
	rcvd_out[0] = '\0';
	if (!rule || !list || !call || call[0] == '\0') return 0;

	/* Leta bakifrån efter senaste QSO med denna signal */
	const QSO *prev = NULL;
	for (size_t i = list->count; i > 0; --i) {
		if (strcasecmp(list->items[i - 1].call, call) == 0) {
			prev = &list->items[i - 1];
			break;
		}
	}
	if (!prev) return 0;

	char toks[CONTEST_MAX_TOKENS][32];
	int nt = split_tokens(rule->rcvd_tpl, toks, CONTEST_MAX_TOKENS);
	int filled_any = 0;

	/* Om RCVD innehåller NR lämnar vi tomt (man måste höra nytt löpnummer) */
	for (int i = 0; i < nt; ++i) {
		if (is_keyword(toks[i], "NR")) return 0;
	}

	for (int i = 0; i < nt; ++i) {
		const char *val = NULL;
		if (is_keyword(toks[i], "RST")) {
			val = contest_default_rst_for_mode(mode);
		} else if (is_grid_kw(toks[i]) && prev->gridsquare[0]) {
			val = prev->gridsquare;
			filled_any = 1;
		} else if (is_keyword(toks[i], "QTH") && prev->qth[0]) {
			val = prev->qth;
			filled_any = 1;
		} else if (is_keyword(toks[i], "NAME") && prev->name[0]) {
			val = prev->name;
			filled_any = 1;
		} else if (is_keyword(toks[i], "CQZ") && prev->cqz[0]) {
			val = prev->cqz;
			filled_any = 1;
		} else if (is_keyword(toks[i], "ITUZ") && prev->ituz[0]) {
			val = prev->ituz;
			filled_any = 1;
		} else if (is_keyword(toks[i], "EXCH") && prev->srx[0]) {
			/* Ta första ordet i srx om fler fält följer i mallen (t.ex. RST EXCH GRID) */
			if (i < nt - 1) {
				char srx_toks[CONTEST_MAX_TOKENS][32];
				if (split_tokens(prev->srx, srx_toks, CONTEST_MAX_TOKENS) > 0) {
					if (rcvd_out[0] != '\0') {
						strncat(rcvd_out, " ", rcvd_sz - strlen(rcvd_out) - 1);
					}
					strncat(rcvd_out, srx_toks[0], rcvd_sz - strlen(rcvd_out) - 1);
					filled_any = 1;
				}
				continue;
			}
			val = prev->srx;
			filled_any = 1;
		}

		if (val && val[0] != '\0') {
			if (rcvd_out[0] != '\0') {
				strncat(rcvd_out, " ", rcvd_sz - strlen(rcvd_out) - 1);
			}
			strncat(rcvd_out, val, rcvd_sz - strlen(rcvd_out) - 1);
		}
	}
	if (!filled_any) rcvd_out[0] = '\0';
	return filled_any;
}

/**
 * @brief Söker partiella signalträffar (3+ tecken) och samlar vilka band exakt signal körts på.
 */
static int band_list_contains(const char *list, char sep, const char *band)
{
	if (!list || !band || band[0] == '\0') return 0;
	size_t blen = strlen(band);
	const char *p = list;
	while (*p) {
		const char *end = strchr(p, sep);
		size_t tlen = end ? (size_t)(end - p) : strlen(p);
		if (tlen == blen && strncmp(p, band, blen) == 0) {
			return 1;
		}
		if (!end) break;
		p = end + 1;
	}
	return 0;
}

void contest_check_partial(const QSOList *list, const char *prefix, ContestCheckPartial *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!list || !prefix || strlen(prefix) < 2) return;

	char up_pref[32];
	copy_str(up_pref, sizeof(up_pref), prefix);
	to_upper_str(up_pref);

	for (size_t i = list->count; i > 0; --i) {
		const QSO *q = &list->items[i - 1];
		if (q->call[0] == '\0') continue;

		char up_call[32];
		copy_str(up_call, sizeof(up_call), q->call);
		to_upper_str(up_call);

		/* Exakt träff -> lägg till i worked_bands */
		if (strcmp(up_call, up_pref) == 0 && q->band[0] != '\0') {
			char bk[16];
			normalize_band_key(q->band, bk, sizeof(bk));
			if (!band_list_contains(out->worked_bands, ' ', bk)) {
				if (out->worked_bands[0] != '\0') {
					strncat(out->worked_bands, " ",
						sizeof(out->worked_bands) - strlen(out->worked_bands) - 1);
				}
				strncat(out->worked_bands, bk,
					sizeof(out->worked_bands) - strlen(out->worked_bands) - 1);
			}
		}

		/* Partiell match (från 3 tecken) */
		if (strlen(up_pref) >= 3 && strstr(up_call, up_pref) != NULL) {
			int existing = -1;
			for (int m = 0; m < out->match_count; ++m) {
				if (strcasecmp(out->matches[m], up_call) == 0) {
					existing = m;
					break;
				}
			}
			char bk[16];
			normalize_band_key(q->band, bk, sizeof(bk));
			if (existing >= 0) {
				if (bk[0] != '\0' && !band_list_contains(out->match_bands[existing], ',', bk)) {
					if (out->match_bands[existing][0] != '\0') {
						strncat(out->match_bands[existing], ",",
							sizeof(out->match_bands[0]) - strlen(out->match_bands[existing]) - 1);
					}
					strncat(out->match_bands[existing], bk,
						sizeof(out->match_bands[0]) - strlen(out->match_bands[existing]) - 1);
				}
			} else if (out->match_count < CONTEST_MAX_PARTIAL) {
				copy_str(out->matches[out->match_count],
					 sizeof(out->matches[0]), up_call);
				copy_str(out->match_bands[out->match_count],
					 sizeof(out->match_bands[0]), bk);
				out->match_count++;
			}
		}
	}
}

/**
 * @brief Kontrollerar om en anropssignal slutar med /P (portabelstation).
 */
static int is_portable_call(const char *call)
{
	if (!call) return 0;
	size_t len = strlen(call);
	return (len >= 3 && strcasecmp(call + len - 2, "/P") == 0);
}

/**
 * @brief Beräknar tidsstämpel (sekunder) från QSO-datum/tid för Rate 10m och Rate 60m.
 */
static time_t qso_to_utc_epoch(const QSO *q)
{
	if (!q || strlen(q->date) < 10 || strlen(q->time_utc) < 4) return 0;
	struct tm tmv;
	memset(&tmv, 0, sizeof(tmv));
	int y = 0, mo = 0, d = 0, hh = 0, mm = 0;
	if (sscanf(q->date, "%d-%d-%d", &y, &mo, &d) != 3) return 0;
	if (sscanf(q->time_utc, "%d:%d", &hh, &mm) != 2) {
		if (sscanf(q->time_utc, "%2d%2d", &hh, &mm) != 2) return 0;
	}
	tmv.tm_year = y - 1900;
	tmv.tm_mon = mo - 1;
	tmv.tm_mday = d;
	tmv.tm_hour = hh;
	tmv.tm_min = mm;
	return timegm(&tmv);
}

typedef struct {
	char (*keys)[96];
	int *buckets;
	size_t bucket_mask;
	int count;
	int max_keys;
} KeyHashSet;

static uint32_t fnv1a_ci_hash(const char *s)
{
	uint32_t h = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; ++p) {
		h ^= (uint32_t)toupper(*p);
		h *= 16777619u;
	}
	return h;
}

static int keyset_init(KeyHashSet *hs, int max_keys)
{
	memset(hs, 0, sizeof(*hs));
	if (max_keys < 16) max_keys = 16;
	size_t bcap = 32;
	while (bcap < (size_t)max_keys * 2) bcap <<= 1;
	hs->keys = calloc((size_t)max_keys, 96);
	hs->buckets = malloc(bcap * sizeof(int));
	if (!hs->keys || !hs->buckets) {
		free(hs->keys);
		free(hs->buckets);
		memset(hs, 0, sizeof(*hs));
		return 0;
	}
	for (size_t i = 0; i < bcap; ++i) hs->buckets[i] = -1;
	hs->bucket_mask = bcap - 1;
	hs->max_keys = max_keys;
	return 1;
}

static void keyset_free(KeyHashSet *hs)
{
	free(hs->keys);
	free(hs->buckets);
	memset(hs, 0, sizeof(*hs));
}

static int keyset_add(KeyHashSet *hs, const char *key)
{
	if (!hs->keys || !key || key[0] == '\0' || hs->count >= hs->max_keys) return 0;
	size_t idx = (size_t)fnv1a_ci_hash(key) & hs->bucket_mask;
	while (hs->buckets[idx] != -1) {
		if (strcasecmp(hs->keys[hs->buckets[idx]], key) == 0) return 0;
		idx = (idx + 1) & hs->bucket_mask;
	}
	int slot = hs->count++;
	copy_str(hs->keys[slot], 96, key);
	hs->buckets[idx] = slot;
	return 1;
}

static uint64_t contest_list_fingerprint(const ContestState *cs, const StationSettings *st, const QSOList *list)
{
	uint64_t h = 14695981039346656037ULL;
	#define MIX_STR(s) do { for (const unsigned char *_p = (const unsigned char *)(s); *_p; ++_p) { h ^= *_p; h *= 1099511628211ULL; } h ^= 0xFF; h *= 1099511628211ULL; } while (0)
	if (cs) {
		MIX_STR(cs->rule.id);
		MIX_STR(cs->my_call);
		MIX_STR(cs->my_grid);
		MIX_STR(cs->my_exch);
		MIX_STR(cs->rule.my_exch);
		h ^= (uint64_t)cs->rule.score_model; h *= 1099511628211ULL;
		h ^= (uint64_t)cs->rule.dupe_rule;   h *= 1099511628211ULL;
		h ^= (uint64_t)cs->rule.mult_rule;   h *= 1099511628211ULL;
		int rbc = (cs->rule.band_count < CONTEST_MAX_BANDS) ? cs->rule.band_count : CONTEST_MAX_BANDS;
		h ^= (uint64_t)rbc; h *= 1099511628211ULL;
		for (int b = 0; b < rbc; ++b) {
			MIX_STR(cs->rule.bands[b]);
		}
	}
	if (st) {
		MIX_STR(st->call);
		MIX_STR(st->gridsquare);
		MIX_STR(st->cq_zone);
	}
	if (list) {
		h ^= (uint64_t)list->count; h *= 1099511628211ULL;
		for (size_t i = 0; i < list->count; ++i) {
			const QSO *q = &list->items[i];
			h ^= (uint64_t)q->id; h *= 1099511628211ULL;
			MIX_STR(q->call);
			MIX_STR(q->band);
			MIX_STR(q->mode);
			MIX_STR(q->date);
			MIX_STR(q->time_utc);
			MIX_STR(q->dxcc);
			MIX_STR(q->cqz);
			MIX_STR(q->gridsquare);
			MIX_STR(q->distance);
			MIX_STR(q->stx);
			MIX_STR(q->srx);
		}
	}
	#undef MIX_STR
	return h;
}

typedef enum {
	CONT_UNKNOWN = 0,
	CONT_EU,
	CONT_NA,
	CONT_SA,
	CONT_AF,
	CONT_AS,
	CONT_OC
} ContestContinent;

static ContestContinent cqz_to_continent(int cqz)
{
	if ((cqz >= 14 && cqz <= 16) || cqz == 40) return CONT_EU;
	if (cqz >= 1 && cqz <= 8) return CONT_NA;
	if (cqz >= 9 && cqz <= 13) return CONT_SA;
	if (cqz >= 33 && cqz <= 39) return CONT_AF;
	if (cqz >= 17 && cqz <= 26) return CONT_AS;
	if (cqz >= 27 && cqz <= 32) return CONT_OC;
	return CONT_UNKNOWN;
}

static ContestContinent resolve_call_continent(const char *call, int cqz)
{
	char cc[8] = "";
	if (call && call[0] != '\0' && lookup_dxcc_continent(call, cc, sizeof(cc))) {
		if (strcasecmp(cc, "EU") == 0) return CONT_EU;
		if (strcasecmp(cc, "NA") == 0) return CONT_NA;
		if (strcasecmp(cc, "SA") == 0) return CONT_SA;
		if (strcasecmp(cc, "AF") == 0) return CONT_AF;
		if (strcasecmp(cc, "AS") == 0) return CONT_AS;
		if (strcasecmp(cc, "OC") == 0) return CONT_OC;
	}
	return cqz_to_continent(cqz);
}

static int is_same_country_name(const char *a, const char *b)
{
	if (!a || !b || a[0] == '\0' || b[0] == '\0') return 0;
	if (strcasecmp(a, b) == 0) return 1;
	if ((strcasecmp(a, "Sweden") == 0 && strcasecmp(b, "Sverige") == 0) ||
	    (strcasecmp(a, "Sverige") == 0 && strcasecmp(b, "Sweden") == 0)) {
		return 1;
	}
	return 0;
}

static int is_scandinavian_dxcc(const char *dxcc)
{
	if (!dxcc || dxcc[0] == '\0') return 0;
	return (strcasecmp(dxcc, "Sweden") == 0 ||
		strcasecmp(dxcc, "Sverige") == 0 ||
		strcasecmp(dxcc, "Norway") == 0 ||
		strcasecmp(dxcc, "Norge") == 0 ||
		strcasecmp(dxcc, "Denmark") == 0 ||
		strcasecmp(dxcc, "Danmark") == 0 ||
		strcasecmp(dxcc, "Finland") == 0 ||
		strcasecmp(dxcc, "Aland Islands") == 0 ||
		strcasecmp(dxcc, "Åland") == 0 ||
		strcasecmp(dxcc, "Market Reef") == 0 ||
		strcasecmp(dxcc, "Märket") == 0 ||
		strcasecmp(dxcc, "Svalbard") == 0 ||
		strcasecmp(dxcc, "Bear Island") == 0 ||
		strcasecmp(dxcc, "Björnön") == 0 ||
		strcasecmp(dxcc, "Jan Mayen") == 0 ||
		strcasecmp(dxcc, "Iceland") == 0 ||
		strcasecmp(dxcc, "Island") == 0 ||
		strcasecmp(dxcc, "Faroe Islands") == 0 ||
		strcasecmp(dxcc, "Färöarna") == 0 ||
		strcasecmp(dxcc, "Greenland") == 0 ||
		strcasecmp(dxcc, "Grönland") == 0);
}

static int resolve_qso_cqz(const QSO *q)
{
	if (!q) return 0;
	if (q->cqz[0] != '\0') {
		int z = atoi(q->cqz);
		if (z >= 1 && z <= 40) return z;
	}
	ZoneGuessResult zr;
	if (guess_cq_itu_zones(q->call, q->gridsquare, &zr) && zr.cq_zone >= 1 && zr.cq_zone <= 40) {
		return zr.cq_zone;
	}
	return 0;
}

typedef struct {
	int own_portable;
	int pwr_class;
	char my_dxcc[64];
	ContestContinent my_cont;
} ContestScoreCtx;

static void init_score_ctx(const ContestState *cs, const StationSettings *st,
			   ContestScoreCtx *ctx)
{
	memset(ctx, 0, sizeof(*ctx));
	const char *my_call = contest_effective_call(cs, st);
	const char *my_grid = contest_effective_grid(cs, st);
	ctx->own_portable = is_portable_call(my_call);
	const char *my_exch = contest_effective_exch(cs);
	ctx->pwr_class = atoi(my_exch);
	if (ctx->pwr_class < 1 || ctx->pwr_class > 4) ctx->pwr_class = 1;

	int my_cqz = (st && st->cq_zone[0] != '\0') ? atoi(st->cq_zone) : 0;
	if (my_call && my_call[0] != '\0') {
		lookup_dxcc(my_call, ctx->my_dxcc, sizeof(ctx->my_dxcc));
	}
	if (my_cqz < 1 || my_cqz > 40) {
		ZoneGuessResult my_zr;
		if (guess_cq_itu_zones(my_call, my_grid, &my_zr)) {
			my_cqz = my_zr.cq_zone;
		}
	}
	ctx->my_cont = resolve_call_continent(my_call, my_cqz);
	if (ctx->my_cont == CONT_UNKNOWN) ctx->my_cont = CONT_EU;
}

/**
 * @brief Beräknar poäng för ett enskilt (icke-dubblett) QSO enligt tävlingsregelns poängmodell.
 */
static int score_single_qso(const ContestRule *rule, const ContestScoreCtx *ctx, const QSO *q)
{
	if (!rule || !ctx || !q) return 0;
	switch (rule->score_model) {
	case CONTEST_SCORE_AM_TEST: {
		int pts = is_portable_call(q->call) ? 2 : 1;
		if (ctx->own_portable) pts *= 2;
		return pts;
	}
	case CONTEST_SCORE_CQWW: {
		char q_dxcc[64] = "";
		if (q->dxcc[0] != '\0') {
			copy_str(q_dxcc, sizeof(q_dxcc), q->dxcc);
		} else if (q->call[0] != '\0') {
			lookup_dxcc(q->call, q_dxcc, sizeof(q_dxcc));
		}
		int q_cqz = resolve_qso_cqz(q);
		ContestContinent q_cont = resolve_call_continent(q->call, q_cqz);
		if (ctx->my_dxcc[0] != '\0' && is_same_country_name(q_dxcc, ctx->my_dxcc)) {
			return 0;
		}
		if (q_cont != CONT_UNKNOWN && q_cont == ctx->my_cont) {
			return (ctx->my_cont == CONT_NA) ? 2 : 1;
		}
		return 3;
	}
	case CONTEST_SCORE_NAC_KM_GRID4: {
		int km = atoi(q->distance);
		return (km > 0) ? km : 1;
	}
	case CONTEST_SCORE_SAC_SCAND: {
		/* 0 p Norden, 2 p EU ej Norden, 3 p DX */
		char q_dxcc[64] = "";
		if (q->dxcc[0] != '\0') {
			copy_str(q_dxcc, sizeof(q_dxcc), q->dxcc);
		} else if (q->call[0] != '\0') {
			lookup_dxcc(q->call, q_dxcc, sizeof(q_dxcc));
		}
		if (is_scandinavian_dxcc(q_dxcc)) {
			return 0;
		}
		int q_cqz = resolve_qso_cqz(q);
		return (resolve_call_continent(q->call, q_cqz) == CONT_EU) ? 2 : 3;
	}
	case CONTEST_SCORE_SMP_10KM_PWR: {
		int km = atoi(q->distance);
		int blocks = (km > 0) ? ((km + 9) / 10) : 1;
		return blocks * ctx->pwr_class;
	}
	case CONTEST_SCORE_QSO_ONLY:
	case CONTEST_SCORE_QSO_X_MULT:
		return 1;
	case CONTEST_SCORE_NONE:
	default:
		return 0;
	}
}

static void build_dupe_key(const ContestRule *rule, const QSO *q, const char *bk,
			   char *dk, size_t dk_sz)
{
	char up_c[32];
	copy_str(up_c, sizeof(up_c), q->call);
	to_upper_str(up_c);
	if (rule->dupe_rule == CONTEST_DUPE_ONCE) {
		snprintf(dk, dk_sz, "%s", up_c);
	} else if (rule->dupe_rule == CONTEST_DUPE_BAND) {
		snprintf(dk, dk_sz, "%s|%s", up_c, bk);
	} else {
		char norm_m[16];
		normalize_mode_key(q->mode, norm_m, sizeof(norm_m));
		snprintf(dk, dk_sz, "%s|%s|%s", up_c, bk, norm_m);
	}
}

void contest_compute_row_points(const ContestState *cs, const StationSettings *st,
				const QSOList *list, int *points_out, int *is_dupe_out)
{
	if (!list || list->count == 0) return;
	if (!cs) {
		for (size_t i = 0; i < list->count; ++i) {
			if (points_out) points_out[i] = 0;
			if (is_dupe_out) is_dupe_out[i] = 0;
		}
		return;
	}

	static uint64_t s_row_fp = 0;
	static size_t s_row_cnt = 0;
	static size_t s_row_cap = 0;
	static int *s_row_pts = NULL;
	static int *s_row_dupes = NULL;

	uint64_t fp = contest_list_fingerprint(cs, st, list);
	if (s_row_pts != NULL && s_row_dupes != NULL &&
	    s_row_cnt == list->count && s_row_fp == fp) {
		if (points_out) memcpy(points_out, s_row_pts, list->count * sizeof(int));
		if (is_dupe_out) memcpy(is_dupe_out, s_row_dupes, list->count * sizeof(int));
		return;
	}

	if (list->count > s_row_cap) {
		size_t ncap = list->count + 64;
		int *np = (int *)realloc(s_row_pts, ncap * sizeof(int));
		int *nd = (int *)realloc(s_row_dupes, ncap * sizeof(int));
		if (np && nd) {
			s_row_pts = np;
			s_row_dupes = nd;
			s_row_cap = ncap;
		} else {
			if (np) s_row_pts = np;
			if (nd) s_row_dupes = nd;
		}
	}

	const ContestRule *rule = &cs->rule;
	ContestScoreCtx ctx;
	init_score_ctx(cs, st, &ctx);

	KeyHashSet dupe_set;
	keyset_init(&dupe_set, (int)(list->count + 16));

	for (size_t i = 0; i < list->count; ++i) {
		const QSO *q = &list->items[i];
		char bk[16];
		normalize_band_key(q->band, bk, sizeof(bk));

		int is_dupe = 0;
		if (dupe_set.keys && q->call[0] != '\0') {
			char dk[96];
			build_dupe_key(rule, q, bk, dk, sizeof(dk));
			if (!keyset_add(&dupe_set, dk)) {
				is_dupe = 1;
			}
		}
		int pts = is_dupe ? 0 : score_single_qso(rule, &ctx, q);
		if (points_out) points_out[i] = pts;
		if (is_dupe_out) is_dupe_out[i] = is_dupe;
		if (s_row_pts && s_row_dupes && i < s_row_cap) {
			s_row_pts[i] = pts;
			s_row_dupes[i] = is_dupe;
		}
	}
	if (s_row_pts && s_row_dupes && list->count <= s_row_cap) {
		s_row_fp = fp;
		s_row_cnt = list->count;
	}

	keyset_free(&dupe_set);
}

/**
 * @brief Beräknar komplett realtidsstatistik (QSO, Mults, Poäng, Rate 10m/60m, bandfördelning).
 */
void contest_compute_stats(const ContestState *cs, const StationSettings *st,
			   const QSOList *list, ContestStats *stats)
{
	if (!stats) return;
	memset(stats, 0, sizeof(*stats));
	if (!cs || !list) return;

	time_t now = time(NULL);
	time_t now_min = now / 60;
	static uint64_t s_stat_fp = 0;
	static time_t s_stat_min = -1;
	static int s_stat_valid = 0;
	static ContestStats s_stat_cached;

	uint64_t fp = contest_list_fingerprint(cs, st, list);
	if (s_stat_valid && s_stat_fp == fp && s_stat_min == now_min) {
		*stats = s_stat_cached;
		return;
	}

	const ContestRule *rule = &cs->rule;
	stats->total_qsos = (int)list->count;

	int r10 = 0, r60 = 0;

	KeyHashSet mult_set;
	KeyHashSet dupe_set;
	keyset_init(&mult_set, (int)(list->count * 2 + 16));
	keyset_init(&dupe_set, (int)(list->count + 16));

	long long qso_pts = 0;
	ContestScoreCtx ctx;
	init_score_ctx(cs, st, &ctx);

	char rule_bands_norm[CONTEST_MAX_BANDS][16];
	int rbc = (rule->band_count < CONTEST_MAX_BANDS) ? rule->band_count : CONTEST_MAX_BANDS;
	for (int b = 0; b < rbc; ++b) {
		normalize_band_key(rule->bands[b], rule_bands_norm[b], sizeof(rule_bands_norm[b]));
	}

	for (size_t i = 0; i < list->count; ++i) {
		const QSO *q = &list->items[i];

		/* Rate 10m och 60m */
		time_t qt = qso_to_utc_epoch(q);
		if (qt > 0 && now >= qt) {
			double diff = difftime(now, qt);
			if (diff <= 600.0) r10++;
			if (diff <= 3600.0) r60++;
		}

		/* Bandfördelning */
		char bk[16];
		normalize_band_key(q->band, bk, sizeof(bk));
		for (int b = 0; b < rbc; ++b) {
			if (strcmp(bk, rule_bands_norm[b]) == 0) {
				stats->band_qsos[b]++;
				break;
			}
		}

		/* Kontrollera dubblett enligt regelfilens DUPE_RULE (ger 0 poäng och inga nya mults) */
		if (dupe_set.keys && q->call[0] != '\0') {
			char dk[96];
			build_dupe_key(rule, q, bk, dk, sizeof(dk));
			if (!keyset_add(&dupe_set, dk)) {
				continue; /* Dubblett – räkna inte poäng eller multiplikator */
			}
		}

		/* Multiplikatorer */
		{
			char mk[96];
			if (rule->mult_rule == CONTEST_MULT_DXCC_BAND ||
			    rule->mult_rule == CONTEST_MULT_DXCC_CQZ_BAND) {
				char d_buf[64];
				const char *dx = q->dxcc;
				if (!dx[0] && q->call[0]) {
					d_buf[0] = '\0';
					lookup_dxcc(q->call, d_buf, sizeof(d_buf));
					dx = d_buf;
				}
				if (dx[0]) {
					snprintf(mk, sizeof(mk), "D:%s:%s", bk, dx);
					keyset_add(&mult_set, mk);
				}
			}
			if (rule->mult_rule == CONTEST_MULT_CQZ_BAND ||
			    rule->mult_rule == CONTEST_MULT_DXCC_CQZ_BAND) {
				int qz = resolve_qso_cqz(q);
				if (qz >= 1 && qz <= 40) {
					snprintf(mk, sizeof(mk), "Z:%s:%d", bk, qz);
					keyset_add(&mult_set, mk);
				}
			}
			if (rule->mult_rule == CONTEST_MULT_GRID4 && strlen(q->gridsquare) >= 4) {
				snprintf(mk, sizeof(mk), "G:%.4s", q->gridsquare);
				keyset_add(&mult_set, mk);
			}
			if (rule->mult_rule == CONTEST_MULT_EXCH_BAND && q->srx[0]) {
				snprintf(mk, sizeof(mk), "E:%s:%s", bk, q->srx);
				keyset_add(&mult_set, mk);
			}
		}

		/* Poäng per QSO */
		qso_pts += score_single_qso(rule, &ctx, q);
	}

	int mult_cnt = mult_set.count;
	keyset_free(&mult_set);
	keyset_free(&dupe_set);

	stats->total_mults = mult_cnt;
	stats->rate_10m = r10 * 6; /* Extrapolerad timtakt */
	stats->rate_60m = r60;

	switch (rule->score_model) {
	case CONTEST_SCORE_NAC_KM_GRID4:
		stats->total_score = qso_pts + (long long)mult_cnt * 500;
		break;
	case CONTEST_SCORE_CQWW:
	case CONTEST_SCORE_SAC_SCAND:
	case CONTEST_SCORE_QSO_X_MULT:
		stats->total_score = qso_pts * ((mult_cnt > 0) ? mult_cnt : 1);
		break;
	case CONTEST_SCORE_AM_TEST:
	case CONTEST_SCORE_SMP_10KM_PWR:
	case CONTEST_SCORE_QSO_ONLY:
		stats->total_score = qso_pts;
		break;
	case CONTEST_SCORE_NONE:
	default:
		stats->total_score = 0;
		break;
	}

	s_stat_cached = *stats;
	s_stat_fp = fp;
	s_stat_min = now_min;
	s_stat_valid = 1;
}
