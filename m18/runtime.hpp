#pragma once
#include <io.h>
#include <fcntl.h>
#include "live.hpp"
#include "persistent_disk.hpp"
#include "recovery_service.hpp"
#include "../m19/platform.hpp"
#include "../m20/loader.hpp"
#include "../m21/platform.hpp"
#include "../m27/handoff.hpp"
namespace m18
{
// Session-local measurements from the authenticated research SSD.
// Each stage is consumed once, after all VPs reached its predecessor.
class Handoff
{
    const array<m17::Digest, 3> expected;
    unsigned next = 0, seen = 0;
    bool active = false;

  public:
    Handoff(span<const BYTE> kernelFile, span<const BYTE> os, span<const BYTE> services)
        : expected{digest(kernelFile), digest(os), digest(services)} {}
    bool begin(unsigned stage, span<const BYTE> bytes)
    {
        if (active || stage != next || stage >= expected.size() || digest(bytes) != expected[stage])
            return false;
        active = true;
        seen = 0;
        return true;
    }
    bool observed(unsigned stage, unsigned vp)
    {
        if (!active || stage != next || vp >= 8 || (seen & (1u << vp)))
            return false;
        seen |= 1u << vp;
        if (seen == 0xff)
        {
            active = false;
            ++next;
        }
        return true;
    }
    bool complete() const { return next == expected.size(); }
};

struct Runtime
{
    m21::Hardware hardware;
    unsigned gib;
    Platform p;
    Recovery recovery;
    Manager manager;
    SSD ssd;
    Live *live{};
    bool extended;
    m20::Mode mode;
    bool chain;
    explicit Runtime(bool test, bool trace, m20::Mode scenario = m20::Mode::Legacy, unsigned size = 0)
        : gib(size), ssd(test, scenario != m20::Mode::Legacy, size != 0), extended(trace), mode(scenario),
          chain(mode != m20::Mode::Legacy)
    {
    }
    U64 boot(m27::AuthorizedHandoff *handoff = nullptr)
    {
        vector<BYTE> file(sizeof lab::payload);
        ssd.f.transfer(SSD::system, file.data(), DWORD(file.size()));
        auto bindStage = [&](unsigned stage, span<const BYTE> bytes) {
            if (handoff && !handoff->begin(stage, bytes))
            {
                printf("REJECT Research stage %u changed or out of order before mapping\n", stage + 1);
                return false;
            }
            return true;
        };
        auto observed = [&](unsigned stage, unsigned vp, U64 rip) {
            if (!handoff)
                return;
            require(handoff->observed(stage, vp, rip));
            if (vp == 7)
                printf("BOUND %u 8 verified processors reached the measured stage\n", stage + 1);
        };
        if (!bindStage(0, file))
            return 0;
        auto image = manager.stage(file, version);
        require(image.has_value());
        puts("AUTH Ed25519 chain and PE verified from SSD");
        bool attach = !chain || mode == m20::Mode::Live;
        if (chain && attach && GetFileAttributesW(L"build/recovery.ntfs") == INVALID_FILE_ATTRIBUTES)
        {
            auto why = GetLastError();
            if (why != ERROR_FILE_NOT_FOUND)
                throw HRESULT_FROM_WIN32(why);
            attach = false;
        }
        if (attach)
        {
            recovery.media.open(L"build/recovery.ntfs");
            require(recovery.media.sectors > 2);
        }
        else
            puts("OFFLINE Recovery detached");
        p.setup(*image, manager.volume, extended ? 16u << 20 : 0x80000);
        if (extended)
        {
            m19::configure(p);
            p.testWrite(image->entry);
            p.testWrite(disk);
            puts("FAULT Expected write faults on RX text and read-only volume");
            printf("IMAGE %s %zu %x %x\n", m19::hexDigest(digest(file)).c_str(), p.vm.ram_size, base + page,
                   base + 2 * page);
        }
        p.region(shared, 4096, 3);
        p.region(buffer, 4096, 1);
        if (chain)
        {
            p.region(m20::regs, 8192, 3);
            p.region(m20::adminCq, 8192, 1);
            *reinterpret_cast<unsigned *>(p.vm.ram + m20::regs) = 15;
            p.region(m20::staging, 8192, 3);
            p.h.nvme = 2;
            printf("ROOT %s\n", m19::hexDigest(digest(lab::root)).c_str());
        }
        p.h.reserved = shared;
        memcpy(p.vm.ram + abi, &p.h, sizeof p.h);
        live = reinterpret_cast<Live *>(p.vm.ram + shared);
        live->sectors = recovery.media.sectors;
        if (gib)
        {
            hardware.memory(p, gib);
            live->services = 1;
        }
        for (unsigned i = 0; i < 8; i++)
        {
            p.enter(i, image->entry, abi);
            if (extended)
            {
                m19::stepEntry(p, i, image->entry);
                observed(0, i, image->entry);
            }
        }
        if (chain)
        {
            for (unsigned i = 1; i < 8; i++)
                require(p.report(i) == m20::park + i);
            puts("PARK 7");
        }
        if (extended)
        {
            require(p.report(0) == m19::pci);
            m19::device(p, ssd, m19::pci, 0);
            if (chain)
                m20::configureStorage(p, ssd);
        }
        unsigned head = 0;
        constexpr unsigned sequence[] = {ssdRead,      ssdRead,      ssdRead, ssdRead, commit,
                                         recoveryRead, recoveryRead, scan,    ready};
        for (auto expected : sequence)
        {
            if (!live->sectors && (expected == recoveryRead || expected == scan))
                continue;
            auto request = p.report(0);
            if (extended && expected == ssdRead)
            {
                require(request == m19::ring);
                m19::device(p, ssd, request, head++);
                continue;
            }
            require(request == expected);
            if (request == ssdRead || request == recoveryRead)
            {
                auto &drive = request == ssdRead ? ssd.f : recovery.media;
                drive.transfer(live->lba, p.vm.ram + buffer, 512);
            }
            if (request == commit)
            {
                require(live->lba == SSD::settings);
                if (chain)
                {
                    for (unsigned i = 0; i < m20::sectors; i++)
                    {
                        require(p.report(0) == m19::ring);
                        m19::device(p, ssd, m19::ring, head++);
                        if (!gib && i == 1 && mode == m20::Mode::Corrupt)
                            p.vm.ram[buffer] ^= 1;
                        if (!gib && i == 0 && mode == m20::Mode::WrongKey)
                            memcpy(p.vm.ram + buffer, lab::root, 32);
                    }
                    require(p.report(0) == m20::authorize);
                    require(*reinterpret_cast<unsigned *>(p.vm.ram + m19::irq + 12) == head);
                    printf("STORAGE %u interrupt completions\n", head);
                    // All VPs are stopped until the loader copies and verifies this buffer.
                    if (!bindStage(1, {p.vm.ram + m20::staging, sizeof(m20::Package)}))
                        return 0;
                    if (!m20::authorizePage(p, *live))
                    {
                        require(!live->approval && !reinterpret_cast<U64 *>(p.vm.ram + 0x4000)[m20::entry / page]);
                        puts("REJECT Stage two blocked before mapping or VP entry");
                        require(mode == m20::Mode::Corrupt || mode == m20::Mode::WrongKey);
                        return 0;
                    }
                    require(gib || mode == m20::Mode::Live || mode == m20::Mode::Offline);
                }
                if (!gib)
                    ssd.save(live->boots);
            }
            if (request == scan)
                recovery.start();
        }
        if (chain)
        {
            for (unsigned i = 0; i < 8; i++)
            {
                m20::observe(p, i);
                observed(1, i, m20::entry);
            }
            puts("HANDOFF All eight VPs reached stage two");
        }
        if (gib)
        {
            for (unsigned i = 1; i < 8; i++)
                require(p.report(i) == m21::park + i);
            for (unsigned i = 0; i < 10; i++)
            {
                require(p.report(0) == m19::ring);
                m19::device(p, ssd, m19::ring, head++, true);
                if (i == 1 && mode == m20::Mode::WrongKey)
                    memcpy(p.vm.ram + buffer, m20::second::anchor, 32);
                if (i == 2 && mode == m20::Mode::Corrupt)
                    p.vm.ram[buffer] ^= 1;
            }
            require(p.report(0) == m21::verify);
            require(*reinterpret_cast<unsigned *>(p.vm.ram + m19::irq + 12) == head);
            if (!bindStage(2, {p.vm.ram + m20::staging, sizeof(m20::Package)}))
                return 0;
            if (!m21::activate(p, *live))
            {
                require(!reinterpret_cast<U64 *>(p.vm.ram + 0x4000)[m21::entry / page]);
                puts("REJECT Stage three blocked before mapping or VP entry");
                require(mode == m20::Mode::WrongKey || mode == m20::Mode::Corrupt);
                return 0;
            }
            require(mode == m20::Mode::Live || mode == m20::Mode::Offline);
            for (unsigned i = 0; i < 8; i++)
            {
                m21::observe(p, i);
                observed(2, i, m21::entry);
            }
            hardware.discover(p, ssd, head);
            ssd.save(live->boots);
        }
        if (extended)
            printf("BUS %u %llx %llx %llx\n", head, p.h.acpi, p.h.madt, p.h.apic);
        printf("BOOT %llu %llu\n", live->boots, live->sectors * 512);
        if (live->sectors)
            puts("MEDIA Guest checked GPT, signed volume, NTFS boot sector and MFT in one WHP partition");
        fflush(stdout);
        return live->boots;
    }
    void run(bool test)
    {
        atomic<unsigned> command{}, finished{};
        atomic<bool> error{};
        array<jthread, 8> workers;
        auto finish = [&] {
            command.store(UINT_MAX);
            command.notify_all();
            for (auto &t : workers)
                if (t.joinable())
                    t.join();
        };
        try
        {
            for (unsigned i = 0; i < 8; i++)
                workers[i] = jthread([&, i] {
                    unsigned last = 0;
                    for (;;)
                    {
                        command.wait(last);
                        last = command.load();
                        if (last == UINT_MAX)
                            return;
                        try
                        {
                            if (gib)
                            {
                                WHV_RUN_VP_EXIT_CONTEXT x{};
                                do
                                {
                                    check(WHvRunVirtualProcessor(p.vm.h, i, &x, sizeof x));
                                } while (hardware.fault(p, x));
                                require(p.acceptReport(i, x) == 0xc000 + i);
                            }
                            else
                                require(p.report(i, true) == 0xc000 + i);
                        }
                        catch (...)
                        {
                            error = true;
                        }
                        finished.fetch_add(1);
                    }
                });
            U64 ticks[8]{};
            auto start = GetTickCount64();
            bool audited = false;
            for (unsigned round = 1; round < UINT_MAX; round++)
            {
                // The worker publishes done after its final inventory updates.
                // If it finishes mid-round, report completion on the next round.
                const bool recoveryDone = recovery.done.load();
                live->discovered = recovery.found.load();
                live->verified = recovery.verified.load();
                if (gib)
                    hardware.clock();
                finished = 0;
                command.store(round);
                command.notify_all();
                auto deadline = GetTickCount64() + 5000;
                while (finished.load() != 8)
                {
                    if (error || GetTickCount64() >= deadline)
                    {
                        error = true;
                        for (unsigned vp = 0; vp < 8; vp++)
                            WHvCancelRunVirtualProcessor(p.vm.h, vp, 0);
                    }
                    Sleep(1);
                }
                require(!error && live->generation == round && !live->arrived);
                if (chain)
                    require(live->online == 8);
                auto logs = reinterpret_cast<Record *>(p.vm.ram + records);
                for (unsigned i = 0; i < 8; i++)
                {
                    require(live->completed[i] == round && live->messages[i] == round && live->ticks[i] > ticks[i] &&
                            logs[i].magic == magic && logs[i].apic == p.h.cpu[i].apic && logs[i].version == version);
                    if (chain)
                        require(logs[i].relocated == (gib ? m21::entry : m20::entry));
                    ticks[i] = live->ticks[i];
                }
                if (extended)
                {
                    m19::sample(p, round, (round - 1) % 8, gib != 0);
                    if (gib)
                        hardware.report(round);
                    if (!audited && recoveryDone)
                    {
                        if (gib)
                        {
                            for (auto &item : recovery.inventory)
                                printf("ITEM %s %llu %u %u %s\n", item.name.c_str(), item.bytes, item.pages,
                                       item.status, m19::hexDigest(item.hash).c_str());
                            if (test)
                                require(recovery.inventory.size() == 46);
                        }
                        auto valid = m19::audit(recovery);
                        if (test)
                            require(valid);
                        audited = true;
                    }
                }
                if (round == 1)
                    puts("SMP 8 WHP workers / 8 guest rendezvous participants / mailbox ring OK");
                if (test)
                {
                    require(GetTickCount64() - start < 120000);
                    if (round >= 8 && (!live->sectors || (recoveryDone && (!extended || audited))))
                        break;
                }
                else
                {
                    auto input = GetStdHandle(STD_INPUT_HANDLE);
                    DWORD available{};
                    if (GetFileType(input) == FILE_TYPE_PIPE &&
                        (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) || available))
                        break;
                    printf("FRAME %u %u %u %u %u %u\n", round, live->discovered, live->verified,
                           recovery.unsupported.load(), recovery.failed.load(), unsigned(recoveryDone));
                    auto pixels = extended ? m19::w * m19::h : width * height;
                    require(fwrite(p.vm.ram + (extended ? m19::framebuffer : screen), 3, pixels, stdout) == pixels);
                    require(fflush(stdout) == 0);
                }
                Sleep(test ? 50 : 90);
            }
        }
        catch (...)
        {
            finish();
            throw;
        }
        finish();
        printf("END %u rounds / %u XVD / %u trees matched / %u unsupported / %u failed\n", live->generation,
               recovery.found.load(), recovery.verified.load(), recovery.unsupported.load(), recovery.failed.load());
        if (test && live->sectors)
            require(recovery.found == 46 && recovery.verified + recovery.unsupported == 46 && !recovery.failed);
    }
};
inline int start(bool test, bool extended = false, bool chain = false, unsigned gib = 0)
{
    if (!test)
        require(_setmode(_fileno(stdout), _O_BINARY) != -1 &&
                GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_PIPE);
    if (test && chain)
    {
        for (auto scenario : {m20::Mode::Corrupt, m20::Mode::WrongKey, m20::Mode::Offline})
        {
            printf("CASE %s\n", scenario == m20::Mode::Corrupt    ? "tampered payload"
                                : scenario == m20::Mode::WrongKey ? "substituted root"
                                                                  : "detached recovery");
            Runtime trial(true, true, scenario, gib && scenario == m20::Mode::Offline ? 16 : gib);
            if (scenario == m20::Mode::Offline)
            {
                require(trial.boot() != 0);
                trial.run(true);
            }
            else
                require(!trial.boot());
        }
    }
    U64 previous{};
    for (int i = 0; i < (test ? 2 : 1); i++)
    {
        Runtime vm(test, extended, chain ? m20::Mode::Live : m20::Mode::Legacy, gib);
        auto boots = vm.boot();
        require(!previous || boots == previous + 1);
        previous = boots;
        vm.run(test);
    }
    return 0;
}
} // namespace m18
