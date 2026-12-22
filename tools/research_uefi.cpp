// SPDX-License-Identifier: 0BSD
// x86-64 UEFI front end for the M11 research CD. All measurements describe
// firmware-visible devices, including virtual devices when running in a VM.
#include "../firmware/efi.hpp"
#include "../firmware/signed/boot_services.hpp"

static constexpr u64 unsupported = 0x8000000000000003ULL;
static constexpr u64 noMemory = 0x8000000000000009ULL;

static void metric(const char *label, u64 value) {
  char row[72];
  unsigned i = 0;
  while (*label && i < 50)
    row[i++] = *label++;
  unsigned first = i;
  do {
    row[i++] = '0' + value % 10;
    value /= 10;
  } while (value);
  for (unsigned j = first, k = i - 1; j < k; ++j, --k) {
    char tmp = row[j];
    row[j] = row[k];
    row[k] = tmp;
  }
  row[i] = 0;
  line(row, 15);
}

static void processors() {
  // PI 1.8, 13.4.2. MP Services may be absent on single-processor systems.
  Guid id{0x3fdda605, 0xa76e, 0x4f46, {0xad, 0x29, 0x12, 0xf4, 0x53, 0x1b, 0x3d, 0x08}};
  Fn *mp = nullptr;
  u64 total = 0, enabled = 0;
  if (!bs[37](&id, nullptr, &mp) && mp && !mp[0](mp, &total, &enabled) &&
      enabled && enabled <= total) {
    metric("  Logical processors     ", total);
    metric("  Enabled processors     ", enabled);
  } else {
    line("  Processor count        unavailable");
  }
}

static void memory() {
  // Report free conventional pages only. The signed kernel still obtains its
  // own fresh map before ExitBootServices. This call never uses its map key.
  alignas(8) static u8 buf[256 * 1024];
  u64 bytes = sizeof(buf), key = 0, step = 0, pages = 0;
  u32 version = 0;
  using namespace boot_services;
  auto getMap = reinterpret_cast<GetMemoryMap>(bs[4]);
  if (getMap(&bytes, buf, &key, &step, &version) || version != 1 || !bytes ||
      bytes > sizeof(buf) || step < sizeof(Descriptor) || step % 8 || bytes % step) {
    line("  Memory map             unavailable");
    return;
  }
  for (u64 i = 0; i < bytes; i += step) {
    const auto &entry = *reinterpret_cast<const Descriptor *>(buf + i);
    if (entry.type == 7 && !(entry.attributes >> 63)) {
      if (!entry.pages || entry.pages > (~u64(0) / pageBytes) - pages) {
        line("  Memory map             invalid");
        return;
      }
      pages += entry.pages;
    }
  }
  metric("  Free RAM (MiB)         ", pages / 256);
  metric("  Memory regions         ", bytes / step);
}

static void storage() {
  // Count firmware-published NVMe controller interfaces. No disk commands.
  Guid id{0x52c78312, 0x8edc, 0x4233, {0x98, 0xf2, 0x1a, 0x1a, 0xa5, 0xe3, 0x88, 0xa5}};
  u64 count = 0;
  void **handles = nullptr;
  u64 result = bs[36](2, &id, nullptr, &count, &handles); // ByProtocol
  if (!result || result == 0x800000000000000eULL) {
    metric("  NVMe interfaces        ", result ? 0 : count);
    if (!result && handles)
      bs[6](handles);
  } else {
    line("  NVMe interfaces        unavailable");
  }
}

static void display() {
  Guid id{0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
  Graphics *g = nullptr;
  if (!bs[37](&id, nullptr, &g) && g && g->mode && g->mode->info) {
    metric("  Display width (px)     ", g->mode->info[1]);
    metric("  Display height (px)    ", g->mode->info[2]);
  } else {
    line("  Firmware display       unavailable");
  }
}

// Load the unchanged M11 loader through its full device path on this same
// volume. Firmware policy applies to both EFI files. Never retry a refusal.
static u64 startM11(void *parent) {
  Guid loadedId{0x5b1b31a1, 0x9562, 0x11d2, {0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
  Guid pathId{0x09576e91, 0x6d3f, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
  Guid utilityId{0x0379be4e, 0xd706, 0x437d, {0xb0, 0x37, 0xed, 0xb8, 0x2f, 0xb7, 0x72, 0xa4}};
  struct LoadedImage {
    u32 revision;
    void *parent, *system, *device;
  } *loaded = nullptr;
  void *devicePath = nullptr;
  Fn *utility = nullptr;
  if (bs[16](parent, &loadedId, &loaded) || !loaded || !loaded->device ||
      bs[16](loaded->device, &pathId, &devicePath) || !devicePath ||
      bs[37](&utilityId, nullptr, &utility) || !utility)
    return unsupported;
  struct FilePath {
    u8 type, subtype;
    u16 length;
    wchar_t path[sizeof(L"\\EFI\\BOOT\\M11.EFI") / sizeof(wchar_t)];
  };
  static FilePath file{4, 4, sizeof(FilePath), L"\\EFI\\BOOT\\M11.EFI"};
  auto path = reinterpret_cast<void *>(utility[3](devicePath, &file));
  if (!path)
    return noMemory;
  void *child = nullptr;
  u64 status = bs[22](0, parent, path, nullptr, 0ULL, &child);
  bs[6](path);
  if (status)
    return status;
  return bs[23](child, nullptr, nullptr);
}

extern "C" u64 efi_main(void *parent, u64 *system) {
  if (!system || system[0] != 0x5453595320494249ULL || !system[8] || !system[12])
    return unsupported;
  bs = reinterpret_cast<Fn *>(system[12] + 24);
  screen = reinterpret_cast<Console *>(system[8]);
  screen->clear(screen);
  line("  XSX Workstation    /    UEFI hardware report    /    M11 research", 31);
  line("");
  processors();
  memory();
  storage();
  display();
  line("");
  line("  Starting the signed M11 research kernel...", 11);
  bs[28](2000000ULL);
  u64 status = startM11(parent);
  line("  M11 did not complete. Check the EFI image and firmware policy.", 12);
  return status ? status : unsupported;
}
