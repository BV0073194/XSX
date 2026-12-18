#pragma once
// Private Ethernet segment. The peer only handles ARP and IPv4 echo traffic.
struct VirtioNet
{
    static constexpr UINT32 bar = 0xc100, N = 128;
    static constexpr BYTE mac[6] = {2, 0x58, 0x53, 0x58, 0, 2}, peer[6] = {2, 0x58, 0x53, 0x58, 0, 1};
    static constexpr BYTE ip[4] = {192, 0, 2, 1};
    struct Ring
    {
        UINT32 page{};
        UINT16 last{};
    } rings[2];
    UINT32 selected{}, command{}, base = bar | 1, features{}, status{}, isr{};
    unsigned arp{}, echo{}, udp{}, dropped{};
    using Packet = vector<BYTE>;
    static unsigned word(const BYTE *p)
    {
        return (unsigned(p[0]) << 8) | p[1];
    }
    static void set(BYTE *p, unsigned n)
    {
        p[0] = BYTE(n >> 8);
        p[1] = BYTE(n);
    }
    static unsigned checksum(const BYTE *p, unsigned n)
    {
        unsigned sum = 0;
        for (unsigned i = 0; i < n; i += 2)
            sum += (unsigned(p[i]) << 8) + (i + 1 < n ? p[i + 1] : 0);
        while (sum >> 16)
            sum = (sum & 65535) + (sum >> 16);
        return (~sum) & 65535;
    }
    bool respond(Packet &frame)
    {
        if (frame.size() < 42 || frame.size() > 1514)
            return false;
        auto f = frame.data(), p = f + 14;
        if (memcmp(f + 6, mac, 6))
            return false;
        if (word(f + 12) == 0x806)
        {
            if (word(p) != 1 || word(p + 2) != 0x800 || word(p + 4) != 0x604 || word(p + 6) != 1 ||
                memcmp(p + 24, ip, 4))
                return false;
            set(p + 6, 2);
            memcpy(p + 18, p + 8, 10);
            memcpy(p + 8, peer, 6);
            memcpy(p + 14, ip, 4);
            ++arp;
        }
        else
        {
            if (word(f + 12) != 0x800 || memcmp(f, peer, 6) || p[0] != 0x45 || word(p + 2) < 28 ||
                word(p + 2) > frame.size() - 14 || (word(p + 6) & 0x3fff) || memcmp(p + 16, ip, 4) || checksum(p, 20))
                return false;
            auto body = p + 20;
            unsigned len = word(p + 2) - 20;
            if (p[9] == 1 && word(body) == 0x800 && !checksum(body, len))
            {
                set(body, 0);
                set(body + 2, 0);
                set(body + 2, checksum(body, len));
                ++echo;
            }
            else if (p[9] == 17 && word(body + 2) == 7 && word(body + 4) == len)
            {
                set(body + 2, word(body));
                set(body, 7);
                set(body + 6, 0);
                ++udp;
            }
            else
                return false;
            memcpy(p + 16, p + 12, 4);
            memcpy(p + 12, ip, 4);
        }
        memcpy(f, mac, 6);
        memcpy(f + 6, peer, 6);
        return true;
    }
    // Snapshot descriptor metadata before copying. Never retain a guest address across kicks.
    bool transfer(VirtioBlock &ram, unsigned q, Packet &packet)
    {
        auto &ring = rings[q];
        if (!ring.page)
            return false;
        verify((command & 4) && ring.page < VirtioBlock::limit / 4096 - 1);
        UINT64 addr = UINT64(ring.page) << 12, avail = addr + N * 16, used = addr + 4096;
        auto end = ram.get<UINT16>(avail + 2);
        if (end == ring.last)
            return false;
        verify(UINT16(end - ring.last) <= N);
        MemoryBarrier();
        unsigned head = ram.get<UINT16>(avail + 4 + 2 * (ring.last % N)), idx = head;
        array<bool, N> seen{};
        vector<VirtioBlock::Descriptor> desc;
        unsigned total = 0;
        for (;;)
        {
            verify(idx < N && !seen[idx]);
            seen[idx] = true;
            auto d = ram.get<VirtioBlock::Descriptor>(addr + idx * 16);
            verify((d.flags & ~1u) == (q ? 0u : 2u) && d.addr < VirtioBlock::limit &&
                   d.len <= VirtioBlock::limit - d.addr && d.len <= 65536 - total);
            total += d.len;
            desc.push_back(d);
            if (!(d.flags & 1))
                break;
            idx = d.next;
        }
        // Legacy virtio_net_hdr is ten bytes without merged buffers.
        if (q)
            packet.resize(total);
        verify(total >= packet.size());
        unsigned pos = 0;
        for (auto d : desc)
        {
            unsigned n = min(d.len, unsigned(packet.size()) - pos);
            if (!n)
                continue;
            if (q)
                memcpy(packet.data() + pos, ram.mem + d.addr, n);
            else
                memcpy(ram.mem + d.addr, packet.data() + pos, n);
            pos += n;
        }
        auto slot = used + 4 + 8 * (ring.last % N);
        ram.put(slot, UINT32(head));
        ram.put(slot + 4, q ? 0u : UINT32(pos));
        MemoryBarrier();
        ram.put(used + 2, UINT16(++ring.last));
        isr = 1;
        return true;
    }
    void kick(VirtioBlock &ram)
    {
        for (unsigned i = 0; i < N; i++)
        {
            Packet packet;
            if (!transfer(ram, 1, packet))
                break;
            if (packet.size() < 10 || packet.size() > 1524)
            {
                ++dropped;
                continue;
            }
            packet.erase(packet.begin(), packet.begin() + 10);
            if (!respond(packet))
            {
                ++dropped;
                continue;
            }
            packet.insert(packet.begin(), 10, 0);
            if (!transfer(ram, 0, packet))
                ++dropped;
        }
    }
    UINT32 pci(unsigned offset, bool write, UINT32 v)
    {
        if (write)
        {
            if (offset == 4)
                command = v & 7;
            if (offset == 16)
                base = (v & ~63u) | 1;
            return 0;
        }
        UINT32 value = 0;
        switch (offset & ~3u)
        {
        case 0:
            value = 0x10001af4;
            break;
        case 4:
            value = command;
            break;
        case 8:
            value = 0x02000000;
            break;
        case 16:
            value = base;
            break;
        case 44:
            value = 0x00011af4;
            break;
        case 60:
            value = 0x106;
            break;
        }
        return value >> (8 * (offset % 4));
    }
    UINT32 access(VirtioBlock &ram, unsigned reg, bool write, UINT32 v)
    {
        if (write)
        {
            switch (reg)
            {
            case 4:
                features = v & 32;
                break;
            case 8:
                verify(selected < 2);
                rings[selected] = {v, 0};
                break;
            case 14:
                selected = v;
                break;
            case 16:
                verify(v < 2);
                if (v == 1)
                    kick(ram);
                break;
            case 18:
                status = v;
                if (!v)
                {
                    selected = features = isr = 0;
                    rings[0] = rings[1] = {};
                }
                break;
            }
            return 0;
        }
        if (reg >= 20 && reg < 26)
        {
            UINT32 value = 0;
            memcpy(&value, mac + reg - 20, min(4u, 26 - reg));
            return value;
        }
        switch (reg)
        {
        case 0:
            return 32;
        case 4:
            return features;
        case 8:
            return selected < 2 ? rings[selected].page : 0;
        case 12:
            return selected < 2 ? N : 0;
        case 14:
            return selected;
        case 18:
            return status;
        case 19: {
            auto old = isr;
            isr = 0;
            return old;
        }
        default:
            return 0;
        }
    }
};
inline int netBounds()
{
    VirtioNet dev;
    VirtioBlock ram;
    array<BYTE, 16384> memory{};
    ram.mem = memory.data();
    dev.command = 4;
    VirtioNet::Packet frame;
    auto rejected = [&](auto operation) {
        try
        {
            operation();
        }
        catch (HRESULT status)
        {
            if (status == E_FAIL)
                return;
            throw;
        }
        throw HRESULT(E_UNEXPECTED);
    };
    dev.rings[1].page = VirtioBlock::limit / 4096;
    rejected([&] { dev.transfer(ram, 1, frame); });
    dev.rings[1].page = 1;
    ram.put(6146, UINT16(1));
    ram.put(4096, VirtioBlock::Descriptor{512, 512, 1, 0});
    rejected([&] { dev.transfer(ram, 1, frame); });
    ram.put(4096, VirtioBlock::Descriptor{VirtioBlock::limit - 1, 512, 0, 0});
    rejected([&] { dev.transfer(ram, 1, frame); });
    ram.put(4096, VirtioBlock::Descriptor{512, 512, 2, 0});
    rejected([&] { dev.transfer(ram, 1, frame); });
    for (auto n : {0, 9, 41, 1515})
    {
        frame.resize(n);
        verify(!dev.respond(frame));
    }
    frame.assign(42, 0);
    memcpy(frame.data() + 6, dev.mac, 6);
    dev.set(frame.data() + 12, 0x800);
    frame[14] = 0x45;
    dev.set(frame.data() + 16, 65535);
    verify(!dev.respond(frame));
    verify(!dev.arp && !dev.udp && !dev.echo);
    cout << "VirtIO net bounds, cycle, direction and invalid packets rejected" << endl;
    return 0;
}
