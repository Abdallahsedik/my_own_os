/*
 * Scheduler.h
 *
 *  Created on: Sep 27, 2026
 *      Author: pc
 */

#ifndef INC_SCHEDULER_H_
#define INC_SCHEDULER_H_

#include "Cortexmx_OsPorting.h"
#include "Os_Types.h"

#define MAX_TASKS                (16U)         /* max number of tasks */
#define OS_MAX_PRIORITIES        (32U)         /* priorities 0..31 (higher = higher priority, Idle = 0) */
#define OS_MAX_RESOURCES         (8U)          /* max number of configured OSEK resources */
#define OS_MAX_COUNTERS          (2U)          /* max number of OSEK/AUTOSAR counters */
#define OS_MAX_ALARMS            (8U)          /* max number of OSEK/AUTOSAR alarms */
#define OS_MAX_SCHEDULE_TABLES   (4U)          /* max number of AUTOSAR SC1 schedule tables */
#define OS_STACK_CANARY          (0xDEADBEEFUL) /* stack overflow guard word at _E_PSP_Task */
#define OS_IDLE_PRIORITY         (0U)          /* OSEK: lowest priority = 0, higher number = higher priority */
#define OS_TASK_NAME_MAX_LEN     (30U)

#define OS_INVALID_RESOURCE      ((ResourceType)0xFFU)

typedef enum
{
    SVC_Activatetask = 0,
    SVC_terminateTask,
    SVC_TaskWaitingTime,
    SVC_GetResource,
    SVC_ReleaseResource,
    SVC_Schedule,
    SVC_StartOS,
    SVC_ShutdownOS,
    SVC_SetEvent,
    SVC_ClearEvent,
    SVC_GetEvent,
    SVC_WaitEvent,
    SVC_ChainTask,
    SVC_GetTaskID,
    SVC_SetRelAlarm,
    SVC_SetAbsAlarm,
    SVC_CancelAlarm,
    SVC_GetAlarm,
    SVC_GetAlarmBase,
    SVC_GetCounterValue,
    SVC_GetElapsedValue,
    SVC_IncrementCounter,
    SVC_StartScheduleTableRel,
    SVC_StartScheduleTableAbs,
    SVC_StopScheduleTable,
    SVC_NextScheduleTable,
    SVC_GetScheduleTableStatus,
    SVC_DisableAllInterrupts,
    SVC_EnableAllInterrupts,
    SVC_SuspendAllInterrupts,
    SVC_ResumeAllInterrupts,
    SVC_SuspendOSInterrupts,
    SVC_ResumeOSInterrupts
} SVC_ID;

typedef enum
{
    TASK_BASIC    = 0,
    TASK_EXTENDED = 1
} TaskClass_t;

typedef enum
{
    FULL_PREEMPTIVE = 0,
    NON_PREEMPTIVE  = 1
} SchedulingType_t;

typedef enum
{
    Enable  = 0,
    Disable = 1
} OS_BlockingState_t;

typedef enum
{
    OSsuspend = 0,
    OsRunning = 1
} OS_Mode_t;

typedef struct Resource_t Resource_t;

typedef struct Task_ref
{
    TaskType         TaskID;
    TaskClass_t      TaskClass;
    uint8            MaxActivations;   /* basic tasks only */
    uint8            ActivationCount;  /* running + pending activations */
    uint8            Restarted;        /* for basic task to rebuild the task stack */
    uint8            HeldResCount;     /* number of currently held resources */
    Resource_t*      HeldResHead;      /* LIFO stack head of held resources */
    EventMaskType    EventsSet;        /* OSEK events currently set on this task */
    EventMaskType    EventsWait;       /* OSEK events this task is waiting for */
    SchedulingType_t SchedType;        /* pre-compile config */
    uint32           Stack_Size;
    uint8            priority;         /* current effective priority (Idle = 0) */
    uint8            basePriority;     /* configured static priority */
    void           (*p_TaskEntry)(void); /* pointer to Task C Function */
    uint8            AutoStart;
    os_addr_t        _S_PSP_Task;
    os_addr_t        _E_PSP_Task;
    uint32*          Current_PSP;
    char             TaskName[OS_TASK_NAME_MAX_LEN];
    TaskStateType    TaskState;
    struct Task_ref* NextReady;        /* intrusive ready-list link (per priority) */
    struct
    {
        OS_BlockingState_t Blocking;
        uint32             Ticks_Count;
    } TimingWaiting;
    /* Per-task interrupt control state (prevents cross-task Resume corruption) */
    uint8            IrqAllDisabled;
    uint8            IrqSuspendAllCnt;
    uint8            IrqSuspendOSCnt;
    uint32           IrqAllSavedBasepri;
    uint32           IrqSuspendAllSavedBasepri;
    uint32           IrqSuspendOSSavedBasepri;
    uint32           CurrentBasepri;
} Task_ref;

typedef struct
{
    Task_ref*        OSTasks[MAX_TASKS];            /* task table in creation order */
    Task_ref*        TaskByID[MAX_TASKS];           /* O(1) lookup by TaskID */
    Task_ref*        ReadyHead[OS_MAX_PRIORITIES];  /* per-priority FIFO ready list head */
    Task_ref*        ReadyTail[OS_MAX_PRIORITIES];  /* per-priority FIFO ready list tail */
    uint32           ReadyBitmap;                   /* bit p set iff ReadyHead[p] != NULL */
    os_addr_t        _S_MSP_Task;
    os_addr_t        _E_MSP_Task;
    os_addr_t        PSP_Task_Locator;
    uint32           NoOfActiveTasks;
    Task_ref*        CurrentTask;
    Task_ref*        NextTask;
    OS_Mode_t        OSmodeID;
    volatile uint8   FirstTaskLaunched;             /* 0 until OS_LaunchFirstTask sets PSP */
} OS_Control_t;
extern OS_Control_t OS_Control;

struct Resource_t
{
    uint8       CeilingPriority;   /* OSEK: highest priority of tasks using this resource */
    uint32      AccessMask;        /* bitmask of TaskIDs authorized to acquire this resource */
    Task_ref*   Owner;
    uint8       PreviousPriority;  /* owner's original priority before ceiling boost */
    Resource_t* PrevRes;           /* previous held resource for LIFO release order */
};

/* Compile-time config for resources */
typedef struct
{
    uint8  CeilingPriority;
    uint32 AccessMask;             /* bit (1UL << TaskID) per authorized task */
} ResourceConfig_t;

/* ---- OSEK/AUTOSAR Counter & Alarm runtime state ---- */
typedef struct
{
    TickType value;
    TickType maxallowedvalue;
    TickType ticksperbase;
    TickType mincycle;
} Counter_t;

typedef struct
{
    uint8             active;
    CounterType       counterId;
    TickType          expiry;
    TickType          cycle;
    AlarmActionType   action;
    TaskType          taskId;
    EventMaskType     eventMask;
    AlarmCallbackType callback;
} Alarm_t;

/* ---- AUTOSAR SC1 Schedule Table types ---- */
typedef struct
{
    ScheduleTableActionKind_t kind;
    TaskType                  taskId;
    EventMaskType             eventMask;
} ScheduleTableAction_t;

typedef struct
{
    TickType                     offset;      /* ticks from table start (0..duration) */
    const ScheduleTableAction_t* actions;     /* pointer to action array */
    uint8                        numActions;  /* number of actions at this expiry point */
} ExpiryPointConfig_t;

typedef struct
{
    CounterType                counterId;
    uint8                      repeating;       /* 0 = single-shot, 1 = repeating */
    TickType                   duration;        /* total length of schedule table in ticks */
    const ExpiryPointConfig_t* expiryPoints;    /* sorted ascending by offset */
    uint8                      numExpiryPoints; /* number of expiry points */
} ScheduleTableConfig_t;

typedef struct
{
    ScheduleTableStatusType status;
    CounterType             counterId;
    uint8                   repeating;
    TickType                duration;
    TickType                startTick;       /* counter value at start of current iteration */
    TickType                nextExpiryTick;  /* absolute counter value of next event/end */
    uint8                   nextExpiryIdx;   /* index into expiryPoints (or numExpiryPoints for end) */
    uint8                   waitingFinal;    /* 1 when waiting for duration end after last expiry point */
    ScheduleTableType       nextTableId;     /* chained table for NextScheduleTable */
} ScheduleTable_t;

/* Compile-time config for tasks */
typedef struct
{
    void           (*TaskEntry)(void);
    uint32           StackSize;
    uint8            Priority;        /* OSEK: higher number = higher priority (Idle = 0) */
    const char*      TaskName;
    uint8            AutoStart;
    TaskClass_t      Class;
    uint8            MaxActivations;
    SchedulingType_t SchedType;
} TaskConfig_t;

/* Compile-time config for counters */
typedef struct
{
    TickType maxallowedvalue;
    TickType ticksperbase;
    TickType mincycle;
} CounterConfig_t;

/* Compile-time config for alarms */
typedef struct
{
    CounterType       counterId;
    AlarmActionType   action;
    TaskType          taskId;
    EventMaskType     eventMask;
    AlarmCallbackType callback;
} AlarmConfig_t;

extern const TaskConfig_t TaskConfigTable[];
extern const uint8 NumberOfConfiguredTasks;

extern const ResourceConfig_t ResourceConfigTable[];
extern const uint8 NumberOfConfiguredResources;

extern const CounterConfig_t CounterConfigTable[];
extern const uint8 NumberOfConfiguredCounters;

extern const AlarmConfig_t AlarmConfigTable[];
extern const uint8 NumberOfConfiguredAlarms;

extern const ScheduleTableConfig_t ScheduleTableConfigTable[];
extern const uint8 NumberOfConfiguredScheduleTables;

extern Task_ref TasksPool[MAX_TASKS];
extern Resource_t OsResources[OS_MAX_RESOURCES];
#define IDLE_Task   (&TasksPool[0])

/* Hook diagnostic variables (inspectable in debugger) */
extern volatile StatusType g_os_last_error;
extern volatile uint32     g_os_error_count;
extern volatile StatusType g_os_shutdown_error;
extern volatile uint8      g_os_startup_called;
extern volatile Task_ref*  LastOverflowedTask;

StatusType MYRTOS_Create_task(Task_ref *TRef);
void MYRTOS_Update_TasksWaitingTime(void);
void MyRTOS_StackOverflowHook(Task_ref* FaultyTask);
StatusType MyRTOS_Create_TaskStack(Task_ref* Tref);
void MYRTOS_Update_Sch_teble(void);
StatusType MYRTOS_Create_MainStack(void);

Task_ref* Os_GetTask(TaskType TaskID);
void MYRTOS_OS_SVC_Set(SVC_ID svc_id);
StatusType OS_SVC_Call(SVC_ID svc_id, os_addr_t arg0, os_addr_t arg1, os_addr_t arg2);

StatusType Os_ActivateTask_Internal(TaskType TaskID);
StatusType Os_TerminateTask_Internal(void);
StatusType Os_ChainTask_Internal(TaskType TaskID);
StatusType Os_GetTaskID_Internal(TaskRefType TaskID);
StatusType Os_TaskWait_Internal(TaskType TaskID, uint32 NoTicks);
StatusType Os_GetResource_Internal(ResourceType ResID);
StatusType Os_ReleaseResource_Internal(ResourceType ResID);
StatusType Os_Schedule_Internal(void);
StatusType Os_SetEvent_Internal(TaskType TaskID, EventMaskType Mask);
StatusType Os_ClearEvent_Internal(EventMaskType Mask);
StatusType Os_GetEvent_Internal(TaskType TaskID, EventMaskRefType Event);
StatusType Os_WaitEvent_Internal(EventMaskType Mask);
StatusType Os_GetAlarmBase_Internal(AlarmType AlarmID, AlarmBaseRefType Info);
StatusType Os_GetAlarm_Internal(AlarmType AlarmID, TickRefType Tick);
StatusType Os_SetRelAlarm_Internal(AlarmType AlarmID, TickType increment, TickType cycle);
StatusType Os_SetAbsAlarm_Internal(AlarmType AlarmID, TickType start, TickType cycle);
StatusType Os_CancelAlarm_Internal(AlarmType AlarmID);
StatusType Os_GetCounterValue_Internal(CounterType CounterID, TickRefType Value);
StatusType Os_GetElapsedValue_Internal(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue);
StatusType Os_IncrementCounter_Internal(CounterType CounterID);

StatusType Os_StartScheduleTableRel_Internal(ScheduleTableType ScheduleTableID, TickType Offset);
StatusType Os_StartScheduleTableAbs_Internal(ScheduleTableType ScheduleTableID, TickType Start);
StatusType Os_StopScheduleTable_Internal(ScheduleTableType ScheduleTableID);
StatusType Os_NextScheduleTable_Internal(ScheduleTableType ScheduleTableID_From,
                                         ScheduleTableType ScheduleTableID_To);
StatusType Os_GetScheduleTableStatus_Internal(ScheduleTableType ScheduleTableID,
                                              ScheduleTableStatusRefType ScheduleStatus);

void Os_DisableAllInterrupts_Internal(void);
void Os_EnableAllInterrupts_Internal(void);
void Os_SuspendAllInterrupts_Internal(void);
void Os_ResumeAllInterrupts_Internal(void);
void Os_SuspendOSInterrupts_Internal(void);
void Os_ResumeOSInterrupts_Internal(void);

void Decide_whatNext(void);
void MyRtos_IDLE_Task(void);
void OS_SVC(os_addr_t *Stack_Frame);
uint32 *Os_SwitchContext(uint32 *psp);

/* OSEK/AUTOSAR Hooks (weak defaults provided in OS.c; override in application if needed) */
void ErrorHook(StatusType Error);
void PreTaskHook(void);
void PostTaskHook(void);
void StartupHook(void);
void ShutdownHook(StatusType Error);

#endif /* INC_SCHEDULER_H_ */
