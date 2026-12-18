#include "boot_handoff.hpp"
using namespace m17;
extern "C" __declspec(dllimport) void Report(unsigned);
static unsigned marker = magic;
static unsigned *volatile relocated = &marker;

#include "drawing.hpp"
#include "../m18/resident.hpp"
extern "C" void start(const Handoff *h, unsigned id)
{
    if (h->magic != magic || h->version != version || h->bytes != sizeof *h || h->count != 8 || id >= h->count ||
        h->cpu[id].index != id || !h->ranges || !h->apic || *relocated != magic || h->width != width ||
        h->height != height || h->volumeBytes < 4098)
        Report(0xbad);
    auto disk = (const unsigned *)h->volume;
    // Single-file read-only lab volume. Directory fields are sector, length and generation.
    if (disk[0] != magic || disk[1] != 1 || disk[2] != h->volumeBytes - 4096 || disk[3] != version ||
        *(const unsigned short *)(h->volume + 4096) != 0x5a4d)
        Report(0xbad);
    if (h->reserved)
        resident(h, id);
    auto log = (Record *)h->trace;
    auto p = (unsigned char *)h->pixels;
    if (!id)
    {
        rect(p, 0, 0, width, height, 0x101e2c);
        rect(p, 0, 0, width, 3, 0x45e7ba);
        label(p, 12, 15, "XSX VM LAB 17", 0xffffff);
        label(p, 224, 15, "DISK RO", 0x45e7ba);
        for (unsigned i = 1; i < h->count; i++)
            Report(0xa000 + h->cpu[i].index);
    }
    int x = 12 + 75 * (id % 4), y = 38 + 49 * (id / 4);
    rect(p, x, y, 69, 41, 0x20364a);
    rect(p, x, y + 38, 69, 3, 0x45e7ba);
    char name[] = "CPU 0";
    name[4] += id;
    label(p, x + 10, y + 8, name, 0xffffff);
    label(p, x + 10, y + 23, "OK", 0x45e7ba);
    log[id] = {h->magic, h->version, h->cpu[id].apic, disk[2], (U64)relocated};
    Report(0xc000 + id);
    for (;;)
        asm volatile("hlt");
}
