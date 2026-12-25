/**
 * @file tui_log_view.c
 * @brief Loggradsvyer: kolumnlayout, filtrerade index och ringläge.
 *
 * Hanterar dynamisk kolumnlayout för loggtabellen, filtrering av loggrader
 * mot sökfilter, ringlägets dolda ID-lista samt radnumrering.
 */

#include "tui.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>

/* Ringläge: fryst mängd av SQLite-id som build_filtered_indices hoppar över. */
static int64_t *s_ring_hidden_ids;
static int s_ring_hidden_n;
static int s_ring_mode;
/* 1 när auto-filter på inskriven signal ska söka hela loggen, även ringlägets dolda rader. */
static int s_ring_full_log;

/**
 * @brief Jämförare för bsearch/qsort på int64_t-array.
 */
static int ring_id_cmp(const void *a, const void *b)
{
	int64_t ia = *(const int64_t *)a;
	int64_t ib = *(const int64_t *)b;
	return (ia > ib) - (ia < ib);
}

/**
 * @brief Returnerar 1 om id finns i ringlägets dolda mängd, annars 0.
 */
static int ring_id_is_hidden(int64_t id)
{
	if (s_ring_hidden_n <= 0 || s_ring_hidden_ids == NULL || id <= 0)
		return 0;
	return bsearch(&id, s_ring_hidden_ids, (size_t)s_ring_hidden_n,
		       sizeof(int64_t), ring_id_cmp) != NULL;
}

/**
 * @brief Sätter de SQLite-id som loggvyn ska hoppa över i ringläge.
 * Tom mängd (count <= 0 eller ids == NULL) stänger filtret.
 * Anroparen äger sin kopia; funktionen tar en egen sorterad kopia.
 */
void tui_set_ring_hidden(const int64_t *ids, int count)
{
	free(s_ring_hidden_ids);
	s_ring_hidden_ids = NULL;
	s_ring_hidden_n = 0;
	if (ids == NULL || count <= 0)
		return;
	int64_t *copy = malloc((size_t)count * sizeof(*copy));
	if (copy == NULL)
		return;
	memcpy(copy, ids, (size_t)count * sizeof(*copy));
	qsort(copy, (size_t)count, sizeof(*copy), ring_id_cmp);
	s_ring_hidden_ids = copy;
	s_ring_hidden_n = count;
}

/**
 * @brief Talar om för TUI:t att ringläget är på, så tillfälliga omritningar
 * (t.ex. bandväljaren) behåller RING-märket i topplisten.
 */
void tui_set_ring_mode(int on)
{
	s_ring_mode = on ? 1 : 0;
}

/**
 * @brief Returnerar 1 om ringläget är aktivt, annars 0.
 */
int tui_get_ring_mode(void)
{
	return s_ring_mode;
}

/**
 * @brief Styr om loggfiltret får se ringlägets dolda rader.
 * På när DX-läget filtrerar på inskriven signal, så tidigare QSO syns även i ringläge.
 */
void tui_set_ring_full_log(int on)
{
	s_ring_full_log = on ? 1 : 0;
}

/**
 * @brief Nummer i loggens #-kolumn.
 * Utan ringläge är det platsen i hela loggen (äldst = 1).
 * I ringläge är #1 den äldsta raden som läget visar.
 */
int tui_qso_row_number(const QSOList *log_list, int actual_idx)
{
	if (actual_idx < 0) {
		return 0;
	}
	if (!s_ring_mode || s_ring_full_log || log_list == NULL || log_list->items == NULL) {
		return actual_idx + 1;
	}

	int limit = actual_idx;
	if (limit >= (int)log_list->count) {
		limit = (int)log_list->count - 1;
	}
	int n = 0;
	for (int i = 0; i <= limit; ++i) {
		if (!ring_id_is_hidden(log_list->items[i].id)) {
			n++;
		}
	}
	return (n > 0) ? n : 1;
}

/**
 * @brief Klipper en kolumn så att den ryms inom tabellens inneryta.
 */
static void clip_layout_col(int *col, int *width, int right)
{
	if (col == NULL || width == NULL || *width <= 0)
		return;
	if (*col > right) {
		*width = 0;
		return;
	}
	if (*col + *width - 1 > right)
		*width = right - *col + 1;
	if (*width < 0)
		*width = 0;
}

/**
 * @brief Beräknar kolumnplaceringar och bredder för loggtabellen baserat på terminalens bredd.
 * QRB döljs före QTH vid minskande bredd, QTH kvarstår ned till 80 kolumner,
 * och QSO-nummerkolumnen tas bort vid < 90 kolumner.
 * @param total_cols Fönsterbredd (COLS).
 * @param layout Utdatapekare till LogColumnLayout-struktur.
 */
void calculate_log_column_layout(int total_cols, LogColumnLayout *layout)
{
	calculate_log_column_layout_fit(total_cols, total_cols, layout);
}

/**
 * @brief Beräknar loggkolumner med fönsterbredd för synlighet och tabellbredd för placering.
 * QTH- och #-trösklarna följer fönstret (COLS). Kolumnerna ryms inom table_w.
 * @param window_cols Fönsterbredd (COLS).
 * @param table_w Loggrutans bredd (main_w).
 * @param layout Utdatapekare till LogColumnLayout-struktur.
 */
void calculate_log_column_layout_fit(int window_cols, int table_w, LogColumnLayout *layout)
{
	if (!layout) return;
	memset(layout, 0, sizeof(*layout));

	if (table_w < 1)
		table_w = 1;

	layout->show_qso_num = (window_cols >= 90) ? 1 : 0;

	int max_col = table_w - 3;

	const int base_rst  = 11; /* Utökade signalrapporter (t.ex. '59+10/59+25') */
	const int base_name = 14;
	const int base_qth  = 13;
	const int min_qth   = 10;
	const int max_qth   = 30;
	const int base_qrb  = 6;  /* Siffra utan 'km' */
	const int base_quj  = 5;  /* Bäring i grader (t.ex. ' 145°') */
	const int base_loc  = 8;
	const int base_dxcc = 16;

	layout->w_rst = base_rst;
	layout->col_ny = 2;

	if (layout->show_qso_num) {
		layout->col_num  = 5;
		layout->col_date = 11;
		layout->col_time = 18;
		layout->col_call = 23;
		layout->col_freq = 34;
		layout->col_band = 43;
		layout->col_mode = 50;
		layout->col_rst  = 55;
		layout->col_name = layout->col_rst + layout->w_rst + 1;
	} else {
		layout->col_num  = 0;
		layout->col_date = 5;
		layout->col_time = 12;
		layout->col_call = 17;
		layout->col_freq = 28;
		layout->col_band = 37;
		layout->col_mode = 44;
		layout->col_rst  = 49;
		layout->col_name = layout->col_rst + layout->w_rst + 1;
	}

	int col_name = layout->col_name;
	int avail_total = max_col - col_name + 1;

	if (max_col >= col_name + 66) {
		/* Full bredd: Alla kolumner visas (Namn, QTH, QRB, QUJ, Lokator, DXCC + ev. OP) */
		const int base_op = 8;
		layout->w_dxcc = base_dxcc;
		layout->w_loc = base_loc;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		int extra = max_col - (col_name + 66);
		if (extra >= base_op + 1) {
			layout->w_op = base_op;
			extra -= (base_op + 1);
		}
		int qth_extra = (extra > (max_qth - base_qth)) ? (max_qth - base_qth) : extra;
		layout->w_qth = base_qth + qth_extra;
		int rem = extra - qth_extra;
		if (rem > 0) {
			int name_extra = (rem > 6) ? 6 : rem;
			layout->w_name += name_extra;
		}
		layout->col_qth  = col_name + layout->w_name + 1;
		layout->col_qrb  = layout->col_qth + layout->w_qth + 1;
		layout->col_quj  = layout->col_qrb + layout->w_qrb + 1;
		layout->col_loc  = layout->col_quj + layout->w_quj + 1;
		layout->col_dxcc = layout->col_loc + layout->w_loc + 1;
		if (layout->w_op > 0) {
			layout->col_op = layout->col_dxcc + layout->w_dxcc + 1;
		}
	} else if (max_col >= col_name + 49) {
		/* DXCC döljs först: Namn, QTH, QRB, QUJ, Lokator visas */
		layout->w_dxcc = 0;
		layout->w_loc = base_loc;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		int extra = max_col - (col_name + 49);
		layout->w_qth = base_qth + extra;
		if (layout->w_qth > max_qth) layout->w_qth = max_qth;
		layout->col_qth = col_name + layout->w_name + 1;
		layout->col_qrb = layout->col_qth + layout->w_qth + 1;
		layout->col_quj = layout->col_qrb + layout->w_qrb + 1;
		layout->col_loc = layout->col_quj + layout->w_quj + 1;
	} else if (max_col >= col_name + 41) {
		/* Lokator döljs därefter: Namn, QTH (>= 13), QRB, QUJ visas */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		int extra = max_col - (col_name + 41);
		layout->w_qth = base_qth + extra;
		if (layout->w_qth > max_qth) layout->w_qth = max_qth;
		layout->col_qth = col_name + layout->w_name + 1;
		layout->col_qrb = layout->col_qth + layout->w_qth + 1;
		layout->col_quj = layout->col_qrb + layout->w_qrb + 1;
	} else if (max_col >= col_name + 38) {
		/* Lokator döljs, QTH minskas mot 10 tecken, QRB och QUJ visas fortfarande */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = base_quj;
		layout->w_qrb = base_qrb;
		layout->w_name = base_name;
		layout->w_qth = max_col - (col_name + base_name + 1 + base_qrb + 1 + base_quj + 1);
		if (layout->w_qth < min_qth) layout->w_qth = min_qth;
		if (layout->w_qth > max_qth) layout->w_qth = max_qth;
		layout->col_qth = col_name + layout->w_name + 1;
		layout->col_qrb = layout->col_qth + layout->w_qth + 1;
		layout->col_quj = layout->col_qrb + layout->w_qrb + 1;
	} else if (window_cols >= 80) {
		/* QRB och QUJ döljs samtidigt FÖRE QTH. QTH förblir synlig så länge fönstret >= 80 */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = 0;
		layout->w_qrb = 0;
		if (avail_total >= base_name + 1 + min_qth) {
			layout->w_name = base_name;
			int qth_space = avail_total - (base_name + 1);
			if (qth_space > max_qth) qth_space = max_qth;
			if (qth_space < min_qth) qth_space = min_qth;
			layout->w_qth = qth_space;
			layout->col_qth = col_name + layout->w_name + 1;
		} else {
			layout->w_qth = min_qth;
			layout->w_name = avail_total - (min_qth + 1);
			if (layout->w_name < 3) layout->w_name = 3;
			layout->col_qth = col_name + layout->w_name + 1;
		}
	} else if (max_col >= col_name + 3) {
		/* Vid < 80 kolumner döljs QTH helt; endast Namn visas */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = 0;
		layout->w_qrb = 0;
		layout->w_qth = 0;
		layout->w_name = max_col - col_name + 1;
		if (layout->w_name > base_name) layout->w_name = base_name;
	} else {
		/* Mycket smalt fönster */
		layout->w_dxcc = 0;
		layout->w_loc = 0;
		layout->w_quj = 0;
		layout->w_qrb = 0;
		layout->w_qth = 0;
		layout->w_name = 0;
	}

	{
		int right = table_w - 2;

		clip_layout_col(&layout->col_name, &layout->w_name, right);
		clip_layout_col(&layout->col_qth, &layout->w_qth, right);
		clip_layout_col(&layout->col_qrb, &layout->w_qrb, right);
		clip_layout_col(&layout->col_quj, &layout->w_quj, right);
		clip_layout_col(&layout->col_loc, &layout->w_loc, right);
		clip_layout_col(&layout->col_dxcc, &layout->w_dxcc, right);
		clip_layout_col(&layout->col_op, &layout->w_op, right);
	}

	/*
	 * När spotrutan gör tabellen smalare ska namn och QTH ändå synas om
	 * fönstret är minst 80. RST krymps först så att båda kolumnerna ryms.
	 */
	if (window_cols >= 80 && (layout->w_name <= 0 || layout->w_qth < 4)) {
		int right = table_w - 2;
		int name_w = 3;
		int qth_want = 6;
		int avail;
		int max_rst;

		max_rst = right - layout->col_rst - (name_w + 1 + qth_want);
		if (max_rst < 5)
			max_rst = 5;
		if (layout->w_rst > max_rst)
			layout->w_rst = max_rst;
		layout->col_name = layout->col_rst + layout->w_rst + 1;
		avail = right - layout->col_name + 1;
		if (avail >= name_w + 2) {
			layout->w_name = name_w;
			layout->col_qth = layout->col_name + layout->w_name + 1;
			layout->w_qth = avail - name_w - 1;
			if (layout->w_qth > 10)
				layout->w_qth = 10;
		} else if (avail > 0) {
			layout->w_name = avail;
			layout->w_qth = 0;
		} else {
			layout->w_name = 0;
			layout->w_qth = 0;
		}
	}
}

/**
 * @brief Bygger en filtrerad array med index för loggrader som matchar sökfilter eller aktiv anropssignal.
 * @param log_list Logglistan.
 * @param search_filter Söktext.
 * @param indices_out Array som fylls med matchande index.
 * @param max_out Maxstorlek på indices_out.
 * @return Antal matchande rader.
 */
int build_filtered_indices(const QSOList *log_list, const char *search_filter,
			   int *indices_out, int max_out)
{
	int count = 0;
	if (log_list == NULL || indices_out == NULL || max_out <= 0) return 0;

	for (int i = (int)log_list->count - 1; i >= 0 && count < max_out; --i) {
		const QSO *q = &log_list->items[i];
		if (!s_ring_full_log && ring_id_is_hidden(q->id))
			continue;
		if (search_filter == NULL || search_filter[0] == '\0') {
			indices_out[count++] = i;
		} else {
			if (utf8_contains_ci(q->call, search_filter) ||
			    utf8_contains_ci(q->name, search_filter) ||
			    utf8_contains_ci(q->qth, search_filter) ||
			    utf8_contains_ci(q->gridsquare, search_filter) ||
			    utf8_contains_ci(q->comment, search_filter) ||
			    utf8_contains_ci(q->band, search_filter) ||
			    utf8_contains_ci(q->mode, search_filter)) {
				indices_out[count++] = i;
			}
		}
	}
	return count;
}
