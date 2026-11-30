#include "tty.h"
#include "dev/input.h"

#include "cstdlib.h"
#include "font/psf.h"
#include "mem/kheap.h"
#include "mm.h"
#include "task/sched.h"

#include "util/moscfg.h"

#include "log.h"
LOG_MODULE("tty");

#define TTY_MAX 8

static tty_t tty_array[TTY_MAX];
static tty_t *active_tty = NULL;
static cfg_t *tty_cfg = NULL;
static pallet_t default_ansi_pallet = {
    .colors = {
	0x000000, 0x555555, 0xAA0000, 0xFF5555,
	0x00AA00, 0x55FF55, 0xAAAA00, 0xFFFF55,
	0x0000AA, 0x5555FF, 0xAA00AA, 0xFF55FF,
	0x00AAAA, 0x55FFFF, 0xAAAAAA, 0xFFFFFF}};

int
tty_get(int64_t index, tty_t **out)
{
	if (index == -1) {
		*out = active_tty;
		return 0;
	}
	if (index >= TTY_MAX || !out || index < 0)
		return -1;
	*out = &tty_array[index];
	return 0;
}

int
tty_set_active(int64_t index)
{
	if (index >= TTY_MAX || index < 0)
		return -1;
	active_tty = &tty_array[index];
	return 0;
}



typedef int AnsiParams[8];

typedef enum {
	ASM_SELECT_GRAPHIC_RENDTION,
	ASM_ERASE_IN_DISPLAY,
	ASM_ERASE_IN_LINE,
	ASM_CURSOR_POSITION
} AnsiSeqMode;

typedef struct {
	AnsiParams params;
	AnsiSeqMode mode;
} AnsiSeq;


static void
__tty_handle_ansi_SGR(tty_t *tty)
{
	for (uint8_t i = 0; i <= tty->ansi_param_idx; i++) {
		int val = tty->ansi_params[i];
		if (val == 0) {
			tty->fg_color = tty->ansi_pallet.colors[tty->colors.fg_color_index];
			tty->bg_color = tty->ansi_pallet.colors[tty->colors.bg_color_index];
		} else if (val >= 30 && val <= 37) {
			tty->fg_color = tty->ansi_pallet.colors[(val - 30) * 2];
		} else if (val >= 40 && val <= 47) {
			tty->bg_color = tty->ansi_pallet.colors[(val - 40) * 2];
		} else if (val >= 90 && val <= 97) {
			tty->fg_color = tty->ansi_pallet.colors[(val - 90) * 2 + 1];
		} else if (val >= 100 && val <= 107) {
			tty->bg_color = tty->ansi_pallet.colors[(val - 100) * 2 + 1];
		}
	}
}

typedef enum {
	EL_END,   // From cursor to end of line
	EL_BEGIN, // From cursor to begin of line
	EL_FULL   // Clear full line
} EL_Mode;

static void
__tty_handle_ansi_Erase_in_Line(tty_t *tty, EL_Mode el_mode)
{
	uint32_t char_w = ((psf_font_t *)tty->font)->width;
	uint32_t char_h = ((psf_font_t *)tty->font)->height;

	switch (el_mode) {
	case EL_END:
		vid_fb_fillrect(tty->fb, tty->fb_x, tty->fb_y, 
		        tty->fb->width - tty->fb_x, char_h, tty->bg_color);
		break;
	case EL_BEGIN:
		vid_fb_fillrect(tty->fb, 0, tty->fb_y,
		        tty->fb_x + char_w, char_h, tty->bg_color);
		break;
	case EL_FULL:
		vid_fb_fillrect(tty->fb, 0, tty->fb_y,
		        tty->fb->width, char_h, tty->bg_color);
		break;
	default:
		break;
	}
}

typedef enum {
	ED_END,  // From cursor to end of screen
	ED_BEGIN, // From cursor to begin of screen
	ED_FULL  // Clear full screen
} ED_Mode;

static void
__tty_handle_ansi_Erase_in_Display(tty_t *tty, ED_Mode ed_mode)
{
	uint32_t char_h = ((psf_font_t *)tty->font)->height;
	switch (ed_mode) {
	case ED_END: {
	    __tty_handle_ansi_Erase_in_Line(tty, EL_END);
	    uint64_t y0 = tty->fb_y + char_h;
	    if (y0 < tty->fb->height) {
		vid_fb_fillrect(tty->fb, 0, y0,
		       tty->fb->width, tty->fb->height - y0, tty->bg_color);
	    }
	    break;
	}
	case ED_BEGIN: {
	    __tty_handle_ansi_Erase_in_Line(tty, EL_BEGIN);
	    if (tty->fb_y > 0) {
		vid_fb_fillrect(tty->fb, 0, 0,
		       tty->fb->width, tty->fb_y, tty->bg_color);
	    }
	    break;
	}
	case ED_FULL:
		tty->clear(tty);
		break;
	default:
		break;
	}
}


static void
__tty_handle_ansi_Cursor_Position(tty_t *tty) 
{
	uint32_t char_w = ((psf_font_t *)tty->font)->width;
	uint32_t char_h = ((psf_font_t *)tty->font)->height;
	int row = tty->ansi_params[0];
	int col = tty->ansi_params[1];
	row = row ? row : 1;
	col = col ? col : 1;

	tty->fb_y = (row - 1) * char_h;
	tty->fb_x = (col - 1) * char_w;
}


typedef enum {
	AS_NONE,
	AS_BEGIN,
	AS_PARAMS,
} AnsiState;

static void
__tty_handle_ansi_c(tty_t *tty, char c)
{
	if (tty->ansi_state == AS_BEGIN) {
		if (c != '[') {
			tty->ansi_state = AS_NONE;
			return;
		}

		tty->ansi_state = AS_PARAMS;
		tty->ansi_param_idx = 0;
		memset(tty->ansi_params, 0, sizeof(tty->ansi_params));	
		return;
	}

	if (tty->ansi_state == AS_PARAMS) {
		if (c >= '0' && c <= '9') {
			tty->ansi_params[tty->ansi_param_idx] *= 10;
			tty->ansi_params[tty->ansi_param_idx] += c - '0';

			return;
		}

		if (c == ';') {
			if (tty->ansi_param_idx + 1 < ANSI_MAX_PARAMS)
				tty->ansi_param_idx++;
			return;
		}
	}

	tty->ansi_state = AS_NONE;


	if (c == 'm') {
		__tty_handle_ansi_SGR(tty);
	} else if (c == 'J') {
		// Clear screen
		__tty_handle_ansi_Erase_in_Display(tty, tty->ansi_params[0]);
	} else if (c == 'K') {
		// Clear line
		__tty_handle_ansi_Erase_in_Line(tty, tty->ansi_params[0]);
	} else if (c == 'H' || c == 'f') {
		__tty_handle_ansi_Cursor_Position(tty);
	}
}




static int
__tty_putchar_impl(tty_t *tty, char c)
{

	if (c == '\033') {
		tty->ansi_state = AS_BEGIN;
		return 0;
	}

	if (tty->ansi_state) {
		__tty_handle_ansi_c(tty, c);
		return 0;
	}

	uint32_t char_w = 6;
	uint32_t char_h = 8;

	if (tty->font) {
		char_w = ((psf_font_t *)tty->font)->width;
		char_h = ((psf_font_t *)tty->font)->height;
	}
#define TAB_WIDTH 4
	if (c == '\n') {
		tty->fb_x = 0;
		tty->fb_y += char_h;

	} else if (c == '\r') {
		tty->fb_x = 0;
	} else if (c == '\t') {
		uint8_t count_space = TAB_WIDTH - (tty->fb_x % TAB_WIDTH);
		for (size_t i = 0; i < count_space; i++)
			__tty_putchar_impl(tty, ' ');
	} else if (c == '\b') {
		if (tty->fb_x >= char_w) {
			tty->fb_x -= char_w;
		} else if (tty->fb_y >= char_h) {
			tty->fb_y -= char_h;
			tty->fb_x = (tty->fb->width / char_w) * char_w - char_w;
		} else {
			tty->fb_x = 0;
		}

		if (tty->font) {
			vid_fb_drawchar_psf(tty->fb, tty->font, tty->fb_x, tty->fb_y, ' ', tty->fg_color, tty->bg_color);
		} else {
			vid_fb_drawchar(tty->fb, tty->fb_x, tty->fb_y, ' ', tty->fg_color, tty->bg_color);
		}
	} else if (tty->fb) {
		if (c < 26)
			return 0;
		if (tty->font) {
			vid_fb_drawchar_psf(tty->fb, tty->font, tty->fb_x, tty->fb_y, c, tty->fg_color, tty->bg_color);
		} else {
			vid_fb_drawchar(tty->fb, tty->fb_x, tty->fb_y, c, tty->fg_color, tty->bg_color);
		}
		tty->fb_x += char_w;
		if (tty->fb_x + char_w > tty->fb->width) {
			tty->fb_x = 0;
			tty->fb_y += char_h;
		}
	}
	// LOG_WARN("%d %d %d %d", tty->fb_y, tty->rows, char_h, tty->fb_y / char_h);

	if (tty->fb_y / char_h >= tty->rows) {
		if (tty->scroll) {
			tty->scroll(tty, 1);
		} else {
			tty->fb_y = 0;
		}
	}

	return 0;
}

static int
__tty_puts_impl(tty_t *tty, const char *str)
{
	if (!tty || !str)
		return -1;
	if (!tty->putchar)
		return -1;

	while (*str) {
		if (tty->putchar(tty, *str) != 0)
			return -1;
		str++;
	}
	return 0;
}

static int
__tty_printf_impl(tty_t *tty, const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	int ret = vfprintf((void *)tty->putchar, tty, fmt, args);
	va_end(args);
	return ret;
}

static int
__tty_vprintf_impl(tty_t *tty, const char *fmt, va_list args)
{
	return vfprintf((void *)tty->putchar, tty, fmt, args);
}

static int
__tty_push_char_impl(tty_t *tty, char c)
{
	if (c <= ('z' - 'a') && (c != 10 && c != 13 && c != 7)) {
		tty->putchar(tty, '^');
		tty->putchar(tty, c + 'A' - 1);
		tty->putchar(tty, '\n');
	}
	if (c == 0x3) {	 // CTRL + C

		thread_t *base_thread = sched_get_current_thread();
		thread_t *thread = base_thread;

		do {
			LOG_INFO("%d %d", thread->pgrp_id, tty->foreground_pgrp);
			if (thread->pgrp_id == tty->foreground_pgrp && !thread->is_kernel) {
				thread->signal_buffer[0] = 0x3;
			}
			thread = thread->next;
		} while (thread != base_thread);

		return 0;
	}

	if (c == 0xC) {
		tty->clear(tty);
		return 0;
	}
	if (!tty->putchar)
		return -1;
	while (ring_buffer_write(&tty->input_buffer, (uint8_t *)&c, 1) == 0)
		sched_yield();

	return 0;
}

static const uint8_t key_to_ascii[KEY_MAX_CODE] = {
    [KEY_ESC]        = 27,
    [KEY_1]          = '1',  [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5',
    [KEY_6]          = '6',  [KEY_7] = '7', [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0',
    [KEY_MINUS]      = '-',  [KEY_EQUAL] = '=',
    [KEY_BACKSPACE]  = '\b', [KEY_TAB] = '\t',
    [KEY_Q]          = 'q',  [KEY_W] = 'w', [KEY_E] = 'e', [KEY_R] = 'r', [KEY_T] = 't',
    [KEY_Y]          = 'y',  [KEY_U] = 'u', [KEY_I] = 'i', [KEY_O] = 'o', [KEY_P] = 'p',
    [KEY_LEFTBRACE]  = '[',  [KEY_RIGHTBRACE] = ']',
    [KEY_ENTER]      = '\n',
    [KEY_A]          = 'a',  [KEY_S] = 's', [KEY_D] = 'd', [KEY_F] = 'f', [KEY_G] = 'g',
    [KEY_H]          = 'h',  [KEY_J] = 'j', [KEY_K] = 'k', [KEY_L] = 'l',
    [KEY_SEMICOLON]  = ';',  [KEY_APOSTROPHE] = '\'', [KEY_GRAVE] = '`',
    [KEY_BACKSLASH]  = '\\',
    [KEY_Z]          = 'z',  [KEY_X] = 'x', [KEY_C] = 'c', [KEY_V] = 'v', [KEY_B] = 'b',
    [KEY_N]          = 'n',  [KEY_M] = 'm',
    [KEY_COMMA]      = ',',  [KEY_DOT] = '.', [KEY_SLASH] = '/',
    [KEY_KPASTERISK] = '*',  [KEY_SPACE] = ' ',
    [KEY_KPMINUS]    = '-',  [KEY_KPPLUS] = '+',
    [KEY_KPENTER]    = '\n', [KEY_KPSLASH] = '/',
};

static const uint8_t key_to_ascii_shift[KEY_MAX_CODE] = {
    [KEY_ESC]        = 27,
    [KEY_1]          = '!',  [KEY_2] = '@', [KEY_3] = '#', [KEY_4] = '$', [KEY_5] = '%',
    [KEY_6]          = '^',  [KEY_7] = '&', [KEY_8] = '*', [KEY_9] = '(', [KEY_0] = ')',
    [KEY_MINUS]      = '_',  [KEY_EQUAL] = '+',
    [KEY_BACKSPACE]  = '\b', [KEY_TAB] = '\t',
    [KEY_Q]          = 'Q',  [KEY_W] = 'W', [KEY_E] = 'E', [KEY_R] = 'R', [KEY_T] = 'T',
    [KEY_Y]          = 'Y',  [KEY_U] = 'U', [KEY_I] = 'I', [KEY_O] = 'O', [KEY_P] = 'P',
    [KEY_LEFTBRACE]  = '{',  [KEY_RIGHTBRACE] = '}',
    [KEY_ENTER]      = '\n',
    [KEY_A]          = 'A',  [KEY_S] = 'S', [KEY_D] = 'D', [KEY_F] = 'F', [KEY_G] = 'G',
    [KEY_H]          = 'H',  [KEY_J] = 'J', [KEY_K] = 'K', [KEY_L] = 'L',
    [KEY_SEMICOLON]  = ':',  [KEY_APOSTROPHE] = '"', [KEY_GRAVE] = '~',
    [KEY_BACKSLASH]  = '|',
    [KEY_Z]          = 'Z',  [KEY_X] = 'X', [KEY_C] = 'C', [KEY_V] = 'V', [KEY_B] = 'B',
    [KEY_N]          = 'N',  [KEY_M] = 'M',
    [KEY_COMMA]      = '<',  [KEY_DOT] = '>', [KEY_SLASH] = '?',
    [KEY_KPASTERISK] = '*',  [KEY_SPACE] = ' ',
    [KEY_KPMINUS]    = '-',  [KEY_KPPLUS] = '+',
    [KEY_KPENTER]    = '\n', [KEY_KPSLASH] = '/',
};

static bool lshift_pressed = false;
static bool rshift_pressed = false;
static bool lctrl_pressed = false;
static bool rctrl_pressed = false;
static bool lalt_pressed = false;
static bool ralt_pressed = false;
static bool caps_lock = false;
static bool num_lock = false;

static uint8_t
__tty_kp_to_ascii(uint16_t keycode)
{
    if (!num_lock)
        return 0;
    switch (keycode) {
    case KEY_KP0: return '0';
    case KEY_KP1: return '1';
    case KEY_KP2: return '2';
    case KEY_KP3: return '3';
    case KEY_KP4: return '4';
    case KEY_KP5: return '5';
    case KEY_KP6: return '6';
    case KEY_KP7: return '7';
    case KEY_KP8: return '8';
    case KEY_KP9: return '9';
    case KEY_KPDOT: return '.';
    default: return 0;
    }
}

static void
__tty_handle_kbd(uint16_t keycode, uint16_t pressed)
{
    bool down = (pressed != 0);

    switch (keycode) {
    case KEY_LEFTSHIFT:  lshift_pressed = down; return;
    case KEY_RIGHTSHIFT: rshift_pressed = down; return;
    case KEY_LEFTCTRL:   lctrl_pressed  = down; return;
    case KEY_RIGHTCTRL:  rctrl_pressed  = down; return;
    case KEY_LEFTALT:    lalt_pressed   = down; return;
    case KEY_RIGHTALT:   ralt_pressed   = down; return;
    case KEY_CAPSLOCK:   if (down) caps_lock = !caps_lock; return;
    case KEY_NUMLOCK:    if (down) num_lock  = !num_lock;  return;
    default: break;
    }

    if (!down || keycode >= KEY_MAX_CODE)
        return;

    bool shift = lshift_pressed || rshift_pressed;
    bool ctrl  = lctrl_pressed  || rctrl_pressed;
    bool alt   = lalt_pressed   || ralt_pressed;

    if (alt && keycode >= KEY_F1 && keycode <= KEY_F8) {
        int index = keycode - KEY_F1;
        tty_t *target = NULL;
        if (tty_get(index, &target) == 0 && target && target->pwd != NULL) {
            tty_set_active(index);
            target->fb->is_dirty = true;
        }
        return;
    }

    tty_t *tty = NULL;
    if (tty_get(-1, &tty) != 0 || !tty)
        return;

    uint8_t c = __tty_kp_to_ascii(keycode);
    if (c == 0) {
        uint8_t base = key_to_ascii[keycode];
        bool is_alpha = (base >= 'a' && base <= 'z');
        bool use_shift = is_alpha ? (shift ^ caps_lock) : shift;
        c = use_shift ? key_to_ascii_shift[keycode] : base;
    }

    if (ctrl) {
        uint8_t low = key_to_ascii[keycode];
        if (low >= 'a' && low <= 'z') {
            c = (uint8_t)(low - 'a' + 1);
        } else {
            return;
        }
    }

    if (c != 0) {
        tty->push_char(tty, (char)c);
    }
	const char *seq = NULL;
	switch (keycode) {
		case KEY_UP:     seq = "\033[A"; break;
		case KEY_DOWN:   seq = "\033[B"; break;
		case KEY_RIGHT:  seq = "\033[C"; break;
		case KEY_LEFT:   seq = "\033[D"; break;
		case KEY_HOME:   seq = "\033[H"; break;
		case KEY_END:    seq = "\033[F"; break;
		case KEY_DELETE: seq = "\033[3~"; break;
	}
	if (seq) {
		while (*seq) tty->push_char(tty, *seq++);
		return;
	}
}

static int
__tty_getchar_impl(tty_t *tty)
{
	uint8_t c;
	while (ring_buffer_read(&tty->input_buffer, &c, 1) == 0)
		sched_yield();
	return (int)c;
}

static int
__tty_clear_impl(tty_t *tty)
{
	if (!tty || !tty->fb) {
		LOG_ERROR("TTY clear failed: invalid tty or framebuffer");
		return -1;
	}
	vid_fb_clear(tty->fb, tty->bg_color);
	tty->fb_x = 0;
	tty->fb_y = 0;
	return 0;
}

static int
__tty_scroll_impl(tty_t *tty, int lines)
{
	if (!tty || !tty->fb || !tty->fb->buffer)
		return -1;

	uint32_t char_h = 8;
	if (tty->font) {
		char_h = ((psf_font_t *)tty->font)->height;
	}

	if (is_double_font)
		char_h *= 2;

	uint32_t pixels_to_scroll = lines * char_h;
	if (pixels_to_scroll >= tty->fb->height) {
		tty->clear(tty);
		return 0;
	}

	uint32_t rows_to_copy = tty->fb->height - pixels_to_scroll;
	memmove(tty->fb->buffer, tty->fb->buffer + pixels_to_scroll * (tty->fb->pitch / 4), rows_to_copy * tty->fb->pitch);

	for (uint64_t y = rows_to_copy; y < tty->fb->height; y++) {
		for (uint64_t x = 0; x < tty->fb->width; x++) {
			tty->fb->buffer[y * (tty->fb->pitch / 4) + x] = tty->bg_color;
		}
	}

	

	if (tty->fb_y >= pixels_to_scroll) {
		tty->fb_y -= pixels_to_scroll;
	} else {
		tty->fb_y = 0;
	}
	
	tty->fb->is_dirty = true;
	return 0;
}

static int
__tty_cd_impl(tty_t *tty, const char *path)
{
	if (!tty || !path)
		return -1;

	char *abs_path = vfs_resolve_path(tty->pwd, path);
	if (!abs_path)
		return -1;

	vfs_node_t *target = kopen(abs_path);

	if (!target || target->type != VFS_DIRECTORY) {
		khfree(abs_path);
		return -1;
	} else {
		if (tty->pwd)
			khfree(tty->pwd);
		tty->pwd = abs_path;
		tty->cwd = target;
		return 0;
	}
	return -1;
}

int
tty_printf(const char *__fmt, ...)
{
	if (!active_tty)
		return -1;
	
	va_list args;
	va_start(args, __fmt);
	int ret = vfprintf((void *)active_tty->putchar, active_tty, __fmt, args);
	va_end(args);
	return ret;
}

int
tty_init(tty_t *tty, framebuffer_t *fb)
{
	LOG_INFO("TTY init");
	if (!tty)
		return -1;

	for (int i = 0; i < TTY_MAX; i++) {
		tty_array[i].cwd = NULL;
	}

	tty->flags = 0;

	tty->cursor_col = 0;
	tty->cursor_row = 0;

	tty->rows = fb->height / 8;
	tty->cols = fb->width / 6;

	tty->colors.fg_color_index = ANSI_NUM_WHITE_BOLD;
	tty->colors.bg_color_index = ANSI_NUM_BLACK;

	tty->pwd = NULL;
	tty->font = NULL;


	input_set_event_callback(__tty_handle_kbd);

	tty->putchar = __tty_putchar_impl;
	tty->puts = __tty_puts_impl;
	tty->printf = __tty_printf_impl;
	tty->vprintf = __tty_vprintf_impl;
	tty->push_char = __tty_push_char_impl;
	tty->getchar = __tty_getchar_impl;
	tty->clear = __tty_clear_impl;
	tty->scroll = __tty_scroll_impl;

	tty->cwd = NULL;
	tty->pwd = (char *)khmalloc(2);

	if (!tty->pwd) {
		LOG_ERROR("Failed to allocate memory for TTY pwd!");
		return -1;
	}
	strcpy(tty->pwd, "/");
	tty->cd = __tty_cd_impl;

	tty->echo_enabled = true;
	tty->freezed = false;
	tty->ansi_state = AS_NONE;
	for (uint8_t i = 0; i < ANSI_MAX_PARAMS; i++)
		tty->ansi_params[i] = 0;

	tty->ansi_param_idx = 0;
	tty->input_buffer = (ring_buffer_t){0};

	if (ring_buffer_init(&tty->input_buffer, 0x1000) != 0) {
		LOG_ERROR("Failed to initialize TTY input buffer!");
		return -1;
	}

	tty->ansi_pallet = default_ansi_pallet;

	tty->fg_color = tty->ansi_pallet.colors[tty->colors.fg_color_index];
	tty->bg_color = tty->ansi_pallet.colors[tty->colors.bg_color_index];

	tty->fb = (framebuffer_t *)kmalloc(sizeof(framebuffer_t));
	if (!tty->fb) {
		LOG_ERROR("Failed to allocate TTY framebuffer!");
		return -1;
	}
	tty->fb->width = fb->width;
	tty->fb->height = fb->height;
	tty->fb->pitch = fb->pitch;
	tty->fb->bpp = fb->bpp;
	tty->fb->swap = fb->buffer;
	tty->fb->buffer = kmalloc(fb->pitch * fb->height);
	tty->fb->is_dirty = true;
	tty->fb_x = 0;
	tty->fb_y = 0;
	;

	if (!tty->fb->buffer) {
		LOG_ERROR("Failed to allocate memory for TTY framebuffer!");
		return -1;
	}

	tty->clear(tty);

	return 0;
}

int
tty_new(framebuffer_t *fb, tty_t **out)
{
	for (int i = 0; i < TTY_MAX; i++) {
		if (tty_array[i].pwd != NULL) 
			continue;
		
		tty_array[i] = *active_tty;
		if (tty_array[i].fb != NULL) {
			tty_array[i].fb = kmalloc(sizeof(framebuffer_t));
			if (!tty_array[i].fb) {
				LOG_ERROR("Failed to allocate TTY framebuffer!");
				return -1;
			}
			tty_array[i].fb->width = fb->width;
			tty_array[i].fb->height = fb->height;
			tty_array[i].fb->pitch = fb->pitch;
			tty_array[i].fb->bpp = fb->bpp;
			tty_array[i].fb->swap = tty_array[i].fb->buffer;
			tty_array[i].fb->buffer = kmalloc(fb->pitch * fb->height);
			if (!tty_array[i].fb->buffer) {
				LOG_ERROR("Failed to allocate memory for TTY framebuffer!");
				return -1;
			}

			tty_array[i].fb_x = 0;
			tty_array[i].fb_y = 0;

			tty_array[i].clear(&tty_array[i]);
			vid_fb_enable_swap(tty_array[i].fb);
			ring_buffer_init(&tty_array[i].input_buffer, 0x1000);
		}

		if (out)
			*out = &tty_array[i];
		return 0;
	}
	LOG_ERROR("No available TTY slots!");
	return -1;
}

int
tty_load_pallet(tty_t *tty, const pallet_t *pallet)
{
	if (!tty)
		return -1;

	if (!pallet) {
		tty->ansi_pallet = default_ansi_pallet;
	} else {
		tty->ansi_pallet = *pallet;
	}
	tty->fg_color = tty->ansi_pallet.colors[tty->colors.fg_color_index];
	tty->bg_color = tty->ansi_pallet.colors[tty->colors.bg_color_index];
	return 0;
}

static psf_font_t *
tty_load_font(const char *path)
{
	vfs_node_t *font_node = kopen(path);
	if (font_node) {
		uint8_t *font_buf = kmalloc(font_node->size);
		if (font_buf) {
			ssize_t rd = vfs_read(font_node, 0, font_node->size, font_buf);
			if (rd < 0 || (uint32_t)rd != font_node->size) {
				kfree(font_buf);
				kclose(font_node);
				return NULL;
			}

			psf_font_t *font = kmalloc(sizeof(psf_font_t));
			if (!font) {
				LOG_ERROR("Failed to allocate font!");
				kfree(font_buf);
				kclose(font_node);
				return NULL;
			}

			if (psf_init_font(font, font_buf) == 0) {
				kfree(font_buf);
				kclose(font_node);
				return font;
			} else {
				LOG_ERROR("Failed to parse PSF font (in %s)!", path);
				kfree(font_buf);
				kfree(font);
			}
		}
		kclose(font_node);
	} else {
		return NULL;
	}
	return NULL;
}

int
tty_load_cfg(tty_t *tty, const char *path)
{
	cfg_t *cfg = cfg_parse_file(path);
	if (!cfg) {
		LOG_ERROR("Failed to load TTY config from %s", path);
		return -1;
	}

	const char *font_path = cfg_get_str(cfg, "FONT", NULL);
	if (font_path) {
		psf_font_t *font = tty_load_font(font_path);
		LOG_INFO("Loaded font from %s", font_path);
		if (font) {
			if (tty != NULL) {
				LOG_INFO("Font loaded: %dx%d glyphs", font->width, font->height);
				LOG_INFO("tty size: %dx%d", tty->fb->width, tty->fb->height);
				tty->rows = tty->fb->height / font->height;
				tty->cols = tty->fb->width / font->width;
				tty->font = font;
			}
		} else {
			LOG_ERROR("Failed to load font from %s", font_path);
		}
	}

	const char *pal_path = cfg_get_str(cfg, "PAL", NULL);
	if (pal_path) {
		cfg_t *pal_cfg = cfg_parse_file(pal_path);
		if (pal_cfg) {
			pallet_t *pallet = tty == NULL ? &default_ansi_pallet : &tty->ansi_pallet;
			pallet->colors[ANSI_NUM_BLACK] = cfg_get_int(pal_cfg, "BLACK", default_ansi_pallet.colors[ANSI_NUM_BLACK]);
			pallet->colors[ANSI_NUM_BLACK_BOLD] = cfg_get_int(pal_cfg, "BLACK_BOLD", default_ansi_pallet.colors[ANSI_NUM_BLACK_BOLD]);
			pallet->colors[ANSI_NUM_RED] = cfg_get_int(pal_cfg, "RED", default_ansi_pallet.colors[ANSI_NUM_RED]);
			pallet->colors[ANSI_NUM_RED_BOLD] = cfg_get_int(pal_cfg, "RED_BOLD", default_ansi_pallet.colors[ANSI_NUM_RED_BOLD]);
			pallet->colors[ANSI_NUM_GREEN] = cfg_get_int(pal_cfg, "GREEN", default_ansi_pallet.colors[ANSI_NUM_GREEN]);
			pallet->colors[ANSI_NUM_GREEN_BOLD] = cfg_get_int(pal_cfg, "GREEN_BOLD", default_ansi_pallet.colors[ANSI_NUM_GREEN_BOLD]);
			pallet->colors[ANSI_NUM_YELLOW] = cfg_get_int(pal_cfg, "YELLOW", default_ansi_pallet.colors[ANSI_NUM_YELLOW]);
			pallet->colors[ANSI_NUM_YELLOW_BOLD] = cfg_get_int(pal_cfg, "YELLOW_BOLD", default_ansi_pallet.colors[ANSI_NUM_YELLOW_BOLD]);
			pallet->colors[ANSI_NUM_BLUE] = cfg_get_int(pal_cfg, "BLUE", default_ansi_pallet.colors[ANSI_NUM_BLUE]);
			pallet->colors[ANSI_NUM_BLUE_BOLD] = cfg_get_int(pal_cfg, "BLUE_BOLD", default_ansi_pallet.colors[ANSI_NUM_BLUE_BOLD]);
			pallet->colors[ANSI_NUM_MAGENTA] = cfg_get_int(pal_cfg, "MAGENTA", default_ansi_pallet.colors[ANSI_NUM_MAGENTA]);
			pallet->colors[ANSI_NUM_MAGENTA_BOLD] = cfg_get_int(pal_cfg, "MAGENTA_BOLD", default_ansi_pallet.colors[ANSI_NUM_MAGENTA_BOLD]);
			pallet->colors[ANSI_NUM_CYAN] = cfg_get_int(pal_cfg, "CYAN", default_ansi_pallet.colors[ANSI_NUM_CYAN]);
			pallet->colors[ANSI_NUM_CYAN_BOLD] = cfg_get_int(pal_cfg, "CYAN_BOLD", default_ansi_pallet.colors[ANSI_NUM_CYAN_BOLD]);
			pallet->colors[ANSI_NUM_WHITE] = cfg_get_int(pal_cfg, "WHITE", default_ansi_pallet.colors[ANSI_NUM_WHITE]);
			pallet->colors[ANSI_NUM_WHITE_BOLD] = cfg_get_int(pal_cfg, "WHITE_BOLD", default_ansi_pallet.colors[ANSI_NUM_WHITE_BOLD]);
			if (tty != NULL) {
				tty->fg_color = tty->ansi_pallet.colors[tty->colors.fg_color_index];
				tty->bg_color = tty->ansi_pallet.colors[tty->colors.bg_color_index];
			}
			cfg_destroy(pal_cfg);
		} else {
			LOG_ERROR("Failed to load palette from %s", pal_path);
		}
	}

	LOG_INFO("TTY config loaded from %s", path);
	tty_cfg = cfg;
	return 0;
}
