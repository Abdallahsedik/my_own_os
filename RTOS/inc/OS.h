/*
 * OS.h
 *
 *  Created on: Oct 2, 2026
 *      Author: pc
 */

#ifndef INC_OS_H_
#define INC_OS_H_

#include "Os_Types.h"
#include "Scheduler.h"
#include "Os_Cfg.h"

/* ---- Task management ---- */
StatusType ActivateTask(TaskType TaskID);
StatusType TerminateTask(void);
StatusType ChainTask(TaskType TaskID);
StatusType GetTaskID(TaskRefType TaskID);
StatusType GetTaskState(TaskType TaskID, TaskStateRefType State);
StatusType Schedule(void);

/* ---- OS execution control ---- */
void StartOS(AppModeType Mode);
StatusType Start_OS(void);
void ShutdownOS(StatusType Error);

/* ---- Timing / delay (non-OSEK helper; self-only) ---- */
StatusType TaskWait(TaskType TaskID, uint32 NoTicks);
StatusType Os_Delay(uint32 NoTicks);

/* ---- Resource management (OSEK priority ceiling protocol, consistent with DeclareResource) ---- */
StatusType GetResource(ResourceType ResID);
StatusType ReleaseResource(ResourceType ResID);

/* ---- Event control (ECC2) ---- */
StatusType SetEvent(TaskType TaskID, EventMaskType Mask);
StatusType ClearEvent(EventMaskType Mask);
StatusType GetEvent(TaskType TaskID, EventMaskRefType Event);
StatusType WaitEvent(EventMaskType Mask);

/* ---- Counters & Alarms ---- */
StatusType GetCounterValue(CounterType CounterID, TickRefType Value);
StatusType GetElapsedValue(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue);
StatusType IncrementCounter(CounterType CounterID);
StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info);
StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick);
StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle);
StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle);
StatusType CancelAlarm(AlarmType AlarmID);

/* ---- Schedule Tables (AUTOSAR SC1) ---- */
StatusType StartScheduleTableRel(ScheduleTableType ScheduleTableID, TickType Offset);
StatusType StartScheduleTableAbs(ScheduleTableType ScheduleTableID, TickType Start);
StatusType StopScheduleTable(ScheduleTableType ScheduleTableID);
StatusType NextScheduleTable(ScheduleTableType ScheduleTableID_From,
                             ScheduleTableType ScheduleTableID_To);
StatusType GetScheduleTableStatus(ScheduleTableType ScheduleTableID,
                                  ScheduleTableStatusRefType ScheduleStatus);

/* ---- Interrupt handling ---- */
void DisableAllInterrupts(void);
void EnableAllInterrupts(void);
void SuspendAllInterrupts(void);
void ResumeAllInterrupts(void);
void SuspendOSInterrupts(void);
void ResumeOSInterrupts(void);

#endif /* INC_OS_H_ */
