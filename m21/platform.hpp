#pragma once
#include <mutex>
namespace m21
{
struct Hardware
{
    Services *stats{};
    BYTE *backing{};
    std::mutex lock;
    unsigned pages{}, selector{}, reads{}, writes{};
    u64 limit{}, clockStart{};
    ~Hardware()
    {
        if (backing)
            VirtualFree(backing, 0, MEM_RELEASE);
    }
    void memory(m17::Platform &p, unsigned size)
    {
        require(size >= 4 && size <= 16);
        auto &vm = p.vm;
        p.region(info, 4096, 3);
        stats = reinterpret_cast<Services *>(vm.ram + info);
        stats->bytes = size * gib;
        u64 extra = stats->bytes - vm.ram_size;
        limit = stats->limit = high + extra;
        backing = static_cast<BYTE *>(VirtualAlloc(nullptr, extra, MEM_RESERVE, PAGE_READWRITE));
        require(backing != nullptr);
        // Keep the 3-4 GiB device aperture clear. The high bank is identity mapped.
        reinterpret_cast<u64 *>(vm.ram + 0x4000)[12] = 0x80000000fec0007bull;
        auto directory = reinterpret_cast<u64 *>(vm.ram + 0x2000);
        constexpr unsigned tables = 0x90000;
        // WHP page walks need writable page-table backing, as in Machine64.
        p.region(tables, size * 4096, 3);
        for (unsigned i = 0; i < size; i++)
        {
            directory[4 + i] = (tables + 4096 * i) | 0x23;
            auto pd = reinterpret_cast<u64 *>(vm.ram + tables + 4096 * i);
            for (unsigned j = 0; j < 512; j++)
            {
                u64 addr = high + i * gib + (u64(j) << 21);
                if (addr < limit)
                    pd[j] = addr | 0x80000000000000e3ULL;
            }
        }
        require(p.h.ranges < 32);
        p.h.map[p.h.ranges++] = {high, extra, 3, 0};
        clockStart = GetTickCount64();
        printf("RAM %u %llx %llx\n", size, high, limit);
    }
    bool fault(m17::Platform &p, const WHV_RUN_VP_EXIT_CONTEXT &x)
    {
        if (x.ExitReason != WHvRunVpExitReasonMemoryAccess ||
            x.MemoryAccess.AccessInfo.AccessType == WHvMemoryAccessExecute)
            return false;
        auto gpa = x.MemoryAccess.Gpa;
        if (gpa < high || gpa >= limit)
            return false;
        constexpr u64 chunk = 2 << 20;
        auto addr = gpa & ~(chunk - 1);
        auto host = backing + (addr - high);
        std::lock_guard guard(lock);
        MEMORY_BASIC_INFORMATION mem{};
        require(VirtualQuery(host, &mem, sizeof mem) != 0);
        if (mem.State == MEM_COMMIT)
            return true;
        require(VirtualAlloc(host, chunk, MEM_COMMIT, PAGE_READWRITE) == host);
        check(WHvMapGpaRange(p.vm.h, host, addr, chunk, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite));
        ++pages;
        printf("PAGE %llx %u\n", addr, pages);
        return true;
    }
    bool enabled{};
    unsigned config(unsigned address)
    {
        // Read-only configuration mechanism 1, bus zero, function zero.
        if ((address & 0xffff0703) != 0x80000000)
            return ~0u;
        unsigned dev = address >> 11 & 31, reg = address & 255;
        if (dev > 2)
            return ~0u;
        constexpr unsigned classes[] = {0x060000, 0x010802, 0x030000};
        constexpr unsigned bars[] = {0, m20::regs, m19::framebuffer};
        switch (reg)
        {
        case 0:
            return 0x21001234 + (dev << 16);
        case 4:
            return dev == 1 ? 0x100006 : 6;
        case 0x34:
            return dev == 1 ? 0x40 : 0;
        case 0x40:
            return dev == 1 ? (enabled ? 0x80000011 : 0x11) : 0;
        case 0x44:
            return dev == 1 ? 0x800 : 0;
        case 0x48:
            return dev == 1 ? 0x900 : 0;
        case 8:
            return classes[dev] << 8 | 1;
        case 16:
            return bars[dev];
        default:
            return 0;
        }
    }
    // The signed services guest uses only the physical fixed-delivery IRQ8 route.
    unsigned selected{}, route[2] = {0x10000, 0}, mmio{};
    bool rtcSelected{}, fired{};
    bool ioapic(m17::Platform &p, const WHV_RUN_VP_EXIT_CONTEXT &x)
    {
        if (x.ExitReason != WHvRunVpExitReasonMemoryAccess)
            return false;
        auto &m = x.MemoryAccess;
        if (m.Gpa != 0xfec00000 && m.Gpa != 0xfec00010)
            return false;
        auto rip = x.VpContext.Rip;
        require(rip >= entry && rip < entry + 4095);
        bool write = m.AccessInfo.AccessType == WHvMemoryAccessWrite;
        require((write || m.AccessInfo.AccessType == WHvMemoryAccessRead) && p.vm.ram[rip] == (write ? 0x89 : 0x8b) &&
                p.vm.ram[rip + 1] == 7);
        WHV_REGISTER_NAME names[] = {WHvX64RegisterRax, WHvX64RegisterRip};
        WHV_REGISTER_VALUE r[2]{};
        check(WHvGetVirtualProcessorRegisters(p.vm.h, 0, names, 2, r));
        if (m.Gpa == 0xfec00000)
        {
            require(write && (r[0].Reg32 == 0x20 || r[0].Reg32 == 0x21));
            selected = r[0].Reg32;
        }
        else
        {
            require(selected == 0x20 || selected == 0x21);
            if (write)
                route[selected - 0x20] = r[0].Reg32;
            else
                r[0].Reg64 = route[selected - 0x20];
        }
        r[1].Reg64 = rip + 2;
        check(WHvSetVirtualProcessorRegisters(p.vm.h, 0, names, 2, r));
        ++mmio;
        return true;
    }
    void discover(m17::Platform &p, m18::SSD &ssd, unsigned &head)
    {
        for (unsigned n = 0; n < 128; n++)
        {
            auto x = p.vm.step(0);
            if (fault(p, x) || ioapic(p, x))
                continue;
            if (x.ExitReason != WHvRunVpExitReasonX64IoPortAccess)
            {
                printf("STOP discovery exit %x RIP %llx\n", unsigned(x.ExitReason), x.VpContext.Rip);
                require(false);
            }
            const auto &io = x.IoPortAccess;
            require((io.AccessInfo.AccessSize == 4 || io.PortNumber == 0x70 || io.PortNumber == 0x71) &&
                    !io.AccessInfo.StringOp && x.VpContext.InstructionLength > 0);
            WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax};
            WHV_REGISTER_VALUE values[2]{};
            values[0].Reg64 = x.VpContext.Rip + x.VpContext.InstructionLength;
            if (io.PortNumber == 0x70 && io.AccessInfo.IsWrite && BYTE(io.Rax) == 0x0b)
            {
                rtcSelected = true;
            }
            else if (io.PortNumber == 0x71 && io.AccessInfo.IsWrite && BYTE(io.Rax) == 0x46)
            {
                require(rtcSelected && !fired && route[0] == 67 && route[1] == 0);
                Sleep(1);
                WHV_INTERRUPT_CONTROL signal{};
                signal.Vector = route[0] & 255;
                signal.Destination = route[1] >> 24;
                check(WHvRequestInterrupt(p.vm.h, &signal, sizeof signal));
                fired = true;
            }
            else if (io.PortNumber == 0xcf8 && io.AccessInfo.IsWrite)
            {
                selector = unsigned(io.Rax);
                ++writes;
            }
            else if (io.PortNumber == 0xcfc && io.AccessInfo.IsWrite)
            {
                require(selector == 0x80000840 && unsigned(io.Rax) == 0x80000011);
                enabled = true;
            }
            else if (io.PortNumber == 0xe9 && io.AccessInfo.IsWrite && x.VpContext.Rip == 0x8002 &&
                     unsigned(io.Rax) == m19::ring)
            {
                require(enabled && head == 23);
                m19::device(p, ssd, m19::ring, head++, true);
            }
            else if (io.PortNumber == 0xcfc && !io.AccessInfo.IsWrite)
            {
                values[1].Reg64 = config(selector);
                ++reads;
                check(WHvSetVirtualProcessorRegisters(p.vm.h, 0, names, 2, values));
                continue;
            }
            else if (io.PortNumber == 0xe9 && io.AccessInfo.IsWrite && x.VpContext.Rip == 0x8002 &&
                     unsigned(io.Rax) == running)
            {
                check(WHvSetVirtualProcessorRegisters(p.vm.h, 0, names, 1, values));
                require(stats->devices == 3 && stats->configReads == reads && writes == reads + 1 &&
                        stats->mmioReads == 1 && stats->ramChecks == pages && pages == stats->bytes / gib + 1);
                require(head == 24 && *reinterpret_cast<unsigned *>(p.vm.ram + m19::irq + 12) == head);
                require(fired && *reinterpret_cast<unsigned *>(p.vm.ram + m19::irq + 16) == 1);
                printf("IOAPIC %u %u 8\n", mmio, route[0]);
                puts("MSIX 66 0 1");
                printf("PCI %u %u %u %u %u\n", reads, writes, stats->devices, stats->mmioReads, pages);
                for (unsigned i = 0; i < 3; i++)
                {
                    require(stats->classes[i] == config(0x80000008 | (i << 11)) >> 8);
                    printf("DEVICE %u %06x %x\n", i, stats->classes[i], stats->bars[i]);
                }
                return;
            }
            else
            {
                printf("STOP unsupported port %x value %llx RIP %llx\n", io.PortNumber, io.Rax, x.VpContext.Rip);
                require(false);
            }
            check(WHvSetVirtualProcessorRegisters(p.vm.h, 0, names, 1, values));
        }
        require(false);
    }
    void clock()
    {
        FILETIME now{};
        GetSystemTimePreciseAsFileTime(&now);
        stats->utc = ((u64(now.dwHighDateTime) << 32) | now.dwLowDateTime) / 10000 - 11644473600000ull;
        stats->monotonic = GetTickCount64() - clockStart;
    }
    void report(unsigned round)
    {
        for (auto &cpu : stats->cpu)
            require(cpu.cpuid && (cpu.msr & 0xfffff000) == 0xfee00000 && cpu.tsc && cpu.utc == stats->utc &&
                    cpu.uptime == stats->monotonic);
        auto &v = stats->cpu[(round - 1) % 8];
        printf("COMPAT %u %x %x %llu %llu %llu %u\n", round, v.cpuid, v.msr, v.tsc, v.utc, v.uptime, pages);
    }
};
inline bool activate(m17::Platform &p, m18::Live &s)
{
    m20::Package copy{};
    memcpy(copy.data(), p.vm.ram + m20::staging, copy.size());
    auto code = copy.data() + 512;
    m17::Digest digest{};
    constexpr unsigned manifest[] = {0x33585358, 21, entry, 4096};
    if (memcmp(copy.data(), signedService::anchor, 32) ||
        any_of(copy.begin() + 96, copy.begin() + 512, [](BYTE b) { return b != 0; }) ||
        !m17::authenticate(code, 4096, signedService::anchor, copy.data() + 32, digest.data()) ||
        memcmp(code + 4080, manifest, 16))
        return false;
    memcpy(p.vm.ram + entry, code, 4096);
    p.region(entry, 4096, 5);
    p.region(stacks, 8 * 4096, 3);
    memcpy(p.vm.ram + m17::abi, &p.h, sizeof p.h);
    s.services = running;
    printf("THIRD %s %s %x %x\n", m19::hexDigest(digest).c_str(),
           m19::hexDigest(m17::digest(signedService::anchor)).c_str(), entry, entry + 4096);
    return true;
}
inline void observe(m17::Platform &p, unsigned i)
{
    auto x = p.vm.step(i);
    require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.VpContext.Rip == entry &&
            x.IoPortAccess.PortNumber == 0xe7 && x.IoPortAccess.AccessInfo.IsWrite &&
            x.IoPortAccess.AccessInfo.AccessSize == 4 && x.VpContext.InstructionLength == 2);
    WHV_REGISTER_NAME rip = WHvX64RegisterRip;
    WHV_REGISTER_VALUE next{};
    next.Reg64 = entry + 2;
    check(WHvSetVirtualProcessorRegisters(p.vm.h, i, &rip, 1, &next));
    printf("ENTER3 %u %llx\n", i, x.VpContext.Rip);
}
} // namespace m21
