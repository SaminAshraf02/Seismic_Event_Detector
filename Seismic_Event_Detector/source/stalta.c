#include "stalta.h"

#define WIN_LEN  32U            /* look-back window for the peak, in samples */

// STA/LTA trigger after Allen [3]. Averages are exponential (shift-based) instead of boxcar to avoid storing sample history.

void stalta_init(stalta_t *s, uint32_t first_mag)
{
    s->sta_q16 = (int32_t)(first_mag << 16);   /* seed both averages with the first sample */
    s->lta_q16 = (int32_t)(first_mag << 16);
    s->sta_shift    = 5;      /* ~0.32 s at 100 Hz */
    s->lta_shift    = 10;     /* ~10 s at 100 Hz   */
    s->on_x10       = 30;     /* trigger on at ratio 3.0  */
    s->off_x10      = 15;     /* trigger off at ratio 1.5 */
    s->lta_floor_q8 = 2 * 256;/* floor of 2 counts, keeps the ratio stable on a very quiet table */
    s->triggered    = 0;
    s->peak         = 0;
    s->warmup       = 300;    /* 3 s at 100 Hz */
    s->win_max      = 0;
    s->prev_max     = 0;
    s->win_cnt      = 0;
}

uint32_t calc_magnitude_c(int32_t dx, int32_t dy, int32_t dz)
{
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if (dz < 0) dz = -dz;
    return (uint32_t)(dx + dy + dz);
}

int32_t ema_update_c(int32_t *avg, int32_t x, uint32_t shift)
{
    int32_t diff = (x << 16) - *avg;
    *avg = *avg + (diff >> shift);          /* arithmetic shift, same as asr */
    return *avg;
}

uint32_t stalta_step_c(stalta_t *s, uint32_t mag)
{
    ema_update_c(&s->sta_q16, (int32_t)mag, s->sta_shift);
    if (s->triggered == 0)
    {
        ema_update_c(&s->lta_q16, (int32_t)mag, s->lta_shift);   /* LTA frozen during an event */
    }

    /* remember the largest magnitude of the last one to two windows */
    if (mag > s->win_max) s->win_max = mag;
    s->win_cnt++;
    if (s->win_cnt >= WIN_LEN)
    {
        s->prev_max = s->win_max;
        s->win_max  = 0;
        s->win_cnt  = 0;
    }

    if (s->warmup != 0)
    {
        s->warmup--;
        return 0;
    }

    int32_t sta = s->sta_q16 >> 8;          /* Q8 */
    int32_t lta = s->lta_q16 >> 8;          /* Q8 */
    if (lta < s->lta_floor_q8) lta = s->lta_floor_q8;
    sta = sta * 10;

    if (s->triggered == 0)
    {
        if (sta > lta * (int32_t)s->on_x10)
        {
            s->triggered = 1;
            s->peak = (s->win_max > s->prev_max) ? s->win_max : s->prev_max;
        }
    }
    else
    {
        if (sta < lta * (int32_t)s->off_x10)
        {
            s->triggered = 0;
        }
        else if (mag > s->peak)
        {
            s->peak = mag;
        }
    }
    return s->triggered;
}
