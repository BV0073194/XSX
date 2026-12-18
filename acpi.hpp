#pragma once
// ACPI tables occupy the legacy BIOS hole, outside E820 usable RAM.
inline void installAcpi(BYTE *r)
{
    auto write = [&](unsigned a, auto n) { memcpy(r + a, &n, sizeof n); };
    auto sum = [&](unsigned a, unsigned len, unsigned field) {
        BYTE s = 0;
        for (unsigned i = 0; i < len; i++)
            s += r[a + i];
        r[a + field] = BYTE(0 - s);
    };
    auto table = [&](unsigned a, const char *name, unsigned len, unsigned rev) {
        memcpy(r + a, name, 4);
        write(a + 4, len);
        r[a + 8] = BYTE(rev);
        memcpy(r + a + 10, "XSXVM XSXBOARD", 14);
        write(a + 24, 1u);
        memcpy(r + a + 28, "XSXV", 4);
        write(a + 32, 1u);
    };
    constexpr unsigned root = 0xe0000, xsdt = root + 256, fadt = root + 512, dsdt = root + 1024, madt = root + 1536;
    memcpy(r + root, "RSD PTR ", 8);
    memcpy(r + root + 9, "XSXVM ", 6);
    r[root + 15] = 2;
    write(root + 20, 36u);
    write(root + 24, UINT64(xsdt));
    sum(root, 20, 8);
    sum(root, 36, 32);
    table(xsdt, "XSDT", 52, 1);
    write(xsdt + 36, UINT64(fadt));
    write(xsdt + 44, UINT64(madt));
    sum(xsdt, 52, 9);
    // AML Device (PCI0) with PNP0A03, bus zero.
    constexpr BYTE aml[] = {0x5b, 0x82, 0x3b, 'P', 'C', 'I', '0', 0x08, '_', 'H', 'I', 'D', 0x0c, 0x41, 0xd0, 0x0a, 3,
                            0x08, '_', 'B', 'B', 'N', 0, 0x08, '_', 'A', 'D', 'R', 0,
                            // _PRT maps slots 1 and 2 to IRQ5 and IRQ6.
                            0x08, '_', 'P', 'R', 'T', 0x12, 26, 2, 0x12, 11, 4, 0x0c, 0xff, 0xff, 1, 0, 0, 0, 0x0a, 5,
                            0x12, 11, 4, 0x0c, 0xff, 0xff, 2, 0, 0, 0, 0x0a, 6};
    table(dsdt, "DSDT", 36 + sizeof aml, 2);
    memcpy(r + dsdt + 36, aml, sizeof aml);
    sum(dsdt, 36 + sizeof aml, 9);
    table(fadt, "FACP", 276, 6);
    write(fadt + 40, dsdt);
    write(fadt + 140, UINT64(dsdt));
    write(fadt + 46, WORD(9));
    r[fadt + 108] = 0x32;
    write(fadt + 56, 0x600u);
    write(fadt + 64, 0x604u);
    r[fadt + 88] = 4;
    r[fadt + 89] = 2;
    write(fadt + 109, WORD(1));
    sum(fadt, 276, 9);
    table(madt, "APIC", 108, 5);
    write(madt + 36, 0xfee00000u);
    write(madt + 40, 1u);
    for (unsigned i = 0; i < 8; i++)
    {
        auto p = madt + 44 + 8 * i;
        r[p + 1] = 8;
        r[p + 2] = r[p + 3] = BYTE(i);
        write(p + 4, 1u);
    }
    sum(madt, 108, 9);
}
