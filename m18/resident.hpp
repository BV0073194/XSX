// Resident extension to the signed ABI 17 research kernel.
#include "live.hpp"
#include "../m19/guest.hpp"
static void resident(const Handoff *h, unsigned id)
{
    using namespace m18;
    auto s = (volatile Live *)h->reserved;
    auto data = (volatile U64 *)buffer;
    const bool extended = h->nvme != 0;
    if (extended)
        *(volatile unsigned *)0xb0f0 = 0x1ff;
    if (!id)
    {
        if (extended)
            m19::validate(h);
        s->lba = 1;
        if (extended)
            m19::readDisk(s, 0);
        else
            Report(ssdRead);
        if (data[0] != 0x5452415020494645ull || data[9] != 2)
            Report(0xbad);
        s->lba = data[9];
        if (extended)
            m19::readDisk(s, 1);
        else
            Report(ssdRead);
        U64 system = data[4], settings = data[20];
        s->lba = system;
        if (extended)
            m19::readDisk(s, 2);
        else
            Report(ssdRead);
        if ((unsigned)data[0] != magic)
            Report(0xbad);
        s->lba = settings;
        if (extended)
            m19::readDisk(s, 3);
        else
            Report(ssdRead);
        s->boots = data[0] + 1;
        Report(commit);
        s->lba = 0;
        Report(recoveryRead);
        auto bytes = (volatile unsigned char *)data;
        if (bytes[3] != 'N' || bytes[4] != 'T' || bytes[5] != 'F' || bytes[6] != 'S' || data[5] + 1 != s->sectors ||
            bytes[510] != 85 || bytes[511] != 170)
            Report(0xbad);
        s->lba = data[6] * bytes[13];
        Report(recoveryRead);
        if ((unsigned)data[0] != 0x454c4946)
            Report(0xbad);
        Report(scan);
        auto p = (unsigned char *)h->pixels;
        rect(p, 0, 0, width, height, 0x101e2c);
        rect(p, 0, 0, width, 3, 0x45e7ba);
        label(p, 12, 15, extended ? "XSX VM LAB 19" : "XSX VM LAB 18", 0xffffff);
        label(p, 186, 15, "SSD OK  RO OK", 0x45e7ba);
        Report(ready);
    }
    auto log = (Record *)h->trace;
    log[id] = {h->magic, h->version, h->cpu[id].apic, (unsigned)h->volumeBytes - 4096, (U64)relocated};
    auto p = (unsigned char *)h->pixels;
    int x = 12 + 75 * (id % 4), y = 38 + 49 * (id / 4);
    rect(p, x, y, 69, 41, 0x20364a);
    char name[] = "CPU 0";
    name[4] += id;
    label(p, x + 10, y + 8, name, 0xffffff);
    for (unsigned round = 1;; round++)
    {
        // Each VP sends the next VP a sequence number before joining the rendezvous.
        __atomic_store_n(&s->messages[(id + 1) % 8], round, __ATOMIC_RELEASE);
        if (__atomic_add_fetch(&s->arrived, 1, __ATOMIC_ACQ_REL) == 8)
        {
            __atomic_store_n(&s->arrived, 0, __ATOMIC_RELAXED);
            __atomic_store_n(&s->generation, round, __ATOMIC_RELEASE);
        }
        while (__atomic_load_n(&s->generation, __ATOMIC_ACQUIRE) != round)
            asm volatile("pause");
        if (__atomic_load_n(&s->messages[id], __ATOMIC_ACQUIRE) != round)
            Report(0xbad);
        s->ticks[id] = __builtin_ia32_rdtsc();
        s->completed[id] = round;
        rect(p, x, y + 27, 69, 6, 0x122335);
        rect(p, x + ((round + id * 4) % 29) * 2, y + 27, 12, 6, 0x45e7ba);
        if (extended)
        {
            __atomic_fetch_add((unsigned *)(m19::irq + 8), 1, __ATOMIC_ACQ_REL);
            while (__atomic_load_n((unsigned *)(m19::irq + 8), __ATOMIC_ACQUIRE) != 8 * round)
                asm volatile("pause");
            m19::interruptRound(id, round);
            m19::present(id, p);
        }
        Report(0xc000 + id);
    }
}
