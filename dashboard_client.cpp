// SPDX-License-Identifier: 0BSD
// Original console-style dashboard for the Linux research guest.
#include "xsx_gpu.h"
using u32 = unsigned int;
using u64 = unsigned long;
using u8 = unsigned char;

static long sys(long n, long a, long b, long c, long d, long e, long f)
{
    register long r10 asm("r10") = d, r8 asm("r8") = e, r9 asm("r9") = f;
    asm volatile("syscall" : "+a"(n) : "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11",
                 "memory");
    return n;
}
static void logline(const char *s)
{
    long n = 0;
    while (s[n])
        ++n;
    sys(1, 1, (long)s, n, 0, 0, 0);
}
[[noreturn]] static void fail(const char *s)
{
    logline(s);
    sys(60, 1, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

static volatile u32 *framebuffer()
{
    long fd = sys(2, (long)"/dev/dri/card0", 2, 0, 0, 0, 0);
    if (fd < 0)
        fail("Dashboard DRM open failed\n");
    struct
    {
        u32 height, width, bpp, flags, handle, pitch;
        u64 size;
    } create = {XSX_HEIGHT, XSX_WIDTH, 32};
    if (sys(16, fd, 0xc02064b2, (long)&create, 0, 0, 0) < 0 || create.pitch != 4 * XSX_WIDTH ||
        create.size < 4 * XSX_WORDS)
        fail("Dashboard DRM create failed\n");
    struct
    {
        u32 handle, pad;
        u64 offset;
    } map = {create.handle};
    if (sys(16, fd, 0xc01064b3, (long)&map, 0, 0, 0) < 0)
        fail("Dashboard DRM map failed\n");
    long p = sys(9, 0, create.size, 3, 1, fd, map.offset);
    if (p < 0)
        fail("Dashboard DRM mmap failed\n");
    return (volatile u32 *)p;
}

static constexpr u32 color(u8 r, u8 g, u8 b)
{
    return 0xff000000u | (u32(b) << 16) | (u32(g) << 8) | r;
}
static u8 glyph(char c, unsigned row)
{
    static const u8 font[36][7] = {
        {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
        {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
        {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
        {7,2,2,2,18,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17}, {14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
        {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
        {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}
    };
    if (c >= 'a' && c <= 'z')
        c -= 'a' - 'A';
    if (c >= 'A' && c <= 'Z')
        return font[c - 'A'][row];
    if (c >= '0' && c <= '9')
        return font[26 + c - '0'][row];
    switch (c)
    {
    case '-': return row == 3 ? 14 : 0;
    case ':': return row == 2 || row == 5 ? 4 : 0;
    case '/': return (u8)(1u << (row < 5 ? 4 - row : 0));
    case '.': return row == 6 ? 4 : 0;
    case '!': return row < 5 ? 4 : row == 6 ? 4 : 0;
    default: return 0;
    }
}
static void rect(volatile u32 *pixels, int x, int y, int w, int h, u32 c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > XSX_WIDTH) w = XSX_WIDTH - x;
    if (y + h > XSX_HEIGHT) h = XSX_HEIGHT - y;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            pixels[(y + j) * XSX_WIDTH + x + i] = c;
}
static void text(volatile u32 *pixels, int x, int y, const char *s, int scale, u32 c)
{
    for (; *s; ++s, x += 6 * scale)
        for (unsigned row = 0; row < 7; ++row)
            for (unsigned col = 0; col < 5; ++col)
                if (glyph(*s, row) & (1u << (4 - col)))
                    rect(pixels, x + col * scale, y + row * scale, scale, scale, c);
}
static void outline(volatile u32 *p, int x, int y, int w, int h, u32 c, int thickness)
{
    rect(p, x, y, w, thickness, c);
    rect(p, x, y + h - thickness, w, thickness, c);
    rect(p, x, y, thickness, h, c);
    rect(p, x + w - thickness, y, thickness, h, c);
}

enum Page
{
    Home,
    Games,
    Media,
    Settings,
    Profile,
    Demo
};
struct Dashboard
{
    Page page = Home;
    int focus = 0;
    int game = 0;
    int entry = 0, entries = 0;
    unsigned frames = 0, opens = 0, backs = 0;
};
static const char *const homeTitles[] = {"GAMES", "MEDIA", "SETTINGS", "PROFILE"};
static const u32 accents[] = {color(69, 224, 183), color(76, 158, 255), color(194, 123, 255), color(255, 171, 82)};

static void header(volatile u32 *p, const char *section)
{
    rect(p, 0, 0, XSX_WIDTH, 53, color(13, 23, 38));
    rect(p, 0, 52, XSX_WIDTH, 1, color(37, 58, 76));
    rect(p, 24, 15, 9, 9, color(69, 224, 183));
    rect(p, 36, 15, 9, 9, color(76, 158, 255));
    rect(p, 24, 27, 9, 9, color(194, 123, 255));
    rect(p, 36, 27, 9, 9, color(255, 171, 82));
    text(p, 56, 14, "XSX VM", 2, color(242, 247, 252));
    text(p, 154, 19, section, 1, color(140, 164, 186));
    text(p, 493, 20, "8 CPU", 1, color(69, 224, 183));
    text(p, 548, 20, "OFFLINE", 1, color(140, 164, 186));
}
static void footer(volatile u32 *p)
{
    rect(p, 0, 319, XSX_WIDTH, 41, color(13, 23, 38));
    rect(p, 0, 319, XSX_WIDTH, 1, color(37, 58, 76));
    text(p, 25, 335, "ARROWS MOVE  ENTER SELECT  B BACK  ESC EXIT", 1, color(156, 177, 197));
}
static void drawTile(volatile u32 *p, int i, int x, int y, bool selected)
{
    u32 panel = selected ? color(36, 57, 73) : color(25, 40, 56);
    rect(p, x, y, 276, 78, panel);
    rect(p, x, y, 4, 78, accents[i]);
    if (selected)
        outline(p, x, y, 276, 78, color(69, 224, 183), 2);
    for (int k = 0; k < 3; ++k)
        rect(p, x + 17 + k * 12, y + 15 + k * 7, 34 - k * 8, 3, accents[i]);
    rect(p, x + 17, y + 42, 34, 3, color(97, 124, 149));
    text(p, x + 67, y + 19, homeTitles[i], 2, color(242, 247, 252));
    text(p, x + 67, y + 47, i == 0 ? "3 DX12 DEMOS" : i == 1 ? "NO MEDIA" :
         i == 2 ? "8C / DX12" : "B00 / LOCAL", 1, color(156, 177, 197));
}
static void drawHome(volatile u32 *p, const Dashboard &d)
{
    for (int i = 0; i < XSX_WORDS; ++i)
        p[i] = color(8, 16, 29);
    header(p, "HOME");
    text(p, 27, 72, "WELCOME BACK", 2, color(242, 247, 252));
    text(p, 29, 94, "LOCAL RESEARCH SESSION", 1, color(139, 162, 183));
    drawTile(p, 0, 27, 122, d.focus == 0);
    drawTile(p, 1, 337, 122, d.focus == 1);
    drawTile(p, 2, 27, 212, d.focus == 2);
    drawTile(p, 3, 337, 212, d.focus == 3);
    footer(p);
}
static void drawPanel(volatile u32 *p, const char *section, const char *title, const char *subtitle)
{
    for (int i = 0; i < XSX_WORDS; ++i)
        p[i] = color(8, 16, 29);
    header(p, section);
    rect(p, 27, 75, 586, 231, color(20, 34, 50));
    rect(p, 27, 75, 4, 231, color(69, 224, 183));
    text(p, 50, 98, title, 2, color(242, 247, 252));
    text(p, 51, 123, subtitle, 1, color(156, 177, 197));
    footer(p);
}
static void setProfileCount(Dashboard &d, int count)
{
    d.entries = count;
    if (d.entry >= count)
        d.entry = count > 0 ? count - 1 : 0;
}
static void drawDataEntries(volatile u32 *p, int x, int y, Dashboard &d)
{
    // PID 1 starts us inside /data. Keep the full getdents64 names alive until
    // the preview is read, even when only part of a name fits on the screen.
    char buf[1536];
    long fd = sys(2, (long)".", 0x10000, 0, 0, 0, 0);
    long n = fd < 0 ? -1 : sys(217, fd, (long)buf, sizeof(buf), 0, 0, 0);
    if (fd >= 0)
        sys(3, fd, 0, 0, 0, 0, 0);
    if (n < 0)
    {
        setProfileCount(d, 0);
        text(p, x, y, "UNABLE TO READ /DATA", 1, color(255, 171, 82));
        return;
    }
    const char *names[4];
    u8 types[4];
    int shown = 0;
    for (long pos = 0; pos + 19 <= n && shown < 4;)
    {
        unsigned short reclen = (u8)buf[pos + 16] | (unsigned short)((u8)buf[pos + 17] << 8);
        if (reclen < 20 || pos + reclen > n)
            break;
        u8 dtype = (u8)buf[pos + 18];
        const char *name = buf + pos + 19;
        pos += reclen;
        int length = 0;
        while (length < reclen - 19 && name[length])
            ++length;
        if (!length || length == reclen - 19 ||
            (name[0] == '.' && (length == 1 || (length == 2 && name[1] == '.'))))
            continue;
        names[shown] = name;
        types[shown] = dtype;
        ++shown;
    }
    setProfileCount(d, shown);
    int active = d.entry;
    for (int i = 0; i < shown; ++i)
    {
        char upper[28];
        int k = 0;
        while (k < 27 && names[i][k])
        {
            char ch = names[i][k];
            if (ch >= 'a' && ch <= 'z')
                ch = char(ch - 'a' + 'A');
            upper[k++] = ch;
        }
        upper[k] = 0;
        bool isSel = (i == active);
        if (isSel)
            rect(p, x - 6, y + i * 15 - 2, 260, 12, color(36, 57, 73));
        text(p, x, y + i * 15, upper, 1, isSel ? color(242, 247, 252) : color(69, 224, 183));
    }
    if (!shown)
        text(p, x, y, "EMPTY EXT2 VOLUME", 1, color(139, 162, 183));
    else if (types[active] == 8 || types[active] == 0)
    {
        // DT_UNKNOWN and stale directory entries still need a regular-file
        // check. Do not follow links or wait for a writer on a named pipe.
        constexpr long noFollow = 0x20000, nonBlock = 0x800;
        long ffd = sys(2, (long)names[active], noFollow | nonBlock, 0, 0, 0, 0);
        if (ffd >= 0)
        {
            struct LinuxX64Stat { u64 device, inode, links; u32 mode; u8 tail[116]; } st;
            static_assert(sizeof(st) == 144);
            char raw[48];
            bool regular = sys(5, ffd, (long)&st, 0, 0, 0, 0) == 0 && (st.mode & 0170000) == 0100000;
            long rn = regular ? sys(0, ffd, (long)raw, 42, 0, 0, 0) : 0;
            sys(3, ffd, 0, 0, 0, 0, 0);
            if (rn > 0)
            {
                char line[44];
                int out = 0;
                for (long i = 0; i < rn && raw[i] != '\n' && raw[i] != '\r'; ++i)
                {
                    char ch = raw[i];
                    if (ch >= 'a' && ch <= 'z')
                        ch = char(ch - 'a' + 'A');
                    else if (ch < 32 || ch > 126)
                        ch = '.';
                    line[out++] = ch;
                }
                line[out] = 0;
                text(p, x, 266, "PREVIEW", 1, color(139, 162, 183));
                text(p, x, 281, line, 1, color(242, 247, 252));
            }
        }
    }
}
static unsigned readProcUint(const char *path, const char *prefix)
{
    long fd = sys(2, (long)path, 0, 0, 0, 0, 0);
    if (fd < 0)
        return 0;
    char buf[512];
    long n = sys(0, fd, (long)buf, sizeof(buf) - 1, 0, 0, 0);
    sys(3, fd, 0, 0, 0, 0, 0);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    const char *s = buf;
    if (prefix[0])
    {
        s = nullptr;
        for (long i = 0; i < n; ++i)
        {
            long j = 0;
            while (prefix[j] && i + j < n && buf[i + j] == prefix[j])
                ++j;
            if (!prefix[j])
            {
                s = buf + i + j;
                break;
            }
        }
        if (!s)
            return 0;
    }
    while (*s == ' ' || *s == '\t')
        ++s;
    unsigned val = 0;
    while (*s >= '0' && *s <= '9')
        val = val * 10u + unsigned(*s++ - '0');
    return val;
}
static void draw(volatile u32 *p, Dashboard &d)
{
    if (d.page == Home)
        return drawHome(p, d);
    if (d.page == Games)
    {
        drawPanel(p, "GAMES", "TEST LIBRARY", "ORIGINAL LOCAL GRAPHICS DEMOS");
        static const char *const names[] = {"ORBITAL", "NEON RUN", "STAR MAP"};
        for (int i = 0; i < 3; ++i)
        {
            int x = 48 + i * 184;
            rect(p, x, 158, 164, 103, color(27, 45, 64));
            rect(p, x + 14, 174, 136, 41, accents[i]);
            rect(p, x + 27 + (d.frames % 50), 184, 12, 12, color(242, 247, 252));
            if (i == d.game)
                outline(p, x, 158, 164, 103, color(69, 224, 183), 2);
            text(p, x + 14, 229, names[i], 1, color(242, 247, 252));
        }
        return;
    }
    if (d.page == Demo)
    {
        static const char *const demoNames[] = {"ORBITAL", "NEON RUN", "STAR MAP"};
        const int mode = d.game % 3;
        drawPanel(p, "GAMES / DEMO", demoNames[mode], "LOCAL FRAMEBUFFER AND INPUT TEST");
        if (mode == 0)
        {
            outline(p, 210, 152, 220, 112, color(42, 68, 96), 1);
            outline(p, 250, 170, 140, 76, color(69, 224, 183), 1);
            for (int i = 0; i < 16; ++i)
            {
                int t = int(d.frames * 2 + i * 40) % 640;
                int leg = t / 160;
                int off = t % 160;
                int x = leg == 0 ? 210 + (off * 220) / 160 :
                        leg == 1 ? 430 :
                        leg == 2 ? 430 - (off * 220) / 160 : 210;
                int y = leg == 0 ? 152 :
                        leg == 1 ? 152 + (off * 112) / 160 :
                        leg == 2 ? 264 : 264 - (off * 112) / 160;
                rect(p, x - 2, y - 2, 5, 5, accents[i % 4]);
            }
        }
        else if (mode == 1)
        {
            for (int row = 0; row < 6; ++row)
            {
                int y = 160 + row * 17;
                rect(p, 54, y + 6, 530, 1, color(34, 56, 82));
                int x = 54 + ((int(d.frames) * (row + 2) * 2 + row * 89) % 500);
                rect(p, x, y, 28, 7, accents[row % 4]);
            }
        }
        else
        {
            for (int i = 0; i < 48; ++i)
            {
                int speed = (i % 3) + 1;
                int x = 58 + ((i * 73 + int(d.frames) * speed) % 516);
                int y = 154 + ((i * 37) % 110);
                int sz = speed == 3 ? 3 : 2;
                rect(p, x, y, sz, sz, speed == 3 ? color(242, 247, 252) : accents[i % 4]);
            }
        }
        text(p, 53, 275, "B RETURNS TO LIBRARY", 1, color(69, 224, 183));
        return;
    }
    const char *section = d.page == Media ? "MEDIA" : d.page == Settings ? "SETTINGS" : "PROFILE";
    const char *title = d.page == Media ? "NO MEDIA ATTACHED" :
                        d.page == Settings ? "RESEARCH VM" : "LOCAL GUEST";
    drawPanel(p, section, title, "SIMULATED DASHBOARD PAGE - NOT AN XBOX SERVICE");
    if (d.page == Media)
    {
        text(p, 52, 169, "OSU1 INVENTORY NOT CHECKED IN THIS GUEST", 1, color(69, 224, 183));
        text(p, 52, 197, "OPEN RECOVERY MONITOR TO CHECK THE INVENTORY", 1, color(139, 162, 183));
    }
    else if (d.page == Settings)
    {
        text(p, 52, 166, "VIRTUAL PROCESSORS", 1, color(139, 162, 183));
        text(p, 52, 183, "8", 2, color(69, 224, 183));
        text(p, 196, 166, "DISPLAY", 1, color(139, 162, 183));
        text(p, 196, 183, "640 X 360", 2, color(69, 224, 183));
        text(p, 392, 166, "NETWORK", 1, color(139, 162, 183));
        text(p, 392, 183, "OFFLINE", 2, color(69, 224, 183));
        auto drawNum = [&](int x, int y, const char *lbl, unsigned val) {
            char buf[12];
            int n = 0;
            if (!val) buf[n++] = '0';
            else {
                char rev[12];
                int r = 0;
                for (unsigned v = val; v; v /= 10) rev[r++] = char('0' + (v % 10));
                while (r) buf[n++] = rev[--r];
            }
            buf[n] = 0;
            text(p, x, y, lbl, 1, color(139, 162, 183));
            text(p, x, y + 17, buf, 2, color(242, 247, 252));
        };
        drawNum(52, 224, "FRAMES", d.frames);
        drawNum(196, 224, "UPTIME S", readProcUint("/proc/uptime", ""));
        drawNum(392, 224, "AVAILABLE MIB", readProcUint("/proc/meminfo", "MemAvailable:") / 1024u);
    }
    else
    {
        text(p, 52, 160, "OFFLINE RESEARCH PROFILE", 1, color(214, 225, 235));
        text(p, 52, 182, "/DATA EXT2 ENTRIES", 1, color(139, 162, 183));
        drawDataEntries(p, 52, 200, d);
    }
}
static void move(Dashboard &d, unsigned key)
{
    if (d.page == Home)
    {
        if (key == 37 && (d.focus & 1)) --d.focus;
        if (key == 39 && !(d.focus & 1)) ++d.focus;
        if (key == 38 && d.focus >= 2) d.focus -= 2;
        if (key == 40 && d.focus < 2) d.focus += 2;
    }
    else if (d.page == Games)
    {
        if (key == 37 && d.game > 0) --d.game;
        if (key == 39 && d.game < 2) ++d.game;
    }
    else if (d.page == Profile)
    {
        if (key == 38 && d.entry > 0) --d.entry;
        if (key == 40 && d.entry + 1 < d.entries) ++d.entry;
    }
    if (key == 8 || key == 'B')
    {
        if (d.page == Demo)
            d.page = Games;
        else if (d.page != Home)
            d.page = Home;
        ++d.backs;
    }
    else if (key == 13)
    {
        if (d.page == Home)
        {
            d.page = d.focus == 0 ? Games : d.focus == 1 ? Media : d.focus == 2 ? Settings : Profile;
            ++d.opens;
        }
        else if (d.page == Games)
        {
            d.page = Demo;
            ++d.opens;
        }
    }
}
static void testPanels(volatile u32 *pixels)
{
    Dashboard d{};
    move(d, 39); // Right, Down, Enter
    move(d, 40);
    move(d, 13);
    draw(pixels, d);
    if (d.page != Profile || d.entries < 0 || d.entries > 4 ||
        (d.entries && pixels[198 * XSX_WIDTH + 46] != color(36, 57, 73)))
        fail("Dashboard profile rendering failed\n");

    // The test disk may have any number of entries. Exercise every visible
    // list length without creating files, including a shrinking directory.
    for (int count = 4; count >= 0; --count)
    {
        setProfileCount(d, count);
        int last = count ? count - 1 : 0;
        if (d.entry > last)
            fail("Dashboard profile selection out of bounds\n");
        for (int i = 0; i < 5; ++i) move(d, 38);
        if (d.entry != 0)
            fail("Dashboard profile upper boundary failed\n");
        for (int i = 0; i < 5; ++i) move(d, 40);
        if (d.entry != last)
            fail("Dashboard profile lower boundary failed\n");
    }
    move(d, 'B');
    move(d, 37); // Left, Enter
    move(d, 13);
    draw(pixels, d);
    if (d.page != Settings || pixels[183 * XSX_WIDTH + 54] != color(69, 224, 183) ||
        !readProcUint("/proc/meminfo", "MemAvailable:"))
        fail("Dashboard settings rendering failed\n");
    logline("Dashboard profile and settings checks passed\n");
}
extern "C" __attribute__((used)) int run(long argc)
{
    const bool test = argc > 1;
    auto *pixels = framebuffer();
    if (test)
        testPanels(pixels);
    Dashboard state{};
    logline("XSX-VM original test dashboard started\n");
    for (;;)
    {
        ++state.frames;
        draw(pixels, state);
        const u32 event = xsx_submit(pixels, XSX_FRAME, 0);
        if (pixels[310 * XSX_WIDTH + XSX_WIDTH - 1] != color(8, 16, 29))
            fail("Dashboard framebuffer readback mismatch\n");
        if (event & 0x80000000u)
        {
            if (test)
            {
                if (state.page != Home || state.focus != 1 || state.opens != 1 || state.backs != 1 ||
                    state.frames != 8)
                    fail("Dashboard navigation regression failed\n");
                logline("Dashboard navigation, framebuffer and return path passed\n");
            }
            xsx_submit(pixels, XSX_CLOSE, 0);
            return 0;
        }
        move(state, event & 255);
    }
}
asm(".global _start\n_start:\nmov (%rsp),%rdi\ncall run\nmov %eax,%edi\nmov $60,%eax\nsyscall\nud2");
