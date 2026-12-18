/* SPDX-License-Identifier: 0BSD */
typedef unsigned int u32;
static inline u32 device(u32 command, u32 value)
{
    u32 result;
    __asm__ volatile("cpuid" : "=a"(result) : "a"(0x58535835), "c"(command), "b"(value) : "edx", "memory");
    return result;
}
static u32 screen[180][320] __attribute__((aligned(4096)));
static void rect(int x, int y, int w, int h, u32 color)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            screen[j][i] = color;
}
// 5x7 glyphs for the status panel.
static const unsigned char glyph[][7] = {
    {17, 17, 10, 4, 10, 17, 17},  {15, 16, 16, 14, 1, 1, 30},   {17, 17, 17, 17, 17, 10, 4},
    {17, 27, 21, 21, 17, 17, 17}, {16, 16, 16, 16, 16, 16, 31}, {14, 4, 4, 4, 4, 4, 14},
    {17, 25, 25, 21, 19, 19, 17}, {17, 17, 17, 17, 17, 17, 14}, {0, 0, 0, 31, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 0},        {31, 16, 16, 30, 1, 1, 30},   {14, 17, 19, 21, 25, 17, 14}};
static void label(int x, int y, const char *s, int scale, u32 color)
{
    while (*s)
    {
        int index = *s++ - 'a';
        for (int j = 0; j < 7; j++)
            for (int i = 0; i < 5; i++)
                if (glyph[index][j] & (16 >> i))
                    rect(x + i * scale, y + j * scale, scale, scale, color);
        x += scale * 6;
    }
}
static void desktop(void)
{
    int x = 160, y = 94, theme = 0;
    for (u32 frame = 0;; frame++)
    {
        u32 accent = theme ? 0xff698dff : 0xffb4f35c;
        rect(0, 0, 320, 180, 0xff1e130c);
        label(15, 12, "abaicd", 2, 0xfffdf7ec);
        label(115, 12, "efgha", 2, accent);
        label(282, 12, "lk", 2, 0xfffdf7ec);
        rect(15, 35, 290, 1, 0xff48372a);
        for (int j = 46; j < 150; j += 10)
            for (int i = 20; i < 304; i += 10)
                screen[j][i] = 0xff654530;
        for (int i = 20; i < 300; i++)
        {
            int phase = (i + frame * 2) % 96;
            int h = phase < 48 ? phase : 96 - phase;
            rect(i, 118 - h, 1, 2, accent);
        }
        rect(x - 8, y - 1, 17, 3, 0xfffdf7ec);
        rect(x - 1, y - 8, 3, 17, 0xfffdf7ec);
        rect(15, 160, 290, 3, 0xff48372a);
        rect(15, 160, 1 + frame % 290, 3, accent);
        u32 key = device(6, (u32)(unsigned long)screen);
        if (key == 255)
            break;
        if (key == 37 && x > 30)
            x -= 4;
        if (key == 39 && x < 290)
            x += 4;
        if (key == 38 && y > 54)
            y -= 4;
        if (key == 40 && y < 138)
            y += 4;
        if (key == 32)
            theme = !theme;
        if (key)
            device(7, (u32)x);
    }
}
extern "C" void _start(void)
{
    long pid;
    __asm__ volatile("syscall" : "=a"(pid) : "a"(39L) : "rcx", "r11", "memory");
    device(1, (u32)pid);
    long ts[2] = {0, 16000000}, rc;
    __asm__ volatile("syscall" : "=a"(rc) : "a"(35L), "D"(ts), "S"(0L) : "rcx", "r11", "memory");
    if (rc)
        device(5, 10);
    if (device(2, 0) != 3 || device(3, 128) != 3)
        device(5, 11);
    for (u32 i = 0; i < 128; i++)
        device(0x100 + i, 0x12340000 + i);
    if (device(2, 7) != 1 || device(3, 7) != 2)
        device(5, 12);
    while (!device(4, 0))
        __asm__ volatile("pause");
    for (u32 i = 0; i < 128; i++)
        device(0x100 + i, 0);
    if (device(3, 7) != 1)
        device(5, 13);
    while (!device(4, 0))
        __asm__ volatile("pause");
    for (u32 i = 0; i < 128; i++)
        if (device(0x200 + i, 0) != 0x12340000 + i)
            device(5, 14);
    desktop();
    device(5, 42);
    for (;;)
        __asm__ volatile("pause");
}
