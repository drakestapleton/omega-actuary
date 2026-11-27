#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""bench/actuary_ref.py: Python 3 actuarial reference baseline (hashlib.sha256 + heapq).
Bit-for-bit identical pricing, claims adjudication, Merkle root, and 100K Solvency II MC.
Also cross-checks the Top-500 min-heap against full sorted() on all 100,000 trials.
"""

import hashlib
import heapq
import struct
import sys
import time

AC_N = 65536
AC_BATCHES = 100
AC_MUT5 = 3277
AC_MUT1 = 656
AC_MC_TRIALS = 100000
AC_HEAP_K = 500

AC_INIT_SEED = 0x4F4D454741414354
AC_MUT_SEED = 0x52454E4557414C31
AC_MC_SALT = 0x534F4C56454E4359
MASK64 = 0xFFFFFFFFFFFFFFFF

TRATE = (120, 165, 225, 310, 425, 580, 790, 1080)
TIBNR = (450, 600, 800, 1050, 1350, 1700, 2150, 2700)
RLOAD = (9500, 10500, 13800, 12900, 10000, 11800, 13200, 9200)
PMULT = (9800, 10400, 12600, 11500)
PCOIN = (9000, 8500, 8000, 9500)

LEAF_PACK = struct.Struct("<BBBIQQQQQQ").pack


class SplitMix64:
    __slots__ = ("s",)

    def __init__(self, seed: int) -> None:
        self.s = seed & MASK64

    def next(self) -> int:
        s = (self.s + 0x9E3779B97F4A7C15) & MASK64
        self.s = s
        z = ((s ^ (s >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
        return (z ^ (z >> 31)) & MASK64


class ActuaryPortfolio:
    def __init__(self) -> None:
        self.tier = [0] * AC_N
        self.reg = [0] * AC_N
        self.peril = [0] * AC_N
        self.stat = [0] * AC_N
        self.ver = [0] * AC_N
        self.sum_ins = [0] * AC_N
        self.ded = [0] * AC_N
        self.clm = [0] * AC_N
        self.prem = [0] * AC_N
        self.paid = [0] * AC_N
        self.res = [0] * AC_N
        self.exp = [0] * AC_N

        self.tot = [0] * 6
        self.texp = [0] * 8
        self.tres = [0] * 8
        self.tprem = [0] * 8
        self.rexp = [0] * 8
        self.rres = [0] * 8
        self.pexp = [0] * 4
        self.tree = [b""] * (2 * AC_N)

    def hash_leaf(self, idx: int) -> bytes:
        raw = LEAF_PACK(
            0,
            (self.tier[idx] << 4) | self.reg[idx],
            (self.peril[idx] << 4) | self.stat[idx],
            self.ver[idx],
            self.sum_ins[idx],
            self.ded[idx],
            self.clm[idx],
            self.prem[idx],
            self.paid[idx],
            self.res[idx],
        )
        d = hashlib.sha256(raw).digest()
        self.tree[AC_N + idx] = d
        return d

    def hash_node(self, p: int) -> bytes:
        d = hashlib.sha256(b"\x01" + self.tree[p << 1] + self.tree[(p << 1) | 1]).digest()
        self.tree[p] = d
        return d

    def price_policy(self, idx: int) -> None:
        st = self.stat[idx]
        if st == 0:
            self.prem[idx] = self.paid[idx] = self.res[idx] = self.exp[idx] = 0
            return
        tr = self.tier[idx]
        rg = self.reg[idx]
        pr = self.peril[idx]
        si = self.sum_ins[idx]
        dd = self.ded[idx]
        cl = self.clm[idx]
        base = (si * TRATE[tr]) // 10000
        areg = (base * RLOAD[rg]) // 10000
        prem = (areg * PMULT[pr]) // 10000
        if cl > dd:
            exc = cl - dd
            cap = si if exc > si else exc
            paid = (cap * PCOIN[pr]) // 10000
        else:
            paid = 0
        ibnr = (prem * TIBNR[tr]) // 10000
        cres = paid + (paid * 1000) // 10000 if st == 3 else paid
        exp = si - dd
        if exp < 0:
            exp = 0
        self.prem[idx] = prem
        self.paid[idx] = paid
        self.res[idx] = ibnr + cres
        self.exp[idx] = exp

    def delta_sub(self, idx: int) -> None:
        pr = self.prem[idx]
        pd = self.paid[idx]
        rs = self.res[idx]
        ex = self.exp[idx]
        tot = self.tot
        tot[0] -= pr
        tot[1] -= pd
        tot[2] -= rs
        tot[3] -= ex
        st = self.stat[idx]
        if st != 0:
            tot[4] -= 1
        if st == 3:
            tot[5] -= 1
        tr = self.tier[idx]
        rg = self.reg[idx]
        pe = self.peril[idx]
        self.texp[tr] -= ex
        self.tres[tr] -= rs
        self.tprem[tr] -= pr
        self.rexp[rg] -= ex
        self.rres[rg] -= rs
        self.pexp[pe] -= ex

    def delta_add(self, idx: int) -> None:
        pr = self.prem[idx]
        pd = self.paid[idx]
        rs = self.res[idx]
        ex = self.exp[idx]
        tot = self.tot
        tot[0] += pr
        tot[1] += pd
        tot[2] += rs
        tot[3] += ex
        st = self.stat[idx]
        if st != 0:
            tot[4] += 1
        if st == 3:
            tot[5] += 1
        tr = self.tier[idx]
        rg = self.reg[idx]
        pe = self.peril[idx]
        self.texp[tr] += ex
        self.tres[tr] += rs
        self.tprem[tr] += pr
        self.rexp[rg] += ex
        self.rres[rg] += rs
        self.pexp[pe] += ex

    def full_rescan(self) -> None:
        self.tot = [0] * 6
        self.texp = [0] * 8
        self.tres = [0] * 8
        self.tprem = [0] * 8
        self.rexp = [0] * 8
        self.rres = [0] * 8
        self.pexp = [0] * 4
        sha256 = hashlib.sha256
        tree = self.tree
        for i in range(AC_N):
            self.price_policy(i)
            self.delta_add(i)
            self.hash_leaf(i)
        for p in range(AC_N - 1, 0, -1):
            tree[p] = sha256(b"\x01" + tree[p << 1] + tree[(p << 1) | 1]).digest()

    def init_portfolio(self) -> None:
        rng = SplitMix64(AC_INIT_SEED)
        for i in range(AC_N):
            r0 = rng.next()
            r1 = rng.next()
            self.tier[i] = r0 & 7
            self.reg[i] = (r0 >> 3) & 7
            self.peril[i] = (r0 >> 6) & 3
            if ((r0 >> 8) & 31) == 0:
                st = 0
            elif ((r0 >> 13) & 15) == 0:
                st = 3
            else:
                st = 1
            self.stat[i] = st
            self.ver[i] = 1
            si = 5000000 + ((r0 >> 17) & 268435455)
            dd = 50000 + (r1 & 2097151)
            self.sum_ins[i] = si
            self.ded[i] = dd
            if st == 3:
                cl = dd + 100000 + ((r1 >> 21) & 16777215)
            elif st == 1 and ((r1 >> 45) & 31) == 0:
                cl = dd + ((r1 >> 21) & 1048575)
            else:
                cl = 0
            self.clm[i] = cl
        self.full_rescan()

    def mutate_fields(self, idx: int, r: int) -> None:
        kind = r & 3
        st = self.stat[idx]
        if kind == 0:
            if st == 0:
                self.stat[idx] = 1
            self.sum_ins[idx] = 5000000 + ((r >> 4) & 268435455)
            self.tier[idx] = (r >> 32) & 7
            self.ver[idx] += 1
        elif kind == 1:
            if st != 0:
                self.stat[idx] = 3
                self.clm[idx] = self.ded[idx] + 50000 + ((r >> 4) & 33554431)
                self.ver[idx] += 1
        elif kind == 2:
            if st == 3:
                self.stat[idx] = 1
                self.clm[idx] = (self.clm[idx] * 85) // 100
                self.ver[idx] += 1
            elif st == 1:
                self.ded[idx] = 50000 + ((r >> 4) & 2097151)
                self.ver[idx] += 1
        else:
            if ((r >> 4) & 15) == 0:
                self.stat[idx] = 0
                self.clm[idx] = 0
                self.ver[idx] += 1
            else:
                if st == 0:
                    self.stat[idx] = 1
                self.reg[idx] = (r >> 8) & 7
                self.peril[idx] = (r >> 11) & 3
                self.ver[idx] += 1

    def run_batch_delta(self, rng: SplitMix64, k: int) -> None:
        dirty = set()
        for _ in range(k):
            r0 = rng.next()
            r1 = rng.next()
            idx = r0 & 65535
            self.delta_sub(idx)
            self.mutate_fields(idx, r1)
            self.price_policy(idx)
            self.delta_add(idx)
            dirty.add(AC_N + idx)
        for nd in dirty:
            self.hash_leaf(nd - AC_N)
        cur = dirty
        sha256 = hashlib.sha256
        tree = self.tree
        for _ in range(16):
            nxt = {nd >> 1 for nd in cur}
            for p in nxt:
                tree[p] = sha256(b"\x01" + tree[p << 1] + tree[(p << 1) | 1]).digest()
            cur = nxt

    def run_batch_full(self, rng: SplitMix64, k: int) -> None:
        for _ in range(k):
            r0 = rng.next()
            r1 = rng.next()
            self.mutate_fields(r0 & 65535, r1)
        self.full_rescan()

    def run_batch_delta_nomerkle(self, rng: SplitMix64, k: int) -> None:
        for _ in range(k):
            r0 = rng.next()
            r1 = rng.next()
            idx = r0 & 65535
            self.delta_sub(idx)
            self.mutate_fields(idx, r1)
            self.price_policy(idx)
            self.delta_add(idx)

    def run_batch_full_nomerkle(self, rng: SplitMix64, k: int) -> None:
        for _ in range(k):
            r0 = rng.next()
            r1 = rng.next()
            self.mutate_fields(r0 & 65535, r1)
        self.tot = [0] * 6
        self.texp = [0] * 8
        self.tres = [0] * 8
        self.tprem = [0] * 8
        self.rexp = [0] * 8
        self.rres = [0] * 8
        self.pexp = [0] * 4
        for i in range(AC_N):
            self.price_policy(i)
            self.delta_add(i)

    def run_solvency_mc(self, verify_sort: bool = False):
        w0, w1 = struct.unpack(">II", self.tree[1][:8])
        seed = (((w0 << 32) | w1) ^ AC_MC_SALT) & MASK64
        rng = SplitMix64(seed)
        battr = (self.tot[0] * 6200) // 10000
        tres = self.tot[2]
        rexp = self.rexp
        pexp = self.pexp
        sumall = 0
        heap = []
        all_losses = [] if verify_sort else None
        for t in range(AC_MC_TRIALS):
            r0 = rng.next()
            r1 = rng.next()
            usum = (
                (r0 & 65535)
                + ((r0 >> 16) & 65535)
                + ((r0 >> 32) & 65535)
                + ((r0 >> 48) & 65535)
            )
            mbps = 6500 + (usum * 7000) // 262140
            attr = (battr * mbps) // 10000
            if (r1 & 1023) < 102:
                rg = (r1 >> 10) & 7
                sv1 = (r1 >> 13) & 65535
                cb1 = 120 + 983040 // (65792 - sv1)
                if cb1 > 4500:
                    cb1 = 4500
                cat1 = (rexp[rg] * cb1) // 10000
            else:
                cat1 = 0
            hi = r1 >> 32
            if (hi & 1023) < 51:
                pe = (hi >> 10) & 3
                sv2 = (hi >> 12) & 65535
                cb2 = 80 + 573440 // (65920 - sv2)
                if cb2 > 2500:
                    cb2 = 2500
                cat2 = (pexp[pe] * cb2) // 10000
            else:
                cat2 = 0
            ls = tres + attr + cat1 + cat2
            sumall += ls
            if verify_sort:
                all_losses.append(ls)
            if t < AC_HEAP_K:
                heap.append(ls)
                if t == AC_HEAP_K - 1:
                    heapq.heapify(heap)
            elif ls > heap[0]:
                heapq.heapreplace(heap, ls)
        tsum = sum(heap)
        mloss = max(heap)
        meanl = sumall // AC_MC_TRIALS
        var995 = heap[0]
        tvar995 = tsum // AC_HEAP_K
        scr995 = var995 - meanl
        if verify_sort:
            all_losses.sort()
            assert all_losses[99500] == var995, "heap VaR mismatch vs sorted()"
            assert sum(all_losses[99500:]) == tsum, "heap tail_sum mismatch vs sorted()"
            assert all_losses[-1] == mloss, "heap max mismatch vs sorted()"
        return meanl, var995, tvar995, scr995, mloss, tsum


def main() -> int:
    run_full = "--with-full" in sys.argv
    verify_sort = "--verify-sort" in sys.argv
    print("PYTHON3_REF_ACTUARY_BENCH_V1")

    pf = ActuaryPortfolio()
    t0 = time.monotonic_ns()
    pf.init_portfolio()
    init_ns = time.monotonic_ns() - t0

    rng = SplitMix64(AC_MUT_SEED)
    t0 = time.monotonic_ns()
    for _ in range(AC_BATCHES):
        pf.run_batch_delta(rng, AC_MUT5)
    d5_ns = time.monotonic_ns() - t0
    root5 = pf.tree[1].hex()
    tot5 = list(pf.tot)
    texp5 = list(pf.texp)
    rexp5 = list(pf.rexp)
    pexp5 = list(pf.pexp)

    t0 = time.monotonic_ns()
    meanl, var995, tvar995, scr995, mloss, tsum = pf.run_solvency_mc(verify_sort=verify_sort)
    mc_ns = time.monotonic_ns() - t0

    print(f"init_full_ns={init_ns}")
    print(f"delta_5pct_100b_ns={d5_ns}")
    print(f"total_prem_cents={tot5[0]}")
    print(f"total_paid_cents={tot5[1]}")
    print(f"total_res_cents={tot5[2]}")
    print(f"total_exp_cents={tot5[3]}")
    print(f"active_policies={tot5[4]}")
    print(f"open_claims={tot5[5]}")
    print(f"loss_ratio_bps={(tot5[1] * 10000) // tot5[0]}")
    print(f"merkle_root_5pct={root5}")

    if run_full:
        pf.init_portfolio()
        rng = SplitMix64(AC_MUT_SEED)
        t0 = time.monotonic_ns()
        for _ in range(AC_BATCHES):
            pf.run_batch_full(rng, AC_MUT5)
        f5_ns = time.monotonic_ns() - t0
        ok5 = (
            pf.tree[1].hex() == root5
            and pf.tot == tot5
            and pf.texp == texp5
            and pf.rexp == rexp5
            and pf.pexp == pexp5
        )
        print(f"full_5pct_100b_ns={f5_ns}")
        print(f"parity_delta_vs_full_5pct={'EXACT_PASS' if ok5 else 'MISMATCH_FAIL'}")
        if not ok5:
            return 2

    pf.init_portfolio()
    rng = SplitMix64(AC_MUT_SEED)
    t0 = time.monotonic_ns()
    for _ in range(AC_BATCHES):
        pf.run_batch_delta(rng, AC_MUT1)
    d1_ns = time.monotonic_ns() - t0
    root1 = pf.tree[1].hex()
    print(f"delta_1pct_100b_ns={d1_ns}")
    print(f"merkle_root_1pct={root1}")

    pf.init_portfolio()
    rng = SplitMix64(AC_MUT_SEED)
    t0 = time.monotonic_ns()
    for _ in range(AC_BATCHES):
        pf.run_batch_delta_nomerkle(rng, AC_MUT5)
    d5nm_ns = time.monotonic_ns() - t0
    print(f"delta_5pct_nomerkle_100b_ns={d5nm_ns}")

    if run_full:
        pf.init_portfolio()
        rng = SplitMix64(AC_MUT_SEED)
        t0 = time.monotonic_ns()
        for _ in range(AC_BATCHES):
            pf.run_batch_full_nomerkle(rng, AC_MUT5)
        f5nm_ns = time.monotonic_ns() - t0
        print(f"full_5pct_nomerkle_100b_ns={f5nm_ns}")

    print(f"mc_100k_ns={mc_ns}")
    print(f"mc_mean_loss_cents={meanl}")
    print(f"mc_var_99_5_cents={var995}")
    print(f"mc_tvar_99_5_cents={tvar995}")
    print(f"mc_scr_99_5_cents={scr995}")
    print(f"mc_max_loss_cents={mloss}")
    print(f"mc_tail_sum_cents={tsum}")
    if verify_sort:
        print("mc_heap_vs_sorted_verify=EXACT_PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
