# Evaluating CPU Frequency Scaling for Energy-Efficient Embedded Computing on ESP32

An experimental study of the relationship between **CPU frequency, execution time, and energy consumption** on an ESP32 development board. The project also evaluates **race-to-sleep** for periodic workloads by comparing awake waiting with timer-controlled Light-sleep.

Developed for **ENPM818L — Low Power Design for Embedded Systems**.

## Overview

Lower CPU frequencies often reduce instantaneous power, but longer execution times can increase total energy. This project explores two related questions:

1. Does reducing ESP32 CPU frequency minimize **active computation energy**?
2. For periodic workloads, how much energy can be saved by entering **Light-sleep** between jobs while still meeting deadlines?

Two sets of experiments evaluate these questions at **80, 160, and 240 MHz**. Wi-Fi, Bluetooth, and dynamic frequency scaling were disabled for controlled comparisons.

## Key findings

- **Part A — CPU frequency scaling:** For the tested matrix-multiplication kernels, 240 MHz produced the lowest *estimated* active energy and energy-delay product (EDP). Execution time scaled approximately inversely with frequency. **Part A timing and energy estimates are provisional**; the corresponding firmware timing/readback/checksum logs were not retained with the electrical traces.
- **Part B — Periodic execution:** Light-sleep reduced measured energy per three-second period at all three CPU frequencies. At **160 MHz**, energy fell from **621.832 mJ (AWAKE)** to **255.263 mJ (LIGHT_SLEEP)**, a reduction of approximately **59%**.
- All **360 scheduled Part B jobs** completed correctly across **18 accepted measurement windows**, with **zero deadline misses and zero checksum failures**.
- **160 MHz + LIGHT_SLEEP** had the lowest *measured* periodic energy, though its approximately **0.42%** advantage over **240 MHz + LIGHT_SLEEP** is too small to establish conclusively given uncalibrated measurement uncertainty.

## Hardware and tools

| Component | Role |
| --- | --- |
| NodeMCU-32S V1.1 (ESP32-D0WD-V3, rev. 3.1) | Target microcontroller |
| DFRobot Gravity I²C Digital Wattmeter, SEN0291 (INA219) | Development-board input-voltage/current measurements |
| Seeeduino V4.3 (ATmega328P) | Timestamped measurement logger and GPIO marker capture |
| External nominal 5 V power supply | Powers the ESP32 through the measurement path |
| Computer with USB serial connection | Receives Seeeduino measurement CSVs |
| PlatformIO + ESP-IDF | ESP32 firmware development |
| Arduino IDE / compatible toolchain | Seeeduino logger firmware |
| Python | Trial capture, data processing, and plotting |

### Measurement architecture

```text
External 5 V supply ──► INA219 monitored power path ──► ESP32 board
                            │                             │
                            │ I²C                         ├── GPIO25: active-computation marker
                            ▼                             └── GPIO26: observation-window marker
                      Seeeduino V4.3 ◄─────────────────────── markers
                            │
                            └── USB serial (230400 baud) ──► Computer / CSV files
```

The INA219 measures **board-level input power**, not isolated CPU-core power; readings include voltage-regulator and supporting-circuit consumption. The INA219 I²C address in this setup is **`0x45`**. The Seeeduino sampled approximately every **5 ms**. Grounds must be common between the ESP32 and logger.

> **Power-capture caution:** During external-power experiments, the ESP32's USB power connection was disconnected to avoid an unintended parallel power path. Follow the actual wiring and power-supply ratings before reproducing this setup. The classroom demonstration runs over USB but does **not** provide live external power measurements.

## Experiments

### Part A — Active computation

- Workload: deterministic square-matrix multiplication with dimensions **32×32**, **64×64**, and **96×96**.
- Implementation: signed 16-bit inputs and signed 32-bit outputs; fixed random seed **12345**; host-reference and checksum checks.
- Configuration: three frequencies × three matrix sizes × five repetitions per configuration = **45 trials**.
- Measurement batches: **2,467** kernels (32×32), **313** (64×64), and **94** (96×96) per trial.
- Metrics: estimated execution time, mean active power, active energy per kernel, and EDP.

**Part A summary — 64×64 matrix (provisional estimates)**

| CPU frequency | Estimated time / kernel | Active power | Active energy / kernel | EDP |
| ---: | ---: | ---: | ---: | ---: |
| 80 MHz | 106.116 ms | 199.73 mW | 21.194 mJ | 2249.05 mJ·ms |
| 160 MHz | 53.011 ms | 264.94 mW | 14.045 mJ | 744.52 mJ·ms |
| 240 MHz | 35.334 ms | 376.39 mW | 13.300 mJ | 469.94 mJ·ms |

**Important:** The Part A dataset contains electrical traces, but contemporaneous firmware logs verifying frequencies, timing, and checksums were not retained with those captures. Treat derived Part A timing/energy/EDP figures as **provisional**, not independently corroborated measurements.

### Part B — Periodic execution and Light-sleep

- Workload: **10 consecutive 64×64 matrix multiplications per job**.
- Release period: **3.0 s**; relative deadline: **2.4 s**.
- Policies:
  - **AWAKE:** FreeRTOS delays plus a short final busy-wait between releases.
  - **LIGHT_SLEEP:** Timer-controlled Light-sleep, waking about **20 ms before** the next release.
- Design: three frequencies × two policies × three trials = **18 trials**, each with **20 jobs** over a nominal **60-second window**.
- Validation: marker/window completeness, electrical sample checks, job checksums, deadline monitoring, sleep/wake-up diagnostics, and nonvolatile (NVS) trial records.

**Part B energy results (mean ± sample SD, n = 3 trials/configuration)**

| Policy | CPU frequency | Energy / 3-second period |
| --- | ---: | ---: |
| AWAKE | 80 MHz | 531.709 ± 1.074 mJ |
| AWAKE | 160 MHz | 621.832 ± 0.442 mJ |
| AWAKE | 240 MHz | 821.828 ± 2.324 mJ |
| LIGHT_SLEEP | 80 MHz | 303.846 ± 1.126 mJ |
| LIGHT_SLEEP | 160 MHz | **255.263 ± 0.270 mJ** |
| LIGHT_SLEEP | 240 MHz | 256.338 ± 0.198 mJ |

All 18 accepted trials completed with no deadline or checksum failures. The nine Light-sleep trials reported **189 successful timer wake-ups** in total and no sleep errors.

## Repository layout

The following are the principal project files and data locations used during the experiments; the exact set of supplementary files may vary in the published repository.

```text
.
├── src/
│   └── main.c                         # Full ESP32 experiment firmware
├── firmware/
│   └── seeduino/
│       └── day8_ina219_config_test.ino # INA219 logger sketch used for capture
├── test/
│   └── host_reference.c               # Host-side correctness reference
├── scripts/
│   ├── capture_part_b.py
│   ├── analyze_part_b.py
│   ├── plot_part_a.py
│   ├── plot_part_b.py
│   └── analyze_day13_rankings.py
├── data/
│   ├── part_a_corrected_analysis/
│   │   └── part_a_trials_provisional.csv
│   ├── day12_official_run1/          # Part B raw trial CSV captures
│   ├── day12_analysis/               # Computed Part B summaries
│   ├── day13_part_a_figures/          # Part A plots
│   ├── day13_part_b_figures/          # Part B plots
│   └── day13_rankings/                # Ranking summaries / comparisons
└── platformio.ini                     # PlatformIO environment configuration
```

A separate classroom demonstration firmware file (`main_classroom_demo.c`) was also used to show frequency scaling, AWAKE jobs, and LIGHT_SLEEP wake-ups via the serial monitor. It is not the same as the full 18-trial acquisition firmware; include it in the repository if you intend to share the demo.

## Build and analysis

### ESP32 firmware

1. Install [Visual Studio Code](https://code.visualstudio.com/) and [PlatformIO](https://platformio.org/), with the ESP-IDF framework supported by your project environment.
2. Open the repository root (the folder containing `platformio.ini`).
3. Build and upload with PlatformIO, using the serial port and ESP32 environment appropriate to your hardware:

```bash
pio run
pio run --target upload
pio device monitor
```

The full experiment firmware uses the ESP32 **BOOT** button for run arming and stores Part B run status/diagnostics in NVS. **A normal firmware upload does not clear NVS**; review the firmware's run-state logic before trying to repeat a completed acquisition. Do not erase NVS casually if preserving existing trial records matters.

### Python analysis

Run the analysis scripts from the `scripts/` directory (or adjust the relative paths to match your working directory). Install the relevant Python dependencies in a virtual environment if needed; the plotting scripts use common scientific Python packages such as NumPy, pandas, and Matplotlib.

```bash
# From scripts/
python analyze_part_b.py --input-dir ../data/day12_official_run1 --output-dir ../data/day12_analysis

python plot_part_a.py --input ../data/part_a_corrected_analysis/part_a_trials_provisional.csv --output-dir ../data/day13_part_a_figures

python plot_part_b.py --analysis-dir ../data/day12_analysis --raw-dir ../data/day12_official_run1 --output-dir ../data/day13_part_b_figures

python analyze_day13_rankings.py --part-a ../data/part_a_corrected_analysis/part_a_trials_provisional.csv --part-b ../data/day12_analysis/part_b_energy_summary.csv --output-dir ../data/day13_rankings
```

To capture a **new** full Part B dataset on a correctly wired test setup, the original acquisition workflow used:

```bash
python capture_part_b.py --port COM12 --output ../data/day12_official_run1 --windows 18
```

**Do not overwrite the published original measurements.** Change the output directory and serial port for new runs. Repeating the full experiment requires a fresh, correctly initialized run state in NVS and the external-power/marker wiring described above.

## Measurement limitations

- **Board input vs. processor core:** The reported power includes voltage-regulator losses and other development-board loads.
- **Instrument accuracy:** The INA219 module and the Seeeduino timebase were not independently calibrated against reference instruments. Small between-configuration differences should not be overinterpreted.
- **Sampling:** Approximately 5 ms acquisition intervals introduce uncertainty at computation and measurement boundaries.
- **Clock discrepancy:** Some Light-sleep captures had slightly shorter durations on the Seeeduino timestamp scale than the ESP32's nominal 60-second schedule; no unverified clock correction was applied.
- **Part A provenance:** Part A results are provisional for the verification reason described above.
- **Scope:** Results apply to this specific board, firmware, matrix kernel, and set of frequencies; they should not be generalized to every ESP32 workload.

## Takeaway

**Lowest instantaneous power does not always mean lowest total energy.** Higher CPU frequencies completed the active workload faster, while Light-sleep delivered the largest savings when jobs had substantial waiting time. The best setting depends on whether the objective is active-job efficiency, energy-delay product, or energy over a periodic schedule.

## References

- [Espressif Systems — ESP-IDF Power Management](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/power_management.html)
- [Espressif Systems — Sleep Modes](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/sleep_modes.html)
- [Espressif Systems — ESP32 documentation](https://www.espressif.com/en/products/socs/esp32)
- [Texas Instruments — INA219](https://www.ti.com/product/INA219)
- [DFRobot — Gravity I2C Digital Wattmeter (SEN0291)](https://wiki.dfrobot.com/Gravity_I2C_Digital_Wattmeter_SKU_SEN0291)

## License

No license is specified here. Add a `LICENSE` file if you intend to grant others permission to reuse, modify, or redistribute the code.
