#!/usr/bin/env python3
"""Analyze Day 12 ESP32 Part B INA219 whole-window power traces.

Usage:
    python analyze_part_b.py --input-dir ../data/day12_official_run1 --output-dir ../data/day12_analysis

Needs: pip install numpy pandas

Reports energy on the Seeeduino's *uncalibrated* micros() timebase.
The nominal ESP32 scheduler window is 60 s; it is not used to silently rescale time.
"""

import argparse
import re
from pathlib import Path
import numpy as np
import pandas as pd

COLUMNS = [
    "timestamp_us", "dt_us", "voltage_V", "current_mA", "power_mW",
    "marker_before", "marker_after", "boundary_overlap",
    "window_before", "window_after", "window_overlap",
]
PERIODS = 20
PERIOD_US = 3_000_000
EXPECTED_WINDOW_S = PERIODS * PERIOD_US / 1e6
NAME = re.compile(r"partB_(awake|light_sleep)_(80|160|240)MHz_trial([123])\.csv$")


def unwrap_micros(raw):
    """Unwrap Arduino 32-bit micros() across counter rollovers."""
    raw = np.asarray(raw, dtype=np.uint64)
    if len(raw) < 3:
        raise ValueError("Too few timestamp samples")
    changes = np.diff(raw.astype(np.int64))
    # Only a very large backwards jump qualifies as a 32-bit rollover.
    if np.any((changes < 0) & (changes > -(1 << 31))):
        raise ValueError("Unexpected backwards timestamp")
    wraps = np.r_[0, np.cumsum(changes < -(1 << 31))]
    return raw.astype(np.float64) + wraps * float(1 << 32)


def crossing(t, before, after, direction):
    """Estimate one GPIO transition time from before/after reads.

    If transition straddles a single INA219 reading, the row timestamp
    is used as an estimate; otherwise the midpoint between adjacent rows.
    Return time and conservative +/- one sample interval uncertainty.
    """
    transitions = []
    # In-row transition: the timestamp is taken shortly before 'before'.
    for i in range(len(t)):
        if int(before[i]) == direction[0] and int(after[i]) == direction[1]:
            interval = float(t[min(i + 1, len(t) - 1)] - t[max(i - 1, 0)])
            transitions.append((float(t[i]), max(interval, 5_000.0)))
    # Between-row transition (stable before/after values).
    for i in range(1, len(t)):
        if int(after[i - 1]) == direction[0] and int(before[i]) == direction[1]:
            mid = (t[i - 1] + t[i]) / 2.0
            transitions.append((float(mid), float(t[i] - t[i - 1])))
    if len(transitions) != 1:
        raise ValueError(f"Expected one {direction} window transition; found {len(transitions)}")
    return transitions[0]


def integrate_between(times_us, powers_mw, start_us, end_us):
    """Linearly interpolate power at endpoints and integrate P(t) in joules."""
    if start_us < times_us[0] or end_us > times_us[-1] or start_us >= end_us:
        raise ValueError("Integration boundary not bracketed by samples")
    inside = (times_us > start_us) & (times_us < end_us)
    x = np.r_[start_us, times_us[inside], end_us]
    y = np.r_[np.interp(start_us, times_us, powers_mw),
              powers_mw[inside],
              np.interp(end_us, times_us, powers_mw)]
    return float(np.sum(0.5 * (y[:-1] + y[1:]) * np.diff(x)) / 1e9)  # mW * us -> J


def analyze(path, policy, mhz, trial):
    df = pd.read_csv(path)
    if list(df.columns) != COLUMNS:
        raise ValueError("CSV column names/order mismatch")
    if len(df) < 11_000:
        raise ValueError("Insufficient samples for ~60 s window")
    if df.isna().any().any():
        raise ValueError("Missing cells in CSV")
    for col in COLUMNS[5:]:
        if not df[col].isin([0, 1]).all():
            raise ValueError(f"Nonbinary marker: {col}")
    t = unwrap_micros(df.timestamp_us.to_numpy())
    diffs = np.diff(t)
    if np.any(diffs <= 0) or np.max(diffs) > 20_000:
        raise ValueError(f"Timestamp gap or reversal (max gap {np.max(diffs)} us)")
    if np.count_nonzero(df.power_mW.to_numpy() > 1.0) < 0.99 * len(df):
        raise ValueError("Missing or near-zero power samples")
    if (df.voltage_V <= 0).any() or (df.current_mA <= 0).any():
        raise ValueError("Nonpositive voltage/current sample")
    # Marker consistency (overlap fields must match the underlying readings).
    for flag, before, after in [
        ("boundary_overlap", "marker_before", "marker_after"),
        ("window_overlap", "window_before", "window_after"),
    ]:
        if not np.array_equal(df[flag].to_numpy(),
                              (df[before] != df[after]).astype(int).to_numpy()):
            raise ValueError(f"Inconsistent {flag}")
    wbefore = df.window_before.to_numpy()
    wafter = df.window_after.to_numpy()
    if wafter[0] != 0 or wafter[-1] != 0:
        raise ValueError("Pre- and post-window LOW boundary rows required")
    start, start_unc_us = crossing(t, wbefore, wafter, (0, 1))
    end, end_unc_us = crossing(t, wbefore, wafter, (1, 0))
    if end <= start:
        raise ValueError("Window end precedes start")
    span_s = (end - start) / 1e6
    if not 59.7 <= span_s <= 60.3:
        raise ValueError(f"Unexpected observed window duration: {span_s:.6f} s")
    # Require exactly 20 full computation pulses within the recorded window.
    job = df.marker_after.to_numpy()
    rises = np.flatnonzero((job[1:] == 1) & (job[:-1] == 0)) + 1
    falls = np.flatnonzero((job[1:] == 0) & (job[:-1] == 1)) + 1
    if len(rises) != PERIODS or len(falls) != PERIODS:
        raise ValueError(f"Expected 20 complete pulses; got {len(rises)} rises, {len(falls)} falls")
    if np.any(falls < rises) or np.any(rises[1:] < falls[:-1]):
        raise ValueError("Inconsistent job pulse sequence")
    power = df.power_mW.to_numpy(dtype=float)
    energy_j = integrate_between(t, power, start, end)
    # Conservative indicative boundary sensitivity: move boundaries within
    # +/- one recorded sample interval; NOT full instrument calibration error.
    plausible = []
    for da in (-start_unc_us / 2, 0, start_unc_us / 2):
        for db in (-end_unc_us / 2, 0, end_unc_us / 2):
            a = max(float(t[0]), start + da)
            b = min(float(t[-1]), end + db)
            if b > a:
                plausible.append(integrate_between(t, power, a, b))
    return {
        "policy": policy.upper(), "frequency_mhz": mhz, "trial": trial,
        "file": path.name, "csv_rows": len(df), "jobs_detected": len(rises),
        "window_seconds_seeeduino": round(span_s, 6),
        "scheduled_window_seconds_esp32": EXPECTED_WINDOW_S,
        "sample_dt_max_us": int(np.max(diffs)),
        "energy_window_j": energy_j,
        "energy_per_period_mj": energy_j * 1000.0 / PERIODS,
        "mean_power_mw": energy_j * 1000.0 / span_s,
        "boundary_sensitivity_low_j": min(plausible),
        "boundary_sensitivity_high_j": max(plausible),
        "start_boundary_unc_us": start_unc_us,
        "end_boundary_unc_us": end_unc_us,
        "passed_csv_checks": True,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input-dir", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    paths = sorted(args.input_dir.glob("partB_*MHz_trial*.csv"))
    if len(paths) != 18:
        parser.error(f"Expected exactly 18 official CSV files, found {len(paths)}")
    results = []
    seen = set()
    for path in paths:
        m = NAME.fullmatch(path.name)
        if not m:
            parser.error(f"Unexpected filename: {path.name}")
        policy, freq, trial = m.group(1), int(m.group(2)), int(m.group(3))
        key = (policy, freq, trial)
        if key in seen:
            parser.error(f"Duplicate trial: {key}")
        seen.add(key)
        try:
            results.append(analyze(path, policy, freq, trial))
        except (ValueError, OSError) as exc:
            parser.error(f"Invalid trial {path.name}: {exc}")
    trials = pd.DataFrame(results).sort_values(
        ["policy", "frequency_mhz", "trial"]
    )
    summary = (trials.groupby(["policy", "frequency_mhz"], as_index=False)
        .agg(trials=("trial", "count"),
             mean_window_energy_j=("energy_window_j", "mean"),
             sd_window_energy_j=("energy_window_j", "std"),
             mean_energy_per_period_mj=("energy_per_period_mj", "mean"),
             sd_energy_per_period_mj=("energy_per_period_mj", "std"),
             mean_power_mw=("mean_power_mw", "mean"),
             mean_observed_duration_s=("window_seconds_seeeduino", "mean")))
    if not summary.trials.eq(3).all() or len(summary) != 6:
        parser.error("Missing or duplicated frequency-policy combinations")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    p1 = args.output_dir / "part_b_trial_energy.csv"
    p2 = args.output_dir / "part_b_energy_summary.csv"
    trials.to_csv(p1, index=False, float_format="%.9f")
    summary.to_csv(p2, index=False, float_format="%.9f")
    print("Validated 18 CSVs; 20 complete job pulses per trial.")
    print("Energy uses recorded Seeeduino timestamps (no clock-rate correction).")
    print(summary.to_string(index=False, float_format=lambda v: f"{v:.4f}"))
    print(f"\nSaved: {p1}\nSaved: {p2}")
    print("NOTE: Match trial identities/checksums/deadlines/wake results to NVS report separately.")
    print("Boundary sensitivity is NOT total accuracy uncertainty; INA219 calibration is unverified.")


if __name__ == "__main__":
    main()
