#pragma once
#include <mutex>
#include <bit>
#include <conio.h>
#include <deque>
#include "virtio.hpp"
#include "net.hpp"
#include "accelerated.hpp"
#include "cmos.hpp"
#include "host_cpu_topology.hpp"
struct LinuxSmp : LinuxVM
{
    mutex lock;
    atomic<bool> stop = false, failed = false, success = false;
    BYTE lcr = 0, ier = 0, mcr = 0, scratch = 0, divisor = 1;
    unsigned chars = 0;
    Cmos cmos;
    string marker;
    // Only the test profile sends commands. The interactive profile reads stdin.
    bool second = false, issued = false;
    unsigned escape = 0;
    bool tx = false, interactive = false, ready = false, proof = false, dashboardProof = false;
    deque<BYTE> rx;
    string line;
    void send(BYTE ch)
    {
        if (rx.size() < 512)
        {
            rx.push_back(ch);
            if (ier & 1)
                irq(0x34);
        }
    }
    // A serial guest cannot issue control sequences to the Windows terminal.
    void output(BYTE val)
    {
        if (val == 27)
        {
            escape = 1;
            return;
        }
        if (escape)
        {
            if (escape == 1 && val == 91)
                escape = 2;
            else if (val >= 64 || ++escape > 32)
                escape = 0;
            return;
        }
        if (val == 10 || val == 8 || val == 9 || (val >= 32 && val < 127))
            cout.put(char(val));
        if (val == 10)
        {
            if (line == "ACPI_PM_READY")
                pmReady = pmTimer.reads >= 2 && pmTimer.advanced;
            if ((line == "SHELL_READY" || (dashboard && line == "DASHBOARD_READY")) && !ready)
            {
                ready = true;
            }
            if (!interactive && line == "TEST_PASS" && !proof)
            {
                proof = true;
                for (char c : string("exit\r"))
                    send(c);
            }
            if (dashboardTest && line == "Dashboard navigation, framebuffer and return path passed")
                dashboardProof = true;
            line.clear();
        }
        else if (val >= 32 && val < 127 && line.size() < 1024)
            line += char(val);
        if (interactive && ready && line == "xsx# ")
            issued = true;
        if (!interactive && ready && line == "xsx# " && !issued && val == 32)
        {
            issued = true;
            string cmd = second ? "grep -x " + marker + " marker && echo TEST_$(echo PASS)\r"
                                : "echo " + marker + " >marker && echo TEST_$(echo PASS)\r";
            for (auto c : cmd)
                send(c);
        }
        if (ready)
            cout.flush();
    }
    AcpiPmTimer pmTimer;
    bool pmReady = false;
    BYTE mask = 255;
    VirtioBlock disk;
    VirtioNet net;
    GpuBridge gpu;
    bool graphics = false, dashboard = false, dashboardTest = false;
    UINT32 cfg = 0;
    atomic<UINT32> pending = 0;
    unsigned count = 0;
    void irq(unsigned vector)
    {
        pending.fetch_or(1u << (vector - 48));
        WHvCancelRunVirtualProcessor(vm.h, 0, 0);
    }
    void step(unsigned id)
    {
        // A CPU halted by Linux must be woken before requesting its interrupt window.
        if (id == 0 && pending)
        {
            WHV_REGISTER_NAME activity = WHvRegisterInternalActivityState;
            WHV_REGISTER_VALUE state{};
            check(WHvGetVirtualProcessorRegisters(vm.h, 0, &activity, 1, &state));
            if (state.InternalActivity.HaltSuspend)
            {
                state.InternalActivity.HaltSuspend = 0;
                check(WHvSetVirtualProcessorRegisters(vm.h, 0, &activity, 1, &state));
            }
            WHV_REGISTER_NAME name = WHvRegisterDeliverabilityNotifications;
            WHV_REGISTER_VALUE value{};
            value.DeliverabilityNotifications.InterruptNotification = 1;
            check(WHvSetVirtualProcessorRegisters(vm.h, 0, &name, 1, &value));
        }
        WHV_RUN_VP_EXIT_CONTEXT x{};
        check(WHvRunVirtualProcessor(vm.h, id, &x, sizeof x));
        if (x.ExitReason == WHvRunVpExitReasonCanceled)
            return;
        if (x.ExitReason == WHvRunVpExitReasonX64Cpuid && x.CpuidAccess.Rcx >= 0x7100 && x.CpuidAccess.Rcx <= 0x7104)
        {
            gpu.submit(vm, id, x);
            return;
        }
        lock_guard guard(lock);
        if (x.ExitReason == WHvRunVpExitReasonX64InterruptWindow)
        {
            if (pending)
            {
                unsigned irqLine = countr_zero(pending.load());
                pending.fetch_and(~(1u << irqLine));
                WHV_REGISTER_NAME name = WHvRegisterPendingEvent;
                WHV_REGISTER_VALUE value{};
                value.ExtIntEvent.EventPending = 1;
                value.ExtIntEvent.EventType = WHvX64PendingEventExtInt;
                value.ExtIntEvent.Vector = 48 + irqLine;
                check(WHvSetVirtualProcessorRegisters(vm.h, id, &name, 1, &value));
                ++count;
            }
            return;
        }
        if (x.ExitReason == WHvRunVpExitReasonX64Cpuid)
        {
            verify((x.VpContext.Cs.Selector & 3) == 3);
            auto c = x.CpuidAccess;
            cout << "IRQ " << count << " mask " << unsigned(mask) << " ier " << unsigned(ier) << " finish VP " << id
                 << " argc " << c.Rbx << endl;
            verify(c.Rax == leaf && c.Rcx == 6 && c.Rbx == 1);
            success = true;
            stop = true;
            return;
        }
        if (x.ExitReason != WHvRunVpExitReasonX64IoPortAccess)
        {
            cout << "VP " << id << " exit " << hex << x.ExitReason << " rip " << x.VpContext.Rip << " gpa "
                 << x.MemoryAccess.Gpa << dec << endl;
            verify(false);
        }
        auto p = x.IoPortAccess;
        auto a = p.AccessInfo;
        verify(!a.StringOp && !a.RepPrefix);
        unsigned port = p.PortNumber;
        BYTE val = BYTE(p.Rax);
        UINT32 result = 0xffffffff;
        unsigned value = UINT32(p.Rax) & (a.AccessSize == 1 ? 255u : a.AccessSize == 2 ? 65535u : 0xffffffffu);
        if (port == AcpiPmTimer::port)
        {
            if (!a.IsWrite && a.AccessSize == 4)
                result = pmTimer.read(vm.referenceTime());
        }
        else if (port == 0x600 || port == 0x602)
        {
            pmTimer.sample(vm.referenceTime());
            if (!a.IsWrite)
                result = port == 0x600 ? unsigned(pmTimer.status) : pmTimer.enabled;
            else if (port == 0x600)
                pmTimer.clear(value);
            else
                pmTimer.enabled = WORD(value);
            if (pmTimer.requestInterrupt())
                irq(0x39); // SCI, IRQ 9 in the FADT
        }
        else if (port >= 0xcfc && port <= 0xcff && (cfg & 0xffffff00) == 0x80001000)
        {
            result = net.pci((cfg & 0xfc) + port - 0xcfc, a.IsWrite, value);
        }
        else if (port >= VirtioNet::bar && port < VirtioNet::bar + 64)
        {
            result = net.access(disk, port - VirtioNet::bar, a.IsWrite, value);
            if (net.isr && port == VirtioNet::bar + 16)
                irq(0x36);
        }
        else if (port >= 0xcfc && port <= 0xcff && (cfg & 0xffffff00) == 0x80000800)
        {
            result = disk.pci((cfg & 0xfc) + port - 0xcfc, a.IsWrite, value);
        }
        else if (port >= VirtioBlock::bar && port < VirtioBlock::bar + 64)
        {
            result = disk.access(port - VirtioBlock::bar, a.IsWrite, value);
            if (disk.isr && port == VirtioBlock::bar + 16)
                irq(0x35);
        }
        else if (a.IsWrite)
        {
            switch (port)
            {
            case 0x3f8:
                if (lcr & 128)
                    divisor = val;
                else if (++chars < 2000000)
                    output(val);
                else
                    verify(false);
                if ((ier & 2) && !tx)
                {
                    tx = true;
                    irq(0x34);
                }
                break;
            case 0x70:
                cmos.index = val & 127;
                break;
            case 0x71:
                cmos.regs[cmos.index] = val;
                break;
            case 0xcf8:
                cfg = UINT32(p.Rax);
                break;
            case 0x21:
                mask = val;
                break;
            case 0x3f9:
                if (!(lcr & 128))
                {
                    if ((val & 2) && !(ier & 2))
                    {
                        tx = true;
                        irq(0x34);
                    }
                    ier = val;
                }
                break;
            case 0x3fb:
                lcr = val;
                break;
            case 0x3fc:
                mcr = val;
                break;
            case 0x3ff:
                scratch = val;
                break;
            }
        }
        else
            switch (port)
            {
            case 0x70:
                result = cmos.index;
                break;
            case 0x71:
                result = cmos.read();
                break;
            case 0x604:
                result = 1;
                break;
            case 0xcf8:
                result = cfg;
                break;
            case 0xcfc:
            case 0xcfd:
            case 0xcfe:
            case 0xcff:
                if ((cfg & 0xffffff00) == 0x80000000)
                {
                    auto offset = (cfg & 0xfc) + port - 0xcfc;
                    result = (offset < 4                   ? 0x12378086u
                              : offset >= 8 && offset < 12 ? 0x06000000u
                                                           : 0) >>
                             (8 * (offset % 4));
                }
                break;
            case 0x61:
                result = 0x20;
                break;
            case 0x64:
                result = 0;
                break;
            case 0x3f8:
                result = lcr & 128 ? divisor : 0;
                if (!(lcr & 128) && !rx.empty())
                {
                    result = rx.front();
                    rx.pop_front();
                }
                break;
            case 0x3f9:
                result = lcr & 128 ? 0 : ier;
                break;
            case 0x21:
                result = mask;
                break;
            case 0x3fa:
                if (!rx.empty() && (ier & 1))
                    result = 0xc4;
                else
                {
                    result = tx && (ier & 2) ? 0xc2 : 0xc1;
                    tx = false;
                }
                break;
            case 0x3fb:
                result = lcr;
                break;
            case 0x3fc:
                result = mcr;
                break;
            case 0x3fd:
                result = rx.empty() ? 0x60 : 0x61;
                break;
            case 0x3fe:
                result = mcr & 16 ? ((mcr & 12) << 4) | ((mcr & 1) << 5) | ((mcr & 2) << 3) : 0xb0;
                break;
            case 0x3ff:
                result = scratch;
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
        check(WHvSetVirtualProcessorRegisters(vm.h, id, names, a.IsWrite ? 1 : 2, v));
    }
    void runSmp()
    {
        load(true);
        if (dashboardTest)
        {
            AcpiPmTimer::test();
            // All VPs are stopped. Check the clock before handing it to Linux.
            check(WHvSuspendPartitionTime(vm.h));
            const auto paused = AcpiPmTimer::ticks(vm.referenceTime());
            Sleep(15);
            const auto frozen = AcpiPmTimer::ticks(vm.referenceTime());
            check(WHvResumePartitionTime(vm.h));
            Sleep(5);
            verify(frozen == paused && AcpiPmTimer::ticks(vm.referenceTime()) > paused);
            cout << "PASS ACPI PM timer wrap, status, suspend and resume" << endl;
        }
        disk.open(vm.ram, interactive);
        if (disk.fresh)
        {
            verify(!second);
            auto cmd = reinterpret_cast<char *>(vm.ram + 0x20000);
            verify(strlen(cmd) < 1000);
            strcat_s(cmd, 1024, " -- xsx_new");
        }
        if (graphics)
        {
            auto cmd = reinterpret_cast<char *>(vm.ram + 0x20000);
            verify(strlen(cmd) < 1000);
            strcat_s(cmd, 1024, disk.fresh ? " xsx_graphics" : " -- xsx_graphics");
        }
        if (dashboard)
        {
            auto cmd = reinterpret_cast<char *>(vm.ram + 0x20000);
            verify(strlen(cmd) < 1000);
            strcat_s(cmd, 1024, disk.fresh ? " xsx_dashboard" : " -- xsx_dashboard");
            if (dashboardTest)
                strcat_s(cmd, 1024, " xsx_dashboard_test");
        }
        HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
        DWORD inputMode{};
        bool console = GetConsoleMode(input, &inputMode) != FALSE, eof = false;
        atomic<int> active = 0;
        vector<jthread> threads;
        threads.reserve(8);
        auto hostCpuSets = selectHostCpuSets(8);
        cout << "Host CPU placement";
        for (unsigned id = 0; id < hostCpuSets.size(); id++)
            cout << " VP" << id << "=G" << hostCpuSets[id].group << ":L" << unsigned(hostCpuSets[id].logicalProcessor)
                 << "/C" << unsigned(hostCpuSets[id].efficiencyClass);
        cout << " (one thread per physical core before SMT)" << endl;
        try
        {
            for (unsigned id = 0; id < 8; id++)
                threads.emplace_back([&, id] {
                    ++active;
                    try
                    {
                        assignHostCpuSet(hostCpuSets[id].id);
                        while (!stop)
                        {
                            if (gpu.console && gpu.console->freeze)
                            {
                                ++gpu.console->parked;
                                while (gpu.console->freeze && !stop)
                                    Sleep(2);
                                --gpu.console->parked;
                            }
                            else
                                step(id);
                        }
                    }
                    catch (HRESULT hr)
                    {
                        cerr << "VP error " << hex << hr << endl;
                        failed = stop = true;
                    }
                    catch (...)
                    {
                        failed = stop = true;
                    }
                    --active;
                });
        }
        catch (...)
        {
            failed = stop = true;
        }
        auto end = GetTickCount64() + (interactive ? 1800000 : 20000);
        while (!stop && GetTickCount64() < end)
        {
            const auto pausedAt = gpu.console && gpu.console->paused ? GetTickCount64() : 0;
            Sleep(5);
            try
            {
                lock_guard guard(lock);
                if (pmTimer.enabled & 1)
                {
                    pmTimer.sample(vm.referenceTime());
                    if (pmTimer.requestInterrupt())
                        irq(0x39);
                }
            }
            catch (HRESULT hr)
            {
                cerr << "ACPI timer error " << hex << hr << endl;
                failed = stop = true;
                break;
            }
            if (pending)
                WHvCancelRunVirtualProcessor(vm.h, 0, 0);
            if (gpu.console)
            {
                try
                {
                    gpu.console->poll(vm.h);
                    if (pausedAt)
                        end += GetTickCount64() - pausedAt;
                }
                catch (HRESULT hr)
                {
                    cerr << "Dashboard console error " << hex << hr << endl;
                    failed = stop = true;
                }
                continue;
            }
            if (interactive)
            {
                lock_guard guard(lock);
                if (!issued || rx.size() > 400)
                    continue;
                if (console && _kbhit())
                {
                    int key = _getch();
                    if (key == 0 || key == 224)
                    {
                        _getch();
                        continue;
                    }
                    send(BYTE(key));
                }
                else if (!console && !eof)
                {
                    DWORD available = 0, got = 0;
                    bool pipe = GetFileType(input) == FILE_TYPE_PIPE;
                    if (pipe && PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) && !available)
                        continue;
                    BYTE ch = 0;
                    if (ReadFile(input, &ch, 1, &got, nullptr) && got)
                    {
                        if (ch != 13)
                            send(ch == 10 ? 13 : ch);
                    }
                    else
                    {
                        eof = true;
                        for (char c : string("\rexit\r"))
                            send(c);
                    }
                }
            }
        }
        stop = true;
        while (active)
        {
            for (unsigned i = 0; i < 8; i++)
                WHvCancelRunVirtualProcessor(vm.h, i, 0);
            Sleep(2);
        }
        threads.clear();
        cout << "ACPI PM timer reads " << pmTimer.reads << " advanced " << pmTimer.advanced << endl;
        if (dashboardTest)
            verify(pmReady);
        cout << "VirtIO net ARP " << net.arp << " ICMP " << net.echo << " UDP " << net.udp << endl;
        verify(net.arp && net.echo && net.udp);
        if (graphics)
            verify(gpu.completed >= 3);
        verify(FlushFileBuffers(disk.file));
        cout << "Disk reads " << disk.reads << " writes " << disk.writes << " flushes " << disk.flushes << endl;
        const bool passed =
            success && !failed && ready && disk.reads > 0 &&
            (interactive || dashboardProof || (proof && disk.writes > 0));
        if (!passed)
            cout << "Linux completion state success " << success << " failed " << failed << " ready " << ready
                 << " proof " << proof << " reads " << disk.reads << endl;
        verify(passed);
    }
};
inline int smpBoot(bool interactive, bool graphics = false, bool preview = false, bool dashboard = false,
                   bool dashboardTest = false, DashboardConsole *console = nullptr)
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
        return 77;
    LinuxLimits limits;
    limits.apply();
    UINT64 nonce{};
    verify(!BCryptGenRandom(nullptr, (BYTE *)&nonce, 8, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    for (int pass = 0; pass < ((interactive || graphics) ? 1 : 2); pass++)
    {
        LinuxSmp guest;
        guest.graphics = graphics;
        guest.dashboard = dashboard;
        guest.dashboardTest = dashboardTest;
        guest.gpu.dashboard = dashboard;
        guest.gpu.dashboardTest = dashboardTest;
        guest.gpu.console = console;
        guest.gpu.visible = interactive || preview;
        guest.gpu.preview = preview;
        guest.marker = "xsx-" + to_string(nonce);
        guest.interactive = interactive;
        guest.second = pass == 1;
        guest.runSmp();
    }
    return 0;
}
