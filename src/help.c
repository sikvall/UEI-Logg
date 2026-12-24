/**
 * @file help.c
 * @brief Implementering av den interaktiva hjälpdialogen (F9) i UEI-Logg.
 *
 * Visar omfattande tvåspråkig hjälp (svenska och engelska) indelad i nio flikar:
 * 1. Globala snabbkommandon
 * 2. QSO-inmatning, fältrensning/redigeringsregler & statistik (Ctrl+A)
 * 3. Uppslagsfunktioner (Logg -> QRZ.COM -> DXCC)
 * 4. Loggrader, redigering och statusmarkering
 * 5. DX-Kluster (DXSpider / W3LPL)
 * 6. Inställningar, fildialog och ADIF/CSV/Cabrillo import/export
 * 7. Rymdväder, K-index och HF-konditioner
 * 8. Radiostyrning (CAT / Hamlib)
 * 9. Contest Mode (Tävlingsläge & .contest-regelfiler)
 */

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#include "help.h"
#include "i18n.h"
#include "tui.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curses.h>

/* ============================================================================
 *  Flik 1: Globala tangentbordskommandon / Global Keyboard Shortcuts
 * ============================================================================ */

static const char *const help_lines_1_sv[] = {
	"F1 el. ^D   - Toggla DX-Kluster på/av (vertikal ruta på vänster sida)",
	"F2           - Starta UTC-klockan igen i formuläret (även om inmatning börjat)",
	"Enter        - Logga och spara pågående QSO (även till QRZ vid Automatisk)",
	"Ctrl+L (^L)  - Logga direkt mot QRZ.COM (i formulär eller på loggrad)",
	"F3 el. ^F    - Sök och filtrera rader (i ringläge bara ringens synliga rader)",
	"Ctrl+E (^E)  - Toggla Filtrera logg (samma som F12). I ringläge söks hela loggen",
	"F4 el. ^O    - Växla tangentbordsfokus mellan inmatningsfält och loggrader",
	"F5           - Manuellt uppslag mot QRZ.COM (eller lokala källor)",
	"F6           - Växla visning av noteringar i loggraderna (på/av)",
	"F7           - Beräkna QRB på nytt i formuläret (lokator föredras, annars QTH)",
	"F8           - Radera vald/markerade rader i loggen (med bekräftelse, även på QRZ)",
	"Ctrl+A (^A)  - Utökad statistikskärm (5 flikar, filter y/b/r, e=Exportera)",
	"Ctrl+W (^W)  - Växla mellan DX-läge och Contest-läge (i inmatningsrutan)",
	"Ctrl+V (^V)  - Växla Display Mode (skrivskyddad LAN-skärm med 60 s QSO-highlight)",
	"               Rutan I luften nere till höger visar peers OP och band.",
	"Ctrl+G (^G)  - Ringläge: dölj redan hanterade QSO. Signalfilter söker hela loggen",
	"F9           - Denna hjälpdialog (fungerar överallt i programmet)",
	"F10 el. ^Q   - Avsluta UEI-Logg på ett säkert sätt (fungerar överallt)",
	"Ctrl+K (^K)  - Hoppa till DX-Klusterrutan (eller tillbaka där man kom ifrån)",
	"Ctrl+B (^B)  - Toggla DX-Kluster bandfilter (inställt band / alla band)",
	"Ctrl+S (^S)  - Spotta aktuell anropssignal och frekvens till klustret (W3LPL)",
	"Ctrl+T (^T)  - Skicka ATU Tune-kommando till radion (i inmatningsrutan med CAT)",
	"Ctrl+Pilar   - Stega frekvens ±1 kHz (vänster/höger) eller ±5 kHz (upp/ned) + CAT",
	"Enter (i DX) - Överför vald signal & frekvens till QSO och ställ markör i RST T",
	"F12          - Inställningar (2 kolumner): station, databas, CAT, LAN-synk, teman, ADIF/CSV/Cabrillo",
	"Ctrl+P       - Byt aktiv operatörssignal (OP) utan att avbryta CAT/kluster/tävling",
	"ESC          - Rensa formulär, återställ sökning eller lämna loggläge",
	"",
	"Navigering:",
	"  Tab / Shift-Tab - Stega framåt / bakåt mellan inmatningsfälten",
	"  Piltangenter    - Flytta markör / stega vertikalt mellan fälten",
	"  Home / End      - Hoppa till första (Signal) / sista (Notering) fältet",
	"  PgUp / PgDown   - Bläddra en hel sida i logglistan",
	"  Bottenlist      - Kontextkänslig list: Enter/Esc, F1-F12 och i inmatning även",
	"                    ^W ^G ^E ^A ^P ^V (en eller två rader beroende på bredd).",
	"  Musstyrning     - Klick på fält/bottenlistens knappar/CAT/CLU/LAN/OP, klick i kluster = QSY,",
	"                    klick i logg = markera, dubbelklick = redigera, högerklick = ny/hant",
	NULL
};

static const char *const help_lines_1_en[] = {
	"F1 or ^D     - Toggle DX Cluster on/off (vertical side panel on the left)",
	"F2           - Restart live UTC clock in the form (even after editing started)",
	"Enter        - Log and save current QSO (also to QRZ when set to Automatic)",
	"Ctrl+L (^L)  - Log directly to QRZ.COM (from form or on selected log rows)",
	"F3 or ^F     - Search and filter rows (in ring mode, only visible ring rows)",
	"Ctrl+E (^E)  - Toggle Filter log (same as F12). In ring mode searches full log",
	"F4 or ^O     - Switch keyboard focus between input fields and log rows",
	"F5           - Manual lookup against QRZ.COM (or local log sources)",
	"F6           - Toggle display of comments/notes in log rows (on/off)",
	"F7           - Recalculate QRB in the form (locator preferred, otherwise QTH)",
	"F8           - Delete selected/marked log rows (with confirmation, also on QRZ)",
	"Ctrl+A (^A)  - Extended statistics screen (5 tabs, filters y/b/r, e=Export)",
	"Ctrl+W (^W)  - Switch between DX mode and Contest mode (in the input form)",
	"Ctrl+V (^V)  - Toggle Display Mode (read-only LAN screen, 60 s QSO highlight)",
	"               The On Air box at bottom right shows connected peers OP & band.",
	"Ctrl+G (^G)  - Ring mode: hide already handled QSOs. Call filter searches all",
	"F9           - This help dialog (works everywhere in the application)",
	"F10 or ^Q    - Exit UEI-Logg safely (works everywhere in the application)",
	"Ctrl+K (^K)  - Jump to DX Cluster panel (or return to previous focus)",
	"Ctrl+B (^B)  - Toggle DX Cluster band filter (current band / all bands)",
	"Ctrl+S (^S)  - Spot current callsign and frequency to the cluster (W3LPL)",
	"Ctrl+T (^T)  - Send ATU Tune command to the radio (in input form with CAT)",
	"Ctrl+Arrows  - Step frequency ±1 kHz (Left/Right) or ±5 kHz (Up/Down) + CAT",
	"Enter (DX)   - Transfer selected call & freq to QSO and move cursor to RST S",
	"F12          - Settings (2 columns): station, DB, CAT, LAN sync, themes, ADIF/CSV/Cabrillo",
	"Ctrl+P       - Change active operator call (OP) without stopping CAT/cluster/contest",
	"ESC          - Clear form, reset search filter or exit log focus",
	"",
	"Navigation:",
	"  Tab / Shift-Tab - Step forward / backward between input fields",
	"  Arrow keys      - Move cursor / step vertically between fields",
	"  Home / End      - Jump to first (Call) / last (Comment) field",
	"  PgUp / PgDown   - Scroll a full page in the log list",
	"  Key bar         - Context-sensitive bar: Enter/Esc, F1-F12 and in input also",
	"                    ^W ^G ^E ^A ^P ^V (one or two rows depending on width).",
	"  Mouse control   - Click fields/key bar/CAT/CLU/LAN/OP, click cluster = QSY,",
	"                    click log = select, double-click = edit, right-click = new/handled",
	NULL
};

/* ============================================================================
 *  Flik 2: QSO-inmatning & Formulärregler / QSO Input & Form Rules
 * ============================================================================ */

static const char *const help_lines_2_sv[] = {
	"Statistikruta (visas vid fönsterhöjd >= 30 rader):",
	"  * QSO: Totalt antal loggade kontakter i loggboken.",
	"  * Stationer: Antal unika anropssignaler.",
	"  * DXCC: Antal unika DXCC-entiteter körda.",
	"  * Lokatorer: Antal unika 4-teckens Maidenhead-rutor (t.ex. JO65).",
	"  * Bandland: Antal unika kombinationer av DXCC och amatörband.",
	"  * Rate: Antal loggade QSO de senaste 60 minuterna (uppdateras varje minut).",
	"  * Vid skärmhöjd < 30 rader döljs statistikrutan för mer plats.",
	"",
	"Utökad statistikskärm (Ctrl+A eller klick på ^A Stat i bottenraden):",
	"  * [1] Band: Band-/mode-matris med QSO, DXCC och trafiksätt per band.",
	"  * [2] Dagar: Aktivitet per veckodag och UTC-timme med stapeldiagram.",
	"  * [3] Vecka/Mån: Statistik per månad (YYYY-MM) och ISO-vecka (YYYY-Www).",
	"  * [4] År/Rekord: Per år, aktivitetsrekord, streaks, QRB-rekord, Topp 10 DXCC.",
	"  * [5] Diplom: DXCC, WAZ (40 CQ-zoner, zonkarta), WAC (6 kont.), SM0-SM7,",
	"    samt logg-/QRZ-status (hanterade, nya, uppladdade).",
	"  * 1-5 / Tab / Pil V-H: Byt flik. Pil U-N, PgUp/PgDn, Home/End: Rulla.",
	"  * y: Stega årsfilter, b: Stega bandfilter, r (el. 0): Återställ filter.",
	"  * e: Exportera rapport (Markdown/.txt), förslag ueilogg_statistik_<år>.md.",
	"  * Esc, q eller Ctrl+A: Stäng och återgå till huvudskärmen.",
	"",
	"Markör och fältrensning:",
	"  * När ett fält väljs ställs markören på det första tecknet (pos 0).",
	"  * När du börjar skriva i ett fält rensas fältet innan första bokstaven visas.",
	"  * Delete (DEL) i ett inmatningsfält rensar hela fältet.",
	"  * Backspace raderar tecknet till vänster om markören.",
	"",
	"Fältordning och format (4 rader):",
	"  * Rad 1: Signal (10), RST T (6), RST R (6), Namn (14)",
	"  * Rad 2: DXCC (land), Lokator (6), QRB (avstånd), QTH (14)",
	"  * Rad 3: Frekvens (MHz), Band (dropdown), Mode, QUJ (bäring)",
	"  * Rad 4: Datum (YYYY-MM-DD), UTC (HH:MM el. HHMM), Notering (resten av raden)",
	"",
	"Smarta funktioner:",
	"  * Klockan uppdateras live tills inmatning påbörjas (F2 startar klockan igen).",
	"  * Frekvens i MHz (t.ex. 14.074 eller 14074) identifierar automatiskt amatörbandet.",
	"  * I Band-fältet: tryck Enter för interaktiv drop-down, eller 0-9 för snabbval.",
	"  * QRB (avstånd) och QUJ (bäring) beräknas kontinuerligt mot egen lokator.",
	"  * Auto-RST: sätter automatiskt 59 (telefoni/digi) eller 599 (CW) om aktiverat.",
	"  * Mode: SSB, LSB, USB och R-SSB kan anges; LSB/USB/R-SSB bevaras i loggen och",
	"    exporteras i ADIF som MODE=SSB + SUBMODE=LSB/USB.",
	NULL
};

static const char *const help_lines_2_en[] = {
	"Statistics box (shown when window height >= 30 rows):",
	"  * QSO: Total number of logged contacts in the logbook.",
	"  * Stations: Number of unique callsigns worked.",
	"  * DXCC: Number of unique DXCC entities worked.",
	"  * Locators: Number of unique 4-character Maidenhead grids (e.g. JO65).",
	"  * Band/DX: Number of unique DXCC and amateur band combinations.",
	"  * Rate: Number of QSOs logged in the last 60 minutes (updated every minute).",
	"  * When screen height < 30 rows the statistics box is hidden for more space.",
	"",
	"Extended statistics screen (Ctrl+A or click ^A Stat in the key bar):",
	"  * [1] Band: Band/mode matrix with QSOs, DXCC and modes per band.",
	"  * [2] Days: Activity by weekday and UTC hour with bar charts.",
	"  * [3] Week/Mon: Statistics per month (YYYY-MM) and ISO week (YYYY-Www).",
	"  * [4] Year/Rec: Per year, activity records, streaks, QRB records, Top 10 DXCC.",
	"  * [5] Awards: DXCC, WAZ (40 CQ zones, zone map), WAC (6 cont.), SM0-SM7,",
	"    plus log/QRZ status (handled, new, uploaded).",
	"  * 1-5 / Tab / Left-Right: Switch tab. Up-Down, PgUp/PgDn, Home/End: Scroll.",
	"  * y: Cycle year filter, b: Cycle band filter, r (or 0): Reset filters.",
	"  * e: Export report (Markdown/.txt), default ueilogg_stats_<year>.md.",
	"  * Esc, q or Ctrl+A: Close and return to the main screen.",
	"",
	"Cursor and field clearing:",
	"  * When a field is selected, the cursor is placed on the first character (pos 0).",
	"  * Typing in a newly entered field clears it before the first character appears.",
	"  * Delete (DEL) in an input field clears the entire field.",
	"  * Backspace deletes the character to the left of the cursor.",
	"",
	"Field order and format (4 rows):",
	"  * Row 1: Call (10), RST S (6), RST R (6), Name (14)",
	"  * Row 2: DXCC (entity), Locator (6), QRB (distance), QTH (14)",
	"  * Row 3: Frequency (MHz), Band (dropdown), Mode, QUJ (bearing)",
	"  * Row 4: Date (YYYY-MM-DD), UTC (HH:MM or HHMM), Comment (rest of row)",
	"",
	"Smart features:",
	"  * The UTC clock updates live until input starts (F2 restarts the live clock).",
	"  * Frequency in MHz (e.g. 14.074 or 14074) automatically identifies the band.",
	"  * In the Band field: press Enter for interactive dropdown, or 0-9 for quick pick.",
	"  * QRB (distance) and QUJ (bearing) are calculated live from your own locator.",
	"  * Auto-RST: automatically sets 59 (phone/digi) or 599 (CW) when enabled.",
	"  * Mode: SSB, LSB, USB and R-SSB are supported; LSB/USB/R-SSB are preserved in",
	"    the log and exported to ADIF as MODE=SSB + SUBMODE=LSB/USB.",
	NULL
};

/* ============================================================================
 *  Flik 3: Uppslagsfunktioner / Lookup Functions & Priority
 * ============================================================================ */

static const char *const help_lines_3_sv[] = {
	"Prioritetsordning vid uppslag av anropssignal:",
	"  1. Den lokala loggboken (qsolog.sq3) kontrolleras alltid först.",
	"  2. Om ej i loggen: QRZ.COM (om aktiverat i inställningarna).",
	"  3. DXCC-land slås alltid automatiskt upp direkt ur dxcc.txt.",
	"",
	"Automatiskt uppslag:",
	"  * Utförs i bakgrunden utan att blockera programmet när markören lämnar Signal,",
	"    eller automatiskt efter ca 1 sekunds inaktivitet på Signal-fältet.",
	"  * Information om Namn, QTH och Lokator fylls automatiskt i vid träff.",
	"  * DXCC uppdateras automatiskt i realtid så fort anropssignalen skrivs in.",
	"",
	"Manuellt uppslag:",
	"  * F5: Slår upp mot QRZ.COM först (om aktivt och inloggning finns),",
	"        annars (eller vid utebliven QRZ-träff) i tidigare loggrader.",
	"        Vid träff fylls namn, QTH och lokator i och QRB beräknas.",
	"",
	"Konfiguration (F12):",
	"  * Auto QRZ.COM kan ställas i tre lägen: Av, Auto eller Manuell:",
	"    - Av: QRZ.COM avslaget (F5 söker då i tidigare loggrader).",
	"    - Auto: Slår upp automatiskt i bakgrunden vid inmatning och paus.",
	"    - Manuell: QRZ-uppslag sker endast när du aktivt trycker F5 i formuläret.",
	"  * För QRZ.COM krävs giltigt användarnamn och lösenord.",
	NULL
};

static const char *const help_lines_3_en[] = {
	"Callsign lookup priority order:",
	"  1. The local logbook (qsolog.sq3) is always checked first.",
	"  2. If not in the log: QRZ.COM (if enabled in settings).",
	"  3. DXCC entity is always looked up automatically from dxcc.txt.",
	"",
	"Automatic lookup:",
	"  * Runs in the background without blocking when the cursor leaves Call,",
	"    or automatically after about 1 second of inactivity in the Call field.",
	"  * Name, QTH and Locator are filled in automatically on a match.",
	"  * DXCC updates in real time as soon as the callsign is typed.",
	"",
	"Manual lookup:",
	"  * F5: Looks up against QRZ.COM first (if active and credentials are set),",
	"        otherwise (or if QRZ has no match) searches previous log entries.",
	"        On a match, Name, QTH and Locator are filled in and QRB is calculated.",
	"",
	"Configuration (F12):",
	"  * Auto QRZ.COM has three modes: Off, Auto or Manual:",
	"    - Off: QRZ.COM disabled (F5 searches previous log entries instead).",
	"    - Auto: Looks up automatically in the background on field leave and pause.",
	"    - Manual: QRZ lookup runs only when you explicitly press F5 in the form.",
	"  * QRZ.COM requires a valid username and password.",
	NULL
};

/* ============================================================================
 *  Flik 4: Loggrader, Redigering & Markering / Log Rows, Editing & Marking
 * ============================================================================ */

static const char *const help_lines_4_sv[] = {
	"Fokus och navigering:",
	"  * Tryck F4 (eller Ctrl+O) för att växla mellan formulär och loggrader.",
	"  * Piltangenterna Upp / Ned stegar radvis i loggen.",
	"  * Page Up / Page Down bläddrar hela sidor i logghistoriken.",
	"  * Home / End: Går längst upp respektive längst ned i aktuell logglista.",
	"  * w / s: Ändra ordning på raderna (flytta vald rad uppåt / nedåt).",
	"",
	"Färg och statusändring:",
	"  * c: Cykla bakgrundsfärg på raden (Standard -> Grön -> Gul -> Röd).",
	"  * r: Rensa ALLA färgmarkeringar och radmarkeringar (INS) i loggen.",
	"  * Insert (INS): Markerar eller avmarkerar aktuell loggrad.",
	"  * Ctrl+L (^L): Loggar markerade rader eller vald rad direkt till QRZ.COM.",
	"  * F5: Växlar status mellan Hanterad (✓) och Ny (✗).",
	"  * F6: Växlar visning av noteringar i loggraderna (på/av).",
	"  * F7: Sätter ALLA loggrader som Hanterade (✓).",
	"  * Om rader är markerade med INS påverkas alla markerade rader samtidigt.",
	"",
	"Redigering och radering:",
	"  * Enter på en rad: Laddar upp QSO:t i formuläret för direkt korrigering.",
	"    När du trycker Enter i formuläret sparas ändringen och du återgår till loggen.",
	"  * F8: Raderar markerade rader (eller vald rad) efter säkerhetsbekräftelse.",
	"    Om Direktlogg QRZ.COM är satt till Automatisk eller Manuell erbjuds även radering på QRZ.COM.",
	"",
	"Sök och filtrering (F3 / Ctrl+F):",
	"  * Filtrera rader på anropssignal, namn, QTH, frekvens, band eller mode.",
	"  * I ringläge gäller F3 bara ringens synliga rader.",
	"  * Tryck ESC för att återställa sökningen och visa hela loggboken igen.",
	"",
	"Filtrera logg efter signal (Ctrl+E):",
	"  * Växlar samma På/Av som F12 -> Filtrera logg och sparar valet.",
	"  * I DX-läge visas då bara rader som matchar signalen i formuläret.",
	"  * I ringläge söker den filtreringen hela loggen, inte bara ringens rader.",
	"  * F3 går före. I Contest-läge används filtret inte.",
	"",
	"Ringläge (Ctrl+G):",
	"  * Döljer rader som redan var hanterade när läget slogs på. Rader som var Ny",
	"    och QSO som loggas därefter visas, även när de sedan markeras hanterade.",
	"  * Kolumnen # börjar på 1. Ctrl+G igen visar hela loggen och dess vanliga nummer.",
	"    Inget raderas och läget sparas inte.",
	"  * F3-sökning gäller bara ringens synliga rader. Byte av databas stänger läget.",
	"  * Filtrering på inskriven signal (F12 / Ctrl+E) söker hela loggen.",
	"  * Medan signalfiltret är aktivt följer kolumnen # hela loggen.",
	NULL
};

static const char *const help_lines_4_en[] = {
	"Focus and navigation:",
	"  * Press F4 (or Ctrl+O) to switch between the input form and log rows.",
	"  * Up / Down arrow keys step row by row through the log.",
	"  * Page Up / Page Down scroll full pages through the log history.",
	"  * Home / End: Jump to the top or bottom of the current log list.",
	"  * w / s: Reorder rows (move selected row up / down).",
	"",
	"Colors and status changes:",
	"  * c: Cycle row background color (Default -> Green -> Yellow -> Red).",
	"  * r: Clear ALL color highlights and row selections (INS) in the log.",
	"  * Insert (INS): Mark or unmark the current log row.",
	"  * Ctrl+L (^L): Upload marked rows or selected row directly to QRZ.COM.",
	"  * F5: Toggle row status between Handled (✓) and New (✗).",
	"  * F6: Toggle display of comments/notes in log rows (on/off).",
	"  * F7: Mark ALL log rows as Handled (✓).",
	"  * When rows are marked with INS, actions apply to all marked rows at once.",
	"",
	"Editing and deletion:",
	"  * Enter on a row: Loads the QSO into the form for direct editing.",
	"    Pressing Enter in the form saves the change and returns to the log.",
	"  * F8: Deletes marked rows (or selected row) after confirmation.",
	"    If QRZ.COM Direct log is Automatic or Manual, deletion on QRZ is also offered.",
	"",
	"Search and filtering (F3 / Ctrl+F):",
	"  * Filter rows by callsign, name, QTH, frequency, band or mode.",
	"  * In ring mode, F3 only filters the visible ring rows.",
	"  * Press ESC to reset the search and show the full logbook again.",
	"",
	"Filter log by callsign (Ctrl+E):",
	"  * Toggles the same On/Off setting as F12 -> Filter log and saves it.",
	"  * In DX mode, only rows matching the callsign in the form are shown.",
	"  * In ring mode, this filter searches the entire log, not just ring rows.",
	"  * F3 takes precedence. In Contest mode this filter is not used.",
	"",
	"Ring mode (Ctrl+G):",
	"  * Hides rows that were already handled when enabled. Rows that were New",
	"    and QSOs logged afterwards stay visible even once marked handled.",
	"  * Column # starts at 1. Pressing Ctrl+G again restores the full log and IDs.",
	"    Nothing is deleted and the mode is not persisted.",
	"  * F3 search applies only to visible ring rows. Switching DB disables it.",
	"  * Callsign filtering (F12 / Ctrl+E) searches the entire log.",
	"  * While the callsign filter is active, column # follows the full log.",
	NULL
};

/* ============================================================================
 *  Flik 5: DX-Kluster / DX Cluster
 * ============================================================================ */

static const char *const help_lines_5_sv[] = {
	"Inbyggt DX-Kluster i vertikal sidopanel till vänster:",
	"  * F1 el. Ctrl+D: Toggla visning av klusterrutan.",
	"  * Ctrl+K: Hoppa till klusterrutan eller tillbaka till formulär/logg.",
	"  * Bredd: 12 teckens innerbredd som rymmer anropssignaler & frekvens i kHz.",
	"  * Koppling: Telnet till dxc.w3lpl.net:7373 (fallback port 23) i bakgrunden.",
	"  * Inloggning: Loggar automatiskt in med stationens anropssignal.",
	"  * Lokator & DXCC: Sätter set/qra och set/dxcc automatiskt om ifyllt i F12.",
	"  * Multi-op LAN: bara koordinatorn med cluster_share håller telnet.",
	"    Övriga ser Via LAN. Ctrl+S går via koordinatorn.",
	"  * Tom panel: Lyssnar..., Via LAN, Byter... eller Ej ansluten.",
	"  * Topplisten visar ● CLU: grön vid egen telnet, gul via LAN, grå när nere.",
	"    Klick på ● CLU togglar klusterrutan, samma som F1.",
	"  * Display Mode öppnar aldrig telnet.",
	"",
	"Navigering och val:",
	"  * Pilar Upp / Ned (även j/k, PgUp/PgDn, Home/End) bläddrar bland mottagna spots.",
	"  * Enter på en signal överför anropssignal och frekvens direkt till QSO-inmatningen,",
	"    uppdaterar band & DXCC-uppslag automatiskt och ställer markören i RST T.",
	"  * Esc / F4 / Ctrl+K återgår till formuläret utan att ändra pågående QSO.",
	"",
	"Färgsättning och markering:",
	"  * Använder samma färgschema som QSO-raderna för en enhetlig layout.",
	"  * Körda stationer: Signaler som redan finns i loggen markeras i grått.",
	"  * Nya spots: Nya signaler (inkl. vid första inläsningen) framhävs tydligt",
	"    ljusare under 3 min; äldre får normal färg och redan körda tonas ned.",
	"  * Aktiv markering visas med samma markörfärg som i logglistan.",
	"",
	"Bandfiltrering och spottning:",
	"  * Ctrl+B: Toggla filter mellan endast inställt amatörband eller alla band.",
	"  * Signalerna sorteras alltid i frekvensordning med lägsta frekvensen överst.",
	"  * Ctrl+S: Spotta aktuell signal. Utan egen telnet går spotten via koordinatorn.",
	"  * Återanslutning sker automatiskt vid nätverksavbrott eller timeout.",
	NULL
};

static const char *const help_lines_5_en[] = {
	"Built-in DX Cluster in a vertical side panel on the left:",
	"  * F1 or Ctrl+D: Toggle the DX Cluster panel.",
	"  * Ctrl+K: Jump to the cluster panel or back to the form/log.",
	"  * Width: 12-character inner width holding callsign and frequency in kHz.",
	"  * Connection: Telnet to dxc.w3lpl.net:7373 (fallback port 23) in background.",
	"  * Login: Logs in automatically using your station callsign.",
	"  * Locator & DXCC: Sends set/qra and set/dxcc automatically if set in F12.",
	"  * Multi-op LAN: only the coordinator with cluster_share holds telnet.",
	"    Other nodes show Via LAN. Ctrl+S spots are forwarded via coordinator.",
	"  * Empty panel: Listening..., Via LAN, Switching... or Disconnected.",
	"  * Top bar shows ● CLU: green for own telnet, yellow via LAN, gray when down.",
	"    Clicking ● CLU toggles the cluster panel, same as F1.",
	"  * Display Mode never opens telnet.",
	"",
	"Navigation and selection:",
	"  * Up / Down arrows (also j/k, PgUp/PgDn, Home/End) browse received spots.",
	"  * Enter on a spot transfers callsign and frequency directly to QSO input,",
	"    updates band & DXCC lookup automatically and places cursor in RST S.",
	"  * Esc / F4 / Ctrl+K returns to the form without changing the current QSO.",
	"",
	"Colors and highlighting:",
	"  * Uses the same color theme as QSO rows for a consistent layout.",
	"  * Worked stations: Callsigns already in the log are dimmed in gray.",
	"  * New spots: New callsigns (including on initial load) are highlighted",
	"    brighter for 3 min; older spots use normal color and worked are dimmed.",
	"  * Active selection uses the same highlight color as the log list.",
	"",
	"Band filtering and spotting:",
	"  * Ctrl+B: Toggle filter between current amateur band only or all bands.",
	"  * Spots are always sorted by frequency with the lowest frequency at top.",
	"  * Ctrl+S: Spot current callsign. Without own telnet, sent via coordinator.",
	"  * Reconnects automatically on network drop or timeout.",
	NULL
};

/* ============================================================================
 *  Flik 6: Inställningar / Settings, Database, Backup & Export (F12)
 * ============================================================================ */

static const char *const help_lines_6_sv[] = {
	"Inställningssidan (F12) är indelad i två kolumner med tydliga grupper:",
	"  * Navigera med Pilar / Tab / Enter eller klicka direkt med musen.",
	"  * Vänster kolumn: Min Station, Radio (CAT), Databas & Backup samt Tävlingsinställningar.",
	"  * Höger kolumn: QRZ.COM, Gränssnitt & Utseende samt Import, Export & Logg.",
	"  * Spara och stäng med F12 (Esc återgår utan att spara osparade textfält).",
	"",
	"Min Station (~/.ueilogg/station.conf):",
	"  * Min signal, Operatörsnamn, QTH, Lokator (t.ex. JO89VJ) och Tidszon.",
	"  * Utökade stationsdata: CQ-zon, ITU-zon, Län, Distrikt, Kommun, Klubb & E-post.",
	"    Exporteras i ADIF (MY_CQ_ZONE, MY_ITU_ZONE, MY_STATE, MY_CNTY) och",
	"    förifyller Cabrillo 3.0. Signal, Lokator, Län och Klubb (t.ex. SK5LW)",
	"    kapitaliseras automatiskt till versaler i F12, station.conf & Cabrillo.",
	"  * Automatisk zon-gissning (helt offline via @E:-data i dxcc.txt):",
	"    Tomma CQ-/ITU-zoner fylls i automatiskt med tydlig statusnotis",
	"    utifrån signal (exakt för enzonsländer) samt lokator för flerzonsländer",
	"    (US/VE/UA/VK m.fl.), portabel utomlands eller om signal saknas.",
	"    Manuellt inmatade zonvärden skrivs aldrig över.",
	"  * Automatisk backup & checksumma: Vid ändring sparas upp till 5 versioner",
	"    (station.conf.1-.5). Ändras filen utanför programmet varnas du med val att",
	"    godkänna eller rulla tillbaka (R) till föregående backup.",
	"",
	"Databas, Backup, Radio & Tävlingsinställningar:",
	"  * Databas (~/.ueilogg/): Byt eller skapa en ny .sq3-databas (default qsolog.sq3).",
	"    Enter på Aktiv databas eller Byt databas öppnar fildialogen.",
	"  * Automatisk databasbackup: Vid varje start tas en WAL-säker SQLite-backup",
	"    med 5 sparade versioner (.1-.5). Du kan även köra Backup DB manuellt här.",
	"  * Radiostyrning (CAT): Öppnar CAT/Hamlib-inställningarna & live-debugrutan.",
	"  * Tävlingsinställningar -> Tävling/Contest: Öppnar tävlingsguiden (.contest).",
	"  * Tävlingsinställningar -> Multi-op LAN: P2P-mesh med separat UDP-/TCP-port",
	"    (default UDP 17373 / TCP 17374), NIC/IP-bindning, forcerad fullsynk vid",
	"    återanslutning ([S] i ● LAN-modalen), synk av hanterad/radfärg (INS lokal)",
	"    och automatisk STX-koordinator med failover.",
	"    OBS: För att synk ska fungera måste PIN samt DATABASNAMNET vara samma",
	"    på alla datorer (huvudsignalen får skilja sig mellan datorerna).",
	"    Manuella peers (t.ex. över VLAN eller WSL2/NAT): ange kommaseparerade",
	"    IP:TCP-port, t.ex. '192.168.34.17:17374, 192.168.34.25:17374' (använd",
	"    alltid TCP-porten 17374 och lämna Bind NIC/IP tomt). I WSL2 på Win11 kan",
	"    även networkingMode=mirrored i .wslconfig ge automatisk UDP-upptäckt.",
	"    Protokollversion 1 beskrivs i manual/protocol.tex (make protocol).",
	"",
	"QRZ.COM & Utseende:",
	"  * QRZ.COM: Användare, lösenord, API-nyckel (maskerad), Auto-uppslag",
	"    (Av/Auto/Manuell) samt Direktlogg (Av/Automatisk/Manuell via Ctrl+L).",
	"  * Färgscheman: 16 teman (UEI-tema default) + 19-zoners egen färgprofilseditor",
	"    (ärver automatiskt valt färgschemas grundfärger, P väljer valfri basmall).",
	"  * Språk (LANGUAGE=sv|en): Växlar mellan Svenska och English direkt utan omstart.",
	"  * Reglage för Auto RST 59/59, Filtrera logg (även Ctrl+E), bandfilter,",
	"    statistik-, rymdvädersruta och mus. I ringläge söker Filtrera logg",
	"    hela loggen, inte bara ringens synliga rader.",
	"",
	"Import, Export & Logg:",
	"  * Imp. ADIF / Exp. ADIF: Importera eller exportera (alla, markerade eller nya).",
	"  * Exp. CSV: Exportera kalkylblads-CSV med UTF-8 BOM (korrekt Å, Ä, Ö i Excel).",
	"  * Exp. Cabrillo: Öppnar Cabrillo 3.0-dialogen (förifylld med stationsdata).",
	"    Välj tävlingskategorier (sparas per databas i contest_meta) och skriv .cbr.",
	"  * Synk -> QRZ / Synk <- QRZ: Tvåvägssynk mot QRZ.COM Logbook API.",
	"  * Töm loggbok: Rensar aktiv databas efter dubbel bekräftelse.",
	"",
	"Kommandorad & DXCC-verktyg:",
	"  * ueilogg -l <filnamn> : Öppna eller skapa specifik databas i ~/.ueilogg/.",
	"  * ueilogg --lang <sv|en> / dxcc --lang <sv|en> : Byt språk för en körning.",
	"  * dxcc update / stat / lookup <signal> : Hantera ~/.ueilogg/dxcc.txt.",
	NULL
};

static const char *const help_lines_6_en[] = {
	"The Settings screen (F12) is divided into two columns with clear groups:",
	"  * Navigate with Arrows / Tab / Enter or click directly with the mouse.",
	"  * Left column: My Station, Radio (CAT), Database & Backup, Contest Settings.",
	"  * Right column: QRZ.COM, Appearance & Interface, Import, Export & Log.",
	"  * Save and close with F12 (Esc exits without saving unsaved text fields).",
	"",
	"My Station (~/.ueilogg/station.conf):",
	"  * My Call, Operator Name, QTH, Locator (e.g. JO89VJ) and Timezone.",
	"  * Extended station data: CQ zone, ITU zone, State, District, County, Club & Email.",
	"    Exported in ADIF (MY_CQ_ZONE, MY_ITU_ZONE, MY_STATE, MY_CNTY) and",
	"    prefills Cabrillo 3.0. Call, Locator, State and Club (e.g. SK5LW)",
	"    are automatically uppercased in F12, station.conf & Cabrillo.",
	"  * Automatic zone guessing (fully offline via @E: data in dxcc.txt):",
	"    Empty CQ/ITU zones are filled automatically with a status notice",
	"    from callsign (exact for single-zone entities) and locator for multi-zone",
	"    entities (US/VE/UA/VK etc.), portable abroad or if callsign is empty.",
	"    Manually entered zone values are never overwritten.",
	"  * Automatic backup & checksum: Up to 5 versions are kept on change",
	"    (station.conf.1-.5). External edits trigger a warning with options to",
	"    accept or roll back (R) to the previous backup.",
	"",
	"Database, Backup, Radio & Contest Settings:",
	"  * Database (~/.ueilogg/): Switch or create a .sq3 database (default qsolog.sq3).",
	"    Enter on Active database or Switch database opens the file dialog.",
	"  * Automatic DB backup: A WAL-safe SQLite backup is taken on every start",
	"    with 5 rotated versions (.1-.5). You can also run Backup DB manually here.",
	"  * Radio Control (CAT): Opens CAT/Hamlib settings & live debug window.",
	"  * Contest Settings -> Contest: Opens the contest setup wizard (.contest).",
	"  * Contest Settings -> Multi-op LAN: P2P mesh with separate UDP/TCP ports",
	"    (default UDP 17373 / TCP 17374), NIC/IP binding, forced full sync on",
	"    reconnect ([S] in ● LAN modal), handled/row-color sync (INS is local)",
	"    and automatic STX coordinator with failover.",
	"    NOTE: For sync to work, PIN and DATABASE NAME must match on all",
	"    computers (station callsigns may differ between computers).",
	"    Manual peers (e.g. across VLAN or WSL2/NAT): enter comma-separated",
	"    IP:TCP-port, e.g. '192.168.34.17:17374, 192.168.34.25:17374' (always",
	"    use TCP port 17374 and leave Bind NIC/IP blank). In WSL2 on Win11,",
	"    networkingMode=mirrored in .wslconfig can also enable UDP discovery.",
	"    Protocol version 1 is documented in manual/protocol.tex (make protocol).",
	"",
	"QRZ.COM & Appearance:",
	"  * QRZ.COM: Username, password, API key (masked), Auto lookup",
	"    (Off/Auto/Manual) and Direct log (Off/Automatic/Manual via Ctrl+L).",
	"  * Color themes: 16 themes (UEI theme default) + 19-zone custom theme editor",
	"    (inherits base colors from selected theme; P picks any base preset).",
	"  * Language (LANGUAGE=sv|en): Switches Svenska / English immediately, no restart.",
	"  * Toggles for Auto RST 59/59, Filter log (also Ctrl+E), band filter,",
	"    statistics box, space weather box and mouse. In ring mode Filter log",
	"    searches the entire log, not only visible ring rows.",
	"",
	"Import, Export & Log:",
	"  * Imp. ADIF / Exp. ADIF: Import or export (all, marked or new QSOs).",
	"  * Exp. CSV: Export spreadsheet CSV with UTF-8 BOM (proper UTF-8 in Excel).",
	"  * Exp. Cabrillo: Opens Cabrillo 3.0 dialog (prefilled with station data).",
	"    Select contest categories (saved per DB in contest_meta) and write .cbr.",
	"  * Sync -> QRZ / Sync <- QRZ: Two-way sync with QRZ.COM Logbook API.",
	"  * Clear logbook: Empties the active database after double confirmation.",
	"",
	"Command line & DXCC tool:",
	"  * ueilogg -l <filename> : Open or create a specific database in ~/.ueilogg/.",
	"  * ueilogg --lang <sv|en> / dxcc --lang <sv|en> : Override language for a run.",
	"  * dxcc update / stat / lookup <call> : Manage ~/.ueilogg/dxcc.txt.",
	NULL
};

/* ============================================================================
 *  Flik 7: Rymdväder / Space Weather & HF Conditions
 * ============================================================================ */

static const char *const help_lines_7_sv[] = {
	"Realtidsdata hämtas asynkront i bakgrunden utan fördröjning:",
	"",
	"Geomagnetiskt K-index (K/Kp):",
	"  * 0 - 2 (Grönt):  Lugna geomagnetiska förhållanden. Utmärkta HF-signaler.",
	"  * 3 - 4 (Gult):   Oroliga förhållanden. Risk för fading och dämpning i norr.",
	"  * 5 - 9 (Rött):   Geomagnetisk storm! Kraftig dämpning av HF-vågor och absorption.",
	"",
	"MUF och LUF (Maximal & Lägsta användbara frekvens):",
	"  * MUF anger den högsta frekvens som jonosfären reflekterar.",
	"  * Frekvenser över MUF passerar ut i rymden; frekvenser under LUF dämpas ut.",
	"",
	"DX / NVIS (Bästa band):",
	"  * DX/NVIS visar beräknade optimala amatörband just nu för DX respektive",
	"    lokala/regionala marknära NVIS-förbindelser (t.ex. 15m/80m från hf.avitec.se).",
	"",
	"CME & Solvind:",
	"  * CME (Coronal Mass Ejection): Solstormar som slungas ut mot jorden.",
	"  * Solvindshastighet (km/s): Normalt 300-400 km/s. Vid >500 km/s ökar K-index.",
	"",
	"Aurora / Polarsken:",
	"  * Vid förhöjd aurora-aktivitet uppstår möjlighet till norrskensstuds på 6m och 2m.",
	"",
	"Fönsteranpassning & Inställningar:",
	"  * Rymdvädersrutan visas när fönstret har minst 25 rader (döljs vid < 25).",
	"  * Statistikrutan visas när fönstret har minst 30 rader (döljs vid < 30).",
	"  * Statistikrutan kan även stängas av helt via inställningsmenyn (F12).",
	NULL
};

static const char *const help_lines_7_en[] = {
	"Real-time data is fetched asynchronously in the background without blocking:",
	"",
	"Geomagnetic K-index (K/Kp):",
	"  * 0 - 2 (Green):  Quiet geomagnetic conditions. Excellent HF propagation.",
	"  * 3 - 4 (Yellow): Unsettled conditions. Risk of fading and northern absorption.",
	"  * 5 - 9 (Red):    Geomagnetic storm! Severe HF attenuation and absorption.",
	"",
	"MUF and LUF (Maximum & Lowest Usable Frequency):",
	"  * MUF is the highest frequency reflected by the ionosphere.",
	"  * Frequencies above MUF pass into space; frequencies below LUF are absorbed.",
	"",
	"DX / NVIS (Best bands):",
	"  * DX/NVIS shows estimated optimal amateur bands right now for DX and",
	"    local/regional NVIS contacts (e.g. 15m/80m from hf.avitec.se).",
	"",
	"CME & Solar Wind:",
	"  * CME (Coronal Mass Ejection): Solar storms ejected toward Earth.",
	"  * Solar wind speed (km/s): Normal 300-400 km/s. Above 500 km/s raises K-index.",
	"",
	"Aurora:",
	"  * Elevated aurora activity enables auroral backscatter propagation on 6m and 2m.",
	"",
	"Window sizing & Settings:",
	"  * Space weather box is shown when window height >= 25 rows (hidden at < 25).",
	"  * Statistics box is shown when window height >= 30 rows (hidden at < 30).",
	"  * Both panels can also be disabled completely in Settings (F12).",
	NULL
};

/* ============================================================================
 *  Flik 8: Radiostyrning / Radio Control (CAT / CI-V) via Hamlib
 * ============================================================================ */

static const char *const help_lines_8_sv[] = {
	"Stöder >400 radiomodeller via Hamlib (Icom CI-V, Yaesu CAT, Kenwood, Elecraft",
	"m.fl.) samt rigctld/flrig. Hamlib laddas mjukt via dlopen: saknas libhamlib4",
	"startar UEI-Logg ändå med CAT avstängt. Översta statusraden visar ● CAT",
	"(grön = ansluten, grå = ej ansluten; klick öppnar Radioinställningarna).",
	"",
	"Samtliga inställningar på Radio/CAT-sidan (sparas och appliceras direkt):",
	"  1. Radiostyrning    - Slår på/av bakgrundstråden för CAT/CI-V-kommunikation.",
	"  2. Anslutning       - USB/Seriell (Direkt), Hamlib rigctld (TCP, port 4532)",
	"                        eller flrig (TCP, port 12345) för delning med WSJT-X.",
	"  3. Radiomodell (F3) - Hamlib-modellnummer (default 3073 = Icom IC-7300).",
	"                        Tryck F3 för sökbar lista över alla >400 modeller.",
	"  4. Enhet/Adress (F3)- Serieport (t.ex. /dev/serial/by-id/... el. /dev/ttyUSB0)",
	"                        eller värd:port för TCP. F3 skannar anslutna enheter.",
	"  5. Baudrate         - Modellstandard (Auto) eller fast 1200..115200 baud.",
	"                        Måste matcha radions meny (t.ex. IC-7300 CI-V USB Baud).",
	"  6. Ramformat        - Databitar/paritet/stoppbitar (Auto, 8N1 Icom/Kenwood,",
	"                        8N2 Yaesu/äldre Kenwood, 8E1, 8O1, 7E1).",
	"  7. Handskakning     - Flödesstyrning: Auto, Ingen, RTS/CTS eller XON/XOFF.",
	"  8. DTR / RTS        - Styrlinjer (default OFF/OFF så PTT/CW aldrig nycklas).",
	"                        Välj ON/OFF endast för äldre CI-V-interface med matning.",
	"  9. CI-V-adress      - Icom CI-V-bussadress i hex (t.ex. 94, 94h eller 0x94;",
	"                        tomt = modellstandard). Tolkas alltid hexadecimalt.",
	" 10. Poll / Timeout   - Hur ofta radion läses av: 20 ms (Realtid), 50 ms",
	"                        (Jättesnabb), 100 ms, 250 ms (Standard), 500/1000 ms.",
	" 11. Extra conf       - Avancerade Hamlib nyckel=värde-par (som rigctl -C).",
	" 12. Synka Mode       - Av (endast frekv/band), Smart (bevarar FT8/FT4 samt",
	"                        manuellt angivna LSB/USB/R-SSB i loggen, även vid",
	"                        bandbyte) eller Direkt (skriver alltid över Mode).",
	" 13. QSY vid DX-spot  - På (Endast frekvens) eller Av. Klick/Enter i DX-klustret",
	"                        skickar exakt frekvens till radion utan att ändra Mode.",
	" 14. QSY från form.   - Manuell ändring av frekvens/band/mode i formuläret styr",
	"                        radion (aldrig vid redigering av ett befintligt QSO).",
	" 15. ATU vid bandbyte - Default Av. När På skickas RIG_OP_TUNE automatiskt om",
	"                        ett CAT-frekvensbyte byter band (300 ms paus + omförsök).",
	"",
	"Synkronisering, Trafiksätt & Kortkommandon:",
	"  * Radio -> Logg: Frekvens avrundas alltid strikt till MMMM.KKK (3 decimaler).",
	"    Skriver aldrig över ett befintligt QSO som redigeras.",
	"  * Ctrl+T i inmatningsrutan: Skickar manuellt ATU Tune-kommando (RIG_OP_TUNE).",
	"  * Ctrl+Pilar i inmatningsrutan: Stega ±1 kHz (vänster/höger) eller ±5 kHz (upp/ned).",
	"  * Trafiksätt: LSB/USB/CW/AM/FM/RTTY styrs exakt; SSB väljer LSB <9 MHz",
	"    (utom 60 m som alltid har USB som standard) och USB >=9 MHz. R-SSB vänder.",
	"    I Smart-läge rapporterar radions USB/LSB som SSB, men står LSB, USB eller",
	"    R-SSB redan i Mode-fältet behålls det valet.",
	"  * Robust USB-hotplug: Upptäcker urdragen kabel direkt (● CAT blir grå) och",
	"    återansluter varje sekund med /dev/serial/by-id/-fallback (ttyUSB0->ttyUSB1).",
	"  * Exklusivt CAT-lås mellan instanser: Startas flera UEI-Logg på samma dator",
	"    låser första klienten CAT-resursen (serieport eller samma rigctld/flrig);",
	"    nästa klient visar ● CAT! och tar över automatiskt vid F10, Ctrl+V el. F12 Av.",
	"  * Dynamisk S-meter & TX-effekt: 2-raders S0-S9 + röda +10/+20/+40/+60 dB med",
	"    ofiltrerad realtidsstapel, peak-hold (2 s, 3/6 dB/s), brusgolvsmarkör │",
	"    (lägsta nivå senaste 30 s, skyddad vid TX/ATU) & sifferavläsning i dBm +",
	"    S-enhet (5x medel / peak). Växlar vid TX/PTT till uteffekt i W & dBm (5x",
	"    medelvärde). Styrs i F12 -> S-meter (Av / DX / Contest / Båda).",
	"    Kalibrering i Radio/CAT: 6 eller 3 dB/S samt S9-ref HF (-73 dBm) & VHF (-93 dBm).",
	"",
	"Live-debugruta & Linux serieportsbehörighet (dialout):",
	"  * Debugrutan visar trafik som hexdump (hex + |ASCII|): '>' TX, '<' RX,",
	"    '*' status och '!' fel. F5 återansluter, F6 pausar logg, F7 rensar.",
	"  * För USB/serieportsåtkomst utan root krävs gruppen dialout:",
	"      sudo usermod -aG dialout USERNAME",
	"      newgrp dialout",
	NULL
};

static const char *const help_lines_8_en[] = {
	"Supports >400 radio models via Hamlib (Icom CI-V, Yaesu CAT, Kenwood, Elecraft",
	"etc.) plus rigctld/flrig. Hamlib is soft-loaded via dlopen: if libhamlib4 is",
	"missing, UEI-Logg still starts with CAT off. The top bar shows ● CAT",
	"(green = connected, gray = disconnected; click to open Radio settings).",
	"",
	"All settings on the Radio/CAT page (saved and applied immediately):",
	"  1. Radio Control    - Enables/disables the CAT/CI-V background thread.",
	"  2. Connection       - USB/Serial (Direct), Hamlib rigctld (TCP, port 4532)",
	"                        or flrig (TCP, port 12345) for sharing with WSJT-X.",
	"  3. Radio model (F3) - Hamlib model number (default 3073 = Icom IC-7300).",
	"                        Press F3 for a searchable list of all >400 models.",
	"  4. Device/Addr (F3) - Serial port (e.g. /dev/serial/by-id/... or /dev/ttyUSB0)",
	"                        or host:port for TCP. F3 scans connected devices.",
	"  5. Baud rate        - Model default (Auto) or fixed 1200..115200 baud.",
	"                        Must match the radio menu (e.g. IC-7300 CI-V USB Baud).",
	"  6. Frame format     - Data bits/parity/stop bits (Auto, 8N1 Icom/Kenwood,",
	"                        8N2 Yaesu/older Kenwood, 8E1, 8O1, 7E1).",
	"  7. Handshake        - Flow control: Auto, None, RTS/CTS or XON/XOFF.",
	"  8. DTR / RTS        - Control lines (default OFF/OFF so PTT/CW never keys).",
	"                        Use ON/OFF only for older powered CI-V interfaces.",
	"  9. CI-V address     - Icom CI-V bus address in hex (e.g. 94, 94h or 0x94;",
	"                        empty = model default). Always parsed as hex.",
	" 10. Poll / Timeout   - How often the radio is polled: 20 ms (Realtime), 50 ms",
	"                        (Ultra-fast), 100 ms, 250 ms (Default), 500/1000 ms.",
	" 11. Extra conf       - Advanced Hamlib key=value pairs (like rigctl -C).",
	" 12. Sync Mode        - Off (freq/band only), Smart (preserves FT8/FT4 and",
	"                        manually entered LSB/USB/R-SSB in the log, even on",
	"                        band change) or Direct (always overwrites Mode).",
	" 13. QSY on DX spot   - On (Frequency only) or Off. Click/Enter in DX Cluster",
	"                        sends exact frequency to radio without changing Mode.",
	" 14. QSY from form    - Manual freq/band/mode edits in the form control the",
	"                        radio (never when editing an existing QSO).",
	" 15. ATU on band chg  - Default Off. When On, sends RIG_OP_TUNE automatically",
	"                        when a CAT frequency change switches band (300 ms + retry).",
	"",
	"Synchronization, Modes & Shortcuts:",
	"  * Radio -> Log: Frequency is always rounded strictly to MMMM.KKK (3 decimals).",
	"    Never overwrites an existing QSO currently being edited.",
	"  * Ctrl+T in the input form: Sends manual ATU Tune command (RIG_OP_TUNE).",
	"  * Ctrl+Arrows in the input form: Step ±1 kHz (Left/Right) or ±5 kHz (Up/Down).",
	"  * Modes: LSB/USB/CW/AM/FM/RTTY are set directly; SSB picks LSB <9 MHz",
	"    (except 60 m which always defaults to USB) and USB >=9 MHz. R-SSB reverses.",
	"    In Smart mode, radio USB/LSB reports as SSB, but an explicit LSB, USB or",
	"    R-SSB in the Mode field is preserved.",
	"  * Robust USB hotplug: Detects unplugged cable immediately (● CAT turns gray)",
	"    and reconnects every second with /dev/serial/by-id/ fallback (ttyUSB0->1).",
	"  * Exclusive CAT lock between instances: With multiple UEI-Logg instances on",
	"    one host, the first locks the CAT resource (serial or same rigctld/flrig);",
	"    the next shows ● CAT! and takes over automatically on F10, Ctrl+V or F12 Off.",
	"  * Dynamic S-meter & TX power: 2-row S0-S9 + red +10/+20/+40/+60 dB with",
	"    unfiltered live bar, peak-hold (2 s, 3/6 dB/s), noise-floor marker │",
	"    (lowest level in 30 s, protected during TX/ATU) & numeric dBm + S-unit",
	"    (5x avg / peak). Switches on TX/PTT to output power in W & dBm (5x avg).",
	"    Configured in F12 -> S-meter (Off / DX / Contest / Both).",
	"    Calibration in Radio/CAT: 6 or 3 dB/S and S9 ref HF (-73 dBm) & VHF (-93 dBm).",
	"",
	"Live debug window & Linux serial port permissions (dialout):",
	"  * Debug window shows traffic as hexdump (hex + |ASCII|): '>' TX, '<' RX,",
	"    '*' status and '!' error. F5 reconnects, F6 pauses log, F7 clears.",
	"  * Non-root USB/serial access requires membership in the dialout group:",
	"      sudo usermod -aG dialout USERNAME",
	"      newgrp dialout",
	NULL
};

/* ============================================================================
 *  Flik 9: Contest Mode / Contest Mode & Rule Files
 * ============================================================================ */

static const char *const help_lines_9_sv[] = {
	"Starta eller växla Contest Mode via F12 -> Tävling/Contest:",
	"  * Välj regelfil (.contest), föreslagen databas och ev. portabel override.",
	"  * Tryck E på profilen för att redigera filen i $EDITOR, eller N för ny mall.",
	"  * Växla tillbaka till DX-mode när som helst — all loggdata visas som vanligt.",
	"  * Ctrl+W i inmatningsrutan: Snabbväxla DX-läge <-> Contest-läge direkt (valet",
	"    sparas per databas). Saknas vald profil tas första tillgängliga .contest.",
	"",
	"Färdiga regelfiler (~/.ueilogg/contests/*.contest):",
	"  * am-testen, cq-ww-ssb, cq-ww-cw, nac, sac-ssb, sac-cw, ssa-portabel",
	"  * TEMPLATE.contest fungerar som mall och fusklapp för egna tävlingar.",
	"  * Filerna installeras även systemvitt i <prefix>/share/ueilogg/contests/.",
	"",
	"Live-poäng (urval):",
	"  * CQWW: 0 p eget land, 1 p egen kontinent (2 p inom Nordamerika), 3 p DX.",
	"    Eget land/kontinent slås upp från din signal, CQ-zon och lokator.",
	"  * SAC_SCAND: 0 p Norden, 2 p övriga EU, 3 p DX x DXCC/band. Saknad CQ-zon",
	"    härleds automatiskt via dxcc.txt (och lokator).",
	"",
	"Nyckelord i SENT / RCVD:",
	"  * RST (59/599, valfritt i Mott), NR (automatiskt löpnummer), GRID/LOC (QRB),",
	"    QTH, NAME, CQZ, ITUZ, EXCH (MY_EXCH), LAN, KOMMUN, NOTE.",
	"",
	"Snabbt tävlingsflöde (Signal/Sänt/Mott + Band/Frekv/Mode/Datum/Tid + Not):",
	"  * Space i Signal: Hoppar direkt till Mott (med Auto-fill från tidigare band).",
	"  * Tab / Shift+Tab: Signal -> Sänt -> Mott -> Band -> Frekv -> Mode -> Datum",
	"    -> Tid -> Not; i Sänt placeras markören efter löpnumret (NR).",
	"  * Datum (YYYY-MM-DD) och Tid (HH:MM eller HHMM) kan rättas direkt.",
	"  * När ett fält lämnas normaliseras det: Frekv formateras och sätter Band,",
	"    Mode görs till versaler och uppdaterar RST i Sänt, Datum/Tid formateras,",
	"    och ändrad Frekv/Mode/Band skickas till radion via CAT (QSY från formulär).",
	"  * Backspace i tomt Mott: Hoppar direkt tillbaka till slutet av Signal.",
	"  * Pil V/H: Redigerar inne i fältet (på Band: stegar band). Home/End: början/slut.",
	"  * Överskrivning (OVR) är default i Contest Mode (Insert växlar till INS).",
	"  * Upp-pil (tom Signal): Öppnar senast loggade QSO för snabbkorrigering.",
	"  * Frekvens i Signal (t.ex. 3650 eller 14.215) + Enter: Snabb QSY.",
	"  * Ctrl+R: Växla RUN <-> S&P (S&P rensar Signal vid VFO-flytt >500 Hz).",
	"  * Ogiltigt band/mode varnar med pling och blinkande röd varning.",
	"  * DX-kluster i Contest Mode: DUPE tonas ned, nya multiplikatorer lyser grönt.",
	"  * Loggtabellen visar en Poäng-kolumn längst till höger enligt regelfilen",
	"    (dubbletter visas som DUPE) samt QRB- och responsiv OP-kolumn.",
	"  * Multi-op: Byt operatör med Ctrl+P, klick på OP: eller 'OP <signal>' + Enter.",
	"    Med Multi-op LAN aktivt delas löpnummer (STX) ut centralt med failover.",
	NULL
};

static const char *const help_lines_9_en[] = {
	"Start or switch Contest Mode via F12 -> Contest:",
	"  * Choose rule file (.contest), suggested database and optional portable call.",
	"  * Press E on the profile to edit the file in $EDITOR, or N for a new template.",
	"  * Switch back to DX mode anytime — all logged QSOs remain visible as normal.",
	"  * Ctrl+W in the input form: Quick-toggle DX mode <-> Contest mode directly",
	"    (saved per DB). If no profile is selected, picks the first .contest file.",
	"",
	"Included rule files (~/.ueilogg/contests/*.contest):",
	"  * am-testen, cq-ww-ssb, cq-ww-cw, nac, sac-ssb, sac-cw, ssa-portabel",
	"  * TEMPLATE.contest serves as a template and cheat sheet for custom contests.",
	"  * Files are also installed system-wide in <prefix>/share/ueilogg/contests/.",
	"",
	"Live scoring (selection):",
	"  * CQWW: 0 pts own country, 1 pt own continent (2 pts in NA), 3 pts DX.",
	"    Own country/continent is resolved from your callsign, CQ zone and locator.",
	"  * SAC_SCAND: 0 pts Nordic, 2 pts other EU, 3 pts DX x DXCC/band. Missing CQ",
	"    zone is inferred automatically via dxcc.txt (and locator).",
	"",
	"Keywords in SENT / RCVD:",
	"  * RST (59/599, optional in Rcvd), NR (auto serial number), GRID/LOC (QRB),",
	"    QTH, NAME, CQZ, ITUZ, EXCH (MY_EXCH), LAN, KOMMUN, NOTE.",
	"",
	"Fast contest workflow (Call/Sent/Rcvd + Band/Freq/Mode/Date/Time + Note):",
	"  * Space in Call: Jumps directly to Rcvd (with Auto-fill from earlier bands).",
	"  * Tab / Shift+Tab: Call -> Sent -> Rcvd -> Band -> Freq -> Mode -> Date",
	"    -> Time -> Note; in Sent the cursor is placed after the serial number (NR).",
	"  * Date (YYYY-MM-DD) and Time (HH:MM or HHMM) can be edited directly.",
	"  * Leaving a field normalizes it: Freq formats and sets Band, Mode is",
	"    uppercased and updates RST in Sent, Date/Time are formatted, and changed",
	"    Freq/Mode/Band is sent to the radio via CAT (QSY from form).",
	"  * Backspace in empty Rcvd: Jumps directly back to the end of Call.",
	"  * Left/Right: Edit inside field (on Band: steps band). Home/End: start/end.",
	"  * Overwrite (OVR) is default in Contest Mode (Insert toggles INS).",
	"  * Up arrow (empty Call): Opens the most recent QSO for quick correction.",
	"  * Frequency in Call (e.g. 3650 or 14.215) + Enter: Quick QSY.",
	"  * Ctrl+R: Toggle RUN <-> S&P (S&P clears Call on VFO move >500 Hz).",
	"  * Invalid band/mode warns with a beep and flashing red badge.",
	"  * DX Cluster in Contest Mode: DUPEs are dimmed, new multipliers glow green.",
	"  * The log table shows a Pts column on the far right per the rule file",
	"    (duplicates shown as DUPE) plus QRB and a responsive OP column.",
	"  * Multi-op: Switch operator with Ctrl+P, click OP: or 'OP <call>' + Enter.",
	"    With Multi-op LAN active, serial numbers (STX) are coordinated with failover.",
	NULL
};

/* ============================================================================
 *  Fliktabell och frågefunktioner
 * ============================================================================ */

/**
 * @brief Tvåspråkig hjälpsektion / flik.
 */
typedef struct {
	const char *tab_name[I18N_LANG_COUNT];
	const char *title[I18N_LANG_COUNT];
	const char *const *lines[I18N_LANG_COUNT];
} HelpTopic;

static const HelpTopic HELP_TOPICS[] = {
	{
		{ "[1] Tangenter", "[1] Keys" },
		{ "Globala tangentbordskommandon", "Global Keyboard Shortcuts" },
		{ help_lines_1_sv, help_lines_1_en }
	},
	{
		{ "[2] Inmatning", "[2] Input" },
		{ "QSO-inmatning & Formulärregler", "QSO Input & Form Rules" },
		{ help_lines_2_sv, help_lines_2_en }
	},
	{
		{ "[3] Uppslag", "[3] Lookup" },
		{ "Uppslagsfunktioner & Prioritetsordning", "Lookup Functions & Priority Order" },
		{ help_lines_3_sv, help_lines_3_en }
	},
	{
		{ "[4] Logghantering", "[4] Log" },
		{ "Loggrader, Redigering & Markering", "Log Rows, Editing & Marking" },
		{ help_lines_4_sv, help_lines_4_en }
	},
	{
		{ "[5] DX-Kluster", "[5] DX Cluster" },
		{ "DX-Kluster (DXSpider / W3LPL)", "DX Cluster (DXSpider / W3LPL)" },
		{ help_lines_5_sv, help_lines_5_en }
	},
	{
		{ "[6] Inställningar", "[6] Settings" },
		{ "Konfiguration, Databas, Backup & Export (F12)",
		  "Configuration, Database, Backup & Export (F12)" },
		{ help_lines_6_sv, help_lines_6_en }
	},
	{
		{ "[7] Rymdväder", "[7] Space Wx" },
		{ "Rymdväder & HF-Konditioner (hf.avitec.se)",
		  "Space Weather & HF Conditions (hf.avitec.se)" },
		{ help_lines_7_sv, help_lines_7_en }
	},
	{
		{ "[8] Radio", "[8] Radio" },
		{ "Radiostyrning (CAT / CI-V) via Hamlib (F12 -> Radiostyrning / klick på ● CAT)",
		  "Radio Control (CAT / CI-V) via Hamlib (F12 -> Radio Control / click ● CAT)" },
		{ help_lines_8_sv, help_lines_8_en }
	},
	{
		{ "[9] Contest", "[9] Contest" },
		{ "Contest Mode (Tävlingsläge) & Regelfiler (~/.ueilogg/contests/)",
		  "Contest Mode & Rule Files (~/.ueilogg/contests/)" },
		{ help_lines_9_sv, help_lines_9_en }
	}
};

static const int NUM_HELP_TOPICS = (int)(sizeof(HELP_TOPICS) / sizeof(HELP_TOPICS[0]));

int help_topic_count(void)
{
	return NUM_HELP_TOPICS;
}

const char *help_topic_tab_name(int topic_idx, I18nLang lang)
{
	if (topic_idx < 0 || topic_idx >= NUM_HELP_TOPICS)
		return NULL;
	if ((int)lang < 0 || (int)lang >= I18N_LANG_COUNT)
		return NULL;
	return HELP_TOPICS[topic_idx].tab_name[lang];
}

const char *help_topic_title(int topic_idx, I18nLang lang)
{
	if (topic_idx < 0 || topic_idx >= NUM_HELP_TOPICS)
		return NULL;
	if ((int)lang < 0 || (int)lang >= I18N_LANG_COUNT)
		return NULL;
	return HELP_TOPICS[topic_idx].title[lang];
}

const char *const *help_topic_lines(int topic_idx, I18nLang lang)
{
	if (topic_idx < 0 || topic_idx >= NUM_HELP_TOPICS)
		return NULL;
	if ((int)lang < 0 || (int)lang >= I18N_LANG_COUNT)
		return NULL;
	return HELP_TOPICS[topic_idx].lines[lang];
}

int help_topic_line_count(int topic_idx, I18nLang lang)
{
	const char *const *lines = help_topic_lines(topic_idx, lang);
	if (lines == NULL)
		return 0;
	int count = 0;
	while (lines[count] != NULL)
		count++;
	return count;
}

/* ============================================================================
 *  Interaktiv hjälpdialog (F9)
 * ============================================================================ */

/**
 * @brief Visar och kör den interaktiva hjälpdialogen (F9).
 * @param st Min stations inställningar.
 */
void run_help_modal(const StationSettings *st)
{
	run_help_modal_topic(st, 0);
}

/**
 * @brief Öppnar hjälpdialogen direkt på angiven ämnesflik.
 * @param st Min stations inställningar.
 * @param initial_topic Flikindex att öppna (0..NUM_HELP_TOPICS-1).
 */
void run_help_modal_topic(const StationSettings *st, int initial_topic)
{
	(void)st;
	int current_topic = (initial_topic >= 0 && initial_topic < NUM_HELP_TOPICS) ? initial_topic : 0;
	int scroll_offset = 0;
	curs_set(0);

	while (1) {
		I18nLang lang = i18n_lang();
		erase();
		int dialog_w = COLS - 4;
		if (dialog_w > 86) dialog_w = 86;
		if (dialog_w < 56) dialog_w = 56;
		if (dialog_w > COLS) dialog_w = COLS;

		int dialog_h = LINES - 2;
		if (dialog_h > 26) dialog_h = 26;
		if (dialog_h < 16) dialog_h = 16;
		if (dialog_h > LINES) dialog_h = LINES;

		int top_y = (LINES - dialog_h) / 2;
		int left_x = (COLS - dialog_w) / 2;
		if (top_y < 0) top_y = 0;
		if (left_x < 0) left_x = 0;

		/* Bakgrundsfyllning */
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < dialog_h; ++r) {
			mvhline(top_y + r, left_x, ' ', dialog_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		/* Fönsterram med rubrik (inklusive version och byggdatum) */
		char help_title[128];
		snprintf(help_title, sizeof(help_title),
			 i18n(MSG_HELP_TITLE_LONG), APP_TITLE_STRING, APP_BUILD_DATE);
		if (utf8_display_width(help_title) + 4 > dialog_w) {
			snprintf(help_title, sizeof(help_title),
				 i18n(MSG_HELP_TITLE_SHORT), APP_TITLE_STRING, APP_BUILD_DATE);
		}
		draw_box_with_title(top_y, left_x, dialog_h, dialog_w, help_title, 1);

		/* Tvåradig flikrad så att alla 9 flikar alltid är synliga och klickbara */
		int tab_y1 = top_y + 1;
		int tab_y2 = top_y + 2;
		int tab_row[NUM_HELP_TOPICS];
		int tab_x1[NUM_HELP_TOPICS];
		int tab_x2[NUM_HELP_TOPICS];
		int cur_ty = tab_y1;
		int cur_tx = left_x + 2;
		int max_tx = left_x + dialog_w - 2;
		for (int t = 0; t < NUM_HELP_TOPICS; ++t) {
			const char *tname = help_topic_tab_name(t, lang);
			if (tname == NULL)
				tname = help_topic_tab_name(t, I18N_SV);
			int tlen = utf8_display_width(tname);
			if (cur_tx + tlen + 2 > max_tx && cur_ty == tab_y1) {
				cur_ty = tab_y2;
				cur_tx = left_x + 2;
			}
			if (cur_tx + tlen + 2 <= max_tx) {
				tab_row[t] = cur_ty;
				tab_x1[t] = cur_tx;
				tab_x2[t] = cur_tx + tlen + 1;
				if (t == current_topic) {
					attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
					mvprintw(cur_ty, cur_tx, " %s ", tname);
					attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_FIELD_INACTIVE));
					mvprintw(cur_ty, cur_tx, " %s ", tname);
					attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
				}
			} else {
				tab_row[t] = -1;
				tab_x1[t] = -1;
				tab_x2[t] = -1;
			}
			cur_tx += tlen + 3;
		}

		/* Avgränsningslinje under flikarna */
		int sep_y = top_y + 3;
		attron(COLOR_PAIR(CP_BORDER));
		mvhline(sep_y, left_x + 1, ACS_HLINE, dialog_w - 2);
		attroff(COLOR_PAIR(CP_BORDER));

		/* Avsnittets underrubrik */
		const char *topic_title = help_topic_title(current_topic, lang);
		if (topic_title == NULL)
			topic_title = help_topic_title(current_topic, I18N_SV);
		char title_clip[128];
		utf8_pad_or_clip(title_clip, sizeof(title_clip), topic_title, dialog_w - 6, 0);
		attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		mvprintw(sep_y + 1, left_x + 3, "%s", title_clip);
		attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

		/* Textinnehåll (räkna rader dynamiskt till NULL-sentinel) */
		int avail_text_rows = dialog_h - 8;
		if (avail_text_rows < 1) avail_text_rows = 1;

		const char *const *lines = help_topic_lines(current_topic, lang);
		int total_lines = help_topic_line_count(current_topic, lang);
		if (lines == NULL || total_lines == 0) {
			lines = help_topic_lines(current_topic, I18N_SV);
			total_lines = help_topic_line_count(current_topic, I18N_SV);
		}

		if (scroll_offset + avail_text_rows > total_lines) {
			scroll_offset = total_lines - avail_text_rows;
		}
		if (scroll_offset < 0) scroll_offset = 0;

		for (int i = 0; i < avail_text_rows; ++i) {
			int line_idx = scroll_offset + i;
			int row_y = sep_y + 2 + i;
			if (line_idx < total_lines && lines[line_idx] != NULL) {
				const char *line = lines[line_idx];
				char line_clip[256];
				utf8_pad_or_clip(line_clip, sizeof(line_clip), line, dialog_w - 6, 0);
				if (line[0] != '\0' && (line[0] != ' ' && line[0] != '*')) {
					attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
					mvprintw(row_y, left_x + 3, "%s", line_clip);
					attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_LOG_ROW));
					mvprintw(row_y, left_x + 3, "%s", line_clip);
					attroff(COLOR_PAIR(CP_LOG_ROW));
				}
			}
		}

		/* Avgränsningslinje över bottenraden */
		int bot_line_y = top_y + dialog_h - 3;
		attron(COLOR_PAIR(CP_BORDER));
		mvhline(bot_line_y, left_x + 1, ACS_HLINE, dialog_w - 2);
		attroff(COLOR_PAIR(CP_BORDER));

		/* Navigeringsinstruktioner längst ned (UTF-8-klippt så den ej krockar med [100%]) */
		int footer_w = dialog_w - 16;
		if (footer_w < 10) footer_w = 10;
		char footer_clip[128];
		utf8_pad_or_clip(footer_clip, sizeof(footer_clip),
				 i18n(MSG_HELP_FOOTER), footer_w, 0);
		attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
		mvprintw(bot_line_y + 1, left_x + 3, "%s", footer_clip);
		attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);

		/* Rullningsindikator om innehållet är längre än fönstret */
		if (total_lines > avail_text_rows) {
			int pct = (int)((double)(scroll_offset + avail_text_rows) / (double)total_lines * 100.0);
			if (pct > 100) pct = 100;
			attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
			mvprintw(bot_line_y + 1, left_x + dialog_w - 12, "[%3d%%]", pct);
			attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		}

		refresh();

		wint_t wch = 0;
		int ires = tui_poll_get_wch(-1, &wch);
		int ch = (ires == ERR) ? ERR : ((ires == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					if (scroll_offset > 0) scroll_offset -= 3;
					if (scroll_offset < 0) scroll_offset = 0;
					continue;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					scroll_offset += 3;
					if (scroll_offset + avail_text_rows > total_lines) {
						scroll_offset = total_lines - avail_text_rows;
					}
					if (scroll_offset < 0) scroll_offset = 0;
					continue;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y == tab_y1 || mev.y == tab_y2) {
						for (int t = 0; t < NUM_HELP_TOPICS; ++t) {
							if (mev.y == tab_row[t] && mev.x >= tab_x1[t] && mev.x <= tab_x2[t]) {
								current_topic = t;
								scroll_offset = 0;
								break;
							}
						}
						continue;
					} else if (mev.y < top_y || mev.y >= top_y + dialog_h ||
						   mev.x < left_x || mev.x >= left_x + dialog_w) {
						ch = 27;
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
			curs_set(1);
			break;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			curs_set(1);
			break;
		} else if (ch == 27 || ch == KEY_F(9) || ch == 'q' || ch == 'Q' || ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
			curs_set(1);
			break;
		} else if (ch >= '1' && ch <= '0' + NUM_HELP_TOPICS) {
			current_topic = ch - '1';
			scroll_offset = 0;
		} else if (ch == KEY_LEFT || ch == KEY_BTAB) {
			current_topic = (current_topic + NUM_HELP_TOPICS - 1) % NUM_HELP_TOPICS;
			scroll_offset = 0;
		} else if (ch == KEY_RIGHT || ch == '\t') {
			current_topic = (current_topic + 1) % NUM_HELP_TOPICS;
			scroll_offset = 0;
		} else if (ch == KEY_UP) {
			if (scroll_offset > 0) scroll_offset--;
		} else if (ch == KEY_DOWN) {
			if (scroll_offset + avail_text_rows < total_lines) scroll_offset++;
		} else if (ch == KEY_PPAGE) {
			scroll_offset -= avail_text_rows;
			if (scroll_offset < 0) scroll_offset = 0;
		} else if (ch == KEY_NPAGE) {
			scroll_offset += avail_text_rows;
			if (scroll_offset + avail_text_rows > total_lines) {
				scroll_offset = total_lines - avail_text_rows;
			}
			if (scroll_offset < 0) scroll_offset = 0;
		} else if (ch == KEY_HOME) {
			scroll_offset = 0;
		} else if (ch == KEY_END) {
			scroll_offset = total_lines - avail_text_rows;
			if (scroll_offset < 0) scroll_offset = 0;
		}
	}
}
