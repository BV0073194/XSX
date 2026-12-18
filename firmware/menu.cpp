// SPDX-License-Identifier: 0BSD
#include "efi.hpp"
struct Loaded {
  u32 revision;
  void *parent;
  void *system;
  void *device;
};
Guid loadedId{
    0x5b1b31a1, 0x9562, 0x11d2, {0x8e, 0x3f, 0, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
Guid pathId{
    0x09576e91, 0x6d3f, 0x11d2, {0x8e, 0x39, 0, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static u8 path[1024];
#ifdef INSPECTOR
// This marker is created only in the temporary SATA overlay for this boot.
bool markInspector(void *image) {
  Guid id{0x964e5b22,
          0x6459,
          0x11d2,
          {0x8e, 0x39, 0, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
  Loaded *l = nullptr;
  Fn *fs = nullptr, *root = nullptr, *marker = nullptr;
  if (bs[16](image, &loadedId, &l) || bs[16](l->device, &id, &fs) ||
      fs[1](fs, &root))
    return false;
  auto rc = root[1](root, &marker, L"\\SCAN.FLG", 0x8000000000000003ULL, 0ULL);
  if (!rc)
    rc = marker[2](marker);
  root[2](root);
  return !rc;
}
#endif
void launch(void *parent, const wchar_t *name) {
  Loaded *l = nullptr;
  u8 *device = nullptr;
  if (bs[16](parent, &loadedId, &l) || bs[16](l->device, &pathId, &device))
    stop(2);
  unsigned pos = 0;
  while (device[pos] != 127) {
    auto n = device[pos + 2] + 256 * device[pos + 3];
    if (n < 4 || pos + n > 768)
      stop(2);
    for (int j = 0; j < n; j++)
      path[pos + j] = device[pos + j];
    pos += n;
  }
  unsigned len = 0;
  while (name[len])
    len++;
  unsigned bytes = 4 + 2 * (len + 1);
  if (bytes > 250)
    stop(2);
  path[pos] = 4;
  path[pos + 1] = 4;
  path[pos + 2] = bytes;
  path[pos + 3] = 0;
  for (unsigned j = 0; j <= len; j++) {
    path[pos + 4 + j * 2] = name[j];
    path[pos + 5 + j * 2] = 0;
  }
  pos += bytes;
  path[pos] = 127;
  path[pos + 1] = 255;
  path[pos + 2] = 4;
  path[pos + 3] = 0;
  void *child = nullptr;
  auto rc = bs[22](0, parent, path, nullptr, 0ULL, &child);
  if (!rc)
    rc = bs[23](child, nullptr, nullptr);
  char error[] = "  EFI returned 0000000000000000";
  hex(error + 15, rc, 16);
  line(error, 12);
  bs[28](3500000ULL);
  stop(2);
}
extern "C" u64 efi_main(void *image, u64 *system) {
  if (system[0] != 0x5453595320494249ULL)
    stop(2);
  bs = reinterpret_cast<Fn *>(system[12] + 24);
  screen = reinterpret_cast<Console *>(system[8]);
  auto input = reinterpret_cast<Fn *>(system[6]);
  screen->color(screen, 7);
  screen->clear(screen);
  screen->visible(screen, 0);
#ifdef INSPECTOR
  line("  XSX-VM    /    BOOT MANAGER                                M14  ",
       31);
#else
  line("  XSX-VM    /    BOOT MANAGER                                M13  ",
       31);
#endif
  line("");
  line("  SELECT AN ENVIRONMENT", 15);
  line("  --------------------------------------------------------------", 8);
  line("");
  line("    1    Windows PE                                         ENTER", 11);
  line("         Locate Xbox recovery media and list update files");
  line("");
  line("    2    Signed development kernel", 11);
  line("         Verify signature and start eight processors");
  line("");
  line("    3    Recovery diagnostics", 11);
  line("         Inspect NTFS and XVD headers in UEFI");
  line("");
  line("  --------------------------------------------------------------", 8);
  line("  Q35     8 vCPUs     3 GiB RAM     NVMe writes discarded", 10);
  line("");
#ifdef INSPECTOR
  line("    4    Xbox recovery inspector    /    Windows PE", 11);
  line("         Check the hash tree of each XVD on the recovery drive");
  line("");
  line("  Press 1 through 4 to boot. Esc shuts down.", 15);
#else
  line("  Press 1, 2 or 3 to boot. Esc shuts down.", 15);
#endif
  logline("M13 MENU READY");
  for (;;) {
    u16 key[2];
    if (!input[1](input, key)) {
      if (key[0] == 23)
        stop(0);
#ifdef INSPECTOR
      if (key[1] == '4') {
        if (!markInspector(image)) {
          line("Cannot mark inspector boot", 12);
          stop(2);
        }
        logline("M14 INSPECTOR");
        launch(image, L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
      }
#endif
      if (key[1] == 13 || key[1] == '1') {
        logline("M13 PE");
        launch(image, L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
      }
      if (key[1] == '2') {
        logline("M13 KERNEL");
        launch(image, L"\\EFI\\BOOT\\LAB.EFI");
      }
      if (key[1] == '3') {
        logline("M13 RECOVERY");
        launch(image, L"\\EFI\\BOOT\\CHECK.EFI");
      }
    }
    bs[28](20000ULL);
  }
}
