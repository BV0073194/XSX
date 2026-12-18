#pragma once
#include <filesystem>
#include <optional>
#include "xvd_signature.hpp"

extern "C" UINT64 xsx_ram_offset(UINT64, unsigned);
extern "C" unsigned xsx_scan(const BYTE *, size_t);
namespace xbox
{
// Target parameters only. The WHP backend executes host x64 instructions.
struct Profile
{
    static constexpr unsigned processors = 8;
    static constexpr UINT64 sharedBytes = 16ULL << 30;
    static constexpr UINT64 fastBudget = 10ULL << 30;
    static constexpr UINT64 standardBudget = sharedBytes - fastBudget;
    static constexpr optional<UINT16> rdnaDeviceId{};
    static constexpr array<UINT32, 0> consoleMsrs{};
    static constexpr bool nvme = false, encryptedPackages = false, velocity = false;
    static constexpr unsigned blockPort = VirtioBlock::bar, netPort = VirtioNet::bar;
};

// Read only the volume recognition area. Never execute image bytes.
inline UINT32 inspect(const wchar_t *path)
{
    namespace fs = std::filesystem;
    error_code ec;
    if (!fs::is_regular_file(path, ec))
        throw E_INVALIDARG;
    ComPtr<IDStorageFactory> factory;
    check(DStorageGetFactory(IID_PPV_ARGS(&factory)));
    ComPtr<IDStorageFile> file;
    check(factory->OpenFile(path, IID_PPV_ARGS(&file)));
    BY_HANDLE_FILE_INFORMATION info{};
    check(file->GetFileInformation(&info));
    UINT64 length = (UINT64(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    constexpr UINT32 sector = 2048, start = 16 * sector;
    if (length < start + sector || length % sector)
        throw E_INVALIDARG;
    UINT32 size = UINT32((std::min)(length - start, UINT64(32 * sector)));
    vector<BYTE> data(size);
    DSTORAGE_QUEUE_DESC desc{};
    desc.SourceType = DSTORAGE_REQUEST_SOURCE_FILE;
    desc.Capacity = DSTORAGE_MIN_QUEUE_CAPACITY;
    ComPtr<IDStorageQueue> queue;
    check(factory->CreateQueue(&desc, IID_PPV_ARGS(&queue)));
    ComPtr<IDStorageStatusArray> status;
    check(factory->CreateStatusArray(1, "media", IID_PPV_ARGS(&status)));
    DSTORAGE_REQUEST request{};
    request.Options.SourceType = desc.SourceType;
    request.Options.DestinationType = DSTORAGE_REQUEST_DESTINATION_MEMORY;
    request.Source.File = {file.Get(), start, size};
    request.Destination.Memory = {data.data(), size};
    request.UncompressedSize = size;
    queue->EnqueueRequest(&request);
    queue->EnqueueStatus(status.Get(), 0);
    queue->Submit();
    while (!status->IsComplete(0))
        Sleep(1);
    check(status->GetHResult(0));
    const auto flags = xsx_scan(data.data(), data.size());
    bool iso = flags & 1, udf = flags & 2, boot = flags & 4;
    if (!iso && !udf)
        throw E_INVALIDARG;
    cout << "DirectStorage descriptor scan ISO9660=" << iso << " UDF=" << udf << " El Torito marker=" << boot
         << " (bootability unknown)\n";
    UINT32 sample{};
    memcpy(&sample, data.data(), sizeof sample);
    return sample;
}

// Local lab correlation token. Never supplied to a service or guest.
inline void instanceId()
{
    wchar_t path[32768]{};
    auto n = GetModuleFileNameW(nullptr, path, 32768);
    require(n && n < 32768);
    auto file = wstring(path) + L".lab-id";
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    array<BYTE, 16> bytes{};
    DWORD count{};
    if (h != INVALID_HANDLE_VALUE)
    {
        bool ok = BCryptGenRandom(nullptr, bytes.data(), 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 &&
                  WriteFile(h, bytes.data(), 16, &count, nullptr) && count == 16;
        CloseHandle(h);
        require(ok);
    }
    else
    {
        require(GetLastError() == ERROR_FILE_EXISTS);
        h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        require(h != INVALID_HANDLE_VALUE);
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(h, &size) && size.QuadPart == 16 && ReadFile(h, bytes.data(), 16, &count, nullptr) &&
                  count == 16;
        CloseHandle(h);
        require(ok);
    }
    cout << "Local lab ID ";
    constexpr char digits[] = "0123456789abcdef";
    for (auto b : bytes)
        cout << digits[b >> 4] << digits[b & 15];
    cout << endl;
}

extern "C" UINT64 xsx_update_index(const BYTE *, size_t, UINT64);
// Four fixed requests. The guest issues the queue notification and reads
// the completion. Only the 16 KiB staging area is addressable by this device.
inline void probeMedia(HANDLE file, UINT64 length)
{
    Machine64 vm;
    vm.init(Profile::processors);
    VirtioBlock disk;
    constexpr UINT32 base = 0x10000;
    disk.attachReadOnly(file, vm.ram, base, 16384, length);
    require(disk.access(0, false, 0) == 32 && disk.sectors() >= 2);
    check(WHvMapGpaRange(vm.h, disk.mem + base, base, 16384, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite));
    auto pt = reinterpret_cast<UINT64 *>(vm.ram + 0x4000);
    for (unsigned j = 0; j < 4; ++j)
        pt[16 + j] = (0x10000ULL + j * 4096) | 0x8000000000000063ULL;
    // out dx,ax; movzx eax,byte ptr [0x10040]; out e9h,eax
    constexpr BYTE code[] = {0x66, 0xef, 0x0f, 0xb6, 0x04, 0x25, 0x40, 0, 1, 0, 0xe7, 0xe9};
    memcpy(vm.ram + 0x5000, code, sizeof code);
    disk.pci(4, true, 5);
    disk.access(8, true, base / 4096 + 1);
    disk.access(18, true, 7);
    const UINT64 sectors[] = {0, disk.sectors() - 1, disk.sectors(), 0};
    for (unsigned i = 0; i < 4; ++i)
    {
        bool write = i == 3;
        disk.put(base + 0, UINT32(write));
        disk.put(base + 8, sectors[i]);
        disk.put(base + 64, BYTE(0xff));
        disk.put(base + 4096, VirtioBlock::Descriptor{base + 0, 16, 1, 1});
        disk.put(base + 4112, VirtioBlock::Descriptor{base + 512, 512, UINT16(write ? 1 : 3), 2});
        disk.put(base + 4128, VirtioBlock::Descriptor{base + 64, 1, 2, 0});
        disk.put(base + 6148 + 2 * i, UINT16(0));
        disk.put(base + 6146, UINT16(i + 1));
        WHV_REGISTER_NAME regs[] = {WHvX64RegisterRdx, WHvX64RegisterRax};
        WHV_REGISTER_VALUE vals[2]{};
        vals[0].Reg64 = VirtioBlock::bar + 16;
        check(WHvSetVirtualProcessorRegisters(vm.h, i, regs, 2, vals));
        auto x = vm.step(i);
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess &&
                x.IoPortAccess.PortNumber == VirtioBlock::bar + 16 && x.IoPortAccess.AccessInfo.IsWrite &&
                x.VpContext.InstructionLength == 2);
        disk.access(16, true, UINT16(x.IoPortAccess.Rax));
        require(disk.access(19, false, 0) == 1 && disk.get<UINT16>(base + 8194) == i + 1);
        WHV_REGISTER_NAME rip = WHvX64RegisterRip;
        WHV_REGISTER_VALUE next{};
        next.Reg64 = x.VpContext.Rip + 2;
        check(WHvSetVirtualProcessorRegisters(vm.h, i, &rip, 1, &next));
        x = vm.step(i);
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.PortNumber == 0xe9 &&
                x.IoPortAccess.Rax == UINT64(i >= 2));
        if (i < 2)
        {
            LARGE_INTEGER off{};
            off.QuadPart = LONGLONG(sectors[i] * 512);
            array<BYTE, 512> expected{};
            DWORD n{};
            require(SetFilePointerEx(file, off, nullptr, FILE_BEGIN) &&
                    ReadFile(file, expected.data(), 512, &n, nullptr));
            require(n == (std::min)(UINT64(512), length - sectors[i] * 512) &&
                    !memcmp(expected.data(), disk.mem + base + 512, 512));
        }
    }
    require(disk.reads == 2 && !disk.writes);
    cout << "WHP VirtIO read-only media passed at offsets 0 and " << sectors[1] * 512
         << ". Rejected past-end read and write." << endl;
}

extern "C" unsigned xsx_recovery_geometry(const BYTE *, const BYTE *, UINT64);
#include "recovery_stage.hpp"

enum class MediaMode
{
    Fixture,
    Directory,
    ArchiveProbe,
    Loader,
    Recovery
};
inline int inspectUpdate(const wchar_t *path, MediaMode mode = MediaMode::Directory, const wchar_t *publicKey = nullptr)
{
    struct File
    {
        HANDLE h;
        ~File()
        {
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
        }
    } f{CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT,
                    nullptr)};
    if (f.h == INVALID_HANDLE_VALUE)
        throw HRESULT_FROM_WIN32(GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    check(GetFileInformationByHandle(f.h, &info) ? S_OK : HRESULT_FROM_WIN32(GetLastError()));
    require(GetFileType(f.h) == FILE_TYPE_DISK &&
            !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)));
    UINT64 length = UINT64(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
    if (mode == MediaMode::Recovery || mode == MediaMode::Loader)
    {
        array<BYTE, 512> primary{}, backup{};
        DWORD n{};
        LARGE_INTEGER off{};
        off.QuadPart = -512;
        if (length < 1024 || !ReadFile(f.h, primary.data(), 512, &n, nullptr) || n != 512 ||
            !SetFilePointerEx(f.h, off, nullptr, FILE_END) || !ReadFile(f.h, backup.data(), 512, &n, nullptr) ||
            n != 512 || !xsx_recovery_geometry(primary.data(), backup.data(), length))
        {
            cerr << "Invalid or unsupported recovery volume geometry or backup sector.\n";
            return 3;
        }
        if (mode == MediaMode::Loader)
            return recovery_stage::run(f.h, length, publicKey);
        cout << "NTFS geometry and duplicate boot sectors match. No OS code executed." << endl;
        probeMedia(f.h, length);
        return 0;
    }
    if (mode == MediaMode::Fixture)
    {
        probeMedia(f.h, length);
        return 0;
    }
    DWORD count = DWORD((std::min)(length, UINT64(65536)));
    vector<BYTE> tail(count);
    LARGE_INTEGER offset{};
    offset.QuadPart = -LONGLONG(count);
    DWORD read{};
    if (count)
    {
        require(SetFilePointerEx(f.h, offset, nullptr, FILE_END) && ReadFile(f.h, tail.data(), count, &read, nullptr) &&
                read == count);
    }
    auto index = xsx_update_index(tail.data(), count, length);
    if (!index)
    {
        cerr << "Incomplete or unsupported OSU archive (" << length << " bytes). No update applied.\n";
        return 3;
    }
    if (mode == MediaMode::ArchiveProbe)
        probeMedia(f.h, length);
    cout << "OSU directory only, " << length << " bytes, " << (index >> 32) << " entries, " << ((index >> 16) & 65535)
         << " XVD names. ScarlettHost, system and updater present.\n"
         << "Payload integrity and signatures unchecked. No extraction, installation or boot.\n";
    return 0;
}

#include "lab_boot.hpp"
inline int runProfile(int argc, wchar_t **argv)
{
    if (argc == 3 && wstring_view(argv[2]) == L"--handoff-test")
        return lab_boot::run();
    if (argc == 6 && wstring_view(argv[2]) == L"--startup" && wstring_view(argv[4]) == L"--public-key")
        return inspectUpdate(argv[3], MediaMode::Loader, argv[5]);
    if (argc == 4 && wstring_view(argv[2]) == L"--startup")
        return inspectUpdate(argv[3], MediaMode::Loader);
    if (argc == 3 && wstring_view(argv[2]) == L"--media-test")
        return inspectUpdate(argv[0], MediaMode::Fixture);
    if (argc == 4 && wstring_view(argv[2]) == L"--recovery-test")
        return inspectUpdate(argv[3], MediaMode::Recovery);
    if (argc == 4 && wstring_view(argv[2]) == L"--osu-test")
        return inspectUpdate(argv[3], MediaMode::ArchiveProbe);
    if (argc == 4 && wstring_view(argv[2]) == L"--osu")
        return inspectUpdate(argv[3]);
    if (argc != 2 && !(argc == 4 && wstring_view(argv[2]) == L"--iso"))
    {
        cout << "Usage: xsx --xbox [--handoff-test | --startup <recovery.ntfs> [--public-key <public.blob>] | --iso "
                "<image> | --osu "
                "<OSU1.zip> | --osu-test "
                "<OSU1.zip> | --media-test | "
                "--recovery-test <image>] "
                "(diagnostics only)\n";
        return argc == 3 && wstring_view(argv[2]) == L"--help" ? 0 : 2;
    }
    cout << "Series X research target: 8 Zen 2 cores, RDNA 2, " << (Profile::sharedBytes >> 30)
         << " GiB unified target only. No Xbox OS or games.\n";
    UINT32 sample = argc == 4 ? inspect(argv[3]) : 42;
    if (argc == 2)
        storage();
    instanceId();
    constexpr UINT64 aperture = 1ULL << 32;
    // Destroy the partition before releasing its mappings.
    struct Pool
    {
        BYTE *base = static_cast<BYTE *>(VirtualAlloc(nullptr, Profile::sharedBytes, MEM_RESERVE, PAGE_NOACCESS));
        unsigned committed{};
        ~Pool()
        {
            if (base)
                VirtualFree(base, 0, MEM_RELEASE);
        }
        BYTE *resolve(WHV_PARTITION_HANDLE partition, const WHV_MEMORY_ACCESS_CONTEXT &fault)
        {
            auto offset = xsx_ram_offset(fault.Gpa, fault.AccessInfo.AccessType);
            require(offset < Profile::sharedBytes && fault.AccessInfo.GpaUnmapped);
            auto page = base + offset;
            require(VirtualAlloc(page, 4096, MEM_COMMIT, PAGE_READWRITE) == page);
            check(WHvMapGpaRange(partition, page, aperture + offset, 4096,
                                 WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite));
            ++committed;
            return page + (fault.Gpa & 4095);
        }
    } pool;
    require(pool.base != nullptr);
    Machine64 vm;
    vm.init(Profile::processors);
    // Sixteen page directories identity-map 4..20 GiB with 2 MiB NX leaves.
    // WHP second-level mappings remain absent until a data access faults.
    constexpr UINT64 tables = 0x10000;
    auto pdpt = reinterpret_cast<UINT64 *>(vm.ram + 0x2000);
    auto pd = reinterpret_cast<UINT64 *>(vm.ram + tables);
    for (unsigned i = 0; i < 16; ++i)
        pdpt[4 + i] = (tables + i * 4096) | 0x23;
    for (UINT64 i = 0; i < 8192; ++i)
        pd[i] = (aperture + (i << 21)) | 0x80000000000000e3ULL;
    check(WHvMapGpaRange(vm.h, vm.ram + tables, tables, 16 * 4096, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite));
    constexpr UINT64 probes[] = {0,
                                 4096,
                                 (1ULL << 21) - 4,
                                 1ULL << 21,
                                 Profile::fastBudget - 4,
                                 Profile::fastBudget,
                                 14ULL << 30,
                                 Profile::sharedBytes - 4};
    static_assert(size(probes) == Profile::processors);
    // Read a fresh zero word, add media sample and CPU index, store and report.
    constexpr BYTE program[] = {0x8b, 7, 1, 0xc8, 1, 0xd8, 0x89, 7, 0xe7, 0xe9};
    memcpy(vm.ram + 0x5000, program, sizeof program);
    vector<BYTE> pixels(640 * 360 * 4);
    for (unsigned i = 0; i < Profile::processors; ++i)
    {
        WHV_REGISTER_NAME names[] = {WHvX64RegisterRdi, WHvX64RegisterRcx};
        WHV_REGISTER_VALUE values[2]{};
        values[0].Reg64 = aperture + probes[i];
        values[1].Reg64 = sample;
        check(WHvSetVirtualProcessorRegisters(vm.h, i, names, 2, values));
        auto x = vm.step(i);
        require(x.ExitReason == WHvRunVpExitReasonMemoryAccess && x.MemoryAccess.Gpa == values[0].Reg64);
        auto slot = pool.resolve(vm.h, x.MemoryAccess);
        x = vm.step(i);
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.PortNumber == 0xe9 &&
                UINT32(x.IoPortAccess.Rax) == sample + i);
        memcpy(pixels.data() + i * 4, slot, 4);
    }
    require(pool.committed == Profile::processors);
    cout << "Demand-paged 16 GiB aperture, " << pool.committed * 4 << " KiB committed" << endl;
    cout << "WHP x64 guest passed on eight vCPUs. VirtIO ports reserved in Linux only " << hex << Profile::blockPort
         << " " << Profile::netPort << dec << endl;
    AcceleratedDisplay display;
    display.setup(false);
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_12_2;
    D3D12_FEATURE_DATA_FEATURE_LEVELS levels{1, &level, {}};
    bool supported =
        SUCCEEDED(display.dev->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof levels)) &&
        levels.MaxSupportedFeatureLevel == level;
    display.dispatch(pixels, 0, (1ULL << 32) | 3);
    for (unsigned i = 0; i < pixels.size() / 4; ++i)
    {
        UINT32 result{};
        memcpy(&result, pixels.data() + i * 4, 4);
        require(result == (i < Profile::processors ? sample + i : 0u) * 3u + 1u);
    }
    cout << "Host D3D12 readback passed. Feature level 12_2 available=" << supported << endl;
    return 0;
}
} // namespace xbox
