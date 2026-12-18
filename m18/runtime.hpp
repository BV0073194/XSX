#pragma once
#include <io.h>
#include <fcntl.h>
#include "live.hpp"
#include "persistent_disk.hpp"
#include "recovery_service.hpp"
#include "../m19/platform.hpp"
namespace m18
{
struct Runtime
{
    Platform p;
    Recovery recovery;
    Manager manager;
    SSD ssd;
    Live *live{};
    bool extended;
    explicit Runtime(bool test, bool trace) : ssd(test), extended(trace)
    {
    }
    U64 boot()
    {
        vector<BYTE> file(sizeof lab::payload);
        ssd.f.transfer(SSD::system, file.data(), DWORD(file.size()));
        auto image = manager.stage(file, version);
        require(image.has_value());
        puts("AUTH Ed25519 chain and PE verified from SSD");
        recovery.media.open(L"build/recovery.ntfs");
        require(recovery.media.sectors > 2);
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
        p.h.reserved = shared;
        memcpy(p.vm.ram + abi, &p.h, sizeof p.h);
        live = reinterpret_cast<Live *>(p.vm.ram + shared);
        live->sectors = recovery.media.sectors;
        for (unsigned i = 0; i < 8; i++)
        {
            p.enter(i, image->entry, abi);
            if (extended)
                m19::stepEntry(p, i, image->entry);
        }
        if (extended)
        {
            require(p.report(0) == m19::pci);
            m19::device(p, ssd, m19::pci, 0);
        }
        unsigned head = 0;
        constexpr unsigned sequence[] = {ssdRead,      ssdRead,      ssdRead, ssdRead, commit,
                                         recoveryRead, recoveryRead, scan,    ready};
        for (auto expected : sequence)
        {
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
                ssd.save(live->boots);
            }
            if (request == scan)
                recovery.start();
        }
        if (extended)
            printf("BUS %u %llx %llx %llx\n", head, p.h.acpi, p.h.madt, p.h.apic);
        printf("BOOT %llu %llu\n", live->boots, live->sectors * 512);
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
                live->discovered = recovery.found.load();
                live->verified = recovery.verified.load();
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
                auto logs = reinterpret_cast<Record *>(p.vm.ram + records);
                for (unsigned i = 0; i < 8; i++)
                {
                    require(live->completed[i] == round && live->messages[i] == round && live->ticks[i] > ticks[i] &&
                            logs[i].magic == magic && logs[i].apic == p.h.cpu[i].apic && logs[i].version == version);
                    ticks[i] = live->ticks[i];
                }
                if (extended)
                {
                    m19::sample(p, round, (round - 1) % 8);
                    if (!audited && recovery.done.load())
                    {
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
                    if (round >= 8 && recovery.done && (!extended || audited))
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
                           recovery.unsupported.load(), recovery.failed.load(), unsigned(recovery.done.load()));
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
        if (test)
            require(recovery.found == 46 && recovery.verified + recovery.unsupported == 46 && !recovery.failed);
    }
};
inline int start(bool test, bool extended = false)
{
    if (!test)
        require(_setmode(_fileno(stdout), _O_BINARY) != -1 &&
                GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_PIPE);
    U64 previous{};
    for (int i = 0; i < (test ? 2 : 1); i++)
    {
        Runtime vm(test, extended);
        auto boots = vm.boot();
        require(!previous || boots == previous + 1);
        previous = boots;
        vm.run(test);
    }
    return 0;
}
} // namespace m18
