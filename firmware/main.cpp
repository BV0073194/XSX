// SPDX-License-Identifier: 0BSD
using u8=unsigned char;
using u16=unsigned short;
using u32=unsigned;
using u64=unsigned long long;
void logline(const char *s){
    while(*s)asm volatile("outb %%al,%%dx"::"a"(*s++),"d"(0x402));
    asm volatile("outb %%al,%%dx"::"a"(10),"d"(0x402));
}
[[noreturn]] void stop(u32 code){
    asm volatile("outl %%eax,%%dx"::"a"(code),"d"(0xf4));
    for(;;)asm volatile("hlt");
}
extern "C" u64 efi_main(void*,u64 *system){
    if(system[0]!=0x5453595320494249ULL)stop(2);
    logline("XSX UEFI ENTER");
    logline("XSX PASS");
    stop(0);
}
