/**
 * @file i18n.c
 * @brief Implementation av flerspråkig strängkatalog och trådsäkert språkval.
 */

#include "i18n.h"
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static _Atomic int s_current_lang = I18N_SV;

static const char *const i18n_table[I18N_LANG_COUNT][MSG_COUNT] = {
	[I18N_SV] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = sv,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_EN] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = en,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_FI] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = fi,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_EO] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = eo,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_DA] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = da,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_NO] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = no,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_ES] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = es,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_FR] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = fr,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
	[I18N_DE] = {
#define I18N_MSG(id, sv, en, fi, eo, da, no, es, fr, de) [id] = de,
#include "lang/i18n_strings.def"
#undef I18N_MSG
	},
};

void i18n_set_lang(I18nLang lang)
{
	if (lang < 0 || lang >= I18N_LANG_COUNT) {
		lang = I18N_SV;
	}
	atomic_store_explicit(&s_current_lang, (int)lang, memory_order_relaxed);
}

I18nLang i18n_lang(void)
{
	int v = atomic_load_explicit(&s_current_lang, memory_order_relaxed);
	if (v < 0 || v >= I18N_LANG_COUNT) {
		return I18N_SV;
	}
	return (I18nLang)v;
}

const char *i18n_select_str(const char *sv, const char *translated, I18nLang lang)
{
	if (lang != I18N_SV && translated != NULL && translated[0] != '\0') {
		return translated;
	}
	return (sv != NULL) ? sv : "";
}

const char *i18n(MsgId id)
{
	if (id < 0 || id >= MSG_COUNT) {
		return "";
	}
	I18nLang lang = i18n_lang();
	const char *sv = i18n_table[I18N_SV][id];
	if (lang == I18N_SV) {
		return (sv != NULL) ? sv : "";
	}
	return i18n_select_str(sv, i18n_table[lang][id], lang);
}

const char *i18n_get(I18nLang lang, MsgId id)
{
	if (lang < 0 || lang >= I18N_LANG_COUNT || id < 0 || id >= MSG_COUNT) {
		return NULL;
	}
	return i18n_table[lang][id];
}

int i18n_parse_lang(const char *s, I18nLang *out)
{
	if (s == NULL) {
		return -1;
	}
	while (*s != '\0' && isspace((unsigned char)*s)) {
		s++;
	}
	size_t len = strlen(s);
	while (len > 0 && isspace((unsigned char)s[len - 1])) {
		len--;
	}
	if (len == 0 || len >= 32) {
		return -1;
	}

	char buf[32];
	memcpy(buf, s, len);
	buf[len] = '\0';

	if (strcasecmp(buf, "sv") == 0 || strcasecmp(buf, "swedish") == 0) {
		if (out != NULL) {
			*out = I18N_SV;
		}
		return 0;
	}
	if (strcasecmp(buf, "en") == 0 || strcasecmp(buf, "english") == 0) {
		if (out != NULL) {
			*out = I18N_EN;
		}
		return 0;
	}
	if (strcasecmp(buf, "fi") == 0 || strcasecmp(buf, "finnish") == 0 ||
	    strcasecmp(buf, "suomi") == 0) {
		if (out != NULL) {
			*out = I18N_FI;
		}
		return 0;
	}
	if (strcasecmp(buf, "eo") == 0 || strcasecmp(buf, "esperanto") == 0) {
		if (out != NULL) {
			*out = I18N_EO;
		}
		return 0;
	}
	if (strcasecmp(buf, "da") == 0 || strcasecmp(buf, "danish") == 0 ||
	    strcasecmp(buf, "dansk") == 0) {
		if (out != NULL) {
			*out = I18N_DA;
		}
		return 0;
	}
	if (strcasecmp(buf, "no") == 0 || strcasecmp(buf, "nb") == 0 ||
	    strcasecmp(buf, "norwegian") == 0 || strcasecmp(buf, "norsk") == 0 ||
	    strcasecmp(buf, "bokmål") == 0 || strcasecmp(buf, "bokmal") == 0) {
		if (out != NULL) {
			*out = I18N_NO;
		}
		return 0;
	}
	if (strcasecmp(buf, "es") == 0 || strcasecmp(buf, "spanish") == 0 ||
	    strcasecmp(buf, "español") == 0 || strcasecmp(buf, "espanol") == 0) {
		if (out != NULL) {
			*out = I18N_ES;
		}
		return 0;
	}
	if (strcasecmp(buf, "fr") == 0 || strcasecmp(buf, "french") == 0 ||
	    strcasecmp(buf, "français") == 0 || strcasecmp(buf, "francais") == 0) {
		if (out != NULL) {
			*out = I18N_FR;
		}
		return 0;
	}
	if (strcasecmp(buf, "de") == 0 || strcasecmp(buf, "german") == 0 ||
	    strcasecmp(buf, "deutsch") == 0) {
		if (out != NULL) {
			*out = I18N_DE;
		}
		return 0;
	}
	return -1;
}

const char *i18n_lang_code(I18nLang lang)
{
	switch (lang) {
	case I18N_EN:
		return "en";
	case I18N_FI:
		return "fi";
	case I18N_EO:
		return "eo";
	case I18N_DA:
		return "da";
	case I18N_NO:
		return "no";
	case I18N_ES:
		return "es";
	case I18N_FR:
		return "fr";
	case I18N_DE:
		return "de";
	case I18N_SV:
	default:
		return "sv";
	}
}

const char *i18n_lang_name(I18nLang lang)
{
	switch (lang) {
	case I18N_EN:
		return "English";
	case I18N_FI:
		return "Suomi";
	case I18N_EO:
		return "Esperanto";
	case I18N_DA:
		return "Dansk";
	case I18N_NO:
		return "Norsk";
	case I18N_ES:
		return "Español";
	case I18N_FR:
		return "Français";
	case I18N_DE:
		return "Deutsch";
	case I18N_SV:
	default:
		return "Svenska";
	}
}

I18nLang i18n_read_lang_from_config(const char *config_path)
{
	if (config_path == NULL || config_path[0] == '\0') {
		return I18N_SV;
	}
	FILE *fp = fopen(config_path, "r");
	if (fp == NULL) {
		return I18N_SV;
	}

	I18nLang result = I18N_SV;
	char line[1024];
	while (fgets(line, sizeof(line), fp) != NULL) {
		size_t len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
			line[--len] = '\0';
		}
		char *eq = strchr(line, '=');
		if (eq == NULL) {
			continue;
		}
		*eq = '\0';
		if (strcasecmp(line, "LANGUAGE") == 0) {
			I18nLang parsed;
			if (i18n_parse_lang(eq + 1, &parsed) == 0) {
				result = parsed;
			} else {
				result = I18N_SV;
			}
		}
	}
	fclose(fp);
	return result;
}

int i18n_resolve_cli_lang(int argc, char *const argv[], const char *config_path,
			  I18nLang *out_lang, int *out_from_cli, const char **out_err_arg)
{
	int cli_set = 0;
	I18nLang cli_lang = I18N_SV;
	int err = 0;
	const char *err_arg = NULL;

	for (int i = 1; i < argc; ++i) {
		if (argv[i] == NULL) {
			continue;
		}
		if (strcmp(argv[i], "--lang") == 0) {
			if (i + 1 < argc && argv[i + 1] != NULL) {
				if (i18n_parse_lang(argv[i + 1], &cli_lang) == 0) {
					cli_set = 1;
				} else {
					err = 2;
					err_arg = argv[i + 1];
				}
				++i;
			} else {
				err = 1;
				err_arg = argv[i];
			}
		} else if (strncmp(argv[i], "--lang=", 7) == 0) {
			if (i18n_parse_lang(argv[i] + 7, &cli_lang) == 0) {
				cli_set = 1;
			} else {
				err = 2;
				err_arg = argv[i] + 7;
			}
		}
	}

	I18nLang resolved = cli_set ? cli_lang : i18n_read_lang_from_config(config_path);
	if (out_lang != NULL) {
		*out_lang = resolved;
	}
	if (out_from_cli != NULL) {
		*out_from_cli = cli_set;
	}
	if (out_err_arg != NULL) {
		*out_err_arg = err_arg;
	}
	return err;
}
