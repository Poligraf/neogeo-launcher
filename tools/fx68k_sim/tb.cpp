// fx68k testbench (ijor/fx68k, GPL, not part of this repository): runs 68000 words at $400 with zero-wait memory
// (NOP everywhere, autovectors to $600) and prints every bus cycle (cycle of AS, R/W, address, program space) and IACK.
// IPL_FROM=<cycle>: interrupt level 1 from that cycle on; IPL_HALF: set it between phi1 and phi2.
// IPL3_FROM=<cycle>: level 3 from that cycle on (handler $700); the level 1 handler is then NOPs. See lead_nested.py.
#include "Vfx68k.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
static uint16_t mem[0x8000];   // 64 KiB, word addressed
static Vfx68k *t;
static void tick(int p1, int p2) { t->enPhi1 = p1; t->enPhi2 = p2; t->clk = 0; t->eval(); t->clk = 1; t->eval(); }
int main(int argc, char **argv)
{
    Verilated::commandArgs(argc, argv);
    // program: argv[1] = hex words at $400, separated by spaces
    for (auto &w : mem) w = 0x4E71;              // NOP everywhere
    mem[0] = 0; mem[1] = 0x1000;                  // SSP
    mem[2] = 0; mem[3] = 0x0400;                  // PC
    for (int v = 24; v < 32; v++) { mem[v*2] = 0; mem[v*2+1] = 0x0600; }   // autovectors -> $600
    mem[0x600/2] = 0x60FE;                        // handler: bra.s *
    int ipl3 = getenv("IPL3_FROM") ? atoi(getenv("IPL3_FROM")) : -1;
    unsigned last = ipl3 < 0 ? 0x600 : 0x700;     // stop at this handler
    if (ipl3 >= 0) { mem[27*2+1] = 0x0700; mem[0x700/2] = 0x60FE; mem[0x600/2] = 0x4E71; }
    int a = 0x400 / 2;
    for (int i = 1; i < argc; i++) if (argv[i][0] != '+') mem[a++] = (uint16_t)strtoul(argv[i], 0, 16);
    t = new Vfx68k;
    t->HALTn = 1; t->DTACKn = 1; t->VPAn = 1; t->BERRn = 1; t->BRn = 1; t->BGACKn = 1;
    t->IPL0n = 1; t->IPL1n = 1; t->IPL2n = 1; t->iEdb = 0;
    t->extReset = 1; t->pwrUp = 1;
    for (int i = 0; i < 40; i++) { tick(1, 0); tick(0, 1); }
    t->extReset = 0; t->pwrUp = 0;
    int ipl_from = getenv("IPL_FROM") ? atoi(getenv("IPL_FROM")) : 0;
    long cyc = 0; int lastAS = 1;
    for (; cyc < 3000; cyc++) {
        if (cyc >= ipl_from && !getenv("IPL_HALF")) { t->IPL0n = 0; }
        if (ipl3 >= 0 && cyc >= ipl3) { t->IPL0n = 0; t->IPL1n = 0; }
        tick(1, 0);
        // bus: zero wait
        bool as = !t->ASn;
        bool iack = t->FC0 && t->FC1 && t->FC2;
        uint32_t addr = (uint32_t)t->eab << 1;
        if (as) {
            if (iack) { t->VPAn = 0; t->DTACKn = 1; }
            else {
                t->DTACKn = 0;
                if (t->eRWn) t->iEdb = mem[(addr >> 1) & 0x7FFF];
                else {
                    uint16_t d = t->oEdb, &m = mem[(addr >> 1) & 0x7FFF];
                    if (!t->UDSn && !t->LDSn) m = d;
                    else if (!t->UDSn) m = (m & 0xFF) | (d & 0xFF00);
                    else if (!t->LDSn) m = (m & 0xFF00) | (d & 0xFF);
                }
            }
            if (lastAS) {
                if (iack) printf("%5ld IACK\n", cyc);
                else if (t->eRWn) printf("%5ld R %06x%s\n", cyc, addr, (t->FC1 && !t->FC0) ? " (prog)" : "");
            }
        } else { t->DTACKn = 1; t->VPAn = 1; }
        if (cyc >= ipl_from && getenv("IPL_HALF")) t->IPL0n = 0;   // between phi1 and phi2
        tick(0, 1);
        if (as && !t->eRWn && !iack && lastAS) printf("%5ld W %06x = %04x\n", cyc, addr, t->oEdb);
        lastAS = !as;
        if (addr == last && as && t->eRWn) { printf("handler reached\n"); break; }
    }
    if (ipl3 >= 0) printf("nested PC=%04x%04x\n", mem[0xFF6/2], mem[0xFF8/2]);
    // stacked PC (pushed below $1000)
    printf("stacked SR=%04x PC=%04x%04x\n", mem[0xFFA/2], mem[0xFFC/2], mem[0xFFE/2]);
    delete t;
    return 0;
}
