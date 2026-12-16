/**
 * @file tui.c
 * @brief Terminalgränssnitt: init, ramar, DX-huvudskärm, sök och dialoger.
 */

#include "tui.h"
#include "net_sync.h"
#include "help.h"
#include "db.h"
#include "dxcc.h"
#include "logg.h"
#include "qrb.h"
#include "space_weather.h"
#include "dxcluster.h"
#include "rig_cat.h"
#include "util.h"
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include "theme_editor.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

/*
 * Direktavläsning av nedtryckt Ctrl-tangent i både konsolläge (icke-X) och X11:
 *   1. Linux-konsol (VT): ioctl(fd, TIOCLINUX, &sub=6) -> TIOCL_GETSHIFTSTATE
 *      (direkt på STDIN_FILENO, /dev/tty eller aktiv /dev/ttyN under tmux/screen).
 *   2. Lokal X11-terminal: dlopen("libX11.so.6") + XQueryPointer (ControlMask).
 *   3. Linux evdev-reserv: EVIOCGKEY på läsbara /dev/input/event* (t.ex. kmscon/fbterm/Wayland).
 */
#define UEI_TIOCL_GETSHIFTSTATE 6
/* KG_CTRL (2), KG_CTRLL (6), KG_CTRLR (7) enligt <linux/keyboard.h> */
#define UEI_KG_CTRL_MASK        ((1U << 2) | (1U << 6) | (1U << 7))

/* Linux evdev UAPI-konstanter utan namnkonflikt med ncurses KEY_* */
#define UEI_EV_SYN              0x00
#define UEI_EV_KEY              0x01
#define UEI_EV_MSC              0x04
#define UEI_KEY_LEFTCTRL        29
#define UEI_KEY_A               30
#define UEI_KEY_RIGHTCTRL       97
#define UEI_KEY_BITMAP_BYTES    96
#define UEI_MAX_EVDEV_FDS       4

/* X11 ControlMask enligt <X11/X.h> */
#define UEI_X11_CONTROL_MASK    (1U << 2)

struct uei_input_mask {
	uint32_t type;
	uint32_t codes_size;
	uint64_t codes_ptr;
};

#ifdef _IOC
#define UEI_EVIOCGKEY(len)     _IOC(_IOC_READ, 'E', 0x18, (len))
#define UEI_EVIOCGBIT(ev, len) _IOC(_IOC_READ, 'E', 0x20 + (ev), (len))
#define UEI_EVIOCSMASK         _IOW('E', 0x93, struct uei_input_mask)
#endif

typedef void *(*fn_xopen_display_t)(const char *);
typedef int (*fn_xclose_display_t)(void *);
typedef unsigned long (*fn_xdefault_root_t)(void *);
typedef void *(*fn_xset_err_handler_t)(int (*)(void *, void *));
typedef int (*fn_xquery_pointer_t)(void *, unsigned long, unsigned long *,
				   unsigned long *, int *, int *,
				   int *, int *, unsigned int *);

static struct {
	int                 initialized;
	int                 vt_use_stdin;
	int                 vt_fd;
	void               *x11_dl;
	void               *x11_dpy;
	unsigned long       x11_root;
	fn_xclose_display_t x11_close_display;
	fn_xquery_pointer_t x11_query_pointer;
	int                 evdev_fds[UEI_MAX_EVDEV_FDS];
	int                 evdev_cnt;
} s_ctrl_det = { 0, 0, -1, NULL, NULL, 0UL, NULL, NULL, { -1, -1, -1, -1 }, 0 };

static int noop_x11_error_handler(void *dpy, void *ev)
{
	(void)dpy;
	(void)ev;
	return 0;
}

static int vt_fd_supports_shiftstate(int fd)
{
#ifdef TIOCLINUX
	unsigned char sub = UEI_TIOCL_GETSHIFTSTATE;

	if (fd < 0)
		return 0;
	return (ioctl(fd, TIOCLINUX, &sub) == 0) ? 1 : 0;
#else
	(void)fd;
	return 0;
#endif
}

static int evdev_bit_is_set(const unsigned char *bits, int bit)
{
	return (bits[bit / 8] & (1U << (bit % 8))) != 0;
}

static void ctrl_detector_cleanup(void)
{
	if (s_ctrl_det.vt_fd >= 0) {
		close(s_ctrl_det.vt_fd);
		s_ctrl_det.vt_fd = -1;
	}
	for (int i = 0; i < s_ctrl_det.evdev_cnt; ++i) {
		if (s_ctrl_det.evdev_fds[i] >= 0) {
			close(s_ctrl_det.evdev_fds[i]);
			s_ctrl_det.evdev_fds[i] = -1;
		}
	}
	s_ctrl_det.evdev_cnt = 0;

	if (s_ctrl_det.x11_dpy != NULL && s_ctrl_det.x11_close_display != NULL) {
		s_ctrl_det.x11_close_display(s_ctrl_det.x11_dpy);
		s_ctrl_det.x11_dpy = NULL;
	}
	if (s_ctrl_det.x11_dl != NULL) {
		dlclose(s_ctrl_det.x11_dl);
		s_ctrl_det.x11_dl = NULL;
	}
	s_ctrl_det.x11_close_display = NULL;
	s_ctrl_det.x11_query_pointer = NULL;
	s_ctrl_det.x11_root = 0UL;
	s_ctrl_det.vt_use_stdin = 0;
	s_ctrl_det.initialized = 0;
}

static void ctrl_detector_init(void)
{
	ctrl_detector_cleanup();
	s_ctrl_det.initialized = 1;

	/* 1A. Direkt Linux-konsol på STDIN_FILENO (/dev/tty1..63) */
	if (vt_fd_supports_shiftstate(STDIN_FILENO)) {
		s_ctrl_det.vt_use_stdin = 1;
		return;
	}

	/* 1B. Kontrollerande terminal (/dev/tty) om den är en Linux-VT */
	{
		int tfd = open("/dev/tty", O_RDONLY | O_NOCTTY | O_CLOEXEC);
		if (tfd >= 0) {
			if (vt_fd_supports_shiftstate(tfd)) {
				s_ctrl_det.vt_fd = tfd;
				return;
			}
			close(tfd);
		}
	}

	int is_ssh = (getenv("SSH_TTY") != NULL || getenv("SSH_CONNECTION") != NULL);

	/* 2. Lokal X11-display (endast lokal AF_UNIX-socket: ":N" eller "unix:N", aldrig fjärr-TCP) */
	const char *disp = getenv("DISPLAY");
	if (disp != NULL && (disp[0] == ':' || strncmp(disp, "unix:", 5) == 0)) {
		void *dl = dlopen("libX11.so.6", RTLD_LAZY);
		if (dl == NULL)
			dl = dlopen("libX11.so", RTLD_LAZY);
		if (dl != NULL) {
			fn_xopen_display_t open_dpy = NULL;
			fn_xclose_display_t close_dpy = NULL;
			fn_xdefault_root_t def_root = NULL;
			fn_xset_err_handler_t set_err = NULL;
			fn_xquery_pointer_t query_ptr = NULL;

			*(void **)(&open_dpy)  = dlsym(dl, "XOpenDisplay");
			*(void **)(&close_dpy) = dlsym(dl, "XCloseDisplay");
			*(void **)(&def_root)  = dlsym(dl, "XDefaultRootWindow");
			*(void **)(&set_err)   = dlsym(dl, "XSetErrorHandler");
			*(void **)(&query_ptr) = dlsym(dl, "XQueryPointer");

			if (open_dpy && close_dpy && def_root && query_ptr) {
				if (set_err)
					set_err(noop_x11_error_handler);
				void *dpy = open_dpy(NULL);
				if (dpy != NULL) {
					s_ctrl_det.x11_dl = dl;
					s_ctrl_det.x11_dpy = dpy;
					s_ctrl_det.x11_root = def_root(dpy);
					s_ctrl_det.x11_close_display = close_dpy;
					s_ctrl_det.x11_query_pointer = query_ptr;
				} else {
					dlclose(dl);
				}
			} else {
				dlclose(dl);
			}
		}
	}

	/* 1C. Konsolmultiplexer utan X11/Wayland (t.ex. tmux eller GNU screen i Linux-konsol) */
	if (!is_ssh && s_ctrl_det.x11_dpy == NULL && getenv("WAYLAND_DISPLAY") == NULL) {
		int afd = open("/sys/class/tty/tty0/active", O_RDONLY | O_CLOEXEC);
		if (afd >= 0) {
			char act[32];
			ssize_t r = read(afd, act, sizeof(act) - 1);
			close(afd);
			if (r > 0) {
				act[r] = '\0';
				size_t len = strlen(act);
				while (len > 0 && (act[len - 1] == '\n' || act[len - 1] == '\r' ||
						   act[len - 1] == ' ')) {
					act[--len] = '\0';
				}
				int valid_vt = (strncmp(act, "tty", 3) == 0 &&
						isdigit((unsigned char)act[3]));
				for (size_t k = 3; valid_vt && k < len; ++k) {
					if (!isdigit((unsigned char)act[k]))
						valid_vt = 0;
				}
				if (valid_vt) {
					char vt_path[48];
					snprintf(vt_path, sizeof(vt_path), "/dev/%s", act);
					int vfd = open(vt_path, O_RDONLY | O_NOCTTY | O_CLOEXEC);
					if (vfd >= 0) {
						if (vt_fd_supports_shiftstate(vfd)) {
							s_ctrl_det.vt_fd = vfd;
						} else {
							close(vfd);
						}
					}
				}
			}
		}
	}

	/* 3. Linux evdev-reserv (kmscon, fbterm, Wayland eller lokal konsol med läsrättighet i input-gruppen) */
#ifdef UEI_EVIOCGKEY
	if (!is_ssh && !s_ctrl_det.vt_use_stdin && s_ctrl_det.vt_fd < 0) {
		for (int i = 0; i < 32 && s_ctrl_det.evdev_cnt < UEI_MAX_EVDEV_FDS; ++i) {
			char ev_path[48];
			unsigned char caps[UEI_KEY_BITMAP_BYTES];

			snprintf(ev_path, sizeof(ev_path), "/dev/input/event%d", i);
			int efd = open(ev_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
			if (efd < 0)
				continue;

			memset(caps, 0, sizeof(caps));
			if (ioctl(efd, UEI_EVIOCGBIT(UEI_EV_KEY, sizeof(caps)), caps) >= 0 &&
			    evdev_bit_is_set(caps, UEI_KEY_LEFTCTRL) &&
			    evdev_bit_is_set(caps, UEI_KEY_A)) {
#ifdef UEI_EVIOCSMASK
				/* Stäng av per-FD händelsekö så kärnan aldrig buffrar knapptryck här */
				struct uei_input_mask m;
				memset(&m, 0, sizeof(m));
				m.type = UEI_EV_SYN;
				(void)ioctl(efd, UEI_EVIOCSMASK, &m);
				m.type = UEI_EV_KEY;
				(void)ioctl(efd, UEI_EVIOCSMASK, &m);
				m.type = UEI_EV_MSC;
				(void)ioctl(efd, UEI_EVIOCSMASK, &m);
#endif
				s_ctrl_det.evdev_fds[s_ctrl_det.evdev_cnt++] = efd;
			} else {
				close(efd);
			}
		}
	}
#endif
}

int tui_has_live_ctrl_detector(void)
{
	if (!s_ctrl_det.initialized)
		return 0;
	return (s_ctrl_det.vt_use_stdin || s_ctrl_det.vt_fd >= 0 ||
		s_ctrl_det.x11_dpy != NULL || s_ctrl_det.evdev_cnt > 0) ? 1 : 0;
}

int tui_is_ctrl_pressed(void)
{
	if (!s_ctrl_det.initialized)
		return 0;

#ifdef TIOCLINUX
	if (s_ctrl_det.vt_use_stdin || s_ctrl_det.vt_fd >= 0) {
		unsigned char sub = UEI_TIOCL_GETSHIFTSTATE;
		int fd = s_ctrl_det.vt_use_stdin ? STDIN_FILENO : s_ctrl_det.vt_fd;
		if (ioctl(fd, TIOCLINUX, &sub) == 0) {
			if ((sub & UEI_KG_CTRL_MASK) != 0)
				return 1;
		}
	}
#endif

	if (s_ctrl_det.x11_dpy != NULL && s_ctrl_det.x11_query_pointer != NULL) {
		unsigned long root_ret = 0, child_ret = 0;
		int rx = 0, ry = 0, wx = 0, wy = 0;
		unsigned int mask = 0;
		if (s_ctrl_det.x11_query_pointer(s_ctrl_det.x11_dpy, s_ctrl_det.x11_root,
						 &root_ret, &child_ret,
						 &rx, &ry, &wx, &wy, &mask)) {
			if ((mask & UEI_X11_CONTROL_MASK) != 0)
				return 1;
		}
	}

#ifdef UEI_EVIOCGKEY
	for (int i = 0; i < s_ctrl_det.evdev_cnt; ++i) {
		unsigned char keys[UEI_KEY_BITMAP_BYTES];
		memset(keys, 0, sizeof(keys));
		if (s_ctrl_det.evdev_fds[i] >= 0 &&
		    ioctl(s_ctrl_det.evdev_fds[i], UEI_EVIOCGKEY(sizeof(keys)), keys) >= 0) {
			if (evdev_bit_is_set(keys, UEI_KEY_LEFTCTRL) ||
			    evdev_bit_is_set(keys, UEI_KEY_RIGHTCTRL)) {
				return 1;
			}
		}
	}
#endif

	return 0;
}

/* Färgscheman och apply_color_theme ligger i tui_theme.c. */

/* Ringläge: fryst mängd av SQLite-id som build_filtered_indices hoppar över. */
static int64_t *s_ring_hidden_ids;
static int s_ring_hidden_n;
static int s_ring_mode;

static int ring_id_cmp(const void *a, const void *b)
{
	int64_t ia = *(const int64_t *)a;
	int64_t ib = *(const int64_t *)b;
	return (ia > ib) - (ia < ib);
}

static int ring_id_is_hidden(int64_t id)
{
	if (s_ring_hidden_n <= 0 || s_ring_hidden_ids == NULL || id <= 0)
		return 0;
	return bsearch(&id, s_ring_hidden_ids, (size_t)s_ring_hidden_n,
		       sizeof(int64_t), ring_id_cmp) != NULL;
}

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

void tui_set_ring_mode(int on)
{
	s_ring_mode = on ? 1 : 0;
}


/**
 * @brief Initierar curses-läget, konfigurerar tangentbord och definierar specialtangenter.
 */
void tui_init(void)
{
	initscr();
	set_escdelay(25);
	cbreak();
	noecho();
	keypad(stdscr, TRUE);

	/* Inaktivera XON/XOFF mjukvaruflödesstyrning (Ctrl+S och Ctrl+Q)
	 * så att Ctrl+S når applikationen och inte fryser terminalen */
	struct termios tty_attrs;
	if (tcgetattr(STDIN_FILENO, &tty_attrs) == 0) {
		tty_attrs.c_iflag &= ~(IXON | IXOFF);
		tcsetattr(STDIN_FILENO, TCSANOW, &tty_attrs);
	}
	define_key("\033[1;5H", KEY_CTRL_HOME);
	define_key("\033[1;5F", KEY_CTRL_END);
	define_key("\033[1;6H", KEY_CTRL_HOME);
	define_key("\033[1;6F", KEY_CTRL_END);
	define_key("\033[7^",   KEY_CTRL_HOME);
	define_key("\033[8^",   KEY_CTRL_END);
	define_key("\033[7;5~", KEY_CTRL_HOME);
	define_key("\033[8;5~", KEY_CTRL_END);
	define_key("\033[1;5A", KEY_CTRL_UP);
	define_key("\033[1;5B", KEY_CTRL_DOWN);
	define_key("\033[1;5C", KEY_CTRL_RIGHT);
	define_key("\033[1;5D", KEY_CTRL_LEFT);
	define_key("\033[5A",   KEY_CTRL_UP);
	define_key("\033[5B",   KEY_CTRL_DOWN);
	define_key("\033[5C",   KEY_CTRL_RIGHT);
	define_key("\033[5D",   KEY_CTRL_LEFT);
	define_key("\033Oa",    KEY_CTRL_UP);
	define_key("\033Ob",    KEY_CTRL_DOWN);
	define_key("\033Oc",    KEY_CTRL_RIGHT);
	define_key("\033Od",    KEY_CTRL_LEFT);
	define_key("\033[H",    KEY_HOME);
	define_key("\033[F",    KEY_END);
	define_key("\033OH",    KEY_HOME);
	define_key("\033OF",    KEY_END);
	define_key("\033[1~",   KEY_HOME);
	define_key("\033[4~",   KEY_END);
	define_key("\033[5~",   KEY_PPAGE);
	define_key("\033[6~",   KEY_NPAGE);
	curs_set(1);
	timeout(250);

	/* Sätt terminalens fönstertitel om terminalemulatorn stöder OSC */
	printf("\033]0;%s (%s)\007", APP_TITLE_STRING, APP_BUILD_DATE);
	fflush(stdout);

	ctrl_detector_init();
}

typedef struct {
	int y;
	int x1;
	int x2;
	int key_code;
} FKeyHit;

static MainScreenHitboxes g_main_hb;
static FKeyHit g_fkey_hits[UI_MAX_FKEY_HITS];
static int g_fkey_hit_count = 0;

/**
 * @brief Nollställer huvudskärmens klickbara hitbox-tabell inför ny utritning.
 */
static void reset_main_hitboxes(void)
{
	memset(&g_main_hb, 0, sizeof(g_main_hb));
	g_main_hb.cat_indicator.y = -1;
	g_main_hb.clock_badge.y = -1;
	g_main_hb.cluster_title.y = -1;
	for (int i = 0; i < QSO_FIELD_COUNT; ++i) {
		g_main_hb.fields[i].y = -1;
	}
	for (int i = 0; i < UI_MAX_HIT_ROWS; ++i) {
		g_main_hb.cluster_row_spot[i] = -1;
		g_main_hb.log_row_pos[i] = -1;
	}
	g_main_hb.peer_inset.y1 = -1;
}

/**
 * @brief Slår på eller av ncurses-musstöd (med mouseinterval(0) för omedelbara klick).
 */
static int g_quit_requested = 0;
static int g_settings_requested = 0;

void tui_request_quit(void)
{
	g_quit_requested = 1;
}

int tui_quit_requested(void)
{
	return g_quit_requested;
}

void tui_request_settings(void)
{
	g_settings_requested = 1;
}

int tui_consume_settings_request(void)
{
	int v = g_settings_requested;
	g_settings_requested = 0;
	return v;
}

void tui_set_mouse_enabled(int enabled)
{
	if (enabled) {
		/* Inkludera även *_RELEASED samt BUTTON2/4/5 så att ncurses aldrig filtrerar bort
		 * mus-händelser internt i wget_wch() (vilket annars kan få timeout() att blockera). */
		mmask_t mask = BUTTON1_PRESSED | BUTTON1_RELEASED |
			       BUTTON2_PRESSED | BUTTON2_RELEASED |
			       BUTTON3_PRESSED | BUTTON3_RELEASED |
			       BUTTON4_PRESSED | BUTTON4_RELEASED;
#ifdef BUTTON5_PRESSED
		mask |= BUTTON5_PRESSED;
#endif
#ifdef BUTTON5_RELEASED
		mask |= BUTTON5_RELEASED;
#endif
#ifdef BUTTON_CTRL
		mask |= BUTTON_CTRL;
#endif
#ifdef BUTTON_SHIFT
		mask |= BUTTON_SHIFT;
#endif
#ifdef BUTTON_ALT
		mask |= BUTTON_ALT;
#endif
		mousemask(mask, NULL);
		mouseinterval(0);
	} else {
		mousemask(0, NULL);
	}
}

int tui_poll_get_wch(int timeout_ms, wint_t *wch_out)
{
	wint_t local_wch = 0;
	wint_t *dst = wch_out ? wch_out : &local_wch;
	*dst = 0;

	nodelay(stdscr, TRUE);
	int res = get_wch(dst);
	if (res == ERR) {
		struct pollfd pfd;
		pfd.fd = STDIN_FILENO;
		pfd.events = POLLIN;
		pfd.revents = 0;
		int pr = poll(&pfd, 1, timeout_ms);
		if (pr > 0) {
			timeout(25);
			res = get_wch(dst);
		} else if (pr < 0 && errno == EINTR) {
			/* T.ex. SIGWINCH (KEY_RESIZE) */
			res = get_wch(dst);
		}
	}
	nodelay(stdscr, FALSE);
	return res;
}

/**
 * @brief Returnerar monoton tidsstämpel i millisekunder (används bl.a. för dubbelklick).
 */
int64_t tui_now_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
	}
	return (int64_t)time(NULL) * 1000LL;
}

/**
 * @brief Nollställer tillståndet för mjukvarubaserad dubbelklicksdetektering.
 */
void tui_reset_double_click(UiDoubleClickState *state)
{
	if (!state) return;
	state->last_id = -1;
	state->last_ms = 0;
}

/**
 * @brief Registrerar ett musklick på item_id och returnerar 1 om det är ett dubbelklick.
 */
int tui_check_double_click(UiDoubleClickState *state, int item_id, int64_t now_ms)
{
	if (!state || item_id < 0) return 0;
	if (state->last_id == item_id &&
	    state->last_ms > 0 &&
	    now_ms >= state->last_ms &&
	    (now_ms - state->last_ms) <= UI_DOUBLE_CLICK_MS) {
		state->last_id = -1;
		state->last_ms = 0;
		return 1;
	}
	state->last_id = item_id;
	state->last_ms = now_ms;
	return 0;
}

/**
 * @brief Returnerar skrivskyddad pekare till huvudskärmens aktuella hitbox-tabell.
 */
MainScreenHitboxes *tui_main_hitboxes(void)
{
	return &g_main_hb;
}

const MainScreenHitboxes *tui_get_main_hitboxes(void)
{
	return tui_main_hitboxes();
}

/**
 * @brief Registrerar färdigplacerade bottenlistknappar som klickbara mus-hitboxes.
 */
void tui_register_keybar_hits(int base_y, const UiKeyBarPlaced *placed, int placed_count)
{
	g_fkey_hit_count = 0;
	if (!placed || placed_count <= 0) return;

	for (int i = 0; i < placed_count && g_fkey_hit_count < UI_MAX_FKEY_HITS; ++i) {
		if (placed[i].key_code == ERR) continue;
		g_fkey_hits[g_fkey_hit_count].y = base_y + placed[i].row;
		g_fkey_hits[g_fkey_hit_count].x1 = placed[i].x1;
		g_fkey_hits[g_fkey_hit_count].x2 = placed[i].x2;
		g_fkey_hits[g_fkey_hit_count].key_code = placed[i].key_code;
		g_fkey_hit_count++;
	}
}

/**
 * @brief Kontrollerar om musklick på (y, x) träffar en knapp i bottenradernas F-tangentlist.
 * @return Motsvarande tangentkod (t.ex. KEY_F(12)) eller ERR vid miss.
 */
int tui_hit_test_fkey_bar(int y, int x)
{
	if (y < 0 || x < 0) return ERR;
	for (int i = 0; i < g_fkey_hit_count; ++i) {
		if (y == g_fkey_hits[i].y &&
		    x >= g_fkey_hits[i].x1 && x <= g_fkey_hits[i].x2) {
			return g_fkey_hits[i].key_code;
		}
	}
	return ERR;
}

/**
 * @brief Hjälpfunktion som testar om koordinaten (y, x) ligger inom ett 1-radsintervall.
 */
static int in_rect1d(const UiRect1D *r, int y, int x)
{
	return (r && r->y >= 0 && y == r->y && x >= r->x1 && x <= r->x2);
}

/**
 * @brief Hjälpfunktion som testar om koordinaten (y, x) ligger inom en 2D-rektangel.
 */
static int in_box(const UiBoxRect *b, int y, int x)
{
	return (b && y >= b->y1 && y <= b->y2 && x >= b->x1 && x <= b->x2);
}

/**
 * @brief Avgör vilket gränssnittselement på huvudskärmen som träffats av ett musklick på (y, x).
 */
UiHitResult tui_hit_test_main(const MainScreenHitboxes *hb, int y, int x)
{
	UiHitResult res = { HIT_NONE, -1 };

	int fkey = tui_hit_test_fkey_bar(y, x);
	if (fkey != ERR) {
		res.kind = HIT_FKEY;
		res.index = fkey;
		return res;
	}

	if (!hb || !hb->valid) return res;

	if (in_rect1d(&hb->cat_indicator, y, x)) {
		res.kind = HIT_CAT_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->lan_indicator, y, x)) {
		res.kind = HIT_LAN_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->op_indicator, y, x)) {
		res.kind = HIT_OP_INDICATOR;
		return res;
	}
	if (in_rect1d(&hb->clock_badge, y, x)) {
		res.kind = HIT_CLOCK_BADGE;
		return res;
	}

	for (int i = 0; i < QSO_FIELD_COUNT; ++i) {
		if (in_rect1d(&hb->fields[i], y, x)) {
			res.kind = HIT_INPUT_FIELD;
			res.index = i;
			return res;
		}
	}

	if (hb->cluster_visible) {
		if (in_rect1d(&hb->cluster_title, y, x)) {
			res.kind = HIT_CLUSTER_TITLE;
			return res;
		}
		if (in_box(&hb->cluster_box, y, x)) {
			if (y >= 0 && y < UI_MAX_HIT_ROWS && hb->cluster_row_spot[y] >= 0) {
				res.kind = HIT_CLUSTER_SPOT;
				res.index = hb->cluster_row_spot[y];
				return res;
			}
			res.kind = HIT_CLUSTER_BOX;
			return res;
		}
	}

	if (in_box(&hb->input_box, y, x)) {
		res.kind = HIT_INPUT_BOX;
		return res;
	}

	if (hb->peer_inset.y2 > hb->peer_inset.y1 && in_box(&hb->peer_inset, y, x)) {
		return res;
	}

	if (in_box(&hb->log_box, y, x)) {
		if (y >= 0 && y < UI_MAX_HIT_ROWS && hb->log_row_pos[y] >= 0) {
			res.kind = HIT_LOG_ROW;
			res.index = hb->log_row_pos[y];
			return res;
		}
		res.kind = HIT_LOG_BOX;
		return res;
	}

	return res;
}

/**
 * @brief Avslutar ncurses och återställer terminalen till normalt läge.
 */
void tui_cleanup(void)
{
	ctrl_detector_cleanup();
	free(s_ring_hidden_ids);
	s_ring_hidden_ids = NULL;
	s_ring_hidden_n = 0;
	s_ring_mode = 0;
	mousemask(0, NULL);
	endwin();
}

/* Aktivt färgschema och färgpar ligger i tui_theme.c. */


/**
 * @brief Ritar en inramad ruta (box) med titel och fokusmarkering.
 * @param y Översta raden.
 * @param x Vänstra kolumnen.
 * @param h Höjd i rader.
 * @param w Bredd i kolumner.
 * @param title Titeltext i rutans överkant.
 * @param has_focus 1 om sektionen har tangentbordsfokus.
 */
void draw_box_with_title(int y, int x, int h, int w, const char *title, int has_focus)
{
	if (h < 2 || w < 4) return;
	int color = has_focus ? CP_BORDER_ACTIVE : CP_BORDER;
	int attr  = has_focus ? A_BOLD : 0;
	attron(COLOR_PAIR(color) | attr);
	mvaddch(y, x, ACS_ULCORNER);
	mvhline(y, x + 1, ACS_HLINE, w - 2);
	mvaddch(y, x + w - 1, ACS_URCORNER);

	for (int r = y + 1; r < y + h - 1; ++r) {
		mvaddch(r, x, ACS_VLINE);
		mvaddch(r, x + w - 1, ACS_VLINE);
	}

	mvaddch(y + h - 1, x, ACS_LLCORNER);
	mvhline(y + h - 1, x + 1, ACS_HLINE, w - 2);
	mvaddch(y + h - 1, x + w - 1, ACS_LRCORNER);
	attroff(COLOR_PAIR(color) | attr);

	if (title != NULL && title[0] != '\0') {
		int tlen = utf8_display_width(title);
		if (tlen + 4 <= w) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(y, x + 2, " %s ", title);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}
	}
}

/**
 * @brief Ritar en centrerad förlopps-/statusruta mitt på skärmen under längre operationer.
 */
void draw_progress_modal(const char *title, const char *message)
{
	if (stdscr == NULL || isendwin()) return;
	int box_w = 46;
	int box_h = 5;
	int box_y = (LINES - box_h) / 2;
	int box_x = (COLS - box_w) / 2;
	if (box_y < 0) box_y = 0;
	if (box_x < 0) box_x = 0;

	attron(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	for (int r = 0; r < box_h; ++r) {
		mvhline(box_y + r, box_x, ' ', box_w);
	}
	attroff(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	draw_box_with_title(box_y, box_x, box_h, box_w, title, 1);
	if (message != NULL && message[0] != '\0') {
		char clipped[256];
		utf8_pad_or_clip(clipped, sizeof(clipped), message, box_w - 4, 0);
		size_t clen = strlen(clipped);
		while (clen > 0 && clipped[clen - 1] == ' ') clipped[--clen] = '\0';
		int slen = utf8_display_width(clipped);
		int msg_x = box_x + (box_w - slen) / 2;
		if (msg_x < box_x + 2) msg_x = box_x + 2;
		attron(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
		mvprintw(box_y + 2, msg_x, "%s", clipped);
		attroff(COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD);
	}
	refresh();
}

/**
 * @brief Visar en modal bekräftelsedialog inför radering av QSO (lokalt och/eller på QRZ.COM).
 * @param allow_local_only 1 för att erbjuda valet [L] Endast lokalt utöver [J] och [N/Esc].
 * @return Användarens val (CONFIRM_CANCEL, CONFIRM_YES_ALL eller CONFIRM_LOCAL_ONLY).
 */
ConfirmChoice run_delete_confirm_modal(const char *title,
				       const char *line1,
				       const char *line2,
				       int allow_local_only)
{
	if (stdscr == NULL || isendwin()) return CONFIRM_CANCEL;

	const char *prompt = allow_local_only
		? "[J] Radera (+QRZ)   [L] Endast lokalt   [N/Esc] Avbryt"
		: "[J] Ja, radera      [N/Esc] Avbryt";

	int need_w = utf8_display_width(prompt) + 6;
	if (line1) {
		int w1 = utf8_display_width(line1) + 6;
		if (w1 > need_w) need_w = w1;
	}
	if (line2) {
		int w2 = utf8_display_width(line2) + 6;
		if (w2 > need_w) need_w = w2;
	}
	if (need_w < 50) need_w = 50;
	if (need_w > 70) need_w = 70;
	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (need_w <= COLS - 2) ? need_w : (COLS - 2);
		if (box_w < 30) box_w = 30;
		if (box_w > COLS) box_w = COLS;
		int box_h = (line2 && line2[0] != '\0') ? 8 : 7;
		int by = (LINES - box_h) / 2;
		int bx = (COLS - box_w) / 2;
		if (by < 0) by = 0;
		if (bx < 0) bx = 0;

		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h; ++r) {
			mvhline(by + r, bx, ' ', box_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		draw_box_with_title(by, bx, box_h, box_w,
				    (title && title[0]) ? title : "Bekräfta radering", 1);

		if (line1 && line1[0] != '\0') {
			char c1[128];
			utf8_pad_or_clip(c1, sizeof(c1), line1, box_w - 4, 0);
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(by + 2, bx + 2, "%s", c1);
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);
		}

		if (line2 && line2[0] != '\0') {
			char c2[128];
			utf8_pad_or_clip(c2, sizeof(c2), line2, box_w - 4, 0);
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			mvprintw(by + 3, bx + 2, "%s", c2);
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}

		int p_row = by + box_h - 3;
		char cp[128];
		utf8_pad_or_clip(cp, sizeof(cp), prompt, box_w - 4, 0);
		size_t clen = strlen(cp);
		while (clen > 0 && cp[clen - 1] == ' ') cp[--clen] = '\0';
		int pw = utf8_display_width(cp);
		int px = bx + (box_w - pw) / 2;
		if (px < bx + 2) px = bx + 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(p_row, bx + 1, ' ', box_w - 2);
		mvprintw(p_row, px, "%s", cp);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		if (res == ERR) continue;
		if (res == KEY_CODE_YES) {
			if (wch == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
			}
			continue;
		}
		if (wch == 'j' || wch == 'J') {
			return CONFIRM_YES;
		}
		if (allow_local_only && (wch == 'l' || wch == 'L')) {
			return CONFIRM_LOCAL_ONLY;
		}
		if (wch == 'n' || wch == 'N' || wch == 27) {
			return CONFIRM_CANCEL;
		}
	}
}

/**
 * @brief Visar en modal varningsdialog när station.conf har ändrats utanför programmet.
 * @param is_missing 1 om CHECKSUM-rad saknas, 0 om checksumman inte stämmer.
 * @param can_rollback 1 om tidigare backup (.1) finns för rollback.
 * @param note_line Valfri extra statusrad (t.ex. vid upprepad rollback), eller NULL.
 * @return Användarens val (CONFIG_CHOICE_YES, CONFIG_CHOICE_NO eller CONFIG_CHOICE_ROLLBACK).
 */
ConfigCheckChoice run_config_checksum_modal(int is_missing, int can_rollback,
					    const char *note_line)
{
	if (stdscr == NULL || isendwin()) return CONFIG_CHOICE_NO;

	const char *line1 = is_missing
		? "station.conf saknar giltig checksumma (ev. ändrad externt)."
		: "station.conf har ändrats utanför programmet (fel checksumma).";
	const char *line2 = "Vill du använda den här konfigurationsfilen ändå?";
	const char *prompt = can_rollback
		? "[J] Ja, använd   [N] Nej, avsluta   [R] Rollback"
		: "[J] Ja, använd   [N] Nej, avsluta";

	int has_note = (note_line != NULL && note_line[0] != '\0');
	int need_w = utf8_display_width(prompt) + 6;
	int w1 = utf8_display_width(line1) + 6;
	int w2 = utf8_display_width(line2) + 6;
	if (w1 > need_w) need_w = w1;
	if (w2 > need_w) need_w = w2;
	if (has_note) {
		int wn = utf8_display_width(note_line) + 6;
		if (wn > need_w) need_w = wn;
	}
	if (need_w < 54) need_w = 54;
	if (need_w > 76) need_w = 76;

	curs_set(0);
	timeout(-1);
	while (1) {
		int box_w = (need_w <= COLS - 2) ? need_w : (COLS - 2);
		if (box_w < 34) box_w = 34;
		if (box_w > COLS) box_w = COLS;
		int box_h = has_note ? 9 : 8;
		int by = (LINES - box_h) / 2;
		int bx = (COLS - box_w) / 2;
		if (by < 0) by = 0;
		if (bx < 0) bx = 0;

		erase();
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = 0; r < box_h; ++r) {
			mvhline(by + r, bx, ' ', box_w);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		draw_box_with_title(by, bx, box_h, box_w,
				    "Varning: Konfigurationsfilen har ändrats", 1);

		char c1[256];
		utf8_pad_or_clip(c1, sizeof(c1), line1, box_w - 4, 0);
		attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		mvprintw(by + 2, bx + 2, "%s", c1);
		attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);

		char c2[256];
		utf8_pad_or_clip(c2, sizeof(c2), line2, box_w - 4, 0);
		attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
		mvprintw(by + 3, bx + 2, "%s", c2);
		attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

		if (has_note) {
			char cn[256];
			utf8_pad_or_clip(cn, sizeof(cn), note_line, box_w - 4, 0);
			attron(COLOR_PAIR(CP_LABEL) | A_BOLD);
			mvprintw(by + 4, bx + 2, "%s", cn);
			attroff(COLOR_PAIR(CP_LABEL) | A_BOLD);
		}

		int p_row = by + box_h - 3;
		char cp[256];
		utf8_pad_or_clip(cp, sizeof(cp), prompt, box_w - 4, 0);
		size_t clen = strlen(cp);
		while (clen > 0 && cp[clen - 1] == ' ') cp[--clen] = '\0';
		int pw = utf8_display_width(cp);
		int px = bx + (box_w - pw) / 2;
		if (px < bx + 2) px = bx + 2;
		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(p_row, bx + 1, ' ', box_w - 2);
		mvprintw(p_row, px, "%s", cp);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		refresh();

		wint_t wch = 0;
		int res = tui_poll_get_wch(-1, &wch);
		if (res == ERR) continue;
		if (res == KEY_CODE_YES) {
			if (wch == KEY_MOUSE) {
				MEVENT mev;
				(void)getmouse(&mev);
			}
			continue;
		}
		if (wch == 'j' || wch == 'J' || wch == 'y' || wch == 'Y') {
			return CONFIG_CHOICE_YES;
		}
		if (can_rollback && (wch == 'r' || wch == 'R')) {
			return CONFIG_CHOICE_ROLLBACK;
		}
		if (wch == 'n' || wch == 'N' || wch == 27 || wch == 'q' || wch == 'Q') {
			return CONFIG_CHOICE_NO;
		}
	}
}

/**
 * @brief Ritar översta statuslisten med programnamn, egen anropssignal, QTH och UTC-klocka.
 * @param st Min stations inställningar.
 */
void draw_top_bar_ex(const StationSettings *st, int display_mode, int ring_mode)
{
	attron(COLOR_PAIR(CP_TOPBAR));
	mvhline(0, 0, ' ', COLS);
	attroff(COLOR_PAIR(CP_TOPBAR));

	attron(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);
	mvprintw(0, 1, "%s", APP_NAME);
	attroff(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);

	int ver_col = 1 + utf8_display_width(APP_NAME) + 1;
	attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
	mvprintw(0, ver_col, "v%s", APP_VERSION);
	attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

	int after_ver_col = ver_col + 1 + utf8_display_width(APP_VERSION);

	/* Radio/CAT-indikator i statusraden (döljs i Display Mode) */
	g_main_hb.cat_indicator.y = -1;
	if (!display_mode) {
		int cat_col = after_ver_col + 2;
		RigSnapshot top_snap;
		memset(&top_snap, 0, sizeof(top_snap));
		if (st != NULL && st->rig.enabled) {
			rig_cat_get_snapshot(&top_snap);
		}
		int cat_conn = (st != NULL && st->rig.enabled && top_snap.state == RIG_CONN_CONNECTED);
		int cat_locked = (st != NULL && st->rig.enabled && top_snap.state == RIG_CONN_LOCKED);
		int cat_w = cat_locked ? 6 : 5;
		if (cat_col + cat_w + 1 < COLS) {
			attron(COLOR_PAIR(cat_conn ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
			       (cat_conn ? A_BOLD : A_DIM));
			mvprintw(0, cat_col, "●");
			attroff(COLOR_PAIR(cat_conn ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
				(cat_conn ? A_BOLD : A_DIM));
			attron(COLOR_PAIR(CP_TOPBAR));
			mvprintw(0, cat_col + 1, " CAT");
			attroff(COLOR_PAIR(CP_TOPBAR));
			if (cat_locked) {
				attron(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);
				mvprintw(0, cat_col + 5, "!");
				attroff(COLOR_PAIR(CP_TOPBAR_ACCENT) | A_BOLD);
			}
			g_main_hb.cat_indicator.y = 0;
			g_main_hb.cat_indicator.x1 = cat_col;
			g_main_hb.cat_indicator.x2 = cat_col + cat_w - 1;
			after_ver_col = cat_col + cat_w;
		}
	} else {
		int dsp_col = after_ver_col + 2;
		if (dsp_col + 10 < COLS) {
			attron(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			mvprintw(0, dsp_col, "[DISPLAY]");
			attroff(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			after_ver_col = dsp_col + 9;
		}
	}

	/* Multi-op LAN-synk indikator i topplisten (klickbar) */
	g_main_hb.lan_indicator.y = -1;
	if (st != NULL && (st->net_sync.enabled || net_sync_is_running())) {
		NetSyncStatus nst;
		net_sync_get_status(&nst);
		char lan_txt[32];
		int has_warn = (nst.last_warning[0] != '\0');
		snprintf(lan_txt, sizeof(lan_txt), " LAN (%d)%s%s",
			 nst.peer_count,
			 nst.is_coordinator ? "*" : "",
			 has_warn ? "!" : "");
		int lan_col = after_ver_col + 2;
		int lan_w = 1 + utf8_display_width(lan_txt);
		if (lan_col + lan_w + 4 < COLS) {
			int lan_ok = (nst.running && nst.peer_count > 0);
			attron(COLOR_PAIR(lan_ok ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
			       (lan_ok ? A_BOLD : A_DIM));
			mvprintw(0, lan_col, "●");
			attroff(COLOR_PAIR(lan_ok ? CP_TOPBAR_CAT_ON : CP_TOPBAR_CAT_OFF) |
				(lan_ok ? A_BOLD : A_DIM));
			attron(COLOR_PAIR(CP_TOPBAR));
			mvprintw(0, lan_col + 1, "%s", lan_txt);
			attroff(COLOR_PAIR(CP_TOPBAR));
			g_main_hb.lan_indicator.y  = 0;
			g_main_hb.lan_indicator.x1 = lan_col;
			g_main_hb.lan_indicator.x2 = lan_col + lan_w - 1;
			after_ver_col = lan_col + lan_w;
		}
	}

	if (ring_mode) {
		int ring_col = after_ver_col + 2;
		if (ring_col + 6 < COLS) {
			attron(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			mvprintw(0, ring_col, "[RING]");
			attroff(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
			after_ver_col = ring_col + 6;
		}
	}

	char station_info[160];
	char call_part[80] = "";
	char clean_call[32] = "";
	if (st != NULL && st->call[0] != '\0') {
		copy_str(clean_call, sizeof(clean_call), st->call);
	}
	const char *my_call = clean_call[0] ? clean_call : "SM5UEI";
	const char *my_op   = (st != NULL) ? st->operator_call : "";
	if (my_op[0] != '\0' && strcasecmp(my_op, my_call) != 0) {
		snprintf(call_part, sizeof(call_part), "%s (OP: %s)", my_call, my_op);
	} else {
		copy_str(call_part, sizeof(call_part), my_call);
	}
	const char *my_qth  = (st != NULL && st->qth[0] != '\0') ? st->qth : "";
	const char *my_grid = (st != NULL && st->gridsquare[0] != '\0') ? st->gridsquare : "";

	if (my_qth[0] != '\0' && my_grid[0] != '\0') {
		snprintf(station_info, sizeof(station_info), "%s %s %s", call_part, my_qth, my_grid);
	} else if (my_qth[0] != '\0') {
		snprintf(station_info, sizeof(station_info), "%s %s", call_part, my_qth);
	} else if (my_grid[0] != '\0') {
		snprintf(station_info, sizeof(station_info), "%s %s", call_part, my_grid);
	} else {
		snprintf(station_info, sizeof(station_info), "%s", call_part);
	}

	char time_str[64];
	get_utc_strings(NULL, 0, NULL, 0, time_str, sizeof(time_str));
	int time_col = COLS - utf8_display_width(time_str) - 2;

	int info_w = utf8_display_width(station_info);
	int info_col = (COLS - info_w) / 2;
	int min_info_col = after_ver_col + 1;

	g_main_hb.op_indicator.y = -1;
	if (info_col < min_info_col) info_col = min_info_col;
	if (time_col > min_info_col) {
		if (info_col + info_w < time_col) {
			attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
			mvprintw(0, info_col, "%s", station_info);
			attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
			if (!display_mode) {
				g_main_hb.op_indicator.y  = 0;
				g_main_hb.op_indicator.x1 = info_col;
				g_main_hb.op_indicator.x2 = info_col + utf8_display_width(call_part) - 1;
			}
		}
		attron(COLOR_PAIR(CP_TOPBAR));
		mvprintw(0, time_col, "%s", time_str);
		attroff(COLOR_PAIR(CP_TOPBAR));
	}
}

void draw_top_bar(const StationSettings *st)
{
	draw_top_bar_ex(st, 0, 0);
}

/**
 * @brief Ritar den lilla statistikrutan ovanför QSO-inmatningen (2 rader data i ram).
 * Visar QSO, Stationer, DXCC, Lokatorer, Bandland och Rate (senaste 60 min).
 * Sätter etiketten på första raden och siffran på den andra.
 * @param top_y Översta raden för rutan.
 * @param left_x Vänster startkolumn.
 * @param width Rutans bredd.
 * @param log_list Pekare till logglistan.
 */
void draw_stats_box(int top_y, int left_x, int width, const QSOList *log_list)
{
	draw_box_with_title(top_y, left_x, 4, width, "Statistik", 0);

	LogStats stats;
	compute_log_stats(log_list, &stats);

	const char *labels[] = {
		"QSO",
		(width >= 75) ? "Stationer" : "Stat.",
		"DXCC",
		(width >= 75) ? "Lokatorer" : "Lok.",
		"Bandland",
		"Rate"
	};

	int vals[] = {
		stats.total_qsos,
		stats.unique_stations,
		stats.unique_dxcc,
		stats.unique_grids,
		stats.unique_bandland,
		stats.rate_last_hour
	};

	int inner_w = width - 2;
	if (inner_w < 12) return;

	int r_lbl = top_y + 1;
	int r_val = top_y + 2;

	for (int i = 0; i < 6; ++i) {
		int cx = left_x + 1 + (inner_w * (2 * i + 1)) / 12;

		/* Etikett på rad 1 */
		int llen = utf8_display_width(labels[i]);
		int lx = cx - llen / 2;
		if (lx < left_x + 1) lx = left_x + 1;
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(r_lbl, lx, "%s", labels[i]);
		attroff(COLOR_PAIR(CP_LABEL));

		/* Siffra på rad 2 */
		char buf[32];
		snprintf(buf, sizeof(buf), "%d", vals[i]);
		int vlen = (int)strlen(buf);
		int vx = cx - vlen / 2;
		if (vx < left_x + 1) vx = left_x + 1;
		attron(COLOR_PAIR(CP_FIELD_INACTIVE) | A_BOLD);
		mvprintw(r_val, vx, "%s", buf);
		attroff(COLOR_PAIR(CP_FIELD_INACTIVE) | A_BOLD);
	}
}

/* S-meter och TX-mätare ligger i tui_meter.c. */


/**
 * @brief Beräknar tillgängligt antal synliga rader för logglistan.
 * Om fönstret har minst 30 rader och statistikrutan är aktiverad visas statistikrutan (4 rader).
 * Om fönstret har minst 25 rader visas rymdvädersrutan (4 rader).
 * Vid färre än 25 rader döljs båda rutorna så att loggraderna och inmatningen får full höjd.
 * @param st Stationsinställningar (eller NULL för standard).
 * @return Antal synliga rader i loggen.
 */
int get_avail_log_rows_ex(const StationSettings *st, int is_contest)
{
	int show_stats = (st == NULL || st->show_stats);
	int stats_reserved;
	int smeter_rows;
	int sw_reserved;
	if (is_contest) {
		stats_reserved = (LINES >= 24) ? 4 : 0;
		smeter_rows    = tui_smeter_extra_rows(st, 1);
		sw_reserved    = 0;
	} else {
		stats_reserved = (show_stats && LINES >= 30) ? 4 : 0;
		smeter_rows    = tui_smeter_extra_rows(st, 0);
		int show_sw    = (st == NULL || st->show_space_weather);
		sw_reserved    = (show_sw && LINES >= 25) ? 4 : 0;
	}
	int top_reserved = 1 + stats_reserved + 6 + smeter_rows;
	int bot_reserved = TUI_MAIN_FKEY_ROWS;
	int log_h = LINES - top_reserved - bot_reserved - sw_reserved;
	int avail = log_h - 3;
	return (avail > 0) ? avail : 1;
}

int get_avail_log_rows(const StationSettings *st)
{
	return get_avail_log_rows_ex(st, 0);
}

int get_avail_log_rows_display(const StationSettings *st, int is_contest)
{
	(void)st;
	(void)is_contest;
	int stats_reserved = (LINES >= 24) ? 4 : 0;
	int sw_reserved    = (LINES >= 25) ? 4 : 0;
	int top_reserved   = 1 + stats_reserved;
	int bot_reserved   = TUI_MAIN_FKEY_ROWS;
	int log_h          = LINES - top_reserved - bot_reserved - sw_reserved;
	int avail          = log_h - 3;
	return (avail > 0) ? avail : 1;
}

void display_highlight_clear(DisplayHighlightTracker *tr)
{
	if (!tr) return;
	memset(tr, 0, sizeof(*tr));
}

void display_highlight_prune(DisplayHighlightTracker *tr, int64_t now_ms)
{
	if (!tr || tr->count <= 0) return;
	int dst = 0;
	for (int i = 0; i < tr->count && i < DISPLAY_RECENT_MAX; ++i) {
		if (tr->entries[i].expires_ms > now_ms) {
			if (dst != i) tr->entries[dst] = tr->entries[i];
			dst++;
		}
	}
	tr->count = dst;
}

void display_highlight_add(DisplayHighlightTracker *tr, const char *sync_uuid,
			   int64_t qso_id, int64_t now_ms, int64_t duration_ms)
{
	if (!tr || duration_ms <= 0) return;
	if ((!sync_uuid || sync_uuid[0] == '\0') && qso_id <= 0) return;

	display_highlight_prune(tr, now_ms);

	int64_t exp = now_ms + duration_ms;
	for (int i = 0; i < tr->count; ++i) {
		int match_uuid = (sync_uuid && sync_uuid[0] != '\0' &&
				  tr->entries[i].uuid[0] != '\0' &&
				  strcmp(tr->entries[i].uuid, sync_uuid) == 0);
		int match_id   = (qso_id > 0 && tr->entries[i].id == qso_id);
		if (match_uuid || match_id) {
			if (sync_uuid && sync_uuid[0] != '\0') {
				copy_str(tr->entries[i].uuid, sizeof(tr->entries[i].uuid), sync_uuid);
			}
			if (qso_id > 0) tr->entries[i].id = qso_id;
			if (exp > tr->entries[i].expires_ms) tr->entries[i].expires_ms = exp;
			return;
		}
	}

	int slot = tr->count;
	if (slot >= DISPLAY_RECENT_MAX) {
		/* Byt ut äldsta posten (tidigast utgångstid) */
		slot = 0;
		for (int i = 1; i < DISPLAY_RECENT_MAX; ++i) {
			if (tr->entries[i].expires_ms < tr->entries[slot].expires_ms) {
				slot = i;
			}
		}
	} else {
		tr->count++;
	}
	memset(&tr->entries[slot], 0, sizeof(tr->entries[slot]));
	if (sync_uuid && sync_uuid[0] != '\0') {
		copy_str(tr->entries[slot].uuid, sizeof(tr->entries[slot].uuid), sync_uuid);
	}
	tr->entries[slot].id = qso_id;
	tr->entries[slot].expires_ms = exp;
}

int display_highlight_is_active(const DisplayHighlightTracker *tr,
				const QSO *qso, int64_t now_ms)
{
	if (!tr || !qso || tr->count <= 0) return 0;
	for (int i = 0; i < tr->count && i < DISPLAY_RECENT_MAX; ++i) {
		if (tr->entries[i].expires_ms <= now_ms) continue;
		if (qso->sync_uuid[0] != '\0' && tr->entries[i].uuid[0] != '\0' &&
		    strcmp(tr->entries[i].uuid, qso->sync_uuid) == 0) {
			return 1;
		}
		if (qso->id > 0 && tr->entries[i].id > 0 && tr->entries[i].id == qso->id) {
			return 1;
		}
	}
	return 0;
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
		if (ring_id_is_hidden(q->id))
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

/**
 * @brief Ritar ett högerställt etiketterat inmatningsfält med markörposition och rullning.
 */
void draw_field_aligned(int row, int colon_col, const char *label, const char *val,
			int width, int is_active, int cursor_pos,
			int *cur_y, int *cur_x)
{
	int lbl_attr = is_active ? (COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD) : COLOR_PAIR(CP_LABEL);
	attron(lbl_attr);
	int llen = utf8_display_width(label);
	mvprintw(row, colon_col - llen, "%s:", label);
	attroff(lbl_attr);

	int val_col = colon_col + 2;
	int color = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr  = is_active ? A_BOLD : 0;

	attron(COLOR_PAIR(color) | attr);
	for (int i = 0; i < width; ++i) {
		mvaddch(row, val_col + i, ' ');
	}

	int val_w = utf8_display_width(val);
	if (cursor_pos < 0) cursor_pos = 0;
	if (cursor_pos > val_w) cursor_pos = val_w;

	int scroll_chars = 0;
	if (is_active && cursor_pos >= width) {
		scroll_chars = cursor_pos - width + 1;
	} else if (!is_active && val_w > width) {
		scroll_chars = val_w - width;
	}

	size_t start_byte = utf8_char_to_byte(val, scroll_chars);
	size_t end_byte   = utf8_char_to_byte(val, scroll_chars + width);
	mvprintw(row, val_col, "%.*s", (int)(end_byte - start_byte), val + start_byte);
	attroff(COLOR_PAIR(color) | attr);

	if (is_active) {
		int c_offset = cursor_pos - scroll_chars;
		if (c_offset < 0) c_offset = 0;
		if (c_offset >= width) c_offset = width - 1;

		attron(COLOR_PAIR(color) | A_BOLD | A_UNDERLINE);
		if (cursor_pos < val_w) {
			size_t cb_start = utf8_char_to_byte(val, cursor_pos);
			size_t cb_end   = utf8_char_to_byte(val, cursor_pos + 1);
			mvprintw(row, val_col + c_offset, "%.*s", (int)(cb_end - cb_start), val + cb_start);
		} else {
			mvaddch(row, val_col + c_offset, ' ');
		}
		attroff(COLOR_PAIR(color) | A_BOLD | A_UNDERLINE);

		if (cur_y) *cur_y = row;
		if (cur_x) *cur_x = val_col + c_offset;
	}
}

/**
 * @brief Ritar det anpassade bandvalsfältet.
 */
void draw_band_selector_aligned(int row, int colon_col, const char *val,
				int is_active, int band_selecting,
				int *cur_y, int *cur_x)
{
	int lbl_attr = is_active ? (COLOR_PAIR(CP_BORDER_ACTIVE) | A_BOLD) : COLOR_PAIR(CP_LABEL);
	attron(lbl_attr);
	int llen = utf8_display_width("Band");
	mvprintw(row, colon_col - llen, "Band:");
	attroff(lbl_attr);

	int val_col = colon_col + 2;
	int width = 8;

	char formatted[16];
	format_band_display(val, formatted, sizeof(formatted));

	int color = is_active ? CP_FIELD_ACTIVE : CP_FIELD_INACTIVE;
	int attr  = is_active ? A_BOLD : 0;
	if (band_selecting) {
		attr |= A_REVERSE;
	}

	attron(COLOR_PAIR(color) | attr);
	for (int i = 0; i < width; ++i) {
		mvaddch(row, val_col + i, ' ');
	}
	mvprintw(row, val_col, "%-8s", formatted);
	attroff(COLOR_PAIR(color) | attr);

	if (is_active) {
		*cur_y = row;
		*cur_x = val_col;
	}
}

/**
 * @brief Returnerar antal rader som bottenlisten reserverar för en vy (alltid 1 rad).
 */
int tui_keybar_rows_for_view(UiKeyBarView view)
{
	switch (view) {
	case KEYBAR_VIEW_MAIN:
	case KEYBAR_VIEW_DISPLAY:
		return TUI_MAIN_FKEY_ROWS;
	case KEYBAR_VIEW_SETTINGS:
	case KEYBAR_VIEW_CABRILLO:
	case KEYBAR_VIEW_RIG_SETTINGS:
	case KEYBAR_VIEW_THEME_EDITOR:
	case KEYBAR_VIEW_SEARCH:
	default:
		return 1;
	}
}

/**
 * @brief Fyller en UiKeyBarContext utifrån aktuell MainScreenView.
 */
void tui_populate_main_keybar_context(UiKeyBarContext *ctx, const MainScreenView *view)
{
	if (!ctx) return;
	memset(ctx, 0, sizeof(*ctx));
	if (!view) return;

	const StationSettings *st = view->st;
	const QSO *qso = view->qso;
	const ContestState *cs = view->contest;

	ctx->view                = view->display_mode ? KEYBAR_VIEW_DISPLAY : KEYBAR_VIEW_MAIN;
	ctx->focus_mode          = view->focus_mode;
	ctx->ctrl_pressed        = view->ctrl_pressed ? 1 : 0;
	ctx->active_field        = view->active_field;
	ctx->is_contest          = (cs != NULL && cs->enabled) ? 1 : 0;
	ctx->contest_sp          = (cs != NULL && cs->work_mode == CONTEST_WORK_SP) ? 1 : 0;
	ctx->contest_ovr         = (cs != NULL && cs->overwrite_mode) ? 1 : 0;
	ctx->ring_mode           = view->ring_mode ? 1 : 0;
	ctx->search_active       = (view->search_filter != NULL && view->search_filter[0] != '\0') ? 1 : 0;
	ctx->editing_active      = (view->editing_index >= 0) ? 1 : 0;
	ctx->time_frozen         = (view->time_frozen > 0) ? 1 : 0;
	ctx->has_call_input      = (qso != NULL && qso->call[0] != '\0') ? 1 : 0;
	ctx->show_notes          = (st == NULL || st->show_notes) ? 1 : 0;
	ctx->show_cluster        = (!view->display_mode && st != NULL && st->show_cluster) ? 1 : 0;
	ctx->cluster_band_filter = (st != NULL && st->cluster_band_filter) ? 1 : 0;
	ctx->cat_enabled         = (st != NULL && st->rig.enabled) ? 1 : 0;
	ctx->cat_connected       = (ctx->cat_enabled && rig_cat_is_connected()) ? 1 : 0;
	ctx->qrz_lookup_enabled  = (st != NULL && st->qrz_enabled != QRZ_MODE_OFF) ? 1 : 0;
	ctx->qrz_log_enabled     = (st != NULL && st->qrz_log_enabled != QRZ_LOG_OFF) ? 1 : 0;
	ctx->log_has_rows        = (view->log_list != NULL && view->log_list->count > 0) ? 1 : 0;

	if (view->focus_mode == FOCUS_LOG && view->log_list != NULL) {
		for (size_t i = 0; i < view->log_list->count; ++i) {
			if (view->log_list->items[i].marked) {
				ctx->has_marked_rows = 1;
			}
			if (!view->log_list->items[i].handled) {
				ctx->has_unhandled_rows = 1;
			}
			if (ctx->has_marked_rows && ctx->has_unhandled_rows) {
				break;
			}
		}
	}
}

/**
 * @brief Intern hjälpare som lägger till en knappkandidat i out_items om plats finns.
 */
static void keybar_push(UiKeyBarItem *out, int *count, int max_items,
			int row, int prio, const char *fkey,
			const char *label_full, const char *label_short,
			int key_code)
{
	if (!out || !count || *count >= max_items) return;
	out[*count].row         = row;
	out[*count].prio        = prio;
	out[*count].fkey        = fkey ? fkey : "";
	out[*count].label_full  = label_full ? label_full : "";
	out[*count].label_short = label_short ? label_short : out[*count].label_full;
	out[*count].key_code    = key_code;
	(*count)++;
}

/**
 * @brief Bygger den enradiga kontextkänsliga listan av knappar för angiven vy och UI-kontext.
 * Normalt (ctrl_pressed == 0) visas primära åtgärder och funktionstangenter (Enter/Esc, F1..F12
 * samt icke-Ctrl-verktyg). Så fort Ctrl trycks ned (ctrl_pressed == 1) växlar raden till att
 * visa samtliga tangenter bundna till Ctrl i aktivt läge.
 */
int tui_build_keybar_items(const UiKeyBarContext *ctx, UiKeyBarItem *out, int max_items)
{
	int n = 0;
	if (!ctx || !out || max_items <= 0) return 0;

	switch (ctx->view) {
	case KEYBAR_VIEW_SETTINGS:
		if (ctx->ctrl_pressed) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL,
				    "^Q", "Avsluta", "Avsl", 17);
			return n;
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "Enter", "Välj/Ändra",    "Ändra",  '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    "Hjälp",         "Hjälp",  KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10",   "Avsluta",       "Avsl",   KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",   "Spara & stäng", "Spara",  KEY_F(12));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   "Avbryt",        "Stäng",  27);
		return n;

	case KEYBAR_VIEW_CABRILLO:
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "Enter", "Välj/Ändra",    "Ändra",  '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    "Hjälp",         "Hjälp",  KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",   "Exportera",     "Export", KEY_F(12));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   "Avbryt",        "Stäng",  27);
		return n;

	case KEYBAR_VIEW_RIG_SETTINGS: {
		if (ctx->ctrl_pressed) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL,
				    "^Q", "Avsluta", "Avsl", 17);
			return n;
		}
		const char *f3_full  = (ctx->rig_active_field == 2) ? "Välj modell" :
				       (ctx->rig_active_field == 3) ? "Skanna port" : "Modell/enhet";
		const char *f3_short = (ctx->rig_active_field == 2) ? "Modell" :
				       (ctx->rig_active_field == 3) ? "Skanna" : "Mod/enh";
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F3",  f3_full,  f3_short, KEY_F(3));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F5",  "Återanslut", "Anslut", KEY_F(5));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F6",
			    ctx->rig_debug_paused ? "Fortsätt*" : "Pausa logg",
			    ctx->rig_debug_paused ? "Forts*"    : "Pausa", KEY_F(6));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F7",  "Rensa logg", "Rensa",  KEY_F(7));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",  "Hjälp",      "Hjälp",  KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10", "Avsluta",    "Avsl",   KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", "Spara",      "Spara",  KEY_F(12));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc", "Stäng",      "Stäng",  27);
		return n;
	}

	case KEYBAR_VIEW_THEME_EDITOR:
		if (ctx->ctrl_pressed) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL,
				    "^Q", "Avsluta", "Avsl", 17);
			return n;
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", "Spara & aktivera", "Spara",  '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "P",     "Basmall",          "Mall",   'p');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "R",     "Återställ",        "Återst", 'r');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    "Hjälp",            "Hjälp",  KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10",   "Avsluta",          "Avsl",   KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   "Avbryt",           "Avbr",   27);
		return n;

	case KEYBAR_VIEW_SEARCH:
		if (ctx->ctrl_pressed) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL,
				    "^Q", "Avsluta", "Avsl", 17);
			return n;
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", "Bekräfta", "OK",    '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   "Avbryt",   "Avbr",  27);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "Del",   "Töm fält", "Töm",   KEY_DC);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F9",    "Hjälp",    "Hjälp", KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10",   "Avsluta",  "Avsl",  KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F12",   "Inställn.","Inst",  KEY_F(12));
		return n;

	case KEYBAR_VIEW_DISPLAY:
		if (ctx->ctrl_pressed) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^V", "Normalläge", "Normal", 22);
			keybar_push(out, &n, max_items, 0,
				    ctx->ring_mode ? FKEY_PRIO_CRITICAL : FKEY_PRIO_HIGH, "^G",
				    ctx->ring_mode ? "Ringläge*" : "Ringläge",
				    ctx->ring_mode ? "Ring*"     : "Ring", 7);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^A", "Statistik", "Stat", 1);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^F",
				    ctx->search_active ? "Sök*" : "Sök",
				    ctx->search_active ? "Sök*" : "Sök", 6);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^Home/End", "Topp/Slut", "Topp", ERR);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^Q", "Avsluta", "Avsl", 17);
			return n;
		}
		if (ctx->search_active) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc", "Återställ", "Återst", 27);
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F3",
			    ctx->search_active ? "Sök*" : "Sök",
			    ctx->search_active ? "Sök*" : "Sök", KEY_F(3));
		if (!ctx->is_contest) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "F6",
				    ctx->show_notes ? "Noter*" : "Noter",
				    ctx->show_notes ? "Not*"   : "Not", KEY_F(6));
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "Pilar",   "Bläddra",   "Blädd", ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "PgUp/Dn", "Sida",      "Sida",  ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",      "Hjälp",     "Hjälp", KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F10",     "Avsluta",   "Avsl",  KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",     "Inställn.", "Inst",  KEY_F(12));
		return n;

	case KEYBAR_VIEW_MAIN:
	default:
		break;
	}

	/* === KEYBAR_VIEW_MAIN: Huvudskärmen (1 rad, växlar till Ctrl-knappar när Ctrl hålls nere) === */
	if (ctx->focus_mode == FOCUS_CLUSTER) {
		if (ctx->ctrl_pressed) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^K", "Lämna kluster", "Växla", 11);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^B",
				    ctx->cluster_band_filter ? "Filter:Band*" : "Filter:Alla",
				    ctx->cluster_band_filter ? "Band*"        : "Alla", 2);
			keybar_push(out, &n, max_items, 0,
				    ctx->has_call_input ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL,
				    "^S", "Spotta", "Spot", 19);
			keybar_push(out, &n, max_items, 0,
				    ctx->ring_mode ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL, "^G",
				    ctx->ring_mode ? "Ringläge*" : "Ringläge",
				    ctx->ring_mode ? "Ring*"     : "Ring", 7);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^A", "Statistik", "Stat", 1);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^P", "Operatör",  "OP",   16);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^V", "Visning",   "Visn", 22);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,    "^D", "Dölj kluster", "Klust*", 4);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,    "^F",
				    ctx->search_active ? "Sök*" : "Sök",
				    ctx->search_active ? "Sök*" : "Sök", 6);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,    "^O", "Tillbaka",  "Tillb", 15);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,    "^Home/End", "Topp/Slut", "Topp", ERR);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,    "^Q", "Avsluta",   "Avsl",  17);
			return n;
		}
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter",
			    ctx->cat_connected ? "Välj/QSY" : "Välj spot", "Välj", '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",   "Tillbaka",     "Tillb",  27);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "Pilar", "Bläddra",      "Blädd",  ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "F1",    "Dölj kluster", "Klust*", KEY_F(1));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F3",
			    ctx->search_active ? "Sök*" : "Sök",
			    ctx->search_active ? "Sök*" : "Sök", KEY_F(3));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F4",    "Formulär",     "Fält",   KEY_F(4));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",    "Hjälp",        "Hjälp",  KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F10",   "Avsluta",      "Avsl",   KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12",   "Inställn.",    "Inst",   KEY_F(12));
		return n;
	}

	if (ctx->focus_mode == FOCUS_LOG) {
		if (ctx->ctrl_pressed) {
			if (ctx->qrz_log_enabled) {
				keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^L",
					    ctx->has_marked_rows ? "QRZ-logg*" : "QRZ-logg",
					    ctx->has_marked_rows ? "QRZ*"      : "QRZ", 12);
			}
			keybar_push(out, &n, max_items, 0,
				    ctx->ring_mode ? FKEY_PRIO_CRITICAL : FKEY_PRIO_HIGH, "^G",
				    ctx->ring_mode ? "Ringläge*" : "Ringläge",
				    ctx->ring_mode ? "Ring*"     : "Ring", 7);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^A", "Statistik", "Stat", 1);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^P", "Operatör",  "OP",   16);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^V", "Visning",   "Visn", 22);
			keybar_push(out, &n, max_items, 0,
				    ctx->show_cluster ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL,
				    "^K", "Klusterfokus", "Klust", 11);
			if (ctx->show_cluster) {
				keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^B",
					    ctx->cluster_band_filter ? "Band*" : "Alla band",
					    ctx->cluster_band_filter ? "Band*" : "Alla", 2);
				keybar_push(out, &n, max_items, 0,
					    ctx->has_call_input ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL,
					    "^S", "Spotta", "Spot", 19);
			}
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^D",
				    ctx->show_cluster ? "Kluster*" : "Kluster",
				    ctx->show_cluster ? "Klust*"   : "Klust", 4);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^F",
				    ctx->search_active ? "Sök*" : "Sök",
				    ctx->search_active ? "Sök*" : "Sök", 6);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^O", "Formulär", "Fält", 15);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^Home/End", "Topp/Slut", "Topp", ERR);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^Q", "Avsluta", "Avsl", 17);
			return n;
		}

		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", "Redigera", "Redig", '\n');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",
			    ctx->search_active ? "Återställ" : "Formulär",
			    ctx->search_active ? "Återst"    : "Tillb", 27);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "Ins",
			    ctx->has_marked_rows ? "Markera*" : "Markera",
			    ctx->has_marked_rows ? "Märk*"    : "Märk", KEY_IC);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "c", "Radfärg", "Färg", 'c');
		keybar_push(out, &n, max_items, 0,
			    ctx->has_marked_rows ? FKEY_PRIO_NORMAL : FKEY_PRIO_LOW,
			    "r", "Rensa märk", "Rensa", 'r');
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "w/s", "Flytta", "Flytt", ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "F1",
			    ctx->show_cluster ? "Kluster*" : "Kluster",
			    ctx->show_cluster ? "Klust*"   : "Klust", KEY_F(1));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F3",
			    ctx->search_active ? "Sök*" : "Sök",
			    ctx->search_active ? "Sök*" : "Sök", KEY_F(3));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F4", "Formulär", "Fält", KEY_F(4));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F5",
			    ctx->has_marked_rows ? "Hant/Ny*" : "Hant/Ny",
			    ctx->has_marked_rows ? "Hant*"    : "Hant", KEY_F(5));
		if (!ctx->is_contest) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "F6",
				    ctx->show_notes ? "Noter*" : "Noter",
				    ctx->show_notes ? "Not*"   : "Not", KEY_F(6));
		}
		keybar_push(out, &n, max_items, 0,
			    ctx->has_unhandled_rows ? FKEY_PRIO_NORMAL : FKEY_PRIO_LOW,
			    "F7", "Alla hant.", "Alla", KEY_F(7));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F8",
			    ctx->has_marked_rows ? "Radera*" : "Radera",
			    ctx->has_marked_rows ? "Rad*"    : "Rad", KEY_F(8));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",  "Hjälp",     "Hjälp", KEY_F(9));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW,      "F10", "Avsluta",   "Avsl",  KEY_F(10));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", "Inställn.", "Inst",  KEY_F(12));
		return n;
	}

	/* === FOCUS_INPUT (Inmatningsformuläret: Contest-läge respektive DX-läge) === */
	if (ctx->ctrl_pressed) {
		if (ctx->is_contest) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^W", "DX-läge", "DX", 23);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^R",
				    ctx->contest_sp ? "Läge:S&P" : "Läge:RUN",
				    ctx->contest_sp ? "S&P"      : "RUN", 18);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^P", "Operatör", "OP", 16);
		} else {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "^W", "Contest", "Cont", 23);
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH,     "^P", "Operatör", "OP",  16);
			if (ctx->qrz_log_enabled) {
				keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^L", "QRZ-logg", "QRZ", 12);
			}
		}

		keybar_push(out, &n, max_items, 0,
			    ctx->ring_mode ? FKEY_PRIO_CRITICAL : FKEY_PRIO_HIGH, "^G",
			    ctx->ring_mode ? "Ringläge*" : "Ringläge",
			    ctx->ring_mode ? "Ring*"     : "Ring", 7);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^A", "Statistik", "Stat", 1);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "^V", "Visning",   "Visn", 22);
		keybar_push(out, &n, max_items, 0,
			    ctx->show_cluster ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL,
			    "^K", "Klusterfokus", "Fokus", 11);

		if (ctx->show_cluster) {
			keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "^B",
				    ctx->cluster_band_filter ? "Band*" : "Alla band",
				    ctx->cluster_band_filter ? "Band*" : "Alla", 2);
			keybar_push(out, &n, max_items, 0,
				    ctx->has_call_input ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL,
				    "^S", "Spotta", "Spot", 19);
		}

		if (ctx->cat_enabled) {
			keybar_push(out, &n, max_items, 0,
				    ctx->cat_connected ? FKEY_PRIO_HIGH : FKEY_PRIO_NORMAL,
				    "^T", "ATU Tune", "Tune", 20);
		}
		keybar_push(out, &n, max_items, 0,
			    ctx->cat_connected ? FKEY_PRIO_NORMAL : FKEY_PRIO_LOW,
			    "^Pilar", "±1/5kHz", "±kHz", ERR);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^D",
			    ctx->show_cluster ? "Kluster*" : "Kluster",
			    ctx->show_cluster ? "Klust*"   : "Klust", 4);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^F",
			    ctx->search_active ? "Sök*" : "Sök",
			    ctx->search_active ? "Sök*" : "Sök", 6);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^O", "Logg",    "Logg", 15);
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "^Q", "Avsluta", "Avsl", 17);
		return n;
	}

	if (ctx->active_field == FLD_BAND) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", "Bandval", "Band", '\n');
	} else if (ctx->editing_active) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", "Spara", "Spara", '\n');
	} else if (ctx->has_call_input) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Enter", "Logga", "Logga", '\n');
	}

	keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "Esc",
		    ctx->search_active ? "Återställ" : (ctx->editing_active ? "Avbryt" : "Rensa"),
		    ctx->search_active ? "Återst"    : (ctx->editing_active ? "Avbr"   : "Rensa"), 27);
	if (ctx->is_contest) {
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "Ins",
			    ctx->contest_ovr ? "Läge:OVR" : "Läge:INS",
			    ctx->contest_ovr ? "OVR"      : "INS", KEY_IC);
	}
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F1",
		    ctx->show_cluster ? "Kluster*" : "Kluster",
		    ctx->show_cluster ? "Klust*"   : "Klust", KEY_F(1));
	keybar_push(out, &n, max_items, 0,
		    ctx->time_frozen ? FKEY_PRIO_HIGH : FKEY_PRIO_LOW, "F2",
		    ctx->time_frozen ? "Starta UTC" : "Klocka",
		    ctx->time_frozen ? "UTC*"       : "UTC", KEY_F(2));
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_HIGH, "F3",
		    ctx->search_active ? "Sök*" : "Sök",
		    ctx->search_active ? "Sök*" : "Sök", KEY_F(3));
	keybar_push(out, &n, max_items, 0,
		    ctx->log_has_rows ? FKEY_PRIO_CRITICAL : FKEY_PRIO_LOW,
		    "F4", "Logg", "Logg", KEY_F(4));

	if (!ctx->is_contest) {
		keybar_push(out, &n, max_items, 0,
			    (ctx->qrz_lookup_enabled || ctx->log_has_rows) ? FKEY_PRIO_HIGH : FKEY_PRIO_LOW,
			    "F5", "Uppslag", "Uppsl", KEY_F(5));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL, "F6",
			    ctx->show_notes ? "Noter*" : "Noter",
			    ctx->show_notes ? "Not*"   : "Not", KEY_F(6));
		keybar_push(out, &n, max_items, 0, FKEY_PRIO_LOW, "F7", "QRB", "QRB", KEY_F(7));
	}

	keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F9",  "Hjälp",     "Hjälp", KEY_F(9));
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_NORMAL,   "F10", "Avsluta",   "Avsl",  KEY_F(10));
	keybar_push(out, &n, max_items, 0, FKEY_PRIO_CRITICAL, "F12", "Inställn.", "Inst",  KEY_F(12));

	return n;
}

/**
 * @brief Beräknar den totala kolumnbredden (inkl. 1 mellanslag mellan knappar) för synliga element på en rad.
 */
static int keybar_calc_row_width(const int *visible, const int *use_short,
				 const int *klen, const int *flen, const int *slen,
				 int n)
{
	int vis_cnt = 0;
	int sum_w = 0;

	for (int k = 0; k < n; ++k) {
		if (!visible[k]) continue;
		sum_w += klen[k] + (use_short[k] ? slen[k] : flen[k]);
		vis_cnt++;
	}
	return (vis_cnt > 1) ? (sum_w + vis_cnt - 1) : sum_w;
}

/**
 * @brief Placerar knappkandidater på 1 eller 2 rader inom total_cols kolumner.
 * Komprimerar först etiketter från lägsta till högsta prioritet och gallrar därefter
 * vid behov bort lägst prioriterade knappar medan vänster-till-höger-ordningen bevaras.
 */
int tui_layout_keybar(const UiKeyBarItem *items, int count,
		      int num_rows, int total_cols,
		      UiKeyBarPlaced *out_placed, int max_out)
{
	if (!items || count <= 0 || !out_placed || max_out <= 0 ||
	    num_rows <= 0 || total_cols <= 0) {
		return 0;
	}
	if (count > UI_MAX_FKEY_ITEMS) count = UI_MAX_FKEY_ITEMS;
	if (num_rows > 2) num_rows = 2;

	int placed_cnt = 0;

	for (int r = 0; r < num_rows; ++r) {
		int idx[UI_MAX_FKEY_ITEMS];
		int prio[UI_MAX_FKEY_ITEMS];
		int klen[UI_MAX_FKEY_ITEMS];
		int flen[UI_MAX_FKEY_ITEMS];
		int slen[UI_MAX_FKEY_ITEMS];
		int visible[UI_MAX_FKEY_ITEMS];
		int use_short[UI_MAX_FKEY_ITEMS];
		int n = 0;

		for (int i = 0; i < count; ++i) {
			int item_row = items[i].row;
			if (item_row < 0) item_row = 0;
			if (item_row >= num_rows) item_row = num_rows - 1;
			if (item_row != r) continue;

			const char *fk = items[i].fkey ? items[i].fkey : "";
			const char *lf = items[i].label_full ? items[i].label_full : "";
			const char *ls = items[i].label_short ? items[i].label_short : lf;

			idx[n]       = i;
			prio[n]      = items[i].prio;
			klen[n]      = utf8_display_width(fk);
			flen[n]      = utf8_display_width(lf);
			slen[n]      = utf8_display_width(ls);
			visible[n]   = 1;
			use_short[n] = (slen[n] >= flen[n]) ? 1 : 0;
			n++;
		}

		if (n == 0) continue;

		/* Steg 1: Komprimera etiketter stegvis från lägsta prioritet (höger-till-vänster vid lika) */
		int row_w = keybar_calc_row_width(visible, use_short, klen, flen, slen, n);
		while (row_w > total_cols) {
			int best = -1;
			int best_prio = -1;
			for (int k = 0; k < n; ++k) {
				if (!visible[k] || use_short[k]) continue;
				if (prio[k] >= best_prio) {
					best_prio = prio[k];
					best = k;
				}
			}
			if (best < 0) break;
			use_short[best] = 1;
			row_w = keybar_calc_row_width(visible, use_short, klen, flen, slen, n);
		}

		/* Steg 2: Prioritera bort minst viktiga knappar om raden fortfarande är för bred */
		while (row_w > total_cols) {
			int best = -1;
			int best_prio = -1;
			for (int k = 0; k < n; ++k) {
				if (!visible[k]) continue;
				if (prio[k] >= best_prio) {
					best_prio = prio[k];
					best = k;
				}
			}
			if (best < 0) break;
			visible[best] = 0;
			row_w = keybar_calc_row_width(visible, use_short, klen, flen, slen, n);
		}

		/* Steg 3: Placera kvarvarande knappar i ursprunglig ordning från vänster till höger */
		int col = 0;
		for (int k = 0; k < n; ++k) {
			if (!visible[k]) continue;
			if (placed_cnt >= max_out) break;

			const UiKeyBarItem *it = &items[idx[k]];
			const char *lf = it->label_full ? it->label_full : "";
			const char *ls = it->label_short ? it->label_short : lf;
			const char *lbl = use_short[k] ? ls : lf;
			int lw = use_short[k] ? slen[k] : flen[k];
			int w = klen[k] + lw;

			if (w <= 0 || col + w > total_cols) continue;

			out_placed[placed_cnt].row      = r;
			out_placed[placed_cnt].x1       = col;
			out_placed[placed_cnt].x2       = col + w - 1;
			out_placed[placed_cnt].fkey     = it->fkey ? it->fkey : "";
			out_placed[placed_cnt].label    = lbl;
			out_placed[placed_cnt].key_code = it->key_code;
			placed_cnt++;

			col += w + 1;
		}
	}

	return placed_cnt;
}

/**
 * @brief Ritar den kontextkänsliga 1- eller 2-radiga funktionsknappslisten längst ned
 * och registrerar klickbara mus-hitboxes på rätt skärmrad.
 */
void tui_draw_keybar(const UiKeyBarContext *ctx)
{
	if (!ctx || LINES <= 0 || COLS <= 0) return;

	int num_rows = tui_keybar_rows_for_view(ctx->view);
	if (num_rows > LINES) num_rows = 1;
	int base_y = LINES - num_rows;

	attron(COLOR_PAIR(CP_TOPBAR));
	for (int r = 0; r < num_rows; ++r) {
		mvhline(base_y + r, 0, ' ', COLS);
	}
	attroff(COLOR_PAIR(CP_TOPBAR));

	UiKeyBarItem items[UI_MAX_FKEY_ITEMS];
	UiKeyBarPlaced placed[UI_MAX_FKEY_ITEMS] = {0};
	int item_cnt = tui_build_keybar_items(ctx, items, UI_MAX_FKEY_ITEMS);
	int placed_cnt = tui_layout_keybar(items, item_cnt, num_rows, COLS,
					   placed, UI_MAX_FKEY_ITEMS);

	tui_register_keybar_hits(base_y, placed, placed_cnt);

	for (int i = 0; i < placed_cnt; ++i) {
		int y = base_y + placed[i].row;
		int col = placed[i].x1;
		int klen = utf8_display_width(placed[i].fkey);

		attron(COLOR_PAIR(CP_FKEY_NUM) | A_BOLD);
		mvprintw(y, col, "%s", placed[i].fkey);
		attroff(COLOR_PAIR(CP_FKEY_NUM) | A_BOLD);
		col += klen;

		attron(COLOR_PAIR(CP_FKEY_LABEL));
		mvprintw(y, col, "%s", placed[i].label);
		attroff(COLOR_PAIR(CP_FKEY_LABEL));

		int sep_col = placed[i].x2 + 1;
		if (sep_col < COLS) {
			mvaddch(y, sep_col, ' ');
		}
	}
}

/**
 * @brief Väntar på nästa tangent/mus-händelse i en modal vy och ritar om bottenlisten
 * direkt när Ctrl trycks ned eller släpps.
 */
int tui_poll_get_wch_keybar(UiKeyBarContext *kb_ctx, int cur_y, int cur_x, wint_t *wch_out)
{
	if (!tui_has_live_ctrl_detector() || kb_ctx == NULL) {
		return tui_poll_get_wch(-1, wch_out);
	}

	while (1) {
		int res = tui_poll_get_wch(50, wch_out);
		if (res != ERR) {
			return res;
		}
		int cur_ctrl = tui_is_ctrl_pressed();
		if (cur_ctrl != kb_ctx->ctrl_pressed) {
			kb_ctx->ctrl_pressed = cur_ctrl;
			tui_draw_keybar(kb_ctx);
			if (cur_y >= 0 && cur_x >= 0) {
				move(cur_y, cur_x);
			}
			refresh();
		}
	}
}

/**
 * @brief Bakåtkompatibel omslagsfunktion för bottenlisten.
 */
void draw_bottom_fkey_bar(int mode_type, FocusMode focus_mode, const char *search_filter, int show_cluster)
{
	UiKeyBarContext ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.view               = (mode_type == 1) ? KEYBAR_VIEW_SETTINGS :
				 (mode_type == 2) ? KEYBAR_VIEW_DISPLAY  : KEYBAR_VIEW_MAIN;
	ctx.focus_mode         = focus_mode;
	ctx.ctrl_pressed       = tui_is_ctrl_pressed();
	ctx.search_active      = (search_filter != NULL && search_filter[0] != '\0') ? 1 : 0;
	ctx.show_cluster       = show_cluster ? 1 : 0;
	ctx.show_notes         = 1;
	ctx.qrz_lookup_enabled = 1;
	ctx.qrz_log_enabled    = 1;
	ctx.log_has_rows       = 1;
	ctx.ring_mode          = s_ring_mode;
	tui_draw_keybar(&ctx);
}

/**
 * @brief Hjälpfunktion som mappar SwTone till motsvarande curses-färgpar.
 */
static int sw_tone_to_color_pair(SwTone tone)
{
	switch (tone) {
	case SW_TONE_OK:     return CP_SW_OK;
	case SW_TONE_WARN:   return CP_SW_WARN;
	case SW_TONE_BAD:    return CP_SW_BAD;
	case SW_TONE_SEVERE: return CP_SW_SEVERE;
	default:             return CP_SW_NORMAL;
	}
}

/**
 * @brief Hjälpfunktion för att rita ett rymdvädersfält högerjusterat mot ett kolon.
 */
static void print_sw_field(int row, int colon_col, int max_val_w,
			   const char *label, const char *val, int color_pair)
{
	if (max_val_w < 1) return;
	attron(COLOR_PAIR(CP_LABEL));
	int llen = utf8_display_width(label);
	mvprintw(row, colon_col - llen, "%s:", label);
	attroff(COLOR_PAIR(CP_LABEL));

	char clip[64];
	utf8_pad_or_clip(clip, sizeof(clip), (val && val[0] != '\0') ? val : "-", max_val_w, 0);
	trim_str(clip);
	attron(COLOR_PAIR(color_pair));
	mvprintw(row, colon_col + 2, "%s", clip);
	attroff(COLOR_PAIR(color_pair));
}

/**
 * @brief Ritar den inramade rymdvädersrutan under loggraderna med data från https://hf.avitec.se.
 * Fälten är alignade på kolon så att etiketterna linjerar lodrätt mellan rad 1 och rad 2.
 * Visar K-index (K/Kp), MUF, LUF, CME på rad 1 samt Solfackla, Solvind, Norrsken på rad 2.
 * Tiden då rymdvädret senast hämtades visas högerställt i rutans titelrad.
 * @param top_y Översta raden för rutan.
 * @param left_x Vänster startkolumn.
 * @param width Rutans bredd.
 */
void draw_space_weather_box(int top_y, int left_x, int width)
{
	draw_box_with_title(top_y, left_x, 4, width, "Rymdväder (hf.avitec.se)", 0);

	SpaceWeatherData sw;
	space_weather_get_data(&sw);

	/* Tidsstämpel för senaste uppdatering högerställt i rutans titelrad */
	if (sw.updated_time[0] != '\0') {
		char time_str[64];
		snprintf(time_str, sizeof(time_str), " (kl %s) ", sw.updated_time);
		int tlen = utf8_display_width(time_str);
		int tx = left_x + (width - 1) - tlen;
		if (tx > left_x + 30) {
			attron(COLOR_PAIR(CP_TITLE));
			mvprintw(top_y, tx, "%s", time_str);
			attroff(COLOR_PAIR(CP_TITLE));
		}
	}

	/* Beräkna kolumnpositioner för kolon anpassade efter rutans bredd */
	int right_lim = left_x + width - 1;
	int show_col3 = (width >= 74);
	int colon0 = left_x + 11;
	int colon1 = left_x + (show_col3 ? (width * 31 / 100) : (width * 41 / 100));
	int colon2 = left_x + (show_col3 ? (width * 54 / 100) : (width * 74 / 100));
	int colon3 = left_x + (width * 77 / 100);

	int max0 = (colon1 - 8) - (colon0 + 2);
	int max1 = (colon2 - 9) - (colon1 + 2);
	int max2 = show_col3 ? ((colon3 - 8) - (colon2 + 2)) : (right_lim - (colon2 + 2));
	int max3 = right_lim - (colon3 + 2);
	if (max0 < 4) max0 = 4;
	if (max1 < 4) max1 = 4;
	if (max2 < 4) max2 = 4;

	int r1 = top_y + 1;
	int r2 = top_y + 2;

	/* RAD 1: K-index ("K/Kp"), MUF, LUF, CME */
	print_sw_field(r1, colon0, max0, "K/Kp", sw.k_kiruna, sw_tone_to_color_pair(sw.k_tone));
	print_sw_field(r1, colon1, max1, "MUF", sw.muf, sw_tone_to_color_pair(sw.muf_tone));
	print_sw_field(r1, colon2, max2, "LUF", sw.luf, sw_tone_to_color_pair(sw.luf_tone));
	if (show_col3 && max3 >= 2) {
		print_sw_field(r1, colon3, max3, "CME", sw.cme, sw_tone_to_color_pair(sw.cme_tone));
	}

	/* RAD 2: Solfackla, Solvind, Norrsken, DX/NVIS */
	print_sw_field(r2, colon0, max0, "Solfackla", sw.solfackla, sw_tone_to_color_pair(sw.solfackla_tone));
	print_sw_field(r2, colon1, max1, "Solvind", sw.solvind, sw_tone_to_color_pair(sw.solvind_tone));
	print_sw_field(r2, colon2, max2, "Norrsken", sw.norrsken, sw_tone_to_color_pair(sw.norrsken_tone));
	if (show_col3 && max3 >= 2) {
		print_sw_field(r2, colon3, max3, "DX/NVIS", sw.dx_nvis, sw_tone_to_color_pair(sw.dx_nvis_tone));
	}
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
	if (!layout) return;
	memset(layout, 0, sizeof(*layout));

	layout->show_qso_num = (total_cols >= 90) ? 1 : 0;

	int max_col = total_cols - 3;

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
	} else if (total_cols >= 80) {
		/* QRB och QUJ döljs samtidigt FÖRE QTH. QTH förblir synlig så länge total_cols >= 80 */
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
}

/**
 * @brief Ritar DX-klusterfönstret som en vertikal ruta till vänster i systemet.
 * @param top_y Översta raden för rutan (1).
 * @param left_x Vänster startkolumn (0).
 * @param h Rutans höjd (LINES - 2).
 * @param w Rutans bredd (14 tecken, innerbredd 12 tecken).
 * @param current_band Loggens aktuellt valda band.
 * @param band_filter_active 1 om endast spots på inställt band ska visas, 0 för alla band.
 */
static void draw_cluster_box_impl(int top_y, int left_x, int h, int w,
				  const char *current_band, int band_filter_active,
				  const QSOList *log_list, int is_focused,
				  int selected_pos, int *scroll_offset,
				  const ContestState *contest)
{
	if (h < 4 || w < 10) return;

	char cluster_title[32];
	if (band_filter_active) {
		char clean_b[16];
		copy_str(clean_b, sizeof(clean_b), current_band ? current_band : "");
		trim_str(clean_b);
		snprintf(cluster_title, sizeof(cluster_title), "DX: %s", clean_b[0] ? clean_b : "Band");
	} else {
		copy_str(cluster_title, sizeof(cluster_title), "DX: Alla");
	}

	draw_box_with_title(top_y, left_x, h, w, cluster_title, is_focused);

	int avail_rows = h - 2;
	int spots_per_page = avail_rows / 2;
	if (spots_per_page < 1) spots_per_page = 1;

	static DxSpot s_cached_spots[MAX_CLUSTER_SPOTS];
	static int s_cached_spot_count = 0;
	static unsigned int s_cached_gen = 0;
	static char s_cached_band[16] = "";
	static int s_cached_filter_active = -1;

	unsigned int cur_gen = dxcluster_get_generation();
	const char *want_band = (band_filter_active && current_band) ? current_band : "";
	if (cur_gen != s_cached_gen || s_cached_filter_active != band_filter_active ||
	    strcmp(s_cached_band, want_band) != 0) {
		dxcluster_get_spots(s_cached_spots, MAX_CLUSTER_SPOTS,
				    band_filter_active ? current_band : NULL, &s_cached_spot_count);
		s_cached_gen = cur_gen;
		s_cached_filter_active = band_filter_active;
		copy_str(s_cached_band, sizeof(s_cached_band), want_band);
	}
	DxSpot *spots = s_cached_spots;
	int spot_count = s_cached_spot_count;

	if (spot_count > 0) {
		if (selected_pos < 0) selected_pos = 0;
		if (selected_pos >= spot_count) selected_pos = spot_count - 1;

		int offset = scroll_offset ? *scroll_offset : 0;
		if (selected_pos < offset) {
			offset = selected_pos;
		} else if (selected_pos >= offset + spots_per_page) {
			offset = selected_pos - spots_per_page + 1;
		}
		if (offset < 0) offset = 0;
		if (scroll_offset) *scroll_offset = offset;
	}

	int cur_r = top_y + 1;
	if (spot_count == 0) {
		int conn = dxcluster_is_connected();
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(cur_r++, left_x + 1, "%-12.12s", conn ? "Lyssnar..." : "Ej ansluten");
		attroff(COLOR_PAIR(CP_LABEL));

		if (cur_r < top_y + h - 1) {
			attron(COLOR_PAIR(CP_FIELD_INACTIVE));
			mvprintw(cur_r++, left_x + 1, "%-12.12s", conn ? "W3LPL:7373" : "dxc.w3lpl.net");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "F1 / ^D");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^K Fokus");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^B Filter");
			if (cur_r < top_y + h - 1) mvprintw(cur_r++, left_x + 1, "%-12.12s", "^S Spotta");
			attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
		}
	} else {
		time_t now = time(NULL);
		int offset = scroll_offset ? *scroll_offset : 0;
		for (int i = offset; i < spot_count && (cur_r + 1) < (top_y + h - 1); ++i) {
			int is_sel = (is_focused && i == selected_pos);
			int in_log = is_call_in_log(log_list, spots[i].call);
			int is_new = dxcluster_spot_is_new(&spots[i], in_log, now);
			int c_dupe = 0;
			int c_mult = 0;
			if (contest && contest->enabled) {
				char sp_freq[24], sp_band[16] = "";
				format_double_c(sp_freq, sizeof(sp_freq), spots[i].freq_khz / 1000.0, 3);
				resolve_band_from_freq(sp_freq, sp_band, sizeof(sp_band));
				c_dupe = contest_is_dupe(&contest->rule, log_list,
							 spots[i].call, sp_band,
							 contest->rule.default_mode, 0);
				if (!c_dupe) {
					char sp_dxcc[64] = "";
					lookup_dxcc(spots[i].call, sp_dxcc, sizeof(sp_dxcc));
					c_mult = contest_is_new_mult(&contest->rule, log_list,
								     spots[i].call, sp_band,
								     sp_dxcc, "", "", "");
				}
			}

			int call_pair = CP_LOG_ROW;
			int call_attr = A_BOLD;
			int freq_pair = CP_LOG_ROW;
			int freq_attr = 0;

			if (is_sel) {
				/* Markerad rad i klusterrutan: samma markeringsfärg som i QSO-tabellen */
				call_pair = CP_LOG_SELECTED;
				call_attr = A_BOLD;
				freq_pair = CP_LOG_SELECTED;
				freq_attr = 0;
				if ((contest && contest->enabled && c_dupe) || (in_log && !is_new)) {
					call_attr |= A_DIM;
					freq_attr |= A_DIM;
				}
			} else if (contest && contest->enabled) {
				if (c_dupe) {
					call_pair = CP_FIELD_INACTIVE;
					call_attr = A_DIM;
					freq_pair = CP_FIELD_INACTIVE;
					freq_attr = A_DIM;
				} else if (c_mult) {
					call_pair = CP_STATUS_OK;
					call_attr = A_BOLD;
					freq_pair = CP_STATUS_OK;
					freq_attr = A_BOLD;
				} else if (is_new) {
					int new_pair = (tui_active_theme() == 0) ? CP_TITLE : CP_SW_WARN;
					call_pair = new_pair;
					call_attr = A_BOLD;
					freq_pair = new_pair;
					freq_attr = A_BOLD;
				} else {
					call_pair = CP_LOG_ROW;
					call_attr = 0;
					freq_pair = CP_LOG_ROW;
					freq_attr = 0;
				}
			} else {
				/* Omarkerad rad: tre tydliga nivåer (ny/respottad <3 min, redan körd, normal >=3 min) */
				if (is_new) {
					/* Nya eller på nytt spottade stationer (< 3 min): kritvit i UEI-tema, annars ljus highlight */
					int new_pair = (tui_active_theme() == 0) ? CP_TITLE : CP_SW_WARN;
					call_pair = new_pair;
					call_attr = A_BOLD;
					freq_pair = new_pair;
					freq_attr = A_BOLD;
				} else if (in_log) {
					/* Stationer som redan finns i loggen tonas ned (grå/dim) */
					call_pair = CP_FIELD_INACTIVE;
					call_attr = A_DIM;
					freq_pair = CP_FIELD_INACTIVE;
					freq_attr = A_DIM;
				} else {
					/* Stationer äldre än 3 minuter får normal (ej fet) färg */
					call_pair = CP_LOG_ROW;
					call_attr = 0;
					freq_pair = CP_LOG_ROW;
					freq_attr = 0;
				}
			}

			/* Rad 1: Anropssignal */
			if (cur_r >= 0 && cur_r < UI_MAX_HIT_ROWS) {
				g_main_hb.cluster_row_spot[cur_r] = i;
			}
			attron(COLOR_PAIR(call_pair) | call_attr);
			mvprintw(cur_r, left_x + 1, "%-12.12s", spots[i].call);
			attroff(COLOR_PAIR(call_pair) | call_attr);
			cur_r++;

			/* Rad 2: Frekvens i kHz under signalen */
			if (cur_r >= 0 && cur_r < UI_MAX_HIT_ROWS) {
				g_main_hb.cluster_row_spot[cur_r] = i;
			}
			char f_str[32];
			if (spots[i].freq_khz >= 100000.0) {
				snprintf(f_str, sizeof(f_str), "%8.1f kHz", spots[i].freq_khz);
			} else {
				snprintf(f_str, sizeof(f_str), " %7.1f kHz", spots[i].freq_khz);
			}
			attron(COLOR_PAIR(freq_pair) | freq_attr);
			mvprintw(cur_r, left_x + 1, "%-12.12s", f_str);
			attroff(COLOR_PAIR(freq_pair) | freq_attr);
			cur_r++;
		}
	}

	/* Rensa resterande rader i klusterboxen */
	while (cur_r < top_y + h - 1) {
		attron(COLOR_PAIR(CP_MAIN_BG));
		mvhline(cur_r, left_x + 1, ' ', w - 2);
		attroff(COLOR_PAIR(CP_MAIN_BG));
		cur_r++;
	}
}

void draw_cluster_box(int top_y, int left_x, int h, int w,
		      const char *current_band, int band_filter_active,
		      const QSOList *log_list, int is_focused,
		      int selected_pos, int *scroll_offset)
{
	draw_cluster_box_impl(top_y, left_x, h, w, current_band, band_filter_active,
			      log_list, is_focused, selected_pos, scroll_offset, NULL);
}

/* Contest-huvudskärmen ligger i tui_contest.c. */

/**
 * @brief Jämför två peers för scoreboarden: koordinator först, sedan OP.
 */
static int display_peer_before(const NetSyncPeerInfo *a, const NetSyncPeerInfo *b)
{
	if (a->is_coordinator != b->is_coordinator) {
		return a->is_coordinator > b->is_coordinator;
	}
	return strcmp(a->op_call, b->op_call) < 0;
}

/**
 * @brief Ritar en infälld ruta nere till höger i loggen med anslutna peers OP och band.
 * Rutan visas bara när LAN-synk är igång. Klick på rutan väljer ingen loggrad.
 */
void draw_display_peer_inset(int log_top, int log_h, int main_x, int main_w)
{
	const int op_w = 10;
	const int band_w = 6;
	const int box_w = op_w + band_w + 3;
	NetSyncStatus ns;
	int order[NET_SYNC_MAX_PEERS];
	int n;
	int max_box_h;
	int max_body;
	int body;
	int extra;
	int shown;
	int box_h;
	int box_x;
	int box_y;
	int row;
	char cell[64];
	char band_dsp[16];

	g_main_hb.peer_inset.y1 = -1;
	g_main_hb.peer_inset.y2 = -1;
	net_sync_get_status(&ns);
	if (!ns.running) return;
	if (log_h < 7 || main_w < box_w + 4) return;

	n = 0;
	for (int i = 0; i < ns.peer_count && i < NET_SYNC_MAX_PEERS; ++i) {
		/* Dölj passiva visningsklienter (Display Mode) som inte sänder i luften */
		if (ns.peers[i].op_call[0] == '\0' &&
		    ns.peers[i].band[0] == '\0' &&
		    ns.peers[i].freq[0] == '\0') {
			continue;
		}
		order[n++] = i;
	}
	for (int i = 1; i < n; ++i) {
		int v = order[i];
		int j = i;
		while (j > 0 && display_peer_before(&ns.peers[v], &ns.peers[order[j - 1]])) {
			order[j] = order[j - 1];
			--j;
		}
		order[j] = v;
	}

	/* Rutan får täcka nederkanten men inte kolumnrubriken. */
	max_box_h = log_h - 3;
	max_body = max_box_h - 3;
	if (max_body > 8) max_body = 8;
	if (max_body < 1) return;

	extra = 0;
	shown = n;
	if (n == 0) {
		body = 1;
	} else if (n > max_body) {
		if (max_body >= 2) {
			shown = max_body - 1;
			extra = n - shown;
		} else {
			shown = 1;
		}
		body = shown + (extra ? 1 : 0);
	} else {
		body = n;
	}
	box_h = 3 + body;
	box_x = main_x + main_w - 2 - box_w + 1;
	box_y = log_top + log_h - 2 - box_h + 1;
	if (box_y <= log_top + 1) return;

	draw_box_with_title(box_y, box_x, box_h, box_w, "I luften", 0);
	attron(COLOR_PAIR(CP_MAIN_BG));
	for (int r = 1; r < box_h - 1; ++r) {
		mvhline(box_y + r, box_x + 1, ' ', box_w - 2);
	}
	attroff(COLOR_PAIR(CP_MAIN_BG));

	row = box_y + 1;
	attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	utf8_pad_or_clip(cell, sizeof(cell), "OP", op_w, 0);
	mvprintw(row, box_x + 1, "%s", cell);
	utf8_pad_or_clip(cell, sizeof(cell), "Band", band_w, 0);
	mvprintw(row, box_x + 2 + op_w, "%s", cell);
	attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	row++;

	if (n == 0) {
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(row, box_x + 1, "inga");
		attroff(COLOR_PAIR(CP_LABEL));
	} else {
		for (int i = 0; i < shown; ++i) {
			const NetSyncPeerInfo *p = &ns.peers[order[i]];
			const char *op = p->op_call[0] ? p->op_call : "-";
			int attr = p->is_coordinator ? A_BOLD : 0;

			if (p->band[0] != '\0') {
				format_band_display(p->band, band_dsp, sizeof(band_dsp));
			} else {
				band_dsp[0] = '\0';
			}
			utf8_pad_or_clip(cell, sizeof(cell), op, op_w, 0);
			attron(COLOR_PAIR(CP_LOG_ROW) | attr);
			mvprintw(row, box_x + 1, "%s", cell);
			attroff(COLOR_PAIR(CP_LOG_ROW) | attr);
			utf8_pad_or_clip(cell, sizeof(cell), band_dsp[0] ? band_dsp : "-", band_w, 0);
			attron(COLOR_PAIR(CP_LOG_ROW));
			mvprintw(row, box_x + 2 + op_w, "%s", cell);
			attroff(COLOR_PAIR(CP_LOG_ROW));
			row++;
		}
		if (extra > 0) {
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(row, box_x + 1, "+%d", extra);
			attroff(COLOR_PAIR(CP_LABEL));
		}
	}

	g_main_hb.peer_inset.y1 = box_y;
	g_main_hb.peer_inset.y2 = box_y + box_h - 1;
	g_main_hb.peer_inset.x1 = box_x;
	g_main_hb.peer_inset.x2 = box_x + box_w - 1;
}

/**
 * @brief Ritar hela programmets huvudfönster inklusive inmatningssektion, loggtabell,
 * rymdvädersruta (vid LINES >= 25), statusrad och F-tangentrad.
 */
void draw_main_screen(const MainScreenView *view, int *cur_y, int *cur_x)
{
	if (!view || !view->qso) return;

	const StationSettings *st = view->st;
	const QSO *qso = view->qso;
	FocusMode focus_mode = view->focus_mode;
	int active_field = view->active_field;
	int band_selecting = view->band_selecting;
	int field_cursor_pos = view->field_cursor_pos;
	int time_frozen = view->time_frozen;
	int editing_index = view->editing_index;
	QSOList *log_list = view->log_list;
	int selected_log_pos = view->selected_log_pos;
	int *log_scroll_offset = view->log_scroll_offset;
	const char *search_filter = view->search_filter;
	const char *status_msg = view->status_msg;
	const char *qrb_str = view->qrb_str;
	const char *quj_str = view->quj_str;
	int selected_cluster_pos = view->selected_cluster_pos;
	int *cluster_scroll_offset = view->cluster_scroll_offset;

	erase();
	reset_main_hitboxes();

	if (COLS < MIN_COLS || LINES < MIN_LINES) {
		mvprintw(LINES / 2, 2, "Fönstret är för litet (%dx%d). Minsta storlek är %dx%d.",
			 COLS, LINES, MIN_COLS, MIN_LINES);
		refresh();
		return;
	}

	draw_top_bar_ex(st, view->display_mode, view->ring_mode);

	/* DX-KLUSTER PÅ VÄNSTER SIDA (döljs helt i Display Mode; annars om aktiverat och COLS >= 74) */
	int cluster_visible = (!view->display_mode && st != NULL && st->show_cluster && COLS >= 74);
	int cluster_w = cluster_visible ? 14 : 0;
	int main_x = cluster_w;
	int main_w = COLS - main_x;

	if (cluster_visible) {
		int cluster_h = LINES - 1 - TUI_MAIN_FKEY_ROWS;
		g_main_hb.cluster_visible = 1;
		g_main_hb.cluster_box.y1 = 1;
		g_main_hb.cluster_box.y2 = 1 + cluster_h - 1;
		g_main_hb.cluster_box.x1 = 0;
		g_main_hb.cluster_box.x2 = cluster_w - 1;
		g_main_hb.cluster_title.y = 1;
		g_main_hb.cluster_title.x1 = 0;
		g_main_hb.cluster_title.x2 = cluster_w - 1;
		draw_cluster_box_impl(1, 0, cluster_h, cluster_w, qso->band, st->cluster_band_filter,
				      log_list, (focus_mode == FOCUS_CLUSTER),
				      selected_cluster_pos, cluster_scroll_offset, view->contest);
	}

	/* Om Contest Mode är aktivt på databasen: rita Contest-vyn */
	if (view->contest && view->contest->enabled) {
		draw_contest_main_screen(view, main_x, main_w, cur_y, cur_x);
		return;
	}

	/* RITA STATISTIKRUTAN OVANFÖR INMATNINGSRUTAN (i Display Mode alltid från LINES >= 24) */
	int stat_h = view->display_mode
		     ? ((LINES >= 24) ? 4 : 0)
		     : ((st != NULL && st->show_stats && LINES >= 30) ? 4 : 0);
	if (stat_h > 0) {
		draw_stats_box(1, main_x, main_w, log_list);
	}

	/* RITA INMATNINGSSEKTIONEN (döljs helt i Display Mode) */
	int input_top = 1 + stat_h;
	int smeter_rows = view->display_mode ? 0 : tui_smeter_extra_rows(st, 0);
	int input_h = view->display_mode ? 0 : (6 + smeter_rows);
	if (!view->display_mode) {
	draw_box_with_title(input_top, main_x, input_h, main_w, "QSO-inmatning", (focus_mode == FOCUS_INPUT));

	int badge_w = 13;
	if (editing_index >= 0) {
		char edit_tag[48];
		snprintf(edit_tag, sizeof(edit_tag), "[REDIGERAR QSO #%d]", editing_index + 1);
		badge_w = utf8_display_width(edit_tag) + 3;
		attron(COLOR_PAIR(CP_EDIT_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - badge_w, "%s", edit_tag);
		attroff(COLOR_PAIR(CP_EDIT_BADGE) | A_BOLD);
	} else if (time_frozen > 0) {
		attron(COLOR_PAIR(CP_FROZEN_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - 13, "[TID FRYST]");
		attroff(COLOR_PAIR(CP_FROZEN_BADGE) | A_BOLD);
	} else {
		attron(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
		mvprintw(input_top, main_x + main_w - 13, "[LIVE UTC]");
		attroff(COLOR_PAIR(CP_LIVE_BADGE) | A_BOLD);
	}
	g_main_hb.valid = 1;
	g_main_hb.input_box.y1 = input_top;
	g_main_hb.input_box.y2 = input_top + input_h - 1;
	g_main_hb.input_box.x1 = main_x;
	g_main_hb.input_box.x2 = main_x + main_w - 1;
	g_main_hb.clock_badge.y = input_top;
	g_main_hb.clock_badge.x1 = main_x + main_w - badge_w;
	g_main_hb.clock_badge.x2 = main_x + main_w - 2;

	/* Statusmeddelande i fönsterlisten: tre tecken till höger om "QSO-inmatning" */
	if (status_msg != NULL && status_msg[0] != '\0') {
		int stat_col = main_x + 19;
		int badge_col = main_x + main_w - badge_w;
		int max_msg = badge_col - stat_col - 2;
		if (max_msg > 0) {
			int is_err = (strstr(status_msg, "Fel:") != NULL ||
				      strstr(status_msg, "VARNING") != NULL ||
				      strstr(status_msg, "Blockerat") != NULL ||
				      strstr(status_msg, "blockerat") != NULL);
			int color = is_err ? CP_STATUS_WARN : CP_STATUS_OK;
			char msg_clip[256];
			utf8_pad_or_clip(msg_clip, sizeof(msg_clip), status_msg, max_msg, 0);
			trim_str(msg_clip);
			attron(COLOR_PAIR(color) | A_BOLD);
			mvprintw(input_top, stat_col, " %s ", msg_clip);
			attroff(COLOR_PAIR(color) | A_BOLD);
		}
	}

	/* Kolumnpositioner för kolon i inmatningsfält */
	int c1 = main_x + 9;
	int c2 = main_x + ((main_w >= 95) ? 33 : (main_w >= 85 ? 31 : (main_w >= 74 ? 29 : 27)));
	int c3 = main_x + ((main_w >= 95) ? 51 : (main_w >= 85 ? 49 : (main_w >= 74 ? 45 : 41)));
	int c4 = main_x + ((main_w >= 95) ? 65 : (main_w >= 85 ? 63 : (main_w >= 74 ? 59 : 53)));

	int c4_avail = (main_x + main_w - 1) - (c4 + 2);
	int form_w_name = (main_w >= 88) ? 14 : c4_avail;
	if (form_w_name > c4_avail) form_w_name = c4_avail;
	if (form_w_name > 16) form_w_name = 16;

	int form_w_qth = form_w_name;
	int form_w_dxcc = (main_w >= 95) ? 14 : (main_w >= 85 ? 12 : (main_w >= 74 ? 10 : 8));

	/* Rad 1 (y = 6): Signal, RST T, RST R, Namn */
	draw_field_aligned(input_top + 1, c1, "Signal", qso->call,     10,          (focus_mode == FOCUS_INPUT && active_field == FLD_CALL), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 1, c2, "RST T",  qso->rst_sent,  6,          (focus_mode == FOCUS_INPUT && active_field == FLD_RSTS), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 1, c3, "RST R",  qso->rst_rcvd,  6,          (focus_mode == FOCUS_INPUT && active_field == FLD_RSTR), field_cursor_pos, cur_y, cur_x);
	if (form_w_name >= 1) {
		draw_field_aligned(input_top + 1, c4, "Namn",   qso->name,     form_w_name, (focus_mode == FOCUS_INPUT && active_field == FLD_NAME), field_cursor_pos, cur_y, cur_x);
	}

	/* Rad 2 (y = 7): DXCC, Lokator, QRB, QTH */
	draw_field_aligned(input_top + 2, c1, "DXCC",    qso->dxcc,       form_w_dxcc, (focus_mode == FOCUS_INPUT && active_field == FLD_DXCC), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 2, c2, "Lokator", qso->gridsquare, 6,           (focus_mode == FOCUS_INPUT && active_field == FLD_GRID), field_cursor_pos, cur_y, cur_x);

	/* QRB mellan Lokator och QTH på rad 2 */
	int has_qrb = (qrb_str != NULL && qrb_str[0] != '\0' && strcmp(qrb_str, "-") != 0);
	const char *qrb_val = has_qrb ? qrb_str : "-";
	int lbl_qrb_x = c3 - 3; /* "QRB" är 3 tecken */
	attron(COLOR_PAIR(CP_LABEL));
	mvprintw(input_top + 2, lbl_qrb_x, "QRB:");
	attroff(COLOR_PAIR(CP_LABEL));
	int qrb_max_w = (c4 - 4) - (c3 + 2);
	if (qrb_max_w > 8) qrb_max_w = 8;
	if (qrb_max_w < 1) qrb_max_w = 1;
	int qrb_color = has_qrb ? CP_STATUS_OK : CP_FIELD_INACTIVE;
	attron(COLOR_PAIR(qrb_color) | (has_qrb ? A_BOLD : 0));
	mvprintw(input_top + 2, c3 + 2, "%-*.*s", qrb_max_w, qrb_max_w, qrb_val);
	attroff(COLOR_PAIR(qrb_color) | (has_qrb ? A_BOLD : 0));

	if (form_w_qth >= 1) {
		draw_field_aligned(input_top + 2, c4, "QTH",     qso->qth,        form_w_qth,  (focus_mode == FOCUS_INPUT && active_field == FLD_QTH),  field_cursor_pos, cur_y, cur_x);
	}

	/* Rad 3 (y = 8): Frekvens, Band, Mode, QUJ */
	draw_field_aligned(input_top + 3, c1, "Frekvens", qso->freq, 10, (focus_mode == FOCUS_INPUT && active_field == FLD_FREQ), field_cursor_pos, cur_y, cur_x);
	draw_band_selector_aligned(input_top + 3, c2, qso->band, (focus_mode == FOCUS_INPUT && active_field == FLD_BAND), band_selecting, cur_y, cur_x);
	draw_field_aligned(input_top + 3, c3, "Mode",     qso->mode,  6, (focus_mode == FOCUS_INPUT && active_field == FLD_MODE), field_cursor_pos, cur_y, cur_x);

	/* QUJ till höger om Mode på rad 3 */
	if (c4_avail >= 1) {
		int has_quj = (quj_str != NULL && quj_str[0] != '\0' && strcmp(quj_str, "-") != 0);
		const char *quj_val = has_quj ? quj_str : "-";
		int lbl_quj_x = c4 - 3; /* "QUJ" är 3 tecken */
		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(input_top + 3, lbl_quj_x, "QUJ:");
		attroff(COLOR_PAIR(CP_LABEL));
		int quj_w = (c4_avail < 8) ? c4_avail : 8;
		char quj_clip[32];
		utf8_pad_or_clip(quj_clip, sizeof(quj_clip), quj_val, quj_w, 0);
		int quj_color = has_quj ? CP_STATUS_OK : CP_FIELD_INACTIVE;
		attron(COLOR_PAIR(quj_color) | (has_quj ? A_BOLD : 0));
		mvprintw(input_top + 3, c4 + 2, "%s", quj_clip);
		attroff(COLOR_PAIR(quj_color) | (has_quj ? A_BOLD : 0));
	}

	/* Rad 4 (y = 9): Datum, UTC, Notering */
	int comm_right_limit = main_x + main_w - 2;
	int comm_w = comm_right_limit - (c3 + 2) + 1;
	if (comm_w < 5) comm_w = 5;
	const char *lbl_not = (main_w >= 88) ? "Notering" : "Not";
	draw_field_aligned(input_top + 4, c1, "Datum",    qso->date,     10,     (focus_mode == FOCUS_INPUT && active_field == FLD_DATE), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 4, c2, "UTC",      qso->time_utc,  6,     (focus_mode == FOCUS_INPUT && active_field == FLD_TIME), field_cursor_pos, cur_y, cur_x);
	draw_field_aligned(input_top + 4, c3, lbl_not,    qso->comment,  comm_w, (focus_mode == FOCUS_INPUT && active_field == FLD_COMM), field_cursor_pos, cur_y, cur_x);

	/* Dynamisk S-meter / TX-effektmätare (vänsterställd under fälten) */
	if (smeter_rows > 0) {
		RigSnapshot rsnap;
		rig_cat_get_snapshot(&rsnap);
		draw_smeter_widget(input_top + 5, main_x, main_w, &rsnap);
	}

	/* Registrera klickytor för samtliga 13 inmatningsfält (etikett + fält) */
	g_main_hb.fields[FLD_CALL] = (UiRect1D){ input_top + 1, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_RSTS] = (UiRect1D){ input_top + 1, c2 - 6,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_RSTR] = (UiRect1D){ input_top + 1, c3 - 6,     c3 + 1 + 6 };
	g_main_hb.fields[FLD_NAME] = (UiRect1D){ input_top + 1, c4 - 5,     c4 + 1 + form_w_name };
	g_main_hb.fields[FLD_DXCC] = (UiRect1D){ input_top + 2, main_x + 1, c1 + 1 + form_w_dxcc };
	g_main_hb.fields[FLD_GRID] = (UiRect1D){ input_top + 2, c2 - 8,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_QTH]  = (UiRect1D){ input_top + 2, c4 - 4,     c4 + 1 + form_w_qth };
	g_main_hb.fields[FLD_FREQ] = (UiRect1D){ input_top + 3, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_BAND] = (UiRect1D){ input_top + 3, c2 - 5,     c2 + 10 };
	g_main_hb.fields[FLD_MODE] = (UiRect1D){ input_top + 3, c3 - 5,     c3 + 1 + 6 };
	g_main_hb.fields[FLD_DATE] = (UiRect1D){ input_top + 4, main_x + 1, c1 + 1 + 10 };
	g_main_hb.fields[FLD_TIME] = (UiRect1D){ input_top + 4, c2 - 4,     c2 + 1 + 6 };
	g_main_hb.fields[FLD_COMM] = (UiRect1D){ input_top + 4, c3 - 9,     comm_right_limit };
	} else {
		g_main_hb.valid = 1;
	}

	/* RITA LOGGRADSKOMPONENTEN */
	int show_notes = (st == NULL || st->show_notes);
	int show_sw = view->display_mode ? 1 : (st == NULL || st->show_space_weather);
	int sw_reserved = (show_sw && LINES >= 25) ? 4 : 0;
	int log_top = input_top + input_h;
	int log_h = LINES - log_top - TUI_MAIN_FKEY_ROWS - sw_reserved;
	if (log_h < 3) log_h = 3;

	char log_title[128];
	const char *db_base = get_path_basename(LOG_FILE);
	if (search_filter != NULL && search_filter[0] != '\0') {
		snprintf(log_title, sizeof(log_title), "Tidigare QSO (%s) [Filter: %s]", db_base, search_filter);
	} else {
		snprintf(log_title, sizeof(log_title), "Tidigare QSO (%s)", db_base);
	}
	draw_box_with_title(log_top, main_x, log_h, main_w, log_title, (!view->display_mode && focus_mode == FOCUS_LOG));
	g_main_hb.log_box.y1 = log_top;
	g_main_hb.log_box.y2 = log_top + log_h - 1;
	g_main_hb.log_box.x1 = main_x;
	g_main_hb.log_box.x2 = main_x + main_w - 1;

	/* Kolumnrubriker och dynamisk layout */
	LogColumnLayout layout;
	calculate_log_column_layout(main_w, &layout);

	layout.col_ny   += main_x;
	if (layout.show_qso_num) layout.col_num += main_x;
	layout.col_date += main_x;
	layout.col_time += main_x;
	layout.col_call += main_x;
	layout.col_freq += main_x;
	layout.col_band += main_x;
	layout.col_mode += main_x;
	layout.col_rst  += main_x;
	if (layout.w_name > 0) layout.col_name += main_x;
	if (layout.w_qth > 0)  layout.col_qth += main_x;
	if (layout.w_qrb > 0)  layout.col_qrb += main_x;
	if (layout.w_quj > 0)  layout.col_quj += main_x;
	if (layout.w_loc > 0)  layout.col_loc += main_x;
	if (layout.w_dxcc > 0) layout.col_dxcc += main_x;
	if (layout.w_op > 0)   layout.col_op += main_x;

	int rst_draw_w = layout.w_rst;
	int max_rst_w = (main_x + main_w - 2) - layout.col_rst + 1;
	if (rst_draw_w > max_rst_w) rst_draw_w = max_rst_w;
	if (rst_draw_w < 0) rst_draw_w = 0;

	attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
	mvhline(log_top + 1, main_x + 1, ' ', main_w - 2);
	mvprintw(log_top + 1, layout.col_ny, "Ny");
	if (layout.show_qso_num) {
		mvprintw(log_top + 1, layout.col_num, "    #");
	}
	mvprintw(log_top + 1, layout.col_date, "YYMMDD");
	mvprintw(log_top + 1, layout.col_time, "HHMM");
	mvprintw(log_top + 1, layout.col_call, "Signal    ");
	mvprintw(log_top + 1, layout.col_freq, "%8s", "Frekv");
	mvprintw(log_top + 1, layout.col_band, "%6s", "Band");
	mvprintw(log_top + 1, layout.col_mode, "Mode");
	if (rst_draw_w > 0) {
		mvprintw(log_top + 1, layout.col_rst, "%-*.*s", rst_draw_w, rst_draw_w, "RST");
	}

	char h_buf[64];
	if (layout.w_name > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "Namn", layout.w_name, 0);
		mvprintw(log_top + 1, layout.col_name, "%s", h_buf);
	}
	if (layout.w_qth > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "QTH", layout.w_qth, 0);
		mvprintw(log_top + 1, layout.col_qth, "%s", h_buf);
	}
	if (layout.w_qrb > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "QRB", layout.w_qrb, 1);
		mvprintw(log_top + 1, layout.col_qrb, "%s", h_buf);
	}
	if (layout.w_quj > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "QUJ", layout.w_quj, 1);
		mvprintw(log_top + 1, layout.col_quj, "%s", h_buf);
	}
	if (layout.w_loc > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "Lokator", layout.w_loc, 0);
		mvprintw(log_top + 1, layout.col_loc, "%s", h_buf);
	}
	if (layout.w_dxcc > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "DXCC", layout.w_dxcc, 0);
		mvprintw(log_top + 1, layout.col_dxcc, "%s", h_buf);
	}
	if (layout.w_op > 0) {
		utf8_pad_or_clip(h_buf, sizeof(h_buf), "OP", layout.w_op, 0);
		mvprintw(log_top + 1, layout.col_op, "%s", h_buf);
	}

	attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);

	/* Bygg lista av filtrerade index */
	int max_entries = (int)log_list->count > 0 ? (int)log_list->count : 1;
	int *filtered_indices = malloc((size_t)max_entries * sizeof(int));
	int filtered_count = filtered_indices ? build_filtered_indices(log_list, search_filter, filtered_indices, max_entries) : 0;

	int log_avail_rows = log_h - 3;
	if (log_avail_rows < 1) log_avail_rows = 1;

	if (filtered_count <= 0) {
		*log_scroll_offset = 0;
		selected_log_pos = 0;
	} else {
		if (selected_log_pos < 0) selected_log_pos = 0;
		if (selected_log_pos >= filtered_count) selected_log_pos = filtered_count - 1;
		if (*log_scroll_offset < 0) *log_scroll_offset = 0;
		if (*log_scroll_offset >= filtered_count) *log_scroll_offset = filtered_count - 1;

		if (focus_mode == FOCUS_LOG) {
			if (selected_log_pos < *log_scroll_offset) {
				*log_scroll_offset = selected_log_pos;
			}
			/* Kontrollera att selected_log_pos ryms på skärmen från log_scroll_offset */
			while (*log_scroll_offset < selected_log_pos) {
				int lines = 0;
				for (int idx = *log_scroll_offset; idx <= selected_log_pos; ++idx) {
					lines++;
					int orig = filtered_indices[idx];
					if (show_notes && log_list->items[orig].comment[0] != '\0') {
						lines++;
					}
				}
				if (lines <= log_avail_rows) {
					break;
				}
				(*log_scroll_offset)++;
			}
		}
	}

	int64_t hl_now_ms = view->display_mode ? tui_now_ms() : 0;
	int cur_screen_row = 0;
	int f_idx = *log_scroll_offset;

	while (cur_screen_row < log_avail_rows && f_idx < filtered_count) {
		int row_y = log_top + 2 + cur_screen_row;
		if (row_y >= 0 && row_y < UI_MAX_HIT_ROWS) {
			g_main_hb.log_row_pos[row_y] = f_idx;
		}
		int actual_idx = filtered_indices[f_idx];
		const QSO *item = &log_list->items[actual_idx];

		int is_selected   = (!view->display_mode && focus_mode == FOCUS_LOG && f_idx == selected_log_pos);
		int is_marked     = (!view->display_mode && item->marked);
		int is_display_hl = (view->display_mode && display_highlight_is_active(view->display_highlights, item, hl_now_ms));

		int row_color;
		if (is_selected) {
			if (item->color == LOG_COLOR_GREEN)       row_color = CP_LOG_GREEN_SEL;
			else if (item->color == LOG_COLOR_YELLOW) row_color = CP_LOG_YELLOW_SEL;
			else if (item->color == LOG_COLOR_RED)    row_color = CP_LOG_RED_SEL;
			else row_color = CP_LOG_SELECTED;
		} else if (is_display_hl) {
			row_color = CP_LOG_GREEN;
		} else if (is_marked) {
			row_color = CP_LOG_MARKED;
		} else {
			if (item->color == LOG_COLOR_GREEN)       row_color = CP_LOG_GREEN;
			else if (item->color == LOG_COLOR_YELLOW) row_color = CP_LOG_YELLOW;
			else if (item->color == LOG_COLOR_RED)    row_color = CP_LOG_RED;
			else row_color = item->handled ? CP_LOG_ROW : CP_LOG_ROW_NEW;
		}
		int row_attr  = (is_selected || is_marked || is_display_hl || item->color != LOG_COLOR_NORMAL) ? A_BOLD : 0;

		attron(COLOR_PAIR(row_color) | row_attr);
		mvhline(row_y, main_x + 1, ' ', main_w - 2);

		char mark_char = is_display_hl ? '+' : (is_marked ? '*' : (is_selected ? '>' : ' '));
		mvprintw(row_y, main_x + 1, "%c", mark_char);
		if (layout.show_qso_num) {
			mvprintw(row_y, layout.col_num, "%5d", actual_idx + 1);
		}

		char d_str[16];
		format_date_yymmdd(item->date, d_str, sizeof(d_str));
		mvprintw(row_y, layout.col_date, "%-6s", d_str);

		char t_str[16];
		format_time_hhmm(item->time_utc, t_str, sizeof(t_str));
		mvprintw(row_y, layout.col_time, "%-4s", t_str);

		mvprintw(row_y, layout.col_call, "%-10.10s", item->call);
		char freq_dsp[16];
		format_freq_display(item->freq, freq_dsp, sizeof(freq_dsp));
		mvprintw(row_y, layout.col_freq, "%s", freq_dsp);

		char band_dsp[16];
		format_band_display(item->band, band_dsp, sizeof(band_dsp));
		mvprintw(row_y, layout.col_band, "%6.6s", band_dsp);

		mvprintw(row_y, layout.col_mode, "%-4.4s", item->mode);

		char rst_str[32];
		char cell_buf[128];
		if (rst_draw_w > 0) {
			format_rst_combined(item->rst_sent, item->rst_rcvd, rst_str, sizeof(rst_str));
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), rst_str, rst_draw_w, 0);
			mvprintw(row_y, layout.col_rst, "%s", cell_buf);
		}
		if (layout.w_name > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->name, layout.w_name, 0);
			mvprintw(row_y, layout.col_name, "%s", cell_buf);
		}
		if (layout.w_qth > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->qth, layout.w_qth, 0);
			mvprintw(row_y, layout.col_qth, "%s", cell_buf);
		}
		if (layout.w_qrb > 0) {
			if (item->distance[0] == '\0' || strcmp(item->distance, "-") == 0) {
				update_qso_qrb(st, (QSO *)item);
			}
			char qrb_dsp[16];
			format_qrb_display(item, qrb_dsp, sizeof(qrb_dsp));
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), qrb_dsp, layout.w_qrb, 1);
			mvprintw(row_y, layout.col_qrb, "%s", cell_buf);
		}
		if (layout.w_quj > 0) {
			char quj_dsp[16];
			format_quj_display(st, item, quj_dsp, sizeof(quj_dsp));
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), quj_dsp, layout.w_quj, 1);
			mvprintw(row_y, layout.col_quj, "%s", cell_buf);
		}
		if (layout.w_loc > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->gridsquare, layout.w_loc, 0);
			mvprintw(row_y, layout.col_loc, "%s", cell_buf);
		}
		if (layout.w_dxcc > 0) {
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), item->dxcc, layout.w_dxcc, 0);
			mvprintw(row_y, layout.col_dxcc, "%s", cell_buf);
		}
		if (layout.w_op > 0) {
			const char *op_d = qso_effective_operator(item, st);
			utf8_pad_or_clip(cell_buf, sizeof(cell_buf), op_d, layout.w_op, 0);
			mvprintw(row_y, layout.col_op, "%s", cell_buf);
		}

		attroff(COLOR_PAIR(row_color) | row_attr);

		/* Hanterad statusflagga: grön bock (✓) eller rött kryss (✗) */
		int flag_color;
		if (is_display_hl || (item->color == LOG_COLOR_GREEN && !is_marked)) {
			flag_color = item->handled ? CP_FLAG_HANDLED_GRN : CP_FLAG_NEW_GRN;
		} else if (item->color == LOG_COLOR_YELLOW && !is_marked) {
			flag_color = item->handled ? CP_FLAG_HANDLED_YEL : CP_FLAG_NEW_YEL;
		} else if (item->color == LOG_COLOR_RED && !is_marked) {
			flag_color = item->handled ? CP_FLAG_HANDLED_RED : CP_FLAG_NEW_RED;
		} else {
			flag_color = item->handled ?
				(is_selected ? CP_FLAG_HANDLED_SEL : (is_marked ? CP_FLAG_HANDLED_MRK : CP_FLAG_HANDLED)) :
			(is_selected ? CP_FLAG_NEW_SEL : (is_marked ? CP_FLAG_NEW_MRK : CP_FLAG_NEW));
		}

		attron(COLOR_PAIR(flag_color) | A_BOLD);
		mvprintw(row_y, layout.col_ny, item->handled ? " ✓" : " ✗");
		attroff(COLOR_PAIR(flag_color) | A_BOLD);

		if (is_selected) {
			*cur_y = row_y;
			*cur_x = main_x + 1;
		}

		cur_screen_row++;

		/* Om det finns en Notering och visning av noteringar är på och det finns plats kvar: visa den på raden under */
		if (show_notes && item->comment[0] != '\0' && cur_screen_row < log_avail_rows) {
			int note_y = log_top + 2 + cur_screen_row;
			if (note_y >= 0 && note_y < UI_MAX_HIT_ROWS) {
				g_main_hb.log_row_pos[note_y] = f_idx;
			}
			attron(COLOR_PAIR(row_color) | row_attr);
			mvhline(note_y, main_x + 1, ' ', main_w - 2);

			int note_col = layout.col_date;
			int max_note_w = main_w - (note_col - main_x + 12);
			if (max_note_w < 5) max_note_w = 5;

			char note_buf[512];
			utf8_pad_or_clip(note_buf, sizeof(note_buf), item->comment, max_note_w, 0);
			size_t nlen = strlen(note_buf);
			while (nlen > 0 && note_buf[nlen - 1] == ' ') {
				note_buf[--nlen] = '\0';
			}

			if (is_selected || is_marked || is_display_hl || item->color != LOG_COLOR_NORMAL || !item->handled) {
				mvprintw(note_y, note_col, "Notering: %s", note_buf);
				attroff(COLOR_PAIR(row_color) | row_attr);
			} else {
				attroff(COLOR_PAIR(row_color) | row_attr);
				attron(COLOR_PAIR(CP_LABEL));
				mvprintw(note_y, note_col, "Notering: ");
				attroff(COLOR_PAIR(CP_LABEL));
				attron(COLOR_PAIR(CP_LOG_ROW));
				printw("%s", note_buf);
				attroff(COLOR_PAIR(CP_LOG_ROW));
			}

			cur_screen_row++;
		}

		f_idx++;
	}

	/* Rensa eventuella resterande rader i loggrutan */
	while (cur_screen_row < log_avail_rows) {
		int clear_y = log_top + 2 + cur_screen_row;
		attron(COLOR_PAIR(CP_MAIN_BG));
		mvhline(clear_y, main_x + 1, ' ', main_w - 2);
		attroff(COLOR_PAIR(CP_MAIN_BG));
		cur_screen_row++;
	}
	if (filtered_indices) free(filtered_indices);

	if (view->display_mode) {
		draw_display_peer_inset(log_top, log_h, main_x, main_w);
	}

	/* RITA RYMDVÄDERSKOMPONENTEN (endast om show_sw och LINES >= 25) */
	if (show_sw && LINES >= 25) {
		int sw_top = log_top + log_h;
		draw_space_weather_box(sw_top, main_x, main_w);
	}

	/* RITA KONTEXTKÄNSLIG ENRADIG FUNKTIONSKNAPPSLIST ALLRA LÄNGST NED */
	UiKeyBarContext kb_ctx;
	tui_populate_main_keybar_context(&kb_ctx, view);
	tui_draw_keybar(&kb_ctx);

	curs_set((view->display_mode || band_selecting || focus_mode == FOCUS_CLUSTER) ? 0 : 1);
	move(*cur_y, *cur_x);
	refresh();
}


/**
 * @brief Visar och hanterar en sökdialog i fönstrets nederkant för att filtrera loggrader (F3).
 * @param st Min stations inställningar.
 * @param search_filter Sökfilterbuffer.
 * @param filter_sz Storlek på målbuffer.
 * @return 1 om sökningen bekräftades med Enter, 0 om den avbröts med Esc/F3.
 */
int run_search_bar(const StationSettings *st, char *search_filter, size_t filter_sz)
{
	(void)st;
	char buf[64];
	copy_str(buf, sizeof(buf), search_filter);
	int cursor_pos = utf8_display_width(buf);
	curs_set(1);
	timeout(-1);

	while (1) {
		int y = LINES - 2;
		const char *prompt = (COLS >= 76)
			? "Sök i loggen (signal/namn/QTH/band): "
			: "Sök i loggen: ";
		int prompt_len = 2 + utf8_display_width(prompt);

		attron(COLOR_PAIR(CP_TOPBAR) | A_BOLD);
		mvhline(y, 0, ' ', COLS);
		mvprintw(y, 2, "%s", prompt);

		attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		int field_w = COLS - prompt_len - 4;
		if (field_w > 34) field_w = 34;
		if (field_w < 5) field_w = 5;
		for (int i = 0; i < field_w; ++i) mvaddch(y, prompt_len + i, ' ');
		int sc = 0;
		if (cursor_pos >= field_w) sc = cursor_pos - field_w + 1;
		size_t sb = utf8_char_to_byte(buf, sc);
		size_t eb = utf8_char_to_byte(buf, sc + field_w);
		mvprintw(y, prompt_len, "%.*s", (int)(eb - sb), buf + sb);
		attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		attroff(COLOR_PAIR(CP_TOPBAR) | A_BOLD);

		UiKeyBarContext s_ctx;
		memset(&s_ctx, 0, sizeof(s_ctx));
		s_ctx.view = KEYBAR_VIEW_SEARCH;
		s_ctx.ctrl_pressed = tui_is_ctrl_pressed();
		tui_draw_keybar(&s_ctx);

		int cur_x_pos = prompt_len + (cursor_pos - sc);
		curs_set(1);
		move(y, cur_x_pos);
		refresh();

		wint_t wch = 0;
		int input_res = tui_poll_get_wch_keybar(&s_ctx, y, cur_x_pos, &wch);
		int ch = (input_res == ERR) ? ERR :
			 ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) continue;
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK &&
			    (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED))) {
				int fk = tui_hit_test_fkey_bar(mev.y, mev.x);
				if (fk != ERR) {
					ch = fk;
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			return 0;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal(NULL);
			if (tui_quit_requested()) return 0;
			/* Hjälpdialogen rensade skärmen med erase(): avsluta sökraden så huvudskärmen ritas om */
			return 0;
		} else if (ch == 27 || ch == KEY_F(3)) {
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
			trim_str(buf);
			copy_str(search_filter, filter_sz, buf);
			return 1;
		} else if (ch == KEY_LEFT) {
			if (cursor_pos > 0) cursor_pos--;
		} else if (ch == KEY_RIGHT) {
			int total_c = utf8_display_width(buf);
			if (cursor_pos < total_c) cursor_pos++;
		} else if (ch == KEY_HOME) {
			cursor_pos = 0;
		} else if (ch == KEY_END) {
			cursor_pos = utf8_display_width(buf);
		} else if (ch == KEY_BACKSPACE || ch == 127 || ch == '\b') {
			utf8_backspace_at(buf, &cursor_pos);
		} else if (ch == KEY_DC) {
			buf[0] = '\0';
			cursor_pos = 0;
		} else if (input_res == OK && wch >= 32 && wch != 127) {
			char u8[8];
			size_t u8_len = utf8_encode_wchar((wchar_t)wch, u8, sizeof(u8));
			utf8_insert_char_at(buf, sizeof(buf), &cursor_pos, u8, u8_len);
		}
	}
}

/**
 * @brief Visar och kör den interaktiva rullgardinsmenyn (drop-down) för bandval.
 *
 * Placeras direkt under bandfältet (rad band_row + 1). Användaren kan navigera
 * med piltangenter upp/ned, PgUp/PgDn, Home/End eller siffror. Enter eller Mellanslag
 * bekräftar valet. Esc avbryter utan att ändra aktuellt band eller rensa formuläret.
 * Tab / Shift-Tab bekräftar och indikerar fältflytt.
 *
 * @return 0 vid avbryt (Esc), 1 vid val (Enter/Mellanslag), 2 vid Tab, 3 vid Shift-Tab.
 */
int run_band_dropdown(StationSettings *st, QSO *qso,
		      FocusMode focus_mode, int active_field,
		      int field_cursor_pos, int *time_frozen, int editing_index,
		      QSOList *log_list, int selected_log_pos, int *log_scroll_offset,
		      const char *search_filter, char *status_msg, size_t status_sz,
		      const char *qrb_str, const char *quj_str, int band_row, int colon_col,
		      const ContestState *contest, const char *contest_sent,
		      const char *contest_rcvd)
{
	(void)time_frozen;
	int cur_idx = find_band_index(qso->band);
	if (cur_idx < 0) cur_idx = 0;
	int sel_idx = cur_idx;

	int list_w = 14;
	int pop_x = colon_col;
	if (pop_x + list_w >= COLS) {
		pop_x = COLS - list_w - 1;
	}
	if (pop_x < 1) pop_x = 1;

	int pop_y = band_row + 1;
	int avail_h = (LINES - TUI_MAIN_FKEY_ROWS) - pop_y;
	int visible_items = BAND_OPTION_COUNT;
	if (visible_items + 2 > avail_h) {
		visible_items = avail_h - 2;
		if (visible_items < 4) visible_items = 4;
	}
	int list_h = visible_items + 2;

	int scroll_offset = 0;
	int need_full_redraw = 1;
	int need_popup_redraw = 1;
	int last_ctrl = tui_is_ctrl_pressed();

	curs_set(0);

	while (1) {
		if (sel_idx < scroll_offset) {
			scroll_offset = sel_idx;
		} else if (sel_idx >= scroll_offset + visible_items) {
			scroll_offset = sel_idx - visible_items + 1;
		}
		if (scroll_offset < 0) scroll_offset = 0;
		if (scroll_offset + visible_items > BAND_OPTION_COUNT) {
			scroll_offset = BAND_OPTION_COUNT - visible_items;
			if (scroll_offset < 0) scroll_offset = 0;
		}

		MainScreenView mv = {
			.st = st,
			.qso = qso,
			.focus_mode = focus_mode,
			.active_field = active_field,
			.band_selecting = 1,
			.field_cursor_pos = field_cursor_pos,
			.time_frozen = *time_frozen,
			.editing_index = editing_index,
			.log_list = log_list,
			.selected_log_pos = selected_log_pos,
			.log_scroll_offset = log_scroll_offset,
			.search_filter = search_filter,
			.status_msg = status_msg,
			.qrb_str = qrb_str,
			.quj_str = quj_str,
			.selected_cluster_pos = 0,
			.cluster_scroll_offset = NULL,
			.contest = contest,
			.contest_sent = contest_sent,
			.contest_rcvd = contest_rcvd,
			.ring_mode = s_ring_mode,
			.ctrl_pressed = last_ctrl
		};

		if (need_full_redraw) {
			int cur_y = 0, cur_x = 0;
			draw_main_screen(&mv, &cur_y, &cur_x);
			need_full_redraw = 0;
			need_popup_redraw = 1;
		}

		if (need_popup_redraw) {
			/* Rita popup-ram */
			draw_box_with_title(pop_y, pop_x, list_h, list_w, "Band", 1);

			/* Rita rullningsindikatorer i ramen om listan är beskuren */
			if (scroll_offset > 0) {
				mvprintw(pop_y, pop_x + list_w - 2, "^");
			}
			if (scroll_offset + visible_items < BAND_OPTION_COUNT) {
				mvprintw(pop_y + list_h - 1, pop_x + list_w - 2, "v");
			}

			/* Rita alternativen */
			for (int i = 0; i < visible_items; ++i) {
				int item_idx = scroll_offset + i;
				if (item_idx >= BAND_OPTION_COUNT) break;
				int r = pop_y + 1 + i;
				int is_sel = (item_idx == sel_idx);

				if (is_sel) {
					attron(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
					mvprintw(r, pop_x + 1, " > %-6s < ", BAND_OPTIONS[item_idx]);
					attroff(COLOR_PAIR(CP_LOG_SELECTED) | A_BOLD);
				} else {
					attron(COLOR_PAIR(CP_FIELD_INACTIVE));
					mvprintw(r, pop_x + 1, "   %-6s   ", BAND_OPTIONS[item_idx]);
					attroff(COLOR_PAIR(CP_FIELD_INACTIVE));
				}
			}

			refresh();
			need_popup_redraw = 0;
		}

		wint_t wch = 0;
		int tmo = tui_has_live_ctrl_detector() ? 50 : 250;
		int input_res = tui_poll_get_wch(tmo, &wch);
		int ch = (input_res == ERR) ? ERR :
			 ((input_res == KEY_CODE_YES || wch < 256) ? (int)wch : -2);
		if (ch == ERR) {
			int cur_ctrl = tui_is_ctrl_pressed();
			if (cur_ctrl != last_ctrl) {
				last_ctrl = cur_ctrl;
				mv.ctrl_pressed = cur_ctrl;
				UiKeyBarContext kb_ctx;
				tui_populate_main_keybar_context(&kb_ctx, &mv);
				tui_draw_keybar(&kb_ctx);
			}
			draw_top_bar(st);
			refresh();
			continue;
		}
		if (ch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK) {
				if (mev.bstate & BUTTON4_PRESSED) {
					ch = KEY_UP;
				}
#ifdef BUTTON5_PRESSED
				else if (mev.bstate & BUTTON5_PRESSED) {
					ch = KEY_DOWN;
				}
#endif
				else if (mev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED | BUTTON1_PRESSED)) {
					if (mev.y >= pop_y + 1 && mev.y < pop_y + 1 + visible_items &&
					    mev.x >= pop_x && mev.x < pop_x + list_w) {
						int idx = scroll_offset + (mev.y - (pop_y + 1));
						if (idx >= 0 && idx < BAND_OPTION_COUNT) {
							sel_idx = idx;
							ch = '\n';
						} else {
							continue;
						}
					} else {
						ch = 27; /* Klick utanför stänger dropdownen */
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (ch == KEY_F(10) || ch == 17) {
			tui_request_quit();
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(12)) {
			tui_request_settings();
			curs_set(1);
			return 0;
		} else if (ch == KEY_F(9)) {
			run_help_modal(st);
			if (tui_quit_requested()) {
				curs_set(1);
				return 0;
			}
			need_full_redraw = 1;
			continue;
		} else if (ch == KEY_RESIZE) {
			pop_x = colon_col;
			if (pop_x + list_w >= COLS) {
				pop_x = COLS - list_w - 1;
			}
			if (pop_x < 1) pop_x = 1;
			avail_h = (LINES - TUI_MAIN_FKEY_ROWS) - pop_y;
			visible_items = BAND_OPTION_COUNT;
			if (visible_items + 2 > avail_h) {
				visible_items = avail_h - 2;
				if (visible_items < 4) visible_items = 4;
			}
			list_h = visible_items + 2;
			need_full_redraw = 1;
			continue;
		}

		if (ch == 27) {
			/* Avbryt bandval utan att ändra något */
			copy_str(status_msg, status_sz, "Bandval avbrutet.");
			curs_set(1);
			return 0;
		} else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER || ch == ' ') {
			/* Bekräfta val (bandbyte fryser inte UTC-klockan och räknas inte som påbörjat QSO) */
			set_band_choice(qso, st, sel_idx);
			snprintf(status_msg, status_sz, "Band valt: %s (%s MHz)", qso->band, qso->freq);
			curs_set(1);
			return 1;
		} else if (ch == '\t') {
			/* Bekräfta och gå framåt */
			set_band_choice(qso, st, sel_idx);
			snprintf(status_msg, status_sz, "Band valt: %s (%s MHz)", qso->band, qso->freq);
			curs_set(1);
			return 2;
		} else if (ch == KEY_BTAB) {
			/* Bekräfta och gå bakåt */
			set_band_choice(qso, st, sel_idx);
			snprintf(status_msg, status_sz, "Band valt: %s (%s MHz)", qso->band, qso->freq);
			curs_set(1);
			return 3;
		} else if (ch == KEY_UP || ch == 'k') {
			sel_idx = (sel_idx - 1 + BAND_OPTION_COUNT) % BAND_OPTION_COUNT;
			need_popup_redraw = 1;
		} else if (ch == KEY_DOWN || ch == 'j') {
			sel_idx = (sel_idx + 1) % BAND_OPTION_COUNT;
			need_popup_redraw = 1;
		} else if (ch == KEY_PPAGE) {
			sel_idx -= visible_items;
			if (sel_idx < 0) sel_idx = 0;
			need_popup_redraw = 1;
		} else if (ch == KEY_NPAGE) {
			sel_idx += visible_items;
			if (sel_idx >= BAND_OPTION_COUNT) sel_idx = BAND_OPTION_COUNT - 1;
			need_popup_redraw = 1;
		} else if (ch == KEY_HOME) {
			sel_idx = 0;
			need_popup_redraw = 1;
		} else if (ch == KEY_END) {
			sel_idx = BAND_OPTION_COUNT - 1;
			need_popup_redraw = 1;
		} else if (ch >= '0' && ch <= '9') {
			for (int b = 0; b < BAND_OPTION_COUNT; ++b) {
				if (BAND_OPTIONS[b][0] == (char)ch) {
					sel_idx = b;
					need_popup_redraw = 1;
					break;
				}
			}
		}
	}
}

/**
 * @brief Returnerar pekare till motsvarande strängfält i QSO-strukturen för ett fältindex.
 */
char *get_qso_field_ptr(QSO *qso, int idx, size_t *max_len)
{
	if (qso == NULL) return NULL;
	switch (idx) {
	case FLD_CALL: if (max_len) *max_len = sizeof(qso->call);       return qso->call;
	case FLD_NAME: if (max_len) *max_len = sizeof(qso->name);       return qso->name;
	case FLD_RSTS: if (max_len) *max_len = sizeof(qso->rst_sent);   return qso->rst_sent;
	case FLD_RSTR: if (max_len) *max_len = sizeof(qso->rst_rcvd);   return qso->rst_rcvd;
	case FLD_QTH:  if (max_len) *max_len = sizeof(qso->qth);        return qso->qth;
	case FLD_GRID: if (max_len) *max_len = sizeof(qso->gridsquare); return qso->gridsquare;
	case FLD_DXCC: if (max_len) *max_len = sizeof(qso->dxcc);       return qso->dxcc;
	case FLD_DATE: if (max_len) *max_len = sizeof(qso->date);       return qso->date;
	case FLD_TIME: if (max_len) *max_len = sizeof(qso->time_utc);   return qso->time_utc;
	case FLD_FREQ: if (max_len) *max_len = sizeof(qso->freq);       return qso->freq;
	case FLD_BAND: if (max_len) *max_len = sizeof(qso->band);       return qso->band;
	case FLD_MODE: if (max_len) *max_len = sizeof(qso->mode);       return qso->mode;
	case FLD_COMM: if (max_len) *max_len = sizeof(qso->comment);    return qso->comment;
	default:       if (max_len) *max_len = 0; return NULL;
	}
}

/**
 * @brief Flyttar markören till slutet av ett textfält.
 */
void sync_cursor_to_field_end(QSO *qso, int active_field, int *cursor_pos)
{
	if (cursor_pos == NULL) return;
	char *p = get_qso_field_ptr(qso, active_field, NULL);
	*cursor_pos = (p != NULL) ? utf8_display_width(p) : 0;
}

/**
 * @brief Returnerar standardkolumn (0..3) för vertikal piltangentsnavigering.
 */
int field_default_col(int fld)
{
	switch (fld) {
	case FLD_CALL: case FLD_DXCC: case FLD_FREQ: case FLD_DATE: return 0;
	case FLD_RSTS: case FLD_GRID: case FLD_BAND: case FLD_TIME: return 1;
	case FLD_RSTR:                case FLD_MODE:                return 2;
	case FLD_NAME: case FLD_QTH:                                return 3;
	case FLD_COMM:                                              return 2;
	default: return 0;
	}
}

/**
 * @brief Returnerar radindex (0..3) i inmatningsformuläret för ett givet fält.
 */
int field_row_index(int fld)
{
	switch (fld) {
	case FLD_CALL: case FLD_RSTS: case FLD_RSTR: case FLD_NAME: return 0;
	case FLD_DXCC: case FLD_GRID: case FLD_QTH:                 return 1;
	case FLD_FREQ: case FLD_BAND: case FLD_MODE:                return 2;
	case FLD_DATE: case FLD_TIME: case FLD_COMM:                return 3;
	default: return 0;
	}
}

/**
 * @brief Stegar aktivt fält uppåt (-1) eller nedåt (+1) baserat på kolumnprioritet.
 */
int step_field_vertical(int current_field, int dir, int pref_col)
{
	static const int grid[4][4] = {
		{ FLD_CALL, FLD_RSTS, FLD_RSTR, FLD_NAME },
		{ FLD_DXCC, FLD_GRID, FLD_QTH,  FLD_QTH  },
		{ FLD_FREQ, FLD_BAND, FLD_MODE, FLD_MODE },
		{ FLD_DATE, FLD_TIME, FLD_COMM, FLD_COMM }
	};
	int r = field_row_index(current_field);
	int nr = (r + dir + 4) % 4;
	int c = pref_col;
	if (c < 0) c = 0;
	if (c > 3) c = 3;
	return grid[nr][c];
}

/**
 * @brief Återställer formuläret inför inmatning av ett nytt QSO.
 * Fyller i senast använda frekvens, band, mode och sätter klockan i live-läge.
 */
void reset_qso_form(QSO *qso, const StationSettings *st, int *time_frozen, int *active_field,
		    int *field_cursor_pos, int *editing_index, char *last_lookup_call,
		    char *current_qrb, char *current_quj)
{
	memset(qso, 0, sizeof(*qso));
	if (st != NULL) {
		copy_str(qso->band, sizeof(qso->band), st->last_band);
		copy_str(qso->freq, sizeof(qso->freq), st->last_freq);
		copy_str(qso->mode, sizeof(qso->mode), st->last_mode);
		if (st->auto_rst_59) {
			const char *def_rst = (strcmp(qso->mode, "CW") == 0) ? "599" : "59";
			copy_str(qso->rst_sent, sizeof(qso->rst_sent), def_rst);
			copy_str(qso->rst_rcvd, sizeof(qso->rst_rcvd), def_rst);
		}
	}
	*time_frozen = 0;
	*active_field = FLD_CALL;
	*field_cursor_pos = 0;
	*editing_index = -1;
	if (last_lookup_call) last_lookup_call[0] = '\0';
	if (current_qrb) copy_str(current_qrb, 32, "-");
	if (current_quj) copy_str(current_quj, 32, "-");

	get_utc_strings(qso->date, sizeof(qso->date),
			qso->time_utc, sizeof(qso->time_utc),
			NULL, 0);
}

/**
 * @brief Öppnar snabbmodal för byte av aktiv operatörssignal (Ctrl+P / klick i topplisten).
 */
int run_operator_switch_modal(StationSettings *st, const QSOList *log_list,
			      char *status_msg, size_t status_sz)
{
	if (st == NULL) return 0;

	/* Samla unika tidigare operatörer från loggen (nyast först) + stationssignal */
	char ops[32][32];
	int op_counts[32];
	int op_cnt = 0;

	if (st->call[0] != '\0') {
		copy_upper_str(ops[op_cnt], sizeof(ops[0]), st->call);
		trim_str(ops[op_cnt]);
		op_counts[op_cnt] = 0;
		if (ops[op_cnt][0] != '\0') op_cnt++;
	}
	if (st->operator_call[0] != '\0') {
		char cur_op[32];
		copy_upper_str(cur_op, sizeof(cur_op), st->operator_call);
		trim_str(cur_op);
		int exists = 0;
		for (int i = 0; i < op_cnt; ++i) {
			if (strcmp(ops[i], cur_op) == 0) { exists = 1; break; }
		}
		if (!exists && cur_op[0] != '\0' && op_cnt < 32) {
			copy_str(ops[op_cnt], sizeof(ops[0]), cur_op);
			op_counts[op_cnt] = 0;
			op_cnt++;
		}
	}
	if (log_list != NULL) {
		for (size_t i = log_list->count; i > 0; --i) {
			const char *o = qso_effective_operator(&log_list->items[i - 1], st);
			if (o[0] == '\0') continue;
			char up[32];
			copy_upper_str(up, sizeof(up), o);
			trim_str(up);
			if (up[0] == '\0') continue;
			int idx = -1;
			for (int j = 0; j < op_cnt; ++j) {
				if (strcmp(ops[j], up) == 0) { idx = j; break; }
			}
			if (idx >= 0) {
				op_counts[idx]++;
			} else if (op_cnt < 32) {
				copy_str(ops[op_cnt], sizeof(ops[0]), up);
				op_counts[op_cnt] = 1;
				op_cnt++;
			}
		}
	}

	char input[32];
	copy_upper_str(input, sizeof(input), station_effective_operator(st));
	trim_str(input);
	int cursor = utf8_display_width(input);
	int sel = -1;
	int scroll = 0;

	while (1) {
		int list_rows = (op_cnt > 8) ? 8 : op_cnt;
		int win_w = 54;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 36) win_w = 36;
		int win_h = 9 + (list_rows > 0 ? list_rows + 1 : 0);
		if (win_h > LINES - 2) {
			list_rows = LINES - 12;
			if (list_rows < 0) list_rows = 0;
			win_h = 9 + (list_rows > 0 ? list_rows + 1 : 0);
		}
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, "Byt aktiv operatör (OP)", 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 1, left_x + 2, "Station: ");
		attroff(COLOR_PAIR(CP_LABEL));
		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(top_y + 1, left_x + 11, "%s", st->call[0] ? st->call : "-");
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 3, left_x + 2, "Operatör:");
		attroff(COLOR_PAIR(CP_LABEL));

		int fld_x = left_x + 12;
		int fld_w = win_w - 15;
		if (fld_w > 24) fld_w = 24;
		if (fld_w < 10) fld_w = 10;
		attron(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);
		mvhline(top_y + 3, fld_x, ' ', fld_w);
		mvprintw(top_y + 3, fld_x, "%-*.*s", fld_w, fld_w, input);
		attroff(COLOR_PAIR(CP_FIELD_ACTIVE) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 4, left_x + 2, "(Tomt = använd stationssignal %s)", st->call[0] ? st->call : "");
		attroff(COLOR_PAIR(CP_LABEL));

		int list_y = top_y + 6;
		if (list_rows > 0) {
			attron(COLOR_PAIR(CP_TITLE) | A_BOLD);
			mvprintw(list_y - 1, left_x + 2, "Tidigare operatörer (Upp/Ned):");
			attroff(COLOR_PAIR(CP_TITLE) | A_BOLD);

			if (sel >= 0 && sel < scroll) scroll = sel;
			if (sel >= scroll + list_rows) scroll = sel - list_rows + 1;
			if (scroll < 0) scroll = 0;

			for (int i = 0; i < list_rows && (scroll + i) < op_cnt; ++i) {
				int idx = scroll + i;
				int is_s = (idx == sel);
				attron(COLOR_PAIR(is_s ? CP_LOG_SELECTED : CP_MAIN_BG) | (is_s ? A_BOLD : 0));
				mvhline(list_y + i, left_x + 2, ' ', win_w - 4);
				if (op_counts[idx] > 0) {
					mvprintw(list_y + i, left_x + 3, "%-14s (%d QSO)", ops[idx], op_counts[idx]);
				} else {
					mvprintw(list_y + i, left_x + 3, "%-14s (station)", ops[idx]);
				}
				attroff(COLOR_PAIR(is_s ? CP_LOG_SELECTED : CP_MAIN_BG) | (is_s ? A_BOLD : 0));
			}
		}

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + win_h - 2, left_x + 2, "Enter=Byt operatör   Esc=Avbryt");
		attroff(COLOR_PAIR(CP_LABEL));

		int cur_x = fld_x + cursor;
		if (cur_x > fld_x + fld_w - 1) cur_x = fld_x + fld_w - 1;
		curs_set(1);
		move(top_y + 3, cur_x);
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(200, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (rc == KEY_CODE_YES && wch == KEY_MOUSE) {
			MEVENT mev;
			if (getmouse(&mev) == OK && (mev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED))) {
				if (list_rows > 0 && mev.y >= list_y && mev.y < list_y + list_rows &&
				    mev.x >= left_x + 2 && mev.x < left_x + win_w - 2) {
					int idx = scroll + (mev.y - list_y);
					if (idx >= 0 && idx < op_cnt) {
						sel = idx;
						copy_str(input, sizeof(input), ops[idx]);
						cursor = utf8_display_width(input);
						/* Enkelklick väljer och bekräftar */
						wch = '\n';
						rc = OK;
					} else {
						continue;
					}
				} else {
					continue;
				}
			} else {
				continue;
			}
		}

		if (wch == 27) {
			return 0;
		} else if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return 0;
		} else if (wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			trim_str(input);
			to_upper_str(input);
			if (input[0] == '\0' || strcasecmp(input, st->call) == 0) {
				st->operator_call[0] = '\0';
			} else {
				copy_str(st->operator_call, sizeof(st->operator_call), input);
			}
			if (status_msg && status_sz > 0) {
				snprintf(status_msg, status_sz, "Aktiv operatör: %s",
					 station_effective_operator(st));
			}
			return 1;
		} else if (rc == KEY_CODE_YES && wch == KEY_DOWN && op_cnt > 0) {
			sel = (sel + 1) % op_cnt;
			copy_str(input, sizeof(input), ops[sel]);
			cursor = utf8_display_width(input);
		} else if (rc == KEY_CODE_YES && wch == KEY_UP && op_cnt > 0) {
			sel = (sel <= 0) ? (op_cnt - 1) : (sel - 1);
			copy_str(input, sizeof(input), ops[sel]);
			cursor = utf8_display_width(input);
		} else if (rc == KEY_CODE_YES && wch == KEY_LEFT) {
			if (cursor > 0) cursor--;
		} else if (rc == KEY_CODE_YES && wch == KEY_RIGHT) {
			int len = utf8_display_width(input);
			if (cursor < len) cursor++;
		} else if (rc == KEY_CODE_YES && wch == KEY_HOME) {
			cursor = 0;
		} else if (rc == KEY_CODE_YES && wch == KEY_END) {
			cursor = utf8_display_width(input);
		} else if ((rc == KEY_CODE_YES && wch == KEY_BACKSPACE) || wch == 127 || wch == '\b') {
			if (cursor > 0) {
				size_t len = strlen(input);
				if ((size_t)cursor <= len) {
					memmove(input + cursor - 1, input + cursor, len - (size_t)cursor + 1);
					cursor--;
					sel = -1;
				}
			}
		} else if (rc == KEY_CODE_YES && wch == KEY_DC) {
			size_t len = strlen(input);
			if ((size_t)cursor < len) {
				memmove(input + cursor, input + cursor + 1, len - (size_t)cursor);
				sel = -1;
			}
		} else if (rc == OK && wch >= 32 && wch < 127 && !isspace((int)wch)) {
			size_t len = strlen(input);
			if (len + 1 < sizeof(input) && len < 20) {
				char c = (char)toupper((int)wch);
				memmove(input + cursor + 1, input + cursor, len - (size_t)cursor + 1);
				input[cursor++] = c;
				sel = -1;
			}
		}
	}
}

/**
 * @brief Visar nätverksstatusmodal för Multi-op LAN-synk med anslutna peers, OP, band och koordinator.
 */
void run_net_sync_status_modal(const StationSettings *st)
{
	while (1) {
		NetSyncStatus nst;
		net_sync_get_status(&nst);

		int win_w = 76;
		if (win_w > COLS - 4) win_w = COLS - 4;
		if (win_w < 50) win_w = 50;
		int rows = (nst.peer_count > 0) ? nst.peer_count : 1;
		if (rows > 10) rows = 10;
		int has_warn = (nst.last_warning[0] != '\0');
		int warn_lines = 0;
		if (has_warn) {
			int wmax = win_w - 4;
			warn_lines = (wmax > 0 && utf8_display_width(nst.last_warning) > wmax) ? 2 : 1;
		}
		int win_h = 11 + rows + (warn_lines > 0 ? (warn_lines + 1) : 0);
		if (win_h > LINES - 2) win_h = LINES - 2;
		int top_y = (LINES - win_h) / 2;
		int left_x = (COLS - win_w) / 2;
		if (top_y < 1) top_y = 1;
		if (left_x < 1) left_x = 1;

		draw_box_with_title(top_y, left_x, win_h, win_w, "Multi-op LAN-synk (P2P-mesh)", 1);
		attron(COLOR_PAIR(CP_MAIN_BG));
		for (int r = top_y + 1; r < top_y + win_h - 1; ++r) {
			mvhline(r, left_x + 1, ' ', win_w - 2);
		}
		attroff(COLOR_PAIR(CP_MAIN_BG));

		attron(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);
		mvprintw(top_y + 1, left_x + 2, "Nod: %.16s  Status: %s  Protokoll: v%d",
			 nst.node_id[0] ? nst.node_id : "-",
			 nst.running ? "AKTIV" : "AV",
			 NET_SYNC_PROTO_VERSION);
		attroff(COLOR_PAIR(CP_MAIN_BG) | A_BOLD);

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + 2, left_x + 2, "Bind: %s  UDP: %d  TCP: %d  OP: %s  Roll: %s",
			 nst.bind_addr[0] ? nst.bind_addr : "0.0.0.0",
			 nst.udp_port, nst.tcp_port,
			 station_effective_operator(st),
			 nst.is_coordinator ? "KOORDINATOR (*)" : "Peer");
		mvprintw(top_y + 3, left_x + 2, "Logg: %s  PIN: %s",
			 (st && st->db_name[0]) ? st->db_name : "qsolog.sq3",
			 (st && st->net_sync.pin[0]) ? "Satt" : "Av (tom)");
		attroff(COLOR_PAIR(CP_LABEL));

		int y = top_y + 5;
		attron(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
		mvhline(y, left_x + 2, ' ', win_w - 4);
		mvprintw(y, left_x + 2, "%-15s %-9s %-14s %-8s %-7s %s",
			 "IP-adress", "OP", "Band/Frekv", "Version", "Roll", "Synk");
		attroff(COLOR_PAIR(CP_TABLE_HEADER) | A_BOLD);
		y++;

		if (nst.peer_count == 0) {
			attron(COLOR_PAIR(CP_LABEL));
			mvprintw(y, left_x + 2, "Inga anslutna peers ännu (lyssnar på UDP %d)...", nst.udp_port);
			attroff(COLOR_PAIR(CP_LABEL));
			y++;
		} else {
			for (int i = 0; i < nst.peer_count && i < rows; ++i) {
				const NetSyncPeerInfo *p = &nst.peers[i];
				char bf[32];
				if (p->freq[0] && p->band[0]) snprintf(bf, sizeof(bf), "%s %s", p->band, p->freq);
				else if (p->band[0]) copy_str(bf, sizeof(bf), p->band);
				else copy_str(bf, sizeof(bf), "-");
				attron(COLOR_PAIR(CP_MAIN_BG));
				mvprintw(y++, left_x + 2, "%-15.15s %-9.9s %-14.14s %-8.8s %-7s %s",
					 p->ip,
					 p->op_call[0] ? p->op_call : "(visning)",
					 bf,
					 p->app_version[0] ? p->app_version : "-",
					 p->is_coordinator ? "Koord*" : "Peer",
					 p->synced ? "OK" : "...");
				attroff(COLOR_PAIR(CP_MAIN_BG));
			}
		}

		if (has_warn && y + 1 < top_y + win_h - 2) {
			int wmax = win_w - 4;
			attron(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
			if (wmax > 0 && utf8_display_width(nst.last_warning) <= wmax) {
				mvprintw(y + 1, left_x + 2, "%s", nst.last_warning);
			} else if (wmax > 10) {
				/* Radbryt varning över 2 rader vid mellanslag om möjligt */
				int split = 0;
				int last_sp = -1;
				int col_w = 0;
				for (int i = 0; nst.last_warning[i] != '\0'; ) {
					unsigned char c = (unsigned char)nst.last_warning[i];
					int clen = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
					if (col_w + 1 > wmax) break;
					if (c == ' ') last_sp = i;
					i += clen;
					split = i;
					col_w++;
				}
				int line1_end = (last_sp > wmax / 2) ? last_sp : split;
				mvprintw(y + 1, left_x + 2, "%.*s", line1_end, nst.last_warning);
				const char *rest = nst.last_warning + line1_end;
				while (*rest == ' ') rest++;
				if (*rest && y + 2 < top_y + win_h - 2) {
					mvprintw(y + 2, left_x + 2, "%.*s", wmax, rest);
				}
			}
			attroff(COLOR_PAIR(CP_STATUS_WARN) | A_BOLD);
		}

		attron(COLOR_PAIR(CP_LABEL));
		mvprintw(top_y + win_h - 2, left_x + 2, "[S] Forcera full synk   Esc/Enter = Stäng");
		attroff(COLOR_PAIR(CP_LABEL));

		curs_set(0);
		refresh();

		wint_t wch = 0;
		int rc = tui_poll_get_wch(300, &wch);
		if (rc == ERR) continue;
		if (rc == KEY_CODE_YES && wch == KEY_RESIZE) continue;
		if (wch == 's' || wch == 'S') {
			net_sync_force_full_sync();
			continue;
		}
		if (wch == 27 || wch == '\n' || wch == '\r' || (rc == KEY_CODE_YES && wch == KEY_ENTER)) {
			return;
		}
		if ((rc == KEY_CODE_YES && wch == KEY_F(10)) || wch == 17) {
			tui_request_quit();
			return;
		}
	}
}
