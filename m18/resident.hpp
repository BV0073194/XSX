// Resident extension to the signed ABI 17 research kernel.
#include "live.hpp"
#include "../m20/abi.hpp"
#include "../m19/guest.hpp"
static void connectDisk(volatile m18::Live *s)
{
    using namespace m20;
    auto r = (volatile unsigned *)regs;
    if (*(volatile unsigned *)(m19::completion + 144) != regs || (r[0] & 65535) < 15)
        Report(0xbad);
    r[9] = 0x30003;
    r[10] = adminSq;
    r[12] = adminCq;
    r[5] = 0x460001;
    Report(enable);
    if (r[7] != 1)
        Report(0xbad);
    auto sq = (volatile m19::Command *)adminSq;
    auto cq = (volatile m19::Completion *)adminCq;
    sq[0].op = 6;
    sq[0].ns = 1;
    sq[0].prp = nsPage;
    sq[1].op = 0x10005;
    sq[1].prp = m19::completion;
    sq[1].lba = 0x3000f0001ULL;
    sq[2].op = 0x20001;
    sq[2].prp = m19::queue;
    sq[2].lba = 0x10001000f0001ULL;
    for (unsigned i = 0; i < 3; i++)
    {
        Report(submit);
        if (cq[i].cid != i || cq[i].status != 1)
            Report(0xbad);
    }
    s->capacity = *(volatile U64 *)nsPage;
    if (!s->capacity || *(volatile unsigned char *)(nsPage + 130) != 9)
        Report(0xbad);
}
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
        if (h->nvme == 2)
            connectDisk(s);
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
        U64 second = data[36];
        if (h->nvme == 2 && (!second || data[37] >= s->capacity || data[37] < second + m20::sectors - 1))
            Report(0xbad);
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
        if (h->nvme == 2)
        {
            auto target = (volatile U64 *)m20::staging;
            for (unsigned i = 0; i < m20::sectors; i++)
            {
                s->lba = second + i;
                m19::readDisk(s, i + 4);
                for (unsigned j = 0; j < 64; j++)
                    target[64 * i + j] = data[j];
            }
            Report(m20::authorize);
            if (s->approval != m20::approval)
                Report(0xbad);
        }
        if (s->sectors)
        {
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
        }
        auto p = (unsigned char *)h->pixels;
        rect(p, 0, 0, width, height, 0x101e2c);
        rect(p, 0, 0, width, 3, 0x45e7ba);
        label(p, 12, 15, extended ? "XSX VM LAB 19" : "XSX VM LAB 18", 0xffffff);
        label(p, 186, 15, "SSD OK  RO OK", 0x45e7ba);
        Report(ready);
    }
    if (h->nvme == 2)
    {
        if (id)
            Report(m20::park + id);
        if (s->approval != m20::approval)
            Report(0xbad);
        using Next = void (*)(const Handoff *, unsigned);
        reinterpret_cast<Next>(m20::entry)(h, id);
        __builtin_unreachable();
    }
    auto log = (Record *)h->trace;
    log[id] = {h->magic, h->version, h->cpu[id].apic, (unsigned)h->volumeBytes - 4096, (U64)relocated};
    auto p = (unsigned char *)h->pixels;
#include "rounds.inc"
}
