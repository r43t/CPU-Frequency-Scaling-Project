
import pandas as pd
import matplotlib.pyplot as plt

df = pd.read_csv("../data/day6_job_corrected.csv")

t = (df["timestamp_us"] -
     df["timestamp_us"].iloc[0]) / 1e6

active = (
    (df["marker_before"] == 1) &
    (df["marker_after"] == 1)
)

plt.figure(figsize=(10, 4))
plt.plot(t, df["power_mW"],
         label="Measured power", linewidth=1)
plt.scatter(t[active], df.loc[active, "power_mW"],
            s=8, label="Marker active")

plt.xlabel("Time (s)")
plt.ylabel("Power (mW)")
plt.title("ESP32 Power vs Time - Day 6")
plt.legend()
plt.grid(alpha=0.3)
plt.tight_layout()
plt.show()
