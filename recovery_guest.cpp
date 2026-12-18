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
u64 le(const u8 *p, u32 n)
{
    u64 r = 0;
    for (u32 i = 0; i < n; i++)
        r |= u64(p[i]) << (8 * i);
    return r;
}
struct Entry
{
    u64 parent, ref, clusters, bytes;
    struct Run
    {
        u64 lcn, clusters;
    } runs[8];
    u32 used;
    u32 kind;
};
bool name(const u8 *p, u32 len, const char *s)
{
    for (u32 i = 0; i < len; i++)
        if (!s[i] || p[i * 2] != s[i] || p[i * 2 + 1])
            return false;
    return !s[len];
}
// Strict subset for the local image builder. Support up to eight non-sparse runs for each payload.
Entry record(u64 mft, u32 id)
{
    read(mft + id * 2, scratch, 1024);
    auto p = reinterpret_cast<u8 *>(scratch);
    Entry e{};
    if (!(p[22] & 1))
        return e;
    check(le(p, 4) == 0x454c4946 && le(p + 6, 2) == 3, 3);
    auto usa = le(p + 4, 2);
    check(usa >= 42 && usa <= 504 && le(p + usa, 2) == le(p + 510, 2) && le(p + usa, 2) == le(p + 1022, 2), 3);
    for (u32 i = 0; i < 2; i++)
        for (u32 j = 0; j < 2; j++)
            p[510 + 512 * i + j] = p[usa + 2 + i * 2 + j];
    e.ref = (le(p + 16, 2) << 48) | id;
    auto pos = le(p + 20, 2);
    auto end = le(p + 24, 4);
    check(pos >= 42 && end <= 1024, 3);
    const u8 *data = nullptr;
    u32 size = 0;
    for (;;)
    {
        check(pos + 4 <= end, 3);
        auto a = p + pos;
        auto t = le(a, 4);
        if (t == 0xffffffff)
            break;
        check(pos + 24 <= end, 3);
        auto n = le(a + 4, 4);
        check(n >= 24 && n <= end - pos, 3);
        if (t == 0x30 && !a[8])
        {
            auto off = le(a + 20, 2), len = le(a + 16, 4);
            check(off >= 24 && off + len <= n && len >= 66, 3);
            auto v = a + off;
            check(66 + 2 * v[64] <= len, 3);
            u32 k = 0;
            if ((p[22] & 2) && name(v + 66, v[64], "$SystemUpdate"))
                k = 1;
            if (!(p[22] & 2) && name(v + 66, v[64], "updater.xvd"))
                k = 2;
            if (!(p[22] & 2) && name(v + 66, v[64], "ScarlettHost.xvd"))
                k = 3;
            if (!(p[22] & 2) && name(v + 66, v[64], "system.xvd"))
                k = 4;
            if (k)
            {
                e.kind = k;
                e.parent = le(v, 8);
            }
        }
        if (t == 0x80 && !a[9])
        {
            data = a;
            size = n;
        }
        pos += n;
    }
    if (id && e.kind < 2)
        return e;
    check(data && size >= 66 && data[8] == 1 && !le(data + 12, 2) && !le(data + 16, 8), 4);
    auto off = le(data + 32, 2);
    check(off >= 64 && off + 2 <= size, 4);
    long long lcn = 0;
    while (off < size && data[off])
    {
        auto r = data + off;
        unsigned a = r[0] & 15, b = r[0] >> 4;
        check(e.used < 8 && a && b && a <= 4 && b <= 4 && off + 1 + a + b < size, 4);
        auto length = le(r + 1, a);
        auto delta = static_cast<long long>(le(r + 1 + a, b));
        if (r[a + b] & 128)
            delta -= 1LL << (8 * b);
        lcn += delta;
        check(lcn > 0 && length, 4);
        e.runs[e.used++] = {u64(lcn), length};
        e.clusters += length;
        off += 1 + a + b;
    }
    check(off < size && !data[off] && e.used, 4);
    e.bytes = le(data + 48, 8);
    check(e.bytes && e.bytes <= e.clusters * 4096 && le(data + 56, 8) == e.bytes && e.clusters == le(data + 24, 8) + 1,
          4);
    return e;
}
extern "C" [[noreturn]] void start(u64 sectors)
{
    read(0, scratch, 512);
    auto p = reinterpret_cast<u8 *>(scratch);
    check(le(p + 3, 8) == 0x202020205346544eULL && le(p + 11, 2) == 512 && p[13] == 8 && p[64] == 246 &&
              le(p + 40, 8) == sectors - 1 && le(p + 510, 2) == 0xaa55,
          2);
    auto mft = le(p + 48, 8);
    check(mft && mft < sectors / 8, 2);
    auto table = record(mft * 8, 0);
    check(table.used == 1 && table.runs[0].lcn == mft && table.bytes % 1024 == 0 && table.bytes <= 512 * 1024 &&
              table.clusters <= sectors / 8 - mft,
          4);
    u64 dir = 0;
    Entry files[count]{};
    for (u32 i = 1; i < table.bytes / 1024; i++)
    {
        auto e = record(mft * 8, i);
        if (e.kind == 1 && (e.parent & 0xffffffffffffULL) == 5)
        {
            check(!dir, 5);
            dir = e.ref;
        }
        if (e.kind >= 2)
        {
            auto &slot = files[e.kind - 2];
            check(!slot.bytes, 5);
            slot = e;
        }
    }
    for (u32 j = 0; j < count; ++j)
    {
        const auto &file = files[j];
        check(dir && file.bytes && file.parent == dir, 5);
        check(file.bytes <= offsets[j + 1] - offsets[j] && file.bytes % 512 == 0, 6);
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
