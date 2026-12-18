#pragma once
// Stage two reads the fourth GPT entry and requests authentication of its contents.
static void launchServices(const Handoff *h, unsigned id, volatile m18::Live *s)
{
    if (id)
        Report(m21::park + id);
    else
    {
        auto sector = (volatile U64 *)m18::buffer;
        s->lba = 2;
        m19::readDisk(s, 13);
        auto start = sector[52];
        if (!start || sector[53] >= s->capacity || sector[53] < start + 8)
            Report(0xbad);
        auto dest = (volatile U64 *)m20::staging;
        for (unsigned i = 0; i < 9; i++)
        {
            s->lba = start + i;
            m19::readDisk(s, 14 + i);
            for (unsigned j = 0; j < 64; j++)
                dest[i * 64 + j] = sector[j];
        }
        Report(m21::verify);
    }
    if (s->services != m21::running)
        Report(0xbad);
    using Next = void (*)(const Handoff *, unsigned);
    reinterpret_cast<Next>(m21::entry)(h, id);
    __builtin_unreachable();
}
