#pragma once
namespace m17
{
class Volume
{
    vector<BYTE> pages;
    unsigned generation{};

  public:
    bool mount(const AuthReceipt &receipt, span<const BYTE> source, unsigned epoch)
    {
        pages.clear();
        generation = epoch;
        if (!receipt.accepted || epoch != receipt.generation || source.size() != sizeof lab::payload)
            return false;
        vector<BYTE> snapshot(source.begin(), source.end());
        if (digest(snapshot) != receipt.content)
            return false;
        pages.swap(snapshot);
        return true;
    }
    // Eager immutable cache. Logical sector zero of the file follows the directory block.
    span<const BYTE> read(size_t lba, size_t n, unsigned epoch, bool file = true) const
    {
        size_t base = file ? 4096 : 0;
        if (epoch != generation || pages.size() < base || lba > (pages.size() - base) / 512)
            return {};
        size_t pos = base + lba * 512;
        if (n > pages.size() - pos)
            return {};
        return span<const BYTE>(pages).subspan(pos, n);
    }
};
} // namespace m17
