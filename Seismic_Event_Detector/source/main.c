/*
 * SEH500 seismic event detector
 * PIT0 100 Hz sampling, ADXL345 over I2C0 (adxl345.c), STA/LTA detector
 * (assembly in stalta_asm.s, C reference in stalta.c), RGB status LED (leds.s),
 * 10-LED severity meter (meter.s), buzzer alarm (buzzer.s + PIT1 tone interrupt),
 * UART command parser (receive side, polled from the main loop).
 *
 * Units: the detector works in raw ADXL345 counts (3.9 mg per count).
 *
 * Based on the NXP MCUXpresso SDK project template for the FRDM-K64F.
 * LFSR test noise: see [5]. STA/LTA method: see [3].
 *
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "peripherals.h"
#include "pin_mux.h"
#include "clock_config.h"
#include "fsl_debug_console.h"
#include "adxl345.h"
#include "MK64F12.h"
#include "stalta.h"

#define SAMPLE_RATE_HZ      100U
#define TONE_TICK_HZ        4000U     /* PIT1 rate; toggling at 4 kHz gives a 2 kHz tone */
#define CAL_SAMPLES         200U      /* samples averaged for the resting offset   */
#define REPORT_EVERY_N      1000U     /* timing summary about every 10 s           */
#define MAG_CLAMP           20000U    /* keeps the Q16 averages inside int32       */
#define LTA_FLOOR_COUNTS    2         /* default minimum LTA in counts             */
#define METER_HOLD_SAMPLES  500U      /* meter holds the last level for 5 s        */
#define BUZZER_TEST_MS      2500U     /* how long each level sounds in the startup test */

/* default detector settings (same values stalta_init uses) */
#define DEF_STA_SHIFT       5U        /* STA window = 2^5  = 32 samples            */
#define DEF_LTA_SHIFT       10U       /* LTA window = 2^10 = 1024 samples          */
#define DEF_ON_X10          30U       /* trigger on at ratio 3.0                   */
#define DEF_OFF_X10         15U       /* trigger off at ratio 1.5                  */

#define CMD_BUF_LEN         40U       /* longest command line, in characters       */
#define SIM_SAMPLES         300U      /* simulated event lasts 3 s                 */

#define RUN_SELFTEST        1         /* 1 = assembly-vs-C tests at startup        */
#define RUN_BUZZER_TEST     1         /* 1 = play the five alarm patterns at startup */
#define CSV_DEFAULT         0         /* 1 = print one CSV line per sample at startup;
                                         change at run time with the csv command    */
#define ENABLE_TEST_CMD     1         /* 1 = include the "test" command (simulated event) */

volatile uint32_t g_sampleFlag = 0;
volatile uint32_t g_tickCount  = 0;
volatile uint32_t g_lastCycles = 0;
volatile uint32_t g_minCycles  = 0xFFFFFFFFU;
volatile uint32_t g_maxCycles  = 0;

volatile uint32_t g_buzLevel   = 0;   /* 0 = silent, 1 to 5 = severity level */
static uint32_t   g_buzPhase   = 0;   /* tick position inside the beep pattern */

static uint32_t g_coreHz;

/* Alarm patterns, index = severity level, counted in PIT1 ticks (4000 per second).
 * Levels 1 to 4: 50% duty beeps at 1 s, 0.5 s, 0.25 s, 0.125 s periods.
 * Level 5: continuous tone (on for the whole 1-tick period). */
static const uint32_t buz_on[6]     = { 0, 2000, 1000, 500, 250, 1 };
static const uint32_t buz_period[6] = { 1, 4000, 2000, 1000, 500, 1 };

/* factory severity thresholds (keep in sync with sev_thresholds in meter.s) */
static const uint32_t k_defaultLevels[5] = { 20, 60, 150, 300, 600 };

/* assembly driver (leds.s) */
extern void led_setup(void);
extern void led_off(void);
extern void led_idle(void);
extern void led_calibrating(void);
extern void led_event(void);
extern void led_error(void);

/* assembly driver (meter.s) */
extern void     meter_setup(void);
extern void     meter_show(uint32_t count);        /* 0 to 10 LEDs, LED1 first */
extern uint32_t severity_level(uint32_t peak);     /* 0 to 5                   */
extern uint32_t sev_thresholds[5];                 /* level thresholds, counts */

/* assembly driver (buzzer.s) */
extern void buzzer_setup(void);
extern void buzzer_off(void);
extern void buzzer_toggle(void);

/* ---- detector settings that the terminal can change ---- */
typedef struct {
    uint32_t sta_shift;
    uint32_t lta_shift;
    uint32_t on_x10;
    uint32_t off_x10;
    uint32_t floor_counts;
} detcfg_t;

static detcfg_t g_cfg = { DEF_STA_SHIFT, DEF_LTA_SHIFT, DEF_ON_X10, DEF_OFF_X10, LTA_FLOOR_COUNTS };

/* ---- detector and output state, shared by the main loop and the command handlers ---- */
static stalta_t g_det;
static uint32_t g_detReady  = 0;
static uint32_t g_prevTrig  = 0;
static uint32_t g_sampleNum = 0;
static uint32_t g_lastLevel = 0;      /* level currently shown on the meter */
static uint32_t g_holdUntil = 0;      /* sample number where the meter clears, 0 = none */
static uint32_t g_evtStart  = 0;      /* sample number where the current real event began */
static uint32_t g_csv       = CSV_DEFAULT;

/* ---- last event report ---- */
static uint32_t g_eventCount  = 0;    /* real events only */
static uint32_t g_lastPeak    = 0;
static uint32_t g_lastLevelRep = 0;
static uint32_t g_lastDur     = 0;    /* samples */
static uint32_t g_lastSim     = 0;
static uint32_t g_haveLast    = 0;

/* ---- command line buffer ---- */
static char     g_cmdBuf[CMD_BUF_LEN];
static uint32_t g_cmdLen = 0;

#if ENABLE_TEST_CMD
static uint32_t g_simActive  = 0;
static uint32_t g_simLevel   = 0;
static uint32_t g_simPeak    = 0;
static uint32_t g_simEndTick = 0;
#define SIM_RUNNING()  (g_simActive)
#else
#define SIM_RUNNING()  (0U)
#endif

/* Signed decimal, e.g. -2500 -> "-2500" */
static void print_s32(int32_t v)
{
    char buf[12];
    int i = 11;
    uint32_t m = (v < 0) ? (0u - (uint32_t)v) : (uint32_t)v;

    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (m % 10));
        m /= 10;
    } while (m != 0);
    if (v < 0) {
        buf[--i] = '-';
    }
    PRINTF("%s", &buf[i]);
}

/* Milli-g as decimal, e.g. -1038 -> "-1.038" */
static void print_mg(int32_t mg)
{
    uint32_t m = (mg < 0) ? (0u - (uint32_t)mg) : (uint32_t)mg;
    char frac[4];

    frac[0] = (char)('0' + (m / 100) % 10);
    frac[1] = (char)('0' + (m / 10) % 10);
    frac[2] = (char)('0' + m % 10);
    frac[3] = '\0';
    PRINTF("%s%u.%s", (mg < 0) ? "-" : "", m / 1000, frac);
}

/* PIT0: 100 Hz sampling tick, also records the real interval with the cycle counter */
void PIT0_IRQHandler(void)
{
    PIT->CHANNEL[0].TFLG = PIT_TFLG_TIF_MASK;   /* write 1 to clear the flag */

    uint32_t now = DWT->CYCCNT;
    if (g_tickCount > 0U)                       /* skip the first tick, no previous timestamp */
    {
        uint32_t diff = now - g_lastCycles;
        if (diff < g_minCycles) g_minCycles = diff;
        if (diff > g_maxCycles) g_maxCycles = diff;
    }
    g_lastCycles = now;
    g_tickCount++;
    g_sampleFlag = 1U;                          /* main loop does the actual sampling */
}

/* PIT1: 4 kHz tone tick. Toggles the buzzer pin inside a beep, silent in the gaps. */
void PIT1_IRQHandler(void)
{
    PIT->CHANNEL[1].TFLG = PIT_TFLG_TIF_MASK;   /* write 1 to clear the flag */

    uint32_t lvl = g_buzLevel;
    if (lvl == 0U)
    {
        buzzer_off();                           /* assembly */
        g_buzPhase = 0U;
        return;
    }
    if (lvl > 5U) lvl = 5U;

    if (g_buzPhase < buz_on[lvl]) buzzer_toggle();   /* assembly, inside the beep */
    else                          buzzer_off();      /* assembly, gap between beeps */

    if (++g_buzPhase >= buz_period[lvl]) g_buzPhase = 0U;
}

static void CycleCounter_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

static void Pit_Init(uint32_t rateHz)
{
    uint32_t busClk = CLOCK_GetFreq(kCLOCK_BusClk);

    SIM->SCGC6 |= SIM_SCGC6_PIT_MASK;           /* clock gate for PIT */
    PIT->MCR = PIT_MCR_FRZ_MASK;                /* module on, timers pause while debugging */
    PIT->CHANNEL[0].LDVAL = (busClk / rateHz) - 1U;
    PIT->CHANNEL[0].TFLG  = PIT_TFLG_TIF_MASK;  /* clear any stale flag */
    PIT->CHANNEL[0].TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;

    NVIC_SetPriority(PIT0_IRQn, 1);             /* sampling has the higher priority */
    NVIC_EnableIRQ(PIT0_IRQn);
}

static void Pit1_Init(uint32_t rateHz)
{
    uint32_t busClk = CLOCK_GetFreq(kCLOCK_BusClk);

    SIM->SCGC6 |= SIM_SCGC6_PIT_MASK;           /* clock gate for PIT (safe to repeat) */
    PIT->MCR = PIT_MCR_FRZ_MASK;                /* module on, timers pause while debugging */
    PIT->CHANNEL[1].LDVAL = (busClk / rateHz) - 1U;
    PIT->CHANNEL[1].TFLG  = PIT_TFLG_TIF_MASK;  /* clear any stale flag */
    PIT->CHANNEL[1].TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;

    NVIC_SetPriority(PIT1_IRQn, 2);             /* lower priority than the sampling timer */
    NVIC_EnableIRQ(PIT1_IRQn);
}

/* helper: cycles -> microseconds x100 */
static uint32_t CyclesToUs100(uint32_t cycles)
{
    return (uint32_t)(((uint64_t)cycles * 100000000ULL) / g_coreHz);
}

/* prints microseconds x100 as "10000.16" (the console has no %02u padding) */
static void PrintUs(uint32_t us100)
{
    uint32_t frac = us100 % 100U;
    PRINTF("%u.%s%u", us100 / 100U, (frac < 10U) ? "0" : "", frac);
}

/* busy-wait using the cycle counter (only used before sampling starts) */
static void DelayMs(uint32_t ms)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t wait  = (g_coreHz / 1000U) * ms;
    while ((DWT->CYCCNT - start) < wait) { }
}

/* ===================== events, reports and settings ===================== */

/* copy the terminal settings into the live detector */
static void Cfg_Apply(void)
{
    g_det.sta_shift    = g_cfg.sta_shift;
    g_det.lta_shift    = g_cfg.lta_shift;
    g_det.on_x10       = g_cfg.on_x10;
    g_det.off_x10      = g_cfg.off_x10;
    g_det.lta_floor_q8 = (int32_t)(g_cfg.floor_counts * 256U);
}

/* remember the event that just finished; only real events are counted */
static void Event_Record(uint32_t peak, uint32_t level, uint32_t durSamples, uint32_t sim)
{
    if (!sim) g_eventCount++;
    g_lastPeak     = peak;
    g_lastLevelRep = level;
    g_lastDur      = durSamples;
    g_lastSim      = sim;
    g_haveLast     = 1U;
}

/* the "report" command: summary of the last event */
static void Report_Print(void)
{
    PRINTF("REPORT real events %u\r\n", g_eventCount);
    if (!g_haveLast)
    {
        PRINTF("REPORT no event recorded yet\r\n");
        return;
    }
    PRINTF("REPORT last event: peak %u counts (about ", g_lastPeak);
    print_mg(adxl_to_mg((int32_t)g_lastPeak));
    PRINTF(" g), severity level %u, duration %u ms%s\r\n",
           g_lastLevelRep, g_lastDur * (1000U / SAMPLE_RATE_HZ),
           g_lastSim ? " (simulated)" : "");
}

#if ENABLE_TEST_CMD
/* the "test" command: fake an event at a chosen level to exercise the outputs */
static void Sim_Start(uint32_t level)
{
    g_simActive  = 1U;
    g_simLevel   = level;
    g_simPeak    = sev_thresholds[level - 1U];      /* exactly reaches this level */
    g_simEndTick = g_tickCount + SIM_SAMPLES;

    g_holdUntil = 0U;                               /* meter must not clear mid-test */
    g_lastLevel = level;
    led_event();                                    /* assembly */
    meter_show(2U * level);                         /* assembly, 2 LEDs per level */
    g_buzLevel = level;
    PRINTF("EVENT START (simulated, level %u)\r\n", level);
}

static void Sim_End(void)
{
    g_simActive = 0U;
    led_idle();                                     /* assembly */
    g_buzLevel = 0U;

    Event_Record(g_simPeak, g_simLevel, SIM_SAMPLES, 1U);
    PRINTF("EVENT END (simulated), peak %u counts (about ", g_simPeak);
    print_mg(adxl_to_mg((int32_t)g_simPeak));
    PRINTF(" g summed over 3 axes), severity level %u\r\n", g_simLevel);

    g_holdUntil = g_sampleNum + METER_HOLD_SAMPLES; /* meter holds, then clears as usual */
    g_prevTrig  = 0U;                               /* a real event in progress starts fresh */
}
#endif

/* ===================== UART receive and command parser ===================== */

/* non-blocking read of one byte from the debug UART (UART0 on the FRDM-K64F).
 * Returns -1 when nothing has arrived. */
static int Uart_ReadByte(void)
{
    uint8_t s1 = UART0->S1;
    if (s1 & (UART_S1_RDRF_MASK | UART_S1_OR_MASK))
    {
        uint8_t d = UART0->D;                       /* reading S1 then D clears RDRF and OR */
        if (s1 & UART_S1_RDRF_MASK) return (int)d;
    }
    return -1;
}

/* plain decimal parser, returns 1 on success */
static uint32_t ParseU32(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    if (*s == '\0') return 0U;
    while (*s != '\0')
    {
        if (*s < '0' || *s > '9') return 0U;
        v = v * 10U + (uint32_t)(*s - '0');
        if (v > 100000U) return 0U;
        s++;
    }
    *out = v;
    return 1U;
}

/* split a line in place at the spaces, returns the number of words */
static uint32_t Tokenize(char *line, char *argv[], uint32_t maxTok)
{
    uint32_t n = 0;
    char *p = line;
    while (*p != '\0' && n < maxTok)
    {
        while (*p == ' ') { *p++ = '\0'; }
        if (*p == '\0') break;
        argv[n++] = p;
        while (*p != ' ' && *p != '\0') p++;
    }
    return n;
}

static void Cmd_Help(void)
{
    PRINTF("Commands:\r\n");
    PRINTF("  help | get | report | defaults | csv on|off\r\n");
    PRINTF("  set sta <1-8>     STA window = 2^n samples\r\n");
    PRINTF("  set lta <4-12>    LTA window = 2^n samples (above sta)\r\n");
    PRINTF("  set on <11-100>   trigger-on ratio x10 (30 = 3.0)\r\n");
    PRINTF("  set off <10-99>   trigger-off ratio x10 (below on)\r\n");
    PRINTF("  set floor <1-100> minimum LTA in counts\r\n");
    PRINTF("  set level <1-5> <counts>  severity threshold (ascending)\r\n");
#if ENABLE_TEST_CMD
    PRINTF("  test <1-5>        simulated event at that level\r\n");
#endif
}

static void Cmd_Get(void)
{
    PRINTF("sta %u (%u samples), lta %u (%u samples)\r\n",
           g_cfg.sta_shift, 1U << g_cfg.sta_shift, g_cfg.lta_shift, 1U << g_cfg.lta_shift);
    PRINTF("on %u, off %u (ratio x10), floor %u counts\r\n",
           g_cfg.on_x10, g_cfg.off_x10, g_cfg.floor_counts);
    PRINTF("levels (counts): %u %u %u %u %u\r\n",
           sev_thresholds[0], sev_thresholds[1], sev_thresholds[2],
           sev_thresholds[3], sev_thresholds[4]);
    PRINTF("csv %s\r\n", g_csv ? "on" : "off");
}

static void Cmd_Defaults(void)
{
    g_cfg.sta_shift    = DEF_STA_SHIFT;
    g_cfg.lta_shift    = DEF_LTA_SHIFT;
    g_cfg.on_x10       = DEF_ON_X10;
    g_cfg.off_x10      = DEF_OFF_X10;
    g_cfg.floor_counts = LTA_FLOOR_COUNTS;
    for (uint32_t i = 0; i < 5U; i++) sev_thresholds[i] = k_defaultLevels[i];
    if (g_detReady) Cfg_Apply();
    PRINTF("settings restored to defaults\r\n");
}

static void Cmd_Set(uint32_t argc, char *argv[])
{
    uint32_t v;
    uint32_t lvl;

    if (argc < 3U || !ParseU32(argv[2], &v))
    {
        PRINTF("usage: set <name> <number>, see help\r\n");
        return;
    }

    if (strcmp(argv[1], "sta") == 0)
    {
        if (v < 1U || v > 8U || v >= g_cfg.lta_shift)
        {
            PRINTF("sta must be 1 to 8 and below lta (%u)\r\n", g_cfg.lta_shift);
            return;
        }
        g_cfg.sta_shift = v;
        PRINTF("sta = %u (%u samples)\r\n", v, 1U << v);
    }
    else if (strcmp(argv[1], "lta") == 0)
    {
        if (v < 4U || v > 12U || v <= g_cfg.sta_shift)
        {
            PRINTF("lta must be 4 to 12 and above sta (%u)\r\n", g_cfg.sta_shift);
            return;
        }
        g_cfg.lta_shift = v;
        PRINTF("lta = %u (%u samples)\r\n", v, 1U << v);
    }
    else if (strcmp(argv[1], "on") == 0)
    {
        if (v < 11U || v > 100U || v <= g_cfg.off_x10)
        {
            PRINTF("on must be 11 to 100 and above off (%u)\r\n", g_cfg.off_x10);
            return;
        }
        g_cfg.on_x10 = v;
        PRINTF("on = %u\r\n", v);
    }
    else if (strcmp(argv[1], "off") == 0)
    {
        if (v < 10U || v >= g_cfg.on_x10)
        {
            PRINTF("off must be 10 and up, below on (%u)\r\n", g_cfg.on_x10);
            return;
        }
        g_cfg.off_x10 = v;
        PRINTF("off = %u\r\n", v);
    }
    else if (strcmp(argv[1], "floor") == 0)
    {
        if (v < 1U || v > 100U)
        {
            PRINTF("floor must be 1 to 100 counts\r\n");
            return;
        }
        g_cfg.floor_counts = v;
        PRINTF("floor = %u counts\r\n", v);
    }
    else if (strcmp(argv[1], "level") == 0)
    {
        uint32_t th;
        lvl = v;
        if (argc != 4U || lvl < 1U || lvl > 5U || !ParseU32(argv[3], &th))
        {
            PRINTF("usage: set level <1-5> <counts>\r\n");
            return;
        }
        if (th < 1U || th > MAG_CLAMP ||
            (lvl > 1U && th <= sev_thresholds[lvl - 2U]) ||
            (lvl < 5U && th >= sev_thresholds[lvl]))
        {
            PRINTF("thresholds must ascend, 1 to %u counts\r\n", MAG_CLAMP);
            return;
        }
        sev_thresholds[lvl - 1U] = th;
        PRINTF("level %u threshold = %u counts\r\n", lvl, th);
        return;
    }
    else
    {
        PRINTF("unknown setting, see help\r\n");
        return;
    }

    if (g_detReady) Cfg_Apply();                    /* take effect immediately */
}

#if ENABLE_TEST_CMD
static void Cmd_Test(uint32_t argc, char *argv[])
{
    uint32_t n;
    if (argc != 2U || !ParseU32(argv[1], &n) || n < 1U || n > 5U)
    {
        PRINTF("usage: test <1-5>\r\n");
        return;
    }
    if (g_simActive)
    {
        PRINTF("a test event is already running\r\n");
        return;
    }
    Sim_Start(n);
}
#endif

static void Cmd_Execute(char *line)
{
    char *argv[5];
    uint32_t argc = Tokenize(line, argv, 5U);
    if (argc == 0U) return;

    if      (strcmp(argv[0], "help") == 0)     Cmd_Help();
    else if (strcmp(argv[0], "get") == 0)      Cmd_Get();
    else if (strcmp(argv[0], "report") == 0)   Report_Print();
    else if (strcmp(argv[0], "defaults") == 0) Cmd_Defaults();
    else if (strcmp(argv[0], "set") == 0)      Cmd_Set(argc, argv);
    else if (strcmp(argv[0], "csv") == 0)
    {
        if (argc == 2U && strcmp(argv[1], "on") == 0)
        {
            g_csv = 1U;
            PRINTF("mag,sta_q8,lta_q8,trig   (divide the q8 values by 256)\r\n");
        }
        else if (argc == 2U && strcmp(argv[1], "off") == 0)
        {
            g_csv = 0U;
        }
        else
        {
            PRINTF("usage: csv on|off\r\n");
        }
    }
#if ENABLE_TEST_CMD
    else if (strcmp(argv[0], "test") == 0)     Cmd_Test(argc, argv);
#endif
    else PRINTF("unknown command, type help\r\n");
}

/* called on every pass of the main loop: collect typed characters, run a line on Enter */
static void Cmd_Poll(void)
{
    int c;
    while ((c = Uart_ReadByte()) >= 0)
    {
        if (c == '\r' || c == '\n')
        {
            if (g_cmdLen > 0U)
            {
                g_cmdBuf[g_cmdLen] = '\0';
                g_cmdLen = 0U;
                PRINTF("\r\n");
                Cmd_Execute(g_cmdBuf);
            }
        }
        else if (c == 0x08 || c == 0x7F)            /* backspace or delete */
        {
            if (g_cmdLen > 0U)
            {
                g_cmdLen--;
                PRINTF("\b \b");
            }
        }
        else if (c >= ' ' && c <= '~')
        {
            if (g_cmdLen < (CMD_BUF_LEN - 1U))
            {
                char ch = (char)c;
                if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);   /* commands are lower case */
                g_cmdBuf[g_cmdLen++] = ch;
                PUTCHAR(ch);                        /* echo, the console does not do it for us */
            }
        }
    }
}

/* ===================== startup tests ===================== */

/* startup LED test: one LED at a time, then the five levels (2 LEDs each) */
static void Meter_StartupTest(void)
{
    for (uint32_t n = 1U; n <= 10U; n++)
    {
        meter_show(n);
        DelayMs(120U);
    }
    meter_show(0U);
    DelayMs(300U);
    for (uint32_t lvl = 1U; lvl <= 5U; lvl++)
    {
        meter_show(2U * lvl);
        DelayMs(400U);
    }
    meter_show(0U);
}

#if RUN_BUZZER_TEST
/* startup buzzer test: plays the five alarm patterns in order, meter follows */
static void Buzzer_StartupTest(void)
{
    PRINTF("Buzzer test: levels 1 to 5, %u ms each\r\n", BUZZER_TEST_MS);
    for (uint32_t lvl = 1U; lvl <= 5U; lvl++)
    {
        PRINTF("  level %u\r\n", lvl);
        meter_show(2U * lvl);
        g_buzLevel = lvl;
        DelayMs(BUZZER_TEST_MS);
    }
    g_buzLevel = 0U;
    meter_show(0U);
    DelayMs(300U);
}
#endif

#if RUN_SELFTEST
/* ---- assembly vs C self-tests, no sensor needed ---- */
static uint32_t lfsr = 0xACE1u;
static uint32_t Noise(void)                     /* pseudo-random 0..3 */
{
    lfsr = (lfsr >> 1) ^ (-(lfsr & 1u) & 0xB400u);
    return lfsr & 3u;
}

static void StaLta_SelfTest(void)
{
    uint32_t bad = 0;

    int32_t tv[][3] = { {0,0,0}, {1,2,3}, {-1,-2,-3}, {-5,4,-3}, {100,-200,0} };
    for (unsigned i = 0; i < sizeof(tv) / sizeof(tv[0]); i++)
    {
        if (calc_magnitude(tv[i][0], tv[i][1], tv[i][2]) !=
            calc_magnitude_c(tv[i][0], tv[i][1], tv[i][2])) bad++;
    }
    PRINTF("self-test magnitude: %u mismatch(es)\r\n", bad);

    stalta_t a, c;
    uint32_t first = Noise();
    stalta_init(&a, first);
    stalta_init(&c, first);

    uint32_t onsets = 0, prev = 0, mism = 0;
    for (uint32_t i = 0; i < 4000U; i++)
    {
        uint32_t mag = Noise();
        if (i >= 3000U && i < 3010U)      mag += 200U;
        else if (i >= 3010U && i < 3030U) mag += 60U;

        uint32_t ra = stalta_step(&a, mag);
        uint32_t rc = stalta_step_c(&c, mag);

        if (ra != rc || memcmp(&a, &c, sizeof(a)) != 0)
        {
            if (mism++ == 0U) PRINTF("MISMATCH at sample %u\r\n", i);
        }
        if (ra && !prev) { onsets++; PRINTF("self-test event start at sample %u\r\n", i); }
        if (!ra && prev) { PRINTF("self-test event end at sample %u, peak %u\r\n", i, a.peak); }
        prev = ra;
    }
    PRINTF("self-test detector: %u onset(s), %u mismatch(es)\r\n", onsets, mism);
}

/* C reference for the severity level */
static uint32_t SeverityLevel_c(uint32_t peak)
{
    uint32_t lvl = 0;
    for (int i = 0; i < 5; i++)
    {
        if (peak >= sev_thresholds[i]) lvl++;
        else break;
    }
    return lvl;
}

static void Severity_SelfTest(void)
{
    uint32_t pk[] = { 0, 5, 19, 20, 21, 59, 60, 149, 150, 299, 300, 599, 600, 5000 };
    uint32_t bad = 0;
    for (unsigned i = 0; i < sizeof(pk) / sizeof(pk[0]); i++)
    {
        if (severity_level(pk[i]) != SeverityLevel_c(pk[i])) bad++;
    }
    PRINTF("self-test severity: %u mismatch(es)\r\n", bad);
}
#endif

int main(void)
{
    BOARD_InitBootPins();
    BOARD_InitBootClocks();
    BOARD_InitDebugConsole();

    g_coreHz = CLOCK_GetCoreSysClkFreq();
    CycleCounter_Init();

    led_setup();
    led_calibrating();
    meter_setup();
    buzzer_setup();
    PRINTF("\r\nSEH500 Seismic Event Detector\r\n");

    Meter_StartupTest();
    PRINTF("Severity thresholds (counts): %u %u %u %u %u\r\n",
           sev_thresholds[0], sev_thresholds[1], sev_thresholds[2],
           sev_thresholds[3], sev_thresholds[4]);

    /* tone timer runs from here on; the level in g_buzLevel decides if it sounds */
    Pit1_Init(TONE_TICK_HZ);
#if RUN_BUZZER_TEST
    Buzzer_StartupTest();
#endif

#if RUN_SELFTEST
    StaLta_SelfTest();
    Severity_SelfTest();
#endif

    /* ---- ADXL345: pins, I2C0, ID check, range and data rate ---- */
    if (!adxl_init())
    {
        led_error();
        PRINTF("ADXL345 init failed. Check wiring and the I2C address.\r\n");
        while (1) { }
    }

    /* ---- startup calibration: keep the sensor still ---- */
    PRINTF("Calibrating, keep the sensor still...\r\n");
    if (!adxl_calibrate(CAL_SAMPLES))
    {
        led_error();
        PRINTF("Calibration failed (sensor read error).\r\n");
        while (1) { }
    }

    adxl_raw_t rest;
    adxl_get_rest(&rest);
    PRINTF("Rest offsets (counts): X=");  print_s32(rest.x);
    PRINTF(" Y=");                        print_s32(rest.y);
    PRINTF(" Z=");                        print_s32(rest.z);
    PRINTF("   Z = ");                    print_mg(adxl_to_mg(rest.z));
    PRINTF(" g (about 1.000 if the board is flat)\r\n");

    /* ---- start the 100 Hz sampling timer ---- */
    Pit_Init(SAMPLE_RATE_HZ);
    PRINTF("PIT sampling at %u Hz, core %u Hz\r\n", SAMPLE_RATE_HZ, g_coreHz);
    PRINTF("Type help for the command list.\r\n");

    if (g_csv)
    {
        PRINTF("mag,sta_q8,lta_q8,trig   (divide the q8 values by 256)\r\n");
    }

    /* ---- detector loop ---- */
    uint32_t inError   = 0;
    uint32_t lastTick  = g_tickCount;
    uint32_t missed    = 0;

    led_idle();

    while (1)
    {
        Cmd_Poll();                                     /* terminal input, checked on every pass */

        if (!g_sampleFlag) continue;
        g_sampleFlag = 0;

        uint32_t ticks = g_tickCount;
        if (ticks - lastTick > 1U) missed += (ticks - lastTick - 1U);
        lastTick = ticks;

#if ENABLE_TEST_CMD
        if (g_simActive && (int32_t)(ticks - g_simEndTick) >= 0)
        {
            Sim_End();                                  /* simulated event over */
        }
#endif

        adxl_raw_t raw, corr;
        if (!adxl_read_raw(&raw))
        {
            if (!inError)
            {
                inError = 1;
                g_buzLevel = 0U;                        /* no alarm while the sensor is down */
                led_error();
                PRINTF("Sensor read error\r\n");
            }
            continue;
        }
        if (inError)                                    /* sensor is back, restore the LED */
        {
            inError = 0;
            if (g_prevTrig || SIM_RUNNING()) led_event(); else led_idle();
        }

        adxl_apply_offset(&raw, &corr);                 /* remove the resting offset */
        uint32_t mag = calc_magnitude(corr.x, corr.y, corr.z);   /* assembly */
        if (mag > MAG_CLAMP) mag = MAG_CLAMP;

        uint32_t trig = 0;
        if (!g_detReady)
        {
            stalta_init(&g_det, mag);                   /* seed averages with first sample */
            Cfg_Apply();                                /* then use the terminal settings */
            g_detReady = 1;
        }
        else
        {
            trig = stalta_step(&g_det, mag);            /* assembly */
        }

        if (!SIM_RUNNING())                             /* a simulated event owns the outputs */
        {
            if (trig && !g_prevTrig)
            {
                led_event();
                g_holdUntil = 0;
                g_evtStart  = g_sampleNum;
                PRINTF("EVENT START (sample %u)\r\n", g_sampleNum);
            }
            else if (!trig && g_prevTrig)
            {
                uint32_t lvl = severity_level(g_det.peak);   /* assembly */
                led_idle();
                g_buzLevel = 0U;                        /* alarm stops when the event ends */
                Event_Record(g_det.peak, lvl, g_sampleNum - g_evtStart, 0U);
                PRINTF("EVENT END, peak %u counts (about ", g_det.peak);
                print_mg(adxl_to_mg((int32_t)g_det.peak));
                PRINTF(" g summed over 3 axes), severity level %u, duration %u ms\r\n",
                       lvl, (g_sampleNum - g_evtStart) * (1000U / SAMPLE_RATE_HZ));
                g_holdUntil = g_sampleNum + METER_HOLD_SAMPLES;
            }
            g_prevTrig = trig;

            /* severity meter and alarm: follow the peak during an event */
            if (trig)
            {
                uint32_t lvl = severity_level(g_det.peak);   /* assembly */
                g_buzLevel = lvl;                       /* alarm pattern follows the level */
                if (lvl != g_lastLevel)
                {
                    g_lastLevel = lvl;
                    meter_show(2U * lvl);               /* assembly, 2 LEDs per level */
                }
            }
            else if (g_holdUntil != 0U && g_sampleNum >= g_holdUntil)
            {
                meter_show(0U);                         /* meter holds the level, then clears */
                g_lastLevel = 0U;
                g_holdUntil = 0U;
            }
        }

        if (g_csv)
        {
            PRINTF("%u,%u,%u,%u\r\n", mag,
                   (uint32_t)(g_det.sta_q16 >> 8), (uint32_t)(g_det.lta_q16 >> 8), trig);
        }

        g_sampleNum++;
        if ((g_sampleNum % REPORT_EVERY_N) == 0U)
        {
            PRINTF("# timing min ");  PrintUs(CyclesToUs100(g_minCycles));
            PRINTF(" us, max ");      PrintUs(CyclesToUs100(g_maxCycles));
            PRINTF(" us, missed samples %u\r\n", missed);
        }
    }
}
