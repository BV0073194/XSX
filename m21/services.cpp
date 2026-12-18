#include "../m17/boot_handoff.hpp"
#include "../m18/live.hpp"
#include "abi.hpp"
using namespace m17;
static inline void Report(unsigned value)
{
    using Service = void(__attribute__((ms_abi)) *)(unsigned);
    reinterpret_cast<Service>(0x8000)(value);
}
#include "../m19/guest.hpp"
#include "../m17/drawing.hpp"
asm(".section .start,\"ax\"\n"
    ".global start\nstart:\n"
    "outl %eax,$0xe7\n"
    "mov %esi,%esp\nshl $12,%esp\nadd $0x141000,%esp\n"
    "call services\nud2\n.text\n");

static unsigned pciRead(unsigned dev, unsigned offset)
{
    unsigned addr = 0x80000000 | (dev << 11) | offset, result;
    asm volatile("outl %0,%w1" ::"a"(addr), "d"(0xcf8));
    asm volatile("inl %w1,%0" : "=a"(result) : "d"(0xcfc));
    return result;
}
static void pciWrite(unsigned dev, unsigned offset, unsigned value)
{
    unsigned addr = 0x80000000 | (dev << 11) | offset;
    asm volatile("outl %0,%w1" ::"a"(addr), "d"(0xcf8));
    asm volatile("outl %0,%w1" ::"a"(value), "d"(0xcfc));
}
// One-shot RTC test through the IOAPIC index/window pair. Use fixed
// instructions so the device model only needs two MMIO encodings.
static void writeReg(unsigned addr, unsigned value)
{
    asm volatile("movl %%eax,(%%rdi)" ::"D"(U64(addr)), "a"(value) : "memory");
}
static unsigned readReg(unsigned addr)
{
    unsigned value;
    asm volatile("movl (%%rdi),%%eax" : "=a"(value) : "D"(U64(addr)) : "memory");
    return value;
}
static void clockInterrupt()
{
    writeReg(0xc000, 0x21);
    writeReg(0xc010, 0);
    writeReg(0xc000, 0x20);
    writeReg(0xc010, 67);
    if (readReg(0xc010) != 67)
        Report(0xbad);
    asm volatile("outb %%al,$0x70" ::"a"(0x0b));
    asm volatile("outb %%al,$0x71" ::"a"(0x46));
    asm volatile("sti" ::: "memory");
    while (!*(volatile unsigned *)(m19::irq + 16))
        asm volatile("pause");
    asm volatile("cli" ::: "memory");
}
static void discover(volatile m21::Services *v)
{
    for (unsigned i = 0; i < 32; i++)
    {
        unsigned identity = pciRead(i, 0);
        v->configReads = v->configReads + 1;
        if (identity == 0xffffffff)
            continue;
        auto n = v->devices;
        if (n >= 8)
            Report(0xbad);
        auto klass = pciRead(i, 8) >> 8;
        auto bar = pciRead(i, 16) & ~15u;
        v->configReads = v->configReads + 2;
        v->classes[n] = klass;
        v->bars[n] = bar;
        if (klass == 0x010802)
        {
            if (bar != 0x76000 || *(volatile unsigned *)(U64(bar) + 28) != 1)
                Report(0xbad);
            v->mmioReads = v->mmioReads + 1;
            auto cap = pciRead(i, 0x34) & 255;
            auto control = pciRead(i, cap);
            auto table = pciRead(i, cap + 4);
            if ((control & 255) != 0x11 || table != 0x800)
                Report(0xbad);
            auto msg = (volatile unsigned *)(U64(bar) + table);
            msg[0] = 0xfee00000;
            msg[1] = 0;
            msg[2] = 66;
            msg[3] = 0;
            pciWrite(i, cap, control | 0x80000000);
            if (!(pciRead(i, cap) >> 31))
                Report(0xbad);
            v->configReads = v->configReads + 4;
            auto s = (volatile m18::Live *)m18::shared;
            s->lba = 1;
            m19::readDisk(s, 23);
            if (*(volatile U64 *)m18::buffer != 0x5452415020494645ULL)
                Report(0xbad);
        }
        v->devices = n + 1;
    }
    // Probe a page in every GiB window plus the last qword in high memory.
    for (U64 a = m21::high; a < v->limit; a += m21::gib)
    {
        auto q = (volatile U64 *)a;
        *q = a ^ 0x21585358;
        if (*q != (a ^ 0x21585358))
            Report(0xbad);
        v->ramChecks = v->ramChecks + 1;
    }
    auto last = (volatile U64 *)(v->limit - 8);
    *last = v->bytes;
    if (*last != v->bytes)
        Report(0xbad);
    v->ramChecks = v->ramChecks + 1;
    clockInterrupt();
    Report(m21::running);
}
static void probe(volatile m21::Services *v, unsigned id)
{
    unsigned a, b, c, d;
    asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    v->cpu[id].cpuid = a;
    asm volatile("rdmsr" : "=a"(a), "=d"(d) : "c"(0x1b));
    v->cpu[id].msr = a;
    auto scratch = (volatile U64 *)(m21::high + ((U64(id) + 1) << 21));
    *scratch = __builtin_ia32_rdtsc();
    v->cpu[id].tsc = *scratch;
    v->cpu[id].utc = v->utc;
    v->cpu[id].uptime = v->monotonic;
}
extern "C" void services(const Handoff *h, unsigned id)
{
    using namespace m18;
    if (id >= 8 || h->magic != magic || h->version != version || h->count != 8 || h->cpu[id].index != id)
        Report(0xbad);
    auto s = (volatile Live *)h->reserved;
    auto v = (volatile m21::Services *)m21::info;
    if (s->services != m21::running || !s->boots)
        Report(0xbad);
    auto p = (unsigned char *)h->pixels;
    if (!id)
    {
        discover(v);
        rect(p, 0, 0, width, height, 0x091827);
        rect(p, 0, 0, width, 3, 0x5debbe);
        label(p, 12, 14, "XSX 21   SYSTEM", 0xffffff);
        label(p, 210, 14, "STAGE 3", 0x5debbe);
    }
    __atomic_fetch_add(&s->online, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&s->online, __ATOMIC_ACQUIRE) != 8)
        asm volatile("pause");
    auto log = (Record *)h->trace;
    log[id] = {h->magic, h->version, h->cpu[id].apic, 4096, m21::entry};
    const bool extended = true;
#define XSX_SERVICES
#include "../m18/rounds.inc"
}
