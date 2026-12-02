#!/usr/bin/env python3
"""Create Day 13 Part B report figures from validated Day 12 measurements.

Run from final_project/scripts:
  python plot_part_b.py --analysis-dir ../data/day12_analysis \
      --raw-dir ../data/day12_official_run1 \
      --output-dir ../data/day13_part_b_figures

Requires numpy, pandas, matplotlib. Never rescales the Seeeduino clock.
"""
import argparse
from pathlib import Path
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

FREQS = (80, 160, 240)
POLICIES = ('AWAKE', 'LIGHT_SLEEP')
COLORS = {'AWAKE': '#365c93', 'LIGHT_SLEEP': '#138a77'}
EXPECTED_RAW = {
    'timestamp_us', 'dt_us', 'voltage_V', 'current_mA', 'power_mW',
    'marker_before', 'marker_after', 'boundary_overlap',
    'window_before', 'window_after', 'window_overlap'
}


def read_inputs(analysis_dir):
    trial = pd.read_csv(analysis_dir / 'part_b_trial_energy.csv')
    summary = pd.read_csv(analysis_dir / 'part_b_energy_summary.csv')
    needed_trial = {'policy','frequency_mhz','trial','energy_window_j','energy_per_period_mj','mean_power_mw','window_seconds_seeeduino','jobs_detected','passed_csv_checks'}
    needed_summary = {'policy','frequency_mhz','trials','mean_window_energy_j','sd_window_energy_j','mean_energy_per_period_mj','sd_energy_per_period_mj','mean_power_mw','mean_observed_duration_s'}
    if not needed_trial.issubset(trial.columns) or not needed_summary.issubset(summary.columns):
        raise ValueError('Unexpected analysis CSV columns; regenerate with analyze_part_b.py')
    keys = {(p, f, k) for p in POLICIES for f in FREQS for k in (1, 2, 3)}
    actual = list(zip(trial.policy, trial.frequency_mhz, trial.trial))
    if len(actual) != 18 or set(actual) != keys or len(set(actual)) != 18:
        raise ValueError('Expected exactly 18 unique trials across 6 combinations')
    if len(summary) != 6 or set(zip(summary.policy, summary.frequency_mhz)) != {(p, f) for p in POLICIES for f in FREQS}:
        raise ValueError('Expected 6 unique summary combinations')
    if not (trial.jobs_detected == 20).all() or not trial.passed_csv_checks.astype(str).str.lower().eq('true').all():
        raise ValueError('One or more trials failed previously reported CSV checks')
    if not (summary.trials == 3).all():
        raise ValueError('Expected exactly three trials per configuration')
    # Confirm summaries are derived from these trial rows (not a mismatched dataset).
    for p in POLICIES:
        for f in FREQS:
            x = trial[(trial.policy == p) & (trial.frequency_mhz == f)].energy_window_j
            y = summary[(summary.policy == p) & (summary.frequency_mhz == f)].iloc[0]
            if not np.isclose(x.mean(), y.mean_window_energy_j, atol=1e-6) or not np.isclose(x.std(ddof=1), y.sd_window_energy_j, atol=1e-6):
                raise ValueError(f'Inconsistent trial / summary data for {p}, {f} MHz')
    return trial, summary.set_index(['policy','frequency_mhz'])


def style():
    plt.rcParams.update({'font.size': 10, 'axes.spines.top': False,
                         'axes.spines.right': False, 'savefig.dpi': 220,
                         'figure.dpi': 110, 'axes.grid': False})


def save(fig, folder, stem):
    for ext in ('png','pdf'):
        fig.savefig(folder / f'{stem}.{ext}', bbox_inches='tight')
    plt.close(fig)


def grouped_plot(summary, output, column_mean, column_sd, ylabel, title, stem):
    fig, ax = plt.subplots(figsize=(7.3, 4.6))
    pos = np.arange(len(FREQS)); width = 0.34
    for idx,p in enumerate(POLICIES):
        sub = [summary.loc[(p,f)] for f in FREQS]
        vals = [r[column_mean] for r in sub]
        errs = [r[column_sd] for r in sub] if column_sd else None
        centers = pos + (idx - .5) * width
        ax.bar(centers, vals, width, yerr=errs, capsize=4 if errs else 0,
               label=p.replace('_',' '), color=COLORS[p], alpha=.93)
        for x,y in zip(centers,vals):
            ax.annotate(f'{y:.2f}', (x,y), xytext=(0,6), textcoords='offset points',
                        ha='center', va='bottom', fontsize=8)
    ax.set_xticks(pos, [str(f) for f in FREQS])
    ax.set_xlabel('CPU frequency (MHz)'); ax.set_ylabel(ylabel)
    ax.set_title(title, pad=13)
    ax.set_ylim(bottom=0, top=ax.get_ylim()[1]*1.12)
    ax.grid(axis='y', alpha=.2); ax.set_axisbelow(True)
    ax.legend(frameon=False)
    fig.tight_layout()
    save(fig, output, stem)


def savings_plot(summary, output):
    savings=[]
    for f in FREQS:
        awake=summary.loc[('AWAKE',f)].mean_window_energy_j
        sleep=summary.loc[('LIGHT_SLEEP',f)].mean_window_energy_j
        savings.append(100*(1-sleep/awake))
    fig,ax=plt.subplots(figsize=(6.8,4.3))
    bars=ax.bar([str(f) for f in FREQS], savings, width=.55, color=COLORS['LIGHT_SLEEP'])
    ax.bar_label(bars, fmt='%.1f%%', padding=5)
    ax.set_xlabel('CPU frequency (MHz)'); ax.set_ylabel('Measured energy reduction (%)')
    ax.set_title('LIGHT_SLEEP energy reduction relative to AWAKE', pad=12)
    ax.set_ylim(0,max(savings)*1.17); ax.grid(axis='y',alpha=.2); ax.set_axisbelow(True)
    fig.tight_layout(); save(fig,output,'part_b_energy_savings')
    return savings


def unwrap(raw):
    raw=np.asarray(raw,dtype=np.int64)
    dif=np.diff(raw)
    if np.any((dif<0)&(dif>-(1<<31))):
        raise ValueError('Invalid timestamp reversal in raw trace')
    offsets=np.r_[0,np.cumsum(dif<-(1<<31))] * (1<<32)
    return raw.astype(np.float64)+offsets.astype(np.float64)


def start_boundary(t, df):
    before=df.window_before.to_numpy();after=df.window_after.to_numpy()
    idx=np.flatnonzero((before==0)&(after==1))
    if len(idx)==1: return t[idx[0]]
    idx=np.flatnonzero((after[:-1]==0)&(before[1:]==1))
    if len(idx)!=1: raise ValueError('Could not find exactly one window start')
    i=idx[0]
    return (t[i]+t[i+1])/2


def load_trace(path):
    df=pd.read_csv(path)
    if not EXPECTED_RAW.issubset(df.columns):
        raise ValueError(f'Unexpected raw CSV format: {path}')
    t=unwrap(df.timestamp_us.to_numpy())
    t0=start_boundary(t,df)
    return (t-t0)/1e6, df


def timeline_plot(raw_dir, output, f, trial, seconds):
    fig,axes=plt.subplots(2,1,figsize=(9.4,6.3),sharex=True)
    for ax,p in zip(axes,POLICIES):
        filename=f'partB_{p.lower()}_{f}MHz_trial{trial}.csv'
        path=raw_dir/filename
        if not path.exists(): raise FileNotFoundError(f'Missing representative raw trace: {path}')
        t,df=load_trace(path)
        window=(t>=0)&(t<=seconds)
        tw=t[window]; power=df.power_mW.to_numpy()[window]
        if len(tw)<100: raise ValueError(f'Not enough samples in {filename}')
        ax.plot(tw, power, color=COLORS[p], lw=.9)
        # Shade computation pulse intervals, inferred from measured GPIO25 level.
        marker=df.marker_after.to_numpy()[window]
        edges=np.r_[0,np.flatnonzero(np.diff(marker)!=0)+1,len(marker)]
        for a,b in zip(edges[:-1],edges[1:]):
            if marker[a]==1:
                ax.axvspan(tw[a],tw[min(b,len(tw)-1)], color='#f59f36',alpha=.22,linewidth=0)
        ax.set_ylabel('Power (mW)')
        ax.set_title(p.replace('_',' ') + f' · {f} MHz · trial {trial}',loc='left',fontsize=10)
        ax.grid(alpha=.18)
    axes[-1].set_xlabel('Time since GPIO26 window start (Seeeduino seconds)')
    axes[-1].set_xlim(0,seconds)
    fig.suptitle('Representative power trace (orange shading = GPIO25 job active)',y=1.02)
    fig.tight_layout();save(fig,output,'part_b_representative_timeline')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--analysis-dir',type=Path,required=True,
                        help='Folder with part_b_trial_energy.csv and part_b_energy_summary.csv')
    parser.add_argument('--raw-dir',type=Path,required=True,
                        help='Folder with original 18 partB_*.csv files')
    parser.add_argument('--output-dir',type=Path,required=True)
    parser.add_argument('--trace-frequency',type=int,choices=FREQS,default=160)
    parser.add_argument('--trace-trial',type=int,choices=(1,2,3),default=2)
    parser.add_argument('--trace-seconds',type=float,default=12.0)
    args=parser.parse_args()
    if not (0 < args.trace_seconds <= 60): parser.error('--trace-seconds must be in (0,60]')
    _,summary=read_inputs(args.analysis_dir)
    args.output_dir.mkdir(parents=True,exist_ok=True)
    style()
    grouped_plot(summary,args.output_dir,'mean_window_energy_j','sd_window_energy_j',
                 'Energy per observation window (J)',
                 'Whole-window energy (mean ± trial SD, n = 3)', 'part_b_window_energy')
    grouped_plot(summary,args.output_dir,'mean_energy_per_period_mj','sd_energy_per_period_mj',
                 'Energy per 3-second period (mJ)',
                 'Periodic energy (mean ± trial SD, n = 3)', 'part_b_period_energy')
    grouped_plot(summary,args.output_dir,'mean_power_mw',None,
                 'Mean measured power (mW)',
                 'Whole-window average power (n = 3 trials)', 'part_b_mean_power')
    savings=savings_plot(summary,args.output_dir)
    timeline_plot(args.raw_dir,args.output_dir,args.trace_frequency,args.trace_trial,args.trace_seconds)
    print('Validated 18 per-trial results against 6 summary rows.')
    print('Created 5 Part B figures (5 PNG + 5 PDF).')
    print('Energy savings: '+', '.join(f'{f} MHz: {s:.2f}%' for f,s in zip(FREQS,savings)))
    print('Timeline uses uncorrected Seeeduino timestamps; orange shading marks GPIO25 HIGH.')
    print('SD error bars show trial variation, NOT instrument calibration uncertainty.')
    print(f'Output directory: {args.output_dir}')

if __name__=='__main__': main()
