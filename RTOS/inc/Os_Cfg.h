/*
 * Os_Cfg.h
 *
 *  Created on: Oct 2, 2026
 *      Author: pc
 */

#ifndef OS_CFG_H_
#define OS_CFG_H_

/* Task IDs (validated by static assertions in Os_Cfg.c) */
#define IDLE_ID                 (0U)
#define TASK1_ID                (1U)
#define TASK2_ID                (2U)
#define TASK3_ID                (3U)

/* Resource IDs */
#define OS_RES_0_ID             (0U)
#define OS_RES_1_ID             (1U)

/* Counter IDs */
#define OS_COUNTER_SYS_ID       (0U)

/* Alarm IDs */
#define OS_ALARM_0_ID           (0U)

/* Schedule Table IDs */
#define OS_SCHTBL_0_ID          (0U)

#endif /* OS_CFG_H_ */
