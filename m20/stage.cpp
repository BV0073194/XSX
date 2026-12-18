#include "../m17/boot_handoff.hpp"
#include "../m18/live.hpp"
#include "abi.hpp"
#include "../m21/abi.hpp"
using namespace m17;
static inline void Report(unsigned value)
{
    using Service = void(__attribute__((ms_abi)) *)(unsigned);
    reinterpret_cast<Service>(0x8000)(value);
}
#include "../m19/guest.hpp"
#include "../m17/drawing.hpp"
#include "../m21/launch.hpp"

// The first instruction gives WHP a precise entry observation before switching
// from the loader's Microsoft ABI to our SysV ABI and per-processor stacks.
asm(".section .start,\"ax\"\n"
    ".global start\nstart:\n"
    "outl %eax,$0xe8\n"
    "mov %rcx,%rdi\nmov %edx,%esi\n"
    "mov %esi,%esp\nshl $12,%esp\nadd $0x111000,%esp\n"
    "call desktop\nud2\n.text\n");

extern "C" void desktop(const Handoff *h, unsigned id)
{
    using namespace m18;
    auto s = (volatile Live *)h->reserved;
    if (id >= 8 || h->magic != magic || h->version != version || h->cpu[id].index != id ||
        s->approval != m20::approval || !s->boots)
        Report(0xbad);
    if (s->services)
        launchServices(h, id, s);
    auto p = (unsigned char *)h->pixels;
    if (!id)
    {
        rect(p, 0, 0, width, height, 0x091827);
        rect(p, 0, 0, width, 3, 0x63c7ff);
        label(p, 12, 14, "XSX  20   OS  2", 0xffffff);
        label(p, 196, 14, "SSD    OK", 0x63c7ff);
    }
    __atomic_fetch_add(&s->online, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&s->online, __ATOMIC_ACQUIRE) != 8)
        asm volatile("pause");
    auto log = (Record *)h->trace;
    log[id] = {h->magic, h->version, h->cpu[id].apic, 4096, m20::entry};
    const bool extended = true;
#include "../m18/rounds.inc"
}
