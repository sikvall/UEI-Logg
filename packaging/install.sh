#!/bin/sh
#
# Installationsskript för UEI-Logg (release-paket utan .deb/.rpm/.pkg/.apk)
# Detekterar automatiskt operativsystem, miljö och rätt kataloger enligt FHS/XDG/BSD.
#

set -eu

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"

MODE=""
PREFIX=""
DESTDIR=""
UNINSTALL=0
DRY_RUN=0

usage() {
	cat <<'EOF'
Användning: ./install.sh [alternativ]

Installerar UEI-Logg (binärer, dxcc.txt, mansidor, manual och skrivbordsgenväg)
i rätt kataloger för ditt operativsystem och din miljö.

Alternativ:
  --system          Installera systembrett (standard om du kör som root, t.ex. med sudo)
  --user            Installera för aktuell användare i ~/.local (standard utan root)
  --prefix=KATALOG  Ange eget installationsprefix (t.ex. /usr/local eller ~/.local)
  --destdir=KATALOG Rotkatalog för staging/paketering
  --uninstall       Avinstallera tidigare installerade filer från valt prefix
  --dry-run         Visa vad som skulle göras utan att ändra några filer
  -h, --help        Visa denna hjälptext

Exempel:
  sudo ./install.sh                  # Systembred installation i /usr/local
  ./install.sh                       # Användarinstallation i ~/.local
  ./install.sh --prefix=/opt/ueilogg # Anpassat prefix
  sudo ./install.sh --uninstall      # Avinstallera systembred installation
EOF
}

for arg in "$@"; do
	case "$arg" in
	--system)
		MODE="system"
		;;
	--user)
		MODE="user"
		;;
	--prefix=*)
		PREFIX="${arg#--prefix=}"
		;;
	--destdir=*)
		DESTDIR="${arg#--destdir=}"
		;;
	--uninstall)
		UNINSTALL=1
		;;
	--dry-run)
		DRY_RUN=1
		;;
	-h|--help)
		usage
		exit 0
		;;
	*)
		echo "Fel: Okänt alternativ '$arg'." >&2
		echo "Kör '$0 --help' för hjälp." >&2
		exit 1
		;;
	esac
done

# Identifiera operativsystem och arkitektur
OS_NAME="$(uname -s 2>/dev/null || echo Linux)"
ARCH_NAME="$(uname -m 2>/dev/null || echo unknown)"
UID_NUM="$(id -u)"

# Avgör systembrett vs användarlokalt läge om inget angetts
if [ -z "$MODE" ]; then
	if [ -n "$PREFIX" ]; then
		MODE="custom"
	elif [ -n "${TERMUX_PREFIX:-}" ] && [ -d "${TERMUX_PREFIX:-}" ]; then
		MODE="termux"
	elif [ "$UID_NUM" -eq 0 ]; then
		MODE="system"
	else
		MODE="user"
	fi
fi

if [ "$MODE" = "system" ] && [ "$UID_NUM" -ne 0 ] && [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ]; then
	echo "Fel: --system kräver root-rättigheter. Kör med 'sudo $0 --system' eller använd '--user'." >&2
	exit 1
fi

# Bestäm plattformsspecifika sökvägar
INSTALL_DESKTOP=1
case "$MODE" in
termux)
	PREFIX="${PREFIX:-$TERMUX_PREFIX}"
	BINDIR="$PREFIX/bin"
	DATADIR="$PREFIX/share/ueilogg"
	DOCDIR="$PREFIX/share/doc/ueilogg"
	MANDIR="$PREFIX/share/man"
	APPDIR=""
	INSTALL_DESKTOP=0
	;;
user)
	if [ -n "$PREFIX" ]; then
		XDG_DATA="$PREFIX/share"
	else
		PREFIX="$HOME/.local"
		XDG_DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
	fi
	BINDIR="$PREFIX/bin"
	DATADIR="$XDG_DATA/ueilogg"
	DOCDIR="$XDG_DATA/doc/ueilogg"
	MANDIR="$XDG_DATA/man"
	APPDIR="$XDG_DATA/applications"
	if [ "$OS_NAME" = "Darwin" ]; then
		INSTALL_DESKTOP=0
	fi
	;;
system|custom)
	if [ -z "$PREFIX" ]; then
		case "$OS_NAME" in
		Darwin)
			if [ "$ARCH_NAME" = "arm64" ] && [ -d "/opt/homebrew" ]; then
				PREFIX="/opt/homebrew"
			else
				PREFIX="/usr/local"
			fi
			;;
		*)
			PREFIX="/usr/local"
			;;
		esac
	fi
	BINDIR="$PREFIX/bin"
	DATADIR="$PREFIX/share/ueilogg"
	DOCDIR="$PREFIX/share/doc/ueilogg"
	case "$OS_NAME" in
	FreeBSD|OpenBSD|NetBSD|DragonFly)
		MANDIR="$PREFIX/man"
		APPDIR="$PREFIX/share/applications"
		;;
	Darwin)
		MANDIR="$PREFIX/share/man"
		APPDIR=""
		INSTALL_DESKTOP=0
		;;
	*)
		MANDIR="$PREFIX/share/man"
		APPDIR="$PREFIX/share/applications"
		;;
	esac
	;;
esac

# Applicera eventuell DESTDIR
T_BINDIR="${DESTDIR}${BINDIR}"
T_DATADIR="${DESTDIR}${DATADIR}"
T_DOCDIR="${DESTDIR}${DOCDIR}"
T_MANDIR="${DESTDIR}${MANDIR}"
T_APPDIR="${DESTDIR}${APPDIR}"

run_cmd() {
	if [ "$DRY_RUN" -eq 1 ]; then
		echo "[dry-run] $*"
	else
		"$@"
	fi
}

# Hjälpfunktion för att hitta källfil i både release- och tarball-struktur
find_src() {
	for rel in "$@"; do
		if [ -f "$SCRIPT_DIR/$rel" ]; then
			printf '%s\n' "$SCRIPT_DIR/$rel"
			return 0
		fi
	done
	return 1
}

# Hjälpfunktion för att hitta källkatalog i både release- och tarball-struktur
find_src_dir() {
	for rel in "$@"; do
		if [ -d "$SCRIPT_DIR/$rel" ]; then
			printf '%s\n' "$SCRIPT_DIR/$rel"
			return 0
		fi
	done
	return 1
}

if [ "$UNINSTALL" -eq 1 ]; then
	echo "=== Avinstallerar UEI-Logg från $PREFIX ($OS_NAME) ==="
	run_cmd rm -f "$T_BINDIR/ueilogg" "$T_BINDIR/dxcc"
	run_cmd rm -f "$T_MANDIR/man1/ueilogg.1" "$T_MANDIR/man1/dxcc.1"
	run_cmd rm -f "$T_MANDIR/sv/man1/ueilogg.1" "$T_MANDIR/sv/man1/dxcc.1"
	if [ -n "$APPDIR" ]; then
		run_cmd rm -f "$T_APPDIR/ueilogg.desktop"
	fi
	run_cmd rm -rf "$T_DATADIR" "$T_DOCDIR"
	if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && [ -n "$APPDIR" ] && command -v update-desktop-database >/dev/null 2>&1; then
		update-desktop-database "$T_APPDIR" 2>/dev/null || true
	fi
	echo "Avinstallation klar."
	exit 0
fi

# Verifiera att nödvändiga binärer finns
SRC_UEILOGG="$(find_src bin/ueilogg || true)"
SRC_DXCC="$(find_src bin/dxcc || true)"
if [ -z "$SRC_UEILOGG" ] || [ -z "$SRC_DXCC" ]; then
	echo "Fel: Kunde inte hitta bin/ueilogg och bin/dxcc i $SCRIPT_DIR." >&2
	echo "Kör skriptet från den uppackade release-katalogen." >&2
	exit 1
fi

SRC_DXCC_TXT="$(find_src share/dxcc.txt share/ueilogg/dxcc.txt dxcc.txt || true)"
SRC_CONTESTS_DIR="$(find_src_dir share/contests share/ueilogg/contests contests || true)"
SRC_MAN_UEI="$(find_src man/man1/ueilogg.1 share/man/man1/ueilogg.1 man/en/ueilogg.1 man/ueilogg.1 || true)"
SRC_MAN_DXCC="$(find_src man/man1/dxcc.1 share/man/man1/dxcc.1 man/en/dxcc.1 man/dxcc.1 || true)"
SRC_MAN_SV_UEI="$(find_src man/sv/man1/ueilogg.1 share/man/sv/man1/ueilogg.1 man/ueilogg.1 || true)"
SRC_MAN_SV_DXCC="$(find_src man/sv/man1/dxcc.1 share/man/sv/man1/dxcc.1 man/dxcc.1 || true)"
SRC_DESKTOP="$(find_src share/ueilogg.desktop share/applications/ueilogg.desktop packaging/ueilogg.desktop || true)"
SRC_README="$(find_src doc/README.md share/doc/ueilogg/README.md README.md || true)"
SRC_README_EN="$(find_src doc/README.en.md share/doc/ueilogg/README.en.md README.en.md || true)"
SRC_RELEASENOTES="$(find_src doc/RELEASENOTES.md share/doc/ueilogg/RELEASENOTES.md RELEASENOTES.md || true)"
SRC_RELEASENOTES_EN="$(find_src doc/RELEASENOTES.en.md share/doc/ueilogg/RELEASENOTES.en.md RELEASENOTES.en.md || true)"
SRC_CHANGELOG="$(find_src doc/CHANGELOG.md share/doc/ueilogg/CHANGELOG.md CHANGELOG.md || true)"
SRC_LICENSE="$(find_src doc/LICENSE share/doc/ueilogg/copyright LICENSE || true)"
SRC_MANUAL_PDF="$(find_src manual/UEI-Logg-manual-sv.pdf share/doc/ueilogg/UEI-Logg-manual-sv.pdf || true)"
SRC_MANUAL_EN_PDF="$(find_src manual/UEI-Logg-manual-en.pdf share/doc/ueilogg/UEI-Logg-manual-en.pdf || true)"
SRC_PROTOCOL_PDF="$(find_src manual/protocol.pdf share/doc/ueilogg/protocol.pdf || true)"

echo "=== Installerar UEI-Logg ($OS_NAME / $ARCH_NAME) ==="
echo "  Läge:         $MODE"
echo "  Binärer:      $T_BINDIR"
echo "  Datafiler:    $T_DATADIR"
echo "  Mansidor:     $T_MANDIR/man1"
echo "  Dokument:     $T_DOCDIR"
if [ "$INSTALL_DESKTOP" -eq 1 ] && [ -n "$SRC_DESKTOP" ]; then
	echo "  Skrivbord:    $T_APPDIR"
fi

run_cmd install -d "$T_BINDIR" "$T_DATADIR" "$T_DOCDIR" "$T_MANDIR/man1" "$T_MANDIR/sv/man1"
if [ "$INSTALL_DESKTOP" -eq 1 ] && [ -n "$SRC_DESKTOP" ] && [ -n "$APPDIR" ]; then
	run_cmd install -d "$T_APPDIR"
fi

run_cmd install -m 755 "$SRC_UEILOGG" "$T_BINDIR/ueilogg"
run_cmd install -m 755 "$SRC_DXCC" "$T_BINDIR/dxcc"

if [ -n "$SRC_DXCC_TXT" ]; then
	run_cmd install -m 644 "$SRC_DXCC_TXT" "$T_DATADIR/dxcc.txt"
fi
if [ -n "$SRC_CONTESTS_DIR" ]; then
	run_cmd install -d "$T_DATADIR/contests"
	for cf in "$SRC_CONTESTS_DIR"/*.contest; do
		if [ -f "$cf" ]; then
			run_cmd install -m 644 "$cf" "$T_DATADIR/contests/$(basename "$cf")"
		fi
	done
fi
if [ -n "$SRC_MAN_UEI" ]; then
	run_cmd install -m 644 "$SRC_MAN_UEI" "$T_MANDIR/man1/ueilogg.1"
fi
if [ -n "$SRC_MAN_DXCC" ]; then
	run_cmd install -m 644 "$SRC_MAN_DXCC" "$T_MANDIR/man1/dxcc.1"
fi
if [ -n "$SRC_MAN_SV_UEI" ]; then
	run_cmd install -m 644 "$SRC_MAN_SV_UEI" "$T_MANDIR/sv/man1/ueilogg.1"
fi
if [ -n "$SRC_MAN_SV_DXCC" ]; then
	run_cmd install -m 644 "$SRC_MAN_SV_DXCC" "$T_MANDIR/sv/man1/dxcc.1"
fi
if [ "$INSTALL_DESKTOP" -eq 1 ] && [ -n "$SRC_DESKTOP" ] && [ -n "$APPDIR" ]; then
	run_cmd install -m 644 "$SRC_DESKTOP" "$T_APPDIR/ueilogg.desktop"
fi
if [ -n "$SRC_README" ]; then
	run_cmd install -m 644 "$SRC_README" "$T_DOCDIR/README.md"
fi
if [ -n "$SRC_README_EN" ]; then
	run_cmd install -m 644 "$SRC_README_EN" "$T_DOCDIR/README.en.md"
fi
if [ -n "$SRC_RELEASENOTES" ]; then
	run_cmd install -m 644 "$SRC_RELEASENOTES" "$T_DOCDIR/RELEASENOTES.md"
fi
if [ -n "$SRC_RELEASENOTES_EN" ]; then
	run_cmd install -m 644 "$SRC_RELEASENOTES_EN" "$T_DOCDIR/RELEASENOTES.en.md"
fi
if [ -n "$SRC_CHANGELOG" ]; then
	run_cmd install -m 644 "$SRC_CHANGELOG" "$T_DOCDIR/CHANGELOG.md"
fi
if [ -n "$SRC_LICENSE" ]; then
	run_cmd install -m 644 "$SRC_LICENSE" "$T_DOCDIR/copyright"
fi
if [ -n "$SRC_MANUAL_PDF" ]; then
	run_cmd install -m 644 "$SRC_MANUAL_PDF" "$T_DOCDIR/UEI-Logg-manual-sv.pdf"
fi
if [ -n "$SRC_MANUAL_EN_PDF" ]; then
	run_cmd install -m 644 "$SRC_MANUAL_EN_PDF" "$T_DOCDIR/UEI-Logg-manual-en.pdf"
fi
if [ -n "$SRC_PROTOCOL_PDF" ]; then
	run_cmd install -m 644 "$SRC_PROTOCOL_PDF" "$T_DOCDIR/protocol.pdf"
fi

# Uppdatera systemdatabaser om tillämpligt
if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ]; then
	if [ "$INSTALL_DESKTOP" -eq 1 ] && [ -n "$APPDIR" ] && command -v update-desktop-database >/dev/null 2>&1; then
		update-desktop-database "$T_APPDIR" 2>/dev/null || true
	fi
	if [ "$UID_NUM" -eq 0 ] && [ "$OS_NAME" = "Linux" ] && command -v mandb >/dev/null 2>&1; then
		mandb -q 2>/dev/null || true
	fi
fi

# Kontrollera runtime-bibliotek med ldd om tillgängligt
if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && command -v ldd >/dev/null 2>&1; then
	MISSING_LIBS="$(ldd "$T_BINDIR/ueilogg" 2>/dev/null | grep "not found" || true)"
	if [ -n "$MISSING_LIBS" ]; then
		echo ""
		echo "VARNING: Följande dynamiska bibliotek saknas på systemet:" >&2
		echo "$MISSING_LIBS" >&2
		echo "Installera runtime-paketen för ncursesw, libcurl och sqlite3." >&2
	fi
fi

# Kontrollera valfritt Hamlib-stöd för CAT-radiostyrning
if [ "$DRY_RUN" -eq 0 ] && [ -z "$DESTDIR" ] && command -v ldconfig >/dev/null 2>&1; then
	if ! ldconfig -p 2>/dev/null | grep -q 'libhamlib\.so\.4'; then
		echo ""
		echo "Notering: libhamlib.so.4 hittades inte – UEI-Logg fungerar ändå,"
		echo "men installera libhamlib4t64/hamlib för radiostyrning (CAT)."
	fi
fi
echo ""
echo "Tips för USB-radiostyrning (CAT) på Linux:"
echo "  sudo usermod -aG dialout \$USER && newgrp dialout"

# Tips om PATH vid användarinstallation
case ":$PATH:" in
*":$BINDIR:"*)
	;;
*)
	echo ""
	echo "Notering: '$BINDIR' finns inte i din PATH."
	echo "Lägg till följande i ~/.bashrc eller ~/.profile:"
	echo "  export PATH=\"$BINDIR:\$PATH\""
	;;
esac

echo ""
echo "Installation klar! Starta programmet med: ueilogg"
