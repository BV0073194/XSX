// SPDX-License-Identifier: 0BSD
#pragma once
#include "../recovery_layout.hpp"

namespace recovery {
using namespace stage_layout;
Disk *volume;
alignas(4096) u8 scratch[4096];

void check(bool ok, u32 code) {
  if (ok)
    return;
  char message[] = "  STOP   Recovery read or format error 00";
  hex(message + sizeof(message) - 3, code, 2);
  line(message, 12);
  bs[28](5000000ULL);
  stop(2);
}

void read(u64 lba, u8 *buf, u32 bytes) {
  auto m = volume->media;
  lba += partitionOffset(volume);
  check(bytes && bytes <= sizeof(scratch) && !(bytes % 512) && lba <= m->last &&
            bytes / 512 - 1 <= m->last - lba,
        6);
  check(!volume->read(volume, m->id, lba, u64(bytes), buf), 1);
}
#include "../recovery_index.hpp"

void probe() {
  Entry files[count]{};
  auto sectors = volume->media->last + 1 - partitionOffset(volume);
  locateRecovery(sectors, files);
  line("  04   $SystemUpdate    /    XVD headers                 Size (KiB)",
       11);
  const char *names[] = {"updater.xvd", "ScarlettHost.xvd", "system.xvd"};
  for (u32 i = 0; i < count; i++) {
    auto &f = files[i];
    for (u32 k = 0; k < f.used; k++) {
      auto r = f.runs[k];
      check(r.lcn < sectors / 8 && r.clusters <= sectors / 8 - r.lcn, 6);
    }
    check(f.bytes >= sizeof(scratch), 6);
    read(f.runs[0].lcn * 8, scratch, sizeof(scratch));
    auto h = scratch + 512;
    for (int j = 0; j < 8; j++)
      check(h[j] == "msft-xvd"[j], 7);
    check(le(h + 8, 4) == 1 && le(h + 12, 4) == 3, 7);
    char row[] =
        "     ....................    msft-xvd   /   v3              .......";
    for (int j = 0; j < 20; j++)
      row[5 + j] = ' ';
    for (int j = 0; names[i][j]; j++)
      row[5 + j] = names[i][j];
    auto size = f.bytes / 1024;
    for (int j = sizeof(row) - 2; j >= int(sizeof(row)) - 8; --j) {
      row[j] = size ? '0' + size % 10 : ' ';
      size /= 10;
    }
    line(row, 10);
    bs[28](350000ULL);
  }
  logline("M10 XVD headers read");
}
} // namespace recovery
extern "C" void *memset(void *dst, int value, u64 n) {
  auto p = dst;
  asm volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(value) : "memory");
  return dst;
}
extern "C" void *memcpy(void *dst, const void *src, u64 n) {
  auto p = dst;
  asm volatile("rep movsb" : "+D"(p), "+S"(src), "+c"(n)::"memory");
  return dst;
}
