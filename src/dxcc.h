/**
 * @file dxcc.h
 * @brief DXCC-databashantering, prefixuppslag och landstillhörighet.
 */

#ifndef DXCC_H
#define DXCC_H

#include "qsolog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Källa för automatiskt gissad CQ- och ITU-zon.
 */
typedef enum {
	ZONE_SRC_NONE = 0,
	ZONE_SRC_DXCC_CALL,
	ZONE_SRC_DXCC_LOCATOR,
	ZONE_SRC_PORTABLE_LOCATOR,
	ZONE_SRC_LOCATOR_ONLY
} ZoneGuessSource;

/**
 * @brief Resultat från offline-gissning av CQ-zon och ITU-zon.
 */
typedef struct {
	int cq_zone;
	int itu_zone;
	ZoneGuessSource source;
	char country[64];
} ZoneGuessResult;

/**
 * @brief Läser in DXCC-prefixdatabas från textfil (t.ex. dxcc.txt).
 * @param filename Sökväg till DXCC-filen.
 */
void load_dxcc_file(const char *filename);

/**
 * @brief Frigör allokerat minne för DXCC-databasen.
 */
void free_dxcc_db(void);

/**
 * @brief Slår upp DXCC-land för en given anropssignal.
 * @param call_in Inkommande signal (t.ex. "SM5UEI" eller "LA/SM5UEI/P").
 * @param out Buffer för det identifierade DXCC-landets namn.
 * @param out_sz Storlek på målbuffer.
 */
void lookup_dxcc(const char *call_in, char *out, size_t out_sz);

/**
 * @brief Returnerar lokaliserat visningsnamn för ett lagrat DXCC-land (nollkopierande).
 *
 * Lagrat och exporterat DXCC-namn (t.ex. "Sverige") ändras aldrig; denna funktion
 * översätter enbart visningen efter aktivt språk (i18n_lang()) med hjälp av
 * inläst @E:-metadata i DXCC-tabellen. Svenska visar name_sv; övriga språk
 * visar name_en eftersom dxcc.txt bara lagrar svenska och engelska namn.
 *
 * @param stored Lagrat DXCC-namn (får vara NULL eller tomt).
 * @return Pekare till namn i DXCC-tabellen eller till stored (aldrig NULL).
 */
const char *dxcc_display_name(const char *stored);

/**
 * @brief Slår upp tvåbokstavskod för kontinent (EU, NA, SA, AF, AS, OC) via DXCC-databasen.
 * @param call_in Inkommande anropssignal.
 * @param cont_out Utdatabuffer för kontinentkod (minst 3 byte).
 * @param out_sz Storlek på utdatabuffert.
 * @return 1 om kontinent hittades, annars 0.
 */
int lookup_dxcc_continent(const char *call_in, char *cont_out, size_t out_sz);

/**
 * @brief Gissar CQ-zon och ITU-zon utifrån anropssignal och Maidenhead-lokator.
 *
 * Läser enzonsländer exakt från offline-@E:-metadata i dxcc.txt via anropssignalen,
 * och förfinar med Maidenhead-lokatorn (locator_to_latlon()) för flerzonsländer,
 * portabelkörning utomlands eller om anropssignal saknas/är okänd.
 *
 * @param call_in    Anropssignal (kan vara NULL eller tom sträng).
 * @param gridsquare Maidenhead-lokator (kan vara NULL eller tom sträng).
 * @param out        Resultatstruktur som fylls med zoner, källa och landsnamn.
 * @return 1 om giltig CQ- och ITU-zon kunde bestämmas, annars 0.
 */
int guess_cq_itu_zones(const char *call_in, const char *gridsquare,
		       ZoneGuessResult *out);

#ifdef __cplusplus
}
#endif

#endif /* DXCC_H */
