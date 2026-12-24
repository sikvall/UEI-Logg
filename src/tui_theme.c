/**
 * @file tui_theme.c
 * @brief Färgscheman: temanam, egen profil och applicering av ncurses-färgpar.
 */

#include "tui.h"
#include "i18n.h"
#include "theme_editor.h"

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

const char *theme_display_name(int idx)
{
	if (idx < 0 || idx >= THEME_COUNT) {
		idx = THEME_DEFAULT;
	}
	return i18n((MsgId)(MSG_THEME_0 + idx));
}

static CustomTheme g_custom_theme;
static int g_custom_theme_init = 0;

/**
 * @brief Kopierar och lagrar aktiv egen färgprofil (CustomTheme) för användning vid temabyte.
 */
void tui_set_custom_theme(const CustomTheme *ct)
{
	if (ct != NULL) {
		g_custom_theme = *ct;
		g_custom_theme_init = 1;
	}
}

static int s_active_theme = THEME_DEFAULT;

/**
 * @brief Aktiverar och konfigurerar ett av de tillgängliga färgschemana i ncurses.
 * Inkluderar UEI-tema, modern gråskala, retro ambra, arktisk natt, field day,
 * crimson mörkerläge, solarized dark, dracula, militärradio och egen färgprofil.
 * @param theme_idx Index på schemat (0..THEME_COUNT-1).
 */
void tui_apply_color_theme(int theme_idx)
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

	/* Färgpar för radio/CAT-, CLU- & LAN-indikator i översta statusraden (kontrastanpassad för ljus/mörk topplist) */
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
	short clu_lan_fg = light_tb ? ((COLORS >= 256) ? 136 : COLOR_YELLOW)
				    : ((COLORS >= 256) ? 226 : COLOR_YELLOW);
	if (clu_lan_fg == tb_bg)
		clu_lan_fg = light_tb ? COLOR_BLACK : COLOR_WHITE;
	init_pair(CP_TOPBAR_CLU_LAN, clu_lan_fg, tb_bg);

	bkgd(COLOR_PAIR(CP_MAIN_BG));
}

/**
 * @brief Returnerar index för det färgschema som senast applicerades.
 */
int tui_active_theme(void)
{
	return s_active_theme;
}

