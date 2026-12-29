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

/* Global ISR-level interrupt nesting state (used when called from ISR / pre-OS context) */
static uint32 s_isr_all_saved_basepri     = 0UL;
static uint8  s_isr_all_disabled          = 0U;
static uint32 s_isr_sus_all_saved_basepri = 0UL;
static uint8  s_isr_sus_all_cnt           = 0U;
static uint32 s_isr_sus_os_saved_basepri  = 0UL;
static uint8  s_isr_sus_os_cnt            = 0U;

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

/* Due-or-overdue check: true when 'current' has reached or passed 'target' mod (maxval + 1) */
static boolean Os_IsTickDue(TickType current, TickType target, TickType maxval)
{
    TickType dist = Os_CounterDiff(target, current, maxval);
    TickType half = (maxval / 2UL) + 1UL;

    return (dist < half) ? TRUE : FALSE;
}

/* ---- O(1) Priority-Bitmap Ready Lists (higher priority number = higher priority) ---- */

static void Os_ReadyEnqueue(Task_ref *task)
{
    uint8 p;

    if ((task == NULL_PTR) || (task->priority >= OS_MAX_PRIORITIES))
    {
        return;
    }

    p = task->priority;
    if ((OS_Control.ReadyTail[p] == task) || (task->NextReady != NULL_PTR))
    {
        return;
    }
    task->NextReady = NULL_PTR;

    if (OS_Control.ReadyTail[p] != NULL_PTR)
    {
        OS_Control.ReadyTail[p]->NextReady = task;
    }
    else
    {
        OS_Control.ReadyHead[p] = task;
    }
    OS_Control.ReadyTail[p] = task;
    OS_Control.ReadyBitmap |= (1UL << p);
}

static Task_ref *Os_ReadyPeekHighest(void)
{
    uint32 highest_prio;

    if (OS_Control.ReadyBitmap == 0UL)
    {
        return NULL_PTR;
    }
    highest_prio = 31UL - (uint32)__builtin_clz(OS_Control.ReadyBitmap);
    return OS_Control.ReadyHead[highest_prio];
}

static Task_ref *Os_ReadyDequeueHighest(void)
{
    uint32 highest_prio;
    Task_ref *task;

    if (OS_Control.ReadyBitmap == 0UL)
    {
        return NULL_PTR;
    }
    highest_prio = 31UL - (uint32)__builtin_clz(OS_Control.ReadyBitmap);
    task = OS_Control.ReadyHead[highest_prio];
    if (task != NULL_PTR)
    {
        OS_Control.ReadyHead[highest_prio] = task->NextReady;
        if (OS_Control.ReadyHead[highest_prio] == NULL_PTR)
        {
            OS_Control.ReadyTail[highest_prio] = NULL_PTR;
            OS_Control.ReadyBitmap &= ~(1UL << highest_prio);
        }
        task->NextReady = NULL_PTR;
    }
    return task;
}

void MyRtos_IDLE_Task(void)
{
    for (;;)
    {
        #if !defined(__HOST_TEST__)
        __asm volatile("wfe");
        #endif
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
    OS_Control._S_MSP_Task = (os_addr_t)&_estack;
    OS_Control._E_MSP_Task = (OS_Control._S_MSP_Task - (os_addr_t)MainStackSize);
    OS_Control.PSP_Task_Locator = (OS_Control._E_MSP_Task - (os_addr_t)8U) & ~(os_addr_t)7U;

    if (OS_Control._E_MSP_Task < ((os_addr_t)&_end + (os_addr_t)RESERVED_HEAP_STACK))
    {
        return E_OS_STACKFAULT;
    }

    return E_OK;
}

/*
 * Initial task stack layout (high address -> low address):
 *   Hardware frame: xPSR, PC, LR, R12, R3, R2, R1, R0  (8 words)
 *   Software frame: R11, R10, R9, R8, R7, R6, R5, R4   (8 words)
 *   EXC_RETURN:     0xFFFFFFFD (Thread mode, PSP, basic frame) (1 word)
 */
StatusType MyRTOS_Create_TaskStack(Task_ref* Tref)
{
    uint32 j;

    if (Tref == NULL_PTR)
    {
        return E_OS_ID;
    }

    /* Place stack overflow guard word at bottom of task stack */
    *((uint32 *)Tref->_E_PSP_Task) = OS_STACK_CANARY;

    Tref->Current_PSP = (uint32 *)(Tref->_S_PSP_Task & ~(os_addr_t)7U);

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
    *(Tref->Current_PSP) = (uint32)(os_addr_t)Tref->p_TaskEntry;  /* PC */

    Tref->Current_PSP--;
    if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
    {
        return E_OS_STACKFAULT;
    }
    *(Tref->Current_PSP) = (uint32)(os_addr_t)Os_TaskExit;  /* LR */

    /* R12, R3, R2, R1, R0, R11..R4 (13 zero words) */
    for (j = 0UL; j < 13UL; j++)
    {
        Tref->Current_PSP--;
        if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
        {
            return E_OS_STACKFAULT;
        }
        *(Tref->Current_PSP) = 0UL;
    }

    /* Initial per-task EXC_RETURN: Thread mode, PSP, no FPU extended frame */
    Tref->Current_PSP--;
    if (Tref->Current_PSP <= (uint32 *)Tref->_E_PSP_Task)
    {
        return E_OS_STACKFAULT;
    }
    *(Tref->Current_PSP) = 0xFFFFFFFDUL;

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
    if (TRef->priority >= OS_MAX_PRIORITIES)
    {
        return E_OS_VALUE;
    }

    aligned_size = (TRef->Stack_Size + 7UL) & ~7UL;
    TRef->Stack_Size = aligned_size;
    TRef->TimingWaiting.Blocking = Disable;
    TRef->TimingWaiting.Ticks_Count = 0UL;
    TRef->HeldResCount = 0U;
    TRef->HeldResHead = NULL_PTR;
    TRef->EventsSet = 0UL;
    TRef->EventsWait = 0UL;
    TRef->Restarted = 0U;
    TRef->NextReady = NULL_PTR;
    TRef->basePriority = TRef->priority;
    TRef->IrqAllDisabled = 0U;
    TRef->IrqSuspendAllCnt = 0U;
    TRef->IrqSuspendOSCnt = 0U;
    TRef->IrqAllSavedBasepri = 0UL;
    TRef->IrqSuspendAllSavedBasepri = 0UL;
    TRef->IrqSuspendOSSavedBasepri = 0UL;
    TRef->CurrentBasepri = 0UL;

    TRef->TaskID = (TaskType)OS_Control.NoOfActiveTasks;
    TRef->_S_PSP_Task = OS_Control.PSP_Task_Locator & ~(os_addr_t)7U;
    TRef->_E_PSP_Task = (TRef->_S_PSP_Task - (os_addr_t)aligned_size);
    if (TRef->_E_PSP_Task < ((os_addr_t)&_end + (os_addr_t)RESERVED_HEAP_STACK))
    {
        return E_OS_STACKFAULT;
    }
    OS_Control.PSP_Task_Locator = (TRef->_E_PSP_Task - (os_addr_t)8U) & ~(os_addr_t)7U;

    Error_Status = MyRTOS_Create_TaskStack(TRef);

    if (Error_Status == E_OK)
    {
        OS_Control.OSTasks[OS_Control.NoOfActiveTasks] = TRef;
        OS_Control.TaskByID[TRef->TaskID] = TRef;
        OS_Control.NoOfActiveTasks++;
        TRef->TaskState = SUSPENDED;
    }

    return Error_Status;
}

void MyRTOS_StackOverflowHook(Task_ref* FaultyTask)
{
    OS_DisableIRQ();
    LastOverflowedTask = FaultyTask;
#if !defined(__HOST_TEST__)
    g_os_fault_info.active     = 1UL;
    g_os_fault_info.fault_type = OS_FAULT_STACK_OVERFLOW;
    if (FaultyTask != NULL_PTR)
    {
        g_os_fault_info.psp = (uint32)(os_addr_t)FaultyTask->Current_PSP;
    }
    ShutdownHook(E_OS_STACKFAULT);
    for (;;)
    {
        /* stack overflow trap: inspect LastOverflowedTask and g_os_fault_info */
    }
#else
    ShutdownHook(E_OS_STACKFAULT);
#endif
}

void MYRTOS_OS_SVC_Set(SVC_ID svc_id)
{
    (void)OS_SVC_Call(svc_id, 0U, 0U, 0U);
}

#if defined(__HOST_TEST__)
/* Host simulation of SVC call: invokes OS_SVC directly with a synthetic stacked frame */
StatusType OS_SVC_Call(SVC_ID svc_id, os_addr_t arg0, os_addr_t arg1, os_addr_t arg2)
{
    static uint8 svc_insn[2] = { 0U, 0xDFU };
    os_addr_t frame[8];

    svc_insn[0] = (uint8)svc_id;
    frame[0] = arg0;
    frame[1] = arg1;
    frame[2] = arg2;
    frame[3] = 0U;
    frame[4] = 0U;
    frame[5] = 0U;
    frame[6] = (os_addr_t)&svc_insn[2];
    frame[7] = 0x01000000U;

    OS_SVC(frame);
    return (StatusType)frame[0];
}
#else
/*
 * Portable Cortex-M3 / Cortex-M4 SVC dispatcher:
 * Passes arg0..arg2 in r0..r2, returns StatusType from r0 (written to Stack_Frame[0] by OS_SVC).
 */
StatusType OS_SVC_Call(SVC_ID svc_id, os_addr_t arg0, os_addr_t arg1, os_addr_t arg2)
{
#if defined(__CPPCHECK__)
    (void)svc_id;
    (void)arg0;
    (void)arg1;
    (void)arg2;
    return E_OK;
#else
    register os_addr_t r0 __asm("r0") = arg0;
    register os_addr_t r1 __asm("r1") = arg1;
    register os_addr_t r2 __asm("r2") = arg2;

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
    case SVC_GetResource:
        __asm volatile("svc #0x03" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ReleaseResource:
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
    case SVC_DisableAllInterrupts:
        __asm volatile("svc #0x1B" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_EnableAllInterrupts:
        __asm volatile("svc #0x1C" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_SuspendAllInterrupts:
        __asm volatile("svc #0x1D" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ResumeAllInterrupts:
        __asm volatile("svc #0x1E" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_SuspendOSInterrupts:
        __asm volatile("svc #0x1F" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    case SVC_ResumeOSInterrupts:
        __asm volatile("svc #0x20" : "+r"(r0) : "r"(r1), "r"(r2) : "r3", "r12", "lr", "memory");
        break;
    default:
        r0 = (os_addr_t)E_OS_NOFUNC;
        break;
    }

    return (StatusType)r0;
#endif
}
#endif

/* Maintained for backwards compatibility; ready lists are now updated incrementally in O(1) */
void MYRTOS_Update_Sch_teble(void)
{
    uint32 i;
    Task_ref *task;

    OS_Control.ReadyBitmap = 0UL;
    for (i = 0UL; i < OS_MAX_PRIORITIES; i++)
    {
        OS_Control.ReadyHead[i] = NULL_PTR;
        OS_Control.ReadyTail[i] = NULL_PTR;
    }
    for (i = 0UL; i < OS_Control.NoOfActiveTasks; i++)
    {
        task = OS_Control.OSTasks[i];
        if ((task != NULL_PTR) && (task->TaskState == READY))
        {
            Os_ReadyEnqueue(task);
        }
    }
}

void Decide_whatNext(void)
{
    Task_ref* Cur = OS_Control.CurrentTask;
    Task_ref* Highest = NULL_PTR;
    Task_ref* Pick = NULL_PTR;
    uint8 SwitchNeeded = 0U;
    uint32 primask = OS_EnterCritical();

    if (Cur == NULL_PTR)
    {
        OS_ExitCritical(primask);
        return;
    }

    /* Allow a higher-priority task to override a pending NextTask before PendSV runs */
    if (OS_Control.NextTask != NULL_PTR)
    {
        Highest = Os_ReadyPeekHighest();
        if ((Highest != NULL_PTR) && (Highest->priority > OS_Control.NextTask->priority))
        {
            OS_Control.NextTask->TaskState = READY;
            Os_ReadyEnqueue(OS_Control.NextTask);
            OS_Control.NextTask = NULL_PTR;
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
    Highest = Os_ReadyPeekHighest();
    if (Cur->TaskState != RUNNING)
    {
        SwitchNeeded = 1U;
    }
    else if ((Highest != NULL_PTR) && (Highest->priority > Cur->priority))
    {
        SwitchNeeded = 1U;
    }
    else
    {
        SwitchNeeded = 0U;
    }

    if (SwitchNeeded != 0U)
    {
        Pick = Os_ReadyDequeueHighest();
        if (Pick != NULL_PTR)
        {
            Pick->TaskState = RUNNING;
            if ((Pick != Cur) && (Cur->TaskState == RUNNING))
            {
                Cur->TaskState = READY;
                Os_ReadyEnqueue(Cur);
            }
            OS_Control.NextTask = Pick;
        }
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
    Os_ReadyEnqueue(Task);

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

    if (Cur->TaskClass == TASK_EXTENDED)
    {
        Cur->EventsSet  = 0UL;
        Cur->EventsWait = 0UL;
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
            Os_ReadyEnqueue(Cur);
        }
    }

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
        Os_ReadyEnqueue(Cur);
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

/* Self-only timing delay helper (usable by both Basic and Extended tasks) */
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

    Decide_whatNext();
    if (OS_Control.NextTask != NULL_PTR)
    {
        trigger_OS_PendSV();
    }
    return E_OK;
}

/* ---- Resource Management (OSEK Priority Ceiling: higher number = higher priority) ---- */

StatusType Os_GetResource_Internal(ResourceType ResID)
{
    Task_ref* Cur = OS_Control.CurrentTask;
    Resource_t* Res;

    if ((ResID >= NumberOfConfiguredResources) || (Cur == NULL_PTR))
    {
        return E_OS_ID;
    }
    Res = &OsResources[ResID];

    /* OSEK OS 2.2.3: return E_OS_ACCESS if already occupied, unauthorized, or prio > ceiling */
    if (Res->Owner != NULL_PTR)
    {
        return E_OS_ACCESS;
    }
    if ((Res->AccessMask != 0UL) && ((Res->AccessMask & (1UL << Cur->TaskID)) == 0UL))
    {
        return E_OS_ACCESS;
    }
    if (Cur->basePriority > Res->CeilingPriority)
    {
        return E_OS_ACCESS;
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

StatusType Os_ReleaseResource_Internal(ResourceType ResID)
{
    Task_ref* Cur = OS_Control.CurrentTask;
    Resource_t* Res;

    if ((ResID >= NumberOfConfiguredResources) || (Cur == NULL_PTR))
    {
        return E_OS_ID;
    }
    Res = &OsResources[ResID];

    if (Res->Owner != Cur)
    {
        return E_OS_NOFUNC;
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
        Os_ReadyEnqueue(Task);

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

    st->status        = SCHEDULETABLE_RUNNING;
    st->startTick     = startTick;
    st->nextExpiryIdx = 0U;
    st->waitingFinal  = 0U;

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
            (Os_IsTickDue(ctr->value, st->nextExpiryTick, ctr->maxallowedvalue) == TRUE))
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

    /* 1) Check all active alarms attached to this counter (due-or-overdue, wrap-safe) */
    for (i = 0U; i < NumberOfConfiguredAlarms; i++)
    {
        Alarm_t* alm = &OsAlarms[i];

        if ((alm->active != 0U) &&
            (alm->counterId == CounterID) &&
            (Os_IsTickDue(ctr->value, alm->expiry, ctr->maxallowedvalue) == TRUE))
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

/* ---- Per-Task Interrupt Control Services (privileged SVC, BASEPRI-based) ---- */

void Os_DisableAllInterrupts_Internal(void)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if ((OS_GetIPSR() == 0UL) && (cur != NULL_PTR))
    {
        if (cur->IrqAllDisabled == 0U)
        {
            cur->IrqAllSavedBasepri = OS_GetBASEPRI();
            cur->IrqAllDisabled = 1U;
            cur->CurrentBasepri = OS_BASEPRI_MASK_ALL;
            OS_SetBASEPRI(OS_BASEPRI_MASK_ALL);
        }
    }
    else
    {
        if (s_isr_all_disabled == 0U)
        {
            s_isr_all_saved_basepri = OS_GetBASEPRI();
            s_isr_all_disabled = 1U;
            OS_SetBASEPRI(OS_BASEPRI_MASK_ALL);
        }
    }
}

void Os_EnableAllInterrupts_Internal(void)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if ((OS_GetIPSR() == 0UL) && (cur != NULL_PTR))
    {
        if (cur->IrqAllDisabled != 0U)
        {
            cur->IrqAllDisabled = 0U;
            cur->CurrentBasepri = cur->IrqAllSavedBasepri;
            OS_SetBASEPRI(cur->IrqAllSavedBasepri);
        }
    }
    else
    {
        if (s_isr_all_disabled != 0U)
        {
            s_isr_all_disabled = 0U;
            OS_SetBASEPRI(s_isr_all_saved_basepri);
        }
    }
}

void Os_SuspendAllInterrupts_Internal(void)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if ((OS_GetIPSR() == 0UL) && (cur != NULL_PTR))
    {
        if (cur->IrqSuspendAllCnt == 0U)
        {
            cur->IrqSuspendAllSavedBasepri = OS_GetBASEPRI();
            cur->CurrentBasepri = OS_BASEPRI_MASK_ALL;
            OS_SetBASEPRI(OS_BASEPRI_MASK_ALL);
        }
        cur->IrqSuspendAllCnt++;
    }
    else
    {
        if (s_isr_sus_all_cnt == 0U)
        {
            s_isr_sus_all_saved_basepri = OS_GetBASEPRI();
            OS_SetBASEPRI(OS_BASEPRI_MASK_ALL);
        }
        s_isr_sus_all_cnt++;
    }
}

void Os_ResumeAllInterrupts_Internal(void)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if ((OS_GetIPSR() == 0UL) && (cur != NULL_PTR))
    {
        if (cur->IrqSuspendAllCnt > 0U)
        {
            cur->IrqSuspendAllCnt--;
            if (cur->IrqSuspendAllCnt == 0U)
            {
                cur->CurrentBasepri = cur->IrqSuspendAllSavedBasepri;
                OS_SetBASEPRI(cur->IrqSuspendAllSavedBasepri);
            }
        }
    }
    else
    {
        if (s_isr_sus_all_cnt > 0U)
        {
            s_isr_sus_all_cnt--;
            if (s_isr_sus_all_cnt == 0U)
            {
                OS_SetBASEPRI(s_isr_sus_all_saved_basepri);
            }
        }
    }
}

void Os_SuspendOSInterrupts_Internal(void)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if ((OS_GetIPSR() == 0UL) && (cur != NULL_PTR))
    {
        if (cur->IrqSuspendOSCnt == 0U)
        {
            cur->IrqSuspendOSSavedBasepri = OS_GetBASEPRI();
            cur->CurrentBasepri = OS_BASEPRI_MASK_OS;
            OS_SetBASEPRI(OS_BASEPRI_MASK_OS);
        }
        cur->IrqSuspendOSCnt++;
    }
    else
    {
        if (s_isr_sus_os_cnt == 0U)
        {
            s_isr_sus_os_saved_basepri = OS_GetBASEPRI();
            OS_SetBASEPRI(OS_BASEPRI_MASK_OS);
        }
        s_isr_sus_os_cnt++;
    }
}

void Os_ResumeOSInterrupts_Internal(void)
{
    Task_ref *cur = OS_Control.CurrentTask;

    if ((OS_GetIPSR() == 0UL) && (cur != NULL_PTR))
    {
        if (cur->IrqSuspendOSCnt > 0U)
        {
            cur->IrqSuspendOSCnt--;
            if (cur->IrqSuspendOSCnt == 0U)
            {
                cur->CurrentBasepri = cur->IrqSuspendOSSavedBasepri;
                OS_SetBASEPRI(cur->IrqSuspendOSSavedBasepri);
            }
        }
    }
    else
    {
        if (s_isr_sus_os_cnt > 0U)
        {
            s_isr_sus_os_cnt--;
            if (s_isr_sus_os_cnt == 0U)
            {
                OS_SetBASEPRI(s_isr_sus_os_saved_basepri);
            }
        }
    }
}

/* Execute specific OS service in Handler mode (privileged).
 * Stack_Frame layout: r0, r1, r2, r3, r12, lr, pc, xpsr */
void OS_SVC(os_addr_t *Stack_Frame)
{
    uint8 SVC_Number = 0U;
    os_addr_t arg0 = Stack_Frame[0];
    os_addr_t arg1 = Stack_Frame[1];
    os_addr_t arg2 = Stack_Frame[2];
    StatusType ret = E_OK;

    SVC_Number = *((const uint8 *)(((const uint8 *)Stack_Frame[6]) - 2U));

    switch (SVC_Number)
    {
    case SVC_Activatetask:
        ret = Os_ActivateTask_Internal((TaskType)arg0);
        break;
    case SVC_terminateTask:
        ret = Os_TerminateTask_Internal();
        break;
    case SVC_TaskWaitingTime:
        ret = Os_TaskWait_Internal((TaskType)arg0, (uint32)arg1);
        break;
    case SVC_GetResource:
        ret = Os_GetResource_Internal((ResourceType)arg0);
        break;
    case SVC_ReleaseResource:
        ret = Os_ReleaseResource_Internal((ResourceType)arg0);
        break;
    case SVC_Schedule:
        ret = Os_Schedule_Internal();
        break;
    case SVC_StartOS:
        OS_Control.FirstTaskLaunched = 1U;
        Start_Ticker();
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
    case SVC_DisableAllInterrupts:
        Os_DisableAllInterrupts_Internal();
        break;
    case SVC_EnableAllInterrupts:
        Os_EnableAllInterrupts_Internal();
        break;
    case SVC_SuspendAllInterrupts:
        Os_SuspendAllInterrupts_Internal();
        break;
    case SVC_ResumeAllInterrupts:
        Os_ResumeAllInterrupts_Internal();
        break;
    case SVC_SuspendOSInterrupts:
        Os_SuspendOSInterrupts_Internal();
        break;
    case SVC_ResumeOSInterrupts:
        Os_ResumeOSInterrupts_Internal();
        break;
    default:
        ret = E_OS_NOFUNC;
        break;
    }

    if (ret != E_OK)
    {
        ErrorHook(ret);
    }

    Stack_Frame[0] = (os_addr_t)ret;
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
        if (((os_addr_t)psp <= cur->_E_PSP_Task) || (*(const uint32 *)cur->_E_PSP_Task != OS_STACK_CANARY))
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
        /* Restore incoming task's BASEPRI interrupt mask state */
        OS_SetBASEPRI(OS_Control.CurrentTask->CurrentBasepri);
        PreTaskHook();
    }

    return OS_Control.CurrentTask->Current_PSP;
}

#if !defined(__HOST_TEST__)
/*
 * Pure-assembly PendSV handler: portable across Cortex-M3 and Cortex-M4/M4F.
 * Saves/restores EXC_RETURN per task so mixed FPU / non-FPU tasks never corrupt stack frames.
 */
__attribute__((naked)) void PendSV_Handler(void)
{
    __asm volatile(
        "mrs   r0, psp           \n\t"
#if (OS_HAS_FPU == 1U)
        "tst   lr, #0x10         \n\t"
        "it    eq                \n\t"
        "vstmdbeq r0!, {s16-s31} \n\t"
#endif
        "stmdb r0!, {r4-r11}     \n\t"
        "stmdb r0!, {lr}         \n\t"  /* save outgoing task's EXC_RETURN */
        "bl    Os_SwitchContext  \n\t"
        "ldmia r0!, {lr}         \n\t"  /* restore incoming task's EXC_RETURN */
        "ldmia r0!, {r4-r11}     \n\t"
#if (OS_HAS_FPU == 1U)
        "tst   lr, #0x10         \n\t"
        "it    eq                \n\t"
        "vldmiaeq r0!, {s16-s31} \n\t"
#endif
        "msr   psp, r0           \n\t"
        "bx    lr                \n\t"
    );
}
#endif

void MYRTOS_Update_TasksWaitingTime(void)
{
    uint32 i;
    Task_ref *task;

    for (i = 0UL; i < OS_Control.NoOfActiveTasks; i++)
    {
        task = OS_Control.OSTasks[i];
        if ((task != NULL_PTR) &&
            (task->TaskState == WAITING) &&
            (task->TimingWaiting.Blocking == Enable))
        {
            task->TimingWaiting.Ticks_Count--;
            if (task->TimingWaiting.Ticks_Count == 0UL)
            {
                task->TimingWaiting.Blocking = Disable;
                task->TaskState = READY;
                Os_ReadyEnqueue(task);
            }
        }
    }

    /* Tick system counter 0 (1 ms SysTick), fire due alarms and schedule tables */
    if ((OS_Control.OSmodeID == OsRunning) && (NumberOfConfiguredCounters > 0U))
    {
        (void)Os_IncrementCounter_Internal(0U);
    }

    if (OS_Control.OSmodeID == OsRunning)
    {
        Decide_whatNext();
        if (OS_Control.NextTask != NULL_PTR)
        {
            trigger_OS_PendSV();
        }
    }
}
