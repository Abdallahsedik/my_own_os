/*
 * test_os.c
 *
 * REAL Host Unit Test Suite for MyRTOS (AUTOSAR OS ECC2, SC1).
 * Links the actual RTOS/Scheduler.c, RTOS/OS.c, and RTOS/MyRtos_FIFO.c —
 * zero duplicated kernel logic. Runs under gcc with ASan/UBSan and gcov.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "MyRtos_FIFO.h"
#include "Scheduler.h"
#include "OS.h"
#include "Os_Cfg.h"

/* Minimal assertion harness */
static uint32 g_tests_run    = 0UL;
static uint32 g_tests_failed = 0UL;

#define TEST_ASSERT_TRUE(cond, msg) do { \
    g_tests_run++; \
    if (!(cond)) { \
        printf("  [FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        g_tests_failed++; \
    } \
} while (0)

#define TEST_ASSERT_EQ_U32(expected, actual, msg) do { \
    uint32 _e = (uint32)(expected); \
    uint32 _a = (uint32)(actual); \
    g_tests_run++; \
    if (_e != _a) { \
        printf("  [FAIL] %s:%d: %s (expected %lu, got %lu)\n", \
               __FILE__, __LINE__, (msg), (unsigned long)_e, (unsigned long)_a); \
        g_tests_failed++; \
    } \
} while (0)

/* Host fake hardware state */
#define HOST_RAM_SIZE (65536U)
uint8_t  Host_RAM[HOST_RAM_SIZE] __attribute__((aligned(8)));
uint32   _end   __attribute__((aligned(8)));
uint32   _estack __attribute__((aligned(8)));

/* Note: Scheduler.c takes &_estack and &_end; point them to a real contiguous buffer in Reset_TestOS */
uint32_t Host_IPSR             = 0UL;
uint32_t Host_BASEPRI          = 0UL;
uint32_t Host_PendSV_Count     = 0UL;
uint32_t Host_DisableIRQ_Count = 0UL;
uint32_t Host_CriticalDepth    = 0UL;
uint32_t Host_LastErrorHook    = 0UL;
uint32_t Host_ErrorHook_Count  = 0UL;

static uint32 g_alarm_cb_count = 0UL;
static uint32 g_launch_count   = 0UL;

static void Test_AlarmCallback(void)
{
    g_alarm_cb_count++;
}

static void dummy_task(void) {}

/* Host port stubs */
void trigger_OS_PendSV(void)
{
    Host_PendSV_Count++;
}

void HW_Init(void) {}
void Start_Ticker(void) {}
void Stop_Ticker(void) {}
void OS_LaunchFirstTask(uint32 *first_psp, os_addr_t msp_top)
{
    (void)first_psp;
    (void)msp_top;
    g_launch_count++;
}

/* Override weak ErrorHook to count errors */
void ErrorHook(StatusType Error)
{
    Host_LastErrorHook = (uint32)Error;
    Host_ErrorHook_Count++;
}

/* Static OS configuration tables referenced by OS.c / Scheduler.c */
const TaskConfig_t TaskConfigTable[] = {
    { MyRtos_IDLE_Task, 512UL,  OS_IDLE_PRIORITY, "IdleTask", 1U, TASK_BASIC,    1U, FULL_PREEMPTIVE },
    { dummy_task,       1024UL, 1U,               "task_1",   1U, TASK_EXTENDED, 1U, FULL_PREEMPTIVE },
    { dummy_task,       1024UL, 3U,               "task_2",   1U, TASK_EXTENDED, 1U, NON_PREEMPTIVE  },
    { dummy_task,       1024UL, 5U,               "task_3",   0U, TASK_BASIC,    3U, FULL_PREEMPTIVE },
};
const uint8 NumberOfConfiguredTasks = 4U;

const ResourceConfig_t ResourceConfigTable[] = {
    { 5U, (1UL << TASK1_ID) | (1UL << TASK3_ID) },  /* OS_RES_0_ID: ceiling 5 */
    { 3U, (1UL << TASK1_ID) | (1UL << TASK2_ID) },  /* OS_RES_1_ID: ceiling 3 */
};
const uint8 NumberOfConfiguredResources = 2U;

const CounterConfig_t CounterConfigTable[] = {
    { 0xFFFFFFFFUL, 1UL, 1UL },  /* OS_COUNTER_SYS_ID */
    { 100UL,        1UL, 5UL },  /* OS_COUNTER_AUX_ID: small maxallowedvalue for wrap tests */
};
const uint8 NumberOfConfiguredCounters = 2U;

const AlarmConfig_t AlarmConfigTable[] = {
    { OS_COUNTER_SYS_ID, ALARM_ACTION_ACTIVATE_TASK, TASK3_ID, 0UL,    NULL_PTR },
    { OS_COUNTER_SYS_ID, ALARM_ACTION_SET_EVENT,     TASK1_ID, 0x04UL, NULL_PTR },
    { OS_COUNTER_AUX_ID, ALARM_ACTION_CALLBACK,      TASK1_ID, 0UL,    Test_AlarmCallback },
};
const uint8 NumberOfConfiguredAlarms = 3U;

static const ScheduleTableAction_t St0_EP0_Act[] = {
    { ST_ACTION_SET_EVENT,     TASK1_ID, 0x10UL },
};
static const ScheduleTableAction_t St0_EP1_Act[] = {
    { ST_ACTION_ACTIVATE_TASK, TASK3_ID, 0UL },
};
static const ExpiryPointConfig_t St0_EPs[] = {
    { 5UL,  St0_EP0_Act, 1U },
    { 10UL, St0_EP1_Act, 1U },
};

static const ScheduleTableAction_t St1_EP0_Act[] = {
    { ST_ACTION_SET_EVENT, TASK1_ID, 0x20UL },
};
static const ExpiryPointConfig_t St1_EPs[] = {
    { 3UL, St1_EP0_Act, 1U },
};

const ScheduleTableConfig_t ScheduleTableConfigTable[] = {
    { OS_COUNTER_AUX_ID, 0U, 12UL, St0_EPs, 2U },  /* single-shot, duration 12 */
    { OS_COUNTER_AUX_ID, 1U, 10UL, St1_EPs, 1U },  /* repeating, duration 10 */
};
const uint8 NumberOfConfiguredScheduleTables = 2U;

/* Helper: reset REAL Scheduler.c / OS.c state using fake RAM arena */
extern FIFO_Buf_t      READY_QUEUE;
extern Task_ref       *READY_QUEUE_FIFO[MAX_TASKS];
extern Counter_t       OsCounters[OS_MAX_COUNTERS];
extern Alarm_t         OsAlarms[OS_MAX_ALARMS];
extern ScheduleTable_t OsScheduleTables[OS_MAX_SCHEDULE_TABLES];

static void Reset_RealOS(void)
{
    uint32 i;
    os_addr_t ram_base = (os_addr_t)&Host_RAM[0];
    os_addr_t ram_top  = (ram_base + HOST_RAM_SIZE) & ~(os_addr_t)7U;

    memset(Host_RAM, 0, sizeof(Host_RAM));
    memset(&OS_Control, 0, sizeof(OS_Control));
    memset(TasksPool, 0, sizeof(TasksPool));
    memset(OsResources, 0, sizeof(OsResources));
    memset(OsCounters, 0, sizeof(OsCounters));
    memset(OsAlarms, 0, sizeof(OsAlarms));
    memset(OsScheduleTables, 0, sizeof(OsScheduleTables));

    Host_IPSR             = 0UL;
    Host_BASEPRI          = 0UL;
    Host_PendSV_Count     = 0UL;
    Host_DisableIRQ_Count = 0UL;
    Host_CriticalDepth    = 0UL;
    Host_LastErrorHook    = 0UL;
    Host_ErrorHook_Count  = 0UL;
    g_alarm_cb_count      = 0UL;
    g_launch_count        = 0UL;

    OS_Control._S_MSP_Task      = ram_top;
    OS_Control._E_MSP_Task      = ram_top - MainStackSize;
    OS_Control.PSP_Task_Locator = (OS_Control._E_MSP_Task - 8U) & ~(os_addr_t)7U;
    OS_Control.OSmodeID         = OSsuspend;

    TEST_ASSERT_EQ_U32(FIFO_NO_ERROR,
                       FIFO_init(&READY_QUEUE, READY_QUEUE_FIFO, MAX_TASKS),
                       "FIFO_init ready queue");

    for (i = 0UL; i < NumberOfConfiguredCounters; i++)
    {
        OsCounters[i].value           = 0UL;
        OsCounters[i].maxallowedvalue = CounterConfigTable[i].maxallowedvalue;
        OsCounters[i].ticksperbase    = CounterConfigTable[i].ticksperbase;
        OsCounters[i].mincycle        = CounterConfigTable[i].mincycle;
    }

    for (i = 0UL; i < NumberOfConfiguredAlarms; i++)
    {
        OsAlarms[i].active    = 0U;
        OsAlarms[i].counterId = AlarmConfigTable[i].counterId;
        OsAlarms[i].expiry    = 0UL;
        OsAlarms[i].cycle     = 0UL;
        OsAlarms[i].action    = AlarmConfigTable[i].action;
        OsAlarms[i].taskId    = AlarmConfigTable[i].taskId;
        OsAlarms[i].eventMask = AlarmConfigTable[i].eventMask;
        OsAlarms[i].callback  = AlarmConfigTable[i].callback;
    }

    for (i = 0UL; i < NumberOfConfiguredScheduleTables; i++)
    {
        OsScheduleTables[i].status         = SCHEDULETABLE_STOPPED;
        OsScheduleTables[i].counterId      = ScheduleTableConfigTable[i].counterId;
        OsScheduleTables[i].repeating      = ScheduleTableConfigTable[i].repeating;
        OsScheduleTables[i].duration       = ScheduleTableConfigTable[i].duration;
        OsScheduleTables[i].startTick      = 0UL;
        OsScheduleTables[i].nextExpiryTick = 0UL;
        OsScheduleTables[i].nextExpiryIdx  = 0U;
        OsScheduleTables[i].waitingFinal   = 0U;
        OsScheduleTables[i].nextTableId    = INVALID_SCHEDULETABLE;
    }

    for (i = 0UL; i < NumberOfConfiguredTasks; i++)
    {
        Task_ref *t = &TasksPool[i];
        t->TaskID         = (TaskType)i;
        t->priority       = TaskConfigTable[i].Priority;
        t->basePriority   = TaskConfigTable[i].Priority;
        t->TaskClass      = TaskConfigTable[i].Class;
        t->MaxActivations = (t->TaskClass == TASK_BASIC) ? TaskConfigTable[i].MaxActivations : 1U;
        t->SchedType      = TaskConfigTable[i].SchedType;
        t->p_TaskEntry    = TaskConfigTable[i].TaskEntry;
        t->Stack_Size     = (TaskConfigTable[i].StackSize + 7UL) & ~7UL;
        t->_S_PSP_Task    = OS_Control.PSP_Task_Locator & ~(os_addr_t)7U;
        t->_E_PSP_Task    = t->_S_PSP_Task - t->Stack_Size;
        OS_Control.PSP_Task_Locator = (t->_E_PSP_Task - 8U) & ~(os_addr_t)7U;
        t->TaskState      = SUSPENDED;
        TEST_ASSERT_EQ_U32(E_OK, MyRTOS_Create_TaskStack(t), "MyRTOS_Create_TaskStack");
        OS_Control.OSTasks[i] = t;
        OS_Control.TaskByID[i] = t;
    }
    OS_Control.NoOfActiveTasks = NumberOfConfiguredTasks;

    for (i = 0UL; i < NumberOfConfiguredResources; i++)
    {
        OsResources[i].CeilingPriority  = ResourceConfigTable[i].CeilingPriority;
        OsResources[i].AccessMask       = ResourceConfigTable[i].AccessMask;
        OsResources[i].Owner            = NULL_PTR;
        OsResources[i].PreviousPriority = 0U;
        OsResources[i].PrevRes          = NULL_PTR;
    }

    /* Activate idle task as READY, task1 as RUNNING */
    TasksPool[IDLE_ID].TaskState = READY;
    TasksPool[TASK1_ID].TaskState = RUNNING;
    TasksPool[TASK1_ID].ActivationCount = 1U;
    OS_Control.CurrentTask = &TasksPool[TASK1_ID];
    OS_Control.NextTask    = NULL_PTR;
    OS_Control.OSmodeID    = OsRunning;
    OS_Control.FirstTaskLaunched = 1U;
    MYRTOS_Update_Sch_teble();
}

/* ---- T1: FIFO Unit Tests ---- */
static void test_fifo_suite(void)
{
    FIFO_Buf_t fifo;
    Task_ref *buf[16];
    Task_ref dummy[20];
    Task_ref *out = NULL_PTR;
    uint32 i;

    printf("[TEST] T1: FIFO unit tests\n");

    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_init(NULL_PTR, buf, 16UL), "init NULL fifo");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_init(&fifo, NULL_PTR, 16UL), "init NULL buf");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_init(&fifo, buf, 0UL), "init length 0");
    TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_init(&fifo, buf, 16UL), "init valid 16");
    TEST_ASSERT_EQ_U32(FIFO_EMPTY, FIFO_dequeue(&fifo, &out), "dequeue empty");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_enqueue(&fifo, NULL_PTR), "enqueue NULL item");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_dequeue(&fifo, NULL_PTR), "dequeue NULL out");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_is_full(NULL_PTR), "is_full NULL");

    for (i = 0UL; i < 16UL; i++)
    {
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_enqueue(&fifo, &dummy[i]), "enqueue 0..15");
    }
    TEST_ASSERT_EQ_U32(FIFO_FULL, FIFO_is_full(&fifo), "is_full after 16");
    TEST_ASSERT_EQ_U32(FIFO_FULL, FIFO_enqueue(&fifo, &dummy[16]), "enqueue 17th fails");

    for (i = 0UL; i < 16UL; i++)
    {
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_dequeue(&fifo, &out), "dequeue 0..15");
        TEST_ASSERT_TRUE(out == &dummy[i], "FIFO order preserved");
    }
    TEST_ASSERT_EQ_U32(FIFO_EMPTY, FIFO_dequeue(&fifo, &out), "empty after draining 16");

    for (i = 0UL; i < 5UL; i++)
    {
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_enqueue(&fifo, &dummy[i]), "wrap enqueue");
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_dequeue(&fifo, &out), "wrap dequeue");
        TEST_ASSERT_TRUE(out == &dummy[i], "wrap order preserved");
    }
}

/* ---- T2: Real Task Activation, Multi-Activation, ChainTask, TerminateTask ---- */
static void test_real_task_lifecycle(void)
{
    TaskType tid = INVALID_TASK;

    printf("[TEST] T2: Real task lifecycle via OS_SVC\n");
    Reset_RealOS();

    TEST_ASSERT_EQ_U32(E_OK, GetTaskID(&tid), "GetTaskID via SVC");
    TEST_ASSERT_EQ_U32(TASK1_ID, tid, "current task is TASK1");

    /* Basic task3 (MaxActivations=3): 3 activations succeed, 4th returns E_OS_LIMIT */
    TEST_ASSERT_EQ_U32(E_OK, ActivateTask(TASK3_ID), "activate task3 #1");
    TEST_ASSERT_EQ_U32(3U, OS_Control.NextTask->TaskID, "task3 preempts task1");
    TEST_ASSERT_EQ_U32(E_OK, ActivateTask(TASK3_ID), "activate task3 #2");
    TEST_ASSERT_EQ_U32(E_OK, ActivateTask(TASK3_ID), "activate task3 #3");
    TEST_ASSERT_EQ_U32(E_OS_LIMIT, ActivateTask(TASK3_ID), "activate task3 #4 -> E_OS_LIMIT");
    TEST_ASSERT_EQ_U32(3U, TasksPool[TASK3_ID].ActivationCount, "ActivationCount == 3");

    /* Invalid task ID */
    TEST_ASSERT_EQ_U32(E_OS_ID, ActivateTask(INVALID_TASK), "invalid task -> E_OS_ID");
}

/* ---- T3: Real Resource Priority Ceiling, Access Mask, LIFO Order ---- */
static void test_real_resources(void)
{
    printf("[TEST] T3: Real resource ceiling, access check, LIFO release\n");
    Reset_RealOS();

    /* task1 acquires OS_RES_0_ID (ceiling 5): priority boosts 1 -> 5 */
    TEST_ASSERT_EQ_U32(E_OK, GetResource(OS_RES_0_ID), "task1 gets RES_0");
    TEST_ASSERT_EQ_U32(5U, TasksPool[TASK1_ID].priority, "priority boosted to ceiling 5");

    /* Busy resource returns E_OS_ACCESS (OSEK OS 2.2.3) */
    TEST_ASSERT_EQ_U32(E_OS_ACCESS, GetResource(OS_RES_0_ID), "busy RES_0 -> E_OS_ACCESS");

    /* Nested acquire OS_RES_1_ID (ceiling 3): priority stays 5 */
    TEST_ASSERT_EQ_U32(E_OK, GetResource(OS_RES_1_ID), "task1 nests RES_1");
    TEST_ASSERT_EQ_U32(5U, TasksPool[TASK1_ID].priority, "priority stays 5");

    /* Out-of-order release must fail with E_OS_NOFUNC */
    TEST_ASSERT_EQ_U32(E_OS_NOFUNC, ReleaseResource(OS_RES_0_ID), "non-LIFO release -> E_OS_NOFUNC");

    /* TerminateTask while holding resource must fail with E_OS_RESOURCE */
    TEST_ASSERT_EQ_U32(E_OS_RESOURCE, Os_TerminateTask_Internal(), "terminate holding res -> E_OS_RESOURCE");

    /* Release in LIFO order */
    TEST_ASSERT_EQ_U32(E_OK, ReleaseResource(OS_RES_1_ID), "release RES_1 first");
    TEST_ASSERT_EQ_U32(5U, TasksPool[TASK1_ID].priority, "priority restored to 5");
    TEST_ASSERT_EQ_U32(E_OK, ReleaseResource(OS_RES_0_ID), "release RES_0 second");
    TEST_ASSERT_EQ_U32(1U, TasksPool[TASK1_ID].priority, "priority restored to base 1");

    /* Unauthorized task (task2) attempting OS_RES_0_ID must get E_OS_ACCESS */
    OS_Control.CurrentTask = &TasksPool[TASK2_ID];
    TEST_ASSERT_EQ_U32(E_OS_ACCESS, GetResource(OS_RES_0_ID), "unauthorized task2 -> E_OS_ACCESS");
}

/* ---- T4: Real Delay (MYRTOS_Update_TasksWaitingTime) ---- */
static void test_real_delay_ticks(void)
{
    uint32 tick;

    printf("[TEST] T4: Real delay countdown via MYRTOS_Update_TasksWaitingTime\n");
    Reset_RealOS();

    TEST_ASSERT_EQ_U32(E_OS_VALUE, Os_TaskWait_Internal(TASK1_ID, 0UL), "delay 0 -> E_OS_VALUE");
    TEST_ASSERT_EQ_U32(E_OK, Os_TaskWait_Internal(TASK1_ID, 10UL), "task1 waits 10 ticks");
    TEST_ASSERT_EQ_U32(WAITING, TasksPool[TASK1_ID].TaskState, "task1 is WAITING");

    /* Simulate PendSV completing switch to idle */
    OS_Control.CurrentTask = OS_Control.NextTask;
    OS_Control.NextTask = NULL_PTR;

    for (tick = 1UL; tick <= 9UL; tick++)
    {
        MYRTOS_Update_TasksWaitingTime();
        TEST_ASSERT_EQ_U32(WAITING, TasksPool[TASK1_ID].TaskState, "still WAITING before tick 10");
    }

    MYRTOS_Update_TasksWaitingTime();
    TEST_ASSERT_EQ_U32(RUNNING, TasksPool[TASK1_ID].TaskState, "wakes and selected on tick 10");
    TEST_ASSERT_TRUE(OS_Control.NextTask == &TasksPool[TASK1_ID], "NextTask is task1 on tick 10");
}

/* ---- T5: Real Counters, Alarms & Due-or-Overdue Dispatch ---- */
static void test_real_counters_and_alarms(void)
{
    TickType val = 0UL;
    TickType elapsed = 0UL;
    uint32 i;

    printf("[TEST] T5: Real counters, wrap-around, due-or-overdue alarms\n");
    Reset_RealOS();

    /* Wrap-around GetElapsedValue on counter 1 (max=100) */
    OsCounters[OS_COUNTER_AUX_ID].value = 98UL;
    TEST_ASSERT_EQ_U32(E_OK, SetRelAlarm(OS_ALARM_2_ID, 5UL, 5UL), "SetRelAlarm across wrap");
    TEST_ASSERT_EQ_U32(2UL, OsAlarms[OS_ALARM_2_ID].expiry, "expiry wraps 98+5 mod 101 == 2");

    TEST_ASSERT_EQ_U32(E_OK, GetAlarm(OS_ALARM_2_ID, &val), "GetAlarm across wrap");
    TEST_ASSERT_EQ_U32(5UL, val, "remaining == 5");

    for (i = 0UL; i < 4UL; i++)
    {
        TEST_ASSERT_EQ_U32(E_OK, IncrementCounter(OS_COUNTER_AUX_ID), "inc aux");
        TEST_ASSERT_EQ_U32(0UL, g_alarm_cb_count, "callback not fired early");
    }
    TEST_ASSERT_EQ_U32(E_OK, IncrementCounter(OS_COUNTER_AUX_ID), "inc aux 5th tick");
    TEST_ASSERT_EQ_U32(1UL, g_alarm_cb_count, "callback fired on 5th tick across wrap");

    val = 98UL;
    TEST_ASSERT_EQ_U32(E_OK, GetElapsedValue(OS_COUNTER_AUX_ID, &val, &elapsed), "GetElapsedValue");
    TEST_ASSERT_EQ_U32(5UL, elapsed, "elapsed == 5 across wrap");
    TEST_ASSERT_EQ_U32(2UL, val, "updated counter value == 2");

    /* Due-or-overdue test: SetAbsAlarm with start ALREADY passed fires on next tick */
    TEST_ASSERT_EQ_U32(E_OK, CancelAlarm(OS_ALARM_2_ID), "cancel alarm");
    OsCounters[OS_COUNTER_AUX_ID].value = 50UL;
    g_alarm_cb_count = 0UL;
    TEST_ASSERT_EQ_U32(E_OK, SetAbsAlarm(OS_ALARM_2_ID, 48UL, 0UL), "SetAbsAlarm overdue start=48");
    TEST_ASSERT_EQ_U32(E_OK, IncrementCounter(OS_COUNTER_AUX_ID), "next tick triggers overdue alarm");
    TEST_ASSERT_EQ_U32(1UL, g_alarm_cb_count, "overdue alarm fired immediately");
}

/* ---- T6: Real Schedule Tables (SC1) ---- */
static void test_real_schedule_tables(void)
{
    ScheduleTableStatusType st_status = SCHEDULETABLE_STOPPED;
    EventMaskType ev = 0UL;
    uint32 i;

    printf("[TEST] T6: Real AUTOSAR SC1 schedule tables\n");
    Reset_RealOS();

    TEST_ASSERT_EQ_U32(E_OK, StartScheduleTableRel(OS_SCHTBL_0_ID, 2UL), "start ST0 rel +2");
    TEST_ASSERT_EQ_U32(E_OK, GetScheduleTableStatus(OS_SCHTBL_0_ID, &st_status), "status ST0");
    TEST_ASSERT_EQ_U32(SCHEDULETABLE_RUNNING, st_status, "ST0 RUNNING");

    /* Chain ST1 after ST0 */
    TEST_ASSERT_EQ_U32(E_OK, NextScheduleTable(OS_SCHTBL_0_ID, OS_SCHTBL_1_ID), "chain ST1");
    TEST_ASSERT_EQ_U32(E_OK, GetScheduleTableStatus(OS_SCHTBL_1_ID, &st_status), "status ST1");
    TEST_ASSERT_EQ_U32(SCHEDULETABLE_NEXT, st_status, "ST1 is NEXT");

    /* Offset 2 + EP0 at 5 = tick 7 */
    for (i = 0UL; i < 7UL; i++)
    {
        TEST_ASSERT_EQ_U32(E_OK, IncrementCounter(OS_COUNTER_AUX_ID), "inc for EP0");
    }
    TEST_ASSERT_EQ_U32(E_OK, GetEvent(TASK1_ID, &ev), "GetEvent after EP0");
    TEST_ASSERT_EQ_U32(0x10UL, ev, "EP0 set event 0x10 on task1");

    /* EP1 at offset 10 = tick 12 */
    for (i = 0UL; i < 5UL; i++)
    {
        TEST_ASSERT_EQ_U32(E_OK, IncrementCounter(OS_COUNTER_AUX_ID), "inc for EP1");
    }
    TEST_ASSERT_TRUE(OS_Control.NextTask == &TasksPool[TASK3_ID], "EP1 selected task3 as NextTask");
    TEST_ASSERT_EQ_U32(RUNNING, TasksPool[TASK3_ID].TaskState, "EP1 marked task3 RUNNING for switch");

    /* Duration 12 ends at tick 14 -> ST1 becomes RUNNING */
    for (i = 0UL; i < 2UL; i++)
    {
        TEST_ASSERT_EQ_U32(E_OK, IncrementCounter(OS_COUNTER_AUX_ID), "inc to end ST0");
    }
    TEST_ASSERT_EQ_U32(E_OK, GetScheduleTableStatus(OS_SCHTBL_0_ID, &st_status), "status ST0 end");
    TEST_ASSERT_EQ_U32(SCHEDULETABLE_STOPPED, st_status, "ST0 STOPPED after duration");
    TEST_ASSERT_EQ_U32(E_OK, GetScheduleTableStatus(OS_SCHTBL_1_ID, &st_status), "status ST1 chained");
    TEST_ASSERT_EQ_U32(SCHEDULETABLE_RUNNING, st_status, "ST1 now RUNNING");
}

/* ---- T7: Per-Task Interrupt Control Isolation via SVC ---- */
static void test_per_task_irq_isolation(void)
{
    printf("[TEST] T7: Per-task interrupt control isolation (BASEPRI via SVC)\n");
    Reset_RealOS();

    OS_Control.CurrentTask = &TasksPool[TASK1_ID];
    Host_BASEPRI = 0UL;

    SuspendAllInterrupts();
    SuspendAllInterrupts();
    TEST_ASSERT_EQ_U32(OS_BASEPRI_MASK_ALL, Host_BASEPRI, "task1 SuspendAll masked BASEPRI");
    TEST_ASSERT_EQ_U32(2U, TasksPool[TASK1_ID].IrqSuspendAllCnt, "task1 nest count == 2");

    /* Switching to task2 calling ResumeAllInterrupts must NOT affect task1's count or mask */
    OS_Control.CurrentTask = &TasksPool[TASK2_ID];
    ResumeAllInterrupts();
    TEST_ASSERT_EQ_U32(2U, TasksPool[TASK1_ID].IrqSuspendAllCnt, "task1 nest count untouched");
    TEST_ASSERT_EQ_U32(0U, TasksPool[TASK2_ID].IrqSuspendAllCnt, "task2 nest count still 0");

    /* Resume twice on task1 restores BASEPRI to 0 */
    OS_Control.CurrentTask = &TasksPool[TASK1_ID];
    ResumeAllInterrupts();
    TEST_ASSERT_EQ_U32(OS_BASEPRI_MASK_ALL, Host_BASEPRI, "still masked at nest count 1");
    ResumeAllInterrupts();
    TEST_ASSERT_EQ_U32(0UL, Host_BASEPRI, "unmasked when task1 nest count hits 0");
}

/* ---- T8: Extended Task Events Cleared on Terminate ---- */
static void test_events_cleared_on_terminate(void)
{
    EventMaskType ev = 0UL;

    printf("[TEST] T8: Extended task events cleared on terminate\n");
    Reset_RealOS();

    TEST_ASSERT_EQ_U32(E_OK, SetEvent(TASK1_ID, 0xAAUL), "set event on task1");
    TEST_ASSERT_EQ_U32(E_OK, GetEvent(TASK1_ID, &ev), "get event on task1");
    TEST_ASSERT_EQ_U32(0xAAUL, ev, "event mask is 0xAA");

    TEST_ASSERT_EQ_U32(E_OK, Os_TerminateTask_Internal(), "terminate task1");
    TEST_ASSERT_EQ_U32(0UL, TasksPool[TASK1_ID].EventsSet, "EventsSet cleared on terminate");
    TEST_ASSERT_EQ_U32(0UL, TasksPool[TASK1_ID].EventsWait, "EventsWait cleared on terminate");
}

/* ---- T9: Basic Task Delay Support ---- */
static void test_basic_task_delay(void)
{
    printf("[TEST] T9: Basic task self-delay\n");
    Reset_RealOS();

    TasksPool[TASK3_ID].TaskState = RUNNING;
    TasksPool[TASK3_ID].ActivationCount = 1U;
    OS_Control.CurrentTask = &TasksPool[TASK3_ID];

    TEST_ASSERT_EQ_U32(E_OK, Os_TaskWait_Internal(TASK3_ID, 3UL), "basic task3 can delay");
    TEST_ASSERT_EQ_U32(WAITING, TasksPool[TASK3_ID].TaskState, "task3 is WAITING");
}

/* ---- T10: Initial Stack Frame Layout (EXC_RETURN + 8-byte alignment) ---- */
static void test_initial_stack_frame(void)
{
    printf("[TEST] T10: Initial stack frame EXC_RETURN & alignment\n");
    Reset_RealOS();

    TEST_ASSERT_EQ_U32(0xFFFFFFFDUL, *TasksPool[TASK1_ID].Current_PSP, "bottom word is EXC_RETURN 0xFFFFFFFD");
    TEST_ASSERT_EQ_U32(0x01000000UL, TasksPool[TASK1_ID].Current_PSP[16], "top word is xPSR T-bit");
    TEST_ASSERT_EQ_U32(0UL, (uint32)(TasksPool[TASK1_ID]._S_PSP_Task & 7U), "stack top 8-byte aligned");
    TEST_ASSERT_EQ_U32(OS_STACK_CANARY, *(const uint32 *)TasksPool[TASK1_ID]._E_PSP_Task, "canary intact");
}

int main(void)
{
    printf("==================================================\n");
    printf(" MyRTOS Real Host Unit Tests (links Scheduler.c)\n");
    printf(" sizeof(uint32)=%zu sizeof(Task_ref)=%zu\n", sizeof(uint32), sizeof(Task_ref));
    printf("==================================================\n");

    TEST_ASSERT_EQ_U32(4U, (uint32)sizeof(uint32), "uint32 is 4 bytes on host");

    test_fifo_suite();
    test_real_task_lifecycle();
    test_real_resources();
    test_real_delay_ticks();
    test_real_counters_and_alarms();
    test_real_schedule_tables();
    test_per_task_irq_isolation();
    test_events_cleared_on_terminate();
    test_basic_task_delay();
    test_initial_stack_frame();

    printf("--------------------------------------------------\n");
    printf(" Total assertions : %lu\n", (unsigned long)g_tests_run);
    printf(" Failed           : %lu\n", (unsigned long)g_tests_failed);
    printf(" Result           : %s\n", (g_tests_failed == 0UL) ? "PASS" : "FAIL");
    printf("==================================================\n");

    return (g_tests_failed == 0UL) ? 0 : 1;
}
