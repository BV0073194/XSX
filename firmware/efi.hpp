// SPDX-License-Identifier: 0BSD
using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned;
using u64 = unsigned long long;
void logline(const char *s) {
  while (*s)
    asm volatile("outb %%al,%%dx" ::"a"(*s++), "d"(0x402));
  asm volatile("outb %%al,%%dx" ::"a"(10), "d"(0x402));
}
[[noreturn]] void stop(u32 code) {
  asm volatile("outl %%eax,%%dx" ::"a"(code), "d"(0xf4));
  for (;;)
    asm volatile("hlt");
}
// Minimal x64 UEFI ABI. Service slots start after the 24-byte table header.
struct Guid {
  u32 a;
  u16 b, c;
  u8 d[8];
};
using Fn = u64 (*)(...);
struct Console {
  Fn reset, write, test, query, mode, color, clear, cursor, visible;
};
struct Media {
  u32 id;
  u8 removable, present, partition, readonly, cache;
  u32 size, align;
  u64 last;
};
struct Disk {
  u64 revision;
  Media *media;
  Fn reset, read;
};
struct Graphics {
  Fn query, set, blt;
  struct Mode {
    u32 count, current;
    u32 *info;
  } *mode;
};
Console *screen;
Fn *bs;
void line(const char *s, u64 color = 7) {
  logline(s);
  wchar_t buf[96];
  unsigned n = 0;
  while (*s && n < 90)
    buf[n++] = *s++;
  buf[n++] = 13;
  buf[n++] = 10;
  buf[n] = 0;
  screen->color(screen, color);
  screen->write(screen, buf);
}
void hex(char *p, u64 value, int digits) {
  while (digits) {
    p[--digits] = "0123456789ABCDEF"[value & 15];
    value >>= 4;
  }
}
void number(char *p, u32 v) {
  for (int i = 3; i >= 0; --i) {
    p[i] = '0' + v % 10;
    v /= 10;
  }
}
