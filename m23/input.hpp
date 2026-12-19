#pragma once
#include <deque>
// i8042, translated set 1 keyboard and standard three-byte PS/2 mouse.
struct Input {
  struct Byte {
    BYTE data;
    bool aux;
  };
  deque<Byte> queue;
  unsigned mode = 0x47, next = 0, param = 0, auxparam = 0;
  bool notified = false, stream = false;
  UINT64 delivered = 0;
  void put(unsigned b, bool aux = false) {
    if (queue.size() < 512)
      queue.push_back({BYTE(b), aux});
  }
  unsigned io(unsigned p, bool write, unsigned v) {
    if (!write) {
      if (p == 100)
        return 0x1c | (queue.empty() ? 0 : queue.front().aux ? 33 : 1);
      if (queue.empty())
        return 0;
      auto b = queue.front();
      queue.pop_front();
      notified = false;
      return b.data;
    }
    if (p == 100) {
      next = 0;
      switch (v) {
      case 0x20:
        put(mode);
        break;
      case 0x60:
      case 0xd4:
      case 0xd1:
      case 0xd2:
      case 0xd3:
        next = v;
        break;
      case 0xaa:
        put(0x55);
        break;
      case 0xab:
      case 0xa9:
        put(0);
        break;
      case 0xa7:
        mode |= 32;
        break;
      case 0xa8:
        mode &= ~32;
        break;
      case 0xad:
        mode |= 16;
        break;
      case 0xae:
        mode &= ~16;
        break;
      case 0xd0:
        put(3);
        break;
      }
      return 0;
    }
    unsigned action = next;
    next = 0;
    if (action == 0x60) {
      mode = v;
      return 0;
    }
    if (action == 0xd1)
      return 0;
    if (action == 0xd2 || action == 0xd3) {
      put(v, action == 0xd3);
      return 0;
    }
    bool aux = action == 0xd4;
    auto &arg = aux ? auxparam : param;
    put(0xfa, aux);
    if (arg) {
      if (!aux && arg == 0xf0 && !v)
        put(2);
      arg = 0;
      return 0;
    }
    if (v == 0xff) {
      put(0xaa, aux);
      if (aux) {
        put(0, true);
        stream = false;
      }
    }
    if (v == 0xf2) {
      if (aux)
        put(0, true);
      else {
        put(0xab);
        put(0x83);
      }
    }
    if (v == 0xf3 || (aux ? v == 0xe8 : v == 0xf0 || v == 0xed))
      arg = v;
    if (aux && v == 0xf4)
      stream = true;
    if (aux && v == 0xf5)
      stream = false;
    if (aux && v == 0xe9) {
      put(0, true);
      put(2, true);
      put(100, true);
    }
    return 0;
  }
  void poll(WHV_PARTITION_HANDLE vm) {
    static HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD available = 0;
    if (queue.empty() &&
        PeekNamedPipe(in, nullptr, 0, nullptr, &available, nullptr) &&
        available >= 4) {
      BYTE b[4];
      DWORD got = 0;
      if (ReadFile(in, b, 4, &got, nullptr) && got == 4) {
        if (b[0] == 1) {
          if (b[1])
            put(0xe0);
          put(b[2]);
        }
        if (b[0] == 2 && stream) {
          put(b[1], true);
          put(b[2], true);
          put(b[3], true);
        }
      }
    }
    if (queue.empty() || notified)
      return;
    bool mouse = queue.front().aux;
    unsigned route = chip.regs[mouse ? 40 : 18];
    if (!(mode & (mouse ? 2 : 1)) || (route & 65536) || (route & 255) < 16)
      return;
    WHV_INTERRUPT_CONTROL irq{};
    irq.Vector = route & 255;
    check(WHvRequestInterrupt(vm, &irq, sizeof irq));
    notified = true;
    ++delivered;
  }
} input;
