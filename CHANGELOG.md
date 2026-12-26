# Ändringslogg (Changelog)

Här listas de viktigaste nyheterna och förbättringarna i **UEI-Logg**.

## [1.7.2] - 2026-12-26

### Buggfixar
- **● CAT under anslutning**: Pluppen är gul medan CAT försöker ansluta och blir grön först när radion svarar.

## [1.7.1] - 2026-12-25

### Nyheter
- **Lokal spotting (`Ctrl+N`)**:
  - Samma vänsterruta som DX-klustret. Läget döljer klustret utan att ändra klusterinställningen. `F1` slår av lokal spotting och slår på klustret.
  - `Ctrl+S` spottar lokalt och delar spotten över LAN till alla anslutna klienter. Spotten går aldrig till ett riktigt DX-kluster.
  - I DX-läge syns en spot tills stationen körs på samma band efter spotten, även om den redan finns i loggen. En redan körd station på samma band visas grå. På annat band visas spotten som vanligt. I Contest Mode ligger spotten kvar och färgas DUPE enligt tävlingsregeln, samma som klustret. Nya spots framhävs i 3 minuter och får därefter temats normala färg. Efter 30 minuter försvinner spotten även om stationen inte loggats.
  - Valet sparas som `SHOW_LOCAL_SPOT` i `station.conf`. LAN-utbytet använder `LOCAL_SPOT` på `PROTO=1`.
- **Grålinje i rymdvädersrutan**:
  - Tredje dataraden visar lokal solinfo från operatörens lokator och UTC: tillstånd (`Dag`, `GL150`, `GL300`, `Natt`), tid kvar, solhöjd samt soluppgång och solnedgång.
  - Grålinje är när D-skiktet på 80 km är mörkt medan F-skiktet på 150–300 km är belyst. `GL300` är grön, `GL150` gul, dag och natt neutrala. Soluppgång och solnedgång är markens tider och styr inte läget.
  - Rutan är 5 rader, visas från 26 terminalrader och syns även i Contest Mode. Solraden räknas lokalt även utan hämtning från `hf.avitec.se` och uppdateras varje UTC-minut.
- **Fler gränssnittsspråk**:
  - Gränssnittet, CLI (`ueilogg`/`dxcc`) och `F9`-hjälpen finns nu även på finska (`fi`/`Suomi`), esperanto (`eo`/`Esperanto`), danska (`da`/`Dansk`), norska (`no`/`Norsk`), spanska (`es`/`Español`), franska (`fr`/`Français`) och tyska (`de`/`Deutsch`).
  - Språkval i `F12` cyklar `Svenska` → `English` → `Suomi` → `Esperanto` → `Dansk` → `Norsk` → `Español` → `Français` → `Deutsch`. Sparas som `LANGUAGE=sv|en|fi|eo|da|no|es|fr|de`. `--lang` godtar samma koder.
  - Visade DXCC-landnamn är svenska på svenska och engelska på övriga språk. Lagrade QSO och ADIF är oförändrade.
  - Bekräftelsedialoger godtar `K`/`k` (Kyllä), `E`/`e` (Ei), `S`/`s` (Sí) och `O`/`o` (Oui). Esperanto, danska, norska och tyska använder `J`/`N`.

### Buggfixar
- **● CLU vid LAN-övertagande**: En ny koordinator som redan ser en handskakad granne väntar bara handoff-tiden, omkring 3 s, innan telnet. Följarens prick går därför tillbaka till gult utan att ligga grå i hela discover-fönstret.
- **Uppstart och ADIF-import** behåller giltiga QSO i samma minut och bevarar LAN-tombstones.
- **Logg, QRZ och databasfel** rapporteras i stället för att tystas. QRZ-radering följer bekräftade LOGID. Uppladdning utan LOGID markeras inte som hanterad.
- **Contest, CAT och F12** sparar bara det som ändrats, använder tävlingslokatorn och visar fel när sparning eller QSY misslyckas.
- **TUI vid 80 kolumner** behåller namn och QTH även med spotrutan, visar contest-datum och håller contest-raden innanför ramen.
- **Lokal spotting, grålinje, rymdväder och F9** tar bort DX-spot efter QSO i samma minut, räknar ned grålinjen även när D80 inte tänds, färgar K-index som hjälpen och visar hämtningstiden i UTC. Långa F9-rader bryts i stället för att klippas.
- **Inmatningsrutans etiketter** följer språkets längd. Tyska `Rufzeichen` och andra långa etiketter stannar innanför ramen. Franska kommentaretiketten är `Comment.`.
- **Uppgång och nedgång** i rymdvädersrutan visas på aktivt språk.
- **Lokal spotting i Contest Mode** behåller en spot även om stationen körts på ett annat band. DUPE färgas enligt tävlingsregeln.
- **Finska vid 80 kolumner** behåller DXCC-fältets bredd. Datumetiketten är `Pvm`.
- **Långa fältvärden** i namn, QTH och DXCC visar början av texten när fältet saknar fokus.
- **Lokal spotting i DX-läge** visar en station som spottas igen tills den körs på samma band efter spotten eller 30 minuter har gått. Redan körd på samma band visas grå. På annat band visas spotten.
- **`F1` i bottenlisten** visar klusteretiketten när lokal spotting är på.
- **Databasbyte** tömmer den lokala spottinglistan.
- **SQLite-filen** skrivs inte över med ADIF när databasen är stängd. Reservskrivning går till `.adi`. `db_open` vägrar en befintlig fil som inte är SQLite och lämnar den orörd.

### Ändrat
- **Kodstädning**: Oanvända includes, den oanvända dubblettkontrollen `qso_is_duplicate` och den parallella temanamns-tabellen `THEME_NAMES` är borttagna. Temanamn kommer från `theme_display_name()`. Föråldrade kommentarer och projektdokumentation är rättade.
- **Contest-DUPE**: Saknas `DUPE` i regelfilen krävs samma signal, mode och band. `BAND` och `ONCE` styrs fortfarande från `.contest`-filen.
- **Bughunt**: Bekräftade fel från `PLAN.md` avsnitt 2 är åtgärdade. Kvarvarande enkla förbättringar ligger i avsnitt 4.
- **Radering av loggrad** görs med `Del` i loggläget. `F8` är ledigt.
- **Rymdvädersrutans kolumner** följer fönsterbredden. Första kolumnen ligger till vänster, höger kolumn följer högerkanten och de övriga fördelas däremellan.
- **Språkfilerna** ligger i `src/lang/`: `i18n_strings.def` och `i18n_helptext.def`. `src/i18n.c` och `src/help.c` behåller koden.
- **Rymdväder via JSON-API (`hf.avitec.se/api/all`)**:
  - Rymdvädermodulen ([src/space_weather.c](src/space_weather.c)) har byggts om från HTML-skrapning till att hämta strukturerad JSON direkt från `https://hf.avitec.se/api/all`.
  - Infört en egen lättviktig, beroendefri RFC 8259 JSON-navigerare som validerar `"ok": true` och läser `k`, `muf`, `luf`, `cme`, `flare` (fallback `xray`), `wind`, `aurora-gw` samt rankade DX/NVIS-band ur `advice`.
  - Uppdaterat enhetstesterna i `tests/test_main.c` till `parse_space_weather_json()` inkl. kontroll av felsvar, `null`-värden och fallbacks.

### Tester
- Katalog, `LANGUAGE`, `--lang`, DXCC-visning, bottenlist och `F9`-hjälp täcker nu även finska, esperanto, danska, norska, spanska, franska och tyska.
- Grålinjeberäkning, skiktgränser, soluppgång/solnedgång, polarfall, tid kvar, minutuppdatering, contest-layout, kolumnfördelning i rymdvädersrutan och inmatningsetiketter.
- Lokal spotting: sortering, bandfilter, 3 minuters highlight, borttagning när stationen körs på samma band efter spotten, kvarvarande spot när stationen redan körts tidigare, gråning på samma band, visning på annat band, Contest-spot på annat band, 30 minuters livstid, LAN utan vidaresändning, `LOCAL_SPOT`-rundtur, `SHOW_LOCAL_SPOT`, `F1`-etikett, databasbyte och finsk DXCC-bredd.
- Buggfixpasset lägger till kontroller för ADIF-heltal i kHz, DX-lokalspot i samma UTC-minut, Cabrillo med blandad logg och loggkolumner vid 80 kolumner med spotruta.
- Contest-DUPE: saknad `DUPE` ger `BAND_MODE`, och `DUPE=BAND` i filen jämför bara signal och band.
- SQLite-skydd: ADIF-skrivning vägrar `.sq3`, reservsökvägen blir `.adi`, `db_open` lämnar en icke-SQLite-fil orörd, och import med stängd databas skriver `.adi`.
- Telnet-väntan: 8 s ensam på LAN, 3 s när en granne redan syns (totalt **351 tester**).

## [1.7.0] - 2026-12-24

### Nyheter & ändrat
- **Flerspråkigt stöd (svenska och engelska)**:
  - Ny trådsäker språkmodul (`i18n`) med X-makrokatalog, formatsträngsparitet och fallback till svenska.
  - Språkval i `F12` (*Utseende & Gränssnitt* → *Språk*, byter språk direkt utan omstart, sparas som `LANGUAGE=sv|en` i `station.conf`) samt kommandoradsflagga `--lang <sv|en>` på `ueilogg` och `dxcc`.
  - Engelskt och svenskt visningsnamn för DXCC-länder (lagrade QSO-poster och ADIF behåller oförändrade värden).
  - Hela gränssnittet (huvud-TUI, bottenlist, F12, statistikvy/Markdown, CSV-rubrik, dialoger, statusrader, logg, contest, CLI, trådade bakgrundstjänster för QRZ/CAT/LAN-synk samt alla 9 flikar i onlinehjälpen `F9`) stöder nu svenska och engelska.
  - Svensk och engelsk dokumentation: `README.md`, `README.en.md`, användarmanualer (`manual/UEI-Logg-manual-sv.pdf` & `manual/UEI-Logg-manual-en.pdf`), mansidor enligt Unix-konvention (`man1/` engelska, `sv/man1/` svenska), lokaliserad `packaging/ueilogg.desktop` samt tvåspråkig onlinehjälp (`F9`).

### Buggfixar
- **Bughunt och stabilitetsfixar (Prio 1–3)**:
  - **Trådsäkerhet & LAN-synk**: Åtgärdat datarace i `format_quj_display()`, tömning av `POLLIN` före `POLLHUP`, koordinatorcheck på `SERIAL_REQ` och `CLUSTER_SPOT`, icke-blockerande DNS-uppslag utanför `node->mu`, `CLOCK_MONOTONIC` för STX-väntan, LAN-broadcast vid batch-QRZ (`Ctrl+L`) och äldre QSO, samt dubblettuppdatering och STX-parsning i SQLite.
  - **Gränssnitt, modaler & inmatning**: `tui_poll_get_wch()` i portskannern, `F9`/`F10`/`Ctrl+Q` i Cabrillo- och radiomodaler, UTF-8-säker klippning i temaeditorn/contest/modaler, bevarat `[RING]` vid bandval, Display Mode-synk vid `Ctrl+V`, horisontell scroll i contestfält samt åtgärdade kvarvarande oöversatta strängar (CAT-debug, modellnamn, databasfel, exportfilnamn) och `dxcc lookup`-paritet på portabelsignaler.
  - **Kodstädning**: Rensat oanvända funktioner, write-only-fält, döda kodgrenar och `-Wlogical-op`-varningar.

### Tester
- Nya automatiserade tester för `i18n`-katalog, formatsträngsparitet, `LANGUAGE`-persistering, `--lang`, lokaliserade DXCC-namn, tvåspråkig bottenlist och `F9`-hjälp (totalt **296 tester**).

## [1.6.2] - 2026-12-24

### Buggfixar
- **DX-kluster vid uppstart med LAN-synk**: Klustret väntar nu ut LAN-upptäckten (8 s) innan första telnet-inloggningen, noder skickar sin klusterstatus direkt efter LAN-handskakning så att klustret inte fastnar i *Byter...*, och klusterstatus från icke-koordinatorer ignoreras.

### Tester
- Nytt test för klustrets uppstartsfördröjning mot LAN-upptäckten (totalt **279 tester**).

## [1.6.1] - 2026-12-24

### Nyheter
- **Delat DX-kluster på Multi-op LAN**: DXSpider tillåter en inloggning per anropssignal. Med LAN-synken på håller koordinatorn telnet-sessionen. Övriga noder visar samma spots. En tom panel säger *Via LAN*, och *Byter...* medan koordinatorn byts. `Ctrl+S` går via koordinatorn. Saknar koordinatorn stödet behåller varje nod sin egen inloggning. Protokollet stannar på version 1. En nod från 1.6.0 ignorerar klusterraderna och synkar loggen som förut. Har den panelen på öppnar den fortfarande egen telnet.

### Förbättringar
- **Filtrera logg (`Ctrl+E`)**: Växlar samma På/Av som `F12` → *Filtrera logg* och sparar valet. I DX-läge visas bara loggrader som matchar signalen i formuläret. `Ctrl+F` är redan sökning (`F3`).
- **Ringläge och signalfilter**: När en signal skrivs in med *Filtrera logg* på söks hela loggen, även QSO som ringläget annars döljer. `F3`-sökning gäller fortfarande bara ringens synliga rader.
- **Bottenlist utan nedtryckt `Ctrl`**: Inmatningsläget visar `^W`, `^G`, `^A`, `^P` och `^V` (Contest eller DX-läge, Ring, Statistik, Operatör, Visning) på samma rad som `Enter`/`Esc` och `F1`–`F12` när kolumnerna räcker, och på en andra rad när terminalen är smalare. Logghöjden följer radantalet. Logg, kluster, Display Mode och dialoger stannar på en rad. Etiketter komprimeras, lägst prioriterade knappar gallras i smala terminaler, och visade knappar är klickbara. Beteendet är detsamma på Wayland, Xorg, SSH och WSL.
- **Ringläge (`Ctrl+G`)**: Kolumnen `#` börjar på 1 för de synliga raderna (äldsta synliga raden är #1), oavsett hur många QSO som finns i den bakomliggande loggen. Nästa `Ctrl+G` visar hela loggen och numrerar mot hela loggen igen. Samma nummer används i redigeringsmärket och statusraden.
- **Klusterindikator (`● CLU`)**: Topplisten visar klustrets läge bredvid `● CAT` och `● LAN`. Grön prick betyder egen telnet, gul att spots kommer via LAN från en annan nod och grå att klustret inte är anslutet. Klick togglar klusterrutan.

### Tester
- Nya tester för en eller två bottenrader (13/9/15 loggrader vid bred terminal och 24 rader, 12/8 vid 80 kolumner, Ctrl-kommandona på rad 2 vid 60 och 80 kolumner) samt ringlägets omnumrering.
- Delat DX-kluster över LAN: CAPS-token, meddelanderundtur, vem som håller telnet, eko av egen spot och att en spot från LAN inte skickas vidare.
- `Ctrl+E` / `filter_log`: auto-filtret följer inställningen, sökfältet går före och Contest-läge lämnar loggen ofiltrerad. Bottenlisten visar `^E` i DX-inmatning.
- Ringläge: signalfiltret hittar tidigare QSO i hela loggen, medan `F3` fortfarande bara ser ringens rader.
- `● CLU`: klickytan träffas, och länkstatus skiljer LAN-följning från nere och övertagande (totalt **278 tester**).

## [1.6.0] - 2026-12-16

### Nyheter
- **Protokollbeskrivning för Multi-op LAN**: `manual/protocol.tex` beskriver protokollversion 1: UDP-upptäckt, TCP-session, synk, konfliktlösning, löpnummerkoordinator och exempel på tråden. Byggs med `make protocol`.
- **Databasbyte via fildialog**: `F12` → *Aktiv databas* och *Byt databas* öppnar den befintliga fildialogen i `~/.ueilogg/` (filter `.sq3`). Välj en befintlig fil eller skriv ett nytt namn. Filer utanför `~/.ueilogg/` avvisas.
- **Operatörssignal (`OPERATOR`)**: Skiljer på stationssignal och aktiv operatör. Byt operatör i realtid via `Ctrl+P`, klick i topplisten eller `OP <signal>` i signal-fältet — med egen `OP`-kolumn i loggen samt stöd i ADIF, CSV, Cabrillo 3.0, QRZ och statistikvyn (`Ctrl+A`).
- **Multi-op LAN-synk (P2P-mesh)**: Realtidssynk av QSO, hanterad-status och radfärger mellan flera datorer på lokalt nätverk (`F12` → *Tävlingsinställningar* → *Multi-op LAN*) med automatisk UDP-upptäckt, manuella peers (för subnät/VLAN och WSL2), delad PIN, forcerad fullsynk vid återanslutning (`[S]` i `● LAN`-modalen) samt automatisk löpnummer-koordinator med failover och RUN/S&P-bokning i Contest Mode.
- **Display Mode (`-d` / `--display` & `Ctrl+V`)**: Skrivskyddat visningsläge för en LAN-ansluten skärm utan DX-kluster eller inmatningsruta. Visar statistik (DX eller Contest), logglistan med **1 minuts highlight på nyanlända QSO**, en infälld ruta **I luften** nere till höger med anslutna peers **OP** och **band**, samt rymdväder längst ned, och följer automatiskt aktivt Contest Mode över LAN.
- **Ringläge (`Ctrl+G`)**: Sessionsvy för en amatörradio-ring. Döljer loggrader som redan var hanterade när läget slogs på. Rader som var Ny och QSO som loggas därefter visas. Avstängning visar hela loggen igen. Inget raderas och läget sparas inte. Topplisten visar `[RING]`.
- **Kontextkänslig och `Ctrl`-styrd bottenrad**: Den enradiga hjälpraden längst ned visar normalt primära åtgärder (`Enter`/`Esc`), `F1`–`F12` och radverktyg, men växlar omedelbart till att visa samtliga knappar bundna till `Ctrl` (`^W`, `^R`, `^P`, `^L`, `^G`, `^A`, `^V`, `^K`, `^B`, `^S`, `^T`, `^Pilar`, `^D`, `^F`, `^O`, `^Q`) så fort `Ctrl` trycks ned — med stöd både i X11-terminaler (`dlopen` av `libX11`) och i icke-X Linux-konsolläge (`TIOCLINUX` VT / `evdev`), stegvis etikettkomprimering, prioritetsgallring i smala terminaler och fullt musklickstöd.
- **QRZ.COM-radering vid `F8`**: Raderar nu även på QRZ.COM (med bekräftelse och val `[L]` för enbart lokalt) i både *Automatisk* och *Manuell* direktloggning.

### Buggfixar
- **F5-uppslag**: Manuellt uppslag med `F5` kontrollerar nu QRZ.COM först (om aktivt och inloggning finns) och faller annars – samt vid utebliven QRZ-träff – automatiskt tillbaka på tidigare loggrader.
- **QRZ-synk av ohanterade**: Synken skriver bara de QSO som faktiskt laddades upp. Redan hanterade rader behåller revision, tidsstämpel och ursprung.
- **LAN-synk & flera instanser på samma maskin**: Varje körande instans får nu ett eget slot-låst nod-ID i `~/.ueilogg/` i stället för att dela `net_node_id` via databasfilen, med symmetrisk deduplicering vid dubbeluppringning och realtidsuppdatering (inkl. `PRAGMA data_version`) mot delad `.sq3`-fil. Två eller fler instanser på samma dator (t.ex. huvudklient + extra `ueilogg -d` viewer) håller därmed stabil LAN-koppling utan frånkopplingsloop. Automatiskt dubblettskydd och strikt kronologisk ordning vid sammanslagning av befintliga loggböcker, samt tydliga varningar vid olika databasnamn eller fel PIN.
- **Exklusivt CAT-lås mellan lokala instanser**: Förhindrar serieports- och QSY-krockar när flera `ueilogg`-fönster startas på samma dator mot samma radio (USB/serieport inkl. symlänkar/`by-id` samt samma `rigctld`/`flrig`-adress). Den första klienten tar ett kraschsäkert kärnlås (`flock`) i `~/.ueilogg/locks/`, medan övriga klienter väntar passivt utan att röra porten (`● CAT!` + ägar-PID i statusraden) och tar över automatiskt när aktiv klient avslutas (`F10`), går till Display Mode (`Ctrl+V`) eller slår av CAT i `F12`.
- **Gränssnitt**: Bredare QSO-nummerkolumn (`#`, upp till 99 999 QSO), rättade 256-färgskoder för *Turbo Pascal*-temat, förbättrad kontrast på `● CAT`/`● LAN`-indikatorerna samt fix i färgprofilseditorn så att valt färgschemas grundfärger alltid följer med in i editorn med läsbarhetsskydd och förhandsgranskning från `80×24`.

### Tester
- Nya automatiserade tester för `OPERATOR`, Multi-op LAN-synk (inkl. 3-nods loopback, failover och flera samtidiga instanser/viewer på samma maskin), exklusivt CAT-lås och automatisk övertagning mellan instanser, Display Mode, ringlägets loggfilter, enradig kontext- och `Ctrl`-styrd knapplist, temaarv/läsbarhet i färgprofilseditorn samt `F5`-uppslag mot QRZ och tidigare loggrader (totalt **269 tester**).

## [1.5.3] - 2026-12-14

### Nyheter
- **S-enheter bakom dBm-avläsningen & 5x medelvärde på sifferavläsningen**: S-meterns sifferavläsning på rad 1 visar nu ett 5-punkters glidande medelvärde i dBm följt av S-enhet (t.ex. `-73 dBm S9`), medan visaren (stapeln `█`/`░`) och peak-hold (`┃` + rad 2, t.ex. `-61 dBm S9+12`) fortsatt arbetar helt i ofiltrerad realtid. S-enheten följer vald kalibrering (`3` eller `6 dB/S`), och i smala terminaler krymper texten automatiskt till kompakt form och till sist enbart dBm.
- **Brusgolvsmarkör**: En tunn markör (`│`) i S-meterstapeln söker alltid den lägsta uppmätta nivån under de senaste **30 sekunderna** (ett minvärde per sekund, så bruset hittas även under pågående trafik). S0-avläsningar (tyst mottagare under TX/ATU) räknas aldrig in, och inmatningen pausas 2 s efter PTT, 4 s efter ATU-tune och 1,5 s efter tyst mottagare så att markören inte fastnar på S0 efter sändning. Brusgolvet nollställs tillsammans med peak-hold vid QSY > 5 kHz och ny anslutning.
- **dBm vid sändning**: TX-uteffektsmätaren visar nu även uteffekten i dBm, t.ex. `TX 100 W 50 dBm` med PEP-värdet rakt under. Om radion bara lämnar relativ effekt (`%`) visas ingen dBm.

### Buggfixar
- **Stabilitet, CAT & TUI**: Åtgärdade ett antal buggar inom QRB-trådsäkerhet, QRZ-inloggning och `F5`-uppslag, CAT/PTT-hantering och modellnamn vid anslutning, mätarformatering, radioinställningar vid låg terminalhöjd, DX-klusterutkö, ADIF-import (`PSK31`/`PSK63` samt dubblettkontroll), DXCC-prefixprioritet och tävlingsstatistik.

### Tester
- Nya tester för S-meter/brusgolv/dBm samt regressionstester för buggfixarna (totalt 217 tester).

## [1.5.2] - 2026-12-13

### Buggfixar
- **Inställningar & gränssnitt**: `Esc` i `F12` ångrar nu osparade ändringar (i stället för att spara), `F12 -> Radiostyrning` skriver inte längre över osparade fält, `w`/`s` loggradsflytt sparas i databasen, temaeditorns snabbval `1–8` uppdaterar förhandsgranskningen, `UEI-tema` behåller sina radfärger, och modaler hanterar fönsterändring, Unicode och musklick utan frysningar.
- **Contest & ADIF**: Bättre tolkning av förkortade utbyten när valfria fält utelämnas, konsekvent dubblettkontroll mellan `USB`/`LSB` och `SSB`, korrekt löpnummerberäkning efter numeriska fält, rätt sidhöjd vid rullning i Contest-läge samt ADIF 3.1.8-export av digitala submoder (`FT4`, `JS8`, `Q65`, `PSK31` m.fl.).
- **Nätverk, QRZ, DX-kluster & CAT**: Icke-blockerande geokodning, DNS-uppslag och `F5` QRZ-uppslag så att gränssnittet aldrig fryser vid dåligt nät/offline, stabilare DX-klusteranslutning med utgående spotkö och live-omkonfigurering, bättre QRZ-cache och sessionshantering samt säkrare SQLite-transaktioner och DXCC-snedstrecksuppslag.

### Prestanda
- **Lägre CPU och snabbare logghantering**: Huvudloopen och modaler ritar inte längre om i onödan i viloläge, snabbare Contest-poängberäkning, binärsökning i DXCC, snabbare ADIF-import, samlade SQLite-transaktioner vid bulkuppdateringar samt parallell nedstängning av bakgrundstrådar.

## [1.5.1] - 2026-12-13

### Nyheter & förbättringar
- **TX-uteffektsmätare under sändning (PTT)**: Samma 2-raders mätare växlar nu automatiskt från S-meter till uteffekt i watt under sändning (`rig_get_ptt` + `RIG_LEVEL_RFPOWER_METER_WATTS`, med fallback till `RIG_LEVEL_RFPOWER_METER` + `rig_power2mW` eller `%`), med automatisk maxskala (`10–1000 W`), **5-punkters glidande medelvärde** för lugn avläsning och eget PEP peak-hold.
- **Renare layout & högerjusterad dBm-avläsning**: S-meter/TX-mätaren ligger alltid vänsterställd under inmatningsfälten utan `"S-meter:"`-etikett, med realtids- och peak-värde i **dBm** (`%4d dBm`) rakt ovanför varandra i olika färger.
- **Valbar återgångshastighet för peak-hold**: Ny inställning **`S-meter återgång`** (`RIG_SMETER_DECAY_DB_SEC`) under `F12` → `Radiostyrning` för att välja **`3 dB/s`** (standard) eller **`6 dB/s`** (snabb).

### Buggfixar
- **Fryst UI/S-meter efter musklick åtgärdad**: Lade till `BUTTON1_RELEASED | BUTTON3_RELEASED` i `mousemask` (`src/tui.c`) och POSIX `poll(STDIN_FILENO)` före `get_wch()` i huvudloopen (`src/main.c`) så att `libncursesw` aldrig kan blockera timeout-uppdateringen efter musklick i DX-klustret eller inmatningsfälten.
- **S-meter/TX-pollning under QSY/ATU**: Mätarpollningen i `src/rig_cat.c` fortsätter nu kontinuerligt även under QSY/ATU-debounce och stänger aldrig av en redan bekräftad mätare vid tillfälliga fel under bandreläomslag.

## [1.5.0] - 2026-12-13

### Nyheter
- **Dynamisk S-meter via CAT/Hamlib med egen kalibrering**: Visar automatiskt en 2-raders S-meter i inmatningsrutan (live även under pågående inmatning och med fryst klocka) när en ansluten radio stöder kalibrerad signalstyrka (`RIG_LEVEL_STRENGTH` via `rig_has_get_level`/`rig_get_level`). Graderad `S0–S9` (grön/gul) samt `+10`, `+20`, `+40` och `+60 dB` i rött, med realtidsstapel, kvarhängande peak-hold (`┃`, 2,0 s hålltid, 3 dB/s avklingande, direkt nollställning vid QSY > 5 kHz) och styckvis linjär skalning ned till 60 kolumners terminalbredd. Tas bort helt när CAT saknas eller radion inte lämnar S-meterdata. Visningsläge styrs via **`F12` → `S-meter`** (`SHOW_SMETER`: *Av*, *På för DX* [default], *På för Contest*, *På för båda*), och kalibreringen kan anpassas under **`F12` → `Radiostyrning`**: skalsteg **`6 dB/S`** (IARU-standard, default) eller **`3 dB/S`**, samt S9-referensnivå i dBm för **HF (< 30 MHz, default `-73 dBm`)** och **VHF/UHF (≥ 30 MHz, default `-93 dBm`)** (`RIG_SMETER_DB_PER_S`, `RIG_SMETER_S9_HF_DBM`, `RIG_SMETER_S9_VHF_DBM`).

## [1.4.0] - 2026-12-13

### Säkerhet & Prio 0-buggfixar
- **Shell-fri editorstart (`contest_open_in_editor`)**: Ersatte `system()` med `fork()` + `execlp()` + `waitpid()` för att eliminera risk för shell-kommandoinjektion via filnamn eller `$EDITOR`/`$VISUAL`.
- **Oinitierade bandbuffertar åtgärdade**: Nollställde lokala bandbuffertar så att ogiltiga frekvenser aldrig kan läsa oinitierat stackminne.
- **Säker pekararitmetik i rymdvädersparsern**: Åtgärdade out-of-bounds-pekare (`html + 250`) på korta HTML-svar i `extract_card_value()`.
- **Atomisk ADIF-sparning & skrivfelshantering**: `save_all_qsos_adif()` skriver nu till temporärfil och byter atomärt via `rename()`, och både `save_all_qsos_adif()` och `append_qso_adif()` kontrollerar `ferror()`/`fclose()`.
- **Atomisk backup/uppdatering i `dxcc update`**: Skapar backup via hårdlänk/kopia innan atomär `rename()` så att befintlig `dxcc.txt` aldrig försvinner vid fel.

### Prio 1 & Prio 2-buggfixar samt förbättringar
- **Globala funktions- och snabbtangenter**: `Ctrl+Q`/`F10` (avsluta), `F9` (hjälp) och `F12` (inställningar) fungerar nu konsekvent från samtliga vyer och modaler i programmet.
- **Färgprofilseditorn (19 zoner & isolerad förhandsgranskning)**: Editorn behåller nu aktivt läsbart färgtema för sina egna menyer medan högerpanelens live-förhandsgranskning ritas med egna isolerade färgpar. Utökad med 5 nya zoner: `Statusrad (Bakgrund)`, `Statusrad (Text)` samt `Grön`, `Gul` och `Röd QSO-rad (Bakgrund)` (bakåtkompatibel med äldre 14-fälts `CUSTOM_THEME=` i `station.conf`).
- **Rensa alla färg- och radmarkeringar (`r` i loggraderna)**: Tryck `r` i `FOCUS_LOG` för att nollställa alla färgmarkeringar (`db_clear_all_colors()`) och vanliga `INS`-markeringar i hela loggen på en gång.
- **Contest Mode – alla fält redigerbara & radpoäng i loggtabellen**: Utökade Contest-inmatningsrutan med `Datum` och `Not` (notering) så att alla fält kan ändras direkt (`Tab`/`Shift+Tab` stegar genom 9 fält), lade till `Home`/`End` inom fält samt `Pil Vänster`/`Höger` för bandbyte på `Band`, och lade till en högerställd `Poäng`-kolumn i Contest-loggtabellen som beräknar poäng per QSO enligt aktiv `.contest`-regelfil (dubbletter visas som `DUPE`).
- **Huvudloop & Contest-flöde**: Tog bort blockerande per-tick Nominatim-anrop vid saknad bäring, skyddade S&P VFO-wipe mot programmatisk QSY och återställde `time_frozen`, rättade musklick i Contest-läge, F12-öppning/stängning, felhantering vid misslyckat QSO-sparande samt enhetlig `filter_log`-hantering.
- **Contest-poäng, DXCC & Statistik**: Lade till svenska DXCC-namn i SAC-poäng, fixade CQ-zon 40 (ej Oceanien) och exakt DXCC-kontinentuppslag i både Contest och WAC-statistik, token-gränser i `contest_check_partial()` (`160m`/`60m`, `12m`/`2m`), CQZ-normalisering (`"05"` == `"5"`), dubblettexkludering i poängberäkning, `/B`- och `/R`-suffix i `dxcc.c` samt snedstrecksprefix/siffersuffix i `dxcc_tool.c`.
- **Inställningar, TUI, CAT & Nätverk**: Rättade `orig_db_name`-synk och `KEY_CODE_YES` i F12, `Tab`-växling och ram/UTF-8 i fildialog och temaeditor, `O(N²)`-ADIF-inläsning, UTF-8-klippning i `sanitize_to_utf8()` och TUI, decimalpunkt i fraktionsband (`1.25 m`/`1.25 cm`), `log_h - 3` off-by-one och smal terminallayout, `active_port[256]` och `CLOCK_MONOTONIC` i CAT, portskanner-scroll och ringbuffert i CAT-debugrutan, dynamisk POST-buffert och HTTP-statuskontroll i QRZ Logbook, HTTPS-begränsade omdirigeringar i libcurl, tillståndsbaserad Telnet IAC/NUL-filtrering i DX-klustret samt `Makefile`/`configure`-fixar (`dxcc.txt`, `-DSYSTEM_DATA_DIR`, `LDFLAGS`).
- **Doxygen-dokumentation**: Kompletterade saknade Doxygen-kommentarer i `contest.h`, `qsolog.h` och `rig_cat.h` samt rättade felaktiga `@return`-beskrivningar i `settings.h` och `logg.h`.

## [1.3.2] - 2026-12-11

### Nyheter
- Utökad statistikskärm (`Ctrl+A`), Separat flikbaserad helskärmsvy med band dagar, vecka, månad, år, rekort och diplom. Matris över band och moder samt diverse annat lull som är trevligt!
- Snabbväxling DX -> Contest (`Ctrl+W`) - Växla sömlöst mellan DX-läge och Contest-läge direkt i inmatningsrutan (sparas per databas i `contest_meta`).

### Förbättringar & fixar
- **Särskilda SSB-inställningar (`SSB`, `R-SSB`, `LSB`, `USB`)**: Smart CAT-synk bevarar nu manuellt angivna `LSB`, `USB` och `R-SSB` mellan bandbyten, och ADIF 3.1.8-export/import hanterar dem korrekt som `MODE=SSB` + `SUBMODE=LSB`/`USB`.
- **Poängberäkning i Contest Mode (CQ WW & SAC)**: Dynamiskt uppslag av eget land och kontinent i CQ WW samt automatisk CQ-zon/kontinent-härledning via `dxcc.txt` i SAC (0 p Norden, 2 p EU, 3 p DX).
- **Paketering & release**: Standardregelfilerna i `contests/*.contest` inkluderas nu i källkodstarboll (`make dist`), releasepaket (`make release`), `packaging/install.sh` samt RPM-paketet.

## [1.3.1] - 2026-12-10

### Nyheter
- **Automatisk gissning av CQ-zon och ITU-zon (helt offline)**: Läser in CQ- och ITU-zoner samt koordinater från `# @E:`-raderna i `dxcc.txt` och använder anropssignalen som exakt grund för enzonsländer. Förfinar automatiskt med Maidenhead-lokator (`locator_to_latlon()`) för flerzonsländer (bl.a. USA, Kanada, Ryssland, Australien, Kina och Brasilien), vid portabelkörning utomlands eller om anropssignal saknas. I `F12` fylls endast tomma zonfält i (manuellt inmatade värden skrivs aldrig över) tillsammans med en tydlig statusnotis.
- **Automatisk versalisering av Klubb (`CLUB`)**: Fältet *Klubb* (klubbsignal, t.ex. `sk5lw` → `SK5LW`) kapitaliseras nu automatiskt till versaler på samma sätt som *Signal*, *Lokator* och *Län* i `F12`, `station.conf` samt Cabrillo 3.0-exportdialogen.

### Förbättringar & fixar
- **Utbyggt och härdat `./configure`**: Noggrann kontroll av kompilatorversion (GCC ≥ 4.9 / Clang ≥ 3.6) med C11 `<stdatomic.h>`, GNU Make (≥ 3.81), `ncursesw` (bredteckenstöd + version ≥ 5.9, varning vid < 6.0), `libcurl` (≥ 7.32.0 + SSL/HTTPS-stöd), `sqlite3` (≥ 3.7.0), `Hamlib` (4.x ABI + runtime `dlopen("libhamlib.so.4")` och symbolkontroll) samt `kpsewhich`-kontroll av LaTeX-paket för PDF-manualen. Fixade citering i `config.status --recheck`, arkitekturvalidering av `lib/libcurl.a` samt nya flaggor (`--enable-sanitize`, `--enable-lto`, `--enable-hardening`, `--enable-native`, `--disable-strip`, `--enable-strict-versions`, `--enable-color` och `--with-ncurses`/`--with-curl`/`--with-sqlite`/`--with-hamlib`).
- **Kompletterat `install_dependencies.sh`**: Lade till saknade paket för PDF-manualen (`texlive-fonts-extra` / `newpx`), `ca-certificates`, `tar`/`gzip`/`findutils`, nya flaggor (`--static`, `--all`, `--check`) samt utökad efterkontroll av `<stdatomic.h>`, `<dlfcn.h>`, `<hamlib/rig.h>` och biblioteksversioner.
- **AM-testen & manual**: Uppdaterade frekvensband för AM-testens `.contest`-regler samt utökad tävlingsdokumentation i användarmanualen.
- **Uppdaterad dokumentation & testsvit**: Uppdaterade onlinehjälp (`F9`), man-sidor (`ueilogg.1`, `dxcc.1`), användarmanual (`manual.pdf`), `README.md` och `PLAN.md` samt utökade `bin/testing` med testavsnitt `[23]` och `[24]` (totalt 169 tester i 24 avsnitt).

## [1.3.0] - 2026-12-09

### Nyheter
- **Automatisk databasbackup**: Vid varje start skapas en säker backup av din aktiva loggdatabas med 5 sparade versioner bakåt (`.1`–`.5`), och du kan även ta en backup när som helst inne i inställningarna.
- **Ny, städad inställningssida (`F12`)**: Omarbetad till två överskådliga kolumner med tydliga grupper, fullt musstöd i båda kolumnerna och i rullgardinsmenyer samt utan plottriga F-genvägar.
- **Utökade stationsdata**: Stöd för egen CQ-zon, ITU-zon, län, distrikt, kommun, klubb och e-post i inställningarna och i ADIF-export.
- **Cabrillo 3.0-export**: Ny exportdialog i inställningarna som förifylls med dina stationsdata och sparar valda tävlingskategorier per databas.
- **Contest Mode (Tävlingsläge)**: Komplett tävlingsläge knutet per databas med egna `.contest`-regelfiler (AM-testen, CQ WW, NAC, SAC, SSA Portabeltest m.fl.), 3-facksinmatning med överskrivningsläge, automatiska löpnummer, DUPE/Auto-fill/Check Partial, live-poäng, blink/pling vid ogiltigt band, `RUN`/`S&P` med VFO-wipe samt ADIF 3.1.8-stöd.

### Förbättringar & fixar
- **Uppdaterad dokumentation**: Onlinehjälp (`F9`), användarmanual (`manual.pdf`), man-sidor och `README.md` helt uppdaterade för v1.3.0.
- **Stabilare inställningssida**: Förhindrar onödig backup-rotation vid navigering mellan textfält i `F12` och lägger till rullningsindikatorer för låga terminaler.

## [1.2.2] - 2026-12-08

### Nyheter
- **Säker radering även på QRZ.COM**: Radering med `F8` kräver nu bekräftelse och kan även radera kontakten direkt i din QRZ-loggbok när automatisk loggning är aktiv.
- **Automatisk backup & skydd av inställningar**: Vid ändringar i inställningsfilen sparas automatiskt upp till 5 tidigare versioner, och en checksumma varnar om filen ändrats utanför programmet med möjlighet att godkänna eller rulla tillbaka.
- **Bredare paketstöd**: Stöd för att bygga paket till fler Linux-distributioner (RPM, Arch och Alpine).

### Förbättringar & fixar
- **Snabbare mus & bättre DX-kluster**: Omedelbar respons vid musklick och dubbelklick, större plats för klusterspots (256 st) samt tydligare markering av nya och omspottade stationer.
- **Högre stabilitet & säkerhet**: Bättre skydd för inloggningsuppgifter, säkrare databaslagring, stabilare avslut av bakgrundstjänster samt en stor genomgång av småbuggar.

## [1.2.1] - 2026-12-04

### Nyheter
- **Musstyrning**: Klicka direkt på fält, knappar, DX-kluster och loggrader samt skrolla med mushjulet.
- **Fler radiofunktioner**: Manuell och automatisk antenntuner (ATU), frekvensstegning med `Ctrl+Pilar` samt snabbare realtidsuppdatering från radion.
- **Fler bygg- och releaseval**: Stöd för delvis statiska byggen och färdiga releasepaket med installationsskript.

### Förbättringar & fixar
- **Robust USB-anslutning**: Radion återansluts automatiskt om USB-kabeln dras ur och sätts tillbaka.
- **Bättre band- och sidbandshantering**: Korrekt sidband på 60 m och smartare hantering av digitala trafiksätt.

## [1.2.0] - 2026-12-02

### Nyheter
- **Radiostyrning (CAT)**: Stöd för över 400 radiomodeller (bl.a. Icom IC-7300) samt fjärrstyrning via nätverk, med egen inställningssida, modellväljare, portskanner och live-trafikvy.
- **Installation & manualsidor**: Nytt konfigurationsskript, Debian-paket och inbyggda manualsidor.

### Förbättringar & fixar
- **Fler färgteman**: Utökat till 16 teman (inklusive varmt Ambra-tema) och förbättrad UTC-klocka.

## [1.1.1] - 2026-11-30

### Nyheter
- **Inbyggt DX-kluster**: Realtidslista med DX-spots, bandfilter och möjlighet att skicka egna spots direkt från programmet.
- **Flera loggböcker**: Samlad lagring i `~/.ueilogg/` med enkelt byte mellan olika loggdatabaser.

### Förbättringar & fixar
- **Smidigare inmatning**: Valbart automatiskt 59/59 och snabb omräkning av avstånd och bäring med `F7`.

## [1.1.0] - 2026-11-18

### Nyheter
- **SQLite-databas**: Snabbare och säkrare lagring med automatisk överföring från gamla ADIF-loggar.
- **QRZ.COM-loggning & synk**: Logga direkt till QRZ.COM i realtid och synkronisera loggboken åt båda håll.
- **CSV-export & egen färgprofil**: Exportera loggen till Excel/LibreOffice och designa egna färgteman med live-förhandsgranskning.

### Förbättringar & fixar
- **Flexibel loggvy**: Sortera rader, färgkoda kontakter, kompakt vy och snygg anpassning till smala terminalfönster.
- **Svenska tecken**: Automatisk rättning av `Å`, `Ä` och `Ö` vid import och synkronisering.

## [1.0.1] - 2026-11-01

### Nyheter
- **Live-statistik & rymdväder**: Löpande loggstatistik överst och aktuella HF-konditioner längst ned.
- **Kompaktare QSO-formulär**: Mer utrymme för logghistoriken och fler färgteman.

### Förbättringar & fixar
- **Bättre frekvensinmatning**: Enklare inmatning av både kHz och MHz.

## [1.0.0] - 2026-10-15

### Nyheter
- **Första utgåvan av UEI-Logg**: Komplett terminalbaserad amatörradiologg med ADIF-stöd, QRZ- och DXCC-uppslag, avstånds- och bäringsberäkning, fildialog, inbyggd hjälp och användarmanual i PDF.
