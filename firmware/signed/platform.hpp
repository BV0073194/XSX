// SPDX-License-Identifier: 0BSD
// The Q35 profile puts RAM, APIC, and the framebuffer below 4 GiB.
#include "../../recovery_layout.hpp"
using namespace stage_layout;
extern "C" void *memset(void *dst, int value, u64 n) {
  auto p = dst;
  asm volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(value) : "memory");
  return dst;
}
extern "C" void *memcpy(void *dst, const void *src, u64 n) {
  auto p = dst;
  asm volatile("rep movsb" : "+D"(p), "+S"(src), "+c"(n)::"memory");
  return dst;
}
static int left, top;
constexpr u32 mint = 0x72ebc7, white = 0xf2f8ff, muted = 0xa0bbd7;
void message(int y, const char *s, u32 c = mint) {
  logline(s);
  draw(left + 44, top + y, s, 2, c);
}
void check(bool ok, u32 code) {
  if (ok)
    return;
  char msg[] = "STOP   ERROR 00";
  hex(msg + 13, code, 2);
  message(526, msg, 0xff8467);
  stop(2);
}
static u64 freePage, freeEnd;
u64 page() {
  check(freePage + 4096 <= freeEnd, 0x10);
  auto addr = freePage;
  freePage += 4096;
  memset((void *)addr, 0, 4096);
  return addr;
}
u64 paging(u64 size, u64 step) {
  check(step >= 40, 0x11);
  for (u64 i = 0; i + step <= size; i += step) {
    auto d = (u64 *)(memoryMap + i);
    if (u32(d[0]) == 7 && d[1] >= 0x100000 && d[3] >= 64 && d[1] < 0x40000000) {
      freePage = d[1];
      freeEnd = freePage + 64 * 4096;
      break;
    }
  }
  auto root = (u64 *)page();
  auto pdpt = (u64 *)page();
  root[0] = u64(pdpt) | 3;
  for (int i = 0; i < 4; i++) {
    auto pd = (u64 *)page();
    pdpt[i] = u64(pd) | 3;
    for (int j = 0; j < 512; j++)
      pd[j] = (u64(i * 512 + j) << 21) | (i ? 0x9b : 0x83);
  }
  asm volatile("mov %0,%%cr3" ::"r"(root) : "memory");
  return u64(root);
}
static u64 low = 0x9ffff;
static u8 *rsdp;
void prepare(Fn *svc, u64 *system) {
  check(!svc[2](1, 1, 1ULL, &low), 0x12);
  auto t = (u64 *)system[14];
  for (u64 i = 0; i < system[13]; i++, t += 3)
    if (t[0] == 0x11d3e4f18868e871ULL && t[1] == 0x81883cc7800022bcULL)
      rsdp = (u8 *)t[2];
}
static volatile u32 *lapic;
static volatile u32 *nv;
static u32 bell;
alignas(4096) static u8 scratch[4096];
void read(u64, u8 *, u32);
static u64 parents[512];
static char filenames[512][96];
void noteFile(u32 id, u64 parent, const u8 *name, u32 n) {
  if (id >= 512 || n >= 96)
    return;
  parents[id] = parent;
  for (u32 i = 0; i < n; i++) {
    auto c = name[2 * i];
    filenames[id][i] = c >= 32 && c < 127 ? c : 63;
  }
}
#define XSX_INDEX_NAMES
#include "../../recovery_index.hpp"
bool sumOK(u8 *p, u32 n) {
  u8 sum = 0;
  while (n--)
    sum += *p++;
  return sum == 0;
}
u32 tableLen(u8 *p) {
  u32 len = le(p + 4, 4);
  check(len >= 36 && len < 65536 && sumOK(p, len), 0x13);
  return len;
}
void acpi() {
  check(rsdp && sumOK(rsdp, 36), 0x14);
  auto xsdt = (u8 *)le(rsdp + 24, 8);
  auto len = tableLen(xsdt);
  u32 mask = 0;
  for (u32 i = 36; i + 8 <= len; i += 8) {
    auto p = (u8 *)le(xsdt + i, 8);
    if (le(p, 4) != 0x43495041)
      continue;
    auto n = tableLen(p);
    lapic = (volatile u32 *)le(p + 36, 4);
    for (u32 off = 44; off < n;) {
      auto r = p + off;
      check(off + 2 <= n && r[1] >= 2 && off + r[1] <= n, 0x15);
      if (!r[0] && r[1] >= 8 && (r[4] & 1)) {
        check(r[3] < 8, 0x16);
        mask |= 1u << r[3];
      }
      off += r[1];
    }
  }
  check(mask == 255 && u64(lapic) == 0xfee00000, 0x17);
}
// Copied to the reserved SIPI page. The GDT, far pointer and CR3 are patched
// into offsets 0x100..0x13f. APs enter long mode before reporting their ID.
extern "C" u8 apCode[], apLong[], apEnd[];
asm(R"(
.text
.code16
apCode:
 cli
 mov %cs,%ax
 mov %ax,%ds
 lgdtl 0x100
 mov $0x620,%eax
 mov %eax,%cr4
 movl 0x108,%eax
 mov %eax,%cr3
 mov $0xc0000080,%ecx
 rdmsr
 or $0x100,%eax
 wrmsr
 mov $0x80010033,%eax
 mov %eax,%cr0
 ljmpl *0x110
.code64
apLong:
 mov $16,%eax
 mov %ax,%ds
 mov %ax,%ss
 mov %ax,%es
 mov $1,%eax
 cpuid
 shr $24,%ebx
 cmp $7,%ebx
 ja 1f
 lea apLong(%rip),%rdi
 sub $(apLong-apCode),%rdi
 mov 0x140(%rdi,%rbx,8),%rsp
 mov %cr3,%rax
 mov %rax,0x180(%rdi,%rbx,8)
 lock btsl %ebx,0x120(%rdi)
2: pause
 cmpl $255,0x120(%rdi)
 jne 2b
 mov %ebx,%eax
 xor %edx,%edx
3: add %rax,%rdx
 add $8,%eax
 cmp $1048576,%eax
 jb 3b
 mov %rdx,0x200(%rdi,%rbx,8)
 lock btsl %ebx,0x124(%rdi)
1: hlt
 jmp 1b
apEnd:
)");
void delay(u32 ticks) {
  lapic[0x380 / 4] = ticks;
  for (u32 i = 0; i < 5000000; i++) {
    if (!lapic[0x390 / 4])
      return;
    asm volatile("pause");
  }
  check(false, 0x18);
}
void startCpus(u64 root) {
  auto p = (u8 *)low;
  check(low < 0x100000 && apEnd - apCode < 256, 0x19);
  memset(p, 0, 4096);
  memcpy(p, apCode, apEnd - apCode);
  *(u16 *)(p + 0x100) = 23;
  u32 gd = low + 0x128;
  memcpy(p + 0x102, &gd, 4);
  *(u32 *)(p + 0x108) = root;
  *(u32 *)(p + 0x110) = low + (apLong - apCode);
  *(u16 *)(p + 0x114) = 8;
  *(u64 *)(p + 0x130) = 0x00af9a000000ffffULL;
  *(u64 *)(p + 0x138) = 0x00cf92000000ffffULL;
  auto online = (volatile u32 *)(p + 0x120);
  check(lapic[8] == 0, 0x1a);
  *online = 1;
  for (int i = 1; i < 8; i++)
    ((u64 *)(p + 0x140))[i] = page() + 4096;
  lapic[0xf0 / 4] = 0x1ff;
  lapic[0x320 / 4] = 0x100ef;
  lapic[0x3e0 / 4] = 3;
  lapic[0x380 / 4] = 0x7fffffff;
  auto before = lapic[0x390 / 4];
  for (int i = 0; i < 1000; i++)
    asm volatile("pause");
  check(before && lapic[0x390 / 4] < before, 0x1b);
  lapic[0x300 / 4] = 0xc4500;
  delay(700000);
  for (int i = 0; i < 2 && *online != 255; i++) {
    lapic[0x300 / 4] = 0xc4600 | (low >> 12);
    delay(20000);
  }
  for (int i = 0; i < 200 && *online != 255; i++)
    delay(62500);
  check(*online == 255, 0x1c);
  // Each processor sums a disjoint stride of the same range.
  auto done = (volatile u32 *)(p + 0x124);
  volatile u64 sum = 0;
  for (u64 i = 0; i < 1048576; i += 8)
    sum = sum + i;
  for (int i = 0; i < 200 && *done != 254; i++)
    delay(62500);
  check(*done == 254, 0x1d);
  for (int i = 1; i < 8; i++)
    sum = sum + ((volatile u64 *)(p + 0x200))[i];
  check(sum == 1048576ULL * 1048575 / 2, 0x1e);
  for (int i = 0; i < 8; i++) {
    check((*online & (1 << i)) &&
              (!i || ((volatile u64 *)(p + 0x180))[i] == root),
          0x20 + i);
    char label[] = "CPU 0";
    label[4] += i;
    logline(label);
    int x = left + 44 + 83 * i;
    rect(x, top + 186, 73, 46, 0x194549);
    draw(x + 8, top + 202, label, 2, mint);
    delay(4500000);
  }
  message(254, "8 OF 8 PROCESSORS ONLINE    PARALLEL SUM VERIFIED", white);
}
// PCI configuration mechanism 1 on Q35 bus zero.
void out(u16 port, u32 v) {
  asm volatile("outl %%eax,%%dx" ::"a"(v), "d"(port));
}
u32 config(u32 addr) {
  out(0xcf8, addr);
  u32 v;
  asm volatile("inl %%dx,%%eax" : "=a"(v) : "d"(u16(0xcfc)));
  return v;
}
void findController() {
  for (u32 i = 0; i < 256; i++) {
    auto addr = 0x80000000 | (i << 8);
    if (config(addr) == 0xffffffff || (config(addr + 8) >> 8) != 0x010802)
      continue;
    u32 bar = config(addr + 16);
    u64 phys = bar & ~15u;
    if (bar & 4)
      phys |= u64(config(addr + 20)) << 32;
    check(phys && !(bar & 1) && !(phys & 0x3fff), 0x30);
    auto command = config(addr + 4);
    out(0xcf8, addr + 4);
    out(0xcfc, (command & 65535) | 6);
    // Map the controller window uncached, including high 64-bit PCI BARs.
    if (phys >= 1ULL << 32) {
      u64 cr3;
      asm volatile("mov %%cr3,%0" : "=r"(cr3));
      auto root = (u64 *)cr3;
      auto index = phys >> 39;
      check(index < 256, 0x3a);
      if (!root[index])
        root[index] = page() | 3;
      auto pdpt = (u64 *)(root[index] & ~4095ULL);
      auto j = (phys >> 30) & 511;
      if (!pdpt[j])
        pdpt[j] = page() | 3;
      auto dir = (u64 *)(pdpt[j] & ~4095ULL);
      dir[(phys >> 21) & 511] = (phys & ~0x1fffffULL) | 0x9b;
      asm volatile("invlpg (%0)" ::"r"(phys) : "memory");
    }
    nv = (volatile u32 *)phys;
    return;
  }
  check(false, 0x31);
}
struct Queue {
  volatile u32 *sq, *cq;
  u32 tail, head, phase, id;
  void init(u32 index) {
    sq = (volatile u32 *)page();
    cq = (volatile u32 *)page();
    tail = head = 0;
    phase = 1;
    id = index;
  }
  void submit(u32 op, u32 ns, u64 data, u32 a = 0, u32 b = 0, u32 c = 0) {
    auto cmd = sq + 16 * tail;
    for (int i = 0; i < 16; i++)
      cmd[i] = 0;
    cmd[0] = op | (tail << 16);
    cmd[1] = ns;
    cmd[6] = data;
    cmd[7] = data >> 32;
    cmd[10] = a;
    cmd[11] = b;
    cmd[12] = c;
    asm volatile("mfence" ::: "memory");
    nv[1024 + 2 * id * bell] = (tail + 1) % 16;
    auto status = cq + 4 * head + 3;
    for (int i = 0; i < 10000000 && ((*status >> 16) & 1) != phase; i++)
      asm volatile("pause");
    u32 v = *status;
    check(((v >> 16) & 1) == phase && !(v >> 17) && (v & 65535) == tail,
          0x40 + op);
    if (++head == 16) {
      head = 0;
      phase ^= 1;
    }
    tail = (tail + 1) % 16;
    nv[1024 + (2 * id + 1) * bell] = head;
    asm volatile("lfence" ::: "memory");
  }
} admin, io;
void ready(u32 value) {
  for (int i = 0; i < 10000000; i++) {
    if ((nv[7] & 1) == value)
      return;
    asm volatile("pause");
  }
  check(false, 0x32);
}
u64 sectorCount, volumeStart;
u32 reads;
void initDisk() {
  findController();
  bell = 1u << (nv[1] & 15);
  check((nv[0] & 65535) >= 15 && bell <= 16, 0x33);
  nv[5] = 0;
  ready(0);
  admin.init(0);
  io.init(1);
  nv[9] = 0x000f000f;
  nv[10] = u64(admin.sq);
  nv[11] = 0;
  nv[12] = u64(admin.cq);
  nv[13] = 0;
  nv[5] = 0x460001;
  ready(1);
  admin.submit(6, 1, u64(scratch));
  sectorCount = le(scratch, 8);
#ifdef SSD
  check(sectorCount == 1953125000ULL &&
            scratch[130 + 4 * (scratch[26] & 15)] == 9,
        0x34);
#else
  check((sectorCount == 16777216 || sectorCount == 16779264) &&
            scratch[130 + 4 * (scratch[26] & 15)] == 9,
        0x34);
#endif
  admin.submit(5, 0, u64(io.cq), 0xf0001, 1);
  admin.submit(1, 0, u64(io.sq), 0xf0001, 0x10001);
#ifndef SSD
  if (sectorCount == 16779264) {
    read(0, scratch, 512);
    check(le(scratch + 510, 2) == 0xaa55 && scratch[450] == 7 &&
              le(scratch + 454, 4) == 2048 && le(scratch + 458, 4) == 16777216,
          0x3b);
    volumeStart = 2048;
    sectorCount -= volumeStart;
  }
  message(304, "NVME    8192 MIB    READ TEST    512 BYTE SECTORS", white);
#endif
}
void read(u64 sector, u8 *dst, u32 len) {
  check(dst == scratch && len && len <= 4096 && !(len % 512) &&
            sector < sectorCount && len / 512 <= sectorCount - sector,
        0x35);
  sector += volumeStart;
  io.submit(2, 1, u64(dst), sector, sector >> 32, len / 512 - 1);
  reads++;
}
[[noreturn]] void mediaProbe() {
  Entry files[count]{};
  locateRecovery(sectorCount, files);
  unsigned total = 0;
  for (int i = 0; i < 512; i++)
    if (parents[i] == files[0].parent) {
      logline(filenames[i]);
      total++;
    }
  char summary[] = "NTFS    SYSTEMUPDATE    0000 XVD FILES";
  number(summary + 24, total);
  message(340, summary, muted);
  const char *labels[] = {"UPDATER XVD", "SCARLETTHOST XVD", "SYSTEM XVD"};
  for (u32 i = 0; i < count; i++) {
    auto &f = files[i];
    check(f.bytes >= 4096, 0x36);
    for (u32 k = 0; k < f.used; k++) {
      auto r = f.runs[k];
      check(r.lcn < sectorCount / 8 && r.clusters <= sectorCount / 8 - r.lcn,
            0x37);
    }
    read(f.runs[0].lcn * 8, scratch, 4096);
    auto h = scratch + 512;
    for (int j = 0; j < 8; j++)
      check(h[j] == "msft-xvd"[j], 0x38);
    check(le(h + 8, 4) == 1 && le(h + 12, 4) == 3, 0x39);
    int y = 378 + 34 * i;
    message(y, labels[i], white);
    char size[] = "0000000 KIB";
    auto kib = f.bytes / 1024;
    for (int j = 6; j >= 0; j--) {
      size[j] = kib ? '0' + kib % 10 : ' ';
      kib /= 10;
    }
    draw(left + 326, top + y, size, 2, muted);
    draw(left + 545, top + y, "V3 HEADER OK", 2, mint);
    logline(size);
    delay(6500000);
  }
  char msg[] = "0000 NVME READS    RECOVERY CHECK COMPLETE";
  number(msg, reads);
  message(496, msg);
  message(532, "DEVELOPMENT KERNEL    NO XBOX CODE EXECUTED", muted);
  logline("XSX PASS");
  for (;;)
    asm volatile("hlt");
}
