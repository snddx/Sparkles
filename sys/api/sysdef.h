#ifndef __SYSDEF_H
#define __SYSDEF_H

#include <stdint.h>

#define TTY_IOCTL_CLEAR_SCREEN 0    // input: none
#define TTY_IOCTL_SET_FG_COLOR 1    // input: uint32_t color in 0xRRGGBB format
#define TTY_IOCTL_SET_BG_COLOR 2    // input: uint32_t color in 0xRRGGBB format
#define TTY_IOCTL_SET_CURSOR_POS 3  // input: struct { uint32_t row; uint32_t col; }
#define TTY_IOCTL_GET_CURSOR_POS 4  // output: struct { uint32_t row; uint32_t col; }
#define TTY_IOCTL_GET_LINES 6	    // output: uint32_t lines
#define TTY_IOCTL_GET_COLS 7	    // output: uint32_t cols
#define TTY_IOCTL_ECHO_ON 20	    // input: none
#define TTY_IOCTL_ECHO_OFF 21	    // input: none
#define SYSCTL_IOCTL_SHUTDOWN 0x1000
#define SYSCTL_IOCTL_REBOOT 0x1001

#define FBDEV_IOCTL_GET_INFO 0x1001
#define FBDEV_IOCTL_MAP 0x1002
#define FBDEV_IOCTL_UNMAP 0x1003

#define TTY_IOCTL_MAP_FRAMEBUFFER 0x10000
#define TTY_IOCTL_UNMAP_FRAMEBUFFER 0x10001

#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR 0x0002
#define O_CREAT 0x0040

#include <sys/types.h>

typedef uint64_t off64_t;
typedef int64_t blkcnt64_t;
typedef uint64_t ino64_t;

struct linux_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};


struct stat {
	uint64_t st_dev;
	uint64_t st_ino;
	uint64_t st_nlink;
	uint32_t st_mode;
	uint32_t st_uid;
	uint32_t st_gid;
	uint32_t __pad0;
	uint64_t st_rdev;
	int64_t  st_size;
	int64_t  st_blksize;
	int64_t  st_blocks;
	struct linux_timespec st_atime;
	struct linux_timespec st_mtime;
	struct linux_timespec st_ctime;
	int64_t  __unused[3];
};

struct stat64 {
	dev_t st_dev;
	ino64_t st_ino;
	mode_t st_mode;
	nlink_t st_nlink;
	uid_t st_uid;
	gid_t st_gid;
	dev_t st_rdev;
	off64_t st_size;
	time_t st_atime;
	time_t st_mtime;
	time_t st_ctime;
	blksize_t st_blksize;
	blkcnt64_t st_blocks;
	mode_t st_attr;
};

struct tty_fb_info {
	void *buffer;
	uint32_t width;
	uint32_t height;
	uint32_t pitch;
	uint8_t bpp;
};

#define EV_SYN 0x00
#define EV_KEY 0x01
#define EV_REL 0x02
#define EV_ABS 0x03

#define REL_X 0x00
#define REL_Y 0x01
#define REL_WHEEL 0x08

#define BTN_MOUSE 0x110
#define BTN_LEFT 0x110
#define BTN_RIGHT 0x111
#define BTN_MIDDLE 0x112

/* Unified Keyboard Keycodes (Linux evdev-compatible) */
#define KEY_RESERVED    0
#define KEY_ESC         1
#define KEY_1           2
#define KEY_2           3
#define KEY_3           4
#define KEY_4           5
#define KEY_5           6
#define KEY_6           7
#define KEY_7           8
#define KEY_8           9
#define KEY_9           10
#define KEY_0           11
#define KEY_MINUS       12
#define KEY_EQUAL       13
#define KEY_BACKSPACE   14
#define KEY_TAB         15
#define KEY_Q           16
#define KEY_W           17
#define KEY_E           18
#define KEY_R           19
#define KEY_T           20
#define KEY_Y           21
#define KEY_U           22
#define KEY_I           23
#define KEY_O           24
#define KEY_P           25
#define KEY_LEFTBRACE   26
#define KEY_RIGHTBRACE  27
#define KEY_ENTER       28
#define KEY_LEFTCTRL    29
#define KEY_A           30
#define KEY_S           31
#define KEY_D           32
#define KEY_F           33
#define KEY_G           34
#define KEY_H           35
#define KEY_J           36
#define KEY_K           37
#define KEY_L           38
#define KEY_SEMICOLON   39
#define KEY_APOSTROPHE  40
#define KEY_GRAVE       41
#define KEY_LEFTSHIFT   42
#define KEY_BACKSLASH   43
#define KEY_Z           44
#define KEY_X           45
#define KEY_C           46
#define KEY_V           47
#define KEY_B           48
#define KEY_N           49
#define KEY_M           50
#define KEY_COMMA       51
#define KEY_DOT         52
#define KEY_SLASH       53
#define KEY_RIGHTSHIFT  54
#define KEY_KPASTERISK  55
#define KEY_LEFTALT     56
#define KEY_SPACE       57
#define KEY_CAPSLOCK    58
#define KEY_F1          59
#define KEY_F2          60
#define KEY_F3          61
#define KEY_F4          62
#define KEY_F5          63
#define KEY_F6          64
#define KEY_F7          65
#define KEY_F8          66
#define KEY_F9          67
#define KEY_F10         68
#define KEY_NUMLOCK     69
#define KEY_SCROLLLOCK  70
#define KEY_KP7         71
#define KEY_KP8         72
#define KEY_KP9         73
#define KEY_KPMINUS     74
#define KEY_KP4         75
#define KEY_KP5         76
#define KEY_KP6         77
#define KEY_KPPLUS      78
#define KEY_KP1         79
#define KEY_KP2         80
#define KEY_KP3         81
#define KEY_KP0         82
#define KEY_KPDOT       83
#define KEY_F11         87
#define KEY_F12         88

#define KEY_KPENTER     96
#define KEY_RIGHTCTRL   97
#define KEY_KPSLASH     98
#define KEY_SYSRQ       99
#define KEY_RIGHTALT    100
#define KEY_HOME        102
#define KEY_UP          103
#define KEY_PAGEUP      104
#define KEY_LEFT        105
#define KEY_RIGHT       106
#define KEY_END         107
#define KEY_DOWN        108
#define KEY_PAGEDOWN    109
#define KEY_INSERT      110
#define KEY_DELETE      111
#define KEY_PAUSE       119
#define KEY_LEFTMETA    125
#define KEY_RIGHTMETA   126
#define KEY_COMPOSE     127

#define KEY_MAX_CODE    128

struct input_event {
	struct timeval time;
	uint16_t type;
	uint16_t code;
	int32_t value;
};

#endif
