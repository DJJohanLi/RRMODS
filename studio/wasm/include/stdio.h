#ifndef STUDIO_STDIO_H
#define STUDIO_STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct { long written; } FILE;
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
int sscanf(const char *, const char *, ...);
/* host.c: every FILE is RRMODS' log */
FILE *fopen(const char *, const char *);
int fclose(FILE *);
int fprintf(FILE *, const char *, ...);
int vfprintf(FILE *, const char *, va_list);
int fputc(int, FILE *);
int fputs(const char *, FILE *);
int fflush(FILE *);
long ftell(FILE *);
int rename(const char *, const char *);
#endif
