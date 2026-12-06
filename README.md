# Seismic_Event_Detector
Repository for SEH500 Project

## Project Milestones

### Milestone 1: Project creation and onboard RGB LED ✅ Completed
Create the MCUXpresso project for the FRDM-K64F, set up the three RGB LED pins, and write a small driver for the status colors (idle, calibrating, event, error). Done when all status colors show correctly in sequence.

### Milestone 2: UART, transmit side ✅ Completed
Print formatted debug text to a serial terminal. Done when numbers print reliably. Everything after this uses it for debugging.

### Milestone 3: Accelerometer (ADXL345 over I2C) ✅ Completed
Wire the sensor, set up I2C, confirm the device ID, configure data rate and range, read raw X/Y/Z, and add a startup calibration for the resting offset. Done when stable readings print over UART and a tap clearly shows up.

### Milestone 4: Timer interrupt for fixed-rate sampling ✅ Completed
Use a periodic timer interrupt (PIT) to trigger sampling. Done when you have measured the real sample interval and it stays consistent.

### Milestone 5: Event detection (STA/LTA) with the assembly block ✅ Completed
Compute the motion magnitude, the short-term and long-term averages, and the trigger ratio, with the filter and trigger math written in GNU assembly as one functional block (comfortably over 100 lines). Keep a plain C version to compare against. Done when the detector fires on taps, stays quiet on a still table, and the assembly output matches the C version.

### Milestone 6: External LEDs (severity meter) ✅ Completed
Wire all 10 LEDs on the breadboard, but map the peak amplitude to 5 integer levels first (2 LEDs per level). Done when the five levels light correctly and you have a threshold table you can justify with test data.

Optional upgrade, only if time allows: half levels (1.5, 2.5, etc.), where a half level lights one LED of the pair.

### Milestone 7: Buzzer (audio alarm) ✅ Completed
Generate the tone with a timer interrupt and make the pattern escalate with severity. Done when each of the five levels sounds distinct and the alarm does not disturb the sampling timing.

### Milestone 8: UART, receive side (commands) ✅ Completed
Add a command parser to set thresholds and window lengths and to send event reports. Done when you can change a threshold from the terminal and see the detector's behavior change.

### Milestone 9: Integration and measurement (table shaking)
Test by shaking the table, with each shake level defined by a fixed procedure (set number of shakes, marked table-edge distance, set time) and repeated several times. Log raw sensor values over UART during every trial as ground truth. Measure detection latency with a sharp knock or tap, since a shake has no clear start. Record false triggers during quiet periods. Done when you have a results table plus photos or screenshots. Note the change from the drop-weight method in the proposal in the report and slides.

### Milestone 10: SD card logging (stretch, cut first if time is short)
Mount the card, write event logs (time, peak, severity), and add a command to retrieve them. Done when events survive a power cycle.

### Milestone 11: Code cleanup and GitHub
Comment the code properly, write a README, check that anything taken from examples or online is cited, and make sure the repo link works.

### Milestone 12: Report (1500 words max)
Write it section by section following the assignment checklist, with a block diagram of the code modules and IEEE citations. Start drafting sections while Milestones 6 to 9 are still in progress.

### Milestone 13: Slides and demo rehearsal
Build the 5-minute presentation, including the proposal-review feedback you planned to add, rehearse with a timer, and prepare a backup recording of the demo.