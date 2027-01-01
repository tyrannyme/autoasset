// Browser faces are loaded from the same files through FontFace.
#ifndef __wasm__
#define _GNU_SOURCE
// DirectWrite accepts embedded bytes. Linux uses an anonymous file
// descriptor since FreeType may reopen the face long after registration.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static const unsigned char body[] = {
#embed "fonts/text-500.ttf"
};
static const unsigned char strong[] = {
#embed "fonts/text-600.ttf"
};
static const unsigned char heavy[] = {
#embed "fonts/text-700.ttf"
};
static const unsigned char icons[] = {
#embed "fonts/icons.ttf"
};
static const unsigned char large[] = {
#embed "fonts/text-large.ttf"
};
static const struct { const unsigned char *at; size_t size; } fonts[] = {
    {body, sizeof body}, {strong, sizeof strong}, {heavy, sizeof heavy}, {icons, sizeof icons}, {large, sizeof large}};
#if defined(_WIN32) || defined(__APPLE__)
static int keep(const unsigned char *at, size_t size, int32_t n, char *out, size_t cap) {
  (void)n;
  if (size > INT32_MAX) return -1;
  if (size <= cap) memcpy(out, at, size);
  return (int)size;
}
#else
#include <sys/mman.h>
#include <unistd.h>
static int keep(const unsigned char *at, size_t size, int32_t n, char *out, size_t cap) {
  (void)n;
  int f = memfd_create("auto-look", MFD_CLOEXEC);
  if (f < 0) return -1;
  for (size_t done = 0; done < size;) {
    ssize_t got = write(f, at + done, size - done);
    if (got <= 0) { close(f); return -1; }
    done += (size_t)got;
  }
  int len = snprintf(out, cap, "/proc/self/fd/%d", f);
  if (len < 0 || (size_t)len >= cap) { close(f); return -1; }
  return len;
}
#endif
// Return the required size. If it fits, write the specification to out.
int32_t look_font(int32_t n, char *out, uint64_t cap) {
  if (n < 0 || n > 4) return -1;
  return keep(fonts[n].at, fonts[n].size, n, out, cap);
}
// The same for a font a tool brings along.
int32_t look_font_of(const char *at, uint64_t size, int32_t n, char *out, uint64_t cap) {
  return keep((const unsigned char *)at, size, 100 + n, out, cap);
}
#endif

#ifndef __wasm__
// Unlike the host's font specification, the outline reader needs the bytes themselves.
int32_t look_type_bytes(int32_t n, unsigned char *out, size_t cap) {
    if ((n<16 || n>18) && n!=22) return 0;
    int i=n==22?4:n-16;
    size_t size=fonts[i].size;
    if (size<=cap) memcpy(out,fonts[i].at,size);
    return (int32_t)size;
}
#endif
