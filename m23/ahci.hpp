#pragma once
#include <unordered_map>
// Two SATA ports, single-command DMA/PIO, MSI, no NCQ. Each command is
// snapshotted and every guest range checked before touching host storage.
struct Ahci {
  unordered_map<unsigned, array<BYTE, 512>> overlay;
  BYTE *ram{};
  HANDLE files[2]{};
  unsigned sectors[2]{}, reads[2]{}, writes[2]{};
  BYTE config[256]{};
  UINT32 regs[1024]{}, bar{};
  bool pending = false;
  void open(BYTE *memory, bool smoke) {
    ram = memory;
    for (int i = 0; i < 2; i++) {
      files[i] = CreateFileW(i       ? L"build/recovery.ntfs"
                             : smoke ? L"build/m23/test-ssd.img"
                                     : L"build/m23/internal.img",
                             GENERIC_READ | (i ? 0 : GENERIC_WRITE),
                             i ? FILE_SHARE_READ : 0, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
      BY_HANDLE_FILE_INFORMATION info{};
      verify(GetFileInformationByHandle(files[i], &info) &&
             !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
             info.nNumberOfLinks == 1);
      LARGE_INTEGER sz{};
      verify(GetFileSizeEx(files[i], &sz) && sz.QuadPart == (8ll << 30));
      sectors[i] = unsigned(sz.QuadPart / 512) + (i ? 2048 : 0);
    }
    auto set = [&](int off, unsigned val) { memcpy(config + off, &val, 4); };
    set(0, 0x29228086);
    set(4, 0x100000);
    set(8, 0x01060102);
    set(44, 0x29228086);
    config[52] = 0x50;
    config[60] = 11;
    config[61] = 1;
    config[80] = 5;
    reset();
  }
  void reset() {
    memset(regs, 0, sizeof regs);
    regs[0] = 0x80001f01;
    regs[1] = 0x80000000;
    regs[3] = 3;
    regs[4] = 0x10300;
    for (unsigned i : {64u, 96u}) {
      regs[i + 8] = 0x50;
      regs[i + 9] = 0x101;
      regs[i + 10] = 0x123;
    }
  }
  unsigned pci(unsigned off, bool w, unsigned val, unsigned n) {
    if (w) {
      if (off == 36)
        bar = val & ~4095u;
      if (off == 4)
        config[4] = BYTE(val);
      if (off == 60)
        config[60] = BYTE(val);
      if (off >= 80 && off + n <= 92) {
        memcpy(config + off, &val, n);
        config[80] = 5;
        config[81] = 0;
        config[82] &= 1;
        config[83] = 0;
      }
    }
    memcpy(config + 36, &bar, 4);
    unsigned r = 0;
    memcpy(&r, config + off, n);
    return r;
  }
  BYTE *dma(UINT64 g, unsigned n) {
    verify(g < ramSize && n <= ramSize - g);
    return ram + g;
  }
  template <class T> T get(UINT64 g) {
    T v;
    memcpy(&v, dma(g, sizeof v), sizeof v);
    return v;
  }
  UINT64 addr(unsigned i) { return regs[i] | UINT64(regs[i + 1]) << 32; }
  void fis(unsigned i, unsigned type, unsigned status, unsigned count = 0) {
    BYTE f[20] = {BYTE(type),
                  0x40,
                  BYTE(status),
                  BYTE(status & 1 ? 4 : 0),
                  1,
                  0,
                  0,
                  0,
                  0,
                  0,
                  0,
                  0,
                  1};
    if (type == 0x5f) {
      f[1] = 0x60;
      f[15] = 0x50;
      memcpy(f + 16, &count, 2);
    }
    memcpy(dma(addr(i + 2) + (type == 0x5f ? 32 : 64), 20), f, 20);
    regs[i + 8] = status | (status & 1 ? 1024 : 0);
    regs[i + 4] |= type == 0x5f ? 2 : 1;
  }
  bool transfer(unsigned d, unsigned lba, vector<BYTE> &data, bool write) {
    if (d) {
      if (write) {
        if (overlay.size() + data.size() / 512 > 131072)
          return false;
        for (unsigned j = 0; j < data.size(); j += 512)
          memcpy(overlay[lba + j / 512].data(), data.data() + j, 512);
        return true;
      }
      if (!backingIO(d, lba, data, false))
        return false;
      for (unsigned j = 0; j < data.size(); j += 512) {
        auto it = overlay.find(lba + j / 512);
        if (it != overlay.end())
          memcpy(data.data() + j, it->second.data(), 512);
      }
      return true;
    }
    return backingIO(d, lba, data, write);
  }
  bool backingIO(unsigned d, unsigned lba, vector<BYTE> &data, bool write) {
    if (d && write)
      return false;
    unsigned start = 0;
    if (d && lba < 2048) {
      if (!lba) {
        memcpy(data.data() + 440, "XBR3", 4);
        data[450] = 7;
        unsigned a = 2048, b = sectors[1] - a;
        memcpy(data.data() + 454, &a, 4);
        memcpy(data.data() + 458, &b, 4);
        data[510] = 85;
        data[511] = 170;
      }
      start = min<unsigned>(unsigned(data.size()), (2048 - lba) * 512);
      lba += start / 512;
    }
    if (start == data.size())
      return true;
    LARGE_INTEGER pos{};
    pos.QuadPart = UINT64(lba - (d ? 2048 : 0)) * 512;
    DWORD n = DWORD(data.size() - start), done{};
    if (!SetFilePointerEx(files[d], pos, nullptr, FILE_BEGIN))
      return false;
    return (write
                ? WriteFile(files[d], data.data() + start, n, &done, nullptr)
                : ReadFile(files[d], data.data() + start, n, &done, nullptr)) &&
           done == n;
  }
  bool command(unsigned d, UINT64 h, bool &pio) {
    UINT64 t = get<UINT64>(h + 8);
    verify(t < ramSize);
    auto f = get<array<BYTE, 20>>(t);
    unsigned cmd = f[2];
    if (reads[d] < 6)
      printf("ATA%u %02x\n", d, cmd);
    bool wr = cmd == 0x35 || cmd == 0xca || cmd == 0x30 || cmd == 0x34;
    unsigned lba = f[4] | f[5] << 8 | f[6] << 16;
    unsigned count = f[12];
    if (cmd == 0xea || cmd == 0xe7)
      return d || FlushFileBuffers(files[d]);
    if (cmd == 0xef || cmd == 0x91 || cmd == 0xe5 || cmd == 0xc6)
      return true;
    pio = cmd == 0xec || cmd == 0x20 || cmd == 0x24;
    if (cmd == 0xec)
      count = 1;
    else {
      if (!wr && !pio && cmd != 0x25 && cmd != 0xc8)
        return false;
      if (cmd == 0x25 || cmd == 0x35 || cmd == 0x24 || cmd == 0x34) {
        if (f[9] || f[10] || f[8] > 1)
          return false;
        lba |= unsigned(f[8]) << 24;
        count |= f[13] << 8;
      } else {
        lba |= (f[7] & 15) << 24;
        if (!count)
          count = 256;
      }
      if (!count || count > 8192 || lba >= sectors[d] ||
          count > sectors[d] - lba)
        return false;
    }
    vector<BYTE> data(count * 512);
    if (cmd == 0xec) {
      UINT16 id[256]{};
      id[0] = 0x40;
      id[1] = 16383;
      id[3] = 16;
      id[6] = 63;
      auto str = [&](unsigned off, unsigned n, string s) {
        s.resize(n, ' ');
        for (unsigned j = 0; j < n; j++)
          ((BYTE *)id)[off * 2 + (j ^ 1)] = s[j];
      };
      str(10, 20, d ? "XSXRECOVERY23" : "XSXINTERNAL23");
      str(23, 8, "1.0");
      str(27, 40, d ? "XSX Xbox Recovery" : "XSX Internal SSD");
      id[49] = 0x300;
      id[53] = 7;
      id[63] = 0x407;
      id[64] = 3;
      id[76] = 6;
      id[80] = 0x1f0;
      id[83] = id[86] = 0x7400;
      id[84] = id[87] = 0x4000;
      id[88] = 0x203f;
      id[217] = 1;
      memcpy(id + 60, sectors + d, 4);
      memcpy(id + 100, sectors + d, 4);
      memcpy(data.data(), id, 512);
    } else if (!wr) {
      if (!transfer(d, lba, data, false))
        return false;
      ++reads[d];
    }
    unsigned total = 0, entries = get<UINT16>(h + 2);
    for (unsigned j = 0; j < entries && total < data.size(); j++) {
      UINT64 desc = t + 128 + j * 16;
      unsigned n = min<unsigned>((get<unsigned>(desc + 12) & 0x3fffff) + 1,
                                 unsigned(data.size()) - total);
      BYTE *ptr = dma(get<UINT64>(desc), n);
      if (wr)
        memcpy(data.data() + total, ptr, n);
      else
        memcpy(ptr, data.data() + total, n);
      total += n;
    }
    if (total != data.size())
      return false;
    if (wr) {
      if (!transfer(d, lba, data, true))
        return false;
      ++writes[d];
    }
    memcpy(dma(h + 4, 4), &total, 4);
    return true;
  }
  void access(WHV_EMULATOR_MEMORY_ACCESS_INFO *a) {
    unsigned off = unsigned(a->GpaAddress - bar), k = off / 4, v = 0;
    verify(a->AccessSize <= 4 && off + a->AccessSize <= 4096);
    if (!a->Direction) {
      memcpy(a->Data, (BYTE *)regs + off, a->AccessSize);
      return;
    }
    memcpy(&v, a->Data, a->AccessSize);
    if (k == 1) {
      if (v & 1)
        reset();
      regs[1] = 0x80000000 | (v & 2);
    }
    if (k == 2)
      regs[2] &= ~v;
    if (k >= 64 && k < 128) {
      unsigned i = k & ~31u, d = (i - 64) / 32;
      switch (k - i) {
      case 0:
      case 1:
      case 2:
      case 3:
      case 5:
      case 11:
        regs[k] = v;
        break;
      case 4:
      case 12:
        regs[k] &= ~v;
        break;
      case 6:
        regs[k] = (v & 0x3fff) | ((v & 1) ? 32768 : 0) | ((v & 16) ? 16384 : 0);
        if ((v & 16) && addr(i + 2))
          fis(i, 0x34, 0x50);
        break;
      case 14:
        for (int j = 0; j < 32; j++)
          if (v & (1u << j)) {
            bool pio = false;
            bool ok = command(d, addr(i) + 32 * j, pio);
            if (ok && pio)
              fis(i, 0x5f, 0x58, 512);
            fis(i, 0x34, ok ? 0x50 : 0x51);
            if (!ok)
              regs[i + 4] |= 1u << 30;
          }
        break;
      }
      if (regs[i + 4] & regs[i + 5]) {
        regs[2] |= 1u << d;
        pending = true;
      }
    }
  }
  void poll(WHV_PARTITION_HANDLE vm) {
    if (pending && (regs[1] & 2) && regs[2] && (config[82] & 1) &&
        config[88] >= 16) {
      WHV_INTERRUPT_CONTROL irq{};
      irq.Vector = config[88];
      irq.Destination = (config[85] >> 4) | (config[86] & 15) << 4;
      check(WHvRequestInterrupt(vm, &irq, sizeof irq));
      pending = false;
    }
  }
} sata;
