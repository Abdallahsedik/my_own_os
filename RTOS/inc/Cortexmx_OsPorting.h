/*
 * Cortexmx_OsPorting.h
 *
 *  Created on: Sep 27, 2026
 *      Author: pc
 */

#ifndef INC_CORTEXMX_OSPORTING_H_
#define INC_CORTEXMX_OSPORTING_H_

#include "Std_Types.h"
#include "Reg_eSys_Systick.h"
#include "Systick.h"

/*
 * Target CPU core selection for portability (override via compiler -D flag or here):
 *   OS_CORE_CM3 : ARM Cortex-M3 (e.g. STM32F103, default 8 MHz HSI)
 *   OS_CORE_CM4 : ARM Cortex-M4 (e.g. STM32F401CCU6, default 16 MHz HSI, optional FPU)
 */
#define OS_CORE_CM3                 (3U)
#define OS_CORE_CM4                 (4U)

#ifndef OS_TARGET_CORE
#define OS_TARGET_CORE              OS_CORE_CM4
#endif

#ifndef OS_CPU_CLOCK_HZ
#if (OS_TARGET_CORE == OS_CORE_CM4)
#define OS_CPU_CLOCK_HZ             (16000000UL)  /* STM32F401CCU6 default HSI */
#else
#define OS_CPU_CLOCK_HZ             (8000000UL)   /* STM32F103 default HSI */
#endif
#endif

#ifndef OS_TICK_RATE_HZ
#define OS_TICK_RATE_HZ             (1000UL)      /* 1 ms OS tick */
#endif

#ifndef OS_NVIC_PRIO_BITS
#define OS_NVIC_PRIO_BITS           (4UL)
#endif

/* Mask value written to BASEPRI to block all configurable interrupts below SVCall (prio 0) */
#define OS_BASEPRI_MASK_ALL         ((1UL << (8UL - OS_NVIC_PRIO_BITS)) & 0xFFUL)
/* Mask value written to BASEPRI to block OS tick / PendSV (lowest priority) */
#define OS_BASEPRI_MASK_OS          ((((1UL << OS_NVIC_PRIO_BITS) - 1UL) << (8UL - OS_NVIC_PRIO_BITS)) & 0xFFUL)

#if (OS_TARGET_CORE == OS_CORE_CM4) && defined(__VFP_FP__) && !defined(__SOFTFP__)
#define OS_HAS_FPU                  (1U)
#else
#define OS_HAS_FPU                  (0U)
#endif

/* Cortex-M4 FPU CPACR register (only used when OS_HAS_FPU == 1U) */
#define OS_SCB_CPACR_ADDR           (0xE000ED88UL)
#define OS_SCB_CPACR                (*((volatile uint32 *)OS_SCB_CPACR_ADDR))
#define OS_SCB_CPACR_FPU_FULL       (0x00F00000UL)

/* Fault type identifiers captured into g_os_fault_info */
#define OS_FAULT_NONE               (0UL)
#define OS_FAULT_HARD               (1UL)
#define OS_FAULT_MEMMANAGE          (2UL)
#define OS_FAULT_BUS                (3UL)
#define OS_FAULT_USAGE              (4UL)
#define OS_FAULT_STACK_OVERFLOW     (5UL)

typedef struct
{
    uint32 active;
    uint32 fault_type;
    uint32 cfsr;
    uint32 hfsr;
    uint32 mmfar;
    uint32 bfar;
    uint32 stacked_r0;
    uint32 stacked_pc;
    uint32 stacked_lr;
    uint32 stacked_xpsr;
    uint32 psp;
    uint32 msp;
    uint32 exc_return;
} OS_FaultInfo_t;

extern volatile OS_FaultInfo_t g_os_fault_info;

extern uint32 _estack;
extern uint32 _end;  /* _end == _eheap */

#ifndef RESERVED_HEAP_STACK
#define RESERVED_HEAP_STACK         (0x200UL + 0x400UL)  /* _Min_Heap_Size + _Min_Stack_Size */
#endif

#ifndef MainStackSize
#define MainStackSize               (3072UL)
#endif

/* Portable Cortex-M3/M4 intrinsic helpers (no vendor device header required) */
static inline uint32 OS_GetIPSR(void)
{
    uint32 result;
    __asm volatile("mrs %0, ipsr" : "=r"(result) :: "memory");
    return result;
}

static inline void OS_DisableIRQ(void)
{
    __asm volatile("cpsid i" ::: "memory");
}

static inline void OS_EnableIRQ(void)
{
    __asm volatile("cpsie i" ::: "memory");
}

static inline uint32 OS_GetBASEPRI(void)
{
    uint32 result;
    __asm volatile("mrs %0, basepri" : "=r"(result) :: "memory");
    return result;
}

static inline void OS_SetBASEPRI(uint32 prio)
{
    __asm volatile("msr basepri, %0 \n\t"
                   "isb             \n\t"
                   :
                   : "r"(prio)
                   : "memory");
}

/* PRIMASK save/restore critical section helpers (safe for nested calls in privileged mode) */
static inline uint32 OS_EnterCritical(void)
{
    uint32 primask;
    __asm volatile("mrs %0, primask \n\t"
                   "cpsid i         \n\t"
                   : "=r"(primask)
                   :
                   : "memory");
    return primask;
}

static inline void OS_ExitCritical(uint32 primask)
{
    __asm volatile("msr primask, %0 \n\t"
                   :
                   : "r"(primask)
                   : "memory");
}

#define OS_SET_PSP(add)       __asm volatile("msr psp, %0 \n\t" :: "r"(add) : "memory")
#define OS_GET_PSP(add)       __asm volatile("mrs %0, psp \n\t" : "=r"(add) :: "memory")

void OS_FaultCapture(const uint32 *frame, uint32 exc_return, uint32 fault_type);
void OS_LaunchFirstTask(uint32 *first_psp, os_addr_t msp_top);
void trigger_OS_PendSV(void);
void HW_Init(void);
void Start_Ticker(void);
void Stop_Ticker(void);

/* Cortex-M exception handler prototypes (MISRA Rule 8.4 / -Wmissing-prototypes) */
void HardFault_Handler(void);
void MemManage_Handler(void);
void BusFault_Handler(void);
void UsageFault_Handler(void);
void SysTick_Handler(void);
void SVC_Handler(void);
void PendSV_Handler(void);

#endif /* INC_CORTEXMX_OSPORTING_H_ */
