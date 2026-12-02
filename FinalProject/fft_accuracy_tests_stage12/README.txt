Stage 12 — 500 kHz spectrum accuracy and LPF validation
======================================================
Use the current Stage 12 main.c already running on the PSoC. No firmware or
TopDesign changes are needed. The included main.py is an unchanged copy of
the Stage 12 dashboard; validate.py imports its packet parser and command
encoder (248-byte packets, magic A5 5A F1 12, CRC-16). The old Stage 10 parser
is no longer required. Do not mix this suite with Stage 10 firmware.

Install: py -m pip install pyserial numpy matplotlib
(validate.py itself only requires pyserial; dashboard requires the others.)

PSoC setup: ADC actual 500 kSPS, 12-bit 0..2.048 V; WaveDAC8 voltage mode
0..1.020 V, high speed, actual sample rate 125 kSPS. UART full duplex, baud
matching Python (115200 known working), RX buffered as in Stage 12. Load the
selected S1..O1.csv in Waveform 1 (Arbitrary / From File); verify its sample
count in cases.json, waveform selection and analog connection to ADC. Build
and program for each waveform. Do not use the 4.080 V DAC range with these
waveforms and ADC range. Waveform files, cases.json and generate.py are
unchanged from the supplied suite.

Close the dashboard and any serial terminal before running validate.py.
Replace COM3 with your board port. Examples:
  py validate.py --port COM3 --case S1 --seconds 10
  py validate.py --port COM3 --case M2 --cutoff 8000 --seconds 10
  py validate.py --port COM3 --case M1 --mode decimate --stride 100
  py validate.py --port COM3 --case S1 --mode all --seconds 20
  py validate.py --port COM3 --case S2 --vpp-mv 800

Default: automatically command preview mode and LPF OFF. Wait for the
matching configuration acknowledgment before measuring. --cutoff positive
runs TWO captures, each --seconds long, first OFF then ON, allowing filter
settling. Both nominal amplitude accuracy and observed attenuation versus
unfiltered amplitude are checked. LPF theoretical gain uses the quantized
Q15 coefficient echoed by the PSoC and exact digital one-pole response.
--mode preview/decimate/all selects acquisition/transmission scheduling for
both phases. --stride is used only with decimate (2..10000). For very large N
increase --seconds so that multiple packets arrive. All mode intentionally
skips raw blocks but should transmit every computed FFT; decimate mode should
send precisely every Nth generated FFT after the first acknowledgement.
Configuration stays at the last requested setting after the test: reset the
board or use main.py to return to your normal operating mode.

Reference: nominal DAC 4 mV/code and ADC 0.5 mV/count. Optional --vpp-mv
accepts one independently measured positive Vpp per tone, in cases.json
order (not composite Vpp). Nominal counts are peak amplitude, not peak-to-peak
counts. DAC staircase, settling, analog gain and quantization affect results.
Frequency check is +/-1 FFT bin; amplitude check is +/-10% for each expected
tone and checks that it is a local peak. O1 is off-bin leakage diagnostic,
not an amplitude acceptance test. Expected amplitudes below 10 counts are
reported as diagnostic only (chosen threshold for quantization, not an
assignment requirement). LPF relative-gain +/-10% is an additional test
criterion, not claimed as an assignment requirement. Filtered amplitude is
compared to attenuated reference, not the original amplitude. This does not
check all spurious tones or independently calibrate analog voltages.

Each capture writes a new CSV with timestamp, all 28 Stage 12 metadata fields
and all 65 FFT bins. Stream checks include sequence continuity, CRC/format
errors, resets, reported overruns and mode counters. A fault or configuration
change aborts the capture. Overall exit code 1 on failed eligible checks;
O1 checks stream integrity only. A clean capture is not proof of indefinite
lossless operation. For very low FFT generation rates, the firmware may not
yet have completed its performance batch; capture longer to measure score.

Run the normal dashboard separately: py main.py --port COM3 --baud 115200
