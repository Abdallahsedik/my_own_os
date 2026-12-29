/*
 * App/main.c
 * Minimal STM32F401CCU6 sample application exercising MyRTOS tasks, events,
 * resources, and schedule tables.
 */

#include "OS.h"

volatile uint32 g_task1_count = 0UL;
volatile uint32 g_task2_count = 0UL;
volatile uint32 g_task3_count = 0UL;

void task1(void);
void task2(void);
void task3(void);

TASK(task1)
{
    for (;;)
    {
        (void)GetResource(OS_RES_0_ID);
        g_task1_count++;
        (void)ReleaseResource(OS_RES_0_ID);
        (void)Os_Delay(10UL);
    }
}

TASK(task2)
{
    for (;;)
    {
        g_task2_count++;
        (void)Os_Delay(25UL);
    }
}

TASK(task3)
{
    g_task3_count++;
    (void)TerminateTask();
}

int main(void)
{
    StartOS(OSDEFAULTAPPMODE);
    for (;;)
    {
        /* unreachable */
    }
}
