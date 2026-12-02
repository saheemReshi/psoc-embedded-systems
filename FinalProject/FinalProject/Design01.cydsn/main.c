/* Stage 12: Stage 10B FFT + configurable software LPF + UART streaming modes. */
#include "project.h"
#include <stdint.h>
#include <stdio.h>

#define N 128
#ifndef DSP_RAM_CODE
#define DSP_RAM_CODE 1
#endif
#ifndef PROJECTED_MAGNITUDE
#define PROJECTED_MAGNITUDE 1
#endif
/* PSoC Creator GCC .data is initialized SRAM; no custom linker script
 * required with its standard cm3gcc.ld. Check runtime address and map. */
#if DSP_RAM_CODE && (defined(__arm__) || defined(__thumb__))
#define DSP_KERNEL __attribute__((section(".data"), noinline))
#else
#define DSP_KERNEL __attribute__((noinline))
#endif
#define DSP_INLINE static inline __attribute__((always_inline))
#ifndef FS
#define FS 500000u
#endif
#ifndef BLOCK_SCHEDULE
#define BLOCK_SCHEDULE 1u /* 1=all; 2=1/2; 3=2/3; 4=3/4; etc. */
#endif
#if BLOCK_SCHEDULE == 1u
#define KEEP_BLOCKS 1u
#define CYCLE_BLOCKS 1u
#define REPORT_STRIDE 1u
#elif BLOCK_SCHEDULE == 2u
#define KEEP_BLOCKS 1u
#define CYCLE_BLOCKS 2u
#define REPORT_STRIDE 2u
#elif BLOCK_SCHEDULE == 3u
#define KEEP_BLOCKS 2u
#define CYCLE_BLOCKS 3u
#define REPORT_STRIDE 0u /* nonuniform spacing; use KEEP/CYCLE fields */
#elif BLOCK_SCHEDULE >= 4u && BLOCK_SCHEDULE <= 16u
#define KEEP_BLOCKS (BLOCK_SCHEDULE - 1u)
#define CYCLE_BLOCKS BLOCK_SCHEDULE
#define REPORT_STRIDE 0u
#else
#error "BLOCK_SCHEDULE must be 1..16"
#endif
#define DISPLAY_HZ 10u
#if BLOCK_SCHEDULE != 1u
#error "Stage 12 needs BLOCK_SCHEDULE=1: LPF consumes every acquisition block."
#endif
#define TX_MODE_PREVIEW 0u
#define TX_MODE_DECIMATE 1u
#define TX_MODE_ALL 2u
#define MAX_TX_STRIDE 10000u
#ifndef REFERENCE_KERNEL
#define REFERENCE_KERNEL 1
#endif
#ifndef SPECIAL_ROTATIONS
#define SPECIAL_ROTATIONS 1
#endif
#ifndef PROFILE_STAGES
#define PROFILE_STAGES 0
#endif
#ifndef UNROLL_STAGE2
#define UNROLL_STAGE2 0
#endif
#ifndef UNROLL_RECON
#define UNROLL_RECON 0
#endif
#ifndef UNROLL_FINAL
#define UNROLL_FINAL 0
#endif
#ifndef FAST_RECON
#define FAST_RECON 0
#endif
#ifndef SRAM_TWIDDLES
#define SRAM_TWIDDLES 0
#endif
/* Non-const storage with a runtime address escape to force SRAM placement. */
#if SRAM_TWIDDLES
#define TWIDDLE_STORAGE static
#else
#define TWIDDLE_STORAGE static const
#endif

#if defined(UART_1_TX_BUFFER_SIZE) && (UART_1_TX_BUFFER_SIZE != 4u)
#error "Set UART_1 TX Buffer Size to 4 bytes (hardware FIFO only)."
#endif
#if defined(UART_1_RX_ENABLED) && !UART_1_RX_ENABLED
#error "Set UART_1 to Full Duplex (RX and TX)."
#endif

#define REG32(addr) (*(volatile uint32 *)(addr))
#define DEMCR      REG32(0xE000EDFCu)
#define DWT_CTRL   REG32(0xE0001000u)
#define DWT_CYCCNT REG32(0xE0001004u)

#if defined(CYDEV_BCLK__BUS_CLK__HZ)
#define CPU_HZ CYDEV_BCLK__BUS_CLK__HZ
#elif defined(BCLK__BUS_CLK__HZ)
#define CPU_HZ BCLK__BUS_CLK__HZ
#else
#error "Check CPU frequency in Design Wide Resources"
#endif

static void cycle_counter_init(void)
{
    DEMCR |= (1UL << 24);
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1UL;
}

DSP_INLINE uint32 cycles_now(void)
{
    return DWT_CYCCNT;
}

static uint32 average_us(uint64_t cycles, uint32 count)
{
    return (uint32)((cycles * 1000000ULL) /
                    ((uint64_t)CPU_HZ * count));
}

/* Align the 512-byte allocation so both TD destinations share an upper
 * address and neither descriptor crosses a 64 KiB address boundary. */
static volatile uint16 dma_samples[2][N] __attribute__((aligned(512)));
static volatile uint32 dma_completed = 0;
static volatile uint32 dma_copied = 0; /* sequence of last released selected block */
static volatile uint32 dma_selected = 0;
static volatile uint32 dma_skipped = 0;
static uint8 schedule_phase = 0u; /* owned only by DMA ISR */
static volatile uint32 dma_selected_tick = 0;
static volatile uint32 dma_selected_interval = 0;
static volatile uint8 dma_started = 0;
static volatile uint32 dma_last_tick = 0;
static volatile uint32 dma_interval = 0;
static volatile uint8 dma_fault = 0;
static uint8 dma_chan;
static uint8 dma_td[2];
static uint32 expected_block_cycles;
static uint32 timing_tolerance;
static uint32 fault_copy_age_cycles;
static uint32 last_dsp_cycles, max_dsp_cycles_run, last_copy_cycles;
/* 12-bit single-ended raw result. If hardware validation reveals a code
 * format difference, compare against the generated GetResult16 API. */
#ifndef ADC_RAW_XOR
#define ADC_RAW_XOR 0u
#endif
static int32 re[64];
static int32 im[64];
static uint16 amplitudes[N / 2u + 1u];
/* Runtime configuration, written only by main at a block boundary. */
typedef struct { uint32 id, mode, stride, cutoff, alpha; } StreamConfig;
static StreamConfig active = {0u, TX_MODE_PREVIEW, 1u, 0u, 0u};
static StreamConfig requested;
static uint8 command_pending, command_valid;
static uint32 ack_id, ack_result; /* 0=OK; 1=invalid configuration */
static uint32 mode_generated, mode_published;
static uint32 until_publish = 1u;
static uint8 force_publish;
static int32 lpf_state; /* unsigned ADC codes represented in Q16 */
static uint8 lpf_initialized;
static uint16 filtered_samples[N];

/* Q15 twiddle factors:
   cos(2*pi*k/128), -sin(2*pi*k/128) */

TWIDDLE_STORAGE int16 wr[96] = {
  32767,  32728,  32609,  32412,  32137,  31785,  31356,  30852,
  30273,  29621,  28898,  28105,  27245,  26319,  25329,  24279,
  23170,  22005,  20787,  19519,  18204,  16846,  15446,  14010,
  12539,  11039,   9512,   7962,   6393,   4808,   3212,   1608,
      0,  -1608,  -3212,  -4808,  -6393,  -7962,  -9512, -11039,
 -12539, -14010, -15446, -16846, -18204, -19519, -20787, -22005,
 -23170, -24279, -25329, -26319, -27245, -28105, -28898, -29621,
 -30273, -30852, -31356, -31785, -32137, -32412, -32609, -32728,
 -32767, -32728, -32609, -32412, -32137, -31785, -31356, -30852,
 -30273, -29621, -28898, -28105, -27245, -26319, -25329, -24279,
 -23170, -22005, -20787, -19519, -18204, -16846, -15446, -14010,
 -12539, -11039,  -9512,  -7962,  -6393,  -4808,  -3212,  -1608
};

TWIDDLE_STORAGE int16 wi[96] = {
      0,  -1608,  -3212,  -4808,  -6393,  -7962,  -9512, -11039,
 -12539, -14010, -15446, -16846, -18204, -19519, -20787, -22005,
 -23170, -24279, -25329, -26319, -27245, -28105, -28898, -29621,
 -30273, -30852, -31356, -31785, -32137, -32412, -32609, -32728,
 -32767, -32728, -32609, -32412, -32137, -31785, -31356, -30852,
 -30273, -29621, -28898, -28105, -27245, -26319, -25329, -24279,
 -23170, -22005, -20787, -19519, -18204, -16846, -15446, -14010,
 -12539, -11039,  -9512,  -7962,  -6393,  -4808,  -3212,  -1608,
      0,   1608,   3212,   4808,   6393,   7962,   9512,  11039,
  12539,  14010,  15446,  16846,  18204,  19519,  20787,  22005,
  23170,  24279,  25329,  26319,  27245,  28105,  28898,  29621,
  30273,  30852,  31356,  31785,  32137,  32412,  32609,  32728
};


/* One interrupt per completed 256-byte descriptor, not per sample. */
CY_ISR(DMA_DONE_ISR)
{
    uint32 now = cycles_now();
    uint32 elapsed = now - dma_last_tick;
    if (dma_fault != 0u)
        return;
    /* A selected bank must be released before the very next DMA completion:
     * the bank can be overwritten immediately after that completion. */
    if (dma_selected != dma_copied)
    {
        dma_fault = 1u;
        return;
    }
    if (dma_started &&
        (elapsed < expected_block_cycles - timing_tolerance ||
         elapsed > expected_block_cycles + timing_tolerance))
    {
        dma_interval = elapsed; /* report the rejected interval */
        dma_fault = 2u;
        return;
    }
    if (!dma_started) elapsed = expected_block_cycles;
    dma_started = 1u;
    dma_interval = elapsed;
    dma_last_tick = now;
    ++dma_completed;
    if (schedule_phase < KEEP_BLOCKS)
    {
        dma_selected_tick = now;
        dma_selected_interval = elapsed;
        dma_selected = dma_completed;
    }
    else
    {
        ++dma_skipped;
    }
    if (++schedule_phase == CYCLE_BLOCKS) schedule_phase = 0u;
}

static uint8 dma_init(void)
{
    uint32 src = (uint32)(uintptr_t)ADC_SAR_1_SAR_WRK0_PTR;
    uint32 dst = (uint32)(uintptr_t)&dma_samples[0][0];
    uint8 flags = TD_INC_DST_ADR | DMA_ADC__TD_TERMOUT_EN;
    dma_chan = DMA_ADC_DmaInitialize(2u, 1u, HI16(src), HI16(dst));
    dma_td[0] = CyDmaTdAllocate();
    dma_td[1] = CyDmaTdAllocate();
    if (dma_td[0] == CY_DMA_INVALID_TD || dma_td[1] == CY_DMA_INVALID_TD)
        return 0u;
    /* No TD_AUTO_EXEC_NEXT: every two-byte burst needs an ADC EOC. */
    if (CyDmaTdSetConfiguration(dma_td[0], 2u*N, dma_td[1], flags) != CYRET_SUCCESS ||
        CyDmaTdSetConfiguration(dma_td[1], 2u*N, dma_td[0], flags) != CYRET_SUCCESS ||
        CyDmaTdSetAddress(dma_td[0], LO16(src), LO16(dst)) != CYRET_SUCCESS ||
        CyDmaTdSetAddress(dma_td[1], LO16(src), LO16(dst + 2u*N)) != CYRET_SUCCESS ||
        CyDmaChSetInitialTd(dma_chan, dma_td[0]) != CYRET_SUCCESS)
        return 0u;
    CyDmaClearPendingDrq(dma_chan);
    /* Preserve original descriptors for circular reuse. */
    return (CyDmaChEnable(dma_chan, 1u) == CYRET_SUCCESS);
}

/* Exact floor(sqrt(x)), with an initial upper bound from CLZ.
 * The Cortex-M3 supports CLZ and unsigned integer division.
 * x=0 must be handled before __builtin_clz. */
DSP_INLINE uint32 isqrt32(uint32 x)
{
    uint32 r, next;
    if (x < 2u) return x;
    r = 1u << ((33u - (uint32)__builtin_clz(x)) >> 1);
    for (;;) {
        next = (r + x / r) >> 1;
        if (next >= r) return r;
        r = next;
    }
}

DSP_INLINE int32 half_round(int32 x) { return (x + 1) >> 1; }
DSP_INLINE int32 q15_round(int32 x) { return (x + 16384) >> 15; }
DSP_INLINE int32 quarter_round(int32 x) { return (x + 2) >> 2; }

/* Approximate sqrt using an even binary exponent and a Q7 table.
 * No floating point on target. Set EXACT_MAGNITUDE=1 for exact integer sqrt.
 * Normalized argument >=256 whenever bits are discarded. */
#ifndef EXACT_MAGNITUDE
#define EXACT_MAGNITUDE 0
#endif
#if !EXACT_MAGNITUDE && !PROJECTED_MAGNITUDE
static const uint16 sqrt_q7[1024] = {
    0, 128, 181, 222, 256, 286, 314, 339, 362, 384, 405, 425, 443, 462, 479, 496,
    512, 528, 543, 558, 572, 587, 600, 614, 627, 640, 653, 665, 677, 689, 701, 713,
    724, 735, 746, 757, 768, 779, 789, 799, 810, 820, 830, 839, 849, 859, 868, 878,
    887, 896, 905, 914, 923, 932, 941, 949, 958, 966, 975, 983, 991, 1000, 1008, 1016,
    1024, 1032, 1040, 1048, 1056, 1063, 1071, 1079, 1086, 1094, 1101, 1109, 1116, 1123, 1130, 1138,
    1145, 1152, 1159, 1166, 1173, 1180, 1187, 1194, 1201, 1208, 1214, 1221, 1228, 1234, 1241, 1248,
    1254, 1261, 1267, 1274, 1280, 1286, 1293, 1299, 1305, 1312, 1318, 1324, 1330, 1336, 1342, 1349,
    1355, 1361, 1367, 1373, 1379, 1385, 1390, 1396, 1402, 1408, 1414, 1420, 1425, 1431, 1437, 1442,
    1448, 1454, 1459, 1465, 1471, 1476, 1482, 1487, 1493, 1498, 1504, 1509, 1515, 1520, 1525, 1531,
    1536, 1541, 1547, 1552, 1557, 1562, 1568, 1573, 1578, 1583, 1588, 1594, 1599, 1604, 1609, 1614,
    1619, 1624, 1629, 1634, 1639, 1644, 1649, 1654, 1659, 1664, 1669, 1674, 1679, 1684, 1688, 1693,
    1698, 1703, 1708, 1713, 1717, 1722, 1727, 1732, 1736, 1741, 1746, 1750, 1755, 1760, 1764, 1769,
    1774, 1778, 1783, 1787, 1792, 1797, 1801, 1806, 1810, 1815, 1819, 1824, 1828, 1833, 1837, 1842,
    1846, 1850, 1855, 1859, 1864, 1868, 1872, 1877, 1881, 1886, 1890, 1894, 1899, 1903, 1907, 1911,
    1916, 1920, 1924, 1929, 1933, 1937, 1941, 1945, 1950, 1954, 1958, 1962, 1966, 1971, 1975, 1979,
    1983, 1987, 1991, 1995, 1999, 2004, 2008, 2012, 2016, 2020, 2024, 2028, 2032, 2036, 2040, 2044,
    2048, 2052, 2056, 2060, 2064, 2068, 2072, 2076, 2080, 2084, 2088, 2092, 2095, 2099, 2103, 2107,
    2111, 2115, 2119, 2123, 2126, 2130, 2134, 2138, 2142, 2146, 2149, 2153, 2157, 2161, 2165, 2168,
    2172, 2176, 2180, 2184, 2187, 2191, 2195, 2198, 2202, 2206, 2210, 2213, 2217, 2221, 2224, 2228,
    2232, 2235, 2239, 2243, 2246, 2250, 2254, 2257, 2261, 2265, 2268, 2272, 2275, 2279, 2283, 2286,
    2290, 2293, 2297, 2300, 2304, 2308, 2311, 2315, 2318, 2322, 2325, 2329, 2332, 2336, 2339, 2343,
    2346, 2350, 2353, 2357, 2360, 2364, 2367, 2371, 2374, 2377, 2381, 2384, 2388, 2391, 2395, 2398,
    2401, 2405, 2408, 2412, 2415, 2418, 2422, 2425, 2429, 2432, 2435, 2439, 2442, 2445, 2449, 2452,
    2455, 2459, 2462, 2465, 2469, 2472, 2475, 2479, 2482, 2485, 2489, 2492, 2495, 2498, 2502, 2505,
    2508, 2512, 2515, 2518, 2521, 2525, 2528, 2531, 2534, 2538, 2541, 2544, 2547, 2550, 2554, 2557,
    2560, 2563, 2566, 2570, 2573, 2576, 2579, 2582, 2585, 2589, 2592, 2595, 2598, 2601, 2604, 2608,
    2611, 2614, 2617, 2620, 2623, 2626, 2629, 2633, 2636, 2639, 2642, 2645, 2648, 2651, 2654, 2657,
    2660, 2664, 2667, 2670, 2673, 2676, 2679, 2682, 2685, 2688, 2691, 2694, 2697, 2700, 2703, 2706,
    2709, 2712, 2715, 2718, 2721, 2724, 2727, 2730, 2733, 2736, 2739, 2742, 2745, 2748, 2751, 2754,
    2757, 2760, 2763, 2766, 2769, 2772, 2775, 2778, 2781, 2784, 2787, 2790, 2793, 2796, 2798, 2801,
    2804, 2807, 2810, 2813, 2816, 2819, 2822, 2825, 2828, 2831, 2833, 2836, 2839, 2842, 2845, 2848,
    2851, 2854, 2856, 2859, 2862, 2865, 2868, 2871, 2874, 2876, 2879, 2882, 2885, 2888, 2891, 2893,
    2896, 2899, 2902, 2905, 2908, 2910, 2913, 2916, 2919, 2922, 2924, 2927, 2930, 2933, 2936, 2938,
    2941, 2944, 2947, 2950, 2952, 2955, 2958, 2961, 2963, 2966, 2969, 2972, 2974, 2977, 2980, 2983,
    2985, 2988, 2991, 2994, 2996, 2999, 3002, 3005, 3007, 3010, 3013, 3015, 3018, 3021, 3024, 3026,
    3029, 3032, 3034, 3037, 3040, 3043, 3045, 3048, 3051, 3053, 3056, 3059, 3061, 3064, 3067, 3069,
    3072, 3075, 3077, 3080, 3083, 3085, 3088, 3091, 3093, 3096, 3099, 3101, 3104, 3106, 3109, 3112,
    3114, 3117, 3120, 3122, 3125, 3127, 3130, 3133, 3135, 3138, 3141, 3143, 3146, 3148, 3151, 3154,
    3156, 3159, 3161, 3164, 3167, 3169, 3172, 3174, 3177, 3179, 3182, 3185, 3187, 3190, 3192, 3195,
    3197, 3200, 3203, 3205, 3208, 3210, 3213, 3215, 3218, 3220, 3223, 3225, 3228, 3231, 3233, 3236,
    3238, 3241, 3243, 3246, 3248, 3251, 3253, 3256, 3258, 3261, 3263, 3266, 3268, 3271, 3273, 3276,
    3278, 3281, 3283, 3286, 3288, 3291, 3293, 3296, 3298, 3301, 3303, 3306, 3308, 3311, 3313, 3316,
    3318, 3321, 3323, 3326, 3328, 3330, 3333, 3335, 3338, 3340, 3343, 3345, 3348, 3350, 3353, 3355,
    3357, 3360, 3362, 3365, 3367, 3370, 3372, 3374, 3377, 3379, 3382, 3384, 3387, 3389, 3391, 3394,
    3396, 3399, 3401, 3403, 3406, 3408, 3411, 3413, 3415, 3418, 3420, 3423, 3425, 3427, 3430, 3432,
    3435, 3437, 3439, 3442, 3444, 3447, 3449, 3451, 3454, 3456, 3458, 3461, 3463, 3465, 3468, 3470,
    3473, 3475, 3477, 3480, 3482, 3484, 3487, 3489, 3491, 3494, 3496, 3498, 3501, 3503, 3505, 3508,
    3510, 3512, 3515, 3517, 3519, 3522, 3524, 3526, 3529, 3531, 3533, 3536, 3538, 3540, 3543, 3545,
    3547, 3550, 3552, 3554, 3556, 3559, 3561, 3563, 3566, 3568, 3570, 3573, 3575, 3577, 3579, 3582,
    3584, 3586, 3589, 3591, 3593, 3595, 3598, 3600, 3602, 3605, 3607, 3609, 3611, 3614, 3616, 3618,
    3620, 3623, 3625, 3627, 3629, 3632, 3634, 3636, 3638, 3641, 3643, 3645, 3647, 3650, 3652, 3654,
    3656, 3659, 3661, 3663, 3665, 3668, 3670, 3672, 3674, 3677, 3679, 3681, 3683, 3685, 3688, 3690,
    3692, 3694, 3697, 3699, 3701, 3703, 3705, 3708, 3710, 3712, 3714, 3716, 3719, 3721, 3723, 3725,
    3727, 3730, 3732, 3734, 3736, 3738, 3741, 3743, 3745, 3747, 3749, 3752, 3754, 3756, 3758, 3760,
    3762, 3765, 3767, 3769, 3771, 3773, 3775, 3778, 3780, 3782, 3784, 3786, 3788, 3791, 3793, 3795,
    3797, 3799, 3801, 3804, 3806, 3808, 3810, 3812, 3814, 3816, 3819, 3821, 3823, 3825, 3827, 3829,
    3831, 3834, 3836, 3838, 3840, 3842, 3844, 3846, 3849, 3851, 3853, 3855, 3857, 3859, 3861, 3863,
    3866, 3868, 3870, 3872, 3874, 3876, 3878, 3880, 3882, 3885, 3887, 3889, 3891, 3893, 3895, 3897,
    3899, 3901, 3903, 3906, 3908, 3910, 3912, 3914, 3916, 3918, 3920, 3922, 3924, 3926, 3929, 3931,
    3933, 3935, 3937, 3939, 3941, 3943, 3945, 3947, 3949, 3951, 3954, 3956, 3958, 3960, 3962, 3964,
    3966, 3968, 3970, 3972, 3974, 3976, 3978, 3980, 3982, 3984, 3987, 3989, 3991, 3993, 3995, 3997,
    3999, 4001, 4003, 4005, 4007, 4009, 4011, 4013, 4015, 4017, 4019, 4021, 4023, 4025, 4027, 4029,
    4031, 4034, 4036, 4038, 4040, 4042, 4044, 4046, 4048, 4050, 4052, 4054, 4056, 4058, 4060, 4062,
    4064, 4066, 4068, 4070, 4072, 4074, 4076, 4078, 4080, 4082, 4084, 4086, 4088, 4090, 4092, 4094,
};
#endif
DSP_INLINE uint16 amplitude_pair(int32 r, int32 i)
{
#if PROJECTED_MAGNITUDE && !EXACT_MAGNITUDE
    /* Three approximate unit-vector projections, selected by slope.
     * Relative norm error is bounded by about 2.1% before quantization.
     * Output is still peak amplitude in ADC counts (norm / 4).
     * All FFT components are bounded far below INT32_MIN/INT32_MAX. */
    uint32 a = (uint32)(r < 0 ? -r : r);
    uint32 b = (uint32)(i < 0 ? -i : i);
    uint32 hi = a > b ? a : b;
    uint32 lo = a > b ? b : a;
    if (5u * lo <= hi) return (uint16)((hi + 2u) >> 2);
    if (3u * lo <= 2u * hi)
        return (uint16)((237u * hi + 98u * lo + 512u) >> 10);
    return (uint16)((181u * (hi + lo) + 512u) >> 10);
#else
    uint32 power = (uint32)(r * r) + (uint32)(i * i);
#if EXACT_MAGNITUDE
    return (uint16)((isqrt32(power) + 2u) >> 2);
#else
    uint32 shift = 0u;
    if (power >= 1024u) {
        shift = (23u - (uint32)__builtin_clz(power)) & ~1u;
    }
    return (uint16)((((uint32)sqrt_q7[power >> shift] << (shift >> 1)) + 256u) >> 9);
#endif
#endif
}

/* Radix-4 DIT butterfly. Four inputs already twiddle-rotated.
 * Every stage divides by four; three stages give 1/64 scaling.
 * Intermediate magnitudes are bounded by input range and normalization. */
static inline __attribute__((always_inline)) void radix4_store(
    unsigned a, unsigned b, unsigned c, unsigned d,
    int32 ar, int32 ai, int32 br, int32 bi,
    int32 cr, int32 ci, int32 dr, int32 di)
{
    int32 pr=ar+cr, pi=ai+ci, qr=ar-cr, qi=ai-ci;
    int32 sr=br+dr, si=bi+di, tr=br-dr, ti=bi-di;
    re[a]=quarter_round(pr+sr); im[a]=quarter_round(pi+si);
    re[b]=quarter_round(qr+ti); im[b]=quarter_round(qi-tr);
    re[c]=quarter_round(pr-sr); im[c]=quarter_round(pi-si);
    re[d]=quarter_round(qr-ti); im[d]=quarter_round(qi+tr);
}

static inline __attribute__((always_inline)) void rotate(
    int32 r, int32 i, unsigned k, int32 *out_r, int32 *out_i)
{
    if (k == 0u) { *out_r=r; *out_i=i; }
    else if (k == 32u) { *out_r=i; *out_i=-r; }
    else if (k == 64u) { *out_r=-r; *out_i=-i; }
#if SPECIAL_ROTATIONS
    else if (k == 16u) { *out_r=q15_round((r+i)*23170); *out_i=q15_round((i-r)*23170); }
    else if (k == 48u) { *out_r=q15_round((i-r)*23170); *out_i=q15_round(-(r+i)*23170); }
    else if (k == 80u) { *out_r=q15_round(-(r+i)*23170); *out_i=q15_round((r-i)*23170); }
#endif
    else {
        int32 c=wr[k], s=wi[k];
        *out_r=q15_round(r*c-i*s);
        *out_i=q15_round(r*s+i*c);
    }
}

static inline __attribute__((always_inline)) void radix4_group(
    unsigned a, unsigned stride, unsigned k)
{
    unsigned b=a+stride, c=b+stride, d=c+stride;
    int32 br,bi,cr,ci,dr,di;
    rotate(re[b],im[b],k,&br,&bi);
    rotate(re[c],im[c],2u*k,&cr,&ci);
    rotate(re[d],im[d],3u*k,&dr,&di);
    radix4_store(a,b,c,d,re[a],im[a],br,bi,cr,ci,dr,di);
}

static inline __attribute__((always_inline)) void rotate_general(
    int32 r, int32 i, unsigned k, int32 *out_r, int32 *out_i)
{
    int32 c=wr[k], s=wi[k];
    *out_r=q15_round(r*c-i*s);
    *out_i=q15_round(r*s+i*c);
}
static inline __attribute__((always_inline)) void radix4_final_general(unsigned a)
{
    unsigned b=a+16u, c=b+16u, d=c+16u;
    unsigned k=2u*a;
    int32 br,bi,cr,ci,dr,di;
    rotate_general(re[b],im[b],k,&br,&bi);
    rotate_general(re[c],im[c],2u*k,&cr,&ci);
    rotate_general(re[d],im[d],3u*k,&dr,&di);
    radix4_store(a,b,c,d,re[a],im[a],br,bi,cr,ci,dr,di);
}

/* Consume completed DMA bank directly into the FFT working arrays.
 * Release bank only AFTER this stage, before later FFT stages. */
DSP_INLINE uint32 adc_code(uint16 v)
{
    return ((uint32)v & 0x0FFFu) ^ ADC_RAW_XOR;
}
/* Chronological filtering, including blocks not selected for FFT.
 * Q16 state and Q15 coefficient: signed 64-bit product avoids overflow.
 * ARM GCC uses arithmetic right shifts for signed values. */
static DSP_KERNEL void filter_block(const volatile uint16 *p, uint32 alpha)
{
    unsigned n;
    int32 state = lpf_state;
    if (!lpf_initialized) {
        state = (int32)(adc_code(p[0]) << 16);
        lpf_initialized = 1u;
    }
    for (n=0u; n<N; ++n) {
        int32 x = (int32)(adc_code(p[n]) << 16);
        state += (int32)(((int64_t)(x-state)*(int32)alpha + 16384) >> 15);
        /* Encode like raw ADC data so the unchanged FFT decoder can read it. */
        filtered_samples[n] = (uint16)(((uint32)(state+32768) >> 16) ^ ADC_RAW_XOR);
    }
    lpf_state = state;
}

static DSP_KERNEL void prepare_spectrum(const volatile uint16 *p)
{
    unsigned g;
    for (g=0u; g<16u; ++g) {
        unsigned n=2u*(((g & 3u)<<2) | (g>>2));
        unsigned a=4u*g;
        int32 ar=adc_code(p[n]), ai=adc_code(p[n+1u]);
        int32 br=adc_code(p[n+32u]), bi=adc_code(p[n+33u]);
        int32 cr=adc_code(p[n+64u]), ci=adc_code(p[n+65u]);
        int32 dr=adc_code(p[n+96u]), di=adc_code(p[n+97u]);
        int32 pr=ar+cr, pi=ai+ci, qr=ar-cr, qi=ai-ci;
        int32 sr=br+dr, si=bi+di, tr=br-dr, ti=bi-di;
        re[a]=(pr+sr-8192)*2; im[a]=(pi+si-8192)*2;
        re[a+1u]=(qr+ti)*2; im[a+1u]=(qi-tr)*2;
        re[a+2u]=(pr-sr)*2; im[a+2u]=(pi-si)*2;
        re[a+3u]=(qr-ti)*2; im[a+3u]=(qi+tr)*2;
    }
}

/* Input here is 4x the old amplitude_pair input; norm / 16 gives counts.
 * max(hi, (224*hi + 132*lo)/256) approximates hypot with <3% error
 * before quantization (validated separately across angle and signal tests).
 * No intermediate half-roundings, no CLZ/table, no division. */
DSP_INLINE uint16 amplitude_scaled(int32 r, int32 i)
{
    uint32 a = (uint32)(r < 0 ? -r : r);
    uint32 b = (uint32)(i < 0 ? -i : i);
    uint32 hi = a > b ? a : b;
    uint32 lo = a > b ? b : a;
    uint32 proj = 224u*hi + 132u*lo;
    uint32 axis = hi << 8;
    if (proj < axis) proj = axis;
    return (uint16)((proj + 2048u) >> 12);
}
DSP_INLINE void reconstruct_pair(unsigned k)
{
    int32 er,ei,or_,oi,tr,ti;
    unsigned b=64u-k;
#if FAST_RECON && PROJECTED_MAGNITUDE && !EXACT_MAGNITUDE
    er=re[k]+re[b]; ei=im[k]-im[b];
    or_=im[k]+im[b]; oi=re[b]-re[k];
    tr=q15_round(or_*wr[k]-oi*wi[k]);
    ti=q15_round(or_*wi[k]+oi*wr[k]);
    amplitudes[k]=amplitude_scaled(er+tr,ei+ti);
    amplitudes[b]=amplitude_scaled(er-tr,ei-ti);
#else
    er=half_round(re[k]+re[b]); ei=half_round(im[k]-im[b]);
    or_=half_round(im[k]+im[b]); oi=half_round(re[b]-re[k]);
    tr=q15_round(or_*wr[k]-oi*wi[k]);
    ti=q15_round(or_*wi[k]+oi*wr[k]);
    amplitudes[k]=amplitude_pair(half_round(er+tr),half_round(ei+ti));
    amplitudes[b]=amplitude_pair(half_round(er-tr),half_round(ei-ti));
#endif
}
static uint32 phase2_cycles, phase3_cycles, recon_cycles;
#if REFERENCE_KERNEL
static DSP_KERNEL void compute_spectrum(void)
{
    unsigned a, k, b;
    int32 er,ei,or_,oi,tr,ti;
#if PROFILE_STAGES
    uint32 start = cycles_now(), mark;
#endif
    /* Stage 2: four 16-point groups. Constant twiddles allow GCC
     * to specialize unity, -j, and other constant rotations. */
    for (a=0u; a<64u; a+=16u) {
        radix4_group(a,4u,0u);
        radix4_group(a+1u,4u,8u);
        radix4_group(a+2u,4u,16u);
        radix4_group(a+3u,4u,24u);
    }
#if PROFILE_STAGES
    mark = cycles_now();
    phase2_cycles = mark - start;
    start = mark;
#endif
    /* Stage 3: one 64-point group. */
    radix4_group(0u,16u,0u);
    for (k=1u; k<8u; ++k) radix4_final_general(k);
    radix4_group(8u,16u,16u);
    for (k=9u; k<16u; ++k) radix4_final_general(k);

#if PROFILE_STAGES
    mark = cycles_now();
    phase3_cycles = mark - start;
    start = mark;
#endif
    /* Same one-sided amplitude convention as Stage 4b. */
    amplitudes[0]=0u;
    tr=re[0]-im[0];
    if (tr<0) tr=-tr;
    amplitudes[64]=(uint16)((tr+8)>>4);
    for (k=1u;k<32u;++k) {
        b=64u-k;
        er=half_round(re[k]+re[b]); ei=half_round(im[k]-im[b]);
        or_=half_round(im[k]+im[b]); oi=half_round(re[b]-re[k]);
        tr=q15_round(or_*wr[k]-oi*wi[k]);
        ti=q15_round(or_*wi[k]+oi*wr[k]);
        amplitudes[k]=amplitude_pair(half_round(er+tr),half_round(ei+ti));
        amplitudes[b]=amplitude_pair(half_round(er-tr),half_round(ei-ti));
    }
    amplitudes[32]=amplitude_pair(half_round(re[32]),half_round(-im[32]));
#if PROFILE_STAGES
    recon_cycles = cycles_now() - start;
#endif
}
#else
static DSP_KERNEL void compute_spectrum(void)
{
    unsigned a, k;
    int32 tr;
#if PROFILE_STAGES
    uint32 start = cycles_now(), mark;
#endif
    /* Stage 2: four 16-point groups. Constant twiddles allow GCC
     * to specialize unity, -j, and other constant rotations. */
#if UNROLL_STAGE2
    radix4_group(0u,4u,0u);
    radix4_group(1u,4u,8u);
    radix4_group(2u,4u,16u);
    radix4_group(3u,4u,24u);
    radix4_group(16u,4u,0u);
    radix4_group(17u,4u,8u);
    radix4_group(18u,4u,16u);
    radix4_group(19u,4u,24u);
    radix4_group(32u,4u,0u);
    radix4_group(33u,4u,8u);
    radix4_group(34u,4u,16u);
    radix4_group(35u,4u,24u);
    radix4_group(48u,4u,0u);
    radix4_group(49u,4u,8u);
    radix4_group(50u,4u,16u);
    radix4_group(51u,4u,24u);
#else
    for (a=0u; a<64u; a+=16u) {
        radix4_group(a,4u,0u);
        radix4_group(a+1u,4u,8u);
        radix4_group(a+2u,4u,16u);
        radix4_group(a+3u,4u,24u);
    }
#endif
#if PROFILE_STAGES
    mark = cycles_now();
    phase2_cycles = mark - start;
    start = mark;
#endif
    /* Stage 3: one 64-point group. */
#if UNROLL_FINAL
    radix4_group(0u,16u,0u);
    radix4_group(1u,16u,2u);
    radix4_group(2u,16u,4u);
    radix4_group(3u,16u,6u);
    radix4_group(4u,16u,8u);
    radix4_group(5u,16u,10u);
    radix4_group(6u,16u,12u);
    radix4_group(7u,16u,14u);
    radix4_group(8u,16u,16u);
    radix4_group(9u,16u,18u);
    radix4_group(10u,16u,20u);
    radix4_group(11u,16u,22u);
    radix4_group(12u,16u,24u);
    radix4_group(13u,16u,26u);
    radix4_group(14u,16u,28u);
    radix4_group(15u,16u,30u);
#else
    radix4_group(0u,16u,0u);
    for (k=1u; k<8u; ++k) radix4_final_general(k);
    radix4_group(8u,16u,16u);
    for (k=9u; k<16u; ++k) radix4_final_general(k);
#endif

#if PROFILE_STAGES
    mark = cycles_now();
    phase3_cycles = mark - start;
    start = mark;
#endif
    /* Same one-sided amplitude convention as Stage 4b. */
    amplitudes[0]=0u;
    tr=re[0]-im[0];
    if (tr<0) tr=-tr;
    amplitudes[64]=(uint16)((tr+8)>>4);
#if UNROLL_RECON
    reconstruct_pair(1u);
    reconstruct_pair(2u);
    reconstruct_pair(3u);
    reconstruct_pair(4u);
    reconstruct_pair(5u);
    reconstruct_pair(6u);
    reconstruct_pair(7u);
    reconstruct_pair(8u);
    reconstruct_pair(9u);
    reconstruct_pair(10u);
    reconstruct_pair(11u);
    reconstruct_pair(12u);
    reconstruct_pair(13u);
    reconstruct_pair(14u);
    reconstruct_pair(15u);
    reconstruct_pair(16u);
    reconstruct_pair(17u);
    reconstruct_pair(18u);
    reconstruct_pair(19u);
    reconstruct_pair(20u);
    reconstruct_pair(21u);
    reconstruct_pair(22u);
    reconstruct_pair(23u);
    reconstruct_pair(24u);
    reconstruct_pair(25u);
    reconstruct_pair(26u);
    reconstruct_pair(27u);
    reconstruct_pair(28u);
    reconstruct_pair(29u);
    reconstruct_pair(30u);
    reconstruct_pair(31u);
#else
    for (k=1u;k<32u;++k) reconstruct_pair(k);
#endif
#if FAST_RECON && PROJECTED_MAGNITUDE && !EXACT_MAGNITUDE
    amplitudes[32]=amplitude_scaled(2*re[32],-2*im[32]);
#else
    amplitudes[32]=amplitude_pair(half_round(re[32]),half_round(-im[32]));
#endif
#if PROFILE_STAGES
    recon_cycles = cycles_now() - start;
#endif
}
#endif

/* Binary packet: magic 4 bytes, 28 little-endian u32 values,
 * 65 little-endian u16 amplitudes, CRC-16/CCITT-FALSE (little endian).
 * CRC covers the entire header and payload. Computed incrementally during
 * FIFO servicing; no packet construction/formatting on each FFT.
 */
#include <string.h>
typedef struct {
    uint32 count, acquisition_cycles, dsp_cycles, period_cycles;
    uint32 max_dsp_cycles, input_cycles, stage2_cycles, stage3_cycles, reconstruction_cycles;
} PerfAccum;
typedef struct {
    uint32 count, acquisition_cycles, dsp_cycles, period_cycles;
    uint32 max_dsp_cycles, input_cycles, stage2_cycles, stage3_cycles, reconstruction_cycles;
    uint32 generated, published, blocks, skipped;
} PerfReport;
#define PACKET_FIELDS 28u
#define PACKET_BODY (4u+4u*PACKET_FIELDS+2u*65u)
#define PACKET_LENGTH (PACKET_BODY+2u)
static uint8 tx_packet[PACKET_LENGTH];
static uint16 tx_len, tx_pos, tx_crc;
static uint32 build_max_cycles; /* queue snapshot cost, for diagnostics */
static const uint16 crc_table[256] = {
    0x0000u, 0x1021u, 0x2042u, 0x3063u, 0x4084u, 0x50A5u, 0x60C6u, 0x70E7u,
    0x8108u, 0x9129u, 0xA14Au, 0xB16Bu, 0xC18Cu, 0xD1ADu, 0xE1CEu, 0xF1EFu,
    0x1231u, 0x0210u, 0x3273u, 0x2252u, 0x52B5u, 0x4294u, 0x72F7u, 0x62D6u,
    0x9339u, 0x8318u, 0xB37Bu, 0xA35Au, 0xD3BDu, 0xC39Cu, 0xF3FFu, 0xE3DEu,
    0x2462u, 0x3443u, 0x0420u, 0x1401u, 0x64E6u, 0x74C7u, 0x44A4u, 0x5485u,
    0xA56Au, 0xB54Bu, 0x8528u, 0x9509u, 0xE5EEu, 0xF5CFu, 0xC5ACu, 0xD58Du,
    0x3653u, 0x2672u, 0x1611u, 0x0630u, 0x76D7u, 0x66F6u, 0x5695u, 0x46B4u,
    0xB75Bu, 0xA77Au, 0x9719u, 0x8738u, 0xF7DFu, 0xE7FEu, 0xD79Du, 0xC7BCu,
    0x48C4u, 0x58E5u, 0x6886u, 0x78A7u, 0x0840u, 0x1861u, 0x2802u, 0x3823u,
    0xC9CCu, 0xD9EDu, 0xE98Eu, 0xF9AFu, 0x8948u, 0x9969u, 0xA90Au, 0xB92Bu,
    0x5AF5u, 0x4AD4u, 0x7AB7u, 0x6A96u, 0x1A71u, 0x0A50u, 0x3A33u, 0x2A12u,
    0xDBFDu, 0xCBDCu, 0xFBBFu, 0xEB9Eu, 0x9B79u, 0x8B58u, 0xBB3Bu, 0xAB1Au,
    0x6CA6u, 0x7C87u, 0x4CE4u, 0x5CC5u, 0x2C22u, 0x3C03u, 0x0C60u, 0x1C41u,
    0xEDAEu, 0xFD8Fu, 0xCDECu, 0xDDCDu, 0xAD2Au, 0xBD0Bu, 0x8D68u, 0x9D49u,
    0x7E97u, 0x6EB6u, 0x5ED5u, 0x4EF4u, 0x3E13u, 0x2E32u, 0x1E51u, 0x0E70u,
    0xFF9Fu, 0xEFBEu, 0xDFDDu, 0xCFFCu, 0xBF1Bu, 0xAF3Au, 0x9F59u, 0x8F78u,
    0x9188u, 0x81A9u, 0xB1CAu, 0xA1EBu, 0xD10Cu, 0xC12Du, 0xF14Eu, 0xE16Fu,
    0x1080u, 0x00A1u, 0x30C2u, 0x20E3u, 0x5004u, 0x4025u, 0x7046u, 0x6067u,
    0x83B9u, 0x9398u, 0xA3FBu, 0xB3DAu, 0xC33Du, 0xD31Cu, 0xE37Fu, 0xF35Eu,
    0x02B1u, 0x1290u, 0x22F3u, 0x32D2u, 0x4235u, 0x5214u, 0x6277u, 0x7256u,
    0xB5EAu, 0xA5CBu, 0x95A8u, 0x8589u, 0xF56Eu, 0xE54Fu, 0xD52Cu, 0xC50Du,
    0x34E2u, 0x24C3u, 0x14A0u, 0x0481u, 0x7466u, 0x6447u, 0x5424u, 0x4405u,
    0xA7DBu, 0xB7FAu, 0x8799u, 0x97B8u, 0xE75Fu, 0xF77Eu, 0xC71Du, 0xD73Cu,
    0x26D3u, 0x36F2u, 0x0691u, 0x16B0u, 0x6657u, 0x7676u, 0x4615u, 0x5634u,
    0xD94Cu, 0xC96Du, 0xF90Eu, 0xE92Fu, 0x99C8u, 0x89E9u, 0xB98Au, 0xA9ABu,
    0x5844u, 0x4865u, 0x7806u, 0x6827u, 0x18C0u, 0x08E1u, 0x3882u, 0x28A3u,
    0xCB7Du, 0xDB5Cu, 0xEB3Fu, 0xFB1Eu, 0x8BF9u, 0x9BD8u, 0xABBBu, 0xBB9Au,
    0x4A75u, 0x5A54u, 0x6A37u, 0x7A16u, 0x0AF1u, 0x1AD0u, 0x2AB3u, 0x3A92u,
    0xFD2Eu, 0xED0Fu, 0xDD6Cu, 0xCD4Du, 0xBDAAu, 0xAD8Bu, 0x9DE8u, 0x8DC9u,
    0x7C26u, 0x6C07u, 0x5C64u, 0x4C45u, 0x3CA2u, 0x2C83u, 0x1CE0u, 0x0CC1u,
    0xEF1Fu, 0xFF3Eu, 0xCF5Du, 0xDF7Cu, 0xAF9Bu, 0xBFBAu, 0x8FD9u, 0x9FF8u,
    0x6E17u, 0x7E36u, 0x4E55u, 0x5E74u, 0x2E93u, 0x3EB2u, 0x0ED1u, 0x1EF0u,
};
DSP_INLINE void write32(uint8 *p, uint32 x)
{
    p[0]=(uint8)x; p[1]=(uint8)(x>>8); p[2]=(uint8)(x>>16); p[3]=(uint8)(x>>24);
}
static void uart_service(void)
{
    uint8 budget=4u;
    while (tx_pos < tx_len && budget-- != 0u) {
        uint8 v;
        if ((UART_1_ReadTxStatus() & UART_1_TX_STS_FIFO_FULL) != 0u) return;
        if (tx_pos < PACKET_BODY) {
            v=tx_packet[tx_pos];
            tx_crc=(uint16)((tx_crc<<8)^crc_table[((tx_crc>>8)^v)&255u]);
        } else if (tx_pos == PACKET_BODY) v=(uint8)tx_crc;
        else v=(uint8)(tx_crc>>8);
        UART_1_WriteTxData(v);
        ++tx_pos;
    }
}
/* ASCII RX: !CFG,id,mode,stride,cutoff_hz,alpha_q15\n
 * The '!' marker resets framing even after a truncated command. No blocking
 * reads, dynamic allocation or floating point. The next binary frame echoes
 * the command ID, result, and actual active settings. */
static char rx_line[48];
static uint8 rx_length, rx_active;
static uint8 parse_number(const char **p, uint32 *out, char separator)
{
    uint32 value=0u;
    const char *q=*p;
    if (*q<'0' || *q>'9') return 0u;
    while (*q>='0' && *q<='9') {
        uint32 digit=(uint32)(*q++-'0');
        if (value>429496729u || (value==429496729u && digit>5u)) return 0u;
        value=value*10u+digit;
    }
    if (*q!=separator) return 0u;
    *out=value; *p=q+(separator!=0);
    return 1u;
}
static void parse_command(void)
{
    const char *p=rx_line;
    StreamConfig c={0u,0u,0u,0u,0u};
    uint8 ok;
    if (strncmp(p,"CFG,",4u)!=0) return;
    p+=4;
    if (!parse_number(&p,&c.id,',')) return;
    ok=(uint8)(parse_number(&p,&c.mode,',') &&
               parse_number(&p,&c.stride,',') &&
               parse_number(&p,&c.cutoff,',') &&
               parse_number(&p,&c.alpha,0));
    if (ok) {
        ok=(uint8)(c.id!=0u && c.mode<=TX_MODE_ALL &&
            ((c.mode==TX_MODE_DECIMATE && c.stride>=2u && c.stride<=MAX_TX_STRIDE) ||
             (c.mode!=TX_MODE_DECIMATE && c.stride==1u)) &&
            ((c.cutoff==0u && c.alpha==0u) ||
             (c.cutoff>0u && c.cutoff<FS/2u && c.alpha>=1u && c.alpha<=27146u)));
    }
    requested=c; command_valid=ok; command_pending=1u;
}
static void rx_service(void)
{
    uint8 budget=4u;
    while (budget-- != 0u) {
        uint8 ch=UART_1_GetChar(); /* ASCII commands only; 0=no character */
        if (!ch) return;
        if (ch=='!') { rx_length=0u; rx_active=1u; }
        else if (rx_active && ch=='\n') {
            rx_line[rx_length]=0; rx_active=0u;
            parse_command();
        } else if (rx_active && ch!='\r') {
            if (rx_length<sizeof(rx_line)-1u) rx_line[rx_length++]=(char)ch;
            else rx_active=0u;
        }
    }
}

/* Strict modes: an FFT whose transmission is due needs an empty TX slot. */
DSP_INLINE uint8 stream_due(void)
{
    return (uint8)(force_publish || active.mode==TX_MODE_ALL ||
                   (active.mode==TX_MODE_DECIMATE && until_publish==1u));
}
DSP_INLINE uint8 stream_can_compute(uint8 due)
{
    return (uint8)(!due || tx_pos==tx_len);
}
DSP_INLINE void stream_advance(uint8 sent)
{
    if (sent) {
        ++mode_published; force_publish=0u; until_publish=active.stride;
    } else if (active.mode==TX_MODE_DECIMATE && until_publish>1u) {
        --until_publish;
    }
}

static uint8 queue_frame(uint32 sequence, const PerfReport *r, uint32 generated)
{
    uint32 fields[PACKET_FIELDS];
    uint32 i, start=cycles_now();
    if (tx_pos != tx_len) return 0u;
    fields[0]=FS; fields[1]=CPU_HZ; fields[2]=sequence;
    fields[3]=KEEP_BLOCKS; fields[4]=CYCLE_BLOCKS;
    fields[5]=r->count; fields[6]=r->acquisition_cycles;
    fields[7]=r->dsp_cycles; fields[8]=r->period_cycles;
    fields[9]=r->max_dsp_cycles; fields[10]=r->input_cycles;
    fields[11]=r->stage2_cycles; fields[12]=r->stage3_cycles;
    fields[13]=r->reconstruction_cycles; fields[14]=generated;
    fields[15]=sequence+1u; fields[16]=dma_completed; fields[17]=dma_skipped;
    fields[18]=0u; /* overrun count: fatal on any unexpected overrun */
    fields[19]=PROFILE_STAGES;
    fields[20]=active.mode; fields[21]=active.stride;
    fields[22]=active.cutoff; fields[23]=active.alpha;
    fields[24]=ack_id; fields[25]=ack_result;
    fields[26]=mode_generated; fields[27]=mode_published+1u;
    tx_packet[0]=0xA5u; tx_packet[1]=0x5Au; tx_packet[2]=0xF1u; tx_packet[3]=0x12u;
    /* Target is little-endian Cortex-M3. Use memcpy for bounded snapshot. */
    memcpy(tx_packet+4u, fields, sizeof(fields));
    memcpy(tx_packet+4u+sizeof(fields), amplitudes, sizeof(amplitudes));
    tx_crc=0xFFFFu; tx_pos=0u; tx_len=PACKET_LENGTH;
    i=cycles_now()-start;
    if (i>build_max_cycles) build_max_cycles=i;
    return 1u;
}

/* Halt on suspicious timing or buffer ownership instead of counting
 * corrupt blocks. Finish any outstanding packet before reporting error. */
static void fatal_dma(uint8 code, uint32 generated)
{
    char error[320];
    ADC_SAR_1_StopConvert();
    isr_DMA_Disable();
    (void)CyDmaChDisable(dma_chan);
    /* Finish a committed binary packet before ASCII fault messages. */
    while (tx_pos < tx_len)
        uart_service();
    sprintf(error, "ERROR,DMA_FAULT=%u,GEN=%lu,BLOCKS=%lu,COPIED=%lu,"
            "COPY_AGE_US=%lu,COPY_LIMIT_US=%lu,BLOCK_US=%lu,BUILD_MAX_US=%lu,LAST_DSP_US=%lu,MAX_DSP_US=%lu,COPY_US=%lu,SKIPPED=%lu\r\n",
            (unsigned)code, (unsigned long)generated,
            (unsigned long)dma_completed, (unsigned long)dma_copied,
            (unsigned long)average_us(fault_copy_age_cycles, 1u),
            (unsigned long)average_us(expected_block_cycles - timing_tolerance, 1u),
            (unsigned long)average_us(dma_interval, 1u),
            (unsigned long)average_us(build_max_cycles, 1u),
            (unsigned long)average_us(last_dsp_cycles, 1u),
            (unsigned long)average_us(max_dsp_cycles_run, 1u),
            (unsigned long)average_us(last_copy_cycles, 1u),
            (unsigned long)dma_skipped);
    for (;;)
    {
        UART_1_PutString(error);
        CyDelay(1000u);
    }
}

int main(void)
{
    uint8 interrupt_state;
    uint32 t0, t1, t2, block_tick, block_interval, seq;
    uint32 last_complete = 0;
    uint8 have_previous = 0;
    uint8 do_fft, due, config_changed;
    uint32 report_start;
    uint32 last_publish;
    uint32 generated = 0;
    uint32 published = 0;
    PerfAccum perf = {0};
    PerfReport report = {0};
    char startup[220];
    uint16 bank;

    CyGlobalIntEnable;
    UART_1_Start();
    WaveDAC8_1_Start();
    ADC_SAR_1_Start();
    /* ADC's internal IRQ must be disabled in DWR; no per-sample CPU ISR. */
    cycle_counter_init();
    t0 = cycles_now();
    CyDelay(10);
    t1 = cycles_now();
    sprintf(startup, "CPU_HZ=%lu,TEST_CYCLES=%lu\r\n",
            (unsigned long)CPU_HZ, (unsigned long)(t1 - t0));
    UART_1_PutString(startup);
    if (t1 == t0)
    {
        UART_1_PutString("ERROR: DWT counter not running\r\n");
        for (;;) { }
    }
    expected_block_cycles = (uint32)(((uint64_t)CPU_HZ * N) / FS);
    /* Conservative guard: leave 1/4 of a block before buffer reuse.
     * Timing check detects gross lost/extra requests, not every sample error. */
    timing_tolerance = expected_block_cycles / 4u;
    UART_1_PutString("FFT Analyzer: stage 12 LPF and streaming modes (binary v12)\r\n");
    sprintf(startup, "FS=%lu,KEEP=%lu,CYCLE=%lu\r\n", (unsigned long)FS,
            (unsigned long)KEEP_BLOCKS, (unsigned long)CYCLE_BLOCKS);
    UART_1_PutString(startup);
    sprintf(startup, "DSP_RAM=%u,PROJECTED=%u,EXACT=%u,PREP=0x%08lX,FFT=0x%08lX\r\n",
            (unsigned)DSP_RAM_CODE, (unsigned)PROJECTED_MAGNITUDE,
            (unsigned)EXACT_MAGNITUDE,
            (unsigned long)(uintptr_t)&prepare_spectrum,
            (unsigned long)(uintptr_t)&compute_spectrum);
    UART_1_PutString(startup);
    sprintf(startup, "TWIDDLE_R=0x%08lX,TWIDDLE_I=0x%08lX,PROFILE=%u,UNROLL=%u/%u/%u,FAST_RECON=%u\r\n",
        (unsigned long)(uintptr_t)wr, (unsigned long)(uintptr_t)wi,
        (unsigned)PROFILE_STAGES, (unsigned)UNROLL_STAGE2, (unsigned)UNROLL_FINAL, (unsigned)UNROLL_RECON, (unsigned)FAST_RECON);
    UART_1_PutString(startup);
    sprintf(startup, "REFERENCE_KERNEL=%u,SPECIAL_ROTATIONS=%u,SRAM_TWIDDLES=%u\r\n",
            (unsigned)REFERENCE_KERNEL, (unsigned)SPECIAL_ROTATIONS, (unsigned)SRAM_TWIDDLES);
    UART_1_PutString(startup);
    /* Linker-placement guard: on this 64 KiB SRAM PSoC, do not silently
     * benchmark a flash function while claiming the SRAM experiment. */
#if DSP_RAM_CODE && (defined(__arm__) || defined(__thumb__))
    if ((uintptr_t)&prepare_spectrum < 0x1FFF8000u ||
        (uintptr_t)&prepare_spectrum >= 0x20008000u ||
        (uintptr_t)&compute_spectrum < 0x1FFF8000u ||
        (uintptr_t)&compute_spectrum >= 0x20008000u ||
        (uintptr_t)&filter_block < 0x1FFF8000u ||
        (uintptr_t)&filter_block >= 0x20008000u)
    {
        UART_1_PutString("ERROR: DSP kernels not in SRAM; check map or set DSP_RAM_CODE=0\r\n");
        for (;;) { }
    }
#endif
#if SRAM_TWIDDLES && (defined(__arm__) || defined(__thumb__))
    if ((uintptr_t)wr < 0x1FFF8000u || (uintptr_t)wr >= 0x20008000u ||
        (uintptr_t)wi < 0x1FFF8000u || (uintptr_t)wi >= 0x20008000u) {
        UART_1_PutString("ERROR: twiddle tables not in SRAM; check map or set SRAM_TWIDDLES=0\r\n");
        for (;;) { }
    }
#endif
    isr_DMA_StartEx(DMA_DONE_ISR);
    isr_DMA_ClearPending();
    if (!dma_init())
    {
        UART_1_PutString("ERROR: DMA initialization failed\r\n");
        for (;;) { }
    }
    dma_last_tick = cycles_now();
    last_publish = dma_last_tick - (uint32)(CPU_HZ / DISPLAY_HZ);
    report_start = dma_last_tick;
    ADC_SAR_1_StartConvert();

    for (;;)
    {
        /* DMA runs continuously; idle CPU time is used to drain UART. */
        while (dma_selected == dma_copied && dma_fault == 0u)
        {
            if ((uint32)(cycles_now() - dma_last_tick) > (dma_started ? 2u*expected_block_cycles : (uint32)(CPU_HZ / 100u)))
            {
                /* Avoid a false timeout if a completion just arrived. */
                interrupt_state = CyEnterCriticalSection();
                if (dma_selected == dma_copied &&
                    (uint32)(cycles_now() - dma_last_tick) > (dma_started ? 2u*expected_block_cycles : (uint32)(CPU_HZ / 100u)))
                    dma_fault = 3u;
                CyExitCriticalSection(interrupt_state);
            }
            /* Recheck the completion flag before every small work unit. */
            if (dma_selected == dma_copied && dma_fault == 0u) {
                uart_service();
                if (dma_selected == dma_copied) rx_service();
            }
        }
        if (dma_fault != 0u) fatal_dma(dma_fault, generated);

        interrupt_state = CyEnterCriticalSection();
        seq = dma_selected;
        block_tick = dma_selected_tick;
        block_interval = dma_selected_interval;
        CyExitCriticalSection(interrupt_state);
        bank = (uint16)((seq - 1u) & 1u);
        /* Apply complete commands only at the next block boundary. */
        config_changed=0u;
        if (command_pending) {
            ack_id=requested.id; ack_result=command_valid?0u:1u;
            if (command_valid) {
                if (!active.alpha || !requested.alpha) lpf_initialized=0u;
                active=requested;
                mode_generated=mode_published=0u;
                until_publish=1u;
                config_changed=1u;
            }
            force_publish=1u; /* acknowledgement rides on next spectrum */
            command_pending=0u;
        }
        /* In strict streaming modes, never generate a due spectrum until
         * its packet has a free slot. Skip acquisition blocks instead.
         * All blocks still pass through the LPF to preserve its state. */
        due=stream_due();
        do_fft=stream_can_compute(due);
        t0=cycles_now();
        if (active.alpha) {
            filter_block(dma_samples[bank],active.alpha);
            if (do_fft) prepare_spectrum(filtered_samples);
        } else if (do_fft) prepare_spectrum(dma_samples[bank]);

        interrupt_state = CyEnterCriticalSection();
        last_copy_cycles = cycles_now() - t0;
        fault_copy_age_cycles = cycles_now() - block_tick;
        if (dma_fault == 0u && dma_completed == seq &&
            fault_copy_age_cycles < expected_block_cycles - timing_tolerance)
            dma_copied = seq;
        else if (dma_fault == 0u)
            dma_fault = 4u; /* late/unsafe copy: do not process */
        CyExitCriticalSection(interrupt_state);
        if (dma_fault != 0u) fatal_dma(dma_fault, generated);

        if (config_changed) {
            perf=(PerfAccum){0}; report=(PerfReport){0};
            have_previous=0u; report_start=cycles_now();
            last_publish=report_start-(uint32)(CPU_HZ/DISPLAY_HZ);
        }
        if (!do_fft) {
            ++dma_skipped; /* intentional bandwidth pacing; not an overrun */
            continue;
        }
        t1 = t0; /* total DSP includes LPF (if enabled) and fused input */
        compute_spectrum();
        t2 = cycles_now();
        last_dsp_cycles = t2 - t1;
        if (last_dsp_cycles > max_dsp_cycles_run) max_dsp_cycles_run = last_dsp_cycles;
        if (dma_fault != 0u) fatal_dma(dma_fault, generated);
        ++generated;
        ++mode_generated;
        (void)t0; /* available for copy timing in later revisions */

        /* ACQ_US now measures DMA completion-to-completion interval,
         * not CPU time blocked on acquisition. DSP timing includes any
         * interrupt preemption during the measured FFT region. */
        if (have_previous)
        {
            uint32 dsp_cycles = t2 - t1;
            perf.acquisition_cycles += block_interval;
            perf.dsp_cycles += dsp_cycles;
            perf.period_cycles += (uint32)(t2 - last_complete);
#if PROFILE_STAGES
            perf.input_cycles += last_copy_cycles;
            perf.stage2_cycles += phase2_cycles;
            perf.stage3_cycles += phase3_cycles;
            perf.reconstruction_cycles += recon_cycles;
#endif
            if (dsp_cycles > perf.max_dsp_cycles)
                perf.max_dsp_cycles = dsp_cycles;
            ++perf.count;
        }
        last_complete = t2;
        have_previous = 1u;

        /* Time-bounded reporting works at both ~3906 FFT/s and ~46 FFT/s. */
        if (perf.count && (uint32)(t2-report_start)>=CPU_HZ) {
            report.count=perf.count;
            report.acquisition_cycles=perf.acquisition_cycles;
            report.dsp_cycles=perf.dsp_cycles;
            report.period_cycles=perf.period_cycles;
            report.max_dsp_cycles=perf.max_dsp_cycles;
            report.input_cycles=perf.input_cycles;
            report.stage2_cycles=perf.stage2_cycles;
            report.stage3_cycles=perf.stage3_cycles;
            report.reconstruction_cycles=perf.reconstruction_cycles;
            perf=(PerfAccum){0}; report_start=t2;
        }
        if (due || (active.mode==TX_MODE_PREVIEW && tx_pos==tx_len &&
            (uint32)(t2-last_publish)>=(uint32)(CPU_HZ/DISPLAY_HZ))) {
            /* A due FFT is never discarded because UART was busy. */
            if (!queue_frame(published,&report,generated)) fatal_dma(5u,generated);
            ++published; stream_advance(1u);
            last_publish=t2;
        } else {
            stream_advance(0u);
        }
    }
}
