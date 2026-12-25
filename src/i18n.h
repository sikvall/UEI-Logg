/**
 * @file i18n.h
 * @brief Flerspråkigt textstöd (i18n) med X-makrokatalog och trådsäkert språkval.
 */

#ifndef I18N_H
#define I18N_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Språk som stöds av UEI-Logg och dxcc.
 */
typedef enum {
	I18N_SV = 0,     /**< Svenska (standardspråk) */
	I18N_EN = 1,     /**< Engelska */
	I18N_FI = 2,     /**< Finska */
	I18N_EO = 3,     /**< Esperanto */
	I18N_DA = 4,     /**< Danska */
	I18N_NO = 5,     /**< Norska (bokmål) */
	I18N_ES = 6,     /**< Spanska */
	I18N_FR = 7,     /**< Franska */
	I18N_DE = 8,     /**< Tyska */
	I18N_LANG_COUNT  /**< Antal språk i katalogen */
} I18nLang;

/**
 * @brief Meddelande-ID genererade ur src/lang/i18n_strings.def.
 */
typedef enum {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) id,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	MSG_COUNT
} MsgId;

/**
 * @brief Sätter aktivt språk trådsäkert. Ogiltigt värde faller tillbaka på svenska.
 * @param lang Önskat språk.
 */
void i18n_set_lang(I18nLang lang);

/**
 * @brief Returnerar aktivt språk trådsäkert.
 */
I18nLang i18n_lang(void);

/**
 * @brief Hämtar sträng på aktivt språk med automatisk fallback till svenska.
 * @param id Meddelande-ID.
 * @return Pekare till statisk strängliteral (aldrig NULL).
 */
const char *i18n(MsgId id);

/**
 * @brief Hämtar rå sträng för ett specifikt språk utan fallback (för enhetstester).
 * @param lang Språk att läsa.
 * @param id Meddelande-ID.
 * @return Pekare till statisk strängliteral, eller NULL vid ogiltigt index.
 */
const char *i18n_get(I18nLang lang, MsgId id);

/**
 * @brief Väljer sträng för angivet språk med fallback till svenska vid NULL/tom sträng.
 * @param sv Svensk grundsträng.
 * @param translated Översatt sträng (får vara NULL eller tom).
 * @param lang Aktivt språk.
 * @return Vald sträng, eller "" om även sv saknas.
 */
const char *i18n_select_str(const char *sv, const char *translated, I18nLang lang);

/**
 * @brief Tolkar språkkod eller språknamn (sv, en, fi, eo, da, no, es, fr, de samt vanliga språknamn), skiftlägesokänsligt.
 * @param s Textsträng att tolka.
 * @param out Pekare till resultatvariabel (sätts endast vid framgång; får vara NULL).
 * @return 0 vid giltigt språk, -1 vid ogiltigt/tomt värde.
 */
int i18n_parse_lang(const char *s, I18nLang *out);

/**
 * @brief Returnerar kanonisk tvåbokstavskod ("sv", "en", "fi", "eo", "da", "no", "es", "fr" eller "de") för angivet språk.
 */
const char *i18n_lang_code(I18nLang lang);

/**
 * @brief Returnerar språkets endonym ("Svenska", "English", "Suomi", "Esperanto", "Dansk", "Norsk", "Español", "Français" eller "Deutsch"), oberoende av aktivt språk.
 */
const char *i18n_lang_name(I18nLang lang);

/**
 * @brief Läser LANGUAGE=-nyckeln direkt ur en station.conf-fil (med fallback till I18N_SV).
 * Används vid tidig CLI-start och av dxcc-verktyget.
 * @param config_path Sökväg till konfigurationsfilen.
 * @return Tolkat språk, eller I18N_SV om filen/nyckeln saknas eller är ogiltig.
 */
I18nLang i18n_read_lang_from_config(const char *config_path);

/**
 * @brief Tolkar --lang / --lang= ur argv och slår samman med station.conf.
 * @param argc Antal argument.
 * @param argv Argumentvektor.
 * @param config_path Sökväg till station.conf (får vara NULL).
 * @param out_lang Resultatspråk (--lang vinner över config_path, fallback I18N_SV).
 * @param out_from_cli Sätts till 1 om --lang angavs giltigt i argv, annars 0 (får vara NULL).
 * @param out_err_arg Vid fel: pekare till felaktig flagga eller ogiltigt värde (får vara NULL).
 * @return 0 vid framgång, 1 om --lang saknar värde, 2 om språkvärdet är ogiltigt.
 */
int i18n_resolve_cli_lang(int argc, char *const argv[], const char *config_path,
			  I18nLang *out_lang, int *out_from_cli, const char **out_err_arg);

#ifdef __cplusplus
}
#endif

#endif /* I18N_H */
