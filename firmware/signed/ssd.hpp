// SPDX-License-Identifier: 0BSD
// Only the installer build includes the write path. Namespace 1 is dedicated
// to a freshly created virtual SSD with a fixed serial and logical geometry.
constexpr u64 lastLba = 1953124999ULL;
void validateDisk() {
  admin.submit(6, 0, u64(scratch), 1);
  constexpr char serial[] = "XSX15LAB";
  for (unsigned i = 0; i < sizeof(serial) - 1; i++)
    check(scratch[4 + i] == serial[i], 0x51);
  check(scratch[12] == ' ' && sectorCount == lastLba + 1, 0x52);
  message(304, "NVME    XSX15LAB    1 TB    512 BYTE SECTORS", white);
}
u32 crc(u32 v, const u8 *b, unsigned n) {
  while (n--) {
    v ^= *b++;
    for (int j = 0; j < 8; j++)
      v = (v >> 1) ^ ((0 - (v & 1)) & 0xedb88320);
  }
  return v;
}
u32 validateGpt(u64 at, u64 other, u64 table) {
  read(at, scratch, 512);
  check(le(scratch, 8) == 0x5452415020494645ULL && le(scratch + 12, 4) == 92 &&
            le(scratch + 24, 8) == at && le(scratch + 32, 8) == other &&
            le(scratch + 72, 8) == table && le(scratch + 80, 4) == 128 &&
            le(scratch + 84, 4) == 128,
        0x53);
  u32 h = le(scratch + 16, 4), expected = le(scratch + 88, 4);
  memset(scratch + 16, 0, 4);
  check(~crc(~0u, scratch, 92) == h, 0x54);
  u32 sum = ~0u;
  for (int i = 0; i < 32; i += 8) {
    read(table + i, scratch, 4096);
    if (!i)
      check(le(scratch, 8) == 0x11d2f81fc12a7328ULL &&
                le(scratch + 8, 8) == 0x3bc93ec9a0004bbaULL &&
                le(scratch + 32, 8) == 2048 && le(scratch + 40, 8) == 34815,
            0x55);
    sum = crc(sum, scratch, 4096);
  }
  check(~sum == expected, 0x56);
  return expected;
}
#ifdef INSTALLER
#include "payload.inc"
template <u64 N> void transfer(u64 lba, const u8 (&data)[N], bool writing) {
  static_assert(N % 512 == 0);
  check(lba <= lastLba && N / 512 <= sectorCount - lba, 0x57);
  for (u64 i = 0; i < N;) {
    u32 n = N - i > 4096 ? 4096 : N - i;
    if (writing) {
      memcpy(scratch, data + i, n);
      io.submit(1, 1, u64(scratch), lba, lba >> 32, n / 512 - 1);
    } else {
      read(lba, scratch, n);
      for (u32 j = 0; j < n; j++)
        check(scratch[j] == data[i + j], 0x58);
    }
    i += n;
    lba += n / 512;
  }
}
void install() {
  constexpr u64 probes[] = {0, 1, 2048, lastLba};
  for (u64 lba : probes) {
    read(lba, scratch, 512);
    for (unsigned j = 0; j < 512; j++)
      check(!scratch[j], 0x59);
  }
  message(343, "NEW VIRTUAL SSD    BLANK TARGET CONFIRMED", muted);
  for (int i=0;i<14;i++) delay(5000000);
  transfer(backupLba, backupBytes, true);
  transfer(systemLba, systemBytes, true);
  message(382, "EFI LOADER AND SIGNED KERNEL WRITTEN", white);
  for (int i=0;i<14;i++) delay(5000000);
  transfer(primaryLba, primaryBytes, true);
  io.submit(0, 1, 0);
  transfer(primaryLba, primaryBytes, false);
  transfer(backupLba, backupBytes, false);
  transfer(systemLba, systemBytes, false);
  message(421, "NVME FLUSH AND READBACK PASSED");
}
#endif
[[noreturn]] void storageBoot() {
  validateDisk();
#ifdef INSTALLER
  install();
#endif
  check(validateGpt(1, lastLba, 2) == validateGpt(lastLba, 1, lastLba - 32),
        0x5a);
  read(2048, scratch, 512);
  check(le(scratch + 510, 2) == 0xaa55 && le(scratch + 28, 4) == 2048, 0x5b);
#ifdef INSTALLER
  message(466, "PRIMARY AND BACKUP GPT VERIFIED");
  message(526, "INSTALL COMPLETE    POWERING OFF", white);
  logline("M15 INSTALL PASS");
  for (int i=0;i<60;i++) delay(5000000);
  stop(0);
#else
  message(346, "PRIMARY AND BACKUP GPT VERIFIED");
  message(388, "EFI SYSTEM PARTITION    FAT16    16 MIB", white);
  message(432, "SOURCE    INTERNAL SSD    EFI BOOTX64 EFI", muted);
  rect(left + 44, top + 470, 652, 1, 0x39536a);
  message(501, "COLD BOOT COMPLETE    SIGNED KERNEL ONLINE");
  message(537, "NO INSTALLER OR RECOVERY DRIVE    CLOSE TO EXIT", muted);
  logline("M15 SSD PASS");
  for (;;)
    asm volatile("hlt");
#endif
}
