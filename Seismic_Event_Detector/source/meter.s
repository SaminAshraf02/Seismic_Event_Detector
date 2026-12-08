@ meter.s - severity meter, 10 external LEDs on the breadboard (Milestone 6)
@ Bar graph, LED1 = lowest, pin HIGH = LED on
@   LED1 PTC16 (D0)   LED2 PTC17 (D1)   LED3 PTB9  (D2)   LED4  PTB23 (D4)
@   LED5 PTC2  (D6)   LED6 PTC3  (D7)   LED7 PTC4  (D9)   LED8  PTB2  (A0)
@   LED9 PTB3  (A1)   LED10 PTB10 (A2)
@ Functions: meter_setup, meter_show, severity_level
@ Data: sev_thresholds (5 words, ascending, peak in counts)
@       meter_table (11 entries, one per LED count: port C mask, port B mask)
@ Register addresses from the K64 reference manual [4]

.syntax unified             @ unified syntax used
.cpu cortex-m4              @ cpu is cortex-m4
.thumb                      @ use thumb encoding

.data                       @ put data in the data section
.global sev_thresholds      @ declare as a global variable so C can change it
sev_thresholds:
    .word   20, 60, 150, 300, 600   @ level 1 to 5 thresholds (placeholders, tune with test data)

meter_table:
    .word   0x00000000, 0x00000000  @ 0 LEDs on
    .word   0x00010000, 0x00000000  @ 1 LED  (LED1 PTC16)
    .word   0x00030000, 0x00000000  @ 2 LEDs (+ LED2 PTC17)
    .word   0x00030000, 0x00000200  @ 3 LEDs (+ LED3 PTB9)
    .word   0x00030000, 0x00800200  @ 4 LEDs (+ LED4 PTB23)
    .word   0x00030004, 0x00800200  @ 5 LEDs (+ LED5 PTC2)
    .word   0x0003000C, 0x00800200  @ 6 LEDs (+ LED6 PTC3)
    .word   0x0003001C, 0x00800200  @ 7 LEDs (+ LED7 PTC4)
    .word   0x0003001C, 0x00800204  @ 8 LEDs (+ LED8 PTB2)
    .word   0x0003001C, 0x0080020C  @ 9 LEDs (+ LED9 PTB3)
    .word   0x0003001C, 0x0080060C  @ 10 LEDs (+ LED10 PTB10)

.text                       @ put code in the code section

.global meter_setup             @ declare as a global variable
.type meter_setup, %function    @ set to function type

@ meter_setup(): clocks, pin mode and direction for the 10 LED pins, all off
meter_setup:
    push    {lr}                @ save the link register, we call meter_show below

    ldr r1, =0x40048038         @ System Clock Gate Control Register 5 (SIM_SCGC5)
    ldr r0, [r1]                @ read current register value
    orr r0, r0, #(1<<10)        @ enable clock for port B (bit 10)
    orr r0, r0, #(1<<11)        @ enable clock for port C (bit 11)
    str r0, [r1]                @ apply the new settings

    mov r0, #0x00000140         @ GPIO mode (mux 1) + high drive strength (bit 6)
    ldr r1, =0x4004B040         @ PTC16 Pin Control Register (PORTC_PCR16)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004B044         @ PTC17 Pin Control Register (PORTC_PCR17)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004B008         @ PTC2 Pin Control Register (PORTC_PCR2)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004B00C         @ PTC3 Pin Control Register (PORTC_PCR3)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004B010         @ PTC4 Pin Control Register (PORTC_PCR4)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004A024         @ PTB9 Pin Control Register (PORTB_PCR9)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004A05C         @ PTB23 Pin Control Register (PORTB_PCR23)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004A008         @ PTB2 Pin Control Register (PORTB_PCR2)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004A00C         @ PTB3 Pin Control Register (PORTB_PCR3)
    str r0, [r1]                @ apply the new settings
    ldr r1, =0x4004A028         @ PTB10 Pin Control Register (PORTB_PCR10)
    str r0, [r1]                @ apply the new settings

    ldr r1, =0x400FF094         @ GPIOC Port Data Direction Register (GPIOC_PDDR)
    ldr r0, [r1]                @ read current direction bits
    ldr r2, =0x0003001C         @ PTC16, PTC17, PTC2, PTC3, PTC4
    orr r0, r0, r2              @ set the LED pins to output mode
    str r0, [r1]                @ apply the new settings

    ldr r1, =0x400FF054         @ GPIOB Port Data Direction Register (GPIOB_PDDR)
    ldr r0, [r1]                @ read current direction bits
    ldr r2, =0x0080060C         @ PTB23, PTB10, PTB9, PTB3, PTB2
    orr r0, r0, r2              @ set the LED pins to output mode
    str r0, [r1]                @ apply the new settings

    mov r0, #0                  @ zero LEDs on
    bl      meter_show          @ start with all LEDs off
    pop     {pc}                @ restore and return from subroutine

.global meter_show              @ declare as a global variable
.type meter_show, %function     @ set to function type

@ meter_show(count): R0 = number of LEDs to light (0 to 10), LED1 first
meter_show:
    push    {r4, lr}            @ r4 is saved because we use it as a temporary
    cmp     r0, #10             @ more than 10 LEDs requested?
    ble     count_ok            @ no, use it as is
    mov     r0, #10             @ yes, limit it to 10
count_ok:
    lsl     r0, r0, #3          @ r0 = count * 8 (two words per table entry)
    ldr     r1, =meter_table    @ r1 = address of the table
    add     r1, r1, r0          @ r1 = address of the entry for this count
    ldr     r2, [r1]            @ r2 = port C LED bits for this count
    ldr     r3, [r1, #4]        @ r3 = port B LED bits for this count

    ldr     r1, =0x400FF080     @ GPIOC Port Data Output Register (GPIOC_PDOR)
    ldr     r0, [r1]            @ read current output bits
    ldr     r4, =0x0003001C     @ all LED pins on port C
    bic     r0, r0, r4          @ turn all port C meter LEDs off
    orr     r0, r0, r2          @ turn on the ones for this count
    str     r0, [r1]            @ apply the new settings

    ldr     r1, =0x400FF040     @ GPIOB Port Data Output Register (GPIOB_PDOR)
    ldr     r0, [r1]            @ read current output bits (keeps the RGB LED bits)
    ldr     r4, =0x0080060C     @ all LED pins on port B
    bic     r0, r0, r4          @ turn all port B meter LEDs off
    orr     r0, r0, r3          @ turn on the ones for this count
    str     r0, [r1]            @ apply the new settings
    pop     {r4, pc}            @ restore and return from subroutine

.global severity_level              @ declare as a global variable
.type severity_level, %function     @ set to function type

@ severity_level(peak): R0 = peak in counts, returns the level 0 to 5
@ (the number of thresholds in sev_thresholds that the peak has reached)
severity_level:
    push    {r4, lr}            @ r4 is saved because we use it as the level
    ldr     r1, =sev_thresholds @ r1 = pointer to the threshold table
    mov     r2, #5              @ r2 = thresholds left to check
    mov     r4, #0              @ r4 = level so far
level_loop:
    ldr     r3, [r1], #4        @ r3 = next threshold, then advance the pointer
    cmp     r0, r3              @ has the peak reached this threshold?
    blt     level_done          @ no, thresholds ascend so we can stop here
    add     r4, r4, #1          @ yes, one more level
    subs    r2, r2, #1          @ one less threshold to check
    bgt     level_loop          @ keep looping until all 5 are checked
level_done:
    mov     r0, r4              @ return the level
    pop     {r4, pc}            @ restore and return from subroutine
