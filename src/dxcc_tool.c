/**
 * @file dxcc_tool.c
 * @brief Hjälpverktyg för UEI-Logg för att hantera och uppdatera dxcc.txt.
 *
 * Stöder kommandona:
 *   - update : Laddar ner och uppdaterar dxcc.txt från www.country-files.com (AD1C)
 *   - stat   : Läser dxcc.txt och visar utförlig statistik i en snygg tabell
 *   - lookup : Slår upp DXCC-land för en anropssignal direkt i terminalen
 *   - help   : Visar användarinstruktioner
 */

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "i18n.h"
#include "util.h"
#include "version.h"
#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_CTY_URL "https://www.country-files.com/cty/cty.csv"
#define DEFAULT_DXCC_FILE get_dxcc_file_path()
#define USER_AGENT APP_FULL_NAME "-dxcc/" APP_VERSION " (amateur radio log tool; contact: sm5uei@avitec.se)"

/* Svensk översättningstabell som fallback för entiteter vars namn skiljer sig från engelska */
static const struct {
	const char *en;
	const char *sv;
} SWEDISH_FALLBACK[] = {
	{"African Italy", "Afrikanska Italien"},
	{"Aland Islands", "Åland"},
	{"Albania", "Albanien"},
	{"Algeria", "Algeriet"},
	{"American Samoa", "Amerikanska Samoa"},
	{"Antarctica", "Antarktis"},
	{"Armenia", "Armenien"},
	{"Asiatic Russia", "Asiatiska Ryssland"},
	{"Asiatic Turkey", "Asiatiska Turkiet"},
	{"Australia", "Australien"},
	{"Austria", "Österrike"},
	{"Azerbaijan", "Azerbajdzjan"},
	{"Azores", "Azorerna"},
	{"Balearic Islands", "Balearerna"},
	{"Bear Island", "Björnön"},
	{"Belarus", "Vitryssland"},
	{"Belgium", "Belgien"},
	{"Bosnia-Herzegovina", "Bosnien-Hercegovina"},
	{"Brazil", "Brasilien"},
	{"Bulgaria", "Bulgarien"},
	{"Cambodia", "Kambodja"},
	{"Canada", "Kanada"},
	{"Canary Islands", "Kanarieöarna"},
	{"Cayman Islands", "Caymanöarna"},
	{"China", "Kina"},
	{"Corsica", "Korsika"},
	{"Crete", "Kreta"},
	{"Croatia", "Kroatien"},
	{"Cuba", "Kuba"},
	{"Cyprus", "Cypern"},
	{"Czech Republic", "Tjeckien"},
	{"Denmark", "Danmark"},
	{"Dodecanese", "Dodekaneserna"},
	{"Dominican Republic", "Dominikanska republiken"},
	{"East Malaysia", "Östmalaysia"},
	{"Easter Island", "Påskön"},
	{"Egypt", "Egypten"},
	{"Estonia", "Estland"},
	{"European Russia", "Europeiska Ryssland"},
	{"European Turkey", "Europeiska Turkiet"},
	{"Falkland Islands", "Falklandsöarna"},
	{"Faroe Islands", "Färöarna"},
	{"Fed. Rep. of Germany", "Tyskland"},
	{"France", "Frankrike"},
	{"French Polynesia", "Franska Polynesien"},
	{"Galapagos Islands", "Galápagos"},
	{"Georgia", "Georgien"},
	{"Greece", "Grekland"},
	{"Greenland", "Grönland"},
	{"Hong Kong", "Hongkong"},
	{"Hungary", "Ungern"},
	{"Iceland", "Island"},
	{"India", "Indien"},
	{"Indonesia", "Indonesien"},
	{"Iraq", "Irak"},
	{"Ireland", "Irland"},
	{"Italy", "Italien"},
	{"Jordan", "Jordanien"},
	{"Juan Fernandez Islands", "Juan Fernández"},
	{"Juan de Nova & Europa", "Juan de Nova, Europa"},
	{"Kazakhstan", "Kazakstan"},
	{"Kingdom of Eswatini", "Eswatini"},
	{"Kyrgyzstan", "Kirgizistan"},
	{"Latvia", "Lettland"},
	{"Lebanon", "Libanon"},
	{"Libya", "Libyen"},
	{"Lithuania", "Litauen"},
	{"Luxembourg", "Luxemburg"},
	{"Madeira Islands", "Madeira"},
	{"Maldives", "Maldiverna"},
	{"Market Reef", "Märket"},
	{"Mexico", "Mexiko"},
	{"Moldova", "Moldavien"},
	{"Mongolia", "Mongoliet"},
	{"Morocco", "Marocko"},
	{"Mount Athos", "Athos"},
	{"Netherlands", "Nederländerna"},
	{"New Caledonia", "Nya Kaledonien"},
	{"New Zealand", "Nya Zeeland"},
	{"North Macedonia", "Nordmakedonien"},
	{"Northern Ireland", "Nordirland"},
	{"Norway", "Norge"},
	{"Peter 1 Island", "Peter I"},
	{"Philippines", "Filippinerna"},
	{"Poland", "Polen"},
	{"Pratas Island", "Pratas"},
	{"Republic of Korea", "Sydkorea"},
	{"Republic of Kosovo", "Kosovo"},
	{"Reunion Island", "Réunion"},
	{"Romania", "Rumänien"},
	{"Rotuma Island", "Rotuma"},
	{"Sardinia", "Sardinien"},
	{"Saudi Arabia", "Saudiarabien"},
	{"Scotland", "Skottland"},
	{"Serbia", "Serbien"},
	{"Sicily", "Sicilien"},
	{"Slovak Republic", "Slovakien"},
	{"Slovenia", "Slovenien"},
	{"South Africa", "Sydafrika"},
	{"South Georgia Island", "Sydgeorgien"},
	{"South Orkney Islands", "Sydorkneyöarna"},
	{"South Sandwich Islands", "Sydsandwichöarna"},
	{"South Shetland Islands", "Sydshetlandsöarna"},
	{"Sov Mil Order of Malta", "Malteserorden"},
	{"Spain", "Spanien"},
	{"Spratly Islands", "Spratlyöarna"},
	{"Sweden", "Sverige"},
	{"Switzerland", "Schweiz"},
	{"Syria", "Syrien"},
	{"Tajikistan", "Tadzjikistan"},
	{"Tristan da Cunha & Gough Islands", "Tristan da Cunha & Gough"},
	{"Tunisia", "Tunisien"},
	{"Ukraine", "Ukraina"},
	{"United Arab Emirates", "Förenade Arabemiraten"},
	{"United Nations HQ", "FN HQ"},
	{"United States", "USA"},
	{"West Malaysia", "Västmalaysia"},
	{"Western Sahara", "Västsahara"},
	{"Yemen", "Jemen"},
	{NULL, NULL}
};

/**
 * @brief Slår upp svenskt namn från den inbäddade fallbacktabellen.
 */
static const char *get_swedish_fallback_name(const char *eng)
{
	if (!eng || !eng[0]) return "";
	for (int i = 0; SWEDISH_FALLBACK[i].en != NULL; ++i) {
		if (strcasecmp(SWEDISH_FALLBACK[i].en, eng) == 0) {
			return SWEDISH_FALLBACK[i].sv;
		}
	}
	return eng;
}

/**
 * @brief Struktur för en enskild DXCC-entitet.
 */
typedef struct {
	char primary_pfx[32];
	char name_en[64];
	char name_sv[64];
	int adif;
	char cont[8];
	int cq;
	int itu;
	double lat;
	double lon;
	double tz;
	int pfx_count;
	int exact_count;
} EntityInfo;

/**
 * @brief Enkel regel (prefix eller exakt matchning).
 */
typedef struct {
	char key[32];
	char country[64];
	int is_exact;
} RuleItem;

/**
 * @brief Dynamisk lista av regler.
 */
typedef struct {
	RuleItem *items;
	size_t count;
	size_t cap;
} RuleList;

/**
 * @brief Initierar en tom RuleList.
 */
static void rule_list_init(RuleList *rl)
{
	rl->items = NULL;
	rl->count = 0;
	rl->cap = 0;
}

/**
 * @brief Lägger till en DXCC-regel i listan (utökar bufferten automatiskt vid behov).
 */
static void rule_list_push(RuleList *rl, const char *key, const char *country, int is_exact)
{
	if (rl->count >= rl->cap) {
		size_t ncap = (rl->cap == 0) ? 1024 : rl->cap * 2;
		RuleItem *narr = realloc(rl->items, ncap * sizeof(RuleItem));
		if (!narr) return;
		rl->items = narr;
		rl->cap = ncap;
	}
	copy_str(rl->items[rl->count].key, sizeof(rl->items[0].key), key);
	copy_str(rl->items[rl->count].country, sizeof(rl->items[0].country), country);
	rl->items[rl->count].is_exact = is_exact;
	rl->count++;
}

/**
 * @brief Frigör minne allokerat av en RuleList.
 */
static void rule_list_free(RuleList *rl)
{
	if (rl->items) free(rl->items);
	rl->items = NULL;
	rl->count = 0;
	rl->cap = 0;
}

/**
 * @brief Jämförelsefunktion för qsort för prefixregler:
 * Längre prefix först, därefter alfabetiskt.
 */
static int cmp_rule_prefix_desc(const void *a, const void *b)
{
	const RuleItem *ra = (const RuleItem *)a;
	const RuleItem *rb = (const RuleItem *)b;
	/* Snedstrecksprefix (t.ex. 3D2/C) sorteras allra först */
	int a_slash = (strchr(ra->key, '/') != NULL);
	int b_slash = (strchr(rb->key, '/') != NULL);
	if (a_slash != b_slash) {
		return b_slash - a_slash;
	}
	size_t la = strlen(ra->key);
	size_t lb = strlen(rb->key);
	if (la != lb) {
		return (lb > la) ? 1 : -1;
	}
	return strcmp(ra->key, rb->key);
}

/**
 * @brief Jämförelsefunktion för exakta signalundantag (alfabetiskt).
 */
static int cmp_rule_exact_asc(const void *a, const void *b)
{
	const RuleItem *ra = (const RuleItem *)a;
	const RuleItem *rb = (const RuleItem *)b;
	return strcmp(ra->key, rb->key);
}

/**
 * @brief Läser in existerande svenskt namnskick från befintlig dxcc.txt.
 */
static void load_existing_swedish_names(const char *path, RuleList *dict)
{
	FILE *fp = fopen(path, "r");
	if (!fp) return;
	char line[256];
	while (fgets(line, sizeof(line), fp)) {
		trim_newline(line);
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '\0' || *p == '#') continue;
		char *sep = strchr(p, ';');
		if (!sep) continue;
		*sep = '\0';
		const char *k = p;
		const char *c = sep + 1;
		while (*c == ' ' || *c == '\t') c++;
		if (k[0] == '=') k++;
		if (k[0] && c[0]) {
			rule_list_push(dict, k, c, 0);
		}
	}
	fclose(fp);
}

/**
 * @brief Söker upp befintligt svenskt landsnamn för en prefixnyckel i ordlistan.
 */
static const char *find_existing_swedish_name(const RuleList *dict, const char *key)
{
	if (!dict || !dict->items) return NULL;
	for (size_t i = 0; i < dict->count; ++i) {
		if (strcasecmp(dict->items[i].key, key) == 0) {
			return dict->items[i].country;
		}
	}
	return NULL;
}

/**
 * @brief Hämtar rådata från antingen HTTP/HTTPS-URL (via libcurl) eller lokal fil.
 * @param source URL eller lokal filsökväg.
 * @param out_size Målpekare för antal lästa byte (kan vara NULL).
 * @return Nollterminerad heap-allokerad buffer (frigörs med free), eller NULL vid fel.
 */
static char *fetch_content(const char *source, size_t *out_size)
{
	if (strncmp(source, "http://", 7) == 0 || strncmp(source, "https://", 8) == 0) {
		/* Ladda ner via libcurl */
		CURL *curl = curl_easy_init();
		if (!curl) {
			fprintf(stderr, "%s", i18n(MSG_DXCC_ERR_CURL_INIT));
			return NULL;
		}
		CurlBuf mem = {NULL, 0};
		curl_easy_setopt(curl, CURLOPT_URL, source);
		curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&mem);
		curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);

		CURLcode res = curl_easy_perform(curl);
		long http_code = 0;
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
		curl_easy_cleanup(curl);

		if (res != CURLE_OK) {
			fprintf(stderr, i18n(MSG_DXCC_ERR_NET), source, curl_easy_strerror(res));
			if (mem.data) free(mem.data);
			return NULL;
		}
		if (http_code != 200) {
			fprintf(stderr, i18n(MSG_DXCC_ERR_HTTP), source, http_code);
			if (mem.data) free(mem.data);
			return NULL;
		}
		if (out_size) *out_size = mem.len;
		return mem.data;
	} else {
		/* Läs från lokal fil */
		FILE *fp = fopen(source, "rb");
		if (!fp) {
			fprintf(stderr, i18n(MSG_DXCC_ERR_OPEN_SRC), source, strerror(errno));
			return NULL;
		}
		fseek(fp, 0, SEEK_END);
		long sz = ftell(fp);
		fseek(fp, 0, SEEK_SET);
		if (sz < 0) { fclose(fp); return NULL; }
		char *buf = malloc((size_t)sz + 1);
		if (!buf) { fclose(fp); return NULL; }
		size_t rd = fread(buf, 1, (size_t)sz, fp);
		fclose(fp);
		buf[rd] = '\0';
		if (out_size) *out_size = rd;
		return buf;
	}
}

/**
 * @brief Rensar ett prefix eller signal från zoner och attribut, t.ex. (14), [28], {41.9/12.4}, ~1.0~.
 */
static void clean_token(char *token)
{
	char *src = token;
	char *dst = token;
	while (*src) {
		if (*src == '(') {
			while (*src && *src != ')') src++;
			if (*src == ')') src++;
		} else if (*src == '[') {
			while (*src && *src != ']') src++;
			if (*src == ']') src++;
		} else if (*src == '{') {
			while (*src && *src != '}') src++;
			if (*src == '}') src++;
		} else if (*src == '~') {
			src++;
			while (*src && *src != '~') src++;
			if (*src == '~') src++;
		} else {
			*dst++ = *src++;
		}
	}
	*dst = '\0';
}

/**
 * @brief Implementering av kommandot "update":
 * Hämtar cty.csv, tolkar regler, bevarar svenskt namnskick och skriver dxcc.txt.
 */
static int cmd_update(const char *source_url)
{
	const char *url = (source_url && source_url[0]) ? source_url : DEFAULT_CTY_URL;
	ensure_dxcc_file_seeded();
	const char *dxcc_file = DEFAULT_DXCC_FILE;
	printf("%s", i18n(MSG_DXCC_UPD_START));
	printf(i18n(MSG_DXCC_UPD_SOURCE), url);

	/* 1. Läs in existerande dxcc.txt för att bevara svenska landsnamn */
	RuleList existing_dict;
	rule_list_init(&existing_dict);
	load_existing_swedish_names(dxcc_file, &existing_dict);
	printf(i18n(MSG_DXCC_UPD_EXISTING), existing_dict.count, dxcc_file);

	/* 2. Hämta cty-data från källa */
	size_t raw_sz = 0;
	char *raw = fetch_content(url, &raw_sz);
	if (!raw) {
		rule_list_free(&existing_dict);
		return 1;
	}
	printf(i18n(MSG_DXCC_UPD_FETCHED), raw_sz);

	/* 3. Tolka cty.csv rader */
	RuleList prefixes;
	RuleList exacts;
	rule_list_init(&prefixes);
	rule_list_init(&exacts);

	EntityInfo entities[512];
	int entity_count = 0;

	char *saveptr = NULL;
	char *line = strtok_r(raw, "\r\n", &saveptr);
	while (line != NULL) {
		if (line[0] == '\0') {
			line = strtok_r(NULL, "\r\n", &saveptr);
			continue;
		}

		/* cty.csv format:
		 * 0: primärprefix (t.ex. "3D2/c" el. "*4U1V")
		 * 1: engelskt namn (t.ex. "Conway Reef")
		 * 2: adif dxcc-kod (t.ex. "489")
		 * 3: kontinent (t.ex. "OC")
		 * 4: cq-zon
		 * 5: itu-zon
		 * 6: latitud
		 * 7: longitud
		 * 8: utc-offset
		 * 9: lista av alias/prefix separerade med mellanslag och avslutas med ';'
		 */
		char *f[10] = {0};
		char *p = line;
		int fields_ok = 1;
		for (int i = 0; i < 9; ++i) {
			f[i] = p;
			char *comma = strchr(p, ',');
			if (!comma) {
				f[i] = NULL;
				fields_ok = 0;
				break;
			}
			*comma = '\0';
			p = comma + 1;
		}
		f[9] = fields_ok ? p : NULL;

		if (fields_ok && f[0] && f[1] && f[2] && f[3] && f[9] && entity_count < 512) {
			char prim[32];
			copy_str(prim, sizeof(prim), f[0]);
			/* Ta bort eventuell inledande asterisk */
			char *prim_clean = prim;
			if (prim_clean[0] == '*') prim_clean++;

			const char *eng_name = f[1];
			int adif = atoi(f[2]);
			const char *cont = f[3];
			int cq = atoi(f[4] ? f[4] : "0");
			int itu = atoi(f[5] ? f[5] : "0");
			double lat = f[6] ? parse_double_c(f[6], NULL) : 0.0;
			double lon = f[7] ? parse_double_c(f[7], NULL) : 0.0;
			double tz  = f[8] ? parse_double_c(f[8], NULL) : 0.0;

			/* Bestäm svenskt namn:
			 * 1. Kolla om primärprefix finns i befintlig dxcc.txt
			 * 2. Kolla om något alias finns i befintlig dxcc.txt
			 * 3. Kolla i inbäddad fallbacktabell
			 * 4. Använd engelskt namn
			 */
			const char *swe_name = find_existing_swedish_name(&existing_dict, prim_clean);
			char *aliases_buf = strdup(f[9]);
			if (!aliases_buf) {
				line = strtok_r(NULL, "\r\n", &saveptr);
				continue;
			}
			/* Ta bort avslutande semikolon */
			char *sc = strrchr(aliases_buf, ';');
			if (sc) *sc = '\0';

			if (!swe_name) {
				char tmp_aliases[4096];
				copy_str(tmp_aliases, sizeof(tmp_aliases), aliases_buf);
				char *asave = NULL;
				char *tok = strtok_r(tmp_aliases, " \t", &asave);
				while (tok) {
					char clean_tok[64];
					copy_str(clean_tok, sizeof(clean_tok), tok);
					clean_token(clean_tok);
					char *chk = clean_tok;
					if (chk[0] == '=') chk++;
					swe_name = find_existing_swedish_name(&existing_dict, chk);
					if (swe_name) break;
					tok = strtok_r(NULL, " \t", &asave);
				}
			}

			if (!swe_name) {
				swe_name = get_swedish_fallback_name(eng_name);
			}

			/* Registrera entitetsinfo */
			EntityInfo *ent = &entities[entity_count++];
			copy_str(ent->primary_pfx, sizeof(ent->primary_pfx), prim_clean);
			to_upper_str(ent->primary_pfx);
			copy_str(ent->name_en, sizeof(ent->name_en), eng_name);
			copy_str(ent->name_sv, sizeof(ent->name_sv), swe_name);
			ent->adif = adif;
			copy_str(ent->cont, sizeof(ent->cont), cont);
			ent->cq = cq;
			ent->itu = itu;
			ent->lat = lat;
			ent->lon = lon;
			ent->tz = tz;
			ent->pfx_count = 0;
			ent->exact_count = 0;

			/* Om primärprefixet innehåller snedstreck (t.ex. 3D2/C, HK0/A), spara som prefix */
			if (strchr(ent->primary_pfx, '/') != NULL) {
				rule_list_push(&prefixes, ent->primary_pfx, swe_name, 0);
				ent->pfx_count++;
			}

			/* Tolka alla alias i lista */
			char *asave = NULL;
			char *tok = strtok_r(aliases_buf, " \t", &asave);
			while (tok) {
				char clean_tok[64];
				copy_str(clean_tok, sizeof(clean_tok), tok);
				clean_token(clean_tok);
				if (clean_tok[0] != '\0' && strcmp(clean_tok, "=VERSION") != 0) {
					if (clean_tok[0] == '=') {
						to_upper_str(clean_tok + 1);
						rule_list_push(&exacts, clean_tok + 1, swe_name, 1);
						ent->exact_count++;
					} else {
						to_upper_str(clean_tok);
						rule_list_push(&prefixes, clean_tok, swe_name, 0);
						ent->pfx_count++;
					}
				}
				tok = strtok_r(NULL, " \t", &asave);
			}
			free(aliases_buf);
		}

		line = strtok_r(NULL, "\r\n", &saveptr);
	}

	free(raw);
	rule_list_free(&existing_dict);

	printf(i18n(MSG_DXCC_UPD_FOUND_ENT), entity_count);
	printf(i18n(MSG_DXCC_UPD_EXTRACTED), prefixes.count, exacts.count);

	if (entity_count <= 0 || prefixes.count == 0) {
		fprintf(stderr, i18n(MSG_DXCC_UPD_NO_ENTITIES), dxcc_file);
		rule_list_free(&prefixes);
		rule_list_free(&exacts);
		return 1;
	}

	/* Sortera regler */
	if (prefixes.count > 1) {
		qsort(prefixes.items, prefixes.count, sizeof(RuleItem), cmp_rule_prefix_desc);
	}
	if (exacts.count > 1) {
		qsort(exacts.items, exacts.count, sizeof(RuleItem), cmp_rule_exact_asc);
	}

	/* 4. Skriv atomiskt till temporär fil först */
	char tmp_name[PATH_MAX];
	snprintf(tmp_name, sizeof(tmp_name), "%s.tmp.%ld", dxcc_file, (long)getpid());
	FILE *fp = fopen(tmp_name, "w");
	if (!fp) {
		fprintf(stderr, i18n(MSG_DXCC_UPD_OPEN_TMP), tmp_name, strerror(errno));
		rule_list_free(&prefixes);
		rule_list_free(&exacts);
		return 1;
	}

	time_t now = time(NULL);
	struct tm tm_utc;
	gmtime_r(&now, &tm_utc);
	char time_str[64];
	strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S UTC", &tm_utc);

	/* Räkna deduplicerat antal regler så att filhuvudet stämmer exakt med innehållet */
	size_t unique_pfx = 0;
	for (size_t i = 0; i < prefixes.count; ++i) {
		if (i > 0 && strcmp(prefixes.items[i].key, prefixes.items[i - 1].key) == 0 &&
		    strcmp(prefixes.items[i].country, prefixes.items[i - 1].country) == 0) {
			continue;
		}
		unique_pfx++;
	}
	size_t unique_exact = 0;
	for (size_t i = 0; i < exacts.count; ++i) {
		if (i > 0 && strcmp(exacts.items[i].key, exacts.items[i - 1].key) == 0 &&
		    strcmp(exacts.items[i].country, exacts.items[i - 1].country) == 0) {
			continue;
		}
		unique_exact++;
	}

	fprintf(fp, "# DXCC-prefixdatabas för UEI-Logg\n");
	fprintf(fp, "# Uppdaterad: %s\n", time_str);
	fprintf(fp, "# Källa: Country Files (AD1C) - %s\n", url);
	fprintf(fp, "# Entiteter: %d | Prefix: %zu | Undantag: %zu | Totalt antal regler: %zu\n",
		entity_count, unique_pfx, unique_exact, unique_pfx + unique_exact);
	fprintf(fp, "#\n");
	fprintf(fp, "# Format:\n");
	fprintf(fp, "#   PREFIX;DXCC-land\n");
	fprintf(fp, "#   =EXAKT_SIGNAL;DXCC-land\n");
	fprintf(fp, "#\n");
	fprintf(fp, "# Entitetskatalog med geodata och zoner (används av 'dxcc stat'):\n");
	/* Skriv alltid decimalpunkt i # @E:-metadata oavsett användarens LC_NUMERIC */
	char *saved_num_loc = setlocale(LC_NUMERIC, NULL);
	char saved_num_copy[64] = "";
	if (saved_num_loc) {
		strncpy(saved_num_copy, saved_num_loc, sizeof(saved_num_copy) - 1);
		saved_num_copy[sizeof(saved_num_copy) - 1] = '\0';
	}
	setlocale(LC_NUMERIC, "C");
	for (int i = 0; i < entity_count; ++i) {
		fprintf(fp, "# @E:%d:%s:%d:%d:%.2f:%.2f:%.1f:%s:%s:%s\n",
			entities[i].adif,
			entities[i].cont,
			entities[i].cq,
			entities[i].itu,
			entities[i].lat,
			entities[i].lon,
			entities[i].tz,
			entities[i].primary_pfx,
			entities[i].name_en,
			entities[i].name_sv);
	}
	if (saved_num_copy[0] != '\0') {
		setlocale(LC_NUMERIC, saved_num_copy);
	}
	fprintf(fp, "#\n");
	fprintf(fp, "# --- PREFIXREGLER ---\n");

	/* Skriv deduplicerade prefixregler */
	size_t written_pfx = 0;
	for (size_t i = 0; i < prefixes.count; ++i) {
		if (i > 0 && strcmp(prefixes.items[i].key, prefixes.items[i - 1].key) == 0 &&
		    strcmp(prefixes.items[i].country, prefixes.items[i - 1].country) == 0) {
			continue;
		}
		fprintf(fp, "%s;%s\n", prefixes.items[i].key, prefixes.items[i].country);
		written_pfx++;
	}

	fprintf(fp, "#\n# --- EXAKTA SIGNALUNDANTAG ---\n");
	size_t written_exact = 0;
	for (size_t i = 0; i < exacts.count; ++i) {
		if (i > 0 && strcmp(exacts.items[i].key, exacts.items[i - 1].key) == 0 &&
		    strcmp(exacts.items[i].country, exacts.items[i - 1].country) == 0) {
			continue;
		}
		fprintf(fp, "=%s;%s\n", exacts.items[i].key, exacts.items[i].country);
		written_exact++;
	}

	int write_err = ferror(fp);
	if (fclose(fp) != 0 || write_err) {
		unlink(tmp_name);
		fprintf(stderr, i18n(MSG_DXCC_UPD_WRITE_ERR), tmp_name, dxcc_file);
		rule_list_free(&prefixes);
		rule_list_free(&exacts);
		return 1;
	}

	/* 5. Skapa backup av befintlig dxcc.txt utan att flytta bort den, byt sedan in atomiskt */
	struct stat st;
	if (stat(dxcc_file, &st) == 0) {
		char bak_name[PATH_MAX];
		int bn = snprintf(bak_name, sizeof(bak_name), "%s.bak", dxcc_file);
		if (bn > 0 && (size_t)bn < sizeof(bak_name)) {
			unlink(bak_name);
			int bak_ok = (link(dxcc_file, bak_name) == 0);
			if (!bak_ok) {
				/* Fallback för filsystem utan hårdlänkar (t.ex. FAT/exFAT) */
				FILE *src_fp = fopen(dxcc_file, "rb");
				FILE *dst_fp = src_fp ? fopen(bak_name, "wb") : NULL;
				if (src_fp && dst_fp) {
					char cbuf[8192];
					size_t r;
					int cerr = 0;
					while ((r = fread(cbuf, 1, sizeof(cbuf), src_fp)) > 0) {
						if (fwrite(cbuf, 1, r, dst_fp) != r) {
							cerr = 1;
							break;
						}
					}
					if (ferror(src_fp) || ferror(dst_fp)) cerr = 1;
					if (fclose(dst_fp) != 0) cerr = 1;
					fclose(src_fp);
					if (!cerr) bak_ok = 1;
					else unlink(bak_name);
				} else {
					if (src_fp) fclose(src_fp);
					if (dst_fp) fclose(dst_fp);
				}
			}
			if (bak_ok) {
				printf(i18n(MSG_DXCC_UPD_BACKUP), dxcc_file, bak_name);
			}
		}
	}
	if (rename(tmp_name, dxcc_file) != 0) {
		unlink(tmp_name);
		fprintf(stderr, i18n(MSG_DXCC_UPD_RENAME_ERR), dxcc_file, strerror(errno));
		rule_list_free(&prefixes);
		rule_list_free(&exacts);
		return 1;
	}

	rule_list_free(&prefixes);
	rule_list_free(&exacts);

	printf("%s", i18n(MSG_DXCC_UPD_DONE));
	printf(i18n(MSG_DXCC_UPD_SUM_FILE), dxcc_file);
	printf(i18n(MSG_DXCC_UPD_SUM_ENT), entity_count);
	printf(i18n(MSG_DXCC_UPD_SUM_PFX), written_pfx);
	printf(i18n(MSG_DXCC_UPD_SUM_EXACT), written_exact);
	printf(i18n(MSG_DXCC_UPD_SUM_TOTAL), written_pfx + written_exact);
	printf(i18n(MSG_DXCC_UPD_SUM_TIME), time_str);

	return 0;
}

/**
 * @brief Hjälpfunktion för att formatera tusental i tal (t.ex. 4 819).
 */
static void format_thousands(size_t val, char *buf, size_t buf_sz)
{
	char tmp[32];
	snprintf(tmp, sizeof(tmp), "%zu", val);
	int len = (int)strlen(tmp);
	int out_idx = 0;
	for (int i = 0; i < len; ++i) {
		if (i > 0 && (len - i) % 3 == 0 && out_idx + 1 < (int)buf_sz) {
			buf[out_idx++] = ' ';
		}
		if (out_idx + 1 < (int)buf_sz) {
			buf[out_idx++] = tmp[i];
		}
	}
	buf[out_idx] = '\0';
}

/**
 * @brief Implementering av kommandot "stat":
 * Läser dxcc.txt och presenterar en snygg översiktstabell.
 */
static int cmd_stat(const char *target_file)
{
	if (!target_file || !target_file[0]) {
		ensure_dxcc_file_seeded();
	}
	const char *file_path = (target_file && target_file[0]) ? target_file : DEFAULT_DXCC_FILE;

	struct stat st;
	if (stat(file_path, &st) != 0) {
		fprintf(stderr, i18n(MSG_DXCC_ERR_READ), file_path, strerror(errno));
		fprintf(stderr, "%s", i18n(MSG_DXCC_TIP_UPDATE));
		return 1;
	}

	FILE *fp = fopen(file_path, "r");
	if (!fp) {
		fprintf(stderr, i18n(MSG_DXCC_ERR_OPEN), file_path, strerror(errno));
		return 1;
	}

	char update_time[64] = "";
	char source_info[128] = "";

	typedef struct {
		char name_sv[64];
		char name_en[64];
		char cont[8];
		int pfx_count;
		int exact_count;
	} CountryStat;

	CountryStat *cstats = NULL;
	size_t cstat_count = 0;
	size_t cstat_cap = 0;

	size_t total_pfx = 0;
	size_t total_exact = 0;
	size_t total_lines = 0;
	size_t min_pfx_len = 999;
	size_t max_pfx_len = 0;
	size_t sum_pfx_len = 0;

	/* Kontinenter: EU, AS, NA, SA, AF, OC, AN */
	struct {
		const char *code;
		MsgId name_id;
		int entities;
		int pfx;
		int exact;
	} continents[] = {
		{"EU", MSG_DXCC_CONT_EU, 0, 0, 0},
		{"AS", MSG_DXCC_CONT_AS, 0, 0, 0},
		{"NA", MSG_DXCC_CONT_NA, 0, 0, 0},
		{"SA", MSG_DXCC_CONT_SA, 0, 0, 0},
		{"AF", MSG_DXCC_CONT_AF, 0, 0, 0},
		{"OC", MSG_DXCC_CONT_OC, 0, 0, 0},
		{"AN", MSG_DXCC_CONT_AN, 0, 0, 0},
		{NULL, MSG_COUNT, 0, 0, 0}
	};

	char line[512];
	while (fgets(line, sizeof(line), fp)) {
		total_lines++;
		trim_newline(line);
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '\0') continue;

		if (strncmp(p, "# Uppdaterad:", 13) == 0) {
			copy_str(update_time, sizeof(update_time), p + 13);
			trim_str(update_time);
			continue;
		}
		if (strncmp(p, "# Källa:", 9) == 0) {
			copy_str(source_info, sizeof(source_info), p + 9);
			trim_str(source_info);
			continue;
		}
		if (strncmp(p, "# @E:", 5) == 0) {
			/* @E:adif:cont:cq:itu:lat:lon:tz:prim:eng:sv */
			char *tokens[10] = {0};
			char *cur = p + 5;
			int toks_ok = 1;
			for (int i = 0; i < 9; ++i) {
				tokens[i] = cur;
				char *col = strchr(cur, ':');
				if (!col) {
					toks_ok = 0;
					break;
				}
				*col = '\0';
				cur = col + 1;
			}
			tokens[9] = toks_ok ? cur : NULL;
			const char *cont = tokens[1];
			const char *eng  = (tokens[8] && tokens[8][0]) ? tokens[8] : "";
			const char *swe  = (tokens[9] && tokens[9][0]) ? tokens[9] : eng;
			if (toks_ok && cont && swe && swe[0]) {
				for (int c = 0; continents[c].code != NULL; ++c) {
					if (strcasecmp(continents[c].code, cont) == 0) {
						continents[c].entities++;
						break;
					}
				}
				/* Registrera land i cstats */
				int found = -1;
				for (size_t i = 0; i < cstat_count; ++i) {
					if (strcmp(cstats[i].name_sv, swe) == 0) {
						found = (int)i;
						break;
					}
				}
				if (found < 0) {
					if (cstat_count >= cstat_cap) {
						size_t nc = (cstat_cap == 0) ? 512 : cstat_cap * 2;
						CountryStat *tmp = realloc(cstats, nc * sizeof(CountryStat));
						if (tmp) {
							cstats = tmp;
							cstat_cap = nc;
						}
					}
					if (cstat_count < cstat_cap) {
						copy_str(cstats[cstat_count].name_sv, sizeof(cstats[0].name_sv), swe);
						copy_str(cstats[cstat_count].name_en, sizeof(cstats[0].name_en), eng);
						copy_str(cstats[cstat_count].cont, sizeof(cstats[0].cont), cont);
						cstats[cstat_count].pfx_count = 0;
						cstats[cstat_count].exact_count = 0;
						cstat_count++;
					}
				}
			}
			continue;
		}

		if (*p == '#') continue;

		char *sep = strchr(p, ';');
		if (!sep) continue;
		*sep = '\0';
		const char *k = p;
		const char *country = sep + 1;
		while (*country == ' ' || *country == '\t') country++;

		int is_exact = (k[0] == '=');
		if (is_exact) k++;

		/* Sök eller lägg till land i cstats */
		int c_idx = -1;
		for (size_t i = 0; i < cstat_count; ++i) {
			if (strcmp(cstats[i].name_sv, country) == 0) {
				c_idx = (int)i;
				break;
			}
		}
		if (c_idx < 0) {
			if (cstat_count >= cstat_cap) {
				size_t nc = (cstat_cap == 0) ? 512 : cstat_cap * 2;
				CountryStat *tmp = realloc(cstats, nc * sizeof(CountryStat));
				if (tmp) {
					cstats = tmp;
					cstat_cap = nc;
				}
			}
			if (cstat_count < cstat_cap) {
				copy_str(cstats[cstat_count].name_sv, sizeof(cstats[0].name_sv), country);
				cstats[cstat_count].name_en[0] = '\0';
				cstats[cstat_count].cont[0] = '\0';
				cstats[cstat_count].pfx_count = 0;
				cstats[cstat_count].exact_count = 0;
				c_idx = (int)cstat_count++;
			}
		}

		if (is_exact) {
			total_exact++;
			if (c_idx >= 0) cstats[c_idx].exact_count++;
		} else {
			total_pfx++;
			size_t plen = strlen(k);
			if (plen < min_pfx_len) min_pfx_len = plen;
			if (plen > max_pfx_len) max_pfx_len = plen;
			sum_pfx_len += plen;
			if (c_idx >= 0) cstats[c_idx].pfx_count++;
		}
	}
	fclose(fp);

	/* Summera kontinenter från länder om entitetskatalog saknades */
	int has_catalog = 0;
	for (int c = 0; continents[c].code != NULL; ++c) {
		if (continents[c].entities > 0) has_catalog = 1;
	}
	if (has_catalog) {
		for (size_t i = 0; i < cstat_count; ++i) {
			if (cstats[i].cont[0] != '\0') {
				for (int c = 0; continents[c].code != NULL; ++c) {
					if (strcasecmp(continents[c].code, cstats[i].cont) == 0) {
						continents[c].pfx += cstats[i].pfx_count;
						continents[c].exact += cstats[i].exact_count;
						break;
					}
				}
			}
		}
	}

	char str_sz[32];
	if (st.st_size >= 1024 * 1024) {
		snprintf(str_sz, sizeof(str_sz), "%.1f MB", (double)st.st_size / (1024.0 * 1024.0));
	} else {
		snprintf(str_sz, sizeof(str_sz), "%.1f KB", (double)st.st_size / 1024.0);
	}

	char time_buf[64];
	struct tm tm_file;
	localtime_r(&st.st_mtime, &tm_file);
	strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", &tm_file);

	char num_pfx[32], num_exact[32], num_tot[32], num_lines[32];
	format_thousands(total_pfx, num_pfx, sizeof(num_pfx));
	format_thousands(total_exact, num_exact, sizeof(num_exact));
	format_thousands(total_pfx + total_exact, num_tot, sizeof(num_tot));
	format_thousands(total_lines, num_lines, sizeof(num_lines));

	char src_disp[128];
	copy_str(src_disp, sizeof(src_disp), source_info[0] ? source_info : i18n(MSG_DXCC_UNKNOWN));
	if (utf8_display_width(src_disp) > 56) {
		if (strstr(src_disp, "https://www.country-files.com/cty/cty.csv")) {
			copy_str(src_disp, sizeof(src_disp), "Country Files (AD1C) - country-files.com/cty/cty.csv");
		}
	}

	char sz_line[128];
	snprintf(sz_line, sizeof(sz_line), i18n(MSG_DXCC_STAT_SIZE_LINES), str_sz, num_lines);

	/* RITA TABELL 1: Allmän databasöversikt (inre bredd 78) */
	const char *st_title = i18n(MSG_DXCC_STAT_TITLE);
	int st_tw = utf8_display_width(st_title);
	int st_lpad = (78 - st_tw) / 2;
	if (st_lpad < 0) st_lpad = 0;
	int st_rpad = 78 - st_lpad - st_tw;
	if (st_rpad < 0) st_rpad = 0;

	printf("\n\033[1;36m┌──────────────────────────────────────────────────────────────────────────────┐\033[0m\n");
	printf("\033[1;36m│\033[0m%*s\033[1;37m%s\033[0m%*s\033[1;36m│\033[0m\n",
	       st_lpad, "", st_title, st_rpad, "");
	printf("\033[1;36m├──────────────────────────────────────────────────────────────────────────────┤\033[0m\n");

	struct {
		const char *lbl;
		const char *val;
	} meta_rows[] = {
		{ i18n(MSG_DXCC_STAT_LBL_FILE), file_path },
		{ i18n(MSG_DXCC_STAT_LBL_SIZE), sz_line },
		{ i18n(MSG_DXCC_STAT_LBL_MOD),  time_buf },
		{ i18n(MSG_DXCC_STAT_LBL_UPD),  update_time[0] ? update_time : NULL },
		{ i18n(MSG_DXCC_STAT_LBL_SRC),  src_disp }
	};
	for (size_t i = 0; i < sizeof(meta_rows) / sizeof(meta_rows[0]); ++i) {
		if (meta_rows[i].val == NULL) continue;
		int lw = utf8_display_width(meta_rows[i].lbl);
		int lpad = 20 - lw;
		if (lpad < 1) lpad = 1;
		int vw = utf8_display_width(meta_rows[i].val);
		int vpad = 76 - (lw + lpad) - vw;
		if (vpad < 0) vpad = 0;
		printf("\033[1;36m│\033[0m  %s%*s%s%*s\033[1;36m│\033[0m\n",
		       meta_rows[i].lbl, lpad, "", meta_rows[i].val, vpad, "");
	}
	printf("\033[1;36m├──────────────────────────────────────────────────────────────────────────────┤\033[0m\n");

	char num_ent[16];
	snprintf(num_ent, sizeof(num_ent), "%5zu", cstat_count);
	struct {
		const char *lbl;
		const char *val;
		const char *color;
		int val_w;
	} count_rows[] = {
		{ i18n(MSG_DXCC_STAT_LBL_ENT),   num_ent,   "\033[1;32m", 5 },
		{ i18n(MSG_DXCC_STAT_LBL_PFX),   num_pfx,   "\033[1;33m", 7 },
		{ i18n(MSG_DXCC_STAT_LBL_EXACT), num_exact, "\033[1;33m", 7 },
		{ i18n(MSG_DXCC_STAT_LBL_TOTAL), num_tot,   "\033[1;32m", 7 }
	};
	for (size_t i = 0; i < sizeof(count_rows) / sizeof(count_rows[0]); ++i) {
		int lw = utf8_display_width(count_rows[i].lbl);
		int lpad = 28 - lw;
		if (lpad < 1) lpad = 1;
		int rpad = 76 - (lw + lpad) - count_rows[i].val_w;
		if (rpad < 0) rpad = 0;
		printf("\033[1;36m│\033[0m  \033[1m%s\033[0m%*s%s%*s\033[0m%*s\033[1;36m│\033[0m\n",
		       count_rows[i].lbl, lpad, "",
		       count_rows[i].color, count_rows[i].val_w, count_rows[i].val,
		       rpad, "");
	}
	if (total_pfx > 0) {
		double avg = (double)sum_pfx_len / (double)total_pfx;
		char pfx_stat_str[128];
		snprintf(pfx_stat_str, sizeof(pfx_stat_str), i18n(MSG_DXCC_STAT_PFXLEN_VAL),
			 min_pfx_len, max_pfx_len, avg);
		const char *lbl = i18n(MSG_DXCC_STAT_LBL_PFXLEN);
		int lw = utf8_display_width(lbl);
		int lpad = 20 - lw;
		if (lpad < 1) lpad = 1;
		int vw = utf8_display_width(pfx_stat_str);
		int vpad = 76 - (lw + lpad) - vw;
		if (vpad < 0) vpad = 0;
		printf("\033[1;36m│\033[0m  %s%*s%s%*s\033[1;36m│\033[0m\n",
		       lbl, lpad, "", pfx_stat_str, vpad, "");
	}
	printf("\033[1;36m└──────────────────────────────────────────────────────────────────────────────┘\033[0m\n");

	/* RITA TABELL 2: Fördelning per kontinent om geodata finns */
	if (has_catalog) {
		const char *c_cont = i18n(MSG_DXCC_STAT_COL_CONT);
		const char *c_pfx  = i18n(MSG_DXCC_STAT_COL_PFX);
		const char *c_ex   = i18n(MSG_DXCC_STAT_COL_EXACT);
		const char *c_tot  = i18n(MSG_DXCC_STAT_COL_TOTAL);
		int p_cont = 33 - utf8_display_width(c_cont);
		int p_pfx  = 8 - utf8_display_width(c_pfx);
		int p_ex   = 9 - utf8_display_width(c_ex);
		int p_tot  = 7 - utf8_display_width(c_tot);
		if (p_cont < 0) p_cont = 0;
		if (p_pfx < 0) p_pfx = 0;
		if (p_ex < 0) p_ex = 0;
		if (p_tot < 0) p_tot = 0;

		printf("\n\033[1;36m┌──────────────────────────────────┬──────────┬──────────┬───────────┬─────────┐\033[0m\n");
		printf("\033[1;36m│\033[0m \033[1m%s%*s\033[0m\033[1;36m│\033[0m \033[1m  DXCC   \033[0m\033[1;36m│\033[0m \033[1m%*s%s \033[0m\033[1;36m│\033[0m \033[1m%*s%s \033[0m\033[1;36m│\033[0m \033[1m%*s%s \033[0m\033[1;36m│\033[0m\n",
		       c_cont, p_cont, "",
		       p_pfx, "", c_pfx,
		       p_ex, "", c_ex,
		       p_tot, "", c_tot);
		printf("\033[1;36m├──────────────────────────────────┼──────────┼──────────┼───────────┼─────────┤\033[0m\n");
		size_t sum_c_ent = 0, sum_c_pfx = 0, sum_c_ex = 0;
		for (int c = 0; continents[c].code != NULL; ++c) {
			char pfx_fmt[16], ex_fmt[16], tot_fmt[16];
			format_thousands((size_t)continents[c].pfx, pfx_fmt, sizeof(pfx_fmt));
			format_thousands((size_t)continents[c].exact, ex_fmt, sizeof(ex_fmt));
			format_thousands((size_t)(continents[c].pfx + continents[c].exact), tot_fmt, sizeof(tot_fmt));
			char title[64];
			snprintf(title, sizeof(title), "%s (%s)", i18n(continents[c].name_id), continents[c].code);
			int tw = utf8_display_width(title);
			int pad = 32 - tw;
			if (pad < 0) pad = 0;
			printf("\033[1;36m│\033[0m %s%*s \033[1;36m│\033[0m   %4d   \033[1;36m│\033[0m  %7s \033[1;36m│\033[0m   %7s \033[1;36m│\033[0m %7s \033[1;36m│\033[0m\n",
			       title, pad, "",
			       continents[c].entities, pfx_fmt, ex_fmt, tot_fmt);
			sum_c_ent += continents[c].entities;
			sum_c_pfx += continents[c].pfx;
			sum_c_ex  += continents[c].exact;
		}
		printf("\033[1;36m├──────────────────────────────────┼──────────┼──────────┼───────────┼─────────┤\033[0m\n");
		char stot_pfx[16], stot_ex[16], stot_all[16];
		format_thousands(sum_c_pfx, stot_pfx, sizeof(stot_pfx));
		format_thousands(sum_c_ex, stot_ex, sizeof(stot_ex));
		format_thousands(sum_c_pfx + sum_c_ex, stot_all, sizeof(stot_all));
		int pt_tot = 33 - utf8_display_width(c_tot);
		if (pt_tot < 0) pt_tot = 0;
		printf("\033[1;36m│\033[0m \033[1m%s%*s\033[0m\033[1;36m│\033[0m \033[1;32m  %4zu   \033[0m\033[1;36m│\033[0m \033[1;32m %7s \033[0m\033[1;36m│\033[0m \033[1;32m  %7s \033[0m\033[1;36m│\033[0m \033[1;32m%7s \033[0m\033[1;36m│\033[0m\n",
		       c_tot, pt_tot, "", sum_c_ent, stot_pfx, stot_ex, stot_all);
		printf("\033[1;36m└──────────────────────────────────┴──────────┴──────────┴───────────┴─────────┘\033[0m\n");
	}

	/* RITA TABELL 3: Topp 10 länder med flest regler */
	if (cstat_count > 0) {
		/* Sortera efter totalt antal regler (prefix + undantag) fallande */
		for (size_t i = 0; i < cstat_count - 1; ++i) {
			for (size_t j = i + 1; j < cstat_count; ++j) {
				int tot_i = cstats[i].pfx_count + cstats[i].exact_count;
				int tot_j = cstats[j].pfx_count + cstats[j].exact_count;
				if (tot_j > tot_i) {
					CountryStat tmp = cstats[i];
					cstats[i] = cstats[j];
					cstats[j] = tmp;
				}
			}
		}

		const char *t_ent = i18n(MSG_DXCC_STAT_TOP10_COL);
		const char *t_pfx = i18n(MSG_DXCC_STAT_COL_PFX);
		const char *t_ex  = i18n(MSG_DXCC_STAT_COL_EXACT);
		const char *t_tot = i18n(MSG_DXCC_STAT_COL_TOTAL);
		int pe = 41 - utf8_display_width(t_ent);
		int pp = 8 - utf8_display_width(t_pfx);
		int px = 9 - utf8_display_width(t_ex);
		int pt = 9 - utf8_display_width(t_tot);
		if (pe < 0) pe = 0;
		if (pp < 0) pp = 0;
		if (px < 0) px = 0;
		if (pt < 0) pt = 0;

		printf("\n\033[1;36m┌──────────────────────────────────────────┬──────────┬───────────┬────────────┐\033[0m\n");
		printf("\033[1;36m│\033[0m \033[1m%s%*s\033[0m\033[1;36m│\033[0m \033[1m%*s%s \033[0m\033[1;36m│\033[0m \033[1m%*s%s \033[0m\033[1;36m│\033[0m \033[1m%*s%s  \033[0m\033[1;36m│\033[0m\n",
		       t_ent, pe, "",
		       pp, "", t_pfx,
		       px, "", t_ex,
		       pt, "", t_tot);
		printf("\033[1;36m├──────────────────────────────────────────┼──────────┼───────────┼────────────┤\033[0m\n");
		size_t limit = cstat_count < 10 ? cstat_count : 10;
		for (size_t i = 0; i < limit; ++i) {
			char spfx[16], sex[16], stot[16];
			format_thousands((size_t)cstats[i].pfx_count, spfx, sizeof(spfx));
			format_thousands((size_t)cstats[i].exact_count, sex, sizeof(sex));
			format_thousands((size_t)(cstats[i].pfx_count + cstats[i].exact_count), stot, sizeof(stot));

			const char *disp_name = (i18n_lang() != I18N_SV && cstats[i].name_en[0] != '\0')
						? cstats[i].name_en
						: cstats[i].name_sv;
			int nw = utf8_display_width(disp_name);
			int pad = 40 - nw;
			if (pad < 0) pad = 0;
			printf("\033[1;36m│\033[0m %s%*s \033[1;36m│\033[0m  %7s \033[1;36m│\033[0m   %7s \033[1;36m│\033[0m  %8s  \033[1;36m│\033[0m\n",
			       disp_name, pad, "", spfx, sex, stot);
		}
		printf("\033[1;36m└──────────────────────────────────────────┴──────────┴───────────┴────────────┘\033[0m\n\n");
	}

	if (cstats) free(cstats);
	return 0;
}

/**
 * @brief Implementering av kommandot "lookup":
 * Slår upp en signal i dxcc.txt och visar information.
 */
static int cmd_lookup(const char *target_file, const char *call_in)
{
	if (!call_in || !call_in[0]) {
		fprintf(stderr, "%s", i18n(MSG_DXCC_LOOKUP_USAGE));
		return 1;
	}

	if (!target_file || !target_file[0]) {
		ensure_dxcc_file_seeded();
	}
	const char *file_path = (target_file && target_file[0]) ? target_file : DEFAULT_DXCC_FILE;
	FILE *fp = fopen(file_path, "r");
	if (!fp) {
		fprintf(stderr, i18n(MSG_DXCC_ERR_OPEN), file_path, strerror(errno));
		return 1;
	}

	char call[32];
	size_t clen = 0;
	for (const char *p = call_in; *p && clen < sizeof(call) - 1; ++p) {
		if (!isspace((unsigned char)*p)) call[clen++] = (char)toupper((unsigned char)*p);
	}
	call[clen] = '\0';

	RuleList rules;
	rule_list_init(&rules);

	typedef struct {
		char name_sv[64];
		char name_en[64];
	} NamePair;
	NamePair *name_pairs = NULL;
	size_t name_pair_count = 0;
	size_t name_pair_cap = 0;

	char line[512];
	while (fgets(line, sizeof(line), fp)) {
		trim_newline(line);
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (strncmp(p, "# @E:", 5) == 0) {
			char *tokens[10] = {0};
			char *cur = p + 5;
			int toks_ok = 1;
			for (int i = 0; i < 9; ++i) {
				tokens[i] = cur;
				char *col = strchr(cur, ':');
				if (!col) {
					toks_ok = 0;
					break;
				}
				*col = '\0';
				cur = col + 1;
			}
			tokens[9] = toks_ok ? cur : NULL;
			if (toks_ok && tokens[8] && tokens[8][0] && tokens[9] && tokens[9][0]) {
				if (name_pair_count >= name_pair_cap) {
					size_t nc = (name_pair_cap == 0) ? 512 : name_pair_cap * 2;
					NamePair *tmp = realloc(name_pairs, nc * sizeof(NamePair));
					if (tmp) {
						name_pairs = tmp;
						name_pair_cap = nc;
					}
				}
				if (name_pair_count < name_pair_cap) {
					copy_str(name_pairs[name_pair_count].name_en,
						 sizeof(name_pairs[0].name_en), tokens[8]);
					copy_str(name_pairs[name_pair_count].name_sv,
						 sizeof(name_pairs[0].name_sv), tokens[9]);
					name_pair_count++;
				}
			}
			continue;
		}
		if (*p == '\0' || *p == '#') continue;
		char *sep = strchr(p, ';');
		if (!sep) continue;
		*sep = '\0';
		const char *k = p;
		const char *c = sep + 1;
		while (*c == ' ' || *c == '\t') c++;
		int is_exact = (k[0] == '=');
		if (is_exact) k++;
		rule_list_push(&rules, k, c, is_exact);
	}
	fclose(fp);

	/* Hantera versaler och snedstreck/portabelanrop (t.ex. SM5UEI/OH0 -> OH0, SM5UEI/P -> SM5UEI) */
	(void)clen;
	char lookup_call[64];
	copy_str(lookup_call, sizeof(lookup_call), call);
	to_upper_str(lookup_call);

	char lookup_cand[64];
	copy_str(lookup_cand, sizeof(lookup_cand), lookup_call);
	char *sl = strchr(lookup_cand, '/');
	if (sl != NULL) {
		/* Kontrollera först om hela signalen matchar en snedstrecksregel (t.ex. 3D2/R, VP8/G, HK0/M) */
		int slash_rule_hit = 0;
		for (size_t i = 0; i < rules.count; ++i) {
			if (strchr(rules.items[i].key, '/') == NULL) continue;
			size_t klen = strlen(rules.items[i].key);
			if (rules.items[i].is_exact) {
				if (strcasecmp(rules.items[i].key, lookup_call) == 0) {
					slash_rule_hit = 1;
					break;
				}
			} else if (klen > 0 && strncasecmp(lookup_call, rules.items[i].key, klen) == 0 &&
				   (lookup_call[klen] == '\0' || lookup_call[klen] == '/')) {
				slash_rule_hit = 1;
				break;
			}
		}
		if (!slash_rule_hit) {
			char p1[32], p2[32];
			size_t l1 = (size_t)(sl - lookup_cand);
			if (l1 >= sizeof(p1)) l1 = sizeof(p1) - 1;
			memcpy(p1, lookup_cand, l1);
			p1[l1] = '\0';
			copy_str(p2, sizeof(p2), sl + 1);
			char *sl2 = strchr(p2, '/');
			if (sl2) *sl2 = '\0';
			int is_digit_suffix = (isdigit((unsigned char)p2[0]) && p2[1] == '\0');
			int is_mod = (strcasecmp(p2, "P") == 0 || strcasecmp(p2, "M") == 0 ||
				      strcasecmp(p2, "MM") == 0 || strcasecmp(p2, "AM") == 0 ||
				      strcasecmp(p2, "QRP") == 0 || strcasecmp(p2, "LH") == 0 ||
				      strcasecmp(p2, "A") == 0 || strcasecmp(p2, "B") == 0 ||
				      strcasecmp(p2, "R") == 0 || strcasecmp(p2, "T") == 0 ||
				      strcasecmp(p2, "J") == 0);
			if (is_digit_suffix && l1 > 0) {
				/* Ensiffrigt distriktssuffix (t.ex. OH2ABC/0 -> OH0 Åland) */
				char ovr[32] = "";
				size_t dpos = 0;
				while (dpos < l1 && !isdigit((unsigned char)p1[dpos])) dpos++;
				if (dpos > 0 && dpos < l1 && dpos + 2 < sizeof(ovr)) {
					memcpy(ovr, p1, dpos);
					ovr[dpos] = p2[0];
					ovr[dpos + 1] = '\0';
					copy_str(lookup_cand, sizeof(lookup_cand), ovr);
				} else {
					copy_str(lookup_cand, sizeof(lookup_cand), p1);
				}
			} else if (is_mod) {
				copy_str(lookup_cand, sizeof(lookup_cand), p1);
			} else {
				size_t len1 = strlen(p1);
				size_t len2 = strlen(p2);
				if (len1 == 0) {
					copy_str(lookup_cand, sizeof(lookup_cand), p2);
				} else if (len1 < len2) {
					copy_str(lookup_cand, sizeof(lookup_cand), p1);
				} else if (len2 < len1) {
					copy_str(lookup_cand, sizeof(lookup_cand), p2);
				} else {
					int p1_dig = isdigit((unsigned char)p1[len1 - 1]);
					int p2_dig = isdigit((unsigned char)p2[len2 - 1]);
					copy_str(lookup_cand, sizeof(lookup_cand),
						 (p2_dig && !p1_dig) ? p2 : p1);
				}
			}
		}
	}
	size_t cand_len = strlen(lookup_cand);

	/* 1. Sök exakt (först hela signalen, sedan snedstreckskandidat) */
	const char *hit_country = NULL;
	const char *hit_rule = NULL;
	int hit_exact = 0;

	for (size_t i = 0; i < rules.count; ++i) {
		if (rules.items[i].is_exact &&
		    (strcasecmp(rules.items[i].key, lookup_call) == 0 ||
		     strcasecmp(rules.items[i].key, lookup_cand) == 0)) {
			hit_country = rules.items[i].country;
			hit_rule = rules.items[i].key;
			hit_exact = 1;
			break;
		}
	}

	/* 2. Sök prefix (längsta matchande prefix) */
	if (!hit_country) {
		size_t best_len = 0;
		for (size_t i = 0; i < rules.count; ++i) {
			if (!rules.items[i].is_exact) {
				size_t plen = strlen(rules.items[i].key);
				if (plen <= cand_len && strncasecmp(lookup_cand, rules.items[i].key, plen) == 0) {
					if (plen > best_len) {
						best_len = plen;
						hit_country = rules.items[i].country;
						hit_rule = rules.items[i].key;
					}
				}
			}
		}
	}

	const char *l_title = i18n(MSG_DXCC_LOOKUP_TITLE);
	int lt_w = utf8_display_width(l_title);
	int lt_lpad = (56 - lt_w) / 2;
	if (lt_lpad < 0) lt_lpad = 0;
	int lt_rpad = 56 - lt_lpad - lt_w;
	if (lt_rpad < 0) lt_rpad = 0;

	const char *lbl_call = i18n(MSG_DXCC_LOOKUP_CALL);
	int lc_pad = 15 - utf8_display_width(lbl_call);
	if (lc_pad < 1) lc_pad = 1;

	if (hit_country) {
		const char *disp_country = hit_country;
		if (i18n_lang() != I18N_SV) {
			for (size_t i = 0; i < name_pair_count; ++i) {
				if (strcasecmp(name_pairs[i].name_sv, hit_country) == 0) {
					disp_country = name_pairs[i].name_en;
					break;
				}
			}
		}

		char type_str[64];
		snprintf(type_str, sizeof(type_str), "%s (%s)",
			 hit_exact ? i18n(MSG_DXCC_LOOKUP_EXACT) : i18n(MSG_DXCC_LOOKUP_PREFIX),
			 hit_rule);

		const char *lbl_ctry = i18n(MSG_DXCC_LOOKUP_COUNTRY);
		const char *lbl_match = i18n(MSG_DXCC_LOOKUP_MATCH);
		int lct_pad = 15 - utf8_display_width(lbl_ctry);
		int lm_pad = 15 - utf8_display_width(lbl_match);
		if (lct_pad < 1) lct_pad = 1;
		if (lm_pad < 1) lm_pad = 1;

		int pad_call = 54 - (utf8_display_width(lbl_call) + lc_pad) - utf8_display_width(call);
		if (pad_call < 0) pad_call = 0;

		int pad_country = 54 - (utf8_display_width(lbl_ctry) + lct_pad) - utf8_display_width(disp_country);
		if (pad_country < 0) pad_country = 0;

		int pad_type = 54 - (utf8_display_width(lbl_match) + lm_pad) - utf8_display_width(type_str);
		if (pad_type < 0) pad_type = 0;

		printf("\n\033[1;36m┌────────────────────────────────────────────────────────┐\033[0m\n");
		printf("\033[1;36m│\033[0m%*s\033[1;37m%s\033[0m%*s\033[1;36m│\033[0m\n",
		       lt_lpad, "", l_title, lt_rpad, "");
		printf("\033[1;36m├────────────────────────────────────────────────────────┤\033[0m\n");
		printf("\033[1;36m│\033[0m  %s%*s\033[1;32m%s\033[0m%*s\033[1;36m│\033[0m\n",
		       lbl_call, lc_pad, "", call, pad_call, "");
		printf("\033[1;36m│\033[0m  %s%*s\033[1;33m%s\033[0m%*s\033[1;36m│\033[0m\n",
		       lbl_ctry, lct_pad, "", disp_country, pad_country, "");
		printf("\033[1;36m│\033[0m  %s%*s%s%*s\033[1;36m│\033[0m\n",
		       lbl_match, lm_pad, "", type_str, pad_type, "");
		printf("\033[1;36m└────────────────────────────────────────────────────────┘\033[0m\n\n");
	} else {
		const char *lbl_st = i18n(MSG_DXCC_LOOKUP_STATUS);
		int ls_pad = 15 - utf8_display_width(lbl_st);
		if (ls_pad < 1) ls_pad = 1;

		int pad_call = 54 - (utf8_display_width(lbl_call) + lc_pad) - utf8_display_width(call);
		if (pad_call < 0) pad_call = 0;

		const char *not_found = i18n(MSG_DXCC_LOOKUP_NOT_FOUND);
		int pad_nf = 54 - (utf8_display_width(lbl_st) + ls_pad) - utf8_display_width(not_found);
		if (pad_nf < 0) pad_nf = 0;

		printf("\n\033[1;36m┌────────────────────────────────────────────────────────┐\033[0m\n");
		printf("\033[1;36m│\033[0m%*s\033[1;37m%s\033[0m%*s\033[1;36m│\033[0m\n",
		       lt_lpad, "", l_title, lt_rpad, "");
		printf("\033[1;36m├────────────────────────────────────────────────────────┤\033[0m\n");
		printf("\033[1;36m│\033[0m  %s%*s\033[1;32m%s\033[0m%*s\033[1;36m│\033[0m\n",
		       lbl_call, lc_pad, "", call, pad_call, "");
		printf("\033[1;36m│\033[0m  %s%*s\033[1;31m%s\033[0m%*s\033[1;36m│\033[0m\n",
		       lbl_st, ls_pad, "", not_found, pad_nf, "");
		printf("\033[1;36m└────────────────────────────────────────────────────────┘\033[0m\n\n");
	}

	free(name_pairs);
	rule_list_free(&rules);
	return hit_country ? 0 : 2;
}

/**
 * @brief Visar hjälptext för kommandot.
 */
static void show_help(const char *prog_name)
{
	printf(i18n(MSG_DXCC_HELP_HEADER), APP_FULL_NAME, APP_VERSION, APP_BUILD_DATE);
	printf(i18n(MSG_DXCC_HELP_DESC), DEFAULT_DXCC_FILE);
	printf("%s", i18n(MSG_DXCC_HELP_USAGE));
	printf(i18n(MSG_DXCC_HELP_CMD_HELP), prog_name);
	printf(i18n(MSG_DXCC_HELP_CMD_VER), prog_name, APP_VERSION);
	printf(i18n(MSG_DXCC_HELP_CMD_UPD), prog_name, DEFAULT_DXCC_FILE);
	printf(i18n(MSG_DXCC_HELP_CMD_STAT), prog_name, DEFAULT_DXCC_FILE);
	printf(i18n(MSG_DXCC_HELP_CMD_LOOKUP), prog_name);
	printf(i18n(MSG_DXCC_HELP_OPT_LANG), prog_name);
	printf("%s", i18n(MSG_DXCC_HELP_EXAMPLES));
	printf(i18n(MSG_DXCC_HELP_EX_HELP), prog_name);
	printf(i18n(MSG_DXCC_HELP_EX_VER), prog_name, APP_VERSION);
	printf(i18n(MSG_DXCC_HELP_EX_UPD), prog_name);
	printf(i18n(MSG_DXCC_HELP_EX_STAT), prog_name);
	printf(i18n(MSG_DXCC_HELP_EX_LOOKUP), prog_name);
	printf("%s", i18n(MSG_DXCC_HELP_DEF_SRC));
	printf("  %s\n", DEFAULT_CTY_URL);
}

/**
 * @brief Huvudfunktion för CLI-verktyget dxcc (update, stat, lookup, version, help).
 */
int main(int argc, char **argv)
{
	setlocale(LC_ALL, "");

	I18nLang startup_lang = I18N_SV;
	const char *cli_lang_err_arg = NULL;
	int cli_lang_err = i18n_resolve_cli_lang(argc, argv, get_config_file_path(),
						 &startup_lang, NULL, &cli_lang_err_arg);
	i18n_set_lang(startup_lang);

	if (cli_lang_err == 1) {
		fprintf(stderr, i18n(MSG_CLI_LANG_MISSING_ARG), cli_lang_err_arg);
		return 1;
	} else if (cli_lang_err == 2) {
		fprintf(stderr, i18n(MSG_CLI_LANG_INVALID), cli_lang_err_arg);
		return 1;
	}

	char **pos_argv = calloc((size_t)argc + 1, sizeof(char *));
	int pos_argc = 0;
	if (pos_argv == NULL) {
		return 1;
	}
	if (argc > 0) {
		pos_argv[pos_argc++] = argv[0];
	}
	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--lang") == 0) {
			if (i + 1 < argc) {
				++i;
			}
		} else if (strncmp(argv[i], "--lang=", 7) == 0) {
			/* redan hanterad */
		} else {
			pos_argv[pos_argc++] = argv[i];
		}
	}

	curl_global_init(CURL_GLOBAL_DEFAULT);

	int ret = 0;
	if (pos_argc < 2) {
		show_help(pos_argv[0]);
		ret = 0;
	} else if (strcmp(pos_argv[1], "help") == 0 || strcmp(pos_argv[1], "--help") == 0 || strcmp(pos_argv[1], "-h") == 0) {
		show_help(pos_argv[0]);
		ret = 0;
	} else if (strcmp(pos_argv[1], "version") == 0 || strcmp(pos_argv[1], "--version") == 0 || strcmp(pos_argv[1], "-v") == 0) {
		printf("dxcc version %s (%s)\n", APP_VERSION, APP_BUILD_DATE);
		ret = 0;
	} else if (strcmp(pos_argv[1], "update") == 0 || strcmp(pos_argv[1], "--update") == 0) {
		const char *src = (pos_argc >= 3) ? pos_argv[2] : NULL;
		ret = cmd_update(src);
	} else if (strcmp(pos_argv[1], "stat") == 0 || strcmp(pos_argv[1], "stats") == 0 || strcmp(pos_argv[1], "--stat") == 0) {
		const char *f = (pos_argc >= 3) ? pos_argv[2] : NULL;
		ret = cmd_stat(f);
	} else if (strcmp(pos_argv[1], "lookup") == 0) {
		if (pos_argc < 3) {
			fprintf(stderr, i18n(MSG_DXCC_ERR_NEED_CALL), pos_argv[0]);
			ret = 1;
		} else {
			ret = cmd_lookup(NULL, pos_argv[2]);
		}
	} else {
		fprintf(stderr, i18n(MSG_DXCC_ERR_UNKNOWN_CMD), pos_argv[1]);
		show_help(pos_argv[0]);
		ret = 1;
	}

	curl_global_cleanup();
	free(pos_argv);
	return ret;
}
