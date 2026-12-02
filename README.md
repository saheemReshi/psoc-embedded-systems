# Embedded Systems with PSoC

Embedded Systems course exercises from IIIT Bangalore, built with **PSoC Creator** for the **PSoC 5LP / ARM Cortex-M3** platform. The collection progresses from GPIO and serial communication to interrupts, mixed-signal peripherals, task scheduling, and a real-time spectrum analyzer.

Original workspace names and project layouts are preserved so that each exercise can be opened in Creator. Summaries below describe the checked-in code; these are learning exercises, with experimental code and comments retained.

## Exercise guide

| Workspace / exercise | Summary |
| --- | --- |
| [Workspace01](Workspace01) | **GPIO fundamentals.** Design01 blinks P2.1 through memory-mapped port registers; Design02 uses the generated pin API; Design03 contains a schematic project with template firmware; Design04 polls an active-low switch to control an LED. |
| [Workspace02](Workspace02) | **UART communication.** Design01 periodically transmits “Hello World”; Design02 receives `LED ON` / `LED OFF` commands; Design03 formats a 3 × 5 integer array as comma-separated rows. The command exercise currently expects a NUL terminator and retains its original fixed-size buffer handling. |
| [Workspace03](Workspace03) | **Interrupts and counters.** Switch-triggered LED toggling, persistent state in an ISR that lights the LED on every third event, UART interrupt commands (`1` / `0`), and counter terminal-count interrupts. |
| [Workspace04](Workspace04) | **PWM and switch conditioning.** A hardware-PWM brightness ramp plus a debounced switch/edge-detector/counter design for counting button presses and toggling an LED at terminal count. |
| [assignment1](assignment1) | **Software PWM brightness control.** A switch ISR changes brightness in 10% steps, reversing direction at 0% and 100%. The foreground loop produces PWM using 100 slots with 100 µs delays (nominally 100 Hz, excluding execution overhead). |
| [Assignment02](Assignment02) | **Frequency generation and measurement.** UART accepts 100 kHz–1 MHz requests. Firmware adjusts a 24 MHz-clocked PWM for approximately 50% duty cycle and measures edges using a counter over a one-second software gate. Integer clock division limits frequency resolution. |
| [Workspace05_first_hides_22sep](Workspace05_first_hides_22sep) | **ADC and DAC.** Design01 sends 16-bit ADC results over UART; Design02 reads a delta-sigma ADC with a 32-bit result API; Design03 holds sine/square lookup tables and currently outputs the square table through an 8-bit voltage DAC. |
| [Workspace05_12_nov_kurian_sir](Workspace05_12_nov_kurian_sir) | **Hardware abstraction layer.** Initializes the board and UART through `hal.h`, then sends a greeting using a HAL wrapper. |
| [mini-rtos.c](mini-rtos.c) | **Cooperative scheduling sketch.** A 10 ms timer ISR advances an 8-bit tick; a foreground scheduler toggles two LEDs at 500 ms and 200 ms intervals using unsigned elapsed-time arithmetic. Requires matching timer, ISR, and pin components in a Creator project. |
| [FreeRTOS Q1](free_rtos_submission/q1/q1) | **Periodic tasks.** Separate tasks update sine and square DAC lookup tables every 10 ms and toggle an LED every 500 ms, using `vTaskDelayUntil` to schedule periodic work. |
| [FreeRTOS Q2](free_rtos_submission/q2/q2) | **ISR-to-task synchronization.** Extends Q1 with a UART counter task. A button ISR gives a binary semaphore; a higher-priority control task resumes or suspends the counter. |
| [Workspace05_exam](Workspace05_exam) | **Dual waveform generation.** Starts two WaveDAC components and their message/carrier clocks; a debounced falling switch edge pauses or resumes both clocks. |
| [FinalProject](FinalProject) | **Spectrum analyzer.** ADC acquisition with circular DMA buffers, a fixed-point FFT, configurable software low-pass filtering, and a Python serial dashboard. See below. |

The FreeRTOS square table uses codes 0 and 250: its actual voltage depends on the configured DAC range; some original comments describe a different amplitude.

## Final project: spectrum analyzer

The primary firmware is [Design01/main.c](FinalProject/FinalProject/Design01.cydsn/main.c). It implements 128-sample acquisition blocks with a configured sampling rate of 500 kSPS, a fixed-point real FFT with 65 amplitude bins, cycle-counter profiling, and acquisition fault checks. The nominal FFT bin spacing is **3,906.25 Hz**.

DMA transfers ADC results into alternating buffers, allowing acquisition to continue while the CPU processes a completed block. A configurable first-order IIR low-pass filter maintains state across chronologically ordered sample blocks. The dashboard controls filtering and transmission over UART.

The [Python dashboard](FinalProject/main.py) plots spectra, records CSV data, and supports preview, every-Nth-FFT, and all-generated-FFT transmission modes. Frames carry configuration acknowledgements, sequence/counter metadata, and a CRC. At 115200 baud, UART bandwidth is much lower than the acquisition block rate: **all-generated mode can deliberately skip raw acquisition blocks while transmitting each FFT it computes**.

- [Setup, protocol, and implementation notes](FinalProject/README.txt)
- [Accuracy and filter validation guide](FinalProject/fft_accuracy_tests_stage12/README.txt)
- [Validation tool](FinalProject/fft_accuracy_tests_stage12/validate.py), waveform CSVs, and case definitions

The existing project notes describe prior host/simulation checks and identify Creator compilation and on-board timing checks that still need verification. This repository preparation does not establish hardware performance.

## Opening and running the exercises

1. Use PSoC Creator with PSoC 5LP device/component support. A local `4.4` directory was present in the course folder; check project compatibility with your installed Creator version.
2. Open the relevant `.cywrk` workspace, then select the desired `.cyprj` project as active.
3. Inspect `TopDesign/TopDesign.cysch` and the `.cydwr` design-wide resources. These define hardware connections, pin assignments, and clocks; `main.c` alone is insufficient to reproduce a design.
4. Generate application code, build, and program a compatible board using its programmer/debugger. Regenerate the excluded `Generated_Source` files in Creator.
5. For UART exercises, match the terminal baud rate and framing to that project's UART component. Verify board pins and voltage ranges before connecting external signals.

PSoC Creator firmware builds require the Creator toolchain; a generic Linux C compiler cannot replace its device configuration and code generation steps. The Python tools can run separately on Linux or Windows with the required serial and GUI dependencies.

For the final-project dashboard, create a Python environment and install its imported packages:

```bash
python -m venv .venv
source .venv/bin/activate
python -m pip install pyserial numpy matplotlib
python FinalProject/main.py --port /dev/ttyACM0 --baud 115200
```

Use the actual serial device (or `COM5` on Windows). Python needs Tk support for the GUI. Close other serial clients before opening the dashboard or validator. Follow the final-project guides for ADC/DAC ranges, waveform configuration, interrupt priorities, and validation commands.

## Repository contents

Firmware, Creator workspace/project files, schematics, design-wide resources, custom components, host scripts, and validation waveforms are retained. Generated device APIs, build products, IDE user settings, captured test runs, ZIP archives, bundled tool installation files, and duplicate USB submission copies are excluded. Those files remain in the original course folder.

## Credits

Course work by **Saheem Showkat Reshi**. Assignment source headers also credit **Mohammed Ibrahim** as a collaborator. Existing third-party code and component notices are retained; no new blanket license is applied to this collection.
