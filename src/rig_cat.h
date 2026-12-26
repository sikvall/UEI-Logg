/**
 * @file rig_cat.h
 * @brief Radiostyrning (CAT) via Hamlib (dynamiskt laddad via dlopen) med bakgrundstråd och live-debugruta.
 */

#ifndef RIG_CAT_H
#define RIG_CAT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RIG_MODEL_DEFAULT_IC7300 3073
#define RIG_MODEL_ID_DUMMY       1
#define RIG_MODEL_ID_NETRIGCTL   2
#define RIG_MODEL_ID_FLRIG       4

#define RIG_DEBUG_RING_SIZE      256

#define RIG_SMETER_MIN_DB           (-54) /* S0 vid 6 dB/S = -54 dB rel. S9 */
#define RIG_SMETER_MAX_DB           60    /* S9+60 = +60 dB rel. S9 */
#define RIG_SMETER_PEAK_HOLD_MS     2000  /* 2,0 s kvarhängande maxvärde */
#define RIG_SMETER_DECAY_DB_SEC     3     /* 3 dB/s mjukt avklingande */
#define RIG_SMETER_DEFAULT_DB_PER_S 6     /* IARU Region 1: 6 dB per S-enhet */
#define RIG_SMETER_IARU_S9_HF_DBM   (-73) /* IARU Region 1 HF (<30 MHz): S9 = -73 dBm */
#define RIG_SMETER_IARU_S9_VHF_DBM  (-93) /* IARU Region 1 VHF/UHF (>=30 MHz): S9 = -93 dBm */
#define RIG_SMETER_VHF_FREQ_HZ      30000000.0
#define RIG_TX_PWR_AVG_SAMPLES      5     /* 5-punkters glidande medelvärde för stabil TX-effektmätare */
#define RIG_SMETER_AVG_SAMPLES      5     /* 5-punkters glidande medelvärde för S-meterns sifferavläsning */

typedef struct {
	float samples[RIG_TX_PWR_AVG_SAMPLES];
	int   count;
	int   idx;
} RigTxPowerAvg;

typedef struct {
	int samples[RIG_SMETER_AVG_SAMPLES];
	int count;
	int idx;
} RigSmeterAvg;

#define RIG_SMETER_FLOOR_WINDOW_SEC 30    /* Brusgolv: lägsta nivå i ett glidande 30 s-fönster */
#define RIG_SMETER_FLOOR_TX_GUARD_MS   2000 /* Spärrtid efter TX/PTT innan brusgolvet matas igen (AGC-återhämtning) */
#define RIG_SMETER_FLOOR_ATU_GUARD_MS  4000 /* Spärrtid efter startad ATU-tune (radion sänder bärvåg) */
#define RIG_SMETER_FLOOR_MUTE_GUARD_MS 1500 /* Spärrtid efter mottagaren rapporterat S0/tyst (TX, mute) */

/* Brusgolvsfönster: ett minvärde per sekund i en ringbuffert (30 x 1 s) */
typedef struct {
	int     bucket_min_db[RIG_SMETER_FLOOR_WINDOW_SEC];
	int64_t bucket_sec[RIG_SMETER_FLOOR_WINDOW_SEC]; /* Sekundnummer (now_ms/1000) eller -1 = tom */
} RigSmeterFloor;

enum {
	RIG_CONN_TYPE_SERIAL  = 0, /* USB / RS-232 direkt mot radio */
	RIG_CONN_TYPE_RIGCTLD = 1, /* Hamlib rigctld över TCP (127.0.0.1:4532) */
	RIG_CONN_TYPE_FLRIG   = 2  /* flrig över TCP (127.0.0.1:12345) */
};

enum {
	RIG_CFG_PARITY_AUTO = 0,
	RIG_CFG_PARITY_NONE = 1,
	RIG_CFG_PARITY_EVEN = 2,
	RIG_CFG_PARITY_ODD  = 3
};

enum {
	RIG_CFG_HS_AUTO     = 0,
	RIG_CFG_HS_NONE     = 1,
	RIG_CFG_HS_HARDWARE = 2, /* RTS/CTS */
	RIG_CFG_HS_XONXOFF  = 3
};

enum {
	RIG_LINE_OFF   = 0, /* Säkert förval: nycklar ej PTT/CW */
	RIG_LINE_ON    = 1, /* Drivspänning för äldre CI-V-interface */
	RIG_LINE_UNSET = 2  /* Lämna orörd / modellstandard */
};

enum {
	RIG_SYNC_MODE_OFF    = 0, /* Synka endast Frekvens & Band */
	RIG_SYNC_MODE_SMART  = 1, /* Bevarar FT8/FT4 när radion står i PKTUSB/USB-D */
	RIG_SYNC_MODE_DIRECT = 2  /* Skriv alltid över Mode direkt från radion */
};

typedef enum {
	RIG_CONN_DISABLED = 0,
	RIG_CONN_CONNECTING, /* Öppnar porten eller väntar på första svar */
	RIG_CONN_CONNECTED,  /* Radion har svarat på en läsning */
	RIG_CONN_ERROR,
	RIG_CONN_LOCKED
} RigConnState;

typedef struct {
	int  enabled;          /* 0 = Av, 1 = På */
	int  conn_type;        /* RIG_CONN_TYPE_SERIAL / RIGCTLD / FLRIG */
	int  model_id;         /* Hamlib rig_model_t (default 3073 = IC-7300) */
	char port[256];        /* "/dev/serial/by-id/...", "/dev/ttyUSB0", "127.0.0.1:4532" */
	int  baud_rate;        /* 0 = Modellstandard, annars 1200..115200 */
	int  data_bits;        /* 0 = Modellstandard, 7 eller 8 */
	int  stop_bits;        /* 0 = Modellstandard, 1 eller 2 */
	int  parity;           /* RIG_CFG_PARITY_* */
	int  handshake;        /* RIG_CFG_HS_* */
	int  dtr_state;        /* RIG_LINE_* (default RIG_LINE_OFF) */
	int  rts_state;        /* RIG_LINE_* (default RIG_LINE_OFF) */
	char civ_addr[16];     /* Tom = modellstandard, t.ex. "0x94" */
	int  poll_ms;          /* Pollintervall i ms (default 250) */
	int  timeout_ms;       /* Kommando-timeout i ms (default 500) */
	char extra_conf[128];  /* Avancerade nyckel=värde-par (som rigctl -C) */
	int  sync_mode;        /* RIG_SYNC_MODE_* (default RIG_SYNC_MODE_SMART) */
	int  qsy_on_spot;      /* 1 = styr radion vid Enter i DX-klustret */
	int  spot_auto_mode;      /* 1 = sätt även mode när info finns i spotten (2 = inkl. bandplan) */
	int  qsy_on_form_edit;    /* 1 = manuell inmatning av frekvens/band/mode styr radion */
	int  tune_on_band_change; /* 1 = kör antennavstämning (RIG_OP_TUNE) vid QSY till nytt band (default 0) */
	int  smeter_db_per_s;     /* Kalibrering: dB per S-steg (6 = IARU-standard, eller 3) */
	int  smeter_s9_hf_dbm;    /* Kalibrering: S9-referens på HF (<30 MHz) i dBm (default -73) */
	int  smeter_s9_vhf_dbm;   /* Kalibrering: S9-referens på VHF/UHF (>=30 MHz) i dBm (default -93) */
	int  smeter_decay_db_sec; /* Peak-hold återgångshastighet i dB/s (3 = standard, eller 6) */
} RigConfig;

typedef struct {
	RigConnState state;
	double       freq_hz;          /* Aktuell frekvens i Hz (t.ex. 14195000.0) */
	char         freq_mhz_str[32]; /* Avrundad MHz-sträng i formatet MMMM.KKK (exakt 3 decimaler) */
	char         band[16];         /* Härlett band (t.ex. "20 m") */
	char         raw_mode[16];     /* Hamlib-mode ("USB", "LSB", "CW", "PKTUSB", ...) */
	char         log_mode[16];     /* Mappat logg-mode ("SSB", "CW", "DATA", ...) */
	int          smeter_supported; /* 1 om ansluten radio stöder och har lämnat S-meterdata */
	int          smeter_valid;     /* 1 om aktuellt S-värde är giltigt */
	int          smeter_db_per_s;  /* Aktivt dB per S-steg (3 eller 6) */
	int          smeter_s9_ref_dbm; /* Aktiv S9-referens i dBm (-73 HF / -93 VHF eller egen) */
	int          smeter_decay_db_sec; /* Aktiv peak-hold återgångshastighet (3 eller 6 dB/s) */
	int          smeter_db;        /* Senast lästa kalibrerade signalstyrka i dB rel. S9 (ofiltrerad realtid) */
	int          smeter_avg_db;    /* 5-punkters glidande medelvärde i dB rel. S9 (för sifferavläsning) */
	int          smeter_peak_db;   /* Kvarhängande maxvärde (peak-hold) i dB rel. S9 */
	int          smeter_floor_db;  /* Brusgolv: lägsta nivå senaste 30 s i dB rel. S9 */
	int          smeter_floor_valid; /* 1 om smeter_floor_db innehåller minst ett mätvärde */
	int          tx_active;        /* 1 om radion sänder just nu (PTT aktiv) */
	int          tx_power_supported; /* 1 om radion kan lämna uteffekt under TX */
	int          tx_power_valid;   /* 1 om aktuellt TX-effektvärde är giltigt */
	int          tx_power_is_pct;  /* 1 om värdet anges i % (0..100) i stället för watt */
	float        tx_power_w;       /* Aktuell uteffekt i watt (eller % om tx_power_is_pct) */
	float        tx_power_peak_w;  /* Kvarhängande maxeffekt (PEP peak-hold) i watt (eller %) */
	float        tx_power_max_w;   /* Skalans maxeffekt i watt (t.ex. 10, 25, 50, 100, 200) */
	int          perm_denied;      /* 1 om senaste felet var EACCES (dialout saknas) */
	long         lock_owner_pid;   /* >0 om RIG_CONN_LOCKED och ägarens PID kunde läsas */
	uint64_t     seq;              /* Ökar vid varje faktisk ändring från radion */
	int          last_qsy_failed;  /* 1 om senaste rig_set_freq misslyckades */
	char         status_msg[128];  /* Läsbart tillstånd för UI/F12 */
} RigSnapshot;

typedef enum {
	RIG_DIR_INFO  = 0, /* * Statushändelse (ansluten, kopplade ned, timeout) */
	RIG_DIR_TX    = 1, /* > Skickat till radion */
	RIG_DIR_RX    = 2, /* < Mottaget från radion */
	RIG_DIR_ERROR = 3  /* ! Felmeddelande / NAK / EACCES */
} RigDebugDir;

typedef struct {
	char          time_str[16]; /* HH:MM:SS.mmm */
	RigDebugDir   dir;          /* RIG_DIR_TX ('>'), RIG_DIR_RX ('<'), INFO ('*'), ERROR ('!') */
	char          line[160];    /* Hexdump-rad ("FE FE ...  |..|") eller status/feltext */
	unsigned char raw[64];      /* Rå bytes för TX/RX (breddanpassad hexdump i TUI) */
	size_t        raw_len;      /* Antal råa bytes (0 för INFO/ERROR) */
} RigDebugEntry;

typedef struct {
	int  model_id;
	char mfg_name[32];
	char model_name[48];
} RigModelInfo;

/* Livscykel */
/** @brief Fyller en RigConfig med säkra förval (IC-7300, DTR/RTS Av, 250 ms pollning). */
void rig_config_init_defaults(RigConfig *cfg);
/** @brief Initierar CAT-modulen och laddar libhamlib dynamiskt via dlopen() om installerat. */
void rig_cat_init(void);
/** @brief Startar eller omkonfigurerar CAT-bakgrundstråden med ny radiokonfiguration. */
void rig_cat_start(const RigConfig *cfg);
/** @brief Signalerar CAT-bakgrundstråden att avbryta (icke-blockerande, för parallell nedstängning). */
void rig_cat_signal_stop(void);
/** @brief Stoppar CAT-bakgrundstråden och väntar in avslut med pthread_join(). */
void rig_cat_stop(void);
/** @brief Stoppar CAT-tråden och frigör laddat Hamlib-bibliotek (dlclose). */
void rig_cat_cleanup(void);

/* Status & läsning */
/** @brief Returnerar 1 om libhamlib kunde laddas vid körning, annars 0. */
int         rig_cat_has_hamlib(void);
/** @brief Returnerar Hamlibs versionssträng, eller "Ej laddad" om Hamlib saknas. */
const char *rig_cat_hamlib_version(void);
/** @brief Returnerar 1 om aktiv anslutning mot radion är uppe, annars 0. */
int         rig_cat_is_connected(void);
/** @brief Returnerar 1 om CAT är ansluten OCH radion kan lämna S-meterdata, annars 0. */
int         rig_cat_has_smeter(void);
/** @brief Hämtar en trådsäker ögonblicksbild av senaste lästa frekvens, band och mode. */
void        rig_cat_get_snapshot(RigSnapshot *out);

/* Styrning (icke-blockerande) */
/** @brief Köar en asynkron frekvens-/modeändring (QSY) till CAT-tråden. @return 0 vid köning, -1 vid fel. */
int rig_cat_qsy_async(double freq_hz, const char *preferred_rig_mode);
/** @brief Köar ett asynkront ATU-tuningskommando (RIG_OP_TUNE) till CAT-tråden. @return 0 vid köning, -1 vid fel. */
int rig_cat_tune_async(void);

/* Debug-spårning för inställningssidans live-debugruta */
/** @brief Slår på eller av detaljerad Hamlib TX/RX-spårning för debugrutan. */
void     rig_cat_set_trace_enabled(int enabled);
/** @brief Returnerar monoton räknare för debug-ringbufferten (för flimmerfri omritning). */
uint64_t rig_cat_get_debug_seq(void);
/** @brief Kopierar de senaste debugposterna i kronologisk ordning. @return Antal kopierade poster. */
int      rig_cat_get_debug_entries(RigDebugEntry *out, int max_entries);
/** @brief Tömmer live-debugbufferten. */
void     rig_cat_clear_debug_entries(void);
/** @brief Matar in ett rått TX/RX-paket direkt i debugbufferten (för testning/intern spårning). */
void     rig_cat_debug_feed_raw_packet(RigDebugDir dir, const unsigned char *bytes, size_t len);
/** @brief Tolkar en loggrad från Hamlibs debug-callback och samlar hex-dumpade paket. */
void     rig_cat_debug_feed_hamlib_line(const char *line);
/** @brief Formaterar en byte-sekvens till en läsbar hexdump-rad med valfri ASCII-kolumn. */
void     rig_cat_format_hexdump_line(const unsigned char *bytes, size_t len,
				     size_t width_bytes, int mid_gap, int ascii_gap,
				     char *out, size_t out_sz);

/* Katalog & hjälpverktyg (testbara utan hårdvara) */
/** @brief Hämtar en sorterad lista över alla radiomodeller som Hamlib stöder (anroparen frigör med free()). */
int  rig_cat_list_models(RigModelInfo **out_list, int *out_count);
/** @brief Slår upp visningsnamn ("Tillverkare Modell") för ett Hamlib modell-ID. */
void rig_cat_lookup_model_name(int model_id, char *out_buf, size_t out_sz);
/** @brief Kontrollerar om aktuell användare tillhör dialout/uucp-gruppen för serieportsåtkomst. */
int  rig_cat_user_in_dialout(void);
/** @brief Formaterar frekvens i Hz till MHz med 3 decimaler (MMMM.KKK). */
void rig_cat_format_freq_mmmm_kkk(double freq_hz, char *out, size_t out_sz);
/** @brief Beräknar kalibrerad S-meternivå (dB rel. S9) utifrån Hamlibs värde, frekvens och S9-referens. */
int  rig_cat_calibrate_smeter_db(int raw_db_rel_s9, double freq_hz,
				 int db_per_s, int s9_hf_dbm, int s9_vhf_dbm);
/** @brief Formaterar en S-meternivå (dB rel. S9) med angivet dB/S-steg (3 eller 6) till "S0".."S9+60". */
void rig_cat_format_smeter_text_ex(int db_rel_s9, int db_per_s, char *out, size_t out_sz);
/** @brief Formaterar en S-meternivå (dB rel. S9, 6 dB/S) till läsbar text ("S0".."S9", "S9+10".."S9+60"). */
void rig_cat_format_smeter_text(int db_rel_s9, char *out, size_t out_sz);
/** @brief Formaterar en S-meternivå som absolut effekt i dBm ("-73 dBm" eller kompakt "-73dBm"). */
void rig_cat_format_smeter_dbm(int db_rel_s9, int s9_ref_dbm, int compact, char *out, size_t out_sz);
/** @brief Formaterar realtids-/peakavläsning som "-73 dBm S9" (dBm + S-enhet); compact = utan mellanslag före dBm. */
void rig_cat_format_smeter_dbm_s(int db_rel_s9, int s9_ref_dbm, int db_per_s, int compact,
				 char *out, size_t out_sz);
/** @brief Nollställer brusgolvsfönstret (t.ex. vid QSY eller ny anslutning). */
void rig_cat_smeter_floor_reset(RigSmeterFloor *fl);
/** @brief Lägger till ett S-metervärde (dB rel. S9) i brusgolvsfönstret. */
void rig_cat_smeter_floor_add(RigSmeterFloor *fl, int cur_db, int64_t now_ms);
/** @brief Beräknar brusgolvet ur 30 s-fönstret (alltid lägsta uppmätta nivå); *valid = 0 om fönstret är tomt. */
int  rig_cat_smeter_floor_get(const RigSmeterFloor *fl, int64_t now_ms, int *valid);
/** @brief Bekvämlighet: add + get (returnerar cur_db om fönstret saknar data). */
int  rig_cat_smeter_floor_push(RigSmeterFloor *fl, int cur_db, int64_t now_ms);
/** @brief Nollställer 5-punkters medelvärdesfilter för S-meterns sifferavläsning. */
void rig_cat_smeter_avg_reset(RigSmeterAvg *avg);
/** @brief Matar in ett nytt S-metervärde (dB rel. S9) och returnerar avrundat 5-punkters glidande medelvärde. */
int  rig_cat_smeter_avg_push(RigSmeterAvg *avg, int sample_db);
/** @brief Omvandlar uteffekt i watt till dBm (avrundat heltal); returnerar 0 och sätter *ok=0 om effekten är <= 0. */
int  rig_cat_watts_to_dbm(float power_w, int *ok);
/** @brief Uppdaterar peak-hold-tillståndet för S-metern (hålltid + mjukt avklingande i dB/s). */
int  rig_cat_smeter_peak_update(int cur_db, int *peak_db,
				int64_t *hold_until_ms, int64_t *last_decay_ms,
				int64_t now_ms, int hold_ms, int decay_db_per_sec);
/** @brief Avrundar radions maxeffekt (W) till ett jämnt skalmax (10, 25, 50, 100, 200, 500, 1000 W). */
float rig_cat_snap_tx_max_watts(float max_w);
/** @brief Formaterar uteffekt (W eller %) till kompakt text ("0 W", "4.5 W", "82 W", "75%"). */
void  rig_cat_format_tx_power_text(float power_w, int is_pct, char *out, size_t out_sz);
/** @brief Uppdaterar peak-hold för TX-uteffekt (2,0 s hålltid + mjukt fall i W/s). */
float rig_cat_tx_peak_update(float cur_w, float max_w, float *peak_w,
			     int64_t *hold_until_ms, int64_t *last_decay_ms,
			     int64_t now_ms, int hold_ms);
/** @brief Nollställer 5-punkters medelvärdesfilter för TX-uteffekt. */
void  rig_cat_tx_avg_reset(RigTxPowerAvg *avg);
/** @brief Matar in ett nytt TX-effektvärde och returnerar 5-punkters glidande medelvärde. */
float rig_cat_tx_avg_push(RigTxPowerAvg *avg, float sample_w);
/** @brief Översätter Hamlibs råmode (t.ex. USB/LSB/PKTUSB) till loggbokens mode enligt vald synkpolicy. */
void rig_cat_map_hamlib_mode_to_log(const char *raw_mode, const char *current_log_mode,
				    int sync_mode_policy, char *out_mode, size_t out_sz);
/** @brief Översätter loggbokens mode (SSB/CW/FT8/R-SSB m.fl.) till Hamlib-mode utifrån frekvens. */
void rig_cat_map_log_mode_to_rig(const char *log_mode, double freq_mhz,
				 char *out_rig_mode, size_t out_sz);
/** @brief Härleder lämpligt radiomode utifrån en DX-klusterspots kommentar och valfri bandplans-fallback. */
int  rig_cat_infer_spot_rig_mode(double freq_mhz, const char *spot_comment,
				 int allow_bandplan_fallback,
				 char *out_rig_mode, size_t out_rig_sz,
				 char *out_log_mode, size_t out_log_sz);
/**
 * @brief Beräknar kanoniska låsfilsnamn för en CAT-konfiguration (serieport, rigctld/flrig eller dummy).
 * @param cfg Aktuell radiokonfiguration.
 * @param active_or_try_port Faktisk port/adress som provas (eller tom för cfg->port).
 * @param fallback_by_id Eventuell känd /dev/serial/by-id/-sökväg.
 * @param out_id_name Utbuffert för primärt låsfilsnamn.
 * @param id_sz Storlek på out_id_name.
 * @param out_dev_name Utbuffert för sekundärt enhetsnodslås (st_rdev/st_ino för existerande serieport, annars tom).
 * @param dev_sz Storlek på out_dev_name.
 */
void rig_cat_build_lock_keys(const RigConfig *cfg, const char *active_or_try_port,
			     const char *fallback_by_id,
			     char *out_id_name, size_t id_sz,
			     char *out_dev_name, size_t dev_sz);
/**
 * @brief Försöker ta ett icke-blockerande exklusivt CAT-lås i ~/.ueilogg/locks/.
 * @return 0 om låset togs (*out_fd >= 0), 1 om låst av annan instans (*out_owner_pid > 0 om känt), -1 vid filfel.
 */
int  rig_cat_try_lock_name(const char *lock_name, const char *port_label,
			   int *out_fd, long *out_owner_pid);
/** @brief Släpper ett taget CAT-lås och stänger fildeskriptorn (*fd_ptr sätts till -1). */
void rig_cat_unlock_fd(int *fd_ptr);

#ifdef __cplusplus
}
#endif

#endif /* RIG_CAT_H */
