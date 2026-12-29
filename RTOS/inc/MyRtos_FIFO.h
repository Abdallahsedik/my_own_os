/*
 * MyRtos_FIFO.h
 *
 *  Created on: Sep 27, 2026
 *      Author: pc
 */

#ifndef INC_MYRTOS_FIFO_H_
#define INC_MYRTOS_FIFO_H_

#include "Scheduler.h"

/* Element type stored in FIFO */
#define element_type  Task_ref*

typedef struct
{
    uint32        counter;
    element_type* head;
    element_type* tail;
    element_type* base;
    uint32        length;
} FIFO_Buf_t;

typedef enum
{
    FIFO_NO_ERROR = 0,
    FIFO_FULL     = 1,
    FIFO_EMPTY    = 2,
    FIFO_NULL     = 3
} Buffer_status;

/* APIs */
Buffer_status FIFO_init(FIFO_Buf_t* fifo, element_type* buff, uint32 length);
Buffer_status FIFO_enqueue(FIFO_Buf_t* fifo, element_type item);
Buffer_status FIFO_dequeue(FIFO_Buf_t* fifo, element_type* item);
Buffer_status FIFO_is_full(const FIFO_Buf_t* fifo);

#endif /* INC_MYRTOS_FIFO_H_ */
