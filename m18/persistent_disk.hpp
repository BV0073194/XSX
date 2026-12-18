#pragma once
#include "../m20/package.hpp"
#include "../m21/package.hpp"
namespace m18
{
using namespace m17;
using Sector = array<BYTE, 512>;
struct File
{
    HANDLE h = INVALID_HANDLE_VALUE;
    U64 sectors{};
    File() = default;
    File(const File &) = delete;
    ~File()
    {
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    void open(const wchar_t *path, bool create = false, bool writable = false)
    {
        h = CreateFileW(path, GENERIC_READ | (writable ? GENERIC_WRITE : 0), writable ? 0 : FILE_SHARE_READ, nullptr,
                        create ? CREATE_NEW : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            throw HRESULT_FROM_WIN32(GetLastError());
        BY_HANDLE_FILE_INFORMATION info{};
        require(GetFileType(h) == FILE_TYPE_DISK && GetFileInformationByHandle(h, &info) &&
                !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                (!writable || info.nNumberOfLinks == 1));
        LARGE_INTEGER size{};
        require(GetFileSizeEx(h, &size) && size.QuadPart >= 0 && size.QuadPart % 512 == 0);
        sectors = size.QuadPart / 512;
    }
    void transfer(U64 lba, void *data, DWORD bytes, bool write = false)
    {
        require(lba <= sectors && bytes <= 512 * (sectors - lba));
        LARGE_INTEGER pos{};
        pos.QuadPart = lba * 512;
        DWORD n{};
        require(SetFilePointerEx(h, pos, nullptr, FILE_BEGIN) &&
                (write ? WriteFile(h, data, bytes, &n, nullptr) : ReadFile(h, data, bytes, &n, nullptr)) && n == bytes);
    }
    void flush()
    {
        require(FlushFileBuffers(h) != 0);
    }
};
inline unsigned crc(const BYTE *data, size_t n)
{
    unsigned c = ~0u;
    while (n--)
    {
        c ^= *data++;
        for (int i = 0; i < 8; i++)
            c = (c >> 1) ^ ((0u - (c & 1)) & 0xedb88320);
    }
    return ~c;
}
struct SSD
{
    File f;
    static constexpr unsigned total = 131072, system = 2048, settings = 8192;
    array<BYTE, 16384> entries{};
    Sector mbr{};
    static void put(BYTE *p, U64 value, unsigned n = 8)
    {
        memcpy(p, &value, n);
    }
    Sector header(bool backup) const
    {
        Sector s{};
        auto p = s.data();
        memcpy(p, "EFI PART", 8);
        put(p + 8, 65536, 4);
        put(p + 12, 92, 4);
        put(p + 24, backup ? total - 1 : 1);
        put(p + 32, backup ? 1 : total - 1);
        put(p + 40, 34);
        put(p + 48, total - 34);
        memcpy(p + 56, "XSX18-LAB-SSD-01", 16);
        put(p + 72, backup ? total - 33 : 2);
        put(p + 80, 128, 4);
        put(p + 84, 128, 4);
        put(p + 88, crc(entries.data(), entries.size()), 4);
        put(p + 16, crc(p, 92), 4);
        return s;
    }
    SSD(bool test, bool chain = false, bool services = false)
    {
        mbr[450] = 0xee;
        mbr[451] = mbr[452] = mbr[453] = 255;
        put(mbr.data() + 454, 1, 4);
        put(mbr.data() + 458, total - 1, 4);
        put(mbr.data() + 510, 0xaa55, 2);
        for (int i = 0; i < 2; i++)
        {
            auto e = entries.data() + 128 * i;
            memcpy(e, "XSX-LAB-VOLUME18", 16);
            memcpy(e + 16, i ? "XSX-SETTINGS-018" : "XSX-SYSTEM-00018", 16);
            put(e + 32, i ? settings : system);
            put(e + 40, i ? total - 34 : settings - 1);
            auto name = i ? L"Settings" : L"Research OS";
            memcpy(e + 56, name, wcslen(name) * 2);
        }
        if (chain)
        {
            auto e = entries.data() + 256;
            put(entries.data() + 40, m20::slot - 1);
            memcpy(e, "XSX-LAB-VOLUME20", 16);
            memcpy(e + 16, "XSX-STAGE-TWO-20", 16);
            put(e + 32, m20::slot);
            put(e + 40, settings - 1);
            memcpy(e + 56, L"Stage two", 18);
        }
        if (services)
        {
            auto e = entries.data() + 384;
            put(entries.data() + 256 + 40, m21::slot - 1);
            memcpy(e, "XSX-LAB-VOLUME21", 16);
            memcpy(e + 16, "XSX-SERVICES-021", 16);
            put(e + 32, m21::slot);
            put(e + 40, settings - 1);
            memcpy(e + 56, L"Services", 16);
        }
        auto hash = digest(lab::payload);
        wchar_t path[128];
        swprintf_s(path, L"build/m18/%s-%08x%08x.img", test ? L"test" : L"ssd", crc(hash.data(), 16),
                   crc(hash.data() + 16, 16));
        if (chain)
        {
            auto identity = digest(m20::package());
            swprintf_s(path, L"build/m20/%s-%08x-%08x.img", test ? L"test" : L"ssd", crc(hash.data(), 32),
                       crc(identity.data(), 32));
        }
        if (services)
        {
            auto two = digest(m20::package()), three = digest(m21::package());
            swprintf_s(path, L"build/m21/%s-%08x-%08x-%08x.img", test ? L"test" : L"ssd", crc(hash.data(), 32),
                       crc(two.data(), 32), crc(three.data(), 32));
        }
        bool create = GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES;
        f.open(path, create, true);
        if (create)
        {
            LARGE_INTEGER end{};
            end.QuadPart = U64(total) * 512;
            require(SetFilePointerEx(f.h, end, nullptr, FILE_BEGIN) && SetEndOfFile(f.h));
            f.sectors = total;
        }
        require(f.sectors == total);
        auto metadata = [&](unsigned lba, auto &expected) {
            auto actual = expected;
            f.transfer(lba, actual.data(), DWORD(actual.size()), create);
            require(actual == expected);
        };
        metadata(0, mbr);
        for (bool backup : {false, true})
        {
            auto hdr = header(backup);
            metadata(backup ? total - 1 : 1, hdr);
            metadata(backup ? total - 33 : 2, entries);
        }
        if (create)
        {
            static_assert(sizeof lab::payload < 512 * (settings - system));
            f.transfer(system, const_cast<BYTE *>(lab::payload), sizeof lab::payload, true);
            if (chain)
            {
                auto bytes = m20::package();
                f.transfer(m20::slot, bytes.data(), DWORD(bytes.size()), true);
            }
            if (services)
            {
                auto bytes = m21::package();
                f.transfer(m21::slot, bytes.data(), DWORD(bytes.size()), true);
            }
            f.flush();
        }
        printf("SSD %s GPT 64 MiB / system + settings\n", create ? "installed" : "reopened");
    }
    U64 counter()
    {
        U64 n{};
        f.transfer(settings, &n, 8);
        require(n < INT64_MAX);
        return n;
    }
    void save(U64 n)
    {
        require(n == counter() + 1);
        f.transfer(settings, &n, 8, true);
        f.flush();
        require(counter() == n);
    }
};
} // namespace m18
