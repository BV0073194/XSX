#pragma once
#include "device.hpp"
namespace m19
{
using namespace m17;
inline string hexDigest(const Digest &d)
{
    string s;
    for (auto b : d)
    {
        char buf[3];
        sprintf_s(buf, "%02x", b);
        s += buf;
    }
    return s;
}
inline void checksum(BYTE *p, unsigned n, unsigned offset)
{
    BYTE sum{};
    for (unsigned i = 0; i < n; i++)
        sum += p[i];
    p[offset] = BYTE(0 - sum);
}
inline void tables(Platform &p)
{
    auto r = p.vm.ram + firmware, x = r + 64, m = r + 128;
    auto put = m18::SSD::put;
    memcpy(r, "RSD PTR XSXLAB", 14);
    r[15] = 2;
    put(r + 20, 36, 4);
    put(r + 24, firmware + 64, 8);
    checksum(r, 20, 8);
    checksum(r, 36, 32);
    for (auto t : {x, m})
    {
        memcpy(t, t == x ? "XSDT" : "APIC", 4);
        put(t + 4, t == x ? 44 : 108, 4);
        t[8] = 1;
        memcpy(t + 10, "XSXLABLABVM019", 14);
    }
    put(x + 36, firmware + 128, 8);
    checksum(x, 44, 9);
    put(m + 36, p.h.apic, 4);
    for (unsigned i = 0; i < 8; i++)
    {
        auto e = m + 44 + i * 8;
        e[1] = 8;
        e[2] = BYTE(i);
        e[3] = BYTE(p.h.cpu[i].apic);
        e[4] = 1;
    }
    checksum(m, 108, 9);
    p.h.acpi = firmware;
    p.h.madt = firmware + 128;
    p.region(firmware, page, 1);
}
inline void configure(Platform &p)
{
    tables(p);
    auto &vm = p.vm;
    p.h.nvme = 1;
    p.region(queue, page, 3);
    p.region(completion, page, 1);
    p.region(irq, page, 3);
    // 2 MiB pages above the low-memory firmware and PE area.
    auto pd = reinterpret_cast<U64 *>(vm.ram + 0x3000);
    for (unsigned i = 1; i < vm.ram_size / framebuffer; i++)
        pd[i] = U64(i) * framebuffer | 0x80000000000000e3ULL;
    vm.map(framebuffer, vm.ram_size - framebuffer, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite);
    p.h.map[p.h.ranges++] = {framebuffer, vm.ram_size - framebuffer, 3, 0};
    auto pt = reinterpret_cast<U64 *>(vm.ram + 0x4000);
    pt[11] = p.h.apic | 0x800000000000007bULL;
    auto gdt = reinterpret_cast<U64 *>(vm.ram + 0x6000);
    gdt[1] = 0x00af9b000000ffffULL;
    gdt[2] = 0x00cf93000000ffffULL;
    // Timer, IPI, storage and clock interrupt gates. Atomic count, local APIC EOI, iretq.
    for (unsigned v = 0; v < 4; v++)
    {
        gdt[0x500 / 8 + 2 * v] = 0x00008e0000088100ULL + 32 * v;
        BYTE isr[] = {0xf0, 0xff, 0x04, 0x25, BYTE(v >= 2 ? 4 * (v + 1) : 4 * v),
                      0x20, 0x07, 0,    0xc7, 0x04,
                      0x25, 0xb0, 0xb0, 0,    0,
                      0,    0,    0,    0,    0x48,
                      0xcf};
        memcpy(vm.ram + 0x5100 + 32 * v, isr, sizeof isr);
    }
    for (unsigned i = 0; i < 8; i++)
    {
        WHV_REGISTER_NAME names[] = {WHvX64RegisterGdtr, WHvX64RegisterIdtr, WHvX64RegisterApicBase};
        WHV_REGISTER_VALUE v[3]{};
        v[0].Table.Base = 0x9000;
        v[0].Table.Limit = 23;
        v[1].Table.Base = 0x9100;
        v[1].Table.Limit = 0xeff;
        v[2].Reg64 = p.h.apic | (i ? 0x800 : 0x900);
        check(WHvSetVirtualProcessorRegisters(vm.h, i, names, 3, v));
    }
}
inline void stepEntry(Platform &p, unsigned i, unsigned entry)
{
    WHV_REGISTER_NAME regs[] = {WHvX64RegisterRflags, WHvX64RegisterRip};
    WHV_REGISTER_VALUE v[2]{};
    check(WHvGetVirtualProcessorRegisters(p.vm.h, i, regs, 2, v));
    require(v[1].Reg64 == entry);
    v[0].Reg64 |= 0x100;
    check(WHvSetVirtualProcessorRegisters(p.vm.h, i, regs, 1, v));
    auto x = p.vm.step(i);
    require(x.ExitReason == WHvRunVpExitReasonException && x.VpException.ExceptionType == 1 &&
            x.VpContext.Rip > entry && x.VpContext.Rip <= entry + 15);
    v[0].Reg64 = x.VpContext.Rflags & ~0x100ull;
    check(WHvSetVirtualProcessorRegisters(p.vm.h, i, regs, 1, v));
    printf("ENTRY %u %x %llx\n", i, entry, x.VpContext.Rip);
}
// One preconfigured I/O queue. The lab transport uses a Report doorbell.
inline void device(Platform &p, m18::SSD &ssd, unsigned request, unsigned index, bool services = false)
{
    auto dst = p.vm.ram + completion;
    if (request == pci)
    {
        unsigned config[] = {0x00191234, 0x00000006, 0x01080201, 0, p.h.nvme == 2 ? m20::regs : 0};
        memcpy(dst + 128, config, sizeof config);
        return;
    }
    require(request == ring && index < (services ? 24 : (p.h.nvme == 2 ? 4 + m20::sectors : 4)));
    Command cmd{};
    memcpy(&cmd, p.vm.ram + queue + (index % 16) * sizeof cmd, sizeof cmd);
    require(cmd.op == ((index << 16) | 2) && cmd.ns == 1 && cmd.prp == m18::buffer && !cmd.second && !cmd.count &&
            !cmd.metadata && !cmd.reserved && !cmd.control && !cmd.ref && !cmd.tag);
    if (index == 23)
        require(services && cmd.lba == 1);
    else if (index >= 13)
        require(services && cmd.lba == (index == 13 ? 2 : m21::slot + index - 14));
    else if (index >= 4)
        require(cmd.lba == m20::slot + index - 4);
    ssd.f.transfer(cmd.lba, p.vm.ram + m18::buffer, 512);
    Completion c{0,
                 0,
                 static_cast<unsigned short>((index + 1) % 16),
                 1,
                 static_cast<unsigned short>(index),
                 static_cast<unsigned short>(index < 16)};
    memcpy(dst + (index % 16) * sizeof c, &c, sizeof c);
    if (p.h.nvme == 2)
    {
        WHV_INTERRUPT_CONTROL signal{};
        signal.Vector = 66;
        signal.Destination = p.h.cpu[0].apic;
        if (index == 23)
        {
            auto msg = reinterpret_cast<unsigned *>(p.vm.ram + m20::regs + 0x800);
            require(msg[0] == 0xfee00000 && !msg[1] && msg[2] == 66 && !msg[3]);
            signal.Vector = msg[2];
            signal.Destination = (msg[0] >> 12) & 255;
        }
        check(WHvRequestInterrupt(p.vm.h, &signal, sizeof signal));
    }
}
inline void sample(Platform &p, unsigned round, unsigned index, bool services = false)
{
    auto counts = reinterpret_cast<unsigned *>(p.vm.ram + irq);
    require(counts[0] == round && counts[1] == round * 7);
    WHV_REGISTER_NAME regs[] = {WHvX64RegisterRip, WHvX64RegisterRsp, WHvX64RegisterRax, WHvX64RegisterCr3};
    WHV_REGISTER_VALUE v[4]{};
    check(WHvGetVirtualProcessorRegisters(p.vm.h, index, regs, 4, v));
    auto sp = v[1].Reg64;
    auto bottom = services ? m21::stacks : p.h.nvme == 2 ? m20::stacks : stack;
    require(sp >= bottom + index * page && sp <= bottom + (index + 1) * page - 8 && v[0].Reg64 == 0x8004);
    U64 target{};
    memcpy(&target, p.vm.ram + sp, 8);
    auto start = services ? m21::entry : p.h.nvme == 2 ? m20::entry : base + page;
    require(target >= start && target < start + page);
    WHV_REGISTER_NAME flags = WHvX64RegisterRflags;
    WHV_REGISTER_VALUE f{};
    check(WHvGetVirtualProcessorRegisters(p.vm.h, index, &flags, 1, &f));
    f.Reg64 |= 0x100;
    check(WHvSetVirtualProcessorRegisters(p.vm.h, index, &flags, 1, &f));
    auto x = p.vm.step(index);
    require(x.ExitReason == WHvRunVpExitReasonException && x.VpException.ExceptionType == 1 &&
            x.VpContext.Rip == target);
    f.Reg64 = x.VpContext.Rflags & ~0x100ull;
    check(WHvSetVirtualProcessorRegisters(p.vm.h, index, &flags, 1, &f));
    auto stub = v[0].Reg64;
    check(WHvGetVirtualProcessorRegisters(p.vm.h, index, regs, 4, v));
    require(v[0].Reg64 == target && v[1].Reg64 == sp + 8);
    printf("TRACE %u %u %llx %llx %llx %llx %llx %u %u\n", round, index, stub, v[0].Reg64, v[1].Reg64, v[2].Reg64,
           v[3].Reg64, counts[0], counts[1]);
}
inline bool audit(const m18::Recovery &r)
{
    bool ok = r.found == 46 && r.verified == 46 && !r.failed;
    for (unsigned i = 0; i < 3; i++)
    {
        auto hash = hexDigest(r.core[i].hash);
        bool match = hash == xbox::recovery_stage::pinnedHashes[i] && r.core[i].pages;
        ok &= match;
        printf("XVD %s %u %s %d\n", xbox::recovery_stage::names[i], r.core[i].pages, hash.c_str(), int(match));
    }
    auto decision = XboxProvider{}.evaluate(ok ? 0 : 7);
    printf("DECISION %d\n", decision.exitCode());
    return ok && decision.exitCode() == 10;
}
inline void negativeTests()
{
    Manager manager;
    vector<BYTE> changed(begin(lab::payload), end(lab::payload));
    changed.back() ^= 1;
    require(!manager.stage(changed, version) && !manager.loads);
    require(!image_auth::verify(span<BYTE>(changed).first(512)).intact());
    require(!image_auth::verify(changed).intact());
    require(XboxProvider{}.evaluate(0).exitCode() == 10 && XboxProvider{}.evaluate(9).exitCode() == 9 &&
            XboxProvider{}.evaluate(4).exitCode() == 1);
}
} // namespace m19
