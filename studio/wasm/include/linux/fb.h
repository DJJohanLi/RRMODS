#ifndef STUDIO_FB_H
#define STUDIO_FB_H
/* The fields and requests RRMODS uses (platform/display.c, browse/probe.c); fb1 answers in screen_host.c. */
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOPUT_VSCREENINFO 0x4601
#define FBIOGET_FSCREENINFO 0x4602
#define FBIOBLANK 0x4611
#define FB_ACTIVATE_NOW 0
#define FB_BLANK_UNBLANK 0
#define FB_BLANK_POWERDOWN 4
struct fb_var_screeninfo { unsigned xres, yres, xres_virtual, yres_virtual, xoffset, yoffset, bits_per_pixel, activate; };
struct fb_fix_screeninfo { char id[16]; unsigned smem_len, line_length; };
#endif
