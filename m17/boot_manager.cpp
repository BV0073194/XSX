// Included by the single-translation-unit WHP runner.
#include "boot_handoff.hpp"
#include "image_auth.hpp"
#include "virtual_disk.hpp"
#include "pe_loader.hpp"
#include "platform_bus.hpp"
namespace m17
{
struct Manager
{
    Trace trace;
    Policy policy;
    Volume volume;
    unsigned loads{};
    optional<Image> stage(span<const BYTE> bytes, unsigned epoch)
    {
        const auto receipt = policy.evaluate(bytes, epoch);
        if (!volume.mount(receipt, bytes, epoch))
            return {};
        ++loads;
        return load(volume, receipt);
    }
    void boot(bool capture)
    {
        trace.log("[INFO] M17 / WHP research boot");
        vector<BYTE> bad(begin(lab::payload), end(lab::payload));
        bad.back() ^= 1;
        require(!stage(bad, version) && !stage(bad, version) && !loads && policy.evaluations == 1 &&
                volume.read(0, 1, version).empty());
        require(!stage(lab::payload, version + 1) && !loads);
        auto good = policy.evaluate(lab::payload, version);
        require(good.accepted && volume.mount(good, lab::payload, version) &&
                volume.read(SIZE_MAX, 1, version).empty() && !volume.mount(good, bad, version) &&
                volume.read(0, 1, version).empty());
        trace.log("[PASS] Corrupt media and stale generation blocked before PE loading");
        auto image = stage(lab::payload, version);
        require(image && loads == 1 && policy.evaluations == 3);
        trace.log("[PASS] Lab root / Ed25519 leaf / signed read-only volume (%u bytes)", unsigned(sizeof lab::payload));
        trace.log("[PASS] PE32+ relocated to 0x10000 / xsxlab.dll!Report resolved");
        Platform p;
        p.setup(*image, volume);
        trace.log("[INFO] xAPIC 0x%llx / %u VPs / RAM disk / no NVMe or ACPI", p.h.apic, p.h.count);
        p.testWrite(image->entry);
        p.testWrite(disk);
        trace.log("[PASS] Guest writes to executable and volume faulted (#PF)");
        p.enter(0, image->entry, abi);
        for (unsigned i = 1; i < p.h.count; i++)
        {
            require(p.report(0) == 0xa000 + i);
            p.enter(i, image->entry, abi);
            require(p.report(i) == 0xc000 + i);
        }
        require(p.report(0) == 0xc000);
        auto log = reinterpret_cast<const Record *>(p.vm.ram + records);
        for (unsigned i = 0; i < p.h.count; i++)
        {
            auto &v = log[i];
            require(v.magic == magic && v.version == version && v.apic == p.h.cpu[i].apic &&
                    v.mounted == sizeof lab::payload - page && v.relocated >= base + 3 * page &&
                    v.relocated <= base + 4 * page - 4 && image->at<unsigned>(unsigned(v.relocated - base)) == magic);
            auto bar = p.vm.ram + screen + 3 * ((76 + 49 * (i / 4)) * width + 12 + 75 * (i % 4));
            require(bar[0] == 0x45 && bar[1] == 0xe7 && bar[2] == 0xba);
            trace.log("[CPU] VP %u / APIC %u / ABI %u / RO mount and framebuffer OK", i, v.apic, v.version);
        }
        if (!capture)
            return;
        FILE *f{};
        check(_wfopen_s(&f, L"build/m17/guest.ppm", L"wb") ? E_FAIL : S_OK);
        fprintf(f, "P6\n%u %u\n255\n", width, height);
        auto n = fwrite(p.vm.ram + screen, 3, width * height, f);
        require(fclose(f) == 0 && n == width * height);
        trace.log("[FRAME] 8/8 processors reported / guest framebuffer captured");
    }
    int run(const wchar_t *path, bool integration = false)
    {
        // WHP permits one live partition in this process. Tear down before recovery.
        boot(path && !integration);
        if (!path)
            return 0;
        auto result = inspectXboxRecovery(path, trace, XboxProvider{});
        if (integration)
            return result.state == RecoveryState::MissingTrustAnchor ? 0 : 1;
        return result.exitCode();
    }
};
} // namespace m17
