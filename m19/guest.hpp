#pragma once
#include "device.hpp"
namespace m19
{
static void readDisk(volatile m18::Live *s, unsigned id)
{
    unsigned slot = id % 16;
    auto q = (volatile Command *)queue;
    auto cq = (volatile Completion *)completion;
    q[slot].op = (id << 16) | 2;
    q[slot].ns = 1;
    q[slot].prp = m18::buffer;
    q[slot].lba = s->lba;
    Report(ring);
    if (s->capacity)
    {
        asm volatile("sti" ::: "memory");
        while (*(volatile unsigned *)(irq + 12) < id + 1)
            asm volatile("pause");
        asm volatile("cli" ::: "memory");
    }
    if (cq[slot].cid != id || cq[slot].status != (id < 16 ? 1 : 0) || cq[slot].qid != 1 ||
        cq[slot].head != (id + 1) % 16)
        Report(0xbad);
}
static void validate(const Handoff *handoff)
{
    auto rsdp = (volatile unsigned char *)handoff->acpi;
    auto madt = (volatile unsigned char *)handoff->madt;
    if (!rsdp || !madt || *(volatile u64 *)rsdp != 0x2052545020445352ULL || *(volatile unsigned *)madt != 0x43495041 ||
        *(volatile unsigned *)(madt + 36) != handoff->apic)
        Report(0xbad);
    unsigned sum = 0;
    for (unsigned i = 0; i < 108; i++)
        sum += madt[i];
    if (sum & 255)
        Report(0xbad);
    for (unsigned i = 0; i < 8; i++)
        if (madt[47 + 8 * i] != handoff->cpu[i].apic)
            Report(0xbad);
    Report(pci);
    if ((*(volatile unsigned *)(completion + 8 * 16 + 8) >> 8) != 0x010802)
        Report(0xbad);
}
static void interruptRound(unsigned id, unsigned round)
{
    auto apic = (volatile unsigned *)0xb000;
    auto ticks = (volatile unsigned *)irq;
    asm volatile("sti" ::: "memory");
    if (!id)
    {
        apic[0x320 / 4] = 64;
        apic[0x380 / 4] = 100000;
        while (ticks[0] < round)
            asm volatile("pause");
        apic[0x300 / 4] = 0xc0041;
    }
    while (ticks[1] < round * 7)
        asm volatile("pause");
    asm volatile("cli" ::: "memory");
}
// Each VP expands its own tile pair's horizontal band after the drawing barrier.
static void present(unsigned id, const unsigned char *src)
{
    auto dst = (unsigned char *)framebuffer;
    for (unsigned y = id * 18; y < (id + 1) * 18; y++)
        for (unsigned x = 0; x < 320; x++)
        {
            auto c = src + 3 * (320 * y + x);
            for (unsigned j = 0; j < 5; j++)
                for (unsigned k = 0; k < 4; k++)
                {
                    auto d = dst + 3 * ((5 * y + j) * w + 4 * x + k);
                    d[0] = c[0];
                    d[1] = c[1];
                    d[2] = c[2];
                }
        }
}
} // namespace m19
