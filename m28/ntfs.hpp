#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace m28 {
// Read-only NTFS subset for ordinary, unencrypted volume images.
// 512-byte sectors, 1 KiB records, contiguous MFT. Refuse unsupported layouts.
class PlainVolume {
    using U = std::uint64_t;
    using Byte = unsigned char;
    using View = std::span<const Byte>;
    std::ifstream file;
    U length, cluster, mft;
    static void check(bool v) {
        if (!v) throw std::runtime_error("invalid or unsupported NTFS image");
    }
    static U get(View bytes, size_t pos, size_t n) {
        check(n && n <= 8 && pos <= bytes.size() && n <= bytes.size()-pos);
        U result = 0;
        for (size_t i=0; i<n; ++i) result |= U(bytes[pos+i]) << (8*i);
        return result;
    }
    void read(U offset, std::span<Byte> dest) {
        check(offset <= length && dest.size() <= length-offset);
        file.seekg(offset);
        check(bool(file.read(reinterpret_cast<char*>(dest.data()),dest.size())));
    }
public:
    struct File { U id, parent; std::u16string name; bool directory; };
    explicit PlainVolume(const std::filesystem::path& path)
        : file(path,std::ios::binary), length(std::filesystem::file_size(path)) {
        std::array<Byte,512> boot{};
        read(0,boot);
        check(std::memcmp(boot.data()+3,"NTFS    ",8)==0 && get(boot,11,2)==512 &&
              get(boot,510,2)==0xaa55 && boot[64]==246);
        cluster = 512*U(boot[13]);
        check(cluster && !(cluster & (cluster-1)) && get(boot,48,8)<length/cluster);
        mft = get(boot,48,8)*cluster;
    }
    std::vector<File> list(U parent=5, U limit=512) {
        std::vector<File> out;
        for (U id=0; id<limit && id<(length-mft)/1024; ++id) {
            std::array<Byte,1024> record{};
            read(mft+id*1024,record);
            if (std::memcmp(record.data(),"FILE",4)!=0 || !(record[22]&1)) continue;
            auto fix = get(record,4,2);
            check(get(record,6,2)==3 && fix<=504);
            for (unsigned i=1; i<=2; ++i) {
                check(get(record,512*i-2,2)==get(record,fix,2));
                std::memcpy(record.data()+512*i-2,record.data()+fix+2*i,2);
            }
            auto end = get(record,24,4);
            check(end<=record.size());
            for (auto off=get(record,20,2); off+8<=end;) {
                auto type=get(record,off,4);
                if (type==0xffffffff) break;
                auto size=get(record,off+4,4);
                check(size>=24 && size<=end-off);
                if (type==0x30 && record[off+8]==0) {
                    auto pos=get(record,off+20,2), bytes=get(record,off+16,4);
                    check(pos<=size && bytes>=66 && bytes<=size-pos);
                    auto v=View(record).subspan(off+pos,bytes);
                    if ((get(v,0,8)&0xffffffffffffULL)==parent && id!=parent && v[65]!=2) {
                        check(66+2*U(v[64])<=bytes);
                        std::u16string name(v[64],0);
                        std::memcpy(name.data(),v.data()+66,2*name.size());
                        out.push_back({id,parent,name,bool(record[22]&2)});
                    }
                }
                off+=size;
            }
        }
        return out;
    }
    U resolve(std::span<const std::u16string> parts) {
        U dir=5;
        for (const auto& part:parts) {
            check(!part.empty() && part!=u"." && part!=u"..");
            bool found=false;
            for (const auto& entry:list(dir))
                if (entry.name==part) {dir=entry.id; found=true; break;}
            check(found);
        }
        return dir;
    }
    void readExtent(U lcn, std::span<Byte> dest) {
        check(lcn<length/cluster);
        read(lcn*cluster,dest);
    }
};
}
