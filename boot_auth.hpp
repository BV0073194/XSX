#pragma once
#include <span>

namespace boot_probe
{
#include "boot-lab/signed.inc"
static_assert(sizeof anchor == 32 && sizeof signature == 64);
extern "C" bool authenticate(const BYTE *, size_t, const BYTE *, const BYTE *, BYTE *);

// Accept only the one-section, position-independent probe built by CMake.
inline span<const BYTE> textSection(span<const BYTE> file)
{
    IMAGE_DOS_HEADER dos{};
    if (file.size() != 1024)
        return {};
    memcpy(&dos, file.data(), sizeof dos);
    IMAGE_NT_HEADERS64 nt{};
    IMAGE_SECTION_HEADER section{};
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < LONG(sizeof dos) ||
        size_t(dos.e_lfanew) > 512 - sizeof nt - sizeof section)
        return {};
    memcpy(&nt, file.data() + dos.e_lfanew, sizeof nt);
    const auto &h = nt.OptionalHeader;
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.FileHeader.NumberOfSections != 1 || nt.FileHeader.SizeOfOptionalHeader != sizeof h ||
        h.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || h.SizeOfHeaders != 512 || h.FileAlignment != 512 ||
        h.SectionAlignment != 4096 || h.SizeOfImage != 8192 || h.AddressOfEntryPoint != 4096 ||
        h.Subsystem != IMAGE_SUBSYSTEM_NATIVE || h.NumberOfRvaAndSizes != IMAGE_NUMBEROF_DIRECTORY_ENTRIES)
        return {};
    for (const auto &dir : h.DataDirectory)
        if (dir.VirtualAddress || dir.Size)
            return {};
    memcpy(&section, file.data() + dos.e_lfanew + sizeof nt, sizeof section);
    if (memcmp(section.Name, ".text\0\0", 8) || section.VirtualAddress != 4096 ||
        section.Characteristics != (IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE) ||
        section.PointerToRawData != 512 || section.SizeOfRawData != 512 ||
        !section.Misc.VirtualSize || section.Misc.VirtualSize > 512)
        return {};
    return file.subspan(512, section.Misc.VirtualSize);
}

inline bool verified(span<const BYTE> file)
{
    BYTE digest[32]{};
    return !textSection(file).empty() && authenticate(file.data(), file.size(), anchor, signature, digest);
}
} // namespace boot_probe
