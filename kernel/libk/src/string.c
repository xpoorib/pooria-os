/* Freestanding string/memory routines ("klibk", -fno-builtin). */
#include <string.h>
#include <stddef.h>
#include <stdint.h>

void *memcpy(void *dest, const void *src, size_t n) {
  unsigned char *d = (unsigned char *)dest;
  const unsigned char *s = (const unsigned char *)src;
  for (size_t i = 0; i < n; i++) d[i] = s[i];
  return dest;
}

void *memmove(void *dest, const void *src, size_t n) {
  unsigned char *d = (unsigned char *)dest;
  const unsigned char *s = (const unsigned char *)src;
  if (d == s) return dest;
  if (d < s) {
    for (size_t i = 0; i < n; i++) d[i] = s[i];
  } else {
    for (size_t i = n; i > 0; i--) d[i - 1] = s[i - 1];
  }
  return dest;
}

void *memset(void *s, int c, size_t n) {
  unsigned char *p = (unsigned char *)s;
  for (size_t i = 0; i < n; i++) p[i] = (unsigned char)c;
  return s;
}

int memcmp(const void *s1, const void *s2, size_t n) {
  const unsigned char *a = (const unsigned char *)s1;
  const unsigned char *b = (const unsigned char *)s2;
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i]) return (int)a[i] - (int)b[i];
  }
  return 0;
}

void *memchr(const void *s, int c, size_t n) {
  const unsigned char *p = (const unsigned char *)s;
  unsigned char want = (unsigned char)c;
  for (size_t i = 0; i < n; i++)
    if (p[i] == want) return (void *)(p + i);
  return NULL;
}

size_t strlen(const char *s) {
  size_t n = 0;
  while (s[n]) n++;
  return n;
}

size_t strnlen(const char *s, size_t maxlen) {
  size_t n = 0;
  while (n < maxlen && s[n]) n++;
  return n;
}

char *strcpy(char *dest, const char *src) {
  size_t i = 0;
  while ((dest[i] = src[i]) != 0) i++;
  return dest;
}

char *strncpy(char *dest, const char *src, size_t n) {
  size_t i = 0;
  for (; i < n && src[i]; i++) dest[i] = src[i];
  for (; i < n; i++) dest[i] = 0;
  return dest;
}

char *strcat(char *dest, const char *src) {
  size_t d = strlen(dest), i = 0;
  while ((dest[d + i] = src[i]) != 0) i++;
  return dest;
}

char *strncat(char *dest, const char *src, size_t n) {
  size_t d = strlen(dest), i = 0;
  while (i < n && src[i]) { dest[d + i] = src[i]; i++; }
  dest[d + i] = 0;
  return dest;
}

int strcmp(const char *s1, const char *s2) {
  const unsigned char *a = (const unsigned char *)s1;
  const unsigned char *b = (const unsigned char *)s2;
  while (*a && *a == *b) { a++; b++; }
  return (int)*a - (int)*b;
}

int strncmp(const char *s1, const char *s2, size_t n) {
  const unsigned char *a = (const unsigned char *)s1;
  const unsigned char *b = (const unsigned char *)s2;
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    if (a[i] == 0) return 0;
  }
  return 0;
}

char *strchr(const char *s, int c) {
  char want = (char)c;
  for (;; s++) {
    if (*s == want) return (char *)s;
    if (*s == 0) return NULL;
  }
}

char *strrchr(const char *s, int c) {
  char want = (char)c;
  const char *last = NULL;
  for (;; s++) {
    if (*s == want) last = s;
    if (*s == 0) return (char *)last;
  }
}

char *strstr(const char *haystack, const char *needle) {
  if (!*needle) return (char *)haystack;
  size_t nl = strlen(needle);
  for (const char *p = haystack; *p; p++) {
    if (memcmp(p, needle, nl) == 0) return (char *)p;
  }
  return NULL;
}

size_t strspn(const char *s, const char *accept) {
  size_t n = 0;
  for (; s[n]; n++) {
    const char *p = accept;
    while (*p && *p != s[n]) p++;
    if (!*p) break;
  }
  return n;
}

size_t strcspn(const char *s, const char *reject) {
  size_t n = 0;
  for (; s[n]; n++) {
    const char *p = reject;
    while (*p && *p != s[n]) p++;
    if (*p) break;
  }
  return n;
}

char *strpbrk(const char *s, const char *accept) {
  for (; *s; s++) {
    const char *p = accept;
    while (*p && *p != *s) p++;
    if (*p) return (char *)s;
  }
  return NULL;
}

char *strerror(int errnum) {
  (void)errnum;
  return "Unknown error";
}
