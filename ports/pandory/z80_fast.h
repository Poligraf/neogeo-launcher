/* Pandory DX: whole Z80 instructions for the cartridge sound CPU, between two calls of the clock-by-clock core
 * (floooh/chips). The core's state is taken over and handed back at an instruction boundary (step Z80_M1_T2: the
 * opcode is on the bus), so either can go on where the other stopped. The caller guarantees that no interrupt,
 * sound command or timer falls into the clocks it allows; instructions with I/O, EI, DI, HALT and the like are left
 * to the core. The code of the instructions is generated from the core (gen_z80_fast.py). Included by sound.cpp
 * after z80.h; tests/z80_fast_test.cpp compares both. */
#ifndef NGL_Z80_FAST_H
#define NGL_Z80_FAST_H
#define ALWAYS_INLINE inline __attribute__((always_inline))
#define NOINLINE __attribute__((noinline))

static const uint8_t *zf_page[32];           /* 2 KiB pages of the address space as it is mapped now */
static uint8_t *zf_ram;                      /* the 64 KiB array that holds $F800-$FFFF */
static ALWAYS_INLINE uint8_t zf_rd(uint16_t a) { return zf_page[a >> 11][a & 0x7FF]; }
static ALWAYS_INLINE void zf_wr(uint16_t a, uint8_t v) { if (a >= 0xF800) zf_ram[a] = v; }

#define RD(a) zf_rd((uint16_t)(a))
#define WR(a, v) zf_wr((uint16_t)(a), (uint8_t)(v))
#define _cc_nz (!(cpu->f & Z80_ZF))
#define _cc_z  (cpu->f & Z80_ZF)
#define _cc_nc (!(cpu->f & Z80_CF))
#define _cc_c  (cpu->f & Z80_CF)
#define _cc_po (!(cpu->f & Z80_PF))
#define _cc_pe (cpu->f & Z80_PF)
#define _cc_p  (!(cpu->f & Z80_SF))
#define _cc_m  (cpu->f & Z80_SF)
#include "z80_fast.inc"

static NOINLINE int zf_index_run(z80_t *cpu, unsigned op, unsigned idx) { return zf_main_run(cpu, op, idx); }
static ALWAYS_INLINE void zf_refresh(z80_t *cpu, unsigned n) { cpu->r = (uint8_t)((cpu->r & 0x80) | ((cpu->r + n) & 0x7F)); }

/* runs instructions for at most `limit` clocks; returns the clocks used, *pins is as after the last one */
static int z80_run_fast(z80_t *cpu, int limit, uint64_t *pins)
{
    int left = limit;
    unsigned op = zf_rd((uint16_t)(cpu->pc - 1));
    for (;;) {
        int n = zf_main_cycles[op];
        if (n != 255) {
            if (n > left) break;
            zf_refresh(cpu, 1);
            cpu->addr = cpu->hl;
            n = zf_main_run(cpu, op, 0);
        } else if (op == 0xCB) {
            unsigned o2 = zf_rd(cpu->pc), z = o2 & 7;
            n = z != 6 ? 8 : (o2 >> 6) == 1 ? 12 : 15;
            if (n > left) break;
            cpu->pc++;
            zf_refresh(cpu, 2);
            cpu->opcode = (uint8_t)o2;
            if (z != 6) _z80_cb_action(cpu, z, z);
            else {
                cpu->addr = cpu->hl;
                cpu->dlatch = zf_rd(cpu->hl);
                if (_z80_cb_action(cpu, 6, 6)) zf_wr(cpu->hl, cpu->dlatch);
            }
        } else if (op == 0xDD || op == 0xFD) {
            unsigned o2 = zf_rd(cpu->pc), idx = op == 0xDD ? 1 : 2;
            if (o2 == 0xCB) {
                if (23 > left) break;
                cpu->pc++;
                zf_refresh(cpu, 2);
                cpu->addr = (uint16_t)(cpu->hlx[idx].hl + (int8_t)zf_rd(cpu->pc++));
                cpu->wz = cpu->addr;
                cpu->opcode = zf_rd(cpu->pc++);
                cpu->dlatch = zf_rd(cpu->addr);
                n = 20;
                if (_z80_cb_action(cpu, 6, cpu->opcode & 7)) { zf_wr(cpu->addr, cpu->dlatch); n = 23; }
            } else {
                int m = zf_main_cycles[o2], d = _z80_indirect_table[o2] ? 8 : 0;
                if (m == 255 || 4 + m + d > left) break;
                cpu->pc++;
                zf_refresh(cpu, 2);
                cpu->addr = cpu->hlx[idx].hl;
                if (d) { cpu->addr = (uint16_t)(cpu->addr + (int8_t)zf_rd(cpu->pc++)); cpu->wz = cpu->addr; }
                if (o2 == 0x36) { cpu->dlatch = zf_rd(cpu->pc++); zf_wr(cpu->addr, cpu->dlatch); n = 19; }
                else { cpu->hlx_idx = (uint8_t)idx; n = 4 + d + zf_index_run(cpu, o2, idx); cpu->hlx_idx = 0; }   /* _z80_add16() reads it */
            }
        } else if (op == 0xED) {
            unsigned o2 = zf_rd(cpu->pc);
            int m = zf_ed_cycles[o2];
            if (m == 255 || 4 + m > left) break;
            cpu->pc++;
            zf_refresh(cpu, 2);
            n = 4 + zf_ed_run(cpu, o2);
        } else break;
        left -= n;
        op = zf_rd(cpu->pc++);                      /* the next opcode's fetch ends this instruction */
    }
    if (left != limit)
        *pins = (*pins & ~(Z80_CTRL_PIN_MASK | Z80_RETI | 0xFFFFFFULL)) | Z80_M1 | Z80_MREQ | Z80_RD |
                (uint64_t)op << 16 | (uint16_t)(cpu->pc - 1);
    return limit - left;
}
#undef RD
#undef WR
#endif
