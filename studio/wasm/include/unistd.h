#ifndef STUDIO_UNISTD_H
#define STUDIO_UNISTD_H
#include <stddef.h>
typedef int ssize_t;
typedef long off_t;
#define _SC_CLK_TCK 2
#define _SC_PAGESIZE 30
#define _SC_NPROCESSORS_ONLN 58
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define F_OK 0
ssize_t read(int, void *, size_t);
ssize_t pread(int, void *, size_t, off_t);
ssize_t write(int, const void *, size_t);
off_t lseek(int, off_t, int);
int close(int);
int pipe(int [2]);
int unlink(const char *);
int access(const char *, int);
int usleep(unsigned);
int getpid(void);
long sysconf(int);
long syscall(long, ...);
#endif
