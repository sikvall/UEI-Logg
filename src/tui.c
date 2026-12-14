/**
 * @file tui.c
 * @brief Terminal User Interface (TUI) med ncurses, färgscheman (inkl. gråskala och ambra),
 * rymdvädersbox från hf.avitec.se, loggradshantering och hjälpskärmar.
 */

#include "tui.h"
#include "net_sync.h"
#include "help.h"
#include "db.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "space_weather.h"
#include "dxcluster.h"
#include "rig_cat.h"
#include "util.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <poll.h>
#include "theme_editor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* Färgscheman (UEI-tema som default, Borland Turbo Pascal, Midnight Commander, ren gråskala, ambra, arktisk natt, field day, mörkerläge, solarized dark, dracula, militärradio samt egen profil) */
const char * const THEME_NAMES[] = {
	"UEI-tema",
	"Turbo Pascal (MC Default)",
	"MC Darkfar (Svart/Blå)",
	"MC Gotar (Svart/Gul)",
	"MC Sand (Ljusgrå/Blå)",
	"MC Matrix (Fosforgrön)",
	"Ljust (Grå/Orange/Blå)",
	"Monokrom gråskala",
	"Ambra (Retro CRT)",
	"Arktisk Natt (Nord Frost)",
	"Field Day (Vintage Radio)",
	"Mörkerläge (Crimson Night)",
	"Solarized Dark (Djuphav)",
	"Dracula (Neon Skymning)",
	"Militärradio (Fältgrön)",
	"Egen profil (Anpassad)"
};

static CustomTheme g_custom_theme;
static int g_custom_theme_init = 0;

/**
 * @brief Kopierar och lagrar aktiv egen färgprofil (CustomTheme) för användning vid temabyte.
 */
void set_custom_theme(const CustomTheme *ct)
{
	if (ct != NULL) {
		g_custom_theme = *ct;
		g_custom_theme_init = 1;
	}
}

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
}

typedef struct {
	int x1;
	int x2;
	int key_code;
} FKeyHit;

static MainScreenHitboxes g_main_hb;
static FKeyHit g_fkey_hits[UI_MAX_FKEY_HITS];
static int g_fkey_hit_count = 0;
static int g_fkey_hit_y = -1;

/**
 * @brief Nollställer huvudskärmens klickbara hitbox-tabell inför ny utritning.
 */
static void reset_main_hitboxes(void)
{
	memset(&g_main_hb, 0, sizeof(g_main_hb));
	g_main_hb.cat_indicator.y = -1;
	g_main_hb.clock_badge.y = -1;
	g_main_hb.cluster_title.y = -1;
	for (int i = 0; i < QSO_FIELD_COUNT; ++i) {
		g_main_hb.fields[i].y = -1;
	}
	for (int i = 0; i < UI_MAX_HIT_ROWS; ++i) {
		g_main_hb.cluster_row_spot[i] = -1;
		g_main_hb.log_row_pos[i] = -1;
	}
}

/**
 * @brief Slår på eller av ncurses-musstöd (med mouseinterval(0) för omedelbara klick).
 */
static int g_quit_requested = 0;
static int g_settings_requested = 0;

void tui_request_quit(void)
{
	g_quit_requested = 1;
}

int tui_quit_requested(void)
{
	return g_quit_requested;
}

void tui_request_settings(void)
{
	g_settings_requested = 1;
}

int tui_consume_settings_request(void)
{
	int v = g_settings_requested;
	g_settings_requested = 0;
	return v;
}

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
 * @brief Returnerar skrivskyddad pekare till huvudskärmens aktuella hitbox-tabell.
 */
const MainScreenHitboxes *tui_get_main_hitboxes(void)
{
	return &g_main_hb;
}

/**
 * @brief Kontrollerar om musklick på (y, x) träffar en knapp i bottenradens F-tangentlist.
 * @return Motsvarande tangentkod (t.ex. KEY_F(12)) eller ERR vid miss.
 */
int tui_hit_test_fkey_bar(int y, int x)
{
	if (y != g_fkey_hit_y) return ERR;
	for (int i = 0; i < g_fkey_hit_count; ++i) {
		if (x >= g_fkey_hits[i].x1 && x <= g_fkey_hits[i].x2) {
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
	mousemask(0, NULL);
	endwin();
}

static int s_active_theme = THEME_DEFAULT;

/**
 * @brief Aktiverar och konfigurerar ett av de tillgängliga färgschemana i ncurses.
 * Inkluderar UEI-tema, modern gråskala, retro ambra, arktisk natt, field day,
 * crimson mörkerläge, solarized dark, dracula, militärradio och egen färgprofil.
 * @param theme_idx Index på schemat (0..THEME_COUNT-1).
 */
void apply_color_theme(int theme_idx)
{
	if (!has_colors()) return;
	start_color();

	if (theme_idx < 0 || theme_idx >= THEME_COUNT) {
		theme_idx = THEME_DEFAULT;
	}
	s_active_theme = theme_idx;

	switch (theme_idx) {
	case 0: { /* 1. UEI-tema (Standard - Marinblå bas, solgula accenter, skogsgröna ramar och bärnstensfokus) */
		static const CustomTheme uei_theme = {
			4,  /* bg_main:       Marinblå (Mörk) */
			14, /* fg_text:       Solgul (Klar) */
			11, /* border:        Skogsgrön */
			13, /* border_active: Bärnsten / Guld */
			1,  /* title:         Kritvit */
			14, /* label:         Solgul (Klar) */
			3,  /* field_act_bg:  Mörkgrå */
			15, /* field_act_fg:  Orange (Varm) */
			5,  /* sel_bg:        Havsblå */
			15, /* sel_fg:        Orange (Varm) */
			2,  /* topbar_bg:     Ljusgrå */
			3,  /* topbar_fg:     Mörkgrå */
			11, /* status_ok:     Skogsgrön */
			17, /* status_warn:   Klar röd */
			16, /* status_bar_bg: Tegelröd */
			1,  /* status_bar_fg: Kritvit */
			11, /* row_green_bg:  Skogsgrön */
			13, /* row_yellow_bg: Bärnsten / Guld */
			16  /* row_red_bg:    Tegelröd */
		};
		apply_custom_theme_pairs(&uei_theme);
		break;
	}

	case 1: { /* 2. Turbo Pascal / MC Default (Äkta Borland blå #0000AA, solgul text, ljusgrå menylist & cyan markering) */
		short bg_blue    = (COLORS >= 256) ? 19  : COLOR_BLUE;    /* Klassisk Borland/EGA djupblå (#0000AF) */
		short bg_new     = (COLORS >= 256) ? 20  : COLOR_BLUE;    /* Något ljusare blå för ohanterade rader */
		short bg_topbar  = (COLORS >= 256) ? 252 : COLOR_WHITE;   /* Klassisk ljusgrå Turbo Pascal-menylist */
		short fg_black   = (COLORS >= 256) ? 16  : COLOR_BLACK;   /* Ren svart */
		short fg_white   = (COLORS >= 256) ? 255 : COLOR_WHITE;   /* Kritvit */
		short fg_yellow  = (COLORS >= 256) ? 226 : COLOR_YELLOW;  /* Klassisk Turbo Pascal klargul */
		short fg_cyan    = (COLORS >= 256) ? 51  : COLOR_CYAN;    /* Klar cyan */
		short bg_cyan    = (COLORS >= 256) ? 44  : COLOR_CYAN;    /* Klassisk MC/TP cyan-markering */
		short fg_red     = (COLORS >= 256) ? 196 : COLOR_RED;     /* Klar röd */
		short fg_darkred = (COLORS >= 256) ? 124 : COLOR_RED;     /* Mörkröd (hög kontrast på cyan/ljusgrå) */
		short fg_green   = (COLORS >= 256) ? 46  : COLOR_GREEN;   /* Klar grön */
		short fg_dkgreen = (COLORS >= 256) ? 22  : COLOR_GREEN;   /* Mörkgrön (hög kontrast på cyan) */
		short bg_green   = (COLORS >= 256) ? 28  : COLOR_GREEN;   /* Grön badge */
		short bg_mag     = (COLORS >= 256) ? 90  : COLOR_MAGENTA; /* Mörk magenta för markerad rad */
		short fg_mag     = (COLORS >= 256) ? 201 : COLOR_MAGENTA; /* Klar magenta för storm */

		init_pair(CP_MAIN_BG,          fg_yellow,  bg_blue);
		init_pair(CP_TOPBAR,           fg_black,   bg_topbar);
		init_pair(CP_TOPBAR_ACCENT,    fg_darkred, bg_topbar);
		init_pair(CP_BORDER,           fg_cyan,    bg_blue);
		init_pair(CP_BORDER_ACTIVE,    fg_white,   bg_blue);
		init_pair(CP_TITLE,            fg_white,   bg_blue);
		init_pair(CP_LABEL,            fg_cyan,    bg_blue);
		init_pair(CP_FIELD_INACTIVE,   fg_white,   bg_blue);
		init_pair(CP_FIELD_ACTIVE,     fg_black,   bg_cyan);
		init_pair(CP_FROZEN_BADGE,     fg_black,   fg_yellow);
		init_pair(CP_LIVE_BADGE,       fg_white,   bg_green);
		init_pair(CP_EDIT_BADGE,       fg_white,   bg_mag);
		init_pair(CP_TABLE_HEADER,     fg_yellow,  bg_blue);
		init_pair(CP_LOG_ROW,          fg_white,   bg_blue);
		init_pair(CP_LOG_ROW_NEW,      fg_yellow,  bg_new);
		init_pair(CP_LOG_SELECTED,     fg_black,   bg_cyan);
		init_pair(CP_LOG_MARKED,       fg_white,   bg_mag);
		init_pair(CP_FKEY_NUM,         fg_white,   fg_black);
		init_pair(CP_FKEY_LABEL,       fg_black,   bg_cyan);
		init_pair(CP_STATUS_OK,        fg_white,   bg_blue);
		init_pair(CP_STATUS_WARN,      fg_yellow,  fg_darkred);
		init_pair(CP_FLAG_NEW,         fg_red,     bg_new);
		init_pair(CP_FLAG_HANDLED,     fg_green,   bg_blue);
		init_pair(CP_FLAG_NEW_SEL,     fg_darkred, bg_cyan);
		init_pair(CP_FLAG_HANDLED_SEL, fg_dkgreen, bg_cyan);
		init_pair(CP_FLAG_NEW_MRK,     fg_red,     bg_mag);
		init_pair(CP_FLAG_HANDLED_MRK, fg_green,   bg_mag);
		init_pair(CP_SW_NORMAL,        fg_white,   bg_blue);
		init_pair(CP_SW_OK,            fg_green,   bg_blue);
		init_pair(CP_SW_WARN,          fg_yellow,  bg_blue);
		init_pair(CP_SW_BAD,           fg_red,     bg_blue);
		init_pair(CP_SW_SEVERE,        fg_mag,     bg_blue);
		break;
	}

	case 2: { /* 3. MC Darkfar (Svart bakgrund med blå accenter och gråa ramar) */
		short bg_new = (COLORS >= 256) ? 235 : COLOR_BLACK;
		init_pair(CP_MAIN_BG,        COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_TOPBAR,         COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_TOPBAR_ACCENT,  COLOR_YELLOW, COLOR_BLUE);
		init_pair(CP_BORDER,         COLOR_BLUE,   COLOR_BLACK);
		init_pair(CP_BORDER_ACTIVE,  COLOR_CYAN,   COLOR_BLACK);
		init_pair(CP_TITLE,          COLOR_CYAN,   COLOR_BLACK);
		init_pair(CP_LABEL,          COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_FIELD_INACTIVE, COLOR_CYAN,   COLOR_BLACK);
		init_pair(CP_FIELD_ACTIVE,   COLOR_BLACK,  COLOR_CYAN);
		init_pair(CP_FROZEN_BADGE,   COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_LIVE_BADGE,     COLOR_WHITE,  COLOR_GREEN);
		init_pair(CP_EDIT_BADGE,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_TABLE_HEADER,   COLOR_BLUE,   COLOR_BLACK);
		init_pair(CP_LOG_ROW,        COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_LOG_ROW_NEW,    COLOR_WHITE,  bg_new);
		init_pair(CP_LOG_SELECTED,   COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_LOG_MARKED,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_FKEY_NUM,       COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_FKEY_LABEL,     COLOR_BLACK,  COLOR_CYAN);
		init_pair(CP_STATUS_OK,      COLOR_CYAN,   COLOR_BLACK);
		init_pair(CP_STATUS_WARN,    COLOR_WHITE,  COLOR_RED);
		init_pair(CP_FLAG_NEW,         COLOR_RED,    bg_new);
		init_pair(CP_FLAG_HANDLED,     COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_FLAG_NEW_SEL,     COLOR_RED,    COLOR_BLUE);
		init_pair(CP_FLAG_HANDLED_SEL, COLOR_GREEN,  COLOR_BLUE);
		init_pair(CP_FLAG_NEW_MRK,     COLOR_RED,    COLOR_MAGENTA);
		init_pair(CP_FLAG_HANDLED_MRK, COLOR_GREEN,  COLOR_MAGENTA);
		init_pair(CP_SW_NORMAL,        COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_SW_OK,            COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_SW_WARN,          COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_SW_BAD,           COLOR_RED,    COLOR_BLACK);
		init_pair(CP_SW_SEVERE,        COLOR_MAGENTA,COLOR_BLACK);
		break;
	}

	case 3: { /* 4. MC Gotar (Svart bakgrund med gula detaljer och gråa ramar) */
		short bg_new = (COLORS >= 256) ? 235 : COLOR_BLACK;
		init_pair(CP_MAIN_BG,        COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_TOPBAR,         COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_TOPBAR_ACCENT,  COLOR_RED,    COLOR_YELLOW);
		init_pair(CP_BORDER,         COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_BORDER_ACTIVE,  COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_TITLE,          COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_LABEL,          COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_FIELD_INACTIVE, COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_FIELD_ACTIVE,   COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_FROZEN_BADGE,   COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_LIVE_BADGE,     COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_EDIT_BADGE,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_TABLE_HEADER,   COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_LOG_ROW,        COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_LOG_ROW_NEW,    COLOR_YELLOW, bg_new);
		init_pair(CP_LOG_SELECTED,   COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_LOG_MARKED,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_FKEY_NUM,       COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_FKEY_LABEL,     COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_STATUS_OK,      COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_STATUS_WARN,    COLOR_WHITE,  COLOR_RED);
		init_pair(CP_FLAG_NEW,         COLOR_RED,    bg_new);
		init_pair(CP_FLAG_HANDLED,     COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_FLAG_NEW_SEL,     COLOR_RED,    COLOR_YELLOW);
		init_pair(CP_FLAG_HANDLED_SEL, COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_FLAG_NEW_MRK,     COLOR_RED,    COLOR_MAGENTA);
		init_pair(CP_FLAG_HANDLED_MRK, COLOR_BLACK,  COLOR_MAGENTA);
		init_pair(CP_SW_NORMAL,        COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_SW_OK,            COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_SW_WARN,          COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_SW_BAD,           COLOR_RED,    COLOR_BLACK);
		init_pair(CP_SW_SEVERE,        COLOR_MAGENTA,COLOR_BLACK);
		break;
	}

	case 4: { /* 5. MC Sand / Gray (Ljusgrå/vit bakgrund med blå och svarta accenter) */
		short bg_new = (COLORS >= 256) ? 255 : COLOR_WHITE;
		init_pair(CP_MAIN_BG,        COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_TOPBAR,         COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_TOPBAR_ACCENT,  COLOR_YELLOW, COLOR_BLUE);
		init_pair(CP_BORDER,         COLOR_BLUE,   COLOR_WHITE);
		init_pair(CP_BORDER_ACTIVE,  COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_TITLE,          COLOR_BLUE,   COLOR_WHITE);
		init_pair(CP_LABEL,          COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_FIELD_INACTIVE, COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_FIELD_ACTIVE,   COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_FROZEN_BADGE,   COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_LIVE_BADGE,     COLOR_WHITE,  COLOR_GREEN);
		init_pair(CP_EDIT_BADGE,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_TABLE_HEADER,   COLOR_BLUE,   COLOR_WHITE);
		init_pair(CP_LOG_ROW,        COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_LOG_ROW_NEW,    COLOR_BLACK,  bg_new);
		init_pair(CP_LOG_SELECTED,   COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_LOG_MARKED,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_FKEY_NUM,       COLOR_YELLOW, COLOR_BLUE);
		init_pair(CP_FKEY_LABEL,     COLOR_WHITE,  COLOR_CYAN);
		init_pair(CP_STATUS_OK,      COLOR_BLUE,   COLOR_WHITE);
		init_pair(CP_STATUS_WARN,    COLOR_WHITE,  COLOR_RED);
		init_pair(CP_FLAG_NEW,         COLOR_RED,    bg_new);
		init_pair(CP_FLAG_HANDLED,     COLOR_GREEN,  COLOR_WHITE);
		init_pair(CP_FLAG_NEW_SEL,     COLOR_RED,    COLOR_BLUE);
		init_pair(CP_FLAG_HANDLED_SEL, COLOR_GREEN,  COLOR_BLUE);
		init_pair(CP_FLAG_NEW_MRK,     COLOR_RED,    COLOR_MAGENTA);
		init_pair(CP_FLAG_HANDLED_MRK, COLOR_GREEN,  COLOR_MAGENTA);
		init_pair(CP_SW_NORMAL,        COLOR_BLACK,  COLOR_WHITE);
		init_pair(CP_SW_OK,            COLOR_GREEN,  COLOR_WHITE);
		init_pair(CP_SW_WARN,          COLOR_YELLOW, COLOR_WHITE);
		init_pair(CP_SW_BAD,           COLOR_RED,    COLOR_WHITE);
		init_pair(CP_SW_SEVERE,        COLOR_MAGENTA,COLOR_WHITE);
		break;
	}

	case 5: { /* 6. MC Matrix (Klassisk fosforgrön terminalskärm på svart bakgrund) */
		short bg_new = (COLORS >= 256) ? 235 : COLOR_BLACK;
		init_pair(CP_MAIN_BG,        COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_TOPBAR,         COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_TOPBAR_ACCENT,  COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_BORDER,         COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_BORDER_ACTIVE,  COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_TITLE,          COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_LABEL,          COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_FIELD_INACTIVE, COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_FIELD_ACTIVE,   COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_FROZEN_BADGE,   COLOR_BLACK,  COLOR_YELLOW);
		init_pair(CP_LIVE_BADGE,     COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_EDIT_BADGE,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_TABLE_HEADER,   COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_LOG_ROW,        COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_LOG_ROW_NEW,    COLOR_GREEN,  bg_new);
		init_pair(CP_LOG_SELECTED,   COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_LOG_MARKED,     COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_FKEY_NUM,       COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_FKEY_LABEL,     COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_STATUS_OK,      COLOR_WHITE,  COLOR_BLACK);
		init_pair(CP_STATUS_WARN,    COLOR_WHITE,  COLOR_RED);
		init_pair(CP_FLAG_NEW,         COLOR_RED,    bg_new);
		init_pair(CP_FLAG_HANDLED,     COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_FLAG_NEW_SEL,     COLOR_RED,    COLOR_GREEN);
		init_pair(CP_FLAG_HANDLED_SEL, COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_FLAG_NEW_MRK,     COLOR_RED,    COLOR_GREEN);
		init_pair(CP_FLAG_HANDLED_MRK, COLOR_BLACK,  COLOR_GREEN);
		init_pair(CP_SW_NORMAL,        COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_SW_OK,            COLOR_GREEN,  COLOR_BLACK);
		init_pair(CP_SW_WARN,          COLOR_YELLOW, COLOR_BLACK);
		init_pair(CP_SW_BAD,           COLOR_RED,    COLOR_BLACK);
		init_pair(CP_SW_SEVERE,        COLOR_MAGENTA,COLOR_BLACK);
		break;
	}

	case 6: { /* 7. Ljust färgschema (Ljusgrå bakgrund, svart text, orange ramar, blå highlights) */
		short bg_gray   = (COLORS >= 256) ? 252 : COLOR_WHITE;
		short bg_new    = (COLORS >= 256) ? 255 : COLOR_WHITE;
		short fg_orange = (COLORS >= 256) ? 208 : COLOR_RED;
		init_pair(CP_MAIN_BG,        COLOR_BLACK,  bg_gray);
		init_pair(CP_TOPBAR,         COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_TOPBAR_ACCENT,  COLOR_YELLOW, COLOR_BLUE);
		init_pair(CP_BORDER,         fg_orange,    bg_gray);
		init_pair(CP_BORDER_ACTIVE,  fg_orange,    bg_gray);
		init_pair(CP_TITLE,          fg_orange,    bg_gray);
		init_pair(CP_LABEL,          COLOR_BLACK,  bg_gray);
		init_pair(CP_FIELD_INACTIVE, COLOR_BLACK,  bg_gray);
		init_pair(CP_FIELD_ACTIVE,   COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_FROZEN_BADGE,   COLOR_WHITE,  fg_orange);
		init_pair(CP_LIVE_BADGE,     COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_EDIT_BADGE,     COLOR_WHITE,  COLOR_MAGENTA);
		init_pair(CP_TABLE_HEADER,   COLOR_BLUE,   bg_gray);
		init_pair(CP_LOG_ROW,        COLOR_BLACK,  bg_gray);
		init_pair(CP_LOG_ROW_NEW,    COLOR_BLACK,  bg_new);
		init_pair(CP_LOG_SELECTED,   COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_LOG_MARKED,     COLOR_WHITE,  fg_orange);
		init_pair(CP_FKEY_NUM,       COLOR_WHITE,  fg_orange);
		init_pair(CP_FKEY_LABEL,     COLOR_WHITE,  COLOR_BLUE);
		init_pair(CP_STATUS_OK,      COLOR_BLUE,   bg_gray);
		init_pair(CP_STATUS_WARN,    COLOR_WHITE,  COLOR_RED);
		init_pair(CP_FLAG_NEW,         COLOR_RED,    bg_new);
		init_pair(CP_FLAG_HANDLED,     COLOR_GREEN,  bg_gray);
		init_pair(CP_FLAG_NEW_SEL,     COLOR_RED,    COLOR_BLUE);
		init_pair(CP_FLAG_HANDLED_SEL, COLOR_GREEN,  COLOR_BLUE);
		init_pair(CP_FLAG_NEW_MRK,     COLOR_WHITE,  fg_orange);
		init_pair(CP_FLAG_HANDLED_MRK, COLOR_GREEN,  fg_orange);
		init_pair(CP_SW_NORMAL,        COLOR_BLACK,  bg_gray);
		init_pair(CP_SW_OK,            COLOR_GREEN,  bg_gray);
		init_pair(CP_SW_WARN,          fg_orange,    bg_gray);
		init_pair(CP_SW_BAD,           COLOR_RED,    bg_gray);
		init_pair(CP_SW_SEVERE,        COLOR_MAGENTA,bg_gray);
		break;
	}

	case 7: { /* 8. Monokrom gråskala (Allt i harmoniska nyanser av grått och vitt på svart) */
		short col_light = (COLORS >= 256) ? 253 : COLOR_WHITE;
		short col_mid   = (COLORS >= 256) ? 246 : COLOR_WHITE;
		short col_dark  = (COLORS >= 256) ? 238 : COLOR_BLACK;
		short col_bg    = (COLORS >= 256) ? 233 : COLOR_BLACK;
		short col_new   = (COLORS >= 256) ? 236 : COLOR_BLACK;

		init_pair(CP_MAIN_BG,        col_light,    col_bg);
		init_pair(CP_TOPBAR,         col_bg,       col_light);
		init_pair(CP_TOPBAR_ACCENT,  col_dark,     col_light);
		init_pair(CP_BORDER,         col_mid,      col_bg);
		init_pair(CP_BORDER_ACTIVE,  col_light,    col_bg);
		init_pair(CP_TITLE,          col_light,    col_bg);
		init_pair(CP_LABEL,          col_mid,      col_bg);
		init_pair(CP_FIELD_INACTIVE, col_light,    col_bg);
		init_pair(CP_FIELD_ACTIVE,   col_bg,       col_light);
		init_pair(CP_FROZEN_BADGE,   col_bg,       col_mid);
		init_pair(CP_LIVE_BADGE,     col_bg,       col_light);
		init_pair(CP_EDIT_BADGE,     col_light,    col_dark);
		init_pair(CP_TABLE_HEADER,   col_light,    col_bg);
		init_pair(CP_LOG_ROW,        col_light,    col_bg);
		init_pair(CP_LOG_ROW_NEW,    col_light,    col_new);
		init_pair(CP_LOG_SELECTED,   col_bg,       col_light);
		init_pair(CP_LOG_MARKED,     col_light,    col_dark);
		init_pair(CP_FKEY_NUM,       col_bg,       col_mid);
		init_pair(CP_FKEY_LABEL,     col_bg,       col_light);
		init_pair(CP_STATUS_OK,      col_light,    col_bg);
		init_pair(CP_STATUS_WARN,    col_bg,       col_light);
		init_pair(CP_FLAG_NEW,         col_light,    col_new);
		init_pair(CP_FLAG_HANDLED,     col_mid,      col_bg);
		init_pair(CP_FLAG_NEW_SEL,     col_bg,       col_light);
		init_pair(CP_FLAG_HANDLED_SEL, col_dark,     col_light);
		init_pair(CP_FLAG_NEW_MRK,     col_light,    col_dark);
		init_pair(CP_FLAG_HANDLED_MRK, col_mid,      col_dark);
		init_pair(CP_SW_NORMAL,        col_mid,      col_bg);
		init_pair(CP_SW_OK,            col_light,    col_bg);
		init_pair(CP_SW_WARN,          col_light,    col_bg);
		init_pair(CP_SW_BAD,           col_light,    col_bg);
		init_pair(CP_SW_SEVERE,        col_bg,       col_light);
		break;
	}

	case 8: { /* 9. Ambra / Retro CRT (Varm orange monokrom skärm på svart bakgrund) */
		short amb_bright = (COLORS >= 256) ? 208 : COLOR_YELLOW; /* Klar varm orange (#ff8700) */
		short amb_mid    = (COLORS >= 256) ? 166 : COLOR_YELLOW; /* Djup bärnstens-orange (#d75f00) */
		short amb_dark   = (COLORS >= 256) ? 130 : COLOR_RED;    /* Mörk bärnsten (#af5f00) */
		short amb_bg     = COLOR_BLACK;
		short amb_new    = (COLORS >= 256) ? 235 : COLOR_BLACK;

		init_pair(CP_MAIN_BG,        amb_bright,   amb_bg);
		init_pair(CP_TOPBAR,         amb_bg,       amb_bright);
		init_pair(CP_TOPBAR_ACCENT,  amb_dark,     amb_bright);
		init_pair(CP_BORDER,         amb_mid,      amb_bg);
		init_pair(CP_BORDER_ACTIVE,  amb_bright,   amb_bg);
		init_pair(CP_TITLE,          amb_bright,   amb_bg);
		init_pair(CP_LABEL,          amb_bright,   amb_bg);
		init_pair(CP_FIELD_INACTIVE, amb_bright,   amb_bg);
		init_pair(CP_FIELD_ACTIVE,   amb_bg,       amb_bright);
		init_pair(CP_FROZEN_BADGE,   amb_bg,       amb_mid);
		init_pair(CP_LIVE_BADGE,     amb_bg,       amb_bright);
		init_pair(CP_EDIT_BADGE,     amb_bright,   amb_dark);
		init_pair(CP_TABLE_HEADER,   amb_bright,   amb_bg);
		init_pair(CP_LOG_ROW,        amb_bright,   amb_bg);
		init_pair(CP_LOG_ROW_NEW,    amb_bright,   amb_new);
		init_pair(CP_LOG_SELECTED,   amb_bg,       amb_bright);
		init_pair(CP_LOG_MARKED,     amb_bg,       amb_mid);
		init_pair(CP_FKEY_NUM,       amb_bg,       amb_dark);
		init_pair(CP_FKEY_LABEL,     amb_bg,       amb_bright);
		init_pair(CP_STATUS_OK,      amb_bright,   amb_bg);
		init_pair(CP_STATUS_WARN,    amb_bg,       amb_bright);
		init_pair(CP_FLAG_NEW,         amb_bright,   amb_new);
		init_pair(CP_FLAG_HANDLED,     amb_mid,      amb_bg);
		init_pair(CP_FLAG_NEW_SEL,     amb_bg,       amb_bright);
		init_pair(CP_FLAG_HANDLED_SEL, amb_mid,      amb_bright);
		init_pair(CP_FLAG_NEW_MRK,     amb_bright,   amb_mid);
		init_pair(CP_FLAG_HANDLED_MRK, amb_bg,       amb_mid);
		init_pair(CP_SW_NORMAL,        amb_bright,   amb_bg);
		init_pair(CP_SW_OK,            amb_bright,   amb_bg);
		init_pair(CP_SW_WARN,          amb_mid,      amb_bg);
		init_pair(CP_SW_BAD,           amb_bright,   amb_bg);
		init_pair(CP_SW_SEVERE,        amb_bg,       amb_bright);
		break;
	}

	case 9: { /* 10. Arktisk Natt (Nord Frost - Dämpad skifferblå polarnatt med isblå frost och norrsken) */
		short bg_nord       = (COLORS >= 256) ? 236 : COLOR_BLACK;
		short bg_nord_new   = (COLORS >= 256) ? 238 : COLOR_BLACK;
		short fg_snow       = (COLORS >= 256) ? 254 : COLOR_WHITE;
		short fg_frost      = (COLORS >= 256) ? 117 : COLOR_CYAN;
		short fg_ice        = (COLORS >= 256) ? 153 : COLOR_CYAN;
		short fg_border_dim = (COLORS >= 256) ? 67  : COLOR_CYAN;
		short fg_aurora_grn = (COLORS >= 256) ? 150 : COLOR_GREEN;
		short fg_aurora_yel = (COLORS >= 256) ? 222 : COLOR_YELLOW;
		short fg_aurora_red = (COLORS >= 256) ? 203 : COLOR_RED;
		short fg_aurora_pur = (COLORS >= 256) ? 139 : COLOR_MAGENTA;
		short sel_bg        = (COLORS >= 256) ? 111 : COLOR_CYAN;

		init_pair(CP_MAIN_BG,        fg_snow,       bg_nord);
		init_pair(CP_TOPBAR,         bg_nord,       fg_frost);
		init_pair(CP_TOPBAR_ACCENT,  fg_aurora_red, fg_frost);
		init_pair(CP_BORDER,         fg_border_dim, bg_nord);
		init_pair(CP_BORDER_ACTIVE,  fg_frost,      bg_nord);
		init_pair(CP_TITLE,          fg_frost,      bg_nord);
		init_pair(CP_LABEL,          fg_ice,        bg_nord);
		init_pair(CP_FIELD_INACTIVE, fg_snow,       bg_nord);
		init_pair(CP_FIELD_ACTIVE,   bg_nord,       fg_frost);
		init_pair(CP_FROZEN_BADGE,   bg_nord,       fg_aurora_yel);
		init_pair(CP_LIVE_BADGE,     bg_nord,       fg_aurora_grn);
		init_pair(CP_EDIT_BADGE,     fg_snow,       fg_aurora_pur);
		init_pair(CP_TABLE_HEADER,   fg_frost,      bg_nord);
		init_pair(CP_LOG_ROW,        fg_snow,       bg_nord);
		init_pair(CP_LOG_ROW_NEW,    fg_snow,       bg_nord_new);
		init_pair(CP_LOG_SELECTED,   bg_nord,       sel_bg);
		init_pair(CP_LOG_MARKED,     fg_snow,       fg_aurora_pur);
		init_pair(CP_FKEY_NUM,       bg_nord,       fg_frost);
		init_pair(CP_FKEY_LABEL,     fg_snow,       bg_nord);
		init_pair(CP_STATUS_OK,      fg_frost,      bg_nord);
		init_pair(CP_STATUS_WARN,    fg_snow,       fg_aurora_red);
		init_pair(CP_FLAG_NEW,         fg_aurora_red, bg_nord_new);
		init_pair(CP_FLAG_HANDLED,     fg_aurora_grn, bg_nord);
		init_pair(CP_FLAG_NEW_SEL,     fg_aurora_red, sel_bg);
		init_pair(CP_FLAG_HANDLED_SEL, bg_nord,       sel_bg);
		init_pair(CP_FLAG_NEW_MRK,     fg_aurora_red, fg_aurora_pur);
		init_pair(CP_FLAG_HANDLED_MRK, fg_aurora_grn, fg_aurora_pur);
		init_pair(CP_SW_NORMAL,        fg_ice,        bg_nord);
		init_pair(CP_SW_OK,            fg_aurora_grn, bg_nord);
		init_pair(CP_SW_WARN,          fg_aurora_yel, bg_nord);
		init_pair(CP_SW_BAD,           fg_aurora_red, bg_nord);
		init_pair(CP_SW_SEVERE,        fg_aurora_pur, bg_nord);
		break;
	}

	case 10: { /* 11. Field Day (Vintage Radio / Gruvbox - Varm mörkbrun bas, bärnsten och analog stationskänsla) */
		short bg_vintage     = (COLORS >= 256) ? 235 : COLOR_BLACK;
		short bg_vintage_new = (COLORS >= 256) ? 237 : COLOR_BLACK;
		short fg_cream     = (COLORS >= 256) ? 229 : COLOR_WHITE;
		short fg_amber     = (COLORS >= 256) ? 214 : COLOR_YELLOW;
		short fg_bronze    = (COLORS >= 256) ? 137 : COLOR_YELLOW;
		short fg_sage      = (COLORS >= 256) ? 107 : COLOR_GREEN;
		short fg_rust      = (COLORS >= 256) ? 166 : COLOR_YELLOW;
		short fg_brick_red = (COLORS >= 256) ? 167 : COLOR_RED;
		short fg_mauve     = (COLORS >= 256) ? 175 : COLOR_MAGENTA;
		short sel_bg       = (COLORS >= 256) ? 214 : COLOR_YELLOW;

		init_pair(CP_MAIN_BG,        fg_cream,     bg_vintage);
		init_pair(CP_TOPBAR,         bg_vintage,   fg_amber);
		init_pair(CP_TOPBAR_ACCENT,  fg_brick_red, fg_amber);
		init_pair(CP_BORDER,         fg_bronze,    bg_vintage);
		init_pair(CP_BORDER_ACTIVE,  fg_amber,     bg_vintage);
		init_pair(CP_TITLE,          fg_amber,     bg_vintage);
		init_pair(CP_LABEL,          fg_bronze,    bg_vintage);
		init_pair(CP_FIELD_INACTIVE, fg_cream,     bg_vintage);
		init_pair(CP_FIELD_ACTIVE,   bg_vintage,   fg_amber);
		init_pair(CP_FROZEN_BADGE,   bg_vintage,   fg_rust);
		init_pair(CP_LIVE_BADGE,     bg_vintage,   fg_sage);
		init_pair(CP_EDIT_BADGE,     fg_cream,     fg_mauve);
		init_pair(CP_TABLE_HEADER,   fg_amber,     bg_vintage);
		init_pair(CP_LOG_ROW,        fg_cream,     bg_vintage);
		init_pair(CP_LOG_ROW_NEW,    fg_cream,     bg_vintage_new);
		init_pair(CP_LOG_SELECTED,   bg_vintage,   sel_bg);
		init_pair(CP_LOG_MARKED,     fg_cream,     fg_mauve);
		init_pair(CP_FKEY_NUM,       bg_vintage,   fg_bronze);
		init_pair(CP_FKEY_LABEL,     fg_cream,     bg_vintage);
		init_pair(CP_STATUS_OK,      fg_amber,     bg_vintage);
		init_pair(CP_STATUS_WARN,    fg_cream,     fg_brick_red);
		init_pair(CP_FLAG_NEW,         fg_brick_red, bg_vintage_new);
		init_pair(CP_FLAG_HANDLED,     fg_sage,      bg_vintage);
		init_pair(CP_FLAG_NEW_SEL,     fg_brick_red, sel_bg);
		init_pair(CP_FLAG_HANDLED_SEL, bg_vintage,   sel_bg);
		init_pair(CP_FLAG_NEW_MRK,     fg_brick_red, fg_mauve);
		init_pair(CP_FLAG_HANDLED_MRK, fg_sage,      fg_mauve);
		init_pair(CP_SW_NORMAL,        fg_cream,     bg_vintage);
		init_pair(CP_SW_OK,            fg_sage,      bg_vintage);
		init_pair(CP_SW_WARN,          fg_rust,      bg_vintage);
		init_pair(CP_SW_BAD,           fg_brick_red, bg_vintage);
		init_pair(CP_SW_SEVERE,        fg_mauve,     bg_vintage);
		break;
	}

	case 11: { /* 12. Mörkerläge (Crimson Night - Skonsamt röd-svart tema för nattpass utan att störa mörkerseendet) */
		short bg_night     = (COLORS >= 256) ? 232 : COLOR_BLACK;
		short bg_night_new = (COLORS >= 256) ? 235 : COLOR_BLACK;
		short fg_bright    = (COLORS >= 256) ? 196 : COLOR_RED;
		short fg_light_red = (COLORS >= 256) ? 203 : COLOR_RED;
		short fg_mid_red   = (COLORS >= 256) ? 160 : COLOR_RED;
		short fg_dim_red   = (COLORS >= 256) ? 88  : COLOR_RED;

		init_pair(CP_MAIN_BG,        fg_light_red, bg_night);
		init_pair(CP_TOPBAR,         bg_night,     fg_mid_red);
		init_pair(CP_TOPBAR_ACCENT,  fg_bright,    bg_night);
		init_pair(CP_BORDER,         fg_dim_red,   bg_night);
		init_pair(CP_BORDER_ACTIVE,  fg_bright,    bg_night);
		init_pair(CP_TITLE,          fg_bright,    bg_night);
		init_pair(CP_LABEL,          fg_mid_red,   bg_night);
		init_pair(CP_FIELD_INACTIVE, fg_light_red, bg_night);
		init_pair(CP_FIELD_ACTIVE,   bg_night,     fg_bright);
		init_pair(CP_FROZEN_BADGE,   bg_night,     fg_mid_red);
		init_pair(CP_LIVE_BADGE,     bg_night,     fg_bright);
		init_pair(CP_EDIT_BADGE,     fg_bright,    fg_dim_red);
		init_pair(CP_TABLE_HEADER,   fg_bright,    bg_night);
		init_pair(CP_LOG_ROW,        fg_light_red, bg_night);
		init_pair(CP_LOG_ROW_NEW,    fg_light_red, bg_night_new);
		init_pair(CP_LOG_SELECTED,   bg_night,     fg_mid_red);
		init_pair(CP_LOG_MARKED,     fg_bright,    fg_dim_red);
		init_pair(CP_FKEY_NUM,       bg_night,     fg_dim_red);
		init_pair(CP_FKEY_LABEL,     fg_light_red, bg_night);
		init_pair(CP_STATUS_OK,      fg_bright,    bg_night);
		init_pair(CP_STATUS_WARN,    bg_night,     fg_bright);
		init_pair(CP_FLAG_NEW,         fg_bright,    bg_night_new);
		init_pair(CP_FLAG_HANDLED,     fg_dim_red,   bg_night);
		init_pair(CP_FLAG_NEW_SEL,     fg_bright,    fg_mid_red);
		init_pair(CP_FLAG_HANDLED_SEL, bg_night,     fg_mid_red);
		init_pair(CP_FLAG_NEW_MRK,     fg_bright,    fg_dim_red);
		init_pair(CP_FLAG_HANDLED_MRK, bg_night,     fg_dim_red);
		init_pair(CP_SW_NORMAL,        fg_mid_red,   bg_night);
		init_pair(CP_SW_OK,            fg_dim_red,   bg_night);
		init_pair(CP_SW_WARN,          fg_light_red, bg_night);
		init_pair(CP_SW_BAD,           fg_bright,    bg_night);
		init_pair(CP_SW_SEVERE,        bg_night,     fg_bright);
		break;
	}

	case 12: { /* 13. Solarized Dark (Djuphav - Ethan Schoonovers vetenskapligt balanserade mörkblå marinpalett) */
		short bg_sol     = (COLORS >= 256) ? 234 : COLOR_BLACK;
		short bg_sol_new = (COLORS >= 256) ? 236 : COLOR_BLACK;
		short fg_base0   = (COLORS >= 256) ? 250 : COLOR_WHITE;
		short fg_base1   = (COLORS >= 256) ? 254 : COLOR_WHITE;
		short fg_base01  = (COLORS >= 256) ? 241 : COLOR_CYAN;
		short fg_cyan    = (COLORS >= 256) ? 37  : COLOR_CYAN;
		short fg_blue    = (COLORS >= 256) ? 33  : COLOR_BLUE;
		short fg_yellow  = (COLORS >= 256) ? 178 : COLOR_YELLOW;
		short fg_orange  = (COLORS >= 256) ? 166 : COLOR_YELLOW;
		short fg_red     = (COLORS >= 256) ? 160 : COLOR_RED;
		short fg_magenta = (COLORS >= 256) ? 134 : COLOR_MAGENTA;
		short fg_green   = (COLORS >= 256) ? 106 : COLOR_GREEN;
		short sel_bg     = (COLORS >= 256) ? 24  : COLOR_BLUE;

		init_pair(CP_MAIN_BG,        fg_base0,     bg_sol);
		init_pair(CP_TOPBAR,         bg_sol,       fg_cyan);
		init_pair(CP_TOPBAR_ACCENT,  fg_yellow,    fg_cyan);
		init_pair(CP_BORDER,         fg_base01,    bg_sol);
		init_pair(CP_BORDER_ACTIVE,  fg_cyan,      bg_sol);
		init_pair(CP_TITLE,          fg_cyan,      bg_sol);
		init_pair(CP_LABEL,          fg_blue,      bg_sol);
		init_pair(CP_FIELD_INACTIVE, fg_base0,     bg_sol);
		init_pair(CP_FIELD_ACTIVE,   bg_sol,       fg_cyan);
		init_pair(CP_FROZEN_BADGE,   bg_sol,       fg_yellow);
		init_pair(CP_LIVE_BADGE,     bg_sol,       fg_green);
		init_pair(CP_EDIT_BADGE,     fg_base1,     fg_magenta);
		init_pair(CP_TABLE_HEADER,   fg_cyan,      bg_sol);
		init_pair(CP_LOG_ROW,        fg_base0,     bg_sol);
		init_pair(CP_LOG_ROW_NEW,    fg_base0,     bg_sol_new);
		init_pair(CP_LOG_SELECTED,   fg_base1,     sel_bg);
		init_pair(CP_LOG_MARKED,     fg_base1,     fg_magenta);
		init_pair(CP_FKEY_NUM,       bg_sol,       fg_base01);
		init_pair(CP_FKEY_LABEL,     fg_base0,     bg_sol);
		init_pair(CP_STATUS_OK,      fg_cyan,      bg_sol);
		init_pair(CP_STATUS_WARN,    fg_base1,     fg_red);
		init_pair(CP_FLAG_NEW,         fg_red,       bg_sol_new);
		init_pair(CP_FLAG_HANDLED,     fg_green,     bg_sol);
		init_pair(CP_FLAG_NEW_SEL,     fg_red,       sel_bg);
		init_pair(CP_FLAG_HANDLED_SEL, fg_green,     sel_bg);
		init_pair(CP_FLAG_NEW_MRK,     fg_red,       fg_magenta);
		init_pair(CP_FLAG_HANDLED_MRK, fg_green,     fg_magenta);
		init_pair(CP_SW_NORMAL,        fg_base0,     bg_sol);
		init_pair(CP_SW_OK,            fg_green,     bg_sol);
		init_pair(CP_SW_WARN,          fg_yellow,    bg_sol);
		init_pair(CP_SW_BAD,           fg_orange,    bg_sol);
		init_pair(CP_SW_SEVERE,        fg_magenta,   bg_sol);
		break;
	}

	case 13: { /* 14. Dracula (Neon Skymning - Modern mörk violett palett med neonlila, cyan och rosa accenter) */
		short bg_drac        = (COLORS >= 256) ? 236 : COLOR_BLACK;
		short bg_drac_new    = (COLORS >= 256) ? 238 : COLOR_BLACK;
		short fg_drac_fg     = (COLORS >= 256) ? 255 : COLOR_WHITE;
		short fg_drac_purple = (COLORS >= 256) ? 141 : COLOR_MAGENTA;
		short fg_drac_cyan   = (COLORS >= 256) ? 117 : COLOR_CYAN;
		short fg_drac_green  = (COLORS >= 256) ? 84  : COLOR_GREEN;
		short fg_drac_yellow = (COLORS >= 256) ? 228 : COLOR_YELLOW;
		short fg_drac_orange = (COLORS >= 256) ? 215 : COLOR_YELLOW;
		short fg_drac_pink   = (COLORS >= 256) ? 212 : COLOR_MAGENTA;
		short fg_drac_red    = (COLORS >= 256) ? 203 : COLOR_RED;
		short fg_drac_slate  = (COLORS >= 256) ? 61  : COLOR_BLUE;
		short sel_drac_bg    = (COLORS >= 256) ? 60  : COLOR_MAGENTA;

		init_pair(CP_MAIN_BG,        fg_drac_fg,     bg_drac);
		init_pair(CP_TOPBAR,         bg_drac,        fg_drac_purple);
		init_pair(CP_TOPBAR_ACCENT,  fg_drac_pink,   fg_drac_purple);
		init_pair(CP_BORDER,         fg_drac_slate,  bg_drac);
		init_pair(CP_BORDER_ACTIVE,  fg_drac_purple, bg_drac);
		init_pair(CP_TITLE,          fg_drac_cyan,   bg_drac);
		init_pair(CP_LABEL,          fg_drac_pink,   bg_drac);
		init_pair(CP_FIELD_INACTIVE, fg_drac_fg,     bg_drac);
		init_pair(CP_FIELD_ACTIVE,   bg_drac,        fg_drac_cyan);
		init_pair(CP_FROZEN_BADGE,   bg_drac,        fg_drac_orange);
		init_pair(CP_LIVE_BADGE,     bg_drac,        fg_drac_green);
		init_pair(CP_EDIT_BADGE,     fg_drac_fg,     fg_drac_pink);
		init_pair(CP_TABLE_HEADER,   fg_drac_purple, bg_drac);
		init_pair(CP_LOG_ROW,        fg_drac_fg,     bg_drac);
		init_pair(CP_LOG_ROW_NEW,    fg_drac_fg,     bg_drac_new);
		init_pair(CP_LOG_SELECTED,   fg_drac_fg,     sel_drac_bg);
		init_pair(CP_LOG_MARKED,     fg_drac_fg,     fg_drac_pink);
		init_pair(CP_FKEY_NUM,       bg_drac,        fg_drac_purple);
		init_pair(CP_FKEY_LABEL,     fg_drac_fg,     bg_drac);
		init_pair(CP_STATUS_OK,      fg_drac_cyan,   bg_drac);
		init_pair(CP_STATUS_WARN,    fg_drac_fg,     fg_drac_red);
		init_pair(CP_FLAG_NEW,         fg_drac_red,    bg_drac_new);
		init_pair(CP_FLAG_HANDLED,     fg_drac_green,  bg_drac);
		init_pair(CP_FLAG_NEW_SEL,     fg_drac_red,    sel_drac_bg);
		init_pair(CP_FLAG_HANDLED_SEL, fg_drac_green,  sel_drac_bg);
		init_pair(CP_FLAG_NEW_MRK,     fg_drac_red,    fg_drac_pink);
		init_pair(CP_FLAG_HANDLED_MRK, fg_drac_green,  fg_drac_pink);
		init_pair(CP_SW_NORMAL,        fg_drac_cyan,   bg_drac);
		init_pair(CP_SW_OK,            fg_drac_green,  bg_drac);
		init_pair(CP_SW_WARN,          fg_drac_yellow, bg_drac);
		init_pair(CP_SW_BAD,           fg_drac_red,    bg_drac);
		init_pair(CP_SW_SEVERE,        fg_drac_pink,   bg_drac);
		break;
	}

	case 14: { /* 15. Militärradio (Fältgrön - Taktisk olivdrab bas, khaki duktext och mässingsdetaljer) */
		short bg_tac     = (COLORS >= 256) ? 234 : COLOR_BLACK;
		short bg_tac_new = (COLORS >= 256) ? 236 : COLOR_BLACK;
		short fg_khaki   = (COLORS >= 256) ? 187 : COLOR_WHITE;
		short fg_olive   = (COLORS >= 256) ? 107 : COLOR_GREEN;
		short fg_camo    = (COLORS >= 256) ? 65  : COLOR_GREEN;
		short fg_brass   = (COLORS >= 256) ? 178 : COLOR_YELLOW;
		short fg_sig_yel = (COLORS >= 256) ? 221 : COLOR_YELLOW;
		short fg_haz_red = (COLORS >= 256) ? 167 : COLOR_RED;
		short fg_sig_orn = (COLORS >= 256) ? 172 : COLOR_YELLOW;
		short sel_tac_bg = (COLORS >= 256) ? 58  : COLOR_GREEN;

		init_pair(CP_MAIN_BG,        fg_khaki,     bg_tac);
		init_pair(CP_TOPBAR,         bg_tac,       fg_brass);
		init_pair(CP_TOPBAR_ACCENT,  fg_haz_red,   fg_brass);
		init_pair(CP_BORDER,         fg_camo,      bg_tac);
		init_pair(CP_BORDER_ACTIVE,  fg_brass,     bg_tac);
		init_pair(CP_TITLE,          fg_brass,     bg_tac);
		init_pair(CP_LABEL,          fg_olive,     bg_tac);
		init_pair(CP_FIELD_INACTIVE, fg_khaki,     bg_tac);
		init_pair(CP_FIELD_ACTIVE,   bg_tac,       fg_brass);
		init_pair(CP_FROZEN_BADGE,   bg_tac,       fg_sig_orn);
		init_pair(CP_LIVE_BADGE,     bg_tac,       fg_olive);
		init_pair(CP_EDIT_BADGE,     fg_khaki,     fg_sig_orn);
		init_pair(CP_TABLE_HEADER,   fg_brass,     bg_tac);
		init_pair(CP_LOG_ROW,        fg_khaki,     bg_tac);
		init_pair(CP_LOG_ROW_NEW,    fg_khaki,     bg_tac_new);
		init_pair(CP_LOG_SELECTED,   fg_brass,     sel_tac_bg);
		init_pair(CP_LOG_MARKED,     fg_khaki,     fg_sig_orn);
		init_pair(CP_FKEY_NUM,       bg_tac,       fg_olive);
		init_pair(CP_FKEY_LABEL,     fg_khaki,     bg_tac);
		init_pair(CP_STATUS_OK,      fg_brass,     bg_tac);
		init_pair(CP_STATUS_WARN,    fg_khaki,     fg_haz_red);
		init_pair(CP_FLAG_NEW,         fg_haz_red,   bg_tac_new);
		init_pair(CP_FLAG_HANDLED,     fg_olive,     bg_tac);
		init_pair(CP_FLAG_NEW_SEL,     fg_haz_red,   sel_tac_bg);
		init_pair(CP_FLAG_HANDLED_SEL, fg_khaki,     sel_tac_bg);
		init_pair(CP_FLAG_NEW_MRK,     fg_haz_red,   fg_sig_orn);
		init_pair(CP_FLAG_HANDLED_MRK, fg_olive,     fg_sig_orn);
		init_pair(CP_SW_NORMAL,        fg_khaki,     bg_tac);
		init_pair(CP_SW_OK,            fg_olive,     bg_tac);
		init_pair(CP_SW_WARN,          fg_sig_yel,   bg_tac);
		init_pair(CP_SW_BAD,           fg_haz_red,   bg_tac);
		init_pair(CP_SW_SEVERE,        fg_sig_orn,   bg_tac);
		break;
	}

	case 15: { /* 16. Egen profil (Användaranpassat färgschema från editorn) */
		if (!g_custom_theme_init) {
			custom_theme_init_defaults(&g_custom_theme);
			g_custom_theme_init = 1;
		}
		apply_custom_theme_pairs(&g_custom_theme);
		break;
	}
	}

	/* Färgpar för loggradens bakgrundscykling (Standard, Grön, Gul, Röd) –
	 * för THEME_CUSTOM och THEME_DEFAULT (UEI-tema) sätts dessa direkt i apply_custom_theme_pairs(). */
	if (theme_idx != THEME_CUSTOM && theme_idx != THEME_DEFAULT) {
		short c_grn_bg  = (COLORS >= 256) ? 28  : COLOR_GREEN;
		short c_yel_bg  = (COLORS >= 256) ? 178 : COLOR_YELLOW;
		short c_red_bg  = (COLORS >= 256) ? 124 : COLOR_RED;
		short c_grn_sel = (COLORS >= 256) ? 34  : COLOR_GREEN;
		short c_yel_sel = (COLORS >= 256) ? 220 : COLOR_YELLOW;
		short c_red_sel = (COLORS >= 256) ? 160 : COLOR_RED;

		init_pair(CP_LOG_GREEN,        COLOR_BLACK,  c_grn_bg);
		init_pair(CP_LOG_YELLOW,       COLOR_BLACK,  c_yel_bg);
		init_pair(CP_LOG_RED,          COLOR_WHITE,  c_red_bg);

		init_pair(CP_LOG_GREEN_SEL,    COLOR_WHITE,  c_grn_sel);
		init_pair(CP_LOG_YELLOW_SEL,   COLOR_BLACK,  c_yel_sel);
		init_pair(CP_LOG_RED_SEL,      COLOR_YELLOW, c_red_sel);

		init_pair(CP_FLAG_NEW_GRN,     COLOR_RED,    c_grn_bg);
		init_pair(CP_FLAG_HANDLED_GRN, COLOR_BLACK,  c_grn_bg);
		init_pair(CP_FLAG_NEW_YEL,     COLOR_RED,    c_yel_bg);
		init_pair(CP_FLAG_HANDLED_YEL, COLOR_BLACK,  c_yel_bg);
		init_pair(CP_FLAG_NEW_RED,     COLOR_WHITE,  c_red_bg);
		init_pair(CP_FLAG_HANDLED_RED, COLOR_GREEN,  c_red_bg);
	}

	/* Färgpar för radio/CAT- & LAN-indikator i översta statusraden (kontrastanpassad för ljus/mörk topplist) */
	short tb_fg = COLOR_WHITE, tb_bg = COLOR_BLUE;
	pair_content(CP_TOPBAR, &tb_fg, &tb_bg);
	int light_tb = (tb_bg == COLOR_WHITE || tb_bg >= 248 ||
			tb_bg == 187 || tb_bg == 180 || tb_bg == 178 || tb_bg == 230 || tb_bg == 153);
	short cat_on_fg  = light_tb ? ((COLORS >= 256) ? 28  : COLOR_GREEN)
				    : ((COLORS >= 256) ? 46  : COLOR_GREEN);
	short cat_off_fg = light_tb ? ((COLORS >= 256) ? 240 : COLOR_BLACK)
				    : ((COLORS >= 256) ? 245 : COLOR_WHITE);
	if (cat_on_fg == tb_bg) {
		cat_on_fg = (COLORS >= 256) ? 118 : COLOR_YELLOW;
	}
	init_pair(CP_TOPBAR_CAT_ON,  cat_on_fg,  tb_bg);
	init_pair(CP_TOPBAR_CAT_OFF, cat_off_fg, tb_bg);

	bkgd(COLOR_PAIR(CP_MAIN_BG));
}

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

/**
 * @brief Ritar en centrerad förlopps-/statusruta mitt på skärmen under längre operationer.
 */
void draw_progress_modal(const char *title, const char *message)
{
	if (stdscr == NULL || isendwin()) return;
	int box_w = 46;
	int box_h = 5;
	int box_y = (LINES - box_h) / 2;
	int box_x = (COLS - box_w) / 2;
	if (box_y < 0) box_y = 0;
	if (box_x < 0) box_x = 0;

	attron(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	for (int r = 0; r < box_h; ++r) {
		mvhline(box_y + r, box_x, ' ', box_w);
	}
	attroff(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	draw_box_with_title(box_y, box_x, box_h, box_w, title, 1);
	if (message != NULL && message[0] != '\0') {
		char clipped[256];
		utf8_pad_or_clip(clipped, sizeof(clipped), message, box_w - 4, 0);
		size_t clen = strlen(clipped);
		while (clen > 0 && clipped[clen - 1] == ' ') clipped[--clen] = '\0';
		int slen = utf8_display_width(clipped);
		int msg_x = box_x + (box_w - slen) / 2;
		if (msg_x < box_x + 2) msg_x = box_x + 2;
		attron(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
		mvprintw(box_y + 2, msg_x, "%s", clipped);
		attroff(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	}
	refresh();
}

/**
 * @brief Visar en modal bekräftelsedialog inför radering av QSO (lokalt och/eller på QRZ.COM).
 * @param allow_local_only 1 för att erbjuda valet [L] Endast lokalt utöver [J] och [N/Esc].
 * @return Användarens val (CONFIRM_CANCEL, CONFIRM_YES_ALL eller CONFIRM_LOCAL_ONLY).
 */
ConfirmChoice run_delete_confirm_modal(const char *title,
				       const char *line1,
				       const char *line2,
				       int allow_local_only)
{
	if (stdscr == NULL || isendwin()) return CONFIRM_CANCEL;

	const char *prompt = allow_local_only
		? "[J] Radera (+QRZ)   [L] Endast lokalt   [N/Esc] Avbryt"
		: "[J] Ja, radera      [N/Esc] Avbryt";

	int need_w = utf8_display_width(prompt) + 6;
	if (line1) {
		int w1 = utf8_display_width(line1) + 6;
		if (w1 > need_w) need_w = w1;
	}
	if (line2) {
		int w2 = utf8_display_width(line2) + 6;
		if (w2 > need_w) need_w = w2;
	}
	if (need_w < 50) need_w = 50;
	if (need_w > 70) need_w = 70;
	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (need_w <= COLS - 2) ? need_w : (COLS - 2);
		if (box_w < 30) box_w = 30;
		if (box_w > COLS) box_w = COLS;
		int box_h = (line2 && line2[0] != '\0') ? 8 : 7;
		int by = (LINES - box_h) / 2;
		int bx = (COLS - box_w) / 2;
		if (by < 0) by = 0;
		if (bx < 0) bx = 0;

		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h; ++r) {
			mvhline(by + r, bx, ' ', box_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		draw_box_with_title(by, bx, box_h, box_w,
				    (title && title[0]) ? title : "Bekräfta radering", 1);

		if (line1 && line1[0] != '\0') {
			char c1[128];
			utf8_pad_or_clip(c1, sizeof(c1), line1, box_w - 4, 0);
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(by + 2, bx + 2, "%s", c1);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}

		if (line2 && line2[0] != '\0') {
			char c2[128];
			utf8_pad_or_clip(c2, sizeof(c2), line2, box_w - 4, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(by + 3, bx + 2, "%s", c2);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}

		int p_row = by + box_h - 3;
		char cp[128];
		utf8_pad_or_clip(cp, sizeof(cp), prompt, box_w - 4, 0);
		size_t clen = strlen(cp);
		while (clen > 0 && cp[clen - 1] == ' ') cp[--clen] = '\0';
		int pw = utf8_display_width(cp);
		int px = bx + (box_w - pw) / 2;
		if (px < bx + 2) px = bx + 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(p_row, bx + 1, ' ', box_w - 2);
		mvprintw(p_row, px, "%s", cp);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		if (res == ERR) continue;
		if (res == KEY_CODE_YES) {
			if (wch == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
			}
			continue;
		}
		if (wch == 'j' || wch == 'J') {
			return CONFIRM_YES;
		}
		if (allow_local_only && (wch == 'l' || wch == 'L')) {
			return CONFIRM_LOCAL_ONLY;
		}
		if (wch == 'n' || wch == 'N' || wch == 27) {
			return CONFIRM_CANCEL;
		}
	}
}

/**
 * @brief Visar en modal varningsdialog när station.conf har ändrats utanför programmet.
 * @param is_missing 1 om CHECKSUM-rad saknas, 0 om checksumman inte stämmer.
 * @param can_rollback 1 om tidigare backup (.1) finns för rollback.
 * @param note_line Valfri extra statusrad (t.ex. vid upprepad rollback), eller NULL.
 * @return Användarens val (CONFIG_CHOICE_YES, CONFIG_CHOICE_NO eller CONFIG_CHOICE_ROLLBACK).
 */
ConfigCheckChoice run_config_checksum_modal(int is_missing, int can_rollback,
					    const char *note_line)
{
	if (stdscr == NULL || isendwin()) return CONFIG_CHOICE_NO;

	const char *line1 = is_missing
		? "station.conf saknar giltig checksumma (ev. ändrad externt)."
		: "station.conf har ändrats utanför programmet (fel checksumma).";
	const char *line2 = "Vill du använda den här konfigurationsfilen ändå?";
	const char *prompt = can_rollback
		? "[J] Ja, använd   [N] Nej, avsluta   [R] Rollback"
		: "[J] Ja, använd   [N] Nej, avsluta";

	int has_note = (note_line != NULL && note_line[0] != '\0');
	int need_w = utf8_display_width(prompt) + 6;
	int w1 = utf8_display_width(line1) + 6;
	int w2 = utf8_display_width(line2) + 6;
	if (w1 > need_w) need_w = w1;
	if (w2 > need_w) need_w = w2;
	if (has_note) {
		int wn = utf8_display_width(note_line) + 6;
		if (wn > need_w) need_w = wn;
	}
	if (need_w < 54) need_w = 54;
	if (need_w > 76) need_w = 76;

	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (need_w <= COLS - 2) ? need_w : (COLS - 2);
		if (box_w < 34) box_w = 34;
		if (box_w > COLS) box_w = COLS;
		int box_h = has_note ? 9 : 8;
		int by = (LINES - box_h) / 2;
		int bx = (COLS - box_w) / 2;
		if (by < 0) by = 0;
		if (bx < 0) bx = 0;

		erase();
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h; ++r) {
			mvhline(by + r, bx, ' ', box_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		draw_box_with_title(by, bx, box_h, box_w,
				    "Varning: Konfigurationsfilen har ändrats", 1);

		char c1[256];
		utf8_pad_or_clip(c1, sizeof(c1), line1, box_w - 4, 0);
		attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		mvprintw(by + 2, bx + 2, "%s", c1);
		attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

		char c2[256];
		utf8_pad_or_clip(c2, sizeof(c2), line2, box_w - 4, 0);
		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(by + 3, bx + 2, "%s", c2);
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

		if (has_note) {
			char cn[256];
			utf8_pad_or_clip(cn, sizeof(cn), note_line, box_w - 4, 0);
			attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
			mvprintw(by + 4, bx + 2, "%s", cn);
			attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
		}

		int p_row = by + box_h - 3;
		char cp[256];
		utf8_pad_or_clip(cp, sizeof(cp), prompt, box_w - 4, 0);
		size_t clen = strlen(cp);
		while (clen > 0 && cp[clen - 1] == ' ') cp[--clen] = '\0';
		int pw = utf8_display_width(cp);
		int px = bx + (box_w - pw) / 2;
		if (px < bx + 2) px = bx + 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(p_row, bx + 1, ' ', box_w - 2);
		mvprintw(p_row, px, "%s", cp);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		if (res == ERR) continue;
		if (res == KEY_CODE_YES) {
			if (wch == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
			}
			continue;
		}
		if (wch == 'j' || wch == 'J' || wch == 'y' || wch == 'Y') {
			return CONFIG_CHOICE_YES;
		}
		if (can_rollback && (wch == 'r' || wch == 'R')) {
			return CONFIG_CHOICE_ROLLBACK;
		}
		if (wch == 'n' || wch == 'N' || wch == 27 || wch == 'q' || wch == 'Q') {
			return CONFIG_CHOICE_NO;
		}
	}
}

/**
 * @brief Ritar översta statuslisten med programnamn, egen anropssignal, QTH och UTC-klocka.
 * @param st Min stations inställningar.
 */
void draw_top_bar_ex(const StationSettings *st, int display_mode)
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
		if (cat_col + 6 < COLS) {
			int cat_conn = (st != NULL && st->rig.enabled && rig_cat_is_connected());
			attron(COLOR_PAIR(cat_conn ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
			       (cat_conn ? A_BOLD : A_DIM));
			mvprintw(0, cat_col, "●");
			attroff(COLOR_PAIR(cat_conn ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
				(cat_conn ? A_BOLD : A_DIM));
			attron(COLOR_PAIR(CP_TOPBAR));
			mvprintw(0, cat_col + 1, " CAT");
			attroff(COLOR_PAIR(CP_TOPBAR));
			g_main_hb.cat_indicator.y = 0;
			g_main_hb.cat_indicator.x1 = cat_col;
			g_main_hb.cat_indicator.x2 = cat_col + 4;
			after_ver_col = cat_col + 5;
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
	draw_top_bar_ex(st, 0);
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
void draw_stats_box(int top_y, int left_x, int width, const QSOList *log_list)
{
	draw_box_with_title(top_y, left_x, 4, width, "Statistik", 0);

	LogStats stats;
	compute_log_stats(log_list, &stats);

	const char *labels[] = {
		"QSO",
		(width >= 75) ? "Stationer" : "Stat.",
		"DXCC",
		(width >= 75) ? "Lokatorer" : "Lok.",
		"Bandland",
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

/**
 * @brief Returnerar 1 om S-metern/TX-effektmätaren ska visas för aktuellt läge.
 */
int tui_smeter_is_visible(const StationSettings *st, int is_contest)
{
	if (!st || !st->rig.enabled) return 0;
	int mode = st->show_smeter;
	int allowed = (mode == SMETER_MODE_BOTH) ||
		      (mode == SMETER_MODE_DX && !is_contest) ||
		      (mode == SMETER_MODE_CONTEST && is_contest);
	if (!allowed) return 0;
	return rig_cat_has_smeter() ? 1 : 0;
}

/**
 * @brief Returnerar antal extra rader (0 eller 2) som S-metern kräver i inmatningsrutan.
 */
int tui_smeter_extra_rows(const StationSettings *st, int is_contest)
{
	return tui_smeter_is_visible(st, is_contest) ? 2 : 0;
}

/**
 * @brief Styckvis linjär interpolation från dB rel. S9 till kolumnindex [0..bar_w-1] med valbart dB/S-steg (3 eller 6).
 */
int tui_smeter_db_to_col_ex(int db_rel_s9, int db_per_s, int bar_w)
{
	if (bar_w <= 1) return 0;
	int step = (db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
	int min_db = -9 * step;
	int db = db_rel_s9;
	if (db < min_db) db = min_db;
	if (db > RIG_SMETER_MAX_DB) db = RIG_SMETER_MAX_DB;

	/* Exakta tick-kolumner för bred skala (48 kol) resp. kompakt skala (35 kol):
	 *   S0 (-9*step), S9 (0), +10 (+10), +20 (+20), +40 (+40), +60 (+60) */
	double c_s0, c_s9, c_p10, c_p20, c_p40, c_p60;
	if (bar_w >= 48) {
		c_s0  = 0.0;
		c_s9  = 27.0;
		c_p10 = 32.0;
		c_p20 = 37.0;
		c_p40 = 42.0;
		c_p60 = 47.0;
	} else {
		double scale = (double)(bar_w - 1) / 34.0;
		c_s0  = 0.0;
		c_s9  = 18.0 * scale;
		c_p10 = 22.0 * scale;
		c_p20 = 26.0 * scale;
		c_p40 = 30.0 * scale;
		c_p60 = 34.0 * scale;
	}

	double pos = 0.0;
	if (db <= 0) {
		pos = c_s0 + ((double)(db - min_db) / (double)(0 - min_db)) * (c_s9 - c_s0);
	} else if (db <= 10) {
		pos = c_s9 + ((double)db / 10.0) * (c_p10 - c_s9);
	} else if (db <= 20) {
		pos = c_p10 + ((double)(db - 10) / 10.0) * (c_p20 - c_p10);
	} else if (db <= 40) {
		pos = c_p20 + ((double)(db - 20) / 20.0) * (c_p40 - c_p20);
	} else {
		pos = c_p40 + ((double)(db - 40) / 20.0) * (c_p60 - c_p40);
	}

	int col = (int)(pos + 0.5);
	if (col < 0) col = 0;
	if (col >= bar_w) col = bar_w - 1;
	return col;
}

/**
 * @brief Styckvis linjär interpolation från dB rel. S9 (-54..+60 vid 6 dB/S) till kolumnindex [0..bar_w-1].
 */
int tui_smeter_db_to_col(int db_rel_s9, int bar_w)
{
	return tui_smeter_db_to_col_ex(db_rel_s9, RIG_SMETER_DEFAULT_DB_PER_S, bar_w);
}

/**
 * @brief Mappar TX-uteffekt (0..max_w) linjärt till kolumnindex [0..bar_w-1].
 */
int tui_tx_power_to_col(float power_w, float max_w, int bar_w)
{
	if (bar_w <= 1) return 0;
	if (!isfinite(max_w) || max_w <= 0.0f) max_w = 100.0f;
	if (!isfinite(power_w) || power_w <= 0.0f) return 0;
	float frac = power_w / max_w;
	if (frac > 1.0f) frac = 1.0f;
	int col = (int)(frac * (float)(bar_w - 1) + 0.5f);
	if (col < 0) col = 0;
	if (col >= bar_w) col = bar_w - 1;
	return col;
}

/**
 * @brief Formaterar en kort skaletikett för TX-effektmätaren (t.ex. "25", "7.5", "100W", "100%").
 */
static void format_tx_tick_label(float val, int with_unit, int is_pct, char *out, size_t out_sz)
{
	if (!out || out_sz == 0) return;
	const char *unit = with_unit ? (is_pct ? "%" : "W") : "";
	int iv = (int)(val + 0.5f);
	if (fabsf(val - (float)iv) < 0.05f) {
		snprintf(out, out_sz, "%d%s", iv, unit);
	} else {
		snprintf(out, out_sz, "%.1f%s", (double)val, unit);
	}
}

/* Kolumner som reserveras till höger om mätarstapeln för numerisk avläsning
 * ("-120 dBm S9+60" = 14 tecken, "TX 100 W 50 dBm" = 15 tecken). */
#define SMETER_TXT_RESERVE 16

/**
 * @brief Formaterar en TX-avläsningsrad: "TX 100 W 50 dBm" (prefix "TX" eller "  ").
 */
static void format_tx_reading(const char *prefix, float power_w, int is_pct, int txt_avail,
			      char *out, size_t out_sz)
{
	char pw_txt[16];
	rig_cat_format_tx_power_text(power_w, is_pct, pw_txt, sizeof(pw_txt));
	int dbm_ok = 0;
	int dbm = rig_cat_watts_to_dbm(power_w, &dbm_ok);
	if (txt_avail >= 15 && !is_pct) {
		if (dbm_ok) snprintf(out, out_sz, "%s%6s%3d dBm", prefix, pw_txt, dbm);
		else        snprintf(out, out_sz, "%s%6s--- dBm", prefix, pw_txt);
	} else if (txt_avail >= 8) {
		snprintf(out, out_sz, "%s%6s", prefix, pw_txt);
	} else {
		snprintf(out, out_sz, "%*s", txt_avail, pw_txt);
	}
}

/**
 * @brief Ritar 2-raders TX-uteffektsmätare på angiven yta [region_left..region_right] (utan vänsteretikett).
 */
static void draw_tx_power_widget(int y, int region_left, int region_right, const RigSnapshot *snap)
{
	int inner_left = region_left;
	int inner_right = region_right;
	int region_w = inner_right - inner_left + 1;
	if (region_w < 36) return;

	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(y,     inner_left, ' ', region_w);
	mvhline(y + 1, inner_left, ' ', region_w);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	int bar_x = inner_left;
	int reserve_right = SMETER_TXT_RESERVE;
	int avail_bar = inner_right - bar_x - reserve_right;
	int wide = (avail_bar >= 48) ? 1 : 0;
	int bar_w = wide ? 48 : 35;
	if (bar_x + bar_w - 1 > inner_right) {
		bar_w = inner_right - bar_x + 1;
		if (bar_w < 14) return;
	}

	float max_w = (snap->tx_power_max_w > 0.0f) ? snap->tx_power_max_w : 100.0f;
	int is_pct = snap->tx_power_is_pct;
	if (is_pct) max_w = 100.0f;

	/* Rad 1: Skala 0, 25%, 50%, 75%, 100% (t.ex. 0  25  50  75  100W) */
	static const float FRACS[5] = { 0.0f, 0.25f, 0.50f, 0.75f, 1.0f };
	for (int i = 0; i < 5; ++i) {
		char lbl[16];
		format_tx_tick_label(max_w * FRACS[i], (i == 4), is_pct, lbl, sizeof(lbl));
		int llen = (int)strlen(lbl);
		int col = (int)(FRACS[i] * (float)(bar_w - 1) + 0.5f);
		if (i == 4) col = bar_w - llen;
		else if (i > 0) col -= llen / 2;
		if (col < 0) col = 0;
		if (col + llen > bar_w) col = bar_w - llen;
		if (col < 0) continue;

		int pair = (i == 4) ? CP_SW_BAD : CP_LABEL;
		int attr = (i == 4) ? A_BOLD : 0;
		attron(COLOR_PAIR(pair) | attr);
		mvprintw(y, bar_x + col, "%s", lbl);
		attroff(COLOR_PAIR(pair) | attr);
	}

	/* Rad 2: Realtidsstapel (█/░) + kvarhängande PEP peak-hold-markör (┃) */
	float cur_w = (snap->tx_power_w > 0.0f) ? snap->tx_power_w : 0.0f;
	float peak_w = (snap->tx_power_peak_w > cur_w) ? snap->tx_power_peak_w : cur_w;
	int cur_col  = tui_tx_power_to_col(cur_w, max_w, bar_w);
	int peak_col = tui_tx_power_to_col(peak_w, max_w, bar_w);
	int p50_col  = tui_tx_power_to_col(max_w * 0.50f, max_w, bar_w);
	int p85_col  = tui_tx_power_to_col(max_w * 0.85f, max_w, bar_w);

	for (int c = 0; c < bar_w; ++c) {
		int is_filled = (cur_w > 0.05f && c <= cur_col);
		int is_peak   = (peak_w > 0.05f &&
				 (peak_col > cur_col || cur_w <= 0.05f) &&
				 c == peak_col);

		if (is_peak) {
			int p_pair = (c > p85_col) ? CP_SW_BAD :
				     (c > p50_col) ? CP_SW_WARN : CP_TITLE;
			attron(COLOR_PAIR(p_pair) | A_BOLD);
			mvaddstr(y + 1, bar_x + c, "\xE2\x94\x83"); /* ┃ U+2503 */
			attroff(COLOR_PAIR(p_pair) | A_BOLD);
		} else if (is_filled) {
			int f_pair = (c > p85_col) ? CP_SW_BAD :
				     (c > p50_col) ? CP_SW_WARN : CP_SW_OK;
			int f_attr = (c > p85_col) ? A_BOLD : 0;
			attron(COLOR_PAIR(f_pair) | f_attr);
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x88"); /* █ U+2588 */
			attroff(COLOR_PAIR(f_pair) | f_attr);
		} else {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x91"); /* ░ U+2591 */
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	}

	/* Numerisk uteffekt till höger: TX + realtid på rad 1, peak på rad 2 (W/% och dBm exakt ovanför varandra) */
	int txt_x = bar_x + bar_w + (wide ? 2 : 1);
	int txt_avail = inner_right - txt_x + 1;
	if (txt_avail >= 4) {
		char tx_line[32], pk_line[32];
		format_tx_reading("TX", cur_w,  is_pct, txt_avail, tx_line, sizeof(tx_line));
		format_tx_reading("  ", peak_w, is_pct, txt_avail, pk_line, sizeof(pk_line));

		attron(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
		mvprintw(y, txt_x, "%-*.*s", txt_avail, txt_avail, tx_line);
		attroff(COLOR_PAIR(CP_SW_BAD) | A_BOLD);

		attron(COLOR_PAIR(CP_TITLE));
		mvprintw(y + 1, txt_x, "%-*.*s", txt_avail, txt_avail, pk_line);
		attroff(COLOR_PAIR(CP_TITLE));
	}
}

/**
 * @brief Ritar 2-raders S-meter (eller TX-effektmätare under PTT) på ytan [region_left..region_right] utan etikett.
 */
static void draw_smeter_widget_region(int y, int region_left, int region_right, const RigSnapshot *snap)
{
	if (!snap) return;
	if (snap->tx_active && snap->tx_power_supported && snap->tx_power_valid) {
		draw_tx_power_widget(y, region_left, region_right, snap);
		return;
	}
	if (!snap->smeter_supported || !snap->smeter_valid) return;
	int inner_left = region_left;
	int inner_right = region_right;
	int region_w = inner_right - inner_left + 1;
	if (region_w < 36) return;

	/* Rensa båda raderna med bakgrundsfärg */
	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(y,     inner_left, ' ', region_w);
	mvhline(y + 1, inner_left, ' ', region_w);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	int bar_x = inner_left;
	int reserve_right = SMETER_TXT_RESERVE;
	int avail_bar = inner_right - bar_x - reserve_right;
	int wide = (avail_bar >= 48) ? 1 : 0;
	int bar_w = wide ? 48 : 35;
	if (bar_x + bar_w - 1 > inner_right) {
		bar_w = inner_right - bar_x + 1;
		if (bar_w < 14) return;
	}

	/* Rad 1: Skala 0..9 samt röda +10, +20, +40, +60 */
	const char *scale_s0_s9 = wide ? "0  1  2  3  4  5  6  7  8  9" :
					 "0 1 2 3 4 5 6 7 8 9";
	const char *scale_over  = wide ? "  +10  +20  +40  +60" :
					 " +10 +20 +40 +60";
	int s0_s9_len = (int)strlen(scale_s0_s9);
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(y, bar_x, "%.*s", bar_w, scale_s0_s9);
	attroff(COLOR_PAIR(CP_LABEL));
	if (bar_w > s0_s9_len) {
		attron(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
		mvprintw(y, bar_x + s0_s9_len, "%.*s", bar_w - s0_s9_len, scale_over);
		attroff(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
	}

	/* Rad 2: Realtidsstapel (█/░) + kvarhängande peak-hold-markör (┃) + brusgolvsmarkör (│) */
	int db_per_s = (snap->smeter_db_per_s == 3) ? 3 : RIG_SMETER_DEFAULT_DB_PER_S;
	int min_db   = -9 * db_per_s;
	int s7_db    = -2 * db_per_s;
	int cur_db   = snap->smeter_db;      /* Ofiltrerad realtid för visaren */
	int avg_db   = snap->smeter_avg_db;  /* 5-punkters medelvärde för sifferavläsningen */
	int peak_db  = snap->smeter_peak_db;
	if (peak_db < cur_db) peak_db = cur_db;

	int floor_db = snap->smeter_floor_valid ? snap->smeter_floor_db : min_db;

	int cur_col  = tui_smeter_db_to_col_ex(cur_db, db_per_s, bar_w);
	int peak_col = tui_smeter_db_to_col_ex(peak_db, db_per_s, bar_w);
	int floor_col = tui_smeter_db_to_col_ex(floor_db, db_per_s, bar_w);
	int s7_col   = tui_smeter_db_to_col_ex(s7_db, db_per_s, bar_w);
	int s9_col   = tui_smeter_db_to_col_ex(0, db_per_s, bar_w);

	for (int c = 0; c < bar_w; ++c) {
		int is_filled = (cur_db > min_db && c <= cur_col);
		int is_peak   = (peak_db > min_db &&
				 (peak_col > cur_col || cur_db <= min_db) &&
				 c == peak_col);
		int is_floor  = (!is_peak && floor_db > min_db && c == floor_col);

		if (is_floor) {
			/* Brusgolv: lägsta nivå senaste 30 s, tunn ljus markör som bryter den fyllda stapeln */
			int fl_attr = A_BOLD;
			attron(COLOR_PAIR(CP_LABEL) | fl_attr);
			mvaddstr(y + 1, bar_x + c, "\xE2\x94\x82"); /* │ U+2502 */
			attroff(COLOR_PAIR(CP_LABEL) | fl_attr);
		} else if (is_peak) {
			int p_pair = (c > s9_col) ? CP_SW_BAD :
				     (c > s7_col) ? CP_SW_WARN : CP_TITLE;
			attron(COLOR_PAIR(p_pair) | A_BOLD);
			mvaddstr(y + 1, bar_x + c, "\xE2\x94\x83"); /* ┃ U+2503 */
			attroff(COLOR_PAIR(p_pair) | A_BOLD);
		} else if (is_filled) {
			int f_pair = (c > s9_col) ? CP_SW_BAD :
				     (c > s7_col) ? CP_SW_WARN : CP_SW_OK;
			int f_attr = (c > s9_col) ? A_BOLD : 0;
			attron(COLOR_PAIR(f_pair) | f_attr);
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x88"); /* █ U+2588 */
			attroff(COLOR_PAIR(f_pair) | f_attr);
		} else {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvaddstr(y + 1, bar_x + c, "\xE2\x96\x91"); /* ░ U+2591 */
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	}

	/* Numerisk avläsning i dBm + S-enhet till höger om mätaren (5x medel på rad 1, peak på rad 2, exakt ovanför varandra) */
	int txt_x = bar_x + bar_w + (wide ? 2 : 1);
	int txt_avail = inner_right - txt_x + 1;
	if (txt_avail >= 7) {
		int s9_ref = (snap->smeter_s9_ref_dbm >= -120 && snap->smeter_s9_ref_dbm <= -40) ?
			     snap->smeter_s9_ref_dbm : RIG_SMETER_IARU_S9_HF_DBM;
		int compact = (txt_avail < 8 || (txt_avail >= 13 && txt_avail < 14)) ? 1 : 0;
		int with_s  = (txt_avail >= 13) ? 1 : 0;
		char cur_txt[24], peak_txt[24];
		if (with_s) {
			rig_cat_format_smeter_dbm_s(avg_db,  s9_ref, db_per_s, compact, cur_txt,  sizeof(cur_txt));
			rig_cat_format_smeter_dbm_s(peak_db, s9_ref, db_per_s, compact, peak_txt, sizeof(peak_txt));
		} else {
			rig_cat_format_smeter_dbm(avg_db,  s9_ref, compact, cur_txt,  sizeof(cur_txt));
			rig_cat_format_smeter_dbm(peak_db, s9_ref, compact, peak_txt, sizeof(peak_txt));
		}

		int cur_pair = (avg_db > 0) ? CP_SW_BAD :
			       (avg_db > s7_db) ? CP_SW_WARN : CP_SW_OK;
		attron(COLOR_PAIR(cur_pair) | A_BOLD);
		mvprintw(y, txt_x, "%-*.*s", txt_avail, txt_avail, cur_txt);
		attroff(COLOR_PAIR(cur_pair) | A_BOLD);

		attron(COLOR_PAIR(CP_TITLE));
		mvprintw(y + 1, txt_x, "%-*.*s", txt_avail, txt_avail, peak_txt);
		attroff(COLOR_PAIR(CP_TITLE));
	}
}

/**
 * @brief Ritar 2-raders S-meter / TX-effektmätare vänsterställd nederst i inmatningsrutan.
 */
static void draw_smeter_widget(int y, int main_x, int main_w, const RigSnapshot *snap)
{
	int inner_left = main_x + 2;
	int inner_right = main_x + main_w - 2;
	draw_smeter_widget_region(y, inner_left, inner_right, snap);
}

/**
 * @brief Beräknar tillgängligt antal synliga rader för logglistan.
 * Om fönstret har minst 30 rader och statistikrutan är aktiverad visas statistikrutan (4 rader).
 * Om fönstret har minst 25 rader visas rymdvädersrutan (4 rader).
 * Vid färre än 25 rader döljs båda rutorna så att loggraderna och inmatningen får full höjd.
 * @param st Stationsinställningar (eller NULL för standard).
 * @return Antal synliga rader i loggen.
 */
int get_avail_log_rows_ex(const StationSettings *st, int is_contest)
{
	int show_stats = (st == NULL || st->show_stats);
	int stats_reserved;
	int smeter_rows;
	int sw_reserved;
	if (is_contest) {
		stats_reserved = (LINES >= 24) ? 4 : 0;
		smeter_rows    = tui_smeter_extra_rows(st, 1);
		sw_reserved    = 0;
	} else {
		stats_reserved = (show_stats && LINES >= 30) ? 4 : 0;
		smeter_rows    = tui_smeter_extra_rows(st, 0);
		int show_sw    = (st == NULL || st->show_space_weather);
		sw_reserved    = (show_sw && LINES >= 25) ? 4 : 0;
	}
	int top_reserved = 1 + stats_reserved + 6 + smeter_rows;
	int bot_reserved = 1;
	int log_h = LINES - top_reserved - bot_reserved - sw_reserved;
	int avail = log_h - 3;
	return (avail > 0) ? avail : 1;
}

int get_avail_log_rows(const StationSettings *st)
{
	return get_avail_log_rows_ex(st, 0);
}

int get_avail_log_rows_display(const StationSettings *st, int is_contest)
{
	(void)st;
	(void)is_contest;
	int stats_reserved = (LINES >= 24) ? 4 : 0;
	int sw_reserved    = (LINES >= 25) ? 4 : 0;
	int top_reserved   = 1 + stats_reserved;
	int bot_reserved   = 1;
	int log_h          = LINES - top_reserved - bot_reserved - sw_reserved;
	int avail          = log_h - 3;
	return (avail > 0) ? avail : 1;
}

void display_highlight_clear(DisplayHighlightTracker *tr)
{
	if (!tr) return;
	memset(tr, 0, sizeof(*tr));
}

void display_highlight_prune(DisplayHighlightTracker *tr, int64_t now_ms)
{
	if (!tr || tr->count <= 0) return;
	int dst = 0;
	for (int i = 0; i < tr->count && i < DISPLAY_RECENT_MAX; ++i) {
		if (tr->entries[i].expires_ms > now_ms) {
			if (dst != i) tr->entries[dst] = tr->entries[i];
			dst++;
		}
	}
	tr->count = dst;
}

void display_highlight_add(DisplayHighlightTracker *tr, const char *sync_uuid,
			   int64_t qso_id, int64_t now_ms, int64_t duration_ms)
{
	if (!tr || duration_ms <= 0) return;
	if ((!sync_uuid || sync_uuid[0] == '\0') && qso_id <= 0) return;

	display_highlight_prune(tr, now_ms);

	int64_t exp = now_ms + duration_ms;
	for (int i = 0; i < tr->count; ++i) {
		int match_uuid = (sync_uuid && sync_uuid[0] != '\0' &&
				  tr->entries[i].uuid[0] != '\0' &&
				  strcmp(tr->entries[i].uuid, sync_uuid) == 0);
		int match_id   = (qso_id > 0 && tr->entries[i].id == qso_id);
		if (match_uuid || match_id) {
			if (sync_uuid && sync_uuid[0] != '\0') {
				copy_str(tr->entries[i].uuid, sizeof(tr->entries[i].uuid), sync_uuid);
			}
			if (qso_id > 0) tr->entries[i].id = qso_id;
			if (exp > tr->entries[i].expires_ms) tr->entries[i].expires_ms = exp;
			return;
		}
	}

	int slot = tr->count;
	if (slot >= DISPLAY_RECENT_MAX) {
		/* Byt ut äldsta posten (tidigast utgångstid) */
		slot = 0;
		for (int i = 1; i < DISPLAY_RECENT_MAX; ++i) {
			if (tr->entries[i].expires_ms < tr->entries[slot].expires_ms) {
				slot = i;
			}
		}
	} else {
		tr->count++;
	}
	memset(&tr->entries[slot], 0, sizeof(tr->entries[slot]));
	if (sync_uuid && sync_uuid[0] != '\0') {
		copy_str(tr->entries[slot].uuid, sizeof(tr->entries[slot].uuid), sync_uuid);
	}
	tr->entries[slot].id = qso_id;
	tr->entries[slot].expires_ms = exp;
}

int display_highlight_is_active(const DisplayHighlightTracker *tr,
				const QSO *qso, int64_t now_ms)
{
	if (!tr || !qso || tr->count <= 0) return 0;
	for (int i = 0; i < tr->count && i < DISPLAY_RECENT_MAX; ++i) {
		if (tr->entries[i].expires_ms <= now_ms) continue;
		if (qso->sync_uuid[0] != '\0' && tr->entries[i].uuid[0] != '\0' &&
		    strcmp(tr->entries[i].uuid, qso->sync_uuid) == 0) {
			return 1;
		}
		if (qso->id > 0 && tr->entries[i].id > 0 && tr->entries[i].id == qso->id) {
			return 1;
		}
	}
	return 0;
}

/**
 * @brief Bygger en filtrerad array med index för loggrader som matchar sökfilter eller aktiv anropssignal.
 * @param log_list Logglistan.
 * @param search_filter Söktext.
 * @param indices_out Array som fylls med matchande index.
 * @param max_out Maxstorlek på indices_out.
 * @return Antal matchande rader.
 */
int build_filtered_indices(const QSOList *log_list, const char *search_filter,
			   int *indices_out, int max_out)
{
	int count = 0;
	if (log_list == NULL || indices_out == NULL || max_out <= 0) return 0;

	for (int i = (int)log_list->count - 1; i >= 0 && count < max_out; --i) {
		if (search_filter == NULL || search_filter[0] == '\0') {
			indices_out[count++] = i;
		} else {
			const QSO *q = &log_list->items[i];
			if (utf8_contains_ci(q->call, search_filter) ||
			    utf8_contains_ci(q->name, search_filter) ||
			    utf8_contains_ci(q->qth, search_filter) ||
			    utf8_contains_ci(q->gridsquare, search_filter) ||
			    utf8_contains_ci(q->comment, search_filter) ||
			    utf8_contains_ci(q->band, search_filter) ||
			    utf8_contains_ci(q->mode, search_filter)) {
				indices_out[count++] = i;
			}
		}
	}
	return count;
}

/**
 * @brief Ritar ett högerställt etiketterat inmatningsfält med markörposition och rullning.
 */
void draw_field_aligned(int row, int colon_col, const char *label, const char *val,
			int width, int is_active, int cursor_pos,
			int *cur_y, int *cur_x)
{
	int lbl_attr = is_active ? (COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD) : COLOR_PAIR(CP_LABEL);
	attron(lbl_attr);
	int llen = utf8_display_width(label);
	mvprintw(row, colon_col - llen, "%s:", label);
	attroff(lbl_attr);

	int val_col = colon_col + 2;
	int color = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr  = is_active ? A_BOLD : 0;

	attron(COLOR_PAIR(color) | attr);
	for (int i = 0; i < width; ++i) {
		mvaddch(row, val_col + i, ' ');
	}

	int val_w = utf8_display_width(val);
	if (cursor_pos < 0) cursor_pos = 0;
	if (cursor_pos > val_w) cursor_pos = val_w;

	int scroll_chars = 0;
	if (is_active && cursor_pos >= width) {
		scroll_chars = cursor_pos - width + 1;
	} else if (!is_active && val_w > width) {
		scroll_chars = val_w - width;
	}

	size_t start_byte = utf8_char_to_byte(val, scroll_chars);
	size_t end_byte   = utf8_char_to_byte(val, scroll_chars + width);
	mvprintw(row, val_col, "%.*s", (int)(end_byte - start_byte), val + start_byte);
	attroff(COLOR_PAIR(color) | attr);

	if (is_active) {
		int c_offset = cursor_pos - scroll_chars;
		if (c_offset < 0) c_offset = 0;
		if (c_offset >= width) c_offset = width - 1;

		attron(COLOR_PAIR(color) | A_BOLD | A_UNDERLINE);
		if (cursor_pos < val_w) {
			size_t cb_start = utf8_char_to_byte(val, cursor_pos);
			size_t cb_end   = utf8_char_to_byte(val, cursor_pos + 1);
			mvprintw(row, val_col + c_offset, "%.*s", (int)(cb_end - cb_start), val + cb_start);
		} else {
			mvaddch(row, val_col + c_offset, ' ');
		}
		attroff(COLOR_PAIR(color) | A_BOLD | A_UNDERLINE);

		if (cur_y) *cur_y = row;
		if (cur_x) *cur_x = val_col + c_offset;
	}
}

/**
 * @brief Ritar det anpassade bandvalsfältet.
 */
void draw_band_selector_aligned(int row, int colon_col, const char *val,
				int is_active, int band_selecting,
				int *cur_y, int *cur_x)
{
	int lbl_attr = is_active ? (COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD) : COLOR_PAIR(CP_LABEL);
	attron(lbl_attr);
	int llen = utf8_display_width("Band");
	mvprintw(row, colon_col - llen, "Band:");
	attroff(lbl_attr);

	int val_col = colon_col + 2;
	int width = 8;

	char formatted[16];
	format_band_display(val, formatted, sizeof(formatted));

	int color = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr  = is_active ? A_BOLD : 0;
	if (band_selecting) {
		attr |= A_REVERSE;
	}

	attron(COLOR_PAIR(color) | attr);
	for (int i = 0; i < width; ++i) {
		mvaddch(row, val_col + i, ' ');
	}
	mvprintw(row, val_col, "%-8s", formatted);
	attroff(COLOR_PAIR(color) | attr);

	if (is_active) {
		*cur_y = row;
		*cur_x = val_col;
	}
}

/**
 * @brief Ritar den nedersta funktionsknappsraden (F1..F12) beroende på aktivt fokusläge.
 */
void draw_bottom_fkey_bar(int mode_type, FocusMode focus_mode, const char *search_filter, int show_cluster)
{
	int y = LINES - 1;
	attron(COLOR_PAIR(CP_TOPBAR));
	mvhline(y, 0, ' ', COLS);
	attroff(COLOR_PAIR(CP_TOPBAR));

	typedef struct {
		const char *fkey;
		const char *label;
		int key_code;
	} FKeyItem;

	FKeyItem items[16];
	int count = 0;

	if (mode_type == 1) {
		items[count++] = (FKeyItem){"Enter", "Välj/Ändra", '\n'};
		items[count++] = (FKeyItem){"F9",    "Hjälp",      KEY_F(9)};
		items[count++] = (FKeyItem){"F12",   "Spara",      KEY_F(12)};
		items[count++] = (FKeyItem){"Esc",   "Stäng",      27};
	} else if (mode_type == 2) {
		items[count++] = (FKeyItem){"^V",    "Normal",     22};
		items[count++] = (FKeyItem){"F3",    (search_filter && search_filter[0]) ? "Sök*" : "Sök", KEY_F(3)};
		if (search_filter && search_filter[0]) {
			items[count++] = (FKeyItem){"Esc", "Återställ", 27};
		}
		items[count++] = (FKeyItem){"F6",    "Noter",      KEY_F(6)};
		items[count++] = (FKeyItem){"^A",    (COLS >= 88) ? "Statistik" : "Stat", 1};
		items[count++] = (FKeyItem){"Pilar", "Bläddra",    ERR};
		items[count++] = (FKeyItem){"F9",    "Hjälp",      KEY_F(9)};
		items[count++] = (FKeyItem){"F10",   (COLS >= 88) ? "Avsluta" : "Avsl", KEY_F(10)};
		items[count++] = (FKeyItem){"F12",   (COLS >= 88) ? "Inställn." : "Inst", KEY_F(12)};
	} else {
		if (focus_mode == FOCUS_CLUSTER) {
			items[count++] = (FKeyItem){"Enter", "Välj",     '\n'};
			items[count++] = (FKeyItem){"Esc",   "Tillbaka", 27};
			items[count++] = (FKeyItem){"^K",    "Växla",    11};
			items[count++] = (FKeyItem){"Pilar", "Bläddra",  ERR};
			items[count++] = (FKeyItem){"F1",    "Kluster*", KEY_F(1)};
			items[count++] = (FKeyItem){"^B",    "Band",     2};
			items[count++] = (FKeyItem){"^S",    "Spotta",   19};
			items[count++] = (FKeyItem){"F12",   (COLS >= 92) ? "Inställn." : "Inst", KEY_F(12)};
		} else if (focus_mode == FOCUS_LOG) {
			items[count++] = (FKeyItem){"F1",    show_cluster ? "Kluster*" : "Kluster", KEY_F(1)};
			if (show_cluster) items[count++] = (FKeyItem){"^K", "Kluster", 11};
			items[count++] = (FKeyItem){"Esc",   (search_filter && search_filter[0]) ? "Återställ" : "Rensa", 27};
			items[count++] = (FKeyItem){"Enter", "Redigera", '\n'};
			items[count++] = (FKeyItem){"^L",    "QRZ",      12};
			items[count++] = (FKeyItem){"F4",    "Fokus",    KEY_F(4)};
			items[count++] = (FKeyItem){"F5",    "Hant/Ny",  KEY_F(5)};
			items[count++] = (FKeyItem){"F6",    "Noter",    KEY_F(6)};
			items[count++] = (FKeyItem){"F7",    "Alla hant.", KEY_F(7)};
			items[count++] = (FKeyItem){"F8",    "Radera",   KEY_F(8)};
			items[count++] = (FKeyItem){"F12",   "Inställn.", KEY_F(12)};
		} else {
			items[count++] = (FKeyItem){"F1",  show_cluster ? "Kluster*" : "Kluster", KEY_F(1)};
			if (show_cluster) items[count++] = (FKeyItem){"^K", "Kluster", 11};
			items[count++] = (FKeyItem){"Esc", (search_filter && search_filter[0]) ? "Återställ" : "Rensa", 27};
			items[count++] = (FKeyItem){"F2",  (COLS >= 92) ? "Klocka" : "UTC", KEY_F(2)};
			items[count++] = (FKeyItem){"^L",  "QRZ",      12};
			items[count++] = (FKeyItem){"F3",  (search_filter && search_filter[0]) ? "Sök*" : "Sök", KEY_F(3)};
			items[count++] = (FKeyItem){"F4",  "Logg",     KEY_F(4)};
			items[count++] = (FKeyItem){"F5",  (COLS >= 92) ? "Uppslag" : "Uppsl", KEY_F(5)};
			items[count++] = (FKeyItem){"F6",  "Noter",    KEY_F(6)};
			items[count++] = (FKeyItem){"F7",  "QRB",      KEY_F(7)};
			items[count++] = (FKeyItem){"^A",  (COLS >= 98) ? "Statistik" : "Stat", 1};
			items[count++] = (FKeyItem){"F9",  "Hjälp",    KEY_F(9)};
			items[count++] = (FKeyItem){"F10", (COLS >= 92) ? "Avsluta" : "Avsl", KEY_F(10)};
			if (show_cluster) {
				items[count++] = (FKeyItem){"^B", "Band",   2};
				items[count++] = (FKeyItem){"^S", "Spotta", 19};
			}
			items[count++] = (FKeyItem){"F12", (COLS >= 92) ? "Inställn." : "Inst", KEY_F(12)};
		}
	}

	g_fkey_hit_count = 0;
	g_fkey_hit_y = y;

	int col = 0;
	for (int i = 0; i < count; ++i) {
		int klen = (int)strlen(items[i].fkey);
		int llen = utf8_display_width(items[i].label);
		if (col + klen + llen > COLS) break;

		int start_col = col;

		attron(COLOR_PAIR(CP_FKEY_NUM) | A_BOLD);
		mvprintw(y, col, "%s", items[i].fkey);
		attroff(COLOR_PAIR(CP_FKEY_NUM) | A_BOLD);
		col += klen;

		attron(COLOR_PAIR(CP_FKEY_LABEL));
		mvprintw(y, col, "%s", items[i].label);
		attroff(COLOR_PAIR(CP_FKEY_LABEL));
		col += llen;

		if (items[i].key_code != ERR && g_fkey_hit_count < UI_MAX_FKEY_HITS) {
			g_fkey_hits[g_fkey_hit_count].x1 = start_col;
			g_fkey_hits[g_fkey_hit_count].x2 = col - 1;
			g_fkey_hits[g_fkey_hit_count].key_code = items[i].key_code;
			g_fkey_hit_count++;
		}

		if (col < COLS) {
			mvaddch(y, col++, ' ');
		}
	}
}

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
 * @brief Ritar den inramade rymdvädersrutan under loggraderna med data från https://hf.avitec.se.
 * Fälten är alignade på kolon så att etiketterna linjerar lodrätt mellan rad 1 och rad 2.
 * Visar K-index (K/Kp), MUF, LUF, CME på rad 1 samt Solfackla, Solvind, Norrsken på rad 2.
 * Tiden då rymdvädret senast hämtades visas högerställt i rutans titelrad.
 * @param top_y Översta raden för rutan.
 * @param left_x Vänster startkolumn.
 * @param width Rutans bredd.
 */
void draw_space_weather_box(int top_y, int left_x, int width)
{
	draw_box_with_title(top_y, left_x, 4, width, "Rymdväder (hf.avitec.se)", 0);

	SpaceWeatherData sw;
	space_weather_get_data(&sw);

	/* Tidsstämpel för senaste uppdatering högerställt i rutans titelrad */
	if (sw.updated_time[0] != '\0') {
		char time_str[64];
		snprintf(time_str, sizeof(time_str), " (kl %s) ", sw.updated_time);
		int tlen = utf8_display_width(time_str);
		int tx = left_x + (width - 1) - tlen;
		if (tx > left_x + 30) {
			attron(COLOR_PAIR(CP_TITLE));
			mvprintw(top_y, tx, "%s", time_str);
			attroff(COLOR_PAIR(CP_TITLE));
		}
	}

	/* Beräkna kolumnpositioner för kolon anpassade efter rutans bredd */
	int right_lim = left_x + width - 1;
	int show_col3 = (width >= 74);
	int colon0 = left_x + 11;
	int colon1 = left_x + (show_col3 ? (width * 31 / 100) : (width * 41 / 100));
	int colon2 = left_x + (show_col3 ? (width * 54 / 100) : (width * 74 / 100));
	int colon3 = left_x + (width * 77 / 100);

	int max0 = (colon1 - 8) - (colon0 + 2);
	int max1 = (colon2 - 9) - (colon1 + 2);
	int max2 = show_col3 ? ((colon3 - 8) - (colon2 + 2)) : (right_lim - (colon2 + 2));
	int max3 = right_lim - (colon3 + 2);
	if (max0 < 4) max0 = 4;
	if (max1 < 4) max1 = 4;
	if (max2 < 4) max2 = 4;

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
	print_sw_field(r2, colon0, max0, "Solfackla", sw.solfackla, sw_tone_to_color_pair(sw.solfackla_tone));
	print_sw_field(r2, colon1, max1, "Solvind", sw.solvind, sw_tone_to_color_pair(sw.solvind_tone));
	print_sw_field(r2, colon2, max2, "Norrsken", sw.norrsken, sw_tone_to_color_pair(sw.norrsken_tone));
	if (show_col3 && max3 >= 2) {
		print_sw_field(r2, colon3, max3, "DX/NVIS", sw.dx_nvis, sw_tone_to_color_pair(sw.dx_nvis_tone));
	}
}

/**
 * @brief Beräknar kolumnplaceringar och bredder för loggtabellen baserat på terminalens bredd.
 * QRB döljs före QTH vid minskande bredd, QTH kvarstår ned till 80 kolumner,
 * och QSO-nummerkolumnen tas bort vid < 90 kolumner.
 * @param total_cols Fönsterbredd (COLS).
 * @param layout Utdatapekare till LogColumnLayout-struktur.
 */
void calculate_log_column_layout(int total_cols, LogColumnLayout *layout)
{
	if (!layout) return;
	memset(layout, 0, sizeof(*layout));

	layout->show_qso_num = (total_cols >= 90) ? 1 : 0;

	int max_col = total_cols - 3;

	const int base_rst  = 11; /* Utökade signalrapporter (t.ex. '59+10/59+25') */
	const int base_name = 14;
	const int base_qth  = 13;
	const int min_qth   = 10;
	const int max_qth   = 30;
	const int base_qrb  = 6;  /* Siffra utan 'km' */
	const int base_quj  = 5;  /* Bäring i grader (t.ex. ' 145°') */
	const int base_loc  = 8;
	const int base_dxcc = 16;

	layout->w_rst = base_rst;
	layout->col_ny = 2;

	if (layout->show_qso_num) {
		layout->col_num  = 5;
		layout->col_date = 11;
		layout->col_time = 18;
		layout->col_call = 23;
		layout->col_freq = 34;
		layout->col_band = 43;
		layout->col_mode = 50;
		layout->col_rst  = 55;
		layout->col_name = layout->col_rst + layout->w_rst + 1;
	} else {
		layout->col_num  = 0;
		layout->col_date = 5;
		layout->col_time = 12;
		layout->col_call = 17;
		layout->col_freq = 28;
		layout->col_band = 37;
		layout->col_mode = 44;
		layout->col_rst  = 49;
		layout->col_name = layout->col_rst + layout->w_rst + 1;
	}

	int col_name = layout->col_name;
	int avail_total = max_col - col_name + 1;

	if (max_col >= col_name + 66) {
		/* Full bredd: Alla kolumner visas (Namn, QTH, QRB, QUJ, Lokator, DXCC + ev. OP) */
		const int base_op = 8;
		layout->w_dxcc = base_dxcc;
		layout->w_loc = base_loc;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		int extra = max_col - (col_name + 66);
		if (extra >= base_op + 1) {
			layout->w_op = base_op;
			extra -= (base_op + 1);
		}
		int qth_extra = (extra > (max_qth - base_qth)) ? (max_qth - base_qth) : extra;
		layout->w_qth = base_qth + qth_extra;
		int rem = extra - qth_extra;
		if (rem > 0) {
			int name_extra = (rem > 6) ? 6 : rem;
			layout->w_name += name_extra;
		}
		layout->col_qth  = col_name + layout->w_name + 1;
		layout->col_qrb  = layout->col_qth + layout->w_qth + 1;
		layout->col_quj  = layout->col_qrb + layout->w_qrb + 1;
		layout->col_loc  = layout->col_quj + layout->w_quj + 1;
		layout->col_dxcc = layout->col_loc + layout->w_loc + 1;
		if (layout->w_op > 0) {
			layout->col_op = layout->col_dxcc + layout->w_dxcc + 1;
		}
	} else if (max_col >= col_name + 49) {
		/* DXCC döljs först: Namn, QTH, QRB, QUJ, Lokator visas */
		layout->w_dxcc = 0;
		layout->w_loc = base_loc;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		int extra = max_col - (col_name + 49);
		layout->w_qth = base_qth + extra;
		if (layout->w_qth > max_qth) layout->w_qth = max_qth;
		layout->col_qth = col_name + layout->w_name + 1;
		layout->col_qrb = layout->col_qth + layout->w_qth + 1;
		layout->col_quj = layout->col_qrb + layout->w_qrb + 1;
		layout->col_loc = layout->col_quj + layout->w_quj + 1;
	} else if (max_col >= col_name + 41) {
		/* Lokator döljs därefter: Namn, QTH (>= 13), QRB, QUJ visas */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		int extra = max_col - (col_name + 41);
		layout->w_qth = base_qth + extra;
		if (layout->w_qth > max_qth) layout->w_qth = max_qth;
		layout->col_qth = col_name + layout->w_name + 1;
		layout->col_qrb = layout->col_qth + layout->w_qth + 1;
		layout->col_quj = layout->col_qrb + layout->w_qrb + 1;
	} else if (max_col >= col_name + 38) {
		/* Lokator döljs, QTH minskas mot 10 tecken, QRB och QUJ visas fortfarande */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		layout->w_qth = max_col - (col_name + base_name + 1 + base_qrb + 1 + base_quj + 1);
		if (layout->w_qth < min_qth) layout->w_qth = min_qth;
		if (layout->w_qth > max_qth) layout->w_qth = max_qth;
		layout->col_qth = col_name + layout->w_name + 1;
		layout->col_qrb = layout->col_qth + layout->w_qth + 1;
		layout->col_quj = layout->col_qrb + layout->w_qrb + 1;
	} else if (total_cols >= 80) {
		/* QRB och QUJ döljs samtidigt FÖRE QTH. QTH förblir synlig så länge total_cols >= 80 */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = 0;
		layout->w_qrb = 0;
		if (avail_total >= base_name + 1 + min_qth) {
			layout->w_name = base_name;
			int qth_space = avail_total - (base_name + 1);
			if (qth_space > max_qth) qth_space = max_qth;
			if (qth_space < min_qth) qth_space = min_qth;
			layout->w_qth = qth_space;
			layout->col_qth = col_name + layout->w_name + 1;
		} else {
			layout->w_qth = min_qth;
			layout->w_name = avail_total - (min_qth + 1);
			if (layout->w_name < 3) layout->w_name = 3;
			layout->col_qth = col_name + layout->w_name + 1;
		}
	} else if (max_col >= col_name + 3) {
		/* Vid < 80 kolumner döljs QTH helt; endast Namn visas */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = 0;
		layout->w_qrb = 0;
		layout->w_qth = 0;
		layout->w_name = max_col - col_name + 1;
		if (layout->w_name > base_name) layout->w_name = base_name;
	} else {
		/* Mycket smalt fönster */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = 0;
		layout->w_qrb = 0;
		layout->w_qth = 0;
		layout->w_name = 0;
	}
}

/**
 * @brief Ritar DX-klusterfönstret som en vertikal ruta till vänster i systemet.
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
				  const ContestState *contest)
{
	if (h < 4 || w < 10) return;

	char cluster_title[32];
	if (band_filter_active) {
		char clean_b[16];
		copy_str(clean_b, sizeof(clean_b), current_band ? current_band : "");
		trim_str(clean_b);
		snprintf(cluster_title, sizeof(cluster_title), "DX: %s", clean_b[0] ? clean_b : "Band");
	} else {
		copy_str(cluster_title, sizeof(cluster_title), "DX: Alla");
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

	unsigned int cur_gen = dxcluster_get_generation();
	const char *want_band = (band_filter_active && current_band) ? current_band : "";
	if (cur_gen != s_cached_gen || s_cached_filter_active != band_filter_active ||
	    strcmp(s_cached_band, want_band) != 0) {
		dxcluster_get_spots(s_cached_spots, MAX_CLUSTER_SPOTS,
				    band_filter_active ? current_band : NULL, &s_cached_spot_count);
		s_cached_gen = cur_gen;
		s_cached_filter_active = band_filter_active;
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
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(cur_r++, left_x + 1, "%-12.12s", conn ? "Lyssnar..." : "Ej ansluten");
		attroff(COLOR_PAIR(CP_LABEL));

		if (cur_r < top_y + h - 1) {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvprintw(cur_r++, left_x + 1, "%-12.12s", conn ? "W3LPL:7373" : "dxc.w3lpl.net");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "F1 / ^D");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^K Fokus");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^B Filter");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^S Spotta");
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	} else {
		time_t now = time(NULL);
		int offset = scroll_offset ? *scroll_offset : 0;
		for (int i = offset; i < spot_count && (cur_r + 1) < (top_y + h - 1); ++i) {
			int is_sel = (is_focused && i == selected_pos);
			int in_log = is_call_in_log(log_list, spots[i].call);
			int is_new = dxcluster_spot_is_new(&spots[i], in_log, now);
			int c_dupe = 0;
			int c_mult = 0;
			if (contest && contest->enabled) {
				char sp_freq[24], sp_band[16] = "";
				format_double_c(sp_freq, sizeof(sp_freq), spots[i].freq_khz / 1000.0, 3);
				resolve_band_from_freq(sp_freq, sp_band, sizeof(sp_band));
				c_dupe = contest_is_dupe(&contest->rule, log_list,
							 spots[i].call, sp_band,
							 contest->rule.default_mode, 0);
				if (!c_dupe) {
					char sp_dxcc[64] = "";
					lookup_dxcc(spots[i].call, sp_dxcc, sizeof(sp_dxcc));
					c_mult = contest_is_new_mult(&contest->rule, log_list,
								     spots[i].call, sp_band,
								     sp_dxcc, "", "", "");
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
				if ((contest && contest->enabled && c_dupe) || (in_log && !is_new)) {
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
					int new_pair = (s_active_theme == 0) ? CP_TITLE : CP_SW_WARN;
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
				/* Omarkerad rad: tre tydliga nivåer (ny/respottad <3 min, redan körd, normal >=3 min) */
				if (is_new) {
					/* Nya eller på nytt spottade stationer (< 3 min): kritvit i UEI-tema, annars ljus highlight */
					int new_pair = (s_active_theme == 0) ? CP_TITLE : CP_SW_WARN;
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

void draw_cluster_box(int top_y, int left_x, int h, int w,
		      const char *current_band, int band_filter_active,
		      const QSOList *log_list, int is_focused,
		      int selected_pos, int *scroll_offset)
{
	draw_cluster_box_impl(top_y, left_x, h, w, current_band, band_filter_active,
			      log_list, is_focused, selected_pos, scroll_offset, NULL);
}

/**
 * @brief Ritar 2-raders Contest-statistikruta (QSO, Mults, Poäng, Rate 10m/60m, RUN/S&P samt bandfördelning).
 */
static void draw_contest_stats_box(int top_y, int left_x, int width,
				   const ContestState *cs, const StationSettings *st,
				   const QSOList *log_list, const char *current_band)
{
	if (!cs || width < 40) return;

	ContestStats stats;
	contest_compute_stats(cs, st, log_list, &stats);

	char title[96];
	snprintf(title, sizeof(title), "Contest-statistik (%s)", cs->rule.id);
	draw_box_with_title(top_y, left_x, 4, width, title, 0);

	/* Rad 1: QSO, Mults, Poäng, Rate 10m/60m + [RUN]/[S&P] & [OVR]/[INS] */
	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(top_y + 1, left_x + 1, ' ', width - 2);
	mvhline(top_y + 2, left_x + 1, ' ', width - 2);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	char line1[160];
	snprintf(line1, sizeof(line1), "QSO: %-4d  Mults: %-3d  Poäng: %-8lld  Rate: %d/%d/h",
		 stats.total_qsos, stats.total_mults, stats.total_score,
		 stats.rate_10m, stats.rate_60m);
	attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
	mvprintw(top_y + 1, left_x + 2, "%.*s", width - 18, line1);
	attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

	const char *wm_tag = (cs->work_mode == CONTEST_WORK_SP) ? "[S&P]" : "[RUN]";
	const char *im_tag = cs->overwrite_mode ? "[OVR]" : "[INS]";
	int wm_color = (cs->work_mode == CONTEST_WORK_SP) ? CP_STATUS_WARN : CP_STATUS_OK;
	if (width >= 56) {
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 1, left_x + width - 14, "%s", im_tag);
		attroff(COLOR_PAIR(CP_LABEL));
		attron(COLOR_PAIR(wm_color) | A_BOLD);
		mvprintw(top_y + 1, left_x + width - 8, "%s", wm_tag);
		attroff(COLOR_PAIR(wm_color) | A_BOLD);
	}

	/* Rad 2: Bandfördelning med aktivt band markerat i [...] */
	int bx = left_x + 2;
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(top_y + 2, bx, "Band: ");
	attroff(COLOR_PAIR(CP_LABEL));
	bx += 6;

	char cur_bk[16] = "";
	if (current_band) {
		size_t j = 0;
		for (size_t i = 0; current_band[i] && j + 1 < sizeof(cur_bk); ++i) {
			if (!isspace((unsigned char)current_band[i])) {
				cur_bk[j++] = (char)tolower((unsigned char)current_band[i]);
			}
		}
		cur_bk[j] = '\0';
	}

	for (int b = 0; b < cs->rule.band_count && b < CONTEST_MAX_BANDS; ++b) {
		char bk[16] = "";
		size_t j = 0;
		for (size_t i = 0; cs->rule.bands[b][i] && j + 1 < sizeof(bk); ++i) {
			if (!isspace((unsigned char)cs->rule.bands[b][i])) {
				bk[j++] = (char)tolower((unsigned char)cs->rule.bands[b][i]);
			}
		}
		bk[j] = '\0';
		int is_cur = (cur_bk[0] != '\0' && strcmp(bk, cur_bk) == 0);
		char seg[32];
		if (is_cur) {
			snprintf(seg, sizeof(seg), "[%s(%d)]", bk, stats.band_qsos[b]);
		} else {
			snprintf(seg, sizeof(seg), "%s(%d)", bk, stats.band_qsos[b]);
		}
		int sw = (int)strlen(seg);
		if (bx + sw + 2 >= left_x + width - 1) break;
		if (is_cur) {
			attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
			mvprintw(top_y + 2, bx, "%s", seg);
			attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		} else {
			attron(COLOR_PAIR(CP_LOG_ROW));
			mvprintw(top_y + 2, bx, "%s", seg);
			attroff(COLOR_PAIR(CP_LOG_ROW));
		}
		bx += sw + 2;
	}
}

/**
 * @brief Ritar ett kompakt Contest-inmatningsfält med valfri färgkodning och placeholder-hint.
 */
static void draw_contest_slot(int row, int x, const char *label, const char *val,
			      const char *placeholder, int width, int is_active,
			      int cursor_pos, int force_color, int force_attr,
			      int *cur_y, int *cur_x)
{
	int lbl_w = utf8_display_width(label);
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(row, x, "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL));

	int fx = x + lbl_w + 2;
	int use_ph = (!val || val[0] == '\0') && (placeholder && placeholder[0] != '\0') && !is_active;
	const char *txt = use_ph ? placeholder : (val ? val : "");

	int pair = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr = is_active ? A_BOLD : (use_ph ? A_DIM : 0);
	if (force_color > 0) {
		pair = force_color;
		attr = force_attr;
	}

	char buf[128];
	utf8_pad_or_clip(buf, sizeof(buf), txt, width, 0);
	attron(COLOR_PAIR(pair) | attr);
	mvprintw(row, fx, "%s", buf);
	attroff(COLOR_PAIR(pair) | attr);

	if (is_active && cur_y && cur_x) {
		int cpos = cursor_pos;
		if (cpos < 0) cpos = 0;
		if (cpos >= width) cpos = width - 1;
		*cur_y = row;
		*cur_x = fx + cpos;
	}
}

/**
 * @brief Ritar hela huvudskärmen i Contest Mode (3-facksinmatning, Check-remsa & 1-raders loggtabell).
 */
static void draw_contest_main_screen(const MainScreenView *view, int main_x, int main_w,
				     int *cur_y, int *cur_x)
{
	const StationSettings *st = view->st;
	const QSO *qso = view->qso;
	const ContestState *cs = view->contest;
	FocusMode focus_mode = view->focus_mode;
	int active_field = view->active_field;
	int band_selecting = view->band_selecting;
	int field_cursor_pos = view->field_cursor_pos;
	int editing_index = view->editing_index;
	QSOList *log_list = view->log_list;
	int selected_log_pos = view->selected_log_pos;
	int *log_scroll_offset = view->log_scroll_offset;
	const char *search_filter = view->search_filter;
	const char *status_msg = view->status_msg;

	/* 1. Contest-statistikruta (4 rader) */
	int stat_h = (LINES >= 24) ? 4 : 0;
	if (stat_h > 0) {
		draw_contest_stats_box(1, main_x, main_w, cs, st, log_list, qso->band);
	}

	/* 2. Contest-inmatningsruta (döljs helt i Display Mode) */
	int input_top = 1 + stat_h;
	int smeter_rows = view->display_mode ? 0 : tui_smeter_extra_rows(st, 1);
	int input_h = view->display_mode ? 0 : (6 + smeter_rows);
	if (!view->display_mode) {
	int form_w = main_w;
	char box_title[96];
	snprintf(box_title, sizeof(box_title), "Contest: %s [%s]",
		 cs->rule.id, cs->work_mode == CONTEST_WORK_SP ? "S&P" : "RUN");
	draw_box_with_title(input_top, main_x, input_h, main_w, box_title, (focus_mode == FOCUS_INPUT));

	/* Högerställd statusbadge i inmatningsramen */
	char badge[48] = "[LIVE UTC]";
	int badge_pair = CP_LIVE_BADGE;
	int badge_attr = A_BOLD;
	if (view->contest_invalid_band) {
		copy_str(badge, sizeof(badge), "[OGILTIGT BAND!]");
		badge_pair = CP_STATUS_WARN;
		badge_attr = A_BOLD | A_BLINK;
	} else if (view->contest_invalid_mode) {
		copy_str(badge, sizeof(badge), "[OGILTIGT MODE!]");
		badge_pair = CP_STATUS_WARN;
		badge_attr = A_BOLD | A_BLINK;
	} else if (view->contest_is_dupe) {
		copy_str(badge, sizeof(badge), "[DUPE!]");
		badge_pair = CP_SW_BAD;
		badge_attr = A_BOLD;
	} else if (view->contest_is_new_mult) {
		copy_str(badge, sizeof(badge), "[NY MULT!]");
		badge_pair = CP_STATUS_OK;
		badge_attr = A_BOLD;
	} else if (editing_index >= 0) {
		snprintf(badge, sizeof(badge), "[REDIGERAR #%d]", editing_index + 1);
		badge_pair = CP_EDIT_BADGE;
	} else if (view->time_frozen > 0) {
		copy_str(badge, sizeof(badge), "[TID FRYST]");
		badge_pair = CP_FROZEN_BADGE;
	}

	int badge_w = utf8_display_width(badge) + 2;
	attron(COLOR_PAIR(badge_pair) | badge_attr);
	mvprintw(input_top, main_x + main_w - badge_w, "%s", badge);
	attroff(COLOR_PAIR(badge_pair) | badge_attr);

	g_main_hb.valid = 1;
	g_main_hb.input_box = (UiBoxRect){ input_top, input_top + input_h - 1, main_x, main_x + main_w - 1 };
	g_main_hb.clock_badge = (UiRect1D){ input_top, main_x + main_w - badge_w, main_x + main_w - 2 };

	if (status_msg && status_msg[0] != '\0') {
		int stat_col = main_x + utf8_display_width(box_title) + 6;
		int max_msg = (main_x + main_w - badge_w) - stat_col - 2;
		if (max_msg > 4) {
			int is_err = (strstr(status_msg, "Fel:") != NULL ||
				      strstr(status_msg, "VARNING") != NULL ||
				      strstr(status_msg, "DUPE") != NULL ||
				      strstr(status_msg, "OGILTIGT") != NULL);
			char msg_clip[160];
			utf8_pad_or_clip(msg_clip, sizeof(msg_clip), status_msg, max_msg, 0);
			attron(COLOR_PAIR(is_err ? CP_STATUS_WARN : CP_STATUS_OK) | A_BOLD);
			mvprintw(input_top, stat_col, " %s ", msg_clip);
			attroff(COLOR_PAIR(is_err ? CP_STATUS_WARN : CP_STATUS_OK) | A_BOLD);
		}
	}

	/* Inre rad 1: 3 fack (Signal, Sänt, Mott) */
	int w_call = 11;
	int rem_w = form_w - 2 - (8 + w_call + 2) - (6 + 2) - (6 + 2) - 4;
	if (rem_w < 16) rem_w = 16;
	int w_sent = rem_w / 2;
	int w_rcvd = rem_w - w_sent;
	if (w_sent > 20) w_sent = 20;
	if (w_rcvd > 24) w_rcvd = 24;

	int x_call = main_x + 2;
	int x_sent = x_call + 8 + w_call + 2;
	int x_rcvd = x_sent + 6 + w_sent + 2;

	int call_force_c = 0, call_force_a = 0;
	if (view->contest_is_dupe) {
		call_force_c = (focus_mode == FOCUS_INPUT && active_field == FLD_CALL) ? CP_LOG_RED_SEL : CP_SW_BAD;
		call_force_a = A_BOLD;
	} else if (view->contest_is_new_mult && !(focus_mode == FOCUS_INPUT && active_field == FLD_CALL)) {
		call_force_c = CP_STATUS_OK;
		call_force_a = A_BOLD;
	}

	draw_contest_slot(input_top + 1, x_call, "Signal", qso->call, "", w_call,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_CALL),
			  field_cursor_pos, call_force_c, call_force_a, cur_y, cur_x);
	draw_contest_slot(input_top + 1, x_sent, "Sänt", view->contest_sent, cs->rule.sent_tpl, w_sent,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS),
			  field_cursor_pos, 0, 0, cur_y, cur_x);
	draw_contest_slot(input_top + 1, x_rcvd, "Mott", view->contest_rcvd, cs->rule.rcvd_tpl, w_rcvd,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_RSTR),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	/* Inre rad 2: Band, Frekv, Mode, Datum, Tid */
	int x_band = main_x + 2;
	int x_freq = x_band + 13;
	int x_mode = x_freq + 17;
	int x_date = x_mode + 12;
	int x_time = main_x + form_w - 12;

	int band_fc = view->contest_invalid_band ? CP_SW_BAD : 0;
	int band_fa = view->contest_invalid_band ? (A_BOLD | A_BLINK) : 0;
	draw_contest_slot(input_top + 2, x_band, "Band", qso->band, "", 6,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_BAND),
			  0, band_fc, band_fa, cur_y, cur_x);
	draw_contest_slot(input_top + 2, x_freq, "Frekv", qso->freq, "", 9,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_FREQ),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	int mode_fc = view->contest_invalid_mode ? CP_SW_BAD : 0;
	int mode_fa = view->contest_invalid_mode ? (A_BOLD | A_BLINK) : 0;
	draw_contest_slot(input_top + 2, x_mode, "Mode", qso->mode, "", 5,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_MODE),
			  field_cursor_pos, mode_fc, mode_fa, cur_y, cur_x);

	if (x_date + 17 <= x_time) {
		draw_contest_slot(input_top + 2, x_date, "Datum", qso->date, "", 10,
				  (focus_mode == FOCUS_INPUT && active_field == FLD_DATE),
				  field_cursor_pos, 0, 0, cur_y, cur_x);
	}

	draw_contest_slot(input_top + 2, x_time, "Tid", qso->time_utc, "", 5,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_TIME),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	/* Inre rad 3: Notering (FLD_COMM) + QRB/bäring eller DXCC till höger */
	char info_txt[64] = "";
	int info_attr = COLOR_PAIR(CP_LOG_ROW);
	if (cs->rule.has_grid_rcvd && view->qrb_str && strcmp(view->qrb_str, "-") != 0) {
		if (view->quj_str && strcmp(view->quj_str, "-") != 0) {
			snprintf(info_txt, sizeof(info_txt), "%s %s", view->qrb_str, view->quj_str);
		} else {
			copy_str(info_txt, sizeof(info_txt), view->qrb_str);
		}
		info_attr = COLOR_PAIR(CP_STATUS_OK) | A_BOLD;
	} else {
		copy_str(info_txt, sizeof(info_txt), qso->dxcc);
		info_attr = COLOR_PAIR(CP_LOG_ROW);
	}
	int info_w = utf8_display_width(info_txt);
	int info_max = form_w / 3;
	if (info_max > 24) info_max = 24;
	if (info_w > info_max) info_w = info_max;

	int x_comm = main_x + 2;
	int w_comm = form_w - 4 - 5 - (info_w > 0 ? info_w + 2 : 0);
	if (w_comm < 8) w_comm = 8;
	if (w_comm > 64) w_comm = 64;
	draw_contest_slot(input_top + 3, x_comm, "Not", qso->comment, "", w_comm,
			  (focus_mode == FOCUS_INPUT && active_field == FLD_COMM),
			  field_cursor_pos, 0, 0, cur_y, cur_x);

	if (info_w > 0 && x_comm + 5 + w_comm + 2 <= main_x + form_w - 2 - info_w) {
		char info_clip[64];
		utf8_pad_or_clip(info_clip, sizeof(info_clip), info_txt, info_w, 0);
		attron(info_attr);
		mvprintw(input_top + 3, main_x + form_w - 2 - info_w, "%s", info_clip);
		attroff(info_attr);
	}

	/* Inre rad 4: Check Partial / Körd på, eller ordningshint vid fokus i Sänt/Mott */
	attron(COLOR_PAIR(CP_MAIN_BG));
	mvhline(input_top + 4, main_x + 1, ' ', form_w - 2);
	attroff(COLOR_PAIR(CP_MAIN_BG));

	if (focus_mode == FOCUS_INPUT && (active_field == FLD_RSTS || active_field == FLD_RSTR)) {
		char hint[128];
		contest_format_hint(active_field == FLD_RSTS ? cs->rule.sent_tpl : cs->rule.rcvd_tpl,
				    active_field == FLD_RSTS ? view->contest_sent : view->contest_rcvd,
				    hint, sizeof(hint));
		char hclip[160];
		utf8_pad_or_clip(hclip, sizeof(hclip), hint, form_w - 4, 0);
		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(input_top + 4, main_x + 2, "%s", hclip);
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
	} else {
		ContestCheckPartial cp;
		contest_check_partial(log_list, qso->call, &cp);
		char left_line[160] = "";
		if (cp.match_count > 0) {
			copy_str(left_line, sizeof(left_line), "Match: ");
			for (int m = 0; m < cp.match_count; ++m) {
				char seg[64];
				if (cp.match_bands[m][0]) {
					snprintf(seg, sizeof(seg), "%s(%s) ", cp.matches[m], cp.match_bands[m]);
				} else {
					snprintf(seg, sizeof(seg), "%s ", cp.matches[m]);
				}
				size_t cur_l = strlen(left_line);
				if (cur_l + strlen(seg) + 1 < sizeof(left_line)) {
					copy_str(left_line + cur_l, sizeof(left_line) - cur_l, seg);
				}
			}
		} else {
			snprintf(left_line, sizeof(left_line), "Mall: %s  |  Ctrl+R: RUN/S&P  |  Upp: Rätta senaste",
				 cs->rule.rcvd_tpl);
		}
		int right_res = (cp.worked_bands[0] != '\0') ? (int)strlen(cp.worked_bands) + 12 : 0;
		int max_left = form_w - 4 - right_res;
		if (max_left > 4) {
			char lclip[160];
			utf8_pad_or_clip(lclip, sizeof(lclip), left_line, max_left, 0);
			attron(COLOR_PAIR(cp.match_count > 0 ? CP_TITLE : CP_LABEL));
			mvprintw(input_top + 4, main_x + 2, "%s", lclip);
			attroff(COLOR_PAIR(cp.match_count > 0 ? CP_TITLE : CP_LABEL));
		}
		if (cp.worked_bands[0] != '\0' && form_w > 30) {
			char wb_str[128];
			snprintf(wb_str, sizeof(wb_str), "Körd på: %s", cp.worked_bands);
			int wb_w = utf8_display_width(wb_str);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(input_top + 4, main_x + form_w - 2 - wb_w, "%s", wb_str);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}
	}

	/* Dynamisk S-meter / TX-effektmätare i Contest-läge */
	if (smeter_rows > 0) {
		RigSnapshot rsnap;
		rig_cat_get_snapshot(&rsnap);
		draw_smeter_widget(input_top + 5, main_x, main_w, &rsnap);
	}

	/* Registrera klickytor för Contest-fälten */
	g_main_hb.fields[FLD_CALL] = (UiRect1D){ input_top + 1, x_call, x_call + 8 + w_call };
	g_main_hb.fields[FLD_RSTS] = (UiRect1D){ input_top + 1, x_sent, x_sent + 6 + w_sent };
	g_main_hb.fields[FLD_RSTR] = (UiRect1D){ input_top + 1, x_rcvd, x_rcvd + 6 + w_rcvd };
	g_main_hb.fields[FLD_BAND] = (UiRect1D){ input_top + 2, x_band, x_band + 12 };
	g_main_hb.fields[FLD_FREQ] = (UiRect1D){ input_top + 2, x_freq, x_freq + 16 };
	g_main_hb.fields[FLD_MODE] = (UiRect1D){ input_top + 2, x_mode, x_mode + 11 };
	if (x_date + 17 <= x_time) {
		g_main_hb.fields[FLD_DATE] = (UiRect1D){ input_top + 2, x_date, x_date + 17 };
	}
	g_main_hb.fields[FLD_TIME] = (UiRect1D){ input_top + 2, x_time, x_time + 10 };
	g_main_hb.fields[FLD_COMM] = (UiRect1D){ input_top + 3, x_comm, x_comm + 5 + w_comm };
	} else {
		g_main_hb.valid = 1;
	}

	/* 3. Förenklad 1-raders Contest-loggtabell (senast loggade QSO överst) */
	int sw_reserved = (view->display_mode && LINES >= 25) ? 4 : 0;
	int log_top = input_top + input_h;
	int log_h = LINES - log_top - 1 - sw_reserved;
	if (log_h < 4) log_h = 4;

	char log_title[128];
	const char *db_base = get_path_basename(LOG_FILE);
	if (search_filter && search_filter[0] != '\0') {
		snprintf(log_title, sizeof(log_title), "Contest-logg (%s) [Filter: %s]", db_base, search_filter);
	} else {
		snprintf(log_title, sizeof(log_title), "Contest-logg (%s)", db_base);
	}
	draw_box_with_title(log_top, main_x, log_h, main_w, log_title, (!view->display_mode && focus_mode == FOCUS_LOG));
	g_main_hb.log_box = (UiBoxRect){ log_top, log_top + log_h - 1, main_x, main_x + main_w - 1 };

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
			if (selected_log_pos < *log_scroll_offset) *log_scroll_offset = selected_log_pos;
			if (selected_log_pos >= *log_scroll_offset + log_avail_rows) {
				*log_scroll_offset = selected_log_pos - log_avail_rows + 1;
			}
		}
	}

	int show_qrb = cs->rule.has_grid_rcvd && (main_w >= 72);
	int show_pts = (cs->rule.score_model != CONTEST_SCORE_NONE) && (main_w >= 68);
	int show_op  = (main_w >= 86);
	int col_num  = main_x + 2;
	int col_date = col_num + 7;
	int col_time = col_date + 7;
	int col_call = col_time + 5;
	int col_band = col_call + 11;
	int col_mode = col_band + 6;
	int col_sent = col_mode + 5;

	/* Dynamisk kolumnbredd för Sänt & Mottaget utifrån faktiskt innehåll; ledigt utrymme samlas till höger */
	int max_sent_w = 6; /* minst plats för "Sänt" + marginal */
	int max_rcvd_w = 8; /* minst plats för "Mottaget" */
	int scan_start = (filtered_count <= 2000) ? 0 : *log_scroll_offset;
	int scan_end = (filtered_count <= 2000) ? filtered_count : (*log_scroll_offset + log_avail_rows);
	if (scan_end > filtered_count) scan_end = filtered_count;
	for (int si = scan_start; si < scan_end; ++si) {
		const QSO *item = &log_list->items[filtered_indices[si]];
		char s_tmp[96], r_tmp[96];
		contest_format_qso_sent(&cs->rule, item, s_tmp, sizeof(s_tmp));
		contest_format_qso_rcvd(&cs->rule, item, r_tmp, sizeof(r_tmp));
		int sw = utf8_display_width(s_tmp);
		int rw = utf8_display_width(r_tmp);
		if (sw > max_sent_w) max_sent_w = sw;
		if (rw > max_rcvd_w) max_rcvd_w = rw;
	}

	int qrb_res = show_qrb ? 9 : 0; /* 2 blanksteg + 7 tecken QRB */
	int pts_res = show_pts ? 7 : 0; /* 2 blanksteg + 5 tecken Poäng */
	int op_res  = show_op  ? 10 : 0; /* 2 blanksteg + 8 tecken OP */
	int avail_exch = (main_x + main_w - 2 - qrb_res - pts_res - op_res) - col_sent;
	if (avail_exch < 14) avail_exch = 14;

	int col_gap = 2;
	int w_col_sent = max_sent_w;
	int w_col_rcvd = max_rcvd_w;
	if (w_col_sent + col_gap + w_col_rcvd > avail_exch) {
		int budget = avail_exch - col_gap;
		if (budget < 12) budget = 12;
		int total_req = w_col_sent + w_col_rcvd;
		w_col_sent = (total_req > 0) ? (w_col_sent * budget / total_req) : (budget / 2);
		if (w_col_sent < 6) w_col_sent = 6;
		w_col_rcvd = budget - w_col_sent;
		if (w_col_rcvd < 6) {
			w_col_rcvd = 6;
			w_col_sent = (budget > 6) ? (budget - 6) : 6;
		}
	}
	int col_rcvd = col_sent + w_col_sent + col_gap;
	int col_pts  = main_x + main_w - 2 - 5;
	int col_op   = show_pts ? (col_pts - 2 - 8) : (main_x + main_w - 2 - 8);
	int qrb_right_limit = show_op ? (col_op - 2) : (show_pts ? (col_pts - 2) : (main_x + main_w - 2));
	int col_qrb  = col_rcvd + w_col_rcvd + col_gap;
	if (show_qrb && col_qrb + 7 > qrb_right_limit) {
		col_qrb = qrb_right_limit - 7;
	}

	int *row_pts = NULL;
	int *row_dupe = NULL;
	if (show_pts && log_list->count > 0) {
		row_pts = calloc(log_list->count, sizeof(int));
		row_dupe = calloc(log_list->count, sizeof(int));
		if (row_pts && row_dupe) {
			contest_compute_row_points(cs, st, log_list, row_pts, row_dupe);
		}
	}

	attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	mvhline(log_top + 1, main_x + 1, ' ', main_w - 2);
	mvprintw(log_top + 1, col_num,  "    #");
	mvprintw(log_top + 1, col_date, "Datum");
	mvprintw(log_top + 1, col_time, "Tid");
	mvprintw(log_top + 1, col_call, "Signal");
	mvprintw(log_top + 1, col_band, "Band");
	mvprintw(log_top + 1, col_mode, "Mode");
	{
		char hdr_s[64], hdr_r[64];
		utf8_pad_or_clip(hdr_s, sizeof(hdr_s), "Sänt", w_col_sent, 1);
		utf8_pad_or_clip(hdr_r, sizeof(hdr_r), "Mottaget", w_col_rcvd, 1);
		mvprintw(log_top + 1, col_sent, "%s", hdr_s);
		mvprintw(log_top + 1, col_rcvd, "%s", hdr_r);
	}
	if (show_qrb) mvprintw(log_top + 1, col_qrb, "%7s", "QRB");
	if (show_op)  mvprintw(log_top + 1, col_op,  "%-8s", "OP");
	if (show_pts) mvprintw(log_top + 1, col_pts, "Poäng");
	attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);

	int64_t hl_now_ms = view->display_mode ? tui_now_ms() : 0;
	int row_i = 0;
	for (int f_idx = *log_scroll_offset; row_i < log_avail_rows && f_idx < filtered_count; ++f_idx, ++row_i) {
		int row_y = log_top + 2 + row_i;
		if (row_y >= 0 && row_y < UI_MAX_HIT_ROWS) g_main_hb.log_row_pos[row_y] = f_idx;
		int actual_idx = filtered_indices[f_idx];
		const QSO *item = &log_list->items[actual_idx];

		int is_sel = (!view->display_mode && focus_mode == FOCUS_LOG && f_idx == selected_log_pos);
		int is_mrk = (!view->display_mode && item->marked);
		int is_hl  = (view->display_mode && display_highlight_is_active(view->display_highlights, item, hl_now_ms));
		int r_col = is_sel ? CP_LOG_SELECTED : (is_hl ? CP_LOG_GREEN : (is_mrk ? CP_LOG_MARKED : CP_LOG_ROW));
		int r_attr = (is_sel || is_mrk || is_hl) ? A_BOLD : 0;

		attron(COLOR_PAIR(r_col) | r_attr);
		mvhline(row_y, main_x + 1, ' ', main_w - 2);
		mvprintw(row_y, main_x + 1, "%c", is_hl ? '+' : (is_mrk ? '*' : (is_sel ? '>' : ' ')));
		mvprintw(row_y, col_num, "%5d", actual_idx + 1);

		char d_str[16], t_str[16], s_str[96], r_str[96], cell[96];
		format_date_yymmdd(item->date, d_str, sizeof(d_str));
		format_time_hhmm(item->time_utc, t_str, sizeof(t_str));
		contest_format_qso_sent(&cs->rule, item, s_str, sizeof(s_str));
		contest_format_qso_rcvd(&cs->rule, item, r_str, sizeof(r_str));

		mvprintw(row_y, col_date, "%-6s", d_str);
		mvprintw(row_y, col_time, "%-4s", t_str);
		mvprintw(row_y, col_call, "%-10.10s", item->call);
		mvprintw(row_y, col_band, "%-5.5s", item->band);
		mvprintw(row_y, col_mode, "%-4.4s", item->mode);
		utf8_pad_or_clip(cell, sizeof(cell), s_str, w_col_sent, 0);
		mvprintw(row_y, col_sent, "%s", cell);
		utf8_pad_or_clip(cell, sizeof(cell), r_str, w_col_rcvd, 0);
		mvprintw(row_y, col_rcvd, "%s", cell);
		if (show_qrb) {
			char qrb_d[16];
			format_qrb_display(item, qrb_d, sizeof(qrb_d));
			mvprintw(row_y, col_qrb, "%7.7s", qrb_d);
		}
		if (show_op) {
			const char *op_d = qso_effective_operator(item, st);
			mvprintw(row_y, col_op, "%-8.8s", op_d);
		}
		if (show_pts && row_pts && row_dupe) {
			if (row_dupe[actual_idx]) {
				if (!is_sel) {
					attroff(COLOR_PAIR(r_col) | r_attr);
					attron(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
					mvprintw(row_y, col_pts, "%5s", "DUPE");
					attroff(COLOR_PAIR(CP_SW_BAD) | A_BOLD);
					attron(COLOR_PAIR(r_col) | r_attr);
				} else {
					mvprintw(row_y, col_pts, "%5s", "DUPE");
				}
			} else {
				mvprintw(row_y, col_pts, "%5d", row_pts[actual_idx]);
			}
		}
		attroff(COLOR_PAIR(r_col) | r_attr);

		if (is_sel) {
			*cur_y = row_y;
			*cur_x = main_x + 1;
		}
	}

	while (row_i < log_avail_rows) {
		attron(COLOR_PAIR(CP_MAIN_BG));
		mvhline(log_top + 2 + row_i, main_x + 1, ' ', main_w - 2);
		attroff(COLOR_PAIR(CP_MAIN_BG));
		row_i++;
	}
	if (row_pts) free(row_pts);
	if (row_dupe) free(row_dupe);
	if (filtered_indices) free(filtered_indices);

	if (sw_reserved > 0) {
		int sw_top = log_top + log_h;
		draw_space_weather_box(sw_top, main_x, main_w);
	}

	draw_bottom_fkey_bar(view->display_mode ? 2 : 0, focus_mode, search_filter,
			     view->display_mode ? 0 : (st ? st->show_cluster : 0));
	curs_set((view->display_mode || band_selecting || focus_mode == FOCUS_CLUSTER) ? 0 : 1);
	move(*cur_y, *cur_x);
	refresh();
}

/**
 * @brief Ritar hela programmets huvudfönster inklusive inmatningssektion, loggtabell,
 * rymdvädersruta (vid LINES >= 25), statusrad och F-tangentrad.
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
		mvprintw(LINES / 2, 2, "Fönstret är för litet (%dx%d). Minsta storlek är %dx%d.",
			 COLS, LINES, MIN_COLS, MIN_LINES);
		refresh();
		return;
	}

	draw_top_bar_ex(st, view->display_mode);

	/* DX-KLUSTER PÅ VÄNSTER SIDA (döljs helt i Display Mode; annars om aktiverat och COLS >= 74) */
	int cluster_visible = (!view->display_mode && st != NULL && st->show_cluster && COLS >= 74);
	int cluster_w = cluster_visible ? 14 : 0;
	int main_x = cluster_w;
	int main_w = COLS - main_x;

	if (cluster_visible) {
		g_main_hb.cluster_visible = 1;
		g_main_hb.cluster_box.y1 = 1;
		g_main_hb.cluster_box.y2 = LINES - 2;
		g_main_hb.cluster_box.x1 = 0;
		g_main_hb.cluster_box.x2 = cluster_w - 1;
		g_main_hb.cluster_title.y = 1;
		g_main_hb.cluster_title.x1 = 0;
		g_main_hb.cluster_title.x2 = cluster_w - 1;
		draw_cluster_box_impl(1, 0, LINES - 2, cluster_w, qso->band, st->cluster_band_filter,
				      log_list, (focus_mode == FOCUS_CLUSTER),
				      selected_cluster_pos, cluster_scroll_offset, view->contest);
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
	draw_box_with_title(input_top, main_x, input_h, main_w, "QSO-inmatning", (focus_mode == FOCUS_INPUT));

	int badge_w = 13;
	if (editing_index >= 0) {
		char edit_tag[48];
		snprintf(edit_tag, sizeof(edit_tag), "[REDIGERAR QSO #%d]", editing_index + 1);
		badge_w = utf8_display_width(edit_tag) + 3;
		attron(COLOR_PAIR(CP_EDIT_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - badge_w, "%s", edit_tag);
		attroff(COLOR_PAIR(CP_EDIT_BADGE) | A_BOLD);
	} else if (time_frozen > 0) {
		attron(COLOR_PAIR(CP_FROZEN_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - 13, "[TID FRYST]");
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

	/* Statusmeddelande i fönsterlisten: tre tecken till höger om "QSO-inmatning" */
	if (status_msg != NULL && status_msg[0] != '\0') {
		int stat_col = main_x + 19;
		int badge_col = main_x + main_w - badge_w;
		int max_msg = badge_col - stat_col - 2;
		if (max_msg > 0) {
			int is_err = (strstr(status_msg, "Fel:") != NULL ||
				      strstr(status_msg, "VARNING") != NULL ||
				      strstr(status_msg, "Blockerat") != NULL ||
				      strstr(status_msg, "blockerat") != NULL);
			int color = is_err ? CP_STATUS_WARN : CP_STATUS_OK;
			char msg_clip[256];
			utf8_pad_or_clip(msg_clip, sizeof(msg_clip), status_msg, max_msg, 0);
			trim_str(msg_clip);
			attron(COLOR_PAIR(color) | A_BOLD);
			mvprintw(input_top, stat_col, " %s ", msg_clip);
			attroff(COLOR_PAIR(color) | A_BOLD);
		}
	}

	/* Kolumnpositioner för kolon i inmatningsfält */
	int c1 = main_x + 9;
	int c2 = main_x + ((main_w >= 95) ? 33 : (main_w >= 85 ? 31 : (main_w >= 74 ? 29 : 27)));
	int c3 = main_x + ((main_w >= 95) ? 51 : (main_w >= 85 ? 49 : (main_w >= 74 ? 45 : 41)));
	int c4 = main_x + ((main_w >= 95) ? 65 : (main_w >= 85 ? 63 : (main_w >= 74 ? 59 : 53)));

	int c4_avail = (main_x + main_w - 1) - (c4 + 2);
	int form_w_name = (main_w >= 88) ? 14 : c4_avail;
	if (form_w_name > c4_avail) form_w_name = c4_avail;
	if (form_w_name > 16) form_w_name = 16;

	int form_w_qth = form_w_name;
	int form_w_dxcc = (main_w >= 95) ? 14 : (main_w >= 85 ? 12 : (main_w >= 74 ? 10 : 8));

	/* Rad 1 (y = 6): Signal, RST T, RST R, Namn */
	draw_field_aligned(input_top + 1, c1, "Signal", qso->call,     10,          (focus_mode == FOCUS_INPUT && active_field == FLD_CALL), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 1, c2, "RST T",  qso->rst_sent,  6,          (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 1, c3, "RST R",  qso->rst_rcvd,  6,          (focus_mode == FOCUS_INPUT && active_field == FLD_RSTR), field_cursor_pos, cur_y, cur_x);
	if (form_w_name >= 1) {
		draw_field_aligned(input_top + 1, c4, "Namn",   qso->name,     form_w_name, (focus_mode == FOCUS_INPUT && active_field == FLD_NAME), field_cursor_pos, cur_y, cur_x);
	}

	/* Rad 2 (y = 7): DXCC, Lokator, QRB, QTH */
	draw_field_aligned(input_top + 2, c1, "DXCC",    qso->dxcc,       form_w_dxcc, (focus_mode == FOCUS_INPUT && active_field == FLD_DXCC), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 2, c2, "Lokator", qso->gridsquare, 6,           (focus_mode == FOCUS_INPUT && active_field == FLD_GRID), field_cursor_pos, cur_y, cur_x);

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
	draw_field_aligned(input_top + 3, c1, "Frekvens", qso->freq, 10, (focus_mode == FOCUS_INPUT && active_field == FLD_FREQ), field_cursor_pos, cur_y, cur_x);
	draw_band_selector_aligned(input_top + 3, c2, qso->band, (focus_mode == FOCUS_INPUT && active_field == FLD_BAND), band_selecting, cur_y, cur_x);
	draw_field_aligned(input_top + 3, c3, "Mode",     qso->mode,  6, (focus_mode == FOCUS_INPUT && active_field == FLD_MODE), field_cursor_pos, cur_y, cur_x);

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
	const char *lbl_not = (main_w >= 88) ? "Notering" : "Not";
	draw_field_aligned(input_top + 4, c1, "Datum",    qso->date,     10,     (focus_mode == FOCUS_INPUT && active_field == FLD_DATE), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 4, c2, "UTC",      qso->time_utc,  6,     (focus_mode == FOCUS_INPUT && active_field == FLD_TIME), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 4, c3, lbl_not,    qso->comment,  comm_w, (focus_mode == FOCUS_INPUT && active_field == FLD_COMM), field_cursor_pos, cur_y, cur_x);

	/* Dynamisk S-meter / TX-effektmätare (vänsterställd under fälten) */
	if (smeter_rows > 0) {
		RigSnapshot rsnap;
		rig_cat_get_snapshot(&rsnap);
		draw_smeter_widget(input_top + 5, main_x, main_w, &rsnap);
	}

	/* Registrera klickytor för samtliga 13 inmatningsfält (etikett + fält) */
	g_main_hb.fields[FLD_CALL] = (UiRect1D){ input_top + 1, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_RSTS] = (UiRect1D){ input_top + 1, c2 - 6,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_RSTR] = (UiRect1D){ input_top + 1, c3 - 6,     c3 + 1 + 6 };
	g_main_hb.fields[FLD_NAME] = (UiRect1D){ input_top + 1, c4 - 5,     c4 + 1 + form_w_name };
	g_main_hb.fields[FLD_DXCC] = (UiRect1D){ input_top + 2, main_x + 1, c1 + 1 + form_w_dxcc };
	g_main_hb.fields[FLD_GRID] = (UiRect1D){ input_top + 2, c2 - 8,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_QTH]  = (UiRect1D){ input_top + 2, c4 - 4,     c4 + 1 + form_w_qth };
	g_main_hb.fields[FLD_FREQ] = (UiRect1D){ input_top + 3, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_BAND] = (UiRect1D){ input_top + 3, c2 - 5,     c2 + 10 };
	g_main_hb.fields[FLD_MODE] = (UiRect1D){ input_top + 3, c3 - 5,     c3 + 1 + 6 };
	g_main_hb.fields[FLD_DATE] = (UiRect1D){ input_top + 4, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_TIME] = (UiRect1D){ input_top + 4, c2 - 4,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_COMM] = (UiRect1D){ input_top + 4, c3 - 9,     comm_right_limit };
	} else {
		g_main_hb.valid = 1;
	}

	/* RITA LOGGRADSKOMPONENTEN */
	int show_notes = (st == NULL || st->show_notes);
	int show_sw = view->display_mode ? 1 : (st == NULL || st->show_space_weather);
	int sw_reserved = (show_sw && LINES >= 25) ? 4 : 0;
	int log_top = input_top + input_h;
	int log_h = LINES - log_top - 1 - sw_reserved;
	if (log_h < 3) log_h = 3;

	char log_title[128];
	const char *db_base = get_path_basename(LOG_FILE);
	if (search_filter != NULL && search_filter[0] != '\0') {
		snprintf(log_title, sizeof(log_title), "Tidigare QSO (%s) [Filter: %s]", db_base, search_filter);
	} else {
		snprintf(log_title, sizeof(log_title), "Tidigare QSO (%s)", db_base);
	}
	draw_box_with_title(log_top, main_x, log_h, main_w, log_title, (!view->display_mode && focus_mode == FOCUS_LOG));
	g_main_hb.log_box.y1 = log_top;
	g_main_hb.log_box.y2 = log_top + log_h - 1;
	g_main_hb.log_box.x1 = main_x;
	g_main_hb.log_box.x2 = main_x + main_w - 1;

	/* Kolumnrubriker och dynamisk layout */
	LogColumnLayout layout;
	calculate_log_column_layout(main_w, &layout);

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
	mvprintw(log_top + 1, layout.col_ny, "Ny");
	if (layout.show_qso_num) {
		mvprintw(log_top + 1, layout.col_num, "    #");
	}
	mvprintw(log_top + 1, layout.col_date, "YYMMDD");
	mvprintw(log_top + 1, layout.col_time, "HHMM");
	mvprintw(log_top + 1, layout.col_call, "Signal    ");
	mvprintw(log_top + 1, layout.col_freq, "%8s", "Frekv");
	mvprintw(log_top + 1, layout.col_band, "%6s", "Band");
	mvprintw(log_top + 1, layout.col_mode, "Mode");
	if (rst_draw_w > 0) {
		mvprintw(log_top + 1, layout.col_rst, "%-*.*s", rst_draw_w, rst_draw_w, "RST");
	}

	char h_buf[64];
	if (layout.w_name > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "Namn", layout.w_name, 0);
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
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "Lokator", layout.w_loc, 0);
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
			mvprintw(row_y, layout.col_num, "%5d", actual_idx + 1);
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
			if (item->distance[0] == '\0' || strcmp(item->distance, "-") == 0) {
				update_qso_qrb(st, (QSO *)item);
			}
			char qrb_dsp[16];
			format_qrb_display(item, qrb_dsp, sizeof(qrb_dsp));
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
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->dxcc, layout.w_dxcc, 0);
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
			int max_note_w = main_w - (note_col - main_x + 12);
			if (max_note_w < 5) max_note_w = 5;

			char note_buf[512];
			utf8_pad_or_clip(note_buf, sizeof(note_buf), item->comment, max_note_w, 0);
			size_t nlen = strlen(note_buf);
			while (nlen > 0 && note_buf[nlen - 1] == ' ') {
				note_buf[--nlen] = '\0';
			}

			if (is_selected || is_marked || is_display_hl || item->color != LOG_COLOR_NORMAL || !item->handled) {
				mvprintw(note_y, note_col, "Notering: %s", note_buf);
				attroff(COLOR_PAIR(row_color) | row_attr);
			} else {
				attroff(COLOR_PAIR(row_color) | row_attr);
				attron(COLOR_PAIR(CP_LABEL));
				mvprintw(note_y, note_col, "Notering: ");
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

	/* RITA RYMDVÄDERSKOMPONENTEN (endast om show_sw och LINES >= 25) */
	if (show_sw && LINES >= 25) {
		int sw_top = log_top + log_h;
		draw_space_weather_box(sw_top, main_x, main_w);
	}

	/* RITA F-TANGENTRAD ALLRA LÄNGST NED */
	draw_bottom_fkey_bar(view->display_mode ? 2 : 0, focus_mode, search_filter,
			     view->display_mode ? 0 : (st ? st->show_cluster : 0));

	curs_set((view->display_mode || band_selecting || focus_mode == FOCUS_CLUSTER) ? 0 : 1);
	move(*cur_y, *cur_x);
	refresh();
}


/**
 * @brief Visar och hanterar en sökdialog i fönstrets nederkant för att filtrera loggrader (F3).
 * @param st Min stations inställningar.
 * @param search_filter Sökfilterbuffer.
 * @param filter_sz Storlek på målbuffer.
 * @return 1 om sökningen bekräftades med Enter, 0 om den avbröts med Esc/F3.
 */
int run_search_bar(const StationSettings *st, char *search_filter, size_t filter_sz)
{
	(void)st;
	char buf[64];
	copy_str(buf, sizeof(buf), search_filter);
	int cursor_pos = utf8_display_width(buf);
	curs_set(1);
	timeout(-1);

	while (1) {
		int y = LINES - 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(y, 0, ' ', COLS);
		mvprintw(y, 2, "Sök i loggen (Esc/F3 avbryter, Enter bekräftar): ");
		int prompt_len = 50;

		attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		int field_w = COLS - prompt_len - 4;
		if (field_w > 30) field_w = 30;
		if (field_w < 5) field_w = 5;
		for (int i = 0; i < field_w; ++i) mvaddch(y, prompt_len + i, ' ');
		int sc = 0;
		if (cursor_pos >= field_w) sc = cursor_pos - field_w + 1;
		size_t sb = utf8_char_to_byte(buf, sc);
		size_t eb = utf8_char_to_byte(buf, sc + field_w);
		mvprintw(y, prompt_len, "%.*s", (int)(eb - sb), buf + sb);
		attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		move(y, prompt_len + (cursor_pos - sc));
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR :
			 ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			(void)getmouse(&mev);
			continue;
		}

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			return 0;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal(NULL);
			if (tui_quit_requested()) return 0;
			/* Hjälpdialogen rensade skärmen med erase(): avsluta sökraden så huvudskärmen ritas om */
			return 0;
		} else if (ch == 27 || ch == KEY_F(3)) {
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
			trim_str(buf);
			copy_str(search_filter, filter_sz, buf);
			return 1;
		} else if (ch == KEY_LEFT) {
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
		} else if (ch == KEY_DC) {
			buf[0] = '\0';
			cursor_pos = 0;
		} else if (input_res == OK && wch >= 32 && wch != 127) {
			char u8[8];
			size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
			utf8_insert_char_at(buf, sizeof(buf), &cursor_pos, u8, u8_len);
		}
	}
}

/**
 * @brief Visar och kör den interaktiva rullgardinsmenyn (drop-down) för bandval.
 *
 * Placeras direkt under bandfältet (rad band_row + 1). Användaren kan navigera
 * med piltangenter upp/ned, PgUp/PgDn, Home/End eller siffror. Enter eller Mellanslag
 * bekräftar valet. Esc avbryter utan att ändra aktuellt band eller rensa formuläret.
 * Tab / Shift-Tab bekräftar och indikerar fältflytt.
 *
 * @return 0 vid avbryt (Esc), 1 vid val (Enter/Mellanslag), 2 vid Tab, 3 vid Shift-Tab.
 */
int run_band_dropdown(StationSettings *st, QSO *qso,
		      FocusMode focus_mode, int active_field,
		      int field_cursor_pos, int *time_frozen, int editing_index,
		      QSOList *log_list, int selected_log_pos, int *log_scroll_offset,
		      const char *search_filter, char *status_msg, size_t status_sz,
		      const char *qrb_str, const char *quj_str, int band_row, int colon_col,
		      const ContestState *contest, const char *contest_sent,
		      const char *contest_rcvd)
{
	(void)time_frozen;
	int cur_idx = find_band_index(qso->band);
	if (cur_idx < 0) cur_idx = 0;
	int sel_idx = cur_idx;

	int list_w = 14;
	int pop_x = colon_col;
	if (pop_x + list_w >= COLS) {
		pop_x = COLS - list_w - 1;
	}
	if (pop_x < 1) pop_x = 1;

	int pop_y = band_row + 1;
	int avail_h = (LINES - 1) - pop_y;
	int visible_items = BAND_OPTION_COUNT;
	if (visible_items + 2 > avail_h) {
		visible_items = avail_h - 2;
		if (visible_items < 4) visible_items = 4;
	}
	int list_h = visible_items + 2;

	int scroll_offset = 0;
	int need_full_redraw = 1;
	int need_popup_redraw = 1;

	curs_set(0);

	while (1) {
		if (sel_idx < scroll_offset) {
			scroll_offset = sel_idx;
		} else if (sel_idx >= scroll_offset + visible_items) {
			scroll_offset = sel_idx - visible_items + 1;
		}
		if (scroll_offset < 0) scroll_offset = 0;
		if (scroll_offset + visible_items > BAND_OPTION_COUNT) {
			scroll_offset = BAND_OPTION_COUNT - visible_items;
			if (scroll_offset < 0) scroll_offset = 0;
		}

		if (need_full_redraw) {
			int cur_y = 0, cur_x = 0;
			MainScreenView mv = {
				.st = st,
				.qso = qso,
				.focus_mode = focus_mode,
				.active_field = active_field,
				.band_selecting = 1,
				.field_cursor_pos = field_cursor_pos,
				.time_frozen = *time_frozen,
				.editing_index = editing_index,
				.log_list = log_list,
				.selected_log_pos = selected_log_pos,
				.log_scroll_offset = log_scroll_offset,
				.search_filter = search_filter,
				.status_msg = status_msg,
				.qrb_str = qrb_str,
				.quj_str = quj_str,
				.selected_cluster_pos = 0,
				.cluster_scroll_offset = NULL,
				.contest = contest,
				.contest_sent = contest_sent,
				.contest_rcvd = contest_rcvd
			};
			draw_main_screen(&mv, &cur_y, &cur_x);
			need_full_redraw = 0;
			need_popup_redraw = 1;
		}

		if (need_popup_redraw) {
			/* Rita popup-ram */
			draw_box_with_title(pop_y, pop_x, list_h, list_w, "Band", 1);

			/* Rita rullningsindikatorer i ramen om listan är beskuren */
			if (scroll_offset > 0) {
				mvprintw(pop_y, pop_x + list_w - 2, "^");
			}
			if (scroll_offset + visible_items < BAND_OPTION_COUNT) {
				mvprintw(pop_y + list_h - 1, pop_x + list_w - 2, "v");
			}

			/* Rita alternativen */
			for (int i = 0; i < visible_items; ++i) {
				int item_idx = scroll_offset + i;
				if (item_idx >= BAND_OPTION_COUNT) break;
				int r = pop_y + 1 + i;
				int is_sel = (item_idx == sel_idx);

				if (is_sel) {
					attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
					mvprintw(r, pop_x + 1, " > %-6s < ", BAND_OPTIONS[item_idx]);
					attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_FIELD_INACTIVE));
					mvprintw(r, pop_x + 1, "   %-6s   ", BAND_OPTIONS[item_idx]);
					attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
				}
			}

			refresh();
			need_popup_redraw = 0;
		}

		int ch = getch();
		if (ch == ERR) {
			draw_top_bar(st);
			refresh();
			continue;
		}
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y >= pop_y + 1 && mev.y < pop_y + 1 + visible_items &&
					    mev.x >= pop_x && mev.x < pop_x + list_w) {
						int idx = scroll_offset + (mev.y - (pop_y + 1));
						if (idx >= 0 && idx < BAND_OPTION_COUNT) {
							sel_idx = idx;
							ch = '\n';
						} else {
							continue;
						}
					} else {
						ch = 27; /* Klick utanför stänger dropdownen */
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
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal(st);
			if (tui_quit_requested()) {
				curs_set(1);
				return 0;
			}
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_RESIZE) {
			pop_x = colon_col;
			if (pop_x + list_w >= COLS) {
				pop_x = COLS - list_w - 1;
			}
			if (pop_x < 1) pop_x = 1;
			avail_h = (LINES - 1) - pop_y;
			visible_items = BAND_OPTION_COUNT;
			if (visible_items + 2 > avail_h) {
				visible_items = avail_h - 2;
				if (visible_items < 4) visible_items = 4;
			}
			list_h = visible_items + 2;
			need_full_redraw = 1;
			continue;
		}

		if (ch == 27) {
			/* Avbryt bandval utan att ändra något */
			copy_str(status_msg, status_sz, "Bandval avbrutet.");
			curs_set(1);
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			/* Bekräfta val (bandbyte fryser inte UTC-klockan och räknas inte som påbörjat QSO) */
			set_band_choice(qso, st, sel_idx);
			snprintf(status_msg, status_sz, "Band valt: %s (%s MHz)", qso->band, qso->freq);
			curs_set(1);
			return 1;
		} else if (ch == '\t') {
			/* Bekräfta och gå framåt */
			set_band_choice(qso, st, sel_idx);
			snprintf(status_msg, status_sz, "Band valt: %s (%s MHz)", qso->band, qso->freq);
			curs_set(1);
			return 2;
		} else if (ch == KEY_BTAB) {
			/* Bekräfta och gå bakåt */
			set_band_choice(qso, st, sel_idx);
			snprintf(status_msg, status_sz, "Band valt: %s (%s MHz)", qso->band, qso->freq);
			curs_set(1);
			return 3;
		} else if (ch == KEY_UP || ch == 'k') {
			sel_idx = (sel_idx - 1 + BAND_OPTION_COUNT) % BAND_OPTION_COUNT;
			need_popup_redraw = 1;
		} else if (ch == KEY_DOWN || ch == 'j') {
			sel_idx = (sel_idx + 1) % BAND_OPTION_COUNT;
			need_popup_redraw = 1;
		} else if (ch == KEY_PPAGE) {
			sel_idx -= visible_items;
			if (sel_idx < 0) sel_idx = 0;
			need_popup_redraw = 1;
		} else if (ch == KEY_NPAGE) {
			sel_idx += visible_items;
			if (sel_idx >= BAND_OPTION_COUNT) sel_idx = BAND_OPTION_COUNT - 1;
			need_popup_redraw = 1;
		} else if (ch == KEY_HOME) {
			sel_idx = 0;
			need_popup_redraw = 1;
		} else if (ch == KEY_END) {
			sel_idx = BAND_OPTION_COUNT - 1;
			need_popup_redraw = 1;
		} else if (ch >= '0' && ch <= '9') {
			for (int b = 0; b < BAND_OPTION_COUNT; ++b) {
				if (BAND_OPTIONS[b][0] == (char)ch) {
					sel_idx = b;
					need_popup_redraw = 1;
					break;
				}
			}
		}
	}
}

/**
 * @brief Returnerar pekare till motsvarande strängfält i QSO-strukturen för ett fältindex.
 */
char *get_qso_field_ptr(QSO *qso, int idx, size_t *max_len)
{
	if (qso == NULL) return NULL;
	switch (idx) {
	case FLD_CALL: if (max_len) *max_len = sizeof(qso->call);       return qso->call;
	case FLD_NAME: if (max_len) *max_len = sizeof(qso->name);       return qso->name;
	case FLD_RSTS: if (max_len) *max_len = sizeof(qso->rst_sent);   return qso->rst_sent;
	case FLD_RSTR: if (max_len) *max_len = sizeof(qso->rst_rcvd);   return qso->rst_rcvd;
	case FLD_QTH:  if (max_len) *max_len = sizeof(qso->qth);        return qso->qth;
	case FLD_GRID: if (max_len) *max_len = sizeof(qso->gridsquare); return qso->gridsquare;
	case FLD_DXCC: if (max_len) *max_len = sizeof(qso->dxcc);       return qso->dxcc;
	case FLD_DATE: if (max_len) *max_len = sizeof(qso->date);       return qso->date;
	case FLD_TIME: if (max_len) *max_len = sizeof(qso->time_utc);   return qso->time_utc;
	case FLD_FREQ: if (max_len) *max_len = sizeof(qso->freq);       return qso->freq;
	case FLD_BAND: if (max_len) *max_len = sizeof(qso->band);       return qso->band;
	case FLD_MODE: if (max_len) *max_len = sizeof(qso->mode);       return qso->mode;
	case FLD_COMM: if (max_len) *max_len = sizeof(qso->comment);    return qso->comment;
	default:       if (max_len) *max_len = 0; return NULL;
	}
}

/**
 * @brief Flyttar markören till slutet av ett textfält.
 */
void sync_cursor_to_field_end(QSO *qso, int active_field, int *cursor_pos)
{
	if (cursor_pos == NULL) return;
	char *p = get_qso_field_ptr(qso, active_field, NULL);
	*cursor_pos = (p != NULL) ? utf8_display_width(p) : 0;
}

/**
 * @brief Returnerar standardkolumn (0..3) för vertikal piltangentsnavigering.
 */
int field_default_col(int fld)
{
	switch (fld) {
	case FLD_CALL: case FLD_DXCC: case FLD_FREQ: case FLD_DATE: return 0;
	case FLD_RSTS: case FLD_GRID: case FLD_BAND: case FLD_TIME: return 1;
	case FLD_RSTR:                case FLD_MODE:                return 2;
	case FLD_NAME: case FLD_QTH:                                return 3;
	case FLD_COMM:                                              return 2;
	default: return 0;
	}
}

/**
 * @brief Returnerar radindex (0..3) i inmatningsformuläret för ett givet fält.
 */
int field_row_index(int fld)
{
	switch (fld) {
	case FLD_CALL: case FLD_RSTS: case FLD_RSTR: case FLD_NAME: return 0;
	case FLD_DXCC: case FLD_GRID: case FLD_QTH:                 return 1;
	case FLD_FREQ: case FLD_BAND: case FLD_MODE:                return 2;
	case FLD_DATE: case FLD_TIME: case FLD_COMM:                return 3;
	default: return 0;
	}
}

/**
 * @brief Stegar aktivt fält uppåt (-1) eller nedåt (+1) baserat på kolumnprioritet.
 */
int step_field_vertical(int current_field, int dir, int pref_col)
{
	static const int grid[4][4] = {
		{ FLD_CALL, FLD_RSTS, FLD_RSTR, FLD_NAME },
		{ FLD_DXCC, FLD_GRID, FLD_QTH,  FLD_QTH  },
		{ FLD_FREQ, FLD_BAND, FLD_MODE, FLD_MODE },
		{ FLD_DATE, FLD_TIME, FLD_COMM, FLD_COMM }
	};
	int r = field_row_index(current_field);
	int nr = (r + dir + 4) % 4;
	int c = pref_col;
	if (c < 0) c = 0;
	if (c > 3) c = 3;
	return grid[nr][c];
}

/**
 * @brief Återställer formuläret inför inmatning av ett nytt QSO.
 * Fyller i senast använda frekvens, band, mode och sätter klockan i live-läge.
 */
void reset_qso_form(QSO *qso, const StationSettings *st, int *time_frozen, int *active_field,
		    int *field_cursor_pos, int *editing_index, char *last_lookup_call,
		    char *current_qrb, char *current_quj)
{
	memset(qso, 0, sizeof(*qso));
	if (st != NULL) {
		copy_str(qso->band, sizeof(qso->band), st->last_band);
		copy_str(qso->freq, sizeof(qso->freq), st->last_freq);
		copy_str(qso->mode, sizeof(qso->mode), st->last_mode);
		if (st->auto_rst_59) {
			const char *def_rst = (strcmp(qso->mode, "CW") == 0) ? "599" : "59";
			copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
			copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
		}
	}
	*time_frozen = 0;
	*active_field = FLD_CALL;
	*field_cursor_pos = 0;
	*editing_index = -1;
	if (last_lookup_call) last_lookup_call[0] = '\0';
	if (current_qrb) copy_str(current_qrb, 32, "-");
	if (current_quj) copy_str(current_quj, 32, "-");

	get_utc_strings(qso->date, sizeof(qso->date),
			qso->time_utc, sizeof(qso->time_utc),
			NULL, 0);
}

/**
 * @brief Öppnar snabbmodal för byte av aktiv operatörssignal (Ctrl+P / klick i topplisten).
 */
int run_operator_switch_modal(StationSettings *st, const QSOList *log_list,
			      char *status_msg, size_t status_sz)
{
	if (st == NULL) return 0;

	/* Samla unika tidigare operatörer från loggen (nyast först) + stationssignal */
	char ops[32][32];
	int op_counts[32];
	int op_cnt = 0;

	if (st->call[0] != '\0') {
		copy_upper_str(ops[op_cnt], sizeof(ops[0]), st->call);
		trim_str(ops[op_cnt]);
		op_counts[op_cnt] = 0;
		if (ops[op_cnt][0] != '\0') op_cnt++;
	}
	if (st->operator_call[0] != '\0') {
		char cur_op[32];
		copy_upper_str(cur_op, sizeof(cur_op), st->operator_call);
		trim_str(cur_op);
		int exists = 0;
		for (int i = 0; i < op_cnt; ++i) {
			if (strcmp(ops[i], cur_op) == 0) { exists = 1; break; }
		}
		if (!exists && cur_op[0] != '\0' && op_cnt < 32) {
			copy_str(ops[op_cnt], sizeof(ops[0]), cur_op);
			op_counts[op_cnt] = 0;
			op_cnt++;
		}
	}
	if (log_list != NULL) {
		for (size_t i = log_list->count; i > 0; --i) {
			const char *o = qso_effective_operator(&log_list->items[i - 1], st);
			if (o[0] == '\0') continue;
			char up[32];
			copy_upper_str(up, sizeof(up), o);
			trim_str(up);
			if (up[0] == '\0') continue;
			int idx = -1;
			for (int j = 0; j < op_cnt; ++j) {
				if (strcmp(ops[j], up) == 0) { idx = j; break; }
			}
			if (idx >= 0) {
				op_counts[idx]++;
			} else if (op_cnt < 32) {
				copy_str(ops[op_cnt], sizeof(ops[0]), up);
				op_counts[op_cnt] = 1;
				op_cnt++;
			}
		}
	}

	char input[32];
	copy_upper_str(input, sizeof(input), station_effective_operator(st));
	trim_str(input);
	int cursor = utf8_display_width(input);
	int sel = -1;
	int scroll = 0;

	while (1) {
		int list_rows = (op_cnt > 8) ? 8 : op_cnt;
		int win_w = 54;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 36) win_w = 36;
		int win_h = 9 + (list_rows > 0 ? list_rows + 1 : 0);
		if (win_h > LINES - 2) {
			list_rows = LINES - 12;
			if (list_rows < 0) list_rows = 0;
			win_h = 9 + (list_rows > 0 ? list_rows + 1 : 0);
		}
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, "Byt aktiv operatör (OP)", 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 1, left_x + 2, "Station: ");
		attroff(COLOR_PAIR(CP_LABEL));
		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(top_y + 1, left_x + 11, "%s", st->call[0] ? st->call : "-");
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 3, left_x + 2, "Operatör:");
		attroff(COLOR_PAIR(CP_LABEL));

		int fld_x = left_x + 12;
		int fld_w = win_w - 15;
		if (fld_w > 24) fld_w = 24;
		if (fld_w < 10) fld_w = 10;
		attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		mvhline(top_y + 3, fld_x, ' ', fld_w);
		mvprintw(top_y + 3, fld_x, "%-*.*s", fld_w, fld_w, input);
		attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 4, left_x + 2, "(Tomt = använd stationssignal %s)", st->call[0] ? st->call : "");
		attroff(COLOR_PAIR(CP_LABEL));

		int list_y = top_y + 6;
		if (list_rows > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(list_y - 1, left_x + 2, "Tidigare operatörer (Upp/Ned):");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

			if (sel >= 0 && sel < scroll) scroll = sel;
			if (sel >= scroll + list_rows) scroll = sel - list_rows + 1;
			if (scroll < 0) scroll = 0;

			for (int i = 0; i < list_rows && (scroll + i) < op_cnt; ++i) {
				int idx = scroll + i;
				int is_s = (idx == sel);
				attron(COLOR_PAIR(is_s ? CP_LOG_SELECTED : CP_MAIN_BG) | (is_s ? A_BOLD : 0));
				mvhline(list_y + i, left_x + 2, ' ', win_w - 4);
				if (op_counts[idx] > 0) {
					mvprintw(list_y + i, left_x + 3, "%-14s (%d QSO)", ops[idx], op_counts[idx]);
				} else {
					mvprintw(list_y + i, left_x + 3, "%-14s (station)", ops[idx]);
				}
				attroff(COLOR_PAIR(is_s ? CP_LOG_SELECTED : CP_MAIN_BG) | (is_s ? A_BOLD : 0));
			}
		}

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + win_h - 2, left_x + 2, "Enter=Byt operatör   Esc=Avbryt");
		attroff(COLOR_PAIR(CP_LABEL));

		int cur_x = fld_x + cursor;
		if (cur_x > fld_x + fld_w - 1) cur_x = fld_x + fld_w - 1;
		curs_set(1);
		move(top_y + 3, cur_x);
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(200, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (rc == KEY_CODE_YES && wch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK && (mev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED))) {
				if (list_rows > 0 && mev.y >= list_y && mev.y < list_y + list_rows &&
				    mev.x >= left_x + 2 && mev.x < left_x + win_w - 2) {
					int idx = scroll + (mev.y - list_y);
					if (idx >= 0 && idx < op_cnt) {
						sel = idx;
						copy_str(input, sizeof(input), ops[idx]);
						cursor = utf8_display_width(input);
						/* Enkelklick väljer och bekräftar */
						wch = '\n';
						rc = OK;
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

		if (wch == 27) {
			return 0;
		} else if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return 0;
		} else if (wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			trim_str(input);
			to_upper_str(input);
			if (input[0] == '\0' || strcasecmp(input, st->call) == 0) {
				st->operator_call[0] = '\0';
			} else {
				copy_str(st->operator_call, sizeof(st->operator_call), input);
			}
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, "Aktiv operatör: %s",
					 station_effective_operator(st));
			}
			return 1;
		} else if (rc == KEY_CODE_YES && wch == KEY_DOWN && op_cnt > 0) {
			sel = (sel + 1) % op_cnt;
			copy_str(input, sizeof(input), ops[sel]);
			cursor = utf8_display_width(input);
		} else if (rc == KEY_CODE_YES && wch == KEY_UP && op_cnt > 0) {
			sel = (sel <= 0) ? (op_cnt - 1) : (sel - 1);
			copy_str(input, sizeof(input), ops[sel]);
			cursor = utf8_display_width(input);
		} else if (rc == KEY_CODE_YES && wch == KEY_LEFT) {
			if (cursor > 0) cursor--;
		} else if (rc == KEY_CODE_YES && wch == KEY_RIGHT) {
			int len = utf8_display_width(input);
			if (cursor < len) cursor++;
		} else if (rc == KEY_CODE_YES && wch == KEY_HOME) {
			cursor = 0;
		} else if (rc == KEY_CODE_YES && wch == KEY_END) {
			cursor = utf8_display_width(input);
		} else if ((rc == KEY_CODE_YES && wch == KEY_BACKSPACE) || wch == 127 || wch == '\b') {
			if (cursor > 0) {
				size_t len = strlen(input);
				if ((size_t)cursor <= len) {
					memmove(input + cursor - 1, input + cursor, len - (size_t)cursor + 1);
					cursor--;
					sel = -1;
				}
			}
		} else if (rc == KEY_CODE_YES && wch == KEY_DC) {
			size_t len = strlen(input);
			if ((size_t)cursor < len) {
				memmove(input + cursor, input + cursor + 1, len - (size_t)cursor);
				sel = -1;
			}
		} else if (rc == OK && wch >= 32 && wch < 127 && !isspace((int)wch)) {
			size_t len = strlen(input);
			if (len + 1 < sizeof(input) && len < 20) {
				char c = (char)toupper((int)wch);
				memmove(input + cursor + 1, input + cursor, len - (size_t)cursor + 1);
				input[cursor++] = c;
				sel = -1;
			}
		}
	}
}

/**
 * @brief Visar nätverksstatusmodal för Multi-op LAN-synk med anslutna peers, OP, band och koordinator.
 */
void run_net_sync_status_modal(const StationSettings *st)
{
	while (1) {
		NetSyncStatus nst;
		net_sync_get_status(&nst);

		int win_w = 76;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 50) win_w = 50;
		int rows = (nst.peer_count > 0) ? nst.peer_count : 1;
		if (rows > 10) rows = 10;
		int has_warn = (nst.last_warning[0] != '\0');
		int warn_lines = 0;
		if (has_warn) {
			int wmax = win_w - 4;
			warn_lines = (wmax > 0 && utf8_display_width(nst.last_warning) > wmax) ? 2 : 1;
		}
		int win_h = 11 + rows + (warn_lines > 0 ? (warn_lines + 1) : 0);
		if (win_h > LINES - 2) win_h = LINES - 2;
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, "Multi-op LAN-synk (P2P-mesh)", 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(top_y + 1, left_x + 2, "Nod: %.16s  Status: %s  Protokoll: v%d",
			 nst.node_id[0] ? nst.node_id : "-",
			 nst.running ? "AKTIV" : "AV",
			 NET_SYNC_PROTO_VERSION);
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 2, left_x + 2, "Bind: %s  UDP: %d  TCP: %d  OP: %s  Roll: %s",
			 nst.bind_addr[0] ? nst.bind_addr : "0.0.0.0",
			 nst.udp_port, nst.tcp_port,
			 station_effective_operator(st),
			 nst.is_coordinator ? "KOORDINATOR (*)" : "Peer");
		mvprintw(top_y + 3, left_x + 2, "Logg: %s  PIN: %s",
			 (st && st->db_name[0]) ? st->db_name : "qsolog.sq3",
			 (st && st->net_sync.pin[0]) ? "Satt" : "Av (tom)");
		attroff(COLOR_PAIR(CP_LABEL));

		int y = top_y + 5;
		attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
		mvhline(y, left_x + 2, ' ', win_w - 4);
		mvprintw(y, left_x + 2, "%-15s %-9s %-14s %-8s %-7s %s",
			 "IP-adress", "OP", "Band/Frekv", "Version", "Roll", "Synk");
		attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
		y++;

		if (nst.peer_count == 0) {
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(y, left_x + 2, "Inga anslutna peers ännu (lyssnar på UDP %d)...", nst.udp_port);
			attroff(COLOR_PAIR(CP_LABEL));
			y++;
		} else {
			for (int i = 0; i < nst.peer_count && i < rows; ++i) {
				const NetSyncPeerInfo *p = &nst.peers[i];
				char bf[32];
				if (p->freq[0] && p->band[0]) snprintf(bf, sizeof(bf), "%s %s", p->band, p->freq);
				else if (p->band[0]) copy_str(bf, sizeof(bf), p->band);
				else copy_str(bf, sizeof(bf), "-");
				attron(COLOR_PAIR(CP_MAIN_BG));
				mvprintw(y++, left_x + 2, "%-15.15s %-9.9s %-14.14s %-8.8s %-7s %s",
					 p->ip,
					 p->op_call[0] ? p->op_call : "-",
					 bf,
					 p->app_version[0] ? p->app_version : "-",
					 p->is_coordinator ? "Koord*" : "Peer",
					 p->synced ? "OK" : "...");
				attroff(COLOR_PAIR(CP_MAIN_BG));
			}
		}

		if (has_warn && y + 1 < top_y + win_h - 2) {
			int wmax = win_w - 4;
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			if (wmax > 0 && utf8_display_width(nst.last_warning) <= wmax) {
				mvprintw(y + 1, left_x + 2, "%s", nst.last_warning);
			} else if (wmax > 10) {
				/* Radbryt varning över 2 rader vid mellanslag om möjligt */
				int split = 0;
				int last_sp = -1;
				int col_w = 0;
				for (int i = 0; nst.last_warning[i] != '\0'; ) {
					unsigned char c = (unsigned char)nst.last_warning[i];
					int clen = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
					if (col_w + 1 > wmax) break;
					if (c == ' ') last_sp = i;
					i += clen;
					split = i;
					col_w++;
				}
				int line1_end = (last_sp > wmax / 2) ? last_sp : split;
				mvprintw(y + 1, left_x + 2, "%.*s", line1_end, nst.last_warning);
				const char *rest = nst.last_warning + line1_end;
				while (*rest == ' ') rest++;
				if (*rest && y + 2 < top_y + win_h - 2) {
					mvprintw(y + 2, left_x + 2, "%.*s", wmax, rest);
				}
			}
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + win_h - 2, left_x + 2, "[S] Forcera full synk   Esc/Enter = Stäng");
		attroff(COLOR_PAIR(CP_LABEL));

		curs_set(0);
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(300, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (wch == 's' || wch == 'S') {
			net_sync_force_full_sync();
			continue;
		}
		if (wch == 27 || wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			return;
		}
		if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return;
		}
	}
}
