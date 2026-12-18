#pragma once
#include "vm64.hpp"
#include "disk.hpp"
#include "kernel.inc"
#include <span>
int bootOnce(UINT64 &counter, bool visible = false, bool negative = false)
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
        return 77;
    Machine64 vm;
    vm.init(8, true, true);
    static_assert(sizeof kernel <= 4096);
    memcpy(vm.ram + 0x5000, kernel, sizeof kernel);
    auto pt = reinterpret_cast<UINT64 *>(vm.ram + 0x4000);
    constexpr UINT64 nx = 1ULL << 63;
    pt[5] = 0x5021;
    pt[6] = nx | 0x6063;
    pt[10] = nx | 0x4063;
    pt[11] = nx | 0xfee0007b;
    for (unsigned i = 16; i < 32; i++)
        pt[i] = nx | (i * 4096 + 3);
    auto rw = WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite;
    check(WHvMapGpaRange(vm.h, vm.ram + 0x7000, 0x7000, 4096, rw));
    check(WHvMapGpaRange(vm.h, vm.ram + 0x10000, 0x10000, 0x10000, rw));
    auto d = reinterpret_cast<UINT64 *>(vm.ram + 0x6000);
    d[16] = 0x6100001f;
    d[18] = 0x62000dff;
    d[33] = 0x00af9b000000ffffULL;
    d[34] = 0x00cf93000000ffffULL;
    d[64 + 14 * 2] = 0x00008e0000088200ULL;
    d[64 + 65 * 2] = 0x00008e0000088300ULL;
    d[64 + 66 * 2] = 0x00008e0000088700ULL;
    d[64 + 67 * 2] = 0x00008e0000088720ULL;
    WHV_REGISTER_NAME rip = WHvX64RegisterRip;
    WHV_REGISTER_VALUE entry{};
    entry.Reg64 = negative ? 0x8600 : 0x8100;
    check(WHvSetVirtualProcessorRegisters(vm.h, 0, &rip, 1, &entry));
    if (negative)
    {
        auto fault = vm.step(0);
        require(fault.ExitReason == WHvRunVpExitReasonX64IoPortAccess && fault.IoPortAccess.PortNumber == 0xef &&
                d[0] == 0 && pt[13] == 0);
        VirtualDisk test;
        array<BYTE, 512> block{};
        require(!test.request(true, 0, block) && !test.request(false, 128, block) && !test.request(true, 255, block));
        cout << "Unexpected page rejected, reserved and invalid sectors rejected" << endl;
        return 0;
    }
    array<WHV_RUN_VP_EXIT_CONTEXT, 8> exits{};
    array<exception_ptr, 8> errors{};
    vector<jthread> aps;
    for (unsigned i = 1; i < 8; i++)
        aps.emplace_back([&, i] {
            try
            {
                exits[i] = vm.step(i, 3000);
            }
            catch (...)
            {
                errors[i] = current_exception();
            }
        });
    VirtualDisk disk;
    disk.open();
    auto io = [&](unsigned port) {
        auto event = vm.step(0);
        cout << "BSP expected port " << hex << port << " RIP " << event.VpContext.Rip << " exit " << event.ExitReason
             << dec << endl;
        require(event.ExitReason == WHvRunVpExitReasonX64IoPortAccess);
        auto &p = event.IoPortAccess;
        auto a = p.AccessInfo;
        require(a.IsWrite && !a.StringOp && !a.RepPrefix && a.AccessSize == 1 && p.PortNumber == port &&
                event.VpContext.InstructionLength == 2);
        entry.Reg64 = event.VpContext.Rip + 2;
        check(WHvSetVirtualProcessorRegisters(vm.h, 0, &rip, 1, &entry));
        return BYTE(p.Rax);
    };
    auto buffer = reinterpret_cast<UINT64 *>(vm.ram + 0x1c000);
    auto sector = io(0xd1);
    require(sector == 1);
    span<BYTE, 512> block(vm.ram + 0x1c000, 512);
    // Snapshot writes and publish reads before signaling BSP APIC ID 0.
    unsigned long long previous{};
    exception_ptr ioFailure;
    auto submit = [&](bool write) {
        return jthread([&, write] {
            try
            {
                array<BYTE, 512> staging{};
                if (write)
                    memcpy(staging.data(), block.data(), 512);
                require(disk.request(write, sector, staging));
                if (!write)
                    memcpy(&previous, staging.data(), 8);
                if (!write)
                    memcpy(block.data(), staging.data(), 512);
                WHV_INTERRUPT_CONTROL irq{};
                irq.Vector = write ? 0x43 : 0x42;
                irq.Destination = 0;
                check(WHvRequestInterrupt(vm.h, &irq, sizeof irq));
            }
            catch (...)
            {
                ioFailure = current_exception();
            }
        });
    };
    auto reader = submit(false);
    auto requested = io(0xd0);
    reader.join();
    if (ioFailure)
        rethrow_exception(ioFailure);
    require(*buffer == previous + 1);

    require(requested == sector);
    auto writer = submit(true);
    counter = *buffer;
    io(0xd2);
    writer.join();
    if (ioFailure)
        rethrow_exception(ioFailure);
    require(d[6] == 0x100000001ULL);
    cout << "BSP disk IRQs 0x42/0x43 acknowledged" << endl;
    auto x = vm.step(0);
    aps.clear();
    cout << "online " << hex << d[1] << " ipi " << d[2] << endl;
    for (unsigned i = 1; i < 8; i++)
        cout << "AP " << i << " exit " << exits[i].ExitReason << " RIP " << exits[i].VpContext.Rip << endl;
    for (unsigned i = 1; i < 8; i++)
    {
        if (errors[i])
            rethrow_exception(errors[i]);
        require(exits[i].ExitReason == WHvRunVpExitReasonX64IoPortAccess && exits[i].IoPortAccess.PortNumber == 0xe9);
    }
    require(d[1] == 254 && d[2] == 254 && d[3] == 254);
    auto pixels = reinterpret_cast<UINT32 *>(vm.ram + 0x18000);
    for (unsigned i = 0; i < 4096; i++)
        require(pixels[i] == (i % 512 < 64 ? 0xff241810u : 0xffe2d04au - (i / 512) * 0x100e02u));
    gpu(vm.ram + 0x18000, visible);
    cout << "BSP exit " << hex << x.ExitReason << " rip " << x.VpContext.Rip << " faults " << d[0] << endl;
    require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.PortNumber == 0xe9);
    require(d[0] == 1 && *reinterpret_cast<UINT32 *>(vm.ram + 0x7000) == 0x12345678);
    return 0;
}

int boot(bool visible)
{
    UINT64 first{}, second{};
    if (auto rc = bootOnce(first))
        return rc;
    if (auto rc = bootOnce(second, visible))
        return rc;
    require(second == first + 1);
    cout << dec << "Persistent boot counters " << first << " -> " << second << endl;
    return 0;
}
