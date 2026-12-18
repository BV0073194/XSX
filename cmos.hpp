#pragma once
// Index/data CMOS interface. Host clock is read-only. Writes stay in the VM.
struct Cmos
{
    BYTE index = 0;
    array<BYTE, 128> regs{};
    Cmos()
    {
        regs[0xa] = 0x26;
        regs[0xb] = 2;
        regs[0xd] = 128;
    }
    BYTE read()
    {
        SYSTEMTIME t{};
        GetSystemTime(&t);
        auto encode = [&](unsigned n) { return BYTE((regs[11] & 4) ? n : 16 * (n / 10) + n % 10); };
        switch (index)
        {
        case 0:
            return encode(t.wSecond);
        case 2:
            return encode(t.wMinute);
        case 4:
            return encode(t.wHour);
        case 6:
            return encode(t.wDayOfWeek + 1);
        case 7:
            return encode(t.wDay);
        case 8:
            return encode(t.wMonth);
        case 9:
            return encode(t.wYear % 100);
        case 0x32:
            return encode(t.wYear / 100);
        default:
            return regs[index];
        }
    }
};
