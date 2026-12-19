/* libc.c -- RRMODS Studio: the few C library functions the WebAssembly build
 * needs (strings, formatting, mathematics, a small allocator). Freestanding, no
 * imports. Formatting covers %d %i %u %x %c %s %p %f %g %%, the l/ll/z/h
 * lengths, '-' '0' '+' flags, width and precision. sinf and the like are only
 * for RRMODS' tables and settings: Studio plays no sound.
 * Copyright (C) 2026 Johan Li and contributors.
 * GPL-3.0-or-later.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

int errno;

size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    while (n--) *a++ = *b++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else while (n--) a[n] = b[n];
    return d;
}

int memcmp(const void *x, const void *y, size_t n)
{
    const unsigned char *a = x, *b = y;
    for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
    return 0;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    }
    return 0;
}

static int fold(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = fold((unsigned char)*a), y = fold((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return NULL;
    }
}

char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    for (;; s++) {
        if (*s == (char)c) last = s;
        if (!*s) return (char *)last;
    }
}

void *memchr(const void *s, int c, size_t n)
{
    for (const unsigned char *p = s; n; n--, p++) if (*p == (unsigned char)c) return (void *)p;
    return NULL;
}
size_t strnlen(const char *s, size_t n) { size_t k = 0; while (k < n && s[k]) k++; return k; }
char *strncpy(char *d, const char *s, size_t n)
{
    size_t k = 0;
    for (; k < n && s[k]; k++) d[k] = s[k];
    for (; k < n; k++) d[k] = 0;
    return d;
}
char *strcpy(char *d, const char *s) { memcpy(d, s, strlen(s) + 1); return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strncat(char *d, const char *s, size_t n) { size_t at = strlen(d), k = strnlen(s, n); memcpy(d + at, s, k); d[at + k] = 0; return d; }
size_t strcspn(const char *s, const char *set) { size_t n = 0; while (s[n] && !strchr(set, s[n])) n++; return n; }
size_t strspn(const char *s, const char *set) { size_t n = 0; while (s[n] && strchr(set, s[n])) n++; return n; }
int strcasecmp(const char *a, const char *b) { return strncasecmp(a, b, (size_t)-1); }
char *strtok_r(char *s, const char *set, char **at)
{
    if (!s) s = *at;
    while (*s && strchr(set, *s)) s++;
    if (!*s) { *at = s; return NULL; }
    char *from = s;
    while (*s && !strchr(set, *s)) s++;
    if (*s) *s++ = 0;
    *at = s;
    return from;
}
char *strtok(char *s, const char *set) { static char *at; return strtok_r(s, set, &at); }
char *strerror(int e) { (void)e; return "not available in Studio"; }
long labs(long v) { return v < 0 ? -v : v; }
long strtol(const char *s, char **end, int base)
{
    long v = 0;
    int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    if ((base == 0 || base == 16) && s[0] == '0' && fold(s[1]) == 'x') { s += 2; base = 16; }
    if (!base) base = 10;
    for (;; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : fold(*s) >= 'a' && fold(*s) <= 'z' ? fold(*s) - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}
unsigned long strtoul(const char *s, char **end, int base) { return (unsigned long)strtol(s, end, base); }
int atoi(const char *s) { return (int)strtol(s, NULL, 10); }

char *strstr(const char *h, const char *n)
{
    size_t len = strlen(n);
    for (; *h; h++) if (!strncmp(h, n, len)) return (char *)h;
    return len ? NULL : (char *)h;
}

int abs(int v) { return v < 0 ? -v : v; }

/* ------------------------------ formatting ------------------------------ */
typedef struct { char *buf; size_t size, len; } out_t;

static void put(out_t *o, char c)
{
    if (o->len + 1 < o->size) o->buf[o->len] = c;
    o->len++;
}

static void pad(out_t *o, char c, int n) { while (n-- > 0) put(o, c); }

static void number(out_t *o, unsigned long long v, int neg, unsigned base, int upper,
                   int width, int prec, int left, int zero, int plus)
{
    char digits[24];
    int n = 0;
    const char *set = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do { digits[n++] = set[v % base]; v /= base; } while (v);
    int sign = neg || plus;
    int zeros = prec > n ? prec - n : 0;
    int total = sign + zeros + n;
    if (zero && !left && prec < 0 && width > total) { zeros += width - total; total = width; }
    if (!left) pad(o, ' ', width - total);
    if (sign) put(o, neg ? '-' : '+');
    pad(o, '0', zeros);
    while (n) put(o, digits[--n]);
    if (left) pad(o, ' ', width - total);
}

static void decimal(out_t *o, double v, int width, int prec, int left, int zero, int plus, int short_form)
{
    char t[40];
    int n = 0, neg = v < 0;
    if (v != v) { pad(o, ' ', width - 3); put(o, 'n'); put(o, 'a'); put(o, 'n'); return; }
    if (neg) v = -v;
    if (prec < 0) prec = 6;
    if (prec > 9) prec = 9;
    if (short_form) {                             /* %g: significant digits, no trailing zeros */
        int before = 1;
        for (double x = v; x >= 10; x /= 10) before++;
        prec = prec > before ? prec - before : 0;
    }
    unsigned long long scale = 1;
    for (int i = 0; i < prec; i++) scale *= 10;
    if (v > 9e9) v = 9e9;
    unsigned long long all = (unsigned long long)(v * (double)scale + 0.5), whole = all / scale, part = all % scale;
    if (short_form) while (prec && part % 10 == 0) { part /= 10; prec--; }
    for (int i = 0; i < prec; i++) { t[n++] = (char)('0' + part % 10); part /= 10; }
    if (prec) t[n++] = '.';
    do { t[n++] = (char)('0' + whole % 10); whole /= 10; } while (whole);
    int total = n + (neg || plus);
    if (!left && !zero) pad(o, ' ', width - total);
    if (neg || plus) put(o, neg ? '-' : '+');
    if (!left && zero) pad(o, '0', width - total);
    while (n) put(o, t[--n]);
    if (left) pad(o, ' ', width - total);
}

int vsnprintf(char *buf, size_t size, const char *f, va_list ap)
{
    out_t o = { buf, size, 0 };
    for (; *f; f++) {
        if (*f != '%') { put(&o, *f); continue; }
        int left = 0, zero = 0, plus = 0, width = 0, prec = -1, lng = 0;
        for (f++; *f == '-' || *f == '0' || *f == '+' || *f == ' ' || *f == '#'; f++) {
            if (*f == '-') left = 1;
            if (*f == '0') zero = 1;
            if (*f == '+') plus = 1;
        }
        if (*f == '*') { width = va_arg(ap, int); f++; }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            prec = 0;
            f++;
            if (*f == '*') { prec = va_arg(ap, int); f++; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        while (*f == 'l' || *f == 'h' || *f == 'z') { if (*f == 'l') lng++; f++; }
        switch (*f) {
        case 'd': case 'i': {
            long long v = lng >= 2 ? va_arg(ap, long long) : lng ? va_arg(ap, long) : va_arg(ap, int);
            number(&o, v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v, v < 0, 10, 0,
                   width, prec, left, zero, plus);
            break;
        }
        case 'u': case 'x': case 'X': {
            unsigned long long v = lng >= 2 ? va_arg(ap, unsigned long long)
                                 : lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            number(&o, v, 0, *f == 'u' ? 10 : 16, *f == 'X', width, prec, left, zero, 0);
            break;
        }
        case 'f': case 'g': decimal(&o, va_arg(ap, double), width, prec, left, zero, plus, *f == 'g'); break;
        case 'p': put(&o, '0'); put(&o, 'x'); number(&o, va_arg(ap, unsigned), 0, 16, 0, 0, -1, 0, 0, 0); break;
        case 'c': {
            char c = (char)va_arg(ap, int);
            if (!left) pad(&o, ' ', width - 1);
            put(&o, c);
            if (left) pad(&o, ' ', width - 1);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = 0;
            while (s[n] && (prec < 0 || n < prec)) n++;
            if (!left) pad(&o, ' ', width - n);
            for (int i = 0; i < n; i++) put(&o, s[i]);
            if (left) pad(&o, ' ', width - n);
            break;
        }
        case '%': put(&o, '%'); break;
        default: put(&o, '?'); break;    /* unsupported: visible, never a crash */
        }
        if (!*f) break;
    }
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int snprintf(char *buf, size_t size, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int n = vsnprintf(buf, size, f, ap);
    va_end(ap);
    return n;
}

/* ------------------------------- memory --------------------------------- */
/* First fit over linear memory: blocks lie one after another, each with its
 * size and whether it is used; free blocks next to each other are joined. */
extern unsigned char __heap_base;
typedef struct { size_t size, used; } block_t;             /* size: the bytes after this header */
static uintptr_t g_end;                                    /* end of the last block */
#define HEAP ((((uintptr_t)&__heap_base) + 15) & ~(uintptr_t)15)
#define NEXT(b) ((block_t *)((uintptr_t)((b) + 1) + (b)->size))

void *malloc(size_t n)
{
    if (n > 0x40000000u) return NULL;
    n = ((n + 15) & ~(size_t)15) + 8;                      /* with the 8-byte header: data stays 16-aligned */
    if (!g_end) g_end = HEAP + 8;
    for (block_t *b = (block_t *)(HEAP + 8); (uintptr_t)b < g_end; b = NEXT(b)) {
        if (b->used) continue;
        while ((uintptr_t)NEXT(b) < g_end && !NEXT(b)->used) b->size += sizeof *b + NEXT(b)->size;
        if (b->size < n) continue;
        if (b->size >= n + sizeof *b + 24) {
            size_t rest = b->size - n - sizeof *b;
            b->size = n;
            *NEXT(b) = (block_t){ rest, 0 };
        }
        b->used = 1;
        return b + 1;
    }
    uintptr_t end = g_end + sizeof(block_t) + n;
    size_t have = __builtin_wasm_memory_size(0) * 65536u;
    if (end > have && __builtin_wasm_memory_grow(0, (end - have + 65535) / 65536) == (size_t)-1) return NULL;
    block_t *b = (block_t *)g_end;
    *b = (block_t){ n, 1 };
    g_end = end;
    return b + 1;
}
void *calloc(size_t n, size_t each)
{
    if (each && n > (size_t)-1 / each) return NULL;
    void *p = malloc(n * each);
    if (p) memset(p, 0, n * each);
    return p;
}
void free(void *p) { if (p) ((block_t *)p - 1)->used = 0; }
void *realloc(void *p, size_t n)
{
    if (!p) return malloc(n);
    size_t had = ((block_t *)p - 1)->size;
    if (n <= had) return p;
    void *q = malloc(n);
    if (q) { memcpy(q, p, had); free(p); }
    return q;
}

/* ----------------------------- mathematics ------------------------------ */
double fabs(double v) { return v < 0 ? -v : v; }
double sqrt(double v) { return __builtin_sqrt(v); }
float fabsf(float v) { return v < 0 ? -v : v; }
float sqrtf(float v) { return __builtin_sqrtf(v); }
double exp(double v)
{
    if (v > 700) v = 700;
    if (v < -700) return 0;
    int k = (int)(v / 0.6931471805599453 + (v < 0 ? -0.5 : 0.5));
    double r = v - k * 0.6931471805599453, term = 1, sum = 1;
    for (int i = 1; i < 18; i++) { term *= r / i; sum += term; }
    for (; k > 0; k--) sum *= 2;
    for (; k < 0; k++) sum *= 0.5;
    return sum;
}
double log(double v)
{
    if (v <= 0) return -1e308;
    int k = 0;
    while (v > 1.5) { v *= 0.5; k++; }
    while (v < 0.75) { v *= 2; k--; }
    double y = (v - 1) / (v + 1), term = y, sum = y;
    for (int i = 3; i < 60; i += 2) { term *= y * y; sum += term / i; }
    return 2 * sum + k * 0.6931471805599453;
}
double log10(double v) { return log(v) / 2.302585092994046; }
double pow(double a, double b) { return a == 0 ? (b == 0 ? 1 : 0) : exp(b * log(a)); }
double sin(double v)
{
    const double turn = 6.283185307179586;
    v -= turn * (double)(long long)(v / turn);
    if (v > turn / 2) v -= turn;
    if (v < -turn / 2) v += turn;
    double term = v, sum = v;
    for (int i = 1; i < 14; i++) { term *= -v * v / ((2 * i) * (2 * i + 1)); sum += term; }
    return sum;
}
double cos(double v) { return sin(v + 1.5707963267948966); }
float sinf(float v) { return (float)sin(v); }
float cosf(float v) { return (float)cos(v); }
float tanf(float v) { return (float)(sin(v) / cos(v)); }
float expf(float v) { return (float)exp(v); }
float powf(float a, float b) { return (float)pow(a, b); }
float log10f(float v) { return (float)log10(v); }

/* -------------------------------- qsort --------------------------------- */
/* A heapsort like third_party/xz/upstream/pdb/pdb.c sort(): no
 * allocation, constant stack. Not stable; every comparator Studio passes is a
 * total order (ties broken by id), so the result matches any correct qsort. */
static void qs_swap(unsigned char *a, unsigned char *b, size_t size)
{
    for (size_t i = 0; i < size; i++) { unsigned char t = a[i]; a[i] = b[i]; b[i] = t; }
}
static void qs_sift(unsigned char *p, size_t root, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    while (root < n / 2) {
        size_t child = root * 2 + 1;
        if (child + 1 < n && cmp(p + child * size, p + (child + 1) * size) < 0) child++;
        if (cmp(p + root * size, p + child * size) >= 0) break;
        qs_swap(p + root * size, p + child * size, size);
        root = child;
    }
}
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    unsigned char *p = base;
    for (size_t i = n / 2; i; --i) qs_sift(p, i - 1, n, size, cmp);
    for (size_t i = n; i > 1; --i) { qs_swap(p, p + (i - 1) * size, size); qs_sift(p, 0, i - 1, size, cmp); }
}
