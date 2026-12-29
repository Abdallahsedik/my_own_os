/*
 * OS.c
 *
 *  Created on: Oct 2, 2026
 *      Author: pc
 */

#include "OS.h"
#include "MyRtos_FIFO.h"

Task_ref TasksPool[MAX_TASKS];
Resource_t OsResources[OS_MAX_RESOURCES];

extern FIFO_Buf_t READY_QUEUE;
extern Task_ref *READY_QUEUE_FIFO[];
extern Counter_t OsCounters[OS_MAX_COUNTERS];
extern Alarm_t OsAlarms[OS_MAX_ALARMS];
extern ScheduleTable_t OsScheduleTables[OS_MAX_SCHEDULE_TABLES];

/* Hook diagnostic variables (inspectable in debugger) */
volatile StatusType g_os_last_error     = E_OK;
volatile uint32     g_os_error_count    = 0UL;
volatile StatusType g_os_shutdown_error = E_OK;
volatile uint8      g_os_startup_called = 0U;

/* Bounded string copy helper (avoids unbounded strcpy; MISRA compliant) */
static void Os_CopyTaskName(char *dst, const char *src, uint32 max_len)
{
    uint32 i = 0UL;

    if ((dst == NULL_PTR) || (max_len == 0UL))
    {
        return;
    }

    if (src != NULL_PTR)
    {
        while ((i < (max_len - 1UL)) && (src[i] != '\0'))
        {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

/* Report error hook when invoked directly from ISR / pre-OS context */
static StatusType Os_CheckAndReportError(StatusType status)
{
    if (status != E_OK)
    {
        ErrorHook(status);
    }
    return status;
}

/* ---- Weak default OSEK/AUTOSAR Hooks (record diagnostics; override in app if needed) ---- */
__attribute__((weak)) void ErrorHook(StatusType Error)
{
    g_os_last_error = Error;
    g_os_error_count++;
}

__attribute__((weak)) void PreTaskHook(void)
{
}

__attribute__((weak)) void PostTaskHook(void)
{
}

__attribute__((weak)) void StartupHook(void)
{
    g_os_startup_called = 1U;
}

__attribute__((weak)) void ShutdownHook(StatusType Error)
{
    g_os_shutdown_error = Error;
}

/* O(1) internal helper: TaskType -> TCB */
Task_ref* Os_GetTask(TaskType TaskID)
{
    if (TaskID >= MAX_TASKS)
    {
        return NULL_PTR;
    }
    return OS_Control.TaskByID[TaskID];
}

StatusType ActivateTask(TaskType TaskID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_ActivateTask_Internal(TaskID));
    }
    return OS_SVC_Call(SVC_Activatetask, (os_addr_t)TaskID, 0U, 0U);
}

StatusType TerminateTask(void)
{
    StatusType status;

    if (OS_GetIPSR() != 0UL)
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    if (OS_Control.CurrentTask == NULL_PTR)
    {
        return Os_CheckAndReportError(E_OS_STATE);
    }

    status = OS_SVC_Call(SVC_terminateTask, 0U, 0U, 0U);
    if (status != E_OK)
    {
        return status;
    }

    ShutdownOS(E_OS_ILLEGAL);
    for (;;)
    {
        /* unreachable */
    }
}

StatusType ChainTask(TaskType TaskID)
{
    StatusType status;

    if (OS_GetIPSR() != 0UL)
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    if (OS_Control.CurrentTask == NULL_PTR)
    {
        return Os_CheckAndReportError(E_OS_STATE);
    }

    status = OS_SVC_Call(SVC_ChainTask, (os_addr_t)TaskID, 0U, 0U);
    if (status != E_OK)
    {
        return status;
    }

    ShutdownOS(E_OS_ILLEGAL);
    for (;;)
    {
        /* unreachable */
    }
}

StatusType GetTaskID(TaskRefType TaskID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetTaskID_Internal(TaskID));
    }
    return OS_SVC_Call(SVC_GetTaskID, (os_addr_t)TaskID, 0U, 0U);
}

StatusType TaskWait(TaskType TaskID, uint32 NoTicks)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_TaskWaitingTime, (os_addr_t)TaskID, (os_addr_t)NoTicks, 0U);
}

StatusType Os_Delay(uint32 NoTicks)
{
    if (OS_Control.CurrentTask == NULL_PTR)
    {
        return Os_CheckAndReportError(E_OS_STATE);
    }
    return TaskWait(OS_Control.CurrentTask->TaskID, NoTicks);
}

StatusType GetTaskState(TaskType TaskID, TaskStateRefType State)
{
    const Task_ref* Task = Os_GetTask(TaskID);

    if ((Task == NULL_PTR) || (State == NULL_PTR))
    {
        return Os_CheckAndReportError(E_OS_ID);
    }
    *State = Task->TaskState;
    return E_OK;
}

void StartOS(AppModeType Mode)
{
    StatusType status;
    (void)Mode;

    status = Start_OS();
    if (status != E_OK)
    {
        ShutdownOS(status);
    }
}

StatusType Start_OS(void)
{
    uint8 iterator = 0U;
    uint8 t = 0U;
    StatusType Error_Status = E_OK;

    if ((NumberOfConfiguredTasks > MAX_TASKS) ||
        (NumberOfConfiguredResources > OS_MAX_RESOURCES) ||
        (NumberOfConfiguredCounters > OS_MAX_COUNTERS) ||
        (NumberOfConfiguredAlarms > OS_MAX_ALARMS) ||
        (NumberOfConfiguredScheduleTables > OS_MAX_SCHEDULE_TABLES))
    {
        return E_OS_LIMIT;
    }

    OS_Control.OSmodeID = OSsuspend;
    OS_Control.FirstTaskLaunched = 0U;
    OS_Control.ReadyBitmap = 0UL;
    OS_Control.NoOfActiveTasks = 0UL;

    for (t = 0U; t < MAX_TASKS; t++)
    {
        OS_Control.TaskByID[t] = NULL_PTR;
    }
    for (t = 0U; t < OS_MAX_PRIORITIES; t++)
    {
        OS_Control.ReadyHead[t] = NULL_PTR;
        OS_Control.ReadyTail[t] = NULL_PTR;
    }

    Error_Status = MYRTOS_Create_MainStack();
    if (Error_Status != E_OK)
    {
        return Error_Status;
    }

    if (FIFO_init(&READY_QUEUE, READY_QUEUE_FIFO, MAX_TASKS) != FIFO_NO_ERROR)
    {
        return E_OS_STATE;
    }

    /* Initialize configured OSEK/AUTOSAR counters */
    for (iterator = 0U; iterator < NumberOfConfiguredCounters; iterator++)
    {
        OsCounters[iterator].value           = 0UL;
        OsCounters[iterator].maxallowedvalue = CounterConfigTable[iterator].maxallowedvalue;
        OsCounters[iterator].ticksperbase    = CounterConfigTable[iterator].ticksperbase;
        OsCounters[iterator].mincycle        = CounterConfigTable[iterator].mincycle;
    }

    /* Initialize configured OSEK/AUTOSAR alarms */
    for (iterator = 0U; iterator < NumberOfConfiguredAlarms; iterator++)
    {
        OsAlarms[iterator].active    = 0U;
        OsAlarms[iterator].counterId = AlarmConfigTable[iterator].counterId;
        OsAlarms[iterator].expiry    = 0UL;
        OsAlarms[iterator].cycle     = 0UL;
        OsAlarms[iterator].action    = AlarmConfigTable[iterator].action;
        OsAlarms[iterator].taskId    = AlarmConfigTable[iterator].taskId;
        OsAlarms[iterator].eventMask = AlarmConfigTable[iterator].eventMask;
        OsAlarms[iterator].callback  = AlarmConfigTable[iterator].callback;
    }

    /* Initialize configured AUTOSAR SC1 schedule tables */
    for (iterator = 0U; iterator < NumberOfConfiguredScheduleTables; iterator++)
    {
        OsScheduleTables[iterator].status         = SCHEDULETABLE_STOPPED;
        OsScheduleTables[iterator].counterId      = ScheduleTableConfigTable[iterator].counterId;
        OsScheduleTables[iterator].repeating      = ScheduleTableConfigTable[iterator].repeating;
        OsScheduleTables[iterator].duration       = ScheduleTableConfigTable[iterator].duration;
        OsScheduleTables[iterator].startTick      = 0UL;
        OsScheduleTables[iterator].nextExpiryTick = 0UL;
        OsScheduleTables[iterator].nextExpiryIdx  = 0U;
        OsScheduleTables[iterator].waitingFinal   = 0U;
        OsScheduleTables[iterator].nextTableId    = INVALID_SCHEDULETABLE;
    }

    /* Create tasks from config table */
    for (iterator = 0U; iterator < NumberOfConfiguredTasks; iterator++)
    {
        Task_ref* NewTask = &TasksPool[iterator];

        if (TaskConfigTable[iterator].Priority >= OS_MAX_PRIORITIES)
        {
            return E_OS_VALUE;
        }

        Os_CopyTaskName(NewTask->TaskName, TaskConfigTable[iterator].TaskName, OS_TASK_NAME_MAX_LEN);
        NewTask->priority                  = TaskConfigTable[iterator].Priority;
        NewTask->basePriority              = TaskConfigTable[iterator].Priority;
        NewTask->p_TaskEntry               = TaskConfigTable[iterator].TaskEntry;
        NewTask->Stack_Size                = TaskConfigTable[iterator].StackSize;
        NewTask->TaskClass                 = TaskConfigTable[iterator].Class;
        NewTask->SchedType                 = TaskConfigTable[iterator].SchedType;
        NewTask->HeldResCount              = 0U;
        NewTask->HeldResHead               = NULL_PTR;
        NewTask->EventsSet                 = 0UL;
        NewTask->EventsWait                = 0UL;
        NewTask->Restarted                 = 0U;
        NewTask->NextReady                 = NULL_PTR;
        NewTask->IrqAllDisabled            = 0U;
        NewTask->IrqSuspendAllCnt          = 0U;
        NewTask->IrqSuspendOSCnt           = 0U;
        NewTask->IrqAllSavedBasepri        = 0UL;
        NewTask->IrqSuspendAllSavedBasepri = 0UL;
        NewTask->IrqSuspendOSSavedBasepri  = 0UL;
        NewTask->CurrentBasepri            = 0UL;

        if (NewTask->TaskClass == TASK_BASIC)
        {
            NewTask->MaxActivations = TaskConfigTable[iterator].MaxActivations;
        }
        else
        {
            NewTask->MaxActivations = 1U;
        }

        Error_Status = MYRTOS_Create_task(NewTask);
        if (Error_Status != E_OK)
        {
            return Error_Status;
        }

        if (TaskConfigTable[iterator].AutoStart != 0U)
        {
            (void)ActivateTask(NewTask->TaskID);
        }
    }

    /* Initialize configured OSEK resources and verify ceiling priorities */
    for (iterator = 0U; iterator < NumberOfConfiguredResources; iterator++)
    {
        uint8 ceiling = ResourceConfigTable[iterator].CeilingPriority;
        uint32 mask   = ResourceConfigTable[iterator].AccessMask;

        if (ceiling >= OS_MAX_PRIORITIES)
        {
            return E_OS_VALUE;
        }

        /* Verify ceiling covers every task authorized to acquire this resource */
        for (t = 0U; t < NumberOfConfiguredTasks; t++)
        {
            if (((mask & (1UL << t)) != 0UL) && (TasksPool[t].basePriority > ceiling))
            {
                return E_OS_VALUE;
            }
        }

        OsResources[iterator].CeilingPriority  = ceiling;
        OsResources[iterator].AccessMask       = mask;
        OsResources[iterator].Owner            = NULL_PTR;
        OsResources[iterator].PreviousPriority = 0U;
        OsResources[iterator].PrevRes          = NULL_PTR;
    }

    /* Start OS sequence */
    OS_Control.OSmodeID = OsRunning;
    OS_Control.CurrentTask = IDLE_Task;
    OS_Control.CurrentTask->TaskState = RUNNING;

    Decide_whatNext();
    if (OS_Control.NextTask != NULL_PTR)
    {
        OS_Control.CurrentTask = OS_Control.NextTask;
        OS_Control.NextTask = NULL_PTR;
    }

    StartupHook();
    PreTaskHook();

    HW_Init();
    /* Ticker is started inside SVC_StartOS right before OS_LaunchFirstTask (eliminates boot race) */
    MYRTOS_OS_SVC_Set(SVC_StartOS);

    ShutdownOS(E_OS_ILLEGAL);
    return E_OS_ILLEGAL;
}

StatusType GetResource(ResourceType ResID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetResource_Internal(ResID));
    }
    return OS_SVC_Call(SVC_GetResource, (os_addr_t)ResID, 0U, 0U);
}

StatusType ReleaseResource(ResourceType ResID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_ReleaseResource_Internal(ResID));
    }
    return OS_SVC_Call(SVC_ReleaseResource, (os_addr_t)ResID, 0U, 0U);
}

void ShutdownOS(StatusType Error)
{
    if (OS_GetIPSR() != 0UL)
    {
        OS_DisableIRQ();
        OS_Control.OSmodeID = OSsuspend;
        Stop_Ticker();
        ShutdownHook(Error);
        for (;;)
        {
            /* OS halted */
        }
    }
    else
    {
        (void)OS_SVC_Call(SVC_ShutdownOS, (os_addr_t)Error, 0U, 0U);
        for (;;)
        {
            /* OS halted */
        }
    }
}

StatusType Schedule(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_Schedule, 0U, 0U, 0U);
}

/* ---- Events (ECC2) ---- */

StatusType SetEvent(TaskType TaskID, EventMaskType Mask)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_SetEvent_Internal(TaskID, Mask));
    }
    return OS_SVC_Call(SVC_SetEvent, (os_addr_t)TaskID, (os_addr_t)Mask, 0U);
}

StatusType ClearEvent(EventMaskType Mask)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_ClearEvent, (os_addr_t)Mask, 0U, 0U);
}

StatusType GetEvent(TaskType TaskID, EventMaskRefType Event)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetEvent_Internal(TaskID, Event));
    }
    return OS_SVC_Call(SVC_GetEvent, (os_addr_t)TaskID, (os_addr_t)Event, 0U);
}

StatusType WaitEvent(EventMaskType Mask)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_WaitEvent, (os_addr_t)Mask, 0U, 0U);
}

/* ---- Counters & Alarms ---- */

StatusType GetCounterValue(CounterType CounterID, TickRefType Value)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetCounterValue_Internal(CounterID, Value));
    }
    return OS_SVC_Call(SVC_GetCounterValue, (os_addr_t)CounterID, (os_addr_t)Value, 0U);
}

StatusType GetElapsedValue(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetElapsedValue_Internal(CounterID, Value, ElapsedValue));
    }
    return OS_SVC_Call(SVC_GetElapsedValue, (os_addr_t)CounterID, (os_addr_t)Value, (os_addr_t)ElapsedValue);
}

StatusType IncrementCounter(CounterType CounterID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_IncrementCounter_Internal(CounterID));
    }
    return OS_SVC_Call(SVC_IncrementCounter, (os_addr_t)CounterID, 0U, 0U);
}

StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetAlarmBase_Internal(AlarmID, Info));
    }
    return OS_SVC_Call(SVC_GetAlarmBase, (os_addr_t)AlarmID, (os_addr_t)Info, 0U);
}

StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetAlarm_Internal(AlarmID, Tick));
    }
    return OS_SVC_Call(SVC_GetAlarm, (os_addr_t)AlarmID, (os_addr_t)Tick, 0U);
}

StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_SetRelAlarm_Internal(AlarmID, increment, cycle));
    }
    return OS_SVC_Call(SVC_SetRelAlarm, (os_addr_t)AlarmID, (os_addr_t)increment, (os_addr_t)cycle);
}

StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_SetAbsAlarm_Internal(AlarmID, start, cycle));
    }
    return OS_SVC_Call(SVC_SetAbsAlarm, (os_addr_t)AlarmID, (os_addr_t)start, (os_addr_t)cycle);
}

StatusType CancelAlarm(AlarmType AlarmID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_CancelAlarm_Internal(AlarmID));
    }
    return OS_SVC_Call(SVC_CancelAlarm, (os_addr_t)AlarmID, 0U, 0U);
}

/* ---- Schedule Tables (AUTOSAR SC1) ---- */

StatusType StartScheduleTableRel(ScheduleTableType ScheduleTableID, TickType Offset)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_StartScheduleTableRel_Internal(ScheduleTableID, Offset));
    }
    return OS_SVC_Call(SVC_StartScheduleTableRel, (os_addr_t)ScheduleTableID, (os_addr_t)Offset, 0U);
}

StatusType StartScheduleTableAbs(ScheduleTableType ScheduleTableID, TickType Start)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_StartScheduleTableAbs_Internal(ScheduleTableID, Start));
    }
    return OS_SVC_Call(SVC_StartScheduleTableAbs, (os_addr_t)ScheduleTableID, (os_addr_t)Start, 0U);
}

StatusType StopScheduleTable(ScheduleTableType ScheduleTableID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_StopScheduleTable_Internal(ScheduleTableID));
    }
    return OS_SVC_Call(SVC_StopScheduleTable, (os_addr_t)ScheduleTableID, 0U, 0U);
}

StatusType NextScheduleTable(ScheduleTableType ScheduleTableID_From,
                             ScheduleTableType ScheduleTableID_To)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_NextScheduleTable_Internal(ScheduleTableID_From,
                                                                    ScheduleTableID_To));
    }
    return OS_SVC_Call(SVC_NextScheduleTable,
                       (os_addr_t)ScheduleTableID_From,
                       (os_addr_t)ScheduleTableID_To,
                       0U);
}

StatusType GetScheduleTableStatus(ScheduleTableType ScheduleTableID,
                                  ScheduleTableStatusRefType ScheduleStatus)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetScheduleTableStatus_Internal(ScheduleTableID,
                                                                         ScheduleStatus));
    }
    return OS_SVC_Call(SVC_GetScheduleTableStatus,
                       (os_addr_t)ScheduleTableID,
                       (os_addr_t)ScheduleStatus,
                       0U);
}

/* ---- Interrupt Control Services (routed through SVC from unprivileged tasks) ---- */

void DisableAllInterrupts(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        Os_DisableAllInterrupts_Internal();
    }
    else
    {
        (void)OS_SVC_Call(SVC_DisableAllInterrupts, 0U, 0U, 0U);
    }
}

void EnableAllInterrupts(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        Os_EnableAllInterrupts_Internal();
    }
    else
    {
        (void)OS_SVC_Call(SVC_EnableAllInterrupts, 0U, 0U, 0U);
    }
}

void SuspendAllInterrupts(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        Os_SuspendAllInterrupts_Internal();
    }
    else
    {
        (void)OS_SVC_Call(SVC_SuspendAllInterrupts, 0U, 0U, 0U);
    }
}

void ResumeAllInterrupts(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        Os_ResumeAllInterrupts_Internal();
    }
    else
    {
        (void)OS_SVC_Call(SVC_ResumeAllInterrupts, 0U, 0U, 0U);
    }
}

void SuspendOSInterrupts(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        Os_SuspendOSInterrupts_Internal();
    }
    else
    {
        (void)OS_SVC_Call(SVC_SuspendOSInterrupts, 0U, 0U, 0U);
    }
}

void ResumeOSInterrupts(void)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        Os_ResumeOSInterrupts_Internal();
    }
    else
    {
        (void)OS_SVC_Call(SVC_ResumeOSInterrupts, 0U, 0U, 0U);
    }
}
