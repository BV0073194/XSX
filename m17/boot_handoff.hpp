#pragma once
namespace m17
{
using U64 = unsigned long long;
struct Range
{
    U64 base, bytes;
    unsigned flags, reserved;
};
struct Cpu
{
    unsigned index, apic;
};
struct alignas(16) Handoff
{
    unsigned magic, version, bytes, count;
    U64 acpi, madt, apic, volume, volumeBytes, pixels, trace;
    unsigned width, height, ranges, nvme;
    Cpu cpu[8];
    Range map[32];
    U64 reserved;
};
struct Record
{
    unsigned magic, version, apic, mounted;
    U64 relocated;
};
static_assert(sizeof(Handoff) == 928 && alignof(Handoff) == 16 && sizeof(Record) == 24);
constexpr unsigned magic = 0x37585358, version = 17, width = 320, height = 144;
} // namespace m17
