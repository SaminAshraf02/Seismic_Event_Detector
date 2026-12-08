@ Milestone 5: STA/LTA event detector (filter and trigger math)
@ Functions: calc_magnitude, ema_update, stalta_step
@ Struct stalta_t offsets: 0 sta_q16, 4 lta_q16, 8 sta_shift, 12 lta_shift,
@                          16 on_x10, 20 off_x10, 24 lta_floor_q8,
@                          28 triggered, 32 peak, 36 warmup,
@                          40 win_max, 44 prev_max, 48 win_cnt
@ Register addresses from the K64 reference manual [4]

.syntax unified             @ unified syntax used
.cpu cortex-m4              @ cpu is cortex-m4
.thumb                      @ use thumb encoding

.text                       @ put code in the code section

.global calc_magnitude          @ declare as a global variable
.type calc_magnitude, %function @ set to function type

@ calc_magnitude(dx, dy, dz): R0 = |dx| + |dy| + |dz|
calc_magnitude:
    cmp     r0, #0              @ is dx negative?
    bge     x_done              @ no, keep it
    mov     r3, #0              @ r3 = 0
    sub     r0, r3, r0          @ dx = 0 - dx
x_done:
    cmp     r1, #0              @ is dy negative?
    bge     y_done              @ no, keep it
    mov     r3, #0              @ r3 = 0
    sub     r1, r3, r1          @ dy = 0 - dy
y_done:
    cmp     r2, #0              @ is dz negative?
    bge     z_done              @ no, keep it
    mov     r3, #0              @ r3 = 0
    sub     r2, r3, r2          @ dz = 0 - dz
z_done:
    add     r0, r0, r1          @ r0 = |dx| + |dy|
    add     r0, r0, r2          @ r0 = |dx| + |dy| + |dz|
    bx      lr                  @ return, result in R0

.global ema_update              @ declare as a global variable
.type ema_update, %function     @ set to function type

@ ema_update(avg_ptr, x, shift): avg = avg + ((x << 16) - avg) >> shift
@ R0 = pointer to average (Q16), R1 = new sample, R2 = shift
@ returns the updated average in R0
ema_update:
    push    {r4, lr}            @ Save values in the stack
    ldr     r3, [r0]            @ r3 = current average (Q16)
    lsl     r4, r1, #16         @ r4 = sample in Q16
    sub     r4, r4, r3          @ r4 = sample - average
    asr     r4, r4, r2          @ r4 = (sample - average) >> shift
    add     r3, r3, r4          @ r3 = new average
    str     r3, [r0]            @ store the new average
    mov     r0, r3              @ return the new average
    pop     {r4, pc}            @ pop out the saved value and return

.global stalta_step             @ declare as a global variable
.type stalta_step, %function    @ set to function type

@ stalta_step(state_ptr, mag): update STA/LTA and the trigger state
@ R0 = pointer to stalta_t, R1 = magnitude of this sample
@ returns 1 in R0 while an event is active, otherwise 0
stalta_step:
    push    {r4, r5, lr}        @ Save values in the stack
    mov     r4, r0              @ r4 = pointer to the state
    mov     r5, r1              @ r5 = magnitude of this sample

    mov     r0, r4              @ r0 = address of sta_q16 (offset 0)
    mov     r1, r5              @ r1 = sample
    ldr     r2, [r4, #8]        @ r2 = sta_shift
    bl      ema_update          @ update the short-term average

    ldr     r3, [r4, #28]       @ r3 = triggered flag
    cmp     r3, #0              @ is an event active?
    bne     skip_lta            @ yes, freeze the long-term average
    add     r0, r4, #4          @ r0 = address of lta_q16 (offset 4)
    mov     r1, r5              @ r1 = sample
    ldr     r2, [r4, #12]       @ r2 = lta_shift
    bl      ema_update          @ update the long-term average
skip_lta:
    ldr     r2, [r4, #40]       @ r2 = largest magnitude in this window
    cmp     r5, r2              @ is this sample larger?
    ble     win_keep            @ no, keep the old window maximum
    str     r5, [r4, #40]       @ yes, store the new window maximum
win_keep:
    ldr     r3, [r4, #48]       @ r3 = samples counted in this window
    add     r3, r3, #1          @ count this sample
    cmp     r3, #32             @ is the window full?
    blt     win_store           @ no, just store the count
    ldr     r2, [r4, #40]       @ r2 = window maximum
    str     r2, [r4, #44]       @ previous window maximum = this one
    mov     r2, #0              @ r2 = 0
    str     r2, [r4, #40]       @ start a new window maximum
    mov     r3, #0              @ restart the sample count
win_store:
    str     r3, [r4, #48]       @ store the sample count

    ldr     r3, [r4, #36]       @ r3 = warm-up counter
    cmp     r3, #0              @ still warming up?
    beq     warm_done           @ no, continue
    sub     r3, r3, #1          @ count one more sample
    str     r3, [r4, #36]       @ store the counter
    mov     r0, #0              @ not armed yet, report no event
    b       step_exit
warm_done:
    ldr     r0, [r4]            @ r0 = sta (Q16)
    asr     r0, r0, #8          @ r0 = sta (Q8)
    ldr     r1, [r4, #4]        @ r1 = lta (Q16)
    asr     r1, r1, #8          @ r1 = lta (Q8)
    ldr     r2, [r4, #24]       @ r2 = lta floor (Q8)
    cmp     r1, r2              @ is lta below the floor?
    bge     lta_ok              @ no, use it as is
    mov     r1, r2              @ yes, use the floor instead
lta_ok:
    mov     r2, #10             @ r2 = 10
    mul     r0, r0, r2          @ r0 = sta * 10

    ldr     r3, [r4, #28]       @ r3 = triggered flag
    cmp     r3, #0              @ is an event active?
    bne     check_off           @ yes, look for the end of the event
    ldr     r2, [r4, #16]       @ r2 = on ratio x10
    mul     r2, r1, r2          @ r2 = lta * on ratio x10
    cmp     r0, r2              @ is sta*10 above lta*on?
    ble     step_done           @ no, stay idle
    mov     r3, #1              @ yes, start of an event
    str     r3, [r4, #28]       @ triggered = 1
    ldr     r2, [r4, #40]       @ r2 = window maximum
    ldr     r3, [r4, #44]       @ r3 = previous window maximum
    cmp     r2, r3              @ which one is larger?
    bge     peak_ready          @ window maximum is larger
    mov     r2, r3              @ previous window maximum is larger
peak_ready:
    str     r2, [r4, #32]       @ peak = largest magnitude just before the trigger
    b       step_done
check_off:
    ldr     r2, [r4, #20]       @ r2 = off ratio x10
    mul     r2, r1, r2          @ r2 = lta * off ratio x10
    cmp     r0, r2              @ is sta*10 still above lta*off?
    bge     update_peak         @ yes, the event continues
    mov     r3, #0              @ no, the event is over
    str     r3, [r4, #28]       @ triggered = 0
    b       step_done
update_peak:
    ldr     r2, [r4, #32]       @ r2 = peak so far
    cmp     r5, r2              @ is this sample larger?
    ble     step_done           @ no, keep the old peak
    str     r5, [r4, #32]       @ yes, store the new peak
step_done:
    ldr     r0, [r4, #28]       @ return the triggered flag
step_exit:
    pop     {r4, r5, pc}        @ pop out the saved values and return
