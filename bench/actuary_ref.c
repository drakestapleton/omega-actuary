/* SPDX-License-Identifier: Apache-2.0
 * bench/actuary_ref.c: C reference implementation (gcc -O3 -mcpu=native)
 * Bit-for-bit identical pricing, claims adjudication, FIPS 180-4 SHA-256 Merkle tree,
 * algebraic delta + full-rescan baselines, and 100,000-trial SplitMix64 Solvency II MC.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
    AC_N = 65536,
    AC_NODES = 131072,
    AC_BATCHES = 100,
    AC_MUT5 = 3277,
    AC_MUT1 = 656,
    AC_MC_TRIALS = 100000,
    AC_HEAP_K = 500
};

static const uint64_t AC_INIT_SEED = 0x4f4d454741414354ULL;
static const uint64_t AC_MUT_SEED  = 0x52454e4557414c31ULL;
static const uint64_t AC_MC_SALT   = 0x534f4c56454e4359ULL;

static const int64_t TRATE[8] = {120, 165, 225, 310, 425, 580, 790, 1080};
static const int64_t TIBNR[8] = {450, 600, 800, 1050, 1350, 1700, 2150, 2700};
static const int64_t RLOAD[8] = {9500, 10500, 13800, 12900, 10000, 11800, 13200, 9200};
static const int64_t PMULT[4] = {9800, 10400, 12600, 11500};
static const int64_t PCOIN[4] = {9000, 8500, 8000, 9500};

static const uint32_t SHA_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static const uint32_t SHA_IV[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
};

static uint64_t g_tier[AC_N], g_reg[AC_N], g_peril[AC_N], g_stat[AC_N], g_ver[AC_N];
static int64_t  g_sum[AC_N], g_ded[AC_N], g_clm[AC_N];
static int64_t  g_prem[AC_N], g_paid[AC_N], g_res[AC_N], g_exp[AC_N];

static int64_t  g_tot[6], g_texp[8], g_tres[8], g_tprem[8], g_rexp[8], g_rres[8], g_pexp[4];
static uint32_t g_tree[AC_NODES * 8];
static uint8_t  g_dmark[AC_NODES];
static uint64_t g_dq0[AC_N], g_dq1[AC_N];
static uint64_t g_dlen;

static uint64_t g_rng;
static int64_t  g_heap[AC_HEAP_K];
static int64_t  g_mcres[6];

static inline uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static inline uint64_t sm64(void) {
    uint64_t s = g_rng + 0x9e3779b97f4a7c15ULL;
    g_rng = s;
    uint64_t z = (s ^ (s >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static inline uint32_t rotr32(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

static void sha_compress(uint32_t st[8], uint32_t w[64]) {
    for (int i = 16; i < 64; i++) {
        uint32_t w2 = w[i - 2];
        uint32_t s1 = rotr32(w2, 17) ^ rotr32(w2, 19) ^ (w2 >> 10);
        uint32_t w15 = w[i - 15];
        uint32_t s0 = rotr32(w15, 7) ^ rotr32(w15, 18) ^ (w15 >> 3);
        w[i] = s1 + w[i - 7] + s0 + w[i - 16];
    }
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3];
    uint32_t e = st[4], f = st[5], g = st[6], h = st[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25))
                    + ((e & f) ^ ((~e) & g)) + SHA_K[i] + w[i];
        uint32_t t2 = (rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22))
                    + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d;
    st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}

static inline void put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline void put_u64le(uint8_t *p, uint64_t v) {
    put_u32le(p, (uint32_t)(v & 0xffffffffu));
    put_u32le(p + 4, (uint32_t)(v >> 32));
}

static void hash_leaf(uint64_t idx) {
    uint8_t lb[64];
    lb[0] = 0;
    lb[1] = (uint8_t)((g_tier[idx] << 4) | g_reg[idx]);
    lb[2] = (uint8_t)((g_peril[idx] << 4) | g_stat[idx]);
    put_u32le(lb + 3, (uint32_t)g_ver[idx]);
    put_u64le(lb + 7, (uint64_t)g_sum[idx]);
    put_u64le(lb + 15, (uint64_t)g_ded[idx]);
    put_u64le(lb + 23, (uint64_t)g_clm[idx]);
    put_u64le(lb + 31, (uint64_t)g_prem[idx]);
    put_u64le(lb + 39, (uint64_t)g_paid[idx]);
    put_u64le(lb + 47, (uint64_t)g_res[idx]);
    lb[55] = 0x80;
    memset(lb + 56, 0, 6);
    lb[62] = 0x01;
    lb[63] = 0xb8;
    uint32_t w[64];
    for (int i = 0; i < 14; i++) {
        w[i] = ((uint32_t)lb[i*4] << 24) | ((uint32_t)lb[i*4+1] << 16)
             | ((uint32_t)lb[i*4+2] << 8) | (uint32_t)lb[i*4+3];
    }
    w[14] = 0;
    w[15] = 440;
    uint32_t st[8];
    memcpy(st, SHA_IV, sizeof(st));
    sha_compress(st, w);
    memcpy(&g_tree[(AC_N + idx) * 8], st, sizeof(st));
}

static void hash_node(uint64_t p) {
    const uint32_t *L = &g_tree[(p << 1) * 8];
    const uint32_t *R = &g_tree[((p << 1) | 1u) * 8];
    uint32_t w[64];
    w[0] = 0x01000000u | (L[0] >> 8);
    for (int j = 0; j < 7; j++) w[j + 1] = (L[j] << 24) | (L[j + 1] >> 8);
    w[8] = (L[7] << 24) | (R[0] >> 8);
    for (int j = 0; j < 7; j++) w[j + 9] = (R[j] << 24) | (R[j + 1] >> 8);
    uint32_t st[8];
    memcpy(st, SHA_IV, sizeof(st));
    sha_compress(st, w);
    w[0] = (R[7] << 24) | 0x00800000u;
    for (int j = 1; j < 15; j++) w[j] = 0;
    w[15] = 520;
    sha_compress(st, w);
    memcpy(&g_tree[p * 8], st, sizeof(st));
}

static void price_policy(uint64_t idx) {
    uint64_t st = g_stat[idx];
    if (st == 0) {
        g_prem[idx] = g_paid[idx] = g_res[idx] = g_exp[idx] = 0;
        return;
    }
    uint64_t tr = g_tier[idx], rg = g_reg[idx], pr = g_peril[idx];
    int64_t si = g_sum[idx], dd = g_ded[idx], cl = g_clm[idx];
    int64_t base = (si * TRATE[tr]) / 10000;
    int64_t areg = (base * RLOAD[rg]) / 10000;
    int64_t prem = (areg * PMULT[pr]) / 10000;
    int64_t paid = 0;
    if (cl > dd) {
        int64_t exc = cl - dd;
        int64_t cap = exc > si ? si : exc;
        paid = (cap * PCOIN[pr]) / 10000;
    }
    int64_t ibnr = (prem * TIBNR[tr]) / 10000;
    int64_t cres = paid;
    if (st == 3) cres = paid + (paid * 1000) / 10000;
    int64_t exp = si - dd;
    if (exp < 0) exp = 0;
    g_prem[idx] = prem;
    g_paid[idx] = paid;
    g_res[idx]  = ibnr + cres;
    g_exp[idx]  = exp;
}

static void delta_sub(uint64_t idx) {
    int64_t pr = g_prem[idx], pd = g_paid[idx], rs = g_res[idx], ex = g_exp[idx];
    g_tot[0] -= pr; g_tot[1] -= pd; g_tot[2] -= rs; g_tot[3] -= ex;
    uint64_t st = g_stat[idx];
    if (st != 0) g_tot[4] -= 1;
    if (st == 3) g_tot[5] -= 1;
    uint64_t tr = g_tier[idx], rg = g_reg[idx], pe = g_peril[idx];
    g_texp[tr] -= ex; g_tres[tr] -= rs; g_tprem[tr] -= pr;
    g_rexp[rg] -= ex; g_rres[rg] -= rs;
    g_pexp[pe] -= ex;
}

static void delta_add(uint64_t idx) {
    int64_t pr = g_prem[idx], pd = g_paid[idx], rs = g_res[idx], ex = g_exp[idx];
    g_tot[0] += pr; g_tot[1] += pd; g_tot[2] += rs; g_tot[3] += ex;
    uint64_t st = g_stat[idx];
    if (st != 0) g_tot[4] += 1;
    if (st == 3) g_tot[5] += 1;
    uint64_t tr = g_tier[idx], rg = g_reg[idx], pe = g_peril[idx];
    g_texp[tr] += ex; g_tres[tr] += rs; g_tprem[tr] += pr;
    g_rexp[rg] += ex; g_rres[rg] += rs;
    g_pexp[pe] += ex;
}

static void full_rescan(void) {
    memset(g_tot, 0, sizeof(g_tot));
    memset(g_texp, 0, sizeof(g_texp));
    memset(g_tres, 0, sizeof(g_tres));
    memset(g_tprem, 0, sizeof(g_tprem));
    memset(g_rexp, 0, sizeof(g_rexp));
    memset(g_rres, 0, sizeof(g_rres));
    memset(g_pexp, 0, sizeof(g_pexp));
    for (uint64_t i = 0; i < AC_N; i++) {
        price_policy(i);
        delta_add(i);
        hash_leaf(i);
    }
    for (uint64_t p = AC_N - 1; p > 0; p--) hash_node(p);
}

static void init_portfolio(void) {
    g_rng = AC_INIT_SEED;
    for (uint64_t i = 0; i < AC_N; i++) {
        uint64_t r0 = sm64(), r1 = sm64();
        g_tier[i]  = r0 & 7u;
        g_reg[i]   = (r0 >> 3) & 7u;
        g_peril[i] = (r0 >> 6) & 3u;
        uint64_t st = 1;
        if (((r0 >> 8) & 31u) == 0) st = 0;
        else if (((r0 >> 13) & 15u) == 0) st = 3;
        g_stat[i] = st;
        g_ver[i]  = 1;
        int64_t si = 5000000LL + (int64_t)((r0 >> 17) & 268435455ULL);
        int64_t dd = 50000LL + (int64_t)(r1 & 2097151ULL);
        g_sum[i] = si;
        g_ded[i] = dd;
        int64_t cl = 0;
        if (st == 3) cl = dd + 100000LL + (int64_t)((r1 >> 21) & 16777215ULL);
        else if (st == 1 && (((r1 >> 45) & 31u) == 0)) cl = dd + (int64_t)((r1 >> 21) & 1048575ULL);
        g_clm[i] = cl;
    }
    full_rescan();
}

static void mutate_fields(uint64_t idx, uint64_t r) {
    uint64_t kind = r & 3u;
    uint64_t st = g_stat[idx];
    if (kind == 0) {
        if (st == 0) g_stat[idx] = 1;
        g_sum[idx]  = 5000000LL + (int64_t)((r >> 4) & 268435455ULL);
        g_tier[idx] = (r >> 32) & 7u;
        g_ver[idx] += 1;
    } else if (kind == 1) {
        if (st != 0) {
            g_stat[idx] = 3;
            g_clm[idx]  = g_ded[idx] + 50000LL + (int64_t)((r >> 4) & 33554431ULL);
            g_ver[idx] += 1;
        }
    } else if (kind == 2) {
        if (st == 3) {
            g_stat[idx] = 1;
            g_clm[idx]  = (g_clm[idx] * 85) / 100;
            g_ver[idx] += 1;
        } else if (st == 1) {
            g_ded[idx]  = 50000LL + (int64_t)((r >> 4) & 2097151ULL);
            g_ver[idx] += 1;
        }
    } else {
        if (((r >> 4) & 15u) == 0) {
            g_stat[idx] = 0;
            g_clm[idx]  = 0;
            g_ver[idx] += 1;
        } else {
            if (st == 0) g_stat[idx] = 1;
            g_reg[idx]   = (r >> 8) & 7u;
            g_peril[idx] = (r >> 11) & 3u;
            g_ver[idx]  += 1;
        }
    }
}

static void commit_merkle_delta(void) {
    uint64_t cnt = g_dlen;
    for (uint64_t i = 0; i < cnt; i++) {
        uint64_t nd = g_dq0[i];
        g_dmark[nd] = 0;
        hash_leaf(nd - AC_N);
    }
    uint64_t *cur = g_dq0, *nxtq = g_dq1;
    for (int lvl = 0; lvl < 16; lvl++) {
        uint64_t nxt = 0;
        for (uint64_t i = 0; i < cnt; i++) {
            uint64_t p = cur[i] >> 1;
            if (!g_dmark[p]) {
                g_dmark[p] = 1;
                nxtq[nxt++] = p;
            }
        }
        for (uint64_t i = 0; i < nxt; i++) {
            uint64_t p = nxtq[i];
            g_dmark[p] = 0;
            hash_node(p);
        }
        uint64_t *tmp = cur; cur = nxtq; nxtq = tmp;
        cnt = nxt;
    }
    g_dlen = 0;
}

static void run_batch_delta(uint64_t k) {
    g_dlen = 0;
    for (uint64_t m = 0; m < k; m++) {
        uint64_t r0 = sm64(), r1 = sm64();
        uint64_t idx = r0 & 65535u;
        delta_sub(idx);
        mutate_fields(idx, r1);
        price_policy(idx);
        delta_add(idx);
        uint64_t nd = AC_N + idx;
        if (!g_dmark[nd]) {
            g_dmark[nd] = 1;
            g_dq0[g_dlen++] = nd;
        }
    }
    commit_merkle_delta();
}

static void run_batch_full(uint64_t k) {
    for (uint64_t m = 0; m < k; m++) {
        uint64_t r0 = sm64(), r1 = sm64();
        mutate_fields(r0 & 65535u, r1);
    }
    full_rescan();
}

static void run_batch_delta_nomerkle(uint64_t k) {
    for (uint64_t m = 0; m < k; m++) {
        uint64_t r0 = sm64(), r1 = sm64();
        uint64_t idx = r0 & 65535u;
        delta_sub(idx);
        mutate_fields(idx, r1);
        price_policy(idx);
        delta_add(idx);
    }
}

static void run_batch_full_nomerkle(uint64_t k) {
    for (uint64_t m = 0; m < k; m++) {
        uint64_t r0 = sm64(), r1 = sm64();
        mutate_fields(r0 & 65535u, r1);
    }
    memset(g_tot, 0, sizeof(g_tot));
    memset(g_texp, 0, sizeof(g_texp));
    memset(g_tres, 0, sizeof(g_tres));
    memset(g_tprem, 0, sizeof(g_tprem));
    memset(g_rexp, 0, sizeof(g_rexp));
    memset(g_rres, 0, sizeof(g_rres));
    memset(g_pexp, 0, sizeof(g_pexp));
    for (uint64_t i = 0; i < AC_N; i++) {
        price_policy(i);
        delta_add(i);
    }
}

static inline void heap_sift(int pos) {
    int i = pos;
    int64_t v = g_heap[i];
    for (;;) {
        int l = (i << 1) + 1;
        if (l >= AC_HEAP_K) break;
        int sm = l;
        int64_t sv = g_heap[l];
        int r = l + 1;
        if (r < AC_HEAP_K && g_heap[r] < sv) {
            sm = r;
            sv = g_heap[r];
        }
        if (sv < v) {
            g_heap[i] = sv;
            i = sm;
        } else {
            break;
        }
    }
    g_heap[i] = v;
}

static inline int64_t mc_one_trial(int64_t battr, int64_t tres) {
    uint64_t r0 = sm64(), r1 = sm64();
    uint64_t usum = (r0 & 65535u) + ((r0 >> 16) & 65535u)
                  + ((r0 >> 32) & 65535u) + ((r0 >> 48) & 65535u);
    int64_t mbps = 6500LL + ((int64_t)usum * 7000LL) / 262140LL;
    int64_t attr = (battr * mbps) / 10000LL;
    int64_t cat1 = 0;
    if ((r1 & 1023u) < 102u) {
        uint64_t rg = (r1 >> 10) & 7u;
        int64_t sv1 = (int64_t)((r1 >> 13) & 65535u);
        int64_t cb1 = 120LL + 983040LL / (65792LL - sv1);
        if (cb1 > 4500LL) cb1 = 4500LL;
        cat1 = (g_rexp[rg] * cb1) / 10000LL;
    }
    int64_t cat2 = 0;
    uint64_t hi = r1 >> 32;
    if ((hi & 1023u) < 51u) {
        uint64_t pe = (hi >> 10) & 3u;
        int64_t sv2 = (int64_t)((hi >> 12) & 65535u);
        int64_t cb2 = 80LL + 573440LL / (65920LL - sv2);
        if (cb2 > 2500LL) cb2 = 2500LL;
        cat2 = (g_pexp[pe] * cb2) / 10000LL;
    }
    return tres + attr + cat1 + cat2;
}

static void run_solvency_mc(void) {
    uint64_t w0 = (uint64_t)g_tree[8], w1 = (uint64_t)g_tree[9];
    g_rng = ((w0 << 32) | w1) ^ AC_MC_SALT;
    int64_t battr = (g_tot[0] * 6200LL) / 10000LL;
    int64_t tres  = g_tot[2];
    int64_t sumall = 0;
    for (int t = 0; t < AC_HEAP_K; t++) {
        int64_t ls = mc_one_trial(battr, tres);
        sumall += ls;
        g_heap[t] = ls;
    }
    for (int i = AC_HEAP_K / 2 - 1; i >= 0; i--) heap_sift(i);
    for (int t = AC_HEAP_K; t < AC_MC_TRIALS; t++) {
        int64_t ls = mc_one_trial(battr, tres);
        sumall += ls;
        if (ls > g_heap[0]) {
            g_heap[0] = ls;
            heap_sift(0);
        }
    }
    int64_t tsum = 0, mloss = 0;
    for (int k = 0; k < AC_HEAP_K; k++) {
        tsum += g_heap[k];
        if (g_heap[k] > mloss) mloss = g_heap[k];
    }
    int64_t meanl = sumall / AC_MC_TRIALS;
    int64_t var995 = g_heap[0];
    g_mcres[0] = meanl;
    g_mcres[1] = var995;
    g_mcres[2] = tsum / AC_HEAP_K;
    g_mcres[3] = var995 - meanl;
    g_mcres[4] = mloss;
    g_mcres[5] = tsum;
}

static void print_root(const uint32_t root[8]) {
    for (int i = 0; i < 8; i++) printf("%08x", root[i]);
}

int main(void) {
    printf("C_REF_ACTUARY_BENCH_V1\n");

    uint64_t t0 = now_ns();
    init_portfolio();
    uint64_t init_ns = now_ns() - t0;

    g_rng = AC_MUT_SEED;
    t0 = now_ns();
    for (int b = 0; b < AC_BATCHES; b++) run_batch_delta(AC_MUT5);
    uint64_t d5_ns = now_ns() - t0;

    uint32_t droot5[8];
    int64_t dtot5[6], dtexp5[8], drexp5[8], dpexp5[4];
    memcpy(droot5, &g_tree[8], sizeof(droot5));
    memcpy(dtot5, g_tot, sizeof(dtot5));
    memcpy(dtexp5, g_texp, sizeof(dtexp5));
    memcpy(drexp5, g_rexp, sizeof(drexp5));
    memcpy(dpexp5, g_pexp, sizeof(dpexp5));

    t0 = now_ns();
    run_solvency_mc();
    uint64_t mc_ns = now_ns() - t0;

    printf("init_full_ns=%llu\n", (unsigned long long)init_ns);
    printf("delta_5pct_100b_ns=%llu\n", (unsigned long long)d5_ns);
    printf("total_prem_cents=%lld\n", (long long)g_tot[0]);
    printf("total_paid_cents=%lld\n", (long long)g_tot[1]);
    printf("total_res_cents=%lld\n", (long long)g_tot[2]);
    printf("total_exp_cents=%lld\n", (long long)g_tot[3]);
    printf("active_policies=%lld\n", (long long)g_tot[4]);
    printf("open_claims=%lld\n", (long long)g_tot[5]);
    printf("loss_ratio_bps=%lld\n", (long long)((g_tot[1] * 10000LL) / g_tot[0]));
    printf("merkle_root_5pct="); print_root(droot5); printf("\n");

    init_portfolio();
    g_rng = AC_MUT_SEED;
    t0 = now_ns();
    for (int b = 0; b < AC_BATCHES; b++) run_batch_full(AC_MUT5);
    uint64_t f5_ns = now_ns() - t0;
    int ok5 = (memcmp(droot5, &g_tree[8], sizeof(droot5)) == 0 &&
               memcmp(dtot5, g_tot, sizeof(dtot5)) == 0 &&
               memcmp(dtexp5, g_texp, sizeof(dtexp5)) == 0 &&
               memcmp(drexp5, g_rexp, sizeof(drexp5)) == 0 &&
               memcmp(dpexp5, g_pexp, sizeof(dpexp5)) == 0);
    printf("full_5pct_100b_ns=%llu\n", (unsigned long long)f5_ns);
    printf("parity_delta_vs_full_5pct=%s\n", ok5 ? "EXACT_PASS" : "MISMATCH_FAIL");
    if (!ok5) return 2;

    init_portfolio();
    g_rng = AC_MUT_SEED;
    t0 = now_ns();
    for (int b = 0; b < AC_BATCHES; b++) run_batch_delta(AC_MUT1);
    uint64_t d1_ns = now_ns() - t0;
    uint32_t droot1[8];
    int64_t dtot1[6];
    memcpy(droot1, &g_tree[8], sizeof(droot1));
    memcpy(dtot1, g_tot, sizeof(dtot1));
    printf("delta_1pct_100b_ns=%llu\n", (unsigned long long)d1_ns);
    printf("merkle_root_1pct="); print_root(droot1); printf("\n");

    init_portfolio();
    g_rng = AC_MUT_SEED;
    t0 = now_ns();
    for (int b = 0; b < AC_BATCHES; b++) run_batch_full(AC_MUT1);
    uint64_t f1_ns = now_ns() - t0;
    int ok1 = (memcmp(droot1, &g_tree[8], sizeof(droot1)) == 0 &&
               memcmp(dtot1, g_tot, sizeof(dtot1)) == 0);
    printf("full_1pct_100b_ns=%llu\n", (unsigned long long)f1_ns);
    printf("parity_delta_vs_full_1pct=%s\n", ok1 ? "EXACT_PASS" : "MISMATCH_FAIL");
    if (!ok1) return 3;

    init_portfolio();
    g_rng = AC_MUT_SEED;
    t0 = now_ns();
    for (int b = 0; b < AC_BATCHES; b++) run_batch_delta_nomerkle(AC_MUT5);
    uint64_t d5nm_ns = now_ns() - t0;
    printf("delta_5pct_nomerkle_100b_ns=%llu\n", (unsigned long long)d5nm_ns);

    init_portfolio();
    g_rng = AC_MUT_SEED;
    t0 = now_ns();
    for (int b = 0; b < AC_BATCHES; b++) run_batch_full_nomerkle(AC_MUT5);
    uint64_t f5nm_ns = now_ns() - t0;
    printf("full_5pct_nomerkle_100b_ns=%llu\n", (unsigned long long)f5nm_ns);

    printf("mc_100k_ns=%llu\n", (unsigned long long)mc_ns);
    printf("mc_mean_loss_cents=%lld\n", (long long)g_mcres[0]);
    printf("mc_var_99_5_cents=%lld\n", (long long)g_mcres[1]);
    printf("mc_tvar_99_5_cents=%lld\n", (long long)g_mcres[2]);
    printf("mc_scr_99_5_cents=%lld\n", (long long)g_mcres[3]);
    printf("mc_max_loss_cents=%lld\n", (long long)g_mcres[4]);
    printf("mc_tail_sum_cents=%lld\n", (long long)g_mcres[5]);
    return 0;
}
