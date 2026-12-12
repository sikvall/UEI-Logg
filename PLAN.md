# 1. Utvecklingsplan för UEI-Logg (Generellt)

Buggfixar har alltid prioritet så de kommer släppas successivt under
ökande patchlevels på main, här finns också grenen *bughunt* som
innebär lite större rundröjning i koden med risk att något går
sönder på riktigt. 

Vanlig utveckling sker annars på grenen *dev* som mergas till main
med jämna mellanrum även mellan releaser. Main kan sägas vara en
"nightly" men det beror förstås på hur ofta jag har lust att
uppdatera den.


# 2. Buggar som ska åtgärdas

## 2.1 Prio 0 - Otroligt viktiga att lösa snabbt

## 2.2 Prio 1 - Viktiga att de löses inom kort
 
## 2.3 Prio 2 - Viktiga men kan vänta

## 2.4 Prio 3 - Mindre viktiga eller kosmetiska, tas vid tid


# 3. Planer för nya funktioner

## 3.1 Enkla förbättringar
    - [x] Sömlöst gå mellan contest- och DX-mode, genom att använda en funktionstangent (Ctrl+M)
    - [ ] Fixa så alla fält kan ändras i Contest-läge
    - [ ] Poäng per rad i contestläge för loggraderna, ska utgå från reglerna för respektive tävling

## 3.2 Uppladdning till andra loggböcker
- [ ] Direktuppladdning eller smidig export mot t.ex. 
    - [ ] Club Log, 
    - [ ] eQSL och 
    - [ ] LoTW (via `tqsl`) 

## 3.3 Teman - gör dem mer generella och återanvändningsbara

SYNOPS: Idén är att vi ska kunna exportera och importera teman
mellan olika applikationer som har liknande TUI. Detta innebär att
temafilerna bör vara rena textfiler men beskrivna tydligt så att
både en människa och en agent enkelt kan skriva en importör för dem
och återanvända dem enkelt. På så vis kan vi flytta temafiler mellan
applikationer, enkelt skapa nya och justera dem utan att ändra i
källkoden. När man väljer tema läser vi in filerna från
temakatalogen och låter användaren applicera valt tema.

### 3.3.1 Skapa ett särskilt temaspråk

Språket ska vara enkelt att förstå, ha enkla nyckelord på engelska och vara fritt utbytbart mellan applikationer och enkelt att begripa vad varje värde egentligen innebär. KEYWORD=VALUE är ett föredraget sätt. Rader som börjar med # ska behandlas som rena kommentarer och ignoreras, även om det finns whitespace 

### 3.3.2 Temafärger skall gå att utbyta mellan olika applikationer med liknande typ av TUI

Färgerna måste vara enkelt relaterbara och därmed ha nyckelord som kan tänkas betyda samma sak i olika applikationer, exempelvis BACKGROUND_COLOR eller NORMAL_TEXT liksom HEADER eller HIGHLIGHT. Dessa är bara exempel, du får hitta på erforderliga nyckelord så det fungerar.

### 3.3.3 Beskriv temaspråket väl i själva temafilen så att det också kan tolkas av agenter och människor samt användas i andra applikationer

I temafilen är det viktigt att beskriva vad värdena egentligen är, min och max-värden eller vad som nu är okej eller inte. Det kan göras som tillägg till nyckelordet exempelvis PERCENT[0-100]=66 indikerar att värdet KAN vara 0-100 men är just nu 66. 

För textsträngar bör värdet i stället indikera en maximal förväntad längd. Beskrivningar i filen bör vara som kommentarer och inledas med # 

### 3.3.4 Exportera nuvarande teman till separata filer i temaspråket

Vi provar här att extrahera teman från att vara direkt beskrivna i källkoden till separata temafiler i det språket som vi skapat. Språket ska också dokumenteras i en egen dokumentationsfil themelang.md som ska fungerar som input till en AI-modell eller dokumentation för en människa som ska jobba med det.

### 3.3.5 Implementera inläsning av teman vid uppstart

Inläsningen kan vänta tills användaren behöver välja tema. Dels ska temafilerna har rimliga namn men även inne i tema-filen ska det finnas ett NAME=uei-tema eller liknande som visar vad namnet som ska visas är.

### 3.3.6 Låt programmet skriva ner standardteman

Vi avslutar med att exportera alla temainställningarna till dessa filer och vid installationen ska de installeras i antingen användares .ueilogg/theme eller på ett lämpligt ställe för alla användare i systemet. Dokumentera detta.

Provkör och bygg. 

## 3.4 Framtida utbyggnad av Contestläget

### 3.4.1 Poängberäkningsregler

I contest-filerna som beskriver respektive contest ska vi lägga till reglerna för hur poäng beräknas. Det innebär att vi kan automatiskt under contest beräkna poäng för varje rad, multiplier och liknande som vi får och hålla koll på poängen hela tiden, fylla i POINTS CLAIMED och liknande för cabrilloexport.

- [ ] Gå igenom regelfilerna och leta upp reglerna
- [ ] Implementera reglerna för poängberäkning i filerna
- [ ] Implementera inläsning och automatiskt poängberäkning i contestläge
- [ ] Visa vilken poäng vi skulle få för varje signal vi loggar i loggrutan
- [ ] Visa poäng för varje rad i QSO-loggen

### 3.4.2 EDI Export

EDI (REG1TEST)-export (`.edi`): För nordiska och europeiska VHF/UHF-tester (som NAC). Se till att beskriva detta väl i mansida, onlinehjälp och manualen i LaTeX.

### 3.4.3 Efterinmatningsläge (Post-contest)

Låst datum/tid mellan QSO:n för snabb inknappning från papperslogg.

**Hur man enklast redigerar och dokumenterar regelfilerna**:
1. **Redigering direkt i UEI-Logg eller valfri editor**:
   - Redigera direkt med t.ex. `nano ~/.ueilogg/contests/nac.contest`.
   - I tävlingsmenyn (`F12` → Tävling) finns **`[E] Redigera regelfil`** (pausar TUI:t, öppnar filen i `$EDITOR` / `nano` / `vi` och laddar automatiskt om reglerna när editorn stängs) samt **`[N] Ny regelfil`** (kopierar `TEMPLATE.contest` till ett nytt namn och öppnar den direkt).
   - Vid inläsning valideras filen med tydlig varning (filnamn + radnummer) om något värde är felstavat, utan att programmet kraschar.
2. **Dokumentation i tre lager**:
   - **`TEMPLATE.contest`** i `~/.ueilogg/contests/` fungerar som både mall och alltid tillgänglig fusklapp med alla nycklar och nyckelord.
   - **Inbyggd hjälp (`F9`)**: Egen flik `[9] Contest` som listar alla nyckelord, kortkommandon och sökvägen till regelfilerna.
   - **Manualen (`manual/manual.tex`) & `man ueilogg`**: Kort referensavsnitt för `.contest`-formatet.

### 3.4.4 Fler standardregelfiler i `contests/`

Det finns förstås oräkneligt antal tester, se till att contestfilerna är så väldokumenterade att det är enkelt att skapa egna! Gå igenom regler för poängberäkning för de contests vi har och försök införa dem i regelfilerna så att det fungerar som tänktn.

Finns det fler som vi borde ha med här?

    - [ ] `cq-wpx.contest`, 
    - [ ] `iaru-hf.contest`, 
    - [ ] `ssa-mt.contest`, 

## 3.5 Gui-förbättringar

### 3.5.1 Lägga till en S-meter

Först ska vi undersöka om detta går att implementera:

Vi skulle kunna lägga till en S-meter kanske som läses från radion men bara visas om det finns en CAT-anslutning. Om det gör det, och det samtidigt går att läsa S-meterdata från radion så kan vi göra det. S-metern ska gå från S0-S9 och med röda markeringar för +10, +20, +40 och +60 dB över.

Indikering ska visa ett kvarhängande maxvärde medan själva mätaren visar i realtid vad som tas mot.

Om det går att implementera gör följande:

    - [ ] Dynamisk S-meter som bara visas om CAT-anslutning finns och S-värde kan läsas från radion
    - [ ] Graderas 0-9 samt 10, 20, 40 och 60 dB över som röda värden
    - [ ] Placera mätaren vid inmatningsrutan, en ny rad under de andra raderna, ta bort raden helt om den inte kan visas, ingen CAT-förbindelse finns eller värdet inte kan läsas från radion.


