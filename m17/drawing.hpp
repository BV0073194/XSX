#pragma once
static void rect(unsigned char *p, int x, int y, int w, int h, unsigned c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
        {
            auto q = p + 3 * (j * width + i);
            q[0] = c >> 16;
            q[1] = c >> 8;
            q[2] = c;
        }
}
static void label(unsigned char *p, int x, int y, const char *s, unsigned color)
{
    // 3x5 bitmap glyphs
    constexpr char chars[] = "0123456789XSVMCPUROKLABDITYEG ";
    constexpr unsigned glyph[] = {0x7b6f, 0x2c97, 0x73e7, 0x73cf, 0x5bc9, 0x79cf, 0x79ef, 0x7292, 0x7bef,
                                  0x7bcf, 0x5aad, 0x798f, 0x5b6a, 0x5fed, 0x7927, 0x7be4, 0x5b6f, 0x6bad,
                                  0x7b6f, 0x5bad, 0x4927, 0x2bed, 0x6bae, 0x6b6e, 0x7497, 0x7492, 055222, 074747, 074557, 0x0};
    static_assert(sizeof(chars) - 1 == sizeof(glyph) / sizeof(glyph[0]));
    for (; *s; s++, x += 10)
    {
        unsigned n = 0;
        while (chars[n] && chars[n] != *s)
            n++;
        if (!chars[n])
            continue;
        for (int i = 0; i < 15; i++)
            if (glyph[n] & (1 << (14 - i)))
                rect(p, x + i % 3 * 2, y + i / 3 * 2, 2, 2, color);
    }
}
