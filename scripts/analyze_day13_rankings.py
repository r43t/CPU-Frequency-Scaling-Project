#!/usr/bin/env python3
"""Day 13: compare provisional Part A timing with ideal frequency scaling;
rank Part A active energy / EDP, and Part B periodic energy.

Part A measurements are power-trace-derived PROVISIONAL estimates.
Part B measurements use uncorrected Seeeduino timestamps.
"""
import argparse
from pathlib import Path
import pandas as pd
import matplotlib.pyplot as plt

P = argparse.ArgumentParser(description=__doc__)
P.add_argument('--part-a', required=True, type=Path, help='part_a_trials_provisional.csv')
P.add_argument('--part-b', required=True, type=Path, help='part_b_energy_summary.csv')
P.add_argument('--output-dir', required=True, type=Path)
a = P.parse_args()
a.output_dir.mkdir(parents=True, exist_ok=True)

part_a = pd.read_csv(a.part_a)
required_a = ['size','frequency_mhz_inferred','time_per_kernel_ms_est','energy_per_kernel_mJ_est','EDP_per_kernel_mJ_ms_est','overall_status']
missing = set(required_a)-set(part_a.columns)
if missing: raise ValueError(f'Part A missing columns: {sorted(missing)}')
if len(part_a)!=45 or set(part_a['size'])!={32,64,96} or set(part_a['frequency_mhz_inferred'])!={80,160,240}:
    raise ValueError('Expected 45 Part A trials: sizes 32/64/96, frequencies 80/160/240')
if not (part_a['overall_status']=='PROVISIONAL').all():
    raise ValueError('Part A status differs from expected PROVISIONAL; inspect source')
if not (part_a.groupby(['size','frequency_mhz_inferred']).size()==5).all():
    raise ValueError('Expected five Part A replicates per size/frequency')

agg = part_a.groupby(['size','frequency_mhz_inferred']).agg(
    trials=('time_per_kernel_ms_est','size'),
    time_ms=('time_per_kernel_ms_est','mean'),time_sd_ms=('time_per_kernel_ms_est','std'),
    energy_mj=('energy_per_kernel_mJ_est','mean'),energy_sd_mj=('energy_per_kernel_mJ_est','std'),
    edp_mj_ms=('EDP_per_kernel_mJ_ms_est','mean'),edp_sd_mj_ms=('EDP_per_kernel_mJ_ms_est','std'),
).reset_index().rename(columns={'frequency_mhz_inferred':'frequency_mhz'})
results=[]
for size, g in agg.groupby('size'):
    g=g.sort_values('frequency_mhz').copy()
    t80=float(g.loc[g.frequency_mhz==80,'time_ms'].iloc[0])
    e80=float(g.loc[g.frequency_mhz==80,'energy_mj'].iloc[0])
    for _,row in g.iterrows():
        f=row.frequency_mhz
        ideal=t80*80/f
        results.append(dict(size=int(size), frequency_mhz=int(f), trials=5,
           measured_time_ms=row.time_ms, time_sd_ms=row.time_sd_ms,
           ideal_time_ms=ideal, ideal_speedup=f/80,
           measured_speedup=t80/row.time_ms,
           timing_deviation_pct=100*(row.time_ms/ideal-1),
           active_energy_mj=row.energy_mj, active_energy_sd_mj=row.energy_sd_mj,
           energy_reduction_vs_80_pct=100*(1-row.energy_mj/e80),
           edp_mj_ms=row.edp_mj_ms, edp_sd_mj_ms=row.edp_sd_mj_ms))
scale=pd.DataFrame(results)
scale.to_csv(a.output_dir/'part_a_scaling_and_rankings.csv',index=False,float_format='%.9f')

pb=pd.read_csv(a.part_b)
required_b=['policy','frequency_mhz','trials','mean_window_energy_j','sd_window_energy_j','mean_energy_per_period_mj','sd_energy_per_period_mj','mean_power_mw']
if set(required_b)-set(pb.columns): raise ValueError(f'Part B missing columns: {sorted(set(required_b)-set(pb.columns))}')
if len(pb)!=6 or set(pb.policy)!={'AWAKE','LIGHT_SLEEP'} or set(pb.frequency_mhz)!={80,160,240} or not (pb.trials==3).all():
    raise ValueError('Expected 6 Part B rows with 3 trials each')
pb=pb.copy()
pb['periodic_energy_rank']=pb['mean_energy_per_period_mj'].rank(method='min').astype(int)
pb=pb.sort_values('mean_energy_per_period_mj')
pb.to_csv(a.output_dir/'part_b_periodic_rankings.csv',index=False,float_format='%.9f')

# One figure per matrix size: true plotted provisional mean alongside 80MHz-inverse ideal model.
for size,g in scale.groupby('size'):
    g=g.sort_values('frequency_mhz')
    fig,ax=plt.subplots(figsize=(6.6,4.2))
    ax.errorbar(g.frequency_mhz,g.measured_time_ms,yerr=g.time_sd_ms,marker='o',capsize=4,label='Estimated from power traces (mean ± SD)')
    ax.plot(g.frequency_mhz,g.ideal_time_ms,'--s',label='Ideal inverse-frequency scaling (80 MHz baseline)')
    ax.set(xlabel='CPU frequency (MHz)',ylabel='Time per kernel (ms)',title=f'Part A — {size}×{size} matrix multiplication')
    ax.set_xticks([80,160,240]);ax.grid(alpha=.25);ax.legend(fontsize=8)
    fig.tight_layout()
    fig.savefig(a.output_dir/f'part_a_ideal_vs_observed_{size}x{size}.png',dpi=180)
    plt.close(fig)

with open(a.output_dir/'day13_rankings_notes.txt','w',encoding='utf-8') as out:
    out.write('DAY 13 RANKINGS — reproducible analysis\n\n')
    out.write('PART A: provisional power-trace-based timing, energy and EDP estimates.\n')
    out.write('Ideal time at f = mean estimated time at 80MHz × (80/f).\n')
    out.write('EDP values are means of per-trial energy × time, not products of means.\n')
    out.write('Timing deviation = 100 × (observed / ideal - 1); positive means slower than ideal.\n\n')
    for size,g in scale.groupby('size'):
        out.write(f'Matrix {size}×{size}:\n')
        for _,r in g.iterrows():
            out.write(f'  {int(r.frequency_mhz)} MHz: time {r.measured_time_ms:.5f}ms, ideal {r.ideal_time_ms:.5f}ms, observed speedup {r.measured_speedup:.4f}x, deviation {r.timing_deviation_pct:+.3f}%, energy {r.active_energy_mj:.5f}mJ, EDP {r.edp_mj_ms:.5f}mJ·ms\n')
        out.write(f'  Lowest estimated active energy: {int(g.loc[g.active_energy_mj.idxmin(),"frequency_mhz"])} MHz; lowest estimated EDP: {int(g.loc[g.edp_mj_ms.idxmin(),"frequency_mhz"])} MHz.\n\n')
    out.write('PART B: mean energy per 3-second period, 20 periods per ~60-second observation; electrical system energy not core-only energy.\n')
    for _,r in pb.iterrows(): out.write(f'  Rank {int(r.periodic_energy_rank)}: {r.policy} at {int(r.frequency_mhz)} MHz: {r.mean_energy_per_period_mj:.4f}±{r.sd_energy_per_period_mj:.4f} mJ per period (SD, n=3)\n')
    out.write('\nLIMITATIONS: A status PROVISIONAL; 80/160/240 MHz Part A assigned by experiment manifest rather than CPU readback; Part B Seeeduino clock uncalibrated; INA219 calibration uncertainty unquantified.\n')

print('Part A — ideal timing vs estimated observed timing:')
print(scale[['size','frequency_mhz','measured_time_ms','ideal_time_ms','measured_speedup','timing_deviation_pct','active_energy_mj','edp_mj_ms']].to_string(index=False,float_format=lambda v:f'{v:.4f}'))
print('\nPart B — periodic-energy ranking:')
print(pb[['periodic_energy_rank','policy','frequency_mhz','mean_energy_per_period_mj','sd_energy_per_period_mj']].to_string(index=False,float_format=lambda v:f'{v:.4f}'))
print(f'\nSaved 2 CSVs, 3 comparison PNGs, and notes to: {a.output_dir}')
