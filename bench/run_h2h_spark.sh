#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# bench/run_h2h_spark.sh: Reproducible pinned Cortex-X925 CPU 18 head-to-head
# benchmark & regulatory verification harness on DGX Spark Linux AArch64.
set -euo pipefail

OMC_BIN="${OMC_BIN:-$HOME/canon/omega-mv/seed/out/omc}"
PINNED_OMC_SHA="28fca13d44054e26f78c33d1753fd5c005d08e9144d95985c90bd75b60885072"
CPU_PIN="${CPU_PIN:-18}"
TRIALS="${TRIALS:-3}"

ACTUAL_OMC_SHA="$(sha256sum "$OMC_BIN" | awk '{print $1}')"
if [[ "$ACTUAL_OMC_SHA" != "$PINNED_OMC_SHA" ]]; then
  echo "FATAL: omc sha256 mismatch: got $ACTUAL_OMC_SHA expected $PINNED_OMC_SHA" >&2
  exit 2
fi

make clean >/dev/null
make OMC_BIN="$OMC_BIN" all

# Produce stripped C binary too so both unstripped and stripped ELF sizes are reported honestly
cp bin/actuary_ref_c bin/actuary_ref_c_stripped
strip bin/actuary_ref_c_stripped

echo "=== RUNNING 8-CHECK PURE OM-2 REGULATORY & EXECPURE GATE (CPU $CPU_PIN) ==="
GATE_OUT="$(taskset -c "$CPU_PIN" ./bin/actuary_gate "$OMC_BIN")"
echo "$GATE_OUT"
echo "$GATE_OUT" | grep -q "GATE_VERDICT=PASS checks=8/8"

mkdir -p build/runs
rm -f build/runs/*.txt

echo "=== WARMUP (CPU $CPU_PIN) ==="
taskset -c "$CPU_PIN" ./bin/actuary_bench > /dev/null
taskset -c "$CPU_PIN" ./bin/actuary_ref_c > /dev/null

echo "=== INTERLEAVED MEASURED TRIALS (TRIALS=$TRIALS, CPU $CPU_PIN) ==="
for t in $(seq 1 "$TRIALS"); do
  echo "--- Trial $t / $TRIALS: OM-2 ---"
  taskset -c "$CPU_PIN" ./bin/actuary_bench > "build/runs/om2_${t}.txt"
  echo "--- Trial $t / $TRIALS: C gcc -O3 -mcpu=native ---"
  taskset -c "$CPU_PIN" ./bin/actuary_ref_c > "build/runs/c_${t}.txt"
done

echo "=== PYTHON 3 FULL BASELINE + SORTED() HEAP VERIFICATION (CPU $CPU_PIN) ==="
taskset -c "$CPU_PIN" python3 bench/actuary_ref.py --with-full --verify-sort > build/runs/py_1.txt

python3 - "$OMC_BIN" "$ACTUAL_OMC_SHA" "$CPU_PIN" "$TRIALS" <<'PYEOF'
import json
import os
import platform
import statistics
import subprocess
import sys

omc_bin, omc_sha, cpu_pin, trials = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])

def parse_kv(path):
    out = {}
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if "=" in line:
                k, v = line.split("=", 1)
                try:
                    out[k] = int(v)
                except ValueError:
                    out[k] = v
    return out

om_runs = [parse_kv(f"build/runs/om2_{i}.txt") for i in range(1, trials + 1)]
c_runs  = [parse_kv(f"build/runs/c_{i}.txt") for i in range(1, trials + 1)]
py_run  = parse_kv("build/runs/py_1.txt")

PARITY_KEYS = [
    "total_prem_cents",
    "total_paid_cents",
    "total_res_cents",
    "total_exp_cents",
    "active_policies",
    "open_claims",
    "loss_ratio_bps",
    "merkle_root_5pct",
    "merkle_root_1pct",
    "mc_mean_loss_cents",
    "mc_var_99_5_cents",
    "mc_tvar_99_5_cents",
    "mc_scr_99_5_cents",
    "mc_max_loss_cents",
    "mc_tail_sum_cents",
]

ref = om_runs[0]
for name, run in [("om2_t2", om_runs[1] if trials > 1 else ref), ("c_t1", c_runs[0]), ("py_t1", py_run)]:
    for k in PARITY_KEYS:
        if run[k] != ref[k]:
            raise SystemExit(f"PARITY FAILURE on {name}.{k}: {run[k]} != {ref[k]}")

assert py_run.get("mc_heap_vs_sorted_verify") == "EXACT_PASS"
assert py_run.get("parity_delta_vs_full_5pct") == "EXACT_PASS"

TIME_KEYS = [
    "init_full_ns",
    "delta_5pct_100b_ns",
    "full_5pct_100b_ns",
    "delta_1pct_100b_ns",
    "full_1pct_100b_ns",
    "delta_5pct_nomerkle_100b_ns",
    "full_5pct_nomerkle_100b_ns",
    "mc_100k_ns",
]

def summarize(runs, keys):
    res = {}
    for k in keys:
        vals = [r[k] for r in runs if k in r]
        if vals:
            res[k] = {
                "median_ns": int(statistics.median(vals)),
                "min_ns": int(min(vals)),
                "max_ns": int(max(vals)),
                "samples_ns": vals,
            }
    return res

om_sum = summarize(om_runs, TIME_KEYS)
c_sum  = summarize(c_runs, TIME_KEYS)
py_sum = summarize([py_run], [k for k in TIME_KEYS if k in py_run])

def throughput_metrics(ns_100b, portfolio_n=65536, batches=100, dirty_per_b=3277):
    sec = ns_100b / 1e9
    return {
        "total_ms": round(ns_100b / 1e6, 3),
        "per_batch_ms": round((ns_100b / batches) / 1e6, 4),
        "per_batch_us": round((ns_100b / batches) / 1e3, 2),
        "portfolio_policies_per_sec": round((portfolio_n * batches) / sec, 1),
        "mutated_policies_per_sec": round((dirty_per_b * batches) / sec, 1),
    }

def mc_metrics(ns_100k, trials_n=100000):
    sec = ns_100k / 1e9
    return {
        "total_ms": round(ns_100k / 1e6, 4),
        "trials_per_sec": round(trials_n / sec, 1),
        "ns_per_trial": round(ns_100k / trials_n, 2),
    }

gcc_ver = subprocess.check_output(["gcc", "--version"], text=True).splitlines()[0]
py_ver = subprocess.check_output(["python3", "--version"], text=True).strip()
uname = subprocess.check_output(["uname", "-a"], text=True).strip()
file_om = subprocess.check_output(["file", "bin/actuary_bench"], text=True).strip()
file_c  = subprocess.check_output(["file", "bin/actuary_ref_c"], text=True).strip()

bin_sizes = {
    "actuary_bench_om2_bytes": os.path.getsize("bin/actuary_bench"),
    "actuary_bench_om2_kb": round(os.path.getsize("bin/actuary_bench") / 1024.0, 2),
    "actuary_gate_om2_bytes": os.path.getsize("bin/actuary_gate"),
    "actuary_gate_om2_kb": round(os.path.getsize("bin/actuary_gate") / 1024.0, 2),
    "actuary_ref_c_unstripped_bytes": os.path.getsize("bin/actuary_ref_c"),
    "actuary_ref_c_unstripped_kb": round(os.path.getsize("bin/actuary_ref_c") / 1024.0, 2),
    "actuary_ref_c_stripped_bytes": os.path.getsize("bin/actuary_ref_c_stripped"),
    "actuary_ref_c_stripped_kb": round(os.path.getsize("bin/actuary_ref_c_stripped") / 1024.0, 2),
    "rule_good_om2_bytes": os.path.getsize("bin/gate_rule_good"),
    "rule_good_om2_kb": round(os.path.getsize("bin/gate_rule_good") / 1024.0, 2),
}

om_d5 = om_sum["delta_5pct_100b_ns"]["median_ns"]
om_f5 = om_sum["full_5pct_100b_ns"]["median_ns"]
om_d1 = om_sum["delta_1pct_100b_ns"]["median_ns"]
om_f1 = om_sum["full_1pct_100b_ns"]["median_ns"]
om_d5nm = om_sum["delta_5pct_nomerkle_100b_ns"]["median_ns"]
om_f5nm = om_sum["full_5pct_nomerkle_100b_ns"]["median_ns"]
om_mc = om_sum["mc_100k_ns"]["median_ns"]

c_d5 = c_sum["delta_5pct_100b_ns"]["median_ns"]
c_f5 = c_sum["full_5pct_100b_ns"]["median_ns"]
c_d1 = c_sum["delta_1pct_100b_ns"]["median_ns"]
c_f1 = c_sum["full_1pct_100b_ns"]["median_ns"]
c_d5nm = c_sum["delta_5pct_nomerkle_100b_ns"]["median_ns"]
c_f5nm = c_sum["full_5pct_nomerkle_100b_ns"]["median_ns"]
c_mc = c_sum["mc_100k_ns"]["median_ns"]

py_d5 = py_sum["delta_5pct_100b_ns"]["median_ns"]
py_f5 = py_sum["full_5pct_100b_ns"]["median_ns"]
py_d1 = py_sum["delta_1pct_100b_ns"]["median_ns"]
py_d5nm = py_sum["delta_5pct_nomerkle_100b_ns"]["median_ns"]
py_f5nm = py_sum["full_5pct_nomerkle_100b_ns"]["median_ns"]
py_mc = py_sum["mc_100k_ns"]["median_ns"]

results = {
    "schema": "omega-actuary-h2h-v1",
    "evidence_class": "MEASURED_DGX_SPARK_GRACE_A64",
    "environment": {
        "host": platform.node(),
        "uname": uname,
        "cpu_pin": f"taskset -c {cpu_pin} (Cortex-X925)",
        "trials_om2_c": trials,
        "trials_python": 1,
        "omc_path": omc_bin,
        "omc_sha256": omc_sha,
        "gcc_version": gcc_ver,
        "gcc_flags": "-O3 -mcpu=native -Wall -Wextra -Werror",
        "python_version": py_ver,
        "elf_om2": file_om,
        "elf_c": file_c,
    },
    "workload": {
        "policies": 65536,
        "merkle_nodes": 131071,
        "merkle_height": 16,
        "batches": 100,
        "mutated_5pct_per_batch": 3277,
        "mutated_1pct_per_batch": 656,
        "mc_trials": 100000,
        "mc_tail_k": 500,
        "arithmetic": "exact 64-bit signed integer minor units (cents & basis points), zero floats",
    },
    "parity_verdict": "BIT_EXACT_PASS_ALL_ENGINES",
    "gate_verdict": "PASS 8/8",
    "exact_outputs": {k: ref[k] for k in PARITY_KEYS},
    "binary_sizes": bin_sizes,
    "raw_timings": {
        "om2": om_sum,
        "c_gcc_o3_native": c_sum,
        "python3": py_sum,
    },
    "derived_metrics": {
        "om2_delta_5pct_merkle": throughput_metrics(om_d5, 65536, 100, 3277),
        "om2_full_5pct_merkle": throughput_metrics(om_f5, 65536, 100, 3277),
        "om2_delta_1pct_merkle": throughput_metrics(om_d1, 65536, 100, 656),
        "om2_full_1pct_merkle": throughput_metrics(om_f1, 65536, 100, 656),
        "om2_delta_5pct_nomerkle": throughput_metrics(om_d5nm, 65536, 100, 3277),
        "om2_full_5pct_nomerkle": throughput_metrics(om_f5nm, 65536, 100, 3277),
        "om2_mc_100k": mc_metrics(om_mc),
        "c_delta_5pct_merkle": throughput_metrics(c_d5, 65536, 100, 3277),
        "c_full_5pct_merkle": throughput_metrics(c_f5, 65536, 100, 3277),
        "c_delta_1pct_merkle": throughput_metrics(c_d1, 65536, 100, 656),
        "c_full_1pct_merkle": throughput_metrics(c_f1, 65536, 100, 656),
        "c_delta_5pct_nomerkle": throughput_metrics(c_d5nm, 65536, 100, 3277),
        "c_full_5pct_nomerkle": throughput_metrics(c_f5nm, 65536, 100, 3277),
        "c_mc_100k": mc_metrics(c_mc),
        "py_delta_5pct_merkle": throughput_metrics(py_d5, 65536, 100, 3277),
        "py_full_5pct_merkle": throughput_metrics(py_f5, 65536, 100, 3277),
        "py_delta_1pct_merkle": throughput_metrics(py_d1, 65536, 100, 656),
        "py_delta_5pct_nomerkle": throughput_metrics(py_d5nm, 65536, 100, 3277),
        "py_full_5pct_nomerkle": throughput_metrics(py_f5nm, 65536, 100, 3277),
        "py_mc_100k": mc_metrics(py_mc),
    },
    "speedups": {
        "om2_delta_vs_om2_full_5pct_merkle": round(om_f5 / om_d5, 2),
        "om2_delta_vs_om2_full_1pct_merkle": round(om_f1 / om_d1, 2),
        "om2_delta_vs_om2_full_5pct_nomerkle": round(om_f5nm / om_d5nm, 2),
        "om2_delta_vs_c_full_5pct_merkle": round(c_f5 / om_d5, 2),
        "om2_delta_vs_c_delta_5pct_merkle": round(c_d5 / om_d5, 3),
        "om2_delta_vs_c_delta_1pct_merkle": round(c_d1 / om_d1, 3),
        "om2_delta_vs_py_delta_5pct_merkle": round(py_d5 / om_d5, 2),
        "om2_delta_vs_py_full_5pct_merkle": round(py_f5 / om_d5, 2),
        "om2_delta_vs_py_delta_5pct_nomerkle": round(py_d5nm / om_d5nm, 1),
        "om2_delta_vs_py_full_5pct_nomerkle": round(py_f5nm / om_d5nm, 1),
        "om2_delta_vs_c_delta_5pct_nomerkle": round(c_d5nm / om_d5nm, 3),
        "om2_mc_vs_py_mc": round(py_mc / om_mc, 2),
        "om2_mc_vs_c_mc": round(c_mc / om_mc, 3),
        "c_mc_vs_om2_mc": round(om_mc / c_mc, 2),
    },
}

os.makedirs("docs/evidence", exist_ok=True)
with open("docs/evidence/results.json", "w", encoding="utf-8") as f:
    json.dump(results, f, indent=2)
    f.write("\n")

print("=== SUMMARY (docs/evidence/results.json) ===")
print(json.dumps({
    "parity_verdict": results["parity_verdict"],
    "binary_sizes": results["binary_sizes"],
    "derived_metrics": results["derived_metrics"],
    "speedups": results["speedups"],
}, indent=2))
PYEOF
