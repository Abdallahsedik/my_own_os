/*
 * Scheduler.c
 *
 *  Created on: Sep 27, 2026
 *      Author: pc
 */

#include "Scheduler.h"
#include "MyRtos_FIFO.h"
#include "OS.h"

OS_Control_t OS_Control;

FIFO_Buf_t READY_QUEUE;
Task_ref *READY_QUEUE_FIFO[MAX_TASKS];

Counter_t OsCounters[OS_MAX_COUNTERS];
Alarm_t OsAlarms[OS_MAX_ALARMS];
ScheduleTable_t OsScheduleTables[OS_MAX_SCHEDULE_TABLES];

uint8 Idle_task_LED = 0U;

volatile Task_ref* LastOverflowedTask = NULL_PTR;

/* Overflow-safe counter addition: returns (base + offset) mod (maxval + 1) */
static TickType Os_CounterAdd(TickType base, TickType offset, TickType maxval)
{
    TickType remaining = maxval - base;

    if (offset <= remaining)
    {
        return base + offset;
    }
    return (offset - remaining) - 1UL;
}

/* Overflow-safe forward distance from 'from' to 'to' on a modulo (maxval + 1) counter */
static TickType Os_CounterDiff(TickType from, TickType to, TickType maxval)
{
    if (to >= from)
    {
        return to - from;
    }
    return (maxval - from) + to + 1UL;
}

static void Os_CopyName(char *dst, const char *src, uint32 max_len)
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

void MyRtos_IDLE_Task(void)
{
    for (;;)
    {
        __asm volatile("wfe");
        Idle_task_LED ^= 1U;
    }
}

static void Os_TaskExit(void)
{
    (void)TerminateTask();
    for (;;)
    {
        /* unreachable */
    }
}

StatusType MYRTOS_Create_MainStack(void)
{
    OS_Control._S_MSP_Task = (uint32)&_estack;
    OS_Control._E_MSP_Task = (OS_Control._S_MSP_Task - MainStackSize);
    OS_Control.PSP_Task_Locator = (OS_Control._E_MSP_Task - 8UL) & ~7UL;

    if (OS_Control._E_MSP_Task < ((uint32)&_end + RESERVED_HEAP_STACK))
    {
        return E_OS_STACKFAULT;
    }

    return E_OK;
}

StatusType MyRTOS_Create_TaskStack(Task_ref* Tref)
{
    uint32 j;

    if (Tref == NULL_PTR)
    {
        return E_OS_ID;
    }

    /* Place stack overflow guard word at bottom of task stack */
    *((uint32 *)Tref->_E_PSP_Task) = OS_STACK_CANARY;

    Tref->Current_PSP = (uint32 *)(Tref->_S_PSP_Task & ~7UL);

    Tref->Current_PSP--;
    if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
    {
        return E_OS_STACKFAULT;
    }
    *(Tref->Current_PSP) = 0x01000000UL;  /* DUMMY_XPSR: T bit = 1 */

    Tref->Current_PSP--;
    if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
    {
        return E_OS_STACKFAULT;
    }
    *(Tref->Current_PSP) = (uint32)Tref->p_TaskEntry;  /* PC */

    Tref->Current_PSP--;
    if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
    {
        return E_OS_STACKFAULT;
    }
    *(Tref->Current_PSP) = (uint32)Os_TaskExit;  /* LR */

    for (j = 0UL; j < 13UL; j++)
    {
        Tref->Current_PSP--;
        if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
        {
            return E_OS_STACKFAULT;
        }
        *(Tref->Current_PSP) = 0UL;
    }

    return E_OK;
}

StatusType MYRTOS_Create_task(Task_ref *TRef)
{
    StatusType Error_Status = E_OK;
    uint32 aligned_size;

    if (TRef == NULL_PTR)
    {
        return E_OS_ID;
    }
    if (OS_Control.NoOfActiveTasks >= MAX_TASKS)
    {
        return E_OS_LIMIT;
    }

    aligned_size = (TRef->Stack_Size + 7UL) & ~7UL;
    TRef->Stack_Size = aligned_size;
    TRef->TimingWaiting.Blocking = Disable;
    TRef->HeldResCount = 0U;
    TRef->HeldResHead = NULL_PTR;
    TRef->EventsSet = 0UL;
    TRef->EventsWait = 0UL;
    TRef->Restarted = 0U;

    TRef->TaskID = (TaskType)OS_Control.NoOfActiveTasks;
    TRef->_S_PSP_Task = OS_Control.PSP_Task_Locator & ~7UL;
    TRef->_E_PSP_Task = (TRef->_S_PSP_Task - aligned_size);
    if (TRef->_E_PSP_Task < ((uint32)&_end + RESERVED_HEAP_STACK))
    {
        return E_OS_STACKFAULT;
    }
    OS_Control.PSP_Task_Locator = (TRef->_E_PSP_Task - 8UL) & ~7UL;

    Error_Status = MyRTOS_Create_TaskStack(TRef);

    if (Error_Status == E_OK)
    {
        OS_Control.OSTasks[OS_Control.NoOfActiveTasks] = TRef;
        OS_Control.NoOfActiveTasks++;
        TRef->TaskState = SUSPENDED;
    }

    return Error_Status;
}

void MyRTOS_StackOverflowHook(Task_ref* FaultyTask)
{
    OS_DisableIRQ();
    LastOverflowedTask = FaultyTask;
    for (;;)
    {
        /* stack overflow trap */
    }
}

void MYRTOS_OS_SVC_Set(SVC_ID svc_id)
{
    (void)OS_SVC_Call(svc_id, 0UL, 0UL, 0UL);
}

/*
 * Portable Cortex-M3 / Cortex-M4 SVC dispatcher:
 * Passes arg0..arg2 in r0..r2, returns StatusType from r0 (written to Stack_Frame[0] by OS_SVC).
 */
StatusType OS_SVC_Call(SVC_ID svc_id, uint32 arg0, uint32 arg1, uint32 arg2)
{
    register uint32 r0 __asm("r0") = arg0;
    register uint32 r1 __asm("r1") = arg1;
    register uint32 r2 __asm("r2") = arg2;

    switch (svc_id)
    {
    case SVC_Activatetask:
        __asm volatile("svc #0x00" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_terminateTask:
        __asm volatile("svc #0x01" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_TaskWaitingTime:
        __asm volatile("svc #0x02" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_AquireMutex:
        __asm volatile("svc #0x03" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ReleaseMutex:
        __asm volatile("svc #0x04" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_Schedule:
        __asm volatile("svc #0x05" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_StartOS:
        __asm volatile("svc #0x06" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ShutdownOS:
        __asm volatile("svc #0x07" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_SetEvent:
        __asm volatile("svc #0x08" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ClearEvent:
        __asm volatile("svc #0x09" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetEvent:
        __asm volatile("svc #0x0A" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_WaitEvent:
        __asm volatile("svc #0x0B" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ChainTask:
        __asm volatile("svc #0x0C" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetTaskID:
        __asm volatile("svc #0x0D" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_SetRelAlarm:
        __asm volatile("svc #0x0E" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_SetAbsAlarm:
        __asm volatile("svc #0x0F" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_CancelAlarm:
        __asm volatile("svc #0x10" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetAlarm:
        __asm volatile("svc #0x11" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetAlarmBase:
        __asm volatile("svc #0x12" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetCounterValue:
        __asm volatile("svc #0x13" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetElapsedValue:
        __asm volatile("svc #0x14" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_IncrementCounter:
        __asm volatile("svc #0x15" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_StartScheduleTableRel:
        __asm volatile("svc #0x16" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_StartScheduleTableAbs:
        __asm volatile("svc #0x17" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_StopScheduleTable:
        __asm volatile("svc #0x18" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_NextScheduleTable:
        __asm volatile("svc #0x19" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_GetScheduleTableStatus:
        __asm volatile("svc #0x1A" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    default:
        r0 = (uint32)E_OS_NOFUNC;
        break;
    }

    return (StatusType)r0;
}

StatusType MYRTOS_Init(void)
{
    StatusType Error_Status = E_OK;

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

    Os_CopyName(IDLE_Task->TaskName, "IdleTask", OS_TASK_NAME_MAX_LEN);
    IDLE_Task->priority = OS_IDLE_PRIORITY;
    IDLE_Task->p_TaskEntry = MyRtos_IDLE_Task;
    IDLE_Task->Stack_Size = 304UL;

    Error_Status = MYRTOS_Create_task(IDLE_Task);
    return Error_Status;
}

/* OSEK priority order: descending (higher number = higher priority) */
static void bubbleSort(void)
{
    uint32 i;
    uint32 j;
    uint32 n = OS_Control.NoOfActiveTasks;
    Task_ref* temp;

    if (n < 2UL)
    {
        return;
    }
    for (i = 0UL; i < (n - 1UL); i++)
    {
        for (j = 0UL; j < (n - i - 1UL); j++)
        {
            if (OS_Control.OSTasks[j]->priority < OS_Control.OSTasks[j + 1UL]->priority)
            {
                temp = OS_Control.OSTasks[j];
                OS_Control.OSTasks[j] = OS_Control.OSTasks[j + 1UL];
                OS_Control.OSTasks[j + 1UL] = temp;
            }
        }
    }
}

void MYRTOS_Update_Sch_teble(void)
{
    Task_ref *temp = NULL_PTR;
    Task_ref *Ptask = NULL_PTR;
    uint8 TopPriority = OS_IDLE_PRIORITY;
    uint8 found = 0U;
    uint32 iterator = 0UL;

    bubbleSort();
    while (FIFO_dequeue(&READY_QUEUE, &temp) != FIFO_EMPTY)
    {
        /* empty the queue */
    }

    /* 1- find highest numeric priority among (READY or RUNNING) */
    for (iterator = 0UL; iterator < OS_Control.NoOfActiveTasks; iterator++)
    {
        Ptask = OS_Control.OSTasks[iterator];
        if ((Ptask->TaskState == READY) || (Ptask->TaskState == RUNNING))
        {
            if ((found == 0U) || (Ptask->priority > TopPriority))
            {
                TopPriority = Ptask->priority;
                found = 1U;
            }
        }
    }

    if (found == 0U)
    {
        return;
    }

    /* 2- enqueue only READY tasks with that highest priority */
    for (iterator = 0UL; iterator < OS_Control.NoOfActiveTasks; iterator++)
    {
        Ptask = OS_Control.OSTasks[iterator];
        if ((Ptask->TaskState == READY) && (Ptask->priority == TopPriority))
        {
            (void)FIFO_enqueue(&READY_QUEUE, Ptask);
        }
    }
}

void Decide_whatNext(void)
{
    Task_ref* Cur = OS_Control.CurrentTask;
    uint8 SwitchNeeded = 0U;
    Task_ref* Pick = NULL_PTR;
    uint32 primask = OS_EnterCritical();

    /* Allow a higher-priority task to override a pending NextTask before PendSV runs */
    if (OS_Control.NextTask != NULL_PTR)
    {
        if ((READY_QUEUE.counter != 0UL) &&
            ((*READY_QUEUE.head)->priority > OS_Control.NextTask->priority))
        {
            OS_Control.NextTask->TaskState = READY;
            OS_Control.NextTask = NULL_PTR;
            MYRTOS_Update_Sch_teble();
        }
        else
        {
            OS_ExitCritical(primask);
            return;
        }
    }

    /* 1) Non-preemptive RUNNING task keeps the CPU unless it blocked/terminated */
    if ((Cur->SchedType == NON_PREEMPTIVE) && (Cur->TaskState == RUNNING))
    {
        OS_ExitCritical(primask);
        return;
    }

    /* 2) Current task is not RUNNING or a higher-priority task is waiting */
    if (Cur->TaskState != RUNNING)
    {
        SwitchNeeded = 1U;
    }
    else if ((READY_QUEUE.counter != 0UL) && ((*READY_QUEUE.head)->priority > Cur->priority))
    {
        SwitchNeeded = 1U;
    }
    else
    {
        SwitchNeeded = 0U;
    }

    if ((SwitchNeeded != 0U) && (FIFO_dequeue(&READY_QUEUE, &Pick) == FIFO_NO_ERROR))
    {
        Pick->TaskState = RUNNING;
        if ((Pick != Cur) && (Cur->TaskState == RUNNING))
        {
            Cur->TaskState = READY;
        }
        OS_Control.NextTask = Pick;
    }

    OS_ExitCritical(primask);
}

/* ---- Task Management ---- */

StatusType Os_ActivateTask_Internal(TaskType TaskID)
{
    Task_ref* Task = Os_GetTask(TaskID);

    if (Task == NULL_PTR)
    {
        return E_OS_ID;
    }

    if (Task->TaskState != SUSPENDED)
    {
        if ((Task->TaskClass == TASK_BASIC) && (Task->ActivationCount < Task->MaxActivations))
        {
            Task->ActivationCount++;
            return E_OK;
        }
        return E_OS_LIMIT;
    }

    if (MyRTOS_Create_TaskStack(Task) != E_OK)
    {
        return E_OS_STACKFAULT;
    }

    if (Task->TaskClass == TASK_EXTENDED)
    {
        Task->EventsSet = 0UL;
        Task->EventsWait = 0UL;
    }

    Task->ActivationCount = 1U;
    Task->TaskState = READY;

    MYRTOS_Update_Sch_teble();
    if (OS_Control.OSmodeID == OsRunning)
    {
        Decide_whatNext();
        if (OS_Control.NextTask != NULL_PTR)
        {
            trigger_OS_PendSV();
        }
    }

    return E_OK;
}

StatusType Os_TerminateTask_Internal(void)
{
    Task_ref* Cur = OS_Control.CurrentTask;

    if (Cur == NULL_PTR)
    {
        return E_OS_STATE;
    }
    if (Cur->HeldResCount > 0U)
    {
        return E_OS_RESOURCE;
    }

    if (Cur->TaskState == RUNNING)
    {
        Cur->TaskState = SUSPENDED;
    }

    if (Cur->TaskState == SUSPENDED)
    {
        if (Cur->ActivationCount > 0U)
        {
            Cur->ActivationCount--;
        }

        if (Cur->ActivationCount > 0U)
        {
            if (MyRTOS_Create_TaskStack(Cur) != E_OK)
            {
                return E_OS_STACKFAULT;
            }
            Cur->TaskState = READY;
            Cur->Restarted = 1U;
        }
    }

    MYRTOS_Update_Sch_teble();
    if (OS_Control.OSmodeID == OsRunning)
    {
        Decide_whatNext();
        if (OS_Control.NextTask != NULL_PTR)
        {
            trigger_OS_PendSV();
        }
    }

    return E_OK;
}

StatusType Os_ChainTask_Internal(TaskType TaskID)
{
    Task_ref* Cur = OS_Control.CurrentTask;
    Task_ref* Next = Os_GetTask(TaskID);

    if (Cur == NULL_PTR)
    {
        return E_OS_STATE;
    }
    if (Next == NULL_PTR)
    {
        return E_OS_ID;
    }
    if (Cur->HeldResCount > 0U)
    {
        return E_OS_RESOURCE;
    }

    if (Next == Cur)
    {
        /* Self-chaining: terminate and immediately re-activate with fresh frame */
        if (MyRTOS_Create_TaskStack(Cur) != E_OK)
        {
            return E_OS_STACKFAULT;
        }
        if (Cur->TaskClass == TASK_EXTENDED)
        {
            Cur->EventsSet = 0UL;
            Cur->EventsWait = 0UL;
        }
        Cur->TaskState = READY;
        Cur->Restarted = 1U;
        MYRTOS_Update_Sch_teble();
        if (OS_Control.OSmodeID == OsRunning)
        {
            Decide_whatNext();
            if (OS_Control.NextTask != NULL_PTR)
            {
                trigger_OS_PendSV();
            }
        }
        return E_OK;
    }

    /* Check target activation limit before terminating current task */
    if ((Next->TaskState != SUSPENDED) &&
        !((Next->TaskClass == TASK_BASIC) && (Next->ActivationCount < Next->MaxActivations)))
    {
        return E_OS_LIMIT;
    }

    (void)Os_ActivateTask_Internal(TaskID);
    return Os_TerminateTask_Internal();
}

StatusType Os_GetTaskID_Internal(TaskRefType TaskID)
{
    if (TaskID == NULL_PTR)
    {
        return E_OS_ID;
    }
    if (OS_Control.CurrentTask != NULL_PTR)
    {
        *TaskID = OS_Control.CurrentTask->TaskID;
    }
    else
    {
        *TaskID = INVALID_TASK;
    }
    return E_OK;
}

/* Strict OSEK ECC2: a task may only wait/block itself */
StatusType Os_TaskWait_Internal(TaskType TaskID, uint32 NoTicks)
{
    Task_ref* Task = Os_GetTask(TaskID);

    if (Task == NULL_PTR)
    {
        return E_OS_ID;
    }
    if (OS_Control.OSmodeID != OsRunning)
    {
        return E_OS_CALLEVEL;
    }
    if (NoTicks == 0UL)
    {
        return E_OS_VALUE;
    }
    if (Task == IDLE_Task)
    {
        return E_OS_STATE;
    }
    if (Task->TaskClass != TASK_EXTENDED)
    {
        return E_OS_ACCESS;
    }
    if (Task != OS_Control.CurrentTask)
    {
        return E_OS_ACCESS;
    }
    if (Task->HeldResCount > 0U)
    {
        return E_OS_RESOURCE;
    }

    Task->TimingWaiting.Blocking    = Enable;
    Task->TimingWaiting.Ticks_Count = NoTicks;
    Task->TaskState = WAITING;

    MYRTOS_Update_Sch_teble();
    Decide_whatNext();
    if (OS_Control.NextTask != NULL_PTR)
    {
        trigger_OS_PendSV();
    }
    return E_OK;
}

/* ---- Resource Management (OSEK Priority Ceiling: higher number = higher priority) ---- */

StatusType Os_GetResource_Internal(Resource_t* Res)
{
    Task_ref* Cur = OS_Control.CurrentTask;

    if ((Res == NULL_PTR) || (Cur == NULL_PTR))
    {
        return E_OS_ID;
    }
    if (Res->Owner != NULL_PTR)
    {
        return E_OS_STATE;
    }

    Res->Owner            = Cur;
    Res->PreviousPriority = Cur->priority;
    Res->PrevRes          = Cur->HeldResHead;
    Cur->HeldResHead      = Res;
    Cur->HeldResCount++;

    /* OSEK: raise priority if ceiling is higher (greater numeric value) */
    if (Cur->priority < Res->CeilingPriority)
    {
        Cur->priority = Res->CeilingPriority;
    }

    return E_OK;
}

StatusType Os_ReleaseResource_Internal(Resource_t* Res)
{
    Task_ref* Cur = OS_Control.CurrentTask;

    if ((Res == NULL_PTR) || (Cur == NULL_PTR))
    {
        return E_OS_ID;
    }
    if (Res->Owner != Cur)
    {
        return E_OS_STATE;
    }
    if (Cur->HeldResHead != Res)
    {
        return E_OS_NOFUNC;
    }

    Cur->HeldResHead = Res->PrevRes;
    Cur->HeldResCount--;
    Cur->priority = Res->PreviousPriority;
    Res->Owner = NULL_PTR;
    Res->PrevRes = NULL_PTR;

    MYRTOS_Update_Sch_teble();
    if (OS_Control.OSmodeID == OsRunning)
    {
        Decide_whatNext();
        if (OS_Control.NextTask != NULL_PTR)
        {
            trigger_OS_PendSV();
        }
    }

    return E_OK;
}

StatusType Os_Schedule_Internal(void)
{
    Task_ref* Cur = OS_Control.CurrentTask;
    SchedulingType_t Saved;

    if (Cur == NULL_PTR)
    {
        return E_OS_STATE;
    }
    if (Cur->HeldResCount > 0U)
    {
        return E_OS_RESOURCE;
    }
    /* OSEK/AUTOSAR: calling Schedule() from a FULL_PREEMPTIVE task is valid (no-op) */
    if (Cur->SchedType != NON_PREEMPTIVE)
    {
        return E_OK;
    }

    MYRTOS_Update_Sch_teble();
    if (OS_Control.OSmodeID == OsRunning)
    {
        Saved = Cur->SchedType;
        Cur->SchedType = FULL_PREEMPTIVE;
        Decide_whatNext();
        Cur->SchedType = Saved;
        if (OS_Control.NextTask != NULL_PTR)
        {
            trigger_OS_PendSV();
        }
    }

    return E_OK;
}

/* ---- OSEK/AUTOSAR Events (ECC2) ---- */

StatusType Os_SetEvent_Internal(TaskType TaskID, EventMaskType Mask)
{
    Task_ref* Task = Os_GetTask(TaskID);

    if (Task == NULL_PTR)
    {
        return E_OS_ID;
    }
    if (Task->TaskClass != TASK_EXTENDED)
    {
        return E_OS_ACCESS;
    }
    if (Task->TaskState == SUSPENDED)
    {
        return E_OS_STATE;
    }

    Task->EventsSet |= Mask;

    if ((Task->TaskState == WAITING) && ((Task->EventsSet & Task->EventsWait) != 0UL))
    {
        Task->EventsWait = 0UL;
        Task->TimingWaiting.Blocking = Disable;
        Task->TimingWaiting.Ticks_Count = 0UL;
        Task->TaskState = READY;

        MYRTOS_Update_Sch_teble();
        if (OS_Control.OSmodeID == OsRunning)
        {
            Decide_whatNext();
            if (OS_Control.NextTask != NULL_PTR)
            {
                trigger_OS_PendSV();
            }
        }
    }

    return E_OK;
}

StatusType Os_ClearEvent_Internal(EventMaskType Mask)
{
    Task_ref* Cur = OS_Control.CurrentTask;

    if (Cur == NULL_PTR)
    {
        return E_OS_STATE;
    }
    if (Cur->TaskClass != TASK_EXTENDED)
    {
        return E_OS_ACCESS;
    }

    Cur->EventsSet &= ~Mask;
    return E_OK;
}

StatusType Os_GetEvent_Internal(TaskType TaskID, EventMaskRefType Event)
{
    Task_ref* Task = Os_GetTask(TaskID);

    if ((Task == NULL_PTR) || (Event == NULL_PTR))
    {
        return E_OS_ID;
    }
    if (Task->TaskClass != TASK_EXTENDED)
    {
        return E_OS_ACCESS;
    }
    if (Task->TaskState == SUSPENDED)
    {
        return E_OS_STATE;
    }

    *Event = Task->EventsSet;
    return E_OK;
}

StatusType Os_WaitEvent_Internal(EventMaskType Mask)
{
    Task_ref* Cur = OS_Control.CurrentTask;

    if (Cur == NULL_PTR)
    {
        return E_OS_STATE;
    }
    if (Cur->TaskClass != TASK_EXTENDED)
    {
        return E_OS_ACCESS;
    }
    if (Cur->HeldResCount > 0U)
    {
        return E_OS_RESOURCE;
    }
    if (Mask == 0UL)
    {
        return E_OK;
    }

    if ((Cur->EventsSet & Mask) == 0UL)
    {
        Cur->EventsWait = Mask;
        Cur->TaskState = WAITING;

        MYRTOS_Update_Sch_teble();
        if (OS_Control.OSmodeID == OsRunning)
        {
            Decide_whatNext();
            if (OS_Control.NextTask != NULL_PTR)
            {
                trigger_OS_PendSV();
            }
        }
    }

    return E_OK;
}

/* ---- AUTOSAR SC1 Schedule Tables internal helpers ---- */

static void Os_ExecuteExpiryPoint(const ExpiryPointConfig_t* ep)
{
    uint8 act_idx;

    if ((ep == NULL_PTR) || (ep->actions == NULL_PTR))
    {
        return;
    }

    for (act_idx = 0U; act_idx < ep->numActions; act_idx++)
    {
        const ScheduleTableAction_t* act = &ep->actions[act_idx];

        switch (act->kind)
        {
        case ST_ACTION_ACTIVATE_TASK:
            (void)Os_ActivateTask_Internal(act->taskId);
            break;
        case ST_ACTION_SET_EVENT:
            (void)Os_SetEvent_Internal(act->taskId, act->eventMask);
            break;
        default:
            break;
        }
    }
}

static void Os_StartScheduleTableAt(ScheduleTableType TableID, TickType startTick, const Counter_t* ctr)
{
    ScheduleTable_t* st = &OsScheduleTables[TableID];
    const ScheduleTableConfig_t* cfg = &ScheduleTableConfigTable[TableID];

    st->status       = SCHEDULETABLE_RUNNING;
    st->startTick    = startTick;
    st->nextExpiryIdx = 0U;
    st->waitingFinal = 0U;

    if ((cfg->numExpiryPoints > 0U) && (cfg->expiryPoints != NULL_PTR))
    {
        st->nextExpiryTick = Os_CounterAdd(startTick,
                                           cfg->expiryPoints[0].offset,
                                           ctr->maxallowedvalue);
    }
    else
    {
        st->waitingFinal   = 1U;
        st->nextExpiryTick = Os_CounterAdd(startTick, st->duration, ctr->maxallowedvalue);
    }
}

static void Os_ProcessScheduleTables(CounterType CounterID)
{
    const Counter_t* ctr = &OsCounters[CounterID];
    uint8 i;

    for (i = 0U; i < NumberOfConfiguredScheduleTables; i++)
    {
        ScheduleTable_t* st = &OsScheduleTables[i];
        const ScheduleTableConfig_t* cfg = &ScheduleTableConfigTable[i];

        if ((st->status == SCHEDULETABLE_RUNNING) &&
            (st->counterId == CounterID) &&
            (st->nextExpiryTick == ctr->value))
        {
            if ((st->waitingFinal == 0U) &&
                (cfg->expiryPoints != NULL_PTR) &&
                (st->nextExpiryIdx < cfg->numExpiryPoints))
            {
                const ExpiryPointConfig_t* ep = &cfg->expiryPoints[st->nextExpiryIdx];
                TickType epOffset = ep->offset;

                Os_ExecuteExpiryPoint(ep);
                st->nextExpiryIdx++;

                if (st->nextExpiryIdx < cfg->numExpiryPoints)
                {
                    st->nextExpiryTick = Os_CounterAdd(st->startTick,
                                                       cfg->expiryPoints[st->nextExpiryIdx].offset,
                                                       ctr->maxallowedvalue);
                }
                else if (epOffset < st->duration)
                {
                    st->waitingFinal   = 1U;
                    st->nextExpiryTick = Os_CounterAdd(st->startTick,
                                                       st->duration,
                                                       ctr->maxallowedvalue);
                }
                else
                {
                    /* Last expiry point coincided with table duration end */
                    if (st->nextTableId != INVALID_SCHEDULETABLE)
                    {
                        ScheduleTableType nextId = st->nextTableId;
                        st->status      = SCHEDULETABLE_STOPPED;
                        st->nextTableId = INVALID_SCHEDULETABLE;
                        Os_StartScheduleTableAt(nextId, ctr->value, ctr);
                    }
                    else if (st->repeating != 0U)
                    {
                        Os_StartScheduleTableAt(i, ctr->value, ctr);
                    }
                    else
                    {
                        st->status = SCHEDULETABLE_STOPPED;
                    }
                }
            }
            else
            {
                /* Reached duration end */
                if (st->nextTableId != INVALID_SCHEDULETABLE)
                {
                    ScheduleTableType nextId = st->nextTableId;
                    st->status      = SCHEDULETABLE_STOPPED;
                    st->nextTableId = INVALID_SCHEDULETABLE;
                    Os_StartScheduleTableAt(nextId, ctr->value, ctr);
                }
                else if (st->repeating != 0U)
                {
                    Os_StartScheduleTableAt(i, ctr->value, ctr);
                }
                else
                {
                    st->status = SCHEDULETABLE_STOPPED;
                }
            }
        }
    }
}

StatusType Os_StartScheduleTableRel_Internal(ScheduleTableType ScheduleTableID, TickType Offset)
{
    ScheduleTable_t* st;
    const Counter_t* ctr;
    TickType startTick;

    if (ScheduleTableID >= NumberOfConfiguredScheduleTables)
    {
        return E_OS_ID;
    }
    st = &OsScheduleTables[ScheduleTableID];
    if (st->counterId >= NumberOfConfiguredCounters)
    {
        return E_OS_ID;
    }
    if (st->status != SCHEDULETABLE_STOPPED)
    {
        return E_OS_STATE;
    }
    ctr = &OsCounters[st->counterId];
    if ((Offset == 0UL) || (Offset > ctr->maxallowedvalue))
    {
        return E_OS_VALUE;
    }

    startTick = Os_CounterAdd(ctr->value, Offset, ctr->maxallowedvalue);
    Os_StartScheduleTableAt(ScheduleTableID, startTick, ctr);
    return E_OK;
}

StatusType Os_StartScheduleTableAbs_Internal(ScheduleTableType ScheduleTableID, TickType Start)
{
    ScheduleTable_t* st;
    const Counter_t* ctr;

    if (ScheduleTableID >= NumberOfConfiguredScheduleTables)
    {
        return E_OS_ID;
    }
    st = &OsScheduleTables[ScheduleTableID];
    if (st->counterId >= NumberOfConfiguredCounters)
    {
        return E_OS_ID;
    }
    if (st->status != SCHEDULETABLE_STOPPED)
    {
        return E_OS_STATE;
    }
    ctr = &OsCounters[st->counterId];
    if (Start > ctr->maxallowedvalue)
    {
        return E_OS_VALUE;
    }

    Os_StartScheduleTableAt(ScheduleTableID, Start, ctr);
    return E_OK;
}

StatusType Os_StopScheduleTable_Internal(ScheduleTableType ScheduleTableID)
{
    ScheduleTable_t* st;

    if (ScheduleTableID >= NumberOfConfiguredScheduleTables)
    {
        return E_OS_ID;
    }
    st = &OsScheduleTables[ScheduleTableID];
    if (st->status == SCHEDULETABLE_STOPPED)
    {
        return E_OS_NOFUNC;
    }

    if (st->nextTableId != INVALID_SCHEDULETABLE)
    {
        OsScheduleTables[st->nextTableId].status = SCHEDULETABLE_STOPPED;
        st->nextTableId = INVALID_SCHEDULETABLE;
    }

    st->status       = SCHEDULETABLE_STOPPED;
    st->waitingFinal = 0U;
    return E_OK;
}

StatusType Os_NextScheduleTable_Internal(ScheduleTableType ScheduleTableID_From,
                                         ScheduleTableType ScheduleTableID_To)
{
    ScheduleTable_t* fromSt;
    ScheduleTable_t* toSt;

    if ((ScheduleTableID_From >= NumberOfConfiguredScheduleTables) ||
        (ScheduleTableID_To >= NumberOfConfiguredScheduleTables))
    {
        return E_OS_ID;
    }

    fromSt = &OsScheduleTables[ScheduleTableID_From];
    toSt   = &OsScheduleTables[ScheduleTableID_To];

    if (fromSt->counterId != toSt->counterId)
    {
        return E_OS_ID;
    }
    if ((fromSt->status == SCHEDULETABLE_STOPPED) || (fromSt->status == SCHEDULETABLE_NEXT))
    {
        return E_OS_NOFUNC;
    }
    if (toSt->status != SCHEDULETABLE_STOPPED)
    {
        return E_OS_STATE;
    }

    if (fromSt->nextTableId != INVALID_SCHEDULETABLE)
    {
        OsScheduleTables[fromSt->nextTableId].status = SCHEDULETABLE_STOPPED;
    }

    fromSt->nextTableId = ScheduleTableID_To;
    toSt->status        = SCHEDULETABLE_NEXT;
    return E_OK;
}

StatusType Os_GetScheduleTableStatus_Internal(ScheduleTableType ScheduleTableID,
                                              ScheduleTableStatusRefType ScheduleStatus)
{
    if ((ScheduleTableID >= NumberOfConfiguredScheduleTables) || (ScheduleStatus == NULL_PTR))
    {
        return E_OS_ID;
    }

    *ScheduleStatus = OsScheduleTables[ScheduleTableID].status;
    return E_OK;
}

/* ---- OSEK/AUTOSAR Counters & Alarms ---- */

StatusType Os_GetCounterValue_Internal(CounterType CounterID, TickRefType Value)
{
    if ((CounterID >= NumberOfConfiguredCounters) || (Value == NULL_PTR))
    {
        return E_OS_ID;
    }
    *Value = OsCounters[CounterID].value;
    return E_OK;
}

StatusType Os_GetElapsedValue_Internal(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue)
{
    const Counter_t* ctr;
    TickType prev;

    if ((CounterID >= NumberOfConfiguredCounters) || (Value == NULL_PTR) || (ElapsedValue == NULL_PTR))
    {
        return E_OS_ID;
    }

    ctr = &OsCounters[CounterID];
    prev = *Value;
    if (prev > ctr->maxallowedvalue)
    {
        return E_OS_VALUE;
    }

    *ElapsedValue = Os_CounterDiff(prev, ctr->value, ctr->maxallowedvalue);
    *Value = ctr->value;
    return E_OK;
}

StatusType Os_IncrementCounter_Internal(CounterType CounterID)
{
    Counter_t* ctr;
    uint8 i;

    if (CounterID >= NumberOfConfiguredCounters)
    {
        return E_OS_ID;
    }

    ctr = &OsCounters[CounterID];
    if (ctr->value >= ctr->maxallowedvalue)
    {
        ctr->value = 0UL;
    }
    else
    {
        ctr->value++;
    }

    /* 1) Check all active alarms attached to this counter */
    for (i = 0U; i < NumberOfConfiguredAlarms; i++)
    {
        Alarm_t* alm = &OsAlarms[i];

        if ((alm->active != 0U) && (alm->counterId == CounterID) && (alm->expiry == ctr->value))
        {
            if (alm->cycle == 0UL)
            {
                alm->active = 0U;
            }
            else
            {
                alm->expiry = Os_CounterAdd(ctr->value, alm->cycle, ctr->maxallowedvalue);
            }

            switch (alm->action)
            {
            case ALARM_ACTION_ACTIVATE_TASK:
                (void)Os_ActivateTask_Internal(alm->taskId);
                break;
            case ALARM_ACTION_SET_EVENT:
                (void)Os_SetEvent_Internal(alm->taskId, alm->eventMask);
                break;
            case ALARM_ACTION_CALLBACK:
                if (alm->callback != NULL_PTR)
                {
                    alm->callback();
                }
                break;
            default:
                break;
            }
        }
    }

    /* 2) Process all running AUTOSAR SC1 schedule tables attached to this counter */
    Os_ProcessScheduleTables(CounterID);

    return E_OK;
}

StatusType Os_GetAlarmBase_Internal(AlarmType AlarmID, AlarmBaseRefType Info)
{
    const Counter_t* ctr;

    if ((AlarmID >= NumberOfConfiguredAlarms) || (Info == NULL_PTR))
    {
        return E_OS_ID;
    }
    ctr = &OsCounters[OsAlarms[AlarmID].counterId];
    Info->maxallowedvalue = ctr->maxallowedvalue;
    Info->ticksperbase    = ctr->ticksperbase;
    Info->mincycle        = ctr->mincycle;
    return E_OK;
}

StatusType Os_GetAlarm_Internal(AlarmType AlarmID, TickRefType Tick)
{
    const Alarm_t* alm;
    const Counter_t* ctr;

    if ((AlarmID >= NumberOfConfiguredAlarms) || (Tick == NULL_PTR))
    {
        return E_OS_ID;
    }
    alm = &OsAlarms[AlarmID];
    if (alm->active == 0U)
    {
        return E_OS_NOFUNC;
    }
    ctr = &OsCounters[alm->counterId];
    *Tick = Os_CounterDiff(ctr->value, alm->expiry, ctr->maxallowedvalue);
    return E_OK;
}

StatusType Os_SetRelAlarm_Internal(AlarmType AlarmID, TickType increment, TickType cycle)
{
    Alarm_t* alm;
    const Counter_t* ctr;

    if (AlarmID >= NumberOfConfiguredAlarms)
    {
        return E_OS_ID;
    }
    alm = &OsAlarms[AlarmID];
    if (alm->active != 0U)
    {
        return E_OS_STATE;
    }
    ctr = &OsCounters[alm->counterId];
    if ((increment == 0UL) || (increment > ctr->maxallowedvalue))
    {
        return E_OS_VALUE;
    }
    if ((cycle != 0UL) && ((cycle < ctr->mincycle) || (cycle > ctr->maxallowedvalue)))
    {
        return E_OS_VALUE;
    }

    alm->expiry = Os_CounterAdd(ctr->value, increment, ctr->maxallowedvalue);
    alm->cycle  = cycle;
    alm->active = 1U;
    return E_OK;
}

StatusType Os_SetAbsAlarm_Internal(AlarmType AlarmID, TickType start, TickType cycle)
{
    Alarm_t* alm;
    const Counter_t* ctr;

    if (AlarmID >= NumberOfConfiguredAlarms)
    {
        return E_OS_ID;
    }
    alm = &OsAlarms[AlarmID];
    if (alm->active != 0U)
    {
        return E_OS_STATE;
    }
    ctr = &OsCounters[alm->counterId];
    if (start > ctr->maxallowedvalue)
    {
        return E_OS_VALUE;
    }
    if ((cycle != 0UL) && ((cycle < ctr->mincycle) || (cycle > ctr->maxallowedvalue)))
    {
        return E_OS_VALUE;
    }

    alm->expiry = start;
    alm->cycle  = cycle;
    alm->active = 1U;
    return E_OK;
}

StatusType Os_CancelAlarm_Internal(AlarmType AlarmID)
{
    if (AlarmID >= NumberOfConfiguredAlarms)
    {
        return E_OS_ID;
    }
    if (OsAlarms[AlarmID].active == 0U)
    {
        return E_OS_NOFUNC;
    }
    OsAlarms[AlarmID].active = 0U;
    return E_OK;
}

/* Execute specific OS service in Handler mode (privileged).
 * Stack_Frame layout: r0, r1, r2, r3, r12, lr, pc, xpsr */
void OS_SVC(uint32 *Stack_Frame)
{
    uint8 SVC_Number = 0U;
    uint32 arg0 = Stack_Frame[0];
    uint32 arg1 = Stack_Frame[1];
    uint32 arg2 = Stack_Frame[2];
    StatusType ret = E_OK;

    SVC_Number = *((const uint8 *)(((const uint8 *)Stack_Frame[6]) - 2UL));

    switch (SVC_Number)
    {
    case SVC_Activatetask:
        ret = Os_ActivateTask_Internal((TaskType)arg0);
        break;
    case SVC_terminateTask:
        ret = Os_TerminateTask_Internal();
        break;
    case SVC_TaskWaitingTime:
        ret = Os_TaskWait_Internal((TaskType)arg0, arg1);
        break;
    case SVC_AquireMutex:
        ret = Os_GetResource_Internal((Resource_t *)arg0);
        break;
    case SVC_ReleaseMutex:
        ret = Os_ReleaseResource_Internal((Resource_t *)arg0);
        break;
    case SVC_Schedule:
        ret = Os_Schedule_Internal();
        break;
    case SVC_StartOS:
        OS_LaunchFirstTask(OS_Control.CurrentTask->Current_PSP, OS_Control._S_MSP_Task);
        break;
    case SVC_ShutdownOS:
        OS_DisableIRQ();
        OS_Control.OSmodeID = OSsuspend;
        Stop_Ticker();
        ShutdownHook((StatusType)arg0);
        for (;;)
        {
            /* OS halted */
        }
    case SVC_SetEvent:
        ret = Os_SetEvent_Internal((TaskType)arg0, (EventMaskType)arg1);
        break;
    case SVC_ClearEvent:
        ret = Os_ClearEvent_Internal((EventMaskType)arg0);
        break;
    case SVC_GetEvent:
        ret = Os_GetEvent_Internal((TaskType)arg0, (EventMaskRefType)arg1);
        break;
    case SVC_WaitEvent:
        ret = Os_WaitEvent_Internal((EventMaskType)arg0);
        break;
    case SVC_ChainTask:
        ret = Os_ChainTask_Internal((TaskType)arg0);
        break;
    case SVC_GetTaskID:
        ret = Os_GetTaskID_Internal((TaskRefType)arg0);
        break;
    case SVC_SetRelAlarm:
        ret = Os_SetRelAlarm_Internal((AlarmType)arg0, (TickType)arg1, (TickType)arg2);
        break;
    case SVC_SetAbsAlarm:
        ret = Os_SetAbsAlarm_Internal((AlarmType)arg0, (TickType)arg1, (TickType)arg2);
        break;
    case SVC_CancelAlarm:
        ret = Os_CancelAlarm_Internal((AlarmType)arg0);
        break;
    case SVC_GetAlarm:
        ret = Os_GetAlarm_Internal((AlarmType)arg0, (TickRefType)arg1);
        break;
    case SVC_GetAlarmBase:
        ret = Os_GetAlarmBase_Internal((AlarmType)arg0, (AlarmBaseRefType)arg1);
        break;
    case SVC_GetCounterValue:
        ret = Os_GetCounterValue_Internal((CounterType)arg0, (TickRefType)arg1);
        break;
    case SVC_GetElapsedValue:
        ret = Os_GetElapsedValue_Internal((CounterType)arg0, (TickRefType)arg1, (TickRefType)arg2);
        break;
    case SVC_IncrementCounter:
        ret = Os_IncrementCounter_Internal((CounterType)arg0);
        break;
    case SVC_StartScheduleTableRel:
        ret = Os_StartScheduleTableRel_Internal((ScheduleTableType)arg0, (TickType)arg1);
        break;
    case SVC_StartScheduleTableAbs:
        ret = Os_StartScheduleTableAbs_Internal((ScheduleTableType)arg0, (TickType)arg1);
        break;
    case SVC_StopScheduleTable:
        ret = Os_StopScheduleTable_Internal((ScheduleTableType)arg0);
        break;
    case SVC_NextScheduleTable:
        ret = Os_NextScheduleTable_Internal((ScheduleTableType)arg0, (ScheduleTableType)arg1);
        break;
    case SVC_GetScheduleTableStatus:
        ret = Os_GetScheduleTableStatus_Internal((ScheduleTableType)arg0, (ScheduleTableStatusRefType)arg1);
        break;
    default:
        ret = E_OS_NOFUNC;
        break;
    }

    if (ret != E_OK)
    {
        ErrorHook(ret);
    }

    Stack_Frame[0] = (uint32)ret;
}

/* C helper called from pure-assembly PendSV_Handler */
__attribute__((used)) uint32 *Os_SwitchContext(uint32 *psp)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if (cur->Restarted != 0U)
    {
        cur->Restarted = 0U;
    }
    else
    {
        if (((uint32)psp <= cur->_E_PSP_Task) || (*(const uint32 *)cur->_E_PSP_Task != OS_STACK_CANARY))
        {
            MyRTOS_StackOverflowHook(cur);
        }
        cur->Current_PSP = psp;
    }

    if (OS_Control.NextTask != NULL_PTR)
    {
        PostTaskHook();
        OS_Control.CurrentTask = OS_Control.NextTask;
        OS_Control.NextTask = NULL_PTR;
        PreTaskHook();
    }

    return OS_Control.CurrentTask->Current_PSP;
}

/* Pure-assembly PendSV handler: portable across Cortex-M3 and Cortex-M4/M4F */
__attribute__((naked)) void PendSV_Handler(void)
{
    __asm volatile(
        "mrs   r0, psp           \n\t"
        "stmdb r0!, {r4-r11}     \n\t"
#if (OS_HAS_FPU == 1U)
        "tst   lr, #0x10         \n\t"
        "it    eq                \n\t"
        "vstmdbeq r0!, {s16-s31} \n\t"
#endif
        "push  {r3, lr}          \n\t"
        "bl    Os_SwitchContext  \n\t"
        "pop   {r3, lr}          \n\t"
#if (OS_HAS_FPU == 1U)
        "tst   lr, #0x10         \n\t"
        "it    eq                \n\t"
        "vldmiaeq r0!, {s16-s31} \n\t"
#endif
        "ldmia r0!, {r4-r11}     \n\t"
        "msr   psp, r0           \n\t"
        "bx    lr                \n\t"
    );
}

void MYRTOS_Update_TasksWaitingTime(void)
{
    uint32 i;

    for (i = 0UL; i < OS_Control.NoOfActiveTasks; i++)
    {
        if ((OS_Control.OSTasks[i]->TaskState == WAITING) &&
            (OS_Control.OSTasks[i]->TimingWaiting.Blocking == Enable))
        {
            OS_Control.OSTasks[i]->TimingWaiting.Ticks_Count--;
            if (OS_Control.OSTasks[i]->TimingWaiting.Ticks_Count == 0UL)
            {
                OS_Control.OSTasks[i]->TimingWaiting.Blocking = Disable;
                OS_Control.OSTasks[i]->TaskState = READY;
            }
        }
    }

    /* Tick system counter 0 (1 ms SysTick), fire due alarms and schedule tables */
    if ((OS_Control.OSmodeID == OsRunning) && (NumberOfConfiguredCounters > 0U))
    {
        (void)Os_IncrementCounter_Internal(0U);
    }

    MYRTOS_Update_Sch_teble();

    if (OS_Control.OSmodeID == OsRunning)
    {
        Decide_whatNext();
        if (OS_Control.NextTask != NULL_PTR)
        {
            trigger_OS_PendSV();
        }
    }
}
