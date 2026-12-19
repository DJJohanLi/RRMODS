#ifndef STUDIO_PTHREAD_H
#define STUDIO_PTHREAD_H
#include <stddef.h>
typedef unsigned long pthread_t;
typedef struct { unsigned long opaque[8]; } pthread_attr_t;
#define PTHREAD_CREATE_DETACHED 1
int pthread_attr_init(pthread_attr_t *);
int pthread_attr_destroy(pthread_attr_t *);
int pthread_attr_setdetachstate(pthread_attr_t *, int);
int pthread_attr_setstacksize(pthread_attr_t *, size_t);
int pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);   /* player.h: a macro */
int pthread_detach(pthread_t);
/* One thread does everyone's work, so a mutex only counts (host.c). */
typedef struct { int locked; } pthread_mutex_t;
#define PTHREAD_MUTEX_INITIALIZER { 0 }
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
#endif
