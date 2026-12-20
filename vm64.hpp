#pragma once
#include <vector>
// Fixed 0BSD guest payloads. No external image loader.
struct Machine64
{
    WHV_PARTITION_HANDLE h{};
    unsigned created{};
    BYTE *ram{};
    size_t ram_size{};
    // Opt in before init(). A zero count leaves the partition defaults alone.
    WHV_SYNTHETIC_PROCESSOR_FEATURES_BANKS syntheticFeatures{};
    UINT64 referenceTime() const
    {
        UINT64 ticks{};
        UINT32 written{};
        check(WHvGetPartitionProperty(h, WHvPartitionPropertyCodeReferenceTime, &ticks, sizeof ticks, &written));
        require(written == sizeof ticks);
        return ticks;
    }
    ~Machine64()
    {
        while (created)
            WHvDeleteVirtualProcessor(h, --created);
        if (h)
            WHvDeletePartition(h);
        if (ram)
            VirtualFree(ram, 0, MEM_RELEASE);
    }
    struct Region { UINT64 base, bytes; WHV_MAP_GPA_RANGE_FLAGS flags; };
    std::vector<Region> regions;
    void map(UINT64 base, UINT64 bytes, WHV_MAP_GPA_RANGE_FLAGS flags)
    {
        require(base <= ram_size && bytes <= ram_size - base);
        check(WHvMapGpaRange(h, ram + base, base, bytes, flags));
        regions.push_back({base, bytes, flags});
    }
    void init(unsigned count, bool apic = false, bool boot = false, UINT64 exceptions = 0, size_t memory = 0x20000)
    {
        check(WHvCreatePartition(&h));
        check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeProcessorCount, &count, sizeof count));
        if (syntheticFeatures.BanksCount)
            check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeSyntheticProcessorFeaturesBanks,
                                          &syntheticFeatures, sizeof syntheticFeatures));
        if (apic || count == 8)
        {
            WHV_X64_LOCAL_APIC_EMULATION_MODE local = WHvX64LocalApicEmulationModeXApic;
            check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeLocalApicEmulationMode, &local, sizeof local));
        }
        if (exceptions)
        {
            WHV_EXTENDED_VM_EXITS exits{};
            exits.ExceptionExit = 1;
            check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeExtendedVmExits, &exits, sizeof exits));
            check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeExceptionExitBitmap, &exceptions, sizeof exceptions));
        }
        check(WHvSetupPartition(h));
        require(memory >= 0x20000);
        ram_size = memory;
        ram = static_cast<BYTE *>(VirtualAlloc(nullptr, ram_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        require(ram != nullptr);
        auto rw = WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite;
        auto rx = WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagExecute;
        // PML4, PDPT, PD, PT. Pre-set accessed and dirty bits.
        for (int i = 1; i <= 3; i++)
            *reinterpret_cast<UINT64 *>(ram + i * 4096) = (i + 1) * 4096 + 0x23;
        auto pt = reinterpret_cast<UINT64 *>(ram + 0x4000);
        pt[8] = 0x5021;
        pt[9] = 0x8000000000006063ULL;
        map(4096, 16384, rw);
        map(0x5000, 4096, rx);
        map(0x6000, 4096, rw);
        for (unsigned i = 0; i < count; i++)
        {
            check(WHvCreateVirtualProcessor(h, i, 0));
            ++created;
            if (boot && i)
                continue;
            WHV_REGISTER_NAME names[] = {WHvX64RegisterCr0,  WHvX64RegisterCr3,    WHvX64RegisterCr4,
                                         WHvX64RegisterEfer, WHvX64RegisterCs,     WHvX64RegisterSs,
                                         WHvX64RegisterRip,  WHvX64RegisterRflags, WHvX64RegisterRdi,
                                         WHvX64RegisterRbx,  WHvX64RegisterTr,     WHvRegisterInternalActivityState};
            // Only APIC partitions accept activity state. Clear startup suspend for direct AP entry.
            WHV_REGISTER_VALUE v[12]{};
            v[0].Reg64 = 0x80010033;
            v[1].Reg64 = 4096;
            v[2].Reg64 = 0x20;
            v[3].Reg64 = 0xd00;
            v[4].Segment.Limit = 0xffffffff;
            v[4].Segment.Selector = 8;
            v[4].Segment.Attributes = 0xa09b;
            v[5].Segment.Limit = 0xffffffff;
            v[5].Segment.Selector = 16;
            v[5].Segment.Attributes = 0xc093;
            v[6].Reg64 = 0x8000;
            v[7].Reg64 = 2;
            v[8].Reg64 = 0x9000 + i * 8;
            v[9].Reg64 = i;
            v[10].Segment.Limit = 0x67;
            v[10].Segment.Selector = 24;
            v[10].Segment.Attributes = 0x8b;
            check(WHvSetVirtualProcessorRegisters(h, i, names, (apic || count == 8) ? 12 : 11, v));
        }
    }
    WHV_RUN_VP_EXIT_CONTEXT step(unsigned i, unsigned ms = 2000)
    {
        WHV_RUN_VP_EXIT_CONTEXT x{};
        check(boundedRun(h, i, &x, ms));
        if (x.ExitReason == WHvRunVpExitReasonMemoryAccess)
            cout << "Blocked GPA " << hex << x.MemoryAccess.Gpa << dec << endl;
        return x;
    }
};
int milestone(string mode)
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
        return 77;
    Machine64 vm;
    vm.init(mode == "eight" ? 8 : mode == "smp" ? 2 : 1, mode == "apic");
    // mov rax,0x1122334455667788; add rax,rbx; mov [rdi],rax; hlt
    constexpr BYTE program[] = {0x48, 0xb8, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22,
                                0x11, 0x48, 1,    0xd8, 0x48, 0x89, 7,    0xf4};
    memcpy(vm.ram + 0x5000, program, sizeof program);
    auto data = reinterpret_cast<UINT64 *>(vm.ram + 0x6000);
    if (mode == "watchdog")
    {
        // jmp $
        vm.ram[0x5000] = 0xeb;
        vm.ram[0x5001] = 0xfe;
        require(vm.step(0, 50).ExitReason == WHvRunVpExitReasonCanceled);
        cout << "Spin loop cancelled" << endl;
        return 0;
    }
    if (mode == "eight")
    {
        vm.ram[0x5010] = 0xe6;
        vm.ram[0x5011] = 0xe9;
        array<exception_ptr, 8> errors{};
        vector<jthread> threads;
        for (unsigned i = 0; i < 8; i++)
            threads.emplace_back([&, i] {
                try
                {
                    auto x = vm.step(i);
                    require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.PortNumber == 0xe9);
                }
                catch (...)
                {
                    errors[i] = current_exception();
                }
            });
        threads.clear();
        for (unsigned i = 0; i < 8; i++)
        {
            if (errors[i])
                rethrow_exception(errors[i]);
            require(data[i] == 0x1122334455667788ULL + i);
        }
        cout << "Eight VP signatures verified" << endl;
        return 0;
    }
    if (mode == "apic")
    {
        auto pt = reinterpret_cast<UINT64 *>(vm.ram + 0x4000);
        pt[11] = 0x80000000fee0007bULL;
        // GDT code descriptor and vector 0x40 interrupt gate at 0x9100+0x400.
        data[2] = 0x00cf93000000ffffULL;
        data[1] = 0x00af9b000000ffffULL;
        data[0x500 / 8] = 0x00008e0000088100ULL;
        WHV_REGISTER_NAME names[] = {WHvX64RegisterGdtr, WHvX64RegisterIdtr, WHvX64RegisterRsp, WHvX64RegisterApicBase};
        WHV_REGISTER_VALUE v[4]{};
        v[0].Table.Base = 0x9000;
        v[0].Table.Limit = 23;
        v[1].Table.Base = 0x9100;
        v[1].Table.Limit = 0xeff;
        v[2].Reg64 = 0xa000;
        v[3].Reg64 = 0xfee00900;
        check(WHvSetVirtualProcessorRegisters(vm.h, 0, names, 4, v));
        // mov esi,0xb000; enable APIC; timer vector 64; one shot count 100000; sti; spin until ISR
        constexpr BYTE setup[] = {0xbe, 0,    0xb0, 0, 0, 0xc7, 0x86, 0xf0, 0,    0, 0,    0xff, 1,    0,    0,
                                  0xc7, 0x86, 0x20, 3, 0, 0,    0x40, 0,    0,    0, 0xc7, 0x86, 0x80, 3,    0,
                                  0,    0xa0, 0x86, 1, 0, 0xfb, 0x90, 0x83, 0x3f, 0, 0x74, 0xfb, 0xfa, 0xe6, 0xe9};
        // inc dword [rdi]; mov dword [rsi+0xb0],0 (EOI); iretq
        constexpr BYTE handler[] = {0xff, 7, 0xc7, 0x86, 0xb0, 0, 0, 0, 0, 0, 0, 0, 0x48, 0xcf};
        memcpy(vm.ram + 0x5000, setup, sizeof setup);
        memcpy(vm.ram + 0x5100, handler, sizeof handler);
        auto x = vm.step(0);
        cout << "Timer exit " << hex << x.ExitReason << " RIP " << x.VpContext.Rip << " ticks " << dec << data[0]
             << endl;
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.PortNumber == 0xe9 && data[0] == 1);
        return 0;
    }
    if (mode == "paging")
    {
        // Expose PT at 0xa000. Guest creates VA 0xb000 -> GPA 0x7000, reloads CR3,
        // stores a marker, then remaps the same VA to GPA 0x6000 and invalidates.
        reinterpret_cast<UINT64 *>(vm.ram + 0x4000)[10] = 0x8000000000004063ULL;
        vm.map(0x7000, 4096, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite);
        constexpr BYTE page[] = {0xbe, 0x58, 0xa0, 0,    0,    0xbf, 0,    0xb0, 0,    0,    0x48,
                                 0xb8, 3,    0x70, 0,    0,    0,    0,    0,    0x80, 0x48, 0x89,
                                 6,    0x0f, 0x20, 0xd9, 0x0f, 0x22, 0xd9, 0xc6, 7,    0x42, 0xc6,
                                 0x46, 1,    0x60, 0xf,  1,    0x3f, 0xc6, 7,    0x77, 0xf4};
        memcpy(vm.ram + 0x5000, page, sizeof page);
        require(vm.step(0).ExitReason == WHvRunVpExitReasonX64Halt);
        require(vm.ram[0x7000] == 0x42 && data[0] == 0x77);
        cout << "Guest remap verified" << endl;
        return 0;
    }
    if (mode == "displaydisk")
    {
        // OUT d0 writes sector AL, d1 reads it, d2 presents the shared page.
        // Fill 512 bytes with a color, write sector 3, clear it, read back,
        // repeat the first row group over the 32x32 framebuffer and present.
        constexpr BYTE client[] = {0xb8, 0x22, 0xaa, 0x44, 0xff, 0xb9, 128,  0,    0,    0,    0xf3, 0xab, 0xb0, 3,
                                   0xe6, 0xd0, 0xbf, 0,    0x90, 0,    0,    0x31, 0xc0, 0xb9, 128,  0,    0,    0,
                                   0xf3, 0xab, 0xb0, 3,    0xe6, 0xd1, 0xbe, 0,    0x90, 0,    0,    0xb9, 0x80, 3,
                                   0,    0,    0xf3, 0xa5, 0xe6, 0xd2, 0xb0, 8,    0xe6, 0xd1, 0xf4};
        memcpy(vm.ram + 0x5000, client, sizeof client);
        array<array<BYTE, 512>, 8> disk{};
        array<UINT32, 1024> front{};
        auto service = [&]() {
            auto x = vm.step(0);
            require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess);
            auto &io = x.IoPortAccess;
            auto a = io.AccessInfo;
            require(a.IsWrite && !a.StringOp && !a.RepPrefix && a.AccessSize == 1 &&
                    x.VpContext.InstructionLength == 2);
            BYTE sector = BYTE(io.Rax);
            if (io.PortNumber == 0xd2)
                memcpy(front.data(), data, sizeof front);
            else if (sector >= disk.size())
                return false;
            else if (io.PortNumber == 0xd0)
                memcpy(disk[sector].data(), data, 512);
            else if (io.PortNumber == 0xd1)
                memcpy(data, disk[sector].data(), 512);
            else
                return false;
            WHV_REGISTER_NAME rip = WHvX64RegisterRip;
            WHV_REGISTER_VALUE next{};
            next.Reg64 = x.VpContext.Rip + 2;
            check(WHvSetVirtualProcessorRegisters(vm.h, 0, &rip, 1, &next));
            return true;
        };
        require(service() && service() && service());
        require(all_of(front.begin(), front.end(), [](UINT32 pixel) { return pixel == 0xff44aa22; }));
        require(!service());
        cout << "512-byte sector round trip, 1024 pixels verified, sector 8 rejected" << endl;
        return 0;
    }
    if (mode == "protect")
    {
        // Test WHP independently by allowing each attempted access in the guest PT.
        auto pt = reinterpret_cast<UINT64 *>(vm.ram + 0x4000);
        pt[8] = 0x5063;
        pt[9] = 0x6063;
        // mov byte ptr [rip-7],0; jmp rdi
        constexpr BYTE probe[] = {0xc6, 5, 0xf9, 0xff, 0xff, 0xff, 0, 0xff, 0xe7};
        memcpy(vm.ram + 0x5000, probe, sizeof probe);
        auto w = vm.step(0);
        require(w.ExitReason == WHvRunVpExitReasonMemoryAccess && w.MemoryAccess.Gpa == 0x5000 &&
                w.MemoryAccess.AccessInfo.AccessType == WHvMemoryAccessWrite && vm.ram[0x5000] == 0xc6);
        WHV_REGISTER_NAME rip = WHvX64RegisterRip;
        WHV_REGISTER_VALUE next{};
        next.Reg64 = 0x8007;
        check(WHvSetVirtualProcessorRegisters(vm.h, 0, &rip, 1, &next));
        auto x = vm.step(0);
        require(x.ExitReason == WHvRunVpExitReasonMemoryAccess && x.MemoryAccess.Gpa == 0x6000 &&
                x.MemoryAccess.AccessInfo.AccessType == WHvMemoryAccessExecute);
        return 0;
    }
    if (mode == "smp")
    {
        // Both VPs increment the same counter 10000 times after writing their own slot.
        // mov ecx,10000; lock inc qword [0x9010]; loop -11; hlt
        constexpr BYTE loop[] = {0xb9, 0x10, 0x27, 0, 0, 0xf0, 0x48, 0xff, 4, 0x25, 0x10, 0x90, 0, 0, 0xe2, 0xf5, 0xf4};
        memcpy(vm.ram + 0x5010, loop, sizeof loop);
        exception_ptr error;
        jthread second([&] {
            try
            {
                require(vm.step(1).ExitReason == WHvRunVpExitReasonX64Halt);
            }
            catch (...)
            {
                error = current_exception();
            }
        });
        require(vm.step(0).ExitReason == WHvRunVpExitReasonX64Halt);
        second.join();
        if (error)
            rethrow_exception(error);
        require(data[0] == 0x1122334455667788ULL && data[1] == data[0] + 1 && data[2] == 20000);
        cout << "Shared increments " << dec << data[2] << endl;
        return 0;
    }
    if (mode == "devices")
    {
        // in al,0xea; add al,1; out 0xe9,al; out 0xeb,al; hlt
        constexpr BYTE io[] = {0xe4, 0xea, 4, 1, 0xe6, 0xe9, 0xe6, 0xeb, 0xf4};
        memcpy(vm.ram + 0x5000, io, sizeof io);
        BYTE mailbox = 0;
        auto service = [&]() {
            auto x = vm.step(0);
            require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess);
            auto &p = x.IoPortAccess;
            auto a = p.AccessInfo;
            if (a.StringOp || a.RepPrefix || a.AccessSize != 1 || x.VpContext.InstructionLength != 2)
                return false;
            WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax};
            WHV_REGISTER_VALUE v[2]{};
            v[0].Reg64 = x.VpContext.Rip + 2;
            v[1].Reg64 = p.Rax;
            if (!a.IsWrite && p.PortNumber == 0xea)
                v[1].Reg8 = 41;
            else if (a.IsWrite && p.PortNumber == 0xe9)
                mailbox = v[1].Reg8;
            else
                return false;
            check(WHvSetVirtualProcessorRegisters(vm.h, 0, names, 2, v));
            return true;
        };
        require(service() && service() && mailbox == 42);
        require(!service());
        cout << "Mailbox 42, unsupported port rejected" << endl;
        return 0;
    }
    require(mode == "long64");
    require(vm.step(0).ExitReason == WHvRunVpExitReasonX64Halt);
    require(data[0] == 0x1122334455667788ULL);
    return 0;
}
