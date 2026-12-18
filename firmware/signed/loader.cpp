// SPDX-License-Identifier: 0BSD
#include "../efi.hpp"
#include "signed.inc"
extern "C" bool authenticate(const u8 *, u64, const u8 *, const u8 *, u8 *);
extern "C" void *memset(void *dst, int val, u64 n) {
  auto p = dst;
  asm volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(val) : "memory");
  return dst;
}
extern "C" void *memcpy(void *dst, const void *src, u64 n) {
  auto p = dst;
  asm volatile("rep movsb" : "+D"(p), "+S"(src), "+c"(n)::"memory");
  return dst;
}
extern "C" int memcmp(const u8 *p, const u8 *q, u64 n) {
  for (u64 i = 0; i < n; i++)
    if (p[i] != q[i])
      return int(p[i]) - q[i];
  return 0;
}
[[noreturn]] void fail(const char *why) {
  line(why, 12);
  bs[28](1500000ULL);
  stop(2);
}
u32 get(const u8 *p, int n = 4) {
  u32 v = 0;
  for (int i = 0; i < n; i++)
    v |= u32(p[i]) << (8 * i);
  return v;
}
// Narrow policy for our x64 PE32+ kernel. EDK II handles image mapping and
// fixups.
bool valid(const u8 *p, u64 size) {
  if (size < 256 || get(p, 2) != 0x5a4d)
    return false;
  auto off = get(p + 60);
  if (off > size - 264)
    return false;
  auto h = p + off;
  if (get(h) != 0x4550 || get(h + 4, 2) != 0x8664 || get(h + 20, 2) != 240 ||
      get(h + 24, 2) != 0x20b || get(h + 92, 2) != 10)
    return false;
  u32 n = get(h + 6, 2), entry = get(h + 40), limit = get(h + 80),
      end = get(h + 84);
  if (!n || n > 16 || end > size || off + 264 + 40 * n > end ||
      limit > 16 * 1024 * 1024 || get(h + 56) != 4096)
    return false;
  bool found = false;
  for (u32 i = 0; i < n; i++) {
    auto s = h + 264 + 40 * i;
    u32 va = get(s + 12), len = get(s + 8), raw = get(s + 16),
        pos = get(s + 20), flags = get(s + 36);
    u32 extent = len > raw ? len : raw;
    if (va % 4096 || va < end || va > limit || extent > limit - va ||
        pos > size || raw > size - pos)
      return false;
    if ((flags & 0xa0000000) == 0xa0000000)
      return false;
    if ((flags & 0x20000000) && entry >= va && entry - va < len &&
        entry - va < raw)
      found = true;
    end = va + extent;
  }
  return found;
}
static u8 candidate[sizeof(payload)];
extern "C" u64 efi_main(void *parent, u64 *system) {
  if (system[0] != 0x5453595320494249ULL)
    stop(2);
  bs = reinterpret_cast<Fn *>(system[12] + 24);
  screen = reinterpret_cast<Console *>(system[8]);
  screen->color(screen, 7);
  screen->clear(screen);
  screen->visible(screen, 0);
#ifdef SSD
  line("  XSX-VM     /     DEVELOPMENT SSD                              M15  ",
       31);
#elif defined(PLATFORM)
  line("  XSX-VM     /     PLATFORM INITIALIZATION                       M12  ",
       31);
#else
  line("  XSX-VM     /     DEVELOPMENT BOOT                              M11  ",
       31);
#endif
  line("");
  line("  01   ED25519   /   Pinned development public key", 11);
  u8 hash[32];
  memcpy(candidate, payload, sizeof(payload));
  candidate[sizeof(payload) / 2] ^= 1;
  if (authenticate(candidate, sizeof(candidate), anchor, signature, hash))
    fail("FAIL: tampered kernel accepted");
  line("       Modified kernel rejected", 10);
  bs[28](450000ULL);
#ifndef NEGATIVE_TEST
  candidate[sizeof(payload) / 2] ^= 1;
#endif
  if (!authenticate(candidate, sizeof(candidate), anchor, signature, hash))
    fail("BLOCKED: invalid kernel signature");
  line("       Signed kernel verified", 10);
  char digest[69] = "    ";
  for (int i = 0; i < 32; i++)
    hex(digest + 4 + 2 * i, hash[i], 2);
  line("  02   SHA-256   /   Kernel measurement", 11);
  line(digest, 15);
  if (!valid(candidate, sizeof(candidate)))
    fail("FAIL: PE policy");
  line("  03   PE32+     /   x64 entry and section permissions checked", 11);
  void *child = nullptr;
  if (bs[22](0, parent, nullptr, candidate, u64(sizeof(candidate)), &child))
    fail("FAIL: LoadImage");
  line("  04   UEFI      /   Starting signed kernel", 11);
  bs[28](750000ULL);
  bs[23](child, nullptr, nullptr);
  fail("FAIL: kernel returned");
}
// Probe each stack page for large Rust frames, preserving the allocation in
// RAX.
asm(R"(
.text
.globl __chkstk
__chkstk:
    lea 8(%rsp),%r11
    mov %rax,%r10
1:  cmp $4096,%r10
    jb 2f
    sub $4096,%r11
    testb $0,(%r11)
    sub $4096,%r10
    jmp 1b
2:  sub %r10,%r11
    testb $0,(%r11)
    ret
)");
