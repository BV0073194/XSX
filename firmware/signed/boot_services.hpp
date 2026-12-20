// SPDX-License-Identifier: 0BSD
#pragma once

// x64 UEFI 2.11, sections 7.2.3 and 7.4.6. Keep the last two firmware
// calls isolated so a retry cannot allocate memory or use console protocols.
namespace boot_services {
using Word = unsigned long long;
using GetMemoryMap = Word (*)(Word *, void *, Word *, Word *, unsigned *);
using ExitBootServices = Word (*)(void *, Word);
constexpr Word invalidParameter = 0x8000000000000002ULL;

// The Q35 kernel uses the first GiB as cacheable RAM. Leave the low MiB
// for legacy firmware and the application processor startup page.
constexpr Word pageBytes = 4096, arenaBytes = 64 * pageBytes;
struct Descriptor {
  unsigned type, padding;
  Word physical, virtualStart, pages, attributes;
};
static_assert(sizeof(Descriptor) == 40);

struct MemoryMap {
  Word size, step, arena = 0;
};

// The caller has checked the v1 layout and returned stride. The map is a
// byte buffer and firmware can append padding after each descriptor.
inline Word findArena(const void *buffer, Word size, Word step) {
  constexpr Word low = 0x100000, limit = 0x40000000;
  constexpr unsigned conventional = 7;
  constexpr Word runtime = 1ULL << 63;
  auto read = [buffer](Word offset) {
    Descriptor d;
    auto bytes = reinterpret_cast<unsigned char *>(&d);
    auto src = static_cast<const unsigned char *>(buffer) + offset;
    for (unsigned i = 0; i < sizeof(d); ++i)
      bytes[i] = src[i];
    return d;
  };
  Word arena = 0, owner = 0;
  for (Word offset = 0; offset < size; offset += step) {
    const auto d = read(offset);
    if (!d.pages || d.physical % pageBytes ||
        d.pages > (~Word(0) - d.physical) / pageBytes)
      return 0;
    if (arena || d.type != conventional || (d.attributes & runtime))
      continue;
    const Word start = d.physical < low ? low : d.physical;
    if (start <= limit - arenaBytes &&
        start + arenaBytes <= d.physical + d.pages * pageBytes) {
      arena = start;
      owner = offset;
    }
  }
  if (!arena)
    return 0;
  // Never allocate from a range claimed by a second descriptor. Firmware
  // need not return its map in ascending physical address order.
  for (Word offset = 0; offset < size; offset += step) {
    const auto d = read(offset);
    if (offset != owner && d.physical < arena + arenaBytes &&
        d.physical + d.pages * pageBytes > arena)
      return 0;
  }
  return arena;
}

inline MemoryMap handoff(void *image, void *buffer, Word capacity,
                         GetMemoryMap getMap, ExitBootServices exitBoot,
                         bool needArena) {
  for (unsigned attempt = 0; attempt < 3; ++attempt) {
    Word size = capacity, key = 0, step = 0;
    unsigned version = 0;
    if (getMap(&size, buffer, &key, &step, &version) != 0)
      break;
    if (version != 1 || !size || size > capacity || step < sizeof(Descriptor) ||
        step % 8 || size % step)
      break;
    // Only use the arena from the map whose key firmware accepts.
    const Word arena = needArena ? findArena(buffer, size, step) : 0;
    if (needArena && !arena)
      break;
    const Word status = exitBoot(image, key);
    if (!status)
      return {size, step, arena};
    if (status != invalidParameter)
      break;
  }
  return {};
}
} // namespace boot_services
