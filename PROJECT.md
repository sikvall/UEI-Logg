# PROJECT.md – Arkitektur & Teknisk Specifikation för UEI-Logg

Detta dokument utgör den tekniska arkitektur- och planeringsreferensen för **UEI-Logg**, med detaljerad designspecifikation för kommande funktioner.

---

## 1. Projektöversikt & nuvarande arkitektur

- **Applikation**: **UEI-Logg** (v1.2.1) – textbaserat (TUI) amatörradiologgprogram i C11.
- **Kodstil**: **Linux Kernel Coding Style** (Linus Torvalds) – tabbindrag (`8` kolumner), K&R-klammerparenteser (funktioners `{` på egen rad i kolumn 0), `case`/`default` på samma indragsnivå som `switch`, enbart C-kommentarer (`/* ... */`), inga avslutande blanksteg.
- **Kärnbibliotek**: `ncursesw` (UTF-8 TUI), `sqlite3` (WAL-databas i `~/.ueilogg/`), `libcurl` (QRZ.COM, rymdväder, DXCC), `pthread`, `libm`, `libdl`.
- **Trådmodell**:
  - **Huvudtråd** (`src/main.c`, `src/tui.c`, `src/settings.c`, `src/rig_settings.c`): Äger all `ncurses`-ritning, `get_wch()` samt musstyrning (`KEY_MOUSE` + hitbox-tabell). Får **aldrig** blockeras av nätverks- eller serieports-I/O.
  - **Bakgrundstrådar**: `src/space_weather.c` (`hf.avitec.se`), `src/dxcluster.c` (DXSpider/W3LPL telnet), `src/qrz.c` & `src/callbook.c` (asynkrona signaluppslag) samt `src/rig_cat.c` (Hamlib CAT-pollning, QSY & ATU-tuning). All datautväxling sker via `pthread_mutex_t`-skyddade tillstånd.
- **Bygg-, test- & releasesystem**: `./configure` $\rightarrow$ `config.mk` $\rightarrow$ `Makefile` (`bin/ueilogg`, `bin/dxcc`, `bin/testing` med **140 tester** i 20 avsnitt i isolerad temporär `HOME`, `manual/manual.pdf`, `make release` inkl. portabelt `install.sh` och `.deb`/`.rpm`/Arch/Alpine-stöd).

---

## 2. Detaljerad design: Radiostyrning (CAT) via Hamlib

### 2.1 Mål och funktionskrav

1. **Mål 1 – Radio $\rightarrow$ Logg (Realtidsavläsning)**:
   - När operatören vrider på VFO-ratten, byter amatörband eller byter trafiksätt på radion uppdateras **Frekvens**, **Band** (och valfritt **Mode**) automatiskt i QSO-inmatningsformuläret.
   - Avläsningen får aldrig skriva över ett äldre QSO som operatören håller på att redigera (`editing_index >= 0`), och får aldrig störa manuell inmatning.
2. **Mål 2 – DX-Kluster $\rightarrow$ Radio (Direkt-QSY)**:
   - När operatören markerar ett DX i klusterpanelen (`FOCUS_CLUSTER`) och trycker **Enter** skickas ett asynkront QSY-kommando till radion så att radion direkt hoppar till spottens frekvens och band (samt valfritt rätt trafiksätt/sidband utifrån spotkommentar och bandplan).
3. **Mål 3 – Referensplattform & full generell kompatibilitet**:
   - Förinställd och optimerad för **Icom IC-7300 (första modellen)** via USB som referenshårdvara.
   - Fullständigt generell via **Hamlib (`libhamlib` 4.x)** så att hundratals modeller från Icom, Yaesu, Kenwood, Elecraft, Xiegu, FlexRadio m.fl. – samt nätverksdelning via **`rigctld`** och **`flrig`** – fungerar med samma kodbas.
4. **Mål 4 – Egen Radio/Hamlib-inställningssida med live-debugruta**:
   - En dedikerad inställningssida (`src/rig_settings.c`), nåbar via `F4` / `Enter` från vanliga `F12`-inställningarna, med samtliga seriella/protokollspecifika parametrar, dynamisk modellväljare, portskanner, `dialout`-påminnelse samt en **live-uppdaterad debugruta** som i realtid visar all bakgrundskommunikation prefixad med **`>`** (sänt till radion) och **`<`** (mottaget från radion).

---

### 2.2 Teknikval: Hamlib (`libhamlib` 4.6.5+) kontra egen CI-V-implementation

| Aspekt | Egen rå Icom CI-V-klient | Hamlib (`libhamlib` 4.x) |
|---|---|---|
| **Icom IC-7300 (USB)** | Kräver egen BCD-kodning, kollisions- och ekohantering | Färdigt, stabilt stöd (`RIG_MODEL_IC7300` = `3073`) |
| **Andra märken (Yaesu/Kenwood/Elecraft/Xiegu)** | Kräver nya drivrutiner för varje protokoll | > 400 modeller inbyggda via samma C-API |
| **Samtidig körning med WSJT-X / JTDX / fldigi** | Omöjligt (portlåsning på `/dev/ttyUSB0`) | Inbyggt stöd för `rigctld` (`2`) och `flrig` (`4`) via TCP |
| **Enhetstester utan fysisk hårdvara** | Kräver egen PTY-simulator | Inbyggd `RIG_MODEL_DUMMY` (`1`) för skarpa tester i `bin/testing` |
| **Tillgänglighet i Linux-distros** | N/A | Standardpaket (`libhamlib-dev` 4.6.5 finns redan installerat på utvecklingsmaskinen) |

**Beslut**: Vi bygger mot **`libhamlib`** (Hamlib 4.x) som valfritt/autodetekterat byggberoende i `./configure` (`HAVE_HAMLIB`).

---

### 2.3 Hårdvara & protokoll: Icom IC-7300 (första modellen) samt övriga fabrikat

#### Icom IC-7300 via USB på Linux
IC-7300 ansluts med en vanlig USB A-till-B-kabel. Radions inbyggda Silicon Labs **CP2102** USB-till-UART-brygga använder Linux-kärnans inbyggda `cp210x`-drivrutin.

| Parameter | IC-7300 värde / rekommendation |
|---|---|
| **Hamlib-modell** | `RIG_MODEL_IC7300` (`3073`, verifierad *Stable* i Hamlib 4.6.5) |
| **Enhetsfil (dynamisk)** | `/dev/ttyUSB0` (numret kan ändras om flera USB-serielladaptrar ansluts) |
| **Enhetsfil (stabil, rekommenderas)** | `/dev/serial/by-id/usb-Silicon_Labs_CP2102_USB_to_UART_Bridge_Controller_IC-7300_*` |
| **Standard CI-V-adress** | `0x94` (decimalt `148`, Hamlibs förval för modell `3073`) |
| **Baudrate** | `19200` (vid *CI-V USB Port = Link to [REMOTE]*) eller `115200` (vid *Unlink from [REMOTE]* – ger ~5 ms svarstid) |
| **Ramformat & flödesstyrning** | `8N1`, handskakning `None` |
| **DTR / RTS** | `OFF` / `OFF` (kritiskt så att radion inte nycklas för PTT/CW vid portöppning!) |

#### Behörighet för USB-/serieport på Linux (`dialout`)
På Debian/Ubuntu/Fedora/openSUSE ägs `/dev/ttyUSB*` av `root:dialout` (`crw-rw----`; på Arch Linux gruppen `uucp`). För att UEI-Logg ska kunna öppna serieporten utan `sudo` måste användaren läggas till i gruppen `dialout`. Kör `newgrp dialout` för att aktivera direkt i aktuell terminal (eller logga ut och in igen så gäller det i alla sessioner):

```bash
sudo usermod -aG dialout USERNAME
newgrp dialout
```

#### Rekommenderade menyinställningar i Icom IC-7300
Gå till `MENU` $\rightarrow$ `SET` $\rightarrow$ `Connectors` $\rightarrow$ `CI-V`:
- `CI-V Baud Rate`: `Auto` eller `19200` (om *CI-V USB Port* = `Link to [REMOTE]`). För högsta hastighet: sätt `CI-V USB Port` = `Unlink from [REMOTE]` och `CI-V USB Baud Rate` = `115200`.
- `CI-V Address`: `94h` (standard).
- `CI-V Transceive`: Kan vara `ON` eller `OFF` (`OFF` rekommenderas ofta för renast polling utan kollisioner).
- `USB Serial Function`: `CI-V`.

#### Exempel på Icom CI-V-ramar (som syns i live-debugrutan)
Varje CI-V-ram inleds med `FE FE`, följt av mottagaradress (`94` = IC-7300, `E0` = dator), avsändaradress, kommando, data och avslutas med `FD`:
- Läs frekvens: `> FE FE 94 E0 03 FD` $\rightarrow$ `< FE FE E0 94 03 00 50 19 14 00 FD` *(BCD LSB-först = `14.195000 MHz`)*
- Läs trafiksätt: `> FE FE 94 E0 04 FD` $\rightarrow$ `< FE FE E0 94 04 01 01 FD` *(`01` = USB, `01` = FIL1)*
- Sätt frekvens (`14.02510 MHz`): `> FE FE 94 E0 05 00 51 02 14 00 FD` $\rightarrow$ `< FE FE E0 94 FB FD` *(`FB` = OK, `FA` = NAK/fel)*
- Sätt trafiksätt (`CW`): `> FE FE 94 E0 06 03 01 FD` $\rightarrow$ `< FE FE E0 94 FB FD`

#### Vanliga parametrar för andra märken & protokoll (stödjs via samma Hamlib-lager)

| Fabrikat / Läge | Exempelmodeller (Hamlib 4.x ID) | Typisk hastighet | Ramformat | Handskakning | Särskilt att tänka på |
|---|---|---|---|---|---|
| **Icom** | IC-7300 (`3073`), IC-705 (`3085`), IC-7610 (`3078`), IC-9700 (`3081`) | `19200` / `115200` | `8N1` | `None` | CI-V hexadress (`0x94`, `0xA4` m.fl.); äldre externa CI-V-kablage kan kräva `DTR=ON` |
| **Yaesu** | FT-991A (`1035`), FT-DX10 (`1042`), FT-891 (`1036`), FT-857 (`1022`) | `4800`–`38400` | `8N1` el. **`8N2`** | `None` el. **`Hardware`** | Många Yaesu har `CAT RTS = Enable` som standard (kräver `Hardware`) och äldre modeller kräver `2` stoppbitar |
| **Kenwood** | TS-590SG (`2037`), TS-480 (`2028`), TS-890S (`2041`) | `9600`–`115200` | `8N1` (`8N2` vid 4800) | `None` el. `Hardware` | ASCII-protokoll (`FA;`, `MD;`) |
| **Elecraft** | K3/K3S (`2029`), K4 (`2047`), KX3 (`2045`) | `38400` | `8N1` | `None` | Kenwood-liknande ASCII-protokoll |
| **Xiegu** | G90 (`3088`), X6100 (`3087`) | `19200` | `8N1` | `None` | Icom CI-V-kompatibel |
| **Delad radio (TCP)** | `rigctld` (`2`, `RIG_MODEL_NETRIGCTL`) | N/A | N/A | N/A | Adress `127.0.0.1:4532`; möjliggör samtidig körning med WSJT-X/fldigi |
| **flrig (TCP)** | `flrig` (`4`, `RIG_MODEL_FLRIG`) | N/A | N/A | N/A | Adress `127.0.0.1:12345` |

---

### 2.4 Systemarkitektur, tillståndsmaskin & trådmodell (`src/rig_cat.h` & `src/rig_cat.c`)

#### Komponentflöde

```mermaid
flowchart LR
    subgraph Radio["Fysisk Radio / Daemon"]
        IC7300["Icom IC-7300\n(/dev/serial/by-id/... / ttyUSB0)"]
        OTHER["Yaesu / Kenwood / Elecraft\n(USB / RS-232)"]
        RIGCTLD["rigctld / flrig\n(127.0.0.1:4532)"]
    end

    subgraph BgThread["Bakgrundstråd: src/rig_cat.c"]
        HL["libhamlib\n(RIG *rig + vprintf_cb_t)"]
        POLL["Poll-loop (250 ms)\nrig_get_freq + rig_get_mode"]
        CMDQ["Kommandokö (pthread_cond_t)\nrig_set_freq + rig_set_mode"]
        DBGRING["Trådsäker Debug-ringbuffert\n(256 rader: > TX / < RX)"]
    end

    subgraph MainThread["Huvudtråd: src/main.c, tui.c, rig_settings.c"]
        SNAP["RigSnapshot\n(g_rig_mutex)"]
        FORM["QSO-formulär\n(Frekvens, Band, Mode)"]
        CLUST["DX-Kluster (Enter)\nHoppa till DX-spot"]
        DBGBOX["Live-debugruta\n(F4 i F12 -> Radio)"]
    end

    IC7300 <--> HL
    OTHER <--> HL
    RIGCTLD <--> HL
    HL <--> POLL
    CMDQ --> HL
    HL -->|"rig_set_debug_callback()"| DBGRING
    POLL --> SNAP
    SNAP -->|"poll_rig_cat_updates()"| FORM
    CLUST -->|"rig_cat_qsy_async()"| CMDQ
    DBGRING -->|"partiell omritning vid ny seq"| DBGBOX
```

#### Tillståndsmaskin i CAT-bakgrundstråden

```mermaid
stateDiagram-v2
    [*] --> RIG_CONN_DISABLED
    RIG_CONN_DISABLED --> RIG_CONN_CONNECTING: rig_cat_start(cfg)
    RIG_CONN_CONNECTING --> RIG_CONN_CONNECTED: rig_open() == RIG_OK
    RIG_CONN_CONNECTING --> RIG_CONN_ERROR: rig_open() fel (t.ex. EACCES / ENOENT)
    RIG_CONN_ERROR --> RIG_CONN_CONNECTING: Auto-reconnect efter 4 s (el. F5 i Radio-sidan)
    RIG_CONN_CONNECTED --> RIG_CONN_CONNECTED: Poll 250 ms / Omedelbar QSY via condvar
    RIG_CONN_CONNECTED --> RIG_CONN_ERROR: >= 3 på varandra följande I/O- el. timeout-fel
    RIG_CONN_CONNECTED --> RIG_CONN_DISABLED: rig_cat_stop()
    RIG_CONN_CONNECTING --> RIG_CONN_DISABLED: rig_cat_stop()
    RIG_CONN_ERROR --> RIG_CONN_DISABLED: rig_cat_stop()
```

#### Trådsynkronisering & väckning (`pthread_mutex_t` + `pthread_cond_t`)
Bakgrundstråden får aldrig sova blint i `usleep(250000)` eftersom ett utgående `QSY`-kommando eller programavslut (`rig_cat_stop()`) då skulle fördröjas:
- Bakgrundstråden väntar i `pthread_cond_timedwait(&g_rig_cond, &g_rig_mutex, &deadline)` (satt `poll_ms` framåt i tiden, t.ex. `250 ms`; vid fel/reconnect `4000 ms`).
- När huvudtråden anropar `rig_cat_qsy_async()`, `rig_cat_start()` eller `rig_cat_stop()` låses `g_rig_mutex`, tillstånd/kommando uppdateras och `pthread_cond_signal(&g_rig_cond)` väcker tråden **omedelbart** (< 1 ms).
- Alla Hamlib-anrop (`rig_open`, `rig_get_freq`, `rig_set_freq`, `rig_get_mode`, `rig_set_mode`, `rig_close`, `rig_cleanup`) utförs **uteslutande** från bakgrundstråden (utan att hålla `g_rig_mutex` under själva serieports-I/O:n!). Huvudtråden blockeras därför aldrig.

#### Verifierad Hamlib 4.6.5-initieringssekvens (`open_rig_handle()`)
Alla konfigurationsnycklar nedan är verifierade mot `rigctl -m 3073 -L` i Hamlib 4.6.5:

1. `RIG *rig = rig_init((rig_model_t)effective_model_id);`
   - Vid `conn_type == 1` (`rigctld`): `effective_model_id = RIG_MODEL_NETRIGCTL` (`2`).
   - Vid `conn_type == 2` (`flrig`): `effective_model_id = RIG_MODEL_FLRIG` (`4`).
   - Vid `conn_type == 0` (USB/Seriell): `effective_model_id = cfg->model_id` (t.ex. `3073` för IC-7300).
2. Sätt port / nätverksadress:
   - `rig_set_conf(rig, rig_token_lookup(rig, "rig_pathname"), cfg->port);`
3. Sätt timeout och antal omförsök (snabb feldetektering utan att hänga):
   - `timeout`: t.ex. `"500"` (från `cfg->timeout_ms`)
   - `retry`: `"1"`
4. Vid `conn_type == 0` (USB/Seriell direkt), applicera icke-standardval:
   - `serial_speed`: om `cfg->baud_rate > 0` (t.ex. `"19200"` eller `"115200"`).
   - `data_bits`: om `cfg->data_bits > 0` (`"7"` eller `"8"`).
   - `stop_bits`: om `cfg->stop_bits > 0` (`"1"` eller `"2"`).
   - `serial_parity`: `"None"`, `"Even"`, `"Odd"` (om inte `Modellstandard`).
   - `serial_handshake`: `"None"`, `"Hardware"`, `"XONXOFF"` (om inte `Modellstandard`).
   - `dtr_state`: `"OFF"` (default), `"ON"` eller `"Unset"`.
   - `rts_state`: `"OFF"` (default), `"ON"` eller `"Unset"` (sätts inte till `"OFF"` om `serial_handshake == Hardware`, då lämnas den till `"Unset"` så hårdvaruhandskakning fungerar!).
   - `civaddr`: om `cfg->civ_addr[0] != '\0'` (t.ex. `"0x94"` eller `"148"`).
5. Applicera eventuella extra användarpar från `cfg->extra_conf` (kommaseparerade `nyckel=värde`, precis som `rigctl -C`):
   - Splitta på `,`, sedan `=`, slå upp `rig_token_lookup(rig, key)` och anropa `rig_set_conf(rig, tok, val)`.
6. Anropa `int rc = rig_open(rig);`
   - Vid `rc == RIG_OK`: logga `* Ansluten till <mfg> <model> på <port>` i debugrutan, sätt `RIG_CONN_CONNECTED`, utför omedelbar första avläsning av frekvens + mode.
   - Vid fel: kontrollera `errno` / `rc` (`-RIG_EACCESS` / `EACCES` $\rightarrow$ ge tydligt `dialout`-tips i status & debugruta!), anropa `rig_cleanup(rig)`, sätt `RIG_CONN_ERROR`.

#### Kompletta datastrukturer & API (`src/rig_cat.h`)

```c
#ifndef RIG_CAT_H
#define RIG_CAT_H

#include "qsolog.h"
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

enum {
	RIG_CONN_TYPE_SERIAL  = 0, /* USB / RS-232 direkt mot radio */
	RIG_CONN_TYPE_RIGCTLD = 1, /* Hamlib rigctld över TCP (127.0.0.1:4532) */
	RIG_CONN_TYPE_FLRIG   = 2  /* flrig över TCP (127.0.0.1:12345) */
};

enum {
	RIG_PARITY_AUTO = 0,
	RIG_PARITY_NONE = 1,
	RIG_PARITY_EVEN = 2,
	RIG_PARITY_ODD  = 3
};

enum {
	RIG_HANDSHAKE_AUTO     = 0,
	RIG_HANDSHAKE_NONE     = 1,
	RIG_HANDSHAKE_HARDWARE = 2, /* RTS/CTS */
	RIG_HANDSHAKE_XONXOFF  = 3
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
	RIG_CONN_CONNECTING,
	RIG_CONN_CONNECTED,
	RIG_CONN_ERROR
} RigConnState;

typedef struct {
	int  enabled;          /* 0 = Av, 1 = På */
	int  conn_type;        /* RIG_CONN_TYPE_SERIAL / RIGCTLD / FLRIG */
	int  model_id;         /* Hamlib rig_model_t (default 3073 = IC-7300) */
	char port[128];        /* "/dev/serial/by-id/...", "/dev/ttyUSB0", "127.0.0.1:4532" */
	int  baud_rate;        /* 0 = Modellstandard, annars 1200..115200 */
	int  data_bits;        /* 0 = Modellstandard, 7 eller 8 */
	int  stop_bits;        /* 0 = Modellstandard, 1 eller 2 */
	int  parity;           /* RIG_PARITY_* */
	int  handshake;        /* RIG_HANDSHAKE_* */
	int  dtr_state;        /* RIG_LINE_* (default RIG_LINE_OFF) */
	int  rts_state;        /* RIG_LINE_* (default RIG_LINE_OFF) */
	char civ_addr[16];     /* Tom = modellstandard, t.ex. "0x94" */
	int  poll_ms;          /* Pollintervall i ms (default 250) */
	int  timeout_ms;       /* Kommando-timeout i ms (default 500) */
	char extra_conf[128];  /* Avancerade nyckel=värde-par (som rigctl -C) */
	int  sync_mode;        /* RIG_SYNC_MODE_* (default RIG_SYNC_MODE_SMART) */
	int  qsy_on_spot;         /* 1 = styr radion vid Enter/klick i DX-klustret (endast frekvens) */
	int  spot_auto_mode;      /* 0 = ändra ej mode (default) */
	int  qsy_on_form_edit;    /* 1 = manuell ändring av Frekv/Band/Mode i formuläret styr radion */
	int  tune_on_band_change; /* 1 = kör RIG_OP_TUNE vid CAT-bandbyte (300 ms paus + omförsök) */
} RigConfig;

typedef struct {
	RigConnState state;
	double       freq_hz;          /* Aktuell frekvens i Hz (t.ex. 14195000.0) */
	char         freq_mhz_str[32]; /* Avrundad MHz-sträng i formatet MMMM.KKK (alltid exakt 3 decimaler, t.ex. "14.195") */
	char         band[16];         /* Härlett band (t.ex. "20 m") */
	char         raw_mode[16];     /* Hamlib-mode ("USB", "LSB", "CW", "PKTUSB", ...) */
	char         log_mode[16];     /* Mappat logg-mode ("SSB", "CW", "DATA", ...) */
	int          passband_hz;      /* Filterbredd i Hz */
	int          perm_denied;      /* 1 om senaste felet var EACCES (dialout saknas) */
	uint64_t     seq;              /* Ökar vid varje faktisk ändring från radion */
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
void rig_config_init_defaults(RigConfig *cfg);
void rig_cat_init(void);
void rig_cat_start(const RigConfig *cfg);
void rig_cat_stop(void);
void rig_cat_cleanup(void);

/* Status & läsning */
int  rig_cat_has_hamlib(void);
int  rig_cat_is_connected(void);
void rig_cat_get_snapshot(RigSnapshot *out);

/* Styrning (icke-blockerande) */
int  rig_cat_qsy_async(double freq_hz, const char *preferred_rig_mode);

/* Debug-spårning för inställningssidans live-debugruta */
void     rig_cat_set_trace_enabled(int enabled);
uint64_t rig_cat_get_debug_seq(void);
int      rig_cat_get_debug_entries(RigDebugEntry *out, int max_entries);
void     rig_cat_clear_debug_entries(void);

/* Katalog & hjälpverktyg (testbara utan hårdvara) */
int  rig_cat_list_models(RigModelInfo **out_list, int *out_count);
void rig_cat_lookup_model_name(int model_id, char *out_buf, size_t out_sz);
int  rig_cat_user_in_dialout(void);
void rig_cat_format_freq_mmmm_kkk(double freq_hz, char *out, size_t out_sz);
void rig_cat_map_hamlib_mode_to_log(const char *raw_mode, const char *current_log_mode,
				    int sync_mode_policy, char *out_mode, size_t out_sz);
void rig_cat_map_log_mode_to_rig(const char *log_mode, double freq_mhz,
				 char *out_rig_mode, size_t out_sz);
void rig_cat_infer_spot_rig_mode(double freq_mhz, const char *spot_comment,
				 char *out_rig_mode, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* RIG_CAT_H */
```

---

### 2.5 Detaljerat dataflöde & gränsfall

#### Flöde 1: Radio $\rightarrow$ UEI-Logg (`poll_rig_cat_updates()` i `src/main.c`)
Anropas i början av varje varv i huvudloopen i `src/main.c` (direkt efter `poll_qrz_background_result()`):

1. Hämta `RigSnapshot snap; rig_cat_get_snapshot(&snap);`.
2. Om `snap.state != RIG_CONN_CONNECTED` eller `snap.seq == last_rig_seq`: gör ingenting.
3. **Redigeringsskydd & automatisk återställning efter redigering**:
   - Medan `editing_index >= 0` (operatören redigerar ett befintligt QSO från logglistan): uppdatera `last_rig_seq = snap.seq` men **rör inte** `current_qso.freq`, `current_qso.band` eller `current_qso.mode`.
   - Så snart redigeringen avslutas (sparas med `Enter` eller avbryts med `Esc`, så `editing_index` återgår till `-1`): nollställs `last_rig_seq` (eller tvingas en omedelbar synk) så att `current_qso.freq`, `current_qso.band` och `current_qso.mode` **omedelbart** återställs till radions aktuella live-frekvens – även om operatören inte vridit på VFO-ratten under tiden!
4. **Inmatningsskydd & TX/PTT-tålighet**:
   - Om fokus står i `FLD_FREQ` och användaren håller på att skriva in siffror (`!field_fresh`), vänta (rör inte `last_rig_seq`) tills användaren lämnar fältet.
   - Under pågående sändning (PTT/CW aktivt) svarar vissa radiomodeller inte på CAT-pollar. Bakgrundstråden tolererar därför **3–5 misslyckade pollar i rad** innan anslutningen betraktas som bruten och återansluts – och befintlig frekvens i formuläret nollställs aldrig vid en tillfällig timeout.
5. **Frekvensavrundning & strikt `MMMM.KKK`-format**:
   - All frekvensinformation från radion (Hz) **måste avrundas till närmaste kHz** och formateras strikt som **`MMMM.KKK`** (upp till 4 heltalssiffror MHz + punkt `.` + **alltid exakt 3 decimaler** kHz, t.ex. `7.074`, `14.195`, `1296.200`) via en dedikerad hjälpfunktion `rig_cat_format_freq_mmmm_kkk()`:
     ```c
     void rig_cat_format_freq_mmmm_kkk(double freq_hz, char *out, size_t out_sz)
     {
     	if (!out || out_sz == 0) return;
     	if (freq_hz <= 0.0) {
     		out[0] = '\0';
     		return;
     	}
     	long long khz = llround(freq_hz / 1000.0);
     	snprintf(out, out_sz, "%lld.%03lld", khz / 1000, khz % 1000);
     }
     ```
   - Heltalsformateringen (`%lld.%03lld`) garanterar både korrekt avrundning (`14195400 Hz` $\rightarrow$ `"14.195"`, `14195600 Hz` $\rightarrow$ `"14.196"`) och att decimaltecknet alltid är punkt `.` (oberoende av svensk `LC_NUMERIC`), med **alltid exakt 3 decimaler** så att formuläret, loggtabellens fixerade decimalpunkt (`format_freq_display`) och ADIF-export aldrig får varierande antal decimaler.
   - `current_qso.freq` och `current_qso.band` uppdateras bara när avrundat kHz-värde (eller `raw_mode`) faktiskt ändrats – inga onödiga omritningar vid små Hz-rörelser.
   - Vid QSY från DX-klustret skickas däremot spottens **exakta** frekvens i Hz (`chosen->freq_khz * 1000.0`, t.ex. `14025100 Hz`) till radion så radion hamnar mitt på signalen, medan `current_qso.freq` i formuläret formateras enligt `MMMM.KKK` (`14.025`).
6. **Uppdatering av QSO-formulär**:
   - Kopiera `snap.freq_mhz_str` (`MMMM.KKK`) till `current_qso.freq` och `snap.band` till `current_qso.band`.
   - Om `station.rig.sync_mode != RIG_SYNC_MODE_OFF`: anropa `rig_cat_map_hamlib_mode_to_log(snap.raw_mode, current_qso.mode, station.rig.sync_mode, current_qso.mode, sizeof(current_qso.mode))`.
   - Uppdatera `station.last_freq`, `station.last_band`, `station.last_mode` i minnet (sparas till `station.conf` vid loggning/avslut, inte på varje VFO-klick, för att undvika onödiga diskskrivningar).
   - Om DX-klustret är aktivt med bandfilter (`station.show_cluster && station.cluster_band_filter`): klusterlistan filtreras automatiskt på det nya `current_qso.band` vid nästa `draw_main_screen()`!

#### Mode-mappningstabell (`rig_cat_map_hamlib_mode_to_log()`)

| Hamlib `raw_mode` | `RIG_SYNC_MODE_DIRECT` | `RIG_SYNC_MODE_SMART` (Standard) |
|---|---|---|
| `USB`, `LSB` | `SSB` | `SSB` |
| `CW`, `CWR` | `CW` | `CW` |
| `PKTUSB`, `PKTLSB`, `DIGU`, `DIGL` | `DATA` | Behåller `FT8`/`FT4`/`JS8`/`PSK31`/`JT65`/`MFSK`/`OLIVIA` om redan satt, annars `DATA` |
| `RTTY`, `RTTYR` | `RTTY` | `RTTY` |
| `FM`, `PKTFM`, `WFM` | `FM` | `FM` |
| `AM`, `SAM` | `AM` | `AM` |

#### Robust tolkning av fritext-`MODE` $\rightarrow$ Radio (`rig_cat_map_log_mode_to_rig()`)
Eftersom `Mode`-fältet i UEI-Logg är ett fritextfält måste konverteringen från loggens `Mode` till ett Hamlib-trafiksätt vara helt robust:
- **Explicita radiomodes (överrider alltid oavsett frekvens!)**:
  - `LSB` $\rightarrow$ alltid **`LSB`** (även över 9 MHz)
  - `USB` $\rightarrow$ alltid **`USB`** (även under 9 MHz)
  - `CW`, `CWR` $\rightarrow$ alltid **`CW`**
  - `FM`, `NFM`, `WFM` $\rightarrow$ alltid **`FM`**
  - `AM` $\rightarrow$ alltid **`AM`**
  - `RTTY` $\rightarrow$ alltid **`RTTY`**
  - Ljudkorts-/datamodes (`FT8`, `FT4`, `PSK`, `PSK31`, `JS8`, `JT65`, `JT9`, `MFSK`, `OLIVIA`, `HELL`, `SSTV`, `VARAC`, `DATA`, `DIGI`, `PKTUSB`) $\rightarrow$ **`PKTUSB`** *(om radion returnerar `-RIG_EINVAL`/`-RIG_ENIMPL` för `PKTUSB` på en äldre modell faller vi automatiskt tillbaka till `USB`)*.
- **`R-SSB` (Omvänd SSB)**:
  - Inverterar alltid det normala sidbandet utifrån frekvensen:
    - **`freq_mhz < 9.0` MHz** $\rightarrow$ **`USB`** *(på 60 m `5.25–5.45 MHz` där normalt sidband är `USB` $\rightarrow$ **`LSB`**)*.
    - **`freq_mhz >= 9.0` MHz** $\rightarrow$ **`LSB`**.
- **`SSB` samt okänd/oigenkänd fritext (säker amatörradiokutym kring 9 MHz)**:
  - Om `Mode` är `"SSB"`, tomt eller innehåller okänd fritext som radion inte kan antas förstå används SSB-kutym utifrån frekvens:
    - **`freq_mhz < 9.0` MHz** (160 m, 80 m, 40 m) $\rightarrow$ **`LSB`** *(undantag: 60 m `5.25–5.45 MHz`, där `USB` alltid är default om inte användaren explicit satt `LSB` eller `R-SSB`)*.
    - **`freq_mhz >= 9.0` MHz** (30 m, 20 m, 17 m, 15 m, 12 m, 10 m, 6 m, 2 m, ...) $\rightarrow$ **`USB`**.

#### Flöde 2: DX-Kluster $\rightarrow$ Radio (`Enter` i `FOCUS_CLUSTER` i `src/main.c`)
När användaren trycker `Enter` på vald spot `chosen`:
1. Befintlig logik fyller i `current_qso.call`, `current_qso.freq` (avrundad till `MMMM.KKK`), `current_qso.band`, DXCC, QRB/QUJ och flyttar fokus till `FLD_RSTS`.
2. Om `station.rig.enabled && station.rig.qsy_on_spot && rig_cat_is_connected()`:
   - `double target_hz = chosen->freq_khz * 1000.0;`
   - Om `station.rig.spot_auto_mode`: härled `rig_mode` via `rig_cat_infer_spot_rig_mode(chosen->freq_khz / 1000.0, chosen->comment, rig_mode, sizeof(rig_mode))`.
   - Anropa `rig_cat_qsy_async(target_hz, station.rig.spot_auto_mode ? rig_mode : NULL)`.
   - Uppdatera statusraden: `"Valde SM5ABC (14025.1 kHz) – QSY skickat till radio (CW)."`
3. **Bakgrundstrådens QSY-exekvering**:
   - Utför `rig_set_freq(rig, RIG_VFO_CURR, target_hz)`. (På IC-7300 byter detta automatiskt band, filterbank och VFO-frekvens.)
   - Om `rig_mode` angivits: omvandla med `rig_parse_mode(rig_mode)` och anropa `rig_set_mode(rig, RIG_VFO_CURR, rmode, RIG_PASSBAND_NOCHANGE)` så operatörens filterbredd för respektive mode bevaras!
   - Sätt en `300 ms` debounce-spärr innan nästa ordinarie poll accepteras, och uppdatera `RigSnapshot` direkt med det nya värdet så UI aldrig studsar tillbaka till gamla frekvensen.

#### Bandplansregler vid DX-spot (`rig_cat_infer_spot_rig_mode()`, IARU Region 1)
1. **Steg 1 – Spotkommentar (har företräde)**: Skiftlägesokänslig ordmatchning i `chosen->comment`:
   - `CW` $\rightarrow$ `"CW"`
   - `FT8`, `FT4`, `JS8`, `PSK`, `DIGI` $\rightarrow$ `"PKTUSB"`
   - `RTTY` $\rightarrow$ `"RTTY"`
   - `USB` $\rightarrow$ `"USB"`, `LSB` $\rightarrow$ `"LSB"`, `FM` $\rightarrow$ `"FM"`, `AM` $\rightarrow$ `"AM"`
   - `R-SSB` $\rightarrow$ omvänd SSB (`"USB"` om `< 9.0 MHz` utom 60 m `5.25–5.45 MHz` $\rightarrow$ `"LSB"`, annars `"LSB"`).
   - `SSB` $\rightarrow$ `"LSB"` om `< 9.0 MHz` (utom 60 m `5.25–5.45 MHz` som alltid är `"USB"`!), annars `"USB"`.
2. **Steg 2 – Frekvenssegment (fallback om kommentaren saknar mode)**:
   - **160 m**: `1.810–1.838` `CW`, `1.838–1.843` `PKTUSB`, övrigt `LSB`.
   - **80 m**: `3.500–3.570` `CW`, `3.570–3.600` `PKTUSB`, övrigt `LSB`.
   - **60 m**: `5.3515–5.354` `CW`, `5.357` `PKTUSB`, övrigt **`USB`** (default på 60 m!).
   - **40 m**: `7.000–7.040` `CW`, `7.040–7.080` `PKTUSB`, övrigt `LSB`.
   - **30 m**: `10.100–10.130` `CW`, övrigt `PKTUSB` (ingen foni på 30 m).
   - **20 m**: `14.000–14.070` `CW`, `14.070–14.100` `PKTUSB`, övrigt `USB`.
   - **17 m**: `18.068–18.095` `CW`, `18.095–18.110` `PKTUSB`, övrigt `USB`.
   - **15 m**: `21.000–21.070` `CW`, `21.070–21.149` `PKTUSB`, övrigt `USB`.
   - **12 m**: `24.890–24.915` `CW`, `24.915–24.929` `PKTUSB`, övrigt `USB`.
   - **10 m**: `28.000–28.070` `CW`, `28.070–28.190` `PKTUSB`, `29.510–29.700` `FM`, övrigt `USB`.
   - **6 m / 2 m / 70 cm**: CW-del nederst (`50.000–50.100`, `144.000–144.150`), SSB (`USB`) i svagsignaldelen, `FM` i övre banddelen (`>= 145.000` / `>= 433.000`).

#### Flöde 3: Spotta till DX-klustret (`Ctrl+S`) med exakt radiofrekvens
- När användaren trycker **`Ctrl+S`** för att spotta aktuell station till DX-klustret:
  - Om CAT är ansluten (`rig_cat_is_connected()`) och radions avrundade `MMMM.KKK` matchar `current_qso.freq`, skickas radions **exakta frekvens med 0,1 kHz upplösning** (t.ex. `14025.1 kHz` i stället för avrundade `14025.0 kHz`) till klustret – samtidigt som formuläret och loggen behåller formatet `MMMM.KKK`.
  - Om användaren manuellt skrivit in en annan frekvens i formuläret skickas givetvis formulärets frekvens.

#### Flöde 4: Snabbstegning (`Ctrl+Piltangenter`) & manuell/automatisk ATU-tuning (`Ctrl+T` / `RIG_OP_TUNE`)
- **`Ctrl+Höger` / `Ctrl+Vänster`** (`KEY_CTRL_RIGHT` / `KEY_CTRL_LEFT`): Stegar frekvensen `+1 kHz` / `-1 kHz` i inmatningsrutan (`FOCUS_INPUT`), uppdaterar frekvens (`MMMM.KKK`) och band samt skickar asynkron frekvens-QSY via `rig_cat_qsy_async()` när CAT är anslutet (och inget gammalt QSO redigeras).
- **`Ctrl+Upp` / `Ctrl+Ned`** (`KEY_CTRL_UP` / `KEY_CTRL_DOWN`): Stegar frekvensen `+5 kHz` / `-5 kHz` på samma sätt.
- **`Ctrl+T`**: Skickar asynkront `RIG_OP_TUNE` via `rig_cat_tune_async()`. Vid automatisk **ATU vid bandbyte** (`tune_on_band_change`) väntar bakgrundstråden `300 ms` på bandreläer/bandstack, gör upp till 3 försök (`250 ms` mellanrum) vid busy/NG och pausar pollingen i `2000 ms`.

---

### 2.6 Live-debugruta & Hamlib-tracefångst (`>` / `<`)

#### Varför `rig_set_debug_callback()` är obligatoriskt i en TUI
Utan en egen debug-callback skriver Hamlib fel och varningar direkt till `stderr`, vilket ritar sönder `ncurses`-fönstret mitt under ett QSO.
Därför registreras vår callback **en gång vid `rig_cat_init()`**:

```c
static int rig_hamlib_debug_cb(enum rig_debug_level_e debug_level,
			       rig_ptr_t user_data,
			       const char *fmt, va_list ap);
```
- **Under normal loggning**: `rig_set_debug(RIG_DEBUG_ERR)` – nästan noll overhead, eventuella fel fångas tyst i ringbufferten i stället för `stderr`.
- **När Radio-inställningssidan är öppen**: `rig_cat_set_trace_enabled(1)` höjer nivån till `rig_set_debug(RIG_DEBUG_TRACE)` så att varje rått sänd- och mottagningsblock från Hamlibs `write_block()` / `read_block()` strömmar in i realtid. När sidan stängs återställs nivån till `RIG_DEBUG_ERR`.

#### Tolkning & formatering med `>` (sänt) och `<` (mottaget)
Hamlibs `iofunc.c` emitterar rader med `TX <N> bytes` (vid sändning) och `RX <N> bytes` (vid mottagning), följt av hex- och ASCII-dumprader (`0000    fe fe 94 e0 03 fd    ......`).
Vår callback-parser i `src/rig_cat.c` sätter ihop ett helt telegram på **en ren rad** i `g_rig_debug_ring[256]`:
- **Binära protokoll (t.ex. Icom CI-V / IC-7300)** – om bytes innehåller icke-skrivbara tecken (`< 0x20` eller `>= 0x7F`):
  - Formateras som rena versala hex-par separerade med mellanslag, prefixade med `>` (TX) eller `<` (RX):
  ```text
  14:22:01.120 > FE FE 94 E0 03 FD
  14:22:01.128 < FE FE E0 94 03 00 50 19 14 00 FD
  14:22:01.130 > FE FE 94 E0 04 FD
  14:22:01.137 < FE FE E0 94 04 01 01 FD
  14:22:03.410 > FE FE 94 E0 05 00 51 02 14 00 FD
  14:22:03.418 < FE FE E0 94 FB FD
  ```
- **ASCII-protokoll (Yaesu, Kenwood, Elecraft, `rigctld`)** – om samtliga bytes är skrivbar ASCII + `\r`/`\n`:
  - Formateras direkt som läsbar text (med trimmade `\r`/`\n`), prefixade med `>` eller `<`:
  ```text
  14:22:01.120 > FA;
  14:22:01.129 < FA014195000;
  14:22:01.130 > MD0;
  14:22:01.138 < MD02;
  ```
- **Status- och felhändelser**:
  - `*` (neutral): `14:22:00.010 * Öppnade Icom IC-7300 på /dev/ttyUSB0 (19200 baud)`
  - `!` (varning/röd): `14:22:05.520 ! Timeout (500 ms) – inget svar från radion`
  - `!` (behörighet): `14:22:00.012 ! Åtkomst nekad (/dev/ttyUSB0). Kör: sudo usermod -aG dialout anders && newgrp dialout`

#### Flimmerfri realtidsuppdatering på inställningssidan
- `run_rig_settings_editor()` använder `get_wch()` med `100 ms` timeout.
- Vid `ch == ERR`: om debugrutan inte är pausad (`!debug_paused`) och `rig_cat_get_debug_seq() != last_debug_seq`:
  - Ritas **endast debugrutans inre rader** om partiellt + `move(cur_y, cur_x)` + `refresh()` (ingen `erase()`!).
  - Markören i det inställningsfält användaren just redigerar ligger helt stilla och utan flimmer medan `>` / `<`-trafiken rullar live i bakgrunden.

---

### 2.7 Egen inställningssida för Radio / Hamlib (`src/rig_settings.h` & `src/rig_settings.c`)

#### Åtkomst från vanliga `F12`-inställningar
- I `F12` läggs **en enda rad** till (t.ex. efter `Rymdväderruta` eller före `Databas`):
  - `Radiostyrning (F4): [ På: Icom IC-7300 (/dev/ttyUSB0, 19200) – F4/Enter ]`
- Tangenten **`F4`** (ledig i `F12`) läggs även till i nedersta funktionsraden: `F2 Spara | F4 Radio | F5 Import | F6 Export | F9 Hjälp | Esc Stäng`.

#### Layoutskiss för Radio- & Hamlib-inställningssidan (`COLS >= 100` delad 2-kolumnsvy; smalare terminal staplar debugrutan under fälten)

```text
┌─────────────────── Radio / CAT-inställningar (Hamlib 4.6.5) ───────────────────┐
│  Radiostyrning : [ På ]                      ┌─ Radiotrafik (> Sänd / < Mot) ─┐│
│  Anslutning    : [ USB / Seriell (Direkt) ]  │14:22:01.120 > FE FE 94 E0 03 FD││
│  Radiomodell   : [ 3073: Icom IC-7300  F3 ]  │14:22:01.128 < FE FE E0 94 03 00││
│  Port / Adress : [/dev/ttyUSB0         F3 ]  │               50 19 14 00 FD   ││
│  Baudrate      : [ 19200                  ]  │14:22:01.130 > FE FE 94 E0 04 FD││
│  Ramformat     : [ Modellstandard (8N1)   ]  │14:22:01.137 < FE FE E0 94 04 01││
│  Handskakning  : [ Ingen (None)           ]  │               01 FD            ││
│  DTR / RTS     : [ OFF ]  /  [ OFF ]         │14:22:01.380 > FE FE 94 E0 03 FD││
│  CI-V-adress   : [ 0x94 (Standard)        ]  │14:22:01.388 < FE FE E0 94 03 00││
│  Poll / Timeout: [ 250 ms ] / [ 500 ms ]     │               50 19 14 00 FD   ││
│  Extra conf    : [                        ]  │                                ││
│  Synka Mode    : [ Smart (FT8-skydd)      ]  │ Status: Ansluten (IC-7300)     ││
│  QSY vid spot  : [ På (Frekv + Mode)      ]  │ Avläst: 14.195 MHz  20 m  USB  ││
│  QSY från form.: [ Av                     ]  └────────────────────────────────┘│
│                                                                                │
│  Tips (Linux USB): sudo usermod -aG dialout USERNAME && newgrp dialout         │
└────────────────────────────────────────────────────────────────────────────────┘
 F2/F12 Spara  F3 Välj modell/port  F5 Testa/Verkställ  F6 Pausa logg  F7 Rensa  Esc
```

#### Automatisk `dialout`-kontroll & synlig påminnelse
- Påminnelseraden `Tips (Linux USB): sudo usermod -aG dialout USERNAME && newgrp dialout` visas **alltid** i rutan så att användaren inte glömmer kommandot.
- Vid öppning av sidan kör `rig_cat_user_in_dialout()` en kontroll via `getgrnam("dialout")` + `getgroups()` (och `getegid()`):
  - Om användaren **saknas** i `dialout` (och anslutningstypen är USB/Seriell) lyser påminnelseraden upp i varningsfärg (`CP_STATUS_WARN`) med inloggat användarnamn ifyllt (t.ex. `VARNING: Du saknas i gruppen 'dialout'! Kör: sudo usermod -aG dialout anders && newgrp dialout`).
  - Om användaren redan tillhör `dialout` visas den diskret i vanlig etikett-/ramfärg som påminnelse.

#### Sökbar modellväljare (`F3` / `Enter` på Radiomodell) & Portskanner (`F3` på Port)
- **Modellväljare**:
  - Anropar `rig_load_all_backends()` + `rig_list_foreach()` en gång och cachar listan i minnet (sorterad med populära favoriter som `Icom IC-7300`, `rigctld`, `flrig` högst upp eller alfabetiskt per tillverkare).
  - Användaren kan skriva direkt för att filtrera i realtid (t.ex. `"7300"`, `"FT-991"`, `"TS-590"`, `"K3"`, `"G90"`, `"Dummy"`).
- **Portskanner**:
  - Skannar i ordning:
    1. `/dev/serial/by-id/*` (stabil sökväg som visar fabrikat/modell i namnet, t.ex. `usb-Silicon_Labs_CP2102_..._IC-7300_...`)
    2. `/dev/ttyUSB*`
    3. `/dev/ttyACM*`
    4. `127.0.0.1:4532` (vid `rigctld`) / `127.0.0.1:12345` (vid `flrig`).
- **Kortkommandon inne på Radio-inställningssidan**:
  - **`F5`**: Verkställer aktuella (ännu ej sparade) fältvärden direkt mot bakgrundstråden (`rig_cat_start(&edit.rig)`), så att användaren omedelbart ser `>`/`<`-trafiken rulla igång i debugrutan och kan finjustera baudrate/stoppbitar/CI-V live!
  - **`F6`**: Pausar / återupptar rullningen i debugrutan (`[PAUSAD]` visas i rutans titel).
  - **`F7`**: Rensar debugrutan.
  - **`F2` / `F12`**: Sparar och återgår till `F12`.
  - **`Esc`**: Avbryter ändringar och återställer bakgrundstråden till tidigare sparade `RigConfig`.

#### Nycklar i `~/.ueilogg/station.conf`
```ini
RIG_ENABLED=0
RIG_CONN_TYPE=0
RIG_MODEL=3073
RIG_PORT=/dev/ttyUSB0
RIG_BAUD=0
RIG_DATA_BITS=0
RIG_STOP_BITS=0
RIG_PARITY=0
RIG_HANDSHAKE=0
RIG_DTR=0
RIG_RTS=0
RIG_CIV_ADDR=
RIG_POLL_MS=250
RIG_TIMEOUT_MS=500
RIG_EXTRA_CONF=
RIG_SYNC_MODE=1
RIG_QSY_ON_SPOT=1
RIG_SPOT_AUTO_MODE=1
RIG_QSY_ON_FORM_EDIT=0
```

---

### 2.8 Exakt fil-för-fil-påverkan i kodbasen

| Fil | Typ | Vad som läggs till / ändras |
|---|---|---|
| `src/rig_cat.h` | **Ny** | Publika typer (`RigConfig`, `RigSnapshot`, `RigDebugEntry`, `RigModelInfo`) och C-API |
| `src/rig_cat.c` | **Ny** | Bakgrundstråd (`pthread`), Hamlib-integration (`#ifdef HAVE_HAMLIB` + stubbar utan Hamlib), `vprintf_cb_t` TX/RX-parser med `>`/`<`, ringbuffert, mode- & bandplanslogik, `dialout`-kontroll |
| `src/rig_settings.h` | **Ny** | Deklaration av `run_rig_settings_editor(StationSettings *edit, char *status_msg, size_t status_sz)` |
| `src/rig_settings.c` | **Ny** | Dedikerad fullskärms-TUI för Radio/Hamlib, sökbar modellväljare, portskanner, live-debugruta (`>`/`<`), `F5`/`F6`/`F7` samt `dialout`-påminnelse |
| `src/qsolog.h` | Ändras | Lägger till `RigConfig rig;` i `StationSettings`, ökar `STATION_FIELD_COUNT` (`22` $\rightarrow$ `23`) |
| `src/settings.c` | Ändras | Läser/sparar `RIG_*`-nycklar i `station.conf`; visar raden `Radiostyrning (F4)` i `F12`; startar om `rig_cat` vid sparning |
| `src/main.c` | Ändras | `rig_cat_init()` + `rig_cat_start()` vid uppstart; `poll_rig_cat_updates()` i huvudloopen; `rig_cat_qsy_async()` vid `Enter` i `FOCUS_CLUSTER`; `rig_cat_cleanup()` vid avslut |
| `src/tui.c` | Ändras | Lägger till `"F4", "Radio"` i `draw_bottom_fkey_bar(1, ...)`; visar diskret `[CAT ●]`/`[CAT ○]`-indikator i inmatningsrutans titelrad när `st->rig.enabled == 1` |
| `src/help.c` | Ändras | Ny hjälpflik / avsnitt för Radiostyrning (CAT / Hamlib) inkl. `sudo usermod -aG dialout USERNAME` & `newgrp dialout` |
| `configure` & `Makefile` | Ändras | `--enable-hamlib` / `--disable-hamlib` (`auto`), `pkg-config hamlib`, `-DHAVE_HAMLIB=1`, `-lhamlib`, samt lägger till `src/rig_cat.c` och `src/rig_settings.c` i `SRCS` & `TEST_DEPS` |
| `install_dependencies.sh` | Ändras | Lägger till `libhamlib-dev` / `hamlib-devel` / `hamlib` per distribution |
| `packaging/deb/control.in` & `packaging/install.sh` | Ändras | Lägger till `libhamlib4t64 \| libhamlib4` samt runtime-kontroll i `install.sh` |
| `tests/test_main.c` | Ändras | Ny testsektion `[19]` för CAT, mode/bandplan, `>`/`<`-debugparser, `station.conf` och skarp `RIG_MODEL_DUMMY`-test |
| `README.md`, `man/ueilogg.1`, `manual/manual.tex` | Ändras | Dokumentation för CAT/Hamlib, IC-7300 USB-inställningar, `rigctld` samt `sudo usermod -aG dialout USERNAME` och `newgrp dialout` |

---

### 2.9 Byggsystem, installationsprerekvisiter & paketering

1. **Installationsprerekvisiter (`install_dependencies.sh`)**:
   - Uppdatera samtliga distributionsblock med Hamlib-utvecklingspaket (och valfritt `libhamlib-utils` / `hamlib` för `rigctld`):
     - **Debian / Ubuntu / Linux Mint / Raspberry Pi OS**: `libhamlib-dev` (samt rekommendation om `libhamlib-utils` för `rigctld`).
     - **Fedora / RHEL / Rocky / Alma / CentOS**: `hamlib-devel`.
     - **openSUSE / SLES**: `hamlib-devel`.
     - **Arch Linux / Manjaro / EndeavourOS**: `hamlib`.
     - **Alpine Linux**: `hamlib-dev`.
     - **Void Linux**: `hamlib-devel`.
   - Uppdatera slutverifieringen i `install_dependencies.sh` så den även kontrollerar `pkg-config --exists hamlib` och `<hamlib/rig.h>`, samt skriver ut en tydlig påminnelse om serieportsbehörighet (`sudo usermod -aG dialout USERNAME` och `newgrp dialout`, resp. `uucp` på Arch) efter färdig installation!
2. **`./configure`, `Makefile` & `dlopen`-laddning vid start**:
   - Nya flaggor i `./configure`: `--enable-hamlib` (kräv `<hamlib/rig.h>`), `--disable-hamlib` (bygg utan Hamlib-headers), standard `auto` (aktivera om `pkg-config --exists hamlib` och `<hamlib/rig.h>` finns).
   - Skriver `-DHAVE_HAMLIB=1` (och `pkg-config --cflags hamlib`) i `config.mk`.
   - **Laddning via `dlopen()` + `dlsym()` (med `-ldl`, som redan finns i `LDFLAGS`)**:
     - `bin/ueilogg` hårdlänkar **inte** med `-lhamlib` i ELF-huvudet. I stället provar `rig_cat_init()` vid programstart `dlopen("libhamlib.so.4", RTLD_LAZY)` (med fallback `"libhamlib.so"`) och laddar de ~16 Hamlib-funktionerna via `dlsym()`.
     - **Resultat**: Programmet **startar alltid felfritt** även på en maskin där `libhamlib` inte är installerat (t.ex. via portabel tarball/`install.sh`)!
     - Om `libhamlib` saknas vid start returnerar `rig_cat_has_hamlib()` `0`, CAT hålls automatiskt avstängt, och i `F12` visas raden `Radiostyrning (F4)` utgråad med förklaringen **`"Hamlib saknas"`** (samma sak om användaren försöker öppna Radio-sidan).
     - `bin/dxcc` (`TOOL_LDFLAGS`) berörs inte alls av Hamlib.
3. **Paketering & `packaging/install.sh`**:
   - `packaging/deb/control.in`: lägg till **`libhamlib4t64 | libhamlib4`** under **`Depends`** så `.deb`-användare får fullt CAT-stöd direkt efter installation, samt uppdatera paketbeskrivningen.
   - `packaging/install.sh`: kontrollera om `libhamlib.so.4` finns på systemet och skriv ut en hjälpsam notis (ej hårt fel) + påminnelse om `dialout`-gruppen om det saknas.

---

### 2.10 Dokumentation, manual, mansida & onlinehjälp (`F9`)

För att användaren ska kunna komma igång med radiostyrningen utan att behöva gissa eller leta i externa manualer uppdateras samtliga dokumentationsytor som en obligatorisk del av leveransen:

- **`README.md`**:
  - Uppdatera **Funktioner** med radiostyrning (CAT via Hamlib, realtidssynk Radio $\rightarrow$ Logg, direkt-QSY från DX-klustret samt live-debugruta).
  - Uppdatera **Systemkrav och förutsättningar** och samtliga manuella installationskommandon per distribution (`apt`, `dnf`, `pacman`, `zypper`) med `libhamlib-dev` / `hamlib-devel` / `hamlib`.
  - Lägg till ett eget avsnitt **Radiostyrning (CAT / Hamlib)** med snabbguide för IC-7300 via USB, `rigctld` för delning med WSJT-X samt kommandona `sudo usermod -aG dialout USERNAME` och `newgrp dialout`.
  - Uppdatera **Kortkommandon** (`F4` i `F12` för Radio-inställningar, `F3`/`F5`/`F6`/`F7` på Radio-sidan) och **Filer och konfiguration** (`RIG_*`-nycklar i `station.conf`).
- **Användarmanual (`manual/manual.tex` + omkompilerad `manual/manual.pdf`)**:
  - Uppdatera installations- och prerekvisitkapitlet med `libhamlib-dev` per distribution samt `dialout`/`newgrp dialout`.
  - Lägg till ett nytt kapitel **Radiostyrning (CAT via Hamlib)** som täcker:
    - Princip för Radio $\rightarrow$ Logg (inkl. redigeringsskydd och smart `FT8`/`USB-D`-bevarande) och DX-kluster $\rightarrow$ Radio (inkl. IARU Region 1 bandplan och 60m `USB`).
    - Steg-för-steg-guide för **Icom IC-7300 (USB)** (menyval i radion, `/dev/serial/by-id/...`, baudrate `19200`/`115200`, CI-V `0x94`, DTR/RTS `OFF`).
    - Guide för andra fabrikat (Yaesu `8N2`/`RTS/CTS`, Kenwood, Elecraft, Xiegu) samt delad radio via **`rigctld`** / **`flrig`**.
    - Hur man läser och felsöker med **live-debugrutan** (`>` sänt / `<` mottaget, exempel på CI-V hex och ASCII CAT, `F5` live-test, `F6` pausa, `F7` rensa).
  - Kompilera om `manual/manual.pdf` via `make manual` och kontrollera att den kommer med i `make release`.
- **Unix-mansida (`man/ueilogg.1`)**:
  - Uppdatera funktionsbeskrivning, kortkommandon (`F4` i `F12`), konfigurationsparametrar (`RIG_*` i `~/.ueilogg/station.conf`), krav på `dialout`-gruppen (`sudo usermod -aG dialout USERNAME` + `newgrp dialout`) och uppdaterad version/datum i `.TH`-huvudet.
- **Inbyggd onlinehjälp (`F9` i `src/help.c`)**:
  - Lägg till en ny dedikerad flik **Radiostyrning (CAT / Hamlib)** direkt i `F9`-hjälpdialogen med:
    - Översikt över Radio $\rightarrow$ Logg och DX-kluster $\rightarrow$ Radio (QSY).
    - Hur man öppnar Radio-inställningssidan (`F12` $\rightarrow$ `F4`) och använder `F3` (välj modell/port), `F5` (testa/verkställ live), `F6` (pausa debugruta) och `F7` (rensa).
    - Förklaring av live-debugrutans prefix (`>` = sänt till radion, `<` = mottaget från radion, `*` = status, `!` = fel).
    - Snabbchecklista för Linux USB-behörighet: `sudo usermod -aG dialout USERNAME` och `newgrp dialout` (samt `rigctld` för delad användning med WSJT-X).
- **`CHANGELOG.md`**:
  - Dokumentera ny minor-version (t.ex. `1.2.0`) med samtliga tillägg för Hamlib/CAT, dedikerad Radio-inställningssida, live-debugruta och uppdaterad dokumentation.

---

### 2.11 Teststrategi (`tests/test_main.c`) & verifiering mot fysisk IC-7300

#### Automatiserade tester i `bin/testing` (Sektion `[19]`)
1. `rig_config_init_defaults()` sätter säkra förval (`model_id = 3073`, `dtr_state = RIG_LINE_OFF`, `rts_state = RIG_LINE_OFF`, `poll_ms = 250`, `qsy_on_spot = 1`).
2. `rig_cat_format_freq_mmmm_kkk()` avrundar och formaterar alltid till exakt `MMMM.KKK` med punkt `.` (`7074000.0` $\rightarrow$ `"7.074"`, `14195400.0` $\rightarrow$ `"14.195"`, `14195600.0` $\rightarrow$ `"14.196"`, `1296200000.0` $\rightarrow$ `"1296.200"`).
3. `save_station_settings()` / `load_station_settings()` bevarar samtliga 19 `RIG_*`-nycklar exakt.
4. `rig_cat_map_hamlib_mode_to_log()`:
   - `USB` / `LSB` $\rightarrow$ `SSB`, `CW` / `CWR` $\rightarrow$ `CW`, `RTTY` $\rightarrow$ `RTTY`.
   - `PKTUSB` med nuvarande `FT8` bevarar `FT8` i `SMART`-läge men byter till `DATA` i `DIRECT`-läge.
5. `rig_cat_map_log_mode_to_rig()` (fritext-`MODE` $\rightarrow$ radio):
   - Explicita overrides oavsett frekvens: `"LSB"` på `14.195` MHz $\rightarrow$ `"LSB"`, `"USB"` på `3.750` MHz $\rightarrow$ `"USB"`, `"CW"` $\rightarrow$ `"CW"`, `"FT8"` $\rightarrow$ `"PKTUSB"`, `"RTTY"` $\rightarrow$ `"RTTY"`, `"FM"` $\rightarrow$ `"FM"`, `"AM"` $\rightarrow$ `"AM"`.
   - `"R-SSB"` (omvänd SSB): `3.750` / `7.120` MHz (`< 9 MHz`) $\rightarrow$ `"USB"`, `5.357` MHz (60 m) $\rightarrow$ `"LSB"`, `14.195` MHz (`>= 9 MHz`) $\rightarrow$ `"LSB"`.
   - `"SSB"` samt okänd fritext (t.ex. `"TESTMODE"` eller `""`): `3.750` / `7.120` MHz (`< 9 MHz`) $\rightarrow$ `"LSB"`, `5.357` MHz (60 m) $\rightarrow$ `"USB"`, `14.195` / `28.400` MHz (`>= 9 MHz`) $\rightarrow$ `"USB"`.
6. `rig_cat_infer_spot_rig_mode()`:
   - Kommentar `"CW UP 1"` $\rightarrow$ `CW`; `"FT8"` $\rightarrow$ `PKTUSB`.
   - Bandplan utan kommentar: `3.520` $\rightarrow$ `CW`, `3.750` $\rightarrow$ `LSB`, **`5.357` / `5.360` $\rightarrow$ `USB`** (60m-undantaget!), `7.074` $\rightarrow$ `PKTUSB`, `14.195` $\rightarrow$ `USB`.
7. Debug-ringbuffert & Hamlib-traceparser:
   - `TX` binär CI-V-ram ger `RIG_DIR_TX` (`>`) med `"FE FE 94 E0 03 FD"`.
   - `RX` binär CI-V-ram ger `RIG_DIR_RX` (`<`) med `"FE FE E0 94 03 00 50 19 14 00 FD"`.
   - `TX`/`RX` ASCII-ram ger `>` `"FA;"` och `<` `"FA014195000;"`.
   - Rullning vid > 256 rader skriver över äldsta posten utan minnesläcka och ökar `rig_cat_get_debug_seq()` monotont.
8. **Skarpt integrationstest mot `RIG_MODEL_DUMMY` (`model_id = 1`, när `HAVE_HAMLIB=1`)**:
   - Startar `rig_cat_start()` mot dummy-riggen, verifierar `rig_cat_is_connected() == 1`.
   - Skickar `rig_cat_qsy_async(14025100.0, "CW")` och verifierar inom 1 s att `RigSnapshot` rapporterar `14025100 Hz`, `"20 m"` och `"CW"`, samt att debugrutan har registrerat trafik.
   - Stänger ned med `rig_cat_stop()` och verifierar rent trådstopp utan låsning.

#### Praktisk testchecklista mot fysisk Icom IC-7300
1. Lägg till användaren i `dialout`: `sudo usermod -aG dialout USERNAME && newgrp dialout`.
2. Anslut IC-7300 via USB och verifiera att `/dev/serial/by-id/*IC-7300*` syns i portskannern (`F3` på Radio-sidan).
3. Tryck `F5` på Radio-sidan: verifiera att `> FE FE 94 E0 03 FD` och `< FE FE E0 94 03 ... FD` rullar i debugrutan och att frekvens + mode stämmer med IC-7300:s display.
4. Kontrollera att radion **inte** går i sändning (TX-lysdioden förblir släckt) vid start, portöppning, `F5` och avslut.
5. Vrid på VFO-ratten och byt band (80m $\rightarrow$ 60m $\rightarrow$ 40m $\rightarrow$ 20m $\rightarrow$ 6m): verifiera att UEI-Logg följer med och att ett öppnat gammalt QSO (`editing_index >= 0`) **inte** skrivs över.
6. Öppna DX-klustret (`F1`), navigera med `Ctrl+K` och tryck `Enter` på spots på olika band/modes: verifiera att IC-7300 hoppar direkt till rätt frekvens, band och trafiksätt.
7. Slå av IC-7300 under drift och slå på den igen efter 10 sekunder: verifiera att UEI-Logg inte fryser och automatiskt återansluter inom ~4 sekunder.

---

### 2.12 Etappvis implementationsplan

1. **Etapp 1 – Byggstöd, prerekvisiter & CAT-kärna (`install_dependencies.sh`, `configure`, `Makefile`, `src/rig_cat.h`, `src/rig_cat.c`)**:
   - *Leverans*: `install_dependencies.sh` inkluderar Hamlib-paket för alla distros + `dialout`-tips, `./configure` detekterar Hamlib 4.x (`HAVE_HAMLIB`), `rig_cat.c` hanterar bakgrundstråd, `vprintf_cb_t` TX/RX-parser (`>`/`<`), ringbuffert, bandplan, mode-mappning och `RIG_MODEL_DUMMY`-tester gröna i `make check`.
2. **Etapp 2 – Mål 1 & Mål 2 i huvudprogrammet (`src/main.c`, `src/tui.c`, `src/qsolog.h`)**:
   - *Leverans*: Realtidssynk Radio $\rightarrow$ Logg med redigeringsskydd, direkt-QSY vid `Enter` i DX-klustret samt `[CAT ●]`/`[CAT ○]`-indikator i TUI.
3. **Etapp 3 – Dedikerad Radio/Hamlib-inställningssida med live-debugruta (`src/rig_settings.h`, `src/rig_settings.c`, `src/settings.c`)**:
   - *Leverans*: Raden `Radiostyrning (F4)` i `F12`, fullständig undersida med sökbar Hamlib-modellväljare (`rig_list_foreach`), portskanner (`/dev/serial/by-id/`), alla serie-/CI-V-parametrar, `dialout`-påminnelse + automatisk gruppkontroll, samt flimmerfri live-debugruta (`F5`/`F6`/`F7`).
4. **Etapp 4 – Dokumentation, manual, onlinehjälp & paketering**:
   - *Leverans*: Ny CAT/Hamlib-flik i onlinehjälpen (`F9` i `src/help.c`), uppdaterad `README.md` (prerekvisiter + guide), nytt kapitel i `manual/manual.tex` + omkompilerad `manual/manual.pdf`, uppdaterad `man/ueilogg.1`, `CHANGELOG.md` samt `packaging/deb/control.in` och `packaging/install.sh`.

---

### 2.13 Implementeringsstatus & justeringar från verklig IC-7300-drift (v1.2.0 – KLART)

Samtliga etapper (1–4) för **Radiostyrning (CAT) via Hamlib** är nu implementerade och verifierade mot fysisk **Icom IC-7300** samt automatiserade tester (`bin/testing`, Sektion `[19]`):

1. **Frekvensformat**: Strikt **`MMMM.KKK`** (`llround(freq_hz / 1000.0)`).
2. **DX-kluster QSY (endast frekvens)**: Efter praktiska tester ändrades klusterval så att det **aldrig byter trafiksätt (`Mode`)**, eftersom klusterkommentarer ofta saknar pålitlig mode-info — enbart exakt frekvens skickas till radion.
3. **Omvänd styrning från formuläret (`RIG_QSY_ON_FORM_EDIT`)**: Manuell inmatning av frekvens (`Enter`/`Tab`/pilar), bandbyte eller mode styr radion (aldrig vid redigering av befintligt QSO). Generiskt `DATA`/`PKTUSB`/`PKTLSB` sprids aldrig automatiskt vid vanligt band-/frekvensbyte (förhindrar oönskat `USB-D`/`LSB-D`), och en 30 ms paus mellan `rig_set_freq` och `rig_set_mode` säkerställer att IC-7300 hinner ladda bandregistret.
4. **ATU vid bandbyte (`RIG_TUNE_ON_BAND_CHANGE`)**: Valfri automatisk antennavstämning (`rig_vfo_op(..., RIG_OP_TUNE)`, default **Av**) när ett aktivt CAT-QSY växlar amatörband.
5. **Realtidspolling & statusindikator**: Pollningsintervall ända ned till **`20 ms (Realtid)`** och **`50 ms (Jättesnabb)`** med dynamisk `ncurses`-timeout. Översta statusraden visar **`● CAT`** (grön = ansluten, grå = ej ansluten; klickbar).
6. **Robust USB-hotplug & CI-V hex**: `cache_timeout=0`, direkt `stat(active_port)`/`st_rdev`-kontroll och omedelbar nedkoppling vid `-RIG_EIO`, 1 s reconnect med automatisk `/dev/serial/by-id/`-fallback (klarar `ttyUSB0` $\rightarrow$ `ttyUSB1`), hex-tolkning av `CI-V-adress` (`94`, `94h`, `0x94`) samt stöd för Hamlib 4.6.5:s `RX N characters`-loggformat i live-debugrutan.
7. **Omedelbar applicering & `Enhet/Adress`**: Alla ändringar i `F12` och `F12` $\rightarrow$ `F4` appliceras och sparas omedelbart till `~/.ueilogg/station.conf`. Fältet heter **`Enhet/Adress (F3)`**.
8. **Paketberoende & mjuk degradering**: `.deb` har `libhamlib4t64 | libhamlib4` i `Depends`, medan `bin/ueilogg` laddar `libhamlib.so.4` via **`dlopen()`** så programmet alltid startar utan Hamlib (`"Hamlib saknas"` i `F12`).

---

## 3. Musstyrning (v1.2.0 – KLART)

Fullständig musstyrning via `ncursesw` (`mousemask` + `KEY_MOUSE` + `getmouse`) är implementerad och kan slås av/på i `F12` (**`Musstyrning`**, default **På**, `MOUSE_ENABLED=1|0` i `station.conf`):

- **Hitbox-arkitektur (`src/tui.h`, `src/tui.c`)**: `draw_main_screen()`, `draw_top_bar()`, `draw_cluster_box()` och `draw_bottom_fkey_bar()` registrerar exakta skärmkoordinater i `MainScreenHitboxes` (`tui_hit_test_main()` och `tui_hit_test_fkey_bar()`), inkl. 2-raders klusterspots och 2-raders QSO med noteringar.
- **Huvudskärm (`src/main.c`)**:
  - Klick på fält i QSO-inmatningen aktiverar fältet (klick på `Band` öppnar band-dropdownen direkt; bandbyte fryser ej klockan och räknas ej som påbörjat QSO).
  - Klick på `● CAT` öppnar Radioinställningarna (`F4`); klick på `[TID FRYST]`/`[LIVE UTC]` startar klockan live (`F2`); klick på valfri F-knapp längst ned utlöser funktionstangenten.
  - **DX-Kluster**: Enkelklick väljer direkt spot och skickar frekvens-QSY (och går att klicka vidare mellan spots så länge man inte börjat skriva i formuläret); klick på titelraden togglar bandfiltret (`Ctrl+B`); mushjul skrollar.
  - **Tidigare QSO**: Enkelklick markerar rad, dubbelklick laddar upp för redigering, **högerklick** togglar mellan Ny (`✗`) och Hanterad (`✓`), mushjul bläddrar loggen.
- **Modaler & dialoger**: Enhetligt musstöd (klick + mushjul) i band-dropdown (`src/tui.c`), `F12`-inställningar (`src/settings.c`), `F4`-Radioinställningar inkl. modellväljare och enhetsskanner (`src/rig_settings.c`), `F9`-hjälpdialogens flikar (`src/help.c`) samt fildialogen (`src/file_dialog.c`).
- **Tester**: 4 nya enhetstester i Sektion `[20]` i `tests/test_main.c` (totalt **140 tester** i isolerad temporär `HOME`).
