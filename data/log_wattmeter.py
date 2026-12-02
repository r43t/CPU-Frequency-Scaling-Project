
import argparse
import csv
import time
from datetime import datetime
from pathlib import Path

import serial

parser = argparse.ArgumentParser()
parser.add_argument("--port", required=True)
parser.add_argument("--duration", type=float, default=60)
parser.add_argument("--output", default="ina219_data.csv")
args = parser.parse_args()

output = Path(args.output)
output.parent.mkdir(parents=True, exist_ok=True)

print(f"Connecting to Seeeduino on {args.port}...")

with serial.Serial(
    port=args.port,
    baudrate=115200,
    timeout=0.2
) as ser:

    # Opening the port may reset the Seeeduino.
    # Allow it to boot before recording.
    time.sleep(3)
    ser.reset_input_buffer()

    samples = 0
    currents = []
    powers = []
    voltages = []

    print(f"Recording {args.duration} seconds...")
    print(f"Output: {output}")

    start = time.monotonic()

    with output.open("w", newline="") as file:
        writer = csv.writer(file)

        writer.writerow([
            "host_timestamp",
            "time_ms",
            "bus_voltage_V",
            "shunt_voltage_mV",
            "current_mA",
            "power_mW"
        ])

        while time.monotonic() - start < args.duration:
            raw = ser.readline().decode(
                "utf-8", errors="replace"
            ).strip()

            if not raw:
                continue

            parts = raw.split(",")

            # Accept only the five numeric CSV fields.
            if len(parts) != 5:
                continue

            try:
                t = int(parts[0])
                voltage = float(parts[1])
                shunt = float(parts[2])
                current = float(parts[3])
                power = float(parts[4])
            except ValueError:
                continue

            timestamp = datetime.now().astimezone().isoformat(
                timespec="milliseconds"
            )

            writer.writerow([
                timestamp, t, voltage,
                shunt, current, power
            ])

            samples += 1
            voltages.append(voltage)
            currents.append(current)
            powers.append(power)

            if samples % 25 == 0:
                print(f"{samples} samples captured")

print("\nRecording finished.")
print(f"Samples: {samples}")
print(f"Saved to: {output.resolve()}")

if samples:
    print(f"Mean voltage: {sum(voltages)/samples:.4f} V")
    print(f"Mean current: {sum(currents)/samples:.3f} mA")
    print(f"Mean power: {sum(powers)/samples:.3f} mW")
    print(f"Minimum voltage: {min(voltages):.4f} V")
    print(f"Maximum voltage: {max(voltages):.4f} V")
else:
    print("WARNING: No valid samples received.")