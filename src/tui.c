/**
 * @file tui.c
 * @brief Terminalgränssnitt: init, ramar, DX-huvudskärm, sök och dialoger.
 */

#include "tui.h"
#include "i18n.h"
#include "net_sync.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "greyline.h"
#include "space_weather.h"
#include "dxcluster.h"
#include "local_spot.h"
#include "rig_cat.h"
#include "util.h"
#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* Ringläge, filtrerade index och kolumnlayout ligger i tui_log_view.c. */


/**
 * @brief Initierar curses-läget, konfigurerar tangentbord och definierar specialtangenter.
 */
void tui_init(void)
{
	initscr();
	set_escdelay(25);
	cbreak();
	noecho();
	keypad(stdscr, TRUE);

	/* Inaktivera XON/XOFF mjukvaruflödesstyrning (Ctrl+S och Ctrl+Q)
	 * så att Ctrl+S når applikationen och inte fryser terminalen */
	struct termios tty_attrs;
	if (tcgetattr(STDIN_FILENO, &tty_attrs) == 0) {
		tty_attrs.c_iflag &= ~(IXON | IXOFF);
		tcsetattr(STDIN_FILENO, TCSANOW, &tty_attrs);
	}
	define_key("\033[1;5H", KEY_CTRL_HOME);
	define_key("\033[1;5F", KEY_CTRL_END);
	define_key("\033[1;6H", KEY_CTRL_HOME);
	define_key("\033[1;6F", KEY_CTRL_END);
	define_key("\033[7^",   KEY_CTRL_HOME);
	define_key("\033[8^",   KEY_CTRL_END);
	define_key("\033[7;5~", KEY_CTRL_HOME);
	define_key("\033[8;5~", KEY_CTRL_END);
	define_key("\033[1;5A", KEY_CTRL_UP);
	define_key("\033[1;5B", KEY_CTRL_DOWN);
	define_key("\033[1;5C", KEY_CTRL_RIGHT);
	define_key("\033[1;5D", KEY_CTRL_LEFT);
	define_key("\033[5A",   KEY_CTRL_UP);
	define_key("\033[5B",   KEY_CTRL_DOWN);
	define_key("\033[5C",   KEY_CTRL_RIGHT);
	define_key("\033[5D",   KEY_CTRL_LEFT);
	define_key("\033Oa",    KEY_CTRL_UP);
	define_key("\033Ob",    KEY_CTRL_DOWN);
	define_key("\033Oc",    KEY_CTRL_RIGHT);
	define_key("\033Od",    KEY_CTRL_LEFT);
	define_key("\033[H",    KEY_HOME);
	define_key("\033[F",    KEY_END);
	define_key("\033OH",    KEY_HOME);
	define_key("\033OF",    KEY_END);
	define_key("\033[1~",   KEY_HOME);
	define_key("\033[4~",   KEY_END);
	define_key("\033[5~",   KEY_PPAGE);
	define_key("\033[6~",   KEY_NPAGE);
	curs_set(1);
	timeout(250);

	/* Sätt terminalens fönstertitel om terminalemulatorn stöder OSC */
	printf("\033]0;%s (%s)\007", APP_TITLE_STRING, APP_BUILD_DATE);
	fflush(stdout);
	flushinp();
}

typedef struct {
	int y;
	int x1;
	int x2;
	int key_code;
} FKeyHit;

static MainScreenHitboxes g_main_hb;
static FKeyHit g_fkey_hits[UI_MAX_FKEY_HITS];
static int g_fkey_hit_count = 0;

/**
 * @brief Nollställer huvudskärmens klickbara hitbox-tabell inför ny utritning.
 */
static void reset_main_hitboxes(void)
{
	memset(&g_main_hb, 0, sizeof(g_main_hb));
	g_main_hb.cat_indicator.y = -1;
	g_main_hb.clu_indicator.y = -1;
	g_main_hb.lan_indicator.y = -1;
	g_main_hb.op_indicator.y = -1;
	g_main_hb.clock_badge.y = -1;
	g_main_hb.cluster_title.y = -1;
	for (int i = 0; i < QSO_FIELD_COUNT; ++i) {
		g_main_hb.fields[i].y = -1;
	}
	for (int i = 0; i < UI_MAX_HIT_ROWS; ++i) {
		g_main_hb.cluster_row_spot[i] = -1;
		g_main_hb.log_row_pos[i] = -1;
	}
	g_main_hb.peer_inset.y1 = -1;
}

static int g_quit_requested = 0;
static int g_settings_requested = 0;

/**
 * @brief Begär global avslutning (Ctrl+Q / F10).
 */
void tui_request_quit(void)
{
	g_quit_requested = 1;
}

/**
 * @brief Returnerar 1 om global avslutning har begärts.
 */
int tui_quit_requested(void)
{
	return g_quit_requested;
}

/**
 * @brief Begär att F12-inställningarna ska öppnas från annan modal/vy.
 */
void tui_request_settings(void)
{
	g_settings_requested = 1;
}

/**
 * @brief Hämtar och nollställer begäran om att öppna inställningar.
 */
int tui_consume_settings_request(void)
{
	int v = g_settings_requested;
	g_settings_requested = 0;
	return v;
}

/**
 * @brief Slår på eller av ncurses-musstöd (med mouseinterval(0) för omedelbara klick).
 */
void tui_set_mouse_enabled(int enabled)
{
	if (enabled) {
		/* Inkludera även *_RELEASED samt BUTTON2/4/5 så att ncurses aldrig filtrerar bort
		 * mus-händelser internt i wget_wch() (vilket annars kan få timeout() att blockera). */
		mmask_t mask = BUTTON1_PRESSED | BUTTON1_RELEASED |
			       BUTTON2_PRESSED | BUTTON2_RELEASED |
			       BUTTON3_PRESSED | BUTTON3_RELEASED |
			       BUTTON4_PRESSED | BUTTON4_RELEASED;
#ifdef BUTTON5_PRESSED
		mask |= BUTTON5_PRESSED;
#endif
#ifdef BUTTON5_RELEASED
		mask |= BUTTON5_RELEASED;
#endif
#ifdef BUTTON_CTRL
		mask |= BUTTON_CTRL;
#endif
#ifdef BUTTON_SHIFT
		mask |= BUTTON_SHIFT;
#endif
#ifdef BUTTON_ALT
		mask |= BUTTON_ALT;
#endif
		mousemask(mask, NULL);
		mouseinterval(0);
	} else {
		mousemask(0, NULL);
	}
}

int tui_poll_get_wch(int timeout_ms, wint_t *wch_out)
{
	wint_t local_wch = 0;
	wint_t *dst = wch_out ? wch_out : &local_wch;
	*dst = 0;

	nodelay(stdscr, TRUE);
	int res = get_wch(dst);
	if (res == ERR) {
		struct pollfd pfd;
		pfd.fd = STDIN_FILENO;
		pfd.events = POLLIN;
		pfd.revents = 0;
		int pr = poll(&pfd, 1, timeout_ms);
		if (pr > 0) {
			timeout(25);
			res = get_wch(dst);
		} else if (pr < 0 && errno == EINTR) {
			/* T.ex. SIGWINCH (KEY_RESIZE) */
			res = get_wch(dst);
		}
	}
	nodelay(stdscr, FALSE);
	return res;
}

/**
 * @brief Returnerar monoton tidsstämpel i millisekunder (används bl.a. för dubbelklick).
 */
int64_t tui_now_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
	}
	return (int64_t)time(NULL) * 1000LL;
}

/**
 * @brief Nollställer tillståndet för mjukvarubaserad dubbelklicksdetektering.
 */
void tui_reset_double_click(UiDoubleClickState *state)
{
	if (!state) return;
	state->last_id = -1;
	state->last_ms = 0;
}

/**
 * @brief Registrerar ett musklick på item_id och returnerar 1 om det är ett dubbelklick.
 */
int tui_check_double_click(UiDoubleClickState *state, int item_id, int64_t now_ms)
{
	if (!state || item_id < 0) return 0;
	if (state->last_id == item_id &&
	    state->last_ms > 0 &&
	    now_ms >= state->last_ms &&
	    (now_ms - state->last_ms) <= UI_DOUBLE_CLICK_MS) {
		state->last_id = -1;
		state->last_ms = 0;
		return 1;
	}
	state->last_id = item_id;
	state->last_ms = now_ms;
	return 0;
}

/**
 * @brief Returnerar skrivbar pekare till huvudskärmens hitbox-tabell.
 */
MainScreenHitboxes *tui_main_hitboxes(void)
{
	return &g_main_hb;
}

/**
 * @brief Returnerar skrivskyddad pekare till huvudskärmens hitbox-tabell.
 */
const MainScreenHitboxes *tui_get_main_hitboxes(void)
{
	return tui_main_hitboxes();
}

/**
 * @brief Registrerar färdigplacerade bottenlistknappar som klickbara mus-hitboxes.
 */
void tui_register_keybar_hits(int base_y, const UiKeyBarPlaced *placed, int placed_count)
{
	g_fkey_hit_count = 0;
	if (!placed || placed_count <= 0) return;

	for (int i = 0; i < placed_count && g_fkey_hit_count < UI_MAX_FKEY_HITS; ++i) {
		if (placed[i].key_code == ERR) continue;
		g_fkey_hits[g_fkey_hit_count].y = base_y + placed[i].row;
		g_fkey_hits[g_fkey_hit_count].x1 = placed[i].x1;
		g_fkey_hits[g_fkey_hit_count].x2 = placed[i].x2;
		g_fkey_hits[g_fkey_hit_count].key_code = placed[i].key_code;
		g_fkey_hit_count++;
	}
}

/**
 * @brief Kontrollerar om musklick på (y, x) träffar en knapp i bottenradernas F-tangentlist.
 * @return Motsvarande tangentkod (t.ex. KEY_F(12)) eller ERR vid miss.
 */
int tui_hit_test_fkey_bar(int y, int x)
{
	if (y < 0 || x < 0) return ERR;
	for (int i = 0; i < g_fkey_hit_count; ++i) {
		if (y == g_fkey_hits[i].y &&
		    x >= g_fkey_hits[i].x1 && x <= g_fkey_hits[i].x2) {
			return g_fkey_hits[i].key_code;
		}
	}
	return ERR;
}

/**
 * @brief Hjälpfunktion som testar om koordinaten (y, x) ligger inom ett 1-radsintervall.
 */
static int in_rect1d(const UiRect1D *r, int y, int x)
{
	return (r && r->y >= 0 && y == r->y && x >= r->x1 && x <= r->x2);
}

/**
 * @brief Hjälpfunktion som testar om koordinaten (y, x) ligger inom en 2D-rektangel.
 */
static int in_box(const UiBoxRect *b, int y, int x)
{
	return (b && y >= b->y1 && y <= b->y2 && x >= b->x1 && x <= b->x2);
}

/**
 * @brief Avgör vilket gränssnittselement på huvudskärmen som träffats av ett musklick på (y, x).
 */
UiHitResult tui_hit_test_main(const MainScreenHitboxes *hb, int y, int x)
{
	UiHitResult res = { HIT_NONE, -1 };

	int fkey = tui_hit_test_fkey_bar(y, x);
	if (fkey != ERR) {
		res.kind = HIT_FKEY;
		res.index = fkey;
		return res;
	}

	if (!hb || !hb->valid) return res;

	if (in_rect1d(&hb->cat_indicator, y, x)) {
		res.kind = HIT_CAT_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->clu_indicator, y, x)) {
		res.kind = HIT_CLU_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->lan_indicator, y, x)) {
		res.kind = HIT_LAN_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->op_indicator, y, x)) {
		res.kind = HIT_OP_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->clock_badge, y, x)) {
		res.kind = HIT_CLOCK_BADGE;
		return res;
	}

	for (int i = 0; i < QSO_FIELD_COUNT; ++i) {
		if (in_rect1d(&hb->fields[i], y, x)) {
			res.kind = HIT_INPUT_FIELD;
			res.index = i;
			return res;
		}
	}

	if (hb->cluster_visible) {
		if (in_rect1d(&hb->cluster_title, y, x)) {
			res.kind = HIT_CLUSTER_TITLE;
			return res;
		}
		if (in_box(&hb->cluster_box, y, x)) {
			if (y >= 0 && y < UI_MAX_HIT_ROWS && hb->cluster_row_spot[y] >= 0) {
				res.kind = HIT_CLUSTER_SPOT;
				res.index = hb->cluster_row_spot[y];
				return res;
			}
			res.kind = HIT_CLUSTER_BOX;
			return res;
		}
	}

	if (in_box(&hb->input_box, y, x)) {
		res.kind = HIT_INPUT_BOX;
		return res;
	}

	if (hb->peer_inset.y2 > hb->peer_inset.y1 && in_box(&hb->peer_inset, y, x)) {
		return res;
	}

	if (in_box(&hb->log_box, y, x)) {
		if (y >= 0 && y < UI_MAX_HIT_ROWS && hb->log_row_pos[y] >= 0) {
			res.kind = HIT_LOG_ROW;
			res.index = hb->log_row_pos[y];
			return res;
		}
		res.kind = HIT_LOG_BOX;
		return res;
	}

	return res;
}

/**
 * @brief Avslutar ncurses och återställer terminalen till normalt läge.
 */
void tui_cleanup(void)
{
	tui_set_ring_hidden(NULL, 0); /* Frigör ringlägets dolda ID-lista (tui_log_view.c) */
	tui_set_ring_mode(0);
	tui_set_ring_full_log(0);
	mousemask(0, NULL);
	endwin();
}

/* Aktivt färgschema och färgpar ligger i tui_theme.c. */


/**
 * @brief Ritar en inramad ruta (box) med titel och fokusmarkering.
 * @param y Översta raden.
 * @param x Vänstra kolumnen.
 * @param h Höjd i rader.
 * @param w Bredd i kolumner.
 * @param title Titeltext i rutans överkant.
 * @param has_focus 1 om sektionen har tangentbordsfokus.
 */
void draw_box_with_title(int y, int x, int h, int w, const char *title, int has_focus)
{
	if (h < 2 || w < 4) return;
	int color = has_focus ? CP_BORDER_ACTIVE : CP_BORDER;
	int attr  = has_focus ? A_BOLD : 0;
	attron(COLOR_PAIR(color) | attr);
	mvaddch(y, x, ACS_ULCORNER);
	mvhline(y, x + 1, ACS_HLINE, w - 2);
	mvaddch(y, x + w - 1, ACS_URCORNER);

	for (int r = y + 1; r < y + h - 1; ++r) {
		mvaddch(r, x, ACS_VLINE);
		mvaddch(r, x + w - 1, ACS_VLINE);
	}

	mvaddch(y + h - 1, x, ACS_LLCORNER);
	mvhline(y + h - 1, x + 1, ACS_HLINE, w - 2);
	mvaddch(y + h - 1, x + w - 1, ACS_LRCORNER);
	attroff(COLOR_PAIR(color) | attr);

	if (title != NULL && title[0] != '\0') {
		int tlen = utf8_display_width(title);
		if (tlen + 4 <= w) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(y, x + 2, " %s ", title);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
	}
}

/* Modala dialoger (förlopp, radering, checksumma, operatör, LAN-synk) ligger i tui_modal.c. */

/**
 * @brief Klusterlänk för ● CLU i topplisten.
 * @return 2 om den här noden har egen telnet, 1 om spots kommer via LAN, annars 0.
 */
int tui_cluster_link_state(void)
{
	if (dxcluster_is_connected())
		return 2;
	if (dxcluster_lan_is_up())
		return 1;
	return 0;
}

int tui_local_spot_on(const StationSettings *st)
{
	return (st != NULL && st->show_local_spot) ? 1 : 0;
}

int tui_side_panel_visible(const StationSettings *st, int display_mode)
{
	if (display_mode || st == NULL || COLS < 74) return 0;
	return (st->show_local_spot || st->show_cluster) ? 1 : 0;
}

void tui_side_panel_get_spots(const StationSettings *st, const QSO *qso,
			      const QSOList *log_list, int contest_mode,
			      DxSpot *out, int max_out, int *out_count)
{
	const char *band = NULL;

	if (out_count) *out_count = 0;
	if (!out || max_out <= 0 || !out_count) return;
	if (st && st->cluster_band_filter && qso && qso->band[0]) band = qso->band;
	if (tui_local_spot_on(st)) {
		local_spot_get_spots(out, max_out, band, log_list, contest_mode, out_count);
	} else {
		dxcluster_get_spots(out, max_out, band, out_count);
	}
}

/**
 * @brief Ritar översta statuslisten med programnamn, egen anropssignal, QTH och UTC-klocka.
 * @param st Min stations inställningar.
 */
void draw_top_bar_ex(const StationSettings *st, int display_mode, int ring_mode)
{
	attron(COLOR_PAIR(CP_TOPBAR));
	mvhline(0, 0, ' ', COLS);
	attroff(COLOR_PAIR(CP_TOPBAR));

	attron(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);
	mvprintw(0, 1, "%s", APP_NAME);
	attroff(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);

	int ver_col = 1 + utf8_display_width(APP_NAME) + 1;
	attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
	mvprintw(0, ver_col, "v%s", APP_VERSION);
	attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

	int after_ver_col = ver_col + 1 + utf8_display_width(APP_VERSION);

	/* Radio/CAT-indikator i statusraden (döljs i Display Mode) */
	g_main_hb.cat_indicator.y = -1;
	if (!display_mode) {
		int cat_col = after_ver_col + 2;
		RigSnapshot top_snap;
		memset(&top_snap, 0, sizeof(top_snap));
		if (st != NULL && st->rig.enabled) {
			rig_cat_get_snapshot(&top_snap);
		}
		int cat_on = (st != NULL && st->rig.enabled &&
			      top_snap.state == RIG_CONN_CONNECTED);
		int cat_try = (st != NULL && st->rig.enabled &&
			       top_snap.state == RIG_CONN_CONNECTING);
		int cat_locked = (st != NULL && st->rig.enabled &&
				  top_snap.state == RIG_CONN_LOCKED);
		int cat_w = cat_locked ? 6 : 5;
		if (cat_col + cat_w + 1 < COLS) {
			/* Gul medan försöket pågår. Grön först när radion har svarat. */
			int cat_pair = cat_on ? CP_TOPBAR_CAT_ON :
				       cat_try ? CP_TOPBAR_CLU_LAN :
						 CP_TOPBAR_CAT_OFF;
			int cat_attr = (cat_on || cat_try) ? A_BOLD : A_DIM;
			attron(COLOR_PAIR(cat_pair) | cat_attr);
			mvprintw(0, cat_col, "●");
			attroff(COLOR_PAIR(cat_pair) | cat_attr);
			attron(COLOR_PAIR(CP_TOPBAR));
			mvprintw(0, cat_col + 1, " CAT");
			attroff(COLOR_PAIR(CP_TOPBAR));
			if (cat_locked) {
				attron(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);
				mvprintw(0, cat_col + 5, "!");
				attroff(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);
			}
			g_main_hb.cat_indicator.y = 0;
			g_main_hb.cat_indicator.x1 = cat_col;
			g_main_hb.cat_indicator.x2 = cat_col + cat_w - 1;
			after_ver_col = cat_col + cat_w;
		}
	} else {
		int dsp_col = after_ver_col + 2;
		if (dsp_col + 10 < COLS) {
			attron(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			mvprintw(0, dsp_col, "[DISPLAY]");
			attroff(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			after_ver_col = dsp_col + 9;
		}
	}

	/* DX-klusterindikator i topplisten (döljs i Display Mode, klickbar) */
	g_main_hb.clu_indicator.y = -1;
	if (!display_mode) {
		int clu_col = after_ver_col + 2;
		int clu_w = 5; /* "● CLU" */
		if (clu_col + clu_w + 1 < COLS) {
			int clu_st = tui_cluster_link_state();
			int clu_pair = (clu_st == 2) ? CP_TOPBAR_CAT_ON :
				       (clu_st == 1) ? CP_TOPBAR_CLU_LAN : CP_TOPBAR_CAT_OFF;
			int clu_on = (clu_st != 0);
			attron(COLOR_PAIR(clu_pair) | (clu_on ? A_BOLD : A_DIM));
			mvprintw(0, clu_col, "●");
			attroff(COLOR_PAIR(clu_pair) | (clu_on ? A_BOLD : A_DIM));
			attron(COLOR_PAIR(CP_TOPBAR));
			mvprintw(0, clu_col + 1, " CLU");
			attroff(COLOR_PAIR(CP_TOPBAR));
			g_main_hb.clu_indicator.y = 0;
			g_main_hb.clu_indicator.x1 = clu_col;
			g_main_hb.clu_indicator.x2 = clu_col + clu_w - 1;
			after_ver_col = clu_col + clu_w;
		}
	}

	/* Multi-op LAN-synk indikator i topplisten (klickbar) */
	g_main_hb.lan_indicator.y = -1;
	if (st != NULL && (st->net_sync.enabled || net_sync_is_running())) {
		NetSyncStatus nst;
		net_sync_get_status(&nst);
		char lan_txt[32];
		int has_warn = (nst.last_warning[0] != '\0');
		snprintf(lan_txt, sizeof(lan_txt), " LAN (%d)%s%s",
			 nst.peer_count,
			 nst.is_coordinator ? "*" : "",
			 has_warn ? "!" : "");
		int lan_col = after_ver_col + 2;
		int lan_w = 1 + utf8_display_width(lan_txt);
		if (lan_col + lan_w + 4 < COLS) {
			int lan_ok = (nst.running && nst.peer_count > 0);
			attron(COLOR_PAIR(lan_ok ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
			       (lan_ok ? A_BOLD : A_DIM));
			mvprintw(0, lan_col, "●");
			attroff(COLOR_PAIR(lan_ok ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
				(lan_ok ? A_BOLD : A_DIM));
			attron(COLOR_PAIR(CP_TOPBAR));
			mvprintw(0, lan_col + 1, "%s", lan_txt);
			attroff(COLOR_PAIR(CP_TOPBAR));
			g_main_hb.lan_indicator.y  = 0;
			g_main_hb.lan_indicator.x1 = lan_col;
			g_main_hb.lan_indicator.x2 = lan_col + lan_w - 1;
			after_ver_col = lan_col + lan_w;
		}
	}

	if (ring_mode) {
		int ring_col = after_ver_col + 2;
		if (ring_col + 6 < COLS) {
			attron(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			mvprintw(0, ring_col, "[RING]");
			attroff(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			after_ver_col = ring_col + 6;
		}
	}

	char station_info[160];
	char call_part[80] = "";
	char clean_call[32] = "";
	if (st != NULL && st->call[0] != '\0') {
		copy_str(clean_call, sizeof(clean_call), st->call);
	}
	const char *my_call = clean_call[0] ? clean_call : "SM5UEI";
	const char *my_op   = (st != NULL) ? st->operator_call : "";
	if (my_op[0] != '\0' && strcasecmp(my_op, my_call) != 0) {
		snprintf(call_part, sizeof(call_part), "%s (OP: %s)", my_call, my_op);
	} else {
		copy_str(call_part, sizeof(call_part), my_call);
	}
	const char *my_qth  = (st != NULL && st->qth[0] != '\0') ? st->qth : "";
	const char *my_grid = (st != NULL && st->gridsquare[0] != '\0') ? st->gridsquare : "";

	if (my_qth[0] != '\0' && my_grid[0] != '\0') {
		snprintf(station_info, sizeof(station_info), "%s %s %s", call_part, my_qth, my_grid);
	} else if (my_qth[0] != '\0') {
		snprintf(station_info, sizeof(station_info), "%s %s", call_part, my_qth);
	} else if (my_grid[0] != '\0') {
		snprintf(station_info, sizeof(station_info), "%s %s", call_part, my_grid);
	} else {
		snprintf(station_info, sizeof(station_info), "%s", call_part);
	}

	char time_str[64];
	get_utc_strings(NULL, 0, NULL, 0, time_str, sizeof(time_str));
	int time_col = COLS - utf8_display_width(time_str) - 2;

	int info_w = utf8_display_width(station_info);
	int info_col = (COLS - info_w) / 2;
	int min_info_col = after_ver_col + 1;

	g_main_hb.op_indicator.y = -1;
	if (info_col < min_info_col) info_col = min_info_col;
	if (time_col > min_info_col) {
		if (info_col + info_w < time_col) {
			attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
			mvprintw(0, info_col, "%s", station_info);
			attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
			if (!display_mode) {
				g_main_hb.op_indicator.y  = 0;
				g_main_hb.op_indicator.x1 = info_col;
				g_main_hb.op_indicator.x2 = info_col + utf8_display_width(call_part) - 1;
			}
		}
		attron(COLOR_PAIR(CP_TOPBAR));
		mvprintw(0, time_col, "%s", time_str);
		attroff(COLOR_PAIR(CP_TOPBAR));
	}
}

void draw_top_bar(const StationSettings *st)
{
	draw_top_bar_ex(st, 0, 0);
}

/**
 * @brief Ritar den lilla statistikrutan ovanför QSO-inmatningen (2 rader data i ram).
 * Visar QSO, Stationer, DXCC, Lokatorer, Bandland och Rate (senaste 60 min).
 * Sätter etiketten på första raden och siffran på den andra.
 * @param top_y Översta raden för rutan.
 * @param left_x Vänster startkolumn.
 * @param width Rutans bredd.
 * @param log_list Pekare till logglistan.
 */
static void draw_stats_box(int top_y, int left_x, int width, const QSOList *log_list)
{
	draw_box_with_title(top_y, left_x, 4, width, i18n(MSG_STATS_BOX_TITLE), 0);

	LogStats stats;
	compute_log_stats(log_list, &stats);

	const char *labels[] = {
		"QSO",
		(width >= 75) ? i18n(MSG_STATS_STATIONS) : i18n(MSG_STATS_STATIONS_SHORT),
		"DXCC",
		(width >= 75) ? i18n(MSG_STATS_GRIDS) : i18n(MSG_STATS_GRIDS_SHORT),
		i18n(MSG_STATS_BANDLAND),
		"Rate"
	};

	int vals[] = {
		stats.total_qsos,
		stats.unique_stations,
		stats.unique_dxcc,
		stats.unique_grids,
		stats.unique_bandland,
		stats.rate_last_hour
	};

	int inner_w = width - 2;
	if (inner_w < 12) return;

	int r_lbl = top_y + 1;
	int r_val = top_y + 2;

	for (int i = 0; i < 6; ++i) {
		int cx = left_x + 1 + (inner_w * (2 * i + 1)) / 12;

		/* Etikett på rad 1 */
		int llen = utf8_display_width(labels[i]);
		int lx = cx - llen / 2;
		if (lx < left_x + 1) lx = left_x + 1;
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(r_lbl, lx, "%s", labels[i]);
		attroff(COLOR_PAIR(CP_LABEL));

		/* Siffra på rad 2 */
		char buf[32];
		snprintf(buf, sizeof(buf), "%d", vals[i]);
		int vlen = (int)strlen(buf);
		int vx = cx - vlen / 2;
		if (vx < left_x + 1) vx = left_x + 1;
		attron(COLOR_PAIR(CP_FIELD_INACTIVE) | A_BOLD);
		mvprintw(r_val, vx, "%s", buf);
		attroff(COLOR_PAIR(CP_FIELD_INACTIVE) | A_BOLD);
	}
}

/* S-meter och TX-mätare ligger i tui_meter.c. */

/* Keybar (layout, byggare, ritning och tui_reserved_main_keybar_rows) ligger i tui_keybar.c. */

/**
 * @brief Beräknar tillgängligt antal synliga rader för logglistan.
 * Om fönstret har minst 30 rader och statistikrutan är aktiverad visas statistikrutan (4 rader).
 * Om fönstret har minst 26 rader visas rymdvädersrutan (5 rader).
 * Vid färre än 26 rader döljs rymdvädersrutan så att loggraderna får mer höjd.
 * @param st Stationsinställningar (eller NULL för standard).
 * @return Antal synliga rader i loggen.
 */
int get_avail_log_rows(const StationSettings *st, int is_contest)
{
	int show_stats = (st == NULL || st->show_stats);
	int stats_reserved;
	int smeter_rows;
	int sw_reserved;
	if (is_contest) {
		stats_reserved = (LINES >= 24) ? 4 : 0;
		smeter_rows    = tui_smeter_extra_rows(st, 1);
		int show_sw    = (st == NULL || st->show_space_weather);
		sw_reserved    = (show_sw && LINES >= 26) ? 5 : 0;
	} else {
		stats_reserved = (show_stats && LINES >= 30) ? 4 : 0;
		smeter_rows    = tui_smeter_extra_rows(st, 0);
		int show_sw    = (st == NULL || st->show_space_weather);
		sw_reserved    = (show_sw && LINES >= 26) ? 5 : 0;
	}
	int top_reserved = 1 + stats_reserved + 6 + smeter_rows;
	int bot_reserved = tui_reserved_main_keybar_rows(st, is_contest);
	int log_h = LINES - top_reserved - bot_reserved - sw_reserved;
	int avail = log_h - 3;
	return (avail > 0) ? avail : 1;
}

/* Display Mode-highlight, get_avail_log_rows_display och peer-inset ligger i tui_display.c. */

/* Fältritning, bandväljare, sökfält och formulärhjälpare ligger i tui_form.c. */

/**
 * @brief Hjälpfunktion som mappar SwTone till motsvarande curses-färgpar.
 */
static int sw_tone_to_color_pair(SwTone tone)
{
	switch (tone) {
	case SW_TONE_OK:     return CP_SW_OK;
	case SW_TONE_WARN:   return CP_SW_WARN;
	case SW_TONE_BAD:    return CP_SW_BAD;
	case SW_TONE_SEVERE: return CP_SW_SEVERE;
	default:             return CP_SW_NORMAL;
	}
}

/**
 * @brief Hjälpfunktion för att rita ett rymdvädersfält högerjusterat mot ett kolon.
 */
static void print_sw_field(int row, int colon_col, int max_val_w,
			   const char *label, const char *val, int color_pair)
{
	if (max_val_w < 1) return;
	attron(COLOR_PAIR(CP_LABEL));
	int llen = utf8_display_width(label);
	mvprintw(row, colon_col - llen, "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL));

	char clip[64];
	utf8_pad_or_clip(clip, sizeof(clip), (val && val[0] != '\0') ? val : "-", max_val_w, 0);
	trim_str(clip);
	attron(COLOR_PAIR(color_pair));
	mvprintw(row, colon_col + 2, "%s", clip);
	attroff(COLOR_PAIR(color_pair));
}

/**
 * @brief Returnerar den största visningsbredden av tre etiketter.
 */
static int sw_widest_label(const char *a, const char *b, const char *c)
{
	int wa = utf8_display_width(a);
	int wb = utf8_display_width(b);
	int wc = utf8_display_width(c);
	int w = wa;

	if (wb > w)
		w = wb;
	if (wc > w)
		w = wc;
	return w;
}

/**
 * @brief Beräknar kolonpositioner och värdebredder för rymdvädersrutan.
 * @param left_x Rutans vänsterkant.
 * @param width Rutans bredd.
 * @param colon Ut: kolonkolumn för upp till fyra fält.
 * @param max_val Ut: största värdebredd för respektive fält.
 */
void tui_sw_column_layout(int left_x, int width, int colon[4], int max_val[4])
{
	int lab[4];
	int val[4];
	int pref[4] = { 11, 8, 8, 8 };
	int minv[4] = { 11, 5, 5, 5 };
	int n;
	int i;
	int inner_left;
	int inner_right;
	int inner_w;
	int gap_space;
	int start;
	int guard;

	if (colon == NULL || max_val == NULL)
		return;

	for (i = 0; i < 4; i++) {
		colon[i] = left_x;
		max_val[i] = 0;
		val[i] = pref[i];
	}

	lab[0] = sw_widest_label("K/Kp", i18n(MSG_SW_FLARE), i18n(MSG_SW_SUN));
	lab[1] = sw_widest_label("MUF", i18n(MSG_SW_WIND), i18n(MSG_SW_ELEV));
	lab[2] = sw_widest_label("LUF", i18n(MSG_SW_AURORA), i18n(MSG_SW_SUNRISE));
	lab[3] = sw_widest_label("CME", "DX/NVIS", i18n(MSG_SW_SUNSET));
	n = (width >= 74) ? 4 : 3;

	if (width < 8)
		return;

	inner_left = left_x + 1;
	inner_right = left_x + width - 2;
	inner_w = inner_right - inner_left + 1;

	/* Krymp värdefälten när etiketterna och minsta mellanrum inte får plats.
	 * Första kolumnen behåller plats för tillstånd och tid kvar så länge det går. */
	for (guard = 0; guard < 300; guard++) {
		int sum = n - 1;
		int best = -1;

		for (i = 0; i < n; i++)
			sum += lab[i] + 2 + val[i];
		if (sum <= inner_w)
			break;

		for (i = 0; i < n; i++) {
			int surplus = val[i] - minv[i];

			if (surplus <= 0)
				continue;
			if (best < 0 || surplus > val[best] - minv[best] ||
			    (surplus == val[best] - minv[best] && i > best))
				best = i;
		}
		if (best < 0) {
			for (i = n - 1; i >= 0; i--) {
				if (val[i] > 2) {
					best = i;
					break;
				}
			}
		}
		if (best < 0)
			break;
		val[best]--;
	}

	gap_space = inner_w;
	for (i = 0; i < n; i++)
		gap_space -= lab[i] + 2 + val[i];
	if (gap_space < 0)
		gap_space = 0;

	start = inner_left;
	for (i = 0; i < n; i++) {
		int gap = 0;

		colon[i] = start + lab[i];
		max_val[i] = val[i];
		if (colon[i] < inner_left)
			colon[i] = inner_left;
		if (colon[i] + 1 + max_val[i] > inner_right)
			max_val[i] = inner_right - (colon[i] + 1);
		if (max_val[i] < 1)
			max_val[i] = 1;

		if (i + 1 < n && n > 1) {
			int base = gap_space / (n - 1);
			int rem = gap_space % (n - 1);

			gap = base + (i < rem ? 1 : 0);
		}
		start = colon[i] + 2 + val[i] + gap;
	}
}

/**
 * @brief Ritar den inramade rymdvädersrutan under loggraderna med data från https://hf.avitec.se.
 * Fälten är alignade på kolon så att etiketterna linjerar lodrätt mellan rad 1 och rad 2.
 * Kolumnerna fördelas över rutans bredd: första kolumnen till vänster, sista till höger.
 * Visar K-index (K/Kp), MUF, LUF, CME på rad 1, Solfackla, Solvind, Norrsken på rad 2
 * samt lokal sol- och grålinjeinfo på rad 3, uppdaterad varje UTC-minut.
 * Tiden då rymdvädret senast hämtades visas högerställt i rutans titelrad.
 * @param top_y Översta raden för rutan.
 * @param left_x Vänster startkolumn.
 * @param width Rutans bredd.
 * @param locator Operatörens lokator, eller NULL.
 */
void draw_space_weather_box(int top_y, int left_x, int width, const char *locator)
{
	const char *sw_title = i18n(MSG_SW_BOX_TITLE);
	draw_box_with_title(top_y, left_x, 5, width, sw_title, 0);

	SpaceWeatherData sw;
	space_weather_get_data(&sw);

	/* Tidsstämpel för senaste uppdatering högerställt i rutans titelrad */
	if (sw.updated_time[0] != '\0') {
		char time_str[64];
		snprintf(time_str, sizeof(time_str), i18n(MSG_SW_UPDATED_FMT), sw.updated_time);
		int tlen = utf8_display_width(time_str);
		int tx = left_x + (width - 1) - tlen;
		if (tx > left_x + utf8_display_width(sw_title) + 5) {
			attron(COLOR_PAIR(CP_TITLE));
			mvprintw(top_y, tx, "%s", time_str);
			attroff(COLOR_PAIR(CP_TITLE));
		}
	}

	/* Kolumnerna följer rutans bredd. Första värdet rymmer t.ex. "GL150 10h00". */
	int show_col3 = (width >= 74);
	int colon[4];
	int max_val[4];
	int colon0;
	int colon1;
	int colon2;
	int colon3;
	int max0;
	int max1;
	int max2;
	int max3;

	tui_sw_column_layout(left_x, width, colon, max_val);
	colon0 = colon[0];
	colon1 = colon[1];
	colon2 = colon[2];
	colon3 = colon[3];
	max0 = max_val[0];
	max1 = max_val[1];
	max2 = max_val[2];
	max3 = max_val[3];

	int r1 = top_y + 1;
	int r2 = top_y + 2;

	/* RAD 1: K-index ("K/Kp"), MUF, LUF, CME */
	print_sw_field(r1, colon0, max0, "K/Kp", sw.k_kiruna, sw_tone_to_color_pair(sw.k_tone));
	print_sw_field(r1, colon1, max1, "MUF", sw.muf, sw_tone_to_color_pair(sw.muf_tone));
	print_sw_field(r1, colon2, max2, "LUF", sw.luf, sw_tone_to_color_pair(sw.luf_tone));
	if (show_col3 && max3 >= 2) {
		print_sw_field(r1, colon3, max3, "CME", sw.cme, sw_tone_to_color_pair(sw.cme_tone));
	}

	/* RAD 2: Solfackla, Solvind, Norrsken, DX/NVIS */
	print_sw_field(r2, colon0, max0, i18n(MSG_SW_FLARE), sw.solfackla, sw_tone_to_color_pair(sw.solfackla_tone));
	print_sw_field(r2, colon1, max1, i18n(MSG_SW_WIND), sw.solvind, sw_tone_to_color_pair(sw.solvind_tone));
	print_sw_field(r2, colon2, max2, i18n(MSG_SW_AURORA), sw.norrsken, sw_tone_to_color_pair(sw.norrsken_tone));
	if (show_col3 && max3 >= 2) {
		print_sw_field(r2, colon3, max3, "DX/NVIS", sw.dx_nvis, sw_tone_to_color_pair(sw.dx_nvis_tone));
	}

	/* RAD 3: lokal grålinje från operatörens lokator, uppdaterad varje UTC-minut */
	{
		GreylineInfo gl;
		char state_buf[24];
		char elev_buf[16];
		char remain_buf[12];
		const char *state_lbl = "-";
		int state_pair = CP_LABEL;
		int r3 = top_y + 3;

		memset(&gl, 0, sizeof(gl));
		if (locator && greyline_get(locator, time(NULL), &gl) && gl.valid) {
			if (gl.state == GREYLINE_DAY)
				state_lbl = i18n(MSG_SW_DAY);
			else if (gl.state == GREYLINE_NIGHT)
				state_lbl = i18n(MSG_SW_NIGHT);
			else if (gl.state == GREYLINE_GL150)
				state_lbl = "GL150";
			else if (gl.state == GREYLINE_GL300)
				state_lbl = "GL300";

			if (gl.state == GREYLINE_GL150)
				state_pair = CP_SW_WARN;
			else if (gl.state == GREYLINE_GL300)
				state_pair = CP_SW_OK;

			if (gl.remain_min < 0)
				copy_str(remain_buf, sizeof(remain_buf), "-");
			else if (gl.remain_min > 59)
				snprintf(remain_buf, sizeof(remain_buf), "%dh%02d",
					 gl.remain_min / 60, gl.remain_min % 60);
			else
				snprintf(remain_buf, sizeof(remain_buf), "%dm", gl.remain_min);

			snprintf(state_buf, sizeof(state_buf), "%s %s", state_lbl, remain_buf);
			snprintf(elev_buf, sizeof(elev_buf), "%.0f°", gl.elevation_deg);
		} else {
			copy_str(state_buf, sizeof(state_buf), "-");
			copy_str(elev_buf, sizeof(elev_buf), "-");
			gl.sunrise_utc[0] = '-';
			gl.sunrise_utc[1] = '\0';
			gl.sunset_utc[0] = '-';
			gl.sunset_utc[1] = '\0';
		}

		print_sw_field(r3, colon0, max0, i18n(MSG_SW_SUN), state_buf, state_pair);
		print_sw_field(r3, colon1, max1, i18n(MSG_SW_ELEV), elev_buf, CP_SW_NORMAL);
		print_sw_field(r3, colon2, max2, i18n(MSG_SW_SUNRISE), gl.sunrise_utc, CP_SW_NORMAL);
		if (show_col3 && max3 >= 2) {
			print_sw_field(r3, colon3, max3, i18n(MSG_SW_SUNSET), gl.sunset_utc, CP_SW_NORMAL);
		}
	}
}

/**
 * @brief Blandar ett 32-bitars FNV-1a-värde med en sträng.
 */
static unsigned int tui_fnv1a_mix_str(unsigned int h, const char *s)
{
	if (s == NULL)
		return h;
	for (; *s != '\0'; ++s) {
		h ^= (unsigned char)*s;
		h *= 16777619u;
	}
	h ^= 0xffu;
	h *= 16777619u;
	return h;
}

/**
 * @brief Fingeravtryck av logginnehåll som påverkar lokalspotens grå/drop-läge.
 */
static unsigned int tui_log_spot_fingerprint(const QSOList *log_list)
{
	unsigned int h = 2166136261u;
	size_t i;

	if (log_list == NULL)
		return 0;
	h ^= (unsigned int)log_list->count;
	h *= 16777619u;
	if (log_list->items == NULL)
		return h;
	for (i = 0; i < log_list->count; ++i) {
		const QSO *q = &log_list->items[i];

		h ^= (unsigned int)q->id;
		h *= 16777619u;
		h = tui_fnv1a_mix_str(h, q->call);
		h = tui_fnv1a_mix_str(h, q->band);
		h = tui_fnv1a_mix_str(h, q->date);
		h = tui_fnv1a_mix_str(h, q->time_utc);
		h = tui_fnv1a_mix_str(h, q->mode);
	}
	return h;
}

/**
 * @brief Plockar en Maidenhead-lokator ur en spotkommentar om en giltig ruta finns.
 * @return 1 om en lokator hittades, annars 0.
 */
static int tui_extract_grid_from_text(const char *text, char *out, size_t out_sz)
{
	size_t i;
	size_t len;

	if (out != NULL && out_sz > 0)
		out[0] = '\0';
	if (text == NULL || out == NULL || out_sz < 5)
		return 0;

	len = strlen(text);
	for (i = 0; i < len; ++i) {
		char cand[9];
		int n;
		int left_ok;
		int right_ok;

		left_ok = (i == 0) || !isalnum((unsigned char)text[i - 1]);
		if (!left_ok)
			continue;

		for (n = 6; n >= 4; n -= 2) {
			if (i + (size_t)n > len)
				continue;
			right_ok = (text[i + (size_t)n] == '\0') ||
				   !isalnum((unsigned char)text[i + (size_t)n]);
			if (!right_ok)
				continue;
			memcpy(cand, text + i, (size_t)n);
			cand[n] = '\0';
			if (is_valid_locator(cand) >= 4) {
				copy_str(out, out_sz, cand);
				return 1;
			}
		}
	}
	return 0;
}

/**
 * @brief Ritar vänster spotpanel (DX-kluster eller lokal spotting) som en vertikal ruta.
 * @param top_y Översta raden för rutan (1).
 * @param left_x Vänster startkolumn (0).
 * @param h Rutans höjd (LINES - 2).
 * @param w Rutans bredd (14 tecken, innerbredd 12 tecken).
 * @param current_band Loggens aktuellt valda band.
 * @param band_filter_active 1 om endast spots på inställt band ska visas, 0 för alla band.
 */
static void draw_cluster_box_impl(int top_y, int left_x, int h, int w,
				  const char *current_band, int band_filter_active,
				  const QSOList *log_list, int is_focused,
				  int selected_pos, int *scroll_offset,
				  const ContestState *contest, int local_mode)
{
	if (h < 4 || w < 10) return;

	char cluster_title[32];
	if (band_filter_active) {
		char clean_b[16];
		copy_str(clean_b, sizeof(clean_b), current_band ? current_band : "");
		trim_str(clean_b);
		if (local_mode) {
			snprintf(cluster_title, sizeof(cluster_title), "SPOT: %s", clean_b[0] ? clean_b : "Band");
		} else {
			snprintf(cluster_title, sizeof(cluster_title), "DX: %s", clean_b[0] ? clean_b : "Band");
		}
	} else if (local_mode) {
		copy_str(cluster_title, sizeof(cluster_title), i18n(MSG_LOCAL_TITLE_ALL));
	} else {
		copy_str(cluster_title, sizeof(cluster_title), i18n(MSG_CLUSTER_TITLE_ALL));
	}

	draw_box_with_title(top_y, left_x, h, w, cluster_title, is_focused);

	int avail_rows = h - 2;
	int spots_per_page = avail_rows / 2;
	if (spots_per_page < 1) spots_per_page = 1;

	static DxSpot s_cached_spots[MAX_CLUSTER_SPOTS];
	static int s_cached_spot_count = 0;
	static unsigned int s_cached_gen = 0;
	static char s_cached_band[16] = "";
	static int s_cached_filter_active = -1;
	static int s_cached_local = -1;
	static int s_cached_contest = -1;
	static unsigned int s_cached_log_fp = 0;
	int contest_mode = (contest != NULL && contest->enabled) ? 1 : 0;

	unsigned int cur_gen = local_mode ? local_spot_get_generation() : dxcluster_get_generation();
	const char *want_band = (band_filter_active && current_band) ? current_band : "";
	unsigned int log_fp = tui_log_spot_fingerprint(log_list);
	if (cur_gen != s_cached_gen || s_cached_filter_active != band_filter_active ||
	    s_cached_local != local_mode || s_cached_contest != contest_mode ||
	    (local_mode && s_cached_log_fp != log_fp) ||
	    strcmp(s_cached_band, want_band) != 0) {
		if (local_mode) {
			local_spot_get_spots(s_cached_spots, MAX_LOCAL_SPOTS,
					     band_filter_active ? current_band : NULL,
					     log_list, contest_mode, &s_cached_spot_count);
		} else {
			dxcluster_get_spots(s_cached_spots, MAX_CLUSTER_SPOTS,
					    band_filter_active ? current_band : NULL, &s_cached_spot_count);
		}
		s_cached_gen = local_mode ? local_spot_get_generation() : dxcluster_get_generation();
		s_cached_filter_active = band_filter_active;
		s_cached_local = local_mode;
		s_cached_contest = contest_mode;
		s_cached_log_fp = log_fp;
		copy_str(s_cached_band, sizeof(s_cached_band), want_band);
	}
	DxSpot *spots = s_cached_spots;
	int spot_count = s_cached_spot_count;

	if (spot_count > 0) {
		if (selected_pos < 0) selected_pos = 0;
		if (selected_pos >= spot_count) selected_pos = spot_count - 1;

		int offset = scroll_offset ? *scroll_offset : 0;
		if (selected_pos < offset) {
			offset = selected_pos;
		} else if (selected_pos >= offset + spots_per_page) {
			offset = selected_pos - spots_per_page + 1;
		}
		if (offset < 0) offset = 0;
		if (scroll_offset) *scroll_offset = offset;
	}

	int cur_r = top_y + 1;
	if (spot_count == 0) {
		int conn = dxcluster_is_connected();
		int lan = dxcluster_lan_is_up();
		int hand = dxcluster_lan_is_handoff();
		const char *st_line = local_mode ? i18n(MSG_LOCAL_IDLE) :
				      conn ? i18n(MSG_CLUSTER_LISTENING) :
				      lan  ? i18n(MSG_CLUSTER_VIA_LAN) :
				      hand ? i18n(MSG_CLUSTER_HANDOFF) :
					     i18n(MSG_CLUSTER_DISCONNECTED);
		char host_line[80];
		if (local_mode) {
			copy_str(host_line, sizeof(host_line), i18n(MSG_CLUSTER_VIA_LAN));
		} else if (conn) {
			char host[64];
			int port = 0;
			dxcluster_get_endpoint(host, sizeof(host), &port);
			snprintf(host_line, sizeof(host_line), "%s:%d", host[0] ? host : "dxc.w3lpl.net", port > 0 ? port : 7373);
		} else if (lan) {
			char host[64];
			int port = 0;
			dxcluster_get_lan_endpoint(host, sizeof(host), &port);
			if (host[0]) snprintf(host_line, sizeof(host_line), "%s:%d", host, port > 0 ? port : 7373);
			else copy_str(host_line, sizeof(host_line), i18n(MSG_CLUSTER_VIA_LAN));
		} else {
			copy_str(host_line, sizeof(host_line), "dxc.w3lpl.net");
		}
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(cur_r++, left_x + 1, "%-12.12s", st_line);
		attroff(COLOR_PAIR(CP_LABEL));

		if (cur_r < top_y + h - 1) {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvprintw(cur_r++, left_x + 1, "%-12.12s", host_line);
			if (cur_r < top_y + h - 1) {
				mvprintw(cur_r++, left_x + 1, "%-12.12s", local_mode ? "^N" : "F1 / ^D");
			}
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", i18n(MSG_CLUSTER_HINT_FOCUS));
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^B Filter");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", i18n(MSG_CLUSTER_HINT_SPOT));
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	} else {
		time_t now = time(NULL);
		int offset = scroll_offset ? *scroll_offset : 0;
		for (int i = offset; i < spot_count && (cur_r + 1) < (top_y + h - 1); ++i) {
			int is_sel = (is_focused && i == selected_pos);
			int in_log;

			if (!local_mode) {
				in_log = is_call_in_log(log_list, spots[i].call);
			} else if (contest && contest->enabled) {
				in_log = 0;
			} else {
				/* DX-lokalspot: grå bara om stationen redan körts på samma band. */
				in_log = is_call_in_log_on_band(log_list, spots[i].call, spots[i].band);
			}
			int is_new = local_mode ? local_spot_is_new(&spots[i], now) :
				     dxcluster_spot_is_new(&spots[i], in_log, now);
			int c_dupe = 0;
			int c_mult = 0;
			if (contest && contest->enabled) {
				char sp_freq[24], sp_band[16] = "";
				format_double_c(sp_freq, sizeof(sp_freq), spots[i].freq_khz / 1000.0, 3);
				resolve_band_from_freq(sp_freq, sp_band, sizeof(sp_band));
				{
					const char *dupe_mode = contest->rule.default_mode;
					char inferred_mode[16] = "";

					if (contest->rule.dupe_rule == CONTEST_DUPE_BAND_MODE) {
						double sp_mhz = spots[i].freq_khz / 1000.0;

						if (rig_cat_infer_spot_rig_mode(sp_mhz, spots[i].comment,
										1, NULL, 0,
										inferred_mode,
										sizeof(inferred_mode))) {
							dupe_mode = inferred_mode;
						} else {
							/* Okänt mode: jämför inte mot default_mode. */
							dupe_mode = "";
						}
					}
					c_dupe = contest_is_dupe(&contest->rule, log_list,
								 spots[i].call, sp_band,
								 dupe_mode, 0);
				}
				if (!c_dupe) {
					char sp_dxcc[64] = "";
					char sp_grid[12] = "";

					lookup_dxcc(spots[i].call, sp_dxcc, sizeof(sp_dxcc));
					tui_extract_grid_from_text(spots[i].comment, sp_grid,
								   sizeof(sp_grid));
					c_mult = contest_is_new_mult(&contest->rule, log_list,
								     spots[i].call, sp_band,
								     sp_dxcc, sp_grid, "", "");
				}
			}

			int call_pair = CP_LOG_ROW;
			int call_attr = A_BOLD;
			int freq_pair = CP_LOG_ROW;
			int freq_attr = 0;

			if (is_sel) {
				/* Markerad rad i klusterrutan: samma markeringsfärg som i QSO-tabellen */
				call_pair = CP_LOG_SELECTED;
				call_attr = A_BOLD;
				freq_pair = CP_LOG_SELECTED;
				freq_attr = 0;
				if ((contest && contest->enabled && c_dupe) ||
				    (in_log && (!is_new || local_mode))) {
					call_attr |= A_DIM;
					freq_attr |= A_DIM;
				}
			} else if (contest && contest->enabled) {
				if (c_dupe) {
					call_pair = CP_FIELD_INACTIVE;
					call_attr = A_DIM;
					freq_pair = CP_FIELD_INACTIVE;
					freq_attr = A_DIM;
				} else if (c_mult) {
					call_pair = CP_STATUS_OK;
					call_attr = A_BOLD;
					freq_pair = CP_STATUS_OK;
					freq_attr = A_BOLD;
				} else if (is_new) {
					int new_pair = (tui_active_theme() == 0) ? CP_TITLE : CP_SW_WARN;
					call_pair = new_pair;
					call_attr = A_BOLD;
					freq_pair = new_pair;
					freq_attr = A_BOLD;
				} else {
					call_pair = CP_LOG_ROW;
					call_attr = 0;
					freq_pair = CP_LOG_ROW;
					freq_attr = 0;
				}
			} else {
				/* Omarkerad rad: tre tydliga nivåer (ny/respottad <3 min, redan körd, normal >=3 min).
				 * Lokal DX-spot på samma band som redan körts gråas även under highlight-fönstret. */
				if (local_mode && in_log) {
					call_pair = CP_FIELD_INACTIVE;
					call_attr = A_DIM;
					freq_pair = CP_FIELD_INACTIVE;
					freq_attr = A_DIM;
				} else if (is_new) {
					/* Nya eller på nytt spottade stationer (< 3 min): kritvit i UEI-tema, annars ljus highlight */
					int new_pair = (tui_active_theme() == 0) ? CP_TITLE : CP_SW_WARN;
					call_pair = new_pair;
					call_attr = A_BOLD;
					freq_pair = new_pair;
					freq_attr = A_BOLD;
				} else if (in_log) {
					/* Stationer som redan finns i loggen tonas ned (grå/dim) */
					call_pair = CP_FIELD_INACTIVE;
					call_attr = A_DIM;
					freq_pair = CP_FIELD_INACTIVE;
					freq_attr = A_DIM;
				} else {
					/* Stationer äldre än 3 minuter får normal (ej fet) färg */
					call_pair = CP_LOG_ROW;
					call_attr = 0;
					freq_pair = CP_LOG_ROW;
					freq_attr = 0;
				}
			}

			/* Rad 1: Anropssignal */
			if (cur_r >= 0 && cur_r < UI_MAX_HIT_ROWS) {
				g_main_hb.cluster_row_spot[cur_r] = i;
			}
			attron(COLOR_PAIR(call_pair) | call_attr);
			mvprintw(cur_r, left_x + 1, "%-12.12s", spots[i].call);
			attroff(COLOR_PAIR(call_pair) | call_attr);
			cur_r++;

			/* Rad 2: Frekvens i kHz under signalen */
			if (cur_r >= 0 && cur_r < UI_MAX_HIT_ROWS) {
				g_main_hb.cluster_row_spot[cur_r] = i;
			}
			char f_str[32];
			if (spots[i].freq_khz >= 100000.0) {
				snprintf(f_str, sizeof(f_str), "%8.1f kHz", spots[i].freq_khz);
			} else {
				snprintf(f_str, sizeof(f_str), " %7.1f kHz", spots[i].freq_khz);
			}
			attron(COLOR_PAIR(freq_pair) | freq_attr);
			mvprintw(cur_r, left_x + 1, "%-12.12s", f_str);
			attroff(COLOR_PAIR(freq_pair) | freq_attr);
			cur_r++;
		}
	}

	/* Rensa resterande rader i klusterboxen */
	while (cur_r < top_y + h - 1) {
		attron(COLOR_PAIR(CP_MAIN_BG));
		mvhline(cur_r, left_x + 1, ' ', w - 2);
		attroff(COLOR_PAIR(CP_MAIN_BG));
		cur_r++;
	}
}

/* Contest-huvudskärmen ligger i tui_contest.c. */

/**
 * @brief Datumetikett i inmatningsrutan. Långa namn som Päivämäärä kortas.
 */
static const char *tui_input_date_label(void)
{
	const char *full = i18n(MSG_FLD_DATE);

	if (utf8_display_width(full) > 8)
		return i18n(MSG_FLD_DATE_SHORT);
	return full;
}

/**
 * @brief Returnerar den största visningsbredden av två etiketter.
 */
static int form_wider_label(int width, const char *label)
{
	int w = utf8_display_width(label);

	if (w > width)
		return w;
	return width;
}

/**
 * @brief Beräknar kolonlägen för inmatningsrutan så att etiketterna ryms innanför ramen.
 * Första kolumnen flyttas höger när anrop, frekvens eller datum är längre än standardläget.
 * Senare kolumner flyttas så att lokator, kommentar och namn inte krockar med föregående fält.
 * @param main_x Inmatningsrutans vänsterkant.
 * @param main_w Inmatningsrutans bredd.
 * @param colon Ut: kolonkolumn för de fyra fältkolumnerna.
 * @param dxcc_w Ut: synlig bredd för DXCC-värdet.
 */
void tui_input_form_columns(int main_x, int main_w, int colon[4], int *dxcc_w)
{
	const char *lbl_freq;
	const char *lbl_note;
	int lab1;
	int lab2;
	int lab3;
	int lab4;
	int base_c1;
	int hist2;
	int hist3;
	int hist4;
	int end1;
	int end2;
	int need;
	int room;
	int want;
	int right;
	int shift;

	if (colon == NULL)
		return;

	lbl_freq = (main_w >= 74) ? i18n(MSG_FLD_FREQ) : i18n(MSG_FLD_FREQ_SHORT);
	lbl_note = (main_w >= 88) ? i18n(MSG_FLD_NOTE) : i18n(MSG_FLD_NOTE_SHORT);

	lab1 = utf8_display_width(i18n(MSG_FLD_CALL));
	lab1 = form_wider_label(lab1, "DXCC");
	lab1 = form_wider_label(lab1, lbl_freq);
	lab1 = form_wider_label(lab1, tui_input_date_label());

	colon[0] = main_x + 1 + lab1;
	if (colon[0] < main_x + 9)
		colon[0] = main_x + 9;

	base_c1 = main_x + 9;
	if (utf8_display_width(lbl_freq) >= 9)
		base_c1++;
	shift = colon[0] - base_c1;
	if (shift < 0)
		shift = 0;

	hist2 = main_x + ((main_w >= 95) ? 33 : (main_w >= 85 ? 31 : (main_w >= 74 ? 29 : 27))) + shift;
	hist3 = main_x + ((main_w >= 95) ? 51 : (main_w >= 85 ? 49 : (main_w >= 74 ? 45 : 41))) + shift;
	hist4 = main_x + ((main_w >= 95) ? 65 : (main_w >= 85 ? 63 : (main_w >= 74 ? 59 : 53))) + shift;

	lab2 = utf8_display_width(i18n(MSG_FLD_LOCATOR));
	lab2 = form_wider_label(lab2, "RST T");
	lab2 = form_wider_label(lab2, "Band");
	lab2 = form_wider_label(lab2, "UTC");

	end1 = colon[0] + 1 + 10;
	need = end1 + 1 + lab2;
	colon[1] = hist2;
	if (colon[1] < need)
		colon[1] = need;
	shift = colon[1] - hist2;
	hist3 += shift;
	hist4 += shift;

	want = (main_w >= 95) ? 14 : (main_w >= 85 ? 12 : (main_w >= 74 ? 10 : 8));
	room = (colon[1] - utf8_display_width(i18n(MSG_FLD_LOCATOR))) - (colon[0] + 2) - 1;
	if (room < 1)
		room = 1;
	if (want > room) {
		int extra = want - room;
		int right_lim = main_x + main_w - 2;
		int max_c2 = right_lim - 24;

		if (colon[1] + extra > max_c2)
			extra = max_c2 - colon[1];
		if (extra > 0) {
			colon[1] += extra;
			hist3 += extra;
			hist4 += extra;
			room += extra;
		}
	}
	if (want > room)
		want = room;
	if (dxcc_w != NULL)
		*dxcc_w = want;

	lab3 = utf8_display_width(lbl_note);
	lab3 = form_wider_label(lab3, "RST R");
	lab3 = form_wider_label(lab3, "Mode");
	lab3 = form_wider_label(lab3, "QRB");

	end2 = colon[1] + 1 + 8;
	need = end2 + 1 + lab3;
	colon[2] = hist3;
	if (colon[2] < need)
		colon[2] = need;
	shift = colon[2] - hist3;
	hist4 += shift;

	lab4 = utf8_display_width(i18n(MSG_FLD_NAME));
	lab4 = form_wider_label(lab4, "QTH");
	lab4 = form_wider_label(lab4, "QUJ");
	need = colon[2] + 1 + 6 + 1 + lab4;
	colon[3] = hist4;
	if (colon[3] < need)
		colon[3] = need;

	right = main_x + main_w - 2;
	if (colon[3] + 2 > right)
		colon[3] = right - 2;
	if (colon[3] < colon[2] + 4)
		colon[3] = colon[2] + 4;
}

/**
 * @brief Ritar hela programmets huvudfönster inklusive inmatningssektion, loggtabell,
 * rymdvädersruta (vid LINES >= 26), statusrad och F-tangentrad.
 */
void draw_main_screen(const MainScreenView *view, int *cur_y, int *cur_x)
{
	if (!view || !view->qso) return;

	const StationSettings *st = view->st;
	const QSO *qso = view->qso;
	FocusMode focus_mode = view->focus_mode;
	int active_field = view->active_field;
	int band_selecting = view->band_selecting;
	int field_cursor_pos = view->field_cursor_pos;
	int time_frozen = view->time_frozen;
	int editing_index = view->editing_index;
	QSOList *log_list = view->log_list;
	int selected_log_pos = view->selected_log_pos;
	int *log_scroll_offset = view->log_scroll_offset;
	const char *search_filter = view->search_filter;
	const char *status_msg = view->status_msg;
	const char *qrb_str = view->qrb_str;
	const char *quj_str = view->quj_str;
	int selected_cluster_pos = view->selected_cluster_pos;
	int *cluster_scroll_offset = view->cluster_scroll_offset;

	erase();
	reset_main_hitboxes();

	if (COLS < MIN_COLS || LINES < MIN_LINES) {
		mvprintw(LINES / 2, 2, i18n(MSG_TERM_TOO_SMALL),
			 COLS, LINES, MIN_COLS, MIN_LINES);
		refresh();
		return;
	}

	UiKeyBarContext kb_ctx;
	tui_populate_main_keybar_context(&kb_ctx, view);
	int keybar_rows = tui_keybar_rows(&kb_ctx, COLS);

	draw_top_bar_ex(st, view->display_mode, view->ring_mode);

	/* DX-KLUSTER PÅ VÄNSTER SIDA (döljs helt i Display Mode; annars om aktiverat och COLS >= 74) */
	int cluster_visible = tui_side_panel_visible(st, view->display_mode);
	int local_mode = tui_local_spot_on(st);
	int cluster_w = cluster_visible ? 14 : 0;
	int main_x = cluster_w;
	int main_w = COLS - main_x;

	if (cluster_visible) {
		int cluster_h = LINES - 1 - keybar_rows;
		g_main_hb.cluster_visible = 1;
		g_main_hb.cluster_box.y1 = 1;
		g_main_hb.cluster_box.y2 = 1 + cluster_h - 1;
		g_main_hb.cluster_box.x1 = 0;
		g_main_hb.cluster_box.x2 = cluster_w - 1;
		g_main_hb.cluster_title.y = 1;
		g_main_hb.cluster_title.x1 = 0;
		g_main_hb.cluster_title.x2 = cluster_w - 1;
		draw_cluster_box_impl(1, 0, cluster_h, cluster_w, qso->band, st->cluster_band_filter,
				      log_list, (focus_mode == FOCUS_CLUSTER),
				      selected_cluster_pos, cluster_scroll_offset, view->contest,
				      local_mode);
	}

	/* Om Contest Mode är aktivt på databasen: rita Contest-vyn */
	if (view->contest && view->contest->enabled) {
		draw_contest_main_screen(view, main_x, main_w, cur_y, cur_x);
		return;
	}

	/* RITA STATISTIKRUTAN OVANFÖR INMATNINGSRUTAN (i Display Mode alltid från LINES >= 24) */
	int stat_h = view->display_mode
		     ? ((LINES >= 24) ? 4 : 0)
		     : ((st != NULL && st->show_stats && LINES >= 30) ? 4 : 0);
	if (stat_h > 0) {
		draw_stats_box(1, main_x, main_w, log_list);
	}

	/* RITA INMATNINGSSEKTIONEN (döljs helt i Display Mode) */
	int input_top = 1 + stat_h;
	int smeter_rows = view->display_mode ? 0 : tui_smeter_extra_rows(st, 0);
	int input_h = view->display_mode ? 0 : (6 + smeter_rows);
	if (!view->display_mode) {
	const char *input_title = i18n(MSG_INPUT_BOX_TITLE);
	draw_box_with_title(input_top, main_x, input_h, main_w, input_title, (focus_mode == FOCUS_INPUT));

	int badge_w = 13;
	if (editing_index >= 0) {
		char edit_tag[48];
		snprintf(edit_tag, sizeof(edit_tag), i18n(MSG_BADGE_EDIT_QSO),
			 tui_qso_row_number(log_list, editing_index));
		badge_w = utf8_display_width(edit_tag) + 3;
		attron(COLOR_PAIR(CP_EDIT_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - badge_w, "%s", edit_tag);
		attroff(COLOR_PAIR(CP_EDIT_BADGE) | A_BOLD);
	} else if (time_frozen > 0) {
		const char *frz = i18n(MSG_BADGE_TIME_FROZEN);
		badge_w = utf8_display_width(frz) + 2;
		attron(COLOR_PAIR(CP_FROZEN_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - badge_w, "%s", frz);
		attroff(COLOR_PAIR(CP_FROZEN_BADGE) | A_BOLD);
	} else {
		attron(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - 13, "[LIVE UTC]");
		attroff(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
	}
	g_main_hb.valid = 1;
	g_main_hb.input_box.y1 = input_top;
	g_main_hb.input_box.y2 = input_top + input_h - 1;
	g_main_hb.input_box.x1 = main_x;
	g_main_hb.input_box.x2 = main_x + main_w - 1;
	g_main_hb.clock_badge.y = input_top;
	g_main_hb.clock_badge.x1 = main_x + main_w - badge_w;
	g_main_hb.clock_badge.x2 = main_x + main_w - 2;

	/* Statusmeddelande i fönsterlisten: tre tecken till höger om rutans titel */
	if (status_msg != NULL && status_msg[0] != '\0') {
		int stat_col = main_x + utf8_display_width(input_title) + 6;
		int badge_col = main_x + main_w - badge_w;
		int max_msg = badge_col - stat_col - 2;
		if (max_msg > 0) {
			int is_err = (strstr(status_msg, "Fel:") != NULL ||
				      strstr(status_msg, "Error:") != NULL ||
				      strstr(status_msg, "VARNING") != NULL ||
				      strstr(status_msg, "WARNING") != NULL ||
				      strstr(status_msg, "Blockerat") != NULL ||
				      strstr(status_msg, "blockerat") != NULL ||
				      strstr(status_msg, "Blocked") != NULL ||
				      strstr(status_msg, "blocked") != NULL);
			int color = is_err ? CP_STATUS_WARN : CP_STATUS_OK;
			char msg_clip[256];
			utf8_pad_or_clip(msg_clip, sizeof(msg_clip), status_msg, max_msg, 0);
			trim_str(msg_clip);
			attron(COLOR_PAIR(color) | A_BOLD);
			mvprintw(input_top, stat_col, " %s ", msg_clip);
			attroff(COLOR_PAIR(color) | A_BOLD);
		}
	}

	/* Kolumnpositioner för kolon i inmatningsfält. Etiketterna följer aktivt språk. */
	const char *lbl_freq = (main_w >= 74) ? i18n(MSG_FLD_FREQ) : i18n(MSG_FLD_FREQ_SHORT);
	int colon[4];
	int c1;
	int c2;
	int c3;
	int c4;
	int form_w_dxcc;

	tui_input_form_columns(main_x, main_w, colon, &form_w_dxcc);
	c1 = colon[0];
	c2 = colon[1];
	c3 = colon[2];
	c4 = colon[3];

	int c4_avail = (main_x + main_w - 1) - (c4 + 2);
	int form_w_name = (main_w >= 88) ? 14 : c4_avail;
	if (form_w_name > c4_avail) form_w_name = c4_avail;
	if (form_w_name > 16) form_w_name = 16;
	if (form_w_name < 1) form_w_name = 1;

	int form_w_qth = form_w_name;

	/* Rad 1 (y = 6): Signal, RST T, RST R, Namn */
	draw_field_aligned(input_top + 1, c1, i18n(MSG_FLD_CALL), qso->call,     10,          (focus_mode == FOCUS_INPUT && active_field == FLD_CALL), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 1, c2, "RST T",            qso->rst_sent,  6,          (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 1, c3, "RST R",            qso->rst_rcvd,  6,          (focus_mode == FOCUS_INPUT && active_field == FLD_RSTR), field_cursor_pos, cur_y, cur_x);
	if (form_w_name >= 1) {
		draw_field_aligned(input_top + 1, c4, i18n(MSG_FLD_NAME), qso->name, form_w_name, (focus_mode == FOCUS_INPUT && active_field == FLD_NAME), field_cursor_pos, cur_y, cur_x);
	}

	/* Rad 2 (y = 7): DXCC, Lokator, QRB, QTH */
	int dxcc_focused = (focus_mode == FOCUS_INPUT && active_field == FLD_DXCC);
	const char *dxcc_val = dxcc_focused ? qso->dxcc : dxcc_display_name(qso->dxcc);
	draw_field_aligned(input_top + 2, c1, "DXCC",                dxcc_val,        form_w_dxcc, dxcc_focused, field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 2, c2, i18n(MSG_FLD_LOCATOR), qso->gridsquare, 6,           (focus_mode == FOCUS_INPUT && active_field == FLD_GRID), field_cursor_pos, cur_y, cur_x);

	/* QRB mellan Lokator och QTH på rad 2 */
	int has_qrb = (qrb_str != NULL && qrb_str[0] != '\0' && strcmp(qrb_str, "-") != 0);
	const char *qrb_val = has_qrb ? qrb_str : "-";
	int lbl_qrb_x = c3 - 3; /* "QRB" är 3 tecken */
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(input_top + 2, lbl_qrb_x, "QRB:");
	attroff(COLOR_PAIR(CP_LABEL));
	int qrb_max_w = (c4 - 4) - (c3 + 2);
	if (qrb_max_w > 8) qrb_max_w = 8;
	if (qrb_max_w < 1) qrb_max_w = 1;
	int qrb_color = has_qrb ? CP_STATUS_OK : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(qrb_color) | (has_qrb ? A_BOLD : 0));
	mvprintw(input_top + 2, c3 + 2, "%-*.*s", qrb_max_w, qrb_max_w, qrb_val);
	attroff(COLOR_PAIR(qrb_color) | (has_qrb ? A_BOLD : 0));

	if (form_w_qth >= 1) {
		draw_field_aligned(input_top + 2, c4, "QTH",     qso->qth,        form_w_qth,  (focus_mode == FOCUS_INPUT && active_field == FLD_QTH),  field_cursor_pos, cur_y, cur_x);
	}

	/* Rad 3 (y = 8): Frekvens, Band, Mode, QUJ */
	draw_field_aligned(input_top + 3, c1, lbl_freq, qso->freq, 10, (focus_mode == FOCUS_INPUT && active_field == FLD_FREQ), field_cursor_pos, cur_y, cur_x);
	draw_band_selector_aligned(input_top + 3, c2, qso->band, (focus_mode == FOCUS_INPUT && active_field == FLD_BAND), band_selecting, cur_y, cur_x);
	draw_field_aligned(input_top + 3, c3, "Mode",   qso->mode,  6, (focus_mode == FOCUS_INPUT && active_field == FLD_MODE), field_cursor_pos, cur_y, cur_x);

	/* QUJ till höger om Mode på rad 3 */
	if (c4_avail >= 1) {
		int has_quj = (quj_str != NULL && quj_str[0] != '\0' && strcmp(quj_str, "-") != 0);
		const char *quj_val = has_quj ? quj_str : "-";
		int lbl_quj_x = c4 - 3; /* "QUJ" är 3 tecken */
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(input_top + 3, lbl_quj_x, "QUJ:");
		attroff(COLOR_PAIR(CP_LABEL));
		int quj_w = (c4_avail < 8) ? c4_avail : 8;
		char quj_clip[32];
		utf8_pad_or_clip(quj_clip, sizeof(quj_clip), quj_val, quj_w, 0);
		int quj_color = has_quj ? CP_STATUS_OK : CP_FIELD_INACTIVE;
		attron(COLOR_PAIR(quj_color) | (has_quj ? A_BOLD : 0));
		mvprintw(input_top + 3, c4 + 2, "%s", quj_clip);
		attroff(COLOR_PAIR(quj_color) | (has_quj ? A_BOLD : 0));
	}

	/* Rad 4 (y = 9): Datum, UTC, Notering */
	int comm_right_limit = main_x + main_w - 2;
	int comm_w = comm_right_limit - (c3 + 2) + 1;
	if (comm_w < 5) comm_w = 5;
	const char *lbl_not = (main_w >= 88) ? i18n(MSG_FLD_NOTE) : i18n(MSG_FLD_NOTE_SHORT);
	draw_field_aligned(input_top + 4, c1, tui_input_date_label(), qso->date, 10,     (focus_mode == FOCUS_INPUT && active_field == FLD_DATE), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 4, c2, "UTC",              qso->time_utc,  6,     (focus_mode == FOCUS_INPUT && active_field == FLD_TIME), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 4, c3, lbl_not,            qso->comment,  comm_w, (focus_mode == FOCUS_INPUT && active_field == FLD_COMM), field_cursor_pos, cur_y, cur_x);

	/* Dynamisk S-meter / TX-effektmätare (vänsterställd under fälten) */
	if (smeter_rows > 0) {
		RigSnapshot rsnap;
		rig_cat_get_snapshot(&rsnap);
		draw_smeter_widget(input_top + 5, main_x, main_w, &rsnap);
	}

	/* Registrera klickytor för samtliga 13 inmatningsfält (etikett + fält) */
	g_main_hb.fields[FLD_CALL] = (UiRect1D){ input_top + 1, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_RSTS] = (UiRect1D){ input_top + 1, c2 - 5,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_RSTR] = (UiRect1D){ input_top + 1, c3 - 5,     c3 + 1 + 6 };
	g_main_hb.fields[FLD_NAME] = (UiRect1D){ input_top + 1, c4 - utf8_display_width(i18n(MSG_FLD_NAME)), c4 + 1 + form_w_name };
	g_main_hb.fields[FLD_DXCC] = (UiRect1D){ input_top + 2, main_x + 1, c1 + 1 + form_w_dxcc };
	g_main_hb.fields[FLD_GRID] = (UiRect1D){ input_top + 2, c2 - utf8_display_width(i18n(MSG_FLD_LOCATOR)), c2 + 1 + 6 };
	g_main_hb.fields[FLD_QTH]  = (UiRect1D){ input_top + 2, c4 - 3,     c4 + 1 + form_w_qth };
	g_main_hb.fields[FLD_FREQ] = (UiRect1D){ input_top + 3, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_BAND] = (UiRect1D){ input_top + 3, c2 - 4,     c2 + 10 };
	g_main_hb.fields[FLD_MODE] = (UiRect1D){ input_top + 3, c3 - 4,     c3 + 1 + 6 };
	g_main_hb.fields[FLD_DATE] = (UiRect1D){ input_top + 4, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_TIME] = (UiRect1D){ input_top + 4, c2 - 3,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_COMM] = (UiRect1D){ input_top + 4, c3 - utf8_display_width(lbl_not), comm_right_limit };
	} else {
		g_main_hb.valid = 1;
	}

	/* RITA LOGGRADSKOMPONENTEN */
	int show_notes = (st == NULL || st->show_notes);
	int show_sw = view->display_mode ? 1 : (st == NULL || st->show_space_weather);
	int sw_reserved = (show_sw && LINES >= 26) ? 5 : 0;
	int log_top = input_top + input_h;
	int log_h = LINES - log_top - keybar_rows - sw_reserved;
	if (log_h < 3) log_h = 3;

	char log_title[128];
	const char *db_base = get_path_basename(LOG_FILE);
	if (search_filter != NULL && search_filter[0] != '\0') {
		snprintf(log_title, sizeof(log_title), i18n(MSG_LOG_BOX_TITLE_FLT), db_base, search_filter);
	} else {
		snprintf(log_title, sizeof(log_title), i18n(MSG_LOG_BOX_TITLE), db_base);
	}
	draw_box_with_title(log_top, main_x, log_h, main_w, log_title, (!view->display_mode && focus_mode == FOCUS_LOG));
	g_main_hb.log_box.y1 = log_top;
	g_main_hb.log_box.y2 = log_top + log_h - 1;
	g_main_hb.log_box.x1 = main_x;
	g_main_hb.log_box.x2 = main_x + main_w - 1;

	/* Kolumnrubriker och dynamisk layout */
	LogColumnLayout layout;
	calculate_log_column_layout_fit(COLS, main_w, &layout);

	layout.col_ny   += main_x;
	if (layout.show_qso_num) layout.col_num += main_x;
	layout.col_date += main_x;
	layout.col_time += main_x;
	layout.col_call += main_x;
	layout.col_freq += main_x;
	layout.col_band += main_x;
	layout.col_mode += main_x;
	layout.col_rst  += main_x;
	if (layout.w_name > 0) layout.col_name += main_x;
	if (layout.w_qth > 0)  layout.col_qth += main_x;
	if (layout.w_qrb > 0)  layout.col_qrb += main_x;
	if (layout.w_quj > 0)  layout.col_quj += main_x;
	if (layout.w_loc > 0)  layout.col_loc += main_x;
	if (layout.w_dxcc > 0) layout.col_dxcc += main_x;
	if (layout.w_op > 0)   layout.col_op += main_x;

	int rst_draw_w = layout.w_rst;
	int max_rst_w = (main_x + main_w - 2) - layout.col_rst + 1;
	if (rst_draw_w > max_rst_w) rst_draw_w = max_rst_w;
	if (rst_draw_w < 0) rst_draw_w = 0;

	attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	mvhline(log_top + 1, main_x + 1, ' ', main_w - 2);
	mvprintw(log_top + 1, layout.col_ny, "%s", i18n(MSG_LOG_COL_NEW));
	if (layout.show_qso_num) {
		mvprintw(log_top + 1, layout.col_num, "    #");
	}
	mvprintw(log_top + 1, layout.col_date, "YYMMDD");
	mvprintw(log_top + 1, layout.col_time, "HHMM");
	mvprintw(log_top + 1, layout.col_call, "%-10s", i18n(MSG_FLD_CALL));
	mvprintw(log_top + 1, layout.col_freq, "%8s", i18n(MSG_FLD_FREQ_SHORT));
	mvprintw(log_top + 1, layout.col_band, "%6s", "Band");
	mvprintw(log_top + 1, layout.col_mode, "Mode");
	if (rst_draw_w > 0) {
		mvprintw(log_top + 1, layout.col_rst, "%-*.*s", rst_draw_w, rst_draw_w, "RST");
	}

	char h_buf[64];
	if (layout.w_name > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), i18n(MSG_FLD_NAME), layout.w_name, 0);
		mvprintw(log_top + 1, layout.col_name, "%s", h_buf);
	}
	if (layout.w_qth > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "QTH", layout.w_qth, 0);
		mvprintw(log_top + 1, layout.col_qth, "%s", h_buf);
	}
	if (layout.w_qrb > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "QRB", layout.w_qrb, 1);
		mvprintw(log_top + 1, layout.col_qrb, "%s", h_buf);
	}
	if (layout.w_quj > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "QUJ", layout.w_quj, 1);
		mvprintw(log_top + 1, layout.col_quj, "%s", h_buf);
	}
	if (layout.w_loc > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), i18n(MSG_FLD_LOCATOR), layout.w_loc, 0);
		mvprintw(log_top + 1, layout.col_loc, "%s", h_buf);
	}
	if (layout.w_dxcc > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "DXCC", layout.w_dxcc, 0);
		mvprintw(log_top + 1, layout.col_dxcc, "%s", h_buf);
	}
	if (layout.w_op > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "OP", layout.w_op, 0);
		mvprintw(log_top + 1, layout.col_op, "%s", h_buf);
	}

	attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);

	/* Bygg lista av filtrerade index */
	int max_entries = (int)log_list->count > 0 ? (int)log_list->count : 1;
	int *filtered_indices = malloc((size_t)max_entries * sizeof(int));
	int filtered_count = filtered_indices ? build_filtered_indices(log_list, search_filter, filtered_indices, max_entries) : 0;

	int log_avail_rows = log_h - 3;
	if (log_avail_rows < 1) log_avail_rows = 1;

	if (filtered_count <= 0) {
		*log_scroll_offset = 0;
		selected_log_pos = 0;
	} else {
		if (selected_log_pos < 0) selected_log_pos = 0;
		if (selected_log_pos >= filtered_count) selected_log_pos = filtered_count - 1;
		if (*log_scroll_offset < 0) *log_scroll_offset = 0;
		if (*log_scroll_offset >= filtered_count) *log_scroll_offset = filtered_count - 1;

		if (focus_mode == FOCUS_LOG) {
			if (selected_log_pos < *log_scroll_offset) {
				*log_scroll_offset = selected_log_pos;
			}
			/* Kontrollera att selected_log_pos ryms på skärmen från log_scroll_offset */
			while (*log_scroll_offset < selected_log_pos) {
				int lines = 0;
				for (int idx = *log_scroll_offset; idx <= selected_log_pos; ++idx) {
					lines++;
					int orig = filtered_indices[idx];
					if (show_notes && log_list->items[orig].comment[0] != '\0') {
						lines++;
					}
				}
				if (lines <= log_avail_rows) {
					break;
				}
				(*log_scroll_offset)++;
			}
		}
	}

	int64_t hl_now_ms = view->display_mode ? tui_now_ms() : 0;
	int cur_screen_row = 0;
	int f_idx = *log_scroll_offset;

	while (cur_screen_row < log_avail_rows && f_idx < filtered_count) {
		int row_y = log_top + 2 + cur_screen_row;
		if (row_y >= 0 && row_y < UI_MAX_HIT_ROWS) {
			g_main_hb.log_row_pos[row_y] = f_idx;
		}
		int actual_idx = filtered_indices[f_idx];
		const QSO *item = &log_list->items[actual_idx];

		int is_selected   = (!view->display_mode && focus_mode == FOCUS_LOG && f_idx == selected_log_pos);
		int is_marked     = (!view->display_mode && item->marked);
		int is_display_hl = (view->display_mode && display_highlight_is_active(view->display_highlights, item, hl_now_ms));

		int row_color;
		if (is_selected) {
			if (item->color == LOG_COLOR_GREEN)       row_color = CP_LOG_GREEN_SEL;
			else if (item->color == LOG_COLOR_YELLOW) row_color = CP_LOG_YELLOW_SEL;
			else if (item->color == LOG_COLOR_RED)    row_color = CP_LOG_RED_SEL;
			else row_color = CP_LOG_SELECTED;
		} else if (is_display_hl) {
			row_color = CP_LOG_GREEN;
		} else if (is_marked) {
			row_color = CP_LOG_MARKED;
		} else {
			if (item->color == LOG_COLOR_GREEN)       row_color = CP_LOG_GREEN;
			else if (item->color == LOG_COLOR_YELLOW) row_color = CP_LOG_YELLOW;
			else if (item->color == LOG_COLOR_RED)    row_color = CP_LOG_RED;
			else row_color = item->handled ? CP_LOG_ROW : CP_LOG_ROW_NEW;
		}
		int row_attr  = (is_selected || is_marked || is_display_hl || item->color != LOG_COLOR_NORMAL) ? A_BOLD : 0;

		attron(COLOR_PAIR(row_color) | row_attr);
		mvhline(row_y, main_x + 1, ' ', main_w - 2);

		char mark_char = is_display_hl ? '+' : (is_marked ? '*' : (is_selected ? '>' : ' '));
		mvprintw(row_y, main_x + 1, "%c", mark_char);
		if (layout.show_qso_num) {
			mvprintw(row_y, layout.col_num, "%5d", tui_qso_row_number(log_list, actual_idx));
		}

		char d_str[16];
		format_date_yymmdd(item->date, d_str, sizeof(d_str));
		mvprintw(row_y, layout.col_date, "%-6s", d_str);

		char t_str[16];
		format_time_hhmm(item->time_utc, t_str, sizeof(t_str));
		mvprintw(row_y, layout.col_time, "%-4s", t_str);

		mvprintw(row_y, layout.col_call, "%-10.10s", item->call);
		char freq_dsp[16];
		format_freq_display(item->freq, freq_dsp, sizeof(freq_dsp));
		mvprintw(row_y, layout.col_freq, "%s", freq_dsp);

		char band_dsp[16];
		format_band_display(item->band, band_dsp, sizeof(band_dsp));
		mvprintw(row_y, layout.col_band, "%6.6s", band_dsp);

		mvprintw(row_y, layout.col_mode, "%-4.4s", item->mode);

		char rst_str[32];
		char cell_buf[128];
		if (rst_draw_w > 0) {
			format_rst_combined(item->rst_sent, item->rst_rcvd, rst_str, sizeof(rst_str));
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), rst_str, rst_draw_w, 0);
			mvprintw(row_y, layout.col_rst, "%s", cell_buf);
		}
		if (layout.w_name > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->name, layout.w_name, 0);
			mvprintw(row_y, layout.col_name, "%s", cell_buf);
		}
		if (layout.w_qth > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->qth, layout.w_qth, 0);
			mvprintw(row_y, layout.col_qth, "%s", cell_buf);
		}
		if (layout.w_qrb > 0) {
			char qrb_dsp[16];

			if (item->distance[0] == '\0' || strcmp(item->distance, "-") == 0) {
				if (view->display_mode) {
					/* Display Mode är skrivskyddat: räkna QRB utan att spara. */
					QSO tmp_q = *item;
					char qrb_calc[24];

					compute_qrb_quj_str(st, &tmp_q, qrb_calc, sizeof(qrb_calc),
							    NULL, 0);
					if (qrb_calc[0] != '\0' && strcmp(qrb_calc, "-") != 0) {
						snprintf(tmp_q.distance, sizeof(tmp_q.distance),
							 "%ld", atol(qrb_calc));
					}
					format_qrb_display(&tmp_q, qrb_dsp, sizeof(qrb_dsp));
				} else {
					update_qso_qrb(st, (QSO *)item);
					format_qrb_display(item, qrb_dsp, sizeof(qrb_dsp));
				}
			} else {
				format_qrb_display(item, qrb_dsp, sizeof(qrb_dsp));
			}
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), qrb_dsp, layout.w_qrb, 1);
			mvprintw(row_y, layout.col_qrb, "%s", cell_buf);
		}
		if (layout.w_quj > 0) {
			char quj_dsp[16];
			format_quj_display(st, item, quj_dsp, sizeof(quj_dsp));
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), quj_dsp, layout.w_quj, 1);
			mvprintw(row_y, layout.col_quj, "%s", cell_buf);
		}
		if (layout.w_loc > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->gridsquare, layout.w_loc, 0);
			mvprintw(row_y, layout.col_loc, "%s", cell_buf);
		}
		if (layout.w_dxcc > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), dxcc_display_name(item->dxcc), layout.w_dxcc, 0);
			mvprintw(row_y, layout.col_dxcc, "%s", cell_buf);
		}
		if (layout.w_op > 0) {
			const char *op_d = qso_effective_operator(item, st);
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), op_d, layout.w_op, 0);
			mvprintw(row_y, layout.col_op, "%s", cell_buf);
		}

		attroff(COLOR_PAIR(row_color) | row_attr);

		/* Hanterad statusflagga: grön bock (✓) eller rött kryss (✗) */
		int flag_color;
		if (is_display_hl || (item->color == LOG_COLOR_GREEN && !is_marked)) {
			flag_color = item->handled ? CP_FLAG_HANDLED_GRN : CP_FLAG_NEW_GRN;
		} else if (item->color == LOG_COLOR_YELLOW && !is_marked) {
			flag_color = item->handled ? CP_FLAG_HANDLED_YEL : CP_FLAG_NEW_YEL;
		} else if (item->color == LOG_COLOR_RED && !is_marked) {
			flag_color = item->handled ? CP_FLAG_HANDLED_RED : CP_FLAG_NEW_RED;
		} else {
			flag_color = item->handled ?
				(is_selected ? CP_FLAG_HANDLED_SEL : (is_marked ? CP_FLAG_HANDLED_MRK : CP_FLAG_HANDLED)) :
			(is_selected ? CP_FLAG_NEW_SEL : (is_marked ? CP_FLAG_NEW_MRK : CP_FLAG_NEW));
		}

		attron(COLOR_PAIR(flag_color) | A_BOLD);
		mvprintw(row_y, layout.col_ny, item->handled ? " ✓" : " ✗");
		attroff(COLOR_PAIR(flag_color) | A_BOLD);

		if (is_selected) {
			*cur_y = row_y;
			*cur_x = main_x + 1;
		}

		cur_screen_row++;

		/* Om det finns en Notering och visning av noteringar är på och det finns plats kvar: visa den på raden under */
		if (show_notes && item->comment[0] != '\0' && cur_screen_row < log_avail_rows) {
			int note_y = log_top + 2 + cur_screen_row;
			if (note_y >= 0 && note_y < UI_MAX_HIT_ROWS) {
				g_main_hb.log_row_pos[note_y] = f_idx;
			}
			attron(COLOR_PAIR(row_color) | row_attr);
			mvhline(note_y, main_x + 1, ' ', main_w - 2);

			int note_col = layout.col_date;
			const char *note_prefix = i18n(MSG_LOG_NOTE_PREFIX);
			int max_note_w = main_w - (note_col - main_x + utf8_display_width(note_prefix) + 2);
			if (max_note_w < 5) max_note_w = 5;

			char note_buf[512];
			utf8_pad_or_clip(note_buf, sizeof(note_buf), item->comment, max_note_w, 0);
			size_t nlen = strlen(note_buf);
			while (nlen > 0 && note_buf[nlen - 1] == ' ') {
				note_buf[--nlen] = '\0';
			}

			if (is_selected || is_marked || is_display_hl || item->color != LOG_COLOR_NORMAL || !item->handled) {
				mvprintw(note_y, note_col, "%s%s", note_prefix, note_buf);
				attroff(COLOR_PAIR(row_color) | row_attr);
			} else {
				attroff(COLOR_PAIR(row_color) | row_attr);
				attron(COLOR_PAIR(CP_LABEL));
				mvprintw(note_y, note_col, "%s", note_prefix);
				attroff(COLOR_PAIR(CP_LABEL));
				attron(COLOR_PAIR(CP_LOG_ROW));
				printw("%s", note_buf);
				attroff(COLOR_PAIR(CP_LOG_ROW));
			}

			cur_screen_row++;
		}

		f_idx++;
	}

	/* Rensa eventuella resterande rader i loggrutan */
	while (cur_screen_row < log_avail_rows) {
		int clear_y = log_top + 2 + cur_screen_row;
		attron(COLOR_PAIR(CP_MAIN_BG));
		mvhline(clear_y, main_x + 1, ' ', main_w - 2);
		attroff(COLOR_PAIR(CP_MAIN_BG));
		cur_screen_row++;
	}
	if (filtered_indices) free(filtered_indices);

	if (view->display_mode) {
		draw_display_peer_inset(log_top, log_h, main_x, main_w);
	}

	/* RITA RYMDVÄDERSKOMPONENTEN (endast om show_sw och LINES >= 26) */
	if (show_sw && LINES >= 26) {
		int sw_top = log_top + log_h;
		const char *gl_grid = "";
		if (view->contest && view->contest->enabled)
			gl_grid = contest_effective_grid(view->contest, st);
		else if (st)
			gl_grid = st->gridsquare;
		draw_space_weather_box(sw_top, main_x, main_w, gl_grid);
	}

	/* RITA KONTEXTKÄNSLIG FUNKTIONSKNAPPSLIST ALLRA LÄNGST NED */
	tui_draw_keybar(&kb_ctx);

	curs_set((view->display_mode || band_selecting || focus_mode == FOCUS_CLUSTER) ? 0 : 1);
	move(*cur_y, *cur_x);
	refresh();
}

