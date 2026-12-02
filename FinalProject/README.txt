STAGE 12 - Configurable LPF and transmission dashboard
=====================================================
Based on the uploaded Stage 10B main.c (FS=500000, BLOCK_SCHEDULE=1,
REFERENCE_KERNEL=1, SPECIAL_ROTATIONS=1, SRAM DSP enabled) and main.py.
No ADC, FFT butterfly, twiddle table, magnitude or DMA descriptor changes.

PSoC Creator
------------
1. Back up the existing working project. Use the existing TopDesign with
   ADC_SAR_1, DMA_ADC, isr_DMA, UART_1 and WaveDAC8_1. Do not add a Filter,
   UART DMA, new ADC DMA, or a separate RX interrupt component. If you
   experimented with these, revert to your working schematic first.
2. Keep the actual ADC sampling rate at 500 kSPS (must match FS in main.c).
   Preserve existing ADC trigger/free-run, master/bus clock, DMA and IRQ
   settings. Keep the GCC optimization level used for the working build.
3. UART_1: Full Duplex (TX and RX), 115200 baud, 8 data bits, no parity,
   1 stop bit, TX buffer size 4, RX buffer size 64 recommended. For an RX
   buffer >4, allow the UART component's generated internal RX ISR to run;
   do not disable it in Design Wide Resources. Give it lower priority
   than isr_DMA (e.g. RX priority 5, acquisition priority 1). No external
   UART RX interrupt is required. The main loop drains RX in bounded chunks.
   Keep TX interrupt sources/internal TX ISR disabled for the polled TX FIFO.
   Verify TX and RX pin assignments go to the KitProg bridge, not TX-to-TX.
4. Replace main.c with this version. Clean, build and program. The generated
   UART APIs (including UART_1_GetChar) must be available. The CPU's SRAM
   address guard checks the new filter kernel as well as the FFT kernels.
5. Close Tera Term and other programs using the COM port. Install Python
   dependencies (Windows Python normally includes Tk):
       py -m pip install -r requirements.txt
   Run:
       py main.py --port COM5
   Change COM5 to your actual device. --baud defaults to 115200 and must
   match the actual firmware UART baud setting.

Dashboard
---------
Device boots in preview mode with LPF OFF. Wait for the first valid frame.
Select a transmission mode, enable LPF if desired, enter a positive integer
cutoff in Hz below Fs/2, and press Apply to PSoC. The board replies in a
CRC-checked spectrum packet echoing the command ID and active settings.
The GUI shows both the requested and quantized effective cutoff, and a dashed
line at the latter on the plot. Very small cutoffs can quantize to zero and
are rejected; near Nyquist the effective cutoff can round to Nyquist.

Modes (248-byte packets, 115200 baud, 8N1, ~46.45 packets/s wire ceiling):
  Preview: approximately 10 packets/s; compute every acquired block if the
    CPU meets its deadline. Communication does not force regular FFT skips.
  Every Nth FFT: N=2..10000. After the first acknowledgement spectrum,
    publish exactly every Nth computed FFT. E.g. N=100 requests ~39.06/s at
    500 kSPS with full FFT generation. If a due transmission is still busy,
    skip raw acquisition blocks BEFORE computing the next due FFT. This
    guarantees no intentional dropping of due computed spectra on the board.
  All generated FFTs: wait until the previous frame has been handed to the
    UART FIFO before computing the next FFT. ADC continues at 500 kSPS.
    Raw acquisition blocks are intentionally skipped while TX is busy.
    Mode FFTs and Mode TX must be equal in each received all-mode frame.
    This is NOT every ADC block. True end-to-end zero loss must be confirmed
    from the PC sequence numbers and CRC checks, not assumed from firmware.

Mode counters reset when a valid configuration is applied; total counters
continue. A command acknowledgement is sent with the first new spectrum.
There may be a short transition skip while an old packet drains. A rejected
command also forces an acknowledgement spectrum. DSP timing includes the
LPF on computed blocks, not the filter-only time on skipped blocks; the
measured generation rate and score include the entire elapsed cycle time.
Acquisition block period should be ~256 us. All mode does not lower Fs or
change frequency resolution, only FFT generation rate. The theoretical
score in full stream at the UART ceiling is ~23.2 million; actual lower.

Recording every received frame (not just the latest plot):
    py main.py --port COM5 --record spectra.csv
The CSV path must not already exist. Each valid frame contains metadata and
all 65 ADC-count amplitudes. The plot draws the latest frame about 20 times/s;
recording and parsing happen independently in a reader thread. For a strict
full-stream test, record a CSV, enable All, and check same-config mode counters,
consecutive TX sequence numbers, no CRC errors and no reset. Frames from
before the mode switch are also recorded; use the ack/mode columns to select
one stable epoch. The CSV is closed/flushed on normal application exit.

Filter
------
A first-order causal IIR, y[n]=y[n-1]+alpha*(x[n]-y[n-1]). Python calculates
alpha for the digital -3 dB cutoff and quantizes to Q15. PSoC calculates the
filter itself with Q16 state and an int64 intermediate (no floating point).
The filter runs on chronologically ordered samples including acquisition blocks
skipped for bandwidth. The filter state persists across blocks; toggling off
and on reinitializes from the first new input, changing cutoff while enabled
preserves the state. No new filter hardware is required. Filter-off bypasses
its processing. A new output frame immediately after a change can contain a
filter transient; wait for settling when measuring amplitude response.

Protocol (incompatible with old Stage 10 Python parser)
------------------------------------------------------
ASCII command: !CFG,id,mode,stride,cutoff_hz,alpha_q15\n
mode: 0=preview, 1=decimate, 2=all; stride=1 except decimation; cutoff=0 and
alpha=0 disable LPF. ID: nonzero uint32. Commands are bounded and validated;
result=0 accepted, 1 rejected. Coefficient must match requested frequency
as calculated by Python; firmware checks ranges but does not recompute trig.
Binary frame: A5 5A F1 12, 28 little-endian uint32 fields, 65 little-endian
uint16 amplitudes, little-endian CRC16-CCITT-FALSE over preceding 246 bytes.
Field order is FIELD_NAMES in main.py. seq is transmission sequence, gen is
lifetime generated count, pub is lifetime queued count including this frame.
Mode generation/publication counters correspond to current configuration.

Tests performed
---------------
Host GCC build with mocked PSoC APIs: command validation and overflow checks,
strict scheduler under simulated UART latency, fixed-point filter reference
comparison (max tested error ~0.50021 ADC counts), two-tone attenuation,
C packet/CRC generation. Python decoded the actual C-generated frame, tested
CRC rejection, resynchronization, missing-sequence detection over 1000 test
frames and arbitrary cutoff calculations. Tk dashboard launched using fake
serial input; tested LPF/All control, command acknowledgement, plotting and
CSV output. Python syntax check passed. These are host/simulation tests only;
PSoC Creator compilation, actual UART RX interrupt behavior and on-board LPF
CPU timing/ADC overrun performance remain to be verified. Keep the original
working build for fallback. If DMA_FAULT occurs, check actual ADC rate and
clock, and measure LPF cost before changing the sampling schedule.
