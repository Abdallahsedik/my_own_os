/*
 * Cortexmx_OsPorting.c
 *
 *  Created on: Sep 27, 2026
 *      Author: pc
 */

#include "Cortexmx_OsPorting.h"
#include "Scheduler.h"

uint8 Systick_LED = 1U;
volatile OS_FaultInfo_t g_os_fault_info;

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

void OS_FaultCapture(const uint32 *frame, uint32 exc_return, uint32 fault_type)
{
    uint32 psp_val = 0UL;
    uint32 msp_val = 0UL;

    OS_DisableIRQ();
    OS_GET_PSP(psp_val);
    __asm volatile("mrs %0, msp" : "=r"(msp_val) :: "memory");

    uint32 cfsr = OS_SCB_REG->CFSR;

    g_os_fault_info.active     = 1UL;
    g_os_fault_info.fault_type = fault_type;
    g_os_fault_info.cfsr       = cfsr;
    g_os_fault_info.hfsr       = OS_SCB_REG->HFSR;
    /* Only capture MMFAR/BFAR when valid bits are set (avoid stale addresses) */
    g_os_fault_info.mmfar      = ((cfsr & (1UL << 7UL)) != 0UL) ? OS_SCB_REG->MMFAR : 0UL;
    g_os_fault_info.bfar       = ((cfsr & (1UL << 15UL)) != 0UL) ? OS_SCB_REG->BFAR : 0UL;
    g_os_fault_info.psp        = psp_val;
    g_os_fault_info.msp        = msp_val;
    g_os_fault_info.exc_return = exc_return;

    if (frame != NULL_PTR)
    {
        g_os_fault_info.stacked_r0   = frame[0];
        g_os_fault_info.stacked_lr   = frame[5];
        g_os_fault_info.stacked_pc   = frame[6];
        g_os_fault_info.stacked_xpsr = frame[7];
    }

    ShutdownHook(E_OS_PROTECTION_MEMORY);

    for (;;)
    {
        /* fault trap: inspect g_os_fault_info in debugger */
    }
}

__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4               \n\t"
        "ite   eq                   \n\t"
        "mrseq r0, msp              \n\t"
        "mrsne r0, psp              \n\t"
        "mov   r1, lr               \n\t"
        "movs  r2, #1               \n\t"
        "b     OS_FaultCapture      \n\t"
    );
}

__attribute__((naked)) void MemManage_Handler(void)
{
    __asm volatile(
        "tst   lr, #4               \n\t"
        "ite   eq                   \n\t"
        "mrseq r0, msp              \n\t"
        "mrsne r0, psp              \n\t"
        "mov   r1, lr               \n\t"
        "movs  r2, #2               \n\t"
        "b     OS_FaultCapture      \n\t"
    );
}

__attribute__((naked)) void BusFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4               \n\t"
        "ite   eq                   \n\t"
        "mrseq r0, msp              \n\t"
        "mrsne r0, psp              \n\t"
        "mov   r1, lr               \n\t"
        "movs  r2, #3               \n\t"
        "b     OS_FaultCapture      \n\t"
    );
}

__attribute__((naked)) void UsageFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4               \n\t"
        "ite   eq                   \n\t"
        "mrseq r0, msp              \n\t"
        "mrsne r0, psp              \n\t"
        "mov   r1, lr               \n\t"
        "movs  r2, #4               \n\t"
        "b     OS_FaultCapture      \n\t"
    );
}

void SysTick_Handler(void)
{
    Systick_LED ^= 1U;
    /* Guard against boot race: do not inspect PSP or tick tasks until first task is launched */
    if (OS_Control.FirstTaskLaunched == 0U)
    {
        return;
    }

    if ((OS_Control.OSmodeID == OsRunning) && (OS_Control.CurrentTask != NULL_PTR))
    {
        uint32 current_psp = 0UL;
        /* Read live PSP (not stale saved Current_PSP) and verify stack canary */
        OS_GET_PSP(current_psp);
        if ((current_psp <= (uint32)OS_Control.CurrentTask->_E_PSP_Task) ||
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
 * r0 = first task's initial PSP (pointing to saved EXC_RETURN, followed by r4-r11)
 * r1 = top of MSP to reclaim Start_OS's call frame
 * Portable across Cortex-M3 and Cortex-M4/M4F.
 */
__attribute__((naked)) void OS_LaunchFirstTask(uint32 *first_psp, os_addr_t msp_top)
{
    (void)first_psp;
    (void)msp_top;
    __asm volatile(
        "ldmia r0!, {r2}         \n\t"  /* pop initial EXC_RETURN (0xFFFFFFFD) */
        "ldmia r0!, {r4-r11}     \n\t"  /* pop initial r4-r11 */
        "msr   psp, r0           \n\t"
        "msr   msp, r1           \n\t"
        "movs  r3, #0x03         \n\t"  /* CONTROL: nPRIV=1 (unprivileged), SPSEL=1 (PSP) */
        "msr   control, r3       \n\t"
        "isb                     \n\t"
        "mov   lr, r2            \n\t"
        "bx    lr                \n\t"
    );
}

void HW_Init(void)
{
    uint32 max_prio = (1UL << OS_NVIC_PRIO_BITS) - 1UL;

    /* Enable separate MemManage, BusFault, and UsageFault exceptions */
    OS_SCB_REG->SHCSR |= (OS_SCB_SHCSR_MEMFAULTENA |
                          OS_SCB_SHCSR_BUSFAULTENA |
                          OS_SCB_SHCSR_USGFAULTENA);

#if (OS_HAS_FPU == 1U)
    /* Enable full access to CP10 and CP11 (hardware FPU on Cortex-M4F) */
    OS_SCB_CPACR |= OS_SCB_CPACR_FPU_FULL;
    /* ARM AN298 Table 2: OS with FPU tasks needs ASPEN=1, LSPEN=0 so hardware sets CONTROL.FPCA
     * and EXC_RETURN bit 4 tracks FPU usage per task without lazy-stacking ambiguity. */
    OS_SCB_FPCCR = (OS_SCB_FPCCR | OS_SCB_FPCCR_ASPEN_MSK) & ~OS_SCB_FPCCR_LSPEN_MSK;
#endif

    /*
     * Priority layout (with 4-bit NVIC priorities, 0 = highest, 15 = lowest):
     *   SVCall  = 0 (highest configurable, so BASEPRI masking cannot block SVC)
     *   PendSV  = max_prio (lowest)
     *   SysTick = max_prio (lowest, configured in Systick_Config)
     */
    OS_SetSystemHandlerPriority(OS_SCB_SHPR2_SVCALL_POS, 0UL, TRUE);
    OS_SetSystemHandlerPriority(OS_SCB_SHPR3_PENDSV_POS, max_prio, FALSE);
}

void trigger_OS_PendSV(void)
{
    OS_SCB_REG->ICSR = OS_SCB_ICSR_PENDSVSET_MSK;
}

void Start_Ticker(void)
{
    uint32 reload_ticks = OS_CPU_CLOCK_HZ / OS_TICK_RATE_HZ;
    (void)STK_voidInit(CPU_CLK_AHB);
    (void)Systick_Config(reload_ticks);
}

void Stop_Ticker(void)
{
    (void)Systick_Stop();
}
