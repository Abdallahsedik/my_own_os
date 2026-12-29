/*
 * Os_Types.h
 *
 * AUTOSAR OS (ECC2, SC1) / OSEK OS 2.2.3 Standard Types
 */

#ifndef OS_TYPES_H
#define OS_TYPES_H

#include "Std_Types.h"

/* ---- Task identification ---- */
typedef uint8 TaskType;
typedef TaskType* TaskRefType;         /* for GetTaskID (OUT param) */
#define INVALID_TASK                ((TaskType)0xFFU)

/* ---- Task states ---- */
typedef enum
{
    SUSPENDED = 0,
    READY     = 1,
    RUNNING   = 2,
    WAITING   = 3
} TaskStateType;
typedef TaskStateType* TaskStateRefType;

/* ---- Resources ---- */
typedef uint8 ResourceType;

/* ---- Application mode (for StartOS / AUTOSTART) ---- */
typedef uint8 AppModeType;
#define OSDEFAULTAPPMODE            ((AppModeType)0U)

/* ---- OSEK Events ---- */
typedef uint32 EventMaskType;
typedef EventMaskType* EventMaskRefType;

/* ---- OSEK/AUTOSAR Counters & Alarms ---- */
typedef uint8 CounterType;
typedef uint32 TickType;
typedef TickType* TickRefType;
typedef uint8 AlarmType;

typedef struct
{
    TickType maxallowedvalue;
    TickType ticksperbase;
    TickType mincycle;
} AlarmBaseType;
typedef AlarmBaseType* AlarmBaseRefType;

typedef enum
{
    ALARM_ACTION_ACTIVATE_TASK = 0,
    ALARM_ACTION_SET_EVENT     = 1,
    ALARM_ACTION_CALLBACK      = 2
} AlarmActionType;

typedef void (*AlarmCallbackType)(void);

/* ---- AUTOSAR SC1 Schedule Tables ---- */
typedef uint8 ScheduleTableType;
#define INVALID_SCHEDULETABLE       ((ScheduleTableType)0xFFU)

typedef enum
{
    SCHEDULETABLE_STOPPED                  = 0,
    SCHEDULETABLE_NEXT                     = 1,
    SCHEDULETABLE_WAITING                  = 2,
    SCHEDULETABLE_RUNNING                  = 3,
    SCHEDULETABLE_RUNNING_AND_SYNCHRONOUS  = 4
} ScheduleTableStatusType;
typedef ScheduleTableStatusType* ScheduleTableStatusRefType;

typedef enum
{
    ST_ACTION_ACTIVATE_TASK = 0,
    ST_ACTION_SET_EVENT     = 1
} ScheduleTableActionKind_t;

/* ---- Error codes: E_OK + OSEK standard set + AUTOSAR extras ---- */
#define E_OS_ACCESS                 ((StatusType)0x01U)  /* Access denied / wrong task class       */
#define E_OS_CALLEVEL               ((StatusType)0x02U)  /* Called from wrong context              */
#define E_OS_ID                     ((StatusType)0x03U)  /* ID out of range or NULL pointer        */
#define E_OS_LIMIT                  ((StatusType)0x04U)  /* Too many activations / limit exceeded  */
#define E_OS_NOFUNC                 ((StatusType)0x05U)  /* Function not available / not in use    */
#define E_OS_RESOURCE               ((StatusType)0x06U)  /* Resource still occupied / unavailable  */
#define E_OS_STATE                  ((StatusType)0x07U)  /* Task/object in incorrect state         */
#define E_OS_VALUE                  ((StatusType)0x08U)  /* Parameter value out of range           */
#define E_OS_STACKFAULT             ((StatusType)0x09U)  /* Stack overflow / insufficient stack    */
#define E_OS_PROTECTION_MEMORY      ((StatusType)0x0AU)
#define E_OS_ILLEGAL                ((StatusType)0x0BU)

#define TASK(name)                  void name(void)
#define ISR(name)                   void name(void)      /* Cat.2 ISR */
#define DeclareTask(name)           extern TaskType Task_##name
#define DeclareResource(name)       extern ResourceType Res_##name

#endif /* OS_TYPES_H */
