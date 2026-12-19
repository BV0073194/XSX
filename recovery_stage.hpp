// Diagnostic stage only. Fixed built-in guest code is the only executable input.
namespace recovery_stage
{
#include "recovery_guest.inc"
#include "recovery_layout.hpp"
extern "C" unsigned xsx_xvd_tree(const BYTE *, size_t, int (*)(const BYTE *, BYTE *), unsigned *);
inline int pageHash(const BYTE *page, BYTE *out)
{
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<BYTE *>(page), 4096, out, 32) == 0;
}
// Both boot staging and the inventory use media.rs::verify_pages on stored ciphertext.
inline unsigned verify_tree(const BYTE *data, size_t bytes, unsigned *pages)
{
    return xsx_xvd_tree(data, bytes, pageHash, pages);
}
extern "C" unsigned xsx_sealed_range(UINT64, UINT64, UINT64, UINT64);
inline constexpr const char *names[] = {"updater.xvd", "ScarlettHost.xvd", "system.xvd"};
inline constexpr const char *pinnedHashes[] = {"ed3ba690dd80da8c690efa6f09279bcb6f61212c36eb6e59498bd94a141a4d4f",
                                                "4b7339290858ab0bf9fefa7e708c6dbb43ec2526d37f7575109a561d28e922b2",
                                                "44e5dbdc2c32323a02c48ebf171eba6fa03fc52529b90af1e7b5dd7c63c3985b"};
struct Payload
{
    UINT64 bytes, record, extents;
};
using Payloads = array<Payload, stage_layout::count>;

// Called only after the loader has exited and with every other VP stopped.
// Break all device and guest write paths before trusting any measured bytes.
inline Payloads seal(Machine64 &vm, VirtioBlock &disk, BYTE *ram)
{
    using namespace stage_layout;
    require(disk.readOnly && !disk.writes);
    Payloads result{};
    for (unsigned j = 0; j < result.size(); ++j)
    {
        auto addr = base + 24 + j * 24;
        result[j] = {disk.get<UINT64>(addr), disk.get<UINT64>(addr + 8), disk.get<UINT64>(addr + 16)};
        require(xsx_sealed_range(offsets[j], result[j].bytes, offsets[j + 1], capacity) == 1);
    }
    disk.pci(4, true, 0);
    disk.access(18, true, 0);
    disk.dmaEnd = disk.dmaStart;
    disk.mem = nullptr;
    require(CloseHandle(disk.file) != FALSE);
    disk.file = INVALID_HANDLE_VALUE;
    check(WHvUnmapGpaRange(vm.h, base, capacity));
    DWORD prior{};
    require(VirtualProtect(ram + base, capacity, PAGE_READONLY, &prior) != FALSE);
    return result;
}

extern "C" unsigned xsx_xvd_read_fault(const BYTE *, size_t, int (*)(const BYTE *, BYTE *), size_t, unsigned);

// Resolve only a stored data page in immutable backing. No metadata, gaps,
// write or instruction fetch may be serviced by this path.
inline bool pageIn(Machine64 &vm, BYTE *ram, const Payloads &files, const WHV_MEMORY_ACCESS_CONTEXT &fault)
{
    using namespace stage_layout;
    if (!fault.AccessInfo.GpaUnmapped || fault.AccessInfo.AccessType != WHvMemoryAccessRead)
        return false;
    for (unsigned j = 0; j < files.size(); ++j)
    {
        const UINT64 start = base + offsets[j];
        if (fault.Gpa < start || fault.Gpa - start >= files[j].bytes)
            continue;
        auto rc =
            xsx_xvd_read_fault(ram + start, files[j].bytes, pageHash, fault.Gpa - start, fault.AccessInfo.AccessType);
        if (rc)
            return false;
        auto addr = fault.Gpa & ~UINT64(4095);
        check(WHvMapGpaRange(vm.h, ram + addr, addr, 4096, WHvMapGpaRangeFlagRead));
        return true;
    }
    return false;
}

inline void checkPager(Machine64 &vm, BYTE *ram, const Payloads &files,
                       const array<unsigned, stage_layout::count> &pages)
{
    using namespace stage_layout;
    // mov rax,[rdi]; out 0xe9,eax; mov byte [rdi],0; out 0xe9,eax
    constexpr BYTE code[] = {0x48, 0x8b, 0x07, 0xe7, 0xe9, 0xc6, 0x07, 0, 0xe7, 0xe9};
    memcpy(vm.ram + 0x5000, code, sizeof code);
    WHV_REGISTER_NAME regs[] = {WHvX64RegisterRip, WHvX64RegisterRdi};
    auto enter = [&](UINT64 rip, UINT64 addr) {
        WHV_REGISTER_VALUE v[2]{};
        v[0].Reg64 = rip;
        v[1].Reg64 = addr;
        check(WHvSetVirtualProcessorRegisters(vm.h, 0, regs, 2, v));
    };
    auto resume = [&] {
        WHV_RUN_VP_EXIT_CONTEXT x{};
        check(boundedRun(vm.h, 0, &x, 2000));
        return x;
    };
    unsigned checked = 0;
    for (unsigned j = 0; j < files.size(); j++)
    {
        const UINT64 start = base + offsets[j], end = start + files[j].bytes;
        require(pages[j] >= 3 && UINT64(pages[j]) * 4096 < files[j].bytes);
        auto first = end - UINT64(pages[j]) * 4096;
        enter(0x8000, start);
        auto denied = resume();
        require(denied.ExitReason == WHvRunVpExitReasonMemoryAccess && denied.MemoryAccess.Gpa == start &&
                !pageIn(vm, ram, files, denied.MemoryAccess));
        for (UINT64 addr : {first, first + (pages[j] / 2) * 4096ULL, end - 8})
        {
            enter(0x8000, addr);
            auto fault = resume();
            require(fault.ExitReason == WHvRunVpExitReasonMemoryAccess && fault.MemoryAccess.Gpa == addr &&
                    pageIn(vm, ram, files, fault.MemoryAccess));
            auto read = resume();
            UINT64 expected{};
            memcpy(&expected, ram + addr, 8);
            require(read.ExitReason == WHvRunVpExitReasonX64IoPortAccess && read.IoPortAccess.PortNumber == 0xe9 &&
                    read.IoPortAccess.Rax == expected);
            enter(0x8005, addr);
            auto write = resume();
            require(write.ExitReason == WHvRunVpExitReasonMemoryAccess && write.MemoryAccess.Gpa == addr &&
                    write.MemoryAccess.AccessInfo.AccessType == WHvMemoryAccessWrite &&
                    !write.MemoryAccess.AccessInfo.GpaUnmapped);
            check(WHvUnmapGpaRange(vm.h, addr & ~UINT64(4095), 4096));
            ++checked;
        }
    }
    cout << "WHP verified " << checked << " demand reads and denied all writes and three header reads. DMA detached."
         << endl;
}
inline int run(HANDLE file, UINT64 length, const wchar_t *publicKey)
{
    using namespace stage_layout;
    xvd::PublicKey key;
    if (publicKey && !key.load(publicKey))
    {
        cerr << "Cannot import a 4096-bit CNG RSA public blob." << endl;
        return 8;
    }
    static_assert(sizeof kernel <= 0x3000);
    struct Backing
    {
        BYTE *ram =
            static_cast<BYTE *>(VirtualAlloc(nullptr, base + capacity, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        ~Backing()
        {
            if (ram)
                VirtualFree(ram, 0, MEM_RELEASE);
        }
    } memory;
    require(memory.ram != nullptr);
    Machine64 vm;
    vm.init(Profile::processors);
    VirtioBlock disk;
    disk.attachReadOnly(file, memory.ram, base, capacity, length, base + capacity);
    disk.pci(4, true, 5);
    disk.access(8, true, base / 4096 + 1);
    disk.access(18, true, 7);
    auto rw = WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite;
    check(WHvMapGpaRange(vm.h, memory.ram + base, base, capacity, rw));
    memcpy(vm.ram + 0xa000, kernel, sizeof kernel);
    check(WHvMapGpaRange(vm.h, vm.ram + 0xa000, 0xa000, 0x3000, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagExecute));
    check(WHvMapGpaRange(vm.h, vm.ram + 0xd000, 0xd000, 0x3000, rw));
    auto pt = reinterpret_cast<UINT64 *>(vm.ram + 0x4000);
    for (UINT64 i = 10; i < 16; i++)
        pt[i] = (i << 12) | (i < 13 ? 0x21ULL : 0x8000000000000063ULL);
    // The staging buffer crosses the 1 GiB page-directory boundary.
    check(WHvMapGpaRange(vm.h, vm.ram + 0x10000, 0x10000, 4096, rw));
    reinterpret_cast<UINT64 *>(vm.ram + 0x2000)[1] = 0x10023;
    for (UINT64 i = 1; i <= capacity / (2u << 20); i++)
    {
        auto pd = reinterpret_cast<UINT64 *>(vm.ram + (i < 512 ? 0x3000 : 0x10000));
        pd[i % 512] = (i << 21) | 0x80000000000000e3ULL;
    }
    WHV_REGISTER_NAME regs[] = {WHvX64RegisterRip, WHvX64RegisterRdi};
    WHV_REGISTER_VALUE vals[2]{};
    vals[0].Reg64 = 0xa000;
    vals[1].Reg64 = disk.sectors();
    check(WHvSetVirtualProcessorRegisters(vm.h, 0, regs, 2, vals));
    cout << "XSX-VM independent recovery loader | vCPU 0 | read-only NTFS" << endl;
    auto deadline = GetTickCount64() + 30000;
    for (unsigned exits = 0; exits < 1050 && GetTickCount64() < deadline; exits++)
    {
        auto x = vm.step(0);
        require(x.ExitReason == WHvRunVpExitReasonX64IoPortAccess && x.IoPortAccess.AccessInfo.IsWrite);
        auto port = x.IoPortAccess.PortNumber;
        if (port == 0xe9)
        {
            auto status = UINT32(x.IoPortAccess.Rax);
            if (status)
            {
                constexpr const char *errors[] = {"",
                                                  "disk read failed",
                                                  "unsupported NTFS geometry",
                                                  "invalid MFT record or fixup",
                                                  "unsupported data runs",
                                                  "missing or ambiguous update path",
                                                  "invalid recovery file extent"};
                cerr << "Recovery halted: " << (status < size(errors) ? errors[status] : "unexpected guest status")
                     << endl;
                return 4;
            }
            const auto files = seal(vm, disk, memory.ram);
            array<unsigned, stage_layout::count> pageCounts{};
            static_assert(size(names) == stage_layout::count && size(pinnedHashes) == stage_layout::count);
            for (unsigned j = 0; j < stage_layout::count; ++j)
            {
                auto bytes = files[j].bytes;
                require(bytes && bytes <= offsets[j + 1] - offsets[j] && !disk.writes);
                BYTE digest[32]{};
                require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, memory.ram + base + offsets[j], ULONG(bytes),
                                   digest, 32) == 0);
                string hash;
                constexpr char digits[] = "0123456789abcdef";
                for (auto b : digest)
                {
                    hash += digits[b >> 4];
                    hash += digits[b & 15];
                }
                cout << "Guest loaded $SystemUpdate/" << names[j] << ", record " << files[j].record << ", " << bytes
                     << " bytes, extents=" << files[j].extents << ". SHA-256 " << hash << endl;
                unsigned pages{};
                auto rc = verify_tree(memory.ram + base + offsets[j], size_t(bytes), &pages);
                if (rc)
                {
                    constexpr const char *reason[] = {"",
                                                      "length",
                                                      "unsupported v3 profile",
                                                      "tree bounds",
                                                      "SHA-256 provider",
                                                      "root digest",
                                                      "internal hash",
                                                      "data page hash"};
                    cerr << "XVD verification stopped for " << names[j] << ": "
                         << (rc < size(reason) ? reason[rc] : "unknown error") << endl;
                    return 7;
                }
                pageCounts[j] = pages;
                cout << "XVD hash tree matched " << pages << " stored data pages." << endl;
                const auto comparison = m26::verify(m26::XvdHeader{memory.ram + base + offsets[j], bytes},
                                                    publicKey ? &key : nullptr);
                if (comparison != (publicKey ? m26::Comparison::Match : m26::Comparison::Unchecked))
                {
                    cerr << "Header signature did not verify against supplied key for " << names[j] << endl;
                    return 9;
                }
                if (hash != pinnedHashes[j])
                {
                    cerr << "Recovery halted: " << names[j] << " differs from pinned OSU1." << endl;
                    return 5;
                }
            }
            checkPager(vm, memory.ram, files, pageCounts);
            cout << (publicKey ? "Header signatures matched the supplied public key. Its identity is unverified."
                               : "Header signatures unchecked. No public key supplied.")
                 << endl;
            cout << disk.reads << " VirtIO reads, " << disk.writes << " writes." << endl;
            cout << "Staging verified. No trusted Xbox handoff available. Xbox OS has not started." << endl;
            return 0;
        }
        require(port == VirtioBlock::bar + 16 && x.IoPortAccess.AccessInfo.AccessSize == 2 &&
                x.VpContext.InstructionLength == 2);
        try
        {
            disk.access(16, true, UINT16(x.IoPortAccess.Rax));
        }
        catch (HRESULT hr)
        {
            cerr << "Recovery VirtIO request failed after " << disk.reads << " reads. DMA window [0x" << hex
                 << disk.dmaStart << ", 0x" << disk.dmaEnd << ") HRESULT 0x" << hr << dec << endl;
            return 4;
        }
        require(disk.access(19, false, 0) == 1);
        vals[0].Reg64 = x.VpContext.Rip + 2;
        check(WHvSetVirtualProcessorRegisters(vm.h, 0, regs, 1, vals));
    }
    cerr << "Recovery loader timed out or exceeded the I/O budget." << endl;
    return 6;
}
} // namespace recovery_stage
