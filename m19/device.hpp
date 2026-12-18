#pragma once
namespace m19
{
using u64 = unsigned long long;
constexpr unsigned queue = 0x73000, completion = 0x74000, irq = 0x72000, firmware = 0x75000;
constexpr unsigned framebuffer = 0x200000, w = 1280, h = 720, ring = 0x1900, pci = 0x1901;
struct Command
{
    unsigned op, ns;
    u64 reserved, metadata, prp, second, lba;
    unsigned count, control, ref, tag;
};
struct Completion
{
    unsigned result, reserved;
    unsigned short head, qid, cid, status;
};
static_assert(sizeof(Command) == 64 && sizeof(Completion) == 16);
} // namespace m19
