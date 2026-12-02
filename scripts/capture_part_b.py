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

if not 1 <= args.windows <= 18:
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

# Must match the execution order in ESP32 app_main().
trial_plan = [
    (policy, freq, trial)
    for policy in ("AWAKE", "LIGHT_SLEEP")
    for freq in (80, 160, 240)
    for trial in (1, 2, 3)
]

output_dir = Path(args.output)
output_dir.mkdir(parents=True, exist_ok=True)

def parse_sample(line):
    parts = line.split(",")

    if len(parts) != len(columns):
        return None

    try:
        int(parts[0])
        int(parts[1])

        for value in parts[2:5]:
            float(value)

        markers = [int(v) for v in parts[5:]]

        if any(v not in (0, 1) for v in markers):
            return None

    except ValueError:
        return None

    return parts


def capture_window(ser, writer):
    capturing = False
    completed = False
    pre_window_row = None
    previous_job_marker = 0
    saw_low = False

    count = 0
    rejected = 0
    job_starts = 0
    nonzero_power_samples = 0

    first_timestamp = None
    last_timestamp = None

    # Timeout applies independently to each window.
    deadline = time.monotonic() + args.timeout

    while time.monotonic() < deadline:

        line = ser.readline().decode(
            "ascii", errors="replace"
        ).strip()

        if not line or line.startswith("#"):
            continue

        parts = parse_sample(line)

        if parts is None:
            rejected += 1
            continue

        timestamp = int(parts[0])

        job_after = int(parts[6])
        window_before = int(parts[8])
        window_after = int(parts[9])

        if not capturing:

            if window_before == 0 and window_after == 0:
                pre_window_row = parts
                saw_low = True
                continue

            # Require an observed LOW state first.
            # This prevents attaching to a window
            # that was already running.
            if saw_low and window_after == 1:

                capturing = True
                first_timestamp = timestamp
                previous_job_marker = 0

                if pre_window_row is not None:
                    writer.writerow(pre_window_row)

                print("Window detected. Recording...")

            else:
                continue

        # Preserve the falling-edge sample.
        if window_after == 0:

            writer.writerow(parts)
            last_timestamp = timestamp
            completed = True

            print("Window end detected.")
            break

        # Record a sample inside the window.
        writer.writerow(parts)
        count += 1
        last_timestamp = timestamp

        if float(parts[4]) > 1.0:
            nonzero_power_samples += 1

        # Count GPIO25 LOW-to-HIGH transitions.
        if job_after == 1 and previous_job_marker == 0:
            job_starts += 1

        previous_job_marker = job_after

    if first_timestamp is not None and last_timestamp is not None:
        elapsed_us = (
            last_timestamp - first_timestamp
        ) & 0xFFFFFFFF

        elapsed_s = elapsed_us / 1_000_000
    else:
        elapsed_s = 0.0

    # Preliminary electrical and timing checks.
    power_fraction = (
        nonzero_power_samples / count if count else 0
    )

    valid = (
        completed
        and rejected == 0
        and job_starts == 20
        and 59.7 <= elapsed_s <= 60.3
        and power_fraction >= 0.95
    )

    return {
        "completed": completed,
        "samples": count,
        "rejected": rejected,
        "jobs": job_starts,
        "duration_s": elapsed_s,
        "nonzero_power": nonzero_power_samples,
        "valid": valid,
    }


with serial.Serial(
    args.port, 230400, timeout=0.2
) as ser:

    # Opening serial may reset the Seeeduino.
    time.sleep(2)
    ser.reset_input_buffer()

    print(f"Configured to capture {args.windows} windows.")
    print("Waiting for GPIO26 LOW...")
    print("Start the ESP32 after this message.")

    results = []

    for index in range(args.windows):

        policy, freq, trial = trial_plan[index]

        filename = (
            f"partB_{policy.lower()}_"
            f"{freq}MHz_trial{trial}.csv"
        )

        path = output_dir / filename

        # Avoid silently overwriting previous measurements.
        if path.exists():
            raise FileExistsError(
                f"Output already exists: {path}"
            )

        print()
        print(
            f"CAPTURE {index + 1}/{args.windows}: "
            f"{policy}, {freq} MHz, trial {trial}"
        )

        with path.open("w", newline="") as file:

            writer = csv.writer(file)
            writer.writerow(columns)

            result = capture_window(ser, writer)

        result["filename"] = str(path)
        result["policy"] = policy
        result["frequency"] = freq
        result["trial"] = trial

        results.append(result)

        print(f"Saved: {path}")
        print(f"Samples: {result['samples']}")
        print(f"Job starts: {result['jobs']}")
        print(f"Duration: {result['duration_s']:.3f} s")
        print(
            "Nonzero power samples: "
            f"{result['nonzero_power']}"
        )
        print(f"Rejected rows: {result['rejected']}")
        print(f"Complete: {result['completed']}")
        print(
            "Preliminary result: "
            f"{'PASS' if result['valid'] else 'CHECK'}"
        )

        if not result["valid"]:
            print(
                "Stopping: trial did not pass "
                "preliminary validation."
            )
            break


print()
print("PART B MULTI-WINDOW CAPTURE SUMMARY")

passed = sum(result["valid"] for result in results)

print(f"Windows requested: {args.windows}")
print(f"Windows captured: {len(results)}")
print(f"Preliminary passes: {passed}")

if passed == args.windows:
    print("All requested windows passed preliminary checks.")
else:
    print("Some windows require investigation.")