/* Rewind, see rewind.h. The newest state is kept whole (cur); each older one is cur XOR the stored differences,
 * newest first. A difference holds the older state's size, a list of [zero words][literal words][the XORed
 * literals] (8-byte words) over the common length, the remaining bytes, and the older state's bytes beyond the
 * newer one's end (states differ by a few bytes now and then: a record of variable length). */
#include "rewind.h"
#include "savestate.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { RW_MAX = 40000 };                       /* about 11 minutes at 59.6 Hz */
static const size_t RW_BUDGET = 192u << 20;    /* bytes of differences */

typedef struct { uint8_t *d; size_t n; } rw_diff;
static rw_diff ring[RW_MAX];
static int head, count;                        /* head: the next slot to write */
static size_t bytes;
static uint8_t *cur, *tmp, *enc;
static size_t cur_size, cur_cap, tmp_size, tmp_cap, enc_cap;
static bool have;

static void drop_oldest(void)
{
    int i = (head - count + RW_MAX) % RW_MAX;
    bytes -= ring[i].n;
    free(ring[i].d); ring[i].d = NULL; ring[i].n = 0;
    count--;
}

void rewind_reset(void)
{
    while (count) drop_oldest();
    head = 0;
    have = false;
}

size_t rewind_bytes(void) { return bytes; }
double rewind_seconds(void) { return count / 59.6; }

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* the difference from b (the newer state, nb bytes) back to a (the older one, na bytes) into enc: na, then a XOR b
   over the common length, then the bytes of a beyond it; returns its length */
static size_t encode(const uint8_t *a, size_t na, const uint8_t *b, size_t nb)
{
    size_t size = na < nb ? na : nb;
    size_t words = size / 8, o = 0, w = 0;
    size_t need = 8 + size + 16 + (words / 2 + 1) * 8 + (na - size);
    if (need > enc_cap) { uint8_t *e = realloc(enc, need); if (!e) return 0; enc = e; enc_cap = need; }
    uint64_t n64 = na;
    memcpy(enc, &n64, 8); o = 8;
    while (w < words) {
        size_t z = w;
        while (z < words) { uint64_t x, y; memcpy(&x, a + z * 8, 8); memcpy(&y, b + z * 8, 8); if (x != y) break; z++; }
        size_t l = z;
        while (l < words) {
            uint64_t x, y; memcpy(&x, a + l * 8, 8); memcpy(&y, b + l * 8, 8);
            if (x == y) {   /* a single equal word inside changes stays literal (shorter than a new run) */
                uint64_t x2 = 0, y2 = 1;
                if (l + 1 < words) { memcpy(&x2, a + l * 8 + 8, 8); memcpy(&y2, b + l * 8 + 8, 8); }
                if (x2 == y2 || l + 1 >= words) break;
            }
            l++;
        }
        put32(enc + o, (uint32_t)(z - w)); put32(enc + o + 4, (uint32_t)(l - z)); o += 8;
        for (size_t k = z; k < l; k++) {
            uint64_t x, y; memcpy(&x, a + k * 8, 8); memcpy(&y, b + k * 8, 8);
            x ^= y; memcpy(enc + o, &x, 8); o += 8;
        }
        w = l;
    }
    put32(enc + o, 0xFFFFFFFFu); o += 4;   /* end of the word runs */
    for (size_t k = words * 8; k < size; k++) enc[o++] = a[k] ^ b[k];
    memcpy(enc + o, a + size, na - size); o += na - size;
    return o;
}

/* cur (the newer state) back to the older one */
static bool apply(const uint8_t *d, size_t n)
{
    uint64_t na;
    memcpy(&na, d, 8);
    if (na > cur_cap) { uint8_t *c = realloc(cur, na); if (!c) return false; cur = c; cur_cap = na; }
    size_t size = na < cur_size ? na : cur_size, words = size / 8, w = 0, o = 8;
    while (o + 4 <= n && get32(d + o) != 0xFFFFFFFFu) {
        uint32_t z = get32(d + o), l = get32(d + o + 4);
        o += 8;
        w += z;
        for (uint32_t k = 0; k < l && w < words; k++, w++, o += 8) {
            uint64_t x, y; memcpy(&x, cur + w * 8, 8); memcpy(&y, d + o, 8); x ^= y; memcpy(cur + w * 8, &x, 8);
        }
    }
    o += 4;
    for (size_t k = words * 8; k < size && o < n; k++) cur[k] ^= d[o++];
    if (na > size) memcpy(cur + size, d + o, na - size);
    cur_size = na;
    return true;
}

bool rewind_record(void)
{
    if (!state_keep(&tmp, &tmp_size, &tmp_cap)) return false;
    if (!have) rewind_reset();
    else {
        size_t n = encode(cur, cur_size, tmp, tmp_size);
        if (!n) return false;
        uint8_t *d = malloc(n);
        if (!d) return false;
        memcpy(d, enc, n);
        if (count == RW_MAX) drop_oldest();
        ring[head].d = d; ring[head].n = n;
        head = (head + 1) % RW_MAX;
        count++;
        bytes += n;
        while (bytes > RW_BUDGET && count > 1) drop_oldest();
    }
    uint8_t *s = cur; size_t c = cur_cap;   /* the new state becomes cur */
    cur = tmp; cur_cap = tmp_cap; cur_size = tmp_size;
    tmp = s; tmp_cap = c;
    have = true;
    return true;
}

bool rewind_step(void)
{
    if (!have || !count) return false;
    head = (head - 1 + RW_MAX) % RW_MAX;
    bool ok = apply(ring[head].d, ring[head].n);
    bytes -= ring[head].n;
    free(ring[head].d); ring[head].d = NULL; ring[head].n = 0;
    count--;
    if (!ok) { rewind_reset(); return false; }
    return state_put_back(cur, cur_size);
}
