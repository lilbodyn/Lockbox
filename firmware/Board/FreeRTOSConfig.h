#ifndef LOCKBOX_FREERTOS_CONFIG_H
#define LOCKBOX_FREERTOS_CONFIG_H
#include <stdint.h>
extern uint32_t SystemCoreClock;
uint32_t lb_rtos_clock(void);
void lb_rtos_assert(const char *, unsigned);
void lb_trace_switch(void *);
#define configCPU_CLOCK_HZ SystemCoreClock
#ifndef LB_TICK_HZ
#define LB_TICK_HZ 1000
#endif
#define configTICK_RATE_HZ LB_TICK_HZ
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 0
#define configIDLE_SHOULD_YIELD 0
#define configMAX_PRIORITIES 5
#define configMINIMAL_STACK_SIZE 80
#define configMAX_TASK_NAME_LEN 12
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#ifdef LB_QPC
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#define configSUPPORT_STATIC_ALLOCATION 1
#define configKERNEL_PROVIDED_STATIC_MEMORY 0
#define configUSE_TICK_HOOK 1
#else
#define configSUPPORT_DYNAMIC_ALLOCATION 1
#define configSUPPORT_STATIC_ALLOCATION 0
#define configUSE_TICK_HOOK 0
#endif
#ifndef LB_HEAP_BYTES
#define LB_HEAP_BYTES 5120
#endif
#define configTOTAL_HEAP_SIZE LB_HEAP_BYTES
#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 0
#define configUSE_COUNTING_SEMAPHORES 0
#define configQUEUE_REGISTRY_SIZE 0
#define configUSE_TASK_NOTIFICATIONS 1
#define configUSE_TIMERS 0
#define configUSE_TICKLESS_IDLE 0
#define configUSE_IDLE_HOOK 0
#ifndef LB_STACK_CHECK
#define LB_STACK_CHECK 2
#endif
#define configCHECK_FOR_STACK_OVERFLOW LB_STACK_CHECK
#define configUSE_MALLOC_FAILED_HOOK 1
#define configUSE_TRACE_FACILITY 1
#define configGENERATE_RUN_TIME_STATS 1
#define configUSE_STATS_FORMATTING_FUNCTIONS 0
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() ((void)0)
#define portGET_RUN_TIME_COUNTER_VALUE() lb_rtos_clock()
#define traceTASK_SWITCHED_IN() lb_trace_switch((void *)pxCurrentTCB)
#define configENABLE_MPU 0
#define configENABLE_FPU 0
#define configUSE_NEWLIB_REENTRANT 0
#define configASSERT(x) do { if (!(x)) lb_rtos_assert("kernel", __LINE__); } while (0)
#define INCLUDE_vTaskDelay 1
#define INCLUDE_vTaskDelayUntil 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_vTaskDelete 0
#define INCLUDE_xTaskGetSchedulerState 1
#define INCLUDE_uxTaskPriorityGet 1
#define INCLUDE_vTaskPrioritySet 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_xTaskGetIdleTaskHandle 1
#define xPortPendSVHandler PendSV_Handler
#define vPortSVCHandler SVC_Handler
#endif
