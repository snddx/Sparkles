#include "syscall.h"
#include "fs/vfs.h"
#include "hw/idt.h"
#include "log.h"
#include "mem/pmm.h"
#include "mem/vmm.h"
#include "net/socket.h"
#include "task/exec.h"
#include "task/sched.h"
#include "tty.h"

#include <hw/rtc.h>

LOG_MODULE("syscall");

// syscall args type
#define T uint64_t
T
syscall_handler(T syscall_num, T arg1, T arg2, T arg3, T arg4, T arg5);
#undef T

/* --- 0: read --- */
static ssize_t
sys_read(int fd, void *buffer, size_t size)
{
	if (!buffer || fd < 0 || fd >= MAX_FDS)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];

	ssize_t bytes_read = vfs_read(fdesc->node, fdesc->offset, (uint32_t)size, buffer);
	if (bytes_read < 0)
		return -1;
	fdesc->offset += (uint32_t)bytes_read;

	return bytes_read;
}

/* --- 1: write --- */
static ssize_t
sys_write(int fd, const void *buffer, size_t size)
{
	if (!buffer || fd < 0 || fd >= MAX_FDS)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];

	ssize_t bytes_written = vfs_write(fdesc->node, fdesc->offset, (uint32_t)size, (uint8_t *)buffer);
	if (bytes_written < 0)
		return -1;

	fdesc->offset += (uint32_t)bytes_written;

	return bytes_written;
}

/* --- 2: open --- */
static int
sys_open(const char *path, int flags)
{
	if (!path)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread)
		return -1;

	int fd = -1;
	for (int i = 0; i < MAX_FDS; i++) {
		if (thread->fds[i].node == NULL) {
			fd = i;
			break;
		}
	}

	if (fd == -1) {
		LOG_WARN("FD limit reached for process TID: %llu", thread->id);
		return -1;
	}

	vfs_node_t *node = uopen(path, flags);
	if (!node) {
		return -1;
	}

	thread->fds[fd].node = node;
	thread->fds[fd].offset = 0;
	thread->fds[fd].flags = flags;

	return fd;
}

/* --- 3: close --- */
static int
sys_close(int fd)
{
	if (fd < 0 || fd >= MAX_FDS)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];

	kclose(fdesc->node);

	fdesc->node = NULL;
	fdesc->offset = 0;
	fdesc->flags = 0;

	return 0;
}

/* --- 4: stat --- */
static int
sys_stat(const char *restrict path, struct stat *restrict statbuf)
{
	if (!path || !statbuf)
		return -1;
	vfs_node_t *node = uopen(path, O_RDONLY);
	if (!node)
		return -1;
	kstat(node, statbuf);
	kclose(node);
	return 0;
}

/* --- 5: fstat --- */
static int
sys_fstat(int fd, struct stat *statbuf)
{
	if (fd < 0 || fd >= MAX_FDS || !statbuf)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];
	kstat(fdesc->node, statbuf);
	return 0;
}

/* --- 6: lstat --- */
static int
sys_lstat(const char *restrict path, struct stat *restrict statbuf)
{
	return sys_stat(path, statbuf);
}

/* --- 8: lseek --- */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

static int
sys_lseek(int fd, int offset, int whence)
{
	if (fd < 0 || fd >= MAX_FDS)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];
	switch (whence) {
	case SEEK_SET:
		fdesc->offset = offset;
		break;
	case SEEK_CUR:
		fdesc->offset += offset;
		break;
	case SEEK_END:
		fdesc->offset = fdesc->node->size + offset;
		break;
	default:
		break;
	}
	return (int)fdesc->offset;
}

/* --- 9: mmap --- */
static void *
sys_mmap(void *addr, size_t length, int prot, int flags, int fd, int offset)
{
	(void)prot;
	(void)flags;
	(void)fd;
	(void)offset;
	if (length == 0)
		return (void *)-1;
	length = (length + 0xFFF) & ~0xFFF;

	thread_t *thread = sched_get_current_thread();
	if (!thread)
		return (void *)-1;

	uint64_t vaddr = (uint64_t)addr;
	if (vaddr == 0) {
		if (thread->mmap_next == 0)
			thread->mmap_next = 0x8000000000;
		vaddr = thread->mmap_next;
		thread->mmap_next += length;
	} else {
		vaddr = (vaddr + 0xFFF) & ~0xFFF;
	}

	vmm_context_t ctx;
	ctx.pml4_phys = (pagemap_t *)(thread->cr3);
	ctx.pml4_virt = (pagemap_t *)(thread->cr3 + 0xFFFF800000000000);

	for (uint64_t p = vaddr; p < vaddr + length; p += 0x1000) {
		if (!vmm_virt_to_phys(&ctx, p)) {
			uint64_t phys = (uint64_t)pmm_alloc(1);
			if (!phys)
				return (void *)-1;
			memset((void *)(phys + 0xFFFF800000000000), 0, 0x1000);
			vmm_map(&ctx, p, phys,
				VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_USER);
		}
	}

	return (void *)vaddr;
}

/* --- 11: munmap --- */
static int
sys_munmap(void *addr, size_t length)
{
	if (!addr || length == 0)
		return -1;
	length = (length + 0xFFF) & ~0xFFF;

	thread_t *thread = sched_get_current_thread();
	if (!thread)
		return -1;

	vmm_context_t ctx;
	ctx.pml4_phys = (pagemap_t *)(thread->cr3);
	ctx.pml4_virt = (pagemap_t *)(thread->cr3 + 0xFFFF800000000000);

	for (uint64_t p = (uint64_t)addr; p < (uint64_t)addr + length; p += 0x1000) {
		uint64_t phys = vmm_virt_to_phys(&ctx, p);
		if (phys) {
			pmm_free((void *)phys, 1);
			vmm_unmap(&ctx, p);
		}
	}

	asm volatile("mov %0, %%cr3" : : "r"(thread->cr3) : "memory");

	return 0;
}

/* --- 12: brk --- */
static uint64_t
sys_brk(uint64_t addr)
{
	thread_t *thread = sched_get_current_thread();
	if (!thread)
		return 0;

	LOG_INFO("brk: line: %d addr=%lx start=%lx end=%lx",
		__LINE__, addr, thread->heap_start, thread->heap_end);
	if (addr == 0 || addr < thread->heap_start) {
		return thread->heap_end;
	}

	uint64_t current_aligned = (thread->heap_end + 0xFFF) & ~0xFFF;
	uint64_t new_aligned = (addr + 0xFFF) & ~0xFFF;

	if (new_aligned > current_aligned) {
		vmm_context_t ctx;
		ctx.pml4_phys = (pagemap_t *)(thread->cr3);
		ctx.pml4_virt = (pagemap_t *)(thread->cr3 + 0xFFFF800000000000);

		for (uint64_t p = current_aligned; p < new_aligned; p += 0x1000) {
			uint64_t phys = (uint64_t)pmm_alloc(1);
			LOG_INFO("brk: line: %d addr=%lx start=%lx end=%lx",
				__LINE__, addr, thread->heap_start, thread->heap_end);
			if (!phys) {
				LOG_ERROR("brk: pmm_alloc failed at %lx", p);
				return thread->heap_end;
			}

			memset((void *)(phys + 0xFFFF800000000000), 0, 0x1000);
			if (!vmm_map(&ctx, p, phys,
				    VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_USER)) {
				LOG_ERROR("brk: vmm_map failed at %lx", p);
				return thread->heap_end;
			}
		}
	}

	thread->heap_end = addr;
	return thread->heap_end;
}

/* --- 13: rt_sigaction --- */
static int
sys_rt_sigaction(int signum, const void *act, void *oldact, size_t sigsetsize)
{
	(void)signum;
	(void)act;
	(void)oldact;
	(void)sigsetsize;
	return 0;
}

/* --- 14: rt_sigprocmask --- */
static int
sys_rt_sigprocmask(int how, const void *set, void *oldset, size_t sigsetsize)
{
	(void)how;
	(void)set;
	(void)oldset;
	(void)sigsetsize;
	return 0;
}

/* --- 16: ioctl --- */
static int
sys_ioctl(int fd, int request, void *arg)
{
	if (fd < 0 || fd >= MAX_FDS)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	vfs_node_t *node = thread->fds[fd].node;
	if (node->ops && node->ops->ioctl) {
		return node->ops->ioctl(node, request, arg);
	}
	return -1;
}

/* --- 19 & 20: readv / writev --- */
struct iovec {
	void *iov_base;
	ssize_t iov_len;
};

#define IOV_MAX 1024

static ssize_t
sys_readv(int fd, const struct iovec *iov, int iovcnt)
{
	if (fd < 0 || fd >= MAX_FDS || !iov || iovcnt < 0 || iovcnt > IOV_MAX)
		return -1;
	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;
	// FIXME: add is_userspace_mem

	file_descriptor_t *fdesc = &thread->fds[fd];
	ssize_t bytes_readden = 0;

	for (int i = 0; i < iovcnt; i++) {
		struct iovec *iv = &iov[i];
		if (iv->iov_len < 0)
			return bytes_readden > 0 ? bytes_readden : -1;
		if (iv->iov_len == 0)
			continue;
		if (!iv->iov_base)
			return bytes_readden > 0 ? bytes_readden : -1;

		ssize_t len = vfs_read(fdesc->node, fdesc->offset, (uint32_t)iv->iov_len, iv->iov_base);
		if (len < 0) {
			return bytes_readden > 0 ? bytes_readden : -1;
		}
		bytes_readden += len;
		fdesc->offset += (uint32_t)len;
		if (len < iv->iov_len) {
			break;
		}
	}

	return bytes_readden;
}

static inline ssize_t
sys_writev(int fd, struct iovec *iov, int iovcnt)
{
	if (fd < 0 || fd >= MAX_FDS || !iov || iovcnt < 0 || iovcnt > IOV_MAX)
		return -1;
	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];
	ssize_t bytes_written = 0;

	for (int i = 0; i < iovcnt; i++) {
		struct iovec *iv = &iov[i];
		if (iv->iov_len < 0)
			return bytes_written > 0 ? bytes_written : -1;
		if (iv->iov_len == 0)
			continue;
		if (!iv->iov_base)
			return bytes_written > 0 ? bytes_written : -1;

		ssize_t len = vfs_write(fdesc->node, fdesc->offset, (uint32_t)iv->iov_len, iv->iov_base);
		if (len < 0) {
			return bytes_written > 0 ? bytes_written : -1;
		}
		bytes_written += len;
		fdesc->offset += (uint32_t)len;
		if (len < iv->iov_len) {
			break;
		}
	}

	return bytes_written;
}

/* --- 39: getpid --- */
static pid_t
sys_getpid(void)
{
	thread_t *thread = sched_get_current_thread();
	return thread ? thread->id : -1;
}

/* --- 72: fcntl --- */
#define F_DUPFD         0
#define F_GETFD         1
#define F_SETFD         2
#define F_GETFL         3
#define F_SETFL         4
#define F_DUPFD_CLOEXEC 1030

static int64_t
sys_fcntl(int fd, int cmd, uint64_t arg)
{
	if (fd < 0 || fd >= MAX_FDS)
		return -9; // -EBADF

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -9; // -EBADF

	file_descriptor_t *fdesc = &thread->fds[fd];

	switch (cmd) {
	case F_GETFD:
		return 0;
	case F_SETFD:
		return 0;
	case F_GETFL:
		return fdesc->flags;
	case F_SETFL:
		fdesc->flags = (int)arg;
		return 0;
	case F_DUPFD:
	case F_DUPFD_CLOEXEC: {
		if ((int)arg < 0 || (int)arg >= MAX_FDS)
			return -22; // -EINVAL
		for (int i = (int)arg; i < MAX_FDS; i++) {
			if (thread->fds[i].node == NULL) {
				thread->fds[i] = *fdesc;
				return i;
			}
		}
		return -24; // -EMFILE
	}
	default:
		LOG_WARN("fcntl: unsupported cmd=%d on fd=%d", cmd, fd);
		return -22; // -EINVAL
	}
}

/* --- 78: readdir --- */
static int
sys_readdir(int fd, struct dirent *dirent, uint32_t index)
{
	if (fd < 0 || fd >= MAX_FDS || !dirent)
		return -1;

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -1;

	file_descriptor_t *fdesc = &thread->fds[fd];
	struct dirent *res = vfs_readdir(fdesc->node, index);

	if (res) {
		memcpy(dirent, res, sizeof(struct dirent));
		return 1;
	}

	return 0;
}

/* --- 80: chdir --- */
static int
sys_chdir(const char *path)
{
	if (!path)
		return -1;
	vfs_node_t *node = uopen(path, O_RDONLY);
	if (!node)
		return -1;
	kclose(node);

	tty_t *tty;
	tty_get(-1, &tty);

	return tty->cd(tty, path);
}

/* --- 82: rename --- */
static int
sys_rename(char *oldname, char *newname)
{
	if (!oldname || !newname)
		return -1;
	return vfs_rename(sched_get_current_thread()->cwd, oldname, newname);
}

/* --- 83: mkdir --- */
static int
sys_mkdir(char *path, int flags)
{
	if (!path)
		return -1;
	return kmkdir(sched_get_current_thread()->cwd, path, flags);
}

/* --- 84: rmdir --- */
static int
sys_rmdir(char *path)
{
	if (!path)
		return -1;
	return krmdir(sched_get_current_thread()->cwd, path);
}

/* --- 85: create --- */
static int
sys_create(char *path, int flags)
{
	if (!path)
		return -1;
	int res = kcreate(sched_get_current_thread()->cwd, path, flags);
	return res;
}

/* --- 87: remove --- */
static int
sys_remove(char *path)
{
	if (!path)
		return -1;
	return kremove(sched_get_current_thread()->cwd, path);
}

/* --- 90: chmod --- */
static int
sys_chmod(char *path, int mode)
{
	(void)mode;
	//TODO:
	if (!path)
		return -1;
	vfs_node_t *node = uopen(path, O_RDONLY);
	if (!node)
		return -1;
	int res = 0; // kchmod(node, mode);
	kclose(node);
	return res;
}

/* --- 92: chown --- */
static int
sys_chown(const char *path, uid_t owner, gid_t group)
{
	(void)owner;
	(void)group;
	//TODO:
	if (!path)
		return -1;
	vfs_node_t *node = uopen(path, O_RDONLY);
	if (!node)
		return -1;
	int res = 0; // kchown(node, owner, group);
	kclose(node);
	return res;
}

/* --- 102, 104, 105, 106: uid / gid --- */
static uid_t
sys_getuid(void)
{
	thread_t *thread = sched_get_current_thread();
	return thread ? thread->cred.euid : (unsigned int)-1;
}

static gid_t
sys_getgid(void)
{
	thread_t *thread = sched_get_current_thread();
	return thread ? thread->cred.egid : (unsigned int)-1;
}

static void
sys_setuid(uid_t uid)
{
	thread_t *thread = sched_get_current_thread();
	if (thread)
		thread->cred.euid = uid;
}

static void
sys_setgid(gid_t gid)
{
	thread_t *thread = sched_get_current_thread();
	if (thread)
		thread->cred.egid = gid;
}

/* --- 158: arch_prctl --- */
#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003
#define MSR_FS_BASE 0xC0000100

static inline void
wrmsr(uint32_t msr, uint64_t val)
{
	uint32_t low = (uint32_t)val;
	uint32_t high = (uint32_t)(val >> 32);
	asm volatile("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

static uint64_t
sys_arch_prctl(int code, uint64_t addr)
{
	if (code == ARCH_SET_FS) {
		wrmsr(MSR_FS_BASE, addr);

		thread_t *thread = sched_get_current_thread();
		if (thread) {
			thread->fs_base = addr;
		}

		return 0; // Success
	}

	return -EINVAL;
}

/* --- 217: getdents64 --- */
struct linux_dirent64 {
	uint64_t d_ino;
	int64_t  d_off;
	uint16_t d_reclen;
	uint8_t  d_type;
	char     d_name[];
};

static int64_t
sys_getdents64(int fd, void *dirp, uint32_t count)
{
	if (fd < 0 || fd >= MAX_FDS || !dirp)
		return -22; // -EINVAL

	thread_t *thread = sched_get_current_thread();
	if (!thread || !thread->fds[fd].node)
		return -9; // -EBADF

	file_descriptor_t *fdesc = &thread->fds[fd];
	if (fdesc->node->type != VFS_DIRECTORY)
		return -20; // -ENOTDIR

	uint32_t written = 0;
	uint8_t *out = (uint8_t *)dirp;

	while (1) {
		struct dirent *res = vfs_readdir(fdesc->node, fdesc->offset);
		if (!res)
			break;

		size_t namelen = strlen(res->name);
		// 19 = offsetof(struct linux_dirent64, d_name)
		uint16_t reclen = (uint16_t)((19 + namelen + 1 + 7) & ~7ULL);

		if (written + reclen > count) {
			if (written == 0)
				return -22; // buffer is too small
			break;
		}

		struct linux_dirent64 *d = (struct linux_dirent64 *)(out + written);
		memset(d, 0, reclen);
		d->d_ino = res->ino ? res->ino : 1;
		d->d_off = (int64_t)(fdesc->offset + 1);
		d->d_reclen = reclen;
		d->d_type = 0;
		memcpy(d->d_name, res->name, namelen + 1);

		written += reclen;
		fdesc->offset++;
	}

	return (int64_t)written;
}

/* --- 218: set_tid_address --- */
static uint64_t
sys_set_tid_address(int *tidptr)
{
	(void)tidptr;
	thread_t *thread = sched_get_current_thread();
	if (!thread)
		return -1;

	return thread->id;
}

/* --- 228: clock_gettime / time --- */
extern time_t start_time;

__attribute__((unused))
static time_t
sys_time(time_t *tloc)
{
	time_t current_time = rtc_get_unix_time();
	if (tloc) {
		*tloc = current_time;
	}
	return current_time;
}

// struct timespec { time_t tv_sec; long tv_nsec; };
struct timespec {
	int64_t tv_sec;
	int64_t tv_nsec;
};

static int
sys_clock_gettime(uint32_t clockid, struct timespec *tp)
{
	(void)clockid;
	if (!tp)
		return -1;
	uint64_t unix_time = rtc_get_unix_time();
	tp->tv_sec = (int64_t)unix_time;
	tp->tv_nsec = 0;
	return 0;
}

/* --- Dispatcher --- */
uint64_t
syscall_handler(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3,
		uint64_t arg4, uint64_t arg5)
{
	// LOG_INFO("Syscall invoked: num=%llu, arg1=%llx, arg2=%llx, arg3=%llx, "
	//          "arg4=%llx, arg5=%llx", num, arg1, arg2, arg3, arg4, arg5);

	switch (num) {
	case SYS_READ:              // 0
		return sys_read((int)arg1, (void *)arg2, (size_t)arg3);
	case SYS_WRITE:             // 1
		return sys_write((int)arg1, (const void *)arg2, (size_t)arg3);
	case SYS_OPEN:              // 2
		return sys_open((const char *)arg1, (int)arg2);
	case SYS_CLOSE:             // 3
		return sys_close((int)arg1);
	case SYS_STAT:              // 4
		return sys_stat((const char *)arg1, (struct stat *)arg2);
	case SYS_FSTAT:             // 5
		return sys_fstat((int)arg1, (struct stat *)arg2);
	case SYS_LSTAT:                     // SYS_LSTAT // FIXME:
		return sys_lstat((const char *)arg1, (struct stat *)arg2);
	case SYS_LSEEK:             // 8
		return sys_lseek((int)arg1, (int)arg2, (int)arg3);
	case SYS_MMAP:              // 9
		return (uint64_t)sys_mmap((void *)arg1, (size_t)arg2, (int)arg3,
					  (int)arg4, (int)arg5, 0);
	case SYS_MUNMAP:            // 11
		return sys_munmap((void *)arg1, (size_t)arg2);
	case SYS_BRK:               // 12
		return sys_brk((uint64_t)arg1);
	case SYS_RT_SIGACTION:                    // SYS_RT_SIGACTION
		return sys_rt_sigaction((int)arg1, (const void *)arg2, (void *)arg3, (size_t)arg4);
	case SYS_RT_SIGPROCMASK:                    // SYS_RT_SIGPROCMASK
		return sys_rt_sigprocmask((int)arg1, (const void *)arg2, (void *)arg3, (size_t)arg4);
	case SYS_IOCTL:             // 16
		return sys_ioctl((int)arg1, (int)arg2, (void *)arg3);
	case SYS_READV:             // 19
		return sys_readv((int)arg1, (struct iovec *)arg2, (int)arg3);
	case SYS_WRITEV:            // 20
		return sys_writev((int)arg1, (struct iovec *)arg2, (int)arg3);
	case SYS_GETPID:            // 39
		return sys_getpid();
	case SYS_SOCKET:            // 41
		return sys_socket((int)arg1, (int)arg2, (int)arg3);
	case SYS_CONNECT:           // 42
		return sys_connect((int)arg1, (const struct sockaddr_un *)arg2, (size_t)arg3);
	case SYS_ACCEPT:            // 43
		return sys_accept((int)arg1, (struct sockaddr_un *)arg2, (size_t *)arg3);
	case SYS_BIND:              // 49
		return sys_bind((int)arg1, (const struct sockaddr_un *)arg2, (size_t)arg3);
	case SYS_LISTEN:            // 50
		return sys_listen((int)arg1, (int)arg2);
	case SYS_FORK:              // 57
		return sched_fork();
	case SYS_EXECVE:            // 59
		return sys_execve((const char *)arg1, (const char **)arg2);
	case SYS_EXIT:              // 60
		sched_exit((int)arg1);
		return 0;
	case SYS_WAITPID:           // 61
		return sched_waitpid((uint64_t)arg1, (int *)arg2);
	case SYS_KILL:              // 62
		return sched_kill((uint64_t)arg1, (int)arg2);
	case SYS_FCNTL:                    // SYS_FCNTL
		return sys_fcntl((int)arg1, (int)arg2, (uint64_t)arg3);
	case SYS_READDIR:           // 78
		return sys_readdir((int)arg1, (struct dirent *)arg2, (uint32_t)arg3);
	case SYS_CHDIR:             // 80
		return sys_chdir((const char *)arg1);
	case SYS_RENAME:            // 82
		return sys_rename((char *)arg1, (char *)arg2);
	case SYS_MKDIR:             // 83
		return sys_mkdir((char *)arg1, (int)arg2);
	case SYS_RMDIR:             // 84
		return sys_rmdir((char *)arg1);
	case SYS_CREATE:            // 85
		return sys_create((char *)arg1, (int)arg2);
	case SYS_REMOVE:            // 87
		return sys_remove((char *)arg1);
	case SYS_CHMOD:             // 90
		return sys_chmod((char *)arg1, (int)arg2);
	case SYS_CHOWN:             // 92
		return sys_chown((char *)arg1, (uid_t)arg2, (gid_t)arg3);
	case SYS_GETUID:            // 102
		return sys_getuid();
	case SYS_GETGID:            // 104
		return sys_getgid();
	case SYS_SETUID:            // 105
		sys_setuid((uid_t)arg1);
		return 0;
	case SYS_SETGID:            // 106
		sys_setgid((gid_t)arg1);
		return 0;
	case SYS_ARCH_PRCTL:        // 158
		return sys_arch_prctl((int)arg1, (uint64_t)arg2);
	case SYS_GETDENTS64:                   // SYS_GETDENTS64
		return sys_getdents64((uint32_t)arg1, (void *)arg2, (uint32_t)arg3);
	case SYS_SET_TID_ADDRESS:   // 218
		return sys_set_tid_address((int *)arg1);
	case SYS_CLOCK_GETTIME:                   // SYS_CLOCK_GETTIME
		return sys_clock_gettime((uint32_t)arg1, (struct timespec *)arg2);
	case SYS_EXIT_GROUP:                   // FIXME: replace with sys_exit_group
		sched_exit((int)arg1);
		return 0;
	case SYS_EXECVE_MODULE:     // 1000
		return sys_execve_module((const char *)arg1, (const char **)arg2);
	default:
		LOG_INFO("Unknown syscall num=%llu, arg1=%llx, arg2=%llx, arg3=%llx, "
			"arg4=%llx, arg5=%llx",
			num, arg1, arg2, arg3, arg4, arg5);
		return -1;
	}
}

__attribute__((naked)) void
isr_syscall(void)
{
	asm volatile(
	    "push %rcx\n"
	    "push %rdx\n"
	    "push %rsi\n"
	    "push %rdi\n"
	    "push %r8\n"
	    "push %r9\n"
	    "push %r10\n"
	    "push %r11\n"

	    // syscall_handler System V ABI C-call: RDI, RSI, RDX, RCX, R8, R9

	    "mov %r8,  %r9\n"	// arg5: R8 -> R9
	    "mov %rcx, %r8\n"
	    "mov %rdx, %rcx\n"	// arg3: RDX -> RCX
	    "mov %rsi, %rdx\n"	// arg2: RSI -> RDX
	    "mov %rdi, %rsi\n"	// arg1: RDI -> RSI
	    "mov %rax, %rdi\n"	// num:  RAX -> RDI

	    "call syscall_handler\n"

	    "pop %r11\n"
	    "pop %r10\n"
	    "pop %r9\n"
	    "pop %r8\n"
	    "pop %rdi\n"
	    "pop %rsi\n"
	    "pop %rdx\n"
	    "pop %rcx\n"
	    "iretq\n");
}

void
syscall_init(void)
{
	idt_set_descriptor(0x80, isr_syscall, 0xEE);

	LOG_INFO("Syscalls initialized (Wired to INT 0x80, User Access Enabled)");
}
