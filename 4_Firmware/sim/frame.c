/* Reading the hexadecimal bytes of the lens traces (4_Firmware/traces); the frame codec is in
 * components/phy/phy_common.c. Linked into the programs of the 4_Firmware/ suite (sim/test/programs.sh). */
#include "frame.h"

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

size_t fr_hex(const char *s, uint8_t *out, size_t cap)
{
    size_t n = 0;
    for (;;) {
        int h, l;
        while (*s == ' ') s++;
        if (!*s) return n;
        h = hexval(s[0]);
        l = h < 0 ? -1 : hexval(s[1]);
        if (h < 0 || l < 0 || n >= cap || (s[2] != ' ' && s[2] != 0)) return 0;
        out[n++] = (uint8_t)(h << 4 | l);
        s += 2;
    }
}
