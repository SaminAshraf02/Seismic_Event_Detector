# Low-Cost Seismic Event Detector (FRDM-K64F)

SEH500 course project, Group 6, Seneca Polytechnic. A vibration event detector on the NXP FRDM-K64F that detects sudden ground motion with an ADXL345 accelerometer, shows a 5-level severity on a 10-LED bar graph, sounds an escalating buzzer alarm, and is controlled over UART. Supports UN SDG 11 (Sustainable Cities and Communities) and SDG 13 (Climate Action) [6].

## How it works

1. PIT0 interrupt fires at 100 Hz and flags the main loop to read one ADXL345 sample over I2C.
2. The resting offset (measured at startup) is removed and the motion magnitude |x|+|y|+|z| is computed in assembly.
3. An STA/LTA detector [3] (assembly) compares a short-term average to a long-term average. A ratio above the on-threshold starts an event; below the off-threshold ends it.
4. The peak magnitude of the event is mapped to severity level 1 to 5 (assembly).
5. The meter shows 2 LEDs per level, the RGB LED shows status, and the buzzer pattern escalates with level (PIT1 interrupt at 4 kHz).
6. A UART command parser changes detector settings and prints event reports.

## Hardware

| Part | Connection |
| --- | --- |
| ADXL345 (I2C, address 0x53, SDO to GND) | SCL = PTE24, SDA = PTE25, 3.3 V |
| Onboard RGB LED | Red PTB22, Green PTE26, Blue PTB21 (active low) |
| Severity LEDs 1 to 10 | PTC16, PTC17, PTB9, PTB23, PTC2, PTC3, PTC4, PTB2, PTB3, PTB10 |
| Buzzer | PTD0 (D10) through a 220 ohm resistor |
| UART0 | Debug console over the OpenSDA USB port |

RGB status colors: green = idle, blue = calibrating, red = event, magenta = error.

## Software layout

| File | Language | Purpose |
| --- | --- | --- |
| main.c | C | Setup, 100 Hz loop, event handling, UART command parser, startup tests |
| adxl345.c / .h | C | ADXL345 I2C driver, startup calibration |
| stalta.c / .h | C | STA/LTA C reference version (used to verify the assembly) |
| stalta_asm.s | GNU assembly | Magnitude, moving averages, trigger logic |
| meter.s | GNU assembly | LED bar graph driver and severity level lookup |
| leds.s | GNU assembly | Onboard RGB LED status driver |
| buzzer.s | GNU assembly | Buzzer pin driver |
| semihost_hardfault.c | C | NXP SDK file, unmodified |

Interrupts: PIT0 (100 Hz sampling) and PIT1 (4 kHz buzzer tone).
Peripherals: external I2C accelerometer, external LEDs, onboard RGB LED, buzzer (audio), UART transmit and receive.

## Build and run

1. Install MCUXpresso IDE and the FRDM-K64F SDK.
2. Clone this repository and import it with File > Import > Existing Projects into Workspace.
3. Build, then debug/flash to the board.
4. Open a serial terminal on the board's debug port (115200 baud, 8N1).
5. Keep the board still while it calibrates (blue LED). It then goes green and starts detecting.

At startup the program plays an LED test, a buzzer test and an assembly-vs-C self-test. Each can be turned off with `RUN_BUZZER_TEST` and `RUN_SELFTEST` at the top of main.c.

## UART commands

| Command | Effect |
| --- | --- |
| `help` | List commands |
| `get` | Show current settings |
| `report` | Summary of the last event |
| `defaults` | Restore default settings |
| `set sta <1-8>` | STA window = 2^n samples |
| `set lta <4-12>` | LTA window = 2^n samples (above sta) |
| `set on <11-100>` | Trigger-on ratio x10 (30 = 3.0) |
| `set off <10-99>` | Trigger-off ratio x10 |
| `set floor <1-100>` | Minimum LTA in counts |
| `set level <1-5> <counts>` | Severity threshold |
| `test <1-5>` | Simulated event at that level |
| `csv on` / `csv off` | Per-sample values for tuning |

## Milestones

- [x] 1. Project creation and onboard RGB LED
- [x] 2. UART transmit
- [x] 3. Accelerometer (ADXL345 over I2C)
- [x] 4. Timer interrupt for fixed-rate sampling
- [x] 5. Event detection (STA/LTA) with the assembly block
- [x] 6. External LEDs (severity meter)
- [x] 7. Buzzer (audio alarm)
- [x] 8. UART receive (commands)
- [ ] 9. Integration and measurement (not completed, thresholds not calibrated with trial data)
- [ ] 10. SD card logging (cut, out of time)
- [x] 11. Code cleanup and GitHub
- [x] 12. Report
- [x] 13. Slides and demo rehearsal

## Known limitations

- Severity thresholds (20, 60, 150, 300, 600 counts; 3.9 mg per count) are starting values and have not been calibrated against shake trials.
- No event logging to SD card.

## References

[1] Analog Devices, *ADXL345 Digital Accelerometer Data Sheet*.
[2] NXP Semiconductors, *MCUXpresso SDK*.
[3] R. V. Allen, "Automatic earthquake recognition and timing from single traces," *Bull. Seismol. Soc. Am.*, vol. 68, no. 5, pp. 1521-1532, 1978.
[4] NXP Semiconductors, *K64 Sub-Family Reference Manual* and *FRDM-K64F User's Guide*.
[5] "Linear-feedback shift register," Wikipedia.
[6] United Nations, *The 17 Sustainable Development Goals*, https://sdgs.un.org/goals

Assembly structure follows the SEH500 lab examples (Seneca Polytechnic).