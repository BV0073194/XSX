#pragma once
namespace m18
{
constexpr unsigned shared = 0x70000, buffer = 0x71000;
constexpr unsigned ssdRead = 0x1801, recoveryRead = 0x1802, commit = 0x1803, scan = 0x1804, ready = 0x1805;
struct Live
{
    unsigned long long lba, sectors, boots;
    unsigned arrived, generation, completed[8], messages[8];
    unsigned long long ticks[8];
    unsigned discovered, verified, online;
    unsigned long long approval, capacity;
    unsigned services;
};
static_assert(sizeof(Live) <= 4096);
} // namespace m18
