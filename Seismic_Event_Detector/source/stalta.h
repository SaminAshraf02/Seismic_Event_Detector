#ifndef STALTA_H
#define STALTA_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    int32_t  sta_q16;       /* offset 0  : short-term average, Q16        */
    int32_t  lta_q16;       /* offset 4  : long-term average, Q16         */
    uint32_t sta_shift;     /* offset 8  : STA window = 2^shift samples   */
    uint32_t lta_shift;     /* offset 12 : LTA window = 2^shift samples   */
    uint32_t on_x10;        /* offset 16 : trigger-on ratio x10 (30 = 3.0)*/
    uint32_t off_x10;       /* offset 20 : trigger-off ratio x10          */
    int32_t  lta_floor_q8;  /* offset 24 : minimum LTA, Q8 (512 = 2.0)    */
    uint32_t triggered;     /* offset 28 : 1 while an event is active     */
    uint32_t peak;          /* offset 32 : peak magnitude of this event   */
    uint32_t warmup;        /* offset 36 : samples left before arming     */
    uint32_t win_max;       /* offset 40 : largest magnitude, current 32-sample window  */
    uint32_t prev_max;      /* offset 44 : largest magnitude, previous 32-sample window */
    uint32_t win_cnt;       /* offset 48 : samples counted in the current window        */
} stalta_t;

_Static_assert(offsetof(stalta_t, warmup)  == 36, "stalta_t layout changed");
_Static_assert(offsetof(stalta_t, win_cnt) == 48, "stalta_t layout changed");

/* assembly functions (stalta_asm.s) */
extern uint32_t calc_magnitude(int32_t dx, int32_t dy, int32_t dz);
extern int32_t  ema_update(int32_t *avg, int32_t x, uint32_t shift);
extern uint32_t stalta_step(stalta_t *s, uint32_t mag);

/* C reference versions (stalta.c) */
uint32_t calc_magnitude_c(int32_t dx, int32_t dy, int32_t dz);
int32_t  ema_update_c(int32_t *avg, int32_t x, uint32_t shift);
uint32_t stalta_step_c(stalta_t *s, uint32_t mag);
void     stalta_init(stalta_t *s, uint32_t first_mag);

#endif
