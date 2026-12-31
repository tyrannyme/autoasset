#define _GNU_SOURCE
// The fonts travel inside the program. A window takes a font by its file name,
// so each one is written where only this program looks.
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
static const struct { const unsigned char *at; size_t size; } fonts[] = {
    {body, sizeof body}, {strong, sizeof strong}, {heavy, sizeof heavy}, {icons, sizeof icons}};
#ifdef _WIN32
#include <windows.h>
static int keep(const unsigned char *at, size_t size, int32_t n, char *out, size_t cap) {
  wchar_t dir[MAX_PATH], path[MAX_PATH + 64];
  DWORD got = GetTempPathW(MAX_PATH, dir);
  if (!got || got >= MAX_PATH) return -1;
  swprintf(path, MAX_PATH + 64, L"%lsauto-look-%lu-%d.ttf", dir, GetCurrentProcessId(), n);
  HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
  if (f == INVALID_HANDLE_VALUE) return -1;
  DWORD wrote = 0;
  BOOL ok = WriteFile(f, at, (DWORD)size, &wrote, NULL) && wrote == size;
  CloseHandle(f);
  if (!ok) return -1;
  int n8 = WideCharToMultiByte(CP_UTF8, 0, path, -1, out, (int)cap, NULL, NULL);
  for (int i = 0; i < n8; i++) if (out[i] == '\\') out[i] = '/';
  return n8 > 0 ? n8 - 1 : -1;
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
  return snprintf(out, cap, "/proc/self/fd/%d", f);
}
#endif
// Font n of ours (0 to 3). Its file name goes to out; the length comes back, or -1.
int32_t look_font(int32_t n, char *out, uint64_t cap) {
  if (n < 0 || n > 3) return -1;
  return keep(fonts[n].at, fonts[n].size, n, out, cap);
}
// The same for a font a tool brings along.
int32_t look_font_of(const char *at, uint64_t size, int32_t n, char *out, uint64_t cap) {
  return keep((const unsigned char *)at, size, 100 + n, out, cap);
}
