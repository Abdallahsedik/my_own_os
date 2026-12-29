/*
 * OS.c
 *
 *  Created on: Oct 2, 2026
 *      Author: pc
 */

#include "OS.h"
#include "MyRtos_FIFO.h"

Task_ref TasksPool[MAX_TASKS];
extern FIFO_Buf_t READY_QUEUE;
extern Task_ref *READY_QUEUE_FIFO[];
extern Counter_t OsCounters[OS_MAX_COUNTERS];
extern Alarm_t OsAlarms[OS_MAX_ALARMS];
extern ScheduleTable_t OsScheduleTables[OS_MAX_SCHEDULE_TABLES];

/* Interrupt nesting state */
static uint32 s_all_irq_primask = 0UL;
static uint32 s_suspend_all_primask = 0UL;
static uint32 s_suspend_all_cnt = 0UL;
static uint32 s_suspend_os_primask = 0UL;
static uint32 s_suspend_os_cnt = 0UL;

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

/* ---- Weak default OSEK/AUTOSAR Hooks (override in application code if needed) ---- */
__attribute__((weak)) void ErrorHook(StatusType Error)
{
    (void)Error;
}

__attribute__((weak)) void PreTaskHook(void)
{
}

__attribute__((weak)) void PostTaskHook(void)
{
}

__attribute__((weak)) void StartupHook(void)
{
}

__attribute__((weak)) void ShutdownHook(StatusType Error)
{
    (void)Error;
}

/* internal helper: TaskType -> TCB */
Task_ref* Os_GetTask(TaskType TaskID)
{
    uint32 i;

    if (TaskID == INVALID_TASK)
    {
        return NULL_PTR;
    }
    for (i = 0UL; i < OS_Control.NoOfActiveTasks; i++)
    {
        if (OS_Control.OSTasks[i]->TaskID == TaskID)
        {
            return OS_Control.OSTasks[i];
        }
    }
    return NULL_PTR;
}

StatusType ActivateTask(TaskType TaskID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_ActivateTask_Internal(TaskID));
    }
    return OS_SVC_Call(SVC_Activatetask, (uint32)TaskID, 0UL, 0UL);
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

    status = OS_SVC_Call(SVC_terminateTask, 0UL, 0UL, 0UL);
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

    status = OS_SVC_Call(SVC_ChainTask, (uint32)TaskID, 0UL, 0UL);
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
    return OS_SVC_Call(SVC_GetTaskID, (uint32)TaskID, 0UL, 0UL);
}

StatusType TaskWait(TaskType TaskID, uint32 NoTicks)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_TaskWaitingTime, (uint32)TaskID, NoTicks, 0UL);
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
    Task_ref* Task = Os_GetTask(TaskID);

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
    StatusType Error_Status = E_OK;

    if ((NumberOfConfiguredTasks > MAX_TASKS) ||
        (NumberOfConfiguredCounters > OS_MAX_COUNTERS) ||
        (NumberOfConfiguredAlarms > OS_MAX_ALARMS) ||
        (NumberOfConfiguredScheduleTables > OS_MAX_SCHEDULE_TABLES))
    {
        return E_OS_LIMIT;
    }

    OS_Control.OSmodeID = OSsuspend;
    Error_Status = MYRTOS_Create_MainStack();
    if (Error_Status != E_OK)
    {
        return Error_Status;
    }

    if (FIFO_init(&READY_QUEUE, READY_QUEUE_FIFO, MAX_TASKS) != FIFO_NO_ERROR)
    {
        OS_DisableIRQ();
        for (;;)
        {
            /* fatal init error */
        }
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

        Os_CopyTaskName(NewTask->TaskName, TaskConfigTable[iterator].TaskName, OS_TASK_NAME_MAX_LEN);
        NewTask->priority     = TaskConfigTable[iterator].Priority;
        NewTask->p_TaskEntry  = TaskConfigTable[iterator].TaskEntry;
        NewTask->Stack_Size   = TaskConfigTable[iterator].StackSize;
        NewTask->TaskClass    = TaskConfigTable[iterator].Class;
        NewTask->SchedType    = TaskConfigTable[iterator].SchedType;
        NewTask->HeldResCount = 0U;
        NewTask->HeldResHead  = NULL_PTR;
        NewTask->EventsSet    = 0UL;
        NewTask->EventsWait   = 0UL;
        NewTask->Restarted    = 0U;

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

    /* Start OS sequence */
    OS_Control.OSmodeID = OsRunning;
    OS_Control.CurrentTask = IDLE_Task;
    OS_Control.CurrentTask->TaskState = RUNNING;

    MYRTOS_Update_Sch_teble();
    Decide_whatNext();
    if (OS_Control.NextTask != NULL_PTR)
    {
        OS_Control.CurrentTask = OS_Control.NextTask;
        OS_Control.NextTask = NULL_PTR;
    }

    StartupHook();
    PreTaskHook();

    HW_Init();
    Start_Ticker();

    MYRTOS_OS_SVC_Set(SVC_StartOS);

    ShutdownOS(E_OS_ILLEGAL);
    return E_OS_ILLEGAL;
}

StatusType GetResource(Resource_t* Res)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetResource_Internal(Res));
    }
    return OS_SVC_Call(SVC_AquireMutex, (uint32)Res, 0UL, 0UL);
}

StatusType ReleaseResource(Resource_t* Res)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_ReleaseResource_Internal(Res));
    }
    return OS_SVC_Call(SVC_ReleaseMutex, (uint32)Res, 0UL, 0UL);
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
        (void)OS_SVC_Call(SVC_ShutdownOS, (uint32)Error, 0UL, 0UL);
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
    return OS_SVC_Call(SVC_Schedule, 0UL, 0UL, 0UL);
}

/* ---- Events (ECC2) ---- */

StatusType SetEvent(TaskType TaskID, EventMaskType Mask)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_SetEvent_Internal(TaskID, Mask));
    }
    return OS_SVC_Call(SVC_SetEvent, (uint32)TaskID, (uint32)Mask, 0UL);
}

StatusType ClearEvent(EventMaskType Mask)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_ClearEvent, (uint32)Mask, 0UL, 0UL);
}

StatusType GetEvent(TaskType TaskID, EventMaskRefType Event)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetEvent_Internal(TaskID, Event));
    }
    return OS_SVC_Call(SVC_GetEvent, (uint32)TaskID, (uint32)Event, 0UL);
}

StatusType WaitEvent(EventMaskType Mask)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(E_OS_CALLEVEL);
    }
    return OS_SVC_Call(SVC_WaitEvent, (uint32)Mask, 0UL, 0UL);
}

/* ---- Counters & Alarms ---- */

StatusType GetCounterValue(CounterType CounterID, TickRefType Value)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetCounterValue_Internal(CounterID, Value));
    }
    return OS_SVC_Call(SVC_GetCounterValue, (uint32)CounterID, (uint32)Value, 0UL);
}

StatusType GetElapsedValue(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetElapsedValue_Internal(CounterID, Value, ElapsedValue));
    }
    return OS_SVC_Call(SVC_GetElapsedValue, (uint32)CounterID, (uint32)Value, (uint32)ElapsedValue);
}

StatusType IncrementCounter(CounterType CounterID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_IncrementCounter_Internal(CounterID));
    }
    return OS_SVC_Call(SVC_IncrementCounter, (uint32)CounterID, 0UL, 0UL);
}

StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetAlarmBase_Internal(AlarmID, Info));
    }
    return OS_SVC_Call(SVC_GetAlarmBase, (uint32)AlarmID, (uint32)Info, 0UL);
}

StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_GetAlarm_Internal(AlarmID, Tick));
    }
    return OS_SVC_Call(SVC_GetAlarm, (uint32)AlarmID, (uint32)Tick, 0UL);
}

StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_SetRelAlarm_Internal(AlarmID, increment, cycle));
    }
    return OS_SVC_Call(SVC_SetRelAlarm, (uint32)AlarmID, (uint32)increment, (uint32)cycle);
}

StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_SetAbsAlarm_Internal(AlarmID, start, cycle));
    }
    return OS_SVC_Call(SVC_SetAbsAlarm, (uint32)AlarmID, (uint32)start, (uint32)cycle);
}

StatusType CancelAlarm(AlarmType AlarmID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_CancelAlarm_Internal(AlarmID));
    }
    return OS_SVC_Call(SVC_CancelAlarm, (uint32)AlarmID, 0UL, 0UL);
}

/* ---- Schedule Tables (AUTOSAR SC1) ---- */

StatusType StartScheduleTableRel(ScheduleTableType ScheduleTableID, TickType Offset)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_StartScheduleTableRel_Internal(ScheduleTableID, Offset));
    }
    return OS_SVC_Call(SVC_StartScheduleTableRel, (uint32)ScheduleTableID, (uint32)Offset, 0UL);
}

StatusType StartScheduleTableAbs(ScheduleTableType ScheduleTableID, TickType Start)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_StartScheduleTableAbs_Internal(ScheduleTableID, Start));
    }
    return OS_SVC_Call(SVC_StartScheduleTableAbs, (uint32)ScheduleTableID, (uint32)Start, 0UL);
}

StatusType StopScheduleTable(ScheduleTableType ScheduleTableID)
{
    if ((OS_GetIPSR() != 0UL) || (OS_Control.OSmodeID != OsRunning))
    {
        return Os_CheckAndReportError(Os_StopScheduleTable_Internal(ScheduleTableID));
    }
    return OS_SVC_Call(SVC_StopScheduleTable, (uint32)ScheduleTableID, 0UL, 0UL);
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
                       (uint32)ScheduleTableID_From,
                       (uint32)ScheduleTableID_To,
                       0UL);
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
                       (uint32)ScheduleTableID,
                       (uint32)ScheduleStatus,
                       0UL);
}

/* ---- Interrupt Control Services ----
 * Note: On Cortex-M3/M4 these modify PRIMASK directly (effective in privileged mode / ISRs).
 */
void DisableAllInterrupts(void)
{
    s_all_irq_primask = OS_EnterCritical();
}

void EnableAllInterrupts(void)
{
    OS_ExitCritical(s_all_irq_primask);
}

void SuspendAllInterrupts(void)
{
    uint32 pm = OS_EnterCritical();

    if (s_suspend_all_cnt == 0UL)
    {
        s_suspend_all_primask = pm;
    }
    s_suspend_all_cnt++;
}

void ResumeAllInterrupts(void)
{
    if (s_suspend_all_cnt > 0UL)
    {
        s_suspend_all_cnt--;
        if (s_suspend_all_cnt == 0UL)
        {
            OS_ExitCritical(s_suspend_all_primask);
        }
    }
}

void SuspendOSInterrupts(void)
{
    uint32 pm = OS_EnterCritical();

    if (s_suspend_os_cnt == 0UL)
    {
        s_suspend_os_primask = pm;
    }
    s_suspend_os_cnt++;
}

void ResumeOSInterrupts(void)
{
    if (s_suspend_os_cnt > 0UL)
    {
        s_suspend_os_cnt--;
        if (s_suspend_os_cnt == 0UL)
        {
            OS_ExitCritical(s_suspend_os_primask);
        }
    }
}
