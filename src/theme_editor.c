/**
 * @file theme_editor.c
 * @brief Interaktiv editor för användaranpassade färgprofiler med realtidsförhandsgranskning.
 */

#include "theme_editor.h"
#include "help.h"
#include "tui.h"
#include "util.h"
#include <ncurses.h>
#include <stdio.h>
#include <string.h>

typedef struct {
	const char *name; /**< Namn på färgen på svenska */
	short color_256;  /**< Färgkod i 256-färgers terminal */
	short color_8;    /**< Färgkod i 8-färgers terminal (fallback) */
} ColorOption;

static const ColorOption PALETTE[CUSTOM_PALETTE_SIZE] = {
	{ "Svart",              COLOR_BLACK, COLOR_BLACK },
	{ "Kritvit",            255,         COLOR_WHITE },
	{ "Ljusgrå",            250,         COLOR_WHITE },
	{ "Mörkgrå",            236,         COLOR_BLACK },
	{ "Marinblå (Mörk)",    17,          COLOR_BLUE },
	{ "Havsblå",            24,          COLOR_BLUE },
	{ "Klarblå",            33,          COLOR_BLUE },
	{ "Ljusblå (Frost)",    117,         COLOR_CYAN },
	{ "Cyan (Turkos)",      37,          COLOR_CYAN },
	{ "Elcyan (Neon)",      87,          COLOR_CYAN },
	{ "Fosforgrön",         84,          COLOR_GREEN },
	{ "Skogsgrön",          29,          COLOR_GREEN },
	{ "Fältgrön (Oliv)",    107,         COLOR_GREEN },
	{ "Bärnsten / Guld",    178,         COLOR_YELLOW },
	{ "Solgul (Klar)",      221,         COLOR_YELLOW },
	{ "Orange (Varm)",      208,         COLOR_YELLOW },
	{ "Tegelröd",           167,         COLOR_RED },
	{ "Klar röd",           196,         COLOR_RED },
	{ "Korallrosa",         212,         COLOR_MAGENTA },
	{ "Neonlila / Violett", 141,         COLOR_MAGENTA },
	{ "Plommon / Mauve",    134,         COLOR_MAGENTA },
	{ "Vintage Brun",       235,         COLOR_BLACK }
};

#define CUSTOM_SLOT_COUNT 19

static const char * const SLOT_NAMES[CUSTOM_SLOT_COUNT] = {
	"Huvudbakgrund",
	"Normal text",
	"Normala ramar",
	"Aktiv ram (Fokus)",
	"Titlar & rubriker",
	"Fältetiketter",
	"Aktivt fält (Bakgrund)",
	"Aktivt fält (Text)",
	"Vald loggrad (Bakgrund)",
	"Vald loggrad (Text)",
	"Titelrad (Bakgrund)",
	"Titelrad (Text)",
	"Status OK / bock",
	"Varning / Felmarkör",
	"Statusrad (Bakgrund)",
	"Statusrad (Text)",
	"Grön QSO-rad (Bakgrund)",
	"Gul QSO-rad (Bakgrund)",
	"Röd QSO-rad (Bakgrund)"
};

/**
 * @brief Returnerar en läsbar kontrasterande förgrundsfärg (svart eller kritvit) för ett palettindex.
 */
static short get_contrast_fg_for_bg(int idx)
{
	if (idx < 0) idx = 0;
	if (idx >= CUSTOM_PALETTE_SIZE) idx = CUSTOM_PALETTE_SIZE - 1;
	static const int IS_LIGHT[CUSTOM_PALETTE_SIZE] = {
		0, 1, 1, 0, 0, 0, 0, 1, 0, 1, 1,
		0, 1, 1, 1, 1, 0, 0, 1, 0, 0, 0
	};
	return IS_LIGHT[idx] ? COLOR_BLACK : ((COLORS >= 256) ? 255 : COLOR_WHITE);
}

/**
 * @brief Översätter ett palettindex (0..CUSTOM_PALETTE_SIZE-1) till aktiv 256- eller 8-färgskod.
 */
static short get_palette_color(int idx)
{
	if (idx < 0) idx = 0;
	if (idx >= CUSTOM_PALETTE_SIZE) idx = CUSTOM_PALETTE_SIZE - 1;
	return (COLORS >= 256) ? PALETTE[idx].color_256 : PALETTE[idx].color_8;
}

/**
 * @brief Returnerar en något ljusare bakgrundsfärg för ohanterade/nya loggrader.
 */
static short get_lighter_bg_color(int idx)
{
	if (idx < 0) idx = 0;
	if (idx >= CUSTOM_PALETTE_SIZE) idx = CUSTOM_PALETTE_SIZE - 1;
	if (COLORS < 256) return PALETTE[idx].color_8;

	static const short LIGHTER_256[CUSTOM_PALETTE_SIZE] = {
		235, /* 0:  Svart -> mörk kolgrå */
		254, /* 1:  Kritvit -> mjuk vit */
		253, /* 2:  Ljusgrå -> ljusare grå */
		238, /* 3:  Mörkgrå -> något ljusare grå */
		18,  /* 4:  Marinblå (Mörk, 17) -> något ljusare marinblå (18) */
		25,  /* 5:  Havsblå (24) -> något ljusare havsblå (25) */
		39,  /* 6:  Klarblå (33) -> ljusare blå (39) */
		153, /* 7:  Ljusblå (117) -> isblå (153) */
		44,  /* 8:  Cyan (37) -> ljusare cyan (44) */
		123, /* 9:  Elcyan (87) -> ljusare neoncyan (123) */
		120, /* 10: Fosforgrön (84) -> ljusare grön (120) */
		35,  /* 11: Skogsgrön (29) -> ljusare skogsgrön (35) */
		143, /* 12: Fältgrön (107) -> ljusare oliv (143) */
		214, /* 13: Bärnsten (178) -> ljusare guld (214) */
		228, /* 14: Solgul (221) -> ljusare gul (228) */
		214, /* 15: Orange (208) -> ljusare orange (214) */
		174, /* 16: Tegelröd (167) -> ljusare röd (174) */
		203, /* 17: Klar röd (196) -> ljusare röd (203) */
		218, /* 18: Korallrosa (212) -> ljusare rosa (218) */
		147, /* 19: Neonlila (141) -> ljusare lila (147) */
		140, /* 20: Plommon (134) -> ljusare plommon (140) */
		237  /* 21: Vintage Brun (235) -> något ljusare mörkbrun/grå (237) */
	};
	return LIGHTER_256[idx];
}

/**
 * @brief Läser palettindexet för angiven färgzon (slot 0..13) med säker gränskontroll.
 */
static int get_slot_val(const CustomTheme *ct, int slot)
{
	int v = 0;
	switch (slot) {
	case 0: v = ct->bg_main; break;
	case 1: v = ct->fg_text; break;
	case 2: v = ct->border; break;
	case 3: v = ct->border_active; break;
	case 4: v = ct->title; break;
	case 5: v = ct->label; break;
	case 6: v = ct->field_act_bg; break;
	case 7: v = ct->field_act_fg; break;
	case 8: v = ct->sel_bg; break;
	case 9: v = ct->sel_fg; break;
	case 10: v = ct->topbar_bg; break;
	case 11: v = ct->topbar_fg; break;
	case 12: v = ct->status_ok; break;
	case 13: v = ct->status_warn; break;
	case 14: v = ct->status_bar_bg; break;
	case 15: v = ct->status_bar_fg; break;
	case 16: v = ct->row_green_bg; break;
	case 17: v = ct->row_yellow_bg; break;
	case 18: v = ct->row_red_bg; break;
	default: v = 0; break;
	}
	if (v < 0 || v >= CUSTOM_PALETTE_SIZE) v = 0;
	return v;
}

/**
 * @brief Sätter palettindexet för angiven färgzon (slot 0..13) med säker gränskontroll.
 */
static void set_slot_val(CustomTheme *ct, int slot, int val)
{
	if (val < 0) val = 0;
	if (val >= CUSTOM_PALETTE_SIZE) val = CUSTOM_PALETTE_SIZE - 1;
	switch (slot) {
	case 0: ct->bg_main = val; break;
	case 1: ct->fg_text = val; break;
	case 2: ct->border = val; break;
	case 3: ct->border_active = val; break;
	case 4: ct->title = val; break;
	case 5: ct->label = val; break;
	case 6: ct->field_act_bg = val; break;
	case 7: ct->field_act_fg = val; break;
	case 8: ct->sel_bg = val; break;
	case 9: ct->sel_fg = val; break;
	case 10: ct->topbar_bg = val; break;
	case 11: ct->topbar_fg = val; break;
	case 12: ct->status_ok = val; break;
	case 13: ct->status_warn = val; break;
	case 14: ct->status_bar_bg = val; break;
	case 15: ct->status_bar_fg = val; break;
	case 16: ct->row_green_bg = val; break;
	case 17: ct->row_yellow_bg = val; break;
	case 18: ct->row_red_bg = val; break;
	default: break;
	}
}

/**
 * @brief Initierar CustomTheme med UEI-standardfärger.
 */
void custom_theme_init_defaults(CustomTheme *ct)
{
	if (ct == NULL) return;
	ct->bg_main       = 4;  /* Marinblå (Mörk) */
	ct->fg_text       = 14; /* Solgul (Klar) */
	ct->border        = 11; /* Skogsgrön */
	ct->border_active = 13; /* Bärnsten / Guld */
	ct->title         = 1;  /* Kritvit */
	ct->label         = 14; /* Solgul (Klar) */
	ct->field_act_bg  = 3;  /* Mörkgrå */
	ct->field_act_fg  = 15; /* Orange (Varm) */
	ct->sel_bg        = 5;  /* Havsblå */
	ct->sel_fg        = 15; /* Orange (Varm) */
	ct->topbar_bg     = 2;  /* Ljusgrå */
	ct->topbar_fg     = 3;  /* Mörkgrå */
	ct->status_ok     = 11; /* Skogsgrön */
	ct->status_warn   = 17; /* Klar röd */
	ct->status_bar_bg = 16; /* Tegelröd */
	ct->status_bar_fg = 1;  /* Kritvit */
	ct->row_green_bg  = 11; /* Skogsgrön */
	ct->row_yellow_bg = 13; /* Bärnsten / Guld */
	ct->row_red_bg    = 16; /* Tegelröd */
}

/**
 * @brief Laddar en av de fördefinierade basmallarna (0..7) in i CustomTheme.
 */
void custom_theme_init_preset(CustomTheme *ct, int preset)
{
	if (ct == NULL) return;
	custom_theme_init_defaults(ct);
	switch (preset) {
	case 0: /* UEI-tema (Standard) */
		custom_theme_init_defaults(ct);
		break;
	case 1: /* Klassisk Blå (Borland) */
		ct->bg_main = 4; ct->fg_text = 14; ct->border = 8; ct->border_active = 1;
		ct->title = 1; ct->label = 8; ct->field_act_bg = 8; ct->field_act_fg = 0;
		ct->sel_bg = 8; ct->sel_fg = 0; ct->topbar_bg = 2; ct->topbar_fg = 0;
		ct->status_ok = 10; ct->status_warn = 17;
		break;
	case 2: /* Marinblå (Solarized) */
		ct->bg_main = 4; ct->fg_text = 2; ct->border = 3; ct->border_active = 8;
		ct->title = 8; ct->label = 6; ct->field_act_bg = 8; ct->field_act_fg = 0;
		ct->sel_bg = 5; ct->sel_fg = 1; ct->topbar_bg = 8; ct->topbar_fg = 0;
		ct->status_ok = 10; ct->status_warn = 16;
		break;
	case 3: /* Neon Skymning (Dracula) */
		ct->bg_main = 3; ct->fg_text = 1; ct->border = 7; ct->border_active = 19;
		ct->title = 9; ct->label = 18; ct->field_act_bg = 0; ct->field_act_fg = 9;
		ct->sel_bg = 19; ct->sel_fg = 0; ct->topbar_bg = 19; ct->topbar_fg = 0;
		ct->status_ok = 10; ct->status_warn = 17;
		break;
	case 4: /* Fältgrön (Militär) */
		ct->bg_main = 0; ct->fg_text = 2; ct->border = 11; ct->border_active = 13;
		ct->title = 13; ct->label = 12; ct->field_act_bg = 13; ct->field_act_fg = 0;
		ct->sel_bg = 12; ct->sel_fg = 1; ct->topbar_bg = 13; ct->topbar_fg = 0;
		ct->status_ok = 12; ct->status_warn = 16;
		break;
	case 5: /* Fosforgrön (Matrix) */
		ct->bg_main = 0; ct->fg_text = 10; ct->border = 10; ct->border_active = 1;
		ct->title = 10; ct->label = 10; ct->field_act_bg = 10; ct->field_act_fg = 0;
		ct->sel_bg = 10; ct->sel_fg = 0; ct->topbar_bg = 10; ct->topbar_fg = 0;
		ct->status_ok = 10; ct->status_warn = 17;
		break;
	case 6: /* Ambra CRT (Orange) */
		ct->bg_main = 0; ct->fg_text = 15; ct->border = 15; ct->border_active = 15;
		ct->title = 15; ct->label = 15; ct->field_act_bg = 15; ct->field_act_fg = 0;
		ct->sel_bg = 15; ct->sel_fg = 0; ct->topbar_bg = 15; ct->topbar_fg = 0;
		ct->status_ok = 15; ct->status_warn = 17;
		break;
	case 7: /* Mörkerläge (Crimson Night) */
		ct->bg_main = 0; ct->fg_text = 16; ct->border = 16; ct->border_active = 17;
		ct->title = 17; ct->label = 16; ct->field_act_bg = 17; ct->field_act_fg = 0;
		ct->sel_bg = 16; ct->sel_fg = 0; ct->topbar_bg = 16; ct->topbar_fg = 0;
		ct->status_ok = 16; ct->status_warn = 17;
		break;
	default:
		custom_theme_init_defaults(ct);
		break;
	}
}

/**
 * @brief Hjälpare som kontrollerar att två palettindex inte är identiska eller kolliderar i mörk-på-mörk / ljus-på-ljus.
 */
static int palette_pair_is_readable(int fg_idx, int bg_idx)
{
	if (fg_idx < 0 || fg_idx >= CUSTOM_PALETTE_SIZE) return 0;
	if (bg_idx < 0 || bg_idx >= CUSTOM_PALETTE_SIZE) return 0;
	if (fg_idx == bg_idx) return 0;
	if (PALETTE[fg_idx].color_256 == PALETTE[bg_idx].color_256) return 0;
	if (has_colors() && get_palette_color(fg_idx) == get_palette_color(bg_idx)) return 0;

	/* Förhindra svart/mörkgrå/mörkbrun mot varandra samt kritvit mot ljusgrå */
	int fg_near_black = (fg_idx == 0 || fg_idx == 3 || fg_idx == 21);
	int bg_near_black = (bg_idx == 0 || bg_idx == 3 || bg_idx == 21);
	if (fg_near_black && bg_near_black) return 0;

	int fg_near_white = (fg_idx == 1 || fg_idx == 2);
	int bg_near_white = (bg_idx == 1 || bg_idx == 2);
	if (fg_near_white && bg_near_white) return 0;

	return 1;
}

/**
 * @brief Returnerar 1 om en CustomTheme är tillräckligt kontrasterande för att rita editorns egna menyer läsbart.
 */
int custom_theme_is_ui_readable(const CustomTheme *ct)
{
	if (ct == NULL) return 0;
	if (!palette_pair_is_readable(ct->fg_text, ct->bg_main)) return 0;
	if (!palette_pair_is_readable(ct->label, ct->bg_main)) return 0;
	if (!palette_pair_is_readable(ct->title, ct->bg_main)) return 0;
	if (!palette_pair_is_readable(ct->border_active, ct->bg_main)) return 0;
	if (!palette_pair_is_readable(ct->sel_fg, ct->sel_bg)) return 0;
	if (!palette_pair_is_readable(ct->topbar_fg, ct->topbar_bg)) return 0;
	return 1;
}

/**
 * @brief Fyller samtliga 19 färgzoner i out utifrån valt tema (0..14 = inbyggda teman, 15 = sparad egen profil).
 */
void custom_theme_from_theme(int theme_idx, const CustomTheme *saved_custom, CustomTheme *out)
{
	if (out == NULL) return;
	custom_theme_init_defaults(out);

	switch (theme_idx) {
	case 0: /* 1. UEI-tema */
		custom_theme_init_defaults(out);
		break;

	case 1: /* 2. Turbo Pascal (MC Default) */
		out->bg_main = 4;        out->fg_text = 1;
		out->border = 9;         out->border_active = 1;
		out->title = 14;         out->label = 9;
		out->field_act_bg = 8;   out->field_act_fg = 0;
		out->sel_bg = 8;         out->sel_fg = 0;
		out->topbar_bg = 2;      out->topbar_fg = 0;
		out->status_ok = 10;     out->status_warn = 17;
		out->status_bar_bg = 16; out->status_bar_fg = 14;
		break;

	case 2: /* 3. MC Darkfar (Svart/Blå) */
		out->bg_main = 0;        out->fg_text = 1;
		out->border = 6;         out->border_active = 9;
		out->title = 9;          out->label = 1;
		out->field_act_bg = 8;   out->field_act_fg = 0;
		out->sel_bg = 5;         out->sel_fg = 1;
		out->topbar_bg = 5;      out->topbar_fg = 1;
		out->status_ok = 10;     out->status_warn = 17;
		out->status_bar_bg = 17; out->status_bar_fg = 1;
		break;

	case 3: /* 4. MC Gotar (Svart/Gul) */
		out->bg_main = 0;        out->fg_text = 14;
		out->border = 2;         out->border_active = 14;
		out->title = 14;         out->label = 1;
		out->field_act_bg = 14;  out->field_act_fg = 0;
		out->sel_bg = 14;        out->sel_fg = 0;
		out->topbar_bg = 14;     out->topbar_fg = 0;
		out->status_ok = 10;     out->status_warn = 17;
		out->status_bar_bg = 17; out->status_bar_fg = 1;
		break;

	case 4: /* 5. MC Sand (Ljusgrå/Blå) */
		out->bg_main = 2;        out->fg_text = 0;
		out->border = 5;         out->border_active = 0;
		out->title = 5;          out->label = 0;
		out->field_act_bg = 5;   out->field_act_fg = 1;
		out->sel_bg = 5;         out->sel_fg = 1;
		out->topbar_bg = 5;      out->topbar_fg = 1;
		out->status_ok = 11;     out->status_warn = 17;
		out->status_bar_bg = 17; out->status_bar_fg = 1;
		break;

	case 5: /* 6. MC Matrix (Fosforgrön) */
		out->bg_main = 0;        out->fg_text = 10;
		out->border = 11;        out->border_active = 1;
		out->title = 1;          out->label = 10;
		out->field_act_bg = 10;  out->field_act_fg = 0;
		out->sel_bg = 10;        out->sel_fg = 0;
		out->topbar_bg = 10;     out->topbar_fg = 0;
		out->status_ok = 10;     out->status_warn = 17;
		out->status_bar_bg = 17; out->status_bar_fg = 1;
		break;

	case 6: /* 7. Ljust (Grå/Orange/Blå) */
		out->bg_main = 2;        out->fg_text = 0;
		out->border = 15;        out->border_active = 6;
		out->title = 6;          out->label = 0;
		out->field_act_bg = 6;   out->field_act_fg = 1;
		out->sel_bg = 6;         out->sel_fg = 1;
		out->topbar_bg = 5;      out->topbar_fg = 1;
		out->status_ok = 11;     out->status_warn = 17;
		out->status_bar_bg = 17; out->status_bar_fg = 1;
		break;

	case 7: /* 8. Monokrom gråskala */
		out->bg_main = 0;        out->fg_text = 2;
		out->border = 2;         out->border_active = 1;
		out->title = 1;          out->label = 2;
		out->field_act_bg = 1;   out->field_act_fg = 0;
		out->sel_bg = 2;         out->sel_fg = 0;
		out->topbar_bg = 2;      out->topbar_fg = 0;
		out->status_ok = 1;      out->status_warn = 2;
		out->status_bar_bg = 1;  out->status_bar_fg = 0;
		out->row_green_bg = 3;   out->row_yellow_bg = 2; out->row_red_bg = 3;
		break;

	case 8: /* 9. Ambra (Retro CRT) */
		out->bg_main = 0;        out->fg_text = 15;
		out->border = 13;        out->border_active = 15;
		out->title = 14;         out->label = 15;
		out->field_act_bg = 15;  out->field_act_fg = 0;
		out->sel_bg = 15;        out->sel_fg = 0;
		out->topbar_bg = 15;     out->topbar_fg = 0;
		out->status_ok = 15;     out->status_warn = 17;
		out->status_bar_bg = 15; out->status_bar_fg = 0;
		break;

	case 9: /* 10. Arktisk Natt (Nord Frost) */
		out->bg_main = 3;        out->fg_text = 1;
		out->border = 6;         out->border_active = 7;
		out->title = 7;          out->label = 9;
		out->field_act_bg = 7;   out->field_act_fg = 0;
		out->sel_bg = 7;         out->sel_fg = 0;
		out->topbar_bg = 7;      out->topbar_fg = 0;
		out->status_ok = 10;     out->status_warn = 16;
		out->status_bar_bg = 16; out->status_bar_fg = 1;
		break;

	case 10: /* 11. Field Day (Vintage Radio) */
		out->bg_main = 21;       out->fg_text = 2;
		out->border = 13;        out->border_active = 14;
		out->title = 15;         out->label = 13;
		out->field_act_bg = 13;  out->field_act_fg = 0;
		out->sel_bg = 13;        out->sel_fg = 0;
		out->topbar_bg = 13;     out->topbar_fg = 0;
		out->status_ok = 12;     out->status_warn = 16;
		out->status_bar_bg = 16; out->status_bar_fg = 1;
		break;

	case 11: /* 12. Mörkerläge (Crimson Night) */
		out->bg_main = 0;        out->fg_text = 16;
		out->border = 16;        out->border_active = 17;
		out->title = 17;         out->label = 16;
		out->field_act_bg = 17;  out->field_act_fg = 0;
		out->sel_bg = 16;        out->sel_fg = 0;
		out->topbar_bg = 16;     out->topbar_fg = 0;
		out->status_ok = 16;     out->status_warn = 17;
		out->status_bar_bg = 17; out->status_bar_fg = 0;
		break;

	case 12: /* 13. Solarized Dark (Djuphav) */
		out->bg_main = 21;       out->fg_text = 2;
		out->border = 5;         out->border_active = 8;
		out->title = 8;          out->label = 6;
		out->field_act_bg = 8;   out->field_act_fg = 0;
		out->sel_bg = 5;         out->sel_fg = 1;
		out->topbar_bg = 8;      out->topbar_fg = 0;
		out->status_ok = 12;     out->status_warn = 16;
		out->status_bar_bg = 16; out->status_bar_fg = 1;
		break;

	case 13: /* 14. Dracula (Neon Skymning) */
		out->bg_main = 3;        out->fg_text = 1;
		out->border = 5;         out->border_active = 19;
		out->title = 7;          out->label = 18;
		out->field_act_bg = 7;   out->field_act_fg = 0;
		out->sel_bg = 20;        out->sel_fg = 1;
		out->topbar_bg = 19;     out->topbar_fg = 0;
		out->status_ok = 10;     out->status_warn = 16;
		out->status_bar_bg = 16; out->status_bar_fg = 1;
		break;

	case 14: /* 15. Militärradio (Fältgrön) */
		out->bg_main = 21;       out->fg_text = 2;
		out->border = 11;        out->border_active = 13;
		out->title = 13;         out->label = 12;
		out->field_act_bg = 13;  out->field_act_fg = 0;
		out->sel_bg = 11;        out->sel_fg = 14;
		out->topbar_bg = 13;     out->topbar_fg = 0;
		out->status_ok = 12;     out->status_warn = 16;
		out->status_bar_bg = 16; out->status_bar_fg = 2;
		break;

	case THEME_CUSTOM:
		if (saved_custom != NULL) {
			/* Om en sparad profil är helt nollställd/degenererad (t.ex. 0,0,0,0... = Svart på Svart)
			 * faller vi tillbaka på läsbara standardfärger i stället för en svart oläslig profil. */
			int all_same = (saved_custom->bg_main == saved_custom->fg_text &&
					saved_custom->bg_main == saved_custom->title &&
					saved_custom->bg_main == saved_custom->label &&
					saved_custom->sel_bg  == saved_custom->sel_fg);
			if (!all_same) {
				*out = *saved_custom;
				for (int s = 0; s < CUSTOM_SLOT_COUNT; ++s) {
					set_slot_val(out, s, get_slot_val(out, s));
				}
			}
		}
		break;

	default:
		custom_theme_init_defaults(out);
		break;
	}
}

/**
 * @brief Applicerar samtliga ncurses-färgpar utifrån en CustomTheme-profil.
 */
void apply_custom_theme_pairs(const CustomTheme *ct)
{
	if (!has_colors() || ct == NULL) return;
	start_color();

	short c_bg_main       = get_palette_color(ct->bg_main);
	short c_bg_new        = get_lighter_bg_color(ct->bg_main);
	short c_fg_text       = get_palette_color(ct->fg_text);
	short c_border        = get_palette_color(ct->border);
	short c_border_active = get_palette_color(ct->border_active);
	short c_title         = get_palette_color(ct->title);
	short c_label         = get_palette_color(ct->label);
	short c_field_act_bg  = get_palette_color(ct->field_act_bg);
	short c_field_act_fg  = get_palette_color(ct->field_act_fg);
	short c_sel_bg        = get_palette_color(ct->sel_bg);
	short c_sel_fg        = get_palette_color(ct->sel_fg);
	short c_topbar_bg     = get_palette_color(ct->topbar_bg);
	short c_topbar_fg     = get_palette_color(ct->topbar_fg);
	short c_status_ok     = get_palette_color(ct->status_ok);
	short c_status_warn   = get_palette_color(ct->status_warn);
	short c_status_bar_bg = get_palette_color(ct->status_bar_bg);
	short c_status_bar_fg = get_palette_color(ct->status_bar_fg);
	short c_row_grn_bg    = get_palette_color(ct->row_green_bg);
	short c_row_yel_bg    = get_palette_color(ct->row_yellow_bg);
	short c_row_red_bg    = get_palette_color(ct->row_red_bg);
	short c_row_grn_sel   = get_lighter_bg_color(ct->row_green_bg);
	short c_row_yel_sel   = get_lighter_bg_color(ct->row_yellow_bg);
	short c_row_red_sel   = get_lighter_bg_color(ct->row_red_bg);
	short c_row_grn_fg    = get_contrast_fg_for_bg(ct->row_green_bg);
	short c_row_yel_fg    = get_contrast_fg_for_bg(ct->row_yellow_bg);
	short c_row_red_fg    = get_contrast_fg_for_bg(ct->row_red_bg);

	short accent_yel = get_palette_color(14);
	short accent_mag = get_palette_color(19);
	short top_acc_fg = palette_pair_is_readable(ct->status_warn, ct->topbar_bg)
		? c_status_warn : c_topbar_fg;
	short live_fg    = get_contrast_fg_for_bg(ct->status_ok);
	short frozen_fg  = get_contrast_fg_for_bg(14);
	short mark_fg    = palette_pair_is_readable(ct->fg_text, 19)
		? c_fg_text : get_contrast_fg_for_bg(19);

	init_pair(CP_MAIN_BG,          c_fg_text,       c_bg_main);
	init_pair(CP_TOPBAR,           c_topbar_fg,     c_topbar_bg);
	init_pair(CP_TOPBAR_ACCENT,    top_acc_fg,      c_topbar_bg);
	init_pair(CP_BORDER,           c_border,        c_bg_main);
	init_pair(CP_BORDER_ACTIVE,    c_border_active, c_bg_main);
	init_pair(CP_TITLE,            c_title,         c_bg_main);
	init_pair(CP_LABEL,            c_label,         c_bg_main);
	init_pair(CP_FIELD_INACTIVE,   c_fg_text,       c_bg_main);
	init_pair(CP_FIELD_ACTIVE,     c_field_act_fg,  c_field_act_bg);
	init_pair(CP_FROZEN_BADGE,     frozen_fg,       accent_yel);
	init_pair(CP_LIVE_BADGE,       live_fg,         c_status_ok);
	init_pair(CP_EDIT_BADGE,       mark_fg,         accent_mag);
	init_pair(CP_TABLE_HEADER,     c_title,         c_bg_main);
	init_pair(CP_LOG_ROW,          c_fg_text,       c_bg_main);
	init_pair(CP_LOG_ROW_NEW,      c_fg_text,       c_bg_new);
	init_pair(CP_LOG_SELECTED,     c_sel_fg,        c_sel_bg);
	init_pair(CP_LOG_MARKED,       mark_fg,         accent_mag);
	init_pair(CP_FKEY_NUM,         c_topbar_fg,     c_topbar_bg);
	init_pair(CP_FKEY_LABEL,       c_fg_text,       c_bg_main);
	init_pair(CP_STATUS_OK,        c_status_ok,     c_bg_main);
	init_pair(CP_STATUS_WARN,      c_status_bar_fg, c_status_bar_bg);
	init_pair(CP_FLAG_NEW,         c_status_warn,   c_bg_new);
	init_pair(CP_FLAG_HANDLED,     c_status_ok,     c_bg_main);
	init_pair(CP_FLAG_NEW_SEL,     c_status_warn,   c_sel_bg);
	init_pair(CP_FLAG_HANDLED_SEL, c_status_ok,     c_sel_bg);
	init_pair(CP_FLAG_NEW_MRK,     c_status_warn,   accent_mag);
	init_pair(CP_FLAG_HANDLED_MRK, c_status_ok,     accent_mag);
	init_pair(CP_SW_NORMAL,        c_fg_text,       c_bg_main);
	init_pair(CP_SW_OK,            c_status_ok,     c_bg_main);
	init_pair(CP_SW_WARN,          accent_yel,      c_bg_main);
	init_pair(CP_SW_BAD,           c_status_warn,   c_bg_main);
	init_pair(CP_SW_SEVERE,        accent_mag,      c_bg_main);
	init_pair(CP_LOG_GREEN,        c_row_grn_fg,    c_row_grn_bg);
	init_pair(CP_LOG_YELLOW,       c_row_yel_fg,    c_row_yel_bg);
	init_pair(CP_LOG_RED,          c_row_red_fg,    c_row_red_bg);
	init_pair(CP_LOG_GREEN_SEL,    c_row_grn_fg,    c_row_grn_sel);
	init_pair(CP_LOG_YELLOW_SEL,   c_row_yel_fg,    c_row_yel_sel);
	init_pair(CP_LOG_RED_SEL,      c_row_red_fg,    c_row_red_sel);
	init_pair(CP_FLAG_NEW_GRN,     c_status_warn,   c_row_grn_bg);
	init_pair(CP_FLAG_HANDLED_GRN, c_row_grn_fg,    c_row_grn_bg);
	init_pair(CP_FLAG_NEW_YEL,     c_status_warn,   c_row_yel_bg);
	init_pair(CP_FLAG_HANDLED_YEL, c_row_yel_fg,    c_row_yel_bg);
	init_pair(CP_FLAG_NEW_RED,     c_row_red_fg,    c_row_red_bg);
	init_pair(CP_FLAG_HANDLED_RED, c_status_ok,     c_row_red_bg);
	init_pair(CP_TOPBAR_CAT_ON,    c_status_ok,     c_topbar_bg);
	short cat_off_fg = (COLORS >= 256) ? 245 : ((c_topbar_bg == COLOR_WHITE) ? COLOR_BLACK : COLOR_WHITE);
	if (cat_off_fg == c_topbar_bg) cat_off_fg = c_topbar_fg;
	init_pair(CP_TOPBAR_CAT_OFF,   cat_off_fg,      c_topbar_bg);
	short clu_lan_fg = accent_yel;
	if (clu_lan_fg == c_topbar_bg)
		clu_lan_fg = (c_topbar_bg == COLOR_WHITE || c_topbar_bg >= 248) ? COLOR_BLACK : COLOR_WHITE;
	init_pair(CP_TOPBAR_CLU_LAN,   clu_lan_fg,      c_topbar_bg);

	bkgd(COLOR_PAIR(CP_MAIN_BG));
}

/* Dedikerade färgpar (48..62) enbart för live-förhandsgranskningen i editorn,
 * så att själva editorgränssnittet alltid behåller aktivt läsbart färgtema. */
enum {
	PV_MAIN_BG = 48,
	PV_TOPBAR,
	PV_BORDER,
	PV_BORDER_ACTIVE,
	PV_TITLE,
	PV_LABEL,
	PV_FIELD_ACTIVE,
	PV_LOG_SELECTED,
	PV_STATUS_OK,
	PV_STATUS_BAR,
	PV_FLAG_HANDLED,
	PV_FLAG_NEW_SEL,
	PV_ROW_GREEN,
	PV_ROW_YELLOW,
	PV_ROW_RED
};

/**
 * @brief Uppdaterar förhandsgranskningens isolerade färgpar (PV_*) utifrån redigerad profil.
 */
static void apply_preview_pairs(const CustomTheme *ct)
{
	if (!has_colors() || ct == NULL || COLOR_PAIRS <= PV_ROW_RED) return;

	short c_bg_main       = get_palette_color(ct->bg_main);
	short c_fg_text       = get_palette_color(ct->fg_text);
	short c_border        = get_palette_color(ct->border);
	short c_border_active = get_palette_color(ct->border_active);
	short c_title         = get_palette_color(ct->title);
	short c_label         = get_palette_color(ct->label);
	short c_field_act_bg  = get_palette_color(ct->field_act_bg);
	short c_field_act_fg  = get_palette_color(ct->field_act_fg);
	short c_sel_bg        = get_palette_color(ct->sel_bg);
	short c_sel_fg        = get_palette_color(ct->sel_fg);
	short c_topbar_bg     = get_palette_color(ct->topbar_bg);
	short c_topbar_fg     = get_palette_color(ct->topbar_fg);
	short c_status_ok     = get_palette_color(ct->status_ok);
	short c_status_warn   = get_palette_color(ct->status_warn);
	short c_status_bar_bg = get_palette_color(ct->status_bar_bg);
	short c_status_bar_fg = get_palette_color(ct->status_bar_fg);
	short c_row_grn_bg    = get_palette_color(ct->row_green_bg);
	short c_row_yel_bg    = get_palette_color(ct->row_yellow_bg);
	short c_row_red_bg    = get_palette_color(ct->row_red_bg);

	init_pair(PV_MAIN_BG,       c_fg_text,                            c_bg_main);
	init_pair(PV_TOPBAR,        c_topbar_fg,                          c_topbar_bg);
	init_pair(PV_BORDER,        c_border,                             c_bg_main);
	init_pair(PV_BORDER_ACTIVE, c_border_active,                      c_bg_main);
	init_pair(PV_TITLE,         c_title,                              c_bg_main);
	init_pair(PV_LABEL,         c_label,                              c_bg_main);
	init_pair(PV_FIELD_ACTIVE,  c_field_act_fg,                       c_field_act_bg);
	init_pair(PV_LOG_SELECTED,  c_sel_fg,                             c_sel_bg);
	init_pair(PV_STATUS_OK,     c_status_ok,                          c_bg_main);
	init_pair(PV_STATUS_BAR,    c_status_bar_fg,                      c_status_bar_bg);
	init_pair(PV_FLAG_HANDLED,  c_status_ok,                          c_bg_main);
	init_pair(PV_FLAG_NEW_SEL,  c_status_warn,                        c_sel_bg);
	init_pair(PV_ROW_GREEN,     get_contrast_fg_for_bg(ct->row_green_bg),  c_row_grn_bg);
	init_pair(PV_ROW_YELLOW,    get_contrast_fg_for_bg(ct->row_yellow_bg), c_row_yel_bg);
	init_pair(PV_ROW_RED,       get_contrast_fg_for_bg(ct->row_red_bg),    c_row_red_bg);
}

/**
 * @brief Ritar en enkel inramad box med förhandsgranskningens isolerade färgpar.
 */
static void draw_preview_box(int y, int x, int h, int w, const char *title, int active)
{
	int bpair = active ? PV_BORDER_ACTIVE : PV_BORDER;
	int battr = active ? A_BOLD : 0;
	attron(COLOR_PAIR(bpair) | battr);
	mvaddch(y, x, ACS_ULCORNER);
	mvhline(y, x + 1, ACS_HLINE, w - 2);
	mvaddch(y, x + w - 1, ACS_URCORNER);
	for (int r = 1; r < h - 1; ++r) {
		mvaddch(y + r, x, ACS_VLINE);
		mvaddch(y + r, x + w - 1, ACS_VLINE);
	}
	mvaddch(y + h - 1, x, ACS_LLCORNER);
	mvhline(y + h - 1, x + 1, ACS_HLINE, w - 2);
	mvaddch(y + h - 1, x + w - 1, ACS_LRCORNER);
	attroff(COLOR_PAIR(bpair) | battr);

	if (title && title[0] != '\0') {
		char tclip[64];
		utf8_pad_or_clip(tclip, sizeof(tclip), title, w - 6, 0);
		trim_str(tclip);
		attron(COLOR_PAIR(PV_TITLE) | A_BOLD);
		mvprintw(y, x + 2, " %s ", tclip);
		attroff(COLOR_PAIR(PV_TITLE) | A_BOLD);
	}
}

/**
 * @brief Ritar live-förhandsgranskningen i högerpanelen av färgprofilseditorn med isolerade färgpar.
 */
static void draw_editor_preview(int py, int px, int pw)
{
	if (pw < 34) return;
	int inner_w = pw - 4;

	/* Fyll förhandsgranskningens egen bakgrund */
	attron(COLOR_PAIR(PV_MAIN_BG));
	for (int r = 0; r <= 16; ++r) {
		mvhline(py + r, px, ' ', pw);
	}
	attroff(COLOR_PAIR(PV_MAIN_BG));

	/* Rita förhandsgranskningens titelrad */
	char tb_clip[64];
	utf8_pad_or_clip(tb_clip, sizeof(tb_clip), " SM5UEI  Stockholm  JO89VJ  12:34 UTC", pw - 2, 0);
	attron(COLOR_PAIR(PV_TOPBAR) | A_BOLD);
	mvhline(py, px, ' ', pw);
	mvprintw(py, px + 1, "%s", tb_clip);
	attroff(COLOR_PAIR(PV_TOPBAR) | A_BOLD);

	/* Inmatningsbox (Aktiv) */
	draw_preview_box(py + 1, px, 6, pw, "QSO-inmatning (Aktiv)", 1);

	attron(COLOR_PAIR(PV_LABEL) | A_BOLD);
	mvprintw(py + 2, px + 2, "Signal:");
	attroff(COLOR_PAIR(PV_LABEL) | A_BOLD);
	attron(COLOR_PAIR(PV_FIELD_ACTIVE) | A_BOLD);
	mvprintw(py + 2, px + 10, " SM7ABC ");
	attroff(COLOR_PAIR(PV_FIELD_ACTIVE) | A_BOLD);

	attron(COLOR_PAIR(PV_LABEL) | A_BOLD);
	mvprintw(py + 2, px + 20, "RST:");
	attroff(COLOR_PAIR(PV_LABEL) | A_BOLD);
	attron(COLOR_PAIR(PV_MAIN_BG));
	mvprintw(py + 2, px + 25, "59");
	attroff(COLOR_PAIR(PV_MAIN_BG));

	attron(COLOR_PAIR(PV_LABEL) | A_BOLD);
	mvprintw(py + 4, px + 2, "Frekv:");
	attroff(COLOR_PAIR(PV_LABEL) | A_BOLD);
	attron(COLOR_PAIR(PV_MAIN_BG));
	mvprintw(py + 4, px + 10, "14.225");
	attroff(COLOR_PAIR(PV_MAIN_BG));

	attron(COLOR_PAIR(PV_LABEL) | A_BOLD);
	mvprintw(py + 4, px + 20, "Band:");
	attroff(COLOR_PAIR(PV_LABEL) | A_BOLD);
	attron(COLOR_PAIR(PV_MAIN_BG));
	mvprintw(py + 4, px + 25, "20 m");
	attroff(COLOR_PAIR(PV_MAIN_BG));

	/* Loggbox (med vanlig, vald samt grön/gul/röd QSO-rad) */
	draw_preview_box(py + 7, px, 8, pw, "Loggtabell", 0);

	/* Header */
	char hdr_clip[64];
	utf8_pad_or_clip(hdr_clip, sizeof(hdr_clip), "#   Datum  Signal   Band  RST  Ny", inner_w, 0);
	attron(COLOR_PAIR(PV_TITLE) | A_BOLD);
	mvprintw(py + 8, px + 2, "%s", hdr_clip);
	attroff(COLOR_PAIR(PV_TITLE) | A_BOLD);

	/* Rad 1 (vanlig) */
	char r1_clip[64];
	utf8_pad_or_clip(r1_clip, sizeof(r1_clip), "1  261114  SM5UEI   20m   59", inner_w - 3, 0);
	attron(COLOR_PAIR(PV_MAIN_BG));
	mvprintw(py + 9, px + 2, "%s", r1_clip);
	attroff(COLOR_PAIR(PV_MAIN_BG));
	attron(COLOR_PAIR(PV_FLAG_HANDLED) | A_BOLD);
	mvprintw(py + 9, px + pw - 4, "✓");
	attroff(COLOR_PAIR(PV_FLAG_HANDLED) | A_BOLD);

	/* Rad 2 (vald) */
	char r2_clip[64];
	utf8_pad_or_clip(r2_clip, sizeof(r2_clip), " 2  261114  DL1ABC   40m   599", pw - 2, 0);
	attron(COLOR_PAIR(PV_LOG_SELECTED) | A_BOLD);
	mvprintw(py + 10, px + 1, "%s", r2_clip);
	attroff(COLOR_PAIR(PV_LOG_SELECTED) | A_BOLD);
	attron(COLOR_PAIR(PV_FLAG_NEW_SEL) | A_BOLD);
	mvprintw(py + 10, px + pw - 4, "✗");
	attroff(COLOR_PAIR(PV_FLAG_NEW_SEL) | A_BOLD);

	/* Rad 3–5 (Grön, Gul och Röd QSO-rad) */
	char rg_clip[64], ry_clip[64], rr_clip[64];
	utf8_pad_or_clip(rg_clip, sizeof(rg_clip), " 3  261114  SA5GRN   80m   59  Grön", pw - 2, 0);
	utf8_pad_or_clip(ry_clip, sizeof(ry_clip), " 4  261114  OH2GUL   20m   59  Gul", pw - 2, 0);
	utf8_pad_or_clip(rr_clip, sizeof(rr_clip), " 5  261114  LA1ROD   40m   59  Röd", pw - 2, 0);
	attron(COLOR_PAIR(PV_ROW_GREEN) | A_BOLD);
	mvprintw(py + 11, px + 1, "%s", rg_clip);
	attroff(COLOR_PAIR(PV_ROW_GREEN) | A_BOLD);
	attron(COLOR_PAIR(PV_ROW_YELLOW) | A_BOLD);
	mvprintw(py + 12, px + 1, "%s", ry_clip);
	attroff(COLOR_PAIR(PV_ROW_YELLOW) | A_BOLD);
	attron(COLOR_PAIR(PV_ROW_RED) | A_BOLD);
	mvprintw(py + 13, px + 1, "%s", rr_clip);
	attroff(COLOR_PAIR(PV_ROW_RED) | A_BOLD);

	/* Status OK + Statusrad (Varning/F12-status) */
	char st_clip[64], sb_clip[64];
	utf8_pad_or_clip(st_clip, sizeof(st_clip), "Status OK: Signal uppslagen [OK]", pw - 2, 0);
	utf8_pad_or_clip(sb_clip, sizeof(sb_clip), " Statusrad: Inställningar sparade ", pw - 2, 0);
	attron(COLOR_PAIR(PV_STATUS_OK) | A_BOLD);
	mvprintw(py + 15, px + 1, "%s", st_clip);
	attroff(COLOR_PAIR(PV_STATUS_OK) | A_BOLD);
	attron(COLOR_PAIR(PV_STATUS_BAR) | A_BOLD);
	mvprintw(py + 16, px + 1, "%s", sb_clip);
	attroff(COLOR_PAIR(PV_STATUS_BAR) | A_BOLD);
}

/**
 * @brief Kör den interaktiva färgprofilseditorn (F7 i Inställningar).
 * @param edit Redigerbar stationskonfiguration vars custom_theme uppdateras vid sparning.
 * @return 1 om användaren sparade ändringar, annars 0.
 */
int run_color_theme_editor(StationSettings *edit)
{
	if (edit == NULL) return 0;

	int orig_theme = (edit->theme >= 0 && edit->theme < THEME_COUNT) ? edit->theme : THEME_DEFAULT;
	int base_theme_idx = orig_theme;
	CustomTheme temp;
	custom_theme_from_theme(orig_theme, &edit->custom_theme, &temp);

	int sel_slot = 0;
	int scroll_slot = 0;

	/* Synka aktiv egen profil och säkerställ att editorns egna menyer alltid ritas med ett läsbart tema.
	 * Om användaren hade en trasig/oläslig egen profil aktiv används standardtemat för själva editorn
	 * medan den redigerade profilen alltid visas i högerpanelens isolerade förhandsgranskning. */
	tui_set_custom_theme(&edit->custom_theme);
	int editor_ui_theme = orig_theme;
	if (orig_theme == THEME_CUSTOM && !custom_theme_is_ui_readable(&edit->custom_theme)) {
		editor_ui_theme = THEME_DEFAULT;
	}
	tui_apply_color_theme(editor_ui_theme);
	apply_preview_pairs(&temp);
	curs_set(0);

	while (1) {
		erase();

		draw_top_bar(edit);
		draw_box_with_title(1, 0, LINES - 2, COLS, "Egen Färgprofilseditor", 1);

		int start_y = (LINES >= 26) ? 3 : 2;
		char sub_buf[160], sub_clip[160];
		snprintf(sub_buf, sizeof(sub_buf),
			 "Utgår från: %s – Pilar Vänster/Höger byter färg live ([P] Basmall)",
			 THEME_NAMES[base_theme_idx]);
		utf8_pad_or_clip(sub_clip, sizeof(sub_clip), sub_buf, (COLS > 4) ? (COLS - 4) : 1, 0);
		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(start_y, 2, "%s", sub_clip);
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

		/* Vänster panel: Scrollbar lista över samtliga 19 färginställningar */
		int list_y = start_y + 2;
		int max_vis = (LINES - 4) - list_y;
		if (max_vis < 1) max_vis = 1;
		if (sel_slot < scroll_slot) scroll_slot = sel_slot;
		if (sel_slot >= scroll_slot + max_vis) scroll_slot = sel_slot - max_vis + 1;
		if (scroll_slot < 0) scroll_slot = 0;
		if (CUSTOM_SLOT_COUNT > max_vis && scroll_slot > CUSTOM_SLOT_COUNT - max_vis) {
			scroll_slot = CUSTOM_SLOT_COUNT - max_vis;
		}

		int list_w = (COLS >= 94) ? 48 : ((COLS >= 80) ? 42 : (COLS - 4));
		if (list_w < 28) list_w = (COLS > 4) ? (COLS - 4) : 10;
		int vis_rows = 0;

		for (int vi = 0; vi < max_vis && scroll_slot + vi < CUSTOM_SLOT_COUNT; ++vi) {
			int i = scroll_slot + vi;
			int r = list_y + vi;
			int is_sel = (i == sel_slot);
			int color_idx = get_slot_val(&temp, i);
			const char *c_name = PALETTE[color_idx].name;
			char row_buf[128], row_clip[128];
			vis_rows++;

			if (is_sel) {
				int lbl_w = (list_w >= 46) ? 23 : 19;
				snprintf(row_buf, sizeof(row_buf), " > %-*.*s [ < %-13.13s > ]",
					 lbl_w, lbl_w, SLOT_NAMES[i], c_name);
				utf8_pad_or_clip(row_clip, sizeof(row_clip), row_buf, list_w, 0);
				attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				mvprintw(r, 2, "%s", row_clip);
				attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
			} else {
				char lbl_clip[64], val_clip[64];
				int lbl_w = (list_w >= 46) ? 23 : ((list_w >= 40) ? 19 : (list_w / 2));
				int val_w = list_w - lbl_w - 4;
				if (val_w < 6) val_w = 6;
				utf8_pad_or_clip(lbl_clip, sizeof(lbl_clip), SLOT_NAMES[i], lbl_w, 0);
				snprintf(row_buf, sizeof(row_buf), "[ %-*s ]", val_w - 4 > 2 ? val_w - 4 : 2, c_name);
				utf8_pad_or_clip(val_clip, sizeof(val_clip), row_buf, val_w, 0);
				attron(COLOR_PAIR(CP_LABEL));
				mvprintw(r, 2, "   %s", lbl_clip);
				attroff(COLOR_PAIR(CP_LABEL));
				attron(COLOR_PAIR(CP_FIELD_INACTIVE));
				mvprintw(r, 5 + lbl_w, "%s", val_clip);
				attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
			}
		}

		/* Höger panel: Live-förhandsgranskning (visas från 80x24 och uppåt) */
		int prev_x = list_w + 3;
		int prev_w = COLS - prev_x - 1;
		if (prev_w > 48) prev_w = 48;
		if (prev_w >= 34 && list_y + 16 <= LINES - 4) {
			draw_editor_preview(list_y, prev_x, prev_w);
		}

		/* Instruktion i rutan + generell kontextkänslig knapplist på LINES - 1 */
		if (LINES >= 20) {
			char i1[128];
			utf8_pad_or_clip(i1, sizeof(i1),
					 "Pilar Upp/Ned/Mus: Välj element  |  Pilar Vänster/Höger: Byt färg direkt",
					 (COLS > 4) ? (COLS - 4) : 1, 0);
			attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
			mvprintw(LINES - 3, 2, "%s", i1);
			attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
		}
		UiKeyBarContext kb_ctx;
		memset(&kb_ctx, 0, sizeof(kb_ctx));
		kb_ctx.view = KEYBAR_VIEW_THEME_EDITOR;
		tui_draw_keybar(&kb_ctx);

		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch(-1, &wch);
		int ch = (input_res == ERR) ? ERR :
			 ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
				if (fk != ERR && (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED))) {
					ch = fk;
				} else if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if ((mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) &&
					 mev.y >= list_y && mev.y < list_y + vis_rows &&
					 mev.x >= 2 && mev.x < 2 + list_w) {
					int clicked_slot = scroll_slot + (mev.y - list_y);
					if (clicked_slot >= 0 && clicked_slot < CUSTOM_SLOT_COUNT) {
						if (clicked_slot == sel_slot) {
							int mid_val_x = 2 + ((list_w >= 46) ? 26 : 22) + 8;
							ch = (mev.x < mid_val_x) ? KEY_LEFT : KEY_RIGHT;
						} else {
							sel_slot = clicked_slot;
							continue;
						}
					} else {
						continue;
					}
				} else if ((mev.bstate & (BUTTON3_CLICKED | BUTTON3_PRESSED)) &&
					   mev.y >= list_y && mev.y < list_y + vis_rows &&
					   mev.x >= 2 && mev.x < 2 + list_w) {
					int clicked_slot = scroll_slot + (mev.y - list_y);
					if (clicked_slot >= 0 && clicked_slot < CUSTOM_SLOT_COUNT) {
						sel_slot = clicked_slot;
						ch = KEY_LEFT;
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
			tui_set_custom_theme(&edit->custom_theme);
			tui_apply_color_theme(orig_theme);
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal_topic(edit, 5);
			tui_apply_color_theme(editor_ui_theme);
			apply_preview_pairs(&temp);
			if (tui_quit_requested()) {
				tui_set_custom_theme(&edit->custom_theme);
				tui_apply_color_theme(orig_theme);
				curs_set(1);
				return 0;
			}
			curs_set(0);
			continue;
		} else if (ch == 27) { /* Esc - avbryt */
			tui_set_custom_theme(&edit->custom_theme);
			tui_apply_color_theme(orig_theme);
			curs_set(1);
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == KEY_F(2) || ch == KEY_F(12)) {
			/* Spara profil och aktivera den */
			edit->custom_theme = temp;
			edit->theme = THEME_CUSTOM;
			tui_set_custom_theme(&edit->custom_theme);
			tui_apply_color_theme(THEME_CUSTOM);
			curs_set(1);
			return 1;
		} else if (ch == KEY_UP || ch == 'k' || ch == 'K') {
			sel_slot = (sel_slot + CUSTOM_SLOT_COUNT - 1) % CUSTOM_SLOT_COUNT;
		} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
			sel_slot = (sel_slot + 1) % CUSTOM_SLOT_COUNT;
		} else if (ch == KEY_LEFT || ch == 'h' || ch == 'H') {
			int cur_val = get_slot_val(&temp, sel_slot);
			int new_val = (cur_val + CUSTOM_PALETTE_SIZE - 1) % CUSTOM_PALETTE_SIZE;
			set_slot_val(&temp, sel_slot, new_val);
			apply_preview_pairs(&temp);
		} else if (ch == KEY_RIGHT || ch == 'l' || ch == 'L') {
			int cur_val = get_slot_val(&temp, sel_slot);
			int new_val = (cur_val + 1) % CUSTOM_PALETTE_SIZE;
			set_slot_val(&temp, sel_slot, new_val);
			apply_preview_pairs(&temp);
		} else if (ch == 'r' || ch == 'R') {
			int reset_base = (base_theme_idx >= 0 && base_theme_idx < THEME_CUSTOM)
				? base_theme_idx : THEME_DEFAULT;
			custom_theme_from_theme(reset_base, NULL, &temp);
			base_theme_idx = reset_base;
			apply_preview_pairs(&temp);
		} else if (ch == 'p' || ch == 'P') {
			/* Popup för att ladda valfritt inbyggt färgschema (0..14) som basmall */
			int preset_cnt = THEME_CUSTOM; /* 15 inbyggda färgscheman (0..14) */
			int p_sel = (base_theme_idx >= 0 && base_theme_idx < preset_cnt) ? base_theme_idx : 0;
			int p_scroll = 0;

			while (1) {
				int avail_ph = (LINES > 6) ? (LINES - 6) : 6;
				int vis_p = preset_cnt;
				if (vis_p + 2 > avail_ph) {
					vis_p = avail_ph - 2;
					if (vis_p < 4) vis_p = 4;
				}
				int box_h = vis_p + 2;
				int box_w = (COLS >= 44) ? 40 : (COLS - 2);
				if (box_w < 22) box_w = 22;
				int by = (LINES - box_h) / 2;
				int bx = (COLS - box_w) / 2;
				if (by < 1) by = 1;
				if (bx < 0) bx = 0;

				if (p_sel < p_scroll) p_scroll = p_sel;
				if (p_sel >= p_scroll + vis_p) p_scroll = p_sel - vis_p + 1;
				if (p_scroll < 0) p_scroll = 0;
				if (p_scroll + vis_p > preset_cnt) {
					p_scroll = preset_cnt - vis_p;
					if (p_scroll < 0) p_scroll = 0;
				}

				attron(COLOR_PAIR(CP_MAIN_BG));
				for (int r = 1; r < box_h - 1; ++r) {
					mvhline(by + r, bx + 1, ' ', box_w - 2);
				}
				attroff(COLOR_PAIR(CP_MAIN_BG));
				draw_box_with_title(by, bx, box_h, box_w, "Välj basmall", 1);
				if (p_scroll > 0) mvprintw(by, bx + box_w - 2, "^");
				if (p_scroll + vis_p < preset_cnt) mvprintw(by + box_h - 1, bx + box_w - 2, "v");

				int inner_w = box_w - 6;
				if (inner_w < 8) inner_w = 8;
				for (int i = 0; i < vis_p && (p_scroll + i) < preset_cnt; ++i) {
					int idx = p_scroll + i;
					char pclip[64];
					utf8_pad_or_clip(pclip, sizeof(pclip), THEME_NAMES[idx], inner_w, 0);
					if (idx == p_sel) {
						attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
						mvprintw(by + 1 + i, bx + 1, " > %s < ", pclip);
						attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
					} else {
						attron(COLOR_PAIR(CP_FIELD_INACTIVE));
						mvprintw(by + 1 + i, bx + 1, "   %s   ", pclip);
						attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
					}
				}
				refresh();

				wint_t pwch = 0;
				int pres = tui_poll_get_wch(-1, &pwch);
				int pch = (pres == ERR) ? ERR :
					  ((pres == KEY_CODE_YES || pwch < 256) ? (int)pwch : -2);
				if (pch == ERR) continue;
				if (pch == KEY_MOUSE) {
					MEVENT mev;
					if (getmouse(&mev) == OK) {
						if (mev.bstate & BUTTON4_PRESSED) {
							pch = KEY_UP;
						}
#ifdef BUTTON5_PRESSED
						else if (mev.bstate & BUTTON5_PRESSED) {
							pch = KEY_DOWN;
						}
#endif
						else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
							if (mev.y >= by + 1 && mev.y < by + 1 + vis_p &&
							    mev.x >= bx && mev.x < bx + box_w) {
								int idx = p_scroll + (mev.y - (by + 1));
								if (idx >= 0 && idx < preset_cnt) {
									p_sel = idx;
									pch = '\n';
								} else {
									continue;
								}
							} else {
								pch = 27;
							}
						} else {
							continue;
						}
					} else {
						continue;
					}
				}
				if (pch == 27) {
					break;
				} else if (pch == '\n' || pch == '\r' || pch == KEY_ENTER || pch == ' ') {
					custom_theme_from_theme(p_sel, NULL, &temp);
					base_theme_idx = p_sel;
					apply_preview_pairs(&temp);
					break;
				} else if (pch == KEY_UP || pch == 'k' || pch == 'K') {
					p_sel = (p_sel + preset_cnt - 1) % preset_cnt;
				} else if (pch == KEY_DOWN || pch == 'j' || pch == 'J') {
					p_sel = (p_sel + 1) % preset_cnt;
				} else if (pch >= '1' && pch <= '9') {
					int target = pch - '1';
					if (target < preset_cnt) {
						p_sel = target;
						custom_theme_from_theme(p_sel, NULL, &temp);
						base_theme_idx = p_sel;
						apply_preview_pairs(&temp);
						break;
					}
				}
			}
		}
	}
}
