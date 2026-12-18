#pragma once
namespace m21
{
using u64 = unsigned long long;
constexpr unsigned entry = 0x130000, stacks = 0x140000, info = 0x85000, slot = 6144;
constexpr unsigned park = 0x2110, verify = 0x2120, running = 0x2130;
constexpr u64 gib = 1ull << 30, high = 4 * gib;
struct Services
{
    u64 bytes, limit, utc, monotonic;
    unsigned devices, configReads, mmioReads, ramChecks;
    unsigned classes[8], bars[8];
    struct Probe
    {
        unsigned cpuid, msr;
        u64 tsc, utc, uptime;
    } cpu[8];
};
static_assert(sizeof(Services) < 4096);
} // namespace m21
