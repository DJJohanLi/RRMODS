#ifndef STUDIO_MMAN_H
#define STUDIO_MMAN_H
#include <stddef.h>
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)
int mprotect(void *, size_t, int);
void *mmap(void *, size_t, int, int, int, long);       /* screen_host.c: only fb1 can be mapped */
int munmap(void *, size_t);
#endif
