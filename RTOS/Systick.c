/*
 * Systick.c
 *
 *  Created on: Sep 17, 2026
 *      Author: pc
 */

#include "Systick.h"

#ifndef OS_NVIC_PRIO_BITS
#define OS_NVIC_PRIO_BITS           (4UL)
#endif

Std_ReturnType STK_voidInit(STK_ClkSource_Type STK_CLK_SRC)
{
    Std_ReturnType ret = E_OK;

    /* 1- Disable SysTick */
    STK_REG->STK_CTRL &= ~STK_CTRL_ENABLE_MSK;
    /* 2- Disable SysTick INT */
    STK_REG->STK_CTRL &= ~STK_CTRL_TICKINT_MSK;

    /* 3- Select SysTick Clock Source */
    if (STK_CLK_SRC == AHB_DIV_8)
    {
        STK_REG->STK_CTRL &= ~STK_CTRL_CLKSOURCE_MSK;
    }
    else if (STK_CLK_SRC == CPU_CLK_AHB)
    {
        STK_REG->STK_CTRL |= STK_CTRL_CLKSOURCE_MSK;
    }
    else
    {
        ret = E_NOT_OK;
    }

    return ret;
}

Std_ReturnType Systick_Config(uint32 ticks)
{
    Std_ReturnType ret = E_OK;
    uint32 prio_byte;

    if ((ticks == 0UL) || ((ticks - 1UL) > STK_LOAD_RELOAD_MSK))
    {
        return E_NOT_OK;
    }

    STK_REG->STK_LOAD = (ticks - 1UL);

    /* Set SysTick interrupt to lowest priority (portable Cortex-M3/M4) */
    prio_byte = (((1UL << OS_NVIC_PRIO_BITS) - 1UL) << (8UL - OS_NVIC_PRIO_BITS)) & 0xFFUL;
    OS_SCB_REG->SHPR3 = (OS_SCB_REG->SHPR3 & ~(0xFFUL << OS_SCB_SHPR3_SYSTICK_POS)) |
                        (prio_byte << OS_SCB_SHPR3_SYSTICK_POS);

    STK_REG->STK_VAL = 0UL;
    STK_REG->STK_CTRL = STK_CTRL_CLKSOURCE_MSK |
                        STK_CTRL_TICKINT_MSK |
                        STK_CTRL_ENABLE_MSK;

    return ret;
}

Std_ReturnType STK_voidSetBusyWait(uint32 Copy_u32Ticks)
{
    Std_ReturnType ret = E_OK;

    /* SysTick is a 24-bit timer */
    if ((Copy_u32Ticks == 0UL) || (Copy_u32Ticks > (STK_LOAD_RELOAD_MSK + 1UL)))
    {
        return E_NOT_OK;
    }

    /* 1- Reload value */
    STK_REG->STK_LOAD = Copy_u32Ticks - 1UL;
    STK_REG->STK_VAL = 0UL;

    /* 2- Start Timer */
    STK_REG->STK_CTRL |= STK_CTRL_ENABLE_MSK;

    /* 3- Wait until COUNTFLAG is raised */
    while ((STK_REG->STK_CTRL & STK_CTRL_COUNTFLAG_MSK) == 0UL)
    {
        /* busy wait */
    }

    /* 4- Stop Timer */
    STK_REG->STK_CTRL &= ~STK_CTRL_ENABLE_MSK;
    STK_REG->STK_LOAD = 0UL;
    STK_REG->STK_VAL = 0UL;

    return ret;
}

Std_ReturnType Systick_Stop(void)
{
    Std_ReturnType ret = E_OK;

    /* 1- Stop the counter */
    STK_REG->STK_CTRL &= ~STK_CTRL_ENABLE_MSK;

    /* 2- Disable SysTick interrupt */
    STK_REG->STK_CTRL &= ~STK_CTRL_TICKINT_MSK;

    /* 3- Clear current value + reload counter */
    STK_REG->STK_VAL = 0UL;
    STK_REG->STK_LOAD = 0UL;

    /* 4- Clear any pending SysTick exception */
    OS_SCB_REG->ICSR = OS_SCB_ICSR_PENDSTCLR_MSK;

    return ret;
}
