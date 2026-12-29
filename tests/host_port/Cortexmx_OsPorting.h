/*
 * Host unit-test stub for Cortexmx_OsPorting.h
 * Allows compiling and linking the REAL RTOS code (OS.c, Scheduler.c, MyRtos_FIFO.c)
 * on x86/x86_64 host with gcc, ASan/UBSan, and gcov.
 */

#ifndef INC_CORTEXMX_OSPORTING_H_
#define INC_CORTEXMX_OSPORTING_H_

#include <stdint.h>
#include "Std_Types.h"

#define __HOST_TEST__               (1)

#define OS_CORE_CM3                 (3U)
#define OS_CORE_CM4                 (4U)
#define OS_TARGET_CORE              OS_CORE_CM4
#define OS_CPU_CLOCK_HZ             (16000000UL)
#define OS_TICK_RATE_HZ             (1000UL)
#define OS_NVIC_PRIO_BITS           (4UL)
#define OS_HAS_FPU                  (0U)

#define OS_BASEPRI_MASK_ALL         ((1UL << (8UL - OS_NVIC_PRIO_BITS)) & 0xFFUL)
#define OS_BASEPRI_MASK_OS          ((((1UL << OS_NVIC_PRIO_BITS) - 1UL) << (8UL - OS_NVIC_PRIO_BITS)) & 0xFFUL)

#define RESERVED_HEAP_STACK         (0x600UL)
#define MainStackSize               (3072UL)

/* Fake host stack memory (provided by test_os.c) */
extern uint8_t  Host_RAM[];
extern uint32_t Host_IPSR;
extern uint32_t Host_BASEPRI;
extern uint32_t Host_PendSV_Count;
extern uint32_t Host_DisableIRQ_Count;
extern uint32_t Host_CriticalDepth;
extern uint32_t Host_LastErrorHook;
extern uint32_t Host_ErrorHook_Count;

/* Linker symbol substitutes for Scheduler.c stack checks */
extern uint32 _estack;
extern uint32 _end;

static inline uint32 OS_GetIPSR(void)
{
    return Host_IPSR;
}

static inline void OS_DisableIRQ(void)
{
    Host_DisableIRQ_Count++;
}

static inline void OS_EnableIRQ(void)
{
}

static inline uint32 OS_GetBASEPRI(void)
{
    return Host_BASEPRI;
}

static inline void OS_SetBASEPRI(uint32 prio)
{
    Host_BASEPRI = prio;
}

static inline uint32 OS_EnterCritical(void)
{
    Host_CriticalDepth++;
    return Host_CriticalDepth;
}

static inline void OS_ExitCritical(uint32 primask)
{
    (void)primask;
    if (Host_CriticalDepth > 0UL)
    {
        Host_CriticalDepth--;
    }
}

#define OS_SET_PSP(add)             ((void)(add))
#define OS_GET_PSP(add)             ((add) = 0UL)

void OS_LaunchFirstTask(uint32 *first_psp, os_addr_t msp_top);
void trigger_OS_PendSV(void);
void HW_Init(void);
void Start_Ticker(void);
void Stop_Ticker(void);

#endif /* INC_CORTEXMX_OSPORTING_H_ */
