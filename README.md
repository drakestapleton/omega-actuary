# omega-actuary

**Pure Seeded OM-2 Regulatory Actuarial Pricing, Claims Adjudication & Deterministic Solvency II Risk Engine**

> **Sovereign, verifiable actuarial risk — zero floating-point drift, zero heap allocation, zero libc, hardware overflow traps, incremental FIPS 180-4 SHA-256 Merkle regulatory audit trail, and `execpure` kernel-sandboxed third-party underwriting rules.**

---

## Why `omega-actuary`?

Legacy insurance underwriting, claims adjudication, and Solvency II reserve pipelines rely on opaque Python/SAS/Excel clouds and floating-point arithmetic where:
- IEEE-754 summation order changes penny totals across machines and parallel threads,
- C/C++ signed integer overflow is undefined behavior (silent reserve corruption),
- Full-book portfolio rescans burn CPU/cloud minutes whenever 1%–5% of policies renew, endorse, or file claims,
- Stochastic Monte Carlo VaR/TVaR numbers cannot be replayed byte-for-byte by regulators across architectures,
- Third-party underwriting/pricing plugins execute with host filesystem, network, and process privileges.

`omega-actuary` replaces the entire engine with a **31.84 KiB static, zero-libc AArch64 ELF** compiled by the pinned seeded Omega compiler (`seed/out/omc`, SHA-256 `28fca13d44054e26f78c33d1753fd5c005d08e9144d95985c90bd75b60885072`):

1. **Exact 64-Bit Integer Minor-Unit Pricing & Claims Adjudication (Zero Float Drift):**
   Manages `65,536` policies across 8 risk tiers, 8 catastrophe regions, and 4 peril classes in fixed static Structure-of-Arrays slabs (zero heap allocations). All premiums, deductibles, coinsurance caps, LAE (+10% on open claims), IBNR reserves, and exposures execute in exact signed 64-bit cents & basis points (`10,000 bps = 100%`) guarded by Omega hardware overflow traps (`trap 1`, exit `101`).
2. **Exact Algebraic Delta Portfolio Re-Pricing + Deduplicated `O(k log N)` FIPS 180-4 SHA-256 Merkle Root:**
   When `1%–5%` of policies mutate per batch (renewals, tier re-ratings, FNOL claims, claim settlements, lapses), `omega-actuary` updates only dirty policies via exact integer deltas (`Reserve_new = Reserve_old - old_res + new_res`, exact loss-ratio numerator/denominator, exact per-tier/region/peril exposure & reserve buckets) and climbs a level-by-level deduplicated height-16 RFC 6962 domain-separated SHA-256 Merkle tree (`0x00` 55-byte canonical single-block leaf, `0x01` 65-byte internal node) — yielding **100% bit-exact identical reserves, buckets, and 256-bit Merkle root** to a full 65,536-policy rescan.
3. **Deterministic Cross-Platform Integer Solvency II Monte Carlo (`100,000` Trials):**
   Seeded directly from the committed portfolio Merkle Root (`SplitMix64` unsigned 64-bit wrapping PRNG), runs 100,000 exact integer attritional + heavy-tail Pareto catastrophe trials with an exact `O(M)` Top-500 min-heap (`4 KB` L1-resident) producing bit-identical `Mean Loss`, `99.5% VaR`, `99.5% Tail-VaR (Expected Shortfall)`, `SCR`, and `Max Loss` across Linux AArch64 (OM-2, C, Python 3.12) and macOS Apple Silicon (Python 3.14), independently verified against full `sorted()` over all 100,000 trials.
4. **Sandboxed `execpure` Custom Underwriting Rules & 1-Bit Tamper Detection (`om/actuary_gate.om`):**
   Compiles third-party `.om` rules on the fly via pinned `omc` and executes them under Omega's kernel-enforced `execpure` strict stdio sandbox (Landlock ABI-3 + seccomp-BPF + 7 `prlimit64` ceilings). Proves benign underwriting rules run cleanly over stdin/stdout pipes (`1.10 KiB` binary), hostile `/etc/passwd` + socket + fork exfiltration rules are denied with `-EPERM` (verified against unsandboxed negative control), hostile CPU-bomb rules are killed by kernel `SIGXCPU` (signal 24), reserve overflow triggers hardware `trap 1` (exit `101`), and a single 1-bit flip in any policy claim or reserve breaks the Merkle root immediately.

---

## Head-to-Head Hardware Benchmark (`MEASURED_DGX_SPARK_GRACE_A64`)

All benchmarks pinned to dedicated **Cortex-X925 CPU 18** (`taskset -c 18`) on DGX Spark (Linux `7.0.0-1019-nvidia` AArch64), 3 interleaved measured runs (after warmup) for OM-2 & C (`gcc 13.3.0 -O3 -mcpu=native`), plus Python `3.12.3` (`hashlib.sha256` + `heapq`). All numbers reported as **medians** from [`docs/evidence/results.json`](docs/evidence/results.json).

### 1. Full Regulatory Portfolio Pipeline (65,536 Policies × 100 Batches + Rollups + Height-16 SHA-256 Merkle Root)

| Engine & Mode | Mutated / Batch | 100-Batch Total | Latency / Batch | Portfolio Policies / sec | Mutated Policies / sec | Speedup vs OM-2 Full | Parity |
|---|---:|---:|---:|---:|---:|---:|---|
| **Pure OM-2 `omega-actuary` (Delta)** | **5% (3,277)** | **1,133.70 ms** | **11.34 ms** | **5,780,739 /s** | **289,055 /s** | **5.88x** | **BIT-EXACT** |
| C `gcc -O3 -mcpu=native` (Delta) | 5% (3,277) | 1,144.21 ms | 11.44 ms | 5,727,632 /s | 286,399 /s | 5.82x | BIT-EXACT |
| Python 3.12 (Delta, OpenSSL HW SHA-256) | 5% (3,277) | 1,767.54 ms | 17.68 ms | 3,707,753 /s | 185,399 /s | 3.77x | BIT-EXACT |
| C `gcc -O3 -mcpu=native` (Full Rescan) | 5% (3,277) | 6,533.30 ms | 65.33 ms | 1,003,107 /s | 50,158 /s | 1.02x | BIT-EXACT |
| **Pure OM-2 `omega-actuary` (Full Rescan)** | 5% (3,277) | 6,664.04 ms | 66.64 ms | 983,428 /s | 49,174 /s | 1.00x | BIT-EXACT |
| Python 3.12 (Full Rescan) | 5% (3,277) | 13,870.83 ms | 138.71 ms | 472,474 /s | 23,625 /s | 0.48x | BIT-EXACT |
| **Pure OM-2 `omega-actuary` (Delta)** | **1% (656)** | **325.07 ms** | **3.25 ms** | **20,160,677 /s** | **201,804 /s** | **20.45x** | **BIT-EXACT** |
| C `gcc -O3 -mcpu=native` (Delta) | 1% (656) | 327.42 ms | 3.27 ms | 20,015,694 /s | 200,352 /s | 20.30x | BIT-EXACT |
| Python 3.12 (Delta, OpenSSL HW SHA-256) | 1% (656) | 444.65 ms | 4.45 ms | 14,738,852 /s | 147,532 /s | 14.95x | BIT-EXACT |
| **Pure OM-2 `omega-actuary` (Full Rescan)** | 1% (656) | 6,646.82 ms | 66.47 ms | 985,975 /s | 9,869 /s | 1.00x | BIT-EXACT |

*Pure OM-2 Delta achieves **5.88x** (5% scatter) and **20.45x** (1% scatter) speedup over Full Portfolio Rescan, **12.24x** speedup over Python 3 Full Rescan, **1.56x** over Python 3 Delta (despite Python using OpenSSL ARMv8 SHA-256 hardware instructions), and edges out scalar `gcc -O3 -mcpu=native` Delta by **0.9%** (`1,133.70 ms` vs `1,144.21 ms`).*

### 2. Pure Algebraic Delta Re-Pricing & Reserve Rollup Only (No Merkle Hashing, 5% = 3,277 Mutations × 100 Batches)

| Engine & Mode | 100-Batch Total | Latency / Batch | Portfolio Policies / sec | Speedup vs OM-2 Full | Speedup vs Python Full |
|---|---:|---:|---:|---:|---:|
| C `gcc -O3 -mcpu=native` (Delta) | 10.37 ms | 103.74 µs | 631,715,642 /s | 13.47x | 708.5x |
| **Pure OM-2 `omega-actuary` (Delta)** | **18.81 ms** | **188.08 µs** | **348,449,248 /s** | **7.43x** | **390.8x** |
| C `gcc -O3 -mcpu=native` (Full Rescan) | 73.63 ms | 736.32 µs | 89,004,999 /s | 1.90x | 99.8x |
| **Pure OM-2 `omega-actuary` (Full Rescan)** | 139.73 ms | 1,397.28 µs | 46,902,721 /s | 1.00x | 52.6x |
| Python 3.12 (Delta) | 837.77 ms | 8,377.68 µs | 7,822,689 /s | 0.17x | 8.8x |
| Python 3.12 (Full Rescan) | 7,350.59 ms | 73,505.90 µs | 891,575 /s | 0.02x | 1.0x |

### 3. Deterministic 100,000-Trial Solvency II Integer Monte Carlo (`99.5%` VaR & Tail-VaR)

| Engine | 100K Trials Time | Trials / sec | ns / Trial | Speedup vs Python | Parity |
|---|---:|---:|---:|---:|---|
| C `gcc -O3 -mcpu=native` | 0.3658 ms | 273,401,830 /s | 3.66 ns | 296.38x | BIT-EXACT |
| **Pure OM-2 `omega-actuary`** | **0.9319 ms** | **107,310,069 /s** | **9.32 ns** | **116.33x** | **BIT-EXACT** |
| Python 3.12 (`heapq` + `sorted()` verified) | 108.4031 ms | 922,483 /s | 1,084.03 ns | 1.00x | BIT-EXACT |

### 4. Binary Footprint & Runtime Dependencies

| Artifact | Size | Linking / Dependencies |
|---|---:|---|
| **`bin/actuary_bench` (Pure OM-2)** | **31.84 KiB** (`32,608 B`) | Static AArch64 ELF, `not a dynamic executable` (zero libc) |
| **`bin/actuary_gate` (Pure OM-2)** | **40.70 KiB** (`41,680 B`) | Static AArch64 ELF, `not a dynamic executable` (zero libc) |
| **`bin/gate_rule_good` (Sandboxed Rule)** | **1.10 KiB** (`1,128 B`) | Static AArch64 ELF, `execpure` stdio-only |
| `bin/actuary_ref_c` (C stripped / unstripped) | `65.91 KiB` / `70.50 KiB` | Dynamic PIE ELF (`libc.so.6`, `ld-linux-aarch64.so.1`) |
| Python 3.12 (`bench/actuary_ref.py`) | `10.1 KiB` script + CPython/OpenSSL runtime | Full CPython interpreter + `libcrypto` |

---

## Bit-Exact Regulatory Replay Proof (All 4 Environments Identical)

Every engine (DGX Spark Linux AArch64 **OM-2 Delta**, **OM-2 Full-Scan**, **C Delta**, **C Full-Scan**, **Python 3.12**, AND Apple Silicon macOS ARM64 **Python 3.14**) outputs the exact same byte-for-byte regulatory values:

- `total_prem_cents` = `511,232,540,611` (`$5,112,325,406.11`)
- `total_paid_cents` = `603,757,533,341` (`$6,037,575,333.41`)
- `total_res_cents`  = `738,981,148,870` (`$7,389,811,488.70`)
- `total_exp_cents`  = `8,767,465,507,586` (`$87,674,655,075.86`)
- `active_policies`  = `63,480` | `open_claims` = `28,647` | `loss_ratio_bps` = `11,809` (`118.09%`)
- `merkle_root_5pct` = `b563877ab4693ebb254a6c8fd4bff87749f4af9b5ca90892789073f619d25c77`
- `merkle_root_1pct` = `381f8233bb61803b808ccacba91552705562d178e77e93d83420c4d5f7071164`
- `mc_mean_loss_cents` = `1,059,478,348,921` (`$10,594,783,489.21`)
- `mc_var_99_5_cents`  = `1,149,069,398,715` (`$11,490,693,987.15`)
- `mc_tvar_99_5_cents` = `1,196,795,614,029` (`$11,967,956,140.29`)
- `mc_scr_99_5_cents`  = `89,591,049,794` (`$895,910,497.94`)
- `mc_max_loss_cents`  = `1,521,361,424,863` (`$15,213,614,248.63`)

---

## 8-Check Pure OM-2 Verification & `execpure` Security Gate (`PASS 8/8`)

| # | Gate Check | Security / CWE Class | Observed Result |
|---|---|---|---|
| 1 | `check_1_sha256_vs_seed_ng_reference` | FIPS 180-4 Integrity (`CWE-345`) | Fast OM-2 `rotr` SHA-256 matches `seed/ng/sha256.om` `sh_all` on leaf & internal node |
| 2 | `check_2_delta_vs_full_rescan_parity` | Reserve Consistency (`CWE-682`) | Delta matches Full-Scan on all totals, 20 tier/region/peril buckets & 256-bit Merkle root |
| 3 | `check_3_one_bit_tamper_detection_and_restore` | Tamper Detection (`CWE-354`) | 1-bit flip in `ac_clm[31337]` or `ac_res[42424]` invalidates Merkle root; restore recovers exact root |
| 4 | `check_4_solvency_mc_deterministic_replay` | Deterministic Auditability | 100K Solvency II MC replays identically; `0 < mean < VaR <= TVaR <= max` |
| 5 | `check_5_execpure_good_underwriting_rule` | Sandboxed Plugin Execution | Compiles `om/rule_good.om` via `omc`, runs under `execpure` over stdio pipes -> `(dec=1, sur=15400 bps)` |
| 6 | `check_6_execpure_hostile_fs_net_fork_blocked_eperm` | FS/Net/Fork Escape (`CWE-22`, `CWE-200`, `CWE-269`) | Unsandboxed control exfiltrates `/etc/passwd` (`EXFIL:...`); `execpure` denies `fopen`/`socknew`/`fork` with `-EPERM`, `0` bytes leaked |
| 7 | `check_7_execpure_hostile_cpu_killed_sigxcpu` | CPU DoS (`CWE-400`) | Hostile CPU burn rule killed by Linux kernel `SIGXCPU` (signal `24`) under `execpure` `prlimit64` |
| 8 | `check_8_signed_reserve_overflow_trap1_exit101` | Reserve Overflow (`CWE-190`) | Signed 64-bit reserve overflow immediately triggers hardware `trap 1` (exit `101`) |

---

## Honest Caveats & Limitations

1. **Where C (`gcc -O3 -mcpu=native`) Beats OM-2:** On **pricing-only (no Merkle)** (`18.81 ms` vs `10.37 ms`, C is `1.81x` faster) and **100K Monte Carlo** (`0.932 ms` vs `0.366 ms`, C is `2.55x` faster), `gcc -O3` performs aggressive interprocedural inlining/strength-reduction and omits both signed integer overflow checks (silent UB wrap-around in C!) and array bounds checks. Pure OM-2 keeps mandatory hardware overflow traps (`trap 1`) on every signed op and runtime bounds checks (`trap 3`) on every array access.
2. **Scalar Software SHA-256 vs Hardware ARMv8 Crypto Extensions:** Both Pure OM-2 and the portable C reference implement scalar FIPS 180-4 SHA-256 (`rotr` / `ROR`). Python's `hashlib.sha256` delegates to OpenSSL's ARMv8 Crypto (`SHA256-CE`) assembly, which is why Python Delta with Merkle hashing is only `1.56x` slower than OM-2 Delta despite being `44.5x` slower on pricing and `116.3x` slower on Monte Carlo. A C build calling ARMv8 `vsha256hq_u32` intrinsics directly would accelerate Merkle hashing further.
3. **Exact `execpure` Kernel Enforcement Semantics:** Omega's `execpure` strict stdio profile installs Landlock ABI-3 + seccomp-BPF returning `-EPERM` (`-1`) on disallowed syscalls (`openat`, `socket`, `clone`/`fork`) rather than `SIGSYS`, and enforces 7 `prlimit64` ceilings (including 1 s CPU -> `SIGXCPU` signal `24`). It is a shared-Linux-kernel AArch64-only sandbox (refused on `target x86linux` with error 25), not a separate-kernel KVM microVM.
4. **Workload Scope:** Single-core Cortex-X925 (`taskset -c 18`) synthetic 65,536-policy P&C portfolio and Solvency II catastrophe model (`MEASURED_DGX_SPARK_GRACE_A64`). Not a licensed insurer production filing or multi-core distributed benchmark.

---

## Quickstart & Reproducibility (Linux AArch64)

```bash
# Build OM-2 engine, gate, and C reference (requires pinned seed/out/omc)
make OMC_BIN=~/canon/omega-mv/seed/out/omc all

# Run 8-check verification & execpure sandbox gate
./bin/actuary_gate ~/canon/omega-mv/seed/out/omc

# Run full pinned CPU 18 head-to-head benchmark & regenerate docs/evidence/results.json
bash bench/run_h2h_spark.sh

# Verify source & evidence checksums
shasum -a 256 -c docs/evidence/SHA256SUMS.txt
```

See [`docs/evidence/RECEIPT.md`](docs/evidence/RECEIPT.md) and [`docs/evidence/results.json`](docs/evidence/results.json) for full raw timings, environment stamps, and verification transcripts.
