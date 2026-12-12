#!/usr/bin/env bash
# ==============================================================================
# install_dependencies.sh - Installera byggverktyg och bibliotek för UEI-Logg
# ==============================================================================
#
# Syfte:
#   Detta skript identifierar din Linux-distribution och installerar alla
#   kompilatorer, verktyg, utvecklingsheaders och (valfritt) LaTeX-paket som
#   krävs av ./configure och Makefile för att bygga, testa, paketera och
#   installera UEI-Logg till bin/ (bin/ueilogg, bin/dxcc, bin/testing).
#
# Koppling till ./configure och Makefile:
#   1. Konfigurering & byggverktyg:
#        - gcc (>= 4.9) eller clang (>= 3.6) med C11 + <stdatomic.h>
#        - GNU make (>= 3.81), binutils (strip, ar), coreutils (install, sha256sum),
#          tar, gzip, findutils, pkg-config/pkgconf (används av ./configure).
#        - dpkg-dev / dpkg (för "make deb" på Debian/Ubuntu-baserade system).
#   2. Huvudprogrammet (bin/ueilogg) och testsviten (bin/testing):
#        LDFLAGS = -lncursesw -lcurl -lsqlite3 -lm -pthread -ldl
#        - ncursesw >= 5.9 (rekommenderat >= 6.0 för ABI 6 / mushjul-ned):
#          -lncursesw (<ncurses.h>, bredtecken/UTF-8 via get_wch/waddnwstr)
#        - libcurl >= 7.32.0 med SSL/TLS + ca-certificates:
#          -lcurl (<curl/curl.h>, CURLOPT_XFERINFOFUNCTION för QRZ/r.-väder/DXCC)
#        - SQLite3 >= 3.7.0 (WAL-läge & Online Backup API):
#          -lsqlite3 (<sqlite3.h>)
#        - Hamlib >= 4.0 (< 5.0, ABI 4 libhamlib.so.4; valfritt, rekommenderas):
#          <hamlib/rig.h> för CAT-radiostyrning (laddas mjukt via dlopen)
#        - Standardmatematik, trådar, dl, C11 atomics:
#          -lm -pthread -ldl (<math.h>, <pthread.h>, <dlfcn.h>, <stdatomic.h>)
#   3. Hjälpverktyget (bin/dxcc):
#        TOOL_LDFLAGS = -lcurl -lm -pthread -ldl
#   4. Statisk / delvis statisk länkning (valfritt med --static):
#        OpenSSL (libssl/libcrypto), zlib, brotli samt eventuella -static-paket
#        för ./configure --enable-partial-static eller --enable-static.
#   5. Användarmanual i PDF (valfritt med --latex; detekteras automatiskt av ./configure):
#        pdflatex på manual/manual.tex kräver stöd för svenska (babel/swedish),
#        UTF-8/T1-typsnitt, amsmath, amssymb, pifont (zapfding), geometry,
#        parskip, booktabs, tabularx, enumitem, microtype, xcolor,
#        newpxtext/newpxmath (texlive-fonts-extra) och hyperref.
#
# Stödda plattformar / pakethanterare:
#   - Debian / Ubuntu / Linux Mint / Pop!_OS / Raspberry Pi OS / Kali  (apt-get)
#   - Red Hat / Fedora / RHEL / CentOS Stream / Rocky / AlmaLinux      (dnf/yum)
#   - Arch Linux / Manjaro / EndeavourOS / Garuda / Artix / CachyOS    (pacman)
#   - openSUSE Leap / Tumbleweed / SLES                                (zypper)
#   - Alpine Linux                                                     (apk)
#   - Void Linux                                                       (xbps-install)
#
# ==============================================================================

set -euo pipefail

# ------------------------------------------------------------------------------
# Terminalfärger för tydliga och lättlästa statusmeddelanden (respekterar NO_COLOR)
# ------------------------------------------------------------------------------
if [ -t 1 ] && [ -z "${NO_COLOR:-}" ]; then
    GREEN="\033[1;32m"
    RED="\033[1;31m"
    YELLOW="\033[1;33m"
    BLUE="\033[1;34m"
    CYAN="\033[1;36m"
    BOLD="\033[1m"
    RESET="\033[0m"
else
    GREEN=""
    RED=""
    YELLOW=""
    BLUE=""
    CYAN=""
    BOLD=""
    RESET=""
fi

# ------------------------------------------------------------------------------
# Standardvärden för kommandoradsflaggor
# ------------------------------------------------------------------------------
INSTALL_LATEX=0
INSTALL_STATIC=0
AUTO_YES=0
DRY_RUN=0
CHECK_ONLY=0

# Hitta projektkatalogen där detta skript ligger (för kontroll av ./configure)
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# ------------------------------------------------------------------------------
# Hjälptext för --help / -h
# ------------------------------------------------------------------------------
print_usage() {
    echo -e "${BOLD}Användning:${RESET} $0 [alternativ]"
    echo ""
    echo "Installerar alla kompilatorer, verktyg, headers och delade bibliotek"
    echo "som ./configure och Makefile behöver för att bygga UEI-Logg på Linux."
    echo ""
    echo "Alternativ:"
    echo "  -y, --yes          Installera automatiskt utan interaktiva frågor"
    echo "  --latex            Installera även TeX Live / LaTeX för manual/manual.pdf"
    echo "  --static           Installera även extra dev-/statiska paket (OpenSSL/zlib/brotli)"
    echo "                     för --enable-partial-static / --enable-static"
    echo "  --all              Installera allt inkl. --latex och --static"
    echo "  --check, --verify  Kontrollera endast nuvarande byggmiljö (ingen installation)"
    echo "  -n, --dry-run      Visa bara vilka kommandon och paket som skulle köras"
    echo "  -h, --help         Visa denna hjälpinformation"
    echo ""
}

# ------------------------------------------------------------------------------
# Tolka kommandoradsargument
# ------------------------------------------------------------------------------
for arg in "$@"; do
    case "$arg" in
        -y|--yes)
            AUTO_YES=1
            ;;
        --latex|--with-latex)
            INSTALL_LATEX=1
            ;;
        --static|--with-static)
            INSTALL_STATIC=1
            ;;
        --all)
            INSTALL_LATEX=1
            INSTALL_STATIC=1
            ;;
        --check|--verify)
            CHECK_ONLY=1
            ;;
        -n|--dry-run)
            DRY_RUN=1
            ;;
        -h|--help)
            print_usage
            exit 0
            ;;
        *)
            echo -e "${RED}[FEL]${RESET} Okänt argument: $arg"
            print_usage
            exit 1
            ;;
    esac
done

echo -e "${BLUE}================================================================${RESET}"
echo -e "${BOLD}   UEI-Logg: Installation av byggberoenden och bibliotek        ${RESET}"
echo -e "${BLUE}================================================================${RESET}"

# ------------------------------------------------------------------------------
# Identifiera Linux-distribution via /etc/os-release
# ------------------------------------------------------------------------------
# OS_ID   = exakt distributions-id (t.ex. ubuntu, fedora, arch, alpine)
# OS_LIKE = överordnade familjer (t.ex. "debian", "rhel fedora", "arch")
OS_ID=""
OS_LIKE=""
OS_NAME="Linux"
if [ -f /etc/os-release ]; then
    # Läs in /etc/os-release säkert (endast standardvariabler används)
    # shellcheck disable=SC1091
    . /etc/os-release
    OS_ID="${ID:-}"
    OS_LIKE="${ID_LIKE:-}"
    OS_NAME="${NAME:-Linux}"
fi

# Normalisera ID och ID_LIKE till gemener för säker jämförelse
OS_ID="${OS_ID,,}"
OS_LIKE="${OS_LIKE,,}"

echo -e "${BLUE}[INFO]${RESET} Identifierat operativsystem: ${BOLD}${OS_NAME}${RESET} (id=${OS_ID:-okänd}, like=${OS_LIKE:-ingen})"
if [ "$DRY_RUN" -eq 1 ]; then
    echo -e "${CYAN}[DRY-RUN]${RESET} Torrkörningsläge aktivt – inga paket installeras eller ändras."
fi

# ------------------------------------------------------------------------------
# Kontrollera administratörsrättigheter (root eller sudo) om paket ska installeras
# ------------------------------------------------------------------------------
SUDO=""
if [ "$CHECK_ONLY" -eq 0 ] && [ "$(id -u)" -ne 0 ]; then
    if command -v sudo >/dev/null 2>&1; then
        SUDO="sudo"
    elif [ "$DRY_RUN" -eq 1 ]; then
        # Vid --dry-run kan vi visa sudo-kommandon även om sudo saknas i sandbox
        SUDO="sudo"
    else
        echo -e "${RED}[FEL]${RESET} Detta skript kräver root-rättigheter eller installerad 'sudo'."
        exit 1
    fi
fi

# ------------------------------------------------------------------------------
# Fråga interaktivt om LaTeX om flaggan --latex inte angetts via CLI
# ------------------------------------------------------------------------------
if [ "$CHECK_ONLY" -eq 0 ] && [ "$INSTALL_LATEX" -eq 0 ] && [ "$AUTO_YES" -eq 0 ] && [ "$DRY_RUN" -eq 0 ] && [ -t 0 ]; then
    echo ""
    read -r -p "Vill du även installera LaTeX/TeX Live för att bygga PDF-manualen (manual/manual.pdf)? [j/N]: " answer
    case "$answer" in
        [jJyY]*)
            INSTALL_LATEX=1
            ;;
        *)
            INSTALL_LATEX=0
            ;;
    esac
fi

# ------------------------------------------------------------------------------
# Hjälpfunktion för att köra eller simulera kommandon
# ------------------------------------------------------------------------------
run_cmd() {
    if [ "$DRY_RUN" -eq 1 ]; then
        echo -e "${CYAN}[DRY-RUN]${RESET} $*"
    else
        "$@"
    fi
}

# ------------------------------------------------------------------------------
# Hjälpfunktioner för att kontrollera om valfria paket finns i aktiva förråd
# ------------------------------------------------------------------------------
# På t.ex. olika versioner av Debian, Fedora/RHEL och openSUSE kan namn på vissa
# ncurses- eller TeX Live-paket skilja sig åt. Genom att fråga pakethanteraren
# först undviker vi att hela installationen avbryts på grund av ett enda paketnamn.

apt_pkg_exists() {
    local pkg="$1"
    apt-cache show "$pkg" >/dev/null 2>&1
}

rpm_pkg_available() {
    local mgr="$1"
    local pkg="$2"
    "$mgr" -q info "$pkg" >/dev/null 2>&1 || rpm -q "$pkg" >/dev/null 2>&1
}

zypper_pkg_available() {
    local pkg="$1"
    zypper --non-interactive search --match-exact "$pkg" >/dev/null 2>&1
}

# ==============================================================================
# 1. Debian / Ubuntu / Linux Mint / Pop!_OS / Raspberry Pi OS / Kali (APT)
# ==============================================================================
install_debian_ubuntu() {
    echo -e "\n${BLUE}[INFO]${RESET} Förbereder installation för Debian/Ubuntu-familjen (apt-get)..."
    echo -e "${BLUE}[INFO]${RESET} Uppdaterar paketlistor..."
    run_cmd $SUDO apt-get update

    # Grundläggande byggverktyg:
    #   build-essential = gcc, g++, make, libc6-dev, binutils (strip, ar), dpkg-dev
    #   dpkg-dev        = för "make deb"
    #   pkg-config      = används av ./configure för biblioteksupptäckt
    #   ca-certificates = TLS/HTTPS-rotcertifikat för libcurl (QRZ, hf.avitec.se, dxcc)
    local PACKAGES=(
        "build-essential"
        "dpkg-dev"
        "pkg-config"
        "ca-certificates"
    )

    # ncursesw (-lncursesw, <ncurses.h>):
    #   Nyare Debian/Ubuntu använder "libncurses-dev"; äldre utgåvor "libncursesw5-dev".
    if [ "$DRY_RUN" -eq 1 ] || apt_pkg_exists "libncurses-dev"; then
        PACKAGES+=("libncurses-dev")
    else
        PACKAGES+=("libncursesw5-dev")
    fi

    # Utvecklingsheaders och delade bibliotek (.so) enligt ./configure & Makefile:
    #   libcurl4-openssl-dev -> -lcurl (<curl/curl.h>)
    #   libsqlite3-dev       -> -lsqlite3 (<sqlite3.h>)
    #   libhamlib-dev        -> <hamlib/rig.h> + libhamlib.so.4 (CAT via dlopen)
    PACKAGES+=(
        "libcurl4-openssl-dev"
        "libsqlite3-dev"
        "libhamlib-dev"
    )

    # Valfria paket för delvis statisk / helt statisk länkning (--static):
    if [ "$INSTALL_STATIC" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till utvecklingspaket för statisk/delvis statisk länkning..."
        for spkg in "libssl-dev" "zlib1g-dev" "libbrotli-dev"; do
            if [ "$DRY_RUN" -eq 1 ] || apt_pkg_exists "$spkg"; then
                PACKAGES+=("$spkg")
            fi
        done
    fi

    # Valfria LaTeX-paket för PDF-manualen (manual/manual.tex):
    #   texlive-latex-base        -> pdflatex, geometry, hyperref, tabularx, standard-LaTeX
    #   texlive-latex-recommended -> parskip, booktabs, microtype, xcolor
    #   texlive-latex-extra       -> enumitem, fontaxes, xstring m.fl.
    #   texlive-lang-european     -> [swedish]{babel} (svensk avstavning & rubriker)
    #   texlive-fonts-recommended -> zapfding/pifont, grundläggande PostScript-typsnitt
    #   texlive-fonts-extra       -> newpxtext & newpxmath (används i manual/manual.tex)
    if [ "$INSTALL_LATEX" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till TeX Live / LaTeX-paket för manual/manual.pdf..."
        PACKAGES+=(
            "texlive-latex-base"
            "texlive-latex-recommended"
            "texlive-latex-extra"
            "texlive-lang-european"
            "texlive-fonts-recommended"
            "texlive-fonts-extra"
        )
        if [ "$DRY_RUN" -eq 1 ] || apt_pkg_exists "cm-super-minimal"; then
            PACKAGES+=("cm-super-minimal")
        fi
    fi

    echo -e "${BLUE}[INFO]${RESET} Installerar paket: ${BOLD}${PACKAGES[*]}${RESET}"
    if [ "$AUTO_YES" -eq 1 ]; then
        run_cmd $SUDO apt-get install -y "${PACKAGES[@]}"
    else
        run_cmd $SUDO apt-get install "${PACKAGES[@]}"
    fi
}

# ==============================================================================
# 2. Red Hat / Fedora / RHEL / CentOS Stream / Rocky / AlmaLinux (DNF / YUM)
# ==============================================================================
install_fedora_rhel() {
    # Välj dnf om tillgängligt, annars yum (för äldre RHEL/CentOS 7)
    local PKG_MGR="dnf"
    if [ "$DRY_RUN" -eq 0 ] && ! command -v dnf >/dev/null 2>&1; then
        if command -v yum >/dev/null 2>&1; then
            PKG_MGR="yum"
        else
            echo -e "${RED}[FEL]${RESET} Varken 'dnf' eller 'yum' hittades på detta Red Hat-baserade system."
            exit 1
        fi
    fi

    echo -e "\n${BLUE}[INFO]${RESET} Förbereder installation för Red Hat/Fedora-familjen ($PKG_MGR)..."

    # Grundläggande byggverktyg & utvecklingsheaders enligt ./configure & Makefile:
    #   gcc, make, binutils (strip, ar), tar, gzip, findutils, ca-certificates
    #   pkgconf-pkg-config (eller pkgconfig) -> tillhandahåller pkg-config för ./configure
    #   glibc-devel        -> standard C-headers
    #   ncurses-devel      -> -lncursesw (<ncurses.h>)
    #   libcurl-devel      -> -lcurl (<curl/curl.h>)
    #   sqlite-devel       -> -lsqlite3 (<sqlite3.h>)
    #   hamlib-devel       -> <hamlib/rig.h> + libhamlib.so.4 (CAT via dlopen)
    local PKGCFG_PKG="pkgconf-pkg-config"
    if [ "$DRY_RUN" -eq 0 ] && ! rpm_pkg_available "$PKG_MGR" "pkgconf-pkg-config" && rpm_pkg_available "$PKG_MGR" "pkgconfig"; then
        PKGCFG_PKG="pkgconfig"
    fi

    local PACKAGES=(
        "gcc"
        "make"
        "binutils"
        "tar"
        "gzip"
        "findutils"
        "ca-certificates"
        "$PKGCFG_PKG"
        "glibc-devel"
        "ncurses-devel"
        "libcurl-devel"
        "sqlite-devel"
        "hamlib-devel"
    )

    if [ "$INSTALL_STATIC" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till utvecklings-/statiska paket för statisk/delvis statisk länkning..."
        local STATIC_CANDIDATES=(
            "openssl-devel"
            "zlib-devel"
            "brotli-devel"
            "ncurses-static"
            "sqlite-static"
            "zlib-static"
        )
        if [ "$DRY_RUN" -eq 1 ]; then
            PACKAGES+=("${STATIC_CANDIDATES[@]}")
        else
            for spkg in "${STATIC_CANDIDATES[@]}"; do
                if rpm_pkg_available "$PKG_MGR" "$spkg"; then
                    PACKAGES+=("$spkg")
                fi
            done
        fi
    fi

    # Valfria LaTeX-paket för manual/manual.tex
    if [ "$INSTALL_LATEX" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till TeX Live / LaTeX-paket för manual/manual.pdf..."
        local LATEX_CANDIDATES=(
            "texlive-scheme-basic"
            "texlive-latex"
            "texlive-collection-latex"
            "texlive-collection-latexrecommended"
            "texlive-collection-latexextra"
            "texlive-collection-fontsrecommended"
            "texlive-collection-fontsextra"
            "texlive-babel-swedish"
            "texlive-newpx"
            "texlive-pxfonts"
            "texlive-txfonts"
            "texlive-fontaxes"
            "texlive-xstring"
            "texlive-psnfss"
            "texlive-zapfding"
        )
        if [ "$DRY_RUN" -eq 1 ]; then
            PACKAGES+=("${LATEX_CANDIDATES[@]}")
        else
            for lpkg in "${LATEX_CANDIDATES[@]}"; do
                if rpm_pkg_available "$PKG_MGR" "$lpkg"; then
                    PACKAGES+=("$lpkg")
                fi
            done
        fi
    fi

    echo -e "${BLUE}[INFO]${RESET} Installerar via ${PKG_MGR}: ${BOLD}${PACKAGES[*]}${RESET}"
    if [ "$AUTO_YES" -eq 1 ]; then
        run_cmd $SUDO "$PKG_MGR" install -y "${PACKAGES[@]}"
    else
        run_cmd $SUDO "$PKG_MGR" install "${PACKAGES[@]}"
    fi
}

# ==============================================================================
# 3. Arch Linux / Manjaro / EndeavourOS / Garuda / Artix / CachyOS (Pacman)
# ==============================================================================
install_arch() {
    echo -e "\n${BLUE}[INFO]${RESET} Förbereder installation för Arch-familjen (pacman)..."

    # På Arch Linux ingår utvecklingsheaders direkt i huvudpaketen (ingen -dev split):
    #   base-devel -> gcc, make, binutils (strip), pkgconf m.fl.
    #   pkgconf    -> pkg-config för ./configure
    #   glibc      -> C-standardbiblioteket
    #   ncurses    -> -lncursesw (<ncurses.h>)
    #   curl       -> -lcurl (<curl/curl.h>)
    #   sqlite     -> -lsqlite3 (<sqlite3.h>)
    local PACKAGES=(
        "base-devel"
        "pkgconf"
        "glibc"
        "tar"
        "ca-certificates"
        "ncurses"
        "curl"
        "sqlite"
        "hamlib"
    )

    if [ "$INSTALL_STATIC" -eq 1 ]; then
        PACKAGES+=("openssl" "zlib" "brotli")
    fi

    # LaTeX i Arch Linux delades upp 2023 (gamla "texlive-core" ersattes av
    # "texlive-basic" + modulära paket som speglar TeX Live-samlingarna):
    if [ "$INSTALL_LATEX" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till TeX Live / LaTeX-paket för manual/manual.pdf..."
        PACKAGES+=(
            "texlive-basic"
            "texlive-latex"
            "texlive-latexrecommended"
            "texlive-latexextra"
            "texlive-langeuropean"
            "texlive-fontsrecommended"
            "texlive-fontsextra"
        )
    fi

    echo -e "${BLUE}[INFO]${RESET} Installerar via pacman: ${BOLD}${PACKAGES[*]}${RESET}"
    local PAC_FLAGS=("--needed")
    if [ "$AUTO_YES" -eq 1 ]; then
        PAC_FLAGS+=("--noconfirm")
    fi

    run_cmd $SUDO pacman -Syu "${PAC_FLAGS[@]}" "${PACKAGES[@]}"
}

# ==============================================================================
# 4. openSUSE (Tumbleweed / Leap) / SLES (Zypper)
# ==============================================================================
install_opensuse() {
    echo -e "\n${BLUE}[INFO]${RESET} Förbereder installation för openSUSE/SLES-familjen (zypper)..."
    echo -e "${BLUE}[INFO]${RESET} Uppdaterar paketkällor med zypper refresh..."
    run_cmd $SUDO zypper --non-interactive refresh

    # Baspaket och headers som motsvarar alla flaggor i ./configure & Makefile:
    #   gcc, make, binutils (strip)
    #   pkg-config     -> för ./configure
    #   glibc-devel    -> C-headers & grundläggande libc
    #   ncurses-devel  -> -lncursesw (<ncurses.h>)
    #   libcurl-devel  -> -lcurl (<curl/curl.h>)
    #   sqlite3-devel  -> -lsqlite3 (<sqlite3.h>)
    local PACKAGES=(
        "gcc"
        "make"
        "binutils"
        "tar"
        "gzip"
        "findutils"
        "ca-certificates"
        "pkg-config"
        "glibc-devel"
        "ncurses-devel"
        "libcurl-devel"
        "sqlite3-devel"
        "hamlib-devel"
    )

    if [ "$INSTALL_STATIC" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till utvecklingspaket för statisk/delvis statisk länkning..."
        local STATIC_CANDIDATES=(
            "libopenssl-devel"
            "zlib-devel"
            "libbrotli-devel"
            "zlib-devel-static"
        )
        if [ "$DRY_RUN" -eq 1 ]; then
            PACKAGES+=("${STATIC_CANDIDATES[@]}")
        else
            for spkg in "${STATIC_CANDIDATES[@]}"; do
                if zypper_pkg_available "$spkg"; then
                    PACKAGES+=("$spkg")
                fi
            done
        fi
    fi

    # Valfria LaTeX-paket för manual/manual.tex
    if [ "$INSTALL_LATEX" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till TeX Live / LaTeX-paket för manual/manual.pdf..."
        local LATEX_CANDIDATES=(
            "texlive-latex"
            "texlive-latex-bin"
            "texlive-babel-swedish"
            "texlive-newpx"
            "texlive-pxfonts"
            "texlive-fontaxes"
            "texlive-xstring"
            "texlive-geometry"
            "texlive-microtype"
            "texlive-parskip"
            "texlive-booktabs"
            "texlive-enumitem"
            "texlive-xcolor"
            "texlive-hyperref"
            "texlive-zapfding"
            "texlive-collection-latex"
            "texlive-collection-latexrecommended"
            "texlive-collection-latexextra"
            "texlive-collection-fontsrecommended"
            "texlive-collection-fontsextra"
        )
        if [ "$DRY_RUN" -eq 1 ]; then
            PACKAGES+=("${LATEX_CANDIDATES[@]}")
        else
            for lpkg in "${LATEX_CANDIDATES[@]}"; do
                if zypper_pkg_available "$lpkg"; then
                    PACKAGES+=("$lpkg")
                fi
            done
        fi
    fi

    echo -e "${BLUE}[INFO]${RESET} Installerar via zypper: ${BOLD}${PACKAGES[*]}${RESET}"
    if [ "$AUTO_YES" -eq 1 ]; then
        run_cmd $SUDO zypper --non-interactive install "${PACKAGES[@]}"
    else
        run_cmd $SUDO zypper install "${PACKAGES[@]}"
    fi
}

# ==============================================================================
# 5. Alpine Linux (APK)
# ==============================================================================
install_alpine() {
    echo -e "\n${BLUE}[INFO]${RESET} Förbereder installation för Alpine Linux (apk)..."

    local PACKAGES=(
        "build-base"
        "pkgconf"
        "tar"
        "findutils"
        "ca-certificates"
        "ncurses-dev"
        "curl-dev"
        "sqlite-dev"
        "hamlib-dev"
    )

    if [ "$INSTALL_STATIC" -eq 1 ]; then
        PACKAGES+=(
            "openssl-dev"
            "zlib-dev"
            "brotli-dev"
            "ncurses-static"
            "sqlite-static"
            "curl-static"
            "openssl-libs-static"
            "zlib-static"
            "brotli-static"
        )
    fi

    if [ "$INSTALL_LATEX" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till TeX Live / LaTeX-paket för manual/manual.pdf..."
        PACKAGES+=(
            "texlive"
            "texmf-dist-latexrecommended"
            "texmf-dist-latexextra"
            "texmf-dist-langeuropean"
            "texmf-dist-fontsrecommended"
            "texmf-dist-fontsextra"
        )
    fi

    echo -e "${BLUE}[INFO]${RESET} Installerar via apk: ${BOLD}${PACKAGES[*]}${RESET}"
    run_cmd $SUDO apk update
    run_cmd $SUDO apk add "${PACKAGES[@]}"
}

# ==============================================================================
# 6. Void Linux (XBPS)
# ==============================================================================
install_void() {
    echo -e "\n${BLUE}[INFO]${RESET} Förbereder installation för Void Linux (xbps-install)..."

    local PACKAGES=(
        "base-devel"
        "pkg-config"
        "tar"
        "ca-certificates"
        "ncurses-devel"
        "libcurl-devel"
        "sqlite-devel"
        "hamlib-devel"
    )

    if [ "$INSTALL_STATIC" -eq 1 ]; then
        PACKAGES+=("openssl-devel" "zlib-devel" "brotli-devel")
    fi

    if [ "$INSTALL_LATEX" -eq 1 ]; then
        echo -e "${BLUE}[INFO]${RESET} Lägger till TeX Live / LaTeX-paket för manual/manual.pdf..."
        PACKAGES+=(
            "texlive-bin"
            "texlive-latexrecommended"
            "texlive-latexextra"
            "texlive-langeuropean"
            "texlive-fontsrecommended"
            "texlive-fontsextra"
        )
    fi

    echo -e "${BLUE}[INFO]${RESET} Installerar via xbps-install: ${BOLD}${PACKAGES[*]}${RESET}"
    if [ "$AUTO_YES" -eq 1 ]; then
        run_cmd $SUDO xbps-install -Sy "${PACKAGES[@]}"
    else
        run_cmd $SUDO xbps-install -S "${PACKAGES[@]}"
    fi
}

# ==============================================================================
# Dirigera till rätt installationsfunktion baserat på ID / ID_LIKE / pakethanterare
# ==============================================================================
if [ "$CHECK_ONLY" -eq 0 ]; then
    case "$OS_ID" in
        ubuntu|debian|linuxmint|raspbian|pop|kali|elementary|zorin|neon|mx|devuan|pureos|lmde)
            install_debian_ubuntu
            ;;
        fedora|rhel|centos|rocky|almalinux|ol|nobara|bazzite)
            install_fedora_rhel
            ;;
        arch|manjaro|endeavouros|garuda|artix|cachyos|arcolinux)
            install_arch
            ;;
        opensuse*|sles|sled|tumbleweed|leap)
            install_opensuse
            ;;
        alpine)
            install_alpine
            ;;
        void)
            install_void
            ;;
        *)
            # Sekundär matchning mot ID_LIKE (fångar t.ex. mindre derivat av större distar)
            if [[ "$OS_LIKE" =~ (debian|ubuntu) ]]; then
                install_debian_ubuntu
            elif [[ "$OS_LIKE" =~ (rhel|fedora|centos) ]]; then
                install_fedora_rhel
            elif [[ "$OS_LIKE" =~ (arch) ]]; then
                install_arch
            elif [[ "$OS_LIKE" =~ (suse) ]]; then
                install_opensuse
            elif [[ "$OS_LIKE" =~ (alpine) ]]; then
                install_alpine
            elif [[ "$OS_LIKE" =~ (void) ]]; then
                install_void
            else
                # Sista utväg: identifiera utifrån installerad pakethanterare
                echo -e "${YELLOW}[VARNING]${RESET} Okänd distribution '$OS_ID'. Försöker identifiera pakethanterare..."
                if command -v apt-get >/dev/null 2>&1; then
                    install_debian_ubuntu
                elif command -v dnf >/dev/null 2>&1 || command -v yum >/dev/null 2>&1; then
                    install_fedora_rhel
                elif command -v pacman >/dev/null 2>&1; then
                    install_arch
                elif command -v zypper >/dev/null 2>&1; then
                    install_opensuse
                elif command -v apk >/dev/null 2>&1; then
                    install_alpine
                elif command -v xbps-install >/dev/null 2>&1; then
                    install_void
                else
                    echo -e "${RED}[FEL]${RESET} Kunde inte avgöra vilken pakethanterare som används."
                    echo "Installera manuellt motsvarande paket för ditt system:"
                    echo "  - C11-kompilator (gcc >= 4.9 eller clang >= 3.6), GNU make (>= 3.81), binutils (strip, ar), tar och pkg-config"
                    echo "  - ncursesw >= 5.9 (rekommenderat >= 6.0) utveckling (libncurses-dev / ncurses-devel)"
                    echo "  - libcurl >= 7.32.0 med SSL/TLS + ca-certificates (libcurl4-openssl-dev / libcurl-devel)"
                    echo "  - SQLite3 >= 3.7.0 utveckling (libsqlite3-dev / sqlite-devel)"
                    echo "  - Hamlib 4.x (>= 4.0, < 5.0) för CAT-radiostyrning (libhamlib-dev / hamlib-devel / hamlib)"
                    echo "  - (Valfritt för --enable-partial-static) OpenSSL-, zlib- och brotli-utvecklingspaket"
                    echo "  - (Valfritt för PDF-manual) TeX Live / pdflatex med babel-swedish och newpx (texlive-fonts-extra)"
                    exit 1
                fi
            fi
            ;;
    esac
fi

# ------------------------------------------------------------------------------
# Hjälpfunktion för numerisk versionsjämförelse (returnerar 0 om $1 >= $2)
# ------------------------------------------------------------------------------
ver_ge() {
    local v1="${1%%[^0-9.]*}"
    local v2="${2%%[^0-9.]*}"
    IFS=. read -r a1 a2 a3 _ <<< "${v1}.0.0"
    IFS=. read -r b1 b2 b3 _ <<< "${v2}.0.0"
    a1="${a1:-0}"; a2="${a2:-0}"; a3="${a3:-0}"
    b1="${b1:-0}"; b2="${b2:-0}"; b3="${b3:-0}"
    if [ "$a1" -ne "$b1" ]; then [ "$a1" -gt "$b1" ]; return $?; fi
    if [ "$a2" -ne "$b2" ]; then [ "$a2" -gt "$b2" ]; return $?; fi
    [ "$a3" -ge "$b3" ]
}

# ==============================================================================
# Efterkontroll: Verifiera att verktyg, versioner, C-headers och länkning fungerar
# ==============================================================================
verify_dependencies() {
    echo ""
    echo -e "${BLUE}----------------------------------------------------------------${RESET}"
    echo -e "${BOLD}   Verifierar byggmiljö mot kraven i ./configure och Makefile   ${RESET}"
    echo -e "${BLUE}----------------------------------------------------------------${RESET}"

    local MISSING_TOOLS=0
    local MISSING_HEADERS=0
    local VERSION_ERRORS=0
    local DYN_OK=0

    # 1. Kontrollera kommandoradsverktyg
    local CC_BIN=""
    if command -v gcc >/dev/null 2>&1; then
        CC_BIN="gcc"
    elif command -v clang >/dev/null 2>&1; then
        CC_BIN="clang"
    elif command -v cc >/dev/null 2>&1; then
        CC_BIN="cc"
    fi

    if [ -n "$CC_BIN" ]; then
        echo -e "  ${GREEN}[OK]${RESET} Verktyg: $CC_BIN ($(command -v "$CC_BIN"))"
    else
        echo -e "  ${RED}[SAKNAS]${RESET} Verktyg: gcc / clang (C11-kompilator saknas)"
        MISSING_TOOLS=$((MISSING_TOOLS + 1))
    fi

    for tool in make strip install ar tar; do
        if command -v "$tool" >/dev/null 2>&1; then
            echo -e "  ${GREEN}[OK]${RESET} Verktyg: $tool ($(command -v "$tool"))"
        else
            echo -e "  ${RED}[SAKNAS]${RESET} Verktyg: $tool"
            MISSING_TOOLS=$((MISSING_TOOLS + 1))
        fi
    done

    local PKGCFG=""
    if command -v pkg-config >/dev/null 2>&1; then
        PKGCFG="pkg-config"
    elif command -v pkgconf >/dev/null 2>&1; then
        PKGCFG="pkgconf"
    fi
    if [ -n "$PKGCFG" ]; then
        echo -e "  ${GREEN}[OK]${RESET} Verktyg: $PKGCFG ($(command -v "$PKGCFG"))"
    else
        echo -e "  ${YELLOW}[INFO]${RESET} Verktyg: pkg-config/pkgconf saknas (./configure använder standardflaggor)"
    fi

    if [ -x "${SCRIPT_DIR}/configure" ]; then
        echo -e "  ${GREEN}[OK]${RESET} Skript:  ./configure är körbart"
    else
        echo -e "  ${YELLOW}[VARNING]${RESET} Skript:  ${SCRIPT_DIR}/configure saknas eller saknar kör-rättighet"
    fi

    # Kontrollera pdflatex och nödvändiga LaTeX-paket för manual/manual.tex
    if [ "$INSTALL_LATEX" -eq 1 ] || command -v pdflatex >/dev/null 2>&1; then
        if command -v pdflatex >/dev/null 2>&1; then
            echo -e "  ${GREEN}[OK]${RESET} Verktyg: pdflatex ($(command -v pdflatex))"
            if command -v kpsewhich >/dev/null 2>&1; then
                local MISSING_TEX=()
                for tf in babel.sty swedish.ldf newpxtext.sty newpxmath.sty enumitem.sty booktabs.sty tabularx.sty microtype.sty xcolor.sty hyperref.sty; do
                    if ! kpsewhich "$tf" >/dev/null 2>&1; then
                        MISSING_TEX+=("$tf")
                    fi
                done
                if [ "${#MISSING_TEX[@]}" -eq 0 ]; then
                    echo -e "  ${GREEN}[OK]${RESET} LaTeX:   Alla paket för manual/manual.tex finns (inkl. swedish & newpx)"
                else
                    echo -e "  ${YELLOW}[VARNING]${RESET} LaTeX:   Saknade paket för manual/manual.tex: ${MISSING_TEX[*]}"
                fi
            fi
        else
            echo -e "  ${YELLOW}[SAKNAS]${RESET} Verktyg: pdflatex (PDF-manualen kan inte byggas)"
        fi
    fi

    # 2. Hämta flaggor och kontrollera biblioteksversioner via pkg-config
    local EXTRA_INC_FLAGS=""
    local HAMLIB_INC_FLAGS=""
    local LINK_FLAGS="-lncursesw -lcurl -lsqlite3 -lm -pthread -ldl"
    if [ -n "$PKGCFG" ]; then
        local NC_LIBS="-lncursesw"
        local CU_LIBS="-lcurl"
        local SQ_LIBS="-lsqlite3"
        if "$PKGCFG" --exists ncursesw >/dev/null 2>&1; then
            EXTRA_INC_FLAGS="$EXTRA_INC_FLAGS $("$PKGCFG" --cflags ncursesw 2>/dev/null || true)"
            NC_LIBS="$("$PKGCFG" --libs ncursesw 2>/dev/null || echo "-lncursesw")"
            local NC_VER
            NC_VER="$("$PKGCFG" --modversion ncursesw 2>/dev/null || true)"
            if [ -n "$NC_VER" ]; then
                if ! ver_ge "$NC_VER" "5.9"; then
                    echo -e "  ${RED}[FÖR GAMMAL]${RESET} ncursesw $NC_VER (kräver >= 5.9, rekommenderat >= 6.0)"
                    VERSION_ERRORS=$((VERSION_ERRORS + 1))
                elif ! ver_ge "$NC_VER" "6.0"; then
                    echo -e "  ${YELLOW}[VARNING]${RESET} ncursesw $NC_VER (fungerar, men >= 6.0 rekommenderas för mushjul-ned)"
                else
                    echo -e "  ${GREEN}[OK]${RESET} Version: ncursesw $NC_VER (>= 6.0)"
                fi
            fi
        fi
        if "$PKGCFG" --exists libcurl >/dev/null 2>&1; then
            EXTRA_INC_FLAGS="$EXTRA_INC_FLAGS $("$PKGCFG" --cflags libcurl 2>/dev/null || true)"
            CU_LIBS="$("$PKGCFG" --libs libcurl 2>/dev/null || echo "-lcurl")"
            local CU_VER
            CU_VER="$("$PKGCFG" --modversion libcurl 2>/dev/null || true)"
            if [ -n "$CU_VER" ]; then
                if ! ver_ge "$CU_VER" "7.32.0"; then
                    echo -e "  ${RED}[FÖR GAMMAL]${RESET} libcurl $CU_VER (kräver >= 7.32.0 för CURLOPT_XFERINFOFUNCTION)"
                    VERSION_ERRORS=$((VERSION_ERRORS + 1))
                else
                    echo -e "  ${GREEN}[OK]${RESET} Version: libcurl $CU_VER (>= 7.32.0)"
                fi
            fi
        fi
        if "$PKGCFG" --exists sqlite3 >/dev/null 2>&1; then
            EXTRA_INC_FLAGS="$EXTRA_INC_FLAGS $("$PKGCFG" --cflags sqlite3 2>/dev/null || true)"
            SQ_LIBS="$("$PKGCFG" --libs sqlite3 2>/dev/null || echo "-lsqlite3")"
            local SQ_VER
            SQ_VER="$("$PKGCFG" --modversion sqlite3 2>/dev/null || true)"
            if [ -n "$SQ_VER" ]; then
                if ! ver_ge "$SQ_VER" "3.7.0"; then
                    echo -e "  ${RED}[FÖR GAMMAL]${RESET} sqlite3 $SQ_VER (kräver >= 3.7.0 för WAL-läge)"
                    VERSION_ERRORS=$((VERSION_ERRORS + 1))
                else
                    echo -e "  ${GREEN}[OK]${RESET} Version: sqlite3 $SQ_VER (>= 3.7.0)"
                fi
            fi
        fi
        if "$PKGCFG" --exists hamlib >/dev/null 2>&1; then
            HAMLIB_INC_FLAGS="$("$PKGCFG" --cflags hamlib 2>/dev/null || true)"
            local HL_VER
            HL_VER="$("$PKGCFG" --modversion hamlib 2>/dev/null || true)"
            if [ -n "$HL_VER" ]; then
                if ! ver_ge "$HL_VER" "4.0.0"; then
                    echo -e "  ${YELLOW}[FÖR GAMMAL]${RESET} hamlib $HL_VER (CAT kräver Hamlib 4.x / libhamlib.so.4)"
                elif ver_ge "$HL_VER" "5.0.0"; then
                    echo -e "  ${YELLOW}[VARNING]${RESET} hamlib $HL_VER (UEI-Logg laddar libhamlib.so.4; ABI 5 stöds ej än)"
                else
                    echo -e "  ${GREEN}[OK]${RESET} Version: hamlib $HL_VER (4.x ABI)"
                fi
            fi
        fi
        LINK_FLAGS="$NC_LIBS $CU_LIBS $SQ_LIBS -lm -pthread -ldl"
    fi

    # 3. Kontrollera nödvändiga C-headers via kompilatorns faktiska sökvägar
    if [ -n "$CC_BIN" ]; then
        local C_DEFS="-std=c11 -D_DEFAULT_SOURCE -D_XOPEN_SOURCE_EXTENDED"
        local HEADERS=(
            "ncurses.h"
            "curl/curl.h"
            "sqlite3.h"
            "pthread.h"
            "math.h"
            "dlfcn.h"
            "stdatomic.h"
        )
        for hdr in "${HEADERS[@]}"; do
            # shellcheck disable=SC2086
            if echo "#include <${hdr}>" | "$CC_BIN" -E -x c $C_DEFS $EXTRA_INC_FLAGS - >/dev/null 2>&1; then
                echo -e "  ${GREEN}[OK]${RESET} Header:  <${hdr}>"
            else
                echo -e "  ${RED}[SAKNAS]${RESET} Header:  <${hdr}>"
                MISSING_HEADERS=$((MISSING_HEADERS + 1))
            fi
        done

        # Valfri men rekommenderad header: <hamlib/rig.h>
        # shellcheck disable=SC2086
        if echo "#include <hamlib/rig.h>" | "$CC_BIN" -E -x c $C_DEFS $EXTRA_INC_FLAGS $HAMLIB_INC_FLAGS - >/dev/null 2>&1; then
            echo -e "  ${GREEN}[OK]${RESET} Header:  <hamlib/rig.h> (CAT-radiostyrning)"
        else
            echo -e "  ${YELLOW}[VALFRI]${RESET} Header:  <hamlib/rig.h> saknas (CAT-radiostyrning inaktiveras)"
        fi

        # 4. Verifiera verklig dynamisk länkning mot delade bibliotek
        local tmp_bin
        tmp_bin="$(mktemp "${TMPDIR:-/tmp}/ueilogg_verify_XXXXXX")"
        local probe_src='
#include <ncurses.h>
#include <curl/curl.h>
#include <sqlite3.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <math.h>
int main(void) {
    _Atomic int x = 1;
    wint_t w = 0;
    (void)atomic_load(&x);
    (void)curl_global_init(0);
    (void)sqlite3_libversion();
    (void)sqlite3_backup_init;
    (void)get_wch;
    (void)set_escdelay;
    (void)dlopen;
    (void)w;
    return (int)llround(0.0);
}
'
        # shellcheck disable=SC2086
        if printf '%s\n' "$probe_src" | \
            "$CC_BIN" -x c - $C_DEFS $EXTRA_INC_FLAGS $LINK_FLAGS -o "$tmp_bin" >/dev/null 2>&1; then
            DYN_OK=1
            echo -e "  ${GREEN}[OK]${RESET} Länkning: Dynamisk länkning fungerar ($LINK_FLAGS)"
        else
            echo -e "  ${RED}[SAKNAS]${RESET} Länkning: Dynamisk länkning misslyckades ($LINK_FLAGS)"
        fi
        rm -f "$tmp_bin"
    fi

    echo ""
    if [ "$MISSING_TOOLS" -eq 0 ] && [ "$MISSING_HEADERS" -eq 0 ] && [ "$VERSION_ERRORS" -eq 0 ] && [ "$DYN_OK" -eq 1 ]; then
        echo -e "${GREEN}[OK]${RESET} ${BOLD}Alla byggberoenden är på plats och redo för ./configure & make!${RESET}"
        return 0
    else
        echo -e "${RED}[VARNING]${RESET} Vissa verktyg, versioner, headerfiler eller länkbibliotek saknas eller är för gamla."
        echo "          Kontrollera utskriften ovan innan du kör './configure' eller 'make'."
        return 1
    fi
}

if [ "$DRY_RUN" -eq 0 ]; then
    verify_dependencies
else
    echo ""
    echo -e "${CYAN}[DRY-RUN]${RESET} Klar (ingen verifiering kördes eftersom inga paket installerades)."
fi

echo ""
echo "Du kan nu konfigurera, bygga och testa projektet med:"
echo -e "  ${BOLD}./configure${RESET}       (konfigurerar prefix, kompilator, versionskontroller m.m.)"
echo -e "  ${BOLD}make${RESET}              (bygger bin/ueilogg, bin/dxcc, bin/testing och manual)"
echo -e "  ${BOLD}make check${RESET}        (kör den automatiserade testsviten)"
echo -e "  ${BOLD}sudo make install${RESET} (installerar ueilogg, dxcc, dxcc.txt och manual)"
echo -e "  ${BOLD}./bin/ueilogg${RESET}     (startar loggboksprogrammet lokalt)"
echo -e "  ${BOLD}./bin/dxcc help${RESET}   (kör DXCC-hjälpverktyget lokalt)"
echo ""
