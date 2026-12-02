Day 6 — Measurement Logger: Results and Findings
1. Objective and implementation
Developed a Seeeduino-based data logger to record timestamped voltage, current, and power measurements from the INA219 wattmeter. Added an ESP32 GPIO25 job-boundary signal to identify individual matrix multiplication executions within the power trace.

Measurements were captured in CSV format using Python over USB serial communication.
2. Logger performance
The following results were obtained from the corrected day6_job_corrected.csv recording.
Parameter	Measured result
Recording duration	30.005 s
Total recorded samples	6,001
Target sampling interval	5 ms
Mean sampling interval	5.0008 ms
Maximum sampling interval	5.008 ms
Missing values	0
Detected matrix multiplication jobs	20

Finding: The logger maintained a stable 5 ms recording interval with no missing values or timestamp discontinuities. All 20 matrix multiplication jobs were individually identifiable using GPIO markers.
3. Power measurements
Test configuration: 160 MHz CPU frequency, 96 × 96 matrix multiplication, five trials per batch.
Measurement	Marker LOW	Marker HIGH
Mean voltage	4.996 V	4.962 V
Mean current	38.44 mA	53.31 mA
Mean power	192.03 mW	264.49 mW

Findings:
- Mean power increased by 72.46 mW (37.7%) during marked matrix multiplication.
- The corrected idle power (~192 mW) was consistent with Day 5 measurements.
- An initial approximately 10× power discrepancy was traced to incompatible shunt-resistor assumptions in the Adafruit INA219 calibration. Restoring the DFRobot library resolved the discrepancy.
- Approximately 35–36 logger samples were recorded per marked job. GPIO-based job durations were approximately 175–180 ms, with resolution limited by the 5 ms polling interval.
4. INA219 conversion timing validation
The INA219 configuration and conversion-ready behavior were investigated separately from the software logging interval.
Parameter	Result
Configuration register	0x3DDF
ADC configuration	12-bit, 8-sample averaging
Measurement mode	Continuous bus + shunt
Nominal complete conversion cycle	8.52 ms
Observed continuous-mode interval	8.1275 ms
Observed triggered-mode wait	8.7781 ms
Mean I²C register-read duration	~0.545 ms

Finding: Conversion-ready diagnostics were broadly consistent with the nominal 8.52 ms ADC cycle. The INA219 therefore provides independently updated, averaged measurements less frequently than the 5 ms software logging interval. Consecutive CSV records may contain repeated conversion results.
5. Measurement limitations and conclusions
- Boundary uncertainty: GPIO transitions were detected through polling rather than hardware-timestamped interrupts. Eleven records were explicitly flagged as overlapping marker transitions, while additional transitions occurred between records.
- Temporal resolution: The INA219's averaging and conversion period limit its ability to resolve short power transients. This is particularly relevant to smaller matrix dimensions.
- Calibration: The corrected measurements are internally consistent and comparable with Day 5, but absolute current accuracy was not independently verified using an external reference meter.
- Energy analysis: The recorded power traces can support subsequent job-energy estimation, provided ADC averaging, sample independence, and boundary timing uncertainty are considered.
Day 6 outcome: Successfully implemented and validated a synchronized power measurement logger capable of capturing timestamped power data for identified ESP32 computation jobs. The corrected dataset establishes the measurement baseline and timing limitations for subsequent active-energy and energy-delay-product analysis.