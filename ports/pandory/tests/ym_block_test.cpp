/* ym2610::ngl_advance() against ym2610::generate(): random register writes on two chips, every output sample, the
 * status flags and the whole saved state must be the same.
 *   Y=../../../third_party/ymfm/src; g++ -O2 -I$Y ym_block_test.cpp $Y/ymfm_opn.cpp $Y/ymfm_adpcm.cpp $Y/ymfm_ssg.cpp -o t && ./t [seeds] */
#include "ymfm_opn.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
static uint32_t rs;
static uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static uint8_t rom[1 << 16];
struct If : ymfm::ymfm_interface {
    uint8_t ymfm_external_read(ymfm::access_class, uint32_t a) override { return rom[a & 0xFFFF]; }
    void expire(uint32_t t) { m_engine->engine_timer_expired(t); }
};
int main(int argc, char **argv)
{
    int seeds = argc > 1 ? atoi(argv[1]) : 200;
    unsigned long long samples = 0, loud = 0, ssgn = 0;
    unsigned eosn = 0;
    for (int seed = 1; seed <= seeds; seed++) {
        rs = seed * 0x9E3779B9u | 1;
        for (auto &b : rom) b = rnd() >> 11;
        If ia, ib;
        ymfm::ym2610 a(ia), b(ib);
        a.reset(); b.reset();
        auto wr = [&](int hi, int reg, int v) {
            a.write(hi * 2, reg); a.write(hi * 2 + 1, v); b.write(hi * 2, reg); b.write(hi * 2 + 1, v);
        };
        /* a playable start, so that most of it is heard: levels, rates, pans */
        for (int hi = 0; hi < 2; hi++) for (int r = 0x30; r < 0x90; r++) if ((r & 3) != 3) wr(hi, r, (r & 0xF0) == 0x40 ? rnd() & 0x1F : rnd() & 0xFF);
        for (int hi = 0; hi < 2; hi++) for (int r = 0; r < 3; r++) { wr(hi, 0xB0 + r, rnd()); wr(hi, 0xB4 + r, 0xC0 | rnd()); }
        bool lfo = seed % 3 == 0, ssgeg = seed % 4 == 0, noise = seed % 5 == 0;
        wr(1, 1, 0x3F); wr(0, 7, 0x38); wr(0, 0x1B, 0xFF); wr(0, 0x11, 0xC0);
        std::vector<int16_t> fm(2 * 2000); std::vector<uint16_t> ssg(9000);
        for (int step = 0; step < 300; step++) {
            for (int k = rnd() % 6; k > 0; k--) {
                uint32_t v = rnd() & 0xFF;
                switch (rnd() % 14) {
                case 0: case 1: wr(0, 0x28, v); break;
                case 2: case 3: { int hi = rnd() & 1, c = rnd() % 3; wr(hi, 0xA4 + c, v & 0x3F); wr(hi, 0xA0 + c, rnd()); break; }
                case 4: { int r = 0x30 + rnd() % 0x60; wr(rnd() & 1, r, v); break; }
                case 5: { int c = rnd() % 3; wr(rnd() & 1, 0xB0 + c, v); break; }
                case 6: if (lfo) wr(0, 0x22, v & 15); else wr(rnd() & 1, 0xB4 + rnd() % 3, v); break;
                case 7: if (ssgeg) wr(rnd() & 1, 0x90 + rnd() % 16, v & 15); break;
                case 8: case 9: { int r = rnd() % 11; if (r == 7 && !noise) v |= 0x38; if (r >= 8 && !noise) v &= 15; if (r < 6 && (r & 1) && (v & 0x80)) v = 0; wr(0, r, v); break; }
                case 10: if (noise) wr(0, 11 + rnd() % 3, rnd() % 3 ? v & 15 : v); break;
                case 11: { int c = rnd() % 6, st = rnd() & 0x3F; wr(1, 0x08 + c, v); wr(1, 0x10 + c, st); wr(1, 0x18 + c, 0); wr(1, 0x20 + c, st + rnd() % 4); wr(1, 0x28 + c, 0); wr(1, 0, 1 << c); break; }
                case 12: if (rnd() & 1) { int st = rnd() & 0x3F; wr(0, 0x12, st); wr(0, 0x13, 0); wr(0, 0x14, st + rnd() % 3); wr(0, 0x15, 0); wr(0, 0x19, v); wr(0, 0x1A, rnd()); wr(0, 0x10, rnd() & 1 ? 0x80 : 0x90); }
                         else wr(0, 0x10, rnd() & 1); break;
                case 13: if (rnd() & 1) wr(0, 0x27, v & 0xC0); else wr(0, 0x1C, v); break;
                }
            }
            if (rnd() % 8 == 0) { ia.expire(0); ib.expire(0); }          /* CSM key-on */
            uint32_t n = rnd() % 10 == 0 ? rnd() % 9000 : rnd() % 700;
            int32_t l, r, s; b.ngl_last(l, r, s);
            uint32_t idx = b.ngl_sampindex(), r9 = idx % 9, r2 = idx & 1;
            ymfm::ym2610::ngl_sink sink = { fm.data(), 0, ssg.data(), 0 };
            b.ngl_advance(n, sink);
            for (uint32_t k = 0; k < n; k++) {
                ymfm::ym2610::output_data o; a.generate(&o, 1);
                uint32_t jf = (r9 + k) / 9 + (r9 == 0), js = (r2 + k) / 2 + (r2 == 0);
                int32_t L = jf ? fm[2 * jf - 2] : l, R = jf ? fm[2 * jf - 1] : r, S = (js ? ssg[js - 1] : s) * 2 / 3;
                if (o.data[0] != L || o.data[1] != R || o.data[2] != S) {
                    printf("FAIL seed %d step %d sample %u of %u: %d %d %d, block %d %d %d\n", seed, step, k, n, o.data[0], o.data[1], o.data[2], L, R, S);
                    return 1;
                }
                loud += L != 0; ssgn += S != 0;
            }
            samples += n;
            int ea = a.read(2), eb = b.read(2); eosn += ea != 0;
            if (ea != eb || a.read(0) != b.read(0)) { printf("FAIL seed %d step %d: status %02x, block %02x\n", seed, step, ea, eb); return 1; }
            std::vector<uint8_t> sa, sb;
            { ymfm::ymfm_saved_state x(sa, true); a.save_restore(x); } { ymfm::ymfm_saved_state x(sb, true); b.save_restore(x); }
            if (sa != sb) { size_t q = 0; while (sa[q] == sb[q]) q++; printf("FAIL seed %d step %d: state byte %zu of %zu\n", seed, step, q, sa.size()); return 1; }
        }
    }
    printf("ok: %d seeds, %llu samples, FM/ADPCM heard in %llu, SSG in %llu, end flags %u times\n", seeds, samples, loud, ssgn, eosn);
    return loud && ssgn && eosn ? 0 : 1;
}
