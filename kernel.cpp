// SPDX-License-Identifier: 0BSD
// Early boot, mode switches, exception frames and fixed interrupt offsets.
asm(R"guest(
# SPDX-License-Identifier: 0BSD
# Flat kernel at physical 0x5000. BSP enters at alias 0x8100.
.intel_syntax noprefix
.text
.code16
 cli
 xor ax,ax
 mov ds,ax
 lgdt [0x6080]
 mov eax,0x20
 mov cr4,eax
 mov eax,0x1000
 mov cr3,eax
 mov ecx,0xc0000080
 rdmsr
 or eax,0x900
 wrmsr
 mov eax,0x80010033
 mov cr0,eax
 .byte 0xea
 .word 0x8080,8
.code64
.org 0x80
 mov ax,16
 mov ss,ax
 mov ds,ax
 lidt [0x6090]
 mov esi,0xb000
 mov dword ptr [rsi+0xf0],0x1ff
 mov ebx,[rsi+0x20]
 shr ebx,24
 cmp ebx,7
 ja fatal
 mov esp,ebx
 shl esp,12
 add esp,0x11000
 lock bts dword ptr [0x6008],ebx
 sti
wait_job:
 pause
 bt dword ptr [0x6010],ebx
 jnc wait_job
 call render_band
 lock bts dword ptr [0x6018],ebx
 out 0xe9,al
 hlt
.org 0x100
start:
 cli
 mov esp,0x11000
 lgdt [0x6080]
 lidt [0x6090]
 mov esi,0xb000
 mov dword ptr [rsi+0xf0],0x1ff
 # Demand-map the first heap page.
 mov dword ptr [0xc000],0x12345678
 # Broadcast INIT and SIPI vector 5 to all excluding self.
 mov dword ptr [rsi+0x300],0xc4500
 mov ecx,10000
delay:
 pause
 loop delay
 mov dword ptr [rsi+0x300],0xc4605
ready:
 pause
 cmp dword ptr [0x6008],254
 jne ready
 mov dword ptr [rsi+0x300],0xc0041
 # Two cooperative tasks. Seed the display task stack.
 mov qword ptr [0x6020],0x1dff8
 mov qword ptr [0x1dff8],0x8500
 # Read, increment and persist the kernel boot counter.
 mov al,1
 sti
 out 0xd1,al
wait_read:
 pause
 cmp dword ptr [0x6030],1
 jne wait_read
 call yield_task
 inc qword ptr [0x1c000]
 mov al,1
 out 0xd0,al
wait_write:
 pause
 cmp dword ptr [0x6034],1
 jne wait_write
 cli
 call yield_task
 out 0xe9,al
 hlt
.org 0x200
fault:
 cmp qword ptr [rsp],2
 jne fatal
 push rax
 mov rax,cr2
 cmp rax,0xc000
 jne fatal
 mov rax,0x8000000000007003
 mov [0xa060],rax
 invlpg [0xc000]
 inc dword ptr [0x6000]
 pop rax
 add rsp,8
 iretq
fatal:
 out 0xef,al
 hlt

.org 0x300
ipi:
 lock bts dword ptr [0x6010],ebx
 mov dword ptr [rsi+0xb0],0
 iretq


.org 0x400
# Each processor paints eight rows. RGBA8, pitch 256.
render_band:
 push rsi
 mov edi,ebx
 call paint
 pop rsi
 ret
yield_task:
 # Cooperative ABI: caller saves all GPRs. Exchange private stack pointers.
 xchg [0x6020],rsp
 ret
.org 0x500
display_task:
 xor ebx,ebx
 call render_band
 call yield_task
wait_frame:
 pause
 cmp dword ptr [0x6018],254
 jne wait_frame
 out 0xd2,al
 call yield_task
 jmp fatal

.org 0x600
# Negative test entry. This write must route to fatal, never return.
bad_address:
 mov esp,0x11000
 lgdt [0x6080]
 lidt [0x6090]
 mov dword ptr [0xd000],1
 out 0xe9,al
 hlt

.org 0x700
read_complete:
 inc dword ptr [0x6030]
 mov dword ptr [rsi+0xb0],0
 iretq
.org 0x720
write_complete:
 inc dword ptr [0x6034]
 mov dword ptr [rsi+0xb0],0
 iretq
.att_syntax prefix
)guest");

// All eight workers own disjoint bands in the 64x64 RGBA framebuffer.
extern "C" void paint(unsigned cpu)
{
    auto pixels = reinterpret_cast<volatile unsigned *>(0x18000) + cpu * 512;
    for (unsigned i = 0; i < 512; ++i)
        pixels[i] = i < 64 ? 0xff241810u : 0xffe2d04au - cpu * 0x100e02u;
}
