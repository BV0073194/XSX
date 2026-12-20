// SPDX-License-Identifier: 0BSD
#include "boot_services.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
using namespace boot_services;
constexpr Word deviceError = 0x8000000000000007ULL;
struct Attempt {
  Word size, step, exitStatus = 0, mapStatus = 0;
  unsigned version = 1;
  Descriptor regions[2]{};
};
alignas(8) unsigned char buffer[256];
int image;
const Attempt *next, *end;
bool awaitingExit, needArena;
Word currentKey;

void check(bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "UEFI handoff failed: %s\n", what);
    std::exit(1);
  }
}

Word getMap(Word *size, void *out, Word *key, Word *step, unsigned *version) {
  check(!awaitingExit && next != end, "unexpected GetMemoryMap");
  check(*size == sizeof(buffer) && out == buffer, "map buffer and capacity");
  *size = next->size;
  *step = next->step;
  *version = next->version;
  *key = ++currentKey;
  if (needArena) {
    check(*step >= sizeof(Descriptor) && *size <= 2 * *step && *size <= sizeof(buffer)
              && *size % *step == 0, "invalid memory map fixture");
    std::memset(out, 0xa5, *size);
    for (Word i = 0; i < *size / *step; ++i)
      std::memcpy(buffer + i * *step, &next->regions[i], sizeof(Descriptor));
  }
  awaitingExit = true;
  return next->mapStatus;
}

Word exitBoot(void *handle, Word key) {
  check(awaitingExit && handle == &image && key == currentKey,
        "ExitBootServices needs the current image and map key");
  awaitingExit = false;
  return (next++)->exitStatus;
}

void run(std::initializer_list<Attempt> script, unsigned exits, MemoryMap expected) {
  next = script.begin();
  end = script.end();
  awaitingExit = false;
  auto result = handoff(&image, buffer, sizeof(buffer), getMap, exitBoot, needArena);
  check(next - script.begin() == exits && next + int(awaitingExit) == end,
        "unexpected firmware call count");
  check(result.size == expected.size && result.step == expected.step &&
            result.arena == expected.arena,
        "wrong final memory map");
}

Descriptor ram(Word base, Word pages = 64) {
  return {7, 0, base, 0, pages, 0};
}
} // namespace

int main() {
  needArena = false;
  const Attempt stale{80, 40, invalidParameter};
  run({{80, 40}}, 1, {80, 40});
  run({stale, {144, 48}}, 2, {144, 48});
  run({stale, stale, stale}, 3, {});
  run({{80, 40, deviceError}}, 1, {});
  run({stale, {80, 40, 0, deviceError}}, 1, {});
  run({{0, 40}}, 0, {});
  run({{280, 40}}, 0, {});
  run({{80, 0}}, 0, {});
  run({{64, 32}}, 0, {});
  run({{88, 44}}, 0, {});
  run({{81, 40}}, 0, {});
  run({{80, 40, 0, 0, 2}}, 0, {});
  std::puts("PASS UEFI handoff (12 cases): fresh keys, bounded retries, errors and descriptor layout");

  needArena = true;
  const Descriptor reserved{0, 0, 0, 0, 256, 0};
  const Descriptor runtime{7, 0, 0x100000, 0, 64, 1ULL << 63};
  const Word last = 0x40000000 - arenaBytes;
  run({{96, 48, 0, 0, 1, {reserved, ram(last)}}}, 1, {96, 48, last});
  run({{40, 40, 0, 0, 1, {ram(0xff000, 65)}}}, 1, {40, 40, 0x100000});
  for (auto invalid : {reserved, runtime, ram(0x100000, 63), ram(last + pageBytes),
                       ram(0x100001), ram(0x100000, 0), ram(0x100000, ~Word(0))})
    run({{40, 40, 0, 0, 1, {invalid}}}, 0, {});
  run({{80, 40, 0, 0, 1, {ram(0x100000), ram(0x13f000)}}}, 0, {});
  run({{40, 40, invalidParameter, 0, 1, {ram(0x100000)}},
       {96, 48, 0, 0, 1, {ram(0x200000), reserved}}}, 2, {96, 48, 0x200000});
  run({{40, 40, invalidParameter, 0, 1, {ram(0x100000)}},
       {40, 40, 0, 0, 1, {reserved}}}, 1, {});
  std::puts("PASS UEFI arena (12 cases): bounds, stride, overlap and map changes");
}
