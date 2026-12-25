/**
 * @file tui.h
 * @brief Terminal User Interface (TUI) med ncurses, färgscheman, komponenter och dialoger.
 */

#ifndef TUI_H
#define TUI_H

#include "qsolog.h"
#include "contest.h"
#include "dxcluster.h"
#include <ncurses.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Färgpar för ncurses TUI.
 */
enum {
	CP_MAIN_BG = 1,
	CP_TOPBAR,
	CP_TOPBAR_ACCENT,
	CP_BORDER,
	CP_BORDER_ACTIVE,
	CP_TITLE,
	CP_LABEL,
	CP_FIELD_INACTIVE,
	CP_FIELD_ACTIVE,
	CP_FROZEN_BADGE,
	CP_LIVE_BADGE,
	CP_EDIT_BADGE,
	CP_TABLE_HEADER,
	CP_LOG_ROW,
	CP_LOG_ROW_NEW,
	CP_LOG_SELECTED,
	CP_LOG_MARKED,
	CP_FKEY_NUM,
	CP_FKEY_LABEL,
	CP_STATUS_OK,
	CP_STATUS_WARN,
	CP_FLAG_NEW,
	CP_FLAG_HANDLED,
	CP_FLAG_NEW_SEL,
	CP_FLAG_HANDLED_SEL,
	CP_FLAG_NEW_MRK,
	CP_FLAG_HANDLED_MRK,
	CP_SW_NORMAL,
	CP_SW_OK,      /**< Grön (optimalt / lugnt) */
	CP_SW_WARN,    /**< Gul (förhöjt / måttligt) */
	CP_SW_BAD,     /**< Röd (stört / hög dämpning) */
	CP_SW_SEVERE,  /**< Magenta / Stark storm */
	CP_LOG_GREEN,
	CP_LOG_YELLOW,
	CP_LOG_RED,
	CP_LOG_GREEN_SEL,
	CP_LOG_YELLOW_SEL,
	CP_LOG_RED_SEL,
	CP_FLAG_NEW_GRN,
	CP_FLAG_HANDLED_GRN,
	CP_FLAG_NEW_YEL,
	CP_FLAG_HANDLED_YEL,
	CP_FLAG_NEW_RED,
	CP_FLAG_HANDLED_RED,
	CP_TOPBAR_CAT_ON,
	CP_TOPBAR_CAT_OFF,
	CP_TOPBAR_CLU_LAN  /**< Gul prick: klustret nås via LAN från en annan nod */
};

/**
 * @brief Initierar ncurses, sätter upp tangenter, färger och döljer standardmarkören.
 */
void tui_init(void);

/**
 * @brief Avslutar ncurses och återställer terminalens normala läge.
 */
void tui_cleanup(void);

/**
 * @brief Aktiverar eller stänger av musstyrning (ncurses mousemask).
 * Använder mouseinterval(0) så att klick levereras omedelbart utan fördröjning
 * eller borttappade händelser i ncurses klick-syntetisering.
 * @param enabled 1 = på, 0 = av.
 */
void tui_set_mouse_enabled(int enabled);

/**
 * @brief Mus-säker get_wch() med poll(STDIN_FILENO) och timeout i ms (timeout_ms < 0 = blockera).
 * Förhindrar att ncurses wget_wch() blockerar efter KEY_MOUSE.
 */
int tui_poll_get_wch(int timeout_ms, wint_t *wch_out);

/**
 * @brief Begär global avslutning (Ctrl+Q / F10) inifrån valfri modal/vy.
 */
void tui_request_quit(void);

/**
 * @brief Returnerar 1 om global avslutning har begärts, annars 0.
 */
int tui_quit_requested(void);

/**
 * @brief Begär att inställningsdialogen (F12) öppnas efter att aktuell vy stängs.
 */
void tui_request_settings(void);

/**
 * @brief Kontrollerar och konsumerar en pågående begäran om att öppna inställningar (F12).
 * @return 1 om inställningar ska öppnas, annars 0.
 */
int tui_consume_settings_request(void);

#define UI_DOUBLE_CLICK_MS 400

typedef struct {
	int     last_id;
	int64_t last_ms;
} UiDoubleClickState;

/**
 * @brief Returnerar monotonisk tid i millisekunder för dubbelklicksdetektering.
 */
int64_t tui_now_ms(void);

/**
 * @brief Nollställer dubbelklickstillståndet (t.ex. när användaren klickar på annat område).
 */
void tui_reset_double_click(UiDoubleClickState *state);

/**
 * @brief Kontrollerar om ett vänsterklick på item_id utgör ett dubbelklick
 * (två klick på samma element inom UI_DOUBLE_CLICK_MS).
 * @return 1 vid dubbelklick, 0 vid enkelklick.
 */
int tui_check_double_click(UiDoubleClickState *state, int item_id, int64_t now_ms);

#define TUI_MAIN_FKEY_ROWS 1 /* minsta bottenlist; inmatning kan ta en andra rad */
#define UI_MAX_HIT_ROWS    512
#define UI_MAX_FKEY_ITEMS  32
#define UI_MAX_FKEY_HITS   32

typedef struct {
	int y;
	int x1;
	int x2;
} UiRect1D;

typedef struct {
	int y1;
	int y2;
	int x1;
	int x2;
} UiBoxRect;

typedef struct {
	int       valid;
	UiRect1D  cat_indicator;
	UiRect1D  clu_indicator;
	UiRect1D  lan_indicator;
	UiRect1D  op_indicator;
	UiRect1D  clock_badge;
	UiBoxRect input_box;
	UiRect1D  fields[QSO_FIELD_COUNT];
	int       cluster_visible;
	UiBoxRect cluster_box;
	UiRect1D  cluster_title;
	int       cluster_row_spot[UI_MAX_HIT_ROWS]; /* -1 om ingen spot på skärmrad y */
	UiBoxRect log_box;
	int       log_row_pos[UI_MAX_HIT_ROWS];      /* -1 om ingen loggrad på skärmrad y */
	UiBoxRect peer_inset;                        /* Display Mode: OP/band-ruta, y1 < 0 om dold */
} MainScreenHitboxes;

typedef enum {
	HIT_NONE = 0,
	HIT_CAT_INDICATOR,
	HIT_CLU_INDICATOR,
	HIT_LAN_INDICATOR,
	HIT_OP_INDICATOR,
	HIT_CLOCK_BADGE,
	HIT_INPUT_FIELD,
	HIT_INPUT_BOX,
	HIT_CLUSTER_TITLE,
	HIT_CLUSTER_SPOT,
	HIT_CLUSTER_BOX,
	HIT_LOG_ROW,
	HIT_LOG_BOX,
	HIT_FKEY
} UiHitKind;

typedef struct {
	UiHitKind kind;
	int       index; /* FLD_*, spot_pos, filtered_log_pos, eller key_code för HIT_FKEY */
} UiHitResult;

/**
 * @brief Returnerar senaste ritade huvudskärmens klickytor (hitboxes).
 */
const MainScreenHitboxes *tui_get_main_hitboxes(void);

/**
 * @brief Skrivbar åtkomst till samma klickytor som tui_get_main_hitboxes().
 */
MainScreenHitboxes *tui_main_hitboxes(void);

/**
 * @brief Träfftestar en skärmkoordinat (y, x) mot huvudskärmens klickytor och bottenrad.
 */
UiHitResult tui_hit_test_main(const MainScreenHitboxes *hb, int y, int x);

/**
 * @brief Träfftestar en skärmkoordinat (y, x) mot senast ritade funktionstangentrad.
 * @return Motsvarande tangentkod (t.ex. KEY_F(12), 27, '\n') eller ERR om ingen träff.
 */
int tui_hit_test_fkey_bar(int y, int x);

/**
 * @brief Aktiverar ett av de definierade färgschemana i THEME_NAMES.
 * @param theme_idx Index för färgschemat (0..THEME_COUNT-1).
 */
void tui_apply_color_theme(int theme_idx);

/**
 * @brief Sätter den aktiva egna färgprofilen för temat THEME_CUSTOM.
 * @param ct Pekare till CustomTheme-struktur.
 */
void tui_set_custom_theme(const CustomTheme *ct);

/**
 * @brief Returnerar index för det färgschema som senast applicerades (0..THEME_COUNT-1).
 */
int tui_active_theme(void);

/**
 * @brief Returnerar antal extra rader (0 eller 2) som S-metern tar i inmatningsrutan.
 */
int tui_smeter_extra_rows(const StationSettings *st, int is_contest);

/**
 * @brief Mappar en S-meternivå (dB rel. S9) styckvis linjärt till kolumnindex [0..bar_w-1]
 * med valbart dB per S-steg (3 eller 6 dB).
 */
int tui_smeter_db_to_col_ex(int db_rel_s9, int db_per_s, int bar_w);

/**
 * @brief Mappar en S-meternivå (dB rel. S9, -54..+60 vid 6 dB/S) styckvis linjärt till kolumnindex [0..bar_w-1].
 * Stöder bred skala (bar_w >= 48) och kompakt skala (bar_w == 35) så att värdena landar exakt under
 * respektive siffra (0..9, +10, +20, +40, +60).
 */
int tui_smeter_db_to_col(int db_rel_s9, int bar_w);

/**
 * @brief Mappar TX-uteffekt (0..max_w) linjärt till kolumnindex [0..bar_w-1].
 */
int tui_tx_power_to_col(float power_w, float max_w, int bar_w);

/**
 * @brief Ritar 2-raders S-meter / TX-effektmätare vänsterställd nederst i inmatningsrutan.
 */
void draw_smeter_widget(int y, int main_x, int main_w, const RigSnapshot *snap);

/**
 * @brief Beräknar hur många rader i terminalen som är tillgängliga för loggtabellen.
 * @param st Stationsinställningar (eller NULL för standard).
 * @param is_contest 1 i Contest Mode, annars 0.
 * @return Antal synliga rader.
 */
int get_avail_log_rows(const StationSettings *st, int is_contest);

/**
 * @brief Som get_avail_log_rows men för Display Mode (utan inmatningsruta).
 */
int get_avail_log_rows_display(const StationSettings *st, int is_contest);

/**
 * @brief Spårning av nyanlända QSO:n för 1-minuts highlight i Display Mode.
 */
#define DISPLAY_HIGHLIGHT_MS  60000
#define DISPLAY_RECENT_MAX    64

typedef struct {
	char    uuid[36];
	int64_t id;
	int64_t expires_ms;
} DisplayRecentEntry;

typedef struct {
	DisplayRecentEntry entries[DISPLAY_RECENT_MAX];
	int count;
} DisplayHighlightTracker;

/**
 * @brief Rensar highlight-listan.
 */
void display_highlight_clear(DisplayHighlightTracker *tr);

/**
 * @brief Tar bort utgångna highlight-poster.
 */
void display_highlight_prune(DisplayHighlightTracker *tr, int64_t now_ms);

/**
 * @brief Lägger till eller förlänger highlight för ett QSO.
 * @param duration_ms Önskad highlight-tid i ms.
 */
void display_highlight_add(DisplayHighlightTracker *tr, const char *sync_uuid,
			   int64_t qso_id, int64_t now_ms, int64_t duration_ms);

/**
 * @brief Returnerar 1 om QSO:t fortfarande ska highlightas.
 */
int display_highlight_is_active(const DisplayHighlightTracker *tr,
				const QSO *qso, int64_t now_ms);

/**
 * @brief Struktur som beskriver den dynamiska kolumnlayouten för loggraderna baserat på fönsterbredd.
 */
typedef struct {
	int show_qso_num; /**< 1 om QSO-nummerkolumn (#) visas (COLS >= 90), 0 om den döljs (COLS < 90) */
	int col_ny;       /**< X-position för Ny/Hanterad-kolumnen (längst till vänster) */
	int col_num;      /**< X-position för QSO-nummer (#) när show_qso_num == 1 */
	int col_date;     /**< X-position för datum (YYMMDD) */
	int col_time;     /**< X-position för tid (HHMM) */
	int col_call;     /**< X-position för anropssignal */
	int col_freq;     /**< X-position för frekvens */
	int col_band;     /**< X-position för band */
	int col_mode;     /**< X-position för mode */
	int col_rst;      /**< X-position för RST */
	int w_rst;        /**< Bredd för RST-kolumn (minst 11 tecken för t.ex. 59+10/59+25) */
	int col_name;     /**< X-position för Namn */
	int w_name;       /**< Bredd för Namn-kolumn */
	int col_qth;      /**< X-position för QTH */
	int w_qth;        /**< Bredd för QTH-kolumn (min 10, max 30; döljs vid COLS < 80) */
	int col_qrb;      /**< X-position för QRB */
	int w_qrb;        /**< Bredd för QRB-kolumn (döljs före QTH vid platsbrist) */
	int col_quj;      /**< X-position för QUJ (bäring) */
	int w_quj;        /**< Bredd för QUJ-kolumn (döljs samtidigt som QRB) */
	int col_loc;      /**< X-position för Lokator */
	int w_loc;        /**< Bredd för Lokator-kolumn */
	int col_dxcc;     /**< X-position för DXCC */
	int w_dxcc;       /**< Bredd för DXCC-kolumn */
	int col_op;       /**< X-position för operatörssignal (OP) */
	int w_op;         /**< Bredd för OP-kolumn (0 när dold på smal terminal) */
} LogColumnLayout;

/**
 * @brief Beräknar kolumnplaceringar och bredder för loggtabellen baserat på terminalens bredd.
 * QRB döljs före QTH vid minskande bredd, QTH kvarstår ned till 80 kolumner,
 * och QSO-nummerkolumnen tas bort vid < 90 kolumner.
 * @param total_cols Fönsterbredd (COLS).
 * @param layout Utdatapekare till LogColumnLayout-struktur.
 */
void calculate_log_column_layout(int total_cols, LogColumnLayout *layout);

/**
 * @brief Beräknar loggkolumner med fönsterbredd för synlighet och tabellbredd för placering.
 * QTH- och #-trösklarna följer fönstret (COLS). Kolumnerna ryms inom table_w.
 * @param window_cols Fönsterbredd (COLS).
 * @param table_w Loggrutans bredd (main_w).
 * @param layout Utdatapekare till LogColumnLayout-struktur.
 */
void calculate_log_column_layout_fit(int window_cols, int table_w, LogColumnLayout *layout);

/**
 * @brief Bygger en array med index över loggrader som matchar ett visst sökfilter.
 * @param log_list Logglistan.
 * @param search_filter Söktext (eller NULL för alla rader).
 * @param indices_out Array där matchande index sparas.
 * @param max_out Maximal storlek på indices_out.
 * @return Antal matchande rader.
 */
int build_filtered_indices(const QSOList *log_list, const char *search_filter,
			   int *indices_out, int max_out);

/**
 * @brief Sätter de SQLite-id som loggvyn ska hoppa över i ringläge.
 * Tom mängd (count <= 0 eller ids == NULL) stänger filtret.
 * Anroparen äger sin kopia; funktionen tar en egen sorterad kopia.
 */
void tui_set_ring_hidden(const int64_t *ids, int count);

/**
 * @brief Talar om för TUI:t att ringläget är på, så tillfälliga omritningar
 * (t.ex. bandväljaren) behåller RING-märket i topplisten.
 */
void tui_set_ring_mode(int on);

/**
 * @brief Låter loggfiltret söka hela loggen även när ringläget döljer rader.
 * Används när DX-läget filtrerar på inskriven signal.
 */
void tui_set_ring_full_log(int on);

/**
 * @brief Nummer i loggens #-kolumn.
 * Utan ringläge är det platsen i hela loggen (äldst = 1).
 * I ringläge är #1 den äldsta raden som läget visar.
 * När signalfiltret söker hela loggen används åter hela loggens nummer.
 */
int tui_qso_row_number(const QSOList *log_list, int actual_idx);

/**
 * @brief Ritar en ncurses-ram med titel och anpassad färg beroende på fokus.
 * @param y Övre rad.
 * @param x Vänstra kolumn.
 * @param h Höjd i rader.
 * @param w Bredd i kolumner.
 * @param title Titeltext som centreras i överkanten.
 * @param has_focus 1 om ramen har aktivt fokus, annars 0.
 */
void draw_box_with_title(int y, int x, int h, int w, const char *title, int has_focus);

/**
 * @brief Ritar en centrerad förlopps-/statusruta i aktivt ncurses-fönster.
 * @param title Rutans titel.
 * @param message Meddelande som centreras inne i rutan.
 */
void draw_progress_modal(const char *title, const char *message);

/**
 * @brief Val i raderingsbekräftelsedialogen (Del).
 */
typedef enum {
	CONFIRM_CANCEL     = 0, /**< Avbryt (N / Esc) */
	CONFIRM_YES        = 1, /**< Ja, radera (lokalt + QRZ.COM om aktivt) */
	CONFIRM_LOCAL_ONLY = 2  /**< Endast lokalt (behåll på QRZ.COM) */
} ConfirmChoice;

/**
 * @brief Visar en centrerad bekräftelsedialog inför radering av QSO (Del).
 * Kräver uttryckligt [J]/[Y]/[K] (eller [L] när allow_local_only == 1); [N]/[E]/[Esc] avbryter.
 * Enter och Space ignoreras medvetet för att förhindra oavsiktlig radering.
 */
ConfirmChoice run_delete_confirm_modal(const char *title,
				       const char *line1,
				       const char *line2,
				       int allow_local_only);

/**
 * @brief Val från varningsdialogen vid felaktig eller saknad checksumma i station.conf.
 */
typedef enum {
	CONFIG_CHOICE_NO = 0,       /* Avsluta utan att använda konfigurationsfilen */
	CONFIG_CHOICE_YES = 1,      /* Acceptera filen och skriv ny checksumma */
	CONFIG_CHOICE_ROLLBACK = 2  /* Återställ från tidigare backup (.1) och kontrollera igen */
} ConfigCheckChoice;

/**
 * @brief Visar varningsdialog om station.conf har ändrats utanför programmet.
 * @param is_missing 1 om CHECKSUM-rad saknas, 0 om checksumman inte stämmer.
 * @param can_rollback 1 om tidigare backup (.1) finns att rulla tillbaka till.
 * @param note_line Valfri extra informationsrad (t.ex. efter rollback), eller NULL.
 * @return Användarens val (CONFIG_CHOICE_YES, CONFIG_CHOICE_NO eller CONFIG_CHOICE_ROLLBACK).
 */
ConfigCheckChoice run_config_checksum_modal(int is_missing, int can_rollback,
					    const char *note_line);

/**
 * @brief Ritar den översta listen med programnamn, min stations signal/lokator, datum, lokal tid och UTC.
 * @param st Min stations inställningar.
 */
void draw_top_bar(const StationSettings *st);
void draw_top_bar_ex(const StationSettings *st, int display_mode, int ring_mode);

/**
 * @brief Klusterlänk för ● CLU i topplisten.
 * @return 2 om den här noden har egen telnet, 1 om spots kommer via LAN, annars 0.
 */
int tui_cluster_link_state(void);

/**
 * @brief 1 om lokal spottingpanel är påslagen.
 */
int tui_local_spot_on(const StationSettings *st);

/**
 * @brief 1 om vänster spotpanel (lokal eller kluster) ska ritas.
 */
int tui_side_panel_visible(const StationSettings *st, int display_mode);

/**
 * @brief Hämtar spots för den synliga vänsterpanelen.
 */
void tui_side_panel_get_spots(const StationSettings *st, const QSO *qso,
			      const QSOList *log_list, int contest_mode,
			      DxSpot *out, int max_out, int *out_count);

/**
 * @brief Ritar ett högerjusterat inmatningsfält med etikett, värde och aktiv markör.
 * När fältet saknar fokus och värdet är längre än bredden visas början av texten.
 * @param row Rad i fönstret.
 * @param colon_col Kolumn för kolonet efter fältetiketten.
 * @param label Etikettens text.
 * @param val Fältets aktuella textvärde.
 * @param width Fältets synliga bredd.
 * @param is_active 1 om fältet har aktivt fokus, annars 0.
 * @param cursor_pos Markörens teckenposition i fältet.
 * @param cur_y Utdatapekare för markörens y-position.
 * @param cur_x Utdatapekare för markörens x-position.
 */
void draw_field_aligned(int row, int colon_col, const char *label, const char *val,
			int width, int is_active, int cursor_pos,
			int *cur_y, int *cur_x);

/**
 * @brief Ritar bandväljarfältet.
 * @param row Rad i fönstret.
 * @param colon_col Kolumn för kolon efter etiketten.
 * @param val Aktuellt valt band.
 * @param is_active 1 om fältet har fokus.
 * @param band_selecting 1 om bandväljaren är i aktivt val-läge.
 * @param cur_y Utdatapekare för markör y.
 * @param cur_x Utdatapekare för markör x.
 */
void draw_band_selector_aligned(int row, int colon_col, const char *val,
				int is_active, int band_selecting,
				int *cur_y, int *cur_x);

/**
 * @brief Prioritetsnivåer för knappar i bottenlisten (lägre värde = viktigare, behålls längst vid smal terminal).
 */
typedef enum {
	FKEY_PRIO_CRITICAL = 1, /**< Kritisk navigering/sparning (Esc, Enter, F12, F4, F9, ^V i Display) */
	FKEY_PRIO_HIGH     = 2, /**< Viktiga primärkommandon (F1, F3, F5, Del, ^W, ^R, ^K, ^G) */
	FKEY_PRIO_NORMAL   = 3, /**< Vanliga kommandon (^L, ^A, ^P, F6, Ins, c, ^B, ^S, F10) */
	FKEY_PRIO_LOW      = 4  /**< Sekundära genvägar som kan döljas först på smal terminal (F2, F7, ^T, r, w/s) */
} UiKeyBarPrio;

/**
 * @brief Vy-typ som styr antal rader och basknappar i bottenlisten.
 */
typedef enum {
	KEYBAR_VIEW_MAIN = 0,     /**< Huvudskärm (DX eller Contest, 1 rad eller 2 vid smal bredd) */
	KEYBAR_VIEW_DISPLAY,      /**< Display Mode (skrivskyddad LAN-vy, 1 rad) */
	KEYBAR_VIEW_SETTINGS,     /**< F12 Inställningar (1 rad) */
	KEYBAR_VIEW_CABRILLO,     /**< Cabrillo 3.0-exportdialog (1 rad) */
	KEYBAR_VIEW_RIG_SETTINGS, /**< F12 -> Radiostyrning / CAT (1 rad) */
	KEYBAR_VIEW_THEME_EDITOR, /**< F12 -> Färgprofilseditor (1 rad) */
	KEYBAR_VIEW_SEARCH        /**< F3 Sökfält i nederkant (1 rad på LINES - 1) */
} UiKeyBarView;

/**
 * @brief Dynamisk kontextbeskrivning för kontextkänslig knappuppsättning i bottenlisten.
 */
typedef struct {
	UiKeyBarView view;
	FocusMode    focus_mode;
	int          active_field;        /**< Aktivt inmatningsfält (FLD_*) */
	int          is_contest;          /**< 1 om Contest Mode är aktivt */
	int          contest_ovr;         /**< 1 om Contest är i OVR, 0 om INS */
	int          ring_mode;           /**< 1 om ringläge (^G) är aktivt */
	int          filter_log;          /**< 1 om loggen filtreras efter inmatad signal (^E) */
	int          search_active;       /**< 1 om ett sökfilter (F3) är aktivt */
	int          editing_active;      /**< 1 om ett befintligt QSO redigeras i formuläret */
	int          time_frozen;         /**< >0 om UTC-klockan är fryst i formuläret */
	int          has_call_input;      /**< 1 om Signal-fältet har text */
	int          show_notes;          /**< 1 om noteringar visas i loggen (F6) */
	int          show_cluster;        /**< 1 om DX-klustret är påslaget */
	int          show_local_spot;     /**< 1 om lokal spottingpanel visas i stället för klustret */
	int          cat_enabled;         /**< 1 om CAT är påslaget i konfigurationen */
	int          cat_connected;       /**< 1 om CAT är aktivt ansluten till radion */
	int          qrz_lookup_enabled;  /**< 1 om QRZ-uppslag är Auto eller Manuell */
	int          has_marked_rows;     /**< 1 om minst en loggrad är markerad med INS */
	int          has_unhandled_rows;  /**< 1 om minst en loggrad är ohanterad (Ny ✗) */
	int          log_has_rows;        /**< 1 om logglistan har minst ett QSO */
	int          rig_active_field;    /**< Aktivt fält i Radiostyrning (för kontextuell F3) */
	int          rig_debug_paused;    /**< 1 om live-debugrutan i Radiostyrning är pausad (F6) */
} UiKeyBarContext;

/**
 * @brief Beskrivning av en kontextkänslig knappkandidat till bottenlisten.
 */
typedef struct {
	int         row;         /**< Målrad i listen: 0 = övre raden, 1 = undre raden */
	int         prio;        /**< Prioritet (FKEY_PRIO_CRITICAL .. FKEY_PRIO_LOW) */
	const char *fkey;        /**< Tangenttext (t.ex. "F1", "^W", "Enter", "Ins") */
	const char *label_full;  /**< Fullständig etikett på bredare skärm (t.ex. "Inställn.") */
	const char *label_short; /**< Kompakt etikett vid platsbrist (t.ex. "Inst", NULL = samma som label_full) */
	int         key_code;    /**< Ncurses-tangentkod vid musklick, eller ERR om ej klickbar */
} UiKeyBarItem;

/**
 * @brief Färdigberäknad placering för en synlig knapp i bottenlisten.
 */
typedef struct {
	int         row;      /**< Radindex i listen (0 .. num_rows - 1) */
	int         x1;       /**< Startkolumn (inklusive) */
	int         x2;       /**< Slutkolumn (inklusive) */
	const char *fkey;     /**< Tangenttext */
	const char *label;    /**< Vald etikett (label_full eller label_short) */
	int         key_code; /**< Ncurses-tangentkod vid musklick (eller ERR) */
} UiKeyBarPlaced;

/**
 * @brief Antal rader (1 eller 2) som bottenlisten behöver för ctx vid angiven bredd.
 * Inmatningsläget lägger Ctrl-kommandon utan F-tangent på samma rad när de får plats,
 * och på en andra rad när kolumnerna inte räcker för att visa dem. Övriga vyer är en rad.
 */
int tui_keybar_rows(const UiKeyBarContext *ctx, int cols);

/**
 * @brief Radantal för inmatningens bottenlist innan skärmen ritats.
 * Efter första ritningen används det radantal som faktiskt ritades.
 */
int tui_reserved_main_keybar_rows(const StationSettings *st, int is_contest);

/**
 * @brief Returnerar cachat radantal för bottenlisten (1 eller 2).
 * Innan första ritningen returneras TUI_MAIN_FKEY_ROWS.
 */
int tui_keybar_rows_cache(void);

/**
 * @brief Returnerar 1 om ringläget är aktivt, annars 0.
 */
int tui_get_ring_mode(void);

/**
 * @brief Bygger listan av kontextkänsliga knappkandidater för aktuell vy och UI-kontext.
 * @return Antal genererade kandidater i out_items.
 */
int tui_build_keybar_items(const UiKeyBarContext *ctx, UiKeyBarItem *out_items, int max_items);

/**
 * @brief Placerar knappkandidater på 1 eller 2 rader inom total_cols kolumner.
 * Komprimerar etiketter stegvis vid utrymmesbrist och prioriterar bort lägst prioriterade
 * knappar om inte alla får plats, med bibehållen vänster-till-höger-ordning.
 * @return Antal placerade knappar i out_placed.
 */
int tui_layout_keybar(const UiKeyBarItem *items, int count,
		      int num_rows, int total_cols,
		      UiKeyBarPlaced *out_placed, int max_out);

/**
 * @brief Registrerar färdigplacerade bottenlistknappar som klickbara mus-hitboxes
 * med start på skärmrad base_y (t.ex. LINES - num_rows).
 */
void tui_register_keybar_hits(int base_y, const UiKeyBarPlaced *placed, int placed_count);

/**
 * @brief Ritar den kontextkänsliga 1- eller 2-radiga funktionsknappslisten längst ned
 * och registrerar klickbara mus-hitboxes för alla placerade knappar.
 */
void tui_draw_keybar(const UiKeyBarContext *ctx);

/**
 * @brief Ritar rymdvädersrutan med mätvärden från hf.avitec.se och lokal grålinjerad.
 * Solraden räknas om varje UTC-minut.
 * @param top_y Övre radposition.
 * @param left_x Vänster kolumnposition.
 * @param width Total tillgänglig bredd.
 * @param locator Operatörens Maidenhead-lokator för sol- och grålinjeberäkning.
 */
void draw_space_weather_box(int top_y, int left_x, int width, const char *locator);

/**
 * @brief Beräknar kolonpositioner och värdebredder för rymdvädersrutan.
 * Första kolumnen ligger till vänster, sista kolumnen följer högerkanten
 * och mellanliggande kolumner fördelas över den lediga bredden.
 * Etikettbredden följer aktivt språk. Vid width >= 74 används fyra kolumner.
 * @param left_x Rutans vänsterkant.
 * @param width Rutans bredd.
 * @param colon Ut: kolonkolumn för upp till fyra fält. Oanvända sätts till left_x.
 * @param max_val Ut: största värdebredd för respektive fält. Oanvända sätts till 0.
 */
void tui_sw_column_layout(int left_x, int width, int colon[4], int max_val[4]);

/**
 * @brief Beräknar kolonlägen för inmatningsrutan så att etiketterna ryms innanför ramen.
 * Första kolumnen flyttas höger när anrop, frekvens eller datum är längre än standardläget.
 * Senare kolumner flyttas så att lokator, kommentar och namn inte krockar med föregående fält.
 * @param main_x Inmatningsrutans vänsterkant.
 * @param main_w Inmatningsrutans bredd.
 * @param colon Ut: kolonkolumn för de fyra fältkolumnerna.
 * @param dxcc_w Ut: synlig bredd för DXCC-värdet.
 */
void tui_input_form_columns(int main_x, int main_w, int colon[4], int *dxcc_w);

/**
 * @brief Samlad vy-beskrivning för huvudskärmens utritning (draw_main_screen).
 */
typedef struct {
	const StationSettings *st;
	const QSO             *qso;
	FocusMode              focus_mode;
	int                    active_field;
	int                    band_selecting;
	int                    field_cursor_pos;
	int                    time_frozen;
	int                    editing_index;
	QSOList               *log_list;
	int                    selected_log_pos;
	int                   *log_scroll_offset;
	const char            *search_filter;
	const char            *status_msg;
	const char            *qrb_str;
	const char            *quj_str;
	int                    selected_cluster_pos;
	int                   *cluster_scroll_offset;
	const ContestState    *contest;
	const char            *contest_sent;
	const char            *contest_rcvd;
	int                    contest_is_dupe;
	int                    contest_is_new_mult;
	int                    contest_invalid_band;
	int                    contest_invalid_mode;
	int                    display_mode;
	int                    ring_mode; /**< 1 när ringläget döljer redan hanterade rader */
	const DisplayHighlightTracker *display_highlights;
} MainScreenView;

/**
 * @brief Fyller en UiKeyBarContext utifrån huvudskärmens aktuella MainScreenView-tillstånd.
 */
void tui_populate_main_keybar_context(UiKeyBarContext *ctx, const MainScreenView *view);

/**
 * @brief Returnerar 1 om Contest-datumfältet ritades vid senaste contest-utritningen.
 */
int tui_contest_date_visible(void);

/**
 * @brief Returnerar kolumnen där Contest-bandvärdet ritades senast.
 */
int tui_contest_band_value_col(void);

/**
 * @brief Ritar huvudskärmen i Contest Mode (statistik, inmatningsfack och loggtabell).
 */
void draw_contest_main_screen(const MainScreenView *view, int main_x, int main_w,
			      int *cur_y, int *cur_x);

/**
 * @brief Ritar en infälld ruta nere till höger i loggen med anslutna peers OP och band.
 * Rutan visas bara i Display Mode när LAN-synk är igång.
 */
void draw_display_peer_inset(int log_top, int log_h, int main_x, int main_w);

/**
 * @brief Ritar hela huvudskärmen (inmatningsformulär, rymdväder, kluster och loggtabell).
 * @param view Pekare till MainScreenView med aktuellt UI-tillstånd.
 * @param cur_y Utdatapekare för terminalmarkörens rad.
 * @param cur_x Utdatapekare för terminalmarkörens kolumn.
 */
void draw_main_screen(const MainScreenView *view, int *cur_y, int *cur_x);

/**
 * @brief Visar och hanterar en sökdialog i fönstrets nederkant för att filtrera loggrader (F3).
 * @param st Min stations inställningar.
 * @param search_filter Sökfilterbuffer.
 * @param filter_sz Storlek på målbuffer.
 * @return 1 om sökningen bekräftades med Enter, 0 om den avbröts med Esc/F3.
 */
int run_search_bar(const StationSettings *st, char *search_filter, size_t filter_sz);

/**
 * @brief Visar en interaktiv modal drop-down meny för val av amatörband.
 * @param st Min stations inställningar.
 * @param qso Aktuellt QSO.
 * @param focus_mode Fokusläge.
 * @param active_field Aktivt fält.
 * @param field_cursor_pos Markörposition.
 * @param time_frozen Pekare till frystidsflagga.
 * @param editing_index Redigeringsindex.
 * @param log_list Logglistan.
 * @param selected_log_pos Vald loggrad.
 * @param log_scroll_offset Rullningsposition.
 * @param search_filter Sökfilter.
 * @param status_msg Statusmeddelande.
 * @param status_sz Storlek på statusbuffert.
 * @param qrb_str QRB-sträng.
 * @param quj_str QUJ-sträng.
 * @param band_row Rad där bandfältet ligger.
 * @param colon_col Kolumn för kolon.
 * @return 1 vid val, 0 vid avbryt, 2 vid Tab, 3 vid Shift-Tab.
 */
int run_band_dropdown(StationSettings *st, QSO *qso,
		      FocusMode focus_mode, int active_field,
		      int field_cursor_pos, int *time_frozen, int editing_index,
		      QSOList *log_list, int selected_log_pos, int *log_scroll_offset,
		      const char *search_filter, char *status_msg, size_t status_sz,
		      const char *qrb_str, const char *quj_str, int band_row, int colon_col,
		      const ContestState *contest, const char *contest_sent,
		      const char *contest_rcvd);

/**
 * @brief Hämtar pekare och maxlängd för det strängfält i QSO-strukturen som motsvarar ett fältindex.
 * @param qso Det aktuella QSO:t.
 * @param idx Fältindex (FLD_CALL, FLD_NAME, etc.).
 * @param max_len Utdatapekare för fältets maximala bufferstorlek.
 * @return Pekare till fältets textsträng, eller NULL vid ogiltigt index.
 */
char *get_qso_field_ptr(QSO *qso, int idx, size_t *max_len);

/**
 * @brief Synkroniserar markörpositionen till slutet av fältets aktuella text.
 * @param qso Det aktuella QSO:t.
 * @param active_field Fältindex.
 * @param cursor_pos Pekare till markörpositionen.
 */
void sync_cursor_to_field_end(QSO *qso, int active_field, int *cursor_pos);

/**
 * @brief Returnerar förvald visningskolumn (0..3) för ett inmatningsfält.
 * @param fld Fältindex.
 * @return Kolumnindex.
 */
int field_default_col(int fld);

/**
 * @brief Returnerar formulärrad (0..3) för ett inmatningsfält.
 * @param fld Fältindex.
 * @return Radindex.
 */
int field_row_index(int fld);

/**
 * @brief Beräknar nästa fältindex vid vertikal navigering med upp/ned-pilar.
 * @param current_field Aktuellt fält.
 * @param dir Riktning (-1 för uppåt, +1 för nedåt).
 * @param pref_col Föredragen kolumn.
 * @return Nytt fältindex.
 */
int step_field_vertical(int current_field, int dir, int pref_col);

/**
 * @brief Återställer formuläret inför inmatning av ett nytt QSO.
 * Fyller i senast använda frekvens, band, mode och sätter klockan i live-läge.
 * @param qso Det QSO som återställs.
 * @param st Min stations inställningar.
 * @param time_frozen Pekare till frystidsflaggan (sätts till 0).
 * @param active_field Pekare till aktivt fält (sätts till FLD_CALL).
 * @param field_cursor_pos Pekare till markörpositionen (sätts till 0).
 * @param editing_index Pekare till redigeringsindex (sätts till -1).
 * @param last_lookup_call Buffer för senast uppslagna signal.
 * @param current_qrb Buffer för QRB.
 * @param current_quj Buffer för QUJ.
 */
void reset_qso_form(QSO *qso, const StationSettings *st, int *time_frozen, int *active_field,
		    int *field_cursor_pos, int *editing_index, char *last_lookup_call,
		    char *current_qrb, char *current_quj);

/**
 * @brief Öppnar snabbmodal för byte av aktiv operatörssignal (Ctrl+P / klick i topplisten).
 * Visar lista över tidigare använda operatörer i loggen samt fri inmatning.
 * @return 1 om operatören ändrades, 0 vid avbryt.
 */
int run_operator_switch_modal(StationSettings *st, const QSOList *log_list,
			      char *status_msg, size_t status_sz);

/**
 * @brief Visar nätverksstatusmodal för Multi-op LAN-synk med anslutna peers, OP, band och koordinator.
 */
void run_net_sync_status_modal(const StationSettings *st);

#ifdef __cplusplus
}
#endif

#endif /* TUI_H */
