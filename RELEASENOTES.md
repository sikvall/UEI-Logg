# UEI-Logg 1.6.1 – Release Notes

**Utgivningsdatum:** 2026-12-24
**Version:** `1.6.1`

UEI-Logg 1.6.1 är en uppdatering av 1.6.0. Multi-op LAN delar nu **DX-klustret** via koordinatorn, bottenlisten visar **Ctrl-kommandona utan att `Ctrl` hålls nere**, **`Ctrl+E`** växlar loggfiltret, ringläget numrerar de synliga raderna från 1 och topplisten visar klusterläget med **`● CLU`**.

---

## Höjdpunkter i 1.6.1

### Delat DX-kluster på Multi-op LAN
- **En telnet-session per anropssignal**: DXSpider tillåter en inloggning per signal. Med LAN-synken på håller koordinatorn telnet mot klustret när den annonserar `cluster_share`. Övriga noder visar samma spots.
- **Tom panel och spotting**: En tom panel säger *Via LAN*, och *Byter...* medan koordinatorn byts. `Ctrl+S` går via koordinatorn. Saknar koordinatorn stödet behåller varje nod sin egen inloggning.
- **Protokollversion 1 oförändrad**: En nod från 1.6.0 ignorerar klusterraderna och synkar loggen som förut. Har den panelen på och samma anropssignal kan den fortfarande kasta ut den delade sessionen. Protokollmanualen (`manual/protocol.pdf`) beskriver tillägget.

### Bottenlist, loggfilter och ringläge
- **Bottenlist utan nedtryckt `Ctrl`**: Inmatningsläget visar `^W`, `^G`, `^E`, `^A`, `^P` och `^V` (Contest eller DX-läge, Ring, Filter, Statistik, Operatör, Visning) på samma rad som `Enter`/`Esc` och `F1`–`F12` när kolumnerna räcker, och på en andra rad när terminalen är smalare. `^E` visas i DX-inmatning. Logghöjden följer radantalet. Logg, kluster, Display Mode och dialoger stannar på en rad. Beteendet är detsamma på Wayland, Xorg, SSH och WSL. Etiketter komprimeras, lägst prioriterade knappar gallras i smala terminaler, och visade knappar är klickbara.
- **Filtrera logg (`Ctrl+E`)**: Växlar samma På/Av som `F12` → *Filtrera logg* och sparar valet. I DX-läge visas bara loggrader som matchar signalen i formuläret. `Ctrl+F` är redan sökning (`F3`). Contest-läge lämnar loggen ofiltrerad.
- **Ringläge (`Ctrl+G`)**: Kolumnen `#` börjar på 1 för de synliga raderna (äldsta synliga raden är #1). Nästa `Ctrl+G` visar hela loggen och numrerar mot hela loggen igen. Samma nummer används i redigeringsmärket och statusraden. När en signal skrivs in med *Filtrera logg* på söks hela loggen, även QSO som ringläget annars döljer. Medan det filtret är aktivt följer `#` hela loggen. `F3`-sökning gäller fortfarande bara ringens synliga rader.

### Klusterindikator
- **`● CLU` i topplisten**: Visar klustrets läge bredvid `● CAT` och `● LAN`. Grön prick betyder egen telnet, gul att spots kommer via LAN från en annan nod och grå att klustret inte är anslutet. Klick togglar klusterrutan.

### Tester
- **278 automatiserade tester** (`make check`), inklusive bottenlistens en eller två rader, delat DX-kluster, `Ctrl+E`, ringlägets omnumrering och signalfilter samt `● CLU`.

---

## Uppgraderingsnoteringar

- **Databas**: Befintliga SQLite-databaser i `~/.ueilogg/` uppgraderas automatiskt vid start. Ta gärna en backup via `F12` → *Backup DB* innan uppgradering.
- **Multi-op LAN**: Protokollversion 1 gäller fortfarande. Loggsynk fungerar tillsammans med noder från 1.6.0. Delat DX-kluster kräver 1.6.1 på koordinatorn och på de noder som ska följa spots via LAN. En 1.6.0-nod med klusterpanelen på kan fortfarande öppna egen telnet med samma anropssignal.
- **Bottenlist**: Ctrl-kommandona syns direkt i inmatningsläget, på en eller två rader beroende på terminalbredd.
- **CAT-radiostyrning**: Kräver Hamlib 4 (`libhamlib4` / `libhamlib4t64`) vid körning; laddas mjukt via `dlopen` så programmet fungerar även utan Hamlib.

---

## Medföljande filer & paket

| Fil / Paket | Plattform | Innehåll |
|---|---|---|
| `ueilogg_1.6.1_amd64.deb` | Debian / Ubuntu / Mint | Färdigt `.deb`-paket med binärer, mansidor, `.desktop`, `contests/`, `dxcc.txt` och dokumentation |
| `ueilogg-1.6.1-linux-x86_64.tar.gz` | Alla Linux (x86_64) | Portabel binärdistribution med `install.sh`, binärer (`ueilogg`, `dxcc`), mansidor, `.desktop`, `contests/`, `dxcc.txt` och manualer |
| `ueilogg-1.6.1.tar.gz` | Alla Linux / BSD (källkod) | Komplett källkod, `./configure`, `Makefile`, `install_dependencies.sh` samt paketeringsrecept för Debian, RPM, Arch och Alpine |
| `release-1.6.1.tar.gz` | Samlad release | Alla binärer, paket, källkod, manualer (`manual.pdf`, `protocol.pdf`), mansidor och `SHA256SUMS` |
| `manual.pdf` / `protocol.pdf` | Alla | Användarmanual samt protokollbeskrivning för Multi-op LAN |
| `SHA256SUMS` | Alla | SHA-256-kontrollsummor för verifiering av alla releasefiler |

---

## Snabbinstallation

### Debian / Ubuntu / Linux Mint
```bash
sudo apt install ./ueilogg_1.6.1_amd64.deb
```

### Portabel binärdistribution (valfri x86_64 Linux)
```bash
tar -xzf ueilogg-1.6.1-linux-x86_64.tar.gz
cd ueilogg-1.6.1-linux-x86_64
sudo ./install.sh
```
*(Installera utan root för egen användare: `./install.sh --prefix="$HOME/.local"`.)*

### Bygg från källkod (alla arkitekturer/distributioner)
```bash
tar -xzf ueilogg-1.6.1.tar.gz
cd ueilogg-1.6.1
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
