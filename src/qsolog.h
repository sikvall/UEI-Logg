/**
 * @file qsolog.h
 * @brief Globala definitioner, strukturer och konstanter för UEI-Logg / qsolog.
 */

#ifndef QSOLOG_H
#define QSOLOG_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "version.h"
#include "i18n.h"
#include "rig_cat.h"
#include <ctype.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define APP_DATA_DIR_NAME ".ueilogg"
#define DEFAULT_LOG_NAME  "qsolog.sq3"
#define DEFAULT_ADIF_NAME "qsolog.adi"
#define CONFIG_FILE_NAME  "station.conf"
#define DXCC_FILE_NAME    "dxcc.txt"
#define CONTESTS_DIR_NAME "contests"

#ifndef SYSTEM_DATA_DIR
#define SYSTEM_DATA_DIR "/usr/share/ueilogg"
#endif
#define SYSTEM_DXCC_FILE SYSTEM_DATA_DIR "/" DXCC_FILE_NAME
#define LOCAL_SYSTEM_DXCC_FILE "/usr/local/share/ueilogg/" DXCC_FILE_NAME
#define SYSTEM_CONTESTS_DIR SYSTEM_DATA_DIR "/" CONTESTS_DIR_NAME
#define LOCAL_SYSTEM_CONTESTS_DIR "/usr/local/share/ueilogg/" CONTESTS_DIR_NAME

/** @brief Returnerar sökvägen till användarens applikationskatalog (~/.ueilogg). */
const char *get_app_data_dir(void);
/** @brief Skapar ~/.ueilogg vid behov med rättighet 0700. @return 0 vid framgång, -1 vid fel. */
int ensure_app_data_dir(void);
/** @brief Bygger fullständig sökväg till en fil inuti ~/.ueilogg/. */
void build_app_data_path(const char *filename, char *out, size_t out_sz);
/** @brief Returnerar standardsökvägen till primär SQLite-databas (~/.ueilogg/qsolog.sq3). */
const char *get_default_log_file_path(void);
/** @brief Returnerar standardsökvägen till äldre ADIF-fil (~/.ueilogg/qsolog.adi). */
const char *get_default_adif_file_path(void);
/** @brief Returnerar sökvägen till konfigurationsfilen (~/.ueilogg/station.conf). */
const char *get_config_file_path(void);
/** @brief Returnerar sökvägen till användarens DXCC-fil (~/.ueilogg/dxcc.txt). */
const char *get_dxcc_file_path(void);
/** @brief Returnerar sökvägen till användarens tävlingsregelkatalog (~/.ueilogg/contests). */
const char *get_contests_dir_path(void);
/** @brief Normaliserar ett databasnamn (lägger till .sq3 och sanerar ogiltiga sökvägstecken). */
void normalize_db_name(const char *input, char *out, size_t out_sz);
/** @brief Löser upp ett databasnamn eller absolut sökväg till fullständig filväg. */
void resolve_db_path(const char *name_or_path, char *out, size_t out_sz);
/**
 * @brief Bygger sökväg till data installerad bredvid programmet:
 *        `<katalog-för-exe>/../share/ueilogg/<rel>`.
 *        Fungerar för /usr, /usr/local och `./install.sh --prefix=...`.
 * @return 0 om sökvägen fick plats, annars -1.
 */
int build_installed_data_path(const char *rel, char *out, size_t out_sz);
/** @brief Kopierar systemets standard-dxcc.txt till ~/.ueilogg/ om användaren saknar en egen. */
int ensure_dxcc_file_seeded(void);
/** @brief Kopierar saknade standardregelfiler (*.contest) till ~/.ueilogg/contests/. */
int ensure_contests_seeded(void);

#ifndef DEFAULT_LOG_FILE
#define DEFAULT_LOG_FILE get_default_log_file_path()
#endif

extern char g_log_filename[PATH_MAX];
#ifndef LOG_FILE
#define LOG_FILE (g_log_filename[0] ? g_log_filename : get_default_log_file_path())
#endif
#ifndef CONFIG_FILE
#define CONFIG_FILE get_config_file_path()
#endif
#ifndef DXCC_FILE
#define DXCC_FILE get_dxcc_file_path()
#endif

#define MIN_COLS 60
#define MIN_LINES 24
#define QSO_FIELD_COUNT 13
#define STATION_FIELD_COUNT 39

enum {
	SMETER_MODE_OFF     = 0, /**< Visa aldrig S-meter */
	SMETER_MODE_DX      = 1, /**< Visa S-meter endast i DX-läge (default) */
	SMETER_MODE_CONTEST = 2, /**< Visa S-meter endast i Contest-läge */
	SMETER_MODE_BOTH    = 3  /**< Visa S-meter i både DX- och Contest-läge */
};

#ifndef KEY_CTRL_HOME
#define KEY_CTRL_HOME 2001
#endif
#ifndef KEY_CTRL_END
#define KEY_CTRL_END 2002
#endif
#ifndef KEY_CTRL_UP
#define KEY_CTRL_UP 2003
#endif
#ifndef KEY_CTRL_DOWN
#define KEY_CTRL_DOWN 2004
#endif
#ifndef KEY_CTRL_RIGHT
#define KEY_CTRL_RIGHT 2005
#endif
#ifndef KEY_CTRL_LEFT
#define KEY_CTRL_LEFT 2006
#endif

/* Tillåtna band i bandlistan samt standardfrekvens (MHz) med 3 decimaler */
extern const char * const BAND_OPTIONS[];
extern const char * const BAND_DEFAULT_FREQ[];
#define BAND_OPTION_COUNT 14

/* Färgscheman (UEI-tema, Borland Turbo Pascal, Midnight Commander, Monokrom, Retro Ambra, Arktisk Natt, Field Day, Mörkerläge, Solarized Dark, Dracula, Militärradio samt Egen profil) */
extern const char * const THEME_NAMES[];

/**
 * @brief Returnerar lokaliserat visningsnamn för ett färgschema (0..THEME_COUNT-1).
 */
const char *theme_display_name(int idx);
#define THEME_COUNT 16
#define THEME_DEFAULT 0
#define THEME_CUSTOM 15

/**
 * @brief Radens bakgrundsfärg i loggradskomponenten.
 */
enum {
	LOG_COLOR_NORMAL = 0, /**< Standard / Normal */
	LOG_COLOR_GREEN  = 1, /**< Grön */
	LOG_COLOR_YELLOW = 2, /**< Gul */
	LOG_COLOR_RED    = 3, /**< Röd */
	LOG_COLOR_COUNT  = 4
};

/**
 * @brief Egen anpassad färgprofil (Custom Theme).
 * Innehåller index till färger i paletten för respektive gränssnittselement.
 */
typedef struct {
	int bg_main;        /**< 0: Huvudbakgrund */
	int fg_text;        /**< 1: Normal text */
	int border;         /**< 2: Normala fönsterramar */
	int border_active;  /**< 3: Aktiv fönsterram (Fokus) */
	int title;          /**< 4: Titlar & fönsterrubriker */
	int label;          /**< 5: Fältetiketter (Signal:, QTH:) */
	int field_act_bg;   /**< 6: Aktivt fält (Bakgrund) */
	int field_act_fg;   /**< 7: Aktivt fält (Text) */
	int sel_bg;         /**< 8: Vald loggrad (Bakgrund) */
	int sel_fg;         /**< 9: Vald loggrad (Text) */
	int topbar_bg;      /**< 10: Titelrad / Topplist (Bakgrund) */
	int topbar_fg;      /**< 11: Titelrad / Topplist (Text) */
	int status_ok;      /**< 12: Status OK / bock */
	int status_warn;    /**< 13: Varning / fel / kryss */
	int status_bar_bg;  /**< 14: Statusrad (Bakgrund) */
	int status_bar_fg;  /**< 15: Statusrad (Text) */
	int row_green_bg;   /**< 16: Grön QSO-rad (Bakgrund) */
	int row_yellow_bg;  /**< 17: Gul QSO-rad (Bakgrund) */
	int row_red_bg;     /**< 18: Röd QSO-rad (Bakgrund) */
} CustomTheme;

/**
 * @brief Fokusläge i huvudgränssnittet (F4 växlar mellan inmatning och loggrader).
 */
typedef enum {
	FOCUS_INPUT   = 0, /**< Tangentbordsfokus i QSO-inmatningsfälten */
	FOCUS_LOG     = 1, /**< Tangentbordsfokus i listan över tidigare loggrader */
	FOCUS_CLUSTER = 2  /**< Tangentbordsfokus i kluster- eller lokal spottingruta (Ctrl+K) */
} FocusMode;

/**
 * @brief Exportläge vid skapande av ADIF-filer.
 */
enum {
	EXPORT_MODE_ALL      = 0, /**< Exportera alla QSO-poster */
	EXPORT_MODE_MARKED   = 1, /**< Exportera endast rader markerade med INS */
	EXPORT_MODE_ONLY_NEW = 2  /**< Exportera endast nya/ohanerande rader */
};

/**
 * @brief Lägen för QRZ.COM-uppslag (inställning: Auto QRZ.COM).
 */
enum {
	QRZ_MODE_OFF    = 0, /**< Av helt och hållet */
	QRZ_MODE_AUTO   = 1, /**< Auto: Slå upp automatiskt vid inmatning */
	QRZ_MODE_MANUAL = 2  /**< Manuell: Uppslag endast vid manuell F5-tryckning */
};

/**
 * @brief Lägen för direktloggning mot QRZ.COM Logbook API (inställning: Direktlogg QRZ.COM).
 */
enum {
	QRZ_LOG_OFF    = 0, /**< Av: Ingen direktloggning mot QRZ.COM */
	QRZ_LOG_AUTO   = 1, /**< Automatisk: Loggning sker direkt på Enter även till QRZ.COM */
	QRZ_LOG_MANUAL = 2  /**< Manuell: Loggning till QRZ.COM sker med Ctrl+L på loggrad eller i inmatningsrutan */
};

/**
 * @brief Index för inmatningsfälten i visnings- och tabulatorordning (4 rader).
 */
enum {
	FLD_CALL = 0,  /**< Rad 1: Signal (10 tecken) */
	FLD_RSTS = 1,  /**< Rad 1: RST T / sänd rapport (6 tecken) */
	FLD_RSTR = 2,  /**< Rad 1: RST R / mottagen rapport (6 tecken) */
	FLD_NAME = 3,  /**< Rad 1: Namn (12-16 tecken) */
	FLD_DXCC = 4,  /**< Rad 2: DXCC-land (14-15 tecken) */
	FLD_GRID = 5,  /**< Rad 2: Maidenhead-lokator (6 tecken) */
	FLD_QTH  = 6,  /**< Rad 2: QTH (12-16 tecken) */
	FLD_FREQ = 7,  /**< Rad 3: Frekvens i MHz */
	FLD_BAND = 8,  /**< Rad 3: Amatörband (dropdown) */
	FLD_MODE = 9,  /**< Rad 3: Trafiksätt (t.ex. SSB, CW, FT8) */
	FLD_DATE = 10, /**< Rad 4: Datum (YYYY-MM-DD) */
	FLD_TIME = 11, /**< Rad 4: Tid UTC (HH:MM) */
	FLD_COMM = 12  /**< Rad 4: Notering / kommentar */
};

/**
 * @brief Inställningar för Multi-op LAN-synk (P2P-mesh över UDP/TCP).
 */
typedef struct {
	int  enabled;          /**< NET_SYNC_ENABLED: 0=Av, 1=På */
	int  prio;             /**< NET_SYNC_PRIO: 0=Normal, 1=Föredragen koordinator */
	int  port;             /**< NET_SYNC_PORT / NET_SYNC_UDP_PORT: UDP-discoveryport (default 17373) */
	int  tcp_port;         /**< NET_SYNC_TCP_PORT: TCP-lyssnarport (0 = UDP-port + 1 / auto) */
	char bind_addr[64];    /**< NET_SYNC_BIND: Lokal NIC (t.ex. eth0) eller IPv4 (tomt = alla) */
	char peers[256];       /**< NET_SYNC_PEERS: Valfri kommaseparerad lista host[:port] */
	char pin[64];          /**< NET_SYNC_PIN: Valfri delad PIN för HMAC-autentisering */
} NetSyncConfig;

/**
 * @brief Konfiguration för min egen station (station.conf).
 */
typedef struct {
	char call[32];         /**< Egen anropssignal (ADIF: STATION_CALLSIGN) */
	char operator_call[32]; /**< Aktiv operatörssignal (ADIF: OPERATOR, tomt = samma som call) */
	char name[64];         /**< Eget namn (ADIF: MY_NAME) */
	char qth[64];          /**< Eget QTH (ADIF: MY_CITY) */
	char gridsquare[16];   /**< Egen lokator (ADIF: MY_GRIDSQUARE) */
	char timezone[32];     /**< Lokal tidszon (t.ex. UTC+1, Europe/Stockholm) */
	char cq_zone[8];       /**< Egen CQ-zon 1-40 (ADIF: MY_CQ_ZONE) */
	char itu_zone[8];      /**< Egen ITU-zon 1-90 (ADIF: MY_ITU_ZONE) */
	char state[32];        /**< Eget län (ADIF: MY_STATE, t.ex. AB, E, O, M) */
	char district[16];     /**< Eget distrikt (t.ex. SM-distrikt 0-7) */
	char county[64];       /**< Egen kommun (ADIF: MY_CNTY) */
	char club[64];         /**< Radioklubb (Cabrillo: CLUB) */
	char email[96];        /**< Operatörens e-postadress (Cabrillo: EMAIL) */
	char qrz_username[36]; /**< QRZ.COM användarnamn */
	char qrz_password[36]; /**< QRZ.COM lösenord */
	char qrz_api_key[64];  /**< QRZ.COM Logbook API-nyckel (för logbook.qrz.com/api) */
	int  qrz_enabled;      /**< QRZ-uppslagsläge: QRZ_MODE_OFF (0), QRZ_MODE_AUTO (1), QRZ_MODE_MANUAL (2) */
	int  qrz_log_enabled;  /**< QRZ-direktloggningsläge: QRZ_LOG_OFF (0), QRZ_LOG_AUTO (1), QRZ_LOG_MANUAL (2) */
	int  theme;            /**< Index för aktivt färgschema (0..THEME_COUNT-1) */
	CustomTheme custom_theme; /**< Egen anpassad färgprofil */
	int  auto_rst_59;      /**< 1 om RST förifylls automatiskt med 59/599 vid nytt QSO */
	int  filter_log;       /**< 1 om loggrader filtreras automatiskt efter inmatad signal */
	int  show_stats;       /**< 1 om statistikrutan ovanför QSO-inmatningen ska visas (default 1) */
	int  show_space_weather; /**< 1 om rymdvädersrutan längst ned ska visas (default 1) */
	int  show_smeter;      /**< S-meter-visningsläge: SMETER_MODE_OFF/DX/CONTEST/BOTH (default SMETER_MODE_DX) */
	int  mouse_enabled;    /**< 1 om musstyrning i terminalen är aktiverad (default 1) */
	I18nLang language;     /**< Aktivt programspråk (I18N_SV/EN/FI/EO, default I18N_SV) */
	int  show_notes;       /**< 1 om noteringsrader i loggen ska visas (default 1) */
	int  show_cluster;     /**< 1 om DX-klusterfönstret till vänster ska visas (F11/Ctrl+D) */
	int  show_local_spot;  /**< 1 om lokal spottingpanel visas i stället för klustret (Ctrl+N) */
	int  cluster_band_filter; /**< 1 om DX-klustret filtrerar på inställt band, 0 för alla band (Ctrl+B) */
	char cluster_host[64]; /**< Värdnamn för DX-Kluster (default: "dxc.w3lpl.net") */
	int  cluster_port;     /**< Port för DX-Kluster (default: 7373) */
	char last_freq[32];    /**< Senast använda frekvens */
	char last_band[16];    /**< Senast använda band */
	char last_mode[16];    /**< Senast använda mode */
	char db_name[128];     /**< Filnamn för aktiv SQLite-databas i ~/.ueilogg/ (default: qsolog.sq3) */
	RigConfig rig;         /**< Inställningar för CAT-radiostyrning via Hamlib */
	NetSyncConfig net_sync; /**< Inställningar för Multi-op LAN-synk (P2P-mesh) */
} StationSettings;

/**
 * @brief Data för ett enskilt QSO (kontakt).
 */
typedef struct {
	int64_t id;          /**< Primärnyckel (rowid) i SQLite3-databasen */
	char call[32];       /**< Motstationens anropssignal (ADIF: CALL) */
	char name[64];       /**< Motstationens operatörsnamn (ADIF: NAME) */
	char date[16];       /**< QSO-datum i format YYYY-MM-DD (ADIF: QSO_DATE) */
	char time_utc[16];   /**< QSO-tid i UTC format HH:MM (ADIF: TIME_ON) */
	char gridsquare[16]; /**< Motstationens Maidenhead-lokator (ADIF: GRIDSQUARE) */
	char freq[32];       /**< Frekvens i MHz (ADIF: FREQ) */
	char band[16];       /**< Amatörband (ADIF: BAND) */
	char mode[16];       /**< Trafiksätt (ADIF: MODE) */
	char rst_sent[16];   /**< Sänd rapport RST T (ADIF: RST_SENT) */
	char rst_rcvd[16];   /**< Mottagen rapport RST R (ADIF: RST_RCVD) */
	char qth[64];        /**< Motstationens ort eller land (ADIF: QTH) */
	char dxcc[64];       /**< DXCC-land (ADIF: COUNTRY) */
	char comment[256];   /**< Kommentar eller notering (ADIF: COMMENT) */
	char distance[16];   /**< Beräknat avstånd i km (ADIF: DISTANCE) */
	int  handled;        /**< Hanteringsstatus: 0 = ny (✗), 1 = hanterad (✓) */
	int  marked;         /**< 1 om raden är tillfälligt markerad med INS */
	int  color;          /**< Radfärg: 0=Standard/Normal, 1=Grön, 2=Gul, 3=Röd */
	char qrz_logid[32];  /**< QRZ.COM Logbook LOGID (ADIF: APP_QRZLOG_LOGID), tomt om ej känt */
	char stx[64];        /**< Sänt tävlingsutbyte / löpnummer (ADIF: STX / STX_STRING) */
	char srx[64];        /**< Mottaget tävlingsutbyte / meddelande (ADIF: SRX / SRX_STRING) */
	char cqz[8];         /**< Mottagen CQ-zon (ADIF: CQZ) */
	char ituz[8];        /**< Mottagen ITU-zon (ADIF: ITUZ) */
	char contest_id[64]; /**< Tävlings-ID (ADIF: CONTEST_ID) */
	char operator_call[32]; /**< Operatörssignal som körde QSO:t (ADIF: OPERATOR) */
	char sync_uuid[36];  /**< Globalt unikt UUID (32 hex) för Multi-op LAN-synk */
	int  sync_rev;       /**< Monotont ökande revisionsnummer (>= 1) */
	int  sync_deleted;   /**< 1 = raderad tombstone (soft-delete), 0 = aktiv */
	int64_t sync_updated_ms; /**< UTC-tidsstämpel i millisekunder vid senaste ändring */
	char sync_origin[24]; /**< node_id (16 hex) för ursprungs-/ändringsnod */
} QSO;

/**
 * @brief Returnerar aktiv operatörssignal (operator_call om satt, annars stationens call).
 */
static inline const char *station_effective_operator(const StationSettings *st)
{
	if (st == NULL) return "";
	return (st->operator_call[0] != '\0') ? st->operator_call : st->call;
}

/**
 * @brief Returnerar effektiv operatörssignal för ett befintligt QSO.
 * Om QSO:t saknar lagrad operatörssignal faller det tillbaka på stationens
 * anropssignal (call), inte en senare vald tillfällig operatör.
 */
static inline const char *qso_effective_operator(const QSO *qso, const StationSettings *st)
{
	if (qso != NULL && qso->operator_call[0] != '\0') return qso->operator_call;
	if (st != NULL && st->call[0] != '\0') return st->call;
	return "";
}

/**
 * @brief Dynamisk lista av lagrade QSO-poster (Loggrader).
 */
typedef struct {
	QSO *items;      /**< Pekare till allokerad array av QSO:n */
	size_t count;    /**< Antal poster i listan */
	size_t capacity; /**< Allokerad kapacitet */
} QSOList;

#endif /* QSOLOG_H */
