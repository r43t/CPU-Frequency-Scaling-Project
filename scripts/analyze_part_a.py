"""ESP32 Part A: analyze GPIO-marked INA219 CSV recordings.

Example: python analyze_part_a.py --day8 day8_partA_raw.csv --day9 day9_partA_raw.csv

IMPORTANT: Marker edges and frequency labels are inferred from the planned run order.
ESP32 per-trial timer, checksum and clock readbacks must be captured separately.
"""
import argparse
from pathlib import Path
import numpy as np
import pandas as pd

REPS = {32: 2467, 64: 313, 96: 94}
ORDERS = ((80, 160, 240), (160, 240, 80), (240, 80, 160))
REQUIRED = ["timestamp_us", "voltage_V", "current_mA", "power_mW", "marker_before", "marker_after", "boundary_overlap"]


def schedule(day):
    result = []
    for round_index in range(5):
        for freq in ORDERS[round_index % 3]:
            for size in ((32, 64) if day == 8 else (96,)):
                result.append((round_index + 1, size, freq, REPS[size]))
    return result


def analyze_file(filename, day):
    df = pd.read_csv(filename)
    missing = set(REQUIRED) - set(df.columns)
    if missing:
        raise ValueError(f"{filename}: missing columns {sorted(missing)}")
    for name in REQUIRED:
        df[name] = pd.to_numeric(df[name], errors="coerce")
    if df[REQUIRED].isna().any().any():
        raise ValueError(f"{filename}: nonnumeric/missing values detected; inspect raw file")
    if not df['timestamp_us'].is_monotonic_increasing or df['timestamp_us'].duplicated().any():
        raise ValueError(f"{filename}: timestamps not strictly increasing")

    # A transition between adjacent before-read marker observations bounds a pulse.
    state = df['marker_before'].to_numpy(dtype=int)
    if not np.isin(state, [0, 1]).all():
        raise ValueError("Invalid GPIO marker values")
    rises = np.flatnonzero((state[:-1] == 0) & (state[1:] == 1)) + 1
    falls = np.flatnonzero((state[:-1] == 1) & (state[1:] == 0)) + 1
    pairs = []
    for s in rises:
        later_falls = falls[falls > s]
        if not len(later_falls):
            continue
        e = int(later_falls[0])
        if s > 0 and e < len(df):
            pairs.append((int(s), e))
    # Avoid duplicated matches if data are malformed.
    pairs = list(dict.fromkeys(pairs))
    plan = schedule(day)
    if len(pairs) != len(plan):
        raise ValueError(f"Day {day}: found {len(pairs)} complete HIGH pulses; expected {len(plan)}. "
                         "Do not assign frequency labels until the missing/extra pulses are investigated.")

    rows = []
    for index, ((start, stop), (rnd, size, mhz, repetitions)) in enumerate(zip(pairs, plan), 1):
        # Candidate active rows with stable observed GPIO HIGH state.
        segment = df.iloc[start:stop].copy()
        good = segment[(segment['marker_before'] == 1) &
                       (segment['marker_after'] == 1) &
                       (segment['boundary_overlap'] == 0)].copy()
        boundary_count = int(segment['boundary_overlap'].sum())
        valid_samples = good[['timestamp_us', 'power_mW', 'voltage_V', 'current_mA']].to_numpy()
        marker_time_s = (float(df['timestamp_us'].iloc[stop]) - float(df['timestamp_us'].iloc[start])) / 1e6
        reason = []
        if marker_time_s < 10:
            reason.append('batch_under_10s')
        if len(good) < 3:
            reason.append('too_few_stable_samples')
        if not np.isfinite(valid_samples).all():
            reason.append('nonfinite_sensor_value')
        if (good['power_mW'] < 0).any():
            reason.append('negative_active_power')
        if good['timestamp_us'].diff().dropna().max() > 20000:
            reason.append('active_sampling_gap_over_20ms')

        energy_j = np.nan
        mean_power_w = np.nan
        mean_voltage = np.nan
        mean_current = np.nan
        if len(good) >= 3 and not reason:
            t = good['timestamp_us'].to_numpy(dtype=float) / 1e6
            p = good['power_mW'].to_numpy(dtype=float) / 1000
            # Measured part of the marked active window, excluding ambiguous edges.
            measured_time_s = t[-1] - t[0]
            core_energy_j = float(np.trapezoid(p, t))
            # Extend by observed state-edge timing using nearest stable power level.
            # This is a boundary estimate, NOT a measured ADC integration outside the core.
            left_s = max(0, t[0] - float(df['timestamp_us'].iloc[start]) / 1e6)
            right_s = max(0, float(df['timestamp_us'].iloc[stop]) / 1e6 - t[-1])
            energy_j = core_energy_j + p[0] * left_s + p[-1] * right_s
            mean_power_w = energy_j / marker_time_s
            mean_voltage = float(good['voltage_V'].mean())
            mean_current = float(good['current_mA'].mean())
        rows.append({
            'trial_id': f'D{day}_{index:02d}', 'round': rnd, 'size': size,
            'frequency_mhz_inferred': mhz, 'R': repetitions,
            'marker_duration_s_approx': marker_time_s,
            'stable_active_samples': len(good), 'boundary_overlap_samples': boundary_count,
            'mean_voltage_V': mean_voltage, 'mean_current_mA': mean_current,
            'mean_power_mW': mean_power_w * 1000,
            'batch_energy_J_est': energy_j,
            'energy_per_kernel_mJ_est': energy_j * 1000 / repetitions,
            'time_per_kernel_ms_est': marker_time_s * 1000 / repetitions,
            'throughput_kernels_s_est': repetitions / marker_time_s,
            'EDP_per_kernel_mJ_ms_est': (energy_j * 1000 / repetitions) * (marker_time_s * 1000 / repetitions),
            'EDP_batch_J_s_est': energy_j * marker_time_s,
            'sensor_samples_status': 'PASS' if not reason else 'FAIL',
            'checksum_status': 'NOT_CAPTURED', 'cpu_readback_status': 'NOT_CAPTURED',
            'esp32_time_status': 'NOT_CAPTURED',
            'overall_status': 'PROVISIONAL' if not reason else 'INVALID',
            'invalid_reason': ';'.join(reason)
        })
    return pd.DataFrame(rows)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--day8', type=Path, required=True)
    parser.add_argument('--day9', type=Path, default=None)
    parser.add_argument('--out', type=Path, default=Path('part_a_analysis'))
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    parts = [analyze_file(args.day8, 8)]
    if args.day9:
        parts.append(analyze_file(args.day9, 9))
    trials = pd.concat(parts, ignore_index=True)
    trials.to_csv(args.out / 'part_a_trials_provisional.csv', index=False)
    valid = trials[trials['sensor_samples_status'] == 'PASS']
    features = ['marker_duration_s_approx', 'mean_power_mW', 'batch_energy_J_est',
                'energy_per_kernel_mJ_est', 'EDP_per_kernel_mJ_ms_est',
                'throughput_kernels_s_est']
    summaries = []
    for (size, freq), g in valid.groupby(['size', 'frequency_mhz_inferred'], sort=True):
        out = {'size': size, 'frequency_mhz_inferred': freq, 'n': len(g)}
        for col in features:
            values = g[col]
            out[col+'_mean'] = values.mean()
            out[col+'_sd'] = values.std(ddof=1) if len(values) > 1 else np.nan
            out[col+'_min'] = values.min()
            out[col+'_max'] = values.max()
        summaries.append(out)
    summary = pd.DataFrame(summaries)
    summary.to_csv(args.out / 'part_a_summary_statistics.csv', index=False)
    trials[trials.overall_status == 'INVALID'].to_csv(args.out / 'invalid_trials.csv', index=False)
    print('Captured:', len(trials), '| provisional:', int((trials.overall_status == 'PROVISIONAL').sum()),
          '| invalid:', int((trials.overall_status == 'INVALID').sum()))
    print('Output folder:', args.out)
    print(summary[['size', 'frequency_mhz_inferred', 'n',
                   'mean_power_mW_mean', 'batch_energy_J_est_mean',
                   'energy_per_kernel_mJ_est_mean']].to_string(index=False))
    print('\nNOTE: Reported timing/energy relies on sampled GPIO edges; ESP32 timer metadata')
    print('and independent sensor accuracy/calibration uncertainty have not been verified.')


if __name__ == '__main__':
    main()
