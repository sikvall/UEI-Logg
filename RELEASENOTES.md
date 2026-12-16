# UEI-Logg 1.6.0 – Release Notes

**Utgivningsdatum:** 2026-12-16
**Version:** `1.6.0`

UEI-Logg 1.6.0 är en större funktionsrelease som introducerar fullt stöd för **Multi-op-körning över LAN (P2P-mesh)**, separat **operatörssignal (`OPERATOR`)**, skrivskyddat **Display Mode**, **Ringläge**, en ny **kontext- och `Ctrl`-styrd bottenlist**, förbättrad **S-meter med S-enheter, brusgolv och TX-dBm**, samt en komplett **protokollmanual** för LAN-synken.

---

## Höjdpunkter i 1.6.0

### Multi-op LAN-synk & Operatörssignal (`OPERATOR`)
- **Operatörssignal (`OPERATOR`)**: Skiljer nu på stationssignal (`CALL`) och aktiv operatör. Byt operatör i realtid via `Ctrl+P`, klick i topplisten eller `OP <signal>` i signal-fältet. Egen `OP`-kolumn i loggen samt stöd i ADIF 3.1.8, CSV, Cabrillo 3.0, QRZ och statistikvyn (`Ctrl+A`).
- **Multi-op LAN-synk (P2P-mesh)**: Realtidssynk av QSO, hanterad-status och radfärger mellan flera datorer på lokalt nätverk (`F12` → *Tävlingsinställningar* → *Multi-op LAN*). Innehåller automatisk UDP-upptäckt, manuella peers (för subnät/VLAN och WSL2), delad PIN, forcerad fullsynk vid återanslutning (`[S]` i `● LAN`-modalen) samt automatisk löpnummer-koordinator med failover och RUN/S&P-bokning i Contest Mode.
- **Protokollmanual (`manual/protocol.pdf`)**: Fullständig specifikation av LAN-protokoll v1 (UDP-upptäckt, TCP-session, HMAC-autentisering, anti-entropy-synk, konfliktlösning och löpnummerkoordinator).

### Display Mode & Ringläge
- **Display Mode (`ueilogg -d` / `--display` samt `Ctrl+V`)**: Skrivskyddat visningsläge för en LAN-ansluten informationsskärm utan inmatningsruta eller DX-kluster. Visar statistik (DX eller Contest – följer automatiskt aktiv tävling över LAN), logglistan med **60 sekunders highlight på nyanlända QSO**, en infälld ruta **I luften** med anslutna peers **OP** och **band**, samt rymdväder längst ned.
- **Ringläge (`Ctrl+G`)**: Sessionsvy för amatörradio-ring. Döljer QSO som redan var hanterade när läget slogs på så att endast ohanterade och nysparade QSO visas. Topplisten visar `[RING]`; inget raderas och läget återställs när man trycker `Ctrl+G` igen.

### Gränssnitt, S-meter, QRZ & Logghantering
- **Kontextkänslig och `Ctrl`-styrd enradig bottenlist**: Visar normalt primära åtgärder (`Enter`/`Esc`) och `F1`–`F12`, men växlar direkt till samtliga `Ctrl`-kommandon (`^W`–`^Q`) när `Ctrl` hålls nere (via `libX11` i X11 eller `TIOCLINUX`/`evdev` i Linux-konsol), med stegvis etikettkomprimering och fullt musklickstöd.
- **S-meter & TX-uteffekt (inkl. ändringar från 1.5.3)**: 5-punkters medelvärde på sifferavläsningen med S-enhet bakom dBm (t.ex. `-73 dBm S9`), 30-sekunders brusgolvsmarkör (`│`) och uteffekt i både watt och dBm vid sändning.
- **F5-uppslag (QRZ → logg)**: Manuellt uppslag med `F5` kontrollerar QRZ.COM först (om aktivt och inloggning finns) och faller annars – samt vid utebliven QRZ-träff – automatiskt tillbaka på tidigare loggrader.
- **QRZ.COM-radering vid `F8`**: Raderar nu även på QRZ.COM (med bekräftelse och val `[L]` för enbart lokalt) i både *Automatisk* och *Manuell* direktloggning.
- **Databasbyte via fildialog**: `F12` → *Aktiv databas* och *Byt databas* använder nu fildialogen i `~/.ueilogg/` med `.sq3`-filter.

### Buggfixar & kvalitet
- Begränsad QRZ-synk till faktiskt uppladdade ohanterade QSO (bevarar revision, tidsstämpel och ursprung för redan hanterade rader).
- Dubblettskydd, strikt kronologisk ordning och tydliga felmeddelanden vid olika databasnamn eller fel PIN i LAN-synk.
- Bredare QSO-nummerkolumn (`#`), rättade 256-färgskoder för *Turbo Pascal*-temat, förbättrad kontrast på `● CAT`/`● LAN` samt fixat temaarv och läsbarhetsskydd i färgprofilseditorn.
- **260 automatiserade tester** (`make check`).

---

## Uppgraderingsnoteringar

- **Databas**: Befintliga SQLite-databaser i `~/.ueilogg/` uppgraderas automatiskt vid start (nya kolumner som `operator_call` och synk-metadata läggs till icke-destruktivt). Ta ändå gärna en backup via `F12` → *Backup DB* innan uppgradering.
- **Multi-op LAN**: Alla noder i samma mesh behöver köra protokollversion 1 (UEI-Logg 1.6.0).
- **CAT-radiostyrning**: Kräver Hamlib 4 (`libhamlib4` / `libhamlib4t64`) vid körning; laddas mjukt via `dlopen` så programmet fungerar även utan Hamlib.

---

## Medföljande filer & paket

| Fil / Paket | Plattform | Innehåll |
|---|---|---|
| `ueilogg_1.6.0_amd64.deb` | Debian / Ubuntu / Mint | Färdigt `.deb`-paket med binärer, mansidor, `.desktop`, `contests/`, `dxcc.txt` och dokumentation |
| `ueilogg-1.6.0-linux-x86_64.tar.gz` | Alla Linux (x86_64) | Portabel binärdistribution med `install.sh`, binärer (`ueilogg`, `dxcc`), mansidor, `.desktop`, `contests/`, `dxcc.txt` och manualer |
| `ueilogg-1.6.0.tar.gz` | Alla Linux / BSD (källkod) | Komplett källkod, `./configure`, `Makefile`, `install_dependencies.sh` samt paketeringsrecept för Debian, RPM, Arch och Alpine |
| `release-1.6.0.tar.gz` | Samlad release | Alla binärer, paket, källkod, manualer (`manual.pdf`, `protocol.pdf`), mansidor och `SHA256SUMS` |
| `manual.pdf` / `protocol.pdf` | Alla | Användarmanual samt protokollbeskrivning för Multi-op LAN |
| `SHA256SUMS` | Alla | SHA-256-kontrollsummor för verifiering av alla releasefiler |

---

## Snabbinstallation

### Debian / Ubuntu / Linux Mint
```bash
sudo apt install ./ueilogg_1.6.0_amd64.deb
```

### Portabel binärdistribution (valfri x86_64 Linux)
```bash
tar -xzf ueilogg-1.6.0-linux-x86_64.tar.gz
cd ueilogg-1.6.0-linux-x86_64
sudo ./install.sh
```
*(Installera utan root för egen användare: `./install.sh --prefix="$HOME/.local"`.)*

### Bygg från källkod (alla arkitekturer/distributioner)
```bash
tar -xzf ueilogg-1.6.0.tar.gz
cd ueilogg-1.6.0
./install_dependencies.sh
./configure
make
make check
sudo make install
```

### Verifiera kontrollsummor
```bash
sha256sum -c SHA256SUMS
```

Fullständig ändringshistorik finns i [CHANGELOG.md](CHANGELOG.md).
