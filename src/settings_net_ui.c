/**
 * @file settings_net_ui.c
 * @brief Inställningsmodal för Multi-op LAN-synk (P2P-mesh).
 */

#include "settings.h"
#include "i18n.h"
#include "net_sync.h"
#include "tui.h"
#include "util.h"
#include <ctype.h>
#include <ncurses.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief Konfigurationsmodal för Multi-op LAN-synk (P2P-mesh över UDP/TCP).
 * @return 1 om användaren sparade ändringar, 0 vid avbryt.
 */
int run_net_sync_settings_modal(StationSettings *edit, char *status_msg, size_t status_sz)
{
	if (!edit) return 0;
	NetSyncConfig tmp = edit->net_sync;
	if (tmp.port <= 0) tmp.port = NET_SYNC_DEFAULT_PORT;
	char udp_port_str[16];
	char tcp_port_str[16];
	snprintf(udp_port_str, sizeof(udp_port_str), "%d", tmp.port);
	snprintf(tcp_port_str, sizeof(tcp_port_str), "%d", tmp.tcp_port > 0 ? tmp.tcp_port : (tmp.port + 1));

	int active = 0; /* 0=På/Av, 1=Prio, 2=UDP-port, 3=TCP-port, 4=NIC/Bind-IP, 5=Peers, 6=PIN */
	const int NUM_F = 7;

	while (1) {
		int win_w = 84;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 46) win_w = 46;
		int win_h = 16;
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, i18n(MSG_NETSET_TITLE), 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		const char *labels[7] = {
			i18n(MSG_NETSET_LBL_SYNC),
			i18n(MSG_NETSET_LBL_COORD),
			i18n(MSG_NETSET_LBL_UDP),
			i18n(MSG_NETSET_LBL_TCP),
			i18n(MSG_NETSET_LBL_BIND),
			i18n(MSG_NETSET_LBL_PEERS),
			i18n(MSG_NETSET_LBL_PIN)
		};
		int fcol = left_x + 18;
		int fw = win_w - 21;
		if (fw < 12) fw = 12;

		for (int i = 0; i < NUM_F; ++i) {
			int y = top_y + 2 + i;
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(y, left_x + 2, "%-15s", labels[i]);
			attroff(COLOR_PAIR(CP_LABEL));

			int is_a = (i == active);
			attron(COLOR_PAIR(is_a ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE) | (is_a ? A_BOLD : 0));
			mvhline(y, fcol, ' ', fw);
			if (i == 0) {
				mvprintw(y, fcol, "< %s >", tmp.enabled ? i18n(MSG_NETSET_VAL_ON_MESH) : i18n(MSG_SET_VAL_OFF));
			} else if (i == 1) {
				mvprintw(y, fcol, "< %s >", tmp.prio ? i18n(MSG_NETSET_VAL_PREF) : i18n(MSG_NETSET_VAL_NORM));
			} else if (i == 2) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, udp_port_str);
			} else if (i == 3) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tcp_port_str);
			} else if (i == 4) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tmp.bind_addr);
			} else if (i == 5) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tmp.peers);
			} else if (i == 6) {
				mvprintw(y, fcol, "%-*.*s", fw, fw, tmp.pin);
			}
			attroff(COLOR_PAIR(is_a ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE) | (is_a ? A_BOLD : 0));
		}

		{
			char hline_buf[256];
			int inner_w = win_w - 4;
			attron(COLOR_PAIR(CP_LABEL));
			utf8_pad_or_clip(hline_buf, sizeof(hline_buf),
					 i18n(MSG_NETSET_HINT_BIND),
					 inner_w, 0);
			mvprintw(top_y + 10, left_x + 2, "%s", hline_buf);
			char p_hint[128];
			snprintf(p_hint, sizeof(p_hint),
				 i18n(MSG_NETSET_HINT_PEERS), NET_SYNC_PROTO_VERSION);
			utf8_pad_or_clip(hline_buf, sizeof(hline_buf), p_hint, inner_w, 0);
			mvprintw(top_y + 11, left_x + 2, "%s", hline_buf);
			attroff(COLOR_PAIR(CP_LABEL));

			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			utf8_pad_or_clip(hline_buf, sizeof(hline_buf),
					 i18n(MSG_NETSET_HINT_WARN),
					 inner_w, 0);
			mvprintw(top_y + 12, left_x + 2, "%s", hline_buf);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(top_y + win_h - 2, left_x + 2, "%s", i18n(MSG_NETSET_FOOTER));
			attroff(COLOR_PAIR(CP_LABEL));
		}

		curs_set((active >= 2) ? 1 : 0);
		if (active >= 2) {
			const char *cur_s = (active == 2) ? udp_port_str :
					    (active == 3) ? tcp_port_str :
					    (active == 4) ? tmp.bind_addr :
					    (active == 5) ? tmp.peers : tmp.pin;
			int cx = fcol + utf8_display_width(cur_s);
			if (cx > fcol + fw - 1) cx = fcol + fw - 1;
			move(top_y + 2 + active, cx);
		}
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(200, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (rc == KEY_CODE_YES && wch == KEY_MOUSE) {
			MEVENT mev;
			(void)getmouse(&mev);
			continue;
		}
		if (wch == 27) return 0;
		if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return 0;
		}
		if (wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			int up = atoi(udp_port_str);
			int tp = atoi(tcp_port_str);
			tmp.port = (up > 0 && up < 65535) ? up : NET_SYNC_DEFAULT_PORT;
			tmp.tcp_port = (tp > 0 && tp <= 65535) ? tp : 0;
			trim_str(tmp.bind_addr);
			trim_str(tmp.peers);
			trim_str(tmp.pin);
			edit->net_sync = tmp;
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, i18n(MSG_NETSET_SAVED_FMT),
					 tmp.enabled ? i18n(MSG_NETSET_ON_UPPER) : i18n(MSG_MODAL_NET_OFF),
					 tmp.port,
					 tmp.tcp_port > 0 ? tmp.tcp_port : (tmp.port + 1),
					 tmp.bind_addr[0] ? ", bind " : "",
					 tmp.bind_addr);
			}
			return 1;
		}
		if ((rc == KEY_CODE_YES && wch == KEY_DOWN) || wch == '\t') {
			active = (active + 1) % NUM_F;
		} else if ((rc == KEY_CODE_YES && wch == KEY_UP) || (rc == KEY_CODE_YES && wch == KEY_BTAB)) {
			active = (active + NUM_F - 1) % NUM_F;
		} else if (active == 0 && (wch == ' ' || (rc == KEY_CODE_YES && (wch == KEY_LEFT || wch == KEY_RIGHT)))) {
			tmp.enabled = !tmp.enabled;
		} else if (active == 1 && (wch == ' ' || (rc == KEY_CODE_YES && (wch == KEY_LEFT || wch == KEY_RIGHT)))) {
			tmp.prio = !tmp.prio;
		} else if (active >= 2) {
			char *dst = (active == 2) ? udp_port_str :
				    (active == 3) ? tcp_port_str :
				    (active == 4) ? tmp.bind_addr :
				    (active == 5) ? tmp.peers : tmp.pin;
			size_t dsz = (active == 2) ? sizeof(udp_port_str) :
				     (active == 3) ? sizeof(tcp_port_str) :
				     (active == 4) ? sizeof(tmp.bind_addr) :
				     (active == 5) ? sizeof(tmp.peers) : sizeof(tmp.pin);
			size_t len = strlen(dst);
			if ((rc == KEY_CODE_YES && wch == KEY_BACKSPACE) || wch == 127 || wch == '\b') {
				if (len > 0) dst[len - 1] = '\0';
			} else if (rc == OK && wch >= 32 && wch < 127) {
				if ((active == 2 || active == 3) && !isdigit((int)wch)) continue;
				if (len + 1 < dsz) {
					dst[len] = (char)wch;
					dst[len + 1] = '\0';
				}
			}
		}
	}
}
