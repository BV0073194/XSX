// SPDX-License-Identifier: 0BSD
// Freestanding recovery stage, entered in long mode by XSX-VM.
using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned;
using u64 = unsigned long long;
#include "recovery_layout.hpp"
using namespace stage_layout;
constexpr u32 scratch = base + 0x3000;
extern "C" void *memset(void *dst, int v, u64 n)
{
    auto p = dst;
    asm volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(v) : "memory");
    return dst;
}
extern "C" void *memcpy(void *dst, const void *src, u64 n)
{
    auto p = dst;
    asm volatile("rep movsb" : "+D"(p), "+S"(src), "+c"(n)::"memory");
    return dst;
}
template <class T> T &at(u64 address)
{
    return *reinterpret_cast<T *>(address);
}
[[noreturn]] void stop(u32 status)
{
    asm volatile("outl %%eax,$0xe9; ud2" ::"a"(status) : "memory");
    __builtin_unreachable();
}
void check(bool ok, u32 code)
{
    if (!ok)
        stop(code);
}
struct Descriptor
{
    u64 address;
    u32 size;
    u16 flags, next;
};
void read(u64 sector, u32 dst, u32 bytes)
{
    auto q = reinterpret_cast<Descriptor *>(base + 4096);
    at<u64>(base) = 0;
    at<u64>(base + 8) = sector;
    at<u8>(base + 16) = 0xff;
    q[0] = {base, 16, 1, 1};
    q[1] = {dst, bytes, 3, 2};
    q[2] = {base + 16, 1, 2, 0};
    auto &seq = at<u16>(base + 6146);
    at<u16>(base + 6148 + (seq % 128) * 2) = 0;
    ++seq;
    asm volatile("outw %%ax,%%dx" ::"a"(0), "d"(0xc010) : "memory");
    check(at<u16>(base + 8194) == seq && !at<u8>(base + 16), 1);
}
#include "recovery_index.hpp"
extern "C" [[noreturn]] void start(u64 sectors)
{
    Entry files[count]{};
    locateRecovery(sectors, files);
    for (u32 j = 0; j < count; ++j)
    {
        const auto &file = files[j];
        u32 done = 0;
        for (u32 k = 0; k < file.used; k++)
        {
            auto run = file.runs[k];
            check(run.lcn < sectors / 8 && run.clusters <= sectors / 8 - run.lcn, 6);
            auto remaining = run.clusters * 4096;
            auto sector = run.lcn * 8;
            while (remaining && done < file.bytes)
            {
                auto bytes = file.bytes - done;
                if (bytes > remaining)
                    bytes = remaining;
                if (bytes > 4194304)
                    bytes = 4194304;
                read(sector, base + offsets[j] + done, u32(bytes));
                done += u32(bytes);
                sector += bytes / 512;
                remaining -= bytes;
            }
        }
        check(done == file.bytes, 6);
        at<u64>(base + 24 + j * 24) = file.bytes;
        at<u64>(base + 32 + j * 24) = file.ref & 0xffffffffffffULL;
        at<u64>(base + 40 + j * 24) = file.used;
    }
    stop(0);
}
asm(".section .entry,\"ax\"\n.global _start\n_start:\nmov $0x10000,%esp\ncall start\nud2\n.text");
