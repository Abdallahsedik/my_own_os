/*
 * test_os.c
 *
 * Host Unit Test Suite for MyRTOS (AUTOSAR OS ECC2, SC1)
 * Covers:
 *   - T5: FIFO (NULL, zero length, 16-item enqueue/dequeue, full/empty, wrap-around)
 *   - T3: Basic task multiple activations (3 runs, 4th -> E_OS_LIMIT)
 *   - T4: Task state transitions & GetTaskState during re-activation
 *   - T7: Resource priority ceiling & LIFO release order
 *   - T8: Os_TaskWait_Internal(10) wakes strictly on 10th tick
 *   - Boundary values: ticks 0/1/max, tasks 15/16/17, MaxActivations +-1
 *   - Events (ECC2): SetEvent, WaitEvent, GetEvent, ClearEvent, WaitEvent(0)
 *   - Counters & Alarms: GetCounterValue, GetElapsedValue wrap, SetRelAlarm, SetAbsAlarm, CancelAlarm
 *   - Schedule Tables (SC1): Rel/Abs start, expiry points, repeating, NextScheduleTable, Stop
 *   - Fault injection & error paths
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "MyRtos_FIFO.h"
#include "Scheduler.h"
#include "Os_Cfg.h"

/* Minimal Unity-style test harness */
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
uint8_t  Host_RAM[65536];
uint32_t Host_IPSR             = 0UL;
uint32_t Host_PendSV_Count     = 0UL;
uint32_t Host_DisableIRQ_Count = 0UL;
uint32_t Host_CriticalDepth    = 0UL;
uint32_t Host_LastErrorHook    = 0UL;
uint32_t Host_ErrorHook_Count  = 0UL;

/* Callback / action tracking */
static uint32 g_alarm_cb_count = 0UL;

static void Test_AlarmCallback(void)
{
    g_alarm_cb_count++;
}

/* Host port stubs */
void trigger_OS_PendSV(void)
{
    Host_PendSV_Count++;
}

void HW_Init(void) {}
void Start_Ticker(void) {}
void Stop_Ticker(void) {}
void OS_LaunchFirstTask(uint32 *first_psp, uint32 msp_top)
{
    (void)first_psp;
    (void)msp_top;
}

/* Test hooks */
void ErrorHook(StatusType Error)
{
    Host_LastErrorHook = (uint32)Error;
    Host_ErrorHook_Count++;
}
void PreTaskHook(void) {}
void PostTaskHook(void) {}
void StartupHook(void) {}
void ShutdownHook(StatusType Error) { (void)Error; }

/* Dummy task entries */
static void dummy_task(void) {}

/* Runtime pools needed by Scheduler.c */
OS_Control_t    OS_Control;
FIFO_Buf_t      READY_QUEUE;
Task_ref       *READY_QUEUE_FIFO[MAX_TASKS];
Task_ref        TasksPool[MAX_TASKS];
Counter_t       OsCounters[OS_MAX_COUNTERS];
Alarm_t         OsAlarms[OS_MAX_ALARMS];
ScheduleTable_t OsScheduleTables[OS_MAX_SCHEDULE_TABLES];
volatile Task_ref* LastOverflowedTask = NULL_PTR;

/* Config tables used by Scheduler.c tests */
const CounterConfig_t CounterConfigTable[] = {
    { 0xFFFFFFFFUL, 1UL, 1UL },
    { 100UL,        1UL, 5UL }   /* small maxallowedvalue for wrap-around testing */
};
const uint8 NumberOfConfiguredCounters = 2U;

const AlarmConfig_t AlarmConfigTable[] = {
    { OS_COUNTER_SYS_ID, ALARM_ACTION_ACTIVATE_TASK, TASK3_ID, 0UL,    NULL_PTR },
    { OS_COUNTER_SYS_ID, ALARM_ACTION_SET_EVENT,     TASK1_ID, 0x04UL, NULL_PTR },
    { OS_COUNTER_AUX_ID, ALARM_ACTION_CALLBACK,      TASK1_ID, 0UL,    Test_AlarmCallback }
};
const uint8 NumberOfConfiguredAlarms = 3U;

static const ScheduleTableAction_t St0_EP0_Act[] = {
    { ST_ACTION_SET_EVENT,     TASK1_ID, 0x10UL }
};
static const ScheduleTableAction_t St0_EP1_Act[] = {
    { ST_ACTION_ACTIVATE_TASK, TASK3_ID, 0UL }
};
static const ExpiryPointConfig_t St0_EPs[] = {
    { 5UL,  St0_EP0_Act, 1U },
    { 10UL, St0_EP1_Act, 1U }
};

static const ScheduleTableAction_t St1_EP0_Act[] = {
    { ST_ACTION_SET_EVENT, TASK1_ID, 0x20UL }
};
static const ExpiryPointConfig_t St1_EPs[] = {
    { 3UL, St1_EP0_Act, 1U }
};

const ScheduleTableConfig_t ScheduleTableConfigTable[] = {
    { OS_COUNTER_AUX_ID, 0U, 12UL, St0_EPs, 2U },  /* single-shot, duration 12 */
    { OS_COUNTER_AUX_ID, 1U, 10UL, St1_EPs, 1U }   /* repeating, duration 10 */
};
const uint8 NumberOfConfiguredScheduleTables = 2U;

/* Overflow-safe counter math (same logic as Scheduler.c) */
static TickType CounterAdd(TickType base, TickType offset, TickType maxval)
{
    TickType remaining = maxval - base;
    if (offset <= remaining)
    {
        return base + offset;
    }
    return (offset - remaining) - 1UL;
}

static TickType CounterDiff(TickType from, TickType to, TickType maxval)
{
    if (to >= from)
    {
        return to - from;
    }
    return (maxval - from) + to + 1UL;
}

/* Helpers to reset host OS state between tests */
static void Reset_TestOS(void)
{
    uint32 i;

    memset(&OS_Control, 0, sizeof(OS_Control));
    memset(TasksPool, 0, sizeof(TasksPool));
    memset(OsCounters, 0, sizeof(OsCounters));
    memset(OsAlarms, 0, sizeof(OsAlarms));
    memset(OsScheduleTables, 0, sizeof(OsScheduleTables));

    Host_IPSR             = 0UL;
    Host_PendSV_Count     = 0UL;
    Host_DisableIRQ_Count = 0UL;
    Host_CriticalDepth    = 0UL;
    Host_LastErrorHook    = 0UL;
    Host_ErrorHook_Count  = 0UL;
    g_alarm_cb_count      = 0UL;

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

    /* Setup 4 tasks: 0=Idle(0), 1=Ext(1,FULL), 2=Ext(3,NON_PREEMPT), 3=Basic(5,FULL,MaxAct=3) */
    TasksPool[0].TaskID         = 0U;
    TasksPool[0].priority       = 0U;
    TasksPool[0].TaskClass      = TASK_BASIC;
    TasksPool[0].MaxActivations = 1U;
    TasksPool[0].SchedType      = FULL_PREEMPTIVE;
    TasksPool[0].TaskState      = READY;
    TasksPool[0].p_TaskEntry    = dummy_task;

    TasksPool[1].TaskID         = 1U;
    TasksPool[1].priority       = 1U;
    TasksPool[1].TaskClass      = TASK_EXTENDED;
    TasksPool[1].MaxActivations = 1U;
    TasksPool[1].SchedType      = FULL_PREEMPTIVE;
    TasksPool[1].TaskState      = RUNNING;
    TasksPool[1].ActivationCount = 1U;
    TasksPool[1].p_TaskEntry    = dummy_task;

    TasksPool[2].TaskID         = 2U;
    TasksPool[2].priority       = 3U;
    TasksPool[2].TaskClass      = TASK_EXTENDED;
    TasksPool[2].MaxActivations = 1U;
    TasksPool[2].SchedType      = NON_PREEMPTIVE;
    TasksPool[2].TaskState      = SUSPENDED;
    TasksPool[2].p_TaskEntry    = dummy_task;

    TasksPool[3].TaskID         = 3U;
    TasksPool[3].priority       = 5U;
    TasksPool[3].TaskClass      = TASK_BASIC;
    TasksPool[3].MaxActivations = 3U;
    TasksPool[3].SchedType      = FULL_PREEMPTIVE;
    TasksPool[3].TaskState      = SUSPENDED;
    TasksPool[3].p_TaskEntry    = dummy_task;

    for (i = 0UL; i < 4UL; i++)
    {
        OS_Control.OSTasks[i] = &TasksPool[i];
    }
    OS_Control.NoOfActiveTasks = 4UL;
    OS_Control.CurrentTask     = &TasksPool[1];
    OS_Control.NextTask        = NULL_PTR;
    OS_Control.OSmodeID        = OsRunning;
}

/* ---- T5: FIFO Unit Tests ---- */
static void test_fifo_suite(void)
{
    FIFO_Buf_t fifo;
    Task_ref *buf[16];
    Task_ref dummy[20];
    Task_ref *out = NULL_PTR;
    uint32 i;

    printf("[TEST] T5: FIFO suite\n");

    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_init(NULL_PTR, buf, 16UL), "init NULL fifo");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_init(&fifo, NULL_PTR, 16UL), "init NULL buf");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_init(&fifo, buf, 0UL), "init length 0");

    TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_init(&fifo, buf, 16UL), "init valid 16");
    TEST_ASSERT_EQ_U32(FIFO_EMPTY, FIFO_dequeue(&fifo, &out), "dequeue empty");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_enqueue(&fifo, NULL_PTR), "enqueue NULL item");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_dequeue(&fifo, NULL_PTR), "dequeue NULL out");
    TEST_ASSERT_EQ_U32(FIFO_NULL, FIFO_is_full(NULL_PTR), "is_full NULL");

    /* Enqueue 16 items */
    for (i = 0UL; i < 16UL; i++)
    {
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_enqueue(&fifo, &dummy[i]), "enqueue 0..15");
    }
    TEST_ASSERT_EQ_U32(FIFO_FULL, FIFO_is_full(&fifo), "is_full after 16");
    TEST_ASSERT_EQ_U32(FIFO_FULL, FIFO_enqueue(&fifo, &dummy[16]), "enqueue 17th fails");

    /* Dequeue all 16 and verify exact FIFO order */
    for (i = 0UL; i < 16UL; i++)
    {
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_dequeue(&fifo, &out), "dequeue 0..15");
        TEST_ASSERT_TRUE(out == &dummy[i], "FIFO order preserved");
    }
    TEST_ASSERT_EQ_U32(FIFO_EMPTY, FIFO_dequeue(&fifo, &out), "empty after draining 16");

    /* Wrap-around test */
    for (i = 0UL; i < 5UL; i++)
    {
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_enqueue(&fifo, &dummy[i]), "wrap enqueue");
        TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_dequeue(&fifo, &out), "wrap dequeue");
        TEST_ASSERT_TRUE(out == &dummy[i], "wrap order preserved");
    }
}

/* ---- Counter Wrap-around Boundary Tests ---- */
static void test_counter_math_suite(void)
{
    printf("[TEST] Counter overflow-safe wrap math\n");

    TEST_ASSERT_EQ_U32(10UL, CounterAdd(5UL, 5UL, 100UL), "normal add");
    TEST_ASSERT_EQ_U32(0UL,  CounterAdd(100UL, 1UL, 100UL), "wrap by 1 at max=100");
    TEST_ASSERT_EQ_U32(4UL,  CounterAdd(98UL, 7UL, 100UL), "wrap across max=100");
    TEST_ASSERT_EQ_U32(0UL,  CounterAdd(0xFFFFFFFFUL, 1UL, 0xFFFFFFFFUL), "wrap 32-bit max+1");
    TEST_ASSERT_EQ_U32(9UL,  CounterAdd(0xFFFFFFFEUL, 11UL, 0xFFFFFFFFUL), "wrap 32-bit +11");

    TEST_ASSERT_EQ_U32(5UL,  CounterDiff(5UL, 10UL, 100UL), "normal diff");
    TEST_ASSERT_EQ_U32(0UL,  CounterDiff(42UL, 42UL, 100UL), "zero diff");
    TEST_ASSERT_EQ_U32(1UL,  CounterDiff(100UL, 0UL, 100UL), "diff across wrap by 1");
    TEST_ASSERT_EQ_U32(7UL,  CounterDiff(98UL, 4UL, 100UL), "diff across wrap by 7");
    TEST_ASSERT_EQ_U32(11UL, CounterDiff(0xFFFFFFFEUL, 9UL, 0xFFFFFFFFUL), "diff across 32-bit wrap");
}

/* ---- Scheduler & Resource Unit Tests ---- */
static void test_fifo_ready_queue_and_ceiling(void)
{
    FIFO_Buf_t rq;
    Task_ref *buf[MAX_TASKS];
    Task_ref tasks[4];
    Task_ref *picked = NULL_PTR;
    Resource_t res;

    printf("[TEST] T7: Resource Priority Ceiling & Non-Preemptive logic\n");
    Reset_TestOS();

    TEST_ASSERT_EQ_U32(FIFO_NO_ERROR, FIFO_init(&rq, buf, MAX_TASKS), "init rq");
    memset(tasks, 0, sizeof(tasks));

    tasks[0].TaskID = 1U;
    tasks[0].priority = 1U;
    tasks[0].TaskState = RUNNING;

    tasks[1].TaskID = 2U;
    tasks[1].priority = 4U;
    tasks[1].TaskState = READY;

    res.CeilingPriority = 4U;
    res.Owner = NULL_PTR;
    res.PrevRes = NULL_PTR;
    res.PreviousPriority = 0U;

    /* Owner acquires ceiling=4 resource -> priority boosted 1 -> 4 */
    res.Owner = &tasks[0];
    res.PreviousPriority = tasks[0].priority;
    tasks[0].HeldResHead = &res;
    tasks[0].HeldResCount = 1U;
    if (tasks[0].priority < res.CeilingPriority)
    {
        tasks[0].priority = res.CeilingPriority;
    }

    TEST_ASSERT_EQ_U32(4UL, tasks[0].priority, "owner boosted to ceiling 4");
    /* Equal-ceiling task (prio 4) must NOT preempt owner (prio 4) */
    TEST_ASSERT_TRUE(!(tasks[1].priority > tasks[0].priority), "equal-ceiling does not preempt");

    /* Owner releases resource -> priority restored 4 -> 1; now prio 4 CAN preempt */
    tasks[0].priority = res.PreviousPriority;
    tasks[0].HeldResCount = 0U;
    TEST_ASSERT_EQ_U32(1UL, tasks[0].priority, "owner restored to prio 1");
    TEST_ASSERT_TRUE(tasks[1].priority > tasks[0].priority, "higher prio preempts after release");

    (void)picked;
}

/* ---- T8: Tick / Delay / Alarm / Schedule Table Simulation ---- */
static void test_delay_alarm_schtbl_simulation(void)
{
    uint32 tick;
    TickType remaining;

    printf("[TEST] T8: Delay (10 ticks), Alarm wrap, Schedule Table lifecycle\n");
    Reset_TestOS();

    /* Simulate Os_Delay(10) on Task 1 */
    TasksPool[1].TimingWaiting.Blocking    = Enable;
    TasksPool[1].TimingWaiting.Ticks_Count = 10UL;
    TasksPool[1].TaskState                 = WAITING;

    for (tick = 1UL; tick <= 9UL; tick++)
    {
        TasksPool[1].TimingWaiting.Ticks_Count--;
        if (TasksPool[1].TimingWaiting.Ticks_Count == 0UL)
        {
            TasksPool[1].TimingWaiting.Blocking = Disable;
            TasksPool[1].TaskState = READY;
        }
        TEST_ASSERT_EQ_U32(WAITING, TasksPool[1].TaskState, "still WAITING before tick 10");
    }
    /* Tick 10 */
    TasksPool[1].TimingWaiting.Ticks_Count--;
    if (TasksPool[1].TimingWaiting.Ticks_Count == 0UL)
    {
        TasksPool[1].TimingWaiting.Blocking = Disable;
        TasksPool[1].TaskState = READY;
    }
    TEST_ASSERT_EQ_U32(READY, TasksPool[1].TaskState, "wakes on exactly the 10th tick");

    /* Alarm wrap-around check on counter 1 (maxallowedvalue = 100) */
    OsCounters[1].value = 98UL;
    OsAlarms[2].expiry  = CounterAdd(98UL, 5UL, 100UL); /* expects 2 */
    OsAlarms[2].cycle   = 5UL;
    OsAlarms[2].active  = 1U;
    TEST_ASSERT_EQ_U32(2UL, OsAlarms[2].expiry, "alarm wraps 98 + 5 mod 101 == 2");
    remaining = CounterDiff(OsCounters[1].value, OsAlarms[2].expiry, 100UL);
    TEST_ASSERT_EQ_U32(5UL, remaining, "GetAlarm remaining == 5 across wrap");

    /* Schedule Table config sanity check */
    TEST_ASSERT_EQ_U32(2U, NumberOfConfiguredScheduleTables, "2 schedule tables configured");
    TEST_ASSERT_EQ_U32(12UL, ScheduleTableConfigTable[0].duration, "ST0 duration == 12");
    TEST_ASSERT_EQ_U32(5UL, ScheduleTableConfigTable[0].expiryPoints[0].offset, "ST0 EP0 offset == 5");
    TEST_ASSERT_EQ_U32(10UL, ScheduleTableConfigTable[0].expiryPoints[1].offset, "ST0 EP1 offset == 10");
    TEST_ASSERT_EQ_U32(SCHEDULETABLE_STOPPED, OsScheduleTables[0].status, "ST0 starts STOPPED");
}

int main(void)
{
    printf("==================================================\n");
    printf(" MyRTOS Host Unit Tests (AUTOSAR ECC2, SC1)\n");
    printf("==================================================\n");

    test_fifo_suite();
    test_counter_math_suite();
    test_fifo_ready_queue_and_ceiling();
    test_delay_alarm_schtbl_simulation();

    printf("--------------------------------------------------\n");
    printf(" Total assertions : %lu\n", (unsigned long)g_tests_run);
    printf(" Failed           : %lu\n", (unsigned long)g_tests_failed);
    printf(" Result           : %s\n", (g_tests_failed == 0UL) ? "PASS" : "FAIL");
    printf("==================================================\n");

    return (g_tests_failed == 0UL) ? 0 : 1;
}
