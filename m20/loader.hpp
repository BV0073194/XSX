#pragma once
namespace m20
{
// A single laboratory namespace. Register access and queue doorbells use
// the Report transport; all DMA destinations are fixed by the device model.
inline void configureStorage(m17::Platform &p, const m18::SSD &ssd)
{
    auto ram = p.vm.ram;
    require(p.report(0) == enable);
    auto r = reinterpret_cast<unsigned *>(ram + regs);
    require(r[5] == 0x460001 && r[9] == 0x30003 && r[10] == adminSq && !r[11] && r[12] == adminCq && !r[13]);
    r[7] = 1;
    for (unsigned i = 0; i < 3; i++)
    {
        require(p.report(0) == submit);
        m19::Command cmd{};
        memcpy(&cmd, ram + adminSq + i * sizeof cmd, sizeof cmd);
        require(!cmd.reserved && !cmd.metadata && !cmd.second && !cmd.count && !cmd.control && !cmd.ref && !cmd.tag);
        if (!i)
        {
            require(cmd.op == 6 && cmd.ns == 1 && !cmd.lba && cmd.prp == nsPage);
            auto n = reinterpret_cast<m17::U64 *>(ram + nsPage);
            n[0] = n[1] = n[2] = ssd.f.sectors;
            ram[nsPage + 130] = 9;
        }
        else if (i == 1)
        {
            require(!cmd.ns && cmd.op == 0x10005 && cmd.prp == m19::completion && cmd.lba == 0x3000f0001ULL);
        }
        else
        {
            require(!cmd.ns && cmd.op == 0x20001 && cmd.prp == m19::queue && cmd.lba == 0x10001000f0001ULL);
        }
        m19::Completion result{0, 0, static_cast<unsigned short>(i + 1), 0, static_cast<unsigned short>(i), 1};
        memcpy(ram + adminCq + i * sizeof result, &result, sizeof result);
    }
    printf("NAMESPACE %llu 512 16\n", ssd.f.sectors);
}
inline bool authorizePage(m17::Platform &p, m18::Live &s)
{
    // All VPs stopped. Never execute out of the guest-writable DMA staging area.
    Package copy{};
    memcpy(copy.data(), p.vm.ram + staging, copy.size());
    auto code = copy.data() + 512;
    m17::Digest digest{};
    constexpr unsigned manifest[] = {0x32585358, version, entry, 4096};
    if (memcmp(copy.data(), second::anchor, 32) ||
        any_of(copy.begin() + 96, copy.begin() + 512, [](BYTE x) { return x != 0; }) ||
        !m17::authenticate(code, 4096, second::anchor, copy.data() + 32, digest.data()) ||
        memcmp(code + 4080, manifest, sizeof manifest))
        return false;
    memcpy(p.vm.ram + entry, code, 4096);
    p.region(entry, 4096, 5);
    p.region(stacks, 8 * 4096, 3);
    memcpy(p.vm.ram + m17::abi, &p.h, sizeof p.h);
    s.approval = approval;
    printf("SECOND %s %s %x %x %u\n", m19::hexDigest(digest).c_str(),
           m19::hexDigest(m17::digest(second::anchor)).c_str(), entry, entry + 4096, version);
    return true;
}
inline void observe(m17::Platform &p, unsigned id)
{
    auto x = p.vm.step(id);
    if (x.ExitReason != WHvRunVpExitReasonX64IoPortAccess || x.VpContext.Rip != entry)
    {
        printf("STOP VP %u exit %x RIP %llx\n", id, unsigned(x.ExitReason), x.VpContext.Rip);
        require(false);
    }
    require(x.IoPortAccess.PortNumber == 0xe8 && x.IoPortAccess.AccessInfo.IsWrite &&
            x.IoPortAccess.AccessInfo.AccessSize == 4 && x.VpContext.InstructionLength == 2);
    WHV_REGISTER_NAME rip = WHvX64RegisterRip;
    WHV_REGISTER_VALUE next{};
    next.Reg64 = x.VpContext.Rip + x.VpContext.InstructionLength;
    check(WHvSetVirtualProcessorRegisters(p.vm.h, id, &rip, 1, &next));
    printf("ENTER2 %u %llx\n", id, x.VpContext.Rip);
}
} // namespace m20
