#ifndef STUDIO_IOCTL_H
#define STUDIO_IOCTL_H
#define _IOC(dir, type, nr, size) ((unsigned)(dir) << 30 | (unsigned)(size) << 16 | (unsigned)(type) << 8 | (unsigned)(nr))
#define _IOW(type, nr, size) _IOC(1, type, nr, sizeof(size))
#define _IOWR(type, nr, size) _IOC(3, type, nr, sizeof(size))
#endif
