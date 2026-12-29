/*
 * Os_Cfg.c
 *
 *  Created on: Oct 2, 2026
 *      Author: pc
 */

#include "Scheduler.h"
#include "Os_Cfg.h"

extern void task1(void);
extern void task2(void);
extern void task3(void);

/* OSEK priority convention: higher number = higher priority (IdleTask MUST be 0) */
const TaskConfig_t TaskConfigTable[] = {
    { MyRtos_IDLE_Task, 304UL,  OS_IDLE_PRIORITY, "IdleTask", 1U, TASK_BASIC,    1U, FULL_PREEMPTIVE },
    { task1,            1024UL, 1U,               "task_1",   1U, TASK_EXTENDED, 1U, FULL_PREEMPTIVE },
    { task2,            1024UL, 3U,               "task_2",   1U, TASK_EXTENDED, 1U, NON_PREEMPTIVE  },
    { task3,            1024UL, 5U,               "task_3",   1U, TASK_BASIC,    3U, FULL_PREEMPTIVE },
};
const uint8 NumberOfConfiguredTasks = (uint8)(sizeof(TaskConfigTable) / sizeof(TaskConfig_t));

/* System counter 0: ticked every 1 ms by SysTick_Handler */
const CounterConfig_t CounterConfigTable[] = {
    { 0xFFFFFFFFUL, 1UL, 1UL },
};
const uint8 NumberOfConfiguredCounters = (uint8)(sizeof(CounterConfigTable) / sizeof(CounterConfig_t));

/* Sample alarm 0: activates task1 from Counter 0 */
const AlarmConfig_t AlarmConfigTable[] = {
    { OS_COUNTER_SYS_ID, ALARM_ACTION_ACTIVATE_TASK, TASK1_ID, 0UL, NULL_PTR },
};
const uint8 NumberOfConfiguredAlarms = (uint8)(sizeof(AlarmConfigTable) / sizeof(AlarmConfig_t));

/* Sample schedule table 0: repeating 100 ms table with two expiry points */
static const ScheduleTableAction_t SchTbl0_EP0_Actions[] = {
    { ST_ACTION_SET_EVENT,     TASK1_ID, 0x01UL },
};

static const ScheduleTableAction_t SchTbl0_EP1_Actions[] = {
    { ST_ACTION_ACTIVATE_TASK, TASK3_ID, 0UL },
};

static const ExpiryPointConfig_t SchTbl0_ExpiryPoints[] = {
    { 20UL, SchTbl0_EP0_Actions, (uint8)(sizeof(SchTbl0_EP0_Actions) / sizeof(ScheduleTableAction_t)) },
    { 60UL, SchTbl0_EP1_Actions, (uint8)(sizeof(SchTbl0_EP1_Actions) / sizeof(ScheduleTableAction_t)) },
};

const ScheduleTableConfig_t ScheduleTableConfigTable[] = {
    {
        OS_COUNTER_SYS_ID,
        1U,       /* repeating */
        100UL,    /* duration: 100 ticks (100 ms) */
        SchTbl0_ExpiryPoints,
        (uint8)(sizeof(SchTbl0_ExpiryPoints) / sizeof(ExpiryPointConfig_t))
    },
};
const uint8 NumberOfConfiguredScheduleTables =
    (uint8)(sizeof(ScheduleTableConfigTable) / sizeof(ScheduleTableConfig_t));
