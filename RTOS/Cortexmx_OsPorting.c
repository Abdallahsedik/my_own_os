/*
 * Cortexmx_OsPorting.c
 *
 *  Created on: Sep 27, 2026
 *      Author: pc
 */

#include "Cortexmx_OsPorting.h"
#include "Scheduler.h"

uint8 Systick_LED = 1U;

static void OS_SetSystemHandlerPriority(uint32 reg_shift, uint32 prio, boolean is_shpr2)
{
    uint32 prio_byte = (prio << (8UL - OS_NVIC_PRIO_BITS)) & 0xFFUL;

    if (is_shpr2 == TRUE)
    {
        OS_SCB_REG->SHPR2 = (OS_SCB_REG->SHPR2 & ~(0xFFUL << reg_shift)) |
                            (prio_byte << reg_shift);
    }
    else
    {
        OS_SCB_REG->SHPR3 = (OS_SCB_REG->SHPR3 & ~(0xFFUL << reg_shift)) |
                            (prio_byte << reg_shift);
    }
}

void HardFault_Handler(void)
{
    for (;;)
    {
        /* fault trap */
    }
}

void MemManage_Handler(void)
{
    for (;;)
    {
        /* fault trap */
    }
}

void BusFault_Handler(void)
{
    for (;;)
    {
        /* fault trap */
    }
}

void UsageFault_Handler(void)
{
    for (;;)
    {
        /* fault trap */
    }
}

void SysTick_Handler(void)
{
    uint32 current_psp = 0UL;

    Systick_LED ^= 1U;
    if ((OS_Control.OSmodeID == OsRunning) && (OS_Control.CurrentTask != NULL_PTR))
    {
        /* Read live PSP (not stale saved Current_PSP) and verify stack canary */
        OS_GET_PSP(current_psp);
        if ((current_psp <= OS_Control.CurrentTask->_E_PSP_Task) ||
            (*(const uint32 *)OS_Control.CurrentTask->_E_PSP_Task != OS_STACK_CANARY))
        {
            MyRTOS_StackOverflowHook(OS_Control.CurrentTask);
        }
    }

    /* Update delayed tasks, system counter, alarms, schedule tables, and reschedule */
    MYRTOS_Update_TasksWaitingTime();
}

__attribute__((naked)) void SVC_Handler(void)
{
    __asm volatile(
        "tst   lr, #4      \n\t"
        "ite   eq          \n\t"
        "mrseq r0, msp     \n\t"
        "mrsne r0, psp     \n\t"
        "b     OS_SVC      \n\t"
    );
}

/*
 * Launch the very first task by exception return from SVC (Handler mode).
 * r0 = first task's initial PSP (pointing to saved r4-r11)
 * r1 = top of MSP to reclaim Start_OS's call frame
 * Portable across Cortex-M3 and Cortex-M4/M4F.
 */
__attribute__((naked)) void OS_LaunchFirstTask(uint32 *first_psp, uint32 msp_top)
{
    (void)first_psp;
    (void)msp_top;
    __asm volatile(
        "ldmia r0!, {r4-r11}     \n\t"
        "msr   psp, r0           \n\t"
        "msr   msp, r1           \n\t"
        "movs  r0, #0x03         \n\t"  /* CONTROL: nPRIV=1 (unprivileged), SPSEL=1 (PSP) */
        "msr   control, r0       \n\t"
        "isb                     \n\t"
        "ldr   lr, =0xFFFFFFFD   \n\t"  /* EXC_RETURN: Thread mode, PSP, basic frame */
        "bx    lr                \n\t"
    );
}

void HW_Init(void)
{
    uint32 max_prio = (1UL << OS_NVIC_PRIO_BITS) - 1UL;

#if (OS_HAS_FPU == 1U)
    /* Enable full access to CP10 and CP11 (hardware FPU on Cortex-M4F) */
    OS_SCB_CPACR |= OS_SCB_CPACR_FPU_FULL;
#endif

    /* PendSV lowest priority; SVCall one level higher so SVC finishes before switch */
    OS_SetSystemHandlerPriority(OS_SCB_SHPR3_PENDSV_POS, max_prio, FALSE);
    if (max_prio > 0UL)
    {
        OS_SetSystemHandlerPriority(OS_SCB_SHPR2_SVCALL_POS, max_prio - 1UL, TRUE);
    }
}

void trigger_OS_PendSV(void)
{
    OS_SCB_REG->ICSR = OS_SCB_ICSR_PENDSVSET_MSK;
}

void Start_Ticker(void)
{
    uint32 reload_ticks = OS_CPU_CLOCK_HZ / OS_TICK_RATE_HZ;
    (void)Systick_Config(reload_ticks);
}

void Stop_Ticker(void)
{
    (void)Systick_Stop();
}
