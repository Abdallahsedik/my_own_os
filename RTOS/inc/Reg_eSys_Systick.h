/*
 * Reg_eSys_Systick.h
 *
 *  Created on: Sep 17, 2026
 *      Author: pc
 */

#ifndef REG_ESYS_SYSTICK_H_
#define REG_ESYS_SYSTICK_H_

/*==================================================================================================
 *                                       INCLUDES
==================================================================================================*/
#include "Platform_types.h"

/*==================================================================================================
 *                          Base addresses for Cortex-M SysTick / SCB
 *==================================================================================================*/
#define STK_BASE                    (0xE000E010UL)
#define OS_SCB_BASE                 (0xE000ED00UL)

/*==================================================================================================
 *                                       Peripheral registers
 *==================================================================================================*/
typedef struct
{
    volatile uint32 STK_CTRL;
    volatile uint32 STK_LOAD;
    volatile uint32 STK_VAL;
    volatile uint32 STK_CALIB;
} STK_RegisterType;

typedef struct
{
    volatile uint32 CPUID;
    volatile uint32 ICSR;
    volatile uint32 VTOR;
    volatile uint32 AIRCR;
    volatile uint32 SCR;
    volatile uint32 CCR;
    volatile uint32 SHPR1;
    volatile uint32 SHPR2;
    volatile uint32 SHPR3;
} OS_SCB_RegisterType;

/*==================================================================================================
 *                                       Peripheral Instances
 *==================================================================================================*/
#define STK_REG                     ((STK_RegisterType *)STK_BASE)
#define OS_SCB_REG                  ((OS_SCB_RegisterType *)OS_SCB_BASE)

/* SysTick CTRL bits */
#define STK_EN_BIT                  (0UL)
#define STK_TICKINT_BIT             (1UL)
#define STK_CLKSOURCE_BIT           (2UL)
#define STK_COUNTFLAG_BIT           (16UL)

#define STK_CTRL_ENABLE_MSK         (1UL << STK_EN_BIT)
#define STK_CTRL_TICKINT_MSK        (1UL << STK_TICKINT_BIT)
#define STK_CTRL_CLKSOURCE_MSK      (1UL << STK_CLKSOURCE_BIT)
#define STK_CTRL_COUNTFLAG_MSK      (1UL << STK_COUNTFLAG_BIT)
#define STK_LOAD_RELOAD_MSK         (0x00FFFFFFUL)

/* SCB ICSR bits */
#define OS_SCB_ICSR_PENDSVSET_MSK   (1UL << 28UL)
#define OS_SCB_ICSR_PENDSTCLR_MSK   (1UL << 25UL)

/* SCB SHPR2 / SHPR3 byte shifts (SVCall = SHPR2[31:24], PendSV = SHPR3[23:16], SysTick = SHPR3[31:24]) */
#define OS_SCB_SHPR2_SVCALL_POS     (24UL)
#define OS_SCB_SHPR3_PENDSV_POS     (16UL)
#define OS_SCB_SHPR3_SYSTICK_POS    (24UL)

#endif /* REG_ESYS_SYSTICK_H_ */
