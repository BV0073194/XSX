#pragma once
#include <bcrypt.h>
#include <fstream>
#include <string>
#include <source_location>
#include "init.inc"
#include "shell.inc"
inline void verify(bool yes, source_location loc = source_location::current())
{
    if (!yes)
    {
        cerr << "Linux check line " << loc.line() << endl;
        require(false);
    }
}
#include "limits.hpp"
#include "asyncdisk.hpp"
#include "scanout.hpp"
#include "acpi.hpp"
struct LinuxVM
{
    static string sha256(vector<BYTE> &b)
    {
        BCRYPT_ALG_HANDLE alg{};
        verify(!BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0));
        BYTE digest[32];
        auto status = BCryptHash(alg, nullptr, 0, b.data(), ULONG(b.size()), digest, 32);
        BCryptCloseAlgorithmProvider(alg, 0);
        verify(!status);
        string hash;
        for (auto c : digest)
        {
            hash += "0123456789abcdef"[c >> 4];
            hash += "0123456789abcdef"[c & 15];
        }
        return hash;
    }
    Machine64 vm;
    static constexpr unsigned size = 512u << 20;
    static constexpr unsigned leaf = 0x58535835;
    template <class T> void put(unsigned offset, T value)
    {
        memcpy(vm.ram + offset, &value, sizeof value);
    }
    void load(bool multi = false)
    {
        ifstream in(L"C:\\Program Files\\WSL\\tools\\kernel", ios::binary | ios::ate);
        if (!in || in.tellg() != 15795200)
        {
            cerr << "Expected locally installed WSL kernel 6.18.58.1" << endl;
            verify(false);
        }
        vector<BYTE> b(15795200);
        in.seekg(0);
        verify(bool(in.read((char *)b.data(), b.size())));
        auto hash = sha256(b);
        cout << "Local kernel SHA256 " << hash << endl;
        verify(hash == "4845ac8718804c91f3b5cbb9c09c856732612af4e1729faf402f727b0f3285b6");
        auto &h = vm.h;
        check(WHvCreatePartition(&h));
        UINT32 one = multi ? 8 : 1;
        if (multi)
        {
            auto apic = WHvX64LocalApicEmulationModeXApic;
            check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeLocalApicEmulationMode, &apic, sizeof apic));
        }
        check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeProcessorCount, &one, 4));

        WHV_EXTENDED_VM_EXITS ex{};
        ex.X64CpuidExit = 1;
        check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeExtendedVmExits, &ex, sizeof ex));
        check(WHvSetPartitionProperty(h, WHvPartitionPropertyCodeCpuidExitList, &leaf, 4));
        check(WHvSetupPartition(h));
        const unsigned ramSize = multi ? 1024u << 20 : size;
        auto r = vm.ram = (BYTE *)VirtualAlloc(nullptr, ramSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        verify(r);
        auto flags = WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite | WHvMapGpaRangeFlagExecute;
        check(WHvMapGpaRange(h, r, 0, ramSize, flags));
        constexpr unsigned params = 0x10000, cmd = 0x20000, base = 0x1000000, rd = 0x18000000;
        static_assert(sizeof initrd < 0x100000);
        memcpy(r + base, b.data() + 16384, b.size() - 16384);
        unsigned rdSize = sizeof initrd;
        if (multi)
        {
            wchar_t path[MAX_PATH]{};
            auto len = GetModuleFileNameW(nullptr, path, MAX_PATH);
            verify(len && len < MAX_PATH);
            wstring file(path);
            file.resize(file.find_last_of(L"\\") + 1);
            ifstream stream((file + L"shell.cpio").c_str(), ios::binary | ios::ate);
            verify(stream && stream.tellg() > 0 && stream.tellg() < (8 << 20));
            rdSize = unsigned(stream.tellg());
            vector<BYTE> image(rdSize);
            stream.seekg(0);
            verify(bool(stream.read((char *)image.data(), rdSize)));
            verify(sha256(image) == shellHash);
            memcpy(r + rd, image.data(), image.size());
        }
        else
            memcpy(r + rd, initrd, sizeof initrd);
        memcpy(r + params + 0x1f1, b.data() + 0x1f1, 0x202 + b[0x201] - 0x1f1);
        r[params + 0x210] = 0xff;
        put(params + 0x214, base);
        put(params + 0x218, rd);
        put(params + 0x21c, rdSize);
        put(params + 0x228, cmd);
        r[params + 0x1e8] = 2;
        put(params + 0x2d0, 0ULL);
        put(params + 0x2d8, 0x9f000ULL);
        put(params + 0x2e0, 1u);
        put(params + 0x2e4, 0x100000ULL);
        put(params + 0x2ec, UINT64(ramSize - 0x100000));
        put(params + 0x2f4, 1u);
        UINT64 hz{};
        check(WHvGetCapability(WHvCapabilityCodeProcessorClockFrequency, &hz, sizeof hz, nullptr));
        auto args =
            "earlyprintk=serial,ttyS0,115200 console=ttyS0,115200 acpi=off noapic pci=off nosmp idle=poll tsc=reliable "
            "clocksource=tsc i8042.nopnp i8042.noaux i8042.nokbd random.trust_cpu=on rdinit=/init tsc_early_khz=" +
            to_string(hz / 1000);
        if (multi)
        {
            installAcpi(r);
            put(params + 0x70, 0xe0000ULL);
            args = "earlyprintk=serial,ttyS0,115200 console=ttyS0,115200 acpi=force noapic nox2apic "
                   "pci=conf1,nommconf,nocrs nr_cpus=8 idle=halt nohz=off tsc=reliable clocksource=tsc i8042.nokbd "
                   "i8042.noaux rdinit=/init tsc_early_khz=" +
                   to_string(hz / 1000);
        }
        memcpy(r + cmd, args.c_str(), args.size() + 1);
        put(0x1000, 0x2003ULL);
        put(0x2000, 0x3003ULL);
        for (unsigned i = 0; i < ramSize / (2 << 20); i++)
            put(0x3000 + i * 8, (UINT64(i) << 21) | 0x83);
        put(0x4010, 0x00af9b000000ffffULL);
        put(0x4018, 0x00cf93000000ffffULL);
        check(WHvCreateVirtualProcessor(h, 0, 0));
        vm.created = 1;
        for (unsigned i = 1; i < one; i++)
        {
            check(WHvCreateVirtualProcessor(h, i, 0));
            ++vm.created;
        }
        WHV_REGISTER_NAME names[] = {WHvX64RegisterCr0,  WHvX64RegisterCr3,    WHvX64RegisterCr4, WHvX64RegisterEfer,
                                     WHvX64RegisterCs,   WHvX64RegisterSs,     WHvX64RegisterDs,  WHvX64RegisterEs,
                                     WHvX64RegisterRip,  WHvX64RegisterRflags, WHvX64RegisterRsi, WHvX64RegisterTr,
                                     WHvX64RegisterGdtr, WHvX64RegisterRsp};
        WHV_REGISTER_VALUE v[14]{};
        v[0].Reg64 = 0x80000033;
        v[1].Reg64 = 0x1000;
        v[2].Reg64 = 0x20;
        v[3].Reg64 = 0xd00;
        for (int i = 4; i <= 7; i++)
        {
            v[i].Segment.Selector = i == 4 ? 16 : 24;
            v[i].Segment.Attributes = i == 4 ? 0xa09b : 0xc093;
            v[i].Segment.Limit = 0xffffffff;
        }
        v[8].Reg64 = base + 512;
        v[9].Reg64 = 2;
        v[10].Reg64 = params;
        v[11].Segment.Selector = 32;
        v[11].Segment.Attributes = 0x8b;
        v[11].Segment.Limit = 103;
        v[12].Table.Base = 0x4000;
        v[12].Table.Limit = 31;
        v[13].Reg64 = 0x90000;
        check(WHvSetVirtualProcessorRegisters(h, 0, names, 14, v));
        cout << "Linux " << (ramSize >> 20) << " MiB TSC " << hz << endl;
    }
    void run(bool show, bool preview)
    {
        Scanout screen;
        screen.preview = preview;
        unsigned ack = 0;
        auto h = vm.h;
        atomic<bool> tick = false;
        unsigned sent = 0;
        atomic<bool> due = false;
        BYTE vectorBase = 0x30;
        int remap = 0;
        bool serving = false;
        AsyncDisk disk;
        bool started = false;
        unsigned eois = 0;
        auto deadline = GetTickCount64() + (show ? 330000 : 25000);
        jthread timer([&](stop_token stop) {
            while (!stop.stop_requested())
            {
                Sleep(4);
                if (GetTickCount64() >= deadline)
                    WHvCancelRunVirtualProcessor(h, 0, 0);
                else if (tick)
                {
                    due = true;
                    WHvCancelRunVirtualProcessor(h, 0, 0);
                }
            }
        });
        BYTE lcr = 0, pic = 255, gate = 0;
        unsigned chars = 0;
        for (unsigned n = 0; n < 3000000; n++)
        {
            if (GetTickCount64() >= deadline)
            {
                cout << "IRQ base " << unsigned(vectorBase) << " sent " << sent << " EOIs " << eois << endl;
                verify(false);
            }
            if (tick && !serving && due.exchange(false))
            {
                WHV_REGISTER_NAME name = WHvRegisterDeliverabilityNotifications;
                WHV_REGISTER_VALUE reg{};
                reg.DeliverabilityNotifications.InterruptNotification = 1;
                check(WHvSetVirtualProcessorRegisters(h, 0, &name, 1, &reg));
            }
            WHV_RUN_VP_EXIT_CONTEXT x{};
            check(WHvRunVirtualProcessor(h, 0, &x, sizeof x));
            if (x.ExitReason == WHvRunVpExitReasonX64InterruptWindow)
            {
                if (tick && !serving)
                {
                    WHV_REGISTER_NAME name = WHvRegisterPendingInterruption;
                    WHV_REGISTER_VALUE reg{};
                    reg.PendingInterruption.InterruptionPending = 1;
                    reg.PendingInterruption.InterruptionVector = vectorBase;
                    check(WHvSetVirtualProcessorRegisters(h, 0, &name, 1, &reg));
                    ++sent;
                    serving = true;
                }
                continue;
            }
            if (x.ExitReason == WHvRunVpExitReasonCanceled)
                continue;
            if (x.ExitReason == WHvRunVpExitReasonX64Cpuid)
            {
                auto c = x.CpuidAccess;
                verify(c.Rcx <= 0x27f && c.Rbx <= 0xffffffff && c.Rax == leaf && (x.VpContext.Cs.Selector & 3) == 3 &&
                       x.VpContext.InstructionLength == 2);
                UINT32 result = 1;
                if (!started)
                {
                    verify(c.Rcx == 1 && c.Rbx == 1);
                    started = true;
                    cout << "Linux PID 1, timer routes " << sent << " EOIs " << eois << endl;
                    disk.disk.open(true);
                }
                else if (c.Rcx == 6)
                {
                    verify(disk.completions == 2 && !disk.pending.valid());
                    if (!screen.window)
                        screen.open(show);
                    result = screen.present(vm, UINT32(c.Rbx));
                }
                else if (c.Rcx == 7)
                {
                    ack = UINT32(c.Rbx);
                }
                else if (c.Rcx == 5)
                {
                    cout << "DX12 frames " << screen.frames << " changes " << screen.changes << " keys " << screen.keys
                         << " cursor " << ack << endl;
                    verify(show || (screen.frames == 60 && screen.changes == 59 && screen.keys == 1 && ack == 164));
                    cout << "Linux completion " << c.Rbx << " disk completions " << disk.completions << " timer routes "
                         << sent << " EOIs " << eois << endl;
                    verify(c.Rbx == 42 && disk.completions == 2 && sent > 0 && eois > 0);
                    return;
                }
                else
                    result = disk.command(UINT32(c.Rcx), UINT32(c.Rbx));
                WHV_REGISTER_NAME regs[] = {WHvX64RegisterRip, WHvX64RegisterRax};
                WHV_REGISTER_VALUE reply[2]{};
                reply[0].Reg64 = x.VpContext.Rip + 2;
                reply[1].Reg64 = result;
                check(WHvSetVirtualProcessorRegisters(h, 0, regs, 2, reply));
                continue;
            }
            if (x.ExitReason != WHvRunVpExitReasonX64IoPortAccess)
            {
                cout << "exit " << hex << x.ExitReason << " RIP " << x.VpContext.Rip << " GPA " << x.MemoryAccess.Gpa
                     << " tick " << tick << endl;
                verify(false);
            }
            auto p = x.IoPortAccess;
            auto a = p.AccessInfo;
            verify(!a.StringOp && !a.RepPrefix);
            unsigned port = p.PortNumber;
            BYTE val = BYTE(p.Rax);
            UINT32 result = 0xffffffff;
            if (a.IsWrite)
            {
                if (port == 0x3fb)
                    lcr = val;
                if (port == 0x3f8 && !(lcr & 128) && chars++ < 60000 && (val == 10 || (val >= 32 && val < 127)))
                    cout.put(char(val));
                if (port == 0x20 && val == 0x60 && serving)
                {
                    ++eois;
                    serving = false;
                }
                if (port == 0x20 && val == 0x11)
                    remap = 3;
                if (port == 0x21)
                {
                    if (remap)
                    {
                        if (remap == 3)
                        {
                            verify(val == 48);
                            vectorBase = val;
                        }
                        --remap;
                    }
                    else
                    {
                        pic = val;
                        tick = !(pic & 1);
                    }
                }
                if (port == 0x61)
                    gate = val;
            }
            else
                switch (port)
                {
                case 0x21:
                    result = pic;
                    break;
                case 0x61:
                    result = gate | 0x20;
                    break;
                case 0x3fa:
                    result = 0xc1;
                    break;
                case 0x3fb:
                    result = lcr;
                    break;
                case 0x3fd:
                    result = 0x60;
                    break;
                case 0x3fe:
                    result = 0xb0;
                    break;
                case 0x64:
                    result = 0;
                    break;
                }
            WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax};
            WHV_REGISTER_VALUE v[2]{};
            v[0].Reg64 = x.VpContext.Rip + x.VpContext.InstructionLength;
            v[1].Reg64 = p.Rax;
            if (a.AccessSize == 1)
                v[1].Reg8 = BYTE(result);
            else if (a.AccessSize == 2)
                v[1].Reg16 = WORD(result);
            else
                v[1].Reg64 = result;
            check(WHvSetVirtualProcessorRegisters(h, 0, names, a.IsWrite ? 1 : 2, v));
        }
        verify(false);
    }
};
int linuxBoot(bool show, bool preview)
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
        return 77;
    LinuxLimits limits;
    limits.apply();
    LinuxVM linuxvm;
    linuxvm.load();
    linuxvm.run(show, preview);
    return 0;
}
