@ buzzer.s - buzzer pin driver for FRDM-K64F (Milestone 7)
@ Buzzer on PTD0 (Arduino D10), the tone is made by toggling the pin from the PIT1 interrupt
@ Functions: buzzer_setup, buzzer_off, buzzer_toggle
@ Register addresses from the K64 reference manual [4]

.syntax unified             @ unified syntax used
.cpu cortex-m4              @ cpu is cortex-m4
.thumb                      @ use thumb encoding

.text                       @ put code in the code section

.global buzzer_setup            @ declare as a global variable
.type buzzer_setup, %function   @ set to function type

buzzer_setup:
    push    {lr}            @ save the link register, we call buzzer_off below

    ldr r1, =0x40048038     @ System Clock Gate Control Register 5 (SIM_SCGC5)
    ldr r0, [r1]            @ read current register value
    orr r0, r0, #(1<<12)    @ enable clock for port D (bit 12)
    str r0, [r1]            @ apply the new settings

    ldr r1, =0x4004C000     @ PTD0 Pin Control Register (PORTD_PCR0)
    mov r0, #0x00000140     @ GPIO mode (mux 1) + high drive strength (bit 6)
    str r0, [r1]            @ apply the new settings

    ldr r1, =0x400FF0D4     @ GPIOD Port Data Direction Register (GPIOD_PDDR)
    ldr r0, [r1]            @ read current direction bits
    orr r0, r0, #(1<<0)     @ set pin 0 to output mode
    str r0, [r1]            @ apply the new settings

    bl      buzzer_off      @ start silent
    pop     {pc}            @ restore and return from subroutine

.global buzzer_off              @ declare as a global variable
.type buzzer_off, %function     @ set to function type

buzzer_off:
    ldr r1, =0x400FF0C8     @ GPIOD Port Clear Output Register (GPIOD_PCOR)
    mov r0, #(1<<0)         @ pin 0
    str r0, [r1]            @ set output to LOW, buzzer silent
    bx  lr                  @ return from subroutine

.global buzzer_toggle           @ declare as a global variable
.type buzzer_toggle, %function  @ set to function type

buzzer_toggle:
    ldr r1, =0x400FF0CC     @ GPIOD Port Toggle Output Register (GPIOD_PTOR)
    mov r0, #(1<<0)         @ pin 0
    str r0, [r1]            @ flip the output, one half-cycle of the tone
    bx  lr                  @ return from subroutine
