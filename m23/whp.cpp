#define NOMINMAX
#include <mutex>
#include <atomic>
thread_local unsigned cpu = 0;
#include <windows.h>

#include <WinHvPlatform.h>

#include <WinHvEmulation.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace std;
static void setRepoRoot() {
  wchar_t exe[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (!n || n >= MAX_PATH)
    return;
  wstring dir(exe, n);
  for (int depth = 0; depth < 5; ++depth) {
    auto slash = dir.find_last_of(L"\\/");
    if (slash == wstring::npos)
      break;
    dir.resize(slash);
    wstring marker = dir + L"\\build\\m23\\fw.bin";
    if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) {
      SetCurrentDirectoryW(dir.c_str());
      return;
    }
  }
}
void verify(bool ok);
static void ensureInternalImage(bool smoke) {
  const wchar_t *path =
      smoke ? L"build/m23/test-ssd.img" : L"build/m23/internal.img";
  const UINT64 sectors = 1ull << 24, bytes = sectors * 512;
  WIN32_FILE_ATTRIBUTE_DATA attr{};
  if (GetFileAttributesExW(path, GetFileExInfoStandard, &attr)) {
    LARGE_INTEGER sz{};
    sz.LowPart = attr.nFileSizeLow;
    sz.HighPart = attr.nFileSizeHigh;
    verify(sz.QuadPart == LONGLONG(bytes));
    return;
  }
  HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                         CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  verify(f != INVALID_HANDLE_VALUE);
  DWORD n = 0;
  DeviceIoControl(f, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr);
  auto writeAt = [&](UINT64 off, const void *p, DWORD len) {
    LARGE_INTEGER pos{};
    pos.QuadPart = off;
    DWORD done = 0;
    verify(SetFilePointerEx(f, pos, nullptr, FILE_BEGIN) &&
           WriteFile(f, p, len, &done, nullptr) && done == len);
  };
  LARGE_INTEGER last{};
  last.QuadPart = bytes - 1;
  verify(SetFilePointerEx(f, last, nullptr, FILE_BEGIN));
  BYTE zero = 0;
  verify(WriteFile(f, &zero, 1, &n, nullptr) && n == 1);
  BYTE mbr[512]{};
  memcpy(mbr + 440, "XS23", 4);
  mbr[447] = 0x20;
  mbr[448] = 0x21;
  mbr[450] = 12;
  mbr[451] = 0xfe;
  mbr[452] = 0xff;
  mbr[453] = 0xff;
  UINT32 start = 2048, count = UINT32(sectors - 2048);
  memcpy(mbr + 454, &start, 4);
  memcpy(mbr + 458, &count, 4);
  mbr[510] = 0x55;
  mbr[511] = 0xaa;
  writeAt(0, mbr, 512);
  BYTE boot[512]{};
  const BYTE bootHead[] = {0xeb, 0x58, 0x90, 'M', 'S', 'W', 'I',
                           'N',  '4',  '.',  '1'};
  memcpy(boot, bootHead, sizeof bootHead);
  auto put16 = [&](size_t off, UINT16 v) { memcpy(boot + off, &v, 2); };
  auto put32 = [&](size_t off, UINT32 v) { memcpy(boot + off, &v, 4); };
  put16(11, 512);
  boot[13] = 8;
  put16(14, 32);
  boot[16] = 2;
  put16(17, 0);
  put16(19, 0);
  boot[21] = 248;
  put16(22, 0);
  put16(24, 63);
  put16(26, 255);
  put32(28, 2048);
  put32(32, UINT32(sectors - 2048));
  put16(36, 16384);
  put16(38, 0);
  put16(40, 0);
  boot[42] = 2;
  boot[43] = 1;
  boot[44] = 6;
  memcpy(boot + 64, "\x80\x00\x29" "XS23XSXSSD     FAT32   ", 26);
  boot[510] = 0x55;
  boot[511] = 0xaa;
  BYTE fsinfo[512]{};
  memcpy(fsinfo, "RRaA", 4);
  memcpy(fsinfo + 484, "rrAa", 4);
  memset(fsinfo + 488, 0xff, 8);
  fsinfo[510] = 0x55;
  fsinfo[511] = 0xaa;
  BYTE fat[512]{};
  const UINT32 f0 = 0x0ffffff8, f1 = 0x0fffffff;
  memcpy(fat, &f0, 4);
  memcpy(fat + 4, &f1, 4);
  memcpy(fat + 8, &f1, 4);
  BYTE vol[512]{};
  memcpy(vol, "XSXSSD     ", 11);
  vol[11] = 8;
  for (UINT64 base : {2048ull, 2054ull}) {
    writeAt(base * 512, boot, 512);
    writeAt((base + 1) * 512, fsinfo, 512);
  }
  for (UINT64 lba : {2080ull, 2080ull + 16384ull})
    writeAt(lba * 512, fat, 512);
  writeAt((2080ull + 32768ull) * 512, vol, 512);
  FlushFileBuffers(f);
  CloseHandle(f);
}
void verify(bool ok) {
  if (!ok)
    throw HRESULT(E_FAIL);
}
#include "../virtio.hpp"
void check(HRESULT h) {
  if (FAILED(h))
    throw h;
}
constexpr unsigned ramSize = 1536u << 20, flash = 4 << 20;
// Eight-vCPU PC profile. HPET comparator 0 in legacy mode drives IOAPIC pin 2.
#include "ahci.hpp"
struct TimerChip {
  UINT64 hp[512] = {0x8086a201ull | (10000000ull << 32)};
  unsigned index = 0, regs[256] = {0, 0x170011};
  LARGE_INTEGER origin{}, freq{};
  UINT64 base = 0;
  bool armed = false;
  UINT64 sent = 0;
  TimerChip() { QueryPerformanceFrequency(&freq); }
  UINT64 ticks() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return base + ((hp[2] & 1) ? UINT64(double(t.QuadPart - origin.QuadPart) *
                                        1e8 / freq.QuadPart)
                               : 0);
  }
  void poll(WHV_PARTITION_HANDLE vm) {
    if (!armed || !(hp[2] & 1) || !(hp[32] & 4) || INT32(ticks() - hp[33]) < 0)
      return;
    auto route = regs[0x14];
    if (route & 65536 || (route & 255) < 16)
      return;
    WHV_INTERRUPT_CONTROL irq{};
    irq.Vector = route & 255;
    irq.Destination = regs[0x15] >> 24;
    irq.DestinationMode = (route >> 11) & 1;
    check(WHvRequestInterrupt(vm, &irq, sizeof irq));
    ++sent;
    armed = false;
  }
} chip;
#include "input.hpp"
struct PC {
  VirtioBlock disk;
  unsigned bar{}, reg{}, vbe[16] = {0xb0c5, 0, 0, 32, 0, 0, 0, 0, 0, 0, 256};
  unsigned addr{}, sel{}, idx{}, pos{};
  BYTE rtc[128]{}, pci[32][256]{};
  vector<BYTE> files[256];
  void refreshClock() {
    SYSTEMTIME t;
    GetSystemTime(&t);
    auto bcd = [](int i) { return BYTE(i / 10 * 16 + i % 10); };
    rtc[0] = bcd(t.wSecond);
    rtc[2] = bcd(t.wMinute);
    rtc[4] = bcd(t.wHour);
    rtc[6] = t.wDayOfWeek + 1;
    rtc[7] = bcd(t.wDay);
    rtc[8] = bcd(t.wMonth);
    rtc[9] = bcd(t.wYear % 100);
    rtc[0x32] = 0x20;
  }
  PC() {
    ifstream fw("build/m23/fw.bin", ios::binary);
    files[25].resize(4 + 6 * 64);
    verify(fw.read((char *)files[25].data(), files[25].size()).good() &&
           files[25][3] == 6);
    for (int i = 0; i < 6; i++) {
      unsigned len = 0;
      memcpy(&len, files[25].data() + 4 + i * 64, 4);
      len = _byteswap_ulong(len);
      verify(len <= 262144);
      files[32 + i].resize(len);
      verify(fw.read((char *)files[32 + i].data(), len).good());
    }
    refreshClock();
    rtc[0xb] = 2;
    rtc[0xd] = 128;
    rtc[0x34] = 0;
    rtc[0x35] = 95;
    rtc[0x5f] = 7;
    rtc[0x30] = rtc[0x31] = 255;
    auto set = [&](int i, unsigned id, unsigned cls) {
      memcpy(pci[i], &id, 4);
      memcpy(pci[i] + 8, &cls, 4);
    };
    set(0, 0x12378086, 0x06000002);
    set(8, 0x70008086, 0x06010000);
    pci[8][14] = 128;
    set(24, 0x11111234, 0x03000002);
    set(11, 0x71138086, 0x06800003);
  }
  unsigned io(unsigned p, bool w, unsigned v, unsigned n) {
    if (w && (p == 0x21 || p == 0x20 || p == 0x43))
      printf(" PIC %x %x\n", p, v);

    if (p == 96 || p == 100)
      return input.io(p, w, v);
    if (p == 0x1ce) {
      if (w)
        reg = v;
      return reg;
    }
    if ((p == 0x1cf || p == 0x1d0) && reg < 16) {
      if (w)
        vbe[reg] = v;
      return vbe[reg];
    }
    if (p == 0x3da)
      return 0;
    if (p == 0x70) {
      if (w)
        idx = v & 127;
      return idx;
    }
    if (p == 0x71) {
      if (!w && idx <= 9 && !(rtc[11] & 128))
        refreshClock();
      if (w && idx != 13)
        rtc[idx] = BYTE(v);
      return rtc[idx];
    }
    if (p == 0xcf8) {
      if (w)
        addr = v;
      return addr;
    }
    if (p >= 0xcfc && p <= 0xcff) {
      unsigned d = (addr >> 8) & 65535, o = (addr & 252) + p - 0xcfc;
      if (!(addr >> 31) || o + n > 256)
        return ~0u;
      if (d == 32)
        return sata.pci(o, w, v, n);
      if (d == 16)
        return disk.pci(o, w, v);
      if (d == 24 && o == 16) {
        if (w)
          bar = v & 0xff000000;
        return bar | 8;
      }
      if (d != 24 && d != 0 && d != 8 && d != 11)
        return ~0u;
      if (w && (o >= 64 || o == 4))
        memcpy(pci[d] + o, &v, n);
      unsigned a = 0;
      memcpy(&a, pci[d] + o, n);
      return a;
    }
    if (p >= (disk.base & ~3u) && p - (disk.base & ~3u) < 64)
      return disk.access(p - (disk.base & ~3u), w, v);
    if (p == 0x510) {
      sel = v;
      pos = 0;
      return 0;
    }
    if (p == 0x511) {
      if (sel < 256 && !files[sel].empty())
        return pos < files[sel].size() ? files[sel][pos++] : 0;
      unsigned a = sel == 0                  ? 0x554d4551
                   : sel == 3                ? ramSize
                   : sel == 1                ? 1
                   : (sel == 5 || sel == 15) ? 8
                                             : 0;
      return pos++ < 4 ? a >> ((pos - 1) * 8) : 0;
    }
    if (p == 0x604)
      return 1;
    if (p == 0x600 || p == 0x602 || p == 0xb000 || p == 0xb002)
      return 0;
    if (p == 0xb008 || p == 0x608 || p == 0x408) {
      LARGE_INTEGER t, f;
      QueryPerformanceCounter(&t);
      QueryPerformanceFrequency(&f);
      return unsigned(UINT64(double(t.QuadPart) * 3579545 / f.QuadPart)) &
             0xffffff;
    }
    static BYTE com[8]{};
    if (p == 0x3fd)
      return 0x60;
    if (p > 0x3f8 && p <= 0x3ff) {
      if (w)
        com[p & 7] = BYTE(v);
      return com[p & 7];
    }
    if ((p == 0x402 || p == 0x3f8 || p == 0xe9) && w)
      putchar(BYTE(v));
    if (p == 0x61)
      return (GetTickCount64() & 1) << 4;
    return ~0u;
  }
};
int main(int argc, char **argv) try {
  setRepoRoot();
  setvbuf(stdout, nullptr, _IONBF, 0);
  const bool smoke = argc == 2 && string_view(argv[1]) == "--smoke";
  const bool autoDetect = smoke || argc == 1;
  ensureInternalImage(smoke);
  PC pc;
  auto alloc = [](unsigned bytes) {
    auto m = (BYTE *)VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE,
                                  PAGE_READWRITE);
    verify(m);
    return m;
  };
  auto mem = alloc(ramSize), rom = alloc(flash);
  sata.open(mem, smoke);
  ifstream fd("build/m22/edk/usr/share/OVMF/OVMF.fd", ios::binary);
  verify(fd.read((char *)rom, flash).good() && fd.peek() == EOF);
  HANDLE h = CreateFileW(L"build/pe/sata.img", GENERIC_READ, FILE_SHARE_READ,
                         nullptr, OPEN_EXISTING, 0, nullptr);
  LARGE_INTEGER size;
  verify(GetFileSizeEx(h, &size));
  pc.disk.attachReadOnly(h, mem, 0, ramSize, size.QuadPart, ramSize);
  CloseHandle(h);
  WHV_PARTITION_HANDLE vm;
  check(WHvCreatePartition(&vm));
  UINT32 count = 8;
  check(WHvSetPartitionProperty(vm, WHvPartitionPropertyCodeProcessorCount,
                                &count, 4));
  WHV_X64_LOCAL_APIC_EMULATION_MODE mode = WHvX64LocalApicEmulationModeXApic;
  check(WHvSetPartitionProperty(
      vm, WHvPartitionPropertyCodeLocalApicEmulationMode, &mode, sizeof mode));
  check(WHvSetupPartition(vm));
  auto map = [&](BYTE *m, UINT64 g, unsigned s) {
    check(WHvMapGpaRange(vm, m, g, s, WHV_MAP_GPA_RANGE_FLAGS(7)));
  };
  // WHP starts at the low F000:FFF0 alias. Keep firmware writes private to the
  // VM.
  memcpy(mem + 0xf0000, rom + flash - 65536, 65536);
  auto absent = alloc(65536);
  memset(absent, 255, 65536);
  map(absent, 0xfed40000, 65536);
  map(mem, 0, ramSize);
  map(rom, 0u - flash, flash);
  for (unsigned i = 0; i < count; i++) {
    check(WHvCreateVirtualProcessor(vm, i, 0));
    if (i) {
      WHV_INTERRUPT_CONTROL irq{};
      irq.Type = WHvX64InterruptTypeInit;
      irq.Destination = i;
      check(WHvRequestInterrupt(vm, &irq, sizeof irq));
    }
  }
  WHV_REGISTER_NAME reset[] = {WHvX64RegisterCs, WHvX64RegisterRip,
                               WHvX64RegisterRflags, WHvX64RegisterCr0};
  WHV_REGISTER_VALUE initial[4]{};
  check(WHvGetVirtualProcessorRegisters(vm, 0, reset, 4, initial));
  printf("cs %llx attr %x rip %llx flags %llx cr0 %llx\n",
         initial[0].Segment.Base, initial[0].Segment.Attributes,
         initial[1].Reg64, initial[2].Reg64, initial[3].Reg64);

  WHV_EMULATOR_CALLBACKS cb{sizeof(cb)};
  cb.WHvEmulatorIoPortCallback =
      [](void *, WHV_EMULATOR_IO_ACCESS_INFO *) -> HRESULT { return E_FAIL; };
  cb.WHvEmulatorMemoryCallback =
      [](void *, WHV_EMULATOR_MEMORY_ACCESS_INFO *a) -> HRESULT {
    if (sata.bar && a->GpaAddress - sata.bar < 4096) {
      sata.access(a);
      return S_OK;
    }
    if ((a->GpaAddress >> 12) == 0xfed00) {
      auto &hp = chip.hp;
      auto &origin = chip.origin;
      LARGE_INTEGER now, f;
      QueryPerformanceCounter(&now);
      QueryPerformanceFrequency(&f);
      auto off = a->GpaAddress & 4095;
      if (off + a->AccessSize > 4096)
        return E_FAIL;
      auto ptr = (BYTE *)hp + off;
      if (a->Direction) {
        memcpy(ptr, a->Data, a->AccessSize);
        if (off == 264)
          chip.armed = true;
        if (off == 240) {
          chip.base = hp[30];
          origin = now;
        }
        if (off == 16 && origin.QuadPart == 0)
          origin = now;
      } else {
        if (hp[2] & 1)
          hp[30] = chip.ticks();
        memcpy(a->Data, ptr, a->AccessSize);
      }
      return S_OK;
    }
    auto &index = chip.index;
    auto &regs = chip.regs;
    if (a->AccessSize != 4 ||
        (a->GpaAddress != 0xfec00000 && a->GpaAddress != 0xfec00010))
      return E_FAIL;
    auto &r = a->GpaAddress == 0xfec00000 ? index : regs[index & 255];
    if (!a->Direction)
      memcpy(a->Data, &r, 4);
    else if (&r != regs + 1)
      memcpy(&r, a->Data, 4);
    return S_OK;
  };
  cb.WHvEmulatorGetVirtualProcessorRegisters =
      [](void *c, const WHV_REGISTER_NAME *n, UINT32 k, WHV_REGISTER_VALUE *v) {
        return WHvGetVirtualProcessorRegisters((WHV_PARTITION_HANDLE)c, cpu, n,
                                               k, v);
      };
  cb.WHvEmulatorSetVirtualProcessorRegisters =
      [](void *c, const WHV_REGISTER_NAME *n, UINT32 k,
         const WHV_REGISTER_VALUE *v) {
        return WHvSetVirtualProcessorRegisters((WHV_PARTITION_HANDLE)c, cpu, n,
                                               k, v);
      };
  cb.WHvEmulatorTranslateGvaPage =
      [](void *c, UINT64 g, WHV_TRANSLATE_GVA_FLAGS f,
         WHV_TRANSLATE_GVA_RESULT_CODE *r, UINT64 *p) {
        WHV_TRANSLATE_GVA_RESULT t{};
        auto hr = WHvTranslateGva((WHV_PARTITION_HANDLE)c, cpu, g, f, &t, p);
        *r = t.ResultCode;
        return hr;
      };
  WHV_EMULATOR_HANDLE emu;
  check(WHvEmulatorCreateEmulator(&cb, &emu));
  jthread timer([&](stop_token st) {
    while (!st.stop_requested()) {
      Sleep(1);
      for (unsigned i = 0; i < count; i++)
        WHvCancelRunVirtualProcessor(vm, i, 0);
    }
  });
  HANDLE section =
      CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                         16 << 20, smoke ? nullptr : L"Local\\XSX_M23_FRAME");
  verify(section && (smoke || GetLastError() != ERROR_ALREADY_EXISTS));
  auto fb = (BYTE *)MapViewOfFile(section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
  verify(fb);
  unsigned mapped = 0;
  auto start = GetTickCount64(), last = start;
  unsigned long long exits = 0;
  mutex bus;
  atomic<bool> done = false;
  atomic<bool> timeoutReported = false;
  unsigned kernelMask = 0;
  UINT64 ips[8]{};
  auto run = [&](unsigned id) -> int {
    cpu = id;
    unsigned port = 0;
    WHV_RUN_VP_EXIT_CONTEXT x{};
    if (!cpu)
      printf("WHP ready | 8 vCPU | 1536 MiB | xAPIC | OVMF 4 MiB | WinPE %lld "
             "bytes RO\n",
             size.QuadPart);
    while (!done) {
      check(WHvRunVirtualProcessor(vm, cpu, &x, sizeof x));
      lock_guard lock(bus);
      ips[cpu] = x.VpContext.Rip;
      if (ips[cpu] >> 63)
        kernelMask |= 1u << cpu;
      input.poll(vm);
      chip.poll(vm);
      sata.poll(vm);
      ++exits;
      auto now = GetTickCount64();
      if ((autoDetect || atoi(argv[1]) > 0) &&
          now - start > 1000ull * (autoDetect ? 75 : atoi(argv[1]))) {
        if (!timeoutReported.exchange(true))
          puts("Timeout");
        return 2;
      }
      if (x.ExitReason == WHvRunVpExitReasonMemoryAccess &&
          ((sata.bar && x.MemoryAccess.Gpa - sata.bar < 4096) ||
           x.MemoryAccess.Gpa >> 12 == 0xfec00 ||
           x.MemoryAccess.Gpa >> 12 == 0xfed00)) {
        WHV_EMULATOR_STATUS s{};
        check(WHvEmulatorTryMmioEmulation(emu, vm, &x.VpContext,
                                          &x.MemoryAccess, &s));
        verify(s.EmulationSuccessful);
        continue;
      }

      if ((!cpu && now - last >= 250) ||
          x.ExitReason != WHvRunVpExitReasonX64IoPortAccess &&
              x.ExitReason != WHvRunVpExitReasonCanceled) {
        printf(
            "\n%llu ms  CS:RIP %04x:%llx  exit %x  exits %llu  IO %x  PCI %x  "
            "disk reads %u\n",
            now - start, x.VpContext.Cs.Selector, x.VpContext.Rip, x.ExitReason,
            exits, port, pc.addr, pc.disk.reads);
        UINT32 lapic[1024]{};
        check(WHvGetVirtualProcessorInterruptControllerState2(
            vm, 0, lapic, sizeof lapic, nullptr));
        printf("APIC %x %x %x %x\n", lapic[0xf0 / 4], lapic[0x320 / 4],
               lapic[0x380 / 4], lapic[0x390 / 4]);
        printf("VGA %x %ux%u %u\n", pc.bar, pc.vbe[1], pc.vbe[2], pc.vbe[3]);
        printf("PS2 %x %x %x %llu %d %zu\n", input.mode, chip.regs[18],
               chip.regs[40], input.delivered, input.stream,
               input.queue.size());
        printf("SATA %x %u %u %u %x %x\n", sata.bar, sata.reads[0],
               sata.writes[0], sata.reads[1], sata.config[82], sata.config[88]);
        printf("CPU %02x ", kernelMask);
        for (auto ip : ips)
          printf("%llx ", ip);
        puts("");
        printf("IRQ %llu\n", chip.sent);
        last = now;
        // Smoke test the desktop palette and window geometry, not the console
        // text.
        if (autoDetect && kernelMask == 255 && input.stream && sata.reads[0] &&
            sata.reads[1] && (sata.config[82] & 1) && mapped &&
            pc.vbe[1] == 1280 && pc.vbe[2] == 800 && pc.disk.reads &&
            chip.sent && x.VpContext.Rip >> 63) {
          auto pixel = [&](int x, int y) {
            return ((UINT32 *)fb)[1280 * y + x] & 0xffffff;
          };
          unsigned blue = 0, dark = 0;
          for (int y = 0; y < 800; y += 10)
            for (int x = 0; x < 1280; x += 10) {
              auto rgb = pixel(x, y);
              if ((rgb & 255) > 120 && (rgb >> 16) < 65 &&
                  ((rgb >> 8) & 255) > 75)
                ++blue;
              if (x > 100 && x < 900 && y > 150 && y < 500 && rgb < 0x202020)
                ++dark;
            }
          if (blue > 3000 && dark > 2100) {
            puts("WinPE desktop framebuffer detected");
            return 0;
          }
        }
      }

      if (x.ExitReason == WHvRunVpExitReasonCanceled)
        continue;
      if (x.ExitReason == WHvRunVpExitReasonMemoryAccess && pc.bar >= ramSize &&
          pc.bar < 0xf0000000 && x.MemoryAccess.Gpa - pc.bar < (16 << 20) &&
          !mapped) {
        map(fb, pc.bar, 16 << 20);
        mapped = pc.bar;
        continue;
      }
      if (x.ExitReason == WHvRunVpExitReasonMemoryAccess)
        printf("GPA %llx\n", x.MemoryAccess.Gpa);
      if (x.ExitReason != WHvRunVpExitReasonX64IoPortAccess)
        return 3;
      auto &a = x.IoPortAccess;
      auto info = a.AccessInfo;
      port = a.PortNumber;
      if (info.StringOp) {
        verify(!info.IsWrite && port == 0x511 && info.AccessSize == 1 &&
               !(x.VpContext.Rflags & 1024));
        UINT64 len = info.RepPrefix ? a.Rcx : 1;
        verify(len <= 262144);
        for (UINT64 i = 0; i < len;) {
          WHV_TRANSLATE_GVA_RESULT result{};
          WHV_GUEST_PHYSICAL_ADDRESS g{};
          check(WHvTranslateGva(vm, cpu, a.Es.Base + a.Rdi + i,
                                WHvTranslateGvaFlagValidateWrite, &result, &g));
          verify(!result.ResultCode && g < ramSize);
          auto count = min<UINT64>(len - i, 4096 - (g & 4095));
          for (UINT64 j = 0; j < count; ++j)
            mem[g + j] = BYTE(pc.io(port, false, 0, 1));
          i += count;
        }
        WHV_REGISTER_NAME r[] = {WHvX64RegisterRip, WHvX64RegisterRdi,
                                 WHvX64RegisterRcx};
        WHV_REGISTER_VALUE b[3]{};
        b[0].Reg64 = x.VpContext.Rip + x.VpContext.InstructionLength;
        b[1].Reg64 = a.Rdi + len;
        check(WHvSetVirtualProcessorRegisters(vm, cpu, r,
                                              info.RepPrefix ? 3 : 2, b));
        continue;
      }

      unsigned n = info.AccessSize, mask = ~0u >> (32 - n * 8);
      if (port == 0x604 && info.IsWrite && (a.Rax & mask & 0x2000)) {
        verify(FlushFileBuffers(sata.files[0]));
        puts("ACPI sleep requested. SSD flushed.");
        return 0;
      }
      auto val = pc.io(port, info.IsWrite, unsigned(a.Rax) & mask, n);
      WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax};
      WHV_REGISTER_VALUE regs[2]{};
      regs[0].Reg64 = x.VpContext.Rip + x.VpContext.InstructionLength;
      regs[1].Reg64 = (n == 4 ? 0 : a.Rax & ~UINT64(mask)) | (val & mask);
      check(WHvSetVirtualProcessorRegisters(vm, cpu, names,
                                            info.IsWrite ? 1 : 2, regs));
    }
    return 0;
  };
  atomic<int> status = 0;
  vector<jthread> workers;
  for (unsigned i = 0; i < count; i++)
    workers.emplace_back([&, i] {
      try {
        int ret = run(i);
        if (ret)
          status = ret;
      } catch (HRESULT hr) {
        printf("VP %u failure %lx\n", i, hr);
        status = 1;
      }
      done = true;
    });
  workers.clear();
  return status;
} catch (HRESULT hr) {
  printf("Failure %08lx\n", hr);
  return 1;
}
