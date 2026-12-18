#pragma once
namespace m18
{
namespace indexer
{
using u8 = BYTE;
using u32 = unsigned;
using u64 = U64;
thread_local File *source;
thread_local u8 scratch[1024];
inline void read(u64 sector, u8 *p, u32 bytes)
{
    source->transfer(sector, p, bytes);
}
inline void check(bool ok, int)
{
    require(ok);
}
thread_local map<u32, string> labels;
inline void noteFile(u32 id, u64, const u8 *name, u32 length)
{
    string label;
    for (unsigned j = 0; j < length; j++)
    {
        auto c = name[j * 2];
        label += !name[j * 2 + 1] && c >= 33 && c <= 126 ? char(c) : '_';
    }
    labels[id] = label;
}
#define XSX_INDEX_NAMES
#define XSX_ALL_XVD
#include "../recovery_index.hpp"
#undef XSX_ALL_XVD
#undef XSX_INDEX_NAMES
} // namespace indexer
struct Recovery
{
    struct Measurement
    {
        unsigned pages{};
        array<BYTE, 32> hash{};
    };
    Measurement core[3]{};
    struct Item
    {
        string name;
        U64 bytes;
        unsigned pages, status;
        array<BYTE, 32> hash;
    };
    vector<Item> inventory;
    File media;
    atomic<unsigned> found{}, verified{}, unsupported{}, failed{};
    atomic<bool> done{};
    jthread worker;
    void start()
    {
        worker = jthread([this](stop_token stop) {
            try
            {
                indexer::source = &media;
                using indexer::le;
                Sector boot{};
                media.transfer(0, boot.data(), 512);
                auto sectors = media.sectors;
                require(le(boot.data() + 3, 8) == 0x202020205346544eULL && le(boot.data() + 11, 2) == 512 &&
                        boot[13] == 8 && boot[64] == 246 && le(boot.data() + 40, 8) == sectors - 1);
                auto cluster = le(boot.data() + 48, 8);
                require(cluster && cluster < sectors / 8);
                auto mft = cluster * 8;
                auto table = indexer::record(mft, 0);
                require(table.used == 1 && table.runs[0].lcn == cluster && table.bytes <= 512 * 1024 &&
                        table.bytes % 1024 == 0 && table.clusters <= sectors / 8 - cluster);
                U64 dir{};
                vector<indexer::Entry> files;
                for (unsigned i = 1; i < table.bytes / 1024; i++)
                {
                    auto e = indexer::record(mft, i);
                    if (e.kind == 1 && (e.parent & 0xffffffffffffULL) == 5)
                    {
                        require(!dir);
                        dir = e.ref;
                    }
                    if (e.kind >= 2)
                        files.push_back(e);
                }
                require(dir != 0);
                for (auto &e : files)
                    if (e.parent == dir)
                        found++;
                for (auto &e : files)
                {
                    if (stop.stop_requested())
                        return;
                    if (e.parent != dir)
                        continue;
                    require(e.bytes <= 2ull * 1024 * 1024 * 1024 && e.bytes % 512 == 0);
                    auto data = make_unique_for_overwrite<BYTE[]>(size_t(e.bytes));
                    U64 pos = 0;
                    for (unsigned j = 0; j < e.used; j++)
                    {
                        auto r = e.runs[j];
                        require(r.lcn < sectors / 8 && r.clusters <= sectors / 8 - r.lcn);
                        U64 length = (min)(r.clusters * 4096, e.bytes - pos);
                        for (U64 offset = 0; offset < length;)
                        {
                            if (stop.stop_requested())
                                return;
                            auto n = DWORD((min)(length - offset, 4ull << 20));
                            media.transfer(r.lcn * 8 + offset / 512, data.get() + pos, n);
                            pos += n;
                            offset += n;
                        }
                    }
                    require(pos == e.bytes);
                    const auto receipt = image_auth::verify({data.get(), size_t(pos)});
                    inventory.push_back({indexer::labels.at(unsigned(e.ref)), e.bytes, receipt.pages,
                                         receipt.treeStatus, receipt.digest});
                    if (receipt.intact())
                    {
                        if (e.kind >= 2 && e.kind <= 4)
                        {
                            auto &d = core[e.kind - 2];
                            require(!d.pages);
                            d.pages = receipt.pages;
                            d.hash = receipt.digest;
                        }
                        verified++;
                    }
                    else if (receipt.treeStatus == 2)
                        unsupported++;
                    else
                        failed++;
                }
            }
            catch (...)
            {
                failed++;
            }
            done = true;
        });
    }
};
} // namespace m18
