#ifndef STUDIO_DIRENT_H
#define STUDIO_DIRENT_H
/* No folders in a browser: opendir always fails (host.c). */
typedef struct { int unused; } DIR;
struct dirent { char d_name[256]; };
DIR *opendir(const char *);
struct dirent *readdir(DIR *);
int closedir(DIR *);
#endif
