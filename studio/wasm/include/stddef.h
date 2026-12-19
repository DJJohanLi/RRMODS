#ifndef STUDIO_STDDEF_H
#define STUDIO_STDDEF_H
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
typedef __WCHAR_TYPE__ wchar_t;
typedef long double max_align_t;
#define NULL ((void *)0)
#define offsetof(t, f) __builtin_offsetof(t, f)
#endif
