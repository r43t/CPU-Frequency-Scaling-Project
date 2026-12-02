#!/usr/bin/env python3
"""Generate report-ready Part A CPU-scaling plots from provisional trial CSV.

Input: part_a_trials_provisional.csv (45 trials, 3 dimensions x 3 MHz x 5 repeats)
Output: 12 PNG and 12 PDF plots, plus figure_statistics.csv and manifest.txt.

The underlying timing, energy, and EDP fields are estimates inferred from
GPIO marker/power traces, NOT independently verified ESP32 execution logs.
"""
from __future__ import annotations

import argparse
import csv
import math
from pathlib import Path
import statistics
import sys

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

EXPECTED_SIZES = (32, 64, 96)
EXPECTED_FREQUENCIES = (80, 160, 240)
EXPECTED_REPEATS = 5

PLOTS = (
    ('time_per_kernel_ms_est', 'execution_time', 'Estimated time per kernel (ms)',
     'Estimated kernel execution time'),
    ('mean_power_mW', 'active_power', 'Mean measured active power (mW)',
     'Mean active board power'),
    ('energy_per_kernel_mJ_est', 'active_energy', 'Estimated energy per kernel (mJ)',
     'Estimated active energy per kernel'),
    ('EDP_per_kernel_mJ_ms_est', 'edp', 'Estimated EDP per kernel (mJ·ms)',
     'Estimated energy-delay product per kernel'),
)

REQUIRED = {'trial_id', 'size', 'frequency_mhz_inferred', 'R', 'overall_status',
            *(spec[0] for spec in PLOTS)}


def parse_args():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--input', required=True, type=Path,
                   help='Path to part_a_trials_provisional.csv')
    p.add_argument('--output-dir', required=True, type=Path,
                   help='Directory to create figures and statistics')
    p.add_argument('--dpi', type=int, default=220)
    return p.parse_args()


def load_and_validate(path):
    if not path.is_file():
        raise ValueError(f'Input file does not exist: {path}')
    groups = {(size, freq): [] for size in EXPECTED_SIZES
              for freq in EXPECTED_FREQUENCIES}
    seen_ids = set()
    with path.open('r', newline='', encoding='utf-8-sig') as f:
        reader = csv.DictReader(f)
        missing = REQUIRED - set(reader.fieldnames or [])
        if missing:
            raise ValueError(f'Missing CSV columns: {sorted(missing)}')
        for line_number, row in enumerate(reader, 2):
            try:
                ident = row['trial_id'].strip()
                if not ident or ident in seen_ids:
                    raise ValueError(f'missing/duplicate trial_id: {ident!r}')
                seen_ids.add(ident)
                size = int(row['size'])
                freq = int(row['frequency_mhz_inferred'])
                repeats = int(row['R'])
                status = row['overall_status'].strip()
                if status != 'PROVISIONAL':
                    raise ValueError(f'expected PROVISIONAL overall_status, got {status!r}')
                if repeats <= 0:
                    raise ValueError('R must be positive')
                vals = {name: float(row[name]) for name, *_ in PLOTS}
                if any(not math.isfinite(v) or v <= 0 for v in vals.values()):
                    raise ValueError('metric values must be finite and positive')
                if (size, freq) not in groups:
                    raise ValueError(f'unexpected size/frequency: {(size, freq)}')
                groups[(size, freq)].append({'trial_id': ident, 'R': repeats, **vals})
            except (KeyError, TypeError, ValueError) as exc:
                raise ValueError(f'Invalid data on CSV line {line_number}: {exc}') from exc

    for (size, freq), rows in groups.items():
        if len(rows) != EXPECTED_REPEATS:
            raise ValueError(f'{size}x{size}, {freq} MHz: expected '
                             f'{EXPECTED_REPEATS} trials, got {len(rows)}')
        if len({r['R'] for r in rows}) != 1:
            raise ValueError(f'{size}x{size}, {freq} MHz: inconsistent R values')
    return groups


def summarize(groups):
    summary = []
    for size in EXPECTED_SIZES:
        for freq in EXPECTED_FREQUENCIES:
            rows = groups[(size, freq)]
            entry = {'size': size, 'frequency_mhz_inferred': freq,
                     'n': len(rows), 'R': rows[0]['R']}
            for field, *_ in PLOTS:
                data = [r[field] for r in rows]
                entry[field + '_mean'] = statistics.mean(data)
                entry[field + '_sd'] = statistics.stdev(data)
            summary.append(entry)
    return summary


def make_plots(summary, output_dir, dpi):
    plt.rcParams.update({'font.size': 10, 'axes.titlesize': 12,
                         'axes.labelsize': 10, 'figure.dpi': 120,
                         'savefig.dpi': dpi, 'pdf.fonttype': 42})
    saved = []
    for size in EXPECTED_SIZES:
        items = [r for r in summary if r['size'] == size]
        xs = [r['frequency_mhz_inferred'] for r in items]
        for metric, filename_tag, y_label, title in PLOTS:
            ys = [r[metric + '_mean'] for r in items]
            std = [r[metric + '_sd'] for r in items]
            fig, ax = plt.subplots(figsize=(6.5, 4.2), layout='constrained')
            ax.errorbar(xs, ys, yerr=std, fmt='o-', capsize=4,
                        linewidth=1.8, markersize=6, label='Mean ± sample SD (n=5)')
            ax.set_xticks(EXPECTED_FREQUENCIES)
            ax.set_xlabel('Inferred ESP32 CPU frequency (MHz)')
            ax.set_ylabel(y_label)
            ax.set_title(f'{title} — {size}×{size} matrix')
            ax.set_ylim(bottom=0)
            ax.grid(True, alpha=0.25, linewidth=0.6)
            ax.legend(loc='best', fontsize=8)
            fig.text(0.5, 0.007,
                     'Part A provisional estimates; frequency inferred, execution timing not independently logged.',
                     ha='center', va='bottom', fontsize=7, color='0.35')
            stem = f'part_a_{filename_tag}_{size}x{size}'
            for ext in ('png', 'pdf'):
                target = output_dir / f'{stem}.{ext}'
                fig.savefig(target, bbox_inches='tight', pad_inches=0.18)
                saved.append(target)
            plt.close(fig)
    return saved


def main():
    args = parse_args()
    if not 72 <= args.dpi <= 600:
        raise ValueError('--dpi must be between 72 and 600')
    groups = load_and_validate(args.input)
    summary = summarize(groups)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    stats_path = args.output_dir / 'part_a_figure_statistics.csv'
    with stats_path.open('w', newline='', encoding='utf-8') as f:
        writer = csv.DictWriter(f, fieldnames=list(summary[0]))
        writer.writeheader()
        writer.writerows(summary)
    saved = make_plots(summary, args.output_dir, args.dpi)
    manifest_path = args.output_dir / 'figure_manifest.txt'
    manifest_path.write_text(
        'Part A provisional figures (each point is mean ± sample SD over 5 trials).\n'
        'Frequency inferred from trial ordering; kernel time is power-marker-derived.\n'
        'Energy and EDP are estimated from the power measurements.\n'
        'These plots are not independently validated by CPU readback, checksum or ESP32 timing logs.\n\n'
        + '\n'.join(str(p.name) for p in saved) + '\n', encoding='utf-8')
    print('Validated 45 provisional Part A trials: 3 sizes × 3 frequencies × 5 repeats.')
    print(f'Saved {len(saved)//2} plots in PNG and PDF format to {args.output_dir}')
    print(f'Statistics: {stats_path}')
    print(f'Manifest: {manifest_path}')
    print('CAUTION: Part A timing/energy estimates are provisional; no independent ESP32 timing/readback.')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        sys.exit(1)
