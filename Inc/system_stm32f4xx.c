/*
 * system_stm32f4xx.c
 * Minimal CMSIS-compatible SystemInit for STM32F401CCU6 (16 MHz HSI default).
 */

#include <stdint.h>

#define SCB_VTOR_REG     (*(volatile uint32_t *)0xE000ED08UL)
#define SCB_CPACR_REG    (*(volatile uint32_t *)0xE000ED88UL)
#define FLASH_BASE_ADDR  (0x08000000UL)

void SystemInit(void);

uint32_t SystemCoreClock = 16000000UL;

void SystemInit(void)
{
    /* Set vector table base to Flash start */
    SCB_VTOR_REG = FLASH_BASE_ADDR;

#if defined(__VFP_FP__) && !defined(__SOFTFP__)
    /* Enable full access to CP10 and CP11 (FPU) */
    SCB_CPACR_REG |= (0xFUL << 20);
#endif
}
