// Replays a YM2610 write log of the launcher (NGL_YMLOG) through the jt10 of the MiSTer NeoGeo core (Verilator
// model Vjt10) and writes its outputs every 16 YM clocks, the sample grid of ymfm at maximum fidelity.
//   replay <prefix> <clocks>   reads prefix.wr ("ymclock port value"), prefix.va / prefix.vb (ADPCM-A / -B data),
//   writes prefix.jt: int16 snd_left, snd_right, fm_snd, uint16 psg_snd per sample.
// One model clock is one YM clock (the core runs jt10 at 48 MHz with an 8 MHz clock enable).
#include "Vjt10.h"
#include "verilated.h"
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

static std::vector<uint8_t> load(const std::string &p)
{
    std::vector<uint8_t> d;
    if (FILE *f = fopen(p.c_str(), "rb")) {
        fseek(f, 0, SEEK_END); d.resize((size_t)ftell(f)); fseek(f, 0, SEEK_SET);
        if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
        fclose(f);
    }
    return d;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: replay <prefix> <clocks>\n"); return 1; }
    std::string pre = argv[1];
    uint64_t clocks = strtoull(argv[2], nullptr, 10);
    auto va = load(pre + ".va"), vb = load(pre + ".vb");
    FILE *wr = fopen((pre + ".wr").c_str(), "r");
    FILE *out = fopen((pre + ".jt").c_str(), "wb");
    if (!wr || !out || va.empty()) { fprintf(stderr, "missing input\n"); return 1; }
    Verilated::commandArgs(argc, argv);
    Vjt10 *m = new Vjt10;
    m->cen = 1; m->cs_n = 1; m->wr_n = 1; m->addr = 0; m->din = 0;
    m->snd_enable = 0xF; m->ch_enable = 0x3F;
    m->rst = 1;
    for (int i = 0; i < 64; i++) { m->clk = 0; m->eval(); m->clk = 1; m->eval(); }
    m->rst = 0;
    unsigned long long wclk = 0; int wport = 0; unsigned wval = 0;
    bool have = fscanf(wr, "%llu %d %x", &wclk, &wport, &wval) == 3;
    uint32_t a_addr = 0, b_addr = 0;
    for (uint64_t c = 0; c < clocks; c++) {
        bool w = have && wclk <= c;
        m->cs_n = !w; m->wr_n = !w;
        if (w) { m->addr = (uint8_t)wport; m->din = (uint8_t)wval; }
        /* ROM data one clock after the address, as from a synchronous memory */
        m->adpcma_data = a_addr < va.size() ? va[a_addr] : 0;
        m->adpcmb_data = b_addr < vb.size() ? vb[b_addr] : (vb.empty() && b_addr < va.size() ? va[b_addr] : 0);
        m->clk = 0; m->eval(); m->clk = 1; m->eval();
        a_addr = ((uint32_t)m->adpcma_bank << 20) | m->adpcma_addr;
        b_addr = m->adpcmb_addr;
        if (w) have = fscanf(wr, "%llu %d %x", &wclk, &wport, &wval) == 3;
        if (c % 16 == 15) {
            int16_t v[4] = { (int16_t)m->snd_left, (int16_t)m->snd_right, (int16_t)m->fm_snd, (int16_t)m->psg_snd };
            fwrite(v, 2, 4, out);
        }
    }
    fclose(out); fclose(wr);
    m->final(); delete m;
    return 0;
}
