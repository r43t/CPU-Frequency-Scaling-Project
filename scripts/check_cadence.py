
import pandas as pd

df = pd.read_csv("../data/day6_baseline.csv")

dt = df["timestamp_us"].diff().dropna()

print("Samples:", len(df))
print("Mean interval (ms):", dt.mean() / 1000)
print("Median interval (ms):", dt.median() / 1000)
print("Minimum interval (ms):", dt.min() / 1000)
print("Maximum interval (ms):", dt.max() / 1000)
print("95th percentile (ms):",
      dt.quantile(0.95) / 1000)

print("Non-increasing timestamps:",
      (dt <= 0).sum())
