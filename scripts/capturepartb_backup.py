import argparse
import csv
import time
from pathlib import Path
import serial

parser = argparse.ArgumentParser()
parser.add_argument("--port", required=True)
parser.add_argument("--output", required=True)
parser.add_argument("--timeout", type=float, default=180)
parser.add_argument("--windows", type=int, default=1)
args = parser.parse_args()

if args.windows < 1 or args.windows > 18:
    parser.error("--windows must be between 1 and 18")

columns = [
    "timestamp_us",
    "dt_us",
    "voltage_V",
    "current_mA",
    "power_mW",
    "marker_before",
    "marker_after",
    "boundary_overlap",
    "window_before",
    "window_after",
    "window_overlap",
]

path = Path(args.output)
path.parent.mkdir(parents=True, exist_ok=True)

capturing = False
completed = False

count = 0
rejected = 0
job_starts = 0
nonzero_power_samples = 0

first_timestamp = None
last_timestamp = None
previous_job_marker = 0
pre_window_row = None

with serial.Serial(
    args.port, 230400, timeout=0.2
) as ser:

    # Opening the port may reset the Seeeduino.
    time.sleep(2)
    ser.reset_input_buffer()

    print("Waiting for GPIO26 HIGH...")
    print("Start the ESP32 trial after this message.")

    with path.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(columns)

        deadline = time.monotonic() + args.timeout

        while time.monotonic() < deadline:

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
                timestamp = int(parts[0])
                int(parts[1])

                for value in parts[2:5]:
                    float(value)

                markers = [int(v) for v in parts[5:]]

                if any(v not in (0, 1) for v in markers):
                    raise ValueError

            except ValueError:
                rejected += 1
                continue

            job_before = int(parts[5])
            job_after = int(parts[6])
            window_before = int(parts[8])
            window_after = int(parts[9])

            # Wait for the observation window to begin.
            if not capturing:

                # Preserve the last fully LOW sample.
                if window_before == 0 and window_after == 0:
                    pre_window_row = parts
                    continue

                # Detect an active window, including a rising edge.
                if window_after == 1:

                    capturing = True
                    first_timestamp = timestamp
                    previous_job_marker = 0

                    # Write the preceding LOW sample as a
                    # boundary reference, if available.
                    if pre_window_row is not None:
                        writer.writerow(pre_window_row)

                    print("Window detected. Recording...")

                else:
                    continue

            # Stop when the observation window ends.
            if window_after == 0:

                # Preserve the falling-edge or first LOW sample.
                writer.writerow(parts)

                completed = True
                last_timestamp = timestamp

                print("Window end detected.")
                break

            # Save the validated sample.
            writer.writerow(parts)
            count += 1
            last_timestamp = timestamp

            # Check for meaningful positive power.
            if float(parts[4]) > 1.0:
                nonzero_power_samples += 1

            # Count rising edges using consecutive after-read states.
            if job_after == 1 and previous_job_marker == 0:
                job_starts += 1

            previous_job_marker = job_after

# Calculate the observed window duration.
if first_timestamp is not None and last_timestamp is not None:
    elapsed_us = (
        last_timestamp - first_timestamp
    ) & 0xFFFFFFFF

    elapsed_s = elapsed_us / 1_000_000
else:
    elapsed_s = 0.0


# Print capture summary.
print()
print("PART B CAPTURE SUMMARY")
print(f"Output: {path}")
print(f"Samples: {count}")
print(f"Rejected malformed rows: {rejected}")
print(f"Observed job starts: {job_starts}")
print(f"Observed boundary span: {elapsed_s:.3f} s")
print(f"Window completed: {completed}")
print(f"Nonzero power samples: {nonzero_power_samples}")

# Preliminary validity checks.
if nonzero_power_samples == 0:
    print("INVALID: No meaningful power measurements.")
elif not completed:
    print("INVALID: Complete window not observed.")
elif not (59.7 <= elapsed_s <= 60.3):
    print("CHECK: Window duration outside expected tolerance.")
elif job_starts != 20:
    print("CHECK: Expected 20 job starts.")
else:
    print("PASS: Preliminary window and job-count checks.")