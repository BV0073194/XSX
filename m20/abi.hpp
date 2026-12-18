#pragma once
namespace m20
{
constexpr unsigned regs = 0x76000, adminSq = 0x77000, adminCq = 0x78000, nsPage = 0x79000;
constexpr unsigned enable = 0x2020, submit = 0x2021;
constexpr unsigned staging = 0x80000, entry = 0x100000, stacks = 0x110000, authorize = 0x2001, park = 0x2010;
constexpr unsigned sectors = 9, slot = 4096, version = 20;
constexpr unsigned long long approval = 0x32304754534b4fULL;
} // namespace m20
