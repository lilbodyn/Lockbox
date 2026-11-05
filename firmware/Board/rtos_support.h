#ifndef LOCKBOX_RTOS_SUPPORT_H
#define LOCKBOX_RTOS_SUPPORT_H
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
void lb_rtos_report(void);
void lb_rtos_edge_isr(void);
void lb_rtos_rx_isr(void);
void lb_rtos_tick(void);
void lockbox_rtos_start(void);
extern TaskHandle_t lb_mode_task, lb_worker_task;
#endif
