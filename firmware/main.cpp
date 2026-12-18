// SPDX-License-Identifier: 0BSD
#include "efi.hpp"
alignas(4096) u8 sector[512], backup[512];
u64 partitionOffset(Disk *disk) {
  return disk->media->last == 16779263 ? 2048 : 0;
}
bool inspect(Disk *disk) {
  auto m = disk->media;
  if (!m->present || m->partition || (!m->readonly && !partitionOffset(disk)) ||
      m->size != 512 || m->last < 2048 || m->align > 4096)
    return false;
  if (disk->read(disk, m->id, partitionOffset(disk), 512ULL, sector) ||
      disk->read(disk, m->id, m->last, 512ULL, backup))
    return false;
  for (int i = 0; i < 512; i++)
    if (sector[i] != backup[i])
      return false;
  for (int i = 0; i < 8; i++)
    if (sector[3 + i] != "NTFS    "[i])
      return false;
  return sector[510] == 85 && sector[511] == 170 && sector[11] == 0 &&
         sector[12] == 2 && sector[13] == 8;
}
#ifdef XSX_RECOVERY
#include "recovery.hpp"
#endif
bool enumerate(Guid id, bool pci) {
  u64 count = 0;
  void **handles = nullptr;
  if (bs[36](2, &id, nullptr, &count, &handles))
    return false;
  bool found = false;
  for (u64 i = 0; i < count; i++) {
    void *p = nullptr;
    if (bs[16](handles[i], &id, &p))
      continue;
    if (pci) {
      auto io = static_cast<Fn *>(p);
      u64 seg, b, d, f;
      u32 ids;
      if (io[14](p, &seg, &b, &d, &f) || io[6](p, 2, 0, 1ULL, &ids))
        continue;
      char row[] = "     00:00.0     0000 : 0000";
      hex(row + 5, b, 2);
      hex(row + 8, d, 2);
      hex(row + 11, f, 1);
      hex(row + 17, ids, 4);
      hex(row + 24, ids >> 16, 4);
      line(row);
      found = true;
    } else if (inspect(static_cast<Disk *>(p))) {
#ifdef XSX_RECOVERY
      recovery::volume = static_cast<Disk *>(p);
#endif
      char row[] = "     0000 MiB    512 B sectors    4 KiB clusters";
      number(row + 5, (static_cast<Disk *>(p)->media->last + 1 -
                       partitionOffset(static_cast<Disk *>(p))) /
                          2048);
      line(row);
      found = true;
    }
  }
  bs[6](handles);
  return found;
}
extern "C" u64 efi_main(void *, u64 *system) {
  if (system[0] != 0x5453595320494249ULL)
    stop(2);
  bs = reinterpret_cast<Fn *>(system[12] + 24);
  screen = reinterpret_cast<Console *>(system[8]);
  screen->color(screen, 7);
  screen->clear(screen);
  screen->visible(screen, 0);
#ifdef XSX_RECOVERY
  line("  XSX-VM    /    XBOX RECOVERY DIAGNOSTICS                      M10  ",
       31);
#else
  line("  XSX-VM    /    FIRMWARE LAB                                   M08  ",
       31);
#endif
  line("");
  line("  01   EDK II  /  BOOTX64.EFI                                    OK",
       11);
  Guid gop{0x9042a9de,
           0x23dc,
           0x4a38,
           {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
  Graphics *g = nullptr;
  bool display = !bs[37](&gop, nullptr, &g);
  if (display) {
    char row[] = "     GOP   0000 x 0000";
    number(row + 11, g->mode->info[1]);
    number(row + 18, g->mode->info[2]);
    line(row);
    // Draw a cyan rule via Graphics Output Protocol video fill.
    u32 pixel = 0x29c6ce;
    display = !g->blt(g, &pixel, 0, 0ULL, 0ULL, 0ULL, 0ULL,
                      u64(g->mode->info[1]), 4ULL, 0ULL);
  }
  bs[28](400000ULL);
  line("  02   PCI BUS   /   VENDOR : DEVICE", 11);
  bool pci = enumerate({0x4cf5b200,
                        0x68b8,
                        0x4ca5,
                        {0x9e, 0xec, 0xb2, 0x3e, 0x3f, 0x50, 0x02, 0x9a}},
                       true);
  bs[28](500000ULL);
  line("  03   RECOVERY MEDIA   /   READ TEST", 11);
  bool media = enumerate({0x964e5b21,
                          0x6459,
                          0x11d2,
                          {0x8e, 0x39, 0, 0xa0, 0xc9, 0x69, 0x72, 0x3b}},
                         false);
  if (media)
    line("     NTFS primary and backup boot sectors match", 10);
  else
    line("     No matching NTFS recovery volume", 12);
  if (!pci)
    line("     PCI enumeration failed", 12);
  if (!display)
    line("     Graphics output failed", 12);
  bool ok = display && pci && media;
  line("");
#ifdef XSX_RECOVERY
  if (ok) {
    recovery::probe();
    line("  05   HALTED    No authenticated Xbox OS loader available", 14);
    line("     XVD signatures unchecked. No payload executed.", 7);
  } else
    line("  STOP     Firmware checks failed", 12);
#else
  line(ok ? "  READY    Firmware checks passed"
          : "  STOP     Firmware checks failed",
       ok ? 10 : 12);
#endif
  line("  Xbox OS has not started. Press Enter to shut down.", 15);
  if (ok)
    logline("XSX PASS");
  auto input = reinterpret_cast<Fn *>(system[6]);
  for (;;) {
    u16 key[2];
    if (!input[1](input, key) && key[1] == 13)
      stop(ok ? 0 : 2);
    bs[28](30000ULL);
  }
}
