// Replays a YM2610 write log (NGL_YMLOG prefix.wr, "ymclock port value") through the launcher's ymfm at 16 YM clocks per
// sample, the grid of tools/jt10_sim/tb.cpp, and writes int32 FM+ADPCM left, right and SSG per sample:
//   ymfm_replay <in.wr> <out> <clocks>   (g++ -O2 -std=c++17 -Ithird_party/ymfm/src ymfm_replay.cpp third_party/ymfm/src/ymfm_{opn,adpcm,ssg}.cpp)
#include "ymfm_opn.h"
#include <cstdio>
#include <vector>
struct If : ymfm::ymfm_interface { std::vector<uint8_t> a; uint8_t ymfm_external_read(ymfm::access_class, uint32_t) override { return 0; } };
int main(int c, char **v) {
  If i; ymfm::ym2610 y(i); y.reset(); y.set_fidelity(ymfm::OPN_FIDELITY_MAX);
  FILE *w = fopen(v[1], "r"), *o = fopen(v[2], "wb"); unsigned long long n = strtoull(v[3], 0, 10), wc; int p; unsigned val;
  bool have = fscanf(w, "%llu %d %x", &wc, &p, &val) == 3;
  for (unsigned long long cl = 0; cl < n; cl += 16) {
    while (have && wc < cl + 16) { y.write(p, val); have = fscanf(w, "%llu %d %x", &wc, &p, &val) == 3; }
    ymfm::ym2610::output_data d; y.generate(&d, 1); int32_t r[3] = { d.data[0], d.data[1], d.data[2] }; fwrite(r, 4, 3, o);
  }
}
