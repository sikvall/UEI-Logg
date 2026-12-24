/**
 * @file rig_cat_hamlib.c
 * @brief Dynamisk laddning av libhamlib.so.4 (dlopen) och radiomodellistan.
 *
 * Öppning av själva radion (rig_open) ligger kvar i CAT-tråden.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "rig_cat_internal.h"
#include "i18n.h"
#include "util.h"

#include <dlfcn.h>
#include <grp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#ifdef HAVE_HAMLIB
RigHamlibApi g_hl;
static pthread_mutex_t g_hl_models_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

#ifdef HAVE_HAMLIB
/**
 * @brief Laddar libhamlib.so.4 dynamiskt via dlopen() och slår upp nödvändiga funktionspekare.
 */
void load_hamlib_runtime(void)
{
	if (g_hl.loaded || g_hl.dl != NULL) return;

	/* Ladda enbart ABI-kompatibel Hamlib 4 (aldrig oversionerad libhamlib.so som kan vara Hamlib 3/5) */
	void *dl = dlopen("libhamlib.so.4", RTLD_LAZY);
	if (!dl) return;

	g_hl.rig_init               = (fn_rig_init_t)dlsym(dl, "rig_init");
	g_hl.rig_open               = (fn_rig_open_t)dlsym(dl, "rig_open");
	g_hl.rig_close              = (fn_rig_close_t)dlsym(dl, "rig_close");
	g_hl.rig_cleanup            = (fn_rig_cleanup_t)dlsym(dl, "rig_cleanup");
	g_hl.rig_token_lookup       = (fn_rig_token_lookup_t)dlsym(dl, "rig_token_lookup");
	g_hl.rig_set_conf           = (fn_rig_set_conf_t)dlsym(dl, "rig_set_conf");
	g_hl.rig_get_freq           = (fn_rig_get_freq_t)dlsym(dl, "rig_get_freq");
	g_hl.rig_set_freq           = (fn_rig_set_freq_t)dlsym(dl, "rig_set_freq");
	g_hl.rig_get_mode           = (fn_rig_get_mode_t)dlsym(dl, "rig_get_mode");
	g_hl.rig_set_mode           = (fn_rig_set_mode_t)dlsym(dl, "rig_set_mode");
	g_hl.rig_parse_mode         = (fn_rig_parse_mode_t)dlsym(dl, "rig_parse_mode");
	g_hl.rig_strrmode           = (fn_rig_strrmode_t)dlsym(dl, "rig_strrmode");
	g_hl.rig_set_debug          = (fn_rig_set_debug_t)dlsym(dl, "rig_set_debug");
	g_hl.rig_set_debug_callback = (fn_rig_set_debug_cb_t)dlsym(dl, "rig_set_debug_callback");
	g_hl.rig_load_all_backends  = (fn_rig_load_all_backends_t)dlsym(dl, "rig_load_all_backends");
	g_hl.rig_list_foreach       = (fn_rig_list_foreach_t)dlsym(dl, "rig_list_foreach");
	g_hl.rig_vfo_op             = (fn_rig_vfo_op_t)dlsym(dl, "rig_vfo_op");
	g_hl.rig_has_get_level      = (fn_rig_has_get_level_t)dlsym(dl, "rig_has_get_level");
	g_hl.rig_get_level          = (fn_rig_get_level_t)dlsym(dl, "rig_get_level");
	g_hl.rig_get_ptt            = (fn_rig_get_ptt_t)dlsym(dl, "rig_get_ptt");
	g_hl.rig_power2mW           = (fn_rig_power2mW_t)dlsym(dl, "rig_power2mW");
	g_hl.rigerror               = (fn_rigerror_t)dlsym(dl, "rigerror");

	if (!g_hl.rig_init || !g_hl.rig_open || !g_hl.rig_close || !g_hl.rig_cleanup ||
	    !g_hl.rig_token_lookup || !g_hl.rig_set_conf ||
	    !g_hl.rig_get_freq || !g_hl.rig_set_freq ||
	    !g_hl.rig_get_mode || !g_hl.rig_set_mode ||
	    !g_hl.rig_parse_mode || !g_hl.rig_strrmode) {
		dlclose(dl);
		memset(&g_hl, 0, sizeof(g_hl));
		return;
	}

	g_hl.dl = dl;
	g_hl.loaded = 1;

	const char **hl_ver = (const char **)dlsym(dl, "hamlib_version2");
	if (hl_ver && *hl_ver) {
		copy_str(g_hl.version, sizeof(g_hl.version), *hl_ver);
	} else {
		copy_str(g_hl.version, sizeof(g_hl.version), "4.x");
	}

	/* Koppla bort stderr-utskrifter så ncurses aldrig skrivs sönder */
	if (g_hl.rig_set_debug_callback) {
		g_hl.rig_set_debug_callback(rig_hamlib_debug_cb, NULL);
	}
	if (g_hl.rig_set_debug) {
		g_hl.rig_set_debug(RIG_DEBUG_ERR);
	}
}
#endif


/**
 * @brief Stänger dlopen-handtaget till libhamlib och nollställer funktionspekarna.
 */
void rig_cat_hamlib_unload(void)
{
#ifdef HAVE_HAMLIB
	if (g_hl.dl) {
		dlclose(g_hl.dl);
		memset(&g_hl, 0, sizeof(g_hl));
	}
#endif
}

/**
 * @brief Returnerar 1 om Hamlib 4 finns inkompilerat och laddat vid körning, annars 0.
 */
int rig_cat_has_hamlib(void)
{
#ifdef HAVE_HAMLIB
	return g_hl.loaded ? 1 : 0;
#else
	return 0;
#endif
}

/**
 * @brief Returnerar versionssträng för laddad Hamlib, eller statusbeskrivning om det saknas.
 */
const char *rig_cat_hamlib_version(void)
{
#ifdef HAVE_HAMLIB
	return g_hl.loaded ? g_hl.version : i18n(MSG_RIG_HL_MISSING);
#else
	return i18n(MSG_RIG_HL_NOT_COMPILED);
#endif
}

/**
 * @brief Kontrollerar om aktuell användare tillhör gruppen dialout (eller uucp) för serieportsåtkomst.
 */
int rig_cat_user_in_dialout(void)
{
	struct group *gr = getgrnam("dialout");
	if (!gr) {
		/* Arch/vissa distros använder uucp istället */
		gr = getgrnam("uucp");
		if (!gr) return 1;
	}
	if (getegid() == gr->gr_gid) return 1;

	int ngroups = getgroups(0, NULL);
	if (ngroups <= 0) return 0;
	gid_t *groups = malloc((size_t)ngroups * sizeof(gid_t));
	if (!groups) return 0;

	int found = 0;
	if (getgroups(ngroups, groups) > 0) {
		for (int i = 0; i < ngroups; ++i) {
			if (groups[i] == gr->gr_gid) {
				found = 1;
				break;
			}
		}
	}
	free(groups);
	return found;
}

#ifdef HAVE_HAMLIB
typedef struct {
	RigModelInfo *items;
	int           count;
	int           cap;
} ModelCollector;

/**
 * @brief Callback till rig_list_foreach() som samlar in alla stödda Hamlib-radiomodeller.
 */
static int collect_model_cb(const struct rig_caps *caps, rig_ptr_t data)
{
	if (!caps || !data) return 1;
	ModelCollector *mc = (ModelCollector *)data;
	if (mc->count >= mc->cap) {
		int ncap = (mc->cap == 0) ? 512 : mc->cap * 2;
		RigModelInfo *narr = realloc(mc->items, (size_t)ncap * sizeof(RigModelInfo));
		if (!narr) return 0;
		mc->items = narr;
		mc->cap = ncap;
	}
	mc->items[mc->count].model_id = (int)caps->rig_model;
	copy_str(mc->items[mc->count].mfg_name, sizeof(mc->items[0].mfg_name),
		 caps->mfg_name ? caps->mfg_name : "");
	copy_str(mc->items[mc->count].model_name, sizeof(mc->items[0].model_name),
		 caps->model_name ? caps->model_name : "");
	mc->count++;
	return 1;
}

/**
 * @brief Sorteringsfunktion för qsort() på modellistan (IC-7300, rigctld och flrig högst upp).
 */
static int cmp_rig_models(const void *a, const void *b)
{
	const RigModelInfo *ma = (const RigModelInfo *)a;
	const RigModelInfo *mb = (const RigModelInfo *)b;
	/* Lägg IC-7300, rigctld och flrig högst upp som snabbval */
	int pa = (ma->model_id == RIG_MODEL_DEFAULT_IC7300) ? 0 :
		 (ma->model_id == RIG_MODEL_ID_NETRIGCTL) ? 1 :
		 (ma->model_id == RIG_MODEL_ID_FLRIG) ? 2 : 3;
	int pb = (mb->model_id == RIG_MODEL_DEFAULT_IC7300) ? 0 :
		 (mb->model_id == RIG_MODEL_ID_NETRIGCTL) ? 1 :
		 (mb->model_id == RIG_MODEL_ID_FLRIG) ? 2 : 3;
	if (pa != pb) return pa - pb;
	int c = strcasecmp(ma->mfg_name, mb->mfg_name);
	if (c != 0) return c;
	return strcasecmp(ma->model_name, mb->model_name);
}
#endif

/**
 * @brief Returnerar en nyallokerad, sorterad lista med alla tillgängliga Hamlib-radiomodeller.
 */
int rig_cat_list_models(RigModelInfo **out_list, int *out_count)
{
	if (!out_list || !out_count) return -1;
	*out_list = NULL;
	*out_count = 0;

#ifdef HAVE_HAMLIB
	if (!g_hl.loaded || !g_hl.rig_load_all_backends || !g_hl.rig_list_foreach) {
		return -1;
	}
	pthread_mutex_lock(&g_hl_models_mutex);
	if (!g_hl.backends_loaded) {
		g_hl.rig_load_all_backends();
		g_hl.backends_loaded = 1;
	}
	ModelCollector mc = { NULL, 0, 0 };
	g_hl.rig_list_foreach(collect_model_cb, &mc);
	pthread_mutex_unlock(&g_hl_models_mutex);
	if (mc.count > 1) {
		qsort(mc.items, (size_t)mc.count, sizeof(RigModelInfo), cmp_rig_models);
	}
	*out_list = mc.items;
	*out_count = mc.count;
	return 0;
#else
	return -1;
#endif
}

/**
 * @brief Slår upp läsbart tillverkar- och modellnamn för angivet Hamlib-modell-ID.
 */
void rig_cat_lookup_model_name(int model_id, char *out_buf, size_t out_sz)
{
	if (!out_buf || out_sz == 0) return;
	if (model_id == RIG_MODEL_DEFAULT_IC7300) {
		copy_str(out_buf, out_sz, "Icom IC-7300");
		return;
	}
	if (model_id == RIG_MODEL_ID_NETRIGCTL) {
		copy_str(out_buf, out_sz, "Hamlib rigctld (TCP)");
		return;
	}
	if (model_id == RIG_MODEL_ID_FLRIG) {
		copy_str(out_buf, out_sz, "flrig (TCP)");
		return;
	}
	if (model_id == RIG_MODEL_ID_DUMMY) {
		copy_str(out_buf, out_sz, "Hamlib Dummy");
		return;
	}

	RigModelInfo *list = NULL;
	int count = 0;
	if (rig_cat_list_models(&list, &count) == 0 && list != NULL) {
		for (int i = 0; i < count; ++i) {
			if (list[i].model_id == model_id) {
				snprintf(out_buf, out_sz, "%s %s", list[i].mfg_name, list[i].model_name);
				free(list);
				return;
			}
		}
		free(list);
	}
	snprintf(out_buf, out_sz, i18n(MSG_RIG_MODEL_FALLBACK), model_id);
}
