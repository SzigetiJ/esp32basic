/*
 * Copyright 2026 SZIGETI János
 *
 * This file is part of Bilis ESP32 Basic, which is released under GNU General Public License.version 3.
 * See LICENSE or <https://www.gnu.org/licenses/> for full license details.
 */
#ifndef DEFINES_H
#define DEFINES_H

#ifdef __cplusplus
extern "C" {
#endif

  // TIMINGS
  // const -- do not change this value
#define APB_PLL_FREQ_MHZ  80U
#define XTL_CLK_FREQ_MHZ  40U

  // variables
#ifndef CPU_CLK_SOURCE
#define CPU_CLK_SOURCE 0  // 0: XTL, 1: PLL
#endif

#ifndef XTL_CLK_DIVISOR
#define XTL_CLK_DIVISOR 10
#endif

#define TIMG0T0_FREQ_MHZ    1U
#define START_APP_CPU       0U
#define SCHEDULE_FREQ_HZ    100U                  // 100 Hz

  // derived invariants
#if (CPU_CLK_SOURCE == 0) // XTL_
#define APB_FREQ_HZ         (XTL_CLK_FREQ_MHZ * 1000000 / XTL_CLK_DIVISOR)
#else // PLL
#define APB_FREQ_HZ         (APB_PLL_FREQ_MHZ * 1000000U)
#endif

#define TIMG0T0_DIVISOR      (APB_FREQ_HZ / (TIMG0T0_FREQ_MHZ * 1000000))
#define TIMG0T0_FREQ_REAL_HZ (APB_FREQ_HZ / TIMG0T0_DIVISOR)
#define TICKS_PER_SEC       (TIMG0T0_FREQ_REAL_HZ)
#define TICKS_PER_MS        (TIMG0T0_FREQ_REAL_HZ / 1000)
#define TICKS_PER_US        (TIMG0T0_FREQ_REAL_HZ / 1000000)
#define NS_PER_TICKS        (1000000000 / (TIMG0T0_FREQ_REAL_HZ))

#define TICKS2NS(X)         ((X) * (NS_PER_TICKS))
#define TICKS2US(X)         ((X) / (TICKS_PER_US))
#define TICKS2MS(X)         ((X) / (TICKS_PER_MS))
#define MS2TICKS(X)         ((X) * (TICKS_PER_MS))
#define HZ2APBTICKS(X)      ((APB_FREQ_HZ) / (X))

#ifdef __cplusplus
}
#endif

#endif /* DEFINES_H */

