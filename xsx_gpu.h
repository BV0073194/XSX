// SPDX-License-Identifier: 0BSD
// Linux x86-64 userspace interface to the XSX-VM virtual accelerator.
// Use only under the matching WHP profile. Each call is synchronous and
// replaces its mapped input with the result. Keep one client per VM.
#pragma once
enum
{
    XSX_WIDTH = 640,
    XSX_HEIGHT = 360,
    XSX_WORDS = XSX_WIDTH * XSX_HEIGHT
};
enum xsx_operation
{
    XSX_AFFINE,
    XSX_SCENE,
    XSX_CLOSE,
    XSX_MATMUL,
    XSX_FRAME
};
static inline unsigned xsx_submit(volatile unsigned *bo, enum xsx_operation opcode, unsigned long scalars)
{
    unsigned reply;
    __asm__ volatile("cpuid"
                     : "=a"(reply)
                     : "a"(0x58535835), "b"(bo), "c"(0x7100 + (unsigned)opcode), "d"(scalars)
                     : "memory");
    return reply;
}
static inline void xsx_affine(volatile unsigned *bo, unsigned factor, unsigned bias)
{
    xsx_submit(bo, XSX_AFFINE, ((unsigned long)bias << 32) | factor);
}
// The first 16384 words and the next 16384 words are input matrices.
// The output replaces the first matrix. All operations wrap modulo 2^32.
static inline void xsx_matmul(volatile unsigned *bo)
{
    xsx_submit(bo, XSX_MATMUL, 0);
}
