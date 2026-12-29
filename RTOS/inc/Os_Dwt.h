/*
 * Os_Dwt.h
 *
 * Portable ARM Cortex-M3/M4 DWT Cycle Counter helper for target verification
 * without a logic analyzer (tick period, tick jitter, and context-switch time).
 */

#ifndef INC_OS_DWT_H_
#define INC_OS_DWT_H_

#include "Std_Types.h"
#include "Cortexmx_OsPorting.h"

#define OS_COREDEBUG_DEMCR      (*((volatile uint32 *)0xE000EDFCUL))
#define OS_DWT_CTRL             (*((volatile uint32 *)0xE0001000UL))
#define OS_DWT_CYCCNT           (*((volatile uint32 *)0xE0001004UL))

#define OS_DEMCR_TRCENA_MSK     (1UL << 24UL)
#define OS_DWT_CTRL_CYCCNTENA   (1UL << 0UL)

typedef struct
{
    uint32 last_cycle;
    uint32 last_delta;
    uint32 min_delta;
    uint32 max_delta;
    uint32 sample_count;
} Os_DwtStats_t;

static inline void Os_DwtInit(void)
{
    OS_COREDEBUG_DEMCR |= OS_DEMCR_TRCENA_MSK;
    OS_DWT_CYCCNT = 0UL;
    OS_DWT_CTRL |= OS_DWT_CTRL_CYCCNTENA;
}

static inline uint32 Os_DwtRead(void)
{
    return OS_DWT_CYCCNT;
}

static inline void Os_DwtResetStats(Os_DwtStats_t *stats)
{
    if (stats != NULL_PTR)
    {
        stats->last_cycle   = Os_DwtRead();
        stats->last_delta   = 0UL;
        stats->min_delta    = 0xFFFFFFFFUL;
        stats->max_delta    = 0UL;
        stats->sample_count = 0UL;
    }
}

static inline void Os_DwtRecordSample(Os_DwtStats_t *stats)
{
    uint32 now;
    uint32 delta;

    if (stats == NULL_PTR)
    {
        return;
    }

    now = Os_DwtRead();
    delta = now - stats->last_cycle;  /* unsigned wrap-safe */
    stats->last_cycle = now;
    stats->last_delta = delta;

    if (delta < stats->min_delta)
    {
        stats->min_delta = delta;
    }
    if (delta > stats->max_delta)
    {
        stats->max_delta = delta;
    }
    stats->sample_count++;
}

static inline uint32 Os_DwtCyclesToUs(uint32 cycles)
{
    return cycles / (OS_CPU_CLOCK_HZ / 1000000UL);
}

#endif /* INC_OS_DWT_H_ */
