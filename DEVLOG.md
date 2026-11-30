# Devlog

## 2026-11-30
### Rebranding & Build System:
- Renamed OS and kernel from `MountainOS` (`Munt3`) to `SndOS` (`snd_Munt3`), and moved kernel sources from `krnl/` to `sys/`.
- Added `Makefile` with two-pass kernel symbol table (`ksyms`) generation, `initramfs` packaging, ISO building, and QEMU targets.

### System Calls & ABI:
- Migrated syscall numbers in `sysnums.h` to Linux x86_64 compatible numbers (`read`, `write`, `open`, `close`, `stat`, `fstat`, `brk`, `mmap`, `fork`, `execve`, `exit`, `socket`, etc.).
- Added `readv` (19) and `writev` (20) scatter/gather I/O system calls (`struct iovec`).
- Added `arch_prctl` (158, `ARCH_SET_FS` via `MSR_FS_BASE`) and `set_tid_address` (218) for TLS and libc initialization support.
- Added `clock_gettime` (228), `lstat` (6), `rt_sigaction` (13), `rt_sigprocmask` (14) stubs, and `exit_group` (231) support.
- Updated `isr_syscall` and `vfs` `read`/`write` signatures to return signed `ssize_t` so negative error codes are propagated properly without corrupting file offsets.

### Tasking & Scheduler:
- Added `fs_base`, `pgrp_id`, `is_kernel`, and `signal_buffer` fields to `thread_t`.
- Saved and restored `MSR_FS_BASE` across context switches in `sched_tick`, and skipped redundant `CR3` / `FS_BASE` reloads when switching between threads with the same values.
- Added `Ctrl+C` (`0x3`) signal delivery in `sched_tick` for user-space threads in the TTY's `foreground_pgrp`.
- Updated `sys_execve` to set up a standard Linux-style initial stack (`argc`, `argv`, `envp`), increased user stack size to 256 KB (`64` pages), and switched jump-to-userland to `iretq`.
- Optimized `elf_load` to copy `PT_LOAD` segments page-by-page using `memcpy` instead of byte-by-byte, and added `ELF_PT_TLS` recognition.

### Input & TTY:
- Reworked keyboard handling around unified evdev-compatible `KEY_*` keycodes (`sysdef.h`) and a callback in `input.c` (`input_set_event_callback`).
- Moved scancode/HID-to-ASCII translation, modifiers (Shift, Ctrl, Alt, CapsLock, NumLock, Numpad), and arrow/navigation ANSI sequences (`\033[A..D`, `H`, `F`, `3~`) out of `ps2.c` and `usb_kbd.c` into `tty.c`.
- Added extended (`0xE0`) PS/2 scancode support and `ps2_io_wait` timeouts in `ps2.c`.
- Added `Alt + F1..F8` TTY switching, `Ctrl+L` screen clear, `Ctrl+C` foreground process interruption, and `^X` control character echoing.
- Rewrote the TTY ANSI parser into a proper state machine (`AS_NONE`, `AS_BEGIN`, `AS_PARAMS`) with full `ED` (`0J`/`1J`/`2J`) and tab-width (`4`) support.
- Added `is_dirty` tracking to `framebuffer_t` so `thread_vidswap` only swaps dirty frames and yields via `sched_yield()` instead of halting; added `is_double_font` (2x scaling) support to PSF rendering.

### Filesystem & Devices:
- Added `/dev/mem` character device (`dev/mem.c`) for physical memory reads via HHDM.
- Added Unix permission masks (`mask`) across `devfs`, `tarfs` (including octal `mode`/`uid`/`gid` parsing and `tarfs_stat`), `/dev/null`, `/dev/zero`, `/dev/random`, `/dev/tty`, `/dev/fb0`, `/dev/ram0`, and `/dev/input/*`.
- Switched `/dev/sda` automount in `kmain` from `tarfs` to `ext2`.
- Added `poll` operation slot to `vfs_operations_t`.

### Memory Management:
- Increased initial `kheap` size from 64 pages (256 KB) to 4096 pages (16 MB) and buddy pool from 1024 pages (4 MB) to 8192 pages (32 MB).
- Changed `BUDDY_MIN_SHIFT` from `6` (64 B) to `12` (4 KB) with 16-byte alignment on `kmem_buddy_block_t`.

### Shell & Hardware:
- Refactored `cmdline.c` built-in commands into a table-driven `builtin_commands[]` dispatch (`REG_COMMAND`), updated prompt to `sndos`, and wired `tty->foreground_pgrp` around `cmd_execve`.
- Added `#UD` Invalid Opcode exception handler (`0x06`) in `idt.c` and dual serial + TTY output with halt loop in `kpanic.c`.
- Increased COM1 serial baud rate divisor to `0x01` (115200 baud).
- Replaced byte-by-byte `memcpy` with 64-bit block `memcpy` in `cstdlib.c`.
- Switched `usb_polling_thread` from a busy-wait loop to `sched_yield()`.

### Fixes:
- Fixed `tty_new` being accidentally nested inside `tty_init` in `tty.c`, and fixed framebuffer/ring-buffer initialization for secondary TTYs.
- Fixed memory leak of `font_buf` in `tty_load_font` and added `vfs_read` error checks in `tty_load_font` and `moscfg.c`.
- Fixed `FBDEV_IOCTL_MAP` in `fbdev.c` to map `fb_info.swap` and set `is_dirty = true`.
- Fixed `kmain` `tty_set_active(0)` ordering and `sched_kthread` stack allocation checks (`NULL` safety).

## 2026-04-01
### Fixes:
- Fixed execve, fork and exit: goodbye memory leaks :D.
- Fixed memory leaks in scheduler.
- Fixed uopen/kopen: now properly resolves paths relative to the current working directory of the calling thread, instead of always resolving from the root directory.
### /bin:
- Added `login` and `logout` .
- Added `more` for paginated file viewing.

## 2026-03-30
### System Calls:
- Added `sysctl` system call for querying and setting kernel parameters at runtime.
- Added `execve_module` system call for executing a module as a new process, allowing for dynamic loading and execution of code in user space.
### Fixes:
- Fixed execve and fork: goodbye stack overflow and triple fault :D

### Programs:

## 2026-03-25
### Filesystem:
- Fix memory leaks in VFS and ext2
- Added ext2 write support, including handling of direct, single indirect, and double indirect blocks.
### Capabilities:
- Implemented a basic capability system for thread permissions, allowing threads to have specific capabilities that grant them certain privileges.
- Updated thread management to check capabilities before allowing certain operations, such as creating threads or accessing certain resources.
### System Calls:
- Added create, remove, mkdir, rmdir, sysctl and other file-related system calls.
### Programs:
- Added arguments support XD
### /bin:
- Added `ls`, `cmp`, `wc`, `cat`, `echo`, `stat`
### Hardware Support:
- Added (Return) ahci 1.0 support for SATA devices (Please disable this driver if use real hardware, as it is still in early stages and may cause instability).
### tty:
- Added support for .moscfg configuration files, allowing users to customize terminal settings.
- Added yeilding support to the terminal, allowing it to yield control to other threads when waiting for input or output operations to complete.

## 2026-03-17
### Multitasking and Credentials:
- Added `cred_t` struct to represent thread credentials, including UID, GID, EUID, and EGID.    
- Updated `thread_t` struct to include a `cred` field of type `cred_t`.
- Implemented `setuid`, `setgid`, `seteuid`, and `setegid` functions to update the corresponding fields in the current thread's credentials.
- Updated `sched_create_thread` to initialize the `cred` field of new threads with default values (UID=0, GID=0, EUID=0, EGID=0).
- Added new system calls for getting and setting user and group IDs, and updated `sysnums.h` accordingly.
### Configuration:
- Added system configuration files (.moscfg) support.
- Updated tty to support .moscfg files.
### Cryptography and Hashing:
- Implemented SHA-256 hashing algorithm in `utils/sha256.c`.
### Utilities:
- Added `hashmap` and `list` data structures in `utils/hashmap.c` and `utils/list.c`.
