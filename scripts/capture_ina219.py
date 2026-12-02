
import argparse
import csv
import time
from pathlib import Path
import serial

parser = argparse.ArgumentParser()
parser.add_argument("--port", required=True)
parser.add_argument("--output", required=True)
parser.add_argument("--seconds", type=float, default=30)
args = parser.parse_args()

columns = [
    "timestamp_us", "dt_us", "voltage_V",
    "current_mA", "power_mW", "marker_before",
    "marker_after", "boundary_overlap"
]

path = Path(args.output)
path.parent.mkdir(parents=True, exist_ok=True)

with serial.Serial(
    args.port, 230400, timeout=0.2
) as ser, path.open("w", newline="") as file:

    # Opening serial can reset the Seeeduino.
    time.sleep(2)
    ser.reset_input_buffer()

    writer = csv.writer(file)
    writer.writerow(columns)

    end_time = time.monotonic() + args.seconds
    count = 0
    rejected = 0

    while time.monotonic() < end_time:
        line = ser.readline().decode(
            "ascii", errors="replace"
        ).strip()

        if not line or line.startswith("#"):
            continue

        parts = line.split(",")

        if len(parts) != len(columns):
            rejected += 1
            continue

        try:
            int(parts[0])
            int(parts[1])
            float(parts[2])
            float(parts[3])
            float(parts[4])
            for part in parts[5:]:
                value = int(part)
                if value not in (0, 1):
                    raise ValueError()
        except ValueError:
            rejected += 1
            continue

        writer.writerow(parts)
        count += 1

print(f"Saved {count} rows to {path}")
print(f"Rejected malformed rows: {rejected}")