/**
 * @file rig_cat_internal.h
 * @brief Intern delad yta för rig_cat-modulerna. Ingår inte i det publika API:t.
 */

#ifndef RIG_CAT_INTERNAL_H
#define RIG_CAT_INTERNAL_H

#include "rig_cat.h"

#include <stdarg.h>

#ifdef HAVE_HAMLIB
#include <hamlib/rig.h>
/* Äldre Hamlib (< 4.5, t.ex. 4.3.1 i Ubuntu 22.04) har endast typedef long token_t,
 * medan nyare Hamlib 4.x definierar hamlib_token_t samt #define token_t hamlib_token_t. */
#if !defined(token_t) && !defined(hamlib_token_t)
typedef token_t hamlib_token_t;
#endif

typedef RIG *(*fn_rig_init_t)(rig_model_t);
typedef int (*fn_rig_open_t)(RIG *);
typedef int (*fn_rig_close_t)(RIG *);
typedef int (*fn_rig_cleanup_t)(RIG *);
typedef hamlib_token_t (*fn_rig_token_lookup_t)(RIG *, const char *);
typedef int (*fn_rig_set_conf_t)(RIG *, hamlib_token_t, const char *);
typedef int (*fn_rig_get_freq_t)(RIG *, vfo_t, freq_t *);
typedef int (*fn_rig_set_freq_t)(RIG *, vfo_t, freq_t);
typedef int (*fn_rig_get_mode_t)(RIG *, vfo_t, rmode_t *, pbwidth_t *);
typedef int (*fn_rig_set_mode_t)(RIG *, vfo_t, rmode_t, pbwidth_t);
typedef rmode_t (*fn_rig_parse_mode_t)(const char *);
typedef const char *(*fn_rig_strrmode_t)(rmode_t);
typedef void (*fn_rig_set_debug_t)(enum rig_debug_level_e);
typedef vprintf_cb_t (*fn_rig_set_debug_cb_t)(vprintf_cb_t, rig_ptr_t);
typedef int (*fn_rig_load_all_backends_t)(void);
typedef int (*fn_rig_list_foreach_t)(int (*)(const struct rig_caps *, rig_ptr_t), rig_ptr_t);
typedef int (*fn_rig_vfo_op_t)(RIG *, vfo_t, vfo_op_t);
typedef setting_t (*fn_rig_has_get_level_t)(RIG *, setting_t);
typedef int (*fn_rig_get_level_t)(RIG *, vfo_t, setting_t, value_t *);
typedef int (*fn_rig_get_ptt_t)(RIG *, vfo_t, ptt_t *);
typedef int (*fn_rig_power2mW_t)(RIG *, unsigned int *, float, freq_t, rmode_t);
typedef const char *(*fn_rigerror_t)(int);

typedef struct {
	void                      *dl;
	int                        loaded;
	int                        backends_loaded;
	char                       version[32];
	fn_rig_init_t              rig_init;
	fn_rig_open_t              rig_open;
	fn_rig_close_t             rig_close;
	fn_rig_cleanup_t           rig_cleanup;
	fn_rig_token_lookup_t      rig_token_lookup;
	fn_rig_set_conf_t          rig_set_conf;
	fn_rig_get_freq_t          rig_get_freq;
	fn_rig_set_freq_t          rig_set_freq;
	fn_rig_get_mode_t          rig_get_mode;
	fn_rig_set_mode_t          rig_set_mode;
	fn_rig_parse_mode_t        rig_parse_mode;
	fn_rig_strrmode_t          rig_strrmode;
	fn_rig_set_debug_t         rig_set_debug;
	fn_rig_set_debug_cb_t      rig_set_debug_callback;
	fn_rig_load_all_backends_t rig_load_all_backends;
	fn_rig_list_foreach_t      rig_list_foreach;
	fn_rig_vfo_op_t            rig_vfo_op;
	fn_rig_has_get_level_t     rig_has_get_level;
	fn_rig_get_level_t         rig_get_level;
	fn_rig_get_ptt_t           rig_get_ptt;
	fn_rig_power2mW_t          rig_power2mW;
	fn_rigerror_t              rigerror;
} RigHamlibApi;

extern RigHamlibApi g_hl;

/** @brief Laddar libhamlib.so.4 och slår upp funktionspekare. */
void load_hamlib_runtime(void);

/** @brief Hamlib-callback som fångar bibliotekets logg utan att störa ncurses. */
int rig_hamlib_debug_cb(enum rig_debug_level_e debug_level,
			rig_ptr_t user_data,
			const char *fmt, va_list ap);

/** @brief Formaterar och loggar en textrad till debug-ringbufferten. */
void debug_log(RigDebugDir dir, const char *fmt, ...);
#endif

/** @brief Stänger dlopen-handtaget till libhamlib. */
void rig_cat_hamlib_unload(void);

/** @brief Hittar /dev/serial/by-id-länken för en öppen serieport. */
void find_by_id_for_port(const char *port, char *out, size_t out_sz);

/** @brief Normaliserar dB per S-enhet till 3 eller 6. */
int norm_db_per_s(int db_per_s);

/** @brief Normaliserar peak-hold-avklingning till 3 eller 6 dB/s. */
int norm_decay_db_sec(int decay_db_sec);

#endif /* RIG_CAT_INTERNAL_H */
