/* z80_fast.h against the clock-by-clock core it is generated from: random programs, registers and clock limits. After
 * every stretch the clocks, all registers, the pins and the memory must be the same, and at the end every
 * instruction the fast path handles must have been run.
 *   g++ -O2 -I../../../third_party/chips -I.. z80_fast_test.cpp -o t && ./t [rounds] */
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#define CHIPS_IMPL
#include "chips/z80.h"
#include "z80_fast.h"
static uint32_t rs = 0x12345677;
static uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static uint8_t m0[65536], mf[65536], ms[65536];
static unsigned seen[5][256];
static uint64_t tick(z80_t *c, uint64_t p)
{
    p = z80_tick(c, p);
    if (p & Z80_MREQ) {
        uint16_t a = Z80_GET_ADDR(p);
        if (p & Z80_RD) { Z80_SET_DATA(p, ms[a]); }
        else if ((p & Z80_WR) && a >= 0xF800) ms[a] = Z80_GET_DATA(p);
    }
    return p;
}
int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 3000, total = 0, stretches = 0;
    zf_ram = mf;
    for (int i = 0; i < 32; i++) zf_page[i] = mf + i * 0x800;
    for (long r = 0; r < rounds; r++) {
        for (auto &b : m0) b = rnd() >> 9;
        for (int i = 0; i < 9000; i++) {            /* more prefixed instructions than chance gives */
            static const uint8_t pre[4] = { 0xCB, 0xDD, 0xED, 0xFD };
            uint16_t a = rnd(); m0[a] = pre[rnd() & 3];
            if (m0[a] == 0xED) m0[(uint16_t)(a + 1)] = rnd() & 1 ? 0x40 + rnd() % 0x40 : 0xA0 + rnd() % 0x20;
            else if ((m0[a] == 0xDD || m0[a] == 0xFD) && !(rnd() & 3)) m0[(uint16_t)(a + 1)] = 0xCB;
        }
        memcpy(mf, m0, 65536); memcpy(ms, m0, 65536);
        for (int k = 0; k < 600; k++) {
            z80_t a; uint64_t p = z80_init(&a);
            p = z80_prefetch(&a, rnd());
            p = tick(&a, p);
            a.af = rnd(); a.bc = rnd(); a.de = rnd(); a.hl = rnd(); a.ix = rnd(); a.iy = rnd(); a.wz = rnd(); a.sp = rnd();
            a.af2 = rnd(); a.bc2 = rnd(); a.de2 = rnd(); a.hl2 = rnd(); a.i = rnd(); a.r = rnd();
            if (rnd() & 1) { a.hl |= 0xF800; a.sp |= 0xF800; a.ix |= 0xF800; }
            z80_t b = a; uint64_t q = p;
            uint16_t start = a.pc - 1;
            int limit = rnd() % 5 ? rnd() % 40 : rnd() % 600;
            uint8_t o1 = ms[start], o2 = ms[(uint16_t)(start + 1)];
            int n = z80_run_fast(&b, limit, &q);
            for (int c = 0; c < n; c++) p = tick(&a, p);
            if (n) {
                seen[0][o1]++;
                if (o1 == 0xCB) seen[1][o2]++;
                if (o1 == 0xED) seen[2][o2]++;
                if (o1 == 0xDD || o1 == 0xFD) { seen[3][o2]++; if (o2 == 0xCB) seen[4][ms[(uint16_t)(start + 3)]]++; }
            }
            total += n; stretches++;
#define SAME(f) if (a.f != b.f) { printf("FAIL %02X %02X at %04X, limit %d, ran %d: " #f " core %llx fast %llx\n", o1, o2, start, limit, n, (unsigned long long)a.f, (unsigned long long)b.f); return 1; }
            SAME(step) SAME(pc) SAME(af) SAME(bc) SAME(de) SAME(hl) SAME(ix) SAME(iy) SAME(wz) SAME(sp) SAME(af2) SAME(bc2)
            SAME(de2) SAME(hl2) SAME(i) SAME(r) SAME(im) SAME(iff1) SAME(iff2) SAME(int_bits) SAME(hlx_idx) SAME(prefix_active)
            if (n > limit) { printf("FAIL %02X %02X: ran %d of %d\n", o1, o2, n, limit); return 1; }
            if (n && p != q) { printf("FAIL %02X %02X: pins core %llx fast %llx\n", o1, o2, (unsigned long long)p, (unsigned long long)q); return 1; }
            if (memcmp(mf + 0xF800, ms + 0xF800, 0x800)) { printf("FAIL %02X %02X at %04X, ran %d: memory\n", o1, o2, start, n); return 1; }
        }
    }
    int missing = 0;
    for (int o = 0; o < 256; o++) {
        if (zf_main_cycles[o] != 255 && (!seen[0][o] || !seen[3][o])) missing++, printf("not run: %02X\n", o);
        if (zf_ed_cycles[o] != 255 && !seen[2][o]) missing++, printf("not run: ED %02X\n", o);
        if (!seen[1][o] || !seen[4][o]) missing++, printf("not run: CB / DD d CB %02X\n", o);
    }
    printf("%s: %ld stretches, %ld clocks\n", missing ? "FAIL" : "ok", stretches, total);
    return missing != 0;
}
