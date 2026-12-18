// SPDX-License-Identifier: 0BSD
// Freestanding x86-64 Linux client. No host file or network calls.
#include "xsx_gpu.h"
typedef unsigned int u32;
typedef unsigned long u64;
static long sys(long n, long a, long b, long c, long d, long e, long f)
{
    register long r10 asm("r10") = d, r8 asm("r8") = e, r9 asm("r9") = f;
    asm volatile("syscall" : "+a"(n) : "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return n;
}
static void logline(const char *s)
{
    long n = 0;
    while (s[n])
        n++;
    sys(1, 1, (long)s, n, 0, 0, 0);
}
static void fail(const char *s)
{
    logline(s);
    sys(60, 1, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}
static void echo_test(void)
{
    long fd = sys(41, 2, 2, 0, 0, 0, 0);
    unsigned char target[16] = {0, 0, 0, 7, 192, 0, 2, 1};
    target[0] = 2;
    long timeout[2] = {2, 0};
    if (fd < 0 || sys(54, fd, 1, 20, (long)timeout, 16, 0))
        fail("UDP socket error\n");
    char message[] = "XSX-VM: VirtIO UDP";
    if (sys(44, fd, (long)message, sizeof message, 0, (long)target, 16) != sizeof message)
        fail("UDP send error\n");
    char received[sizeof message];
    if (sys(45, fd, (long)received, sizeof received, 0, 0, 0) != sizeof received)
        fail("UDP receive error\n");
    for (unsigned i = 0; i < sizeof message; i++)
        if (message[i] != received[i])
            fail("UDP mismatch\n");
    sys(3, fd, 0, 0, 0, 0, 0);
    logline("UDP echo verified\n");
}
enum
{
    W = XSX_WIDTH,
    H = XSX_HEIGHT
};
static volatile u32 *framebuffer(void)
{
    long fd = sys(2, (long)"/dev/dri/card0", 2, 0, 0, 0, 0);
    if (fd < 0)
        fail("DRM open failed\n");
    struct
    {
        u32 height, width, bpp, flags, handle, pitch;
        u64 size;
    } create = {H, W, 32};
    if (sys(16, fd, 0xc02064b2, (long)&create, 0, 0, 0) < 0 || create.pitch != 4 * W || create.size < 4 * W * H)
        fail("DRM create failed\n");
    struct
    {
        u32 handle, pad;
        u64 offset;
    } map = {create.handle};
    if (sys(16, fd, 0xc01064b3, (long)&map, 0, 0, 0) < 0)
        fail("DRM map ioctl failed\n");
    long p = sys(9, 0, create.size, 3, 1, fd, map.offset);
    if (p < 0)
        fail("DRM mmap failed\n");
    volatile u32 *fb = (volatile u32 *)p;
    for (int i = 0; i < W * H; i += 1024)
        fb[i] = 0;
    logline("Linux DRM GEM buffer mapped 640x360\n");
    return fb;
}
// Scene packet uses signed Q10 positions and RGBA8 colors.
static int wave(unsigned phase)
{
    int p = phase & 255;
    int t = p & 127;
    int height = 1024 - (t - 64) * (t - 64) / 4;
    return p >= 128 ? -height : height;
}
static void draw(volatile u32 *buf)
{
    int x = 320, y = 180, zoom = 110;
    u32 palette = 0, flags = 0;
    for (u32 frame = 1;; frame++)
    {
        buf[0] = 9;
        buf[1] = frame;
        buf[2] = x;
        buf[3] = y;
        buf[4] = zoom;
        buf[8] = 0;
        buf[9] = 0;
        buf[10] = 0;
        buf[11] = 960;
        buf[12] = palette ? 0xff448aff : 0xffffb82a;
        for (unsigned i = 0; i < 8; i++)
        {
            u32 p = frame / 2 + i * 32;
            volatile u32 *ball = buf + 13 + 5 * i;
            ball[0] = wave(p) * 2;
            ball[1] = wave(2 * p + frame / 2) / 3 - 190;
            ball[2] = wave(p + 64) * 2;
            ball[3] = 225 + 18 * i;
            ball[4] = ((i + palette) & 1) ? 0xff387aff : 0xffeed257;
        }
        u32 e = xsx_submit(buf, XSX_SCENE, 0);
        if (buf[0] != (0xff000000u | frame) || (buf[320 + 180 * W] >> 24) != 255)
            fail("GPU readback mismatch\n");
        if (e >> 31)
        {
            if ((e >> 30) == 3)
            {
                if (flags != 31 || x != 172 || y != 180 || zoom != 116 || palette != 0)
                    fail("Guest input mismatch\n");
                logline("Keyboard, pointer, click and wheel verified in Linux\n");
            }
            break;
        }
        if (e & (1 << 27))
        {
            x = (e >> 8) & 1023;
            y = (e >> 18) & 511;
            flags |= 1;
        }
        if (e & (1 << 28))
        {
            palette ^= 1;
            flags |= 2;
        }
        if (e & (1 << 29))
        {
            x = 320;
            y = 180;
            zoom = 110;
        }
        switch (e & 255)
        {
        case 37:
            x -= 12;
            break;
        case 39:
            x += 12;
            flags |= 4;
            break;
        case 38:
            y -= 12;
            break;
        case 40:
            y += 12;
            break;
        case 32:
            palette ^= 1;
            flags |= 16;
            break;
        case 1:
            zoom += 6;
            flags |= 8;
            break;
        case 2:
            zoom -= 6;
            break;
        }
        if (x < 0)
            x = 0;
        if (x > 639)
            x = 639;
        if (y < 0)
            y = 0;
        if (y > 359)
            y = 359;
        if (zoom < 70)
            zoom = 70;
        if (zoom > 160)
            zoom = 160;
    }
    logline("Linux GPU frame readback passed\n");
}
static int program(long argc)
{
    echo_test();
    volatile u32 *buf = framebuffer();
    if (argc > 1)
        return 0;
    for (u32 i = 0; i < W * H; i++)
        buf[i] = i ^ 0xabcdefu;
    xsx_affine(buf, 1664525, 12345);
    for (u32 i = 0; i < W * H; i++)
        if (buf[i] != (i ^ 0xabcdefu) * 1664525u + 12345u)
            fail("GPU arithmetic mismatch\n");
    logline("GPU dispatch verified all 230400 elements in Linux\n");
    for (u32 j = 0; j < 32768; j++)
        buf[j] = (j * 1237u + 31u) % 251;
    xsx_matmul(buf);
    for (u32 y = 0; y < 128; y++)
        for (u32 x = 0; x < 128; x++)
        {
            u32 sum = 0;
            for (u32 k = 0; k < 128; k++)
                sum += (((y * 128 + k) * 1237u + 31u) % 251) * (((16384 + k * 128 + x) * 1237u + 31u) % 251);
            if (buf[y * 128 + x] != sum)
                fail("GPU matrix mismatch\n");
        }
    logline("GPU 128x128 matrix product verified by Linux CPU\n");
    draw(buf);
    xsx_submit(buf, XSX_CLOSE, 0);
    return 0;
}
extern "C" __attribute__((used)) int run(long argc)
{
    return program(argc);
}
asm(".global _start\n_start:\nmov (%rsp),%rdi\ncall run\nmov %eax,%edi\nmov $60,%eax\nsyscall\nud2");
