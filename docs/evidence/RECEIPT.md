# Verification & Hardware Benchmark Receipt — `omega-actuary`

- **Evidence Class:** `MEASURED_DGX_SPARK_GRACE_A64` + `MEASURED_MACBOOK_APPLE_SILICON_ARM64` (cross-platform determinism replay)
- **Claim Ladder Status:** `VERIFIED` (host/silicon CPU execution + 8/8 negative & refusal gate checks + cross-engine/cross-platform bit-exact parity)
- **Date:** 2026-11-26
- **Target Hardware (Primary):** NVIDIA DGX Spark (Grace AArch64, Linux `7.0.0-1019-nvidia`, Ubuntu 24.04), strictly pinned to **Cortex-X925 CPU 18** (`taskset -c 18`)
- **Cross-Platform Replay Host:** Apple Silicon MacBook (`Darwin 25.6.0 RELEASE_ARM64_T8112 arm64`, Python `3.14.6`)
- **Pinned Seeded Compiler (`omc`):** `seed/out/omc`, SHA-256 `28fca13d44054e26f78c33d1753fd5c005d08e9144d95985c90bd75b60885072`
- **Vendored Reference Hasher:** `om/sha256.om` (from `omega-mv` `seed/ng/sha256.om`), SHA-256 `d1493267d0c2e5f574c0a5634e81e122b17322ac05f67b3b3a8034bc39097c5e`
- **C Reference Toolchain:** `gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`, flags `-O3 -mcpu=native -Wall -Wextra -Werror`
- **Python Reference Toolchain:** `Python 3.12.3` (Spark) / `Python 3.14.6` (macOS)

---

## 1. Exact Build & Verification Commands

```bash
# On DGX Spark (staging dir ~/omega-bench-spark/omega-actuary):
bash bench/run_h2h_spark.sh

# Internally executes:
# 1. sha256sum check on pinned omc (refuses mismatch with exit 2)
# 2. make clean && make all
#    - { printf 'om2\n'; cat om/sha256.om om/actuary_core.om om/actuary_bench.om; } | $OMC_BIN > bin/actuary_bench
#    - { printf 'om2\n'; cat om/sha256.om om/actuary_core.om om/actuary_gate.om; }  | $OMC_BIN > bin/actuary_gate
#    - gcc -O3 -mcpu=native -Wall -Wextra -Werror -o bin/actuary_ref_c bench/actuary_ref.c
# 3. taskset -c 18 ./bin/actuary_gate $OMC_BIN
# 4. Warmup + 3 interleaved measured runs on taskset -c 18 for OM-2 & C + Python --with-full --verify-sort
# 5. Automated assertion of 15-field bit-exact parity across OM-2, C, and Python 3

# Cross-platform replay on Apple Silicon MacBook:
python3 bench/actuary_ref.py --verify-sort
```

---

## 2. 8-Check Pure OM-2 Regulatory & `execpure` Sandbox Gate Transcript

Observed on DGX Spark CPU 18 (`exit 0`):

```text
OMEGA_ACTUARY_GATE_V1
PASS check_1_sha256_vs_seed_ng_reference
PASS check_2_delta_vs_full_rescan_parity
PASS check_3_one_bit_tamper_detection_and_restore
PASS check_4_solvency_mc_deterministic_replay
PASS check_5_execpure_good_underwriting_rule
PASS check_6_execpure_hostile_fs_net_fork_blocked_eperm
PASS check_7_execpure_hostile_cpu_killed_sigxcpu
PASS check_8_signed_reserve_overflow_trap1_exit101
GATE_VERDICT=PASS checks=8/8
```

### Security & Refusal Matrix (Mapped to MITRE CWE)

| Gate Check | Fixture | CWE Mapping | Positive / Negative Control Proof |
|---|---|---|---|
| Check 1 | `om/sha256.om` vs `ac_sha_compress` | `CWE-345` | Fast OM-2 `rotr` SHA-256 matches `seed/ng/sha256.om` `sh_all` byte-for-byte on 55-byte leaf & 65-byte internal node |
| Check 2 | `ac_run_batch_delta` vs `ac_run_batch_full` | `CWE-682` | 10 batches × 5% mutations: bit-exact identical totals, tier/region/peril buckets, and 256-bit Merkle root |
| Check 3 | 1-bit tamper on `ac_clm[31337]` & `ac_res[42424]` | `CWE-354` | Flipping 1 bit (`xor 1`) changes Merkle root; restoring bit recovers exact original root |
| Check 4 | `ac_run_solvency_mc` replay | Audit Determinism | Re-running 100K MC yields identical `mean`, `VaR_99.5%`, `TVaR_99.5%`, `SCR`, `max`, `tail_sum` |
| Check 5 | `om/rule_good.om` under `execpure` | Least-Privilege Plugin | Compiled via `omc` (`1,128 B` static ELF), runs over stdio pipes under `execpure`, returns `(dec=1, sur=15400 bps)`, exit `0` |
| Check 6 | `om/rule_hostile_fs.om` (`execprog` vs `execpure`) | `CWE-22`, `CWE-200`, `CWE-269` | Negative control (`execprog`): opens `/etc/passwd`, emits `EXFIL:...`, exit `0`. Sandboxed (`execpure`): `fopen("/etc/passwd")`, `socknew`, `fork` all return `-1` (`-EPERM`), `0` bytes stdout, exit `66` |
| Check 7 | `om/rule_hostile_cpu.om` under `execpure` | `CWE-400` | Unbounded burn loop killed by kernel `SIGXCPU` (signal `24`) via `execpure` `prlimit64` 1 s CPU ceiling |
| Check 8 | `om/rule_overflow_trap.om` under `execpure` | `CWE-190` | Signed 64-bit reserve overflow (`9223372036854775000 + 10000`) immediately terminates with Omega hardware `trap 1` (exit `101`) |

---

## 3. Raw Measured Timings (DGX Spark Cortex-X925 CPU 18)

All raw samples in nanoseconds from [`results.json`](results.json):

| Metric | Pure OM-2 Median (Min / Max) | C `gcc -O3 -mcpu=native` Median (Min / Max) | Python 3.12 (1 Run) |
|---|---:|---:|---:|
| `init_full_ns` (65,536 policies + 131,071 Merkle nodes) | `68,481,387` (`68,471,729` / `68,484,862`) | `67,429,815` (`67,328,851` / `68,363,345`) | `146,841,940` |
| `delta_5pct_100b_ns` (100 × 3,277 muts + Merkle) | **`1,133,695,892`** (`1,129,177,633` / `1,141,898,335`) | `1,144,207,661` (`1,129,593,548` / `1,144,569,473`) | `1,767,539,596` |
| `full_5pct_100b_ns` (100 × 65,536 full rescan + Merkle) | `6,664,038,382` (`6,662,889,178` / `6,666,244,585`) | `6,533,298,262` (`6,530,320,965` / `6,548,638,783`) | `13,870,829,490` |
| `delta_1pct_100b_ns` (100 × 656 muts + Merkle) | **`325,068,450`** (`321,788,925` / `325,854,139`) | `327,423,067` (`327,383,901` / `328,191,685`) | `444,647,941` |
| `full_1pct_100b_ns` (100 × 65,536 full rescan + Merkle) | `6,646,820,733` (`6,639,483,737` / `6,649,729,150`) | `6,521,994,729` (`6,521,980,537` / `6,537,761,595`) | N/A |
| `delta_5pct_nomerkle_100b_ns` (Pricing + Rollup only) | **`18,807,904`** (`17,899,962` / `19,989,610`) | `10,374,288` (`10,328,511` / `10,422,401`) | `837,768,218` |
| `full_5pct_nomerkle_100b_ns` (Full Pricing + Rollup only) | `139,727,502` (`138,559,948` / `140,639,489`) | `73,631,819` (`73,520,104` / `73,765,543`) | `7,350,590,464` |
| `mc_100k_ns` (100,000 Solvency II MC trials) | **`931,879`** (`931,607` / `933,431`) | `365,762` (`365,171` / `365,939`) | `108,403,114` |

### Key Derived Ratios (Computed Programmatically in `results.json`)

- **OM-2 Delta vs OM-2 Full-Scan (5% + Merkle):** `5.88x` (`11.34 ms/batch` vs `66.64 ms/batch`)
- **OM-2 Delta vs OM-2 Full-Scan (1% + Merkle):** `20.45x` (`3.25 ms/batch` vs `66.47 ms/batch`)
- **OM-2 Delta vs OM-2 Full-Scan (5% Pricing/Rollup only):** `7.43x` (`188.08 µs/batch` vs `1,397.28 µs/batch`)
- **OM-2 Delta vs C Full-Scan (5% + Merkle):** `5.76x`
- **OM-2 Delta vs C Delta (5% + Merkle / 1% + Merkle):** `1.009x` / `1.007x` (scalar parity + slight OM-2 edge)
- **OM-2 Delta vs Python 3 Delta / Full-Scan (5% + Merkle):** `1.56x` / `12.24x`
- **OM-2 Delta vs Python 3 Delta / Full-Scan (5% Pricing/Rollup only):** `44.5x` / `390.8x`
- **OM-2 Monte Carlo vs Python 3 Monte Carlo:** `116.33x` (`107.31M trials/sec` vs `0.92M trials/sec`)
- **C Monte Carlo vs OM-2 Monte Carlo (honest regression):** C is `2.55x` faster (`273.40M trials/sec` vs `107.31M trials/sec`)
- **C Delta Pricing-only vs OM-2 Delta Pricing-only (honest regression):** C is `1.81x` faster (`103.74 µs/batch` vs `188.08 µs/batch`)

---

## 4. Binary Inspection (`file` & `ldd`)

- `bin/actuary_bench`: **`32,608` bytes (`31.84 KiB`)** — `ELF 64-bit LSB executable, ARM aarch64, version 1 (SYSV), statically linked, no section header` (`ldd`: `not a dynamic executable`)
- `bin/actuary_gate`: **`41,680` bytes (`40.70 KiB`)** — static zero-libc AArch64 ELF
- `bin/gate_rule_good`: **`1,128` bytes (`1.10 KiB`)** — static zero-libc AArch64 ELF
- `bin/actuary_ref_c`: **`72,192` bytes (`70.50 KiB`)** unstripped / **`67,496` bytes (`65.91 KiB`)** stripped — dynamically linked PIE (`linux-vdso.so.1`, `libc.so.6`, `/lib/ld-linux-aarch64.so.1`)

---

## 5. Bit-Exact Parity Outputs (Spark OM-2, Spark C, Spark Python 3.12, macOS Python 3.14)

```text
total_prem_cents=511232540611
total_paid_cents=603757533341
total_res_cents=738981148870
total_exp_cents=8767465507586
active_policies=63480
open_claims=28647
loss_ratio_bps=11809
merkle_root_5pct=b563877ab4693ebb254a6c8fd4bff87749f4af9b5ca90892789073f619d25c77
merkle_root_1pct=381f8233bb61803b808ccacba91552705562d178e77e93d83420c4d5f7071164
mc_mean_loss_cents=1059478348921
mc_var_99_5_cents=1149069398715
mc_tvar_99_5_cents=1196795614029
mc_scr_99_5_cents=89591049794
mc_max_loss_cents=1521361424863
mc_tail_sum_cents=598397807014582
mc_heap_vs_sorted_verify=EXACT_PASS
```

---

## 6. Honest Caveats

1. **C vs OM-2 on Arithmetic-Bound Loops:** `gcc -O3 -mcpu=native` beats OM-2 by `1.81x` on pricing-only delta and `2.55x` on 100K Monte Carlo because GCC drops signed integer overflow checking (UB in C) and array bounds checks, and applies aggressive interprocedural inlining/strength reduction. OM-2 preserves mandatory hardware overflow traps (`trap 1`) and array bounds checks (`trap 3`) on every operation.
2. **Hardware SHA-256 Extensions:** Python 3's `hashlib.sha256` calls OpenSSL ARMv8 `SHA256-CE` hardware crypto instructions; OM-2 and our portable C reference both run scalar software FIPS 180-4 SHA-256. Linking ARMv8 SHA-256 intrinsics in C would make C's Merkle hashing faster than scalar SHA-256.
3. **`execpure` Sandbox Model:** `execpure` blocks disallowed syscalls (`openat`, `socket`, `fork`) with `-EPERM` via Landlock ABI-3 + seccomp-BPF and enforces `prlimit64` CPU/memory/fd ceilings (`SIGXCPU` on CPU exhaustion). It shares the Linux kernel and is AArch64-only (`target x86linux` refuses `execpure` with compiler error 25).
4. **Shared Host Context:** Measured on dedicated Cortex-X925 CPU 18 (`taskset -c 18`) while sibling Grace cores on DGX Spark were active; no GPU (`/dev/aien-gpu`) was opened.
