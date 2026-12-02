# Evaluating CPU Frequency Scaling for Energy-Efficient Embedded Computing on ESP32

**Course:** ENPM818L — Low Power Design for Embedded Systems

**Author:** [Your Name]

**Date:** [Submission Date]

## Abstract

[Approximately 150–200 words]

Briefly summarize:
- The problem being investigated.
- The ESP32 hardware and measurement approach.
- The three tested CPU frequencies and matrix-multiplication workloads.
- The comparison between awake waiting and Light-sleep.
- The most important experimental findings.
- The overall conclusion about CPU frequency and energy efficiency.

*Write this section after completing your experiments.*

---

## 1. Introduction

### 1.1 Background and Motivation

Explain why energy efficiency matters in embedded systems and why reducing CPU frequency does not necessarily reduce total energy consumption.

### 1.2 Problem Statement

Introduce the relationship between CPU frequency, execution time, active power consumption, and total energy.

### 1.3 Project Objectives

State the objectives:

1. Evaluate execution time, active power, energy consumption, and energy-delay product at different CPU frequencies.
2. Investigate whether the optimal frequency changes with computational workload size.
3. Compare awake waiting against Light-sleep under identical periodic workload requirements.
4. Determine the most energy-efficient configurations under different performance objectives.

## 2. Background and Related Work

### 2.1 CPU Frequency Scaling and Energy Consumption

Briefly explain CPU frequency scaling and the relationship between power, execution time, and energy.

Include the fundamental equations:

\[
P=VI
\]

\[
E=\int P(t)\,dt
\]

\[
EDP=E\times t
\]

### 2.2 Race-to-Sleep and Low-Power Modes

Explain the race-to-sleep concept and how Light-sleep can reduce energy consumed between periodic computational jobs.

### 2.3 Related Research

Summarize 2–3 relevant academic or technical sources concerning CPU frequency scaling, energy efficiency, and low-power embedded operation.

## 3. Experimental Methodology

### 3.1 Hardware and Software Configuration

Identify the hardware and software used.

**Table 1. Experimental hardware and software configuration**

| Component | Specification |
|---|---|
| Microcontroller | [Exact ESP32 model] |
| Development board | [Board model/revision] |
| Wattmeter | Gravity I²C Digital Wattmeter SEN0291 |
| Measurement controller | Seeeduino V4.3 (ATmega328P) |
| Power supply | [Voltage and supply] |
| Programming framework | [ESP-IDF version] |
| Compiler and flags | [Compiler version, optimization settings] |

Document the selected CPU core, relevant clocks, power-management configuration, and disabled wireless functions.

### 3.2 Power Measurement Setup

Explain how the wattmeter measures ESP32 board consumption.

Include:

- **Figure 1. Experimental hardware wiring and power measurement boundary.**
- Wattmeter sampling interval, resolution, and accuracy.
- Supply voltage and measurement location.
- Data logging and timestamp synchronization.
- Calibration, boundary alignment, and measurement uncertainty.

### 3.3 Computational Workload and Correctness Verification

Describe the matrix-multiplication algorithm and input generation.

Specify:

- Matrix dimensions: 32×32, 64×64, and 96×96.
- Signed 16-bit inputs and signed 32-bit output/accumulation.
- Deterministic pseudo-random input values between −7 and +7.
- Matrix allocation in internal RAM.
- Loop order, repetition count, and compiler optimization.
- Host-reference verification, identity-matrix tests, and checksums.

Explain how computation was verified to execute correctly and consistently across frequencies.

### 3.4 Part A: CPU Frequency and Active Job Energy

Describe the experiment at 80, 160, and 240 MHz, or the supported alternatives.

Explain:

- Frequency configuration and readback verification.
- Warm-up and setup exclusions.
- Timing measurement using `esp_timer_get_time()`.
- Selection of batch repetition counts.
- At least five valid trials per matrix-frequency combination.
- Power integration and calculation of execution time, mean active power, energy per kernel, throughput, and EDP.
- Trial order, invalid-trial criteria, and statistical treatment.

### 3.5 Part B: Periodic Execution and Light-Sleep

Describe the periodic workload using dimension 64.

Define:

- Fixed repetition count, R.
- Common job release period, T.
- Completion deadline of 0.8T.
- AWAKE waiting policy.
- LIGHT SLEEP waiting policy.
- Absolute release scheduling and wake-up verification.
- Complete-window power measurement.
- Three valid trials for every frequency-policy combination.

Explain how equivalent work, periods, deadlines, and correctness were maintained across both policies.

## 4. Experimental Results

*Present measurements and statistical summaries here. Reserve broader interpretation for Section 5.*

### 4.1 Part A: Execution Time

**Figure 2. Execution time versus CPU frequency for all three matrix dimensions.**

Present mean execution times and trial variation.

### 4.2 Part A: Active Power Consumption

**Figure 3. Mean active power versus CPU frequency for all three matrix dimensions.**

Present measured mean active power and trial variation.

### 4.3 Part A: Active Energy Consumption

**Figure 4. Active job energy versus CPU frequency for all three matrix dimensions.**

Present measured energy and trial variation.

### 4.4 Part A: Energy-Delay Product

**Figure 5. Energy-delay product versus CPU frequency for all three matrix dimensions.**

Present EDP values and trial variation.

**Table 2. Part A experimental results**

Summarize the 9 matrix-frequency combinations, including repetition count, accepted trials, correctness, mean time, mean power, mean energy, energy per kernel, EDP, and statistical variation. Include throughput if space permits.

### 4.5 Part B: Periodic Execution and Waiting Policies

**Figure 6. Energy per period for AWAKE and LIGHT SLEEP at each frequency.**

**Figure 7. Example periodic execution timeline showing job execution, waiting/sleep, and release boundaries.**

**Table 3. Part B experimental results**

Summarize the 6 frequency-policy combinations, including accepted trials, jobs completed, energy per period, average window power, maximum completion time, actual achieved period, deadline misses, and correctness.

## 5. Analysis and Discussion

### 5.1 Effect of CPU Frequency on Execution Time

Compare measured execution-time ratios with ideal inverse-frequency scaling.

Discuss possible deviations using your recorded clock configuration, software overhead, memory behavior, and scheduling conditions.

### 5.2 Active Power Versus Total Energy

Discuss whether lower CPU frequencies reduce instantaneous power and whether they reduce total energy per completed workload.

Explain the trade-off between power consumption and execution duration.

### 5.3 Energy-Delay Product and Workload Dependence

Identify the frequency that minimizes EDP for each matrix dimension.

Discuss whether the preferred frequency changes with matrix size.

### 5.4 Effectiveness of Light-Sleep

Compare AWAKE and LIGHT SLEEP energy consumption under the common release period.

Discuss how available slack, wake-up overhead, and board standby consumption affect the results.

Compare a simple active-plus-waiting energy model with measured whole-window energy.

### 5.5 Measurement Uncertainty and Experimental Limitations

Discuss:

- Wattmeter accuracy, resolution, and independent sampling interval.
- Trial-to-trial variation and boundary-alignment uncertainty.
- Whole-board power overhead.
- Background processor activity and possible clock limitations.
- Whether measured differences are large enough to support a definite ranking.
- Limitations of generalizing from the tested ESP32 board and matrix kernel.

### 5.6 Recommended Operating Configurations

Provide separate recommendations for:

1. **Minimum active job energy:** [Frequency and supporting result]
2. **Minimum energy-delay product:** [Frequency and supporting result]
3. **Minimum periodic energy subject to the deadline:** [Frequency, waiting policy, and supporting result]

Explain when the recommended settings agree or differ.

## 6. Conclusion

Summarize the experimental findings and answer the primary research question: **Does lowering ESP32 CPU frequency always reduce the energy required to complete a fixed computational workload?**

Briefly state the active-energy, EDP, and periodic-energy findings, including any unresolved rankings due to measurement uncertainty.

Mention one potential future extension, such as additional workload types, different release periods, or a higher-resolution current-measurement instrument.

---

## References

[Include the ESP32 technical documentation, wattmeter documentation, and relevant academic references. Use the citation style required by the course, or IEEE if no style is specified.]

## Appendices

### Appendix A. Experimental Wiring and Configuration Details

[Detailed wiring diagram, pin assignments, software settings, build flags, and memory configuration.]

### Appendix B. Trial Manifest and Additional Measurements

[Trial identifiers, repetition counts, raw-data locations, excluded trial reasons, and supplementary statistical tables.]

### Appendix C. Supplementary Figures and Verification Results

[Host-reference output comparisons, additional plots, measured timing checks, and other reproducibility evidence.]
