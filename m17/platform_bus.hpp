#pragma once
namespace m17
{
constexpr unsigned abi = 0x18000, records = 0x19000, disk = 0x20000, screen = 0x30000, stack = 0x60000;
struct Platform
{
    Machine64 vm;
    Handoff h{};
    void region(unsigned va, unsigned len, unsigned flags)
    {
        len = (len + 4095) & ~4095u;
        require(h.ranges < 32 && flags != 7 && va >= base && va <= vm.ram_size && len <= vm.ram_size - va);
        auto pt = reinterpret_cast<U64 *>(vm.ram + 0x4000);
        for (unsigned i = va; i < va + len; i += page)
        {
            require(!pt[i / page]);
            pt[i / page] = i | 0x61ull | ((flags & 2) ? 2 : 0) | ((flags & 4) ? 0 : 1ull << 63);
        }
        vm.map(va, len, WHV_MAP_GPA_RANGE_FLAGS(flags));
        h.map[h.ranges++] = {va, len, flags, 0};
    }
    void setup(const Image &image, const Volume &volume, size_t memory = 0x70000)
    {
        vm.init(8, true, false, (1ull << 14) | (memory > 0x80000 ? 2ull : 0ull), memory);
        h.magic = magic;
        h.version = version;
        h.bytes = sizeof h;
        h.count = vm.created;
        h.volume = disk;
        h.volumeBytes = sizeof lab::payload;
        h.trace = records;
        h.pixels = screen;
        h.width = width;
        h.height = height;
        for (unsigned i = 0; i < h.count; i++)
        {
            WHV_REGISTER_NAME names[] = {WHvX64RegisterApicBase, WHvX64RegisterApicId};
            WHV_REGISTER_VALUE v[2]{};
            check(WHvGetVirtualProcessorRegisters(vm.h, i, names, 2, v));
            U64 local = v[0].Reg64 & 0xfffff000;
            require(local && (!i || local == h.apic));
            h.apic = local;
            h.cpu[i] = {i, v[1].Reg32};
            for (unsigned j = 0; j < i; j++)
                require(h.cpu[j].apic != h.cpu[i].apic);
        }
        // Report(ecx) -> out E9,eax; ret. The second stub tests CR0.WP.
        constexpr BYTE report[] = {0x89, 0xc8, 0xe7, 0xe9, 0xc3};
        constexpr BYTE fault[] = {0xc6, 0x01, 0, 0xf4};
        memcpy(vm.ram + 0x5000, report, sizeof report);
        memcpy(vm.ram + 0x5010, fault, sizeof fault);
        h.map[h.ranges++] = {0x8000, page, 5, 0};
        h.map[h.ranges++] = {0x9000, page, 3, 0};
        memcpy(vm.ram + base, image.bytes.data(), image.bytes.size());
        auto data = volume.read(0, sizeof lab::payload, version, false);
        require(data.size() == sizeof lab::payload && data.size() <= screen - disk);
        memcpy(vm.ram + disk, data.data(), data.size());
        unsigned protection[] = {1, 5, 1, 3, 1};
        for (unsigned i = 0; i < 5; i++)
            region(base + i * page, page, protection[i]);
        region(abi, page, 1);
        region(records, page, 3);
        region(disk, unsigned(data.size()), 1);
        region(screen, width * height * 3, 3);
        region(stack, h.count * page, 3);
        memcpy(vm.ram + abi, &h, sizeof h);
    }
    void enter(unsigned i, U64 rip, U64 arg)
    {
        WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRcx, WHvX64RegisterRdx, WHvX64RegisterRsp};
        WHV_REGISTER_VALUE v[4]{};
        v[0].Reg64 = rip;
        v[1].Reg64 = arg;
        v[2].Reg64 = i;
        v[3].Reg64 = stack + (i + 1) * page - 40;
        check(WHvSetVirtualProcessorRegisters(vm.h, i, names, 4, v));
    }
    void testWrite(unsigned addr)
    {
        auto old = vm.ram[addr];
        enter(0, 0x8010, addr);
        auto x = vm.step(0);
        require(x.ExitReason == WHvRunVpExitReasonException && x.VpException.ExceptionType == 14 &&
                (x.VpException.ErrorCode & 3) == 3 && x.VpException.ExceptionParameter == addr && vm.ram[addr] == old);
    }
    unsigned report(unsigned i, bool externalWatchdog = false)
    {
        WHV_RUN_VP_EXIT_CONTEXT x{};
        if (externalWatchdog)
            check(WHvRunVirtualProcessor(vm.h, i, &x, sizeof x));
        else
            x = vm.step(i);
        return acceptReport(i,x);
    }
    unsigned acceptReport(unsigned i,const WHV_RUN_VP_EXIT_CONTEXT &x)
    {
        if (x.ExitReason != WHvRunVpExitReasonX64IoPortAccess)
        {
            fprintf(stderr, "STOP VP %u exit %x RIP %llx exception %u address %llx\n", i, unsigned(x.ExitReason),
                    x.VpContext.Rip,
                    x.ExitReason == WHvRunVpExitReasonException ? unsigned(x.VpException.ExceptionType) : 0u,
                    x.ExitReason == WHvRunVpExitReasonException      ? x.VpException.ExceptionParameter
                    : x.ExitReason == WHvRunVpExitReasonMemoryAccess ? x.MemoryAccess.Gpa
                                                                     : 0ull);
        }
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.AccessInfo.IsWrite &&
                x.IoPortAccess.AccessInfo.AccessSize == 4 && x.IoPortAccess.PortNumber == 0xe9 &&
                x.VpContext.Rip == 0x8002);
        WHV_REGISTER_NAME rip = WHvX64RegisterRip;
        WHV_REGISTER_VALUE v{};
        v.Reg64 = 0x8004;
        check(WHvSetVirtualProcessorRegisters(vm.h, i, &rip, 1, &v));
        return unsigned(x.IoPortAccess.Rax);
    }
};
} // namespace m17
