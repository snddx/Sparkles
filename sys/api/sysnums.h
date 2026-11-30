#ifndef __SYSNUMS_H
#define __SYSNUMS_H

#define SYS_READ              0
#define SYS_WRITE             1
#define SYS_OPEN              2
#define SYS_CLOSE             3
#define SYS_STAT              4
#define SYS_FSTAT             5
#define SYS_LSTAT             6
#define SYS_LSEEK             8
#define SYS_MMAP              9
#define SYS_MUNMAP           11
#define SYS_BRK              12
#define SYS_RT_SIGACTION     13
#define SYS_RT_SIGPROCMASK   14
#define SYS_IOCTL            16
#define SYS_READV            19
#define SYS_WRITEV           20
#define SYS_GETPID           39
#define SYS_SOCKET           41
#define SYS_CONNECT          42
#define SYS_ACCEPT           43
#define SYS_SENDTO           44
#define SYS_RECVFROM         45
#define SYS_BIND             49
#define SYS_LISTEN           50
#define SYS_FORK             57
#define SYS_EXECVE           59
#define SYS_EXIT             60
#define SYS_WAITPID          61
#define SYS_KILL             62
#define SYS_FCNTL            72
#define SYS_READDIR          78
#define SYS_CHDIR            80
#define SYS_RENAME           82
#define SYS_MKDIR            83
#define SYS_RMDIR            84
#define SYS_CREATE           85
#define SYS_REMOVE           87
#define SYS_CHMOD            90
#define SYS_CHOWN            92
#define SYS_GETUID          102
#define SYS_GETGID          104
#define SYS_SETUID          105
#define SYS_SETGID          106
#define SYS_SETPGID         109

#define SYS_SYSCTL          156
#define SYS_ARCH_PRCTL      158
#define SYS_GETDENTS64      217
#define SYS_SET_TID_ADDRESS 218
#define SYS_CLOCK_GETTIME   228
#define SYS_EXIT_GROUP      231

#define SYS_EXECVE_MODULE  1000

#endif
