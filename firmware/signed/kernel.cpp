// SPDX-License-Identifier: 0BSD
#include "../efi.hpp"
#include "boot_services.hpp"
#ifdef SSD
#define MILESTONE "M15"
#elif defined(PLATFORM)
#define MILESTONE "M12"
#else
#define MILESTONE "M11"
#endif
struct VideoMode {
  u32 max, current;
  u32 *info;
  u64 size, base, bytes;
};
struct Video {
  Fn query, set, blt;
  VideoMode *mode;
};
static volatile u32 *pixels;
static u32 stride;
alignas(8) static u8 memoryMap[256 * 1024];
struct __attribute__((packed)) Gate {
  u16 low, cs;
  u8 ist, type;
  u16 mid;
  u32 high, reserved;
};
struct __attribute__((packed)) Table {
  u16 size;
  Gate *base;
};
alignas(16) static Gate gates[256];
extern "C" {
volatile u64 savedRip, savedFlags, savedAx;
void breakpoint();
}
asm(".text\n breakpoint:\n movq %rax,savedAx(%rip)\n movq (%rsp),%rax\n movq "
    "%rax,savedRip(%rip)\n movq 16(%rsp),%rax\n movq %rax,savedFlags(%rip)\n "
    "movq savedAx(%rip),%rax\n iretq\n");

void rect(int x, int y, int w, int h, u32 color) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++)
      pixels[j * stride + i] = color;
}
// Five columns per glyph, low bit at the top.
static const u8 glyphs[][5] = {
    {62, 65, 65, 65, 62},  {0, 66, 127, 64, 0},   {98, 81, 73, 73, 70},
    {34, 65, 73, 73, 54},  {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57},
    {62, 73, 73, 73, 48},  {1, 113, 9, 5, 3},     {54, 73, 73, 73, 54},
    {6, 73, 73, 73, 62},   {126, 9, 9, 9, 126},   {127, 73, 73, 73, 54},
    {62, 65, 65, 65, 34},  {127, 65, 65, 34, 28}, {127, 73, 73, 73, 65},
    {127, 9, 9, 9, 1},     {62, 65, 73, 73, 122}, {127, 8, 8, 8, 127},
    {0, 65, 127, 65, 0},   {32, 64, 64, 63, 0},   {127, 8, 20, 34, 65},
    {127, 64, 64, 64, 64}, {127, 2, 12, 2, 127},  {127, 4, 8, 16, 127},
    {62, 65, 65, 65, 62},  {127, 9, 9, 9, 6},     {62, 65, 81, 33, 94},
    {127, 9, 25, 41, 70},  {38, 73, 73, 73, 50},  {1, 1, 127, 1, 1},
    {63, 64, 64, 64, 63},  {31, 32, 64, 32, 31},  {127, 32, 24, 32, 127},
    {99, 20, 8, 20, 99},   {3, 4, 120, 4, 3},     {97, 81, 73, 69, 67}};
void draw(int x, int y, const char *s, int scale, u32 color) {
  for (; *s; s++, x += 6 * scale) {
    if (*s == ' ')
      continue;
    auto g = glyphs[*s <= '9' ? *s - '0' : 10 + *s - 'A'];
    for (int i = 0; i < 5; i++)
      for (int j = 0; j < 7; j++)
        if (g[i] & (1 << j))
          rect(x + i * scale, y + j * scale, scale, scale, color);
  }
}
void reg(int x, int y, const char *key, u64 v) {
  char str[17];
  hex(str, v, 16);
  str[16] = 0;
  draw(x, y, key, 2, 0x7fead3);
  draw(x + 100, y, str, 2, 0xffffff);
  logline(key);
  logline(str);
}
#ifdef PLATFORM
#include "platform.hpp"
#ifdef SSD
#include "ssd.hpp"
#endif
#endif
extern "C" u64 efi_main(void *image, u64 *system) {
  auto services = reinterpret_cast<Fn *>(system[12] + 24);
  Guid id{0x9042a9de,
          0x23dc,
          0x4a38,
          {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
  Video *g = nullptr;
  if (services[37](&id, nullptr, &g))
    stop(2);
  auto m = g->mode;
  auto info = m->info;
  u32 w = info[1], h = info[2];
  stride = info[8];
  if (info[3] != 1 || !m->base || w < 800 || h < 600 || stride < w ||
      u64(stride) * h > m->bytes / 4)
    stop(2);
  pixels = reinterpret_cast<volatile u32 *>(m->base);
  logline(MILESTONE " kernel entry");
#ifdef PLATFORM
  prepare(services, system);
  constexpr bool needArena = true;
#else
  constexpr bool needArena = false;
#endif
  auto map = boot_services::handoff(
      image, memoryMap, sizeof(memoryMap),
      reinterpret_cast<boot_services::GetMemoryMap>(services[4]),
      reinterpret_cast<boot_services::ExitBootServices>(services[26]), needArena);
  if (!map.size)
    stop(2);
  asm volatile("cli" ::: "memory");
  logline(MILESTONE " ExitBootServices OK");
  u16 cs;
  asm volatile("mov %%cs,%0" : "=r"(cs));
  u64 addr = reinterpret_cast<u64>(breakpoint);
  gates[3] = {u16(addr), cs, 0, 0x8e, u16(addr >> 16), u32(addr >> 32), 0};
  Table table{sizeof(gates) - 1, gates};
  asm volatile("lidt %0; mov $0x5853580b,%%eax; int3" ::"m"(table)
               : "rax", "memory");
  if (savedAx != 0x5853580b || !savedRip)
    stop(2);
  logline(MILESTONE " INT3 resumed");
#ifdef PLATFORM
  left = (w - 740) / 2;
  top = (h - 580) / 2;
  rect(0, 0, w, h, 0x0b1322);
  rect(left, top, 740, 580, 0x122239);
  rect(left, top, 740, 5, mint);
  message(34, "XSX VM    " MILESTONE "    ED25519 VERIFIED    UEFI EXITED");
#ifdef INSTALLER
  draw(left + 44, top + 78, "INSTALLING TO SSD", 5, white);
#elif defined(SSD)
  draw(left + 44, top + 78, "INTERNAL SSD BOOT", 5, white);
#else
  draw(left + 44, top + 78, "SIGNED KERNEL", 5, white);
#endif
  auto root = paging(map.arena);
  acpi();
  message(141, "PRIVATE PAGE TABLES    ACPI MADT VALID", muted);
  startCpus(root);
  rect(left + 44, top + 284, 652, 1, 0x39536a);
  initDisk();
#ifdef SSD
  storageBoot();
#else
  mediaProbe();
#endif
#else
  int x = (w - 720) / 2, y = (h - 460) / 2;
  rect(0, 0, w, h, 0x0b1322);
  rect(x, y, 720, 460, 0x122239);
  rect(x, y, 720, 5, 0x62e6bc);
  draw(x + 38, y + 38, "XSX VM    M11    DEVELOPMENT", 2, 0x7fead3);
  draw(x + 38, y + 86, "KERNEL ONLINE", 6, 0xffffff);
  draw(x + 38, y + 162, "ED25519 VERIFIED    UEFI SERVICES EXITED", 2,
       0x7fead3);
  rect(x + 38, y + 205, 644, 1, 0x39536a);
  draw(x + 38, y + 236, "INT3    BREAKPOINT CAPTURED AND RESUMED", 2, 0xffffff);
  reg(x + 38, y + 276, "RIP", savedRip);
  reg(x + 38, y + 306, "RAX", savedAx);
  reg(x + 38, y + 336, "RFLAGS", savedFlags);
  draw(x + 38, y + 405, "TEST COMPLETE    CLOSE WINDOW TO EXIT", 2, 0x99b5cf);
  logline("XSX PASS");
  for (;;)
    asm volatile("hlt");
#endif
}
