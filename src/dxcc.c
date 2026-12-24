/**
 * @file dxcc.c
 * @brief Implementation av DXCC-uppslagning med prefix- och exakt matchning samt hantering av portabelsuffix.
 */

#include "dxcc.h"
#include "qrb.h"
#include "util.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* Struktur för en DXCC-regel */
typedef struct {
	char key[32];
	char country[64];
} DxccRule;

/* Metadata för ett DXCC-land inläst från @E:-rader i dxcc.txt */
typedef struct {
	int adif;
	char cont[4];
	int cq_zone;
	int itu_zone;
	double lat;
	double lon; /* Öst positiv (+), väst negativ (-) som locator_to_latlon() */
	char primary_pfx[16];
	char name_en[64];
	char name_sv[64];
} DxccEntity;

/* Databas över inlästa DXCC-regler */
typedef struct {
	DxccRule *prefixes;
	size_t prefix_count;
	size_t prefix_cap;

	DxccRule *exacts;
	size_t exact_count;
	size_t exact_cap;

	DxccEntity *entities;
	size_t entity_count;
	size_t entity_cap;
} DxccDatabase;

static DxccDatabase g_dxcc_db;

/**
 * @brief Jämförelsefunktion för qsort som sorterar regler alfabetiskt för O(log N) bsearch.
 */
static int cmp_dxcc_key_asc(const void *a, const void *b)
{
	const DxccRule *pa = (const DxccRule *)a;
	const DxccRule *pb = (const DxccRule *)b;
	return strcmp(pa->key, pb->key);
}

/**
 * @brief Kontrollerar om ett DXCC-undantag har högre precision vid delat svenskt landsnamn.
 */
static void parse_entity_metadata_line(const char *p)
{
	if (strncmp(p, "# @E:", 5) != 0) return;

	char buf[512];
	copy_str(buf, sizeof(buf), p + 5);

	char *fields[10];
	int count = 0;
	char *cur = buf;
	while (count < 10) {
		fields[count++] = cur;
		if (count == 10) break;
		char *colon = strchr(cur, ':');
		if (colon == NULL) break;
		*colon = '\0';
		cur = colon + 1;
	}
	if (count < 10) return;

	int adif = atoi(fields[0]);
	int cq = atoi(fields[2]);
	int itu = atoi(fields[3]);
	if (cq <= 0 || cq > 40 || itu <= 0 || itu > 90) return;
	if (fields[9][0] == '\0') return;

	if (g_dxcc_db.entity_count >= g_dxcc_db.entity_cap) {
		size_t ncap = (g_dxcc_db.entity_cap == 0) ? 256 : g_dxcc_db.entity_cap * 2;
		DxccEntity *narr = realloc(g_dxcc_db.entities, ncap * sizeof(DxccEntity));
		if (!narr) return;
		g_dxcc_db.entities = narr;
		g_dxcc_db.entity_cap = ncap;
	}

	DxccEntity *ent = &g_dxcc_db.entities[g_dxcc_db.entity_count++];
	memset(ent, 0, sizeof(*ent));
	ent->adif = adif;
	copy_str(ent->cont, sizeof(ent->cont), fields[1]);
	ent->cq_zone = cq;
	ent->itu_zone = itu;
	ent->lat = parse_double_c(fields[4], NULL);
	/* AD1C/@E:-latitud/longitud anger väst som +, medan locator_to_latlon() använder öst + */
	ent->lon = -parse_double_c(fields[5], NULL);
	copy_str(ent->primary_pfx, sizeof(ent->primary_pfx), fields[7]);
	to_upper_str(ent->primary_pfx);
	copy_str(ent->name_en, sizeof(ent->name_en), fields[8]);
	copy_str(ent->name_sv, sizeof(ent->name_sv), fields[9]);
}

/**
 * @brief Läser in DXCC-tabellen från dxcc.txt (semikolonseparerat format: PREFIX;LAND eller =SIGNAL;LAND samt # @E:-metadata).
 * @param filename Sökvägen till filen.
 */
void load_dxcc_file(const char *filename)
{
	free_dxcc_db();

	const char *target = (filename && filename[0]) ? filename : get_dxcc_file_path();
	FILE *fp = fopen(target, "r");
	if (fp == NULL) {
		/* Försök hitta filen i samma katalog som den körbara filen */
		char exe_dir_path[PATH_MAX];
		ssize_t len = readlink("/proc/self/exe", exe_dir_path, sizeof(exe_dir_path) - 1);
		if (len > 0) {
			exe_dir_path[len] = '\0';
			char *slash = strrchr(exe_dir_path, '/');
			if (slash != NULL) {
				*(slash + 1) = '\0';
				strncat(exe_dir_path, get_path_basename(target),
					sizeof(exe_dir_path) - strlen(exe_dir_path) - 1);
				fp = fopen(exe_dir_path, "r");
			}
		}
	}
	if (fp == NULL) {
		/* <prefix>/share/ueilogg/dxcc.txt när binären ligger i <prefix>/bin */
		char installed[PATH_MAX];
		if (build_installed_data_path(DXCC_FILE_NAME, installed, sizeof(installed)) == 0) {
			fp = fopen(installed, "r");
		}
	}
	if (fp == NULL) {
		/* Fallback till aktuell katalog och systemkataloger */
		fp = fopen(get_path_basename(target), "r");
	}
	if (fp == NULL) {
		fp = fopen(SYSTEM_DXCC_FILE, "r");
	}
	if (fp == NULL) {
		fp = fopen(LOCAL_SYSTEM_DXCC_FILE, "r");
	}
	if (fp == NULL) return;

	char line[512];
	while (fgets(line, sizeof(line), fp) != NULL) {
		trim_newline(line);
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (strncmp(p, "# @E:", 5) == 0) {
			parse_entity_metadata_line(p);
			continue;
		}
		if (*p == '\0' || *p == '#') continue;

		char *sep = strchr(p, ';');
		if (sep == NULL) continue;
		*sep = '\0';
		const char *key = p;
		const char *country = sep + 1;

		if (key[0] == '=') {
			key++;
			if (key[0] == '\0') continue;
			if (g_dxcc_db.exact_count >= g_dxcc_db.exact_cap) {
				size_t ncap = (g_dxcc_db.exact_cap == 0) ? 256 : g_dxcc_db.exact_cap * 2;
				DxccRule *narr = realloc(g_dxcc_db.exacts, ncap * sizeof(DxccRule));
				if (!narr) break;
				g_dxcc_db.exacts = narr;
				g_dxcc_db.exact_cap = ncap;
			}
			copy_str(g_dxcc_db.exacts[g_dxcc_db.exact_count].key,
				 sizeof(g_dxcc_db.exacts[0].key), key);
			to_upper_str(g_dxcc_db.exacts[g_dxcc_db.exact_count].key);
			copy_str(g_dxcc_db.exacts[g_dxcc_db.exact_count].country,
				 sizeof(g_dxcc_db.exacts[0].country), country);
			g_dxcc_db.exact_count++;
		} else {
			if (key[0] == '\0') continue;
			if (g_dxcc_db.prefix_count >= g_dxcc_db.prefix_cap) {
				size_t ncap = (g_dxcc_db.prefix_cap == 0) ? 512 : g_dxcc_db.prefix_cap * 2;
				DxccRule *narr = realloc(g_dxcc_db.prefixes, ncap * sizeof(DxccRule));
				if (!narr) break;
				g_dxcc_db.prefixes = narr;
				g_dxcc_db.prefix_cap = ncap;
			}
			copy_str(g_dxcc_db.prefixes[g_dxcc_db.prefix_count].key,
				 sizeof(g_dxcc_db.prefixes[0].key), key);
			to_upper_str(g_dxcc_db.prefixes[g_dxcc_db.prefix_count].key);
			copy_str(g_dxcc_db.prefixes[g_dxcc_db.prefix_count].country,
				 sizeof(g_dxcc_db.prefixes[0].country), country);
			g_dxcc_db.prefix_count++;
		}
	}
	fclose(fp);

	if (g_dxcc_db.prefix_count > 1) {
		qsort(g_dxcc_db.prefixes, g_dxcc_db.prefix_count, sizeof(DxccRule), cmp_dxcc_key_asc);
	}
	if (g_dxcc_db.exact_count > 1) {
		qsort(g_dxcc_db.exacts, g_dxcc_db.exact_count, sizeof(DxccRule), cmp_dxcc_key_asc);
	}
}

/**
 * @brief Frigör dynamiskt minne som allokerats för DXCC-databasen.
 */
void free_dxcc_db(void)
{
	free(g_dxcc_db.prefixes);
	free(g_dxcc_db.exacts);
	free(g_dxcc_db.entities);
	memset(&g_dxcc_db, 0, sizeof(g_dxcc_db));
}

/**
 * @brief Kontrollerar om ett suffix efter ett snedstreck är ett vanligt modifieringssuffix (t.ex. /P, /M, /QRP, /8).
 * @param s Suffixsträng.
 * @return 1 om modifieringssuffix, annars 0.
 */
static int is_modifier_suffix(const char *s)
{
	if (s == NULL || s[0] == '\0') return 1;
	if (strcasecmp(s, "P") == 0 || strcasecmp(s, "M") == 0 ||
	    strcasecmp(s, "MM") == 0 || strcasecmp(s, "AM") == 0 ||
	    strcasecmp(s, "QRP") == 0 || strcasecmp(s, "A") == 0 ||
	    strcasecmp(s, "B") == 0 || strcasecmp(s, "R") == 0 ||
	    strcasecmp(s, "T") == 0 || strcasecmp(s, "LH") == 0 ||
	    strcasecmp(s, "J") == 0) {
		return 1;
	}
	if (isdigit((unsigned char)s[0]) && s[1] == '\0') {
		return 1;
	}
	return 0;
}

static int cmp_dxcc_key_bsearch(const void *key_ptr, const void *elem_ptr)
{
	const char *k = (const char *)key_ptr;
	const DxccRule *r = (const DxccRule *)elem_ptr;
	return strcmp(k, r->key);
}

/**
 * @brief Söker efter en exakt signalmatchning i tabellen med DXCC-undantag (O(log N)).
 * @param call Anropssignal i versaler.
 * @return Pekare till matchande regel om den finns, annars NULL.
 */
static const DxccRule *match_exact_dxcc_rule(const char *call)
{
	if (g_dxcc_db.exact_count == 0 || call == NULL || call[0] == '\0') return NULL;
	return (const DxccRule *)bsearch(call, g_dxcc_db.exacts, g_dxcc_db.exact_count,
					 sizeof(DxccRule), cmp_dxcc_key_bsearch);
}

/**
 * @brief Matchar en anropssignal mot DXCC-prefixlistan (längst prefix matchas först, O(L log P)).
 * @param call Anropssignal i versaler.
 * @return Pekare till matchande regel om den finns, annars NULL.
 */
static const DxccRule *match_prefix_dxcc_rule(const char *call)
{
	if (g_dxcc_db.prefix_count == 0 || call == NULL || call[0] == '\0') return NULL;
	size_t clen = strlen(call);
	if (clen >= sizeof(g_dxcc_db.prefixes[0].key)) {
		clen = sizeof(g_dxcc_db.prefixes[0].key) - 1;
	}
	char buf[sizeof(g_dxcc_db.prefixes[0].key)];
	memcpy(buf, call, clen);
	for (size_t len = clen; len >= 1; --len) {
		buf[len] = '\0';
		const DxccRule *hit = (const DxccRule *)bsearch(buf, g_dxcc_db.prefixes,
								g_dxcc_db.prefix_count,
								sizeof(DxccRule),
								cmp_dxcc_key_bsearch);
		if (hit != NULL) return hit;
	}
	return NULL;
}

/**
 * @brief Bygger om prefixet för en signal med ensiffrigt distriktssuffix (t.ex. OH2ABC/0 -> OH0, UA1ABC/0 -> UA0).
 */
static int build_digit_override_prefix(const char *base_call, char digit, char *out, size_t out_sz)
{
	if (!base_call || !isdigit((unsigned char)digit) || out_sz < 4) return 0;
	/* Hitta sista siffran i basprefixet (t.ex. '2' i OH2ABC, '1' i UA1ABC, '5' i 3DA0...) */
	size_t len = strlen(base_call);
	int digit_pos = -1;
	for (size_t i = 0; i < len; ++i) {
		if (isdigit((unsigned char)base_call[i])) {
			/* Första siffergruppens sista siffra efter minst 1 bokstav */
			if (i > 0 && isalpha((unsigned char)base_call[i - 1])) {
				digit_pos = (int)i;
				break;
			}
		}
	}
	if (digit_pos < 1 || (size_t)digit_pos + 2 > out_sz) return 0;
	memcpy(out, base_call, (size_t)digit_pos);
	out[digit_pos] = digit;
	out[digit_pos + 1] = '\0';
	return 1;
}

/**
 * @brief Slår upp matchande DXCC-regel för en inkommande anropssignal.
 * @param call_in Anropssignal (t.ex. "SM5UEI" eller "LA/SM5UEI/P").
 * @return Matchande regel eller NULL om ingen träff hittades.
 */
static const DxccRule *lookup_dxcc_rule(const char *call_in)
{
	if (call_in == NULL || call_in[0] == '\0') return NULL;

	char call[32];
	size_t j = 0;
	for (const char *p = call_in; *p != '\0' && j < sizeof(call) - 1; ++p) {
		if (!isspace((unsigned char)*p)) {
			call[j++] = (char)toupper((unsigned char)*p);
		}
	}
	call[j] = '\0';

	if (j < 1) return NULL;

	/* 1. Kontrollera exakt matchning */
	const DxccRule *exact = match_exact_dxcc_rule(call);
	if (exact != NULL) return exact;

	/* 2. Hantera anrop med snedstreck */
	char *slash = strchr(call, '/');
	if (slash != NULL) {
		const DxccRule *best_slash = NULL;
		size_t best_slash_len = 0;
		for (size_t i = 0; i < g_dxcc_db.prefix_count; ++i) {
			const char *pfx = g_dxcc_db.prefixes[i].key;
			if (strchr(pfx, '/') != NULL) {
				size_t plen = strlen(pfx);
				if (plen > best_slash_len &&
				    strncmp(call, pfx, plen) == 0 &&
				    (call[plen] == '\0' || call[plen] == '/')) {
					best_slash = &g_dxcc_db.prefixes[i];
					best_slash_len = plen;
				}
			}
		}
		if (best_slash != NULL) return best_slash;

		char part1[32], part2[32];
		size_t len1 = (size_t)(slash - call);
		if (len1 >= sizeof(part1)) len1 = sizeof(part1) - 1;
		memcpy(part1, call, len1);
		part1[len1] = '\0';
		copy_str(part2, sizeof(part2), slash + 1);
		char *second_slash = strchr(part2, '/');
		if (second_slash) *second_slash = '\0';

		if (is_modifier_suffix(part2)) {
			if (strlen(part1) >= 1) {
				/* Ensiffrigt distriktssuffix (t.ex. OH2ABC/0 -> OH0 Åland, UA1ABC/0 -> UA0) */
				if (isdigit((unsigned char)part2[0]) && part2[1] == '\0') {
					char ovr_pfx[32];
					if (build_digit_override_prefix(part1, part2[0], ovr_pfx, sizeof(ovr_pfx))) {
						const DxccRule *ro = match_prefix_dxcc_rule(ovr_pfx);
						if (ro != NULL) return ro;
					}
				}
				const DxccRule *r1 = match_exact_dxcc_rule(part1);
				if (!r1) r1 = match_prefix_dxcc_rule(part1);
				return r1;
			}
			return NULL;
		}

		size_t l1 = strlen(part1);
		size_t l2 = strlen(part2);
		const char *cand = part1;
		if (l1 == 0) {
			cand = part2;
		} else if (l1 < l2) {
			cand = part1;
		} else if (l2 < l1) {
			cand = part2;
		} else {
			/* Likalånga delar (t.ex. K1A/KH6 vs KH6/K1A): portabelprefix slutar oftast med siffra */
			int p1_end_dig = isdigit((unsigned char)part1[l1 - 1]);
			int p2_end_dig = isdigit((unsigned char)part2[l2 - 1]);
			if (p2_end_dig && !p1_end_dig) {
				cand = part2;
			} else {
				cand = part1;
			}
		}
		const DxccRule *rc = match_exact_dxcc_rule(cand);
		if (!rc) rc = match_prefix_dxcc_rule(cand);
		if (rc != NULL) return rc;
	}

	/* 3. Normal prefixmatchning */
	return match_prefix_dxcc_rule(call);
}

/**
 * @brief Slår upp DXCC-land för en given anropssignal.
 * Hanterar portabelanrop (t.ex. SM5UEI/P, LA/SM5UEI, VP8/SM5UEI) och undantag.
 * @param call_in Inkommande anropssignal.
 * @param out Utdatabuffer för landets namn.
 * @param out_sz Storlek på utdatabuffert.
 */
void lookup_dxcc(const char *call_in, char *out, size_t out_sz)
{
	if (out == NULL || out_sz == 0) return;
	out[0] = '\0';
	const DxccRule *rule = lookup_dxcc_rule(call_in);
	if (rule != NULL) {
		copy_str(out, out_sz, rule->country);
	}
}

const char *dxcc_display_name(const char *stored)
{
	if (stored == NULL || stored[0] == '\0') {
		return "";
	}
	I18nLang lang = i18n_lang();
	if (lang != I18N_SV) {
		for (size_t i = 0; i < g_dxcc_db.entity_count; ++i) {
			const DxccEntity *e = &g_dxcc_db.entities[i];
			if (e->name_sv[0] != '\0' && e->name_en[0] != '\0' &&
			    strcasecmp(e->name_sv, stored) == 0) {
				return e->name_en;
			}
		}
		return stored;
	}
	/* Svenska: returnera stored direkt om det redan matchar ett svenskt namn */
	for (size_t i = 0; i < g_dxcc_db.entity_count; ++i) {
		const DxccEntity *e = &g_dxcc_db.entities[i];
		if (e->name_sv[0] != '\0' && strcasecmp(e->name_sv, stored) == 0) {
			return stored;
		}
	}
	/* Annars slå upp via name_en (t.ex. från importerad ADIF) */
	for (size_t i = 0; i < g_dxcc_db.entity_count; ++i) {
		const DxccEntity *e = &g_dxcc_db.entities[i];
		if (e->name_en[0] != '\0' && e->name_sv[0] != '\0' &&
		    strcasecmp(e->name_en, stored) == 0) {
			return e->name_sv;
		}
	}
	return stored;
}

static const DxccEntity *find_entity_for_rule(const DxccRule *rule)
{
	if (rule == NULL || g_dxcc_db.entity_count == 0) return NULL;

	const DxccEntity *prefix_hit = NULL;
	const DxccEntity *name_hit = NULL;

	for (size_t i = 0; i < g_dxcc_db.entity_count; ++i) {
		const DxccEntity *e = &g_dxcc_db.entities[i];
		if (strcasecmp(e->name_sv, rule->country) != 0) continue;
		if (strcasecmp(e->primary_pfx, rule->key) == 0) return e;
		size_t plen = strlen(e->primary_pfx);
		if (!prefix_hit && plen > 0 && strncasecmp(rule->key, e->primary_pfx, plen) == 0) {
			prefix_hit = e;
		}
		if (!name_hit) name_hit = e;
	}
	return prefix_hit ? prefix_hit : name_hit;
}

/**
 * @brief Slår upp kontinentkod (EU, NA, SA, AF, AS, OC) för en anropssignal via offline-@E:-metadata.
 */
int lookup_dxcc_continent(const char *call_in, char *cont_out, size_t out_sz)
{
	if (cont_out == NULL || out_sz == 0) return 0;
	cont_out[0] = '\0';
	const DxccRule *rule = lookup_dxcc_rule(call_in);
	if (rule == NULL) return 0;

	const DxccEntity *ent = find_entity_for_rule(rule);
	if (ent != NULL && ent->cont[0] != '\0') {
		copy_str(cont_out, out_sz, ent->cont);
		return 1;
	}
	return 0;
}

static const DxccEntity *find_entity_by_adif(int adif)
{
	for (size_t i = 0; i < g_dxcc_db.entity_count; ++i) {
		if (g_dxcc_db.entities[i].adif == adif) {
			return &g_dxcc_db.entities[i];
		}
	}
	return NULL;
}

static int is_multizone_entity(int adif)
{
	switch (adif) {
	case 1:   /* Kanada */
	case 13:  /* Antarktis */
	case 15:  /* Asiatiska Ryssland */
	case 54:  /* Europeiska Ryssland */
	case 100: /* Argentina */
	case 108: /* Brasilien */
	case 112: /* Chile */
	case 130: /* Kazakstan */
	case 150: /* Australien */
	case 237: /* Grönland */
	case 291: /* USA */
	case 318: /* Kina */
	case 327: /* Indonesien */
		return 1;
	default:
		return 0;
	}
}

static int in_entity_domain(int adif, double lat, double lon)
{
	switch (adif) {
	case 291: /* Kontinentala USA (Alaska=6, Hawaii=110 har egna DXCC) */
		return (lat >= 24.0 && lat <= 50.0 && lon >= -126.0 && lon <= -66.0);
	case 1: /* Kanada */
		return (lat >= 41.5 && lat <= 84.0 && lon >= -141.5 && lon <= -52.0);
	case 54: /* Europeiska och asiatiska Ryssland delar sammanhängande ryskt område */
	case 15:
		return (lat >= 41.0 && lat <= 82.0 && (lon >= 27.0 || lon <= -169.0));
	case 150: /* Australien */
		return (lat >= -44.0 && lat <= -9.5 && lon >= 112.0 && lon <= 155.0);
	case 318: /* Kina */
		return (lat >= 18.0 && lat <= 54.0 && lon >= 73.0 && lon <= 135.5);
	case 108: /* Brasilien */
		return (lat >= -34.0 && lat <= 6.0 && lon >= -74.5 && lon <= -34.0);
	case 100: /* Argentina */
		return (lat >= -56.0 && lat <= -21.0 && lon >= -74.0 && lon <= -53.0);
	case 112: /* Chile */
		return (lat >= -56.0 && lat <= -17.0 && lon >= -76.0 && lon <= -66.0);
	case 130: /* Kazakstan */
		return (lat >= 40.5 && lat <= 56.0 && lon >= 46.5 && lon <= 87.5);
	case 327: /* Indonesien */
		return (lat >= -11.5 && lat <= 6.5 && lon >= 94.5 && lon <= 141.5);
	case 237: /* Grönland */
		return (lat >= 59.0 && lat <= 84.0 && lon >= -74.0 && lon <= -11.0);
	case 13: /* Antarktis */
		return (lat <= -60.0);
	default:
		return 0;
	}
}

static void refine_usa_zones(double lat, double lon, int *cq_out, int *itu_out)
{
	if ((lat >= 41.0 && lon < -104.05) || (lat < 41.0 && lon < -109.05)) {
		*cq_out = 3;
	} else if ((lat >= 39.7 && lon >= -80.5) ||
		   (lat >= 36.5 && lat < 39.7 && lon >= -82.5) ||
		   (lat >= 34.98 && lat < 36.5 && lon >= -83.7) ||
		   (lat >= 31.0 && lat < 34.98 && lon >= -85.0) ||
		   (lat < 31.0 && lon >= -87.6)) {
		*cq_out = 5;
	} else {
		*cq_out = 4;
	}

	if (lon < -110.0) {
		*itu_out = 6;
	} else if (lon < -90.0) {
		*itu_out = 7;
	} else {
		*itu_out = 8;
	}
}

static void refine_canada_zones(double lat, double lon, int *cq_out, int *itu_out)
{
	if (lat >= 60.0) {
		*cq_out = (lon < -102.0) ? 1 : 2;
	} else if (lat >= 50.0 && lon >= -79.5) {
		*cq_out = 2;
	} else if (lon < -120.0 ||
		   (lat < 54.0 && lon < -114.0 - (lat - 49.0) * 1.2)) {
		*cq_out = 3;
	} else if (lon < -85.0) {
		*cq_out = 4;
	} else {
		*cq_out = 5;
	}

	if (lat >= 80.0) {
		*itu_out = 75;
	} else if (lon < -120.0) {
		*itu_out = 2;
	} else if (lon < -95.0) {
		*itu_out = 3;
	} else if (lon < -75.0 || (lat >= 60.0 && lon < -62.0)) {
		*itu_out = 4;
	} else {
		*itu_out = 9;
	}
}

static void refine_russia_zones(double lat, double lon, int *cq_out, int *itu_out)
{
	double rlon = (lon < 0.0) ? (lon + 360.0) : lon;

	if (rlon < 58.0) {
		*cq_out = 16;
	} else if (rlon < 75.0) {
		*cq_out = 17;
	} else if (rlon < 118.0) {
		*cq_out = 18;
	} else {
		*cq_out = 19;
	}

	if (lat >= 60.0) {
		if (rlon < 42.0) *itu_out = 19;
		else if (rlon < 58.0) *itu_out = 20;
		else if (rlon < 75.0) *itu_out = 21;
		else if (rlon < 90.0) *itu_out = 22;
		else if (rlon < 110.0) *itu_out = 23;
		else if (rlon < 135.0) *itu_out = 24;
		else if (rlon < 155.0) *itu_out = 25;
		else *itu_out = 26;
	} else {
		if (rlon < 46.0) *itu_out = 29;
		else if (rlon < 64.0) *itu_out = 30;
		else if (rlon < 80.0) *itu_out = 31;
		else if (rlon < 98.0) *itu_out = 32;
		else if (rlon < 118.0) *itu_out = 33;
		else if (rlon < 150.0) *itu_out = 34;
		else *itu_out = 35;
	}
}

static void refine_australia_zones(double lat, double lon, int *cq_out, int *itu_out)
{
	if (lon < 129.0) {
		*cq_out = 29;
		*itu_out = 58;
	} else if (lon < 138.0 && lat > -26.0) {
		*cq_out = 29;
		*itu_out = 55;
	} else if (lon >= 138.0 && lat > -29.0) {
		*cq_out = 30;
		*itu_out = 55;
	} else {
		*cq_out = 30;
		*itu_out = 59;
	}
}

static void refine_antarctica_zones(double lat, double lon, int *cq_out, int *itu_out)
{
	if (lon >= -120.0 && lon < -45.0) *cq_out = 13;
	else if (lon >= -45.0 && lon < 45.0) *cq_out = 38;
	else if (lon >= 45.0 && lon < 135.0) *cq_out = 39;
	else if (lon >= 135.0 || lon < -150.0) *cq_out = 30;
	else *cq_out = 32;

	if (lat <= -80.0) *itu_out = 74;
	else if (lon >= -120.0 && lon < -55.0) *itu_out = 73;
	else if (lon >= -55.0 && lon < 15.0) *itu_out = 67;
	else if (lon >= 15.0 && lon < 75.0) *itu_out = 69;
	else if (lon >= 75.0 && lon < 135.0) *itu_out = 70;
	else if (lon >= 135.0) *itu_out = 71;
	else *itu_out = 72;
}

static int refine_multizone_entity(int adif, double lat, double lon,
				   int *cq_out, int *itu_out)
{
	switch (adif) {
	case 291:
		refine_usa_zones(lat, lon, cq_out, itu_out);
		return 1;
	case 1:
		refine_canada_zones(lat, lon, cq_out, itu_out);
		return 1;
	case 54:
	case 15:
		refine_russia_zones(lat, lon, cq_out, itu_out);
		return 1;
	case 150:
		refine_australia_zones(lat, lon, cq_out, itu_out);
		return 1;
	case 318: /* Kina */
		*cq_out = (lon < 103.0) ? 23 : 24;
		if (lon < 95.0) *itu_out = 42;
		else if (lat >= 43.0) *itu_out = 33;
		else if (lon < 110.0) *itu_out = 43;
		else *itu_out = 44;
		return 1;
	case 108: /* Brasilien */
		*cq_out = 11;
		if (lon < -58.0) *itu_out = 12;
		else if (lat >= -15.0 && lon >= -48.0) *itu_out = 13;
		else *itu_out = 15;
		return 1;
	case 100: /* Argentina */
		*cq_out = 13;
		*itu_out = (lat < -39.0) ? 16 : 14;
		return 1;
	case 112: /* Chile */
		*cq_out = 12;
		*itu_out = (lat < -40.0) ? 16 : 14;
		return 1;
	case 130: /* Kazakstan */
		*cq_out = 17;
		*itu_out = (lon < 64.0) ? 30 : 31;
		return 1;
	case 327: /* Indonesien */
		*cq_out = 28;
		*itu_out = (lon >= 127.0) ? 51 : 54;
		return 1;
	case 237: /* Grönland */
		*cq_out = 40;
		*itu_out = (lat >= 80.0) ? 75 : 5;
		return 1;
	case 13: /* Antarktis */
		refine_antarctica_zones(lat, lon, cq_out, itu_out);
		return 1;
	default:
		return 0;
	}
}

static int is_micro_or_special_entity(const DxccEntity *e)
{
	return (strcmp(e->primary_pfx, "1A") == 0 ||
		strcmp(e->primary_pfx, "HV") == 0 ||
		strcmp(e->primary_pfx, "4U1U") == 0 ||
		strcmp(e->primary_pfx, "4U1V") == 0 ||
		strcmp(e->primary_pfx, "OJ0") == 0);
}

static const DxccEntity *find_nearest_entity(double lat, double lon)
{
	const DxccEntity *best = NULL;
	double best_dist = 1e12;

	for (size_t i = 0; i < g_dxcc_db.entity_count; ++i) {
		const DxccEntity *e = &g_dxcc_db.entities[i];
		if (is_micro_or_special_entity(e)) continue;
		double d = calculate_distance_km(lat, lon, e->lat, e->lon);
		if (d < best_dist) {
			best_dist = d;
			best = e;
		}
	}
	return best;
}

static void set_result_with_adif(int adif, const char *fallback_name,
				 double lat, double lon, ZoneGuessResult *out)
{
	const DxccEntity *ent = find_entity_by_adif(adif);
	if (ent != NULL) {
		copy_str(out->country, sizeof(out->country), ent->name_sv);
	} else if (fallback_name != NULL) {
		copy_str(out->country, sizeof(out->country), fallback_name);
	}
	refine_multizone_entity(adif, lat, lon, &out->cq_zone, &out->itu_zone);
}

static void set_single_adif_result(int adif, int fallback_cq, int fallback_itu,
				   const char *fallback_name, ZoneGuessResult *out)
{
	const DxccEntity *ent = find_entity_by_adif(adif);
	out->cq_zone = ent ? ent->cq_zone : fallback_cq;
	out->itu_zone = ent ? ent->itu_zone : fallback_itu;
	copy_str(out->country, sizeof(out->country),
		 ent ? ent->name_sv : fallback_name);
}

static int guess_zones_from_latlon(double lat, double lon, ZoneGuessResult *out)
{
	if (lat <= -60.0) {
		set_result_with_adif(13, "Antarktis", lat, lon, out);
		return 1;
	}
	if (lat >= 54.0 && lon >= -172.0 && lon <= -130.0) {
		set_single_adif_result(6, 1, 1, "Alaska", out);
		return 1;
	}
	if ((lat >= 59.8 && lat <= 69.0 &&
	     ((lat < 61.3 && lon >= 21.0 && lon <= 28.2) ||
	      (lat >= 61.3 && lon >= 21.0 && lon <= 30.5))) ||
	    (lat >= 59.8 && lat <= 61.0 && lon >= 19.2 && lon < 21.0)) {
		set_single_adif_result(224, 15, 18, "Finland", out);
		return 1;
	}
	if (lat >= 59.5 && lon >= -62.0 && lon <= -11.0) {
		set_result_with_adif(237, "Grönland", lat, lon, out);
		return 1;
	}
	if ((lat >= 32.5 && lat <= 49.0 && lon >= -125.5 && lon < -83.0) ||
	    (lat >= 29.0 && lat < 42.0 && lon >= -106.5 && lon <= -66.5) ||
	    (lat >= 24.5 && lat < 29.0 && lon >= -88.0 && lon <= -79.5) ||
	    (lat >= 41.0 && lat <= 45.0 && lon >= -74.5 && lon <= -66.8)) {
		set_result_with_adif(291, "USA", lat, lon, out);
		return 1;
	}
	if ((lat > 49.0 && lat <= 84.0 && lon >= -141.0 && lon <= -52.0) ||
	    (lat >= 43.4 && lat <= 49.0 && lon >= -66.5 && lon <= -59.0) ||
	    (lat >= 45.2 && lat <= 49.0 && lon >= -76.5 && lon <= -67.5)) {
		set_result_with_adif(1, "Kanada", lat, lon, out);
		return 1;
	}
	if (lat >= -44.0 && lat <= -10.0 && lon >= 112.0 && lon <= 154.5) {
		set_result_with_adif(150, "Australien", lat, lon, out);
		return 1;
	}
	if ((lat >= 66.0 && lon >= 31.5 && lon <= 44.0) ||
	    (lat >= 55.5 && lon >= 44.0) ||
	    (lat >= 48.0 && lon >= 88.0) ||
	    (lat >= 42.5 && lon >= 130.5) ||
	    (lat >= 55.0 && lon <= -169.0)) {
		int adif = (lon >= 0.0 && lon < 58.0) ? 54 : 15;
		set_result_with_adif(adif, "Ryssland", lat, lon, out);
		return 1;
	}
	if ((lat >= 31.0 && lat <= 45.0 && lon >= 79.0 && lon <= 123.0) ||
	    (lat >= 21.5 && lat < 31.0 && lon >= 98.0 && lon <= 123.0)) {
		set_result_with_adif(318, "Kina", lat, lon, out);
		return 1;
	}
	if (lat >= -30.0 && lat <= 2.0 && lon >= -70.0 && lon <= -34.5) {
		set_result_with_adif(108, "Brasilien", lat, lon, out);
		return 1;
	}

	const DxccEntity *nearest = find_nearest_entity(lat, lon);
	if (nearest == NULL) return 0;

	copy_str(out->country, sizeof(out->country), nearest->name_sv);
	if (is_multizone_entity(nearest->adif) &&
	    in_entity_domain(nearest->adif, lat, lon)) {
		refine_multizone_entity(nearest->adif, lat, lon,
					&out->cq_zone, &out->itu_zone);
	} else {
		out->cq_zone = nearest->cq_zone;
		out->itu_zone = nearest->itu_zone;
	}
	return 1;
}

int guess_cq_itu_zones(const char *call_in, const char *gridsquare,
		       ZoneGuessResult *out)
{
	if (out == NULL) return 0;
	memset(out, 0, sizeof(*out));

	double lat = 0.0, lon = 0.0;
	int has_loc = (gridsquare && gridsquare[0] &&
		       locator_to_latlon(gridsquare, &lat, &lon));

	const DxccRule *rule = lookup_dxcc_rule(call_in);
	const DxccEntity *ent = find_entity_for_rule(rule);

	if (ent != NULL && ent->cq_zone > 0 && ent->itu_zone > 0) {
		copy_str(out->country, sizeof(out->country), ent->name_sv);
		if (is_multizone_entity(ent->adif)) {
			if (!has_loc) {
				out->cq_zone = ent->cq_zone;
				out->itu_zone = ent->itu_zone;
				out->source = ZONE_SRC_DXCC_CALL;
				return 1;
			}
			double dist = calculate_distance_km(lat, lon, ent->lat, ent->lon);
			if (in_entity_domain(ent->adif, lat, lon) || dist <= 3500.0) {
				refine_multizone_entity(ent->adif, lat, lon,
							&out->cq_zone, &out->itu_zone);
				out->source = ZONE_SRC_DXCC_LOCATOR;
				return 1;
			}
			/* Flerzonssignal med lokator långt utanför hemlandet -> portabel utomlands */
			if (guess_zones_from_latlon(lat, lon, out)) {
				out->source = ZONE_SRC_PORTABLE_LOCATOR;
				return 1;
			}
			return 0;
		}

		/* Enzonsland: lita på @E:-metadata inom rimlig radie, annars portabel utomlands */
		if (has_loc) {
			double dist = calculate_distance_km(lat, lon, ent->lat, ent->lon);
			if (dist > 2000.0 && guess_zones_from_latlon(lat, lon, out)) {
				out->source = ZONE_SRC_PORTABLE_LOCATOR;
				return 1;
			}
		}
		out->cq_zone = ent->cq_zone;
		out->itu_zone = ent->itu_zone;
		out->source = ZONE_SRC_DXCC_CALL;
		return 1;
	}

	if (has_loc && guess_zones_from_latlon(lat, lon, out)) {
		out->source = ZONE_SRC_LOCATOR_ONLY;
		return 1;
	}
	return 0;
}
