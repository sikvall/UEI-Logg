/**
 * @file tui_keybar.c
 * @brief Kontextkänslig funktionsknappslisten (keybar) längst ned på skärmen.
 *
 * Hanterar layout, ritning och mus-hitboxes för den 1- eller 2-radiga
 * bottenlisten. Statiska hjälpfunktioner är inte synliga utanför filen.
 */

#include "tui.h"
#include "i18n.h"
#include "util.h"
#include <string.h>

/* Senast ritade bottenlistens radantal för MAIN/DISPLAY-vyer. 0 innan första ritningen. */
static int s_main_keybar_rows;

/**
 * @brief Returnerar cachat radantal för bottenlisten (1 eller 2).
 * Innan första ritningen returneras TUI_MAIN_FKEY_ROWS.
 */
int tui_keybar_rows_cache(void)
{
	return (s_main_keybar_rows > 0) ? s_main_keybar_rows : TUI_MAIN_FKEY_ROWS;
}

/**
 * @brief Radantal för inmatningens bottenlist innan skärmen ritats.
 * Efter första ritningen används det radantal som faktiskt ritades.
 */
int tui_reserved_main_keybar_rows(const StationSettings *st, int is_contest)
{
	if (s_main_keybar_rows > 0) {
		return s_main_keybar_rows;
	}

	UiKeyBarContext ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.view               = KEYBAR_VIEW_MAIN;
	ctx.focus_mode         = FOCUS_INPUT;
	ctx.is_contest         = is_contest ? 1 : 0;
	ctx.show_notes         = (st == NULL || st->show_notes) ? 1 : 0;
	ctx.filter_log         = (st != NULL && st->filter_log) ? 1 : 0;
	ctx.show_cluster       = (st != NULL && st->show_cluster) ? 1 : 0;
	ctx.show_local_spot    = (st != NULL && st->show_local_spot) ? 1 : 0;
	ctx.qrz_lookup_enabled = (st != NULL && st->qrz_enabled != QRZ_MODE_OFF) ? 1 : 0;
	ctx.cat_enabled        = (st != NULL && st->rig.enabled) ? 1 : 0;
	ctx.log_has_rows       = 1;
	ctx.has_call_input     = 1;

	int rows = tui_keybar_rows(&ctx, COLS);
	return (rows > 0) ? rows : 1;
}

/**
 * @brief 1 rad när Ctrl-kommandona får plats tillsammans med övriga knappar, annars 2.
 * Ett kommando "får plats" när kort etikett räcker och layouten inte behöver gallra bort det.
 */
int tui_keybar_rows(const UiKeyBarContext *ctx, int cols)
{
	if (!ctx || cols <= 0) {
		return 1;
	}

	UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
	int n = tui_build_keybar_items(ctx, items, UI_MAX_FKEY_ITEMS);
	int extra = 0;
	for (int i = 0; i < n; ++i) {
		if (items[i].row > 0) {
			extra++;
		}
	}
	if (extra == 0) {
		return 1;
	}

	UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS];
	int placed_n = tui_layout_keybar(items, n, 1, cols, placed, UI_MAX_FKEY_ITEMS);
	for (int i = 0; i < n; ++i) {
		if (items[i].row <= 0 || items[i].fkey == NULL) {
			continue;
		}
		int found = 0;
		for (int j = 0; j < placed_n; ++j) {
			if (placed[j].fkey != NULL && strcmp(placed[j].fkey, items[i].fkey) == 0) {
				found = 1;
				break;
			}
		}
		if (!found) {
			return (LINES > 0 && LINES < 2) ? 1 : 2;
		}
	}
	return 1;
}

/**
 * @brief Fyller en UiKeyBarContext utifrån aktuell MainScreenView.
 */
void tui_populate_main_keybar_context(UiKeyBarContext *ctx, const MainScreenView *view)
{
	if (!ctx) return;
	memset(ctx, 0, sizeof(*ctx));
	if (!view) return;

	const StationSettings *st = view->st;
	const QSO *qso = view->qso;
	const ContestState *cs = view->contest;

	ctx->view                = view->display_mode ? KEYBAR_VIEW_DISPLAY : KEYBAR_VIEW_MAIN;
	ctx->focus_mode          = view->focus_mode;
	ctx->active_field        = view->active_field;
	ctx->is_contest          = (cs != NULL && cs->enabled) ? 1 : 0;
	ctx->contest_ovr         = (cs != NULL && cs->overwrite_mode) ? 1 : 0;
	ctx->ring_mode           = view->ring_mode ? 1 : 0;
	ctx->filter_log          = (st != NULL && st->filter_log) ? 1 : 0;
	ctx->search_active       = (view->search_filter != NULL && view->search_filter[0] != '\0') ? 1 : 0;
	ctx->editing_active      = (view->editing_index >= 0) ? 1 : 0;
	ctx->time_frozen         = (view->time_frozen > 0) ? 1 : 0;
	ctx->has_call_input      = (qso != NULL && qso->call[0] != '\0') ? 1 : 0;
	ctx->show_notes          = (st == NULL || st->show_notes) ? 1 : 0;
	ctx->show_cluster        = (!view->display_mode && st != NULL && st->show_cluster) ? 1 : 0;
	ctx->show_local_spot     = (!view->display_mode && st != NULL && st->show_local_spot) ? 1 : 0;
	ctx->cat_enabled         = (st != NULL && st->rig.enabled) ? 1 : 0;
	ctx->cat_connected       = (ctx->cat_enabled && rig_cat_is_connected()) ? 1 : 0;
	ctx->qrz_lookup_enabled  = (st != NULL && st->qrz_enabled != QRZ_MODE_OFF) ? 1 : 0;
	ctx->log_has_rows        = (view->log_list != NULL && view->log_list->count > 0) ? 1 : 0;

	if (view->focus_mode == FOCUS_LOG && view->log_list != NULL) {
		for (size_t i = 0; i < view->log_list->count; ++i) {
			if (view->log_list->items[i].marked) {
				ctx->has_marked_rows = 1;
			}
			if (!view->log_list->items[i].handled) {
				ctx->has_unhandled_rows = 1;
			}
			if (ctx->has_marked_rows && ctx->has_unhandled_rows) {
				break;
			}
		}
	}
}

/**
 * @brief F1-etikett: i lokalt läge slår tangenten på klustret, annars togglas klustret.
 */
static void keybar_f1_labels(const UiKeyBarContext *ctx, int hide_when_cluster,
			     const char **full, const char **short_lbl)
{
	if (ctx->show_local_spot) {
		*full = i18n(MSG_KB_CLUSTER);
		*short_lbl = i18n(MSG_KB_CLUSTER_SHORT);
		return;
	}
	if (hide_when_cluster) {
		*full = i18n(MSG_KB_HIDE_CLUSTER);
		*short_lbl = i18n(MSG_KB_CLUSTER_ON_SHORT);
		return;
	}
	*full = ctx->show_cluster ? i18n(MSG_KB_CLUSTER_ON) : i18n(MSG_KB_CLUSTER);
	*short_lbl = ctx->show_cluster ? i18n(MSG_KB_CLUSTER_ON_SHORT) : i18n(MSG_KB_CLUSTER_SHORT);
}

/**
 * @brief Intern hjälpare som lägger till en knappkandidat i out_items om plats finns.
 */
static void keybar_push(UiKeyBarItem *out, int *count, int max_items,
			int row, int prio, const char *fkey,
			const char *label_full, const char *label_short,
			int key_code)
{
	if (!out || !count || *count >= max_items) return;
	out[*count].row         = row;
	out[*count].prio        = prio;
	out[*count].fkey        = fkey ? fkey : "";
	out[*count].label_full  = label_full ? label_full : "";
	out[*count].label_short = label_short ? label_short : out[*count].label_full;
	out[*count].key_code    = key_code;
	(*count)++;
}

/**
 * @brief Bygger den kontextkänsliga listan av knappar för angiven vy och UI-kontext.
 * Inmatningsläget lägger Ctrl-kommandon utan F-tangent på rad 1. De hamnar på rad 0
 * när tui_keybar_rows() ser att en gemensam rad räcker.
 */
int tui_build_keybar_items(const UiKeyBarContext *ctx, UiKeyBarItem *out, int max_items)
{
	int n = 0;
	if (!ctx || !out || max_items <= 0) return 0;

	switch (ctx->view) {
	case KEYBAR_VIEW_SETTINGS:
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "Enter", i18n(MSG_KB_EDIT_SELECT),  i18n(MSG_KB_EDIT_SELECT_SHORT), '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    i18n(MSG_KB_HELP),         i18n(MSG_KB_HELP),              KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10",   i18n(MSG_KB_QUIT),         i18n(MSG_KB_QUIT_SHORT),        KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",   i18n(MSG_KB_SAVE_CLOSE),   i18n(MSG_KB_SAVE),              KEY_F(12));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   i18n(MSG_KB_CANCEL),       i18n(MSG_KB_CLOSE),             27);
		return n;

	case KEYBAR_VIEW_CABRILLO:
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "Enter", i18n(MSG_KB_EDIT_SELECT),  i18n(MSG_KB_EDIT_SELECT_SHORT), '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    i18n(MSG_KB_HELP),         i18n(MSG_KB_HELP),              KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",   i18n(MSG_KB_EXPORT),       i18n(MSG_KB_EXPORT_SHORT),      KEY_F(12));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   i18n(MSG_KB_CANCEL),       i18n(MSG_KB_CLOSE),             27);
		return n;

	case KEYBAR_VIEW_RIG_SETTINGS: {
		const char *f3_full  = (ctx->rig_active_field == 2) ? i18n(MSG_KB_RIG_MODEL) :
				       (ctx->rig_active_field == 3) ? i18n(MSG_KB_RIG_SCAN) : i18n(MSG_KB_RIG_MOD_DEV);
		const char *f3_short = (ctx->rig_active_field == 2) ? i18n(MSG_KB_RIG_MODEL_SHORT) :
				       (ctx->rig_active_field == 3) ? i18n(MSG_KB_RIG_SCAN_SHORT) : i18n(MSG_KB_RIG_MOD_DEV_SHORT);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F3",  f3_full,  f3_short, KEY_F(3));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F5",  i18n(MSG_KB_RIG_RECONN), i18n(MSG_KB_RIG_RECONN_SHORT), KEY_F(5));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F6",
			    ctx->rig_debug_paused ? i18n(MSG_KB_RIG_RESUME)       : i18n(MSG_KB_RIG_PAUSE),
			    ctx->rig_debug_paused ? i18n(MSG_KB_RIG_RESUME_SHORT) : i18n(MSG_KB_RIG_PAUSE_SHORT), KEY_F(6));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F7",  i18n(MSG_KB_RIG_CLEAR), i18n(MSG_KB_RIG_CLEAR_SHORT), KEY_F(7));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",  i18n(MSG_KB_HELP),      i18n(MSG_KB_HELP),            KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10", i18n(MSG_KB_QUIT),      i18n(MSG_KB_QUIT_SHORT),      KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", i18n(MSG_KB_SAVE),      i18n(MSG_KB_SAVE),            KEY_F(12));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc", i18n(MSG_KB_CLOSE),     i18n(MSG_KB_CLOSE),           27);
		return n;
	}

	case KEYBAR_VIEW_THEME_EDITOR:
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", i18n(MSG_KB_SAVE_APPLY), i18n(MSG_KB_SAVE),         '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "P",     i18n(MSG_KB_PRESET),     i18n(MSG_KB_PRESET_SHORT), 'p');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "R",     i18n(MSG_KB_RESET),      i18n(MSG_KB_RESET_SHORT),  'r');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    i18n(MSG_KB_HELP),       i18n(MSG_KB_HELP),         KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10",   i18n(MSG_KB_QUIT),       i18n(MSG_KB_QUIT_SHORT),   KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   i18n(MSG_KB_CANCEL),     i18n(MSG_KB_CANCEL_SHORT), 27);
		return n;

	case KEYBAR_VIEW_SEARCH:
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", i18n(MSG_KB_CONFIRM),     "OK",                        '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   i18n(MSG_KB_CANCEL),      i18n(MSG_KB_CANCEL_SHORT),   27);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "Del",   i18n(MSG_KB_CLEAR_FIELD), i18n(MSG_KB_CLEAR_FIELD_SHORT), KEY_DC);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    i18n(MSG_KB_HELP),        i18n(MSG_KB_HELP),           KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10",   i18n(MSG_KB_QUIT),        i18n(MSG_KB_QUIT_SHORT),     KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F12",   i18n(MSG_KB_SETTINGS),    i18n(MSG_KB_SETTINGS_SHORT), KEY_F(12));
		return n;

	case KEYBAR_VIEW_DISPLAY:
		if (ctx->search_active) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc", i18n(MSG_KB_RESET), i18n(MSG_KB_RESET_SHORT), 27);
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F3",
			    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH),
			    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH), KEY_F(3));
		if (!ctx->is_contest) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "F6",
				    ctx->show_notes ? i18n(MSG_KB_NOTES_ON)       : i18n(MSG_KB_NOTES),
				    ctx->show_notes ? i18n(MSG_KB_NOTES_ON_SHORT) : i18n(MSG_KB_NOTES_SHORT), KEY_F(6));
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      i18n(MSG_KB_KEY_ARROWS), i18n(MSG_KB_SCROLL),   i18n(MSG_KB_SCROLL_SHORT),   ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "PgUp/Dn",               i18n(MSG_KB_PAGE),     i18n(MSG_KB_PAGE),           ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",                    i18n(MSG_KB_HELP),     i18n(MSG_KB_HELP),           KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F10",                   i18n(MSG_KB_QUIT),     i18n(MSG_KB_QUIT_SHORT),     KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",                   i18n(MSG_KB_SETTINGS), i18n(MSG_KB_SETTINGS_SHORT), KEY_F(12));
		return n;

	case KEYBAR_VIEW_MAIN:
	default:
		break;
	}

	/* === KEYBAR_VIEW_MAIN === */
	if (ctx->focus_mode == FOCUS_CLUSTER) {
		const char *f1_full;
		const char *f1_short;

		keybar_f1_labels(ctx, 1, &f1_full, &f1_short);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter",
			    ctx->cat_connected ? i18n(MSG_KB_SELECT_QSY) : i18n(MSG_KB_SELECT_SPOT),
			    i18n(MSG_KB_SELECT_SHORT), '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",                   i18n(MSG_KB_BACK),         i18n(MSG_KB_BACK_SHORT),       27);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      i18n(MSG_KB_KEY_ARROWS), i18n(MSG_KB_SCROLL),       i18n(MSG_KB_SCROLL_SHORT),     ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F1",                    f1_full,                   f1_short,                      KEY_F(1));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F3",
			    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH),
			    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH), KEY_F(3));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F4",  i18n(MSG_KB_FORM),     i18n(MSG_KB_FORM_SHORT),     KEY_F(4));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",  i18n(MSG_KB_HELP),     i18n(MSG_KB_HELP),           KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F10", i18n(MSG_KB_QUIT),     i18n(MSG_KB_QUIT_SHORT),     KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", i18n(MSG_KB_SETTINGS), i18n(MSG_KB_SETTINGS_SHORT), KEY_F(12));
		return n;
	}

	if (ctx->focus_mode == FOCUS_LOG) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", i18n(MSG_KB_EDIT), i18n(MSG_KB_EDIT_SHORT), '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",
			    ctx->search_active ? i18n(MSG_KB_RESET)       : i18n(MSG_KB_FORM),
			    ctx->search_active ? i18n(MSG_KB_RESET_SHORT) : i18n(MSG_KB_BACK_SHORT), 27);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "Ins",
			    ctx->has_marked_rows ? i18n(MSG_KB_MARK_ON)       : i18n(MSG_KB_MARK),
			    ctx->has_marked_rows ? i18n(MSG_KB_MARK_ON_SHORT) : i18n(MSG_KB_MARK_SHORT), KEY_IC);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "c", i18n(MSG_KB_ROW_COLOR), i18n(MSG_KB_ROW_COLOR_SHORT), 'c');
		keybar_push(out, &n, max_items, 0,
			    ctx->has_marked_rows ? FKEY_PRIO_NORMAL : FKEY_PRIO_LOW,
			    "r", i18n(MSG_KB_CLEAR_MARKS), i18n(MSG_KB_CLEAR), 'r');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "w/s", i18n(MSG_KB_MOVE), i18n(MSG_KB_MOVE_SHORT), ERR);
		{
			const char *f1_full;
			const char *f1_short;

			keybar_f1_labels(ctx, 0, &f1_full, &f1_short);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "F1",
				    f1_full, f1_short, KEY_F(1));
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F3",
			    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH),
			    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH), KEY_F(3));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F4", i18n(MSG_KB_FORM), i18n(MSG_KB_FORM_SHORT), KEY_F(4));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F5",
			    ctx->has_marked_rows ? i18n(MSG_KB_HANDLED_ON)       : i18n(MSG_KB_HANDLED),
			    ctx->has_marked_rows ? i18n(MSG_KB_HANDLED_ON_SHORT) : i18n(MSG_KB_HANDLED_SHORT), KEY_F(5));
		if (!ctx->is_contest) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "F6",
				    ctx->show_notes ? i18n(MSG_KB_NOTES_ON)       : i18n(MSG_KB_NOTES),
				    ctx->show_notes ? i18n(MSG_KB_NOTES_ON_SHORT) : i18n(MSG_KB_NOTES_SHORT), KEY_F(6));
		}
		keybar_push(out, &n, max_items, 0,
			    ctx->has_unhandled_rows ? FKEY_PRIO_NORMAL : FKEY_PRIO_LOW,
			    "F7", i18n(MSG_KB_ALL_HANDLED), i18n(MSG_KB_ALL_HANDLED_SHORT), KEY_F(7));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Del",
			    ctx->has_marked_rows ? i18n(MSG_KB_DELETE_ON)       : i18n(MSG_KB_DELETE),
			    ctx->has_marked_rows ? i18n(MSG_KB_DELETE_ON_SHORT) : i18n(MSG_KB_DELETE_SHORT), KEY_DC);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",  i18n(MSG_KB_HELP),     i18n(MSG_KB_HELP),           KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10", i18n(MSG_KB_QUIT),     i18n(MSG_KB_QUIT_SHORT),     KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", i18n(MSG_KB_SETTINGS), i18n(MSG_KB_SETTINGS_SHORT), KEY_F(12));
		return n;
	}

	/* === FOCUS_INPUT (Inmatningsformuläret: Contest-läge respektive DX-läge) === */
	if (ctx->active_field == FLD_BAND) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", i18n(MSG_KB_BAND_SELECT), "Band", '\n');
	} else if (ctx->editing_active) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", i18n(MSG_KB_SAVE), i18n(MSG_KB_SAVE), '\n');
	} else if (ctx->has_call_input) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", i18n(MSG_KB_LOG), i18n(MSG_KB_LOG), '\n');
	}

	keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",
		    ctx->search_active ? i18n(MSG_KB_RESET)       : (ctx->editing_active ? i18n(MSG_KB_CANCEL)       : i18n(MSG_KB_CLEAR)),
		    ctx->search_active ? i18n(MSG_KB_RESET_SHORT) : (ctx->editing_active ? i18n(MSG_KB_CANCEL_SHORT) : i18n(MSG_KB_CLEAR)), 27);
	if (ctx->is_contest) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "Ins",
			    ctx->contest_ovr ? i18n(MSG_KB_MODE_OVR) : i18n(MSG_KB_MODE_INS),
			    ctx->contest_ovr ? "OVR"                 : "INS", KEY_IC);
	}
	{
		const char *f1_full;
		const char *f1_short;

		keybar_f1_labels(ctx, 0, &f1_full, &f1_short);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F1",
			    f1_full, f1_short, KEY_F(1));
	}
	keybar_push(out, &n, max_items, 0,
		    ctx->time_frozen ? FKEY_PRIO_HIGH : FKEY_PRIO_LOW, "F2",
		    ctx->time_frozen ? i18n(MSG_KB_START_UTC) : i18n(MSG_KB_CLOCK),
		    ctx->time_frozen ? "UTC*"                 : "UTC", KEY_F(2));
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F3",
		    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH),
		    ctx->search_active ? i18n(MSG_KB_SEARCH_ON) : i18n(MSG_KB_SEARCH), KEY_F(3));
	keybar_push(out, &n, max_items, 0,
		    ctx->log_has_rows ? FKEY_PRIO_CRITICAL : FKEY_PRIO_LOW,
		    "F4", i18n(MSG_KB_LOG_VIEW), i18n(MSG_KB_LOG_VIEW), KEY_F(4));

	if (!ctx->is_contest) {
		keybar_push(out, &n, max_items, 0,
			    (ctx->qrz_lookup_enabled || ctx->log_has_rows) ? FKEY_PRIO_HIGH : FKEY_PRIO_LOW,
			    "F5", i18n(MSG_KB_LOOKUP), i18n(MSG_KB_LOOKUP_SHORT), KEY_F(5));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "F6",
			    ctx->show_notes ? i18n(MSG_KB_NOTES_ON)       : i18n(MSG_KB_NOTES),
			    ctx->show_notes ? i18n(MSG_KB_NOTES_ON_SHORT) : i18n(MSG_KB_NOTES_SHORT), KEY_F(6));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "F7", "QRB", "QRB", KEY_F(7));
	}

	keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",  i18n(MSG_KB_HELP),     i18n(MSG_KB_HELP),           KEY_F(9));
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F10", i18n(MSG_KB_QUIT),     i18n(MSG_KB_QUIT_SHORT),     KEY_F(10));
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", i18n(MSG_KB_SETTINGS), i18n(MSG_KB_SETTINGS_SHORT), KEY_F(12));

	/* Ctrl-kommandon utan F-tangent. Rad 1 tills bredden räcker för en gemensam rad. */
	if (ctx->is_contest) {
		keybar_push(out, &n, max_items, 1, FKEY_PRIO_HIGH, "^W", i18n(MSG_KB_DX_MODE), "DX", 23);
	} else {
		keybar_push(out, &n, max_items, 1, FKEY_PRIO_HIGH, "^W", i18n(MSG_KB_CONTEST), i18n(MSG_KB_CONTEST_SHORT), 23);
	}
	keybar_push(out, &n, max_items, 1, FKEY_PRIO_HIGH, "^G",
		    ctx->ring_mode ? i18n(MSG_KB_RING_ON)       : i18n(MSG_KB_RING),
		    ctx->ring_mode ? i18n(MSG_KB_RING_ON_SHORT) : i18n(MSG_KB_RING), 7);
	if (!ctx->is_contest) {
		keybar_push(out, &n, max_items, 1, FKEY_PRIO_HIGH, "^E",
			    ctx->filter_log ? i18n(MSG_KB_FILTER_ON)       : i18n(MSG_KB_FILTER),
			    ctx->filter_log ? i18n(MSG_KB_FILTER_ON_SHORT) : i18n(MSG_KB_FILTER_SHORT), 5);
	}
	keybar_push(out, &n, max_items, 1, FKEY_PRIO_NORMAL, "^A", i18n(MSG_KB_STATS),    i18n(MSG_KB_STATS_SHORT),   1);
	keybar_push(out, &n, max_items, 1, FKEY_PRIO_NORMAL, "^P", i18n(MSG_KB_OPERATOR), "OP",                       16);
	keybar_push(out, &n, max_items, 1, FKEY_PRIO_HIGH,   "^V", i18n(MSG_KB_DISPLAY),  i18n(MSG_KB_DISPLAY_SHORT), 22);

	return n;
}

/**
 * @brief Beräknar den totala kolumnbredden (inkl. 1 mellanslag mellan knappar) för synliga element på en rad.
 */
static int keybar_calc_row_width(const int *visible, const int *use_short,
				 const int *klen, const int *flen, const int *slen,
				 int n)
{
	int vis_cnt = 0;
	int sum_w = 0;

	for (int k = 0; k < n; ++k) {
		if (!visible[k]) continue;
		sum_w += klen[k] + (use_short[k] ? slen[k] : flen[k]);
		vis_cnt++;
	}
	return (vis_cnt > 1) ? (sum_w + vis_cnt - 1) : sum_w;
}

/**
 * @brief Placerar knappkandidater på 1 eller 2 rader inom total_cols kolumner.
 * Komprimerar etiketter stegvis vid utrymmesbrist och prioriterar bort lägst prioriterade
 * knappar om inte alla får plats, med bibehållen vänster-till-höger-ordning.
 * @return Antal placerade knappar i out_placed.
 */
int tui_layout_keybar(const UiKeyBarItem *items, int count,
		      int num_rows, int total_cols,
		      UiKeyBarPlaced *out_placed, int max_out)
{
	if (!items || count <= 0 || !out_placed || max_out <= 0 ||
	    num_rows <= 0 || total_cols <= 0) {
		return 0;
	}
	if (count > UI_MAX_FKEY_ITEMS) count = UI_MAX_FKEY_ITEMS;
	if (num_rows > 2) num_rows = 2;

	int placed_cnt = 0;

	for (int r = 0; r < num_rows; ++r) {
		int idx[UI_MAX_FKEY_ITEMS];
		int prio[UI_MAX_FKEY_ITEMS];
		int klen[UI_MAX_FKEY_ITEMS];
		int flen[UI_MAX_FKEY_ITEMS];
		int slen[UI_MAX_FKEY_ITEMS];
		int visible[UI_MAX_FKEY_ITEMS];
		int use_short[UI_MAX_FKEY_ITEMS];
		int n = 0;

		for (int i = 0; i < count; ++i) {
			int item_row = items[i].row;
			if (item_row < 0) item_row = 0;
			if (item_row >= num_rows) item_row = num_rows - 1;
			if (item_row != r) continue;

			const char *fk = items[i].fkey ? items[i].fkey : "";
			const char *lf = items[i].label_full ? items[i].label_full : "";
			const char *ls = items[i].label_short ? items[i].label_short : lf;

			idx[n]       = i;
			prio[n]      = items[i].prio;
			klen[n]      = utf8_display_width(fk);
			flen[n]      = utf8_display_width(lf);
			slen[n]      = utf8_display_width(ls);
			visible[n]   = 1;
			use_short[n] = (slen[n] >= flen[n]) ? 1 : 0;
			n++;
		}

		if (n == 0) continue;

		/* Steg 1: Komprimera etiketter stegvis från lägsta prioritet (höger-till-vänster vid lika) */
		int row_w = keybar_calc_row_width(visible, use_short, klen, flen, slen, n);
		while (row_w > total_cols) {
			int best = -1;
			int best_prio = -1;
			for (int k = 0; k < n; ++k) {
				if (!visible[k] || use_short[k]) continue;
				if (prio[k] >= best_prio) {
					best_prio = prio[k];
					best = k;
				}
			}
			if (best < 0) break;
			use_short[best] = 1;
			row_w = keybar_calc_row_width(visible, use_short, klen, flen, slen, n);
		}

		/* Steg 2: Prioritera bort minst viktiga knappar om raden fortfarande är för bred */
		while (row_w > total_cols) {
			int best = -1;
			int best_prio = -1;
			for (int k = 0; k < n; ++k) {
				if (!visible[k]) continue;
				if (prio[k] >= best_prio) {
					best_prio = prio[k];
					best = k;
				}
			}
			if (best < 0) break;
			visible[best] = 0;
			row_w = keybar_calc_row_width(visible, use_short, klen, flen, slen, n);
		}

		/* Steg 3: Placera kvarvarande knappar i ursprunglig ordning från vänster till höger */
		int col = 0;
		for (int k = 0; k < n; ++k) {
			if (!visible[k]) continue;
			if (placed_cnt >= max_out) break;

			const UiKeyBarItem *it = &items[idx[k]];
			const char *lf = it->label_full ? it->label_full : "";
			const char *ls = it->label_short ? it->label_short : lf;
			const char *lbl = use_short[k] ? ls : lf;
			int lw = use_short[k] ? slen[k] : flen[k];
			int w = klen[k] + lw;

			if (w <= 0 || col + w > total_cols) continue;

			out_placed[placed_cnt].row      = r;
			out_placed[placed_cnt].x1       = col;
			out_placed[placed_cnt].x2       = col + w - 1;
			out_placed[placed_cnt].fkey     = it->fkey ? it->fkey : "";
			out_placed[placed_cnt].label    = lbl;
			out_placed[placed_cnt].key_code = it->key_code;
			placed_cnt++;

			col += w + 1;
		}
	}

	return placed_cnt;
}

/**
 * @brief Ritar den kontextkänsliga 1- eller 2-radiga funktionsknappslisten längst ned
 * och registrerar klickbara mus-hitboxes på rätt skärmrad.
 */
void tui_draw_keybar(const UiKeyBarContext *ctx)
{
	if (!ctx || LINES <= 0 || COLS <= 0) return;

	int num_rows = tui_keybar_rows(ctx, COLS);
	if (num_rows > LINES) num_rows = 1;
	if (ctx->view == KEYBAR_VIEW_MAIN || ctx->view == KEYBAR_VIEW_DISPLAY) {
		s_main_keybar_rows = num_rows;
	}
	int base_y = LINES - num_rows;

	attron(COLOR_PAIR(CP_TOPBAR));
	for (int r = 0; r < num_rows; ++r) {
		mvhline(base_y + r, 0, ' ', COLS);
	}
	attroff(COLOR_PAIR(CP_TOPBAR));

	UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
	UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS] = {0};
	int item_cnt = tui_build_keybar_items(ctx, items, UI_MAX_FKEY_ITEMS);
	int placed_cnt = tui_layout_keybar(items, item_cnt, num_rows, COLS,
					   placed, UI_MAX_FKEY_ITEMS);

	tui_register_keybar_hits(base_y, placed, placed_cnt);

	for (int i = 0; i < placed_cnt; ++i) {
		int y = base_y + placed[i].row;
		int col = placed[i].x1;
		int klen = utf8_display_width(placed[i].fkey);

		attron(COLOR_PAIR(CP_FKEY_NUM) | A_BOLD);
		mvprintw(y, col, "%s", placed[i].fkey);
		attroff(COLOR_PAIR(CP_FKEY_NUM) | A_BOLD);
		col += klen;

		attron(COLOR_PAIR(CP_FKEY_LABEL));
		mvprintw(y, col, "%s", placed[i].label);
		attroff(COLOR_PAIR(CP_FKEY_LABEL));

		int sep_col = placed[i].x2 + 1;
		if (sep_col < COLS) {
			mvaddch(y, sep_col, ' ');
		}
	}
}
