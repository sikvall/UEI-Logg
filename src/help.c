/**
 * @file help.c
 * @brief Implementering av den interaktiva hjälpdialogen (F9) i UEI-Logg.
 *
 * Visar omfattande hjälp indelad i nio informativa flikar:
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
#include "tui.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curses.h>

/**
 * @brief Hjälpsektion / flik.
 */
typedef struct {
	const char *tab_name;
	const char *title;
	const char *lines[72];
	int line_count;
} HelpTopic;

static const HelpTopic HELP_TOPICS[] = {
	{
		"[1] Tangenter",
		"Globala tangentbordskommandon",
		{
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
		},
		37
	},
	{
		"[2] Inmatning",
		"QSO-inmatning & Formulärregler",
		{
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
		},
		41
	},
	{
		"[3] Uppslag",
		"Uppslagsfunktioner & Prioritetsordning",
		{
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
		},
		22
	},
	{
		"[4] Logghantering",
		"Loggrader, Redigering & Markering",
		{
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
		},
		42
	},
	{
		"[5] DX-Kluster",
		"DX-Kluster (DXSpider / W3LPL)",
		{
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
		},
		32
	},
	{
		"[6] Inställningar",
		"Konfiguration, Databas, Backup & Export (F12)",
		{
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
			"  * dxcc update / stat / lookup <signal> : Hantera ~/.ueilogg/dxcc.txt.",
			NULL
		},
		60
	},
	{
		"[7] Rymdväder",
		"Rymdväder & HF-Konditioner (hf.avitec.se)",
		{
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
		},
		26
	},
	{
		"[8] Radio",
		"Radiostyrning (CAT / CI-V) via Hamlib (F12 -> Radiostyrning / klick på ● CAT)",
		{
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
		},
		62
	},
	{
		"[9] Contest",
		"Contest Mode (Tävlingsläge) & Regelfiler (~/.ueilogg/contests/)",
		{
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
		},
		42
	}
};

static const int NUM_HELP_TOPICS = (int)(sizeof(HELP_TOPICS) / sizeof(HELP_TOPICS[0]));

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
			 "Hjälp & Dokumentation (F9) – %s (%s)", APP_TITLE_STRING, APP_BUILD_DATE);
		if (utf8_display_width(help_title) + 4 > dialog_w) {
			snprintf(help_title, sizeof(help_title),
				 "Hjälp (F9) – %s (%s)", APP_TITLE_STRING, APP_BUILD_DATE);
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
			const char *tname = HELP_TOPICS[t].tab_name;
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
		char title_clip[128];
		utf8_pad_or_clip(title_clip, sizeof(title_clip), HELP_TOPICS[current_topic].title, dialog_w - 6, 0);
		attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		mvprintw(sep_y + 1, left_x + 3, "%s", title_clip);
		attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

		/* Textinnehåll (räkna rader dynamiskt till NULL-sentinel) */
		int avail_text_rows = dialog_h - 8;
		if (avail_text_rows < 1) avail_text_rows = 1;

		const HelpTopic *topic = &HELP_TOPICS[current_topic];
		int total_lines = 0;
		while (topic->lines[total_lines] != NULL) {
			total_lines++;
		}

		if (scroll_offset + avail_text_rows > total_lines) {
			scroll_offset = total_lines - avail_text_rows;
		}
		if (scroll_offset < 0) scroll_offset = 0;

		for (int i = 0; i < avail_text_rows; ++i) {
			int line_idx = scroll_offset + i;
			int row_y = sep_y + 2 + i;
			if (line_idx < total_lines && topic->lines[line_idx] != NULL) {
				const char *line = topic->lines[line_idx];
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
				 "1-9 / Pilar V-H: Byt flik   U-N / PgUp-Dn: Rulla   Esc: Stäng",
				 footer_w, 0);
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
