#pragma once
namespace m17
{
constexpr unsigned base = 0x10000, page = 4096;
struct Image
{
    array<BYTE, 5 * page> bytes{};
    unsigned entry{};
    template <class T> T at(unsigned rva) const
    {
        T t{};
        require(rva <= bytes.size() - sizeof t);
        memcpy(&t, bytes.data() + rva, sizeof t);
        return t;
    }
};
// Deliberately narrow native PE profile. Only one imported guest service is exposed.
inline Image load(const Volume &volume, const AuthReceipt &receipt)
{
    require(receipt.accepted);
    auto file = volume.read(0, sizeof lab::payload - page, receipt.generation);
    require(file.size() >= 1024 &&
            digest(volume.read(0, sizeof lab::payload, receipt.generation, false)) == receipt.content);
    Image out;
    memcpy(out.bytes.data(), file.data(), 1024);
    auto dos = out.at<IMAGE_DOS_HEADER>(0);
    require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= 64 &&
            size_t(dos.e_lfanew) <= 1024 - sizeof(IMAGE_NT_HEADERS64) - 4 * sizeof(IMAGE_SECTION_HEADER));
    auto nt = out.at<IMAGE_NT_HEADERS64>(dos.e_lfanew);
    auto &h = nt.OptionalHeader;
    require(nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            nt.FileHeader.NumberOfSections == 4 && nt.FileHeader.SizeOfOptionalHeader == sizeof h &&
            h.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC && h.Subsystem == IMAGE_SUBSYSTEM_NATIVE &&
            h.SizeOfHeaders == 1024 && h.SizeOfImage == out.bytes.size() && h.FileAlignment == 512 &&
            h.SectionAlignment == page && h.NumberOfRvaAndSizes == 16 && h.ImageBase != base);
    for (unsigned i = 0; i < 16; i++)
        if (i != 1 && i != 5 && i != 12)
            require(!h.DataDirectory[i].VirtualAddress && !h.DataDirectory[i].Size);
    unsigned end[5]{}, raw = 1024;
    constexpr unsigned flags[] = {0x60000020, 0x40000040, 0xc0000040, 0x42000040};
    for (unsigned i = 0; i < 4; i++)
    {
        auto s = out.at<IMAGE_SECTION_HEADER>(unsigned(dos.e_lfanew + sizeof nt + i * sizeof(IMAGE_SECTION_HEADER)));
        unsigned r = (i + 1) * page;
        require(s.VirtualAddress == r && s.Characteristics == flags[i] && s.PointerToRawData == raw &&
                s.SizeOfRawData <= page && s.SizeOfRawData % 512 == 0 && s.SizeOfRawData <= file.size() - raw &&
                s.Misc.VirtualSize && s.Misc.VirtualSize <= s.SizeOfRawData);
        end[i + 1] = r + s.Misc.VirtualSize;
        memcpy(out.bytes.data() + r, file.data() + raw, s.Misc.VirtualSize);
        raw += s.SizeOfRawData;
    }
    auto inside = [&](U64 r, unsigned n, unsigned section) {
        require(r >= section * page && r <= end[section] && n <= end[section] - r);
        return unsigned(r);
    };
    require(raw == file.size());
    out.entry = base + inside(h.AddressOfEntryPoint, 1, 1);
    auto rel = h.DataDirectory[5];
    require(rel.Size == 12);
    auto r = inside(rel.VirtualAddress, 12, 4);
    auto block = out.at<IMAGE_BASE_RELOCATION>(r);
    auto fix = out.at<WORD>(r + 8);
    require(block.SizeOfBlock == 12 && block.VirtualAddress == 3 * page && (fix >> 12) == 10 && !out.at<WORD>(r + 10));
    unsigned dst = inside(block.VirtualAddress + (fix & 4095), 8, 3);
    U64 ptr = base + inside(out.at<U64>(dst) - h.ImageBase, 4, 3);
    memcpy(out.bytes.data() + dst, &ptr, 8);
    auto imports = h.DataDirectory[1], iat = h.DataDirectory[12];
    require(imports.Size == 40 && iat.Size == 16);
    auto d = inside(imports.VirtualAddress, 40, 2);
    auto imp = out.at<IMAGE_IMPORT_DESCRIPTOR>(d);
    IMAGE_IMPORT_DESCRIPTOR zero{};
    require(!memcmp(out.bytes.data() + d + 20, &zero, 20) && imp.FirstThunk == iat.VirtualAddress);
    auto names = inside(imp.OriginalFirstThunk, 16, 2), slot = inside(imp.FirstThunk, 16, 2);
    auto symbol = inside(out.at<U64>(names), 9, 2);
    require(!out.at<U64>(names + 8) && !out.at<U64>(slot + 8) &&
            !memcmp(out.bytes.data() + inside(imp.Name, 11, 2), "xsxlab.dll", 11) &&
            !memcmp(out.bytes.data() + symbol + 2, "Report", 7));
    U64 service = 0x8000;
    memcpy(out.bytes.data() + slot, &service, 8);
    return out;
}
} // namespace m17
